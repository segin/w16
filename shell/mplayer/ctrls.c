/**
 * @file ctrls.c
 * @brief w16 Media Player's own controls: the buttons with a symbol, the position bar, the scale above it. Their looks
 *        are 3.1's, pixel for pixel on VGA; the symbols are drawn here.
 */
#include "mplayer.h"

HBRUSH br_face;
static HBRUSH br_dither;
static HFONT scale_font;

/** @brief The brushes, again when the colours change. */
void colours(void)
{
    static const WORD half[8] = { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA };
    if (br_face)
        DeleteObject(br_face);
    br_face = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));
    if (!br_dither) {
        HBITMAP b = CreateBitmap(8, 8, 1, 1, half);
        br_dither = CreatePatternBrush(b);
        DeleteObject(b);
    }
}

void end_controls(void)
{
    if (br_face) DeleteObject(br_face);
    if (br_dither) DeleteObject(br_dither);
    if (scale_font) DeleteObject(scale_font);
}

static void fill(HDC dc, int l, int t, int r, int b, int colour)
{
    RECT rc;
    SetRect(&rc, l, t, r, b);
    SetBkColor(dc, colour < 0 ? RGB(255, 255, 255) : GetSysColor(colour));
    ExtTextOut(dc, 0, 0, ETO_OPAQUE, &rc, NULL, 0, NULL);
}

/* ---- the buttons ---- */

#define BW_DOWN     0                   /* window words: shown pressed */
#define BW_HELD     2                   /* by 1 the mouse, 2 the space bar */
#define BW_DEFAULT  4

/** @brief The symbol of a button, black on white, its size in cx and cy. */
static HBITMAP symbol(HDC mem, char which, int *cx, int *cy)
{
    HBITMAP b;
    int i;
    *cx = which == 'P' || which == 'E' ? 22 : which == 'S' ? 18 : 16;
    *cy = which == 'S' ? 15 : 17;
    b = CreateBitmap(*cx, *cy, 1, 1, NULL);
    b = SelectObject(mem, b);
    PatBlt(mem, 0, 0, *cx, *cy, WHITENESS);
    switch (which) {
    case 'P':                           /* play: a triangle to the right */
        for (i = 0; i < 7; i++) {
            int w = i < 3 ? 2 * i + 3 : 3 * i;
            PatBlt(mem, 2, 2 + i, w, 1, BLACKNESS);
            PatBlt(mem, 2, 14 - i, w, 1, BLACKNESS);
        }
        break;
    case 'A':                           /* pause: two bars */
        PatBlt(mem, 2, 2, 3, 13, BLACKNESS);
        PatBlt(mem, 11, 2, 3, 13, BLACKNESS);
        break;
    case 'S':
        PatBlt(mem, 2, 2, 14, 11, BLACKNESS);
        break;
    default:                            /* eject: a triangle on a bar */
        for (i = 0; i < 9; i++)
            PatBlt(mem, 10 - i, 2 + i, 2 * i + 2, 1, BLACKNESS);
        PatBlt(mem, 2, 12, 18, 3, BLACKNESS);
    }
    return b;                           /* (what was selected before) */
}

