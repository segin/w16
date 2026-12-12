/**
 * @file pastespl.c
 * @brief w16's OLEDLG: Paste Special (OleUIPasteSpecialA). As 3.1's
 * Win32s shows it (W32OD): the source (the clipboard's object
 * descriptor's, else "Unknown Source"); Paste and Paste Link (disabled
 * when no entry can be linked); the entries the data object offers in a
 * list (the paste list and the link list kept apart, out of sight, the
 * shown one a copy of the chosen); the Result text, "Inserts the contents
 * of the clipboard into your document as <the entry's result text>.";
 * Display As Icon for entries that allow it.
 */
#include "odi.h"

static const OD_CTL ctls[] = {
    { C_STATIC, -1, 0x50020000, 6, 9, 30, 8, "Source:" },
    { C_BUTTON, 500, 0x50030009, 6, 38, 55, 10, "&Paste" },
    { C_BUTTON, 501, 0x58000009, 6, 63, 55, 10, "Paste &Link" },
    { C_STATIC, -1, 0x50020000, 65, 25, 16, 8, "&As:" },
    { C_LISTBOX, 503, 0x40830081, 65, 36, 153, 48, "" },
    { C_LISTBOX, 504, 0x40830081, 65, 36, 153, 48, "" },
    { C_LISTBOX, 505, 0x50830081, 65, 36, 153, 48, "" },
    { C_BUTTON, IDOK, 0x50030001, 224, 6, 66, 14, "OK" },
    { C_BUTTON, IDCANCEL, 0x50010000, 224, 23, 66, 14, "Cancel" },
    { C_BUTTON, 99, 0x48010000, 224, 42, 66, 14, "&Help" },
    { C_BUTTON, 506, 0x58010003, 224, 59, 66, 14, "&Display As Icon" },
    { "OLE2UIiconbox", 507, 0x48000000, 224, 75, 66, 44, "" },
    { C_BUTTON, 508, 0x48010000, 224, 123, 66, 14, "Change &Icon..." },
    { "OLE2UIresimage", 509, 0x50000000, 8, 101, 42, 34, "" },
    { C_STATIC, 510, 0x50000080, 54, 100, 159, 35, "" },
    { C_BUTTON, -1, 0x50020007, 6, 90, 212, 48, "Result" },
    { C_STATIC, 502, 0x50020000, 39, 9, 178, 8, "" },
};
static const OD_DLG dlg = { "Paste Special", 5, 15, 293, 140, sizeof ctls / sizeof ctls[0], ctls };

static OLEUIPASTESPECIALA *ps;
static char fulltype[256];

/**
 * @brief Whether the data object offers a format.
 * @param f the format
 * @return TRUE when QueryGetData says so
 */
static BOOL available(const FORMATETC *f)
{
    FORMATETC t = *f;
    return ps->lpSrcDataObj && ps->lpSrcDataObj->lpVtbl->QueryGetData(ps->lpSrcDataObj, &t) == S_OK;
}

/**
 * @brief An entry's text with "%s" replaced by the object's full type.
 * @param in the text
 * @param out receives the result
 * @param n its room
 */
static void expand(const char *in, char *out, int n)
{
    /* an entry's text with %s: the object's full type */
    int k = 0;
    for (; *in && k < n - 1; in++) {
        if (in[0] == '%' && in[1] == 's') {
            const char *t = fulltype;
            while (*t && k < n - 1)
                out[k++] = *t++;
            in++;
        } else
            out[k++] = *in;
    }
    out[k] = 0;
}

/**
 * @brief The entries the data object offers listed: the paste list and the link list.
 * @param d the dialog
 */
