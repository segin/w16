/**
 * @file vnetbios.c
 * @brief w16's VNETBIOS (device 0014h), the virtual NetBIOS device, a
 *        module of WIN386.EXE's W3 table (ARCHITECTURE.md 12.8).
 *
 * NetBIOS for every VM, from whoever provides it. A provider is a
 * protected-mode device (VNBT.386, NETBEUI.386, NWNBLINK.386) that has
 * claimed a LANA (0-7) with VNETBIOS_Register, or a real-mode NetBIOS
 * loaded before Windows (INT 5Ch; the real-mode part of this device,
 * vnetbiosd.asm, asks which LANAs it has). Its users are devices
 * (VNETBIOS_Submit: VREDIR.386, VSERVER.386), DOS programs and Windows
 * programs (INT 5Ch, and INT 2Ah with AH 1 or 4).
 *
 * A Network Control Block of a program lies in its VM's memory, or behind
 * a selector: neither can be reached while another VM runs, when most
 * commands end. So a provider gets a copy, and in it the buffers' addresses
 * as it can use them at any time: flat and locked for a device, in global
 * V86 memory (V86MMGR_Map_Pages) for a real-mode NetBIOS. When the command
 * ends, an event in the program's VM copies the results back and calls the
 * program's POST routine as an interrupt.
 *
 * What programs and providers see of it was compared with Windows for
 * Workgroups 3.11's device by tests/nbprobe.sh (the provider VXL.386, the
 * programs NBP.EXE and NBD.EXE, the real-mode stand-in NBSTUB.COM).
 * Different on purpose:
 * - the second buffer of a CHAIN SEND NO-ACK (72h) is translated too, and
 *   its length and address, like those of 48h, are the program's own
 *   afterwards (Microsoft's: 72h's two buffers stay as they are, 48h's
 *   second address comes back as the provider's);
 * - any number of commands can be pending at a protected-mode provider (44);
 * - ADAPTER STATUS and SESSION STATUS to a real-mode NetBIOS have their
 *   buffer mapped like any other, instead of keeping every other VM from
 *   running until they end;
 * - a command that a provider does not give back when its VM ends keeps
 *   its record until it does, so that nobody writes into another's.
 */
#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")       /* one object: Microsoft's loader too takes it then */

#pragma pack(1)
/** @brief A Network Control Block (NetBIOS's own layout). */
struct ncb {
    vu8 cmd, ret, lsn, num;
    vu32 buf;                           /* segment:offset, or flat */
    vu16 len;
    vu8 call[16], name[16], rto, sto;
    vu32 post;
    vu8 lana, cplt, res[14];
};
#pragma pack()

void vxd_call_proc(vu32 proc, struct vregs *r);
void __cdecl vmm_get_cur_vm(struct vregs *r);
void __cdecl vmm_get_sys_vm(struct vregs *r);
void __cdecl vmm_alloc_v86_cb(struct vregs *r);
void __cdecl vmm_alloc_pm_cb(struct vregs *r);
void __cdecl vmm_when_vm_returns(struct vregs *r);
void __cdecl vmm_priority_event(struct vregs *r);
void __cdecl vmm_enable_ints(struct vregs *r);
void __cdecl vmm_map_flat(struct vregs *r);
void __cdecl vmm_begin_crit(struct vregs *r);
void __cdecl vmm_end_crit(struct vregs *r);
void __cdecl vmm_nuke_vm(struct vregs *r);
void __cdecl vmm_slice_info(struct vregs *r);
void __cdecl vmm_release_slice(struct vregs *r);
void __cdecl vmm_wake_vm(struct vregs *r);
void __cdecl vmm_time_out(struct vregs *r);
void __cdecl vmm_cancel_time_out(struct vregs *r);
void __cdecl vmm_hook_v86_int(struct vregs *r);
void __cdecl vmm_get_v86_int_vector(struct vregs *r);
void __cdecl vmm_set_v86_int_vector(struct vregs *r);
void __cdecl vmm_get_pm_int_vector(struct vregs *r);
void __cdecl vmm_set_pm_int_vector(struct vregs *r);
void __cdecl vmm_simulate_iret(struct vregs *r);
void __cdecl vmm_far_jmp(struct vregs *r);
void __cdecl vmm_build_int(struct vregs *r);
vu32 __cdecl vmm_heap_alloc(vu32 n, vu32 flags);
vu32 __cdecl vmm_test_global(vu32 lin, vu32 n, vu32 flags);
vu32 __cdecl vmm_page_lock(vu32 page, vu32 n, vu32 flags);
vu32 __cdecl vmm_page_unlock(vu32 page, vu32 n, vu32 flags);
vu32 __cdecl vmm_first_v86_page(void);
vu32 __cdecl vmm_last_v86_page(void);
vu32 __cdecl vmm_sel_flat(vu32 vm, vu32 sel, vu32 flags);
void __cdecl vmm_nest_v86(struct vregs *r);
void __cdecl vmm_nest(struct vregs *r);
void __cdecl vmm_exec_int(struct vregs *r);
void __cdecl vmm_resume(struct vregs *r);
void __cdecl vmm_nest_end(struct vregs *r);
void __cdecl vmm_save_client(struct vregs *r);
void __cdecl vmm_restore_client(struct vregs *r);
void __cdecl vmm_system_control(struct vregs *r);
vu32 __cdecl vmm_alloc_cb_area(vu32 n, vu32 flags);
vu32 __cdecl vmm_alloc_global_v86(vu32 n, vu32 flags);
void __cdecl vmm_profile_int(struct vregs *r);
void __cdecl vmm_profile_fixed(struct vregs *r);
void __cdecl vmm_profile_bool(struct vregs *r);
void __cdecl vmm_profile_string(struct vregs *r);
void __cdecl vmm_machine_info(struct vregs *r);
void __cdecl vdmad_reserve(struct vregs *r);
void __cdecl v86mm_set_mapping(struct vregs *r);
void __cdecl v86mm_map_pages(struct vregs *r);
void __cdecl v86mm_free_map(struct vregs *r);
void __cdecl dosmgr_crit(struct vregs *r);
void __cdecl shell_sysmodal(struct vregs *r);
void __cdecl shell_message(struct vregs *r);
extern vu32 p_pm2a, p_pm5c, p_v862a, p_v865c, p_passed, p_done, p_rmdone, p_deliver, p_hung;

