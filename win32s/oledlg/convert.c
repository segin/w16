/**
 * @file convert.c
 * @brief w16's OLEDLG: Convert (OleUIConvertA). As 3.1's Win32s
 * shows it (W32OD): the current type; Convert to, its list the class
 * itself and the classes whose Conversion\Readable\Main names the
 * object's format (by number: "3,MSDraw" takes CF_METAFILEPICT; a class
 * named there, as the DIB's "8,PBrush", does not count: 3.1's list leaves
 * it out); Activate as, from Conversion\Readwritable\Main, disabled with
 * no class to offer but its own (its list then out of the way, as 3.1
 * leaves it); the Result text; Display As Icon.
 */
#include "odi.h"

static const OD_CTL ctls[] = {
    { C_STATIC, -1, 0x50020002, 5, 7, 47, 8, "Current Type:" },
    { C_STATIC, 150, 0x50020000, 55, 7, 131, 8, "" },
    { C_STATIC, -1, 0x50020000, 70, 21, 89, 8, "Object T&ype:" },
    { C_LISTBOX, 154, 0x58830083, 71, 32, 118, 48, "" },
    { C_LISTBOX, 158, 0x50830083, 71, 32, 118, 48, "" },
    { C_BUTTON, IDOK, 0x50030001, 198, 6, 66, 14, "OK" },
    { C_BUTTON, IDCANCEL, 0x50010000, 198, 24, 66, 14, "Cancel" },
    { C_BUTTON, 99, 0x48010000, 198, 42, 66, 14, "&Help" },
    { C_BUTTON, 152, 0x50010003, 200, 61, 64, 10, "&Display As Icon" },
    { C_BUTTON, -1, 0x50000007, 6, 87, 183, 51, "Result" },
    { C_BUTTON, 155, 0x50010009, 6, 34, 59, 10, "&Convert to:" },
    { C_BUTTON, 156, 0x58000009, 7, 58, 59, 10, "&Activate as:" },
    { C_STATIC, 157, 0x50020000, 11, 98, 174, 35, "" },
    { C_BUTTON, 153, 0x48010000, 198, 125, 66, 14, "Change &Icon..." },
    { "OLE2UIiconbox", 165, 0x48000000, 198, 75, 66, 46, "" },
};
static const OD_DLG dlg = { "Convert", 60, 26, 270, 146, sizeof ctls / sizeof ctls[0], ctls };

static OLEUICONVERTA *cv;

/**
 * @brief a format as the registry's Conversion lists write it: a standard one's
 * number ("3" for CF_METAFILEPICT: W32OD's "3,MSDraw"), a registered one's
 * name
 */
static void format_name(UINT f, char *out, int n)
{
    out[0] = 0;
    if (f && f < 0xC000)
        wsprintfA(out, "%u", f);
    else if (f)
        GetClipboardFormatNameA(f, out, n);
}

/**
 * @brief A class added to a list as "Name<tab>{CLSID}", once.
 * @param lb the list box
 * @param c the class
 */
static void add(HWND lb, REFCLSID c)
{
    char name[256], cs[48], item[320];
    int stop = 1000;
    SendMessageA(lb, LB_SETTABSTOPS, 1, (LPARAM)&stop);
    od_usertype(c, name, sizeof name);
    od_clsid_str(c, cs);
    wsprintfA(item, "%s\t%s", name, cs);
    if (SendMessageA(lb, LB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)item) == LB_ERR)
        SendMessageA(lb, LB_ADDSTRING, 0, (LPARAM)item);
}

/**
 * @brief Compares strings without regard to ASCII case.
 * @param a a string
 * @param b another
 * @param n at most this many characters
 * @return 0 when equal, else the difference
 */
static int ncmp(const char *a, const char *b, int n)
{
    for (; n; n--, a++, b++) {
        int x = (BYTE)*a, y = (BYTE)*b;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y)
            return x - y;
        if (!x)
            break;
    }
    return 0;
}

/**
 * @brief does a Conversion\<kind>\Main list (comma-separated) name it?
 */
static BOOL lists(const char *v, const char *what)
{
    int n = lstrlenA(what);
    if (!n)
        return FALSE;
    while (*v) {
        int k = 0;
        while (v[k] && v[k] != ',')
            k++;
        if (k == n && !ncmp(v, what, n))
            return TRUE;
        v += k;
        if (*v)
            v++;
    }
    return FALSE;
}

/**
 * @brief A list filled: the class itself, then the classes whose Conversion\<kind>\Main names the format.
 * @param lb the list box
 * @param kind "Readable" or "Readwritable"
 */
static void fill(HWND lb, const char *kind)
{
    char fmt[64], key[64], sub[160], v[512];
    HKEY h;
    DWORD i;
    format_name(cv->wFormat, fmt, sizeof fmt);
    add(lb, &cv->clsid);
    if (RegOpenKeyA(HKEY_CLASSES_ROOT, "CLSID", &h) != ERROR_SUCCESS)
        return;
    for (i = 0; RegEnumKeyA(h, i, key, sizeof key) == ERROR_SUCCESS; i++) {
        LONG len = sizeof v;
        CLSID c;
        wsprintfA(sub, "%s\\Conversion\\%s\\Main", key, kind);
        if (RegQueryValueA(h, sub, v, &len) != ERROR_SUCCESS)
            continue;
        if (lists(v, fmt) && od_str_clsid(key, &c) && !IsEqualCLSID(&c, &cv->clsid))
            add(lb, &c);
    }
    RegCloseKey(h);
}

