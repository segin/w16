/**
 * @file ddk.h
 * @brief The GDI <-> device driver interface shared by w16's drivers
 *        (VGA.DRV, SVGA.DRV, PSCRIPT.DRV): types, structures and constants
 *        as the Windows 3.1 DDK documentation (Device Driver Adaptation
 *        Guide) and the SDK describe them, rewritten here.
 *
 * Drivers are built large model, SS != DS, every exported entry __loadds.
 */
#ifndef W16_DDK_H
#define W16_DDK_H

typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef unsigned long DWORD;
typedef short SHORT;
typedef long LONG;
typedef int BOOL;
typedef WORD HANDLE;
typedef DWORD COLORREF;
typedef void __far *LPVOID;
typedef char __far *LPSTR;
typedef const char __far *LPCSTR;
typedef BYTE __far *LPBYTE;
typedef WORD __far *LPWORD;
typedef short __far *LPSHORT;
typedef int (__far __pascal *FARPROC)();

#define NULL 0
#define TRUE 1
#define FALSE 0
#define FAR __far
#define NEAR __near
#define EXPORT __far __pascal __loadds

#define MAKELONG(lo, hi) (((DWORD)(WORD)(hi) << 16) | (WORD)(lo))
#define LOWORD(l) ((WORD)(DWORD)(l))
#define HIWORD(l) ((WORD)((DWORD)(l) >> 16))
#define SELECTOROF(p) ((WORD)((DWORD)(p) >> 16))
#define OFFSETOF(p) ((WORD)(DWORD)(p))
#define WF_ENHANCED 0x0020
#define MK_FP(s, o) ((void __far *)(((DWORD)(WORD)(s) << 16) | (WORD)(o)))
#define GetRValue(c) ((BYTE)(c))
#define GetGValue(c) ((BYTE)((WORD)(c) >> 8))
#define GetBValue(c) ((BYTE)((c) >> 16))
#define RGB(r, g, b) ((DWORD)(((BYTE)(r) | ((WORD)(g) << 8)) | (((DWORD)(BYTE)(b)) << 16)))

#pragma pack(push, 1)
typedef struct { short x, y; } POINT;
typedef POINT __far *LPPOINT;
typedef struct { short left, top, right, bottom; } RECT;
typedef RECT __far *LPRECT;

/* GDIINFO (DDK): what Enable(style 1) copies to GDI; 6Eh bytes */
typedef struct {
    short dpVersion, dpTechnology, dpHorzSize, dpVertSize, dpHorzRes, dpVertRes;
    short dpBitsPixel, dpPlanes, dpNumBrushes, dpNumPens, futureuse, dpNumFonts;
    short dpNumColors;
    WORD dpDEVICEsize, dpCurves, dpLines, dpPolygonals, dpText, dpClip, dpRaster;
    short dpAspectX, dpAspectY, dpAspectXY, dpStyleLen;
    POINT dpMLoWin, dpMLoVpt, dpMHiWin, dpMHiVpt, dpELoWin, dpELoVpt;
    POINT dpEHiWin, dpEHiVpt, dpTwpWin, dpTwpVpt;
    short dpLogPixelsX, dpLogPixelsY, dpDCManage, dpCaps1;
    long dpSpotSizeX, dpSpotSizeY;
    short dpPalColors, dpPalReserved, dpPalResolution;
} GDIINFO;

/* PBITMAP (DDK): a memory bitmap; GDI makes and owns these (bmType 0) */
typedef struct {
    short bmType, bmWidth, bmHeight, bmWidthBytes;
    BYTE bmPlanes, bmBitsPixel;
    LPVOID bmBits;
    DWORD bmWidthPlanes;
    LPVOID bmlpPDevice;
    short bmSegmentIndex, bmScanSegment, bmFillBytes, reserved1, reserved2;
} PBITMAP;
typedef PBITMAP __far *LPPBITMAP;

/* DRAWMODE (DDK) */
typedef struct {
    short Rop2, bkMode;
    DWORD bkColor, TextColor;           /* physical */
    short TBreakExtra, BreakExtra, BreakErr, BreakRem, BreakCount, CharExtra;
    COLORREF LbkColor, LTextColor;      /* logical */
} DRAWMODE;
typedef DRAWMODE __far *LPDRAWMODE;

/* TEXTXFORM (DDK) */
typedef struct {
    short txfHeight, txfWidth, txfEscapement, txfOrientation, txfWeight;
    char txfItalic, txfUnderline, txfStrikeOut, txfOutPrecision, txfClipPrecision;
    short txfAccelerator, txfOverhang;
} TEXTXFORM;
typedef TEXTXFORM __far *LPTEXTXFORM;

