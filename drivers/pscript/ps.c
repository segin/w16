/**
 * @file ps.c
 * @brief PSCRIPT.DRV: Enable and Disable (the GDIINFO, the PDEVICE),
 *        Control (the escapes that run a job), ColorInfo, RealizeObject,
 *        EnumObj and EnumDFonts.
 *
 * A job: SETABORTPROC gives the DC (GDI passes its handle), STARTDOC
 * opens the spool job on the device's output and writes the prologue,
 * each NEWFRAME ends a page (the next begins with the next drawing),
 * ENDDOC writes the trailer and closes the job, ABORTDOC deletes it.
 */
#include "ps.h"

/** @name Escapes (SDK) */
/** @{ */
#define NEWFRAME 1
#define ABORTDOC 2
#define NEXTBAND 3
#define SETCOLORTABLE 4
#define GETCOLORTABLE 5
#define FLUSHOUTPUT 6
#define DRAFTMODE 7
#define QUERYESCSUPPORT 8
#define SETABORTPROC 9
#define STARTDOC 10
#define ENDDOC 11
#define GETPHYSPAGESIZE 12
#define GETPRINTINGOFFSET 13
#define GETSCALINGFACTOR 14
#define SETCOPYCOUNT 17
#define PASSTHROUGH 19
#define GETTECHNOLOGY 20
#define SETLINECAP 21
#define SETLINEJOIN 22
#define SETMITERLIMIT 23
#define BANDINFO 24
#define GETEXTENDEDTEXTMETRICS 256
#define EPSPRINTING 33
#define POSTSCRIPT_DATA 37
#define POSTSCRIPT_IGNORE 38
#define GETSETPAPERORIENT 30
#define ENUMPAPERBINS 31
#define GETSETPRINTORIENT 30
/** @} */

#define SP_ERROR (-1)

/** Whether a device is a memory bitmap (a PBITMAP: bmType 0). */
#define IS_BITMAP(d) (*(short __far *)(d) == 0)

/** @name GDI's brute functions, for memory bitmaps (draw.c) */
/** @{ */
DWORD __far __pascal dmColorInfo(LPVOID, DWORD, DWORD __far *);
DWORD __far __pascal dmRealizeObject(LPVOID, short, LPVOID, LPVOID, LPVOID);
WORD __far __pascal dmEnumObj(LPVOID, WORD, FARPROC, LPVOID);
/** @} */

static const char face_courier[] = "Courier";

/**
 * @brief The library's entry (KERNEL: DS the data segment, DI the instance).
 * @return 1
 */
int __cdecl __far ps_init(void)
{
    return 1;
}

/**
 * @brief The printable area's size in dots, as the settings make it.
 * @param dm the settings
 * @param w  receives the width
 * @param h  receives the height
 */
static void area(LPDEVMODE dm, short *w, short *h)
{
    const PAPER *pp = paper_of(dm->dmPaperSize);
    short pw = (short)((long)pp->w * RES / 72) - 2 * MARGIN_X;
    short ph = (short)((long)pp->h * RES / 72) - 2 * MARGIN_Y;
    if (dm->dmOrientation == DMORIENT_LANDSCAPE) {
        *w = ph;
        *h = pw;
    } else {
        *w = pw;
        *h = ph;
    }
}

/**
 * @brief The GDIINFO for some settings.
 * @param g  receives it
 * @param dm the settings
 */
