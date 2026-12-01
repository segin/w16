# w16 Super VGA display driver (`SVGA.DRV`, module `DISPLAY`)

w16's own Super VGA driver for Windows 3.1, on the VESA BIOS Extensions
(VBE 1.2 and 2.0), so it runs on any card with a VBE BIOS (DOSBox's and
DOSBox-X's `svga_s3` included). Like every w16 driver it is a genuine
Windows 3.1 display driver (ARCHITECTURE.md 6.7): the GDI device driver
interface as the Windows 3.1 DDK documents it, no w16-only interface; it
boots Windows 3.1's own GDI and USER in every mode below. `make` builds
`build/dos/SVGA.DRV` and puts it in the install tree beside VGA.DRV;
VGA.DRV stays the default (`display.drv=vga.drv`), and the Display applet
(`DISPCPL.CPL`, `shell/cpl/display`) switches between them.

## The modes

Chosen at Enable from SYSTEM.INI `[svga]` (w16's own section; the Display
applet writes it):

| Key | Default | |
|---|---|---|
| `Width`, `Height` | 640, 480 | the resolution, up to 1920 x 1080 |
| `BitsPerPixel` | 8 | 4, 8, 15, 16 or 24 |
| `LinearFrameBuffer` | 1 | 0: the banked windows also in 386 Enhanced mode |

The VBE mode list (function 00h) is searched for a graphics mode of that
size whose memory model and depth fit (function 01h): 4 bits, planar
(memory model 3) and within one 64K window per plane (800 x 600: 100 bytes
a line), or 640 x 480 through the BIOS's mode 12h, VGA.DRV's own; 8 bits
packed (model 4); 15 bits (a 15-bit mode, or a 16-bit one whose green
field has 5 bits); 16 bits; 24 bits (a 24-bit mode, else a 32-bit one: the
bitmaps keep 24 bits, the screen's pixels a fourth byte of 0). Any size the
BIOS lists works: DOSBox-X offers 640 x 480, 800 x 600, 1024 x 768,
1152 x 864, 1280 x 720, 1280 x 800, 1280 x 960, 1280 x 1024, 1360 x 768,
1366 x 768, 1400 x 1050, 1440 x 900, 1600 x 900, 1680 x 1050 and
1920 x 1080 with `allow high definition vesa modes=true` and enough
`vmemsize`. A mode that is missing, does not fit the card's memory, or
needs a frame buffer it cannot map falls back to 640 x 480 with 16
colours (VGA.DRV's mode).

**Memory access.** The planar modes are drawn by VGA.DRV's code. The
packed modes reach the screen a span at a time: the byte offset
`y * pitch + x * bytes` (32 bits: a 1920 x 1080 screen at 24 bits is 6
MB) is split into a window position and an offset in the window (VBE
function 05h, through INT 10h from protected mode; any granularity; a
line may cross from one window position to the next anywhere, even inside
a pixel; separate read and write windows are used when the BIOS has
them), or, in 386 Enhanced mode with VBE 2.0, into one of the 64K
selectors the driver sets over the linear frame buffer (DPMI 0800h, 0000h,
0007h, 0008h; no BIOS call then). A granularity that is a power of two
splits the offset with shifts (any other with a division). With one
window for reading and writing, a copy from the screen to the screen goes
a band of lines at a time through a buffer the size of the window (a
GMEM_SHARE block taken at Enable), so the window moves a few times a band
instead of twice a line (in Standard mode on an 80286 every move is a
return to real mode). The VBE calls that take a buffer (00h,
01h) go through DPMI 0300h with a GlobalDosAlloc buffer: neither DOSX nor
WIN386 translates their ES:DI. Only 286 instructions (Standard mode on an
80286, banked: `tools/cpucheck.py` on the w16-286 branch finds none).

## How it is built

`SVGA.DRV` is VGA.DRV's sources (`drivers/vga/*.c`, `entry.asm`) compiled
again with `SVGA` defined, plus this directory, linked with VGA.DRV's
resources (`svga.lnk`: VGA.DRV's exports and the palette device's five).
With `SVGA` defined the screen's size is a variable (`SCR_W`, `SCR_H`,
`SCR_WB`), a colour value is a 32-bit pixel (`PIXV`), and in a packed mode
(`pk_mode`) the drawing primitives of the VGA code hand packed surfaces
to the `pk_` functions here: their clipping, text layout and emboldening,
styled lines, scan-line rules, the cursor's queue, trail and exclusion,
DIB formats, bands and RLE decoding stay the VGA code's. VGA.DRV's own
build is unchanged by it (the same code; only the order of its
uninitialised data moved).

- `svga.h` - what the VGA sources see of this driver.
- `vbe.c` - VBE, the mode choice, the GDIINFO, Enable's hardware set-up,
  the palette exports (SetPalette 22, GetPalette 23, SetPalTrans 24,
  GetPalTrans 25, UpdateColors 26).
- `pkscr.c` - packed surfaces, pixels and colours, the screen's memory.
- `pkblt.c` - BitBlt's transfers (every ROP3; mono <-> colour), fills,
  pixels, scan lines, ScanLR, text rows.
- `pkobj.c` - ColorInfo, RealizeObject (pens, brushes).
- `pkdib.c` - DIB conversions for DeviceBitmapBits and SetDIBitsToDevice.
- `pkcur.c` - the cursor's images, SaveScreenBitmap.
- `svgaasm.asm` - DPMI and BIOS calls.

## The device as GDI sees it

GDIINFO: VGA.DRV's, with the resolution, the bits and planes (1 plane of
8, 16 or 24 bits in the packed modes), the size in millimetres scaled
from VGA's 208 x 156 at 640 x 480 (so the pixel and the mapping modes'
ratios stay VGA's), 96 dpi. dpNumColors 20 (the reserved colours) at 256
colours, -1 above (UNVERIFIED: what 3.1's hi-colour drivers said).

**256 colours** is a palette device as the DDK's "Color Palettes"
describes: RC_PALETTE, dpPalColors 256, dpPalReserved 20, dpPalResolution
18; the 20 static colours at 0-9 and 246-255 with the DDK's values (black
the complement of white); a colour index from GDI (`0xFF00iiii`) is kept
in the physical colour and translated through the translation table
(SetPalTrans) when used; an RGB matches the nearest static colour; a solid
brush of an RGB takes VGA.DRV's dither of its 16 colours, each the static
entry of the same colour (so the desktop looks as on VGA); DIBs' colour
tables are 16-bit palette indexes (DeviceBitmapBits: the bitmap's own;
SetDIBitsToDevice: physical), a 24-bit DIB's colours the nearest entries
(the DDK has the driver ask GDI's DeviceColorMatch; this driver matches with
its own copy of the palette: the same choice); getting bits, lpTranslate
maps the bitmap's indexes to the DIB's. An 8-bit table that holds no
palette indexes (an entry past 255, or all 256 entries 0) means the DIB's
values are the device's own: 3.1's GDI stretches a bitmap for StretchBlt
(this driver has none) by getting its bits as an 8-bit DIB with an
identity translation and setting the stretched bits with a header whose
table it never filled (observed: the caller's stack as it was); read as
indexes, every stretched picture was black (Win32s's icons in 7-Zip's
file list, made with StretchBlt). Between the screen and memory
bitmaps BitBlt translates through the table and its inverse.

**15, 16, 24 bits**: every RGB has its own pixel (each field's precision;
the VBE mode's field sizes and positions); brushes are solid; DIBs' tables
are RGB; GetDIBits in 1, 4 or 8 bits gives black and white, VGA's 16
colours or a 3-3-2 table.

**Monochrome bitmaps** take a colour's physical form with its pixel kept
beside its black or white (bit 24), as VGA.DRV keeps the index: a
colour-to-monochrome BitBlt compares the source's pixels with the
background colour, and GDI realizes that colour for the monochrome
destination. Until 2026-12-01 the pixel was dropped there, so no pixel
matched and every mask came out black; and Pixel's answer for a
monochrome bitmap was VGA's form, which ColorInfo read as black (Win32s
copies an icon's mask with GetPixel and SetPixel). SV1's image-list
section checks both, with the mask BitBlts, icons and stretching, at
every depth.

**The cursor** is a software cursor with VGA.DRV's exclusion and trail
(cursor.c): each image ANDs and XORs every bit of the screen's pixels; the
screen under each of the trail's seven images is kept in a fixed far data
segment (interrupt time). **SaveScreenBitmap** keeps the screen under a
menu in a global block in the screen's format (0 when it cannot have the
memory: USER then draws again).

## Screen switches

Standard mode: GDI's Disable puts the screen in text mode (mode 3) for a
DOS program and Enable sets the mode again, as VGA.DRV. 386 Enhanced mode:
the driver hooks INT 2Fh as VGA.DRV (4000h, 4001h/4002h); at 4002h it sets
its mode again through the BIOS (the VDD gives back the VGA's registers
only) and has USER repaint. w16's VDD (`win386/vmm/vdd.c`) lets a DOS VM's
BIOS set its mode again before the VM's saved VGA state is written back
when the display comes from Windows, which undoes a Super VGA mode's
extended registers (Microsoft's VDDVGA does not: with it a full-screen DOS
box after a Super VGA mode is UNVERIFIED). Windowed DOS boxes are drawn by
the grabber through GDI, at any depth.

## Fonts

Small fonts (96 dpi, the VGA set: VGASYS, VGAFIX, VGAOEM and the "E" fonts)
at every resolution. Large fonts (120 dpi, 3.1's 8514 set) are not
done: w16 has no 120-dpi raster fonts yet (ARCHITECTURE.md 6.9), and the
Display applet offers small fonts only.

## Tests

`tests/svga.sh` (header: options) boots a mode in DOSBox-X (`svga_s3`, 16
MB, its HD modes) or DOSBox 0.74 and checks the screen's size, with the
probe SV1 (`tests/apps/sv1.c`: device caps, colours, raster operations,
DIBs, the palette manager) run from WIN.INI; `-X` runs an input script.
Boot-test cases (`tests/boottest.sh`): `svga` (Windows 3.1's own GDI and
USER on SVGA.DRV in modes up to 1920 x 1080 at 8, 16 and 24 bits, Standard
and 386 Enhanced mode, DOSBox 0.74; 640 x 480 x 4 identical to w16's
VGA.DRV, 800 x 600 x 4 identical to Windows 3.1's own SUPERVGA.DRV, both
0 pixels), `svgatree` (w16's tree on SVGA.DRV: the screens, and SV1's
log identical to the one under Windows 3.1's GDI and USER in the same
mode), `svgados` (DOS boxes: the MS-DOS Prompt in Standard mode,
full-screen and windowed in 386 Enhanced mode under w16's WIN386),
`svgacpl` (the Display applet: the mode list, the test pattern, OK and
the restart in the chosen mode).

## UNVERIFIED and not done

- No 3.1 256-colour or hi-colour driver runs in DOSBox (3.1's V7VGA, 8514
  and XGA drivers need their hardware), so the packed modes' pixels have
  no Windows 3.1 reference; their behaviour toward GDI is checked with
  3.1's own GDI and USER (SV1, the screens).
- 1024 x 768 and larger with 16 colours (planar, more than one 64K window
  a plane); VBE's packed 4-bit modes.
- Large fonts (above).
- GetDIBits in RLE from a packed bitmap returns 0.
- The VBE 2.0 protected-mode interface (function 0Ah) is not used: every
  window move is an INT 10h.
