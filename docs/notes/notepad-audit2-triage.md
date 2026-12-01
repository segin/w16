# Notepad audit 2 triage

A second outside, read-only audit of `shell/notepad/` (written by another
AI model; not in the repository) listed 2 High, 2 Medium and 3 Low
findings and 4 80286 performance items (H1-H2, M1-M2, L1-L3, P1-P4 here,
in its order; L1 and L3 each hold two claims, a and b). Each was checked
against the code and, where a user could see it, against Windows 3.1's
Notepad black-box: Notepad scenarios on the reference 3.1
(`tests/npscenarios.sh`, Microsoft's Notepad against w16's, both on 3.1's
USER), GDI's calls logged where printing was in question (`REFRUN_GDLOG`,
the new `; jobs` directive) and timings on an emulated 80286 (DOSBox-X,
`REFRUN_CPU=286 REFRUN_CYCLES="fixed 3000"`, SNAP's new `sendtime`
command: the ms a SendMessage took, by GetTickCount, 55 ms steps). The
first audit's triage (`docs/notes/notepad-audit-triage.md`, in git
history at 912b33e) had settled none of these; its L1 verdict on the
untitled name was wrong (below).

Verdicts: **REAL** (confirmed; fixed), **PARTLY** (part of the claim
holds; that part fixed), **FALSE**, **3.1-BEHAVIOUR** (3.1 does the
same: kept), **HARDENING** (no visible effect; fixed when cheap),
**WORTHWHILE** / **NOT-WORTHWHILE** (performance, measured).

Status: every finding has a verdict and is closed (2026-11-30).

## High

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| H1 | PARTLY | The new edit control was made 0 x 0 and given the text (EM_SETHANDLE) before `place_edit` sized it: a wrapping control laid the text out at no width, then again at its width (on w16's USER a line a character until the line table found no room; "the rest stays on the last line", so no failure). The claimed IDS_WRAPLARGE from about 20K: FALSE. w16's Notepad on 3.1's USER wrapped 20000, 24000, 28000 and 40000 bytes of 64-character lines with no message (probe, logged state: no box, the wrapped style); 3.1's own refuses 28000 and 40000 (as ARCHITECTURE 15.1 has it). | `make_edit(wrap, placed)`: Word Wrap's control is made where it goes, so the text is laid out once; `place_edit` no longer follows. Timing: see P2. Test: NP15 (`wrapmod`, 24000 bytes wrapped, 0 pixels), NP5, NP11. | d30ec57 |
| H2 | REAL (the wrong-file part: FALSE) | `set_text` sent WM_SETTEXT while the control's block still held the old text; the block grows (LocalReAlloc) and needed room for both. Probe: 30000 bytes open, then File > Open of 40000: 3.1's Notepad opened it, w16's said "The C:\B40.TXT file is too large for Notepad" and was left untitled. The old file shown under the new name needs a failed WM_SETTEXT of the same length: the block already holds that length, so it does not fail (w16's USER: `grow` returns at once; 3.1: 30000 of c over 30000 of a showed c, 0 pixels). | `edit_empty`: before WM_SETTEXT the block is swapped for a new 1-byte one (EM_SETHANDLE) and freed (as the SDK tells the application to). Clearing with SetWindowText would not do: neither USER shrinks the block on WM_SETTEXT. Test: NP14 (`reopen`: a, c, b, d; all identical with 3.1). | d30ec57 |

## Medium

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| M1 | PARTLY | ABORTDOC after a failed NEWFRAME: REAL by the SDK (3.1 SDK vol. 3, ABORTDOC and STARTDOC: after a printing error or a cancelled print, GDI has already ended the job; neither ENDDOC nor ABORTDOC is to be sent). Not observable on 3.1 (no failing page could be made). STARTDOC's error code discarded: FALSE: the SDK gives STARTDOC only -1 for any error, which is the SP_ERROR w16 used. | ENDDOC only when every page went out, ABORTDOC only for a Cancel between pages (NEWFRAME did not fail), nothing after a failed page. | d30ec57 |
| M2 | 3.1-BEHAVIOUR | 3.1's Notepad leaves the Find dialog enabled while it prints: with Find up and 50000 bytes printing to Generic / Text Only, the dump during "Now Printing" has Find at style 94C800C0 (no WS_DISABLED) on 3.1, and w16's state is identical. | None (NP17 keeps it so). | - |