static void gdiinfo(GDIINFO __far *g, LPDEVMODE dm)
{
    short w, h;
    area(dm, &w, &h);
    mem_set(g, 0, sizeof *g);
    g->dpVersion = 0x030A;
    g->dpTechnology = 2;                /* DT_RASPRINTER */
    g->dpHorzSize = (short)((w * 254L + RES * 5) / (RES * 10));
    g->dpVertSize = (short)((h * 254L + RES * 5) / (RES * 10));
    g->dpHorzRes = w;
    g->dpVertRes = h;
    g->dpBitsPixel = 1;
    g->dpPlanes = 1;
    g->dpNumBrushes = -1;
    g->dpNumPens = 5;                   /* (a black pen of each style: EnumObj) */
    g->dpNumFonts = 1;
    g->dpNumColors = 2;
    g->dpDEVICEsize = sizeof(PDEV);
    g->dpCurves = 0;                    /* (GDI draws them as polylines and scan lines) */
    g->dpLines = 0x0002 | 0x0020;       /* LC_POLYLINE | LC_STYLED */
    g->dpPolygonals = 0x0008;           /* PC_SCANLINE */
    /* TC_OP_CHARACTER | TC_OP_STROKE | TC_RA_ABLE: GDI's fonts are drawn (3.1's
       GDI gives a stroke font for every face without the last) */
    g->dpText = 0x0001 | 0x0002 | 0x2000;
    g->dpClip = 1;                      /* CP_RECTANGLE */
    /* RC_BITBLT RC_BITMAP64 RC_GDI20_OUTPUT RC_DI_BITMAP RC_DIBTODEV
       RC_BIGFONT RC_STRETCHDIB */
    g->dpRaster = 0x0001 | 0x0008 | 0x0010 | 0x0080 | 0x0200 | 0x0400 | 0x2000;
    g->dpAspectX = RES;
    g->dpAspectY = RES;
    g->dpAspectXY = (short)(RES * 1414L / 1000);
    g->dpStyleLen = RES / 10;
    /* the mapping modes: MM_LOMETRIC, MM_HIMETRIC, MM_LOENGLISH,
       MM_HIENGLISH, MM_TWIPS (an inch: 254, 2540, 100, 1000, 1440) */
    g->dpMLoWin.x = g->dpMLoWin.y = 254;
    g->dpMHiWin.x = g->dpMHiWin.y = 2540;
    g->dpELoWin.x = g->dpELoWin.y = 100;
    g->dpEHiWin.x = g->dpEHiWin.y = 1000;
    g->dpTwpWin.x = g->dpTwpWin.y = 1440;
    g->dpMLoVpt.x = g->dpMHiVpt.x = g->dpELoVpt.x = g->dpEHiVpt.x = g->dpTwpVpt.x = RES;
    g->dpMLoVpt.y = g->dpMHiVpt.y = g->dpELoVpt.y = g->dpEHiVpt.y = g->dpTwpVpt.y = -RES;
    g->dpLogPixelsX = RES;
    g->dpLogPixelsY = RES;
    g->dpDCManage = 0x0001;             /* (3.1's PostScript driver's) */
    /* (no palette: 0, as 3.1's PostScript driver) */
}

/**
 * @brief Enables a device (DDK Enable): style 1 copies the GDIINFO, else
 *        the PDEVICE is set up.
 * @param dev    the GDIINFO (style 1) or the PDEVICE to fill
 * @param style  bit 0: the GDIINFO
 * @param device the device's name
 * @param output the port or file
 * @param init   a DEVMODE, or NULL for WIN.INI's settings
 * @return the GDIINFO's size, or 1; 0 when it fails
 */
WORD EXPORT Enable(LPVOID dev, WORD style, LPCSTR device, LPCSTR output, LPVOID init)
{
    DEVMODE dm;
    LPPDEV p;
    LPDEVMODE in = (LPDEVMODE)init;
    if (in && in->dmSpecVersion >= 0x0300 && in->dmSize >= sizeof(DEVMODE) - 4) {
        dm_read(&dm, device, output);
        mem_copy(&dm, in, sizeof dm);
        dm.dmPaperSize = paper_of(dm.dmPaperSize)->id;
        if (dm.dmOrientation != DMORIENT_LANDSCAPE)
            dm.dmOrientation = DMORIENT_PORTRAIT;
        if (dm.dmCopies < 1)
            dm.dmCopies = 1;
    } else
        dm_read(&dm, device, output);
    if (style & 1) {
        gdiinfo((GDIINFO __far *)dev, &dm);
        return sizeof(GDIINFO);
    }
    p = (LPPDEV)dev;
    mem_set(p, 0, sizeof *p);
    p->pdType = PDEV_TYPE;
    p->magic = PDEV_MAGIC;
    p->dm = dm;
    area(&dm, &p->width, &p->height);
    if (output)
        lstrcpy(p->output, lstrlen(output) < sizeof p->output ? output : "");
    p->color = NOCOLOR;
    return 1;
}