#define NLANA       8
#define ASYNCH      0x80                /* a command's bit: do not wait */
#define NCBCANCEL   0x35
#define PENDING     0xFF
#define NRC_LOCKFAIL 0x22               /* too many commands, no room */
#define NRC_BRIDGE  0x23                /* the LANA is not valid */
#define NRC_CANOCCR 0x24                /* it ended before it was cancelled */
#define VMSTAT_EXCLUSIVE 0x01
#define EFL_DF      0x0400
#define EFL_VM      0x20000
#define GMIF_MCA    0x40000
#define CRIT_FLAGS  5                   /* the VM's interrupts and events go on in the critical section */
#define NBLOCKS     32                  /* commands pending at a real-mode NetBIOS (conventional memory) */

/* What a command points at. The numbers are those a resident program gives
 * for INT 2Fh AX=1607h BX=0014h, a table of 128 bytes in place of ours:
 * 8 and 10h are status commands too, 24h is a buffer. */
#define K_UNKNOWN   0x00                /* a buffer, if it looks like one */
#define K_NONE      0x04
#define K_STATUS    0x0C
#define K_CHAIN     0x14                /* two buffers */
#define K_CANCEL    0x18                /* a command block */
#define K_OUT       0x1C                /* a buffer that is read */
#define K_IN        0x20                /* one that is written */
static vu8 kinds[128] = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    /* 10h CALL, LISTEN, HANG UP; SEND, RECEIVE, RECEIVE ANY, CHAIN SEND */
    K_NONE, K_NONE, K_NONE, 0, K_OUT, K_IN, K_IN, K_CHAIN, 0, 0, 0, 0, 0, 0, 0, 0,
    /* 20h the datagrams */
    K_OUT, K_IN, K_OUT, K_IN, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    /* 30h ADD NAME, DELETE NAME, RESET, the two STATUS, CANCEL, ADD GROUP NAME */
    K_NONE, K_NONE, K_NONE, K_STATUS, K_STATUS, K_CANCEL, K_NONE, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, K_CHAIN, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    /* 70h UNLINK, SEND NO-ACK, CHAIN SEND NO-ACK, LAN STATUS ALERT; 77h
     * ACTION, FIND NAME, TRACE; 7Fh INVALID */
    K_NONE, 0, K_CHAIN, K_OUT, K_NONE, K_NONE, K_NONE, K_OUT, K_IN, K_OUT, K_IN, K_IN, K_IN, K_OUT, 0, K_NONE
};

/** @brief A buffer made ready for a provider. */
struct part {
    vu32 how;                           /* 0 nothing to undo, 1 pages locked, 2 pages mapped */
    vu32 at, n;                         /* locked: the first page and how many; mapped: the handle */
};
/** @brief A command on its way: what the provider has, whose it is. */
struct req {
    struct req *next;                   /* in its VM's list, or the free ones */
    vu32 vm, flags;
    vu32 sel, off, flat;                /* the program's block: segment or selector, offset; flat */
    struct part part[2];                /* the buffer, a chain send's second one */
    vu32 slot;                          /* at a real-mode NetBIOS: which of its blocks */
    struct ncb *n;                      /* the provider's copy */
    struct ncb own;                     /* that, for a protected-mode provider */
};
#define F_GIVING    0x001               /* the call to the provider has not returned */
#define F_OWED      0x002               /* the provider is to say that it has ended */
#define F_DUE       0x004               /* its VM is to be told */
#define F_HOLD      0x008               /* the critical section is held until it ends */
#define F_PM        0x010               /* from protected mode */
#define F_GONE      0x020               /* its VM has ended */
#define F_2A        0x040               /* through INT 2Ah */
#define F_KEEP      0x080               /* being cancelled */
#define F_RING0     0x100               /* a device's (VNETBIOS_Submit) */
#define F_RM        0x200               /* a real-mode NetBIOS has it */
#define F_WAITS     0x400               /* no-wait for the provider only: the program waits here */

static vu32 lana_proc[NLANA];           /* each LANA's registered provider (its entry) */
static vu32 pm_mask;                    /* LANAs of protected-mode providers */
static vu32 v86_mask;                   /* LANAs of the real-mode NetBIOS, as Enum says */
static vu32 found_mask;                 /* those it answered for at the start */
static vu32 area;                       /* the offset of struct mine in a VM's control block */
struct mine { struct req *list; vu32 state; };
#define MINE(vm)    ((struct mine *)((vm) + area))
#define VM_ENDED    1
#define VM_PASSING  2                   /* a command handed through, the critical section held */
#define VM_LEFT     4                   /* the user did not want it ended: do not ask again */

static struct req *spare;               /* records to use again */
static struct ncb *blocks;              /* the real-mode NetBIOS's copies, in global V86 memory */
static struct req *block_of[NBLOCKS];
static vu32 post_cb;                    /* their POST routine, segment:offset */
static vu32 old2a_sel, old2a_off;       /* the protected-mode INT 2Ah before ours */
static vu32 stub5c;                     /* our INT 5Ch vector, where there was none */
static vu32 nowait = 1, fallback, redir_rto;
static vu32 heap_pages, told_heap;
static vu32 hang_ms, hang_timer, hang_vm, hang_count;

/* ---- small things ---- */

/** @brief A register block of zeros. */
static void zero(struct vregs *r)
{
    vu32 *p = (vu32 *)r, i;
    for (i = 0; i < sizeof *r / 4; i++) p[i] = 0;
}
/** @brief Bytes copied. */
static void copy(void *to, const void *from, vu32 n)
{
    vu8 *t = to;
    const vu8 *f = from;
    while (n--) *t++ = *f++;
}
static vu32 cur_vm(void)
{
    struct vregs r;
    zero(&r); vmm_get_cur_vm(&r);
    return r.ebx;
}
static vu32 sys_vm(void)
{
    struct vregs r;
    zero(&r); vmm_get_sys_vm(&r);
    return r.ebx;
}
static void crit(int begin)
{
    struct vregs r;
    zero(&r);
    if (begin) { r.ecx = CRIT_FLAGS; vmm_begin_crit(&r); }
    else vmm_end_crit(&r);
}
/** @brief A setting of [386Enh], by one of the profile services. */
static vu32 setting(void (__cdecl *svc)(struct vregs *), const char *key, vu32 def, vu32 decimals)
{
    struct vregs r;
    zero(&r);
    r.eax = def; r.ecx = decimals; r.edi = (vu32)key;
    svc(&r);
    return r.eax;
}
/** @brief The current VM's client registers kept and put back. */
static void client(int back, struct client_regs *save)
{
    struct vregs r;
    zero(&r);
    r.ebx = cur_vm(); r.ebp = CB_CLIENT(r.ebx);
    if (back) { r.esi = (vu32)save; vmm_restore_client(&r); }
    else { r.edi = (vu32)save; vmm_save_client(&r); }
}
/** @brief What Save_Client_State writes, and room. */
union saved { struct client_regs c; vu8 room[160]; };

