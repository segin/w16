/*
 * misc.c - w16's USER32: what needs no 16-bit USER, done here in 32 bits
 * (rectangles, the Unicode character functions, wsprintf), and the
 * character functions that convert in place.
 */
#include "thunk32.h"
#include "user32i.h"

typedef struct { s32 left, top, right, bottom; } RECT32;

/* ---- rectangles ---- */

u32 __stdcall SetRect(RECT32 *r, s32 l, s32 t, s32 rr, s32 b)
{
    if (!r)
        return 0;
    r->left = l; r->top = t; r->right = rr; r->bottom = b;
    return 1;
}

u32 __stdcall SetRectEmpty(RECT32 *r)
{
    return SetRect(r, 0, 0, 0, 0);
}

u32 __stdcall CopyRect(RECT32 *d, const RECT32 *s)
{
    if (!d || !s)
        return 0;
    *d = *s;
    return 1;
}

u32 __stdcall IsRectEmpty(const RECT32 *r)
{
    return !r || r->right <= r->left || r->bottom <= r->top;
}

u32 __stdcall EqualRect(const RECT32 *a, const RECT32 *b)
{
    if (!a || !b)
        return 0;
    return a->left == b->left && a->top == b->top && a->right == b->right &&
           a->bottom == b->bottom;
}

u32 __stdcall InflateRect(RECT32 *r, s32 dx, s32 dy)
{
    if (!r)
        return 0;
    r->left -= dx; r->right += dx; r->top -= dy; r->bottom += dy;
    return 1;
}

u32 __stdcall OffsetRect(RECT32 *r, s32 dx, s32 dy)
{
    if (!r)
        return 0;
    r->left += dx; r->right += dx; r->top += dy; r->bottom += dy;
    return 1;
}

u32 __stdcall PtInRect(const RECT32 *r, s32 x, s32 y)
{
    return r && x >= r->left && x < r->right && y >= r->top && y < r->bottom;
}

u32 __stdcall IntersectRect(RECT32 *d, const RECT32 *a, const RECT32 *b)
{
    if (!d || !a || !b)
        return 0;
    if (IsRectEmpty(a) || IsRectEmpty(b) || a->left >= b->right || b->left >= a->right ||
        a->top >= b->bottom || b->top >= a->bottom) {
        SetRectEmpty(d);
        return 0;
    }
    d->left = a->left > b->left ? a->left : b->left;
    d->top = a->top > b->top ? a->top : b->top;
    d->right = a->right < b->right ? a->right : b->right;
    d->bottom = a->bottom < b->bottom ? a->bottom : b->bottom;
    return 1;
}

u32 __stdcall UnionRect(RECT32 *d, const RECT32 *a, const RECT32 *b)
{
    if (!d || !a || !b)
        return 0;
    if (IsRectEmpty(a)) {
        if (IsRectEmpty(b)) {
            SetRectEmpty(d);
            return 0;
        }
        *d = *b;
        return 1;
    }
    if (IsRectEmpty(b)) {
        *d = *a;
        return 1;
    }
    d->left = a->left < b->left ? a->left : b->left;
    d->top = a->top < b->top ? a->top : b->top;
    d->right = a->right > b->right ? a->right : b->right;
    d->bottom = a->bottom > b->bottom ? a->bottom : b->bottom;
    return 1;
}

/* a with b taken away, when b covers a whole side of a; else a */
u32 __stdcall SubtractRect(RECT32 *d, const RECT32 *a, const RECT32 *b)
{
    RECT32 t, r;
    if (!d || !a || !b)
        return 0;
    r = *a;
    if (IntersectRect(&t, a, b)) {
        if (t.top == r.top && t.bottom == r.bottom) {
            if (t.left == r.left)
                r.left = t.right;
            else if (t.right == r.right)
                r.right = t.left;
        } else if (t.left == r.left && t.right == r.right) {
            if (t.top == r.top)
                r.top = t.bottom;
            else if (t.bottom == r.bottom)
                r.bottom = t.top;
        }
    }
    *d = r;
    return !IsRectEmpty(&r);
}

/* ---- characters ---- */

static u32 ansi_case(const char *name, u32 *cache, u32 p)
{
    T16ARGS a;
    u32 p16, r;
    if (!*cache)
        *cache = t32_proc("USER", name);
    a.n = 0;
    if (!(p >> 16)) {                   /* a character */
        t32_d(&a, p & 0xFFu);
        r = t32_call(*cache, &a);
        return r & 0xFFu;
    }
    p16 = t32_ptr((const void *)p, t32_slen((const char *)p) + 1);
    t32_d(&a, p16);
    t32_call(*cache, &a);
    t32_free(p16);
    return p;
}

