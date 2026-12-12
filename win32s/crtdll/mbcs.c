/*
 * mbcs.c - w16's CRTDLL: multibyte strings and characters (_mbs*, _mbc*,
 * _ismbb*, _ismbc*), over the code page's lead bytes (_mbctype, from
 * GetCPInfo): a lead byte and the next make one character; on a
 * single-byte code page they are the byte functions. The kana and JIS
 * functions are code page 932's (Shift JIS); on other code pages they
 * answer as for characters outside those sets.
 */
#include "crt.h"

extern BYTE crt_mbctype[257];
extern unsigned int crt_mbcodepage;

#define LEAD(c) (crt_mbctype[(BYTE)(c) + 1] & 0x04)
#define TRAIL(c) (crt_mbctype[(BYTE)(c) + 1] & 0x08)
typedef unsigned char UCH;

static unsigned int mbchar(const UCH *s)
{
    return LEAD(*s) && s[1] ? (unsigned)(*s << 8 | s[1]) : *s;
}

static int mbsize(const UCH *s)
{
    return LEAD(*s) && s[1] ? 2 : 1;
}

/* ---- classes ---- */

int __cdecl _ismbblead(unsigned c) { return LEAD(c) != 0; }
int __cdecl _ismbbtrail(unsigned c) { return TRAIL(c) != 0; }
int __cdecl _ismbbkana(unsigned c) { return crt_mbcodepage == 932 && c >= 0xA1 && c <= 0xDF; }
int __cdecl _ismbbkpunct(unsigned c) { return crt_mbcodepage == 932 && c >= 0xA1 && c <= 0xA5; }
int __cdecl _ismbbkalnum(unsigned c) { return crt_mbcodepage == 932 && c >= 0xA6 && c <= 0xDF; }
int __cdecl _ismbbalpha(unsigned c) { return isalpha(c & 0xFF) || _ismbbkalnum(c); }
int __cdecl _ismbbalnum(unsigned c) { return isalpha(c & 0xFF) || isdigit(c & 0xFF) || _ismbbkalnum(c); }
int __cdecl _ismbbpunct(unsigned c) { return (c < 256 && (crt_ctype[c + 1] & _PUNCT)) || _ismbbkpunct(c); }
int __cdecl _ismbbgraph(unsigned c) { return _ismbbalnum(c) || _ismbbpunct(c); }
int __cdecl _ismbbprint(unsigned c) { return _ismbbgraph(c) || c == ' '; }

int __cdecl _ismbslead(const UCH *start, const UCH *p)
{
    while (start < p)
        start += mbsize(start);
    return start == p && LEAD(*p) ? -1 : 0;
}

int __cdecl _ismbstrail(const UCH *start, const UCH *p)
{
    const UCH *q = start;
    while (q < p) {
        int n = mbsize(q);
        if (q + n > p)
            return q + 1 == p ? -1 : 0;
        q += n;
    }
    return 0;
}

int __cdecl _ismbclegal(unsigned c)
{
    return LEAD(c >> 8) && TRAIL(c & 0xFF);
}

static int dbcs(unsigned c)
{
    return c > 0xFF;
}

int __cdecl _ismbcalpha(unsigned c) { return dbcs(c) ? 0 : _ismbbalpha(c); }
int __cdecl _ismbcdigit(unsigned c) { return dbcs(c) ? 0 : isdigit(c); }
int __cdecl _ismbcspace(unsigned c) { return dbcs(c) ? (crt_mbcodepage == 932 && c == 0x8140) : isspace(c); }
int __cdecl _ismbcprint(unsigned c) { return dbcs(c) ? _ismbclegal(c) : _ismbbprint(c); }
int __cdecl _ismbcupper(unsigned c) { return dbcs(c) ? (crt_mbcodepage == 932 && c >= 0x8260 && c <= 0x8279) : isupper(c); }
int __cdecl _ismbclower(unsigned c) { return dbcs(c) ? (crt_mbcodepage == 932 && c >= 0x8281 && c <= 0x829A) : islower(c); }
int __cdecl _ismbcsymbol(unsigned c) { return crt_mbcodepage == 932 && c >= 0x8141 && c <= 0x81AC && c != 0x817F; }
int __cdecl _ismbchira(unsigned c) { return crt_mbcodepage == 932 && c >= 0x829F && c <= 0x82F1; }
int __cdecl _ismbckata(unsigned c) { return crt_mbcodepage == 932 && c >= 0x8340 && c <= 0x8396 && c != 0x837F; }
int __cdecl _ismbcl0(unsigned c) { return crt_mbcodepage == 932 && _ismbclegal(c) && c < 0x889F; }
int __cdecl _ismbcl1(unsigned c) { return crt_mbcodepage == 932 && _ismbclegal(c) && c >= 0x889F && c <= 0x9872; }
int __cdecl _ismbcl2(unsigned c) { return crt_mbcodepage == 932 && _ismbclegal(c) && c >= 0x989F && c <= 0xEA9E; }