/* ---- the records ---- */

/** @brief A record for a command of VM vm. @return 0: no room */
static struct req *req_new(vu32 vm, int rm)
{
    struct req *q;
    vu32 i;
    if (rm) {
        for (i = 0; i < NBLOCKS && block_of[i]; i++) ;
        if (!blocks || i == NBLOCKS) return 0;
    }
    if ((q = spare) != 0) spare = q->next;
    else if (!(q = (struct req *)vmm_heap_alloc(sizeof *q, 0))) return 0;
    q->vm = vm;
    q->flags = 0;
    q->part[0].how = q->part[1].how = 0;
    q->n = &q->own;
    if (rm) {
        q->flags = F_RM;
        q->slot = i;
        block_of[i] = q;
        q->n = blocks + i;
    }
    q->next = MINE(vm)->list;
    MINE(vm)->list = q;
    return q;
}

/** @brief A buffer given back. */
static void part_free(struct part *p)
{
    struct vregs r;
    if (p->how == 1) vmm_page_unlock(p->at, p->n, 0);
    else if (p->how == 2) { zero(&r); r.esi = p->at; v86mm_free_map(&r); }
    p->how = 0;
}

/** @brief The critical section a command held (NetAsynchFallback) left. */
static void hold_end(struct req *q)
{
    struct vregs r;
    if (!(q->flags & F_HOLD)) return;
    q->flags &= ~F_HOLD;
    if (hang_count && !--hang_count && hang_timer) {
        zero(&r); r.esi = hang_timer; hang_timer = 0;
        vmm_cancel_time_out(&r);
    }
    crit(0);
}

/** @brief A command is over: its buffers and, when nobody needs it any
 *         more, its record. */
static void req_free(struct req *q)
{
    struct req **p;
    part_free(&q->part[0]);
    part_free(&q->part[1]);
    if (q->flags & (F_GIVING | F_OWED | F_DUE | F_KEEP)) return;
    for (p = &MINE(q->vm)->list; *p; p = &(*p)->next)
        if (*p == q) { *p = q->next; break; }
    if (q->flags & F_RM) block_of[q->slot] = 0;
    q->next = spare;
    spare = q;
}

/* ---- the program's block ---- */

/** @brief Has the command a second buffer where others have a name? */
static int chained(const struct ncb *n)
{
    return kinds[n->cmd & 0x7F] == K_CHAIN;
}

/** @brief The program's block now: a selector's segment may have moved.
 *  @return 0: it is not there any more */
static struct ncb *theirs(struct req *q)
{
    if (q->flags & F_PM && !(q->flags & F_RING0)) {
        vu32 b = vmm_sel_flat(q->vm, q->sel, 0);
        if (b == ~0u) return 0;
        q->flat = ANY_VM(q->vm, b + q->off);
    }
    return (struct ncb *)q->flat;
}

/** @brief The provider's results to the program's block: everything but
 *         the command and the addresses, which are the program's. */
static void give_back(struct req *q)
{
    struct ncb *t = theirs(q), *n = q->n;
    if (!t) return;
    t->lsn = n->lsn; t->num = n->num;
    t->len = n->len;
    if (!chained(n)) copy(t->call, n->call, 16);
    copy(t->name, n->name, 16);
    t->rto = n->rto; t->sto = n->sto;
    t->lana = n->lana;
    copy(t->res, n->res, sizeof t->res);
    t->ret = n->ret;
    t->cplt = n->cplt;                  /* (last: programs wait for it) */
}

/* ---- buffers ---- */

/**
 * @brief A buffer for the provider. A device gets it flat, its pages
 *        locked; a real-mode NetBIOS gets it where every VM has it.
 * @param q the command @param i which part @param ptr the program's
 *        address (flat from a device) @param len its bytes
 * @param to the address for the provider
 * @return 0: it cannot be made ready
 */
static int part_map(struct req *q, int i, vu32 ptr, vu32 len, vu32 *to)
{
    struct part *p = &q->part[i];
    struct vregs r;
    vu32 lin, b;
    if (!ptr || !len) return 1;
    if (q->flags & F_RING0) lin = ptr;
    else if (q->flags & F_PM) {
        b = vmm_sel_flat(q->vm, ptr >> 16, 0);
        if (b == ~0u) return 0;
        lin = b + (ptr & 0xFFFF);
    } else lin = ((ptr >> 16) << 4) + (ptr & 0xFFFF);
    if (!(q->flags & F_RM)) {
        lin = ANY_VM(q->vm, lin);
        b = ((lin & 0xFFF) + len + 0xFFF) >> 12;
        if (!vmm_page_lock(lin >> 12, b, 0)) return 0;
        p->how = 1; p->at = lin >> 12; p->n = b;
        *to = lin;
        return 1;
    }
    if (lin < 0x110000 && vmm_test_global(lin, len, 0) == 1) {
        *to = (lin >> 4) << 16 | (lin & 15);        /* (every VM has it there) */
        return 1;
    }
    zero(&r);
    r.esi = ANY_VM(q->vm, lin); r.ecx = len;
    v86mm_map_pages(&r);
    if (r.eflags & VF_CF) return 0;
    p->how = 2; p->at = r.esi;
    *to = (r.edi >> 4) << 16 | (r.edi & 15);
    return 1;
}

/** @brief Does what an unknown command has for a buffer look like one? */
static int looks_real(struct req *q)
{
    if (!q->n->buf || !q->n->len) return 0;
    return !(q->flags & F_PM) || q->flags & F_RING0 || vmm_sel_flat(q->vm, q->n->buf >> 16, 0) != ~0u;
}

/** @brief A number into a text, where its # are, blanks before it. */
static void number(char *s, vu32 v)
{
    char *e;
    while (*s != '#') s++;
    for (e = s; *e == '#'; e++) ;
    do { *--e = (char)('0' + v % 10); v /= 10; } while (v && e > s);
    while (e > s) *--e = ' ';
}

