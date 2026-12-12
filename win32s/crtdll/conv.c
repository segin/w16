/*
 * conv.c - w16's CRTDLL: numbers to text and back. A double's decimal
 * digits are exact (its binary value expanded in a big integer, base
 * 10^4), then rounded half away from zero as 3.1's Win32s's CRTDLL rounds
 * them (W32CRT: %.0f of 0.5 is 1, %.0e of 1.5 is 2e+000; _ecvt(3.14159, 5)
 * "31416"). strtod scales up to 19 digits by a power of ten in the FPU's
 * 64-bit precision, rounding once to a double. The integer conversions
 * (strtol and its kind, _itoa and its kind) are the usual ones.
 */
#include "crt.h"

#define LIMB 10000UL
#define NLIMB 300                       /* (10^1200: enough for 2^1074's and 5^1074's expansions) */

/* a big integer in base 10^4: a limb times a multiplier up to 65536 and a
   carry stay within 32 bits */
typedef struct {
    int n;                              /* limbs used, the least significant first */
    DWORD d[NLIMB];
} BIG;

/* b *= m (m <= 65536) */
static void big_mul(BIG *b, DWORD m)
{
    DWORD carry = 0;
    int k;
    for (k = 0; k < b->n; k++) {
        DWORD v = b->d[k] * m + carry;
        b->d[k] = v % LIMB;
        carry = v / LIMB;
    }
    while (carry) {
        b->d[b->n++] = carry % LIMB;
        carry /= LIMB;
    }
}

/* b = hi:lo, built as b * 65536 + each 16-bit piece, from the top */
static void big_set(BIG *b, DWORD hi, DWORD lo)
{
    DWORD piece[4];
    int i;
    piece[0] = hi >> 16;
    piece[1] = hi & 0xFFFF;
    piece[2] = lo >> 16;
    piece[3] = lo & 0xFFFF;
    b->n = 1;
    b->d[0] = 0;
    for (i = 0; i < 4; i++) {
        DWORD carry = piece[i];
        int k;
        big_mul(b, 65536);
        for (k = 0; carry; k++) {
            DWORD v;
            if (k == b->n)
                b->d[b->n++] = 0;
            v = b->d[k] + carry;
            b->d[k] = v % LIMB;
            carry = v / LIMB;
        }
    }
}

/* the decimal digits of a big integer, most significant first */
static int big_digits(const BIG *b, char *out)
{
    int k, n = 0, i;
    char t[4];
    for (k = b->n - 1; k >= 0; k--) {
        DWORD d = b->d[k];
        for (i = 3; i >= 0; i--) {
            t[i] = (char)('0' + d % 10);
            d /= 10;
        }
        for (i = 0; i < 4; i++)
            if (n || t[i] != '0' || (k == 0 && i == 3))
                out[n++] = t[i];
    }
    if (!n)
        out[n++] = '0';
    out[n] = 0;
    return n;
}

/* the exact digits of |v| (finite): D (no leading zeros) and the point's
   place E (the value is 0.D * 10^E) */
static int exact(double v, char *D, int *E)
{
    DWORD *w = (DWORD *)&v;
    DWORD hi = w[1] & 0x000FFFFFUL, lo = w[0];
    int ex = (int)((w[1] >> 20) & 0x7FF), n, k;
    BIG b;
    if (!ex && !hi && !lo) {
        D[0] = 0;
        *E = 0;
        return 0;
    }
    if (ex)
        hi |= 0x00100000UL;
    else
        ex = 1;
    ex -= 1075;                         /* v = (hi:lo) * 2^ex */
    big_set(&b, hi, lo);
    if (ex >= 0) {
        while (ex >= 16) {
            big_mul(&b, 65536);
            ex -= 16;
        }
        if (ex)
            big_mul(&b, 1UL << ex);
        n = big_digits(&b, D);
        *E = n;
    } else {
        /* (hi:lo) * 5^-ex / 10^-ex */
        k = -ex;
        while (k >= 6) {
            big_mul(&b, 15625);         /* 5^6 */
            k -= 6;
        }
        while (k--)
            big_mul(&b, 5);
        n = big_digits(&b, D);
        *E = n + ex;
    }
    /* trailing zeros off */
    while (n > 1 && D[n - 1] == '0')
        D[--n] = 0;
    return n;
}