/**
 * @brief Disables a device: a job still open is deleted.
 * @param dev the PDEVICE
 * @return 1
 */
WORD EXPORT Disable(LPVOID dev)
{
    LPPDEV p = (LPPDEV)dev;
    if (p->pdType == PDEV_TYPE && p->job > 0) {
        DeleteJob(p->job, 0);
        p->job = 0;
    }
    return 1;
}

/**
 * @brief Whether an escape is one this driver does (QUERYESCSUPPORT).
 * @param fn the escape
 * @return TRUE when supported
 */
static BOOL supported(WORD fn)
{
    switch (fn) {
    /* (DRAFTMODE, SETABORTPROC and GETSCALINGFACTOR work, but 3.1's
       PostScript driver does not claim them: PR1) */
    case NEWFRAME: case ABORTDOC: case FLUSHOUTPUT: case QUERYESCSUPPORT:
    case STARTDOC: case ENDDOC: case GETPHYSPAGESIZE:
    case GETPRINTINGOFFSET: case SETCOPYCOUNT: case PASSTHROUGH:
    case GETTECHNOLOGY: case EPSPRINTING: case NEXTBAND: case SETLINECAP: case SETLINEJOIN:
    case SETMITERLIMIT: case GETSETPRINTORIENT:
        return TRUE;
    }
    return FALSE;
}

/**
 * @brief Begins the page if none is begun (the first drawing after
 *        STARTDOC or NEWFRAME).
 * @param p the device
 * @return TRUE when drawing goes somewhere (a document is open)
 */
BOOL page_need(LPPDEV p)
{
    if (!p->indoc || p->aborted)
        return FALSE;
    if (!p->inpage) {
        StartSpoolPage(p->job);
        page_start(p);
    }
    return TRUE;
}

/**
 * @brief Ends the job: ENDDOC's (the last page ended) or ABORTDOC's.
 * @param p     the device
 * @param abort TRUE to delete it
 */
static void job_end(LPPDEV p, BOOL abort)
{
    if (!p->indoc)
        return;
    if (!abort) {
        if (p->inpage) {
            page_end(p);
            EndSpoolPage(p->job);
        }
        doc_end(p);
    }
    p->nbuf = 0;
    if (p->job > 0) {
        if (abort || p->aborted)
            DeleteJob(p->job, 0);
        else
            CloseJob(p->job);
    }
    p->job = 0;
    p->indoc = p->inpage = 0;
}

/**
 * @brief The escapes (DDK Control).
 * @param dev the PDEVICE
 * @param fn  the escape
 * @param in  its input
 * @param out its output
 * @return its result: positive for success, 0 for one not supported,
 *         SP_* errors for a job's
 */
