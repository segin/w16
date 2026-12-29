/**
 * @file main.c
 * @brief IFSMGR.386: start and end, the API, small things (ARCHITECTURE.md
 * 12.52).
 */
#include "ifs.h"

vu32 sys_vm = 0, printtime = 45, debug = 0;
static struct event poll_event = { 0 };
vu32 ended = 0;
static vu32 hooked = 0;

/* ---- small things ---- */

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

/** @brief Text for COM1 with [IfsMgr] Debug=1. */
void dbg(const char *s)
{
    int i;
    if (!debug)
        return;
    for (; *s; s++) {
        for (i = 0; i < 100000 && !(inb(0x3FD) & 0x20); i++) ;
        outb(0x3F8, *s);
    }
}
void dbgx(vu32 v)
{
    char s[10];
    int i;
    for (i = 0; i < 8; i++)
        s[i] = "0123456789ABCDEF"[v >> (28 - 4 * i) & 15];
    s[8] = ' ';
    s[9] = 0;
    dbg(s);
}

static void movs(void *d, const void *s, vu32 n);
#pragma aux movs = "mov edx, ecx" "shr ecx, 2" "rep movsd" "mov ecx, edx" "and ecx, 3" "rep movsb" \
    parm [edi] [esi] [ecx] modify exact [edi esi ecx edx];
static void stos(void *d, vu32 n);
#pragma aux stos = "xor eax, eax" "mov edx, ecx" "shr ecx, 2" "rep stosd" "mov ecx, edx" "and ecx, 3" "rep stosb" \
    parm [edi] [ecx] modify exact [edi ecx edx eax];
void copy(void *d, const void *s, vu32 n) { movs(d, s, n); }
void zero(void *d, vu32 n) { stos(d, n); }
vu32 len(const char *s)
{
    vu32 n = 0;
    while (s[n])
        n++;
    return n;
}
char up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
int same(const char *a, const char *b)
{
    while (*a && up(*a) == up(*b))
        a++, b++;
    return up(*a) == up(*b);
}
vu32 cur_vm(void)
{
    struct vregs r;
    r.eflags = 0;
    vmm_get_cur_vm(&r);
    return r.ebx;
}

/** @brief A real-mode address (segment << 16 | offset) of a VM's, where it is
 * found whichever VM runs. */
vu8 *low(vu32 vm, vu32 addr)
{
    return (vu8 *)(CB_HIGH_LINEAR(vm) + (addr >> 16 << 4) + (addr & 0xFFFF));
}

/** @brief Service 3Ah: a drive (0 = A:). @param out CL what it is: 80h a hard
 * disk, EDX our record of it @return 11h for a hard disk of DOS's, else 0: for a
 * network's too, as there is none (VXX's svcs) */
vu32 __cdecl drive_info(vu32 drive, vu32 *out)
{
    vu8 *d = dos.ok ? cds_of(sys_vm, drive) : 0;
    out[0] = 0;
    out[1] = (vu32)&drives[drive];
    if (d && drive >= 2 && (R16(d + CDS_FLAGS) & (CDSF_NET | CDSF_USED)) == CDSF_USED) {
        out[0] = 0x80;
        return 0x11;
    }
    return 0;
}

/** @brief The API, for V86 mode: AX 2: DL a drive; back CL what it is, BX:DX
 * its record. Others: AX FFFFh and carry. */
void __cdecl ifs_api(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 out[2], d = c->edx & 0xFF;
    if ((c->eax & 0xFFFF) != 2 || d >= NDRIVE) {
        R16(&c->eax) = 0xFFFF;
        c->eflags |= VF_CF;
        return;
    }
    drive_info(d, out);
    *(vu8 *)&c->ecx = (vu8)out[0];
    R16(&c->edx) = (vu16)out[1];
    R16(&c->ebx) = (vu16)(out[1] >> 16);
    R16(&c->eax) = 0;
    c->eflags &= ~VF_CF;
}

/** @brief Twice a second: volumes nobody uses, print jobs that have ended. */
static void __cdecl poll(struct event *e, ioreq *p)
{
    svc_fillheap();
    if (!ended) {
        print_poll();
        vol_poll();
        svc_sched(e, 500);
    }
    svc_freereq(p);
}

static vu32 number(const char *key, vu32 def)
{
    struct vregs r;
    r.eax = def;
    r.esi = (vu32)"IfsMgr";
    r.edi = (vu32)key;
    r.eflags = 0;
    vmm_profile_dec(&r);
    return r.eax;
}

static int hook(vu32 n, vu32 proc)
{
    struct vregs r;
    r.eax = n;
    r.esi = proc;
    r.eflags = 0;
    vmm_hook_v86_int(&r);
    return !(r.eflags & VF_CF);
}

/** @brief Nuke_VM is ours (ifsd.asm says why); Close_VM came with 3.11. */
static void hook_nuke(void)
{
    struct vregs r;
    r.eflags = 0;
    vmm_version(&r);
    if ((r.eax & 0xFFFF) < 0x030B)
        return;
    r.eax = 0x0001002E;
    r.esi = p_nuke_vm;
    r.eflags = 0;
    vmm_hook_service(&r);
    if (!(r.eflags & VF_CF))
        nuke_vm_prev = r.esi;
}

/** @brief Windows ends: all connections go. */
static void end(void)
{
    if (ended)
        return;
    net_end(ANY_PROVIDER);
    local_end();
    ended = 1;
}

/** @brief The control procedure. */
void __cdecl ifs_control(struct vregs *r)
{
    struct vregs q;
    q.eflags = 0;
    r->eflags &= ~VF_CF;
    if (debug > 1) {
        dbg("IFS control "); dbgx(r->eax); dbgx(r->ebx); dbg("\r\n");
    }
    switch (r->eax) {
    case SYS_CRITICAL_INIT:
        vmm_get_sys_vm(&q);
        sys_vm = q.ebx;
        serv_start();
        break;
    case DEVICE_INIT:
        debug = number("Debug", 0);
        q.eax = dos_start();
        if (!dos.helper) {              /* no network then, as with Microsoft's; Windows starts */
            if (debug)
                dbg("IFS no helper\r\n");
            r->eflags |= VF_CF;
            break;
        }
        printtime = number("PRINTBUFTIME", 45);
        if (!printtime || printtime > 0xFFFF)
            printtime = 45;
        if (q.eax && hook(0x21, p_int21) && hook(0x2A, p_int2a) && hook(0x2F, p_int2f) && hook(0x17, p_int17))
            hooked = 1;
        hook_nuke();
        local_init();
        poll_event.fn = poll;
        poll_event.flags = EV_REQUEST;
        svc_sched(&poll_event, 500);
        break;
    case INIT_COMPLETE:
        svc_fillheap();
        if (hooked)
            local_start();
        break;
    case VM_INIT:
        if (hooked)
            net_new_vm(r->ebx);
        break;
    case VM_NOT_EXECUTEABLE:
    case DESTROY_VM:
        if (r->ebx != sys_vm) {
            files_of_vm(r->ebx);
            mail_process_end(r->ebx, 0);
        }
        break;
    case SYS_VM_TERMINATE:
        end();
        break;
    case SYSTEM_EXIT:
    case SYS_CRITICAL_EXIT:
        ended = 1;
        local_last();
        break;
    }
}
