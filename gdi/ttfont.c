/*
 * ttfont.c - TrueType fonts in GDI: .FOT entries in the font table, sizes
 * realized as 3.x bitmap fonts the display driver draws (the handover the
 * integer-scaled raster fonts use, font.c font_scale), glyphs rasterised
 * by gdi/ttf/ttfx.c when a character is first drawn.
 *
 * A .FOT (3.1's, as Setup and CreateScalableFontResource leave them; read
 * as data, their published NE and font-directory structure) is a module
 * with no code: a FONTDIR whose one entry has the font's metrics in font
 * units (dfPoints the units per em, dfPixHeight the ascent plus descent),
 * and a resource of type CCh, number 1, holding the .TTF's file name.
 *
 * The metrics are 3.1's as probe GD11 shows them (tests/gdi/gd11ref.txt,
 * every Arial, Times New Roman and Courier New result, and GD13;
 * ARCHITECTURE.md 11.12), with the rules of the TrueType/OpenType specification's tables:
 * - the size: a character height (negative lfHeight) is the pixels per
 *   em; a cell height the smallest ppem that gives the greatest cell
 *   height not over it;
 * - tmAscent, tmDescent: the VDMX table's yMax and -yMin at that ppem
 *   (the 1:1 ratio), else usWinAscent and usWinDescent scaled, rounded;
 *   tmHeight their sum, tmInternalLeading tmHeight less the ppem;
 * - tmExternalLeading: hhea's line gap less what usWin* add over hhea's
 *   ascender and descender (at least 0), scaled, rounded;
 * - tmAveCharWidth: OS/2 xAvgCharWidth scaled, rounded; tmMaxCharWidth:
 *   head's xMax - xMin scaled, rounded;
 * - advance widths: hdmx's at that ppem, else the advance scaled and
 *   rounded where the LTSH table says the width is linear, else the
 *   hinted advance (the phantom points' after the glyph's program: 3.1's
 *   Arial W is 79 at 79 ppem, not 75), as TT_HINT_WIDTHS asks.
 *
 * Glyphs are grid-fitted by the font's own instructions (gdi/ttf/ttfbc.c,
 * TTFX_HINT_BYTECODE: fpgm and prep run once a size, the state kept for
 * the four most recent sizes), else by w16's autohinter.
 */
#include "gdi.h"
#include "ttf/ttfx.h"

BYTE tt_enabled = 1;
/* the autohinter's flags (gdi/ttf/ttfhint.c: TTFX_HINT_*), SYSTEM.INI
   [w16] TrueTypeHinting (font.c font_init) */
BYTE tt_hint = TT_HINT_DEFAULT;

long WINAPI _llseek(int, long, int);
int WINAPI _lcreat(LPCSTR, int);
WORD WINAPI _lwrite(int, const void __far *, WORD);
int WINAPI lstrlen(LPCSTR);
BOOL GDIAPI GetTextMetrics(HDC, TEXTMETRIC __far *);

/* what a .TTF's tables say once, kept with its base entry */
typedef struct {
    char path[128];
    BYTE loaded, bad;
    WORD upem;
    short winA, winD, gap, xavg, bboxw;
    DWORD vdmx;                         /* the 1:1 VDMX group, 0: none */
    DWORD hdmx;                         /* the hdmx table, 0: none */
    WORD hdmxn;
    DWORD hdmxsize;
    DWORD ltsh;                         /* the LTSH table, 0: none */
    BYTE symbol;                        /* a Microsoft Symbol cmap */
} TTFILE;
typedef TTFILE __far *LPTTFILE;

#define RT_TTNAME 204                   /* the .FOT's resource naming the .TTF */

static int tt_name(int id, char __far *out, int n);

/* ---- reading the file: one open file at a time, through ttfx's cache ---- */

static ttfx_font ttf;
static int tt_fh = -1;
static HGLOBAL tt_cache_h;
static BYTE __far *tt_cache;
#define TT_CACHE TTFX_CACHE_BYTES(8)

static unsigned tt_read(void *user, ttfx_u32 off, void TTFX_FAR *dst, unsigned len)
{
    WORD n;
    (void)user;
    if (_llseek(tt_fh, (long)off, 0) != (long)off)
        return 0;
    n = _lread(tt_fh, dst, len);
    return n == 0xFFFF ? 0 : n;
}

static void tt_bc_put(HGLOBAL h);

static void tt_close(void)
{
    if (tt_fh >= 0)
        _lclose(tt_fh);
    tt_fh = -1;
    if (tt_cache)
        GlobalUnlock(tt_cache_h);
    tt_cache = 0;
}

/* open the file (file handles belong to the calling task: each use opens
   and closes it) */
static int tt_open(LPTTFILE t)
{
    BYTE of[136];
    WORD em;
    if (t->bad)
        return 0;
    if (!tt_cache_h)
        tt_cache_h = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, TT_CACHE);
    tt_cache = tt_cache_h ? GlobalLock(tt_cache_h) : 0;
    if (!tt_cache)
        return 0;
    em = SetErrorMode(0x8000);
    tt_fh = OpenFile(t->path, of, 0x0040);      /* OF_READ | OF_SHARE_DENY_NONE */
    SetErrorMode(em);
    if (tt_fh < 0 || !ttfx_InitFont(&ttf, tt_read, 0, 0, tt_cache, TT_CACHE, 0)) {
        tt_close();
        t->bad = 1;
        return 0;
    }
    ttfx_SetHinting(&ttf, tt_hint);
    return 1;
}

/* ---- ttfx's memory: one block, a glyph's blocks at a time ---- */

static HGLOBAL tt_arena_h;
static BYTE __far *tt_arena;
static WORD tt_used;
#define TT_ARENA 64000U

void TTFX_FAR *ttfx_alloc(void *alloc, ttfx_u32 n)
{
    BYTE __far *p;
    (void)alloc;
    n = (n + 3) & ~1UL;
    if (!tt_arena || n > (ttfx_u32)(TT_ARENA - tt_used))
        return 0;
    p = tt_arena + tt_used;
    *(WORD __far *)p = (WORD)n;
    tt_used += (WORD)n;
    return p + 2;
}

void ttfx_free(void *alloc, void TTFX_FAR *q)
{
    BYTE __far *p = (BYTE __far *)q - 2;
    (void)alloc;
    if (p + *(WORD __far *)p == tt_arena + tt_used)
        tt_used -= *(WORD __far *)p;
}

static int arena_get(void)
{
    if (!tt_arena_h)
        tt_arena_h = GlobalAlloc(GMEM_MOVEABLE, TT_ARENA);
    tt_arena = tt_arena_h ? GlobalLock(tt_arena_h) : 0;
    tt_used = 0;
    return tt_arena != 0;
}

static void arena_put(void)
{
    if (tt_arena_h) {
        GlobalUnlock(tt_arena_h);
        GlobalFree(tt_arena_h);         /* (not kept: 64000 bytes) */
    }
    tt_arena_h = 0;
    tt_arena = 0;
}

/* ---- the bytecode's sizes: fpgm and prep run once for a size, the
   state kept (ttfx_bcPrepare's block) for its glyphs; the four sizes
   used most recently ---- */

#define TT_BCSIZES 4
static struct {
    XP ttf;                             /* the base entry's TTFILE */
    WORD ppem, xppem, age;
    HGLOBAL h;                          /* 0: the size has no bytecode state */
} tt_bcs[TT_BCSIZES];
static WORD tt_bcclock;

/* the size's state attached to ttf (made now if new: the file open, the
   arena got), locked; 0: none (the autohinter then) */
static HGLOBAL tt_bc_get(XP xt, WORD ppem, WORD xppem, ttfx_scale sy, ttfx_scale sx)
{
    int i, old = 0;
    ttfx_u32 bytes;
    HGLOBAL h;
    void __far *p;
    ttf.bc = 0;
    if (!(tt_hint & TTFX_HINT_BYTECODE))
        return 0;
    for (i = 0; i < TT_BCSIZES; i++) {
        if (tt_bcs[i].ttf == xt && tt_bcs[i].ppem == ppem && tt_bcs[i].xppem == xppem) {
            tt_bcs[i].age = ++tt_bcclock;
            h = tt_bcs[i].h;
            p = h ? GlobalLock(h) : 0;
            if (!p)
                return 0;
            ttfx_bcUse(&ttf, p);
            if (!ttf.bc) {
                GlobalUnlock(h);
                return 0;
            }
            return h;
        }
        if (tt_bcs[i].age < tt_bcs[old].age)
            old = i;
    }
    if (tt_bcs[old].h)
        GlobalFree(tt_bcs[old].h);
    tt_bcs[old].ttf = xt;
    tt_bcs[old].ppem = ppem;
    tt_bcs[old].xppem = xppem;
    tt_bcs[old].age = ++tt_bcclock;
    tt_bcs[old].h = 0;
    bytes = ttfx_bcBytes(&ttf);
    /* (GMEM_SHARE: GDI's, not the drawing task's: the cache outlives it;
       a task's blocks go when it ends) */
    h = bytes ? GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, bytes) : 0;
    p = h ? GlobalLock(h) : 0;
    if (!p || !ttfx_bcPrepare(&ttf, p, bytes, sx, sy, xppem ? xppem : ppem, ppem)) {
        if (p)
            GlobalUnlock(h);
        if (h)
            GlobalFree(h);
        ttf.bc = 0;
        return 0;                       /* (remembered: not tried again) */
    }
    tt_bcs[old].h = h;
    return h;
}

static void tt_bc_put(HGLOBAL h)
{
    ttf.bc = 0;
    if (h)
        GlobalUnlock(h);
}

