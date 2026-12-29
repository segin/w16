/**
 * @file vxn.c
 * @brief VXN.386, a probe VxD of w16's own (test only): what Windows for
 * Workgroups 3.11's file server says to the drivers around it.
 *
 * Black box: registers, stack arguments and the data they point at, as
 * they cross the interface between two drivers; never a driver's code.
 * Written to COM1 (QEMU's -serial file:), each line starting "VXN "
 * (tests/smb/vxnread.py puts them in order):
 *
 *   ddb    every device after VXN in the VMM's list
 *   call   a service of IFSMGR, VNETSUP, VREDIR, NWLINK or VNETBIOS called
 *          from SERVER, any call of SERVER's own, and the VMM's
 *          System_Control from SERVER: a number for the call, the service,
 *          the caller, the registers, six dwords of the stack
 *   ret    the same call's return, with the registers then
 *   pm/v86 SERVER's API procedures: the client's registers, before and after
 *   mem    the bytes a register that is a pointer (ptrs[]) points at (after a call only when they
 *          changed), the block at ES:BX of the PM API before and after;
 *          pointers in that data are not followed (they may be to code)
 *
 * [386Enh] VXNLimit (hexadecimal, 40h by default): calls logged for each
 * pair of a service and a calling address; later ones are not.
 * VXNHook (FFh by default): what is hooked, by bits: 1 System_Control, 2
 * VNETSUP, 4 IFSMGR, 8 VREDIR, 10h NWLINK, 20h VNETBIOS, 40h SERVER, 80h
 * SERVER's API procedures, 100h Simulate_Far_Call, Simulate_Push and
 * Simulate_Far_Jmp. VXNApi (32h): the device whose protected-mode API is
 * logged (another than SERVER's: with no SERVER there, too). VXNFrom, VXNTo: of VNETSUP and IFSMGR only
 * services VXNFrom to VXNTo.
 *
 * VXNFor=481: the redirector (VREDIR) takes SERVER's place: the services it
 * calls (VCACHE's and SERVER's too) and the procedures it registers with
 * IFSMGR, whose calls are "FS" services F0000000h on: 0 its mount
 * procedure, 1 its mailslot procedure, 100h on the volume and 200h on the
 * file procedures it hands out, with the request block they get as data
 * (tests/smb/clirun.sh, CLIRUN_PROBE=1).
 *
 * VXNFor=486: a local file system (VFAT, 32-bit file access) takes its place:
 * the procedures it hands to IFSMGR are logged the same way, and the services
 * of IFSMGR that others call but for memory and waiting.
 * Use VXNHook=4, VXNFrom=1 and VXNTo=C: with all services hooked Windows stops as
 * it starts there.
 */
#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

#define NSVC 512                        /* vxnddb.asm's NSVC */
#define NRET 128                        /* vxnddb.asm's NRET */
#define SERVER_ID 0x32
#define SERVER_LEN 0x14980              /* SERVER's resident object */
#define SERVER_CTL 0x74A3               /* its control procedure in it */
#define SERVER_ICODE_SVC1 0x300         /* SERVER's service 1 in its init object */
#define SERVER_ICODE_LEN 0xEC4
#define SERVER_DATA 0xCA88              /* where data starts in the resident object */
#define IMAGES 0x80000000               /* where the VMM loads devices */
#define IMAGES_END 0x80200000
#define CONFIG_LEN 0xA8                 /* VNETSUP's settings (its service 1) */

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

vu32 __cdecl _CopyPageTable(vu32 page, vu32 n, vu32 buf, vu32 flags);
void __cdecl vmm_hook_service(struct vregs *r);
void __cdecl vmm_hook_v86_api(struct vregs *r);
void __cdecl vmm_hook_pm_api(struct vregs *r);
void __cdecl vmm_map_flat(struct vregs *r);
void __cdecl vmm_get_profile_hex(struct vregs *r);
void __cdecl vxn_pm_entry(void);
void __cdecl vxn_v86_entry(void);
extern struct vxd_ddb VXN_DDB;
extern vu32 vxn_prev[NSVC], vxn_stub[NSVC], vxn_ret_stub[NRET];
extern vu32 vxn_pm_prev, vxn_v86_prev;

