/**
 * @file grid.c
 * @brief w16 Character Map: the character grid (class CharGridWClass) and
 * its zoom box.
 *
 * As Windows 3.1's (SNAP dumps and screenshots on 3.1): 32 columns by 7
 * rows, characters 20h-FFh in the selected font, centred in their cells;
 * cells the largest that fit the dialog's room for them (16 x 17 on VGA),
 * black lines at 1 + 16k and 1 + 17k in a white window 32 x 16 + 3 by
 * 7 x 17 + 3. The selected cell has a two-pixel black frame on its lines
 * (its four corner pixels left out) and, with the focus, a dotted focus
 * rectangle a pixel inside. The zoom box shows the selected character
 * about twice as large: 34 x 36 pixels from 11 left of and above the
 * cell's top left line, a one-pixel black frame and a two-pixel shadow
 * right and below, stepped at its ends; it is drawn on the dialog, over
 * its children (it reaches past the grid, over the font box; 3.1's is no
 * window either). The keyboard's moves leave it up; a mouse press shows
 * it while the button is held.
 */
#include "charmap.h"

/* the zoom box: two cells and a pixel each way (34 x 36 on VGA) */
#define ZOOMW   (2 * cw + 2)
#define ZOOMH   (2 * ch + 2)
#define SHADOW  2

static int cw = 16, ch = 17;            /* a cell, its lines included */
static HFONT hfont, hzoom;
static int sel;                         /* 0..223 */
static BOOL zooming, mousezoom, hasfocus;
static HWND hgrid;

/**
 * @brief Sets the cell size: the largest cells whose grid fits in an area
 * (16 x 17 on VGA, as 3.1's), and tells the grid window's size for them.
 * @param w the area's width
 * @param h the area's height
 * @param cx receives the grid's width
 * @param cy receives the grid's height
 */
void grid_size(int w, int h, int *cx, int *cy)
{
    cw = max((w - 3) / NCOLS, 4);
    ch = max((h - 3) / NROWS, 4);
    *cx = NCOLS * cw + 3;
    *cy = NROWS * ch + 3;
}

/**
 * @brief The characters' lfHeight for the cells (14 on VGA).
 * @return a cell's height less 3
 */
int grid_font_height(void)
{
    return ch - 3;
}

/**
 * @brief A cell's top left line, in the grid's client coordinates.
 * @param i 0..223
 * @param x receives its left line
 * @param y receives its top line
 */
static void cell_origin(int i, int *x, int *y)
{
    *x = 1 + (i % NCOLS) * cw;
    *y = 1 + (i / NCOLS) * ch;
}

/**
 * @brief Fills a rectangle with the window frame colour (every line, the
 * zoom box's frame and its shadow: 3.1's).
 * @param dc the DC
 * @param x left
 * @param y top
 * @param w width
 * @param h height
 */
void frame_bar(HDC dc, int x, int y, int w, int h)
{
    RECT r;
    COLORREF o = SetBkColor(dc, GetSysColor(COLOR_WINDOWFRAME));
    SetRect(&r, x, y, x + w, y + h);
    ExtTextOut(dc, 0, 0, ETO_OPAQUE, &r, NULL, 0, NULL);
    SetBkColor(dc, o);
}

/**
 * @brief Fills a rectangle with the window colour.
 * @param dc the DC
 * @param r the rectangle
 */
static void fill_window(HDC dc, const RECT FAR *r)
{
    HBRUSH b = CreateSolidBrush(GetSysColor(COLOR_WINDOW));
    FillRect(dc, r, b);
    DeleteObject(b);
}

/**
 * @brief Draws character i in its cell.
 * @param dc the grid's DC (its font selected)
 * @param i 0..223
 */