/* a TTFILE goes: its sizes' states too */
static void tt_bc_forget(XP xt)
{
    int i;
    for (i = 0; i < TT_BCSIZES; i++)
        if (tt_bcs[i].ttf == xt) {
            if (tt_bcs[i].h)
                GlobalFree(tt_bcs[i].h);
            tt_bcs[i].h = 0;
            tt_bcs[i].ttf = 0;
            tt_bcs[i].age = 0;
        }
}

/* ---- the font table ---- */

/* a .FOT's FONTDIR entry: TrueType if the module has the resource naming
   its .TTF and that file is found (OpenFile's search: the current
   directory, the Windows and System directories, the PATH) */
int tt_dirent(XP xf, HINSTANCE h)
{
    HRSRC r = FindResource(h, MAKEINTRESOURCE(1), MAKEINTRESOURCE(RT_TTNAME));
    HGLOBAL g;
    const char __far *p;
    char name[128];
    BYTE of[136];
    WORD em;
    int i, fh;
    XP xt;
    LPTTFILE t;
    LPFONT f;
    if (!r || !(g = LoadResource(h, r)))
        return 0;
    p = LockResource(g);
    for (i = 0; p && i < (int)sizeof name - 1 && p[i]; i++)
        name[i] = p[i];
    name[i] = 0;
    GlobalUnlock(g);
    FreeResource(g);
    em = SetErrorMode(0x8000);
    fh = OpenFile(name, of, 0x4000);    /* OF_EXIST: the full path */
    SetErrorMode(em);
    xt = xalloc(sizeof(TTFILE));
    if (!xt)
        return 0;
    t = xptr(xt);
    if (fh < 0)
        t->bad = 1;                     /* (kept: 3.1 counts it; never chosen) */
    for (i = 0; i < 127 && of[8 + i]; i++)
        t->path[i] = of[8 + i];
    f = xptr(xf);
    f->tt = 1;
    f->ttf = xt;
    return 1;
}

int tt_usable(LPFONT f)
{
    return tt_enabled && f->ttf && !((LPTTFILE)xptr(f->ttf))->bad;
}

void tt_free(LPFONT f)
{
    if (f->tt && !f->base && f->ttf) {
        tt_bc_forget(f->ttf);
        xfree(f->ttf);
    }
}

/* the tables' values, the first time (the file open) */
static void tt_load(LPTTFILE t)
{
    ttfx_i32 o;
    ttfx_u32 len;
    if (t->loaded)
        return;
    t->loaded = 1;
    t->upem = ttf.unitsPerEm;
    o = ttf.os2;
    if (o) {
        t->winA = (short)ttfx_U16(&ttf, o + 74);
        t->winD = (short)ttfx_U16(&ttf, o + 76);
        t->xavg = ttfx_I16(&ttf, o + 2);
    }
    {
        int a, d, l, x0, y0, x1, y1;
        ttfx_GetFontVMetrics(&ttf, &a, &d, &l);
        if (!o) {                       /* (no OS/2: hhea's) */
            t->winA = a;
            t->winD = -d;
        }
        /* (a malformed font's usWin values that add to nothing: hhea's,
           else the em, so that a size's height grows with it) */
        if ((long)t->winA + t->winD <= 0) {
            t->winA = a;
            t->winD = -d;
            if ((long)t->winA + t->winD <= 0) {
                t->winA = t->upem;
                t->winD = 0;
            }
        }
        /* the OpenType specification's external leading for Windows */
        t->gap = l - ((t->winA + t->winD) - (a - d));
        if (t->gap < 0)
            t->gap = 0;
        ttfx_GetFontBoundingBox(&ttf, &x0, &y0, &x1, &y1);
        t->bboxw = x1 - x0;
    }
    t->symbol = ttf.index_map_platform == TTFX_PLATFORM_ID_MICROSOFT &&
                ttf.index_map_encoding == TTFX_MS_EID_SYMBOL;
    /* VDMX: the group of the first ratio that is 1:1 or any ratio */
    o = ttfx_FindTable(&ttf, "VDMX", &len);
    t->vdmx = 0;
    if (o) {
        WORD nrat = ttfx_U16(&ttf, o + 4), i;
        for (i = 0; i < nrat; i++) {
            ttfx_i32 rr = o + 6 + 4L * i;
            BYTE xr = ttfx_Byte(&ttf, rr + 1), y0 = ttfx_Byte(&ttf, rr + 2), y1 = ttfx_Byte(&ttf, rr + 3);
            if (!xr || (xr == 1 && y0 <= 1 && y1 >= 1)) {
                t->vdmx = o + ttfx_U16(&ttf, o + 6 + 4L * nrat + 2L * i);
                break;
            }
        }
    }
    t->ltsh = ttfx_FindTable(&ttf, "LTSH", &len);
    o = ttfx_FindTable(&ttf, "hdmx", &len);
    t->hdmx = o;
    if (o) {
        t->hdmxn = ttfx_U16(&ttf, o + 2);
        t->hdmxsize = ttfx_U32(&ttf, o + 4);
    }
}

static int rnd(long v, WORD ppem, WORD upem)
{
    return (int)ttfx_MulDivRound(v, ppem, upem);
}

/** @brief A value in font units at a size, as GetOutlineTextMetrics rounds it:
 *         a half added and the rest cut, towards 0 (GD19: -5.1 is -4). */
static int otm_round(long v, WORD ppem, WORD upem)
{
    long p = v * ppem;
    if (v > 0x7FFFFFFFL / ppem || v < -(0x7FFFFFFFL / ppem))
        return rnd(v, ppem, upem);
    return (int)((p + upem / 2) / (long)upem);
}

/* tmAscent and tmDescent at a size */
static void tt_vert(LPTTFILE t, WORD ppem, int *a, int *d)
{
    if (t->vdmx) {
        WORD n = ttfx_U16(&ttf, t->vdmx), i;
        for (i = 0; i < n; i++) {
            ttfx_i32 e = t->vdmx + 4 + 6L * i;
            WORD yp = ttfx_U16(&ttf, e);
            if (yp == ppem) {
                *a = ttfx_I16(&ttf, e + 2);
                *d = -ttfx_I16(&ttf, e + 4);
                return;
            }
            if (yp > ppem)
                break;
        }
    }
    *a = rnd(t->winA, ppem, t->upem);
    *d = rnd(t->winD, ppem, t->upem);
}

/* The size (pixels per em) a request height h asks, and the size across
   for a width w (*xppem; 0: the same).
   - h < 0: a character height, the ppem itself.
   - h > 0: a cell height. Fitted to GD11 on 3.1 (217 of 227 cell
     heights of Arial, Times New Roman, Courier New and Symbol; the rest
     within a ppem: very small sizes, and Times 12, which 3.1 makes 9
     where this gives 10): h x upem / (usWinAscent + usWinDescent + the
     external leading), rounded down; down while the cell is taller than
     h; then up while the cell is shorter than h and the next is not
     taller. (Arial 60 gives 52 although 53 has the same 60-pixel cell;
     Symbol 47 gives 38 where 37 has the same cell.)
   - w: GD11 on 3.1: tmAveCharWidth comes out as w, so the size across is
     w x upem / xAvgCharWidth, rounded. UNVERIFIED: tmMaxCharWidth and
     the widths then differ from 3.1's by a pixel or two (Arial 16 x 200:
     3.1 476, this 474). */
int tt_ppem(XP xf, int h, int w, WORD __far *xppem)
{
    LPFONT f = xptr(xf);
    LPTTFILE t = xptr(f->ttf);
    long p;
    int a, d, a1, d1;
    if (w < 0)
        w = -w;
    *xppem = 0;
    if (!tt_open(t))
        return h < 0 ? -h : h ? h : 1;
    tt_load(t);
    if (h < 0)
        p = -h;
    else {
        p = (long)h * t->upem / ((long)t->winA + t->winD + t->gap);
        if (p < 1)
            p = 1;
        if (p > 0x7FFF)
            p = 0x7FFF;                 /* (a malformed font's tiny height) */
        for (;;) {
            tt_vert(t, (WORD)p, &a, &d);
            if (p <= 1 || a + d <= h)
                break;
            p--;
        }
        for (;;) {
            tt_vert(t, (WORD)p, &a, &d);
            tt_vert(t, (WORD)p + 1, &a1, &d1);
            if (a + d >= h || a1 + d1 > h || p >= 0x7FFF)
                break;                  /* (the last: a malformed font's) */
            p++;
        }
    }
    /* GD13 on 3.1: no size below 2 (Arial asked 1 high has 2's metrics) */
    if (p < 2)
        p = 2;
    if (w && t->xavg > 0)
        *xppem = (WORD)ttfx_MulDivRound(w, t->upem, t->xavg);
    tt_close();
    if (*xppem == (WORD)p)
        *xppem = 0;
    return (int)p;
}

/* Windows' ANSI codes 80h-9Fh in Unicode (code page 1252; 0: none) */
static const WORD cp1252[32] = {
    0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178
};

static WORD tt_glyph(LPTTFILE t, BYTE c)
{
    long u = c;
    if (t->symbol)
        u = 0xF000 + c;
    else if (c >= 0x80 && c < 0xA0 && cp1252[c - 0x80])
        u = cp1252[c - 0x80];
    return ttfx_FindGlyphIndex(&ttf, u);
}

/* the hdmx record of a size (0: none) */
static ttfx_i32 tt_hdmx(LPTTFILE t, WORD ppem)
{
    WORD i;
    for (i = 0; t->hdmx && i < t->hdmxn; i++) {
        ttfx_i32 r = t->hdmx + 8 + (ttfx_i32)i * t->hdmxsize;
        if (ttfx_Byte(&ttf, r) == ppem)
            return r;
    }
    return 0;
}

/* a glyph's advance width at a size: hdmx's (hrec: the size's record,
   for a size as high as wide; 0: none); else with the size's bytecode
   state attached (TT_HINT_WIDTHS) the hinted advance, unless LTSH says
   the width is linear at that size; else scaled, rounded */
