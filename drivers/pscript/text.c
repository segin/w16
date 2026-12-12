/**
 * @file text.c
 * @brief PSCRIPT.DRV's text: ExtTextOut, StrBlt and GetCharWidth.
 *
 * Two kinds of font come: the printer's Courier (a DFONT this driver
 * realized, dfType DFONT_MAGIC), drawn with show; and GDI's own (raster,
 * or TrueType rendered at the printer's resolution: FONTINFO at offset 42h
 * of the font, its 6-byte character table at 94h, each glyph a column of
 * 8 dots at a time, as drivers/vga/text.c reads them), made a Type 3
 * font on the page (each glyph defined once, the first time it is drawn)
 * and drawn with show in the text colour.
 *
 * With a negative count ExtTextOut only measures (GetTextExtent): the
 * width in the low word, the height in the high one.
 */
#include "ps.h"

DWORD __far __pascal dmExtTextOut(LPVOID, short, short, LPRECT, LPCSTR, short, LPFONTINFO,
                                  LPDRAWMODE, LPTEXTXFORM, LPSHORT, LPRECT, WORD);
WORD __far __pascal dmGetCharWidth(LPVOID, LPSHORT, WORD, WORD, LPFONTINFO, LPDRAWMODE,
                                   LPTEXTXFORM);
BOOL page_need(LPPDEV p);

#define IS_BITMAP(d) (*(short __far *)(d) == 0)
#define IS_DFONT(f) (((f)->dfType & 0xFF) == DFONT_MAGIC)

/**
 * @brief A raster font's character table entry.
 * @param f  the font
 * @param ch the character
 * @return its entry (width word, 32-bit glyph offset)
 */
static BYTE __far *char_entry(LPFONTINFO f, BYTE ch)
{
    WORD i = ch < f->dfFirstChar || ch > f->dfLastChar ? f->dfDefaultChar : ch - f->dfFirstChar;
    return (BYTE __far *)MK_FP(SELECTOROF(f), OFFSETOF(f) - FONTINFO_OFFSET + 0x94 + i * 6);
}

/**
 * @brief A character's advance in a font, without justification.
 * @param f  the font
 * @param ch the character
 * @return dots
 */
static short char_width(LPFONTINFO f, BYTE ch)
{
    if (IS_DFONT(f))
        return f->dfPixWidth;
    return *(short __far *)char_entry(f, ch);
}

/**
 * @brief One character's advance with the DRAWMODE's extra spacing
 *        (SetTextCharacterExtra, SetTextJustification).
 * @param f      the font
 * @param ch     the character
 * @param dm     the DRAWMODE, or NULL
 * @param widths the caller's advances (ExtTextOut's lpDx), or NULL
 * @param i      the character's index
 * @param berr   the justification's error term (updated)
 * @return dots
 */
static short advance(LPFONTINFO f, BYTE ch, LPDRAWMODE dm, LPSHORT widths, short i, short *berr)
{
    short w;
    if (widths)
        return widths[i];
    w = char_width(f, ch);
    if (dm) {
        if (dm->TBreakExtra && ch == (BYTE)(f->dfFirstChar + f->dfBreakChar)) {
            w += dm->BreakExtra;
            *berr -= dm->BreakRem;
            if (*berr <= 0) {
                w++;
                *berr += dm->BreakCount;
            }
        }
        w += dm->CharExtra;
    }
    return w;
}

/**
 * @brief A byte of a raster font's glyph data (fonts over 64K go on in
 *        the next selector).
 * @param f the font
 * @param o the offset from the font's start
 * @return the byte
 */
static BYTE font_byte(LPFONTINFO f, DWORD o)
{
    o += OFFSETOF(f) - FONTINFO_OFFSET;
    return *(BYTE __far *)MK_FP(SELECTOROF(f) + (WORD)(o >> 16) * ahincr, (WORD)o);
}

/**
 * @brief A checksum of a font's widths: two GDI fonts at the same place
 *        in turn (one freed, another made there) told apart.
 * @param f the font
 * @return the sum
 */
static WORD width_sum(LPFONTINFO f)
{
    WORD s = (WORD)f->dfAvgWidth * 31 + f->dfWeight;
    int c;
    for (c = f->dfFirstChar; c <= f->dfLastChar; c++)
        s = s * 3 + char_width(f, (BYTE)c);
    return s;
}

/**
 * @brief Makes a GDI font's Type 3 font current on the page, defining it
 *        the first time (and, with NT3 defined, in place of the oldest).
 * @param p the device
 * @param f the font
 * @return its slot
 */
