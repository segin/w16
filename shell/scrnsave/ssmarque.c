/**
 * @file ssmarque.c
 * @brief SSMARQUE.SCR, the Marquee screen saver, on w16's screen saver
 * library (scrnsave.c).
 *
 * Observed on Windows 3.1's (screenshots, SNAP.EXE dumps, the CONTROL.INI
 * it writes; tests/scripts/ss, ARCHITECTURE.md 15.8):
 * - One line of text goes from right to left over a screen of one colour,
 *   half way down (Centered) or at a height chosen anew each time it
 *   comes in (Random). Each tick of 55 ms adds Speed to a count; from 3
 *   on, the text goes count / 3 + 1 pixels and the remainder stays
 *   (speeds 1 and 2 thus go 2 pixels every third tick, and two of three).
 * - CONTROL.INI [Screen Saver.Marquee], in the order OK writes them:
 *   PWProtected, Text, Font, Size (points), BackgroundColor, TextColor
 *   ("R G B"), Speed (1-30), Attributes, CharSet. Attributes has five
 *   digits, 1 for: underline, strikeout, italic, random position, bold.
 * - Setup: the example box runs the text as the saver will. A page of the
 *   Speed bar is 3; Home and End do nothing. Format Text... is the common
 *   font dialog with effects and a Help button. Help: CONTROL.HLP topics
 *   9001 and, for Format Text, 9004.
 * w16's own: the text at first ("w16"); Random is kept (3.1 wrote 0 for it
 * when other settings were changed after it); in the example the text at a
 * random height is all within the box (3.1's could reach under it).
 */
#include "scrnsave.h"
#include <commdlg.h>
#include "sscolor.h"
#include "ssmarque.h"

#ifndef HELPMSGSTRING
#define HELPMSGSTRING "commdlg_help"        /* (commdlg.h, 3.1 SDK) */
#endif

#define TICK    50              /* ms a step (55 on the system timer) */

/** The settings. */
typedef struct {
    char text[TEXT_MAX + 1];
    LOGFONT lf;                 /* the height from size */
    int size;                   /* points */
    COLORREF back, fore;
    int speed;
    BOOL random;
} MARQUEE;

/** Text on its way over an area. */
typedef struct {
    HFONT font;
    int cx, cy;                 /* the area */
    int tw, th;                 /* the text */
    int over;                   /* what may stick out past it (italics) */
    int x, y, count;
} RUN;

static MARQUEE mq;
static RUN run;

/* ---- the settings ---- */

/** @brief Sets the font's height from its size in points. */
static void set_height(MARQUEE *m)
{
    HDC dc = GetDC(NULL);
    m->lf.lfHeight = -MulDiv(m->size, GetDeviceCaps(dc, LOGPIXELSY), 72);
    ReleaseDC(NULL, dc);
}

/** @brief Reads the settings from CONTROL.INI. */
static void load(MARQUEE *m)
{
    char a[16], d[TEXT_MAX + 1];
    int i;
    ss_zero(m, sizeof *m);
    LoadString(hMainInstance, IDS_DEFTEXT, d, sizeof d);
    GetPrivateProfileString(szAppName, KEY_TEXT, d, m->text, sizeof m->text, szIniFile);
    GetPrivateProfileString(szAppName, KEY_FONT, DEF_FONT, m->lf.lfFaceName, LF_FACESIZE, szIniFile);
    m->size = ss_get_int(KEY_SIZE, DEF_SIZE);
    if (m->size < 1 || m->size > 500)
        m->size = DEF_SIZE;
    m->back = ss_get_color(KEY_BACKCOLOR, RGB(0, 0, 0));
    m->fore = ss_get_color(KEY_TEXTCOLOR, RGB(255, 0, 255));
    m->speed = min(max(ss_get_int(KEY_SPEED, DEF_SPEED), SPEED_MIN), SPEED_MAX);
    m->lf.lfCharSet = (BYTE)ss_get_int(KEY_CHARSET, 0);
    i = GetPrivateProfileString(szAppName, KEY_ATTR, "00000", a, sizeof a, szIniFile);
    while (i < 5)
        a[i++] = '0';
    m->lf.lfUnderline = a[0] != '0';
    m->lf.lfStrikeOut = a[1] != '0';
    m->lf.lfItalic = a[2] != '0';
    m->random = a[3] != '0';
    m->lf.lfWeight = a[4] != '0' ? FW_BOLD : FW_NORMAL;
    set_height(m);
}

