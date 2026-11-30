# Control Panel applets: second audit triage

An outside, read-only correctness and 80286 performance audit of
`shell/cpl/` (MAIN.CPL, CPWIN386.CPL, DISPCPL.CPL and the shared
helpers; not in the repository) listed 1 Critical, 4 High, 7 Medium, 4
Low and 4 performance findings (C1, H1-H4, M1-M7, L1-L4, P1-P4 here, in
its order). Each one was checked against the code and, for anything
MAIN.CPL or CPWIN386.CPL shows, against Windows 3.1 black-box: scenarios
of `tests/cplscenarios.sh` run on the reference install with Microsoft's
MAIN.CPL and with w16's (INI files, screenshots, CP1's broadcast log,
C:\CMP.LOG, GDI's calls logged by GD2 with `REFRUN_GDLOG=1`, WinHelp's
requests logged by THELP). The Display applet is w16's own (ARCHITECTURE.md
14.8): it was judged on correctness, against SVGA.DRV's own mode checks
(drivers/svga/vbe.c), in DOSBox-X with VBELFB.COM (new,
`tests/dos/vbelfb.asm`), which makes the VESA BIOS's frame-buffer modes
look like VBE 2.0 modes with the frame buffer alone.

Verdicts: **REAL** (confirmed; fixed), **PARTLY**, **FALSE**,
**3.1-BEHAVIOUR** (3.1 does the same: kept), **HARDENING** (malformed or
impossible input; fixed when cheap), **ALREADY-FIXED**, **UNSURE**;
performance **WORTHWHILE** / **NOT-WORTHWHILE** (measured with
`REFRUN_CYCLES` / `DROPIN_CYCLES="fixed N"` and GetTickCount in a
throw-away instrumented build).

The earlier triages: the first MAIN.CPL audit (git history,
docs/notes/cpl-audit-triage.md at 950fc89) and
docs/notes/cpwin386-audit-triage.md.

Status: every finding has a verdict and is closed (2026-11-29). Commits:
tests and probes 474f036, DISPCPL.CPL 4f755c5, MAIN.CPL and the shared
helpers 3a15ee6 and 2c18b50, CPWIN386.CPL d293136, CONTROL.EXE 3d40cfe.

## Critical

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| C1 | REAL | enum_modes listed any mode with ModeAttributes bit 7 even when bit 6 says there is no window, in Standard mode too, where SVGA.DRV cannot use a frame buffer (vbe.c takes one only with WF_ENHANCED and [svga] LinearFrameBuffer); test_pattern then took window B when A was not writable, unchecked: segment 0 for a frame-buffer-only mode, dpmi_seg2sel(0), the interrupt vectors. Reproduced (boot-test part svgacpl@lfbstd with the old DISPCPL.CPL): with VBELFB.COM in Standard mode the old applet listed the 256-colour and direct-colour modes; Test on 800 x 600 x 256 set no mode (DOSBox-X logged no switch), drew no pattern, and neither the Display dialog nor its question came back. | The list takes only what the driver can draw: the frame buffer under its conditions, or a write window as the driver's windows() picks it (A or B, read and write, with segments). Test draws as the driver will: through the frame buffer (DPMI 0800h, 64K selectors, the mode set with bit 14) in 386 Enhanced mode, else the write window; a mode that cannot be set (4F02h) or reached gives the screen back at once. svgacpl@lfbstd: 2 modes listed (VGA, 800 x 600 x 16), the pattern, Windows back; svgacpl@lfb (386 Enhanced, frame buffer only): 800 x 600 x 256's pattern and the restart in it. | 4f755c5 |