static int tt_width(LPTTFILE t, WORD g, WORD ppem, ttfx_i32 hrec, ttfx_scale sx, ttfx_scale sy)
{
    ttfx_u16 adv;
    int lsb;
    if (hrec)
        return ttfx_Byte(&ttf, hrec + 2 + g);
    if (ttf.bc) {
        BYTE lin = t->ltsh && g < ttfx_U16(&ttf, t->ltsh + 2) ? ttfx_Byte(&ttf, t->ltsh + 4 + g) : 0;
        ttfx_outline o;
        tt_used = 0;
        if ((!lin || ppem < lin) && ttfx_LoadOutline(&ttf, g, sx, sy, &o)) {
            int w = (int)((o.adv + 32) >> 6);
            ttfx_FreeOutline(&ttf, &o);
            return w;
        }
    }
    ttfx_GetGlyphHMetrics(&ttf, g, &adv, &lsb);
    return rnd(adv, ppem, t->upem);
}

/* A size as the driver gets it: a 3.x font in a global block of its own,
   as font_scale's scaled copies (font.c): FONTINFO at 42h, the character
   table at 94h (width, 32-bit offset), the face, the bits at an even
   offset after it, each character as many 8-pixel columns as its width
   needs, each column the cell's height. The base entry's FONTDIR values
   give the rest (weight, italic, character set, pitch and family, the
   first, last, default and break characters). The bits are made when
   the font is first drawn, the glyphs as their characters are. */
LPFONTINFO tt_info(XP xs)
{
    LPFONT s = xptr(xs), b = xptr(s->base);
    LPTTFILE t = xptr(b->ttf);
    WORD ppem = s->ppem, xp = s->xppem ? s->xppem : s->ppem, n, i, flen, first, last;
    int a, d;
    DWORD off, size, bits;
    BYTE __far *q;
    LPFONTINFO fi;
    BYTE dfbreak;
    HGLOBAL bch = 0;
    int arena = 0;
    ttfx_scale sy = 0, sx = 0;
    ttfx_i32 hrec;
    if (!tt_open(t))
        return 0;
    tt_load(t);
    /* hinted widths: the size's bytecode state (made now: fpgm, prep) */
    if ((tt_hint & (TT_HINT_WIDTHS | TTFX_HINT_BYTECODE)) == (TT_HINT_WIDTHS | TTFX_HINT_BYTECODE) &&
        s->sx != 2 && arena_get()) {
        arena = 1;
        sy = ttfx_ScaleForMappingEmToPixels(&ttf, ppem);
        sx = s->xppem ? ttfx_ScaleForMappingEmToPixels(&ttf, s->xppem) : sy;
        bch = tt_bc_get(b->ttf, ppem, s->xppem, sy, sx);
        s = xptr(xs);
        b = xptr(s->base);
        t = xptr(b->ttf);
    }
    tt_vert(t, ppem, &a, &d);
    if (s->sy == 2) {                   /* turned: usWin's, not VDMX's (GD19, "turn") */
        a = rnd(t->winA, ppem, t->upem);
        d = rnd(t->winD, ppem, t->upem);
    }
    first = s->first;
    last = s->last;
    dfbreak = s->brk;
    n = last - first + 2;
    for (flen = 0; s->face[flen]; flen++)
        ;
    bits = (0x94 + (DWORD)n * 6 + flen + 2) & ~1UL;
    s->hMem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, bits);
    q = s->hMem ? GlobalLock(s->hMem) : 0;
    if (!q) {
        if (s->hMem)
            GlobalFree(s->hMem);
        s->hMem = 0;
        tt_bc_put(bch);
        if (arena)
            arena_put();
        tt_close();
        return 0;
    }
    fi = (LPFONTINFO)(q + 0x42);
    fi->dfType = 0;                     /* a raster font, to the driver */
    fi->dfPoints = mul_div(ppem, 72, 96);
    fi->dfVertRes = fi->dfHorizRes = 96;
    fi->dfAscent = a;
    fi->dfPixHeight = a + d;
    fi->dfInternalLeading = a + d - ppem;
    fi->dfExternalLeading = rnd(t->gap, ppem, t->upem);
    fi->dfItalic = s->sx == 2 ? (char)0xFF : s->italic;      /* (sx 2: italic simulated) */
    fi->dfWeight = s->weight;
    fi->dfCharSet = s->charset;
    fi->dfPitchAndFamily = s->pitch;
    fi->dfAvgWidth = rnd(t->xavg, xp, t->upem);
    fi->dfMaxWidth = rnd(t->bboxw, xp, t->upem);
    fi->dfFirstChar = (BYTE)first;
    fi->dfLastChar = (BYTE)last;
    fi->dfDefaultChar = s->dflt;
    fi->dfBreakChar = dfbreak;
    fi->dfFace = 0x94 + (DWORD)n * 6;
    *(WORD __far *)q = 0x300;
    *(DWORD __far *)(q + 0x76) = (s->pitch & 1) ? 2 : 1;       /* dfFlags */
    mem_copy(q + (WORD)fi->dfFace, s->face, flen + 1);
    size = off = bits;
    if (ttf.post && ttf.os2) {
        s->upos = rnd(ttfx_I16(&ttf, ttf.post + 8), ppem, t->upem);
        s->uthick = rnd(ttfx_I16(&ttf, ttf.post + 10), ppem, t->upem);
        s->sthick = rnd(ttfx_I16(&ttf, ttf.os2 + 26), ppem, t->upem);
        s->spos = rnd(ttfx_I16(&ttf, ttf.os2 + 28), ppem, t->upem);
        if (s->uthick < 1)
            s->uthick = 1;
    }
    hrec = xp == ppem ? tt_hdmx(t, ppem) : 0;   /* (found once: the same for every glyph) */
    for (i = 0; i < n; i++) {
        WORD c = i < n - 1 ? first + i : first + dfbreak;      /* (the last: the break) */
        int w = tt_width(t, tt_glyph(t, (BYTE)c), xp, hrec, sx, sy);
        if (w < 0)
            w = 0;
        *(WORD __far *)(q + 0x94 + i * 6) = (WORD)w;
        *(DWORD __far *)(q + 0x94 + i * 6 + 2) = off;
        off += (DWORD)((w + 7) >> 3) * (WORD)(a + d);
    }
    size = off;
    *(DWORD __far *)(q + 2) = size;
    fi->dfBitsOffset = bits;
    fi->dfBitsPointer = MAKELP(SELECTOROF(q), OFFSETOF(q) + (WORD)bits);
    tt_bc_put(bch);
    if (arena)
        arena_put();
    tt_close();
    s = xptr(xs);
    s->bits = 0;
    mem_set(s->done, 0, sizeof s->done);
    s->fi = fi;
    return fi;
}

/* A .FOT's entry as EnumFonts and EnumFontFamilies give it (FN1 on 3.1,
   tests/fonts/fn1ref.txt): the TEXTMETRIC tt_info's size at ppem would
   give, but for the heights (the FONTDIR's weight, italic, character
   set, pitch and family and characters; 3.1's at 96 dpi are 32 pixels
   per em: Arial's tmHeight 36), then NEWTEXTMETRIC's ntmFlags (italic 1, bold 20h,
   neither 40h: NTM_REGULAR), ntmSizeEM (the units per em), ntmCellHeight
   (usWinAscent + usWinDescent: Arial 2288) and ntmAvgWidth
   (xAvgCharWidth) into ntm[0..4] (the flags a DWORD), the full name and
   the style (name records 4 and 2: "Arial Bold Italic", "Bold Italic").
   0: the file cannot be read. */
int tt_enum(XP xf, WORD ppem, TEXTMETRIC __far *tm, WORD __far *ntm, char __far *full,
            char __far *style)
{
    LPFONT f = xptr(xf);
    LPTTFILE t = xptr(f->ttf);
    int a, d;
    if (!tt_open(t))
        return 0;
    tt_load(t);
    f = xptr(xf);
    t = xptr(f->ttf);
    /* FN1 on 3.1: usWinAscent and usWinDescent scaled, each rounded, not
       VDMX's (Courier New 27 + 10, Times New Roman 29 + 7: VDMX has 26 +
       10 and 28 + 8 at 32) */
    a = rnd(t->winA, ppem, t->upem);
    d = rnd(t->winD, ppem, t->upem);
    mem_set(tm, 0, sizeof(TEXTMETRIC));
    tm->tmHeight = a + d;
    tm->tmAscent = a;
    tm->tmDescent = d;
    tm->tmInternalLeading = a + d - ppem;
    tm->tmExternalLeading = rnd(t->gap, ppem, t->upem);
    tm->tmAveCharWidth = rnd(t->xavg, ppem, t->upem);
    tm->tmMaxCharWidth = rnd(t->bboxw, ppem, t->upem);
    tm->tmWeight = f->weight;
    tm->tmItalic = f->italic;
    tm->tmUnderlined = f->underline;
    tm->tmStruckOut = f->strikeout;
    tm->tmFirstChar = f->first;
    tm->tmLastChar = f->last;
    tm->tmDefaultChar = f->dflt + f->first;
    tm->tmBreakChar = f->brk + f->first;
    tm->tmPitchAndFamily = f->pitch;
    tm->tmCharSet = f->charset;
    tm->tmDigitizedAspectX = tm->tmDigitizedAspectY = 96;
    /* (UNVERIFIED: the weight a face needs to be NTM_BOLD; 3.1's are
       400 and 700) */
    ntm[0] = (f->italic ? 1 : 0) | (f->weight >= 700 ? 0x20 : 0);
    if (!ntm[0])
        ntm[0] = 0x40;
    ntm[1] = 0;
    ntm[2] = t->upem;
    ntm[3] = t->winA + t->winD;
    ntm[4] = t->xavg;
    tt_name(4, full, 64);
    tt_name(2, style, 32);
    tt_close();
    return 1;
}

