/*
 * misc.c - w16's CRTDLL: errors' texts (strerror, _strerror, perror's,
 * _sys_errlist), rand, sorting and searching, the integer helpers, and
 * locales. As 3.1's Win32s's CRTDLL (W32CRT): its 43 texts, rand the
 * linear congruential generator (x * 214013 + 2531011, bits 16-30),
 * qsort a quicksort whose partitions of 8 or fewer are sorted by
 * selection, each pass swapping the first largest to the end (its order
 * of equal keys); setlocale names locales from the system's NLS data as
 * "Language_Country.OEMcodepage", "" the system's own.
 */
#include "crt.h"

/* ---- errors ---- */

static const char *const errtext[44] = {
    "No error", "Operation not permitted", "No such file or directory", "No such process",
    "Interrupted function call", "Input/output error", "No such device or address", "Arg list too long",
    "Exec format error", "Bad file descriptor", "No child processes", "Resource temporarily unavailable",
    "Not enough space", "Permission denied", "Bad address", "Unknown error", "Resource device",
    "File exists", "Improper link", "No such device", "Not a directory", "Is a directory",
    "Invalid argument", "Too many open files in system", "Too many open files",
    "Inappropriate I/O control operation", "Unknown error", "File too large", "No space left on device",
    "Invalid seek", "Read-only file system", "Too many links", "Broken pipe", "Domain error",
    "Result too large", "Unknown error", "Resource deadlock avoided", "Unknown error",
    "Filename too long", "No locks available", "Function not implemented", "Directory not empty",
    "Illegal byte sequence", "Unknown error"
};

const char *crt_sys_errlist[44];        /* (exported as _sys_errlist: filled at start-up) */
extern int crt_sys_nerr_dll;

void crt_initerr(void)
{
    int i;
    for (i = 0; i < 44; i++)
        crt_sys_errlist[i] = errtext[i];
}

char *__cdecl strerror(int e)
{
    return (char *)(e >= 0 && e < 44 ? errtext[e] : errtext[43]);
}

char *__cdecl _strerror(const char *s)
{
    static char b[512];
    b[0] = 0;
    if (s && *s) {
        strncpy(b, s, 400);
        b[400] = 0;
        strcat(b, ": ");
    }
    strcat(b, strerror(crt_errno));
    strcat(b, "\n");
    return b;
}

/* ---- rand ---- */

static unsigned long seed = 1;

void __cdecl srand(unsigned s)
{
    seed = s;
}

int __cdecl rand(void)
{
    seed = seed * 214013UL + 2531011UL;
    return (int)((seed >> 16) & 0x7FFF);
}

/* ---- integers ---- */

int __cdecl abs(int v)
{
    return v < 0 ? -v : v;
}

long __cdecl labs(long v)
{
    return v < 0 ? -v : v;
}

typedef struct { int quot, rem; } div_t;
typedef struct { long quot, rem; } ldiv_t;

/* (structures of 8 bytes come back in EDX:EAX, as Microsoft's do) */
div_t __cdecl div(int a, int b)
{
    div_t r;
    r.quot = a / b;
    r.rem = a % b;
    return r;
}

ldiv_t __cdecl ldiv(long a, long b)
{
    ldiv_t r;
    r.quot = a / b;
    r.rem = a % b;
    return r;
}

unsigned int __cdecl _rotl(unsigned int v, int n)
{
    n &= 31;
    return n ? (v << n) | (v >> (32 - n)) : v;
}

unsigned int __cdecl _rotr(unsigned int v, int n)
{
    n &= 31;
    return n ? (v >> n) | (v << (32 - n)) : v;
}

unsigned long __cdecl _lrotl(unsigned long v, int n)
{
    return _rotl(v, n);
}

unsigned long __cdecl _lrotr(unsigned long v, int n)
{
    return _rotr(v, n);
}

/* ---- sorting and searching ---- */

typedef int (__cdecl *CMP)(const void *, const void *);

static void swap(char *a, char *b, size_t w)
{
    if (a != b)
        while (w--) {
            char t = *a;
            *a++ = *b;
            *b++ = t;
        }
}

static void shortsort(char *lo, char *hi, size_t w, CMP cmp)
{
    while (hi > lo) {
        char *max = lo, *p;
        for (p = lo + w; p <= hi; p += w)
            if (cmp(p, max) > 0)
                max = p;
        swap(max, hi, w);
        hi -= w;
    }
}

