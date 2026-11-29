/*
 * svga.h - w16's Super VGA display driver (SVGA.DRV, module DISPLAY):
 * what it adds to the VGA driver's sources (drivers/vga, built here with
 * SVGA defined; vga.h includes this file).
 *
 * The modes come from the VESA BIOS Extensions (VBE 1.2 and 2.0: the
 * controller information, function 00h; the mode information, 01h; set
 * mode, 02h; the display window, 05h), chosen at Enable by SYSTEM.INI's
 * [svga] section (vbe.c). Planar 16-colour modes (640 x 480: the BIOS's
 * mode 12h, exactly what VGA.DRV does; 800 x 600: a VBE planar mode of 100
 * bytes a line) are drawn by the VGA code with the screen's size made a
 * variable. Packed-pixel modes (8, 15/16, 24 bits a pixel, any size up to
 * 1920 x 1080) set pk_mode and are drawn by the pk_ functions here,
 * through 64K windows of the video memory (banked) or, in 386 Enhanced
 * mode, the linear frame buffer through selectors.
 *
 * Physical colours in the packed modes (w16's layout; GDI treats them as
 * opaque): bit 31 clear: bits 0-23 the pixel, bit 24 the colour's value
 * on a monochrome bitmap (1 white); bit 31 set: a logical palette index
 * in bits 0-7 (ColorInfo got 0xFF00iiii: DDK, "Colors"), translated
 * through the palette translation table when it is used (SetPalTrans).
 */
#ifndef SVGA_H
#define SVGA_H

extern BYTE pk_mode;                    /* a packed-pixel mode is set */
extern BYTE pk_bpp;                     /* its bits a pixel as GDI sees them: 8, 16, 24 */
extern BYTE pk_Bpp;                     /* bytes a pixel of a colour bitmap: 1, 2, 3 */
extern BYTE pk_sBpp;                    /* bytes a pixel on the screen: 1, 2, 3, 4 */
extern short scr_w, scr_h, scr_wb;      /* the screen; scr_wb: planar bytes a line */
extern WORD pk_pitch;                   /* the screen's bytes a line (packed modes) */
extern BYTE pk_pal[256][4];             /* 8 bits: the hardware palette (RGBQUAD) */
extern BYTE pk_xlat[256], pk_ixlat[256]; /* the translation table and its inverse */
extern BYTE pk_xid;                     /* both are the identity */
extern BYTE pk_rs, pk_rp, pk_gs, pk_gp, pk_bs, pk_bp;   /* direct colour fields */

#define PC_IDXFLAG 0x80000000L

#define BUFPIX 1920                     /* pixels of a line done at once (pkblt.c) */

/* 286 code inline: a 16 x 16 -> 32-bit product (no call to the compiler's
   32-bit multiply), and a copy of n bytes a word at a time (VRAM on a
   16-bit bus; the regions do not overlap) */
DWORD pk_mulw(WORD a, WORD b);
#pragma aux pk_mulw = "mul dx" __parm [__ax] [__dx] __value [__dx __ax] __modify exact [__ax __dx]
void pk_movs(void __far *d, const void __far *s, WORD n);
#pragma aux pk_movs = "push ds" "mov ds, dx" "cld" "shr cx, 1" "rep movsw" "adc cx, cx" \
    "rep movsb" "pop ds" __parm [__es __di] [__dx __si] [__cx] __modify exact [__si __di __cx]

/* a packed-mode brush: VGA's PBRUSH (pattern_planes reads its flags and
   monochrome rows) followed by the pattern's pixels in the device's
   format, 8 x 8, aligned to the device's x and y 0 */
typedef struct {
    PBRUSH v;
    BYTE pix[8][8 * 3];
} PKBRUSH;
typedef PKBRUSH __far *LPPKBRUSH;
#define PBF_SOLID 0x100                 /* every pixel of pix the same (pkobj.c) */

/* vbe.c */
void svga_gdiinfo(void);
void svga_hw_enable(void);
void set_palette(void);                 /* vga.c: the planar modes' colours */
int pk_getcolortable(int i, DWORD __far *out);
void pk_dac(int start, int n);

