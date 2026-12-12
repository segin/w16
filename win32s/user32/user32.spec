# user32.spec - w16's USER32.DLL for its own Win32s (tools/mkthunk32.py;
# ARCHITECTURE.md 12.23a). Which functions Win32s 1.30c has, and which of
# them are stubs (last error 78h), as W32ALL found them on Windows 3.1
# (docs/notes/win32s-sweep-handover.md); with those W32ALL does not call
# (they block or end the program). "local": written by hand (user32.c,
# msg.c, res.c).

module USER

# ---- windows ----
local57 CreateWindowExA
local57 RegisterClassA
local57 RegisterClassExA
local57 GetClassInfoA
local57 GetClassInfoExA
local GetClassLongA
local SetClassLongA
local GetWindowLongA
local SetWindowLongA
local57 UnregisterClassA
GetClassWord        w0 GETCLASSWORD w w
SetClassWord        w0 SETCLASSWORD w w w
GetWindowWord       w0 GETWINDOWWORD w w
SetWindowWord       w0 SETWINDOWWORD w w w
GetClassNameA       i GETCLASSNAME w b@2 w
ShowWindow          w SHOWWINDOW w w
UpdateWindow        t UPDATEWINDOW w
DestroyWindow       w DESTROYWINDOW w
CloseWindow         t CLOSEWINDOW w
OpenIcon            w OPENICON w
MoveWindow          tz MOVEWINDOW w w w w w w
SetWindowPos        w SETWINDOWPOS w w w w w w w
BeginDeferWindowPos w BEGINDEFERWINDOWPOS w
DeferWindowPos      w DEFERWINDOWPOS w w w w w w w w
EndDeferWindowPos   tz ENDDEFERWINDOWPOS w
local57 GetWindowPlacement
local57 SetWindowPlacement
BringWindowToTop    w BRINGWINDOWTOTOP w
ArrangeIconicWindows w ARRANGEICONICWINDOWS w
AnyPopup            w ANYPOPUP
ShowOwnedPopups     t SHOWOWNEDPOPUPS w w
GetLastActivePopup  w GETLASTACTIVEPOPUP w
IsWindow            w ISWINDOW w
IsChild             w ISCHILD w w
IsIconic            w ISICONIC w
IsZoomed            w ISZOOMED w
IsWindowEnabled     w ISWINDOWENABLED w
IsWindowVisible     w ISWINDOWVISIBLE w
local IsWindowUnicode
EnableWindow        w ENABLEWINDOW w w
GetParent           w GETPARENT w
SetParent           w SETPARENT w w
GetWindow           w GETWINDOW w w
GetTopWindow        w GETTOPWINDOW w
GetDesktopWindow    w GETDESKTOPWINDOW
FindWindowA         w FINDWINDOW s s
WindowFromPoint     w WINDOWFROMPOINT P
ChildWindowFromPoint w CHILDWINDOWFROMPOINT w P
GetActiveWindow     w GETACTIVEWINDOW
SetActiveWindow     w SETACTIVEWINDOW w
GetForegroundWindow w GETACTIVEWINDOW
local SetForegroundWindow
GetFocus            w GETFOCUS
SetFocus            w SETFOCUS w
GetCapture          w GETCAPTURE
SetCapture          w SETCAPTURE w
ReleaseCapture      t RELEASECAPTURE
local57 EnumWindows
local57 EnumChildWindows
local EnumThreadWindows
local57 GetWindowThreadProcessId
GetWindowTextA      i GETWINDOWTEXT w b@2 w
GetWindowTextLengthA i GETWINDOWTEXTLENGTH w
SetWindowTextA      t SETWINDOWTEXT w s
GetPropA            w0 GETPROP w s
SetPropA            w SETPROP w s w
RemovePropA         w REMOVEPROP w s
local57 EnumPropsA
local57 EnumPropsExA
GetClientRect       t GETCLIENTRECT w r
GetWindowRect       t GETWINDOWRECT w r
AdjustWindowRect    t ADJUSTWINDOWRECT r l w
AdjustWindowRectEx  t ADJUSTWINDOWRECTEX r l w l
ClientToScreen      t CLIENTTOSCREEN w p
ScreenToClient      t SCREENTOCLIENT w p
local57 MapWindowPoints
LockWindowUpdate    w LOCKWINDOWUPDATE w
FlashWindow         w FLASHWINDOW w w

