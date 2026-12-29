/**
 * @file vxx.c
 * @brief VXX.386, a probe VxD of w16's own (test only): what Windows for
 * Workgroups' file system manager (IFSMGR) answers to another driver, to
 * compare Microsoft's and w16's (tests/smb/ifscmp.sh). To COM1 at
 * Init_Complete and in the first seconds after it, each line starting
 * "VXX ". Addresses are not shown, only what they point at.
 *
 * [386Enh] VXXLog=1: INT 21h AH=5Eh and 5Fh of programs as well, and critical
 * errors (INT 24h), on the way in (lines "VXX 21", not compared): which of them
 * WFWNET.DRV and NETAPI.DLL use. VXXLog=2: only these.
 * VXXLog=4 (tests/scripts/smbcli/svcs.txt): what the handlers given to services
 * 2Ah and 2Bh are called with, and, when a program calls INT 21h AX=FE01h
 * with drives connected, service 3Ah; with AX=FE02h, where events run.
 */
#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];
vu32 cli_(void);
void sti_(vu32 f);
#pragma aux cli_ = "pushfd" "pop eax" "cli" value [eax] modify exact [eax];
#pragma aux sti_ = "push eax" "popfd" parm [eax] modify exact [];

void __cdecl vmm_get_sys_vm(struct vregs *r);
void __cdecl vmm_hook_v86_int(struct vregs *r);
void __cdecl vmm_map_flat(struct vregs *r);
void __cdecl vmm_time(struct vregs *r);
void __cdecl vmm_profile_dec(struct vregs *r);
void __cdecl vxx_call(struct vregs *r, vu32 service, vu32 *args);
void __cdecl vmm_get_cur_vm(struct vregs *r);
static void late(void);
void __cdecl vmm_hook_service(struct vregs *r);
extern vu32 p_net, old_net;
extern vu32 p_int21, p_int24, p_early, p_early2, p_path, old_early, old_path;
static vu32 log_ = 0;

static struct vregs q = { 1 };          /* the registers of the last call */

static void put(char c)
{
    int i;
    for (i = 0; i < 100000 && !(inb(0x3FD) & 0x20); i++) ;
    outb(0x3F8, c);
}
static void text(const char *s) { while (*s) put(*s++); }
static void hex(vu32 v, int n)
{
    while (n--)
        put("0123456789abcdef"[v >> n * 4 & 15]);
}
static void line(const char *s) { text("\r\nVXX "); text(s); }
static void item(const char *s, vu32 v, int n) { put(' '); text(s); put(' '); hex(v, n); }
static void bytes(const vu8 *p, vu32 n) { put(' '); while (n--) hex(*p++, 2); }

/** @brief IFSMGR's service n with up to six arguments. @return EAX; the others in q */
static vu32 call(vu32 n, vu32 a, vu32 b, vu32 c, vu32 d, vu32 e, vu32 f)
{
    vu32 arg[6];
    struct vregs r;
    arg[0] = a; arg[1] = b; arg[2] = c; arg[3] = d; arg[4] = e; arg[5] = f;
    r.eax = 0x11111111;
    r.ebx = 0x22222222;
    r.ecx = 0x33333333;
    r.edx = 0x44444444;
    r.esi = 0x55555555;
    r.edi = 0x66666666;
    vxx_call(&r, n, arg);
    q = r;
    return q.eax;
}
#define call0(n) call(n, 0, 0, 0, 0, 0, 0)
#define call1(n, a) call(n, (vu32)(a), 0, 0, 0, 0, 0)
#define call2(n, a, b) call(n, (vu32)(a), (vu32)(b), 0, 0, 0, 0)
#define call3(n, a, b, c) call(n, (vu32)(a), (vu32)(b), (vu32)(c), 0, 0, 0)

static vu32 now(void)
{
    struct vregs r;
    r.eflags = 0;
    vmm_time(&r);
    return r.eax;
}

/** @brief A request block of an event's, without addresses. */
static void block(const vu8 *p)
{
    vu32 i;
    for (i = 0; i < 0x30; i += 4) {
        vu32 v = *(const vu32 *)(p + i);
        if (i == 8)
            v &= 0xFFFF0000;            /* (the program's PSP) */
        put(' ');
        if (v >= 0x80000000 && v < 0xFFFF0000)
            text("addr");
        else
            hex(v, 8);
    }
}

