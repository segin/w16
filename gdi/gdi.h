/*
 * gdi.h - w16's GDI.EXE (ARCHITECTURE.md 11).
 *
 * Built large model, SS != DS (-zu): every exported function loads GDI's
 * own DS (__loadds), where its local heap holds the GDI objects; the
 * caller's stack is elsewhere, so pointers are far by default. Objects
 * are reached through their local handles (near).
 *
 * Sources: the Windows 3.1 SDK reference (API semantics), the Windows 3.1
 * DDK documentation, Device Driver Adaptation Guide (the GDI <-> driver
 * interface: GDIINFO, DRAWMODE, PBITMAP, FONTINFO, TEXTXFORM, the driver
 * functions), Schulman et al., Undocumented Windows (1992) ch. 8 (object
 * header and signatures, the undocumented exports; facts only, each one
 * confirmed by observation with GD1/GD2, tests/gdi), and black-box
 * observation of Windows 3.1 (the GD1/GD2 logs).
 */
#ifndef W16_GDI_H
#define W16_GDI_H

typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef unsigned long DWORD;
typedef short SHORT;
typedef long LONG;
typedef int BOOL;
typedef WORD HANDLE;
typedef WORD HDC, HPEN, HBRUSH, HFONT, HBITMAP, HRGN, HPALETTE, HGDIOBJ;
typedef WORD HGLOBAL, HLOCAL, HINSTANCE, HMODULE, HTASK, ATOM, HRSRC;
typedef DWORD COLORREF;
typedef void __far *LPVOID;
typedef char __far *LPSTR;
typedef const char __far *LPCSTR;
typedef int (__far __pascal *FARPROC)();

#define FALSE 0
#define TRUE 1
#define NULL 0
#define NEAR __near
#define FAR __far

/* exported API: far Pascal, loads GDI's DS */
#define GDIAPI __far __pascal __loadds
/* functions in other modules (KERNEL) */
#define WINAPI __far __pascal

#define LOWORD(l) ((WORD)(DWORD)(l))
#define HIWORD(l) ((WORD)((DWORD)(l) >> 16))
#define MAKELONG(lo, hi) ((DWORD)(((WORD)(lo)) | ((DWORD)((WORD)(hi))) << 16))
/* a far pointer from selector and offset (util.c; a cast of a long with a
   constant zero high word became DS:offset with OpenWatcom) */
/* a far pointer of its halves: no code at all, the registers renamed */
void __far *mk_fp(WORD sel, WORD off);
#pragma aux mk_fp = parm [dx] [ax] value [dx ax] modify exact [];
#define MAKELP(sel, off) mk_fp(sel, off)
#define MAKEINTRESOURCE(i) ((LPCSTR)MAKELP(0, i))
#define SELECTOROF(p) ((WORD)((DWORD)(p) >> 16))
#define OFFSETOF(p) ((WORD)(DWORD)(p))
#define RGB(r, g, b) ((COLORREF)(((BYTE)(r) | ((WORD)(g) << 8)) | (((DWORD)(BYTE)(b)) << 16)))

typedef struct { int x, y; } POINT;
typedef POINT __far *LPPOINT;
typedef struct { int left, top, right, bottom; } RECT;
typedef RECT __far *LPRECT;
typedef RECT NEAR *NPRECT;

/* ---- KERNEL (imports) ---- */
#define LMEM_FIXED 0x0000
#define LMEM_MOVEABLE 0x0002
#define LMEM_ZEROINIT 0x0040
#define GMEM_FIXED 0x0000
#define GMEM_MOVEABLE 0x0002
#define GMEM_ZEROINIT 0x0040
#define GMEM_DISCARDABLE 0x0100
#define GMEM_SHARE 0x2000
#define GMEM_DDESHARE 0x2000
HLOCAL WINAPI LocalAlloc(WORD, WORD);
HLOCAL WINAPI LocalReAlloc(HLOCAL, WORD, WORD);
HLOCAL WINAPI LocalFree(HLOCAL);
WORD WINAPI LocalSize(HLOCAL);
char NEAR * WINAPI LocalLock(HLOCAL);
BOOL WINAPI LocalUnlock(HLOCAL);
BOOL WINAPI LocalInit(WORD, WORD, WORD);
WORD WINAPI LocalCompact(WORD);
HGLOBAL WINAPI GlobalAlloc(WORD, DWORD);
HGLOBAL WINAPI GlobalReAlloc(HGLOBAL, DWORD, WORD);
HGLOBAL WINAPI GlobalFree(HGLOBAL);
LPVOID WINAPI GlobalLock(HGLOBAL);
BOOL WINAPI GlobalUnlock(HGLOBAL);
DWORD WINAPI GlobalSize(HGLOBAL);
DWORD WINAPI GlobalHandle(WORD);
WORD WINAPI GlobalFlags(HGLOBAL);
HMODULE WINAPI GetModuleHandle(LPCSTR);
HINSTANCE WINAPI LoadLibrary(LPCSTR);
void WINAPI FreeLibrary(HINSTANCE);
FARPROC WINAPI GetProcAddress(HINSTANCE, LPCSTR);
/* atm.asm: CreateDC's three far calls (LoadLibrary, GetProcAddress,
   FreeLibrary), never executed; GDI binds device drivers through their
   operands, which Adobe Type Manager replaces with its own procedures
   (ARCHITECTURE.md 11.13) */
extern BYTE __far gdi_bait[];
#pragma aux gdi_bait "_gdi_bait"
#define BAIT_OP(n)  (*(FARPROC __far *)(gdi_bait + 1 + 5 * (n)))
#define BAIT_LoadLibrary    ((HINSTANCE (WINAPI *)(LPCSTR))BAIT_OP(0))
#define BAIT_GetProcAddress ((FARPROC (WINAPI *)(HINSTANCE, LPCSTR))BAIT_OP(1))
#define BAIT_FreeLibrary    ((void (WINAPI *)(HINSTANCE))BAIT_OP(2))
HRSRC WINAPI FindResource(HINSTANCE, LPCSTR, LPCSTR);
HGLOBAL WINAPI LoadResource(HINSTANCE, HRSRC);
LPVOID WINAPI LockResource(HGLOBAL);
BOOL WINAPI FreeResource(HGLOBAL);
WORD WINAPI SizeofResource(HINSTANCE, HRSRC);
int WINAPI GetProfileString(LPCSTR, LPCSTR, LPCSTR, LPSTR, int);
int WINAPI GetPrivateProfileString(LPCSTR, LPCSTR, LPCSTR, LPSTR, int, LPCSTR);
WORD WINAPI GetProfileInt(LPCSTR, LPCSTR, int);
WORD WINAPI GetPrivateProfileInt(LPCSTR, LPCSTR, int, LPCSTR);
int WINAPI lstrlen(LPCSTR);
LPSTR WINAPI lstrcpy(LPSTR, LPCSTR);
LPSTR WINAPI lstrcat(LPSTR, LPCSTR);
HTASK WINAPI GetCurrentTask(void);
void WINAPI FatalExit(int);
WORD WINAPI GetExeVersion(void);
WORD WINAPI GetExpWinVer(HINSTANCE);
HINSTANCE WINAPI GetExePtr(HANDLE);
DWORD WINAPI GetWinFlags(void);
BOOL WINAPI IsBadReadPtr(const void __far *, WORD);
BOOL WINAPI IsBadWritePtr(void __far *, WORD);
WORD WINAPI AllocSelector(WORD);
WORD WINAPI FreeSelector(WORD);
WORD WINAPI SetErrorMode(WORD);
int WINAPI OpenFile(LPCSTR, void __far *, WORD);
int WINAPI _lclose(int);
WORD WINAPI _lread(int, void __far *, WORD);

