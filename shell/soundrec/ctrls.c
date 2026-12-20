/**
 * @file ctrls.c
 * @brief w16 Sound Recorder's own controls: shadowframe (a sunken frame),
 *        noflickertext (text drawn at once, without erasing first),
 *        wavedisplay (the green trace on black) and SButton (the
 *        transport buttons, with drawn symbols).
 *
 * As 3.1's (its look on screen, tests/mmsystem/mprog.sh srec): the frames
 * are button shadow on the top and left, highlight on the bottom and
 * right, the face inside; the status line is in the dialog's font, the
 * other texts in ANSI_VAR_FONT; the wave display is a black field with a
 * green centre line, each column a bar as high as the sample's distance
 * from silence; the buttons are 3-D push buttons with a symbol each
 * (rewind, forward, play, stop, record), a dotted focus rectangle around
 * the symbol, the symbol grey when disabled. The symbols are drawn here,
 * w16's own.
 */
#include "soundrec.h"

/* ---- shadowframe ---- */

static void fill(HDC dc, int l, int t, int r, int b, COLORREF c)
{
    RECT rc;
    SetRect(&rc, l, t, r, b);
    SetBkColor(dc, c);
    ExtTextOut(dc, 0, 0, ETO_OPAQUE, &rc, NULL, 0, NULL);
}

/** @brief The sunken frame: shadow top and left, highlight bottom and
 *  right, button face inside. */
LRESULT FAR PASCAL __export SFrameWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT r;
        HDC dc = BeginPaint(w, &ps);
        GetClientRect(w, &r);
        fill(dc, r.left, r.top, r.right, r.top + 1, GetSysColor(COLOR_BTNSHADOW));
        fill(dc, r.left, r.top, r.left + 1, r.bottom, GetSysColor(COLOR_BTNSHADOW));
        fill(dc, r.left + 1, r.bottom - 1, r.right, r.bottom, GetSysColor(COLOR_BTNHIGHLIGHT));
        fill(dc, r.right - 1, r.top + 1, r.right, r.bottom, GetSysColor(COLOR_BTNHIGHLIGHT));
        fill(dc, r.left + 1, r.top + 1, r.right - 1, r.bottom - 1, GetSysColor(COLOR_BTNFACE));
        EndPaint(w, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND)
        return 1;
    return DefWindowProc(w, msg, wp, lp);
}

/* ---- noflickertext ---- */

static void nftext(HWND w, HDC dc)
{
    char b[128];
    RECT r;
    SIZE sz;
    HFONT old;
    DWORD st = GetWindowLong(w, GWL_STYLE);
    int x, n;
    GetClientRect(w, &r);
    n = GetWindowText(w, b, sizeof b);
    if (GetDlgCtrlID(w) == ID_STATUSTXT)
        old = SelectObject(dc, (HFONT)SendMessage(GetParent(w), WM_GETFONT, 0, 0));
    else
        old = SelectObject(dc, GetStockObject(ANSI_VAR_FONT));
    GetTextExtentPoint(dc, b, n, &sz);
    if (st & SS_CENTER)
        x = (r.right - sz.cx) / 2;
    else if (st & SS_RIGHT)
        x = r.right - sz.cx;
    else
        x = 0;
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
    /* at the top, as 3.1's (its screens) */
    ExtTextOut(dc, x, 0, ETO_OPAQUE, &r, b, n, NULL);
    SelectObject(dc, old);
}

/** @brief Text drawn straight away when it changes, over button face. */
LRESULT FAR PASCAL __export NFTextWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_SETTEXT: {
        char b[128];
        LRESULT r;
        HDC dc;
        GetWindowText(w, b, sizeof b);
        if (lp && !lstrcmp(b, (LPCSTR)lp))
            return TRUE;
        r = DefWindowProc(w, msg, wp, lp);
        dc = GetDC(w);
        nftext(w, dc);
        ReleaseDC(w, dc);
        return r;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        nftext(w, dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    }
    return DefWindowProc(w, msg, wp, lp);
}

/* ---- wavedisplay ---- */

/** @brief A sample's distance from silence, 0 to 127.
 *  @param p the samples @param i which (a frame; its first channel) */
static int level(char _huge *p, long i)
{
    PCMWAVEFORMAT FAR *f = (PCMWAVEFORMAT FAR *)gpWaveFormat;
    long at = i * gpWaveFormat->nBlockAlign;
    int v;
    if (f->wBitsPerSample == 16)
        v = ((signed char)p[at + 1]);
    else
        v = (int)(unsigned char)p[at] - 128;
    if (v < 0)
        v = -v - 1;
    return v;
}