/* ---- events and waiting ---- */

struct event {
    vu32 r0, handle, r8;
    void (__cdecl *fn)(struct event *e, void *req);
    vu32 ctx, flags, spare[2];
};
static struct event ev[8] = { 1 };
static vu32 started = 0, order = 0;

static void show_event(struct event *e, const char *what)
{
    line("event ");
    hex(e - ev, 1);
    put(' ');
    text(what);
    text(e->handle ? " handle" : " none");
    item("ctx", e->ctx, 4);
    item("flags", e->flags, 4);
    item("r0", e->r0, 4);
    item("r8", e->r8, 4);
}

static void __cdecl fired(struct event *e, void *req)
{
    vu32 t = now() - started;
    show_event(e, "fired");
    item("order", order++, 2);
    text(req ? " request" : " no request");
    if (e->ctx >= 0x100)                /* timed: ctx ms */
        text(t + 5 >= e->ctx && t < e->ctx + 1000 ? " in time" : " at another time");
    if (req) {
        text(":");
        block((vu8 *)req);
        item("freed", call1(0x18, req), 8);
    }
    if (e == &ev[5] && e->ctx < 0x13) { /* again, from inside */
        e->ctx++;
        call2(0x15, e, 60);
    }
}

static vu32 key = 0, done_waiting = 0;
/** @brief Wakes whoever waits for key. */
static void __cdecl waker(struct event *e, void *req)
{
    (void)req;
    (void)e;
    done_waiting = 1;
    call1(0x13, &key);
    line("woken");
}

static void events(void)
{
    vu32 i, f;
    for (i = 0; i < 8; i++) {
        ev[i].fn = fired;
        ev[i].r0 = ev[i].r8 = ev[i].handle = 0;
        ev[i].ctx = i;
        ev[i].flags = 0;
    }
    started = now();
    call1(0x16, &ev[0]);
    show_event(&ev[0], "queued");
    ev[1].flags = 0x10;
    call1(0x16, &ev[1]);
    show_event(&ev[1], "queued");
    ev[2].ctx = 900;
    call2(0x15, &ev[2], 900);
    show_event(&ev[2], "timed");
    ev[3].flags = 0x10;
    ev[3].ctx = 600;
    call2(0x15, &ev[3], 600);
    show_event(&ev[3], "timed");
    call2(0x15, &ev[4], 0);
    show_event(&ev[4], "timed 0");
    call1(0x17, &ev[4]);
    show_event(&ev[4], "killed");
    ev[5].ctx = 0x10;
    call2(0x15, &ev[5], 60);
    call2(0x15, &ev[6], 100);
    call1(0x17, &ev[6]);
    show_event(&ev[6], "killed");
    call1(0x17, &ev[6]);
    show_event(&ev[6], "killed again");
    call1(0x13, &key);                  /* nobody waits */
    line("wakeup with nobody");
    ev[7].fn = waker;
    call2(0x15, &ev[7], 50);
    f = cli_();
    call1(0x12, &key);
    sti_(f);
    line("waited");
    item("done", done_waiting, 1);
}

/* ---- mailslots ---- */

static vu32 slot[3] = { 0xDEAD, 0xDEAD, 0xDEAD };
static vu32 __cdecl got_mail(const vu8 *d, vu32 n, vu32 lana, vu32 from, vu32 addr)
{
    line("mail");
    item("n", n, 8);
    item("lana", lana & 0xFF, 2);
    item("from", from, 8);
    item("addr", addr, 8);
    bytes(d, n < 32 ? n : 32);
    return n == 3 ? 0x1234 : 0;
}

/** @brief The second one of a name. */
static vu32 __cdecl got_other(const vu8 *d, vu32 n, vu32 lana, vu32 from, vu32 addr)
{
    line("other");
    return got_mail(d, n, lana, from, addr);
}

static void handle(vu32 v) { text(v == 0xDEAD ? " untouched" : v ? " handle" : " none"); }

