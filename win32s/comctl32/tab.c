/*
 * tab.c - w16's COMCTL32: the tab control (SysTabControl32), as 3.1's
 * Win32s draws it (W32CC, a single row): tabs from 2 pixels in, each its
 * text's width and 6 pixels either side, 2 pixels down, the font's height
 * and 5 high (the System font unless WM_SETFONT gave one); a highlight
 * line left, a pixel's corner, top; shadow then black right. The selected
 * one 2 pixels bigger left, right and up, drawn last over its neighbours,
 * open into the body (its text 2 pixels up). The body under the tabs: a
 * highlight line top and left, shadow then black bottom and right. A click
 * selects (TCN_SELCHANGING, which may refuse, then TCN_SELCHANGE).
 */
#include "cci.h"

typedef struct {
    UINT mask;
    char *text;
    int image;
    LPARAM lparam;
} TI;

typedef struct {
    int n, sel, focus;
    TI *items;
    HFONT font;
    HIMAGELIST il;
    int fixw, fixh, padx, pady;
} TC;

static HFONT tc_font(TC *p)
{
    return p->font ? p->font : (HFONT)GetStockObject(SYSTEM_FONT);
}

static int text_h(HWND h, TC *p, int *th)
{
    HDC dc = GetDC(h);
    HFONT o = (HFONT)SelectObject(dc, tc_font(p));
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    *th = tm.tmHeight;
    return p->fixh ? p->fixh : tm.tmHeight + 5;
}

/* a tab's nominal rectangle (the selected one is drawn bigger) */
static void tab_rect(HWND h, TC *p, int i, RECT *r)
{
    HDC dc = GetDC(h);
    HFONT o = (HFONT)SelectObject(dc, tc_font(p));
    int k, x = 2, th, ht = text_h(h, p, &th);
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    for (k = 0; k <= i && k < p->n; k++) {
        SIZE sz;
        int w;
        sz.cx = 0;
        if (p->items[k].text)
            GetTextExtentPointA(dc, p->items[k].text, lstrlenA(p->items[k].text), &sz);
        /* (at least six average characters: 3.1's Win32s's "View" tab, W32CC) */
        if (sz.cx < 6 * tm.tmAveCharWidth)
            sz.cx = 6 * tm.tmAveCharWidth;
        w = p->fixw ? p->fixw : sz.cx + 2 * p->padx;
        if (k == i) {
            r->left = x;
            r->right = x + w;
        }
        x += w;
    }
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    r->top = 2;
    r->bottom = 2 + ht;
}

static int body_top(HWND h, TC *p)
{
    int th;
    return p->n ? 2 + text_h(h, p, &th) : 0;
}

static void draw_tab(HWND h, HDC dc, TC *p, int i, int sel, int bt)
{
    RECT r, in, t;
    COLORREF hi = GetSysColor(COLOR_BTNHIGHLIGHT), sh = GetSysColor(COLOR_BTNSHADOW),
             bk = GetSysColor(COLOR_WINDOWFRAME);
    HPEN ph = CreatePen(PS_SOLID, 1, hi), ps = CreatePen(PS_SOLID, 1, sh), pk = CreatePen(PS_SOLID, 1, bk);
    HPEN o;
    int th;
    tab_rect(h, p, i, &r);
    if (sel) {
        r.left -= 2;
        r.right += 2;
        r.top -= 2;
    }
    in = r;
    in.left++;
    in.top++;
    in.right -= 2;
    in.bottom = sel ? bt + 1 : bt;
    cc_fill(dc, &in, COLOR_BTNFACE);
    o = (HPEN)SelectObject(dc, ph);
    MoveToEx(dc, r.left, bt - (sel ? 0 : 1), NULL);
    LineTo(dc, r.left, r.top + 1);
    SetPixel(dc, r.left + 1, r.top + 1, hi);
    MoveToEx(dc, r.left + 2, r.top, NULL);
    LineTo(dc, r.right - 2, r.top);
    SelectObject(dc, ps);
    MoveToEx(dc, r.right - 2, r.top + 2, NULL);
    LineTo(dc, r.right - 2, bt + (sel ? 1 : 0));
    SelectObject(dc, pk);
    SetPixel(dc, r.right - 2, r.top + 1, bk);
    MoveToEx(dc, r.right - 1, r.top + 2, NULL);
    LineTo(dc, r.right - 1, bt + (sel ? 1 : 0));
    SelectObject(dc, o);
    DeleteObject(ph);
    DeleteObject(ps);
    DeleteObject(pk);
    if (p->items[i].text) {
        text_h(h, p, &th);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
        tab_rect(h, p, i, &t);
        TextOutA(dc, t.left + p->padx, t.top + (t.bottom - t.top - th + 1) / 2 - (sel ? 2 : 0),
                 p->items[i].text, lstrlenA(p->items[i].text));
    }
}

