/*
 * hotkey.c - w16's COMCTL32: the hotkey control (msctls_hotkey32), 24
 * extra window bytes (W32C on 3.1), no class cursor or brush. As 3.1's
 * Win32s shows it (W32CC): the window colour, the combination as
 * "Ctrl + A" (modifiers Ctrl, Shift, Alt, each followed by " + ", then the
 * key's name) in its font, the System font unless WM_SETFONT gave one,
 * a pixel in and down; "None" for none. HKM_GETHOTKEY answers
 * MAKEWORD(key, modifiers) (W32CC: 241h for Ctrl+A).
 */
#include "cci.h"

typedef struct {
    WORD vk, mods;
    WORD rules, rulemods;
    HFONT font;
} HK;

static void hk_text(HK *p, char *b)
{
    int n = 0;
    if (!p->vk && !p->mods) {
        lstrcpyA(b, "None");
        return;
    }
    b[0] = 0;
    if (p->mods & HOTKEYF_CONTROL)
        lstrcatA(b, "Ctrl + ");
    if (p->mods & HOTKEYF_SHIFT)
        lstrcatA(b, "Shift + ");
    if (p->mods & HOTKEYF_ALT)
        lstrcatA(b, "Alt + ");
    n = lstrlenA(b);
    if (p->vk) {
        UINT sc = MapVirtualKeyA(p->vk, 0);
        long lp = (long)sc << 16;
        if (p->mods & HOTKEYF_EXT)
            lp |= 1L << 24;
        if (!GetKeyNameTextA(lp, b + n, 40))
            wsprintfA(b + n, "%c", p->vk);
    }
}

static void hk_paint(HWND h, HK *p)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT c;
    char b[64];
    HFONT o = (HFONT)SelectObject(dc, p->font ? p->font : GetStockObject(SYSTEM_FONT));
    GetClientRect(h, &c);
    cc_fill(dc, &c, COLOR_WINDOW);
    hk_text(p, b);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    TextOutA(dc, 1, 1, b, lstrlenA(b));
    SelectObject(dc, o);
    EndPaint(h, &ps);
}

static WORD current_mods(void)
{
    WORD m = 0;
    if (GetKeyState(VK_CONTROL) < 0)
        m |= HOTKEYF_CONTROL;
    if (GetKeyState(VK_SHIFT) < 0)
        m |= HOTKEYF_SHIFT;
    if (GetKeyState(VK_MENU) < 0)
        m |= HOTKEYF_ALT;
    return m;
}

LRESULT CALLBACK hotkey_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    HK *p = CC_DATA(h, HK);
    switch (m) {
    case WM_NCCREATE:
        p = (HK *)cc_alloc(sizeof *p);
        if (!p)
            return FALSE;
        CC_SETDATA(h, p);
        break;
    case WM_NCDESTROY:
        cc_free(p);
        CC_SETDATA(h, 0);
        break;
    case WM_PAINT:
        hk_paint(h, p);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_GETDLGCODE:
        return DLGC_WANTCHARS | DLGC_WANTARROWS;
    case WM_SETFONT:
        p->font = (HFONT)w;
        if (LOWORD(l))
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)p->font;
    case WM_SETFOCUS:
        CreateCaret(h, NULL, 1, 14);
        ShowCaret(h);
        return 0;
    case WM_KILLFOCUS:
        DestroyCaret();
        return 0;
    case WM_LBUTTONDOWN:
        SetFocus(h);
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (w == VK_CONTROL || w == VK_SHIFT || w == VK_MENU) {
            p->vk = 0;
            p->mods = current_mods();
        } else if ((w == VK_BACK || w == VK_DELETE) && !current_mods()) {
            p->vk = 0;
            p->mods = 0;
        } else {
            p->vk = (WORD)w;
            p->mods = current_mods() | ((l & (1L << 24)) ? HOTKEYF_EXT : 0);
        }
        InvalidateRect(h, NULL, FALSE);
        cc_command(h, EN_CHANGE);
        return 0;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (!p->vk) {
            p->mods = current_mods();
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_CHAR:
    case WM_SYSCHAR:
        return 0;
    case HKM_SETHOTKEY:
        p->vk = LOBYTE(w);
        p->mods = HIBYTE(w);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case HKM_GETHOTKEY:
        return MAKEWORD(p->vk, p->mods);
    case HKM_SETRULES:
        p->rules = (WORD)w;
        p->rulemods = LOWORD(l);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