/** @brief which registers of a service are pointers to data (IN: before
 * the call and, when changed, after it; OUT: EAX after it), as the first
 * runs showed; the others hold leftovers, which are not followed */
#define R_EBX 1
#define R_ECX 2
#define R_EDX 4
#define R_ESI 8
#define R_EDI 16
#define R_OUT 32
#define R_STK 64                        /* the first argument on the stack */
#define R_EAX 128                        /* EAX: before the call and after it */
static const struct { vu32 id, regs, bytes; } ptrs[] = {
    { 0x00010093, R_ESI, 0x60 },        /* System_Control: Create_VM's block */
    { 0x00140002, R_EBX, 0x40 },        /* an NCB */
    { 0x00320001, R_ESI, 0x18 },        /* a remote API's description */
    { 0x04800001, R_OUT, 0xA8 },        /* the network's settings */
    { 0x04800003, R_OUT, 0x20 },        /* a status record */
    { 0x04810001, R_OUT, 0x40 },        /* the server's announcement */
    { 0x0484000A, R_ESI | R_EAX, 0x60 },    /* a DOS call's registers and paths */
    { 0x04840011, R_ESI, 0x40 },
    { 0x04840015, R_STK, 0x20 },        /* an event */
    { 0x04840016, R_STK, 0x20 },
    { 0x04840017, R_STK, 0x20 },
    { 0x04840019, R_STK, 0x20 },        /* a mailslot's name */
    { 0x0484001B, R_STK, 0x20 },
    { 0x0484001D, R_STK, 0x20 },        /* a name */
    { 0x0484000B, R_STK, 0xA0 },
    { 0x04840008, R_STK, 0xA0 },        /* a request made a connection, and let go */
    { 0x04840009, R_STK, 0xA0 },
    { 0x0484002E, R_STK, 0x40 },        /* a connection of [network]'s, while Windows starts */
    { 0x04840026, R_STK, 0xA0 },
    { 0x04870001, R_ESI | R_EDI, 0x40 } /* an IPX control block */
};

/** @brief a hooked service: its number (device, service), the registers
 * to follow and how many bytes of what they point at are logged */
static struct { vu32 id, regs, bytes; } svc[NSVC] = { 1 };
/** @brief a call that has not returned: where it returns to, its number
 * and service, the registers it was made with, sums of what they point at */
static struct { vu32 ret, no, svc, reg[5], sum[5], block, bsum, arg2, desc, eax; } call[NRET] = { 1 };
static vu32 nsvc = 0, calls = 0, limit = 0x40;
static vu32 who = SERVER_ID;            /* VXNFor */
static vu32 data_at = SERVER_DATA;      /* where data starts in its resident object */
static vu32 srv_lo = 0, srv_hi = 0, init_lo = 0, init_hi = 0;
static vu32 config = 0;                 /* VNETSUP's settings, once asked for */

#define NHASH 1024
static struct { vu32 key, n; } site[NHASH] = { 1 };

static void putc_(int c)
{
    int i;
    for (i = 0; i < 100000 && !(inb(0x3FD) & 0x20); i++) ;
    outb(0x3F8, c);
}
static void puts_(const char *s) { while (*s) putc_(*s++); }
static void hex(vu32 v, int n)
{
    while (n--) putc_("0123456789ABCDEF"[(v >> (n * 4)) & 15]);
}
static void field(const char *name, vu32 v, int n)
{
    putc_(' '); puts_(name); putc_(' '); hex(v, n);
}
static void eol(void) { puts_("\r\n"); }

/**
 * @brief How many of n bytes at a ring-0 linear address are there.
 * @param lin the address
 * @param n bytes wanted
 * @return bytes readable from lin on, at most n (0: none)
 */
static vu32 readable(vu32 lin, vu32 n)
{
    vu32 pte, got = 0, step;
    if (lin < 0x400) return 0;
    while (got < n) {
        pte = 0;
        if (!_CopyPageTable((lin + got) >> 12, 1, (vu32)&pte, 0) || !(pte & 1)) break;
        step = 0x1000 - ((lin + got) & 0xFFF);
        got += step;
    }
    return got < n ? got : n;
}

