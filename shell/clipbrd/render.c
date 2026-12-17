/**
 * @file render.c
 * @brief w16 Clipboard Viewer: the formats drawn.
 *
 * Text (CF_TEXT, CF_DSPTEXT) in the system font and CF_OEMTEXT in the OEM
 * fixed font, tabs made spaces to a multiple of 8 characters; bitmaps (CF_BITMAP, CF_DSPBITMAP) and DIBs
 * with the clipboard's palette realised when it has one; pictures
 * (CF_METAFILEPICT, CF_DSPMETAFILEPICT) played, scaled to the window where
 * their mapping mode lets them; CF_PALETTE as a grid of its colours;
 * CF_OWNERDISPLAY drawn by the clipboard's owner (WM_PAINTCLIPBOARD and
 * the others). Any other format: a line saying it cannot be shown, in
 * binary (a standard format) or of an unknown kind.
 * UNVERIFIED: Auto's order among the formats, and where the lines and the
 * pictures go against Windows 3.1's (tests/boottest.sh case clipbrd
 * compares the text view).
 */
#include <windows.h>
#include "clipbrd.h"

int scroll_x, scroll_y;

/* where text starts in the client area (Windows 3.1, the same screen) */
#define TEXT_X  3
#define TEXT_Y  4

/* Auto's order: the first of these on the clipboard */
static const UINT auto_order[] = {
    CF_OWNERDISPLAY, CF_DSPTEXT, CF_TEXT, CF_OEMTEXT, CF_DSPBITMAP, CF_BITMAP, CF_DIB,
    CF_DSPMETAFILEPICT, CF_METAFILEPICT, CF_PALETTE, 0
};

/**
 * @brief Can the viewer draw the format?
 * @param f the format @return TRUE if so
 */
BOOL fmt_can_show(UINT f)
{
    int i;
    for (i = 0; auto_order[i]; i++)
        if (auto_order[i] == f)
            return TRUE;
    return FALSE;
}

/**
 * @brief The format Auto shows: the first drawable one by auto_order,
 *        else the clipboard's first (its "cannot display" line), else 0.
 * @return the format
 */
UINT fmt_auto(void)
{
    int i;
    UINT f = 0;
    for (i = 0; auto_order[i]; i++)
        if (IsClipboardFormatAvailable(auto_order[i]))
            return auto_order[i];
    if (OpenClipboard(hwndMain)) {
        f = EnumClipboardFormats(0);
        CloseClipboard();
    }
    return f;
}

/**
 * @brief A format's name for the Display menu: a standard one's from the
 *        string table, CF_OWNERDISPLAY's from the owner (WM_ASKCBFORMATNAME),
 *        a registered one's own.
 * @param h the viewer @param f the format @param buf the name @param n its size
 */
void fmt_name(HWND h, UINT f, LPSTR buf, int n)
{
    buf[0] = 0;
    if (f == CF_OWNERDISPLAY) {
        HWND o = GetClipboardOwner();
        if (o)
            SendMessage(o, WM_ASKCBFORMATNAME, n, (LPARAM)buf);
    } else if (f >= 0xC000u) {
        GetClipboardFormatName(f, buf, n);
    }
    if (!buf[0] && !LoadString(hInst, IDS_FMTFIRST + f, buf, n))
        wsprintf(buf, "Format %u", f);
    (void)h;
}

/**
 * @brief A line with its tabs made spaces, to the next multiple of 8
 *        characters (Windows 3.1's viewer: "a", a tab, "b" put b where
 *        "a" and seven spaces end in the system font; ten letters and a
 *        tab, six spaces; two tabs, sixteen).
 * @param s the line @param len its length @param out the expanded line
 * @param n out's size
 * @return the expanded length
 */
static int expand_tabs(LPCSTR s, int len, char *out, int n)
{
    int i, k = 0;
    for (i = 0; i < len && k < n; i++) {
        if (s[i] == '\t') {
            do
                out[k++] = ' ';
            while (k % 8 && k < n);
        } else {
            out[k++] = s[i];
        }
    }
    return k;
}

/**
 * @brief The text's lines walked: each drawn (dc given) and measured.
 * @param dc the DC (its font selected) @param s the text @param draw draw too
 * @param cx the widest line @param ny the lines
 */
