/**
 * @file custom.c
 * @brief COMMCTRL.DLL: the Customize Toolbar box.
 *
 * Observed (CCP.EXE, obs CC2; File Manager, obs WW2). On the way in the
 * parent hears TBN_BEGINADJUST, is asked TBN_QUERYINSERT for the place at
 * the end (0: the box does not come) and TBN_QUERYDELETE for each button,
 * then TBN_ADJUSTINFO with 0, 1, 2... until it answers 0: a global memory
 * handle each, a TBBUTTON with the button's name after it, which stays the
 * program's (WfW's File Manager gives the same one each time). Buttons not on the bar are listed on the left under
 * "Separator", the bar's own on the right by the names their commands got,
 * with one more "Separator", grey, for the end, selected first. TBN_RESET:
 * the program puts its first buttons back itself. At the end TBN_ENDADJUST
 * and TBN_TOOLBARCHANGE (the toolbar's window as the item). Each change
 * shows on the bar at once; the entries are drawn 24 high, the button a
 * pixel in, its name after it; the selected line of the list without the
 * focus has only a frame.
 */
#include "cc.h"

/* an entry of either list */
typedef struct {
    TBBUTTON b;
    BOOL fixed;                         /* TBN_QUERYDELETE said no */
    BOOL end;                           /* the grey one at the end */
    char name[80];
} ENTRY, FAR *LPENTRY;

static LPTB cur;                        /* the toolbar (one box at a time) */

static LPENTRY entry(HWND lb, int i)
{
    LRESULT v = SendMessage(lb, LB_GETITEMDATA, i, 0);
    return v == LB_ERR ? NULL : (LPENTRY)v;
}

static void add(HWND lb, int at, const TBBUTTON FAR *b, LPCSTR name, BOOL fixed, BOOL end)
{
    LPENTRY e;
    if (!cc_alloc(sizeof *e, (LPVOID FAR *)&e))
        return;
    e->b = *b;
    e->fixed = fixed;
    e->end = end;
    if (name)
        lstrcpyn(e->name, name, sizeof e->name);
    if (b->fsStyle & TBSTYLE_SEP)
        LoadString(cc_inst, IDS_SEPARATOR, e->name, sizeof e->name);
    /* (LBS_HASSTRINGS lists with empty strings, as the original's) */
    at = (int)SendMessage(lb, LB_INSERTSTRING, at, (LPARAM)(LPSTR)"");
    if (at < 0)
        cc_free(e);
    else
        SendMessage(lb, LB_SETITEMDATA, at, (LPARAM)e);
}

