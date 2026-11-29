# SVGA.DRV performance audit triage

An outside, read-only performance audit (written by another AI model; not
in the repository) of SVGA.DRV's packed-pixel code (`drivers/svga/`:
pkscr.c, pkblt.c, pkcur.c, pkdib.c, pkobj.c) and the VGA sources it
shares (`drivers/vga/text.c`, `output.c`), in Standard mode (banked VBE
windows, also on an 80286) and 386 Enhanced mode (the linear frame
buffer). Ten findings, S1-S10. Each was checked against the code
(master b4dc139) and, where a phase could show it, measured; this file
has the verdicts and what was done.

Verdicts: **WORTHWHILE** (real and measurable: fixed), **NOT-WORTHWHILE**
(real but negligible, or not worth its complexity: left), **FALSE** (the
code does not do that), **PARTLY** (each part's verdict in its row). The
audit's line numbers were close; its costs were mostly right in kind. Two
things it did not see weighed as much as its findings: every screen and
memory-bitmap copy was `rep movsb` (memcpyf), and in the large model the
"near" DGROUP buffers it names are reached through far pointers, so the
byte loops reloaded ES for every operand.

## How it was measured

VX16 (`tests/apps/vx16.c`, ARCHITECTURE.md 12.14) on w16's tree with
SVGA.DRV (`tests/vx16run.sh`, `VX16_SVGA=WxHxBITS`: DOSBox-X, svga_s3,
16 MB), `DROPIN_CYCLES="fixed 60000"` (the instructions, not the host's
load), 4 s a phase, installation-05. Each mode in three set-ups: Standard
mode (banked), 386 Enhanced mode with `[svga] LinearFrameBuffer=0`
(banked), 386 Enhanced mode with the linear frame buffer. Before: master's
SVGA.DRV dropped into the same tree. New phases for this audit: ttext,
hatch, invert, mono, dib24, cursor; `count=N` for a fixed amount of
drawing. DOSBox's S3 BIOS has one window (read and write) with a 64K
granularity. At fixed cycles a window move costs only the instructions
of the reflection to real mode; on an 80286 in Standard mode each is a
processor reset (DOSX: CMOS shutdown code 0Ah), far dearer than here.

Correctness: every screen the same pixel for pixel. tests/svga.sh with
master's driver and the new one (`-D`) in 640x480x8, 800x600x16,
1024x768x24, 800x600x15, 1280x1024x8, 640x480x4 and 800x600x4, under
Windows 3.1's GDI and USER and under the tree, Standard and 386 Enhanced
mode, banked and linear: 0 pixels differ in all 35 screens, SV1's logs
equal (under 3.1's GDI only its `~` values differ, which are 3.1's own
uninitialised translation table and differ between two runs of the same
driver). VX16's drawing phases with count=5 (text, ttext, textdx, fill,
hatch, invert, line, scroll, blt, mono, dib, dib24, stretch, cursor), the
screen taken at the end: 0 pixels differ in 640x480x8, 800x600x16,
1024x768x24 and 800x600x15, each in the three set-ups. VGA.DRV's build is
byte for byte master's. tools/cpucheck.py: no 386 instruction.