/* pkscr.c: pixels, colours and the screen's memory */
PIXV pk_pcpix(DWORD pc);
int pk_pcmono(DWORD pc);
PIXV pk_rgb_pix(COLORREF c);            /* hi/true colour: the pixel of an RGB */
COLORREF pk_pix_rgb(PIXV p);            /* the RGB of a pixel (8 bits: the palette's) */
int pk_near_static(COLORREF c);         /* 8 bits: the nearest of the 20 static colours */
int pk_near_any(COLORREF c);            /* 8 bits: the nearest entry of the palette */
void pk_near_reset(void);
int pk_surf_get(SURF *s, LPVOID dev);
BYTE __far *pk_line(SURF *s, int y);    /* a memory bitmap's line */
void pk_scr_read(int y, int x, int n, BYTE *buf);
void pk_scr_write(int y, int x, int n, const BYTE *buf);
void pk_scr_raw(int y, int x, int n, BYTE __far *buf, int write);
void pk_scr_fill(int y0, int y1, int x, int n, const BYTE *row);
void pk_scr_move(int dx, int dy, int sx, int sy, int w, int h);
void pk_scr_pixel(int y, int x, BYTE rop, const BYTE __near *pat, int read);
void pk_band_alloc(void);
void pk_row_get(SURF *s, int y, int x, int n, BYTE *buf);
void pk_row_put(SURF *s, int y, int x, int n, const BYTE *buf);
void pk_pix_store(BYTE *p, PIXV v);
PIXV pk_pix_load(const BYTE *p);
void pk_bank_reset(void);
extern BYTE pk_lfb;                     /* the linear frame buffer is in use */
extern WORD pk_lfb_sel;                 /* its first selector (64K each, __AHINCR apart) */
extern WORD pk_win_sel[2];              /* the windows' selectors (banked) */
extern DWORD pk_gran;                   /* the window granularity in bytes */
extern DWORD pk_winsize;                /* the window size in bytes */
extern BYTE pk_rwin, pk_wwin;           /* the window read, the window written */

/* pkblt.c */
void pk_blt(SURF *D, int dx, int dy, SURF *S, int sx, int sy, int w, int h, BYTE rop,
            LPPBRUSH b, LPDRAWMODE dm);
void pk_fill(SURF *s, int x0, int y0, int x1, int y1, BYTE rop, PIXV c);
void pk_pixel(SURF *s, int x, int y, BYTE rop, PIXV c);
void pk_scanlines(SURF *s, RECT *clip, LPPOINT pts, WORD count, LPPPEN pen, LPPBRUSH brush,
                  LPDRAWMODE dm);
DWORD pk_Pixel(SURF *s, int x, int y, DWORD pc, LPDRAWMODE dm);
WORD pk_ScanLR(SURF *s, int x, int y, DWORD pc, WORD sstyle);
void pk_put_row(SURF *s, int y, int x0, int x1, int bx0, const BYTE __near *bits, PIXV fg,
                PIXV bg, int opaque);
void pk_rop(BYTE rop, BYTE __near *d, const BYTE __near *s, const BYTE __near *p, WORD n);
void pk_brush_row(LPPKBRUSH b, LPDRAWMODE dm, int y, int x, int n, BYTE *out);

/* pkobj.c */
DWORD pk_ColorInfo(LPVOID dev, DWORD c, DWORD __far *pc);
DWORD pk_RealizeObject(LPVOID dev, short style, LPVOID in, LPVOID out, LPVOID xform);

/* pkdib.c */
void pk_build_map(LPBITMAPINFOHEADER bi, PIXV *map, PIXV *mono);
void pk_dib_read(const BYTE __far *row, LPBITMAPINFOHEADER bi, int x, int n, const PIXV *map,
                 PIXV *out);
void pk_put_pixels(SURF *s, int y, int x, int n, const PIXV *src);
void pk_get_pixels(SURF *s, int y, int x, int n, PIXV *out);
void pk_get_table(LPBITMAPINFOHEADER bi);
void pk_dib_write(BYTE __far *row, int x, int n, const PIXV *pix, LPBITMAPINFOHEADER bi,
                  LPWORD xlate);

/* pkcur.c */
void pk_cursor_draw(int slot, short x, short y, BYTE andm[32][4], BYTE xorm[32][4], int rows);
void pk_cursor_erase(int slot, short x, short y, int rows);
WORD pk_SaveScreenBitmap(LPRECT rc, WORD cmd);
void pk_save_discard(void);

/* svgaasm.asm: DPMI and the BIOS */
typedef struct {                        /* DPMI 0300h's real-mode registers */
    DWORD edi, esi, ebp, resv, ebx, edx, ecx, eax;
    WORD flags, es, ds, fs, gs, ip, cs, sp, ss;
} RMREGS;
int __cdecl __far rm_int(BYTE no, RMREGS __far *r);
WORD __cdecl __far int10r(WORD ax, WORD bx, WORD cx, WORD dx);
WORD __cdecl __far dpmi_seg2sel(WORD seg);
DWORD __cdecl __far dpmi_map(DWORD phys, DWORD size);
WORD __cdecl __far dpmi_alloc(WORD n);
int __cdecl __far dpmi_base(WORD sel, DWORD base);
int __cdecl __far dpmi_limit(WORD sel, DWORD limit);
void __cdecl __far pk_to32(const void __far *in, void __far *out, WORD n);
void __cdecl __far pk_from32(const void __far *in, void __far *out, WORD n);

/* KERNEL */
DWORD __far __pascal GlobalDosAlloc(DWORD size);
WORD __far __pascal GlobalAlloc(WORD flags, DWORD size);
void __far * __far __pascal GlobalLock(WORD h);
WORD __far __pascal GlobalFree(WORD h);
BOOL __far __pascal GlobalUnlock(WORD h);
int __far __pascal GetPrivateProfileString(LPCSTR app, LPCSTR key, LPCSTR def, LPSTR buf,
                                           int n, LPCSTR file);

#endif