/* ---- the display driver interface (DDK) ---- */

/* GDIINFO: DDK, Device Driver Adaptation Guide; 0x6E bytes (Enable with
   bit 0 of the style returned 6Eh on 3.1's VGA.DRV, GD1) */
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

/* DRAWMODE (DDK), passed to most output functions */
typedef struct {
    short Rop2, bkMode;
    DWORD bkColor, TextColor;          /* physical */
    short TBreakExtra, BreakExtra, BreakErr, BreakRem, BreakCount, CharExtra;
    COLORREF LbkColor, LTextColor;     /* logical */
} DRAWMODE;

/* PBITMAP (DDK): a memory bitmap as the driver sees it */
typedef struct {
    short bmType, bmWidth, bmHeight, bmWidthBytes;
    BYTE bmPlanes, bmBitsPixel;
    LPVOID bmBits;
    DWORD bmWidthPlanes;
    LPVOID bmlpPDevice;
    short bmSegmentIndex, bmScanSegment, bmFillBytes, reserved1, reserved2;
} PBITMAP;
typedef PBITMAP __far *LPPBITMAP;

/* TEXTXFORM (DDK) */
typedef struct {
    short txfHeight, txfWidth, txfEscapement, txfOrientation, txfWeight;
    char txfItalic, txfUnderline, txfStrikeOut, txfOutPrecision, txfClipPrecision;
    short txfAccelerator, txfOverhang;
} TEXTXFORM;

/* txfAccelerator: what is simulated (the dpText bits' values) */
#define TXF_BOLD 0x0200
#define TXF_ITALIC 0x0400
#define TXF_UNDERLINE 0x0800
#define TXF_STRIKEOUT 0x1000

/* FONTINFO (DDK) = a .FNT file from dfType on */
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
    LPVOID dfBitsPointer;
    DWORD dfBitsOffset;
    BYTE dfReserved;
} FONTINFO;
#pragma pack(push, 1)
typedef struct { short dfType, dfPoints, dfVertRes, dfHorizRes, dfAscent;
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
    LPVOID dfBitsPointer;
    DWORD dfBitsOffset;
    BYTE dfReserved;
} FONTINFOP;
#pragma pack(pop)
typedef FONTINFOP __far *LPFONTINFO;

/* dfType, dfPitchAndFamily (TEXTMETRIC's too) */
#define PF_VECTOR 1
#define PF_BITS_IS_ADDRESS 4
#define TMPF_VARIABLE 1                 /* (named TMPF_FIXED_PITCH: set for a variable one) */
#define TMPF_VECTOR 2
#define TMPF_TRUETYPE 4
#define FF_ROMAN 0x10
#define FF_DECORATIVE 0x50
#define FF_SCRIPT 0x40
#define FF_MODERN 0x30
#define FF_SWISS 0x20

/* the start of a .FNT file, before its FONTINFO */
typedef struct {
    WORD dfVersion;
    DWORD dfSize;
    char dfCopyright[60];
} FNTHEAD;

/* a character's bitmap: 2.x and 3.x */
typedef struct { WORD width, off; } GLYPH2;
typedef struct { WORD width; DWORD off; } GLYPH3;

/* a .FNT file: the header's two versions, each with its characters after it */
typedef struct { FNTHEAD head; FONTINFOP fi; GLYPH2 glyph[1]; } FNT2;
typedef struct {
    FNTHEAD head;
    FONTINFOP fi;
    DWORD dfFlags;
    BYTE rest[26];
    GLYPH3 glyph[1];
} FNT3;
typedef FNT2 __far *LPFNT2;
typedef FNT3 __far *LPFNT3;
#define FNT2_HEAD 0x76                  /* bytes before the characters */
#define FNT3_HEAD 0x94
#define DFF_FIXED 1
#define DFF_PROPORTIONAL 2
/** The .FNT file a FONTINFO is in. */
#define FNT_OF(fi) ((LPFNT3)((BYTE __far *)(fi) - sizeof(FNTHEAD)))
typedef char fnt_size_check[sizeof(FNT2) == FNT2_HEAD + 4 && sizeof(FNT3) == FNT3_HEAD + 6 ? 1 : -1];

/* a FONTDIR resource's entry: the font's resource number, its header up to
   dfReserved, then the device's name and the face, each with a zero */
typedef struct { WORD ordinal; FNTHEAD head; FONTINFOP fi; } DIRENT;
typedef DIRENT __far *LPDIRENT;
#define DIR_HEADER 0x71                 /* the header's bytes there */
#define DIR_FI (DIR_HEADER - sizeof(FNTHEAD))   /* ... of its FONTINFO */

/* the driver's entry points, by ordinal (DDK; VGA.DRV's export table) */
enum {
    DRV_BITBLT = 1, DRV_COLORINFO = 2, DRV_CONTROL = 3, DRV_DISABLE = 4, DRV_ENABLE = 5,
    DRV_ENUMDFONTS = 6, DRV_ENUMOBJ = 7, DRV_OUTPUT = 8, DRV_PIXEL = 9,
    DRV_REALIZEOBJECT = 10, DRV_STRBLT = 11, DRV_SCANLR = 12, DRV_DEVICEMODE = 13,
    DRV_EXTTEXTOUT = 14, DRV_GETCHARWIDTH = 15, DRV_DEVICEBITMAP = 16, DRV_FASTBORDER = 17,
    DRV_SETATTRIBUTE = 18, DRV_DEVICEBITMAPBITS = 19, DRV_CREATEBITMAP = 20,
    DRV_SETDIBITSTODEVICE = 21, DRV_SETPALETTE = 22, DRV_GETPALETTE = 23,
    DRV_SETPALTRANS = 24, DRV_GETPALTRANS = 25, DRV_UPDATECOLORS = 26,
    DRV_STRETCHBLT = 27, DRV_STRETCHDIBITS = 28, DRV_SELECTBITMAP = 29,
    DRV_BITMAPBITS = 30, DRV_NENTRIES = 31
};

typedef WORD (__far __pascal *DRVBITBLT)(LPVOID, WORD, WORD, LPVOID, WORD, WORD, WORD, WORD,
                                         DWORD, LPVOID, DRAWMODE __far *);