/**
 * @brief Whether another class can read an object's format: Convert's
 *        lists would offer it something (Object Properties' Convert...).
 * @param c   the object's class
 * @param fmt its format (a clipboard format)
 * @return TRUE when some other class's Conversion\Readable\Main or
 *         Readwritable\Main names the format
 */
BOOL od_can_convert(REFCLSID c, WORD fmt)
{
    static const char *const kinds[] = { "Readable", "Readwritable" };
    char name[64], key[64], sub[160], v[512];
    HKEY h;
    DWORD i;
    int k;
    BOOL r = FALSE;
    format_name(fmt, name, sizeof name);
    if (!name[0] || RegOpenKeyA(HKEY_CLASSES_ROOT, "CLSID", &h) != ERROR_SUCCESS)
        return FALSE;
    for (i = 0; !r && RegEnumKeyA(h, i, key, sizeof key) == ERROR_SUCCESS; i++)
        for (k = 0; k < 2 && !r; k++) {
            LONG len = sizeof v;
            CLSID o;
            wsprintfA(sub, "%s\\Conversion\\%s\\Main", key, kinds[k]);
            if (RegQueryValueA(h, sub, v, &len) == ERROR_SUCCESS && lists(v, name) &&
                od_str_clsid(key, &o) && !IsEqualCLSID(&o, c))
                r = TRUE;
        }
    RegCloseKey(h);
    return r;
}

/**
 * @brief The class the active list has selected.
 * @param d the dialog
 * @param c receives its CLSID
 * @param name receives its name, or NULL
 * @param n the name's room
 * @return FALSE with nothing selected
 */
static BOOL selected(HWND d, CLSID *c, char *name, int n)
{
    HWND lb = GetDlgItem(d, IsDlgButtonChecked(d, 156) ? 154 : 158);
    int i = (int)SendMessageA(lb, LB_GETCURSEL, 0, 0);
    char item[320], *tab;
    if (i < 0)
        return FALSE;
    SendMessageA(lb, LB_GETTEXT, i, (LPARAM)item);
    for (tab = item; *tab && *tab != '\t'; tab++)
        ;
    if (!*tab)
        return FALSE;
    *tab = 0;
    if (name)
        lstrcpynA(name, item, n);
    return od_str_clsid(tab + 1, c);
}

/**
 * @brief The Result text for the choice.
 * @param d the dialog
 */
static void result(HWND d)
{
    char t[600], cur[256], to[256];
    CLSID c;
    od_usertype(&cv->clsid, cur, sizeof cur);
    if (!selected(d, &c, to, sizeof to) || IsEqualCLSID(&c, &cv->clsid))
        wsprintfA(t, "The selected %s object will not be converted.", cur);
    else if (IsDlgButtonChecked(d, 156))
        wsprintfA(t, "Every %s object will be activated as a %s object, but will not be converted.", cur, to);
    else
        wsprintfA(t, "The selected %s object will be converted to the %s type.", cur, to);
    if (IsDlgButtonChecked(d, 152))
        lstrcatA(t, "  It will be displayed as an icon.");
    SetDlgItemTextA(d, 157, t);
}

/**
 * @brief Display As Icon on or off: the icon box (the object's picture, or the class's icon) and Change Icon.
 * @param d the dialog
 * @param on which
 */
static void icon_shown(HWND d, BOOL on)
{
    CLSID c;
    HGLOBAL g = 0, old;
    ShowWindow(GetDlgItem(d, 165), on ? SW_SHOWNA : SW_HIDE);
    EnableWindow(GetDlgItem(d, 165), on);
    ShowWindow(GetDlgItem(d, 153), on ? SW_SHOWNA : SW_HIDE);
    EnableWindow(GetDlgItem(d, 153), on);
    if (on) {
        if (cv->hMetaPict && !cv->fObjectsIconChanged)
            g = OleDuplicateData(cv->hMetaPict, CF_METAFILEPICT, 0);
        if (!g && selected(d, &c, 0, 0))
            g = od_icon_of_class(&c, 0);
    }
    old = (HGLOBAL)SendDlgItemMessageA(d, 165, IBXM_IMAGESET, (WPARAM)g, 0);
    if (old)
        OleUIMetafilePictIconFree(old);
}

