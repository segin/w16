/**
 * @file insobj.c
 * @brief w16's OLEDLG: Insert Object (OleUIInsertObjectA). As 3.1's
 * Win32s shows it (W32OD): Create New or Create from File; the object
 * types the registry calls insertable (an OLE 1 server's ProgID, with
 * protocol\StdFileEditing\server; a CLSID with Insertable), sorted, each
 * item "Name<tab>{CLSID}" with the CLSID past a tab stop out of sight;
 * the file field the current directory; the Result box's text for the
 * choice; Display As Icon showing the icon box and Change Icon (for a
 * file, only once the file is found: "File X does not exist." else), and
 * cleared when the choice between new and file changes.
 */
#include "odi.h"

static const OD_CTL ctls[] = {
    { C_BUTTON, 2100, 0x50030009, 6, 18, 73, 10, "Create &New" },
    { C_BUTTON, 2101, 0x50000009, 6, 36, 73, 10, "Create from &File" },
    { C_BUTTON, 2114, 0x48000009, 6, 54, 72, 10, "Insert &Control" },
    { C_STATIC, 2111, 0x50020000, 81, 6, 110, 8, "Object &Type:" },
    { C_LISTBOX, 2103, 0x50830083, 82, 17, 132, 81, "" },
    { C_STATIC, 2112, 0x48020000, 82, 24, 20, 8, "Fil&e:" },
    { C_STATIC, 2113, 0x48020000, 120, 24, 80, 8, "" },
    { C_EDIT, 2107, 0x48810480, 82, 34, 132, 12, "" },
    { C_BUTTON, 2106, 0x48010000, 82, 50, 48, 14, "&Browse..." },
    { C_BUTTON, 2102, 0x48010003, 140, 52, 40, 10, "&Link" },
    { C_LISTBOX, 2116, 0x48830083, 82, 17, 132, 57, "" },
    { C_BUTTON, 2115, 0x48010000, 82, 78, 66, 14, "&Add Control..." },
    { C_BUTTON, IDOK, 0x50030001, 221, 6, 66, 14, "OK" },
    { C_BUTTON, IDCANCEL, 0x50010000, 221, 23, 66, 14, "Cancel" },
    { C_BUTTON, 99, 0x48010000, 221, 40, 66, 14, "&Help" },
    { C_BUTTON, 2104, 0x50010003, 222, 62, 66, 10, "&Display As Icon" },
    { "OLE2UIiconbox", 2110, 0x48000000, 221, 79, 66, 46, "" },
    { C_BUTTON, 2105, 0x48010000, 221, 130, 66, 14, "Change &Icon..." },
    { C_BUTTON, -1, 0x50020007, 6, 96, 210, 47, "Result" },
    { "OLE2UIresimage", 2108, 0x50000000, 10, 106, 42, 34, "" },
    { C_STATIC, 2109, 0x50000080, 56, 106, 156, 32, "" },
};
static const OD_DLG dlg = { "Insert Object", 5, 18, 293, 150, sizeof ctls / sizeof ctls[0], ctls };

typedef struct {
    OLEUIINSERTOBJECTA *io;
    int file;                           /* Create from File chosen */
} IO;

static IO *cur;

/**
 * @brief Whether the caller excluded a class.
 * @param io the dialog's structure
 * @param c the class
 * @return TRUE when it is in lpClsidExclude
 */
static BOOL excluded(OLEUIINSERTOBJECTA *io, REFCLSID c)
{
    UINT i;
    for (i = 0; io->lpClsidExclude && i < io->cClsidExclude; i++)
        if (IsEqualCLSID(&io->lpClsidExclude[i], c))
            return TRUE;
    return FALSE;
}

/**
 * @brief A class added to the list, unless excluded or there already.
 * @param lb the list box
 * @param io the dialog's structure
 * @param name its name
 * @param clsid its CLSID
 */
static void add_class(HWND lb, OLEUIINSERTOBJECTA *io, const char *name, REFCLSID clsid)
{
    char item[300], cs[48];
    if (excluded(io, clsid))
        return;
    od_clsid_str(clsid, cs);
    wsprintfA(item, "%s\t%s", name, cs);
    if (SendMessageA(lb, LB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)item) == LB_ERR)
        SendMessageA(lb, LB_ADDSTRING, 0, (LPARAM)item);
}

