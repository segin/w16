/**
 * @file objprop.c
 * @brief OleUIObjectPropertiesA: an object's properties, a property sheet
 *        of OLEDLG's pages added to the caller's header.
 *
 * As 3.1's Win32s shows it (W32OD, an embedded object): the checks (no
 * structure 65h; a wrong cbStruct 67h; no PROPSHEETHEADER, or no General
 * or View structure, OLEUI_OPERR_SUBPROPNULL 74h; no object-info
 * interface 88h; a link without link-info 89h), then the object-info
 * calls in this order: GetObjectInfo for one string, GetViewInfo,
 * GetObjectInfo for everything, GetConvertInfo; GetViewInfo again when
 * the View page is first shown. The header gets PSH_PROPSHEETPAGE, the
 * page count (left there afterwards) and the pages (ppsp set back to the
 * caller's after). OK: OLEUI_OK; Cancel: OLEUI_CANCEL; PropertySheet
 * failing: OLEUI_OPERR_PROPERTYSHEET (87h).
 *
 * General: the class's icon, the label (big), Type, Size ("12.0KB
 * (12,345 bytes)"), Location, and Convert..., enabled only when some other
 * class can read the object's format (Convert's lists would offer one) and
 * OPF_DISABLECONVERT is not set. View: the result
 * picture, the icon box, "Display as editable information" or "Display as
 * icon" (the aspect GetViewInfo gave), Change Icon..., the scale (its
 * up-down control limited to the View structure's nScaleMin..nScaleMax)
 * and "Relative to Original Size" (VPF_SELECTRELATIVE checks it,
 * VPF_DISABLERELATIVE disables it; VPF_DISABLESCALE disables the scale).
 * OK calls SetViewInfo with what the View page shows.
 * A link (OPF_OBJECTISLINK) gets a third page, Link (W32OD on 3.1, its
 * layout and its first calls: see link_proc).
 * UNVERIFIED (not yet observed on 3.1): the size text below 1 KB and above 1 MB;
 * whether SetViewInfo comes when nothing changed; Convert's dialog.
 */
#include "odi.h"
#include <commctrl.h>

#define OPERR_SUBPROPNULL 0x74
#define OPERR_SUBPROPINVALID 0x75
#define OPERR_PROPERTYSHEET 0x87
#define OPERR_OBJINFOINVALID 0x88
#define OPERR_LINKINFOINVALID 0x89
#define PSP_SIZE1 40                    /* Win32s's COMCTL32: the first version's PROPSHEETPAGE */

#define C_UPDOWN ((LPCSTR)"msctls_updown32")
#define C_ICONBOX ((LPCSTR)"OLE2UIiconbox")
#define C_RESIMAGE ((LPCSTR)"OLE2UIresimage")

/** The General page (dialog units from 3.1's pixels: base units 7 by 13). */
static const OD_CTL gen_ctls[] = {
    { C_STATIC, 1014, 0x50000003, 6, 9, 18, 20, "" },
    { C_STATIC, 1009, 0x50020000, 32, 15, 167, 21, "" },
    { C_STATIC, -1, 0x50000004, 6, 43, 193, 1, "" },
    { C_STATIC, -1, 0x50020000, 6, 50, 20, 8, "Type:" },
    { C_STATIC, 1010, 0x50020000, 42, 50, 102, 8, "" },
    { C_STATIC, -1, 0x50020000, 6, 64, 18, 8, "Size:" },
    { C_STATIC, 1011, 0x50020000, 42, 64, 101, 8, "" },
    { C_STATIC, -1, 0x50020000, 6, 76, 30, 8, "Location:" },
    { C_STATIC, 1022, 0x50020000, 42, 76, 154, 8, "" },
    { C_STATIC, -1, 0x50000004, 6, 90, 193, 1, "" },
    { C_BUTTON, 1013, 0x50010000, 149, 48, 50, 14, "&Convert..." },
};
static const OD_DLG gen_dlg = { "General", 0, 0, 212, 154, sizeof gen_ctls / sizeof gen_ctls[0], gen_ctls, 0 };

