/**
 * @file dct.c
 * @brief DCTA.DRV and DCTB.DRV, installable drivers for the Drivers applet's
 * tests (DRIVERS.CPL, tests/cplscenarios.sh; ARCHITECTURE.md 14.10).
 *
 * One source, linked twice with another module name and description. The
 * DriverProc logs every call to C:\CMP.LOG (which the scenarios compare):
 * the module's file name, the message, whether the window it was given is
 * one, the DRVCONFIGINFO of DRV_CONFIGURE and DRV_INSTALL (its size,
 * section and alias), and its answer. The answers: C:\DCT.INI, section the
 * module's file name, key "m" + the message's number in decimal (m8:
 * DRV_QUERYCONFIGURE, m7: DRV_CONFIGURE, m9: DRV_INSTALL, m10: DRV_REMOVE,
 * m1: DRV_LOAD, m3: DRV_OPEN ...), else 1 for the messages of a driver's
 * life and DefDriverProc's answer for the others.
 *
 * Source: Windows 3.1 SDK, Programmer's Reference Vol. 1 ch. 25, Vol. 3
 * (DRVCONFIGINFO).
 */
#include <windows.h>

static const char logname[] = "C:\\CMP.LOG";
static const char ininame[] = "C:\\DCT.INI";
static char line[300];
static char modname[16];

static WORD get_ds(void);
#pragma aux get_ds = "mov ax, ds" value [ax];

/** @brief The library's start: nothing to set up. @return 1 */
int __cdecl libmain(void)
{
    return 1;
}

/** @brief Appends n bytes of s to the log. */
static void put(const char FAR *s, int n)
{
    HFILE f = _lopen(logname, OF_WRITE);
    if (f == HFILE_ERROR)
        f = _lcreat(logname, 0);
    else
        _llseek(f, 0, 2);
    _lwrite(f, s, n);
    _lclose(f);
}

/** @brief A far string for the log: "(null)" or "(bad)" when it is not one. */
static LPCSTR str(LPCSTR s)
{
    if (!s)
        return "(null)";
    return IsBadStringPtr(s, 80) ? (LPCSTR)"(bad)" : s;
}

/**
 * @brief The driver: logs the call, answers as C:\DCT.INI says.
 * @param id the instance's identifier (DRV_OPEN's answer)
 * @param h the driver's handle
 * @param msg DRV_*
 * @param l1,l2 the message's parameters
 * @return the configured answer, or the default
 */
LRESULT FAR PASCAL __loadds DriverProc(DWORD id, HDRVR h, UINT msg, LPARAM l1, LPARAM l2)
{
    LRESULT r;
    char key[8], v[12];
    int n;
    if (!modname[0]) {
        char p[128], *b, *q;
        GetModuleFileName((HINSTANCE)get_ds(), p, sizeof p);
        for (b = q = p; *q; q++)
            if (*q == '\\')
                b = q + 1;
        lstrcpyn(modname, b, sizeof modname);
    }
    switch (msg) {
    case DRV_LOAD: case DRV_ENABLE: case DRV_OPEN: case DRV_CLOSE:
    case DRV_DISABLE: case DRV_FREE:
        r = 1;
        break;
    default:
        r = DefDriverProc(id, h, msg, l1, l2);
        break;
    }
    wsprintf(key, "m%u", msg);
    if (GetPrivateProfileString(modname, key, "", v, sizeof v, ininame))
        r = GetPrivateProfileInt(modname, key, 0, ininame);
    n = wsprintf(line, "%s msg=%u", (LPSTR)modname, msg);
    if (msg == DRV_OPEN)
        n += wsprintf(line + n, " open=\"%s\" l2=%08lX", str((LPCSTR)l1), l2);
    else if (msg == DRV_CONFIGURE || msg == DRV_INSTALL) {
        LPDRVCONFIGINFO c = (LPDRVCONFIGINFO)l2;
        n += wsprintf(line + n, " hwnd=%s", (LPSTR)(IsWindow((HWND)LOWORD(l1)) ? "window" : "none"));
        if (!c || IsBadReadPtr(c, sizeof *c))
            n += wsprintf(line + n, " info=none");
        else
            n += wsprintf(line + n, " size=%lu section=\"%s\" alias=\"%s\"", c->dwDCISize,
                          str(c->lpszDCISectionName), str(c->lpszDCIAliasName));
    } else
        n += wsprintf(line + n, " l1=%08lX l2=%08lX", l1, l2);
    n += wsprintf(line + n, " ret=%lX\r\n", r);
    put(line, n);
    if (msg == DRV_CONFIGURE && GetPrivateProfileInt(modname, "box", 0, ininame))
        MessageBox((HWND)LOWORD(l1), "configure", modname, MB_OK);
    return r;
}