# ---- painting ----
local57 BeginPaint
local EndPaint
GetDC               w GETDC w
GetDCEx             w GETDCEX w w l
GetWindowDC         w GETWINDOWDC w
ReleaseDC           w RELEASEDC w w
InvalidateRect      t INVALIDATERECT w R w
InvalidateRgn       t INVALIDATERGN w w w
ValidateRect        t VALIDATERECT w R
ValidateRgn         t VALIDATERGN w w
GetUpdateRect       w GETUPDATERECT w r w
GetUpdateRgn        i GETUPDATERGN w w w
ExcludeUpdateRgn    i EXCLUDEUPDATERGN w w
RedrawWindow        w REDRAWWINDOW w R w w
ScrollWindow        t SCROLLWINDOW w w w R R
ScrollWindowEx      i SCROLLWINDOWEX w w w R R w r w
ScrollDC            w SCROLLDC w w w R R w r
FillRect            t FILLRECT w R w
FrameRect           t FRAMERECT w R w
InvertRect          t INVERTRECT w R
DrawFocusRect       t DRAWFOCUSRECT w R
DrawIcon            w DRAWICON w w w w
local DrawIconEx
local DrawEdge
local DrawFrameControl
local57 DrawTextA
local57 GrayStringA
TabbedTextOutA      l TABBEDTEXTOUT w w w b@4 w w A@5 w
GetTabbedTextExtentA l GETTABBEDTEXTEXTENT w b@2 w w A@3

# ---- messages ----
local GetMessageA
local PeekMessageA
local57 TranslateMessage
local DispatchMessageA
local SendMessageA
local PostMessageA
local PostThreadMessageA
local SendDlgItemMessageA
local57 CallWindowProcA
local DefWindowProcA
local57 DefDlgProcA
local57 DefFrameProcA
local57 DefMDIChildProcA
local57 CallMsgFilterA
local PostQuitMessage
WaitMessage         t WAITMESSAGE
ReplyMessage        t REPLYMESSAGE l
InSendMessage       w INSENDMESSAGE
GetInputState       w GETINPUTSTATE
GetMessageExtraInfo l GETMESSAGEEXTRAINFO
GetMessagePos       l GETMESSAGEPOS
GetMessageTime      l GETMESSAGETIME
GetQueueStatus      l GETQUEUESTATUS w
SetMessageQueue     w SETMESSAGEQUEUE w
RegisterWindowMessageA w REGISTERWINDOWMESSAGE s
local57 IsDialogMessageA
local57 TranslateAcceleratorA
local57 TranslateMDISysAccel
local SetTimer
local57 KillTimer
local SetWindowsHookExA
local SetWindowsHookA
local57 UnhookWindowsHookEx
local57 UnhookWindowsHook
local CallNextHookEx

# ---- dialogs ----
local DialogBoxParamA
local DialogBoxIndirectParamA
local57 CreateDialogParamA
local CreateDialogIndirectParamA
EndDialog           t ENDDIALOG w w
GetDlgItem          w GETDLGITEM w w
GetDlgCtrlID        i GETDLGCTRLID w
local57 GetDlgItemInt
SetDlgItemInt       t SETDLGITEMINT w w w w
GetDlgItemTextA     i GETDLGITEMTEXT w w b@3 w
SetDlgItemTextA     t SETDLGITEMTEXT w w s
CheckDlgButton      t CHECKDLGBUTTON w w w
CheckRadioButton    t CHECKRADIOBUTTON w w w w
IsDlgButtonChecked  w ISDLGBUTTONCHECKED w w
GetNextDlgGroupItem w GETNEXTDLGGROUPITEM w w w
GetNextDlgTabItem   w GETNEXTDLGTABITEM w w w
GetDialogBaseUnits  l GETDIALOGBASEUNITS
MapDialogRect       t MAPDIALOGRECT w r
DlgDirListA         i DLGDIRLIST w s w w w
DlgDirListComboBoxA i DLGDIRLISTCOMBOBOX w s w w w
DlgDirSelectExA     w DLGDIRSELECTEX w b@2 w w
DlgDirSelectComboBoxExA w DLGDIRSELECTCOMBOBOXEX w b@2 w w
local MessageBoxA
local MessageBoxExA

