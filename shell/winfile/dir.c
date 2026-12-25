/*
 * dir.c - w16 File Manager: the file list (class WFS_Dir, child 2 of a
 * directory window, holding an owner-drawn ListBox, child 6, of its own
 * size; WF1, WF2: LBS_NOTIFY | LBS_SORT | LBS_OWNERDRAWFIXED |
 * LBS_NOINTEGRALHEIGHT | LBS_WANTKEYBOARDINPUT | LBS_EXTENDEDSEL |
 * LBS_DISABLENOSCROLL, WS_BORDER, with LBS_MULTICOLUMN and WS_HSCROLL in
 * the Name view, WS_VSCROLL and WS_HSCROLL with details).
 *
 * Observed (WF1-WF3; MS Sans Serif 8 on VGA): ".." first (not in the
 * root), then the directories, then the files, in the sort order; the
 * first entry after ".." selected when a directory is shown. Name view:
 * columns as wide as the widest name plus 21; a line's picture 3 pixels
 * into it, the name 18 pixels after the picture's start; the selected
 * line is highlighted the whole column wide. Details: sizes without
 * separators, right-aligned; the date and time as [intl] gives them.
 */
#include "winfile.h"

static char cls_dir[] = "WFS_Dir";

#define DIR_PICX    3                   /* the picture, into the line */
#define DIR_TEXTX   (DIR_PICX + 17)     /* the name */
/* the details' columns: right edges after the widest name (size, date,
   time) and the attributes' left edge */
#define DX_SIZE     59
#define DX_DATE     55
#define DX_TIME     67
#define DX_FLAGS    33

LPDENTRY dir_item(LPDIRWIN d, int i)
{
    LRESULT r = SendMessage(d->dirlb, LB_GETITEMDATA, i, 0);
    return (r == LB_ERR || !r) ? NULL : (LPDENTRY)r;
}

static int kind_rank(LPDENTRY e)
{
    if (e->pic == BM_PARENT)
        return 0;
    if (e->attr & ATTR_DIR)
        return 1;
    return 2;
}

/* WM_COMPAREITEM: ".." first, then the directories, then the files,
   each by the sort (size and date: largest and newest first; directories
   too, by what DOS says of them: WF03 S03), then by name */
static int compare(LPDIRWIN d, LPDENTRY a, LPDENTRY b)
{
    int ra = kind_rank(a), rb = kind_rank(b), c;
    if (ra != rb)
        return ra < rb ? -1 : 1;
    if (ra > 0) {
        switch (d->sort) {
        case SORT_TYPE:
            c = lstrcmpi(s_ext(a->name), s_ext(b->name));
            if (c)
                return c;
            break;
        case SORT_SIZE:
            if (a->size != b->size)
                return a->size > b->size ? -1 : 1;
            break;
        case SORT_DATE:
            if (a->date != b->date)
                return a->date > b->date ? -1 : 1;
            if (a->time != b->time)
                return a->time > b->time ? -1 : 1;
            break;
        }
    }
    return lstrcmpi(a->name, b->name);
}

/* the file's kind for the File Type choice: ATTR_DIR, ATTR_PROGS,
   ATTR_DOCS or ATTR_OTHER (worked out once a file) */
static WORD kind_of(FINDBUF FAR *f)
{
    if (f->attr & ATTR_DIR)
        return ATTR_DIR;
    if (is_program(f->name))
        return ATTR_PROGS;
    if (is_document(f->name))
        return ATTR_DOCS;
    return ATTR_OTHER;
}

/* does the file pass the window's File Type choice? */
static BOOL wanted(LPDIRWIN d, FINDBUF FAR *f, WORD kind)
{
    if ((f->attr & ATTR_HS) && !(d->attribs & ATTR_HS))
        return FALSE;
    return (d->attribs & kind) != 0;
}

static BYTE pic_of(BYTE attr, WORD kind)
{
    if (attr & ATTR_DIR)
        return BM_CLOSED;
    if (attr & ATTR_HS)
        return BM_SYSFILE;
    return kind == ATTR_PROGS ? BM_PROGRAM : kind == ATTR_DOCS ? BM_DOC : BM_FILE;
}

