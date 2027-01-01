/*
 * pkcur.c - SVGA.DRV's packed-pixel modes: the cursor's images and
 * SaveScreenBitmap.
 *
 * vga/cursor.c keeps the cursor's state, its trail, the queue of moves
 * and ticks and the exclusion; here an image is drawn and taken off. The
 * DDK's cursor (CURSORSHAPE): each pixel of the screen ANDed with the AND
 * mask and XORed with the XOR mask, the mask's bit standing for every
 * bit of the pixel (so on a palette device black and white must be each
 * other's complement: DDK, "Color Palettes"). This runs at interrupt time
 * (MoveCursor, CheckCursor): the screen bytes under each image are kept
 * in a fixed far data segment of this driver.
 *
 * SaveScreenBitmap keeps the screen under a menu in a global block, in
 * the screen's own format; when it cannot have the memory it says so (0)
 * and USER draws the screen again instead.
 */
#include "vga.h"

static BYTE __far cursave[TRAIL_MAX][32 * 32 * 4];
static BYTE crow[32 * 4];

void pk_cursor_draw(int slot, short x, short y, BYTE andm[32][4], BYTE xorm[32][4], int rows)
{
    int r, cx0, cx1, n, k, B = pk_sBpp;
    BYTE __far *sv = cursave[slot];
    cx0 = x < 0 ? 0 : x;
    cx1 = x + 32 > scr_w ? scr_w : x + 32;
    n = cx1 - cx0;
    if (n <= 0)
        return;
    for (r = 0; r < rows; r++) {
        int sy = y + r;
        if (sy < 0 || sy >= scr_h)
            continue;
        pk_scr_raw(sy, cx0, n, sv + r * 128, 0);
        memcpyf(crow, sv + r * 128, (WORD)(n * B));
        {
            /* the masks a byte (eight pixels) at a time: AND 1s and XOR
               0s leave the screen as it is */
            BYTE *p = crow;
            int col = cx0 - x, end = col + n;
            while (col < end) {
                BYTE am = andm[r][col >> 3], xm = xorm[r][col >> 3], bit;
                int lim = (col | 7) + 1;
                if (lim > end)
                    lim = end;
                if (am == 0xFF && !xm) {
                    p += (lim - col) * B;
                    col = lim;
                    continue;
                }
                for (bit = (BYTE)(0x80 >> (col & 7)); col < lim; col++, bit >>= 1) {
                    BYTE a = (BYTE)(am & bit ? 0xFF : 0), xo = (BYTE)(xm & bit ? 0xFF : 0);
                    for (k = 0; k < B; k++, p++)
                        *p = (BYTE)((*p & a) ^ xo);
                }
            }
        }
        pk_scr_raw(sy, cx0, n, (BYTE __far *)crow, 1);
    }
}

void pk_cursor_erase(int slot, short x, short y, int rows)
{
    int r, cx0, cx1, n;
    BYTE __far *sv = cursave[slot];
    cx0 = x < 0 ? 0 : x;
    cx1 = x + 32 > scr_w ? scr_w : x + 32;
    n = cx1 - cx0;
    if (n <= 0)
        return;
    for (r = 0; r < rows; r++) {
        int sy = y + r;
        if (sy < 0 || sy >= scr_h)
            continue;
        pk_scr_raw(sy, cx0, n, sv + r * 128, 1);
    }
}

/* ---- SaveScreenBitmap ---- */
static WORD save_h;
static RECT save_rc;

void pk_save_discard(void)
{
    if (save_h)
        GlobalFree(save_h);
    save_h = 0;
}

/* the rows of save_rc between the screen and the block */
static void save_rows(BYTE __far *base, int write)
{
    WORD w = (WORD)(save_rc.right - save_rc.left) * pk_sBpp;
    DWORD off = 0;
    int y;
    for (y = save_rc.top; y < save_rc.bottom; y++) {
        int x = save_rc.left, left = save_rc.right - save_rc.left;
        while (left > 0) {
            /* a piece that stays within one 64K segment of the block */
            DWORD o = OFFSETOF(base) + off;
            WORD in = (WORD)o, room = in ? (WORD)(0 - in) : 0xFFFF;
            int k = left;
            BYTE __far *p;
            if ((DWORD)k * pk_sBpp > room)
                k = room / pk_sBpp;
            if (k <= 0) {
                /* a pixel across the segments' boundary: through crow */
                BYTE __far *q;
                int j;
                if (!write)
                    pk_scr_raw(y, x, 1, (BYTE __far *)crow, 0);
                for (j = 0; j < pk_sBpp; j++) {
                    DWORD oo = OFFSETOF(base) + off + j;
                    q = (BYTE __far *)MK_FP(SELECTOROF(base) + (WORD)(oo >> 16) * ahincr, (WORD)oo);
                    if (write)
                        crow[j] = *q;
                    else
                        *q = crow[j];
                }
                if (write)
                    pk_scr_raw(y, x, 1, (BYTE __far *)crow, 1);
                k = 1;
            } else {
                p = (BYTE __far *)MK_FP(SELECTOROF(base) + (WORD)(o >> 16) * ahincr, in);
                pk_scr_raw(y, x, k, p, write);
            }
            x += k;
            left -= k;
            off += (DWORD)k * pk_sBpp;
        }
    }
    (void)w;
}

WORD pk_SaveScreenBitmap(LPRECT rc, WORD cmd)
{
    if (cmd == 2) {
        pk_save_discard();
        return 1;
    }
    if (!enabled)
        return 0;
    if (cmd == 0) {
        RECT r;
        DWORD size;
        BYTE __far *base;
        if (!rc || save_h)
            return 0;
        r = *rc;
        if (r.left < 0)
            r.left = 0;
        if (r.top < 0)
            r.top = 0;
        if (r.right > scr_w)
            r.right = scr_w;
        if (r.bottom > scr_h)
            r.bottom = scr_h;
        if (r.left >= r.right || r.top >= r.bottom)
            return 0;
        size = (DWORD)(r.right - r.left) * (r.bottom - r.top) * pk_sBpp;
        /* (shared: the program that opened the menu may end before it
           is put back) */
        save_h = GlobalAlloc(0x2002, size);     /* GMEM_MOVEABLE | GMEM_SHARE */
        if (!save_h)
            return 0;
        base = (BYTE __far *)GlobalLock(save_h);
        if (!base) {
            pk_save_discard();
            return 0;
        }
        save_rc = r;
        scr_begin(r.left, r.top, r.right, r.bottom);
        save_rows(base, 0);
        scr_end();
        GlobalUnlock(save_h);
        return 1;
    }
    if (cmd == 1) {
        BYTE __far *base;
        if (!save_h)
            return 0;
        base = (BYTE __far *)GlobalLock(save_h);
        if (base) {
            scr_begin(save_rc.left, save_rc.top, save_rc.right, save_rc.bottom);
            save_rows(base, 1);
            scr_end();
            GlobalUnlock(save_h);
        }
        pk_save_discard();
        return base != NULL;
    }
    return 0;
}
