# Program Manager audit triage (second audit)

An outside, read-only correctness and 80286 performance audit of
`shell/progman/` (PROGMAN.EXE, the 3.x and 2.x builds; written by another
AI model, not in the repository) listed 1 Critical, 6 High, 9 Medium, 5
Low and 10 performance findings (C1, H1-H6, M1-M9, L1-L5, P1-P10 here, in
its order). Each was checked against the code, and against Windows 3.1
(black box: Microsoft's PROGMAN.EXE on the reference install, run time
only) wherever a fix would change what a user or program sees. The
audit's line numbers were close; several mechanisms and severities were
not. An earlier audit's triage (2026-11-22) is in git history
(`docs/notes/progman-audit-triage.md`, removed in 3861655); where it
already ruled on a claim, that is said.

Verdicts: **REAL** (confirmed; fixed), **PARTLY** (part of the claim
holds; that part fixed), **FALSE** (the claim is wrong), **3.1-BEHAVIOUR**
(3.1 does the same: kept), **HARDENING** (malformed input or out of
memory only; fixed when cheap and invisible to working programs).
Performance: **WORTHWHILE** (done) or **NOT-WORTHWHILE**.

Count: REAL 7, PARTLY 4, HARDENING 5, FALSE 3, 3.1-BEHAVIOUR 2;
performance WORTHWHILE 5, NOT-WORTHWHILE 5.

## Probes