/** @brief Writes a string into the saver's section. */
static void put(const char *key, const char *v)
{
    WritePrivateProfileString(szAppName, key, v, szIniFile);
}

/** @brief Writes the settings (3.1's order). */
static void save(const MARQUEE *m, BOOL pw)
{
    char a[8];
    ss_put_int(KEY_PROTECTED, pw);
    put(KEY_TEXT, m->text);
    put(KEY_FONT, m->lf.lfFaceName);
    ss_put_int(KEY_SIZE, m->size);
    ss_put_color(KEY_BACKCOLOR, m->back);
    ss_put_color(KEY_TEXTCOLOR, m->fore);
    ss_put_int(KEY_SPEED, m->speed);
    wsprintf(a, "%d%d%d%d%d", m->lf.lfUnderline != 0, m->lf.lfStrikeOut != 0, m->lf.lfItalic != 0,
             m->random != 0, m->lf.lfWeight >= FW_BOLD);
    put(KEY_ATTR, a);
    ss_put_int(KEY_CHARSET, m->lf.lfCharSet);
}

/* ---- the text on its way ---- */

/** @brief The height the text goes at. */
static void set_y(const MARQUEE *m, RUN *r)
{
    int room = r->cy - r->th;
    r->y = m->random && room > 0 ? (int)((long)ss_rand() * room / 32768L) : room / 2;
}

/** @brief Makes the font and measures the text. */
static void measure(HWND w, const MARQUEE *m, RUN *r)
{
    HDC dc = GetDC(w);
    TEXTMETRIC tm;
    HFONT o;
    DWORD e;
    if (r->font)
        DeleteObject(r->font);
    r->font = CreateFontIndirect((LPLOGFONT)&m->lf);
    o = SelectObject(dc, r->font ? r->font : GetStockObject(SYSTEM_FONT));
    GetTextMetrics(dc, &tm);
    e = GetTextExtent(dc, m->text, lstrlen(m->text));
    r->tw = LOWORD(e);
    r->th = tm.tmHeight;
    r->over = tm.tmOverhang + tm.tmAveCharWidth;
    SelectObject(dc, o);
    ReleaseDC(w, dc);
}

/** @brief Starts the text at the right edge. */
static void start(HWND w, const MARQUEE *m, RUN *r)
{
    RECT c;
    GetClientRect(w, &c);
    r->cx = c.right;
    r->cy = c.bottom;
    measure(w, m, r);
    r->x = r->cx;
    r->count = 0;
    set_y(m, r);
}

/** @brief Draws the text; what it uncovers behind it (wake pixels) too. */
static void draw(HDC dc, const MARQUEE *m, const RUN *r, int wake)
{
    RECT c;
    HFONT o = SelectObject(dc, r->font ? r->font : GetStockObject(SYSTEM_FONT));
    SetTextColor(dc, m->fore);
    SetBkColor(dc, m->back);
    SetRect(&c, r->x - r->over, r->y, r->x + r->tw + r->over + wake, r->y + r->th);
    ExtTextOut(dc, r->x, r->y, ETO_OPAQUE | ETO_CLIPPED, &c, m->text, lstrlen(m->text), NULL);
    SelectObject(dc, o);
}

/** @brief One tick. */
static void step(HWND w, const MARQUEE *m, RUN *r)
{
    HDC dc;
    int d;
    r->count += m->speed;
    if (r->count < 3)
        return;
    d = r->count / 3 + 1;
    r->count %= 3;
    dc = GetDC(w);
    r->x -= d;
    draw(dc, m, r, d);
    if (r->x < -(r->tw + r->over)) {
        r->x = r->cx;
        set_y(m, r);
    }
    ReleaseDC(w, dc);
}