static int t3_font(LPPDEV p, LPFONTINFO f)
{
    WORD sum = width_sum(f);
    int i;
    for (i = 0; i < p->nt3; i++)
        if (p->t3[i].sel == SELECTOROF(f) && p->t3[i].off == OFFSETOF(f) &&
            p->t3[i].height == f->dfPixHeight && p->t3[i].sum == sum)
            break;
    if (i == p->nt3) {
        if (p->nt3 < NT3)
            p->nt3++;
        else
            i = (p->page + sum) % NT3;  /* (any one: it is made again) */
        p->t3[i].sel = SELECTOROF(f);
        p->t3[i].off = OFFSETOF(f);
        p->t3[i].height = f->dfPixHeight;
        p->t3[i].sum = sum;
        mem_set(p->t3[i].def, 0, sizeof p->t3[i].def);
        out_str(p, "/W16F");
        out_int(p, i);
        out_str(p, "T3\n");
        p->curt3 = 0;
    }
    if (p->curt3 != i + 1) {
        out_str(p, "/W16F");
        out_int(p, i);
        out_str(p, "findfont setfont\n");
        p->curt3 = (BYTE)(i + 1);
        p->font = 0;
    }
    return i;
}

/**
 * @brief Defines the glyphs of a string that the current Type 3 font does
 *        not have yet.
 * @param p  the device
 * @param k  the font's slot
 * @param f  the font
 * @param s  the characters
 * @param n  how many
 */
static void t3_glyphs(LPPDEV p, int k, LPFONTINFO f, LPCSTR s, short n)
{
    short i;
    for (i = 0; i < n; i++) {
        BYTE ch = (BYTE)s[i];
        BYTE __far *e;
        short w, h, cols, r, c;
        DWORD off;
        WORD col = 0;
        if (p->t3[k].def[ch >> 3] & (1 << (ch & 7)))
            continue;
        p->t3[k].def[ch >> 3] |= (BYTE)(1 << (ch & 7));
        e = char_entry(f, ch);
        w = *(short __far *)e;
        h = f->dfPixHeight;
        cols = (w + 7) / 8;
        off = *(DWORD __far *)(e + 2);
        out_int(p, ch);
        out_int(p, w);
        out_int(p, w > 0 ? w : 1);
        out_int(p, h);
        out_str(p, "<");
        if (w > 0)
            for (r = 0; r < h; r++)
                for (c = 0; c < cols; c++) {
                    out_hex(p, font_byte(f, off + (DWORD)c * h + r));
                    if (++col == 32) {
                        out_str(p, "\n");
                        col = 0;
                    }
                }
        else
            for (r = 0; r < h; r++)
                out_hex(p, 0);
        out_str(p, "> GD\n");
    }
}

/**
 * @brief Makes a Courier size the current font.
 * @param p     the device
 * @param size  its em, dots
 * @param xsize its em across (the width asked), dots
 */
static void out_font(LPPDEV p, short size, short xsize)
{
    if (p->font == size && p->fontx == xsize)
        return;
    p->font = size;
    p->fontx = xsize;
    p->curt3 = 0;
    out_str(p, "/Courier-L findfont [");
    out_int(p, xsize);
    out_str(p, "0 0 ");
    out_int(p, -size);
    out_str(p, "0 0] makefont setfont\n");
}

/**
 * @brief Draws or measures text (DDK ExtTextOut).
 * @param dev    the PDEVICE (or a PBITMAP)
 * @param x      the text's left
 * @param y      its top
 * @param clip   the clip rectangle, or NULL
 * @param s      the characters
 * @param n      how many; negative: measure -n of them
 * @param f      the font
 * @param dm     the DRAWMODE
 * @param xf     the TEXTXFORM
 * @param widths each character's advance, or NULL
 * @param opaque a rectangle filled with the background (ETO_OPAQUE), or NULL
 * @param opts   ETO_*
 * @return the extent: width low, height high
 */