/** @brief Is what lies at lin data to log? The drivers' own images (below
 * IMAGES_END) hold their code, which is never read: of them only SERVER's
 * data and the stack in use.
 * @return bytes of n that may be logged */
static vu32 data_only(vu32 lin, vu32 n)
{
    vu32 sp = (vu32)&n;
    if (lin < 0x110000) return 0;       /* DOS's and the BIOS's code */
    if (lin < IMAGES || lin >= IMAGES_END) return n;
    if (lin >= srv_lo + data_at && lin < srv_hi) return srv_hi - lin < n ? srv_hi - lin : n;
    if (lin >= sp && lin < sp + 0x800) return sp + 0x800 - lin < n ? sp + 0x800 - lin : n;
    if (lin == config) return n < CONFIG_LEN ? n : CONFIG_LEN;
    return 0;
}

/** @brief A sum of n bytes at lin, to see whether they changed. */
static vu32 sum(vu32 lin, vu32 n)
{
    vu8 *p = (vu8 *)lin;
    vu32 s = n;
    n = readable(lin, data_only(lin, n));
    while (n--) s = s * 33 + *p++;
    return s;
}

/** @brief A "mem" line: up to n bytes at lin, called name, of call no.
 * (mem_: a program's own data, wherever it is) */
static void mem_(vu32 no, const char *when, const char *name, vu32 lin, vu32 n)
{
    vu8 *p = (vu8 *)lin;
    n = readable(lin, n);
    if (!n) return;
    puts_("VXN mem "); hex(no, 6);
    putc_(' '); puts_(when); putc_(' '); puts_(name); putc_(' '); hex(lin, 8); putc_(' ');
    while (n--) hex(*p++, 2);
    eol();
}

static void mem(vu32 no, const char *when, const char *name, vu32 lin, vu32 n)
{
    mem_(no, when, name, lin, data_only(lin, n));
}

static void regs(struct vregs *r)
{
    field("eax", r->eax, 8); field("ebx", r->ebx, 8); field("ecx", r->ecx, 8);
    field("edx", r->edx, 8); field("esi", r->esi, 8); field("edi", r->edi, 8);
    field("ebp", r->ebp, 8); field("fl", r->eflags & 0xFFF, 3);
}

static int from_server(vu32 a)
{
    return (a >= srv_lo && a < srv_hi) || (a >= init_lo && a < init_hi);
}

/** @brief Counts a call of service i from address a.
 * @return 1 while it is within the limit */
static int counted(vu32 i, vu32 a)
{
    vu32 key = a ^ (i << 22) ^ i, h = (key * 2654435761u) >> 22, n;
    for (n = 0; n < NHASH; n++, h = (h + 1) & (NHASH - 1)) {
        if (!site[h].n) site[h].key = key;
        if (site[h].key == key) return ++site[h].n <= limit;
    }
    return 0;
}

static const char *const rname[5] = { "ebx", "ecx", "edx", "esi", "edi" };

/* VREDIR: where its services 0 and 5 are in its objects, their sizes and
 * where data starts in the resident one */
#define VREDIR_ID 0x481
#define VFAT_ID 0x486
#define VREDIR_SVC0 0xE9B0
#define VREDIR_LEN 0xF8B5
#define VREDIR_DATA 0xF828
#define VREDIR_ICODE_SVC5 0x9DC
#define VREDIR_ICODE_LEN 0x1471

/** @brief A procedure to log like a service.
 * @param proc its address @param id the number it is logged under
 * @param bytes how much of the request block (its first argument) to log
 * @return the address to use in its place */
static vu32 wrap(vu32 proc, vu32 id, vu32 bytes)
{
    vu32 i;
    if (!proc) return 0;
    for (i = 0; i < nsvc; i++)
        if (vxn_stub[i] == proc) return proc;
        else if (vxn_prev[i] == proc && svc[i].id == id) return vxn_stub[i];
    if (nsvc >= NSVC) return proc;
    svc[nsvc].id = id;
    svc[nsvc].regs = 0;
    svc[nsvc].bytes = bytes;
    vxn_prev[nsvc] = proc;
    return vxn_stub[nsvc++];
}