static void fill(HWND d)
{
    int i, j;
    CLIPFORMAT linksrc = (CLIPFORMAT)RegisterClipboardFormatA("Link Source");
    for (i = 0; i < ps->cPasteEntries; i++) {
        OLEUIPASTEENTRYA *e = &ps->arrPasteEntries[i];
        char name[256];
        expand(e->lpstrFormatName ? e->lpstrFormatName : "", name, sizeof name);
        if (available(&e->fmtetc)) {
            int k = (int)SendDlgItemMessageA(d, 503, LB_ADDSTRING, 0, (LPARAM)name);
            SendDlgItemMessageA(d, 503, LB_SETITEMDATA, k, i);
        }
        /* a link entry: a link type the data object has a source for */
        for (j = 0; j < ps->cLinkTypes && j < 8; j++)
            if ((e->dwFlags & (1u << j)) && ps->arrLinkTypes) {
                FORMATETC f;
                f.cfFormat = (CLIPFORMAT)ps->arrLinkTypes[j];
                f.ptd = 0;
                f.dwAspect = DVASPECT_CONTENT;
                f.lindex = -1;
                f.tymed = TYMED_ISTREAM;
                if (f.cfFormat == linksrc && available(&f)) {
                    int k = (int)SendDlgItemMessageA(d, 504, LB_ADDSTRING, 0, (LPARAM)name);
                    SendDlgItemMessageA(d, 504, LB_SETITEMDATA, k, i);
                    break;
                }
            }
    }
}

/**
 * @brief Whether Paste Link is chosen.
 * @param d the dialog
 * @return nonzero when it is
 */
static int link_mode(HWND d)
{
    return IsDlgButtonChecked(d, 501) != 0;
}

/**
 * @brief The paste entry the shown list has selected.
 * @param d the dialog
 * @return its index in arrPasteEntries, or -1
 */
static int entry(HWND d)
{
    int k = (int)SendDlgItemMessageA(d, 505, LB_GETCURSEL, 0, 0);
    return k < 0 ? -1 : (int)SendDlgItemMessageA(d, 505, LB_GETITEMDATA, k, 0);
}

/**
 * @brief The Result text and picture for the entry chosen; Display As Icon enabled for entries that allow it.
 * @param d the dialog
 */
static void result(HWND d)
{
    int i = entry(d);
    char t[600], r[300];
    if (i < 0) {
        SetDlgItemTextA(d, 510, "");
        SendDlgItemMessageA(d, 509, RIM_IMAGESET, RESULTIMAGE_NONE, 0);
        return;
    }
    expand(ps->arrPasteEntries[i].lpstrResultText ? ps->arrPasteEntries[i].lpstrResultText : "", r, sizeof r);
    if (link_mode(d))
        wsprintfA(t, "Inserts a picture of the clipboard contents into your document.  Paste Link creates a link "
                     "to the source file so that changes to the source file will be reflected in your "
                     "document.");
    else
        wsprintfA(t, "Inserts the contents of the clipboard into your document as %s.", r);
    if (IsDlgButtonChecked(d, 506))
        lstrcatA(t, "  It will be displayed as an icon.");
    SetDlgItemTextA(d, 510, t);
    SendDlgItemMessageA(d, 509, RIM_IMAGESET,
                        link_mode(d) ? (IsDlgButtonChecked(d, 506) ? RESULTIMAGE_LINKICON : RESULTIMAGE_LINK) :
                        IsDlgButtonChecked(d, 506) ? RESULTIMAGE_EMBEDICON : RESULTIMAGE_PASTE, 0);
    {
        DWORD f = ps->arrPasteEntries[i].dwFlags;
        BOOL can = (f & OLEUIPASTE_ENABLEICON) && !(ps->dwFlags & PSF_DISABLEDISPLAYASICON);
        EnableWindow(GetDlgItem(d, 506), can);
        if (!can)
            CheckDlgButton(d, 506, 0);
    }
}

/**
 * @brief the shown list a copy of the chosen mode's
 */
static void show_list(HWND d)
{
    int src = link_mode(d) ? 504 : 503, n, k;
    char t[256];
    SendDlgItemMessageA(d, 505, LB_RESETCONTENT, 0, 0);
    n = (int)SendDlgItemMessageA(d, src, LB_GETCOUNT, 0, 0);
    for (k = 0; k < n; k++) {
        int j;
        SendDlgItemMessageA(d, src, LB_GETTEXT, k, (LPARAM)t);
        j = (int)SendDlgItemMessageA(d, 505, LB_ADDSTRING, 0, (LPARAM)t);
        SendDlgItemMessageA(d, 505, LB_SETITEMDATA, j, SendDlgItemMessageA(d, src, LB_GETITEMDATA, k, 0));
    }
    SendDlgItemMessageA(d, 505, LB_SETCURSEL, 0, 0);
    result(d);
}

