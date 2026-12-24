/**
 * @file vxu.c
 * @brief VXU.386, a probe VxD of w16's own (test only): asks VTDI.386, the
 *        timers, events and transport list of TCP/IP-32 for Windows for
 *        Workgroups 3.11, everything its callers may (tests/smb/vtdicmp.sh;
 *        ARCHITECTURE.md 12.33).
 *
 * "device=vxu.386": the list at Device_Init, the rest at Init_Complete. To
 * COM1, every line starting "VXU "; addresses are named, times rounded, so
 * that two drivers' logs compare.
 */
#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

void __cdecl vmm_time(struct vregs *r);
void __cdecl vmm_cur_vm(struct vregs *r);
void __cdecl vmm_sys_vm(struct vregs *r);
void __cdecl vmm_time_out(struct vregs *r);
void __cdecl td_version(struct vregs *r);
vu32 __cdecl td_start(void *t, vu32 ms, void *proc, vu32 arg);
vu32 __cdecl td_stop(void *t);
vu32 __cdecl td_schedule(void *e, vu32 arg);
vu32 __cdecl td_cancel(void *e);
vu32 __cdecl td_block(void *b);
vu32 __cdecl td_signal(void *b, vu32 result);
vu32 __cdecl td_register(const char *name, void *table);
vu32 __cdecl td_block1(void *b);
vu32 __cdecl td_lookup(const char *name, vu32 *entry);
extern vu32 p_raw;

/** a timer or event, as its callers keep it, with a guard behind */
struct tmr { vu32 w[6], guard; };
/** what a waiter waits for */
struct blk { vu32 status, flag; };

static struct tmr ta, tb, tc;
static struct blk bl;
static vu32 calls, last_arg, started, sysvm, order, again;
static struct tmr *last;

/** @brief A character to COM1. @param c it */
static void putc_(int c)
{
    int i;
    for (i = 0; i < 100000 && !(inb(0x3FD) & 0x20); i++) ;
    outb(0x3F8, c);
}
/** @brief A string. @param s it */
static void puts_(const char *s) { while (*s) putc_(*s++); }
/** @brief A number in hexadecimal. @param v it */
static void hex(vu32 v)
{
    int n = 28;
    while (n && !(v >> n)) n -= 4;
    for (; n >= 0; n -= 4) putc_("0123456789ABCDEF"[(v >> n) & 15]);
}
/** @brief A line's start. @param s what is asked */
static void line(const char *s) { puts_("\r\nVXU "); puts_(s); }
/** @brief A number with its name. @param s the name @param v it */
static void num(const char *s, vu32 v) { putc_(' '); puts_(s); putc_(' '); hex(v); }
/** @brief The registers, all 0. @param r them */
static void zero(struct vregs *r)
{
    vu32 i;
    for (i = 0; i < sizeof(*r) / 4; i++) ((vu32 *)r)[i] = 0;
}
/** @brief Milliseconds since Windows started. @return them */
static vu32 now(void)
{
    struct vregs r;
    zero(&r); vmm_time(&r);
    return r.eax;
}
/** @brief The current VM. @return its handle */
static vu32 cur(void)
{
    struct vregs r;
    zero(&r); vmm_cur_vm(&r);
    return r.ebx;
}

/** @brief A timer's procedure: what it is given. @param t the timer
 *  @param arg its argument */
static void __cdecl proc(struct tmr *t, vu32 arg)
{
    vu32 ms = now() - started;
    calls++; last = t; last_arg = arg;
    line("  called:"); num("argument", arg);
    puts_(t == &ta ? " A" : t == &tb ? " B" : t == &tc ? " C" : " ?");
    num("event", t->w[3]); num("time-out", t->w[5]); num("in the system VM", cur() == sysvm);
    /* (a tick's grain, and what a busy machine adds) */
    num("early", ms + 60 < order);
    if (again) { again--; num("again", td_start(t, 60, proc, arg + 1) != 0); }
}
/** @brief One that ends a wait. @param t @param arg the result */
static void __cdecl wake(struct tmr *t, vu32 arg) { calls++; last = t; td_signal(&bl, arg); }
/** @brief The VMM's own time-out, not by way of VTDI: ends a wait. */
void __cdecl vxu_raw(struct vregs *r) { (void)r; td_signal(&bl, 0x99); }