static void paint_button(HWND w, HDC to)
{
    RECT r, c;
    HDC dc = CreateCompatibleDC(to), mem;
    HBITMAP bm, old, was;
    char t[16], which;
    BOOL down = GetWindowWord(w, BW_DOWN), on = IsWindowEnabled(w);
    int i, cx = 0, cy = 0, x = 0, y = 0, h, v;
    GetClientRect(w, &r);
    h = r.right;
    v = r.bottom;
    bm = CreateCompatibleBitmap(to, h, v);
    if (!dc || !bm) {
        if (dc) DeleteDC(dc);
        if (bm) DeleteObject(bm);
        return;
    }
    old = SelectObject(dc, bm);
    fill(dc, 0, 0, h, v, COLOR_BTNFACE);
    /* the frame, its corners left out */
    fill(dc, 1, 0, h - 1, 1, COLOR_WINDOWFRAME);
    fill(dc, 1, v - 1, h - 1, v, COLOR_WINDOWFRAME);
    fill(dc, 0, 1, 1, v - 1, COLOR_WINDOWFRAME);
    fill(dc, h - 1, 1, h, v - 1, COLOR_WINDOWFRAME);
    if (down) {
        fill(dc, 1, 1, h - 1, 2, COLOR_BTNSHADOW);
        fill(dc, 1, 1, 2, v - 1, COLOR_BTNSHADOW);
        SetRect(&c, 5, 5, h - 1, v - 1);
    } else {
        for (i = 1; i < 3; i++) {
            fill(dc, i, i, h - i, i + 1, COLOR_BTNHIGHLIGHT);
            fill(dc, i, i, i + 1, v - i, COLOR_BTNHIGHLIGHT);
            fill(dc, i + 1, v - 1 - i, h - i, v - i, COLOR_BTNSHADOW);      /* (the corners are light) */
            fill(dc, h - 1 - i, i + 1, h - i, v - i, COLOR_BTNSHADOW);
        }
        SetRect(&c, 3, 3, h - 3, v - 3);
    }
    GetWindowText(w, t, sizeof t);
    which = !lstrcmpi(t, "#Pause") ? 'A' : t[1];
    mem = CreateCompatibleDC(to);
    if (mem) {
        was = symbol(mem, which, &cx, &cy);
        x = (c.left + c.right - cx) / 2;
        y = (c.top + c.bottom - cy) / 2;
        if (on) {
            SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
            SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
            BitBlt(dc, x, y, cx, cy, mem, 0, 0, SRCCOPY);
        } else {
            /* every other pixel of the symbol, the rest as it is */
            HBRUSH b = SelectObject(dc, br_dither);
            SetTextColor(dc, RGB(0, 0, 0));
            SetBkColor(dc, RGB(255, 255, 255));
            BitBlt(dc, x, y, cx, cy, mem, 0, 0, 0x00A803A9L);
            SelectObject(dc, b);
        }
        DeleteObject(SelectObject(mem, was));
        DeleteDC(mem);
    }
    if (on && GetFocus() == w) {
        SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
        SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
        SetRect(&c, x, y, x + cx, y + cy);      /* (around the symbol's place) */
        FrameRect(dc, &c, br_dither);
    }
    BitBlt(to, 0, 0, h, v, dc, 0, 0, SRCCOPY);
    DeleteObject(SelectObject(dc, old));
    DeleteDC(dc);
}

static void press(HWND w, BOOL down)
{
    if ((BOOL)GetWindowWord(w, BW_DOWN) != down) {
        SetWindowWord(w, BW_DOWN, down);
        InvalidateRect(w, NULL, FALSE);
        UpdateWindow(w);
    }
}

static BOOL inside(HWND w, LPARAM lp)
{
    RECT r;
    GetClientRect(w, &r);
    return PtInRect(&r, MAKEPOINT(lp));
}

