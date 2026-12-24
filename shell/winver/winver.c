/**
 * @file winver.c
 * @brief w16's WINVER.EXE: a box that says which mode and version runs
 * (ARCHITECTURE.md 15.21). Started from DOS its stub (stub.asm) prints the
 * version. Written from a specification of Windows 3.1's: the box is the
 * program's own (not ShellAbout's), a second copy ends at once with 0, the
 * first with 1; the command line and how it is to be shown do not matter.
 */
#include <windows.h>
#include "winver.h"

/** @brief The box: the version line comes with WM_INITDIALOG; any command,
 *         the control menu's Close among them, ends it. */
BOOL FAR PASCAL __export AppDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)wp;
    if (msg == WM_INITDIALOG) {
        SetDlgItemText(dlg, IDC_LINE, (LPCSTR)lp);
        return TRUE;
    }
    if (msg == WM_COMMAND)
        EndDialog(dlg, 1);
    return FALSE;
}

/** @brief Show the version. @return 1, or 0 when it is shown already */
int PASCAL WinMain(HINSTANCE hi, HINSTANCE hprev, LPSTR cmd, int show)
{
    char mode[32], fmt[88], line[96];
    UINT ver, minor;
    int extra = 0;                      /* (3.01 is 3.0a) */
    FARPROC proc;
    (void)cmd, (void)show;
    if (hprev)
        return 0;
    ver = LOWORD(GetVersion());
    LoadString(hi, GetWinFlags() & WF_STANDARD ? IDS_STANDARD : IDS_ENHANCED, mode, sizeof mode);
    minor = HIBYTE(ver);
    if (minor == 1) {
        minor = 0;
        extra = 'a';
    }
    LoadString(hi, IDS_FORMAT, fmt, sizeof fmt);
    wsprintf(line, fmt, (LPSTR)mode, (LPSTR)(GetSystemMetrics(SM_DEBUG) ? "DEBUG " : ""), LOBYTE(ver), minor, extra);
    proc = MakeProcInstance((FARPROC)AppDlgProc, hi);
    DialogBoxParam(hi, MAKEINTRESOURCE(IDD_VERSION), 0, (DLGPROC)proc, (LPARAM)(LPSTR)line);
    FreeProcInstance(proc);
    return 1;
}