/**
 * @brief the insertable classes: OLE 1 servers' ProgIDs, and CLSIDs marked so
 */
static void fill(HWND lb, OLEUIINSERTOBJECTA *io)
{
    char key[256], name[256], sub[300];
    DWORD i;
    HKEY h;
    int stop = 1000;
    SendMessageA(lb, LB_SETTABSTOPS, 1, (LPARAM)&stop);
    for (i = 0; RegEnumKeyA(HKEY_CLASSES_ROOT, i, key, sizeof key) == ERROR_SUCCESS; i++) {
        LONG len = sizeof name;
        CLSID c;
        WCHAR w[256];
        if (key[0] == '.' || !lstrcmpiA(key, "CLSID"))
            continue;
        wsprintfA(sub, "%s\\protocol\\StdFileEditing\\server", key);
        if (RegOpenKeyA(HKEY_CLASSES_ROOT, sub, &h) != ERROR_SUCCESS) {
            wsprintfA(sub, "%s\\Insertable", key);
            if (RegOpenKeyA(HKEY_CLASSES_ROOT, sub, &h) != ERROR_SUCCESS)
                continue;
        }
        RegCloseKey(h);
        if (RegQueryValueA(HKEY_CLASSES_ROOT, key, name, &len) != ERROR_SUCCESS || !name[0])
            continue;
        MultiByteToWideChar(CP_ACP, 0, key, -1, w, 256);
        if (FAILED(CLSIDFromProgID(w, &c)))
            continue;
        add_class(lb, io, name, &c);
    }
    if (RegOpenKeyA(HKEY_CLASSES_ROOT, "CLSID", &h) == ERROR_SUCCESS) {
        for (i = 0; RegEnumKeyA(h, i, key, sizeof key) == ERROR_SUCCESS; i++) {
            HKEY k;
            LONG len = sizeof name;
            CLSID c;
            wsprintfA(sub, "%s\\Insertable", key);
            if (RegOpenKeyA(h, sub, &k) != ERROR_SUCCESS)
                continue;
            RegCloseKey(k);
            if (RegQueryValueA(h, key, name, &len) != ERROR_SUCCESS || !name[0] || !od_str_clsid(key, &c))
                continue;
            add_class(lb, io, name, &c);
        }
        RegCloseKey(h);
    }
}

/**
 * @brief The class the object list has selected.
 * @param d the dialog
 * @param c receives its CLSID
 * @param name receives its name, or NULL
 * @param n the name's room
 * @return FALSE with nothing selected
 */
static BOOL sel_class(HWND d, CLSID *c, char *name, int n)
{
    HWND lb = GetDlgItem(d, 2103);
    int i = (int)SendMessageA(lb, LB_GETCURSEL, 0, 0);
    char item[300], *tab;
    if (i < 0)
        return FALSE;
    SendMessageA(lb, LB_GETTEXT, i, (LPARAM)item);
    tab = item;
    while (*tab && *tab != '\t')
        tab++;
    if (!*tab)
        return FALSE;
    *tab = 0;
    if (name)
        lstrcpynA(name, item, n);
    return od_str_clsid(tab + 1, c);
}

/**
 * @brief The icon box shown the icon of the class or file chosen.
 * @param d the dialog
 */
static void set_icon(HWND d)
{
    HWND box = GetDlgItem(d, 2110);
    HGLOBAL g = 0;
    char f[260];
    CLSID c;
    if (!cur->file) {
        if (sel_class(d, &c, 0, 0))
            g = od_icon_of_class(&c, 0);
    } else {
        GetDlgItemTextA(d, 2107, f, sizeof f);
        g = od_icon_of_file(f, IsDlgButtonChecked(d, 2102));
    }
    g = (HGLOBAL)SendMessageA(box, IBXM_IMAGESET, (WPARAM)g, 0);
    if (g)
        OleUIMetafilePictIconFree(g);
}

/**
 * @brief The Result text and picture for the choice.
 * @param d the dialog
 */
