/*
 * us50.c - probe US50: USER and GDI functions called with zero (or zeroed)
 * arguments, as Win32s's USER32 and GDI32 pass them on. Found with W32ALL
 * (tests/win32s/w32all.c): under QEMU, Microsoft's Win32s gave other
 * results on w16's tree than on Windows 3.1 for these, with the same Win32s
 * files (docs/notes/win32s-sweep-handover.md); the 16-bit functions behind
 * them are called here directly. Each result is logged as
 *   OBS name=value (DWORD results as name.hi and name.lo)
 * Run as the shell on 3.1 and with w16's USER or GDI, the logs compared
 * (boot-test case zeroargs). Calls whose result is the program's layout or
 * the machine's (handles, coordinates) log only whether they are 0.
 */
#include <windows.h>

#define TK_REF "us50ref.h"
#include "tklog.h"

extern BOOL FAR PASCAL InitApp(HINSTANCE);


static BYTE zero[256];          /* every pointer argument: zeroed */

static void d(const char *name, DWORD v)
{
    char n[48];
    int i = 0;
    while (name[i] && i < 40) {
        n[i] = name[i];
        i++;
    }
    n[i] = '.';
    n[i + 1] = 'h';
    n[i + 2] = 'i';
    n[i + 3] = 0;
    obs(n, HIWORD(v));
    n[i + 1] = 'l';
    n[i + 2] = 'o';
    obs(n, LOWORD(v));
}

static void nz(const char *name, DWORD v)
{
    obs(name, v != 0);
}

static void clear(void)
{
    int i;
    for (i = 0; i < (int)sizeof zero; i++)
        zero[i] = 0;
}