u32 __stdcall CharLowerA(u32 p)
{
    static u32 f;
    return ansi_case("ANSILOWER", &f, p);
}

u32 __stdcall CharUpperA(u32 p)
{
    static u32 f;
    return ansi_case("ANSIUPPER", &f, p);
}

/* the buffer functions: a count of 0 is 64 KB to 3.1's, nothing to Win32 */
static u32 buf_case(const char *mod, const char *name, u32 *cache, char *b, u32 n)
{
    T16ARGS a;
    u32 p;
    if (!b || !n)
        return 0;
    if (n > 0xFFFFu)
        n = 0xFFFFu;
    if (!*cache)
        *cache = t32_proc(mod, name);
    p = t32_ptr(b, n);
    a.n = 0;
    t32_d(&a, p);
    t32_w(&a, n);
    t32_call(*cache, &a);
    t32_free(p);
    return n;
}

u32 __stdcall CharLowerBuffA(char *b, u32 n)
{
    static u32 f;
    return buf_case("USER", "ANSILOWERBUFF", &f, b, n);
}

u32 __stdcall CharUpperBuffA(char *b, u32 n)
{
    static u32 f;
    return buf_case("USER", "ANSIUPPERBUFF", &f, b, n);
}

static u32 oem_buf(const char *name, u32 *cache, const char *s, char *d, u32 n)
{
    T16ARGS a;
    u32 ps, pd;
    if (!s || !d || !n)
        return 1;
    if (n > 0xFFFFu)
        n = 0xFFFFu;
    if (!*cache)
        *cache = t32_proc("KEYBOARD", name);
    ps = t32_ptr(s, n);
    pd = t32_ptr(d, n);
    a.n = 0;
    t32_d(&a, ps);
    t32_d(&a, pd);
    t32_w(&a, n);
    t32_call(*cache, &a);
    t32_free(ps);
    t32_free(pd);
    return 1;
}

u32 __stdcall CharToOemBuffA(const char *s, char *d, u32 n)
{
    static u32 f;
    return oem_buf("ANSITOOEMBUFF", &f, s, d, n);
}

u32 __stdcall OemToCharBuffA(const char *s, char *d, u32 n)
{
    static u32 f;
    return oem_buf("OEMTOANSIBUFF", &f, s, d, n);
}

u32 __stdcall CharNextA(const char *p)
{
    return (u32)(p && *p ? p + 1 : p);
}

u32 __stdcall CharPrevA(const char *start, const char *p)
{
    return (u32)(p > start ? p - 1 : start);
}

static u32 oem_conv(const char *name, u32 *cache, const char *s, char *d)
{
    T16ARGS a;
    u32 ps, pd, n, r;
    if (!s || !d)
        return 0;
    if (!*cache)
        *cache = t32_proc("KEYBOARD", name);
    n = t32_slen(s) + 1;
    ps = t32_ptr(s, n);
    pd = t32_ptr(d, n);
    a.n = 0;
    t32_d(&a, ps);
    t32_d(&a, pd);
    r = t32_call(*cache, &a);
    t32_free(ps);
    t32_free(pd);
    return (u32)(s32)(s16)r;            /* the driver's -1 (3.1's Win32s) */
}

u32 __stdcall CharToOemA(const char *s, char *d)
{
    static u32 f;
    return oem_conv("ANSITOOEM", &f, s, d);
}

u32 __stdcall OemToCharA(const char *s, char *d)
{
    static u32 f;
    return oem_conv("OEMTOANSI", &f, s, d);
}

/* Unicode: ASCII and Latin-1 (Win32s has no Unicode beyond these few) */
static u32 wlower(u32 c)
{
    if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7))
        return c + 32;
    return c;
}

static u32 wupper(u32 c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7))
        return c - 32;
    return c;
}

static u32 wcase(u32 p, int up)
{
    u16 *s;
    if (!(p >> 16))
        return up ? wupper(p & 0xFFFFu) : wlower(p & 0xFFFFu);
    for (s = (u16 *)p; *s; s++)
        *s = (u16)(up ? wupper(*s) : wlower(*s));
    return p;
}

u32 __stdcall CharLowerW(u32 p)
{
    return wcase(p, 0);
}

u32 __stdcall CharUpperW(u32 p)
{
    return wcase(p, 1);
}

u32 __stdcall CharLowerBuffW(u16 *s, u32 n)
{
    u32 i;
    for (i = 0; s && i < n; i++)
        s[i] = (u16)wlower(s[i]);
    return n;
}

u32 __stdcall CharUpperBuffW(u16 *s, u32 n)
{
    u32 i;
    for (i = 0; s && i < n; i++)
        s[i] = (u16)wupper(s[i]);
    return n;
}