# ---- menus ----
CreateMenu          w CREATEMENU
CreatePopupMenu     w CREATEPOPUPMENU
DestroyMenu         w DESTROYMENU w
GetMenu             w GETMENU w
SetMenu             w SETMENU w w
GetSubMenu          w GETSUBMENU w w
GetSystemMenu       w GETSYSTEMMENU w w
DrawMenuBar         tz DRAWMENUBAR w
local57 AppendMenuA
local57 InsertMenuA
local57 ModifyMenuA
local57 ChangeMenuA
DeleteMenu          w DELETEMENU w w w
RemoveMenu          w REMOVEMENU w w w
CheckMenuItem       i CHECKMENUITEM w w w
EnableMenuItem      i ENABLEMENUITEM w w w
HiliteMenuItem      w HILITEMENUITEM w w w w
GetMenuItemCount    i GETMENUITEMCOUNT w
GetMenuItemID       i GETMENUITEMID w w
GetMenuState        i GETMENUSTATE w w w
GetMenuStringA      i GETMENUSTRING w w b@3 w w
GetMenuCheckMarkDimensions l GETMENUCHECKMARKDIMENSIONS
SetMenuItemBitmaps  w SETMENUITEMBITMAPS w w w w w
IsMenu              w ISMENU w
TrackPopupMenu      w TRACKPOPUPMENU w w w w w w R
EndMenu             t ENDMENU

# ---- resources ----
local57 LoadAcceleratorsA
local CopyAcceleratorTableA
local57 LoadBitmapA
local57 LoadCursorA
local57 LoadIconA
local57 LoadImageA
local57 LoadMenuA
local LoadMenuIndirectA
local LoadStringA
local57 CopyImage
local57 CopyIcon
local57 CreateIcon
local57 CreateIconIndirect
local GetIconInfo
local57 CreateCursor
DestroyIcon         w DESTROYICON w
DestroyCursor       w DESTROYCURSOR w

# ---- carets, cursor, keyboard ----
CreateCaret         t CREATECARET w w w w
DestroyCaret        t DESTROYCARET
HideCaret           t HIDECARET w
ShowCaret           t SHOWCARET w
SetCaretPos         t SETCARETPOS w w
GetCaretPos         t GETCARETPOS p
GetCaretBlinkTime   w GETCARETBLINKTIME
SetCaretBlinkTime   t SETCARETBLINKTIME w
GetCursor           w GETCURSOR
SetCursor           w SETCURSOR w
ShowCursor          i SHOWCURSOR w
GetCursorPos        t GETCURSORPOS p
SetCursorPos        t SETCURSORPOS w w
ClipCursor          t CLIPCURSOR R
GetClipCursor       t GETCLIPCURSOR r
SwapMouseButton     w SWAPMOUSEBUTTON w
GetDoubleClickTime  w GETDOUBLECLICKTIME
SetDoubleClickTime  t SETDOUBLECLICKTIME w
GetKeyState         i GETKEYSTATE w
GetAsyncKeyState    i GETASYNCKEYSTATE w
GetKeyboardState    t GETKEYBOARDSTATE b256
SetKeyboardState    t SETKEYBOARDSTATE b256
GetKeyboardType     i KEYBOARD.GETKEYBOARDTYPE w
GetKBCodePage       w KEYBOARD.GETKBCODEPAGE
GetKeyNameTextA     i KEYBOARD.GETKEYNAMETEXT l b@2 w
MapVirtualKeyA      w KEYBOARD.MAPVIRTUALKEY w w
VkKeyScanA          w0 KEYBOARD.VKKEYSCAN w
OemKeyScan          l0 KEYBOARD.OEMKEYSCAN w
local57 ToAscii

# ---- scroll bars ----
local GetScrollPos
local SetScrollPos
local GetScrollRange
SetScrollRange      t SETSCROLLRANGE w w w w w
ShowScrollBar       t SHOWSCROLLBAR w w w
EnableScrollBar     w ENABLESCROLLBAR w w w
local GetScrollInfo
local SetScrollInfo

# ---- clipboard ----
OpenClipboard       w OPENCLIPBOARD w
CloseClipboard      w CLOSECLIPBOARD
EmptyClipboard      w EMPTYCLIPBOARD
local57 GetClipboardData
local57 SetClipboardData
CountClipboardFormats i COUNTCLIPBOARDFORMATS
EnumClipboardFormats w ENUMCLIPBOARDFORMATS w
IsClipboardFormatAvailable w ISCLIPBOARDFORMATAVAILABLE w
RegisterClipboardFormatA w REGISTERCLIPBOARDFORMAT s
GetClipboardFormatNameA i GETCLIPBOARDFORMATNAME w b@2 w
GetClipboardOwner   w GETCLIPBOARDOWNER
GetClipboardViewer  w GETCLIPBOARDVIEWER
SetClipboardViewer  w SETCLIPBOARDVIEWER w
ChangeClipboardChain w CHANGECLIPBOARDCHAIN w w
GetOpenClipboardWindow w GETOPENCLIPBOARDWINDOW
local57 GetPriorityClipboardFormat

