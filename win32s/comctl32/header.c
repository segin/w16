/*
 * header.c - w16's COMCTL32: the header control (SysHeader32), as 3.1's
 * Win32s draws it (W32CC): items side by side, each a highlight line top
 * and left, shadow then black bottom and right; its text in the control's
 * font (the System font unless WM_SETFONT gave one) 6 pixels in from the
 * side it is aligned to, centred up and down. The rest of the width after
 * the last item the same frame. Dividers between items can be dragged
 * (HDN_BEGINTRACK, HDN_TRACK, HDN_ENDTRACK); a click on an item with
 * HDS_BUTTONS sends HDN_ITEMCLICK; changes send HDN_ITEMCHANGING and
 * HDN_ITEMCHANGED.
 */
#include "cci.h"

typedef struct {
    UINT mask;
    int cxy;
    char *text;
    HBITMAP bm;
    int fmt;
    LPARAM lparam;
} HI;

typedef struct {
    int n;
    HI *items;
    HFONT font;
    int track, trackx0, trackw0, pressed;
} HD;

#define PAD 6

static void item_rect(HWND h, HD *p, int i, RECT *r)
{
    int k, x = 0;
    GetClientRect(h, r);
    for (k = 0; k < i; k++)
        x += p->items[k].cxy;
    r->left = x;
    r->right = x + p->items[i].cxy;
}

static void hd_paint(HWND h, HD *p)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    HFONT o = (HFONT)SelectObject(dc, p->font ? p->font : GetStockObject(SYSTEM_FONT));
    RECT c, r, t;
    int i;
    GetClientRect(h, &c);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    r.right = 0;
    for (i = 0; i < p->n; i++) {
        HI *it = &p->items[i];
        item_rect(h, p, i, &r);
        t = r;
        InflateRect(&t, -1, -1);
        cc_fill(dc, &t, COLOR_BTNFACE);
        if (p->pressed == i + 1) {
            cc_frame(dc, &r, COLOR_BTNSHADOW, COLOR_BTNSHADOW);
            OffsetRect(&t, 1, 1);
        } else
            cc_edge_item(dc, &r);
        if ((it->mask & HDI_TEXT) && it->text) {
            UINT fl = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
            int a = it->fmt & HDF_JUSTIFYMASK;
            t.left = r.left + PAD;
            t.right = r.right - PAD;
            fl |= a == HDF_RIGHT ? DT_RIGHT : a == HDF_CENTER ? DT_CENTER : DT_LEFT;
            if (p->pressed == i + 1)
                OffsetRect(&t, 1, 1);
            DrawTextA(dc, it->text, -1, &t, fl);
        }
    }
    if (r.right < c.right) {
        /* the filler after the last item: its right edges outside the
           window (3.1's Win32s, the list view's header in W32CC) */
        r.left = r.right;
        r.right = c.right + 2;
        t = r;
        InflateRect(&t, -1, -1);
        cc_fill(dc, &t, COLOR_BTNFACE);
        cc_edge_item(dc, &r);
    }
    SelectObject(dc, o);
    EndPaint(h, &ps);
}

static LRESULT notify_item(HWND h, UINT code, int i, int button, HI *it)
{
    NMHEADERA nm;
    HDITEMA hi;
    nm.iItem = i;
    nm.iButton = button;
    nm.pitem = 0;
    if (it) {
        hi.mask = it->mask;
        hi.cxy = it->cxy;
        hi.pszText = it->text;
        hi.hbm = it->bm;
        hi.cchTextMax = it->text ? lstrlenA(it->text) : 0;
        hi.fmt = it->fmt;
        hi.lParam = it->lparam;
        nm.pitem = &hi;
    }
    return cc_notify(h, code, &nm.hdr);
}

