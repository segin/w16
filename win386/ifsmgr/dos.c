/**
 * @file dos.c
 * @brief IFSMGR.386: DOS's tables of drives, open files and handles, its
 * errors, and INT 21h: which calls are DOS's and which the network's
 * (ARCHITECTURE.md 12.52).
 *
 * The network's files have entries in DOS's own tables, so that programs can
 * hand handles down, duplicate and count them as they are used to, and DOS
 * closes them when a program ends (INT 2Fh AH=11h, redir.c). Reading, writing
 * and names go straight to a provider from here, without entering DOS: while
 * a server is waited for others can use it. (The layouts are MS-DOS 4.00's,
 * from its published source, and later versions'; 3.30's as published.)
 */
#include "ifs.h"

struct dosinfo dos = { 0 };

/* ---- the current VM's real mode ---- */

int v86_int(vu32 n, struct client_regs *c)
{
    struct client_regs saved, *now;
    struct vregs r;
    r.eflags = 0;
    r.edi = (vu32)&saved;
    vmm_save_client(&r);
    vmm_begin_nest_v86(&r);
    now = (struct client_regs *)CB_CLIENT(cur_vm());
    now->eax = c->eax;
    now->ebx = c->ebx;
    now->ecx = c->ecx;
    now->edx = c->edx;
    now->esi = c->esi;
    now->edi = c->edi;
    now->ebp = c->ebp;
    now->ds = c->ds;
    now->es = c->es;
    r.eax = n;
    vmm_exec_int(&r);
    *c = *now;
    vmm_end_nest(&r);
    r.esi = (vu32)&saved;
    vmm_restore_client(&r);
    return !(c->eflags & VF_CF);
}
#define FAR(seg, off) (((seg) & 0xFFFF) << 16 | (off) & 0xFFFF)

/** @brief IFSHLP.SYS, the helper in CONFIG.SYS: programs and Microsoft's own
 * tools know network drives by an address of its in DOS's table. @return 0: it is
 * not there, or something else */
static int find_helper(vu8 *room, vu32 at)
{
    struct client_regs c;
    vu32 h, entry;
    int found = 0;
    zero(&c, sizeof c);
    copy(room, "IFS$HLP$", 9);
    c.eax = 0x3D00;
    c.ds = (vu16)(at >> 4);
    c.edx = at & 15;
    if (!v86_int(0x21, &c))
        return 0;
    h = c.eax & 0xFFFF;
    zero(&c, sizeof c);
    R32(room) = 0x3734E970;             /* (what it wants to see; it answers in the same place) */
    c.eax = 0x4402;
    c.ebx = h;
    c.ecx = 8;
    c.ds = (vu16)(at >> 4);
    c.edx = at & 15;
    if (v86_int(0x21, &c) && R32(room) == 0xEF703734) {
        entry = R32(room + 4);
        dos.mark = R32(low(sys_vm, entry & 0xFFFF0000 | 0x1EC));
        found = 1;
    }
    zero(&c, sizeof c);
    c.eax = 0x3E00;
    c.ebx = h;
    v86_int(0x21, &c);
    return found;
}

/** @brief Asks DOS where its tables are. @return 0: a DOS whose tables are
 * not known (before 3.30): no network drives then */
