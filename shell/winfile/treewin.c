/*
 * treewin.c - w16 File Manager: a directory window (MDI child of class
 * WFS_Tree, its title the directory and pattern, "C:\WINDOWS\*.*").
 *
 * Observed (WF1, WF2; VGA): the drive bar (child 1) across the top; under
 * it the tree (child 5) from x -1 (its border on the window's) to the
 * split position plus one, and the file list (child 2) from the split
 * plus 3 to a pixel past the right edge, both down to a pixel past the
 * bottom; the 3 pixels between them are black. Tree Only and Directory
 * Only put the one pane at x 3, the rest of the client in the window
 * colour. Returning to Tree and Directory puts the split in the middle
 * (WF2: 246 in a 492-pixel client); a new window takes the active one's
 * directory, views and split. Windows showing the same directory are
 * told apart by ":1", ":2"... after the title, in the order they were
 * made (WF2, WF4).
 */
#include "winfile.h"

static char cls_tree[] = "WFS_Tree";

typedef struct tagCREATEPARAMS {
    LPCSTR path, spec;
    WORD view, sort, attribs;
    int split;
} CREATEPARAMS;

LPDIRWIN dirwin_of(HWND w)
{
    char cls[16];
    if (!w || !IsWindow(w))
        return NULL;
    GetClassName(w, cls, sizeof cls);
    if (lstrcmp(cls, cls_tree))
        return NULL;
    return (LPDIRWIN)GetWindowLong(w, 0);
}

/** @brief Where the panes start: under the drive bar; that is the frame's
 *  in WfW's look, and the panes' top border is then under the window's
 *  own line (obs WW1). */
int pane_top(void)
{
    return g_wfw ? -1 : drives_height();
}

void treewin_layout(LPDIRWIN d)
{
    RECT r;
    int dh = pane_top(), cy;
    GetClientRect(d->hwnd, &r);
    cy = r.bottom - dh + 1;
    if (cy < 0)
        cy = 0;
    if (!g_wfw)
        MoveWindow(d->drives, 0, 0, r.right, dh, TRUE);
    switch (d->panes) {
    case PANES_TREE:
        ShowWindow(d->dir, SW_HIDE);
        MoveWindow(d->tree, 3, dh, r.right - 2, cy, TRUE);
        ShowWindow(d->tree, SW_SHOWNA);
        break;
    case PANES_DIR:
        ShowWindow(d->tree, SW_HIDE);
        MoveWindow(d->dir, 3, dh, r.right - 2, cy, TRUE);
        ShowWindow(d->dir, SW_SHOWNA);
        break;
    default:
        MoveWindow(d->tree, -1, dh, d->split + 1, cy, TRUE);
        MoveWindow(d->dir, d->split + 3, dh, max(r.right + 1 - (d->split + 3), 0), cy, TRUE);
        ShowWindow(d->tree, SW_SHOWNA);
        ShowWindow(d->dir, SW_SHOWNA);
        break;
    }
    InvalidateRect(d->hwnd, NULL, TRUE);
}

/** @brief The split as WINFILE.INI keeps it, the panes with it: 0 for
 *  Directory Only, the client's width for Tree Only (obs FN10, 3.1 and
 *  WfW). */
int treewin_split_of(LPDIRWIN d)
{
    WINDOWPLACEMENT wp;
    if (d->panes == PANES_DIR)
        return 0;
    if (d->panes != PANES_TREE)
        return d->split;
    /* (its size when it is not an icon) */
    wp.length = sizeof wp;
    GetWindowPlacement(d->hwnd, &wp);
    return wp.rcNormalPosition.right - wp.rcNormalPosition.left - 2 * GetSystemMetrics(SM_CXFRAME);
}

/** @brief A new window's panes from its split (treewin_split_of).
 *  @param cx the window's width */
