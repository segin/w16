/**
 * @file canvas.c
 * @brief w16 Paintbrush: the canvas (pbPaint): the picture scrolled in
 *        its window, and the drawing tools.
 *
 * Freehand tools (brush, eraser, colour eraser, airbrush) draw into the
 * picture as the mouse moves. Shapes (line, boxes, rounded boxes,
 * ellipses) follow the mouse: each move puts the picture back from the
 * undo copy and draws the shape again; Shift makes a line horizontal,
 * vertical or diagonal, a box a square, an ellipse a circle. Polygons:
 * each click a corner, a double click (or a click on the first corner)
 * closes it. The paint roller fills the area of the colour under it. A
 * shape's outline is the foreground colour at the line width; a filled
 * shape is filled with the foreground and outlined with the background.
 * The left button draws in the foreground, the right one in the
 * background (the erasers: the other way round).
 * UNVERIFIED (not compared with 3.1's yet): the brush and eraser sizes for
 * each width, the airbrush's spread, the colour eraser's area.
 */
#include "pbrush.h"

static int ox, oy;                      /* the scroll position */
static int zoom = 1;                    /* 1, ZOOM (View > Zoom In) or 0 (Zoom Out: the whole picture) */
static BOOL choosing;                   /* Zoom In: the area being chosen */
static POINT zpos;                      /* ... the mouse's place then (client) */
#define ZOOM 8                          /* (UNVERIFIED 3.1's factor) */
static BOOL down;                       /* a button is held */
static BOOL right;                      /* ... the right one */
static POINT start, last;               /* where the drag began, the last point */
static POINT poly[256];                 /* the polygon's corners */
static int npoly;

/**
 * @brief Repaints part of the canvas: picture coordinates.
 */
static void show(int x0, int y0, int x1, int y1)
{
    RECT r;
    SetRect(&r, (x0 < x1 ? x0 : x1) - ox - 16, (y0 < y1 ? y0 : y1) - oy - 16,
            (x0 > x1 ? x0 : x1) - ox + 17, (y0 > y1 ? y0 : y1) - oy + 17);
    InvalidateRect(g_paint, &r, FALSE);
}

/**
 * @brief The scroll bars as the picture and the window's size make them.
 */
void canvas_scrollbars(void)
{
    RECT c;
    int mx, my;
    if (!g_paint)
        return;
    GetClientRect(g_paint, &c);
    mx = g_imgw - (zoom == ZOOM ? c.right / ZOOM : c.right);
    my = g_imgh - (zoom == ZOOM ? c.bottom / ZOOM : c.bottom);
    if (zoom == 0)
        mx = my = 0;
    if (mx < 0) mx = 0;
    if (my < 0) my = 0;
    if (ox > mx) ox = mx;
    if (oy > my) oy = my;
    /* at its own size, a picture that fits the window has no scroll bar
       that way (Windows 3.1, tests/scripts/pbrush/pbdepth.txt: 64 by 48
       pixels, pbPaint without WS_HSCROLL and WS_VSCROLL) */
    SetScrollRange(g_paint, SB_HORZ, 0, mx > 0 ? mx : zoom == 1 ? 0 : 1, FALSE);
    SetScrollRange(g_paint, SB_VERT, 0, my > 0 ? my : zoom == 1 ? 0 : 1, FALSE);
    SetScrollPos(g_paint, SB_HORZ, ox, TRUE);
    SetScrollPos(g_paint, SB_VERT, oy, TRUE);
}

/**
 * @brief Abandons a polygon or a shape being drawn (a tool change, a new
 *        picture).
 */
void canvas_cancel(void)
{
    cut_commit();
    text_commit();
    curve_cancel();
    if (npoly && g_canundo) {
        BitBlt(g_imgdc, 0, 0, g_imgw, g_imgh, g_undodc, 0, 0, SRCCOPY);
        InvalidateRect(g_paint, NULL, FALSE);
    }
    npoly = 0;
    down = FALSE;
    ReleaseCapture();
}

/**
 * @brief The drawing colour: the foreground, or the background for the
 *        right button.
 */
