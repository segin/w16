/**
 * @file cutout.c
 * @brief w16 Paintbrush: cutouts. The Pick (rectangle) and Scissors
 *        (free-form) tools, moving a cutout, the Pick menu (Flip
 *        Horizontal and Vertical, Inverse, Shrink + Grow, Tilt, Clear)
 *        and Edit's Cut, Copy, Paste, Copy To and Paste From.
 *
 * A selection is a rectangle of the picture, with a monochrome mask for
 * a free-form one (1 inside). Dragging inside it moves it: the first move
 * lifts it (its pixels into the cutout bitmap, the hole filled with the
 * background colour, the picture with the hole kept as the base); each
 * move puts the base back and stamps the cutout at the new place. The left
 * button moves it transparently (its pixels of the background colour let
 * the picture show through), the right one opaquely; with Shift held the
 * base is not put back, so copies are left along the way (a sweep). A
 * click outside the selection, another tool or another command drops it.
 * Shrink + Grow and Tilt make copies of the cutout in a rectangle dragged
 * next (stretched, or sheared by the drag's width from the top row to the
 * bottom), the original area cleared first when Pick > Clear is checked.
 * The clipboard gets CF_BITMAP.
 * UNVERIFIED (not compared with 3.1's yet): the selection's outline, a
 * pasted cutout's place (here the visible part's top left), Tilt's
 * direction.
 */
#include "pbrush.h"

static RECT sel;                        /**< the selection (picture coordinates), empty: none */
static HBITMAP mask;                    /**< a free-form selection's mask (mono), or 0 */
static HBITMAP cutbm;                   /**< the lifted cutout, or 0 */
static HBITMAP base;                    /**< the picture with the hole */
static BOOL floating;                   /**< the cutout is lifted */
static BOOL selecting, moving, opaque;
static POINT anchor, lastp;
static POINT lasso[512];
static int nlasso;
static int mode;                        /**< 0, CMD_SHRINKGROW or CMD_TILT: the next drag's use */
static BOOL clear_first;                /**< Pick > Clear */

#define W (sel.right - sel.left)
#define H (sel.bottom - sel.top)

/**
 * @brief Whether there is a selection.
 */
BOOL cut_active(void)
{
    return !IsRectEmpty(&sel);
}

/**
 * @brief Draws the selection's outline (dotted) or the lasso so far over
 *        the canvas.
 * @param dc the canvas's DC
 * @param ox its scroll position
 * @param oy
 */
void cut_paint(HDC dc, int ox, int oy)
{
    HPEN pen = CreatePen(PS_DOT, 1, RGB(0, 0, 0)), op = SelectObject(dc, pen);
    HBRUSH ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    int i;
    SetBkColor(dc, RGB(255, 255, 255));
    if (selecting && nlasso > 1) {
        MoveTo(dc, lasso[0].x - ox, lasso[0].y - oy);
        for (i = 1; i < nlasso; i++)
            LineTo(dc, lasso[i].x - ox, lasso[i].y - oy);
    } else if (selecting || cut_active())
        Rectangle(dc, sel.left - ox, sel.top - oy, sel.right - ox, sel.bottom - oy);
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(pen);
}

/**
 * @brief A memory DC with a bitmap selected (end with dc_end).
 */
static HDC dc_with(HBITMAP bm, HBITMAP *old)
{
    HDC dc = CreateCompatibleDC(g_imgdc);
    *old = SelectObject(dc, bm);
    return dc;
}

static void dc_end(HDC dc, HBITMAP old)
{
    SelectObject(dc, old);
    DeleteDC(dc);
}

/**
 * @brief The mask of what a stamp draws: the free-form mask (or all of
 *        the rectangle) less, for a transparent stamp, the cutout's pixels
 *        of the background colour.
 * @return a monochrome bitmap W by H (delete it)
 */
static HBITMAP stamp_mask(HDC cut, BOOL transparent)
{
    HBITMAP m = CreateBitmap(W, H, 1, 1, 0), om, mo;
    HDC md = dc_with(m, &om);
    PatBlt(md, 0, 0, W, H, WHITENESS);
    if (mask) {
        HDC xd = dc_with(mask, &mo);
        BitBlt(md, 0, 0, W, H, xd, 0, 0, SRCCOPY);
        dc_end(xd, mo);
    }
    if (transparent) {
        /* the cutout to monochrome: its background-coloured pixels 1 */
        HBITMAP b = CreateBitmap(W, H, 1, 1, 0), ob;
        HDC bd = dc_with(b, &ob);
        SetBkColor(cut, GetNearestColor(cut, pb_bg()));
        BitBlt(bd, 0, 0, W, H, cut, 0, 0, SRCCOPY);
        BitBlt(md, 0, 0, W, H, bd, 0, 0, 0x00220326L);      /* D and not S */
        dc_end(bd, ob);
        DeleteObject(b);
    }
    dc_end(md, om);
    return m;
}