/** @brief The name a file system's request is about, at 0Ch in its block:
 * IFSMGR's own data, wherever it is. */
static void name(vu32 no, const char *when, vu32 block)
{
    vu8 *p;
    vu32 n = 0;
    if (readable(block, 0x30) != 0x30) return;
    p = *(vu8 **)(block + 0x0C);
    if ((vu32)p < 0x110000) return;
    while (n < 80 && readable((vu32)p + n, 1) && p[n] >= ' ' && p[n] < 127) n++;
    if (n) mem_(no, when, "name", (vu32)p, n);
}

/** @brief The tables a request's procedures are in, once it is done:
 * their procedures logged from now on too. */
static void tables(vu32 id, vu32 block)
{
    vu32 *b = (vu32 *)block, *t, i;
    if (readable(block, 0x30) != 0x30) return;
    if (id == 0xF0000000) {             /* mounted: 10h, the volume's */
        t = (vu32 *)b[4];
        if (readable((vu32)t, 0x40) != 0x40 || t[0] != 0x0D010314) return;
        mem_(0, "tbl", "vol", (vu32)t, 0x38);
        for (i = 0; i < 13; i++) t[1 + i] = wrap(t[1 + i], 0xF0000100 + i, 0xA0);
    }
    if (id == 0xF0000105) {             /* opened: 10h, reading, writing, the rest */
        t = (vu32 *)b[4];
        if ((vu32)t < 0x80200000 || readable((vu32)t, 12) != 12) return;
        mem_(0, "tbl", "file", (vu32)t, 12);
        if ((t[0] >> 24) != 0x80 || (t[1] >> 24) != 0x80) return;
        t[0] = wrap(t[0], 0xF0000200, 0xA0);
        t[1] = wrap(t[1], 0xF0000201, 0xA0);
        t = (vu32 *)t[2];
        if ((vu32)t < 0x80200000 || readable((vu32)t, 0x20) != 0x20) return;
        mem_(0, "tbl", "misc", (vu32)t, 0x20);
        for (i = 0; i < 7; i++)
            if ((t[1 + i] >> 24) == 0x80) t[1 + i] = wrap(t[1 + i], 0xF0000210 + i, 0xA0);
    }
}

/** @brief What VREDIR hands to IFSMGR: its mount and mailslot procedures. */
static void registered(vu32 id, vu32 *arg)
{
    if (id == 0x04840001 || id == 0x04840002) arg[0] = wrap(arg[0], 0xF0000000, 0xA0);
    if (id == 0x04840003) arg[0] = wrap(arg[0], 0xF0000001, 0xA0);
    if ((id == 0x04840015 || id == 0x04840016) && readable(arg[0], 0x18) == 0x18)   /* an event's */
        ((vu32 *)arg[0])[3] = wrap(((vu32 *)arg[0])[3], 0xF1000000 | (arg[0] & 0xFFFFFF), 0xA0);
    if (id == 0x04840019) arg[0] = wrap(arg[0], 0xF2000000, 0x40);
}

/** @brief A hooked service is called (vxnddb.asm): logged, and its return
 * sent to a ret_stub when one is free.
 * @param r the registers; arg the service's index, the return address after it */
