/*
 * datetime.c - the Date & Time applet: the computer's date and time.
 *
 * Observed on Windows 3.1 (SNAP dumps and the DOS date and time afterwards,
 * tests/scripts/cpl/dt*.txt):
 * - Date: three borderless centred edits in the short date's order
 *   (WIN.INI [intl] iDate), sDate between them; the month and day with
 *   leading zeros only when sShortDate has MM and dd (3/4/25), the year in
 *   two digits. The month field has the focus at first, its text selected.
 *   Time: hour (12-hour unless iTime=1; a leading zero when iTLZero=1),
 *   minutes and seconds (two digits), sTime between, and a list box of
 *   s1159 and s2359.
 * - The time ticks every second; a field with the focus keeps what is
 *   typed into it. The arrows (cpArrow) step the field that had the focus
 *   last in their group, one at a time, wrapping (the day 15 -> 17 with two
 *   clicks, the hour 5 -> 3 with one up and three down).
 * - Observed under QEMU (DOSBox-X keeps its clock with the host's and drops
 *   DOS time changes): a field's value, typed or stepped, goes to the DOS
 *   clock as the field loses the focus (an hour typed and left: the clock
 *   at once at 7:20 with the dialog still open; a day stepped: the date
 *   changed only when the hour field took the focus; an hour stepped and
 *   not left: the clock unchanged); OK takes the field with the focus;
 *   Cancel puts the date back and the time it started with plus the time
 *   that has passed (10:20:30, 10 seconds later 10:20:40).
 * UNVERIFIED: a value out of range (w16 shows the old one again); the years
 * 80-99 are 1980-1999 and 00-79 2000-2079; the AM/PM list's arrows toggle
 * it; with iTime=1 the list is hidden; no WM_TIMECHANGE is sent.
 */
#include "maincpl.h"

static INTL_SHORT fmt;
static int dy, dm, dd;          /* the date shown */
static long toff;               /* the time shown minus the clock's, seconds
                                   (arrow steps not yet set) */
static int y0, m0, d0;          /* the date at the start, for Cancel */
static BOOL closing;            /* OK or Cancel done: the focus leaving a
                                   field as the dialog goes sets nothing */
static int last_date, last_time;
static int date_ids[3];         /* the fields' ids by part: day, month, year */

static DWORD dos_date(void);
#pragma aux dos_date = "mov ah, 2Ah" "int 21h" "mov ah, 0" value [cx dx] modify [ax];
static DWORD dos_time(void);
#pragma aux dos_time = "mov ah, 2Ch" "int 21h" value [cx dx] modify [ax];
static BYTE dos_setdate(WORD y, WORD md);
#pragma aux dos_setdate = "mov ah, 2Bh" "int 21h" parm [cx] [dx] value [al];
static BYTE dos_settime(WORD hm, WORD sc);
#pragma aux dos_settime = "mov ah, 2Dh" "int 21h" parm [cx] [dx] value [al];

static long now_secs(void)
{
    DWORD t = dos_time();
    return HIBYTE(HIWORD(t)) * 3600L + LOBYTE(HIWORD(t)) * 60L + HIBYTE(LOWORD(t));
}

static long shown_secs(void)
{
    long s = (now_secs() + toff) % 86400L;
    return s < 0 ? s + 86400L : s;
}

static int days_in(int y, int m)
{
    static const char n[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0))
        return 29;
    return n[m - 1];
}

static void put_num(HWND dlg, int id, int v, int lz)
{
    char b[8];
    wsprintf(b, lz ? "%02d" : "%d", v);
    SetDlgItemText(dlg, id, b);
}

static void show_date(HWND dlg)
{
    put_num(dlg, date_ids[0], dd, fmt.day_lz);
    put_num(dlg, date_ids[1], dm, fmt.month_lz);
    put_num(dlg, date_ids[2], dy % 100, 1);
}

/* the time fields but the one with the focus */
static void show_time(HWND dlg, BOOL all)
{
    long s = shown_secs();
    int h = (int)(s / 3600), m = (int)(s / 60 % 60), sec = (int)(s % 60);
    HWND f = GetFocus();
    int hh = fmt.iTime ? h : (h % 12 ? h % 12 : 12);
    if (all || f != GetDlgItem(dlg, IDC_DT_HOUR))
        put_num(dlg, IDC_DT_HOUR, hh, fmt.iTLZero);
    if (all || f != GetDlgItem(dlg, IDC_DT_MIN))
        put_num(dlg, IDC_DT_MIN, m, 1);
    if (all || f != GetDlgItem(dlg, IDC_DT_SEC))
        put_num(dlg, IDC_DT_SEC, sec, 1);
    SendDlgItemMessage(dlg, IDC_DT_AMPM, LB_SETCURSEL, h >= 12, 0);
}