static void first_panes(LPDIRWIN d, int cx)
{
    if (d->split == 0)
        d->panes = PANES_DIR;
    else if (d->split >= cx - 2 * GetSystemMetrics(SM_CXFRAME))
        d->panes = PANES_TREE;
    if (d->panes != PANES_BOTH)
        d->lastpane = d->panes == PANES_DIR ? ID_DIRLIST : ID_TREELIST;
}

void treewin_set_panes(LPDIRWIN d, int panes)
{
    RECT r;
    HWND f = GetFocus();
    if (panes == PANES_BOTH && d->panes != PANES_BOTH) {
        GetClientRect(d->hwnd, &r);
        d->split = r.right / 2;
    }
    if (panes == PANES_DIR && d->panes == PANES_TREE) {
        /* from Tree Only straight to Directory Only the tree starts
           afresh: Indicate Expandable Branches is off, the focus goes to
           the drive bar and the list's caret line is selected (WF03 S12,
           S13; WF2 A12) */
        d->panes = panes;
        d->view &= ~VIEW_PLUSES;
        treewin_layout(d);
        tree_read(d);
        SetFocus(d->drives);
        SendMessage(d->dirlb, LB_SETSEL, TRUE,
                    MAKELPARAM((int)SendMessage(d->dirlb, LB_GETCARETINDEX, 0, 0), 0));
        status_set(d, ST_NONE);
        return;
    }
    if (d->panes != PANES_TREE)
        d->counted = TRUE;
    d->panes = panes;
    treewin_layout(d);
    /* the focus leaves a pane that goes (WF6) */
    if (panes == PANES_TREE && f == d->dirlb)
        SetFocus(d->treelb);
    else if (panes == PANES_DIR && f == d->treelb)
        SetFocus(d->dirlb);
    if (panes == PANES_TREE)
        status_set(d, ST_DRIVE);
    else if (panes == PANES_DIR)
        status_set(d, GetFocus() == d->dirlb ? ST_SELECTED : ST_NONE);
    else
        status_set(d, d->stleft != ST_NONE ? d->stleft :
                      GetFocus() == d->dirlb ? ST_SELECTED : ST_DRIVE);     /* WF03 S13, WF6 F02, FN10 */
}

/* the title a window would have without its number */
static void base_title(LPDIRWIN d, LPSTR t, int n)
{
    s_cpy(t, d->path, n);
    path_add(t, d->spec, n);
}

static void set_text(LPDIRWIN d)
{
    char t[PATHLEN + 100], u[PATHLEN + 100];
    base_title(d, t, sizeof t);
    if (d->number) {
        char num[8];
        wsprintf(num, ":%d", d->number);
        s_cat(t, num, sizeof t);
    }
    if (g_wfw) {
        /* and the drive's label or resource: "C:\\*.* - [C_DRIVE]" */
        s_cat(t, " - ", sizeof t);
        drive_name(d->drive, t + s_len(t), sizeof t - s_len(t), TRUE);
    }
    GetWindowText(d->hwnd, u, sizeof u);
    if (lstrcmp(t, u))
        SetWindowText(d->hwnd, t);
}

/* A window's title, set when it is made, changes directory or is
   refreshed: the directory and pattern, and ":n" when other windows show
   the same; n is one more than theirs, and one of them without a number
   becomes ":1" (WF2: ":1", ":2"; WF04 S07: F5 in ":1" beside ":2" makes
   it ":3"). The others keep theirs. */
void treewin_title(LPDIRWIN d)
{
    HWND v;
    char t[PATHLEN + 8], u[PATHLEN + 8];
    int top = 0, same = 0;
    base_title(d, t, sizeof t);
    for (v = GetWindow(g_mdi, GW_CHILD); v; v = GetWindow(v, GW_HWNDNEXT)) {
        LPDIRWIN e = dirwin_of(v);
        if (!e || e == d || GetWindow(v, GW_OWNER))
            continue;
        base_title(e, u, sizeof u);
        if (lstrcmpi(t, u))
            continue;
        same++;
        if (!e->number) {
            e->number = 1;
            set_text(e);
        }
        if (e->number > top)
            top = e->number;
    }
    d->number = same ? top + 1 : 0;
    set_text(d);
}