/**
 * @brief Stamps the cutout at x, y (stretched to w by h; sheared by
 *        tilt pixels from the top row to the bottom one) into the picture.
 */
static void stamp(int x, int y, int w, int h, int tilt, BOOL transparent)
{
    HBITMAP oc, om, ot, m, t;
    HDC cd = dc_with(cutbm, &oc), md, td;
    int r;
    m = stamp_mask(cd, transparent);
    md = dc_with(m, &om);
    /* the cutout with what is outside the mask black */
    t = CreateCompatibleBitmap(g_imgdc, W, H);
    td = dc_with(t, &ot);
    BitBlt(td, 0, 0, W, H, cd, 0, 0, SRCCOPY);
    SetBkColor(td, RGB(255, 255, 255));
    SetTextColor(td, RGB(0, 0, 0));
    BitBlt(td, 0, 0, W, H, md, 0, 0, SRCAND);
    SetBkColor(g_imgdc, RGB(255, 255, 255));
    SetTextColor(g_imgdc, RGB(0, 0, 0));
    if (!tilt) {
        StretchBlt(g_imgdc, x, y, w, h, md, 0, 0, W, H, 0x00220326L);
        StretchBlt(g_imgdc, x, y, w, h, td, 0, 0, W, H, SRCPAINT);
    } else
        for (r = 0; r < H; r++) {
            int dx = (int)((long)tilt * r / (H > 1 ? H - 1 : 1));
            BitBlt(g_imgdc, x + dx, y + r, W, 1, md, 0, r, 0x00220326L);
            BitBlt(g_imgdc, x + dx, y + r, W, 1, td, 0, r, SRCPAINT);
        }
    dc_end(td, ot);
    DeleteObject(t);
    dc_end(md, om);
    DeleteObject(m);
    dc_end(cd, oc);
}

/**
 * @brief Fills the selection's area of the picture with the background.
 */
static void clear_area(void)
{
    HBRUSH b = CreateSolidBrush(pb_bg());
    if (mask) {
        HBITMAP om, ot, t = CreateCompatibleBitmap(g_imgdc, W, H);
        HDC md = dc_with(mask, &om), td = dc_with(t, &ot);
        RECT r;
        SetRect(&r, 0, 0, W, H);
        FillRect(td, &r, b);
        SetBkColor(td, RGB(255, 255, 255));
        SetTextColor(td, RGB(0, 0, 0));
        BitBlt(td, 0, 0, W, H, md, 0, 0, SRCAND);
        SetBkColor(g_imgdc, RGB(255, 255, 255));
        SetTextColor(g_imgdc, RGB(0, 0, 0));
        BitBlt(g_imgdc, sel.left, sel.top, W, H, md, 0, 0, 0x00220326L);
        BitBlt(g_imgdc, sel.left, sel.top, W, H, td, 0, 0, SRCPAINT);
        dc_end(td, ot);
        DeleteObject(t);
        dc_end(md, om);
    } else
        FillRect(g_imgdc, &sel, b);
    DeleteObject(b);
}

/**
 * @brief The selection's pixels into the cutout bitmap (not lifted).
 */
static void take(void)
{
    HBITMAP oc;
    HDC cd;
    if (cutbm)
        DeleteObject(cutbm);
    cutbm = CreateCompatibleBitmap(g_imgdc, W, H);
    cd = dc_with(cutbm, &oc);
    BitBlt(cd, 0, 0, W, H, g_imgdc, sel.left, sel.top, SRCCOPY);
    dc_end(cd, oc);
}

/**
 * @brief Lifts the selection: its pixels taken, the hole filled, the base
 *        kept.
 */
static void lift(void)
{
    HBITMAP ob;
    HDC bd;
    pb_undo_save();
    take();
    clear_area();
    if (base)
        DeleteObject(base);
    base = CreateCompatibleBitmap(g_imgdc, g_imgw, g_imgh);
    bd = dc_with(base, &ob);
    BitBlt(bd, 0, 0, g_imgw, g_imgh, g_imgdc, 0, 0, SRCCOPY);
    dc_end(bd, ob);
    floating = TRUE;
}

/**
 * @brief Puts the base back into the picture.
 */