/* rasterise character index i of size s into its cell */
static void tt_draw(LPFONT s, LPTTFILE t, WORD i, ttfx_scale sc, ttfx_scale sx)
{
    BYTE __far *base = (BYTE __far *)s->fi - 0x42;
    WORD w = *(WORD __far *)(base + 0x94 + i * 6), h = s->fi->dfPixHeight, stride, r, c;
    DWORD off = *(DWORD __far *)(base + 0x94 + i * 6 + 2);
    ttfx_vertex TTFX_FAR *v;
    ttfx_bitmap bm;
    int nv;
    BYTE c8 = (BYTE)(i < (WORD)(s->fi->dfLastChar - s->fi->dfFirstChar + 1) ? s->fi->dfFirstChar + i
                                                                          : s->fi->dfFirstChar + s->fi->dfBreakChar);
    if (!w || !h)
        return;
    stride = (w + 7) >> 3;
    if ((DWORD)stride * h > 30000L)
        return;                         /* (a glyph over 30000 bytes: blank) */
    tt_used = 0;
    bm.pixels = ttfx_alloc(0, (DWORD)stride * h);
    if (!bm.pixels)
        return;
    mem_set(bm.pixels, 0, stride * h);
    bm.w = w;
    bm.h = h;
    bm.stride = stride;
    if (ttf.bc && s->sx != 2) {
        /* grid-fitted by the font's instructions */
        ttfx_outline o;
        if (ttfx_LoadOutline(&ttf, tt_glyph(t, c8), sx, sc, &o)) {
            ttfx_RenderOutline(&ttf, &bm, &o, 0, -s->fi->dfAscent);
            ttfx_FreeOutline(&ttf, &o);
            goto drawn;
        }
    }
    nv = ttfx_GetGlyphShape(&ttf, tt_glyph(t, c8), &v);
    if (nv && s->sx == 2) {
        /* simulated italic: slanted by a quarter of the height (in font
           units, before scaling). UNVERIFIED: 3.1's slant and whether it
           keeps the glyph inside its advance */
        int k;
        for (k = 0; k < nv; k++) {
            v[k].x += v[k].y / 4;
            v[k].cx += v[k].cy / 4;
        }
    }
    if (nv) {
        /* the origin at the cell's left, the baseline at row dfAscent */
        ttfx_Rasterize(&ttf, &bm, v, nv, sx, sc, 0, 0, 0, -s->fi->dfAscent);
        ttfx_FreeShape(&ttf, v);
    }
drawn:
    for (c = 0; c < stride; c++)
        for (r = 0; r < h; r++) {
            BYTE v8 = bm.pixels[r * stride + c];
            if (v8)
                *font_huge(base, off + (DWORD)c * h + r) = v8;
        }
}

/* FALSE: no room for the bits (the table's offsets are past the
   block's end: the text cannot be drawn) */
BOOL tt_glyphs(XP xs, LPCSTR str, int n)
{
    LPFONT s = xptr(xs), b;
    LPTTFILE t;
    LPFONTINFO fi;
    WORD k, nc;
    int opened = 0;
    ttfx_scale sc = 0, sx = 0;
    HGLOBAL bch = 0;
    if (!s->tt || !s->base || !s->fi || n <= 0 || !str)
        return TRUE;
    b = xptr(s->base);
    t = xptr(b->ttf);
    if (!s->bits) {                     /* the block grown to the bits */
        DWORD size = *(DWORD __far *)((BYTE __far *)s->fi - 0x42 + 2);
        HGLOBAL hn;
        BYTE __far *q;
        GlobalUnlock(s->hMem);
        hn = GlobalReAlloc(s->hMem, size, GMEM_MOVEABLE | GMEM_ZEROINIT);
        if (hn)
            s->hMem = hn;
        q = GlobalLock(s->hMem);
        if (!q)
            return FALSE;               /* (defensive: a moveable block's lock) */
        s->fi = fi = (LPFONTINFO)(q + 0x42);
        fi->dfBitsPointer = MAKELP(SELECTOROF(q), OFFSETOF(q) + (WORD)fi->dfBitsOffset);
        if (!hn)
            return FALSE;               /* no room (tried again next time) */
        s->bits = 1;
    }
    fi = s->fi;
    nc = fi->dfLastChar - fi->dfFirstChar + 1;
    for (k = 0; k < (WORD)n; k++) {
        BYTE ch = (BYTE)str[k];
        WORD i = ch >= fi->dfFirstChar && ch <= fi->dfLastChar ? ch - fi->dfFirstChar : fi->dfDefaultChar;
        if (i >= nc)
            continue;
        if (s->done[i >> 3] & (1 << (i & 7)))
            continue;
        if (!opened) {
            if (!tt_open(t) || !arena_get()) {
                tt_close();
                return TRUE;            /* (the block whole and zeroed: drawn blank) */
            }
            sc = ttfx_ScaleForMappingEmToPixels(&ttf, s->ppem);
            sx = s->xppem ? ttfx_ScaleForMappingEmToPixels(&ttf, s->xppem) : sc;
            if (s->sx != 2)
                bch = tt_bc_get(b->ttf, s->ppem, s->xppem, sc, sx);
            s = xptr(xs);
            b = xptr(s->base);
            t = xptr(b->ttf);
            fi = s->fi;
            opened = 1;
        }
        tt_draw(s, t, i, sc, sx);
        s->done[i >> 3] |= (BYTE)(1 << (i & 7));
    }
    if (opened) {
        tt_bc_put(bch);
        arena_put();
        tt_close();
    }
    return TRUE;
}

/* ---- outlines: turned text, GetGlyphOutline ---- */

/**
 * @brief A glyph's outline as TrueType points, grid-fitted by its
 *        instructions when the size has them, else as it is in the font.
 * @param g     the glyph
 * @param sx    the scale across
 * @param sy    the scale down
 * @param slant nonzero for a simulated italic
 * @param o     receives it (ttfx_FreeOutline; tt_used starts over with the
 *              next glyph)
 * @return FALSE when there is no memory
 */
static BOOL tt_outline(WORD g, ttfx_scale sx, ttfx_scale sy, int slant, ttfx_outline *o)
{
    ttfx_vertex __far *v;
    int nv, i, n = 0, nc = 0;
    tt_used = 0;
    if (ttf.bc && !slant && ttfx_LoadOutline(&ttf, g, sx, sy, o))
        return TRUE;
    mem_set(o, 0, sizeof *o);
    o->dropout = TTFX_DROP_SIMPLE;
    nv = ttfx_GetGlyphShape(&ttf, g, &v);
    if (!nv)
        return TRUE;                    /* (blank) */
    if ((DWORD)nv * (2 * sizeof(ttfx_point) + 2 + 2) > 60000L)
        return FALSE;
    o->mem = ttfx_alloc(0, (DWORD)nv * (2 * sizeof(ttfx_point) + 2 + 2));
    if (!o->mem)
        return FALSE;
    o->p = o->mem;
    o->on = (ttfx_u8 __far *)(o->p + 2 * nv);
    o->ends = (ttfx_u16 __far *)(o->on + 2 * nv);
    for (i = 0; i < nv; i++) {
        long x = v[i].x, cx = v[i].cx;
        if (slant) {                    /* (as tt_draw's) */
            x += v[i].y / 4;
            cx += v[i].cy / 4;
        }
        if (v[i].type == TTFX_vmove) {
            if (n)
                o->ends[nc++] = n - 1;
        } else if (v[i].type == TTFX_vcurve) {
            o->p[n].x = ttfx_Scale26(cx, sx);
            o->p[n].y = -ttfx_Scale26(v[i].cy, sy);
            o->on[n++] = 0;
        }
        o->p[n].x = ttfx_Scale26(x, sx);
        o->p[n].y = -ttfx_Scale26(v[i].y, sy);
        o->on[n++] = 1;
        /* (a contour's last point is its first again) */
        if (i + 1 == nv || v[i + 1].type == TTFX_vmove) {
            WORD first = nc ? o->ends[nc - 1] + 1 : 0;
            if ((WORD)n - 1 > first && o->p[n - 1].x == o->p[first].x && o->p[n - 1].y == o->p[first].y)
                n--;
        }
    }
    if (n)
        o->ends[nc++] = n - 1;
    o->n = n;
    o->nc = nc;
    return TRUE;
}

/**
 * @brief An outline's black box as 3.1 gives it (GD19, "ggo", "shape"): the
 *        dots whose middles it can hold, its ends rounded to nearest; all 0
 *        for a blank glyph.
 */
static void tt_box(const ttfx_outline *o, int *x0, int *y0, int *x1, int *y1)
{
    unsigned i;
    long lx = 0, ly = 0, hx = 0, hy = 0;
    for (i = 0; i < o->n; i++) {
        long x = o->p[i].x, y = o->p[i].y;
        if (!i || x < lx) lx = x;
        if (!i || x > hx) hx = x;
        if (!i || y < ly) ly = y;
        if (!i || y > hy) hy = y;
    }
    *x0 = (int)((lx + 32) >> 6);
    *y0 = (int)((ly + 32) >> 6);
    *x1 = (int)((hx + 32) >> 6);
    *y1 = (int)((hy + 32) >> 6);
    if (o->n && *x1 == *x0)
        ++*x1;
    if (o->n && *y1 == *y0)
        ++*y1;
}

/**
 * @brief An outline's points through a matrix of 16.16 numbers: x' = x m11
 *        + y m21, y' = x m12 + y m22, y counted upwards (MAT2's, SDK).
 */
