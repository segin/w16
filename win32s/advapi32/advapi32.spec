# advapi32.spec - w16's ADVAPI32.DLL for its own Win32s (tools/mkthunk32.py;
# ARCHITECTURE.md 12.23a): the registry, through Windows 3.1's SHELL.DLL
# (advapi32.c). 3.1's registry has keys and their unnamed values only.

local RegOpenKeyA
local RegOpenKeyExA
local RegCreateKeyA
local RegCreateKeyExA
local RegCloseKey
local RegDeleteKeyA
local RegDeleteValueA
local RegQueryValueA
local RegQueryValueExA
local RegSetValueA
local RegSetValueExA
local RegEnumKeyA
local RegEnumKeyExA
local RegEnumValueA
local RegQueryInfoKeyA
local RegFlushKey