/** @brief The directory last shown on each drive: a window that comes back
 *  to the drive shows it (obs FN9, 3.1 and WfW), not DOS's current one. */
static NPSTR last_dir[26];

/** @brief Keeps a window's directory as its drive's. */
void drive_keepdir(LPDIRWIN d)
{
    NPSTR p;
    if (d->drive < 0 || d->drive > 25 ||
        (last_dir[d->drive] && !lstrcmp(last_dir[d->drive], d->path)))
        return;
    p = (NPSTR)LocalAlloc(LMEM_FIXED, s_len(d->path) + 1);
    if (!p)
        return;
    lstrcpy(p, d->path);
    if (last_dir[d->drive])
        LocalFree((HLOCAL)last_dir[d->drive]);
    last_dir[d->drive] = p;
}

/** @brief The directory to show on a drive: the last shown, else DOS's
 *  current one, else (a network drive that is away) the root.
 *  @param out PATHLEN characters
 *  @return FALSE when DOS has no such drive */
BOOL drive_dir(int drive, LPSTR out)
{
    if (drive >= 0 && drive < 26 && last_dir[drive] && last_dir[drive][3] && !drive_away(drive)) {
        int a = fs_getattr(last_dir[drive]);
        if (a >= 0 && (a & ATTR_DIR)) {
            s_cpy(out, last_dir[drive], PATHLEN);
            return TRUE;
        }
    }
    out[0] = (char)('A' + drive);
    out[1] = ':';
    out[2] = '\\';
    out[3] = 0;
    /* (a network drive is shown whatever DOS says of it: obs FN1, FN5) */
    if (dos_getcwd(drive + 1, out + 3) == 0) {
        if (last_dir[drive])
            out[3] = 0;                 /* the root was shown, or it is gone */
        return TRUE;
    }
    out[3] = 0;
    return net_drive(drive);
}

void treewin_change_dir(LPDIRWIN d, LPCSTR path)
{
    if (!lstrcmpi(path, d->path) && d->ready)
        return;
    s_cpy(d->path, path, sizeof d->path);
    drive_keepdir(d);
    treewin_title(d);
    dir_read(d);
    status_set(d, GetFocus() == d->dirlb ? ST_SELECTED : ST_DRIVE);     /* (WF29) */
}

void treewin_set_drive(LPDIRWIN d, int drive)
{
    char cwd[PATHLEN];
    if (drive == d->drive)
        return;
    if (g_wfw)
        net_restore(drive);
    if (!drive_dir(drive, cwd)) {
        /* a drive DOS cannot read (A: without a disk in DOSBox): "Error
           Selecting Drive", "Drive A does not exist." (WF06) */
        char text[64], title[40];
        LoadString(g_hinst, IDS_SELDRIVE, title, sizeof title);
        LoadString(g_hinst, IDS_NOTEXIST, cwd, sizeof cwd);
        wsprintf(text, cwd, 'A' + drive);
        MessageBox(g_frame, text, title, MB_OK | MB_ICONSTOP);
        return;
    }
    d->drive = drive;
    d->drivefocus = drive_index(drive);
    s_cpy(d->path, cwd, sizeof d->path);
    drive_keepdir(d);
    InvalidateRect(d->drives, NULL, TRUE);
    tree_read(d);
    treewin_title(d);
    dir_read(d);
    status_set(d, GetFocus() == d->dirlb ? ST_SELECTED : ST_DRIVE);     /* (obs FN1, WF29) */
}

/** @brief A new window on a drive (a double click on the drive bar, Enter
 *  there in 3.1's look, a drive just connected): its directory, the active
 *  window's view (obs FN9). */