static int insert(HWND h, HD *p, int at, const HDITEMA *in)
{
    HI *n;
    int i;
    if (!in)
        return -1;
    if (at < 0 || at > p->n)
        at = p->n;
    n = (HI *)cc_alloc((p->n + 1) * sizeof *n);
    if (!n)
        return -1;
    for (i = 0; i < at; i++)
        n[i] = p->items[i];
    for (i = at; i < p->n; i++)
        n[i + 1] = p->items[i];
    ZeroMemory(&n[at], sizeof n[at]);
    n[at].mask = in->mask;
    if (in->mask & HDI_WIDTH)
        n[at].cxy = in->cxy;
    if (in->mask & HDI_TEXT)
        n[at].text = cc_strdup(in->pszText);
    if (in->mask & HDI_BITMAP)
        n[at].bm = in->hbm;
    if (in->mask & HDI_FORMAT)
        n[at].fmt = in->fmt;
    if (in->mask & HDI_LPARAM)
        n[at].lparam = in->lParam;
    cc_free(p->items);
    p->items = n;
    p->n++;
    InvalidateRect(h, NULL, TRUE);
    return at;
}

static BOOL set_item(HWND h, HD *p, int i, const HDITEMA *in)
{
    HI *it;
    if (i < 0 || i >= p->n || !in)
        return FALSE;
    it = &p->items[i];
    if (notify_item(h, HDN_ITEMCHANGINGA, i, 0, it))
        return FALSE;
    if (in->mask & HDI_WIDTH)
        it->cxy = in->cxy;
    if (in->mask & HDI_TEXT) {
        cc_free(it->text);
        it->text = cc_strdup(in->pszText);
    }
    if (in->mask & HDI_BITMAP)
        it->bm = in->hbm;
    if (in->mask & HDI_FORMAT)
        it->fmt = in->fmt;
    if (in->mask & HDI_LPARAM)
        it->lparam = in->lParam;
    it->mask |= in->mask;
    notify_item(h, HDN_ITEMCHANGEDA, i, 0, it);
    InvalidateRect(h, NULL, TRUE);
    return TRUE;
}

static BOOL get_item(HD *p, int i, HDITEMA *out)
{
    HI *it;
    if (i < 0 || i >= p->n || !out)
        return FALSE;
    it = &p->items[i];
    if (out->mask & HDI_WIDTH)
        out->cxy = it->cxy;
    if ((out->mask & HDI_TEXT) && out->pszText && out->cchTextMax > 0) {
        lstrcpynA(out->pszText, it->text ? it->text : "", out->cchTextMax);
    }
    if (out->mask & HDI_BITMAP)
        out->hbm = it->bm;
    if (out->mask & HDI_FORMAT)
        out->fmt = it->fmt;
    if (out->mask & HDI_LPARAM)
        out->lParam = it->lparam;
    return TRUE;
}

/* the divider under the point: the item whose right edge is within 4
   pixels */
static int divider_at(HWND h, HD *p, int x)
{
    RECT r;
    int i;
    for (i = 0; i < p->n; i++) {
        item_rect(h, p, i, &r);
        if (x >= r.right - 4 && x <= r.right + 4)
            return i;
    }
    return -1;
}

static int item_at(HWND h, HD *p, int x)
{
    RECT r;
    int i;
    for (i = 0; i < p->n; i++) {
        item_rect(h, p, i, &r);
        if (x >= r.left && x < r.right)
            return i;
    }
    return -1;
}

