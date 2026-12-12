/**
 * @file busy.c
 * @brief w16's OLEDLG: Server Busy (OleUIBusyA). As 3.1's Win32s shows
 * it (W32OD): at the screen's corner, the exclamation icon and "This
 * action cannot be completed because the "NAME" program is busy. Choose
 * "Switch To" and correct the problem." (BZ_NOTRESPONDINGDIALOG: "is not
 * responding.  Choose ..."), NAME the busy task's main window's title;
 * Switch To (the default) and Retry, which flags can disable, and Cancel,
 * disabled (without BZ_DISABLECANCELBUTTON too).
 */
#include "odi.h"

static const OD_CTL ctls[] = {
    { C_BUTTON, 604, 0x50010001, 33, 55, 53, 15, "&Switch To..." },
    { C_BUTTON, 600, 0x50010000, 92, 55, 53, 15, "&Retry" },
    { C_BUTTON, IDCANCEL, 0x58010000, 152, 55, 53, 15, "&Cancel" },
    { C_STATIC, 602, 0x50020000, 35, 11, 167, 35, "" },
    { C_STATIC, 601, 0x50000003, 8, 18, 18, 20, "" },
};
static const OD_DLG dlg = { "Server Busy", 0, 0, 214, 76, sizeof ctls / sizeof ctls[0], ctls, DS_ABSALIGN };

static OLEUIBUSYA *bz;

typedef struct {
    DWORD tid;
    HWND found;
} FIND;

/**
 * @brief A window of the busy task's: its first visible, unowned, titled top-level one.
 * @param h the window enumerated
 * @param l the FIND being filled
 * @return FALSE to stop at the one found
 */
static BOOL CALLBACK find_top(HWND h, LPARAM l)
{
    FIND *f = (FIND *)l;
    char t[2];
    if (GetWindowThreadProcessId(h, 0) == f->tid && IsWindowVisible(h) && !GetWindow(h, GW_OWNER) &&
        GetWindowTextA(h, t, sizeof t)) {
        f->found = h;
        return FALSE;
    }
    return TRUE;
}

/**
 * @brief The busy task's main window (the hTask a thread ID, as Win32s takes it).
 * @return the window, or NULL
 */
static HWND task_window(void)
{
    FIND f;
    f.tid = (DWORD)bz->hTask;
    f.found = 0;
    EnumWindows(find_top, (LPARAM)&f);
    return f.found;
}

/**
 * @brief Server Busy's dialog procedure.
 * @param d the dialog
 * @param m the message
 * @param w its wParam
 * @param l its lParam
 * @return TRUE when handled
 */
static BOOL CALLBACK proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    switch (m) {
    case WM_INITDIALOG: {
        char name[128], t[400];
        HWND tw = task_window();
        name[0] = 0;
        if (tw)
            GetWindowTextA(tw, name, sizeof name);
        if (bz->dwFlags & BZ_NOTRESPONDINGDIALOG)
            wsprintfA(t, "This action cannot be completed because the \"%s\" program is not responding.  Choose "
                         "\"Switch To\" and correct the problem.", name);
        else
            wsprintfA(t, "This action cannot be completed because the \"%s\" program is busy. Choose \"Switch "
                         "To\" and correct the problem.", name);
        SetDlgItemTextA(d, 602, t);
        SendDlgItemMessageA(d, 601, STM_SETICON, (WPARAM)LoadIconA(NULL, IDI_EXCLAMATION), 0);
        /* (Cancel stays disabled: 3.1's Win32s, W32OD, with the flag and
           without it) */
        EnableWindow(GetDlgItem(d, 604), !(bz->dwFlags & BZ_DISABLESWITCHTOBUTTON));
        EnableWindow(GetDlgItem(d, 600), !(bz->dwFlags & BZ_DISABLERETRYBUTTON));
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case 604: {
            HWND tw = task_window();
            if (tw) {
                if (IsIconic(tw))
                    ShowWindow(tw, SW_RESTORE);
                BringWindowToTop(tw);
                SetActiveWindow(tw);
            }
            EndDialog(d, OLEUI_BZ_SWITCHTOSELECTED);
            return TRUE;
        }
        case 600:
            EndDialog(d, OLEUI_BZ_RETRYSELECTED);
            return TRUE;
        case IDCANCEL:
            EndDialog(d, OLEUI_CANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/**
 * @brief Server Busy: the busy task named, Switch To, Retry (and Cancel, disabled).
 * @param p the dialog's structure
 * @return OLEUI_BZ_SWITCHTOSELECTED, OLEUI_BZ_RETRYSELECTED, OLEUI_CANCEL, or an error
 */
UINT WINAPI OleUIBusyA(LPOLEUIBUSYA p)
{
    UINT r = od_check(p, sizeof *p);
    INT_PTR k;
    if (r != OLEUI_SUCCESS)
        return r;
    if (!p->hTask)
        return OLEUI_BZERR_HTASKINVALID;
    bz = p;
    k = od_run(&dlg, (const OLEUISTD *)p, proc, 0);
    return k < 0 ? OLEUI_ERR_DIALOGFAILURE : (UINT)k;
}
