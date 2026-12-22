/**
 * @file prn.h
 * @brief What w16's plain printer drivers share (drivers/prn/prn.c,
 *        setup.c): TTY.DRV (drivers/tty: Generic / Text Only) and ESCP.DRV
 *        (drivers/escp: Epson ESC/P dot matrix printers).
 *
 * Both keep a page in memory and send it whole when it is done: TTY a
 * grid of characters, ESCP a monochrome bitmap. The common part has the
 * job (Control's escapes, GDI's spooler), the settings (a DEVMODE kept in
 * WIN.INI's [<device>,<port>] section), their dialog and
 * DeviceCapabilities; a driver gives the functions named drv_* and its own
 * drawing entries. PSCRIPT.DRV, which writes as it draws, is separate.
 *
 * Interfaces: the Windows 3.1 DDK (Device Driver Adaptation Guide) and
 * SDK, as drivers/ddk.h has them.
 */
#ifndef PRN_H
#define PRN_H

#include "ddk.h"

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
    WORD options;                       /**< dmDriverExtra: OPT_* */
} DEVMODE;
#pragma pack(pop)
typedef DEVMODE __far *LPDEVMODE;
#define DM_SPECVERSION 0x030A
#define DM_ORIENTATION 0x00000001L
#define DM_PAPERSIZE 0x00000002L
#define DM_COPIES 0x00000100L
#define DM_PRINTQUALITY 0x00000400L
#define DMORIENT_PORTRAIT 1
#define DMORIENT_LANDSCAPE 2
/** ExtDeviceMode's modes */
#define DM_UPDATE 1
#define DM_COPY 2
#define DM_PROMPT 4
#define DM_MODIFY 8
/** @} */

#define OPT_OEM 1                       /**< TTY: the DOS characters, not Windows' */
#define OPT_FORMFEED 2                  /**< a form feed ends a page */

/** A paper size: DMPAPER value, name, size in 1/72 inch. */
typedef struct {
    short id;
    const char *name;
    short w, h;
} PAPER;

/** A print quality: its name and dots an inch. */
typedef struct {
    const char *name;
    short x, y;
} QUALITY;

/** What a driver tells the common part of a device. */
typedef struct {
    const char *title;                  /**< the setup dialog's */
    const QUALITY *q;                   /**< its qualities, the default first */
    short nq;
    BOOL landscape;                     /**< it can turn the page */
    WORD options;                       /**< the OPT_* its dialog has */
} MODEL;

/** The PDEVICE: pdType nonzero (0 is a PBITMAP), the rest w16's. */
typedef struct {
    short pdType;                       /**< PDEV_TYPE */
    WORD magic;                         /**< PDEV_MAGIC */
    DEVMODE dm;                         /**< the settings it was enabled with */
    short width, height;                /**< the printable area as drawn on */
    short resx, resy;                   /**< dots an inch as drawn on */
    char output[80];                    /**< the port or file */
    WORD hdc;                           /**< the DC (SETABORTPROC gives it) */
    short job;                          /**< the spool job, or 0 */
    BYTE indoc, inpage, aborted, band;
    BYTE spage;                         /**< a page of the spooler's is open */
    char title[64];
    BYTE pins24;                        /**< ESCP: a 24-pin printer */
    WORD hpage;                         /**< the page's memory while a document is open */
    LPBYTE page;
    PBITMAP bm;                         /**< ESCP: the page as GDI's bitmap */
    WORD nbuf;
    char buf[1024];                     /**< the output, buffered */
} PDEV;
typedef PDEV __far *LPPDEV;
#define PDEV_TYPE 0x2000
#define PDEV_MAGIC 0x5250               /* 'PR' */

/** Whether a device is a memory bitmap (a PBITMAP: bmType 0). */
#define IS_BITMAP(d) (*(short __far *)(d) == 0)

/** @name What each driver has (tty.c, escp.c) */
/** @{ */
const MODEL *drv_model(LPCSTR device);
void drv_area(LPDEVMODE dm, LPCSTR device, LPPDEV p);
void drv_info(GDIINFO __far *g);
BOOL drv_open(LPPDEV p);                /* the page's memory; FALSE: none */
void drv_doc(LPPDEV p, BOOL start);     /* what a document begins and ends with */
void drv_clear(LPPDEV p);               /* an empty page */
void drv_print(LPPDEV p);               /* the page sent */
/** @} */

/** @name prn.c */
/** @{ */
void out_bytes(LPPDEV p, LPCSTR s, WORD n);
void out_byte(LPPDEV p, BYTE b);
void out_flush(LPPDEV p);
BOOL page_need(LPPDEV p);
void mem_copy(void __far *d, const void __far *s, WORD n);
void mem_set(void __far *d, BYTE v, WORD n);
extern WORD hInst;
extern WORD ahincr;
/** @} */

/** @name setup.c */
/** @{ */
const PAPER *paper_of(short id);
const QUALITY *quality_of(LPDEVMODE dm, const MODEL *m);
void dm_take(LPDEVMODE dm, LPCSTR device, LPCSTR port, LPDEVMODE init);
/** @} */

/** @name GDI's brute functions, for bitmaps (DDK: dmBitBlt...) */
/** @{ */
WORD __far __pascal dmBitBlt(LPVOID, short, short, LPVOID, short, short, short, short, DWORD, LPVOID,
                             LPDRAWMODE);
DWORD __far __pascal dmColorInfo(LPVOID, DWORD, DWORD __far *);
WORD __far __pascal dmEnumObj(LPVOID, WORD, FARPROC, LPVOID);
WORD __far __pascal dmOutput(LPVOID, WORD, WORD, LPPOINT, LPVOID, LPVOID, LPDRAWMODE, LPRECT);
DWORD __far __pascal dmPixel(LPVOID, short, short, DWORD, LPDRAWMODE);
DWORD __far __pascal dmRealizeObject(LPVOID, short, LPVOID, LPVOID, LPVOID);
DWORD __far __pascal dmExtTextOut(LPVOID, short, short, LPRECT, LPCSTR, short, LPFONTINFO, LPDRAWMODE,
                                  LPTEXTXFORM, LPSHORT, LPRECT, WORD);
WORD __far __pascal dmGetCharWidth(LPVOID, LPSHORT, WORD, WORD, LPFONTINFO, LPDRAWMODE, LPTEXTXFORM);
WORD __far __pascal dmScanLR(LPVOID, short, short, DWORD, WORD);
/** @} */

/** @name KERNEL */
/** @{ */
int __far __pascal GetProfileInt(LPCSTR app, LPCSTR key, int def);
BOOL __far __pascal WriteProfileString(LPCSTR app, LPCSTR key, LPCSTR value);
int __far __pascal lstrlen(LPCSTR s);
LPSTR __far __pascal lstrcpy(LPSTR d, LPCSTR s);
LPSTR __far __pascal lstrcat(LPSTR d, LPCSTR s);
int __far __pascal lstrcmpi(LPCSTR a, LPCSTR b);
WORD __far __pascal GlobalAlloc(WORD f, DWORD n);
LPVOID __far __pascal GlobalLock(WORD h);
BOOL __far __pascal GlobalUnlock(WORD h);
WORD __far __pascal GlobalFree(WORD h);
/** @} */

#endif