static void paint_wave(HWND w, HDC dc)
{
    RECT r;
    HDC mem;
    HBITMAP bm, old;
    int cx, cy, x;
    GetClientRect(w, &r);
    /* the shadow frame around it */
    fill(dc, 0, 0, r.right, 1, GetSysColor(COLOR_BTNSHADOW));
    fill(dc, 0, 0, 1, r.bottom, GetSysColor(COLOR_BTNSHADOW));
    fill(dc, 1, r.bottom - 1, r.right, r.bottom, GetSysColor(COLOR_BTNHIGHLIGHT));
    fill(dc, r.right - 1, 1, r.right, r.bottom, GetSysColor(COLOR_BTNHIGHLIGHT));
    InflateRect(&r, -1, -1);
    cx = r.right - r.left;
    cy = r.bottom - r.top;
    if (cx <= 0 || cy <= 0)
        return;
    if (!IsPCM(gpWaveFormat)) {
        fill(dc, r.left, r.top, r.right, r.bottom, GetSysColor(COLOR_BTNFACE));
        return;
    }
    mem = CreateCompatibleDC(dc);
    bm = CreateBitmap(cx, cy, 1, 1, NULL);
    old = SelectObject(mem, bm);
    PatBlt(mem, 0, 0, cx, cy, BLACKNESS);
    PatBlt(mem, 0, cy / 2, cx, 1, WHITENESS);
    if (gpWaveData && glWaveSamples) {
        long end = glWavePosition, start, i;
        BOOL active = ghWaveOut || ghWaveIn;
        if (end > glWaveSamples)
            end = glWaveSamples;
        start = end - cx;
        /* while playing or recording: a rising zero crossing in the 200
           samples before the window starts it, so the trace stands still */
        if (active && start > 0) {
            long k, lo = start - 200 > 0 ? start - 200 : 0;
            for (k = start; k > lo; k--)
                if (level(gpWaveData, k) == 0) {
                    start = k;
                    break;
                }
        }
        if (start < 0)
            start = 0;
        for (i = start, x = 0; i < glWaveSamples && x < cx; i++, x++) {
            int h = level(gpWaveData, i) * (cy / 2) / 128;
            if (h)
                PatBlt(mem, x, cy / 2 - h, 1, 2 * h + 1, WHITENESS);
        }
    }
    SetTextColor(dc, RGB(0, 0, 0));
    SetBkColor(dc, RGB(0, 255, 0));
    BitBlt(dc, r.left, r.top, cx, cy, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bm);
    DeleteDC(mem);
}

/** @brief The trace redrawn after the samples or the position changed. */
void WaveDisplayChanged(HWND w)
{
    HDC dc = GetDC(w);
    paint_wave(w, dc);
    ReleaseDC(w, dc);
}

LRESULT FAR PASCAL __export WaveDisplayWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        paint_wave(w, dc);
        EndPaint(w, &ps);
        return 0;
    }
    if (msg == WM_ERASEBKGND)
        return 1;
    return DefWindowProc(w, msg, wp, lp);
}

/* ---- SButton ---- */

#define SB_DOWN     0   /* window words: pressed, mouse captured */
#define SB_CAPTURE  2

/* a run of pixels on one row: solid black, or every other pixel
   (x + y even) when dithered, as 3.1's disabled buttons */
static void run(HDC dc, int x0, int x1, int y, BOOL dither)
{
    int x;
    if (!dither) {
        PatBlt(dc, x0, y, x1 - x0 + 1, 1, BLACKNESS);
        return;
    }
    for (x = x0; x <= x1; x++)
        if (!((x + y) & 1))
            SetPixel(dc, x, y, RGB(0, 0, 0));
}

/* a triangle 11 pixels high and wide: pointing right from x (its flat
   side), or left to x (its point) */
static void tri(HDC dc, int x, int top, BOOL right, BOOL dither)
{
    int k;
    for (k = 0; k < 11; k++) {
        int w = 1 + 2 * (k < 5 ? k : 10 - k);
        if (w > 11)
            w = 11;
        if (right)
            run(dc, x, x + w - 1, top + k, dither);
        else
            run(dc, x + 10 - w + 1, x + 10, top + k, dither);
    }
}