typedef DWORD (__far __pascal *DRVCOLORINFO)(LPVOID, DWORD, DWORD __far *);
typedef WORD (__far __pascal *DRVCONTROL)(LPVOID, WORD, LPVOID, LPVOID);
typedef WORD (__far __pascal *DRVDISABLE)(LPVOID);
typedef WORD (__far __pascal *DRVENABLE)(LPVOID, WORD, LPCSTR, LPCSTR, LPVOID);
typedef WORD (__far __pascal *DRVOUTPUT)(LPVOID, WORD, WORD, LPPOINT, LPVOID, LPVOID,
                                         DRAWMODE __far *, LPRECT);
typedef DWORD (__far __pascal *DRVPIXEL)(LPVOID, WORD, WORD, DWORD, DRAWMODE __far *);
typedef DWORD (__far __pascal *DRVREALIZE)(LPVOID, WORD, LPVOID, LPVOID, LPVOID);
typedef WORD (__far __pascal *DRVSCANLR)(LPVOID, WORD, WORD, DWORD, WORD);
typedef DWORD (__far __pascal *DRVEXTTEXTOUT)(LPVOID, WORD, WORD, LPRECT, LPCSTR, int,
                                              LPFONTINFO, DRAWMODE __far *, TEXTXFORM __far *,
                                              short __far *, LPRECT, WORD);
typedef WORD (__far __pascal *DRVGETCHARWIDTH)(LPVOID, short __far *, WORD, WORD, LPFONTINFO,
                                               DRAWMODE __far *, TEXTXFORM __far *);
typedef WORD (__far __pascal *DRVFASTBORDER)(LPRECT, WORD, WORD, DWORD, LPVOID, LPVOID,
                                             DRAWMODE __far *, LPRECT);
typedef WORD (__far __pascal *DRVDEVBMBITS)(LPVOID, WORD, WORD, WORD, LPVOID, LPVOID,
                                            DRAWMODE __far *, LPVOID);
typedef WORD (__far __pascal *DRVSETDIBTODEV)(LPVOID, WORD, WORD, WORD, WORD, LPRECT,
                                              DRAWMODE __far *, LPVOID, LPVOID, LPVOID);
typedef WORD (__far __pascal *DRVENUMOBJ)(LPVOID, WORD, FARPROC, LPVOID);
/* entry.asm: a program's callback with its own DS; the words as they are pushed. Never call one directly. */
extern DWORD __cdecl __far call_program(FARPROC f, WORD n, const WORD __far *w);
/* what a driver's own list calls: the program's callback behind GDI's */
struct program_enum { FARPROC proc; LPVOID data; };
typedef WORD (__far __pascal *DRVENUMDFONTS)(LPVOID, LPCSTR, FARPROC, LPVOID);

/* RealizeObject styles (DDK) */
#define OBJ_PEN 1
#define OBJ_BRUSH 2
#define OBJ_FONT 3
#define OBJ_PBITMAP 5

/* Output styles (DDK) */
#define OS_ARC 3
#define OS_SCANLINES 4
#define OS_RECTANGLE 6
#define OS_ELLIPSE 7
#define OS_POLYLINE 18
#define OS_ALTPOLYGON 22
#define OS_WINDPOLYGON 20
#define OS_PIE 23
#define OS_CHORD 39
#define OS_CIRCLE 55
#define OS_ROUNDRECT 72
#define OS_BEGINNSCAN 80
#define OS_ENDNSCAN 81

typedef DWORD XP;                       /* a block in GDI's own heaps (below) */

/* a device GDI drives: the display, or a printer driver */
typedef struct DEVICE {
    struct DEVICE NEAR *next;
    HINSTANCE hDriver;
    WORD refs;
    char name[16];                      /* module name, e.g. DISPLAY */
    FARPROC fn[DRV_NENTRIES];
    GDIINFO info;
    HGLOBAL hPDevice;
    LPVOID lpPDevice;
    WORD pbrushSize, ppenSize;          /* sizes RealizeObject asked for */
    BYTE printer;                       /* a printer's (dev_open_printer) */
    XP xDevice, xOutput;                /* ... its device's name and its output, or 0 */
} DEVICE;
typedef DEVICE NEAR *NPDEVICE;

/* ---- GDI's own heaps (heap.c; ARCHITECTURE.md 11.7) ----

   Data programs never reach through a handle (region rectangles,
   realized pens and brushes, the font table, saved DC states, palette
   entries, temporary buffers; with ExtendedGdiHeap, object bodies) is kept
   in local heaps of GDI's own, each in a moveable global segment (GMEM_SHARE,
   owned by GDI) that grows to at most FFF0h bytes, as many segments as are
   needed. A block there is an XP: the heap's number (1..) in the high word
   and the block's offset (LMEM_FIXED: the handle is the address) in the
   low word. xptr() makes the far pointer from the heap's selector, which
   is taken again (GlobalHandle) after every allocation in that heap. A
   fixed block never moves within its heap and a heap's segment keeps its
   selector while it stays under 64K, but a far pointer is still not kept
   across a call that can allocate in GDI's heaps or call out (driver
   calls that may call GDI, DC hooks, enumeration callbacks): it is made
   again from its handle afterwards. Nothing here is used at interrupt
   time. */
void xheap_init(void);
XP xalloc(WORD size);                   /* zeroed; 0: no room */
XP xrealloc(XP p, WORD size);           /* the block, perhaps elsewhere; 0: no room (p kept) */
void xfree(XP p);
WORD xsize(XP p);
void __far *xptr(XP p);
DWORD xheap_stats(void);                /* heaps (high word), KB in use (low) */
/* entry.asm: KERNEL's Local* on the heap in segment sel (DS switched) */
WORD __far __cdecl lh_alloc(WORD sel, WORD flags, WORD size);
WORD __far __cdecl lh_realloc(WORD sel, WORD h, WORD size, WORD flags);
WORD __far __cdecl lh_free(WORD sel, WORD h);
WORD __far __cdecl lh_size(WORD sel, WORD h);

/* [w16] ExtendedGdiHeap=1 in SYSTEM.INI (read at GDI's start-up; default
   0): each object's block in GDI's DGROUP is only a 4-byte stub, fixed
   (the handle is its address): an index into GDI's object table, then the
   signature at offset 2, where TOOLHELP and IsGDIObject read it. The
   object itself (header and body) is in GDI's own heaps, its header's
   wMetaList naming the stub (a handle is valid when its block, its
   table entry and the body agree). Handles stay
   offsets of blocks in GDI's DGROUP, but are no longer moveable-block
   handles (3.1's are, 4 apart), and programs that read GDI's objects
   through their handles directly (a DC's fields, a pen's LOGPEN after the
   header, the header's hNext or sequence count) see the stub and can
   break. Off: the objects are complete in DGROUP, as 3.1's. */
extern WORD gdi_extended;

/* ---- GDI objects ---- */

#pragma pack(push, 1)

/* object header (Schulman ch. 8; 3.1 retail): hNext, signature, a
   sequence count, a metafile list; 0Ah bytes */
typedef struct {
    HANDLE hNext;
    WORD wMagic;
    DWORD dwCount;
    WORD wMetaList;
} OBJHDR;
typedef OBJHDR __far *LPOBJHDR;

