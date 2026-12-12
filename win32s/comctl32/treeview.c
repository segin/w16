/*
 * treeview.c - w16's COMCTL32: the tree view (SysTreeView32). As 3.1's
 * Win32s shows it (W32CC): the window colour, no border, MS Sans Serif 8
 * unless WM_SETFONT gave a font; rows the font's height and 3 high (16);
 * an indent of 19, a level's text 2 pixels past its indent (TVS_
 * LINESATROOT: the roots a level in); a button (TVS_HASBUTTONS) 9 pixels
 * square centred in the indent before the text, framed in the face colour,
 * a black minus (expanded) or plus; lines (TVS_HASLINES) dotted in the face
 * colour, horizontal ones every other column from the button (or the line)
 * to 4 pixels before the text, vertical ones on even rows down from a parent's
 * bottom to its last child's middle. The selected item's text in the
 * highlight colours.
 */
#include "cci.h"

#define INDENT 19

typedef struct TN {
    char *text;
    int image, selimage, kids;
    UINT state;
    LPARAM lparam;
    struct TN *parent, *first, *last, *next, *prev;
} TN;

typedef struct {
    TN root;
    TN *sel;
    int top;                            /* the first visible row */
    int indent;
    HFONT font;
    HIMAGELIST il, ilstate;
} TV;

static HFONT tv_font(TV *p)
{
    return p->font ? p->font : cc_small_font();
}

static int row_h(HWND h, TV *p)
{
    HDC dc = GetDC(h);
    HFONT o = (HFONT)SelectObject(dc, tv_font(p));
    TEXTMETRICA tm;
    int r;
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    r = tm.tmHeight + 3;
    if (p->il) {
        int cx, cy;
        ImageList_GetIconSize(p->il, &cx, &cy);
        if (cy > r)
            r = cy;
    }
    return r;
}

static int expanded(TN *n)
{
    return (n->state & TVIS_EXPANDED) != 0;
}

/* the next item shown below n (pre-order through expanded items) */
static TN *next_shown(TV *p, TN *n)
{
    if (n->first && expanded(n))
        return n->first;
    while (n && n != &p->root) {
        if (n->next)
            return n->next;
        n = n->parent;
    }
    return 0;
}

static int level(TV *p, TN *n)
{
    int l = 0;
    while (n->parent && n->parent != &p->root) {
        l++;
        n = n->parent;
    }
    return l;
}

static int base_x(HWND h, TV *p, TN *n)
{
    int lv = level(p, n) + ((GetWindowLongA(h, GWL_STYLE) & TVS_LINESATROOT) ? 1 : 0);
    return lv * p->indent;
}

static int row_of(TV *p, TN *n)
{
    TN *k;
    int r = 0;
    for (k = p->root.first; k; k = next_shown(p, k), r++)
        if (k == n)
            return r;
    return -1;
}

/* (dotted on the columns an even distance from the line's own x) */
static void dots_h(HDC dc, int cx, int x0, int x1, int y, COLORREF c)
{
    int x;
    for (x = x0 + ((x0 - cx) & 1); x <= x1; x += 2)
        SetPixel(dc, x, y, c);
}

static void dots_v(HDC dc, int x, int y0, int y1, COLORREF c)
{
    int y;
    for (y = (y0 + 1) & ~1; y <= y1; y += 2)
        SetPixel(dc, x, y, c);
}