/**
 * @brief Display As Icon on or off: the icon box (the data object's icon picture) and Change Icon.
 * @param d the dialog
 * @param on which
 */
static void icon_shown(HWND d, BOOL on)
{
    HGLOBAL g = 0, old;
    ShowWindow(GetDlgItem(d, 507), on ? SW_SHOWNA : SW_HIDE);
    EnableWindow(GetDlgItem(d, 507), on);
    ShowWindow(GetDlgItem(d, 508), on && !(ps->dwFlags & PSF_HIDECHANGEICON) ? SW_SHOWNA : SW_HIDE);
    EnableWindow(GetDlgItem(d, 508), on);
    if (on) {
        STGMEDIUM m;
        FORMATETC f;
        f.cfFormat = CF_METAFILEPICT;
        f.ptd = 0;
        f.dwAspect = DVASPECT_ICON;
        f.lindex = -1;
        f.tymed = TYMED_MFPICT;
        if (ps->lpSrcDataObj && SUCCEEDED(ps->lpSrcDataObj->lpVtbl->GetData(ps->lpSrcDataObj, &f, &m)))
            g = m.hGlobal;
        else
            g = od_icon_of_class(&CLSID_NULL, 0);
    }
    old = (HGLOBAL)SendDlgItemMessageA(d, 507, IBXM_IMAGESET, (WPARAM)g, 0);
    if (old)
        OleUIMetafilePictIconFree(old);
}

/**
 * @brief the source and full type: the clipboard's object descriptor
 */
static void source(HWND d)
{
    FORMATETC f;
    STGMEDIUM m;
    char src[260];
    lstrcpyA(src, "Unknown Source");
    lstrcpyA(fulltype, "Unknown Type");
    f.cfFormat = (CLIPFORMAT)RegisterClipboardFormatA("Object Descriptor");
    f.ptd = 0;
    f.dwAspect = DVASPECT_CONTENT;
    f.lindex = -1;
    f.tymed = TYMED_HGLOBAL;
    if (ps->lpSrcDataObj && SUCCEEDED(ps->lpSrcDataObj->lpVtbl->GetData(ps->lpSrcDataObj, &f, &m))) {
        OBJECTDESCRIPTOR *od = (OBJECTDESCRIPTOR *)GlobalLock(m.hGlobal);
        if (od) {
            if (od->dwFullUserTypeName)
                WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)((BYTE *)od + od->dwFullUserTypeName), -1, fulltype,
                                    sizeof fulltype, 0, 0);
            if (od->dwSrcOfCopy)
                WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)((BYTE *)od + od->dwSrcOfCopy), -1, src, sizeof src, 0, 0);
            GlobalUnlock(m.hGlobal);
        }
        ReleaseStgMedium(&m);
    }
    SetDlgItemTextA(d, 502, src);
}