## Findings

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| S1 | WORTHWHILE | (1) `scr_at` divided the offset by `pk_gran` with the compiler's `__U4D` and multiplied back (`__U4M`) on every span, pixel and cursor row; with a 64K granularity the divisor's high word is 1, so `__U4D` takes its shift-and-subtract path (32 rounds). Also, not in the audit: `pk_scr_raw` made two `__U4M` calls a span for `y * pitch + x * bytes`. (2) Confirmed: with one window (DOSBox's S3), `pk_blt` read a line and wrote a line, so whenever source and destination were in different window positions it moved the window twice a line. VX16's scroll (512 x 300, 16 lines up) at 1024x768 in 32-bit pixels: 16 lines a window position, so every line of the copy, 600 moves a scroll; at 640x480x8 about a sixth of the lines. | Power-of-two granularities split the offset with 16-bit shifts (`gshift`, from `pk_bank_reset`); any other keeps the division. `pk_mulw` (one MUL) for the offsets. Screen-to-screen SRCCOPY: `pk_scr_move`, a band of lines at a time through a buffer the window's size (GlobalAlloc GMEM_SHARE at Enable, only with one window), read whole then written, bottom first when moving down: about 6 window moves for each 32 lines of that scroll instead of 64 (analysis; the scroll phase: 40 -> 272, 6.8x, Standard mode). Without the buffer (no memory, two windows, the frame buffer) a line at a time as before. | 726925f |
| S2 | WORTHWHILE | All three parts real. `pk_put_row` tested bits one by one for "any", read the whole row back, stored each lit pixel with a far `memcpyf` call, wrote the row back; with an opaque background text_out first filled the box (`fill_solid`), so each text row was written, read and written again. | text.c (SVGA only): on a packed colour surface with OPAQUE the box is not filled; `pk_put_row` builds background and glyphs in one row and writes it once (every box pixel is in a row: the chunks cover it). Transparent: only the span from the first lit pixel to the last is read and written (bytes of 0 bits skipped whole). `stamp`: lit pixels stored directly, by pixel size. text 752 -> 1408, ttext 880 -> 1528 (640x480x8 Standard), 2.8x and 1.8x at 1024x768x24. | 726925f |
| S3 | PARTLY: (1)-(4) WORTHWHILE; "rep stosw straight into the screen" not needed | (1) Solid fills built the row and copied it to the screen line by line (fine), but a screen-to-screen SRCCOPY went screen -> `sbuf` -> screen, and on a 32-bit screen through 32 -> 24 -> 32-bit conversion on every line. (2) Real: `pk_scr_write` expanded the same 24-bit row to 32 bits again on every line of a fill. (3) Real: the solid-brush scan of 8 x 8 x B bytes with `i % B` (a DIV a byte) ran on every BitBlt and PatBlt. (4) Real: a monochrome source went through `mono_get` (long arithmetic a pixel) and a `pk_pix_store` call a pixel. | (1) `pk_scr_move` in the screen's own format; a memory bitmap's line straight to or from the screen when nothing is translated. (2) `pk_scr_fill`: a fill that does not read the screen (any ROP without D) makes its row and the 32-bit conversion once. (3) `PBF_SOLID` set by realize_brush (the same test, once; not for monochrome patterns). (4) `mono_get` a byte at a time when the whole span is inside the segment (else as before), the expansion without calls. Copies a word at a time (`pk_movs`); 24/32-bit conversion in assembly (`pk_to32`, `pk_from32`: the C loop with two far pointers reloaded ES for each byte). fill 180 -> 1260 (7.0x) at 1024x768x24, 764 -> 2412 at 640x480x8; blt 1716 -> 5008; mono 156 -> 548. A fill straight into the screen with `rep stosw` would save one row copy a line, which is now cheap: not done. | 726925f |
| S4 | WORTHWHILE | Confirmed: a diagonal line's pixel went `pk_pixel` -> `pk_row_put` -> `pk_scr_write` -> `pk_scr_raw` (2 x `__U4M`) -> `scr_copy` -> `scr_at` (`__U4D`, `__U4M`) -> `memcpyf`; a vertical line was `pk_fill` with the same chain each line. | `pk_scr_pixel`: one offset, `scr_copy` of the pixel's bytes (read only when the ROP uses the screen). Vertical lines through `pk_scr_fill` (one row, the offset stepped by the pitch). line 364 -> 1076 (Standard), 736 -> 1232 (frame buffer), 640x480x8. | 726925f |
| S5 | WORTHWHILE | Confirmed: two `pk_scr_raw` a row (64 offset computations with the division an image, up to seven images with a trail), and the mask loop worked every bit of every pixel with `i * B`. | The offset work went with S1. The mask loop takes the masks a byte at a time and passes over bytes that keep the screen (AND all 1s, XOR 0). Interrupt time: still only its own buffers (`crow`, `cursave`), the window state as before (the cursor draws only when no drawing is under way). cursor 2144 -> 7104 (640x480x8 Standard). | 726925f |
| S6 | WORTHWHILE | Real: 8 far `memcpyf` calls a row for the rotation. | Two copies. hatch 396 -> 656 (with S9 and the copies). | 726925f |
| S7 | PARTLY: put/get WORTHWHILE; `pk_dib_write`, `pk_dib_read` NOT-WORTHWHILE | `pk_put_pixels`/`pk_get_pixels` called `pk_pix_store`/`pk_pix_load` a pixel: real. `pk_dib_write`'s switch a pixel is real but small beside the `pk_pix_rgb`/`rgb_index` call each pixel makes (GetDIBits only); `pk_dib_read`'s 1/4-bit re-reads of the row byte are a few instructions a pixel. | A loop for each pixel size in put/get. dib 114 -> 146 (with the copies). The other two left. | 726925f |
| S8 | WORTHWHILE | Real: on a cache miss 256 calls of `dist` with each entry's RGB packed and unpacked. Measured with VX16 dib24 (a 40 x 30 DIB of many colours; nearly every pixel misses the 64-entry cache). | The distance inline from the components (the same sums, the same first-best choice). dib24 at 640x480x8: 25 -> 36 calls in 8 s. A 24-bit DIB on the palette device is still about 13,000 instructions a pixel (the cache, not this loop): left. | 726925f |
| S9 | PARTLY: WORTHWHILE; "near pointers" FALSE | The buffers are DGROUP's, but in the large model the parameters were far pointers: every byte reloaded ES for each operand (up to three loads a byte, 17 cycles each in protected mode on a 286). | `pk_rop`, `stamp` and their buffers (`dbuf`, `sbuf`, `pbuf`, `mbits`, the pixel temporaries) near; DSTINVERT, NOTSRCCOPY, SRCINVERT, SRCAND, SRCPAINT, PATINVERT a word at a time. invert 244 -> 528. | 726925f |
| S10 | PARTLY: the solid flag WORTHWHILE (S3 (3)); the rest NOT-WORTHWHILE | realize_brush runs once a realization (w16's GDI realizes a brush once for a DC until the brush or device changes: gdi/dc.c), about 72 short copies; the dither of a solid hi-colour brush makes its monochrome rows, which a monochrome destination uses: not waste. | `PBF_SOLID` set here. Rotation left. | 726925f |

## Not in the audit

- GDI's StretchBlt on a packed-pixel bitmap calls the driver's BitBlt
  once a pixel (gdi/blt.c `stretch_blt`'s fallback: VGA.DRV has no
  StretchBlt; P7 of the GDI audit left it, as VGA never takes that path):
  VX16 stretch 12 in 4 s in every packed mode, unchanged. A GDI matter.
- A 24-bit DIB on the palette device: 64 cache entries with a weak hash;
  most pixels of a photograph search all 256 entries (above, S8).

## svgatree's lost dib24 section

Known flaky on master: one side's SV1 log ended before the dib24 section.
The logs that failed (e.g. 1920x1080x16, the tree's side: 120 of 222
lines) stop in the middle of the ROP section: dropin.sh took the
screenshot once the screen had been still for 5 seconds and ended
DOSBox (`== shot: after 12 s (settled)`), while SV1's ROP and DIB
sections, which draw only into a memory bitmap, were still running. Now
SV1 makes `C:\SV1.END` at its end, tests/svga.sh passes `-W SV1.END`, and
dropin.sh's settling with `-W` waits for those files (372f315).

## Before and after

VX16 calls in 4 s (dib24: in 8 s), master's driver -> this one; Std:
Standard mode, banked; banked 386 and LFB 386: 386 Enhanced mode with the
windows or the linear frame buffer. DOSBox-X at fixed 60,000 cycles.

| phase | 640x480x8 Std | 640x480x8 banked 386 | 640x480x8 LFB 386 | 800x600x16 Std | 800x600x16 banked 386 | 800x600x16 LFB 386 | 1024x768x24 Std | 1024x768x24 banked 386 | 1024x768x24 LFB 386 |
|---|---|---|---|---|---|---|---|---|---|
| text | 752 → 1408 (1.9×) | 724 → 1372 (1.9×) | 808 → 1432 (1.8×) | 508 → 1020 (2.0×) | 500 → 1000 (2.0×) | 572 → 1040 (1.8×) | 312 → 864 (2.8×) | 308 → 848 (2.8×) | 332 → 872 (2.6×) |
| ttext | 880 → 1528 (1.7×) | 872 → 1524 (1.7×) | 900 → 1528 (1.7×) | 756 → 1356 (1.8×) | 752 → 1344 (1.8×) | 796 → 1364 (1.7×) | 552 → 1004 (1.8×) | 548 → 996 (1.8×) | 572 → 1012 (1.8×) |
| fill | 764 → 2412 (3.2×) | 752 → 2316 (3.1×) | 1124 → 2612 (2.3×) | 844 → 2200 (2.6×) | 824 → 2080 (2.5×) | 1120 → 2368 (2.1×) | 180 → 1260 (7.0×) | 180 → 1176 (6.5×) | 204 → 1340 (6.6×) |
| hatch | 396 → 656 (1.7×) | 392 → 644 (1.6×) | 472 → 664 (1.4×) | 332 → 456 (1.4×) | 328 → 448 (1.4×) | 368 → 460 (1.2×) | 128 → 204 (1.6×) | 124 → 200 (1.6×) | 136 → 204 (1.5×) |
| invert | 244 → 528 (2.2×) | 240 → 524 (2.2×) | 292 → 544 (1.9×) | 160 → 328 (2.0×) | 160 → 324 (2.0×) | 176 → 332 (1.9×) | 60 → 128 (2.1×) | 60 → 124 (2.1×) | 64 → 128 (2.0×) |
| line | 364 → 1076 (3.0×) | 356 → 1016 (2.9×) | 736 → 1232 (1.7×) | 352 → 1000 (2.8×) | 340 → 904 (2.7×) | 712 → 1172 (1.6×) | 316 → 884 (2.8×) | 292 → 724 (2.5×) | 612 → 1108 (1.8×) |
| scroll | 260 → 752 (2.9×) | 232 → 724 (3.1×) | 384 → 780 (2.0×) | 172 → 460 (2.7×) | 148 → 436 (2.9×) | 236 → 472 (2.0×) | 40 → 272 (6.8×) | 36 → 252 (7.0×) | 44 → 280 (6.4×) |
| blt | 1716 → 5008 (2.9×) | 1676 → 4688 (2.8×) | 2528 → 5524 (2.2×) | 1324 → 4108 (3.1×) | 1292 → 3824 (3.0×) | 1768 → 4492 (2.5×) | 520 → 976 (1.9×) | 508 → 936 (1.8×) | 584 → 1004 (1.7×) |
| mono | 156 → 548 (3.5×) | 156 → 544 (3.5×) | 160 → 552 (3.5×) | 120 → 468 (3.9×) | 120 → 460 (3.8×) | 120 → 468 (3.9×) | 108 → 348 (3.2×) | 104 → 340 (3.3×) | 108 → 348 (3.2×) |
| dib | 114 → 146 (1.3×) | 114 → 146 (1.3×) | 118 → 146 (1.2×) | 145 → 184 (1.3×) | 144 → 183 (1.3×) | 149 → 185 (1.2×) | 121 → 161 (1.3×) | 120 → 160 (1.3×) | 124 → 161 (1.3×) |
| dib24 | 25 → 36 (1.4×) | - | - | 1807 → 2053 (1.1×) | - | - | - | - | - |
| cursor | 2144 → 7104 (3.3×) | 2064 → 6528 (3.2×) | 2992 → 7664 (2.6×) | 1888 → 6096 (3.2×) | 1808 → 5472 (3.0×) | 2560 → 6656 (2.6×) | 1520 → 4784 (3.1×) | 1456 → 4192 (2.9×) | 1968 → 5280 (2.7×) |

At 1024x768x24 DOSBox's S3 evidently gives a 32-bit mode (the bitmaps
keep 24 bits): master's 300 x 200 fill ran at a fifth of the 16-bit
rate for half again the bytes, now at about 0.6 of it; fill and scroll
gained most there (the per-line conversions gone).

## Tests

- `make -j8` clean; tools/cpucheck.py on SVGA.DRV, DISPCPL.CPL and
  svgaasm.asm: 0 problems.
- installation-05 at 372f315 (`tools/remote-test.sh`): make test passes;
  boot-test cases svga (all parts), svgatree (5 modes), svgados,
  svgacpl, gdiread, gdi, gdik, gdidib, gdiconv, gdifont, usergdi,
  gdiaudit, vga, vgaall, vgaboot, tree, treek386, writefonts, cplclick,
  control: 21 ok, 0 failures. svgatree's ten SV1 logs all complete (222
  or 557 lines, both sides).
- The pixel comparisons above (tests/svga.sh with `-D`, VX16 count=5).
- Full boot test at 06fba74 on installation-05: 225 ok, 1 failure,
  lzexpand (quirks: eof, zero, long matches), known on master and
  untouched here.