/* ExtendedGdiHeap's block in DGROUP, fixed (the handle is its address):
   the object's entry in GDI's object table (object.c), whose XP is the
   body (the whole object, header included), then the signature */
typedef struct {
    WORD idx;
    WORD wMagic;
} OBJSTUB;

/* signatures, 3.1 (Schulman ch. 8): 'GO' + type - 1; flag 2000h = private
   (MakeObjectPrivate), 8000h = selected (UNVERIFIED) */
#define MAGIC_BASE 0x4F46
#define PEN_MAGIC 0x4F47
#define BRUSH_MAGIC 0x4F48
#define FONT_MAGIC 0x4F49
#define PAL_MAGIC 0x4F4A
#define BITMAP_MAGIC 0x4F4B
#define RGN_MAGIC 0x4F4C
#define DC_MAGIC 0x4F4D
#define DISDC_MAGIC 0x4F4E
#define METADC_MAGIC 0x4F4F
#define META_MAGIC 0x4F50
#define METAFILEDC_MAGIC 0x4F51
#define MAGIC_MASK 0x5FFF
#define OBJ_PRIVATE 0x2000

typedef struct { WORD lopnStyle; POINT lopnWidth; COLORREF lopnColor; } LOGPEN;
typedef struct { WORD lbStyle; COLORREF lbColor; short lbHatch; } LOGBRUSH;
#define LF_FACESIZE 32
typedef struct {
    short lfHeight, lfWidth, lfEscapement, lfOrientation, lfWeight;
    BYTE lfItalic, lfUnderline, lfStrikeOut, lfCharSet, lfOutPrecision;
    BYTE lfClipPrecision, lfQuality, lfPitchAndFamily;
    char lfFaceName[LF_FACESIZE];
} LOGFONT;
#define LF_FIXEDPART 18                 /* LOGFONT before the face name */
typedef struct {
    short bmType, bmWidth, bmHeight, bmWidthBytes;
    BYTE bmPlanes, bmBitsPixel;
    LPVOID bmBits;
} BITMAP;
typedef struct { BYTE peRed, peGreen, peBlue, peFlags; } PALETTEENTRY;
typedef struct {
    short tmHeight, tmAscent, tmDescent, tmInternalLeading, tmExternalLeading;
    short tmAveCharWidth, tmMaxCharWidth, tmWeight;
    BYTE tmItalic, tmUnderlined, tmStruckOut, tmFirstChar, tmLastChar;
    BYTE tmDefaultChar, tmBreakChar, tmPitchAndFamily, tmCharSet;
    short tmOverhang, tmDigitizedAspectX, tmDigitizedAspectY;
} TEXTMETRIC;

/* The objects as Schulman ch. 8 gives 3.1's: the header, then the
   documented logical structure. 3.1's blocks as TOOLHELP showed them
   (GD4): pen 1Ah, brush 1Ah, font 2Ah (3Eh with a 31-character face),
   palette 1Ah (its entries elsewhere), bitmap 2Ah, rectangle region 2Ah,
   DC CEh. */
typedef struct {                        /* 14h */
    OBJHDR hdr;
    LOGPEN lp;
} PENOBJ;
typedef PENOBJ __far *LPPENOBJ;

typedef struct {                        /* 16h */
    OBJHDR hdr;
    LOGBRUSH lb;                        /* BS_PATTERN: lbHatch = the program's bitmap (GD4) */
    HGLOBAL hPatBits;                   /* Schulman's crHatchBk: w16 keeps a BS_PATTERN */
                                        /* brush's copy of the bits here (PBITMAP + bits) */
    WORD wOrgLock;                      /* w16: BRUSH_ORGLOCK | BRUSH_ORGMEM | the origin
                                           (x & 7, (y & 7) << 3) of its first realization,
                                           kept until UnrealizeObject (GD15) */
} BRUSHOBJ;
typedef BRUSHOBJ __far *LPBRUSHOBJ;
#define BRUSH_ORGLOCK 0x8000
#define BRUSH_ORGMEM 0x4000                /* locked by a memory DC */

/* the header, then the LOGFONT up to its face name's end, at least 0Eh
   bytes of it (GD4: 3.1's block was 2Ah for no face and for "MS Sans
   Serif", 3Eh for 31 characters); GetObject gives the whole LOGFONT */
typedef struct {
    OBJHDR hdr;
    LOGFONT lf;
} FONTOBJ;
typedef FONTOBJ __far *LPFONTOBJ;
#define FONT_MINFACE 14

typedef struct {                        /* 1Ah */
    OBJHDR hdr;
    HGLOBAL hBits;                      /* 0Ah hmemBitmap: PBITMAP header (+ bits) */
    WORD bSelected;                     /* 0Ch */
    HDC hdcSel;                         /* 0Eh the DC it is selected into */
    HGLOBAL hHuge;                      /* the bits, when over 64K */
    WORD sel;                           /* hBits' selector */
    WORD flags;
    WORD sizeX, sizeY;                  /* SetBitmapDimension */
} BITMAPOBJ;
typedef BITMAPOBJ __far *LPBITMAPOBJ;
#define BMF_STOCK 1
#define BMF_DISCARDABLE 2

typedef struct {                        /* 12h */
    OBJHDR hdr;
    WORD palVersion;                    /* 0Ah: LOGPALETTE's (Schulman ch. 8), 300h */
    WORD nEntries;                      /* 0Ch palNumEntries */
    XP xEntries;                        /* palPalEntry: in GDI's heaps, not here */
    XP xXlat;                           /* w16, a palette device: the system index of each entry (pal.c) */
} PALOBJ;
typedef PALOBJ __far *LPPALOBJ;

/* regions: y-x banded rectangles (no overlap; within a band the same top
   and bottom, sorted by left; bands sorted by top). The object is the
   header and the XP of the rectangles, which are in GDI's heaps. */
typedef struct {                        /* 0Eh */
    OBJHDR hdr;
    XP xData;
} RGNOBJ;
typedef RGNOBJ __far *LPRGNOBJ;
typedef struct {
    WORD n;                             /* rectangles */
    WORD cap;
    RECT box;
    RECT r[1];
} RGNDATA;
typedef RGNDATA __far *LPRGN;
#define RGNDATA_SIZE(n) (sizeof(RGNDATA) + ((n) ? (n) - 1 : 0) * sizeof(RECT))

/* the device context: CEh bytes, every field Schulman ch. 8 names for 3.1
   retail at its offset; w16 keeps its own state in the fields whose use
   there is not known (marked "w16") */