static void mail(void)
{
    static const char *const names[] = { "VXXSLOT", "vxxslot", "\\MAILSLOT\\VXXSLOT", "MAILSLOT\\VXXSLOT", "NOSUCH", "",
        "VXX\\SUB", "VXX/SUB" };
    vu32 i;
    line("make");
    item("ret", call3(0x19, got_mail, "VXXSLOT", &slot[0]), 8);
    handle(slot[0]);
    line("make again");
    item("ret", call3(0x19, got_other, "vxxslot", &slot[1]), 8);
    handle(slot[1]);
    line("make the same");
    item("ret", call3(0x19, got_other, "VXXSLOT", &slot[2]), 8);
    handle(slot[2]);
    slot[2] = 0xDEAD;
    line("make with a directory");
    item("ret", call3(0x19, got_mail, "VXX\\SUB", &slot[2]), 8);
    handle(slot[2]);
    for (i = 0; i < sizeof names / sizeof names[0]; i++) {
        line("write ");
        text(names[i]);
        item("ret", call(0x1B, (vu32)names[i], (vu32)"hello", 5, 0x77777710, 0x1234, 0x5678), 8);
    }
    line("write 3");
    item("ret", call(0x1B, (vu32)"VXXSLOT", (vu32)"abc", 0xABCD0003, 2, 0, 0), 8);
    line("write 0");
    item("ret", call(0x1B, (vu32)"VXXSLOT", (vu32)"abc", 0, 2, 0, 0), 8);
}

/* ---- the rest ---- */

static void memory(void)
{
    static const vu32 sizes[9] = { 1, 4, 5, 100, 4095, 4096, 4097, 20000, 0 };
    vu8 *p[9];
    vu32 i, k, bad = 0;
    for (i = 0; i < 9; i++) {
        p[i] = (vu8 *)call1(0x0D, sizes[i]);
        line("heap ");
        hex(sizes[i], 4);
        text(p[i] ? " there" : " none");
        item("align", (vu32)p[i] & 3, 1);
        if (p[i])
            for (k = 0; k < sizes[i]; k++)
                p[i][k] = (vu8)(i + k);
    }
    for (i = 0; i < 9; i++)
        if (p[i])
            for (k = 0; k < sizes[i]; k++)
                bad += p[i][k] != (vu8)(i + k);
    line("heap");
    item("spoiled", bad, 4);
    for (i = 0; i < 9; i++)
        call1(0x0E, p[i]);
    call1(0x0E, 0);
    for (i = 0; i < 200; i++) {         /* what is given back is used again */
        p[0] = (vu8 *)call1(0x0D, 30000);
        if (!p[0])
            break;
        call1(0x0E, p[0]);
    }
    item("again", i, 4);
    line("heap check");
    call0(0x11);
    item("eax", q.eax, 8);
    item("ebx", q.ebx, 8);
    item("ecx", q.ecx, 8);
    item("edx", q.edx, 8);
}

static void strings(void)
{
    static char s[] = "abc XYZ\\/.\"+,|\x81\x82\x84\x86\x87\x91\xA0\xA4\xE1\xFFz{";
    vu32 i;
    vu8 *t;
    line("upper");
    call1(0x1D, s);
    bytes((vu8 *)s, sizeof s);
    call0(0x1E);
    t = (vu8 *)q.ebx;
    line("table");
    item("eax", q.eax, 8);
    for (i = 0; i < 256; i += 16) {
        line("table ");
        hex(i, 2);
        bytes(t + i, 16);
    }
}

