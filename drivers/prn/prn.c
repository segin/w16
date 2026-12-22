/**
 * @file prn.c
 * @brief The common part of TTY.DRV and ESCP.DRV: Enable and Disable, the
 *        escapes that run a job, the buffered output, pens and brushes.
 *
 * A job: SETABORTPROC gives the DC (GDI passes its handle), STARTDOC opens
 * the spool job on the device's output and gets the page's memory, the
 * first drawing begins a page, NEWFRAME sends it (as often as copies are
 * wanted), ENDDOC closes the job, ABORTDOC deletes it.
 *
 * Pens, brushes and colours are the display driver's for a monochrome
 * bitmap (dmRealizeObject, dmColorInfo with the PBITMAP in the PDEVICE).
 */
#include "prn.h"

/** @name GDI's spooler (GDI.240-247: gdi/spool.c) */
/** @{ */
short __far __pascal OpenJob(LPSTR output, LPSTR title, WORD hdc);
short __far __pascal StartSpoolPage(short job);
short __far __pascal EndSpoolPage(short job);
short __far __pascal WriteSpool(short job, LPSTR data, short n);
short __far __pascal CloseJob(short job);
short __far __pascal DeleteJob(short job, short flags);
/** @} */

/** @name Escapes (SDK) */
/** @{ */
#define NEWFRAME 1
#define ABORTDOC 2
#define NEXTBAND 3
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
/** @} */
#define SP_ERROR (-1)
#define SP_APPABORT (-2)
#define SP_OUTOFMEMORY (-5)

/** @brief Copies n bytes. */
void mem_copy(void __far *d, const void __far *s, WORD n)
{
    BYTE __far *a = d;
    const BYTE __far *b = s;
    while (n--)
        *a++ = *b++;
}

/** @brief Fills n bytes with v. */
void mem_set(void __far *d, BYTE v, WORD n)
{
    BYTE __far *a = d;
    while (n--)
        *a++ = v;
}

/* ---- the output ---- */

/**
 * @brief Writes the buffered output into the job. The spooler takes it only
 * within a page of its own (StartSpoolPage), begun when there is none.
 */
void out_flush(LPPDEV p)
{
    if (p->nbuf && p->job > 0 && !p->aborted) {
        if (!p->spage) {
            if (StartSpoolPage(p->job) < 0)
                p->aborted = 1;
            else
                p->spage = 1;
        }
        if (!p->aborted && WriteSpool(p->job, p->buf, p->nbuf) < 0)
            p->aborted = 1;
    }
    p->nbuf = 0;
}

/** @brief Ends the spooler's page: Print Manager gets it. */
static void out_page(LPPDEV p)
{
    out_flush(p);
    if (p->spage && !p->aborted && EndSpoolPage(p->job) < 0)
        p->aborted = 1;
    p->spage = 0;
}

/** @brief Appends a byte to the output. */
void out_byte(LPPDEV p, BYTE b)
{
    if (p->nbuf >= sizeof p->buf)
        out_flush(p);
    p->buf[p->nbuf++] = (char)b;
}

/** @brief Appends n bytes to the output. */
void out_bytes(LPPDEV p, LPCSTR s, WORD n)
{
    while (n--)
        out_byte(p, (BYTE)*s++);
}

/* ---- Enable ---- */

/** @brief The GDIINFO of a device set up by drv_area. */
static void gdiinfo(GDIINFO __far *g, LPPDEV p)
{
    short rx = p->resx, ry = p->resy;
    mem_set(g, 0, sizeof *g);
    g->dpVersion = 0x030A;
    g->dpTechnology = 2;                /* DT_RASPRINTER */
    g->dpHorzSize = (short)((p->width * 254L + rx * 5) / (rx * 10));
    g->dpVertSize = (short)((p->height * 254L + ry * 5) / (ry * 10));
    g->dpHorzRes = p->width;
    g->dpVertRes = p->height;
    g->dpBitsPixel = 1;
    g->dpPlanes = 1;
    g->dpNumBrushes = -1;
    g->dpNumPens = 5;
    g->dpNumColors = 2;
    g->dpDEVICEsize = sizeof(PDEV);
    g->dpClip = 1;                      /* CP_RECTANGLE */
    g->dpAspectX = rx;
    g->dpAspectY = ry;
    {
        /* the hypotenuse, by halving */
        long a = (long)rx * rx + (long)ry * ry, v = rx + ry;
        int i;
        for (i = 0; i < 12; i++)
            v = (v + a / v) / 2;
        g->dpAspectXY = (short)v;
    }
    g->dpStyleLen = g->dpAspectXY / 7;
    g->dpMLoWin.x = g->dpMLoWin.y = 254;
    g->dpMHiWin.x = g->dpMHiWin.y = 2540;
    g->dpELoWin.x = g->dpELoWin.y = 100;
    g->dpEHiWin.x = g->dpEHiWin.y = 1000;
    g->dpTwpWin.x = g->dpTwpWin.y = 1440;
    g->dpMLoVpt.x = g->dpMHiVpt.x = g->dpELoVpt.x = g->dpEHiVpt.x = g->dpTwpVpt.x = rx;
    g->dpMLoVpt.y = g->dpMHiVpt.y = g->dpELoVpt.y = g->dpEHiVpt.y = g->dpTwpVpt.y = -ry;
    g->dpLogPixelsX = rx;
    g->dpLogPixelsY = ry;
    g->dpDCManage = 0x0001;             /* (a PDEVICE for each DC, as PSCRIPT.DRV's) */
    drv_info(g);
}