int dos_start(void)
{
    struct client_regs c;
    vu8 *room, *p;
    vu32 at, y, m, d;
    zero(&c, sizeof c);
    c.eax = 0x3000;
    v86_int(0x21, &c);
    dos.version = (c.eax & 0xFF) << 8 | c.eax >> 8 & 0xFF;
    zero(&c, sizeof c);
    c.eax = 0x2A00;
    v86_int(0x21, &c);
    y = c.ecx & 0xFFFF;
    m = c.edx >> 8 & 0xFF;
    d = c.edx & 0xFF;
    zero(&c, sizeof c);
    c.eax = 0x2C00;
    v86_int(0x21, &c);
    clock_set(unix_time(y, m, d, (c.ecx >> 8 & 0xFF) * 3600 + (c.ecx & 0xFF) * 60 + (c.edx >> 8 & 0xFF)));
    if (dos.version < 0x031E)               /* (Windows for Workgroups does not start then) */
        return 0;
    zero(&c, sizeof c);
    c.eax = 0x5D06;
    if (!v86_int(0x21, &c))
        return 0;
    dos.sda = FAR(c.ds, c.esi);
    zero(&c, sizeof c);
    c.eax = 0x5200;
    v86_int(0x21, &c);
    dos.lists = FAR(c.es, c.ebx);
    p = low(sys_vm, dos.lists);
    dos.sft = R32(p + 4);
    dos.cds = R32(p + 0x16);
    dos.lastdrive = p[0x21];
    if (dos.version < 0x0400) {         /* 3.30's tables are smaller */
        dos.cdslen = 0x51;
        dos.sftlen = 0x35;
        dos.sattr = 0x23A;
        dos.name1 = 0x27C;
        dos.name2 = 0x27E;
    } else {
        dos.cdslen = 0x58;
        dos.sftlen = 0x3B;
        dos.sattr = 0x24D;
        dos.name1 = 0x292;
        dos.name2 = 0x294;
    }
    dos.xact = dos.version < 0x0500 ? 0x2D4 : 0x2DD;
    dos.xmode = dos.version < 0x0500 ? 0x2D7 : 0x2E1;
    at = vmm_temp_v86(256, 0);
    if (at) {
        if (at >= CB_HIGH_LINEAR(sys_vm))
            at -= CB_HIGH_LINEAR(sys_vm);
        room = (vu8 *)(CB_HIGH_LINEAR(sys_vm) + at);
        dos.helper = find_helper(room, at);
        zero(&c, sizeof c);             /* the capitals of the upper half, for file names */
        c.eax = 0x6504;
        c.ebx = c.edx = 0xFFFF;
        c.ecx = 5;
        c.es = (vu16)(at >> 4);
        c.edi = at & 15;
        if (v86_int(0x21, &c) && room[0] == 4) {
            p = low(sys_vm, R32(room + 1));
            if (R16(p) == 0x80)
                copy(upcase_table + 128, p + 2, 128);
        }
        vmm_temp_v86_free();
    }
    dos.ok = dos.sft && dos.cds && dos.lastdrive;
    return dos.ok;
}

/* ---- tables ---- */

vu8 *cds_of(vu32 vm, vu32 drive)
{
    if (drive >= dos.lastdrive)
        return 0;
    return low(vm, dos.cds + drive * dos.cdslen);
}

/** @brief DOS's entry for open file number sfn. */
vu8 *sft_of(vu32 vm, vu32 sfn)
{
    vu32 at = dos.sft, n, i;
    for (i = 0; (at & 0xFFFF) != 0xFFFF && i < 64; i++) {
        vu8 *t = low(vm, at);
        n = R16(t + 4);
        if (sfn < n)
            return t + 6 + sfn * dos.sftlen;
        sfn -= n;
        at = R32(t);
    }
    return 0;
}

/** @brief Is an entry of DOS's an open file of ours? */
struct file *file_of_sft(const vu8 *s)
{
    struct file *f, *id;
    if (!(R16(s + SF_FLAGS) & SFF_NET) || R16(s + SF_WHO) != 1 || R16(s + SF_WHO + 2) != 1)
        return 0;
    id = (struct file *)R32(s + SF_ID);
    for (f = files; f && f != id; f = f->next) ;
    return f;
}

vu32 sda_psp(vu32 vm) { return dos.ok ? R16(low(vm, dos.sda + SDA_PSP)) : 0; }

/** @brief Where the current program keeps the file number of a handle; 0: it has no such handle */
static vu8 *jft_of(vu32 vm, vu32 h)
{
    vu8 *psp = low(vm, sda_psp(vm) << 16);
    return h < R16(psp + 0x32) ? low(vm, R32(psp + 0x34)) + h : 0;
}

