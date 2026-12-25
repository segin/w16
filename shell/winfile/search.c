/*
 * search.c - w16 File Manager: File > Search and the Search Results
 * window.
 *
 * Observed (obs WF3, WF8): the Search box starts from the current
 * directory with "Search All Subdirectories" checked. The results are an
 * MDI child of class WFS_Search titled "Search Results: " and the start
 * directory with the pattern ("Search Results: C:\*.TXT"), made at MDI's
 * default place, holding an owner-drawn sorted ListBox with strings (ID
 * 6; LBS_NOTIFY | LBS_SORT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS |
 * LBS_NOINTEGRALHEIGHT | LBS_WANTKEYBOARDINPUT | LBS_EXTENDEDSEL,
 * WS_BORDER) at -1,-1 two pixels larger than the client: full paths, the
 * first selected, drawn like the file list (picture, lower case). The
 * status bar says "n file(s) found" in its first box only. There is one
 * such window: a new search uses it again. Enter or a double click opens
 * the file.
 */
#include "winfile.h"

#define IDD_PATTERN     201
#define IDD_START       101
#define IDD_SUBDIRS     232
#define IDD_HELP        254

static char cls_search[] = "WFS_Search";
static HWND search_win, search_lb;
int g_found;

static char s_pattern[PATHLEN], s_start[PATHLEN];
static BOOL s_subdirs = TRUE;
static LPDIRWIN s_dir;

/* the results' details: the view of the window the search started from,
   or as the View commands set it since (obs WF30), the widest name, the
   entries (the lines' item data) */
static WORD s_view;
static int s_widest;
static ARENA s_arena;

BOOL is_search(HWND w)
{
    return w && w == search_win;
}

/* The directory being searched, kept here, not on each level's stack: a
   level of search_dir holds its find buffer and a length, and goes no
   deeper than FS_MAXDEPTH (no path past fs_maxpath) */
static char s_path[PATHLEN];
static BOOL s_probe;                    /* stop at the first match */

/* a result's picture, as the file list's (worked out once, not at each
   paint: the list keeps it as the item's data) */
static int found_pic(LPCSTR path, BYTE attr)
{
    return (attr & ATTR_DIR) ? (g_wfw && net_shared(path) ? BM_SHARED : BM_CLOSED) : (attr & ATTR_HS) ? BM_SYSFILE :
           is_program(path) ? BM_PROGRAM : is_document(path) ? BM_DOC : BM_FILE;
}

/* every file under s_path matching the pattern; FALSE: stop (the probe
   found one, or the list is full) */
static BOOL search_dir(LPCSTR pat, BOOL sub)
{
    FINDBUF f;
    int k = s_len(s_path), r;
    if (k + 1 + s_len(pat) >= PATHLEN)
        return TRUE;
    path_add(s_path, pat, sizeof s_path);
    r = fs_findfirst(s_path, ATTR_DIR | ATTR_READONLY | ATTR_ARCHIVE, &f);
    s_path[k] = 0;
    if (r == 0) {
        do {
            int i;
            if (f.name[0] == '.' || (f.attr & ATTR_VOLUME))
                continue;
            if (s_probe) {
                g_found = 1;
                fs_findclose(&f);
                return FALSE;
            }
            if (k + 1 + s_len(f.name) >= fs_maxpath(s_path))
                continue;
            path_add(s_path, f.name, sizeof s_path);
            i = (int)SendMessage(search_lb, LB_ADDSTRING, 0, (LPARAM)(LPSTR)s_path);
            if (i >= 0) {
                LPDENTRY e = (LPDENTRY)arena_alloc(&s_arena, sizeof(DENTRY) + s_len(f.name));
                if (e) {
                    e->size = f.size;
                    e->date = f.date;
                    e->time = f.time;
                    e->attr = f.attr;
                    e->pic = (BYTE)found_pic(s_path, f.attr);
                    e->islong = f.h && lfn_name(f.name);
                    s_cpy(e->name, f.name, s_len(f.name) + 1);
                }
                SendMessage(search_lb, LB_SETITEMDATA, i, (LPARAM)e);
            }
            s_path[k] = 0;
            if (i < 0) {
                fs_findclose(&f);
                return FALSE;
            }
            g_found++;
        } while (fs_findnext(&f) == 0);
    }
    if (!sub)
        return TRUE;
    path_add(s_path, "*.*", sizeof s_path);
    r = fs_findfirst(s_path, ATTR_DIR, &f);
    s_path[k] = 0;
    if (r == 0) {
        do {
            BOOL go;
            if (!(f.attr & ATTR_DIR) || f.name[0] == '.' ||
                k + 1 + s_len(f.name) >= fs_maxpath(s_path))
                continue;
            path_add(s_path, f.name, sizeof s_path);
            go = search_dir(pat, TRUE);
            s_path[k] = 0;
            if (!go) {
                fs_findclose(&f);
                return FALSE;
            }
        } while (fs_findnext(&f) == 0);
    }
    return TRUE;
}