# ---- system ----
GetSystemMetrics    i GETSYSTEMMETRICS w
GetSysColor         l GETSYSCOLOR w
local GetSysColorBrush
local SetSysColors
local SystemParametersInfoA
MessageBeep         t MESSAGEBEEP w
local ExitWindowsEx
local WinHelpA

# ---- rectangles ----
local CopyRect
local EqualRect
local InflateRect
local IntersectRect
local IsRectEmpty
local OffsetRect
local PtInRect
local SetRect
local SetRectEmpty
local SubtractRect
local UnionRect

# ---- characters and strings ----
local CharLowerA
local CharUpperA
local CharLowerBuffA
local CharUpperBuffA
local CharLowerW
local CharUpperW
local CharLowerBuffW
local CharUpperBuffW
local CharNextA
local CharPrevA
local CharToOemA
local OemToCharA
local CharToOemBuffA
local OemToCharBuffA
IsCharAlphaA        w0 ISCHARALPHA w
IsCharAlphaNumericA w0 ISCHARALPHANUMERIC w
IsCharLowerA        w0 ISCHARLOWER w
IsCharUpperA        w0 ISCHARUPPER w
local IsCharAlphaW
local IsCharAlphaNumericW
local wvsprintfA

# ---- DDE (DDEML) ----
local DdeInitializeA
local DdeUninitialize
local DdeConnect
local DdeConnectList
local DdeDisconnect
local DdeDisconnectList
local DdeQueryNextServer
local DdeQueryConvInfo
local DdeReconnect
local DdeSetUserHandle
local DdeEnableCallback
local DdeNameService
local DdeClientTransaction
local DdeAbandonTransaction
local DdePostAdvise
local DdeCreateDataHandle
local DdeAddData
local DdeGetData
local DdeAccessData
local DdeUnaccessData
local DdeFreeDataHandle
local DdeGetLastError
local DdeCreateStringHandleA
local DdeQueryStringA
local DdeFreeStringHandle
local DdeKeepStringHandle
local DdeCmpStringHandles
local57 PackDDElParam
local UnpackDDElParam
local FreeDDElParam
local57 ReuseDDElParam

