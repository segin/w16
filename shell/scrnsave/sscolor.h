/**
 * @file sscolor.h
 * @brief Colours in the savers' settings: the owner-drawn lists of their
 * Setup dialogs and the "R G B" values in CONTROL.INI (Marquee, Mystify).
 */
#ifndef SSCOLOR_H
#define SSCOLOR_H

COLORREF ss_get_color(const char *key, COLORREF def);
void ss_put_color(const char *key, COLORREF c);
void ss_color_fill(HWND cb, COLORREF sel);
COLORREF ss_color_selected(HWND cb, COLORREF def);
void ss_color_draw(const DRAWITEMSTRUCT FAR *d);

void ss_zero(void FAR *p, unsigned n);

#endif