static void result(HWND d)
{
    char t[600], name[256];
    int icon = IsDlgButtonChecked(d, 2104) != 0, link = IsDlgButtonChecked(d, 2102) != 0, img;
    CLSID c;
    if (!cur->file) {
        if (!sel_class(d, &c, name, sizeof name))
            name[0] = 0;
        wsprintfA(t, "Inserts a new %s object into your document.", name);
        img = icon ? RESULTIMAGE_EMBEDICON : RESULTIMAGE_EMBED;
    } else if (link) {
        lstrcpyA(t, icon ? "Inserts a shortcut into your document which represents the file.  The shortcut will "
                           "be linked to the file so that changes to the file will be reflected in your document." :
                           "Inserts a picture of the file contents into your document.  The picture will be "
                           "linked to the file so that changes to the file will be reflected in your document.");
        img = icon ? RESULTIMAGE_LINKICON : RESULTIMAGE_LINK;
        icon = 0;                       /* (the text says it already) */
    } else {
        lstrcpyA(t, "Inserts the contents of the file as an object into your document so that you may "
                    "activate it using the program which created it.");
        img = icon ? RESULTIMAGE_EMBEDICON : RESULTIMAGE_EMBED;
    }
    if (icon)
        lstrcatA(t, "  It will be displayed as an icon.");
    SetDlgItemTextA(d, 2109, t);
    SendDlgItemMessageA(d, 2108, RIM_IMAGESET, img, 0);
}

/**
 * @brief A control shown and enabled, or hidden and disabled.
 * @param d the dialog
 * @param id the control
 * @param on which
 */
static void show(HWND d, int id, BOOL on)
{
    ShowWindow(GetDlgItem(d, id), on ? SW_SHOWNA : SW_HIDE);
    EnableWindow(GetDlgItem(d, id), on);
}

/**
 * @brief Display As Icon on or off: the icon box and Change Icon.
 * @param d the dialog
 * @param on which
 */
static void icon_shown(HWND d, BOOL on)
{
    CheckDlgButton(d, 2104, on);
    show(d, 2110, on);
    show(d, 2105, on && !(cur->io->dwFlags & IOF_HIDECHANGEICON));
    if (on)
        set_icon(d);
}

/**
 * @brief Create New or Create from File chosen; Display As Icon cleared when it changes.
 * @param d the dialog
 * @param file nonzero for Create from File
 */
static void mode(HWND d, int file)
{
    int was = cur->file;
    cur->file = file;
    CheckRadioButton(d, 2100, 2101, file ? 2101 : 2100);
    show(d, 2111, !file);
    show(d, 2103, !file);
    show(d, 2112, file);
    show(d, 2107, file);
    show(d, 2106, file);
    show(d, 2102, file && !(cur->io->dwFlags & IOF_DISABLELINK));
    if (was != file)
        icon_shown(d, FALSE);
    result(d);
}

/**
 * @brief Whether the file typed exists; if not, says so in a box.
 * @param d the dialog
 * @return TRUE when it does
 */
static BOOL file_found(HWND d)
{
    char f[260], m[400];
    GetDlgItemTextA(d, 2107, f, sizeof f);
    if (GetFileAttributesA(f) != 0xFFFFFFFFUL && !(GetFileAttributesA(f) & FILE_ATTRIBUTE_DIRECTORY))
        return TRUE;
    wsprintfA(m, "File %s does not exist.", f);
    MessageBoxA(d, m, cur->io->lpszCaption ? cur->io->lpszCaption : "Insert Object", MB_OK | MB_ICONEXCLAMATION);
    return FALSE;
}

/**
 * @brief The Browse box (GetOpenFileName) for the file.
 * @param d the dialog
 */
static void browse(HWND d)
{
    OPENFILENAMEA o;
    char f[260];
    GetDlgItemTextA(d, 2107, f, sizeof f);
    ZeroMemory(&o, sizeof o);
    o.lStructSize = sizeof o;
    o.hwndOwner = d;
    o.lpstrFilter = "All Files (*.*)\0*.*\0";
    o.lpstrFile = f;
    o.nMaxFile = sizeof f;
    o.lpstrTitle = "Browse";
    o.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;
    if (f[0] && f[lstrlenA(f) - 1] == '\\') {
        o.lpstrInitialDir = f;
        f[0] = 0;
    }
    if (GetOpenFileNameA(&o)) {
        SetDlgItemTextA(d, 2107, f);
        if (IsDlgButtonChecked(d, 2104))
            set_icon(d);
    }
}

/**
 * @brief The Change Icon dialog for the icon shown.
 * @param d the dialog
 */