void __cdecl vxn_called(struct vregs *r)
{
    vu32 *ret = &r->arg + 1, i = r->arg, k, j, no;
    if (who == VFAT_ID) {
        k = svc[i].id;
        if (k >> 28 == 0xF ? 0 : k != 0x04840001 && k < 0x04840026) return;
    } else if ((svc[i].id >> 16) != who && (svc[i].id >> 16) != 0x0480 && !(svc[i].id >> 28) && svc[i].id != 0x04840026 && !from_server(*ret)) return;
    if (!counted(i, *ret)) return;
    no = ++calls;
    puts_("VXN call "); hex(no, 6);
    field("svc", svc[i].id, 8);
    if (*ret >= srv_lo && *ret < srv_hi) field("from S", *ret - srv_lo, 8);
    else if (*ret >= init_lo && *ret < init_hi) field("from I", *ret - init_lo, 8);
    else field("from -", *ret, 8);
    regs(r);
    puts_(" stk");
    for (k = 1; k <= 6; k++) { putc_(' '); hex(ret[k], 8); }
    eol();
    if (who == VREDIR_ID || (who == VFAT_ID && svc[i].id == 0x04840001)) registered(svc[i].id, ret + 1);
    for (k = 0; k < NRET && call[k].ret; k++) ;
    if (k < NRET) {
        call[k].block = call[k].desc = 0;
        if (svc[i].id >> 28 || svc[i].regs & R_STK) {   /* (a block of the file system's) */
            call[k].block = ret[1];
            /* (a request to a file system: one of IFSMGR's own blocks is among its data) */
            if (svc[i].id >> 24 == 0xF0 || svc[i].id == 0x04840008 || svc[i].id == 0x04840009) mem_(no, "in", "block", ret[1], svc[i].bytes);
            else mem(no, "in", "block", ret[1], svc[i].bytes);
            call[k].bsum = sum(ret[1], svc[i].bytes);
            if (svc[i].id >> 28 == 0xF && (svc[i].id >> 24) == 0xF0 || svc[i].id == 0x04840026 || svc[i].id == 0x04840008) name(no, "in", ret[1]);
            if (svc[i].id == 0xF0000107) mem(no, "in", "data", *(vu32 *)(ret[1] + 0x14), 0x40);
            if (svc[i].id == 0x04840026 || svc[i].id == 0xF2000000) mem_(no, "in", "arg2", ret[2], 0x50);
            if (svc[i].id == 0x04840026 && (((vu16 *)ret[2])[14] == 0x5F3D || ((vu16 *)ret[2])[14] == 0x5F54
                    || ((vu16 *)ret[2])[14] == 0x1181 || ((vu16 *)ret[2])[14] == 0x5F53 || ((vu16 *)ret[2])[14] == 0x5F40
                    || (((vu16 *)ret[2])[14] == 0x1184 && ((vu8 *)ret[2])[16] == 0x0D)))
                mem_(no, "in", "data", call[k].desc = *(vu32 *)(ret[1] + 0x14), 0x40);  /* (a transaction's description) */
            call[k].arg2 = ret[2];
        }
        call[k].reg[0] = r->ebx; call[k].reg[1] = r->ecx; call[k].reg[2] = r->edx;
        call[k].reg[3] = r->esi; call[k].reg[4] = r->edi;
        call[k].no = no; call[k].svc = i; call[k].eax = r->eax;
        if (svc[i].regs & R_EAX) mem(no, "in", "eax", r->eax, svc[i].bytes);
        for (j = 0; j < 5; j++) {
            if (!(svc[i].regs & 1 << j)) continue;
            mem(no, "in", rname[j], call[k].reg[j], svc[i].bytes);
            call[k].sum[j] = sum(call[k].reg[j], svc[i].bytes);
        }
        call[k].ret = *ret;
        *ret = vxn_ret_stub[k];
    } else puts_("VXN full\r\n");
}

/** @brief A logged call returns (vxnddb.asm).
 * @param r the registers; arg the call's place in call[]
 * @return the address it was to return to */
vu32 __cdecl vxn_returned(struct vregs *r)
{
    vu32 k = r->arg, j, n = svc[call[k].svc].bytes, ret, follow = svc[call[k].svc].regs;
    puts_("VXN ret  "); hex(call[k].no, 6);
    field("svc", svc[call[k].svc].id, 8);
    regs(r);
    eol();
    if (svc[call[k].svc].id == 0x04800001) config = r->eax;
    if (follow & R_OUT) mem(call[k].no, "out", "eax", r->eax, n);
    if (follow & R_EAX) mem(call[k].no, "out", "eax", call[k].eax, n);
    for (j = 0; j < 5; j++) {
        if ((follow & 1 << j) && sum(call[k].reg[j], n) != call[k].sum[j])
            mem(call[k].no, "chg", rname[j], call[k].reg[j], n);
    }
    if (call[k].block && sum(call[k].block, n) != call[k].bsum)
        mem(call[k].no, "chg", "block", call[k].block, n);
    if (svc[call[k].svc].id == 0x04840008) {
        mem_(call[k].no, "out", "block", call[k].block, 0xA0);
        name(call[k].no, "out", call[k].block);
    }
    if (svc[call[k].svc].id >> 28 == 0xF) tables(svc[call[k].svc].id, call[k].block);
    if (svc[call[k].svc].id == 0xF0000107) mem(call[k].no, "out", "data", *(vu32 *)(call[k].block + 0x14), 0x40);
    if (svc[call[k].svc].id == 0xF0000108) name(call[k].no, "out", call[k].block);
    if (call[k].desc) mem_(call[k].no, "out", "data", call[k].desc, 0x40);
    if (svc[call[k].svc].id == 0x04840026) mem_(call[k].no, "out", "arg2", call[k].arg2, 0x50);
    ret = call[k].ret;
    call[k].ret = 0;
    return ret;
}

