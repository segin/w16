/**
 * @file vxf.c
 * @brief VXF.386, a probe VxD (w16's own, test only): devices' events and how
 * they go with time-outs, nested execution and the critical section
 * (ARCHITECTURE.md 12.43; tests/vxfprobe.sh). The same questions at
 * Device_Init, at Init_Complete and in running Windows, from a time-out;
 * lines beginning "VXF" on COM1.
 *
 * An event writes its letter into a list, a small letter for carry set; "!"
 * stands where a call came back, so what is before it was called at once.
 */
#include "w16vxd.h"
#pragma data_seg("_TEXT", "CODE")

typedef struct vregs R;
void __cdecl v_cur_vm(R *r); void __cdecl v_reenter(R *r); void __cdecl v_sched_global(R *r); void __cdecl v_sched_vm(R *r);
void __cdecl v_call_global(R *r); void __cdecl v_call_vm(R *r); void __cdecl v_call_prio(R *r); void __cdecl v_cancel_prio(R *r);
void __cdecl v_ints_on(R *r); void __cdecl v_ints_off(R *r); void __cdecl v_begin_crit(R *r); void __cdecl v_end_crit(R *r);
void __cdecl v_time_out(R *r); void __cdecl v_nest(R *r); void __cdecl v_resume(R *r); void __cdecl v_nest_end(R *r);
void __cdecl v_save(R *r); void __cdecl v_restore(R *r); void __cdecl v_machine(R *r); void __cdecl v_crit_no_block(R *r);
extern vu32 p_event, p_later;
typedef void (__cdecl *SVC)(R *);

int outp(int port, int v);
int inp(int port);
#pragma intrinsic(outp, inp)
static void ch(char c) { while (!(inp(0x3FD) & 0x20)) ; outp(0x3F8, c); }
static void str(const char *s) { while (*s) ch(*s++); }
static void hex(vu32 v, int d) { while (d--) ch("0123456789ABCDEF"[v >> 4 * d & 15]); }
static void zero(void *p, vu32 n) { vu8 *a = p; while (n--) *a++ = 0; }