# ---- Win32s's own stubs (last error 78h) ----
stub ActivateKeyboardLayout
stub AppendMenuW
stub AttachThreadInput
stub BroadcastSystemMessage
stub CallMsgFilterW
stub CallWindowProcW
stub CascadeChildWindows
stub CascadeWindows
stub ChangeMenuW
stub CharNextExA
stub CharNextW
stub CharPrevExA
stub CharPrevW
stub CharToOemBuffW
stub CharToOemW
stub CheckMenuRadioItem
stub ChildWindowFromPointEx
stub CloseDesktop
stub CloseWindowStation
stub CopyAcceleratorTableW
stub CreateAcceleratorTableA
stub CreateAcceleratorTableW
stub CreateDesktopA
stub CreateDesktopW
stub CreateDialogIndirectParamW
stub CreateDialogParamW
stub CreateIconFromResource
stub CreateIconFromResourceEx
stub CreateMDIWindowA
stub CreateMDIWindowW
stub CreateWindowExW
stub CreateWindowStationA
stub CreateWindowStationW
stub DdeCreateStringHandleW
stub DdeImpersonateClient
stub DdeInitializeW
stub DdeQueryStringW
stub DdeSetQualityOfService
stub DefDlgProcW
stub DefFrameProcW
stub DefMDIChildProcW
stub DefWindowProcW
stub DestroyAcceleratorTable
stub DispatchMessageW
stub DlgDirListComboBoxW
stub DlgDirListW
stub DlgDirSelectComboBoxExW
stub DlgDirSelectExW
stub DragDetect
stub DragObject
stub DrawAnimatedRects
stub DrawCaption
stub DrawStateA
stub DrawStateW
stub DrawTextExA
stub DrawTextExW
stub DrawTextW
stub EnumDesktopWindows
stub EnumDesktopsA
stub EnumDesktopsW
stub EnumDisplayDevicesA
stub EnumDisplayDevicesW
stub EnumDisplaySettingsA
stub EnumDisplaySettingsW
stub EnumPropsExW
stub EnumPropsW
stub EnumWindowStationsA
stub EnumWindowStationsW
stub FindWindowExA
stub FindWindowExW
stub FindWindowW
stub GetClassInfoExW
stub GetClassInfoW
stub GetClassLongW
stub GetClassNameW
stub GetClipboardFormatNameW
stub GetCursorInfo
stub GetDlgItemTextW
stub GetKeyNameTextW
stub GetKeyboardLayout
stub GetKeyboardLayoutList
stub GetKeyboardLayoutNameA
stub GetKeyboardLayoutNameW
stub GetMenuContextHelpId
stub GetMenuDefaultItem
stub GetMenuItemInfoA
stub GetMenuItemInfoW
stub GetMenuItemRect
stub GetMenuStringW
stub GetProcessWindowStation
stub GetPropW
stub GetShellWindow
stub GetTabbedTextExtentW
stub GetThreadDesktop
stub GetUserObjectInformationA
stub GetUserObjectInformationW
stub GetUserObjectSecurity
stub GetWindowContextHelpId
stub GetWindowLongW
stub GetWindowRgn
stub GetWindowTextLengthW
stub GetWindowTextW
stub GrayStringW
stub ImpersonateDdeClientWindow
stub InsertMenuItemA
stub InsertMenuItemW
stub InsertMenuW
stub InternalGetWindowText
stub IsCharLowerW
stub IsCharUpperW
stub IsDialogMessageW
stub LoadAcceleratorsW
stub LoadBitmapW
stub LoadCursorFromFileA
stub LoadCursorFromFileW
stub LoadCursorW
stub LoadIconW
stub LoadImageW
stub LoadKeyboardLayoutA
stub LoadKeyboardLayoutW
stub LoadMenuIndirectW
stub LoadMenuW
stub LoadStringW
stub LookupIconIdFromDirectory
stub LookupIconIdFromDirectoryEx
stub MapVirtualKeyExA
stub MapVirtualKeyExW
stub MapVirtualKeyW
stub MenuItemFromPoint
stub ModifyMenuW
stub OemToCharBuffW
stub OemToCharW
stub OpenDesktopA
stub OpenDesktopW
stub OpenInputDesktop
stub OpenWindowStationA
stub OpenWindowStationW
stub PaintDesktop
stub PeekMessageW
stub PostMessageW
stub PostThreadMessageW
stub RegisterClassExW
stub RegisterClassW
stub RegisterClipboardFormatW
stub RegisterHotKey
stub RegisterWindowMessageW
stub RemovePropW
stub SendDlgItemMessageW
stub SendMessageCallbackA
stub SendMessageCallbackW
stub SendMessageTimeoutA
stub SendMessageTimeoutW
stub SendMessageW
stub SendNotifyMessageA
stub SendNotifyMessageW
stub SetClassLongW
stub SetDebugErrorLevel
stub SetDlgItemTextW
stub SetMenuContextHelpId
stub SetMenuDefaultItem
stub SetMenuItemInfoA
stub SetMenuItemInfoW
stub SetMessageExtraInfo
stub SetProcessWindowStation
stub SetPropW
stub SetSystemCursor
stub SetUserObjectInformationA
stub SetUserObjectInformationW
stub SetUserObjectSecurity
stub SetWindowContextHelpId
stub SetWindowLongW
stub SetWindowRgn
stub SetWindowTextW
stub ShowWindowAsync
stub SwitchDesktop
stub SwitchToThisWindow
stub TabbedTextOutW
stub TileChildWindows
stub TileWindows
stub ToAsciiEx
stub ToUnicode
stub ToUnicodeEx
stub TrackPopupMenuEx
stub TranslateAcceleratorW
stub UnloadKeyboardLayout
stub UnregisterClassW
stub UnregisterHotKey
stub VkKeyScanExA
stub VkKeyScanExW
stub VkKeyScanW
stub WinHelpW
stub WindowFromDC
stub keybd_event
stub mouse_event
stub wvsprintfW

# held back from W32ALL by its skip list, then swept alone (W32ALL_ONLY) on
# 3.1: Win32s's stubs
stub ChangeDisplaySettingsA
stub ChangeDisplaySettingsW
stub DialogBoxIndirectParamW
stub DialogBoxParamW
stub EndTask
stub GetMessageW
stub MessageBoxExW
stub MessageBoxIndirectA
stub MessageBoxIndirectW
stub MessageBoxW
stub MsgWaitForMultipleObjects
stub SetLastErrorEx
stub SetThreadDesktop
stub SetWindowsHookExW
stub SetWindowsHookW
stub SystemParametersInfoW
stub WaitForInputIdle
