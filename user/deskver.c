/**
 * @file deskver.c
 * @brief The version stamp on the desktop (a w16 extension).
 *
 * In the style of Windows 3.0's debug pre-release builds (a screenshot the
 * user supplied: white bold italic text in the desktop's bottom right
 * corner, "... Mode Windows v3.0 Debug Release 1.33"), the desktop shows
 * "<Mode> Mode w16 v<version> Debug Release <build>": the mode from
 * GetWinFlags, w16's version from the VERSION file and the build's git
 * commit (build/w16ver.h, made by the Makefile). Windows 3.1 has no such
 * text: [w16] DesktopVersion=0 in SYSTEM.INI (read at start-up) turns it
 * off, and none of this runs (ARCHITECTURE.md 6.8).
 *
 * The drawing is w16's own: the System font (bold), slanted one pixel for
 * every DV_SLANT rows above the cell's bottom row (italic made here, as
 * neither GDI need simulate it for a raster font), a black shadow one
 * pixel right and down, then the text in white, both transparent. The
 * slanted text is made once, as a monochrome bitmap, the first time the
 * desktop is painted; each paint that reaches the stamp (WM_ERASEBKGND,
 * after the background, so under every window and clipped to the region
 * being painted) blits it twice. tools/deskstamp.py draws the same for
 * tests/boottest.sh's case deskver: keep the constants equal.
 */
#include "user.h"
#include "w16ver.h"

/** Rows per pixel of slant. */
#define DV_SLANT    3
/** The box (text and shadow) from the right of the screen. */
#define DV_MARGINX  4
/** The box from the bottom of the screen. */
#define DV_MARGINY  2
/** The shadow's distance from the text, right and down. */
#define DV_SHADOW   1

#define DV_WHITE    RGB(255, 255, 255)
#define DV_BLACK    RGB(0, 0, 0)

/** The stamp is to be drawn: [w16] DesktopVersion, until making it fails. */
static BOOL dv_on = TRUE;
/** The slanted text, 1 = ink; 0 until it is first needed. */
static HBITMAP dv_bm;
/** The bitmap's size; the width includes the slant. */
static int dv_cx, dv_cy;

/** @brief Reads [w16] DesktopVersion (SYSTEM.INI; default 1) at start-up. */
void deskver_init(void)
{
    dv_on = GetPrivateProfileInt("w16", "DesktopVersion", 1, "SYSTEM.INI") != 0;
}

/**
 * @brief Builds the stamp's text, "<Mode> Mode w16 v<version> Debug Release <build>".
 * @param text receives it
 * @param size the room there, its NUL included
 * @return its length
 */
static int dv_text(char *text, int size)
{
    DWORD flags = GetWinFlags();
    int n;
    lstr_cpyn(text, !(flags & WF_PMODE) ? "Real" : (flags & WF_ENHANCED) ? "386 Enhanced" : "Standard", size);
    n = lstr_len(text);
    lstr_cpyn(text + n, " Mode w16 " W16_VNAME " Debug Release " W16_BUILD, size - n);
    return n + lstr_len(text + n);
}

/**
 * @brief Copies upright text slanted: the bottom DV_SLANT rows stay, each
 *        DV_SLANT rows above them go one pixel further right.
 * @param to   a DC with the slanted text's bitmap, dv_cx by dv_cy
 * @param from a DC with the upright text's bitmap
 * @param cx   the upright text's width
 */
static void dv_slant(HDC to, HDC from, int cx)
{
    int bottom, shift, rows;
    PatBlt(to, 0, 0, dv_cx, dv_cy, BLACKNESS);
    for (bottom = dv_cy, shift = 0; bottom > 0; bottom -= rows, shift++) {
        rows = min(bottom, DV_SLANT);
        BitBlt(to, shift, bottom - rows, cx, rows, from, 0, bottom - rows, SRCCOPY);
    }
}

/**
 * @brief Draws the text upright into a bitmap of its own and from there
 *        slanted into dv_bm; sets dv_cx and dv_cy.
 * @param up    a memory DC for the upright text
 * @param slant a memory DC for the slanted text
 * @return FALSE when there is no memory; dv_bm is 0 then
 */