int __cdecl _mbbtype(UCH c, int type)
{
    if (type == 1)                      /* (the previous byte a lead: this one a trail) */
        return TRAIL(c) ? 2 : -1;       /* _MBC_TRAIL, _MBC_ILLEGAL */
    return LEAD(c) ? 1 : 0;             /* _MBC_LEAD, _MBC_SINGLE */
}

int __cdecl _mbsbtype(const UCH *s, size_t n)
{
    const UCH *p = s, *end = s + n;
    int t = 0;
    while (p <= end) {
        if (!*p)
            return -1;
        if (p == end)
            return LEAD(*p) ? 1 : 0;
        if (LEAD(*p)) {
            if (p + 1 == end)
                return TRAIL(p[1]) ? 2 : -1;
            p += 2;
        } else
            p++;
        t++;
    }
    return 0;
}

/* ---- case and conversions ---- */

unsigned __cdecl _mbctolower(unsigned c)
{
    if (dbcs(c))
        return _ismbcupper(c) ? c + 0x21 : c;
    return (unsigned)tolower((int)c);
}

unsigned __cdecl _mbctoupper(unsigned c)
{
    if (dbcs(c))
        return _ismbclower(c) ? c - 0x21 : c;
    return (unsigned)toupper((int)c);
}

unsigned __cdecl _mbctohira(unsigned c)
{
    return _ismbckata(c) && c <= 0x8393 ? (c >= 0x8380 ? c - 0xA2 : c - 0xA1) : c;
}

unsigned __cdecl _mbctokata(unsigned c)
{
    return _ismbchira(c) ? (c >= 0x82DE ? c + 0xA2 : c + 0xA1) : c;
}

unsigned __cdecl _mbcjistojms(unsigned c)
{
    unsigned hi = c >> 8, lo = c & 0xFF;
    if (crt_mbcodepage != 932 || hi < 0x21 || hi > 0x7E || lo < 0x21 || lo > 0x7E)
        return 0;
    lo += (hi & 1) ? 0x1F : 0x7D;
    if (lo >= 0x7F)
        lo++;
    hi = ((hi - 0x21) >> 1) + 0x81;
    if (hi > 0x9F)
        hi += 0x40;
    return hi << 8 | lo;
}

unsigned __cdecl _mbcjmstojis(unsigned c)
{
    unsigned hi = c >> 8, lo = c & 0xFF;
    if (crt_mbcodepage != 932 || !_ismbclegal(c))
        return 0;
    if (hi >= 0xE0)
        hi -= 0x40;
    hi = (hi - 0x81) * 2 + 0x21;
    if (lo >= 0x9F) {
        hi++;
        lo -= 0x7E;
    } else {
        if (lo > 0x7F)
            lo--;
        lo -= 0x1F;
    }
    return hi << 8 | lo;
}

/* single-byte ASCII and kana to their double-byte forms on 932 */
unsigned __cdecl _mbbtombc(unsigned c)
{
    if (crt_mbcodepage != 932)
        return c;
    if (c >= '0' && c <= '9')
        return c + 0x821F;
    if (c >= 'A' && c <= 'Z')
        return c + 0x821F;
    if (c >= 'a' && c <= 'z')
        return c + 0x8220;
    if (c == ' ')
        return 0x8140;
    return c;
}

unsigned __cdecl _mbctombb(unsigned c)
{
    if (crt_mbcodepage != 932)
        return c;
    if (c >= 0x824F && c <= 0x8258)
        return c - 0x821F;
    if (c >= 0x8260 && c <= 0x8279)
        return c - 0x821F;
    if (c >= 0x8281 && c <= 0x829A)
        return c - 0x8220;
    if (c == 0x8140)
        return ' ';
    return c;
}

/* ---- strings ---- */

size_t __cdecl _mbclen(const UCH *s)
{
    return (size_t)mbsize(s);
}

void __cdecl _mbccpy(UCH *d, const UCH *s)
{
    d[0] = s[0];
    if (LEAD(s[0]) && s[1])
        d[1] = s[1];
}

size_t __cdecl _mbslen(const UCH *s)
{
    size_t n = 0;
    while (*s) {
        s += mbsize(s);
        n++;
    }
    return n;
}

