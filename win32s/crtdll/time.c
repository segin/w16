/*
 * time.c - w16's CRTDLL: time. time_t seconds since 1970 UTC; local time
 * by _timezone (seconds west of UTC) and _daylight, from TZ in CRTDLL's
 * own copy of the environment ("EST5EDT": three letters, hours, three
 * letters of a summer zone), else 3.1's Win32s's CRTDLL's default, JST
 * (W32CRT: _timezone -32400, _tzname "JST" and "", no daylight saving, the
 * system's GetTimeZoneInformation saying it does not know). Summer time,
 * when a TZ names a zone for it, is the United States' rule of the time:
 * the first Sunday of April to the last of October, at 2.
 */
#include "crt.h"

extern long crt_timezone_dll;
extern int crt_daylight_dll;
char *crt_tzname[2];
static char tz0[16] = "JST", tz1[16] = "";

struct tm {
    int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst;
};

static DWORD start_ticks;

void __cdecl _tzset(void)
{
    const char *t = getenv("TZ");
    int i, neg = 0;
    long secs = 0;
    crt_tzname[0] = tz0;
    crt_tzname[1] = tz1;
    if (!t || !*t) {
        strcpy(tz0, "JST");
        tz1[0] = 0;
        crt_timezone_dll = -32400L;
        crt_daylight_dll = 0;
        return;
    }
    for (i = 0; i < 3 && *t && !(*t >= '0' && *t <= '9') && *t != '-' && *t != '+'; i++)
        tz0[i] = *t++;
    tz0[i] = 0;
    if (*t == '-' || *t == '+')
        neg = *t++ == '-';
    {
        long h = 0, m = 0, s = 0;
        while (*t >= '0' && *t <= '9')
            h = h * 10 + *t++ - '0';
        if (*t == ':') {
            t++;
            while (*t >= '0' && *t <= '9')
                m = m * 10 + *t++ - '0';
            if (*t == ':') {
                t++;
                while (*t >= '0' && *t <= '9')
                    s = s * 10 + *t++ - '0';
            }
        }
        secs = h * 3600 + m * 60 + s;
    }
    crt_timezone_dll = neg ? -secs : secs;
    for (i = 0; i < 3 && *t; i++)
        tz1[i] = *t++;
    tz1[i] = 0;
    crt_daylight_dll = tz1[0] != 0;
}

void crt_inittime(void)
{
    start_ticks = GetTickCount();
    crt_tzname[0] = tz0;
    crt_tzname[1] = tz1;
    crt_timezone_dll = -32400L;
}

static int tz_done;

static void tz(void)
{
    if (!tz_done) {
        tz_done = 1;
        _tzset();
    }
}

/* ---- calendar arithmetic ---- */

