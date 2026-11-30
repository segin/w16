# WIN.COM audit triage

An outside, read-only audit of `win/win.asm` (WIN.COM and WIN.CNF; written
by another AI model, not in the repository) listed 2 High, 4 Medium, 4 Low
findings and one 80286 performance finding (H1-H2, M1-M4, L1-L4, P1 here,
in its order). Each is checked here against the code at master 1de5d28
(line numbers below are that version's), against the callers (WSWAP,
DSWAP, WINOLDAP, DOSX through the switcher block and INT 2Fh 4A05h;
ARCHITECTURE.md 9.5, 9.8, 9.9), and against Windows 3.1 run black-box on
the reference install (Microsoft's WIN.COM, swappers and WINOLDAP never
disassembled or read; only what they do at run time). The audit's line
numbers were right; two of its mechanisms (H1, L4) were not.

Verdicts: **REAL** (confirmed; fixed), **PARTLY** (part of it real),
**FALSE** (the claim is wrong, or nothing DOS or a working session does
reaches it), **3.1-BEHAVIOUR** (3.1 does the same: kept), **HARDENING**
(only with hostile or broken input; fixed where cheap and invisible to
working programs), **UNSURE**. Where 3.1 itself hangs or corrupts, w16
may survive instead (the user's earlier ruling).

Status: every finding has a verdict (2026-11-30). Counts: REAL 2 (H2,
M1), PARTLY 5 (H1, M2, M3, L3, L4), HARDENING 1 (M4), 3.1-BEHAVIOUR 1
(L1), FALSE 1 (L2); P1 WORTHWHILE. Found beside them: N1 (the logo's
black band, REAL, fixed), N2 (3.1's SI=7 relinks the ring differently,
UNSURE, open).

New probes and tests (all in this branch):
- `tests/wincom.sh` options `bad=PATH` (an .EXE DOS cannot load: an MZ
  header asking for FFFFh paragraphs, so INT 21h 4B00h fails with 8),
  `machine=M`, `ddrive`, `wc6`, `sw2`, `wce`, and `w16only want=...` for
  the two places where w16 differs from 3.1 on purpose; scenarios
  `execfail`, `execfails`, `ring`, `dfclient`, `emptyenv`, `dfstart`,
  `otherdrive`, `otherdrive2`, `otherdrive3`, `ega`, `cga`, `hercules`.
- WC6.COM takes `=OOOO VVVV` lines (a byte poked into the block: a task
  ring set up) and logs AX, SI, DI relative to the block.
- SW2.COM `N` (a callback-info structure with a 0000:0000 notification
  function ahead of its own) and `G` (one whose function returns with DF
  set; SW2's own logs " DF" when it is entered with DF set).
- WCE.COM (`tests/dos/wce.asm`): runs a program with an empty
  environment (`-e`) or with DF set (`-d`).
- WCV.COM (`tests/dos/wcv.asm`) and `tests/wclogo.sh`: the logo's time
  (BIOS ticks from WIN's start to the program it starts, DOSBox-X at a
  fixed cycle count) and a dump of the screen it left (palette, DAC, the
  four planes of mode 12h).
- Boot-test cases `woarestart` (H1) and `dswapfail` (H2).

Hand runs (installation-05, `tests/worun.sh` with screenshots; the matrix
was Microsoft's everything, then w16's WIN.COM, WSWAP/DSWAP and WINOLDAP
put in one at a time):
- *restart after a DOS session*: Program Manager's MS-DOS Prompt, EXIT,
  then File > Run C:\TK77.EXE (ExitWindowsExec of TK77D.COM, which
  restarts Windows; SET TEMP=C:\WINDOWS\TEMP before WIN);
- *DSWAP unloadable*: DSWAP.EXE replaced by the `bad=` file, then the
  MS-DOS Prompt.

## High

### H1 Standard-mode restart after a DOS session runs the DOS program — PARTLY

Real on w16's own stack, but the defect is WINOLDAP's, not WIN.COM's.
Reproduced: with w16's WINOLDAP the restart started the MS-DOS Prompt's
COMMAND.COM in DOSX's place (the screen after ExitWindowsExec: DOSBox-X's
command shell at `C:\>`, not Program Manager). Restart worked with
Microsoft's WIN.COM, WSWAP, DSWAP and WINOLDAP; with w16's WIN.COM and
Microsoft's rest; with w16's WIN.COM, WSWAP and DSWAP and Microsoft's
WINOLDAP. It failed with w16's WINOLDAP whichever WIN.COM: Microsoft's
WIN.COM with w16's WINOLDAP failed the same way. So 3.1's WIN.COM does not
put DOSX's path back at 189h for a restart either (the audit's fix in
`.again` would only have hidden the difference); Microsoft's WINOLDAP
leaves DOSX's path there after the program. w16's WINOLDAP wrote it back
only when resuming a program.