size_t __cdecl _mbstrlen(const char *s)
{
    return _mbslen((const UCH *)s);
}

UCH *__cdecl _mbsinc(const UCH *s)
{
    return (UCH *)s + mbsize(s);
}

UCH *__cdecl _mbsninc(const UCH *s, size_t n)
{
    if (!s)
        return 0;
    while (n-- && *s)
        s += mbsize(s);
    return (UCH *)s;
}

UCH *__cdecl _mbsdec(const UCH *start, const UCH *p)
{
    const UCH *q = start, *last = 0;
    if (p <= start)
        return 0;
    while (q < p) {
        last = q;
        q += mbsize(q);
    }
    return (UCH *)last;
}

unsigned __cdecl _mbsnextc(const UCH *s)
{
    return mbchar(s);
}

size_t __cdecl _mbsnccnt(const UCH *s, size_t n)
{
    size_t k = 0;
    const UCH *e = s + n;
    while (s < e && *s) {
        s += mbsize(s);
        k++;
    }
    return k;
}

size_t __cdecl _mbsnbcnt(const UCH *s, size_t n)
{
    const UCH *p = s;
    while (n-- && *p)
        p += mbsize(p);
    return (size_t)(p - s);
}

UCH *__cdecl _mbschr(const UCH *s, unsigned c)
{
    for (; *s; s += mbsize(s))
        if (mbchar(s) == c)
            return (UCH *)s;
    return c ? 0 : (UCH *)s;
}

UCH *__cdecl _mbsrchr(const UCH *s, unsigned c)
{
    const UCH *r = 0;
    for (; *s; s += mbsize(s))
        if (mbchar(s) == c)
            r = s;
    return c ? (UCH *)r : (UCH *)s;
}

UCH *__cdecl _mbsstr(const UCH *s, const UCH *f)
{
    size_t n = strlen((const char *)f);
    if (!n)
        return (UCH *)s;
    for (; *s; s += mbsize(s))
        if (!memcmp(s, f, n))
            return (UCH *)s;
    return 0;
}

UCH *__cdecl _mbscpy(UCH *d, const UCH *s)
{
    return (UCH *)strcpy((char *)d, (const char *)s);
}

UCH *__cdecl _mbscat(UCH *d, const UCH *s)
{
    return (UCH *)strcat((char *)d, (const char *)s);
}

UCH *__cdecl _mbsdup(const UCH *s)
{
    return (UCH *)_strdup((const char *)s);
}

int __cdecl _mbscmp(const UCH *a, const UCH *b)
{
    for (;;) {
        unsigned x = mbchar(a), y = mbchar(b);
        if (x != y)
            return x < y ? -1 : 1;
        if (!x)
            return 0;
        a += mbsize(a);
        b += mbsize(b);
    }
}

int __cdecl _mbsicmp(const UCH *a, const UCH *b)
{
    for (;;) {
        unsigned x = _mbctolower(mbchar(a)), y = _mbctolower(mbchar(b));
        if (x != y)
            return x < y ? -1 : 1;
        if (!x)
            return 0;
        a += mbsize(a);
        b += mbsize(b);
    }
}

int __cdecl _mbsncmp(const UCH *a, const UCH *b, size_t n)
{
    for (; n; n--) {
        unsigned x = mbchar(a), y = mbchar(b);
        if (x != y)
            return x < y ? -1 : 1;
        if (!x)
            return 0;
        a += mbsize(a);
        b += mbsize(b);
    }
    return 0;
}

int __cdecl _mbsnicmp(const UCH *a, const UCH *b, size_t n)
{
    for (; n; n--) {
        unsigned x = _mbctolower(mbchar(a)), y = _mbctolower(mbchar(b));
        if (x != y)
            return x < y ? -1 : 1;
        if (!x)
            return 0;
        a += mbsize(a);
        b += mbsize(b);
    }
    return 0;
}

int __cdecl _mbsnbcmp(const UCH *a, const UCH *b, size_t n)
{
    return strncmp((const char *)a, (const char *)b, n);
}

int __cdecl _mbsnbicmp(const UCH *a, const UCH *b, size_t n)
{
    return _strnicmp((const char *)a, (const char *)b, n);
}

int __cdecl strncmp(const char *, const char *, size_t);

UCH *__cdecl _mbsncpy(UCH *d, const UCH *s, size_t n)
{
    UCH *r = d;
    while (n && *s) {
        int k = mbsize(s);
        *d++ = *s++;
        if (k == 2)
            *d++ = *s++;
        n--;
    }
    while (n--)
        *d++ = 0;
    return r;
}