static void tc_paint(HWND h, TC *p)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    HFONT o = (HFONT)SelectObject(dc, tc_font(p));
    RECT c, b;
    int i, bt = body_top(h, p);
    GetClientRect(h, &c);
    b = c;
    b.top = bt;
    cc_fill(dc, &c, COLOR_BTNFACE);
    cc_edge_item(dc, &b);
    for (i = 0; i < p->n; i++)
        if (i != p->sel)
            draw_tab(h, dc, p, i, 0, bt);
    if (p->sel >= 0 && p->sel < p->n)
        draw_tab(h, dc, p, p->sel, 1, bt);
    SelectObject(dc, o);
    EndPaint(h, &ps);
}

static int hit(HWND h, TC *p, POINT pt)
{
    RECT r;
    int i;
    for (i = 0; i < p->n; i++) {
        tab_rect(h, p, i, &r);
        if (i == p->sel)
            InflateRect(&r, 2, 0), r.top -= 2;
        if (PtInRect(&r, pt))
            return i;
    }
    return -1;
}

static void select_tab(HWND h, TC *p, int i)
{
    NMHDR nm;
    if (i < 0 || i >= p->n || i == p->sel)
        return;
    if (cc_notify(h, TCN_SELCHANGING, &nm))
        return;
    p->sel = i;
    InvalidateRect(h, NULL, FALSE);
    cc_notify(h, TCN_SELCHANGE, &nm);
}

static void copy_in(TI *t, const TCITEMA *in)
{
    t->mask |= in->mask;
    if (in->mask & TCIF_TEXT) {
        cc_free(t->text);
        t->text = cc_strdup(in->pszText);
    }
    if (in->mask & TCIF_IMAGE)
        t->image = in->iImage;
    if (in->mask & TCIF_PARAM)
        t->lparam = in->lParam;
}

