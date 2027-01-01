/**
 * @file dialogs.c
 * @brief w16 Object Packager's dialogs: Label, Command Line, Insert Icon,
 *        Links, and the one for a document that cannot be updated yet.
 */
#include "packager.h"

static int dialog(int id, DLGPROC f)
{
    FARPROC p = MakeProcInstance((FARPROC)f, inst);
    int r = DialogBox(inst, MAKEINTRESOURCE(id), frame, (DLGPROC)p);
    FreeProcInstance(p);
    return r;
}

/* ---- one line of text: a label or a command ---- */

static char typed[TEXTMAX];
static UINT edit_id, edit_max;

BOOL CALLBACK _export TextDlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg == WM_INITDIALOG) {
        SendDlgItemMessage(d, edit_id, EM_LIMITTEXT, edit_max - 1, 0);
        SetDlgItemText(d, edit_id, typed);
        return TRUE;
    }
    if (msg != WM_COMMAND || (wp != IDOK && wp != IDCANCEL))
        return FALSE;
    if (wp == IDOK)
        GetDlgItemText(d, edit_id, typed, edit_max);
    EndDialog(d, wp == IDOK);
    return TRUE;
}

/** @brief Edit, Label. @return TRUE when it was changed */
BOOL dlg_label(void)
{
    static THING t;
    PANE *p = &panes[APPEAR];
    lstrcpy(typed, p->now.label);
    edit_id = IDC_EDIT;
    edit_max = 40;
    if (!dialog(IDD_LABEL, TextDlgProc) || !lstrcmp(typed, p->now.label))
        return FALSE;
    icon_of(&t, p->now.text, p->now.index, typed);
    set_thing(APPEAR, &t);
    return TRUE;
}

/** @brief Edit, Command Line. 3.1 keeps 79 characters of what was typed;
 *  here all of it. */
BOOL dlg_command(void)
{
    static THING t;
    THING *now = &panes[CONTENT].now;
    lstrcpy(typed, now->kind == CMDLINE ? now->text : "");
    edit_id = IDC_COMMAND;
    edit_max = TEXTMAX;
    if (!dialog(IDD_COMMAND, TextDlgProc))
        return FALSE;
    _fmemset(&t, 0, sizeof t);
    t.kind = CMDLINE;
    lstrcpy(t.text, typed);
    set_thing(CONTENT, &t);
    return TRUE;
}

/* ---- Insert Icon ---- */

static char iconfile[128], shownfile[128];
static WORD iconnum;

/** @brief The icons of the file named in the box put into the list. */
static BOOL fill_icons(HWND d)
{
    HWND list = GetDlgItem(d, IDC_ICONS);
    HCURSOR was = SetCursor(LoadCursor(NULL, IDC_WAIT));
    UINT n, i;
    GetDlgItemText(d, IDC_FILE, iconfile, sizeof iconfile);
    n = iconfile[0] ? (UINT)ExtractIcon(inst, iconfile, (UINT)-1) : 0;
    SendMessage(list, WM_SETREDRAW, FALSE, 0);
    SendMessage(list, LB_RESETCONTENT, 0, 0);
    for (i = 0; i < n; i++) {
        HICON h = ExtractIcon(inst, iconfile, i);
        if ((UINT)h > 1)
            SendMessage(list, LB_ADDSTRING, 0, (LPARAM)(DWORD)(UINT)h);
    }
    SendMessage(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, NULL, TRUE);
    SetCursor(was);
    lstrcpy(shownfile, iconfile);
    if (!n) {
        char title[40];
        lstrcpy(title, str(IDS_CHANGEICON));
        MessageBox(d, str(IDS_NOICONS), title, MB_OK | MB_ICONEXCLAMATION | MB_TASKMODAL);
        SetFocus(GetDlgItem(d, IDC_FILE));
        return FALSE;
    }
    if (SendMessage(list, LB_SETCURSEL, iconnum, 0) == LB_ERR)
        SendMessage(list, LB_SETCURSEL, 0, 0);
    return TRUE;
}

