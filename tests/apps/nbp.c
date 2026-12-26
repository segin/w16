/**
 * @file nbp.c
 * @brief NBP.EXE (a Windows program) and NBD.EXE (the same for DOS), the
 * test programs of the virtual NetBIOS device (ARCHITECTURE.md 12.8;
 * tests/nbprobe.sh): Network Control Blocks through INT 5Ch and INT 2Ah,
 * to a LANA of the probe VxD VXL.386 (tests/vxd/vxl.c), one of the
 * real-mode NetBIOS stand-in NBSTUB.COM (tests/dos/nbstub.asm) and none.
 *
 * One line for each call: AX after it, then what is in the block (return
 * code, completion code, LSN, name number, length, the names' first bytes,
 * time-outs, whether the pointers are the program's own) and in the
 * buffers; one more when it has ended, with what the POST routine got. No
 * addresses, so that two systems' logs can be compared.
 *
 * NBP.EXE writes C:\NBP.LOG, runs NBD.EXE in a DOS box (C:\NBD.LOG) and
 * ends Windows. WIN.INI [nbp] arg=x: only that the box ends with a command
 * pending; k: NBP does. The name's first letter tells VXL.386 what to do: D end it
 * later, I at once, H never (but by a cancel), E refuse it.
 */
#ifndef FORDOS
#include <windows.h>
#else
#include <dos.h>
#include <fcntl.h>
#include <io.h>
typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef unsigned long DWORD;
#define FAR __far
#endif
#include <i86.h>

#define PM 3                            /* VXL.386's LANA */
#define V86 0                           /* NBSTUB.COM's */

#pragma pack(1)
struct ncb {
    BYTE cmd, ret, lsn, num;
    BYTE FAR *buf;
    WORD len;
    BYTE call[16], name[16], rto, sto;
    void (__interrupt FAR *post)();
    BYTE lana, cplt, res[14];
};
#pragma pack()

#define N 42
static struct ncb n[N];
static BYTE data[N][16], data2[N][8];
static volatile int posts, post_al, post_ret, post_own, post_data;
static int fh;
static BYTE FAR *stub;                  /* NBSTUB's record of the calls */

static WORD nbint(WORD ax, struct ncb FAR *p);
#pragma aux nbint = "int 5Ch" parm [ax] [es bx] value [ax] modify [cx dx si di];
static WORD nb2a(WORD ax, struct ncb FAR *p);
#pragma aux nb2a = "int 2Ah" parm [ax] [es bx] value [ax] modify [cx dx si di];

static WORD commit(WORD h);
#pragma aux commit = "mov ah, 68h" "int 21h" parm [bx] value [ax];

/** @brief Text to the log. */
static void out(const char *s)
{
    int k = 0;
    while (s[k]) k++;
#ifdef FORDOS
    write(fh, s, k);
#else
    _lwrite(fh, s, k);
#endif
}
/** @brief What is written so far kept, whatever comes. */
static void keep(void)
{
    commit(fh);
}
/** @brief A blank, a name, a number in hexadecimal. */
static void num(const char *name, WORD v, int digits)
{
    char t[5];
    int i;
    out(" "); out(name); out("=");
    for (i = 0; i < digits; i++) t[i] = "0123456789ABCDEF"[v >> 4 * (digits - 1 - i) & 15];
    t[digits] = 0;
    out(t);
}
/** @brief A blank, a name, k bytes as text. */
static void text(const char *name, const BYTE FAR *p, int k)
{
    char t[20];
    int i;
    out(" "); out(name); out("=");
    for (i = 0; i < k; i++) t[i] = p[i] >= ' ' && p[i] < 127 ? p[i] : '.';
    t[k] = 0;
    out(t);
}

/** @brief The POST routine: AL the return code, ES:BX the block. */
static void __interrupt FAR posted(union INTPACK r)
{
    struct ncb FAR *p = (struct ncb FAR *)MK_FP(r.w.es, r.w.bx);
    int i;
    posts++;
    post_al = r.h.al;
    post_own = 0;
    for (i = 0; i < N; i++) if ((struct ncb FAR *)&n[i] == p) post_own = i + 1;
    if (post_own) { post_ret = p->ret << 8 | p->cplt; post_data = data[post_own - 1][0]; }
}