/**
 * @brief Enables a device (DDK Enable): style 1 copies the GDIINFO, else
 *        the PDEVICE is set up.
 * @param dev    the GDIINFO (style 1) or the PDEVICE to fill
 * @param style  bit 0: the GDIINFO
 * @param device the device's name
 * @param output the port or file
 * @param init   a DEVMODE, or NULL for WIN.INI's settings
 * @return the GDIINFO's size, or 1
 */
WORD EXPORT Enable(LPVOID dev, WORD style, LPCSTR device, LPCSTR output, LPVOID init)
{
    static PDEV __far tmp;
    LPPDEV p = style & 1 ? (LPPDEV)&tmp : (LPPDEV)dev;
    mem_set(p, 0, sizeof *p);
    p->pdType = PDEV_TYPE;
    p->magic = PDEV_MAGIC;
    dm_take(&p->dm, device, output, (LPDEVMODE)init);
    drv_area(&p->dm, device, p);
    p->bm.bmWidth = p->width;           /* (a monochrome bitmap, no bits yet) */
    p->bm.bmHeight = p->height;
    p->bm.bmWidthBytes = (p->width + 15) / 16 * 2;
    p->bm.bmPlanes = p->bm.bmBitsPixel = 1;
    if (style & 1) {
        gdiinfo((GDIINFO __far *)dev, p);
        return sizeof(GDIINFO);
    }
    if (output && lstrlen(output) < sizeof p->output)
        lstrcpy(p->output, output);
    return 1;
}

/** @brief Gives the page's memory back. */
static void page_free(LPPDEV p)
{
    if (p->hpage) {
        GlobalUnlock(p->hpage);
        GlobalFree(p->hpage);
    }
    p->hpage = 0;
    p->page = 0;
    p->bm.bmBits = 0;
}

/** @brief Disables a device: a job still open is deleted. @return 1 */
WORD EXPORT Disable(LPVOID dev)
{
    LPPDEV p = (LPPDEV)dev;
    if (p->pdType == PDEV_TYPE) {
        if (p->job > 0)
            DeleteJob(p->job, 0);
        p->job = 0;
        page_free(p);
    }
    return 1;
}

/* ---- the job ---- */

/**
 * @brief Begins the page if none is begun.
 * @return TRUE when drawing goes somewhere (a document is open)
 */
BOOL page_need(LPPDEV p)
{
    if (p->pdType != PDEV_TYPE || !p->indoc || p->aborted || !p->page)
        return FALSE;
    if (!p->inpage) {
        drv_clear(p);
        p->inpage = 1;
    }
    return TRUE;
}

/** @brief Sends the page, as many copies as wanted. */
static void page_end(LPPDEV p)
{
    short i;
    for (i = 0; i < p->dm.dmCopies && !p->aborted; i++)
        drv_print(p);
    out_page(p);
    p->inpage = 0;
}