/**
 * @brief Convert's dialog procedure.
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
        char cur[256];
        int act;
        (void)l;
        od_usertype(&cv->clsid, cur, sizeof cur);
        SetDlgItemTextA(d, 150, cur);
        {
            static const int plain[] = { 150, 157, 0 };
            od_plain_font(d, plain);
        }
        fill(GetDlgItem(d, 158), "Readable");
        fill(GetDlgItem(d, 154), "Readwritable");
        SendDlgItemMessageA(d, 158, LB_SETCURSEL, 0, 0);
        act = (int)SendDlgItemMessageA(d, 154, LB_GETCOUNT, 0, 0) > 1 && !(cv->dwFlags & CF_DISABLEACTIVATEAS) &&
              !(cv->dwFlags & CF_CONVERTONLY);
        EnableWindow(GetDlgItem(d, 156), act);
        EnableWindow(GetDlgItem(d, 154), FALSE);
        if (!act)
            SetWindowPos(GetDlgItem(d, 154), 0, 612, 292, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        CheckRadioButton(d, 155, 156, (cv->dwFlags & CF_SELECTACTIVATEAS) && act ? 156 : 155);
        ShowWindow(GetDlgItem(d, 99), (cv->dwFlags & CF_SHOWHELPBUTTON) ? SW_SHOWNA : SW_HIDE);
        EnableWindow(GetDlgItem(d, 152), !(cv->dwFlags & CF_DISABLEDISPLAYASICON));
        CheckDlgButton(d, 152, cv->dvAspect == DVASPECT_ICON);
        icon_shown(d, cv->dvAspect == DVASPECT_ICON);
        result(d);
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDOK: {
            CLSID c;
            if (selected(d, &c, 0, 0))
                cv->clsidNew = c;
            cv->dwFlags &= ~(CF_SELECTCONVERTTO | CF_SELECTACTIVATEAS);
            cv->dwFlags |= IsDlgButtonChecked(d, 156) ? CF_SELECTACTIVATEAS : CF_SELECTCONVERTTO;
            cv->dvAspect = IsDlgButtonChecked(d, 152) ? DVASPECT_ICON : DVASPECT_CONTENT;
            if (IsDlgButtonChecked(d, 152)) {
                HGLOBAL g = (HGLOBAL)SendDlgItemMessageA(d, 165, IBXM_IMAGESET, 0, 0);
                cv->hMetaPict = g;
                cv->fObjectsIconChanged = g != 0;
            }
            EndDialog(d, OLEUI_OK);
            return TRUE;
        }
        case IDCANCEL: {
            HGLOBAL g = (HGLOBAL)SendDlgItemMessageA(d, 165, IBXM_IMAGESET, 0, 0);
            if (g)
                OleUIMetafilePictIconFree(g);
            EndDialog(d, OLEUI_CANCEL);
            return TRUE;
        }
        case 155:
        case 156:
            CheckRadioButton(d, 155, 156, LOWORD(w));
            EnableWindow(GetDlgItem(d, 158), LOWORD(w) == 155);
            EnableWindow(GetDlgItem(d, 154), LOWORD(w) == 156);
            ShowWindow(GetDlgItem(d, 158), LOWORD(w) == 155 ? SW_SHOWNA : SW_HIDE);
            result(d);
            return TRUE;
        case 152:
            icon_shown(d, IsDlgButtonChecked(d, 152));
            result(d);
            return TRUE;
        case 153: {
            OLEUICHANGEICONA ci;
            CLSID c;
            ZeroMemory(&ci, sizeof ci);
            ci.cbStruct = sizeof ci;
            ci.hWndOwner = d;
            ci.dwFlags = CIF_SELECTCURRENT;
            ci.hMetaPict = (HGLOBAL)SendDlgItemMessageA(d, 165, IBXM_IMAGEGET, 0, 0);
            if (selected(d, &c, 0, 0))
                ci.clsid = c;
            if (OleUIChangeIconA(&ci) == OLEUI_OK) {
                HGLOBAL old = (HGLOBAL)SendDlgItemMessageA(d, 165, IBXM_IMAGESET, (WPARAM)ci.hMetaPict, 0);
                if (old && old != ci.hMetaPict)
                    OleUIMetafilePictIconFree(old);
            }
            return TRUE;
        }
        case 154:
        case 158:
            if (HIWORD(w) == LBN_SELCHANGE) {
                if (IsDlgButtonChecked(d, 152))
                    icon_shown(d, TRUE);
                result(d);
            } else if (HIWORD(w) == LBN_DBLCLK)
                PostMessageA(d, WM_COMMAND, IDOK, (LPARAM)GetDlgItem(d, IDOK));
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/**
 * @brief Convert: a class to convert the object to, or to open it as.
 * @param p the dialog's structure; on OK clsidNew, dvAspect and hMetaPict
 * @return OLEUI_OK, OLEUI_CANCEL, or an error
 */
UINT WINAPI OleUIConvertA(LPOLEUICONVERTA p)
{
    UINT r = od_check(p, sizeof *p);
    INT_PTR k;
    if (r != OLEUI_SUCCESS)
        return r;
    if (IsEqualCLSID(&p->clsid, &CLSID_NULL))
        return OLEUI_CTERR_CLASSIDINVALID;
    if (p->dvAspect != DVASPECT_CONTENT && p->dvAspect != DVASPECT_ICON)
        return OLEUI_CTERR_DVASPECTINVALID;
    cv = p;
    k = od_run(&dlg, (const OLEUISTD *)p, proc, 0);
    return k < 0 ? OLEUI_ERR_DIALOGFAILURE : (UINT)k;
}
