/**
 * @file ssmyst.c
 * @brief SSMYST.SCR, the Mystify screen saver, on w16's screen saver
 * library (scrnsave.c).
 *
 * Observed on Windows 3.1's (screenshots, SNAP.EXE dumps, the CONTROL.INI
 * it writes; tests/scripts/ss, ARCHITECTURE.md 15.8):
 * - Up to two polygons of four corners. Each corner goes its own way, 1
 *   to 12 pixels across and down a tick, and turns back at the screen's
 *   edges. The last Lines pictures of a polygon stay; the oldest is taken
 *   away in black, whatever it crosses.
 * - Colours: each part of the colour goes one step a tick towards its
 *   goal: the other of the two colours and back (Two Colors), or a random
 *   one, then the next. A picture keeps the colour it was drawn in; with
 *   16 colours it is the nearest solid one.
 * - Clear Screen off: over what the screen shows.
 * - CONTROL.INI [Screen Saver.Mystify], as OK writes it: Clear Screen,
 *   PWProtected, then Active, WalkRandom (1: random colours), Lines,
 *   StartColor and EndColor with 1 and with 2 after them.
 * - Setup: Shape chooses the polygon the rest is about; Lines 1 to 15 (OK
 *   disabled otherwise); a polygon not Active has Lines and the colours
 *   disabled; the colour lists need Two Colors. Help: CONTROL.HLP 9002.
 * On a palette device each picture has a palette entry of its own
 * (PC_RESERVED, set with AnimatePalette: 15 for each polygon after black,
 * a clean-room description of 3.1's).
 */
#include "scrnsave.h"
#include "sscolor.h"
#include "ssmyst.h"

#define TICK    50              /* ms a frame (55 on the system timer) */
#define SPEED   12              /* the most a corner goes a tick */

/** A polygon's settings. */
typedef struct {
    BOOL active, walk;
    int lines;
    COLORREF start, end;
} SHAPE;

/** A polygon on its way. */
typedef struct {
    POINT ring[LINES_MAX][NCORNER];     /* its pictures */
    POINT at[NCORNER], by[NCORNER];     /* the corners and their steps */
    int head, count;
    int c[3], goal[3];                  /* the colour, where it goes */
    BOOL back;                          /* Two Colors: on the way to start */
} POLY;

static SHAPE shapes[NPOLY];
static BOOL clear;
static POLY polys[NPOLY];
static int cx, cy;
static HPALETTE pal;

/* ---- the settings ---- */

/** @brief A key with the polygon's number after it. */
static char *key_of(const char *k, int i)
{
    static char b[16];
    wsprintf(b, "%s%d", (LPCSTR)k, i + 1);
    return b;
}

/** @brief Reads the settings from CONTROL.INI. */
static void load(void)
{
    int i;
    clear = ss_get_int(KEY_CLEAR, 1) != 0;
    for (i = 0; i < NPOLY; i++) {
        SHAPE *s = &shapes[i];
        s->active = ss_get_int(key_of("Active", i), 1) != 0;
        s->walk = ss_get_int(key_of("WalkRandom", i), 1) != 0;
        s->lines = min(max(ss_get_int(key_of("Lines", i), DEF_LINES), LINES_MIN), LINES_MAX);
        s->start = ss_get_color(key_of("StartColor", i), RGB(0, 0, 0));
        s->end = ss_get_color(key_of("EndColor", i), RGB(255, 255, 255));
    }
}

/** @brief Writes the settings (3.1's order). */
static void save(BOOL pw)
{
    int i;
    ss_put_int(KEY_CLEAR, clear);
    ss_put_int(KEY_PROTECTED, pw);
    for (i = 0; i < NPOLY; i++) {
        ss_put_int(key_of("Active", i), shapes[i].active);
        ss_put_int(key_of("WalkRandom", i), shapes[i].walk);
        ss_put_int(key_of("Lines", i), shapes[i].lines);
        ss_put_color(key_of("StartColor", i), shapes[i].start);
        ss_put_color(key_of("EndColor", i), shapes[i].end);
    }
}

/* ---- the polygons ---- */