UCH *__cdecl _mbsnbcpy(UCH *d, const UCH *s, size_t n)
{
    return (UCH *)strncpy((char *)d, (const char *)s, n);
}

UCH *__cdecl _mbsncat(UCH *d, const UCH *s, size_t n)
{
    UCH *p = d + strlen((char *)d);
    while (n && *s) {
        int k = mbsize(s);
        *p++ = *s++;
        if (k == 2)
            *p++ = *s++;
        n--;
    }
    *p = 0;
    return d;
}

UCH *__cdecl _mbsnbcat(UCH *d, const UCH *s, size_t n)
{
    UCH *p = d + strlen((char *)d);
    while (n-- && *s)
        *p++ = *s++;
    *p = 0;
    return d;
}

size_t __cdecl _mbsspn(const UCH *s, const UCH *set)
{
    const UCH *p = s;
    while (*p && _mbschr(set, mbchar(p)))
        p += mbsize(p);
    return _mbsnccnt(s, (size_t)(p - s));
}

UCH *__cdecl _mbsspnp(const UCH *s, const UCH *set)
{
    while (*s && _mbschr(set, mbchar(s)))
        s += mbsize(s);
    return *s ? (UCH *)s : 0;
}

size_t __cdecl _mbscspn(const UCH *s, const UCH *set)
{
    const UCH *p = s;
    while (*p && !_mbschr(set, mbchar(p)))
        p += mbsize(p);
    return _mbsnccnt(s, (size_t)(p - s));
}

UCH *__cdecl _mbspbrk(const UCH *s, const UCH *set)
{
    for (; *s; s += mbsize(s))
        if (_mbschr(set, mbchar(s)))
            return (UCH *)s;
    return 0;
}

UCH *__cdecl _mbstok(UCH *s, const UCH *set)
{
    static UCH *next;
    UCH *t;
    if (!s)
        s = next;
    if (!s)
        return 0;
    while (*s && _mbschr(set, mbchar(s)))
        s += mbsize(s);
    if (!*s) {
        next = 0;
        return 0;
    }
    t = s;
    while (*t && !_mbschr(set, mbchar(t)))
        t += mbsize(t);
    if (*t) {
        int k = mbsize(t);
        *t = 0;
        if (k == 2)
            t[1] = 0;
        t += k;
    }
    next = t;
    return s;
}

UCH *__cdecl _mbslwr(UCH *s)
{
    UCH *p = s;
    while (*p) {
        unsigned c = _mbctolower(mbchar(p));
        if (mbsize(p) == 2) {
            p[0] = (UCH)(c >> 8);
            p[1] = (UCH)c;
            p += 2;
        } else
            *p++ = (UCH)c;
    }
    return s;
}

UCH *__cdecl _mbsupr(UCH *s)
{
    UCH *p = s;
    while (*p) {
        unsigned c = _mbctoupper(mbchar(p));
        if (mbsize(p) == 2) {
            p[0] = (UCH)(c >> 8);
            p[1] = (UCH)c;
            p += 2;
        } else
            *p++ = (UCH)c;
    }
    return s;
}

UCH *__cdecl _mbsrev(UCH *s)
{
    size_t n = strlen((char *)s);
    UCH *t = (UCH *)malloc(n + 1), *p = s;
    size_t k = n;
    if (!t)
        return s;
    t[n] = 0;
    while (*p) {
        int m = mbsize(p);
        k -= m;
        memcpy(t + k, p, m);
        p += m;
    }
    memcpy(s, t, n);
    free(t);
    return s;
}

UCH *__cdecl _mbsset(UCH *s, unsigned c)
{
    UCH *p = s;
    while (*p) {
        if (c > 0xFF && p[1]) {
            p[0] = (UCH)(c >> 8);
            p[1] = (UCH)c;
            p += 2;
        } else
            *p++ = (UCH)c;
    }
    return s;
}

UCH *__cdecl _mbsnset(UCH *s, unsigned c, size_t n)
{
    UCH *p = s;
    while (*p && n--) {
        if (c > 0xFF && p[1]) {
            p[0] = (UCH)(c >> 8);
            p[1] = (UCH)c;
            p += 2;
        } else
            *p++ = (UCH)c;
    }
    return s;
}

UCH *__cdecl _mbsnbset(UCH *s, unsigned c, size_t n)
{
    UCH *p = s;
    while (*p && n) {
        if (c > 0xFF && n > 1 && p[1]) {
            p[0] = (UCH)(c >> 8);
            p[1] = (UCH)c;
            p += 2;
            n -= 2;
        } else {
            *p++ = (UCH)c;
            n--;
        }
    }
    return s;
}