struct file *file_of_handle(vu32 vm, vu32 h, vu8 **s)
{
    vu8 *j = jft_of(vm, h);
    if (!j || *j == 0xFF || !(*s = sft_of(vm, *j)))
        return 0;
    return file_of_sft(*s);
}

/** @brief A free handle of the program and a free entry, taken (its count is -1
 * as DOS has it while a file is being opened). */
vu32 handle_new(struct call *k, vu8 **s, vu32 *h)
{
    struct vregs r;
    vu8 *j, *t;
    vu32 i, e = E_HANDLES;
    for (i = 0; (j = jft_of(k->vm, i)) != 0 && *j != 0xFF; i++) ;
    if (!j)
        return E_HANDLES;
    *h = i;
    r.eflags = 0;                       /* (nobody is inside DOS then) */
    r.ecx = 1 | 4;
    vmm_begin_crit(&r);
    for (i = 0; i < 0xFF && (t = sft_of(k->vm, i)) != 0; i++)
        if (!R16(t + SF_REFS)) {
            zero(t, dos.sftlen);
            R16(t + SF_REFS) = 0xFFFF;
            R16(t + SF_SFN) = (vu16)i;
            R16(t + SF_VM) = (vu16)CB_VMID(k->vm);
            R16(t + SF_PSP) = (vu16)sda_psp(k->vm);
            *s = t;
            e = 0;
            break;
        }
    vmm_end_crit(&r);
    return e;
}
void handle_set(struct call *k, vu32 h, vu32 sfn)
{
    vu8 *j = jft_of(k->vm, h);
    if (j)
        *j = (vu8)sfn;
}

/** @brief One of DOS's device drivers. @param name8 a character device's name; 0: any
 * driver of disks @return its header, a real-mode address, or 0 */
static vu32 driver(vu32 vm, const char *name8)
{
    vu32 at = dos.lists + 0x22, i, k;
    for (i = 0; (at & 0xFFFF) != 0xFFFF && i < 200; i++) {
        vu8 *d = low(vm, at);
        if (R16(d + 4) & 0x8000) {
            for (k = 0; name8 && k < 8 && up(d[10 + k]) == name8[k]; k++) ;
            if (k == 8)
                return at;
        } else if (!name8)
            return at;
        at = R32(d);
    }
    return 0;
}
int is_device(vu32 vm, const char *name8) { return driver(vm, name8) != 0; }

/* ---- errors ---- */

/** @brief DOS's extended error: its class, action and place (the documented
 * values of INT 21h AH=59h; the network's as Microsoft's IFSMGR gives them). */
void set_error(vu32 vm, vu32 e)
{
    static const struct { vu16 e; vu8 class_, action, locus; } known[] = {
        { 1, 7, 4, 1 }, { 2, 8, 3, 2 }, { 3, 8, 3, 2 }, { 4, 1, 4, 1 }, { 5, 3, 3, 2 }, { 6, 7, 4, 1 }, { 8, 1, 4, 5 },
        { 12, 7, 4, 1 }, { 13, 9, 4, 1 }, { 15, 8, 3, 2 }, { 16, 3, 3, 2 }, { 17, 13, 3, 2 }, { 18, 8, 3, 2 },
        { 32, 10, 2, 2 }, { 33, 10, 2, 2 }, { 39, 1, 4, 1 }, { 50, 9, 3, 3 }, { 53, 8, 3, 3 }, { 55, 5, 4, 3 }, { 65, 3, 3, 3 }, { 66, 9, 3, 3 },
        { 67, 8, 3, 3 }, { 80, 12, 3, 2 }, { 85, 12, 3, 3 }, { 86, 3, 3, 1 }, { 87, 9, 3, 1 }, { 183, 12, 3, 1 }
    };
    vu8 *d = low(vm, dos.sda);
    vu32 i;
    for (i = 0; i < sizeof known / sizeof known[0] && known[i].e != e; i++) ;
    R16(d + SDA_ERROR) = (vu16)e;
    if (i < sizeof known / sizeof known[0]) {
        d[SDA_CLASS] = known[i].class_;
        d[SDA_ACTION] = known[i].action;
        d[SDA_LOCUS] = known[i].locus;
    } else {
        d[SDA_CLASS] = 13;
        d[SDA_ACTION] = 4;
        d[SDA_LOCUS] = (vu8)(e >= 50 && e < 90 ? 3 : 1);
    }
}

