/**
 * @file ps.h
 * @brief w16's PostScript printer driver (PSCRIPT.DRV, module PSCRIPT).
 *
 * A printer driver in the DDK's sense: GDI enables a device of it for each
 * printer DC (Enable with the device's name, its output and a DEVMODE),
 * draws through it (Output, BitBlt, ExtTextOut, StretchDIBits), and runs
 * the job through its Control escapes (STARTDOC, NEWFRAME, ENDDOC). What
 * it draws becomes PostScript (language level 1, DSC 3.0 comments), which
 * goes to GDI's spooler (OpenJob, WriteSpool, CloseJob: gdi/spool.c).
 *
 * Device coordinates are the page's pixels at RES dots an inch, from the
 * printable area's top left corner, y down; the page's prologue sets the
 * PostScript transform to match. GDI breaks every figure into polylines,
 * scan lines and pattern blits (gdi/draw.c), so those are what is drawn.
 * Text is either Courier, the printer's own font (a device font: GDI asks
 * RealizeObject first), or GDI's font (raster or TrueType rendered at the
 * printer's resolution), drawn as one image mask a glyph.
 *
 * The PDEVICE, physical pens, brushes and fonts are w16's design (GDI
 * treats them as opaque). Settings (paper, orientation, copies) are a
 * DEVMODE kept in WIN.INI's [<device>,<port>] section (devmode.c).
 */
#ifndef PS_H
#define PS_H

#include "ddk.h"

/** @name The device's geometry */
/** @{ */
#define RES 300                         /**< dots an inch */
#define MARGIN_X 72                     /**< unprintable edge left and right, dots */
#define MARGIN_Y 42                     /**< top and bottom: 3.1's PostScript
                                             driver's printable area (2406 by
                                             3216 dots on Letter) */
/** @} */

/** @name DEVMODE (SDK, Windows 3.1: 68 bytes) and its values */
/** @{ */
#pragma pack(push, 1)
typedef struct {
    char dmDeviceName[32];
    WORD dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra;
    DWORD dmFields;
    short dmOrientation, dmPaperSize, dmPaperLength, dmPaperWidth;
    short dmScale, dmCopies, dmDefaultSource, dmPrintQuality;
    short dmColor, dmDuplex, dmYResolution, dmTTOption;
} DEVMODE;
#pragma pack(pop)
typedef DEVMODE __far *LPDEVMODE;
#define DM_SPECVERSION 0x030A
#define DM_ORIENTATION 0x00000001L
#define DM_PAPERSIZE 0x00000002L
#define DM_COPIES 0x00000100L
#define DMORIENT_PORTRAIT 1
#define DMORIENT_LANDSCAPE 2
#define DMPAPER_LETTER 1
#define DMPAPER_LEGAL 5
#define DMPAPER_A4 9
/** ExtDeviceMode's modes */
#define DM_UPDATE 1
#define DM_COPY 2
#define DM_PROMPT 4
#define DM_MODIFY 8
/** @} */

/** A paper size: its DMPAPER value, name and size in points (1/72 inch). */
typedef struct {
    short id;
    const char *name;
    short w, h;
} PAPER;
extern const PAPER papers[];
#define NPAPERS 3
const PAPER *paper_of(short id);

#define NT3 8                           /**< Type 3 fonts a page keeps */

/**
 * @brief The PDEVICE: pdType nonzero (0 is a PBITMAP), the rest w16's.
 */
typedef struct {
    short pdType;                       /**< PDEV_TYPE */
    WORD magic;                         /**< PDEV_MAGIC */
    DEVMODE dm;                         /**< the settings it was enabled with */
    short width, height;                /**< the printable area, dots */
    char output[80];                    /**< the port or file */
    WORD hdc;                           /**< the DC (SETABORTPROC gives it) */
    short job;                          /**< the spool job, or 0 */
    BYTE indoc, inpage, aborted, spage;  /* (spage: a spooler's page is open) */
    short page;                         /**< pages begun */
    char title[64];                     /**< the document's (STARTDOC) */
    BYTE band;                          /**< NEXTBAND: the page's band given */
    /* the graphics state last set in the page's PostScript */
    BYTE clipped;                       /**< a clip rectangle is set (gsave'd) */
    RECT clip;
    DWORD color;                        /**< the current colour, or NOCOLOR */
    short font, fontx;                  /**< the current device font's size and width, or 0 */
    short dash;                         /**< the current dash style */
    /* GDI's fonts made Type 3 fonts on this page (/W16F0 ...): which
       font each is and which of its glyphs are defined (text.c) */
    struct {
        WORD sel, off;                  /**< its FONTINFO */
        short height;                   /**< dfPixHeight */
        WORD sum;                       /**< its widths' checksum */
        BYTE def[32];                   /**< a bit a character: defined */
    } t3[NT3];
    BYTE nt3, curt3;                    /**< the count; the current one + 1, or 0 */
    /* scan lines waiting to be drawn as one rectangle */
    BYTE pend;
    short px0, px1, py0, py1;
    DWORD pcolor;
    /* the output, buffered */
    WORD nbuf;
    char buf[2048];
} PDEV;
typedef PDEV __far *LPPDEV;
#define PDEV_TYPE 0x2000
#define PDEV_MAGIC 0x5350               /* 'PS' */
#define NOCOLOR 0xFFFFFFFFL

