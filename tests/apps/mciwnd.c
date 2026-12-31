/**
 * @file mciwnd.c
 * @brief MCIWND.EXE: opens and closes every device of SYSTEM.INI [mci], as Media Player does when it asks them, and
 * lists the windows of its task after each (C:\MCIWND.TXT). A driver that goes while its window stays is what USER
 * must live with (user/misc.c, module_windows_gone).
 */
#include <windows.h>
#include <mmsystem.h>

static HFILE f;

/** @brief A line; on the disk whatever happens next. */
static void say(LPCSTR s)
{
    f = _lopen("C:\\MCIWND.TXT", OF_WRITE);
    _llseek(f, 0, 2);
    _lwrite(f, s, lstrlen(s));
    _lclose(f);
}

BOOL CALLBACK __export one(HWND w, LPARAM lp)
{
    char b[200], c[40];
    FARPROC p = (FARPROC)GetWindowLong(w, GWL_WNDPROC);
    (void)lp;
    c[0] = 0;
    GetClassName(w, c, sizeof c);
    wsprintf(b, "    window %s, its procedure %s, style %08lx\r\n", (LPSTR)c, (LPSTR)(IsBadCodePtr(p) ? "is GONE" : "is there"),
             GetWindowLong(w, GWL_STYLE));
    say(b);
    return TRUE;
}

int PASCAL WinMain(HINSTANCE me, HINSTANCE before, LPSTR line, int show)
{
    static char keys[512], b[300];
    char *k;
    WNDENUMPROC list = (WNDENUMPROC)MakeProcInstance((FARPROC)one, me);
    (void)before; (void)line; (void)show;
    _lclose(_lcreat("C:\\MCIWND.TXT", 0));
    GetPrivateProfileString("mci", NULL, "", keys, sizeof keys, "SYSTEM.INI");
    for (k = keys; *k; k += lstrlen(k) + 1) {
        MCI_OPEN_PARMS o;
        DWORD r;
        HANDLE d;
        char file[100];
        for (r = 0; r < sizeof o; r++) ((LPSTR)&o)[(int)r] = 0;
        o.lpstrDeviceType = k;
        r = mciSendCommand(0, MCI_OPEN, MCI_OPEN_TYPE, (DWORD)(LPVOID)&o);
        wsprintf(b, "%s: open %lu\r\n", (LPSTR)k, r);
        say(b);
        EnumTaskWindows(GetCurrentTask(), list, 0);
        if (!r)
            mciSendCommand(o.wDeviceID, MCI_CLOSE, 0, 0);
        GetPrivateProfileString("mci", k, "", file, sizeof file, "SYSTEM.INI");
        d = GetModuleHandle(file);
        wsprintf(b, "  closed, driver %s\r\n", (LPSTR)(d ? "stays" : "gone"));
        say(b);
        EnumTaskWindows(GetCurrentTask(), list, 0);
    }
    say("a window of our own\r\n");
    {
        HWND w = CreateWindow("static", "x", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 10, 10, 200, 60, NULL, NULL, me, NULL);
        SetActiveWindow(w);
        DestroyWindow(w);
    }
    say("end\r\n");
    return 0;
}
