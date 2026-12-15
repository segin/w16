/**
 * @file tools.c
 * @brief w16 Paintbrush: the toolbox (pbTool), the line widths (pbSize)
 *        and the palette (pbColor).
 *
 * pbTool: two columns of nine cells (3.1's grid, PB1: 57 by 278), the
 * chosen tool's cell shown inverted; the pictures are w16's own, drawn
 * here. pbSize: the eight widths as lines, an arrow at the chosen one.
 * pbColor: at the left the background colour with the foreground colour
 * inside it; then the 28 colours in two rows; the left button picks the
 * foreground, the right the background.
 */
#include "pbrush.h"

#define TOOL_W 28
#define TOOL_H 31

/* ---- the toolbox ---- */

/**
 * @brief Draws a tool's picture (w16's own) in a cell.
 * @param dc the DC
 * @param t  the tool
 * @param x  the cell's left
 * @param y  its top
 */
static void tool_picture(HDC dc, int t, int x, int y)
{
    HPEN pen = CreatePen(PS_SOLID, 1, RGB(0, 0, 0)), op = SelectObject(dc, pen);
    HBRUSH fill = CreateSolidBrush(RGB(0, 128, 128)), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    int cx = x + TOOL_W / 2, cy = y + TOOL_H / 2, i;
    switch (t) {
    case T_SCISSORS:
    case T_PICK: {
        /* a dashed frame; the scissors' a free outline inside it */
        HPEN dash = CreatePen(PS_DOT, 1, RGB(0, 0, 0));
        SelectObject(dc, dash);
        if (t == T_PICK)
            Rectangle(dc, x + 6, y + 7, x + 22, y + 24);
        else {
            MoveTo(dc, x + 7, y + 20);
            LineTo(dc, x + 10, y + 8);
            LineTo(dc, x + 20, y + 11);
            LineTo(dc, x + 17, y + 23);
            LineTo(dc, x + 7, y + 20);
        }
        SelectObject(dc, pen);
        DeleteObject(dash);
        break;
    }
    case T_AIRBRUSH:
        Rectangle(dc, x + 6, y + 13, x + 12, y + 25);
        for (i = 0; i < 9; i++)
            SetPixel(dc, x + 15 + (i * 5) % 8, y + 6 + (i * 3) % 8, RGB(0, 0, 0));
        break;
    case T_TEXT: {
        SetBkMode(dc, TRANSPARENT);
        TextOut(dc, x + 4, y + 8, "Ab", 2);
        break;
    }
    case T_COLORERASER:
    case T_ERASER: {
        HBRUSH r = CreateSolidBrush(t == T_COLORERASER ? RGB(255, 0, 0) : RGB(255, 255, 255));
        SelectObject(dc, r);
        Rectangle(dc, x + 6, y + 9, x + 22, y + 22);
        SelectObject(dc, ob);
        DeleteObject(r);
        if (t == T_COLORERASER) {
            MoveTo(dc, x + 6, y + 15);
            LineTo(dc, x + 22, y + 15);
        }
        break;
    }
    case T_ROLLER:
        Rectangle(dc, x + 5, y + 7, x + 21, y + 13);
        MoveTo(dc, x + 13, y + 13);
        LineTo(dc, x + 13, y + 24);
        SelectObject(dc, fill);
        Rectangle(dc, x + 4, y + 23, x + 24, y + 26);
        break;
    case T_BRUSH:
        MoveTo(dc, x + 20, y + 5);
        LineTo(dc, x + 11, y + 17);
        SelectObject(dc, fill);
        Ellipse(dc, x + 6, y + 16, x + 14, y + 25);
        break;
    case T_CURVE:
        Arc(dc, x + 5, y + 6, x + 23, y + 26, x + 23, y + 16, x + 5, y + 16);
        break;
    case T_LINE:
        MoveTo(dc, x + 6, y + 24);
        LineTo(dc, x + 22, y + 7);
        break;
    case T_FBOX:
    case T_FRBOX:
    case T_FELLIPSE:
    case T_FPOLYGON:
        SelectObject(dc, fill);
        /* fall through */
    default:
        if (t == T_BOX || t == T_FBOX)
            Rectangle(dc, x + 6, y + 8, x + 22, y + 23);
        else if (t == T_RBOX || t == T_FRBOX)
            RoundRect(dc, x + 6, y + 8, x + 22, y + 23, 6, 6);
        else if (t == T_ELLIPSE || t == T_FELLIPSE)
            Ellipse(dc, x + 5, y + 7, x + 23, y + 24);
        else if (t == T_POLYGON || t == T_FPOLYGON) {
            POINT p[4];
            p[0].x = x + 6; p[0].y = y + 7;
            p[1].x = x + 22; p[1].y = y + 13;
            p[2].x = x + 18; p[2].y = y + 24;
            p[3].x = x + 7; p[3].y = y + 20;
            Polygon(dc, p, 4);
        }
        break;
    }
    (void)cx, (void)cy;
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(pen);
    DeleteObject(fill);
}

/**
 * @brief The toolbox's procedure (pbTool).
 */