typedef struct DC {
    OBJHDR hdr;                         /* 00 hNext: the SaveDC stack's top is xSaved */
    WORD flags;                         /* 0A byFlags, byFlags2 (w16: DCF_*) */
    HANDLE hMetaFile;                   /* 0C (a banding DC: the page's metafile DC) */
    HRGN hClipRgn;                      /* 0E hrgnClip (screen coordinates, as 3.1: GD8) */
    HDC hLink;                          /* 10 hPDevice (w16: next DC in GDI's list) */
    HPEN hPen;                          /* 12 hLPen */
    HBRUSH hBrush;                      /* 14 hLBrush */
    HFONT hFont;                        /* 16 hLFont */
    HBITMAP hBitmap;                    /* 18 */
    HPALETTE hPal;                      /* 1A dchPal */
    struct DEVICE NEAR *dev;            /* 1C hLDevice (the driver's entry points) */
    HRGN hRao;                          /* 1E hRaoClip: vis & clip, screen coordinates */
    WORD raoValid;                      /* 20 hPDeviceBlock (w16) */
    HPEN hPPenOf;                       /* 22 hPPen (w16: the pen xPPen is of) */
    HBRUSH hPBrushOf;                   /* 24 hPBrush (w16) */
    HFONT hFontOf;                      /* 26 hPFontTrans (w16) */
    WORD hookFlags;                     /* 28 hPFont (w16) */
    LPVOID lpPDevice;                   /* 2A PDEVICE, or the selected PBITMAP */
    XP xPPen;                           /* 2E pLDevice, pRaoClip (w16: realized pen) */
    XP xPBrush;                         /* 32 pPDeviceBlock, pPPen (w16) */
    XP xFont;                           /* 36 pPBrush, pPFontTrans (w16: FONTENT) */
    LPVOID lpPDevOfBrush;               /* 3A lpPFont (w16) */
    WORD boundsFlags;                   /* 3E nPFTIndex (w16) */
    LPVOID lpPDevOfFont;                /* 40 Transform (w16) */
    DRAWMODE dm;                        /* 44 */
    POINT cur;                          /* 64 LCursPos */
    POINT wndOrg, wndExt, vpOrg, vpExt; /* 68 6C 70 74 */
    XP xSaved;                          /* 78 UserVptOrg (w16: SaveDC stack, GDI's heaps) */
    WORD mapMode;                       /* 7C */
    short charExtra;                    /* 7E wXFormFlags (w16: logical extra) */
    WORD relAbs, polyFill, stretchMode; /* 80 82 84 */
    BYTE planes, bitsPixel;             /* 86 */
    XP xPage;                           /* 88 wPenWidth, wPenHeight (w16: a banding DC's state
                                           at the page's start, print.c) */
    WORD textAlign;                     /* 8C */
    DWORD mapperFlags;                  /* 8E */
    POINT brushOrg;                     /* 92 */
    HTASK owner;                        /* 96 wFontAspectX (w16) */
    short fontHt, fontWd;               /* 98 wFontAspectY, hFontWeights (w16: the realized font's device lfHeight, lfWidth) */
    WORD saveLevel;                     /* 9C wDCSaveLevel */
    WORD w9E;                           /* 9E wcDCLocks */
    HRGN hVisRgn;                       /* A0 screen coordinates (USER's) */
    POINT dcOrg;                        /* A2 SetDCOrg (screen) */
    FARPROC lpfnPrint;                  /* A6 the abort procedure (SETABORTPROC; spool.c) */
    BYTE wAA[10];                       /* AA atoms, PostScale */
    RECT bounds;                        /* B4 rectBounds */
    RECT appBounds;                     /* BC rectLVB (w16: what a program's GetBoundsRect sees) */
    FARPROC hook;                       /* C4 lpfnNotify */
    DWORD hookData;                     /* C8 lpHookData */
    WORD wDCGlobFlags;                  /* CC */
} DC;                                   /* CE */
typedef DC __far *LPDC;
#define DCF_DISPLAY 0x0001
#define DCF_MEMORY 0x0002
#define DCF_IC 0x0004
#define DCF_PRINTER 0x0008              /* a printer's (dev_open_printer) */
#define DCF_STATE 0x0010                /* GetDCState copy */
#define DCF_PALBK 0x0020                /* the palette realizes in the background (pal.c) */
#define DCF_BANDING 0x0040              /* a driver with RC_BANDING: a page goes into hMetaFile (print.c) */
#define DCF_MANBAND 0x0080              /* the program asks for the bands itself (NEXTBAND) */
#define DCF_INPAGE 0x0100               /* between StartPage and EndPage */
typedef char dc_size_check[sizeof(DC) == 0xCE ? 1 : -1];   /* Schulman: CEh */

/* a saved state (SaveDC), in GDI's heaps */
typedef struct {
    DC dc;                              /* xSaved: the next one down */
    XP xClip;                           /* the clip region's rectangles (RGNDATA), 0: none */
} SAVEDDC;

/* a realized pen or brush is the driver's block as it asked for it */

#pragma pack(pop)

/* deref a moveable local handle in DGROUP: the handle table entry's first
   word is the block's address (KERNEL local heap; Pietrek ch. 2) */
#define DEREF(h) ((void NEAR *)*(WORD NEAR *)(h))

/* the stock objects' numbers */
#define WHITE_BRUSH 0
#define LTGRAY_BRUSH 1
#define GRAY_BRUSH 2
#define DKGRAY_BRUSH 3
#define BLACK_BRUSH 4
#define NULL_BRUSH 5
#define WHITE_PEN 6
#define BLACK_PEN 7
#define NULL_PEN 8
#define OEM_FIXED_FONT 10
#define ANSI_FIXED_FONT 11
#define ANSI_VAR_FONT 12
#define SYSTEM_FONT 13
#define DEVICE_DEFAULT_FONT 14
#define DEFAULT_PALETTE 15
#define SYSTEM_FIXED_FONT 16
#define NSTOCK 20

/* brush and pen styles */
#define BS_SOLID 0
#define BS_HOLLOW 1
#define BS_HATCHED 2
#define BS_PATTERN 3
#define BS_DIBPATTERN 5
#define PS_SOLID 0
#define PS_NULL 5
#define PS_INSIDEFRAME 6

/* a DC's modes */
#define MM_TEXT 1
#define OPAQUE 2
#define R2_COPYPEN 13
#define BLACKONWHITE 1

/* GDIINFO's dpRaster */
#define RC_BITBLT 0x0001
#define RC_BANDING 0x0002
#define RC_PALETTE 0x0100
#define RC_DIBTODEV 0x0200
#define RC_STRETCHDIB 0x2000

/* object.c */
HANDLE obj_alloc(WORD magic, WORD size);
void __far *obj_get(HANDLE h, WORD magic);  /* the whole object, or 0 */
WORD obj_magic(HANDLE h);               /* the signature with its flags, 0: none */
void obj_set_magic(HANDLE h, WORD m);
int obj_type(HANDLE h);
void obj_free(HANDLE h);
WORD GDIAPI GetPaletteEntries(HPALETTE, WORD, WORD, PALETTEENTRY __far *);   /* pal.c */
WORD GDIAPI GetNearestPaletteIndex(HPALETTE, COLORREF);
HPALETTE GDIAPI GDISelectPalette(HDC, HPALETTE, BOOL);
void __far *obj_sel(HANDLE h, WORD magic);  /* obj_get, also one deleted while a DC has it */
void obj_reap(HANDLE h);                /* ... which goes when no DC has it any more */
extern HANDLE stock[NSTOCK];
extern DWORD obj_seq;
LPDC dc_get(HDC h);