static void tt_transform(ttfx_outline *o, long m11, long m12, long m21, long m22)
{
    unsigned i;
    for (i = 0; i < o->n; i++) {
        long x = o->p[i].x, y = -o->p[i].y;
        o->p[i].x = ttfx__MulDiv(x, m11, 0x10000L, 1) + ttfx__MulDiv(y, m21, 0x10000L, 1);
        o->p[i].y = -(ttfx__MulDiv(x, m12, 0x10000L, 1) + ttfx__MulDiv(y, m22, 0x10000L, 1));
    }
}

/**
 * @brief The font of a DC opened for its outlines: the file, the arena, the
 *        size's instructions.
 * @param s   the size's entry
 * @param sx  receives the scale across
 * @param sy  receives the scale down
 * @param bch receives what tt_shut wants
 * @return FALSE when that fails
 */
static BOOL tt_ready(LPFONT s, WORD ppem, WORD xppem, ttfx_scale *sx, ttfx_scale *sy, HGLOBAL *bch)
{
    LPFONT b = xptr(s->base);
    XP xt = b->ttf;
    *bch = 0;
    if (!tt_open(xptr(xt)))
        return FALSE;
    if (!arena_get()) {
        tt_close();
        return FALSE;
    }
    tt_load(xptr(xt));
    *sy = ttfx_ScaleForMappingEmToPixels(&ttf, ppem);
    *sx = xppem && xppem != ppem ? ttfx_ScaleForMappingEmToPixels(&ttf, xppem) : *sy;
    if (s->sx != 2)
        *bch = tt_bc_get(xt, ppem, xppem == ppem ? 0 : xppem, *sy, *sx);
    return TRUE;
}

/** @brief The counterpart of tt_ready. */
static void tt_shut(HGLOBAL bch)
{
    tt_bc_put(bch);
    arena_put();
    tt_close();
}

/**
 * @brief Draws characters along a line that is turned: each glyph's grid-
 *        fitted outline turned about its origin, which is a whole dot (GD19,
 *        "turn").
 * @param s   the spans, in the text's colour
 * @param xs  the DC's realized font
 * @param x   the line's start on the baseline
 * @param y
 * @param str the characters
 * @param n   how many
 * @param pos where each starts along the line
 * @param cs  the cosine of the angle, 16.16
 * @param sn  its sine (counter-clockwise)
 */
void tt_turned(SPANS *s, XP xs, int x, int y, LPCSTR str, int n, const int __far *pos, long cs,
               long sn)
{
    LPFONT f = xptr(xs);
    LPTTFILE t;
    ttfx_scale sx, sy;
    HGLOBAL bch;
    int i, aslant;
    void __far *held = 0;
    if (!tt_ready(f, f->ppem, f->xppem, &sx, &sy, &bch))
        return;
    /* across and down the outline is grid-fitted first; aslant it is as it
       is in the font (GD19) */
    aslant = cs && sn;
    if (aslant) {
        held = ttf.bc;
        ttf.bc = 0;
    }
    for (i = 0; i < n; i++) {
        LPFONTINFO fi;
        BYTE c = (BYTE)str[i];
        ttfx_outline o;
        ttfx_bitmap bm;
        int x0, y0, x1, y1, ox, oy, row, k, xl[128], nx, in;
        f = xptr(xs);
        t = xptr(((LPFONT)xptr(f->base))->ttf);
        fi = f->fi;
        if (c < fi->dfFirstChar || c > fi->dfLastChar)
            c = fi->dfDefaultChar + fi->dfFirstChar;
        if (!tt_outline(tt_glyph(t, c), sx, sy, f->sx == 2, &o) || !o.n)
            continue;
        if (aslant)
            o.dropout = TTFX_DROP_NONE;
        tt_transform(&o, cs, sn, -sn, cs);
        ttfx_OutlineBox(&o, &x0, &y0, &x1, &y1);
        if (x1 <= x0 || y1 <= y0)
            continue;
        bm.w = x1 - x0;
        bm.h = y1 - y0;
        bm.stride = (bm.w + 7) >> 3;
        if ((DWORD)bm.stride * bm.h > 30000L || !(bm.pixels = ttfx_alloc(0, (DWORD)bm.stride * bm.h)))
            continue;                   /* (as tt_draw: a glyph over 30000 bytes is blank) */
        mem_set(bm.pixels, 0, bm.stride * bm.h);
        ttfx_RenderOutline(&ttf, &bm, &o, x0, y0);
        ox = x + (int)ttfx__MulDiv(pos[i], cs, 0x10000L, 1) + x0;
        oy = y - (int)ttfx__MulDiv(pos[i], sn, 0x10000L, 1) + y0;
        for (row = 0; row < bm.h; row++) {
            const BYTE __far *p = bm.pixels + row * bm.stride;
            for (k = 0, nx = 0, in = 0; k <= bm.w; k++) {
                int on = k < bm.w && (p[k >> 3] & (0x80 >> (k & 7)));
                if (!on == !in)
                    continue;
                in = on;
                xl[nx++] = ox + k;
                if (nx == 128) {
                    spans_row(s, oy + row, xl, nx);
                    nx = 0;
                }
            }
            if (nx)
                spans_row(s, oy + row, xl, nx);
        }
    }
    if (aslant)
        ttf.bc = held;
    tt_shut(bch);
}

LPFONT tt_dc_font(LPDC dc)
{
    LPFONT f = dc_font(dc);
    return f && f->tt ? f : 0;
}

/* ---- the API ---- */

/* the DC's font, realized, if TrueType, with its base entry and file */
static LPFONT tt_hdc(HDC hdc, LPTTFILE __far *pt)
{
    LPDC dc = dc_get(hdc);
    LPFONT s, b;
    if (!dc || !font_realize(dc))
        return 0;
    dc = dc_get(hdc);
    s = dc_font(dc);
    if (!s || !s->tt || !s->base)
        return 0;
    b = xptr(s->base);
    *pt = xptr(b->ttf);
    return s;
}

/* the DC's x scale for a device width in logical units, its sign kept
   (SDK: ABC widths and kerning amounts are logical units, as
   GetCharWidth's: GD5 on 3.1); *num 0: MM_TEXT, as they are */
static void tt_logx(HDC hdc, int *num, int *den)
{
    LPDC dc = dc_get(hdc);
    *num = *den = 0;
    if (dc && dc->mapMode != 1) {
        *num = dc->wndExt.x < 0 ? -dc->wndExt.x : dc->wndExt.x;
        *den = dc->vpExt.x < 0 ? -dc->vpExt.x : dc->vpExt.x;
    }
}

static int tt_lx(int v, int num, int den)
{
    return num ? mul_div(v, num, den) : v;
}

/* GetFontData: bytes of the DC's TrueType font's file: of table t
   (its tag as four bytes in a DWORD, the first in the low byte; 0: the
   whole file) from offset off; buf NULL: the bytes there are (SDK) */
DWORD GDIAPI GetFontData(HDC hdc, DWORD table, DWORD off, void __far *buf, DWORD n)  /* GDI.311 */
{
    LPTTFILE t;
    LPFONT s = tt_hdc(hdc, &t);
    char tag[5];
    ttfx_i32 start = 0;
    ttfx_u32 len = 0;
    DWORD done = 0;
    if (!s || !tt_open(t))
        return 0xFFFFFFFFUL;
    if (table) {
        tag[0] = (char)table;
        tag[1] = (char)(table >> 8);
        tag[2] = (char)(table >> 16);
        tag[3] = (char)(table >> 24);
        tag[4] = 0;
        start = ttfx_FindTable(&ttf, tag, &len);
        if (!start) {
            tt_close();
            return 0xFFFFFFFFUL;
        }
    } else {
        len = (ttfx_u32)_llseek(tt_fh, 0, 2);
    }
    if (off > len) {
        tt_close();
        return 0xFFFFFFFFUL;
    }
    len -= off;
    if (!buf) {
        tt_close();
        return len;
    }
    if (n > len)
        n = len;
    while (done < n) {
        /* each piece within one of the buffer's segments (a far pointer's
           offset wraps) */
        BYTE __far *d = font_huge(buf, done);
        DWORD k = n - done, room = 0x10000UL - OFFSETOF(d);
        if (k > 0x8000UL)
            k = 0x8000UL;
        if (k > room)
            k = room;
        ttfx_Read(&ttf, start + (ttfx_i32)(off + done), d, (WORD)k);
        done += k;
    }
    tt_close();
    return done;
}

/* GetCharABCWidths: TrueType only (SDK; FALSE for other fonts). A is
   where the glyph's pixels start, B their width, C the rest of the
   advance; a blank glyph A 0, B 0, C the advance. The extents are the
   hinted outline's (with the font's instructions) as 3.1's are (GD13),
   else the unhinted glyph's; in logical units (SDK), C the advance's
   less A and B, so that the three add to GetCharWidth's. UNVERIFIED: B
   for a blank glyph */