static void set_shown(int h, int m, int s)
{
    toff = (h * 3600L + m * 60L + s) - now_secs();
}

/* the shown time or date into the DOS clock */
static long moved;              /* seconds the committed changes moved the clock */

static void commit_time(void)
{
    long s = shown_secs();
    dos_settime((WORD)(((s / 3600) << 8) | (s / 60 % 60)), (WORD)((s % 60) << 8));
    moved += toff;
    toff = 0;
}

static void commit_date(void)
{
    dos_setdate((WORD)dy, (WORD)((dm << 8) | dd));
}

static int wrap(int v, int lo, int hi)
{
    if (v < lo)
        return hi;
    if (v > hi)
        return lo;
    return v;
}

static BOOL field_val(HWND dlg, int id, int *v)
{
    char b[8];
    int i, n = 0;
    GetDlgItemText(dlg, id, b, sizeof b);
    if (!b[0])
        return FALSE;
    for (i = 0; b[i]; i++) {
        if (b[i] < '0' || b[i] > '9')
            return FALSE;
        n = n * 10 + (b[i] - '0');
    }
    *v = n;
    return TRUE;
}

/* a typed field into the date or time shown (an invalid one is shown
   again as it was) */
static void take_field(HWND dlg, int id)
{
    int v;
    long s = shown_secs();
    int h = (int)(s / 3600), m = (int)(s / 60 % 60), sec = (int)(s % 60);
    BOOL ok = field_val(dlg, id, &v);
    if (closing)
        return;
    if (id == date_ids[0]) {
        if (ok && v >= 1 && v <= days_in(dy, dm))
            dd = v;
    } else if (id == date_ids[1]) {
        if (ok && v >= 1 && v <= 12) {
            dm = v;
            if (dd > days_in(dy, dm))
                dd = days_in(dy, dm);
        }
    } else if (id == date_ids[2]) {
        if (ok && v >= 0 && v <= 99)
            dy = v >= 80 ? 1900 + v : 2000 + v;
    } else if (id == IDC_DT_HOUR) {
        if (ok && fmt.iTime && v <= 23)
            set_shown(v, m, sec);
        else if (ok && !fmt.iTime && v >= 1 && v <= 12)
            set_shown(v % 12 + (h >= 12 ? 12 : 0), m, sec);
    } else if (id == IDC_DT_MIN) {
        if (ok && v <= 59)
            set_shown(h, v, sec);
    } else if (id == IDC_DT_SEC) {
        if (ok && v <= 59)
            set_shown(h, m, v);
    }
    if (id == date_ids[0] || id == date_ids[1] || id == date_ids[2]) {
        commit_date();
        show_date(dlg);
    } else {
        commit_time();
        show_time(dlg, TRUE);
    }
}

static void step_date(HWND dlg, int d)
{
    if (last_date == date_ids[0])
        dd = wrap(dd + d, 1, days_in(dy, dm));
    else if (last_date == date_ids[1]) {
        dm = wrap(dm + d, 1, 12);
        if (dd > days_in(dy, dm))
            dd = days_in(dy, dm);
    } else {
        dy = wrap(dy + d, 1980, 2099);
        if (dd > days_in(dy, dm))
            dd = days_in(dy, dm);
    }
    show_date(dlg);
    SetFocus(GetDlgItem(dlg, last_date));
    SendDlgItemMessage(dlg, last_date, EM_SETSEL, 0, MAKELPARAM(0, -1));
}

static void step_time(HWND dlg, int d)
{
    long s = shown_secs();
    int h = (int)(s / 3600), m = (int)(s / 60 % 60), sec = (int)(s % 60);
    if (last_time == IDC_DT_HOUR) {
        if (fmt.iTime)
            h = wrap(h + d, 0, 23);
        else {
            int h12 = h % 12 ? h % 12 : 12;
            h12 = wrap(h12 + d, 1, 12);
            h = h12 % 12 + (h >= 12 ? 12 : 0);
        }
    } else if (last_time == IDC_DT_MIN)
        m = wrap(m + d, 0, 59);
    else if (last_time == IDC_DT_SEC)
        sec = wrap(sec + d, 0, 59);
    else
        h = (h + 12) % 24;      /* the AM/PM list */
    set_shown(h, m, sec);
    show_time(dlg, TRUE);
    SetFocus(GetDlgItem(dlg, last_time));
    if (last_time != IDC_DT_AMPM)
        SendDlgItemMessage(dlg, last_time, EM_SETSEL, 0, MAKELPARAM(0, -1));
}