/** @brief The list one row of icons high, the dialog that much smaller. */
static void fit_icons(HWND d)
{
    HWND list = GetDlgItem(d, IDC_ICONS);
    RECT r, w;
    int want = GetSystemMetrics(SM_CYHSCROLL) + GetSystemMetrics(SM_CYICON) +
               GetSystemMetrics(SM_CYBORDER) + 4;
    SendMessage(list, LB_SETCOLUMNWIDTH, GetSystemMetrics(SM_CXICON) + 12, 0);
    GetWindowRect(list, &r);
    GetWindowRect(d, &w);
    SetWindowPos(list, 0, 0, 0, r.right - r.left, want, SWP_NOMOVE | SWP_NOZORDER);
    SetWindowPos(d, 0, 0, 0, w.right - w.left, w.bottom - w.top - (r.bottom - r.top - want),
                 SWP_NOMOVE | SWP_NOZORDER);
}

static void draw_icon(LPDRAWITEMSTRUCT di)
{
    HBRUSH b;
    RECT r;
    if (di->itemID == (UINT)-1)
        return;
    b = CreateSolidBrush(GetSysColor(di->itemState & ODS_SELECTED ? COLOR_HIGHLIGHT : COLOR_WINDOW));
    /* (the icon and two pixels round it, in the middle of its column) */
    r.left = (di->rcItem.left + di->rcItem.right - GetSystemMetrics(SM_CXICON)) / 2 - 2;
    r.right = r.left + GetSystemMetrics(SM_CXICON) + 4;
    r.top = di->rcItem.top;
    r.bottom = r.top + GetSystemMetrics(SM_CYICON) + 4;
    FillRect(di->hDC, &r, b);
    DeleteObject(b);
    DrawIcon(di->hDC, r.left + 2, r.top + 2, (HICON)(UINT)di->itemData);
}

/** @brief The Browse button: an open-file box for files with icons. */
static void browse(HWND d)
{
    static char path[128], filter[160], title[40];
    OPENFILENAME o;
    char c;
    int i, n;
    path[0] = 0;
    n = LoadString(inst, IDS_BROWSEF, filter, sizeof filter - 1);
    c = filter[n - 1];
    for (i = 0; i < n; i++)
        if (filter[i] == c)
            filter[i] = 0;
    filter[n] = 0;
    lstrcpy(title, str(IDS_BROWSE));
    _fmemset(&o, 0, sizeof o);
    o.lStructSize = sizeof o;
    o.hwndOwner = d;
    o.lpstrFilter = filter;
    o.nFilterIndex = 1;
    o.lpstrFile = path;
    o.nMaxFile = sizeof path;
    o.lpstrTitle = title;
    o.lpstrDefExt = "ico";
    o.Flags = OFN_HIDEREADONLY;
    if (GetOpenFileName(&o)) {
        OemToAnsi(path, path);
        SetDlgItemText(d, IDC_FILE, path);
        fill_icons(d);
    }
}

BOOL CALLBACK _export IconDlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_INITDIALOG:
        SendDlgItemMessage(d, IDC_FILE, EM_LIMITTEXT, sizeof iconfile - 1, 0);
        SetDlgItemText(d, IDC_FILE, iconfile);
        fit_icons(d);
        fill_icons(d);
        return TRUE;
    case WM_MEASUREITEM:
        ((LPMEASUREITEMSTRUCT)lp)->itemHeight = GetSystemMetrics(SM_CYICON) + 4;
        return TRUE;
    case WM_DRAWITEM:
        draw_icon((LPDRAWITEMSTRUCT)lp);
        return TRUE;
    case WM_DELETEITEM:
        DestroyIcon((HICON)(UINT)((LPDELETEITEMSTRUCT)lp)->itemData);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_BROWSE:
            browse(d);
            return TRUE;
        case IDC_ICONS:
            if (HIWORD(lp) != LBN_DBLCLK)
                return TRUE;
            /* fall through */
        case IDOK:
            /* another file named: its icons first, the box stays */
            GetDlgItemText(d, IDC_FILE, iconfile, sizeof iconfile);
            if (lstrcmpi(iconfile, shownfile) || !SendDlgItemMessage(d, IDC_ICONS, LB_GETCOUNT, 0, 0)) {
                iconnum = 0;
                fill_icons(d);
                return TRUE;
            }
            iconnum = (WORD)SendDlgItemMessage(d, IDC_ICONS, LB_GETCURSEL, 0, 0);
            EndDialog(d, TRUE);
            return TRUE;
        case IDCANCEL:
            EndDialog(d, FALSE);
            return TRUE;
        }
    }
    return FALSE;
}