static void add(LPDIRWIN d, FINDBUF FAR *f, BYTE pic)
{
    LPDENTRY e = (LPDENTRY)arena_alloc(&d->darena, sizeof(DENTRY) + s_len(f->name));
    if (!e)
        return;
    e->size = f->size;
    e->date = f->date;
    e->time = f->time;
    e->attr = f->attr;
    e->pic = pic;
    e->sel = 0;
    e->islong = f->h && lfn_name(f->name);
    s_cpy(e->name, f->name, s_len(f->name) + 1);
    SendMessage(d->dirlb, LB_ADDSTRING, 0, (LPARAM)e);
}

/* the widest name, for the columns */
static int widest(LPDIRWIN d)
{
    int n = (int)SendMessage(d->dirlb, LB_GETCOUNT, 0, 0), i, w = 0;
    HDC dc = GetDC(d->dirlb);
    HFONT of = SelectObject(dc, g_font);
    for (i = 0; i < n; i++) {
        LPDENTRY e = dir_item(d, i);
        char t[PATHLEN];
        int x;
        if (!e)
            continue;
        show_name(t, e->pic == BM_PARENT ? ".." : e->name, e->islong);
        x = LOWORD(GetTextExtent(dc, t, s_len(t)));
        if (x > w)
            w = x;
    }
    SelectObject(dc, of);
    ReleaseDC(d->dirlb, dc);
    return w;
}

/* the width of a line with details: as far as the attributes' "rhsa", in
   WfW's look to where they begin (which pane widths have a scroll bar:
   WF03, WF05, WK03) */
static int details_width(LPDIRWIN d)
{
    int x = DIR_TEXTX + (d->colw - 21);
    if (d->view & VIEW_SIZE)
        x += DX_SIZE;
    if (d->view & VIEW_DATE)
        x += DX_DATE;
    if (d->view & VIEW_TIME)
        x += DX_TIME;
    if (d->view & VIEW_FLAGS)
        x += DX_FLAGS + (g_wfw ? 0 : 4 * g_dxtext);     /* (WF05; WfW: WK03) */
    return x;
}

void dir_columns(LPDIRWIN d)
{
    d->colw = widest(d) + 21;
    if ((d->view & VIEW_DETAILMASK) == VIEW_NAMEONLY)
        SendMessage(d->dirlb, LB_SETCOLUMNWIDTH, d->colw, 0);
    else
        SendMessage(d->dirlb, LB_SETHORIZONTALEXTENT, details_width(d), 0);
}