static void restore_base(void)
{
    HBITMAP ob;
    HDC bd = dc_with(base, &ob);
    BitBlt(g_imgdc, 0, 0, g_imgw, g_imgh, bd, 0, 0, SRCCOPY);
    dc_end(bd, ob);
}

/**
 * @brief Drops the selection (a floating cutout stays where it was put).
 */
void cut_commit(void)
{
    if (mask)
        DeleteObject(mask);
    if (cutbm)
        DeleteObject(cutbm);
    if (base)
        DeleteObject(base);
    mask = cutbm = base = 0;
    floating = selecting = moving = FALSE;
    mode = 0;
    SetRectEmpty(&sel);
    if (g_paint)
        InvalidateRect(g_paint, NULL, FALSE);
    if (g_frame)
        EnableMenuItem(GetMenu(g_frame), 4, MF_BYPOSITION | MF_GRAYED), DrawMenuBar(g_frame);
}

/**
 * @brief The selection made: the Pick menu enabled.
 */
static void selected(void)
{
    EnableMenuItem(GetMenu(g_frame), 4, MF_BYPOSITION | MF_ENABLED);
    DrawMenuBar(g_frame);
    InvalidateRect(g_paint, NULL, FALSE);
}

/**
 * @brief The lasso closed: its bounding box the selection, the polygon its
 *        mask.
 */
static void lasso_done(void)
{
    HBITMAP om;
    HDC md;
    HRGN rgn;
    int i, x0 = 32767, y0 = 32767, x1 = -32767, y1 = -32767;
    for (i = 0; i < nlasso; i++) {
        if (lasso[i].x < x0) x0 = lasso[i].x;
        if (lasso[i].y < y0) y0 = lasso[i].y;
        if (lasso[i].x > x1) x1 = lasso[i].x;
        if (lasso[i].y > y1) y1 = lasso[i].y;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= g_imgw) x1 = g_imgw - 1;
    if (y1 >= g_imgh) y1 = g_imgh - 1;
    if (nlasso < 3 || x1 <= x0 || y1 <= y0)
        return;
    SetRect(&sel, x0, y0, x1 + 1, y1 + 1);
    mask = CreateBitmap(W, H, 1, 1, 0);
    md = dc_with(mask, &om);
    PatBlt(md, 0, 0, W, H, BLACKNESS);
    for (i = 0; i < nlasso; i++) {
        lasso[i].x -= x0;
        lasso[i].y -= y0;
    }
    rgn = CreatePolygonRgn(lasso, nlasso, WINDING);
    FillRgn(md, rgn, GetStockObject(WHITE_BRUSH));
    DeleteObject(rgn);
    dc_end(md, om);
    selected();
}

/**
 * @brief The Pick and Scissors tools' mouse (and Shrink + Grow's and
 *        Tilt's drags).
 * @param msg   the message
 * @param p     the point (picture coordinates)
 * @param right the right button
 * @return TRUE when handled
 */