WORD EXPORT Control(LPVOID dev, WORD fn, LPVOID in, LPVOID out)
{
    LPPDEV p = (LPPDEV)dev;
    if (p->pdType != PDEV_TYPE)
        return 0;
    switch (fn) {
    case QUERYESCSUPPORT:
        return in && supported(*(WORD __far *)in);
    case SETABORTPROC:
        /* GDI keeps the procedure; the driver gets the DC's handle */
        if (in)
            p->hdc = *(WORD __far *)in;
        return p->hdc ? p->hdc : 1;     /* (PR1 on 3.1: the DC's handle) */
    case STARTDOC: {
        short j;
        int i;
        if (p->indoc)
            return (WORD)SP_ERROR;
        for (i = 0; in && i < sizeof p->title - 1 && ((LPCSTR)in)[i]; i++)
            p->title[i] = ((LPCSTR)in)[i];
        p->title[i] = 0;
        j = OpenJob(p->output, p->title, p->hdc);
        if (j <= 0)
            return (WORD)(j ? j : SP_ERROR);
        p->job = j;
        p->indoc = 1;
        p->aborted = 0;
        p->page = 0;
        p->nbuf = 0;
        doc_start(p);
        return 1;
    }
    case NEWFRAME:
        if (!p->indoc)
            return (WORD)SP_ERROR;
        page_need(p);                   /* (an empty page is a page) */
        page_end(p);
        out_flush(p);
        EndSpoolPage(p->job);
        if (p->aborted) {
            job_end(p, TRUE);
            return (WORD)-2;            /* SP_APPABORT */
        }
        return 1;
    case ENDDOC:
        if (!p->indoc)
            return (WORD)SP_ERROR;
        job_end(p, FALSE);
        return 1;
    case ABORTDOC:
        job_end(p, TRUE);
        return 1;
    case FLUSHOUTPUT:
        out_flush(p);
        return 1;
    case DRAFTMODE:
        return 1;
    case NEXTBAND:
        /* one band, the whole page; then an empty one, which ends the page */
        if (!out || !p->indoc)
            return (WORD)SP_ERROR;
        if (!p->band) {
            ((LPRECT)out)->left = ((LPRECT)out)->top = 0;
            ((LPRECT)out)->right = p->width;
            ((LPRECT)out)->bottom = p->height;
            p->band = 1;
            return 1;
        }
        ((LPRECT)out)->left = ((LPRECT)out)->top = ((LPRECT)out)->right = ((LPRECT)out)->bottom = 0;
        p->band = 0;
        return Control(dev, NEWFRAME, 0, 0);
    case SETLINECAP:
    case SETLINEJOIN:
        /* (0 butt/miter, 1 round, 2 square/bevel; -1 asks: the old one 0) */
        if (in && *(short __far *)in >= 0 && *(short __far *)in <= 2 && page_need(p)) {
            out_int(p, *(short __far *)in);
            out_str(p, fn == SETLINECAP ? "setlinecap\n" : "setlinejoin\n");
        }
        if (out)
            *(short __far *)out = 0;
        return 1;
    case SETMITERLIMIT:
        if (in && *(short __far *)in >= 1 && page_need(p)) {
            out_int(p, *(short __far *)in);
            out_str(p, "setmiterlimit\n");
        }
        if (out)
            *(short __far *)out = 10;
        return 1;
    case GETSETPRINTORIENT:
        /* ORIENT: a DWORD orientation (1 portrait, 2 landscape) and 4 more;
           a change takes effect at the next STARTDOC's page size */
        if (out)
            *(DWORD __far *)out = p->dm.dmOrientation;
        if (in && (*(DWORD __far *)in == 1 || *(DWORD __far *)in == 2))
            p->dm.dmOrientation = (short)*(DWORD __far *)in;
        return p->dm.dmOrientation;
    case GETPHYSPAGESIZE: {
        const PAPER *pp = paper_of(p->dm.dmPaperSize);
        short w = (short)((long)pp->w * RES / 72), h = (short)((long)pp->h * RES / 72);
        if (!out)
            return 0;
        ((LPPOINT)out)->x = p->dm.dmOrientation == DMORIENT_LANDSCAPE ? h : w;
        ((LPPOINT)out)->y = p->dm.dmOrientation == DMORIENT_LANDSCAPE ? w : h;
        return 1;
    }
    case GETPRINTINGOFFSET:
        if (!out)
            return 0;
        ((LPPOINT)out)->x = p->dm.dmOrientation == DMORIENT_LANDSCAPE ? MARGIN_Y : MARGIN_X;
        ((LPPOINT)out)->y = p->dm.dmOrientation == DMORIENT_LANDSCAPE ? MARGIN_X : MARGIN_Y;
        return 1;
    case GETSCALINGFACTOR:
        if (!out)
            return 0;
        ((LPPOINT)out)->x = 0;
        ((LPPOINT)out)->y = 0;
        return 1;
    case SETCOPYCOUNT:
        if (in && *(short __far *)in > 0)
            p->dm.dmCopies = *(short __far *)in;
        if (out)
            *(short __far *)out = p->dm.dmCopies;
        return 1;
    case GETTECHNOLOGY:
        if (out)
            lstrcpy((LPSTR)out, "PostScript");
        return 1;
    case EPSPRINTING:
        return 1;
    case PASSTHROUGH:
        /* a count word, then the bytes, into the page as they are */
        if (!in || !page_need(p))
            return (WORD)SP_ERROR;
        out_scan_flush(p);
        {
            WORD n = *(WORD __far *)in;
            out_bytes(p, (LPCSTR)in + 2, n);
            p->color = NOCOLOR;
            p->font = 0;
            p->dash = 0;
            return n;
        }
    }
    return 0;
}

