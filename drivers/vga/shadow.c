/**
 * @file shadow.c
 * @brief The 16-colour screen drawn in ordinary memory (VGA.DRV, and
 * SVGA.DRV's planar modes; README.md, "The screen in memory").
 *
 * A VGA's memory is slow to write and much slower to read, and in a virtual
 * machine every access, and every port, leaves the machine. So all drawing
 * goes to a bitmap in memory laid out as GDI's colour bitmaps are (the
 * drawing code for those does it all), and what an operation changed is
 * noted for each line. At its end the screen gets it: those four-byte
 * groups that differ from a second copy, which holds what the screen shows;
 * planes that are the same in the part changed (text on white, say) are
 * written at once, plain fills by the VGA itself. The screen is never read.
 *
 * The cursor is only on the screen, over what the second copy says
 * (cursor.c). It comes at interrupt time: busy is set while the screen is
 * written.
 *
 * Without the memory for both copies, on an 80286, in Standard mode with
 * little memory, or with SYSTEM.INI [w16] ShadowScreen=0 the drawing code
 * uses the screen itself, as before.
 */
#include "vga.h"

WORD __far __pascal GlobalAlloc(WORD flags, DWORD size);
void __far * __far __pascal GlobalLock(WORD h);
WORD __far __pascal GlobalFree(WORD h);
WORD __far __pascal GlobalPageLock(WORD sel);
DWORD __far __pascal GetFreeSpace(WORD flags);

/* entry.asm: n groups of four bytes, each in one access; filled with ones */
void __cdecl __far copy4(void __far *d, const void __far *s, WORD n);
void __cdecl __far ones4(void __far *d, WORD n);

BYTE shadow;                            /* in use */
static WORD back, front;                /* the copies' first selectors */
static WORD perseg;                     /* lines in a segment */
static BYTE lo[SHADOW_LINES], hi[SHADOW_LINES];     /* bytes of each line changed: lo > hi none */
static int top = SHADOW_LINES, bottom = -1;         /* the lines that have some */
static BYTE hint;                       /* all that is noted is one plain rectangle: */
static int hx0, hy0, hx1, hy1, hc;

static BYTE __far *line_of(WORD sel, int y, int plane)
{
    WORD seg = (WORD)y / perseg, row = (WORD)y % perseg;
    return (BYTE __far *)MK_FP(sel + seg * ahincr, (row * 4 + plane) * SCR_WB);
}

/** @brief What the screen shows: line y of a plane. */
BYTE __far *shadow_shown(int y, int plane) { return line_of(front, y, plane); }

static WORD copy_alloc(void)
{
    WORD h = GlobalAlloc(0x2000, (DWORD)((SCR_H + perseg - 1) / perseg) << 16);     /* GMEM_FIXED | GMEM_SHARE */
    WORD sel = h ? SELECTOROF(GlobalLock(h)) : 0;
    if (sel && (winflags & WF_ENHANCED))
        GlobalPageLock(sel);            /* (the cursor reads it at interrupt time) */
    return sel;
}

/** @brief Both copies black, as a mode just set is; made the first time. */
void shadow_start(void)
{
    static BYTE tried;
    int y;
    if (!tried) {
        tried = 1;
        perseg = (WORD)(0x10000L / (4 * SCR_WB));
        if ((winflags & 0x0C) && SCR_H <= SHADOW_LINES &&       /* a 386 or later */
            GetPrivateProfileInt("w16", "ShadowScreen", 1, "SYSTEM.INI") &&
            ((winflags & WF_ENHANCED) || GetFreeSpace(0) > 0x300000L) &&
            (back = copy_alloc()) != 0) {
            front = copy_alloc();
            if (!front)
                GlobalFree(back);
        }
    }
    shadow = front != 0;
    if (!shadow)
        return;
    for (y = 0; y < SCR_H; y++) {
        memsetf(line_of(back, y, 0), 0, 4 * SCR_WB);
        memsetf(line_of(front, y, 0), 0, 4 * SCR_WB);
        lo[y] = 0xFF;
        hi[y] = 0;
    }
    top = SHADOW_LINES;
    bottom = -1;
    hint = 0;
}

/** @brief The screen as a surface: the bitmap that is drawn on. */
void shadow_surf(SURF *s)
{
    s->screen = 0;
    s->shown = 1;
    s->sel = back;
    s->off = 0;
    s->scanseg = perseg;
    s->segincr = ahincr;
    s->fill = 0;
}

/** @brief Pixels [x0, x1) x [y0, y1), on the screen, have been (or will be) drawn. */
void shadow_mark(int x0, int y0, int x1, int y1)
{
    BYTE a = (BYTE)(x0 >> 3), b = (BYTE)((x1 - 1) >> 3);
    int y;
    hint = 0;
    if (y0 < top)
        top = y0;
    if (y1 - 1 > bottom)
        bottom = y1 - 1;
    for (y = y0; y < y1; y++) {
        if (a < lo[y])
            lo[y] = a;
        if (b > hi[y])
            hi[y] = b;
    }
}

