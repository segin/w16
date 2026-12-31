/**
 * @file meta.c
 * @brief Metafiles: the metafile DC (CreateMetaFile, CloseMetaFile and the
 *        recording every GDI call on it does), the metafile handle
 *        (GetMetaFile, CopyMetaFile, GetMetaFileBits,
 *        SetMetaFileBits(Better), DeleteMetaFile, IsValidMetaFile), and
 *        playback (PlayMetaFile, PlayMetaFileRecord, EnumMetaFile).
 *
 * Sources: the Windows 3.1 SDK, Programmer's Reference vol. 1 2.15 (what
 * a metafile is, which calls can be recorded, the handle table), vol. 2
 * (each metafile function), vol. 4 ch. 3 (METAHEADER, the record format,
 * the function numbers and the function-specific records, the placeable
 * header); Schulman et al., Undocumented Windows ch. 8 (the metafile DC
 * is a GDI object of type 11, signature 'QO'; a metafile is a global
 * block, not a GDI object; IsValidMetaFile checks its header); and what
 * Windows 3.1's GDI does, observed with the probe GD9 (tests/apps/gd9.c,
 * ARCHITECTURE.md 11.8): every byte of what it records, compared byte for
 * byte, and how it plays. The facts the code follows are noted where
 * they are used ("GD9").
 *
 * The metafile being recorded is a global block owned by GDI (GD9: the
 * handle CloseMetaFile returns is GDI's, GMEM_MOVEABLE, no other flag):
 * the METAHEADER (mtType 1, 9 words, version 300h) and the records; a
 * disk metafile is written to its file as it is closed.
 *
 * The record numbers (MR_*, the SDK's META_*) are in gdi.h.
 */
#include "gdi.h"

#define MH_WORDS 9                      /* METAHEADER, in words */
/* GD9: a metafile's block is 18 bytes (a METAHEADER's size) longer than
   its words (GlobalSize, with KRNL386's 32-byte steps, matched 3.1's for
   every metafile the probe made only so) */
#define MH_SLACK 18
#define MT_MEMORY 1                     /* mtType */
#define MT_DISK 2
#define REC_HDR 3                       /* a record's size and number, in words */
#define REC_MAX (0xFFF0L / 2)           /* a record's words, at most (UNVERIFIED on 3.1) */
#define DEAD_SLOT 0xFFFF                /* an object deleted while selected */
#define SLOTS 16                        /* the object table's first size */

#define OF_EXIST 0x4000                 /* OpenFile: only look for it */
#define FILE_PIECE 0x8000               /* read or written at once: no piece crosses 64K */

void WINAPI FarSetOwner(HANDLE, HANDLE);
int WINAPI _lcreat(LPCSTR, int);
WORD WINAPI _lwrite(int, const void __far *, WORD);
long WINAPI _llseek(int, long, int);

#pragma pack(push, 1)
typedef struct {
    WORD mtType, mtHeaderSize, mtVersion;
    DWORD mtSize;
    WORD mtNoObjects;
    DWORD mtMaxRecord;
    WORD mtNoParameters;
} METAHEADER;
typedef METAHEADER __far *LPMH;

typedef struct {
    DWORD rdSize;
    WORD rdFunction;
    WORD rdParm[1];
} METARECORD;
typedef METARECORD __far *LPMR;

/* the metafile DC (Schulman: a DC with the signature 'QO', type 11) */
typedef struct {
    OBJHDR hdr;
    HGLOBAL hMem;                       /* the METAHEADER and the records */
    DWORD used;                         /* bytes of hMem in use */
    DWORD room;                         /* bytes it has */
    HDC hNextMf;                        /* the next open metafile DC */
    HPEN hPen;                          /* what SelectObject answers (GD9: the */
    HBRUSH hBrush;                      /* stock defaults at first) */
    HFONT hFont;
    HPALETTE hPal;
    HGLOBAL hSlots;                     /* the object table: a handle per slot */
    WORD nSlots;
    WORD maxObj;                        /* mtNoObjects: the most slots used */
    DWORD maxRec;                       /* mtMaxRecord */
    WORD failed;                        /* a record could not be stored */
    HGLOBAL hName;                      /* a disk metafile's file name, 0: memory */
} MFDC;
typedef MFDC __far *LPMFDC;
#pragma pack(pop)

/* the functions the records play */
DWORD GDIAPI GDIRealizePalette(HDC);
BOOL GDIAPI FloodFill(HDC, int, int, COLORREF);
BOOL GDIAPI ExtFloodFill(HDC, int, int, COLORREF, WORD);
int GDIAPI SetDIBitsToDevice(HDC, int, int, int, int, int, int, WORD, WORD, void __far *,
                             void __far *, WORD);
int GDIAPI StretchDIBits(HDC, int, int, int, int, int, int, int, int, const void __far *,
                         void __far *, WORD, DWORD);
HBITMAP GDIAPI CreateDIBitmap(HDC, const void __far *, DWORD, const void __far *,
                              void __far *, WORD);
HBRUSH GDIAPI CreateDIBPatternBrush(HGLOBAL, WORD);
HPALETTE GDIAPI CreatePalette(const void __far *);
void GDIAPI AnimatePalette(HPALETTE, WORD, WORD, const PALETTEENTRY __far *);
WORD GDIAPI SetPaletteEntries(HPALETTE, WORD, WORD, const PALETTEENTRY __far *);
BOOL GDIAPI ResizePalette(HPALETTE, WORD);
HBITMAP GDIAPI CreateBitmap(int, int, BYTE, BYTE, const void __far *);
COLORREF GDIAPI SetBkColor(HDC, COLORREF);
int GDIAPI SetBkMode(HDC, int);
int GDIAPI SetMapMode(HDC, int);
int GDIAPI SetROP2(HDC, int);
int GDIAPI SetRelAbs(HDC, int);
int GDIAPI SetPolyFillMode(HDC, int);
int GDIAPI SetStretchBltMode(HDC, int);
int GDIAPI SetTextCharacterExtra(HDC, int);
COLORREF GDIAPI SetTextColor(HDC, COLORREF);
int GDIAPI SetTextJustification(HDC, int, int);
DWORD GDIAPI SetWindowOrg(HDC, int, int);
DWORD GDIAPI SetWindowExt(HDC, int, int);
DWORD GDIAPI SetViewportOrg(HDC, int, int);
DWORD GDIAPI SetViewportExt(HDC, int, int);
DWORD GDIAPI OffsetWindowOrg(HDC, int, int);
DWORD GDIAPI ScaleWindowExt(HDC, int, int, int, int);
DWORD GDIAPI OffsetViewportOrg(HDC, int, int);
DWORD GDIAPI ScaleViewportExt(HDC, int, int, int, int);
BOOL GDIAPI LineTo(HDC, int, int);
DWORD GDIAPI MoveTo(HDC, int, int);
int GDIAPI ExcludeClipRect(HDC, int, int, int, int);
int GDIAPI IntersectClipRect(HDC, int, int, int, int);
BOOL GDIAPI Arc(HDC, int, int, int, int, int, int, int, int);
BOOL GDIAPI Ellipse(HDC, int, int, int, int);
BOOL GDIAPI Pie(HDC, int, int, int, int, int, int, int, int);
BOOL GDIAPI Chord(HDC, int, int, int, int, int, int, int, int);
BOOL GDIAPI Rectangle(HDC, int, int, int, int);
BOOL GDIAPI RoundRect(HDC, int, int, int, int, int, int);
int GDIAPI SaveDC(HDC);
BOOL GDIAPI RestoreDC(HDC, int);
COLORREF GDIAPI SetPixel(HDC, int, int, COLORREF);
int GDIAPI OffsetClipRgn(HDC, int, int);
BOOL GDIAPI TextOut(HDC, int, int, LPCSTR, int);
BOOL GDIAPI ExtTextOut(HDC, int, int, WORD, const RECT __far *, LPCSTR, int, const short __far *);
BOOL GDIAPI Polygon(HDC, const POINT __far *, int);
BOOL GDIAPI Polyline(HDC, const POINT __far *, int);
BOOL GDIAPI PolyPolygon(HDC, const POINT __far *, const int __far *, int);
int GDIAPI Escape(HDC, int, int, LPCSTR, void __far *);
WORD GDIAPI SetTextAlign(HDC, WORD);
DWORD GDIAPI SetMapperFlags(HDC, DWORD);
BOOL GDIAPI FillRgn(HDC, HRGN, HBRUSH);
BOOL GDIAPI FrameRgn(HDC, HRGN, HBRUSH, int, int);
BOOL GDIAPI InvertRgn(HDC, HRGN);
BOOL GDIAPI PaintRgn(HDC, HRGN);
HPEN GDIAPI CreatePenIndirect(const LOGPEN __far *);
HBRUSH GDIAPI CreateBrushIndirect(const LOGBRUSH __far *);
HFONT GDIAPI CreateFontIndirect(const LOGFONT __far *);
HBRUSH GDIAPI CreatePatternBrush(HBITMAP);
int GDIAPI GetDIBits(HDC, HBITMAP, WORD, WORD, void __far *, void __far *, WORD);
int GDIAPI SetDIBits(HDC, HBITMAP, WORD, WORD, const void __far *, void __far *, WORD);

static void palref_add(HPALETTE pal, HDC dc);
static void palref_remove(HPALETTE pal, HDC dc);

/* ---- the metafile DCs ---- */

static HDC mf_list;                     /* the open ones */

/** @brief Makes GDI a global block's owner. */
static void gdi_owns(HGLOBAL h)
{
    static HMODULE gdi;
    if (!gdi)
        gdi = GetModuleHandle("GDI");
    FarSetOwner(h, gdi);
}

/** @brief A handle's object signature, without the private bit. */
static WORD magic_of(HANDLE h)
{
    return obj_magic(h) & MAGIC_MASK;
}

/**
 * @brief Is a handle a metafile DC? (Every one is on mf_list: while none is
 *        open no call pays for the check.)
 */
int mf_dc(HDC h)
{
    return mf_list && h && magic_of(h) == METAFILEDC_MAGIC;
}

/**
 * @brief The metafile DC a call on a DC is recorded in.
 * @param h the DC
 * @return h when it is a metafile DC, the page's metafile DC for a printer
 *         that prints in bands (print.c), else 0
 */
HDC mf_target(HDC h)
{
    LPDC dc;
    if (!mf_list || !h)
        return 0;
    if (mf_dc(h))
        return h;
    dc = dc_get(h);
    return dc && (dc->flags & DCF_BANDING) ? dc->hMetaFile : 0;
}

/** @brief A metafile DC's object. @return it, or NULL for another handle */
static LPMFDC mf_get(HDC h)
{
    return (LPMFDC)obj_get(h, METAFILEDC_MAGIC);
}

/* ---- the records ---- */

