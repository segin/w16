/**
 * @file nwswrap.c
 * @brief TCP32UI.DLL around another one (TCP32UO.DLL), for tests/nwslog.sh:
 * what Network Setup calls NWSPROC with, and gets, to C:\NWSLOG.TXT.
 */
#include <windows.h>

static void line(LPCSTR s)
{
    HFILE f = _lopen("C:\\NWSLOG.TXT", OF_WRITE);
    if (f == HFILE_ERROR) f = _lcreat("C:\\NWSLOG.TXT", 0); else _llseek(f, 0, 2);
    _lwrite(f, s, lstrlen(s)); _lclose(f);
}
DWORD FAR PASCAL __export __loadds NWSPROC(HWND w, WORD msg, WORD wp, DWORD lp)
{
    static HINSTANCE h;
    static DWORD (FAR PASCAL *to)(HWND, WORD, WORD, DWORD);
    char b[300];
    DWORD r;
    LPSTR p = (LPSTR)lp;
    int i;
    if (!h) { h = LoadLibrary("TCP32UO.DLL"); to = (void FAR *)GetProcAddress(h, MAKEINTRESOURCE(2)); }
    wsprintf(b, "NWSPROC msg %u wp %04x lp %04x:%04x wnd %d\r\n", msg, wp, HIWORD(lp), LOWORD(lp), IsWindow(w)); line(b);
    if (HIWORD(lp) >= 8 && !IsBadReadPtr(p, 32)) for (i = 0; i < 32; i++) { wsprintf(b, i == 31 ? "%02x\r\n" : "%02x", (BYTE)p[i]); line(b); }
    r = to ? to(w, msg, wp, lp) : 0;
    wsprintf(b, "NWSPROC msg %u = %04x:%04x\r\n", msg, HIWORD(r), LOWORD(r)); line(b);
    return r;
}
int __cdecl libmain(void) { return 1; }
