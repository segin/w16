# VM Task Manager audit triage

An outside, read-only audit of `shell/vmtask/` (VMTASK.EXE, ARCHITECTURE.md
15.12), written by another AI model and not in the repository: one
Critical finding (C1), one High (H1), four Medium (M1-M4), five Low
(L1-L5) and four performance items (P1-P4). Its claims were taken as
leads, not facts. Each was checked against the code (master c1e2263) and,
for the serious ones, reproduced at run time. VMTASK is w16's own
extension, so it was judged by correctness and the SDK's rules, and by
3.1's conventions where it follows them (a single-instance tool activates
the copy already running).

Verdicts: **REAL**, **FALSE**, **HARDENING** (cheap and safe), **PARTLY**,
**UNSURE**. Performance: **WORTHWHILE** or **NOT-WORTHWHILE**, measured.

## How it was checked

`tests/vmtaskinst.sh` (new; boot-test case `vmtaskinst`, parts `tree`,
`novxd`, `std`) runs VMTSOAK.EXE's new single-program checks on w16's
tree in DOSBox-X at fixed 30,000 cycles:

- a busy count, a loop that yields at each turn for 10 s: without VMTASK,
  with its window open and with it minimised (0.5 s interval);
- a module (TKDLB.DLL as `TKDLB.DRV`) loaded from a 75-character path
  (`C:\` and a 63-character directory, the longest DOS takes), and the
  Drivers... and Virtual Devices... lists read back;
- a second start of VMTASK.EXE, then the second instance closed and task
  switches made;
- the window moved and WM_ENDSESSION (TRUE) sent, as ExitWindows sends
  it: WIN.INI [VMTask] and the protected-mode INT 2Fh vector (DPMI 0204h)
  read back;
- ExitWindows with VMTASK running: "w16: back to DOS, code 0000" and no
  fault.

Runs with master's VMTASK.EXE (before) and the fixed one (after), on
installation-05.

## Findings

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| C1 | REAL | WinMain ran on with hPrevInstance set. `dsel` and `old2f` are in VMTHOOK_TEXT, which every instance shares. Before: without VMTASK.386 (`novxd`) and in Standard mode (`std`), Windows hung right after the second start: VMTSOAK's log stopped at "twice: a second start", with no KERNEL output by the 400 s limit (`old2f` was the handler itself). With the device (`tree`), there were 2 tasks. Once the second had closed, the next task switch gave "exception 000D at 0D3F:3C0B (VMTASK:2 ...) err=0DA4" (the callback's `mov ds, [cs:dsel]` on the second's freed DGROUP). After: one task, the first one's window active, and Windows ended cleanly in all three modes. | A second start activates the existing window (SwitchToThisWindow with GetLastActivePopup, as Task Manager does) and returns. | cd075b0 |
| H1 | PARTLY | The SDK's rule holds: no WM_DESTROY comes when Windows ends, and WinMain's cleanup is never reached. Before: after WM_ENDSESSION, [VMTask] Left/Top stayed 0/0 (the window's place was lost), and the INT 2Fh vector still pointed into VMTASK (0D3F:3C79 against 025F:00FC before it ran). But ExitWindows with VMTASK running ended cleanly in all three modes ("back to DOS, code 0000"): USER's ExitWindows goes straight to ExitKernel and nothing frees the program's code or data on the way. So the GP fault the report foresaw does not happen. | WM_ENDSESSION (wParam TRUE) calls save_place and unhook, which runs NotifyUnRegister and vmt_hook(0) once each (guarded; WinMain's end uses it too). After: Left=37 Top=23, the vector back to what it was. | cd075b0 |
| M1 | REAL (unlikely) | vmt_init loaded AllocCStoDSAlias's result into ES without a test. On failure (0) it would write through a null selector and fault, and the handlers could never work. Not reproduced: it needs a full LDT. | vmt_init returns 0 on failure and writes nothing. WinMain then says there is not enough memory and ends. | cd075b0 |
| M2 | PARTLY | (1) REAL: a carry with nothing written (Map_Flat failed, or the buffer was smaller than the header) left the last snapshot's rec_count and records. The old figures were then shown as new ones, with zero deltas. (2) HARDENING: function 4 writes only the records that fit and puts their number in the count word (win386/vxd/vmtask.c devices), so the buffer cannot be overrun. But a failed call left the old count, and the 96-record buffer was an arbitrary cap. | rec_count and rec_size are zeroed before the call. fill_vxds asks first with room for the count alone, then allocates for as many as AX says there are (again if more come), with the count clamped to what the buffer holds. No 96 cap. | cd075b0 |
| M3 | HARDENING | The overflow cannot happen. TOOLHELP's szExePath is copied from the module's OFSTRUCT path (shell/toolhelp/toolhelp.c fill_module), which is at most 127 characters, and DOS paths are shorter still. The longest line is then about 150 bytes, under 200. At run time, a module at a 75-character path showed whole in the Drivers list both before and after. But 200 was a number tied to nothing. | Both line buffers are sized from the structures' fields (MODULEENTRY szModule and szExePath, DRIVERINFOSTRUCT szAliasName) plus the fixed text. The same function's SYSTEM.INI [boot] drivers= buffer (128 bytes, cut silently) now grows until the line fits. The installable-driver loop's cap of 64 is gone. | cd075b0 |
| M4 | HARDENING | Under w16's USER the list box draws through a DC clipped to its own client area by its visible region (user/dc.c DCX_OWNCLIENT), so there is no clip region to wipe. Nothing was seen to go wrong, and it was not tested under Microsoft's USER. Still, SelectClipRgn(dc, NULL) removes whatever clip region the DC had (SDK), which a program drawing into another window's DC should not do. | The name is drawn with ExtTextOut ETO_CLIPPED in its column's rectangle: no region is made, selected or taken away. The same change covers P1. | cd075b0 |
| L1 | REAL (rare) | `d * scale_num` overflows when a task's time and Windows' busy time in one interval both exceed 65.5 s, and `part * 1000` in pct10 when the part exceeds 71.6 min. Either needs a program that held the processor that long without VMTASK's timer coming. | scale() computes a*b/c without overflow. pct10 shifts both values down until the product fits. | cd075b0 |
| L2 | HARDENING | KERNEL frees a task's thunks when it ends, so nothing leaked past the program. Still, MakeProcInstance has its FreeProcInstance. | Freed in WM_DESTROY, after the list's procedure is put back. | cd075b0 |
| L3 | REAL (unlikely) | If GlobalLock or SetClipboardData failed, the block was neither the clipboard's nor freed. | Freed unless the clipboard took it. | cd075b0 |
| L4 | FALSE | WM_RBUTTONDOWN: the index is LB_GETTOPINDEX (0 or more) plus a client y over the item height, so it is never negative, and `i < nlisted` is checked. WM_CHAR: nlisted is never 0 or less by the time keys come. WinMain's refresh fills the list before the window is shown, and there is always the Windows row. The loop already guards `% (n ? n : 1)`, and shown[0] is a static row. | None. | - |
| L5 | REAL | A second End Task within 5 s of the first replaced end_task_h, end_name and timer 2, so the first task never got its "not responding" offer. The offer's MessageBox could also open inside another of VMTASK's own modal boxes (their loops dispatch WM_TIMER). | Each End Task waits on a timer of its own, whose ID is the task handle (a selector, never the refresh timer's 1). The name is looked up again when the timer fires (TaskFindHandle). While VMTASK's window is disabled by one of its own boxes, the offer is put off a second at a time. | cd075b0 |
| P1 | WORTHWHILE (with P3) | Each redrawn row made and deleted a brush and a region and switched the clip region twice. | SetBkColor plus ExtTextOut ETO_OPAQUE for the background, ETO_CLIPPED for the name. | cd075b0 |
| P2 | WORTHWHILE | same() compared the rows' whole bytes: raw milliseconds, tenths of a per cent and the Details-only fields. So every row whose task had run (VMTASK's own at least) was drawn again each interval, though its text had not changed. Measured: with only this item reverted, the open-window count was 338898 against 344208 with all the fixes, so P2 is about a third of the gain. | same() compares what draw_item shows: the name, the per cent and seconds as displayed, status, priority, memory, and the IDs when shown. shown[] is still copied whole each time, because Details reads it. | cd075b0 |
| P3 | WORTHWHILE (with P1) | Each paint (one per interval, for the graph's new 6-pixel step) made and deleted four GDI objects and drew the column titles and status line, all clipped away. Measured: with P1 and P3 both reverted, the open-window count was 334888 against 344208, so the two are about two thirds of the gain. | The brush and pens are made once and made again after WM_SYSCOLORCHANGE. The titles, the bottom fill, the separator and the status line are drawn only where they meet ps.rcPaint. The graph's y is computed in 16 bits (a per cent times three lines of the system font). | cd075b0 |
| P4 | WORTHWHILE (minimised); the rest small | While minimised, VMTASK went on with the heap walk every 5 s, the list's invalidations, the buttons and menu items each interval, and the graph's ScrollWindow: 5.7 per cent of the processor (tree; Standard mode 5.2). The per-tick micro-items (GetCurrentTask hoisted, set_buttons skipped when nothing changed, walk_memory's owner test hoisted) together account for about 0.3 per cent with the window open. | Minimised: sample only (the counts and the history go on), with no heap walk, list, buttons, graph or status line. WM_SIZE refreshes everything when the window comes back. The micro-items are done too: they cost nothing. | cd075b0 |

## Measurements

Busy counts, 10 s each (VMTSOAK's yielding loop; higher means VMTASK
left more of the processor). DOSBox-X at fixed 30,000 cycles, 0.5 s
interval, IDs and graph shown. The share is 1 - count/none.

| Mode | none | open, before | open, after | minimised, before | minimised, after |
|---|---|---|---|---|---|
| 386 Enhanced, VMTASK.386 (`tree`) | 384224 | 328459 (14.5 %) | 344208 (10.4 %) | 362429 (5.7 %) | 377779 (1.7 %) |
| 386 Enhanced, no device (`novxd`) | 384225 | 340002 (11.5 %) | 351086 (8.6 %) | 363273 (5.4 %) | 377920 (1.6 %) |
| Standard mode (`std`) | 558183 | 495216 (11.3 %) | 509385 (8.7 %) | 529093 (5.2 %) | 548441 (1.7 %) |

Splitting the open-window gain (`tree`): 328459 before, 344208 with all
the fixes. Reverting only same() (P2) gave 338898, and reverting only
draw_item and paint (P1, P3) gave 334888. The rest, about 1100, is P4's
per-tick micro-items.

## Not done

Outside the findings: the snapshot buffer is still MAXV (32) VMs, the
rows MAXROWS (112), the task slots VMT_NSLOTS (64) in vmtaskhk.asm, and
VMTASK.386 keeps its own MAX_VMS and MAX_DEVS loop bounds. Each is a
fixed size that the ZOI rule would size from the data. vmt_hook(0) also
puts the saved vector back without checking that the handler is still
the current one (a program that hooked INT 2Fh after VMTASK would be
unhooked too).

## Tests

- `vmtaskinst` (new; all three parts): it failed before the fix (a hang
  in `novxd` and `std`, and in `tree` the second instance kept plus a
  GP fault once it closed) and passed after.
- `make test` passes, including cpucheck: VMTASK.EXE has no 386
  instructions.
- The cases `tools/cases.py --changed master` picked all passed:
  vmtasksoak, vmtaskinst, pestart, deskver, runassoc, runpe, swapesc,
  wincom, allw16, tree, about, icons, w16groups, treealone (17 ok).