/* a record is put together here (it may cross 64K in the metafile) */
static HGLOBAL scratch;
static DWORD scratch_room;              /* its bytes */
static WORD __far *scratch_rec;         /* locked, from mf_begin to mf_end */

/**
 * @brief Makes sure a metafile's block has room.
 * @param h    the metafile DC
 * @param need the bytes it must have
 * @return FALSE: no memory; the metafile has failed
 */
static BOOL mf_room(HDC h, DWORD need)
{
    LPMFDC m = mf_get(h);
    HGLOBAL old = m->hMem, g;
    if (need <= m->room)
        return TRUE;
    /* (by a quarter, so that a long one is not moved for every few records) */
    g = GlobalReAlloc(old, need + need / 4 + 512, GMEM_MOVEABLE);
    if (!g)
        g = GlobalReAlloc(old, need, GMEM_MOVEABLE);
    m = mf_get(h);
    if (!g) {
        m->failed = 1;
        return FALSE;
    }
    m->hMem = g;
    m->room = GlobalSize(g);
    return TRUE;
}

/** @brief Makes sure the scratch block has room. @param need bytes @return FALSE: no memory */
static BOOL scratch_make(DWORD need)
{
    HGLOBAL g;
    if (need <= scratch_room)
        return TRUE;
    g = scratch ? GlobalReAlloc(scratch, need, GMEM_MOVEABLE) : GlobalAlloc(GMEM_MOVEABLE, need);
    if (!g)
        return FALSE;
    scratch = g;
    scratch_room = GlobalSize(g);
    gdi_owns(g);
    return TRUE;
}

/**
 * @brief Begins a record.
 * @param h  the metafile DC
 * @param fn the record's number
 * @param n  its parameter words
 * @return where they are to be written, good until mf_end; NULL: no room
 */
static WORD __far *mf_begin(HDC h, WORD fn, DWORD n)
{
    LPMFDC m = mf_get(h);
    WORD __far *p;
    n += REC_HDR;
    if (!m || m->failed || n > REC_MAX || !mf_room(h, m->used + n * 2))
        return 0;
    if (!scratch_make(n * 2)) {
        mf_get(h)->failed = 1;          /* as without room for its own block */
        return 0;
    }
    p = scratch_rec = GlobalLock(scratch);
    *(DWORD __far *)p = n;
    p[2] = fn;
    return p + REC_HDR;
}

/** @brief Ends the record mf_begin began: it goes into the metafile. */
static void mf_end(HDC h)
{
    LPMFDC m = mf_get(h);
    DWORD n = *(DWORD __far *)scratch_rec;
    huge_copy(GlobalLock(m->hMem), m->used, scratch_rec, 0, n * 2);
    GlobalUnlock(m->hMem);
    GlobalUnlock(scratch);
    m->used += n * 2;
    if (n > m->maxRec)
        m->maxRec = n;
}

/**
 * @brief Writes a record of a few words.
 * @param h  the metafile DC
 * @param fn the record's number
 * @param n  its parameter words
 * @param w  they, in the record's order
 * @return FALSE: no room
 */
BOOL mf_recw(HDC h, WORD fn, WORD n, const WORD __far *w)
{
    WORD __far *p = mf_begin(h, fn, n);
    if (!p)
        return FALSE;
    mem_copy(p, w, n * 2);
    mf_end(h);
    return TRUE;
}

/** @brief A record without parameters. @return FALSE: no room */
BOOL mf_rec0(HDC h, WORD fn)
{
    return mf_recw(h, fn, 0, 0);
}

/** @brief A record of one word. @return FALSE: no room */
BOOL mf_rec1(HDC h, WORD fn, WORD a)
{
    return mf_recw(h, fn, 1, &a);
}

/** @brief A record of two words. @return FALSE: no room */
BOOL mf_rec2(HDC h, WORD fn, WORD a, WORD b)
{
    WORD w[2];
    w[0] = a;
    w[1] = b;
    return mf_recw(h, fn, 2, w);
}

/** @brief A record of four words. @return FALSE: no room */
BOOL mf_rec4(HDC h, WORD fn, WORD a, WORD b, WORD c, WORD d)
{
    WORD w[4];
    w[0] = a;
    w[1] = b;
    w[2] = c;
    w[3] = d;
    return mf_recw(h, fn, 4, w);
}

/** @brief A record of six words. @return FALSE: no room */
BOOL mf_rec6(HDC h, WORD fn, WORD a, WORD b, WORD c, WORD d, WORD e, WORD f)
{
    WORD w[6];
    w[0] = a;
    w[1] = b;
    w[2] = c;
    w[3] = d;
    w[4] = e;
    w[5] = f;
    return mf_recw(h, fn, 6, w);
}

/* ---- the object table ---- */

/**
 * @brief The slot that holds a handle.
 * @param h   the metafile DC
 * @param obj the handle; 0 for the lowest free slot
 * @return its number, or -1
 */
static int slot_of(HDC h, HANDLE obj)
{
    LPMFDC m = mf_get(h);
    const HANDLE __far *s;
    int i, n = m->nSlots;
    if (!m->hSlots)
        return -1;
    s = GlobalLock(m->hSlots);
    for (i = 0; i < n && s[i] != obj; i++)
        ;
    GlobalUnlock(m->hSlots);
    return i < n ? i : -1;
}

/** @brief Writes a slot. @param h the metafile DC @param i the slot @param v 0: free */
static void slot_set(HDC h, int i, HANDLE v)
{
    LPMFDC m = mf_get(h);
    ((HANDLE __far *)GlobalLock(m->hSlots))[i] = v;
    GlobalUnlock(m->hSlots);
}

/** @brief Makes the object table, or makes it twice as large. @return FALSE: no memory */
static BOOL slots_grow(HDC h)
{
    LPMFDC m = mf_get(h);
    WORD n = m->nSlots ? m->nSlots * 2 : SLOTS;
    DWORD size = (DWORD)n * sizeof(HANDLE);
    HGLOBAL g = m->hSlots ? GlobalReAlloc(m->hSlots, size, GMEM_MOVEABLE | GMEM_ZEROINIT)
                          : GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, size);
    if (!g)
        return FALSE;
    m = mf_get(h);
    m->hSlots = g;
    m->nSlots = n;
    return TRUE;
}

/**
 * @brief Gives an object the lowest free slot.
 * @param h   the metafile DC
 * @param obj the object
 * @return the slot, or -1: no memory
 */
static int slot_new(HDC h, HANDLE obj)
{
    LPMFDC m;
    int i = slot_of(h, 0);
    if (i < 0) {
        i = mf_get(h)->nSlots;
        if (!slots_grow(h))
            return -1;
    }
    slot_set(h, i, obj);
    m = mf_get(h);
    if (i + 1 > m->maxObj)
        m->maxObj = i + 1;
    return i;
}

/* ---- DIBs in records ---- */

/**
 * @brief The bytes of a packed DIB's header and colour table.
 * @param bmi   the header
 * @param usage DIB_*
 */
static WORD dib_head(const void __far *bmi, WORD usage)
{
    LPBMIH bi = (LPBMIH)bmi;
    DWORD n;
    DIBFORMAT f;
    dib_format(bmi, &f);
    n = dib_ncolors(f.bpp);
    if (!f.core && bi->biClrUsed)
        n = bi->biClrUsed;
    return (WORD)(bi->biSize + n * (usage == DIB_PAL_COLORS ? 2 : f.core ? 3 : 4));
}

/** @brief The bytes of a DIB's scan lines. @param bmi its header @param n the lines */
static DWORD dib_lines(const void __far *bmi, DWORD n)
{
    LPBMIH bi = (LPBMIH)bmi;
    DIBFORMAT f;
    dib_format(bmi, &f);
    if (f.core)
        return dib_line((WORD)f.width, f.bpp) * n;
    if (bi->biCompression && bi->biSizeImage)
        return bi->biSizeImage;
    return dib_line(f.width, f.bpp * f.planes) * n;
}

/** @brief A DIB's height, positive. @param bmi its header */
static DWORD dib_height(const void __far *bmi)
{
    DIBFORMAT f;
    dib_format(bmi, &f);
    return f.height < 0 ? -f.height : f.height;
}

/**
 * @brief A bitmap as a record holds it (GD9): a DIB of the whole bitmap, 1
 *        bit a pixel (black and white) for a monochrome one, else the
 *        device's 4 bits, its size in biSizeImage, the other fields 0.
 * @param hbm the bitmap
 * @param p   receives the DIB, or NULL to ask for its size only
 * @return its bytes, 0 for no bitmap
 */
static DWORD bm_dib(HBITMAP hbm, WORD __far *p)
{
    LPPBITMAP pb = bm_pbitmap(hbm);
    LPBMIH bi = (LPBMIH)p;
    BITMAPINFOHEADER head;
    WORD bpp, bits;
    HDC t;
    if (!pb)
        return 0;
    bpp = pb->bmPlanes * pb->bmBitsPixel;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24)
        bpp = 4;
    mem_set(&head, 0, sizeof head);
    head.biSize = sizeof head;
    head.biWidth = pb->bmWidth;
    head.biHeight = pb->bmHeight;
    head.biPlanes = 1;
    head.biBitCount = bpp;
    bits = sizeof head + dib_ncolors(bpp) * 4;
    head.biSizeImage = dib_line(head.biWidth, bpp) * head.biHeight;
    if (p) {
        *bi = head;
        bi->biSizeImage = 0;
        t = CreateCompatibleDC(0);
        if (t) {
            GetDIBits(t, hbm, 0, pb->bmHeight, (BYTE __far *)p + bits, p, DIB_RGB_COLORS);
            DeleteDC(t);
        }
        *bi = head;                     /* (whatever the driver left there) */
    }
    return bits + head.biSizeImage;
}

/* ---- creating an object in the metafile ---- */

/**
 * @brief A brush's creation record. GD9: a pattern brush's bitmap goes as a
 *        DIB, a DIB pattern brush's packed DIB with its whole block
 *        (GlobalSize).
 * @return FALSE: it cannot be recorded
 */
static BOOL make_brush(HDC h, HBRUSH obj)
{
    LOGBRUSH lb = ((LPBRUSHOBJ)obj_get(obj, BRUSH_MAGIC))->lb;
    WORD __far *p;
    DWORD n;
    if (lb.lbStyle != BS_PATTERN && lb.lbStyle != BS_DIBPATTERN)
        return mf_recw(h, MR_CREATEBRUSHINDIRECT, sizeof lb / 2, (WORD __far *)&lb);
    n = lb.lbStyle == BS_PATTERN ? bm_dib(lb.lbHatch, 0) : GlobalSize(lb.lbHatch);
    if (!n || !(p = mf_begin(h, MR_DIBCREATEPATTERNBRUSH, 2 + (n + 1) / 2)))
        return FALSE;
    p[0] = lb.lbStyle;
    if (lb.lbStyle == BS_PATTERN) {
        p[1] = DIB_RGB_COLORS;
        bm_dib(lb.lbHatch, p + 2);
    } else {
        p[1] = (WORD)lb.lbColor;
        mem_copy(p + 2, GlobalLock(lb.lbHatch), (WORD)n);
        GlobalUnlock(lb.lbHatch);
    }
    mf_end(h);
    return TRUE;
}