/** @brief A button's symbol in r (the button's inside): black, or
 *  dithered when the button is disabled. The shapes and their places
 *  are 3.1's (its screens): 11-pixel triangles, two for rewind and
 *  forward, one for play, a 13 x 9 block for stop; the microphone of
 *  record is w16's own drawing. */
static void symbol(HDC dc, UINT id, RECT *r, BOOL dither)
{
    int cx = (r->left + r->right) / 2 - 1, top = r->top + (r->bottom - r->top) / 2 - 5;
    switch (id) {
    case ID_FORWARDBTN:
        tri(dc, cx - 11, top, TRUE, dither);
        tri(dc, cx, top, TRUE, dither);
        break;
    case ID_REWINDBTN:
        tri(dc, cx - 10, top, FALSE, dither);
        tri(dc, cx + 1, top, FALSE, dither);
        break;
    case ID_PLAYBTN:
        tri(dc, cx - 4, top, TRUE, dither);
        break;
    case ID_STOPBTN: {
        int y;
        for (y = top + 1; y <= top + 9; y++)
            run(dc, cx - 6, cx + 6, y, dither);
        break;
    }
    case ID_RECORDBTN: {
        /* a microphone on a slanting stand */
        COLORREF c = dither ? GetSysColor(COLOR_BTNSHADOW) : RGB(0, 0, 0);
        HPEN lp = CreatePen(PS_SOLID, 1, c), olp = SelectObject(dc, lp);
        HBRUSH ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
        int cy = top + 5;
        Ellipse(dc, cx + 2, cy - 7, cx + 8, cy - 1);
        MoveTo(dc, cx + 3, cy - 2);
        LineTo(dc, cx - 6, cy + 7);
        MoveTo(dc, cx + 4, cy - 1);
        LineTo(dc, cx - 5, cy + 8);
        SelectObject(dc, olp);
        SelectObject(dc, ob);
        DeleteObject(lp);
        break;
    }
    }
}

static void paint_button(HWND w, HDC dc)
{
    RECT r, s;
    BOOL down = GetWindowWord(w, SB_DOWN), en = IsWindowEnabled(w);
    int o = down ? 1 : 0;
    GetClientRect(w, &r);
    /* black outline, then highlight and shadow (pressed: shadow only) */
    fill(dc, r.left + 1, r.top, r.right - 1, r.top + 1, RGB(0, 0, 0));
    fill(dc, r.left + 1, r.bottom - 1, r.right - 1, r.bottom, RGB(0, 0, 0));
    fill(dc, r.left, r.top + 1, r.left + 1, r.bottom - 1, RGB(0, 0, 0));
    fill(dc, r.right - 1, r.top + 1, r.right, r.bottom - 1, RGB(0, 0, 0));
    InflateRect(&r, -1, -1);
    fill(dc, r.left, r.top, r.right, r.bottom, GetSysColor(COLOR_BTNFACE));
    if (down) {
        fill(dc, r.left, r.top, r.right, r.top + 1, GetSysColor(COLOR_BTNSHADOW));
        fill(dc, r.left, r.top, r.left + 1, r.bottom, GetSysColor(COLOR_BTNSHADOW));
    } else {
        /* highlight two pixels wide on the top and left, shadow on the
           bottom and right, meeting in steps at the corners (3.1's) */
        COLORREF hi = GetSysColor(COLOR_BTNHIGHLIGHT), sh = GetSysColor(COLOR_BTNSHADOW);
        fill(dc, r.left, r.top, r.right - 1, r.top + 1, hi);
        fill(dc, r.left, r.top + 1, r.right - 2, r.top + 2, hi);
        fill(dc, r.left, r.top, r.left + 1, r.bottom, hi);
        fill(dc, r.left + 1, r.top, r.left + 2, r.bottom - 1, hi);
        fill(dc, r.left + 1, r.bottom - 1, r.right, r.bottom, sh);
        fill(dc, r.left + 2, r.bottom - 2, r.right, r.bottom - 1, sh);
        fill(dc, r.right - 1, r.top + 1, r.right, r.bottom, sh);
        fill(dc, r.right - 2, r.top + 2, r.right - 1, r.bottom, sh);
    }
    s = r;
    OffsetRect(&s, o, o);
    symbol(dc, GetDlgCtrlID(w), &s, !en);
    if (GetFocus() == w) {
        /* the focus rectangle around the symbol (3.1's: 25 x 13) */
        RECT f;
        int hx = (s.left + s.right) / 2, ht = s.top + (s.bottom - s.top) / 2 - 6;
        int x, y;
        SetRect(&f, hx - 13, ht, hx + 12, ht + 13);
        /* dotted from its own corner (3.1's), not the screen's pattern */
        for (x = f.left; x < f.right; x += 2) {
            SetPixel(dc, x, f.top, RGB(0, 0, 0));
            if (!((f.bottom - 1 - f.top) & 1))
                SetPixel(dc, x, f.bottom - 1, RGB(0, 0, 0));
        }
        for (y = f.top; y < f.bottom; y += 2) {
            SetPixel(dc, f.left, y, RGB(0, 0, 0));
            if (!((f.right - 1 - f.left) & 1))
                SetPixel(dc, f.right - 1, y, RGB(0, 0, 0));
        }
    }
}