static int leap(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static const int mdays[2][12] = {
    { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 },
    { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }
};

/* days since 1970-01-01 of a date (year in full, month 0-11, day 1-31) */
static long days_of(int y, int m, int d)
{
    long n = 0;
    int k;
    while (m < 0) {
        m += 12;
        y--;
    }
    while (m > 11) {
        m -= 12;
        y++;
    }
    for (k = 1970; k < y; k++)
        n += leap(k) ? 366 : 365;
    for (k = y; k < 1970; k++)
        n -= leap(k) ? 366 : 365;
    for (k = 0; k < m; k++)
        n += mdays[leap(y)][k];
    return n + d - 1;
}

static void to_tm(long t, struct tm *r)
{
    long days = t / 86400, rem = t % 86400;
    int y = 1970, m = 0;
    if (rem < 0) {
        rem += 86400;
        days--;
    }
    r->tm_hour = (int)(rem / 3600);
    r->tm_min = (int)(rem % 3600 / 60);
    r->tm_sec = (int)(rem % 60);
    r->tm_wday = (int)((days + 4) % 7);
    if (r->tm_wday < 0)
        r->tm_wday += 7;
    for (;;) {
        int n = leap(y) ? 366 : 365;
        if (days >= 0 && days < n)
            break;
        if (days < 0) {
            y--;
            days += leap(y) ? 366 : 365;
        } else {
            days -= n;
            y++;
        }
    }
    r->tm_year = y - 1900;
    r->tm_yday = (int)days;
    while (days >= mdays[leap(y)][m]) {
        days -= mdays[leap(y)][m];
        m++;
    }
    r->tm_mon = m;
    r->tm_mday = (int)days + 1;
    r->tm_isdst = 0;
}

/* summer time at a local standard time (the US rule of the time) */
static int is_dst(const struct tm *t)
{
    int y = t->tm_year + 1900, first_apr, last_oct;
    long d, from, to;
    if (!crt_daylight_dll || y < 1970)
        return 0;
    first_apr = (int)days_of(y, 3, 1);
    first_apr += (7 - (first_apr + 4) % 7) % 7;     /* the first Sunday */
    last_oct = (int)days_of(y, 9, 31);
    last_oct -= (last_oct + 4) % 7;                  /* the last Sunday */
    d = days_of(y, t->tm_mon, t->tm_mday);
    from = (long)first_apr * 24 + 2;
    to = (long)last_oct * 24 + 1;                    /* (2 summer time is 1 standard) */
    {
        long h = d * 24 + t->tm_hour;
        return h >= from && h < to;
    }
}

static struct tm tmbuf;

struct tm *__cdecl gmtime(const time_t *t)
{
    if (!t || *t < 0)
        return 0;
    to_tm(*t, &tmbuf);
    return &tmbuf;
}

struct tm *__cdecl localtime(const time_t *t)
{
    long l;
    if (!t || *t < 0)
        return 0;
    tz();
    l = *t - crt_timezone_dll;
    to_tm(l, &tmbuf);
    if (is_dst(&tmbuf)) {
        to_tm(l + 3600, &tmbuf);
        tmbuf.tm_isdst = 1;
    }
    return &tmbuf;
}

time_t __cdecl mktime(struct tm *t)
{
    long secs, days;
    int y, m;
    struct tm n;
    tz();
    /* normalize seconds through months, then from the date */
    y = t->tm_year + 1900;
    m = t->tm_mon;
    while (m < 0) {
        m += 12;
        y--;
    }
    while (m > 11) {
        m -= 12;
        y++;
    }
    days = days_of(y, m, 1) + t->tm_mday - 1;
    secs = days * 86400 + (long)t->tm_hour * 3600 + (long)t->tm_min * 60 + t->tm_sec;
    to_tm(secs, &n);
    if (t->tm_isdst > 0 || (t->tm_isdst < 0 && is_dst(&n)))
        secs -= 3600;
    secs += crt_timezone_dll;
    if (secs < 0)
        return (time_t)-1;
    {
        struct tm *l = localtime(&secs);
        *t = *l;
    }
    return secs;
}

time_t __cdecl time(time_t *out)
{
    SYSTEMTIME_ s;
    time_t r;
    GetSystemTime(&s);
    r = (time_t)(days_of(s.wYear, s.wMonth - 1, s.wDay) * 86400 + (long)s.wHour * 3600 + (long)s.wMinute * 60 +
                 s.wSecond);
    if (out)
        *out = r;
    return r;
}

clock_t __cdecl clock(void)
{
    return (clock_t)(GetTickCount() - start_ticks);
}

double __cdecl difftime(time_t a, time_t b)
{
    return (double)a - (double)b;
}

static const char *const wday[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
static const char *const mon[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov",
                                     "Dec" };
static const char *const wdayl[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday",
                                      "Saturday" };
static const char *const monl[12] = { "January", "February", "March", "April", "May", "June", "July", "August",
                                      "September", "October", "November", "December" };

char *__cdecl asctime(const struct tm *t)
{
    static char b[32];
    sprintf(b, "%.3s %.3s %2d %02d:%02d:%02d %d\n", wday[t->tm_wday % 7], mon[t->tm_mon % 12], t->tm_mday,
            t->tm_hour, t->tm_min, t->tm_sec, t->tm_year + 1900);
    return b;
}

char *__cdecl ctime(const time_t *t)
{
    struct tm *l = localtime(t);
    return l ? asctime(l) : 0;
}

/* ---- strftime ---- */

static int put_s(char *d, size_t max, size_t *n, const char *s)
{
    while (*s) {
        if (*n + 1 >= max)
            return 0;
        d[(*n)++] = *s++;
    }
    return 1;
}

size_t __cdecl strftime(char *d, size_t max, const char *f, const struct tm *t)
{
    size_t n = 0;
    char b[64];
    for (; *f; f++) {
        if (*f != '%') {
            if (n + 1 >= max)
                return 0;
            d[n++] = *f;
            continue;
        }
        f++;
        if (*f == '#')
            f++;
        b[0] = 0;
        switch (*f) {
        case 'a': strcpy(b, wday[t->tm_wday % 7]); break;
        case 'A': strcpy(b, wdayl[t->tm_wday % 7]); break;
        case 'b': strcpy(b, mon[t->tm_mon % 12]); break;
        case 'B': strcpy(b, monl[t->tm_mon % 12]); break;
        case 'c':
            sprintf(b, "%02d/%02d/%02d %02d:%02d:%02d", t->tm_mon + 1, t->tm_mday, t->tm_year % 100, t->tm_hour,
                    t->tm_min, t->tm_sec);
            break;
        case 'd': sprintf(b, "%02d", t->tm_mday); break;
        case 'H': sprintf(b, "%02d", t->tm_hour); break;
        case 'I': sprintf(b, "%02d", t->tm_hour % 12 ? t->tm_hour % 12 : 12); break;
        case 'j': sprintf(b, "%03d", t->tm_yday + 1); break;
        case 'm': sprintf(b, "%02d", t->tm_mon + 1); break;
        case 'M': sprintf(b, "%02d", t->tm_min); break;
        case 'p': strcpy(b, t->tm_hour < 12 ? "AM" : "PM"); break;
        case 'S': sprintf(b, "%02d", t->tm_sec); break;
        case 'U': sprintf(b, "%02d", (t->tm_yday + 7 - t->tm_wday) / 7); break;
        case 'w': sprintf(b, "%d", t->tm_wday); break;
        case 'W': sprintf(b, "%02d", (t->tm_yday + 7 - (t->tm_wday + 6) % 7) / 7); break;
        case 'x': sprintf(b, "%02d/%02d/%02d", t->tm_mon + 1, t->tm_mday, t->tm_year % 100); break;
        case 'X': sprintf(b, "%02d:%02d:%02d", t->tm_hour, t->tm_min, t->tm_sec); break;
        case 'y': sprintf(b, "%02d", t->tm_year % 100); break;
        case 'Y': sprintf(b, "%d", t->tm_year + 1900); break;
        case 'z':
        case 'Z':
            tz();
            strcpy(b, crt_tzname[t->tm_isdst > 0 ? 1 : 0]);
            break;
        case '%': strcpy(b, "%"); break;
        case 0:
            f--;
            break;
        default:
            return 0;
        }
        if (!put_s(d, max, &n, b))
            return 0;
    }
    d[n] = 0;
    return n;
}

size_t __cdecl wcsftime(wchar_t *d, size_t max, const wchar_t *f, const struct tm *t)
{
    char nf[256], out[512];
    size_t k, n;
    for (k = 0; f[k] && k < sizeof nf - 1; k++)
        nf[k] = (char)f[k];
    nf[k] = 0;
    n = strftime(out, max < sizeof out ? max : sizeof out, nf, t);
    for (k = 0; k < n; k++)
        d[k] = (BYTE)out[k];
    if (n < max)
        d[n] = 0;
    return n;
}

/* ---- _ftime, _strdate, _strtime, the system's time ---- */

struct timeb_ { time_t time; unsigned short millitm; short timezone; short dstflag; };

void __cdecl _ftime(struct timeb_ *b)
{
    SYSTEMTIME_ s;
    struct tm *l;
    tz();
    GetSystemTime(&s);
    b->time = time(0);
    b->millitm = s.wMilliseconds;
    b->timezone = (short)(crt_timezone_dll / 60);
    l = localtime(&b->time);
    b->dstflag = (short)(l && l->tm_isdst > 0);
}

char *__cdecl _strdate(char *d)
{
    SYSTEMTIME_ s;
    GetLocalTime(&s);
    sprintf(d, "%02d/%02d/%02d", s.wMonth, s.wDay, s.wYear % 100);
    return d;
}

char *__cdecl _strtime(char *d)
{
    SYSTEMTIME_ s;
    GetLocalTime(&s);
    sprintf(d, "%02d:%02d:%02d", s.wHour, s.wMinute, s.wSecond);
    return d;
}

struct systime_ { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst; };

unsigned __cdecl _getsystime(struct tm *t)
{
    SYSTEMTIME_ s;
    GetLocalTime(&s);
    t->tm_year = s.wYear - 1900;
    t->tm_mon = s.wMonth - 1;
    t->tm_mday = s.wDay;
    t->tm_hour = s.wHour;
    t->tm_min = s.wMinute;
    t->tm_sec = s.wSecond;
    t->tm_wday = s.wDayOfWeek;
    t->tm_yday = (int)(days_of(s.wYear, s.wMonth - 1, s.wDay) - days_of(s.wYear, 0, 1));
    t->tm_isdst = -1;
    return s.wMilliseconds;
}

unsigned __cdecl _setsystime(struct tm *t, unsigned ms)
{
    SYSTEMTIME_ s;
    s.wYear = (WORD)(t->tm_year + 1900);
    s.wMonth = (WORD)(t->tm_mon + 1);
    s.wDay = (WORD)t->tm_mday;
    s.wHour = (WORD)t->tm_hour;
    s.wMinute = (WORD)t->tm_min;
    s.wSecond = (WORD)t->tm_sec;
    s.wMilliseconds = (WORD)ms;
    s.wDayOfWeek = 0;
    return SetLocalTime(&s) ? 0 : GetLastError();
}