/**
 * @brief A font's creation record (GD9): the LOGFONT and its face name with
 *        the terminating zero and at least one byte more, to a word ("Helv"
 *        6 bytes, "System" 8, "Courier" 10), as the font object holds them.
 * @return FALSE: it cannot be recorded
 */
static BOOL make_font(HDC h, HFONT obj)
{
    LPFONTOBJ f = obj_get(obj, FONT_MAGIC);
    WORD n = 0;
    while (n < LF_FACESIZE - 1 && f->lf.lfFaceName[n])
        n++;
    n = (n + 3) & ~1;
    if (n > LF_FACESIZE)
        n = LF_FACESIZE;
    return mf_recw(h, MR_CREATEFONTINDIRECT, (LF_FIXEDPART + n) / 2, (WORD __far *)&f->lf);
}

/** @brief A palette's creation record, a LOGPALETTE. @return FALSE: it cannot be recorded */
static BOOL make_palette(HDC h, HPALETTE obj)
{
    WORD n = GetPaletteEntries(obj, 0, 0, 0);
    WORD __far *p = mf_begin(h, MR_CREATEPALETTE, 2 + 2 * n);
    if (!p)
        return FALSE;
    p[0] = 0x300;
    p[1] = n;
    GetPaletteEntries(obj, 0, n, (PALETTEENTRY __far *)(p + 2));
    mf_end(h);
    return TRUE;
}

/** @brief Where a region's band ends. @param d the region @param i its first rectangle */
static WORD band_end(const RGNDATA __far *d, WORD i)
{
    WORD k = i;
    while (k < d->n && d->r[k].top == d->r[i].top)
        k++;
    return k;
}

#define RGN_HEAD 11                     /* a recorded region's words before its scans */

/**
 * @brief A region's creation record (GD9), as 3.1's region object: 0, 6
 *        (the object type), the region's sequence count (a DWORD), the size
 *        in bytes (all the words, plus 2), the number of scans, the most x
 *        values in one scan, the bounding box, then each scan: the number
 *        of x values, top, bottom, the x values (left, right pairs), the
 *        number again.
 * @return FALSE: it cannot be recorded
 */
static BOOL make_region(HDC h, HRGN obj)
{
    LPRGN d = rgn_ptr(obj);
    WORD i, k, words = RGN_HEAD, scans = 0, most = 0;
    WORD __far *p;
    if (!d)
        return FALSE;
    for (i = 0; i < d->n; i = k) {
        k = band_end(d, i);
        scans++;
        most = max(most, (k - i) * 2);
        words += 4 + (k - i) * 2;
    }
    p = mf_begin(h, MR_CREATEREGION, words);
    if (!p)
        return FALSE;
    d = rgn_ptr(obj);
    p[0] = 0;
    p[1] = 6;
    *(DWORD __far *)(p + 2) = ((LPOBJHDR)obj_get(obj, RGN_MAGIC))->dwCount;
    p[4] = words * 2 + 2;
    p[5] = scans;
    p[6] = most;
    if (d->n)
        mem_copy(p + 7, &d->box, sizeof(RECT));
    else
        mem_set(p + 7, 0, sizeof(RECT));
    p += RGN_HEAD;
    for (i = 0; i < d->n; ) {
        WORD xs;
        k = band_end(d, i);
        xs = (k - i) * 2;
        *p++ = xs;
        *p++ = d->r[i].top;
        *p++ = d->r[i].bottom;
        for (; i < k; i++) {
            *p++ = d->r[i].left;
            *p++ = d->r[i].right;
        }
        *p++ = xs;
    }
    mf_end(h);
    return TRUE;
}

/**
 * @brief An object's slot, made with its creation record if it has none:
 *        also for an object a region call uses (FillRgn, ...).
 * @param h   the metafile DC
 * @param obj the object
 * @return the slot, or -1: it cannot be recorded
 */
int mf_slot(HDC h, HANDLE obj)
{
    int i = slot_of(h, obj);
    BOOL ok = FALSE;
    if (i >= 0)
        return i;
    switch (magic_of(obj)) {
    case PEN_MAGIC: {
        LOGPEN lp = ((LPPENOBJ)obj_get(obj, PEN_MAGIC))->lp;
        ok = mf_recw(h, MR_CREATEPENINDIRECT, sizeof lp / 2, (WORD __far *)&lp);
        break;
    }
    case BRUSH_MAGIC: ok = make_brush(h, obj); break;
    case FONT_MAGIC: ok = make_font(h, obj); break;
    case PAL_MAGIC: ok = make_palette(h, obj); break;
    case RGN_MAGIC: ok = make_region(h, obj); break;
    }
    return ok ? slot_new(h, obj) : -1;
}

/* ---- the recording calls GDI's other files make: objects ---- */

/**
 * @brief SelectObject on a metafile DC (GD9): the object's creation record
 *        the first time, then META_SELECTOBJECT with its slot.
 * @param h   the metafile DC
 * @param obj the object
 * @return the previous object of its kind (a stock object at first); 1 for
 *         a region, selected as the clip region by the same record; 0 for a
 *         bitmap, which cannot be selected but takes a slot all the same
 */
HGDIOBJ mf_select(HDC h, HGDIOBJ obj)
{
    WORD kind = magic_of(obj);
    LPMFDC m;
    HANDLE old;
    int i;
    if (kind == BITMAP_MAGIC) {
        i = slot_new(h, obj);
        if (i >= 0)
            slot_set(h, i, 0);
        return 0;
    }
    if (kind != PEN_MAGIC && kind != BRUSH_MAGIC && kind != FONT_MAGIC && kind != RGN_MAGIC)
        return 0;
    i = mf_slot(h, obj);
    if (i < 0 || !mf_rec1(h, MR_SELECTOBJECT, i))
        return 0;
    m = mf_get(h);
    switch (kind) {
    case PEN_MAGIC:
        old = m->hPen;
        m->hPen = obj;
        return old;
    case BRUSH_MAGIC:
        old = m->hBrush;
        m->hBrush = obj;
        return old;
    case FONT_MAGIC:
        old = m->hFont;
        m->hFont = obj;
        return old;
    }
    return 1;
}

/**
 * @brief SelectPalette on a metafile DC.
 * @param h   the metafile DC
 * @param pal the palette
 * @return 1 (GD9: not the previous palette), 0: it cannot be recorded
 */
HPALETTE mf_select_palette(HDC h, HPALETTE pal)
{
    LPMFDC m;
    HPALETTE old;
    int i = mf_slot(h, pal);
    if (i < 0 || !mf_rec1(h, MR_SELECTPALETTE, i))
        return 0;
    m = mf_get(h);
    old = m->hPal;
    m->hPal = pal;
    palref_remove(old, h);
    palref_add(pal, h);
    return 1;
}

/**
 * @brief DeleteObject: in every open metafile that has the object, a
 *        META_DELETEOBJECT record and its slot free again. GD9: an object
 *        selected in the metafile DC goes without a record and keeps its
 *        slot.
 * @param obj the object
 */
void mf_deleted(HANDLE obj)
{
    HDC h, next;
    for (h = mf_list; h; h = next) {
        LPMFDC m = mf_get(h);
        int i;
        if (!m)
            break;
        next = m->hNextMf;
        i = slot_of(h, obj);
        if (i < 0)
            continue;
        if (m->hPen == obj || m->hBrush == obj || m->hFont == obj || m->hPal == obj)
            slot_set(h, i, DEAD_SLOT);
        else {
            mf_rec1(h, MR_DELETEOBJECT, i);
            slot_set(h, i, 0);
        }
    }
}

/* ---- a palette's metafile list ----

   (Schulman ch. 8: the object header's wMetaList.) What GD9 saw on 3.1:
   each SelectPalette into a metafile DC adds the DC to the palette's list,
   and selecting another palette there takes one entry of the DC off the
   previous palette's list; closing the metafile takes nothing off.
   AnimatePalette and ResizePalette write their record once for every
   entry, into the DC the entry names: an entry left by a closed metafile
   names whatever metafile DC has that handle now (in GD9, the next
   metafile, which got the same handle: one change came out as many records
   as the palette had had selections). w16 keeps the list here (pairs of
   palette and DC; wMetaList is ExtendedGdiHeap's) and writes into an
   entry's DC when it is an open metafile DC. */

typedef struct { HPALETTE pal; HDC dc; } PALREF;
#define PALREF_STEP 16                  /* entries added at once */
static HGLOBAL palrefs;                 /* PALREF[] */
static WORD npalrefs, palrefs_room;

/** @brief Adds an entry to the list. @param pal the palette @param dc the metafile DC */
static void palref_add(HPALETTE pal, HDC dc)
{
    PALREF __far *r;
    if (npalrefs == palrefs_room) {
        DWORD size = (DWORD)(npalrefs + PALREF_STEP) * sizeof(PALREF);
        HGLOBAL g = palrefs ? GlobalReAlloc(palrefs, size, GMEM_MOVEABLE)
                            : GlobalAlloc(GMEM_MOVEABLE, size);
        if (!g)
            return;
        if (!palrefs)
            gdi_owns(g);
        palrefs = g;
        palrefs_room += PALREF_STEP;
    }
    r = (PALREF __far *)GlobalLock(palrefs) + npalrefs++;
    r->pal = pal;
    r->dc = dc;
    GlobalUnlock(palrefs);
}

/**
 * @brief Takes entries off the list.
 * @param pal the palette
 * @param dc  the metafile DC: one entry of the two goes; 0: every entry of
 *            the palette (it is deleted)
 */
static void palref_remove(HPALETTE pal, HDC dc)
{
    PALREF __far *r, __far *to;
    BOOL more = TRUE;
    WORD n = npalrefs;
    if (!n)
        return;
    r = to = GlobalLock(palrefs);
    for (; n; n--, r++) {
        if (more && r->pal == pal && (!dc || r->dc == dc)) {
            npalrefs--;
            more = !dc;
            continue;
        }
        *to++ = *r;
    }
    GlobalUnlock(palrefs);
}

/** @brief A palette is deleted: its list goes. */
void mf_palette_gone(HPALETTE pal)
{
    palref_remove(pal, 0);
}

/**
 * @brief AnimatePalette, ResizePalette: the record for every entry of the
 *        palette's list whose DC is an open metafile DC.
 * @param pal the palette
 * @param fn  the record's number
 * @param n   its parameter words
 * @param w   they
 */
