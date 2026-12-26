/**
 * @file tk104.c
 * @brief Probe TK104: W32SYS.DLL's exports asked directly (ARCHITECTURE.md
 * 12.24): what is a 32-bit file, the program's name from its path, the
 * version and the device's entry point, a file's resources as 16-bit
 * programs get them, the errors of starting a program. Started from
 * WIN.INI load=, it writes C:\TK104.LOG about the files of
 * tests/win32s/w32sysin.py in C:\PT.
 * [TK104] exec=PATH: only that program started with ordinal 3; err=N: only
 * W32SError(N, "first", "second"); both write the answer afterwards.
 */
#include <windows.h>

extern WORD init_regs[];                /* start.asm: DI, the instance, is [5] */
extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

static HFILE lf;
static HMODULE hw;
static char s[400];

static void put(LPCSTR t) { _lwrite(lf, t, lstrlen(t)); }

typedef BOOL (FAR PASCAL *P_ISPE)(LPCSTR, HFILE);
typedef UINT (FAR PASCAL *P_EXEC)(LPCSTR, LPCSTR, UINT);
typedef BOOL (FAR PASCAL *P_INFO)(LPCSTR, LPSTR, UINT, UINT);
typedef HGLOBAL (FAR PASCAL *P_LOAD)(HFILE, LPSTR, LPCSTR, LPCSTR);
typedef HGLOBAL (FAR PASCAL *P_TABLE)(HFILE);
typedef UINT (FAR PASCAL *P_ERR)(UINT, LPCSTR, LPCSTR);
typedef UINT (FAR PASCAL *P_PTR)(LPVOID);
typedef UINT (FAR PASCAL *P_ICON)(HINSTANCE, LPCSTR, UINT);

static void bytes(const BYTE FAR *p, UINT n)
{
    UINT i;
    char b[4];
    for (i = 0; i < n; i++) {
        wsprintf(b, "%02X", p[i]);
        put(b);
        if (i % 32 == 31 && i + 1 < n) put("\r\n  ");
    }
    put("\r\n");
}

/** @brief The next DOS handle: one more than before when one was left open. */
static int next_handle(void)
{
    HFILE f = _lopen("C:\\PT\\TEXT.EXE", OF_READ);
    _lclose(f);
    return f;
}

static void t_ispe(void)
{
    static const char *const f[] = { "GOOD.EXE", "GOOD.DLL", "TEXT.EXE", "STUB.EXE", "SHORT.EXE", "MACH.EXE", "SIG.EXE", "MAGIC.EXE", "NE.EXE", "EMPTY.EXE", "OPT0.EXE", "SUBSYS.EXE" };
    P_ISPE ispe = (P_ISPE)GetProcAddress(hw, MAKEINTRESOURCE(2));
    char n[40];
    int i, h0;
    HFILE h, h2;
    for (i = 0; i < sizeof f / sizeof f[0]; i++) {
        wsprintf(n, "C:\\PT\\%s", (LPSTR)f[i]);
        h = _lopen(n, OF_READ);
        _llseek(h, 5, 0);
        wsprintf(s, "ispe %s %d", (LPSTR)f[i], ispe(NULL, h)); put(s);
        wsprintf(s, " pos %ld", _llseek(h, 0, 1)); put(s);
        _lclose(h);
        h0 = next_handle();
        wsprintf(s, " byname %d", ispe(n, HFILE_ERROR)); put(s);
        wsprintf(s, " zero %d left %d\r\n", ispe(n, 0), next_handle() - h0); put(s);
    }
    h = _lopen("C:\\PT\\GOOD.EXE", OF_READ);
    h2 = _lopen("C:\\PT\\TEXT.EXE", OF_READ);
    wsprintf(s, "ispe good+text %d text+good %d empty+good %d none+good %d", ispe("C:\\PT\\GOOD.EXE", h2), ispe("C:\\PT\\TEXT.EXE", h), ispe("", h), ispe("C:\\PT\\NONE.EXE", h)); put(s);
    _lclose(h); _lclose(h2);
    wsprintf(s, " none %d closed %d\r\n", ispe("C:\\PT\\NONE.EXE", HFILE_ERROR), ispe(NULL, h)); put(s);
}