LRESULT CALLBACK header_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    HD *p = CC_DATA(h, HD);
    int i;
    switch (m) {
    case WM_NCCREATE:
        p = (HD *)cc_alloc(sizeof *p);
        if (!p)
            return FALSE;
        p->track = -1;
        CC_SETDATA(h, p);
        break;
    case WM_NCDESTROY:
        if (p) {
            for (i = 0; i < p->n; i++)
                cc_free(p->items[i].text);
            cc_free(p->items);
            cc_free(p);
        }
        CC_SETDATA(h, 0);
        break;
    case WM_PAINT:
        hd_paint(h, p);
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
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            SetCursor(LoadCursorA(NULL, divider_at(h, p, pt.x) >= 0 ? IDC_SIZEWE : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(l), d = divider_at(h, p, x);
        if (d >= 0 && !notify_item(h, HDN_BEGINTRACKA, d, 0, &p->items[d])) {
            p->track = d;
            p->trackx0 = x;
            p->trackw0 = p->items[d].cxy;
            SetCapture(h);
        } else if ((GetWindowLongA(h, GWL_STYLE) & HDS_BUTTONS) && (i = item_at(h, p, x)) >= 0) {
            p->pressed = i + 1;
            SetCapture(h);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (p->track >= 0) {
            int nw = p->trackw0 + (short)LOWORD(l) - p->trackx0;
            if (nw < 0)
                nw = 0;
            p->items[p->track].cxy = nw;
            notify_item(h, HDN_TRACKA, p->track, 0, &p->items[p->track]);
            InvalidateRect(h, NULL, TRUE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (p->track >= 0) {
            int t = p->track;
            p->track = -1;
            ReleaseCapture();
            notify_item(h, HDN_ENDTRACKA, t, 0, &p->items[t]);
            notify_item(h, HDN_ITEMCHANGEDA, t, 0, &p->items[t]);
        } else if (p->pressed) {
            int it = p->pressed - 1;
            p->pressed = 0;
            ReleaseCapture();
            InvalidateRect(h, NULL, FALSE);
            if (item_at(h, p, (short)LOWORD(l)) == it)
                notify_item(h, HDN_ITEMCLICKA, it, 0, 0);
        }
        return 0;
    case WM_LBUTTONDBLCLK: {
        int d = divider_at(h, p, (short)LOWORD(l));
        if (d >= 0)
            notify_item(h, HDN_DIVIDERDBLCLICKA, d, 0, 0);
        else if ((i = item_at(h, p, (short)LOWORD(l))) >= 0)
            notify_item(h, HDN_ITEMDBLCLICKA, i, 0, 0);
        return 0;
    }
    case HDM_GETITEMCOUNT:
        return p->n;
    case HDM_INSERTITEMA:
        return insert(h, p, (int)w, (const HDITEMA *)l);
    case HDM_DELETEITEM:
        if ((int)w < 0 || (int)w >= p->n)
            return FALSE;
        cc_free(p->items[w].text);
        for (i = (int)w; i < p->n - 1; i++)
            p->items[i] = p->items[i + 1];
        p->n--;
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case HDM_GETITEMA:
        return get_item(p, (int)w, (HDITEMA *)l);
    case HDM_SETITEMA:
        return set_item(h, p, (int)w, (const HDITEMA *)l);
    case HDM_LAYOUT: {
        HDLAYOUT *lo = (HDLAYOUT *)l;
        HDC dc;
        TEXTMETRICA tm;
        HFONT o;
        int ht;
        if (!lo || !lo->prc || !lo->pwpos)
            return FALSE;
        dc = GetDC(h);
        o = (HFONT)SelectObject(dc, p->font ? p->font : GetStockObject(SYSTEM_FONT));
        GetTextMetricsA(dc, &tm);
        SelectObject(dc, o);
        ReleaseDC(h, dc);
        ht = tm.tmHeight + 8;
        lo->pwpos->hwnd = h;
        lo->pwpos->hwndInsertAfter = 0;
        lo->pwpos->x = lo->prc->left;
        lo->pwpos->y = lo->prc->top;
        lo->pwpos->cx = lo->prc->right - lo->prc->left;
        lo->pwpos->cy = ht;
        lo->pwpos->flags = SWP_NOZORDER;
        lo->prc->top += ht;
        return TRUE;
    }
    case HDM_HITTEST: {
        HDHITTESTINFO *ht = (HDHITTESTINFO *)l;
        if (!ht)
            return -1;
        ht->iItem = -1;
        ht->flags = HHT_NOWHERE;
        if ((i = divider_at(h, p, ht->pt.x)) >= 0) {
            ht->iItem = i;
            ht->flags = HHT_ONDIVIDER;
        } else if ((i = item_at(h, p, ht->pt.x)) >= 0) {
            ht->iItem = i;
            ht->flags = HHT_ONHEADER;
        }
        return ht->iItem;
    }
    }
    return DefWindowProcA(h, m, w, l);
}