/** @brief What AX may be for an error: a function returns only the errors
 * DOS's oldest programs know, the last of its list for others. */
static vu32 plain_error(vu32 ah, vu32 e)
{
    static const vu8 table[] = {        /* function, how many, errors */
        0x39, 3, 3, 2, 5,  0x3A, 4, 16, 3, 2, 5,  0x3B, 2, 2, 3,  0x3C, 4, 3, 2, 4, 5,  0x3D, 5, 3, 2, 12, 4, 5,
        0x3E, 1, 6,  0x3F, 2, 6, 5,  0x40, 2, 6, 5,  0x41, 4, 3, 2, 1, 5,  0x42, 2, 6, 1,  0x43, 4, 3, 2, 1, 5,
        0x4E, 3, 3, 2, 18,  0x4F, 1, 18,  0x56, 5, 17, 3, 2, 16, 5,  0x57, 4, 6, 8, 13, 1,
        0x5B, 5, 80, 3, 2, 4, 5,  0x5C, 4, 6, 1, 36, 33,  0x68, 1, 6,  0x6C, 9, 3, 2, 12, 4, 80, 8, 13, 1, 5, 0
    };
    const vu8 *t;
    vu32 i;
    for (t = table; *t; t += 2 + t[1])
        if (*t == ah) {
            for (i = 0; i < t[1]; i++)
                if (t[2 + i] == e)
                    return e;
            return t[1 + t[1]];
        }
    return e;
}

int fail(struct call *k, vu32 e)
{
    struct client_regs *c = k->c;
    vu32 ah = k->r.ax >> 8;
    k->failed = e;
    if (ah != 0x11)                     /* (INT 2Fh: DOS does that itself) */
        set_error(k->vm, e);
    R16(&c->eax) = (vu16)(ah == 0x11 ? e : plain_error(ah, e));
    c->eflags |= VF_CF;
    if (debug) {
        dbg("IFS "); dbgx(k->r.ax); dbg("error "); dbgx(e); dbg(k->a.text); dbg("\r\n");
    }
    return 1;
}
int good(struct call *k)
{
    k->failed = 0;
    k->c->eflags &= ~VF_CF;
    if (debug > 1) {
        dbg("IFS "); dbgx(k->r.ax); dbg("fine "); dbg(k->a.text); dbg("\r\n");
    }
    return 1;
}

/* ---- INT 21h ---- */

/** @brief Is there anything here for a function? */
static int of_ours(vu32 ah)
{
    static const vu8 list[] = { 0x1C, 0x36, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x4E,
        0x4F, 0x56, 0x57, 0x5B, 0x5C, 0x5E, 0x5F, 0x68, 0x6C };
    vu32 i;
    for (i = 0; i < sizeof list && list[i] != ah; i++) ;
    return i < sizeof list;
}

/** @brief The clock is set by a program: ours, too. */
static void clock_call(struct client_regs *c)
{
    vu32 ms, t = net_time(&ms);
    if ((c->eax >> 8 & 0xFF) == 0x2B) {
        vu32 y = c->ecx & 0xFFFF, m = c->edx >> 8 & 0xFF, d = c->edx & 0xFF;
        if (y >= 1980 && y < 2100 && m && m <= 12 && d && d <= 31)
            clock_set(unix_time(y, m, d, t % 86400));
    } else {
        vu32 h = c->ecx >> 8 & 0xFF, m = c->ecx & 0xFF, s = c->edx >> 8 & 0xFF;
        if (h < 24 && m < 60 && s < 60)
            clock_set(t - t % 86400 + h * 3600 + m * 60 + s);
    }
}

