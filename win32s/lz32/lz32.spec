# lz32.spec - w16's LZ32.DLL for its own Win32s (tools/mkthunk32.py;
# ARCHITECTURE.md 12.23a): Windows 3.1's LZEXPAND.DLL (lz32.c). Win32s
# 1.30c's functions and stubs: W32ALL (W32ALL_LIBS) on 3.1.

local LZOpenFileA
local LZClose
local LZRead
local LZSeek
local LZCopy
local CopyLZFile
local LZInit
local GetExpandedNameA
local LZStart
local LZDone
stub GetExpandedNameW
stub LZOpenFileW