/** @brief No room to map a buffer: said once, with what would do. */
static void tell_heap(vu32 vm, vu32 len)
{
    static char text[] = "A network request needs more memory than NetHeapSize= in the [386Enh] section "
                         "of SYSTEM.INI sets aside. It takes a NetHeapSize of ####.";
    struct vregs r;
    if (told_heap) return;
    told_heap = 1;
    number(text, (heap_pages + ((len + 0xFFF) >> 12)) * 4);
    zero(&r);
    r.eax = 0x1030; r.ebx = vm; r.ecx = (vu32)text;
    shell_message(&r);
}

/**
 * @brief The buffers a command has, made ready.
 * @return 0: there is no room for them
 */
static int parts(struct req *q)
{
    struct ncb *n = q->n;
    vu32 k = kinds[n->cmd & 0x7F], buf = n->buf, buf2, len;
    struct vregs r;
    if (k == K_NONE || k == K_CANCEL || (k == K_UNKNOWN && !looks_real(q))) return 1;
    /* (a program in V86 mode that waits inside a real-mode NetBIOS is
     * where its addresses mean what it says) */
    if (q->flags & F_RM && !(n->cmd & ASYNCH) && !(q->flags & (F_PM | F_RING0))) return 1;
    if (k == K_CHAIN) {
        len = *(vu16 *)n->call;
        copy(&buf2, n->call + 2, 4);
        if (!part_map(q, 1, buf2, len, (vu32 *)(n->call + 2))) goto none;
    }
    len = n->len;
    if (part_map(q, 0, buf, len, &n->buf)) return 1;
none:
    if (fallback && q->flags & F_RM && !(q->flags & (F_PM | F_RING0))) {
        /* its VM alone runs until the command ends, so that the
         * addresses stay what they are */
        part_free(&q->part[1]);
        if (k == K_CHAIN) copy(n->call + 2, &buf2, 4);
        q->flags |= F_HOLD;
        crit(1);
        if (!hang_count++) {
            hang_vm = q->vm;
            if (hang_ms && !(MINE(q->vm)->state & VM_LEFT)) {
                zero(&r); r.eax = hang_ms; r.esi = p_hung;
                vmm_time_out(&r);
                hang_timer = r.esi;
            }
        }
        return 1;
    }
    if (q->flags & F_RM) tell_heap(q->vm, len);
    return 0;
}

/** @brief A command that keeps every other VM waiting has not ended for
 *         NetAsynchTimeout seconds: end its VM? */
void __cdecl vnetbios_hung(struct vregs *r)
{
    struct vregs s;
    hang_timer = 0;
    if (!hang_count) return;
    zero(&s); vmm_slice_info(&s);
    if (s.eax <= 1 && r->ebx == hang_vm && *(vu32 *)hang_vm & VMSTAT_EXCLUSIVE) return;
    zero(&s);
    s.eax = 0x1034; s.ebx = hang_vm;
    s.ecx = (vu32)"A program waits for the network, and nothing else can run until it is done. End the program?";
    shell_sysmodal(&s);
    if (s.eax == 6) {                   /* Yes */
        vu32 vm = hang_vm;
        hang_vm = hang_count = 0;
        zero(&s); s.ebx = vm;
        vmm_nuke_vm(&s);
        return;
    }
    MINE(hang_vm)->state |= VM_LEFT;
    zero(&s); s.eax = SET_DEVICE_FOCUS; s.ebx = hang_vm; s.esi = 1;
    vmm_system_control(&s);
}

/* ---- providers ---- */

/**
 * @brief The real-mode NetBIOS called with a block in global V86 memory,
 *        in the VM that runs: its own interrupt vector, past every
 *        device's hook (this one's).
 * @return AX as it leaves it
 */
static vu32 call_rm(struct ncb *n, vu32 vec, vu32 ax)
{
    union saved s;
    struct vregs r;
    struct client_regs *c = (struct client_regs *)CB_CLIENT(cur_vm());
    vu32 at = (vu32)n;
    client(0, &s.c);
    zero(&r); vmm_nest_v86(&r);
    crit(1);
    c->eax = c->eax & ~0xFFFFu | ax;
    c->ebx = c->ebx & ~0xFFFFu | (at & 15);
    c->es = (vu16)(at >> 4);
    c->eflags &= ~EFL_DF;
    zero(&r);
    r.ecx = *(vu16 *)(vec * 4 + 2); r.edx = *(vu16 *)(vec * 4);
    vmm_build_int(&r);
    zero(&r); vmm_resume(&r);
    ax = c->eax & 0xFFFF;
    crit(0);
    zero(&r); vmm_nest_end(&r);
    client(1, &s.c);
    return ax;
}

/** @brief A command to its provider. @return AX: AL its answer */
static vu32 give(struct req *q, vu32 ax)
{
    struct vregs r;
    if (q->flags & F_RM) return call_rm(q->n, q->flags & F_2A ? 0x2A : 0x5C, ax);
    zero(&r);
    r.ebx = (vu32)q->n; r.eax = ax; r.ebp = CB_CLIENT(cur_vm());
    vxd_call_proc(lana_proc[q->n->lana], &r);
    return ax & 0xFF00 | (r.eax & 0xFF);
}

/** @brief A POST routine (sel:off, the program's mode) called in the VM
 *         that runs, as an interrupt: ES:BX the block, AL its result. */
static void post(vu32 to, int pm, vu32 sel, vu32 off, vu32 ret)
{
    union saved s;
    struct vregs r;
    struct client_regs *c = (struct client_regs *)CB_CLIENT(cur_vm());
    crit(1);
    client(0, &s.c);
    zero(&r);
    if (pm) vmm_nest(&r); else vmm_nest_v86(&r);
    c->es = (vu16)sel;
    c->ebx = off;
    c->eax = c->eax & ~0xFFu | ret;
    c->eflags &= ~EFL_DF;
    zero(&r);
    r.ecx = to >> 16; r.edx = to & 0xFFFF;
    vmm_build_int(&r);
    zero(&r); vmm_resume(&r);
    zero(&r); vmm_nest_end(&r);
    client(1, &s.c);
    crit(0);
}

/** @brief A command has ended, its VM runs (an event): the results to the
 *         program, then its POST routine. @param r EDX the record */
void __cdecl vnetbios_deliver(struct vregs *r)
{
    struct req *q = (struct req *)r->edx;
    struct ncb *t;
    vu32 to = 0, pm, sel, off, ret;
    if (!(q->flags & F_DUE)) return;
    q->flags &= ~F_DUE;
    hold_end(q);
    if (q->flags & F_GONE) { req_free(q); return; }
    t = theirs(q);
    if (t && t->cmd & ASYNCH) to = t->post;
    pm = q->flags & F_PM; sel = q->sel; off = q->off; ret = q->n->ret;
    give_back(q);
    req_free(q);                        /* (the routine may use the block again) */
    if (to) post(to, pm, sel, off, ret);
}

