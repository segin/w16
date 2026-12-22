/**
 * @file tty.c
 * @brief TTY.DRV, "Generic / Text Only": prints text as plain characters,
 *        ten an inch and six lines an inch, for any printer that takes
 *        them, or into a file.
 *
 * The device is a grid of character cells, 12 dots wide and 12 high at 120
 * by 72 dots an inch. Its one font is the printer's, whatever a program
 * asks for; a character goes into the cell its place falls in, or the next
 * one when that is taken by the same string. Lines, bitmaps and colours
 * are left out. A finished page goes out line by line without the blanks at
 * the ends, CR LF after each, and a form feed (an option).
 *
 * The characters are the DOS code page's (AnsiToOem: most printers have
 * those) or Windows' own (an option).
 */
#include "prn.h"

void __far __pascal AnsiToOemBuff(LPCSTR s, LPSTR d, WORD n);   /* KEYBOARD.134 */

#define CELL 12                         /* a character's width and height, dots */
#define RESX 120
#define RESY 72
static const char face[] = "Printer 10cpi";

static const QUALITY q[] = { { "Text", RESX, RESY } };
static const MODEL model = { "Generic / Text Only", q, 1, FALSE, OPT_OEM | OPT_FORMFEED };

/** A physical font: FONTINFO, then w16's. */
typedef struct {
    FONTINFO fi;
    BYTE offs[2];
    char face[16];
} DFONT;
typedef DFONT __far *LPDFONT;
#define DFONT_MAGIC 0x80                /* dfType: a device font, realized by the driver */

/** @brief The one model. */
const MODEL *drv_model(LPCSTR device)
{
    (void)device;
    return &model;
}

/** @brief The page: whole cells, 8 inches of 8 1/2 across. */
void drv_area(LPDEVMODE dm, LPCSTR device, LPPDEV p)
{
    const PAPER *pp = paper_of(dm->dmPaperSize);
    (void)device;
    p->resx = RESX;
    p->resy = RESY;
    p->width = (short)((long)(pp->w - 30) * RESX / 72 / CELL * CELL);
    p->height = pp->h / CELL * CELL;
}

/** @brief The GDIINFO's abilities: text in the printer's font. */
void drv_info(GDIINFO __far *g)
{
    g->dpNumFonts = 1;
    /* TC_OP_CHARACTER, and bold, italics, underlines, strike-outs said to be
       ours (TC_EA_DOUBLE, TC_IA_ABLE, TC_UA_ABLE, TC_SO_ABLE), so that GDI
       does not make them: its bold is the string drawn twice, a dot apart */
    g->dpText = 0x0001 | 0x0200 | 0x0400 | 0x0800 | 0x1000;
    g->dpLines = 0;
    g->dpPolygonals = 0;
    g->dpRaster = 0;
}

/** @brief The page's memory: a byte a cell. */
BOOL drv_open(LPPDEV p)
{
    p->hpage = GlobalAlloc(0x2002, (DWORD)(p->width / CELL) * (p->height / CELL));
    p->page = p->hpage ? GlobalLock(p->hpage) : 0;
    return p->page != 0;
}

/** @brief The page blank. */
void drv_clear(LPPDEV p)
{
    mem_set(p->page, ' ', (p->width / CELL) * (p->height / CELL));
}

/** @brief A document begins and ends with nothing of its own. */
void drv_doc(LPPDEV p, BOOL start)
{
    (void)p, (void)start;
}

/** @brief The page sent. */
void drv_print(LPPDEV p)
{
    short cols = p->width / CELL, rows = p->height / CELL, r, n, last;
    char line[160];
    for (last = rows; last > 0; last--) {
        for (n = 0; n < cols && p->page[(last - 1) * cols + n] == ' '; n++)
            ;
        if (n < cols)
            break;
    }
    /* without a form feed the page is all its lines */
    if (!(p->dm.options & OPT_FORMFEED))
        last = rows;
    for (r = 0; r < last && !p->aborted; r++) {
        for (n = cols; n > 0 && p->page[r * cols + n - 1] == ' '; n--)
            ;
        mem_copy(line, p->page + r * cols, n);
        if (n && (p->dm.options & OPT_OEM))
            AnsiToOemBuff(line, line, n);
        out_bytes(p, line, n);
        out_bytes(p, "\r\n", 2);
    }
    if (p->dm.options & OPT_FORMFEED)
        out_byte(p, 12);
}

