# VER.DLL audit triage (the second VER audit)

An outside, read-only audit of `shell/ver/ver.c` (written by another AI
model; not in the repository), correctness and 80286 performance: two
Medium findings (M1, M2), three Low (L1-L3) and five performance items
(P1-P5). Its claims were taken as leads, not facts: each was checked
against the code (master 1de5d28) and against Windows 3.1's VER.DLL
black-box, with Microsoft's library swapped in under the probe VRP
(`tests/ver/vrp.c`, ARCHITECTURE.md 20.1) and observed at run time only.
(The first VER audit's triage had this file's name; it is in git
history, ARCHITECTURE.md 20.8.)

Verdicts: **REAL**, **FALSE**, **3.1-BEHAVIOUR** (what 3.1 does: kept),
**HARDENING** (cheap and safe), **PARTLY** (each part's verdict given),
**UNSURE**; performance: **WORTHWHILE** or **NOT-WORTHWHILE**, measured.

## How it was checked

New probe sections (ARCHITECTURE.md 20.1):

- **c, corners** (compared, in every run; part x runs it in DOSBox-X
  too): a temporary file that cannot be created (DOSBox's and DOSBox-X's
  Z:, a floppy B: whose root directory is full: `tests/scripts/
  mkfloppy.py --fullroot`); LZEXPAND's 16 handles all taken; a
  destination "D:" with D:'s current directory elsewhere; how far into a
  60000-byte resource the destination's Translation is read (VTRX1-6);
  VerQueryValue on blocks whose one key is 8 to 1000 characters long,
  against paths one shorter, one longer, differing in the last character;
  15 pairs of names that might be "the same regardless of case".
- **t, stack** (exploration): the bytes below the caller's SP each
  function changes (a pattern laid down first; least of three calls).
- **p, perf** (exploration): `C:\VT\MARK.n` opens between single calls,
  for `[w16] int21log=1` on w16's tree, where Microsoft's VER.DLL can run
  too (tests/ver/vtree.sh with `DROPIN_INI=w16:int21log=1`): every INT 21h
  request KERNEL passes to DOS between two marks, the probe's task's,
  LZEXPAND's and KERNEL's included.
- **o, oom** (exploration, Standard mode): the global heap filled with
  fixed blocks (GlobalFix), every other 64K block cut to 16K, so that no
  60000 bytes are free in one piece (checked: a GlobalAlloc of 60064 fails
  just before the call), then VerInstallFile with 60000-byte version
  resources (VBIG, VBIG4).

## Findings

| ID | Verdict | Evidence | Action | Commit |
|---|---|---|---|---|
| M1 | PARTLY: the misreport REAL; the unchecked GlobalLock HARDENING | GlobalLock of a block just allocated moveable, not discardable, cannot fail on 3.1; passing its result unchecked is still unsafe. The misreport is real and observed (section o): with no 60000 bytes free in one piece, VBIG over VBIG (the same version) gave 00000007 (VIF_SRCOLD, VIF_MISMATCH, VIF_TEMPFILE) on w16, 00000000 on 3.1: w16's second block failed and was taken for "no version". With the old file's block failing, w16 skipped the comparison and overwrote the destination. 3.1 compared both files there: VBIG3 (3.0) over VBIG (3.10), both 60000-byte resources, gave 00000007 on 3.1, twice; so 3.1 needs less memory than two blocks of the resources' length, although it reads the whole resource (a Translation entry 59000 bytes into a 60000-byte resource counts, VTRX6). | getver: no memory, or a lock that fails: VerInstallFile returns VIF_OUTOFMEMORY (the SDK's bit) and deletes its temporary file. VBIG over VBIG and VBIG3 over VBIG now 00008000. Where 3.1 compares with memory w16 does not have, w16 still differs, now with an error instead of a wrong answer (ARCHITECTURE.md 20.3, 20.7): matching it would take a comparison that holds one file's root and reads the other's Translation from the file, for version resources far larger than any real one (a few hundred bytes to 2K). | 818669b |
| M2 | PARTLY: VerQueryValue REAL; VerFindFile and VerInstallFile FALSE (3.1 takes more) | Section t, the same probe and KERNEL (Standard mode; 386 Enhanced mode the same), bytes of the caller's stack, 3.1 / w16 before: VerQueryValue 70 / 620; VerFindFile 1374-1402 / 1174-1366; VerInstallFile 1574-1790 / 1234-1348; GetFileResource 754 / 466; GetFileVersionInfoSize 688 / 480; VerLanguageName 392 / 34. Only VerQueryValue overflowed where 3.1 does not (its name[256] and keyis's key[258]). | Names compared where they are (no copy, no buffer; also L3); the key comparison and the value offset inline in VerQueryValue (no near calls). VerQueryValue 620 -> 70, as 3.1; VerInstallFile 1348 -> 1234 (it calls VerQueryValue). The VerFindFile and VerInstallFile buffers left: within 3.1's own depth. | 818669b |
| L1 | REAL | Section c in DOSBox-X: its Z: refuses a creation with MS-DOS error 5, and 3.1 returns 00000A00 (VIF_CANNOTCREATE, VIF_ACCESSVIOLATION), w16 00000800. Error 2 (DOSBox's Z:, a full root directory in both emulators) gives VIF_CANNOTCREATE alone on 3.1 too. Error 32 cannot come from a name that is not there; w16 maps it as it does elsewhere (UNVERIFIED, ARCHITECTURE.md 20.7). | VIF_CANNOTCREATE with errbits(nErrCode). | 818669b |
| L2 | 3.1-BEHAVIOUR | Section c: with LZEXPAND's 16 handles taken, LZOpenFile returns -5 (LZERROR_GLOBALLOC) and 3.1's VerInstallFile of a compressed source returns 00010000 (VIF_CANNOTREADSRC), as w16 does. | Kept. | - |
| L3 | REAL | Section c: 3.1 finds keys of 256, 257, 258, 300, 511, 512 and 1000 characters by the same name and not by a name one shorter, one longer or differing in the last character; w16 found none of 256 or more (the key copy stopped at 257, the name at 255), and matched a key of 255 with a name of 256. | Fixed with M2 (in-place comparison). The case rule observed with it: character by character as lstrcmpi takes characters, nothing skipped or expanded (ARCHITECTURE.md 20.2); ASCII compared directly, other characters through lstrcmpi. | 818669b |
| P1 | NOT-WORTHWHILE | find_res does seek and read per entry, but section p: GetFileVersionInfoSize of RICH.DLL 19 INT 21h on w16, 25 on 3.1; of MIXED.DLL 23 against 31. w16 already does fewer than 3.1. | Left. | - |
| P2 | WORTHWHILE | Section p: VerInstallFile of a newer file over an older one 116 INT 21h on w16, 62 on 3.1; with differences 111 against 56. 3.1 opens each file once for the comparison; w16 opened each three times (GetFileVersionInfoSize, GetFileResourceSize, GetFileVersionInfo) and looked the resource up twice (W32SYS's PE conversion three times for a Win32 file). | getver opens the file, looks it up and reads it once (the same checks and lengths as the three calls). 116 -> 68, 111 -> 63. | 818669b |
| P3 | PARTLY: WORTHWHILE with M2; the WORD offsets NOT-WORTHWHILE | The copy of each key and a far lstrcmpi per sibling went with M2. The DWORD offsets guard sums past 64K (a child's end, a value claiming FFFFh): kept. | ASCII names compared without a call. | 818669b |
| P4 | NOT-WORTHWHILE | dos_call copies and converts an empty second name: a few hundred instructions beside the INT 21h it makes; its 288 bytes of buffers are within 3.1's depth (M2). | Left. | - |
| P5 | PARTLY | VerLanguageName's missing `break`: FALSE as a bug (the identifiers are unique; 3.1's names for all 65536 are the table's, ARCHITECTURE.md 20.2), a cheap stop. The two GlobalSize calls: real, trivial. The second try_dir(""): real when lpszAppDir is "" (the same OpenFile search twice): VerFindFile of a file not found 22 -> 12 INT 21h (3.1: 22). | All three done (no behaviour changes). | 818669b |

## Not in the audit: found on the way

- **A destination "D:"** (REAL, fixed): 3.1 puts no backslash after a
  drive's colon, so "D:" is D:'s current directory ("D:temp.000",
  "D:T.DLL"); w16 used D:'s root. Section c with D:'s current directory
  set to \VT\DST: 3.1 installs into D:\VT\DST, w16 put the file in D:\.
  VerFindFile with lpszAppDir "D:" the same. join() fixed.
- **KERNEL's OpenFile with OF_CREATE on "Z:TEMP.000"** (DOSBox's Z:,
  where nothing can be created): Microsoft's KERNEL created
  C:\WINDOWS\TEMP.000 (its OF_PARSE gave "Z:\TEMP.000"), w16's fails. So
  3.1's VerInstallFile with lpszDestDir "Z:" got VIF_CANNOTRENAME on
  Microsoft's KERNEL and VIF_CANNOTCREATE on w16's. A KERNEL matter, not
  probed further and not in the compared sections; left for KERNEL's
  owner.

## Tests

- `make -j8` clean (`-wx -we`); `make test` on installation-05: pass
  (tools/cpucheck.py included: no 386 instruction).
- Boot-test case **ver**, every part (s, 3, x, tree286, tree386, mods,
  fonts, fontsnew, w32s): ok, the new section corners equal to 3.1's in
  Standard and 386 Enhanced mode, in DOSBox-X, and with Microsoft's
  VER.DLL on w16's tree under both kernels; w32s: Win32 files' versions
  through Win32s's W32SYS.DLL as with Microsoft's. installers, win32s,
  w16write, cplclick: ok; msvc, msvcapps: ok with their parts skipped (no
  Visual C++ 1.52 on the host); zipsetup skipped (no installer).
- Full boot test at 818669b against master 1de5d28, both on
  installation-05: master 224 ok, 2 failures (lzexpand quirks, known;
  cplclick co-tree, passed on the branch); the branch 223 ok, 3 failures:
  lzexpand quirks (known), holdbtn (passed on a rerun), bigmem part ref
  (Microsoft's 386 Enhanced mode as the reference: TK63 still touching
  its 186 MB at the time limit; the branch's changed scripts gave the
  reference a new cache key, so it ran live where master's came from the
  cache; master forced to run it live passed, and the branch's rerun
  passed).
