# WINOA386 work: handover note

w16's own WINOA386.MOD (module WINOLDAP), 386 Enhanced mode's side of DOS
programs: `winoa386/` (winoa386.c, woa386s.asm, winoa386.rc, .lnk),
built as build/dos/WINOA386.MOD and installed in the tree's SYSTEM
(`make install-tree`). Spec: ARCHITECTURE.md 12.11. SHELL's side: win386/
vmm/shell.c. Clean room: Microsoft's WINOA386.MOD, WIN386.EXE and VGA.3GR
were never disassembled, dumped or read; everything comes from VXS.386's
logs of the calls into SHELL/VDD/VKD/VMD (tests/vxsrun.sh), GR3's grabber
records, w16's VMM trace (`[w16] vmmtrace=1`) and screenshots.

## How to run

- `make build/dos/WINOA386.MOD`; the tree: `make install-tree`.
- Scenarios (DOSBox-X, on installation-05 in your own run directory):
  `tests/inputrun.sh -s -b 200 -t 300 SCRIPT OUT -p 386 -T build/w16 -3
  -c "WIN /3 /B"` with DROPIN_NOREDIR=1 INPUTRUN_KEYDELAY=150
  INPUTRUN_STAY=1; scripts tests/scripts/input/dosbox386tree.txt (the
  tree's Main group), dosbox386{s,t,x,w}.txt (3.1's Main group: `-r`,
  Microsoft's KRNL386 via -f, `-f build/dos/WINOA386.MOD=WINDOWS/SYSTEM/
  WINOA386.MOD`, `-f build/win386/WIN386.EXE=...` for w16's WIN386).
- SHELL calls under w16's WIN386: `-i w16:vmmtrace=1` and DROPIN_CONF
  with `[serial] serial1=file file:...`; grep `SHELL:` in the COM1 file.
- Under Microsoft's WIN386: `VXS_FILE=VXSH.386 VXS_NOHDD=1 VXS_EXTRA="-f
  build/dos/WINOA386.MOD=WINDOWS/SYSTEM/WINOA386.MOD" sh tests/vxsrun.sh
  NAME SCRIPT`.

## State

See the end of this file (kept current).

### Done (2026-11-21)

- The full-screen bug (the user's report; commit 64f5554, separate): SHELL
  function 6's two calls, w16's VGA.DRV INT 2Fh 4000h-4007h, USER's
  RepaintScreen deferred; boot-test case `win386tree`.
- WINOA386 core (winoa386/): start, full screen, Alt+Enter to a window and
  back (the window 0 pixels from Microsoft's WINOA386's with the same
  fonts), painting through the grabber (41Ah), scrolling, the end (418h),
  switching keys (41Eh, SHELL 10h), the icon reopening the box,
  WM_QUERYENDSESSION's "Application still active" box. In the install
  tree; README.TXT no longer asks for Microsoft's file. Boot-test cases:
  `win386woa` (w16's WIN386 + WINOA386 on 3.1: switching, Exit Windows
  with a box open), `treealone` (the tree alone: DOS box full screen,
  window, full screen, EXIT).

### Facts observed (see also ARCHITECTURE.md 12.10, 12.11)

- SHELL 6: (AX flags, CX ...) then (AX, CX FFFFh). Windowed (1, 7B7h|1),
  (1, FFFFh); full screen with DOSPRMPT.PIF (0, 1), (10h, FFFFh); without
  a PIF (0, 0), (1, FFFFh). SHELL 7: 4 windowed, 0 full screen.
- SHELL 3's block (3.1, DOSPRMPT.PIF): +00 1000h, +02 4002h, +04 001Fh,
  +08/+0E/+14 48-bit pointers (program, tail, directory), +1A FFFFFFFFh,
  +1E 100, +20 50, +22 400h, +26 400h, +2A WINOA386's window, +2C its
  instance, +2E the title. Registers EAX 1902h, EBX F0h (3Eh without a
  PIF), ECX 207CFh (20F30h), ESI 8: meaning UNVERIFIED (PIF flags?).
- SHELL 10h after 41Eh (3.1, Alt+Tab once): (EBX FFFFFFFFh, ECX Program
  Manager's window, DS:SI a block of dwords 0Fh 9 0Fh 0 0Fh 0Fh 0 and the
  title at +1Ch = ES:DI) -> EAX 1; 170 ms later (EBX the box's VM, ECX
  its own window, its title) -> SHELL gives the System VM the focus, ends
  message mode (control 11h), EAX 0, EBX FFFFFFFFh, ECX Program Manager's
  window, EDX 1. Alt+Esc: one call, EAX 0 EDX 0.
- GetFontList: Microsoft's VGA.3GR writes more than 4 x 17 bytes (a
  76-byte buffer lost WinMain's return address); 512 now.
- The window: class name, menus and the exact style are w16's choice
  (UNVERIFIED against 3.1: a probe enumerating windows, GetClassName,
  GetWindowLong, GetSystemMenu, is the next observation to make).

### Left to do (in order)

1. Under Microsoft's WIN386, Alt+Tab/Alt+Esc out of a full-screen box
   with w16's WINOA386: Microsoft's SHELL answers every 10h with EAX 1
   (VXSH log: tests/vxsrun.sh with VXS_EXTRA as above). Find what 3.1's
   WINOA386 does between its two calls (a VXSH run logging SHELL's calls
   into the System VM and the 41Eh record's contents; compare EAX 153Fh,
   which 3.1 passes and w16 does not).
2. The system menu (Edit: Mark, Copy, Paste, Scroll; Settings...; Fonts...)
   and its dialogs, texts and layouts from 3.1's screens; Alt+Space in a
   windowed box (3.1 opens the menu: a SHELL hot key?).
3. "Inactive" in the title when suspended; Settings' Display Usage,
   Tasking Options (Exclusive, Background), Priority, Terminate.
4. (Done 2026-11-22, "The PIF" below.) The PIF's 386 section into SHELL
   3's block and registers. Left of it: w16's WIN386 acting on Background
   (a full-screen VM without the focus needs its video memory in RAM, as
   a windowed one has), KB Required, EMS/XMS, the video settings, the
   reserved keys and the shortcut key; the 386 Parameters dialog's pixels
   (template measured from 3.1's screen, not yet compared).
5. (Done 2026-11-21, ARCHITECTURE.md 6.9.2.) DOS-box fonts of w16's own:
   EGA80WOA/EGA40WOA/CGA80WOA/CGA40WOA.FON (Terminal 8x12, 16x12, 8x8,
   16x8) and DOSAPP.FON (the Fonts dialog's other sizes) are in the tree
   with SYSTEM.INI's [386Enh] keys; Microsoft's WINOA386 runs with them.
   w16's WINOA386 has no Fonts dialog yet (item 2), so it uses only the
   grabber's four.
6. `[NonWindowsApp]` settings; Alt+PrintScreen (GrabEvent/GrabComplete).

### Test results (2026-11-21, 1292383, installation-05 under load ~40)

make test: pass. Full boot test: 142 ok, 6 failures: holdbtn, lzexpand
(quirks), trails (timed), cplclick (co-tree), toolhelp (tree386; alone
again: ref386, Microsoft's side, did not finish) - all on the known-flaky
list - and w16write (tree 03-character), which passed alone. New cases
win386tree, win386woa and treealone (with its DOS box) pass.

### The user's two bugs on master 47fcb7d (2026-11-21)

The user's set-up: the tree alone, plain DOSBox 0.74, `WIN /3` (no /B).
- **Exit Windows hung after a DOS box** ("w16: back to DOS, code 0000",
  then nothing; DOSBox still showing WIN386). DOS saves the caller's SS:SP
  in the current PSP (2Eh) at every INT 21h call but 50h/51h/62h/64h
  (DOSBox's built-in DOS as MS-DOS). A new DOS VM starts with the current
  PSP of Windows' start, the loader's, which it shares with the System VM,
  so its stub's first calls (48h, 55h) wrote the VM's stack there; when
  KERNEL ended, DOS "returned" to the loader on that stack (traced: the
  loader's saved stack 1563:1FE0, the stub's segment). The stub now keeps
  the loader PSP's saved stack and puts it back once it has its own PSP
  (win386/ldr/ldrasm.asm vm_stub).
- **A full-screen box stayed in 640x480 graphics.** WIN.COM's start-up
  logo (shown for `WIN /3`, not for `WIN /3 /B`, which every earlier test
  used) leaves the BIOS's mode 12h, and a new VM's BIOS data are those of
  Windows' start, so the VDD set the VM's mode 12h (DOSBox's shell then
  writes its text into the graphics screen). A graphics mode there now
  means mode 3 (win386/vmm/vdd.c bios_mode).
- Harness note: tests/inputrun.sh -s waits for BOOTLOG.TXT, which only /B
  writes; a run without /B used up its boot wait and DOSBox was ended by
  the run's time limit, which looked like DOSBox quitting at a box's EXIT.
  The new case waits for Program Manager's caption instead.
- Boot-test case `win386plain` (plain DOSBox, tree alone, `WIN /3`: the
  box a text screen, EXIT, Exit Windows back to the prompt).

### The PIF (2026-11-22)

Both WINOLDAP.MOD and WINOA386.MOD read PIFs through `winoldap/pifread.c`
(walks the section headers as 3.1's do; ARCHITECTURE.md 9.8, 12.11).
Probe: `tests/pifread.sh [-c] [-W] -m std|386 OUT [FIXTURE...]` (fixtures
`tests/scripts/pifread/mkpifs.py`; DOSBox-X file log, VXS.386 SHELL
record, WO2 blocks, WC1.COM). `PIFREAD_KEEP=1` reuses Microsoft's runs
already in OUT. Results and the differences left: ARCHITECTURE.md 12.11
"Results". Left to do:
- WIN386 (w16's): Background for a full-screen VM (video memory to RAM
  when it loses the display, as for a window), KB Required (3.1's message
  when the VM cannot get it: not observed), EMS/XMS limits, the video
  settings (+04h), the reserved keys and the shortcut key (+00h E0h,
  +01h, the 386 data's +18h-+27h, which WINOA386 reads but 3.1 does not
  pass in the block: where they go is not observed).
- WINOA386: ask SHELL for its entry before reading the PIF and call SHELL
  5 (EAX 1, ECX 1) twice before an error box or the Parameters dialog, as
  3.1; the Parameters dialog's pixels against 3.1's (template measured);
  DOSAPP.INI (3.1 writes its window settings there).
- w16's WIN386 under tests/worun.sh's DOSBox-X set-up with a plain
  `WIN /3` stayed on WIN.COM's logo (Windows ran behind it: the VM ran and
  ended); with /B it shows Windows. Not looked into.
- VXS.386 needs Hook_Device_PM_API (VMM 0092h), which w16's VMM lacks.

### The black windowed DOS box (the user's report, 2026-11-22, master 4b31fb4)

The user's CMD.PIF (made with w16's PIF Editor: title "Command Prompt",
COMMAND.COM, Display Usage windowed) opened a window whose client area
stayed black in plain DOSBox; typing reached the VM. "Command Prompt" is
the PIF's own title. Two causes:
- DOSBox's BIOS keeps the video mode in the emulator (its INT 10h writes
  by the mode it last set), not in the VM's BIOS data. A VM started
  windowed never set a mode (the VDD only wrote its data area): Windows'
  mode 12h stayed DOSBox's, and the VM's text went into graphics memory
  the grabber never reads. Microsoft's WINOA386 showed the same black
  window. The VDD now runs the VM's BIOS mode set at its VM_Init when it
  starts windowed, saving the real VGA's state (Windows') before and
  restoring it after, with no other VM running meanwhile
  (win386/vmm/vdd.c vdd_vm_init). The Alt+Enter path had worked because
  the VM's full-screen start had set DOSBox's mode to text.
- w16's WINOA386 left the EXTPAINTSTRUC's rcPaint at the last WM_PAINT's
  rectangle, and the grabber's UpdateScreen paints the VM's changes only
  within rcPaint: typed characters outside it never appeared (also the
  "only 'v' of VER" seen earlier). update() now sets rcPaint to the whole
  client area.
- Boot-test case `win386pifwin` (plain DOSBox, tree alone, WIN /3, a
  windowed PIF made with tools/mkpif.py from the reference's DOSPRMPT.PIF,
  File > Run it, VER): the window must show text and equal Microsoft's
  WINOA386's (caret allowed); DOSBox-X was checked by hand (equal too).

### The windowed box's menu, sizing, scroll bars, Edit, Settings, Fonts (the user's report, 2026-12-01)

The user: no control-menu items of 3.1's (Settings, Edit, Fonts), no
scroll bars, the window could be sized past the DOS screen. Work in two
stages: (1) control menu, Settings, sizing limits, scroll bars; (2)
Edit (Mark, Copy, Paste, Scroll) and Fonts. Facts: ARCHITECTURE.md 12.11
"The window" (kept there, not here).

How it was observed (all at run time, nothing of Microsoft's files read):
- `tests/woaobs.sh [-w] [-W] [-s] [-k] OUT SCRIPT` (scripts in
  `tests/scripts/woaobs/`): 3.1 in DOSBox-X with C:\WINPR.PIF (the
  reference's DOSPRMPT.PIF made windowed), WM.COM (`tests/dos/wm.asm`:
  text modes of 25/28/43/50 rows, each cell telling where it is), GV1.COM,
  CB1.EXE (clipboard) and DB1.EXE (`tests/apps/db1.c`: the box window's
  class, style, rectangles, scroll ranges, WM_GETMINMAXINFO answer, every
  system-menu item's id, state and text, and its dialogs' controls,
  logged whenever they change: OUT/db1.log). `-w` w16's WINOA386, `-W`
  w16's WIN386, `-s` w16's WIN386 with `vmmtrace=1` (SHELL's calls in
  OUT/com1.txt: how Microsoft's WINOA386 drives SHELL), `-k` w16's
  KRNL386 for `-i "w16:trace=USER.*" -i w16:tracefrom=WINOLDAP -i
  w16:int21log=1` (Microsoft's WINOA386's USER calls in OUT/w16dbg.log;
  with `traceret=1` the session hung after the first dialog; without it
  some runs still stopped early: enough for the menu, the scroll calls
  and the Settings dialog).
- Helpers kept out of the repository (rewrite as needed): a DB1 log
  summariser (one line per change of the box window), a decoder of the
  trace's `USER.n caller AX BX CX DX args...` lines (ordinals and
  argument sizes from user/ordinals.txt; the first argument word is the
  last parameter).

Scripts: `tests/scripts/woaobs/woa*.txt` (menus, modes, scroll,
scroll2, mark2, settings3, fonts, full, start). Close with Allow Close
When Active was observed with a PIF whose 386 flags dword (+10h of the
"WINDOWS 386 3.0" data) had bit 01h set (tools/mkpif.py has no setting
for it: set the bit by hand into a copy and pass it with WOAOBS_PIF's
tools or -f).

**Stage 1: done** (boot-test case `win386woamenu`: 11 shots, 0 pixels
from Microsoft's, with w16's WINOA386, WIN386 and VGA.3GR): class "tty";
the control menu as 3.1 builds it; item states at WM_INITMENU;
WM_GETMINMAXINFO; the maximised window trimmed; scroll bars, ranges,
line, page, thumb (ScrollWindow), cursor tracking; Edit > Scroll and
its keys; Settings and Terminate (templates to the pixel: base units 7
x 13, the dialog class byte-aligned); Close with Allow Close When
Active; Alt+Space in a windowed VM (SHELL hot key 5, reflected to the
System VM); the keys stay Windows' while the window is moved or sized;
w16's SHELL: function 7's Exclusive/Background bits, 6's priorities
(AX background, CX foreground), 12h (end the program).

Test run 2026-12-01 (29f4fe7 + the Mark commit, after a rebase on
master 5a9a2bd): make test pass; the 77 cases tools/cases.py picks,
0 failures.

**Stage 2 (2026-12-01, second agent)**: Paste, Fonts, DOSAPP.INI, the
VDD's VGA registers, mode 13h's box. Facts: ARCHITECTURE.md 12.11 "The
window" (Paste, Fonts, DOSAPP.INI). How they were observed:
- Paste: `tests/woaobs.sh -v VXSP.386` (VXS.386 built with PASTE: SHELL's
  PM API in and out with 96 bytes at ES:EDI, and VKD_Start_Paste /
  Define_Paste_Mode / Cancel_Paste from every caller with the buffer)
  and PK1.COM (`tests/dos/pk1.asm`: every key INT 16h AH=0 gives and every
  INT 9, or with `h` INT 9 left alone and the BIOS buffer's tail per key),
  scripts `woapaste.txt`, `woapaste2.txt`, `woapaste3.txt`, with and
  without the PIF's Allow Fast Paste (`WOAOBS_PIF=fastpaste=0`). VXS stops
  logging a service after 600 calls (SVCMAX): events late in a run are
  missing from its log (the big paste's 41Ch). In these runs a second
  WM.COM in the same box never redrew the window (Microsoft's side too)
  and a large paste's part was lost twice: keep scripts short.
- Fonts: DB1 (`woafonts.txt`) for the dialog's controls (pixels: its
  base units are 6 x 13, see ARCHITECTURE.md), screenshots measured with
  small helpers (a pixel map and a run-length dump of a rectangle, kept
  out of the repository) for the previews' geometry; `woafonts2.txt` with
  `-n` for DOSAPP.INI (DB1's log writes corrupted DOSBox-X's MCB chain at
  the box's EXIT: "DOS fatal memory error", DOSBox-X dumped core). The
  import trace (`-k`, `trace=GDI.*,USER.*,KERNEL.*`, `tracefrom=WINOLDAP`,
  `int21log=1`) stopped logging after WINOA386's start (466 calls), so
  the dialog's own calls were not seen: only the start (each *WOA.FON
  loaded as a library and its resource read, CreateFontIndirect;
  GetPrivateProfileString then AddFontResource of dosapp.fon; VGAFIX.FON
  opened).

Done (w16's WINOA386, WIN386):
1. Paste: SHELL 0Fh in w16's SHELL, VKD_Start_Paste in w16's VKD (INT 9
   stuffing, a key at a time), WINOA386's Edit > Paste with 3.1's calls
   and caption. win386woamenu part `mark` pastes the marked block at the
   prompt (07-pasted: 0 pixels).
2. Fonts: the dialog (template plus each control moved to 3.1's pixel
   rectangle), the list (dosapp.fon's and the grabber fonts' sizes, the
   fixed system font), both previews, the numbers, OK's resize, Save
   Settings on Exit; DOSAPP.INI written at the end and read when the box
   first shows its window (font and WINDOWPLACEMENT). win386woamenu part
   `font` (dosbox386font.txt).
3. The VDD: while a DOS VM is windowed and not the display's owner its
   VGA ports are trapped (io.c's dispatch, vdd.c `vdd_io`) and kept in its
   saved state; DOSBox's own BIOS honours the I/O bitmap in V86 mode, so
   its INT 10h mode sets and font loads stay virtual. win386woamenu part
   `mode` (dosbox386mode.txt: 80 x 50 set in the window, maximised,
   restored: 0 pixels from 3.1's).
4. Mode 13h in a window: the box ("This application cannot run in a
   window ...") and full screen.

Test run 2026-12-01 (after merging master d2ad977, the 7-Zip/Win32s
fix): make test pass; the 82 cases tools/cases.py picks (100 results with
their parts), 0 failures, win386woamenu's parts menu, mark (with Paste),
font and mode all 0 pixels.

**Left after stage 2** (items 1, 2 and 6 and part of 5 done in stage 3,
below; kept for the details):
1. Graphics in a window under w16's VDD: the VM's video memory is RAM of
   its own taken as text; a planar mode's writes (map mask, write modes,
   latches) are not emulated, and GV1 12 in the window (w16's WIN386,
   WINOA386 and VGA.3GR on 3.1) painted junk at the window's top and
   ended in USER's "An error has occurred in your application" box for
   the WINOLDAP task (fault not located: w16's WINOA386 or its grabber).
   Needs planar memory per VM (pages mapped per plane while one plane is
   enabled, or trapped writes) and the VDD's graphics Get_Mem/Get_Mod.
   No reference either: Microsoft's own run of the same script in
   DOSBox-X showed the window's picture without its frame on a black
   screen (dropped from the `mode` part).
2. Microsoft's VGA.3GR with w16's WINOA386 in DOSBox-X still paints only
   what changes (tried: the EXTPAINTSTRUC given 600h bytes and the event
   stored at +48Ah as 3.1 does: no change). Next: GR3 (`tests/
   grabber3.sh -r`) on both WINOA386s with the same script, comparing the
   EXTPAINTSTRUC's bytes before PaintScreen and UpdateScreen.
3. Paste details: how 3.1 gives a character without a key (FFh), what
   Allow Fast Paste changes (no difference seen: INT 9 both ways), what a
   cancelled paste posts, the speed beyond "a key after the last was
   read" (w16: every 25 ms).
4. Fonts: why the dialog's base units are 6 x 13 (the controls are moved
   to their pixels instead); the list's LBS_NOINTEGRALHEIGHT (added: 3.1's
   style lacks it but its list keeps 137 pixels); DOSAPP.INI's first
   field (1) and what 3.1 writes for a box never windowed (the pifread
   runs saw 36 bytes).
5. Mark with the mouse; Shift+End/Page and Ctrl while marking; SHELL
   status 4 around the menu while marking; the clipboard compared in the
   case (CB1's log).
6. Program Manager's icon by DDE at start (3.1: WM_DDE_INITIATE broadcast,
   then WM_DDE_REQUEST; the trace showed GlobalAddAtom of five atoms and a
   SendMessage to FFFFh); 3.1's other function 6 calls (110h, 1 with its
   DS); Alt+Space in a full-screen VM.
7. Under Microsoft's WIN386 w16's WINOA386's control menu did not take
   "f" for Fonts in one run (the menu stayed open): not looked into.

### Stage 3 (2026-12-01, third agent): graphics, the black window, the icon, the mouse

Facts: ARCHITECTURE.md 12.11 "The window" (Graphics, Other, Paint
rectangles, Program Manager's icon and description, Mark with the mouse)
and the stage-3 paragraph after it.

How it was observed (run time only):
- Graphics: `tests/scripts/input/dosbox386gfx.txt` (now win386woamenu part
  `gfx`) run under 3.1 and w16's three, compared shot by shot. 3.1 in
  DOSBox-X does show the window's picture; what goes black is the rest of
  its screen, because DOSBox-X's BIOS mode set clears the VGA's whole
  memory directly (its int10 sources: a memset of the VGA's memory for EGA
  and VGA modes). Its later screens (maximised, restored, full screen and
  back) are whole again and equal to w16's. The first shot and mode 13h's
  box are compared within the window and the box.
- The black window with Microsoft's VGA.3GR: `tests/grabber3.sh -r` with
  `tests/grabber3/text.txt` and the new `paint.txt` (a window painted
  whole, made smaller, scrolled, minimised, restored) under both WINOA386s;
  a scratch tracker of the EXTPAINTSTRUC over the GR3 log (its S-/S+
  records applied in order to the first full dump) showed 3.1's WINOA386
  setting PGVDRect, PTVDRect and TDXpos/TDYpos before every PaintScreen and
  UpdateScreen. With them, text.txt's five screens equal 3.1's with
  Microsoft's grabber. (Its Mark shots still differ: under Microsoft's
  WIN386 w16's WINOA386's control menu does not take the letter keys:
  stage-2 left item 7.)
- The box of mode 13h and the icon: woaobs's `-k` import trace needs
  `-i w16:int21log=1` as well, or nothing is written (the trace goes to
  the debuglog only with it; `tracedump`, `trace=KERNEL.n` work too):
  `tests/scripts/woaobs/woa13.txt` (MessageBox 1030h) and `woaicon.txt`
  (the DDE conversation, CreateIcon's arguments, SetWindowText, DrawIcon
  after DefWindowProc 27h). DB1 now asks Program Manager the same DDE
  questions in the box's name (its instance as the format word) and keeps
  the data (OUTDIR/DB1DDE*.BIN): the bytes w16's Program Manager gives
  equal 3.1's for the MS-DOS Prompt item.
- The mouse: `tests/scripts/woaobs/woamouse.txt`. The harness's pointer
  did not move while a button was held (both WINOA386s), so only the
  press, the caption, the copy are observed.

Done: the VDD's planar memory, emulation and INT 10h graphics (vdd.c),
the paint rectangles, the window kept after full screen, mode 13h's box
and picture, the icon and title by DDE (WINOA386 and w16's Program
Manager), Mark with the mouse; win386woamenu part gfx; the corner mask
of win386woamenu gone (w16's WINOA386 draws Program Manager's icon).

Test run 2026-12-01 (f76d1ad, installation-05): make test pass; the 102
cases tools/cases.py picks (113 results with parts), 0 failures, none
flaky; win386woamenu with its new part gfx and no corner mask passes.

**Left**, in order:
1. 3.1's other Settings calls into SHELL (function 6 with AX 110h and CX
   its DS every time, AX 1 with its DS with Background on; stage-1 notes
   in ARCHITECTURE.md 12.11 "Settings"): what they mean, observed with
   VXS.386 or `-s` around Settings' OK (the VM's state before and after,
   e.g. with Background or Exclusive toggled while a counter runs in the
   box), then w16's SHELL acting on them.
2. Program Manager's working directory (GETWORKINGDIR): an item with a
   working directory and a PIF with or without a start-up directory, the
   program's current directory under 3.1 (WC1.COM as in tests/pifread.sh).
   w16's WINOA386 keeps the answer unused.
3. The mouse while dragging: what 3.1 shows of a growing selection, and
   the edges (a drag out of the window); needs pointer motion with a
   button held in tests/inputrun.sh (try `down 1` then `move`, or
   xdotool with the button held). With DB1 running w16's WINOA386 got no
   button press in one run; without it, it did.
4. The open Paste and Fonts questions (stage-2 left items 3, 4: Paste's
   character without a key, fast paste, a cancelled paste; DOSAPP.INI's
   leading "1", the Fonts dialog's base units).
5. Under Microsoft's WIN386, w16's WINOA386's control menu does not take
   letter keys (stage-2 left item 7).
6. Graphics in a window, not covered: mode 11h, other pages than 0 in
   0Dh/0Eh/10h, INT 10h 13h (write string), C++ code of DOSBox other than
   INT 10h touching video memory (a DOS read into A000h: the plane the
   map mask names is mapped instead, logged once), latches across a VM
   switch (the planes are RAM: they stay).
