/**
 * @file tk105.c
 * @brief TK105.EXE: what Win32s's device (W32S.386, 002Dh) answers when its
 *        protected-mode API is called directly, by a 16-bit program:
 *        Microsoft's under Windows 3.1 and w16's (boot-test case w32sdev,
 *        tests/win32s/w32sdev.sh; ARCHITECTURE.md 12.20).
 *
 * The log (TK105.LOG) has a line a call: its name, EAX, the carry flag and
 * what came back. Linear addresses in the device's arena are written as
 * "A+" and the distance from the first reservation, others above 2 GB "S".
 */
#include <windows.h>

extern int __cdecl __far dev_call(DWORD *regs);
extern BOOL FAR PASCAL InitApp(HINSTANCE);
extern WORD __cdecl init_regs[7];

#define OWN1 0x12340001UL
#define OWN2 0x12340002UL
#define OWN3 0x56780001UL

static HFILE lf;
static DWORD r[7], blk[12], out0, out1, pair[4], mbi[7], arena, first;
static WORD sel;

/** @brief Writes a text to the log. */
static void put(LPCSTR s) { _lwrite(lf, s, lstrlen(s)); }

/** @brief The linear address of something in the data segment. */
static DWORD lin(void FAR *p) { return GetSelectorBase(SELECTOROF(p)) + OFFSETOF(p); }

/** @brief Writes a value: an arena address relative to the first one. */
static void val(LPCSTR n, DWORD v)
{
    char b[40];
    if (first && v >= arena && v < 0xC0000000UL)
        wsprintf(b, v >= first ? " %s=A+%lX" : " %s=A-%lX", n, v >= first ? v - first : first - v);
    else if (v >= 0x80000000UL && v < 0xC0000000UL)
        wsprintf(b, " %s=S", n);
    else
        wsprintf(b, " %s=%lX", n, v);
    put(b);
}

/** @brief Calls function fn and starts the log line. @return EAX */
static DWORD call(LPCSTR name, WORD fn, DWORD ecx, DWORD edx)
{
    r[0] = 0xEEEE0000UL | fn;
    r[2] = ecx;
    r[3] = edx;
    r[6] = 0;
    dev_call(r);
    put(name);
    val("eax", r[0]);
    put(r[6] & 1 ? " cf" : "");
    return r[0];
}
/** @brief Ends a line, and has it on the disk whatever comes next. */
static void nl(void)
{
    put("\r\n");
    _lclose(lf);
    lf = _lopen("C:\\TK105.LOG", OF_READWRITE);
    _llseek(lf, 0, 2);
}

/** @brief 06h, VirtualAlloc. @return the base, 0 */
static DWORD alloc(LPCSTR n, DWORD own, DWORD a, DWORD size, DWORD type, DWORD prot)
{
    out0 = 0x5555;
    blk[0] = lin(&out0); blk[1] = a; blk[2] = size; blk[3] = type; blk[4] = prot; blk[5] = 0x5555;
    call(n, 6, own, lin(blk));
    if (!first && !r[0]) first = out0;
    val("base", out0); nl();
    return r[0] ? 0 : out0;
}
/** @brief 07h, VirtualFree. */
static void vfree(LPCSTR n, DWORD own, DWORD a, DWORD size, DWORD type)
{
    out0 = 0x5555;
    blk[0] = lin(&out0); blk[1] = a; blk[2] = size; blk[3] = type;
    call(n, 7, own, lin(blk));
    val("ok", out0); nl();
}
/** @brief 08h, VirtualProtect. */
static void vprot(LPCSTR n, DWORD own, DWORD a, DWORD size, DWORD prot)
{
    out0 = out1 = 0x5555;
    blk[0] = lin(&out0); blk[1] = a; blk[2] = size; blk[3] = prot; blk[4] = lin(&out1);
    call(n, 8, own, lin(blk));
    val("ok", out0); val("old", out1); nl();
}
/** @brief 09h, VirtualQuery (its Win32 addresses made linear). */
static void query(LPCSTR n, DWORD own, DWORD a)
{
    int i;
    for (i = 0; i < 7; i++) mbi[i] = 0x5555;
    out0 = 0x5555;
    blk[0] = lin(&out0); blk[1] = a; blk[2] = lin(mbi); blk[3] = 0x1C;
    call(n, 9, own, lin(blk));
    val("n", out0);
    val("b", mbi[0] - 0x10000UL);
    if (mbi[1]) val("ab", mbi[1] - 0x10000UL); else put(" ab=0");
    val("ap", mbi[2]);
    if (mbi[4] == 0x10000UL) put(" size=-"); else val("size", mbi[3]);
    val("st", mbi[4]); val("pr", mbi[5]); val("ty", mbi[6]); nl();
}
/** @brief A pointer to linear address a (64 KB). */
static BYTE FAR *at(DWORD a)
{
    SetSelectorBase(sel, a);
    SetSelectorLimit(sel, 0xFFFF);
    return (BYTE FAR *)MAKELP(sel, 0);
}
static void byteat(LPCSTR n, DWORD a) { put(n); val("byte", *at(a)); nl(); }