BOOL GDIAPI GetCharABCWidths(HDC hdc, WORD first, WORD last, void __far *p) /* GDI.307 */
{
    LPTTFILE t;
    LPFONT s = tt_hdc(hdc, &t), b;
    short __far *abc = p;
    ttfx_scale sy, sx;
    WORD c;
    HGLOBAL bch = 0;
    int arena = 0, num, den;
    if (!s || !p || last < first || !tt_open(t))
        return FALSE;
    tt_logx(hdc, &num, &den);
    sy = ttfx_ScaleForMappingEmToPixels(&ttf, s->ppem);
    sx = s->xppem ? ttfx_ScaleForMappingEmToPixels(&ttf, s->xppem) : sy;
    if ((tt_hint & TTFX_HINT_BYTECODE) && s->sx != 2 && arena_get()) {
        arena = 1;
        b = xptr(s->base);
        bch = tt_bc_get(b->ttf, s->ppem, s->xppem, sy, sx);
    }
    for (c = first; c <= last; c++) {
        LPFONTINFO fi = s->fi;
        WORD i = c >= fi->dfFirstChar && c <= fi->dfLastChar ? c - fi->dfFirstChar : fi->dfDefaultChar;
        int w = *(WORD __far *)((BYTE __far *)fi - 0x42 + 0x94 + i * 6), x0, y0, x1, y1;
        ttfx_u16 g = tt_glyph(t, (BYTE)(fi->dfFirstChar + i));
        ttfx_outline o;
        tt_used = 0;
        if (ttf.bc && ttfx_LoadOutline(&ttf, g, sx, sy, &o)) {
            tt_box(&o, &x0, &y0, &x1, &y1);
            ttfx_FreeOutline(&ttf, &o);
        } else
            ttfx_GetGlyphBitmapBox(&ttf, g, sx, sy, 0, 0, &x0, &y0, &x1, &y1);
        if (x1 <= x0)
            x0 = x1 = 0;
        abc[0] = tt_lx(x0, num, den);
        abc[1] = tt_lx(x1 - x0, num, den);
        abc[2] = tt_lx(w, num, den) - abc[0] - abc[1];
        abc += 3;
        if (c == 0xFFFF)
            break;
    }
    tt_bc_put(bch);
    if (arena)
        arena_put();
    tt_close();
    return TRUE;
}

/* GetKerningPairs: every pair of the kern table (GD13 on 3.1: 908 for
   Liberation Sans, most of whose glyphs no ANSI character has), each
   glyph named by its last character, the amounts at the font's size,
   rounded, in logical units (SDK); 0 for other fonts */
int GDIAPI GetKerningPairs(HDC hdc, int n, void __far *p)          /* GDI.332 */
{
    LPTTFILE t;
    LPFONT s = tt_hdc(hdc, &t);
    WORD __far *kp = p;
    int k, nk, out = 0, num, den;
    WORD xp, c, first, last;
    WORD gl[256];                       /* each character's glyph */
    if (!s || !tt_open(t))
        return 0;
    tt_logx(hdc, &num, &den);
    nk = ttfx_GetKerningTableLength(&ttf);
    if (!p) {
        tt_close();
        return nk;
    }
    xp = s->xppem ? s->xppem : s->ppem;
    first = s->fi->dfFirstChar;
    last = s->fi->dfLastChar;
    for (c = first; c <= last; c++)
        gl[c] = tt_glyph(t, (BYTE)c);
    /* GD13 on 3.1: of the first n entries, those whose glyphs both have
       a character (Liberation Sans, n 4: 3 pairs) */
    for (k = 0; k < nk && k < n; k++) {
        ttfx_u16 g1, g2;
        int adv;
        WORD c1 = 0, c2 = 0;
        ttfx_GetKerningEntry(&ttf, k, &g1, &g2, &adv);
        /* the characters with those glyphs: the last of each (GD13 on
           3.1: Arial's space glyph is A0h's, not 20h's) */
        for (c = first; c <= last; c++) {
            if (gl[c] == g1)
                c1 = c;
            if (gl[c] == g2)
                c2 = c;
        }
        if (!c1 || !c2)
            continue;
        kp[0] = c1;
        kp[1] = c2;
        kp[2] = (WORD)tt_lx(rnd(adv, xp, t->upem), num, den);
        kp += 3;
        out++;
    }
    tt_close();
    return out;
}

/* the SDK's types for GetGlyphOutline */
typedef struct { WORD fract; short value; } FIXED;
typedef struct { FIXED eM11, eM12, eM21, eM22; } MAT2;
typedef struct {
    WORD gmBlackBoxX, gmBlackBoxY;
    POINT gmptGlyphOrigin;
    short gmCellIncX, gmCellIncY;
} GLYPHMETRICS;

/* a native outline being written: its bytes, and where (0: only counted) */
typedef struct {
    BYTE __far *buf;
    DWORD at;
} NATIVE;

static void nat_word(NATIVE *w, WORD v)
{
    if (w->buf)
        *(WORD __far *)font_huge(w->buf, w->at) = v;
    w->at += 2;
}

/** @brief A point: x and y as 16.16 numbers, y upwards. */
static void nat_point(NATIVE *w, long x, long y)
{
    x <<= 10;
    y = -y << 10;
    nat_word(w, LOWORD(x));
    nat_word(w, HIWORD(x));
    nat_word(w, LOWORD(y));
    nat_word(w, HIWORD(y));
}

/**
 * @brief An outline as GGO_NATIVE gives it (SDK: TTPOLYGONHEADER and
 *        TTPOLYCURVE records).
 *
 * Each contour from its first point on the curve; runs of points on it are
 * TT_PRIM_LINE records, runs from one off it to the next on it
 * TT_PRIM_QSPLINE ones. The line back to the start is not written, a curve
 * back to it ends with the start (GD19, "ggo").
 *
 * @param o   the outline
 * @param buf where to, or NULL
 * @return the bytes
 */
static DWORD tt_native(const ttfx_outline *o, BYTE __far *buf)
{
    NATIVE w;
    unsigned c, first = 0;
    w.buf = buf;
    w.at = 0;
    for (c = 0; c < o->nc; c++) {
        unsigned n = o->ends[c] - first + 1, s, k, m;
        DWORD head = w.at, rec;
#define PT(i) (first + (s + (i)) % n)
        for (s = 0; s < n && !(o->on[first + s] & 1); s++)
            ;
        if (n < 2 || s == n) {          /* (UNVERIFIED: a contour with no point on it) */
            first += n;
            continue;
        }
        nat_word(&w, 0);
        nat_word(&w, 0);
        nat_word(&w, 24);               /* TT_POLYGON_TYPE */
        nat_word(&w, 0);
        nat_point(&w, o->p[PT(0)].x, o->p[PT(0)].y);
        for (k = 1; k < n; ) {
            int line = o->on[PT(k)] & 1;
            rec = w.at;
            nat_word(&w, line ? 1 : 2);
            nat_word(&w, 0);
            m = 0;
            if (line)
                for (; k < n && (o->on[PT(k)] & 1); k++, m++) {
                    /* (a point before a curve ends the lines) */
                    nat_point(&w, o->p[PT(k)].x, o->p[PT(k)].y);
                }
            else
                for (; k <= n; k++, m++) {
                    int on = o->on[PT(k)] & 1;
                    nat_point(&w, o->p[PT(k)].x, o->p[PT(k)].y);
                    if (on) {
                        k++;
                        m++;
                        break;
                    }
                }
            if (buf)
                *(WORD __far *)font_huge(buf, rec + 2) = m;
        }
        if (buf)
            *(DWORD __far *)font_huge(buf, head) = w.at - head;
        first += n;
#undef PT
    }
    return w.at;
}

/**
 * @brief GetGlyphOutline (SDK): a TrueType character's black box and cell
 *        advance, its bitmap or its outline, through a matrix, all in the
 *        device's dots (GD19, "ggo", "ggom").
 *
 * A matrix that only stretches is the size's instructions run at the
 * stretched size; one that mirrors or turns by a right angle turns the
 * grid-fitted outline, any other the outline as it is in the font.
 *
 * @param hdc the DC, with a TrueType font
 * @param c   the character
 * @param fmt GGO_METRICS (0), GGO_BITMAP (1; rows of whole DWORDs, top
 *            first), GGO_NATIVE (2)
 * @param gm  receives the metrics
 * @param n   the buffer's length; 0 or no buffer: only the length wanted
 * @param buf the buffer
 * @param mat the matrix
 * @return the bytes of the format, 0 for GGO_METRICS and any other format;
 *         -1 for a DC without a TrueType font; for a buffer too short the
 *         length wanted for a bitmap, 0000FFFFh for an outline, as 3.1
 */
DWORD GDIAPI GetGlyphOutline(HDC hdc, WORD c, WORD fmt, GLYPHMETRICS __far *gm, DWORD n,
                             void __far *buf, const MAT2 __far *mat)  /* GDI.309 */
{
    LPTTFILE t;
    LPFONT s = tt_hdc(hdc, &t);
    LPFONTINFO fi;
    ttfx_scale sx, sy;
    HGLOBAL bch;
    ttfx_outline o;
    long m11 = 0x10000L, m12 = 0, m21 = 0, m22 = 0x10000L;
    WORD ppem, xppem, g;
    int x0, y0, x1, y1, w;
    DWORD size = 0;
    if (!s)
        return 0xFFFFFFFFUL;
    if (mat) {
        m11 = *(const long __far *)&mat->eM11;
        m12 = *(const long __far *)&mat->eM12;
        m21 = *(const long __far *)&mat->eM21;
        m22 = *(const long __far *)&mat->eM22;
    }
    ppem = s->ppem;
    xppem = s->xppem ? s->xppem : ppem;
    if (!m12 && !m21 && m11 > 0 && m22 > 0 && (m11 != 0x10000L || m22 != 0x10000L)) {
        long px = ttfx__MulDiv(xppem, m11, 0x10000L, 1), py = ttfx__MulDiv(ppem, m22, 0x10000L, 1);
        if (px > 0 && px < 0x4000 && py > 0 && py < 0x4000) {
            xppem = (WORD)px;
            ppem = (WORD)py;
            m11 = m22 = 0x10000L;
        }
    }
    if (!tt_ready(s, ppem, xppem, &sx, &sy, &bch))
        return 0xFFFFFFFFUL;
    s = tt_dc_font(dc_get(hdc));
    t = xptr(((LPFONT)xptr(s->base))->ttf);
    fi = s->fi;
    c &= 0xFF;
    if (c < fi->dfFirstChar || c > fi->dfLastChar)
        c = fi->dfDefaultChar + fi->dfFirstChar;
    g = tt_glyph(t, (BYTE)c);
    w = tt_width(t, g, xppem, xppem == ppem ? tt_hdmx(t, ppem) : 0, sx, sy);
    if (!((!m12 && !m21) || (!m11 && !m22))) {
        tt_bc_put(bch);
        bch = 0;
    }
    if (!tt_outline(g, sx, sy, s->sx == 2, &o)) {
        tt_shut(bch);
        return 0xFFFFFFFFUL;
    }
    if (m12 || m21 || m11 != 0x10000L || m22 != 0x10000L)
        tt_transform(&o, m11, m12, m21, m22);
    {
        tt_box(&o, &x0, &y0, &x1, &y1);
    }
    if (gm) {
        gm->gmBlackBoxX = x1 - x0;
        gm->gmBlackBoxY = y1 - y0;
        gm->gmptGlyphOrigin.x = x0;
        gm->gmptGlyphOrigin.y = -y0;
        gm->gmCellIncX = (short)ttfx__MulDiv(w, m11, 0x10000L, 1);
        gm->gmCellIncY = (short)ttfx__MulDiv(w, m12, 0x10000L, 1);
    }
    if (fmt == 1) {
        WORD stride = (WORD)(((x1 - x0 + 31) >> 5) << 2), y;
        size = (DWORD)stride * (WORD)(y1 - y0);
        if (buf && n >= size && size) {
            ttfx_bitmap bm;
            bm.w = x1 - x0;
            bm.h = y1 - y0;
            bm.stride = stride;
            bm.pixels = size < 60000L ? ttfx_alloc(0, size) : 0;
            if (!bm.pixels)
                size = 0xFFFFFFFFUL;
            else {
                mem_set(bm.pixels, 0, (WORD)size);
                ttfx_RenderOutline(&ttf, &bm, &o, x0, y0);
                for (y = 0; y < (WORD)size; y++)
                    *font_huge(buf, y) = bm.pixels[y];
            }
        }
    } else if (fmt == 2) {
        size = tt_native(&o, 0);
        if (buf && n) {
            if (n < size)
                size = 0xFFFFL;
            else
                tt_native(&o, buf);
        }
    }
    tt_shut(bch);
    return size;
}

