/**
 * @file intl.c
 * @brief w16 Calendar: WIN.INI [intl], and dates and times as text.
 *
 * As the specification's section 10: iDate orders a short date (0 M/D/Y,
 * 1 D/M/Y, 2 Y/M/D) and a long one; iTime is overridden by the open file's
 * hour format; iLzero puts a leading zero on hours, days and months; the
 * year offset is taken off when writing and added back when reading;
 * s1159/s2359 the suffixes, sDate and sTime the separators. A time is
 * "hh:mm" (a blank for the leading zero) and, in 12-hour mode, a blank and
 * the suffix.
 */
#include "calendar.h"

INTL vintl;
BOOL vfHour24;

void IntlRead(void)
{
    char t[4];
    vintl.iDate = GetProfileInt("intl", "iDate", 0);
    vintl.iTime = GetProfileInt("intl", "iTime", 0);
    vintl.iLzero = GetProfileInt("intl", "iLzero", 0);
    /* (the hours' leading zero is iTLZero's: Windows 3.1's Calendar shows
       "7:00 AM" with iLzero=1 and iTLZero=0) */
    vintl.iTLZero = GetProfileInt("intl", "iTLZero", 0);
    vintl.iYearOffset = GetProfileInt("intl", "iYearOffset", 0);
    GetProfileString("intl", "s1159", "AM", vintl.s1159, sizeof vintl.s1159);
    GetProfileString("intl", "s2359", "PM", vintl.s2359, sizeof vintl.s2359);
    GetProfileString("intl", "sDate", "/", t, sizeof t);
    vintl.sDate = t[0] ? t[0] : '/';
    GetProfileString("intl", "sTime", ":", t, sizeof t);
    vintl.sTime = t[0] ? t[0] : ':';
    GetProfileString("intl", "sDecimal", ".", t, sizeof t);
    vintl.sDecimal = t[0] ? t[0] : '.';
}

static int Two(int v, LPSTR out, BOOL lz)
{
    out[0] = v >= 10 ? (char)('0' + v / 10) : lz ? '0' : ' ';
    out[1] = (char)('0' + v % 10);
    return 2;
}

/**
 * @brief A time of day as text; with fAmPm the 12-hour suffix too.
 * @return its length
 */
int FmtTime(WORD tm, LPSTR out, BOOL fAmPm)
{
    int h = tm / 60, m = tm % 60, n;
    BOOL pm = h >= 12;
    if (!vfHour24) {
        h %= 12;
        if (!h)
            h = 12;
    }
    n = Two(h, out, vintl.iTLZero != 0);
    out[n++] = vintl.sTime;
    n += Two(m, out + n, TRUE);
    if (!vfHour24 && fAmPm) {
        out[n++] = ' ';
        lstrcpy(out + n, pm ? vintl.s2359 : vintl.s1159);
        n = lstrlen(out);
    }
    out[n] = 0;
    return n;
}

static int Num(int v, LPSTR out, BOOL lz)
{
    char t[8];
    int n = 0, k = 0;
    if (v < 10 && lz)
        t[n++] = '0';
    if (v >= 1000)
        t[n++] = (char)('0' + v / 1000 % 10);
    if (v >= 100)
        t[n++] = (char)('0' + v / 100 % 10);
    if (v >= 10)
        t[n++] = (char)('0' + v / 10 % 10);
    t[n++] = (char)('0' + v % 10);
    for (k = 0; k < n; k++)
        out[k] = t[k];
    out[n] = 0;
    return n;
}

/**
 * @brief A short date (in iDate's order, the year in full).
 */
int FmtShortDate(WORD dt, LPSTR out)
{
    D3 d;
    int v[3], i, n = 0;
    int y, m, dd;
    D3FromDt(dt, &d);
    y = 1980 + d.wYear - vintl.iYearOffset;
    /* (two digits for 1980-1999, as Windows 3.1's "06/15/92"; the full
       year after, which the parser needs) */
    if (y >= 1980 && y <= 1999)
        y -= 1900;
    m = d.wMonth + 1;
    dd = d.wDay + 1;
    if (vintl.iDate == 1) { v[0] = dd; v[1] = m; v[2] = y; }
    else if (vintl.iDate == 2) { v[0] = y; v[1] = m; v[2] = dd; }
    else { v[0] = m; v[1] = dd; v[2] = y; }
    for (i = 0; i < 3; i++) {
        if (i)
            out[n++] = vintl.sDate;
        n += Num(v[i], out + n, v[i] < 100);
    }
    out[n] = 0;
    return n;
}

/**
 * @brief A long date: "Wednesday, December 15, 1993" (in iDate's order),
 *        or without the weekday and day "December 1993".
 */