/* dc.c */
void dc_rao_invalidate(LPDC dc);
LPRGN dc_rao(LPDC dc);
void dc_lp_to_dp(LPDC dc, int __far *pts, int n);
void dc_lp_to_sp(LPDC dc, int __far *pts, int n);      /* ... to the surface's (dcOrg added) */
void dc_dp_to_lp(LPDC dc, int __far *pts, int n);
int dc_scale_x(LPDC dc, int x);
int dc_scale_y(LPDC dc, int y);
void dc_set_device_colors(LPDC dc);
LPVOID dc_pbrush(LPDC dc);
LPVOID dc_ppen(LPDC dc);
void dc_update_bounds(LPDC dc, int l, int t, int r, int b);
void dc_brush_changed(HBRUSH h);
HDC dc_first(void);

/* driver.c */

NPDEVICE dev_open(LPCSTR name);
NPDEVICE dev_open_printer(LPCSTR driver, LPCSTR device, LPCSTR output, LPVOID init, BOOL ic,
                          BOOL fresh);
void dev_close(NPDEVICE d);
extern NPDEVICE display;
DWORD dev_colorinfo(LPDC dc, COLORREF c);
COLORREF dev_rgb(LPDC dc, COLORREF c);  /* PALETTEINDEX and PALETTERGB resolved */
extern const DWORD vga16[16];
#define DRVFN(d, n) ((d)->fn[n])

/* rgn.c */
HRGN rgn_new(int l, int t, int r, int b);
HRGN GDIAPI CreateRectRgn(int, int, int, int);
void rgn_set_rect(HRGN h, int l, int t, int r, int b);
int rgn_combine(HRGN dst, HRGN a, HRGN b, int mode);
int rgn_op_rect(HRGN h, int l, int t, int r, int b, int mode);
int rgn_complexity(LPRGN r);
int rgn_copy(HRGN dst, HRGN src);
void rgn_offset(HRGN h, int dx, int dy);
LPRGN rgn_ptr(HRGN h);
XP rgn_dup_data(HRGN h);                /* a copy of the rectangles, 0 for none */
int rgn_set_data(HRGN h, XP x);         /* take the rectangles (x is then the region's) */
void rgn_free(HRGN h);
BOOL rgn_rect_in(LPRGN r, const RECT __far *rc, WORD cs);      /* RectInRegion's test */
/* the code segment that called an exported (far Pascal) function, from its
   last parameter: the return address lies right below it */
#define CALLER_CS(last) (((WORD __far *)&(last))[-1])
#define NULLREGION 1
#define SIMPLEREGION 2
#define COMPLEXREGION 3
#define ERROR 0
#define RGN_AND 1
#define RGN_OR 2
#define RGN_XOR 3
#define RGN_DIFF 4
#define RGN_COPY 5

/* bitmap.c */
HBITMAP bm_create(int w, int h, int planes, int bpp, const void __far *bits, WORD flags);
LPPBITMAP bm_pbitmap(HBITMAP h);
HBITMAP bm_screen(int w, int h);
HGLOBAL bm_pattern_copy(HBITMAP h);
BYTE __far *bm_scan(LPPBITMAP pb, int y);
void bm_free(HBITMAP h);
typedef struct {
    DWORD biSize;
    long biWidth, biHeight;
    WORD biPlanes, biBitCount;
    DWORD biCompression, biSizeImage;
    long biXPelsPerMeter, biYPelsPerMeter;
    DWORD biClrUsed, biClrImportant;
} BITMAPINFOHEADER;
typedef BITMAPINFOHEADER __far *LPBMIH;
typedef struct { DWORD bcSize; short bcWidth, bcHeight; WORD bcPlanes, bcBitCount; } BITMAPCOREHEADER;
#define DIB_RGB_COLORS 0                /* a DIB's colour table: RGBQUADs */
#define DIB_PAL_COLORS 1                /* indices into the DC's palette */
/* what a DIB's header says, whichever of the two kinds it is */
typedef struct {
    BOOL core;                          /* a BITMAPCOREHEADER */
    long width, height;
    WORD planes, bpp;
} DIBFORMAT;
void dib_format(const void __far *bmi, DIBFORMAT *f);
int dib_ncolors(WORD bpp);
DWORD dib_line(long w, WORD bpp);

/* raster operations */
#define SRCCOPY 0x00CC0020L
#define PATCOPY 0x00F00021L
#define DSTINVERT 0x00550009L
LPDC dc_out(HDC hdc);
LPDC dc_draw(HDC hdc);                  /* the same for drawing: 0 for an information context */
XP dc_snapshot(HDC hdc);                /* a DC's state as SaveDC keeps it, 0: no memory */
void dc_apply(HDC hdc, XP x);           /* it is the DC's again (x stays) */
void dc_snapshot_free(XP x);
void dc_redevice(HDC hdc, struct DEVICE NEAR *d);      /* another device, everything else as new */
int dc_uses(HANDLE h);
HPALETTE pal_default(void);
void pal_free(HPALETTE h);
/* pal.c: a palette device's palette manager */
#define PC_RESERVED 0x01
#define PC_EXPLICIT 0x02
#define PC_NOCOLLAPSE 0x04
void pal_open(struct DEVICE NEAR *d);
int pal_on(LPDC dc);
WORD pal_index(LPDC dc, WORD i);
COLORREF pal_color(LPDC dc, COLORREF c);
COLORREF pal_rgb(COLORREF c);
WORD pal_match(BYTE r, BYTE g, BYTE b);
void pal_unrealize(HPALETTE h);
void dc_palette_changed(HPALETTE h);
void stock_init(void);
extern HBITMAP stock_bitmap;

/* draw.c: a span list, rows of [x0, x1) pairs filled with the DC's brush or
   pen, or in one colour (spans_color) */
typedef struct {
    LPDC dc;
    int usePen;
    int begun;
    POINT pts[1 + 2 * 64];
    int npts;
    XP xpen;
    DRAWMODE dm;
    const RECT *clip;                   /* nothing outside it, or NULL */
} SPANS;
void polyline_out(LPDC dc, POINT __far *p, int n, LPVOID pen, DRAWMODE __far *dm, const RECT *box);
void spans_begin(SPANS *s, LPDC dc, int usePen);
BOOL spans_color(SPANS *s, COLORREF c);
void spans_row(SPANS *s, int y, int *xs, int n);
void spans_end(SPANS *s);
void fill_polygon(SPANS *s, POINT __far *p, int n, int winding);