/** @brief The same, all in colour c. */
void shadow_mark_plain(int x0, int y0, int x1, int y1, int c)
{
    int first = bottom < 0;
    shadow_mark(x0, y0, x1, y1);
    if (first) {
        hint = 1;
        hx0 = x0; hy0 = y0; hx1 = x1; hy1 = y1;
        hc = c;
    }
}

/** @brief The planes that hold the same in the part noted, as map masks: with[p] for
 * the first of them, 0 for those with an earlier one. */
static void group(BYTE with[4])
{
    int p, q, y, w;
    for (p = 0; p < 4; p++)
        with[p] = (BYTE)(1 << p);
    for (p = 1; p < 4; p++)
        for (q = 0; q < p; q++) {
            if (!with[q])
                continue;
            for (y = top; y <= bottom; y++) {
                const WORD __far *a, *b;
                if (lo[y] > hi[y])
                    continue;
                a = (const WORD __far *)(line_of(back, y, p) + (lo[y] & ~3));
                b = (const WORD __far *)(line_of(back, y, q) + (lo[y] & ~3));
                for (w = ((hi[y] >> 2) - (lo[y] >> 2) + 1) * 2; w; w--)
                    if (*a++ != *b++)
                        break;
                if (w)
                    break;
            }
            if (y > bottom) {
                with[q] |= with[p];
                with[p] = 0;
                break;
            }
        }
}

/** @brief Line y, groups of four bytes [g0, g1], of the planes in mask: the
 * ones that changed go to the screen (the map mask is set). */
static void send(int y, int g0, int g1, int plane, BYTE mask)
{
    const DWORD __far *b = (const DWORD __far *)line_of(back, y, plane);
    DWORD __far *f[4];
    int n = 0, p, g, run = -1;
    BYTE __far *v = (BYTE __far *)MK_FP(vga_sel, (WORD)y * SCR_WB);
    for (p = plane; p < 4; p++)
        if (mask >> p & 1)
            f[n++] = (DWORD __far *)line_of(front, y, p);
    for (g = g0; g <= g1; g++) {
        int differs = 0;
        DWORD d = b[g];
        for (p = 0; p < n; p++)
            if (f[p][g] != d) {
                f[p][g] = d;
                differs = 1;
            }
        if (differs) {
            if (run < 0)
                run = g;
        } else if (run >= 0) {
            copy4(v + run * 4, b + run, g - run);
            run = -1;
        }
    }
    if (run >= 0)
        copy4(v + run * 4, b + run, g - run);
}

/** @brief A plain rectangle's inside, whole groups of four bytes, by the VGA.
 * What is around it is left noted. */
static void plain(void)
{
    int g0 = (hx0 + 31) >> 5, g1 = hx1 >> 5, y, p, g;
    if (g1 - g0 < 2)
        return;
    outw(0x3C4, 0x0F02);
    outw(0x3CE, (WORD)(hc << 8));       /* set/reset: the colour */
    outw(0x3CE, 0x0F01);                /* in all planes */
    for (y = hy0; y < hy1; y++) {
        for (p = 0; p < 4; p++) {       /* (nothing to do where the colour is there already) */
            const DWORD __far *f = (const DWORD __far *)line_of(front, y, p);
            DWORD d = hc >> p & 1 ? 0xFFFFFFFFL : 0;
            for (g = g0; g < g1 && f[g] == d; g++) ;
            if (g < g1)
                break;
        }
        if (p == 4)
            continue;
        ones4((BYTE __far *)MK_FP(vga_sel, (WORD)y * SCR_WB + g0 * 4), g1 - g0);
        for (p = 0; p < 4; p++)
            memsetf(line_of(front, y, p) + g0 * 4, hc >> p & 1 ? 0xFF : 0, (g1 - g0) * 4);
    }
    outw(0x3CE, 0x0001);
}

/** @brief What was noted goes to the screen: a drawing operation ends. */
void shadow_flush(void)
{
    BYTE with[4];
    int p, y, a = 0xFF, b = 0;
    if (bottom < 0)
        return;
    for (y = top; y <= bottom; y++) {
        if (lo[y] < a)
            a = lo[y];
        if (hi[y] > b && lo[y] <= hi[y])
            b = hi[y];
    }
    busy = 1;
    cursor_exclude((a & ~3) << 3, top, ((b | 3) + 1) << 3, bottom + 1);
    if (hint)
        plain();
    group(with);
    for (p = 0; p < 4; p++) {
        if (!with[p])
            continue;
        outw(0x3C4, (WORD)(with[p] << 8) | 0x02);
        for (y = top; y <= bottom; y++)
            if (lo[y] <= hi[y])
                send(y, lo[y] >> 2, hi[y] >> 2, p, with[p]);
    }
    for (y = top; y <= bottom; y++) {
        lo[y] = 0xFF;
        hi[y] = 0;
    }
    top = SHADOW_LINES;
    bottom = -1;
    hint = 0;
    cursor_unexclude();
}