int __cdecl tmain(void)
{
    HINSTANCE hi = (HINSTANCE)init_regs[5];
    HANDLE h;
    InitApp(hi);
    out("US50 start\r\n");

    /* USER */
    clear();
    obs("IsWindowEnabled", IsWindowEnabled(0));
    obs("IsZoomed", IsZoomed(0));
    obs("IsIconic", IsIconic(0));
    obs("IsWindowVisible", IsWindowVisible(0));
    obs("ChangeClipboardChain", ChangeClipboardChain(0, 0));
    obs("DestroyCursor", DestroyCursor(0));
    obs("DestroyIcon", DestroyIcon(0));
    h = CreateCursor(0, 0, 0, 0, 0, zero, zero);
    nz("CreateCursor", (DWORD)(WORD)h);
    if (h)
        DestroyCursor(h);
    h = CreateIcon(0, 0, 0, 0, 0, zero, zero);
    nz("CreateIcon", (DWORD)(WORD)h);
    if (h)
        DestroyIcon(h);
    obs("EnumChildWindows", EnumChildWindows(0, NULL, 0));
    obs("EnumWindows", EnumWindows(NULL, 0));
    obs("EnumTaskWindows", EnumTaskWindows(GetCurrentTask(), NULL, 0));
    d("DefDlgProc", DefDlgProc(0, 0, 0, 0));
    /* what a NULL window's words read as (3.1 does not check NULL in
       IsWindowEnabled: its heap's start is read) */
    obs("GetWindowWord.inst", GetWindowWord(0, GWW_HINSTANCE));
    obs("GetWindowWord.parent", GetWindowWord(0, GWW_HWNDPARENT));
    obs("GetWindowWord.id", GetWindowWord(0, GWW_ID));
    d("GetWindowLong.style", GetWindowLong(0, GWL_STYLE));
    d("GetWindowLong.exstyle", GetWindowLong(0, GWL_EXSTYLE));
    d("GetWindowLong.wndproc", GetWindowLong(0, GWL_WNDPROC));
    d("GetWindowLong.dlg4", GetWindowLong(0, 4));
    d("GetWindowLong.dlg0", GetWindowLong(0, 0));
    obs("GetClassWord.inst", GetClassWord(0, GCW_HMODULE));
    d("GetClassLong.wndproc", GetClassLong(0, GCL_WNDPROC));
    obs("GetParent", GetParent(0));
    obs("GetWindowTask.nz", GetWindowTask(0) != 0);
    obs("IsWindow", IsWindow(0));
    obs("GetWindow.child", GetWindow(0, GW_CHILD));
    obs("EnumProps", EnumProps(0, NULL));
    obs("ExcludeUpdateRgn", ExcludeUpdateRgn(0, 0));
    h = (HANDLE)GetDCEx(0, 0, 0);
    nz("GetDCEx", (DWORD)(WORD)h);
    if (h)
        ReleaseDC(0, (HDC)h);
    obs("GrayString", GrayString(0, 0, NULL, 0, 0, 0, 0, 0, 0));
    obs("LockWindowUpdate", LockWindowUpdate(0));
    obs("UnhookWindowsHookEx", UnhookWindowsHookEx(0));
    nz("SetMessageQueue0", SetMessageQueue(0));
    clear();
    obs("DlgDirListComboBox", DlgDirListComboBox(0, (LPSTR)zero, 0, 0, 0));

    /* GDI */
    clear();
    h = CreateBitmap(0, 0, 0, 0, NULL);
    nz("CreateBitmap", (DWORD)(WORD)h);
    if (h)
        DeleteObject(h);
    h = CreateBitmapIndirect((BITMAP FAR *)zero);
    nz("CreateBitmapIndirect", (DWORD)(WORD)h);
    if (h)
        DeleteObject(h);
    h = CreateEllipticRgn(0, 0, 0, 0);
    nz("CreateEllipticRgn", (DWORD)(WORD)h);
    if (h)
        DeleteObject(h);
    h = CreateEllipticRgnIndirect((RECT FAR *)zero);
    nz("CreateEllipticRgnIndirect", (DWORD)(WORD)h);
    if (h)
        DeleteObject(h);
    h = CreateRoundRectRgn(0, 0, 0, 0, 0, 0);
    nz("CreateRoundRectRgn", (DWORD)(WORD)h);
    if (h)
        DeleteObject(h);
    h = CreatePalette((LOGPALETTE FAR *)zero);
    nz("CreatePalette", (DWORD)(WORD)h);
    if (h)
        DeleteObject(h);
    obs("AbortDoc", AbortDoc(0));
    obs("EndDoc", EndDoc(0));
    obs("EndPage", EndPage(0));
    clear();
    obs("StartDoc", StartDoc(0, (DOCINFO FAR *)zero));
    obs("SetAbortProc", SetAbortProc(0, NULL));
    clear();
    obs("GetBoundsRect", GetBoundsRect(0, (RECT FAR *)zero, 0));
    obs("SetBoundsRect", SetBoundsRect(0, (RECT FAR *)zero, 0));
    obs("GetBrushOrgEx", GetBrushOrgEx(0, (POINT FAR *)zero));
    obs("GetCurrentPositionEx", GetCurrentPositionEx(0, (POINT FAR *)zero));
    obs("GetViewportExtEx", GetViewportExtEx(0, (SIZE FAR *)zero));
    obs("GetViewportOrgEx", GetViewportOrgEx(0, (POINT FAR *)zero));
    obs("GetWindowExtEx", GetWindowExtEx(0, (SIZE FAR *)zero));
    obs("GetWindowOrgEx", GetWindowOrgEx(0, (POINT FAR *)zero));
    d("GetViewportExt", GetViewportExt(0));
    d("GetWindowOrg", GetWindowOrg(0));
    d("GetBrushOrg", GetBrushOrg(0));
    d("GetCurrentPosition", GetCurrentPosition(0));
    clear();
    d("GetGlyphOutline", GetGlyphOutline(0, 0, 0, (GLYPHMETRICS FAR *)zero, 0, NULL,
                                         (MAT2 FAR *)(zero + 64)));
    d("GetNearestColor", GetNearestColor(0, 0));
    d("GetPixel", GetPixel(0, 0, 0));
    clear();
    obs("GetRasterizerCaps", GetRasterizerCaps((RASTERIZER_STATUS FAR *)zero, 0));
    obs("GetSystemPaletteUse", GetSystemPaletteUse(0));
    obs("SetSystemPaletteUse", SetSystemPaletteUse(0, 0));
    obs("SetTextCharacterExtra", SetTextCharacterExtra(0, 0));
    d("SetTextColor", SetTextColor(0, 0));
    d("SetBkColor", SetBkColor(0, 0));
    obs("TextOut", TextOut(0, 0, 0, (LPCSTR)zero, 0));
    obs("MoveTo.lo", LOWORD(MoveTo(0, 0, 0)));
    obs("LineTo", LineTo(0, 0, 0));
    obs("Rectangle", Rectangle(0, 0, 0, 0, 0));
    obs("SetMapMode", SetMapMode(0, 0));
    obs("GetMapMode", GetMapMode(0));
    obs("SaveDC", SaveDC(0));
    obs("RestoreDC", RestoreDC(0, 0));
    out("US50 end\r\n");
    return 0;
}