static COLORREF ink(void)
{
    return right ? pb_bg() : pb_fg();
}

/**
 * @brief A point moved for Shift: a line to the nearest of 0, 45 and 90
 *        degrees; a box or ellipse made square.
 * @param p the point (changed)
 */
static void constrain(POINT *p)
{
    int dx = p->x - start.x, dy = p->y - start.y;
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (!(GetKeyState(VK_SHIFT) & 0x8000))
        return;
    if (g_tool_cur == T_LINE) {
        if (ax > 2 * ay)
            p->y = start.y;
        else if (ay > 2 * ax)
            p->x = start.x;
        else {
            int d = ax < ay ? ax : ay;
            p->x = start.x + (dx < 0 ? -d : d);
            p->y = start.y + (dy < 0 ? -d : d);
        }
    } else {
        int d = ax < ay ? ax : ay;
        p->x = start.x + (dx < 0 ? -d : d);
        p->y = start.y + (dy < 0 ? -d : d);
    }
}

/**
 * @brief Draws the current shape from start to p into the picture.
 */
static void shape(POINT p)
{
    int t = g_tool_cur, w = pb_width();
    BOOL filled = t == T_FBOX || t == T_FRBOX || t == T_FELLIPSE;
    HPEN pen = CreatePen(PS_SOLID, w, filled ? (right ? pb_fg() : pb_bg()) : ink());
    HBRUSH br = filled ? CreateSolidBrush(ink()) : 0;
    HPEN op = SelectObject(g_imgdc, pen);
    HBRUSH ob = SelectObject(g_imgdc, br ? br : GetStockObject(NULL_BRUSH));
    int x0 = start.x < p.x ? start.x : p.x, x1 = start.x < p.x ? p.x : start.x;
    int y0 = start.y < p.y ? start.y : p.y, y1 = start.y < p.y ? p.y : start.y;
    switch (t) {
    case T_LINE:
        MoveTo(g_imgdc, start.x, start.y);
        LineTo(g_imgdc, p.x, p.y);
        SetPixel(g_imgdc, p.x, p.y, ink());
        break;
    case T_BOX:
    case T_FBOX:
        Rectangle(g_imgdc, x0, y0, x1 + 1, y1 + 1);
        break;
    case T_RBOX:
    case T_FRBOX:
        RoundRect(g_imgdc, x0, y0, x1 + 1, y1 + 1, 16, 16);
        break;
    case T_ELLIPSE:
    case T_FELLIPSE:
        Ellipse(g_imgdc, x0, y0, x1 + 1, y1 + 1);
        break;
    }
    SelectObject(g_imgdc, op);
    SelectObject(g_imgdc, ob);
    DeleteObject(pen);
    if (br)
        DeleteObject(br);
}

/**
 * @brief The polygon so far, with the line to p (put back from the undo
 *        copy first).
 * @param p     the mouse
 * @param close TRUE to close and (for the filled one) fill it
 */
static void polygon(POINT p, BOOL close)
{
    HPEN pen;
    HBRUSH br = 0;
    int i;
    BitBlt(g_imgdc, 0, 0, g_imgw, g_imgh, g_undodc, 0, 0, SRCCOPY);
    if (close && g_tool_cur == T_FPOLYGON) {
        pen = CreatePen(PS_SOLID, pb_width(), pb_bg());
        br = CreateSolidBrush(pb_fg());
    } else
        pen = CreatePen(PS_SOLID, pb_width(), pb_fg());
    SelectObject(g_imgdc, pen);
    SelectObject(g_imgdc, br ? br : GetStockObject(NULL_BRUSH));
    if (close)
        Polygon(g_imgdc, poly, npoly);
    else {
        MoveTo(g_imgdc, poly[0].x, poly[0].y);
        for (i = 1; i < npoly; i++)
            LineTo(g_imgdc, poly[i].x, poly[i].y);
        LineTo(g_imgdc, p.x, p.y);
    }
    SelectObject(g_imgdc, GetStockObject(BLACK_PEN));
    SelectObject(g_imgdc, GetStockObject(NULL_BRUSH));
    DeleteObject(pen);
    if (br)
        DeleteObject(br);
    InvalidateRect(g_paint, NULL, FALSE);
}

