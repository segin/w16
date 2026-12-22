/**
 * @file cpcall.c
 * @brief CPCALL.EXE, a test program: calls MAIN.CPL's CPlApplet the way
 * Print Manager and Setup do, with the messages 64h (Printers) and 65h
 * (the network connections), which Control Panel itself never sends.
 *
 * Command line: MSG L1 L2 (hexadecimal; a caption after them goes into a
 * global block whose handle is L1's low word). The answer is appended to
 * C:\CMP.LOG, which the scenarios compare (tests/cplscenarios.sh). "INI
 * SECTION KEY VALUE" instead sets a WIN.INI key, as another program would;
 * "RUN NAME" sends Control Panel's window its message 07E8h for that applet.
 */
#include <windows.h>

typedef LONG (FAR PASCAL *APPLET)(HWND, UINT, LONG, LONG);

/** @brief The next hexadecimal number of a command line. */
static DWORD number(LPSTR FAR *p)
{
    DWORD v = 0;
    while (**p == ' ')
        (*p)++;
    for (; **p > ' '; (*p)++) {
        char c = **p;
        v = v * 16 + (c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
    }
    return v;
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    static char line[80];
    HINSTANCE lib;
    APPLET f;
    HWND w;
    HGLOBAL h = 0;
    HFILE log;
    DWORD msg, l1, l2;
    LONG r;
    int n;
    (void)prev;
    (void)show;
    if (cmd[0] == 'I' && cmd[1] == 'N') {
        LPSTR a[3];
        for (n = 0; n < 3; n++) {
            while (*cmd > ' ')
                cmd++;
            if (*cmd)
                *cmd++ = 0;
            a[n] = cmd;
        }
        WriteProfileString(a[0], a[1], a[2]);
        return 0;
    }
    if (cmd[0] == 'R' && cmd[1] == 'U') {
        w = FindWindow("CtlPanelClass", NULL);
        n = wsprintf(line, "window %s", (LPSTR)(w ? "found" : "none"));
        n += wsprintf(line + n, " 07E8 = %ld\r\n", SendMessage(w, 0x07E8, 0, (LPARAM)(cmd + 4)));
        log = _lcreat("C:\\CMP.LOG", 0);
        _lwrite(log, line, n);
        _lclose(log);
        return 0;
    }
    msg = number(&cmd);
    l1 = number(&cmd);
    l2 = number(&cmd);
    while (*cmd == ' ')
        cmd++;
    if (*cmd) {
        h = GlobalAlloc(GMEM_MOVEABLE, 80);
        lstrcpy(GlobalLock(h), cmd);
        GlobalUnlock(h);
        l1 = MAKELONG(h, HIWORD(l1));
    }
    w = CreateWindow("static", "CPCALL", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 40, 300, 200, 100,
                     NULL, NULL, inst, NULL);
    lib = LoadLibrary("MAIN.CPL");
    f = (APPLET)GetProcAddress(lib, "CPlApplet");
    f(w, 1, 0, 0);
    r = f(w, (UINT)msg, (LONG)l1, (LONG)l2);
    f(w, 7, 0, 0);
    n = wsprintf(line, "CPlApplet(%lX) = %ld\r\n", msg, r);
    log = _lopen("C:\\CMP.LOG", OF_WRITE);
    if (log == HFILE_ERROR)
        log = _lcreat("C:\\CMP.LOG", 0);
    else
        _llseek(log, 0, 2);
    _lwrite(log, line, n);
    _lclose(log);
    FreeLibrary(lib);
    DestroyWindow(w);
    return 0;
}