Fix: `winoldap/winoldap.c` writes DOSX's path back at 189h after every
switch. Test: boot-test `woarestart` (the steps above with w16's WIN.COM,
WSWAP, DSWAP and WINOLDAP on Microsoft's stack against all of
Microsoft's): before, its restart screen was the DOS prompt (640x400).

The 80-byte field: HARDENING. The block's field is 189h-1D8h (80 bytes,
the block's layout; DOS's own path limit), `find_file` built up to 127
characters there, so a longer DOSX path ran into task record 0. Only a
path with `..` components (a PATH entry, or WIN.COM started by such a
path) gets there and still opens. `find_file_n` now takes the buffer's
size; a DOSX path that does not fit is not taken ("Cannot find DOSX.EXE").

### H2 An EXEC failure on DSWAP.EXE loops forever — REAL

Confirmed: with DSWAP.EXE unloadable, w16's WIN.COM ran it again and
again (video mode resets, a garbled screen, Windows never back).
Windows 3.1's WIN.COM writes `C:\WINDOWS\system\dswap.exe: Missing/unable
to load.` LF CR (DOSBox-X's file log: its bytes to CON, then WSWAP's EXEC)
and starts WSWAP: Program Manager back, the prompt's icon gone, the screen
the same as after a prompt that ended normally. w16 now does the same: the
message, the program's record freed as at the program's end (`.ended`,
shared with the DSWAP-less path), WSWAP. The screens with w16's WIN.COM
(Microsoft's and w16's WSWAP) are now identical to 3.1's. Test: boot-test
`dswapfail`.

## Medium

### M1 INT 2Fh 4A05h SI=7 returns the wrong record — REAL

Confirmed: `sw_rotate` loads BL with record 15 (`call sw_rec`), and `.name`
used the clobbered BL. WC6 (scenario `ring`: one DOS program's record in
the ring, SI=7 BX=1 from record 15): 3.1 returns the selected record's name
(+0431 from the block), w16 returned +039B or +03FF (no record). Also:
3.1's SI=7 leaves ES as the caller's (ARCHITECTURE.md said so; w16 set ES
to its segment). Fixed both (BX saved around `sw_rotate`; ES only for
SI=6). w16's DSWAP does not use SI=7's pointer; Microsoft's on w16's
WIN.COM could have.

### M2 No CLD — PARTLY

- *Between MS-DOS 5 clients at WIN's exit*: 3.1-BEHAVIOUR. SW2 G (a client
  returning with DF set, ahead of SW2's own): 3.1's WIN.COM calls the next
  client with DF still set (`N 0007 0001 0000 DF`). Kept; scenario
  `dfclient` pins it.
- *After EXEC*: FALSE. DOS returns from INT 21h 4B00h with the caller's
  flags (the frame of the EXEC call): a child's DF never reaches WIN.COM.
- *At the start*: HARDENING. A program that starts WIN with DF set (WCE
  `-d`): Windows 3.1's WIN.COM hangs (no record at all), w16's printed a
  stray character and never started WSWAP. `cld` at `init` (and after each
  EXEC, a byte); scenario `dfstart` (w16 only: 3.1 hangs).

### M3 An EXEC failure on WIN386 or WSWAP leaves mode 12h — PARTLY

The screen: 3.1-BEHAVIOUR. With WIN386.EXE or WSWAP.EXE unloadable after
the logo, 3.1's WIN.COM leaves the screen in mode 12h too and exits with
FFh (WC2: `rc=00FF video mode=12`). Kept.

The message was not 3.1's: w16 said `Executable Not Found` (marked
UNVERIFIED); 3.1 says `C:\WINDOWS\system\wswap.exe: Missing/unable to
load.` LF CR in standard mode and `: Missing/unable to load.` LF CR (no
name) in 386 enhanced mode. Fixed; scenarios `execfail`, `execfails`.

### M4 build_env has no bound — HARDENING

The copy had no bound, but nothing ordinary reaches it: DOS keeps an
environment under 32 KB, so the copy at 10B0h ends far below 64 KB, and a
.COM program gets DOS's largest memory block. A launcher passing a hand-made
environment of 60 KB or more, or a memory block smaller than WIN.COM's
image and environment, would have overwritten memory past our block (and
`add bx, 15` could only wrap at DI >= FFF1h). Fixed cheaply: the copy stops
at our memory block's end (PSP:2) or 64 KB less room for windir=, leaving
out whole strings that do not fit. No test (DOSBox's shells cannot make
such an environment).

## Low

### L1 A NULL scbiEntryPoint is called — 3.1-BEHAVIOUR

SW2 N (a structure with a 0000:0000 function ahead of SW2's own): with
Microsoft's WIN.COM and with w16's the machine hangs at WIN's exit (no
record from anything after WIN). Besides, WSWAP (3.1's and w16's) calls the
same chain when Windows starts, so such a client never lets a session get
this far. Not changed. (Not kept as a scenario: both sides hang until the
time limit.)

### L2 get_windir and own_size mishandle empty environments — FALSE

DOS's EXEC copies an environment up to its first 00 00 word (an empty
one is 00 00, then the string count and the program's path); scanning for
a zero word is the same rule, so `00 01 00 path` never reaches WIN.COM.
WCE `-e` (scenario `emptyenv`): w16's WIN.COM finds its own path (the logo
is shown) and passes `windir=` on. Windows 3.1's WIN.COM copies an empty
environment as a single 00 and appends windir= after it, so the programs
it starts see no strings at all (WC1: no `env` lines, a string count of
6977h, "wi"): a 3.1 defect w16 does not copy (scenario `w16only`).

### L3 is_dir changes another drive's current directory — PARTLY

3.1-BEHAVIOUR for TEMP: with TEMP=D:\TMP and C: current, 3.1's WIN.COM
leaves D:'s current directory at D:\TMP as well (scenario `otherdrive`).
Kept. But for SwapDisk= it puts that drive's directory back: SwapDisk=D:\SW
alone leaves D:\ with 3.1, D:\SW with w16 (`otherdrive3`); with both on D:
3.1 leaves TEMP's (`otherdrive2`). Fixed: SwapDisk= is tested with
`is_dir_drv`, which saves and restores its own drive's directory.

### L4 The logo assumes VGA; the RLE4 delta has no row bound — PARTLY

Not VGA: 3.1's WIN.COM sets mode 12h on an EGA, CGA or Hercules card too
(DOSBox-X `machine=ega`, `cga`, `hercules`: the programs it starts find
the same text mode, and on Hercules the BIOS mode reads 07h afterwards as
after any mode set; a check with INT 10h AX=1A00h before the mode set left
it 03h, a difference). What 3.1 does after the mode set fails is not
observable there. HARDENING: w16 now draws only when the mode set took
(INT 10h AH=0Fh says 12h): no DAC, palette and sequencer writes on other
cards, and no 10.7 s of decoding at DOSBox-X's cycles 1500 on an EGA. The
mode set itself stays, as 3.1's. Scenarios `ega`, `cga`, `hercules`.

The delta: HARDENING. A delta past the top only with a malformed bitmap
(the bitmap is w16's or one copied on by hand); `.dl` now stops at the
bitmap's height.

## Performance

### P1 The logo's decoder and planar blit — WORTHWHILE

Measured with `tests/wclogo.sh` (DOSBox-X `cycles=fixed 1500`, about an
80286 at 8-10 MHz in DOSBox's instructions a millisecond; ticks from WIN's
start to WSWAP's; WIN.CNF without a logo takes 0):

| WIN.COM | ticks | seconds |
| :--- | ---: | ---: |
| master 1de5d28 | 195 | 10.71 |
| master with N1's fix | 195 | 10.71 |
| this branch | 55 | 3.02 |
| Windows 3.1's (its 355x425 logo; ours is 640x480) | 18 | 0.99 |

The screen dump (palette, DAC, four planes) of this branch is byte-identical
to master's with N1's fix (SHA-256 576e3f1229828c98...). What changed: the
line is decoded with whole runs written a word at a time (no call a pixel),
clipped to the bitmap's width per run; a line goes into the four planes in
one pass (each pixel's four bits shifted into four registers, 8 pixels to a
byte of each plane) and only the bytes the logo covers are copied, with
`rep movsw` and a word OUT for the map mask. On a real 80286 the gain is
larger than in DOSBox's count: the old inner loop cost about 120 clocks a
pixel (four planes, a test, branches and a LOOP each), the new conversion
about 25. The start-up part (given back to DOS) is 600 bytes larger.

## Found beside the audit

### N1 A black band across the logo — REAL

`line_out` calls `line_clear` with ES on the screen (A000h), so the
`rep stosb` meant for the line buffer cleared 640 bytes of video memory at
A000:`line` instead, eight rows across the whole screen, after every line:
w16's logo had a black band at rows 103-110 (rendered from the WCV dump).
This is ARCHITECTURE.md's "DOSBox-X artefact" (bytes of the logo cleared,
UNVERIFIED why): it was ours. Fixed (`line_clear` sets ES itself).

### N2 SI=7's relinking on 3.1 — UNSURE (open)

WC6 with the records dumped after SI=7 (nine ring set-ups, records 12-15):
3.1's SI=7, with t the record selected and o the old 17Eh, makes three
writes: the record before t gets t's next, o's next becomes t, t's next
becomes o. Where t is not o's next that leaves a two-record cycle (o, t)
and drops the others from the ring; where the ring is one DOS program and
Windows, it changes nothing. w16 rotates the ring to start with t (taken
from SW1's real sessions; Microsoft's DSWAP on w16's WIN.COM needed it in
`tests/swap.sh -w two`). Not changed: what decides which is right is in the
swappers' sessions, not here; scenario `ring` covers only the set-ups where
both agree. For the switcher work (ARCHITECTURE.md 9.9).

## Commits

| Finding | Verdict | Commit |
| :--- | :--- | :--- |
| H1 | PARTLY (WINOLDAP's; field bound hardening) | 7c3a52f, c136663, 64a8a10 |
| H2 | REAL | c136663 |
| M1 | REAL | c136663 |
| M2 | PARTLY (start: hardening; clients: 3.1) | c136663 |
| M3 | PARTLY (message real; screen 3.1) | c136663 |
| M4 | HARDENING | c136663 |
| L1 | 3.1-BEHAVIOUR | none (probe SW2 N, 11685ac) |
| L2 | FALSE | none (scenario emptyenv, 11685ac) |
| L3 | PARTLY (SwapDisk= real; TEMP 3.1) | c136663 |
| L4 | PARTLY (mode check, delta: hardening) | 6709e7c |
| P1 | WORTHWHILE | 6709e7c (tool 11685ac) |
| N1 | REAL | 0696387 |
| N2 | UNSURE, open | none |

Probes and scenarios: 11685ac; `tools/cpucheck.py -8`: 3df26e6.

## Size

The resident part grew by 64 bytes (four paragraphs: the EXEC-failure
message and its routine, the environment's bound, CLD, SI=7), every DOS
program in standard mode gets that much less. The start-up part, given back
before Windows runs, is about 0.6 KB larger (the unrolled plane
conversion). WIN.COM stays 8086 code: `tools/cpucheck.py -8` (new) flags
any 80186 or 80286 instruction in WIN.CNF and wants `cpu 8086` in
win/win.asm, in `make cpucheck`.

## Tests

(installation-05, run w16-winaudit)

- `make test`: pass (with the new wincom scenarios: all 37 PASS).
- `tests/wincom.sh` on master 1de5d28 failed execfail, execfails, ring,
  dfstart, otherdrive2, otherdrive3 (and hercules with an interim VGA
  check, see L4); on this branch all PASS.
- Boot test, the asked-for cases (woarestart, wincom, wincomswap, swapdos,
  swapalt, swapall, swapesc, exitexec, exitwin, k286, k386, kcmdline,
  allw16, allw16full, win386, win386exit, woados, winprompt, vgaboot,
  fp286, faultbox): 23 ok (k286 and vgaboot print two lines each).
- Full boot test, branch 3df26e6 against master 1de5d28 run at the same
  time on the same host: master 218 ok, 8 FAIL (input, holdbtn, lzexpand,
  toolhelp ref3, treek386, combo, trails, svgatree); the branch 219 ok, 9
  FAIL: input, holdbtn, lzexpand, treek386, combo, trails, svgatree as on
  master, and woarestart (its restart screen taken mid-repaint on the
  loaded host: the script now waits 75 s, not 50) and win386exit part
  treexk (the prompt did not answer in time). Rerun alone: woarestart ok,
  win386exit ok, treek386 FAIL again (30 pixels between KRNL386 and
  KRNL286 on another screen than master's: not WIN.COM's, which is the
  same in both). dswapfail ok.
- `tests/wclogo.sh`: the table under P1; also at cycles=fixed 3000:
  96 ticks (5.27 s) before, 27 (1.48 s) now, the same dumps.
- Hand runs (`tests/worun.sh`): H1 and H2 as described; with the fixes,
  the H2 screens with w16's WIN.COM (Microsoft's and w16's WSWAP) are
  identical to 3.1's, and the restart works with w16's WINOLDAP under
  Microsoft's WIN.COM and under w16's.
