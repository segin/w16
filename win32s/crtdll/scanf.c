/*
 * scanf.c - w16's CRTDLL: formatted input, its engine and the scanf
 * family, narrow and wide: %d %i %u %o %x %p %e %f %g %s %c %[set] %n,
 * widths, * to skip, h, l and L sizes (%lf a double, %f a float; %ls and
 * %lc wide, in wide scanning %s and %c wide). The count of fields stored
 * back, EOF when the input ends before the first.
 */
#include "crt.h"

typedef struct {
    crt_in in;
    crt_unin un;
    void *ctx;
    int count;                          /* characters read */
} IN;

static int get(IN *s)
{
    int c = s->in(s->ctx);
    if (c != EOF)
        s->count++;
    return c;
}

static void unget(IN *s, int c)
{
    if (c != EOF) {
        s->un(s->ctx, c);
        s->count--;
    }
}

static int fmtc(const void *f, int fw, int i)
{
    return fw ? ((const wchar_t *)f)[i] : (BYTE)((const char *)f)[i];
}

static int engine(IN *s, const void *fmt, int fw, va_list ap)
{
    int i = 0, stored = 0, any = 0, c;
    for (;;) {
        int f = fmtc(fmt, fw, i);
        if (!f)
            break;
        if (isspace(f < 256 ? f : 0)) {
            do
                c = get(s);
            while (c != EOF && c < 256 && isspace(c));
            unget(s, c);
            while (fmtc(fmt, fw, i) && fmtc(fmt, fw, i) < 256 && isspace(fmtc(fmt, fw, i)))
                i++;
            continue;
        }
        if (f != '%' || fmtc(fmt, fw, i + 1) == '%') {
            if (f == '%')
                i++;
            c = get(s);
            if (c != f) {
                unget(s, c);
                return c == EOF && !any ? EOF : stored;
            }
            i++;
            continue;
        }
        {
            int skip = 0, width = 0, size = 0, conv;
            i++;
            if (fmtc(fmt, fw, i) == '*') {
                skip = 1;
                i++;
            }
            while (fmtc(fmt, fw, i) >= '0' && fmtc(fmt, fw, i) <= '9')
                width = width * 10 + fmtc(fmt, fw, i++) - '0';
            if (fmtc(fmt, fw, i) == 'h' || fmtc(fmt, fw, i) == 'l' || fmtc(fmt, fw, i) == 'L' ||
                fmtc(fmt, fw, i) == 'w' || fmtc(fmt, fw, i) == 'F' || fmtc(fmt, fw, i) == 'N')
                size = fmtc(fmt, fw, i++);
            conv = fmtc(fmt, fw, i++);
            if (!conv)
                break;
            if (conv != 'c' && conv != 'C' && conv != '[' && conv != 'n') {
                do
                    c = get(s);
                while (c != EOF && c < 256 && isspace(c));
                if (c == EOF)
                    return any ? stored : EOF;
                unget(s, c);
            }
            any = 1;
            switch (conv) {
            case 'n':
                if (!skip) {
                    if (size == 'h')
                        *va_arg(ap, short *) = (short)s->count;
                    else
                        *va_arg(ap, int *) = s->count;
                }
                break;
            case 'd':
            case 'i':
            case 'u':
            case 'o':
            case 'x':
            case 'X':
            case 'p': {
                char b[64];
                int n = 0, base = conv == 'o' ? 8 : (conv == 'x' || conv == 'X' || conv == 'p') ? 16 :
                                  conv == 'i' ? 0 : 10;
                if (!width || width > 63)
                    width = 63;
                c = get(s);
                if ((c == '+' || c == '-') && n < width) {
                    b[n++] = (char)c;
                    c = get(s);
                }
                if (base == 0 || base == 16) {
                    if (c == '0' && n < width) {
                        b[n++] = (char)c;
                        c = get(s);
                        if ((c == 'x' || c == 'X') && n < width) {
                            b[n++] = (char)c;
                            c = get(s);
                            base = 16;
                        } else if (!base)
                            base = 8;
                    } else if (!base)
                        base = 10;
                }
                while (c != EOF && n < width) {
                    int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 :
                            c >= 'A' && c <= 'Z' ? c - 'A' + 10 : 99;
                    if (d >= base)
                        break;
                    b[n++] = (char)c;
                    c = get(s);
                }
                unget(s, c);
                b[n] = 0;
                if (!n || ((b[0] == '+' || b[0] == '-') && n == 1))
                    return stored;
                if (!skip) {
                    unsigned long v = (conv == 'd' || conv == 'i') ? (unsigned long)strtol(b, 0, base) :
                                      strtoul(b, 0, base);
                    if (size == 'h')
                        *va_arg(ap, short *) = (short)v;
                    else
                        *va_arg(ap, long *) = (long)v;
                    stored++;
                }
                break;
            }
            case 'e':
            case 'E':
            case 'f':
            case 'g':
            case 'G': {
                char b[128];
                int n = 0, dot = 0, exp = 0;
                if (!width || width > 127)
                    width = 127;
                c = get(s);
                if ((c == '+' || c == '-') && n < width) {
                    b[n++] = (char)c;
                    c = get(s);
                }
                while (c != EOF && n < width) {
                    if (c >= '0' && c <= '9')
                        ;
                    else if (c == '.' && !dot && !exp)
                        dot = 1;
                    else if ((c == 'e' || c == 'E') && !exp && n) {
                        exp = 1;
                        b[n++] = (char)c;
                        c = get(s);
                        if ((c == '+' || c == '-') && n < width) {
                            b[n++] = (char)c;
                            c = get(s);
                        }
                        continue;
                    } else
                        break;
                    b[n++] = (char)c;
                    c = get(s);
                }
                unget(s, c);
                b[n] = 0;
                if (!n)
                    return stored;
                if (!skip) {
                    double v = strtod(b, 0);
                    if (size == 'l' || size == 'L')
                        *va_arg(ap, double *) = v;
                    else
                        *va_arg(ap, float *) = (float)v;
                    stored++;
                }
                break;
            }
            case 's':
            case 'S':
            case 'c':
            case 'C':
            case '[': {
                int wide = ((conv == 'S' || conv == 'C') && size != 'h') || size == 'l' || size == 'w' ||
                           (fw && size != 'h' && (conv == 's' || conv == 'c' || conv == '['));
                char *dn = 0;
                wchar_t *dw = 0;
                int n = 0, neg = 0, set_start = 0, set_end = 0;
                if (!skip) {
                    if (wide)
                        dw = va_arg(ap, wchar_t *);
                    else
                        dn = va_arg(ap, char *);
                }
                if (conv == '[') {
                    if (fmtc(fmt, fw, i) == '^') {
                        neg = 1;
                        i++;
                    }
                    set_start = i;
                    if (fmtc(fmt, fw, i) == ']')
                        i++;
                    while (fmtc(fmt, fw, i) && fmtc(fmt, fw, i) != ']')
                        i++;
                    set_end = i;
                    if (fmtc(fmt, fw, i))
                        i++;
                }
                if (!width)
                    width = (conv == 'c' || conv == 'C') ? 1 : 0x7FFFFFFF;
                for (;;) {
                    if (n >= width)
                        break;
                    c = get(s);
                    if (c == EOF)
                        break;
                    if ((conv == 's' || conv == 'S') && c < 256 && isspace(c)) {
                        unget(s, c);
                        break;
                    }
                    if (conv == '[') {
                        int k, in = 0;
                        for (k = set_start; k < set_end; k++) {
                            int a = fmtc(fmt, fw, k);
                            if (k + 2 < set_end && fmtc(fmt, fw, k + 1) == '-') {
                                int b2 = fmtc(fmt, fw, k + 2);
                                if (c >= (a < b2 ? a : b2) && c <= (a < b2 ? b2 : a))
                                    in = 1;
                                k += 2;
                            } else if (c == a)
                                in = 1;
                        }
                        if (in == neg) {
                            unget(s, c);
                            break;
                        }
                    }
                    if (dn)
                        dn[n] = (char)c;
                    if (dw)
                        dw[n] = (wchar_t)c;
                    n++;
                }
                if (!n)
                    return c == EOF && !stored ? EOF : stored;
                if (conv != 'c' && conv != 'C') {
                    if (dn)
                        dn[n] = 0;
                    if (dw)
                        dw[n] = 0;
                }
                if (!skip)
                    stored++;
                break;
            }
            default:
                return stored;
            }
        }
    }
    return stored;
}

