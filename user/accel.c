/*
 * accel.c - keyboard accelerators (3.1 SDK): an RT_ACCELERATOR resource is
 * a table of 5-byte entries (flags, key, command); the last entry's flags
 * have 80h set. Flags: 01h virtual key, 02h no top-level menu flash,
 * 04h Shift, 08h Ctrl, 10h Alt.
 */
#include "user.h"

/* a bad name: 0 (3.1, US27) */
HACCEL WINAPI LoadAccelerators(HINSTANCE hinst, LPCSTR name)
{
    HRSRC r = GP_BAD(name) ? 0 : FindResource(hinst, name, RT_ACCELERATOR);
    return r ? (HACCEL)LoadResource(hinst, r) : 0;
}

/* the pop-up menu that holds command cmd (under menu, at any depth) and
   its place in its parent: 0 when cmd is an item of menu itself */
static HMENU item_popup(HMENU menu, UINT cmd, int *pos)
{
    int i, n = GetMenuItemCount(menu);
    for (i = 0; i < n; i++) {
        HMENU sub = GetSubMenu(menu, i);
        if (sub) {
            HMENU in;
            int p;
            if (GetMenuState(sub, cmd, MF_BYCOMMAND) == (UINT)-1)
                continue;
            in = item_popup(sub, cmd, &p);
            if (in) {
                *pos = p;
                return in;
            }
            *pos = i;
            return sub;
        }
    }
    return 0;
}

int WINAPI TranslateAccelerator(HWND h, HACCEL ha, MSG __far *m)
{
    const BYTE __far *p;
    BOOL ctrl, shift, alt;
    UINT key;
    BOOL virt;
    int found = 0;
    if (!ha || !valid_wnd(h) || GP_BAD(m))     /* a bad MSG: 0 (3.1, US27) */
        return 0;
    switch (m->message) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        virt = TRUE;
        break;
    case WM_CHAR:
    case WM_SYSCHAR:
        virt = FALSE;
        break;
    default:
        return 0;
    }
    key = m->wParam;
    ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    alt = (m->lParam & 0x20000000L) != 0;
    p = (const BYTE __far *)LockResource((HGLOBAL)ha);
    if (!p)
        return 0;
    for (;; p += 5) {
        BYTE f = p[0];
        UINT k = *(const WORD __far *)(p + 1);
        UINT cmd = *(const WORD __far *)(p + 3);
        if (((f & 1) != 0) == virt) {
            BOOL match;
            if (virt)
                match = k == key && ((f & 4) != 0) == shift && ((f & 8) != 0) == ctrl &&
                        ((f & 0x10) != 0) == alt;
            else
                match = k == key && ((f & 0x10) != 0) == alt;
            if (match) {
                UINT wm = (m->message == WM_SYSKEYDOWN || m->message == WM_SYSCHAR) &&
                          cmd >= 0xF000 ? WM_SYSCOMMAND : WM_COMMAND;
                HMENU menu = wm == WM_SYSCOMMAND ? GetSystemMenu(h, FALSE) : GetMenu(h);
                HMENU pop = 0;
                int pos = -1;
                UINT state = menu ? GetMenuState(menu, cmd, MF_BYCOMMAND) : (UINT)-1;
                /* (3.1 SDK, TranslateAccelerator: a key of a menu item
                   sends WM_INITMENU and WM_INITMENUPOPUP first, as if the
                   menu were opened, unless the window is disabled, is an
                   icon (not a System-menu item) or the mouse is captured;
                   then no command either. A key of no item sends its WM_COMMAND, icon or not. w16 sent
                   WM_INITMENU for any key and never WM_INITMENUPOPUP:
                   USER audit, H5) */
                if (state != (UINT)-1) {
                    /* (an item grayed now is not refused yet: 3.1 lets the
                       messages enable it, as programs do for Undo and the
                       like; seen with REVERSI.EXE's Ctrl+Z, grayed when the
                       menu was last open) */
                    if (!IsWindowEnabled(h) || (wm == WM_COMMAND && IsIconic(h)) || GetCapture()) {
                        found = 1;
                        break;
                    }
                    pop = item_popup(menu, cmd, &pos);
                    send_message(h, WM_INITMENU, (WPARAM)menu, 0);
                    if (!valid_wnd(h)) {
                        found = 1;
                        break;
                    }
                    if (pop)
                        send_message(h, WM_INITMENUPOPUP, (WPARAM)pop,
                                     MAKELONG(pos, wm == WM_SYSCOMMAND));
                    if (!valid_wnd(h)) {
                        found = 1;
                        break;
                    }
                    /* (the item as WM_INITMENU and WM_INITMENUPOPUP left it) */
                    state = GetMenuState(menu, cmd, MF_BYCOMMAND);
                    if (state != (UINT)-1 && (state & (MF_GRAYED | MF_DISABLED))) {
                        found = 1;
                        break;
                    }
                }
                send_message(h, wm, cmd, MAKELONG(0, 1));
                found = 1;
                break;
            }
        }
        if (f & 0x80)
            break;
    }
    GlobalUnlock((HGLOBAL)ha);
    return found;
}
