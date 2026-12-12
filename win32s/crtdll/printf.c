/*
 * printf.c - w16's CRTDLL: formatted output, its engine and the printf
 * family, narrow and wide. As 3.1's Win32s's CRTDLL formats (W32CRT):
 * exponents of three digits ("1.234568e+004"), %g without trailing zeros
 * unless #, %p eight upper-case hex digits, a null %s "(null)", infinity
 * and NaN as "1.#INF", "1.#QNAN" and "-1.#IND" padded like digits; %S and
 * %C (and %ls, %lc) a wide string or character in narrow output, %s and
 * %c in wide output wide (%hs, %hc narrow).
 */
#include "crt.h"

int crt_classify(double v);

typedef struct {
    crt_out out;
    void *ctx;
    int n;
    int err;
} OUT;

static void emit(OUT *o, const char *s, int n)
{
    if (n <= 0 || o->err)
        return;
    if (o->out(o->ctx, s, n) < 0)
        o->err = 1;
    else
        o->n += n;
}

static void pad(OUT *o, char c, int n)
{
    char b[32];
    int i;
    for (i = 0; i < 32; i++)
        b[i] = c;
    while (n > 0) {
        emit(o, b, n > 32 ? 32 : n);
        n -= 32;
    }
}

#define F_LEFT 1
#define F_PLUS 2
#define F_SPACE 4
#define F_ALT 8
#define F_ZERO 16

/* a field: prefix (sign, 0x), zeros, body, with the width */
static void field(OUT *o, int flags, int width, const char *pre, int npre, int zeros, const char *body, int nbody)
{
    int len = npre + zeros + nbody;
    if (!(flags & F_LEFT) && !(flags & F_ZERO))
        pad(o, ' ', width - len);
    emit(o, pre, npre);
    if (!(flags & F_LEFT) && (flags & F_ZERO))
        pad(o, '0', width - len);
    pad(o, '0', zeros);
    emit(o, body, nbody);
    if (flags & F_LEFT)
        pad(o, ' ', width - len);
}

static char digbuf[1300];

