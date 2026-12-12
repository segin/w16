/*
 * listview.c - w16's COMCTL32: the list view (SysListView32). As 3.1's
 * Win32s shows it (W32CC, report view): the window colour, no border (3.1
 * has no WS_EX_CLIENTEDGE), MS Sans Serif 8 unless WM_SETFONT gave a
 * font; in report view a header child (its items' frame, the same font)
 * the font's height and 4 high, laid out 4 pixels narrower than the window
 * (Win32s takes the client edge 3.1 does not draw out of it), the space
 * after the last column a filler item whose right edges fall outside;
 * rows the font's height and 1 high, each column's text 3 pixels in (a
 * subitem's 6). Selected items' labels in the highlight colours, the item
 * with the focus in a dotted rectangle while the control has the focus.
 * Icon view: 32 by 32 images in a grid, the label under; small icon and
 * list views: 16 by 16 images, the label beside.
 */
#include "cci.h"

typedef struct {
    char *text;                         /* (LPSTR_TEXTCALLBACKA: asked for) */
    int image;
    UINT state;
    LPARAM lparam;
    char **sub;                         /* the subitems' texts */
} LI;

typedef struct {
    int n, cap;
    LI *items;
    int ncol;
    int cw[64];
    int cfmt[64];
    HWND header;
    HFONT font;
    HIMAGELIST il[3];
    COLORREF bk, text, textbk;
    int top;                            /* the first row shown */
    int focus, anchor;
    int nsub;
    int down, downi;                    /* (a drag: DragDetect is a stub on Win32s) */
    int edge;                           /* WS_EX_CLIENTEDGE at creation (3.1's USER keeps no such bit) */
    POINT downpt;
} LV;

#define VIEW(h) (GetWindowLongA((h), GWL_STYLE) & LVS_TYPEMASK)

static HFONT lv_font(LV *p)
{
    return p->font ? p->font : cc_small_font();
}

static int text_h(HWND h, LV *p)
{
    HDC dc = GetDC(h);
    HFONT o = (HFONT)SelectObject(dc, lv_font(p));
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    return tm.tmHeight;
}

static int row_h(HWND h, LV *p)
{
    int t = text_h(h, p) + 1;
    if (VIEW(h) != LVS_ICON && p->il[LVSIL_SMALL]) {
        int cx, cy;
        ImageList_GetIconSize(p->il[LVSIL_SMALL], &cx, &cy);
        if (cy + 1 > t)
            t = cy + 1;
    }
    return t;
}

static int header_h(HWND h, LV *p)
{
    return VIEW(h) == LVS_REPORT && !(GetWindowLongA(h, GWL_STYLE) & LVS_NOCOLUMNHEADER) ?
           text_h(h, p) + 4 : 0;
}