/* read the directory into the list */
void dir_read(LPDIRWIN d)
{
    char spec[PATHLEN];
    FINDBUF f;
    int a = ATTR_DIR | ATTR_READONLY | ATTR_ARCHIVE | ((d->attribs & ATTR_HS) ? ATTR_HS : 0);

    g_free_unknown &= ~(1UL << d->drive);  /* the drive read again (WF21) */
    drive_forget(d->drive);
    SendMessage(d->dirlb, WM_SETREDRAW, FALSE, 0);
    SendMessage(d->dirlb, LB_RESETCONTENT, 0, 0);
    arena_free(&d->darena);
    d->nfiles = 0;
    d->bytes = 0;
    if (s_len(d->path) > 3) {
        FINDBUF up;
        up.name = "..";
        up.h = 0;
        up.attr = ATTR_DIR;
        up.size = 0;
        up.date = up.time = 0;
        add(d, &up, BM_PARENT);
    }
    /* the directories and files matching the pattern (it applies to
       directories too: WF07, none listed with *.TXT), in one pass: the
       list sorts them (compare: directories first) */
    s_cpy(spec, d->path, sizeof spec);
    path_add(spec, d->spec, sizeof spec);
    if (!drive_away(d->drive) && fs_findfirst(spec, a, &f) == 0) {
        do {
            WORD kind;
            if ((f.attr & ATTR_VOLUME) || ((f.attr & ATTR_DIR) && f.name[0] == '.'))
                continue;
            kind = kind_of(&f);
            if (!wanted(d, &f, kind))
                continue;
            add(d, &f, pic_of(f.attr, kind));
            d->nfiles++;                /* "Total n file(s)" counts directories (WF01) */
            d->bytes += f.size;         /* and what DOS says of their size */
        } while (fs_findnext(&f) == 0);
    }
    if (g_wfw)
        dir_shares(d);
    /* nothing at all to list: a line without an entry says so, and counts
       as a file (obs FN7, 3.1 and WfW) */
    if (SendMessage(d->dirlb, LB_GETCOUNT, 0, 0) == 0) {
        SendMessage(d->dirlb, LB_ADDSTRING, 0, 0);
        d->nfiles = 1;
    }
    dir_columns(d);
    {
        int n = (int)SendMessage(d->dirlb, LB_GETCOUNT, 0, 0);
        int first = (n > 1 && s_len(d->path) > 3) ? 1 : 0;
        if (n > 0) {
            SendMessage(d->dirlb, LB_SETCARETINDEX, first, 0);
            /* details start at that line (WF03 S01, WF05) */
            if ((d->view & VIEW_DETAILMASK) != VIEW_NAMEONLY)
                SendMessage(d->dirlb, LB_SETTOPINDEX, first, 0);
        }
    }
    SendMessage(d->dirlb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(d->dirlb, NULL, TRUE);
}

/** @brief Whether the list only says that there is nothing (it does not
 *  take the focus then: obs FN7). */
BOOL dir_empty(LPDIRWIN d)
{
    return SendMessage(d->dirlb, LB_GETCOUNT, 0, 0) == 1 && !dir_item(d, 0);
}

/** @brief The number of selected files and their bytes.
 *  @param one gets the last of them */
int dir_selected_one(LPDIRWIN d, DWORD FAR *bytes, LPDENTRY FAR *one)
{
    int n = (int)SendMessage(d->dirlb, LB_GETCOUNT, 0, 0), i, k = 0;
    *bytes = 0;
    *one = NULL;
    for (i = 0; i < n; i++) {
        if (SendMessage(d->dirlb, LB_GETSEL, i, 0) > 0) {
            LPDENTRY e = dir_item(d, i);
            if (e && e->pic != BM_PARENT) {
                k++;
                *one = e;
                *bytes += e->size;
            }
        }
    }
    return k;
}

int dir_selected(LPDIRWIN d, DWORD FAR *bytes)
{
    LPDENTRY one;
    return dir_selected_one(d, bytes, &one);
}

/** @brief Line i's entry gets another name (Rename: before the list is read
 *  again the selection is kept by the names). */
void dir_renamed(LPDIRWIN d, int i, LPCSTR name)
{
    LPDENTRY e = dir_item(d, i), n;
    if (!e || !(n = (LPDENTRY)arena_alloc(&d->darena, sizeof(DENTRY) + s_len(name))))
        return;
    *n = *e;
    s_cpy(n->name, name, s_len(name) + 1);
    SendMessage(d->dirlb, LB_SETITEMDATA, i, (LPARAM)n);
}

/** @brief The shared directories' pictures again, after one was shared or
 *  is no longer. */
void dir_shares(LPDIRWIN d)
{
    int n = (int)SendMessage(d->dirlb, LB_GETCOUNT, 0, 0), i;
    char path[PATHLEN];
    for (i = 0; i < n; i++) {
        LPDENTRY e = dir_item(d, i);
        BYTE pic;
        RECT r;
        if (!e || !(e->attr & ATTR_DIR) || e->pic == BM_PARENT)
            continue;
        s_cpy(path, d->path, sizeof path);
        path_add(path, e->name, sizeof path);
        pic = net_shared(path) ? BM_SHARED : BM_CLOSED;
        if (pic == e->pic)
            continue;
        e->pic = pic;
        if (SendMessage(d->dirlb, LB_GETITEMRECT, i, (LPARAM)(RECT FAR *)&r) != LB_ERR)
            InvalidateRect(d->dirlb, &r, FALSE);
    }
}

/* ---- keeping the selection over a new listing (a view or sort change):
   the selected names, the caret's first ---- */

/* the saved selection: the caret's line, then the caret's name and the
   selected names, ending with an empty one; a huge block (4,000 names
   pass 64 KB), its slots a power of two, 16 bytes for 8.3 names, so that
   none spans two segments */
static WORD sel_slot;                   /* kept in the first one too */
typedef LPSTR HPSELNAMES;               /* the block's start */

/* the selector step from one 64 KB piece of a block to the next */
static WORD ahincr(void)
{
    static WORD inc;
    if (!inc)
        inc = LOWORD((DWORD)GetProcAddress(GetModuleHandle("KERNEL"), "__AHINCR"));
    return inc;
}

/* name slot k (slot 0 before them: the caret's line) */
static LPSTR sel_name(HPSELNAMES p, long k)
{
    DWORD off = (DWORD)OFFSETOF(p) + (DWORD)(k + 1) * sel_slot;
    return (LPSTR)MAKELP(SELECTOROF(p) + (WORD)(off >> 16) * ahincr(), (WORD)off);
}

HGLOBAL dir_sel_save(LPDIRWIN d)
{
    int n, i, caret;
    long k = 1;
    HGLOBAL h;
    HPSELNAMES p;
    LPDENTRY c;
    if (!d->dirlb)
        return NULL;
    n = (int)SendMessage(d->dirlb, LB_GETCOUNT, 0, 0);
    sel_slot = 16;
    for (i = 0; i < n; i++) {
        c = dir_item(d, i);
        while (c && (WORD)s_len(c->name) >= sel_slot)
            sel_slot *= 2;
    }
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, ((long)n + 3) * sel_slot);
    if (!h)
        return NULL;
    p = (HPSELNAMES)GlobalLock(h);
    caret = (int)SendMessage(d->dirlb, LB_GETCARETINDEX, 0, 0);
    ((WORD FAR *)p)[0] = caret;
    ((WORD FAR *)p)[1] = sel_slot;
    c = dir_item(d, caret);
    if (c)
        s_cpy(sel_name(p, 0), c->name, sel_slot);
    for (i = 0; i < n; i++)
        if (SendMessage(d->dirlb, LB_GETSEL, i, 0) > 0) {
            LPDENTRY e = dir_item(d, i);
            if (e)
                s_cpy(sel_name(p, k++), e->name, sel_slot);
        }
    GlobalUnlock(h);
    return h;
}