static BOOL is_date(int id)
{
    return id == IDC_DT_F1 || id == IDC_DT_F2 || id == IDC_DT_F3;
}

static BOOL is_time(int id)
{
    return id == IDC_DT_HOUR || id == IDC_DT_MIN || id == IDC_DT_SEC;
}

/* a row of fields and separators placed side by side, centred 5 pixels
   right of its group box's middle (observed: the date's fields at client
   51, 75, 99 with the separators at 69 and 93, 18 and 6 pixels wide; the
   time's at 41 ... 107 and the AM/PM list at 107-128, both rows centred on
   84 in a group box from 7 to 151) */
static void lay_row(HWND dlg, int box, const int *ids, int n)
{
    RECT g, r;
    POINT pt;
    int i, total = 0, x;
    GetWindowRect(GetDlgItem(dlg, box), &g);
    pt.x = g.left;
    pt.y = g.top;
    ScreenToClient(dlg, &pt);
    for (i = 0; i < n; i++) {
        HWND c = GetDlgItem(dlg, ids[i]);
        if (!(GetWindowLong(c, GWL_STYLE) & WS_VISIBLE))
            continue;
        GetWindowRect(c, &r);
        total += ids[i] == IDC_DT_DSEP1 || ids[i] == IDC_DT_DSEP2 ||
                 ids[i] == IDC_DT_TSEP1 || ids[i] == IDC_DT_TSEP2 ? 6 : r.right - r.left;
    }
    x = pt.x + (g.right - g.left) / 2 + 5 - total / 2;
    for (i = 0; i < n; i++) {
        HWND c = GetDlgItem(dlg, ids[i]);
        POINT q;
        int w;
        if (!(GetWindowLong(c, GWL_STYLE) & WS_VISIBLE))
            continue;
        GetWindowRect(c, &r);
        q.x = r.left;
        q.y = r.top;
        ScreenToClient(dlg, &q);
        w = ids[i] == IDC_DT_DSEP1 || ids[i] == IDC_DT_DSEP2 ||
            ids[i] == IDC_DT_TSEP1 || ids[i] == IDC_DT_TSEP2 ? 6 : r.right - r.left;
        SetWindowPos(c, NULL, x, q.y, w, r.bottom - r.top, SWP_NOZORDER);
        x += w;
    }
}

static void init(HWND dlg)
{
    DWORD v = dos_date();
    int i;
    intl_read(&fmt);
    dy = y0 = HIWORD(v);
    dm = m0 = HIBYTE(LOWORD(v));
    dd = d0 = LOBYTE(LOWORD(v));
    toff = 0;
    moved = 0;
    closing = FALSE;
    /* the fields by the short date's order */
    switch (fmt.iDate) {
    case 1:
        date_ids[0] = IDC_DT_F1; date_ids[1] = IDC_DT_F2; date_ids[2] = IDC_DT_F3;
        break;
    case 2:
        date_ids[2] = IDC_DT_F1; date_ids[1] = IDC_DT_F2; date_ids[0] = IDC_DT_F3;
        break;
    default:
        date_ids[1] = IDC_DT_F1; date_ids[0] = IDC_DT_F2; date_ids[2] = IDC_DT_F3;
        break;
    }
    SetDlgItemText(dlg, IDC_DT_DSEP1, fmt.sDate);
    SetDlgItemText(dlg, IDC_DT_DSEP2, fmt.sDate);
    SetDlgItemText(dlg, IDC_DT_TSEP1, fmt.sTime);
    SetDlgItemText(dlg, IDC_DT_TSEP2, fmt.sTime);
    SendDlgItemMessage(dlg, IDC_DT_AMPM, LB_ADDSTRING, 0, (LPARAM)(LPSTR)fmt.s1159);
    SendDlgItemMessage(dlg, IDC_DT_AMPM, LB_ADDSTRING, 0, (LPARAM)(LPSTR)fmt.s2359);
    if (fmt.iTime)
        ShowWindow(GetDlgItem(dlg, IDC_DT_AMPM), SW_HIDE);
    {
        static const int drow[5] = { IDC_DT_F1, IDC_DT_DSEP1, IDC_DT_F2, IDC_DT_DSEP2, IDC_DT_F3 };
        static const int trow[6] = { IDC_DT_HOUR, IDC_DT_TSEP1, IDC_DT_MIN, IDC_DT_TSEP2,
                                     IDC_DT_SEC, IDC_DT_AMPM };
        lay_row(dlg, IDC_DT_DATEBOX, drow, 5);
        lay_row(dlg, IDC_DT_TIMEBOX, trow, 6);
    }
    for (i = IDC_DT_HOUR; i <= IDC_DT_F3; i++)
        SendDlgItemMessage(dlg, i, EM_LIMITTEXT, 2, 0);
    show_date(dlg);
    show_time(dlg, TRUE);
    last_date = IDC_DT_F1;
    last_time = IDC_DT_HOUR;
    SetFocus(GetDlgItem(dlg, IDC_DT_F1));
    SendDlgItemMessage(dlg, IDC_DT_F1, EM_SETSEL, 0, MAKELPARAM(0, -1));
}