/** The View page. */
static const OD_CTL view_ctls[] = {
    { C_BUTTON, -1, 0x50000007, 6, 6, 193, 101, " Appearance " },
    { C_ICONBOX, 1021, 0x50000000, 12, 54, 66, 46, "" },
    { C_BUTTON, 1002, 0x50010009, 81, 29, 113, 10, "Display as &editable information" },
    { C_BUTTON, 1003, 0x50000009, 81, 58, 116, 10, "Display as &icon" },
    { C_BUTTON, 1001, 0x50010000, 92, 72, 58, 14, "&Change Icon..." },
    { C_STATIC, 1034, 0x50020000, 6, 113, 25, 8, "&Scale:" },
    { C_EDIT, 1000, 0x50810080, 6, 123, 24, 13, "" },
    { C_STATIC, -1, 0x50020000, 41, 126, 9, 8, "%" },
    { C_BUTTON, 1005, 0x50010003, 60, 125, 132, 10, "&Relative to Original Size" },
    { C_RESIMAGE, 1033, 0x50000000, 12, 18, 66, 34, "" },
    { C_UPDOWN, 1006, 0x50000026, 29, 123, 10, 13, "" },
};
static const OD_DLG view_dlg = { "View", 0, 0, 212, 154, sizeof view_ctls / sizeof view_ctls[0], view_ctls, 0 };

/** The Link page (a linked object's third; W32OD on 3.1). */
static const OD_CTL link_ctls[] = {
    { C_BUTTON, -1, 0x50000007, 6, 6, 192, 51, " Linked To " },
    { C_STATIC, 1012, 0x50020000, 11, 19, 181, 18, "" },
    { C_BUTTON, 1015, 0x50010001, 12, 39, 66, 14, "&Change Source..." },
    { C_BUTTON, -1, 0x50000007, 6, 60, 85, 42, " Update " },
    { C_BUTTON, 1016, 0x50000009, 12, 74, 76, 10, "Automatically" },
    { C_BUTTON, 1017, 0x50010009, 12, 87, 76, 10, "Manually" },
    { C_BUTTON, -1, 0x50000007, 97, 60, 101, 42, " Last Update " },
    { C_STATIC, -1, 0x50020000, 102, 74, 22, 8, "Date:" },
    { C_STATIC, 1018, 0x50020000, 125, 74, 70, 8, "" },
    { C_STATIC, -1, 0x50020000, 102, 85, 21, 8, "Time:" },
    { C_STATIC, 1019, 0x50020000, 125, 85, 71, 8, "" },
    { C_BUTTON, 1006, 0x50010000, 15, 114, 50, 14, "&Open Source" },
    { C_BUTTON, 1007, 0x50010000, 76, 114, 50, 14, "&Update Now" },
    { C_BUTTON, 1008, 0x50010000, 135, 114, 50, 14, "&Break Link" },
};
static const OD_DLG link_dlg = { "Link", 0, 0, 212, 154, sizeof link_ctls / sizeof link_ctls[0], link_ctls, 0 };

static LPOLEUIOBJECTPROPSA op;          /**< the call's structure */
static CLSID cls;                       /**< the object's class (GetConvertInfo) */
static BOOL view_read;                  /**< GetViewInfo asked for the View page */

/**
 * @brief Frees a string the object-info interface gave (task memory).
 * @param p the string, or NULL
 */
static void free_task(LPSTR p)
{
    if (p)
        CoTaskMemFree(p);
}

/**
 * @brief A number with thousands separators ("12,345").
 * @param v the number
 * @param b receives it (16 bytes)
 */