static void draw_char(HDC dc, int i)
{
    int x, y;
    char c = (char)(FIRSTCHAR + i);
    DWORD ext;
    cell_origin(i, &x, &y);
    ext = GetTextExtent(dc, &c, 1);
    /* centred on the cell from its top left line (3.1's: x + (16 - w) / 2,
       y + 1 + (17 - h) / 2; Symbol's 13, Arial's 14, Terminal's 12 and
       Wingdings' 14 pixel heights all placed so) */
    TextOut(dc, x + (cw - (int)LOWORD(ext)) / 2,
            y + 1 + (ch - (int)HIWORD(ext)) / 2, &c, 1);
}

/**
 * @brief The selected cell's frame (and, with the focus, its focus
 * rectangle).
 * @param dc the grid's DC
 */
static void draw_selection(HDC dc)
{
    int x, y;
    RECT r;
    cell_origin(sel, &x, &y);
    frame_bar(dc, x + 1, y - 1, cw - 1, 2);
    frame_bar(dc, x + 1, y + ch, cw - 1, 2);
    frame_bar(dc, x - 1, y + 1, 2, ch - 1);
    frame_bar(dc, x + cw, y + 1, 2, ch - 1);
    if (hasfocus) {
        SetRect(&r, x + 1, y + 1, x + cw, y + ch);
        DrawFocusRect(dc, &r);
    }
}

/**
 * @brief Paints the whole grid.
 * @param dc the grid's DC
 * @param w the grid
 */
static void paint(HDC dc, HWND w)
{
    RECT r;
    int i;
    HFONT o;
    GetClientRect(w, &r);
    fill_window(dc, &r);
    for (i = 0; i <= NCOLS; i++)
        frame_bar(dc, 1 + i * cw, 1, 1, NROWS * ch + 1);
    for (i = 0; i <= NROWS; i++)
        frame_bar(dc, 1, 1 + i * ch, NCOLS * cw + 1, 1);
    o = SelectObject(dc, hfont ? hfont : GetStockObject(SYSTEM_FONT));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    for (i = 0; i < NCOLS * NROWS; i++)
        draw_char(dc, i);
    SelectObject(dc, o);
    draw_selection(dc);
}

/* ---- the zoom box ---- */

static RECT zoomrc;                     /* where it is drawn (dialog coordinates) */

/**
 * @brief Draws the zoom box on the dialog, over its children (it is no
 * window of its own: 3.1's dumps show none, and the corners its shadow
 * leaves show what is under them).
 */
static void zoom_draw(void)
{
    HWND d = GetParent(hgrid);
    HDC dc;
    RECT r;
    char c = (char)(FIRSTCHAR + sel);
    DWORD ext;
    HFONT o;
    int x0, y0;
    if (!zooming)
        return;
    dc = GetDC(d);
    x0 = zoomrc.left;
    y0 = zoomrc.top;
    SetRect(&r, x0 + 1, y0 + 1, x0 + ZOOMW - 1, y0 + ZOOMH - 1);
    fill_window(dc, &r);
    frame_bar(dc, x0, y0, ZOOMW, 1);
    frame_bar(dc, x0, y0 + ZOOMH - 1, ZOOMW, 1);
    frame_bar(dc, x0, y0, 1, ZOOMH);
    frame_bar(dc, x0 + ZOOMW - 1, y0, 1, ZOOMH);
    /* the shadow, stepped at its ends (3.1's): its first column and row
       from a pixel in, the second from two */
    frame_bar(dc, x0 + ZOOMW, y0 + 1, 1, ZOOMH);
    frame_bar(dc, x0 + ZOOMW + 1, y0 + 2, 1, ZOOMH);
    frame_bar(dc, x0 + 1, y0 + ZOOMH, ZOOMW, 1);
    frame_bar(dc, x0 + 2, y0 + ZOOMH + 1, ZOOMW, 1);
    o = SelectObject(dc, hzoom ? hzoom : GetStockObject(SYSTEM_FONT));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    ext = GetTextExtent(dc, &c, 1);
    /* (centred in the box: 3.1's) */
    TextOut(dc, x0 + (ZOOMW - (int)LOWORD(ext)) / 2, y0 + (ZOOMH - (int)HIWORD(ext)) / 2, &c, 1);
    SelectObject(dc, o);
    ReleaseDC(d, dc);
}