void dir_sel_restore(LPDIRWIN d, HGLOBAL h)
{
    int n, i, first = -1, caret;
    long k, next = 1;
    HPSELNAMES p;
    BOOL details = (d->view & VIEW_DETAILMASK) != VIEW_NAMEONLY;
    if (!h)
        return;
    p = (HPSELNAMES)GlobalLock(h);
    caret = ((WORD FAR *)p)[0];
    sel_slot = ((WORD FAR *)p)[1];
    n = (int)SendMessage(d->dirlb, LB_GETCOUNT, 0, 0);
    if (!*sel_name(p, 1)) {
        /* nothing was selected: the caret keeps its line, and with
           details the list starts there (WF03 S01, S04: ".." scrolled
           away) */
        if (caret >= 0 && caret < n) {
            SendMessage(d->dirlb, LB_SETCARETINDEX, caret, 0);
            if (details)
                SendMessage(d->dirlb, LB_SETTOPINDEX, caret, 0);
        }
    } else {
        /* the same names selected, the caret on its name; the list starts
           at the top (WF02 S05; but WF5 E06, the same keys, once started
           a line down: UNVERIFIED). The names were saved in the list's
           order: read again in the same order, each is the next one
           (a sort changed: looked for) */
        for (i = 0; i < n; i++) {
            LPDENTRY e = dir_item(d, i);
            BOOL found = FALSE;
            if (!e)
                continue;
            if (*sel_name(p, next) && !lstrcmp(sel_name(p, next), e->name)) {
                found = TRUE;
                next++;
            } else {
                for (k = 1; *sel_name(p, k); k++)
                    if (!lstrcmp(sel_name(p, k), e->name)) {
                        found = TRUE;
                        break;
                    }
            }
            if (found) {
                SendMessage(d->dirlb, LB_SETSEL, TRUE, MAKELPARAM(i, 0));
                if (first < 0)
                    first = i;
            }
            if (*sel_name(p, 0) && !lstrcmp(sel_name(p, 0), e->name))
                SendMessage(d->dirlb, LB_SETCARETINDEX, i, 0);
        }
        if (details)
            SendMessage(d->dirlb, LB_SETTOPINDEX, 0, 0);
    }
    GlobalUnlock(h);
    GlobalFree(h);
}

