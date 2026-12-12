/**
 * @file chicon.c
 * @brief w16's OLEDLG: Change Icon (OleUIChangeIconA). As 3.1's
 * Win32s shows it (W32OD): Current (the icon of hMetaPict), Default (the
 * class's: its DefaultIcon, its server's first icon) and From File (a
 * file's icons in a list of columns); the label; the icon box showing the
 * choice with its label. (3.1's From File field starts with whatever its
 * buffer held, unset: w16's starts with the default icon's file.)
 */
#include "odi.h"

static const OD_CTL ctls[] = {
    { C_BUTTON, 120, 0x50000007, 4, 6, 180, 124, "Icon" },
    { C_BUTTON, 121, 0x50020009, 10, 19, 46, 10, "&Current" },
    { C_BUTTON, 123, 0x50010009, 10, 44, 46, 10, "&Default" },
    { C_BUTTON, 125, 0x50000009, 10, 68, 46, 10, "&From File:" },
    { C_STATIC, 122, 0x50000003, 58, 15, 18, 20, "" },
    { C_STATIC, 124, 0x50000003, 58, 40, 18, 20, "" },
    { C_EDIT, 126, 0x50830480, 58, 68, 119, 12, "" },
    { C_LISTBOX, 127, 0x50911311, 58, 84, 118, 34, "" },
    { C_STATIC, 128, 0x50020000, 6, 138, 32, 8, "&Label:" },
    { C_EDIT, 129, 0x50810080, 38, 136, 146, 12, "" },
    { C_BUTTON, IDOK, 0x50010001, 191, 6, 60, 14, "OK" },
    { C_BUTTON, IDCANCEL, 0x50010000, 191, 23, 60, 14, "Cancel" },
    { C_BUTTON, 130, 0x50010000, 191, 40, 60, 14, "&Browse..." },
    { C_BUTTON, 99, 0x48010000, 191, 62, 60, 14, "&Help" },
    { "OLE2UIiconbox", 131, 0x50000000, 187, 84, 66, 46, "" },
};
static const OD_DLG dlg = { "Change Icon", 19, 18, 257, 153, sizeof ctls / sizeof ctls[0], ctls };

typedef struct {
    OLEUICHANGEICONA *ci;
    HICON cur, def;
    char defpath[260];
    int defindex;
} CI;

static CI *st;

/**
 * @brief the class's default icon: CLSID\{..}\DefaultIcon ("path,index"), its
 * LocalServer, or (OLE 1) its ProgID's server
 */
static HICON default_icon(REFCLSID clsid, char *path, int *index)
{
    char cs[48], key[120], v[300];
    LONG len = sizeof v;
    char *comma;
    LPOLESTR prog = 0;
    *index = 0;
    path[0] = 0;
    od_clsid_str(clsid, cs);
    wsprintfA(key, "CLSID\\%s\\DefaultIcon", cs);
    if (RegQueryValueA(HKEY_CLASSES_ROOT, key, v, &len) == ERROR_SUCCESS && v[0]) {
        comma = v;
        while (*comma && *comma != ',')
            comma++;
        if (*comma) {
            const char *q = comma + 1;
            int neg = *q == '-', k = 0;
            *comma = 0;
            if (neg)
                q++;
            while (*q >= '0' && *q <= '9')
                k = k * 10 + *q++ - '0';
            *index = neg ? -k : k;
        }
        lstrcpynA(path, v, 260);
    } else {
        len = sizeof v;
        wsprintfA(key, "CLSID\\%s\\LocalServer", cs);
        if (RegQueryValueA(HKEY_CLASSES_ROOT, key, v, &len) == ERROR_SUCCESS && v[0])
            lstrcpynA(path, v, 260);
        else if (SUCCEEDED(ProgIDFromCLSID(clsid, &prog)) && prog) {
            char p[128];
            WideCharToMultiByte(CP_ACP, 0, prog, -1, p, sizeof p, 0, 0);
            CoTaskMemFree(prog);
            wsprintfA(key, "%s\\protocol\\StdFileEditing\\server", p);
            len = sizeof v;
            if (RegQueryValueA(HKEY_CLASSES_ROOT, key, v, &len) == ERROR_SUCCESS)
                lstrcpynA(path, v, 260);
        }
        {
            char *s = path;         /* (a server's arguments off) */
            while (*s && *s != ' ')
                s++;
            *s = 0;
        }
    }
    if (!path[0])
        return LoadIconA(NULL, IDI_APPLICATION);
    {
        HICON h = ExtractIconA(od_inst, path, *index);
        return h && (DWORD)h > 1 ? h : LoadIconA(NULL, IDI_APPLICATION);
    }
}

/**
 * @brief the icon and label of a METAFILEPICT made by OleMetafilePictFromIconAndLabel:
 * the label read back through OleUIMetafilePictExtract's way is OLE's own;
 * w16 takes the icon from the class and the label from the box
 */
