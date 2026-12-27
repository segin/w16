/*
 * vbe.c - SVGA.DRV: the VESA BIOS Extensions, the mode SYSTEM.INI asks
 * for, the GDIINFO for it, the hardware palette and its exports
 * (SetPalette, GetPalette, SetPalTrans, GetPalTrans, UpdateColors).
 *
 * Sources: VESA's VBE Core Functions specification (2.0; 1.2's functions
 * are its subset): the controller information (00h, a 512-byte block:
 * "VESA", the version, the mode list's real-mode pointer at 0Eh, the
 * memory in 64K units at 12h), the mode information (01h, 256 bytes:
 * attributes, the windows' attributes, granularity, size and segments,
 * bytes a line, resolution, planes, bits a pixel, memory model, the
 * direct colour fields, the linear frame buffer's address), set mode
 * (02h; bit 14 of BX the linear frame buffer, 2.0), the display window
 * (05h). The Windows 3.1 DDK's Display Driver Adaptation Guide: GDIINFO,
 * the palette functions (ordinals 22-26) and the 20 static colours
 * ("Color Palettes"); multiple-resolution drivers read their settings
 * from SYSTEM.INI (GetPrivateProfileInt).
 *
 * SYSTEM.INI [svga] (w16's own section; the Display applet writes it):
 *   Width=, Height=      the resolution (default 640 x 480)
 *   BitsPerPixel=        4, 8, 15, 16 or 24 (default 8; 24 takes a 32-bit
 *                        VBE mode when the card has no 24-bit one)
 *   LinearFrameBuffer=   0: banked windows even in 386 Enhanced mode
 *                        (default 1: the frame buffer when VBE 2.0 offers
 *                        it and Windows runs in 386 Enhanced mode)
 * A mode the BIOS does not offer (or that does not fit its memory) falls
 * back to 640 x 480 with 16 colours, VGA.DRV's mode (BIOS mode 12h).
 */
#include "vga.h"

BYTE pk_mode, pk_bpp, pk_Bpp, pk_sBpp;
short scr_w = 640, scr_h = 480, scr_wb = 80;
WORD pk_pitch;
BYTE pk_pal[256][4];
BYTE pk_xlat[256], pk_ixlat[256];
BYTE pk_xid = 1;
BYTE pk_rs, pk_rp, pk_gs, pk_gp, pk_bs, pk_bp;
extern GDIINFO gdiinfo, vga_gdiinfo;

static WORD vbe_mode;                   /* 0: the BIOS's mode 12h */
static BYTE chosen;
static WORD dos_sel, dos_seg;           /* GlobalDosAlloc's buffer */
static DWORD lfb_phys;
static BYTE use_lfb;

/* the 20 static colours (DDK, "Color Palettes"): entries 0-9 and 246-255 */
static const BYTE static_pal[20][3] = {
    { 0, 0, 0 }, { 0x80, 0, 0 }, { 0, 0x80, 0 }, { 0x80, 0x80, 0 },
    { 0, 0, 0x80 }, { 0x80, 0, 0x80 }, { 0, 0x80, 0x80 }, { 0xC0, 0xC0, 0xC0 },
    { 192, 220, 192 }, { 166, 202, 240 },
    { 255, 251, 240 }, { 160, 160, 164 }, { 0x80, 0x80, 0x80 }, { 0xFF, 0, 0 },
    { 0, 0xFF, 0 }, { 0xFF, 0xFF, 0 }, { 0, 0, 0xFF }, { 0xFF, 0, 0xFF },
    { 0, 0xFF, 0xFF }, { 0xFF, 0xFF, 0xFF }
};

/* a VBE call with the DOS buffer at ES:DI; AX 004Fh is success */
static int vbe_call(WORD ax, WORD cx)
{
    RMREGS r;
    memsetf(&r, 0, sizeof r);
    r.eax = ax;
    r.ecx = cx;
    r.es = dos_seg;
    r.edi = 0;
    if (!rm_int(0x10, &r))
        return 0;
    return (WORD)r.eax == 0x004F;
}

#define MI(o) (((BYTE __far *)MK_FP(dos_sel, 0))[o])
#define MIW(o) (*(WORD __far *)MK_FP(dos_sel, o))
#define MID(o) (*(DWORD __far *)MK_FP(dos_sel, o))

