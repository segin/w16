/**
 * @file ssflywin.c
 * @brief SSFLYWIN.SCR, the Flying Windows screen saver, on w16's screen
 * saver library (scrnsave.c).
 *
 * Observed on Windows 3.1's (screenshots, SNAP.EXE dumps, the CONTROL.INI
 * it writes; tests/scripts/ss, ARCHITECTURE.md 15.8):
 * - The animation: a black screen; windows, each in one of the fifteen
 *   colours other than black, fly out of the middle. They start together
 *   at the far depth, spread evenly over the screen; the depth falls at a
 *   steady rate, (WarpSpeed + 1) / 450 of the far depth a tick of 55 ms;
 *   a window's place is its place at the far depth divided by the depth
 *   (perspective), its height the depth it has come (84 pixels at the
 *   eye on a 480-line screen), its width 1.2 times that. One that leaves
 *   the screen comes back at the far depth, at a new place, in a new
 *   colour. Old pictures are taken away in black, whatever they lie on.
 * - Setup: "Flying Windows Setup", Starfield's without a Help button (F1
 *   does nothing either). OK writes Density, WarpSpeed, PWProtected.
 * The window drawn is w16's own picture (a frame, a title bar and its
 * box), not the mark 3.1's saver takes from the Wingdings font.
 * UNVERIFIED: whether the height follows the screen's size (w16: no).
 */
#include "scrnsave.h"
#include "ssflywin.h"

#define ZFAR    4500L           /* the far depth */
#define HNEAR   84              /* a window's height at the eye */
#define TICK    50              /* ms a frame (55 on the system timer) */

/** One window. */
typedef struct {
    int x0, y0;                 /* its place at the far depth, from the middle */
    long z;                     /* depth, 1..ZFAR */
    int color;                  /* 1..15 */
    int sx, sy, h;              /* where it is drawn; h 0: not drawn */
} FLYWIN;

static const COLORREF colors[16] = {
    RGB(0, 0, 0), RGB(128, 0, 0), RGB(0, 128, 0), RGB(128, 128, 0),
    RGB(0, 0, 128), RGB(128, 0, 128), RGB(0, 128, 128), RGB(192, 192, 192),
    RGB(128, 128, 128), RGB(255, 0, 0), RGB(0, 255, 0), RGB(255, 255, 0),
    RGB(0, 0, 255), RGB(255, 0, 255), RGB(0, 255, 255), RGB(255, 255, 255)
};
static HBRUSH brushes[16];
static HGLOBAL hwins;
static FLYWIN FAR *wins;
static int nwins, warp, cx, cy;
static UINT timer;

/** @brief A window's width for its height. */
static int width_of(int h)
{
    return h + h / 5;
}

/** @brief Puts a window at the far depth, at a random place. */
static void place(FLYWIN FAR *w)
{
    w->x0 = (int)((long)ss_rand() * cx / 32768L) - cx / 2;
    w->y0 = (int)((long)ss_rand() * cy / 32768L) - cy / 2;
    w->z = ZFAR;
    w->color = 1 + ss_rand() % 15;
}

/** @brief Draws a window's picture: solid while it is small, then a frame
 * and a title bar with its box at the left. */
static void draw(HDC dc, const FLYWIN FAR *f)
{
    int w = width_of(f->h), h = f->h, t, bar;
    HBRUSH o = SelectObject(dc, brushes[f->color]);
    if (h < 7) {
        PatBlt(dc, f->sx, f->sy, w, h, PATCOPY);
    } else {
        t = 1 + h / 24;
        bar = 1 + h / 5;
        PatBlt(dc, f->sx, f->sy, w, t, PATCOPY);                /* the frame */
        PatBlt(dc, f->sx, f->sy + h - t, w, t, PATCOPY);
        PatBlt(dc, f->sx, f->sy, t, h, PATCOPY);
        PatBlt(dc, f->sx + w - t, f->sy, t, h, PATCOPY);
        PatBlt(dc, f->sx + t + bar, f->sy + t, w - 2 * t - bar, bar, PATCOPY);  /* the bar */
        PatBlt(dc, f->sx + t, f->sy + t + bar, w - 2 * t, t, PATCOPY);
        if (h >= 14)                                            /* the box's dash */
            PatBlt(dc, f->sx + t + bar / 4, f->sy + t + bar / 2, bar - bar / 2, t, PATCOPY);
    }
    SelectObject(dc, o);
}

/** @brief One frame: every window a step nearer. */
static void frame(HWND w)
{
    HDC dc = GetDC(w);
    long dz = ZFAR / 450 * (warp + 1);
    int i;
    for (i = 0; i < nwins; i++) {
        FLYWIN FAR *f = &wins[i];
        long x, y;
        int h;
        if (f->h)
            PatBlt(dc, f->sx, f->sy, width_of(f->h), f->h, BLACKNESS);
        f->z -= dz;
        if (f->z < 1)
            place(f);
        for (;;) {
            h = 1 + (int)((ZFAR - f->z) * HNEAR / ZFAR);
            x = cx / 2 + f->x0 * ZFAR / f->z - width_of(h) / 2;
            y = cy / 2 + f->y0 * ZFAR / f->z - h / 2;
            if ((x > -width_of(h) && x < cx && y > -h && y < cy) || f->z == ZFAR)
                break;
            place(f);
        }
        f->sx = (int)x;
        f->sy = (int)y;
        f->h = h;
        draw(dc, f);
    }
    ReleaseDC(w, dc);
}