int crt_scan(crt_in in, crt_unin un, void *ctx, const char *fmt, va_list ap)
{
    IN s;
    s.in = in;
    s.un = un;
    s.ctx = ctx;
    s.count = 0;
    return engine(&s, fmt, 0, ap);
}

int crt_wscan(crt_in in, crt_unin un, void *ctx, const wchar_t *fmt, va_list ap)
{
    IN s;
    s.in = in;
    s.un = un;
    s.ctx = ctx;
    s.count = 0;
    return engine(&s, fmt, 1, ap);
}

/* ---- the inputs ---- */

static int str_in(void *c)
{
    const char **p = (const char **)c;
    return **p ? (BYTE)*(*p)++ : EOF;
}

static void str_un(void *c, int ch)
{
    (void)ch;
    (*(const char **)c)--;
}

static int wstr_in(void *c)
{
    const wchar_t **p = (const wchar_t **)c;
    return **p ? *(*p)++ : EOF;
}

static void wstr_un(void *c, int ch)
{
    (void)ch;
    (*(const wchar_t **)c)--;
}

static int file_in(void *c)
{
    FILE *f = (FILE *)c;
    return --f->_cnt >= 0 ? 0xFF & *f->_ptr++ : crt_filbuf(f);
}

static void file_un(void *c, int ch)
{
    int __cdecl ungetc(int, FILE *);
    ungetc(ch, (FILE *)c);
}

