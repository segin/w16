# File Manager (WINFILE.EXE): triage of an outside audit

An outside correctness and 80286-performance audit of `shell/winfile/`
listed 3 critical, 14 high, 20 medium and 14 low findings and 13
performance items. Each was checked against the code and, where 3.1's
behaviour decides, against Windows 3.1's WINFILE.EXE observed at run time
(black box only: `tests/wfobs.sh` scripts, never its binary or Microsoft's
published source). Line numbers in the audit were often a little off; the
mechanisms are judged below.

Verdicts: REAL (a bug as described), PARTLY (part of it, or another
mechanism), HARDENING (no failure seen in use, made safe), 3.1-BEHAVIOUR
(3.1 does the same: kept), FALSE, UNSURE (3.1's behaviour not known:
left). Performance: WORTHWHILE or NOT-WORTHWHILE, on an emulated 80286.

Commits (branch `wfaudit`): A = "copies of 32 KB and more, directories
copied as 3.1 does", B = "Search with no match as 3.1, the search's stack
bounded", C = "the rest of an outside audit's findings, and its speed
items", R = "brushes and pens made at each use again", T = "Tests: WF08
masks the copy's date and time".

## New observations of 3.1 (obs WF22-WF25; WF26, WF27 time it; `tests/scripts/winfile/obs/`)