/**
 * @brief The brush's shape at a point (Options > Brush Shapes: square,
 *        circle, horizontal bar, vertical bar, slash, backslash).
 */
static void dab(POINT p, COLORREF c)
{
    int s = pb_width() * 2, h = s / 2;
    HBRUSH b = CreateSolidBrush(c);
    HPEN pen = CreatePen(PS_SOLID, 1, c);
    HBRUSH ob = SelectObject(g_imgdc, b);
    HPEN op = SelectObject(g_imgdc, pen);
    switch (g_brush_shape) {
    case 1: Ellipse(g_imgdc, p.x - h, p.y - h, p.x + h + 1, p.y + h + 1); break;
    case 2: Rectangle(g_imgdc, p.x - h, p.y, p.x + h + 1, p.y + 1 + s / 8); break;
    case 3: Rectangle(g_imgdc, p.x, p.y - h, p.x + 1 + s / 8, p.y + h + 1); break;
    case 4: MoveTo(g_imgdc, p.x - h, p.y + h); LineTo(g_imgdc, p.x + h + 1, p.y - h - 1); break;
    case 5: MoveTo(g_imgdc, p.x - h, p.y - h); LineTo(g_imgdc, p.x + h + 1, p.y + h + 1); break;
    default: Rectangle(g_imgdc, p.x - h, p.y - h, p.x + h + 1, p.y + h + 1); break;
    }
    SelectObject(g_imgdc, ob);
    SelectObject(g_imgdc, op);
    DeleteObject(b);
    DeleteObject(pen);
}

/**
 * @brief The eraser at a point: a square of the background (the right
 *        button: the foreground).
 */
static void erase(POINT p)
{
    int h = pb_width() * 2 + 2;
    RECT r;
    HBRUSH b = CreateSolidBrush(right ? pb_fg() : pb_bg());
    SetRect(&r, p.x - h, p.y - h, p.x + h, p.y + h);
    FillRect(g_imgdc, &r, b);
    DeleteObject(b);
}

/**
 * @brief The colour eraser at a point: the foreground colour's pixels in
 *        its square become the background.
 */
static void color_erase(POINT p)
{
    int h = pb_width() * 2 + 2, x, y;
    COLORREF f = GetNearestColor(g_imgdc, pb_fg()), b = pb_bg();
    for (y = p.y - h; y < p.y + h; y++)
        for (x = p.x - h; x < p.x + h; x++)
            if (x >= 0 && y >= 0 && x < g_imgw && y < g_imgh && GetPixel(g_imgdc, x, y) == f)
                SetPixel(g_imgdc, x, y, b);
}

static WORD seed = 12345;

/**
 * @brief A pseudo-random number, 0 to 32767 (no C library here).
 */
static int rnd(void)
{
    seed = seed * 25173u + 13849u;
    return seed & 0x7FFF;
}

/**
 * @brief A puff of the airbrush around a point.
 */
static void spray(POINT p)
{
    int r = pb_width() * 3 + 4, i;
    COLORREF c = ink();
    for (i = 0; i < 12; i++) {
        int dx = (int)(((long)rnd() * (2 * r + 1)) / 32768L) - r;
        int dy = (int)(((long)rnd() * (2 * r + 1)) / 32768L) - r;
        if (dx * dx + dy * dy <= r * r)
            SetPixel(g_imgdc, p.x + dx, p.y + dy, c);
    }
}

/**
 * @brief Draws the freehand tools along a segment, a point at a time.
 */
static void stroke(POINT a, POINT b)
{
    int dx = b.x - a.x, dy = b.y - a.y, n = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx)
                                                                                      : (dy < 0 ? -dy : dy);
    int i;
    if (!n)
        n = 1;
    for (i = 0; i <= n; i++) {
        POINT p;
        p.x = a.x + (int)((long)dx * i / n);
        p.y = a.y + (int)((long)dy * i / n);
        switch (g_tool_cur) {
        case T_BRUSH: dab(p, ink()); break;
        case T_ERASER: erase(p); break;
        case T_COLORERASER: color_erase(p); break;
        }
    }
    show(a.x, a.y, b.x, b.y);
}