/** @brief Ends the job: ENDDOC's or, abort, ABORTDOC's. */
static void job_end(LPPDEV p, BOOL abort)
{
    if (!p->indoc)
        return;
    if (!abort) {
        if (p->inpage)
            page_end(p);
        drv_doc(p, FALSE);
        out_page(p);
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
    page_free(p);
}

/** @brief STARTDOC. @return 1, or an SP_* error */
static short start_doc(LPPDEV p, LPCSTR title)
{
    short j;
    int i;
    if (p->indoc)
        return SP_ERROR;
    for (i = 0; title && i < sizeof p->title - 1 && title[i]; i++)
        p->title[i] = title[i];
    p->title[i] = 0;
    if (!drv_open(p)) {
        page_free(p);
        return SP_OUTOFMEMORY;
    }
    j = OpenJob(p->output, p->title, p->hdc);
    if (j <= 0) {
        page_free(p);
        return j ? j : SP_ERROR;
    }
    p->job = j;
    p->indoc = 1;
    p->aborted = p->inpage = p->band = p->spage = 0;
    p->nbuf = 0;
    drv_doc(p, TRUE);
    return 1;
}

/** @brief The paper's size in dots as drawn on. */
static void phys_size(LPPDEV p, LPPOINT pt)
{
    const PAPER *pp = paper_of(p->dm.dmPaperSize);
    BOOL land = p->dm.dmOrientation == DMORIENT_LANDSCAPE;
    pt->x = (short)((long)(land ? pp->h : pp->w) * p->resx / 72);
    pt->y = (short)((long)(land ? pp->w : pp->h) * p->resy / 72);
}

/**
 * @brief The escapes (DDK Control).
 * @param dev the PDEVICE
 * @param fn  the escape
 * @param in  its input
 * @param out its output
 * @return positive for success, 0 for one not supported, an SP_* error
 */
WORD EXPORT Control(LPVOID dev, WORD fn, LPVOID in, LPVOID out)
{
    LPPDEV p = (LPPDEV)dev;
    if (p->pdType != PDEV_TYPE)
        return 0;
    switch (fn) {
    case QUERYESCSUPPORT:
        if (!in)
            return 0;
        switch (*(WORD __far *)in) {
        case NEWFRAME: case ABORTDOC: case NEXTBAND: case FLUSHOUTPUT: case DRAFTMODE:
        case QUERYESCSUPPORT: case SETABORTPROC: case STARTDOC: case ENDDOC:
        case GETPHYSPAGESIZE: case GETPRINTINGOFFSET: case GETSCALINGFACTOR:
        case SETCOPYCOUNT: case PASSTHROUGH:
            return 1;
        }
        return 0;
    case SETABORTPROC:
        if (in)
            p->hdc = *(WORD __far *)in;
        return p->hdc ? p->hdc : 1;
    case STARTDOC:
        return (WORD)start_doc(p, (LPCSTR)in);
    case NEWFRAME:
        if (!p->indoc)
            return (WORD)SP_ERROR;
        page_need(p);                   /* (an empty page is a page) */
        if (p->inpage)
            page_end(p);
        if (p->aborted) {
            job_end(p, TRUE);
            return (WORD)SP_APPABORT;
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
    case FLUSHOUTPUT:                   /* what is drawn is dropped (SDK) */
        if (p->inpage)
            drv_clear(p);
        return 1;
    case DRAFTMODE:
    case GETSCALINGFACTOR:
        if (out && fn == GETSCALINGFACTOR)
            ((LPPOINT)out)->x = ((LPPOINT)out)->y = 0;
        return 1;
    case NEXTBAND: {
        /* one band, the whole page; then an empty one, which ends the page */
        LPRECT r = (LPRECT)out;
        if (!r || !p->indoc)
            return (WORD)SP_ERROR;
        r->left = r->top = r->right = r->bottom = 0;
        p->band = !p->band;
        if (!p->band)
            return Control(dev, NEWFRAME, 0, 0);
        r->right = p->width;
        r->bottom = p->height;
        return 1;
    }
    case GETPHYSPAGESIZE:
        if (!out)
            return 0;
        phys_size(p, (LPPOINT)out);
        return 1;
    case GETPRINTINGOFFSET: {
        /* the printable area in the middle across, from the top down */
        POINT pt;
        BOOL land = p->dm.dmOrientation == DMORIENT_LANDSCAPE;
        if (!out)
            return 0;
        phys_size(p, &pt);
        ((LPPOINT)out)->x = land ? 0 : (pt.x - p->width) / 2;
        ((LPPOINT)out)->y = land ? (pt.y - p->height) / 2 : 0;
        return 1;
    }
    case SETCOPYCOUNT:
        if (in && *(short __far *)in > 0)
            p->dm.dmCopies = *(short __far *)in;
        if (out)
            *(short __far *)out = p->dm.dmCopies;
        return 1;
    case PASSTHROUGH: {
        /* a count word, then the bytes, sent as they are at once */
        WORD n;
        if (!in || !p->indoc || p->aborted)
            return (WORD)SP_ERROR;
        n = *(WORD __far *)in;
        out_bytes(p, (LPCSTR)in + 2, n);
        return n;
    }
    }
    return 0;
}

/* ---- pens, brushes, colours ---- */

/** @brief A device's bitmap: its page's, or the memory bitmap itself. */
static LPVOID bitmap_of(LPVOID dev)
{
    return IS_BITMAP(dev) ? dev : (LPVOID)&((LPPDEV)dev)->bm;
}

/** @brief A colour's physical colour (DDK ColorInfo). */
DWORD EXPORT ColorInfo(LPVOID dev, DWORD c, DWORD __far *pc)
{
    return dmColorInfo(bitmap_of(dev), c, pc);
}

/** @brief Pens and brushes (DDK EnumObj). */
WORD EXPORT EnumObj(LPVOID dev, WORD style, FARPROC cb, LPVOID data)
{
    return dmEnumObj(bitmap_of(dev), style, cb, data);
}

/** @brief Attributes (DDK SetAttribute): none. */
WORD EXPORT SetAttribute(LPVOID dev, WORD state, WORD index, WORD attr)
{
    (void)dev, (void)state, (void)index, (void)attr;
    return 0;
}