void treewin_open_drive(int drive)
{
    LPDIRWIN d = dirwin_of(active_dirwin());
    char cwd[PATHLEN];
    if (g_wfw)
        net_restore(drive);
    if (!drive_dir(drive, cwd)) {
        char text[64], title[40];
        LoadString(g_hinst, IDS_SELDRIVE, title, sizeof title);
        LoadString(g_hinst, IDS_NOTEXIST, cwd, sizeof cwd);
        wsprintf(text, cwd, 'A' + drive);
        MessageBox(g_frame, text, title, MB_OK | MB_ICONSTOP);
        return;
    }
    treewin_create(cwd, "*.*", d ? d->view : VIEW_NAMEONLY, d ? d->sort : SORT_NAME, d ? d->attribs : ATTR_DEFAULT,
                   d ? d->split : -1, NULL, SW_SHOWNORMAL, NULL);
    status_update();
}

LRESULT treewin_command(LPDIRWIN d, WPARAM id)
{
    int i = (int)SendMessage(d->treelb, LB_GETCURSEL, 0, 0);
    switch (id) {
    case IDM_EXPONE:
        tree_expand(d, i, 1);
        break;
    case IDM_EXPSUB:
        tree_expand(d, i, 2);
        break;
    case IDM_EXPALL:
        tree_expand(d, 0, 2);
        status_set(d, ST_DRIVE);        /* (WF23 S07) */
        break;
    case IDM_COLLAPSE:
        tree_collapse(d, i);
        break;
    case IDM_TREEONLY:
        treewin_set_panes(d, PANES_TREE);
        break;
    case IDM_DIRONLY:
        treewin_set_panes(d, PANES_DIR);
        break;
    case IDM_SPLIT:
        SetFocus(d->hwnd);
        treewin_split(d);
        break;
    case IDM_BOTH:
        treewin_set_panes(d, PANES_BOTH);
        break;
    case IDM_VNAME:
    case IDM_VDETAILS: {
        WORD v = id == IDM_VNAME ? VIEW_NAMEONLY : VIEW_EVERYTHING;
        if ((d->view & VIEW_DETAILMASK) != v) {
            BOOL relist = ((d->view & VIEW_DETAILMASK) == VIEW_NAMEONLY) != (v == VIEW_NAMEONLY);
            d->view = (WORD)((d->view & ~VIEW_DETAILMASK) | v);
            if (relist) {
                dir_set_view(d);
            } else {
                dir_columns(d);         /* the columns shown: the width */
                InvalidateRect(d->dirlb, NULL, TRUE);
            }
        }
        break;
    }
    case IDM_BYNAME:
    case IDM_BYTYPE:
    case IDM_BYSIZE:
    case IDM_BYDATE:
        if (d->sort != (WORD)(id - IDM_BYNAME + SORT_NAME)) {
            HGLOBAL sel = dir_sel_save(d);
            d->sort = (WORD)(id - IDM_BYNAME + SORT_NAME);
            dir_read(d);
            dir_sel_restore(d, sel);
        }
        break;
    case IDM_REFRESH:
        if (g_wfw)
            net_restore(d->drive);      /* (obs FN6) */
        tree_read(d);
        treewin_title(d);
        dir_read(d);
        status_set(d, ST_DRIVE);
        break;
    }
    return 0;
}

/* ---- the split: dragged on its bar, or View > Split (obs WF9) ----
   While it moves a 4-pixel inverted bar runs from under the drive bar to
   the client's last row, from 2 left of the pointer; on release the
   tree's edge goes where the pointer is (WF09: let go at client x 142,
   the split is 142). View > Split shows the bar at the middle of the
   window; the first arrow takes it to the split, and each moves it 2
   pixels (WF9: five Lefts from 142, 132); Enter sets it, Escape leaves
   it. */
static BOOL split_keyed;                /* an arrow has been pressed */

static int split_bar = -1;              /* where the bar is drawn, or -1 */
static HWND split_win;                  /* the window whose bar it is */

static void split_draw(LPDIRWIN d, int x)
{
    RECT r;
    HDC dc = GetDC(d->hwnd);
    GetClientRect(d->hwnd, &r);
    PatBlt(dc, x - 2, pane_top(), 4, r.bottom - pane_top(), DSTINVERT);
    ReleaseDC(d->hwnd, dc);
}