/* the list's style for the view: the Name view is a multicolumn list
   scrolled sideways; details scroll both ways. The list is made again
   (a list box's style is fixed when it is made). */
void dir_set_view(LPDIRWIN d)
{
    RECT r;
    DWORD style = WS_CHILD | WS_VISIBLE | WS_BORDER | WS_HSCROLL |
                  LBS_NOTIFY | LBS_SORT | LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT |
                  LBS_WANTKEYBOARDINPUT | LBS_EXTENDEDSEL | LBS_DISABLENOSCROLL;
    /* the list had the focus (none yet when the window is made) */
    BOOL focus = d->dirlb && GetFocus() == d->dirlb;
    HGLOBAL sel = d->ready ? dir_sel_save(d) : NULL;
    if ((d->view & VIEW_DETAILMASK) == VIEW_NAMEONLY)
        style |= LBS_MULTICOLUMN;
    else
        style |= WS_VSCROLL;
    GetClientRect(d->dir, &r);
    if (d->dirlb)
        DestroyWindow(d->dirlb);
    d->dirlb = CreateWindow("ListBox", NULL, style, 0, 0, r.right, r.bottom,
                            d->dir, (HMENU)ID_DIRLIST, g_hinst, NULL);
    /* 3.1's list box grows a made window by its border all round: put it
       back where it belongs (seen with WF03's dump) */
    if (d->dirlb) {
        MoveWindow(d->dirlb, 0, 0, r.right, r.bottom, FALSE);
        dnd_subclass(d->dirlb);
    }
    if (d->ready) {
        dir_read(d);
        dir_sel_restore(d, sel);
    }
    if (focus)
        SetFocus(d->dirlb);
}

/** @brief A line's details in the columns the view has.
 *  @param x past the widest name; the columns' right edges follow from it
 *  (WF2 A02: the size's 59 on, the date's 55 past that; WF03)
 *  @param ty the text's top */
void dir_details(HDC dc, int x, int ty, WORD view, const DENTRY FAR *e)
{
    char t[40];
    int tw;
    if (view & VIEW_SIZE) {
        x += DX_SIZE;
        if (!(e->attr & ATTR_DIR)) {
            s_utoa(t, e->size);
            tw = LOWORD(GetTextExtent(dc, t, s_len(t)));
            TextOut(dc, x - tw, ty, t, s_len(t));
        }
    }
    if (view & VIEW_DATE) {
        x += DX_DATE;
        fmt_date(t, e->date);
        tw = LOWORD(GetTextExtent(dc, t, s_len(t)));
        TextOut(dc, x - tw, ty, t, s_len(t));
    }
    if (view & VIEW_TIME) {
        x += DX_TIME;
        fmt_time(t, e->time);
        if (g_lower && !e->islong)      /* (as the name: obs LF1) */
            s_lower(t);
        tw = LOWORD(GetTextExtent(dc, t, s_len(t)));
        TextOut(dc, x - tw, ty, t, s_len(t));
    }
    if (view & VIEW_FLAGS) {
        x += DX_FLAGS;
        fmt_attr(t, e->attr);
        if (g_lower && !e->islong)
            s_lower(t);
        TextOut(dc, x, ty, t, s_len(t));
    }
}

