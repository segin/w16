/*
 * vga.h - w16's VGA display driver (VGA.DRV, module DISPLAY).
 *
 * The GDI <-> display driver interface: structures and constants as the
 * Windows 3.1 DDK documentation (Device Driver Adaptation Guide) describes
 * them, rewritten here; the driver's own private structures (PDEVICE,
 * physical pens, brushes and colours) are w16's design: GDI treats them as
 * opaque (README.md).
 *
 * Built large model, SS != DS, every exported entry __loadds: DS is the
 * driver's one fixed data segment (DGROUP).
 */
#ifndef VGA_H
#define VGA_H

#include "ddk.h"

/* ---- w16's own physical objects (opaque to GDI) ---- */

/* a physical colour (ColorInfo): w16's layout. Bits 0-3 the colour index
   (the four planes' bits: 0 blue, 1 green, 2 red, 3 intensity), bit 8
   the colour's value on a monochrome bitmap (1 white). Both are kept
   whatever device the colour was realized for: a colour-to-monochrome
   BitBlt compares colour pixels with the destination DC's background. */
#define MKPC(idx, mono) ((DWORD)((idx) & 15) | ((DWORD)((mono) & 1) << 8))

/* SVGA.DRV (drivers/svga) is built from these sources too, with SVGA
   defined: the screen's size is then a variable, and in its packed-pixel
   modes (pk_mode: 8, 16 or 24 bits a pixel) the colour surfaces, the
   physical colours, pens and brushes are its own (svga.h) and the
   drawing primitives below hand them to it. A colour value (PIXV) is
   then a pixel of up to 24 bits. VGA.DRV's build is unchanged by it. */
#ifdef SVGA
typedef long PIXV;
#define PC_INDEX(pc) (pk_mode ? pk_pcpix(pc) : (PIXV)((BYTE)(pc) & 15))
#define PC_MONO(pc) (pk_mode ? pk_pcmono(pc) : (int)(((WORD)(pc) >> 8) & 1))
#define SCR_W scr_w
#define SCR_H scr_h
#define SCR_WB scr_wb
#define SCR_WB_MAX 128                  /* the widest planar mode's bytes a line */
#define PKC(s) (pk_mode && (s).planes != 1)     /* a packed-pixel colour surface */
#else
typedef int PIXV;
#define PC_INDEX(pc) ((BYTE)(pc) & 15)
#define PC_MONO(pc) (((WORD)(pc) >> 8) & 1)
#define SCR_W 640
#define SCR_H 480
#define SCR_WB 80
#define SCR_WB_MAX 80
#define PKC(s) 0
#endif

/* a physical brush */
typedef struct {
    WORD style;                         /* BS_* */
    WORD flags;
    BYTE color[4][8];                   /* per plane, rows 0-7, aligned to x/y 0 */
    BYTE mono[8];                       /* the pattern on a mono bitmap */
    BYTE mask[8];                       /* hatched: 1 = foreground bit */
    BYTE fg, bg;                        /* hatched: colour indices */
    BYTE fgmono, bgmono;
} PBRUSH;
typedef PBRUSH __far *LPPBRUSH;
#define PBF_MONOPAT 1                   /* pattern from a mono bitmap: the
                                           DRAWMODE's colours (0 text, 1 bk) */
#define PBF_HATCH   2
#define PBF_HOLLOW  4

/* a physical pen */
typedef struct {
    WORD style;                         /* LS_* */
    BYTE color, mono;                   /* colour index, mono value */
#ifdef SVGA
    DWORD pc;                           /* packed modes: the physical colour */
#endif
} PPEN;
#ifdef SVGA
#define PEN_COLOR(pen) (pk_mode ? pk_pcpix((pen)->pc) : (PIXV)(pen)->color)
#else
#define PEN_COLOR(pen) ((pen)->color)
#endif
typedef PPEN __far *LPPPEN;

/* the PDEVICE: pdType nonzero (0 is a PBITMAP); the rest is w16's */
typedef struct {
    short pdType;
    short width, height;
    WORD magic;
} PDEV;
typedef PDEV __far *LPPDEV;
#define PDEV_TYPE 0x2000
#define PDEV_MAGIC 0x5657               /* 'VW' */

/* ---- a drawing surface: the screen or a memory bitmap ---- */
typedef struct {
    BYTE planes;                        /* 1 or 4 */
    BYTE screen;                        /* the VGA's memory */
    BYTE shown;                         /* the screen: its memory, or the bitmap drawn in its place (shadow.c) */
    short width, height;
    WORD wbytes;                        /* bytes in one plane's scan line */
    WORD sel, off;                      /* the bits */
    WORD scanseg;                       /* lines per 64K segment (0: one segment) */
    WORD segincr;                       /* selector increment between 64K segments */
    WORD fill;                          /* bytes left at a segment's end */
#ifdef SVGA
    BYTE bpp;                           /* bits a pixel: 1, or the packed mode's */
    BYTE Bpp;                           /* bytes a pixel of a packed colour surface */
#endif
} SURF;