/** @brief Fills an area with the background (WM_ERASEBKGND). */
static void erase(HWND w, HDC dc, COLORREF back)
{
    RECT c;
    HBRUSH b = CreateSolidBrush(GetNearestColor(dc, back));  /* (as the text's) */
    GetClientRect(w, &c);
    FillRect(dc, &c, b);
    DeleteObject(b);
}

/** @brief Ends it. */
static void stop(RUN *r)
{
    if (r->font)
        DeleteObject(r->font);
    r->font = NULL;
}

LRESULT FAR PASCAL __export ScreenSaverProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        load(&mq);
        start(w, &mq, &run);
        SetTimer(w, 1, TICK, NULL);
        break;
    case WM_TIMER:
        step(w, &mq, &run);
        return 0;
    case WM_ERASEBKGND:
        erase(w, (HDC)wp, mq.back);
        return 1;
    case WM_DESTROY:
        KillTimer(w, 1);
        stop(&run);
        break;
    }
    return DefScreenSaverProc(w, msg, wp, lp);
}

/* ---- Setup ---- */

/** @brief The example box (class "showtext"). */
LRESULT FAR PASCAL __export ShowTextProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    PAINTSTRUCT ps;
    switch (msg) {
    case WM_CREATE:
        SetTimer(w, 1, TICK, NULL);
        break;
    case WM_TIMER:
        step(w, &mq, &run);
        return 0;
    case WM_ERASEBKGND:
        erase(w, (HDC)wp, mq.back);
        return 1;
    case WM_PAINT:
        BeginPaint(w, &ps);
        draw(ps.hdc, &mq, &run, 0);
        EndPaint(w, &ps);
        return 0;
    case WM_DESTROY:
        KillTimer(w, 1);
        stop(&run);
        break;
    }
    return DefWindowProc(w, msg, wp, lp);
}

/** @brief The settings have changed: the example shows it. */
static void changed(HWND dlg)
{
    HWND e = GetDlgItem(dlg, IDC_EXAMPLE);
    measure(e, &mq, &run);
    set_y(&mq, &run);
    InvalidateRect(e, NULL, TRUE);
}

/** @brief The font dialog's hook: its caption. */
UINT FAR PASCAL __export ChooseFontHookProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)wp, (void)lp;
    if (msg == WM_INITDIALOG) {
        char t[40];
        LoadString(hMainInstance, IDS_FORMATTEXT, t, sizeof t);
        SetWindowText(dlg, t);
        return TRUE;
    }
    if (msg == MyHelpMessage && msg)
        WinHelp(GetParent(dlg), HELP_FILE, HELP_CONTEXT, HELP_FORMAT);
    return FALSE;
}

/** @brief Format Text... */
static void format_text(HWND dlg)
{
    CHOOSEFONT cf;
    LOGFONT lf = mq.lf;
    FARPROC hook = MakeProcInstance((FARPROC)ChooseFontHookProc, hMainInstance);
    ss_zero(&cf, sizeof cf);
    cf.lStructSize = sizeof cf;
    cf.hwndOwner = dlg;
    cf.lpLogFont = &lf;
    cf.Flags = CF_SCREENFONTS | CF_EFFECTS | CF_SHOWHELP | CF_INITTOLOGFONTSTRUCT | CF_ENABLEHOOK;
    cf.rgbColors = mq.fore;
    cf.lpfnHook = (UINT (CALLBACK *)(HWND, UINT, WPARAM, LPARAM))hook;
    if (ChooseFont(&cf)) {
        mq.lf = lf;
        mq.size = (cf.iPointSize + 5) / 10;
        mq.fore = cf.rgbColors;
        set_height(&mq);
        changed(dlg);
    }
    FreeProcInstance(hook);
}