static char list[80];
static vu32 nlist, evflags, evreenter, ebp_client;
static void mark(char c) { if (nlist < sizeof list - 1) { list[nlist++] = c; list[nlist] = 0; } }
static vu32 cur(void) { R r; zero(&r, sizeof r); v_cur_vm(&r); return r.ebx; }
static vu32 reenter(void) { R r; zero(&r, sizeof r); v_reenter(&r); return r.ecx; }
static void with(SVC f, vu32 eax, vu32 ecx, vu32 edx, vu32 edi, R *r)
{
    zero(r, sizeof *r);
    r->eax = eax; r->ebx = cur(); r->ecx = ecx; r->edx = edx; r->edi = edi; r->esi = p_event;
    r->ebp = CB_CLIENT(r->ebx);
    f(r);
}
/** @brief An event. '2' asks for a global one, 'g'. */
void __cdecl f_event(R *r)
{
    R x;
    char c = (char)r->edx;
    evflags |= r->eflags & VF_IF ? 2 : 1;
    evreenter = reenter();
    ebp_client = r->ebp == CB_CLIENT(cur());
    mark(r->eflags & VF_CF ? (char)(c | 32) : c);
    if (c == '2') with(v_sched_global, 0, 0, 'G', 0, &x);
}
static const char *where;
/** @brief What the list has now, and that a new one begins. */
static void show(const char *what)
{
    str("VXF "); str(where); str(" "); str(what); str(": "); str(list);
    if (evflags) { str(" if"); hex(evflags, 1); str(" re"); hex(evreenter, 1); str(" ebp"); hex(ebp_client, 1); }
    str("\r\n");
    nlist = 0; list[0] = 0; evflags = 0;
}
static void pump(void)                  /* what waits runs: nothing nested */
{
    R r;
    with(v_nest, 0, 0, 0, 0, &r); with(v_resume, 0, 0, 0, 0, &r); with(v_nest_end, 0, 0, 0, 0, &r);
}
static void prio(const char *what, vu32 flags, vu32 ms)
{
    R r;
    with(v_call_prio, 0, flags, 'P', ms, &r);
    mark('!'); mark(r.esi ? 'h' : '0');
    show(what);
}
static void questions(const char *w)
{
    static struct client_regs keep;
    R r;
    where = w;
    str("VXF "); str(w); str(" reenter "); hex(reenter(), 1);
    zero(&r, sizeof r); r.ebx = cur(); v_crit_no_block(&r);
    str(" crit cf"); hex(r.eflags & 1, 1); str(" ebx"); hex(r.ebx == cur(), 1);
    str(" client if"); hex(((struct client_regs *)CB_CLIENT(cur()))->eflags >> 9 & 1, 1);
    str(" v86 "); hex(((struct client_regs *)CB_CLIENT(cur()))->eflags >> 17 & 1, 1); str("\r\n");
    with(v_save, 0, 0, 0, (vu32)&keep, &r);
    with(v_ints_on, 0, 0, 0, 0, &r);

    /* the order */
    with(v_sched_vm, 0, 0, '1', 0, &r); with(v_sched_vm, 0, 0, '2', 0, &r);
    with(v_sched_global, 0, 0, 'A', 0, &r); with(v_sched_global, 0, 0, 'B', 0, &r);
    mark('!');
    pump();
    mark('.');
    show("vm 1 2 (2 asks for G), global A B, nested");

    /* at once? */
    with(v_call_global, 0, 0, 'C', 0, &r); mark('!'); mark(r.esi ? 'h' : '0'); show("call global");
    with(v_call_vm, 0, 0, 'V', 0, &r); mark('!'); mark(r.esi ? 'h' : '0'); show("call vm");
    prio("priority 0", 0, 1);
    prio("priority 1", 1, 1);
    prio("priority 2", 2, 1);
    prio("priority 60", 0x60, 1);
    prio("priority 8", 8, 1); pump(); show("... nested");
    prio("priority 9", 9, 1); pump(); show("... nested");
    with(v_begin_crit, 0, 0, 0, 0, &r);
    prio("critical, 0", 0, 1);
    prio("critical, 2", 2, 1); pump(); show("... nested");
    with(v_end_crit, 0, 0, 0, 0, &r); mark('e'); pump(); show("... left, nested");

    /* interrupts off in the VM */
    with(v_ints_off, 0, 0, 0, 0, &r);
    with(v_sched_vm, 0, 0, 'V', 0, &r); with(v_sched_global, 0, 0, 'G', 0, &r); pump(); show("ints off: vm V, global G, nested");
    prio("ints off, 0", 0, 1);
    prio("ints off, 1", 1, 1); pump(); show("... nested");
    with(v_ints_on, 0, 0, 0, 0, &r); mark('o'); pump(); show("... on, nested");
    zero(&r, sizeof r); r.ebx = cur(); r.ebp = CB_CLIENT(r.ebx); r.esi = (vu32)&keep; v_restore(&r);
    str("VXF "); str(w); str(" client if"); hex(((struct client_regs *)CB_CLIENT(cur()))->eflags >> 9 & 1, 1); str("\r\n");
}
static void later(vu32 ms, vu32 ref) { R r; zero(&r, sizeof r); r.eax = ms; r.edx = ref; r.esi = p_later; v_time_out(&r); }
/** @brief Time-outs: two at the same moment, then the questions again. */
void __cdecl f_later(R *r)
{
    vu32 what = r->edx;
    if (what <= 2) {
        str("VXF time-out "); hex(what, 1); str(" if"); hex(r->eflags >> 9 & 1, 1); str(" cf"); hex(r->eflags & 1, 1);
        str(" re"); hex(reenter(), 1); str(" ebp"); hex(r->ebp == CB_CLIENT(cur()), 1); str("\r\n");
        if (what == 2) later(300, 3);
        return;
    }
    if (what == 3) questions("windows");
}
void __cdecl f_control(R *r)
{
    vu32 msg = r->eax, fl = r->eflags;
    R m;
    r->eflags &= ~VF_CF;
    if (msg == SYS_CRITICAL_INIT) { outp(0x3FB, 0x83); outp(0x3F8, 1); outp(0x3F9, 0); outp(0x3FB, 3); outp(0x3F9, 0); }
    if (msg <= SYSTEM_EXIT + 1) { str("VXF message "); hex(msg, 1); str(" if"); hex(fl >> 9 & 1, 1); str(" re"); hex(reenter(), 1); str("\r\n"); }
    if (msg == DEVICE_INIT) {
        zero(&m, sizeof m); v_machine(&m);
        str("VXF machine eax "); hex(m.eax, 8); str(" ebx "); hex(m.ebx, 8); str(" edx "); hex(m.edx, 8); str("\r\n");
        questions("init");
    }
    if (msg == INIT_COMPLETE) { questions("complete"); later(4000, 1); later(4000, 2); }
}