static void with_commas(DWORD v, char *b)
{
    char t[16];
    int n = 0, i, k = 0;
    do {
        t[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    for (i = n - 1; i >= 0; i--) {
        b[k++] = t[i];
        if (i && i % 3 == 0)
            b[k++] = ',';
    }
    b[k] = 0;
}


/**
 * @brief The General page's procedure.
 * @return TRUE when handled
 */
static BOOL CALLBACK gen_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    (void)w, (void)l;
    if (m == WM_INITDIALOG) {
        IOleUIObjInfoA *oi = op->lpObjInfo;
        DWORD size = 0;
        LPSTR label = 0, type = 0, shrt = 0, loc = 0;
        CLSID conv;
        WORD fmt = 0;
        LPCLSID excl = 0;
        UINT nexcl = 0;
        char b[64], c[16];
        oi->lpVtbl->GetObjectInfo(oi, op->dwObject, &size, &label, &type, &shrt, &loc);
        /* (a link: no GetConvertInfo, Convert disabled; W32OD on 3.1) */
        if (!(op->dwFlags & OPF_OBJECTISLINK))
            oi->lpVtbl->GetConvertInfo(oi, op->dwObject, &cls, &fmt, &conv, &excl, &nexcl);
        if (excl)
            CoTaskMemFree(excl);
        SetDlgItemTextA(d, 1009, label ? label : "");
        SetDlgItemTextA(d, 1010, type ? type : "");
        SetDlgItemTextA(d, 1022, loc ? loc : "");
        /* "12.0KB (12,345 bytes)": a tenth of a KB, rounded down */
        with_commas(size, c);
        wsprintfA(b, "%lu.%luKB (%s bytes)", size / 1024, size % 1024 * 10 / 1024, (LPSTR)c);
        SetDlgItemTextA(d, 1011, b);
        free_task(label);
        free_task(type);
        free_task(shrt);
        free_task(loc);
        SendDlgItemMessageA(d, 1014, STM_SETICON, (WPARAM)od_hicon_of_class(&cls), 0);
        {
            /* (the static as its template made it, 18 by 20 units: 3.1's
               page keeps 32 by 33 where a dialog's icon static is 32 by 32;
               W32OD) */
            RECT r;
            SetRect(&r, 6, 9, 18, 20);
            MapDialogRect(d, &r);
            SetWindowPos(GetDlgItem(d, 1014), 0, 0, 0, r.right, r.bottom, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        /* Convert... when some other class can read the object's format
           (W32OD on 3.1: disabled for an object whose format none reads) */
        EnableWindow(GetDlgItem(d, 1013), !(op->dwFlags & (OPF_DISABLECONVERT | OPF_OBJECTISLINK)) &&
                     od_can_convert(&cls, fmt));
        return TRUE;
    }
    return FALSE;
}

/**
 * @brief The View page's appearance: the result picture and the Change
 *        Icon button for the chosen aspect.
 * @param d the page
 */
static void view_aspect(HWND d)
{
    BOOL icon = IsDlgButtonChecked(d, 1003);
    SendDlgItemMessageA(d, 1033, RIM_IMAGESET, icon ? RESULTIMAGE_EMBEDICON : RESULTIMAGE_EMBED, 0);
}

/**
 * @brief The View page's procedure.
 * @return TRUE when handled
 */
static BOOL CALLBACK view_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    LPOLEUIVIEWPROPSA vp = op->lpVP;
    switch (m) {
    case WM_INITDIALOG: {
        IOleUIObjInfoA *oi = op->lpObjInfo;
        HGLOBAL mp = 0;
        DWORD aspect = DVASPECT_CONTENT;
        int scale = 100;
        oi->lpVtbl->GetViewInfo(oi, op->dwObject, &mp, &aspect, &scale);
        view_read = TRUE;
        if (!mp)
            mp = od_icon_of_class(&cls, 0);
        mp = (HGLOBAL)SendDlgItemMessageA(d, 1021, IBXM_IMAGESET, (WPARAM)mp, 0);
        if (mp)
            OleUIMetafilePictIconFree(mp);
        CheckRadioButton(d, 1002, 1003, aspect == DVASPECT_ICON ? 1003 : 1002);
        SetDlgItemInt(d, 1000, scale, FALSE);
        /* (no buddy: 3.1's spin control stays where the template puts it,
           over the scale's right edge, the box keeping its width) */
        SendDlgItemMessageA(d, 1006, UDM_SETRANGE, 0,
                            MAKELONG(vp->nScaleMax > 0 ? vp->nScaleMax : 500, vp->nScaleMin > 0 ? vp->nScaleMin : 1));
        SendDlgItemMessageA(d, 1006, UDM_SETPOS, 0, MAKELONG(scale, 0));
        CheckDlgButton(d, 1005, (vp->dwFlags & VPF_SELECTRELATIVE) != 0);
        if (vp->dwFlags & VPF_DISABLERELATIVE)
            EnableWindow(GetDlgItem(d, 1005), FALSE);
        if (vp->dwFlags & VPF_DISABLESCALE) {
            EnableWindow(GetDlgItem(d, 1000), FALSE);
            EnableWindow(GetDlgItem(d, 1006), FALSE);
        }
        view_aspect(d);
        return TRUE;
    }
    case WM_VSCROLL:
        /* the spin control: its position into the scale box */
        if ((HWND)l == GetDlgItem(d, 1006)) {
            SetDlgItemInt(d, 1000, LOWORD(SendDlgItemMessageA(d, 1006, UDM_GETPOS, 0, 0)), FALSE);
            return TRUE;
        }
        break;
    case WM_COMMAND:
        if (LOWORD(w) == 1002 || LOWORD(w) == 1003) {
            view_aspect(d);
            return TRUE;
        }
        if (LOWORD(w) == 1001) {
            OLEUICHANGEICONA ci;
            ZeroMemory(&ci, sizeof ci);
            ci.cbStruct = sizeof ci;
            ci.hWndOwner = d;
            ci.dwFlags = CIF_SELECTCURRENT;
            ci.hMetaPict = (HGLOBAL)SendDlgItemMessageA(d, 1021, IBXM_IMAGEGET, 0, 0);
            ci.clsid = cls;
            if (OleUIChangeIconA(&ci) == OLEUI_OK) {
                HGLOBAL old = (HGLOBAL)SendDlgItemMessageA(d, 1021, IBXM_IMAGESET, (WPARAM)ci.hMetaPict, 0);
                if (old && old != ci.hMetaPict)
                    OleUIMetafilePictIconFree(old);
                CheckRadioButton(d, 1002, 1003, 1003);
                view_aspect(d);
            }
            return TRUE;
        }
        break;
    case WM_NOTIFY:
        if (((NMHDR *)l)->code == PSN_APPLY) {
            IOleUIObjInfoA *oi = op->lpObjInfo;
            BOOL icon = IsDlgButtonChecked(d, 1003), ok;
            int scale = (int)GetDlgItemInt(d, 1000, &ok, FALSE);
            HGLOBAL mp = icon ? (HGLOBAL)SendDlgItemMessageA(d, 1021, IBXM_IMAGEGET, 0, 0) : 0;
            oi->lpVtbl->SetViewInfo(oi, op->dwObject, mp, icon ? DVASPECT_ICON : DVASPECT_CONTENT,
                                    ok ? scale : 100, IsDlgButtonChecked(d, 1005) != 0);
            SetWindowLongA(d, DWL_MSGRESULT, PSNRET_NOERROR);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/**
 * @brief The Link page's source, update option and last update, as the
 *        link-info interface gives them (3.1's order: GetLastUpdate,
 *        GetLinkSource, GetLinkUpdateOptions).
 * @param d the page
 */
static void link_read(HWND d)
{
    IOleUILinkInfoA *li = op->lpLinkInfo;
    FILETIME ft, lt;
    SYSTEMTIME st;
    LPSTR disp = 0, full = 0, shrt = 0;
    ULONG lenfile = 0;
    BOOL sel = FALSE, sel2 = FALSE;
    DWORD upd = OLEUPDATE_ALWAYS;
    char b[64];
    ZeroMemory(&ft, sizeof ft);
    if (li->lpVtbl->GetLastUpdate(li, op->dwLink, &ft) == S_OK && (ft.dwLowDateTime || ft.dwHighDateTime) &&
        FileTimeToLocalFileTime(&ft, &lt) && FileTimeToSystemTime(&lt, &st)) {
        /* ("12/15/94", "12:34:56 PM": the short date, the time) */
        GetDateFormatA(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &st, NULL, b, sizeof b);
        SetDlgItemTextA(d, 1018, b);
        GetTimeFormatA(LOCALE_USER_DEFAULT, 0, &st, NULL, b, sizeof b);
        SetDlgItemTextA(d, 1019, b);
    } else {
        SetDlgItemTextA(d, 1018, "Unknown");      /* (UNVERIFIED 3.1's text for no update) */
        SetDlgItemTextA(d, 1019, "Unknown");
    }
    li->lpVtbl->GetLinkSource(li, op->dwLink, &disp, &lenfile, &full, &shrt, &sel, &sel2);
    SetDlgItemTextA(d, 1012, disp ? disp : "");
    free_task(disp);
    free_task(full);
    free_task(shrt);
    li->lpVtbl->GetLinkUpdateOptions(li, op->dwLink, &upd);
    CheckRadioButton(d, 1016, 1017, upd == OLEUPDATE_ONCALL ? 1017 : 1016);
}

/**
 * @brief The Link page's procedure: Change Source (OleUIChangeSource for
 *        the link), Automatically and Manually (SetLinkUpdateOptions at
 *        once, as Edit Links does), Update Now (UpdateLink, the last
 *        update read again), Open Source and Break Link (OpenLinkSource,
 *        CancelLink, then the sheet closed as by OK).
 * UNVERIFIED (not yet observed on 3.1): the buttons' effects, the texts
 * for a link never updated.
 * @return TRUE when handled
 */
static BOOL CALLBACK link_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    IOleUILinkInfoA *li = op->lpLinkInfo;
    (void)l;
    if (m == WM_INITDIALOG) {
        link_read(d);
        return TRUE;
    }
    if (m != WM_COMMAND || HIWORD(w) != BN_CLICKED)
        return FALSE;
    switch (LOWORD(w)) {
    case 1015: {
        OLEUICHANGESOURCEA cs;
        LPSTR disp = 0, full = 0, shrt = 0;
        ULONG lenfile = 0;
        BOOL sel = FALSE, sel2 = FALSE;
        li->lpVtbl->GetLinkSource(li, op->dwLink, &disp, &lenfile, &full, &shrt, &sel, &sel2);
        ZeroMemory(&cs, sizeof cs);
        cs.cbStruct = sizeof cs;
        cs.hWndOwner = GetParent(d);
        cs.lpOleUILinkContainer = (LPOLEUILINKCONTAINERA)li;
        cs.dwLink = op->dwLink;
        cs.lpszDisplayName = disp;
        cs.nFileLength = lenfile;
        if (OleUIChangeSourceA(&cs) == OLEUI_OK)
            link_read(d);
        else
            free_task(disp);
        free_task(full);
        free_task(shrt);
        return TRUE;
    }
    case 1016:
    case 1017:
        li->lpVtbl->SetLinkUpdateOptions(li, op->dwLink, LOWORD(w) == 1017 ? OLEUPDATE_ONCALL : OLEUPDATE_ALWAYS);
        return TRUE;
    case 1007:
        li->lpVtbl->UpdateLink(li, op->dwLink, TRUE, FALSE);
        link_read(d);
        return TRUE;
    case 1006:
    case 1008:
        if (LOWORD(w) == 1006)
            li->lpVtbl->OpenLinkSource(li, op->dwLink);
        else
            li->lpVtbl->CancelLink(li, op->dwLink);
        PostMessageA(GetParent(d), PSM_PRESSBUTTON, PSBTN_OK, 0);
        return TRUE;
    }
    return FALSE;
}

/**
 * @brief The Object Properties dialog (OLEDLG.OleUIObjectPropertiesA).
 * @param p the dialog's structure
 * @return OLEUI_OK, OLEUI_CANCEL, or an error
 */
UINT WINAPI OleUIObjectPropertiesA(LPOLEUIOBJECTPROPSA p)
{
    /* the pages packed PSP_SIZE1 apart, as the sheet steps through them
       by each one's dwSize (the structure here is today's, longer) */
    BYTE pgs[3 * PSP_SIZE1 + sizeof(PROPSHEETPAGEA)];
    PROPSHEETPAGEA *pg;
    LPPROPSHEETHEADERA h;
    HGLOBAL t[3] = { 0, 0, 0 };
    const void *ppsp0;
    IOleUIObjInfoA *oi;
    LPSTR shrt = 0;
    HGLOBAL mp = 0;
    DWORD aspect;
    int i, scale, r, n;
    if (!p)
        return OLEUI_ERR_STRUCTURENULL;
    if (p->cbStruct != sizeof *p)
        return 0x67;                    /* (W32OD on 3.1: 67h, not 66h) */
    if (!p->lpPS || !p->lpGP || !p->lpVP)
        return OPERR_SUBPROPNULL;
    if (p->lpGP->cbStruct != sizeof *p->lpGP || p->lpVP->cbStruct != sizeof *p->lpVP)
        return OPERR_SUBPROPINVALID;
    if (!p->lpObjInfo)
        return OPERR_OBJINFOINVALID;
    if ((p->dwFlags & OPF_OBJECTISLINK) && !p->lpLinkInfo)
        return OPERR_LINKINFOINVALID;
    op = p;
    oi = p->lpObjInfo;
    n = (p->dwFlags & OPF_OBJECTISLINK) ? 3 : 2;
    view_read = FALSE;
    ZeroMemory(&cls, sizeof cls);
    p->lpGP->lpOP = p;
    p->lpVP->lpOP = p;
    if (p->lpLP)
        p->lpLP->lpOP = p;
    /* (3.1's first calls, before the sheet: the short type, the view) */
    oi->lpVtbl->GetObjectInfo(oi, p->dwObject, 0, 0, 0, &shrt, 0);
    free_task(shrt);
    oi->lpVtbl->GetViewInfo(oi, p->dwObject, &mp, &aspect, &scale);
    if (mp)
        OleUIMetafilePictIconFree(mp);
    t[0] = od_template_(&gen_dlg, 0, 2);
    t[1] = od_template_(&view_dlg, 0, 2);
    if (n == 3)
        t[2] = od_template_(&link_dlg, 0, 2);
    if (!t[0] || !t[1] || (n == 3 && !t[2])) {
        for (i = 0; i < 3; i++)
            if (t[i])
                GlobalFree(t[i]);
        return OLEUI_ERR_GLOBALMEMALLOC;
    }
    ZeroMemory(pgs, sizeof pgs);
    for (i = 0; i < n; i++) {
        pg = (PROPSHEETPAGEA *)(pgs + i * PSP_SIZE1);
        pg->dwSize = PSP_SIZE1;
        pg->dwFlags = PSP_DLGINDIRECT;
        pg->hInstance = od_inst;
        pg->pResource = (LPCDLGTEMPLATE)GlobalLock(t[i]);
        pg->pfnDlgProc = i == 2 ? (DLGPROC)link_proc : i ? (DLGPROC)view_proc : (DLGPROC)gen_proc;
    }
    h = p->lpPS;
    ppsp0 = h->ppsp;
    h->dwFlags |= PSH_PROPSHEETPAGE;
    h->nPages = n;
    h->ppsp = (LPCPROPSHEETPAGEA)pgs;
    r = PropertySheetA(h);
    h->ppsp = ppsp0;
    for (i = 0; i < n; i++) {
        GlobalUnlock(t[i]);
        GlobalFree(t[i]);
    }
    if (r < 0)
        return OPERR_PROPERTYSHEET;
    return r > 0 ? OLEUI_OK : OLEUI_CANCEL;
}