/** @brief Insert Icon: the appearance is an icon of a file. */
BOOL dlg_icon(void)
{
    static THING t;
    THING *now = &panes[APPEAR].now;
    BOOL had = now->kind == ICONPIC;
    lstrcpyn(iconfile, had ? now->text : "PROGMAN.EXE", sizeof iconfile);
    iconnum = had ? now->index : 0;
    if (!dialog(IDD_ICON, IconDlgProc))
        return FALSE;
    icon_of(&t, iconfile, iconnum, had ? now->label : "");
    set_thing(APPEAR, &t);
    return TRUE;
}

/* ---- Links ---- */

static int linkpane;

static void show_link(HWND d)
{
    THING *t = &panes[linkpane].now;
    char cls[64], name[64], line[260], how[24];
    LPCSTR p;
    HANDLE h = 0;
    OLEOPT_UPDATE u = oleupdate_always;
    BOOL link = t->kind == OLEOBJ && t->oletype == OT_LINK;
    int i;
    static const int ids[] = { IDC_AUTO, IDC_MANUAL, IDC_UPDATENOW, IDC_CANCELLINK, IDC_CHANGE,
                               IDC_ACTIVATE, IDC_EDITLINK };
    SendDlgItemMessage(d, IDC_LIST, LB_RESETCONTENT, 0, 0);
    if (link)
        OleGetLinkUpdateOptions(t->ole, &u);
    lstrcpy(how, str(!link ? IDS_CANCELED : u == oleupdate_oncall ? IDS_MANUAL : IDS_AUTO));
    line[0] = 0;
    if (link && OleGetData(t->ole, cfObjectLink, &h) == OLE_OK && h && (p = GlobalLock(h)) != NULL) {
        lstrcpyn(cls, p, sizeof cls);
        class_name(cls, name, sizeof name);
        p += lstrlen(p) + 1;
        wsprintf(line, "%s\t%s\t%s\t%s", (LPSTR)name, basename(p), (LPSTR)p + lstrlen(p) + 1, (LPSTR)how);
        GlobalUnlock(h);
    } else
        lstrcpy(line, how);
    SendDlgItemMessage(d, IDC_LIST, LB_ADDSTRING, 0, (LPARAM)(LPSTR)line);
    SendDlgItemMessage(d, IDC_LIST, LB_SETSEL, TRUE, 0);
    CheckRadioButton(d, IDC_AUTO, IDC_MANUAL, u == oleupdate_oncall ? IDC_MANUAL : IDC_AUTO);
    for (i = 0; i < 7; i++)
        EnableWindow(GetDlgItem(d, ids[i]), link);
}

static void link_call(OLESTATUS st)
{
    if (ole_wait(panes[linkpane].now.ole, st) != OLE_OK)
        say(IDS_OLEBAD, NULL, MB_OK | MB_ICONEXCLAMATION);
    dirty = TRUE;
}