/* globals (vga.c, entry.asm) */
extern WORD vga_sel;                    /* __A000H */
extern WORD ahincr;                     /* __AHINCR */
extern WORD winflags;                   /* __WINFLAGS */
extern WORD hInst;
extern GDIINFO gdiinfo;
extern BYTE enabled;
extern volatile BYTE busy;              /* drawing on the screen: no cursor */
extern BYTE repaint_off;

/* a read of the screen byte at p, which loads the VGA's four latches (for
   write modes 0 with a bit mask, 1 and 3). Inline code, not a C read: the
   compiler drops a C read whose value is unused, volatile or not, and the
   write then takes whatever the latches held from an earlier read. */
void vga_latch(const volatile BYTE __far *p);
#pragma aux vga_latch = "mov al, es:[bx]" __parm [__es __bx] __modify [__al]

/* entry.asm */
void __cdecl __far int10(WORD ax, WORD bx, WORD cx, WORD dx);
void __cdecl __far memcpyf(void __far *d, const void __far *s, WORD n);
void __cdecl __far memsetf(void __far *d, BYTE v, WORD n);
void __cdecl __far outw(WORD port, WORD v);
void __cdecl __far outb(WORD port, BYTE v);
BYTE __cdecl __far inb(WORD port);

/* surf.c */
int surf_get(SURF *s, LPVOID dev);
BYTE __far *surf_line(SURF *s, int y, int plane);
void scr_plane(int plane);              /* map mask and read map */
void scr_reset(void);                   /* the VGA's registers as drawing expects */
void scr_begin(int x0, int y0, int x1, int y1);
void scr_end(void);
int clip_rect(RECT *r, LPRECT clip, SURF *s);

/* shadow.c */
#define SHADOW_LINES 600
extern BYTE shadow;                     /* the screen is drawn in memory */
void shadow_start(void);
void shadow_surf(SURF *s);
void shadow_mark(int x0, int y0, int x1, int y1);
void shadow_mark_plain(int x0, int y0, int x1, int y1, int c);
void shadow_flush(void);
void shadow_again(void);
BYTE __far *shadow_shown(int y, int plane);
void shadow_cursor(BYTE c[4][32][8], int col, int y, int rows);
WORD shadow_save(LPRECT rc, WORD cmd);
void shadow_discard(void);
/* drawing on D goes to memory and has to be noted */
#define NOTED(D) ((D).shown && !(D).screen)

/* rop.c */
BYTE rop3_apply(BYTE rop, BYTE p, BYTE s, BYTE d);
BYTE rop2_to_rop3(int rop2);
void rop_run(BYTE rop, BYTE __far *d, const BYTE *src, BYTE pat, WORD n, BYTE lmask, BYTE rmask);

/* color.c */
DWORD rgb_to_pc(COLORREF c);
COLORREF index_rgb(int i);
int rgb_index(COLORREF c);
int rgb_mono(COLORREF c);
void dither(COLORREF c, BYTE pat[4][8], BYTE mono[8]);
extern const BYTE dib_to_index[16], index_to_dib[16];

/* blt.c */
void pattern_planes(LPPBRUSH b, LPDRAWMODE dm, int mono, BYTE pat[4][8], BYTE *mask, BYTE *transp);
void fill_rect(SURF *s, int x0, int y0, int x1, int y1, BYTE rop, LPPBRUSH b, LPDRAWMODE dm);
void fill_solid(SURF *s, int x0, int y0, int x1, int y1, BYTE rop, PIXV idx, int mono);
void scr_fill_solid(int x0, int y0, int x1, int y1, int idx);
void row_op(SURF *D, int y, int x0, int x1, BYTE rop, BYTE pat[4][8], int smask);

/* cursor (cursor.c, entry.asm) */
void cursor_exclude(int x0, int y0, int x1, int y1);
void cursor_unexclude(void);
void cursor_init(void);
void cursor_off(void);
void cursor_trail(int on, int size);
void cursor_decay(int ticks);
/* the most cursor images a trail has: the DDK's bound for MOUSETRAILS
   ("up to a maximum of 7 total cursor images") */
#define TRAIL_MAX 7

/* KERNEL (vga.lnk imports them, as Windows 3.1's VGA.DRV does) */
int __far __pascal GetProfileInt(LPCSTR app, LPCSTR key, int def);
int __far __pascal GetPrivateProfileInt(LPCSTR app, LPCSTR key, int def, LPCSTR file);
BOOL __far __pascal WriteProfileString(LPCSTR app, LPCSTR key, LPCSTR value);
WORD __far __pascal GetModuleHandle(LPCSTR name);
FARPROC __far __pascal GetProcAddress(WORD hModule, LPCSTR name);

/* 386 Enhanced mode's screen switches (vga.c, entry.asm) */
void __cdecl __far scr_switch(WORD ax);
void __cdecl __far hook2f(void);
void __cdecl __far unhook2f(void);

/* save screen (misc.c) */
void save_discard(void);

#ifdef SVGA
#include "svga.h"
#endif

#endif