static vu32 api_no[2] = { 0, 0 };

static void api(struct vregs *r, const char *when)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    struct vregs m;
    int out = when[0] == 'o', v86 = r->arg & 1;
    /* (the V86 API is the server VM's own loop: its first calls are enough) */
    if (v86 && api_no[1] > 32) return;
    if (!out) api_no[v86]++;
    puts_(v86 ? "VXN v86 " : "VXN pm  "); hex(api_no[v86], 6);
    putc_(' '); puts_(when);
    field("vm", r->ebx, 8);
    field("eax", c->eax, 8); field("ebx", c->ebx, 8); field("ecx", c->ecx, 8);
    field("edx", c->edx, 8); field("esi", c->esi, 8); field("edi", c->edi, 8);
    field("ds", c->ds, 4); field("es", c->es, 4); field("cs", c->cs, 4); field("ip", c->eip, 8);
    field("fl", c->eflags & 0xFFF, 3);
    eol();
    if (v86) return;
    m = *r;
    m.eax = 0x3810;                     /* Client_ES : Client_BX */
    vmm_map_flat(&m);
    if (m.eax != 0xFFFFFFFF) mem_(api_no[0] | 0x800000, when, "es:bx", m.eax, 256);
}
void __cdecl vxn_api_in(struct vregs *r) { api(r, "in"); }
void __cdecl vxn_api_out(struct vregs *r) { api(r, "out"); }

/** @brief Hooks a service. @param id device and service */
static void hook(vu32 id)
{
    static struct vregs r;
    int i;
    if (nsvc >= NSVC) return;
    svc[nsvc].id = id;
    svc[nsvc].regs = svc[nsvc].bytes = 0;
    for (i = 0; i < sizeof ptrs / sizeof ptrs[0]; i++)
        if (ptrs[i].id == id) { svc[nsvc].regs = ptrs[i].regs; svc[nsvc].bytes = ptrs[i].bytes; }
    r.eax = id;
    r.esi = vxn_stub[nsvc];
    r.eflags = 0;
    vmm_hook_service(&r);
    if ((r.eflags & VF_CF) || !r.esi) {
        puts_("VXN nohook "); hex(id, 8); eol();
        return;
    }
    vxn_prev[nsvc++] = r.esi;
}

/** @brief A hexadecimal number from [386Enh]. */
static vu32 profile(const char *key, vu32 deflt)
{
    static struct vregs r;
    r.eax = deflt; r.edi = (vu32)key; r.esi = 0; r.eflags = 0;
    vmm_get_profile_hex(&r);
    return r.eax;
}

/** @brief Sys_Critical_Init: the devices listed, SERVER's place found,
 * everything hooked before SERVER's own Sys_Critical_Init. */