static void split_move(LPDIRWIN d, int x)
{
    RECT r;
    GetClientRect(d->hwnd, &r);
    if (x < 0)
        x = 0;
    if (x > r.right)
        x = r.right;
    if (split_bar >= 0)
        split_draw(d, split_bar);
    split_bar = x;
    split_win = d->hwnd;
    split_draw(d, x);
}

static void split_end(LPDIRWIN d, BOOL set)
{
    int x = split_bar;
    if (x >= 0)
        split_draw(d, x);
    split_bar = -1;
    split_win = NULL;
    ReleaseCapture();
    if (set && x >= 0) {
        RECT r;
        GetClientRect(d->hwnd, &r);
        if (x < 0)
            x = 0;
        d->split = x;
        if (d->panes != PANES_BOTH)
            d->panes = PANES_BOTH;
        treewin_layout(d);
    }
}

static BOOL on_split(LPDIRWIN d, int x, int y)
{
    return d->panes == PANES_BOTH && y >= pane_top() && x >= d->split && x < d->split + 3;
}

void treewin_split(LPDIRWIN d)
{
    RECT r;
    POINT p;
    GetClientRect(d->hwnd, &r);
    SetCapture(d->hwnd);
    split_keyed = FALSE;
    split_move(d, r.right / 2);
    p.x = r.right / 2;
    p.y = (pane_top() + r.bottom) / 2;
    ClientToScreen(d->hwnd, &p);
    SetCursorPos(p.x, p.y);
    SetCursor(LoadCursor(g_hinst, MAKEINTRESOURCE(IDC_SPLIT)));
}

static HICON window_icon(LPDIRWIN d)
{
    return LoadIcon(g_hinst, MAKEINTRESOURCE(d->panes == PANES_TREE ? IDI_TREE :
                                             d->panes == PANES_DIR ? IDI_DIR : IDI_TREEDIR));
}

static void paint(LPDIRWIN d)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(d->hwnd, &ps);
    {
        /* the split's 3 pixels are the window colour, but black beside
           the panes' horizontal scroll bars and on the panes' top row
           (WF01); with one pane they are at the left edge (WF03 S11) */
        RECT r;
        int x = d->panes == PANES_BOTH ? d->split : 0;
        GetClientRect(d->hwnd, &r);
        r.left = x;
        r.right = x + 3;
        r.top = r.bottom - GetSystemMetrics(SM_CYHSCROLL);
        fill_sys(dc, &r, COLOR_WINDOWFRAME);
        r.top = pane_top();             /* and its top row, under the bar */
        r.bottom = r.top + 1;
        fill_sys(dc, &r, COLOR_WINDOWFRAME);
    }
    EndPaint(d->hwnd, &ps);
}

/* the window the next one made copies its tree from (New Window) */
static LPDIRWIN clone_src;