/* OK: the field with the focus (the others were set as they lost it) */
static void apply(HWND dlg)
{
    HWND f = GetFocus();
    int id = f ? GetDlgCtrlID(f) : 0;
    if (is_date(id) || is_time(id))
        take_field(dlg, id);
    else if (id == IDC_DT_AMPM)
        commit_time();
}

/* Cancel: the date as it was, the clock moved back by what the dialog
   moved it (observed: 7:20:40 after the hour 10 had been typed as 7 gave
   10:20:40, the hundredths kept) */
static void restore(void)
{
    DWORD t = dos_time();
    long s = (HIBYTE(HIWORD(t)) * 3600L + LOBYTE(HIWORD(t)) * 60L + HIBYTE(LOWORD(t)) - moved)
             % 86400L;
    if (s < 0)
        s += 86400L;
    dos_setdate((WORD)y0, (WORD)((m0 << 8) | d0));
    dos_settime((WORD)(((s / 3600) << 8) | (s / 60 % 60)), (WORD)(((s % 60) << 8) | LOBYTE(LOWORD(t))));
}

BOOL FAR PASCAL __loadds DateTimeProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    F1_HELP(dlg, msg);
    switch (msg) {
    case WM_INITDIALOG:
        init(dlg);
        SetTimer(dlg, 1, 1000, NULL);
        return FALSE;           /* the focus is set */
    case WM_TIMER:
        show_time(dlg, FALSE);
        return TRUE;
    case WM_DESTROY:
        KillTimer(dlg, 1);
        return FALSE;
    case WM_VSCROLL: {
        HWND a = (HWND)HIWORD(lp);
        int d = wp == SB_LINEUP ? 1 : wp == SB_LINEDOWN ? -1 : 0;
        if (!d)
            return TRUE;
        if (a == GetDlgItem(dlg, IDC_DT_DARROW))
            step_date(dlg, d);
        else if (a == GetDlgItem(dlg, IDC_DT_TARROW))
            step_time(dlg, d);
        return TRUE;
    }
    case WM_COMMAND: {
        int id = (int)wp;
        if (is_date(id) || is_time(id)) {
            if (HIWORD(lp) == EN_SETFOCUS) {
                /* the text selected, so that typing replaces it (3.1's
                   fields all show theirs selected; multiline edits are not
                   selected by the dialog's Tab) */
                SendMessage((HWND)LOWORD(lp), EM_SETSEL, 0, MAKELPARAM(0, -1));
                if (is_date(id))
                    last_date = id;
                else
                    last_time = id;
            } else if (HIWORD(lp) == EN_KILLFOCUS)
                take_field(dlg, id);
            return TRUE;
        }
        switch (id) {
        case IDC_DT_AMPM:
            if (HIWORD(lp) == LBN_SETFOCUS)
                last_time = IDC_DT_AMPM;
            else if (HIWORD(lp) == LBN_KILLFOCUS && !closing)
                commit_time();
            else if (HIWORD(lp) == LBN_SELCHANGE) {
                long s = shown_secs();
                int h = (int)(s / 3600);
                int pm = (int)SendDlgItemMessage(dlg, IDC_DT_AMPM, LB_GETCURSEL, 0, 0) == 1;
                if (pm != (h >= 12))
                    set_shown((h + 12) % 24, (int)(s / 60 % 60), (int)(s % 60));
            }
            return TRUE;
        case IDOK:
            apply(dlg);
            closing = TRUE;
            EndDialog(dlg, IDOK);
            return TRUE;
        case IDCANCEL:
            closing = TRUE;
            restore();
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_HELP:
            cpl_help(dlg, HC_DATETIME);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

void datetime_applet(HWND parent)
{
    cpl_dialog(parent, DLG_DATETIME, DateTimeProc);
}