static void t_info(void)
{
    static const char *const p[] = { "C:\\DIR\\PROG.EXE", "C:PROG.EXE", "PROG", "C:\\DIR.X\\PROG", "a/b/prog.exe", "C:\\DIR\\two.dots.exe", "C:\\DIR\\", "", ".EXE", "C:\\DIR\\LONGFILENAME.EXTENSION" };
    P_INFO info = (P_INFO)GetProcAddress(hw, MAKEINTRESOURCE(4));
    BYTE b[24];
    int i, j;
    UINT r;
    for (i = 0; i < sizeof p / sizeof p[0]; i++) {
        for (j = 0; j < 24; j++) b[j] = 0xCC;
        r = info(p[i], (LPSTR)b, 20, 1);
        wsprintf(s, "peinfo '%s' %u ", (LPSTR)p[i], r); put(s); bytes(b, 24);
    }
    for (i = 0; i < 6; i++) {
        for (j = 0; j < 24; j++) b[j] = 0xCC;
        r = info(p[0], (LPSTR)b, 20, i);
        wsprintf(s, "peinfo which %d: %u ", i, r); put(s); bytes(b, 24);
    }
    for (i = 0; i < 7; i++) {
        for (j = 0; j < 24; j++) b[j] = 0xCC;
        r = info(p[0], (LPSTR)b, i, 1);
        wsprintf(s, "peinfo size %d: %u ", i, r); put(s); bytes(b, 24);
    }
}

static DWORD device(void);
#pragma aux device = "push es" "push di" "xor di, di" "mov es, di" "mov ax, 1684h" "mov bx, 2Dh" \
    "int 2Fh" "mov dx, es" "mov ax, di" "pop di" "pop es" value [dx ax] modify [bx];

static void t_version(void)
{
    BYTE b[8];
    DWORD e = 0xCCCCCCCCL;
    UINT r;
    int j;
    for (j = 0; j < 8; j++) b[j] = 0xCC;
    r = ((P_PTR)GetProcAddress(hw, MAKEINTRESOURCE(12)))(b);
    wsprintf(s, "info %u ", r); put(s); bytes(b, 8);
    r = ((P_PTR)GetProcAddress(hw, MAKEINTRESOURCE(11)))(&e);
    wsprintf(s, "entry %u stored %d device's %d\r\n", r, e != 0xCCCCCCCCL, e == device()); put(s);
}

static void one(HFILE h, LPSTR t, LPCSTR label, LPCSTR name, LPCSTR type)
{
    /* (the text resources end with a full stop: what the block has after it
       is not theirs) */
    HGLOBAL g = ((P_LOAD)GetProcAddress(hw, MAKEINTRESOURCE(6)))(h, t, name, type);
    wsprintf(s, "res %s ", label); put(s);
    if (!g) { put("0\r\n"); return; }
    {
        DWORD n = GlobalSize(g);
        BYTE FAR *p = (BYTE FAR *)GlobalLock(g);
        UINT k = n > 160 ? 160 : (UINT)n;
        wsprintf(s, "flags %04X size %lu ", GlobalFlags(g), n); put(s);
        if (type == RT_RCDATA)
            for (k = 0; k < (UINT)n && p[k] != '.'; k++) ;
        else if (type == RT_STRING) k = 12;
        else if (type == RT_GROUP_ICON) k = 20;
        bytes(p, k);
    }
    GlobalUnlock(g);
    GlobalFree(g);
}

/** @brief The log written out: the next call may be the last. */
static void flush(void)
{
    _lclose(lf);
    lf = _lopen("C:\\TK104.LOG", OF_WRITE);
    _llseek(lf, 0, 2);
}