/* "No matching files were found.", titled "Search Results: " (obs
   WF24); 3.1 makes no Search Results window for it */
static void no_match(void)
{
    char t[PATHLEN + 40];
    wsprintf(t, load_str(IDS_SEARCHTITLE), (LPSTR)"");
    MessageBox(g_frame, load_str(IDS_NOTFOUND), t, MB_OK | MB_ICONINFORMATION);
}

/** @brief The widest of the names listed, for the details' columns: in
 *  capitals, whatever case is shown (obs WF30: the size ends 122 past the
 *  widest name as shown, 59 past it in capitals). */
static void measure(void)
{
    int n = (int)SendMessage(search_lb, LB_GETCOUNT, 0, 0), i, w;
    char t[PATHLEN];
    HDC dc = GetDC(search_lb);
    HFONT of = SelectObject(dc, g_font);
    s_widest = 0;
    for (i = 0; i < n; i++) {
        SendMessage(search_lb, LB_GETTEXT, i, (LPARAM)(LPSTR)t);
        w = LOWORD(GetTextExtent(dc, t, s_len(t)));
        if (w > s_widest)
            s_widest = w;
    }
    SelectObject(dc, of);
    ReleaseDC(search_lb, dc);
}

static int changes;                     /* since the last search or View command */

WORD search_getview(void)
{
    return s_view;
}

/** @brief View > Name, All File Details, Partial Details in the Search
 *  Results window. */
void search_setview(WORD view)
{
    s_view = view & VIEW_DETAILMASK;
    changes = 0;
    if (search_lb)
        InvalidateRect(search_lb, NULL, TRUE);
}

