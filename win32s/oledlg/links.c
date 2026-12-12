/**
 * @file links.c
 * @brief w16's OLEDLG: Edit Links (OleUIEditLinksA). As 3.1's Win32s
 * shows it (W32OD, "Links"): the container's links (GetNextLink, then each
 * one's GetLinkSource and GetLinkUpdateOptions) in an owner-drawn list,
 * its rows the link's name, its short type and its update ("Automatic",
 * "Manual", or "Unavail" when its source is not available) under the
 * Type and Update headings, those the container marks selected selected;
 * under the list the first selected one's source and full type and its
 * update as Automatic or Manual; Cancel (the default), Update Now, Open
 * Source, Change Source and Break Link.
 */
#include "odi.h"

static const OD_CTL ctls[] = {
    { C_STATIC, 220, 0x50020000, 11, 11, 26, 8, "&Links:" },
    { C_STATIC, 221, 0x50020000, 137, 12, 20, 8, "Type" },
    { C_STATIC, 222, 0x50020000, 201, 12, 25, 8, "Update" },
    { C_LISTBOX, 206, 0x50810893, 11, 23, 237, 80, "" },
    { C_BUTTON, IDCANCEL, 0x50010001, 254, 11, 66, 14, "Cancel" },
    { C_BUTTON, 210, 0x50010000, 254, 32, 66, 14, "&Update Now" },
    { C_BUTTON, 211, 0x50030000, 254, 49, 66, 14, "&Open Source" },
    { C_BUTTON, 201, 0x50030000, 254, 66, 66, 14, "&Change Source..." },
    { C_BUTTON, 209, 0x50010000, 255, 88, 66, 14, "&Break Link" },
    { C_BUTTON, 99, 0x48010000, 255, 136, 66, 14, "&Help" },
    { C_BUTTON, 202, 0x50030009, 61, 138, 65, 10, "&Automatic" },
    { C_BUTTON, 212, 0x50000009, 130, 138, 39, 10, "&Manual" },
    { C_STATIC, -1, 0x50020000, 9, 113, 30, 8, "Source:" },
    { C_STATIC, -1, 0x50020000, 9, 125, 20, 8, "Type:" },
    { C_STATIC, -1, 0x50020000, 9, 139, 32, 8, "Update:" },
    { C_STATIC, 216, 0x50020080, 45, 113, 195, 8, "" },
    { C_STATIC, 217, 0x50020080, 45, 125, 195, 8, "" },
};
static const OD_DLG dlg = { "Links", 10, 25, 326, 158, sizeof ctls / sizeof ctls[0], ctls };

typedef struct {
    DWORD link;
    char *disp, *full, *shrt;
    ULONG lenfile;
    BOOL avail;
    DWORD upd;
} LINK;

static OLEUIEDITLINKSA *el;
static LPOLEUILINKCONTAINERA lc;
static int changed;

/**
 * @brief Frees a string the container gave (the task allocator's).
 * @param p the string, or NULL
 */
static void free_task(char *p)
{
    if (p)
        CoTaskMemFree(p);
}

/**
 * @brief A list row's link.
 * @param d the dialog
 * @param i the row
 * @return its LINK
 */
static LINK *item(HWND d, int i)
{
    return (LINK *)SendDlgItemMessageA(d, 206, LB_GETITEMDATA, i, 0);
}

/**
 * @brief A link's source, types and update read again from the container.
 * @param k the link
 */
static void read_link(LINK *k)
{
    BOOL sel = FALSE;
    free_task(k->disp);
    free_task(k->full);
    free_task(k->shrt);
    k->disp = k->full = k->shrt = 0;
    lc->lpVtbl->GetLinkSource(lc, k->link, &k->disp, &k->lenfile, &k->full, &k->shrt, &k->avail, &sel);
    lc->lpVtbl->GetLinkUpdateOptions(lc, k->link, &k->upd);
}

/**
 * @brief The container's links listed, those it marks selected selected.
 * @param d the dialog
 */
static void fill(HWND d)
{
    DWORD l = 0;
    while ((l = lc->lpVtbl->GetNextLink(lc, l)) != 0) {
        LINK *k = (LINK *)LocalAlloc(LPTR, sizeof *k);
        BOOL sel = FALSE;
        int i;
        if (!k)
            break;
        k->link = l;
        lc->lpVtbl->GetLinkSource(lc, l, &k->disp, &k->lenfile, &k->full, &k->shrt, &k->avail, &sel);
        lc->lpVtbl->GetLinkUpdateOptions(lc, l, &k->upd);
        i = (int)SendDlgItemMessageA(d, 206, LB_ADDSTRING, 0, (LPARAM)k);
        if (sel)
            SendDlgItemMessageA(d, 206, LB_SETSEL, TRUE, i);
    }
}