/** @brief The screen has been somebody else's (a DOS program's) and its mode
 * was set again: all of the picture goes there. */
void shadow_again(void)
{
    int p, y;
    if (!shadow)
        return;
    busy = 1;
    for (p = 0; p < 4; p++) {
        outw(0x3C4, (WORD)(0x0100 << p) | 0x02);
        for (y = 0; y < SCR_H; y++)
            copy4(MK_FP(vga_sel, (WORD)y * SCR_WB), line_of(front, y, p), SCR_WB / 4);
    }
    busy = 0;
}

/* ---- the cursor (cursor.c) ---- */

/** @brief Four planes of rows lines of eight bytes, from byte column col
 * (a multiple of 4; may be off the screen) and line y on, to the screen. */
void shadow_cursor(BYTE c[4][32][8], int col, int y, int rows)
{
    int p, q, r, k, i0 = col < 0 ? 4 : 0, n;
    BYTE with[4];
    if (col <= -8 || col >= SCR_WB)
        return;
    n = (col + 8 > SCR_WB ? 4 : 8) - i0;
    for (p = 0; p < 4; p++) {
        with[p] = (BYTE)(1 << p);
        for (q = 0; q < p; q++) {
            if (!with[q])
                continue;
            for (r = 0; r < rows; r++) {
                for (k = 0; k < 8 && c[p][r][k] == c[q][r][k]; k++) ;
                if (k < 8)
                    break;
            }
            if (r == rows) {
                with[q] |= with[p];
                with[p] = 0;
                break;
            }
        }
    }
    for (p = 0; p < 4; p++) {
        if (!with[p])
            continue;
        outw(0x3C4, (WORD)(with[p] << 8) | 0x02);
        for (r = 0; r < rows; r++)
            if (y + r >= 0 && y + r < SCR_H)
                copy4(MK_FP(vga_sel, (WORD)(y + r) * SCR_WB + col + i0), &c[p][r][i0], n >> 2);
    }
}

/* ---- SaveScreenBitmap: the screen under a menu, in memory ---- */

static WORD keep_h, keep_sel;
static DWORD keep_size;
static RECT kept;
static BYTE have;

void shadow_discard(void) { have = 0; }

/** @brief As SaveScreenBitmap. */
WORD shadow_save(LPRECT rc, WORD cmd)
{
    int x0, nb, y, p, i;
    BYTE __far *m, __far *s;
    BYTE lmask, rmask;
    if (cmd == 2) {
        have = 0;
        return 1;
    }
    if (!enabled)
        return 0;
    if (cmd == 0) {
        RECT r;
        DWORD size;
        WORD rows;
        if (!rc || have)
            return 0;
        r = *rc;
        if (r.left < 0 || r.top < 0)
            return 0;
        if (r.right > SCR_W)
            r.right = SCR_W;
        if (r.bottom > SCR_H)
            r.bottom = SCR_H;
        if (r.left >= r.right || r.top >= r.bottom)
            return 0;
        nb = ((r.right - 1) >> 3) - (r.left >> 3) + 1;
        rows = (WORD)(0x10000L / (4 * nb));
        size = (DWORD)((r.bottom - r.top + rows - 1) / rows) << 16;
        if (size > 0x10000L)
            return 0;                   /* (a very large one: painted again) */
        size = (DWORD)nb * 4 * (r.bottom - r.top);
        if (size > keep_size) {
            if (keep_h)
                GlobalFree(keep_h);
            keep_size = 0;
            keep_h = GlobalAlloc(0x2000, size);
            if (!keep_h)
                return 0;
            keep_sel = SELECTOROF(GlobalLock(keep_h));
            keep_size = size;
        }
        kept = r;
    } else if (cmd != 1 || !have)
        return 0;
    x0 = kept.left >> 3;
    nb = ((kept.right - 1) >> 3) - x0 + 1;
    lmask = (BYTE)(0xFF >> (kept.left & 7));
    rmask = (BYTE)(0xFF << (7 - ((kept.right - 1) & 7)));
    m = (BYTE __far *)MK_FP(keep_sel, 0);
    for (y = kept.top; y < kept.bottom; y++)
        for (p = 0; p < 4; p++, m += nb) {
            s = line_of(back, y, p) + x0;
            if (cmd == 0) {
                memcpyf(m, s, nb);
                continue;
            }
            for (i = 0; i < nb; i++) {
                BYTE k = (BYTE)((i ? 0xFF : lmask) & (i == nb - 1 ? rmask : 0xFF));
                s[i] = (BYTE)(m[i] & k | s[i] & ~k);
            }
        }
    have = (BYTE)(cmd == 0);
    if (cmd == 1) {
        shadow_mark(kept.left, kept.top, kept.right, kept.bottom);
        shadow_flush();
    }
    return 1;
}
