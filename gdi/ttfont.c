/**
 * @file ttfont.c
 * @brief TrueType fonts in GDI: .FOT entries in the font table, sizes
 *        realized as 3.x bitmap fonts the display driver draws (the handover
 *        the integer-scaled raster fonts use, font.c font_scale), glyphs
 *        rasterised by gdi/ttf/ttfx.c when a character is first drawn.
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
 * - advance widths: hdmx's at that ppem (across, for dots that are not
 *   square: the 'hdmx' specification), else the advance scaled and
 *   rounded where the LTSH table says the width is linear, else the
 *   hinted advance (the phantom points' after the glyph's program: 3.1's
 *   Arial W is 79 at 79 ppem, not 75), as TT_HINT_WIDTHS asks.
 *
 * Glyphs are grid-fitted by the font's own instructions (gdi/ttf/ttfbc.c,
 * TTFX_HINT_BYTECODE: fpgm and prep run once a size, the state kept for
 * the four most recent sizes), else by w16's autohinter.
 *
 * A glyph's origin is its first phantom point, xMin less the left side
 * bearing ('hmtx' specification), which is not x 0 in every font: 160 of
 * Symbol's 192 glyphs have another, up to half the em away.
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
    BYTE symbol;                        /* a symbol font, by OS/2's first and last character */
    BYTE first, last;                   /* the characters it says it has, as Windows' codes */
    WORD base;                          /* not 0: the map's code for a character less the character */
} TTFILE;
typedef TTFILE __far *LPTTFILE;

#define OF_SHARE_DENY_NONE 0x0040
#define OF_EXIST 0x4000
#define SEM_NOOPENFILEERRORBOX 0x8000
#define SYMBOL_CHARSET 2
#define NAME_FAMILY 1                   /* name records */
#define NAME_STYLE 2
#define NAME_UNIQUE 3
#define NAME_FULL 4

#define RT_TTNAME 204                   /* the .FOT's resource naming the .TTF */

static int tt_name(int id, char __far *out, int n);

/* ---- reading the file: one open file at a time, through ttfx's cache ---- */

static ttfx_font ttf;
static int tt_fh = -1;
static HGLOBAL tt_cache_h;
static BYTE __far *tt_cache;
/* (Liberation's 224 characters lie on 81 to 117 pages; fewer slots than that
   find nothing again, since the characters are gone through in turn) */
#define TT_CACHE TTFX_CACHE_BYTES(120)
#define TT_CACHE_LEAST TTFX_CACHE_BYTES(8)      /* (short of memory) */
/** The file whose pages the cache has, and its date and time; "" for none. */
static char tt_kept[130];
static DWORD tt_kept_date;

/**
 * @brief ttfx's reader: bytes of the open file. @return how many were read
 */
static unsigned tt_read(void *user, ttfx_u32 off, void TTFX_FAR *dst, unsigned len)
{
    WORD n;
    (void)user;
    if (_llseek(tt_fh, (long)off, 0) != (long)off) {
        tt_kept[0] = 0;
        return 0;
    }
    n = _lread(tt_fh, dst, len);
    if (n == 0xFFFF) {
        tt_kept[0] = 0;
        return 0;
    }
    return n;
}

static void tt_bc_put(HGLOBAL h);

/** @brief Closes the file and unlocks the cache. */
static void tt_close(void)
{
    if (tt_fh >= 0)
        _lclose(tt_fh);
    tt_fh = -1;
    if (tt_cache)
        GlobalUnlock(tt_cache_h);
    tt_cache = 0;
}

/**
 * @brief Gets the cache, locked.
 *
 * It may be discarded while no file is open. What it has read of the last font
 * stays for the next use: a font without hdmx has all its characters hinted for
 * each new size, and reading it again each time took w16 minutes where 3.1 took
 * a second (probe FN13).
 */
static BOOL tt_cache_get(void)
{
    WORD size = TT_CACHE;
    tt_cache = tt_cache_h ? GlobalLock(tt_cache_h) : 0;
    if (tt_cache)
        return TRUE;
    tt_kept[0] = 0;
    if (tt_cache_h)
        GlobalFree(tt_cache_h);
    tt_cache_h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DISCARDABLE | GMEM_SHARE, size);
    if (!tt_cache_h) {
        size = TT_CACHE_LEAST;
        tt_cache_h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DISCARDABLE | GMEM_SHARE, size);
    }
    tt_cache = tt_cache_h ? GlobalLock(tt_cache_h) : 0;
    return tt_cache != 0;
}

/**
 * @brief Open the file (file handles belong to the calling task: each use opens
 * and closes it)
 */