static void text_lines(HDC dc, LPCSTR s, BOOL draw, int *cx, int *ny)
{
    TEXTMETRIC tm;
    int y = TEXT_Y - scroll_y, n = 0, w = 0;
    static char line[512];
    GetTextMetrics(dc, &tm);
    while (*s) {
        LPCSTR e = s;
        int len;
        DWORD ext;
        while (*e && *e != '\r' && *e != '\n')
            e++;
        len = expand_tabs(s, (int)(e - s), line, sizeof line);
        ext = GetTextExtent(dc, line, len);
        if ((int)LOWORD(ext) > w)
            w = LOWORD(ext);
        if (draw && len)
            TextOut(dc, TEXT_X - scroll_x, y, line, len);
        y += tm.tmHeight;
        n++;
        if (*e == '\r')
            e++;
        if (*e == '\n')
            e++;
        s = e;
    }
    *cx = w;
    *ny = n;
}

/**
 * @brief The text formats drawn or measured.
 * @param dc the DC @param draw draw them @param cx @param cy their size
 * @return TRUE if the clipboard had the text
 */
static BOOL do_text(HDC dc, BOOL draw, int *cx, int *cy)
{
    HANDLE hd;
    LPCSTR s;
    HFONT old;
    TEXTMETRIC tm;
    int w = 0, n = 0;
    if (!OpenClipboard(hwndMain))
        return FALSE;
    hd = GetClipboardData(display_fmt);
    s = hd ? (LPCSTR)GlobalLock(hd) : NULL;
    old = SelectObject(dc, GetStockObject(display_fmt == CF_OEMTEXT ? OEM_FIXED_FONT : SYSTEM_FONT));
    GetTextMetrics(dc, &tm);
    if (s) {
        SetBkMode(dc, TRANSPARENT);
        text_lines(dc, s, draw, &w, &n);
        GlobalUnlock(hd);
    }
    SelectObject(dc, old);
    CloseClipboard();
    *cx = w + TEXT_X;
    *cy = n * tm.tmHeight + TEXT_Y;
    return s != NULL;
}

/**
 * @brief The clipboard's palette selected and realised into dc, if it has
 *        one. @param dc the DC @return the palette it replaced (0: none)
 */
static HPALETTE use_palette(HDC dc)
{
    HPALETTE p = IsClipboardFormatAvailable(CF_PALETTE) ? (HPALETTE)GetClipboardData(CF_PALETTE) : 0;
    HPALETTE old = 0;
    if (p) {
        old = SelectPalette(dc, p, FALSE);
        RealizePalette(dc);
    }
    return old;
}

/**
 * @brief A device-dependent bitmap drawn or measured.
 * @param dc the DC @param draw draw it @param cx @param cy its size
 */
static void do_bitmap(HDC dc, BOOL draw, int *cx, int *cy)
{
    HBITMAP b;
    BITMAP bm;
    *cx = *cy = 0;
    if (!OpenClipboard(hwndMain))
        return;
    b = (HBITMAP)GetClipboardData(display_fmt);
    if (b && GetObject(b, sizeof bm, &bm)) {
        *cx = bm.bmWidth;
        *cy = bm.bmHeight;
        if (draw) {
            HDC mdc = CreateCompatibleDC(dc);
            HPALETTE op = use_palette(dc);
            HBITMAP ob = SelectObject(mdc, b);
            BitBlt(dc, -scroll_x, -scroll_y, bm.bmWidth, bm.bmHeight, mdc, 0, 0, SRCCOPY);
            SelectObject(mdc, ob);
            DeleteDC(mdc);
            if (op)
                SelectPalette(dc, op, FALSE);
        }
    }
    CloseClipboard();
}

/**
 * @brief A DIB (CF_DIB) drawn or measured.
 * @param dc the DC @param draw draw it @param cx @param cy its size
 */