/* a double in %e, %f or %g form into out (the sign apart) */
static int fmt_float(double v, char conv, int prec, int flags, char *out, int *neg)
{
    int cls = crt_classify(v), dec, n = 0, i, g = (conv == 'g' || conv == 'G'), up = conv >= 'A' && conv <= 'Z';
    char *d = digbuf;
    if (prec < 0)
        prec = 6;
    if (prec > 1000)
        prec = 1000;
    if (cls) {
        /* 1.#INF, 1.#QNAN, 1.#IND: the digits "1#INF" and so on */
        const char *t = cls == 1 ? "1#INF" : cls == 3 ? "1#IND" : "1#QNAN";
        DWORD *w = (DWORD *)&v;
        int fr = (int)strlen(t) - 1;    /* the characters after the point */
        *neg = (w[1] & 0x80000000UL) != 0;
        out[n++] = '1';
        out[n++] = '.';
        if (g) {
            for (i = 1; t[i]; i++)
                out[n++] = t[i];
        } else {
            for (i = 1; t[i] && i <= prec; i++)
                out[n++] = t[i];
            for (; fr < prec; fr++)
                out[n++] = '0';
            if (prec == 0)
                n = 1;
            if (conv == 'e' || conv == 'E') {
                memcpy(out + n, up ? "E+000" : "e+000", 5);
                n += 5;
            }
        }
        out[n] = 0;
        return n;
    }
    if (g) {
        int P = prec ? prec : 1, X;
        crt_cvt(v, P, 0, d, &dec, neg);
        X = d[0] && d[0] != '0' ? dec - 1 : 0;
        if (X < -4 || X >= P) {
            conv = up ? 'E' : 'e';
            prec = P - 1;
        } else {
            conv = 'f';
            prec = P - 1 - X;
        }
        /* the digits again in the chosen form, then trailing zeros cut */
    }
    if (conv == 'f') {
        crt_cvt(v, prec, 1, d, &dec, neg);
        if (dec <= 0) {
            out[n++] = '0';
            if (prec || (flags & F_ALT))
                out[n++] = '.';
            for (i = 0; i < prec; i++)
                out[n++] = i < -dec ? '0' : d[i + dec] ? d[i + dec] : '0';
        } else {
            for (i = 0; i < dec; i++)
                out[n++] = d[i] ? d[i] : '0';
            if (prec || (flags & F_ALT))
                out[n++] = '.';
            for (i = 0; i < prec; i++)
                out[n++] = d[dec + i] ? d[dec + i] : '0';
        }
    } else {
        int ex;
        crt_cvt(v, prec + 1, 0, d, &dec, neg);
        ex = d[0] && d[0] != '0' ? dec - 1 : 0;
        out[n++] = d[0] ? d[0] : '0';
        if (prec || (flags & F_ALT))
            out[n++] = '.';
        for (i = 1; i <= prec; i++)
            out[n++] = d[i] ? d[i] : '0';
        out[n++] = up ? 'E' : 'e';
        out[n++] = ex < 0 ? '-' : '+';
        if (ex < 0)
            ex = -ex;
        out[n++] = (char)('0' + ex / 100 % 10);
        out[n++] = (char)('0' + ex / 10 % 10);
        out[n++] = (char)('0' + ex % 10);
    }
    out[n] = 0;
    if (g && !(flags & F_ALT)) {
        /* trailing zeros (and a bare point) off the mantissa */
        char *e = strchr(out, 'e'), *E = strchr(out, 'E'), *m;
        int tail = 0;
        if (!e)
            e = E;
        m = e ? e : out + n;
        if (strchr(out, '.')) {
            char *q = m;
            while (q > out && q[-1] == '0')
                q--;
            if (q > out && q[-1] == '.')
                q--;
            tail = (int)(m - q);
            if (tail) {
                memmove(q, m, strlen(m) + 1);
                n -= tail;
            }
        }
    }
    return n;
}

/* the engine; fmt is narrow or wide (fw), output narrow or wide (both
   through o, wide output as wchar_t bytes) */