All on the reference 3.1 (Standard mode), Microsoft's PROGMAN against
w16's, unless said:
- **SNAP scenarios** (`tests/pmscenarios.sh`; new in `tests/scripts/pm/`):
  `audscroll` (Main dragged by its corner into the band where its items
  fit without bars but not beside either, from no bar, the horizontal
  bar only, the vertical bar only, both bars), `audcwdgrp` (a bare
  `Group1=MAIN.GRP`, File > Run > Browse to `C:\`, an item deleted),
  `audnogrp` (no groups: the File menu's states), `audhotmods` (items
  whose shortcut keys have every modifier byte 00h-07h,
  `tools/mkbadgrp.py HOTMODS`), and the old `movecopy` (its `dump` gives
  the Move dialog's styles).
- **Real keys** (`tests/inputrun.sh`, `tests/scripts/input/pmhotkey.txt`;
  boot-test case `pmhotkey`): the Shortcut Key field with Q, Ctrl+Shift+W,
  Alt+Shift+E, Shift+T, Ctrl+R, Ctrl+Alt+Shift+Y, then Alt+F4 in it; the
  dialog again and Alt+B (Browse's mnemonic) in it.
- **Ended by another program** (boot-test case `pmendsess`): SNAP from
  WIN.INI's `load=` with Program Manager the shell moves its frame and
  calls ExitWindows; PROGMAN.INI afterwards.
- **WinHelp's owner** (`tests/helpscenarios.sh all`, THELP's log of
  WM_WINHELP's wParam, the caller's window).
- **Windows/386 2.11** (the 2.x build, `tests/w386run.sh`, SNAP2):
  `tests/scripts/pm2/ctrltab.txt` (Ctrl+Tab, Ctrl+Shift+Tab, Ctrl+F6),
  and Change Icon given `tools/mkbadicon.py`'s files, master's 2.x build
  against the new one.
- **Timing** (`tests/apps/pmperf.c`, PMPERF.EXE from `load=`, Program
  Manager the shell): 200 repaints of one item's cell (what a change of
  the selection repaints) and 50 of the whole group, in a group of 300
  items (`tools/mkbadgrp.py MANY` on top) and in Main (8 items); normal
  and maximised; DOSBox at full speed and DOSBox-X as an 80286.

## Critical

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| C1 | REAL | group_rescroll decided each bar from the current client area and called itself whenever a bar changed it. Where the items fit with no bar but not beside either bar, the horizontal-only and vertical-only states turn into each other for ever. Reproduced (`audscroll`): Main (items about 360 x 135) dragged from 340 x 202 (horizontal bar) to 376 x 170 broke the window (no caption text, half-drawn bars, MAIN.GRP written wrong). 3.1: no bar at 376 x 170 coming from every state (none, either bar, both). | The bars are decided once from the client area without bars (a bar one way taking room from the other); no recursion. `audscroll` now equals 3.1's screens in all seven states. The audit's "two passes" would have kept the old answers outside the band and a wrong one in it. | 9c86c81 |

## High

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| H1 | REAL | write_file opened `g->path`, PROGMAN.INI's spelling. A bare `Group1=MAIN.GRP` is found through OpenFile's search, but OF_CREATE makes it in the current directory, which COMMDLG's Browse moves. `audcwdgrp`: after Run's Browse to `C:\`, deleting an item wrote a new `C:\MAIN.GRP` and left `C:\WINDOWS\MAIN.GRP` unchanged; 3.1 rewrote `C:\WINDOWS\MAIN.GRP`. | The file read (`g->full`) is written; a file written first by name keeps its full name from then on. `audcwdgrp`: files equal to 3.1's. | 9c86c81 |
| H2 | HARDENING | group_choice and ico_find read `n * 14` / `n * 16` bytes as a WORD: past 4681 / 4096 entries the count wraps and only a few bytes are read into the larger block. Not a fault: the far offsets wrap inside the block's first 64K, so the choice falls on zeroed entries (the earlier triage's H10 found the offsets themselves harmless). BIGICO.ICO (4097 entries, `tools/mkbadicon.py`) on the 2.x build: an icon either way. | Directories larger than a segment (0FFF0h) refused; the entry offsets computed as WORDs. | 9c86c81 |
| H3 | HARDENING | ne_find's loops tested `p + 8 <= end` in 16 bits: at offset 0FFF8h or more p + 8 wraps to a small offset and passes, and `(end - p) - 8` underflows. BADNE.EXE (`tools/mkbadicon.py`: a resource table of 0FFFDh bytes from the NE header's offset 2, a second type at table offset 0FFFAh) hung Windows/386 2.11 completely in Change Icon with master's 2.x build (no screen after it, the run timed out); the new build says "C:\BADNE.EXE contains no icons." (In the 3.x build this reader runs only when SHELL cannot read the file.) | `(WORD)(end - p) >= 8` in all three loops. | 9c86c81 |
| H4 | PARTLY | The claim: the field's WM_SYSKEYDOWN handling breaks Alt mnemonics and Alt+F4. Real keys (`pmhotkey`): Alt+B opened Browse on w16 as on 3.1 (the mnemonic comes from WM_SYSCHAR, which TranslateMessage makes whatever the control does with the key down) - FALSE; Alt+F4 in the field does not close the dialog on 3.1 either - 3.1-BEHAVIOUR, and the audit's fix (passing it on) would have closed it. What was wrong: w16 recorded Alt+B and Alt+F4 as "Ctrl + Alt + B/F4"; 3.1 leaves the field as it is for keys with Alt alone. | Keys with Alt alone change nothing (see M5 for the rest of the rule). `pmhotkey`: every screen equals 3.1's. | 9c86c81 |
| H5 | REAL | 2.x read_all returned "no file" (length 0) when the file exists but could not be opened (sharing, no handles), was out of memory, or read short or failed; pm_WritePrivateProfileString then replaced PROGMAN.INI with a file of the one key. | read_all reports "not read" for everything but DOS errors 2 and 3 (file, path not found), and a short read; the writer leaves such a file alone. | 9c86c81 |
| H6 | HARDENING | DOS 3.0 and later return only the volume label for find-first with attribute 08h (Windows/386 2.11 needs DOS 3); DOS 2 returned files as well. So FALSE on the systems 2.11 runs on; a stale attribute from the previous drive could label a drive whose search failed, though. | Entries without the label bit are passed over (find-next), and the attribute is reset per drive. | 9c86c81 |

## Medium

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| M1 | HARDENING | cItems above 16380 makes the slot arrays (far pointers) larger than a segment; their offsets wrap. A real file cannot have that many items (each needs a 24-byte record and its strings in 64K); only slots sharing records, a made-up file. | Such a file is refused; grow_slots stops at a segment of slots. | 9c86c81 |
| M2 | HARDENING | The XOR-size test `((cx * bits + 15) / 16) * 2 * cy * planes` wraps past 4G for a damaged header (e.g. 24 bits a pixel and widths near 64K), letting CreateIcon read past the cached bits. | make_icon first requires a row of all planes within 65024 bytes, which keeps the products in range (one inserted test; valid_file's 3.1 rule unchanged: a file it accepts this way gets the default icon). Kept apart from the 24-bit icon work going on in the same code. | 9c86c81 |
| M3 | REAL | No WM_ENDSESSION. `pmendsess`: with Program Manager the shell and its frame moved, another program's ExitWindows: 3.1 wrote `Window=20 20 520 350 1`, w16 nothing. | As the shell, WM_ENDSESSION (wParam TRUE) saves the settings as File > Exit Windows does, unless that exit already saved them. Not as the shell nothing is saved (observed earlier, kept). | 9c86c81 |
| M4 | 3.1-BEHAVIOUR | 3.1's Program Manager passes the dialog's window to WinHelp for a dialog's Help (THELP: WM_WINHELP from 1580h, 1538h, 1598h, the frame's 1168h only for the Help menu); w16's does the same. | Kept. | - |
| M5 | REAL | `audhotmods`: 3.1 shows the modifier byte as it is, in the order Ctrl, Shift, Alt: 00h "Q", 01h "Shift + Q", 02h "Ctrl + Q", 03h "Ctrl + Shift + Q", 04h "Alt + Q", 05h "Shift + Alt + Q", 06h "Ctrl + Alt + Q", 07h "Ctrl + Shift + Alt + Q"; w16 showed "Ctrl + Alt + " before every key and "Shift + " after it. Typing (`pmhotkey`): two or more of Ctrl, Shift, Alt are kept as pressed (Ctrl+Shift+W "Ctrl + Shift + W", Alt+Shift+E "Shift + Alt + E"); none, Ctrl or Shift alone get Ctrl and Alt added (Shift+T "Ctrl + Shift + Alt + T"); w16 always stored Ctrl+Alt (Ctrl+Shift+W became Ctrl+Alt+Shift+W). | The field shows and takes keys by that rule; the "Ctrl + Alt + " string resource went. | 9c86c81 |
| M6 | PARTLY | 2.x Browse: a drive the drive list chose but DOS refused left the list showing it while the folders were the old drive's - real. A "drive" that is no letter went to DOS (INT 21h 0Eh ignores it) and CB_GETCURSEL -1 went to CB_GETLBTEXT (pmcombo returns CB_ERR, t unset) - harmless but sloppy. dos_chdir's failure ignored: the lists show where DOS is, which is right. | Drives only from a letter; the drive list shows the current drive after every change; the selection checked. | 9c86c81 |
| M7 | FALSE | destroy_child clears CW_ACTIVE first because the window is going: the earlier triage (M19) found its missing deactivation harmless (the group only repaints on it); the group ignores WM_MDIACTIVATE's lParam; the menu rebuilt twice is the same menu. | None. | - |
| M8 | PARTLY | 2.x pm_TranslateMDISysAccel: Ctrl+Tab missing - real (master's 2.x build on 2.11: Ctrl+Tab did nothing; the 3.x build's users have it, boot-test case pmitems uses it). Ctrl+Alt+F4/F6 taken: so does 3.x MDI's TranslateMDISysAccel (w16's USER, as observed for 3.x MDI, does not look at Alt). | Ctrl+Tab as Ctrl+F6; with Shift the previous window (WM_MDINEXT's lParam, as 3.x). On 2.11 (`ctrltab`): Ctrl+Tab, Ctrl+Shift+Tab and Ctrl+F6 move as 3.x does. | 9c86c81 |
| M9 | FALSE | s_len's int: the callers that can meet strings past 32K (s_append, the DDE group listing) use WORD lengths since the earlier audit (M20, L6); the rest fail safely (a negative size makes an allocation fail). s_itoa(-32768) and s_atoi's wrap: the earlier triage's L17, L18 (FALSE). | None. | - |

## Low

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| L1 | PARTLY | add_tag: cbtags is a WORD; a DDE working directory near 64K would wrap it - hardening. icon_bits: `have < 12` cannot happen (an HICON's block always holds its header; earlier M4: FALSE); its WORD sizes wrap only for icons past 64K. icon_bits is being changed for 24-bit icons on another branch: left to it. | add_tag refuses past a segment. | 9c86c81 |
| L2 | REAL | No capture: a press on an item whose button came up outside the group left drag_rc set, and a later press on an empty place followed by a move dragged the selected item. | A press clears it before the hit test. | 9c86c81 |
| L3 | 3.1-BEHAVIOUR | `movecopy`'s dump: 3.1's To Group combo box is 50010303h (CBS_DROPDOWNLIST, CBS_SORT, CBS_HASSTRINGS, WS_TABSTOP; no WS_VSCROLL), w16's the same. | Kept. | - |
| L4 | REAL | `audnogrp`: with no groups 3.1 grays Open, Move, Copy, Delete and Properties (state 3); w16 left Open, Delete, Properties enabled (Properties was never in its list). Also found: w16 wrote an empty `Order=` on exit, 3.1 none. | file_grayed with no group; Properties in the list; no Order= without groups. `audnogrp`: 0 pixels, PROGMAN.INI equal. | 9c86c81 |
| L5 | FALSE | pm_ModifyMenu is only called with MF_BYCOMMAND (earlier triage M18). | None. | - |

## 80286 performance

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| P1 | WORTHWHILE | paint drew every item for any update (clipped), title_rect measured every title with DrawText (and selected the font) at each paint, hit test and rescroll. PMPERF, 300 items: a cell's repaint 269 ms (DOSBox-X 80286: 294 ms), the whole group 282 ms; Main: 9.6 ms and 17.6 ms. | Each title's size measured once (when the name is set); paint skips items outside the area to paint; colours read once. 300 items: 4.9 ms (286: 5.5 ms) a cell, 21 ms the whole group (36 ms maximised); Main: 2.2 ms and 15.4 ms. Screens unchanged (every pmscenarios and boot-test comparison). | 9c86c81 |
| P2 | NOT-WORTHWHILE | iconx.c's per-row reads, divides and SetPixel: only when SHELL cannot read a file (3.x) or on 2.x; a real speed-up needs another way of making device bitmaps on 2.x, which has no DIBs. | None. | - |
| P3 | WORTHWHILE | parse_command appended each argument character with s_append (a GlobalReAlloc and a length scan each), twice per EXECUTE. | One block of the argument's span. ddescen unchanged. | 9c86c81 |
| P4 | WORTHWHILE | file_menu_state asked WM_MDIGETACTIVE seven times per popup. | Once (part of L4's change). | 9c86c81 |
| P5 | WORTHWHILE | KERNEL keeps one private profile: PROGMAN.INI, SYSTEM.INI (ProgmanUnlimited), PROGMAN.INI (Window=), SYSTEM.INI (shell=), PROGMAN.INI read each file again. | ProgmanUnlimited read beside shell=: two file reads fewer at start-up. | 9c86c81 |
| P6 | NOT-WORTHWHILE | Change Icon's list is filled in WM_INITDIALOG, before the dialog is shown; refilled after Browse the repaint waits for the message loop anyway (SHELL's ExtractIcon per icon is the cost). | None. | - |
| P7 | WORTHWHILE (copy loop) | 2.x mem_realloc copied with a DWORD counter. The O(N^2) s_append use: no long chains of appends remain (the DDE listing doubles since the earlier audit). | A WORD counter. | 9c86c81 |
| P8 | NOT-WORTHWHILE | 2.x Browse sorts subdirectories by selection and makes a brush per folder drawn: tens of entries, a few rows. | None. | - |
| P9 | NOT-WORTHWHILE | 2.x pm_CreateIcon's array grows by one, pm_DrawIcon makes a DC per icon: groups of tens of items. | None. | - |
| P10 | NOT-WORTHWHILE | 2.x rebuild_menu: a handful of groups. | None. | - |

## Also seen, not changed

- 2.x on Windows/386 2.11: when the Main group is deactivated (Ctrl+F6 in
  master's build too) its selected item disappears until repainted
  otherwise. Pre-existing, not from this audit; not looked into further.
- w16's menu command IDs differ from 3.1's (3.1's New is 0065h, w16's
  0064h; `audnogrp`'s dumpmenu). Programs that post WM_COMMAND to
  Program Manager would notice. Not looked into.
- `helpscenarios all`: the HELP_PARTIALKEY block's topic word differs
  (01h on 3.1, other bytes with w16's PROGMAN): USER leaves that word of
  its block unset for the command, both runs on Microsoft's USER; the key
  string ("") is the same.

## Tests (2026-11-30, installation-05)

- `make test`: pass (cpucheck: PROGMAN.EXE 0 problems).
- `tests/pmscenarios.sh`, all 40 scenarios (the four new ones with
  their baselines): ok; seven older shots now below their baselines
  (566 pixels each, not from this change: left as they are).
- Boot-test cases pmhotkey, pmendsess, pmkeys, pmitems, pmarrange,
  w16groups, pmdrop, pmclose, ddescen (18 of 18), runbrowse, icons,
  helpmenus, mdimax, missingdll, about: ok.
- `tests/helpscenarios.sh`: file and more ok; all differs only in
  HELP_PARTIALKEY's unset topic word (the same with master's build).
- 2.x build on Windows/386 2.11: the seven `tests/scripts/pm2` scripts
  give master's screens and files (one shot of browse differs: master's
  build left a minimised group's icon unpainted there, the new one shows
  all three), `ctrltab` as described under M8.
- Full boot test: 219 ok, 9 failed. Run again: swppaint, writefonts,
  cplclick, olesvr, treek386 ok (load: treek386's was Notepad's caret);
  svgatree failed once more beside other runs and passed alone (as
  master's build did); holdbtn (US26's arrow repeat timing, no Program
  Manager code) fails the same with master's build; lzexpand quirks and
  trails timed: known flaky on master.