LRESULT CALLBACK __export ButtonProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    WORD held = GetWindowWord(w, BW_HELD);
    BOOL click;
    switch (msg) {
    case WM_CREATE:
        SetWindowWord(w, BW_DEFAULT, (GetWindowLong(w, GWL_STYLE) & 15) == BS_DEFPUSHBUTTON);
        break;
    case WM_GETDLGCODE:
        return DLGC_BUTTON | (GetWindowWord(w, BW_DEFAULT) ? DLGC_DEFPUSHBUTTON : DLGC_UNDEFPUSHBUTTON);
    case BM_SETSTYLE:
        SetWindowWord(w, BW_DEFAULT, (wp & 15) == BS_DEFPUSHBUTTON);
        return 0;
    case WM_LBUTTONDOWN:
        SetCapture(w);
        SetWindowWord(w, BW_HELD, 1);
        SetFocus(w);
        press(w, TRUE);
        return 0;
    case WM_MOUSEMOVE:
        if (held == 1)
            press(w, inside(w, lp));
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_SPACE && !held) {
            SetWindowWord(w, BW_HELD, 2);
            press(w, TRUE);
        }
        return 0;
    case WM_LBUTTONUP:
    case WM_KEYUP:
        if (held != (msg == WM_KEYUP ? 2 : 1) || (msg == WM_KEYUP && wp != VK_SPACE))
            return 0;
        click = GetWindowWord(w, BW_DOWN);
        SetWindowWord(w, BW_HELD, 0);
        if (msg == WM_LBUTTONUP)
            ReleaseCapture();
        press(w, FALSE);
        if (click)
            PostMessage(GetParent(w), WM_COMMAND, GetDlgCtrlID(w), MAKELONG(w, BN_CLICKED));
        return 0;
    case WM_ENABLE:
        if (!wp) {
            if (held == 1)
                ReleaseCapture();
            SetWindowWord(w, BW_HELD, 0);
            SetWindowWord(w, BW_DOWN, FALSE);
        }
        InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_KILLFOCUS:
        if (held == 2) {
            SetWindowWord(w, BW_HELD, 0);
            SetWindowWord(w, BW_DOWN, FALSE);
        }
        /* fall through */
    case WM_SETFOCUS:
    case WM_SYSCOLORCHANGE:
        InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        BeginPaint(w, &ps);
        paint_button(w, ps.hdc);
        EndPaint(w, &ps);
        return 0;
    }
    return DefWindowProc(w, msg, wp, lp);
}

/* ---- the position bar ---- */

#define PW_POS      0                   /* window words */
#define PW_HELD     2                   /* an SB_ code + 1, 0 none */
#define PW_OUT      4                   /* the pointer has left the part that is held */

static int grip;                        /* where in the thumb the mouse took it */
static int thumb_x;                     /* of the thumb that is dragged */

static void bar_parts(HWND w, RECT *r, int *arrow, int *thumb, int *x)
{
    int travel;
    GetClientRect(w, r);
    *arrow = GetSystemMetrics(SM_CXHSCROLL);
    *thumb = GetSystemMetrics(SM_CXHTHUMB);
    travel = r->right - 2 * *arrow - *thumb + 1;
    if (GetWindowWord(w, PW_HELD) == SB_THUMBTRACK + 1)
        *x = thumb_x;
    else
        *x = *arrow + (int)((DWORD)GetWindowWord(w, PW_POS) * travel / BAR_RANGE);
}

static void arrow_picture(HDC dc, int x, int cx, int cy, UINT id)
{
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP b = LoadBitmap(NULL, MAKEINTRESOURCE(id)), old;
    BITMAP i;
    if (mem && b) {
        old = SelectObject(mem, b);
        GetObject(b, sizeof i, &i);
        StretchBlt(dc, x, 0, cx, cy, mem, 0, 0, i.bmWidth, i.bmHeight, SRCCOPY);
        SelectObject(mem, old);
    }
    if (b) DeleteObject(b);
    if (mem) DeleteDC(mem);
}