/** @brief The next line whose name begins with a letter, after the caret's
 *  and round (obs WF30: Z, Z goes from ZZZ to the directory ZULU).
 *  @return the line, or -1 */
int find_name(HWND lb, int ch, LPCSTR (*name)(HWND, int))
{
    int n = (int)SendMessage(lb, LB_GETCOUNT, 0, 0), i = (int)SendMessage(lb, LB_GETCARETINDEX, 0, 0), k;
    char c = (char)(DWORD)AnsiUpper((LPSTR)(DWORD)(BYTE)ch), f;
    if (n <= 0)
        return -1;
    for (k = 1; k <= n; k++) {
        LPCSTR s = name(lb, (i + k) % n);
        if (!s)
            continue;
        f = (char)(DWORD)AnsiUpper((LPSTR)(DWORD)(BYTE)s[0]);
        if (f == c)
            return (i + k) % n;
    }
    return -1;
}

static LPCSTR line_name(HWND lb, int i)
{
    LPDENTRY e = (LPDENTRY)SendMessage(lb, LB_GETITEMDATA, i, 0);
    return e && e->pic != BM_PARENT ? e->name : NULL;
}

/* ---- drawing ---- */

static void draw_item(LPDIRWIN d, DRAWITEMSTRUCT FAR *di)
{
    LPDENTRY e = (LPDENTRY)di->itemData;
    HDC dc = di->hDC;
    RECT r = di->rcItem, box;
    BOOL sel = (di->itemState & ODS_SELECTED) != 0;
    BOOL focus = (di->itemState & ODS_FOCUS) != 0;
    /* a selection in a list without the focus is only framed (WF03 S13) */
    BOOL filled = sel && GetFocus() == di->hwndItem;
    HFONT of;
    char t[PATHLEN];
    BOOL details = (d->view & VIEW_DETAILMASK) != VIEW_NAMEONLY;
    /* with details everything starts a pixel further left (WF03) */
    int left = r.left - (details ? 1 : 0);
    int x = left + DIR_PICX, ty = r.top + (g_dyitem - g_dytext + 1) / 2;

    if ((int)di->itemID < 0)
        return;
    if (!e) {
        LPSTR s = load_str(drive_away(d->drive) ? IDS_NETNODRIVE : IDS_NOFILES);
        of = SelectObject(dc, g_font);
        fill_sys(dc, &r, COLOR_WINDOW);
        SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
        SetBkMode(dc, TRANSPARENT);
        TextOut(dc, r.left, r.top, s, s_len(s));
        SelectObject(dc, of);
        return;
    }
    of = SelectObject(dc, g_font);
    box = r;
    if (filled) {
        fill_sys(dc, &box, COLOR_HIGHLIGHT);
        SetTextColor(dc, GetSysColor(COLOR_HIGHLIGHTTEXT));
    } else {
        fill_sys(dc, &box, COLOR_WINDOW);
        SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    }
    SetBkMode(dc, TRANSPARENT);
    if (!e->sel)                        /* e->sel: being dragged (dnd.c) */
        bm_draw(dc, x, r.top, e->pic, filled);
    show_name(t, e->name, e->islong);
    if (e->pic == BM_PARENT)
        t[0] = 0;
    TextOut(dc, left + DIR_TEXTX, ty, t, s_len(t));
    if ((d->view & VIEW_DETAILMASK) != VIEW_NAMEONLY && e->pic != BM_PARENT) {
        dir_details(dc, left + DIR_TEXTX + (d->colw - 21) + 1, ty, d->view, e);
    }
    if (sel && !filled) {
        /* a pixel in from the line's sides (WF03 S12) */
        HBRUSH hb = CreateSolidBrush(GetSysColor(COLOR_HIGHLIGHT));
        InflateRect(&box, -1, 0);
        FrameRect(dc, &box, hb);
        DeleteObject(hb);
    }
    SelectObject(dc, of);
    if (focus) {
        /* the pattern in the line's colours: on a selected line black and
           yellow dots on the highlight (WF3 B00) */
        SetBkColor(dc, GetSysColor(filled ? COLOR_HIGHLIGHT : COLOR_WINDOW));
        DrawFocusRect(dc, &r);
    }
}