/**
 * @brief The canvas zoomed: in (each pixel a block, a grid between them,
 *        the area at its size in a frame at the top left) or out (the
 *        whole picture shrunk to the window).
 */
static void canvas_paint_zoomed(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT c;
    int x, y, w, ht;
    GetClientRect(h, &c);
    FillRect(dc, &c, GetStockObject(GRAY_BRUSH));
    if (zoom == 0) {
        /* the picture's proportions kept */
        long sx = (long)c.right * 1000 / g_imgw, sy = (long)c.bottom * 1000 / g_imgh, s = sx < sy ? sx : sy;
        SetStretchBltMode(dc, BLACKONWHITE);    /* (thin lines kept) */
        StretchBlt(dc, 0, 0, (int)(g_imgw * s / 1000), (int)(g_imgh * s / 1000), g_imgdc, 0, 0, g_imgw,
                   g_imgh, SRCCOPY);
        EndPaint(h, &ps);
        return;
    }
    w = c.right / ZOOM;
    ht = c.bottom / ZOOM;
    if (ox + w > g_imgw) w = g_imgw - ox;
    if (oy + ht > g_imgh) ht = g_imgh - oy;
    StretchBlt(dc, 0, 0, w * ZOOM, ht * ZOOM, g_imgdc, ox, oy, w, ht, SRCCOPY);
    for (x = 0; x <= w; x++) {
        RECT r;
        SetRect(&r, x * ZOOM, 0, x * ZOOM + 1, ht * ZOOM);
        FillRect(dc, &r, GetStockObject(GRAY_BRUSH));
    }
    for (y = 0; y <= ht; y++) {
        RECT r;
        SetRect(&r, 0, y * ZOOM, w * ZOOM, y * ZOOM + 1);
        FillRect(dc, &r, GetStockObject(GRAY_BRUSH));
    }
    /* the area at its own size, framed, at the top left */
    BitBlt(dc, 4, 4, w, ht, g_imgdc, ox, oy, SRCCOPY);
    {
        RECT r;
        SetRect(&r, 3, 3, w + 5, ht + 5);
        FrameRect(dc, &r, GetStockObject(BLACK_BRUSH));
    }
    EndPaint(h, &ps);
}

/**
 * @brief View > Zoom In: choose the area (from the normal view), or back
 *        from Zoom Out.
 */
void canvas_zoom_in(void)
{
    if (zoom == 0) {
        zoom = 1;
        canvas_scrollbars();
    } else if (zoom == 1) {
        canvas_cancel();
        choosing = TRUE;
    }
    InvalidateRect(g_paint, NULL, FALSE);
}

/**
 * @brief View > Zoom Out: back from Zoom In, or the whole picture.
 */
void canvas_zoom_out(void)
{
    choosing = FALSE;
    if (zoom == ZOOM)
        zoom = 1;
    else if (zoom == 1) {
        canvas_cancel();
        zoom = 0;
    }
    canvas_scrollbars();
    InvalidateRect(g_paint, NULL, FALSE);
}

/**
 * @brief The canvas's procedure (pbPaint).
 */
