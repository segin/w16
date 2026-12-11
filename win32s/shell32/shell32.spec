# shell32.spec - w16's SHELL32.DLL for its own Win32s (tools/mkthunk32.py;
# ARCHITECTURE.md 12.23a): thunks to Windows 3.1's SHELL.DLL.
# (UNVERIFIED: which functions Win32s's SHELL32 has; W32ALL covered only
# KERNEL32, USER32 and GDI32.)

module SHELL
ShellAboutA         w SHELLABOUT w s s w
ShellExecuteA       w SHELLEXECUTE w s s s s w
FindExecutableA     wz FINDEXECUTABLE s s b260
ExtractIconA        w EXTRACTICON J s w
DragAcceptFiles     t DRAGACCEPTFILES w w
DragQueryFileA      w DRAGQUERYFILE w w b@3 w
DragFinish          t DRAGFINISH w
DragQueryPoint      w DRAGQUERYPOINT w p

# ---- Win32s's own stubs (last error 78h; W32ALL with W32ALL_LIBS on 3.1) ----
stub CommandLineToArgvW
stub DoEnvironmentSubstA
stub DoEnvironmentSubstW
stub DragQueryFileW
stub DuplicateIcon
stub ExtractAssociatedIconA
stub ExtractAssociatedIconExA
stub ExtractAssociatedIconExW
stub ExtractAssociatedIconW
stub ExtractIconExA
stub ExtractIconExW
stub ExtractIconW
stub FindExecutableW
stub SHAddToRecentDocs
stub SHAppBarMessage
stub SHBrowseForFolderA
stub SHBrowseForFolderW
stub SHChangeNotify
stub SHFileOperationA
stub SHFileOperationW
stub SHFormatDrive
stub SHFreeNameMappings
stub SHGetDesktopFolder
stub SHGetFileInfoA
stub SHGetFileInfoW
stub SHGetInstanceExplorer
stub SHGetMalloc
stub SHGetPathFromIDListA
stub SHGetPathFromIDListW
stub SHGetSpecialFolderLocation
stub SHLoadInProc
stub SHObjectProperties
stub ShellExecuteExA
stub ShellExecuteExW
stub ShellExecuteW
stub Shell_NotifyIconA
stub Shell_NotifyIconW