/** @brief The link made one to another file. */
static void change_link(HWND d)
{
    static char path[128], filter[64], title[40];
    THING *t = &panes[linkpane].now;
    OPENFILENAME o;
    HANDLE h = 0;
    HGLOBAL g;
    LPCSTR p, item;
    LPSTR q;
    int n;
    path[0] = 0;
    n = lstrlen(lstrcpy(filter, str(IDS_ALLFILES)));
    lstrcpy(filter + n + 1, "*.*");
    filter[n + 5] = 0;
    lstrcpy(title, str(IDS_CHANGELINK));
    _fmemset(&o, 0, sizeof o);
    o.lStructSize = sizeof o;
    o.hwndOwner = d;
    o.lpstrFilter = filter;
    o.nFilterIndex = 1;
    o.lpstrFile = path;
    o.nMaxFile = sizeof path;
    o.lpstrTitle = title;
    o.Flags = OFN_HIDEREADONLY | OFN_FILEMUSTEXIST;
    if (!GetOpenFileName(&o) || OleGetData(t->ole, cfObjectLink, &h) != OLE_OK || !h ||
        (p = GlobalLock(h)) == NULL)
        return;
    OemToAnsi(path, path);
    item = p + lstrlen(p) + 1;
    item += lstrlen(item) + 1;
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT,
                    lstrlen(p) + lstrlen(path) + lstrlen(item) + 4);
    if (g) {
        q = GlobalLock(g);
        lstrcpy(q, p);
        q += lstrlen(q) + 1;
        lstrcpy(q, path);
        lstrcpy(q + lstrlen(q) + 1, item);
        GlobalUnlock(g);
    }
    GlobalUnlock(h);
    if (g)
        link_call(OleSetData(t->ole, cfObjectLink, g));
}

BOOL CALLBACK _export LinksDlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    THING *t = &panes[linkpane].now;
    (void)lp;
    if (msg == WM_INITDIALOG) {
        static int tabs[] = { 84, 156, 196 };
        SendDlgItemMessage(d, IDC_LIST, LB_SETTABSTOPS, 3, (LPARAM)(int FAR *)tabs);
        show_link(d);
        return TRUE;
    }
    if (msg != WM_COMMAND)
        return FALSE;
    switch (wp) {
    case IDC_AUTO:
    case IDC_MANUAL:
        link_call(OleSetLinkUpdateOptions(t->ole, wp == IDC_AUTO ? oleupdate_always : oleupdate_oncall));
        show_link(d);
        return TRUE;
    case IDC_UPDATENOW:
        link_call(OleUpdate(t->ole));
        return TRUE;
    case IDC_CANCELLINK:
        /* (a picture of what it last showed; the link is the undo) */
        if (!ole_freeze(linkpane))
            say(IDS_OLEBAD, NULL, MB_OK | MB_ICONEXCLAMATION);
        show_link(d);
        return TRUE;
    case IDC_CHANGE:
        change_link(d);
        show_link(d);
        return TRUE;
    case IDC_ACTIVATE:
    case IDC_EDITLINK:
        EndDialog(d, wp);
        return TRUE;
    case IDOK:
    case IDCANCEL:
        EndDialog(d, 0);
        return TRUE;
    }
    return FALSE;
}

/** @brief Edit, Links: the linked object in a pane. */
void dlg_links(int which)
{
    int r;
    linkpane = which;
    r = dialog(IDD_LINKS, LinksDlgProc);
    if (r == IDC_ACTIVATE || r == IDC_EDITLINK)
        ole_act(&panes[which].now, r == IDC_EDITLINK, which);
    update_all();
}

/* ---- the client takes no update while it is open ---- */

BOOL CALLBACK _export UpdateDlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    char text[200];
    (void)lp;
    if (msg == WM_INITDIALOG) {
        wsprintf(text, str(IDS_ONLYEXIT), (LPSTR)hostapp);
        SetDlgItemText(d, IDC_TEXT, text);
        return TRUE;
    }
    if (msg != WM_COMMAND || (wp != IDC_GOON && wp != IDCANCEL && wp != IDC_UPDATEEXIT))
        return FALSE;
    EndDialog(d, wp == IDC_UPDATEEXIT);
    return TRUE;
}

/** @return TRUE to update the document and exit */
BOOL dlg_cantupdate(void)
{
    return dialog(IDD_UPDATE, UpdateDlgProc) == TRUE;
}
