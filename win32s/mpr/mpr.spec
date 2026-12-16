# mpr.spec - w16's MPR.DLL for its own Win32s (tools/mkthunk32.py;
# ARCHITECTURE.md 12.23a). Win32s 1.30c has no network provider: its MPR
# (a module of Win32s's own, no MPR.DLL file in its directory) has these
# names, and each returns 78h (ERROR_CALL_NOT_IMPLEMENTED) with last error
# 78h, its outputs untouched: observed with W32NP (tests/win32s/w32np.c) on
# 3.1 for WNetOpenEnumA/W, WNetEnumResourceA/W and WNetCloseEnum; the
# others found there by name and taken to answer the same (UNVERIFIED;
# WNetFormatNetworkNameA/W and WNetSetConnectionA/W, not in Watcom's
# MPR.LIB, are written by hand in mpr.c).
# 7-Zip's Win32 installer imports the enumeration.

fail 78 78 MultinetGetConnectionPerformanceA
fail 78 78 MultinetGetConnectionPerformanceW
fail 78 78 WNetAddConnection2A
fail 78 78 WNetAddConnection2W
fail 78 78 WNetAddConnection3A
fail 78 78 WNetAddConnection3W
fail 78 78 WNetAddConnectionA
fail 78 78 WNetAddConnectionW
fail 78 78 WNetCancelConnection2A
fail 78 78 WNetCancelConnection2W
fail 78 78 WNetCancelConnectionA
fail 78 78 WNetCancelConnectionW
fail 78 78 WNetCloseEnum
fail 78 78 WNetConnectionDialog
fail 78 78 WNetConnectionDialog1A
fail 78 78 WNetConnectionDialog1W
fail 78 78 WNetDisconnectDialog
fail 78 78 WNetDisconnectDialog1A
fail 78 78 WNetDisconnectDialog1W
fail 78 78 WNetEnumResourceA
fail 78 78 WNetEnumResourceW
fail 78 78 WNetGetConnectionA
fail 78 78 WNetGetConnectionW
fail 78 78 WNetGetLastErrorA
fail 78 78 WNetGetLastErrorW
fail 78 78 WNetGetNetworkInformationA
fail 78 78 WNetGetNetworkInformationW
fail 78 78 WNetGetProviderNameA
fail 78 78 WNetGetProviderNameW
fail 78 78 WNetGetResourceInformationA
fail 78 78 WNetGetResourceInformationW
fail 78 78 WNetGetResourceParentA
fail 78 78 WNetGetResourceParentW
fail 78 78 WNetGetUniversalNameA
fail 78 78 WNetGetUniversalNameW
fail 78 78 WNetGetUserA
fail 78 78 WNetGetUserW
fail 78 78 WNetOpenEnumA
fail 78 78 WNetOpenEnumW
fail 78 78 WNetUseConnectionA
fail 78 78 WNetUseConnectionW