BOOL cut_mouse(UINT msg, POINT p, BOOL right)
{
    switch (msg) {
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
        if (mode && cut_active()) {
            anchor = lastp = p;
            selecting = TRUE;
            return TRUE;
        }
        if (cut_active() && PtInRect(&sel, p)) {
            if (!floating)
                lift();
            moving = TRUE;
            opaque = right;
            anchor = lastp = p;
            return TRUE;
        }
        cut_commit();
        selecting = TRUE;
        anchor = lastp = p;
        nlasso = 0;
        if (g_tool_cur == T_SCISSORS)
            lasso[nlasso++] = p;
        SetRect(&sel, p.x, p.y, p.x, p.y);
        return TRUE;
    case WM_MOUSEMOVE:
        if (moving) {
            int dx = p.x - lastp.x, dy = p.y - lastp.y;
            if (!(GetKeyState(VK_SHIFT) & 0x8000))
                restore_base();
            OffsetRect(&sel, dx, dy);
            stamp(sel.left, sel.top, W, H, 0, !opaque);
            lastp = p;
            InvalidateRect(g_paint, NULL, FALSE);
            return TRUE;
        }
        if (selecting) {
            if (mode || g_tool_cur == T_PICK) {
                /* the Pick tool's sweep takes both end pixels: 100 to 180
                   and 80 to 140 cut 81 by 61 on Windows 3.1 (tests/scripts/
                   pbrush/pbclip.txt, its CF_BITMAP and link items) */
                int inc = mode ? 0 : 1;
                SetRect(&sel, anchor.x < p.x ? anchor.x : p.x, anchor.y < p.y ? anchor.y : p.y,
                        (anchor.x < p.x ? p.x : anchor.x) + inc, (anchor.y < p.y ? p.y : anchor.y) + inc);
                if (mode) {
                    /* (the cutout's own rectangle is kept: draw the drag's) */
                }
            } else if (nlasso < 511)
                lasso[nlasso++] = p;
            lastp = p;
            InvalidateRect(g_paint, NULL, FALSE);
            return TRUE;
        }
        return FALSE;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
        if (moving) {
            moving = FALSE;
            return TRUE;
        }
        if (!selecting)
            return FALSE;
        selecting = FALSE;
        if (mode) {
            /* Shrink + Grow, Tilt: the copy into the dragged rectangle */
            RECT d;
            SetRect(&d, anchor.x < p.x ? anchor.x : p.x, anchor.y < p.y ? anchor.y : p.y,
                    anchor.x < p.x ? p.x : anchor.x, anchor.y < p.y ? p.y : anchor.y);
            if (!cutbm)
                take();
            pb_undo_save();
            if (clear_first)
                clear_area();
            if (mode == CMD_SHRINKGROW && d.right > d.left && d.bottom > d.top)
                stamp(d.left, d.top, d.right - d.left, d.bottom - d.top, 0, FALSE);
            else if (mode == CMD_TILT)
                stamp(anchor.x, anchor.y, W, H, p.x - anchor.x, FALSE);
            InvalidateRect(g_paint, NULL, FALSE);
            return TRUE;
        }
        if (g_tool_cur == T_SCISSORS) {
            SetRectEmpty(&sel);
            lasso_done();
        } else {
            RECT all;
            SetRect(&all, 0, 0, g_imgw, g_imgh);
            IntersectRect(&sel, &sel, &all);
            if (W > 1 && H > 1)
                selected();
            else
                SetRectEmpty(&sel);
        }
        InvalidateRect(g_paint, NULL, FALSE);
        return TRUE;
    }
    return FALSE;
}

/**
 * @brief A bitmap made a floating cutout at x, y (Paste, Paste From).
 */
void cut_paste_bitmap(HBITMAP bm, int w, int h, int x, int y)
{
    HBITMAP ob;
    HDC bd;
    cut_commit();
    pb_undo_save();
    SetRect(&sel, x, y, x + w, y + h);
    cutbm = bm;
    base = CreateCompatibleBitmap(g_imgdc, g_imgw, g_imgh);
    bd = dc_with(base, &ob);
    BitBlt(bd, 0, 0, g_imgw, g_imgh, g_imgdc, 0, 0, SRCCOPY);
    dc_end(bd, ob);
    floating = TRUE;
    stamp(x, y, w, h, 0, FALSE);
    g_tool_cur = T_PICK;
    InvalidateRect(g_tool, NULL, FALSE);
    selected();
}

/**
 * @brief The selection's pixels as a new bitmap (the clipboard's copy).
 */
static HBITMAP copy_bitmap(void)
{
    HBITMAP bm = CreateCompatibleBitmap(g_imgdc, W, H), ob;
    HDC d = dc_with(bm, &ob);
    BitBlt(d, 0, 0, W, H, g_imgdc, sel.left, sel.top, SRCCOPY);
    dc_end(d, ob);
    return bm;
}

/**
 * @brief The Pick menu's and Edit's commands on the cutout.
 * @param id the command
 */