/** @brief A height in font units at a size, in logical units, its sign kept. */
static short otm_y(LPDC dc, long v, WORD ppem, WORD upem)
{
    int d = otm_round(v, ppem, upem);
    if (dc->mapMode != 1) {
        long a = dc->wndExt.y, b = dc->vpExt.y;
        d = mul_div(d, (int)(a < 0 ? -a : a), (int)(b < 0 ? -b : b));
    }
    return d;
}

/** @brief The same for a width. */
static short otm_x(LPDC dc, long v, WORD ppem, WORD upem)
{
    int d = otm_round(v, ppem, upem);
    if (dc->mapMode != 1) {
        long a = dc->wndExt.x, b = dc->vpExt.x;
        d = mul_div(d, (int)(a < 0 ? -a : a), (int)(b < 0 ? -b : b));
    }
    return d;
}

/**
 * @brief GetOutlineTextMetrics (SDK): an OUTLINETEXTMETRIC and its names, from
 *        the font's tables at the DC's size (GD19, "otm").
 *
 * The widths, too, are at the size's height, whatever lfWidth asked.
 * otmsCapEmHeight and otmsXHeight are half and a quarter of the em whatever
 * the font (every font there); otmusMinimumPPEM is 0.
 *
 * @param hdc the DC, with a TrueType font
 * @param n   the buffer's length: no more is written
 * @param buf the buffer, or NULL to ask the length
 * @return the length, or 1 with a buffer; 0 without a TrueType font
 */
WORD GDIAPI GetOutlineTextMetrics(HDC hdc, WORD n, void __far *buf)  /* GDI.308 */
{
    LPTTFILE t;
    LPFONT s = tt_hdc(hdc, &t);
    LPDC dc;
    XP x;
    BYTE __far *o;
    WORD at, k, p, u, len;
    ttfx_i32 os2, hh, post;
    static const BYTE ids[4] = { 1, 4, 2, 3 };      /* family, face (the full name), style, the
                                                       unique name */
    long under, thick, cap;
    BOOL ok;
    if (!s)
        return 0;
    x = xalloc(0x72 + 4 * 128);
    if (!x)
        return 0;
    s = tt_hdc(hdc, &t);
    if (!s || !tt_open(t)) {
        xfree(x);
        return 0;
    }
    tt_load(t);
    dc = dc_get(hdc);
    o = xptr(x);
    p = s->ppem;
    u = t->upem;
    os2 = ttf.os2;
    hh = ttf.hhea;
    post = ttf.post;
    GetTextMetrics(hdc, (TEXTMETRIC __far *)(o + 2));
#define OS2(off) (os2 ? (long)ttfx_I16(&ttf, os2 + (off)) : 0L)
#define PUTY(at, v) *(short __far *)(o + (at)) = otm_y(dc, v, p, u)
#define PUTX(at, v) *(short __far *)(o + (at)) = otm_x(dc, v, p, u)
#define PUT(at, v) *(short __far *)(o + (at)) = (short)(v)
    if (os2) {
        ttfx_Read(&ttf, os2 + 32, o + 0x22, 10);    /* PANOSE */
        PUT(0x2C, OS2(62));             /* fsSelection */
        PUT(0x2E, OS2(8));              /* fsType */
    }
    PUT(0x30, ttfx_I16(&ttf, hh + 18));
    PUT(0x32, ttfx_I16(&ttf, hh + 20));
    if (post)                           /* tenths of a degree, rounded down */
        PUT(0x34, (long)ttfx_I16(&ttf, post + 4) * 10 + (((long)ttfx_U16(&ttf, post + 6) * 10) >> 16));
    PUT(0x36, u);
    PUTY(0x38, OS2(68));
    PUTY(0x3A, OS2(70));
    PUTY(0x3C, OS2(72));
    cap = u / 2;
    PUTY(0x3E, cap);
    PUTY(0x40, cap / 2);
    {
        int bx0, by0, bx1, by1;
        ttfx_GetFontBoundingBox(&ttf, &bx0, &by0, &bx1, &by1);
        PUTX(0x42, bx0);
        PUTY(0x44, by1);
        PUTX(0x46, bx1);
        PUTY(0x48, by0);
    }
    PUTY(0x4A, ttfx_I16(&ttf, hh + 4));
    PUTY(0x4C, ttfx_I16(&ttf, hh + 6));
    PUTY(0x4E, ttfx_I16(&ttf, hh + 8));
    PUTX(0x52, OS2(10));                /* the subscripts' size and offset */
    PUTY(0x54, OS2(12));
    PUTX(0x56, OS2(14));
    PUTY(0x58, OS2(16));
    PUTX(0x5A, OS2(18));                /* the superscripts' */
    PUTY(0x5C, OS2(20));
    PUTX(0x5E, OS2(22));
    PUTY(0x60, OS2(24));
    PUTY(0x62, OS2(26));                /* the strike-out's size and position */
    PUTY(0x64, OS2(28));
    under = post ? ttfx_I16(&ttf, post + 8) : 0;
    thick = post ? ttfx_I16(&ttf, post + 10) : 0;
    PUTY(0x66, under);
    PUTY(0x68, thick);
    for (at = 0x72, k = 0; k < 4; k++) {
        PUT(0x6A + 2 * k, at);
        at += tt_name(ids[k], (char __far *)o + at, 128) + 1;
    }
    tt_close();
    len = at;
    PUT(0, (len + 1) & ~1);
    ok = buf != 0;
    if (ok)
        mem_copy(buf, o, min(n, len));
    xfree(x);
    return ok ? 1 : len;
}

/* ---- CreateScalableFontResource: writing a .FOT ---- */

/* a name record as ANSI (platform 3 Unicode, US English; else Macintosh
   Roman), at most n - 1 characters */
static int tt_name(int id, char __far *out, int n)
{
    BYTE buf[256];
    int len = ttfx_GetFontNameString(&ttf, buf, sizeof buf, 3, 1, 0x409, id), i, k = 0;
    if (len < 0)
        len = ttfx_GetFontNameString(&ttf, buf, sizeof buf, 3, 0, 0x409, id);
    if (len >= 0) {
        for (i = 0; i + 1 < len && i + 1 < (int)sizeof buf && k < n - 1; i += 2)
            out[k++] = buf[i] ? '?' : (char)buf[i + 1];
    } else {
        len = ttfx_GetFontNameString(&ttf, buf, sizeof buf, 1, 0, 0, id);
        for (i = 0; i < len && i < (int)sizeof buf && k < n - 1; i++)
            out[k++] = (char)buf[i];
    }
    out[k] = 0;
    return k;
}

static void put16(BYTE __far *p, WORD v)
{
    p[0] = (BYTE)v;
    p[1] = (BYTE)(v >> 8);
}

static void put32(BYTE __far *p, DWORD v)
{
    put16(p, (WORD)v);
    put16(p + 2, (WORD)(v >> 16));
}

/* w16's own DOS stub: prints a line and ends */
static const BYTE fot_stub[] = {
    0x0E, 0x1F, 0xBA, 0x0E, 0x00, 0xB4, 0x09, 0xCD, 0x21, 0xB8, 0x01, 0x4C, 0xCD, 0x21
};
static const char fot_msg[] = "w16 TrueType font resource, not a program.\r\n$";

#define FOT_NE 0x80
#define FOT_SIZE 0x600