static void do_dib(HDC dc, BOOL draw, int *cx, int *cy)
{
    HANDLE hd;
    LPBITMAPINFOHEADER bi;
    *cx = *cy = 0;
    if (!OpenClipboard(hwndMain))
        return;
    hd = GetClipboardData(CF_DIB);
    bi = hd ? (LPBITMAPINFOHEADER)GlobalLock(hd) : NULL;
    if (bi) {
        int w, ht, ncol;
        LPSTR bits;
        if (bi->biSize == sizeof(BITMAPCOREHEADER)) {
            LPBITMAPCOREHEADER bc = (LPBITMAPCOREHEADER)bi;
            w = bc->bcWidth;
            ht = bc->bcHeight;
            ncol = bc->bcBitCount <= 8 ? 1 << bc->bcBitCount : 0;
            bits = (LPSTR)bi + bi->biSize + ncol * sizeof(RGBTRIPLE);
        } else {
            w = (int)bi->biWidth;
            ht = (int)bi->biHeight;
            ncol = bi->biClrUsed ? (int)bi->biClrUsed : bi->biBitCount <= 8 ? 1 << bi->biBitCount : 0;
            bits = (LPSTR)bi + bi->biSize + ncol * sizeof(RGBQUAD);
        }
        *cx = w;
        *cy = ht;
        if (draw) {
            HPALETTE op = use_palette(dc);
            SetDIBitsToDevice(dc, -scroll_x, -scroll_y, w, ht, 0, 0, 0, ht, bits,
                              (LPBITMAPINFO)bi, DIB_RGB_COLORS);
            if (op)
                SelectPalette(dc, op, FALSE);
        }
        GlobalUnlock(hd);
    }
    CloseClipboard();
}

/**
 * @brief A picture (metafile) played: in MM_ISOTROPIC and MM_ANISOTROPIC
 *        scaled to the client area (isotropic: its proportions kept when it
 *        gives them), in the other modes as it is.
 * @param h the viewer @param dc the DC
 */
static void do_picture(HWND h, HDC dc)
{
    HANDLE hd;
    METAFILEPICT FAR *mp;
    RECT rc;
    if (!OpenClipboard(hwndMain))
        return;
    hd = GetClipboardData(display_fmt);
    mp = hd ? (METAFILEPICT FAR *)GlobalLock(hd) : NULL;
    if (mp) {
        int sv = SaveDC(dc);
        GetClientRect(h, &rc);
        SetMapMode(dc, mp->mm);
        if (mp->mm == MM_ISOTROPIC || mp->mm == MM_ANISOTROPIC) {
            int cx = rc.right, cy = rc.bottom;
            if (mp->mm == MM_ISOTROPIC && mp->xExt > 0 && mp->yExt > 0) {
                SetWindowExt(dc, mp->xExt, mp->yExt);
            }
            SetViewportExt(dc, cx, cy);
        }
        SetViewportOrg(dc, -scroll_x, -scroll_y);
        PlayMetaFile(dc, mp->hMF);
        RestoreDC(dc, sv);
        GlobalUnlock(hd);
    }
    CloseClipboard();
}

/**
 * @brief The clipboard's palette as a grid of its colours (16 a row).
 * @param h the viewer @param dc the DC
 */
static void do_palette(HWND h, HDC dc)
{
    HPALETTE p;
    WORD n = 0;
    RECT rc;
    if (!OpenClipboard(hwndMain))
        return;
    p = (HPALETTE)GetClipboardData(CF_PALETTE);
    if (p)
        GetObject(p, sizeof n, &n);
    if (p && n) {
        HPALETTE op = SelectPalette(dc, p, FALSE);
        int cols = 16, rows = (n + 15) / 16, i, cw, ch;
        RealizePalette(dc);
        GetClientRect(h, &rc);
        cw = rc.right / cols;
        ch = rows ? rc.bottom / rows : 0;
        if (cw < 4) cw = 4;
        if (ch < 4) ch = 4;
        for (i = 0; i < (int)n; i++) {
            HBRUSH b = CreateSolidBrush(PALETTEINDEX(i));
            RECT r;
            r.left = (i % cols) * cw - scroll_x;
            r.top = (i / cols) * ch - scroll_y;
            r.right = r.left + cw;
            r.bottom = r.top + ch;
            FillRect(dc, &r, b);
            DeleteObject(b);
        }
        SelectPalette(dc, op, FALSE);
    }
    CloseClipboard();
}

/**
 * @brief The owner told to draw (WM_PAINTCLIPBOARD; its PAINTSTRUCT in
 *        shared memory).
 * @param h the viewer @param dc the DC @param rc the area to draw
 */
static void do_owner(HWND h, HDC dc, const RECT FAR *rc)
{
    HWND o = GetClipboardOwner();
    HGLOBAL g;
    PAINTSTRUCT FAR *ps;
    if (!o)
        return;
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, sizeof(PAINTSTRUCT));
    ps = g ? (PAINTSTRUCT FAR *)GlobalLock(g) : NULL;
    if (!ps)
        return;
    ps->hdc = dc;
    ps->rcPaint = *rc;
    GlobalUnlock(g);
    SendMessage(o, WM_PAINTCLIPBOARD, (WPARAM)h, MAKELONG(g, 0));
    GlobalFree(g);
}