/** A physical pen. */
typedef struct {
    short style;                        /**< LS_* */
    DWORD color;                        /**< RGB */
} PPEN;
typedef PPEN __far *LPPPEN;

/** A physical brush. */
typedef struct {
    short style;                        /**< BS_* */
    short hatch;                        /**< HS_*, hatched */
    DWORD color;                        /**< RGB: solid, hatched's lines */
    BYTE pat[8];                        /**< a pattern's rows (1 = background) */
} PBRUSH;
typedef PBRUSH __far *LPPBRUSH;

/** A device font: FONTINFO, then w16's. */
typedef struct {
    FONTINFO fi;
    BYTE dfCharOffset[2];               /**< (the table GDI does not read) */
    short size;                         /**< the font's size, dots (its em) */
    short xsize;                        /**< its width's: the em scaled to lfWidth */
    char face[16];
} DFONT;
typedef DFONT __far *LPDFONT;
#define DFONT_MAGIC 0x80                /**< dfType: a device font, realized by the driver */
#define COURIER_W 600                   /**< Courier's every advance, 1/1000 em */

/** @name GDI's spooler (GDI.240-247: gdi/spool.c) */
/** @{ */
short __far __pascal OpenJob(LPSTR output, LPSTR title, WORD hdc);
short __far __pascal StartSpoolPage(short job);
short __far __pascal EndSpoolPage(short job);
short __far __pascal WriteSpool(short job, LPSTR data, short n);
short __far __pascal CloseJob(short job);
short __far __pascal DeleteJob(short job, short flags);
/** @} */

/** @name KERNEL and USER */
/** @{ */
int __far __pascal GetProfileString(LPCSTR app, LPCSTR key, LPCSTR def, LPSTR buf, int n);
BOOL __far __pascal WriteProfileString(LPCSTR app, LPCSTR key, LPCSTR value);
int __far __pascal GetProfileInt(LPCSTR app, LPCSTR key, int def);
int __far __pascal lstrlen(LPCSTR s);
LPSTR __far __pascal lstrcpy(LPSTR d, LPCSTR s);
LPSTR __far __pascal lstrcat(LPSTR d, LPCSTR s);
int __far __pascal lstrcmpi(LPCSTR a, LPCSTR b);
/** @} */

extern WORD hInst;
extern WORD ahincr;                     /**< __AHINCR (entry.asm) */

/* out.c: the PostScript written */
void out_bytes(LPPDEV p, LPCSTR s, WORD n);
void out_str(LPPDEV p, LPCSTR s);
void out_int(LPPDEV p, long v);
void out_hex(LPPDEV p, BYTE b);
void out_flush(LPPDEV p);
void out_page(LPPDEV p);
void out_pstr(LPPDEV p, LPCSTR s, int n);
void out_color(LPPDEV p, DWORD rgb);
void out_clip(LPPDEV p, LPRECT r);
void out_scan_flush(LPPDEV p);
void out_rect(LPPDEV p, int x0, int y0, int x1, int y1, DWORD rgb);
void doc_start(LPPDEV p);
void page_start(LPPDEV p);
void page_end(LPPDEV p);
void doc_end(LPPDEV p);

/* devmode.c */
void dm_default(LPDEVMODE dm, LPCSTR device);
void dm_read(LPDEVMODE dm, LPCSTR device, LPCSTR port);
void dm_write(LPDEVMODE dm, LPCSTR device, LPCSTR port);

/* util */
void mem_copy(void __far *d, const void __far *s, WORD n);
void mem_set(void __far *d, BYTE v, WORD n);

#endif