static int tt_open(LPTTFILE t)
{
    BYTE of[136];               /* an OFSTRUCT: date and time at 4, the path at 8 */
    WORD em;
    DWORD date;
    if (t->bad || !tt_cache_get())
        return 0;
    em = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    tt_fh = OpenFile(t->path, of, OF_SHARE_DENY_NONE);
    SetErrorMode(em);
    if (tt_fh < 0) {
        tt_close();
        t->bad = 1;
        return 0;
    }
    date = *(DWORD *)(of + 4);
    if (tt_kept[0] && date == tt_kept_date && !str_icmp((LPCSTR)of + 8, tt_kept)) {
        ttf.bc = 0;
        return 1;
    }
    mem_copy(tt_kept, of + 8, sizeof tt_kept - 2);
    tt_kept_date = date;
    if (!ttfx_InitFont(&ttf, tt_read, 0, 0, tt_cache, (unsigned)GlobalSize(tt_cache_h), 0)) {
        tt_kept[0] = 0;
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

/** @brief A block for ttfx, from the arena. @return it, or NULL: no room */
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

/** @brief Gives ttfx's block back, if it is the last one taken. */
void ttfx_free(void *alloc, void TTFX_FAR *q)
{
    BYTE __far *p = (BYTE __far *)q - 2;
    (void)alloc;
    if (p + *(WORD __far *)p == tt_arena + tt_used)
        tt_used -= *(WORD __far *)p;
}

/** @brief Gets the arena, empty. @return FALSE: no memory */
static int arena_get(void)
{
    if (!tt_arena_h)
        tt_arena_h = GlobalAlloc(GMEM_MOVEABLE, TT_ARENA);
    tt_arena = tt_arena_h ? GlobalLock(tt_arena_h) : 0;
    tt_used = 0;
    return tt_arena != 0;
}

/** @brief Frees the arena. */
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

/**
 * @brief Makes a size's state: its font program and control value program
 *        run (the file open, the arena got).
 * @param sx    the scale across
 * @param sy    the scale down
 * @param ppem  the size
 * @param xppem ... across
 * @return its block, locked, and attached to ttf; 0: none (the autohinter
 *         then)
 */
static HGLOBAL tt_bc_make(ttfx_scale sx, ttfx_scale sy, WORD ppem, WORD xppem)
{
    ttfx_u32 bytes = ttfx_bcBytes(&ttf);
    /* (GMEM_SHARE: GDI's, not the drawing task's: the cache outlives it;
       a task's blocks go when it ends) */
    HGLOBAL h = bytes ? GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, bytes) : 0;
    void __far *p = h ? GlobalLock(h) : 0;
    if (p && ttfx_bcPrepare(&ttf, p, bytes, sx, sy, xppem, ppem))
        return h;
    if (p)
        GlobalUnlock(h);
    if (h)
        GlobalFree(h);
    ttf.bc = 0;
    return 0;
}

/**
 * @brief Attaches a size's state to ttf, made now if it is new.
 * @param xt    the base entry's TTFILE
 * @param ppem  the size
 * @param xppem ... across, 0 for the same
 * @param sy    the scale down
 * @param sx    the scale across
 * @return its block, locked, for tt_bc_put; 0: none (the autohinter then)
 */
static HGLOBAL tt_bc_get(XP xt, WORD ppem, WORD xppem, ttfx_scale sy, ttfx_scale sx)
{
    int i, old = 0;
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
            if (ttf.bc)
                return h;
            GlobalUnlock(h);
            return 0;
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
    /* (0 is remembered: not tried again) */
    return tt_bcs[old].h = tt_bc_make(sx, sy, ppem, xppem ? xppem : ppem);
}

/** @brief Detaches a size's state. @param h tt_bc_get's block, or 0 */
static void tt_bc_put(HGLOBAL h)
{
    ttf.bc = 0;
    if (h)
        GlobalUnlock(h);
}

/**
 * @brief A TTFILE goes: its sizes' states too.
 */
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

/* ---- a size in use: the file open, the arena got, its state attached ---- */

typedef struct {
    ttfx_scale sx, sy;                  /* pixels a font unit, across and down */
    HGLOBAL bc;                         /* tt_bc_get's */
} TTUSE;

static void tt_load(LPTTFILE t);

/**
 * @brief Opens a size.
 * @param s     its entry
 * @param ppem  the size (or another, for GetGlyphOutline's matrix)
 * @param xppem ... across, 0 for the same
 * @param u     receives what is needed; tt_shut ends its use
 * @return FALSE: the file cannot be read, or there is no memory
 */
static BOOL tt_ready(LPFONT s, WORD ppem, WORD xppem, TTUSE *u)
{
    XP xt = ((LPFONT)xptr(s->base))->ttf;
    if (xppem == ppem)
        xppem = 0;
    if (!tt_open(xptr(xt)))
        return FALSE;
    if (!arena_get()) {
        tt_close();
        return FALSE;
    }
    tt_load(xptr(xt));
    u->sy = ttfx_ScaleForMappingEmToPixels(&ttf, ppem);
    u->sx = xppem ? ttfx_ScaleForMappingEmToPixels(&ttf, xppem) : u->sy;
    u->bc = s->sx != 2 ? tt_bc_get(xt, ppem, xppem, u->sy, u->sx) : 0;  /* (2: slanted) */
    return TRUE;
}

/** @brief Ends the use of a size. */
static void tt_shut(TTUSE *u)
{
    tt_bc_put(u->bc);
    arena_put();
    tt_close();
}

/* ---- the font table ---- */

/**
 * @brief A .FOT's FONTDIR entry: TrueType if the module has the resource naming
 * its .TTF and that file is found (OpenFile's search: the current
 * directory, the Windows and System directories, the PATH)
 */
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
    em = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    fh = OpenFile(name, of, OF_EXIST);  /* the full path */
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

/**
 * @brief Is a TrueType entry one the mapper may take: TrueType on, its file there and valid?
 */
int tt_usable(LPFONT f)
{
    return tt_enabled && f->ttf && !((LPTTFILE)xptr(f->ttf))->bad;
}

/** @brief Frees what a base entry has of its own, as it goes. */
void tt_free(LPFONT f)
{
    if (f->tt && !f->base && f->ttf) {
        tt_bc_forget(f->ttf);
        xfree(f->ttf);
    }
}

/**
 * @brief The heights and widths of the whole font: OS/2's, else hhea's, and
 *        head's box.
 */
static void load_heights(LPTTFILE t)
{
    ttfx_i32 o = ttf.os2;
    int a, d, l, x0, y0, x1, y1;
    ttfx_GetFontVMetrics(&ttf, &a, &d, &l);
    if (o) {
        t->winA = (short)ttfx_U16(&ttf, o + 74);
        t->winD = (short)ttfx_U16(&ttf, o + 76);
        t->xavg = ttfx_I16(&ttf, o + 2);
    }
    /* (also for a malformed font's usWin values that add to nothing; hhea's
       no better: the em, so that a size's height grows with it) */
    if (!o || (long)t->winA + t->winD <= 0) {
        t->winA = a;
        t->winD = -d;
    }
    if ((long)t->winA + t->winD <= 0) {
        t->winA = t->upem;
        t->winD = 0;
    }
    /* the OpenType specification's external leading for Windows */
    t->gap = max(l - ((t->winA + t->winD) - (a - d)), 0);
    ttfx_GetFontBoundingBox(&ttf, &x0, &y0, &x1, &y1);
    t->bboxw = x1 - x0;
}

/** @brief VDMX's group of the first ratio that is 1:1 or any ratio. @return it, 0 for none */
static DWORD load_vdmx(void)
{
    ttfx_u32 len;
    ttfx_i32 o = ttfx_FindTable(&ttf, "VDMX", &len), r;
    WORD n, i;
    if (!o)
        return 0;
    n = ttfx_U16(&ttf, o + 4);
    for (i = 0, r = o + 6; i < n; i++, r += 4) {
        BYTE x = ttfx_Byte(&ttf, r + 1), y0 = ttfx_Byte(&ttf, r + 2), y1 = ttfx_Byte(&ttf, r + 3);
        if (!x || (x == 1 && y0 <= 1 && y1 >= 1))
            return o + ttfx_U16(&ttf, o + 6 + 4L * n + 2L * i);
    }
    return 0;
}

/** @brief Whether the map has any of the characters 21h-7Eh, counted from base. */
static BOOL has_letters(WORD base)
{
    WORD c;
    for (c = 0x21; c < 0x7F; c++)
        if (ttfx_FindGlyphIndex(&ttf, (long)base + c))
            return TRUE;
    return FALSE;
}

/**
 * @brief Whether it is a symbol font, and its characters.
 *
 * As on 3.1 (FN12): OS/2's usFirstCharIndex and usLastCharIndex say so, both
 * above FFh, and not the kind of character map. Its first character is then
 * 20h to Windows, whatever its code. A Microsoft Symbol map with plain codes
 * belongs to an ordinary font (GitHub issue 8: NoteWorthy Composer's).
 *
 * Different on purpose: where a Microsoft Symbol map has none of the codes
 * that go with this, but the other kind, plain or from F020h on, those are
 * used. 3.1 draws nothing but empty boxes for such a font.
 */
static void load_range(LPTTFILE t)
{
    ttfx_i32 o = ttf.os2;
    BOOL mssym = ttf.index_map_platform == TTFX_PLATFORM_ID_MICROSOFT &&
                 ttf.index_map_encoding == TTFX_MS_EID_SYMBOL;
    WORD first = mssym ? 0xF020 : 0x20, last = mssym ? 0xF0FF : 0xFF, n;
    if (o) {
        first = ttfx_U16(&ttf, o + 64);
        last = ttfx_U16(&ttf, o + 66);
    }
    t->symbol = first > 0xFF && last > 0xFF;
    t->first = 0x20;
    t->last = 0xFF;
    if (t->symbol) {
        t->base = first - 0x20;
        n = last - first;               /* (last below first: as many as there can be) */
        if (n < 0xFF - 0x20)
            t->last = (BYTE)(0x20 + n);
    } else {
        if (first > 0x20 && first <= 0xFF)
            t->first = (BYTE)first;
        if (last >= t->first && last < 0xFF)
            t->last = (BYTE)last;
    }
    if (mssym && !has_letters(t->base))
        t->base = t->symbol ? 0 : 0xF000;
}

/** @brief Reads what the tables say of the whole font, the first time (the file open). */
static void tt_load(LPTTFILE t)
{
    ttfx_u32 len;
    if (t->loaded)
        return;
    t->loaded = 1;
    t->upem = ttf.unitsPerEm;
    load_heights(t);
    load_range(t);
    t->vdmx = load_vdmx();
    t->ltsh = ttfx_FindTable(&ttf, "LTSH", &len);
    t->hdmx = ttfx_FindTable(&ttf, "hdmx", &len);
    if (t->hdmx) {
        t->hdmxn = ttfx_U16(&ttf, t->hdmx + 2);
        t->hdmxsize = ttfx_U32(&ttf, t->hdmx + 4);
    }
}

/** @brief A value in font units at a size, rounded to nearest. */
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

/**
 * @brief TmAscent and tmDescent at a size.
 */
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

/**
 * @brief The size (pixels per em) a request height h asks, and the size across
 * for a width w (*xppem; 0: the same).
 * - h < 0: a character height, the ppem itself.
 * - h > 0: a cell height. Fitted to GD11 on 3.1 (217 of 227 cell
 *   heights of Arial, Times New Roman, Courier New and Symbol; the rest
 *   within a ppem: very small sizes, and Times 12, which 3.1 makes 9
 *   where this gives 10): h x upem / (usWinAscent + usWinDescent + the
 *   external leading), rounded down; down while the cell is taller than
 *   h; then up while the cell is shorter than h and the next is not
 *   taller. (Arial 60 gives 52 although 53 has the same 60-pixel cell;
 *   Symbol 47 gives 38 where 37 has the same cell.)
 * - w: GD11 on 3.1: tmAveCharWidth comes out as w, so the size across is
 *   w x upem / xAvgCharWidth, rounded. UNVERIFIED: tmMaxCharWidth and
 *   the widths then differ from 3.1's by a pixel or two (Arial 16 x 200:
 *   3.1 476, this 474).
 */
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

/**
 * @brief A character's glyph: by its Unicode, in a symbol font counted from
 *        its first character, which is 20h (load_range).
 */
static WORD tt_glyph(LPTTFILE t, BYTE c)
{
    WORD g;
    if (t->symbol || t->base)
        return c < 0x20 ? 0 : ttfx_FindGlyphIndex(&ttf, (long)t->base + c);
    if (c >= 0x80 && c < 0xA0 && cp1252[c - 0x80]) {
        g = ttfx_FindGlyphIndex(&ttf, cp1252[c - 0x80]);
        if (g || c != 0x80)             /* (a font older than the Euro: 80h is 80h) */
            return g;
    }
    return ttfx_FindGlyphIndex(&ttf, c);
}

/**
 * @brief The hdmx record of a size: the specification takes the em's width
 *        in pixels where dots are not square. Records go up by size.
 * @param t    the font
 * @param ppem the size across
 * @return its place in the file, 0 for none
 */
static ttfx_i32 tt_hdmx(LPTTFILE t, WORD ppem)
{
    ttfx_i32 r = t->hdmx + 8;
    WORD i;
    if (!t->hdmx || ppem > 0xFF)
        return 0;
    for (i = t->hdmxn; i; i--, r += t->hdmxsize) {
        BYTE size = ttfx_Byte(&ttf, r);
        if (size >= ppem)
            return size == ppem ? r : 0;
    }
    return 0;
}

/** @brief Does the LTSH table say that a glyph's width is linear at a size? @param ppem down */
static BOOL tt_linear(LPTTFILE t, WORD g, WORD ppem)
{
    BYTE from = t->ltsh && g < ttfx_U16(&ttf, t->ltsh + 2) ? ttfx_Byte(&ttf, t->ltsh + 4 + g) : 0;
    return from && ppem >= from;
}

/**
 * @brief A glyph's advance width at a size.
 * @param t     the font
 * @param g     the glyph
 * @param ppem  the size across
 * @param yppem ... and down
 * @param hrec  the size's hdmx record (tt_hdmx), 0 for none
 * @param u     the size in use (hinted widths: TT_HINT_WIDTHS), or NULL
 * @return hdmx's width; else, unless it is linear, the hinted one; else the
 *         advance scaled and rounded
 */
static int tt_width(LPTTFILE t, WORD g, WORD ppem, WORD yppem, ttfx_i32 hrec, const TTUSE *u)
{
    ttfx_u16 adv;
    if (hrec && g + 2UL < t->hdmxsize)
        return ttfx_Byte(&ttf, hrec + 2 + g);
    if (u && ttf.bc && !tt_linear(t, g, yppem)) {
        ttfx_outline o;
        tt_used = 0;
        if (ttfx_LoadOutline(&ttf, g, u->sx, u->sy, &o)) {
            adv = (ttfx_u16)((o.adv + 32) >> 6);
            ttfx_FreeOutline(&ttf, &o);
            return (short)adv;
        }
    }
    ttfx_GetGlyphHMetrics(&ttf, g, &adv, 0);
    return rnd(adv, ppem, t->upem);
}

/** @brief A glyph's origin in font units: xMin less the left side bearing ('hmtx'). */
static int tt_origin(WORD g)
{
    int x0, y0, x1, y1, lsb;
    if (!ttfx_GetGlyphBox(&ttf, g, &x0, &y0, &x1, &y1))
        return 0;
    ttfx_GetGlyphHMetrics(&ttf, g, 0, &lsb);
    return x0 - lsb;
}

/**
 * @brief A glyph's shape as it is in the font, from its origin on.
 * @param g     the glyph
 * @param slant for a simulated italic: slanted by a quarter of the height.
 *              UNVERIFIED: 3.1's slant and whether it keeps the glyph inside
 *              its advance
 * @param pv    receives its vertices, in font units (ttfx_FreeShape)
 * @return how many, 0 for a blank glyph
 */
static int tt_shape(WORD g, BOOL slant, ttfx_vertex TTFX_FAR **pv)
{
    int n = ttfx_GetGlyphShape(&ttf, g, pv), k, x0 = n ? tt_origin(g) : 0;
    ttfx_vertex TTFX_FAR *v = *pv;
    if (x0 || slant)
        for (k = 0; k < n; k++, v++) {
            v->x -= x0;
            v->cx -= x0;
            if (slant) {
                v->x += v->y / 4;
                v->cx += v->cy / 4;
            }
        }
    return n;
}

/**
 * @brief Fills in a size's FONTINFO: the font's metrics scaled, the rest
 *        from the base entry's FONTDIR values.
 * @param q the image, zeroed
 * @param s the size's entry
 * @param t the font
 * @param xppem the size across
 */
static void info_fill(LPFNT3 q, LPFONT s, LPTTFILE t, WORD xppem)
{
    LPFONTINFO fi = &q->fi;
    WORD ppem = s->ppem;
    int a, d;
    if (s->sy == 2) {                   /* turned: usWin's, not VDMX's (GD19, "turn") */
        a = rnd(t->winA, ppem, t->upem);
        d = rnd(t->winD, ppem, t->upem);
    } else
        tt_vert(t, ppem, &a, &d);
    q->head.dfVersion = 0x300;
    q->dfFlags = s->pitch & TMPF_VARIABLE ? DFF_PROPORTIONAL : DFF_FIXED;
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
    fi->dfAvgWidth = rnd(t->xavg, xppem, t->upem);
    fi->dfMaxWidth = rnd(t->bboxw, xppem, t->upem);
    fi->dfFirstChar = s->first;
    fi->dfLastChar = s->last;
    fi->dfDefaultChar = s->dflt;
    fi->dfBreakChar = s->brk;
}

/** @brief A size's underline and strike-out: the 'post' and OS/2 tables'. */
static void info_lines(LPFONT s, LPTTFILE t)
{
    if (!ttf.post || !ttf.os2)
        return;
    s->upos = rnd(ttfx_I16(&ttf, ttf.post + 8), s->ppem, t->upem);
    s->uthick = max(rnd(ttfx_I16(&ttf, ttf.post + 10), s->ppem, t->upem), 1);
    s->sthick = rnd(ttfx_I16(&ttf, ttf.os2 + 26), s->ppem, t->upem);
    s->spos = rnd(ttfx_I16(&ttf, ttf.os2 + 28), s->ppem, t->upem);
}

/**
 * @brief Fills in a size's character table.
 * @param q     the image, its FONTINFO filled in
 * @param t     the font
 * @param xppem the size across
 * @param yppem ... and down
 * @param u     the size in use, or NULL
 * @param off   where the bits begin
 * @return where they end
 */
static DWORD info_chars(LPFNT3 q, LPTTFILE t, WORD xppem, WORD yppem, const TTUSE *u, DWORD off)
{
    LPFONTINFO fi = &q->fi;
    ttfx_i32 hrec = tt_hdmx(t, xppem);
    WORD n = fi->dfLastChar - fi->dfFirstChar + 1, i;
    for (i = 0; i <= n; i++) {          /* (the last: the break) */
        BYTE c = (BYTE)(fi->dfFirstChar + (i < n ? i : fi->dfBreakChar));
        int w = max(tt_width(t, tt_glyph(t, c), xppem, yppem, hrec, u), 0);
        q->glyph[i].width = w;
        q->glyph[i].off = off;
        off += (DWORD)((w + 7) >> 3) * (WORD)fi->dfPixHeight;
    }
    return off;
}

/**
 * @brief A size as the driver gets it: a 3.x font in a global block of its
 *        own, as font_scale's scaled copies (font.c).
 *
 * The character table, the face, the bits at an even offset after it, each
 * character as many 8-pixel columns as its width needs, each column the
 * cell's height. The bits are made when the font is first drawn, the glyphs
 * as their characters are.
 *
 * @param xs the size's entry
 * @return its FONTINFO, or NULL: no memory, or the file cannot be read
 */
LPFONTINFO tt_info(XP xs)
{
    LPFONT s = xptr(xs);
    XP xt = ((LPFONT)xptr(s->base))->ttf;
    LPTTFILE t = xptr(xt);
    WORD xppem = s->xppem ? s->xppem : s->ppem, flen = lstrlen(s->face);
    DWORD face = FNT3_HEAD + (DWORD)(s->last - s->first + 2) * sizeof(GLYPH3);
    DWORD bits = (face + flen + 2) & ~1UL;
    BOOL hinted = (tt_hint & TT_HINT_WIDTHS) && (tt_hint & TTFX_HINT_BYTECODE) && s->sx != 2;
    TTUSE u;
    LPFNT3 q;
    /* (hinted widths: the size's state is made now, fpgm and prep) */
    if (hinted && !tt_ready(s, s->ppem, s->xppem, &u))
        hinted = FALSE;
    if (!hinted) {
        if (!tt_open(t))
            return 0;
        tt_load(t);
    }
    s = xptr(xs);
    t = xptr(xt);
    q = font_image(s, bits);
    if (q) {
        info_fill(q, s, t, xppem);
        info_lines(s, t);
        q->fi.dfFace = face;
        mem_copy((BYTE __far *)q + (WORD)face, s->face, flen + 1);
        q->head.dfSize = info_chars(q, t, xppem, s->ppem, hinted ? &u : 0, bits);
        q->fi.dfBitsOffset = bits;
        q->fi.dfBitsPointer = MAKELP(SELECTOROF(q), OFFSETOF(q) + (WORD)bits);
    }
    if (hinted)
        tt_shut(&u);
    else
        tt_close();
    if (!q)
        return 0;
    s = xptr(xs);
    s->bits = 0;
    mem_set(s->done, 0, sizeof s->done);
    return s->fi = &q->fi;
}

/**
 * @brief A .FOT's entry as EnumFonts and EnumFontFamilies give it (FN1 on 3.1,
 * tests/fonts/fn1ref.txt): the TEXTMETRIC tt_info's size at ppem would
 * give, but for the heights (the FONTDIR's weight, italic, character
 * set, pitch and family and characters; 3.1's at 96 dpi are 32 pixels
 * per em: Arial's tmHeight 36), then NEWTEXTMETRIC's ntmFlags (italic 1, bold 20h,
 * neither 40h: NTM_REGULAR), ntmSizeEM (the units per em), ntmCellHeight
 * (usWinAscent + usWinDescent: Arial 2288) and ntmAvgWidth
 * (xAvgCharWidth) into ntm[0..4] (the flags a DWORD), the full name and
 * the style (name records 4 and 2: "Arial Bold Italic", "Bold Italic").
 * 0: the file cannot be read.
 */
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
    tt_name(NAME_FULL, full, 64);
    tt_name(NAME_STYLE, style, 32);
    tt_close();
    return 1;
}