/**
 * @brief The owner told the viewer's size (WM_SIZECLIPBOARD; the client
 *        rectangle in shared memory).
 * @param h the viewer
 */
void render_owner_size(HWND h)
{
    HWND o = GetClipboardOwner();
    HGLOBAL g;
    RECT FAR *r;
    if (!o)
        return;
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof(RECT));
    r = g ? (RECT FAR *)GlobalLock(g) : NULL;
    if (!r)
        return;
    GetClientRect(h, r);
    GlobalUnlock(g);
    SendMessage(o, WM_SIZECLIPBOARD, (WPARAM)h, MAKELONG(g, 0));
    GlobalFree(g);
}

/**
 * @brief A scroll bar's code handed to the owner (WM_HSCROLLCLIPBOARD,
 *        WM_VSCROLLCLIPBOARD).
 * @param h the viewer @param msg the message @param code its code
 * @param lp WM_HSCROLL's lParam (the thumb's position in its low word)
 * @return TRUE if there was an owner
 */
BOOL render_owner_scroll(HWND h, UINT msg, WPARAM code, LPARAM lp)
{
    HWND o = GetClipboardOwner();
    if (!o)
        return FALSE;
    SendMessage(o, msg, (WPARAM)h, MAKELONG(code, LOWORD(lp)));
    return TRUE;
}

/**
 * @brief The line for a format the viewer cannot draw.
 * @param h the viewer @param dc the DC
 */
static void do_cannot(HWND h, HDC dc)
{
    char s[96];
    RECT rc;
    UINT id = display_fmt < 0x200 ? IDS_CANTDISPLAY : IDS_UNKNOWN;
    HFONT old = SelectObject(dc, GetStockObject(SYSTEM_FONT));
    LoadString(hInst, id, s, sizeof s);
    GetClientRect(h, &rc);
    SetBkMode(dc, TRANSPARENT);
    DrawText(dc, s, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
}

/**
 * @brief The view drawn.
 * @param h the viewer @param dc the DC @param rc the area to draw
 */
void render_paint(HWND h, HDC dc, const RECT FAR *rc)
{
    int cx, cy;
    switch (display_fmt) {
    case 0:
        return;
    case CF_TEXT: case CF_OEMTEXT: case CF_DSPTEXT:
        do_text(dc, TRUE, &cx, &cy);
        return;
    case CF_BITMAP: case CF_DSPBITMAP:
        do_bitmap(dc, TRUE, &cx, &cy);
        return;
    case CF_DIB:
        do_dib(dc, TRUE, &cx, &cy);
        return;
    case CF_METAFILEPICT: case CF_DSPMETAFILEPICT:
        do_picture(h, dc);
        return;
    case CF_PALETTE:
        do_palette(h, dc);
        return;
    case CF_OWNERDISPLAY:
        do_owner(h, dc, rc);
        return;
    }
    do_cannot(h, dc);
}

/**
 * @brief The view's size, for the scroll bars, and a line's and a
 *        character's steps.
 * @param h the viewer @param dc a DC
 * @param cx @param cy the view's size (0: as the window)
 * @param line_cy a line's height @param char_cx a character's width
 */
void render_extent(HWND h, HDC dc, int *cx, int *cy, int *line_cy, int *char_cx)
{
    TEXTMETRIC tm;
    HFONT old = SelectObject(dc, GetStockObject(display_fmt == CF_OEMTEXT ? OEM_FIXED_FONT : SYSTEM_FONT));
    GetTextMetrics(dc, &tm);
    SelectObject(dc, old);
    *line_cy = tm.tmHeight;
    *char_cx = tm.tmAveCharWidth;
    *cx = *cy = 0;
    switch (display_fmt) {
    case CF_TEXT: case CF_OEMTEXT: case CF_DSPTEXT:
        do_text(dc, FALSE, cx, cy);
        break;
    case CF_BITMAP: case CF_DSPBITMAP:
        do_bitmap(dc, FALSE, cx, cy);
        break;
    case CF_DIB:
        do_dib(dc, FALSE, cx, cy);
        break;
    }
    (void)h;
}