void mf_palette_changed(HPALETTE pal, WORD fn, WORD n, const WORD __far *w)
{
    WORD i;
    for (i = 0; i < npalrefs; i++) {
        PALREF r = ((PALREF __far *)GlobalLock(palrefs))[i];
        GlobalUnlock(palrefs);
        if (r.pal == pal && mf_dc(r.dc))
            mf_recw(r.dc, fn, n, w);
    }
}

/* ---- the recording calls GDI's other files make: records with data ---- */

/**
 * @brief Copies bytes into a record, to a word: a last odd one is followed
 *        by a zero.
 * @param p where in the record
 * @param s the bytes, or NULL: left as they come
 * @param n how many
 * @return the words they take
 */
static WORD put_bytes(WORD __far *p, const void __far *s, WORD n)
{
    WORD k = (n >> 1) + (n & 1);
    if (k) {
        p[k - 1] = 0;
        if (s)
            mem_copy(p, s, n);
    }
    return k;
}

/**
 * @brief TextOut: the count, the string (to a word), y, x.
 * @param h the metafile DC
 * @param x the place
 * @param y ...
 * @param s the string
 * @param n its characters
 * @return FALSE: no room
 */
BOOL mf_text(HDC h, int x, int y, LPCSTR s, int n)
{
    WORD len = max(n, 0);
    WORD __far *p = mf_begin(h, MR_TEXTOUT, 3 + ((DWORD)len + 1) / 2);
    if (!p)
        return FALSE;
    *p++ = n;
    p += put_bytes(p, s, len);
    p[0] = y;
    p[1] = x;
    mf_end(h);
    return TRUE;
}

/**
 * @brief ExtTextOut (GD9): y, x, the count, the options, the rectangle only
 *        when there are options, the string (to a word), the widths when
 *        given.
 * @param h   the metafile DC
 * @param x   the place
 * @param y   ...
 * @param opt the options
 * @param rc  the rectangle, or NULL
 * @param s   the string
 * @param n   its characters
 * @param dx  their widths, or NULL
 * @return FALSE: no room
 */
BOOL mf_exttext(HDC h, int x, int y, WORD opt, const RECT __far *rc, LPCSTR s, int n,
                const short __far *dx)
{
    WORD len = max(n, 0);
    WORD __far *p = mf_begin(h, MR_EXTTEXTOUT, 4 + (opt ? 4 : 0) + ((DWORD)len + 1) / 2 +
                                                   (dx ? len : 0));
    if (!p)
        return FALSE;
    p[0] = y;
    p[1] = x;
    p[2] = len;
    p[3] = opt;
    p += 4;
    if (opt) {
        if (rc)
            mem_copy(p, rc, sizeof(RECT));
        else
            mem_set(p, 0, sizeof(RECT));        /* (3.1 reads a rectangle at NULL) */
        p += 4;
    }
    p += put_bytes(p, s, len);
    if (dx)
        mem_copy(p, dx, len * 2);
    mf_end(h);
    return TRUE;
}

/**
 * @brief Polygon, Polyline: the count and the points.
 * @param h   the metafile DC
 * @param fn  MR_POLYGON or MR_POLYLINE
 * @param pts the points
 * @param n   how many
 * @return FALSE: no room, or a negative count
 */
BOOL mf_poly(HDC h, WORD fn, const POINT __far *pts, int n)
{
    WORD __far *p;
    if (n < 0 || !(p = mf_begin(h, fn, 1 + 2 * (DWORD)n)))
        return FALSE;
    p[0] = n;
    mem_copy(p + 1, pts, n * sizeof(POINT));
    mf_end(h);
    return TRUE;
}

/**
 * @brief PolyPolygon: the polygons, each one's count, the points.
 * @param h      the metafile DC
 * @param pts    all points
 * @param counts each polygon's
 * @param n      the polygons
 * @return FALSE: no room, or a negative count
 */
BOOL mf_polypoly(HDC h, const POINT __far *pts, const int __far *counts, int n)
{
    WORD __far *p;
    DWORD total = 0;
    int i;
    if (n < 0)
        return FALSE;
    for (i = 0; i < n; i++) {
        if (counts[i] < 0)
            return FALSE;
        total += counts[i];
    }
    p = mf_begin(h, MR_POLYPOLYGON, 1 + (DWORD)n + 2 * total);
    if (!p)
        return FALSE;
    p[0] = n;
    mem_copy(p + 1, counts, n * 2);
    mem_copy(p + 1 + n, pts, (WORD)total * sizeof(POINT));
    mf_end(h);
    return TRUE;
}

/**
 * @brief Escape (GD9): the escape's number, the count, the data to a word.
 * @param h  the metafile DC
 * @param fn the escape
 * @param n  the data's bytes
 * @param in the data, or NULL
 * @return 1, or 0: no room
 */
int mf_escape(HDC h, int fn, int n, LPCSTR in)
{
    WORD len = max(n, 0);
    WORD __far *p = mf_begin(h, MR_ESCAPE, 2 + ((DWORD)len + 1) / 2);
    if (!p)
        return 0;
    p[0] = fn;
    p[1] = n;
    put_bytes(p + 2, in, len);
    mf_end(h);
    return 1;
}

/**
 * @brief Writes a rectangle as records have it: the parameters reversed.
 * @param p where in the record
 * @return after it
 */
static WORD __far *put_rect(WORD __far *p, int x, int y, int w, int h)
{
    p[0] = h;
    p[1] = w;
    p[2] = y;
    p[3] = x;
    return p + 4;
}

/**
 * @brief BitBlt and StretchBlt (GD9): META_DIBBITBLT / META_DIBSTRETCHBLT
 *        with the raster operation (low word first), the source's then the
 *        destination's rectangle as reversed parameters, then the whole
 *        source bitmap as a DIB.
 *
 * With no source (a pattern operation) BitBlt records the source DC's 0 in
 * its place and no bitmap, and StretchBlt records nothing (and fails).
 *
 * @param h       the metafile DC
 * @param x       the destination
 * @param y       ...
 * @param w       ...
 * @param hh      its height
 * @param hsrc    the source; one that is not a memory DC: nothing, 0
 * @param xs      its rectangle
 * @param ys      ...
 * @param ws      ... (StretchBlt's)
 * @param hs      ...
 * @param rop     the raster operation
 * @param stretch nonzero for StretchBlt
 * @return FALSE when nothing was recorded
 */
BOOL mf_blt(HDC h, int x, int y, int w, int hh, HDC hsrc, int xs, int ys, int ws, int hs,
            DWORD rop, int stretch)
{
    BOOL source = (((rop >> 2) ^ rop) & 0x330000L) != 0;
    WORD __far *p;
    DWORD words = 1;                    /* (the 0 for no source) */
    HBITMAP hbm = 0;
    if (source) {
        LPDC sdc = dc_get(hsrc);
        if (!sdc || !(sdc->flags & DCF_MEMORY) || !sdc->hBitmap)
            return FALSE;
        hbm = sdc->hBitmap;
        words = (bm_dib(hbm, 0) + 1) / 2;
        if (!words)
            return FALSE;
    } else if (stretch)
        return FALSE;
    p = mf_begin(h, stretch ? MR_DIBSTRETCHBLT : MR_DIBBITBLT, (stretch ? 10 : 8) + words);
    if (!p)
        return FALSE;
    *(DWORD __far *)p = rop;
    p += 2;
    if (stretch) {
        *p++ = hs;
        *p++ = ws;
    }
    *p++ = ys;
    *p++ = xs;
    if (!source)
        *p++ = 0;
    p = put_rect(p, x, y, w, hh);
    if (source)
        bm_dib(hbm, p);
    mf_end(h);
    return TRUE;
}

/**
 * @brief Writes a DIB into a record (itself under 64K, its block at offset 0).
 * @param p    where in the record
 * @param bmi  the BITMAPINFO
 * @param head its bytes
 * @param bits the bits (a huge pointer: they may cross 64K)
 * @param n    their bytes
 */
static void put_dib(WORD __far *p, const void __far *bmi, WORD head, const void __far *bits, DWORD n)
{
    mem_copy(p, bmi, head);
    huge_copy(MAKELP(SELECTOROF(p), 0), (DWORD)OFFSETOF(p) + head, MAKELP(SELECTOROF(bits), 0),
              OFFSETOF(bits), n);
}

/**
 * @brief SetDIBitsToDevice (GD9): usage, the scans, the first scan, the
 *        source's y, x, height and width, the destination's y and x, then
 *        the BITMAPINFO and the scans given.
 * @param h     the metafile DC
 * @param x     the destination
 * @param y     ...
 * @param cx    the source's size
 * @param cy    ...
 * @param xs    its corner
 * @param ys    ...
 * @param start the first scan line given
 * @param n     the lines given
 * @param bits  their bits
 * @param bmi   the BITMAPINFO
 * @param usage DIB_*
 * @return FALSE when nothing was recorded
 */
BOOL mf_dibtodev(HDC h, int x, int y, int cx, int cy, int xs, int ys, WORD start, WORD n,
                 const void __far *bits, const void __far *bmi, WORD usage)
{
    WORD head;
    DWORD size;
    WORD __far *p;
    if (!bmi || !bits)
        return FALSE;
    head = dib_head(bmi, usage);
    size = dib_lines(bmi, n);
    p = mf_begin(h, MR_SETDIBTODEV, 9 + (head + size + 1) / 2);
    if (!p)
        return FALSE;
    p[0] = usage;
    p[1] = n;
    p[2] = start;
    p[3] = ys;
    p[4] = xs;
    put_dib(put_rect(p + 5, x, y, cx, cy), bmi, head, bits, size);
    mf_end(h);
    return TRUE;
}

/**
 * @brief StretchDIBits (GD9): the raster operation, usage, the source's
 *        height, width, y, x, the destination's height, width, y, x, the
 *        BITMAPINFO and the whole DIB's bits.
 * @param h     the metafile DC
 * @param xd    the destination
 * @param yd    ...
 * @param wd    ...
 * @param hd    ...
 * @param xs    the source
 * @param ys    ...
 * @param ws    ...
 * @param hs    ...
 * @param bits  the DIB's bits
 * @param bmi   its BITMAPINFO
 * @param usage DIB_*
 * @param rop   the raster operation
 * @return FALSE when nothing was recorded
 */
