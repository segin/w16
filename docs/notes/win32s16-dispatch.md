# WIN32S16's dispatchers, as Microsoft's Win32s 1.30c uses them (2026-12-10)

Observed on Windows 3.1 with Win32s 1.30c under QEMU + gdb (`tests/win32s/gdbtrace.sh`, `--dispatch 0010,0014,0018,001C`), W32ALL calling every KERNEL32, USER32 and GDI32 function once (`[w32all] con=1` names each call). Run-time observation only: registers, stack values and the 16-bit functions each dispatcher index called (named from TK96's export lists); no instruction of Microsoft's was read.

WIN32S16's DGROUP holds four dispatchers (far pointers at DS:10h-1Ch); the 32-bit side calls one with a function index in BX. Each table below lists the indices seen, the W32ALL function being called when the index first appeared ("?": during Win32s's own start, before W32ALL named a call) and the 16-bit calls the dispatcher made for it ("(none)": it answered itself; a selector:offset: code loaded at boot that is not an export TK96 listed).

Most of USER32's and GDI32's functions do not use these: they go through the transition stubs at DS:40h-48h, which take a 16:16 target from the 32-bit side (ARCHITECTURE.md 12.23), so WIN32S16 needs no table for them. The indices here are what a replacement WIN32S16 has to answer for Microsoft's W32SKRNL and DLLs.

W32ALL's calls that hang on 3.1 were skipped (HeapAlloc, RtlUnwind, SetFileAttributesA, UnhandledExceptionFilter, LoadMenuIndirectA, PtInRect, CreateDCA, CreateICA, ResetDCA); CharLowerBuffW stopped the tracer once and the run went on after it. An index first reached from a skipped function is missing.


## 1427:0FF0 (W32SKRNL services), 9 indices

| BX | first W32ALL call | 16-bit calls |
|---|---|---|
| 0002h | KERNEL32.HeapFree | (none) |
| 000Ah | KERNEL32.OutputDebugStringA | KERNEL.0073 |
| 0010h | ? | (none) |
| 0012h | KERNEL32.LoadLibraryA | KERNEL.004A |
| 0014h | ? | KERNEL.0086 |
| 0016h | ? | KERNEL.0087 |
| 0018h | ? | KERNEL.0088 |
| 001Ch | ? | KERNEL.0033 KERNEL.005F KERNEL.0032 KERNEL.0032 KERNEL.0060 |
| 0020h | ? | 003B:020E KERNEL.005A KERNEL.0058 KERNEL.0085 |

## 1427:00A2 (KERNEL32), 42 indices

| BX | first W32ALL call | 16-bit calls |
|---|---|---|
| 0000h | KERNEL32.GetTempFileNameA | USER.000F |
| 0002h | ? | 003B:020E KERNEL.003A |
| 0004h | ? | 003B:020E KERNEL.0080 |
| 0006h | KERNEL32.OpenFile | KERNEL.004A |
| 0008h | ? | USER.010C |
| 000Ah | KERNEL32.GlobalDeleteAtom | USER.010D |
| 000Ch | KERNEL32.WritePrivateProfileSectionA | KERNEL.0081 |
| 000Eh | KERNEL32.GetDriveTypeA | (none) |
| 0010h | KERNEL32.GetVersion | KERNEL.0003 |
| 0012h | KERNEL32.GlobalFindAtomA | USER.010E |
| 0014h | KERNEL32.GetDateFormatA | KERNEL.0086 |
| 0016h | KERNEL32.GlobalLock | (none) |
| 0018h | KERNEL32.GlobalUnWire | (none) |
| 001Ah | ? | KERNEL.006B |
| 001Ch | KERNEL32.WriteProfileSectionA | KERNEL.003B |
| 001Eh | KERNEL32.GlobalAlloc | KERNEL.000F KERNEL.00C5 KERNEL.0024 |
| 0020h | KERNEL32.GlobalFree | (none) |
| 0024h | ? | KERNEL.0163 |
| 0032h | KERNEL32.ContinueDebugEvent | (none) |
| 004Ah | KERNEL32.LoadLibraryA | 003B:020E KERNEL.005F |
| 004Ch | KERNEL32.CopyFileA | 01B7:086C |
| 004Eh | ? | 003B:020E 01B7:0843 |
| 0052h | USER32.CharToOemBuffA | 01B7:08EB |
| 0058h | KERNEL32.FindFirstFileA | 011F:1B34 003B:020E 011F:1B34 011F:1B34 011F:1B34 |
| 005Ah | ? | 01B7:083E |
| 0060h | KERNEL32.GetVolumeInformationA | KERNEL.0066 KERNEL.0066 KERNEL.0066 KERNEL.0066 KERNEL.0066 |
| 0062h | ? | (none) |
| 0066h | KERNEL32.InitAtomTable | KERNEL.0044 |
| 0068h | KERNEL32.GetAtomNameA | KERNEL.0048 |
| 006Ah | KERNEL32.DeleteAtom | KERNEL.0047 |
| 006Ch | KERNEL32.FindAtomA | KERNEL.0045 |
| 006Eh | KERNEL32.AddAtomA | 003B:020E KERNEL.0046 |
| 0070h | ? | KERNEL.0087 |
| 0072h | KERNEL32.GlobalGetAtomNameA | USER.010F |
| 0074h | KERNEL32.GlobalUnfix | (none) |
| 0076h | KERNEL32.GlobalFix | (none) |
| 0078h | KERNEL32.GlobalCompact | KERNEL.0019 |
| 007Ah | KERNEL32.GlobalHandle | (none) |
| 007Ch | KERNEL32.GlobalSize | (none) |
| 007Eh | KERNEL32.GlobalFlags | (none) |
| 0080h | KERNEL32.GlobalReAlloc | (none) |
| 0094h | ? | (none) |