/** @brief INT 2Ah: AH 0, is there a network? AH 1 back. */
void __cdecl dos_int2a(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    r->eflags |= VF_CF;
    if (nproviders && !ended && !(c->eax >> 8 & 0xFF)) {
        c->eax += 0x100;
        r->eflags &= ~VF_CF;
    }
}

/**
 * @brief The network has gone away under a call: the user is asked, by the
 * program's critical error handler (INT 24h; Windows says "Network error on
 * drive X."), as by Microsoft's.
 * @return 0 the program gets the error, 1 again, 2 the program is to end
 */
static int critical(struct call *k)
{
    struct client_regs c;
    vu8 *sda = low(k->vm, dos.sda), old = sda[0];
    vu32 e = k->failed, d;
    char lpt[] = "LPT1    ";
    if (e != 51 && e != 54 && e != E_DEVGONE && e != 57 && e != 59 && e != 64)
        return 0;
    if (old)                            /* (one is being asked already) */
        return 0;
    zero(&c, sizeof c);
    c.eax = 0x1800 | (k->drive < NDRIVE ? k->drive : 0xFE);     /* fail or again; the drive */
    if (k->drive >= D_LPT) {
        c.eax = 0x9800;
        lpt[3] = (char)('1' + k->drive - D_LPT);
    }
    d = driver(k->vm, k->drive >= D_LPT ? lpt : 0);
    if (!d)
        return 0;
    c.edi = 0x0C;                       /* a general failure */
    c.ebp = d >> 16;                    /* (Windows looks there whether it is a drive) */
    c.esi = d & 0xFFFF;
    c.ds = k->c->ds;
    c.es = k->c->es;
    sda[0] = 1;
    v86_int(0x24, &c);
    sda[0] = old;
    set_error(k->vm, e);
    e = c.eax & 0xFF;
    return e == 1 ? 1 : e == 2 ? 2 : 0;
}

/** @brief AH=44h, for our files and drives. @return 0: DOS's */
static int io_control(vu32 vm, struct client_regs *c)
{
    vu32 al = c->eax & 0xFF, d = c->ebx & 0xFF;
    struct file *f;
    vu8 *s;
    if (al == 0x0D) {
        d = d ? d - 1 : *low(vm, dos.sda + SDA_DRIVE);
        return d < NDRIVE && local_params(vm, d, c);
    }
    if (al == 8 || al == 9) {           /* can the drive BL's disk be changed; is it a network's? */
        d = d ? d - 1 : *low(vm, dos.sda + SDA_DRIVE);
        if (d >= NDRIVE || !drives[d].vol)
            return 0;
        R16(&c->eax) = al == 8;
        if (al == 9)                    /* (Microsoft's, for a disk: the driver's word without its bit 1) */
            R16(&c->edx) = drives[d].vol->local ? 0x0840 : 0x1000;
    } else {
        if (al > 1 && al != 6 && al != 7 && al != 0x0A && al != 0x0C)
            return 0;
        if (!(f = file_of_handle(vm, c->ebx & 0xFFFF, &s)))
            return 0;
        switch (al) {
        case 0:                         /* (a printer says that it is a device) */
            R16(&c->edx) = (vu16)(f->drive >= D_LPT ? 0xA0C0 : R16(s + SF_FLAGS) & 0xFF);
            break;
        case 1:
        case 0x0C:                      /* (3.30 takes our word at +7 for a driver's address) */
            set_error(vm, E_FUNC);
            R16(&c->eax) = E_FUNC;
            c->eflags |= VF_CF;
            return 1;
        case 6: case 7:                 /* ready */
            *(vu8 *)&c->eax = 0xFF;
            break;
        case 0x0A:
            R16(&c->eax) = 0;
            R16(&c->edx) = R16(s + SF_FLAGS);
            break;
        }
    }
    c->eflags &= ~VF_CF;
    return 1;
}

