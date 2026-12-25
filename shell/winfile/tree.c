/*
 * tree.c - w16 File Manager: the directory tree (class DirTree, child 5
 * of a directory window, holding an owner-drawn ListBox, child 3, of its
 * own size; WF1: style LBS_NOTIFY | LBS_OWNERDRAWFIXED |
 * LBS_NOINTEGRALHEIGHT | LBS_WANTKEYBOARDINPUT | LBS_DISABLENOSCROLL,
 * WS_BORDER and both scroll bars).
 *
 * Observed (WF1, WF2; MS Sans Serif 8 on VGA): lines 16 pixels high; a
 * level's folder picture 18 pixels right of its parent's, the root's at
 * x 3; the name 4 pixels after the picture; a vertical line 8 pixels into
 * the parent's picture, down the children (to the middle of the last),
 * and from it a horizontal line through each child's middle to 4 pixels
 * before its picture. The selected directory has the open folder; its
 * picture and name stand on a highlight-coloured box from 3 pixels before
 * the picture, the whole line high, with the focus rectangle on its edge
 * when the tree has the focus, else only a frame of that colour. With
 * Indicate Expandable Branches, folders show "+" when they have
 * subdirectories not shown and "-" when they are expanded (WF2 A06).
 */
#include "winfile.h"

static char cls_tree[] = "DirTree";

#define TREE_X0     3                   /* the root's picture */
#define TREE_DX     18                  /* a level's indent */

static int pic_x(int level)
{
    return TREE_X0 + level * TREE_DX;
}

static LPTNODE item(LPDIRWIN d, int i)
{
    LRESULT r = SendMessage(d->treelb, LB_GETITEMDATA, i, 0);
    return r == LB_ERR ? NULL : (LPTNODE)r;
}

/* "C:\" for the root, else "C:\A\B" */
void tree_path_of(LPTNODE n, LPSTR buf, int drive)
{
    LPTNODE chain[FS_MAXDEPTH];
    int k = 0;
    buf[0] = (char)('A' + drive);
    buf[1] = ':';
    buf[2] = '\\';
    buf[3] = 0;
    while (n && n->parent && k < FS_MAXDEPTH) {
        chain[k++] = n;
        n = n->parent;
    }
    while (k--)
        path_add(buf, chain[k]->name, PATHLEN);
}

/** @brief A node of that name: one a collapse gave back (d->tfree, chained
 *  through parent) with room for it, else a new one; a tree expanded and
 *  collapsed again and again stays the same size. */
static LPTNODE new_node(LPDIRWIN d, LPCSTR name)
{
    LPTNODE c, FAR *link = &d->tfree;
    WORD room = s_len(name) + 1;
    if (room < 13)
        room = 13;                      /* (any 8.3 name's fits another) */
    for (c = d->tfree; c && c->room < room; c = c->parent)
        link = &c->parent;
    if (c) {
        *link = c->parent;
    } else {
        c = (LPTNODE)arena_alloc(&d->tarena, sizeof(TNODE) + room);
        if (!c)
            return NULL;
        c->room = room;
    }
    s_cpy(c->name, name, c->room);
    return c;
}

static void free_nodes(LPDIRWIN d)
{
    arena_free(&d->tarena);
    d->tfree = NULL;
    d->treeext = 0;
    SendMessage(d->treelb, LB_SETHORIZONTALEXTENT, 0, 0);
}

/* the tree is as wide as its widest line, the selection's box included
   (3.1 scrolls the tree sideways: obs WF24) */
static void widen(LPDIRWIN d, HDC dc, LPTNODE n)
{
    char name[PATHLEN];
    int w;
    show_name(name, n->name, (n->flags & TF_LONG) != 0);
    w = TREE_X0 + n->level * TREE_DX + CX_BM + 3 + LOWORD(GetTextExtent(dc, name, s_len(name))) + 3;
    if (w > d->treeext) {
        d->treeext = w;
        SendMessage(d->treelb, LB_SETHORIZONTALEXTENT, w, 0);
    }
}