/** @brief A structure's fields, as the caller finds them. @param t it */
static void fields(struct tmr *t, vu32 pr)
{
    num("0", t->w[0]); num("procedure kept", t->w[1] == pr); num("argument", t->w[2]);
    num("event", t->w[3] != 0); num("10", t->w[4]); num("time-out", t->w[5] != 0); num("guard", t->guard);
}
/** @brief Clear one as callers do. @param t it @param p its procedure */
static void clear(struct tmr *t, void *p)
{
    t->w[0] = 0x1111; t->w[1] = (vu32)p; t->w[2] = 0; t->w[3] = 0; t->w[4] = 0x4444; t->w[5] = 0; t->guard = 0x7777;
}
/** @brief Let Windows run on. @param ms so long */
static void pass(vu32 ms)
{
    struct vregs r;
    bl.status = bl.flag = 0;
    zero(&r); r.eax = ms; r.esi = p_raw;
    vmm_time_out(&r);
    if (td_block(&bl) != 0x99) line("  the wait ended otherwise");
}

/** @brief The version and the list of transports. */
static void list(void)
{
    static const char n1[] = "TEST", n2[] = "TEST", n3[] = "test", n4[] = "TES", n5[] = "TESTS", n6[] = "";
    static vu32 t1[4], t3[4];
    vu32 e, r, x;
    struct vregs v;
    zero(&v); v.eax = 0x55550000; v.eflags |= VF_CF;
    td_version(&v);
    line("version"); num("ax", v.eax); num("carry", v.eflags & VF_CF);
    r = td_register(n1, t1);
    line("register TEST"); num("entry", r != 0); num("name kept", ((vu32 *)r)[0] == (vu32)n1); num("table kept", ((vu32 *)r)[1] == (vu32)t1);
    line("again"); num("", td_register(n2, t3));
    line("test"); num("entry", td_register(n3, t3) != 0);
    x = td_lookup(n2, &e);
    line("look up TEST"); num("its table", x == (vu32)t1); num("its entry", e == r);
    line("look up test"); num("its table", td_lookup(n3, &e) == (vu32)t3); num("next entry", e == r + 8);
    line("look up TES"); num("", td_lookup(n4, &e));
    line("look up TESTS"); num("", td_lookup(n5, &e));
    line("look up nothing"); num("", td_lookup(n6, &e));
    x = td_lookup("MSTCP", &e);
    line("look up MSTCP"); num("there", x != 0); num("first", e == r - 8);
}