#define GLYPH_MAX 30000L                /* a bigger glyph's bitmap is not made: it is blank */

/**
 * @brief Rasterises a glyph, its origin at the bitmap's left and its baseline
 *        in a row.
 * @param bm    the bitmap, zeroed
 * @param g     the glyph
 * @param base  the baseline's row
 * @param slant for a simulated italic
 * @param u     the size in use
 */
static void tt_raster(ttfx_bitmap *bm, WORD g, int base, BOOL slant, const TTUSE *u)
{
    ttfx_vertex TTFX_FAR *v;
    ttfx_outline o;
    int n;
    if (ttf.bc && !slant && ttfx_LoadOutline(&ttf, g, u->sx, u->sy, &o)) {
        /* grid-fitted by the font's instructions */
        ttfx_RenderOutline(&ttf, bm, &o, 0, -base);
        ttfx_FreeOutline(&ttf, &o);
        return;
    }
    n = tt_shape(g, slant, &v);
    if (n) {
        ttfx_Rasterize(&ttf, bm, v, n, u->sx, u->sy, 0, 0, 0, -base);
        ttfx_FreeShape(&ttf, v);
    }
}

/**
 * @brief Draws a character of a size into its place in the image.
 * @param s the size's entry
 * @param t the font
 * @param i the character's number in the font
 * @param u the size in use
 */