/* FONTINFO (DDK): a raster font's header from dfType on, as GDI hands it
   to the driver (Windows 3.x layout: GDI converts 2.x fonts, RC_BIGFONT) */
typedef struct {
    short dfType, dfPoints, dfVertRes, dfHorizRes, dfAscent;
    short dfInternalLeading, dfExternalLeading;
    char dfItalic, dfUnderline, dfStrikeOut;
    short dfWeight;
    BYTE dfCharSet;
    short dfPixWidth, dfPixHeight;
    BYTE dfPitchAndFamily;
    short dfAvgWidth, dfMaxWidth;
    BYTE dfFirstChar, dfLastChar, dfDefaultChar, dfBreakChar;
    short dfWidthBytes;
    DWORD dfDevice, dfFace;
    DWORD dfBitsPointer;
    DWORD dfBitsOffset;
    BYTE dfReserved;
    DWORD dfFlags;
    short dfAspace, dfBspace, dfCspace;
    DWORD dfColorPointer;
    DWORD dfReserved1[4];
    /* the character table follows: 3.x raster fonts 6 bytes an entry
       (width, 32-bit offset of the glyph from the font's start) */
} FONTINFO;
typedef FONTINFO __far *LPFONTINFO;
#define FONTINFO_OFFSET 0x42            /* dfType's offset in the font */

/* LBRUSH, LPEN (DDK) */
typedef struct { short lbStyle; DWORD lbColor; short lbHatch; DWORD lbBkColor; } LBRUSH;
typedef struct { short lopnStyle; POINT lopnWidth; DWORD lopnColor; } LPEN;

/* CURSORSHAPE (DDK) */
typedef struct {
    short csHotX, csHotY, csWidth, csHeight, csWidthBytes, csColor;
    BYTE csBits[1];
} CURSORSHAPE;
typedef CURSORSHAPE __far *LPCURSORSHAPE;

/* BITMAPINFOHEADER, RGBQUAD (SDK) */
typedef struct {
    DWORD biSize;
    LONG biWidth, biHeight;
    WORD biPlanes, biBitCount;
    DWORD biCompression, biSizeImage;
    LONG biXPelsPerMeter, biYPelsPerMeter;
    DWORD biClrUsed, biClrImportant;
} BITMAPINFOHEADER;
typedef BITMAPINFOHEADER __far *LPBITMAPINFOHEADER;
typedef struct { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; } RGBQUAD;
typedef struct { BYTE rgbtBlue, rgbtGreen, rgbtRed; } RGBTRIPLE;
#define BI_RGB 0
#define BI_RLE8 1
#define BI_RLE4 2

/* LOGFONT and TEXTMETRIC (SDK; EnumDFonts) */
typedef struct {
    short lfHeight, lfWidth, lfEscapement, lfOrientation, lfWeight;
    BYTE lfItalic, lfUnderline, lfStrikeOut, lfCharSet, lfOutPrecision;
    BYTE lfClipPrecision, lfQuality, lfPitchAndFamily;
    char lfFaceName[32];
} LOGFONT;
#pragma pack(pop)

/* object styles (RealizeObject, EnumObj; DDK) */
#define OBJ_PEN 1
#define OBJ_BRUSH 2
#define OBJ_FONT 3
#define OBJ_PBITMAP 5
#define BS_SOLID 0
#define BS_HOLLOW 1
#define BS_HATCHED 2
#define BS_PATTERN 3
#define LS_SOLID 0
#define LS_DASHED 1
#define LS_DOTTED 2
#define LS_DOTDASHED 3
#define LS_DASHDOTDOT 4
#define LS_NOLINE 5
#define LS_INSIDEFRAME 6

#define TRANSPARENT 1
#define OPAQUE 2

#define OS_ARC 3
#define OS_SCANLINES 4
#define OS_RECTANGLE 6
#define OS_ELLIPSE 7
#define OS_POLYLINE 18
#define OS_WINDPOLYGON 20
#define OS_ALTPOLYGON 22
#define OS_PIE 23
#define OS_CHORD 39
#define OS_CIRCLE 55
#define OS_ROUNDRECT 72
#define OS_BEGINNSCAN 80
#define OS_ENDNSCAN 81

#define ETO_OPAQUE 2
#define ETO_CLIPPED 4

#endif