/** @brief Both lists from the toolbar and the program. */
static void fill(HWND dlg)
{
    HWND av = GetDlgItem(dlg, IDC_AVAILABLE), tb = GetDlgItem(dlg, IDC_CURRENT);
    TBBUTTON sep, b;
    LPTBBUTTON p;
    int i, k, wide = 0;
    HDC dc = GetDC(dlg);
    HFONT of = SelectObject(dc, (HFONT)SendMessage(dlg, WM_GETFONT, 0, 0));
    SendMessage(av, WM_SETREDRAW, FALSE, 0);
    SendMessage(tb, WM_SETREDRAW, FALSE, 0);
    SendMessage(av, LB_RESETCONTENT, 0, 0);
    SendMessage(tb, LB_RESETCONTENT, 0, 0);
    sep.iBitmap = 8;
    sep.idCommand = 0;
    sep.fsState = TBSTATE_ENABLED;
    sep.fsStyle = TBSTYLE_SEP;
    sep.iString = -1;
    add(av, -1, &sep, NULL, FALSE, FALSE);
    for (i = 0; i < cur->n; i++) {
        BOOL can = tb_notify(cur, i, TBN_QUERYDELETE) != 0;
        p = tb_lock(cur);
        b = p[i];
        tb_unlock(cur);
        add(tb, -1, &b, NULL, !can, FALSE);
    }
    add(tb, -1, &sep, NULL, TRUE, TRUE);
    for (k = 0;; k++) {
        HGLOBAL g = LOWORD(tb_notify(cur, k, TBN_ADJUSTINFO));
        LPTBBUTTON q;
        LPSTR name;
        int w;
        if (!g || !(q = (LPTBBUTTON)GlobalLock(g)))
            break;
        name = (LPSTR)(q + 1);
        w = LOWORD(GetTextExtent(dc, name, lstrlen(name)));
        if (w > wide)
            wide = w;
        for (i = 0; i < cur->n; i++) {
            LPENTRY e = entry(tb, i);
            if (e && !(e->b.fsStyle & TBSTYLE_SEP) && e->b.idCommand == q->idCommand) {
                lstrcpyn(e->name, name, sizeof e->name);
                break;
            }
        }
        if (i == cur->n && !(q->fsStyle & TBSTYLE_SEP))
            add(av, -1, q, name, FALSE, FALSE);
        GlobalUnlock(g);                /* (the program's: it may give the same again) */
    }
    SelectObject(dc, of);
    ReleaseDC(dlg, dc);
    SendMessage(av, LB_SETHORIZONTALEXTENT, wide + 2 * TB_CX, 0);
    SendMessage(tb, LB_SETHORIZONTALEXTENT, wide + 2 * TB_CX, 0);
    SendMessage(av, WM_SETREDRAW, TRUE, 0);
    SendMessage(tb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(av, NULL, TRUE);
    InvalidateRect(tb, NULL, TRUE);
}

/** @brief Which buttons the selection allows. */
static void enable(HWND dlg)
{
    HWND av = GetDlgItem(dlg, IDC_AVAILABLE), tb = GetDlgItem(dlg, IDC_CURRENT), f = GetFocus();
    int i = (int)SendMessage(tb, LB_GETCURSEL, 0, 0), n = cur->n;
    LPENTRY e = i >= 0 ? entry(tb, i) : NULL;
    BOOL on = e && !e->end && !e->fixed;
    static const int ids[4] = { IDC_REMOVE, IDC_MOVEUP, IDC_MOVEDOWN, IDOK };
    BOOL st[4];
    int k;
    st[0] = on;
    st[1] = on && i > 0 && tb_notify(cur, i - 1, TBN_QUERYINSERT);
    st[2] = on && i < n - 1 && tb_notify(cur, i + 1, TBN_QUERYINSERT);
    st[3] = SendMessage(av, LB_GETCURSEL, 0, 0) >= 0 && i >= 0 && tb_notify(cur, i, TBN_QUERYINSERT);
    for (k = 0; k < 4; k++) {
        HWND c = GetDlgItem(dlg, ids[k]);
        /* the focus leaves a button that goes grey */
        if (!st[k] && f == c)
            SendMessage(dlg, WM_NEXTDLGCTL, (WPARAM)tb, 1);
        EnableWindow(c, st[k]);
    }
}

/** @brief Moves button i of the bar (list and toolbar) by d places. */
static void move(HWND dlg, int d)
{
    HWND tb = GetDlgItem(dlg, IDC_CURRENT);
    int i = (int)SendMessage(tb, LB_GETCURSEL, 0, 0);
    LPENTRY e = entry(tb, i);
    ENTRY copy;
    if (!e || e->end || i + d < 0 || i + d >= cur->n)
        return;
    copy = *e;
    SendMessage(tb, LB_DELETESTRING, i, 0);
    add(tb, i + d, &copy.b, copy.name, copy.fixed, FALSE);
    SendMessage(tb, LB_SETCURSEL, i + d, 0);
    tb_delete(cur, i);
    tb_insert(cur, i + d, &copy.b);
}

/** @brief The left list's button put before the right list's selection. */
static void put(HWND dlg)
{
    HWND av = GetDlgItem(dlg, IDC_AVAILABLE), tb = GetDlgItem(dlg, IDC_CURRENT);
    int a = (int)SendMessage(av, LB_GETCURSEL, 0, 0), i = (int)SendMessage(tb, LB_GETCURSEL, 0, 0);
    LPENTRY e = entry(av, a);
    ENTRY copy;
    if (!e || i < 0 || !tb_notify(cur, i, TBN_QUERYINSERT))
        return;
    copy = *e;
    tb_insert(cur, i, &copy.b);
    add(tb, i, &copy.b, copy.name, FALSE, FALSE);
    SendMessage(tb, LB_SETCURSEL, i + 1, 0);
    if (!(copy.b.fsStyle & TBSTYLE_SEP)) {
        SendMessage(av, LB_DELETESTRING, a, 0);
        SendMessage(av, LB_SETCURSEL, min(a, (int)SendMessage(av, LB_GETCOUNT, 0, 0) - 1), 0);
    }
}

static void take(HWND dlg)
{
    HWND av = GetDlgItem(dlg, IDC_AVAILABLE), tb = GetDlgItem(dlg, IDC_CURRENT);
    int i = (int)SendMessage(tb, LB_GETCURSEL, 0, 0);
    LPENTRY e = entry(tb, i);
    ENTRY copy;
    if (!e || e->end || e->fixed)
        return;
    copy = *e;
    tb_delete(cur, i);
    SendMessage(tb, LB_DELETESTRING, i, 0);
    SendMessage(tb, LB_SETCURSEL, i, 0);
    if (!(copy.b.fsStyle & TBSTYLE_SEP))
        add(av, -1, &copy.b, copy.name, FALSE, FALSE);
}

static void draw(HWND dlg, const DRAWITEMSTRUCT FAR *d)
{
    LPENTRY e;
    RECT r = d->rcItem;
    TEXTMETRIC tm;
    BOOL sel = (d->itemState & ODS_SELECTED) != 0, foc = sel && GetFocus() == d->hwndItem;
    COLORREF ot, ob;
    HBRUSH b;
    if ((int)d->itemID < 0 || !(e = (LPENTRY)d->itemData))
        return;
    (void)dlg;
    ot = SetTextColor(d->hDC, GetSysColor(e->end ? COLOR_BTNFACE :
                                          foc ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
    ob = SetBkColor(d->hDC, GetSysColor(foc ? COLOR_HIGHLIGHT : COLOR_WINDOW));
    GetTextMetrics(d->hDC, &tm);
    ExtTextOut(d->hDC, r.left + TB_CX + 2, r.top + (r.bottom - r.top - tm.tmHeight) / 2, ETO_OPAQUE | ETO_CLIPPED,
               &r, e->name, lstrlen(e->name), NULL);
    if (!(e->b.fsStyle & TBSTYLE_SEP)) {
        TBBUTTON one = e->b;
        one.fsState &= ~(TBSTATE_CHECKED | TBSTATE_PRESSED);
        if (!(one.fsState & TBSTATE_HIDDEN))
            one.fsState |= TBSTATE_ENABLED;
        tb_draw_button(cur, d->hDC, r.left + 1, r.top + 1, &one);
    }
    if (foc) {
        SetTextColor(d->hDC, GetSysColor(COLOR_WINDOWTEXT));
        SetBkColor(d->hDC, GetSysColor(COLOR_WINDOW));
        DrawFocusRect(d->hDC, &r);
    } else if (sel) {
        b = CreateSolidBrush(GetSysColor(COLOR_HIGHLIGHT));
        FrameRect(d->hDC, &r, b);
        DeleteObject(b);
    }
    SetTextColor(d->hDC, ot);
    SetBkColor(d->hDC, ob);
}

BOOL CCAPI CustomizeDlgProc(HWND dlg, UINT m, WPARAM w, LPARAM l)
{
    HWND lb;
    switch (m) {
    case WM_INITDIALOG:
        fill(dlg);
        SendDlgItemMessage(dlg, IDC_AVAILABLE, LB_SETCURSEL, 0, 0);
        SendDlgItemMessage(dlg, IDC_CURRENT, LB_SETCURSEL, cur->n, 0);
        lb = GetDlgItem(dlg, IDC_CURRENT);
        SetFocus(lb);
        enable(dlg);
        return FALSE;
    case WM_MEASUREITEM:
        ((MEASUREITEMSTRUCT FAR *)l)->itemHeight = TB_CY + 2;
        return TRUE;
    case WM_DELETEITEM:
        cc_free((LPVOID)((DELETEITEMSTRUCT FAR *)l)->itemData);
        return TRUE;
    case WM_DRAWITEM:
        draw(dlg, (DRAWITEMSTRUCT FAR *)l);
        return TRUE;
    case WM_COMMAND:
        switch (w) {
        case IDC_AVAILABLE:
        case IDC_CURRENT:
            switch (HIWORD(l)) {
            case LBN_SELCHANGE:
                enable(dlg);
                break;
            case LBN_DBLCLK:
                if (w == IDC_AVAILABLE)
                    put(dlg);
                else
                    take(dlg);
                enable(dlg);
                break;
            case LBN_SETFOCUS:
            case LBN_KILLFOCUS: {
                RECT r;
                int i = (int)SendMessage((HWND)LOWORD(l), LB_GETCURSEL, 0, 0);
                if (i >= 0 && SendMessage((HWND)LOWORD(l), LB_GETITEMRECT, i, (LPARAM)(LPRECT)&r) != LB_ERR)
                    InvalidateRect((HWND)LOWORD(l), &r, FALSE);
                break;
            }
            }
            break;
        case IDOK:
            put(dlg);
            enable(dlg);
            break;
        case IDC_REMOVE:
            take(dlg);
            enable(dlg);
            break;
        case IDC_MOVEUP:
            move(dlg, -1);
            enable(dlg);
            break;
        case IDC_MOVEDOWN:
            move(dlg, 1);
            enable(dlg);
            break;
        case IDC_APPHELP:
            tb_notify(cur, (int)dlg, TBN_CUSTHELP);
            break;
        case IDC_RESET:
            tb_notify(cur, 0, TBN_RESET);
            tb_notify(cur, 0, TBN_QUERYINSERT);
            fill(dlg);
            SendDlgItemMessage(dlg, IDC_AVAILABLE, LB_SETCURSEL, 0, 0);
            SendDlgItemMessage(dlg, IDC_CURRENT, LB_SETCURSEL, 0, 0);
            enable(dlg);
            break;
        case IDCANCEL:
            EndDialog(dlg, TRUE);
            break;
        }
        return TRUE;
    }
    return FALSE;
}

void tb_customize(LPTB t)
{
    HWND par = GetParent(t->hwnd);
    if (cur)
        return;
    cur = t;
    tb_notify(t, 0, TBN_BEGINADJUST);
    if (tb_notify(t, t->n, TBN_QUERYINSERT))
        DialogBox(cc_inst, MAKEINTRESOURCE(DLG_CUSTOMIZE), par, (DLGPROC)CustomizeDlgProc);
    tb_notify(t, 0, TBN_ENDADJUST);
    cur = NULL;
    tb_notify(t, (int)t->hwnd, TBN_TOOLBARCHANGE);
}