static WORD modes[160];
static int nmodes;
static DWORD vram;

/* the mode list, once (VBE 00h) */
static int vbe_list(void)
{
    WORD __far *ml;
    WORD sel;
    DWORD p;
    int i;
    if (!dos_sel) {
        DWORD d = GlobalDosAlloc(1024);
        if (!d)
            return 0;
        dos_sel = LOWORD(d);
        dos_seg = HIWORD(d);
    }
    memsetf(MK_FP(dos_sel, 0), 0, 1024);
    MI(0) = 'V';
    MI(1) = 'B';
    MI(2) = 'E';
    MI(3) = '2';
    if (!vbe_call(0x4F00, 0) || MI(0) != 'V' || MI(1) != 'E' || MI(2) != 'S' || MI(3) != 'A')
        return 0;
    vram = (DWORD)MIW(0x12) << 16;
    p = MID(0x0E);
    if (HIWORD(p) == dos_seg)           /* (VBE 2.0: may be in the buffer itself) */
        sel = dos_sel;
    else if ((sel = dpmi_seg2sel(HIWORD(p))) == 0)
        return 0;
    ml = (WORD __far *)MK_FP(sel, LOWORD(p));
    for (i = 0; i < (int)(sizeof modes / sizeof modes[0]) && ml[i] != 0xFFFF; i++)
        modes[i] = ml[i];
    nmodes = i;
    return 1;
}

/* does mode m (its information just read) show w x h at bits bpp? */
static int mode_fits(int w, int h, int bpp)
{
    WORD attr = MIW(0), pitch = MIW(16);
    BYTE planes = MI(24), bits = MI(25), model = MI(27), gsz = MI(33);
    if ((attr & 0x19) != 0x19)          /* supported, colour, graphics */
        return 0;
    if ((int)MIW(18) != w || (int)MIW(20) != h)
        return 0;
    if ((DWORD)pitch * h > vram)
        return 0;
    if (bpp == 4)
        return model == 3 && planes == 4 && bits == 4 && (DWORD)pitch * h <= 0x10000L &&
               pitch <= SCR_WB_MAX;
    if (planes != 1 || (model != 4 && model != 6))
        return 0;
    switch (bpp) {
    case 8:
        return bits == 8 && model == 4;
    case 15:
        return bits == 15 || (bits == 16 && gsz == 5);
    case 16:
        return bits == 16 && (gsz == 6 || gsz == 0);
    case 24:
        return bits == 24 || bits == 32;
    }
    return 0;
}

/* the window set-up of the mode just read: 0 if it cannot be banked */
static int windows(void)
{
    BYTE a = MI(2), b = MI(3);
    WORD sa = MIW(8), sb = MIW(10);
    if (MIW(0) & 0x40)                  /* no windowed access (VBE 2.0) */
        return 0;
    pk_gran = (DWORD)(MIW(4) ? MIW(4) : 64) << 10;
    pk_winsize = (DWORD)(MIW(6) ? MIW(6) : 64) << 10;
    if (pk_winsize > 0x10000L)
        pk_winsize = 0x10000L;
    if ((a & 7) == 7) {
        pk_rwin = pk_wwin = 0;
    } else if ((a & 5) == 5 && (b & 3) == 3) {
        pk_wwin = 0;
        pk_rwin = 1;
    } else if ((b & 5) == 5 && (a & 3) == 3) {
        pk_wwin = 1;
        pk_rwin = 0;
    } else if ((b & 7) == 7) {
        pk_rwin = pk_wwin = 1;
    } else
        return 0;
    pk_win_sel[0] = sa == 0xA000 ? vga_sel : sa ? dpmi_seg2sel(sa) : 0;
    pk_win_sel[1] = sb == 0xA000 ? vga_sel : sb ? dpmi_seg2sel(sb) : 0;
    return pk_win_sel[pk_rwin] && pk_win_sel[pk_wwin];
}