void cut_command(UINT id)
{
    switch (id) {
    case CMD_COPY:
    case CMD_CUT:
        if (!cut_active() || !OpenClipboard(g_frame))
            return;
        EmptyClipboard();
        SetClipboardData(CF_BITMAP, copy_bitmap());
        {
            RECT r;
            SetRect(&r, sel.left, sel.top, sel.left + W, sel.top + H);
            ole_copy_cutout(&r);        /* 3.1's other formats, links (ole.c) */
        }
        CloseClipboard();
        if (id == CMD_CUT) {
            pb_undo_save();
            clear_area();
            cut_commit();
        }
        return;
    case CMD_PASTE: {
        HBITMAP src, dst, os, od;
        BITMAP b;
        HDC sd, dd;
        int ox = 0, oy = 0;
        if (!OpenClipboard(g_frame))
            return;
        src = GetClipboardData(CF_BITMAP);
        if (!src || !GetObject(src, sizeof b, &b)) {
            CloseClipboard();
            return;
        }
        /* a copy of the clipboard's bitmap, compatible with the picture */
        dst = CreateCompatibleBitmap(g_imgdc, b.bmWidth, b.bmHeight);
        sd = dc_with(src, &os);
        dd = dc_with(dst, &od);
        BitBlt(dd, 0, 0, b.bmWidth, b.bmHeight, sd, 0, 0, SRCCOPY);
        dc_end(dd, od);
        dc_end(sd, os);
        CloseClipboard();
        ox = GetScrollPos(g_paint, SB_HORZ);
        oy = GetScrollPos(g_paint, SB_VERT);
        cut_paste_bitmap(dst, b.bmWidth, b.bmHeight, ox, oy);
        return;
    }
    case CMD_COPYTO: {
        OPENFILENAME of;
        char f[144];
        HBITMAP bm;
        if (!cut_active())
            return;
        f[0] = 0;
        pb_zero(&of, sizeof of);
        of.lStructSize = sizeof of;
        of.hwndOwner = g_frame;
        of.lpstrFilter = FT_FILTER;
        of.nFilterIndex = (g_ftype == FT_MSP ? FT_BMP4 : g_ftype) + 1;
        of.lpstrFile = f;
        of.nMaxFile = sizeof f;
        of.lpstrDefExt = of.nFilterIndex == FT_PCX + 1 ? "pcx" : "bmp";
        of.lpstrTitle = "Copy To";
        of.Flags = OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT;
        if (!GetSaveFileName(&of))
            return;
        bm = copy_bitmap();
        if (!file_save_bitmap(f, g_imgdc, bm, W, H, (int)of.nFilterIndex - 1))
            MessageBox(g_frame, "Cannot save the file.", "Paintbrush", MB_OK | MB_ICONEXCLAMATION);
        DeleteObject(bm);
        return;
    }
    case CMD_PASTEFROM: {
        OPENFILENAME of;
        char f[144];
        HBITMAP bm;
        int w, h;
        f[0] = 0;
        pb_zero(&of, sizeof of);
        of.lStructSize = sizeof of;
        of.hwndOwner = g_frame;
        of.lpstrFilter = "Bitmap files (*.BMP)\0*.bmp\0PCX files (*.PCX)\0*.pcx\0";
        of.lpstrFile = f;
        of.nMaxFile = sizeof f;
        of.lpstrTitle = "Paste From";
        of.Flags = OFN_HIDEREADONLY | OFN_FILEMUSTEXIST;
        if (!GetOpenFileName(&of))
            return;
        bm = file_load_bitmap(f, &w, &h);
        if (!bm) {
            MessageBox(g_frame, "Cannot read this file.", "Paintbrush", MB_OK | MB_ICONEXCLAMATION);
            return;
        }
        cut_paste_bitmap(bm, w, h, GetScrollPos(g_paint, SB_HORZ), GetScrollPos(g_paint, SB_VERT));
        return;
    }
    case CMD_FLIPH:
    case CMD_FLIPV:
    case CMD_INVERSE: {
        HBITMAP oc;
        HDC cd;
        if (!cut_active())
            return;
        if (!floating)
            lift();
        cd = dc_with(cutbm, &oc);
        if (id == CMD_INVERSE)
            PatBlt(cd, 0, 0, W, H, DSTINVERT);
        else if (id == CMD_FLIPH)
            StretchBlt(cd, W - 1, 0, -W, H, cd, 0, 0, W, H, SRCCOPY);
        else
            StretchBlt(cd, 0, H - 1, W, -H, cd, 0, 0, W, H, SRCCOPY);
        dc_end(cd, oc);
        if (mask && id != CMD_INVERSE) {
            HBITMAP om;
            HDC md = dc_with(mask, &om);
            if (id == CMD_FLIPH)
                StretchBlt(md, W - 1, 0, -W, H, md, 0, 0, W, H, SRCCOPY);
            else
                StretchBlt(md, 0, H - 1, W, -H, md, 0, 0, W, H, SRCCOPY);
            dc_end(md, om);
        }
        restore_base();
        stamp(sel.left, sel.top, W, H, 0, FALSE);
        InvalidateRect(g_paint, NULL, FALSE);
        return;
    }
    case CMD_SHRINKGROW:
    case CMD_TILT:
        mode = mode == (int)id ? 0 : (int)id;
        CheckMenuItem(GetMenu(g_frame), CMD_SHRINKGROW, MF_BYCOMMAND | (mode == CMD_SHRINKGROW ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(GetMenu(g_frame), CMD_TILT, MF_BYCOMMAND | (mode == CMD_TILT ? MF_CHECKED : MF_UNCHECKED));
        return;
    case CMD_CLEAR:
        clear_first = !clear_first;
        CheckMenuItem(GetMenu(g_frame), CMD_CLEAR, MF_BYCOMMAND | (clear_first ? MF_CHECKED : MF_UNCHECKED));
        return;
    }
}