static int engine(OUT *o, const void *fmtv, int fw, va_list ap)
{
    const char *fn = (const char *)fmtv;
    const wchar_t *fwp = (const wchar_t *)fmtv;
    char nb[1400];
    for (;;) {
        int c = fw ? *fwp : (BYTE)*fn;
        int flags = 0, width = 0, prec = -1, size = 0, neg = 0;
        if (!c)
            break;
        if (c != '%') {
            if (fw) {
                /* (a wide format's text through the code page: the
                   output widens it back) */
                char b[4];
                int k = WideCharToMultiByte(0, 0, fwp, 1, b, sizeof b, 0, 0);
                if (k <= 0) {
                    b[0] = '?';
                    k = 1;
                }
                emit(o, b, k);
                fwp++;
            } else {
                const char *s = fn;
                while (*fn && *fn != '%')
                    fn++;
                emit(o, s, (int)(fn - s));
            }
            continue;
        }
#define NEXT() (fw ? *++fwp : (BYTE)*++fn)
#define CUR() (fw ? *fwp : (BYTE)*fn)
        c = NEXT();
        for (;; c = NEXT()) {
            if (c == '-') flags |= F_LEFT;
            else if (c == '+') flags |= F_PLUS;
            else if (c == ' ') flags |= F_SPACE;
            else if (c == '#') flags |= F_ALT;
            else if (c == '0') flags |= F_ZERO;
            else break;
        }
        if (c == '*') {
            width = va_arg(ap, int);
            if (width < 0) {
                flags |= F_LEFT;
                width = -width;
            }
            c = NEXT();
        } else
            for (; c >= '0' && c <= '9'; c = NEXT())
                width = width * 10 + c - '0';
        if (c == '.') {
            prec = 0;
            c = NEXT();
            if (c == '*') {
                prec = va_arg(ap, int);
                c = NEXT();
            } else
                for (; c >= '0' && c <= '9'; c = NEXT())
                    prec = prec * 10 + c - '0';
        }
        if (c == 'h' || c == 'l' || c == 'L' || c == 'w' || c == 'F' || c == 'N') {
            size = c;
            c = NEXT();
        }
        if (fw)
            fwp++;
        else
            fn++;
        switch (c) {
        case 'd':
        case 'i':
        case 'u':
        case 'o':
        case 'x':
        case 'X': {
            unsigned long v;
            char body[40];
            int nb2 = 0, base = c == 'o' ? 8 : (c == 'x' || c == 'X') ? 16 : 10, zeros = 0;
            const char *dig = c == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            char pre[4];
            int npre = 0;
            if (c == 'd' || c == 'i') {
                long s = size == 'h' ? (short)va_arg(ap, int) : va_arg(ap, long);
                neg = s < 0;
                v = neg ? (unsigned long)-s : (unsigned long)s;
            } else {
                v = size == 'h' ? (unsigned short)va_arg(ap, int) : va_arg(ap, unsigned long);
            }
            {
                char t[40];
                int k = 0;
                while (v) {
                    t[k++] = dig[v % (unsigned)base];
                    v /= (unsigned)base;
                }
                if (c == 'o' && (flags & F_ALT) && (!k || t[k - 1] != '0'))
                    t[k++] = '0';
                while (k)
                    body[nb2++] = t[--k];
            }
            if (prec >= 0) {
                flags &= ~F_ZERO;
                zeros = prec > nb2 ? prec - nb2 : 0;
            } else if (!nb2)
                body[nb2++] = '0';
            if (neg)
                pre[npre++] = '-';
            else if ((c == 'd' || c == 'i') && (flags & F_PLUS))
                pre[npre++] = '+';
            else if ((c == 'd' || c == 'i') && (flags & F_SPACE))
                pre[npre++] = ' ';
            if ((c == 'x' || c == 'X') && (flags & F_ALT) && nb2 && !(nb2 == 1 && body[0] == '0')) {
                pre[npre++] = '0';
                pre[npre++] = (char)c;
            }
            field(o, flags, width, pre, npre, zeros, body, nb2);
            break;
        }
        case 'p': {
            unsigned long v = (unsigned long)va_arg(ap, void *);
            char body[8];
            int k;
            for (k = 7; k >= 0; k--) {
                body[k] = "0123456789ABCDEF"[v & 15];
                v >>= 4;
            }
            field(o, flags & F_LEFT, width, "", 0, 0, body, 8);
            break;
        }
        case 'e':
        case 'E':
        case 'f':
        case 'g':
        case 'G': {
            double v = va_arg(ap, double);
            int n = fmt_float(v, (char)c, prec, flags, nb, &neg);
            char pre[2];
            int npre = 0;
            if (neg)
                pre[npre++] = '-';
            else if (flags & F_PLUS)
                pre[npre++] = '+';
            else if (flags & F_SPACE)
                pre[npre++] = ' ';
            field(o, flags, width, pre, npre, 0, nb, n);
            break;
        }
        case 'c':
        case 'C': {
            int wide = (c == 'C' && size != 'h') || (c == 'c' && (size == 'l' || size == 'w'));
            int v = va_arg(ap, int);
            char b[4];
            int n = 1;
            if (fw && c == 'c' && size != 'h')
                wide = 1;
            if (wide) {
                wchar_t w = (wchar_t)v;
                n = WideCharToMultiByte(0, 0, &w, 1, b, sizeof b, 0, 0);
                if (n <= 0) {
                    b[0] = '?';
                    n = 1;
                }
            } else
                b[0] = (char)v;
            field(o, flags & F_LEFT, width, "", 0, 0, b, n);
            break;
        }
        case 's':
        case 'S': {
            int wide = (c == 'S' && size != 'h') || (c == 's' && (size == 'l' || size == 'w'));
            const void *s = va_arg(ap, const void *);
            if (fw && c == 's' && size != 'h')
                wide = 1;
            if (!s) {
                s = wide ? (const void *)L"(null)" : "(null)";
            }
            if (wide) {
                const wchar_t *w = (const wchar_t *)s;
                int n = 0, k;
                while (w[n] && (prec < 0 || n < prec))
                    n++;
                k = WideCharToMultiByte(0, 0, w, n, nb, sizeof nb - 1, 0, 0);
                if (k < 0)
                    k = 0;
                field(o, flags & F_LEFT, width, "", 0, 0, nb, k);
            } else {
                const char *t = (const char *)s;
                int n = 0;
                while (t[n] && (prec < 0 || n < prec))
                    n++;
                field(o, flags & F_LEFT, width, "", 0, 0, t, n);
            }
            break;
        }
        case 'n': {
            void *p = va_arg(ap, void *);
            if (size == 'h')
                *(short *)p = (short)o->n;
            else
                *(int *)p = o->n;
            break;
        }
        case 0:
            return o->err ? -1 : o->n;
        default: {
            char b = (char)c;
            emit(o, &b, 1);
            break;
        }
        }
    }
    return o->err ? -1 : o->n;
}