/**
 * @brief The first selected row.
 * @param d the dialog
 * @return its index, or -1
 */
static int first_sel(HWND d)
{
    int n = (int)SendDlgItemMessageA(d, 206, LB_GETCOUNT, 0, 0), i;
    for (i = 0; i < n; i++)
        if (SendDlgItemMessageA(d, 206, LB_GETSEL, i, 0) > 0)
            return i;
    return -1;
}

/**
 * @brief The source, type and update shown for the first selected link; the buttons enabled with one.
 * @param d the dialog
 */
static void details(HWND d)
{
    int i = first_sel(d);
    LINK *k = i >= 0 ? item(d, i) : 0;
    SetDlgItemTextA(d, 216, k && k->disp ? k->disp : "");
    SetDlgItemTextA(d, 217, k && k->full ? k->full : "");
    CheckRadioButton(d, 202, 212, !k ? 0 : k->upd == OLEUPDATE_ONCALL ? 212 : 202);
    EnableWindow(GetDlgItem(d, 210), k != 0);
    EnableWindow(GetDlgItem(d, 211), k != 0);
    EnableWindow(GetDlgItem(d, 201), k != 0);
    EnableWindow(GetDlgItem(d, 209), k != 0);
    EnableWindow(GetDlgItem(d, 202), k != 0);
    EnableWindow(GetDlgItem(d, 212), k != 0);
}

/**
 * @brief a row: the name, the short type under Type, the update under Update
 */