## Low

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| L1a | REAL | "Cannot print the  file" for an untitled text. The first audit called it unreachable on 3.1; it is reachable: a `device=` printer whose driver file is missing enables Print, and 3.1 then says "Cannot print the (Untitled) file. Be sure that..." (probe). Also found: w16's Notepad stopped there at a system-modal KERNEL box (CreateDC looking for the driver; SNAP could not go on) where 3.1's showed only its own message, without even calling CreateDC (GDI's log). | The messages name an untitled text with IDS_UNTITLED; the printer's DC is made with SetErrorMode(SEM_NOOPENFILEERRORBOX). Test: NP16 (`printerr`, 0 pixels, states identical). | d30ec57 |
| L1b | REAL (a different defect than claimed) | The job's name (STARTDOC, what Print Manager shows): w16 passed the file name alone ("PR50.TXT", 8) or "" untitled; 3.1 passes the title: "Notepad - PR50.TXT" (18 bytes), "Notepad - (Untitled)" (20), and "Notepad - PR.TXT" for `c:\pr.txt` (capitals, as the title) (GDI's calls logged). The 31-character cap is HARDENING: on 3.1 the title's name is at most 8.3 (a longer command-line name answered Yes stays untitled), so its job names stay within 22; w16 can title a longer name (recorded in ARCHITECTURE 15.1), so it cuts at the SDK's STARTDOC maximum. | The name made as the title, cut at 31 characters (the SDK's STARTDOC maximum). Test: NP17 (`printjob`, `; jobs`: each STARTDOC's length and bytes, ENDDOC). | d30ec57 |
| L2 | HARDENING | WM_COMMAND sent the swapping control's notifications (ID 15, its window not `g_edit` yet) to `command()`; no command has ID 15, so they only re-read the scroll positions. | Any control's notification is handled as one (only `g_edit`'s count), never as a command. | d30ec57 |
| L3a | HARDENING | Print Setup's DEVMODE and DEVNAMES were never freed; KERNEL frees a task's blocks when it ends. | `print_end` frees them on WM_DESTROY. | d30ec57 |
| L3b | REAL | `/P` with a file that cannot be opened: 3.1 shows "Cannot open the C:\NOSUCH.TXT file. Cannot print the file because it can't be found..." (IDS_PRINTOPEN) over its window, which is up and untitled, then ends; w16 showed IDS_CANTOPEN with no window. | `file_load(path, LOAD_PRINT)` gives IDS_PRINTOPEN; with `/P` the window is shown before the file is read. Test: NP16 (0 pixels). | d30ec57 |

## 80286 performance

Measured on DOSBox-X emulating an 80286, `cycles=fixed 3000`
(emulated time: independent of the host's load), SNAP's `sendtime`
around WM_COMMAND, w16's Notepad on 3.1's USER before and after the
fix, 3.1's own Notepad beside it:

| Operation | 3.1's Notepad | w16 before | w16 after |
|---|---|---|---|
| Word Wrap on, 20000 bytes of 64-character lines | 934, 878 ms | 16972, 16917 ms | 2417, 2416 ms |
| Word Wrap off, the same | 2087, 2087 ms | 604, 605 ms | 549, 549 ms |
| Print, 20000 bytes to Generic / Text Only (a file) | 1757, 1483 ms | 2252, 2142 ms | 1483, 1374 ms |

(the first fix, the control made in place, gave 4449 ms; hiding the
horizontal bar before the control is made, 2417.) Find could not be
timed this way: under the emulated 80286 COMMDLG's modeless Find dialog
did not close on SNAP's posted Escape or Cancel click, so `sendtime`
reached the dialog, not Notepad (0 ms each time, nothing done; on 3.1 a
50000-byte text also left no room for the dialog: "Not enough
memory"). Its verdicts rest on the work counted instead.

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| P1 | WORTHWHILE (counted, not timed) | `same_at` called `lower()`, a far call to USER's AnsiLower, for the text's character and the Find text's at every position: two far calls a character, about 100000 for a search through 50000 bytes, against 255 now for the table. | `fold[256]` made once a search by calling AnsiLower for each character code (USER's semantics, accented letters too), the Find text folded once, the text compared by table. | d30ec57 |
| P2 | WORTHWHILE | Word Wrap on: 16972 ms before, 2417 ms after (table above). | H1's fix. | d30ec57 |
| P3 | WORTHWHILE (counted, not timed) | Every Find Next allocated a block of the text's size and copied it a byte at a time in C (a far load and store, a compare with the length and with 0 per byte); now no copy for Find, and Save and Print copy with `rep movsw`. | Find searches the control's block in place (`edit_lock`), no copy; `edit_text` (Save, Print) copies with `rep movsw` and finds a NUL with `repne scasb`. | d30ec57 |
| P4 | WORTHWHILE | GDI's log of printing 50000 bytes: 12278 GetTextExtent calls from w16's Notepad (GetTabbedTextExtent, about 12 a line: the doubling search from 1), 1704 from 3.1's. Print of 20000 bytes: 2252 ms before, 1483 ms after (3.1: 1757). | `fit` asks for the whole line first when it has at most 128 characters (its extent cannot pass 16 bits). | d30ec57 |

## Beyond the audit

- 3.1's Word Wrap, on or off, marks a non-empty text changed (closing
  then asks to save it), an empty one unchanged, even one typed and
  deleted; w16 kept the flag as it was. Fixed (NP15).
- 3.1's Notepad takes a command-line file name in capitals ("Cannot find
  the C:\ABC...Z.TXT file" for `c:\abc...z.txt`). Fixed (AnsiUpper in
  `parse_cmdline`).
- With a long command-line name answered Yes to "create a new file?",
  3.1 stays untitled, w16 takes the name as its title: recorded in
  ARCHITECTURE 15.1, not followed (the rule not probed further).
- On w16's USER (`NP_W16FILES`) wrap, wrapmod, reopen and large give 0
  pixels; find differs by USER's own dialog art, the same before the fix.

Tests: the 18 Notepad scenarios on 3.1 (all pass; the new NP14, NP15,
NP16 fail with the Notepad before the fix), `make test` (with
`tools/cpucheck.py`), boot-test cases input (kbtype), editwrap,
edit32k, tabs, runfront, sbdrag on the final code (all pass); an earlier
full boot test of this work had input failing once at its boot screen
(passed on the rerun) and only known-unreliable cases otherwise.
