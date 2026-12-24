/**
 * @file nwslog.c
 * @brief WFWSETLG.DLL and a TCP32UI.DLL around another (NWSWRAP): what WfW
 * 3.11's Network Setup and a protocol's setup DLL say to each other, written
 * to C:\NWSLOG.TXT (tests/nwslog.sh). Black-box observation (ARCHITECTURE.md
 * 3): only what crosses the interface is recorded.
 *
 * A line for each call: its depth, ordinal, 12 words of the stack as they were
 * pushed last first; what far pointers among them point to, before and after;
 * the result and how many bytes the function took off the stack.
 */
#include <windows.h>

#define DEPTH 24
static struct { WORD ord; WORD FAR *f; DWORD ret; WORD a[12]; } st[DEPTH];
static int depth;
static HFILE f = HFILE_ERROR;
static char b[400];

static void put(LPCSTR s) { if (f != HFILE_ERROR) _lwrite(f, s, lstrlen(s)); }
static void open_log(void)
{
    f = _lopen("C:\\NWSLOG.TXT", OF_WRITE);
    if (f == HFILE_ERROR) f = _lcreat("C:\\NWSLOG.TXT", 0);
    else _llseek(f, 0, 2);
}
static void close_log(void) { if (f != HFILE_ERROR) _lclose(f); f = HFILE_ERROR; }
/** @brief 96 bytes a pointer leads to: as text if they are, and as they are. */
static void show(int i, LPBYTE p)
{
    int n = 96, k, t;
    if (HIWORD(p) < 8 || IsBadReadPtr(p, 1)) return;
    while (n > 1 && IsBadReadPtr(p, n)) n--;
    for (t = 0; t < n && p[t] >= ' ' && p[t] < 127; t++) ;
    wsprintf(b, "    [%d]", i); put(b);
    if (t && (t == n || !p[t] || p[t] == '\r' || p[t] == '\n')) {
        char s[100];
        for (k = 0; k < 90 && !IsBadReadPtr(p + k, 1) && p[k] >= ' ' && p[k] < 127; k++) s[k] = p[k];
        s[k] = 0;
        put(" \""); put(s); put("\"");
    } else for (k = 0; k < n; k++) { wsprintf(b, k & 1 ? "%02x" : " %02x", p[k]); put(b); }
    put("\r\n");
}
static void pointers(WORD FAR *a)
{
    int i;
    for (i = 0; i < 9; i++) if (a[i + 1] >= 8) show(i, (LPBYTE)MAKELP(a[i + 1], a[i]));
}
DWORD __cdecl __far nl_enter(WORD ord, WORD FAR *fr)
{
    static HMODULE m;
    int i;
    if (!m) m = GetModuleHandle("WFWSETUP");
    if (!m) m = LoadLibrary("WFWSETUP.DLL");
    if (depth < DEPTH) { st[depth].ord = ord; st[depth].f = fr; st[depth].ret = *(DWORD FAR *)fr; for (i = 0; i < 12; i++) st[depth].a[i] = fr[2 + i]; }
    depth++;
    open_log();
    wsprintf(b, "%d> %u:", depth, ord); put(b);
    for (i = 0; i < 12; i++) { wsprintf(b, " %04x", fr[2 + i]); put(b); }
    put("\r\n");
    pointers(fr + 2);
    close_log();
    return (DWORD)GetProcAddress(m, MAKEINTRESOURCE(ord));
}
DWORD __cdecl __far nl_leave(DWORD r, WORD FAR *sp)
{
    DWORD to;
    depth--;
    to = st[depth].ret;
    open_log();
    wsprintf(b, "%d< %u = %04x:%04x takes %d\r\n", depth + 1, st[depth].ord, HIWORD(r), LOWORD(r),
        OFFSETOF(sp) - OFFSETOF(st[depth].f) - 4); put(b);
    pointers(st[depth].a);              /* (they are off the stack by now) */
    if (HIWORD(r) >= 8) show(99, (LPBYTE)r);
    close_log();
    return to;
}
int __cdecl libmain(void) { return 1; }