LRESULT CALLBACK _export TreeWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    LPDIRWIN d = (LPDIRWIN)GetWindowLong(w, 0);
    switch (msg) {
    case WM_CREATE: {
        CREATESTRUCT FAR *cs = (CREATESTRUCT FAR *)lp;
        MDICREATESTRUCT FAR *mc = (MDICREATESTRUCT FAR *)cs->lpCreateParams;
        CREATEPARAMS FAR *p = (CREATEPARAMS FAR *)mc->lParam;
        HGLOBAL h = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, sizeof(DIRWIN));
        if (!h)
            return -1;
        d = (LPDIRWIN)GlobalLock(h);
        SetWindowLong(w, 0, (LONG)d);
        d->hwnd = w;
        s_cpy(d->path, p->path, sizeof d->path);
        s_cpy(d->spec, p->spec, sizeof d->spec);
        d->drive = (d->path[0] | 0x20) - 'a';
        if (d->drive < 0 || d->drive >= 26) {
            /* no drive letter (a WINFILE.INI written by hand): the
               current drive's root */
            d->drive = dos_getdrive();
            s_cpy(d->path, "A:\\", sizeof d->path);
            d->path[0] = (char)('A' + d->drive);
        }
        drive_keepdir(d);
        d->view = p->view;
        d->sort = p->sort;
        d->attribs = p->attribs;
        d->split = p->split;
        if (d->split < 0) {
            /* WfW's first windows: a third of the window (obs WW1: 174 of
               522) */
            RECT r;
            GetWindowRect(w, &r);
            d->split = (r.right - r.left) / 3;
        }
        d->panes = PANES_BOTH;
        d->lowerdrives = g_lower;
        d->lastpane = ID_TREELIST;
        if (p->split >= 0)
            first_panes(d, cs->cx);
        d->drives = g_wfw ? g_drives :
                    CreateWindow("WFS_Drives", NULL, WS_CHILD | WS_VISIBLE, 0, 0, 0, 0,
                                 w, (HMENU)ID_DRIVES, g_hinst, NULL);
        d->tree = CreateWindow("DirTree", NULL, WS_CHILD | WS_VISIBLE, 0, 0, 0, 0,
                               w, (HMENU)ID_TREE, g_hinst, NULL);
        d->treelb = GetDlgItem(d->tree, ID_TREELIST);
        d->dir = CreateWindow("WFS_Dir", NULL, WS_CHILD | WS_VISIBLE, 0, 0, 0, 0,
                              w, (HMENU)ID_DIR, g_hinst, NULL);
        dir_set_view(d);
        /* Window > New Window: a copy of the other window's tree, not
           the drive read again */
        if (clone_src)
            tree_clone(d, clone_src);
        else
            tree_read(d);
        dir_read(d);
        if (d->panes == PANES_DIR) {
            /* its caret's line is selected (obs FN10) */
            SendMessage(d->dirlb, LB_SETSEL, TRUE,
                        MAKELPARAM((int)SendMessage(d->dirlb, LB_GETCARETINDEX, 0, 0), 0));
            d->stleft = g_wfw ? ST_SELECTED : ST_NONE;
        }
        d->ready = TRUE;
        return 0;
    }
    case WM_SIZE:
        if (d && wp != SIZE_MINIMIZED)
            treewin_layout(d);
        break;
    case WM_SETCURSOR:
        if (d && (HWND)wp == w && LOWORD(lp) == HTCLIENT) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(w, &p);
            if ((split_bar >= 0 && split_win == w) || on_split(d, p.x, p.y)) {
                SetCursor(LoadCursor(g_hinst, MAKEINTRESOURCE(IDC_SPLIT)));
                return TRUE;
            }
        }
        break;
    case WM_LBUTTONDOWN:
        if (d && on_split(d, (short)LOWORD(lp), (short)HIWORD(lp))) {
            SetCapture(w);
            split_move(d, (short)LOWORD(lp));
            return 0;
        }
        if (d && split_bar >= 0 && split_win == w) {
            split_end(d, TRUE);
            return 0;
        }
        break;
    case WM_CANCELMODE:
        /* a box came up or the capture went: the split is left as it was */
        if (d && split_bar >= 0 && split_win == w)
            split_end(d, FALSE);
        break;
    case WM_MOUSEMOVE:
        if (d && split_bar >= 0 && split_win == w) {
            split_move(d, (short)LOWORD(lp));
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (d && split_bar >= 0 && split_win == w && GetCapture() == w) {
            split_end(d, TRUE);
            return 0;
        }
        break;
    case WM_KEYDOWN:
        if (d && split_bar >= 0 && split_win == w) {
            switch (wp) {
            case VK_LEFT:
            case VK_RIGHT: {
                int x = split_keyed ? split_bar : d->split;
                split_keyed = TRUE;
                split_move(d, x + (wp == VK_LEFT ? -2 : 2));
                break;
            }
            case VK_RETURN:
                split_end(d, TRUE);
                break;
            case VK_ESCAPE:
                split_end(d, FALSE);
                break;
            }
            return 0;
        }
        break;
    case WM_PAINT:
        if (d && IsIconic(w)) {
            /* the icon shows the panes the window has (WF04 S06): the
               class has none, so the window draws it */
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(w, &ps);
            DrawIcon(dc, 0, 0, window_icon(d));
            EndPaint(w, &ps);
            return 0;
        }
        if (d) {
            paint(d);
            return 0;
        }
        break;
    case 0x022B:                        /* WM_QUERYDROPOBJECT: an icon takes */
        if (d && IsIconic(w))
            return dnd_query(w, lp);
        break;
    case 0x022A:                        /* WM_DROPOBJECT */
        if (d && IsIconic(w))
            return dnd_drop(w, lp);
        break;
    case WM_QUERYDRAGICON:
        if (d)
            return (LRESULT)(WORD)window_icon(d);
        break;
    case WM_SETFOCUS:
        /* back to the pane that had it (after a dialog: WF08) */
        if (d) {
            if (d->lastpane == ID_DRIVES)
                SetFocus(d->drives);
            else if (d->panes == PANES_DIR ||
                     (d->lastpane == ID_DIRLIST && d->panes != PANES_TREE))
                SetFocus(d->dirlb);
            else
                SetFocus(d->treelb);
        }
        break;
    case WM_MDIACTIVATE:
        if (d && wp)
            drive_keepdir(d);
        status_update();
        break;
    case WM_DESTROY:
        if (split_win == w) {
            split_bar = -1;
            split_win = NULL;
        }
        if (d) {
            HGLOBAL h;
            arena_free(&d->tarena);
            arena_free(&d->darena);
            SetWindowLong(w, 0, 0);
            h = GlobalHandle(SELECTOROF(d));
            GlobalUnlock(h);
            GlobalFree(h);
        }
        break;
    }
    return DefMDIChildProc(w, msg, wp, lp);
}