## High

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| H1 | REAL | current(t) put another driver's [boot.description] in t; the list loop overwrote t; Current Display then showed the last mode's name, never the description or "Other". | Its own buffer. | 4f755c5 |
| H2 | PARTLY | GDI's calls on 3.1 (fnaddtt, fnaddttnc, fnadd; GD.LOG): AddFontResource("C:\WINDOWS\SYSTEM\EGA40WO0.FON") and ("C:\WINDOWS\SYSTEM\LIBSANS.FOT"); CreateScalableFontResource(0, "C:\WINDOWS\SYSTEM\LIBSANS.FOT", "LIBSANS.TTF", "C:\WINDOWS\SYSTEM") for a copy, (..., "C:\NEWFONTS\LIBSANS.TTF", NULL) without. w16 passed AddFontResource the bare name and no current path, with the current directory left in the source folder by the Add dialog (a file of the same name there is the one GDI would load). Orphans: w16 left a copied file in SYSTEM when GDI refused it (fnttfail: a .TTF with only a 'name' table: BROKEN.TTF stayed, 68 bytes), but 3.1 does not list such a file at all, so 3.1's failure path was not reachable. | 3.1's arguments, as logged. On a refusal the copy and the .FOT made for it are deleted (HARDENING). A .TTF is listed only with the tables a font is drawn from (cmap, glyf, head, hhea, hmtx, loca, maxp): fnttfail now lists nothing, as 3.1. | 3a15ee6 |
| H3 | REAL | fnadddeep: C:\AAAAAAAA\...\EEEEEEEE: COMMDLG shows "c:\...\dddddddd\eeeeeeee" in stc1; 3.1 listed Terminal there and wrote its full path into [fonts]; w16 said "No fonts found." | The directory from DOS (INT 21h 19h, 47h: cpl_curdir; COMMDLG changes it as one is chosen, w16's too). | 3a15ee6 |
| H4 | PARTLY | Size on disk: fnaddttnc (added without copying, Control Panel opened again): 3.1 "404 KB" (the .FOT and C:\NEWFONTS\LIBSANS.TTF), w16 "2 KB" (the guess missed it): REAL. Delete: 3.1 deletes SYSTEM's .FOT and .TTF of a copied font (fnremtt) but keeps C:\NEWFONTS\LIBSANS.TTF of one added without copying (fnaddttnc); the old guess's second try (the bare name through OpenFile's search) could reach a file of that name in the current directory or the PATH. | ttf_of reads the .FOT's resource 204 (the font file as CreateScalableFontResource got it): a bare name (a copy's) in the System directory first (after Add the current directory is the source's, holding a file of that name: fnremtt failed until then), else as GDI searches; Remove deletes the .TTF only beside its .FOT (UNVERIFIED: a .FOT naming the System directory's .TTF by full path). | 3a15ee6, 2c18b50 |

## Medium

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| M1 | REAL | test_pattern wrote up to 64K from each window position whatever WinSize said, and drew on when 4F02h failed. | WinSize (at most a segment) and WinGranularity as the BIOS gives them; 4F02h checked (C1). | 4f755c5 |
| M2 | HARDENING | The GlobalDosAlloc block (owned by the task that ran the applet) stayed in the DLL until CPL_EXIT; a second host task could use it after the first ended. | Taken and freed around each run of the dialog. | 4f755c5 |
| M3 | 3.1-BEHAVIOUR | envmown: SNAP's dump with 3.1's restart dialog up: the 386 Enhanced dialog is disabled (style 9CC800C0), the Virtual Memory dialog is not (94C800C0): 3.1's restart dialog is owned by the 386 Enhanced dialog, as w16's (GetParent(dlg)); same dump on w16. | None. | - |
| M4 | REAL | sample_of locked once per test and unlocked twice after the `break` for a .FOT or a vector font. | One unlock per lock. | 3a15ee6 |
| M5 | REAL | cphelpfn: 3.1 answers Add Fonts' Help with HELP_CONTEXT 0x1B5A; w16 nothing. Found with it: every w16 Help button asked HELP_KEY with the applet's name, which 3.1's CONTROL.HLP rejects ("Invalid keyword", fnhelp H0); 3.1 asks HELP_CONTEXT of "control.hlp": Color 1388h, Fonts 138Ah, Ports 138Ch, Keyboard 138Dh, Mouse 138Eh, Desktop 1390h, Add Fonts 1B5Ah, Settings 1F53h, Save Scheme 1F5Bh, Advanced 1F61h, Edit Pattern 1F62h, Define Custom Colors 1F63h, TrueType 1F64h; 386 Enhanced 77h, Virtual Memory 25Bh (cphelp, cphelpco, cphelpfn, cphelp386). | Those requests; Add Fonts' pshHelp handled in the hook. CONTROL.EXE's own requests (Contents, Search, HELP_QUIT) name "control.hlp" in lower case too (cphelpcp). | 3a15ee6, d293136, 3d40cfe |
| M6 | REAL | wnports (CP1's monitor): 3.1 sends WM_WININICHANGE "ports" on a port's Settings OK (changed or not; not on Cancel); on TrueType OK with a change "TrueType", "fonts", WM_FONTCHANGE (after the restart prompt; nothing when unchanged); after Add and Remove "fonts" before WM_FONTCHANGE. w16 sent only WM_FONTCHANGE. Found with it (fnttonly2): clearing Enable TrueType Fonts clears Show Only (disabled), so OK writes TTOnly=0 (w16 wrote 1); checking Enable again gives the box back as it was. | The broadcasts in 3.1's order; the Show Only box as 3.1. | 3a15ee6 |
| M7 | 3.1-BEHAVIOUR; ALREADY settled | The first MAIN.CPL audit's M3: a button pressed over the dialog and released outside leaves 3.1's box inverted too (msbtn). msbtn again: ok. | None. | - |

## Low

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| L1 | HARDENING (PermSwapSizeK); UNSURE (nports 0, PagingDrive) | A hand-made PermSwapSizeK=-1 showed "-1 KB". nports 0: the CPWIN386 triage's L1, still waiting for a 3.1 run with every serial port cleared (refrun has no serial setting). avail_kb adds the temporary swap file's size from PagingFile or the Windows directory, not PagingDrive: where 3.1 puts the file for PagingDrive alone is not observed, and w16's figures are its own calculation anyway (cpl-fonts-ports-handover.md). | A negative size read as 0; the rest left. | d293136 |
| L2 | HARDENING | cpl_windir/cpl_sysdir returned 0 with buf as GetWindowsDirectory left it when the path did not fit (a DOS path always fits). | buf emptied then. | 3a15ee6 |
| L3 | HARDENING | read_fontdir took any alignment shift (WORD overflow from 16) and fontdir_entry read 2 bytes of a 1-byte block. Only a damaged font file. | read_resource: shift at most 15, a resource at most a segment; len < 2 refused. | 3a15ee6 |
| L4 | 3.1-BEHAVIOUR | cphelp: 3.1's MAIN.CPL never sends HELP_QUIT; Control Panel does as it closes (w16's CONTROL.EXE too); fnhelp: 3.1's WinHelp stays open after the Fonts dialog and Control Panel have closed. | None. | - |

## 80286 performance

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| P1 | WORTHWHILE | Test pattern, DOSBox `fixed 20000` (GetTickCount): 800 x 600 x 256 Standard mode (banked) 4449 ms -> 55 ms; 800 x 600 x 16 9776 -> 110 ms; 386 Enhanced banked 4504 -> 55 ms; frame buffer 55 ms. (At full host speed the old pattern was still drawing when svgacpl took its shot 2 s in.) | One row computed per kind of row (frame, bars, greys; planar: the four planes at once), copied with rep movsw. | 4f755c5 |
| P2 | WORTHWHILE | Color with the palette open, 20 paints (sample and both grids), Microsoft's GDI: `fixed 20000` 1263 -> 879 ms, `fixed 5000` 4888 -> 3295 ms (about 165 ms a paint instead of 245 at the slower speed). | A brush kept while the colour stays the same (deleted at the end of the paint), outlines with FrameRect, the grid's origin found once. Pixels unchanged (the Color scenarios). | 3a15ee6 |
| P3 | WORTHWHILE | ttf_name read the table directory, the name records and the name one entry or character at a time: about 95 DOS reads per Liberation font listed (18 tables, 30 records, a 20-character name), now 7. add_item reallocated the list per file (and indexed past 64K beyond 464 files: a far pointer wraps). | Reads a buffer at a time; the list grows by doubling, held to a segment (the named bound). | 3a15ee6 |
| P4 | WORTHWHILE (avail_kb); NOT-WORTHWHILE (brush) | show_new asked DOS for the drive's free space twice (avail_kb, then recommended); INT 21h 36h can scan the FAT. The grey brush is a few calls per drive item. | The space read once; the stock LTGRAY_BRUSH (192, 192, 192: the same pixels) taken anyway, as it costs nothing. | d293136 |

## Beyond the audit

- DISPCPL's DAC ramp overflowed 16 bits: `(i - 8) * 255` past entry 136,
  so the 256-colour pattern's greys fell back halfway (seen once the
  pattern was fast enough to be shot whole). Fixed (4f755c5).
- tests/scripts/cpl.baseline was stale on master for envm and fnadd
  (and every 386 Enhanced shot): a26ab1d's "w16" labels; refreshed
  with the scenarios' run.
- 3.1's MAIN.CPL also calls AddFontResource and RemoveFontResource
  around a selected TrueType font's sample (GD.LOG); nothing visible
  comes of it, not copied.
- w16's CONTROL.EXE main window has WS_CLIPCHILDREN, 3.1's not
  (envmown's dump: 1ECE0000 against 1CCE0000); not an applet matter, left
  for CONTROL.EXE.

## Tests

New scenarios (tests/scripts/cpl): wnports, fnadddeep, fnaddtt,
fnaddttnc, fnremtt, fnttfail, fnttonly2, fnhelp, fnaddhelp, cphelp,
cphelpco, cphelpfn, cphelp386, cphelpcp, envmown. New tools: SNAP `exists`;
cplscenarios `;! repo`, `;! ttfstub` (tools/ttfstub.py), the
WinHelp request comparison, CPL_OUT/CPL_GET; GD2 decodes
CreateScalableFontResource's and RemoveFontResource's strings;
REFRUN_CYCLES; svga.sh -P; VBELFB.COM; boot-test case svgacpl's parts
vga, lfb, lfbstd.

Results (installation-05): `make test` passed (cpucheck included).
`tests/cplscenarios.sh`, all 81 scenarios: every INI file, CP1 and
CMP.LOG and WinHelp request as 3.1's; screens within the baseline but
for the stale 386 Enhanced and Fonts Add entries (a26ab1d's labels),
refreshed with the new scenarios' (CPL_BASELINE=update). Boot-test
cases control, cplclick, cpclose, mousespeed, writefonts, gdifont,
svgacpl (vga, lfb, lfbstd), svga, w16groups, win386, win386hdd: ok;
cplclickus fails on master too (1de5d28: the scroll arrows of the
Keyboard, Mouse and Color dialogs under w16's USER, 216 pixels of
kb-us's first screen): not this branch's.

Full boot test (installation-05, load about 50 from other runs): 217
ok, 9 failures. lzexpand quirks and trails timednl are master's known
ones; swppaint, sbdrag, w16write (tree), olesvr (wredit), svgatree
(1920x1080x16) and win386dosprobe passed when run again at 4 jobs;
bigmem's 386 Enhanced reference (Microsoft's Windows 3.1, TK63 at 128
MB) does not end when run afresh, on master too (master's cache hid it):
the branch had changed every reference's key by putting ttfstub.py in
tests/scripts (moved to tools/, 7c2a29d). cplclickus, failing on master
as well, passed in this run.