static void change_icon(HWND d)
{
    OLEUICHANGEICONA ci;
    CLSID c;
    ZeroMemory(&ci, sizeof ci);
    ci.cbStruct = sizeof ci;
    ci.hWndOwner = d;
    ci.dwFlags = CIF_SELECTCURRENT;
    ci.hMetaPict = (HGLOBAL)SendDlgItemMessageA(d, 2110, IBXM_IMAGEGET, 0, 0);
    if (!cur->file && sel_class(d, &c, 0, 0))
        ci.clsid = c;
    if (OleUIChangeIconA(&ci) == OLEUI_OK) {
        HGLOBAL old = (HGLOBAL)SendDlgItemMessageA(d, 2110, IBXM_IMAGESET, (WPARAM)ci.hMetaPict, 0);
        if (old && old != ci.hMetaPict)
            OleUIMetafilePictIconFree(old);
    }
}

/**
 * @brief OK: the structure filled in and the object made as the flags ask.
 * @param d the dialog
 * @return FALSE to keep the dialog up
 */
static BOOL finish(HWND d)
{
    OLEUIINSERTOBJECTA *io = cur->io;
    int link = IsDlgButtonChecked(d, 2102) != 0, icon = IsDlgButtonChecked(d, 2104) != 0;
    WCHAR wf[260];
    HGLOBAL mp;
    if (cur->file) {
        if (!file_found(d))
            return FALSE;
        GetDlgItemTextA(d, 2107, io->lpszFile, io->cchFile);
    } else if (!sel_class(d, &io->clsid, 0, 0))
        return FALSE;
    io->dwFlags &= ~(IOF_SELECTCREATENEW | IOF_SELECTCREATEFROMFILE | IOF_CHECKLINK | IOF_CHECKDISPLAYASICON);
    io->dwFlags |= (cur->file ? IOF_SELECTCREATEFROMFILE : IOF_SELECTCREATENEW) |
                   (cur->file && link ? IOF_CHECKLINK : 0) | (icon ? IOF_CHECKDISPLAYASICON : 0);
    mp = icon ? (HGLOBAL)SendDlgItemMessageA(d, 2110, IBXM_IMAGESET, 0, 0) : 0;
    io->hMetaPict = mp;
    io->sc = S_OK;
    if (io->ppvObj) {
        if (!cur->file && (io->dwFlags & IOF_CREATENEWOBJECT))
            io->sc = OleCreate(&io->clsid, &io->iid, io->oleRender, io->lpFormatEtc, io->lpIOleClientSite,
                               io->lpIStorage, io->ppvObj);
        else if (cur->file) {
            MultiByteToWideChar(CP_ACP, 0, io->lpszFile, -1, wf, 260);
            if (link && (io->dwFlags & IOF_CREATELINKOBJECT))
                io->sc = OleCreateLinkToFile(wf, &io->iid, io->oleRender, io->lpFormatEtc, io->lpIOleClientSite,
                                             io->lpIStorage, io->ppvObj);
            else if (!link && (io->dwFlags & IOF_CREATEFILEOBJECT))
                io->sc = OleCreateFromFile(&CLSID_NULL, wf, &io->iid, io->oleRender, io->lpFormatEtc,
                                           io->lpIOleClientSite, io->lpIStorage, io->ppvObj);
        }
    }
    return TRUE;
}

/**
 * @brief Insert Object's dialog procedure.
 * @param d the dialog
 * @param m the message
 * @param w its wParam
 * @param l its lParam (at WM_INITDIALOG, the IO state)
 * @return TRUE when handled
 */