BOOL mf_stretchdib(HDC h, int xd, int yd, int wd, int hd, int xs, int ys, int ws, int hs,
                   const void __far *bits, const void __far *bmi, WORD usage, DWORD rop)
{
    WORD head;
    DWORD size;
    WORD __far *p;
    if (!bmi || !bits)
        return FALSE;
    head = dib_head(bmi, usage);
    size = dib_lines(bmi, dib_height(bmi));
    p = mf_begin(h, MR_STRETCHDIB, 11 + (head + size + 1) / 2);
    if (!p)
        return FALSE;
    *(DWORD __far *)p = rop;
    p[2] = usage;
    p = put_rect(p + 3, xs, ys, ws, hs);
    put_dib(put_rect(p, xd, yd, wd, hd), bmi, head, bits, size);
    mf_end(h);
    return TRUE;
}

/* ---- files ---- */

/** @brief Frees a global block, if there is one. */
static void drop(HGLOBAL g)
{
    if (g)
        GlobalFree(g);
}

/**
 * @brief Writes a file.
 * @param name its name
 * @param p    what goes in, from a block's start (at offset 0)
 * @param n    the bytes
 * @return FALSE when it could not be written
 */
static BOOL write_file(LPCSTR name, const void __far *p, DWORD n)
{
    int fh = _lcreat(name, 0);
    DWORD at = 0;
    if (fh == -1)
        return FALSE;
    while (at < n) {
        WORD k = (WORD)min(n - at, (DWORD)FILE_PIECE);
        if (_lwrite(fh, huge_ptr((void __far *)p, at), k) != k)
            break;
        at += k;
    }
    _lclose(fh);
    return at >= n;
}

/**
 * @brief Reads a disk metafile.
 * @param name its name
 * @param size receives its bytes
 * @return a new block with its contents; 0: not there, or shorter than a
 *         header
 */
static HGLOBAL read_file(LPCSTR name, DWORD *size)
{
    char of[136];                       /* an OFSTRUCT */
    int fh = OpenFile(name, of, 0);
    DWORD n, at = 0;
    HGLOBAL g = 0;
    BYTE __far *p;
    if (fh == -1)
        return 0;
    *size = n = _llseek(fh, 0, 2);
    _llseek(fh, 0, 0);
    if ((long)n >= (long)sizeof(METAHEADER))
        g = GlobalAlloc(GMEM_MOVEABLE, n);
    if (g) {
        p = GlobalLock(g);
        while (at < n) {
            WORD k = (WORD)min(n - at, (DWORD)FILE_PIECE);
            if (_lread(fh, huge_ptr(p, at), k) != k)
                break;
            at += k;
        }
        GlobalUnlock(g);
        if (at < n) {
            GlobalFree(g);
            g = 0;
        }
    }
    _lclose(fh);
    return g;
}

/* a disk metafile's handle (GD9: GDI's block of C0h bytes as KRNL386
   gives it): the header with mtType 2, a word, the file's size (a DWORD,
   as GetMetaFile leaves it), then the file's OFSTRUCT from KERNEL's
   OpenFile (its path at offset 20h) */
#define DH_FILESIZE 20
#define DH_OF 24
#define DH_SIZE 0xC0
#define DH_NAME(p) ((LPSTR)(p) + DH_OF + 8)

/**
 * @brief Makes a disk metafile's handle.
 * @param mh   the metafile's header
 * @param name its file
 * @param size the file's size to note
 * @return the handle, or 0: no memory
 */
static HGLOBAL disk_handle(const METAHEADER __far *mh, LPCSTR name, DWORD size)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, DH_SIZE);
    BYTE __far *p;
    if (!g)
        return 0;
    gdi_owns(g);
    p = GlobalLock(g);
    *(LPMH)p = *mh;
    ((LPMH)p)->mtType = MT_DISK;
    *(DWORD __far *)(p + DH_FILESIZE) = size;
    if (OpenFile(name, p + DH_OF, OF_EXIST) == -1)
        lstrcpy(DH_NAME(p), name);
    GlobalUnlock(g);
    return g;
}

/* ---- CreateMetaFile, CloseMetaFile ---- */

/**
 * @brief Notes a disk metafile's name, and makes the file: a name it cannot
 *        have fails here.
 * @param file the name
 * @return a block of GDI's with it, or 0
 */
static HGLOBAL name_block(LPCSTR file)
{
    int fh = _lcreat(file, 0);
    WORD n = lstrlen(file) + 1;
    HGLOBAL g;
    if (fh == -1)
        return 0;
    _lclose(fh);
    g = GlobalAlloc(GMEM_MOVEABLE, n);
    if (g) {
        mem_copy(GlobalLock(g), file, n);
        GlobalUnlock(g);
        gdi_owns(g);
    }
    return g;
}

/**
 * @brief CreateMetaFile.
 * @param file the file of a disk metafile, or NULL
 * @return a metafile DC, or 0
 */
HDC GDIAPI CreateMetaFile(LPCSTR file)                             /* GDI.125 */
{
    HDC h;
    LPMFDC m;
    HGLOBAL g, name = 0;
    if (file && !(name = name_block(file)))
        return 0;
    g = GlobalAlloc(GMEM_MOVEABLE, 512);
    h = g ? obj_alloc(METAFILEDC_MAGIC, sizeof(MFDC)) : 0;
    if (!h) {
        drop(g);
        drop(name);
        return 0;
    }
    gdi_owns(g);
    m = mf_get(h);
    m->hMem = g;
    m->used = MH_WORDS * 2;
    m->room = GlobalSize(g);
    m->maxRec = REC_HDR;                /* the end record */
    m->hPen = stock[BLACK_PEN];
    m->hBrush = stock[WHITE_BRUSH];
    m->hFont = stock[DEVICE_DEFAULT_FONT];      /* (GD9) */
    m->hPal = stock[DEFAULT_PALETTE];
    m->hName = name;
    m->hNextMf = mf_list;
    mf_list = h;
    return h;
}

/** @brief Takes a metafile DC off the list of open ones. */
static void mf_unlink(HDC h)
{
    HDC cur = mf_list, prev = 0, next = mf_get(h)->hNextMf;
    while (cur && cur != h) {
        LPMFDC m = mf_get(cur);
        prev = cur;
        cur = m ? m->hNextMf : 0;
    }
    if (!cur)
        return;
    if (prev)
        mf_get(prev)->hNextMf = next;
    else
        mf_list = next;
}

/**
 * @brief Finishes a metafile's block: the header, and its size (MH_SLACK).
 * @param h the metafile DC, its records complete
 * @return the block
 */
static HGLOBAL mf_finish(HDC h)
{
    LPMFDC m = mf_get(h);
    HGLOBAL g = m->hMem, r;
    LPMH mh = GlobalLock(g);
    mh->mtType = MT_MEMORY;
    mh->mtHeaderSize = MH_WORDS;
    mh->mtVersion = 0x300;
    mh->mtSize = m->used / 2;
    mh->mtNoObjects = m->maxObj;
    mh->mtMaxRecord = m->maxRec;
    mh->mtNoParameters = 0;
    GlobalUnlock(g);
    r = GlobalReAlloc(g, m->used + MH_SLACK, GMEM_MOVEABLE);
    return r ? r : g;
}

/**
 * @brief Writes a finished metafile to its file (GD9: the file's header says
 *        mtType 1, the handle's 2).
 * @param g    the metafile's block; it is freed
 * @param name the block with the file's name
 * @param used the metafile's bytes
 * @return a handle naming the file, or 0
 */
static HGLOBAL mf_to_disk(HGLOBAL g, HGLOBAL name, DWORD used)
{
    LPMH mh = GlobalLock(g);
    LPCSTR file = GlobalLock(name);
    HGLOBAL r = write_file(file, mh, used) ? disk_handle(mh, file, 0) : 0;
    GlobalUnlock(name);
    GlobalUnlock(g);
    GlobalFree(g);
    return r;
}

/** @brief CloseMetaFile. @param h the metafile DC @return the metafile, or 0 */
HANDLE GDIAPI CloseMetaFile(HDC h)                                 /* GDI.126 */
{
    LPMFDC m = mf_get(h);
    HGLOBAL r = 0;
    if (!m)
        return 0;
    if (mf_rec0(h, MR_EOF)) {
        r = mf_finish(h);
        m = mf_get(h);
        if (m->hName)
            r = mf_to_disk(r, m->hName, m->used);
    } else
        GlobalFree(m->hMem);
    mf_unlink(h);
    m = mf_get(h);
    drop(m->hName);
    drop(m->hSlots);
    obj_free(h);
    return r;
}

/* ---- the metafile's handle ---- */

/**
 * @brief IsValidMetaFile: Schulman: the header's first fields are checked.
 * @param h any handle
 * @return TRUE for a memory or disk metafile
 */
BOOL GDIAPI IsValidMetaFile(HANDLE h)                              /* GDI.410 */
{
    LPMH mh;
    BOOL ok;
    if (!h || GlobalSize(h) < sizeof(METAHEADER))
        return FALSE;
    mh = GlobalLock(h);
    if (!mh)
        return FALSE;
    ok = (mh->mtType == MT_MEMORY || mh->mtType == MT_DISK) && mh->mtHeaderSize == MH_WORDS &&
         (mh->mtVersion == 0x300 || mh->mtVersion == 0x100);
    GlobalUnlock(h);
    return ok;
}

/** @brief DeleteMetaFile. @return FALSE for no metafile (GD5: 3.1's answer for 0) */
BOOL GDIAPI DeleteMetaFile(HANDLE h)                               /* GDI.127 */
{
    return IsValidMetaFile(h) && GlobalFree(h) == 0;
}

/**
 * @brief GetMetaFile. GD9: the header is not checked (a placeable file gives
 *        a handle IsValidMetaFile refuses).
 * @param name a disk metafile's file
 * @return a handle for it, or 0
 */
HANDLE GDIAPI GetMetaFile(LPCSTR name)                             /* GDI.124 */
{
    DWORD size;
    HGLOBAL g = read_file(name, &size), r;
    if (!g)
        return 0;
    r = disk_handle(GlobalLock(g), name, size);
    GlobalUnlock(g);
    GlobalFree(g);
    return r;
}

/* a metafile's records in memory */
typedef struct {
    HGLOBAL h;                          /* the block: the metafile itself, or */
    BOOL disk;                          /* a new one with its file's contents */
    LPMH mh;                            /* locked */
    DWORD words;                        /* mtSize, at most what the block has */
} MFBITS;

/**
 * @brief Opens a metafile's records.
 * @param h the metafile
 * @param b receives them; bits_close ends their use
 * @return FALSE for no metafile, or a disk one whose file cannot be read
 */
static BOOL bits_open(HANDLE h, MFBITS *b)
{
    LPMH mh;
    DWORD size;
    if (!IsValidMetaFile(h))
        return FALSE;
    mh = GlobalLock(h);
    b->disk = mh->mtType == MT_DISK;
    b->h = b->disk ? read_file(DH_NAME(mh), &size) : h;
    GlobalUnlock(h);
    if (!b->h)
        return FALSE;
    b->mh = GlobalLock(b->h);
    size = GlobalSize(b->h) / 2;        /* (not mtSize * 2: it wraps) */
    b->words = min(b->mh->mtSize, size);
    return TRUE;
}