- obs WF22 (DOSBox-X: its DOS sets file times, DOSBox's fakes 5701h):
  copies keep their source's date and time (5/20/92 12:34:56 both);
  the tree's Copy of C:\WFTEST to D:\WF makes D:\WF\WFTEST; the tree's
  "From" is "C:\WFTEST" with no blank after it.
- obs WF23: a directory copied or moved to X goes into X as its own name,
  X made if need be (BETA to a new C:\NEWB: C:\NEWB\BETA; ALPHA to
  C:\WFTEST\EMPTY: inside it; ZULU moved to a new C:\NEWZ: C:\NEWZ\ZULU);
  the tree shows what was made, the new parents opened; after the Move
  the line where the caret was (A.PIF) is selected. Copying BETA into
  itself or into C:\WFTEST\BETA\SUB: a STOP box "Error Copying File",
  "Cannot copy C:\WFTEST\BETA: The destination directory is a
  subdirectory of the source.", the Copy box gone after OK. Expand All
  keeps the selected directory selected.
- obs WF24: Search for a pattern nothing matches: no Search Results
  window, a box titled "Search Results: " saying "No matching files were
  found.", the directory window still active, its status bar
  "Directories read: 1" (not done in w16: its status bar keeps what it
  had). A deep tree gets a horizontal scroll bar with a thumb.
- obs WF25: Cancel in Confirm File Replace ends a multi-file copy (W2.BIN
  and W3.BIN not copied); a Move into its own subdirectory: "Error Moving
  File", "Cannot move C:\WFTEST\BETA: ...", nothing made.
- Not observed (no floppy run): Format's Make System Disk, Quick Format
  on a disk of another capacity, a label with illegal characters, copies
  to A:\. DOSBox's DOS answers 4300h on a root, which MS-DOS does not,
  so a copy to C:\ cannot show the difference here.

## C1 first

Reproduced: scenario WF22 copies files of 33,000 to 123,456 bytes every
way 3.1 offers (the tree's Copy of a directory, list Copy to D:\ and on C:,
list Move to D:, a drag onto drive D:'s icon, a Ctrl+drag onto BETA). On
master every copy w16 made was 0 bytes and the moved source was gone;
3.1's were whole. `copy_file` read 32768 bytes into an `int`: the count
came back -32768, taken for the end. Fixed (A): 0x7E00-byte reads, a read
error fails the copy (the partial file removed, a moved source kept).
WF22 brings every copy back and compares it with 3.1's byte for byte, and
shows D:\ in All File Details under DOSBox-X: dates and times kept.

## Critical

| # | Verdict | Evidence | Commit |
|---|---|---|---|
| C1 | REAL | above | A |
| C2 | REAL | No check in `do_copy`/`copy_tree`; recursion C:\FOO\FOO\... at ~475 B a level on a 12 KB stack. 3.1 refuses with "Error Copying File"/"Error Moving File" (obs WF23, WF25); w16 now the same, before anything is made. Test WF23 | A |
| C3 | PARTLY | Real wrap past 455 expanded directories with children (`p + PATHLEN*k` through a far pointer), but the 16-bit offset wraps inside the segment: earlier saved paths overwritten, not a GPF. Not reproduced (455 expanded). The paths now go in an arena list | A |

## High

| # | Verdict | Evidence | Commit |
|---|---|---|---|
| H1 | REAL | `13 * k` in `int`: negative at 2,521 selected names (writes before the block), wraps the far pointer at 5,041. Slots of 16 bytes through `__AHINCR` now; restore walks both lists together | C |
| H2 | PARTLY | NULL `item()` only with an empty tree (root not allocated); a path shorter than "C:\" read past its end; a drive letter that is not one (a hand-written dirN) gave a negative shift. All guarded | A, C |
| H3 | REAL | `split_bar` shared by all windows, no `WM_CANCELMODE`, not reset when its window goes: later moves kept dragging a bar. Now per window, ended on WM_CANCELMODE and destroy | C |
| H4 | REAL | 14 bytes an item but a selected directory is written as its full path: a directory of subdirectories, Select All, overran. Sized from the names now (and a running end, P10) | A |
| H5 | REAL on MS-DOS | `dos_getattr("C:\")` fails on MS-DOS (a root has no entry), so a copy to "C:\" tried to create a file named "C:\". DOSBox's DOS answers it (not visible in tests). `is_dir` takes a root and a trailing "\" | A |
| H6 | REAL | Only ".." selected: `next_name` writes nothing and `name` was used unset | C |
| H7 | REAL | `copy_sys`: no GlobalAlloc check, a short write ignored (TRUE returned), a read-only IO.SYS on the disk not replaced | C |
| H8 | REAL | `SuperDlgProc` locked an unchecked `GlobalAlloc`; `op_from` (NULL when out of memory, or now past 64 KB) locked unchecked in three boxes | C |
| H9 | REAL | Observed (obs WF24): w16's box said "Search Results" twice (two `load_str` into one buffer); 3.1's is titled "Search Results: " and says "No matching files were found." | B |
| H10 | PARTLY | Recursion ~330 B a level, up to 32 levels: past the 12 KB stack in a deep tree. Now one path buffer, a level a find buffer and a length. "run_search inside SearchDlgProc": FALSE, the box is gone from the screen (EndDialog) as on 3.1 | B |
| H11 | REAL | Observed: after a fruitless search w16 left no active MDI window, its keys went nowhere (obs WF24 E05/E06). 3.1 makes no window; a later empty search closes it through `WM_MDIDESTROY` | B |
| H12 | REAL | `prog` unset when the class has no open command, then printed. The line is built from its parts now: no `prog[64]` | C |
| H13 | REAL | `assoc_from` NULL when the selection's text could not be made | C |
| H14 | REAL | `GlobalAlloc` unchecked before `hmemcpy`; the DC made without a bitmap | C |

## Medium

| # | Verdict | Evidence | Commit |
|---|---|---|---|
| M1 | HARDENING | A failed start returned without freeing the font, the strip, the hook; the hook's instance never freed. One cleanup for both | C |
| M2 | REAL | `read_children` turned redrawing on inside `tree_read`/`tree_refresh`/`tree_expand` (paints mid-rebuild); left to the callers now | A |
| M3 | REAL | Partial Details to All File Details kept the old horizontal extent | C |
| M4 | REAL | 3.1's tree scrolls sideways (obs WF24 E06). Extent: the widest line's selection box (3.1's exact width UNVERIFIED) | A |
| M5 | FALSE | `i` is always below the count: `LB_GETITEMRECT` succeeds. The result is checked anyway (no cost) | C |
| M6 | REAL | `GetFocus() == d->dirlb` with both NULL when the window is made: the new list took the focus | C |
| M7 | REAL | A failed post (3.1's queue holds 8) left `cdr_posted` TRUE for good: no more rereads | C |
| M8 | PARTLY | The geometry read, then the chosen capacity written regardless: a quick format of a 720 KB disk as 1.44 MB wrote a wrong boot sector before failing. Now refused when they differ (3.1's answer UNVERIFIED) | C |
| M9 | REAL | `fmt_system` set, never used. The system files are copied after the format now (3.1's sequence UNVERIFIED: no floppy run) | C |
| M10 | REAL | The capacities were the first floppy's, whatever Disk In said, and not refilled on a change | C |
| M11 | REAL | Observed (obs WF25): 3.1's Cancel ends the copy; w16 went on with the next file. Test WF23 | A |
| M12 | REAL | Rename's selection fix-up indexed `src + s_len(d->path)` for a name outside the window's directory | A |
| M13 | REAL | `sectors * heads` of a foreign boot sector in `int` could be 0: a divide by zero in Quick Format and Copy Disk. Bounded to a floppy's | C |
| M14 | HARDENING | INT 13h 18h before a format (a lower density in a high-density drive needs it on some BIOSes); its failure ignored. Not testable in DOSBox | C |
| M15 | REAL | A drop list past 64 KB wrapped the `WORD` offset; the block leaked when the post failed | C |
| M16 | UNSURE | Whether 3.1 destroys an extension's popup on reload or leaves it to the extension: needs a probe (FMX). Unchanged | |
| M17 | PARTLY | A search started from no drive letter gave a bad drive; with no window the extension's buffer was left as it was. Both answered now (zeros: UNVERIFIED what 3.1 gives) | B |
| M18 | 3.1-BEHAVIOUR | After a declined drop 3.1's dragged lines stay without pictures too (obs WF11). Kept. Open: during a second drag (WF22 S04) w16 blanks a line 3.1 does not (UNSURE which lines 3.1 counts as dragged) | |
| M19 | PARTLY | A drop below a Name-view column's last line went to the next column's first (perhaps a directory): REAL, fixed. `x / 44` negative: FALSE (client coordinates). `dx*dx + dy*dy` overflowed `int`: a fast first move started no drag, REAL, fixed | C |
| M20 | PARTLY | Search Results' entry gone since the search: fields unset, REAL, fixed. A negative wParam: UNSURE (3.1 not known), unchanged | B |

## Low

| # | Verdict | Evidence | Commit |
|---|---|---|---|
| L1 | REAL | Options > Font left Search Results' line height; the tree's width measured again too; an iconic window not laid out | C |
| L2 | HARDENING | Negative width to `MoveWindow` when the window is narrower than the split | C |
| L3 | REAL | WM_SYSCOLORCHANGE did not repaint the status bar | C |
| L4 | REAL | Each expand after a collapse allocated new nodes: a free list now | A |
| L5 | REAL | Dead code: `tree_measure`'s declaration, a no-op `if`, an unused `GetWindowRect` | A, C |
| L6 | REAL | 3305h on DOS before 4 leaves DL: C: then | C |
| L7 | REAL | `| 0x20` folded '@' to '`' and '^' to '~': only letters now | C |
| L8 | REAL | 3.1's tree shows directories a Copy made (obs WF23); w16 refreshed the tree only after Move, and a drag Move twice | A |
| L9 | HARDENING | The track buffer could cross a 64 KB page (BIOS error 09h in Standard mode): the half that does not is used | C |
| L10 | UNSURE | 3.1's Format with an illegal label not observed. Unchanged | |
| L11 | REAL | dirN "C:*.TXT" (no backslash) gave an empty path: the root now | C |
| L12 | PARTLY | `LB_GETCURSEL` -1 not checked: REAL, fixed. WM_WININICHANGE in a modal box: not needed | C |
| L13 | REAL | Options > Font's Help button did nothing: help now (context UNVERIFIED, as the other boxes') | C |
| L14 | REAL | A result counted though the list refused it | B |

## Performance (80286)

Measured with obs WF26 on DOSBox-X emulating an 80286 at fixed 2000
cycles, Standard mode, 3.1's own KRNL286, USER and GDI, three File
Managers: 3.1's, master's and this branch's (see "Measurements").

| # | Verdict | Evidence | Commit |
|---|---|---|---|
| P1 | WORTHWHILE | Two scans and two WIN.INI + REG.DAT lookups a file. One scan, one classification, the extensions read once (until WM_WININICHANGE or Associate) | C |
| P2 | WORTHWHILE | A DOS call and two profile lookups at each result's paint: the picture is the item's data now | B |
| P3 | WORTHWHILE | INT 21h 36h at each status-bar paint (a FAT read on a floppy). Kept per drive until a window reads the drive (3.1 keeps it too: WF21) | C |
| P4 | WORTHWHILE | A volume-label search at each drive-bar paint (a floppy read). Kept with P3 | C |
| P5 | NOT-WORTHWHILE | Two or three brushes and pens made and deleted for each line drawn. Kept ones (C) held six GDI objects for File Manager's life, which 3.1's does not: About's "System Resources" read 85% against 3.1's 86% (WF06 S08). Reverted (R); the repaint gain measured with P6 was 7%. A fill without a brush (ExtTextOut ETO_OPAQUE) would draw a dithered system colour solid, unlike 3.1 | C, R |
| P6 | WORTHWHILE | `GetClassName` and a compare at each WM_DRAWITEM/WM_COMPAREITEM: the panes read their window's record directly | C |
| P7 | WORTHWHILE | FM_GETFILESEL looked up every entry before the one asked (an extension asking for each: N²); the one asked only now | B |
| P8 | NOT-WORTHWHILE | INT 21h 47h per mouse move over the drive bar reads no disk; unchanged | |
| P9 | WORTHWHILE (small) | `GlobalLock`/`GlobalUnlock` for each record: the block's address kept | C |
| P10 | WORTHWHILE | `lstrcat` from the start each time in `selected_text`, `search_selected` (the latter also wrapped past 454 results: fixed) | A, C |
| P11 | WORTHWHILE (small) | Two long divisions a digit: one, and word arithmetic below 65536 | C |
| P12 | NOT-WORTHWHILE | One 56 KB FIXED PRELOAD code segment: memory, not time, on all four measures; discardable code needs the FileCdr callback (called inside another task's DOS call) in a fixed segment of its own. Unchanged | |
| P13 | WORTHWHILE (parts) | `dir_sel_restore` N x S compares (now N + S when the order is kept); LBN_SETFOCUS scanned with nothing selected; New Window read the drive and threw it away; `read_children` locked its list once an entry | A, C |

### Measurements

obs WF26 and WF27, DOSBox-X `cputype=286`, `cycles=fixed 2000`, `WIN /S`
on 3.1's KRNL286 (so only File Manager differs). sendtime gives the
milliseconds a SendMessage took; "time" lines are the DOS clock (55 ms
ticks). 3.1's File Manager yields during a copy and a search, so its
"time" lines do not bracket those.

| What | 3.1 | master | this branch |
|---|---|---|---|
| F5 on C:\WFBIG, 500 files of four kinds (tree and list read), each of 3 | 4943, 4889, 4834 ms | 6481, 6481, 6536 ms | 3131, 3076, 3076 ms |
| The frame moved and back 5 times (every pane repainted 10 times) | 5.77 s | 6.92 s | 6.42 s |
| Search *.TXT from C:\ (C:\WFTREE 25 x 20 files, WFBIG, WINDOWS: 258 found) | (yields) | 2.58 s | 2.69 s |
| Copy of a 1,000,000-byte file, the window read again after | (yields) | 0.66 s (and 0 bytes) | 0.94 s, 0.83 s replacing |

- Opening a big directory: 53% less time than master (P1, P9, P6),
  and less than 3.1's own.
- Repainting: 7% less, measured with P5 and P6 together (P5 then
  reverted, see its row; P3 and P4 save a disk read each paint on a
  floppy, which DOSBox's hard disk does not show).
- Search: the same within a tick or two: the pictures are now worked out
  for all results at search time (P2) instead of for the visible ones at
  each paint; scrolling the results makes no DOS or profile calls now.
- Copy: DOSBox's DOS moves the bytes outside the emulated CPU, so this is
  File Manager's own cost: 0x7E00-byte pieces, about 32 reads and writes
  a megabyte.

## Found on the way (not in the audit)

- WF08 S03 now and then differed by 17-27 pixels under load: the copy's
  time (the host clock, two runs side by side) where its mask was not.
  Masked (T).
- The tree's "From" had a blank after the path; a directory copied to X
  went into X's place instead of X\NAME; the tree did not show the new
  directories; Move left nothing selected; Expand All moved the
  selection to the line now at its index. All as 3.1 now (A).
- `search_selected` (no callers) wrapped past 454 results (C).
- Not changed: 3.1's "Directories read: n" in the status bar while
  searching; with no volume label (DOSBox-X) 3.1 centres "C:" in the drive
  bar 2 pixels further left (WF22 S01); after Ctrl+D 3.1 shows
  "Selected 0 file(s)" where w16 shows the free space (the known status
  difference, WF21 S02); D:\WF's size in WF22 S06 differs by 20 bytes
  (DOSBox-X's directory size, UNVERIFIED).

## Tests

- New scenarios WF22 (C1, every way, the copies compared with 3.1's) and
  WF23 (directories, both error boxes, Cancel); `tests/wfobs.sh` takes
  `; mkfile:`, `; mkmany:`, `; ddrive:`, `; dosbox-x:`.
- `tools/cpucheck.py` on the new WINFILE.EXE: 0 problems (286-clean).
- Remote run on installation-05 (`tools/remote-test.sh -c master`, at
  commit B): pmdrop ok, winfile ok (0 pixels, no fault), w16winfile
  WF01-WF10, WF13, WF14, WF21, WF22, WF23 each within its baseline (WF22
  and WF23 at the numbers in tests/scripts/winfile.baseline). Then the
  host's /mnt/build filled up (1.1 TB, 100%: 427 run directories of other
  work): make test, w16winfile WF11, WF12, WF20 and win386close died
  writing their files, and the boot test waited on them (stopped by PID).
  Still to run on the last commit, once the host has room: make test and
  `tools/cases.py --changed master` (pmdrop winfile w16winfile
  win386close).