/* ---- the drawing entries ---- */

/** @brief Pens and brushes the display's, every font the printer's (DDK
 *  RealizeObject). */
DWORD EXPORT RealizeObject(LPVOID dev, short style, LPVOID in, LPVOID out, LPVOID xform)
{
    LPDFONT f = (LPDFONT)out;
    int i;
    if (IS_BITMAP(dev))
        return style == OBJ_FONT ? 0 : dmRealizeObject(dev, style, in, out, xform);
    if (style != OBJ_FONT && style != -OBJ_FONT)
        return dmRealizeObject(&((LPPDEV)dev)->bm, style, in, out, xform);
    if (style < 0)
        return 1;
    if (!out)
        return sizeof(DFONT);
    mem_set(f, 0, sizeof *f);
    f->fi.dfType = DFONT_MAGIC;
    f->fi.dfPoints = 12;
    f->fi.dfVertRes = RESY;
    f->fi.dfHorizRes = RESX;
    f->fi.dfAscent = 10;
    f->fi.dfWeight = 400;
    f->fi.dfPixWidth = f->fi.dfAvgWidth = f->fi.dfMaxWidth = CELL;
    f->fi.dfPixHeight = CELL;
    f->fi.dfPitchAndFamily = 0x38;      /* FF_MODERN, device, fixed */
    f->fi.dfFirstChar = 32;
    f->fi.dfLastChar = 255;
    f->fi.dfDefaultChar = '.' - 32;
    f->fi.dfFace = (DWORD)((LPBYTE)f->face - (LPBYTE)f);
    for (i = 0; face[i]; i++)
        f->face[i] = face[i];
    if (xform) {
        LPTEXTXFORM x = (LPTEXTXFORM)xform;
        x->txfHeight = CELL;
        x->txfWidth = CELL;
        x->txfWeight = 400;
        x->txfItalic = x->txfUnderline = x->txfStrikeOut = 0;
        x->txfEscapement = x->txfOrientation = 0;
    }
    return sizeof(DFONT);
}

/** @brief The printer's font (DDK EnumDFonts). */
WORD EXPORT EnumDFonts(LPVOID dev, LPCSTR want, FARPROC cb, LPVOID data)
{
    typedef WORD(__far __pascal *FONTPROC)(LPVOID, LPVOID, WORD, LPVOID);
    LOGFONT lf;
    short tm[16];                       /* TEXTMETRIC: 31 bytes, rounded up */
    BYTE __far *t = (BYTE __far *)tm;
    if (IS_BITMAP(dev) || (want && lstrcmpi(want, face)))
        return 1;
    mem_set(&lf, 0, sizeof lf);
    lf.lfHeight = lf.lfWidth = CELL;
    lf.lfWeight = 400;
    lf.lfPitchAndFamily = 0x31;         /* FF_MODERN | FIXED_PITCH */
    lstrcpy(lf.lfFaceName, face);
    mem_set(tm, 0, sizeof tm);
    tm[0] = CELL;                       /* tmHeight, tmAscent, tmDescent */
    tm[1] = 10;
    tm[2] = 2;
    tm[5] = tm[6] = CELL;               /* tmAveCharWidth, tmMaxCharWidth */
    tm[7] = 400;
    t[19] = 32;                         /* tmFirstChar, Last, Default, Break */
    t[20] = 255;
    t[21] = '.';
    t[22] = ' ';
    t[23] = 0x38;
    *(short __far *)(t + 27) = RESX;
    *(short __far *)(t + 29) = RESY;
    return ((FONTPROC)cb)((LPVOID)&lf, (LPVOID)tm, 0x0002, data);       /* DEVICE_FONTTYPE */
}