static void fill_icons(HWND d)
{
    char f[260];
    HWND lb = GetDlgItem(d, 127);
    int i, n;
    GetDlgItemTextA(d, 126, f, sizeof f);
    for (i = (int)SendMessageA(lb, LB_GETCOUNT, 0, 0) - 1; i >= 0; i--)
        DestroyIcon((HICON)SendMessageA(lb, LB_GETITEMDATA, i, 0));
    SendMessageA(lb, LB_RESETCONTENT, 0, 0);
    n = (int)(DWORD)ExtractIconA(od_inst, f, (UINT)-1);
    for (i = 0; i < n && i < 64; i++) {
        HICON h = ExtractIconA(od_inst, f, i);
        if (h)
            SendMessageA(lb, LB_ADDSTRING, 0, (LPARAM)h);
    }
    SendMessageA(lb, LB_SETCURSEL, 0, 0);
}

/**
 * @brief The icon the choice gives: the current one, the default, or the file list's selected one.
 * @param d the dialog
 * @param path receives the icon's file
 * @param index receives its index in the file
 * @return the icon, or NULL
 */
static HICON chosen(HWND d, char *path, int *index)
{
    *index = 0;
    path[0] = 0;
    if (IsDlgButtonChecked(d, 121))
        return st->cur;
    if (IsDlgButtonChecked(d, 125)) {
        int i = (int)SendDlgItemMessageA(d, 127, LB_GETCURSEL, 0, 0);
        GetDlgItemTextA(d, 126, path, 260);
        *index = i < 0 ? 0 : i;
        return i < 0 ? 0 : (HICON)SendDlgItemMessageA(d, 127, LB_GETITEMDATA, i, 0);
    }
    lstrcpyA(path, st->defpath);
    *index = st->defindex;
    return st->def;
}

/**
 * @brief A METAFILEPICT of the chosen icon and the label typed.
 * @param d the dialog
 * @return the picture, or NULL
 */
static HGLOBAL make(HWND d)
{
    char label[128], path[260];
    WCHAR wl[128], wp[260];
    int index;
    HICON ic = chosen(d, path, &index);
    if (!ic)
        return 0;
    GetDlgItemTextA(d, 129, label, sizeof label);
    MultiByteToWideChar(CP_ACP, 0, label, -1, wl, 128);
    MultiByteToWideChar(CP_ACP, 0, path, -1, wp, 260);
    return OleMetafilePictFromIconAndLabel(ic, wl, wp, index);
}

/**
 * @brief The icon box shown the chosen icon and label.
 * @param d the dialog
 */
static void preview(HWND d)
{
    HGLOBAL g = make(d), old = (HGLOBAL)SendDlgItemMessageA(d, 131, IBXM_IMAGESET, (WPARAM)g, 0);
    if (old)
        OleUIMetafilePictIconFree(old);
}

/**
 * @brief Current, Default or From File chosen (the file's icons listed the first time).
 * @param d the dialog
 * @param id the radio button
 */
static void choose(HWND d, int id)
{
    CheckRadioButton(d, 121, 125, id);
    if (id == 125 && !SendDlgItemMessageA(d, 127, LB_GETCOUNT, 0, 0))
        fill_icons(d);
    preview(d);
}

/**
 * @brief Change Icon's dialog procedure.
 * @param d the dialog
 * @param m the message
 * @param w its wParam
 * @param l its lParam
 * @return TRUE when handled
 */