DWORD EXPORT ExtTextOut(LPVOID dev, short x, short y, LPRECT clip, LPCSTR s, short n,
                        LPFONTINFO f, LPDRAWMODE dm, LPTEXTXFORM xf, LPSHORT widths,
                        LPRECT opaque, WORD opts)
{
    LPPDEV p = (LPPDEV)dev;
    short i, w = 0, berr, cx;
    BOOL measure = n < 0;
    if (IS_BITMAP(dev))
        return dmExtTextOut(dev, x, y, clip, s, n, f, dm, xf, widths, opaque, opts);
    if (!f)
        return 0;
    if (measure)
        n = -n;
    berr = dm ? dm->BreakErr : 1;
    for (i = 0; i < n; i++)
        w += advance(f, (BYTE)s[i], dm, widths, i, &berr);
    if (measure)
        return MAKELONG(w, f->dfPixHeight);
    if (!page_need(p))
        return MAKELONG(w, f->dfPixHeight);
    out_clip(p, clip);
    if ((opts & ETO_OPAQUE) && opaque && dm)
        out_rect(p, opaque->left, opaque->top, opaque->right, opaque->bottom, dm->bkColor);
    if (n <= 0)
        return MAKELONG(w, f->dfPixHeight);
    if (dm && dm->bkMode == OPAQUE)
        out_rect(p, x, y, x + w, y + f->dfPixHeight, dm->bkColor);
    out_scan_flush(p);
    out_color(p, dm ? dm->TextColor : 0);
    berr = dm ? dm->BreakErr : 1;
    if (IS_DFONT(f)) {
        LPDFONT df = (LPDFONT)f;
        BOOL even = !widths && (!dm || (!dm->CharExtra && !dm->TBreakExtra));
        short base = y + f->dfAscent;
        out_font(p, df->size, df->xsize);
        if (even) {
            out_int(p, x);
            out_int(p, base);
            out_str(p, "moveto ");
            out_pstr(p, s, n);
            out_str(p, " show\n");
        } else
            for (i = 0, cx = x; i < n; i++) {
                out_int(p, cx);
                out_int(p, base);
                out_str(p, "moveto ");
                out_pstr(p, s + i, 1);
                out_str(p, " show\n");
                cx += advance(f, (BYTE)s[i], dm, widths, i, &berr);
            }
        if (f->dfUnderline)
            out_rect(p, x, base + df->size / 10, x + w, base + df->size / 10 + (df->size + 19) / 20,
                     dm ? dm->TextColor : 0);
        if (f->dfStrikeOut)
            out_rect(p, x, base - df->size / 4, x + w, base - df->size / 4 + (df->size + 19) / 20,
                     dm ? dm->TextColor : 0);
        out_scan_flush(p);
    } else {
        /* GDI's font: a Type 3 font of its glyphs, shown from the cell's
           top left; one show when the advances are the font's own */
        BOOL even = !widths && (!dm || (!dm->CharExtra && !dm->TBreakExtra)) &&
                    !(xf && (xf->txfAccelerator & 0x200));
        int k = t3_font(p, f);
        t3_glyphs(p, k, f, s, n);
        if (even) {
            out_int(p, x);
            out_int(p, y);
            out_str(p, "moveto ");
            out_pstr(p, s, n);
            out_str(p, " show\n");
        } else
            for (i = 0, cx = x; i < n; i++) {
                out_int(p, cx);
                out_int(p, y);
                out_str(p, "moveto ");
                out_pstr(p, s + i, 1);
                out_str(p, " show\n");
                cx += advance(f, (BYTE)s[i], dm, widths, i, &berr);
            }
    }
    return MAKELONG(w, f->dfPixHeight);
}

/**
 * @brief Text without advances or an opaque rectangle (DDK StrBlt).
 * @return as ExtTextOut
 */
DWORD EXPORT StrBlt(LPVOID dev, short x, short y, LPRECT clip, LPCSTR s, short n, LPFONTINFO f,
                    LPDRAWMODE dm, LPTEXTXFORM xf)
{
    return ExtTextOut(dev, x, y, clip, s, n, f, dm, xf, 0, 0, 0);
}

/**
 * @brief Characters' advances (DDK GetCharWidth).
 * @param dev   the PDEVICE
 * @param buf   receives one a character
 * @param first the first character
 * @param last  the last
 * @param f     the font
 * @param dm    the DRAWMODE
 * @param xf    the TEXTXFORM
 * @return 1
 */
WORD EXPORT GetCharWidth(LPVOID dev, LPSHORT buf, WORD first, WORD last, LPFONTINFO f,
                         LPDRAWMODE dm, LPTEXTXFORM xf)
{
    WORD ch;
    if (IS_BITMAP(dev))
        return dmGetCharWidth(dev, buf, first, last, f, dm, xf);
    if (!f || !buf)
        return 0;
    for (ch = first; ch <= last && ch < 256; ch++)
        *buf++ = char_width(f, (BYTE)ch);
    return 1;
}
