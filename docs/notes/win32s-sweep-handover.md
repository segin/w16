# Win32s: the W32ALL sweep (2026-12-10)

W32ALL (`tests/win32s/w32all.c`) calls every KERNEL32, USER32 and GDI32
function in OpenWatcom's NT import libraries once, with zeroed arguments
(2050 functions, `tools/mkw32all.py`). For each one it logs:
- whether Win32s has it;
- the return value;
- the exception code;
- the last error. 78h, "call not implemented", marks a stub.

## How to run it

- **DOSBox-X:** `tests/win32s/w32allrun.sh OUTDIR`.
- **QEMU with KVM:** `tests/win32s/w32allqemu.sh OUTDIR`.
- **Options (both runners):**
  - `W32ALL_TREE=1` (DOSBox-X runner) or the default (QEMU runner): w16's
    tree with Microsoft's Win32s files.
  - `W32ALL_REF=1` (QEMU runner): Microsoft's Windows 3.1.
  - `W32ALL_FROM` and `W32ALL_TO`: the range of the list to call.
- **WIN.INI [w32all]:**
  - `from=` and `to=`: the range;
  - `skip=`: indexes not to call;
  - `con=1`: name each call on QEMU's debug console, for `tools/gdbtrace.py
    --dispatch`;
  - `exit=1`: Windows ends when the sweep is done.
- **Restarts:** a run that hangs starts again after the last function logged.
  If it logged nothing, it starts one function further on: a crash of
  DOSBox-X loses the lines not yet written.

## What was found

- **UnhandledExceptionFilter** crashes DOSBox-X itself, with a segfault on
  the host. Under QEMU it only hangs.
- **3.1 under QEMU** (Microsoft's Windows and Win32s): 2041 functions
  logged, 1312 present, 611 stubs.
- **w16's tree against 3.1**, both under QEMU:
  - GetSystemInfo, DefDlgProcA and EnumWindows hang only on w16;
    SetFileAttributesA hangs only on 3.1.
  - 60 functions differ in their result or last error. Many are USER and GDI
    calls that 3.1 refuses with 57h and w16 accepts (IsWindowEnabled(0),
    CreateBitmap, CreateRoundRectRgn, CharToOemBuffA, ...).
  - These are leads for w16's KERNEL, USER and GDI, not verified: the
    calls' zeroed arguments change state, and the two runs restarted at
    different places.

## Followed up (2026-12-10)

- **GetSystemInfo hung:** w16's W32S device reset the whole session on
  every function 1Ah call. Win32s asks 1Ah again for the arena's base
  (EBX 20F0h), and every mapping went. Fixed: only a 1Ah given the DOS
  block of function 16h starts a session.
- **USER and GDI, 46 differences:** US50 (`tests/apps/us50.c`, boot-test
  cases `zeroargs` and `zeroargsgdi`) calls the 16-bit functions behind
  them with the same zero arguments. w16 now gives 3.1's results:
  - USER: NULL handles and empty sizes, and null callbacks (EnumWindows
    with NULL called address 0: the Win32s hang);
  - GDI: NULL DCs, zero-size bitmaps and regions;
  - the printing API (StartDoc ... AbortDoc, over the escapes) and
    CreateRoundRectRgn, which were generated stubs returning 0.
- **DefDlgProcA:** still hangs on w16's tree, with a GP fault in 16-bit code
  at DBF:606C, ES 0, right after W32ALL's log write.
  - It still hangs with 3.1's KRNL386, USER and GDI copied into the tree
    (`W32ALL_COPY`), so the difference is w16's 386 Enhanced mode: the VMM
    or the W32S device.
  - On 3.1, VXY in front of W32S.386 (`VXYFaults`, skipping the VMM's own
    I/O traps at 0157h) sees no fault at all during the call.
  - So some value the device or the VMM gives Win32s's 16-bit code is
    different. Next: the registers at that point on both systems
    (gdbtrace `--break`).
- **Dispatcher map:** `docs/notes/win32s16-dispatch.md` has the 98 indices
  traced on 3.1, with the 16-bit calls each makes.

## Next, for WIN32S16

1. (Done: the dispatcher map.) The transition stubs' targets (DS:40h-48h)
   need no table; their calls can be listed the same way with --callbacks
   if a replacement needs them.
2. Rebuild WIN32S16 to match: the table of indexes for each dispatcher, the
   structure at 46E6h, and ordinal 2.