static void draw(HWND d, DRAWITEMSTRUCT *di)
{
    LINK *k = (LINK *)di->itemData;
    RECT r = di->rcItem, c;
    POINT p;
    int sel = (di->itemState & ODS_SELECTED) != 0, typex, updx;
    if (di->itemID == (UINT)-1 || !k)
        return;
    FillRect(di->hDC, &r, GetSysColorBrush(sel ? COLOR_HIGHLIGHT : COLOR_WINDOW));
    SetBkMode(di->hDC, TRANSPARENT);
    SetTextColor(di->hDC, GetSysColor(sel ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
    /* the columns where the headings stand (in the list's coordinates) */
    GetWindowRect(GetDlgItem(d, 221), &c);
    p.x = c.left;
    p.y = 0;
    ScreenToClient(di->hwndItem, &p);
    typex = p.x;
    GetWindowRect(GetDlgItem(d, 222), &c);
    p.x = c.left;
    p.y = 0;
    ScreenToClient(di->hwndItem, &p);
    updx = p.x;
    c = r;
    c.left += 2;
    c.right = typex - 2;
    DrawTextA(di->hDC, k->disp ? k->disp : "", -1, &c, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_LEFT);
    c.left = typex;
    c.right = updx - 2;
    DrawTextA(di->hDC, k->shrt ? k->shrt : "", -1, &c, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_LEFT);
    c.left = updx;
    c.right = r.right;
    DrawTextA(di->hDC, !k->avail ? "Unavail" : k->upd == OLEUPDATE_ONCALL ? "Manual" : "Automatic", -1, &c,
              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_LEFT);
    if (di->itemState & ODS_FOCUS)
        DrawFocusRect(di->hDC, &r);
}

/**
 * @brief An action done to each selected link (Update Now, Open Source, Break Link, Automatic, Manual).
 * @param d the dialog
 * @param what the button's ID
 */
static void each_sel(HWND d, int what)
{
    int n = (int)SendDlgItemMessageA(d, 206, LB_GETCOUNT, 0, 0), i;
    for (i = n - 1; i >= 0; i--) {
        LINK *k;
        if (SendDlgItemMessageA(d, 206, LB_GETSEL, i, 0) <= 0)
            continue;
        k = item(d, i);
        switch (what) {
        case 210:
            lc->lpVtbl->UpdateLink(lc, k->link, TRUE, FALSE);
            read_link(k);
            break;
        case 211:
            lc->lpVtbl->OpenLinkSource(lc, k->link);
            break;
        case 209:
            lc->lpVtbl->CancelLink(lc, k->link);
            SendDlgItemMessageA(d, 206, LB_DELETESTRING, i, 0);
            break;
        case 202:
        case 212:
            lc->lpVtbl->SetLinkUpdateOptions(lc, k->link, what == 212 ? OLEUPDATE_ONCALL : OLEUPDATE_ALWAYS);
            read_link(k);
            break;
        }
    }
    changed = 1;
    SetDlgItemTextA(d, IDCANCEL, "Close");
    InvalidateRect(GetDlgItem(d, 206), NULL, TRUE);
    details(d);
}

/**
 * @brief The Change Source dialog for the first selected link.
 * @param d the dialog
 */
static void change_source(HWND d)
{
    int i = first_sel(d);
    OLEUICHANGESOURCEA cs;
    LINK *k;
    if (i < 0)
        return;
    k = item(d, i);
    ZeroMemory(&cs, sizeof cs);
    cs.cbStruct = sizeof cs;
    cs.hWndOwner = d;
    cs.lpOleUILinkContainer = lc;
    cs.dwLink = k->link;
    cs.lpszDisplayName = k->disp;
    cs.nFileLength = k->lenfile;
    if (OleUIChangeSourceA(&cs) == OLEUI_OK) {
        read_link(k);
        changed = 1;
        SetDlgItemTextA(d, IDCANCEL, "Close");
        InvalidateRect(GetDlgItem(d, 206), NULL, TRUE);
        details(d);
    }
}

/**
 * @brief Edit Links' dialog procedure.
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
        static const int plain[] = { 216, 217, 0 };
        od_plain_font(d, plain);
        changed = 0;
        fill(d);
        ShowWindow(GetDlgItem(d, 99), (el->dwFlags & ELF_SHOWHELP) ? SW_SHOWNA : SW_HIDE);
        details(d);
        SetFocus(GetDlgItem(d, 206));
        return FALSE;
    }
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *mi = (MEASUREITEMSTRUCT *)l;
        TEXTMETRICA tm;
        HDC dc = GetDC(d);
        HFONT o = (HFONT)SelectObject(dc, (HFONT)SendMessageA(d, WM_GETFONT, 0, 0));
        GetTextMetricsA(dc, &tm);
        SelectObject(dc, o);
        ReleaseDC(d, dc);
        mi->itemHeight = tm.tmHeight;
        return TRUE;
    }
    case WM_DRAWITEM:
        draw(d, (DRAWITEMSTRUCT *)l);
        return TRUE;
    case WM_COMPAREITEM: {
        COMPAREITEMSTRUCT *ci = (COMPAREITEMSTRUCT *)l;
        LINK *a = (LINK *)ci->itemData1, *b = (LINK *)ci->itemData2;
        return lstrcmpiA(a && a->disp ? a->disp : "", b && b->disp ? b->disp : "");
    }
    case WM_DELETEITEM: {
        LINK *k = (LINK *)((DELETEITEMSTRUCT *)l)->itemData;
        if (k) {
            free_task(k->disp);
            free_task(k->full);
            free_task(k->shrt);
            LocalFree(k);
        }
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDOK:
        case IDCANCEL:
            EndDialog(d, changed ? OLEUI_OK : OLEUI_CANCEL);
            return TRUE;
        case 206:
            if (HIWORD(w) == LBN_SELCHANGE)
                details(d);
            return TRUE;
        case 210:
        case 211:
        case 209:
            each_sel(d, LOWORD(w));
            return TRUE;
        case 202:
        case 212:
            CheckRadioButton(d, 202, 212, LOWORD(w));
            each_sel(d, LOWORD(w));
            return TRUE;
        case 201:
            change_source(d);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/**
 * @brief Edit Links: a container's links updated, opened, changed or broken.
 * @param p the dialog's structure
 * @return OLEUI_OK after a change, else OLEUI_CANCEL; or an error
 */
UINT WINAPI OleUIEditLinksA(LPOLEUIEDITLINKSA p)
{
    UINT r = od_check(p, sizeof *p);
    INT_PTR k;
    if (r != OLEUI_SUCCESS)
        return r;
    if (!p->lpOleUILinkContainer)
        return OLEUI_ELERR_LINKCNTRNULL;
    el = p;
    lc = p->lpOleUILinkContainer;
    k = od_run(&dlg, (const OLEUISTD *)p, proc, 0);
    return k < 0 ? OLEUI_ERR_DIALOGFAILURE : (UINT)k;
}
