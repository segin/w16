# olesvr32.spec - w16's OLESVR32.DLL for its own Win32s (tools/mkthunk32.py;
# ARCHITECTURE.md 12.23a): Windows 3.1's OLESVR.DLL, every function
# hand-written (olesvr32.c: 16-bit twins of the server's structures).

local OleBlockServer
local OleQueryServerVersion
local OleRegisterServer
local OleRegisterServerDoc
local OleRenameServerDoc
local OleRevertServerDoc
local OleRevokeObject
local OleRevokeServer
local OleRevokeServerDoc
local OleSavedServerDoc
local OleUnblockServer
