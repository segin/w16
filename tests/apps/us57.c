/**
 * @file us57.c
 * @brief Probe US57: USER's network functions (USER.499-532) with a driver
 * (NETT.DRV, tests/drv/nett.c) and without: which calls reach it with bad
 * arguments, WNetGetCaps, WNetErrorText, WNetRestoreConnection with its
 * boxes; and what WfW 3.11 changed elsewhere: OpenFile with network names,
 * GetExePtr with handles that are none, WIN /N (ARCHITECTURE.md 10).
 *
 * Run as the shell on Windows 3.1, WfW 3.11 and w16 (tests/wnetcmp.sh).
 * C:\NET.LOG gets the calls the driver got, with a line "# name" of this
 * program's before each step; texts are logged as lengths only.
 */
#include <windows.h>

#define TK_REF "us57ref.h"
#include "tklog.h"

extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);
extern WORD FAR PASCAL GetExePtr(WORD);
extern WORD FAR PASCAL WNetGetCaps(WORD);
extern WORD FAR PASCAL WNetRestoreConnection(HWND, LPSTR);
typedef WORD (FAR PASCAL *ETEXT)(WORD, LPSTR, WORD);

static const char netini[] = "C:\\NET.INI";
static HWND wnd;
static char buf[300];

/** @brief Bytes set to 0. */
static void clear(LPVOID p, WORD size)
{
    BYTE FAR *b = p;
    while (size--) *b++ = 0;
}

/** @brief A line of ours in the driver's log. */
static void mark(LPCSTR s)
{
    char l[80];
    HFILE f = _lopen("C:\\NET.LOG", OF_WRITE);
    if (f == HFILE_ERROR)
        f = _lcreat("C:\\NET.LOG", 0);
    else
        _llseek(f, 0, 2);
    _lwrite(f, l, wsprintf(l, "# %s\r\n", s));
    _lclose(f);
}

/** @brief USER's function by ordinal, with words as they are pushed. */
static WORD call(WORD ord, WORD count, WORD FAR *a)
{
    FARPROC f = GetProcAddress(GetModuleHandle("USER"), MAKEINTRESOURCE(ord));
    WORD s0 = 0, r = 0;
    __asm {
        mov s0, sp
        les bx, a
        mov cx, count
    l1: jcxz l2
        push word ptr es:[bx]
        add bx, 2
        dec cx
        jmp l1
    l2: call dword ptr f
        mov r, ax
        mov sp, s0
    }
    return r;
}

/* the kinds of arguments a function takes, and a good and bad ones of each:
   s a string, S one that may be NULL, w a WORD's place, d a DWORD's, b a
   buffer, h a window, i a number */
static const struct { WORD ord; const char *name, *args; } fn[] = {
    { 501, "OpenJob", "sSiw" }, { 502, "CloseJob", "iws" }, { 503, "AbortJob", "si" },
    { 504, "HoldJob", "si" }, { 505, "ReleaseJob", "si" }, { 506, "CancelJob", "si" },
    { 507, "SetJobCopies", "sii" }, { 508, "WatchQueue", "hsSi" }, { 509, "UnwatchQueue", "s" },
    { 510, "LockQueueData", "sSd" }, { 511, "UnlockQueueData", "s" }, { 512, "GetConnection", "sbw" },
    { 514, "DeviceMode", "h" }, { 515, "BrowseDialog", "hib" }, { 516, "GetUser", "bw" },
    { 517, "AddConnection", "sSS" }, { 518, "CancelConnection", "si" }, { 519, "GetError", "w" },
    { 520, "GetErrorText", "ibw" }, { 525, "ConnectDialog", "hi" }, { 526, "DisconnectDialog", "hi" },
    { 527, "ConnectionDialog", "hi" }, { 528, "ViewQueueDialog", "hs" }, { 530, "GetDirectoryType", "sw" },
    { 531, "DirectoryNotify", "hsi" }
};

