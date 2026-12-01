# KERNEL audit triage (the second KERNEL audit)

An outside, read-only audit of `kernel/` (KRNL286.EXE and KRNL386.EXE;
written by another AI model; not in the repository), correctness and
80286 performance: one Critical finding (C1), five High (H1-H5), 14
Medium (M1-M14), 14 Low (L1-L14) and 20 performance items (P1-P20).
Its claims were taken as leads, not facts: each was checked against the
code (master df3e9ae) and, where 3.1's behaviour decides, against
Windows 3.1's KERNEL black-box, observed at run time only.

Verdicts: **REAL**, **FALSE**, **3.1-BEHAVIOUR** (what 3.1 does: kept),
**HARDENING** (cheap and safe), **PARTLY** (each part's verdict given),
**UNSURE**; performance: **WORTHWHILE** or **NOT-WORTHWHILE**, measured
where it was worth measuring.

## How it was checked

- **TK86** (`tests/apps/tk86.c`, helper task TK86A; new, in make test
  beside TK62; reference `tests/tk86ref.sh` on 3.1's KRNL386 in Standard
  and 386 Enhanced mode and on KRNL286, tables `tk86ref.h`,
  `tk86ref286.h`): sections "lcompact" (H1), "dta" (C1), "cdrprof" and
  "cdrof" (H4), "dscs" (M3), "pagelock" (M2), "glock" (L4), "hmemcpy"
  (M11), "nehdr" (L7), "winexec" (L5).
- **TK78** (boot-test case `selfload`, compared with 3.1's log): an
  exported `push ds / pop ax / nop` prologue in the loader segment and
  one in a segment the program's loader loads, read before and after
  PatchCodeHandle (H2).
- **TK85 case W** (`tests/faultbox.sh OUT W -T build/w16 -i
  w16:faultreptest=256`): a DLL whose WEP faults, with the crash log's
  DOS calls made to fault (H5).
- **VX16** (`tests/vx16run.sh OUT tree286`, w16's tree on its KRNL286 in
  Standard mode, `DROPIN_CYCLES="fixed 30000"`, 4 s a phase, two runs
  each, identical to the count but where noted): new phases `boot`
  (GetTickCount when VX16 starts from `run=`, after Program Manager;
  SYSTEM.DRV's count, which starts with the drivers), `wini`
  (GetProfileString of a missing key in WIN.INI's [windows]), `lmove`
  (LocalReAlloc moving a 12000-byte block), `hmem` (hmemcpy of 30000
  bytes), `load` (LoadLibrary and FreeLibrary of OLECLI.DLL), and the
  existing `galloc` and `prof`.

DOSBox does not check segment limits or writes through code selectors:
H2's and M11's faults do not show there (3.1's reference runs copy past
a limit too); they were judged from the code and the processor's rules.

## Critical and High

| # | Finding | Verdict | Evidence | Commit |
|---|---|---|---|---|
| C1 | task_exit_c's lazy DOS sync after gfree_owner sets the DTA from a freed block | **REAL** | TK86 "dta": a task with its DTA in a GlobalAlloc block ends right after another task's DOS call; w16 faulted in KERNEL (exception 0Dh at INT 21h AH=1Ah, make test); 3.1 goes on | c111766 |
| H1 | local compaction never moves a block past a fixed or locked one | **REAL** | TK86 "lcompact" on 3.1 (both kernels, both modes): a block below a locked one moves into the hole above it (+1A0h), and a fixed block of the largest free size then fits; w16 left it | b3d5caa |
| H2 | patch_prologues writes through a self-loader's code selectors | **REAL** (and 3.1 patches nothing there) | TK78 on 3.1: both exported prologues read `1E 58 90` after the load, `90 90 90` after PatchCodeHandle; w16 patched them at load (a fault on a processor; DOSBox let it through) and its PatchCodeHandle did nothing. Now: no load-time patch for self-loaders, PatchCodeHandle patches through a data alias; selfload case equal to 3.1 | 4f58a8e |
| H3 | SwitchStackTo/Back keep state in static data with interrupts on | **HARDENING** | nothing calls them at interrupt time that we know of (KERNEL is not reentrant there, and 3.1's behaviour then cannot be observed safely); rewritten to keep the state on the stacks at no cost; TK50 (make test) unchanged | fc0cd3f |
| H4 | FileCdr callback reentrancy in profile.c and file.c | **REAL** (both parts) | TK86 "cdrprof": a callback writing a second profile during KERNEL's write gave the first file the second's text under w16 (3.1 lost both writes: deliberately not copied, both kept); also found: 3.1 calls FileCdr for a new profile file only (once, 3Ch), never for one that is there; w16 recreated every file with 3Ch. TK86 "cdrof": OpenFile from the callback during OpenFile(OF_CREATE): 3.1's outer OFSTRUCT keeps its path; w16's got the inner's | ee94695 |
| H5 | WEP fault recovery when fault_box_log faults | **REAL** | TK85 case W with faultreptest=256: master ends with DOSBox's "CPU_SetSegGeneral: Stack segment zero" (box_ss 0) after "W F"; fixed: the WEP returns, the log goes on to "T done" | 3410535 |

## Medium

| # | Finding | Verdict | Evidence | Commit |
|---|---|---|---|---|
| M1 | KRNL386 GlobalReAlloc in place desynchronises page locks | **REAL** (WIN386 only, rare) | code: in-place shrink and growth changed the size between 0600h/0601h calls; a move (transplant) already moved the lock | 135bff1 |
| M2 | GlobalPageLock ignores DPMI failure, FFh on overflow | **REAL** | TK86 "pagelock" on 3.1: KRNL386's 256th lock returns 0 (w16 FFh); KRNL286 returns 1 every time and its count stays FFh through GlobalPageUnlock (w16 took one off); Pietrek ch. 2 for the DPMI refusal | 135bff1 |
| M3 | AllocDStoCSAlias always GlobalFix's | **REAL** | TK86 "dscs" on 3.1: lock count 1 after one alias and after two (w16: 2); Pietrek ch. 2's test (fixed handle or lock count: no fix) | a7aa56b |
| M4 | FreeSelector on a discarded block leaves a stale entry | **HARDENING** | code: only the descriptor was freed; a later GlobalFree of the handle would free whatever DPMI gave that selector to. Not observable on 3.1 safely | a7aa56b |
| M5 | find_in_table wraps at FFFFh | **HARDENING** | malformed files only | 59f952e |
| M6 | RT_NAMETABLE over 64K overruns its block | **HARDENING** | malformed files only (the block was cut to FFF0h, the read was not) | 59f952e |
| M7 | self-loader table sl_n never reset | **PARTLY** | the cap of 64 is harmless (GlobalHandle answers the rest); the stale entries could name another block's handle later: emptied at an outermost BootApp | 1cc3122 |
| M8 | LoadModule of a non-NE file from LibMain fails | **REAL** (code) | the "not NE" flag was set only at load depth 1; a LoadModule inside a load reads its file deeper. Not probed on 3.1 (a WinExec of a DOS program from a LibMain) | 1cc3122 |
| M9 | GetExePtr clobbers ES on an invalid handle | **HARDENING** | the routine's own contract ("nothing: ES kept"); the C it calls may change ES | 79c2019 |
| M10 | reboot_proc PUSHA around 386 C; in BOOT_TEXT | **PARTLY**: PUSHA **REAL**, BOOT_TEXT **FALSE** | k386c.c is compiled -3 and calls the Reboot VxD: the interrupted task's EAX-EDI upper halves were not saved; KERNEL never discards its own segments (kernel.lnk) | d3c8742 |
| M11 | hmemcpy: no present or limit check | **PARTLY** | not-present: **REAL** (VERR/VERW pass it, the load faults in KERNEL); limits: **REAL** on a processor, not on DOSBox (3.1's reference copied all 32 bytes past a 16-byte limit there, so TK86 notes it uncompared); the base lookup before validation: **FALSE** (a DPMI call on a bad selector just fails) | d10959a |
| M12 | seg_limit's LSL leaves AX; task_set_env unchecked, may lack two NULs | **REAL** (minor) | code | 3e0cf4f |
| M13 | WaitEvent loops for ever while in_sched | **HARDENING** | code: reschedule returns at once while in_sched (a WEP during task_exit_c); UNVERIFIED what 3.1 does there (not probed: a hang would stop the reference run) | 3e0cf4f |
| M14 | get_winflags' unchecked DPMI 0002h | **HARDENING** | DPMI 0002h does not fail for 0040h in practice; the selector is now asked for once | 3e0cf4f |

## Low

| # | Finding | Verdict | Evidence | Commit |
|---|---|---|---|---|
| L1 | KRNL386 GetFreeSpace(0) counts fixed discardable blocks | **FALSE** | TK62 "freespace" (make test, against 3.1): KRNL386 counts such a block as used, as w16 does (a fixed discardable block is not on the LRU list here) | - |
| L2 | GlobalFix etc. on a GlobalDOSAlloc block changes its 'M' | **UNSURE** | 3.1 keeps 'M' in the same lock-count byte (observed, global386.c), so its GlobalFix most likely changes it too; not probed, not changed | - |
| L3 | AllocSelector wraps on a 4 GB selector | **HARDENING** | lim >> 16 = FFFFh wraps n to 0, and what DPMI 0000h does with CX 0 is the host's; it now returns 0 there (larger counts fail in DPMI: the LDT has 8192 entries) | 7187509 |
| L4 | GlobalLock(-1)/GlobalUnlock(-1) do not take DS | **REAL** | TK86 "glock" on 3.1: DS:0000 and 0 (w16: NULL); Pietrek ch. 2 | 1518f1e |
| L5 | WinExec(NULL) faults; "" searches ".EXE" | **PARTLY** | NULL: TK86 "winexec": 3.1 returns 2; w16 read through NULL (2 under DOSBox, a fault on a processor): **HARDENING**, now 2 at once. "": **3.1-BEHAVIOUR** (TK62: WinExec("") returns 2, kept) | dafe424 |
| L6 | u8 wrap in mod_find_name for 255-byte "#" names | **REAL** (trivial) | "#" and 254 digits was refused | 59f952e |
| L7 | no NEF 2000h, "SZDD" checks | **PARTLY** | TK86 "nehdr" on 3.1 (both kernels, both modes): flag 2000h and linker version 3 give 11 (w16 loaded them: **REAL**, fixed, Pietrek's LoadExeHeader); "SZDD" gives 11, as w16 already did, not Pietrek's 19 (**FALSE**). (A first TK86 that loaded a copy with linker version 4 stopped 3.1's reference runs there, UNVERIFIED why; dropped) | 162f144 |
| L8 | vxlog .back clobbers the returned flags | **REAL** (debugging aid only; vx_common's SUB is before the VxD's entry, whose input flags mean nothing: not changed) | code | 761dcb7 |
| L9 | kstr TOP has no lower bound for expand-down | **HARDENING** | a string at or below an expand-down segment's limit faulted in KERNEL; now 0 as for other bad pointers; no stack added (TK84's rule: strstack case) | 8284d43 |
| L10 | PostEvent reads TDB_SIG of a not-present selector | **HARDENING** | VERW and LSL pass a not-present selector; LAR's P bit added | 3e0cf4f |
| L11 | FatalExit with no task bypasses kexit_to_dos | **HARDENING** | code | 3e0cf4f |
| L12 | atom name_copy truncation makes "#" + 256 digits an integer atom | **UNSURE** | what 3.1 parses for a 300-character "#nnn" is not known (GetProcAddress wraps "#65537" to 1, TK65); not changed | - |
| L13 | profile resolve() truncates long names | **HARDENING** | a cut name with ".." parts could name another file; now refused | e080613 |
| L14 | inittask stack top wraps when stack_size < STACK_SLOP | **FALSE** | the loader makes a program's stack at least 1400h (Pietrek; TK16), far above 96h | - |

## Performance (80286)

Measured (VX16, see above; counts per 4 s, master df3e9ae / the fixes
(to 9d1f352) / and the performance change d5568f5; prof varies by about
2% between runs, the rest not at all). hmem's gain is the hmemcpy
change's (P9 with M11), load's first step P16's (with H2):

| phase | master | fixes | + performance | |
|---|---|---|---|---|
| boot (ms) | 1098 | 1098 | 1043 | -5% |
| wini | 3008 | 3008 | 5296 | x1.76 |
| prof | 23760 | 23664 | 28272 | +19% |
| lmove | 980 | 980 | 14032 | x14 |
| hmem | 3904 | 7460 | 7460 | x1.9 (P9) |
| load | 88 | 90 | 95 | +8% (P16, P5) |
| galloc | 1784 | 1784 | 1792 | = |

| # | Item | Verdict | Evidence | Commit |
|---|---|---|---|---|
| P1 | profile.c: a far call per byte, two passes over a section | **WORTHWHILE** | AT() inline in the first 64K, find_key in one pass: wini x1.76, prof +19% | d5568f5 |
| P2 | lin_of in where_ok/compact, O(N²) compact | **PARTLY**: the WHERE_ANY short-circuit **WORTHWHILE** (trivial); compact's rescans **NOT-WORTHWHILE** (only when memory runs short) | galloc unchanged (its blocks come from the first fit) | d5568f5 |
| P3 | lin_zero on every GlobalAlloc, 32K chunks | **NOT-WORTHWHILE** | zeroing every block is a deliberate robustness choice (programs and w16's own modules may rely on zeroed memory; 3.1's is often zero from DPMI); galloc's blocks are ZEROINIT anyway | - |
| P4 | 8 DS reloads per INT 21h | **NOT-WORTHWHILE** | ~140 clocks against a DOS call that leaves protected mode (thousands) | - |
| P5 | module_of on every import relocation | **WORTHWHILE** | the module tables looked at before every segment of every module: load 90 -> 95 | d5568f5 |
| P6 | repeated DOS opens in module load and rsrc_init | **NOT-WORTHWHILE** | a few opens per module; load's time is mostly relocations | - |
| P7 | kmemset/kmemcpy/kmemmove byte loops | **WORTHWHILE** | string instructions: lmove x14 (a moved local block, as an edit control's text growing in Notepad) | d5568f5 |
| P8 | byte NUL scans in kstr.asm | **NOT-WORTHWHILE** | REPNE SCASB needs ES:DI and CX, which the stack-use rule (no pushes beyond 3.1's 6 bytes, TK84) leaves no room to spill; strings are short | - |
| P9 | hmemcpy REP MOVSB, DPMI calls | **WORTHWHILE** | REP MOVSW and no base lookups within one selector: hmem x1.9 (with M11's checks) | d10959a |
| P10 | GetWinFlags/GetVersion not cached | **NOT-WORTHWHILE** (but M14 asks for the 0040h selector once) | called rarely | 3e0cf4f |
| P11 | 6 DPMI calls per MakeProcInstance past 7 thunks | **NOT-WORTHWHILE** | programs make few thunks past the TDB's 7 | - |
| P12 | LOCALAPI DS reloads, GHEAPAPI LAR | **NOT-WORTHWHILE** | a few dozen clocks a call | - |
| P13 | heap_of's double sel_lim16 | **WORTHWHILE** (trivial) | one LSL fewer per Local* call | d5568f5 |
| P14 | 8192-entry seltab scan per task end | **NOT-WORTHWHILE** | once per task end, ~60K clocks | - |
| P15 | byte copy in f_read_seg for iterated segments | **NOT-WORTHWHILE** | iterated segments are rare (OS/2-era linkers) | - |
| P16 | gsize_of_sel in loops | **WORTHWHILE** (patch_prologues: once a segment, with H2) | load 88 -> 90 | 4f58a8e |
| P17 | ptr_room and passes in atom.c, kmisc.c | **NOT-WORTHWHILE** | atoms are short | - |
| P18 | O(N²/64) in thunk.c make | **NOT-WORTHWHILE** | only for unresolved imports and [w16] trace | - |
| P19 | thhook_sync per task switch | **NOT-WORTHWHILE** | a few far calls against a task switch | - |
| P20 | 3-5 DOS calls per module in diag_load_* | **NOT-WORTHWHILE** | only under WIN /B (BOOTLOG.TXT) | - |

## Overlap with the WIN386 audits

KERNEL reaches WIN386 through DPMI (page locks: M1, M2; descriptors)
and INT 2Fh (vxdlog's hook: L8; the Reboot VxD's Ctrl+Alt+Del
procedure: M10). M1 and M2 change only which DPMI 0600h/0601h calls
KERNEL makes; M10 only what KERNEL saves around its call of the Reboot
device's API. Neither audit's VMM or VxD changes are needed for these.

## Tests

On installation-05 (tools/remote-test.sh), the host at load 50-60
from other runs throughout:

- make test: pass (TK86 in it on KRNL286 and KRNL386, HDPMI16 and DOSX;
  TK50's SwitchStackTo, TK17's aliases, TK61, TK62, TK64 unchanged;
  cpucheck clean). One run beside the boot test lost TK66I to DOSBox's
  60 s limit under that load; alone it passed.
- the KERNEL cases: kernel, k286 (with k286x), k386, k386all, k386e,
  kexedir, kcmdline, selfload, rsrchandler, strstack, nametable,
  faultbox, faultrep, appexit, lastexit, exitexec, toolhelp, fp286,
  filecdr, bigmem, allw16, allw16full: all ok but toolhelp, whose 3.1
  side ("ref386", then "tree386"'s reference) did not finish a group
  (known flaky).
- atm and acroread (W16_ATM_DIR, W16_ACROREAD_DIR, W16_ACROATM_DIR),
  staroff (W16_STAROFF_ISO), win32s, installers: ok.
- the full boot test, twice: 224 and 225 ok. Failing: lzexpand quirks,
  trails, holdbtn, svgatree (known flaky); cplclick's co-tree part
  (fails on master here too); swppaint once (US47 did not end; ok on
  the second run); scrnsave's pwrun twice (W1: the password box's caret
  at x=298 in the other blink phase, 14 pixels) and dswapfail once: both
  ok when rerun alone.