static void fields(BYTE bits)
{
    pk_rs = MI(31); pk_rp = MI(32);
    pk_gs = MI(33); pk_gp = MI(34);
    pk_bs = MI(35); pk_bp = MI(36);
    if (!pk_rs || !pk_gs || !pk_bs) {   /* (VBE 1.2 BIOSes need not say) */
        if (bits == 15) {
            pk_rs = pk_gs = pk_bs = 5; pk_rp = 10; pk_gp = 5; pk_bp = 0;
        } else if (bits == 16) {
            pk_rs = 5; pk_gs = 6; pk_bs = 5; pk_rp = 11; pk_gp = 5; pk_bp = 0;
        } else {
            pk_rs = pk_gs = pk_bs = 8; pk_rp = 16; pk_gp = 8; pk_bp = 0;
        }
    }
}

/* the mode for w x h at bpp; 0 if the BIOS has none (or none it can
   reach) */
static WORD vbe_find(int w, int h, int bpp, int lfb_ok)
{
    int i, pass;
    /* 24 bits: a 24-bit mode first, then a 32-bit one */
    for (pass = 0; pass < 2; pass++)
        for (i = 0; i < nmodes; i++) {
            BYTE bits;
            if (!vbe_call(0x4F01, modes[i]) || !mode_fits(w, h, bpp))
                continue;
            bits = MI(25);
            if (bpp == 24 && bits != (pass ? 32 : 24))
                continue;
            use_lfb = lfb_ok && (MIW(0) & 0x80) && MID(40) != 0 && bpp != 4;
            lfb_phys = MID(40);
            if (!use_lfb && !windows())
                continue;
            if (use_lfb)
                windows();
            pk_pitch = MIW(16);
            scr_wb = (short)MIW(16);
            pk_sBpp = (BYTE)((bits + 7) >> 3);
            fields(bits);
            return modes[i];
        }
    return 0;
}

static void choose(void)
{
    int w, h, bpp, lfb;
    if (chosen)
        return;
    chosen = 1;
    w = GetPrivateProfileInt("svga", "Width", 640, "SYSTEM.INI");
    h = GetPrivateProfileInt("svga", "Height", 480, "SYSTEM.INI");
    bpp = GetPrivateProfileInt("svga", "BitsPerPixel", 8, "SYSTEM.INI");
    lfb = GetPrivateProfileInt("svga", "LinearFrameBuffer", 1, "SYSTEM.INI") != 0 &&
          (winflags & WF_ENHANCED);
    pk_mode = 0;
    vbe_mode = 0;
    scr_w = 640;
    scr_h = 480;
    scr_wb = 80;
    if (bpp == 4 && w == 640 && h == 480)
        return;                         /* VGA.DRV's mode 12h */
    if (w > 1920 || h > 1080 || !vbe_list())
        return;
    vbe_mode = vbe_find(w, h, bpp, lfb);
    if (!vbe_mode && lfb)               /* the frame buffer could not be had */
        vbe_mode = vbe_find(w, h, bpp, 0);
    if (!vbe_mode) {
        scr_wb = 80;
        return;
    }
    scr_w = (short)w;
    scr_h = (short)h;
    if (bpp == 4)
        return;
    pk_mode = 1;
    pk_bpp = (BYTE)(bpp == 15 ? 16 : bpp);
    pk_Bpp = (BYTE)(pk_bpp >> 3);
    if (use_lfb && !pk_lfb) {
        DWORD size = (DWORD)pk_pitch * h, lin;
        WORD n = (WORD)((size + 0xFFFFL) >> 16), k, sel;
        lin = dpmi_map(lfb_phys, (DWORD)n << 16);
        sel = lin ? dpmi_alloc(n) : 0;
        if (sel) {
            for (k = 0; k < n; k++) {
                dpmi_base(sel + k * ahincr, lin + ((DWORD)k << 16));
                dpmi_limit(sel + k * ahincr, 0xFFFFL);
            }
            pk_lfb_sel = sel;
            pk_lfb = 1;
        } else if (!windows()) {
            /* neither: give up the mode */
            pk_mode = 0;
            vbe_mode = 0;
            scr_w = 640;
            scr_h = 480;
            scr_wb = 80;
            return;
        }
    }
    if (pk_bpp == 8) {
        int i;
        for (i = 0; i < 256; i++) {
            int s = i < 10 ? i : i >= 246 ? i - 236 : -1;
            pk_pal[i][0] = (BYTE)(s >= 0 ? static_pal[s][2] : 0);   /* RGBQUAD: blue */
            pk_pal[i][1] = (BYTE)(s >= 0 ? static_pal[s][1] : 0);
            pk_pal[i][2] = (BYTE)(s >= 0 ? static_pal[s][0] : 0);
            pk_pal[i][3] = 0;
            pk_xlat[i] = pk_ixlat[i] = (BYTE)i;
        }
        pk_xid = 1;
    }
}