static BOOL dv_draw(HDC up, HDC slant)
{
    char text[80];
    int n = dv_text(text, sizeof text), cx;
    HFONT font = SelectObject(up, GetStockObject(SYSTEM_FONT));
    DWORD ext = GetTextExtent(up, text, n);
    HBITMAP bm, old_up, old_slant;

    cx = LOWORD(ext);
    dv_cy = HIWORD(ext);
    dv_cx = cx + (dv_cy - 1) / DV_SLANT;
    bm = CreateBitmap(cx, dv_cy, 1, 1, NULL);
    if (bm)
        dv_bm = CreateBitmap(dv_cx, dv_cy, 1, 1, NULL);
    if (dv_bm) {
        old_up = SelectObject(up, bm);
        old_slant = SelectObject(slant, dv_bm);
        SetTextColor(up, DV_WHITE);     /* ink 1 on 0 */
        SetBkColor(up, DV_BLACK);
        SetBkMode(up, OPAQUE);
        TextOut(up, 0, 0, text, n);
        dv_slant(slant, up, cx);
        SelectObject(slant, old_slant);
        SelectObject(up, old_up);
    }
    SelectObject(up, font);
    if (bm)
        DeleteObject(bm);
    return dv_bm != 0;
}

/**
 * @brief Makes the slanted text's bitmap, dv_bm.
 * @param hdc the desktop's DC
 * @return FALSE when there is no memory
 */
static BOOL dv_make(HDC hdc)
{
    HDC up = CreateCompatibleDC(hdc), slant = CreateCompatibleDC(hdc);
    BOOL ok = up && slant && dv_draw(up, slant);
    if (slant)
        DeleteDC(slant);
    if (up)
        DeleteDC(up);
    if (ok)                 /* USER's, not the task's that painted the desktop first */
        G_MAKEOBJECTPRIVATE(dv_bm, TRUE);
    return ok;
}

/**
 * @brief Draws the shadow and the text, both transparent. A monochrome
 *        source's 1 bits take the background colour and its 0 bits the
 *        text colour: the shadow ANDs black where the ink is and white
 *        elsewhere, the text ORs white where the ink is and black elsewhere.
 * @param hdc the desktop's DC; its colours are left as they were
 * @param mem a memory DC with dv_bm in it
 * @param x   the text's place
 * @param y
 */
static void dv_blit(HDC hdc, HDC mem, int x, int y)
{
    COLORREF text = SetTextColor(hdc, DV_WHITE), bk = SetBkColor(hdc, DV_BLACK);
    BitBlt(hdc, x + DV_SHADOW, y + DV_SHADOW, dv_cx, dv_cy, mem, 0, 0, SRCAND);
    SetTextColor(hdc, DV_BLACK);
    SetBkColor(hdc, DV_WHITE);
    BitBlt(hdc, x, y, dv_cx, dv_cy, mem, 0, 0, SRCPAINT);
    SetTextColor(hdc, text);
    SetBkColor(hdc, bk);
}

/**
 * @brief Draws the stamp, from the desktop's WM_ERASEBKGND after the
 *        background. Nothing is done when the region being painted does not
 *        reach it: most paints of the desktop, a window moved or closed
 *        elsewhere. When the bitmap cannot be made it is not tried again.
 * @param hdc the desktop's DC, clipped to that region
 * @param rc  its client rectangle, the screen
 */
void deskver_paint(HDC hdc, const RECT *rc)
{
    RECT box;
    HDC mem;
    HBITMAP old;

    if (!dv_on)
        return;
    if (!dv_bm && !dv_make(hdc)) {
        dv_on = FALSE;
        return;
    }
    box.right = rc->right - DV_MARGINX;
    box.bottom = rc->bottom - DV_MARGINY;
    box.left = box.right - (dv_cx + DV_SHADOW);
    box.top = box.bottom - (dv_cy + DV_SHADOW);
    if (!RectVisible(hdc, &box) || !(mem = CreateCompatibleDC(hdc)))
        return;
    old = SelectObject(mem, dv_bm);
    dv_blit(hdc, mem, box.left, box.top);
    SelectObject(mem, old);
    DeleteDC(mem);
}