/* ---- the window ---- */

/* the pane's window is always a directory window's child: its record
   straight from it (dirwin_of's class check at every item drawn and
   compared cost a GetClassName) */
static LPDIRWIN me(HWND w)
{
    return (LPDIRWIN)GetWindowLong(GetParent(w), 0);
}

LRESULT CALLBACK _export DirWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    LPDIRWIN d;
    switch (msg) {
    case WM_SIZE:
        d = me(w);
        if (d && d->dirlb)
            MoveWindow(d->dirlb, 0, 0, LOWORD(lp), HIWORD(lp), TRUE);
        return 0;
    case WM_SETFOCUS:
        d = me(w);
        if (d && d->dirlb)
            SetFocus(d->dirlb);
        return 0;
    case WM_MEASUREITEM:
        ((MEASUREITEMSTRUCT FAR *)lp)->itemHeight = g_dyitem;
        return TRUE;
    case WM_DRAWITEM:
        d = me(w);
        if (d)
            draw_item(d, (DRAWITEMSTRUCT FAR *)lp);
        return TRUE;
    case WM_COMPAREITEM:
        d = me(w);
        if (!d)
            return 0;
        {
            COMPAREITEMSTRUCT FAR *ci = (COMPAREITEMSTRUCT FAR *)lp;
            return compare(d, (LPDENTRY)ci->itemData1, (LPDENTRY)ci->itemData2);
        }
    case WM_DELETEITEM:
        return TRUE;
    case WM_COMMAND:
        d = me(w);
        if (!d || wp != ID_DIRLIST)
            break;
        switch (HIWORD(lp)) {
        case LBN_SETFOCUS:
            d->lastpane = ID_DIRLIST;
            if (g_wfw && d->stleft == ST_DRIVE && d->ready)
                d->stleft = ST_SELECTED;
            /* fall through */
        case LBN_KILLFOCUS: {
            /* the selected lines are filled or framed with the focus:
               only they are drawn again (a drop target's frame elsewhere
               stays, obs WF11) */
            int n = (int)SendMessage(d->dirlb, LB_GETCOUNT, 0, 0), i;
            if (SendMessage(d->dirlb, LB_GETSELCOUNT, 0, 0) <= 0)
                n = 0;
            for (i = 0; i < n; i++)
                if (SendMessage(d->dirlb, LB_GETSEL, i, 0) > 0) {
                    RECT r;
                    if (SendMessage(d->dirlb, LB_GETITEMRECT, i, (LPARAM)(RECT FAR *)&r) != LB_ERR)
                        InvalidateRect(d->dirlb, &r, FALSE);
                }
            status_update();
            break;
        }
        case LBN_SELCHANGE:
            status_set(d, ST_SELECTED);
            ext_selchange();
            break;
        case LBN_DBLCLK:
            SendMessage(g_frame, WM_COMMAND, IDM_OPEN, 0);
            break;
        }
        return 0;
    case WM_CHARTOITEM:
        d = me(w);
        return d ? find_name(d->dirlb, wp, line_name) : -1;
    case WM_VKEYTOITEM:
        d = me(w);
        if (!d)
            return -1;
        if (wp == VK_TAB) {
            HWND next = GetKeyState(VK_SHIFT) < 0 ?
                        (d->panes == PANES_DIR ? d->drives : d->treelb) : d->drives;
            SetFocus(next);
            return -2;
        }
        if (wp == VK_RETURN) {
            SendMessage(g_frame, WM_COMMAND, IDM_OPEN, 0);
            return -2;
        }
        return -1;
    }
    return DefWindowProc(w, msg, wp, lp);
}

BOOL dir_register(void)
{
    WNDCLASS wc;
    wc.style = 0;
    wc.lpfnWndProc = DirWndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = g_hinst;
    wc.hIcon = NULL;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszMenuName = NULL;
    wc.lpszClassName = cls_dir;
    return RegisterClass(&wc);
}