/** @brief A selector that is none, now. */
static WORD nothing(void)
{
    WORD s = 0xFFF7, r = 1;
    while (r && s > 0x100) {
        __asm {
            xor ax, ax
            verr s
            jnz no
            inc ax
        no: mov r, ax
        }
        if (r) s -= 8;
    }
    return s;
}

/** @brief One argument's words. @param how 0 good, 1 NULL or 0, 2 a bad selector, 3 a selector past its limit */
static WORD put(WORD FAR *w, char kind, int how)
{
    static char name[8];
    static DWORD place;
    static WORD size;
    LPVOID p;
    size = sizeof buf;
    lstrcpy(name, "LPT1");
    if (kind == 'i') { w[0] = 900; return 1; }
    if (kind == 'h') { w[0] = how == 0 ? (WORD)wnd : how == 1 ? 0 : how == 2 ? 0x1234 : (WORD)wnd + 2; return 1; }
    p = kind == 'b' ? (LPVOID)buf : kind == 'w' ? (LPVOID)&size : kind == 'd' ? (LPVOID)&place : (LPVOID)name;
    if (how == 1) p = 0;
    if (how == 2) p = MAKELP(nothing(), 0);
    if (how == 3) p = MAKELP(GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, 32), 0xFFF0);
    w[0] = HIWORD((DWORD)p);
    w[1] = LOWORD((DWORD)p);
    return 2;
}

/** @brief Every function with each argument bad in turn. */
static void arguments(void)
{
    WORD i, j, k, how, c, a[12], r;
    char t[60];
    for (i = 0; i < sizeof fn / sizeof *fn; i++)
        for (j = 0; j == 0 || fn[i].args[j]; j++)
            for (how = j ? 1 : 0; how < 4; how++) {
                if (fn[i].args[j] == 'i' && how) continue;
                for (c = k = 0; fn[i].args[k]; k++)
                    c += put(a + c, fn[i].args[k], k == j ? how : 0);
                wsprintf(t, "%s %u%c %u", (LPSTR)fn[i].name, j, how ? fn[i].args[j] : '-', how);
                mark(t);
                r = call(fn[i].ord, c, a);
                obs(t, r);
            }
}

/** @brief WNetGetCaps. */
static void caps(void)
{
    static const WORD x[] = { 0x7FFF, 0x8000, 0xFFFE };
    WORD i;
    mark("caps");
    for (i = 0; i <= 14; i++) obsn("caps", i, WNetGetCaps(i));
    for (i = 0; i < 3; i++) obsn("caps", x[i], WNetGetCaps(x[i]));
    obs("caps(-1) is the driver", WNetGetCaps(0xFFFF) == (WORD)GetModuleHandle("NETT") || WNetGetCaps(0xFFFF) > 32);
    WritePrivateProfileString("caps", "8", "FFFF", netini);
    WriteProfileString("Network", "DefaultDialogs", "1");
    obs("caps 8, DefaultDialogs=1", WNetGetCaps(8));
    WriteProfileString("Network", "DefaultDialogs", "0");
    obs("caps 8, DefaultDialogs=0", WNetGetCaps(8));
    WriteProfileString("Network", "DefaultDialogs", NULL);
    WritePrivateProfileString("caps", "8", NULL, netini);
}