/** @brief Timers, events, waiting. */
static void timers(void)
{
    struct vregs v;
    struct client_regs *c;
    vu32 r, t, fl;
    zero(&v); vmm_sys_vm(&v); sysvm = v.ebx;
    line("interrupts in the VM"); c = (struct client_regs *)((vu32 *)cur())[2]; num("", c->eflags >> 9 & 1);
    fl = c->eflags; c->eflags |= 0x200;

    line("a timer, 100 ms"); clear(&ta, 0); order = 100; started = now();
    r = td_start(&ta, 100, proc, 0xA1); num("handle kept", r != 0 && r == ta.w[5]); fields(&ta, (vu32)proc);
    pass(300); line(" after:"); fields(&ta, (vu32)proc); num("calls", calls);
    line("stop it"); num("", td_stop(&ta));

    line("stop a running one"); clear(&ta, 0); calls = 0; r = td_start(&ta, 100, proc, 0xA2);
    num("its handle", td_stop(&ta) == r); fields(&ta, (vu32)proc); num("again", td_stop(&ta));
    pass(300); num("calls", calls);

    line("start it twice"); clear(&ta, 0); calls = 0; order = 100; started = now();
    r = td_start(&ta, 100, proc, 0xA3); num("other handle", td_start(&ta, 200, proc, 0xA4) != r);
    pass(500); num("calls", calls);

    line("from its own procedure"); clear(&ta, 0); calls = 0; again = 3; order = 0; started = now();
    td_start(&ta, 60, proc, 0xB0); pass(700); num("calls", calls);

    line("0 ms"); clear(&ta, 0); calls = 0; started = now(); r = td_start(&ta, 0, proc, 0xA5); num("handle", r != 0); num("at once", calls);
    pass(200); num("calls", calls);

    line("three timers"); clear(&ta, 0); clear(&tb, 0); clear(&tc, 0); calls = 0; order = 0;
    td_start(&ta, 300, proc, 1); td_start(&tb, 100, proc, 2); td_start(&tc, 200, proc, 3); pass(600); num("calls", calls);

    line("an event"); clear(&ta, proc); calls = 0; started = now();
    r = td_schedule(&ta, 0xE1); num("handle kept", r != 0 && r == ta.w[3]); num("at once", calls); fields(&ta, (vu32)proc);
    line(" again"); num("the event", td_schedule(&ta, 0xE2) == (vu32)&ta); fields(&ta, (vu32)proc);
    pass(100); line(" after:"); fields(&ta, (vu32)proc); num("calls", calls);

    line("cancel one"); clear(&ta, proc); calls = 0; r = td_schedule(&ta, 0xE3); num("its handle", td_cancel(&ta) == r); num("event", ta.w[3]);
    num("again", td_cancel(&ta)); pass(100); num("calls", calls);
    line("stop an event"); clear(&ta, proc); calls = 0; r = td_schedule(&ta, 0xE4); num("its handle", td_stop(&ta) == r); num("event", ta.w[3]);
    pass(100); num("calls", calls);

    line("three events"); clear(&ta, proc); clear(&tb, proc); clear(&tc, proc); calls = 0;
    td_schedule(&tc, 3); td_schedule(&ta, 1); td_schedule(&tb, 2); pass(100); num("calls", calls);

    line("signalled before"); bl.status = bl.flag = 0;
    num("signal", td_signal(&bl, 0x12345678) == (vu32)&bl); num("flag the block", bl.flag == (vu32)&bl);
    num("wait", td_block(&bl)); num("wait 9", td_block1(&bl)); num("flag still", bl.flag != 0);
    line("twice"); td_signal(&bl, 5); num("wait", td_block(&bl));

    line("wait 9 for a timer"); clear(&tb, 0); bl.status = bl.flag = 0; t = now();
    td_start(&tb, 200, wake, 0x42); num("", td_block1(&bl)); t = now() - t; num("early", t < 140); num("late", t > 2000);

    line("interrupts off in the VM"); clear(&ta, 0); calls = 0; order = 0;
    c->eflags &= ~0x200; td_start(&ta, 60, proc, 0xD1);
    pass(300); num("calls", calls); num("interrupts", c->eflags >> 9 & 1); fields(&ta, (vu32)proc);
    line(" on"); c->eflags |= 0x200; pass(200); num("calls", calls); fields(&ta, (vu32)proc);
    line(" stopped meanwhile"); clear(&ta, 0); calls = 0;
    c->eflags &= ~0x200; td_start(&ta, 60, proc, 0xD2); pass(300); num("calls", calls);
    num("stop", td_stop(&ta) != 0); fields(&ta, (vu32)proc); c->eflags |= 0x200; pass(200); num("calls", calls);
    line(" an event"); clear(&ta, proc); calls = 0; c->eflags &= ~0x200; td_schedule(&ta, 0xD3); pass(200); num("calls", calls);
    c->eflags |= 0x200; pass(200); num("calls", calls);
    c->eflags = c->eflags & ~0x200 | fl & 0x200;
    line("end\r\n");
}

/** @brief The control messages. @param r EAX the message */
void __cdecl vxu_control(struct vregs *r)
{
    if (r->eax == DEVICE_INIT) list();
    if (r->eax == INIT_COMPLETE) timers();
    r->eflags &= ~VF_CF;
}
