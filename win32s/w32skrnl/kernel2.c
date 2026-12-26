/*
 * kernel2.c - w16's KERNEL32 (W32SKRNL), the rest of what Win32s 1.30c's
 * has (W32ALL on Windows 3.1, docs/notes/win32s-sweep-handover.md):
 * directories and files through DOS (WIN32S16's op_dos), times and their
 * conversions, finding files, the 16-bit file API (_lopen ...), OpenFile,
 * drives and volumes, locale information (WIN.INI [intl], LCID 0409h by
 * default), string types and comparisons, wide strings, FormatMessage,
 * processes started with WinExec, mutexes, and the memory functions that
 * are no-ops in 32 bits. Atoms and profiles: kernel32.spec's thunks to
 * 16-bit KERNEL.
 */
#include "w32skrnl.h"

#define LOW(v)  ((u32)(v) & 0xFFFFu)
#define HIGH(v) (((u32)(v) >> 16) & 0xFFFFu)

u32 W32API GetProfileStringA(const char *, const char *, const char *, char *, u32);
u32 W32API GetPrivateProfileStringA(const char *, const char *, const char *, char *, u32,
                                    const char *);
u32 W32API WriteProfileStringA(const char *, const char *, const char *);
u32 W32API WritePrivateProfileStringA(const char *, const char *, const char *, const char *);

static u32 slen(const char *s)
{
    u32 n = 0;
    while (s && s[n])
        n++;
    return n;
}

static void scpy(char *d, const char *s, u32 cap)
{
    u32 i = 0;
    if (!cap)
        return;
    while (s && s[i] && i + 1 < cap) {
        d[i] = s[i];
        i++;
    }
    d[i] = 0;
}

static void mcpy(void *d, const void *s, u32 n)
{
    u8 *dd = (u8 *)d;
    const u8 *ss = (const u8 *)s;
    while (n--)
        *dd++ = *ss++;
}

static void mzero(void *d, u32 n)
{
    u8 *dd = (u8 *)d;
    while (n--)
        *dd++ = 0;
}

static char upc(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}

/* a string into buf of n chars: its length; with n 0 the length it needs
   (with its NUL) */
static u32 put_str(char *buf, u32 n, const char *s)
{
    u32 l = slen(s);
    if (!n)
        return l + 1;
    if (l + 1 > n) {
        SetLastError(122);              /* ERROR_INSUFFICIENT_BUFFER */
        return 0;
    }
    mcpy(buf, s, l + 1);
    return l + 1;
}

/* ---- DOS ---- */

static u32 dos(u16 ax, u16 bx, u16 cx, u16 dx, u32 mode, const void *b1, u32 l1, void *b2,
               u32 l2, struct w16_dosreq *out)
{
    struct w16_dosreq q;
    u32 cf;
    mzero(&q, sizeof q);
    q.ax = ax; q.bx = bx; q.cx = cx; q.dx = dx;
    q.mode = (u16)mode;
    q.buf1 = (u32)b1; q.len1 = l1;
    q.buf2 = (u32)b2; q.len2 = l2;
    cf = win16_dos(&q);
    if (out)
        *out = q;
    if (cf)
        SetLastError(q.ax);             /* DOS's error codes are Win32's */
    return !cf;
}

/* a path as Win32s gives DOS: "" is the current directory */
const char *w32_path(const char *p, char *buf, u32 cap)
{
    if (p && !p[0] && GetCurrentDirectoryA(cap, buf))
        return buf;
    return p;
}

static u32 path_op(u16 ax, const char *path, u16 cx)
{
    char cur[264];
    path = w32_path(path, cur, sizeof cur);
    if (!path)
        return 0;
    return dos(ax, 0, cx, 0, 1, path, slen(path) + 1, 0, 0, 0);
}

u32 W32API CreateDirectoryA(const char *path, void *sa)
{
    (void)sa;
    return path_op(0x3900, path, 0);
}

u32 W32API RemoveDirectoryA(const char *path)
{
    return path_op(0x3A00, path, 0);
}

u32 W32API SetFileAttributesA(const char *path, u32 attr)
{
    return path_op(0x4301, path, (u16)(attr & 0x27));
}

u32 W32API MoveFileA(const char *from, const char *to)
{
    char c1[264], c2[264];
    from = w32_path(from, c1, sizeof c1);
    to = w32_path(to, c2, sizeof c2);
    if (!from || !to)
        return 0;
    return dos(0x5600, 0, 0, 0, 1 | 4, from, slen(from) + 1, (void *)to, slen(to) + 1, 0);
}

static u32 dos_handle(u32 h)
{
    struct w32_handle *e = handle_get(h);
    return e && (e->kind == HND_FILE || e->kind == HND_STD) ? e->dos_h : 0xFFFFFFFFu;
}

u32 W32API LockFile(u32 h, u32 lo, u32 hi, u32 nlo, u32 nhi)
{
    struct w16_dosreq q;
    u32 d = dos_handle(h);
    mzero(&q, sizeof q);
    (void)hi, (void)nhi;
    if (d == 0xFFFFFFFFu) {
        SetLastError(6);
        return 0;
    }
    q.ax = 0x5C00; q.bx = (u16)d; q.cx = (u16)HIGH(lo); q.dx = (u16)LOW(lo);
    q.si = (u16)HIGH(nlo); q.di = (u16)LOW(nlo);
    if (win16_dos(&q)) {
        SetLastError(q.ax);
        return 0;
    }
    return 1;
}

u32 W32API UnlockFile(u32 h, u32 lo, u32 hi, u32 nlo, u32 nhi)
{
    struct w16_dosreq q;
    u32 d = dos_handle(h);
    mzero(&q, sizeof q);
    (void)hi, (void)nhi;
    if (d == 0xFFFFFFFFu) {
        SetLastError(6);
        return 0;
    }
    q.ax = 0x5C01; q.bx = (u16)d; q.cx = (u16)HIGH(lo); q.dx = (u16)LOW(lo);
    q.si = (u16)HIGH(nlo); q.di = (u16)LOW(nlo);
    if (win16_dos(&q)) {
        SetLastError(q.ax);
        return 0;
    }
    return 1;
}

/* ---- 64-bit times: FILETIME's 100-ns units since 1601 ---- */

typedef struct { u32 lo, hi; } U64;

static U64 mul32(u32 a, u32 b)
{
    U64 r;
    u32 al = a & 0xFFFFu, ah = a >> 16, bl = b & 0xFFFFu, bh = b >> 16;
    u32 ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    u32 mid = (ll >> 16) + (lh & 0xFFFFu) + (hl & 0xFFFFu);
    r.lo = (ll & 0xFFFFu) | (mid << 16);
    r.hi = hh + (lh >> 16) + (hl >> 16) + (mid >> 16);
    return r;
}

static U64 add64(U64 a, U64 b)
{
    U64 r;
    r.lo = a.lo + b.lo;
    r.hi = a.hi + b.hi + (r.lo < a.lo);
    return r;
}

static U64 sub64(U64 a, U64 b)
{
    U64 r;
    r.lo = a.lo - b.lo;
    r.hi = a.hi - b.hi - (a.lo < b.lo);
    return r;
}

/* a / d, the remainder at *rem */
static U64 div64(U64 a, u32 d, u32 *rem)
{
    U64 q;
    u32 r = 0;
    int i;
    q.lo = q.hi = 0;
    for (i = 63; i >= 0; i--) {
        u32 bit = i >= 32 ? (a.hi >> (i - 32)) & 1 : (a.lo >> i) & 1;
        u32 carry = r >> 31;
        r = (r << 1) | bit;
        if (carry || r >= d) {
            r -= d;
            if (i >= 32)
                q.hi |= 1u << (i - 32);
            else
                q.lo |= 1u << i;
        }
    }
    if (rem)
        *rem = r;
    return q;
}