/** @brief Ends the use of a metafile's records. */
static void bits_close(MFBITS *b)
{
    GlobalUnlock(b->h);
    if (b->disk)
        GlobalFree(b->h);
}

/**
 * @brief A record's size and number.
 * @param mh the metafile
 * @param at the record's place, in words
 * @param fn receives the number
 * @return the size in words
 */
static DWORD rec_at(LPMH mh, DWORD at, WORD *fn)
{
    /* (word by word: the record may lie across 64K) */
    WORD lo = *(WORD __far *)huge_ptr(mh, at * 2), hi = *(WORD __far *)huge_ptr(mh, at * 2 + 2);
    *fn = *(WORD __far *)huge_ptr(mh, at * 2 + 4);
    return MAKELONG(lo, hi);
}

/** @brief The words of a metafile up to and with its first end record. */
static DWORD words_to_eof(const MFBITS *b)
{
    DWORD at = b->mh->mtHeaderSize;
    while (at + REC_HDR <= b->words) {
        WORD fn;
        DWORD size = rec_at(b->mh, at, &fn);
        if (!fn || size < REC_HDR)
            return at + REC_HDR;
        at += size;
    }
    return b->words;
}

/**
 * @brief CopyMetaFile to a file. GD9, what 3.1's copies hold: a file to a
 *        file, the same words; memory to a file, the words up to the end
 *        record, the header (and the handle) saying 3 words more than the
 *        source.
 * @param b    the source
 * @param name the file
 * @return a handle naming it, or 0
 */
static HGLOBAL copy_to_file(MFBITS *b, LPCSTR name)
{
    LPMH mh = b->mh;
    WORD type = mh->mtType;
    DWORD size = mh->mtSize, words = b->disk ? b->words : words_to_eof(b);
    HGLOBAL r = 0;
    mh->mtType = MT_MEMORY;             /* (the source is put right again) */
    if (!b->disk)
        mh->mtSize = size + REC_HDR;
    if (write_file(name, mh, words * 2))
        r = disk_handle(mh, name, 0);
    mh->mtType = type;
    mh->mtSize = size;
    return r;
}

/**
 * @brief CopyMetaFile to memory (GD9): memory to memory, the same words; a
 *        file to memory 3 words more (mtSize too; 3.1 leaves whatever was in
 *        memory there, w16 zeros).
 * @param b the source
 * @return the copy, or 0
 */
static HGLOBAL copy_to_memory(MFBITS *b)
{
    DWORD words = b->words + (b->disk ? REC_HDR : 0);
    HGLOBAL r = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, words * 2 + MH_SLACK);
    LPMH d;
    if (!r)
        return 0;
    gdi_owns(r);
    d = GlobalLock(r);
    huge_copy(d, 0, b->mh, 0, b->words * 2);
    d->mtType = MT_MEMORY;
    d->mtSize = words;
    GlobalUnlock(r);
    return r;
}

/**
 * @brief CopyMetaFile.
 * @param h    the metafile
 * @param name the file of a disk copy, or NULL for one in memory
 * @return the copy, or 0
 */
HANDLE GDIAPI CopyMetaFile(HANDLE h, LPCSTR name)                  /* GDI.151 */
{
    MFBITS b;
    HGLOBAL r;
    if (!bits_open(h, &b))
        return 0;
    r = name ? copy_to_file(&b, name) : copy_to_memory(&b);
    bits_close(&b);
    return r;
}

/** @brief GetMetaFileBits: the same handle. @return it, or 0 for no metafile */
HGLOBAL GDIAPI GetMetaFileBits(HANDLE h)                           /* GDI.159 */
{
    return IsValidMetaFile(h) ? h : 0;
}

/** @brief SetMetaFileBits: the same handle. @return it, or 0 for no metafile */
HANDLE GDIAPI SetMetaFileBits(HGLOBAL h)                           /* GDI.160 */
{
    return IsValidMetaFile(h) ? h : 0;
}

/**
 * @brief SetMetaFileBitsBetter: the block becomes GDI's (SDK: so that OLE's
 *        metafiles outlive the program).
 * @return the same handle, or 0 for no metafile
 */
HANDLE GDIAPI SetMetaFileBitsBetter(HGLOBAL h)                     /* GDI.196 */
{
    if (!IsValidMetaFile(h))
        return 0;
    gdi_owns(h);
    return h;
}

/* ---- playback: does a record hold what playing it reads? ---- */

/**
 * @brief Does a packed DIB's header and colour table fit in its record
 *        (counted without wrapping)?
 * @param bmi   the DIB
 * @param words the record's words from there on
 * @param usage DIB_*
 */
static BOOL dib_fits(const void __far *bmi, WORD words, WORD usage)
{
    LPBMIH bi = (LPBMIH)bmi;
    DWORD bytes = (DWORD)words * 2, n;
    if (bytes < 4)
        return FALSE;
    if (bi->biSize == sizeof(BITMAPCOREHEADER))
        return bytes >= sizeof(BITMAPCOREHEADER) && dib_head(bmi, usage) <= bytes;
    if (bytes < sizeof(BITMAPINFOHEADER) || bi->biSize > bytes)
        return FALSE;
    n = bi->biClrUsed ? bi->biClrUsed : dib_ncolors(bi->biBitCount);
    return n <= bytes && bi->biSize + n * (usage == DIB_PAL_COLORS ? 2 : 4) <= bytes;
}

/** @brief Do a PolyPolygon record's counts and points fit? @param p its words @param words they */
static BOOL polypoly_fits(const WORD __far *p, WORD words)
{
    DWORD need = 1 + (DWORD)p[0];
    WORD i;
    if (need > words)
        return FALSE;
    for (i = 1; i <= p[0]; i++)
        need += 2 * (DWORD)p[i];
    return need <= words;
}

/** The words of n bytes. */
#define WORDS_OF(n) (((DWORD)(n) + 1) / 2)

/**
 * @brief Does a record hold what playing it reads: its function's fixed
 *        words, and the counts and DIB headers it carries? (A damaged
 *        metafile's or a program's own record that does not is passed over,
 *        as an unknown one.)
 * @param fn    the record's number
 * @param p     its parameters
 * @param words how many there are
 */
static BOOL rec_fits(WORD fn, const WORD __far *p, WORD words)
{
    switch (fn) {
    case MR_CREATEFONTINDIRECT:         /* (as much of either as there is) */
    case MR_CREATEREGION:
        return TRUE;
    case MR_CREATEPENINDIRECT:
        return words >= 5;
    case MR_CREATEBRUSHINDIRECT:
        return words >= 4;
    case MR_SELECTPALETTE:
        return words >= 1;
    case MR_TEXTOUT:
        return words >= 1 && 3 + WORDS_OF(p[0]) <= words;
    case MR_EXTTEXTOUT:
        return words >= 4 && (p[3] ? 8 : 4) + WORDS_OF(p[2]) <= words;
    case MR_POLYGON:
    case MR_POLYLINE:
        return words >= 1 && 1 + 2 * (DWORD)p[0] <= words;
    case MR_POLYPOLYGON:
        return words >= 1 && polypoly_fits(p, words);
    case MR_ESCAPE:
        return words >= 2 && 2 + WORDS_OF(p[1]) <= words;
    case MR_CREATEPALETTE:
    case MR_ANIMATEPALETTE:
    case MR_SETPALENTRIES:
        return words >= 2 && 2 + 2 * (DWORD)p[1] <= words;
    case MR_DIBCREATEPATTERNBRUSH:
        return words >= 2 && (p[0] != BS_PATTERN || dib_fits(p + 2, words - 2, DIB_RGB_COLORS));
    case MR_DIBBITBLT:
        return words >= 9 && (words == 9 || dib_fits(p + 8, words - 8, DIB_RGB_COLORS));
    case MR_DIBSTRETCHBLT:
        return words >= 10 && (words == 10 || dib_fits(p + 10, words - 10, DIB_RGB_COLORS));
    case MR_SETDIBTODEV:
        return words >= 9 && dib_fits(p + 9, words - 9, p[0]);
    case MR_STRETCHDIB:
        return words >= 11 && dib_fits(p + 11, words - 11, p[2]);
    }
    return words >= fn >> 8;            /* (the number says how many it has) */
}

/* ---- playback: the records ----

   Each play_* function plays the records of one kind and returns FALSE for
   a number that is not of its kind. p is the record's parameters, words
   how many; ht the handle table, n its slots. */

typedef int (__far __pascal *MFENUMPROC)(HDC, HANDLE __far *, LPMR, int, DWORD);

/** Two of a record's words as a DWORD. */
#define PDWORD(p) (*(const DWORD __far *)(p))

/** @brief Plays the records that set the DC's attributes. */
static BOOL play_attribute(HDC h, WORD fn, const WORD __far *p)
{
    switch (fn) {
    case MR_SETBKCOLOR: SetBkColor(h, PDWORD(p)); break;
    case MR_SETBKMODE: SetBkMode(h, p[0]); break;
    case MR_SETMAPMODE: SetMapMode(h, p[0]); break;
    case MR_SETROP2: SetROP2(h, p[0]); break;
    case MR_SETRELABS: SetRelAbs(h, p[0]); break;
    case MR_SETPOLYFILLMODE: SetPolyFillMode(h, p[0]); break;
    case MR_SETSTRETCHBLTMODE: SetStretchBltMode(h, p[0]); break;
    case MR_SETTEXTCHAREXTRA: SetTextCharacterExtra(h, p[0]); break;
    case MR_SETTEXTCOLOR: SetTextColor(h, PDWORD(p)); break;
    case MR_SETTEXTJUSTIFICATION: SetTextJustification(h, p[1], p[0]); break;
    case MR_SETTEXTALIGN: SetTextAlign(h, p[0]); break;
    case MR_SETMAPPERFLAGS: SetMapperFlags(h, PDWORD(p)); break;
    case MR_SETWINDOWORG: SetWindowOrg(h, p[1], p[0]); break;
    case MR_SETWINDOWEXT: SetWindowExt(h, p[1], p[0]); break;
    case MR_SETVIEWPORTORG: SetViewportOrg(h, p[1], p[0]); break;
    case MR_SETVIEWPORTEXT: SetViewportExt(h, p[1], p[0]); break;
    case MR_OFFSETWINDOWORG: OffsetWindowOrg(h, p[1], p[0]); break;
    case MR_SCALEWINDOWEXT: ScaleWindowExt(h, p[3], p[2], p[1], p[0]); break;
    case MR_OFFSETVIEWPORTORG: OffsetViewportOrg(h, p[1], p[0]); break;
    case MR_SCALEVIEWPORTEXT: ScaleViewportExt(h, p[3], p[2], p[1], p[0]); break;
    case MR_EXCLUDECLIPRECT: ExcludeClipRect(h, p[3], p[2], p[1], p[0]); break;
    case MR_INTERSECTCLIPRECT: IntersectClipRect(h, p[3], p[2], p[1], p[0]); break;
    case MR_OFFSETCLIPRGN: OffsetClipRgn(h, p[1], p[0]); break;
    case MR_SAVEDC:                     /* GD9: as the DC has them; a level */
        SaveDC(h);                      /* saved stays when the play ends */
        break;
    case MR_RESTOREDC:                  /* GD9: also below the metafile's own */
        RestoreDC(h, (short)p[0]);
        break;
    default: return FALSE;
    }
    return TRUE;
}