/**
 * @brief Paste Special's dialog procedure.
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
        static const int plain[] = { 502, 510, 0 };
        od_plain_font(d, plain);
        source(d);
        fill(d);
        ShowWindow(GetDlgItem(d, 99), (ps->dwFlags & PSF_SHOWHELP) ? SW_SHOWNA : SW_HIDE);
        EnableWindow(GetDlgItem(d, 501), SendDlgItemMessageA(d, 504, LB_GETCOUNT, 0, 0) > 0);
        CheckRadioButton(d, 500, 501, (ps->dwFlags & PSF_SELECTPASTELINK) &&
                                      IsWindowEnabled(GetDlgItem(d, 501)) ? 501 : 500);
        show_list(d);
        if ((ps->dwFlags & PSF_CHECKDISPLAYASICON) && IsWindowEnabled(GetDlgItem(d, 506))) {
            CheckDlgButton(d, 506, 1);
            icon_shown(d, TRUE);
            result(d);
        }
        SetFocus(GetDlgItem(d, 505));
        return FALSE;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDOK: {
            int i = entry(d);
            if (i < 0)
                return TRUE;
            ps->nSelectedIndex = i;
            ps->fLink = link_mode(d);
            ps->dwFlags &= ~(PSF_SELECTPASTE | PSF_SELECTPASTELINK | PSF_CHECKDISPLAYASICON);
            ps->dwFlags |= (ps->fLink ? PSF_SELECTPASTELINK : PSF_SELECTPASTE) |
                           (IsDlgButtonChecked(d, 506) ? PSF_CHECKDISPLAYASICON : 0);
            ps->hMetaPict = IsDlgButtonChecked(d, 506) ?
                            (HGLOBAL)SendDlgItemMessageA(d, 507, IBXM_IMAGESET, 0, 0) : 0;
            EndDialog(d, OLEUI_OK);
            return TRUE;
        }
        case IDCANCEL: {
            HGLOBAL g = (HGLOBAL)SendDlgItemMessageA(d, 507, IBXM_IMAGESET, 0, 0);
            if (g)
                OleUIMetafilePictIconFree(g);
            EndDialog(d, OLEUI_CANCEL);
            return TRUE;
        }
        case 500:
        case 501:
            CheckRadioButton(d, 500, 501, LOWORD(w));
            show_list(d);
            return TRUE;
        case 505:
            if (HIWORD(w) == LBN_SELCHANGE)
                result(d);
            else if (HIWORD(w) == LBN_DBLCLK)
                PostMessageA(d, WM_COMMAND, IDOK, (LPARAM)GetDlgItem(d, IDOK));
            return TRUE;
        case 506:
            icon_shown(d, IsDlgButtonChecked(d, 506));
            result(d);
            return TRUE;
        case 508: {
            OLEUICHANGEICONA ci;
            ZeroMemory(&ci, sizeof ci);
            ci.cbStruct = sizeof ci;
            ci.hWndOwner = d;
            ci.dwFlags = CIF_SELECTCURRENT;
            ci.hMetaPict = (HGLOBAL)SendDlgItemMessageA(d, 507, IBXM_IMAGEGET, 0, 0);
            if (OleUIChangeIconA(&ci) == OLEUI_OK) {
                HGLOBAL old = (HGLOBAL)SendDlgItemMessageA(d, 507, IBXM_IMAGESET, (WPARAM)ci.hMetaPict, 0);
                if (old && old != ci.hMetaPict)
                    OleUIMetafilePictIconFree(old);
            }
            return TRUE;
        }
        }
        break;
    }
    return FALSE;
}

/**
 * @brief Paste Special: a format to paste the clipboard's data object as, linked or not, as an icon or not.
 * @param p the dialog's structure; on OK nSelectedIndex, fLink, dwFlags and hMetaPict
 * @return OLEUI_OK, OLEUI_CANCEL, or an error
 */
UINT WINAPI OleUIPasteSpecialA(LPOLEUIPASTESPECIALA p)
{
    UINT r = od_check(p, sizeof *p);
    INT_PTR k;
    LPDATAOBJECT got = 0;
    if (r != OLEUI_SUCCESS)
        return r;
    if (!p->arrPasteEntries || p->cPasteEntries <= 0 ||
        IsBadReadPtr(p->arrPasteEntries, p->cPasteEntries * sizeof *p->arrPasteEntries))
        return OLEUI_IOERR_ARRPASTEENTRIESINVALID;
    if (p->cLinkTypes && (!p->arrLinkTypes || IsBadReadPtr(p->arrLinkTypes, p->cLinkTypes * sizeof(UINT))))
        return OLEUI_IOERR_ARRLINKTYPESINVALID;
    if (!p->lpSrcDataObj) {
        if (FAILED(OleGetClipboard(&got)))
            return OLEUI_IOERR_SRCDATAOBJECTINVALID;
        p->lpSrcDataObj = got;
    }
    ps = p;
    k = od_run(&dlg, (const OLEUISTD *)p, proc, 0);
    return k < 0 ? OLEUI_ERR_DIALOGFAILURE : (UINT)k;
}