/** @brief The clock, in 55 ms. */
static DWORD ticks(void)
{
#ifdef FORDOS
    return *(volatile DWORD FAR *)MK_FP(0x40, 0x6C);
#else
    return GetTickCount() / 55;
#endif
}
/** @brief Some time for the others. */
static void rest(void)
{
#ifdef FORDOS
    union REGS r;
    int86(0x28, &r, &r);
#else
    MSG m;
    if (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
#endif
}

/** @brief Has the command a second buffer? */
static int chained(int cmd) { cmd &= 0x7F; return cmd == 0x17 || cmd == 0x48 || cmd == 0x72; }
/** @brief A block made ready. @param i which @param mode for VXL.386
 *         @param post with a POST routine @param len the buffer's bytes */
static void set(int i, int lana, int cmd, char mode, int post, int len)
{
    int k;
    BYTE *b = (BYTE *)&n[i];
    for (k = 0; k < sizeof n[0]; k++) b[k] = 0;
    n[i].cmd = (BYTE)cmd; n[i].lana = (BYTE)lana;
    n[i].lsn = 1; n[i].num = 2;
    for (k = 0; k < 16; k++) { n[i].call[k] = 'c'; n[i].name[k] = 'n'; data[i][k] = (BYTE)('a' + k); }
    for (k = 0; k < 8; k++) data2[i][k] = (BYTE)('A' + k);
    n[i].name[0] = mode;
    if (len) n[i].buf = data[i];
    n[i].len = len;
    n[i].rto = 3; n[i].sto = 4;
    if (chained(cmd)) {
        *(WORD *)n[i].call = 4;
        *(BYTE FAR **)(n[i].call + 2) = data2[i];
    }
    /* (what the pointers were, for VXL.386) */
    *(BYTE FAR **)n[i].res = n[i].buf;
    *(BYTE FAR **)(n[i].res + 4) = data2[i];
    if (post) n[i].post = posted;
}
/** @brief What is in block i now. */
static void show(int i)
{
    struct ncb *p = &n[i];
    int chain = chained(p->cmd);
    num("cmd", p->cmd, 2); num("ret", p->ret, 2); num("cplt", p->cplt, 2);
    num("lsn", p->lsn, 2); num("num", p->num, 2); num("len", p->len, 4);
    if (!chain) text("call", p->call, 4);
    else out(*(WORD *)p->call == 4 && *(BYTE FAR **)(p->call + 2) == (BYTE FAR *)data2[i] ? " call=own" : " call=CHANGED");
    text("name", p->name, 4);
    num("rto", p->rto, 2); num("sto", p->sto, 2); num("lana", p->lana, 2);
    out(*(BYTE FAR **)p->res == p->buf ? " buf=own" : " buf=CHANGED");
    num("res", p->res[12] << 8 | p->res[13], 4);
    text("data", data[i], 12);
    if (chain) text("data2", data2[i], 8);
}
/** @brief What NBSTUB.COM saw since the last time: how many of each
 *         interrupt, the last command, whether the block was ours. */
static void seen(int i)
{
    static WORD l5, l2;
    WORD c5, c2;
    (void)i;
    if (!stub) return;
    c5 = *(WORD FAR *)stub; c2 = *(WORD FAR *)(stub + 0x60);
    out("\r\n    stub");
    num("5c", c5 - l5, 2); num("2a", c2 - l2, 2);
    if (c5 != l5) {
        num("cmd", stub[8], 2); num("rto", stub[8 + 0x2A], 2); num("sto", stub[8 + 0x2B], 2);
        num("len", *(WORD FAR *)(stub + 8 + 8), 4);
#ifdef FORDOS
        out(*(WORD FAR *)(stub + 4) == FP_SEG((void FAR *)&n[i]) && *(WORD FAR *)(stub + 6) == FP_OFF((void FAR *)&n[i])
            ? " block=own" : " block=copy");
        out(*(BYTE FAR * FAR *)(stub + 8 + 4) == n[i].buf ? " buf=own" : " buf=mapped");
#endif
        text("b1", stub + 0x48, 8);
        if ((stub[8] & 0x7F) == 0x17) text("b2", stub + 0x50, 8);
    }
    l5 = c5; l2 = c2;
}
/** @brief Hand block i over. @param via 5Ch, or 2Ah with that AH in the
 *         high byte @return AX */
static WORD issue(int i, WORD via)
{
    return (via & 0xFF) == 0x5C ? nbint(0x0100, &n[i]) : nb2a(via & 0xFF00, &n[i]);
}
/** @brief Wait for block i's end (3 s), its POST (want: how many) with it. */
static int ended(int i, int want)
{
    DWORD t = ticks();
    volatile struct ncb *p = &n[i];
    while (p->cplt == 0xFF || posts < want) {
        if (ticks() - t > 55) return 0;
        rest();
    }
    return 1;
}

/** @brief One command, begin to end. */
static void one(const char *tag, WORD via, int lana, int cmd, char mode, int post, int len)
{
    WORD ax;
    int early;
    set(0, lana, cmd, mode, post, len);
    posts = 0;
    ax = issue(0, via);
    early = posts;
    keep();
    out(tag); num("via", via, 4); num("ax", ax, 4);
    if (cmd & 0x80 && n[0].cplt == 0xFF) {
        out(" pending"); num("ret", n[0].ret, 2);
        if (lana != PM) seen(0);
        if (!ended(0, post)) out(" NEVER");
    } else if (lana != PM) seen(0);
    out("\r\n   "); show(0);
    if (cmd & 0x80 && post) {
        num("posts", posts, 1); num("early", early, 1);
        if (posts) { num("al", post_al, 2); num("own", post_own, 2); num("then", post_ret, 4); num("data", post_data, 2); }
    }
    out("\r\n");
}

/** @brief A pending command cancelled, then once more. */
static void cancel(const char *tag, int lana, int post, char mode)
{
    WORD ax, a2;
    set(0, lana, 0x95, mode, post, 8);
    posts = 0;
    keep();
    ax = issue(0, 0x5C);
    set(1, lana, 0x35, 'C', 0, 0);
    n[1].buf = (BYTE FAR *)&n[0];
    *(BYTE FAR **)n[1].res = n[1].buf;
    a2 = issue(1, 0x5C);
    out(tag); num("ax", ax, 4); num("cancel", a2, 4);
    num("posts", posts, 1);
    if (!ended(0, post)) out(" NEVER");
    out("\r\n   "); show(1);
    out("\r\n   "); show(0);
    if (post) { num("posts", posts, 1); num("al", post_al, 2); num("own", post_own, 2); num("then", post_ret, 4); }
    set(1, lana, 0x35, 'C', 0, 0);
    n[1].buf = (BYTE FAR *)&n[0];
    *(BYTE FAR **)n[1].res = n[1].buf;
    a2 = issue(1, 0x5C);
    out("\r\n    again"); num("ax", a2, 4); show(1);
    out("\r\n");
}

/** @brief Many pending at once, then all cancelled (Microsoft's device
 *         has room for 44, and none for a cancel after that). */
static void many(const char *tag, int lana)
{
    int i, k, c = 0;
    WORD ax = 0;
    keep();
    for (k = 0; k < N - 1; k++) {
        set(k, lana, 0x95, 'H', 0, 8);
        ax = issue(k, 0x5C);
        if (ax & 0xFF) break;
    }
    out(tag); num("taken", k, 2); num("ax", ax, 4); num("ret", n[k].ret, 2); num("cplt", n[k].cplt, 2);
    keep();
    for (i = 0; i < k; i++) {
        set(N - 1, lana, 0x35, 'C', 0, 0);
        n[N - 1].buf = (BYTE FAR *)&n[i];
        ax = issue(N - 1, 0x5C);
        if (!(ax & 0xFF)) c++;
    }
    num("cancelled", c, 2);
    out("\r\n");
}

/** @brief All of it. */
static void tests(void)
{
    static const BYTE cmds[] = { 0x10, 0x11, 0x12, 0x14, 0x15, 0x16, 0x17, 0x20, 0x21, 0x22, 0x23, 0x30, 0x31, 0x32,
        0x33, 0x34, 0x36, 0x48, 0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x7B, 0x7C, 0x7D,
        0x7F, 0x05, 0x40 };
    int i, l;
    /* (a buffer that NBSTUB gets as it is it is to leave alone: it is a
     * selector, or another VM's memory by then) */
    if (stub) *(WORD FAR *)(stub + 0x58) = FP_SEG((void FAR *)data);
    for (l = PM; l >= 0; l -= PM - V86) {
        out(l == PM ? "== VXL's LANA\r\n" : "== NBSTUB's LANA\r\n");
        for (i = 0; i < sizeof cmds; i++) {
            /* (NBSTUB: an invalid command ends at once; 72h has two
             * buffers there, which Microsoft's device does not translate) */
            if (l == V86 && (cmds[i] == 0x7F || cmds[i] == 0x72)) continue;
            one("sync", 0x5C, l, cmds[i], 'D', 0, 8);
#ifdef FORDOS
            /* (00h-0Fh go from V86 mode to the real-mode NetBIOS as they
             * are, whatever the LANA: it would end this one in another VM) */
            if (cmds[i] < 0x10) continue;
#endif
            one("async", 0x5C, l, cmds[i] | 0x80, 'D', 1, 8);
        }
        one("no buffer", 0x5C, l, 0x05, 'D', 0, 0);
        one("no buffer", 0x5C, l, 0x40, 'D', 0, 0);
        one("no buffer", 0x5C, l, 0x15, 'D', 0, 0);
        one("no buffer", 0x5C, l, 0x95, 'D', 1, 0);
        one("no post", 0x5C, l, 0x95, 'D', 0, 8);
        one("no post", 0x5C, l, 0xB3, 'D', 0, 16);
        one("2a sync", 0x012A, l, 0x15, 'D', 0, 8);
        one("2a sync", 0x012A, l, 0x32, 'D', 0, 8);
        one("2a async", 0x012A, l, 0x95, 'D', 1, 8);
        one("2a sync", 0x042A, l, 0x15, 'D', 0, 8);
        one("2a async", 0x042A, l, 0x95, 'D', 1, 8);
        if (l == PM) {
            one("at once", 0x5C, l, 0x95, 'I', 1, 8);
            one("at once", 0x5C, l, 0x15, 'I', 0, 8);
            one("refused", 0x5C, l, 0x95, 'E', 1, 8);
            one("refused", 0x5C, l, 0x15, 'E', 0, 8);
            one("refused", 0x5C, l, 0x30, 'E', 0, 0);
            one("refused", 0x012A, l, 0x15, 'E', 0, 8);
            one("refused", 0x042A, l, 0x15, 'E', 0, 8);
            one("ends 5", 0x5C, l, 0x95, '5', 1, 8);
            one("ends 5", 0x5C, l, 0x15, '5', 0, 8);
            one("ends 5", 0x012A, l, 0x15, '5', 0, 8);
        }
        if (l == V86 && stub) *(WORD FAR *)(stub + 0x8A) = 1;   /* (nothing ends) */
        cancel("cancel", l, 0, 'H');
        cancel("cancel post", l, 1, 'H');
        if (l == PM) many("many", l);
        if (l == V86 && stub) *(WORD FAR *)(stub + 0x8A) = 0;
    }
    out("== others\r\n");
    one("LANA 6", 0x5C, 6, 0x15, 'D', 0, 8);
    one("LANA 6", 0x5C, 6, 0x95, 'D', 1, 8);
    one("LANA 6", 0x012A, 6, 0x15, 'D', 0, 8);
    one("LANA 6", 0x5C, 6, 0x7F, 'D', 0, 0);
    one("LANA 8", 0x5C, 8, 0x15, 'D', 0, 8);
    one("LANA 8", 0x5C, 8, 0x05, 'D', 0, 0);
    one("LANA FF", 0x5C, 0xFF, 0x33, 'D', 0, 8);
    {
        WORD ax = nb2a(0, &n[0]);
        out("INT 2Ah AH=0"); num("ax", ax, 4); out("\r\n");
    }
}

#ifdef FORDOS
int main(int argc, char **argv)
{
    WORD FAR *v = (WORD FAR *)MK_FP(0, 0x61 * 4);
    fh = open("C:\\NBD.LOG", O_WRONLY | O_CREAT | O_TRUNC | O_BINARY, 0600);
    if (*v == 0x110) stub = (BYTE FAR *)MK_FP(v[1], v[0]);
    if (argc > 1 && argv[1][0] == 'x') {
        set(0, PM, 0x95, 'H', 1, 8);
        num("left ax", issue(0, 0x5C), 4); show(0); out("\r\n");
        close(fh);
    } else {
        tests();
        out("end\r\n");
        close(fh);
    }
    fh = open("C:\\NBD.DON", O_WRONLY | O_CREAT | O_TRUNC | O_BINARY, 0600);
    close(fh);
    return 0;
}
#else
/** @brief A selector for a real-mode segment. */
static BYTE FAR *real(WORD seg, WORD off)
{
    WORD sel = AllocSelector(FP_SEG((void FAR *)&fh));
    SetSelectorBase(sel, (DWORD)seg << 4);
    SetSelectorLimit(sel, 0xFFFFL);
    return (BYTE FAR *)MK_FP(sel, off);
}

int PASCAL WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR cmd, int show_)
{
    WORD FAR *v = (WORD FAR *)real(0, 0x61 * 4);
    DWORD t;
    HFILE h;
    static char arg[8];
    (void)hi; (void)hp; (void)cmd; (void)show_;
    GetProfileString("nbp", "arg", "", arg, sizeof arg);
    fh = _lcreat("C:\\NBP.LOG", 0);
    if (*v == 0x110) stub = real(v[1], v[0]);
    if (arg[0] == 'k') {
        set(0, PM, 0x95, 'H', 1, 8);
        num("left ax", issue(0, 0x5C), 4); out("\r\n");
        _lclose(fh);
    } else {
        if (arg[0] != 'x') tests();
        out("end\r\n");
        _lclose(fh);
        WinExec(arg[0] == 'x' ? "C:\\NBD.EXE x" : "C:\\NBD.EXE", SW_SHOWNORMAL);
        for (t = GetTickCount(); GetTickCount() - t < 120000; ) {
            rest();
            if ((h = _lopen("C:\\NBD.DON", OF_READ)) != HFILE_ERROR) { _lclose(h); break; }
        }
        for (t = GetTickCount(); GetTickCount() - t < 8000; ) rest();
    }
    ExitWindows(0, 0);
    return 0;
}
#endif