int crt_format(crt_out out, void *ctx, const char *fmt, va_list ap)
{
    OUT o;
    o.out = out;
    o.ctx = ctx;
    o.n = 0;
    o.err = 0;
    return engine(&o, fmt, 0, ap);
}

/* ---- the outputs ---- */

typedef struct {
    char *p;
    int left;                           /* -1: no limit */
} SOUT;

static int to_string(void *c, const char *s, int n)
{
    SOUT *o = (SOUT *)c;
    if (o->left >= 0) {
        if (n > o->left) {
            memcpy(o->p, s, o->left);
            o->p += o->left;
            o->left = 0;
            return -1;
        }
        o->left -= n;
    }
    memcpy(o->p, s, n);
    o->p += n;
    return n;
}

static int to_file(void *c, const char *s, int n)
{
    FILE *f = (FILE *)c;
    int i;
    for (i = 0; i < n; i++)
        if ((--f->_cnt >= 0 ? 0xFF & (*f->_ptr++ = s[i]) : crt_flsbuf((BYTE)s[i], f)) == EOF)
            return -1;
    return n;
}

int __cdecl vsprintf(char *buf, const char *fmt, va_list ap)
{
    SOUT o;
    int r;
    o.p = buf;
    o.left = -1;
    r = crt_format(to_string, &o, fmt, ap);
    *o.p = 0;
    return r;
}

int __cdecl sprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vsprintf(buf, fmt, ap);
    va_end(ap);
    return r;
}

int __cdecl _vsnprintf(char *buf, size_t n, const char *fmt, va_list ap)
{
    SOUT o;
    int r;
    o.p = buf;
    o.left = (int)n;
    r = crt_format(to_string, &o, fmt, ap);
    if (r >= 0 && o.left > 0)
        *o.p = 0;
    return r < 0 || (r >= 0 && r > (int)n) ? -1 : r;
}

int __cdecl _snprintf(char *buf, size_t n, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = _vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return r;
}

static int file_out(FILE *f, const char *fmt, va_list ap)
{
    int r = crt_format(to_file, f, fmt, ap);
    if (crt_fd[f->_file & (NFD - 1)].flags & FD_DEV)
        crt_flush(f);
    return r;
}

int __cdecl vfprintf(FILE *f, const char *fmt, va_list ap)
{
    return file_out(f, fmt, ap);
}

int __cdecl fprintf(FILE *f, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = file_out(f, fmt, ap);
    va_end(ap);
    return r;
}

int __cdecl vprintf(const char *fmt, va_list ap)
{
    return file_out(&crt_iob[1], fmt, ap);
}