/** @brief WNetErrorText: results, and lengths for our own words alone. */
static void texts(void)
{
    ETEXT f = (ETEXT)GetProcAddress(GetModuleHandle("USER"), MAKEINTRESOURCE(499));
    static const WORD x[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0x20, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36,
                              0x37, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x4B, 0x50, 0x60, 0x100, 0xFFFF };
    WORD i;
    char t[40];
    mark("texts");
    for (i = 0; i < sizeof x / sizeof *x; i++) {
        buf[0] = 0;
        obsn("text", x[i], f(x[i], buf, sizeof buf));
        wsprintf(t, "text %u is there", x[i]);
        obs(t, buf[0] != 0);
        wsprintf(t, "text %u has its number", x[i]);
        obs(t, lstrlen(buf) > 6 && !lstrcmpi(buf + lstrlen(buf) - 4, (wsprintf(t + 30, "%4.4X", x[i]), t + 30)));
    }
    mark("texts, small");
    for (i = 0; i < 4; i++) {
        lstrcpy(buf, "abcdefgh");
        obsn("text 2, room", i, f(2, buf, i));
        obsn("  its length", i, lstrlen(buf));
        lstrcpy(buf, "abcdefgh");
        obsn("text 6, room", i, f(6, buf, i));
        obsn("  its length", i, lstrlen(buf));
        lstrcpy(buf, "abcdefgh");
        obsn("text FFF, room", i, f(0xFFF, buf, i));
        obsn("  its length", i, lstrlen(buf));
    }
    WritePrivateProfileString("ret", "GetErrorText", "5", netini);
    mark("texts, no error text");
    obs("text 2, GetErrorText fails", f(2, buf, sizeof buf));
    WritePrivateProfileString("ret", "GetErrorText", NULL, netini);
    WritePrivateProfileString("ret", "GetError", "1", netini);
    mark("texts, no error");
    obs("text 2, GetError fails", f(2, buf, sizeof buf));
    WritePrivateProfileString("ret", "GetError", NULL, netini);
}

static int boxes, answer;               /* boxes seen; the button for them */
static BOOL typed;                      /* a password typed first */

/** @brief A box's control. */
BOOL CALLBACK __export child(HWND h, LPARAM lp)
{
    char c[20], t[90];
    int l = GetWindowTextLength(h);
    lp = lp;
    GetClassName(h, c, sizeof c);
    wsprintf(t, "box %d: %s %d, text %d, %s", boxes, (LPSTR)c, GetDlgCtrlID(h), l != 0, (LPSTR)(IsWindowVisible(h) ? "shown" : "hidden"));
    out(t);
    out("\r\n");
    return TRUE;
}

/** @brief Looks at the box in front and answers it. */
void CALLBACK __export tick(HWND h, UINT m, UINT id, DWORD t)
{
    HWND b = GetActiveWindow();
    char c[60];
    h = h; m = m; id = id; t = t;
    if (!b || b == wnd) return;
    boxes++;
    GetClassName(b, c, sizeof c);
    wsprintf(c + lstrlen(c), ", parent %u, title %d\r\n", GetParent(b) == wnd, GetWindowTextLength(b) != 0);
    out("box: ");
    out(c);
    EnumChildWindows(b, (WNDENUMPROC)MakeProcInstance((FARPROC)child, (HINSTANCE)init_regs[5]), 0);
    if (typed && GetDlgItem(b, 0x65)) {
        obs("password's limit", (SendDlgItemMessage(b, 0x65, WM_SETTEXT, 0, (LPARAM)(LPSTR)"Secret"), lstrlen("Secret")));
    }
    if (boxes > 6) answer = IDCANCEL;   /* (3.1 asks for the password for ever) */
    if (answer) PostMessage(b, WM_COMMAND, answer, MAKELPARAM(GetDlgItem(b, answer), BN_CLICKED));
}

/** @brief One WNetRestoreConnection. @param ret what the driver's AddConnection gives */
static void restore(LPCSTR what, LPSTR dev, LPCSTR ret, int button, BOOL type)
{
    UINT id;
    char t[60];
    boxes = 0;
    answer = button;
    typed = type;
    WritePrivateProfileString("ret", "AddConnection", ret, netini);
    out("-- ");
    out(what);
    out("\r\n");
    mark(what);
    id = SetTimer(0, 0, 1500, (TIMERPROC)MakeProcInstance((FARPROC)tick, (HINSTANCE)init_regs[5]));
    wsprintf(t, "restore %s", what);
    obs(t, WNetRestoreConnection(wnd, dev));
    KillTimer(0, id);
    obs("  boxes", boxes);
    obs("  InRestoreNetConnect", GetProfileInt("Network", "InRestoreNetConnect", 9));
    WritePrivateProfileString("conn", "X:", NULL, netini);
    WritePrivateProfileString("conn", "Y:", NULL, netini);
    WritePrivateProfileString("ret", "AddConnection", NULL, netini);
}