static BOOL has_subdirs(LPDIRWIN d, LPCSTR path)
{
    char spec[PATHLEN];
    FINDBUF f;
    int a = ATTR_DIR | ((d->attribs & ATTR_HS) ? ATTR_HS : 0);
    s_cpy(spec, path, sizeof spec);
    path_add(spec, "*.*", sizeof spec);
    if (fs_findfirst(spec, a, &f) != 0)
        return FALSE;
    do {
        if ((f.attr & ATTR_DIR) && f.name[0] != '.') {
            fs_findclose(&f);
            return TRUE;
        }
    } while (fs_findnext(&f) == 0);
    return FALSE;
}

/* insert the subdirectories of item i (node n) after it, sorted by name;
   returns how many. The caller turns the list's redrawing off and on */
static int read_children(LPDIRWIN d, int i, LPTNODE n)
{
    char spec[PATHLEN];
    FINDBUF f;
    HGLOBAL hl = NULL;
    LPTNODE FAR *list = NULL;
    int count = 0, cap = 0, k, j;
    int a = ATTR_DIR | ((d->attribs & ATTR_HS) ? ATTR_HS : 0);

    tree_path_of(n, spec, d->drive);
    path_add(spec, "*.*", sizeof spec);
    if (!drive_away(d->drive) && fs_findfirst(spec, a, &f) == 0) {
        do {
            LPTNODE c;
            if (!(f.attr & ATTR_DIR) || f.name[0] == '.')
                continue;
            if (count == cap) {
                /* the list grows by doubling, within one segment */
                HGLOBAL nh;
                if (cap >= 0x3FF0 / (int)sizeof(LPTNODE))
                    break;
                cap = cap ? cap * 2 : 32;
                if (hl)
                    GlobalUnlock(hl);
                nh = hl ? GlobalReAlloc(hl, (DWORD)cap * sizeof(LPTNODE), GMEM_MOVEABLE)
                        : GlobalAlloc(GMEM_MOVEABLE, (DWORD)cap * sizeof(LPTNODE));
                if (!nh) {
                    if (hl)
                        list = (LPTNODE FAR *)GlobalLock(hl);
                    break;
                }
                hl = nh;
                list = (LPTNODE FAR *)GlobalLock(hl);
            }
            c = new_node(d, f.name);
            if (!c)
                break;
            c->parent = n;
            c->level = (BYTE)(n->level + 1);
            c->flags = f.h && lfn_name(f.name) ? TF_LONG : 0;
            list[count++] = c;
        } while (fs_findnext(&f) == 0);
        fs_findclose(&f);
    }
    if (!count) {
        n->flags = (BYTE)((n->flags & ~TF_HASKIDS) | TF_SCANNED | TF_EXPANDED);
        if (hl) {
            GlobalUnlock(hl);
            GlobalFree(hl);
        }
        return 0;
    }
    /* insertion sort by name (DOS gives them in directory order) */
    for (k = 1; k < count; k++) {
        LPTNODE t = list[k];
        for (j = k; j > 0 && lstrcmpi(list[j - 1]->name, t->name) > 0; j--)
            list[j] = list[j - 1];
        list[j] = t;
    }
    list[count - 1]->flags |= TF_LASTCHILD;
    {
        HDC dc = GetDC(d->treelb);
        HFONT of = SelectObject(dc, g_font);
        for (k = 0; k < count; k++) {
            if (d->view & VIEW_PLUSES) {
                char p[PATHLEN];
                tree_path_of(list[k], p, d->drive);
                if (has_subdirs(d, p))
                    list[k]->flags |= TF_HASKIDS;
                list[k]->flags |= TF_SCANNED;
            }
            if (g_wfw) {
                char p[PATHLEN];
                tree_path_of(list[k], p, d->drive);
                if (net_shared(p))
                    list[k]->flags |= TF_SHARED;
            }
            SendMessage(d->treelb, LB_INSERTSTRING, i + 1 + k, (LPARAM)list[k]);
            widen(d, dc, list[k]);
        }
        SelectObject(dc, of);
        ReleaseDC(d->treelb, dc);
    }
    GlobalUnlock(hl);
    GlobalFree(hl);
    n->flags |= TF_EXPANDED | TF_HASKIDS | TF_SCANNED;
    return count;
}

/* the item of node n's subdirectory with this name, -1 if none */
static int find_child(LPDIRWIN d, int i, LPCSTR name)
{
    int n = (int)SendMessage(d->treelb, LB_GETCOUNT, 0, 0), k;
    LPTNODE p = item(d, i);
    if (!p)
        return -1;
    for (k = i + 1; k < n; k++) {
        LPTNODE c = item(d, k);
        if (!c || c->level <= p->level)
            break;
        if (c->parent == p && !lstrcmpi(c->name, name))
            return k;
    }
    return -1;
}

