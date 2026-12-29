/**
 * @file us63.c
 * @brief Probe US63: what USER's string functions leave in the registers a
 *        function may change (BX, CX, DX, ES, the flags), beside their
 *        results. Programs count on it without knowing: Microsoft's
 *        WINOLDAP.MOD lost its icon's title when lstrcmpi left others
 *        (ARCHITECTURE.md 10). ES and DX as "a", "b" (the first and second
 *        string's segment), "ds", else a number or "other"; BX, CX, DX as
 *        distances from a string where they are near one.
 *        (OpenWatcom 16-bit Windows)
 */
#include <windows.h>

extern WORD __cdecl init_regs[7];       /* start.asm */
extern void __cdecl log_write(const char FAR *buf, WORD len);
extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

static void tk_puts(LPCSTR s) { log_write(s, lstrlen(s)); }

static WORD r_ax, r_bx, r_cx, r_dx, r_es, r_fl;
static FARPROC fn;
static WORD arg[5];

/** @brief fn called with n words of arg[] pushed (the first pushed first), BX
 *         1111h, CX 2222h, DX 3333h, ES 0 before. */
static void go(int n);
#pragma aux go = \
    "xor si, si" "jcxz L2" \
    "L1: push word ptr arg[si]" "add si, 2" "loop L1" \
    "L2: mov bx, 1111h" "mov cx, 2222h" "mov dx, 3333h" "xor ax, ax" "mov es, ax" \
    "call dword ptr fn" \
    "mov r_ax, ax" "mov r_bx, bx" "mov r_cx, cx" "mov r_dx, dx" "mov r_es, es" \
    "pushf" "pop r_fl" "cld" \
    parm [cx] modify [ax bx cx dx si es];

static LPSTR a, b;

static void reg(const char *name, WORD v)
{
    static char t[40];
    WORD k;
    if (v == SELECTOROF(a))
        wsprintf(t, " %s a", (LPSTR)name);
    else if (v == SELECTOROF(b))
        wsprintf(t, " %s b", (LPSTR)name);
    else if (v == SELECTOROF((LPSTR)t))
        wsprintf(t, " %s ds", (LPSTR)name);
    else if ((k = v - OFFSETOF(a)) < 40 && OFFSETOF(a))
        wsprintf(t, " %s a+%d", (LPSTR)name, k);
    else if ((k = v - OFFSETOF(b)) < 40 && OFFSETOF(b))
        wsprintf(t, " %s b+%d", (LPSTR)name, k);
    else if (v < 0x100 || v == 0x1111 || v == 0x2222 || v == 0x3333 || v >= 0xFFF0)
        wsprintf(t, " %s %04x", (LPSTR)name, v);
    else
        wsprintf(t, " %s other", (LPSTR)name);
    tk_puts(t);
}
static void show(const char *what)
{
    static char t[100];
    wsprintf(t, "%s '%s' '%s': ax %d", (LPSTR)what, a, b, r_ax);
    tk_puts(t);
    reg("bx", r_bx);
    reg("cx", r_cx);
    reg("dx", r_dx);
    reg("es", r_es);
    wsprintf(t, " %s%s%s\r\n", (LPSTR)(r_fl & 0x40 ? "z" : "-"), (LPSTR)(r_fl & 0x80 ? "s" : "-"), (LPSTR)(r_fl & 1 ? "c" : "-"));
    tk_puts(t);
}

int __cdecl tmain(void)
{
    static const char *const s[] = { "COMMAND", "COMMAND", "command", "COMMAND", "Command", "COMMAND.COM", "COMMAND.COM", "COMMAND",
        "", "", "", "A", "A", "", "B", "A", "a", "B", "WIN", "COMMAND", "\xC4x", "\xE4x" };
    HMODULE m = GetModuleHandle("USER");
    HGLOBAL ga = GlobalAlloc(GMEM_FIXED, 256), gb = GlobalAlloc(GMEM_FIXED, 256);
    int i;
    WaitEvent(0);
    InitApp((HINSTANCE)init_regs[4]);
    a = (LPSTR)GlobalLock(ga) + 0x20;
    b = (LPSTR)GlobalLock(gb) + 0x60;
    for (i = 0; i < sizeof s / sizeof s[0]; i += 2) {
        lstrcpy(a, s[i]);
        lstrcpy(b, s[i + 1]);
        arg[0] = SELECTOROF(a); arg[1] = OFFSETOF(a); arg[2] = SELECTOROF(b); arg[3] = OFFSETOF(b);
        fn = GetProcAddress(m, MAKEINTRESOURCE(471));
        go(4);
        show("lstrcmpi");
        fn = GetProcAddress(m, MAKEINTRESOURCE(430));
        go(4);
        show("lstrcmp");
    }
    *b = 0;
    for (i = 0; i < 6; i += 2) {
        lstrcpy(a, s[i + 1]);
        arg[0] = SELECTOROF(a); arg[1] = OFFSETOF(a);
        fn = GetProcAddress(m, MAKEINTRESOURCE(472)); go(2); show("AnsiNext");
        fn = GetProcAddress(m, MAKEINTRESOURCE(431)); go(2); show("AnsiUpper");
        fn = GetProcAddress(m, MAKEINTRESOURCE(432)); go(2); show("AnsiLower");
        arg[2] = SELECTOROF(a); arg[3] = OFFSETOF(a) + 3;
        fn = GetProcAddress(m, MAKEINTRESOURCE(473)); go(4); show("AnsiPrev");
    }
    a[0] = 'q'; a[1] = 0;
    for (i = 433; i <= 436; i++) {
        static char t[20];
        arg[0] = 'q';
        fn = GetProcAddress(m, MAKEINTRESOURCE(i));
        go(1);
        wsprintf(t, "IsChar %d", i);
        show(t);
    }
    tk_puts("US63 done\r\n");
    return 0;
}
