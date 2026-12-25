/**
 * @file keys.c
 * @brief w16 Recorder: the names of keys. The names and their order in the
 * Shortcut Key list are Windows 3.1's (observed).
 */
#include "recorder.h"

static const struct { const char *name; BYTE key; } names[] = {
    { "Backspace", VK_BACK }, { "Caps Lock", VK_CAPITAL }, { "Delete", VK_DELETE }, { "Down", VK_DOWN }, { "End", VK_END },
    { "Enter", VK_RETURN }, { "Esc", VK_ESCAPE }, { "Home", VK_HOME }, { "Insert", VK_INSERT }, { "Left", VK_LEFT },
    { "Num Lock", VK_NUMLOCK }, { "Page Down", VK_NEXT }, { "Page Up", VK_PRIOR }, { "Right", VK_RIGHT },
    { "Scroll Lock", VK_SCROLL }, { "Space", VK_SPACE }, { "Tab", VK_TAB }, { "Up", VK_UP },
    { "F1", VK_F1 }, { "F2", VK_F2 }, { "F3", VK_F3 }, { "F4", VK_F4 }, { "F5", VK_F5 }, { "F6", VK_F6 }, { "F7", VK_F7 }, { "F8", VK_F8 },
    { "F9", VK_F9 }, { "F10", VK_F10 }, { "F11", VK_F11 }, { "F12", VK_F12 }, { "F13", VK_F13 }, { "F14", VK_F14 }, { "F15", VK_F15 }, { "F16", VK_F16 },
    /* not for the list */
    { "Alt", VK_MENU }, { "Break", VK_CANCEL }, { "Comma", 0xBC }, { "Ctrl", VK_CONTROL }, { "Shift", VK_SHIFT }
};
#define NLISTED 34
#define NNAMES  (sizeof names / sizeof names[0])

LPCSTR key_nth(int n) { return n < NLISTED ? (LPCSTR)names[n].name : (LPCSTR)NULL; }

void key_name(BYTE key, LPSTR to)
{
    int i;
    for (i = 0; i < NNAMES; i++)
        if (names[i].key == key) {
            lstrcpy(to, names[i].name);
            return;
        }
    if (key >= '0' && key <= '9' || key >= 'A' && key <= 'Z') {
        to[0] = (char)(key >= 'A' ? key + 32 : key);
        to[1] = 0;
    } else {
        UINT c = MapVirtualKey(key, 2) & 0xFF;
        if (c > ' ') { to[0] = (char)c; to[1] = 0; }
        else wsprintf(to, "%02X", key);
    }
}
BYTE key_find(LPCSTR s)
{
    int i;
    char c = s[0];
    if (c && !s[1]) {
        if (c >= 'a' && c <= 'z') c -= 32;
        return (BYTE)(c >= '0' && c <= '9' || c >= 'A' && c <= 'Z' ? c : 0);
    }
    for (i = 0; i < NLISTED; i++)
        if (!lstrcmpi(s, names[i].name))
            return names[i].key;
    return 0;
}
void key_text(BYTE key, WORD flags, LPSTR to)
{
    to[0] = 0;
    if (!key)
        return;
    if (flags & MF_CTRL_) lstrcat(to, "ctrl+");
    if (flags & MF_SHIFT_) lstrcat(to, "shift+");
    if (flags & MF_ALT_) lstrcat(to, "alt+");
    key_name(key, to + lstrlen(to));
    if (to[lstrlen(to) - 1] >= 'a' && key >= 'A' && key <= 'Z')
        to[lstrlen(to) - 1] -= 32;
}