static void layout_header(HWND h, LV *p)
{
    RECT c;
    if (!p->header)
        return;
    GetClientRect(h, &c);
    if (VIEW(h) == LVS_REPORT && !(GetWindowLongA(h, GWL_STYLE) & LVS_NOCOLUMNHEADER)) {
        int w = c.right;
        if (p->edge)
            w -= 4;                     /* (as if the client edge were there) */
        SetWindowPos(p->header, 0, 0, 0, w, header_h(h, p), SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else
        ShowWindow(p->header, SW_HIDE);
}

static const char *item_text(HWND h, LV *p, int i, int sub, char *buf, int n)
{
    const char *s = sub ? (p->items[i].sub && sub <= p->nsub ? p->items[i].sub[sub - 1] : 0) : p->items[i].text;
    if (s == LPSTR_TEXTCALLBACKA) {
        NMLVDISPINFOA di;
        ZeroMemory(&di, sizeof di);
        di.item.mask = LVIF_TEXT;
        di.item.iItem = i;
        di.item.iSubItem = sub;
        di.item.pszText = buf;
        di.item.cchTextMax = n;
        di.item.lParam = p->items[i].lparam;
        buf[0] = 0;
        cc_notify(h, LVN_GETDISPINFOA, &di.hdr);
        return di.item.pszText ? di.item.pszText : "";
    }
    return s ? s : "";
}

/* the item's whole box, as its view lays it out */
static void item_box(HWND h, LV *p, int i, RECT *r)
{
    RECT c;
    int v = VIEW(h), rh = row_h(h, p);
    GetClientRect(h, &c);
    if (v == LVS_REPORT || v == LVS_LIST && 0) {
        int w = 0, k;
        for (k = 0; k < p->ncol; k++)
            w += p->cw[k];
        r->left = 0;
        r->right = w;
        r->top = header_h(h, p) + (i - p->top) * rh;
        r->bottom = r->top + rh;
    } else if (v == LVS_ICON) {
        int cw = 75, ch = 32 + 4 + text_h(h, p) * 2, per = c.right / cw;
        if (per < 1)
            per = 1;
        r->left = (i % per) * cw;
        r->top = (i / per - p->top) * ch;
        r->right = r->left + cw;
        r->bottom = r->top + ch;
    } else if (v == LVS_SMALLICON) {
        int cw = 120, per = c.right / cw;
        if (per < 1)
            per = 1;
        r->left = (i % per) * cw;
        r->top = (i / per - p->top) * rh;
        r->right = r->left + cw;
        r->bottom = r->top + rh;
    } else {                            /* LVS_LIST: columns top to bottom */
        int per = c.bottom / rh, cw = 120;
        if (per < 1)
            per = 1;
        r->left = (i / per) * cw;
        r->top = (i % per) * rh;
        r->right = r->left + cw;
        r->bottom = r->top + rh;
    }
}

static void lv_paint(HWND h, LV *p)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    HFONT o = (HFONT)SelectObject(dc, lv_font(p));
    RECT c, r, t;
    int i, k, v = VIEW(h), hh = header_h(h, p), focus = GetFocus() == h;
    HBRUSH bk = p->bk == CLR_NONE ? 0 : CreateSolidBrush(p->bk);
    char buf[260];
    GetClientRect(h, &c);
    if (p->header && IsWindowVisible(p->header)) {
        /* (the space right of the header, as the background) */
        GetWindowRect(p->header, &r);
        MapWindowPoints(HWND_DESKTOP, h, (POINT *)&r, 2);
        ExcludeClipRect(dc, r.left, r.top, r.right, r.bottom);
    }
    if (bk)
        FillRect(dc, &c, bk);
    SetBkMode(dc, TRANSPARENT);
    for (i = p->top; i < p->n; i++) {
        int sel = (p->items[i].state & LVIS_SELECTED) != 0;
        item_box(h, p, i, &r);
        if (r.top >= c.bottom && v != LVS_LIST)
            break;
        if (r.bottom <= hh)
            continue;
        if (v == LVS_REPORT) {
            int x = 0;
            for (k = 0; k < (p->ncol ? p->ncol : 1); k++) {
                const char *s = item_text(h, p, i, k, buf, sizeof buf);
                int w = p->ncol ? p->cw[k] : c.right;
                t.left = x + (k ? 6 : 2);
                t.right = x + w - 3;
                t.top = r.top;
                t.bottom = r.bottom;
                if (!k && p->il[LVSIL_SMALL] && p->items[i].image >= 0) {
                    ImageList_Draw(p->il[LVSIL_SMALL], p->items[i].image, dc, x + 2, r.top,
                                   sel && focus ? ILD_SELECTED : ILD_NORMAL);
                    t.left += 18;
                }
                if (!k && sel) {
                    SIZE sz;
                    RECT hl;
                    GetTextExtentPointA(dc, s, lstrlenA(s), &sz);
                    hl.left = t.left - 2;
                    hl.right = t.left + sz.cx + 2;
                    hl.top = r.top;
                    hl.bottom = r.bottom;
                    if (hl.right > x + w)
                        hl.right = x + w;
                    cc_fill(dc, &hl, focus || (GetWindowLongA(h, GWL_STYLE) & LVS_SHOWSELALWAYS) ?
                            COLOR_HIGHLIGHT : COLOR_BTNFACE);
                    SetTextColor(dc, GetSysColor(focus ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
                } else
                    SetTextColor(dc, p->text);
                DrawTextA(dc, s, -1, &t, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS |
                          ((p->cfmt[k] & LVCFMT_JUSTIFYMASK) == LVCFMT_RIGHT ? DT_RIGHT :
                           (p->cfmt[k] & LVCFMT_JUSTIFYMASK) == LVCFMT_CENTER ? DT_CENTER : DT_LEFT));
                x += w;
            }
        } else {
            const char *s = item_text(h, p, i, 0, buf, sizeof buf);
            int big = v == LVS_ICON;
            HIMAGELIST il = p->il[big ? LVSIL_NORMAL : LVSIL_SMALL];
            t = r;
            if (il && p->items[i].image >= 0) {
                int cx, cy;
                ImageList_GetIconSize(il, &cx, &cy);
                if (big)
                    ImageList_Draw(il, p->items[i].image, dc, r.left + (r.right - r.left - cx) / 2, r.top + 2,
                                   sel ? ILD_SELECTED : ILD_NORMAL);
                else
                    ImageList_Draw(il, p->items[i].image, dc, r.left + 2, r.top, sel ? ILD_SELECTED : ILD_NORMAL);
            }
            if (big)
                t.top += 36;
            else
                t.left += il ? 20 : 2;
            if (sel)
                cc_fill(dc, &t, COLOR_HIGHLIGHT);
            SetTextColor(dc, sel ? GetSysColor(COLOR_HIGHLIGHTTEXT) : p->text);
            DrawTextA(dc, s, -1, &t, (big ? DT_CENTER | DT_WORDBREAK : DT_SINGLELINE | DT_VCENTER) | DT_NOPREFIX);
        }
        if (focus && i == p->focus) {
            t = r;
            if (v == LVS_REPORT && p->ncol)
                t.right = p->cw[0];
            DrawFocusRect(dc, &t);
        }
    }
    if (bk)
        DeleteObject(bk);
    SelectObject(dc, o);
    EndPaint(h, &ps);
}

/* ---- items ---- */

static LRESULT notify_item(HWND h, UINT code, int i, int sub, UINT newst, UINT oldst, UINT changed, LPARAM lp)
{
    NMLISTVIEW nm;
    ZeroMemory(&nm, sizeof nm);
    nm.iItem = i;
    nm.iSubItem = sub;
    nm.uNewState = newst;
    nm.uOldState = oldst;
    nm.uChanged = changed;
    nm.lParam = lp;
    return cc_notify(h, code, &nm.hdr);
}

static char *dup_text(const char *s)
{
    return s == LPSTR_TEXTCALLBACKA ? (char *)s : cc_strdup(s);
}

static void free_text(char *s)
{
    if (s != LPSTR_TEXTCALLBACKA)
        cc_free(s);
}

static int insert_item(HWND h, LV *p, const LVITEMA *in)
{
    int at, k;
    if (!in || in->iSubItem)
        return -1;
    if (p->n == p->cap) {
        LI *n = (LI *)cc_alloc((p->cap + 16) * sizeof *n);
        if (!n)
            return -1;
        if (p->items)
            CopyMemory(n, p->items, p->n * sizeof *n);
        cc_free(p->items);
        p->items = n;
        p->cap += 16;
    }
    at = in->iItem < 0 || in->iItem > p->n ? p->n : in->iItem;
    if (GetWindowLongA(h, GWL_STYLE) & (LVS_SORTASCENDING | LVS_SORTDESCENDING)) {
        int desc = (GetWindowLongA(h, GWL_STYLE) & LVS_SORTDESCENDING) != 0;
        for (at = 0; at < p->n; at++) {
            int c = lstrcmpiA(in->pszText ? in->pszText : "", p->items[at].text ? p->items[at].text : "");
            if (desc ? c > 0 : c < 0)
                break;
        }
    }
    for (k = p->n; k > at; k--)
        p->items[k] = p->items[k - 1];
    ZeroMemory(&p->items[at], sizeof p->items[at]);
    p->items[at].image = -1;
    if (in->mask & LVIF_TEXT)
        p->items[at].text = dup_text(in->pszText);
    if (in->mask & LVIF_IMAGE)
        p->items[at].image = in->iImage;
    if (in->mask & LVIF_STATE)
        p->items[at].state = in->state & in->stateMask;
    if (in->mask & LVIF_PARAM)
        p->items[at].lparam = in->lParam;
    p->n++;
    if (p->focus >= at && p->n > 1)
        p->focus++;
    notify_item(h, LVN_INSERTITEM, at, 0, 0, 0, 0, 0);
    InvalidateRect(h, NULL, TRUE);
    return at;
}

static void free_item(LV *p, LI *it)
{
    int k;
    free_text(it->text);
    if (it->sub) {
        for (k = 0; k < p->nsub; k++)
            free_text(it->sub[k]);
        cc_free(it->sub);
    }
}

static BOOL delete_item(HWND h, LV *p, int i)
{
    int k;
    if (i < 0 || i >= p->n)
        return FALSE;
    notify_item(h, LVN_DELETEITEM, i, 0, 0, 0, 0, p->items[i].lparam);
    free_item(p, &p->items[i]);
    for (k = i; k < p->n - 1; k++)
        p->items[k] = p->items[k + 1];
    p->n--;
    if (p->focus >= p->n)
        p->focus = p->n - 1;
    if (p->focus < 0)
        p->focus = 0;
    InvalidateRect(h, NULL, TRUE);
    return TRUE;
}

static BOOL set_sub(LV *p, int i, int sub, const char *s)
{
    LI *it = &p->items[i];
    if (sub > p->nsub) {
        int k, j, ns = sub + 4;
        for (j = 0; j < p->n; j++) {
            char **n = (char **)cc_alloc(ns * sizeof *n);
            if (!n)
                return FALSE;
            for (k = 0; k < p->nsub && p->items[j].sub; k++)
                n[k] = p->items[j].sub[k];
            cc_free(p->items[j].sub);
            p->items[j].sub = n;
        }
        p->nsub = ns;
    }
    if (!it->sub) {
        it->sub = (char **)cc_alloc(p->nsub * sizeof(char *));
        if (!it->sub)
            return FALSE;
    }
    free_text(it->sub[sub - 1]);
    it->sub[sub - 1] = dup_text(s);
    return TRUE;
}

static BOOL set_state(HWND h, LV *p, int i, UINT st, UINT mask)
{
    UINT old, nw;
    int a = i < 0 ? 0 : i, b = i < 0 ? p->n - 1 : i;
    if (i >= p->n)
        return FALSE;
    for (i = a; i <= b; i++) {
        old = p->items[i].state;
        nw = (old & ~mask) | (st & mask);
        if (nw == old)
            continue;
        if (notify_item(h, LVN_ITEMCHANGING, i, 0, nw, old, LVIF_STATE, p->items[i].lparam))
            continue;
        p->items[i].state = nw;
        if (nw & LVIS_FOCUSED)
            p->focus = i;
        notify_item(h, LVN_ITEMCHANGED, i, 0, nw, old, LVIF_STATE, p->items[i].lparam);
    }
    InvalidateRect(h, NULL, FALSE);
    return TRUE;
}

static int hit(HWND h, LV *p, POINT pt)
{
    RECT r;
    int i;
    for (i = p->top; i < p->n; i++) {
        item_box(h, p, i, &r);
        if (PtInRect(&r, pt))
            return i;
    }
    return -1;
}

static void select_only(HWND h, LV *p, int i)
{
    int k;
    for (k = 0; k < p->n; k++)
        if (k != i && (p->items[k].state & LVIS_SELECTED))
            set_state(h, p, k, 0, LVIS_SELECTED);
    if (i >= 0)
        set_state(h, p, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
}

static int visible_rows(HWND h, LV *p)
{
    RECT c;
    GetClientRect(h, &c);
    return (c.bottom - header_h(h, p)) / row_h(h, p);
}

static void ensure_visible(HWND h, LV *p, int i)
{
    int vr = visible_rows(h, p);
    if (VIEW(h) != LVS_REPORT)
        return;
    if (i < p->top)
        p->top = i;
    else if (vr > 0 && i >= p->top + vr)
        p->top = i - vr + 1;
    SetScrollPos(h, SB_VERT, p->top, TRUE);
    InvalidateRect(h, NULL, TRUE);
}

static void update_scroll(HWND h, LV *p)
{
    int vr = visible_rows(h, p);
    if (VIEW(h) == LVS_REPORT && p->n > vr && vr > 0) {
        SetScrollRange(h, SB_VERT, 0, p->n - vr, FALSE);
        SetScrollPos(h, SB_VERT, p->top, TRUE);
    } else if (GetWindowLongA(h, GWL_STYLE) & WS_VSCROLL)
        SetScrollRange(h, SB_VERT, 0, 0, TRUE);
}

static int next_item(LV *p, int start, UINT flags)
{
    int i;
    for (i = start + 1; i < p->n; i++) {
        if ((flags & LVNI_SELECTED) && !(p->items[i].state & LVIS_SELECTED))
            continue;
        if ((flags & LVNI_FOCUSED) && !(p->items[i].state & LVIS_FOCUSED))
            continue;
        return i;
    }
    return -1;
}

/* ---- columns ---- */

static int insert_column(HWND h, LV *p, int at, const LVCOLUMNA *c)
{
    HDITEMA hd;
    int k;
    if (!c || p->ncol >= 64)
        return -1;
    if (at < 0 || at > p->ncol)
        at = p->ncol;
    for (k = p->ncol; k > at; k--) {
        p->cw[k] = p->cw[k - 1];
        p->cfmt[k] = p->cfmt[k - 1];
    }
    p->cw[at] = (c->mask & LVCF_WIDTH) ? c->cx : 50;
    p->cfmt[at] = (c->mask & LVCF_FMT) ? c->fmt : LVCFMT_LEFT;
    p->ncol++;
    if (p->header) {
        hd.mask = HDI_WIDTH | HDI_FORMAT | ((c->mask & LVCF_TEXT) ? HDI_TEXT : 0);
        hd.cxy = p->cw[at];
        hd.fmt = HDF_STRING | ((p->cfmt[at] & LVCFMT_JUSTIFYMASK) == LVCFMT_RIGHT ? HDF_RIGHT :
                               (p->cfmt[at] & LVCFMT_JUSTIFYMASK) == LVCFMT_CENTER ? HDF_CENTER : HDF_LEFT);
        hd.pszText = c->pszText;
        SendMessageA(p->header, HDM_INSERTITEMA, at, (LPARAM)&hd);
    }
    InvalidateRect(h, NULL, TRUE);
    return at;
}

LRESULT CALLBACK listview_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    LV *p = CC_DATA(h, LV);
    int i;
    switch (m) {
    case WM_NCCREATE:
        p = (LV *)cc_alloc(sizeof *p);
        if (!p)
            return FALSE;
        p->bk = GetSysColor(COLOR_WINDOW);
        p->text = GetSysColor(COLOR_WINDOWTEXT);
        p->edge = (((CREATESTRUCTA *)l)->dwExStyle & WS_EX_CLIENTEDGE) != 0;
        p->textbk = CLR_NONE;
        CC_SETDATA(h, p);
        break;
    case WM_CREATE:
        p->header = CreateWindowA(WC_HEADERA, NULL, WS_CHILD | HDS_BUTTONS, 0, 0, 0, 0, h, (HMENU)0,
                                  cc_inst, NULL);
        SendMessageA(p->header, WM_SETFONT, (WPARAM)lv_font(p), 0);
        layout_header(h, p);
        return 0;
    case WM_NCDESTROY:
        if (p) {
            notify_item(h, LVN_DELETEALLITEMS, -1, 0, 0, 0, 0, 0);
            for (i = 0; i < p->n; i++)
                free_item(p, &p->items[i]);
            cc_free(p->items);
            cc_free(p);
        }
        CC_SETDATA(h, 0);
        break;
    case WM_SIZE:
        layout_header(h, p);
        update_scroll(h, p);
        return 0;
    case WM_STYLECHANGED:
        layout_header(h, p);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_PAINT:
        lv_paint(h, p);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETFONT:
        p->font = (HFONT)w;
        if (p->header)
            SendMessageA(p->header, WM_SETFONT, w, 0);
        layout_header(h, p);
        if (LOWORD(l))
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)p->font;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(h, NULL, FALSE);
        {
            NMHDR nm;
            cc_notify(h, m == WM_SETFOCUS ? NM_SETFOCUS : NM_KILLFOCUS, &nm);
        }
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_NOTIFY: {
        NMHDR *nm = (NMHDR *)l;
        if (nm && nm->hwndFrom == p->header) {
            if (nm->code == HDN_ITEMCLICKA) {
                notify_item(h, LVN_COLUMNCLICK, -1, ((NMHEADERA *)l)->iItem, 0, 0, 0, 0);
            } else if (nm->code == HDN_TRACKA || nm->code == HDN_ENDTRACKA || nm->code == HDN_ITEMCHANGEDA) {
                NMHEADERA *hn = (NMHEADERA *)l;
                if (hn->pitem && (hn->pitem->mask & HDI_WIDTH) && hn->iItem >= 0 && hn->iItem < p->ncol) {
                    p->cw[hn->iItem] = hn->pitem->cxy;
                    InvalidateRect(h, NULL, TRUE);
                }
            }
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        POINT pt;
        NMHDR nm;
        pt.x = (short)LOWORD(l);
        pt.y = (short)HIWORD(l);
        SetFocus(h);
        i = hit(h, p, pt);
        if (m != WM_LBUTTONDBLCLK) {
            if ((w & MK_CONTROL) && i >= 0 && !(GetWindowLongA(h, GWL_STYLE) & LVS_SINGLESEL))
                set_state(h, p, i, (p->items[i].state ^ LVIS_SELECTED) | LVIS_FOCUSED,
                          LVIS_SELECTED | LVIS_FOCUSED);
            else if ((w & MK_SHIFT) && i >= 0 && !(GetWindowLongA(h, GWL_STYLE) & LVS_SINGLESEL)) {
                int a = p->anchor < i ? p->anchor : i, b = p->anchor < i ? i : p->anchor, k;
                for (k = 0; k < p->n; k++)
                    set_state(h, p, k, k >= a && k <= b ? LVIS_SELECTED : 0, LVIS_SELECTED);
                set_state(h, p, i, LVIS_FOCUSED, LVIS_FOCUSED);
            } else if (i >= 0 || m == WM_LBUTTONDOWN) {
                select_only(h, p, i);
                if (i >= 0)
                    p->anchor = i;
            }
            if (i >= 0 && m == WM_LBUTTONDOWN) {
                p->down = 1;
                p->downi = i;
                p->downpt = pt;
            }
        }
        cc_notify(h, m == WM_LBUTTONDOWN ? NM_CLICK : m == WM_RBUTTONDOWN ? NM_RCLICK : NM_DBLCLK, &nm);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (p->down && (w & MK_LBUTTON)) {
            int dx = (short)LOWORD(l) - p->downpt.x, dy = (short)HIWORD(l) - p->downpt.y;
            if (dx > 2 || dx < -2 || dy > 2 || dy < -2) {
                p->down = 0;
                notify_item(h, LVN_BEGINDRAG, p->downi, 0, 0, 0, 0, p->items[p->downi].lparam);
            }
        } else
            p->down = 0;
        return 0;
    case WM_LBUTTONUP:
        p->down = 0;
        return 0;
    case WM_KEYDOWN: {
        int to = p->focus;
        NMLVKEYDOWN kd;
        kd.wVKey = (WORD)w;
        kd.flags = 0;
        cc_notify(h, LVN_KEYDOWN, &kd.hdr);
        switch (w) {
        case VK_UP: case VK_LEFT: to--; break;
        case VK_DOWN: case VK_RIGHT: to++; break;
        case VK_HOME: to = 0; break;
        case VK_END: to = p->n - 1; break;
        case VK_PRIOR: to -= visible_rows(h, p); break;
        case VK_NEXT: to += visible_rows(h, p); break;
        default: return 0;
        }
        if (to < 0)
            to = 0;
        if (to >= p->n)
            to = p->n - 1;
        if (to >= 0) {
            select_only(h, p, to);
            p->anchor = to;
            ensure_visible(h, p, to);
        }
        return 0;
    }
    case WM_VSCROLL: {
        int vr = visible_rows(h, p), max = p->n - vr, t = p->top;
        switch (LOWORD(w)) {
        case SB_LINEUP: t--; break;
        case SB_LINEDOWN: t++; break;
        case SB_PAGEUP: t -= vr; break;
        case SB_PAGEDOWN: t += vr; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: t = (short)HIWORD(w); break;
        case SB_TOP: t = 0; break;
        case SB_BOTTOM: t = max; break;
        }
        if (t > max)
            t = max;
        if (t < 0)
            t = 0;
        if (t != p->top) {
            p->top = t;
            SetScrollPos(h, SB_VERT, t, TRUE);
            InvalidateRect(h, NULL, TRUE);
        }
        return 0;
    }
    case LVM_GETITEMCOUNT:
        return p->n;
    case LVM_SETITEMCOUNT:
        return TRUE;
    case LVM_INSERTITEMA:
        i = insert_item(h, p, (const LVITEMA *)l);
        update_scroll(h, p);
        return i;
    case LVM_DELETEITEM:
        i = delete_item(h, p, (int)w);
        update_scroll(h, p);
        return i;
    case LVM_DELETEALLITEMS:
        notify_item(h, LVN_DELETEALLITEMS, -1, 0, 0, 0, 0, 0);
        while (p->n)
            delete_item(h, p, p->n - 1);
        p->top = 0;
        update_scroll(h, p);
        return TRUE;
    case LVM_SETITEMA:
    case LVM_SETITEMTEXTA: {
        const LVITEMA *in = (const LVITEMA *)l;
        int idx = m == LVM_SETITEMTEXTA ? (int)w : (in ? in->iItem : -1);
        if (!in || idx < 0 || idx >= p->n)
            return FALSE;
        if (m == LVM_SETITEMTEXTA || (in->mask & LVIF_TEXT)) {
            if (in->iSubItem) {
                if (!set_sub(p, idx, in->iSubItem, in->pszText))
                    return FALSE;
            } else {
                free_text(p->items[idx].text);
                p->items[idx].text = dup_text(in->pszText);
            }
        }
        if (m == LVM_SETITEMA && !in->iSubItem) {
            if (in->mask & LVIF_IMAGE)
                p->items[idx].image = in->iImage;
            if (in->mask & LVIF_PARAM)
                p->items[idx].lparam = in->lParam;
            if (in->mask & LVIF_STATE)
                set_state(h, p, idx, in->state, in->stateMask);
        }
        InvalidateRect(h, NULL, FALSE);
        return TRUE;
    }
    case LVM_GETITEMA:
    case LVM_GETITEMTEXTA: {
        LVITEMA *out = (LVITEMA *)l;
        int idx = m == LVM_GETITEMTEXTA ? (int)w : (out ? out->iItem : -1);
        char buf[260];
        if (!out || idx < 0 || idx >= p->n)
            return m == LVM_GETITEMTEXTA ? 0 : FALSE;
        if (m == LVM_GETITEMTEXTA || (out->mask & LVIF_TEXT)) {
            const char *s = item_text(h, p, idx, out->iSubItem, buf, sizeof buf);
            if (out->pszText && out->cchTextMax > 0)
                lstrcpynA(out->pszText, s, out->cchTextMax);
            if (m == LVM_GETITEMTEXTA)
                return out->pszText ? lstrlenA(out->pszText) : 0;
        }
        if (out->mask & LVIF_IMAGE)
            out->iImage = p->items[idx].image;
        if (out->mask & LVIF_PARAM)
            out->lParam = p->items[idx].lparam;
        if (out->mask & LVIF_STATE)
            out->state = p->items[idx].state & out->stateMask;
        return TRUE;
    }
    case LVM_SETITEMSTATE: {
        const LVITEMA *in = (const LVITEMA *)l;
        return in ? set_state(h, p, (int)w, in->state, in->stateMask) : FALSE;
    }
    case LVM_GETITEMSTATE:
        return (int)w >= 0 && (int)w < p->n ? p->items[w].state & (UINT)l : 0;
    case LVM_GETSELECTEDCOUNT: {
        int c = 0;
        for (i = 0; i < p->n; i++)
            if (p->items[i].state & LVIS_SELECTED)
                c++;
        return c;
    }
    case LVM_GETNEXTITEM:
        return next_item(p, (int)w, LOWORD(l));
    case LVM_FINDITEMA: {
        const LVFINDINFOA *fi = (const LVFINDINFOA *)l;
        if (!fi)
            return -1;
        for (i = (int)w + 1; i < p->n; i++) {
            if ((fi->flags & LVFI_PARAM) && p->items[i].lparam == fi->lParam)
                return i;
            if ((fi->flags & LVFI_STRING) && fi->psz && p->items[i].text != LPSTR_TEXTCALLBACKA) {
                const char *s = p->items[i].text ? p->items[i].text : "";
                if (fi->flags & LVFI_PARTIAL) {
                    int n = lstrlenA(fi->psz);
                    char b[260];
                    lstrcpynA(b, s, n + 1 < 260 ? n + 1 : 260);
                    if (!lstrcmpiA(b, fi->psz))
                        return i;
                } else if (!lstrcmpiA(s, fi->psz))
                    return i;
            }
        }
        return -1;
    }
    case LVM_GETITEMRECT:
        if ((int)w < 0 || (int)w >= p->n || !l)
            return FALSE;
        item_box(h, p, (int)w, (RECT *)l);
        return TRUE;
    case LVM_HITTEST: {
        LVHITTESTINFO *ht = (LVHITTESTINFO *)l;
        if (!ht)
            return -1;
        ht->iItem = hit(h, p, ht->pt);
        ht->flags = ht->iItem >= 0 ? LVHT_ONITEMLABEL : LVHT_NOWHERE;
        return ht->iItem;
    }
    case LVM_ENSUREVISIBLE:
        ensure_visible(h, p, (int)w);
        return TRUE;
    case LVM_GETTOPINDEX:
        return p->top;
    case LVM_GETCOUNTPERPAGE:
        return visible_rows(h, p);
    case LVM_SCROLL:
        SendMessageA(h, WM_VSCROLL, MAKEWPARAM(SB_THUMBPOSITION, p->top + (int)l / row_h(h, p)), 0);
        return TRUE;
    case LVM_REDRAWITEMS:
    case LVM_UPDATE:
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case LVM_ARRANGE:
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case LVM_SORTITEMS: {
        PFNLVCOMPARE f = (PFNLVCOMPARE)l;
        int a, b;
        if (!f)
            return FALSE;
        for (a = 1; a < p->n; a++)      /* (insertion sort: stable) */
            for (b = a; b > 0 && f(p->items[b - 1].lparam, p->items[b].lparam, (LPARAM)w) > 0; b--) {
                LI t = p->items[b];
                p->items[b] = p->items[b - 1];
                p->items[b - 1] = t;
            }
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    }
    case LVM_SETIMAGELIST: {
        HIMAGELIST o;
        if ((int)w < 0 || (int)w > 2)
            return 0;
        o = p->il[w];
        p->il[w] = (HIMAGELIST)l;
        InvalidateRect(h, NULL, TRUE);
        return (LRESULT)o;
    }
    case LVM_GETIMAGELIST:
        return (int)w >= 0 && (int)w <= 2 ? (LRESULT)p->il[w] : 0;
    case LVM_SETBKCOLOR:
        p->bk = (COLORREF)l;
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case LVM_GETBKCOLOR:
        return p->bk;
    case LVM_SETTEXTCOLOR:
        p->text = (COLORREF)l;
        return TRUE;
    case LVM_GETTEXTCOLOR:
        return p->text;
    case LVM_SETTEXTBKCOLOR:
        p->textbk = (COLORREF)l;
        return TRUE;
    case LVM_GETTEXTBKCOLOR:
        return p->textbk;
    case LVM_GETSTRINGWIDTHA: {
        HDC dc = GetDC(h);
        HFONT o = (HFONT)SelectObject(dc, lv_font(p));
        SIZE sz;
        sz.cx = 0;
        if (l)
            GetTextExtentPointA(dc, (const char *)l, lstrlenA((const char *)l), &sz);
        SelectObject(dc, o);
        ReleaseDC(h, dc);
        return sz.cx;
    }
    case LVM_INSERTCOLUMNA:
        return insert_column(h, p, (int)w, (const LVCOLUMNA *)l);
    case LVM_DELETECOLUMN:
        if ((int)w < 0 || (int)w >= p->ncol)
            return FALSE;
        for (i = (int)w; i < p->ncol - 1; i++) {
            p->cw[i] = p->cw[i + 1];
            p->cfmt[i] = p->cfmt[i + 1];
        }
        p->ncol--;
        if (p->header)
            SendMessageA(p->header, HDM_DELETEITEM, w, 0);
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case LVM_GETCOLUMNA: {
        LVCOLUMNA *c = (LVCOLUMNA *)l;
        if (!c || (int)w < 0 || (int)w >= p->ncol)
            return FALSE;
        if (c->mask & LVCF_WIDTH)
            c->cx = p->cw[w];
        if (c->mask & LVCF_FMT)
            c->fmt = p->cfmt[w];
        if ((c->mask & LVCF_TEXT) && c->pszText && p->header) {
            HDITEMA hd;
            hd.mask = HDI_TEXT;
            hd.pszText = c->pszText;
            hd.cchTextMax = c->cchTextMax;
            SendMessageA(p->header, HDM_GETITEMA, w, (LPARAM)&hd);
        }
        if (c->mask & LVCF_SUBITEM)
            c->iSubItem = (int)w;
        return TRUE;
    }
    case LVM_SETCOLUMNA: {
        const LVCOLUMNA *c = (const LVCOLUMNA *)l;
        HDITEMA hd;
        if (!c || (int)w < 0 || (int)w >= p->ncol)
            return FALSE;
        hd.mask = 0;
        if (c->mask & LVCF_WIDTH) {
            p->cw[w] = c->cx;
            hd.mask |= HDI_WIDTH;
            hd.cxy = c->cx;
        }
        if (c->mask & LVCF_FMT)
            p->cfmt[w] = c->fmt;
        if (c->mask & LVCF_TEXT) {
            hd.mask |= HDI_TEXT;
            hd.pszText = c->pszText;
        }
        if (p->header && hd.mask)
            SendMessageA(p->header, HDM_SETITEMA, w, (LPARAM)&hd);
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    }
    case LVM_GETCOLUMNWIDTH:
        return (int)w >= 0 && (int)w < p->ncol ? p->cw[w] : 0;
    case LVM_SETCOLUMNWIDTH: {
        LVCOLUMNA c;
        c.mask = LVCF_WIDTH;
        c.cx = (short)LOWORD(l) < 0 ? 100 : (short)LOWORD(l);  /* (LVSCW_AUTOSIZE: UNVERIFIED) */
        return SendMessageA(h, LVM_SETCOLUMNA, w, (LPARAM)&c);
    }
    case LVM_GETORIGIN:
        if (l) {
            ((POINT *)l)->x = 0;
            ((POINT *)l)->y = 0;
        }
        return TRUE;
    case LVM_GETVIEWRECT:
        if (l)
            GetClientRect(h, (RECT *)l);
        return TRUE;
    case LVM_GETEDITCONTROL:
    case LVM_EDITLABELA:
        return 0;                       /* (label editing: not yet) */
    }
    return DefWindowProcA(h, m, w, l);
}