/* the item of path, -1 if it is not shown; with open, the tree is opened
   down to it (what is not read yet read), and the nearest shown above it
   is the answer if it is not there */
static int find_path(LPDIRWIN d, LPCSTR path, BOOL open)
{
    char comp[PATHLEN];
    LPCSTR p;
    int i = 0;
    if (!item(d, 0))
        return -1;
    if (s_len(path) < 3)
        return 0;
    for (p = path + 3; *p;) {          /* past "C:\" */
        int k = 0, c;
        LPTNODE n = item(d, i);
        while (*p && *p != '\\') {
            if (k < PATHLEN - 1)
                comp[k++] = *p;
            p++;
        }
        comp[k] = 0;
        if (*p == '\\')
            p++;
        if (!n)
            break;
        if (!(n->flags & TF_EXPANDED)) {
            if (!open)
                return -1;
            read_children(d, i, n);
        }
        c = find_child(d, i, comp);
        if (c < 0)
            return open ? i : -1;
        i = c;
    }
    return i;
}

/* the root alone */
static void add_root(LPDIRWIN d)
{
    LPTNODE root;
    char name[4];
    name[0] = (char)('A' + d->drive);
    name[1] = ':';
    name[2] = '\\';
    name[3] = 0;
    free_nodes(d);
    root = new_node(d, name);
    if (!root)
        return;
    root->parent = NULL;
    root->level = 0;
    root->flags = TF_LASTCHILD;
    if (g_wfw && !drive_away(d->drive) && net_shared(root->name))
        root->flags |= TF_SHARED;
    SendMessage(d->treelb, LB_ADDSTRING, 0, (LPARAM)root);
}

/* every line measured again (a new font) */
void tree_widths(LPDIRWIN d)
{
    int n = (int)SendMessage(d->treelb, LB_GETCOUNT, 0, 0), i;
    HDC dc = GetDC(d->treelb);
    HFONT of = SelectObject(dc, g_font);
    d->treeext = 0;
    SendMessage(d->treelb, LB_SETHORIZONTALEXTENT, 0, 0);
    for (i = 0; i < n; i++)
        if (item(d, i))
            widen(d, dc, item(d, i));
    SelectObject(dc, of);
    ReleaseDC(d->treelb, dc);
}

/* the drive's root and its subdirectories, then the path to d->path
   opened; the current directory selected */