/** @brief A random number below n. */
static int below(int n)
{
    return (int)((long)ss_rand() * n / 32768L);
}

/** @brief A colour into its three parts. */
static void split(int *p, COLORREF c)
{
    p[0] = GetRValue(c);
    p[1] = GetGValue(c);
    p[2] = GetBValue(c);
}

/** @brief The colour a polygon goes to next. */
static void next_goal(POLY *p, const SHAPE *s)
{
    if (s->walk)
        split(p->goal, RGB(below(256), below(256), below(256)));
    else {
        p->back = !p->back;
        split(p->goal, p->back ? s->start : s->end);
    }
}

/** @brief Starts a polygon: random corners and ways. */
static void begin(POLY *p, const SHAPE *s)
{
    int k;
    ss_zero(p, sizeof *p);
    for (k = 0; k < NCORNER; k++) {
        p->at[k].x = below(cx);
        p->at[k].y = below(cy);
        p->by[k].x = (1 + below(SPEED)) * (below(2) ? 1 : -1);
        p->by[k].y = (1 + below(SPEED)) * (below(2) ? 1 : -1);
    }
    split(p->c, s->walk ? RGB(below(256), below(256), below(256)) : s->start);
    p->back = TRUE;             /* (the first goal is the end) */
    next_goal(p, s);
}

/** @brief A step along one axis, turning back at the ends at a new speed. */
static void go(int *at, int *by, int room)
{
    *at += *by;
    if (*at < 0) {
        *at = 0;
        *by = 1 + below(SPEED);
    } else if (*at >= room) {
        *at = room - 1;
        *by = -(1 + below(SPEED));
    }
}

/** @brief Draws a picture's four edges. */
static void edges(HDC dc, const POINT *q)
{
    POINT t[NCORNER + 1];
    int k;
    for (k = 0; k <= NCORNER; k++)
        t[k] = q[k % NCORNER];
    Polyline(dc, t, NCORNER + 1);
}

/** @brief One frame of a polygon. */
static void frame(HDC dc, int i)
{
    POLY *p = &polys[i];
    const SHAPE *s = &shapes[i];
    COLORREF c;
    HPEN pen, o;
    int k, there = 0;
    for (k = 0; k < 3; k++) {
        if (p->c[k] < p->goal[k])
            p->c[k]++;
        else if (p->c[k] > p->goal[k])
            p->c[k]--;
        there += p->c[k] == p->goal[k];
    }
    if (there == 3)
        next_goal(p, s);
    if (p->count == s->lines) {         /* the oldest away */
        o = SelectObject(dc, GetStockObject(BLACK_PEN));
        edges(dc, p->ring[p->head]);
        SelectObject(dc, o);
    } else
        p->count++;
    for (k = 0; k < NCORNER; k++) {
        go(&p->at[k].x, &p->by[k].x, cx);
        go(&p->at[k].y, &p->by[k].y, cy);
        p->ring[p->head][k] = p->at[k];
    }
    c = RGB(p->c[0], p->c[1], p->c[2]);
    if (pal) {
        PALETTEENTRY e;
        k = 1 + i * LINES_MAX + p->head;
        e.peRed = (BYTE)p->c[0];
        e.peGreen = (BYTE)p->c[1];
        e.peBlue = (BYTE)p->c[2];
        e.peFlags = PC_RESERVED;
        AnimatePalette(pal, k, 1, &e);
        c = PALETTEINDEX(k);
    }
    pen = CreatePen(PS_SOLID, 1, c);
    o = SelectObject(dc, pen);
    edges(dc, p->ring[p->head]);
    SelectObject(dc, o);
    DeleteObject(pen);
    p->head = (p->head + 1) % s->lines;
}

/** @brief The palette, on a device that has one. */
static void make_palette(HWND w)
{
    struct { WORD ver, n; PALETTEENTRY e[1 + NPOLY * LINES_MAX]; } lp;
    HDC dc = GetDC(w);
    int i;
    pal = NULL;
    if (GetDeviceCaps(dc, RASTERCAPS) & RC_PALETTE) {
        ss_zero(&lp, sizeof lp);
        lp.ver = 0x0300;
        lp.n = 1 + NPOLY * LINES_MAX;
        for (i = 1; i < (int)lp.n; i++)
            lp.e[i].peFlags = PC_RESERVED;
        pal = CreatePalette((LOGPALETTE FAR *)&lp);
    }
    ReleaseDC(w, dc);
}