/** @brief A provider says that a command has ended, maybe from an
 *         interrupt, whichever VM runs. */
static void ended(struct req *q)
{
    struct vregs r;
    if (!(q->flags & F_OWED)) return;
    q->flags &= ~F_OWED;
    if (q->flags & F_GONE) {            /* (nobody to tell) */
        if (!(q->flags & F_DUE)) req_free(q);
        return;
    }
    if (q->flags & F_RING0) {
        /* a device's, at a real-mode NetBIOS: told here and now */
        struct ncb *t = (struct ncb *)q->flat;
        vu32 ret = q->n->ret;
        give_back(q);
        req_free(q);
        if (!t->post) return;
        zero(&r); r.eax = ret; r.ebx = (vu32)t;
        vxd_call_proc(t->post, &r);
        return;
    }
    zero(&r); r.ebx = q->vm; vmm_wake_vm(&r);
    if (q->flags & F_WAITS) return;
    q->flags |= F_DUE;
    zero(&r);
    r.eax = 0x1000;                     /* (a device's boost, over other VMs' time slices) */
    r.ebx = q->vm; r.ecx = 1;           /* (once its interrupts are on) */
    r.edx = (vu32)q; r.esi = p_deliver;
    vmm_priority_event(&r);
}

/** @brief The POST routine that protected-mode providers call: EBX the
 *         block they were given. */
void __cdecl vnetbios_done(struct vregs *r)
{
    ended((struct req *)(r->ebx - (vu32)&((struct req *)0)->own));
}

/** @brief The POST routine that a real-mode NetBIOS calls: a V86
 *         callback, ES:BX the block. */
void __cdecl vnetbios_rmdone(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 at = ((vu32)c->es << 4) + (c->ebx & 0xFFFF) - (vu32)blocks;
    struct vregs s;
    s = *r; vmm_simulate_iret(&s);
    if (at < NBLOCKS * sizeof(struct ncb) && !(at % sizeof(struct ncb)) && block_of[at / sizeof(struct ncb)])
        ended(block_of[at / sizeof(struct ncb)]);
}

/* ---- commands ---- */

/** @brief The VM's program waits: others run, events come, until the
 *         provider is done with a command. */
static void wait(struct req *q)
{
    union saved s;
    struct vregs r;
    volatile vu32 *f = &q->flags;
    client(0, &s.c);
    while (*f & F_OWED && !(*f & F_GONE)) {
        zero(&r); vmm_nest(&r);
        zero(&r); r.ebp = CB_CLIENT(q->vm); vmm_enable_ints(&r);
        zero(&r); vmm_resume(&r);
        zero(&r); vmm_nest_end(&r);
        if (!(*f & F_OWED)) break;
        zero(&r); vmm_release_slice(&r);
    }
    client(1, &s.c);
}

/** @brief CANCEL: the program's address of the other command becomes the
 *         one its provider knows. @return a result without asking the
 *         provider, 0: ask */
static vu32 cancel(struct req *q, struct req **target)
{
    struct req *t;
    vu32 sel = q->n->buf >> 16, off = q->n->buf & 0xFFFF;
    for (t = MINE(q->vm)->list; t; t = t->next) {
        if (t == q || t->flags & F_WAITS || !(t->flags & (F_OWED | F_DUE))) continue;
        if (q->flags & F_RING0 ? !(t->flags & F_RING0) || t->flat != q->n->buf
            : t->flags & F_RING0 || t->sel != sel || t->off != off) continue;
        if (!(t->flags & F_OWED)) return NRC_CANOCCR;   /* its end is on its way */
        t->flags |= F_KEEP;
        *target = t;
        q->n->buf = !(q->flags & F_RM) ? (vu32)t->n : ((vu32)t->n >> 4) << 16 | ((vu32)t->n & 15);
        return 0;
    }
    /* none of ours: the block itself, for the provider to say so */
    return part_map(q, 0, q->n->buf, sizeof(struct ncb), &q->n->buf) ? 0 : NRC_LOCKFAIL;
}

/** @brief A block refused here. @return AX with the code */
static vu32 refuse(struct ncb *t, vu32 ax, vu32 code)
{
    if (t) t->ret = t->cplt = (vu8)code;
    return ax & 0xFF00 | code;
}

/**
 * @brief One command, for a program of the current VM or a device.
 * @param vm the VM @param t the caller's block, flat @param sel and
 * @param off as the program has it @param flags F_PM, F_2A, F_RING0
 * @param ax the caller's AX
 * @return AX: AL the result (0 for one that is pending)
 */
static vu32 command(vu32 vm, struct ncb *t, vu32 sel, vu32 off, vu32 flags, vu32 ax)
{
    struct req *q, *target = 0;
    struct ncb *n;
    vu32 lana, k, code;
    if (!(flags & F_RING0) && MINE(vm)->state & VM_ENDED) return refuse(t, ax, NRC_LOCKFAIL);
    lana = t->lana;
    if (lana >= NLANA || !((found_mask | pm_mask) & 1u << lana)) return refuse(t, ax, NRC_BRIDGE);
    if (!(q = req_new(vm, !lana_proc[lana]))) return refuse(t, ax, NRC_LOCKFAIL);
    q->flags |= flags | F_GIVING;
    q->sel = sel; q->off = off; q->flat = (vu32)t;
    n = q->n;
    copy(n, t, sizeof *n);
    k = kinds[n->cmd & 0x7F];
    if (nowait && !(flags & F_RING0) && !(n->cmd & ASYNCH) && (k == K_CHAIN || k >= K_OUT)) {
        n->cmd |= ASYNCH;               /* (waited for here, so that other VMs run meanwhile) */
        q->flags |= F_WAITS;
    }
    if (n->cmd & ASYNCH) {
        q->flags |= F_OWED;
        n->post = q->flags & F_RM ? post_cb : p_done;
    }
    if (k == K_CANCEL) code = cancel(q, &target);
    else code = parts(q) ? 0 : NRC_LOCKFAIL;
    if (code) {
        q->flags &= ~(F_GIVING | F_OWED);
        req_free(q);
        return refuse(t, ax, code);
    }
    ax = give(q, ax);
    if (target) {
        target->flags &= ~F_KEEP;
        if (!(target->flags & (F_GIVING | F_OWED | F_DUE))) req_free(target);
    }
    if (q->flags & F_WAITS && !(ax & 0xFF)) {
        wait(q);
        ax = ax & 0xFF00 | n->ret;
    }
    q->flags &= ~F_GIVING;
    if (q->flags & F_WAITS || !(n->cmd & ASYNCH) || (ax & 0xFF && q->flags & F_OWED)) {
        /* over: waited for, or refused by the provider */
        if (!(q->flags & F_GONE)) {
            q->flags &= ~F_OWED;
            hold_end(q);
            give_back(q);
        }
        req_free(q);
    } else if (q->flags & (F_OWED | F_DUE)) give_back(q);       /* pending: the program sees that */
    else req_free(q);                   /* (it has ended meanwhile, and the program knows) */
    return ax;
}

