# Adobe Type Manager 3.0 and 3.01 on w16: handover (2026-11-28, branches atm2, atm301)

## Where it stands

- ATM 3.0 installs on w16 as on 3.1 (boot-test case `atm`, part install;
  `tests/atm.sh`), and now runs: ATMSYS.DRV hooks w16's KERNEL LoadModule,
  sees GDI load, hooks w16's GDI, loads ATM32.DLL when USER creates the
  display's DC, and Acrobat Reader 2.0 shows its help document with its
  Type 1 text drawn through ATM (part acro: the document pane compared
  with 3.1's pixel for pixel; GDI takes ATM's faces as device fonts).
- The interface ATM checks, how it was observed, what w16 carries and
  what w16's code behind it does: ARCHITECTURE.md 11.13 (an
  interoperability interface, the user's decision: minimal bytes learnt at
  run time only; never disassemble, dump or read ATM's or Microsoft's
  code). In short: LoadModule's export starts `inc bp/push bp/mov bp,sp/
  push ds` (kentry.asm KLOADMODULE; LoadLibrary goes through it with -1);
  CreateDC's export is 3.1's layout (gdi/atm.asm: jmp short over three
  far calls whose operands GDI calls through, then a far procedure
  `mov ax,DGROUP` + that frame); every GDI export begins with 5+ bytes of
  movable whole instructions (stubs changed, EnumFontFamilies split from
  EnumFonts); GDI's code segments moveable.

- ATM 3.01, Acrobat Reader 2.0's private one (branch atm301): runs too
  (`tests/atm.sh` part reader, inputs `$W16_ACROATM_DIR`: the drive
  Reader's Setup left, ACROREAD\ and the Windows directory's files; on
  installation-05 /mnt/build/w16-acro-in/c). It moves GDI's frame from
  entry + 3, decodes `mov bp,sp` only as 8B EC, and calls the hooked
  functions through its copy with AX not GDI's DGROUP (from its CreateDC
  hook, Escape with AX = the new DC), so `tools/neframe.py` rewrites the
  exported C entries after linking: 8B EC, and `mov ds,ax` at + 8 as
  `mov ax,ax` (the `__loadds` load follows). GD8 checks Escape at + 3 with
  AX the DC: 3.1's GDI returns 1 (ARCHITECTURE.md 11.13).

## Open (next steps)

1. Done (branch acrodisp): Reader's display now matches 3.1's; the acro
   part compares the document pane pixel for pixel. Causes: USER sent
   WM_NCCALCSIZE with wParam FALSE from SetWindowPos (Reader's page view
   lays out its scroll bar and status bar there: US45, boot-test case
   nccalc); GDI never used a driver's device fonts, which is how ATM
   provides its Type 1 faces (Reader's text was TrueType, the trademark
   sign another glyph); VGA.DRV's BitBlt read no source byte past
   bmWidthBytes (ATM's glyph-image PBITMAPs); EnableScrollBar was a stub.
   ARCHITECTURE.md 11.13, 10.4. Tracing Reader: it is a self-loading
   program; KERNEL's EntryAddrProc now binds traced imports too.
2. Still different on w16's tree: w16's own fonts and art (the caption,
   the status bar's text in w16's small font).
3. Not checked: ATM's Control Panel (ATMCNTRL.EXE) showing ATM on, Type 1
   text in Write or other programs, printing (ATM hooks StartDoc..AbortDoc).
4. Two other pairs of GDI exports share their code (CreateBitmap and
   CreateUserBitmap, RealizeDefaultPalette and IsDCCurrentPalette); ATM
   hooks neither.

## Tools (in commit ba4595f, removed after it; restore with git show)

KERNEL `[w16]` settings, all investigation aids: `aliasoracle=1..3` (a data
alias of the last GetProcAddress'd procedure limited below it and grown a
byte per GP fault: how far a check reads; KERNEL's code and GDI's module
table compared before/after a hook; =3 logs GetProcAddress by name and the
GDI.53 import), `steptrace=MODULE` (its LibMain step by step to
C:\STEP.BIN: a word count, then 32 bytes a step, CS IP flags AX BX CX DX
SI DI BP SP SS DS ES and two words at SS:SP) with `steptraceload=FILE` (a boot
load, calls out of MODULE skipped: LSTEP.BIN), `steptracebait=1|SEG:OFF`
(the procedure at CreateDC's first call operand: BSTEP.BIN),
`steptracenp=1` (MODULE's code segments made not present while USER loads;
the not-present fault starts a trace wherever its code is entered:
NSTEP.BIN). Stepping KERNEL/GDI/driver code itself hangs or takes too long:
skip it. DOSBox-X has no debug-register watchpoints (DPMI 0B00h set, never
hit). Re-running a LibMain in the same boot hung (ATMSYS).

Hand runs on installation-05: /mnt/build/w16-runs/w16-atm2 (build/arun.sh
NAME [dropin args]: the installed drive build/atminst/c (w16 tree) or, with
INST=build/atminst/ref WD=WINDOWS, 3.1 with w16's KRNL386 (`SIDE=-r` for
Microsoft's); ACRO=1 adds Reader and its fonts; `-f
build/dos/GDI.EXE=WINDOWS/SYSTEM/GDI.EXE` w16's GDI on 3.1). Inputs:
/mnt/build/w16-atm-in, /mnt/build/w16-acro-in/acroread; installed drives
from the w16-atm run's build/atmtest.

## Test state

Branch atm2 at 32af8f3: make test passes; boot-test cases atm (install ok,
acro ok: 3455 red pixels of link text, 3.1 3406), acroread, appexit,
strstack, lbdir, gdi, gdik, gdifont, writefonts, kernel, k286, k386 ok.
Full boot test: 203 ok, 1 failure, lzexpand (quirks: eof, zero, long
matches), which fails the same way on a clean master build.

Branch atm301 (ATM 3.01, master merged at fc9479c): make test passes;
boot-test case atm: install ok, acro ok (the pane pixel for pixel), reader
ok (3519 red pixels, 3.1 3507; the pane 1735 pixels off: Reader's private
set has no Times or Helvetica Type 1 face and Reader takes the Multiple
Master instances from the TrueType faces those map to, w16 Sans and Serif
on w16; with Liberation substituted the text changed again; so the
reader part counts the link text). Run with W16_ATM_DIR=/mnt/build/w16-atm-in,
W16_ACROREAD_DIR=/mnt/build/w16-acro-in/acroread,
W16_ACROATM_DIR=/mnt/build/w16-acro-in/c and
W16_STAROFF_ISO=/mnt/build/w16-staroff/STAROFF.ISO (`-e` to remote-test.sh).
Full boot test after the merge: 212 ok; failures lzexpand (as on master),
holdbtn, treek386 and trails (all pass rerun alone on the branch, as on
master: timing under the host's load), and atm reader's pane (since
counted, above).
