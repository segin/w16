# Clock audit triage (the second Clock audit)

An outside, read-only audit of `shell/clock/` (written by another AI
model; not in the repository), correctness and 80286 performance: one
High finding (H1), three Medium (M1-M3), three Low (L1-L3) and five
performance items (P1-P5). Its claims were taken as leads, not facts:
each was checked against the code (master df3e9ae) and against Windows
3.1's CLOCK.EXE black-box, at run time only. (The first Clock audit's
fixes are commit 5d48cb5.)

Verdicts: **REAL**, **FALSE**, **3.1-BEHAVIOUR** (what 3.1 does: kept),
**HARDENING** (cheap and safe), **PARTLY**, **ALREADY-FIXED**, **UNSURE**;
performance: **WORTHWHILE** or **NOT-WORTHWHILE**, measured.

## How it was checked

`tests/clockobs.sh` (new) runs a SNAP script with 3.1's Clock or w16's on
the reference install in DOSBox-X: `-g` records GDI's calls (GD2), `-k`
runs w16's KRNL386 under Microsoft's USER and GDI so that its `[w16]`
aids see the program: `int21log=1` (every INT 21h, with the caller),
`trace=USER.10,USER.12` with `traceret=1` (SetTimer, KillTimer),
`profilelog=1` (profile reads). New SNAP commands (`tests/apps/snap.c`):
`time`, `compact` (GlobalCompact(-1)), `repaint` (InvalidateRect and
UpdateWindow: a paint now, ahead of any timer), `wininichange SECTION`
(marked in profilelog's record by a read of [snapmark] SECTION), `busy MS`
(a loop that yields at each turn, counted: what the other tasks leave of
the processor) and `paintbench N`. Scripts: `tests/scripts/clock/obs/`
(timing, winini, perf) and the new scenarios CK17-CK20.

## Findings

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| H1 | REAL | Embossed digital at 400x400, GlobalCompact(-1), a repaint (CK19): 3.1's SelectObject of the bitmap returns 0; 3.1's Clock then deletes it, calls CreateDiscardableBitmap again and selects the new one (GD2 log, calls from its paint code), and draws the whole time. w16's went on with the memory DC's 1x1 bitmap: the hours, minutes, seconds and separators were not drawn at all (only "AM", wider than the bitmap, drawn in place). With w16's GDI nothing is ever discarded (gdi/bitmap.c), so this showed under Microsoft's GDI only. | digi_paint: the bitmap made when first drawn through; when SelectObject fails, deleted, made again and selected, as 3.1 does; with none, the parts are drawn in place. CK19 pixel-identical with 3.1. | 6ac479f |
| M1 | REAL | CK17: analog, no seconds, moved, then SNAP's `exitwin` with Clock running: 3.1 leaves CLOCK.INI (`Maximized=0`, `Options=1,0,1,0,0,0`, `Position=30,40,280,270`); w16's left none (no WM_DESTROY comes when Windows ends). | WM_ENDSESSION (wParam TRUE) writes CLOCK.INI. CK17's CLOCK.INI byte-identical. | 6ac479f |
| M2 | REAL | CK18 (before the fix: SNAP's obs script): the date set to the next day and a `repaint` before the timer: 3.1 draws "1/10/93" laid out for it; w16 drew "1/10/9", clipped to "1/9/93"'s width at its place, and its ticks then saw no change of day. | paint(): when the day changed since the last reading, the digital face is laid out again and invalidated (drawn whole once more). CK18 pixel-identical. | 6ac479f |
| M3 | REAL | 3.1 (int21log and the SetTimer trace, `obs/timing.txt`): minimized, a 20 s timer, then after each reading Kill/SetTimer with steps shortening towards the minute (6100, 5500, 5000 ... 300, 200 ms); the icon changed at 10:10:00.14 and 10:11:00.12. w16's fixed 60000 ms timer from the moment of minimizing: the icon showed 10:09 until 10:10:30 (screenshot at 10:10:16: 3.1 "10:10", w16 "10:09"). The report's "minutes skipped" is only that lag. Found with it: w16's fixed 1000 ms timer ticked every 1044 ms (USER's 55 ms ticks), so a second was skipped about every 23 s and shown up to a second late; 3.1 reads every 450 ms. | The timer aimed from each reading at 20 ms after the next second; minimized at the next minute in steps of at most 6 s (a time set from outside shows within 6 s, as in 3.1); SetTimer replaces the timer in place (no KillTimer, so it cannot be lost to another program). WM_TIMECHANGE ticks at once. After: one reading a second, 30-80 ms after the second changes; minimized about 11 a minute, the icon changing at 10:10:00.03 and 10:11:00.06. Correct timing where 3.1 is coarse (as w16's TIMER.DRV), never later than 3.1. CK20 (time running) pixel-identical. | 6ac479f |
| L1 | FALSE | Clock's class has no CS_OWNDC: its DCs come from USER's cache, and USER puts their state back on release: 3.1 (GD2: SETDCSTATE from USER after each ReleaseDC/EndPaint) as w16 (user/dc.c release_dc). No object stays selected past the release, and none is deleted while selected. | None. | - |
| L2 | 3.1-BEHAVIOUR | profilelog: for WM_WININICHANGE naming intl, colors, windows, fonts, Clock and NULL alike, 3.1's Clock reads [intl] s1159, s2359, sTime, sShortDate again, and (GD2) lays the face out and repaints it, digital and analog. w16's does the same. | Kept. | - |
| L3 | REAL (trivial) | g_pnshadow was made and deleted, never selected. | Removed. | 6ac479f |
| P1 | NOT-WORTHWHILE | layout() runs only when the size, font, options or date change; its first height is the exact proportion, so the loop rarely turns more than once. Nothing per second. | Left (the prefix extents are what the parts are placed by). | - |
| P2 | NOT-WORTHWHILE (done with H1) | One discardable bitmap of the size of "88" (about 0.5 KB at the first size, made by 3.1 too, GD2), never touched while the face is flat. | With H1's fix the bitmap is made when the embossed face first needs it, so a flat face makes none. | 6ac479f |
| P3 | WORTHWHILE (cheap) | int21log, 10 s with the window up: 3.1's Clock 29 readings (time and date: 58 INT 21h, 5.8 a second); w16's before: one reading a tick at 1044 ms, three INT 21h each (2.9 a second). Each is a switch to real mode in Standard mode. | Date, time, and the date again only at 00:00 (until it holds): two INT 21h a tick, 2.0 a second after; minimized about 22 a minute (3.1: about 60). | 6ac479f |
| P4 | NOT-WORTHWHILE | GetDeviceCaps and four MulDiv calls a second (GDI table look-ups and multiplies) beside the lines the second hand draws. Busy counts (`obs/perf.txt`, DOSBox-X at fixed 6000 cycles, 10 s each; no Clock 273176): analog 400x400 3.1 266498, w16 266567 before, 266572 after; the calls also follow the original's (the GD2 comparisons the face was made from). | Left. | - |
| P5 | NOT-WORTHWHILE | WM_ERASEBKGND comes only with whole repaints (resize, uncovering, the minute while minimized), not per tick. paintbench, 20 repaints: digital 200x180 165 ms (3.1 164), embossed 400x400 1154 ms (3.1 1153), analog 400x400 1153 ms (3.1 1154): the brush is lost in it. | Left. | - |

Busy counts (10 s; higher is less taken by Clock), 3.1 / w16 before / w16
after: digital 200x180 265610 / 265795 / 265804; embossed 400x400 262957 /
262096 / 262715; analog 266498 / 266567 / 266572; minimized 267165 /
267165 / 267129. w16's Clock takes no more than 3.1's.

## Tests

- New scenarios: CK17 (Windows ends), CK18 (a paint after midnight
  before the timer), CK19 (the bitmap discarded), CK20 (minimized, the
  time running: the icon after the minute). Each failed or differed
  before the fixes and is pixel- and CLOCK.INI-identical with 3.1 after.
- All of CK1-CK20 (`tests/clockscenarios.sh`), `make test`, the boot
  test.
- CK1, CK2, CK4, CK9 and CK10 hold the time again (`freeze`) just before
  a menu opens (40aae3d): between two freezes the time ran on through
  snap, dump and menu, over half a second on a loaded host, and the
  Clock, now ticking just after each second, showed the next second in
  the menu shots (seen once in the boot test's sysclock).