/** @brief A program's INT 5Ch or INT 2Ah: ES:BX the block; AL the result.
 *  @param r EBX the VM, EBP its client registers */
static void from_client(struct vregs *r, vu32 flags)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    struct vregs s;
    vu32 vm = r->ebx, sel = c->es, off, flat, ax;
    if (c->eflags & EFL_VM) {
        off = c->ebx & 0xFFFF;
        flat = CB_HIGH_LINEAR(vm) + (sel << 4) + off;
    } else {
        /* (Map_Flat knows whether the offset is BX or EBX) */
        flags |= F_PM;
        s = *r;
        s.eax = (vu32)&((struct client_regs *)0)->es << 8 | (vu32)&((struct client_regs *)0)->ebx;
        vmm_map_flat(&s);
        flat = vmm_sel_flat(vm, sel, 0);
        if (s.eax == ~0u || flat == ~0u) { c->eax = c->eax & ~0xFFu | NRC_BRIDGE; return; }
        off = s.eax - flat;
        flat = ANY_VM(vm, s.eax);
    }
    ax = command(vm, (struct ncb *)flat, sel, off, flags, c->eax & 0xFFFF);
    c->eax = c->eax & ~0xFFFFu | ax;
}

/** @brief Protected-mode INT 5Ch (a callback in the vector). */
void __cdecl vnetbios_pm5c(struct vregs *r)
{
    struct vregs s = *r;
    vmm_simulate_iret(&s);
    from_client(r, 0);
}

/** @brief Protected-mode INT 2Ah: AH 1 and 4 are NetBIOS, the others go
 *         on to who had the vector. */
void __cdecl vnetbios_pm2a(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 ah = c->eax >> 8 & 0xFF;
    struct vregs s = *r;
    if (ah != 1 && ah != 4 && old2a_sel) {
        s.ecx = old2a_sel; s.edx = old2a_off;
        vmm_far_jmp(&s);
        return;
    }
    vmm_simulate_iret(&s);
    if (ah == 1 || ah == 4) { from_client(r, F_2A); return; }
    s = *r; vmm_nest_v86(&s);
    s = *r; s.eax = 0x2A; vmm_exec_int(&s);
    s = *r; vmm_nest_end(&s);
}

/** @brief A command handed through to the real-mode NetBIOS has returned. */
void __cdecl vnetbios_passed(struct vregs *r)
{
    if (!(MINE(r->ebx)->state & VM_PASSING)) return;
    MINE(r->ebx)->state &= ~VM_PASSING;
    crit(0);
}

/**
 * @brief V86 mode's INT 5Ch, or INT 2Ah with AH 1 or 4 (a hook of the
 *        interrupt's chain).
 *
 * To the real-mode NetBIOS as it is goes our own call, and what a resident
 * program under every VM (the real-mode redirector) hands it out of memory
 * all VMs have: there is nothing to translate, and inside DOS nothing may
 * wait. Then the critical section is held until it returns.
 * @param r EBX the VM, EBP its client registers; carry: on to the VM
 */
static void v86_call(struct vregs *r, vu32 flags)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 vm = r->ebx, at = ((vu32)c->es << 4) + (c->ebx & 0xFFFF), k, lin;
    struct ncb *n = (struct ncb *)(CB_HIGH_LINEAR(vm) + at);
    struct vregs s;
    int pass = 0;
    if (!(found_mask | pm_mask)) { r->eflags |= VF_CF; return; }        /* (nobody: as without this device) */
    r->eflags &= ~VF_CF;
    if (blocks && at - (vu32)blocks < NBLOCKS * sizeof(struct ncb)) { r->eflags |= VF_CF; return; }
    k = kinds[n->cmd & 0x7F];
    if (k == K_UNKNOWN && (n->cmd & 0x7F) <= 0x0F) pass = 1;    /* (no NetBIOS command: somebody's own) */
    else if (n->lana < NLANA && !lana_proc[n->lana] && found_mask & 1u << n->lana
             && vmm_test_global(at, sizeof *n, 0) == 1) {
        zero(&s); s.eflags = VF_ZF;
        dosmgr_crit(&s);
        if (!(s.eflags & VF_ZF)) {
            pass = 1;
            if (!n->rto) n->rto = (vu8)redir_rto;
        } else if (k == K_NONE || !n->buf || !n->len) pass = 1;
        else if (k != K_CANCEL && k != K_CHAIN) {
            lin = ((n->buf >> 16) << 4) + (n->buf & 0xFFFF);
            pass = vmm_test_global(lin, n->len, 0) == 1;
        }
    }
    if (!pass) { from_client(r, flags); return; }
    r->eflags |= VF_CF;
    if (MINE(vm)->state & VM_PASSING) return;
    crit(1);
    MINE(vm)->state |= VM_PASSING;
    zero(&s); s.ebx = vm; s.ebp = r->ebp; s.esi = p_passed;
    vmm_when_vm_returns(&s);
    if (s.eflags & VF_CF) { MINE(vm)->state &= ~VM_PASSING; crit(0); }
}
void __cdecl vnetbios_v865c(struct vregs *r) { v86_call(r, 0); }
void __cdecl vnetbios_v862a(struct vregs *r)
{
    vu32 ah = ((struct client_regs *)r->ebp)->eax >> 8 & 0xFF;
    if (ah == 1 || ah == 4) v86_call(r, F_2A);
    else r->eflags |= VF_CF;
}

/* ---- a VM's end ---- */

/** @brief VM vm ends: what it has pending is cancelled, no POST routine
 *         of it is called any more, and the user is told. */