## 141F:0220 (USER32), 37 indices

| BX | first W32ALL call | 16-bit calls |
|---|---|---|
| 0000h | ? | USER.0042 |
| 0002h | ? | USER.0044 |
| 0004h | ? | USER.00B4 |
| 0010h | USER32.BeginPaint | USER.0027 |
| 001Eh | ? | USER.00B3 |
| 004Ah | USER32.ChangeMenuA | USER.0099 |
| 004Eh | USER32.ClientToScreen | USER.001C |
| 006Ah | USER32.AdjustWindowRectEx | USER.01C6 |
| 006Eh | USER32.AdjustWindowRect | USER.0066 |
| 0086h | USER32.BeginDeferWindowPos | USER.0103 |
| 00A2h | USER32.CreateCaret | USER.00A3 |
| 00A4h | USER32.AppendMenuA | USER.019B |
| 00B0h | USER32.CloseClipboard | KERNEL.0024 |
| 00B8h | USER32.CreateWindowExA | USER.01C4 |
| 00C2h | USER32.CheckMenuItem | USER.009A |
| 00C8h | USER32.BringWindowToTop | USER.002D |
| 00DCh | USER32.CreateIcon | USER.0197 |
| 00EAh | USER32.CreateMenu | USER.0097 |
| 011Ah | USER32.CreateDialogParamA | USER.00F1 |
| 0130h | USER32.CopyIcon | USER.0170 |
| 0146h | USER32.CreateDialogIndirectParamA | KERNEL.000F KERNEL.0012 |
| 0156h | USER32.CreateCursor | 003B:020E USER.0196 |
| 015Ch | USER32.ArrangeIconicWindows | USER.00AA |
| 015Eh | USER32.ChangeClipboardChain | (none) |
| 0160h | USER32.CheckDlgButton | (none) |
| 0162h | USER32.CheckRadioButton | USER.0060 |
| 0164h | USER32.ChildWindowFromPoint | USER.00BF |
| 0168h | USER32.CloseWindow | USER.002B |
| 016Ah | USER32.CountClipboardFormats | (none) |
| 016Ch | USER32.CreatePopupMenu | USER.019F |
| 01D8h | USER32.DdeAddData | (no stop) |
| 01DCh | USER32.DdeAccessData | KERNEL.0014 KERNEL.0012 |
| 01EEh | USER32.AnyPopup | USER.0034 |
| 01FCh | USER32.DdeAbandonTransaction | (none) |
| 0204h | ? | (none) |
| 0216h | ? | (none) |
| 0218h | ? | (none) |

## 13EF:0168 (GDI32 (also from USER32 code)), 10 indices

| BX | first W32ALL call | 16-bit calls |
|---|---|---|
| 0000h | USER32.CopyImage | GDI.002D |
| 0002h | USER32.CopyImage | GDI.0001 |
| 000Ah | ? | GDI.0042 |
| 000Ch | ? | GDI.0050 |
| 0012h | USER32.CopyImage | GDI.0009 |
| 0014h | USER32.CopyImage | GDI.0034 |
| 0016h | USER32.CopyImage | GDI.0044 |
| 0042h | USER32.CopyImage | GDI.0052 |
| 0050h | USER32.CopyImage | GDI.0023 |
| 0076h | USER32.CopyImage | GDI.0030 |