/* The .FOT as 3.1's (the reference install's 14 .FOT files read as data:
   their NE header, resource table and resources; the FONTDIR entry's
   every field derived from the .TTF matches 3.1's for all of them): a
   module without code or data (flags 8000h, expected version 3.00),
   module name the .FOT's file name, description "FONTRES:" and the
   face; a FONTDIR resource (its name "FONTDIR") of one entry and a
   resource of type CCh, number 1, holding lpszFontFile as given, 128
   bytes (GD13: 3.1's for Liberation Sans byte for byte but this). The
   entry, in font units: dfVersion 200h, dfSize 95h, dfCopyright the
   marker 3.1's have ("Windows! Windows! Windows!", then 10h 03h 01h 01h;
   UNVERIFIED whether 3.1 checks it), dfType 3 with OS/2 fsSelection's
   low byte above, dfPoints the units per em, resolutions 72, dfAscent
   usWinAscent, dfInternalLeading usWinAscent + usWinDescent - em,
   dfExternalLeading as tmExternalLeading's, dfItalic FFh for an italic
   font, dfWeight usWeightClass, dfCharSet 2 for a symbol cmap, else 0,
   dfPixHeight usWinAscent + usWinDescent, dfPitchAndFamily 6 (vector,
   TrueType) | 1 unless post says fixed pitch, with the family from
   PANOSE (fixed pitch or monospaced proportion: FF_MODERN; serif style
   11-13: FF_SWISS; 0 or 1: FF_DONTCARE; else FF_ROMAN), dfAvgWidth
   xAvgCharWidth, dfMaxWidth head's xMax - xMin, characters 1Eh-FFh
   (default 1, break 2 after the first), dfFace 76h, dfReserved head's
   lowestRecPPEM, F0000000h added for a symbol font (Arial 11, Wingdings
   12, Liberation Sans 8 on 3.1: GD13); then an
   empty device name, the family name, the full name and the style
   (name records 1, 4 and 2). w16's DOS stub is its own. UNVERIFIED:
   fHidden (not stored), and the header fields no program reads. */
BOOL GDIAPI CreateScalableFontResource(WORD hidden, LPCSTR fot, LPCSTR ttfile, LPCSTR curpath)  /* GDI.310 */
{
    TTFILE t;
    HGLOBAL hb;
    BYTE __far *b, __far *ne, __far *rt, __far *e, __far *q;
    char family[64], full[64], style[64], module[9];
    WORD i, k, off, fdir, fdlen, ttlen, nr;
    int fh, panose1, panose3, fixed;
    long o;
    LPCSTR base;
    (void)hidden;
    /* (a name of 128 characters or more is no path DOS can open, and the
       .FOT's 600h bytes have no room for it) */
    if (!fot || !ttfile || lstrlen(ttfile) >= 128)
        return FALSE;
    mem_set(&t, 0, sizeof t);
    k = 0;
    if (curpath)
        for (; curpath[k] && k < 120; k++)
            t.path[k] = curpath[k];
    if (k && t.path[k - 1] != '\\' && t.path[k - 1] != ':')
        t.path[k++] = '\\';
    for (i = 0; ttfile[i] && k < 127; i++)
        t.path[k++] = ttfile[i];
    if (!tt_open(&t))
        return FALSE;
    tt_load(&t);
    hb = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, FOT_SIZE);
    b = hb ? GlobalLock(hb) : 0;
    if (!b) {
        if (hb)
            GlobalFree(hb);
        tt_close();
        return FALSE;
    }
    tt_name(1, family, sizeof family);
    tt_name(4, full, sizeof full);
    tt_name(2, style, sizeof style);
    /* the module name: the .FOT's file name, without extension */
    for (base = fot, i = 0; fot[i]; i++)
        if (fot[i] == '\\' || fot[i] == '/' || fot[i] == ':')
            base = fot + i + 1;
    for (i = 0; i < 8 && base[i] && base[i] != '.'; i++)
        module[i] = base[i] >= 'a' && base[i] <= 'z' ? base[i] - 32 : base[i];
    module[i] = 0;

    /* MZ header and stub */
    b[0] = 'M';
    b[1] = 'Z';
    put16(b + 2, FOT_SIZE % 512);
    put16(b + 4, (FOT_SIZE + 511) / 512);
    put16(b + 8, 4);                    /* header paragraphs */
    put16(b + 0x0C, 0xFFFF);
    put16(b + 0x10, 0xB8);              /* SP */
    put16(b + 0x18, 0x40);              /* relocations at */
    put32(b + 0x3C, FOT_NE);
    mem_copy(b + 0x40, fot_stub, sizeof fot_stub);
    mem_copy(b + 0x40 + sizeof fot_stub, fot_msg, sizeof fot_msg);

    /* NE header */
    ne = b + FOT_NE;
    ne[0] = 'N';
    ne[1] = 'E';
    ne[2] = 5;
    ne[3] = 10;
    put16(ne + 0x0C, 0x8000);           /* a library without data */
    put16(ne + 0x22, 0x40);             /* segment table (none) */
    put16(ne + 0x24, 0x40);             /* resource table */
    put16(ne + 0x32, 4);
    put16(ne + 0x34, 2);                /* resources */
    ne[0x36] = 2;                       /* Windows */
    put16(ne + 0x3E, 0x0300);
    /* the resource table: FONTDIR (named), CCh number 1, the names */
    rt = ne + 0x40;
    put16(rt, 4);
    ttlen = (WORD)((lstrlen(ttfile) + 1 + 15) & ~15);
    if (ttlen < 128)
        ttlen = 128;
    off = 0x400;                        /* the resources, from 400h */
    put16(rt + 2, 0x8007);
    put16(rt + 4, 1);
    put16(rt + 10, (WORD)((off + ttlen) >> 4));
    fdir = off + ttlen;
    put16(rt + 14, 0x0C50);
    /* (the FONTDIR's length and name offset: below) */
    put16(rt + 22, 0x80CC);
    put16(rt + 24, 1);
    put16(rt + 30, off >> 4);
    put16(rt + 32, ttlen >> 4);
    put16(rt + 34, 0x0C50);
    put16(rt + 36, 0x8001);
    put16(rt + 42, 0);                  /* end of types */
    put16(rt + 16, 44);                 /* the FONTDIR's name, at 44 */
    rt[44] = 7;
    mem_copy(rt + 45, "FONTDIR", 7);
    rt[52] = 0;                         /* end of names */
    /* resident names: the module */
    q = rt + 53;
    put16(ne + 0x26, (WORD)(q - ne));
    nr = lstrlen(module);
    q[0] = (BYTE)nr;
    mem_copy(q + 1, module, nr);
    q += 1 + nr + 2;
    *q++ = 0;
    put16(ne + 0x28, (WORD)(q - ne));   /* module references: none */
    put16(ne + 0x2A, (WORD)(q - ne));   /* imported names */
    *q++ = 0;
    put16(ne + 0x04, (WORD)(q - ne));   /* entry table: empty */
    put16(ne + 0x06, 2);
    q += 2;
    /* non-resident names: the description */
    put32(ne + 0x2C, (DWORD)(q - b));
    nr = 8 + lstrlen(family);
    q[0] = (BYTE)nr;
    mem_copy(q + 1, "FONTRES:", 8);
    mem_copy(q + 9, family, nr - 8);
    q += 1 + nr + 2;
    *q++ = 0;
    put16(ne + 0x20, (WORD)(1 + nr + 2 + 1));

    /* the CCh resource: the file name as given */
    mem_copy(b + off, ttfile, lstrlen(ttfile));
    /* the FONTDIR */
    q = b + fdir;
    put16(q, 1);
    put16(q + 2, 0);
    e = q + 4;
    put16(e, 0x200);
    put32(e + 2, 0x95);
    mem_copy(e + 6, "Windows! Windows! Windows!", 26);
    e[33] = 0x10;
    e[34] = 0x03;
    e[35] = 0x01;
    e[36] = 0x01;
    o = ttf.os2;
    put16(e + 66, (WORD)((o ? ttfx_Byte(&ttf, o + 63) : 0) << 8 | 3));
    put16(e + 68, t.upem);
    put16(e + 70, 72);
    put16(e + 72, 72);
    put16(e + 74, t.winA);
    put16(e + 76, t.winA + t.winD - t.upem);
    put16(e + 78, t.gap);
    e[80] = o && (ttfx_Byte(&ttf, o + 63) & 1) ? 0xFF : 0;
    put16(e + 83, o ? ttfx_U16(&ttf, o + 4) : 400);
    e[85] = t.symbol ? 2 : 0;
    put16(e + 88, t.winA + t.winD);
    panose1 = o ? ttfx_Byte(&ttf, o + 33) : 0;
    panose3 = o ? ttfx_Byte(&ttf, o + 35) : 0;
    fixed = ttf.post && ttfx_U32(&ttf, ttf.post + 12) != 0;
    e[90] = (BYTE)((fixed || panose3 == 9 ? 0x30 : panose1 >= 11 && panose1 <= 13 ? 0x20 :
                    panose1 <= 1 ? 0x00 : 0x10) | (fixed ? 0 : 1) | 6);
    put16(e + 91, t.xavg);
    put16(e + 93, t.bboxw);
    e[95] = 0x1E;
    e[96] = 0xFF;
    e[97] = 1;
    e[98] = 2;
    put32(e + 105, 0x76);
    put32(e + 109, (t.symbol ? 0xF0000000UL : 0) | ttfx_U16(&ttf, ttf.head + 46));
    q = e + 113;
    *q++ = 0;                           /* the device: none */
    for (i = 0; family[i]; i++)
        *q++ = family[i];
    *q++ = 0;
    for (i = 0; full[i]; i++)
        *q++ = full[i];
    *q++ = 0;
    for (i = 0; style[i]; i++)
        *q++ = style[i];
    *q++ = 0;
    fdlen = (WORD)((q - (b + fdir) + 15) & ~15);
    put16(rt + 12, fdlen >> 4);
    tt_close();
    fh = _lcreat(fot, 0);
    k = fh >= 0 && _lwrite(fh, b, fdir + fdlen) == fdir + fdlen;
    if (fh >= 0)
        _lclose(fh);
    GlobalUnlock(hb);
    GlobalFree(hb);
    return k;
}