void __cdecl qsort(void *base, size_t num, size_t w, CMP cmp)
{
    char *lostk[32], *histk[32], *lo, *hi;
    int sp = 0;
    if (num < 2 || !w)
        return;
    lo = (char *)base;
    hi = (char *)base + w * (num - 1);
    for (;;) {
        size_t size = (size_t)(hi - lo) / w + 1;
        if (size <= 8)
            shortsort(lo, hi, w, cmp);
        else {
            char *mid = lo + (size / 2) * w, *loguy, *higuy;
            swap(mid, lo, w);
            loguy = lo;
            higuy = hi + w;
            for (;;) {
                do
                    loguy += w;
                while (loguy <= hi && cmp(loguy, lo) <= 0);
                do
                    higuy -= w;
                while (higuy > lo && cmp(higuy, lo) >= 0);
                if (higuy < loguy)
                    break;
                swap(loguy, higuy, w);
            }
            swap(lo, higuy, w);
            /* the smaller side first, the other saved */
            if (higuy - 1 - lo >= hi - loguy) {
                if (lo + w < higuy) {
                    lostk[sp] = lo;
                    histk[sp++] = higuy - w;
                }
                if (loguy < hi) {
                    lo = loguy;
                    continue;
                }
            } else {
                if (loguy < hi) {
                    lostk[sp] = loguy;
                    histk[sp++] = hi;
                }
                if (lo + w < higuy) {
                    hi = higuy - w;
                    continue;
                }
            }
        }
        if (!sp)
            return;
        sp--;
        lo = lostk[sp];
        hi = histk[sp];
    }
}

void *__cdecl bsearch(const void *key, const void *base, size_t num, size_t w, CMP cmp)
{
    const char *lo = (const char *)base, *hi = lo + (num ? num - 1 : 0) * w;
    if (!num)
        return 0;
    while (lo <= hi) {
        size_t half = num / 2;
        if (half) {
            const char *mid = lo + (num & 1 ? half : half - 1) * w;
            int r = cmp(key, mid);
            if (!r)
                return (void *)mid;
            if (r < 0) {
                hi = mid - w;
                num = num & 1 ? half : half - 1;
            } else {
                lo = mid + w;
                num = half;
            }
        } else
            return num && !cmp(key, lo) ? (void *)lo : 0;
    }
    return 0;
}

void *__cdecl _lfind(const void *key, const void *base, unsigned *num, unsigned w, CMP cmp)
{
    const char *p = (const char *)base;
    unsigned i;
    for (i = 0; i < *num; i++, p += w)
        if (!cmp(key, p))
            return (void *)p;
    return 0;
}

void *__cdecl _lsearch(const void *key, void *base, unsigned *num, unsigned w, CMP cmp)
{
    void *r = _lfind(key, base, num, w, cmp);
    if (r)
        return r;
    r = (char *)base + *num * w;
    memcpy(r, key, w);
    (*num)++;
    return r;
}

/* ---- locales ---- */

#define LC_ALL 0
#define LC_MAX 5

typedef unsigned long LCID;
int K32 GetLocaleInfoA(LCID, DWORD, char *, int);
LCID K32 GetSystemDefaultLCID(void);
LCID K32 GetUserDefaultLCID(void);

static char locname[LC_MAX + 1][128];
static int locset;

typedef struct {
    char *decimal_point, *thousands_sep, *grouping, *int_curr_symbol, *currency_symbol, *mon_decimal_point,
        *mon_thousands_sep, *mon_grouping, *positive_sign, *negative_sign;
    char int_frac_digits, frac_digits, p_cs_precedes, p_sep_by_space, n_cs_precedes, n_sep_by_space,
        p_sign_posn, n_sign_posn;
} LCONV;

static char lc_point[8] = ".", lc_thou[8] = "", lc_group[8] = "";   /* (lc_thou stays empty) */
static LCONV lconv = { lc_point, lc_thou, lc_group, "", "", "", "", "", "", "",
                       127, 127, 127, 127, 127, 127, 127, 127 };

void *__cdecl localeconv(void)
{
    return &lconv;
}

/* the name of a locale: "Language_Country.codepage" (LOCALE_SENGLANGUAGE,
   LOCALE_SENGCOUNTRY, LOCALE_IDEFAULTCODEPAGE: the OEM one) */
static int lcid_name(LCID id, char *out)
{
    char lang[64], ctry[64], cp[16];
    if (!GetLocaleInfoA(id, 0x1001, lang, sizeof lang) || !GetLocaleInfoA(id, 0x1002, ctry, sizeof ctry) ||
        !GetLocaleInfoA(id, 0x000B, cp, sizeof cp))
        return 0;
    sprintf(out, "%s_%s.%s", lang, ctry, cp);
    return 1;
}

/* a name asked ("German", "German_Germany", "German_Germany.850", "deu")
   to a locale: the system's locales tried (the primary languages' first
   sublanguage, then the others) */