/* round D (n digits, point at E) to keep digits; half away from zero.
   Returns the new count; E may grow by one (9.99 -> 10.0). */
static int round_to(char *D, int n, int *E, int keep)
{
    int i;
    if (keep < 0) {
        /* everything rounds away: 0, or 1 at the place above if keep == -1? */
        D[0] = 0;
        return 0;
    }
    if (keep >= n)
        return n;
    if (D[keep] >= '5') {
        for (i = keep - 1; i >= 0; i--) {
            if (D[i] < '9') {
                D[i]++;
                break;
            }
            D[i] = '0';
        }
        if (i < 0) {
            /* all nines: 1 and zeros, the point a place on */
            memmove(D + 1, D, keep);
            D[0] = '1';
            (*E)++;
        }
    }
    D[keep] = 0;
    return keep;
}

static int classify(double v)
{
    DWORD *w = (DWORD *)&v;
    if (((w[1] >> 20) & 0x7FF) != 0x7FF)
        return 0;                       /* finite */
    if (!(w[1] & 0xFFFFF) && !w[0])
        return 1;                       /* infinity */
    if (w[1] & 0x80000)
        return (w[1] & 0x80000000UL) && !(w[1] & 0x7FFFF) && !w[0] ? 3 : 2;  /* quiet NaN (3: the "indefinite") */
    return 2;
}

int crt_classify(double v)
{
    return classify(v);
}

/* digits for printing: ndig significant (mode 0) or after the point
   (mode 1); digits[] holds them padded with zeros to the count asked,
   *dec the point's place */
void crt_cvt(double v, int ndig, int mode, char *digits, int *dec, int *neg)
{
    static char D[1200];
    int n, E, keep, i;
    DWORD *w = (DWORD *)&v;
    *neg = (w[1] & 0x80000000UL) != 0;
    if (ndig > 1100)
        ndig = 1100;
    if (ndig < 0)
        ndig = 0;
    n = exact(v, D, &E);
    if (!n) {
        /* zero */
        for (i = 0; i < ndig; i++)
            digits[i] = '0';
        digits[ndig] = 0;
        *dec = mode ? 0 : 1;
        if (!mode && !ndig)
            *dec = 0;
        return;
    }
    keep = mode ? E + ndig : ndig;
    if (keep < 0) {
        digits[0] = 0;
        *dec = -ndig;
        return;
    }
    if (keep == 0) {
        /* nothing kept: rounds up to one at the first place shown, or 0 */
        if (D[0] >= '5') {
            digits[0] = '1';
            digits[1] = 0;
            *dec = E + 1;
        } else {
            digits[0] = 0;
            *dec = E;
        }
        return;
    }
    n = round_to(D, n, &E, keep);
    if (mode)
        keep = E + ndig;                /* (E may have grown) */
    for (i = 0; i < keep && i < 1150; i++)
        digits[i] = i < n ? D[i] : '0';
    digits[i] = 0;
    *dec = E;
}

/* ---- _ecvt, _fcvt, _gcvt ---- */

static char cvtbuf[1200];

char *__cdecl _ecvt(double v, int ndig, int *dec, int *sign)
{
    crt_cvt(v, ndig, 0, cvtbuf, dec, sign);
    return cvtbuf;
}

char *__cdecl _fcvt(double v, int ndig, int *dec, int *sign)
{
    crt_cvt(v, ndig, 1, cvtbuf, dec, sign);
    /* (leading zeros of a small number are not digits: W32CRT's "12", -2) */
    {
        char *p = cvtbuf;
        int k = 0;
        while (p[k] == '0' && p[k + 1])
            k++;
        if (k && *dec <= 0) {
            memmove(p, p + k, strlen(p + k) + 1);
        }
    }
    return cvtbuf;
}

char *__cdecl _gcvt(double v, int ndig, char *buf)
{
    sprintf(buf, "%.*g", ndig, v);
    return buf;
}

/* ---- text to numbers ---- */

extern double __cdecl crt_fild_pow10(DWORD lo, DWORD hi, int p);

