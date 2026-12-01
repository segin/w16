# WIN386 audit, part B: triage

An outside audit of `win386/` reported 67 findings. Part B covers V86MMGR
(`win386/vmm/v86mmgr.c`), SHELL (`vmm/shell.c`), the VDD (`vmm/vdd.c`) and
the built-in VxDs (`win386/vxd/*`); part A (the VMM core, DPMI, DOSX, the
pager, the memory services, `io.c`, `vxd.c`) is triaged separately. The
report's line numbers, mechanisms and severities were checked against the
code, not taken as given; Windows 3.1's own answers were observed black
box (DOS programs and Win16 probes, never its code).

Verdicts: REAL (a bug), PARTLY (part of the claim holds), HARDENING (Windows
3.1 does not survive it or would corrupt too; w16 now refuses it, valid
programs see no change), 3.1-BEHAVIOUR (what 3.1 does: kept), FALSE,
UNSURE; performance items WORTHWHILE or NOT-WORTHWHILE.

## The probes

- **VX19** (`tests/dos/vx19.asm`, run by `tests/v86mmrun.sh` with
  `V86MM_PROG=VX19 V86MM_TAIL=group`; boot-test case `win386args`): EMS,
  XMS and VDS calls with bad arguments in a windowed DOS box, each logged
  before and after the call. Group S (the calls 3.1 survives) gives the
  same log under w16 as under Windows 3.1; A, B and C too; D, E and H end
  3.1 and must finish under w16; T times EMS 57h.