static void tt_draw(LPFONT s, LPTTFILE t, WORD i, const TTUSE *u)
{
    LPFONTINFO fi = s->fi;
    LPFNT3 q = FNT_OF(fi);
    WORD w = q->glyph[i].width, h = fi->dfPixHeight, stride = (w + 7) >> 3, r, c;
    ttfx_bitmap bm;
    if (!w || !h || (DWORD)stride * h > GLYPH_MAX)
        return;
    tt_used = 0;
    bm.pixels = ttfx_alloc(0, (DWORD)stride * h);
    if (!bm.pixels)
        return;
    mem_set(bm.pixels, 0, stride * h);
    bm.w = w;
    bm.h = h;
    bm.stride = stride;
    tt_raster(&bm, tt_glyph(t, (BYTE)(fi->dfFirstChar + i)), fi->dfAscent, s->sx == 2, u);
    /* rows of the bitmap to columns of the font */
    for (c = 0; c < stride; c++) {
        const BYTE __far *p = bm.pixels + c;
        DWORD off = q->glyph[i].off + (DWORD)c * h;
        for (r = 0; r < h; r++, p += stride)
            if (*p)
                *(BYTE __far *)huge_ptr(q, off + r) = *p;
    }
}

/** @brief A character's number in a font; the default one's for one it has not. */
static WORD tt_number(LPFONTINFO fi, WORD c)
{
    return c >= fi->dfFirstChar && c <= fi->dfLastChar ? c - fi->dfFirstChar : fi->dfDefaultChar;
}