double crt_strtod(const char *s, char **end, int *range)
{
    const char *p = s, *start;
    int neg = 0, nd = 0, ex = 0, esign = 1, eval = 0, any = 0, dropped = 0;
    DWORD hi = 0, lo = 0;
    double r;
    *range = 0;
    while (isspace((BYTE)*p))
        p++;
    if (*p == '+' || *p == '-')
        neg = *p++ == '-';
    start = p;
    /* up to 19 significant digits in hi:lo; the rest count in the exponent */
    while (isdigit((BYTE)*p) || (*p == '.' && !dropped && p[0])) {
        if (*p == '.') {
            if (dropped & 2)
                break;
            dropped |= 2;
            p++;
            continue;
        }
        any = 1;
        if (nd < 19) {
            if (nd || *p != '0') {
                /* hi:lo = hi:lo * 10 + digit */
                DWORD l10 = lo * 10, carry;
                DWORD a = (lo & 0xFFFF) * 10, b = (lo >> 16) * 10;
                carry = (b >> 16) + (((a >> 16) + (b & 0xFFFF)) >> 16);
                hi = hi * 10 + carry;
                lo = l10;
                lo += (DWORD)(*p - '0');
                if (lo < (DWORD)(*p - '0'))
                    hi++;
                nd++;
            }
            if (dropped & 2)
                ex--;
        } else if (!(dropped & 2))
            ex++;
        p++;
    }
    if (!any) {
        if (end)
            *end = (char *)s;
        return 0.0;
    }
    if ((*p == 'e' || *p == 'E' || *p == 'd' || *p == 'D')) {
        const char *q = p + 1;
        if (*q == '+' || *q == '-')
            esign = *q++ == '-' ? -1 : 1;
        if (isdigit((BYTE)*q)) {
            while (isdigit((BYTE)*q)) {
                if (eval < 10000)
                    eval = eval * 10 + (*q - '0');
                q++;
            }
            p = q;
            ex += esign * eval;
        }
    }
    if (end)
        *end = (char *)p;
    (void)start;
    if (!hi && !lo)
        return neg ? -0.0 : 0.0;
    if (ex > 330) {
        *range = 1;
        r = 1.0e308 * 10.0;             /* (infinity) */
    } else if (ex < -400) {
        *range = 1;
        r = 0.0;
    } else
        r = crt_fild_pow10(lo, hi, ex);
    {
        DWORD *w = (DWORD *)&r;
        if (((w[1] >> 20) & 0x7FF) == 0x7FF || (!r && (hi || lo)))
            *range = 1;
    }
    return neg ? -r : r;
}

double __cdecl strtod(const char *s, char **end)
{
    int range;
    double r = crt_strtod(s, end, &range);
    if (range)
        crt_errno = ERANGE;
    return r;
}

double __cdecl atof(const char *s)
{
    int range;
    return crt_strtod(s, 0, &range);
}

static unsigned long to_ul(const char *s, char **end, int base, int sgn, int *neg_out, int *over)
{
    const char *p = s;
    unsigned long v = 0, lim;
    int neg = 0, any = 0;
    *over = 0;
    while (isspace((BYTE)*p))
        p++;
    if (*p == '+' || *p == '-')
        neg = *p++ == '-';
    if (base < 0 || base == 1 || base > 36) {
        if (end)
            *end = (char *)s;
        return 0;
    }
    if (!base) {
        if (*p == '0')
            base = (p[1] == 'x' || p[1] == 'X') ? 16 : 8;
        else
            base = 10;
    }
    if (base == 16 && *p == '0' && (p[1] == 'x' || p[1] == 'X'))
        p += 2;
    lim = 0xFFFFFFFFUL / (unsigned)base;
    for (;; p++) {
        int d;
        if (isdigit((BYTE)*p))
            d = *p - '0';
        else if (isalpha((BYTE)*p))
            d = toupper((BYTE)*p) - 'A' + 10;
        else
            break;
        if (d >= base)
            break;
        any = 1;
        if (v > lim || (v == lim && (unsigned)d > 0xFFFFFFFFUL % (unsigned)base))
            *over = 1;
        else
            v = v * base + d;
    }
    if (!any) {
        if (end)
            *end = (char *)s;
        return 0;
    }
    if (end)
        *end = (char *)p;
    *neg_out = neg;
    (void)sgn;
    return v;
}