/** @brief WNetRestoreConnection, for a device and for all. */
static void restores(void)
{
    WriteProfileString("Network", "X:", "\\\\SRV\\DIR");
    WriteProfileString("Network", "Y:", "\\\\SRV\\OTHER");
    WriteProfileString("Network", "LPT3", "\\\\SRV\\OTHER");
    WriteProfileString("Network", "LPT3:", "\\\\SRV\\COLON");
    out("WIN.INI has X: ");
    outhex(GetProfileString("Network", "X:", "", buf, sizeof buf));
    out("\r\n");
    restore("X:", "X:", "0", IDCANCEL, FALSE);
    restore("W:, none", "W:", "0", IDCANCEL, FALSE);
    restore("LPT3", "LPT3", "0", IDCANCEL, FALSE);
    restore("LPT3:", "LPT3:", "0", IDCANCEL, FALSE);
    restore("X:, failing", "X:", "65", IDCANCEL, FALSE);
    restore("X:, connected", "X:", "52", IDCANCEL, FALSE);
    restore("X:, no access, Cancel", "X:", "6", IDCANCEL, FALSE);
    restore("X:, password, OK", "X:", "7", IDOK, TRUE);
    restore("X:, password, left alone", "X:", "7", 0, FALSE);
    WritePrivateProfileString("ret", "GetConnection", "53", netini);
    restore("X:, closed", "X:", "0", IDCANCEL, FALSE);
    WritePrivateProfileString("ret", "CancelConnection", "49", netini);
    restore("X:, closed, files open", "X:", "0", IDCANCEL, FALSE);
    WritePrivateProfileString("ret", "CancelConnection", NULL, netini);
    WritePrivateProfileString("ret", "GetConnection", NULL, netini);
    restore("all", NULL, "0", IDCANCEL, FALSE);
    restore("all, as the start", (LPSTR)1L, "0", IDCANCEL, FALSE);
    restore("all, failing", NULL, "65", IDOK, FALSE);
    restore("all, connected", NULL, "52", IDCANCEL, FALSE);
    restore("all, password, Cancel", NULL, "7", IDCANCEL, FALSE);
    WriteProfileString("Network", "InRestoreNetConnect", "1");
    restore("all, left behind, Cancel", NULL, "0", IDCANCEL, FALSE);
    WriteProfileString("Network", "InRestoreNetConnect", "1");
    restore("all, left behind, OK", NULL, "0", IDOK, FALSE);
    WriteProfileString("Network", "InRestoreNetConnect", "0");
    WriteProfileString("Network", "Restore", "0");
    restore("all, Restore=0", NULL, "0", IDCANCEL, FALSE);
    restore("X:, Restore=0", "X:", "0", IDCANCEL, FALSE);
    WriteProfileString("Network", "Restore", NULL);
    WritePrivateProfileString("caps", "6", "003F", netini);
    restore("all, the driver's", NULL, "0", IDCANCEL, FALSE);
    restore("X:, the driver's", "X:", "0", IDCANCEL, FALSE);
    WritePrivateProfileString("caps", "6", NULL, netini);
}

