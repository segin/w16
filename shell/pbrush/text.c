/**
 * @file text.c
 * @brief w16 Paintbrush: the Text tool and the Text menu (Regular, Bold,
 *        Italic, Underline, Outline, Shadow, Fonts...), and the Curve
 *        tool.
 *
 * Text: a click puts the text's top left there; what is typed is drawn in
 * the foreground colour, the background left as it is, Enter starting a
 * line under the first, Backspace taking the last character back. Each
 * change draws the whole text again over the picture as it was before
 * the click (the undo copy), so a style or font chosen meanwhile applies
 * to all of it; another click, another tool or a menu command fixes it.
 * Outline: the text in the foreground around a copy in the background;
 * Shadow: a copy in the background one pixel down and right. The font is
 * ChooseFont's (screen fonts), at first 12-point Arial.
 * Curve: drag a line; the next drag (or click) bends it by its first
 * control point, the one after by its second: a cubic curve from the
 * line's start to its end, at the line width in the foreground colour.
 * UNVERIFIED (not compared with 3.1's yet): the first font, how Outline
 * and Shadow look, the caret.
 */
#include "pbrush.h"

static BOOL typing;                     /**< text is being typed */
static POINT at;                        /**< its top left */
static char buf[1024];
static int len;
static LOGFONT lf;                      /**< the font; the styles are applied on top */
static BOOL bold, italic, underline, outline, shadow;

/* ---- text ---- */

/**
 * @brief The font with the Text menu's styles.
 * @return a new font (delete it)
 */
static HFONT make_font(void)
{
    LOGFONT f = lf;
    if (!f.lfFaceName[0]) {
        HDC dc = GetDC(0);
        f.lfHeight = -MulDiv(12, GetDeviceCaps(dc, LOGPIXELSY), 72);
        ReleaseDC(0, dc);
        lstrcpy(f.lfFaceName, "Arial");
    }
    if (bold)
        f.lfWeight = FW_BOLD;
    if (italic)
        f.lfItalic = TRUE;
    if (underline)
        f.lfUnderline = TRUE;
    return CreateFontIndirect(&f);
}

/**
 * @brief Draws the text's lines in a colour, moved by dx, dy.
 */
static void draw_lines(HDC dc, int dx, int dy, COLORREF c, int lineh)
{
    int i = 0, start = 0, row = 0;
    SetTextColor(dc, c);
    for (;; i++) {
        if (i == len || buf[i] == '\r') {
            TextOut(dc, at.x + dx, at.y + dy + row * lineh, buf + start, i - start);
            if (i == len)
                break;
            start = i + 1;
            row++;
        }
    }
}

/**
 * @brief The picture as it was before the text, then the text over it.
 */
static void redraw(void)
{
    HFONT f = make_font(), of = SelectObject(g_imgdc, f);
    TEXTMETRIC tm;
    int d;
    BitBlt(g_imgdc, 0, 0, g_imgw, g_imgh, g_undodc, 0, 0, SRCCOPY);
    GetTextMetrics(g_imgdc, &tm);
    SetBkMode(g_imgdc, TRANSPARENT);
    if (outline) {
        for (d = 0; d < 9; d++)
            if (d != 4)
                draw_lines(g_imgdc, d % 3 - 1, d / 3 - 1, pb_fg(), tm.tmHeight);
        draw_lines(g_imgdc, 0, 0, pb_bg(), tm.tmHeight);
    } else {
        if (shadow)
            draw_lines(g_imgdc, 1, 1, pb_bg(), tm.tmHeight);
        draw_lines(g_imgdc, 0, 0, pb_fg(), tm.tmHeight);
    }
    SelectObject(g_imgdc, of);
    DeleteObject(f);
    InvalidateRect(g_paint, NULL, FALSE);
}

/**
 * @brief Fixes the text into the picture (it already is: the typing ends).
 */
void text_commit(void)
{
    if (!typing)
        return;
    typing = FALSE;
    len = 0;
    DestroyCaret();
}

/**
 * @brief The caret after the text's last character.
 */
static void caret(void)
{
    HDC dc = GetDC(g_paint);
    HFONT f = make_font(), of = SelectObject(dc, f);
    TEXTMETRIC tm;
    int i, start = 0, row = 0, x;
    for (i = 0; i < len; i++)
        if (buf[i] == '\r') {
            start = i + 1;
            row++;
        }
    GetTextMetrics(dc, &tm);
    x = LOWORD(GetTextExtent(dc, buf + start, len - start));
    CreateCaret(g_paint, 0, 1, tm.tmHeight);
    SetCaretPos(at.x + x - GetScrollPos(g_paint, SB_HORZ),
                at.y + row * tm.tmHeight - GetScrollPos(g_paint, SB_VERT));
    ShowCaret(g_paint);
    SelectObject(dc, of);
    DeleteObject(f);
    ReleaseDC(g_paint, dc);
}

/**
 * @brief A click with the Text tool: the text before it fixed, new text
 *        to start there.
 * @param p the point (picture coordinates)
 */
void text_click(POINT p)
{
    text_commit();
    pb_undo_save();
    typing = TRUE;
    at = p;
    len = 0;
    SetFocus(g_paint);
    caret();
}