long __cdecl strtol(const char *s, char **end, int base)
{
    int neg = 0, over;
    unsigned long v = to_ul(s, end, base, 1, &neg, &over);
    if (over || (!neg && v > 0x7FFFFFFFUL) || (neg && v > 0x80000000UL)) {
        crt_errno = ERANGE;
        return neg ? (long)0x80000000UL : 0x7FFFFFFFL;
    }
    return neg ? -(long)v : (long)v;
}

unsigned long __cdecl strtoul(const char *s, char **end, int base)
{
    int neg = 0, over;
    unsigned long v = to_ul(s, end, base, 0, &neg, &over);
    if (over) {
        crt_errno = ERANGE;
        return 0xFFFFFFFFUL;
    }
    return neg ? (unsigned long)-(long)v : v;
}

int __cdecl atoi(const char *s)
{
    int neg = 0, over;
    unsigned long v = to_ul(s, 0, 10, 1, &neg, &over);
    return neg ? -(int)v : (int)v;
}

long __cdecl atol(const char *s)
{
    return (long)atoi(s);
}

static char *ultoa_(unsigned long v, char *buf, int radix, int neg)
{
    char t[40];
    int n = 0, i = 0;
    if (radix < 2 || radix > 36) {
        *buf = 0;
        return buf;
    }
    do {
        int d = (int)(v % (unsigned)radix);
        t[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= (unsigned)radix;
    } while (v);
    if (neg)
        buf[i++] = '-';
    while (n)
        buf[i++] = t[--n];
    buf[i] = 0;
    return buf;
}

char *__cdecl _itoa(int v, char *buf, int radix)
{
    /* (negative only in base 10: other bases show the two's complement,
       W32CRT's _itoa(-255, 16) "ffffff01") */
    if (radix == 10 && v < 0)
        return ultoa_((unsigned long)-(long)v, buf, radix, 1);
    return ultoa_((unsigned long)(unsigned)v, buf, radix, 0);
}

char *__cdecl _ltoa(long v, char *buf, int radix)
{
    return _itoa((int)v, buf, radix);
}

char *__cdecl _ultoa(unsigned long v, char *buf, int radix)
{
    return ultoa_(v, buf, radix, 0);
}

/* ---- wide ---- */

static void narrow(const wchar_t *w, char *b, int n, const wchar_t **map0)
{
    int i;
    *map0 = w;
    for (i = 0; i < n - 1 && w[i] && w[i] < 0x80; i++)
        b[i] = (char)w[i];
    b[i] = 0;
}

double __cdecl wcstod(const wchar_t *s, wchar_t **end)
{
    char b[400], *e;
    const wchar_t *m;
    double r;
    narrow(s, b, sizeof b, &m);
    r = strtod(b, &e);
    if (end)
        *end = (wchar_t *)s + (e - b);
    return r;
}

long __cdecl wcstol(const wchar_t *s, wchar_t **end, int base)
{
    char b[128], *e;
    const wchar_t *m;
    long r;
    narrow(s, b, sizeof b, &m);
    r = strtol(b, &e, base);
    if (end)
        *end = (wchar_t *)s + (e - b);
    return r;
}

unsigned long __cdecl wcstoul(const wchar_t *s, wchar_t **end, int base)
{
    char b[128], *e;
    const wchar_t *m;
    unsigned long r;
    narrow(s, b, sizeof b, &m);
    r = strtoul(b, &e, base);
    if (end)
        *end = (wchar_t *)s + (e - b);
    return r;
}

int __cdecl _wtoi(const wchar_t *s)
{
    char b[64];
    const wchar_t *m;
    narrow(s, b, sizeof b, &m);
    return atoi(b);
}

long __cdecl _wtol(const wchar_t *s)
{
    return (long)_wtoi(s);
}

static wchar_t *widen(const char *b, wchar_t *w)
{
    int i;
    for (i = 0; b[i]; i++)
        w[i] = (BYTE)b[i];
    w[i] = 0;
    return w;
}

wchar_t *__cdecl _itow(int v, wchar_t *buf, int radix)
{
    char b[40];
    return widen(_itoa(v, b, radix), buf);
}

wchar_t *__cdecl _ltow(long v, wchar_t *buf, int radix)
{
    char b[40];
    return widen(_ltoa(v, b, radix), buf);
}

wchar_t *__cdecl _ultow(unsigned long v, wchar_t *buf, int radix)
{
    char b[40];
    return widen(_ultoa(v, b, radix), buf);
}