static void start(void)
{
    static struct vregs r;
    static struct vxd_ddb *known[128];
    struct vxd_ddb *d, *srv = 0;
    vu32 i, n = 0, k, what, from, to;
    outb(0x3F9, 0); outb(0x3FB, 0x80); outb(0x3F8, 1); outb(0x3F9, 0);
    outb(0x3FB, 3); outb(0x3FA, 7);
    puts_("\r\nVXN start\r\n");
    for (d = &VXN_DDB; n < 128 && readable((vu32)d, sizeof *d) == sizeof *d; d = (struct vxd_ddb *)d->next) {
        known[n++] = d;
        puts_("VXN ddb ");
        for (i = 0; i < 8; i++) putc_(d->name[i] >= ' ' ? d->name[i] : '.');
        field("id", d->device_id, 4); field("ver", d->major << 8 | d->minor, 4);
        field("order", d->init_order, 8); field("at", (vu32)d, 8); field("ctl", d->control, 8);
        field("v86", d->v86_api, 8); field("pm", d->pm_api, 8);
        field("ref", d->ref_data, 8); field("svcs", d->svc_count, 4);
        eol();
        if (d->device_id == SERVER_ID) srv = d;
    }
    who = profile("VXNFor", SERVER_ID);
    if (!srv && who == SERVER_ID && profile("VXNApi", SERVER_ID) == SERVER_ID) { puts_("VXN no SERVER\r\n"); return; }
    if (srv) {
        srv_lo = srv->control - SERVER_CTL;
        srv_hi = srv_lo + SERVER_LEN;
    }
    if (srv && srv->svc_count > 1) {
        init_lo = ((vu32 *)srv->svc_table)[1] - SERVER_ICODE_SVC1;
        init_hi = init_lo + SERVER_ICODE_LEN;
    }
    limit = profile("VXNLimit", limit);
    what = profile("VXNHook", 0xFF);
    from = profile("VXNFrom", 0);
    to = profile("VXNTo", 0x3F);
    if (what & 1) hook(0x00010093);
    if (what & 0x100) {                 /* how SERVER calls a program back */
        hook(0x00010048);
        hook(0x0001004D);
        hook(0x00010049);
    }
    /* IFSMGR, VNETSUP and the rest come before VXN in the list, which goes
     * one way only: their numbers of services from the hooks that fail */
    for (k = 0; k < 7; k++) {
        static const vu32 dev[7] = { 0x0480, 0x0484, 0x0481, 0x0487, 0x0014, SERVER_ID, 0x048B };
        static const vu32 cnt[7] = { 6, 0x40, 9, 0x10, 4, 5, 0x18 };
        if (k == 6 && who != VREDIR_ID) break;
        if (!(what & 2 << k)) continue;
        for (i = 0; i < cnt[k]; i++) if (k > 1 || (i >= from && i <= to)) hook(dev[k] << 16 | i);
    }
    if (who == VREDIR_ID) {
        srv_lo = srv_hi = init_lo = init_hi = 0;
        for (i = 0; i < nsvc; i++) {
            if (svc[i].id == 0x04810000) srv_lo = vxn_prev[i] - VREDIR_SVC0;
            if (svc[i].id == 0x04810005) init_lo = vxn_prev[i] - VREDIR_ICODE_SVC5;
        }
        srv_hi = srv_lo + VREDIR_LEN;
        init_hi = init_lo + VREDIR_ICODE_LEN;
        data_at = VREDIR_DATA;
        what &= ~0x80;
        field("VXN image", srv_lo, 8); field("init", init_lo, 8); eol();
    }
    puts_("VXN hooked "); hex(nsvc, 4); eol();
    if (!(what & 0x80)) return;
    r.eax = profile("VXNApi", SERVER_ID); r.esi = (vu32)vxn_pm_entry; r.eflags = 0;
    vmm_hook_pm_api(&r);
    vxn_pm_prev = r.esi;
    if (r.eflags & VF_CF) puts_("VXN no PM API hook\r\n");
    r.eax = SERVER_ID; r.esi = (vu32)vxn_v86_entry; r.eflags = 0;
    vmm_hook_v86_api(&r);
    vxn_v86_prev = r.esi;
    if (r.eflags & VF_CF) puts_("VXN no V86 API hook\r\n");
}

/** @brief The control procedure. */
void __cdecl vxn_control(struct vregs *r)
{
    vu32 m = r->eax;
    if (m == SYS_CRITICAL_INIT) start();
    else if (m == DEVICE_INIT || m == INIT_COMPLETE || m == SYS_VM_INIT || m == SYSTEM_EXIT
             || m == SYS_VM_TERMINATE || m == END_PM_APP) {
        puts_("VXN control "); hex(m, 2); eol();
        if (m == SYS_VM_INIT && who == VREDIR_ID) hook(0x04840026);     /* (after VREDIR's own hook) */
    }
    r->eflags &= ~VF_CF;
}