/**
 * @brief A character typed on the canvas.
 * @param c the character
 */
void text_char(UINT c)
{
    if (!typing)
        return;
    if (c == 8) {
        if (len)
            len--;
    } else if (c == '\r' || c >= ' ') {
        if (len < (int)sizeof buf - 1)
            buf[len++] = (char)c;
    } else
        return;
    redraw();
    caret();
}

/**
 * @brief The Text menu's commands.
 * @param id the command
 */
void text_command(UINT id)
{
    HMENU m = GetMenu(g_frame);
    switch (id) {
    case CMD_REGULAR: bold = italic = underline = outline = shadow = FALSE; break;
    case CMD_BOLD: bold = !bold; break;
    case CMD_ITALIC: italic = !italic; break;
    case CMD_UNDERLINE: underline = !underline; break;
    case CMD_OUTLINE: outline = !outline; shadow = FALSE; break;
    case CMD_SHADOW: shadow = !shadow; outline = FALSE; break;
    case CMD_FONTS: {
        CHOOSEFONT cf;
        LOGFONT f = lf;
        if (!f.lfFaceName[0]) {
            HFONT t = make_font();
            GetObject(t, sizeof f, &f);
            DeleteObject(t);
        }
        pb_zero(&cf, sizeof cf);
        cf.lStructSize = sizeof cf;
        cf.hwndOwner = g_frame;
        cf.lpLogFont = &f;
        cf.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT;
        if (!ChooseFont(&cf))
            return;
        lf = f;
        bold = f.lfWeight >= FW_BOLD;
        italic = f.lfItalic != 0;
        underline = f.lfUnderline != 0;
        lf.lfWeight = FW_NORMAL;
        lf.lfItalic = lf.lfUnderline = 0;
        break;
    }
    }
    CheckMenuItem(m, CMD_REGULAR, MF_BYCOMMAND |
                  (!bold && !italic && !underline && !outline && !shadow ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(m, CMD_BOLD, MF_BYCOMMAND | (bold ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(m, CMD_ITALIC, MF_BYCOMMAND | (italic ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(m, CMD_UNDERLINE, MF_BYCOMMAND | (underline ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(m, CMD_OUTLINE, MF_BYCOMMAND | (outline ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(m, CMD_SHADOW, MF_BYCOMMAND | (shadow ? MF_CHECKED : MF_UNCHECKED));
    if (typing) {
        redraw();
        caret();
    }
}

/* ---- the curve ---- */

static int curve_step;                  /**< 0 none, 1 the line drawn, 2 the first bend done */
static POINT cp[4];                     /**< start, first control, second control, end */

/**
 * @brief The curve as it now is, over the picture as it was before it.
 */
static void curve_draw(void)
{
    POINT pts[33];
    HPEN pen = CreatePen(PS_SOLID, pb_width(), pb_fg()), op;
    int i;
    BitBlt(g_imgdc, 0, 0, g_imgw, g_imgh, g_undodc, 0, 0, SRCCOPY);
    for (i = 0; i <= 32; i++) {
        long t = i, u = 32 - i;
        /* a cubic in fixed point: (u^3 P0 + 3u^2t P1 + 3ut^2 P2 + t^3 P3) / 32^3 */
        long a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
        pts[i].x = (int)((a * cp[0].x + b * cp[1].x + c * cp[2].x + d * cp[3].x) / 32768L);
        pts[i].y = (int)((a * cp[0].y + b * cp[1].y + c * cp[2].y + d * cp[3].y) / 32768L);
    }
    op = SelectObject(g_imgdc, pen);
    Polyline(g_imgdc, pts, 33);
    SelectObject(g_imgdc, op);
    DeleteObject(pen);
    InvalidateRect(g_paint, NULL, FALSE);
}

/**
 * @brief The Curve tool's mouse.
 * @param msg the message (button down, move, button up)
 * @param p   the point (picture coordinates)
 * @param held a button is held
 */
void curve_mouse(UINT msg, POINT p, BOOL held)
{
    if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN) {
        if (curve_step == 0) {
            pb_undo_save();
            cp[0] = cp[1] = cp[2] = cp[3] = p;
        }
        return;
    }
    if (msg == WM_MOUSEMOVE) {
        if (!held)
            return;
        if (curve_step == 0)
            cp[3] = cp[2] = p;          /* (the line: both controls at the end) */
        else if (curve_step == 1)
            cp[1] = cp[2] = p;
        else
            cp[2] = p;
        if (curve_step == 0)
            cp[1] = cp[0];
        curve_draw();
        return;
    }
    /* a button up: the next step, or the curve done */
    if (curve_step == 0) {
        cp[3] = p;
        cp[1] = cp[0];
        cp[2] = cp[3];
    } else if (curve_step == 1)
        cp[1] = cp[2] = p;
    else
        cp[2] = p;
    curve_draw();
    curve_step = (curve_step + 1) % 3;
}

/**
 * @brief Ends a curve half drawn as it is.
 */
void curve_cancel(void)
{
    curve_step = 0;
}
