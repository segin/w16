/**
 * @file view.c
 * @brief w16 Paintbrush: View Picture (pbFull, the picture on the whole
 *        screen until a key or a click) and the cursor position window
 *        (View > Cursor Position: 3.1's small window at the screen's top
 *        right, "x , y" of the mouse in the picture; PB2).
 */
#include "pbrush.h"

static HWND posdlg;

/**
 * @brief pbFull's procedure: the picture from its top left, black beyond
 *        it; a key or a click closes it.
 */
LRESULT CALLBACK _export full_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT c;
        GetClientRect(h, &c);
        FillRect(dc, &c, GetStockObject(BLACK_BRUSH));
        BitBlt(dc, 0, 0, g_imgw, g_imgh, g_imgdc, 0, 0, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_KEYDOWN:
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
        DestroyWindow(h);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

/**
 * @brief View > View Picture.
 */
void view_picture(void)
{
    HWND h = CreateWindow("pbFull", "", WS_POPUP | WS_VISIBLE, 0, 0, GetSystemMetrics(SM_CXSCREEN),
                          GetSystemMetrics(SM_CYSCREEN), g_frame, 0, g_inst, 0);
    if (h) {
        SetFocus(h);
        SetCapture(h);
    }
}

BOOL CALLBACK _export pos_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    (void)w, (void)l;
    if (m == WM_INITDIALOG) {
        RECT r;
        GetWindowRect(d, &r);
        /* (3.1's: 516,3 on a 640-wide screen: 52 from its right edge) */
        SetWindowPos(d, 0, GetSystemMetrics(SM_CXSCREEN) - (r.right - r.left) - 52, 3, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return TRUE;
    }
    if (m == WM_CLOSE) {
        view_cursorpos_toggle();
        return TRUE;
    }
    return FALSE;
}

/**
 * @brief View > Cursor Position: its window shown or closed.
 */
void view_cursorpos_toggle(void)
{
    if (posdlg) {
        DestroyWindow(posdlg);
        posdlg = 0;
    } else {
        FARPROC p = MakeProcInstance((FARPROC)pos_proc, g_inst);
        posdlg = CreateDialog(g_inst, "CURSORPOS", g_frame, (DLGPROC)p);
        SetFocus(g_frame);
    }
    CheckMenuItem(GetMenu(g_frame), CMD_CURSORPOS, MF_BYCOMMAND | (posdlg ? MF_CHECKED : MF_UNCHECKED));
}

/**
 * @brief The mouse's place in the picture, into the cursor position window.
 */
void view_cursorpos(int x, int y)
{
    if (!posdlg)
        return;
    SetDlgItemInt(posdlg, ID_XPOS, x, TRUE);
    SetDlgItemInt(posdlg, ID_YPOS, y, TRUE);
}

/**
 * @brief Registers pbFull.
 */
BOOL view_register(HINSTANCE inst)
{
    WNDCLASS wc;
    pb_zero(&wc, sizeof wc);
    wc.lpfnWndProc = full_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(0, IDC_ARROW);
    wc.lpszClassName = "pbFull";
    return RegisterClass(&wc);
}