/** @brief OpenFile's OF_PARSE with network names. */
static void kernel(void)
{
    static const char *const p[] = {
        "\\\\SRV\\DIR\\FILE.TXT", "\\\\srv\\dir\\a\\..\\file.txt", "\\\\LONGSERVERNAME1\\DIR\\FILE.TXT",
        "\\\\SRV\\LONGSHARENAME\\FILE.TXT", "\\\\LONGSERVER.X\\DIR\\FILE.TXT", "\\\\SRV\\SHARE.LONG\\FILE.TXT",
        "\\\\ELEVENCHARS\\DIR\\FILE.TXT", "\\\\TWELVECHARSS\\DIR\\FILE.TXT", "\\\\SRV\\ELEVENCHARS\\FILE.TXT",
        "\\\\SRV\\DIR\\LONGFILENAME.TXT", "\\\\SRV\\DIR", "\\\\SRV", "\\\\", "\\\\SRV\\DIR\\", "\\\\SRV\\DIR\\..\\FILE.TXT",
        "\\\\SRV\\DIR\\..\\..\\FILE.TXT", "//SRV/DIR/FILE.TXT", "\\\\SRV\\\\DIR\\FILE.TXT", "\\\\SRV\\DIR\\\\FILE.TXT",
        "\\\\SRV NAME\\DIR\\FILE.TXT", "\\\\SRV\\D$\\FILE.TXT", "C:\\\\SRV\\FILE.TXT", "\\\\SRV\\A\\B\\C\\D.E", "\\\\\\SRV\\DIR\\F",
        "\\\\.\\PIPE\\X", "\\\\SRV\\DIR\\A.B.C"
    };
    OFSTRUCT of;
    WORD i;
    char t[60];
    for (i = 0; i < sizeof p / sizeof *p; i++) {
        clear(&of, sizeof of);
        wsprintf(t, "parse %u", i);
        obs(t, OpenFile(p[i], &of, OF_PARSE));
        obs("  error", of.nErrCode);
        obs("  fixed", of.fFixedDisk);
        obs_str("  path", of.szPathName);
    }
    for (i = 0; i < 3; i++) {
        clear(&of, sizeof of);
        wsprintf(t, "open %u", i);
        obs(t, OpenFile(p[i], &of, OF_READ));
        obs("  error", of.nErrCode);
        obs_str("  path", of.szPathName);
    }
}

/** @brief GetExePtr with handles that are none: 3.1 faults on the odd ones. */
static void handles(void)
{
    static const WORD h[] = { 1, 3, 0x11, 0x77, 0xFFF, 0x1235, 0x1237, 0x7FFF, 0x8001, 0xFFF7, 0xFFFF };
    WORD i;
    for (i = 0; i < sizeof h / sizeof *h; i++)
        obsn("GetExePtr", h[i], GetExePtr(h[i]) != 0);
}

/** @brief What KERNEL says of the pointers the functions get. */
static void pointers(void)
{
    HGLOBAL g = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, 32);
    LPVOID p = MAKELP(g, 0xFFF0);
    obs("block's limit", LOWORD(GetSelectorLimit((UINT)g)));
    obs("its size", LOWORD(GlobalSize(g)));
    obs("past it, string", IsBadStringPtr(p, 0xFFFF));
    obs("past it, string of 16", IsBadStringPtr(p, 16));
    obs("past it, read 2", IsBadReadPtr(p, 2));
    obs("past it, write 2", IsBadWritePtr(p, 2));
    obs("past it, write 16", IsBadWritePtr(p, 16));
    obs("past it, write 17", IsBadWritePtr(p, 17));
    obs("none, string", IsBadStringPtr(MAKELP(nothing(), 0), 0xFFFF));
    GlobalFree(g);
}

/** @brief The window everything is asked for. */
LRESULT CALLBACK __export proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProc(h, m, w, l);
}

/** @brief The program. */
int __cdecl tmain(void)
{
    HINSTANCE hi = (HINSTANCE)init_regs[5];
    WNDCLASS wc;
    BYTE FAR *cmd = (BYTE FAR *)MAKELP(GetCurrentPDB(), 0x80);
    WORD i;
    WaitEvent(0);
    InitApp(hi);
    out("US57 start\r\n");
    for (i = 0; i < (cmd[0] & 0x7F); i++) buf[i] = cmd[1 + i];
    buf[cmd[0] & 0x7F] = 0;
    for (i = 0; buf[i]; i++) if (buf[i] == ' ') buf[i] = '_';
    obs_str("command line", buf);
    clear(&wc, sizeof wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = hi;
    wc.lpszClassName = "US57";
    RegisterClass(&wc);
    wnd = CreateWindow("US57", "US57", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 300, 200, 0, 0, hi, NULL);
    kernel();
    pointers();
    restores();
    caps();
    texts();
    arguments();
    mark("end");
    handles();
    out("US57 end\r\n");
    return 0;
}