LRESULT FAR PASCAL __export ScreenSaverProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    int i;
    switch (msg) {
    case WM_CREATE:
        load();
        cx = GetSystemMetrics(SM_CXSCREEN);
        cy = GetSystemMetrics(SM_CYSCREEN);
        for (i = 0; i < NPOLY; i++)
            begin(&polys[i], &shapes[i]);
        make_palette(w);
        SetTimer(w, 1, TICK, NULL);
        break;
    case WM_TIMER: {
        HDC dc = GetDC(w);
        HPALETTE op = NULL;
        if (pal) {
            op = SelectPalette(dc, pal, FALSE);
            RealizePalette(dc);
        }
        for (i = 0; i < NPOLY; i++)
            if (shapes[i].active)
                frame(dc, i);
        if (op)
            SelectPalette(dc, op, FALSE);
        ReleaseDC(w, dc);
        return 0;
    }
    case WM_ERASEBKGND:
        if (clear) {
            RECT r;
            GetClientRect(w, &r);
            FillRect((HDC)wp, &r, GetStockObject(BLACK_BRUSH));
        }
        return 1;
    case WM_DESTROY:
        KillTimer(w, 1);
        if (pal)
            DeleteObject(pal);
        pal = NULL;
        break;
    }
    return DefScreenSaverProc(w, msg, wp, lp);
}

/* ---- Setup ---- */

static int shown;                       /* the polygon shown */
static BOOL filling;                    /* its settings going into the controls */

/** @brief The lines typed. @param ok receives whether they are in range */
static int lines_of(HWND dlg, BOOL *ok)
{
    int v = (int)GetDlgItemInt(dlg, IDC_LINES, ok, FALSE);
    if (v < LINES_MIN || v > LINES_MAX)
        *ok = FALSE;
    return v;
}

/** @brief Enables what the polygon's settings allow. */
static void enable(HWND dlg)
{
    static const int ids[] = { IDC_LINES, IDC_LINESA, IDC_COLORSBOX, IDC_TWOCOLORS, IDC_MANYCOLORS };
    const SHAPE *s = &shapes[shown];
    int i;
    for (i = 0; i < sizeof ids / sizeof ids[0]; i++)
        EnableWindow(GetDlgItem(dlg, ids[i]), s->active);
    EnableWindow(GetDlgItem(dlg, IDC_COLOR1), s->active && !s->walk);
    EnableWindow(GetDlgItem(dlg, IDC_COLOR2), s->active && !s->walk);
}

/** @brief Shows a polygon's settings. */
static void show(HWND dlg)
{
    const SHAPE *s = &shapes[shown];
    filling = TRUE;
    CheckDlgButton(dlg, IDC_ACTIVE, s->active);
    SetDlgItemInt(dlg, IDC_LINES, s->lines, FALSE);
    CheckRadioButton(dlg, IDC_TWOCOLORS, IDC_MANYCOLORS, s->walk ? IDC_MANYCOLORS : IDC_TWOCOLORS);
    ss_color_fill(GetDlgItem(dlg, IDC_COLOR1), s->start);
    ss_color_fill(GetDlgItem(dlg, IDC_COLOR2), s->end);
    enable(dlg);
    EnableWindow(GetDlgItem(dlg, IDOK), TRUE);
    filling = FALSE;
}

