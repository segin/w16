/*
 * w32c.c - W32C.EXE, a Win32 probe of Win32s's COMCTL32 (ARCHITECTURE.md
 * 12.23a): the window classes InitCommonControls registers (each name
 * asked of GetClassInfo: its style, extra bytes, cursor, background).
 * C:\W32C.LOG gets a line each; C:\W32C.END when done.
 */
#include <windows.h>
#include <commctrl.h>

static void put(const char *s)
{
    DWORD n;
    HANDLE f = CreateFileA("C:\\W32C.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, s, lstrlenA(s), &n, NULL);
    CloseHandle(f);
}

static const char *const names[] = {
    "ToolbarWindow32", "msctls_statusbar32", "msctls_trackbar32", "msctls_progress32",
    "msctls_updown32", "msctls_hotkey32", "SysHeader32", "SysListView32", "SysTreeView32",
    "SysTabControl32", "SysAnimate32", "tooltips_class32", "ComboBoxEx32", "ReBarWindow32",
    "SysDateTimePick32", "SysMonthCal32", "SysIPAddress32", "NativeFontCtl", "SysPager",
    "RichEdit", "msctls_statusbar", "msctls_trackbar", "msctls_progress", "SysHeader",
    "SysListView", "SysTreeView", "SysTabControl", "SysAnimate", "tooltips_class", "ToolbarWindow",
    "msctls_updown", "msctls_hotkey", 0
};

void w32cmain(void)
{
    WNDCLASSA wc;
    char b[160];
    int i;
    CloseHandle(CreateFileA("C:\\W32C.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    InitCommonControls();
    put("init\r\n");
    for (i = 0; names[i]; i++) {
        if (GetClassInfoA(NULL, names[i], &wc)) {
            wsprintfA(b, "%s style %08lX cls %d wnd %d cursor %d brush %08lX menu %d\r\n", names[i],
                      wc.style, wc.cbClsExtra, wc.cbWndExtra, wc.hCursor != NULL,
                      (DWORD)wc.hbrBackground, wc.lpszMenuName != NULL);
            put(b);
        } else {
            wsprintfA(b, "%s none\r\n", names[i]);
            put(b);
        }
    }
    put("W32C end\r\n");
    CloseHandle(CreateFileA("C:\\W32C.END", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    ExitProcess(0);
}