static void paint_bar(HWND w, HDC to)
{
    RECT r;
    int arrow, thumb, x, held = GetWindowWord(w, PW_OUT) ? 0 : GetWindowWord(w, PW_HELD), h, v, m;
    HDC dc = CreateCompatibleDC(to);
    HBITMAP bm;
    bar_parts(w, &r, &arrow, &thumb, &x);
    h = r.right;
    v = r.bottom;
    bm = CreateCompatibleBitmap(to, h, v);
    if (!dc || !bm) {
        if (dc) DeleteDC(dc);
        if (bm) DeleteObject(bm);
        return;
    }
    bm = SelectObject(dc, bm);
    {
        HBRUSH b = (HBRUSH)SendMessage(GetParent(w), WM_CTLCOLOR, (WPARAM)dc, MAKELONG(w, CTLCOLOR_SCROLLBAR));
        if (b)
            FillRect(dc, &r, b);
        else
            fill(dc, 0, 0, h, v, COLOR_SCROLLBAR);
    }
    if (held == SB_PAGEUP + 1)
        PatBlt(dc, arrow, 1, x - arrow, v - 2, DSTINVERT);
    if (held == SB_PAGEDOWN + 1)
        PatBlt(dc, x + thumb, 1, h - arrow - x - thumb, v - 2, DSTINVERT);
    fill(dc, 0, 0, h, 1, COLOR_WINDOWFRAME);
    fill(dc, 0, v - 1, h, v, COLOR_WINDOWFRAME);
    arrow_picture(dc, 0, arrow, v, held == SB_LINEUP + 1 ? OBM_LFARROWD : OBM_LFARROW);
    arrow_picture(dc, h - arrow, arrow, v, held == SB_LINEDOWN + 1 ? OBM_RGARROWD : OBM_RGARROW);
    /* the thumb: white and shadow edges, a groove down its middle */
    fill(dc, x, 0, x + thumb, v, COLOR_WINDOWFRAME);
    fill(dc, x + 1, 1, x + thumb - 1, v - 1, COLOR_BTNFACE);
    fill(dc, x + 1, 1, x + thumb - 1, 2, -1);
    fill(dc, x + 1, 1, x + 2, v - 1, -1);
    fill(dc, x + thumb - 2, 1, x + thumb - 1, v - 1, COLOR_BTNSHADOW);
    fill(dc, x + thumb - 3, 2, x + thumb - 2, v - 1, COLOR_BTNSHADOW);
    fill(dc, x + 1, v - 2, x + thumb - 1, v - 1, COLOR_BTNSHADOW);
    fill(dc, x + 2, v - 3, x + thumb - 1, v - 2, COLOR_BTNSHADOW);
    m = x + thumb / 2 - 1;
    fill(dc, m, 2, m + 1, v - 3, COLOR_BTNSHADOW);
    fill(dc, m + 1, 2, m + 2, v - 3, -1);
    BitBlt(to, 0, 0, h, v, dc, 0, 0, SRCCOPY);
    DeleteObject(SelectObject(dc, bm));
    DeleteDC(dc);
}

static void bar_caret(HWND w)
{
    RECT r;
    int arrow, thumb, x;
    bar_parts(w, &r, &arrow, &thumb, &x);
    if (GetFocus() == w)
        SetCaretPos(x + 3, 3);
}

static void bar_redraw(HWND w)
{
    HDC dc;
    HideCaret(w);
    dc = GetDC(w);
    paint_bar(w, dc);
    ReleaseDC(w, dc);
    bar_caret(w);
    ShowCaret(w);
}

/** @brief Which part of the bar a place is in. @return an SB_ code */
static int part_at(HWND w, int at)
{
    RECT r;
    int arrow, thumb, x;
    bar_parts(w, &r, &arrow, &thumb, &x);
    if (at >= x && at < x + thumb) return SB_THUMBTRACK;
    if (at < arrow) return SB_LINEUP;
    if (at >= r.right - arrow) return SB_LINEDOWN;
    return at < x ? SB_PAGEUP : SB_PAGEDOWN;
}

static void tell(HWND w, UINT code, UINT pos)
{
    SendMessage(GetParent(w), WM_HSCROLL, code, MAKELONG(pos, w));
}

static UINT dragged_to(HWND w)
{
    RECT r;
    int arrow, thumb, x, travel;
    bar_parts(w, &r, &arrow, &thumb, &x);
    travel = r.right - 2 * arrow - thumb + 1;
    return (UINT)((DWORD)(thumb_x - arrow) * BAR_RANGE / travel);
}