static void clock(void)
{
    static const vu16 before[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    vu32 a, b, t, d, y, m, n;
    a = call0(6);
    line("time");
    item("ms below 1000", q.edx < 1000, 1);
    item("ecx", q.ecx, 8);
    b = call0(7);
    t = a % 86400;
    d = b >> 16;
    y = (d >> 9) + 10;                  /* since 1970 */
    m = (d >> 5 & 15) - 1;
    n = y * 365 + (y + 1) / 4 + before[m % 12] + (d & 31) - 1 + (y % 4 == 2 && m > 1);
    item("same day", n == a / 86400, 1);
    d = (b >> 11 & 31) * 3600 + (b >> 5 & 63) * 60 + (b & 31) * 2;
    item("same time", d <= t + 2 && t <= d + 2, 1);
    item("apart", t - d, 8);
}

static vu32 __cdecl refuse(vu8 *p)
{
    *(vu16 *)(p + 0x1A) = 53;
    return 53;
}

static void others(void)
{
    static const vu8 plain[] = { 0, 4, 5, 0x0F, 0x10, 0x1A, 0x1C, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x31, 0x32, 0x33,
        0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3B, 0x3C };
    static char text1[] = "a text", text2[] = "another";
    static vu8 req[0x108] = { 1 }, regs[0x70] = { 1 };
    static vu32 none[6] = { 0, 0, 0, 0, 0, 0 };
    vu32 i;
    for (i = 0; i < sizeof plain; i++) {
        call0(plain[i]);
        line("service ");
        hex(plain[i], 2);
        item("eax", q.eax, 8);
        item("ebx", q.ebx, 8);
        item("ecx", q.ecx, 8);
        item("edx", q.edx, 8);
        item("carry", q.eflags & 1, 1);
    }
    for (i = 0; i < 28; i++) {
        q.eflags = 0;
        q.eax = i;
        q.ecx = q.edx = 0;
        vxx_call(&q, 0x3A, none);
        line("drive ");
        hex(i, 2);
        item("carry", q.eflags & 1, 1);
        if (!(q.eflags & 1)) {
            text(q.edx ? " edx" : " none");
            item("cl", q.ecx & 0xFF, 2);
            item("eax", q.eax, 8);
        }
    }
    line("message");
    item("new", call3(0x28, text1, 0x7001, 0), 8);
    item("again", call3(0x28, text2, 0x7001, 0), 8);
    item("other list", call3(0x28, text2, 0x7001, 1), 8);
    item("list 2", call3(0x28, text2, 0x7002, 2), 8);
    text1[0] = 'A';                     /* (a copy was made?) */
    text2[0] = 'A';
    i = call2(0x29, 0x7001, 0);
    put(' ');
    text(i ? (const char *)i : "none");
    i = call2(0x29, 0x7001, 1);
    put(' ');
    text(i ? (const char *)i : "none");
    i = call2(0x29, 0x7003, 0);
    put(' ');
    text(i ? (const char *)i : "none");
    line("register");
    item("mount bad", call3(1, refuse, 0x15, 0), 8);
    item("net bad", call2(2, refuse, 0x17), 8);
    item("mail bad", call2(3, refuse, 0), 8);
    item("local", call3(1, refuse, 0x16, 0), 8);
    item("local", call3(1, refuse, 0x16, 0), 8);
    for (i = 0; i < 9; i++)
        item("net", call2(2, refuse, 0x16), 8);
    for (i = 0; i < 5; i++)
        item("mail", call2(3, refuse, 0x16), 8);
    for (i = 0; i < sizeof req; i++)
        req[i] = 0;
    for (i = 0; i < sizeof regs; i++)
        regs[i] = 0;
    line("default");
    *(vu32 *)(regs + 0x1C) = 0x11F0;
    call3(0x26, req, regs, 0xFFFFFFFF);
    item("error", *(vu16 *)(req + 0x1A), 4);
}

/** @brief An event has come: in which VM, for which was it. */
static void __cdecl where(struct event *e, void *req)
{
    struct vregs r;
    r.eflags = 0;
    vmm_get_cur_vm(&r);
    line("where event ");
    hex(e->ctx, 1);
    item("runs in", CB_VMID(r.ebx), 2);
    text(req ? " request" : " no request");
    if (req)
        call1(0x18, req);
}

/** @brief A program asks from its VM (INT 21h AX=FE02h): an event for that VM
 * (flags 20h, +8), one in some time, one with a request block, one without the flag. */
static void events_for(vu32 vm)
{
    static struct event to[8];
    static const vu32 flags[8] = { 0x20, 0x20, 0x30, 0, 0, 0x10, 0x10, 0 };
    vu32 i;
    line("where asked in");
    item("", CB_VMID(vm), 2);
    for (i = 0; i < 8; i++) {           /* (4 to 7: nothing at +8; 6 and 7 in some time) */
        to[i].fn = where;
        to[i].r0 = to[i].handle = 0;
        to[i].r8 = i < 4 ? vm : 0;
        to[i].ctx = i;
        to[i].flags = flags[i];
        if (i == 1 || i > 5)
            call2(0x15, &to[i], 200);
        else
            call1(0x16, &to[i]);
    }
}

/** @brief INT 21h AH=5Eh, 5Fh in V86 mode: what is asked. */
void __cdecl vxx_v86_21(struct vregs *r)
{
    static const vu32 at[3] = { 0x3C04, 0x3C14, 0x3800 };       /* DS:SI, DS:DX, ES:DI */
    static const char *const name[3] = { "ds:si", "ds:dx", "es:di" };
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 ah = c->eax >> 8 & 0xFF, i;
    struct vregs m;
    r->eflags |= VF_CF;
    if (log_ == 4) {
        if ((c->eax & 0xFFFF) == 0xFE01) {
            late();
            r->eflags &= ~VF_CF;
        }
        if ((c->eax & 0xFFFF) == 0xFE02) {
            events_for(r->ebx);
            r->eflags &= ~VF_CF;
        }
        return;
    }
    if (ah != 0x5E && ah != 0x5F)
        return;
    line("21");
    item("vm", CB_VMID(r->ebx), 2);
    item("ax", c->eax & 0xFFFF, 4);
    item("bx", c->ebx & 0xFFFF, 4);
    item("cx", c->ecx & 0xFFFF, 4);
    item("dx", c->edx & 0xFFFF, 4);
    for (i = 0; i < 3; i++) {
        m = *r;
        m.eax = at[i];
        vmm_map_flat(&m);
        if (m.eax == 0xFFFFFFFF || m.eax < 0x600)
            continue;
        put(' ');
        text(name[i]);
        bytes((vu8 *)m.eax, 48);
    }
}

/** @brief INT 24h: its registers, the device at BP:SI, DOS's data (MS-DOS 4.00's
 * at 028C:0320, the error's part). */
void __cdecl vxx_v86_24(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 h = CB_HIGH_LINEAR(r->ebx);
    r->eflags |= VF_CF;
    if (log_ == 4)
        return;
    line("21 critical");
    item("ax", c->eax & 0xFFFF, 4);
    item("bx", c->ebx & 0xFFFF, 4);
    item("cx", c->ecx & 0xFFFF, 4);
    item("dx", c->edx & 0xFFFF, 4);
    item("di", c->edi & 0xFFFF, 4);
    item("bp", c->ebp & 0xFFFF, 4);
    item("si", c->esi & 0xFFFF, 4);
    bytes((vu8 *)(h + ((c->ebp & 0xFFFF) << 4) + (c->esi & 0xFFFF)), 18);
    bytes((vu8 *)(h + 0x28C0 + 0x320), 24);
    bytes((vu8 *)(h + ((vu32)c->ss << 4) + (c->esp & 0xFFFF)), 32);
}

/* ---- the services nobody calls ---- */

/** @brief A value without addresses: what it is, else a number. */
static void what(const char *name, vu32 v)
{
    struct vregs r;
    struct client_regs *c;
    r.eflags = 0;
    vmm_get_cur_vm(&r);
    c = (struct client_regs *)CB_CLIENT(r.ebx);
    put(' ');
    text(name);
    put(' ');
    if (v == r.ebx)
        text("vm");
    else if (v == (vu32)c)
        text("client");
    else if (v == 0xFFFFFFFF || v < 0x10000)
        hex(v, 8);
    else if (v >= CB_HIGH_LINEAR(r.ebx) && v < CB_HIGH_LINEAR(r.ebx) + 0x110000) {
        text("high ");
        text((const char *)v);
    } else if (v < 0x110000)
        text("low");
    else
        text("addr");
}
static void all(struct vregs *r)
{
    what("eax", r->eax); what("ebx", r->ebx); what("ecx", r->ecx); what("edx", r->edx);
    what("esi", r->esi); what("edi", r->edi); what("ebp", r->ebp);
    item("fl", r->eflags & 0xCD5, 3);
}

static vu32 shown[3] = { 0, 0, 0 };

static int begins(const char *s, const char *with)
{
    while (*with)
        if (*s++ != *with++)
            return 0;
    return 1;
}

/** @brief 2Bh's handler: names "MYVOL:..." are ours (any provider's), "SKIP\\" is to
 * be left out; it is asked twice about the first. */
static void own_name(struct vregs *r)
{
    static vu32 again = 0;
    const char *s = (const char *)r->esi;
    if (begins(s, "MYVOL:")) {
        r->eflags &= ~VF_CF;
        r->eflags |= VF_ZF;
        line(again ? "own second " : "own first ");
        text(s);
        item("eax", r->eax, 8);
        if (!again)
            item("ecx", r->ecx, 8);
        if (again) {
            r->eax = 6;
            r->edx = 0xFFFFFFFF;
        }
        again = !again;
    } else if (begins(s, "SKIP\\")) {
        line("own skip ");
        text(s);
        r->eflags &= ~(VF_CF | VF_ZF);
        r->eax = 5;
    }
}

/** @brief The handler given to service 2Ah (arg 0: function 54h; 1: 70h) and
 * 2Bh (2) is called: what with; then the one before it goes on, or carry. */
void __cdecl vxx_handler(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 n = r->arg, *stack = &r->arg + 1;
    if (n == 2 && ((char *)r->esi)[0] == 'C' && ((char *)r->esi)[1] == 'O')
        ;                               /* (CON, again and again) */
    else if (n < 3 && shown[n]++ < 60) {
        line("handler ");
        hex(n, 1);
        all(r);
        what("stack", stack[1]);
        what("stack", stack[2]);
        if (n < 2)
            item("ax", c->eax & 0xFFFF, 4);
    }
    r->eflags |= VF_CF;
    if (n == 1 && (c->eax & 0xFF) == 1) {       /* AX=7001h: we have done it */
        *(vu16 *)&c->eax = 0x7777;
        c->eflags |= VF_CF;
        r->eflags &= ~VF_CF;
    }
    if (n == 2 && r->esi >= 0x110000 && r->esi < 0xFFFFFF00)
        own_name(r);
}

/** @brief Handlers of ours, while Windows starts. */
static void handlers(void)
{
    vu32 v;
    line("2a primary");
    v = call2(0x2A, 0x54, p_early);
    text(v ? " one before" : " none");
    old_early = v;
    line("2a secondary");
    v = call2(0x2A, 0x70, p_early2);
    text(v ? " one before" : " none");
    line("2b");
    v = call1(0x2B, p_path);
    text(v ? " one before" : " none");
    old_path = v;
}

/** @brief Called by a program, with drives connected (svcs.txt). */
static void late(void)
{
    static vu32 none[6] = { 0, 0, 0, 0, 0, 0 };
    vu32 i;
    for (i = 0; i < 26; i++) {
        q.eflags = 0;
        q.eax = i;
        q.ecx = q.edx = 0;
        vxx_call(&q, 0x3A, none);
        line("drive ");
        hex(i, 2);
        item("cl", q.ecx & 0xFF, 2);
        item("eax", q.eax, 8);
        text(q.edx ? " edx" : " none");
    }
}

#pragma pack(1)
struct record { char local[10]; const char *share, *password; short status, kind; vu32 counts; };
#pragma pack()

static vu32 reclaims = 0;
/** @brief The procedure given to service 0Ch. */
static vu32 __cdecl reclaim(vu32 a, vu32 b)
{
    if (reclaims++ < 8) {
        line("reclaim");
        what("arg", a);
        what("arg", b);
    }
    return reclaims == 2;
}

/** @brief A request block's fields a caller could look at. */
static void req_state(const char *t, vu8 *p, vu32 e)
{
    line(t);
    item("ret", e, 8);
    item("error", *(vu16 *)(p + 0x1A), 4);
    item("flags", p[4], 2);
    item("options", *(vu16 *)(p + 0x18), 4);
    item("provider", *(vu32 *)(p + 0x88), 8);
    what("vol", *(vu32 *)(p + 0x80));
    what("rh", *(vu32 *)(p + 0x1C));
    what("fh", *(vu32 *)(p + 0x20));
    what("8c", *(vu32 *)(p + 0x8C));
    text(" path ");
    text(*(vu32 *)(p + 0x0C) > 0x110000 ? *(const char **)(p + 0x0C) : "?");
}

/** @brief Service 26h, hooked: AX=5FF1h to 5FF4h are ours, with a request block
 * the file system manager has made. @return 0 done; 1 not ours */
vu32 __cdecl vxx_net(vu8 *p, struct client_regs *c, vu32 provider)
{
    static char name1[80], name2[80];
    vu32 ax = c->eax & 0xFFFF, i;
    const char *s = ax == 0x5FF1 ? "\\\\W16HOST\\DATA\\SUB\\C.TXT" : ax == 0x5FF2 ? "\\\\W16HOST\\DATA\\SUB" : "X:";
    (void)provider;
    if (log_ != 4 || ax < 0x5FF1 || ax > 0x5FF6)
        return 1;
    for (i = 0; (name1[i] = s[i]) != 0; i++) ;
    *(char **)(p + 0x0C) = name1;
    *(char **)(p + 0x10) = name2;
    req_state("before", p, 0);
    if (ax == 0x5FF1 || ax == 0x5FF2 || ax == 0x5FF5 || ax == 0x5FF6) {
        /* NetUseAdd's record, level 1, with flat addresses */
        static struct record use;
        static const char *const local[] = { "X:", "\\\\W16HOST\\DATA", "", "", "W:", "V:" };
        static char room[300];
        const char *d = local[ax - 0x5FF1];
        for (i = 0; i < 10; i++) use.local[i] = 0;
        for (i = 0; i < 9 && d[i]; i++) use.local[i] = d[i];
        use.share = ax == 0x5FF6 ? "\\\\W16HOST\\NOSUCH" : "\\\\w16host\\data";
        use.password = 0;
        use.kind = 0;
        room[0] = 0;
        *(char **)(p + 0x0C) = room;
        *(void **)(p + 0x14) = &use;
        *(vu16 *)(p + 0x1A) = 0;
        p[4] = 0;                       /* no options, for the drive neither */
        *(vu32 *)(p + 0x24) = *(vu32 *)(p + 0x28) = 0;
        *(vu32 *)(p + 0x10) = 0;
        req_state("2c", p, call2(0x2C, p, 0xFFFFFFFF));
    }
    if (ax == 0x5FF3)
        req_state("2d", p, call1(0x2D, p));
    if (ax == 0x5FF4) {
        line("0c");
        item("ret", call2(0x0C, reclaim, 1), 8);
        for (i = 0x100000; i <= 0x8000000; i *= 8) {
            line("heap ");
            hex(i, 8);
            s = (const char *)call1(0x0D, i);
            text(s ? " there" : " none");
            item("asked", reclaims, 2);
            if (s)
                call1(0x0E, s);
        }
    }
    *(vu16 *)(p + 0x1A) = 0;
    return 0;
}

/** @brief The control procedure. */
void __cdecl vxx_control(struct vregs *r)
{
    struct vregs p;
    r->eflags &= ~VF_CF;
    if (r->eax >= SYS_VM_TERMINATE && r->eax <= SYS_CRITICAL_EXIT) {
        line("21 control ");
        hex(r->eax, 2);
    }
    if (r->eax == DEVICE_INIT) {
        p.eax = 0; p.esi = 0; p.edi = (vu32)"VXXLog"; p.eflags = 0;
        vmm_profile_dec(&p);
        log_ = p.eax;
        if (log_ == 4)
            handlers();
        if (log_) {
            p.eax = 0x24; p.esi = p_int24; p.eflags = 0;
            vmm_hook_v86_int(&p);
            p.eax = 0x21; p.esi = p_int21; p.eflags = 0;
            vmm_hook_v86_int(&p);
        }
    }
    if (r->eax == SYS_VM_INIT && log_ == 4) {   /* (after the redirector's own hook) */
        p.eax = 0x04840026; p.esi = p_net; p.eflags = 0;
        vmm_hook_service(&p);
        old_net = p.esi;
    }
    if (r->eax == INIT_COMPLETE && log_ != 2 && log_ != 4) {
        line("start");
        memory();
        strings();
        clock();
        events();
        mail();
        others();
        line("end\r\n");
    }
}