BOOL FAR PASCAL __export ScreenSaverConfigureDialog(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    static UINT help_msg;       /* the common dialogs' Help button */
    BOOL pw;
    int v;
    if (msg && msg == MyHelpMessage) {
        WinHelp(dlg, HELP_FILE, HELP_CONTEXT, HELP_MARQUEE);
        return TRUE;
    }
    if (msg && msg == help_msg) {
        WinHelp(dlg, HELP_FILE, HELP_CONTEXT, HELP_FORMAT);
        return TRUE;
    }
    switch (msg) {
    case WM_INITDIALOG:
        help_msg = RegisterWindowMessage(HELPMSGSTRING);
        load(&mq);
        pw = ss_get_int(KEY_PROTECTED, 0) != 0;
        CheckRadioButton(dlg, IDC_CENTERED, IDC_RANDOM, mq.random ? IDC_RANDOM : IDC_CENTERED);
        SetScrollRange(GetDlgItem(dlg, IDC_SPEED), SB_CTL, SPEED_MIN, SPEED_MAX, FALSE);
        SetScrollPos(GetDlgItem(dlg, IDC_SPEED), SB_CTL, mq.speed, TRUE);
        SendDlgItemMessage(dlg, IDC_TEXT, EM_LIMITTEXT, TEXT_MAX, 0);
        ss_color_fill(GetDlgItem(dlg, IDC_BACKCOLOR), mq.back);
        start(GetDlgItem(dlg, IDC_EXAMPLE), &mq, &run);
        SetDlgItemText(dlg, IDC_TEXT, mq.text);
        SetDlgItemText(dlg, IDC_EXAMPLE, mq.text);
        CheckDlgButton(dlg, IDC_PROTECTED, pw);
        EnableWindow(GetDlgItem(dlg, IDC_SETPASSWORD), pw);
        return TRUE;
    case WM_MEASUREITEM:
        ((MEASUREITEMSTRUCT FAR *)lp)->itemHeight = 12;
        return TRUE;
    case WM_DRAWITEM:
        ss_color_draw((const DRAWITEMSTRUCT FAR *)lp);
        return TRUE;
    case WM_HSCROLL:
        v = mq.speed;
        switch (wp) {
        case SB_LINEUP:        v--; break;
        case SB_LINEDOWN:      v++; break;
        case SB_PAGEUP:        v -= SPEED_PAGE; break;
        case SB_PAGEDOWN:      v += SPEED_PAGE; break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: v = (int)LOWORD(lp); break;
        default: return TRUE;   /* (3.1: Home and End nothing) */
        }
        mq.speed = min(max(v, SPEED_MIN), SPEED_MAX);
        SetScrollPos((HWND)HIWORD(lp), SB_CTL, mq.speed, TRUE);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_TEXT:
            if (HIWORD(lp) == EN_CHANGE) {
                GetDlgItemText(dlg, IDC_TEXT, mq.text, sizeof mq.text);
                SetDlgItemText(dlg, IDC_EXAMPLE, mq.text);
                changed(dlg);
            }
            return TRUE;
        case IDC_BACKCOLOR:
            if (HIWORD(lp) == CBN_SELCHANGE) {
                mq.back = ss_color_selected(GetDlgItem(dlg, IDC_BACKCOLOR), mq.back);
                InvalidateRect(GetDlgItem(dlg, IDC_EXAMPLE), NULL, TRUE);
            }
            return TRUE;
        case IDC_CENTERED:
        case IDC_RANDOM:
            if (HIWORD(lp) == BN_CLICKED) {
                CheckRadioButton(dlg, IDC_CENTERED, IDC_RANDOM, wp);
                mq.random = wp == IDC_RANDOM;
                changed(dlg);
            }
            return TRUE;
        case IDC_FORMAT:
            format_text(dlg);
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
            WinHelp(dlg, HELP_FILE, HELP_CONTEXT, HELP_MARQUEE);
            return TRUE;
        case IDOK:
            save(&mq, IsDlgButtonChecked(dlg, IDC_PROTECTED) != 0);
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
    WNDCLASS wc;
    ss_zero(&wc, sizeof wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = ShowTextProc;
    wc.hInstance = h;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = "showtext";
    return RegisterClass(&wc) != 0;
}