/* ---- handlers of other drivers (services 2Ah, 2Bh) ----
   A handler of 2Ah's says whose a function of INT 21h is: it gets EBX the VM,
   ECX the function, ESI -1, EBP the client's registers, and answers with
   carry: DOS's; without: ours, whatever it did with AX (what we have nothing
   for ends with error 1: VXX's svcs, Microsoft's). It may go on to the one it
   replaced, which is dos_default (ifsd.asm): we decide as ever. */

static vu32 handlers[256] = { 0 };
vu32 path_handler = 0;
extern vu32 p_dos_default, p_path_default;
extern vu32 dos_asked;                  /* dos_default was reached */
int __cdecl call_handler(vu32 proc, vu32 vm, vu32 ah, struct client_regs *c);   /* its carry */

/** @brief Service 2Ah: a handler for a function. @return the one before */
vu32 __cdecl svc_dos_handler(vu32 func, vu32 proc)
{
    vu32 old;
    if (func > 0xFF)
        return 0;
    old = handlers[func];
    handlers[func] = proc == p_dos_default ? 0 : proc;
    return old ? old : p_dos_default;
}
/** @brief Service 2Bh: a handler for names of a kind of its own, "VOLUME:PATH"
 * (name.c). @return the one before */
vu32 __cdecl svc_path_handler(vu32 proc)
{
    vu32 old = path_handler;
    path_handler = proc;
    return old ? old : p_path_default;
}

/** @brief The V86 chain's hook (protected-mode programs' calls come here as
 * well, as DOSMGR hands them down): carry back passes the call on. */
void __cdecl dos_int21(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 ah = c->eax >> 8 & 0xFF, vm = r->ebx;
    struct call *k;
    vu8 *s;
    int mine;
    r->eflags |= VF_CF;
    if (ended)
        return;
    if (handlers[ah]) {
        dos_asked = 0;
        if (!call_handler(handlers[ah], vm, ah, c)) {
            if ((!nproviders && !nlocal) || !of_ours(ah)) {
                set_error(vm, E_FUNC);
                R16(&c->eax) = E_FUNC;
                c->eflags |= VF_CF;
                r->eflags &= ~VF_CF;
                return;
            }
        } else if (!dos_asked)
            return;
    }
    if (!nproviders && !nlocal)
        return;
    switch (ah) {                       /* most calls are none of ours */
    case 0x2B: case 0x2D:
        clock_call(c);
        return;
    case 0x0D:                          /* (DOS does its own then) */
        if (nlocal)
            local_flush(vm, c);
        return;
    case 0x44:
        if (io_control(vm, c))
            r->eflags &= ~VF_CF;
        return;
    case 0x3E: case 0x3F: case 0x40: case 0x42: case 0x57: case 0x5C: case 0x68:
        if (!file_of_handle(vm, c->ebx & 0xFFFF, &s))
            return;
        break;
    case 0x1C: case 0x36: case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x3D: case 0x41: case 0x43: case 0x4E:
    case 0x4F: case 0x56: case 0x5B: case 0x5E: case 0x5F: case 0x6C:
        break;
    default:
        return;
    }
    if (!(k = call_new()))
        return;
    k->c = c;
    k->vm = vm;
    fill_request(k);
    if (ah == 0x5F)
        mine = net_call(k, c->eax & 0xFF);
    else if (ah == 0x5E)
        mine = net_machine(k, c->eax & 0xFF);
    else
        for (;;) {
            struct client_regs before = *c;
            mine = file_call(k, ah);
            if (!mine || !k->failed || ah == 0x3E)
                break;
            switch (critical(k)) {
            case 1:
                *c = before;
                fill_request(k);
                k->failed = 0;
                k->a.text[0] = k->b.text[0] = 0;
                k->r.len = k->r.pos = k->r.aux2 = k->r.fh = k->r.error = 0;
                continue;
            case 2:                     /* (DOS ends it) */
                R16(&c->eax) = 0x4CFF;
                mine = 0;
            }
            break;
        }
    call_free(k);
    if (mine)
        r->eflags &= ~VF_CF;
}