/** @brief Plays an ExtTextOut record; the widths are given when they are there. */
static void play_exttext(HDC h, const WORD __far *p, WORD words)
{
    WORD n = p[2], opt = p[3], at = opt ? 8 : 4, k = (WORD)WORDS_OF(n);
    const short __far *dx = 0;
    if (n && words >= (DWORD)at + k + n)
        dx = (const short __far *)(p + at + k);
    ExtTextOut(h, p[1], p[0], opt, opt ? (const RECT __far *)(p + 4) : 0, (LPCSTR)(p + at), n, dx);
}

/** @brief Plays the records that draw figures and text. */
static BOOL play_figure(HDC h, WORD fn, const WORD __far *p, WORD words)
{
    switch (fn) {
    case MR_LINETO: LineTo(h, p[1], p[0]); break;
    case MR_MOVETO: MoveTo(h, p[1], p[0]); break;
    case MR_ARC: Arc(h, p[7], p[6], p[5], p[4], p[3], p[2], p[1], p[0]); break;
    case MR_PIE: Pie(h, p[7], p[6], p[5], p[4], p[3], p[2], p[1], p[0]); break;
    case MR_CHORD: Chord(h, p[7], p[6], p[5], p[4], p[3], p[2], p[1], p[0]); break;
    case MR_ELLIPSE: Ellipse(h, p[3], p[2], p[1], p[0]); break;
    case MR_RECTANGLE: Rectangle(h, p[3], p[2], p[1], p[0]); break;
    case MR_ROUNDRECT: RoundRect(h, p[5], p[4], p[3], p[2], p[1], p[0]); break;
    case MR_FLOODFILL: FloodFill(h, p[3], p[2], PDWORD(p)); break;
    case MR_EXTFLOODFILL: ExtFloodFill(h, p[4], p[3], PDWORD(p + 1), p[0]); break;
    case MR_PATBLT: PatBlt(h, p[5], p[4], p[3], p[2], PDWORD(p)); break;
    case MR_SETPIXEL: SetPixel(h, p[3], p[2], PDWORD(p)); break;
    case MR_POLYGON: Polygon(h, (const POINT __far *)(p + 1), p[0]); break;
    case MR_POLYLINE: Polyline(h, (const POINT __far *)(p + 1), p[0]); break;
    case MR_POLYPOLYGON:
        PolyPolygon(h, (const POINT __far *)(p + 1 + p[0]), (const int __far *)(p + 1), p[0]);
        break;
    case MR_TEXTOUT: {
        const WORD __far *at = p + 1 + (WORD)WORDS_OF(p[0]);
        TextOut(h, at[1], at[0], (LPCSTR)(p + 1), p[0]);
        break;
    }
    case MR_EXTTEXTOUT: play_exttext(h, p, words); break;
    case MR_ESCAPE: Escape(h, p[0], p[1], (LPCSTR)(p + 2), 0); break;
    default: return FALSE;
    }
    return TRUE;
}

/**
 * @brief Makes a DIB record's bitmap again: a monochrome bitmap for a 1-bit
 *        DIB (so that the DC's colours apply as for a monochrome source,
 *        GD9's playback), else one of the device's format.
 * @param dib the packed DIB
 * @param old receives what the DC had selected
 * @return a memory DC with the bitmap selected (dib_source_free), or 0
 */
static HDC dib_source(const void __far *dib, HBITMAP *old)
{
    HDC s = CreateCompatibleDC(0);
    HBITMAP hbm;
    DIBFORMAT f;
    int w, y;
    if (!s)
        return 0;
    dib_format(dib, &f);
    w = (int)f.width;
    y = (int)dib_height(dib);
    hbm = f.bpp == 1 ? CreateBitmap(w, y, 1, 1, 0) : bm_screen(w, y);
    if (!hbm) {
        DeleteDC(s);
        return 0;
    }
    SetDIBits(s, hbm, 0, y, (const BYTE __far *)dib + dib_head(dib, DIB_RGB_COLORS),
              (void __far *)dib, DIB_RGB_COLORS);
    *old = SelectObject(s, hbm);
    return s;
}

/** @brief Frees dib_source's DC and bitmap. @param s the DC @param old what it had selected */
static void dib_source_free(HDC s, HBITMAP old)
{
    DeleteObject(SelectObject(s, old));
    DeleteDC(s);
}

/** @brief Plays the records that draw DIBs. */
static BOOL play_dib(HDC h, WORD fn, const WORD __far *p, WORD words)
{
    HBITMAP old;
    HDC s;
    switch (fn) {
    case MR_DIBBITBLT:
        if (words == 9)                 /* no source */
            PatBlt(h, p[8], p[7], p[6], p[5], PDWORD(p));
        else if ((s = dib_source(p + 8, &old)) != 0) {
            BitBlt(h, p[7], p[6], p[5], p[4], s, p[3], p[2], PDWORD(p));
            dib_source_free(s, old);
        }
        break;
    case MR_DIBSTRETCHBLT:
        if (words > 10 && (s = dib_source(p + 10, &old)) != 0) {
            StretchBlt(h, p[9], p[8], p[7], p[6], s, p[5], p[4], p[3], p[2], PDWORD(p));
            dib_source_free(s, old);
        }
        break;
    case MR_SETDIBTODEV: {
        BYTE __far *bmi = (BYTE __far *)(p + 9);
        SetDIBitsToDevice(h, p[8], p[7], p[6], p[5], p[4], p[3], p[2], p[1],
                          bmi + dib_head(bmi, p[0]), bmi, p[0]);
        break;
    }
    case MR_STRETCHDIB: {
        BYTE __far *bmi = (BYTE __far *)(p + 11);
        StretchDIBits(h, p[10], p[9], p[8], p[7], p[6], p[5], p[4], p[3],
                      bmi + dib_head(bmi, p[2]), bmi, p[2], PDWORD(p));
        break;
    }
    default: return FALSE;
    }
    return TRUE;
}

/** @brief The object in a slot of the handle table, 0 for none. */
static HANDLE ht_get(const HANDLE __far *ht, WORD n, WORD i)
{
    return i < n ? ht[i] : 0;
}

/** @brief Puts a new object into the lowest free slot; without one it goes. */
static void ht_put(HANDLE __far *ht, WORD n, HANDLE obj)
{
    WORD i;
    for (i = 0; i < n; i++)
        if (!ht[i]) {
            ht[i] = obj;
            return;
        }
    if (obj)
        DeleteObject(obj);
}

/**
 * @brief Deletes an object the metafile made (GD9: it goes even when it is
 *        selected; the DC gets the stock one).
 * @param h   the DC
 * @param obj the object
 */
static void play_delete(HDC h, HANDLE obj)
{
    LPDC dc = dc_get(h);
    if (dc)
        switch (magic_of(obj)) {
        case PEN_MAGIC:
            if (dc->hPen == obj)
                SelectObject(h, stock[BLACK_PEN]);
            break;
        case BRUSH_MAGIC:
            if (dc->hBrush == obj)
                SelectObject(h, stock[WHITE_BRUSH]);
            break;
        case FONT_MAGIC:
            if (dc->hFont == obj)
                SelectObject(h, stock[SYSTEM_FONT]);
            break;
        case PAL_MAGIC:
            if (dc->hPal == obj)
                GDISelectPalette(h, stock[DEFAULT_PALETTE], 0);
            break;
        }
    DeleteObject(obj);
}

/** @brief Plays the records that use the objects made. */
static BOOL play_object(HDC h, HANDLE __far *ht, WORD n, WORD fn, const WORD __far *p)
{
    HANDLE a, b;
    switch (fn) {
    case MR_SELECTOBJECT:
    case MR_SELECTCLIPREGION:
    case MR_SELECTPALETTE:
    case MR_FILLREGION:
    case MR_FRAMEREGION:
    case MR_INVERTREGION:
    case MR_PAINTREGION:
    case MR_DELETEOBJECT:
        break;
    default:
        return FALSE;
    }
    a = ht_get(ht, n, p[0]);
    if (!a)
        return TRUE;
    switch (fn) {
    case MR_SELECTOBJECT:
    case MR_SELECTCLIPREGION: SelectObject(h, a); break;
    case MR_SELECTPALETTE: GDISelectPalette(h, a, 0); break;
    case MR_FILLREGION:
        if ((b = ht_get(ht, n, p[1])) != 0)
            FillRgn(h, a, b);
        break;
    case MR_FRAMEREGION:
        if ((b = ht_get(ht, n, p[1])) != 0)
            FrameRgn(h, a, b, p[3], p[2]);
        break;
    case MR_INVERTREGION: InvertRgn(h, a); break;
    case MR_PAINTREGION: PaintRgn(h, a); break;
    case MR_DELETEOBJECT:
        play_delete(h, a);
        ht[p[0]] = 0;
        break;
    }
    return TRUE;
}

/**
 * @brief Makes a recorded region again: each scan's rectangles joined.
 * @param p     the record's parameters (make_region)
 * @param words how many
 * @return the region, or 0
 */
static HRGN region_of(const WORD __far *p, WORD words)
{
    HRGN r = CreateRectRgn(0, 0, 0, 0), t;
    WORD scans, at = RGN_HEAD;
    if (!r || words < RGN_HEAD)
        return r;
    t = CreateRectRgn(0, 0, 0, 0);
    for (scans = p[5]; scans && at + 3 <= words; scans--) {
        const WORD __far *s = p + at;   /* the count, top, bottom, the x values */
        WORD xs = s[0], j;
        if ((DWORD)at + 4 + xs > words)
            break;
        for (j = 0; j + 1 < xs; j += 2) {
            rgn_set_rect(t, s[3 + j], s[1], s[4 + j], s[2]);
            rgn_combine(r, r, t, RGN_OR);
        }
        at += 4 + xs;
    }
    DeleteObject(t);
    return r;
}