static BOOL CALLBACK proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_INITDIALOG: {
        OLEUIINSERTOBJECTA *io = ((IO *)l)->io;
        char dir[260];
        int i, n;
        cur = (IO *)l;
        fill(GetDlgItem(d, 2103), io);
        n = (int)SendDlgItemMessageA(d, 2103, LB_GETCOUNT, 0, 0);
        SendDlgItemMessageA(d, 2103, LB_SETCURSEL, 0, 0);
        for (i = 0; i < n && !IsEqualCLSID(&io->clsid, &CLSID_NULL); i++) {
            CLSID c;
            SendDlgItemMessageA(d, 2103, LB_SETCURSEL, i, 0);
            if (sel_class(d, &c, 0, 0) && IsEqualCLSID(&c, &io->clsid))
                break;
        }
        if (i >= n)
            SendDlgItemMessageA(d, 2103, LB_SETCURSEL, 0, 0);
        if (io->lpszFile && io->lpszFile[0])
            lstrcpynA(dir, io->lpszFile, sizeof dir);
        else {
            GetCurrentDirectoryA(sizeof dir, dir);
            if (dir[0] && dir[lstrlenA(dir) - 1] != '\\')
                lstrcatA(dir, "\\");
        }
        SetDlgItemTextA(d, 2107, dir);
        {
            static const int plain[] = { 2109, 0 };
            od_plain_font(d, plain);
        }
        CheckDlgButton(d, 2102, (io->dwFlags & IOF_CHECKLINK) != 0);
        show(d, 99, (io->dwFlags & IOF_SHOWHELP) != 0);
        show(d, 2114, (io->dwFlags & IOF_SHOWINSERTCONTROL) != 0);
        EnableWindow(GetDlgItem(d, 2104), !(io->dwFlags & IOF_DISABLEDISPLAYASICON));
        cur->file = -1;
        mode(d, (io->dwFlags & IOF_SELECTCREATEFROMFILE) != 0);
        if (io->dwFlags & IOF_CHECKDISPLAYASICON)
            icon_shown(d, TRUE), result(d);
        SetFocus(GetDlgItem(d, cur->file ? 2107 : 2103));
        return FALSE;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDOK:
            if (finish(d))
                EndDialog(d, OLEUI_OK);
            return TRUE;
        case IDCANCEL: {
            HGLOBAL g = (HGLOBAL)SendDlgItemMessageA(d, 2110, IBXM_IMAGESET, 0, 0);
            if (g)
                OleUIMetafilePictIconFree(g);
            EndDialog(d, OLEUI_CANCEL);
            return TRUE;
        }
        case 2100:
        case 2101:
            mode(d, LOWORD(w) == 2101);
            return TRUE;
        case 2102:
            if (IsDlgButtonChecked(d, 2104))
                set_icon(d);
            result(d);
            return TRUE;
        case 2104:
            if (IsDlgButtonChecked(d, 2104) && cur->file && !file_found(d)) {
                CheckDlgButton(d, 2104, 0);
                return TRUE;
            }
            icon_shown(d, IsDlgButtonChecked(d, 2104));
            result(d);
            return TRUE;
        case 2105:
            change_icon(d);
            return TRUE;
        case 2106:
            browse(d);
            return TRUE;
        case 2103:
            if (HIWORD(w) == LBN_SELCHANGE) {
                if (IsDlgButtonChecked(d, 2104))
                    set_icon(d);
                result(d);
            } else if (HIWORD(w) == LBN_DBLCLK)
                PostMessageA(d, WM_COMMAND, IDOK, (LPARAM)GetDlgItem(d, IDOK));
            return TRUE;
        }
        break;
    }
    (void)l;
    return FALSE;
}

/**
 * @brief Insert Object: a new object of a class, or one from a file, linked or not, shown as an icon or not.
 * @param io the dialog's structure; on OK clsid, lpszFile, dwFlags, hMetaPict, and with the create flags the object in ppvObj, sc its result
 * @return OLEUI_OK, OLEUI_CANCEL, or an error
 */
UINT WINAPI OleUIInsertObjectA(LPOLEUIINSERTOBJECTA io)
{
    IO s;
    UINT r = od_check(io, sizeof *io);
    INT_PTR k;
    if (r != OLEUI_SUCCESS)
        return r;
    if (!io->lpszFile || IsBadWritePtr(io->lpszFile, io->cchFile ? io->cchFile : 1))
        return OLEUI_IOERR_LPSZFILEINVALID;
    if (!io->cchFile || io->cchFile > 260)
        return OLEUI_IOERR_CCHFILEINVALID;
    if (io->cClsidExclude && IsBadReadPtr(io->lpClsidExclude, io->cClsidExclude * sizeof(CLSID)))
        return OLEUI_IOERR_LPCLSIDEXCLUDEINVALID;
    if ((io->dwFlags & (IOF_CREATENEWOBJECT | IOF_CREATEFILEOBJECT | IOF_CREATELINKOBJECT)) &&
        (!io->ppvObj || IsBadWritePtr(io->ppvObj, sizeof(void *))))
        return OLEUI_IOERR_PPVOBJINVALID;
    s.io = io;
    s.file = 0;
    k = od_run(&dlg, (const OLEUISTD *)io, proc, (LPARAM)&s);
    return k < 0 ? OLEUI_ERR_DIALOGFAILURE : (UINT)k;
}