static void run_search(void)
{
    char t[PATHLEN + 40], whole[PATHLEN];
    HCURSOR oc;
    s_cpy(whole, s_start, sizeof whole);
    path_add(whole, s_pattern, sizeof whole);
    oc = SetCursor(LoadCursor(NULL, IDC_WAIT));
    if (!search_win) {
        /* is there anything? (no window for nothing: obs WF24) */
        g_found = 0;
        s_probe = TRUE;
        s_cpy(s_path, s_start, sizeof s_path);
        search_dir(s_pattern, s_subdirs);
        s_probe = FALSE;
        if (!g_found) {
            SetCursor(oc);
            no_match();
            return;
        }
    }
    wsprintf(t, load_str(IDS_SEARCHTITLE), (LPSTR)whole);
    if (!search_win) {
        MDICREATESTRUCT mc;
        mc.szClass = cls_search;
        mc.szTitle = t;
        mc.hOwner = g_hinst;
        mc.x = mc.y = mc.cx = mc.cy = CW_USEDEFAULT;
        mc.style = 0;
        mc.lParam = 0;
        search_win = (HWND)SendMessage(g_mdi, WM_MDICREATE, 0, (LPARAM)(LPMDICREATESTRUCT)&mc);
        if (!search_win) {
            SetCursor(oc);
            return;
        }
    } else {
        SetWindowText(search_win, t);
        SendMessage(g_mdi, WM_MDIACTIVATE, (WPARAM)search_win, 0);
    }
    SendMessage(search_lb, WM_SETREDRAW, FALSE, 0);
    SendMessage(search_lb, LB_RESETCONTENT, 0, 0);
    arena_free(&s_arena);
    changes = 0;
    g_found = 0;
    s_cpy(s_path, s_start, sizeof s_path);
    search_dir(s_pattern, s_subdirs);
    if (g_found)
        SendMessage(search_lb, LB_SETSEL, TRUE, 0);
    measure();
    SendMessage(search_lb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(search_lb, NULL, TRUE);
    SetCursor(oc);
    status_update();
    if (!g_found) {
        /* the files went since the last search: the window goes too (an
           MDI child, closed through the MDI client) */
        no_match();
        SendMessage(g_mdi, WM_MDIDESTROY, (WPARAM)search_win, 0);
    }
}

/* KERNEL's FileCdr reported a change on drive `drive` (main.c): with the
   Search Results window up for that drive, 3.1 asks (obs WF20, a
   question box titled "Search Results: ", Yes the default) and searches
   again on Yes; a change while the box is up asks again after it (obs
   WF20: SNAP's screenshot file, made while the box was up, brought a
   second box, and the next a third). Not at once: what was posted before
   comes first (scenario WF10: a close posted just after a change closes
   File Manager on 3.1 with no box), so the question is posted to the
   window (WM_SEARCHASK). UNVERIFIED: whether a change on another drive
   asks too (here: no). The first change after the search (or a View
   command) does not ask yet, the next does (obs WF30, WF31, WW4). */
#define WM_SEARCHASK    (WM_USER + 0x40)
static BOOL ask_posted, asking, ask_again;

void search_changed(char drive)
{
    if (!search_win || (drive | 0x20) != (s_start[0] | 0x20))
        return;
    if (asking) {
        ask_again = TRUE;
        return;
    }
    if (++changes < 2)
        return;
    if (!ask_posted) {
        ask_posted = TRUE;
        PostMessage(search_win, WM_SEARCHASK, 0, 0);
    }
}

static void search_ask(void)
{
    char t[PATHLEN + 40];
    ask_posted = FALSE;
    asking = TRUE;
    do {
        ask_again = FALSE;
        wsprintf(t, load_str(IDS_SEARCHTITLE), (LPSTR)"");
        if (MessageBox(g_frame, load_str(IDS_SEARCHCHANGED), t, MB_YESNO | MB_ICONQUESTION) == IDYES)
            run_search();
    } while (ask_again && search_win);
    asking = FALSE;
}

/** @brief Window > Refresh in the Search Results window: the search done
 *  again. */
void search_refresh(void)
{
    if (search_win)
        run_search();
}

BOOL CALLBACK _export SearchDlgProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemText(h, IDD_PATTERN, s_pattern);
        SetDlgItemText(h, IDD_START, s_dir ? s_dir->path : "C:\\");
        CheckDlgButton(h, IDD_SUBDIRS, s_subdirs);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDOK:
            GetDlgItemText(h, IDD_PATTERN, s_pattern, sizeof s_pattern);
            GetDlgItemText(h, IDD_START, s_start, sizeof s_start);
            s_subdirs = IsDlgButtonChecked(h, IDD_SUBDIRS);
            if (!s_pattern[0])
                s_cpy(s_pattern, "*.*", sizeof s_pattern);
            path_upper(s_start);
            if (!lfn_path(s_start))
                s_upper(s_pattern);
            EndDialog(h, 1);
            if (s_dir)
                s_view = s_dir->view & VIEW_DETAILMASK;
            run_search();
            return TRUE;
        case IDCANCEL:
            EndDialog(h, 0);
            return TRUE;
        case IDD_HELP:
            WinHelp(g_frame, load_str(IDS_HELPFILE), HELP_CONTEXT, 5000L + IDM_SEARCH);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

void file_search(LPDIRWIN d)
{
    s_dir = d;
    /* the pattern: the selected file's, as 3.1 starts with ("*.TTF"
       with ARIALI.TTF selected: obs WF3) */
    if (d) {
        HGLOBAL h = selected_text(d, FALSE);
        char name[PATHLEN];
        LPCSTR p;
        if (h) {
            p = (LPCSTR)GlobalLock(h);
            if (next_name(&p, name, sizeof name) && *s_ext(name)) {
                s_cpy(s_pattern, "*.", sizeof s_pattern);
                s_cat(s_pattern, s_ext(name), sizeof s_pattern);
            } else if (!s_pattern[0]) {
                s_cpy(s_pattern, "*.*", sizeof s_pattern);
            }
            GlobalUnlock(h);
            GlobalFree(h);
        }
    }
    run_dialog("DLG_SEARCH", (FARPROC)SearchDlgProc);
}

static void draw_item(DRAWITEMSTRUCT FAR *di)
{
    char t[PATHLEN];
    HDC dc = di->hDC;
    RECT r = di->rcItem;
    BOOL sel = (di->itemState & ODS_SELECTED) != 0;
    BOOL filled = sel && GetFocus() == di->hwndItem;
    LPDENTRY e = (LPDENTRY)di->itemData;
    int ty = r.top + (g_dyitem - g_dytext + 1) / 2;
    HFONT of;
    if ((int)di->itemID < 0)
        return;
    SendMessage(di->hwndItem, LB_GETTEXT, di->itemID, (LPARAM)(LPSTR)t);
    if (g_lower && !(e && e->islong))
        s_lower(t);
    of = SelectObject(dc, g_font);
    fill_sys(dc, &r, filled ? COLOR_HIGHLIGHT : COLOR_WINDOW);
    SetTextColor(dc, GetSysColor(filled ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
    SetBkMode(dc, TRANSPARENT);
    bm_draw(dc, r.left + 2, r.top, e ? e->pic : BM_FILE, filled);   /* as with details (WF10) */
    TextOut(dc, r.left + 19, ty, t, s_len(t));
    if (e && s_view)
        dir_details(dc, r.left + 26 + s_widest, ty, s_view, e);
    SelectObject(dc, of);
    if (sel && !filled) {
        HBRUSH hb = CreateSolidBrush(GetSysColor(COLOR_HIGHLIGHT));
        InflateRect(&r, -1, 0);
        FrameRect(dc, &r, hb);
        DeleteObject(hb);
        r = di->rcItem;
    }
    if (di->itemState & ODS_FOCUS) {
        SetTextColor(dc, GetSysColor(filled ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
        SetBkColor(dc, GetSysColor(filled ? COLOR_HIGHLIGHT : COLOR_WINDOW));
        DrawFocusRect(dc, &r);
    }
}

/* the selection as "C:\A\B.TXT C:\C.TXT " (file commands from here) */
HGLOBAL search_selected(void)
{
    int n = (int)SendMessage(search_lb, LB_GETCOUNT, 0, 0), i;
    DWORD need = 1;
    HGLOBAL h;
    LPSTR p;
    char t[PATHLEN];
    /* as long as the names need, within one segment (else none) */
    for (i = 0; i < n; i++)
        if (SendMessage(search_lb, LB_GETSEL, i, 0) > 0)
            need += SendMessage(search_lb, LB_GETTEXTLEN, i, 0) + 1;
    if (need > 0xFFF0L)
        return NULL;
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, need);
    if (!h)
        return NULL;
    p = (LPSTR)GlobalLock(h);
    for (i = 0; i < n; i++)
        if (SendMessage(search_lb, LB_GETSEL, i, 0) > 0) {
            SendMessage(search_lb, LB_GETTEXT, i, (LPARAM)(LPSTR)t);
            lstrcpy(p, t);
            p += s_len(p);
            *p++ = ' ';
        }
    *p = 0;
    GlobalUnlock(h);
    return h;
}

/* for FM_GETFILESEL (ext.c): the selected entries; the want-th (or the
   last, if fewer) into name and, as FMS_GETFILESEL's first members, its
   time, date, size and attributes; returns how many are selected */
int search_sel(int want, LPSTR name, LPVOID fmsel, BOOL all)
{
    int n = search_lb ? (int)SendMessage(search_lb, LB_GETCOUNT, 0, 0) : 0, i, k = 0, at = -1;
    for (i = 0; i < n; i++) {
        LPDENTRY e;
        if (SendMessage(search_lb, LB_GETSEL, i, 0) <= 0)
            continue;
        e = (LPDENTRY)SendMessage(search_lb, LB_GETITEMDATA, i, 0);
        if (e && e->islong && !all)
            continue;
        if (k <= want)
            at = i;
        k++;
    }
    if (name && at >= 0) {
        /* only the entry asked for is looked up */
        FINDBUF f;
        LPBYTE p = fmsel;
        SendMessage(search_lb, LB_GETTEXT, at, (LPARAM)name);
        if (fs_stat(name, &f) != 0) {
            /* the file went since the search: nothing known of it */
            f.time = f.date = 0;
            f.size = 0;
            f.attr = 0;
        }
        *(WORD FAR *)p = f.time;
        *(WORD FAR *)(p + 2) = f.date;
        *(DWORD FAR *)(p + 4) = f.size;
        p[8] = f.attr;
    }
    return k;
}

/* a new list font (Options > Font): the lines' height */
void search_newfont(void)
{
    if (search_lb) {
        SendMessage(search_lb, LB_SETITEMHEIGHT, 0, MAKELPARAM(g_dyitem, 0));
        measure();
        InvalidateRect(search_lb, NULL, TRUE);
    }
}

/* the directory the search started from */
LPCSTR search_start(void)
{
    return s_start;
}

static void open_selected(void)
{
    char t[PATHLEN];
    int i = (int)SendMessage(search_lb, LB_GETCARETINDEX, 0, 0);
    if (i < 0 || SendMessage(search_lb, LB_GETTEXT, i, (LPARAM)(LPSTR)t) == LB_ERR)
        return;
    if ((UINT)ShellExecute(g_frame, NULL, t, NULL, NULL, SW_SHOWNORMAL) > 32 && g_minonrun)
        ShowWindow(g_frame, SW_MINIMIZE);
}

static LPCSTR line_name(HWND lb, int i)
{
    LPDENTRY e = (LPDENTRY)SendMessage(lb, LB_GETITEMDATA, i, 0);
    return e ? e->name : NULL;
}

LRESULT CALLBACK _export SearchWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_SEARCHASK:
        search_ask();
        return 0;
    case WM_CREATE:
        search_win = w;
        search_lb = CreateWindow("ListBox", NULL,
                                 WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_SORT |
                                 LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOINTEGRALHEIGHT |
                                 LBS_WANTKEYBOARDINPUT | LBS_EXTENDEDSEL,
                                 0, 0, 0, 0, w, (HMENU)ID_DIRLIST, g_hinst, NULL);
        return 0;
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED)
            MoveWindow(search_lb, -1, -1, LOWORD(lp) + 2, HIWORD(lp) + 2, TRUE);
        break;
    case WM_SETFOCUS:
        SetFocus(search_lb);
        break;
    case WM_MEASUREITEM:
        ((MEASUREITEMSTRUCT FAR *)lp)->itemHeight = g_dyitem;
        return TRUE;
    case WM_DRAWITEM:
        draw_item((DRAWITEMSTRUCT FAR *)lp);
        return TRUE;
    case WM_COMMAND:
        if (wp == ID_DIRLIST) {
            if (HIWORD(lp) == LBN_DBLCLK)
                open_selected();
            else if (HIWORD(lp) == LBN_SELCHANGE)
                ext_selchange();
            else if (HIWORD(lp) == LBN_SETFOCUS || HIWORD(lp) == LBN_KILLFOCUS)
                InvalidateRect(search_lb, NULL, FALSE);
            return 0;
        }
        break;
    case WM_VKEYTOITEM:
        if (wp == VK_RETURN) {
            open_selected();
            return -2;
        }
        return -1;
    case WM_CHARTOITEM:
        return find_name(search_lb, wp, line_name);
    case WM_MDIACTIVATE:
        status_update();
        break;
    case WM_PAINT:
        if (IsIconic(w)) {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(w, &ps);
            DrawIcon(dc, 0, 0, LoadIcon(g_hinst, MAKEINTRESOURCE(IDI_DIR)));
            EndPaint(w, &ps);
            return 0;
        }
        break;
    case WM_DESTROY:
        search_win = NULL;
        ask_posted = FALSE;             /* (its question went with it) */
        search_lb = NULL;
        arena_free(&s_arena);
        g_found = 0;
        status_update();
        break;
    }
    return DefMDIChildProc(w, msg, wp, lp);
}

BOOL search_register(void)
{
    WNDCLASS wc;
    wc.style = 0;
    wc.lpfnWndProc = SearchWndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = g_hinst;
    wc.hIcon = NULL;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = cls_search;
    return RegisterClass(&wc);
}
