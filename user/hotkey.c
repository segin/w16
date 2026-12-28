/**
 * @file hotkey.c
 * @brief Window hot keys: WM_SETHOTKEY, WM_GETHOTKEY, and WM_SYSCOMMAND
 *        SC_HOTKEY that a key press posts.
 *
 * A key given to a top-level window (low byte the virtual key, high byte
 * HOTKEYF_: 1 Shift, 2 Ctrl, 4 Alt, 8 extended key) brings that window up
 * from any program. DefWindowProc takes the two messages; input.c looks
 * each key-down up before anything else sees it (no hook, no filter, no
 * window gets it) and posts SC_HOTKEY with the window to the active one,
 * whose DefWindowProc switches. Observed on Windows 3.1 with probe US60
 * (tests/apps/us60.c, boot-test case userhotkey; ARCHITECTURE.md 10.8).
 *
 * The table is a block of the object heap (uheap.c), in the order the
 * windows were given their keys; the last entry takes a removed one's
 * place, as on 3.1, where the first of two windows with one key wins.
 */
#include "user.h"

/** A key's high byte: HOTKEYF_. */
#define HKF_SHIFT   0x0100
#define HKF_CTRL    0x0200
#define HKF_ALT     0x0400

extern HWND hwndErrorBox;       /* msgbox.c: SysErrorBox's */

/** A window and its key. */
typedef struct HOTKEY {
    HWND hwnd;
    WORD key;
} HOTKEY;

static WORD table;              /* the block, 0 while there are none */
static WORD nkeys;

/** The table; good until the next allocation in the object heap. */
#define HOTKEYS ((HOTKEY __far *)UH_PTR(&uhObj, table))

/** @brief The window's entry in the table, nkeys for none. */
static WORD entry_of(HWND h)
{
    const HOTKEY __far *e = HOTKEYS;
    WORD i;
    for (i = 0; i < nkeys && e[i].hwnd != h; i++)
        ;
    return i;
}

/**
 * @brief The window a key belongs to: the first visible one that has it.
 *        (3.1 looks at the first entry with the key alone: when that
 *        window is hidden, the key is nobody's, though a later window has
 *        it too. Here the later one gets it: ARCHITECTURE.md 10.8.)
 * @param key the key, all 16 bits compared
 * @return the window, 0 for none
 */
static HWND hotkey_window(WORD key)
{
    const HOTKEY __far *e = HOTKEYS;
    PWND w;
    WORD i;
    for (i = 0; i < nkeys; i++, e++)
        if (e->key == key && (w = valid_wnd(e->hwnd)) != 0 && (w->style & WS_VISIBLE))
            return e->hwnd;
    return 0;
}

/** @brief Takes entry i out: the last one takes its place. */
static void drop_entry(WORD i)
{
    HOTKEYS[i] = HOTKEYS[--nkeys];
    if (!nkeys) {
        uh_free(&uhObj, table);
        table = 0;
    }
}

/**
 * @brief WM_SETHOTKEY: gives a window its key, or takes it away.
 * @param h the window
 * @param key the key; 0: none
 * @return 0FFFFh for Esc, Space and Tab, 0 for a child window or with no
 *         room, 2 when a visible window before it has the key (both keep
 *         it), else 1 (also when there was no key to take away)
 */
WORD hotkey_set(HWND h, WORD key)
{
    PWND w = valid_wnd(h);
    BYTE vk = (BYTE)key;
    HWND other;
    WORD i, t;
    if (vk == VK_ESCAPE || vk == VK_SPACE || vk == VK_TAB)
        return 0xFFFF;
    if (!w || (w->style & WS_CHILD))
        return 0;
    i = entry_of(h);
    if (!key) {
        if (i < nkeys)
            drop_entry(i);
        return 1;
    }
    other = hotkey_window(key);
    if (i == nkeys) {
        t = uh_realloc(&uhObj, table, (nkeys + 1) * sizeof(HOTKEY));
        if (!t)
            return 0;
        table = t;
        HOTKEYS[nkeys++].hwnd = h;
    }
    HOTKEYS[i].key = key;
    return other && other != h ? 2 : 1;
}

/**
 * @brief WM_GETHOTKEY.
 * @param h the window
 * @return its key as it was set, 0 for none
 */
WORD hotkey_get(HWND h)
{
    WORD i = entry_of(h);
    return i < nkeys ? HOTKEYS[i].key : 0;
}

/**
 * @brief A key-down at the system queue's head: whose hot key it is. None
 *        while a system-modal window or SysErrorBox's box is up, and
 *        Print Screen is never one.
 * @param vk the virtual key
 * @param ks GetKeyState's array, as of the last key taken (this key not
 *        in it yet)
 * @return the window, 0: an ordinary key
 */
HWND hotkey_pressed(BYTE vk, const BYTE __far *ks)
{
    WORD key = vk;
    if (!nkeys || vk == VK_SNAPSHOT || GetSysModalWindow() ||
        (hwndErrorBox && valid_wnd(hwndErrorBox)))
        return 0;
    if (ks[VK_SHIFT] & 0x80)
        key |= HKF_SHIFT;
    if (ks[VK_CONTROL] & 0x80)
        key |= HKF_CTRL;
    if (ks[VK_MENU] & 0x80)
        key |= HKF_ALT;
    return hotkey_window(key);
}