u32 __stdcall IsCharAlphaW(u32 c)
{
    c &= 0xFFFFu;
    return wlower(c) != c || wupper(c) != c || c == 0xDF || c == 0xFF;
}

u32 __stdcall IsCharAlphaNumericW(u32 c)
{
    c &= 0xFFFFu;
    return IsCharAlphaW(c) || (c >= '0' && c <= '9');
}

/* ---- wsprintf: Windows' formats (%[-][#][0][width][.prec][l|h]
   c, C, d, i, u, x, X, s, S, %); at most 1024 characters out ---- */

static u32 fmt(char *out, const char *f, const u32 *ap)
{
    u32 n = 0;
#define PUT(ch) do { if (n < 1024) out[n] = (char)(ch); n++; } while (0)
    while (*f) {
        int left = 0, zero = 0, alt = 0, width = 0, prec = -1, i, len;
        char buf[16], *s, conv;
        u32 v;
        if (*f != '%') {
            PUT(*f++);
            continue;
        }
        f++;
        for (;; f++) {
            if (*f == '-') left = 1;
            else if (*f == '0') zero = 1;
            else if (*f == '#') alt = 1;
            else break;
        }
        while (*f >= '0' && *f <= '9')
            width = width * 10 + (*f++ - '0');
        if (*f == '.') {
            prec = 0;
            for (f++; *f >= '0' && *f <= '9'; f++)
                prec = prec * 10 + (*f - '0');
        }
        if (*f == 'l' || *f == 'h' || *f == 'L')
            f++;
        conv = *f ? *f++ : 0;
        s = buf;
        len = 0;
        switch (conv) {
        case 'c': case 'C':
            buf[0] = (char)*ap++;
            len = 1;
            break;
        case 's':
            s = (char *)*ap++;
            if (!s)
                s = "(null)";
            while (s[len] && (prec < 0 || len < prec))
                len++;
            break;
        case 'S': {                     /* a Unicode string, its low bytes */
            const u16 *w = (const u16 *)*ap++;
            static char wb[256];
            while (w && w[len] && len < 255 && (prec < 0 || len < prec)) {
                wb[len] = (char)w[len];
                len++;
            }
            s = wb;
            break;
        }
        case 'd': case 'i': case 'u': case 'x': case 'X': {
            char t[12];
            int k = 0, neg = 0;
            const char *dig = conv == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            u32 base = (conv == 'x' || conv == 'X') ? 16 : 10;
            v = *ap++;
            if ((conv == 'd' || conv == 'i') && (s32)v < 0) {
                neg = 1;
                v = (u32)-(s32)v;
            }
            do t[k++] = dig[v % base]; while (v /= base);
            if (neg)
                buf[len++] = '-';
            else if (alt && base == 16) {
                buf[len++] = '0';
                buf[len++] = conv;
            }
            for (i = k; i < prec && len < 4; i++)
                buf[len++] = '0';
            while (k)
                buf[len++] = t[--k];
            break;
        }
        case '%':
            buf[0] = '%';
            len = 1;
            break;
        default:
            if (conv)
                PUT(conv);
            continue;
        }
        if (!left)
            for (i = len; i < width; i++)
                PUT(zero && conv != 's' ? '0' : ' ');
        for (i = 0; i < len; i++)
            PUT(s[i]);
        if (left)
            for (i = len; i < width; i++)
                PUT(' ');
    }
    if (n >= 1024)
        n = 1023;
    out[n] = 0;
    return n;
#undef PUT
}

u32 __stdcall wvsprintfA(char *out, const char *f, const u32 *ap)
{
    if (!out || !f)
        return 0;
    return fmt(out, f, ap);
}

u32 __cdecl wsprintfA(char *out, const char *f, ...)
{
    if (!out || !f)
        return 0;
    return fmt(out, f, (const u32 *)(&f + 1));
}

/**
 * @brief wsprintfW: Win32s's is a stub (W32NP, tests/win32s/w32np.c, on
 *        3.1): 0, last error 78h, nothing written.
 * @return 0
 */
u32 __cdecl wsprintfW(void *out, const void *f, ...)
{
    (void)out, (void)f;
    SetLastError(0x78);
    return 0;
}

/* ---- LOGFONT, 16 bits to Win32 (SystemParametersInfo) ---- */

void lf32_from16(u32 *d, const void *src)
{
    const s16 *s = (const s16 *)src;
    u32 i;
    for (i = 0; i < 5; i++)
        d[i] = (u32)(s32)s[i];          /* height, width, escapement, orientation, weight */
    t32_copy(&d[5], &s[5], 8 + 32);     /* the bytes and the face name */
}
