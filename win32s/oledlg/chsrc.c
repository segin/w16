/**
 * @file chsrc.c
 * @brief OleUIChangeSourceA: a link's source chosen anew, in a common Open
 *        dialog with OLEDLG's own template.
 *
 * As 3.1's Win32s shows it (W32OD): "Change Source" at 37,24 dialog units
 * in its owner's client, 3.1's Open dialog's controls (the file name, the
 * files, the directories, the types (All Files), the drives; Help and Read
 * Only hidden) and below them "Source Item:" with the rest of the link's
 * display name. The file box starts with the display name's file part's
 * name in lower case, the dialog in that file's directory. OK calls the
 * link container's SetLinkSource once: the chosen file's full path, a
 * backslash and the item ("C:\POWEROFF.COM\Item2"; the file part's length
 * the path's), validate TRUE; then the structure's display name and file
 * length are the new ones, CSF_VALIDSOURCE is set and the result is
 * OLEUI_OK. Cancel: OLEUI_CANCEL, the structure as it was. Without a link
 * container: OLEUI_CSERR_LINKCNTRNULL (74h).
 */
#include "odi.h"
#include <commdlg.h>

#define OLEUI_CSERR_LINKCNTRNULL_ 0x74
#define CSF_VALIDSOURCE_ 0x00000002L

/** The template, its controls where 3.1's stand (dialog units). */
static const OD_CTL ctls[] = {
    { C_STATIC, 1090, 0x50020000, 6, 4, 76, 9, "&Source File Name:" },
    { C_EDIT, 1152, 0x50010480, 6, 14, 195, 12, "" },
    { C_LISTBOX, 1120, 0x50A11053, 6, 34, 90, 64, "" },
    { C_STATIC, -1, 0x50020000, 110, 28, 92, 9, "&Directories:" },
    { C_STATIC, 1088, 0x50020080, 110, 36, 92, 9, "" },
    { C_LISTBOX, 1121, 0x50A11053, 110, 49, 92, 49, "" },
    { C_STATIC, 1089, 0x50020000, 6, 104, 90, 9, "List Files of &Type:" },
    { (LPCSTR)0x85, 1136, 0x50010243, 6, 114, 90, 36, "" },
    { C_STATIC, 1091, 0x50020000, 110, 104, 92, 9, "Dri&ves:" },
    { (LPCSTR)0x85, 1137, 0x50010353, 110, 114, 92, 68, "" },
    { C_STATIC, -1, 0x50020000, 6, 133, 63, 8, "Source &Item:" },
    { C_EDIT, 1153, 0x50010080, 6, 142, 197, 13, "" },
    { C_BUTTON, IDOK, 0x50030001, 208, 6, 50, 14, "OK" },
    { C_BUTTON, IDCANCEL, 0x50030000, 208, 24, 50, 14, "Cancel" },
    { C_BUTTON, 1038, 0x48030000, 208, 46, 50, 14, "&Help" },
    { C_BUTTON, 1040, 0x48030003, 208, 68, 50, 12, "&Read Only" },
};
static const OD_DLG dlg = { "Change Source", 37, 24, 265, 160, sizeof ctls / sizeof ctls[0], ctls };

static char item[256];                  /**< the Source Item, in and out */

/**
 * @brief The Open dialog's hook: the item shown, and read back at OK.
 * @param d the dialog
 * @param m the message
 * @param w its wParam
 * @param l its lParam
 * @return FALSE: the common dialog goes on
 */
static UINT CALLBACK hook(HWND d, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    if (m == WM_INITDIALOG)
        SetDlgItemTextA(d, 1153, item);
    else if (m == WM_COMMAND && LOWORD(w) == IDOK)
        GetDlgItemTextA(d, 1153, item, sizeof item);
    return FALSE;
}

/**
 * @brief The Change Source dialog (OLEDLG.OleUIChangeSourceA).
 * @param p the dialog's structure
 * @return OLEUI_OK, OLEUI_CANCEL, or an error
 */
UINT WINAPI OleUIChangeSourceA(LPOLEUICHANGESOURCEA p)
{
    OPENFILENAMEA of;
    char dir[260], file[260], *name;
    HGLOBAL t;
    UINT r = od_check(p, sizeof *p);
    ULONG n, i, eaten = 0;
    LPCSTR src;
    if (r != OLEUI_SUCCESS)
        return r;
    if (!p->lpOleUILinkContainer)
        return OLEUI_CSERR_LINKCNTRNULL_;
    /* the display name: its file part (a path) and, after one separator,
       the item */
    src = p->lpszDisplayName ? p->lpszDisplayName : "";
    n = p->nFileLength;
    if (n > (ULONG)lstrlenA(src))
        n = lstrlenA(src);
    for (i = 0; i < n && i < sizeof dir - 1; i++)
        dir[i] = src[i];
    dir[i] = 0;
    lstrcpynA(item, src[n] ? src + n + 1 : "", sizeof item);
    /* the directory and the name apart; the name in lower case */
    for (i = lstrlenA(dir); i > 0 && dir[i - 1] != '\\' && dir[i - 1] != ':'; i--)
        ;
    lstrcpynA(file, dir + i, sizeof file);
    CharLowerA(file);
    dir[i] = 0;
    t = od_template(&dlg, 0);
    if (!t)
        return OLEUI_ERR_GLOBALMEMALLOC;
    ZeroMemory(&of, sizeof of);
    of.lStructSize = sizeof of;
    of.hwndOwner = p->hWndOwner;
    of.hInstance = (HINSTANCE)t;
    of.lpstrFilter = "All Files (*.*)\0*.*\0";
    of.nFilterIndex = 1;
    of.lpstrFile = file;
    of.nMaxFile = sizeof file;
    of.lpstrInitialDir = dir[0] ? dir : 0;
    of.lpstrTitle = p->lpszCaption ? p->lpszCaption : "Change Source";
    of.Flags = OFN_ENABLEHOOK | OFN_ENABLETEMPLATEHANDLE | OFN_HIDEREADONLY;
    of.lpfnHook = hook;
    r = GetOpenFileNameA(&of) ? OLEUI_OK : OLEUI_CANCEL;
    GlobalFree(t);
    if (r != OLEUI_OK)
        return r;
    /* the new display name: the path, a backslash, the item */
    n = lstrlenA(file);
    name = (char *)CoTaskMemAlloc(n + 1 + lstrlenA(item) + 1);
    if (!name)
        return OLEUI_ERR_GLOBALMEMALLOC;
    lstrcpyA(name, file);
    if (item[0]) {
        lstrcatA(name, "\\");
        lstrcatA(name, item);
    }
    p->lpOleUILinkContainer->lpVtbl->SetLinkSource(p->lpOleUILinkContainer, p->dwLink, name, n,
                                                    &eaten, TRUE);
    p->lpszDisplayName = name;
    p->nFileLength = n;
    p->dwFlags |= CSF_VALIDSOURCE_;
    return OLEUI_OK;
}