/**
 * @brief A colour's physical colour (the RGB itself) or a physical
 *        colour's logical one (DDK ColorInfo).
 * @param dev the PDEVICE
 * @param c   the colour
 * @param pc  receives the physical colour, or NULL to convert back
 * @return the colour the device shows for it
 */
DWORD EXPORT ColorInfo(LPVOID dev, DWORD c, DWORD __far *pc)
{
    if (IS_BITMAP(dev))
        return dmColorInfo(dev, c, pc);
    if (HIWORD(c) >= 0x0100 && HIWORD(c) != 0x0200)
        c = 0;                          /* (a palette index: black) */
    c &= 0xFFFFFFL;
    if (pc)
        *pc = c;
    return c;
}

/**
 * @brief Realizes a pen, brush or device font (DDK RealizeObject).
 *
 * Fonts: only Courier is the printer's own; for any other face 0, and GDI
 * draws with its own font.
 *
 * @param dev   the PDEVICE
 * @param style OBJ_PEN, OBJ_BRUSH, OBJ_FONT (negative: delete)
 * @param in    the logical object
 * @param out   receives the physical one, or NULL to ask its size
 * @param xform a font's TEXTXFORM
 * @return the size, or 1; 0 for none
 */
DWORD EXPORT RealizeObject(LPVOID dev, short style, LPVOID in, LPVOID out, LPVOID xform)
{
    DWORD n;
    if (IS_BITMAP(dev))
        return dmRealizeObject(dev, style, in, out, xform);
    if (style < 0)
        return 1;
    /* a size asked: enough for a memory bitmap's object too (GDI keeps
       one size for each device's pens and brushes) */
    if (!out && (style == OBJ_PEN || style == OBJ_BRUSH)) {
        n = LOWORD(dmRealizeObject(dev, style, in, 0, xform));
        return n > (style == OBJ_PEN ? sizeof(PPEN) : sizeof(PBRUSH)) ? n
               : style == OBJ_PEN ? sizeof(PPEN) : sizeof(PBRUSH);
    }
    switch (style) {
    case OBJ_PEN: {
        LPPPEN pp = (LPPPEN)out;
        LPEN __far *lp = (LPEN __far *)in;
        pp->style = lp->lopnStyle;
        pp->color = ColorInfo(dev, lp->lopnColor, 0);
        return sizeof(PPEN);
    }
    case OBJ_BRUSH: {
        LPPBRUSH pb = (LPPBRUSH)out;
        LBRUSH __far *lb = (LBRUSH __far *)in;
        mem_set(pb, 0, sizeof *pb);
        pb->style = lb->lbStyle;
        pb->color = ColorInfo(dev, lb->lbColor, 0);
        if (lb->lbStyle == BS_HATCHED)
            pb->hatch = lb->lbHatch;
        else if (lb->lbStyle == BS_PATTERN) {
            /* lbColor: the pattern's PBITMAP (8 by 8, a monochrome one's
               rows: 1 the background) */
            LPPBITMAP bm = (LPPBITMAP)lb->lbColor;
            int r;
            if (bm && bm->bmBits && bm->bmPlanes == 1 && bm->bmBitsPixel == 1)
                for (r = 0; r < 8 && r < bm->bmHeight; r++)
                    pb->pat[r] = ((LPBYTE)bm->bmBits)[r * bm->bmWidthBytes];
            else
                mem_set(pb->pat, 0xAA, 8);
        }
        return sizeof(PBRUSH);
    }
    case OBJ_FONT: {
        LOGFONT __far *lf = (LOGFONT __far *)in;
        LPDFONT f = (LPDFONT)out;
        short size;
        int i;
        /* (no face: the default font, Courier) */
        if (lf->lfFaceName[0] && lstrcmpi(lf->lfFaceName, face_courier))
            return 0;
        if (!out)
            return sizeof(DFONT);
        /* lfHeight < 0: the character height (the em); > 0: the cell
           (Courier's: the em too, no internal leading); 0: 10 points, 42
           dots (PR1 on 3.1: the default font) */
        size = lf->lfHeight < 0 ? -lf->lfHeight : lf->lfHeight ? lf->lfHeight : 42;
        mem_set(f, 0, sizeof *f);
        f->fi.dfType = DFONT_MAGIC;
        f->fi.dfPoints = (short)((long)size * 72 / RES);
        f->fi.dfVertRes = RES;
        f->fi.dfHorizRes = RES;
        f->fi.dfAscent = (short)((size * 62L + 50) / 100);  /* (PR1 on 3.1: 26 of 42, 31 of 50) */
        f->fi.dfInternalLeading = 0;
        f->fi.dfExternalLeading = 0;
        f->fi.dfItalic = lf->lfItalic ? 1 : 0;
        f->fi.dfUnderline = lf->lfUnderline ? 1 : 0;
        f->fi.dfStrikeOut = lf->lfStrikeOut ? 1 : 0;
        f->fi.dfWeight = 400;
        f->fi.dfCharSet = 0;
        /* lfWidth: the advance asked (PR1 on 3.1: ANSI_FIXED_FONT, 12 by 9,
           advances 9), the font scaled across to it */
        f->fi.dfPixWidth = lf->lfWidth > 0 ? lf->lfWidth
                                           : (short)((size * (long)COURIER_W + 500) / 1000);
        f->xsize = lf->lfWidth > 0 ? (short)((lf->lfWidth * 1000L + COURIER_W / 2) / COURIER_W) : size;
        f->fi.dfPixHeight = size;
        f->fi.dfPitchAndFamily = 0x3A;  /* FF_MODERN, device, vector, fixed (PR1 on 3.1) */
        f->fi.dfAvgWidth = f->fi.dfPixWidth;
        f->fi.dfMaxWidth = f->fi.dfPixWidth;
        f->fi.dfFirstChar = 32;
        f->fi.dfLastChar = 255;
        f->fi.dfDefaultChar = '.' - 32;
        f->fi.dfBreakChar = 0;
        f->fi.dfFace = (DWORD)((LPBYTE)f->face - (LPBYTE)f);
        f->size = size;
        for (i = 0; face_courier[i]; i++)
            f->face[i] = face_courier[i];
        if (xform) {
            LPTEXTXFORM x = (LPTEXTXFORM)xform;
            x->txfHeight = size;
            x->txfWidth = f->fi.dfPixWidth;
            x->txfWeight = 400;
            x->txfItalic = f->fi.dfItalic;
            x->txfUnderline = f->fi.dfUnderline;
            x->txfStrikeOut = f->fi.dfStrikeOut;
        }
        return sizeof(DFONT);
    }
    }
    return 0;
}

