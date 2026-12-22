/**
 * @file pct.c
 * @brief PCTA.DRV and PCTB.DRV, printer drivers for the Printers applet's
 * tests (MAIN.CPL, tests/cplscenarios.sh; ARCHITECTURE.md 14.11).
 *
 * They print nothing: they log what the applet calls in them to C:\CMP.LOG
 * (which the scenarios compare). PCTA has the Windows 3.x entries
 * (ExtDeviceMode, DeviceCapabilities, DevInstall) and DeviceMode, PCTB
 * DeviceMode only. C:\PCT.INI [answers] ExtDeviceMode= and DevInstall= say
 * what they return (IDOK otherwise).
 *
 * Source: Windows 3.1 SDK and DDK (printer driver functions).
 */
#include <windows.h>
#include <drivinit.h>

static const char logname[] = "C:\\CMP.LOG";
static const char ininame[] = "C:\\PCT.INI";
static char line[300];

/** @brief The library's start: nothing to set up. @return 1 */
int __cdecl libmain(void)
{
    return 1;
}

/** @brief Appends line's first n bytes to the log. */
static void put(int n)
{
    HFILE f = _lopen(logname, OF_WRITE);
    if (f == HFILE_ERROR)
        f = _lcreat(logname, 0);
    else
        _llseek(f, 0, 2);
    _lwrite(f, line, n);
    _lclose(f);
}

/** @brief A far string for the log. */
static LPCSTR str(LPCSTR s)
{
    if (!s)
        return "(null)";
    return IsBadStringPtr(s, 80) ? (LPCSTR)"(bad)" : s;
}

/** @brief Is h a window, for the log? */
static LPCSTR win(HWND h)
{
    return IsWindow(h) ? "window" : "none";
}

/** @brief Enable: refused, there is no device. */
WORD FAR PASCAL __loadds Enable(LPVOID dev, WORD style, LPSTR type, LPSTR port, LPVOID data)
{
    (void)dev; (void)data;
    put(wsprintf(line, "Enable style=%u type=\"%s\" port=\"%s\"\r\n", style, str(type), str(port)));
    return 0;
}

/** @brief Disable. */
void FAR PASCAL __loadds Disable(LPVOID dev)
{
    (void)dev;
}

/** @brief DeviceMode: the setup dialog of drivers before 3.0. */
void FAR PASCAL __loadds DeviceMode(HWND h, HINSTANCE mod, LPSTR type, LPSTR port)
{
    put(wsprintf(line, "DeviceMode hwnd=%s mod=%s type=\"%s\" port=\"%s\"\r\n", win(h),
                 (LPSTR)(mod ? "yes" : "no"), str(type), str(port)));
}

/** @brief ExtDeviceMode: the 3.x one. */
int FAR PASCAL __loadds ExtDeviceMode(HWND h, HINSTANCE mod, LPDEVMODE out, LPSTR type, LPSTR port,
                                      LPDEVMODE in, LPSTR profile, WORD mode)
{
    put(wsprintf(line, "ExtDeviceMode hwnd=%s mod=%s out=%s type=\"%s\" port=\"%s\" in=%s profile=\"%s\" mode=%u\r\n",
                 win(h), (LPSTR)(mod ? "yes" : "no"), (LPSTR)(out ? "yes" : "no"), str(type), str(port),
                 (LPSTR)(in ? "yes" : "no"), str(profile), mode));
    return GetPrivateProfileInt("answers", "ExtDeviceMode", IDOK, ininame);
}

/** @brief DeviceCapabilities: none known. */
DWORD FAR PASCAL __loadds DeviceCapabilities(LPSTR type, LPSTR port, WORD cap, LPSTR out, LPDEVMODE dm)
{
    (void)out; (void)dm;
    put(wsprintf(line, "DeviceCapabilities type=\"%s\" port=\"%s\" cap=%u\r\n", str(type), str(port), cap));
    return (DWORD)-1;
}

/** @brief DevInstall: a printer added, moved to another port or removed. */
int FAR PASCAL __loadds DevInstall(HWND h, LPSTR type, LPSTR from, LPSTR to)
{
    put(wsprintf(line, "DevInstall hwnd=%s type=\"%s\" from=\"%s\" to=\"%s\"\r\n", win(h), str(type),
                 str(from), str(to)));
    return GetPrivateProfileInt("answers", "DevInstall", 1, ininame);
}
