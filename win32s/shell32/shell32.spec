# shell32.spec - w16's SHELL32.DLL for its own Win32s (tools/mkthunk32.py;
# ARCHITECTURE.md 12.23a): thunks to Windows 3.1's SHELL.DLL.
# (UNVERIFIED: which functions Win32s's SHELL32 has; W32ALL covered only
# KERNEL32, USER32 and GDI32.)

module SHELL
ShellAboutA         w SHELLABOUT w s s w
ShellExecuteA       w SHELLEXECUTE w s s s s w
FindExecutableA     w FINDEXECUTABLE s s b260
ExtractIconA        w EXTRACTICON J s w
DragAcceptFiles     t DRAGACCEPTFILES w w
DragQueryFileA      w DRAGQUERYFILE w w b@3 w
DragFinish          t DRAGFINISH w
DragQueryPoint      w DRAGQUERYPOINT w p