static LCID find_locale(const char *name, char *out)
{
    char want_lang[64], want_ctry[64];
    const char *u = strchr(name, '_'), *dot = strchr(name, '.');
    int n, lang, sub;
    n = (int)(u ? u - name : dot ? dot - name : (int)strlen(name));
    if (n > 63)
        n = 63;
    memcpy(want_lang, name, n);
    want_lang[n] = 0;
    want_ctry[0] = 0;
    if (u) {
        int m = (int)(dot ? dot - u - 1 : (int)strlen(u + 1));
        if (m > 63)
            m = 63;
        memcpy(want_ctry, u + 1, m);
        want_ctry[m] = 0;
    }
    for (sub = 1; sub < 8; sub++)
        for (lang = 1; lang < 0x30; lang++) {
            LCID id = (LCID)((sub << 10) | lang);
            char l[64], a[16], c[64];
            if (!GetLocaleInfoA(id, 0x1001, l, sizeof l))
                continue;
            GetLocaleInfoA(id, 0x0003, a, sizeof a);   /* LOCALE_SABBREVLANGNAME */
            if (_stricmp(l, want_lang) && _stricmp(a, want_lang))
                continue;
            if (want_ctry[0]) {
                GetLocaleInfoA(id, 0x1002, c, sizeof c);
                if (_stricmp(c, want_ctry))
                    continue;
            }
            if (lcid_name(id, out))
                return id;
        }
    return 0;
}

static void set_numeric(LCID id)
{
    if (!id) {
        /* (back to "C": the numeric fields stay as they were, as 3.1's
           Win32s's CRTDLL leaves them: W32CRT's "," after German, then C) */
        return;
    }
    /* the decimal point only: the thousands separator stays empty (W32CRT:
       "," and "" after German) */
    if (!GetLocaleInfoA(id, 0x000E, lc_point, sizeof lc_point))   /* LOCALE_SDECIMAL */
        strcpy(lc_point, ".");
}

char *__cdecl setlocale(int cat, const char *name)
{
    char full[128];
    LCID id = 0;
    int i;
    if (cat < LC_ALL || cat > LC_MAX)
        return 0;
    if (!locset) {
        for (i = 0; i <= LC_MAX; i++)
            strcpy(locname[i], "C");
        locset = 1;
    }
    if (!name)
        return locname[cat];
    if (!strcmp(name, "C") || !strcmp(name, "POSIX"))
        strcpy(full, "C");
    else if (!*name) {
        id = GetUserDefaultLCID();
        if (!lcid_name(id, full))
            strcpy(full, "C");
    } else {
        id = find_locale(name, full);
        if (!id)
            return 0;
    }
    if (cat == LC_ALL) {
        for (i = 0; i <= LC_MAX; i++)
            strcpy(locname[i], full);
        set_numeric(id);
    } else {
        strcpy(locname[cat], full);
        if (cat == 4)                   /* LC_NUMERIC */
            set_numeric(id);
        /* LC_ALL's name: the one name if all agree (else the categories
           listed: UNVERIFIED, the first's) */
        for (i = 1; i <= LC_MAX && !strcmp(locname[i], locname[1]); i++)
            ;
        if (i > LC_MAX)
            strcpy(locname[0], locname[1]);
    }
    return locname[cat];
}

/* ---- multibyte and wide characters (the code page's) ---- */

extern int crt_mb_cur_max_dll;
extern BYTE crt_mbctype[257];

int __cdecl mblen(const char *s, size_t n)
{
    if (!s || !*s || !n)
        return 0;
    if ((crt_mbctype[(BYTE)*s + 1] & 0x04) && crt_mb_cur_max_dll > 1) {
        if (n < 2 || !s[1])
            return -1;
        return 2;
    }
    return 1;
}

int __cdecl mbtowc(wchar_t *w, const char *s, size_t n)
{
    int l;
    wchar_t t;
    if (!s || !n)
        return 0;
    if (!*s) {
        if (w)
            *w = 0;
        return 0;
    }
    l = mblen(s, n);
    if (l < 0) {
        crt_errno = EILSEQ;
        return -1;
    }
    if (MultiByteToWideChar(0, 1, s, l, &t, 1) != 1) {
        crt_errno = EILSEQ;
        return -1;
    }
    if (w)
        *w = t;
    return l;
}

int __cdecl wctomb(char *s, wchar_t w)
{
    int n;
    if (!s)
        return 0;
    n = WideCharToMultiByte(0, 0, &w, 1, s, crt_mb_cur_max_dll, 0, 0);
    if (n <= 0) {
        crt_errno = EILSEQ;
        return -1;
    }
    return n;
}

size_t __cdecl mbstowcs(wchar_t *w, const char *s, size_t n)
{
    size_t k = 0;
    while (*s && (!w || k < n)) {
        wchar_t t;
        int l = mbtowc(&t, s, crt_mb_cur_max_dll);
        if (l <= 0)
            return (size_t)-1;
        if (w)
            w[k] = t;
        k++;
        s += l;
    }
    if (w && k < n)
        w[k] = 0;
    return k;
}

size_t __cdecl wcstombs(char *s, const wchar_t *w, size_t n)
{
    size_t k = 0;
    while (*w) {
        char t[4];
        int l = WideCharToMultiByte(0, 0, w, 1, t, sizeof t, 0, 0), i;
        if (l <= 0)
            return (size_t)-1;
        if (s) {
            if (k + l > n)
                break;
            for (i = 0; i < l; i++)
                s[k + i] = t[i];
        }
        k += l;
        w++;
    }
    if (s && k < n)
        s[k] = 0;
    return k;
}