/**
 * @brief Draws the characters of a text that are not drawn yet.
 * @param xs  the size's entry
 * @param str the text
 * @param n   its characters
 * @return FALSE: no room for the bits (the table's offsets are past the
 *         block's end: the text cannot be drawn)
 */
BOOL tt_glyphs(XP xs, LPCSTR str, int n)
{
    LPFONT s = xptr(xs);
    XP xt;
    BOOL ready = FALSE;
    TTUSE u;
    if (!s->tt || !s->base || !s->fi || n <= 0 || !str)
        return TRUE;
    if (!s->bits && !font_image_grow(s))
        return FALSE;
    xt = ((LPFONT)xptr(s->base))->ttf;
    for (; n > 0; n--) {
        WORD i = tt_number(s->fi, (BYTE)*str++);
        BYTE bit = 1 << (i & 7);
        if (i > (WORD)(s->fi->dfLastChar - s->fi->dfFirstChar) || (s->done[i >> 3] & bit))
            continue;
        if (!ready) {
            if (!tt_ready(s, s->ppem, s->xppem, &u))
                return TRUE;            /* (the block whole and zeroed: drawn blank) */
            ready = TRUE;
            s = xptr(xs);
        }
        tt_draw(s, xptr(xt), i, &u);
        s->done[i >> 3] |= bit;
    }
    if (ready)
        tt_shut(&u);
    return TRUE;
}

/* ---- outlines: turned text, GetGlyphOutline ---- */

/**
 * @brief A glyph's shape as TrueType points at a size.
 * @param v  the shape
 * @param nv its vertices
 * @param u  the size
 * @param o  receives the points, zeroed
 * @return FALSE when there is no memory
 */