void tree_read(LPDIRWIN d)
{
    LPTNODE n;
    int i;
    SendMessage(d->treelb, WM_SETREDRAW, FALSE, 0);
    SendMessage(d->treelb, LB_RESETCONTENT, 0, 0);
    add_root(d);
    if (item(d, 0)) {
        read_children(d, 0, item(d, 0));
        SendMessage(d->treelb, LB_SETCURSEL, find_path(d, d->path, TRUE), 0);
        /* the current directory's subdirectories are shown too (WF1) */
        i = (int)SendMessage(d->treelb, LB_GETCURSEL, 0, 0);
        n = item(d, i);
        if (n && !(n->flags & TF_EXPANDED))
            read_children(d, i, n);
    }
    SendMessage(d->treelb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(d->treelb, NULL, TRUE);
}

/* ---- paths kept in an arena, in order: the expanded directories while
   the tree is read again, and the directories a file command made ---- */
typedef struct tagSAVED FAR *LPSAVED;
typedef struct tagSAVED {
    LPSAVED next;
    char path[1];
} SAVED;

typedef struct tagSAVEDLIST {
    ARENA arena;
    LPSAVED first, last;
} SAVEDLIST;

static BOOL saved_add(SAVEDLIST FAR *l, LPCSTR path)
{
    LPSAVED s = (LPSAVED)arena_alloc(&l->arena, (WORD)(sizeof(SAVED) + s_len(path)));
    if (!s)
        return FALSE;
    s->next = NULL;
    lstrcpy(s->path, path);
    if (l->last)
        l->last->next = s;
    else
        l->first = s;
    l->last = s;
    return TRUE;
}

static void saved_free(SAVEDLIST FAR *l)
{
    arena_free(&l->arena);
    l->first = l->last = NULL;
}

/* the directories the file command made (fileops.c), until the next
   tree_refresh: each is shown, under its parent opened, when the parent
   is shown (obs WF23: BETA copied to a new C:\NEWB shows newb, opened,
   with beta in it; ZULU moved to a new C:\NEWZ the same) */
static SAVEDLIST made;

void tree_made(LPCSTR path)
{
    saved_add(&made, path);
}

/* the tree read again after the disk changed, what was expanded expanded
   again and the same directory selected (3.1 keeps the tree's look after
   a file command: WF08) */
void tree_refresh(LPDIRWIN d)
{
    int n = (int)SendMessage(d->treelb, LB_GETCOUNT, 0, 0), i, top;
    SAVEDLIST open;
    LPSAVED s;
    char p[PATHLEN];
    BOOL whole = TRUE;
    open.arena.first = NULL;
    open.arena.used = open.arena.size = 0;
    open.first = open.last = NULL;
    top = (int)SendMessage(d->treelb, LB_GETTOPINDEX, 0, 0);
    for (i = 0; i < n; i++) {
        LPTNODE t = item(d, i), u = item(d, i + 1);
        if (t && (t->flags & TF_EXPANDED) && u && u->level > t->level) {
            tree_path_of(t, p, d->drive);
            if (!saved_add(&open, p)) {
                whole = FALSE;
                break;
            }
        }
    }
    if (!whole) {
        saved_free(&open);
        saved_free(&made);
        tree_read(d);
        return;
    }
    SendMessage(d->treelb, WM_SETREDRAW, FALSE, 0);
    SendMessage(d->treelb, LB_RESETCONTENT, 0, 0);
    add_root(d);
    for (s = open.first; s; s = s->next) {
        int c = find_path(d, s->path, TRUE);
        if (item(d, c) && !(item(d, c)->flags & TF_EXPANDED))
            read_children(d, c, item(d, c));
    }
    saved_free(&open);
    for (s = made.first; s; s = s->next) {
        int c;
        if ((s->path[0] | 0x20) != 'a' + d->drive)
            continue;
        s_cpy(p, s->path, sizeof p);
        path_strip(p);
        c = find_path(d, p, FALSE);
        if (c >= 0 && !(item(d, c)->flags & TF_EXPANDED))
            read_children(d, c, item(d, c));
    }
    saved_free(&made);
    SendMessage(d->treelb, LB_SETCURSEL, find_path(d, d->path, TRUE), 0);
    SendMessage(d->treelb, LB_SETTOPINDEX, top, 0);
    SendMessage(d->treelb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(d->treelb, NULL, TRUE);
}

/* a copy of another window's tree as it stands, what is expanded and the
   selection (Window > New Window: WF04 S03) */
void tree_clone(LPDIRWIN d, LPDIRWIN src)
{
    LPTNODE at[FS_MAXDEPTH + 1];        /* the last copy at each level */
    int n = (int)SendMessage(src->treelb, LB_GETCOUNT, 0, 0), i;
    HDC dc;
    HFONT of;
    SendMessage(d->treelb, WM_SETREDRAW, FALSE, 0);
    SendMessage(d->treelb, LB_RESETCONTENT, 0, 0);
    free_nodes(d);
    dc = GetDC(d->treelb);
    of = SelectObject(dc, g_font);
    for (i = 0; i < n; i++) {
        LPTNODE s = item(src, i), c;
        if (!s || s->level > FS_MAXDEPTH)
            continue;
        c = new_node(d, s->name);
        if (!c)
            break;
        c->level = s->level;
        c->flags = s->flags;
        c->parent = s->level ? at[s->level - 1] : NULL;
        at[s->level] = c;
        SendMessage(d->treelb, LB_ADDSTRING, 0, (LPARAM)c);
        widen(d, dc, c);
    }
    SelectObject(dc, of);
    ReleaseDC(d->treelb, dc);
    SendMessage(d->treelb, LB_SETCURSEL,
                (int)SendMessage(src->treelb, LB_GETCURSEL, 0, 0), 0);
    SendMessage(d->treelb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(d->treelb, NULL, TRUE);
}

/* open the tree down to path (reading what is not read yet) and select it */
void tree_select_path(LPDIRWIN d, LPCSTR path)
{
    int i = find_path(d, path, TRUE);
    if (i >= 0)
        SendMessage(d->treelb, LB_SETCURSEL, i, 0);
}

/* Tree > Expand One Level (how 1), Expand Branch (how 2: every level
   below), Expand All (the root, every level) */
void tree_expand(LPDIRWIN d, int i, int how)
{
    LPTNODE n = item(d, i);
    LPTNODE sel = item(d, (int)SendMessage(d->treelb, LB_GETCURSEL, 0, 0));
    int k, count;
    if (!n)
        return;
    SendMessage(d->treelb, WM_SETREDRAW, FALSE, 0);
    if (!(n->flags & TF_EXPANDED))
        read_children(d, i, n);
    if (how > 1) {
        /* every item below n, in order; new ones come right after their
           parent, so walk on until the level is back at n's */
        for (k = i + 1;; k++) {
            LPTNODE c = item(d, k);
            if (!c || c->level <= n->level)
                break;
            if (!(c->flags & TF_EXPANDED))
                read_children(d, k, c);
        }
    }
    /* the selected directory stays selected: the list box keeps the
       selection's index, not its item, when lines come above it (obs
       WF23: Expand All with C:\WFTEST\BETA selected) */
    count = (int)SendMessage(d->treelb, LB_GETCOUNT, 0, 0);
    for (k = 0; sel && k < count; k++)
        if (item(d, k) == sel) {
            if (k != (int)SendMessage(d->treelb, LB_GETCURSEL, 0, 0))
                SendMessage(d->treelb, LB_SETCURSEL, k, 0);
            break;
        }
    SendMessage(d->treelb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(d->treelb, NULL, TRUE);
}

void tree_collapse(LPDIRWIN d, int i)
{
    LPTNODE n = item(d, i);
    int cur;
    if (!n)
        return;
    SendMessage(d->treelb, WM_SETREDRAW, FALSE, 0);
    for (;;) {
        LPTNODE c = item(d, i + 1);
        if (!c || c->level <= n->level)
            break;
        SendMessage(d->treelb, LB_DELETESTRING, i + 1, 0);
        c->parent = d->tfree;           /* for the next expand (new_node) */
        d->tfree = c;
    }
    n->flags &= ~TF_EXPANDED;
    cur = (int)SendMessage(d->treelb, LB_GETCURSEL, 0, 0);
    if (cur == LB_ERR)
        SendMessage(d->treelb, LB_SETCURSEL, i, 0);
    SendMessage(d->treelb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(d->treelb, NULL, TRUE);
}

/** @brief Enter: the current directory's subdirectories away, or shown. */
void tree_toggle(LPDIRWIN d)
{
    int i = (int)SendMessage(d->treelb, LB_GETCURSEL, 0, 0);
    LPTNODE n = item(d, i), next = item(d, i + 1);
    if (n && (n->flags & TF_EXPANDED) && next && next->level > n->level)
        tree_collapse(d, i);
    else
        tree_expand(d, i, 1);
}

/** @brief Asks the network of each directory in the tree whether to show
 *  it apart (shared: net.c). */
void tree_shares(LPDIRWIN d)
{
    int n = (int)SendMessage(d->treelb, LB_GETCOUNT, 0, 0), i;
    char path[PATHLEN];
    if (!g_wfw)
        return;
    for (i = 0; i < n; i++) {
        LPTNODE t = item(d, i);
        BYTE f;
        RECT r;
        if (!t)
            continue;
        tree_path_of(t, path, d->drive);
        f = net_shared(path) ? t->flags | TF_SHARED : t->flags & ~TF_SHARED;
        if (f == t->flags)
            continue;
        t->flags = f;
        if (SendMessage(d->treelb, LB_GETITEMRECT, i, (LPARAM)(RECT FAR *)&r) != LB_ERR)
            InvalidateRect(d->treelb, &r, FALSE);
    }
}

/* ---- drawing ---- */

static void draw_item(LPDIRWIN d, DRAWITEMSTRUCT FAR *di)
{
    LPTNODE n = (LPTNODE)di->itemData;
    HDC dc = di->hDC;
    RECT r = di->rcItem, box;
    int x, y = r.top, mid = r.top + g_dyitem / 2, pic, tw;
    BOOL sel = (di->itemState & ODS_SELECTED) != 0;
    BOOL focus = GetFocus() == di->hwndItem;
    BOOL plus;
    char name[PATHLEN];
    LPTNODE a;
    HPEN pen, op;
    DWORD ext;

    if ((int)di->itemID < 0 || !n)
        return;
    if (di->itemAction == ODA_FOCUS)
        ;                               /* drawn with the item below */
    x = pic_x(n->level);
    /* the lines */
    pen = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_WINDOWTEXT));
    op = SelectObject(dc, pen);
    fill_sys(dc, &r, COLOR_WINDOW);
    if (n->level > 0) {
        int lx = pic_x(n->level - 1) + 8;
        MoveTo(dc, lx, y);
        LineTo(dc, lx, (n->flags & TF_LASTCHILD) ? mid + 1 : r.bottom);
        MoveTo(dc, lx, mid);
        LineTo(dc, x - 3, mid);
        for (a = n->parent; a && a->level > 0; a = a->parent) {
            if (!(a->flags & TF_LASTCHILD)) {
                int ax = pic_x(a->level - 1) + 8;
                MoveTo(dc, ax, y);
                LineTo(dc, ax, r.bottom);
            }
        }
    }
    SelectObject(dc, op);
    DeleteObject(pen);

    /* the picture */
    plus = (d->view & VIEW_PLUSES) != 0;
    if (sel) {
        if (plus && (n->flags & TF_EXPANDED) && n->level == 0)
            pic = BM_OPENMINUS;
        else if (plus && (n->flags & TF_EXPANDED) && (n->flags & TF_HASKIDS))
            pic = BM_OPENMINUS;
        else if (plus && !(n->flags & TF_EXPANDED) && (n->flags & TF_HASKIDS))
            pic = BM_OPENPLUS;
        else
            pic = BM_OPEN;
    } else {
        if (plus && (n->flags & TF_EXPANDED) && (n->flags & TF_HASKIDS))
            pic = BM_CLOSEDMINUS;
        else if (plus && !(n->flags & TF_EXPANDED) && (n->flags & TF_HASKIDS))
            pic = BM_CLOSEDPLUS;
        else
            pic = BM_CLOSED;
    }
    if (n->flags & TF_SHARED)
        pic = sel ? BM_SHAREDOPEN : BM_SHARED;
    show_name(name, n->name, (n->flags & TF_LONG) != 0);
    {
        HFONT of = SelectObject(dc, g_font);
        ext = GetTextExtent(dc, name, s_len(name));
        tw = LOWORD(ext);
        box.left = x - 3;
        box.top = r.top;
        box.right = x + CX_BM + 3 + tw + 3;
        box.bottom = r.bottom;
        if (sel && focus) {
            HBRUSH hb = CreateSolidBrush(GetSysColor(COLOR_HIGHLIGHT));
            FillRect(dc, &box, hb);
            DeleteObject(hb);
            SetTextColor(dc, GetSysColor(COLOR_HIGHLIGHTTEXT));
        } else {
            SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
        }
        SetBkMode(dc, TRANSPARENT);
        bm_draw(dc, x, y, pic, sel && focus);
        TextOut(dc, x + CX_BM + 3, y + (g_dyitem - g_dytext + 1) / 2, name, s_len(name));
        SelectObject(dc, of);
    }
    if (sel) {
        if (focus) {
            /* the focus rectangle's pattern takes the DC's colours: 3.1's
               inverts the box's colours with black and white dots (WF01) */
            SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
            SetBkColor(dc, GetSysColor(COLOR_WINDOW));
            DrawFocusRect(dc, &box);
        } else {
            HBRUSH hb = CreateSolidBrush(GetSysColor(COLOR_HIGHLIGHT));
            FrameRect(dc, &box, hb);
            DeleteObject(hb);
        }
    }
}

/* ---- the window ---- */

/* the pane's window is always a directory window's child: its record
   straight from it (no class check at every item drawn) */
static LPDIRWIN me(HWND w)
{
    return (LPDIRWIN)GetWindowLong(GetParent(w), 0);
}

static int cur(LPDIRWIN d)
{
    return (int)SendMessage(d->treelb, LB_GETCURSEL, 0, 0);
}

/* the selected directory changed: show it in the list and the title */
static void selected(LPDIRWIN d)
{
    int i = cur(d);
    LPTNODE n = item(d, i);
    char p[PATHLEN];
    if (!n)
        return;
    tree_path_of(n, p, d->drive);
    treewin_change_dir(d, p);
}

/* a letter: the next directory whose name starts with it */
static int find_letter(LPDIRWIN d, int ch)
{
    int n = (int)SendMessage(d->treelb, LB_GETCOUNT, 0, 0), k, i = cur(d);
    char c = (char)(DWORD)AnsiUpper((LPSTR)(DWORD)(BYTE)ch);
    for (k = 1; k <= n; k++) {
        LPTNODE t = item(d, (i + k) % n);
        char f;
        if (!t || !t->parent)
            continue;
        f = (char)(DWORD)AnsiUpper((LPSTR)(DWORD)(BYTE)t->name[0]);
        if (f == c)
            return (i + k) % n;
    }
    return -1;
}

LRESULT CALLBACK _export TreeControlWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    LPDIRWIN d;
    int i;
    switch (msg) {
    case WM_CREATE:
        CreateWindow("ListBox", NULL,
                     WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | WS_HSCROLL |
                     LBS_NOTIFY | LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT |
                     LBS_WANTKEYBOARDINPUT | LBS_DISABLENOSCROLL,
                     0, 0, 0, 0, w, (HMENU)ID_TREELIST, g_hinst, NULL);
        dnd_subclass(GetDlgItem(w, ID_TREELIST));
        return 0;
    case WM_SIZE:
        MoveWindow(GetDlgItem(w, ID_TREELIST), 0, 0, LOWORD(lp), HIWORD(lp), TRUE);
        return 0;
    case WM_SETFOCUS:
        SetFocus(GetDlgItem(w, ID_TREELIST));
        return 0;
    case WM_MEASUREITEM:
        ((MEASUREITEMSTRUCT FAR *)lp)->itemHeight = g_dyitem;
        return TRUE;
    case WM_DRAWITEM:
        d = me(w);
        if (d)
            draw_item(d, (DRAWITEMSTRUCT FAR *)lp);
        return TRUE;
    case WM_COMMAND:
        d = me(w);
        if (!d || wp != ID_TREELIST)
            break;
        switch (HIWORD(lp)) {
        case LBN_SELCHANGE:
            selected(d);
            break;
        case LBN_DBLCLK:
            i = cur(d);
            if (item(d, i) && (item(d, i)->flags & TF_EXPANDED) && item(d, i + 1) &&
                item(d, i + 1)->level > item(d, i)->level)
                tree_collapse(d, i);
            else
                tree_expand(d, i, 1);
            break;
        case LBN_SETFOCUS:
            d->lastpane = ID_TREELIST;
            if (g_wfw && d->stleft == ST_SELECTED)
                d->stleft = ST_DRIVE;   /* (WK02; 3.1: the focus changes nothing) */
            /* fall through */
        case LBN_KILLFOCUS:
            InvalidateRect(d->treelb, NULL, FALSE);
            status_update();
            break;
        }
        return 0;
    case WM_CHARTOITEM:
        d = me(w);
        if (!d)
            return -1;
        switch (wp) {
        case '+':
            tree_expand(d, cur(d), 1);
            return -2;
        case '*':
            tree_expand(d, cur(d), 2);
            return -2;
        case '-':
            tree_collapse(d, cur(d));
            return -2;
        }
        i = find_letter(d, wp);
        return i >= 0 ? i : -2;
    case WM_VKEYTOITEM:
        d = me(w);
        if (!d)
            return -1;
        if (wp == VK_TAB) {
            HWND next = GetKeyState(VK_SHIFT) < 0 ? d->drives :
                        (d->panes == PANES_TREE || dir_empty(d) ? d->drives : d->dirlb);
            SetFocus(next);
            return -2;
        }
        if (wp == VK_RETURN) {
            tree_toggle(d);
            return -2;
        }
        return -1;
    }
    return DefWindowProc(w, msg, wp, lp);
}

BOOL tree_register(void)
{
    WNDCLASS wc;
    wc.style = 0;
    wc.lpfnWndProc = TreeControlWndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = g_hinst;
    wc.hIcon = NULL;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszMenuName = NULL;
    wc.lpszClassName = cls_tree;
    return RegisterClass(&wc);
}