static void vm_ends(vu32 vm)
{
    struct req *q, *next, *c;
    struct ncb *n;
    struct vregs r;
    vu32 any = 0, stuck = 0, ret;
    if (!vm || !area) return;
    MINE(vm)->state |= VM_ENDED;
    if (MINE(vm)->state & VM_PASSING && vm == cur_vm()) { MINE(vm)->state &= ~VM_PASSING; crit(0); }
    for (q = MINE(vm)->list; q; q = next) {
        next = q->next;
        if (q->flags & F_RING0 || q->flags & F_GONE) continue;
        any = 1;
        q->flags |= F_GONE;
        if (q->vm == cur_vm()) hold_end(q);
        else if (q->flags & F_HOLD) { q->flags &= ~F_HOLD; if (hang_count) hang_count--; }
        if (q->flags & F_OWED) {
            q->flags |= F_KEEP;
            ret = NRC_LOCKFAIL;
            /* (the record belongs to the System VM: this one's list is ending) */
            if ((c = req_new(sys_vm(), q->flags & F_RM)) != 0) {
                c->flags |= F_GONE;
                n = c->n;
                for (ret = 0; ret < sizeof *n; ret++) ((vu8 *)n)[ret] = 0;
                n->cmd = NCBCANCEL;
                n->lana = q->n->lana;
                n->buf = !(q->flags & F_RM) ? (vu32)q->n : ((vu32)q->n >> 4) << 16 | ((vu32)q->n & 15);
                if (q->flags & F_2A) c->flags |= F_2A;
                ret = give(c, 0x0100) & 0xFF;
                req_free(c);
            }
            q->flags &= ~F_KEEP;
            if (ret && ret != PENDING) stuck = 1;
        }
        /* (F_DUE: its event comes to nothing, vnetbios_deliver) */
        q->flags &= ~F_DUE;
        if (q->flags & (F_OWED | F_GIVING)) {
            /* the provider has it still: out of the list, the record
             * lasts until it is given back */
            struct req **p;
            for (p = &MINE(vm)->list; *p; p = &(*p)->next)
                if (*p == q) { *p = q->next; break; }
            q->vm = sys_vm();
            q->next = MINE(q->vm)->list;
            MINE(q->vm)->list = q;
            part_free(&q->part[0]);
            part_free(&q->part[1]);
        } else req_free(q);
    }
    if (!any) return;
    zero(&r);
    r.eax = 0x1030; r.ebx = vm;         /* (no caption: the program's title) */
    r.ecx = (vu32)(stuck ? "A program ended while the network was still working for it, and that could not be "
                           "called off. Save your work in the other programs and restart the computer."
                         : "A program ended while the network was still working for it. That has been called off.");
    shell_sysmodal(&r);
}

/** @brief May VM vm be destroyed? Not while the network works for it. */
static int vm_busy(vu32 vm)
{
    struct req *q;
    struct vregs r;
    if (!area) return 0;
    for (q = MINE(vm)->list; q && q->flags & (F_RING0 | F_GONE); q = q->next) ;
    if (!q) return 0;
    zero(&r);
    r.eax = 0x1030; r.ebx = vm;
    r.ecx = (vu32)"The network is still working for this program. End the program itself.";
    shell_message(&r);
    return 1;
}

/* ---- the services ---- */

/** @brief A protected-mode interrupt vector to a procedure of ours. */
static void pm_vector(vu32 vec, vu32 proc)
{
    struct vregs r;
    zero(&r); r.esi = proc;
    vmm_alloc_pm_cb(&r);
    if (r.eflags & VF_CF) return;
    r.ecx = r.eax >> 16; r.edx = r.eax & 0xFFFF; r.eax = vec;
    vmm_set_pm_int_vector(&r);
}

/** @brief The protected-mode INT 5Ch and 2Ah, once there is a NetBIOS:
 *         without one INT 5Ch does nothing in Windows 3.1, *vnetbios or
 *         not (VXC.386: nobody has the vector; TK50.EXE: AX stays). */
static void pm_vectors(void)
{
    static vu32 have;
    struct vregs r;
    if (have) return;
    have = 1;
    zero(&r); r.eax = 0x2A;
    vmm_get_pm_int_vector(&r);
    old2a_sel = r.ecx & 0xFFFF; old2a_off = r.edx;
    pm_vector(0x2A, p_pm2a);
    pm_vector(0x5C, p_pm5c);
}

/**
 * @brief VNETBIOS_Register: AL the LANA (0-7, or FFh: the first free one),
 *        EBX nonzero to take a real-mode LANA over, EDX the provider's NCB
 *        entry (called with EBX an NCB, AL its return code).
 * @return carry clear and EAX the LANA, or carry set (taken, none free:
 *         EAX 8, or AL out of range)
 */
static void reg(struct vregs *r)
{
    vu32 al = r->eax & 0xFF, i;
    r->eax = al;
    r->eflags |= VF_CF;
    if (al < NLANA) {
        if (lana_proc[al] || (!r->ebx && (v86_mask & (1u << al))))
            return;
        i = al;
    } else if (al == 0xFF) {
        for (i = 0; i < NLANA; i++)
            if (!(v86_mask & (1u << i)) && !lana_proc[i])
                break;
        if (i == NLANA) {
            r->eax = NLANA;
            return;
        }
    } else
        return;
    v86_mask &= ~(1u << i);
    lana_proc[i] = r->edx;
    pm_mask |= 1u << i;
    pm_vectors();
    r->eax = i;
    r->eflags &= ~VF_CF;
}

/**
 * @brief VNETBIOS_Submit: EBX a Ring-0 flat NCB (flat buffer and POST
 *        routine). A registered LANA's provider gets it as it is (EBX the
 *        NCB, EBP the current VM's client registers) and calls the POST
 *        routine itself; a real-mode NetBIOS gets a copy, as a program's.
 * @return AL the immediate return code; EBX, ESI, EDI, EBP kept
 */
static void submit(struct vregs *r)
{
    struct ncb *n = (struct ncb *)r->ebx;
    vu32 lana = n->lana;
    if (lana < NLANA && lana_proc[lana]) {
        struct vregs c = *r;
        c.ebp = CB_CLIENT(cur_vm());
        vxd_call_proc(lana_proc[lana], &c);
        r->eax = (r->eax & ~0xFFu) | (c.eax & 0xFF);
        r->ecx = c.ecx;
        r->edx = c.edx;
        return;
    }
    r->eax = r->eax & ~0xFFu | command(sys_vm(), n, 0, 0, F_RING0, 0x0100) & 0xFF;
}