int FmtLongDate(WORD dt, LPSTR out, BOOL fWeekdayAndDay)
{
    D3 d;
    char mon[24], wd[24], day[4], yr[8];
    D3FromDt(dt, &d);
    LoadStr(IDS_FIRSTMONTH + d.wMonth, mon, sizeof mon);
    LoadStr(IDS_FIRSTDAY + DayOfWeek(dt), wd, sizeof wd);
    Num(d.wDay + 1, day, FALSE);
    Num(1980 + d.wYear - vintl.iYearOffset, yr, FALSE);
    if (!fWeekdayAndDay) {
        if (vintl.iDate == 2)
            wsprintf(out, "%s %s", (LPSTR)yr, (LPSTR)mon);
        else
            wsprintf(out, "%s %s", (LPSTR)mon, (LPSTR)yr);
    } else if (vintl.iDate == 1)
        wsprintf(out, "%s, %s %s %s", (LPSTR)wd, (LPSTR)day, (LPSTR)mon, (LPSTR)yr);
    else if (vintl.iDate == 2)
        wsprintf(out, "%s, %s %s %s", (LPSTR)wd, (LPSTR)yr, (LPSTR)mon, (LPSTR)day);
    else
        wsprintf(out, "%s, %s %s, %s", (LPSTR)wd, (LPSTR)mon, (LPSTR)day, (LPSTR)yr);
    return lstrlen(out);
}

/* is u (n characters) the start of a? */
static int Prefix(LPCSTR u, LPCSTR a, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if (!a[i] || u[i] != a[i])
            return 0;
    return 1;
}

/* an unsigned number (below 3000) at *s, past it */
static int ScanNum(LPCSTR *s, int *v)
{
    int n = 0, any = 0;
    while (**s >= '0' && **s <= '9') {
        n = n * 10 + (**s - '0');
        if (n >= 3000)
            return 0;
        (*s)++;
        any = 1;
    }
    *v = n;
    return any;
}

/**
 * @brief A time read: 0, or -1 (not a time) or -2 (out of range).
 */
int ParseTime(LPCSTR s, WORD *tm)
{
    int h, m, pm = -1;
    while (*s == ' ')
        s++;
    if (!ScanNum(&s, &h) || *s != vintl.sTime)
        return -1;
    s++;
    if (!ScanNum(&s, &m))
        return -1;
    while (*s == ' ')
        s++;
    if (*s) {
        char u[8], a[8], p[8];
        lstrcpyn(u, s, sizeof u);
        lstrcpy(a, vintl.s1159);
        lstrcpy(p, vintl.s2359);
        AnsiUpper(u);
        AnsiUpper(a);
        AnsiUpper(p);
        {
            int n = lstrlen(u);
            while (n && u[n - 1] == ' ')
                u[--n] = 0;
            if (n && Prefix(u, a, n))
                pm = 0;
            else if (n && Prefix(u, p, n))
                pm = 1;
            else
                return -1;
        }
    }
    if (!vfHour24) {
        if (h > 12)
            return -2;
        if (pm == 1) {
            if (h == 0)
                return -2;
            if (h < 12)
                h += 12;
        } else if (h == 12)
            h = 0;
    }
    if (h >= 24 || m >= 60)
        return -2;
    *tm = (WORD)(h * 60 + m);
    return 0;
}

/**
 * @brief A short date read: 0, -1 (not a date), -2 (the day or month out of
 *        range), -3 (the year not in 1980-2099).
 */
int ParseDate(LPCSTR s, WORD *dt)
{
    int v[3], i, mo, dd, yr;
    D3 d;
    while (*s == ' ')
        s++;
    for (i = 0; i < 3; i++) {
        if (i) {
            if (*s != vintl.sDate && *s != '-' && *s != '/')
                return -1;
            s++;
        }
        if (!ScanNum(&s, &v[i]))
            return -1;
    }
    while (*s == ' ')
        s++;
    if (*s)
        return -1;
    if (vintl.iDate == 1) { dd = v[0]; mo = v[1]; yr = v[2]; }
    else if (vintl.iDate == 2) { yr = v[0]; mo = v[1]; dd = v[2]; }
    else { mo = v[0]; dd = v[1]; yr = v[2]; }
    yr += vintl.iYearOffset;
    if (yr < 100)
        yr += 1900;
    if (mo < 1 || mo > 12)
        return -2;
    if (yr < 1980 || yr > 2099)
        return -3;
    if (dd < 1 || dd > (int)DaysInMonth((WORD)(mo - 1), (WORD)(yr - 1980)))
        return -2;
    d.wMonth = (WORD)(mo - 1);
    d.wDay = (WORD)(dd - 1);
    d.wYear = (WORD)(yr - 1980);
    *dt = DtFromD3(&d);
    return 0;
}

/** @brief The widest time in characters (the suffix's room in 12-hour mode). */
int TimeMaxChars(void)
{
    int a = lstrlen(vintl.s1159), b = lstrlen(vintl.s2359);
    return (vfHour24 ? 0 : (a > b ? a : b)) + 6;
}

/** @brief The widest long date in characters. */
int LongDateMaxChars(void)
{
    char t[24];
    int i, mm = 0, dm = 0;
    for (i = 0; i < 12; i++) {
        LoadStr(IDS_FIRSTMONTH + i, t, sizeof t);
        if (lstrlen(t) > mm)
            mm = lstrlen(t);
    }
    for (i = 0; i < 7; i++) {
        LoadStr(IDS_FIRSTDAY + i, t, sizeof t);
        if (lstrlen(t) > dm)
            dm = lstrlen(t);
    }
    return 6 + mm + 5 + dm;
}