static BOOL tt_points(const ttfx_vertex TTFX_FAR *v, int nv, const TTUSE *u, ttfx_outline *o)
{
    /* (two points a vertex, a flag for each, a contour's end) */
    DWORD bytes = (DWORD)nv * (2 * sizeof(ttfx_point) + 2 + 2);
    int i, n = 0, nc = 0;
    o->mem = bytes <= 60000L ? ttfx_alloc(0, bytes) : 0;
    if (!o->mem)
        return FALSE;
    o->p = o->mem;
    o->on = (ttfx_u8 __far *)(o->p + 2 * nv);
    o->ends = (ttfx_u16 __far *)(o->on + 2 * nv);
    for (i = 0; i < nv; i++, v++) {
        if (v->type == TTFX_vmove) {
            if (n)
                o->ends[nc++] = n - 1;
        } else if (v->type == TTFX_vcurve) {
            o->p[n].x = ttfx_Scale26(v->cx, u->sx);
            o->p[n].y = -ttfx_Scale26(v->cy, u->sy);
            o->on[n++] = 0;
        }
        o->p[n].x = ttfx_Scale26(v->x, u->sx);
        o->p[n].y = -ttfx_Scale26(v->y, u->sy);
        o->on[n++] = 1;
        /* (a contour's last point is its first again) */
        if (i + 1 == nv || v[1].type == TTFX_vmove) {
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
 * @brief A glyph's outline as TrueType points, grid-fitted by its
 *        instructions when the size has them, else as it is in the font.
 * @param g     the glyph
 * @param u     the size in use
 * @param slant for a simulated italic
 * @param o     receives it (ttfx_FreeOutline; tt_used starts over with the
 *              next glyph)
 * @return FALSE when there is no memory
 */
static BOOL tt_outline(WORD g, const TTUSE *u, BOOL slant, ttfx_outline *o)
{
    ttfx_vertex TTFX_FAR *v;
    int n;
    tt_used = 0;
    if (ttf.bc && !slant && ttfx_LoadOutline(&ttf, g, u->sx, u->sy, o))
        return TRUE;
    mem_set(o, 0, sizeof *o);
    o->dropout = TTFX_DROP_SIMPLE;
    n = tt_shape(g, slant, &v);
    return !n || tt_points(v, n, u, o); /* (none: blank) */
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
 * @brief Draws a bitmap's pixels as spans.
 * @param s  the spans, begun
 * @param bm the bitmap
 * @param x  where its top left goes
 * @param y  ...
 */
static void bitmap_spans(SPANS *s, const ttfx_bitmap *bm, int x, int y)
{
    const BYTE __far *p = bm->pixels;
    int xs[128], row, k, n;
    BOOL in;
    for (row = 0; row < bm->h; row++, p += bm->stride) {
        for (k = 0, n = 0, in = FALSE; k <= bm->w; k++) {
            BOOL on = k < bm->w && (p[k >> 3] & (0x80 >> (k & 7)));
            if (on == in)
                continue;
            in = on;
            xs[n++] = x + k;
            if (n == sizeof xs / sizeof xs[0]) {
                spans_row(s, y + row, xs, n);
                n = 0;
            }
        }
        if (n)
            spans_row(s, y + row, xs, n);
    }
}

/**
 * @brief Draws characters along a line that is turned: each glyph's grid-
 *        fitted outline turned about its origin, which is a whole dot (GD19,
 *        "turn").
 * @param s   the spans, in the text's colour
 * @param xs  the DC's realized font
 * @param x   the line's start on the baseline
 * @param y   ...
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
    XP xt = ((LPFONT)xptr(f->base))->ttf;
    TTUSE u;
    void __far *held;
    /* across and down the outline is grid-fitted first; aslant it is as it
       is in the font (GD19) */
    BOOL aslant = cs && sn;
    int i;
    if (!tt_ready(f, f->ppem, f->xppem, &u))
        return;
    held = ttf.bc;
    if (aslant)
        ttf.bc = 0;
    for (i = 0; i < n; i++) {
        LPFONTINFO fi;
        ttfx_outline o;
        ttfx_bitmap bm;
        int x0, y0, x1, y1;
        f = xptr(xs);
        fi = f->fi;
        if (!tt_outline(tt_glyph(xptr(xt), (BYTE)(fi->dfFirstChar + tt_number(fi, (BYTE)str[i]))), &u,
                        f->sx == 2, &o) || !o.n)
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
        if ((DWORD)bm.stride * bm.h > GLYPH_MAX || !(bm.pixels = ttfx_alloc(0, (DWORD)bm.stride * bm.h)))
            continue;
        mem_set(bm.pixels, 0, bm.stride * bm.h);
        ttfx_RenderOutline(&ttf, &bm, &o, x0, y0);
        bitmap_spans(s, &bm, x + (int)ttfx__MulDiv(pos[i], cs, 0x10000L, 1) + x0,
                     y - (int)ttfx__MulDiv(pos[i], sn, 0x10000L, 1) + y0);
    }
    ttf.bc = held;
    tt_shut(&u);
}

/** @brief A DC's realized font, if it is a TrueType one. */
LPFONT tt_dc_font(LPDC dc)
{
    LPFONT f = dc_font(dc);
    return f && f->tt ? f : 0;
}

/* ---- the API ---- */

/**
 * @brief The DC's font, realized, if TrueType, with its base entry and file.
 */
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

/**
 * @brief The DC's x scale for a device width in logical units, its sign kept
 * (SDK: ABC widths and kerning amounts are logical units, as
 * GetCharWidth's: GD5 on 3.1); *num 0: MM_TEXT, as they are.
 */
static void tt_logx(HDC hdc, int *num, int *den)
{
    LPDC dc = dc_get(hdc);
    *num = *den = 0;
    if (dc && dc->mapMode != MM_TEXT) {
        *num = dc->wndExt.x < 0 ? -dc->wndExt.x : dc->wndExt.x;
        *den = dc->vpExt.x < 0 ? -dc->vpExt.x : dc->vpExt.x;
    }
}

/**
 * @brief A device width in logical units. @param num tt_logx's @param den ...
 */
static int tt_lx(int v, int num, int den)
{
    return num ? mul_div(v, num, den) : v;
}

/**
 * @brief GetFontData: bytes of the DC's TrueType font's file: of table t
 * (its tag as four bytes in a DWORD, the first in the low byte; 0: the
 * whole file) from offset off; buf NULL: the bytes there are (SDK)
 */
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

/**
 * @brief Where a glyph's pixels start and end across: the hinted outline's
 *        black box, as 3.1's (GD13), else the unhinted glyph's.
 * @param g  the glyph
 * @param u  the size in use
 * @param x0 receives them; both 0 for a blank glyph
 * @param x1 ...
 */
static void tt_extent(WORD g, const TTUSE *u, int *x0, int *x1)
{
    ttfx_outline o;
    int y0, y1;
    tt_used = 0;
    if (ttf.bc && ttfx_LoadOutline(&ttf, g, u->sx, u->sy, &o)) {
        tt_box(&o, x0, &y0, x1, &y1);
        ttfx_FreeOutline(&ttf, &o);
    } else
        ttfx_GetGlyphBitmapBox(&ttf, g, u->sx, u->sy, -ttfx_Scale26(tt_origin(g), u->sx), 0, x0, &y0,
                               x1, &y1);
    if (*x1 <= *x0)
        *x0 = *x1 = 0;
}

/**
 * @brief GetCharABCWidths: TrueType only (SDK). A is where the glyph's
 *        pixels start, B their width, C the rest of the advance, so that the
 *        three add to GetCharWidth's; in logical units (SDK). A blank glyph:
 *        A 0, B 0, C the advance (UNVERIFIED: B).
 * @param hdc   the DC
 * @param first the characters
 * @param last  ...
 * @param p     receives an ABC for each
 * @return FALSE for a font that is not TrueType
 */
BOOL GDIAPI GetCharABCWidths(HDC hdc, WORD first, WORD last, void __far *p) /* GDI.307 */
{
    LPTTFILE t;
    LPFONT s = tt_hdc(hdc, &t);
    XP xt;
    short __far *abc = p;
    TTUSE u;
    WORD c;
    int num, den;
    if (!s || !p || last < first)
        return FALSE;
    xt = ((LPFONT)xptr(s->base))->ttf;
    if (!tt_ready(s, s->ppem, s->xppem, &u))
        return FALSE;
    s = tt_dc_font(dc_get(hdc));
    tt_logx(hdc, &num, &den);
    for (c = first; ; c++, abc += 3) {
        LPFONTINFO fi = s->fi;
        WORD i = tt_number(fi, c);
        int x0, x1;
        tt_extent(tt_glyph(xptr(xt), (BYTE)(fi->dfFirstChar + i)), &u, &x0, &x1);
        abc[0] = tt_lx(x0, num, den);
        abc[1] = tt_lx(x1 - x0, num, den);
        abc[2] = tt_lx(FNT_OF(fi)->glyph[i].width, num, den) - abc[0] - abc[1];
        if (c == last)
            break;
    }
    tt_shut(&u);
    return TRUE;
}

/**
 * @brief GetKerningPairs: every pair of the kern table (GD13 on 3.1: 908 for
 * Liberation Sans, most of whose glyphs no ANSI character has), each
 * glyph named by its last character, the amounts at the font's size,
 * rounded, in logical units (SDK); 0 for other fonts.
 */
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

/** @brief Writes a word of a native outline, or only counts it. */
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

#define ONE 0x10000L                    /* 1 in a MAT2 */
#define GGO_BITMAP 1
#define GGO_NATIVE 2
#define GGO_FAILED 0xFFFFFFFFUL

/**
 * @brief GGO_BITMAP: the glyph's pixels.
 * @param o   the outline
 * @param x0  its black box
 * @param y0  ...
 * @param x1  ...
 * @param y1  ...
 * @param n   the buffer's length
 * @param buf the buffer, or NULL
 * @return the bytes of the bitmap, GGO_FAILED without memory
 */
static DWORD ggo_bitmap(const ttfx_outline *o, int x0, int y0, int x1, int y1, DWORD n,
                        BYTE __far *buf)
{
    ttfx_bitmap bm;
    DWORD size;
    bm.w = x1 - x0;
    bm.h = y1 - y0;
    bm.stride = (WORD)(((bm.w + 31) >> 5) << 2);
    size = (DWORD)bm.stride * bm.h;
    if (!buf || n < size || !size)
        return size;
    bm.pixels = size < 60000L ? ttfx_alloc(0, size) : 0;
    if (!bm.pixels)
        return GGO_FAILED;
    mem_set(bm.pixels, 0, (WORD)size);
    ttfx_RenderOutline(&ttf, &bm, o, x0, y0);
    huge_copy(MAKELP(SELECTOROF(buf), 0), OFFSETOF(buf), MAKELP(SELECTOROF(bm.pixels), 0),
              OFFSETOF(bm.pixels), size);
    return size;
}

/**
 * @brief GGO_NATIVE: the glyph's outline.
 * @param o   the outline
 * @param n   the buffer's length
 * @param buf the buffer, or NULL
 * @return the bytes of the outline; 0000FFFFh for a buffer too short, as 3.1
 */
static DWORD ggo_native(const ttfx_outline *o, DWORD n, BYTE __far *buf)
{
    DWORD size = tt_native(o, 0);
    if (!buf || !n)
        return size;
    if (n < size)
        return 0xFFFFL;
    return tt_native(o, buf);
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
    TTUSE u;
    ttfx_outline o;
    long m11 = ONE, m12 = 0, m21 = 0, m22 = ONE;
    WORD ppem, xppem, g;
    int x0, y0, x1, y1, w;
    DWORD size = 0;
    if (!s)
        return GGO_FAILED;
    if (mat) {
        m11 = *(const long __far *)&mat->eM11;
        m12 = *(const long __far *)&mat->eM12;
        m21 = *(const long __far *)&mat->eM21;
        m22 = *(const long __far *)&mat->eM22;
    }
    ppem = s->ppem;
    xppem = s->xppem ? s->xppem : ppem;
    if (!m12 && !m21 && m11 > 0 && m22 > 0) {   /* only stretched: another size */
        long px = ttfx__MulDiv(xppem, m11, ONE, 1), py = ttfx__MulDiv(ppem, m22, ONE, 1);
        if (px > 0 && px < 0x4000 && py > 0 && py < 0x4000) {
            xppem = (WORD)px;
            ppem = (WORD)py;
            m11 = m22 = ONE;
        }
    }
    if (!tt_ready(s, ppem, xppem, &u))
        return GGO_FAILED;
    s = tt_dc_font(dc_get(hdc));
    t = xptr(((LPFONT)xptr(s->base))->ttf);
    g = tt_glyph(t, (BYTE)(s->fi->dfFirstChar + tt_number(s->fi, c & 0xFF)));
    w = tt_width(t, g, xppem, ppem, tt_hdmx(t, xppem), &u);
    if ((m12 || m21) && (m11 || m22)) { /* turned aslant: as it is in the font */
        tt_bc_put(u.bc);
        u.bc = 0;
    }
    if (!tt_outline(g, &u, s->sx == 2, &o)) {
        tt_shut(&u);
        return GGO_FAILED;
    }
    if (m12 || m21 || m11 != ONE || m22 != ONE)
        tt_transform(&o, m11, m12, m21, m22);
    tt_box(&o, &x0, &y0, &x1, &y1);
    if (gm) {
        gm->gmBlackBoxX = x1 - x0;
        gm->gmBlackBoxY = y1 - y0;
        gm->gmptGlyphOrigin.x = x0;
        gm->gmptGlyphOrigin.y = -y0;
        gm->gmCellIncX = (short)ttfx__MulDiv(w, m11, ONE, 1);
        gm->gmCellIncY = (short)ttfx__MulDiv(w, m12, ONE, 1);
    }
    if (fmt == GGO_BITMAP)
        size = ggo_bitmap(&o, x0, y0, x1, y1, n, buf);
    else if (fmt == GGO_NATIVE)
        size = ggo_native(&o, n, buf);
    tt_shut(&u);
    return size;
}

/** @brief A device distance in logical units, its sign kept. @param wnd the axis' window
 *         extent @param vp its viewport extent */
static short otm_logical(LPDC dc, int d, int wnd, int vp)
{
    if (dc->mapMode == MM_TEXT)
        return d;
    return mul_div(d, wnd < 0 ? -wnd : wnd, vp < 0 ? -vp : vp);
}

/** @brief A height in font units at a size, in logical units, its sign kept. */
static short otm_y(LPDC dc, long v, WORD ppem, WORD upem)
{
    return otm_logical(dc, otm_round(v, ppem, upem), dc->wndExt.y, dc->vpExt.y);
}

/** @brief The same for a width. */
static short otm_x(LPDC dc, long v, WORD ppem, WORD upem)
{
    return otm_logical(dc, otm_round(v, ppem, upem), dc->wndExt.x, dc->vpExt.x);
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
    static const BYTE ids[4] = { NAME_FAMILY, NAME_FULL, NAME_STYLE, NAME_UNIQUE };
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

/**
 * @brief A name record as ANSI (platform 3 Unicode, US English; else Macintosh
 * Roman), at most n - 1 characters.
 */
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

/** @brief Writes a word. */
static void put16(BYTE __far *p, WORD v)
{
    p[0] = (BYTE)v;
    p[1] = (BYTE)(v >> 8);
}

/** @brief Writes a DWORD. */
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

#define FOT_NE 0x80                     /* the NE header */
#define FOT_RES 0x400                   /* the resources */
#define FOT_SIZE 0x600

/* a .FOT being written */
typedef struct {
    BYTE __far *b;                      /* FOT_SIZE bytes, zeroed */
    BYTE __far *rt;                     /* its resource table */
    char family[64], full[64], style[64];
} FOT;

/** @brief Writes a string with its zero. @return the place after it */
static BYTE __far *put_str(BYTE __far *p, LPCSTR s)
{
    do
        *p++ = *s;
    while (*s++);
    return p;
}

/**
 * @brief Writes a string as NE name tables have it: its length, the text, a
 *        word 0 and the table's end.
 * @return the place after it
 */
static BYTE __far *put_name(BYTE __far *p, LPCSTR a, LPCSTR b)
{
    int n = lstrlen(a), m = lstrlen(b);
    *p++ = (BYTE)(n + m);
    mem_copy(p, a, n);
    mem_copy(p + n, b, m);
    return p + n + m + 3;
}

/**
 * @brief The module's name: the .FOT's file name in capitals, without its
 *        extension.
 */
static void fot_module(LPCSTR fot, char *name)
{
    LPCSTR base = fot;
    int i;
    for (; *fot; fot++)
        if (*fot == '\\' || *fot == '/' || *fot == ':')
            base = fot + 1;
    for (i = 0; i < 8 && base[i] && base[i] != '.'; i++)
        name[i] = base[i] >= 'a' && base[i] <= 'z' ? base[i] - 32 : base[i];
    name[i] = 0;
}

/**
 * @brief Writes the MZ header, its stub and the NE header with its tables:
 *        no segments, two resources, no imports or exports.
 * @param f      the .FOT
 * @param module its module name
 * @param ttlen  the bytes of the resource with the .TTF's name
 */
static void fot_headers(FOT *f, LPCSTR module, WORD ttlen)
{
    BYTE __far *b = f->b, __far *ne = b + FOT_NE, __far *rt = ne + 0x40, __far *q;
    WORD at;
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
    f->rt = rt;
    put16(rt, 4);
    put16(rt + 2, 0x8000 | 7);          /* RT_FONTDIR */
    put16(rt + 4, 1);
    put16(rt + 10, (FOT_RES + ttlen) >> 4);     /* (its length at 12: fot_fontdir) */
    put16(rt + 14, 0x0C50);
    put16(rt + 16, 44);                 /* its name, at 44 */
    put16(rt + 22, 0x8000 | RT_TTNAME);
    put16(rt + 24, 1);
    put16(rt + 30, FOT_RES >> 4);
    put16(rt + 32, ttlen >> 4);
    put16(rt + 34, 0x0C50);
    put16(rt + 36, 0x8001);
    rt[44] = 7;                         /* (42: the end of the types, 52: of the names) */
    mem_copy(rt + 45, "FONTDIR", 7);
    q = rt + 53;
    put16(ne + 0x26, (WORD)(q - ne));   /* resident names: the module */
    q = put_name(q, module, "");
    put16(ne + 0x28, (WORD)(q - ne));   /* module references: none */
    put16(ne + 0x2A, (WORD)(q - ne));   /* imported names */
    q++;
    put16(ne + 0x04, (WORD)(q - ne));   /* entry table: empty */
    put16(ne + 0x06, 2);
    q += 2;
    put32(ne + 0x2C, (DWORD)(q - b));   /* non-resident names: the description */
    at = (WORD)(q - b);
    q = put_name(q, "FONTRES:", f->family);
    put16(ne + 0x20, (WORD)(q - b) - at);
}

/** PANOSE's family types and proportion that matter here. */
#define PAN_SCRIPT      3
#define PAN_DECORATIVE  4
#define PAN_PICTORIAL   5
#define PAN_MONOSPACED  9

/** @brief PANOSE's byte n, 0 without OS/2. */
static BYTE panose(int n)
{
    return ttf.os2 ? ttfx_Byte(&ttf, ttf.os2 + 32 + n) : 0;
}

/**
 * @brief dfPitchAndFamily: the family from PANOSE, its type before its serif
 *        style (3.1; GitHub issue 15).
 *
 * Different on purpose: 3.1 goes by PANOSE's proportion alone for the pitch, and
 * calls a font without it that 'post' says is fixed pitch a variable one. A
 * serif style past 15, which PANOSE has not, is none; 3.1 reads on behind its
 * table.
 */
static BYTE fot_pitch(void)
{
    BYTE type = panose(0), serif = panose(1);
    BOOL fixed = panose(3) == PAN_MONOSPACED || (ttf.post && ttfx_U32(&ttf, ttf.post + 12) != 0);
    BYTE r = TMPF_VECTOR | TMPF_TRUETYPE | (fixed ? 0 : TMPF_VARIABLE);
    if (type == PAN_SCRIPT)
        return r | FF_SCRIPT;
    if (type == PAN_DECORATIVE)
        return r | FF_DECORATIVE;
    if (fixed)
        return r | FF_MODERN;
    if (serif <= 1 || serif > 15)
        return r;
    return r | (serif >= 11 ? FF_SWISS : FF_ROMAN);
}

/**
 * @brief Writes the FONTDIR, a font of one entry in font units.
 * @param f    the .FOT
 * @param t    the font
 * @param fdir where in the file
 * @return its bytes, whole paragraphs
 */
static WORD fot_fontdir(FOT *f, LPTTFILE t, WORD fdir)
{
    BYTE __far *dir = f->b + fdir, __far *q;
    LPDIRENT e = (LPDIRENT)(dir + 2);   /* after the count; its number is 0 */
    LPFONTINFO fi = &e->fi;
    ttfx_i32 o = ttf.os2;
    BYTE sel = o ? ttfx_Byte(&ttf, o + 63) : 0;         /* fsSelection's low byte */
    WORD len;
    put16(dir, 1);
    e->head.dfVersion = 0x200;
    e->head.dfSize = 0x95;
    mem_copy(e->head.dfCopyright, "Windows! Windows! Windows!", 26);
    mem_copy(e->head.dfCopyright + 27, "\x10\x03\x01\x01", 4);
    fi->dfType = sel << 8 | 3;
    fi->dfPoints = t->upem;
    fi->dfVertRes = fi->dfHorizRes = 72;
    fi->dfAscent = t->winA;
    fi->dfInternalLeading = t->winA + t->winD - t->upem;
    fi->dfExternalLeading = t->gap;
    fi->dfItalic = sel & 1 ? (char)0xFF : 0;
    fi->dfWeight = o ? ttfx_U16(&ttf, o + 4) : 400;
    if (fi->dfWeight < 10)
        fi->dfWeight *= 100;            /* (3.1, FN13: 1 is 100) */
    /* (a pictorial font too, its characters counted as an ordinary one's) */
    fi->dfCharSet = t->symbol || panose(0) == PAN_PICTORIAL ? SYMBOL_CHARSET : 0;
    fi->dfPixHeight = t->winA + t->winD;
    fi->dfPitchAndFamily = fot_pitch();
    fi->dfAvgWidth = t->xavg;
    fi->dfMaxWidth = t->bboxw;
    fi->dfFirstChar = t->first - 2;
    fi->dfLastChar = t->last;
    fi->dfDefaultChar = 1;
    fi->dfBreakChar = 2;
    fi->dfFace = 0x76;
    q = (BYTE __far *)fi + DIR_FI;      /* (dfReserved ends the header here) */
    put32(q - 4, (t->symbol ? (DWORD)(ttfx_U16(&ttf, o + 64) - 0x20) << 16 : 0) | ttfx_U16(&ttf, ttf.head + 46));
    q = put_str(q, "");                 /* the device: none */
    q = put_str(q, f->family);
    q = put_str(q, f->full);
    q = put_str(q, f->style);
    len = (WORD)((q - dir + 15) & ~15);
    put16(f->rt + 12, len >> 4);
    return len;
}

/** @brief Joins a directory and a file name, to at most 127 characters. */
static void fot_path(char __far *path, LPCSTR dir, LPCSTR name)
{
    int k = 0;
    if (dir)
        for (; dir[k] && k < 120; k++)
            path[k] = dir[k];
    if (k && path[k - 1] != '\\' && path[k - 1] != ':')
        path[k++] = '\\';
    while (*name && k < 127)
        path[k++] = *name++;
    path[k] = 0;
}

/**
 * @brief The .FOT as 3.1's (the reference install's 14 .FOT files read as data:
 * their NE header, resource table and resources; the FONTDIR entry's
 * every field derived from the .TTF matches 3.1's for all of them): a
 * module without code or data (flags 8000h, expected version 3.00),
 * module name the .FOT's file name, description "FONTRES:" and the
 * face; a FONTDIR resource (its name "FONTDIR") of one entry and a
 * resource of type CCh, number 1, holding lpszFontFile as given, 128
 * bytes (GD13: 3.1's for Liberation Sans byte for byte but this). The
 * entry, in font units: dfVersion 200h, dfSize 95h, dfCopyright the
 * marker 3.1's have ("Windows! Windows! Windows!", then 10h 03h 01h 01h;
 * UNVERIFIED whether 3.1 checks it), dfType 3 with OS/2 fsSelection's
 * low byte above, dfPoints the units per em, resolutions 72, dfAscent
 * usWinAscent, dfInternalLeading usWinAscent + usWinDescent - em,
 * dfExternalLeading as tmExternalLeading's, dfItalic FFh for an italic
 * font, dfWeight usWeightClass, dfCharSet 2 for a symbol font (load_range) and for
 * one that PANOSE calls pictorial, else 0,
 * dfPixHeight usWinAscent + usWinDescent, dfPitchAndFamily as fot_pitch
 * says, dfAvgWidth
 * xAvgCharWidth, dfMaxWidth head's xMax - xMin, characters from
 * two before the font's first (20h: 1Eh) to its last (default 1, break 2
 * after the first), dfFace 76h, dfReserved head's
 * lowestRecPPEM, for a symbol font with the code its characters count
 * from above (F0000000h for F020h; UNVERIFIED for another) (Arial 11, Wingdings
 * 12, Liberation Sans 8 on 3.1: GD13); then an
 * empty device name, the family name, the full name and the style
 * (name records 1, 4 and 2). w16's DOS stub is its own. UNVERIFIED:
 * fHidden (not stored), and the header fields no program reads.
 */
BOOL GDIAPI CreateScalableFontResource(WORD hidden, LPCSTR fot, LPCSTR ttfile, LPCSTR curpath)  /* GDI.310 */
{
    TTFILE t;
    FOT f;
    HGLOBAL h;
    char module[9];
    WORD ttlen, len;
    int fh;
    BOOL ok;
    (void)hidden;
    /* (a name of 128 characters or more is no path DOS can open, and the
       .FOT's 600h bytes have no room for it) */
    if (!fot || !ttfile || lstrlen(ttfile) >= 128)
        return FALSE;
    mem_set(&t, 0, sizeof t);
    fot_path(t.path, curpath, ttfile);
    if (!tt_open(&t))
        return FALSE;
    tt_load(&t);
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, FOT_SIZE);
    f.b = h ? GlobalLock(h) : 0;
    if (!f.b) {
        if (h)
            GlobalFree(h);
        tt_close();
        return FALSE;
    }
    tt_name(NAME_FAMILY, f.family, sizeof f.family);
    tt_name(NAME_FULL, f.full, sizeof f.full);
    tt_name(NAME_STYLE, f.style, sizeof f.style);
    fot_module(fot, module);
    ttlen = max((lstrlen(ttfile) + 1 + 15) & ~15, 128);
    fot_headers(&f, module, ttlen);
    mem_copy(f.b + FOT_RES, ttfile, lstrlen(ttfile));   /* the CCh resource: the name as given */
    len = FOT_RES + ttlen;
    len += fot_fontdir(&f, &t, len);
    tt_close();
    fh = _lcreat(fot, 0);
    ok = fh >= 0 && _lwrite(fh, f.b, len) == len;
    if (fh >= 0)
        _lclose(fh);
    GlobalUnlock(h);
    GlobalFree(h);
    return ok;
}