/**
 * @brief VNETBIOS's services (device 0014h): 0 Get_Version, 1 Register,
 *        2 Submit, 3 Enum.
 */
void __cdecl vnetbios_service(struct vregs *r)
{
    switch (r->arg) {
    case 0:                             /* Get_Version: 3.10 (the DDB says 3.00) */
        r->eax = 0x030A;
        r->ebx = 1;
        r->eflags &= ~VF_CF;
        break;
    case 1:
        reg(r);
        break;
    case 2:
        submit(r);
        break;
    case 3:                             /* Enum: EAX the providers' LANAs, EDX real-mode ones */
        r->eax = pm_mask;
        r->edx = v86_mask;
        break;
    }
}

/* ---- the start ---- */

/** @brief [386Enh] V86ModeLanas: digits 0 to 7 with commas between them,
 *         the real-mode LANAs to be used; anything else in it: no setting. */
static void choose_lanas(void)
{
    struct vregs r;
    const char *s;
    vu32 m = 0;
    zero(&r);
    r.edi = (vu32)"V86ModeLanas";
    vmm_profile_string(&r);
    if (r.eflags & VF_CF) return;
    s = (const char *)r.edx;
    if (*s) for (;;) {
        if (*s < '0' || *s > '7') return;
        m |= 1u << (*s++ - '0');
        if (!*s) break;
        if (*s++ != ',') return;
    }
    v86_mask &= m;
}

/** @brief Sys_Critical_Init. @param found the real-mode part's answer */
static void critical_init(vu32 found)
{
    struct vregs r;
    vu32 kb;
    found_mask = v86_mask = found & 0xFF;
    zero(&r); vmm_machine_info(&r);
    kb = setting(vmm_profile_int, "NetDMASize", r.ebx & GMIF_MCA ? 32 : 0, 0);
    if (kb) { zero(&r); r.eax = (kb + 3) >> 2; vdmad_reserve(&r); }
    choose_lanas();
}

/** @brief A resident program's table of commands (INT 2Fh AX=1607h,
 *         BX=0014h, CX=0; ES:DI not 0: 128 bytes) in place of ours. */
static void ask_kinds(void)
{
    union saved s;
    struct vregs r;
    struct client_regs *c = (struct client_regs *)CB_CLIENT(cur_vm());
    client(0, &s.c);
    zero(&r); vmm_nest_v86(&r);
    c->eax = 0x1607; c->ebx = 0x14; c->ecx = 0; c->edi = 0; c->es = 0;
    zero(&r); r.eax = 0x2F; vmm_exec_int(&r);
    if (c->es || c->edi & 0xFFFF) copy(kinds, (void *)(((vu32)c->es << 4) + (c->edi & 0xFFFF)), sizeof kinds);
    zero(&r); vmm_nest_end(&r);
    client(1, &s.c);
}

/** @brief What a real-mode NetBIOS needs: blocks, room to map buffers in. */
static void real_mode_init(void)
{
    struct vregs r;
    vu32 all, most;
    heap_pages = (setting(vmm_profile_int, "NetHeapSize", 12, 0) + 3) >> 2;
    all = vmm_last_v86_page() + 1 - vmm_first_v86_page();
    most = all < 32 ? 3 : all - 32;
    if (heap_pages > 255) heap_pages = 255;
    if (heap_pages > most) heap_pages = most;
    zero(&r); r.ebx = 1 | heap_pages << 8; r.ecx = 0x10;
    v86mm_set_mapping(&r);
    hang_ms = setting(vmm_profile_fixed, "NetAsynchTimeout", 5000, 3);
    fallback = setting(vmm_profile_bool, "NetAsynchFallback", 0, 0) != 0;
    blocks = (struct ncb *)vmm_alloc_global_v86(NBLOCKS * sizeof(struct ncb), 4);       /* (at a paragraph) */
    zero(&r); r.esi = p_rmdone;
    vmm_alloc_v86_cb(&r);
    if (r.eflags & VF_CF) blocks = 0;
    post_cb = r.eax;
}

/** @brief Device_Init. */
static void device_init(void)
{
    struct vregs r;
    vu8 *stub;
    redir_rto = setting(vmm_profile_int, "NetRedirTimeout", 0, 0);
    if (redir_rto > 120) redir_rto = 120;
    redir_rto *= 2;                     /* (NetBIOS counts half seconds) */
    nowait = setting(vmm_profile_bool, "NoWaitNetIO", 0xFFFFFFFF, 0) != 0;
    area = vmm_alloc_cb_area(sizeof(struct mine), 0);
    if (!area) return;
    ask_kinds();
    if (found_mask) real_mode_init();
    if (found_mask) pm_vectors();
    zero(&r); r.eax = 0x2A; r.esi = p_v862a; vmm_hook_v86_int(&r);
    zero(&r); r.eax = 0x5C; r.esi = p_v865c; vmm_hook_v86_int(&r);
    /* no NetBIOS in real mode, no vector: an IRET (0:0 would run whatever
     * lies at address 0) */
    zero(&r); r.eax = 0x5C;
    vmm_get_v86_int_vector(&r);
    if (r.ecx & 0xFFFF || r.edx & 0xFFFF) return;
    if (!(stub = (vu8 *)vmm_alloc_global_v86(1, 0))) return;
    stub[0] = 0xCF;
    stub5c = (vu32)stub;
    zero(&r); r.eax = 0x5C; r.ecx = stub5c >> 4; r.edx = stub5c & 15;
    vmm_set_v86_int_vector(&r);
}

/** @brief The control procedure: EAX the message, EBX the VM; at
 *         Sys_Critical_Init EDX the real-mode part's answer. */
void __cdecl vnetbios_control(struct vregs *r)
{
    struct vregs s;
    r->eflags &= ~VF_CF;
    switch (r->eax) {
    case SYS_CRITICAL_INIT:
        critical_init(r->edx);
        break;
    case DEVICE_INIT:
        device_init();
        break;
    case SYS_VM_TERMINATE:
    case VM_TERMINATE:
    case VM_NOT_EXECUTEABLE:
    case CLOSE_VM_NOTIFY:
        vm_ends(r->ebx);
        break;
    case QUERY_DESTROY:
        if (vm_busy(r->ebx)) r->eflags |= VF_CF;
        break;
    case SYS_CRITICAL_EXIT:
        if (stub5c) { zero(&s); s.eax = 0x5C; vmm_set_v86_int_vector(&s); }
        break;
    }
}