/* font.c: the font table, in GDI's heaps */
typedef struct FONTENT {
    XP next;
    HINSTANCE hMod;                     /* the .FON module */
    WORD resId;
    HGLOBAL hRes;
    HGLOBAL hMem;                       /* a 2.x font made 3.x */
    LPFONTINFO fi;                      /* locked, dfBitsPointer set */
    char face[LF_FACESIZE];
    short height, avgWidth, weight;
    BYTE italic, underline, strikeout, charset, pitch;
    BYTE unload;                        /* removed: FreeLibrary(hMod) when it goes */
    BYTE adds;                          /* AddFontResource calls not yet undone */
    char file[13];                      /* the file name, without its path */
    short points;
    short type, il;
    /* an integer-scaled copy (ARCHITECTURE.md 11.10): base is the real
       font's entry, sx and sy the factors (1 for a real font) */
    XP base;
    BYTE sx, sy;                        /* (TrueType: sx 2 slanted, sy 2 turned text's) */
    BYTE bits;                          /* a scaled copy's bits are made */
    /* TrueType (ttfont.c): tt is set for a .FOT's entry and its sizes;
       ttf the TTFILE of the base entry (shared by its sizes, freed with
       the base); a size's pixels per em, and which characters' glyphs
       are drawn into its bits (they are rasterised when first drawn) */
    BYTE tt;
    BYTE first, last, dflt, brk;        /* the FONTDIR's characters */
    WORD ppem, xppem;                   /* (xppem: across, for lfWidth; 0 the same) */
    XP ttf;
    BYTE done[32];
    short upos, uthick, spos, sthick;   /* a TrueType size's underline and strike-out: the
                                           place above the baseline and the rows */
    /* a device font (font.c dev_font): the driver's physical font in
       hMem, fi its start, devsize its size; after it a DEVKEY (the
       PDEVICE, LOGFONT and TEXTXFORM it was realized with) */
    BYTE dev;
    WORD devsize;
} FONTENT;
typedef FONTENT __far *LPFONT;
void font_init(void);
LPFONT font_realize(LPDC dc);
BOOL font_bits(LPFONT f);               /* before drawing: a scaled copy's bits (FALSE: no room) */
LPFONT dc_font(LPDC dc);                /* the DC's realized font (after font_realize) */
void font_reap(void);                   /* removed fonts and scaled copies no DC uses any more go */
void font_xform(LPDC dc, LPFONT f, TEXTXFORM __far *tx);
int font_italic_overhang(LPFONTINFO fi, const TEXTXFORM __far *tx);
extern XP fonts;
extern char font_aliases[64];           /* SYSTEM.INI [w16] FontAliases */
int font_alias(LPCSTR name, char *target);  /* an alias of a TrueType face (font.c) */
LPCSTR font_text_face(LPDC dc);         /* GetTextFace's name (after font_realize) */
LPFNT3 font_image(LPFONT f, DWORD size);
int font_image_grow(LPFONT s);
BYTE __far *font_huge(BYTE __far *base, DWORD off);    /* a byte of a block over 64K */

LPFONTINFO font_base_info(LPFONT f);    /* a scaled copy's real font (else the font's own) */

/* vector.c: vector fonts */
BOOL font_vector(LPFONT f);
int vec_size(LPFONT f, int h, int w, LPDC dc, WORD __far *width);
LPFONTINFO vec_info(XP xs, LPFONTINFO bf);
int vec_descent(LPFONT f);
int vec_bold(LPFONT f);
DWORD vec_extent(LPDC dc, LPCSTR s, int n);
void vec_widths(LPDC dc, WORD first, WORD last, short __far *buf);
void vec_text(HDC hdc, int x, int y, WORD opt, const RECT *rc, LPCSTR s, int n, const short __far *dx,
              const TEXTXFORM *tx);
long text_sine(int a);                  /* text.c: of tenths of a degree, 16.16 */

/* ttfont.c: TrueType fonts (.FOT pointing at a .TTF; gdi/ttf/ttfx.c) */
void tt_turned(SPANS *s, XP xs, int x, int y, LPCSTR str, int n, const int __far *pos, long cs,
               long sn);                /* text along a turned line (after font_realize) */
extern BYTE tt_enabled;                 /* WIN.INI [TrueType] TTEnable */
extern BYTE tt_hint;                    /* SYSTEM.INI [w16] TrueTypeHinting: TTFX_HINT_*, TT_HINT_WIDTHS */
#define TT_HINT_WIDTHS 16               /* advance widths from the instructions (no hdmx record) */
/* the font's instructions (TTFX_HINT_BYTECODE) and widths from them, as
   3.1; without instructions the autohinter, vertical and dropout control */
#define TT_HINT_DEFAULT 29
int tt_dirent(XP xf, HINSTANCE h);      /* a .FOT's entry: made TrueType (1) */
void tt_free(LPFONT f);                 /* a base entry goes: its TTFILE */
int tt_usable(LPFONT f);                /* enabled, and its .TTF found and valid */
int tt_ppem(XP xf, int h, int w, WORD __far *xppem);   /* the size a request asks */
LPFONTINFO tt_info(XP xs);              /* a size's header and character table */
BOOL tt_glyphs(XP xs, LPCSTR str, int n);       /* draw the glyphs not drawn yet (FALSE: no room) */
LPFONT tt_dc_font(LPDC dc);             /* the DC's font if it is TrueType */
int tt_enum(XP xf, WORD ppem, TEXTMETRIC __far *tm, WORD __far *ntm, char __far *full,
            char __far *style);         /* an entry as font enumeration gives it */

/* text.c */
void tm_logical(LPDC dc, TEXTMETRIC __far *tm); /* a TEXTMETRIC in the DC's logical units */

/* API functions used inside GDI too */
BOOL GDIAPI PtInRegion(HRGN, int, int);
BOOL GDIAPI RectInRegion(HRGN, const RECT __far *);
HGDIOBJ GDIAPI SelectObject(HDC, HGDIOBJ);
int GDIAPI SelectClipRgn(HDC, HRGN);
BOOL GDIAPI PatBlt(HDC, int, int, int, int, DWORD);
BOOL GDIAPI BitBlt(HDC, int, int, int, int, HDC, int, int, DWORD);
BOOL GDIAPI StretchBlt(HDC, int, int, int, int, HDC, int, int, int, int, DWORD);
int GDIAPI SetDIBits(HDC, HBITMAP, WORD, WORD, const void __far *, void __far *, WORD);
HBITMAP GDIAPI CreateCompatibleBitmap(HDC, int, int);
BOOL GDIAPI DeleteObject(HGDIOBJ);
HDC GDIAPI CreateCompatibleDC(HDC);
BOOL GDIAPI DeleteDC(HDC);
HGDIOBJ GDIAPI GetStockObject(int);
int GDIAPI Escape(HDC, int, int, LPCSTR, void __far *);

/* print.c */
void band_begin(HDC hdc);
void band_drop(HDC hdc);
BOOL dc_abort(HDC hdc, int err);        /* the abort procedure's answer, TRUE without one */

/* meta.c: recording on a metafile DC (ARCHITECTURE.md 11.8) */
int mf_dc(HDC h);
HDC mf_target(HDC h);                   /* the metafile DC a call on h is recorded in, or 0:
                                           h itself, or the page of a banding printer's DC */
/* a call that changes a DC: recorded, and for a banding DC carried out as
   well (call uses mf, the metafile DC) */
#define MF_ATTR(type, call) \
    { \
        HDC mf = mf_target(hdc); \
        if (mf) { \
            type mr = (type)(call); \
            if (mf == hdc) \
                return mr; \
        } \
    }