typedef WORD(__far __pascal *ENUMPROC)(LPVOID, LPVOID);
typedef WORD(__far __pascal *FONTPROC)(LPVOID, LPVOID, WORD, LPVOID);

/**
 * @brief Enumerates pens (a black one of each style) and brushes (black,
 *        white, the grays between) (DDK EnumObj).
 * @param dev   the PDEVICE
 * @param style OBJ_PEN or OBJ_BRUSH
 * @param cb    the callback
 * @param data  its data
 * @return the last answer (1 when it never said stop)
 */
WORD EXPORT EnumObj(LPVOID dev, WORD style, FARPROC cb, LPVOID data)
{
    WORD r = 1;
    int i;
    if (IS_BITMAP(dev))
        return dmEnumObj(dev, style, cb, data);
    if (style == OBJ_PEN) {
        LPEN pen;
        for (i = LS_SOLID; i <= LS_DASHDOTDOT; i++) {
            pen.lopnStyle = i;
            pen.lopnWidth.x = pen.lopnWidth.y = 0;
            pen.lopnColor = 0;
            if (!(r = ((ENUMPROC)cb)((LPVOID)&pen, data)))
                return 0;
        }
    } else if (style == OBJ_BRUSH) {
        LBRUSH b;
        for (i = 0; i <= 4; i++) {
            BYTE v = (BYTE)(i * 255 / 4);
            b.lbStyle = BS_SOLID;
            b.lbColor = RGB(v, v, v);
            b.lbHatch = 0;
            b.lbBkColor = 0;
            if (!(r = ((ENUMPROC)cb)((LPVOID)&b, data)))
                return 0;
        }
    }
    return r;
}