static void redraw(HWND w)
{
    HDC dc = GetDC(w);
    paint_button(w, dc);
    ReleaseDC(w, dc);
}

static void click(HWND w)
{
    SendMessage(GetParent(w), WM_COMMAND, GetDlgCtrlID(w), MAKELPARAM(w, BN_CLICKED));
}

/** @brief The transport buttons. */
LRESULT FAR PASCAL __export FnButton(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        SetWindowWord(w, SB_DOWN, 0);
        SetWindowWord(w, SB_CAPTURE, 0);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        paint_button(w, dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_ENABLE:
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        if (msg == WM_KILLFOCUS && GetWindowWord(w, SB_DOWN)) {
            SetWindowWord(w, SB_DOWN, 0);
            if (GetWindowWord(w, SB_CAPTURE)) {
                SetWindowWord(w, SB_CAPTURE, 0);
                ReleaseCapture();
            }
        }
        redraw(w);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_BUTTON;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        SetCapture(w);
        SetWindowWord(w, SB_CAPTURE, 1);
        SetWindowWord(w, SB_DOWN, 1);
        if (GetFocus() != w)
            SetFocus(w);
        redraw(w);
        return 0;
    case WM_MOUSEMOVE:
        if (GetWindowWord(w, SB_CAPTURE)) {
            RECT r;
            POINT p;
            BOOL in;
            GetClientRect(w, &r);
            p.x = LOWORD(lp);
            p.y = HIWORD(lp);
            in = PtInRect(&r, p);
            if (in != (BOOL)GetWindowWord(w, SB_DOWN)) {
                SetWindowWord(w, SB_DOWN, in);
                redraw(w);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetWindowWord(w, SB_CAPTURE)) {
            BOOL was = GetWindowWord(w, SB_DOWN);
            SetWindowWord(w, SB_CAPTURE, 0);
            SetWindowWord(w, SB_DOWN, 0);
            ReleaseCapture();
            redraw(w);
            if (was)
                click(w);
        }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_SPACE && !GetWindowWord(w, SB_DOWN)) {
            SetWindowWord(w, SB_DOWN, 1);
            redraw(w);
        }
        return 0;
    case WM_KEYUP:
        if (wp == VK_SPACE && GetWindowWord(w, SB_DOWN)) {
            SetWindowWord(w, SB_DOWN, 0);
            redraw(w);
            click(w);
        }
        return 0;
    }
    return DefWindowProc(w, msg, wp, lp);
}

/** @brief The four control classes. @return FALSE if one failed */
BOOL RegisterControls(HINSTANCE inst)
{
    WNDCLASS wc;
    static const struct {
        LPCSTR name;
        FARPROC proc;
        int extra;
        UINT style;
    } cls[] = {
        { "shadowframe", (FARPROC)SFrameWndProc, 0, 0 },
        { "noflickertext", (FARPROC)NFTextWndProc, 0, 0 },
        { "wavedisplay", (FARPROC)WaveDisplayWndProc, 0, 0 },
        { "SButton", (FARPROC)FnButton, 4, CS_DBLCLKS },
    };
    int i;
    for (i = 0; i < 4; i++) {
        _fmemset(&wc, 0, sizeof wc);
        wc.style = cls[i].style | CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = (WNDPROC)cls[i].proc;
        wc.cbWndExtra = cls[i].extra;
        wc.hInstance = inst;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.lpszClassName = cls[i].name;
        if (!RegisterClass(&wc))
            return FALSE;
    }
    return TRUE;
}