LRESULT CALLBACK _export paint_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    POINT p;
    if (zoom == ZOOM) {
        p.x = (short)LOWORD(l) / ZOOM + ox;
        p.y = (short)HIWORD(l) / ZOOM + oy;
    } else {
        p.x = (short)LOWORD(l) + ox;
        p.y = (short)HIWORD(l) + oy;
    }
    if (m == WM_PAINT && zoom != 1) {
        canvas_paint_zoomed(h);
        return 0;
    }
    if (choosing && m != WM_PAINT && m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) {
        /* Zoom In: the area follows the mouse; a click there zooms in */
        RECT c;
        GetClientRect(h, &c);
        zpos.x = (short)LOWORD(l);
        zpos.y = (short)HIWORD(l);
        if (m == WM_LBUTTONDOWN) {
            choosing = FALSE;
            zoom = ZOOM;
            ox += zpos.x - c.right / ZOOM / 2;
            oy += zpos.y - c.bottom / ZOOM / 2;
            if (ox < 0) ox = 0;
            if (oy < 0) oy = 0;
            canvas_scrollbars();
        }
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    if (zoom == ZOOM && (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN ||
                         (m == WM_MOUSEMOVE && (w & (MK_LBUTTON | MK_RBUTTON))))) {
        /* fat bits: one pixel at a time, the foreground (left) or the
           background (right) */
        if (m != WM_MOUSEMOVE)
            pb_undo_save();
        if (p.x >= 0 && p.y >= 0 && p.x < g_imgw && p.y < g_imgh)
            SetPixel(g_imgdc, p.x, p.y, (m == WM_RBUTTONDOWN || (w & MK_RBUTTON)) ? pb_bg() : pb_fg());
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    if (zoom == 0 && m >= WM_MOUSEFIRST && m <= WM_MOUSELAST && m != WM_MOUSEMOVE)
        return 0;                       /* (Zoom Out: a view only) */
    if (m == WM_MOUSEMOVE)
        view_cursorpos(p.x, p.y);
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT c;
        GetClientRect(h, &c);
        BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left,
               ps.rcPaint.bottom - ps.rcPaint.top, g_imgdc, ps.rcPaint.left + ox, ps.rcPaint.top + oy, SRCCOPY);
        /* past the picture: the window colour (white on Windows 3.1,
           pbdepth.txt; UNVERIFIED that it follows COLOR_WINDOW) */
        if (g_imgw - ox < c.right || g_imgh - oy < c.bottom) {
            HBRUSH bg = CreateSolidBrush(GetSysColor(COLOR_WINDOW));
            RECT r;
            if (g_imgw - ox < c.right) {
                SetRect(&r, g_imgw - ox, 0, c.right, c.bottom);
                FillRect(dc, &r, bg);
            }
            if (g_imgh - oy < c.bottom) {
                SetRect(&r, 0, g_imgh - oy, c.right, c.bottom);
                FillRect(dc, &r, bg);
            }
            DeleteObject(bg);
        }
        cut_paint(dc, ox, oy);
        if (choosing) {
            /* the area Zoom In would show, around the mouse */
            RECT z;
            SetRect(&z, zpos.x - c.right / ZOOM / 2, zpos.y - c.bottom / ZOOM / 2,
                    zpos.x + c.right / ZOOM / 2, zpos.y + c.bottom / ZOOM / 2);
            FrameRect(dc, &z, GetStockObject(BLACK_BRUSH));
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
        canvas_scrollbars();
        return 0;
    case WM_HSCROLL:
    case WM_VSCROLL: {
        int *o = m == WM_HSCROLL ? &ox : &oy, lo, hi, n = *o;
        RECT c;
        GetClientRect(h, &c);
        GetScrollRange(h, m == WM_HSCROLL ? SB_HORZ : SB_VERT, &lo, &hi);
        switch (w) {
        case SB_LINEUP: n -= 8; break;
        case SB_LINEDOWN: n += 8; break;
        case SB_PAGEUP: n -= (m == WM_HSCROLL ? c.right : c.bottom); break;
        case SB_PAGEDOWN: n += (m == WM_HSCROLL ? c.right : c.bottom); break;
        case SB_THUMBPOSITION: n = LOWORD(l); break;
        default: return 0;
        }
        if (n < 0) n = 0;
        if (n > hi) n = hi;
        if (n != *o) {
            *o = n;
            SetScrollPos(h, m == WM_HSCROLL ? SB_HORZ : SB_VERT, n, TRUE);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
        if ((g_tool_cur == T_PICK || g_tool_cur == T_SCISSORS) &&
            cut_mouse(m, p, m == WM_RBUTTONDOWN)) {
            SetCapture(h);
            return 0;
        }
        if (p.x >= g_imgw || p.y >= g_imgh)
            return 0;
        right = m == WM_RBUTTONDOWN;
        if (g_tool_cur == T_POLYGON || g_tool_cur == T_FPOLYGON) {
            if (!npoly) {
                pb_undo_save();
                poly[npoly++] = p;
            } else if (npoly < 255) {
                int dx = p.x - poly[0].x, dy = p.y - poly[0].y;
                if (npoly > 2 && dx * dx + dy * dy <= 16) {
                    polygon(p, TRUE);
                    npoly = 0;
                    return 0;
                }
                poly[npoly++] = p;
            }
            polygon(p, FALSE);
            return 0;
        }
        if (g_tool_cur == T_ROLLER) {
            HBRUSH b = CreateSolidBrush(ink()), ob;
            pb_undo_save();
            ob = SelectObject(g_imgdc, b);
            ExtFloodFill(g_imgdc, p.x, p.y, GetPixel(g_imgdc, p.x, p.y), FLOODFILLSURFACE);
            SelectObject(g_imgdc, ob);
            DeleteObject(b);
            InvalidateRect(h, NULL, FALSE);
            return 0;
        }
        if (g_tool_cur == T_TEXT) {
            text_click(p);
            return 0;
        }
        if (g_tool_cur == T_CURVE) {
            curve_mouse(m, p, TRUE);
            SetCapture(h);
            down = TRUE;
            return 0;
        }
        pb_undo_save();
        SetCapture(h);
        down = TRUE;
        start = last = p;
        if (g_tool_cur == T_AIRBRUSH) {
            spray(p);
            show(p.x, p.y, p.x, p.y);
            SetTimer(h, 1, 50, 0);
        } else if (g_tool_cur == T_BRUSH || g_tool_cur == T_ERASER || g_tool_cur == T_COLORERASER)
            stroke(p, p);
        return 0;
    case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDBLCLK:
        if ((g_tool_cur == T_POLYGON || g_tool_cur == T_FPOLYGON) && npoly > 2) {
            polygon(p, TRUE);
            npoly = 0;
        }
        return 0;
    case WM_TIMER:
        if (down) {
            spray(last);
            show(last.x, last.y, last.x, last.y);
        }
        return 0;
    case WM_MOUSEMOVE:
        if ((g_tool_cur == T_PICK || g_tool_cur == T_SCISSORS) && cut_mouse(m, p, FALSE))
            return 0;
        if ((g_tool_cur == T_POLYGON || g_tool_cur == T_FPOLYGON) && npoly) {
            polygon(p, FALSE);
            return 0;
        }
        if (!down)
            return 0;
        if (g_tool_cur == T_CURVE) {
            curve_mouse(m, p, TRUE);
            return 0;
        }
        switch (g_tool_cur) {
        case T_BRUSH:
        case T_ERASER:
        case T_COLORERASER:
            stroke(last, p);
            break;
        case T_AIRBRUSH:
            spray(p);
            show(p.x, p.y, p.x, p.y);
            break;
        default:
            constrain(&p);
            BitBlt(g_imgdc, 0, 0, g_imgw, g_imgh, g_undodc, 0, 0, SRCCOPY);
            shape(p);
            InvalidateRect(h, NULL, FALSE);
            break;
        }
        last = p;
        return 0;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
        if ((g_tool_cur == T_PICK || g_tool_cur == T_SCISSORS) && cut_mouse(m, p, m == WM_RBUTTONUP)) {
            ReleaseCapture();
            return 0;
        }
        if (!down)
            return 0;
        down = FALSE;
        ReleaseCapture();
        KillTimer(h, 1);
        if (g_tool_cur == T_CURVE)
            curve_mouse(m, p, FALSE);
        return 0;
    case WM_CHAR:
        text_char(w);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

/**
 * @brief Registers pbPaint (double clicks for the polygons; the cross
 *        cursor).
 */
BOOL canvas_register(HINSTANCE inst)
{
    WNDCLASS wc;
    pb_zero(&wc, sizeof wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = paint_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(0, IDC_CROSS);
    wc.hbrBackground = 0;
    wc.lpszClassName = "pbPaint";
    return RegisterClass(&wc);
}