/**
 * @brief Enumerates the device fonts: Courier, at 10 and 12 points
 *        (DDK EnumDFonts; a scalable font, so any other size too).
 * @param dev  the PDEVICE
 * @param face a face to enumerate, or NULL for one of each face
 * @param cb   the callback (LOGFONT, TEXTMETRIC, type, data)
 * @param data its data
 * @return the last answer
 */
WORD EXPORT EnumDFonts(LPVOID dev, LPCSTR face, FARPROC cb, LPVOID data)
{
    LOGFONT lf;
    DFONT f;
    short tm[16];                       /* TEXTMETRIC: 31 bytes, rounded up */
    WORD r = 1;
    int k;
    if (face && lstrcmpi(face, face_courier))
        return 1;
    for (k = 0; k < 2; k++) {
        BYTE __far *t = (BYTE __far *)tm;
        mem_set(&lf, 0, sizeof lf);
        lf.lfHeight = (k ? 12 : 10) * RES / 72;
        lf.lfWeight = 400;
        lf.lfPitchAndFamily = 0x31;
        lstrcpy(lf.lfFaceName, face_courier);
        RealizeObject(dev, OBJ_FONT, &lf, &f, 0);
        mem_set(tm, 0, sizeof tm);
        /* TEXTMETRIC (SDK): tmHeight, tmAscent, tmDescent, tmInternalLeading,
           tmExternalLeading, tmAveCharWidth, tmMaxCharWidth, tmWeight;
           tmItalic, tmUnderlined, tmStruckOut, tmFirstChar, tmLastChar,
           tmDefaultChar, tmBreakChar, tmPitchAndFamily, tmCharSet;
           tmOverhang, tmDigitizedAspectX, tmDigitizedAspectY */
        tm[0] = f.fi.dfPixHeight;
        tm[1] = f.fi.dfAscent;
        tm[2] = f.fi.dfPixHeight - f.fi.dfAscent;
        tm[5] = f.fi.dfAvgWidth;
        tm[6] = f.fi.dfMaxWidth;
        tm[7] = 400;
        t[19] = 32;
        t[20] = 255;
        t[21] = '.';
        t[22] = ' ';
        t[23] = 0x3A;                   /* FF_MODERN, device, vector, fixed pitch (PR1) */
        t[24] = 0;
        *(short __far *)(t + 27) = RES;
        *(short __far *)(t + 29) = RES;
        lf.lfPitchAndFamily = 0x31;
        r = ((FONTPROC)cb)((LPVOID)&lf, (LPVOID)tm, 0x0002, data);   /* DEVICE_FONTTYPE */
        if (!r || !face)
            return r;
    }
    return r;
}

/**
 * @brief Attributes (DDK SetAttribute): none.
 * @return 0
 */
WORD EXPORT SetAttribute(LPVOID dev, WORD state, WORD index, WORD attr)
{
    (void)dev, (void)state, (void)index, (void)attr;
    return 0;
}