/** @brief Makes a pattern brush record's brush. @return it, or 0 */
static HBRUSH pattern_of(const WORD __far *p, WORD words)
{
    HBRUSH b = 0;
    WORD size = (words - 2) * 2;
    if (p[0] == BS_PATTERN) {           /* a bitmap's pattern: the bitmap made again */
        HBITMAP old, hbm;
        HDC s = dib_source(p + 2, &old);
        if (s) {
            hbm = SelectObject(s, old);
            b = CreatePatternBrush(hbm);
            DeleteObject(hbm);
            DeleteDC(s);
        }
    } else if (size) {
        HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, size);
        if (g) {
            mem_copy(GlobalLock(g), p + 2, size);
            GlobalUnlock(g);
            b = CreateDIBPatternBrush(g, p[1]);
            GlobalFree(g);
        }
    }
    return b;
}

/** @brief Plays the records that make objects: each goes into the lowest free slot. */
static BOOL play_create(HANDLE __far *ht, WORD n, WORD fn, const WORD __far *p, WORD words)
{
    HANDLE obj;
    switch (fn) {
    case MR_CREATEPENINDIRECT: obj = CreatePenIndirect((const LOGPEN __far *)p); break;
    case MR_CREATEBRUSHINDIRECT: {
        LOGBRUSH lb = *(const LOGBRUSH __far *)p;
        if (lb.lbStyle == BS_PATTERN || lb.lbStyle == BS_DIBPATTERN)
            lb.lbStyle = BS_SOLID;      /* (no bitmap here) */
        obj = CreateBrushIndirect(&lb);
        break;
    }
    case MR_CREATEFONTINDIRECT: {
        LOGFONT lf;
        mem_set(&lf, 0, sizeof lf);
        mem_copy(&lf, p, min(words, sizeof lf / 2) * 2);
        lf.lfFaceName[LF_FACESIZE - 1] = 0;
        obj = CreateFontIndirect(&lf);
        break;
    }
    case MR_CREATEPALETTE: obj = CreatePalette(p); break;
    case MR_CREATEREGION: obj = region_of(p, words); break;
    case MR_DIBCREATEPATTERNBRUSH: obj = pattern_of(p, words); break;
    default: return FALSE;
    }
    ht_put(ht, n, obj);
    return TRUE;
}

/** @brief Plays the records that change the DC's palette. */
static BOOL play_palette(HDC h, WORD fn, const WORD __far *p)
{
    const PALETTEENTRY __far *pe = (const PALETTEENTRY __far *)(p + 2);
    LPDC dc;
    HPALETTE pal;
    if (fn == MR_REALIZEPALETTE) {
        GDIRealizePalette(h);
        return TRUE;
    }
    if (fn != MR_ANIMATEPALETTE && fn != MR_SETPALENTRIES && fn != MR_RESIZEPALETTE)
        return FALSE;
    dc = dc_get(h);
    pal = dc ? dc->hPal : 0;
    if (!pal)
        return TRUE;
    switch (fn) {
    case MR_ANIMATEPALETTE: AnimatePalette(pal, p[0], p[1], pe); break;
    case MR_SETPALENTRIES: SetPaletteEntries(pal, p[0], p[1], pe); break;
    case MR_RESIZEPALETTE: ResizePalette(pal, p[0]); break;
    }
    return TRUE;
}

/**
 * @brief PlayMetaFileRecord: one record (also for PlayMetaFile). One that is
 *        not known, or too short for what it says, is passed over.
 * @param h  the DC
 * @param ht the handle table
 * @param mr the record
 * @param n  the table's slots
 */
void GDIAPI PlayMetaFileRecord(HDC h, HANDLE __far *ht, METARECORD __far *mr, WORD n) /* GDI.176 */
{
    const WORD __far *p;
    DWORD size;
    WORD words, fn;
    if (!mr)
        return;
    p = mr->rdParm;
    fn = mr->rdFunction;
    size = mr->rdSize;
    words = size > 0xFFFFL ? 0xFFFF : size > REC_HDR ? (WORD)size - REC_HDR : 0;
    if (!rec_fits(fn, p, words))
        return;
    if (!play_figure(h, fn, p, words) && !play_object(h, ht, n, fn, p) &&
        !play_attribute(h, fn, p) && !play_create(ht, n, fn, p, words) &&
        !play_dib(h, fn, p, words))
        play_palette(h, fn, p);
}

/* ---- playback: the whole metafile ---- */

/* what a DC gets back after a play */
typedef struct {
    HPEN pen;
    HBRUSH brush;
    HFONT font;
    HPALETTE pal;
    HRGN clip;                          /* a copy of its clip region, 0: none */
} PLAYDC;

/** @brief Notes a DC's objects before a play. @param h the DC @param s receives them */
static void play_save(HDC h, PLAYDC *s)
{
    LPDC dc = dc_get(h);
    mem_set(s, 0, sizeof *s);
    if (!dc)
        return;
    if (dc->hClipRgn) {
        s->clip = rgn_new(0, 0, 0, 0);
        dc = dc_get(h);
        if (s->clip)
            rgn_copy(s->clip, dc->hClipRgn);
        dc = dc_get(h);
    }
    s->pen = dc->hPen;
    s->brush = dc->hBrush;
    s->font = dc->hFont;
    s->pal = dc->hPal;
}

/**
 * @brief Gives a DC its own objects again (GD9), and the clip region as it
 *        was; the other attributes keep what the metafile set.
 * @param h the DC
 * @param s play_save's
 */
static void play_restore(HDC h, const PLAYDC *s)
{
    LPDC dc = dc_get(h);
    if (!dc) {
        if (s->clip)
            rgn_free(s->clip);
        return;
    }
    if (dc->hPen != s->pen && obj_magic(s->pen))
        SelectObject(h, s->pen);
    if (dc->hBrush != s->brush && obj_magic(s->brush))
        SelectObject(h, s->brush);
    if (dc->hFont != s->font && obj_magic(s->font))
        SelectObject(h, s->font);
    dc = dc_get(h);
    if (dc->hPal != s->pal && obj_magic(s->pal))
        GDISelectPalette(h, s->pal, 0);
    dc = dc_get(h);
    if (dc->hClipRgn)
        rgn_free(dc->hClipRgn);
    dc->hClipRgn = s->clip;
    dc_rao_invalidate(dc);
}

/** @brief EnumMetaFile's callback for one record. @return its answer */
static int call_record(MFENUMPROC proc, HDC h, HANDLE __far *ht, METARECORD __far *rec, int n, DWORD lp)
{
    WORD w[8];
    w[0] = (WORD)h;
    w[1] = HIWORD((DWORD)ht); w[2] = LOWORD((DWORD)ht);
    w[3] = HIWORD((DWORD)rec); w[4] = LOWORD((DWORD)rec);
    w[5] = n;
    w[6] = HIWORD(lp); w[7] = LOWORD(lp);
    return (int)call_program((FARPROC)proc, 8, w);
}

/**
 * @brief Plays the records one by one, or gives them to a callback; each as
 *        a copy (it may cross 64K; GD9: EnumMetaFile's callback gets a
 *        copy, not the metafile's memory).
 * @param h    the DC
 * @param b    the metafile
 * @param ht   the handle table
 * @param n    its slots
 * @param proc the callback, or NULL
 * @param lp   its last argument
 * @return FALSE when the callback ended it, or there was no memory
 */
static BOOL play_records(HDC h, const MFBITS *b, HANDLE __far *ht, WORD n, MFENUMPROC proc,
                         DWORD lp)
{
    HGLOBAL hrec = 0;
    LPMR rec = 0;                       /* the copy, locked */
    DWORD at = b->mh->mtHeaderSize, size, room = 0;
    BOOL ok = TRUE;
    for (; ok && at + REC_HDR <= b->words; at += size) {
        WORD fn;
        size = rec_at(b->mh, at, &fn);
        if (!fn || size < REC_HDR || at + size > b->words || size > REC_MAX)
            break;
        if (size > room) {
            if (hrec) {
                GlobalUnlock(hrec);
                GlobalFree(hrec);
            }
            hrec = GlobalAlloc(GMEM_MOVEABLE, size * 2);
            if (!hrec)
                return FALSE;
            rec = GlobalLock(hrec);
            room = size;
        }
        huge_copy(rec, 0, b->mh, at * 2, size * 2);
        if (proc)
            ok = call_record(proc, h, ht, rec, n, lp) != 0;
        else
            PlayMetaFileRecord(h, ht, rec, n);
    }
    if (hrec) {
        GlobalUnlock(hrec);
        GlobalFree(hrec);
    }
    return ok;
}

/**
 * @brief PlayMetaFile and EnumMetaFile. GD9: the objects made are deleted at
 *        the end, and the DC has its own again (play_restore).
 * @param h    the DC
 * @param hmf  the metafile
 * @param proc EnumMetaFile's callback, or NULL to play the records
 * @param lp   its last argument
 * @return TRUE when all records were played; also for a disk metafile whose
 *         file cannot be read, which plays nothing (GD9)
 */
static BOOL play(HDC h, HANDLE hmf, MFENUMPROC proc, DWORD lp)
{
    MFBITS b;
    PLAYDC own;
    HGLOBAL hht;
    HANDLE __far *ht;
    WORD n, i;
    BOOL ok = FALSE;
    if (!bits_open(hmf, &b))
        return IsValidMetaFile(hmf);
    n = b.mh->mtNoObjects;
    hht = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, (DWORD)max(n, 1) * sizeof(HANDLE));
    if (hht) {
        ht = GlobalLock(hht);
        play_save(h, &own);
        ok = play_records(h, &b, ht, n, proc, lp);
        play_restore(h, &own);
        for (i = 0; i < n; i++)
            if (ht[i])
                DeleteObject(ht[i]);
        GlobalUnlock(hht);
        GlobalFree(hht);
    }
    bits_close(&b);
    return ok;
}

/** @brief PlayMetaFile. @return FALSE for a bad DC or metafile */
BOOL GDIAPI PlayMetaFile(HDC h, HANDLE hmf)                        /* GDI.123 */
{
    if (!dc_get(h) && !mf_dc(h))
        return FALSE;
    return play(h, hmf, 0, 0);
}

/**
 * @brief EnumMetaFile: a callback for each record.
 * @param h    the DC, which may be 0
 * @param hmf  the metafile
 * @param proc the callback; it returns 0 to end
 * @param lp   its last argument
 * @return FALSE when it ended early
 */
BOOL GDIAPI EnumMetaFile(HDC h, HANDLE hmf, FARPROC proc, DWORD lp) /* GDI.175 */
{
    if (!proc)
        return FALSE;
    return play(h, hmf, (MFENUMPROC)proc, lp);
}

/** @brief FixupBogusPublisherMetafile: nothing to put right here. @return 0 */
int GDIAPI FixupBogusPublisherMetafile(HANDLE h, DWORD d)          /* GDI.464 */
{
    (void)h;
    (void)d;
    return 0;
}