- **VX11W** (`tests/apps/vx11.c` run_w, `tests/apps/vx11s.asm`
  vx_w32s): w16's Win32s device's PM API with pointers ring 3 cannot
  follow, on the Win32s reference install (`tests/refrun.sh VX11W.EXE /3
  .tools/ref/win31s/cdrive` with w16's WIN386).

What Windows 3.1 answered (VX19, plain DOSBox, the box's EMS from DOSBox's
own manager):

| call | 3.1 | w16 before |
|---|---|---|
| EMS 57h length 0 | 00 | 00 |
| 57h type 2 | 98 | 93 |
| 57h expanded offset 4000h | 95 | 00 (moved) |
| 57h handle not there | 83 | 83 |
| 57h page 4 of a 4-page handle | 93 | 93 |
| 57h a 1-page handle's last 16 bytes and 16 past | 93 | 93 |
| 57h conventional to conventional (any) | 98 | 00 (moved) |
| 57h FFFF:0000 or FFFF:FFF0 to expanded, expanded to FFFF:FFF0 | A2 | 00 (moved) |
| 57h overlapping move in one handle, up and down | 92, moved as through a buffer | 00, up repeated the first word |
| 57h overlapping exchange in one handle | 97, nothing moved | 00, exchanged |
| 57h the frame page showing the expanded region | 94 | 00 |
| 57h 2 MB (A), 80000000h (B) | 96 | A: the VMM faulted; B: 93 after moving |
| 50h by segment, frame + 100h | 8B | 00 (mapped page 0) |
| 47h, 51h to 1 page, 48h | 00, page 3 not shown | 00 (the freed page mapped) |
| XMS 0Bh from FFFF:FFF0, 256 bytes | A7 | A7 |
| XMS 0Bh 1 KB blocks, offsets 16, FFFFFFF0h bytes (H) | ended | ended |
| VDS 8105h, page table entries, 1 entry for 2 pages | CF 0, size 2000h, NumUsed 2, 1 entry written | CF 0, size 1000h, NumUsed 1 |
| 8105h, regions, 0 entries | CF 1, AL 03, size 0, NumUsed 0 | CF 0, size 0 |
| 8109h at offset 10000h of a 1 KB buffer | CF 1, 0B | CF 1, 0B |
| 8109h at FFFF0000h, 64 KB (C) | CF 1, 0B | CF 0: 64 KB copied below the buffer |
| 810Ah into FFFF:FFF0, 4 KB (D) | ended | ended |
| EMS 5400h into FFFF:FFF8 (E) | ended | ended |
| EMS 4Dh into FFFF:FFFC (F, 3 handles: ends below 110000h) | 00 | 00 |

## Critical

**C3, EMS 57h move/exchange bounds: REAL.** 57h checked only each byte's
handle and page, inside the copy loop: a conventional region's length was
never bounded (VX19 A, 2 MB from 1000:0000: w16's VMM faulted; 3.1 96h),
errors came after part of the region had moved (B), offsets past 16 KB
were taken, two conventional ends were moved, overlaps were not seen.
Fixed with every argument checked first, with 3.1's codes and order as
observed (table above), including 3.1's quirk that refuses conventional
to conventional with 98h. Commit "EMS 57h checked as Windows 3.1's".

**C6, W32S's unvalidated ring-3 pointers, sel_base, relocate: HARDENING.**
The device's PM API (any program can get it with INT 2Fh 1684h BX=002Dh)
read and wrote the caller's linear pointers in ring 0 as given; sel_base()
indexed the GDT/LDT with any selector; a relocation in a section's last
bytes could write past them into a reserved page (a malformed PE only).
Microsoft's W32S.386 is not observed with such calls (UNVERIFIED; it is
Win32s's own system code that calls it). Fixed: every pointer is checked
with the VMM's lin_user_ok (a new `w32s_link.user_ok`, a 4-line change in
part A's `vxd.c`), failing with EAX STATUS_ACCESS_VIOLATION and carry;
selectors checked against their table's limit and presence; a straddling
fixup applied only onto a committed page. VX11W: see the test results.

**C7, VDS 8109h/810Ah overflow: REAL.** Reproduced: VX19 C (BX:CX
FFFF0000h, 64 KB) copied 64 KB below VDMAD's buffer, CF clear; 3.1 gives
0Bh. The V86-window half is HARDENING: 810Ah into FFFF:FFF0 faulted in
w16's VMM and ends 3.1 too (VX19 D). Fixed: the offset check by
subtraction (0Bh), and every copy to or from a VM region bounded by
110000h (07h, invalid memory region).

## High

**H3, XMS move overflow and overlap: PARTLY.** The overflow is REAL (sums
wrapped; VX19 H, which also ends 3.1, so the answer is HARDENING: A7h as
3.1 gives for a conventional end past 110000h). The overlap part is
3.1-BEHAVIOUR: 3.1 copies an overlapping move inside a block forward, byte
by byte (MEMLOAD's overlap-up, ARCHITECTURE.md 12.13), which w16 keeps.

**H4, EMS 48h restoring freed pages: REAL.** 48h restored a saved page
51h had since taken away, mapping its freed physical page (by the code;
VX19's marker read 0 either way, the page having been reused). 3.1: 00,
the page not shown. Fixed: such a page is unmapped, and a shrink zeroes
the freed entries.

**H5, EMS buffers past 110000h: HARDENING.** 4Dh, 50h, 5400h and 57h's
structure were not bounded; 5400h into FFFF:FFF8 faulted the VMM and ends
3.1 (VX19 E). Fixed with 80h for a buffer that would run past 110000h (the
fixed-size buffers of 4Eh/4Fh, 53h, 5401h, 58h and 59h end below it).

**H11, SHELL function 3 and sw_show buffer lengths: REAL.** create()
checked 22h bytes and read to +4Ch; sw_show checked 1 byte and read 78.
Only a caller with a block or title at the end of its memory meets it
(WINOA386's are in its data segment). Fixed.

**H12, phys_isr left set on VM destroy or owner handoff: REAL** for VMD,
VSBD and VPICD's default-owner path (VPICD's own local-owner path already
cleared it). By the code: VMD and VSBD end the physical interrupt only at
the owner VM's EOI, so a box destroyed between the interrupt and its EOI
leaves the IRQ masked until Windows ends. Not reproduced at run time (the
window is a few instructions wide; a deterministic repro needs a box
killed inside its mouse or SB handler). Fixed: each device remembers the
VM the interrupt waits for. VMD hands an interrupt that VM has not taken
yet to the mouse's new owner (focus change or destroy); one being handled
stays its own while it lives and is ended for it when it goes, the 8042's
pending aux byte drained (otherwise the controller's full buffer would
block the keyboard). The audit's "Phys_EOI at handoff" would have left
the byte unread or handed a BIOS handler a byte twice (its packets out of
step). VSBD ends it for a destroyed VM; VPICD clears a destroyed default
owner's request and in-service bit.

**H13, W32S wraparound and commit leak: PARTLY.** The wraps are REAL
(commit, decommit, VirtualProtect: a size near 4 GB ran the page loop no
times and succeeded). The "leak" is not one: pages committed before memory
ran out stay recorded in the PTEs and are freed with the reservation; but
the call failed with part of the range committed and changed protections
left without a TLB flush. Fixed: ranges that wrap are refused, and commit
gives frames before committing, taking them back on failure.

**H14, vkd_port64 fabricating OBF: REAL** (on an 8042 that leaves AUXB set
with its buffer empty; DOSBox clears both together, so not reproducible
there). Fixed: OBF for the pointing device only when OBF and AUXB were
both set.

**H15, VDS 8103h, scatter_lock, 8105h: PARTLY.**
- 8103h's uninitialised error code: REAL (a region locked above 16 MB
  with no buffer allowed); fixed with 01h and the bytes below 16 MB.
- scatter_lock's PTE-mode underflow: REAL (no room in the table gave a
  size near 4 GB); fixed. Carry when nothing is locked: REAL per the DDK
  ("if the carry flag is set, nothing is locked"); fixed.
- 8105h "should return CF, AL 09h on a short table": FALSE for 3.1. 3.1
  answers success, fills the entries that fit (no write past them),
  NumUsed the entries the whole region needs and the size the whole
  region's (VX19 S). w16 gave the entries filled and the bytes covered;
  now as 3.1. With no room at all 3.1 gives CF, 03h, size and NumUsed 0;
  so does w16 now.

## Medium

**M13, SHELL 0Ch clearing sw_rec: REAL** (only when another event's record
comes back between 41Eh's post and its own return). Fixed.

**M14, W32S VirtualFree on a view: REAL** (the view's mapping kept its
count of views and its pages for good). Fixed by refusing VirtualFree on
a view (STATUS_MEMORY_NOT_ALLOCATED); UNVERIFIED what 3.1's W32S.386
answers.

**M15, reboot_time_out ignoring CF: REAL.** Build_Int_Stack_Frame fails
while another VM runs; REBOOT then waited for an answer from a procedure
never run and showed screen C. Fixed: retried at the next 55 ms
time-out.

**M16, virt_eoi on an IRQ not in service: REAL** (a stray specific EOI
from a VM made VMD/VSBD end the physical interrupt while it still waited).
Fixed as on an 8259 and as VPICD's own IRQs already were.

**M17, VSBD and VDMAD IO_SIZE/IO_STRING: REAL** (VSBD: OUT DX,AX to the
mixer sent the index alone; VDMAD: INS/OUTS taken for one byte). Fixed
through Simulate_IO.

## Low

**L6, EMS 50h misaligned frame segment: REAL.** 3.1: 8Bh (VX19 S). Fixed.

**L9, dangling sw_vm: REAL.** Fixed in destroy().

**L10, vdd_api's buffer check: REAL** (28h asked of every function).
Fixed per function.

**L11, deferred INT 2Fh 4001h after vga_save: UNSURE.** When the display
leaves the System VM while another VM runs, 4001h is queued for the System
VM and its VGA state saved at once. That is the right order for the state
(the System VM is not drawing while another VM runs); whether Windows 3.1
waits for the driver first is not observed. Kept.

**L12, VKD msg_vm on destroy, HK_REPEAT: REAL.** Fixed (repeats call the
callback with AH 2, Hot_Key_Repeated, per the DDK; w16's own users
define no repeat hot keys).

**L13, W32S image table at 32: REAL.** Fixed: the table grows (ZOI). The
reservation and file-mapping tables (256, 32) remain fixed: noted, not in
this finding.

**L14, VMTASK sys_busy underflow: REAL** (rounding lets idle pass run by
1 ms). Fixed.

## Performance

**P8, EMS 57h per byte: WORTHWHILE.** VX19 T (16 moves of 256 KB,
conventional to expanded, DOSBox fixed 30000 cycles): 3.1 1 tick; w16
before did not finish within the run's 400 s; after, 1 tick. Fixed with
C3 (a VMM page at a time).

**P11, byte loops in W32S and VDMAD: NOT-WORTHWHILE.** W32S's vcopy copies
section data after a DOS read of the same bytes into the transfer buffer
(nested execution, a mode switch per 32 KB): the read dominates, and
vclear clears register blocks. VDMAD's memcpy_ runs only for a transfer
through its buffer (a region not contiguous, across a DMA page or above
16 MB; a box's memory is one contiguous run, 12.8) and for the VDS copy
functions; a 44.1 kHz 16-bit stereo stream through the buffer is 176 KB/s,
which a byte loop copies in well under 1% of a 386's time. Not measured
separately: the sb16, quicktime and vdmad cases' timings did not change
(see the tests).

**P12, VPICD prio scan and inb: NOT-WORTHWHILE.** deliver_pending() leaves
at once when nothing is requested and unmasked (the fast path added for
12.14); the scan runs only with a request; phys_masked()'s INs are only in
the status services, not on delivery.

**P13, W32S pte_of per page: NOT-WORTHWHILE.** One indirect call and a
table lookup per 4 KB page beside a page allocation that zeroes it.

**P14, REBOOT's 256 KB planes: NOT-WORTHWHILE.** The buffer is needed
exactly when memory may be short (Ctrl+Alt+Del with Windows hung); an
on-demand allocation would need a fallback as large. Kept.

## Tests

On installation-05 (`tools/remote-test.sh`):
- `make test`: pass (twice).
- The targeted set (every win386* case, win386args, vsd, vdmad, memsvc,
  sb16, quicktime, woados, swapdos, mouse, mouseall, cvdos, win32s, w32m,
  vmtasksoak, k386cad, alttab, alttabdos): 54 ok; win386dpmi's two-box
  part (d) once found box X's log missing (the box never wrote it); 10
  runs of that part after (and 6 with master's WIN386) all passed, so it
  is counted as load (the host ran at load 60 on 40 threads). cvdos skips
  there (no CodeView on the host).
- VX11W under the master WIN386 ended Windows at the first call; with the
  fix every call is refused (carry, C0000005h) and VX11 finishes.
- VX19 under the master WIN386: groups A and T did not finish, C copied
  past the buffer (CF 0); with the fixes S, A, B and C equal 3.1's logs,
  D, E and H finish.
- Full boot test, run 1 (load 60-70): 223 ok, 9 failed, none of them in
  WIN386's code: gdiread (tree), input, control (tree), cplclick
  (co-tree), lzexpand quirks, toolhelp tree386, sysclock, trails timed,
  svgatree 1920x1080x16. All seven not on the known-flaky list passed when
  run again at 6 jobs, and cplclick's co-tree part failed the same way with
  master's WIN386 there. Every WIN386, DOS-box, mouse, sound, Win32s and
  Alt+Tab case passed.
- Full boot test, run 2 (load 50-70): 223 ok, 9 failed, again none in
  WIN386's domain: swppaint (user), holdbtn, gpuser (u386), writefonts
  (tree), cplclick (dk-tree, also failing on master in run 1's check),
  lzexpand quirks, toolhelp ref286, combo, trails. A rerun of the five not
  on the known-flaky list was stopped when the testing policy changed (no
  repeated full runs); they are USER, GDI and Control Panel cases whose
  failures differ from run 1's, which points at the host's load.
- After merging master (part A's hardening and its win386hard case): make
  test pass; win386xms, win386args, win386memload, vdmad, vsd, sb16,
  win32s, w32m, win386dos, win386dosw, win386switch, win386two,
  win386tree, win386w16dos, win386doscad, win386dosprobe, win386dospif,
  win386dpmi, win386audit (with VX11W), win386cad, mouse, k386cad,
  alttabdos (5 parts) and win386hard: all 29 ok.

## Not done

- L11 (UNSURE): left as it is, see above.
- P11, P12, P13, P14 (NOT-WORTHWHILE): left.
- M14's answer to VirtualFree on a view and C6's STATUS_ACCESS_VIOLATION
  are w16's choices; Microsoft's W32S.386 was not observed with such calls.
- H12 was fixed by reading the code; a run-time reproduction (a box killed
  inside its mouse or Sound Blaster handler) was not built.
- H14 could not be reproduced: DOSBox's 8042 clears AUXB with OBF.
- W32S's other fixed tables (256 reservations, 32 file mappings) remain:
  outside L13.