static BOOL CALLBACK proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_INITDIALOG: {
        OLEUICHANGEICONA *ci;
        int which;
        st = (CI *)l;
        ci = st->ci;
        st->def = default_icon(&ci->clsid, st->defpath, &st->defindex);
        SendDlgItemMessageA(d, 124, STM_SETICON, (WPARAM)st->def, 0);
        if (ci->hMetaPict)
            st->cur = st->def;          /* (the current picture's icon: the class's, UNVERIFIED) */
        if (st->cur)
            SendDlgItemMessageA(d, 122, STM_SETICON, (WPARAM)st->cur, 0);
        SetDlgItemTextA(d, 126, (ci->dwFlags & CIF_USEICONEXE) && ci->szIconExe[0] ? ci->szIconExe : st->defpath);
        SendDlgItemMessageA(d, 127, LB_SETCOLUMNWIDTH, 40, 0);
        {
            /* the list a pixel narrower than its units make it (3.1's
               Win32s, W32OD: 208 x 55 with its border) */
            RECT r;
            SetRect(&r, 58, 84, 118, 34);
            MapDialogRect(d, &r);
            SetWindowPos(GetDlgItem(d, 127), 0, r.left - 1, r.top - 1, r.right + 1, r.bottom,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        ShowWindow(GetDlgItem(d, 99), (ci->dwFlags & CIF_SHOWHELP) ? SW_SHOWNA : SW_HIDE);
        which = (ci->dwFlags & CIF_SELECTCURRENT) ? 121 : (ci->dwFlags & CIF_SELECTFROMFILE) ? 125 : 123;
        choose(d, which);
        return TRUE;
    }
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *mi = (MEASUREITEMSTRUCT *)l;
        mi->itemWidth = 40;
        mi->itemHeight = 36;           /* (W32OD on 3.1: 36) */
        return TRUE;
    }
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *di = (DRAWITEMSTRUCT *)l;
        if (di->itemID == (UINT)-1)
            return TRUE;
        FillRect(di->hDC, &di->rcItem, GetSysColorBrush((di->itemState & ODS_SELECTED) ? COLOR_HIGHLIGHT : COLOR_WINDOW));
        DrawIcon(di->hDC, di->rcItem.left + 4, di->rcItem.top + 3, (HICON)di->itemData);
        if (di->itemState & ODS_FOCUS)
            DrawFocusRect(di->hDC, &di->rcItem);
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDOK: {
            HGLOBAL g = make(d);
            OLEUICHANGEICONA *ci = st->ci;
            HGLOBAL old = (HGLOBAL)SendDlgItemMessageA(d, 131, IBXM_IMAGESET, 0, 0);
            if (old)
                OleUIMetafilePictIconFree(old);
            if (g)
                ci->hMetaPict = g;
            ci->dwFlags &= ~(CIF_SELECTCURRENT | CIF_SELECTDEFAULT | CIF_SELECTFROMFILE);
            ci->dwFlags |= IsDlgButtonChecked(d, 121) ? CIF_SELECTCURRENT :
                           IsDlgButtonChecked(d, 125) ? CIF_SELECTFROMFILE : CIF_SELECTDEFAULT;
            EndDialog(d, OLEUI_OK);
            return TRUE;
        }
        case IDCANCEL: {
            HGLOBAL old = (HGLOBAL)SendDlgItemMessageA(d, 131, IBXM_IMAGESET, 0, 0);
            if (old)
                OleUIMetafilePictIconFree(old);
            EndDialog(d, OLEUI_CANCEL);
            return TRUE;
        }
        case 121:
        case 123:
        case 125:
            choose(d, LOWORD(w));
            return TRUE;
        case 127:
            if (HIWORD(w) == LBN_SELCHANGE)
                preview(d);
            return TRUE;
        case 129:
            if (HIWORD(w) == EN_CHANGE)
                preview(d);
            return TRUE;
        case 126:
            if (HIWORD(w) == EN_KILLFOCUS && IsDlgButtonChecked(d, 125)) {
                fill_icons(d);
                preview(d);
            }
            return TRUE;
        case 130: {
            OPENFILENAMEA o;
            char f[260];
            GetDlgItemTextA(d, 126, f, sizeof f);
            ZeroMemory(&o, sizeof o);
            o.lStructSize = sizeof o;
            o.hwndOwner = d;
            o.lpstrFilter = "Icon Files\0*.exe;*.dll;*.ico\0All Files (*.*)\0*.*\0";
            o.lpstrFile = f;
            o.nMaxFile = sizeof f;
            o.lpstrTitle = "Browse";
            o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
            if (GetOpenFileNameA(&o)) {
                SetDlgItemTextA(d, 126, f);
                fill_icons(d);
                choose(d, 125);
            }
            return TRUE;
        }
        }
        break;
    case WM_DESTROY: {
        HWND lb = GetDlgItem(d, 127);
        int i;
        for (i = (int)SendMessageA(lb, LB_GETCOUNT, 0, 0) - 1; i >= 0; i--)
            DestroyIcon((HICON)SendMessageA(lb, LB_GETITEMDATA, i, 0));
        break;
    }
    }
    return FALSE;
}

/**
 * @brief Change Icon: an icon (current, the class's default, or from a file) and its label.
 * @param ci the dialog's structure; on OK hMetaPict the new picture
 * @return OLEUI_OK, OLEUI_CANCEL, or an error
 */
UINT WINAPI OleUIChangeIconA(LPOLEUICHANGEICONA ci)
{
    CI s;
    UINT r = od_check(ci, sizeof *ci);
    INT_PTR k;
    if (r != OLEUI_SUCCESS)
        return r;
    if ((ci->dwFlags & CIF_SELECTCURRENT) && !ci->hMetaPict)
        return OLEUI_CIERR_MUSTHAVECURRENTMETAFILE;
    ZeroMemory(&s, sizeof s);
    s.ci = ci;
    k = od_run(&dlg, (const OLEUISTD *)ci, proc, (LPARAM)&s);
    return k < 0 ? OLEUI_ERR_DIALOGFAILURE : (UINT)k;
}