/** @brief 0Dh, CreateFileMapping. @return its number */
static DWORD map(LPCSTR n, DWORD name, DWORD size, DWORD prot, DWORD sec, DWORD h)
{
    int i;
    for (i = 0; i < 12; i++) blk[i] = 0;
    out0 = 0x5555; pair[0] = size; pair[1] = 0;
    blk[0] = lin(&out0); blk[1] = 0xF001F; blk[2] = name; blk[3] = size ? lin(pair) : 0; blk[4] = prot;
    blk[5] = sec; blk[6] = h; blk[7] = GetCurrentPDB();
    call(n, 0x0D, OWN1, lin(blk));
    val("id", out0); nl();
    return out0;
}
/** @brief 11h, MapViewOfFile. @return the view */
static DWORD view(LPCSTR n, DWORD id, DWORD own, DWORD at_, DWORD off, DWORD size, DWORD prot)
{
    int i;
    for (i = 0; i < 12; i++) blk[i] = 0;
    pair[0] = off; pair[1] = 0; pair[2] = size; out0 = at_;
    blk[0] = id; blk[1] = own; blk[2] = lin(&out0); blk[5] = lin(pair); blk[6] = lin(&pair[2]); blk[9] = prot;
    r[5] = prot;
    call(n, 0x11, own, lin(blk));
    val("view", out0); val("size", pair[2]); nl();
    r[5] = 0;
    return r[0] & 0x80000000UL ? 0 : out0;
}
static void unview(LPCSTR n, DWORD own, DWORD v)
{
    blk[0] = own; blk[1] = v;
    call(n, 0x12, 0, lin(blk)); nl();
}
static void flush(LPCSTR n, DWORD own, DWORD v, DWORD size)
{
    out0 = v; out1 = size;
    blk[0] = own; blk[1] = lin(&out0); blk[2] = lin(&out1); blk[3] = 0;
    call(n, 0x13, 0, lin(blk)); val("base", out0); val("size", out1); nl();
}
static void unmap(LPCSTR n, DWORD id)
{
    out0 = 0x5555;
    blk[0] = id; blk[1] = lin(&out0); blk[2] = blk[3] = 0;
    call(n, 0x0F, 0, lin(blk)); val("name", out0); nl();
}
static void openmap(LPCSTR n, DWORD name)
{
    out0 = 0x5555;
    blk[0] = lin(&out0); blk[1] = 4; blk[2] = name;
    call(n, 0x0E, 0, lin(blk)); val("id", out0); nl();
}
static void dupmap(LPCSTR n, DWORD id) { blk[0] = id; call(n, 0x10, 0, lin(blk)); nl(); }
/** @brief 18h or 19h, VirtualLock and VirtualUnlock. */
static void lock(LPCSTR n, WORD fn, DWORD own, DWORD a, DWORD size)
{
    out0 = 0x5555;
    blk[0] = lin(&out0); blk[1] = a; blk[2] = size;
    call(n, fn, own, lin(blk)); val("ok", out0); nl();
}
static void quota(LPCSTR n, DWORD set, DWORD v)
{
    out0 = v;
    call(n, 0x1F, lin(&out0), set); val("pages", out0); nl();
}