/* the GDIINFO for the mode chosen */
void svga_gdiinfo(void)
{
    choose();
    gdiinfo = vga_gdiinfo;
    gdiinfo.dpHorzRes = scr_w;
    gdiinfo.dpVertRes = scr_h;
    /* the VGA's pixel size (208 x 156 mm at 640 x 480) at any resolution;
       the mapping modes' ratios are the VGA's then too */
    gdiinfo.dpHorzSize = (short)(208L * scr_w / 640);
    gdiinfo.dpVertSize = (short)(156L * scr_h / 480);
    if (pk_mode) {
        gdiinfo.dpBitsPixel = pk_bpp;
        gdiinfo.dpPlanes = 1;
        if (pk_bpp == 8) {
            gdiinfo.dpNumColors = 20;   /* the reserved colours (DDK, GDIINFO) */
            gdiinfo.dpRaster |= 0x0100; /* RC_PALETTE */
            gdiinfo.dpPalColors = 256;
            gdiinfo.dpPalReserved = 20;
            gdiinfo.dpPalResolution = 18;
        } else
            gdiinfo.dpNumColors = -1;   /* UNVERIFIED: what 3.1's hi-colour drivers said */
    }
}

/* the DAC from pk_pal (8 bits), entries start .. start + n - 1 */
void pk_dac(int start, int n)
{
    int i;
    outb(0x3C8, (BYTE)start);
    for (i = start; i < start + n && i < 256; i++) {
        outb(0x3C9, (BYTE)(pk_pal[i][2] >> 2));
        outb(0x3C9, (BYTE)(pk_pal[i][1] >> 2));
        outb(0x3C9, (BYTE)(pk_pal[i][0] >> 2));
    }
}

/**
 * @brief Does a 16-colour mode's memory have its four planes?
 *
 * Not on QEMU's standard VGA in a mode of its VESA BIOS, which leaves the
 * VGA's registers as they were: after a text mode the memory stays 0, the
 * screen black; after a packed mode a byte is there, but the same one in
 * every plane (the picture four times side by side, squeezed). Its BIOS has
 * 800 x 600 as mode 6Ah too (VESA's number for it before the extension),
 * which is a plain VGA's and works.
 */
static int planes_work(void)
{
    volatile BYTE __far *p = (volatile BYTE __far *)MK_FP(vga_sel, 0);
    BYTE first, second;
    outb(0x3C4, 2);                     /* 0 in all planes, 5Ah in the first */
    outb(0x3C5, 0x0F);
    *p = 0;
    outb(0x3C5, 0x01);
    *p = 0x5A;
    outb(0x3CE, 4);                     /* the first one's byte, the second's */
    outb(0x3CF, 0);
    first = *p;
    outb(0x3CF, 1);
    second = *p;
    outb(0x3CF, 0);
    outb(0x3C5, 0x0F);
    *p = 0;
    return first == 0x5A && second == 0;
}

/* the chosen mode on the hardware (Enable; a switch back in 386 Enhanced
   mode) */
void svga_hw_enable(void)
{
    choose();
    if (!vbe_mode) {
        int10(0x0012, 0, 0, 0);
        set_palette();
        return;
    }
    int10r(0x4F02, vbe_mode | (pk_lfb ? 0x4000 : 0), 0, 0);
    pk_bank_reset();
    if (!pk_mode) {
        if (scr_w == 800 && scr_h == 600 && !planes_work())
            int10(0x006A, 0, 0, 0);
        set_palette();
        return;
    }
    if (pk_bpp == 8) {
        outb(0x3C6, 0xFF);
        pk_dac(0, 256);
    }
}