/* a call that draws: only recorded */
#define MF_DRAW(call) \
    { \
        HDC mf = mf_target(hdc); \
        if (mf) \
            return call; \
    }
BOOL mf_rec0(HDC h, WORD fn);
BOOL mf_rec1(HDC h, WORD fn, WORD a);
BOOL mf_rec2(HDC h, WORD fn, WORD a, WORD b);
BOOL mf_rec4(HDC h, WORD fn, WORD a, WORD b, WORD c, WORD d);
BOOL mf_rec6(HDC h, WORD fn, WORD a, WORD b, WORD c, WORD d, WORD e, WORD f);
BOOL mf_recw(HDC h, WORD fn, WORD n, const WORD __far *w);
HGDIOBJ mf_select(HDC h, HGDIOBJ obj);
HPALETTE mf_select_palette(HDC h, HPALETTE pal);
int mf_slot(HDC h, HANDLE obj);
void mf_deleted(HANDLE obj);
void mf_palette_changed(HPALETTE pal, WORD fn, WORD n, const WORD __far *w);
void mf_palette_gone(HPALETTE pal);
BOOL mf_text(HDC h, int x, int y, LPCSTR s, int n);
BOOL mf_exttext(HDC h, int x, int y, WORD opt, const RECT __far *rc, LPCSTR s, int n,
                const short __far *dx);
BOOL mf_poly(HDC h, WORD fn, const POINT __far *pts, int n);
BOOL mf_polypoly(HDC h, const POINT __far *pts, const int __far *counts, int n);
int mf_escape(HDC h, int fn, int n, LPCSTR in);
BOOL mf_blt(HDC h, int x, int y, int w, int hh, HDC hsrc, int xs, int ys, int ws, int hs,
            DWORD rop, int stretch);
BOOL mf_dibtodev(HDC h, int x, int y, int cx, int cy, int xs, int ys, WORD start, WORD n,
                 const void __far *bits, const void __far *bmi, WORD usage);
BOOL mf_stretchdib(HDC h, int xd, int yd, int wd, int hd, int xs, int ys, int ws, int hs,
                   const void __far *bits, const void __far *bmi, WORD usage, DWORD rop);
/* the record numbers (SDK vol. 4 ch. 3); a number's high byte is how many
   fixed parameter words the record has (not for those that carry data) */
#define MR_EOF 0x0000
#define MR_SETBKCOLOR 0x0201
#define MR_SETBKMODE 0x0102
#define MR_SETMAPMODE 0x0103
#define MR_SETROP2 0x0104
#define MR_SETRELABS 0x0105
#define MR_SETPOLYFILLMODE 0x0106
#define MR_SETSTRETCHBLTMODE 0x0107
#define MR_SETTEXTCHAREXTRA 0x0108
#define MR_SETTEXTCOLOR 0x0209
#define MR_SETTEXTJUSTIFICATION 0x020A
#define MR_SETWINDOWORG 0x020B
#define MR_SETWINDOWEXT 0x020C
#define MR_SETVIEWPORTORG 0x020D
#define MR_SETVIEWPORTEXT 0x020E
#define MR_OFFSETWINDOWORG 0x020F
#define MR_SCALEWINDOWEXT 0x0410
#define MR_OFFSETVIEWPORTORG 0x0211
#define MR_SCALEVIEWPORTEXT 0x0412
#define MR_LINETO 0x0213
#define MR_MOVETO 0x0214
#define MR_EXCLUDECLIPRECT 0x0415
#define MR_INTERSECTCLIPRECT 0x0416
#define MR_ARC 0x0817
#define MR_ELLIPSE 0x0418
#define MR_FLOODFILL 0x0419
#define MR_PIE 0x081A
#define MR_RECTANGLE 0x041B
#define MR_ROUNDRECT 0x061C
#define MR_PATBLT 0x061D
#define MR_SAVEDC 0x001E
#define MR_SETPIXEL 0x041F
#define MR_OFFSETCLIPRGN 0x0220
#define MR_TEXTOUT 0x0521
#define MR_BITBLT 0x0922
#define MR_STRETCHBLT 0x0B23
#define MR_POLYGON 0x0324
#define MR_POLYLINE 0x0325
#define MR_ESCAPE 0x0626
#define MR_RESTOREDC 0x0127
#define MR_FILLREGION 0x0228
#define MR_FRAMEREGION 0x0429
#define MR_INVERTREGION 0x012A
#define MR_PAINTREGION 0x012B
#define MR_SELECTCLIPREGION 0x012C
#define MR_SELECTOBJECT 0x012D
#define MR_SETTEXTALIGN 0x012E
#define MR_DRAWTEXT 0x062F
#define MR_CHORD 0x0830
#define MR_SETMAPPERFLAGS 0x0231
#define MR_EXTTEXTOUT 0x0A32
#define MR_SETDIBTODEV 0x0D33
#define MR_SELECTPALETTE 0x0234
#define MR_REALIZEPALETTE 0x0035
#define MR_ANIMATEPALETTE 0x0436
#define MR_SETPALENTRIES 0x0037
#define MR_POLYPOLYGON 0x0538
#define MR_RESIZEPALETTE 0x0139
#define MR_DIBBITBLT 0x0940
#define MR_DIBSTRETCHBLT 0x0B41
#define MR_DIBCREATEPATTERNBRUSH 0x0142
#define MR_STRETCHDIB 0x0F43
#define MR_EXTFLOODFILL 0x0548
#define MR_DELETEOBJECT 0x01F0
#define MR_CREATEPALETTE 0x00F7
#define MR_CREATEBRUSH 0x00F8
#define MR_CREATEPATTERNBRUSH 0x01F9
#define MR_CREATEPENINDIRECT 0x02FA
#define MR_CREATEFONTINDIRECT 0x02FB
#define MR_CREATEBRUSHINDIRECT 0x02FC
#define MR_CREATEBITMAPINDIRECT 0x02FD
#define MR_CREATEBITMAP 0x06FE
#define MR_CREATEREGION 0x06FF

/* util */
void gdi_log(const char __far *s);
void gdi_loghex(const char __far *what, WORD v);
void mem_copy(void __far *d, const void __far *s, WORD n);     /* forwards */
void mem_set(void __far *d, BYTE v, WORD n);
extern WORD __cdecl gdi_ahincr;         /* entry.asm: KERNEL's __AHINCR, between a big block's selectors */
void __far *huge_ptr(void __far *base, DWORD off);
void huge_copy(void __far *db, DWORD doff, const void __far *sb, DWORD soff, DWORD n);
int str_icmp(const char __far *a, const char __far *b);
int str_nicmp(const char __far *a, const char __far *b, int n);
BOOL dc_abort_ok(HDC hdc);              /* the DC's abort procedure's answer (print.c) */
int mul_div(int a, int b, int c);
BOOL rect_cut(RECT *c, const RECT *d);  /* c cut to d; FALSE: nothing left */
extern HINSTANCE gdi_inst;

#define max(a, b) ((a) > (b) ? (a) : (b))
#define min(a, b) ((a) < (b) ? (a) : (b))

#endif
