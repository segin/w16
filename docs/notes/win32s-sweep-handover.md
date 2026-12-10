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

## Next, for WIN32S16

1. Run W32ALL on 3.1 under `tests/win32s/gdbtrace.sh` with
   `GDBTRACE_INI=w32all:con=1`, `GDBTRACE_FILES` set to W32ALL.EXE, and
   `--dispatch 0010,0014,0018,001C`. This gives each function's dispatcher
   index and the 16-bit KERNEL, USER or GDI call it makes (the DISPATCH
   lines name the W32ALL function).
2. Rebuild WIN32S16 to match: the table of indexes for each dispatcher, the
   structure at 46E6h, and ordinal 2.