int __cdecl printf(const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = file_out(&crt_iob[1], fmt, ap);
    va_end(ap);
    return r;
}

/* ---- wide output: the engine's bytes, widened (each a character
   through the code page) ---- */

typedef struct {
    wchar_t *p;
    int left;
    FILE *f;
} WOUT;

static int to_wide(void *c, const char *s, int n)
{
    WOUT *o = (WOUT *)c;
    int i;
    for (i = 0; i < n; i++) {
        wchar_t w;
        if ((BYTE)s[i] < 0x80)
            w = (BYTE)s[i];
        else if (MultiByteToWideChar(0, 0, s + i, 1, &w, 1) != 1)
            w = (BYTE)s[i];
        if (o->f) {
            if (fputwc(w, o->f) == WEOF)
                return -1;
            continue;
        }
        if (o->left >= 0) {
            if (!o->left)
                return -1;
            o->left--;
        }
        *o->p++ = w;
    }
    return n;
}

wint_t __cdecl fputwc(wint_t, FILE *);

/* a wide format to a narrow one (its literal text through the code page)
   for the engine: the specifications are ASCII */
static char *narrow_fmt(const wchar_t *f)
{
    int n = (int)wcslen(f), k;
    char *b = (char *)malloc(n * 2 + 1);
    if (!b)
        return 0;
    k = WideCharToMultiByte(0, 0, f, n, b, n * 2, 0, 0);
    if (k < 0)
        k = 0;
    b[k] = 0;
    return b;
}

static int wengine(WOUT *wo, const wchar_t *fmt, va_list ap)
{
    OUT o;
    o.out = to_wide;
    o.ctx = wo;
    o.n = 0;
    o.err = 0;
    /* (the engine reads the wide format itself; %s and %c are then wide) */
    return engine(&o, fmt, 1, ap);
}

int crt_wformat(crt_out out, void *ctx, const wchar_t *fmt, va_list ap)
{
    OUT o;
    o.out = out;
    o.ctx = ctx;
    o.n = 0;
    o.err = 0;
    return engine(&o, fmt, 1, ap);
}

int __cdecl vswprintf(wchar_t *buf, const wchar_t *fmt, va_list ap)
{
    WOUT o;
    int r;
    o.p = buf;
    o.left = -1;
    o.f = 0;
    r = wengine(&o, fmt, ap);
    *o.p = 0;
    return r;
}

int __cdecl swprintf(wchar_t *buf, const wchar_t *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vswprintf(buf, fmt, ap);
    va_end(ap);
    return r;
}

int __cdecl _vsnwprintf(wchar_t *buf, size_t n, const wchar_t *fmt, va_list ap)
{
    WOUT o;
    int r;
    o.p = buf;
    o.left = (int)n;
    o.f = 0;
    r = wengine(&o, fmt, ap);
    if (r >= 0 && o.left > 0)
        *o.p = 0;
    return r < 0 || r > (int)n ? -1 : r;
}

int __cdecl _snwprintf(wchar_t *buf, size_t n, const wchar_t *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = _vsnwprintf(buf, n, fmt, ap);
    va_end(ap);
    return r;
}

int __cdecl vfwprintf(FILE *f, const wchar_t *fmt, va_list ap)
{
    WOUT o;
    o.p = 0;
    o.left = -1;
    o.f = f;
    return wengine(&o, fmt, ap);
}

int __cdecl fwprintf(FILE *f, const wchar_t *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vfwprintf(f, fmt, ap);
    va_end(ap);
    return r;
}

int __cdecl vwprintf(const wchar_t *fmt, va_list ap)
{
    return vfwprintf(&crt_iob[1], fmt, ap);
}

int __cdecl wprintf(const wchar_t *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vfwprintf(&crt_iob[1], fmt, ap);
    va_end(ap);
    return r;
}

/* (narrow_fmt is kept for the scanners' use) */
char *crt_narrow_fmt(const wchar_t *f)
{
    return narrow_fmt(f);
}