int pk_getcolortable(int i, DWORD __far *out)
{
    if (pk_bpp == 8) {
        if (i < 0 || i > 255)
            return 0;
        *out = RGB(pk_pal[i][2], pk_pal[i][1], pk_pal[i][0]);
        return 1;
    }
    if (i < 0 || i > 15)
        return 0;
    *out = index_rgb(i);
    return 1;
}

/* ---- the palette functions (DDK: a palette device exports them) ----

   The DDK's reference pages give their buffers as LPRGBQUAD, but Windows
   3.1's GDI hands SetPalette and takes from GetPalette entries of red,
   green, blue and a flags byte, a PALETTEENTRY's order (probe SV1 on this
   driver, tests/svga.sh: with blue first, GetSystemPaletteEntries showed
   static entry 1 as 000080h and 246 as F0FBFFh, the components turned
   round); the DDK's own table of the static colours is in that order too.
   (pk_pal keeps the hardware's copy as RGBQUADs.) */

/* VOID SetPalette(nStartIndex, nNumEntries, lpPalette) */
void EXPORT SetPalette(WORD start, WORD n, BYTE __far *pal)
{
    WORD i;
    if (!pk_mode || pk_bpp != 8 || !pal || start > 255)
        return;
    if (n > 256 - start)
        n = 256 - start;
    for (i = 0; i < n; i++) {
        pk_pal[start + i][2] = pal[4 * i];
        pk_pal[start + i][1] = pal[4 * i + 1];
        pk_pal[start + i][0] = pal[4 * i + 2];
        pk_pal[start + i][3] = 0;
    }
    pk_near_reset();
    if (enabled)
        pk_dac(start, n);
}

/* VOID GetPalette(nStartIndex, nNumEntries, lpPalette) */
void EXPORT GetPalette(WORD start, WORD n, BYTE __far *pal)
{
    WORD i;
    if (!pal || start > 255)
        return;
    if (n > 256 - start)
        n = 256 - start;
    for (i = 0; i < n; i++) {
        pal[4 * i] = pk_pal[start + i][2];
        pal[4 * i + 1] = pk_pal[start + i][1];
        pal[4 * i + 2] = pk_pal[start + i][0];
        pal[4 * i + 3] = 0;
    }
}

/* void SetPalTrans(lpIndexes): the translation table (dpPalColors
   entries) and its inverse; NULL the identity */
void EXPORT SetPalTrans(WORD __far *idx)
{
    int i;
    pk_xid = 1;
    for (i = 0; i < 256; i++)
        pk_ixlat[i] = (BYTE)i;
    for (i = 0; i < 256; i++) {
        BYTE p = (BYTE)(idx ? idx[i] : i);
        pk_xlat[i] = p;
        if (p != i)
            pk_xid = 0;
    }
    if (!pk_xid) {
        /* ambiguities: the lowest logical index wins (DDK: the driver's
           choice) */
        for (i = 255; i >= 0; i--)
            pk_ixlat[pk_xlat[i]] = (BYTE)i;
    }
}

/* void GetPalTrans(lpIndexes) */
void EXPORT GetPalTrans(WORD __far *idx)
{
    int i;
    if (!idx)
        return;
    for (i = 0; i < 256; i++)
        idx[i] = pk_xlat[i];
}

/* VOID UpdateColors(wStartX, wStartY, wExtX, wExtY, lpTranslate): every
   pixel of the rectangle (on the screen) through the table */
void EXPORT UpdateColors(WORD x, WORD y, WORD w, WORD h, WORD __far *tr)
{
    static BYTE row[1920];
    SURF S;
    WORD i, j;
    if (!pk_mode || pk_bpp != 8 || !tr || !enabled)
        return;
    if (x >= (WORD)scr_w || y >= (WORD)scr_h)
        return;
    if (w > (WORD)scr_w - x)
        w = (WORD)scr_w - x;
    if (h > (WORD)scr_h - y)
        h = (WORD)scr_h - y;
    S.screen = 1;
    scr_begin(x, y, x + w, y + h);
    for (j = 0; j < h; j++) {
        pk_scr_read(y + j, x, w, row);
        for (i = 0; i < w; i++)
            row[i] = (BYTE)tr[row[i]];
        pk_scr_write(y + j, x, w, row);
    }
    scr_end();
}