static void t_info(void)
{
    static DWORD ms[6], ms2[6];
    DWORD a;
    int i;
    call("ver", 0, 0, 0); val("b", r[1]); val("c", r[2]); val("d", r[3]); nl();
    r[1] = 0x1111;
    call("bounds", 0x1A, 0, 0); val("low", r[2] & 0x3FFFFFUL); val("d", r[3]); nl();
    arena = r[2];
    r[1] = 0;
    call("dos?", 0x16, 0, 0); val("d", r[3]); nl();
    a = GlobalDosAlloc(0x80);
    r[1] = a;
    call("dos", 0x16, 0, 0); nl();
    r[1] = 0;
    call("fn20", 0x20, 1, 2); val("c", r[2]); val("d", r[3]); nl();
    call("fnFF", 0xFF, 1, 2); nl();
    call("fn0C", 0x0C, 1, 2); val("d", r[3]); nl();
    call("fn1C", 0x1C, 1, 2); val("d", r[3]); nl();
    a = alloc("first", OWN1, 0, 0x10000UL, 0x2000, 4);
    r[4] = lin(ms); call("mem", 0x1B, 0, 0); nl();
    a = alloc("4mb", OWN1, 0, 0x400000UL, 0x2000, 4);
    r[4] = lin(ms2); call("mem2", 0x1B, 0, 0);
    r[4] = 0;
    val("total+base", ms2[4] + arena); val("less", ms[5] - ms2[5]);
    for (i = 0; i < 6; i++) put(ms[i] ? " +" : " 0");
    nl();
    vfree("4mb free", OWN1, a, 0, 0x8000);
}
static void t_alloc(void)
{
    DWORD a, b;
    /* (others are not asked: 8 stopped Windows 3.1 with Microsoft's) */
    static const DWORD pr[] = { 1, 2, 4 };
    char n[20];
    int i;
    alloc("size0", OWN1, 0, 0, 0x2000, 4);
    alloc("type0", OWN1, 0, 0x1000, 0, 4);
    alloc("below", OWN1, 0x20000000UL, 0x1000, 0x2000, 4);
    alloc("above", OWN1, 0xF0000000UL, 0x1000, 0x2000, 4);
    alloc("huge", OWN1, 0, 0x7FFFFFFFUL, 0x2000, 4);
    a = alloc("res1", OWN1, 0, 1, 0x2000, 4);
    query("res1 q", OWN1, a);
    query("res1 q5", OWN1, a + 0x5000);
    b = alloc("resfix", OWN1, first + 0x123456UL, 0x20000UL, 0x2000, 4);
    query("resfix q", OWN1, b);
    alloc("conflict", OWN1, b, 0x1000, 0x2000, 4);
    alloc("conflict2", OWN1, b - 0x10000UL, 0x20000UL, 0x3000, 4);
    alloc("nores", OWN1, first + 0x800000UL, 0x1000, 0x1000, 4);
    vfree("res1 free", OWN1, a, 0, 0x8000);
    vfree("resfix free", OWN1, b, 0, 0x8000);
    a = alloc("com0", OWN1, 0, 0x3000, 0x1000, 4);
    query("com0 q", OWN1, a);
    byteat("com0 b", a);
    vfree("com0 free", OWN1, a, 0, 0x8000);
    a = alloc("res64", OWN1, 0, 0x10000UL, 0x2000, 1);
    alloc("com4", OWN1, a + 0x1000, 0x4000, 0x1000, 4);
    query("q0", OWN1, a);
    query("q1", OWN1, a + 0x1234);
    query("q5", OWN1, a + 0x5000);
    *at(a + 0x2000) = 0xAA;
    byteat("written", a + 0x2000);
    alloc("again", OWN1, a + 0x2000, 0x1000, 0x1000, 2);
    query("again q", OWN1, a + 0x2000);
    byteat("again b", a + 0x2000);
    vfree("decom", OWN1, a + 0x2000, 0x1000, 0x4000);
    query("decom q", OWN1, a + 0x2000);
    alloc("recom", OWN1, a + 0x2000, 0x1000, 0x1000, 4);
    byteat("recom b", a + 0x2000);
    alloc("past", OWN1, a + 0xF000, 0x2000, 0x1000, 4);
    query("past q", OWN1, a + 0xF000);
    alloc("othercom", OWN2, a + 0x8000, 0x1000, 0x1000, 4);
    vfree("decom2", OWN1, a + 0x2000, 0x1000, 0x4000);
    vfree("decom2 again", OWN1, a + 0x2000, 0x1000, 0x4000);
    vfree("decom size0", OWN1, a, 0, 0x4000);
    query("decom q0", OWN1, a + 0x1000);
    vfree("res free", OWN1, a, 0, 0x8000);
    for (i = 0; i < sizeof pr / sizeof pr[0]; i++) {
        wsprintf(n, "prot %lX", pr[i]);
        a = alloc(n, OWN1, 0, 0x1000, 0x3000, pr[i]);
        if (a) { query(n, OWN1, a); vfree(n, OWN1, a, 0, 0x8000); }
    }
}
static void t_free(void)
{
    DWORD a, b;
    a = alloc("f128", OWN1, 0, 0x20000UL, 0x3000, 4);
    vfree("otherfree", OWN2, a, 0, 0x8000);
    vfree("otherdecom", OWN2, a, 0x1000, 0x4000);
    vfree("type0", OWN1, a, 0, 0);
    vfree("type both", OWN1, a, 0, 0xC000);
    vfree("middle", OWN1, a + 0x1000, 0, 0x8000);
    vfree("tail", OWN1, a + 0x10000UL, 0x10000UL, 0x8000);
    query("tail q0", OWN1, a);
    query("tail q1", OWN1, a + 0x10000UL);
    b = alloc("f192", OWN1, 0, 0x30000UL, 0x3000, 4);
    vfree("head", OWN1, b, 0x10000UL, 0x8000);
    query("head q0", OWN1, b);
    query("head q1", OWN1, b + 0x10000UL);
    vfree("hole", OWN1, b + 0x10000UL, 0x10000UL, 0x8000);
    query("hole q1", OWN1, b + 0x10000UL);
    query("hole q2", OWN1, b + 0x20000UL);
    vfree("rest", OWN1, b, 0, 0x8000);
    vfree("rest2", OWN1, b + 0x20000UL, 0, 0x8000);
    vfree("f128 free", OWN1, a, 0, 0x8000);
    vfree("f128 again", OWN1, a, 0, 0x8000);
    vfree("nowhere", OWN1, 0x20000000UL, 0, 0x8000);
    /* the same from 16-bit code: a far pointer, its offset high */
    blk[0] = 0; blk[1] = 0x2000; blk[2] = 0x3000; blk[3] = 4;
    call("alloc16", 0x1D, OWN1, MAKELONG(SELECTOROF((void FAR *)blk), (WORD)blk)); val("base", a = r[3]); nl();
    blk[0] = a;
    call("again16", 0x1D, OWN1, MAKELONG(SELECTOROF((void FAR *)blk), (WORD)blk)); nl();
    query("16 q", OWN1, a);
    blk[0] = a; blk[1] = 0; blk[2] = 0x8000;
    call("other16", 0x1E, OWN2, MAKELONG(SELECTOROF((void FAR *)blk), (WORD)blk)); nl();
    call("free16", 0x1E, OWN1, MAKELONG(SELECTOROF((void FAR *)blk), (WORD)blk)); val("ok", r[3]); nl();
    call("free16 again", 0x1E, OWN1, MAKELONG(SELECTOROF((void FAR *)blk), (WORD)blk)); val("ok", r[3]); nl();
}
static void t_prot(void)
{
    DWORD a = alloc("p64", OWN1, 0, 0x10000UL, 0x2000, 4);
    alloc("p com", OWN1, a, 0x4000, 0x1000, 4);
    vprot("ro", OWN1, a + 0x1000, 0x1000, 2);
    query("ro q", OWN1, a + 0x1000);
    query("ro q0", OWN1, a);
    vprot("mixed", OWN1, a, 0x3000, 1);
    query("mixed q", OWN1, a);
    vprot("back", OWN1, a, 0x4000, 4);
    vprot("uncom", OWN1, a + 0x3000, 0x2000, 2);
    query("uncom q", OWN1, a + 0x3000);
    vprot("p size0", OWN1, a, 0, 2);
    vprot("p other", OWN2, a, 0x1000, 2);
    vprot("p nowhere", OWN1, 0x20000000UL, 0x1000, 2);
    query("other q", OWN2, a);
    query("free q", OWN1, a + 0x4000000UL);
    vfree("p free", OWN1, a, 0, 0x8000);
}
static void t_owner(void)
{
    DWORD a = alloc("o1", OWN1, 0, 0x10000UL, 0x3000, 4), b, c;
    r[1] = 0;
    call("give", 0x0A, OWN2, a); nl();
    vfree("given 1", OWN1, a, 0, 0x8000);
    vfree("given 2", OWN2, a, 0, 0x8000);
    a = alloc("o2", OWN1, 0, 0x10000UL, 0x3000, 4);
    call("share", 0x0A, 0, a); nl();
    alloc("shared com", OWN3, a, 0x1000, 0x1000, 2);
    vfree("shared free", OWN3, a, 0, 0x8000);
    query("shared q", OWN3, a);
    a = alloc("o3", OWN1, 0, 0x10000UL, 0x3000, 4);
    b = alloc("o4", OWN2, 0, 0x10000UL, 0x3000, 4);
    c = alloc("o5", OWN3, 0, 0x10000UL, 0x3000, 4);
    call("end one", 0x0B, OWN2, 0); nl();
    query("end1 a", OWN1, a); query("end1 b", OWN2, b); query("end1 c", OWN3, c);
    call("end high", 0x0B, 0x12340000UL, 0); nl();
    query("end2 a", OWN1, a); query("end2 c", OWN3, c);
    call("end 3", 0x0B, OWN3, 0); nl();
    query("end3 c", OWN3, c);
}
static void t_stack(void)
{
    DWORD a = alloc("stack", OWN1, 0, 0x40000UL, 0x00102000UL, 4);
    if (!a) return;
    alloc("stack top", OWN1, a + 0x3F000UL, 0x1000, 0x1000, 4);
    /* (asking about a stack's page that was not touched ends Windows 3.1) */
    query("top", OWN1, a + 0x3F000UL);
    *(at(a + 0x30000UL) + 0xEFFC) = 1;
    query("touched", OWN1, a + 0x3E000UL);
    query("touched 32K", OWN1, a + 0x38000UL);
    vfree("stack free", OWN1, a, 0, 0x8000);
}
static void t_lock(void)
{
    DWORD a = alloc("l", OWN1, 0, 0x40000UL, 0x3000, 4);
    quota("quota", 0, 0);
    lock("lock1", 0x18, OWN1, a, 0x1000);
    lock("lock1 again", 0x18, OWN1, a, 0x1000);
    quota("quota low", 1, 0);
    lock("lock29", 0x18, OWN1, a + 0x1000, 29 * 0x1000UL);
    lock("lock31", 0x18, OWN1, a + 0x20000UL, 0x1000);
    quota("quota 40", 1, 40);
    quota("quota?", 0, 0);
    lock("lock31b", 0x18, OWN1, a + 0x20000UL, 0x1000);
    lock("unlock", 0x19, OWN1, a, 0x1000);
    lock("unlock again", 0x19, OWN1, a, 0x1000);
    lock("unlock third", 0x19, OWN1, a, 0x1000);
    lock("unlock part", 0x19, OWN1, a + 0x2000, 0x1000);
    lock("unlock other", 0x19, OWN2, a + 0x20000UL, 0x1000);
    lock("lock size0", 0x18, OWN1, a, 0);
    lock("lock nowhere", 0x18, OWN1, 0x20000000UL, 0x1000);
    vfree("l decom", OWN1, a + 0x20000UL, 0x1000, 0x4000);
    vfree("l free", OWN1, a, 0, 0x8000);
    a = alloc("l res", OWN1, 0, 0x10000UL, 0x2000, 4);
    lock("lock uncom", 0x18, OWN1, a, 0x1000);
    vfree("l res free", OWN1, a, 0, 0x8000);
    quota("quota 30", 1, 30);
}
static void t_map(void)
{
    DWORD m, m2, v, w;
    HFILE f;
    static char buf[16];
    m = map("m paging", 0, 0x12000UL, 4, 0x8000000UL, 0xFFFFFFFFUL);
    v = view("v all", m, OWN1, 0, 0, 0, 4);
    w = view("v second", m, OWN2, 0, 0x10000UL, 0, 4);
    query("v q", OWN1, v);
    view("v odd off", m, OWN1, 0, 0x1000, 0x1000, 4);
    w = view("v off8", m, OWN2, 0, 0x8000, 0x2000, 4);
    if (w) { *at(v + 0x8000) = 0x78; byteat("shared", w); query("w q", OWN2, w); unview("un w8", OWN2, w); }
    w = view("v off64", m, OWN2, 0, 0x10000UL, 0x2000, 4);
    if (w) { *at(v + 0x10000UL) = 0x77; byteat("shared", w); unview("un w64", OWN2, w); }
    view("v off to end", m, OWN2, 0, 0x1000, 0, 4);
    view("v at", m, OWN1, first + 0x1000000UL, 0, 0x1000, 4);
    view("v past", m, OWN1, 0, 0x20000UL, 0, 4);
    view("v long", m, OWN1, 0, 0, 0x20000UL, 4);
    view("v ro", m, OWN1, 0, 0, 0x1000, 2);
    /* (a private copy: Microsoft's refuses it, w16's has it) */
    w = view("wc view", m, OWN1, 0, 0, 0x1000, 8);
    if (w) {
        *at(v) = 0x31; *at(w) = 0x32;
        byteat("wc shared", v); byteat("wc own", w);
        *at(v) = 0;
        unview("wc un", OWN1, w);
    }
    view("v bad", 999, OWN1, 0, 0, 0, 4);
    vfree("v vfree", OWN1, v, 0, 0x8000);
    vprot("v vprot", OWN1, v, 0x1000, 2);
    lock("v lock", 0x18, OWN1, v, 0x1000);
    flush("v flush", OWN1, v, 0);
    flush("bad flush", OWN1, first + 0x4000000UL, 0);
    unview("un other", OWN2, v);
    unview("un", OWN1, v);
    unview("un again", OWN1, v);
    unview("un w", OWN2, w);
    v = view("v after", m, OWN1, 0, 0x10000UL, 0x1000, 4);
    if (v) byteat("kept", v);
    dupmap("dup", m);
    dupmap("dup bad", 999);
    unmap("close", m);
    unmap("close 2", m);
    unmap("close 3", m);
    unview("un last", OWN1, v);
    view("gone", m, OWN1, 0, 0, 0, 4);
    m = map("named", 0xC123, 0x1000, 4, 0x8000000UL, 0xFFFFFFFFUL);
    m2 = map("named 2", 0xC123, 0x1000, 4, 0x8000000UL, 0xFFFFFFFFUL);
    openmap("open", 0xC123);
    openmap("open none", 0xC124);
    unmap("n close", m); unmap("n close 2", m); unmap("n close 3", m); unmap("n close 4", m);
    map("size0", 0, 0, 4, 0x8000000UL, 0xFFFFFFFFUL);
    unmap("size0 close", out0);
    map("m wc", 0, 0x1000, 8, 0x8000000UL, 0xFFFFFFFFUL);
    map("m reserve", 0, 0x20000UL, 4, 0x4000000UL, 0xFFFFFFFFUL);
    unmap("reserve close", out0);
    /* a file */
    f = _lcreat("C:\\TK105.DAT", 0);
    _lwrite(f, "0123456789ABCDEF", 16);
    _lclose(f);
    f = _lopen("C:\\TK105.DAT", OF_READWRITE);
    map("bad file", 0, 0, 4, 0x8000000UL, 0x77);
    m = map("file", 0, 0, 4, 0x8000000UL, (DWORD)f);
    v = view("file v", m, OWN1, 0, 0, 0, 4);
    if (v) {
        byteat("file b1", v + 1); byteat("file b16", v + 16);
        *at(v + 1) = 'x';
        flush("file flush", OWN1, v, 0);
        _llseek(f, 0, 0); _lread(f, buf, 4);
        put("on disk "); buf[4] = 0; put(buf); nl();
        unview("file un", OWN1, v);
    }
    unmap("file close", m);
    _llseek(f, 0, 0); _lread(f, buf, 4); put("after close "); put(buf); nl();
    m = map("file big", 0, 0x3000, 4, 0x8000000UL, (DWORD)f);
    val("len", _llseek(f, 0, 2)); nl();
    unmap("big close", m);
    _lclose(f);
}
static void t_regs(void)
{
    static DWORD dr[6];
    static BYTE ctx[0x1C + 112];
    int i, k;
    call("dr get", 0x14, 0, lin(dr));
    for (i = 0; i < 6; i++) val("d", dr[i]);
    nl();
    dr[0] = 0x12345678UL; dr[5] = 0x400;
    call("dr set", 0x14, 1, lin(dr)); nl();
    dr[0] = 0;
    call("dr get2", 0x14, 0, lin(dr)); val("d", dr[0]); nl();
    dr[0] = 0;
    call("dr back", 0x14, 1, lin(dr)); nl();
    for (i = 0; i < sizeof ctx; i++) ctx[i] = 0x5A;
    r[4] = lin(ctx) + 0x10000UL;
    call("fpu 1", 0x15, 0, 1);
    for (i = k = 0; i < sizeof ctx; i++) k += ctx[i] != 0x5A;
    val("written", k ? 1 : 0); nl();
    call("fpu 0", 0x15, 0, 0); nl();
    r[4] = 0;
}

int __cdecl tmain(void)
{
    InitApp((HINSTANCE)init_regs[5]);
    lf = _lcreat("C:\\TK105.LOG", 0);
    sel = AllocSelector(SELECTOROF((void FAR *)blk));
    r[0] = 0;
    if (!dev_call(r)) { put("none\r\nT end\r\n"); return 0; }
    put("T info\r\n"); t_info();
    put("T alloc\r\n"); t_alloc();
    put("T free\r\n"); t_free();
    put("T prot\r\n"); t_prot();
    put("T owner\r\n"); t_owner();
    put("T lock\r\n"); t_lock();
    put("T map\r\n"); t_map();
    put("T regs\r\n"); t_regs();
    /* (last: it ends the machine where it does not work) */
    put("T stack\r\n"); t_stack();
    FreeSelector(sel);
    put("T end\r\n");
    _lclose(lf);
    return 0;
}