wint_t __cdecl fgetwc(FILE *);
wint_t __cdecl ungetwc(wint_t, FILE *);

static int wfile_in(void *c)
{
    wint_t w = fgetwc((FILE *)c);
    return w == WEOF ? EOF : (int)w;
}

static void wfile_un(void *c, int ch)
{
    ungetwc((wint_t)ch, (FILE *)c);
}

int __cdecl sscanf(const char *str, const char *fmt, ...)
{
    va_list ap;
    int r;
    const char *p = str;
    va_start(ap, fmt);
    r = crt_scan(str_in, str_un, &p, fmt, ap);
    va_end(ap);
    return r;
}

int __cdecl fscanf(FILE *f, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = crt_scan(file_in, file_un, f, fmt, ap);
    va_end(ap);
    return r;
}

int __cdecl scanf(const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = crt_scan(file_in, file_un, &crt_iob[0], fmt, ap);
    va_end(ap);
    return r;
}

int __cdecl swscanf(const wchar_t *str, const wchar_t *fmt, ...)
{
    va_list ap;
    int r;
    const wchar_t *p = str;
    va_start(ap, fmt);
    r = crt_wscan(wstr_in, wstr_un, &p, fmt, ap);
    va_end(ap);
    return r;
}

int __cdecl fwscanf(FILE *f, const wchar_t *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = crt_wscan(wfile_in, wfile_un, f, fmt, ap);
    va_end(ap);
    return r;
}

int __cdecl wscanf(const wchar_t *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = crt_wscan(wfile_in, wfile_un, &crt_iob[0], fmt, ap);
    va_end(ap);
    return r;
}