LRESULT CALLBACK _export tool_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        int t;
        for (t = 0; t < T_COUNT; t++) {
            int x = (t % 2) * (TOOL_W + 1), y = (t / 2) * TOOL_H;
            RECT r;
            SetRect(&r, x, y, x + TOOL_W, y + TOOL_H - 1);
            FillRect(dc, &r, GetStockObject(WHITE_BRUSH));
            FrameRect(dc, &r, GetStockObject(BLACK_BRUSH));
            tool_picture(dc, t, x, y);
            if (t == g_tool_cur) {
                InflateRect(&r, -1, -1);
                InvertRect(dc, &r);
            }
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int c = LOWORD(l) / (TOOL_W + 1), r = HIWORD(l) / TOOL_H;
        if (c < 2 && r < T_COUNT / 2) {
            canvas_cancel();
            g_tool_cur = r * 2 + c;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    }
    return DefWindowProc(h, m, w, l);
}

/* ---- the line widths ---- */

/**
 * @brief The line widths' procedure (pbSize).
 */
LRESULT CALLBACK _export size_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    RECT c;
    GetClientRect(h, &c);
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        int i, rowh = c.bottom / NSIZES;
        for (i = 0; i < NSIZES; i++) {
            RECT r;
            int y = i * rowh + rowh / 2, t = i + 1;
            SetRect(&r, 16, y - t / 2, c.right - 6, y - t / 2 + t);
            FillRect(dc, &r, GetStockObject(BLACK_BRUSH));
            if (i == g_size_cur) {
                /* the arrow (w16's): a small triangle at the left */
                POINT p[3];
                HBRUSH b = CreateSolidBrush(RGB(0, 128, 128)), ob = SelectObject(dc, b);
                p[0].x = 3; p[0].y = y - 3;
                p[1].x = 10; p[1].y = y;
                p[2].x = 3; p[2].y = y + 3;
                Polygon(dc, p, 3);
                SelectObject(dc, ob);
                DeleteObject(b);
            }
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        int i = HIWORD(l) / (c.bottom / NSIZES);
        if (i >= 0 && i < NSIZES) {
            g_size_cur = i;
            InvalidateRect(h, NULL, TRUE);
        }
        return 0;
    }
    }
    return DefWindowProc(h, m, w, l);
}

/* ---- the palette ---- */

#define SWATCH_W 66

/**
 * @brief A palette cell's rectangle.
 * @param c     the client
 * @param i     the colour
 * @param r     receives it
 */
static void cell(const RECT *c, int i, RECT *r)
{
    int cw = (c->right - SWATCH_W) / (NCOLORS / 2), ch = c->bottom / 2;
    int col = i / 2, row = i % 2;
    SetRect(r, SWATCH_W + col * cw, row * ch, SWATCH_W + (col + 1) * cw, (row + 1) * ch);
}

/**
 * @brief The palette's procedure (pbColor).
 */
LRESULT CALLBACK _export color_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    RECT c;
    GetClientRect(h, &c);
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        HBRUSH b;
        RECT r;
        int i;
        /* the swatch: the background, the foreground inside it */
        SetRect(&r, 0, 0, SWATCH_W, c.bottom);
        b = CreateSolidBrush(pb_bg());
        FillRect(dc, &r, b);
        DeleteObject(b);
        FrameRect(dc, &r, GetStockObject(BLACK_BRUSH));
        SetRect(&r, 18, 9, SWATCH_W - 18, c.bottom - 9);
        b = CreateSolidBrush(pb_fg());
        FillRect(dc, &r, b);
        DeleteObject(b);
        for (i = 0; i < NCOLORS; i++) {
            cell(&c, i, &r);
            b = CreateSolidBrush(g_colors[i]);
            FillRect(dc, &r, b);
            DeleteObject(b);
            FrameRect(dc, &r, GetStockObject(BLACK_BRUSH));
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN: {
        POINT p;
        RECT r;
        int i;
        p.x = LOWORD(l);
        p.y = HIWORD(l);
        for (i = 0; i < NCOLORS; i++) {
            cell(&c, i, &r);
            if (PtInRect(&r, p)) {
                if (m == WM_LBUTTONDOWN)
                    g_fg = i;
                else
                    g_bg = i;
                SetRect(&r, 0, 0, SWATCH_W, c.bottom);
                InvalidateRect(h, &r, FALSE);
                break;
            }
        }
        return 0;
    }
    }
    return DefWindowProc(h, m, w, l);
}

/**
 * @brief Registers pbTool, pbSize and pbColor.
 * @param inst the program's instance
 * @return FALSE when one could not be registered
 */
BOOL tools_register(HINSTANCE inst)
{
    WNDCLASS wc;
    pb_zero(&wc, sizeof wc);
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(0, IDC_ARROW);
    wc.hbrBackground = GetStockObject(WHITE_BRUSH);
    wc.lpfnWndProc = tool_proc;
    wc.lpszClassName = "pbTool";
    if (!RegisterClass(&wc))
        return FALSE;
    wc.lpfnWndProc = size_proc;
    wc.lpszClassName = "pbSize";
    if (!RegisterClass(&wc))
        return FALSE;
    wc.lpfnWndProc = color_proc;
    wc.lpszClassName = "pbColor";
    return RegisterClass(&wc);
}