static int leap(u32 y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static const u16 mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

/* SYSTEMTIME: year, month, day of week, day, hour, minute, second, ms */
u32 W32API SystemTimeToFileTime(const u16 *st, u32 *ft)
{
    u32 days = 0, y, m;
    U64 t;
    if (!st || !ft || st[0] < 1601 || st[1] < 1 || st[1] > 12 || st[3] < 1 || st[3] > 31 ||
        st[4] > 23 || st[5] > 59 || st[6] > 59 || st[7] > 999) {
        SetLastError(87);
        return 0;
    }
    for (y = 1601; y < st[0]; y++)
        days += leap(y) ? 366 : 365;
    for (m = 1; m < st[1]; m++)
        days += mdays[m - 1] + (m == 2 && leap(st[0]));
    days += st[3] - 1;
    t = mul32(days, 86400u);
    t = add64(t, mul32(1, (u32)st[4] * 3600u + st[5] * 60u + st[6]));
    {
        /* seconds * 10^7 + ms * 10^4 */
        U64 a = mul32(t.lo, 10000000u), b = mul32(t.hi, 10000000u);
        a.hi += b.lo;
        t = add64(a, mul32(st[7], 10000u));
    }
    ft[0] = t.lo;
    ft[1] = t.hi;
    return 1;
}

u32 W32API FileTimeToSystemTime(const u32 *ft, u16 *st)
{
    U64 t;
    u32 rem, secs_lo, days, y, m;
    if (!ft || !st)
        return 0;
    t.lo = ft[0];
    t.hi = ft[1];
    t = div64(t, 10000u, &rem);         /* ms */
    t = div64(t, 1000u, &rem);
    st[7] = (u16)rem;
    t = div64(t, 86400u, &secs_lo);
    days = t.lo;
    st[2] = (u16)((days + 1) % 7);      /* 1 January 1601 was a Monday */
    st[4] = (u16)(secs_lo / 3600);
    st[5] = (u16)(secs_lo / 60 % 60);
    st[6] = (u16)(secs_lo % 60);
    for (y = 1601;; y++) {
        u32 n = leap(y) ? 366 : 365;
        if (days < n)
            break;
        days -= n;
    }
    for (m = 1;; m++) {
        u32 n = mdays[m - 1] + (m == 2 && leap(y));
        if (days < n)
            break;
        days -= n;
    }
    st[0] = (u16)y;
    st[1] = (u16)m;
    st[3] = (u16)(days + 1);
    return 1;
}

u32 W32API CompareFileTime(const u32 *a, const u32 *b)
{
    if (a[1] != b[1])
        return a[1] < b[1] ? (u32)-1 : 1;
    if (a[0] != b[0])
        return a[0] < b[0] ? (u32)-1 : 1;
    return 0;
}

/* the time zone: TZ in the environment ("EST5EDT"), else none (UNVERIFIED
   Win32s's source) */
static s32 tz_bias(char *std, char *dst)
{
    char tz[32];
    s32 b = 0, sign = 1;
    u32 i = 0, k;
    u32 err = GetLastError();
    if (std) std[0] = 0;
    if (dst) dst[0] = 0;
    if (!GetEnvironmentVariableA("TZ", tz, sizeof tz)) {
        SetLastError(err);              /* (a lookup of ours: not the caller's error) */
        return 0;
    }
    for (k = 0; tz[i] && ((tz[i] >= 'A' && tz[i] <= 'Z') || (tz[i] >= 'a' && tz[i] <= 'z')); i++)
        if (std && k < 31) { std[k++] = tz[i]; std[k] = 0; }
    if (tz[i] == '-') { sign = -1; i++; } else if (tz[i] == '+') i++;
    while (tz[i] >= '0' && tz[i] <= '9')
        b = b * 10 + (tz[i++] - '0');
    for (k = 0; tz[i]; i++)
        if (dst && k < 31) { dst[k++] = tz[i]; dst[k] = 0; }
    return sign * b * 60;
}

static void ft_add_minutes(u32 *ft, s32 minutes)
{
    U64 t, d;
    t.lo = ft[0];
    t.hi = ft[1];
    d = mul32((u32)(minutes < 0 ? -minutes : minutes), 600000000u);
    t = minutes < 0 ? sub64(t, d) : add64(t, d);
    ft[0] = t.lo;
    ft[1] = t.hi;
}

u32 W32API FileTimeToLocalFileTime(const u32 *ft, u32 *lft)
{
    if (!ft || !lft)
        return 0;
    lft[0] = ft[0];
    lft[1] = ft[1];
    ft_add_minutes(lft, -tz_bias(0, 0));
    return 1;
}

u32 W32API LocalFileTimeToFileTime(const u32 *lft, u32 *ft)
{
    if (!ft || !lft)
        return 0;
    ft[0] = lft[0];
    ft[1] = lft[1];
    ft_add_minutes(ft, tz_bias(0, 0));
    return 1;
}

/* TIME_ZONE_INFORMATION: Bias, StandardName[32] (WCHAR), StandardDate,
   StandardBias, DaylightName, DaylightDate, DaylightBias */
u32 W32API GetTimeZoneInformation(u8 *tzi)
{
    char sn[32], dn[32];
    s32 b = tz_bias(sn, dn);
    u32 i;
    if (!tzi)
        return 0xFFFFFFFFu;
    mzero(tzi, 172);
    *(s32 *)tzi = b;
    for (i = 0; sn[i]; i++)
        ((u16 *)(tzi + 4))[i] = (u8)sn[i];
    for (i = 0; dn[i]; i++)
        ((u16 *)(tzi + 88))[i] = (u8)dn[i];
    return 0;                           /* TIME_ZONE_ID_UNKNOWN */
}

void W32API GetLocalTime(u16 *st)
{
    struct w16_dosreq d, t;
    if (!st)
        return;
    dos(0x2A00, 0, 0, 0, 0, 0, 0, 0, 0, &d);
    dos(0x2C00, 0, 0, 0, 0, 0, 0, 0, 0, &t);
    st[0] = d.cx;
    st[1] = (u16)(d.dx >> 8);
    st[2] = (u16)(d.ax & 0xFF);
    st[3] = (u16)(d.dx & 0xFF);
    st[4] = (u16)(t.cx >> 8);
    st[5] = (u16)(t.cx & 0xFF);
    st[6] = (u16)(t.dx >> 8);
    st[7] = (u16)((t.dx & 0xFF) * 10);
}

void W32API GetSystemTime(u16 *st)
{
    u32 ft[2];
    GetLocalTime(st);
    if (SystemTimeToFileTime(st, ft) && LocalFileTimeToFileTime(ft, ft))
        FileTimeToSystemTime(ft, st);
}

/* the date and time set through DOS (INT 21h 2Bh, 2Dh), a SYSTEMTIME
   out of range refused (W32ALL on 3.1: a zeroed one, 0 and 57h) */
static int st_ok(const u16 *st)
{
    static const u8 md[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (st[0] < 1980 || st[0] > 2099 || st[1] < 1 || st[1] > 12 || st[3] < 1 || st[3] > md[st[1] - 1] ||
        st[4] > 23 || st[5] > 59 || st[6] > 59 || st[7] > 999)
        return 0;
    if (st[1] == 2 && st[3] == 29 && (st[0] % 4))
        return 0;
    return 1;
}

u32 W32API SetLocalTime(const u16 *st)
{
    struct w16_dosreq r;
    if (!st || !st_ok(st)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    dos(0x2B00, 0, st[0], (u16)(st[1] << 8 | st[3]), 0, 0, 0, 0, 0, &r);
    if ((r.ax & 0xFF) == 0xFF) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    dos(0x2D00, 0, (u16)(st[4] << 8 | st[5]), (u16)(st[6] << 8 | st[7] / 10), 0, 0, 0, 0, 0, &r);
    if ((r.ax & 0xFF) == 0xFF) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return 1;
}

u32 W32API SetSystemTime(const u16 *st)
{
    u32 ft[2];
    u16 l[8];
    if (!st || !st_ok(st)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!SystemTimeToFileTime(st, ft) || !FileTimeToLocalFileTime(ft, ft) || !FileTimeToSystemTime(ft, l)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return SetLocalTime(l);
}

u32 W32API DosDateTimeToFileTime(u32 date, u32 time, u32 *ft)
{
    u16 st[8];
    st[0] = (u16)(1980 + ((date >> 9) & 0x7F));
    st[1] = (u16)((date >> 5) & 15);
    st[2] = 0;
    st[3] = (u16)(date & 31);
    st[4] = (u16)((time >> 11) & 31);
    st[5] = (u16)((time >> 5) & 63);
    st[6] = (u16)((time & 31) * 2);
    st[7] = 0;
    return SystemTimeToFileTime(st, ft);
}

u32 W32API FileTimeToDosDateTime(const u32 *ft, u16 *date, u16 *time)
{
    u16 st[8];
    if (!FileTimeToSystemTime(ft, st) || st[0] < 1980 || st[0] > 2107) {
        SetLastError(13);               /* ERROR_INVALID_DATA (3.1's) */
        return 0;
    }
    if (date)
        *date = (u16)(((st[0] - 1980) << 9) | (st[1] << 5) | st[3]);
    if (time)
        *time = (u16)((st[4] << 11) | (st[5] << 5) | (st[6] / 2));
    return 1;
}

/* a file's DOS time as a FILETIME (UTC) */
static void dos_ft(u32 date, u32 time, u32 *ft)
{
    if (!DosDateTimeToFileTime(date, time, ft))
        ft[0] = ft[1] = 0;
    else
        LocalFileTimeToFileTime(ft, ft);
}

u32 W32API GetFileTime(u32 h, u32 *c, u32 *a, u32 *w)
{
    struct w16_dosreq q;
    u32 d = dos_handle(h), ft[2];
    if (d == 0xFFFFFFFFu)
        return 0;                       /* (no error set: 3.1's) */
    if (!dos(0x5700, (u16)d, 0, 0, 0, 0, 0, 0, 0, &q))
        return 0;
    dos_ft(q.dx, q.cx, ft);
    if (c) { c[0] = ft[0]; c[1] = ft[1]; }
    if (a) { a[0] = ft[0]; a[1] = ft[1]; }
    if (w) { w[0] = ft[0]; w[1] = ft[1]; }
    return 1;
}

u32 W32API SetFileTime(u32 h, const u32 *c, const u32 *a, const u32 *w)
{
    u32 d = dos_handle(h), lft[2];
    u16 date, time;
    (void)c, (void)a;
    if (d == 0xFFFFFFFFu) {
        SetLastError(5);                /* (3.1's: access denied) */
        return 0;
    }
    if (!w)
        return 1;
    FileTimeToLocalFileTime(w, lft);
    if (!FileTimeToDosDateTime(lft, &date, &time))
        return 0;
    return dos(0x5701, (u16)d, time, date, 0, 0, 0, 0, 0, 0);
}

/* BY_HANDLE_FILE_INFORMATION */
u32 W32API GetFileInformationByHandle(u32 h, u32 *bi)
{
    u32 ft[2];
    if (!bi)
        return 0;
    mzero(bi, 52);
    if (!GetFileTime(h, ft, 0, 0))
        return 0;
    bi[0] = 0x20;                       /* FILE_ATTRIBUTE_ARCHIVE (UNVERIFIED) */
    bi[1] = bi[3] = bi[5] = ft[0];
    bi[2] = bi[4] = bi[6] = ft[1];
    bi[8] = 0;
    bi[9] = GetFileSize(h, &bi[8]);
    bi[10] = 1;
    return 1;
}

/* ---- finding files ---- */

typedef struct {
    u32 magic;
    u8 dta[64];
} FIND;
#define FIND_MAGIC 0x444E4946u

/* WIN32_FIND_DATA from a DOS DTA (attr 15h, time 16h, date 18h, size 1Ah,
   name 1Eh) */
static void find_out(u32 *fd, const u8 *dta)
{
    u32 ft[2];
    mzero(fd, 320);
    fd[0] = dta[0x15] ? dta[0x15] : 0x80;   /* FILE_ATTRIBUTE_NORMAL */
    dos_ft(*(const u16 *)(dta + 0x18), *(const u16 *)(dta + 0x16), ft);
    fd[1] = fd[3] = fd[5] = ft[0];
    fd[2] = fd[4] = fd[6] = ft[1];
    fd[8] = *(const u32 *)(dta + 0x1A);
    scpy((char *)&fd[11], (const char *)dta + 0x1E, 13);
}

u32 W32API FindFirstFileA(const char *pat, u32 *fd)
{
    char p[264];
    u32 n;
    FIND *f;
    if (!pat || !fd || !pat[0]) {
        SetLastError(pat && fd ? 2 : 87);   /* ("": not found, 3.1's) */
        return 0xFFFFFFFFu;
    }
    scpy(p, pat, sizeof p - 4);
    n = slen(p);
    /* "*" is every file to Win32, only those with no extension to DOS */
    if (n && p[n - 1] == '*' && (n == 1 || p[n - 2] == '\\' || p[n - 2] == ':'))
        scpy(p + n, ".*", 3);
    f = (FIND *)HeapAlloc(GetProcessHeap(), 8, sizeof *f);
    if (!f)
        return 0xFFFFFFFFu;
    if (!dos(0x4E00, 0, 0x37, 0, 1 | 8, p, slen(p) + 1, f->dta, 64, 0)) {
        HeapFree(GetProcessHeap(), 0, f);
        if (GetLastError() == 18)       /* no more files: not found */
            SetLastError(2);
        return 0xFFFFFFFFu;
    }
    f->magic = FIND_MAGIC;
    find_out(fd, f->dta);
    return (u32)f;
}

u32 W32API FindNextFileA(u32 h, u32 *fd)
{
    FIND *f = (FIND *)h;
    if (!f || IsBadReadPtr(f, sizeof *f) || f->magic != FIND_MAGIC || !fd) {
        SetLastError(6);
        return 0;
    }
    if (!dos(0x4F00, 0, 0, 0, 8, 0, 0, f->dta, 64, 0))
        return 0;
    find_out(fd, f->dta);
    return 1;
}

u32 W32API FindClose(u32 h)
{
    FIND *f = (FIND *)h;
    if (!f || IsBadReadPtr(f, sizeof *f) || f->magic != FIND_MAGIC)
        return 0;                       /* (no error set: 3.1's, W32ALL) */
    f->magic = 0;
    HeapFree(GetProcessHeap(), 0, f);
    return 1;
}

/* ---- drives, paths ---- */

static u32 krnl16(const char *name, u32 *cache)
{
    if (!*cache)
        *cache = W32S_GetProc16("KERNEL", name);
    return *cache;
}

static u32 call16w(u32 proc, u32 w)
{
    u16 a[1];
    a[0] = (u16)w;
    return W32S_Call16(proc, 1, a);
}

/* the drive of a root ("C:\"), or the current one; 0 is A */
static u32 root_drive(const char *root)
{
    char cur[264];
    if (root && root[0] && root[1] == ':')
        return (u32)(upc(root[0]) - 'A');
    if (GetCurrentDirectoryA(sizeof cur, cur) && cur[1] == ':')
        return (u32)(upc(cur[0]) - 'A');
    return 2;
}

u32 W32API GetDriveTypeA(const char *root)
{
    static u32 f;
    u32 d = root_drive(root), t;
    if (root && !root[0])
        return 0;                       /* DRIVE_UNKNOWN ("": 3.1's) */
    if (d > 25)
        return 1;                       /* DRIVE_NO_ROOT_DIR */
    t = call16w(krnl16("GETDRIVETYPE", &f), d) & 0xFFFFu;
    return t ? t : 1;
}

u32 W32API GetLogicalDrives(void)
{
    static u32 f;
    u32 d, m = 0;
    for (d = 0; d < 26; d++)
        if (call16w(krnl16("GETDRIVETYPE", &f), d) & 0xFFFFu)
            m |= 1u << d;
    return m;
}

u32 W32API GetDiskFreeSpaceA(const char *root, u32 *spc, u32 *bps, u32 *nfree, u32 *total)
{
    struct w16_dosreq q;
    if (!dos(0x3600, 0, 0, (u16)(root_drive(root) + 1), 0, 0, 0, 0, 0, &q))
        return 0;
    if (q.ax == 0xFFFF) {
        SetLastError(15);               /* ERROR_INVALID_DRIVE */
        return 0;
    }
    if (spc) *spc = q.ax;
    if (bps) *bps = q.cx;
    if (nfree) *nfree = q.bx;
    if (total) *total = q.dx;
    return 1;
}

u32 W32API GetVolumeInformationA(const char *root, char *name, u32 nn, u32 *serial,
                                 u32 *maxlen, u32 *flags, char *fs, u32 nfs)
{
    char pat[8];
    u8 dta[64], mid[26];
    u32 d = root_drive(root);
    pat[0] = (char)('A' + d);
    scpy(pat + 1, ":\\*.*", 6);
    if (name && nn) {
        name[0] = 0;
        if (!dos(0x4E00, 0, 8, 0, 1 | 8, pat, 7, dta, 64, 0))
            return 0;                   /* no label: 3.1's fails with the search's error */
        if (dta[0x15] & 8) {
            u32 i, k = 0;
            for (i = 0; dta[0x1E + i] && k + 1 < nn; i++)
                if (dta[0x1E + i] != '.')
                    name[k++] = (char)dta[0x1E + i];
            name[k] = 0;
        }
    }
    if (serial) {
        mzero(mid, sizeof mid);
        *serial = dos(0x6900, (u16)(d + 1), 0, 0, 1, mid, sizeof mid, 0, 0, 0)
                  ? *(u32 *)(mid + 2) : 0;
    }
    if (maxlen)
        *maxlen = 12;
    if (flags)
        *flags = 0;
    if (fs && nfs)
        scpy(fs, "FAT", nfs);
    return 1;
}

static int is_sep(char c)
{
    return c == '\\' || c == '/';
}

u32 W32API GetFullPathNameA(const char *name, u32 n, char *buf, char **filepart)
{
    char out[264], cwd[264];
    u32 len, i;
    if (!name || !name[0])
        return 0;                       /* (no error set: 3.1's) */
    if (name[0] && name[1] == ':' && is_sep(name[2])) {
        scpy(out, name, sizeof out);
    } else if (is_sep(name[0]) && is_sep(name[1])) {
        scpy(out, name, sizeof out);    /* UNC */
    } else {
        u32 drive = name[1] == ':' ? (u32)(upc(name[0]) - 'A') : root_drive(0);
        const char *rest = name[1] == ':' ? name + 2 : name;
        struct w16_dosreq q;
        cwd[0] = (char)('A' + drive);
        cwd[1] = ':';
        cwd[2] = '\\';
        cwd[3] = 0;
        if (!is_sep(rest[0])) {
            if (!dos(0x4700, 0, 0, (u16)(drive + 1), 2, cwd + 3, 64, 0, 0, &q))
                cwd[3] = 0;
            len = slen(cwd);
            if (len > 3)
                cwd[len++] = '\\';
            cwd[len] = 0;
        } else {
            rest++;
        }
        scpy(out, cwd, sizeof out);
        len = slen(out);
        scpy(out + len, rest, sizeof out - len);
    }
    /* "." and ".." taken out, separators made backslashes */
    {
        char t[264];
        u32 k = 0, start = (out[1] == ':') ? 3 : 2;
        for (i = 0; out[i]; i++)
            if (out[i] == '/')
                out[i] = '\\';
        mcpy(t, out, start);
        k = start;
        i = start;
        while (out[i]) {
            u32 j = i;
            while (out[j] && out[j] != '\\')
                j++;
            if (j - i == 1 && out[i] == '.') {
                /* nothing */
            } else if (j - i == 2 && out[i] == '.' && out[i + 1] == '.') {
                if (k > start) {
                    k--;
                    while (k > start && t[k - 1] != '\\')
                        k--;
                }
            } else if (j > i) {
                mcpy(t + k, out + i, j - i);
                k += j - i;
                if (out[j])
                    t[k++] = '\\';
            }
            i = out[j] ? j + 1 : j;
        }
        if (k > start && t[k - 1] == '\\' && !(name[slen(name) - 1] == '\\'))
            k--;
        t[k] = 0;
        scpy(out, t, sizeof out);
    }
    len = slen(out);
    if (!buf || len + 1 > n)
        return len + 1;
    mcpy(buf, out, len + 1);
    if (filepart) {
        char *p = buf + len;
        while (p > buf && p[-1] != '\\')
            p--;
        *filepart = *p ? p : 0;
    }
    return len;
}

u32 W32API GetShortPathNameA(const char *l, char *s, u32 n)
{
    u32 len = slen(l);
    if (!l) {
        SetLastError(87);
        return 0;
    }
    if (!s || len + 1 > n) {
        SetLastError(122);              /* ERROR_INSUFFICIENT_BUFFER (3.1's) */
        return len + 1;
    }
    mcpy(s, l, len + 1);
    return len;
}

u32 W32API GetTempPathA(u32 n, char *buf)
{
    char t[264];
    u32 len, err = GetLastError();
    if (!GetEnvironmentVariableA("TMP", t, sizeof t) &&
        !GetEnvironmentVariableA("TEMP", t, sizeof t) &&
        !GetCurrentDirectoryA(sizeof t, t))
        scpy(t, "C:\\", sizeof t);
    SetLastError(err);
    len = slen(t);
    if (len && t[len - 1] != '\\' && len < sizeof t - 1) {
        t[len++] = '\\';
        t[len] = 0;
    }
    if (!buf || len + 1 > n)
        return len + 1;
    mcpy(buf, t, len + 1);
    return len;
}

u32 W32API GetTempFileNameA(const char *dir, const char *prefix, u32 unique, char *buf)
{
    u32 n, u, tries;
    if (!dir || !buf) {
        SetLastError(87);
        return 0;
    }
    u = unique ? unique & 0xFFFFu : (GetTickCount() & 0xFFFFu);
    for (tries = 0; tries < 0x10000u; tries++) {
        u32 i, k;
        if (!u)
            u = 1;
        scpy(buf, dir, 260);
        n = slen(buf);
        if (n && buf[n - 1] != '\\')
            buf[n++] = '\\';
        for (i = 0; i < 3 && prefix && prefix[i]; i++)
            buf[n++] = prefix[i];
        for (k = 0; k < 4; k++)
            buf[n++] = "0123456789ABCDEF"[(u >> (12 - 4 * k)) & 15];
        scpy(buf + n, ".TMP", 5);
        if (unique)
            return u;
        {
            u32 h = CreateFileA(buf, 0x40000000u, 0, 0, 1 /* CREATE_NEW */, 0x80, 0);
            if (h != INVALID_HANDLE_VAL) {
                CloseHandle(h);
                return u;
            }
        }
        u = (u + 1) & 0xFFFFu;
    }
    return 0;
}

static int file_there(const char *p)
{
    return GetFileAttributesA(p) != 0xFFFFFFFFu;
}

u32 W32API SearchPathA(const char *path, const char *file, const char *ext, u32 n, char *buf,
                       char **filepart)
{
    char cand[264], dirs[1024];
    u32 i, j, len, extl;
    if (!file) {
        SetLastError(87);
        return 0;
    }
    extl = 0;
    if (ext) {
        const char *p = file;
        int has = 0;
        for (; *p; p++)
            if (*p == '.')
                has = 1;
            else if (*p == '\\')
                has = 0;
        if (!has)
            extl = slen(ext);
    }
    if (path) {
        scpy(dirs, path, sizeof dirs);
    } else {
        /* the program's directory, the current one, SYSTEM, Windows, PATH */
        char t[264];
        u32 k = 0;
        dirs[0] = 0;
        if (GetModuleFileNameA(0, t, sizeof t)) {
            u32 cut = slen(t);
            while (cut && t[cut - 1] != '\\')
                cut--;
            t[cut ? cut - 1 : 0] = 0;
            scpy(dirs, t, sizeof dirs);
            k = slen(dirs);
            dirs[k++] = ';';
        }
        dirs[k++] = '.';
        dirs[k++] = ';';
        k += GetSystemDirectoryA(dirs + k, sizeof dirs - k - 1);
        dirs[k++] = ';';
        k += GetWindowsDirectoryA(dirs + k, sizeof dirs - k - 1);
        dirs[k++] = ';';
        dirs[k] = 0;
        GetEnvironmentVariableA("PATH", dirs + k, sizeof dirs - k);
    }
    if (file[0] && (file[1] == ':' || is_sep(file[0]))) {
        dirs[0] = 0;
        scpy(cand, file, sizeof cand - extl);
        if (extl)
            scpy(cand + slen(cand), ext, extl + 1);
        if (file_there(cand))
            return GetFullPathNameA(cand, n, buf, filepart);
        SetLastError(2);
        return 0;
    }
    for (i = 0; dirs[i];) {
        j = i;
        while (dirs[j] && dirs[j] != ';')
            j++;
        len = j - i;
        if (len && len < 200) {
            mcpy(cand, dirs + i, len);
            if (cand[len - 1] != '\\')
                cand[len++] = '\\';
            scpy(cand + len, file, sizeof cand - len - extl);
            if (extl)
                scpy(cand + slen(cand), ext, extl + 1);
            if (file_there(cand))
                return GetFullPathNameA(cand, n, buf, filepart);
        }
        i = dirs[j] ? j + 1 : j;
    }
    SetLastError(2);
    return 0;
}

u32 W32API CopyFileA(const char *from, const char *to, u32 fail_if_exists)
{
    u32 a, b, got, put, ok = 1, ft[2];
    static u8 buf[4096];
    a = CreateFileA(from, 0x80000000u, 1, 0, 3, 0x80, 0);
    if (a == INVALID_HANDLE_VAL)
        return 0;
    b = CreateFileA(to, 0x40000000u, 0, 0, fail_if_exists ? 1 : 2, 0x80, 0);
    if (b == INVALID_HANDLE_VAL) {
        CloseHandle(a);
        return 0;
    }
    for (;;) {
        if (!ReadFile(a, buf, sizeof buf, &got, 0)) {
            ok = 0;
            break;
        }
        if (!got)
            break;
        if (!WriteFile(b, buf, got, &put, 0) || put != got) {
            ok = 0;
            break;
        }
    }
    if (ok && GetFileTime(a, 0, 0, ft))
        SetFileTime(b, 0, 0, ft);
    CloseHandle(a);
    CloseHandle(b);
    return ok;
}

/* ---- the 16-bit file API ---- */

u32 W32API _lopen(const char *path, u32 mode)
{
    static const u32 acc[3] = { 0x80000000u, 0x40000000u, 0xC0000000u };
    u32 h = CreateFileA(path, acc[(mode & 3) < 3 ? mode & 3 : 0], 3, 0, 3, 0x80, 0);
    return h;
}

u32 W32API _lcreat(const char *path, u32 attr)
{
    return CreateFileA(path, 0xC0000000u, 0, 0, 2, attr ? attr & 0x27 : 0x80, 0);
}

u32 W32API _lclose(u32 h)
{
    return CloseHandle(h) ? 0 : 0xFFFFFFFFu;
}

u32 W32API _lread(u32 h, void *buf, u32 n)
{
    u32 got;
    return ReadFile(h, buf, n, &got, 0) ? got : 0xFFFFFFFFu;
}

u32 W32API _hread(u32 h, void *buf, u32 n)
{
    return _lread(h, buf, n);
}

u32 W32API _lwrite(u32 h, const void *buf, u32 n)
{
    u32 put;
    if (!n)
        return SetEndOfFile(h) ? 0 : 0xFFFFFFFFu;
    return WriteFile(h, buf, n, &put, 0) ? put : 0xFFFFFFFFu;
}

u32 W32API _hwrite(u32 h, const void *buf, u32 n)
{
    return _lwrite(h, buf, n);
}

u32 W32API _llseek(u32 h, s32 off, u32 origin)
{
    return SetFilePointer(h, off, 0, origin);
}

u32 W32API SetHandleCount(u32 n)
{
    return n;
}

/* OFSTRUCT is the same in 16 bits; the DOS handle becomes a Win32 one */
u32 W32API OpenFile(const char *path, u8 *of, u32 style)
{
    static u32 f;
    u16 a[5];
    u32 p, po, r;
    if (!path || !of)
        return 0xFFFFFFFFu;
    if (!f)
        f = krnl16("OPENFILE", &f);
    p = W32S_Ptr16(path, slen(path) + 1);
    po = W32S_Ptr16(of, 136);
    a[0] = (u16)(p >> 16); a[1] = (u16)p;
    a[2] = (u16)(po >> 16); a[3] = (u16)po;
    a[4] = (u16)style;
    r = W32S_Call16(f, 5, a) & 0xFFFFu;
    W32S_FreePtr16(p);
    W32S_FreePtr16(po);
    if (r == 0xFFFFu) {
        SetLastError(*(u16 *)(of + 2));
        return 0xFFFFFFFFu;
    }
    /* OF_EXIST, OF_PARSE, OF_DELETE: no file left open */
    if (style & 0x4300u)
        return r;
    return handle_alloc(HND_FILE, w32s_cur_proc ? w32s_cur_proc->pid : 0, r,
                        (style & 3) == 1 ? 0x40000000u : (style & 3) == 2 ? 0xC0000000u
                                                                          : 0x80000000u, 0);
}

/* ---- profiles: whole sections (none in 3.1: key by key) ---- */

static u32 get_section(const char *app, char *buf, u32 n, const char *file)
{
    char *keys;
    u32 k, o = 0, kl;
    /* (3.1's: an empty file name 0 and no error; an empty section 57h) */
    if (file && !file[0])
        return 0;
    if (!app || !app[0]) {
        SetLastError(87);
        return 0;
    }
    if (!buf || n < 2)
        return 0;
    keys = (char *)HeapAlloc(GetProcessHeap(), 8, 4096);
    if (!keys)
        return 0;
    if (file)
        GetPrivateProfileStringA(app, 0, "", keys, 4096, file);
    else
        GetProfileStringA(app, 0, "", keys, 4096);
    for (k = 0; keys[k]; k += kl + 1) {
        char val[256];
        u32 vl;
        kl = slen(keys + k);
        if (file)
            GetPrivateProfileStringA(app, keys + k, "", val, sizeof val, file);
        else
            GetProfileStringA(app, keys + k, "", val, sizeof val);
        vl = slen(val);
        if (o + kl + 1 + vl + 2 > n)
            break;
        mcpy(buf + o, keys + k, kl);
        o += kl;
        buf[o++] = '=';
        mcpy(buf + o, val, vl);
        o += vl;
        buf[o++] = 0;
    }
    buf[o] = 0;
    HeapFree(GetProcessHeap(), 0, keys);
    return o;
}

u32 W32API GetProfileSectionA(const char *app, char *buf, u32 n)
{
    return get_section(app, buf, n, 0);
}

u32 W32API GetPrivateProfileSectionA(const char *app, char *buf, u32 n, const char *file)
{
    return get_section(app, buf, n, file);
}

static u32 put_section(const char *app, const char *s, const char *file)
{
    /* (3.1's: an empty file name 57h; an empty section TRUE, nothing written) */
    if (file && !file[0]) {
        SetLastError(87);
        return 0;
    }
    if (!app || !app[0])
        return 1;
    if (file)
        WritePrivateProfileStringA(app, 0, 0, file);
    else
        WriteProfileStringA(app, 0, 0);
    while (s && *s) {
        char key[128];
        u32 i = 0;
        while (s[i] && s[i] != '=' && i < 127) {
            key[i] = s[i];
            i++;
        }
        key[i] = 0;
        if (s[i] == '=') {
            if (file)
                WritePrivateProfileStringA(app, key, s + i + 1, file);
            else
                WriteProfileStringA(app, key, s + i + 1);
        }
        s += slen(s) + 1;
    }
    return 1;
}

u32 W32API WriteProfileSectionA(const char *app, const char *s)
{
    return put_section(app, s, 0);
}

u32 W32API WritePrivateProfileSectionA(const char *app, const char *s, const char *file)
{
    return put_section(app, s, file);
}

/* ---- locales: Win32s 1.30c's 45 (tools/nls/w32nl.txt, observed on 3.1 by
   W32NL: every value GetLocaleInfoA gives; tools/mknls.py makes the
   tables), the user's default 0409h with WIN.INI [intl]'s values over its
   own unless LOCALE_NOUSEROVERRIDE ---- */

#include "nlsdata.h"

#define LC_USER 0x409u

/* the [intl] key over a value of the user's default locale */
typedef struct { u16 type; const char *key; } LCKEY;
static const LCKEY lckeys[] = {
    { 0x05, "iCountry" }, { 0x06, "sCountry" }, { 0x0C, "sList" }, { 0x0D, "iMeasure" },
    { 0x0E, "sDecimal" }, { 0x0F, "sThousand" }, { 0x11, "iDigits" }, { 0x12, "iLzero" },
    { 0x14, "sCurrency" }, { 0x16, "sDecimal" }, { 0x17, "sThousand" }, { 0x19, "iCurrDigits" },
    { 0x1B, "iCurrency" }, { 0x1C, "iNegCurr" }, { 0x1D, "sDate" }, { 0x1E, "sTime" },
    { 0x1F, "sShortDate" }, { 0x20, "sLongDate" }, { 0x21, "iDate" }, { 0x22, "iDate" },
    { 0x23, "iTime" }, { 0x25, "iTLZero" }, { 0x28, "s1159" }, { 0x29, "s2359" }, { 0, 0 }
};

/* LOCALE_USER_DEFAULT, LOCALE_SYSTEM_DEFAULT and 0 are the user's */
static u32 lc_resolve(u32 lcid)
{
    lcid &= 0xFFFFu;
    return (lcid == 0 || lcid == 0x400 || lcid == 0x800) ? LC_USER : lcid;
}

static int lc_index(u32 lcid)
{
    int i;
    lcid = lc_resolve(lcid);
    for (i = 0; i < NLS_N; i++)
        if (nls_lcid[i] == lcid)
            return i;
    return -1;
}

/* a locale's own value (0: none) */
static const char *lc_table(u32 lcid, u32 type)
{
    int i = lc_index(lcid), k;
    if (i < 0)
        return 0;
    for (k = nls_first[i]; k < nls_first[i + 1]; k++)
        if (nls_type[k] == type)
            return nls_pool + nls_off[k];
    return 0;
}

static void lc_value(u32 lcid, u32 type, char *v, u32 cap)
{
    const char *t;
    const LCKEY *e;
    int over = !(type & 0x80000000u) && lc_resolve(lcid) == LC_USER;
    type &= 0x7FFFFFFFu;                /* LOCALE_NOUSEROVERRIDE */
    v[0] = 0;
    t = lc_table(lcid, type);
    if (!t) {
        SetLastError(1004);             /* ERROR_INVALID_FLAGS */
        return;
    }
    scpy(v, t, cap);
    if (!over)
        return;
    for (e = lckeys; e->key; e++)
        if (e->type == type) {
            GetProfileStringA("intl", e->key, t, v, cap);
            return;
        }
    if (type == 0x1003) {               /* LOCALE_STIMEFORMAT from iTime, sTime, iTLZero */
        char sep[4], z[4], h[4];
        GetProfileStringA("intl", "sTime", ":", sep, sizeof sep);
        GetProfileStringA("intl", "iTLZero", "0", z, sizeof z);
        GetProfileStringA("intl", "iTime", "0", h, sizeof h);
        scpy(v, h[0] == '1' ? (z[0] == '1' ? "HH" : "H") : (z[0] == '1' ? "hh" : "h"), cap);
        scpy(v + slen(v), sep, cap - slen(v));
        scpy(v + slen(v), "mm", cap - slen(v));
        scpy(v + slen(v), sep, cap - slen(v));
        scpy(v + slen(v), h[0] == '1' ? "ss" : "ss tt", cap - slen(v));
    }
}

static int lcid_ok(u32 lcid)
{
    return (lcid & 0xFFFFu) && lc_index(lcid) >= 0;      /* (0: 57h on 3.1) */
}

u32 W32API GetSystemDefaultLCID(void) { return 0x409; }
u32 W32API GetUserDefaultLCID(void) { return 0x409; }
u32 W32API GetThreadLocale(void) { return 0x409; }
u32 W32API GetSystemDefaultLangID(void) { return 0x409; }
u32 W32API GetUserDefaultLangID(void) { return 0x409; }
u32 W32API GetACP(void) { return 1252; }

u32 W32API GetOEMCP(void)
{
    struct w16_dosreq q;
    if (dos(0x6601, 0, 0, 0, 0, 0, 0, 0, 0, &q) && q.bx)
        return q.bx;
    return 437;
}

u32 W32API ConvertDefaultLocale(u32 lcid)
{
    return (lcid == 0x400 || lcid == 0x800 || lcid == 0) ? 0x409 : lcid;
}

/* a locale of the table itself (3.1's, W32NL: not 0400h or 0800h, which
   the other functions take for the user's) */
u32 W32API IsValidLocale(u32 lcid, u32 flags)
{
    int i;
    (void)flags;
    for (i = 0; i < NLS_N; i++)
        if (nls_lcid[i] == lcid)
            return 1;
    return 0;
}

u32 W32API IsValidCodePage(u32 cp)
{
    static const u16 ok[] = { 437, 850, 852, 855, 857, 860, 861, 863, 865, 866, 869, 1250,
                              1251, 1252, 1253, 1254, 10000, 0 };
    u32 i;
    for (i = 0; ok[i]; i++)
        if (ok[i] == cp)
            return 1;
    return 0;
}

/* CPINFO: MaxCharSize, DefaultChar[2], LeadByte[12] */
u32 W32API GetCPInfo(u32 cp, u8 *info)
{
    if (!info || !IsValidCodePage(cp == 0 ? 1252 : cp == 1 ? GetOEMCP() : cp)) {
        SetLastError(87);
        return 0;
    }
    mzero(info, 18);
    *(u32 *)info = 1;
    info[4] = '?';
    return 1;
}

u32 W32API GetLocaleInfoA(u32 lcid, u32 type, char *buf, u32 n)
{
    char v[128];
    if (lcid && !lcid_ok(lcid)) {       /* (0 taken: 3.1's) */
        SetLastError(87);
        return 0;
    }
    SetLastError(0);
    lc_value(lcid, type, v, sizeof v);
    if (!v[0] && GetLastError())
        return 0;
    return put_str(buf, n, v);
}

/* SetLocaleInfo: the values WIN.INI [intl] keeps */
u32 W32API SetLocaleInfoA(u32 lcid, u32 type, const char *data)
{
    const LCKEY *e;
    (void)lcid;
    for (e = lckeys; e->key; e++)
        if (e->type == type)
            return WriteProfileStringA("intl", e->key, data);
    SetLastError(1004);
    return 0;
}

u32 W32API SetLocaleInfoW(u32 lcid, u32 type, const u16 *data)
{
    char a[128];
    u32 i;
    for (i = 0; data && data[i] && i < 127; i++)
        a[i] = (char)data[i];
    a[i] = 0;
    return SetLocaleInfoA(lcid, type, a);
}

/* a picture string's output (d, M, y, g; h, H, m, s, t; 'quoted') */
static u32 picture(u32 lcid, const char *f, const u16 *st, char *out, u32 cap, int is_time, u32 flags)
{
    u32 o = 0, n;
    char am[16], pm[16], num[8], name[64];
    int day = 0;                        /* a day's number written: a month after it genitive */
    lc_value(lcid, 0x28 | (flags & 0x80000000u), am, sizeof am);
    lc_value(lcid, 0x29 | (flags & 0x80000000u), pm, sizeof pm);
#define OUT(c) do { if (o + 1 < cap) out[o] = (char)(c); o++; } while (0)
    while (*f) {
        char c = *f;
        const char *s = 0;
        if (c == '\'') {
            for (f++; *f && *f != '\''; f++)
                OUT(*f);
            if (*f)
                f++;
            continue;
        }
        for (n = 0; f[n] == c; n++)
            ;
        num[0] = 0;
        if (!is_time && c == 'd') {
            if (n >= 3) {
                /* (the day's name, or its abbreviation: the locale's) */
                lc_value(lcid, (n >= 4 ? 0x2A : 0x31) + (st[2] + 6) % 7, name, sizeof name);
                s = name;
            }
            else { num[0] = (char)('0' + st[3] / 10); num[1] = (char)('0' + st[3] % 10); num[2] = 0;
                   s = (n == 1 && st[3] < 10) ? num + 1 : num; day = 1; }
        } else if (!is_time && c == 'M') {
            if (n >= 3) {
                /* after a day's number, the genitive where the locale has one
                   (3.1's Polish and Russian, W32NL: "15 grudnia" but
                   "grudzie\xF1 15"; tools/nls types E001h..E00Ch) */
                const char *g = n >= 4 && day ? lc_table(lcid, 0xE000u + st[1]) : 0;
                if (g)
                    scpy(name, g, sizeof name);
                else
                    lc_value(lcid, (n >= 4 ? 0x38 : 0x44) + st[1] - 1, name, sizeof name);
                s = name;
            }
            else { num[0] = (char)('0' + st[1] / 10); num[1] = (char)('0' + st[1] % 10); num[2] = 0;
                   s = (n == 1 && st[1] < 10) ? num + 1 : num; }
        } else if (!is_time && c == 'y') {
            u32 y = st[0];
            if (n >= 3) { num[0] = (char)('0' + y / 1000); num[1] = (char)('0' + y / 100 % 10);
                          num[2] = (char)('0' + y / 10 % 10); num[3] = (char)('0' + y % 10); num[4] = 0; }
            else { num[0] = (char)('0' + y / 10 % 10); num[1] = (char)('0' + y % 10); num[2] = 0;
                   if (n == 1 && y % 100 < 10) { num[0] = num[1]; num[1] = 0; } }
            s = num;
        } else if (!is_time && c == 'g') {
            s = "A.D.";
        } else if (is_time && (c == 'h' || c == 'H' || c == 'm' || c == 's')) {
            u32 v = c == 'h' ? (st[4] % 12 ? st[4] % 12 : 12) : c == 'H' ? st[4]
                  : c == 'm' ? st[5] : st[6];
            if ((c == 'm' && (flags & 1)) || (c == 's' && (flags & 3))) {
                /* TIME_NOMINUTESORSECONDS, TIME_NOSECONDS: and the separator before */
                while (o && out[o - 1] != ' ' && !((out[o - 1] >= '0' && out[o - 1] <= '9')))
                    o--;
                f += n;
                continue;
            }
            num[0] = (char)('0' + v / 10);
            num[1] = (char)('0' + v % 10);
            num[2] = 0;
            s = (n == 1 && v < 10) ? num + 1 : num;
        } else if (is_time && c == 't') {
            if (flags & 4) {            /* TIME_NOTIMEMARKER */
                while (o && out[o - 1] == ' ')
                    o--;
                f += n;
                continue;
            }
            scpy(num, st[4] < 12 ? am : pm, sizeof num);
            if (n == 1)
                num[1] = 0;
            s = num;
        }
        if (s) {
            while (*s)
                OUT(*s++);
            f += n;
        } else {
            OUT(c);
            f++;
        }
    }
#undef OUT
    if (o < cap)
        out[o] = 0;
    else if (cap)
        out[cap - 1] = 0;
    return o + 1;
}

static u32 fmt_out(char *buf, u32 n, const char *s, u32 len)
{
    if (!n)
        return len;
    if (len > n) {
        SetLastError(122);
        return 0;
    }
    mcpy(buf, s, len);
    return len;
}

u32 W32API GetDateFormatA(u32 lcid, u32 flags, const u16 *st, const char *fmt, char *buf, u32 n)
{
    u16 now[8];
    char f[80], out[160];
    u32 len;
    if (!lcid_ok(lcid)) {
        SetLastError(87);
        return 0;
    }
    if (!st) {
        GetLocalTime(now);
        st = now;
    }
    if (!fmt) {
        lc_value(lcid, ((flags & 2) ? 0x20 : 0x1F) | (flags & 0x80000000u), f, sizeof f);
        fmt = f;
    }
    len = picture(lcid, fmt, st, out, sizeof out, 0, flags & 0x80000000u);
    return fmt_out(buf, n, out, len);
}

u32 W32API GetTimeFormatA(u32 lcid, u32 flags, const u16 *st, const char *fmt, char *buf, u32 n)
{
    u16 now[8];
    char f[80], out[160];
    u32 len;
    if (lcid && !lcid_ok(lcid)) {       /* (0 taken: 3.1's) */
        SetLastError(87);
        return 0;
    }
    if (!st) {
        GetLocalTime(now);
        st = now;
    }
    if (!fmt) {
        lc_value(lcid, 0x1003 | (flags & 0x80000000u), f, sizeof f);
        fmt = f;
    }
    if (flags & 8) {                    /* TIME_FORCE24HOURFORMAT */
        u32 i;
        scpy(f, fmt, sizeof f);
        for (i = 0; f[i]; i++)
            if (f[i] == 'h')
                f[i] = 'H';
        fmt = f;
        flags |= 4;
    }
    len = picture(lcid, fmt, st, out, sizeof out, 1, flags);
    return fmt_out(buf, n, out, len);
}

/* a number ("-1234.5") in a locale's form: digits after the point, a
   leading zero, grouping by three, the separators, the negative form */
static u32 number(const char *v, u32 digits, u32 lzero, u32 grp, const char *dec, const char *thou,
                  char *out, u32 cap, int *neg)
{
    char ip[64], fp[32];
    u32 il = 0, fl = 0, i, o = 0, g;
    *neg = 0;
    if (*v == '-') {
        *neg = 1;
        v++;
    }
    while (*v >= '0' && *v <= '9' && il < 63)
        ip[il++] = *v++;
    if (*v == '.')
        for (v++; *v >= '0' && *v <= '9' && fl < 31; v++)
            fp[fl++] = *v;
    if (*v) {
        SetLastError(87);
        return 0;
    }
    /* rounded at the digits kept, half up (3.1's, W32NL: Spanish pesetas,
       no decimals, -1234567.891 as -1.234.568) */
    if (fl > digits && fp[digits] >= '5') {
        int k = (int)digits - 1;
        while (k >= 0 && fp[k] == '9')
            fp[k--] = '0';
        if (k >= 0)
            fp[k]++;
        else {
            k = (int)il - 1;
            while (k >= 0 && ip[k] == '9')
                ip[k--] = '0';
            if (k >= 0)
                ip[k]++;
            else if (il < 63) {
                mcpy(ip + 1, ip, il++);
                ip[0] = '1';
            }
        }
    }
    if (fl > digits)
        fl = digits;
    while (il > 1 && ip[0] == '0') {
        mcpy(ip, ip + 1, --il);
    }
    if (il == 1 && ip[0] == '0' && !lzero && digits)
        il = 0;
    for (i = 0; i < il; i++) {
        if (i && grp && (il - i) % grp == 0)
            for (g = 0; thou[g] && o + 1 < cap; g++)
                out[o++] = thou[g];
        if (o + 1 < cap)
            out[o++] = ip[i];
    }
    if (digits) {
        for (g = 0; dec[g] && o + 1 < cap; g++)
            out[o++] = dec[g];
        for (i = 0; i < digits && o + 1 < cap; i++)
            out[o++] = i < fl ? fp[i] : '0';
    }
    out[o] = 0;
    return o;
}

/* NUMBERFMT: NumDigits, LeadingZero, Grouping, lpDecimalSep, lpThousandSep, NegativeOrder */
u32 W32API GetNumberFormatA(u32 lcid, u32 flags, const char *v, const u32 *nf, char *buf, u32 n)
{
    char dec[8], thou[8], num[96], out[112], t[8];
    u32 digits, lz, order, len, grp;
    int neg;
    (void)flags;
    if (!v || !lcid_ok(lcid)) {
        SetLastError(87);
        return 0;
    }
    if (nf) {
        digits = nf[0];
        lz = nf[1];
        grp = nf[2];
        scpy(dec, (const char *)nf[3], sizeof dec);
        scpy(thou, (const char *)nf[4], sizeof thou);
        order = nf[5];
    } else {
        lc_value(lcid, 0x11 | (flags & 0x80000000u), t, sizeof t); digits = (u32)(t[0] - '0');
        lc_value(lcid, 0x12 | (flags & 0x80000000u), t, sizeof t); lz = (u32)(t[0] - '0');
        lc_value(lcid, 0x0E | (flags & 0x80000000u), dec, sizeof dec);
        lc_value(lcid, 0x0F | (flags & 0x80000000u), thou, sizeof thou);
        lc_value(lcid, 0x10 | (flags & 0x80000000u), t, sizeof t); grp = (u32)(t[0] - '0');
        lc_value(lcid, 0x1010 | (flags & 0x80000000u), t, sizeof t); order = (u32)(t[0] - '0');
    }
    if (!number(v, digits, lz, grp, dec, thou, num, sizeof num, &neg) && !num[0])
        return 0;
    if (!neg)
        scpy(out, num, sizeof out);
    else if (order == 0) { out[0] = '('; scpy(out + 1, num, sizeof out - 2); scpy(out + slen(out), ")", 2); }
    else if (order == 2) { scpy(out, "- ", 3); scpy(out + 2, num, sizeof out - 2); }
    else if (order == 3) { scpy(out, num, sizeof out - 2); scpy(out + slen(out), "-", 2); }
    else if (order == 4) { scpy(out, num, sizeof out - 3); scpy(out + slen(out), " -", 3); }
    else { out[0] = '-'; scpy(out + 1, num, sizeof out - 1); }
    len = slen(out) + 1;
    return fmt_out(buf, n, out, len);
}

/* CURRENCYFMT: NumDigits, LeadingZero, Grouping, lpDecimalSep, lpThousandSep,
   NegativeOrder, PositiveOrder, lpCurrencySymbol */
u32 W32API GetCurrencyFormatA(u32 lcid, u32 flags, const char *v, const u32 *cf, char *buf, u32 n)
{
    char dec[8], thou[8], sym[8], num[96], out[128], t[8];
    u32 digits, lz, neg_order, pos_order, len, grp;
    int neg;
    (void)flags;
    if (!v || !lcid_ok(lcid)) {
        SetLastError(87);
        return 0;
    }
    if (cf) {
        digits = cf[0]; lz = cf[1]; grp = cf[2];
        scpy(dec, (const char *)cf[3], sizeof dec);
        scpy(thou, (const char *)cf[4], sizeof thou);
        neg_order = cf[5]; pos_order = cf[6];
        scpy(sym, (const char *)cf[7], sizeof sym);
    } else {
        lc_value(lcid, 0x19 | (flags & 0x80000000u), t, sizeof t); digits = (u32)(t[0] - '0');
        lc_value(lcid, 0x12 | (flags & 0x80000000u), t, sizeof t); lz = (u32)(t[0] - '0');
        lc_value(lcid, 0x16 | (flags & 0x80000000u), dec, sizeof dec);
        lc_value(lcid, 0x17 | (flags & 0x80000000u), thou, sizeof thou);
        lc_value(lcid, 0x18 | (flags & 0x80000000u), t, sizeof t); grp = (u32)(t[0] - '0');
        lc_value(lcid, 0x1C | (flags & 0x80000000u), t, sizeof t); neg_order = (u32)(t[0] - '0');
        if (t[0] && t[1] >= '0' && t[1] <= '9') neg_order = neg_order * 10 + (u32)(t[1] - '0');
        lc_value(lcid, 0x1B | (flags & 0x80000000u), t, sizeof t); pos_order = (u32)(t[0] - '0');
        lc_value(lcid, 0x14 | (flags & 0x80000000u), sym, sizeof sym);
    }
    if (!number(v, digits, lz, grp, dec, thou, num, sizeof num, &neg) && !num[0])
        return 0;
    {
        /* the layouts: positive 0-3, negative 0-15 (Win32's, as 3.1's Win32s
           lays them out: W32NL); "n" the number, "$" the symbol */
        static const char *const pos[4] = { "$n", "n$", "$ n", "n $" };
        static const char *const negs[16] = { "($n)", "-$n", "$-n", "$n-", "(n$)", "-n$", "n-$", "n$-",
                                              "-n $", "-$ n", "n $-", "$ n-", "$ -n", "n- $", "($ n)",
                                              "(n $)" };
        const char *f = neg ? negs[neg_order < 16 ? neg_order : 0] : pos[pos_order < 4 ? pos_order : 0];
        u32 o = 0;
        for (; *f; f++) {
            const char *add = *f == 'n' ? num : *f == '$' ? sym : 0;
            if (add) {
                scpy(out + o, add, sizeof out - o);
                o = slen(out);
            } else if (o + 1 < sizeof out) {
                out[o++] = *f;
                out[o] = 0;
            }
        }
    }
    len = slen(out) + 1;
    return fmt_out(buf, n, out, len);
}

typedef u32 (__stdcall *STRPROC)(const char *);

u32 W32API EnumSystemLocalesA(u32 proc, u32 flags)
{
    int i;
    (void)flags;                        /* (all are installed: W32NL) */
    if (!proc) {
        SetLastError(87);
        return 0;
    }
    for (i = 0; i < NLS_N; i++) {
        static const char hex[] = "0123456789ABCDEF";
        char t[9];
        u32 k, v = nls_lcid[i];
        for (k = 0; k < 8; k++)
            t[k] = hex[(v >> (28 - 4 * k)) & 15];
        t[8] = 0;
        if (!((STRPROC)proc)(t))
            break;
    }
    return 1;
}

u32 W32API EnumSystemCodePagesA(u32 proc, u32 flags)
{
    static const char *const cps[] = { "1252", "437", "850", 0 };
    u32 i;
    if (!proc) {
        SetLastError(87);
        return 0;
    }
    for (i = 0; cps[i] && (!(flags & 1) || i == 0); i++)
        if (!((STRPROC)proc)(cps[i]))
            break;
    return 1;
}

u32 W32API EnumDateFormatsA(u32 proc, u32 lcid, u32 flags)
{
    char f[80];
    if (!proc || !lcid_ok(lcid)) {
        SetLastError(87);
        return 0;
    }
    lc_value(lcid, ((flags & 2) ? 0x20 : 0x1F) | (flags & 0x80000000u), f, sizeof f);
    ((STRPROC)proc)(f);
    return 1;
}

u32 W32API EnumTimeFormatsA(u32 proc, u32 lcid, u32 flags)
{
    char f[80];
    (void)flags;
    if (!proc || !lcid_ok(lcid)) {
        SetLastError(87);
        return 0;
    }
    lc_value(lcid, 0x1003 | (flags & 0x80000000u), f, sizeof f);
    ((STRPROC)proc)(f);
    return 1;
}

u32 W32API EnumCalendarInfoA(u32 proc, u32 lcid, u32 cal, u32 type)
{
    char v[80];
    (void)cal;
    if (!proc || !lcid_ok(lcid)) {
        SetLastError(87);
        return 0;
    }
    if (type == 1)                      /* CAL_ICALINTVALUE */
        scpy(v, "1", sizeof v);
    else if (type == 5 || type == 6)    /* CAL_SSHORTDATE, CAL_SLONGDATE */
        lc_value(lcid, type == 5 ? 0x1F : 0x20, v, sizeof v);
    else
        v[0] = 0;
    ((STRPROC)proc)(v);
    return 1;
}

/* ---- character types and comparisons (ANSI 1252, Latin-1) ---- */

static u32 ctype1(u32 c)
{
    u32 t = 0;
    if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7))
        t |= 0x101;                     /* C1_UPPER | C1_ALPHA */
    if ((c >= 'a' && c <= 'z') || (c >= 0xDF && c <= 0xFF && c != 0xF7))
        t |= 0x102;                     /* C1_LOWER | C1_ALPHA */
    if (c >= '0' && c <= '9')
        t |= 0x84;                      /* C1_DIGIT | C1_XDIGIT */
    if ((c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f'))
        t |= 0x80;
    if (c == ' ' || (c >= 9 && c <= 13) || c == 0xA0)
        t |= 8;                         /* C1_SPACE */
    if (c == ' ' || c == 9 || c == 0xA0)
        t |= 0x40;                      /* C1_BLANK */
    if (c < 32 || c == 127)
        t |= 0x20;                      /* C1_CNTRL */
    if (!t && c > 32)
        t |= 0x10;                      /* C1_PUNCT */
    return t;
}

static u32 ctype(u32 type, u32 c)
{
    u32 t1 = ctype1(c);
    if (type == 1)
        return t1;
    if (type == 2)                      /* CT_CTYPE2 */
        return (t1 & 0x100) ? 1 : (t1 & 4) ? 3 : (t1 & 8) ? 10 : (t1 & 0x10) ? 11 : 0;
    return 0;                           /* CT_CTYPE3 (UNVERIFIED) */
}

u32 W32API GetStringTypeA(u32 lcid, u32 type, const char *s, s32 n, u16 *out)
{
    s32 i;
    if (!s || !out || !lcid_ok(lcid) || (type != 1 && type != 2 && type != 4) || !n) {
        SetLastError(87);
        return 0;
    }
    if (n < 0)
        n = (s32)slen(s) + 1;
    for (i = 0; i < n; i++)
        out[i] = (u16)ctype(type, (u8)s[i]);
    return 1;
}

u32 W32API GetStringTypeExA(u32 lcid, u32 type, const char *s, s32 n, u16 *out)
{
    return GetStringTypeA(lcid, type, s, n, out);
}


static u32 lower1252(u32 c)
{
    return ctype1(c) & 1 ? c + 32 : c;
}

static u32 upper1252(u32 c)
{
    return (ctype1(c) & 2) && c != 0xDF && c != 0xFF ? c - 32 : c;
}

/* ---- sorting: Win32s 1.30c's sort keys (tools/nls/w32ns.txt, observed on
   3.1 by W32NS: every character's key in 0409h, each locale's that differ,
   its contractions; tools/mksort.py makes the tables). A string's key is
   its units' (a contraction of the locale, longest first, else a
   character): their main weights, then 01, their diacritic weights, 01,
   their case weights (each padded with 2 to its unit's weights, trailing
   2s dropped), 01 01, and in word sort the punctuation word sort leaves
   out of the main weights, each 80h | position (1-based x 4 + 3, 16 bits)
   and its weight; 00. A contraction is one only in lower case, with a
   capital first (case weight 12h) or all capitals (1Ah) ("cH" is two
   letters). CompareString compares keys; W32NL's 4725 comparisons and
   W32NS's keys are 3.1's ---- */

#include "nlssort.h"

static u32 sk_lower(u32 c)
{
    if ((c >= 0x41 && c <= 0x5A) || (c >= 0xC0 && c <= 0xDE && c != 0xD7))
        return c + 32;
    if (c == 0x8A || c == 0x8C || c == 0x8E)
        return c + 16;
    return c;
}

/* a character's key (length first) in a locale */
static const u8 *sk_char(u32 lcid, u32 c, int ss)
{
    int lo = 0, hi = SK_NOVER - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        u32 k = ((u32)sk_over[mid].lcid << 8) | sk_over[mid].c, want = (lcid << 8) | c;
        if (k == want)
            return sk_pool + (ss ? sk_over[mid].s : sk_over[mid].w);
        if (k < want)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return sk_pool + (ss ? sk_base_s[c] : sk_base_w[c]);
}

/* a key's sections: main, diacritics, case, extra, special (up to its 00) */
static void sk_sections(const u8 *k, const u8 **sec, u32 *len)
{
    u32 n = (u32)k[0] - 1, i, s = 0, start = 1;
    for (i = 1; i <= n; i++)
        if (k[i] == 1 && s < 4) {
            sec[s] = k + start;
            len[s++] = i - start;
            start = i + 1;
        }
    sec[s] = k + start;
    len[s] = n + 1 - start;
    while (++s < 5) {
        sec[s] = k + n + 1;
        len[s] = 0;
    }
}

/* Japanese half-width kana (code page 932's A6h-DDh): the vowel kana
   (B1h-B5h, a i u e o) each sounds in, for a long-vowel mark after it; 0
   for none (ﾝ) */
static u8 kana_vowel(u32 c)
{
    static const char v[] = "oaiueoauoua" "aiueoaiueoaiueoaiueoaiueoaiueoaiueoauoaiueoa";
    /* A6h ｦ, A7h-ABh ｧｨｩｪｫ, ACh-AEh ｬｭｮ, AFh ｯ, B0h ｰ; B1h-DCh the rows; DDh ﾝ */
    if (c >= 0xA6 && c <= 0xAF)
        return (u8)(0xB1 + (v[c - 0xA6] == 'a' ? 0 : v[c - 0xA6] == 'i' ? 1 : v[c - 0xA6] == 'u' ? 2
                                                    : v[c - 0xA6] == 'e' ? 3 : 4));
    if (c >= 0xB1 && c <= 0xDC) {
        char x = v[11 + (c - 0xB1)];
        return (u8)(0xB1 + (x == 'a' ? 0 : x == 'i' ? 1 : x == 'u' ? 2 : x == 'e' ? 3 : 4));
    }
    return 0;
}

/* the sort key of s (n characters) in lcid with flags (SORT_STRINGSORT,
   NORM_IGNORECASE, NORM_IGNORENONSPACE, NORM_IGNORESYMBOLS) into out (cap
   bytes); its length */
static u32 sortkey(u32 lcid, u32 flags, const u8 *s, u32 n, u8 *out, u32 cap)
{
    int ss = (flags & 0x1000) != 0;
    u8 *m = (u8 *)HeapAlloc(GetProcessHeap(), 0, n * 40 + 48), *d = m + n * 8 + 8, *c = d + n * 4 + 4,
       *sp = c + n * 4 + 4, *ex = sp + n * 8 + 8;
    u32 nm = 0, nd = 0, nc = 0, nsp = 0, nex = 0, i = 0, o = 0, k;
    /* Japanese (W32NS on 3.1): the kana's units, the long-vowel marks' places */
    u32 nkana = 0, units = 0, prevkana = 0, nsmall = 0;
    u8 small[64];                       /* each kana's: C4h a small one, else 2 */
    if (!m)
        return 0;
    lcid = lc_resolve(lcid);
    while (i < n) {
        const u8 *key = 0, *sec[5];
        u32 kl = 1, len[5], w, L;
        int casew = -1;
        for (L = 3; L >= 2 && !key; L--) {
            int j;
            if (i + L > n)
                continue;
            for (j = 0; j < SK_NCONTR; j++) {
                const char *t = sk_contr[j].t;
                u32 q, up = 0, ok = 1;
                if (sk_contr[j].lcid != lcid || slen(t) != L)
                    continue;
                for (q = 0; q < L; q++) {
                    if (sk_lower(s[i + q]) != (u8)t[q])
                        ok = 0;
                    if (sk_lower(s[i + q]) != s[i + q])
                        up |= 1u << q;
                }
                if (!ok)
                    continue;
                if (up == 0)
                    casew = 2;
                else if (up == 1)
                    casew = 0x12;
                else if (up == (1u << L) - 1)
                    casew = 0x1A;
                else
                    continue;
                key = sk_pool + (ss ? sk_contr[j].s : sk_contr[j].w);
                kl = L;
                break;
            }
        }
        if (!key) {
            if (!s[i]) {                /* (a NUL: nothing) */
                i++;
                continue;
            }
            if (lcid == 0x411 && prevkana && (s[i] == 0xDE || s[i] == 0xDF)) {
                /* a voiced mark: the kana before it voiced (03, 04) */
                if (nd)
                    d[nd - 1] = s[i] == 0xDE ? 3 : 4;
                i++;
                continue;
            }
            if (lcid == 0x411 && prevkana && s[i] == 0xB0) {
                /* a long-vowel mark: the vowel of the kana before it, and
                   its place among the extra weights (its unit + 2, 05) */
                const u8 *vk = sk_char(lcid, prevkana, ss);
                sk_sections(vk, sec, len);
                for (k = 0; k < len[0]; k++)
                    m[nm++] = sec[0][k];
                d[nd++] = 2;
                c[nc++] = 2;
                ex[nex++] = (u8)(units + 2);
                ex[nex++] = 5;
                units++;
                if (nkana < 64)
                    small[nkana] = 2;
                nkana++;
                i++;
                continue;
            }
            key = sk_char(lcid, s[i], ss);
        }
        sk_sections(key, sec, len);
        if ((flags & 4) && (!len[0] || (sec[0][0] >= 6 && sec[0][0] <= 8))) {
            i += kl;                    /* NORM_IGNORESYMBOLS (UNVERIFIED: which are symbols) */
            continue;
        }
        if (!len[0] && len[4]) {
            /* punctuation in word sort: its place and weight */
            u32 v = (i + 1) * 4 + 3;
            sp[nsp++] = (u8)(0x80 | ((v >> 8) & 0x7F));
            sp[nsp++] = (u8)v;
            for (k = 2; k < len[4]; k++)
                sp[nsp++] = sec[4][k];
        } else {
            w = len[0] / 2;
            for (k = 0; k < len[0]; k++)
                m[nm++] = sec[0][k];
            for (k = 0; k < w || k < len[1]; k++)
                d[nd++] = k < len[1] ? sec[1][k] : 2;
            for (k = 0; k < w || (casew < 0 && k < len[2]); k++)
                c[nc++] = casew == 0x1A ? 0x1A : casew >= 0 ? (k ? 2 : (u8)casew) : k < len[2] ? sec[2][k] : 2;
            /* a kana (it has extra weights): counted, its vowel kept */
            prevkana = len[3] ? kana_vowel(s[i]) : 0;
            if (len[3]) {
                if (nkana < 64)
                    small[nkana] = (u8)(s[i] >= 0xA7 && s[i] <= 0xAF ? 0xC4 : 2);
                nkana++;
            }
            units++;
        }
        i += kl;
    }
    while (nd && d[nd - 1] == 2)
        nd--;
    while (nc && c[nc - 1] == 2)
        nc--;
    if (flags & 2)
        nd = 0;
    if (flags & 1)
        nc = 0;
#define PUT(b) do { if (o < cap) out[o] = (u8)(b); o++; } while (0)
    for (k = 0; k < nm; k++) PUT(m[k]);
    PUT(1);
    for (k = 0; k < nd; k++) PUT(d[k]);
    PUT(1);
    for (k = 0; k < nc; k++) PUT(c[k]);
    PUT(1);
    if (nkana) {
        /* the kana's extra weights (W32NS: FF, each long-vowel mark's
           record, 02, C4 a kana, FF, C4 a kana, FF) */
        /* (each kana's size first: C4h a small one, trailing 2s dropped) */
        for (nsmall = nkana < 64 ? nkana : 64; nsmall && small[nsmall - 1] == 2; nsmall--)
            ;
        for (k = 0; k < nsmall; k++) PUT(small[k]);
        PUT(0xFF);
        for (k = 0; k < nex; k++) PUT(ex[k]);
        PUT(2);
        for (k = 0; k < nkana; k++) PUT(0xC4);
        PUT(0xFF);
        for (k = 0; k < nkana; k++) PUT(0xC4);
        PUT(0xFF);
    }
    PUT(1);
    for (k = 0; k < nsp; k++) PUT(sp[k]);
    PUT(0);
#undef PUT
    HeapFree(GetProcessHeap(), 0, m);
    return o;
}

u32 W32API CompareStringA(u32 lcid, u32 flags, const char *a, s32 na, const char *b, s32 nb)
{
    u8 *ka, *kb;
    u32 la, lb, i, r;
    if (!a || !b || (lcid && !lcid_ok(lcid))) {
        SetLastError(87);
        return 0;
    }
    if (na < 0) na = (s32)slen(a);
    if (nb < 0) nb = (s32)slen(b);
    la = sortkey(lcid, flags, (const u8 *)a, (u32)na, 0, 0);
    lb = sortkey(lcid, flags, (const u8 *)b, (u32)nb, 0, 0);
    ka = (u8 *)HeapAlloc(GetProcessHeap(), 0, la + lb);
    if (!ka)
        return 0;
    kb = ka + la;
    sortkey(lcid, flags, (const u8 *)a, (u32)na, ka, la);
    sortkey(lcid, flags, (const u8 *)b, (u32)nb, kb, lb);
    r = 2;
    for (i = 0; i < la && i < lb; i++)
        if (ka[i] != kb[i]) {
            r = ka[i] < kb[i] ? 1 : 3;
            break;
        }
    if (r == 2 && la != lb)
        r = la < lb ? 1 : 3;
    HeapFree(GetProcessHeap(), 0, ka);
    return r;
}

u32 W32API LCMapStringA(u32 lcid, u32 flags, const char *s, s32 n, char *d, s32 m)
{
    s32 i;
    if (!s || !lcid_ok(lcid) || !flags || !n) {
        SetLastError(87);
        return 0;
    }
    if (flags & 0x400) {                /* LCMAP_SORTKEY */
        u32 k = sortkey(lcid, flags, (const u8 *)s, n < 0 ? slen(s) : (u32)n, (u8 *)d, (u32)m);
        if (m && k > (u32)m) {
            SetLastError(122);
            return 0;
        }
        return k;
    }
    if (n < 0)
        n = (s32)slen(s) + 1;
    if (!m)
        return (u32)n;
    if (m < n) {
        SetLastError(122);
        return 0;
    }
    for (i = 0; i < n; i++) {
        u32 c = (u8)s[i];
        if (flags & 0x100) c = lower1252(c);        /* LCMAP_LOWERCASE */
        if (flags & 0x200) c = upper1252(c);        /* LCMAP_UPPERCASE */
        d[i] = (char)c;
    }
    return (u32)n;
}

u32 W32API FoldStringA(u32 flags, const char *s, s32 n, char *d, s32 m)
{
    if (!s || !flags || !n) {
        SetLastError(87);
        return 0;
    }
    if (n < 0)
        n = (s32)slen(s) + 1;
    if (!m)
        return (u32)n;
    if (m < n) {
        SetLastError(122);
        return 0;
    }
    mcpy(d, s, (u32)n);
    return (u32)n;
}

u32 W32API IsDBCSLeadByteEx(u32 cp, u32 c)
{
    (void)cp;
    return IsDBCSLeadByte(c);
}

/* ---- wide strings ---- */

u32 W32API lstrlenW(const u16 *s)
{
    u32 n = 0;
    while (s && s[n])
        n++;
    return n;
}

u16 *W32API lstrcpyW(u16 *d, const u16 *s)
{
    u32 i = 0;
    if (!d || !s)
        return 0;
    do d[i] = s[i]; while (s[i++]);
    return d;
}

u16 *W32API lstrcatW(u16 *d, const u16 *s)
{
    if (!d || !s)
        return 0;
    lstrcpyW(d + lstrlenW(d), s);
    return d;
}

u32 W32API lstrcmpW(const u16 *a, const u16 *b)
{
    if (!a || !b)
        return a ? 1 : b ? (u32)-1 : 0;
    while (*a && *a == *b) a++, b++;
    return *a < *b ? (u32)-1 : *a > *b ? 1 : 0;
}

u32 W32API lstrcmpiW(const u16 *a, const u16 *b)
{
    u32 x, y;
    if (!a || !b)
        return a ? 1 : b ? (u32)-1 : 0;
    for (;; a++, b++) {
        x = *a < 0x100 ? lower1252(*a) : *a;
        y = *b < 0x100 ? lower1252(*b) : *b;
        if (x != y || !x)
            break;
    }
    return x < y ? (u32)-1 : x > y ? 1 : 0;
}

u32 W32API IsBadStringPtrW(const u16 *s, u32 max)
{
    u32 i;
    for (i = 0; i < max; i++) {
        if (IsBadReadPtr(s + i, 2))
            return 1;
        if (!s[i])
            return 0;
    }
    return 0;
}

u32 W32API IsBadHugeReadPtr(const void *p, u32 n)
{
    return IsBadReadPtr(p, n);
}

u32 W32API IsBadHugeWritePtr(void *p, u32 n)
{
    return IsBadWritePtr(p, n);
}

/* ---- arithmetic, memory ---- */

s32 W32API MulDiv(s32 a, s32 b, s32 c)
{
    int neg = 0;
    U64 p;
    u32 rem, ua, ub, uc;
    if (!c)
        return -1;
    ua = a < 0 ? (neg ^= 1, (u32)-a) : (u32)a;
    ub = b < 0 ? (neg ^= 1, (u32)-b) : (u32)b;
    uc = c < 0 ? (neg ^= 1, (u32)-c) : (u32)c;
    p = mul32(ua, ub);
    p = add64(p, mul32(1, uc / 2));     /* rounded */
    p = div64(p, uc, &rem);
    if (p.hi || p.lo > 0x7FFFFFFFu)
        return -1;
    return neg ? -(s32)p.lo : (s32)p.lo;
}

/* MEMORYSTATUS: 16-bit KERNEL's free space (UNVERIFIED Win32s's totals) */
void W32API GlobalMemoryStatus(u32 *ms)
{
    static u32 f;
    u16 a[1];
    u32 freeb;
    if (!ms)
        return;
    a[0] = 0;
    freeb = W32S_Call16(krnl16("GETFREESPACE", &f), 1, a);
    ms[0] = 32;
    ms[2] = freeb + 0x100000u;          /* dwTotalPhys */
    ms[3] = freeb;                      /* dwAvailPhys */
    ms[4] = freeb * 2;                  /* dwTotalPageFile */
    ms[5] = freeb;
    ms[6] = 0x7FFE0000u;                /* dwTotalVirtual */
    ms[7] = 0x7F000000u;
    ms[1] = ms[2] ? (u32)MulDiv((s32)(ms[2] - ms[3]), 100, (s32)ms[2]) : 0;
}

u32 W32API GlobalCompact(u32 min)
{
    static u32 f;
    u16 a[2];
    a[0] = (u16)(min >> 16);
    a[1] = (u16)min;
    return W32S_Call16(krnl16("GLOBALCOMPACT", &f), 2, a);
}

u32 W32API LocalCompact(u32 min)
{
    (void)min;
    return 0x10000u;
}

u32 W32API LocalShrink(u32 h, u32 n)
{
    (void)h, (void)n;
    return 0;
}

void W32API GlobalFix(u32 h)
{
    GlobalLock(h);
}

void W32API GlobalUnfix(u32 h)
{
    GlobalUnlock(h);
}

void *W32API GlobalWire(u32 h)
{
    return GlobalLock(h);
}

u32 W32API GlobalUnWire(u32 h)
{
    return GlobalUnlock(h);
}

u32 W32API FlushInstructionCache(u32 proc, const void *p, u32 n)
{
    (void)proc, (void)p, (void)n;
    return 1;
}

u32 W32API FlushViewOfFile(const void *p, u32 n)
{
    (void)n;
    /* a view's memory only (3.1's fails with 1 for other memory) */
    if (!vm_is_view((u32)p)) {
        SetLastError(1);
        return 0;
    }
    return 1;
}

u32 W32API VirtualLock(void *p, u32 n)
{
    (void)p, (void)n;
    return 1;
}

u32 W32API VirtualUnlock(void *p, u32 n)
{
    (void)p, (void)n;
    SetLastError(1);                    /* (nothing is locked: 3.1's fails so) */
    return 0;
}

static int this_process(u32 h)
{
    return h == 0xFFFFFFFFu || (w32s_cur_proc && h == w32s_cur_proc->pid);
}

u32 W32API VirtualProtectEx(u32 proc, void *p, u32 n, u32 prot, u32 *old)
{
    if (!this_process(proc)) {
        SetLastError(87);
        return 0;
    }
    return VirtualProtect(p, n, prot, old);
}

u32 W32API VirtualQueryEx(u32 proc, const void *p, struct w32_mbi *m, u32 n)
{
    if (!this_process(proc)) {
        SetLastError(87);
        return 0;
    }
    return VirtualQuery(p, m, n);
}

u32 W32API ReadProcessMemory(u32 proc, const void *base, void *buf, u32 n, u32 *done)
{
    if (!this_process(proc) || IsBadReadPtr(base, n) || IsBadWritePtr(buf, n)) {
        SetLastError(this_process(proc) ? 299 : 6);              /* ERROR_PARTIAL_COPY */
        return 0;
    }
    mcpy(buf, base, n);
    if (done)
        *done = n;
    return 1;
}

u32 W32API WriteProcessMemory(u32 proc, void *base, const void *buf, u32 n, u32 *done)
{
    if (!this_process(proc) || IsBadWritePtr(base, n) || IsBadReadPtr(buf, n)) {
        SetLastError(this_process(proc) ? 299 : 6);
        return 0;
    }
    mcpy(base, buf, n);
    if (done)
        *done = n;
    return 1;
}

/* ---- processes and threads ---- */

u32 W32API QueryPerformanceFrequency(u32 *li)
{
    if (!li)
        return 0;
    li[0] = 1193000;                    /* (Win32s 1.30c's) */
    li[1] = 0;
    return 1;
}

u32 W32API QueryPerformanceCounter(u32 *li)
{
    if (!li)
        return 0;
    if (!win16_call(W16OP_CLOCKS, 1, (u32)li, 0, 0, 0)) {
        /* (no timer device: the milliseconds) */
        u32 t = GetTickCount();
        li[0] = t * 1193u;
        li[1] = ((t >> 16) * 1193u + ((t & 0xFFFFu) * 1193u >> 16)) >> 16;
    }
    return 1;
}

u32 W32API GetProcessAffinityMask(u32 h, u32 *pm, u32 *sm)
{
    if (!this_process(h)) {
        SetLastError(6);
        return 0;
    }
    if (pm) *pm = 1;
    if (sm) *sm = 1;
    return 1;
}

u32 W32API GetProcessVersion(u32 pid)
{
    const u8 *img;
    const struct pe_nt_hdrs *nt;
    (void)pid;
    if (!w32s_cur_proc || !w32s_cur_proc->exe_mod)
        return 0;
    img = (const u8 *)w32s_cur_proc->exe_mod->base;
    nt = (const struct pe_nt_hdrs *)(img + *(const u32 *)(img + 0x3C));
    return ((u32)nt->OptionalHeader.MajorSubsystemVersion << 16) |
           nt->OptionalHeader.MinorSubsystemVersion;
}

u32 W32API GetThreadContext(u32 h, void *ctx)
{
    (void)h, (void)ctx;
    SetLastError(6);                    /* (3.1's, for a handle not a thread's) */
    return 0;
}

u32 W32API OpenThread(u32 acc, u32 inh, u32 tid)
{
    (void)acc, (void)inh, (void)tid;
    SetLastError(87);
    return 0;
}

u32 W32API ContinueDebugEvent(u32 pid, u32 tid, u32 st)
{
    (void)pid, (void)tid, (void)st;
    SetLastError(87);                   /* (3.1's) */
    return 0;
}

/* an LDT entry from the selector's base, limit and access rights */
extern u32 lar(u32 sel);
#pragma aux lar = "lar eax, ecx" "jz ok" "xor eax, eax" "ok:" parm [ecx] value [eax];

u32 W32API GetThreadSelectorEntry(u32 h, u32 sel, u8 *e)
{
    static u32 gb, gl;
    u16 a[1];
    u32 base, limit, ar;
    (void)h;
    if (!e)
        return 0;
    ar = lar(sel);
    if (!ar) {
        SetLastError(87);
        return 0;
    }
    a[0] = (u16)sel;
    base = W32S_Call16(krnl16("GETSELECTORBASE", &gb), 1, a);
    a[0] = (u16)sel;
    limit = W32S_Call16(krnl16("GETSELECTORLIMIT", &gl), 1, a);
    if (ar & 0x00800000u)               /* granularity: in pages */
        limit >>= 12;
    *(u16 *)e = (u16)limit;
    *(u16 *)(e + 2) = (u16)base;
    e[4] = (u8)(base >> 16);
    e[5] = (u8)(ar >> 8);
    e[6] = (u8)(((ar >> 16) & 0xF0) | ((limit >> 16) & 0x0F));
    e[7] = (u8)(base >> 24);
    return 1;
}

u32 W32API AreFileApisANSI(void)
{
    return 1;
}

/* processes started by WinExec: their handles keep the task */
#define HND_TASK 5u

static u32 task_alive(u32 task)
{
    static u32 f;
    return task && (call16w(krnl16("ISTASK", &f), task) & 0xFFFFu);
}

u32 W32API WinExec(const char *cmd, u32 show)
{
    static u32 f;
    u16 a[3];
    u32 p, r;
    p = W32S_Ptr16(cmd, slen(cmd) + 1);
    a[0] = (u16)(p >> 16);
    a[1] = (u16)p;
    a[2] = (u16)show;
    r = W32S_Call16(krnl16("WINEXEC", &f), 3, a) & 0xFFFFu;
    W32S_FreePtr16(p);
    return r;
}

/* LOADPARMS32: lpEnvAddress, lpCmdLine, lpCmdShow, dwReserved */
u32 W32API LoadModule(const char *name, const u32 *lp)
{
    char cmd[300];
    u32 n;
    const u8 *tail;
    if (!name)
        return 2;
    scpy(cmd, name, sizeof cmd);
    tail = lp ? (const u8 *)lp[1] : 0;
    if (tail && tail[0]) {
        n = slen(cmd);
        cmd[n++] = ' ';
        mcpy(cmd + n, tail + 1, tail[0] < 200 ? tail[0] : 200);
        cmd[n + (tail[0] < 200 ? tail[0] : 200)] = 0;
    }
    return WinExec(cmd, lp && lp[2] ? ((const u16 *)lp[2])[1] : 1);
}

/* the task WinExec just started: the last of KERNEL's list (GetNumTasks
   grows by one), looked for with TOOLHELP-free means: GetWindowTask of the
   last active window is not reliable, so the newest task (UNVERIFIED
   Win32s's way) */
static u32 newest_task(void)
{
    static u32 f;
    u16 a[1];
    a[0] = 0;
    return W32S_Call16(krnl16("GETCURRENTTASK", &f), 0, a) & 0xFFFFu;
}

u32 W32API CreateProcessA(const char *app, char *cmdline, void *psa, void *tsa, u32 inherit,
                          u32 flags, void *env, const char *dir, const u32 *si, u32 *pi)
{
    char cmd[300];
    u32 r, show = 1;
    (void)psa, (void)tsa, (void)inherit, (void)flags, (void)env, (void)dir;
    if (cmdline && cmdline[0])
        scpy(cmd, cmdline, sizeof cmd);
    else if (app)
        scpy(cmd, app, sizeof cmd);
    else {
        SetLastError(87);
        return 0;
    }
    if (si && (si[11] & 1))             /* STARTF_USESHOWWINDOW */
        show = ((const u16 *)si)[24];
    r = WinExec(cmd, show);
    if (r < 32) {
        SetLastError(r == 0 ? 8 : r);
        return 0;
    }
    if (pi) {
        u32 task = newest_task();
        pi[0] = handle_alloc(HND_TASK, w32s_cur_proc ? w32s_cur_proc->pid : 0, task, 0, 0);
        pi[1] = handle_alloc(HND_TASK, w32s_cur_proc ? w32s_cur_proc->pid : 0, task, 0, 0);
        pi[2] = task;
        pi[3] = task;
    }
    return 1;
}

u32 W32API GetExitCodeProcess(u32 h, u32 *code)
{
    struct w32_handle *e = handle_get(h);
    if (!code)
        return 0;
    if (this_process(h))
        *code = 0x103;                  /* STILL_ACTIVE */
    else if (e && e->kind == HND_TASK)
        *code = task_alive(e->dos_h) ? 0x103 : 0;
    else {
        SetLastError(6);
        return 0;
    }
    return 1;
}

u32 W32API GetExitCodeThread(u32 h, u32 *code)
{
    return GetExitCodeProcess(h == 0xFFFFFFFEu ? 0xFFFFFFFFu : h, code);
}

/* mutexes: one thread, so owned at once (named ones found again) */
#define HND_MUTEX 6u
static struct { char name[64]; u32 h; } mutexes[16];

u32 W32API CreateMutexA(void *sa, u32 owned, const char *name)
{
    u32 i, h;
    (void)sa, (void)owned;
    if (name)
        for (i = 0; i < 16; i++)
            if (mutexes[i].h && lstrcmpiA(mutexes[i].name, name) == 0) {
                SetLastError(183);      /* ERROR_ALREADY_EXISTS */
                return mutexes[i].h;
            }
    h = handle_alloc(HND_MUTEX, w32s_cur_proc ? w32s_cur_proc->pid : 0, 0, 0, 0);
    if (h && name)
        for (i = 0; i < 16; i++)
            if (!mutexes[i].h) {
                scpy(mutexes[i].name, name, sizeof mutexes[i].name);
                mutexes[i].h = h;
                break;
            }
    SetLastError(0);
    return h;
}

u32 W32API ReleaseMutex(u32 h)
{
    (void)h;
    return 1;                           /* (any handle: 3.1's) */
}

u32 W32API WaitForSingleObject(u32 h, u32 ms)
{
    struct w32_handle *e = handle_get(h);
    u32 start = GetTickCount();
    if (e && e->kind == HND_TASK) {
        while (task_alive(e->dos_h)) {
            if (ms != 0xFFFFFFFFu && GetTickCount() - start >= ms)
                return 0x102;           /* WAIT_TIMEOUT */
            Sleep(0);
        }
        return 0;
    }
    if (e && e->kind == HND_MUTEX)
        return 0;
    SetLastError(6);
    return 0xFFFFFFFFu;
}

u32 W32API WaitForMultipleObjects(u32 n, const u32 *hs, u32 all, u32 ms)
{
    u32 start = GetTickCount(), i;
    for (;;) {
        u32 done = 0;
        for (i = 0; i < n; i++) {
            u32 r = WaitForSingleObject(hs[i], 0);
            if (r == 0) {
                if (!all)
                    return i;
                done++;
            } else if (r == 0xFFFFFFFFu) {
                return r;
            }
        }
        if (all && done == n)
            return 0;
        if (ms != 0xFFFFFFFFu && GetTickCount() - start >= ms)
            return 0x102;
        Sleep(0);
    }
}

u32 W32API CreateThread(void *sa, u32 stack, u32 start, u32 param, u32 flags, u32 *tid)
{
    (void)sa, (void)stack, (void)start, (void)param, (void)flags, (void)tid;
    SetLastError(120);                  /* no threads in Win32s */
    return 0;
}

void W32API ExitThread(u32 code)
{
    ExitProcess(code);
}

void W32API FatalExit(u32 code)
{
    (void)code;
    FatalAppExitA(0, "FatalExit");
}

void W32API SetFileApisToOEM(void)
{
}

void W32API SetFileApisToANSI(void)
{
}

/* ---- FormatMessage: strings and the module's message tables ---- */

/* RT_MESSAGETABLE (11): blocks of ids, each entry a length, flags (1:
   Unicode) and text */
static const char *message(u32 hmod, u32 id, char *tmp, u32 cap)
{
    const u8 *t = 0;
    u32 r = FindResourceA(hmod, (const char *)1, (const char *)11), nb, i;
    if (r)
        t = (const u8 *)LockResource(LoadResource(hmod, r));
    if (!t)
        return 0;
    nb = *(const u32 *)t;
    for (i = 0; i < nb; i++) {
        const u32 *b = (const u32 *)(t + 4 + i * 12);
        if (id >= b[0] && id <= b[1]) {
            const u8 *e = t + b[2];
            u32 k;
            for (k = b[0]; k < id; k++)
                e += *(const u16 *)e;
            if (*(const u16 *)(e + 2) & 1) {
                const u16 *w = (const u16 *)(e + 4);
                for (k = 0; w[k] && k + 1 < cap; k++)
                    tmp[k] = (char)w[k];
                tmp[k] = 0;
                return tmp;
            }
            return (const char *)(e + 4);
        }
    }
    return 0;
}

u32 W32API FormatMessageA(u32 flags, const void *src, u32 id, u32 lang, char *buf, u32 n,
                          u32 *args)
{
    const char *f;
    char tmp[512], *out;
    u32 o = 0, cap;
    (void)lang;
    if (flags & 0x400)                  /* FORMAT_MESSAGE_FROM_STRING */
        f = (const char *)src;
    else if (flags & 0x800)             /* FROM_HMODULE */
        f = message((u32)src, id, tmp, sizeof tmp);
    else
        f = 0;                          /* (no system messages: Win32s keeps them in NTMSG.DLL) */
    if (!f)
        return 0;                       /* (3.1's sets no error for an empty call; UNVERIFIED for a missing id) */
    cap = (flags & 0x100) ? 4096 : n;
    out = (flags & 0x100) ? (char *)LocalAlloc(0x40, cap) : buf;
    if (!out || !cap)
        return 0;
#define PUT(c) do { if (o + 1 < cap) out[o++] = (char)(c); } while (0)
    while (*f) {
        if (*f != '%' || (flags & 0x200)) {         /* IGNORE_INSERTS */
            if ((*f == '\r' || *f == '\n') && (flags & 0xFF)) {
                f++;
                continue;
            }
            PUT(*f++);
            continue;
        }
        f++;
        if (*f >= '1' && *f <= '9') {
            u32 k = (u32)(*f++ - '0'), v;
            char spec[16], s[64];
            const char *p;
            if (*f >= '0' && *f <= '9')
                k = k * 10 + (u32)(*f++ - '0');
            scpy(spec, "s", sizeof spec);
            if (*f == '!') {
                u32 i = 0;
                for (f++; *f && *f != '!' && i < 15; f++)
                    spec[i++] = *f;
                spec[i] = 0;
                if (*f == '!')
                    f++;
            }
            v = args ? ((flags & 0x2000) ? args[k - 1] : ((u32 *)*(u32 *)args)[k - 1]) : 0;
            if (spec[slen(spec) - 1] == 's') {
                p = (const char *)v;
            } else {
                char ch = spec[slen(spec) - 1];
                u32 base = (ch == 'x' || ch == 'X') ? 16 : 10, i = 0, t = v;
                int neg = (ch == 'd' || ch == 'i') && (s32)v < 0;
                char r[16];
                if (neg)
                    t = (u32)-(s32)v;
                do r[i++] = "0123456789abcdef"[t % base]; while (t /= base);
                o = o;
                p = s;
                {
                    u32 k2 = 0;
                    if (neg)
                        s[k2++] = '-';
                    while (i)
                        s[k2++] = r[--i];
                    s[k2] = 0;
                    if (ch == 'X')
                        for (k2 = 0; s[k2]; k2++)
                            s[k2] = upc(s[k2]);
                }
            }
            while (p && *p)
                PUT(*p++);
        } else if (*f == 'n') {
            PUT('\r');
            PUT('\n');
            f++;
        } else if (*f == '0') {
            break;
        } else if (*f) {
            PUT(*f++);
        }
    }
#undef PUT
    out[o] = 0;
    if (flags & 0x100)
        *(char **)buf = out;
    return o;
}