static void t_res(BOOL versions)
{
    static const char *const f[] = { "GOOD.EXE", "TEXT.EXE", "NORES.EXE", "VER.EXE" };
    int i, k;
    char n[40];
    HFILE h;
    HGLOBAL g;
    LPSTR t;
    for (i = 0; i < 4; i++) {
        wsprintf(n, "C:\\PT\\%s", (LPSTR)f[i]);
        h = _lopen(n, OF_READ);
        _llseek(h, 5, 0);
        g = ((P_TABLE)GetProcAddress(hw, MAKEINTRESOURCE(7)))(h);
        wsprintf(s, "table %s %d", (LPSTR)f[i], g != 0); put(s);
        if (g) {
            wsprintf(s, " flags %04X size %lu\r\n  ", GlobalFlags(g), GlobalSize(g)); put(s);
            t = GlobalLock(g);
            bytes((BYTE FAR *)t, GlobalSize(g) > 1024 ? 1024 : (UINT)GlobalSize(g));
            if (i == 0 && !versions) {
                for (k = 1; k <= 12; k++) {
                    wsprintf(n, "lang%d", k);
                    one(h, t, n, MAKEINTRESOURCE(k), RT_RCDATA);
                }
                one(h, t, "none", MAKEINTRESOURCE(99), RT_RCDATA);
                one(h, t, "notype", MAKEINTRESOURCE(1), MAKEINTRESOURCE(77));
                one(h, t, "menu", MAKEINTRESOURCE(1), RT_MENU);
                one(h, t, "dialog", MAKEINTRESOURCE(1), RT_DIALOG);
                one(h, t, "accel", MAKEINTRESOURCE(1), RT_ACCELERATOR);
                one(h, t, "string", MAKEINTRESOURCE(1), RT_STRING);
                one(h, t, "icon", MAKEINTRESOURCE(1), RT_ICON);
                one(h, t, "gicon", MAKEINTRESOURCE(1), RT_GROUP_ICON);
                one(h, t, "named", "Bar", "Foo");
                one(h, t, "namedupper", "BAR", "FOO");
                one(h, t, "namedlower", "bar", "foo");
                one(h, t, "hash", "#1", "#10");
            }
            if (versions) { put("version next\r\n"); flush(); }
            if (versions) one(h, t, "version", MAKEINTRESOURCE(1), MAKEINTRESOURCE(16));
            GlobalUnlock(g);
            GlobalFree(g);
        } else
            put("\r\n");
        _lclose(h);
    }
}

static void t_exec(void)
{
    static const char *const f[] = { "C:\\PT\\NONE.EXE", "C:\\NODIR\\X.EXE", "C:\\PT\\TEXT.EXE", "C:\\PT\\STUB.EXE", "C:\\PT\\SHORT.EXE", "C:\\PT\\SIG.EXE", "C:\\PT\\NE.EXE", "C:\\PT\\EMPTY.EXE" };
    P_EXEC ex = (P_EXEC)GetProcAddress(hw, MAKEINTRESOURCE(3));
    int i;
    for (i = 0; i < sizeof f / sizeof f[0]; i++) {
        UINT r = ex(f[i], "\1 \r", SW_SHOWNORMAL);
        wsprintf(s, "exec %s %u\r\n", (LPSTR)f[i], r); put(s);
    }
}

static void t_icon(void)
{
    HINSTANCE sh = LoadLibrary("SHELL.DLL");
    P_ICON p = (P_ICON)GetProcAddress(sh, "ExtractIcon");
    if (!p) return;
    wsprintf(s, "icons %u %u text %u\r\n", p(sh, "C:\\PT\\GOOD.EXE", (UINT)-1), p(sh, "C:\\PT\\GOOD.EXE", 0) > 1, p(sh, "C:\\PT\\TEXT.EXE", (UINT)-1)); put(s);
}

/** @brief The program. */
int __cdecl __far tmain(void)
{
    char e[80];
    int n;
    WaitEvent(0);
    InitApp((HINSTANCE)init_regs[5]);   /* (a queue: no message box without one) */
    lf = _lcreat("C:\\TK104.LOG", 0);
    hw = LoadLibrary("W32SYS.DLL");
    GetProfileString("TK104", "exec", "", e, sizeof e);
    n = GetProfileInt("TK104", "err", 0);
    if (e[0]) {
        UINT r = ((P_EXEC)GetProcAddress(hw, MAKEINTRESOURCE(3)))(e, "\1 \r", SW_SHOWNORMAL);
        wsprintf(s, "exec %s %s\r\n", (LPSTR)e, r > 32 ? (LPSTR)"started" : (LPSTR)"error"); put(s);
        wsprintf(s, "answer %u\r\n", r > 33 ? 34 : r); put(s);
    } else if (n) {
        UINT r = ((P_ERR)GetProcAddress(hw, MAKEINTRESOURCE(10)))(n, "first", "second");
        wsprintf(s, "err %d %u\r\n", n, r); put(s);
    } else {
        t_ispe(); t_info(); t_version(); t_res(FALSE); t_exec(); flush(); t_icon(); flush(); t_res(TRUE);
    }
    put("TK104 end\r\n");
    _lclose(lf);
    return 0;
}