LRESULT FAR PASCAL __export ScreenSaverProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    int i;
    switch (msg) {
    case WM_CREATE:
        warp = ss_get_int(KEY_WARP, DEF_WARP);
        nwins = ss_get_int(KEY_DENSITY, DEF_DENSITY);
        warp = min(max(warp, WARP_MIN), WARP_MAX);
        nwins = min(max(nwins, DENSITY_MIN), DENSITY_MAX);
        cx = GetSystemMetrics(SM_CXSCREEN);
        cy = GetSystemMetrics(SM_CYSCREEN);
        for (i = 1; i < 16; i++)
            brushes[i] = CreateSolidBrush(colors[i]);
        hwins = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, (DWORD)nwins * sizeof(FLYWIN));
        wins = hwins ? (FLYWIN FAR *)GlobalLock(hwins) : NULL;
        if (!wins)
            nwins = 0;
        for (i = 0; i < nwins; i++)
            place(&wins[i]);
        timer = SetTimer(w, 1, TICK, NULL);
        break;
    case WM_TIMER:
        if (nwins)
            frame(w);
        return 0;
    case WM_ERASEBKGND: {
        RECT r;                 /* (as ssstars.c: only the update region) */
        GetClientRect(w, &r);
        FillRect((HDC)wp, &r, GetStockObject(BLACK_BRUSH));
        return 1;
    }
    case WM_DESTROY:
        if (timer)
            KillTimer(w, 1);
        if (hwins) {
            GlobalUnlock(hwins);
            GlobalFree(hwins);
        }
        hwins = NULL;
        nwins = 0;
        for (i = 1; i < 16; i++)
            if (brushes[i])
                DeleteObject(brushes[i]);
        break;
    }
    return DefScreenSaverProc(w, msg, wp, lp);
}

/* ---- Setup ---- */

/** @brief The number typed. @param ok receives whether it is in range */
static int density_of(HWND dlg, BOOL *ok)
{
    int v = (int)GetDlgItemInt(dlg, IDC_DENSITY, ok, FALSE);
    if (v < DENSITY_MIN || v > DENSITY_MAX)
        *ok = FALSE;
    return v;
}

BOOL FAR PASCAL __export ScreenSaverConfigureDialog(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    static int speed;
    BOOL ok, pw;
    int v;
    switch (msg) {
    case WM_INITDIALOG:
        pw = ss_get_int(KEY_PROTECTED, 0) != 0;
        speed = min(max(ss_get_int(KEY_WARP, DEF_WARP), WARP_MIN), WARP_MAX);
        SetScrollRange(GetDlgItem(dlg, IDC_WARP), SB_CTL, WARP_MIN, WARP_MAX, FALSE);
        SetScrollPos(GetDlgItem(dlg, IDC_WARP), SB_CTL, speed, TRUE);
        SendDlgItemMessage(dlg, IDC_DENSITY, EM_LIMITTEXT, 3, 0);
        SetDlgItemInt(dlg, IDC_DENSITY, ss_get_int(KEY_DENSITY, DEF_DENSITY), FALSE);
        CheckDlgButton(dlg, IDC_PROTECTED, pw);
        EnableWindow(GetDlgItem(dlg, IDC_SETPASSWORD), pw);
        return TRUE;
    case WM_HSCROLL:
        v = speed;
        switch (wp) {
        case SB_LINEUP:
        case SB_PAGEUP:        v--; break;
        case SB_LINEDOWN:
        case SB_PAGEDOWN:      v++; break;
        case SB_TOP:           v = WARP_MIN; break;
        case SB_BOTTOM:        v = WARP_MAX; break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: v = (int)LOWORD(lp); break;
        default: return TRUE;
        }
        speed = min(max(v, WARP_MIN), WARP_MAX);
        SetScrollPos((HWND)HIWORD(lp), SB_CTL, speed, TRUE);
        return TRUE;
    case WM_VSCROLL:            /* the spin control */
        if (wp != SB_LINEUP && wp != SB_LINEDOWN)
            return TRUE;
        v = density_of(dlg, &ok) + (wp == SB_LINEUP ? 1 : -1);
        SetDlgItemInt(dlg, IDC_DENSITY, min(max(v, DENSITY_MIN), DENSITY_MAX), FALSE);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_DENSITY:
            if (HIWORD(lp) == EN_CHANGE) {
                density_of(dlg, &ok);
                EnableWindow(GetDlgItem(dlg, IDOK), ok);
                EnableWindow(GetDlgItem(dlg, IDC_DENSITYA), ok);
            }
            return TRUE;
        case IDC_PROTECTED:
            pw = !IsDlgButtonChecked(dlg, IDC_PROTECTED);
            CheckDlgButton(dlg, IDC_PROTECTED, pw);
            EnableWindow(GetDlgItem(dlg, IDC_SETPASSWORD), pw);
            return TRUE;
        case IDC_SETPASSWORD:
            ss_set_password(dlg);
            return TRUE;
        case IDOK:
            v = density_of(dlg, &ok);
            if (!ok)
                return TRUE;
            ss_put_int(KEY_DENSITY, v);
            ss_put_int(KEY_WARP, speed);
            ss_put_int(KEY_PROTECTED, IsDlgButtonChecked(dlg, IDC_PROTECTED) != 0);
            EndDialog(dlg, TRUE);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, FALSE);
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