void treewin_clone_next(LPDIRWIN src)
{
    clone_src = src;
}

/* make a directory window; rc NULL: MDI's default place and size */
HWND treewin_create(LPCSTR path, LPCSTR spec, WORD view, WORD sort, WORD attribs,
                    int split, const RECT FAR *rc, int showcmd, POINT FAR *icon)
{
    MDICREATESTRUCT mc;
    CREATEPARAMS p;
    char title[PATHLEN];
    HWND w;
    p.path = path;
    p.spec = spec;
    p.view = view;
    p.sort = sort;
    p.attribs = attribs;
    p.split = split;
    s_cpy(title, path, sizeof title);
    path_add(title, spec, sizeof title);
    mc.szClass = cls_tree;
    mc.szTitle = title;
    mc.hOwner = g_hinst;
    if (rc) {
        mc.x = rc->left;
        mc.y = rc->top;
        mc.cx = rc->right - rc->left;
        mc.cy = rc->bottom - rc->top;
    } else {
        mc.x = mc.y = mc.cx = mc.cy = CW_USEDEFAULT;
    }
    mc.style = showcmd == SW_SHOWMAXIMIZED ? WS_MAXIMIZE :
               showcmd == SW_SHOWMINIMIZED ? WS_MINIMIZE : 0;
    mc.lParam = (LPARAM)(CREATEPARAMS FAR *)&p;
    w = (HWND)SendMessage(g_mdi, WM_MDICREATE, 0, (LPARAM)(LPMDICREATESTRUCT)&mc);
    if (w && showcmd == SW_SHOWMINIMIZED && icon && icon->x != -1) {
        /* the icon where it was */
        SetWindowPos(w, NULL, icon->x, icon->y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    /* windows keep the order they are made in, icons too (WF05) */
    if (w)
        SetWindowPos(w, HWND_TOP, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE);
    if (w && dirwin_of(w))
        treewin_title(dirwin_of(w));
    return w;
}

BOOL treewin_register(void)
{
    WNDCLASS wc;
    wc.style = 0;
    wc.lpfnWndProc = TreeWndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = sizeof(LONG);
    wc.hInstance = g_hinst;
    wc.hIcon = NULL;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = cls_tree;
    return RegisterClass(&wc);
}