LRESULT CALLBACK __export BarProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    RECT r;
    int held = GetWindowWord(w, PW_HELD) - 1, x = (int)LOWORD(lp), arrow, thumb, at, code;
    switch (msg) {
    case WM_CREATE: {
        /* as high as a standard scroll bar */
        HBITMAP b = LoadBitmap(NULL, MAKEINTRESOURCE(OBM_LFARROW));
        BITMAP i;
        if (b) {
            GetObject(b, sizeof i, &i);
            DeleteObject(b);
            SetWindowPos(w, NULL, 0, 0, ((CREATESTRUCT FAR *)lp)->cx, i.bmHeight, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        break;
    }
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case BARM_SETPOS:
        if (GetWindowWord(w, PW_POS) != wp) {
            SetWindowWord(w, PW_POS, wp);
            if (held != SB_THUMBTRACK)
                bar_redraw(w);
        }
        return 0;
    case WM_SETFOCUS:
        CreateCaret(w, (HBITMAP)1, GetSystemMetrics(SM_CXHTHUMB) - 6, GetSystemMetrics(SM_CYHSCROLL) - 6);
        bar_caret(w);
        ShowCaret(w);
        return 0;
    case WM_KILLFOCUS:
        DestroyCaret();
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        SetFocus(w);
        SetCapture(w);
        code = part_at(w, x);
        if (code == SB_THUMBTRACK) {
            bar_parts(w, &r, &arrow, &thumb, &at);
            grip = x - at;
            thumb_x = at;
            SetWindowWord(w, PW_HELD, code + 1);
            HideCaret(w);
            return 0;
        }
        SetWindowWord(w, PW_HELD, code + 1);
        SetWindowWord(w, PW_OUT, FALSE);
        bar_redraw(w);
        tell(w, code, 0);
        SetTimer(w, 1, 100, NULL);
        return 0;
    case WM_MOUSEMOVE:
        if (held == SB_THUMBTRACK) {
            bar_parts(w, &r, &arrow, &thumb, &at);
            x -= grip;
            if (x < arrow) x = arrow;
            if (x > r.right - arrow - thumb + 1) x = r.right - arrow - thumb + 1;
            if (x != thumb_x) {
                HDC dc = GetDC(w);
                thumb_x = x;
                paint_bar(w, dc);
                ReleaseDC(w, dc);
            }
            tell(w, SB_THUMBTRACK, dragged_to(w));
        } else if (held >= 0) {
            BOOL out = !inside(w, lp) || part_at(w, x) != held;
            if (out != (BOOL)GetWindowWord(w, PW_OUT)) {
                SetWindowWord(w, PW_OUT, out);
                bar_redraw(w);
            }
        }
        return 0;
    case WM_TIMER:
        if (held >= 0 && held != SB_THUMBTRACK) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(w, &p);
            GetClientRect(w, &r);
            if (PtInRect(&r, p) && part_at(w, p.x) == held)
                tell(w, held, 0);
            else if (!GetWindowWord(w, PW_OUT)) {
                SetWindowWord(w, PW_OUT, TRUE);
                bar_redraw(w);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (held < 0)
            return 0;
        KillTimer(w, 1);
        if (held == SB_THUMBTRACK) {
            UINT to = dragged_to(w);
            SetWindowWord(w, PW_HELD, 0);
            ReleaseCapture();
            tell(w, SB_THUMBPOSITION, to);
            bar_caret(w);
            ShowCaret(w);
        } else {
            SetWindowWord(w, PW_HELD, 0);
            ReleaseCapture();
            bar_redraw(w);
        }
        tell(w, SB_ENDSCROLL, 0);
        return 0;
    case WM_KEYDOWN:
        if (held < 0)
            switch (wp) {
            case VK_LEFT:
            case VK_UP: tell(w, SB_LINEUP, 0); break;
            case VK_RIGHT:
            case VK_DOWN: tell(w, SB_LINEDOWN, 0); break;
            case VK_PRIOR: tell(w, SB_PAGEUP, 0); break;
            case VK_NEXT: tell(w, SB_PAGEDOWN, 0); break;
            case VK_HOME: tell(w, SB_TOP, 0); break;
            case VK_END: tell(w, SB_BOTTOM, 0); break;
            }
        return 0;
    case WM_KEYUP:
        if (held < 0 && wp >= VK_PRIOR && wp <= VK_DOWN)
            tell(w, SB_ENDSCROLL, 0);
        return 0;
    case WM_SYSCOLORCHANGE:
        InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        BeginPaint(w, &ps);
        paint_bar(w, ps.hdc);
        EndPaint(w, &ps);
        return 0;
    }
    return DefWindowProc(w, msg, wp, lp);
}

/* ---- the scale ---- */

static HDC scale_dc;                    /* (while it is drawn) */
static int scale_top, scale_bottom;

static void draw_mark(int x, int left, const char *t)
{
    fill(scale_dc, x - 1, scale_top, x, scale_bottom, COLOR_BTNSHADOW);
    fill(scale_dc, x, scale_top, x + 1, scale_bottom, COLOR_BTNHIGHLIGHT);
    if (t) {
        SetTextColor(scale_dc, GetSysColor(COLOR_BTNTEXT));
        SetBkMode(scale_dc, TRANSPARENT);
        TextOut(scale_dc, left, 0, t, strlen(t));
    }
}

static void paint_scale(HWND w, HDC dc)
{
    static const WORD units[] = { TXT_MSEC, TXT_SECONDS, TXT_MINUTES, TXT_HOURS, TXT_FRAMES };
    struct scale_room room;
    RECT r;
    HFONT old;
    TEXTMETRIC tm;
    char b[40];
    int arrow = GetSystemMetrics(SM_CXHSCROLL), thumb = GetSystemMetrics(SM_CXHTHUMB);
    GetClientRect(w, &r);
    fill(dc, 0, 0, r.right, r.bottom, COLOR_BTNFACE);
    b[0] = 0;
    if (player && now != ST_NOTREADY && now != ST_OPEN && medium.known && medium.length) {
        old = SelectObject(dc, scale_font);
        GetTextMetrics(dc, &tm);
        scale_dc = dc;
        scale_top = tm.tmHeight;
        scale_bottom = r.bottom;
        room.x0 = arrow + thumb / 2;
        room.span = r.right - 2 * arrow - thumb;
        room.arrow = arrow;
        room.digit = LOWORD(GetTextExtent(dc, "0", 1));
        room.decimal = sign_decimal;
        room.time = sign_time;
        if (show_tracks) {
            DWORD FAR *at = medium.at ? (DWORD FAR *)GlobalLock(medium.at) : NULL;
            mp_track_scale(&room, medium.start, medium.length, at, at ? medium.tracks : 0, medium.first, draw_mark);
            if (medium.at)
                GlobalUnlock(medium.at);
            lstrcpy(b, text(medium.tracks ? TXT_TRACKS : TXT_NOTRACKS));
        } else {
            mp_time_scale(&room, medium.start, medium.length, in_frames, draw_mark);
            wsprintf(b, text(units[mp_unit(mp_interval(medium.length), in_frames)]), sign_time);
        }
        SelectObject(dc, old);
    }
    {
        char is[40];
        GetDlgItemText(wnd, ID_UNIT, is, sizeof is);
        if (lstrcmp(is, b))
            SetDlgItemText(wnd, ID_UNIT, b);
    }
}

LRESULT CALLBACK __export ScaleProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_SYSCOLORCHANGE:
        InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_PAINT:
        BeginPaint(w, &ps);
        paint_scale(w, ps.hdc);
        EndPaint(w, &ps);
        return 0;
    }
    return DefWindowProc(w, msg, wp, lp);
}

BOOL register_controls(void)
{
    WNDCLASS c;
    LOGFONT lf;
    colours();
    if (SystemParametersInfo(SPI_GETICONTITLELOGFONT, sizeof lf, &lf, 0))
        scale_font = CreateFontIndirect(&lf);
    if (!scale_font)
        scale_font = GetStockObject(ANSI_VAR_FONT);
    if (!first_copy)
        return TRUE;
    _fmemset(&c, 0, sizeof c);
    c.style = CS_HREDRAW | CS_VREDRAW;
    c.hInstance = inst;
    c.hCursor = LoadCursor(NULL, IDC_ARROW);
    c.cbWndExtra = 8;
    c.lpfnWndProc = ButtonProc;
    c.lpszClassName = "SButton";
    if (!RegisterClass(&c))
        return FALSE;
    c.lpfnWndProc = BarProc;
    c.lpszClassName = "SScrollBar";
    if (!RegisterClass(&c))
        return FALSE;
    c.lpfnWndProc = ScaleProc;
    c.lpszClassName = "MPlayerTrackMap";
    return RegisterClass(&c);
}