static void tv_paint(HWND h, TV *p)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    HFONT o = (HFONT)SelectObject(dc, tv_font(p));
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    COLORREF lc = GetSysColor(COLOR_BTNFACE);
    RECT c, r;
    TN *n;
    int rh = row_h(h, p), row = 0, focus = GetFocus() == h;
    GetClientRect(h, &c);
    cc_fill(dc, &c, COLOR_WINDOW);
    SetBkMode(dc, TRANSPARENT);
    for (n = p->root.first; n; n = next_shown(p, n), row++) {
        int y = (row - p->top) * rh, bx = base_x(h, p, n), cx = bx - p->indent / 2 - 1, cy = y + rh / 2;
        int tx = bx + 2, has = n->first || n->kids > 0;
        SIZE sz;
        if (y + rh <= 0)
            continue;
        if (y >= c.bottom)
            break;
        /* the lines: to this item, and (for its parent) down past it */
        if ((st & TVS_HASLINES) && (n->parent != &p->root || (st & TVS_LINESATROOT))) {
            dots_h(dc, cx, has && (st & TVS_HASBUTTONS) ? cx + 5 : cx + 1, tx - 4, cy, lc);
            if (n->prev || n->parent != &p->root)
                dots_v(dc, cx, y, cy, lc);
            if (n->next)
                dots_v(dc, cx, cy, y + rh - 1, lc);
            {
                /* the ancestors' lines that go on below */
                TN *a = n->parent;
                int ax = cx;
                while (a && a != &p->root) {
                    ax -= p->indent;
                    if (a->next && (a->parent != &p->root || (st & TVS_LINESATROOT)))
                        dots_v(dc, ax, y, y + rh - 1, lc);
                    a = a->parent;
                }
            }
        }
        /* the button */
        if (has && (st & TVS_HASBUTTONS) && (n->parent != &p->root || (st & TVS_LINESATROOT))) {
            RECT b;
            HPEN pk = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_WINDOWTEXT)), op;
            b.left = cx - 4;
            b.top = cy - 4;
            b.right = cx + 5;
            b.bottom = cy + 5;
            cc_fill(dc, &b, COLOR_WINDOW);
            cc_frame(dc, &b, COLOR_BTNFACE, COLOR_BTNFACE);
            op = (HPEN)SelectObject(dc, pk);
            MoveToEx(dc, cx - 2, cy, NULL);
            LineTo(dc, cx + 3, cy);
            if (!expanded(n)) {
                MoveToEx(dc, cx, cy - 2, NULL);
                LineTo(dc, cx, cy + 3);
            }
            SelectObject(dc, op);
            DeleteObject(pk);
        }
        /* the image and the text */
        if (p->il) {
            int ix, iy;
            ImageList_GetIconSize(p->il, &ix, &iy);
            ImageList_Draw(p->il, n == p->sel ? n->selimage : n->image, dc, bx + 1, y + (rh - iy) / 2,
                           ILD_NORMAL);
            tx += ix + 1;
        }
        sz.cx = 0;
        if (n->text && n->text != LPSTR_TEXTCALLBACKA)
            GetTextExtentPointA(dc, n->text, lstrlenA(n->text), &sz);
        r.left = tx - 2;
        r.right = tx + sz.cx + 2;
        r.top = y;
        r.bottom = y + rh;
        if (n == p->sel && (focus || (st & TVS_SHOWSELALWAYS))) {
            cc_fill(dc, &r, focus ? COLOR_HIGHLIGHT : COLOR_BTNFACE);
            SetTextColor(dc, GetSysColor(focus ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
        } else
            SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
        if (n->text && n->text != LPSTR_TEXTCALLBACKA) {
            RECT t = r;
            t.left = tx;
            DrawTextA(dc, n->text, -1, &t, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        }
        if (n == p->sel && focus)
            DrawFocusRect(dc, &r);
    }
    SelectObject(dc, o);
    EndPaint(h, &ps);
}

/* ---- items ---- */

static LRESULT notify_tv(HWND h, UINT code, UINT action, TN *old, TN *nw)
{
    NMTREEVIEWA nm;
    ZeroMemory(&nm, sizeof nm);
    nm.action = action;
    if (old) {
        nm.itemOld.mask = TVIF_HANDLE | TVIF_PARAM | TVIF_STATE;
        nm.itemOld.hItem = (HTREEITEM)old;
        nm.itemOld.lParam = old->lparam;
        nm.itemOld.state = old->state;
    }
    if (nw) {
        nm.itemNew.mask = TVIF_HANDLE | TVIF_PARAM | TVIF_STATE;
        nm.itemNew.hItem = (HTREEITEM)nw;
        nm.itemNew.lParam = nw->lparam;
        nm.itemNew.state = nw->state;
    }
    return cc_notify(h, code, &nm.hdr);
}

static TN *insert(HWND h, TV *p, const TVINSERTSTRUCTA *in)
{
    TN *n, *par, *after;
    if (!in)
        return 0;
    par = in->hParent == TVI_ROOT || !in->hParent ? &p->root : (TN *)in->hParent;
    n = (TN *)cc_alloc(sizeof *n);
    if (!n)
        return 0;
    n->image = n->selimage = 0;
    if (in->item.mask & TVIF_TEXT)
        n->text = in->item.pszText == LPSTR_TEXTCALLBACKA ? LPSTR_TEXTCALLBACKA : cc_strdup(in->item.pszText);
    if (in->item.mask & TVIF_IMAGE)
        n->image = in->item.iImage;
    if (in->item.mask & TVIF_SELECTEDIMAGE)
        n->selimage = in->item.iSelectedImage;
    if (in->item.mask & TVIF_STATE)
        n->state = in->item.state & in->item.stateMask;
    if (in->item.mask & TVIF_PARAM)
        n->lparam = in->item.lParam;
    if (in->item.mask & TVIF_CHILDREN)
        n->kids = in->item.cChildren;
    n->parent = par;
    after = in->hInsertAfter == TVI_FIRST ? 0 : in->hInsertAfter == TVI_LAST || !in->hInsertAfter ? par->last :
            in->hInsertAfter == TVI_SORT ? 0 : (TN *)in->hInsertAfter;
    if (in->hInsertAfter == TVI_SORT) {
        TN *k;
        for (k = par->first; k; k = k->next)
            if (lstrcmpiA(k->text && k->text != LPSTR_TEXTCALLBACKA ? k->text : "",
                          n->text && n->text != LPSTR_TEXTCALLBACKA ? n->text : "") > 0)
                break;
            else
                after = k;
    }
    n->prev = after;
    n->next = after ? after->next : par->first;
    if (n->next)
        n->next->prev = n;
    else
        par->last = n;
    if (after)
        after->next = n;
    else
        par->first = n;
    InvalidateRect(h, NULL, TRUE);
    return n;
}

static void delete_node(HWND h, TV *p, TN *n)
{
    while (n->first)
        delete_node(h, p, n->first);
    notify_tv(h, TVN_DELETEITEMA, 0, n, 0);
    if (n->prev)
        n->prev->next = n->next;
    else
        n->parent->first = n->next;
    if (n->next)
        n->next->prev = n->prev;
    else
        n->parent->last = n->prev;
    if (p->sel == n)
        p->sel = 0;
    if (n->text != LPSTR_TEXTCALLBACKA)
        cc_free(n->text);
    cc_free(n);
}

static BOOL expand(HWND h, TV *p, TN *n, UINT how)
{
    UINT act = how & 3;
    int open;
    if (!n || n == &p->root)
        return FALSE;
    open = act == TVE_EXPAND ? 1 : act == TVE_COLLAPSE ? 0 : !expanded(n);
    if (!!expanded(n) == open)
        return TRUE;
    if (notify_tv(h, TVN_ITEMEXPANDINGA, open ? TVE_EXPAND : TVE_COLLAPSE, 0, n))
        return FALSE;
    if (open)
        n->state |= TVIS_EXPANDED;
    else
        n->state &= ~TVIS_EXPANDED;
    n->state |= TVIS_EXPANDEDONCE;
    notify_tv(h, TVN_ITEMEXPANDEDA, open ? TVE_EXPAND : TVE_COLLAPSE, 0, n);
    InvalidateRect(h, NULL, TRUE);
    return TRUE;
}

static BOOL select_item(HWND h, TV *p, TN *n, UINT cause)
{
    TN *old = p->sel;
    if (n == old)
        return TRUE;
    if (notify_tv(h, TVN_SELCHANGINGA, cause, old, n))
        return FALSE;
    if (old)
        old->state &= ~TVIS_SELECTED;
    p->sel = n;
    if (n) {
        TN *a;
        n->state |= TVIS_SELECTED;
        for (a = n->parent; a && a != &p->root; a = a->parent)  /* (made visible) */
            a->state |= TVIS_EXPANDED;
    }
    notify_tv(h, TVN_SELCHANGEDA, cause, old, n);
    InvalidateRect(h, NULL, TRUE);
    return TRUE;
}

static TN *hit(HWND h, TV *p, POINT pt, UINT *flags)
{
    TN *n;
    int rh = row_h(h, p), row = 0;
    *flags = TVHT_NOWHERE;
    for (n = p->root.first; n; n = next_shown(p, n), row++) {
        int y = (row - p->top) * rh;
        if (pt.y >= y && pt.y < y + rh) {
            int bx = base_x(h, p, n), cx = bx - p->indent / 2 - 1;
            *flags = pt.x >= cx - 4 && pt.x <= cx + 4 ? TVHT_ONITEMBUTTON :
                     pt.x >= bx ? TVHT_ONITEMLABEL : TVHT_ONITEMINDENT;
            return n;
        }
    }
    return 0;
}

static int count(TN *n)
{
    int c = 0;
    for (n = n->first; n; n = n->next)
        c += 1 + count(n);
    return c;
}

static TN *get_next(HWND h, TV *p, TN *n, UINT code)
{
    (void)h;
    switch (code) {
    case TVGN_ROOT: return p->root.first;
    case TVGN_NEXT: return n ? n->next : 0;
    case TVGN_PREVIOUS: return n ? n->prev : 0;
    case TVGN_PARENT: return n && n->parent != &p->root ? n->parent : 0;
    case TVGN_CHILD: return n ? n->first : p->root.first;
    case TVGN_CARET: return p->sel;
    case TVGN_FIRSTVISIBLE: {
        TN *k = p->root.first;
        int i;
        for (i = 0; k && i < p->top; i++)
            k = next_shown(p, k);
        return k;
    }
    case TVGN_NEXTVISIBLE: return n ? next_shown(p, n) : 0;
    case TVGN_PREVIOUSVISIBLE: {
        TN *k, *prev = 0;
        for (k = p->root.first; k && k != n; k = next_shown(p, k))
            prev = k;
        return k ? prev : 0;
    }
    case TVGN_DROPHILITE: return 0;
    }
    return 0;
}

LRESULT CALLBACK treeview_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    TV *p = CC_DATA(h, TV);
    switch (m) {
    case WM_NCCREATE:
        p = (TV *)cc_alloc(sizeof *p);
        if (!p)
            return FALSE;
        p->indent = INDENT;
        p->root.state = TVIS_EXPANDED;
        CC_SETDATA(h, p);
        break;
    case WM_NCDESTROY:
        if (p) {
            while (p->root.first)
                delete_node(h, p, p->root.first);
            cc_free(p);
        }
        CC_SETDATA(h, 0);
        break;
    case WM_PAINT:
        tv_paint(h, p);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETFONT:
        p->font = (HFONT)w;
        if (LOWORD(l))
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)p->font;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        POINT pt;
        UINT f;
        TN *n;
        NMHDR nm;
        pt.x = (short)LOWORD(l);
        pt.y = (short)HIWORD(l);
        SetFocus(h);
        n = hit(h, p, pt, &f);
        if (n && (f == TVHT_ONITEMBUTTON || m == WM_LBUTTONDBLCLK))
            expand(h, p, n, TVE_TOGGLE);
        else if (n)
            select_item(h, p, n, TVC_BYMOUSE);
        cc_notify(h, m == WM_LBUTTONDOWN ? NM_CLICK : NM_DBLCLK, &nm);
        return 0;
    }
    case WM_KEYDOWN: {
        TN *n = p->sel, *t = 0;
        NMTVKEYDOWN kd;
        kd.wVKey = (WORD)w;
        kd.flags = 0;
        cc_notify(h, TVN_KEYDOWN, &kd.hdr);
        if (!n) {
            select_item(h, p, p->root.first, TVC_BYKEYBOARD);
            return 0;
        }
        switch (w) {
        case VK_DOWN: t = next_shown(p, n); break;
        case VK_UP: t = get_next(h, p, n, TVGN_PREVIOUSVISIBLE); break;
        case VK_RIGHT:
            if (n->first && !expanded(n))
                expand(h, p, n, TVE_EXPAND);
            else
                t = n->first;
            break;
        case VK_LEFT:
            if (expanded(n) && n->first)
                expand(h, p, n, TVE_COLLAPSE);
            else if (n->parent != &p->root)
                t = n->parent;
            break;
        case VK_ADD: expand(h, p, n, TVE_EXPAND); break;
        case VK_SUBTRACT: expand(h, p, n, TVE_COLLAPSE); break;
        case VK_HOME: t = p->root.first; break;
        }
        if (t)
            select_item(h, p, t, TVC_BYKEYBOARD);
        return 0;
    }
    case WM_VSCROLL: {
        int t = p->top;
        switch (LOWORD(w)) {
        case SB_LINEUP: t--; break;
        case SB_LINEDOWN: t++; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: t = (short)HIWORD(w); break;
        }
        if (t < 0)
            t = 0;
        if (t != p->top) {
            p->top = t;
            SetScrollPos(h, SB_VERT, t, TRUE);
            InvalidateRect(h, NULL, TRUE);
        }
        return 0;
    }
    case TVM_INSERTITEMA:
        return (LRESULT)insert(h, p, (const TVINSERTSTRUCTA *)l);
    case TVM_DELETEITEM:
        if (!l || (HTREEITEM)l == TVI_ROOT) {
            while (p->root.first)
                delete_node(h, p, p->root.first);
        } else
            delete_node(h, p, (TN *)l);
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case TVM_EXPAND:
        return expand(h, p, (TN *)l, (UINT)w);
    case TVM_GETCOUNT:
        return count(&p->root);
    case TVM_GETINDENT:
        return p->indent;
    case TVM_SETINDENT:
        p->indent = (int)w < 16 ? 16 : (int)w;
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case TVM_GETIMAGELIST:
        return (LRESULT)(w == TVSIL_STATE ? p->ilstate : p->il);
    case TVM_SETIMAGELIST: {
        HIMAGELIST o = w == TVSIL_STATE ? p->ilstate : p->il;
        if (w == TVSIL_STATE)
            p->ilstate = (HIMAGELIST)l;
        else
            p->il = (HIMAGELIST)l;
        InvalidateRect(h, NULL, TRUE);
        return (LRESULT)o;
    }
    case TVM_GETNEXTITEM:
        return (LRESULT)get_next(h, p, (TN *)l, (UINT)w);
    case TVM_SELECTITEM:
        if (w == TVGN_CARET)
            return select_item(h, p, (TN *)l, TVC_UNKNOWN);
        if (w == TVGN_FIRSTVISIBLE) {
            int r = row_of(p, (TN *)l);
            if (r >= 0) {
                p->top = r;
                InvalidateRect(h, NULL, TRUE);
            }
            return r >= 0;
        }
        return FALSE;
    case TVM_GETITEMA:
    case TVM_SETITEMA: {
        TVITEMA *it = (TVITEMA *)l;
        TN *n;
        if (!it || !it->hItem)
            return FALSE;
        n = (TN *)it->hItem;
        if (m == TVM_SETITEMA) {
            if (it->mask & TVIF_TEXT) {
                if (n->text != LPSTR_TEXTCALLBACKA)
                    cc_free(n->text);
                n->text = it->pszText == LPSTR_TEXTCALLBACKA ? LPSTR_TEXTCALLBACKA : cc_strdup(it->pszText);
            }
            if (it->mask & TVIF_IMAGE)
                n->image = it->iImage;
            if (it->mask & TVIF_SELECTEDIMAGE)
                n->selimage = it->iSelectedImage;
            if (it->mask & TVIF_STATE)
                n->state = (n->state & ~it->stateMask) | (it->state & it->stateMask);
            if (it->mask & TVIF_PARAM)
                n->lparam = it->lParam;
            if (it->mask & TVIF_CHILDREN)
                n->kids = it->cChildren;
            InvalidateRect(h, NULL, TRUE);
        } else {
            if ((it->mask & TVIF_TEXT) && it->pszText && it->cchTextMax > 0)
                lstrcpynA(it->pszText, n->text && n->text != LPSTR_TEXTCALLBACKA ? n->text : "", it->cchTextMax);
            if (it->mask & TVIF_IMAGE)
                it->iImage = n->image;
            if (it->mask & TVIF_SELECTEDIMAGE)
                it->iSelectedImage = n->selimage;
            if (it->mask & TVIF_STATE)
                it->state = n->state & it->stateMask;
            if (it->mask & TVIF_PARAM)
                it->lParam = n->lparam;
            if (it->mask & TVIF_CHILDREN)
                it->cChildren = n->first ? 1 : n->kids;
        }
        return TRUE;
    }
    case TVM_GETITEMRECT: {
        RECT *r = (RECT *)l;
        TN *n;
        int row, rh;
        if (!r)
            return FALSE;
        n = *(TN **)r;
        row = n ? row_of(p, n) : -1;
        if (row < 0)
            return FALSE;
        rh = row_h(h, p);
        GetClientRect(h, r);
        r->top = (row - p->top) * rh;
        r->bottom = r->top + rh;
        if (w) {
            /* the label's box, as its highlight (3.1's Win32s, W32CC) */
            HDC dc = GetDC(h);
            HFONT o = (HFONT)SelectObject(dc, tv_font(p));
            SIZE sz;
            int tx = base_x(h, p, n) + 2;
            sz.cx = 0;
            if (n->text && n->text != LPSTR_TEXTCALLBACKA)
                GetTextExtentPointA(dc, n->text, lstrlenA(n->text), &sz);
            SelectObject(dc, o);
            ReleaseDC(h, dc);
            if (p->il) {
                int ix, iy;
                ImageList_GetIconSize(p->il, &ix, &iy);
                tx += ix + 1;
            }
            r->left = tx - 2;
            r->right = tx + sz.cx + 2;
        }
        return TRUE;
    }
    case TVM_HITTEST: {
        TVHITTESTINFO *ht = (TVHITTESTINFO *)l;
        if (!ht)
            return 0;
        ht->hItem = (HTREEITEM)hit(h, p, ht->pt, &ht->flags);
        return (LRESULT)ht->hItem;
    }
    case TVM_ENSUREVISIBLE: {
        TN *n = (TN *)l, *a;
        if (!n)
            return FALSE;
        for (a = n->parent; a && a != &p->root; a = a->parent)
            a->state |= TVIS_EXPANDED;
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    }
    case TVM_GETVISIBLECOUNT: {
        RECT c;
        GetClientRect(h, &c);
        return c.bottom / row_h(h, p);
    }
    case TVM_SORTCHILDREN: {
        TN *par = !l || (HTREEITEM)l == TVI_ROOT ? &p->root : (TN *)l, *a, *b;
        int swapped = 1;
        while (swapped) {               /* (bubble sort by text, swapping the nodes' data) */
            swapped = 0;
            for (a = par->first; a && (b = a->next); a = b)
                if (lstrcmpiA(a->text && a->text != LPSTR_TEXTCALLBACKA ? a->text : "",
                              b->text && b->text != LPSTR_TEXTCALLBACKA ? b->text : "") > 0) {
                    if (a->prev) a->prev->next = b; else par->first = b;
                    if (b->next) b->next->prev = a; else par->last = a;
                    b->prev = a->prev;
                    a->next = b->next;
                    b->next = a;
                    a->prev = b;
                    b = a;
                    swapped = 1;
                }
        }
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    }
    case TVM_GETEDITCONTROL:
    case TVM_EDITLABELA:
        return 0;                       /* (label editing: not yet) */
    }
    return DefWindowProcA(h, m, w, l);
}
