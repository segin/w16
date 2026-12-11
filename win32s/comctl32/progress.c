/*
 * progress.c - w16's COMCTL32: the progress bar (msctls_progress32).
 * Drawn as 3.1's Win32s draws it (W32CC): no border, one pixel of the
 * button face around the inside, blocks in the highlight colour two
 * thirds of the inside's height wide with two pixels between them, every
 * block that starts inside the filled width drawn (40 of 100 on a 298
 * pixel inside: 9 blocks of 12). Range 0 to 100 and a step of 10 at the
 * start; PBM_SETPOS answers the position before (W32CC: 0).
 */
#include "cci.h"

typedef struct {
    int lo, hi, pos, step;
} PB;

static void pb_paint(HWND h, PB *p)
{
    PAINTSTRUCT ps;
    RECT r, in, b;
    HDC dc = BeginPaint(h, &ps);
    HBRUSH hb = CreateSolidBrush(GetSysColor(COLOR_HIGHLIGHT));
    int w, fill, bw, x;
    GetClientRect(h, &r);
    cc_fill(dc, &r, COLOR_BTNFACE);
    in = r;
    InflateRect(&in, -1, -1);
    w = in.right - in.left;
    fill = p->hi > p->lo ? MulDiv(w, p->pos - p->lo, p->hi - p->lo) : 0;
    bw = (in.bottom - in.top) * 2 / 3;
    if (bw < 1)
        bw = 1;
    for (x = in.left; x < in.left + fill; x += bw + 2) {
        b.left = x;
        b.right = x + bw < in.right ? x + bw : in.right;
        b.top = in.top;
        b.bottom = in.bottom;
        FillRect(dc, &b, hb);
    }
    DeleteObject(hb);
    EndPaint(h, &ps);
}

static int clamp(PB *p, int v)
{
    return v < p->lo ? p->lo : v > p->hi ? p->hi : v;
}

static int set_pos(HWND h, PB *p, int v)
{
    int old = p->pos;
    p->pos = clamp(p, v);
    if (p->pos != old)
        InvalidateRect(h, NULL, FALSE);
    return old;
}

LRESULT CALLBACK progress_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    PB *p = CC_DATA(h, PB);
    switch (m) {
    case WM_NCCREATE:
        p = (PB *)cc_alloc(sizeof *p);
        if (!p)
            return FALSE;
        p->hi = 100;
        p->step = 10;
        CC_SETDATA(h, p);
        break;
    case WM_NCDESTROY:
        cc_free(p);
        CC_SETDATA(h, 0);
        break;
    case WM_PAINT:
        if (p) {
            pb_paint(h, p);
            return 0;
        }
        break;
    case PBM_SETRANGE: {
        LRESULT old = MAKELONG(p->lo, p->hi);
        p->lo = (short)LOWORD(l);
        p->hi = (short)HIWORD(l);
        p->pos = clamp(p, p->pos);
        InvalidateRect(h, NULL, FALSE);
        return old;
    }
    case PBM_SETPOS:
        return set_pos(h, p, (int)(short)w);
    case PBM_DELTAPOS:
        return set_pos(h, p, p->pos + (int)(short)w);
    case PBM_SETSTEP: {
        int old = p->step;
        p->step = (int)(short)w;
        return old;
    }
    case PBM_STEPIT: {
        int v = p->pos + p->step;
        if (v > p->hi)                  /* (past the end it starts again) */
            v = p->lo + (v - p->hi);
        return set_pos(h, p, v);
    }
    }
    return DefWindowProcA(h, m, w, l);
}
