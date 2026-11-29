# SVGA.DRV and the Display applet: handover (2026-11-28)

The user's request: a Super VGA display driver on VBE (any card;
DOSBox's and DOSBox-X's `svga_s3`), 4/8/15/16/24 bits, 640x480 up to
1920x1080 (every VBE mode the card lists), banked (Standard mode, 286)
and linear frame buffer (386 Enhanced); GDI's palette manager for 256
colours; DOS boxes (full screen, windowed) in both modes; a Display
Control Panel applet (a w16 extension) that changes the mode, tests it
and restarts. VGA.DRV stays the default.

Where things are: `drivers/svga/README.md` (the driver, its design and
status), ARCHITECTURE.md 6.10 (scope), 11.14 (GDI's palette manager),
14.8 (the applet), `tests/svga.sh` (header), boot-test cases `svga`,
`svgatree`, `svgados`, `svgacpl` (tests/boottest.sh header).

## Done

- SVGA.DRV: VGA.DRV's sources with `SVGA` defined (VGA.DRV's code
  unchanged: checked by disassembly) plus `drivers/svga/`. Every listed
  mode boots Windows 3.1's own GDI and USER: Standard mode up to
  1920x1080 at 8, 15, 16, 24 bits; 386 Enhanced mode (linear frame
  buffer); DOSBox 0.74. 640x480x4 is VGA.DRV pixel for pixel; 800x600x4
  equals Windows 3.1's SUPERVGA.DRV pixel for pixel (its resources linked
  into ours for the comparison).
- 256 colours as the DDK's palette device. Found with 3.1's GDI on the
  driver: GetPalette/SetPalette buffers are R, G, B, flags (not the
  RGBQUADs the DDK's pages name).
- GDI: `gdi/pal.c`, the palette manager (11.14); DIB colour tables as
  16-bit indexes to a palette device; PALETTEINDEX/PALETTERGB resolved.
- USER: SelectPalette's foreground rule, WM_PALETTECHANGED from
  RealizePalette, WM_QUERYNEWPALETTE at activation (palette devices
  only); LoadIcon's copy of a device-format icon kept whole (a 16-colour
  icon is bigger as a 256-colour device's: the tree faulted in DrawIcon at
  8 bits).
- WIN386's VDD: a DOS VM getting the display from Windows has its BIOS
  set its mode (BDA kept) before its VGA state goes back: undoes the
  Super VGA mode's extended registers. The driver sets its mode again at
  INT 2Fh 4002h.
- DISPCPL.CPL (14.8).
- tests/cpucheck.py (branch w16-286, not in master yet) finds no 386
  instruction in SVGA.DRV, DISPCPL.CPL, GDI.EXE, USER.EXE.

## Test state (2026-11-28, after merging master)

Full run on installation-05 (`tools/remote-test.sh`): make test passes;
boot test 218 ok, 3 failing: `svgatree@640x480x8` (GetDIBits of
non-palette pixels: since left out; svgatree passes on the rerun),
`lzexpand` (part quirks: eof, zero, long matches) and `bigmem` (its
reference run refe, all of Microsoft's: TK63 did not end). Both failed
the same way on a rerun; neither runs anything this branch changed
(bigmem-refe is Windows 3.1 alone), so they were not chased here: worth
a run on master.
New cases: `svga` (all parts), `svgados` (std, e386), `svgacpl` pass;
`svgatree` passes in 800x600x16, 1024x768x24, 1280x720x8, 1920x1080x16.

## Not done / next

- 1024x768 and larger with 16 colours (planar with banking).
- Large fonts (120 dpi): w16 has no 8514-resolution fonts.
- RLE GetDIBits from packed bitmaps (returns 0).
- Microsoft's VDDVGA with a Super VGA mode (no VBE mode reset there).
- A 256-colour reference driver of 3.1's own does not run in DOSBox; the
  packed modes are checked against 3.1's GDI/USER behaviour only.