/** @brief One character's advance with the DRAWMODE's extra spacing. */
static short advance(BYTE ch, LPDRAWMODE dm, LPSHORT widths, short i, short *berr)
{
    short w = CELL;
    if (widths)
        return widths[i];
    if (dm) {
        if (dm->TBreakExtra && ch == ' ') {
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
 * @brief Text into the cells (DDK ExtTextOut; a negative count measures).
 * @return the extent: width low, height high
 */
DWORD EXPORT ExtTextOut(LPVOID dev, short x, short y, LPRECT clip, LPCSTR s, short n, LPFONTINFO f,
                        LPDRAWMODE dm, LPTEXTXFORM xf, LPSHORT widths, LPRECT opaque, WORD opts)
{
    LPPDEV p = (LPPDEV)dev;
    BOOL measure = n < 0;
    short i, cx = x, berr = dm ? dm->BreakErr : 1, cols, row, next = -1;
    if (IS_BITMAP(dev))
        return dmExtTextOut(dev, x, y, clip, s, n, f, dm, xf, widths, opaque, opts);
    if (measure)
        n = -n;
    else if (!n || !page_need(p))
        measure = TRUE;
    cols = p->width / CELL;
    row = (y + CELL / 2) / CELL;
    if (y + CELL / 2 < 0 || row >= p->height / CELL)
        measure = TRUE;
    for (i = 0; i < n; i++) {
        BYTE ch = (BYTE)s[i];
        if (!measure && ch > ' ' && (!clip || (cx + CELL > clip->left && cx < clip->right
                                               && y + CELL > clip->top && y < clip->bottom))) {
            short c = cx + CELL / 2 < 0 ? -1 : (cx + CELL / 2) / CELL;
            if (c <= next)              /* this string's last one is there */
                c = next + 1;
            if (c >= 0 && c < cols)
                p->page[row * cols + c] = ch;
            next = c;
        }
        cx += advance(ch, dm, widths, i, &berr);
    }
    return MAKELONG(cx - x, CELL);
}

/** @brief DDK StrBlt. */
DWORD EXPORT StrBlt(LPVOID dev, short x, short y, LPRECT clip, LPCSTR s, short n, LPFONTINFO f,
                    LPDRAWMODE dm, LPTEXTXFORM xf)
{
    return ExtTextOut(dev, x, y, clip, s, n, f, dm, xf, 0, 0, 0);
}

/** @brief DDK GetCharWidth. */
WORD EXPORT GetCharWidth(LPVOID dev, LPSHORT buf, WORD first, WORD last, LPFONTINFO f, LPDRAWMODE dm,
                         LPTEXTXFORM xf)
{
    if (IS_BITMAP(dev))
        return dmGetCharWidth(dev, buf, first, last, f, dm, xf);
    for (; first <= last && first < 256; first++)
        *buf++ = CELL;
    return 1;
}

/** @brief Bitmaps: into memory ones only (DDK BitBlt). */
WORD EXPORT BitBlt(LPVOID dst, short dx, short dy, LPVOID src, short sx, short sy, short w, short h,
                   DWORD rop, LPVOID brush, LPDRAWMODE dm)
{
    if (!IS_BITMAP(dst) || (src && !IS_BITMAP(src)))
        return 1;
    return dmBitBlt(dst, dx, dy, src, sx, sy, w, h, rop, brush, dm);
}

/** @brief Figures: into memory bitmaps only (DDK Output). */
WORD EXPORT Output(LPVOID dev, WORD style, WORD n, LPPOINT pts, LPVOID pen, LPVOID brush,
                   LPDRAWMODE dm, LPRECT clip)
{
    return IS_BITMAP(dev) ? dmOutput(dev, style, n, pts, pen, brush, dm, clip) : 1;
}

/** @brief DDK Pixel. */
DWORD EXPORT Pixel(LPVOID dev, short x, short y, DWORD c, LPDRAWMODE dm)
{
    return IS_BITMAP(dev) ? dmPixel(dev, x, y, c, dm) : 1;
}

/** @brief DDK ScanLR. */
WORD EXPORT ScanLR(LPVOID dev, short x, short y, DWORD c, WORD style)
{
    return IS_BITMAP(dev) ? dmScanLR(dev, x, y, c, style) : (WORD)-1;
}