/**
 * @brief Takes the zoom box away: what it covered (the dialog and its
 * children there) is painted again.
 */
static void zoom_erase(void)
{
    HWND d = GetParent(hgrid), c;
    RECT r, cr, x;
    r = zoomrc;
    r.right += SHADOW;
    r.bottom += SHADOW;
    InvalidateRect(d, &r, TRUE);
    for (c = GetWindow(d, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        GetWindowRect(c, &cr);
        ScreenToClient(d, (POINT FAR *)&cr.left);
        ScreenToClient(d, (POINT FAR *)&cr.right);
        if (IntersectRect(&x, &r, &cr)) {
            OffsetRect(&x, -cr.left, -cr.top);
            InvalidateRect(c, &x, TRUE);
            UpdateWindow(c);
        }
    }
    UpdateWindow(d);
}

/**
 * @brief Shows the zoom box over the selected cell, or hides it.
 * @param show TRUE to show it
 */
static void zoom_show(BOOL show)
{
    int x, y;
    POINT p;
    if (zooming) {
        zooming = FALSE;
        zoom_erase();
    }
    if (!show)
        return;
    cell_origin(sel, &x, &y);
    /* (the box and its shadow centred on the cell, a pixel up and left:
       11 pixels before it on VGA, 9 across for 13-pixel cells, as 3.1's) */
    p.x = x - (ZOOMW + SHADOW - cw) / 2 - 1;
    p.y = y - (ZOOMH + SHADOW - ch) / 2 - 1;
    ClientToScreen(hgrid, &p);
    ScreenToClient(GetParent(hgrid), &p);
    SetRect(&zoomrc, p.x, p.y, p.x + ZOOMW, p.y + ZOOMH);
    zooming = TRUE;
    zoom_draw();
}

/* ---- selection ---- */

/**
 * @brief Moves the selection, redrawing the two cells, telling the parent.
 * @param w the grid
 * @param i the new selection, 0..223
 */
static void select_cell(HWND w, int i)
{
    int x, y;
    RECT r;
    if (i < 0)
        i = 0;
    if (i >= NCOLS * NROWS)
        i = NCOLS * NROWS - 1;
    if (i == sel)
        return;
    cell_origin(sel, &x, &y);
    SetRect(&r, x - 2, y - 2, x + cw + 3, y + ch + 3);
    InvalidateRect(w, &r, FALSE);
    sel = i;
    cell_origin(sel, &x, &y);
    SetRect(&r, x - 2, y - 2, x + cw + 3, y + ch + 3);
    InvalidateRect(w, &r, FALSE);
    UpdateWindow(w);
    SendMessage(GetParent(w), WM_COMMAND, GetDlgCtrlID(w), MAKELPARAM(w, GN_SELCHANGE));
}

/**
 * @brief The cell at a point.
 * @param x client x
 * @param y client y
 * @return 0..223, -1 outside the cells
 */
static int cell_at(int x, int y)
{
    int c = (x - 1) / cw, r = (y - 1) / ch;
    if (x < 1 || y < 1 || c >= NCOLS || r >= NROWS)
        return -1;
    return r * NCOLS + c;
}

/**
 * @brief The selected character's index (0..223).
 * @param grid the grid
 * @return the index
 */
int grid_selected(HWND grid)
{
    (void)grid;
    return sel;
}

/**
 * @brief Shows the grid (and the zoom box) in another font.
 * @param grid the grid
 * @param lf the font (lfHeight as the edit box has it)
 */
void grid_set_font(HWND grid, const LOGFONT FAR *lf)
{
    LOGFONT l = *lf;
    if (hfont)
        DeleteObject(hfont);
    if (hzoom)
        DeleteObject(hzoom);
    hfont = CreateFontIndirect(&l);
    /* the zoom box's font: its height less 3 (33 on VGA: 3.1's zoomed
       characters, Times New Roman's 24-row "Q" between 32's 23 and 34's
       26; Symbol's alike) */
    l.lfHeight = ZOOMH - 3;
    hzoom = CreateFontIndirect(&l);
    InvalidateRect(grid, NULL, FALSE);
}

/**
 * @brief The grid's window procedure.
 */
LRESULT FAR PASCAL __export GridProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    int i;
    switch (msg) {
    case WM_CREATE:
        hgrid = w;
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_PAINT:
        BeginPaint(w, &ps);
        paint(ps.hdc, w);
        EndPaint(w, &ps);
        zoom_draw();                    /* (it lies over the grid) */
        return 0;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        hasfocus = msg == WM_SETFOCUS;
        if (!hasfocus)
            zoom_show(FALSE);
        InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(w);
        i = cell_at((int)LOWORD(lp), (int)HIWORD(lp));
        if (i >= 0)
            select_cell(w, i);
        SetCapture(w);
        mousezoom = TRUE;
        zoom_show(TRUE);
        return 0;
    case WM_MOUSEMOVE:
        if (mousezoom && GetCapture() == w) {
            i = cell_at((int)LOWORD(lp), (int)HIWORD(lp));
            if (i >= 0 && i != sel) {
                select_cell(w, i);
                zoom_show(TRUE);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == w)
            ReleaseCapture();
        if (mousezoom) {
            mousezoom = FALSE;
            zoom_show(FALSE);
        }
        return 0;
    case WM_LBUTTONDBLCLK:
        i = cell_at((int)LOWORD(lp), (int)HIWORD(lp));
        if (i >= 0) {
            select_cell(w, i);
            SendMessage(GetParent(w), WM_COMMAND, GetDlgCtrlID(w), MAKELPARAM(w, GN_DBLCLK));
        }
        return 0;
    case WM_KEYDOWN:
        /* the arrows (3.1's): Left and Right through all the cells, row
           to row (Left at a row's first cell to the row above's last),
           stopping at the first and the last; Up and Down stopping in
           the first and last rows; nothing moved, no zoom box. Home,
           End, Page Up and Page Down nothing */
        i = sel;
        switch (wp) {
        case VK_LEFT:  if (sel > 0) i = sel - 1; break;
        case VK_RIGHT: if (sel < NCOLS * NROWS - 1) i = sel + 1; break;
        case VK_UP:    if (sel >= NCOLS) i = sel - NCOLS; break;
        case VK_DOWN:  if (sel < NCOLS * (NROWS - 1)) i = sel + NCOLS; break;
        default:
            return DefWindowProc(w, msg, wp, lp);
        }
        if (i != sel) {
            select_cell(w, i);
            zoom_show(TRUE);
        }
        return 0;
    case WM_CHAR:
        /* a character typed: its cell, and it goes into Characters to
           Copy as Select puts it (3.1's: "Q" and a space typed, "Q "
           copied) */
        if ((BYTE)wp >= FIRSTCHAR) {
            select_cell(w, (BYTE)wp - FIRSTCHAR);
            zoom_show(TRUE);
            SendMessage(GetParent(w), WM_COMMAND, GetDlgCtrlID(w), MAKELPARAM(w, GN_DBLCLK));
        }
        return 0;
    case WM_DESTROY:
        if (hfont)
            DeleteObject(hfont);
        if (hzoom)
            DeleteObject(hzoom);
        hfont = hzoom = NULL;
        return 0;
    }
    return DefWindowProc(w, msg, wp, lp);
}

/**
 * @brief Registers the grid's and the zoom box's classes.
 * @param inst the instance
 * @return TRUE if done
 */
BOOL grid_register(HINSTANCE inst)
{
    WNDCLASS wc;
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = GridProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = inst;
    wc.hIcon = NULL;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszMenuName = NULL;
    wc.lpszClassName = "CharGridWClass";
    return RegisterClass(&wc);
}
