/**
 * @file sscolor.c
 * @brief Colours in the savers' settings (sscolor.h).
 *
 * As Windows 3.1's Marquee and Mystify show them (screenshots, their
 * CONTROL.INI): a drop-down list of the default palette's colours, each
 * entry filled with its colour; the selected one with a black frame and a
 * white one inside it; a disabled list gray. The values are kept as
 * "R G B" in decimal.
 */
#include "scrnsave.h"
#include "sscolor.h"

/**
 * @brief Reads a colour of the saver's section.
 * @param key the key
 * @param def the colour when it is not there, or not three numbers
 * @return the colour
 */
COLORREF ss_get_color(const char *key, COLORREF def)
{
    char t[40], *p = t;
    int v[3], i;
    GetPrivateProfileString(szAppName, key, "", t, sizeof t, szIniFile);
    for (i = 0; i < 3; i++) {
        while (*p == ' ')
            p++;
        if (*p < '0' || *p > '9')
            return def;
        for (v[i] = 0; *p >= '0' && *p <= '9'; p++)
            if (v[i] < 1000)
                v[i] = v[i] * 10 + (*p - '0');
        if (v[i] > 255)
            v[i] = 255;
    }
    return RGB(v[0], v[1], v[2]);
}

/** @brief Writes a colour into the saver's section. */
void ss_put_color(const char *key, COLORREF c)
{
    char t[16];
    wsprintf(t, "%d %d %d", GetRValue(c), GetGValue(c), GetBValue(c));
    WritePrivateProfileString(szAppName, key, t, szIniFile);
}

/**
 * @brief Fills a colour list with the default palette's colours.
 * @param cb  the combo box (owner-drawn, without strings: the item's data
 *            is the colour)
 * @param sel the colour to select; one the palette lacks is added
 */
void ss_color_fill(HWND cb, COLORREF sel)
{
    PALETTEENTRY e[20];
    int n = GetPaletteEntries(GetStockObject(DEFAULT_PALETTE), 0, 20, e), i, at = -1;
    SendMessage(cb, CB_RESETCONTENT, 0, 0);
    for (i = 0; i < n; i++) {
        COLORREF c = RGB(e[i].peRed, e[i].peGreen, e[i].peBlue);
        SendMessage(cb, CB_ADDSTRING, 0, c);
        if (c == sel)
            at = i;
    }
    if (at < 0)
        at = (int)SendMessage(cb, CB_ADDSTRING, 0, sel);
    SendMessage(cb, CB_SETCURSEL, at, 0);
}

/** @brief The colour selected in a list, or def with none. */
COLORREF ss_color_selected(HWND cb, COLORREF def)
{
    int i = (int)SendMessage(cb, CB_GETCURSEL, 0, 0);
    return i < 0 ? def : (COLORREF)SendMessage(cb, CB_GETITEMDATA, i, 0);
}

/** @brief Draws an entry of a colour list (WM_DRAWITEM). */
void ss_color_draw(const DRAWITEMSTRUCT FAR *d)
{
    RECT r = d->rcItem;
    HBRUSH b;
    if (d->itemID == (UINT)-1)
        return;
    if (d->itemState & ODS_DISABLED) {
        FillRect(d->hDC, &r, GetStockObject(GRAY_BRUSH));
        return;
    }
    if (d->itemState & ODS_SELECTED) {
        FrameRect(d->hDC, &r, GetStockObject(BLACK_BRUSH));
        InflateRect(&r, -1, -1);
        FrameRect(d->hDC, &r, GetStockObject(WHITE_BRUSH));
        InflateRect(&r, -1, -1);
    }
    b = CreateSolidBrush(d->itemData);
    FillRect(d->hDC, &r, b);
    DeleteObject(b);
}

/** @brief Clears n bytes. */
void ss_zero(void FAR *p, unsigned n)
{
    char FAR *b = p;
    while (n--)
        *b++ = 0;
}