LRESULT CALLBACK tab_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    TC *p = CC_DATA(h, TC);
    int i;
    switch (m) {
    case WM_NCCREATE:
        p = (TC *)cc_alloc(sizeof *p);
        if (!p)
            return FALSE;
        p->sel = -1;
        p->padx = 6;
        p->pady = 3;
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
        tc_paint(h, p);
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
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_LBUTTONDOWN: {
        POINT pt;
        pt.x = (short)LOWORD(l);
        pt.y = (short)HIWORD(l);
        if ((i = hit(h, p, pt)) >= 0) {
            if (!(GetWindowLongA(h, GWL_STYLE) & TCS_FOCUSNEVER))
                SetFocus(h);
            select_tab(h, p, i);
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (w == VK_LEFT && p->sel > 0)
            select_tab(h, p, p->sel - 1);
        else if (w == VK_RIGHT && p->sel < p->n - 1)
            select_tab(h, p, p->sel + 1);
        return 0;
    case TCM_GETITEMCOUNT:
        return p->n;
    case TCM_INSERTITEMA: {
        TI *n;
        int at = (int)w;
        const TCITEMA *in = (const TCITEMA *)l;
        if (!in)
            return -1;
        if (at < 0 || at > p->n)
            at = p->n;
        n = (TI *)cc_alloc((p->n + 1) * sizeof *n);
        if (!n)
            return -1;
        for (i = 0; i < at; i++)
            n[i] = p->items[i];
        for (i = at; i < p->n; i++)
            n[i + 1] = p->items[i];
        ZeroMemory(&n[at], sizeof n[at]);
        n[at].image = -1;
        copy_in(&n[at], in);
        cc_free(p->items);
        p->items = n;
        p->n++;
        if (p->sel < 0)
            p->sel = 0;
        else if (at <= p->sel && p->n > 1)
            p->sel++;
        InvalidateRect(h, NULL, FALSE);
        return at;
    }
    case TCM_SETITEMA:
        if ((int)w < 0 || (int)w >= p->n || !l)
            return FALSE;
        copy_in(&p->items[w], (const TCITEMA *)l);
        InvalidateRect(h, NULL, FALSE);
        return TRUE;
    case TCM_GETITEMA: {
        TCITEMA *out = (TCITEMA *)l;
        if ((int)w < 0 || (int)w >= p->n || !out)
            return FALSE;
        if ((out->mask & TCIF_TEXT) && out->pszText && out->cchTextMax > 0)
            lstrcpynA(out->pszText, p->items[w].text ? p->items[w].text : "", out->cchTextMax);
        if (out->mask & TCIF_IMAGE)
            out->iImage = p->items[w].image;
        if (out->mask & TCIF_PARAM)
            out->lParam = p->items[w].lparam;
        return TRUE;
    }
    case TCM_DELETEITEM:
        if ((int)w < 0 || (int)w >= p->n)
            return FALSE;
        cc_free(p->items[w].text);
        for (i = (int)w; i < p->n - 1; i++)
            p->items[i] = p->items[i + 1];
        p->n--;
        if (p->sel >= p->n)
            p->sel = p->n - 1;
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case TCM_DELETEALLITEMS:
        for (i = 0; i < p->n; i++)
            cc_free(p->items[i].text);
        p->n = 0;
        p->sel = -1;
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case TCM_GETCURSEL:
        return p->sel;
    case TCM_SETCURSEL: {
        int o = p->sel;
        if ((int)w < 0 || (int)w >= p->n)
            return -1;
        p->sel = (int)w;
        InvalidateRect(h, NULL, FALSE);
        return o;
    }
    case TCM_GETCURFOCUS:
        return p->sel;
    case TCM_SETCURFOCUS:
        select_tab(h, p, (int)w);
        return 0;
    case TCM_GETITEMRECT:
        if ((int)w < 0 || (int)w >= p->n || !l)
            return FALSE;
        tab_rect(h, p, (int)w, (RECT *)l);
        return TRUE;
    case TCM_GETROWCOUNT:
        return 1;
    case TCM_SETITEMSIZE: {
        int th, ow = p->fixw, oh = text_h(h, p, &th);
        p->fixw = (short)LOWORD(l);
        p->fixh = (short)HIWORD(l);
        InvalidateRect(h, NULL, TRUE);
        return MAKELONG(ow, oh);
    }
    case TCM_SETPADDING:
        p->padx = (short)LOWORD(l);
        p->pady = (short)HIWORD(l);
        return 0;
    case TCM_SETIMAGELIST: {
        HIMAGELIST o = p->il;
        p->il = (HIMAGELIST)l;
        return (LRESULT)o;
    }
    case TCM_GETIMAGELIST:
        return (LRESULT)p->il;
    case TCM_ADJUSTRECT: {
        RECT *r = (RECT *)l;
        int bt = body_top(h, p);
        if (!r)
            return 0;
        if (w) {                        /* (a display area: the window's) */
            r->top -= bt;
            InflateRect(r, 2, 2);
        } else {
            r->top += bt;
            InflateRect(r, -2, -2);
        }
        return 0;
    }
    case TCM_HITTEST: {
        TCHITTESTINFO *ht = (TCHITTESTINFO *)l;
        if (!ht)
            return -1;
        i = hit(h, p, ht->pt);
        ht->flags = i >= 0 ? TCHT_ONITEM : TCHT_NOWHERE;
        return i;
    }
    }
    return DefWindowProcA(h, m, w, l);
}