BOOL FAR PASCAL __export ScreenSaverConfigureDialog(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    SHAPE *s = &shapes[shown];
    BOOL ok, pw;
    int v;
    if (msg && msg == MyHelpMessage) {
        WinHelp(dlg, HELP_FILE, HELP_CONTEXT, HELP_MYSTIFY);
        return TRUE;
    }
    switch (msg) {
    case WM_INITDIALOG:
        load();
        for (v = 0; v < NPOLY; v++) {
            char t[32];
            LoadString(hMainInstance, IDS_POLYGON1 + v, t, sizeof t);
            SendDlgItemMessage(dlg, IDC_SHAPE, CB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
        }
        SendDlgItemMessage(dlg, IDC_SHAPE, CB_SETCURSEL, 0, 0);
        SendDlgItemMessage(dlg, IDC_LINES, EM_LIMITTEXT, 2, 0);
        shown = 0;
        show(dlg);
        CheckDlgButton(dlg, IDC_CLEAR, clear);
        pw = ss_get_int(KEY_PROTECTED, 0) != 0;
        CheckDlgButton(dlg, IDC_PROTECTED, pw);
        EnableWindow(GetDlgItem(dlg, IDC_SETPASSWORD), pw);
        return TRUE;
    case WM_MEASUREITEM:
        ((MEASUREITEMSTRUCT FAR *)lp)->itemHeight = 15;
        return TRUE;
    case WM_DRAWITEM:
        ss_color_draw((const DRAWITEMSTRUCT FAR *)lp);
        return TRUE;
    case WM_VSCROLL:                    /* the spin control */
        if (wp != SB_LINEUP && wp != SB_LINEDOWN)
            return TRUE;
        v = lines_of(dlg, &ok) + (wp == SB_LINEUP ? 1 : -1);
        SetDlgItemInt(dlg, IDC_LINES, min(max(v, LINES_MIN), LINES_MAX), FALSE);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_SHAPE:
            if (HIWORD(lp) == CBN_SELCHANGE) {
                v = (int)SendDlgItemMessage(dlg, IDC_SHAPE, CB_GETCURSEL, 0, 0);
                if (v >= 0 && v < NPOLY)
                    shown = v;
                show(dlg);
            }
            return TRUE;
        case IDC_ACTIVE:
            s->active = !s->active;
            CheckDlgButton(dlg, IDC_ACTIVE, s->active);
            enable(dlg);
            return TRUE;
        case IDC_LINES:
            if (HIWORD(lp) == EN_CHANGE && !filling) {
                v = lines_of(dlg, &ok);
                if (ok)
                    s->lines = v;
                EnableWindow(GetDlgItem(dlg, IDOK), ok);
            }
            return TRUE;
        case IDC_TWOCOLORS:
        case IDC_MANYCOLORS:
            if (HIWORD(lp) == BN_CLICKED) {
                CheckRadioButton(dlg, IDC_TWOCOLORS, IDC_MANYCOLORS, wp);
                s->walk = wp == IDC_MANYCOLORS;
                enable(dlg);
            }
            return TRUE;
        case IDC_COLOR1:
        case IDC_COLOR2:
            if (HIWORD(lp) == CBN_SELCHANGE) {
                COLORREF *c = wp == IDC_COLOR1 ? &s->start : &s->end;
                *c = ss_color_selected(GetDlgItem(dlg, wp), *c);
            }
            return TRUE;
        case IDC_CLEAR:
            clear = !clear;
            CheckDlgButton(dlg, IDC_CLEAR, clear);
            return TRUE;
        case IDC_PROTECTED:
            pw = !IsDlgButtonChecked(dlg, IDC_PROTECTED);
            CheckDlgButton(dlg, IDC_PROTECTED, pw);
            EnableWindow(GetDlgItem(dlg, IDC_SETPASSWORD), pw);
            return TRUE;
        case IDC_SETPASSWORD:
            ss_set_password(dlg);
            return TRUE;
        case IDC_HELP:
            WinHelp(dlg, HELP_FILE, HELP_CONTEXT, HELP_MYSTIFY);
            return TRUE;
        case IDOK:
            save(IsDlgButtonChecked(dlg, IDC_PROTECTED) != 0);
            /* fall through */
        case IDCANCEL:
            WinHelp(dlg, HELP_FILE, HELP_QUIT, 0);
            EndDialog(dlg, wp == IDOK);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

BOOL WINAPI RegisterDialogClasses(HINSTANCE h)
{
    ss_register_arrow(h);
    return TRUE;
}
