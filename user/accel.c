/**
 * @file accel.c
 * @brief Keyboard accelerators (3.1 SDK).
 *
 * An RT_ACCELERATOR resource is a table of 5-byte entries: flags (a byte),
 * key and command (words); the last entry's flags have 80h set.
 */
#include "user.h"

/** An entry's flags; 02h, no flash of the top-level menu, is not used. */
#define ACF_VIRTKEY 0x01        /* a virtual key, not a character */
#define ACF_SHIFT   0x04
#define ACF_CONTROL 0x08
#define ACF_ALT     0x10
#define ACF_LAST    0x80        /* the table's last entry */
/** An entry's size, and where its key and command are. */
#define ACC_SIZE    5
#define ACC_KEY(p)  (*(const WORD __far *)((p) + 1))
#define ACC_CMD(p)  (*(const WORD __far *)((p) + 3))

/** GetMenuState's answer when the menu has no such item. */
#define NO_ITEM     ((UINT)-1)
/** The key state's bit for a key that is down, lParam's for Alt. */
#define KEY_DOWN    0x8000
#define LP_ALT      0x20000000L

/**
 * @brief USER.177.
 * @param hinst the module
 * @param name  the table's name or number
 * @return the table; 0 if there is none, or for a bad name (3.1, US27)
 */
HACCEL WINAPI LoadAccelerators(HINSTANCE hinst, LPCSTR name)
{
    HRSRC r = GP_BAD(name) ? 0 : FindResource(hinst, name, RT_ACCELERATOR);
    return r ? (HACCEL)LoadResource(hinst, r) : 0;
}

/**
 * @brief Finds the pop-up menu that holds a command.
 * @param menu the menu to look under, at any depth
 * @param cmd  the command
 * @param pos  receives the pop-up's place in its parent
 * @return the pop-up; 0 when cmd is an item of menu itself
 */
static HMENU item_popup(HMENU menu, UINT cmd, int *pos)
{
    int i, n = GetMenuItemCount(menu);
    HMENU sub, in;
    for (i = 0; i < n; i++) {
        sub = GetSubMenu(menu, i);
        if (!sub || GetMenuState(sub, cmd, MF_BYCOMMAND) == NO_ITEM)
            continue;
        in = item_popup(sub, cmd, pos);
        if (in)
            return in;
        *pos = i;
        return sub;
    }
    return 0;
}

/**
 * @brief Finds a key message's entry in a table.
 * @param ha  the table
 * @param m   the message: a virtual key's entry must have the Shift, Ctrl
 *            and Alt keys as they are, a character's only Alt
 * @param cmd receives the entry's command
 * @return FALSE if the message is no key's, or the key has no entry
 */
static BOOL find_entry(HACCEL ha, const MSG __far *m, UINT *cmd)
{
    const BYTE __far *p;
    BYTE want = 0, mask = ACF_VIRTKEY | ACF_ALT;
    UINT key = m->wParam;
    BOOL found;
    switch (m->message) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        mask |= ACF_SHIFT | ACF_CONTROL;
        want = ACF_VIRTKEY;
        if (GetKeyState(VK_SHIFT) & KEY_DOWN)
            want |= ACF_SHIFT;
        if (GetKeyState(VK_CONTROL) & KEY_DOWN)
            want |= ACF_CONTROL;
        break;
    case WM_CHAR:
    case WM_SYSCHAR:
        break;
    default:
        return FALSE;
    }
    if (m->lParam & LP_ALT)
        want |= ACF_ALT;
    p = (const BYTE __far *)LockResource((HGLOBAL)ha);
    if (!p)
        return FALSE;
    while (!(found = ACC_KEY(p) == key && (*p & mask) == want) && !(*p & ACF_LAST))
        p += ACC_SIZE;
    if (found)
        *cmd = ACC_CMD(p);
    GlobalUnlock((HGLOBAL)ha);
    return found;
}

/**
 * @brief Readies the menu for a key of one of its items: WM_INITMENU and
 *        WM_INITMENUPOPUP, as if the menu were opened (3.1 SDK,
 *        TranslateAccelerator; w16 sent WM_INITMENU for any key and never
 *        WM_INITMENUPOPUP: USER audit, H5).
 *
 * An item grayed before them is not refused yet: 3.1 lets the messages
 * enable it, as programs do for Undo and the like (seen with REVERSI.EXE's
 * Ctrl+Z, grayed when the menu was last open).
 * @param h    the window
 * @param menu its menu, or its System menu
 * @param cmd  the command
 * @param sys  TRUE for the System menu
 * @return FALSE: no command is sent. The window is disabled, is an icon (not
 *         for a System-menu item), the mouse is captured, the window has gone
 *         or the item is grayed or disabled after the messages
 */
static BOOL open_menu(HWND h, HMENU menu, UINT cmd, BOOL sys)
{
    HMENU pop;
    UINT state;
    int pos;
    if (!IsWindowEnabled(h) || (!sys && IsIconic(h)) || GetCapture())
        return FALSE;
    pop = item_popup(menu, cmd, &pos);
    send_message(h, WM_INITMENU, (WPARAM)menu, 0);
    if (!valid_wnd(h))
        return FALSE;
    if (pop) {
        send_message(h, WM_INITMENUPOPUP, (WPARAM)pop, MAKELONG(pos, sys));
        if (!valid_wnd(h))
            return FALSE;
    }
    state = GetMenuState(menu, cmd, MF_BYCOMMAND);
    return state == NO_ITEM || !(state & (MF_GRAYED | MF_DISABLED));
}

/**
 * @brief USER.178: sends the command of a key message, WM_COMMAND, or
 *        WM_SYSCOMMAND for an Alt key's command from F000h up. A key of no
 *        menu item sends it always, icon or not.
 * @param h  the window
 * @param ha the accelerator table
 * @param m  the message
 * @return 1 if the key is in the table, also when no command was sent (see
 *         open_menu); 0 if not, or for a bad MSG (3.1, US27)
 */
int WINAPI TranslateAccelerator(HWND h, HACCEL ha, MSG __far *m)
{
    UINT cmd;
    BOOL sys;
    HMENU menu;
    if (!ha || !valid_wnd(h) || GP_BAD(m) || !find_entry(ha, m, &cmd))
        return 0;
    sys = (m->message == WM_SYSKEYDOWN || m->message == WM_SYSCHAR) && cmd >= 0xF000;
    menu = sys ? GetSystemMenu(h, FALSE) : GetMenu(h);
    if (!menu || GetMenuState(menu, cmd, MF_BYCOMMAND) == NO_ITEM || open_menu(h, menu, cmd, sys))
        send_message(h, sys ? WM_SYSCOMMAND : WM_COMMAND, cmd, MAKELONG(0, 1));
    return 1;
}
