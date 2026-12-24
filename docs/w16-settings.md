# The `[w16]` section of SYSTEM.INI

Windows 3.1 has no `[w16]` section; every key here is w16's own. 3.1
ignores the section, so a SYSTEM.INI may carry it whichever system
reads it. Each key is read once, when the module that uses it starts,
so a change takes effect at the next start of Windows (or of the program,
for an application's own key). Values are decimal unless noted.

There are two kinds of key:

- **Enhancements** go beyond Windows 3.1. Under w16's fidelity rule
  (ARCHITECTURE.md §6.8), each must be switchable back to stock 3.1 by
  configuration alone: with the stock value there is no visible
  difference and nothing an application could see. Compatible
  enhancements are on by default; ones that can break programs are off.
- **Debugging aids** change nothing an application sees. They report,
  log or check, and are meant for development and tests.

## Enhancements

| Key | Default | Stock 3.1 | Read by | What it does |
|---|---|---|---|---|
| `ScrollBarMenu` | `1` | `0` | USER | The right-click shortcut menu on scroll bars of Windows 2000 and later: Scroll Here, Top, Bottom, Page Up, Page Down, Scroll Up, Scroll Down (Left Edge, Right Edge, Page Left ... on a horizontal bar). |
| `DesktopVersion` | `1` | `0` | USER | The version stamp in the desktop's bottom right corner ("Standard Mode w16 v0.1 Debug Release *commit*"), in the style of Windows 3.0's debug pre-release builds. |
| `NotepadAccelerators` | `1` | `0` | w16's Notepad | Later Windows' Notepad keys, shown in its menus: Ctrl+N New, Ctrl+O Open, Ctrl+S Save, Ctrl+P Print, Ctrl+A Select All, Ctrl+F Find, and F1 shown for Contents. `0` gives 3.1's exact menu and accelerator table. |
| `ExtendedUserHeap` | `0` | `0` | USER | Windows kept outside USER's DGROUP, so far more windows fit. Can break programs that read USER's internal structures, so it is off by default. |
| `ExtendedGdiHeap` | `0` | `0` | GDI | GDI objects kept outside GDI's DGROUP, so far more objects fit. Can break programs that read GDI's internal structures, so it is off by default. |
| `PEError` | `1` | `0` | KERNEL | Starting a 32-bit program (a PE file, e.g. a Windows 95 program) when Win32s is not installed (no W32SYS.DLL where libraries are searched): WinExec returns 21 and starts nothing, and w16's Program Manager says "Cannot run *file*. This 32-bit program requires Win32s, which is not installed." `0`: as 3.1, the program's MS-DOS stub runs as a DOS program ("This program cannot be run in DOS mode."). LoadModule returns 21 either way, as on 3.1. |
| `MouseTrailDecay` | `2` | — | VGA.DRV | With Mouse Trails on, how many timer ticks (55 ms each) a stopped pointer's trail takes to drop each image: `2` fades a full trail in about 0.6 s, as Windows 3.1 looks when used; `1` drops one image a tick, as 3.1's driver does when driven directly by a probe. |
| `LargeMemory` | `1` | `0` | DOSX, WIN386 | How extended memory is taken from XMS. With an XMS 3.0 driver on a 386, w16's DOS extender (Standard mode) and WIN386 (386 Enhanced mode) take the largest free block with XMS 3.0's functions 88h and 89h, whose sizes are 32-bit, then any other blocks; DOSX makes blocks that follow one another one free block. Programs then see one free block as large as the memory (DPMI 0500h, GetFreeSpace, GlobalCompact, TOOLHELP's MemManInfo); some old programs mishandle free-memory values that large. `0`: only XMS 2.0's 08h and 09h, which stop at 65,535 KB a block, and in Standard mode each block apart, as Windows 3.1's DOSX: DPMI 0500h's largest block is then at most 64 MB, while all the memory is still used, as on 3.1 (ARCHITECTURE.md 9.6, "More than 64 MB"). With 64 MB or less there is no difference. On an 80286 the key has no effect. |
| `RegeditNewStyle` | `2` | `0` | w16's REGEDIT | `1`: the Registration Info Editor starts in its New Style view, a Windows 95 Registry Editor-like layout (a key tree with folders and +/- boxes, a splitter, a Name/Data value list, a status bar with the key's path, Registry/Edit/View/Help menus, in-place rename, Edit String); `2` (the default): it starts in 3.1's views; with `1` or `2` every view has View > New Style to switch, and the choice is written back here. `0` is 3.1's program exactly: no View menu, nothing else. |
| `FileManagerWfW` | `1` | `0` | w16's File Manager | The look and commands of Windows for Workgroups 3.11's File Manager (ARCHITECTURE.md 15.7): toolbar with a drive box, one drive bar, the status bar with help on the menus, Tile Horizontally and Vertically, version information in Properties, extensions' toolbar buttons, and with a network driver that has them Connect Network Drive, Share As and the shared directories' folders. `0`: Windows 3.1's File Manager. Without COMMCTRL.DLL it is 3.1's in any case. |
| `PifFieldFix` | `1` | `0` | w16's PIFEDIT | When the PIF Editor reads a PIF, 3.1's cuts each text field after its last non-blank character with a NUL, which for a field filled with NULs to its end lands on the byte after it: re-saving Setup's DOSPRMPT.PIF turns 640 KB into 512 KB, and re-saving a PIF made in Standard mode damages the name of its "WINDOWS 286 3.0" section. `1`: nothing is written outside a field. `0`: 3.1's exact bytes. |
| `FontAliases` | `Arial,Times New Roman,Courier New` | (empty) | GDI | Font aliases (ARCHITECTURE.md §11.12): each listed name that no installed font has and that WIN.INI `[FontSubstitutes]` gives an installed TrueType face (w16's tree: Arial=w16 Sans, Times New Roman=w16 Serif, Courier New=w16 Mono) is listed by EnumFonts and EnumFontFamilies, with no face asked too, as that face's fonts under the name, and GetTextFace answers it; programs that look for Arial in the font list (Microsoft Query's Cue Cards) find it. 3.1 lists such a substitute under neither name. With those fonts installed (Windows 3.1's own) it changes nothing. |
| `W32SReplace` | `1` | — | WIN386 | A `[386Enh] device=` line whose file is W32S.386 (Win32s 1.30c's device, as its Setup writes it) loads w16's own W32S device, built into WIN386.EXE, which answers Win32s's device API with w16's own memory management (ARCHITECTURE.md 12.20). `0`: the file as written; Microsoft's W32S.386 does not load on w16's VMM (12.18), so Win32s then does not start. Microsoft's WIN386 always loads Microsoft's file. With it WIN386 takes at most 512 MB of memory, so that Win32s's address space (from 16 directory entries past that memory's window up to C0000000h, Win32s's own DLLs at B0000000h) fits; with more, Win32s did not start (ARCHITECTURE.md 12.20). |
| `DebugToAux` | `0` | `1` | KERNEL | Where OutputDebugString's text goes with no debugger. `1`: always to DOS handle 3 (AUX), as 3.1's retail KERNEL does (in DOSBox AUX is the console, so the text is painted over Windows' screen). `0`: to AUX only when it is not the console, and always to `debuglog`. |

w16's test harness writes the stock values (`DesktopVersion=0`,
`NotepadAccelerators=0`, `FileManagerWfW=0`, `DebugToAux=1`, `PEError=0`) for every test that compares
with Windows 3.1 (not `LargeMemory=0`: the tests' machines have 16 MB, where
both values give the same; the boot-test case `bigmem` runs with more), and
`tests/refrun.sh` `RegeditNewStyle=0` for the Registration Info Editor's
comparisons (`tests/rescenarios.sh`); another value is set per test with `tests/dropin.sh
-i w16:KEY=VALUE` or the `DROPIN_INI` environment variable (TESTING.md).

The VM Task Manager's device (VMTASK.386, ARCHITECTURE.md 15.12) is
switched by its own line instead: the install tree's SYSTEM.INI has
`device=vmtask.386` in `[386Enh]`; without the line nothing of it is
loaded, as in stock 3.1. Loaded, it changes nothing a program sees
(it only counts; VMTASK.EXE without it shows the Windows tasks alone).

## Debugging aids

| Key | Default | Read by | What it does |
|---|---|---|---|
| `debuglog=FILE` | none | KERNEL | Writes w16's own diagnostics to FILE: parameter-error notes (HandleParamError), WinOldApCall, calls to unimplemented imports, `schedlog`, `modmap` and a copy of OutputDebugString's text. Without it they go to standard output only while no Windows screen is up. |
| `trace=MOD.ORD,...` | none | KERNEL | Records every call to the listed imports (`MOD.*` every import from MOD, `MOD.N-M` a range; `!MOD.ORD` or `!MOD.N-M` leaves them out, e.g. `KERNEL.*,!KERNEL.91`) (caller, AX, BX, CX, DX, SI, DI, the first six argument words), the last 400, printed in the fault, watchdog and hangwatch reports and when Windows ends. Only imports bound by the loader: procedures a module gets with GetProcAddress are not traced. |
| `tracefrom=MODULE` | none | KERNEL | With `trace`: only the calls made from MODULE's code (e.g. `MMSYSTEM`), so that other callers do not push them out of the ring. |
| `modmap=1` | `0` | KERNEL | Prints every module's selectors once the shell is loaded (and when Windows fails at boot). |
| `watchdog=SECONDS` | `0` (off) | KERNEL | If the boot makes no progress for SECONDS, prints where the processor has been and exits. The test harness sets 15. |
| `hangwatch=SECONDS` | `0` (off) | KERNEL | After the boot: if SECONDS pass with no task switch and no pass of KERNEL's idle loop, prints where the processor has been (as `watchdog`, with the `trace` ring) and exits. For hangs of the whole system once Windows is up (`tests/qtplay.sh` sets 30). A program that computes for that long without yielding trips it too (QuickTime's installer unpacks for 15-21 s on an idle host and up to 46 s under load: give such a case a margin). With `exitmsg`, the longest stretch without progress is printed as Windows ends. |
| `CrashLog` | `1` | KERNEL | Every fault KERNEL takes (one that ends Windows with its report, and a program's fault that gets Windows' Application Error box) is appended to `W16CRASH.TXT` in the Windows directory: a separator line, a header with DOS's date and time and w16's version and build, then every line of the report (for a report that ends Windows, the screen's lines and what the screen leaves out for room: more stack words and frames, the last 64 INT 21h calls); a program's fault ends with a line saying it got the box. Reports accumulate; a file over 64 KB at the start of a report is emptied first. A file that cannot be written is skipped silently; the screen then lacks the closing `w16: report written to ...` line. `0`: no file. On by default: a program sees nothing of it (3.1 writes no file). |
| `FaultBox` | `1` | KERNEL | A program's fault (in its own code, a DLL it calls, USER, GDI, a callback: anywhere but KERNEL's own code) gets Windows 3.1's Application Error box ("NAME caused a General Protection Fault in module FILE at 0002:0125.", Close; in 386 Enhanced mode a general protection fault first offers Close or Ignore; a divide by zero gets "System Error", "Divide By Zero or Overflow Error"), then the program ends and Windows goes on, as on 3.1 (ARCHITECTURE.md §9.7). The fault still goes to `W16CRASH.TXT`. `0`: every fault is reported on the screen (80x50) and ends Windows (code FFh), w16's behaviour before; for debugging. KERNEL's own faults, a fault while a program's box is up, and faults before USER is there always end Windows with the report. |
| `exitmsg=1` | `0` | KERNEL | Prints `w16: back to DOS, code N` when Windows ends. 3.1 prints nothing. |
| `schedlog=1` | `0` | KERNEL | Logs every task switch with what caused it (start, Yield, OldYield, DirectedYield, WaitEvent). |
| `heapcheck=1` | `0` | KERNEL | Checks the global heap and the caller's local heap at every allocation, free, lock and task switch; at the first inconsistency it reports what is wrong and where, and ends Windows. Slow. |
| `idle1689=1` | `0` | KERNEL | A test option: makes the 386 Enhanced mode idle call (INT 2Fh AX=1689h) on every pass of KERNEL's idle loop, as a stress accelerator. 3.1's KRNL286 never makes it. |
| `userlog=1` | `0` | USER | Writes USER's diagnostics to `C:\USER.LOG` (with each dialog template's header and items, the icons a program makes, and the icons USER's DIB handler is given). |
| `menulog=1` | `0` | USER | Writes every menu call USER receives to `C:\W16MENU.LOG`: CreateMenu, CreatePopupMenu, DestroyMenu, AppendMenu, InsertMenu, ModifyMenu, ChangeMenu, RemoveMenu, DeleteMenu, SetMenu, LoadMenu, LoadMenuIndirect (the template's bytes) and the item queries, with their flags, ids, the item text's bytes and the result. For callers `trace` cannot see (Win32s builds a Win32 program's menus with procedures it gets by GetProcAddress). |
| `gdilog=1` | `0` | GDI | Writes GDI's diagnostics to `C:\W16GDI.LOG`: unimplemented ordinals, the display driver's Enable, the font table and font mapping, and each SetDIBits, GetDIBits, SetDIBitsToDevice and StretchDIBits call's DIB format (size, bit count, compression, colours used, image size, colour use) and result. |
| `vmmtrace=1` | `0` | WIN386 | The 386 Enhanced mode VMM's detailed trace, written to COM1 (with the VxDs' dynamic links and callbacks; a VMM service w16 lacks then fails with carry during initialisation instead of ending Windows with a message, so that one run shows all a device needs). With it, w16's W32S device (ARCHITECTURE.md 12.20) traces every call of Win32s's device API. |
| `vmmtrace=2`..`4` | `0` | WIN386 | More of the VMM's debugging aids (ARCHITECTURE.md 12.18): 2 the DOS VMs' trace; 3 watches a device's reads of the VMM's memory through `_MapPhysToLinear`; 4 steps a device's Device_Init (W32S.386's, or `stepdev`'s). |
| `vmmtraceport=HEX` | `3F8` | WIN386 | The serial port the VMM's trace is written to (its I/O address; `0`: no trace at all). Nothing is written while a program or a mouse has that port. |
| `stepdev=NAME` | `W32S` | WIN386 | With `vmmtrace=4`: the device (its DDB name) whose Device_Init is stepped. |

## Example

```ini
[w16]
; stock Windows 3.1 behaviour
ScrollBarMenu=0
DesktopVersion=0
NotepadAccelerators=0
DebugToAux=1
PEError=0
LargeMemory=0
; while debugging
debuglog=C:\W16DBG.LOG
watchdog=15
```
