# version.spec - w16's VERSION.DLL for its own Win32s (tools/mkthunk32.py;
# ARCHITECTURE.md 12.23a): Windows 3.1's VER.DLL for 16-bit files, a
# Win32 file's version resource read here (version.c). Win32s 1.30c's
# functions and stubs: W32ALL (W32ALL_LIBS) on 3.1.

local GetFileVersionInfoSizeA
local57 GetFileVersionInfoA
local57 VerQueryValueA
local57 VerFindFileA
local VerInstallFileA
stub GetFileVersionInfoSizeW
stub GetFileVersionInfoW
stub VerFindFileW
stub VerInstallFileW
stub VerQueryValueW
