# WIN386 audit, part A: triage

An outside, read-only audit of `win386/` (67 findings, written by another
AI model; not in the repository) was split by file between two agents.
This is part A: the loader (`win386/ldr`), the VMM core (`vmm.c`,
`vmmasm.asm`, `ddb.asm`), the DPMI host and DOS translation (`dpmi.c`,
`dosx.c`), the scheduler (`vm.c`), I/O trapping (`io.c`), the pager and
memory services (`pager.c`, `memsvc.c`) and the VxD interface (`vxd.c`,
`vxdapi.c`): C1, C2, C4, C5; H1, H2, H6-H10; M1-M12; L1-L5, L7, L8;
P1-P7, P9, P10. Part B (V86MMGR, SHELL, the VDD and `win386/vxd`) has its
own note.

The audit's claims were leads, not facts: each was read against the code
(branched from master df3e9ae) and its callers, and where Windows 3.1's
WIN386 shows it, observed there black-box with w16's probes (never its
code).

Verdicts: **REAL**, **FALSE**, **3.1-BEHAVIOUR** (what 3.1 does: kept),
**HARDENING** (3.1 is no security boundary and may itself die there, but
a ring-3 program reaching ring 0 or ending Windows through bad input is
closed off without changing what valid programs see), **PARTLY** (each
part's verdict given), **UNSURE**; performance: **WORTHWHILE** or
**NOT-WORTHWHILE**, measured.

## How it was checked

- **HRD.COM** (`tests/dos/hrd.asm`, new; `tests/dpmirun.sh` kind h, boot
  test case `win386hard`): a DPMI client in five DOS boxes, one step each:
  (1) V86 `a32 INSB` from port 21h (trapped) with EDI 7FF00000h; (2) INSB
  from port 80h (not trapped) with ES 0, DI 3FFh; (3) 0205h INT 60h with
  CX 0008h (the GDT's ring-0 code), then INT 60h; (4) 0205h IRQ 0 with CX
  0008h, four ticks with interrupts on; (5) a stack selector based at
  7FF00000h (0007h), INT 61h with SS that selector. #GP and stack-fault
  handlers (0203h) count and resume. Run under Windows 3.1's WIN386,
  master's and this branch's.
- **VX11** (the earlier audit's probe, `win386audit`): 0205h and 0203h
  keep a selector that is not allocated under 3.1 (`vec.205.kept`,
  `vec.203.kept`), so the selector checks are made where the host uses
  the vector, never where it is set.
- The DDK (vdag31) for the services' contracts; Pietrek, *Windows
  Internals* ch. 2-3, for fixed memory being page-locked under 3.1.

## Probe results

HRD (`win386hard`), one box, steps in the order 2, 1, 5, 3, 4:

| Step | Windows 3.1 | master (df3e9ae) | this branch |
|---|---|---|---|
| 2 INSB, ES 0, port 80h | no fault, IVT byte the same, goes on | the same | the same (DOSBox-X's processor does not fault on a null ES: not observable here) |
| 1 V86 `a32 INSB` EDI 7FF00000h | the box ends there (nothing after STEP 1) | the box ends there | EDI unchanged, the box goes on |
| 5 SS based at 7FF00000h, INT 61h | (not reached) | (not reached) | one stack fault to the client's handler, goes on |
| 3 INT 60h vector 0008h:1000h | ended Windows (five boxes at once: STEP 3 logged, nothing after, two boxes never started) | the same | one #GP to the client's handler, goes on |
| 4 IRQ 0 vector 0008h:1000h | (Windows gone) | (Windows gone) | the host's handler: 4 ticks, goes on |

VXH with `[386Enh] VXHExhaust=1` (`memsvc`, w16 only): every physical page
taken with locked `_PageAllocate` blocks at Device_Init (36h blocks of
64 pages and 25h single pages), all freed, then `_HeapAllocate(64 KB)`:
master gave 0, and Windows later stopped with "VMM panic: no memory for
the instance data" (a DOS VM's or the instance snapshot's kmalloc); this
branch gives a block and Windows runs to System_Exit.

## Findings

| # | Verdict | Evidence | Fix (commit) |
|---|---|---|---|
| C1 | HARDENING | 0203h/0205h/0303h/INT 21h 25h keep any selector, as 3.1 (VX11 `vec.205.kept`). A hardware interrupt's handler ran through `hstk_run` -> `exec_v86` -> IRETD unchecked: CX 0008h ran the client's address at ring 0 (HRD 4 on master: Windows gone). A software INT or an exception reached `trap()`'s CS check: a panic (HRD 3). `dpmi_pmbp`'s popped frames: the CS check caught CS, nothing checked SS. `raw_sel_ok` took the GDT's DPL 0 selectors with RPL 3. 3.1 itself dies on step 3. | Checked where used: `pm_code_sel_ok`/`pm_stack_sel_ok`; IRQ: host's handler; INT: client #GP (sel); exception handler: as none; callback: VM ends (`rm_bad`); popped frames: client fault at the breakpoint; raw switch as the CPU; `exec_v86` last-line panic; trap() end check covers SS (68ce3d2). HRD 3, 4. |
| C2 | HARDENING | `pm_push`/`pm_pop` wrote SS:SP at ring 0 with no check; 0007h sets any base. | `stack_at`: SS a ring-3 stack, bytes reachable by ring 3 (`lin_user_touch`, which maps a hooked V86 page first, as the ring-0 fault did); a failed frame: client stack fault, or a nested handler's frame on the host stack (68ce3d2). HRD 5. |
| C4 | HARDENING | V86 `a32` INS/OUTS: `mask` FFFFFFFFh, no check in V86: ring-0 write anywhere (HRD 1 on master: box gone; 3.1 too). PM: `sel_base(0)` = 0 for a null ES. | V86: an element past 64 KB ends the string; every element through `lin_user_touch`; PM: `cl_sel_ok` on the selector (9cf4022). HRD 1. |
| C5 | HARDENING (nested transfer) / REAL (Test_IO_Valid) | A nested fault in `swap_io`'s DOS calls (an IRQ handler touching a page that is out) re-entered DOS and moved the file pointer between seek and read. 3.1 has the same rule: interrupt handlers' memory must be locked, and KRNL386 page-locks fixed memory (Pietrek ch. 2; w16's KRNL386 does 0600h too), so valid programs never fault there. `PageSwap_Test_IO_Valid` ignored a running transfer and DOS. | `swap_busy`: a nested transfer refused (the fault is the client's, an eviction keeps its pages); Test_IO_Valid carry while busy or InDOS (80c6277). Not reproduced (needs an unlocked handler under paging). |
| H1 | REAL | kmalloc > 4080 bytes and `page_alloc_run` only from never-used pages. VXHExhaust: master 64 KB heap 0 after freeing everything, then a VMM panic. | Big kmalloc blocks from free-list pages mapped after the window; freed ranges reused (101ca16). `page_alloc_run` stays end-only: its callers fall back (VM creation) or run at init (PageUseAlign). VXHExhaust passes. |
| H2 | HARDENING | `_vxd_control` cleared TF only; a device's STI/STD came back into the VMM's C. | `and ~700h` (ef11a90). |
| H6 | REAL | INT 25h: checked with `cptr` (read-only allowed), copied with `cl_ptr(...,1)`: NULL on a read-only page, the sectors written at linear 0. | Copies through `cptr`, stop with AX 9 on failure (098e37e). Not probed (needs a read-only buffer, Win32s). |
| H7 | REAL | `vm_destroy` never cleared `crit_owner`; the control block is reused by the next VM, which then "holds" the section. | `crit_gone` releases it, Call_When_Not_Critical run (180274c). Not probed. |
| H8 | HARDENING | `io_trap` took every #GP at IN/OUT/INS/OUTS as trapped I/O, also the processor's own (null ES, limit) to untrapped ports. DOSBox-X does not fault on a null ES (HRD 2 on 3.1 and w16: no fault), so not observable here. | Not taken unless a port of the access is trapped in the bitmap (`io_trap_bit_on`), nor a PM string with a selector the CPU refuses (9cf4022). |
| H9 | REAL | `nest_args`, `nest_call`, `nest_pm`, `nest_level` global; Resume_Exec runs the client with interrupts on, so a VTDAPI-style time-out can begin a block inside another. | A block record per Begin_Nest_Exec, per VM; Resume_Exec takes its call out first (982cb5a). Not reproduced by a probe; quicktime and sb16 (VTDAPI's callbacks) pass. |
| H10 | REAL | `tmo_tick` passed `cur_vm->client` as last filled; the DDK: EBP the client registers. | Filled from the trap's state, the VM's put back after (982cb5a). |
| M1 | REAL | `_PageReAllocate` memcpy into a not-yet-present page: OOM in the ring-0 fault ended Windows. | `block_page` first; failure returns 0 (628917e). |
| M2 | PARTLY: wrap HARDENING; unlocked "success" REAL | `pager_lock` range wrap; kmalloc NULL ignored; `_LinPageLock` `a[1] << 12`. | Fail on wrap, roll back on no memory (80c6277); nPages >= 100000h fails (628917e). |
| M3 | HARDENING | PageUseAlign AlignMask FFFFFh: `align * 4096` = 0, division by zero; min/maxPhys << 12 wrap. Init only, a device's bad arguments. | Such calls fail (628917e). |
| M4 | REAL | `pager_drop` of a transit page kept it resident. | `resident--` (80c6277). |
| M5 | HARDENING | `gp_fast` called `_sti_ok` with the client's DF. | `cld` (ef11a90). |
| M6 | REAL | `sel_gone` masked with FFF8h: LDT 47h freed zeroed DS 40h. | FFFCh (37dc0d2). |
| M7 | REAL | A nested client's 48h blocks stayed in the list after it ended; the restored LDT reuses their selectors. | Records tagged with the level, dropped with it (9babc71). |
| M8 | PARTLY: boundary REAL, copy-back on carry harmless | 440Ch/440Dh wanted 256 bytes reachable. | As much as segment and pages hold; back only on success (098e37e). |
| M9 | PARTLY: leak REAL; Cancel on a run event HARDENING (the DDK forbids it); ESI REAL (DDK: Uses Flags) | | Leak freed; Cancel only marks a waiting event, keeps ESI (180274c). |
| M10 | REAL | `vm_create`: contiguous run lost when `own` failed. | Run freed (101ca16). |
| M11 | REAL / UNSURE (status byte) | Read-back on channel 0 latched the real 8254, throwing off `phys_elapsed`'s latch. What 3.1 gives for a VM's status byte was not probed. | Channel 0 latched in the VM's timer (count, status: access and mode, OUT and null count 0); channels 1, 2 to the hardware (33f90fe). |
| M12 | REAL | DDK: Get_Next_Profile_String after the given entry (w16: always [386Enh]); Decimal_Int signs; Boolean's list (0, 1, False, N, No, Off, On, True, Y, Yes), prefixes matched. Not probed under 3.1 (UNSURE beyond the DDK: trailing text). | prof_next in the entry's section; signs; whole words (aef871d). |
| L1 | PARTLY: index REAL (latent: identity maps in every VxD seen), rest HARDENING | | Logical page index, pmidx 0 fails, last page 0 read whole (a98fec9). |
| L2 | HARDENING | Path without drive: drive from its first letter. | Current drive (a98fec9). |
| L3 | HARDENING | `dpmi_switch` unchecked `ldt_alloc` (a full LDT). | A nested switch fails when six selectors cannot be had (9babc71). |
| L4 | REAL (minor) | EXCRET cleared EFLAGS' upper half. | Kept as the other frames (68ce3d2). |
| L5 | REAL | `(u16)(dos_sp + 6)` wrapped for SP >= FFFAh (a .COM's FFFEh): the DOS call counted as gone at once. | 32-bit compare (180274c). |
| L7 | REAL | VMM_DDB's service table 0. | `vmm_slots`, 242 (be39fac). |
| L8 | HARDENING | `map_phys` count wrap near 4 GB. | Fails (be39fac). |

## Performance

Measured with VX16 (`tests/vx16run.sh ... ms` with this branch's or
master's WIN386.EXE swapped in, `DROPIN_CYCLES="fixed 30000"`, 4 s a
phase, three runs each; counts in 4 s, the emulated machine's work alone):

| Phase | master | this branch |
|---|---|---|
| cli (CLI/STI pairs) | 923,648-928,768 | 917,248-929,280 |
| pic (trapped IN 21h) | 92,992-94,848 | 103,936-106,240 |
| dos (INT 21h 19h, KERNEL answers) | 137,024-139,392 | 104,256-104,832 |
| read (8 KB _lread) | 14,684-15,004 | 14,520-14,768 |
| peek | 499,936-520,496 | 493,024-526,576 |
| msgs | 126,352-130,640 | 122,640-125,792 |

The C1/C2 checks first cost `dos` 40% (84,000): every word the host
pushed had a selector test and a page-table walk, and the trap's end
two calls. Made cheaper (7c461c8, aa99975: the page tested once a trap,
inline; no selector test for a stack the processor loaded; only a frame's
five fields kept; trap()'s end tests a CS or SS only when it changed),
`dos` is still 24% below master: the price of checking the vector's
selector and the frame's page on the cheapest reflected INT there is. A
real DOS call (`read`) loses 1-2%, `msgs` 3%, within the runs' spread.

| # | Verdict | Evidence | Commit |
|---|---|---|---|
| P1 | WORTHWHILE | `cli_sti_fast` found nothing `gp_fast` had not (same test, LDT code; ring 3's one GDT code segment is SEL_PMBP, HLT bytes) and cost every other ring-3 #GP a lookup and walk. pic +12% (with P7). | 7b25a05 |
| P2 | NOT-WORTHWHILE | The flushes are on eviction and block paths whose cost is the DOS transfer (up to 16 KB a call) or a device's init; none on a VX16 trap path. Removing one risks a stale TLB entry for little. | none |
| P3 | NOT-WORTHWHILE | `lfrees` holds devices' `_PageAllocate` blocks only (a handful at init; w16's W32S device does not use it). | none |
| P4 | NOT-WORTHWHILE (not measured alone) | A dozen compares and calls before the VMM's own switch; no VX16 phase is dominated by VMMcalls (pic runs VPICD's handler with its calls and is above master now). | none |
| P5 | NOT-WORTHWHILE (not measured alone) | A handful of V86 interrupt hooks on a stock boot; int1a (a reflected INT in V86) equal to master. | none |
| P6 | NOT-WORTHWHILE | Port 40h writes come from DOS programs reprogramming the timer, rarely; skipping the restart would also have to skip the elapsed-count accounting tied to it (VTD's timing): risk without a measured gain. | none |
| P7 | WORTHWHILE (trivial) | `seg_32(r->cs)` looked up up to four times a trapped I/O. In the pic figure. | 9cf4022 |
| P9 | NOT-WORTHWHILE | INT 21h 09h from protected mode: console output, rare in Windows; the per-byte test is what keeps a string crossing into an unmapped page safe. | none |
| P10 | NOT-WORTHWHILE | KRNL386 frees LDT entries by writing the LDT through its alias, so a "first free" hint goes stale; a stale-high hint would hand out other selectors than Windows 3.1 does (DPMIPRB compares them). | none |

## Tests

All on installation-05 (`tools/remote-test.sh`, the ATM, Acrobat and
Win32s inputs given), 2026-11-30:

- `make test`: pass (twice).
- The listed cases on the fixes (a98fec9): every win386* case, k386,
  k386all, k386e, k386cad, k386hung, dosx, dosxaudit, vdmad, vsd, memsvc,
  vmprobe, vmtasksoak, bigmem, win386dpmi, win386xms, win386memload,
  win386mcb, win32s, w32m, msvc, msvcapps, msvccl, cvdos, quicktime, sb16,
  atm, acroread, alttab, alttabdos: 63 ok; win386hard failed only on its
  first expectation for step 2 (a fault DOSBox-X does not raise; changed).
- The full boot test twice on 7b25a05 (the whole branch but the last test
  fix), the host shared with other agents' runs (some 130 DOSBoxes):
  222 and 224 ok. Failing: lzexpand quirks, trails, holdbtn (known flaky
  on master; trails and holdbtn failed the same in a master run under
  the same load); memsvc only on the case's own grep (VXH writes the flag
  as 01; fixed in 7d6d3e9, then ok); svgatree@1920x1080x16, combo,
  cplclick@co-tree, and once each swppaint, input, swapesc@k286, ddeml.
  None of those runs w16's WIN386: svgatree, swapesc@k286 and cplclick's
  t286 side are Standard mode, combo and ddeml run Microsoft's WIN386 or
  Standard mode. Rerun on 7d6d3e9: combo, ddeml, swppaint, input,
  swapesc, memsvc, win386hard ok; svgatree@1920x1080x16 failed on another
  SV1 line (Standard mode); cplclick@co-tree's difference was each time
  the Standard-mode (KRNL286) screen taken before the Custom Colors boxes
  were painted, the 386 Enhanced (w16 WIN386) screen complete.
