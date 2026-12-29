/**
 * @file str.c
 * @brief USER's string functions: AnsiUpper/Lower/Next/Prev, IsChar*,
 *        lstrcmp/lstrcmpi, wsprintf, LoadString.
 *
 * The character tables and the sort order are Windows 3.1's, observed with
 * probe US2 (tests/apps/us2.c; reference in tests/apps/us2ref.h and
 * ARCHITECTURE.md 10): the ANSI character set's letters are A-Z, a-z,
 * 8Ah 8Ch 9Ah 9Ch 9Fh and C0h-FFh except D7h and F7h; upper case pairs with
 * lower case 20h above it (8Ah/9Ah, 8Ch/9Ch, 9Fh/FFh); DFh and FFh have no
 * upper case. lstrcmp sorts by a weight per character (below); lstrcmpi
 * also folds case first.
 */
#include "user.h"

/* ---- memory ---- */

/** @brief Copies n bytes upwards, by words. */
static void copy_up(void __far *d, const void __far *s, WORD n);
#pragma aux copy_up = "push ds" "mov ds, dx" "cld" "shr cx, 1" "rep movsw" "adc cx, cx" "rep movsb" "pop ds" \
    parm [es di] [dx si] [cx] modify exact [cx si di];
/** @brief Copies n bytes downwards; d and s are the last ones. */
static void copy_down(void __far *d, const void __far *s, WORD n);
#pragma aux copy_down = "push ds" "mov ds, dx" "std" "rep movsb" "cld" "pop ds" \
    parm [es di] [dx si] [cx] modify exact [cx si di];
/** @brief Fills n bytes, by words. @param vv the byte, twice */
static void fill_up(void __far *d, WORD vv, WORD n);
#pragma aux fill_up = "cld" "shr cx, 1" "rep stosw" "adc cx, cx" "rep stosb" \
    parm [es di] [ax] [cx] modify exact [cx di];

/**
 * @brief Copies n bytes; overlapping blocks are fine (memmove).
 *
 * A list box makes room for an item by moving those after it up one place in
 * the same block, which a forward copy smeared over the rest (File Manager's
 * sorted owner-drawn file list: every item after the insertion point became the
 * same one, its WM_COMPAREITEM then got stale data, and on w16's KERNEL its
 * lstrcat faulted, back to DOS).
 */
void fmemcpy(void __far *d, const void __far *s, WORD n)
{
    if (!n)
        return;
    if (FP_SEG(d) == FP_SEG(s) && FP_OFF(d) > FP_OFF(s) && FP_OFF(d) - FP_OFF(s) < n)
        copy_down((BYTE __far *)d + n - 1, (const BYTE __far *)s + n - 1, n);
    else
        copy_up(d, s, n);
}

/** @brief Sets n bytes to v. */
void fmemset(void __far *d, BYTE v, WORD n)
{
    if (n)
        fill_up(d, v | (WORD)v << 8, n);
}

/* ---- strings ---- */

/** @brief A string's length; 0 for NULL. */
WORD lstr_len(LPCSTR s)
{
    WORD n = 0;
    if (!s)
        return 0;
    while (s[n])
        n++;
    return n;
}

/** @brief Copies a string, cut to n characters with its NUL. */
void lstr_cpyn(LPSTR d, LPCSTR s, WORD n)
{
    if (!n)
        return;
    while (--n && *s)
        *d++ = *s++;
    *d = 0;
}

/**
 * @brief Copies a string to USER's local heap. @return the copy; 0 for NULL, or
 *        without memory
 */
WORD local_strdup(LPCSTR s)
{
    WORD n;
    char __near *p;
    if (!s)
        return 0;
    n = lstr_len(s);
    p = (char __near *)LocalAlloc(LMEM_FIXED, n + 1);
    if (p)
        fmemcpy((char __far *)p, s, n + 1);
    return (WORD)p;
}

/* ---- character classes ---- */
/** @brief Whether a character is upper case. */
static BOOL is_upper(BYTE c)
{
    return (c >= 'A' && c <= 'Z') || c == 0x8A || c == 0x8C || c == 0x9F ||
           (c >= 0xC0 && c <= 0xDE && c != 0xD7);
}

/** @brief Whether a character is lower case. */
static BOOL is_lower(BYTE c)
{
    return (c >= 'a' && c <= 'z') || c == 0x9A || c == 0x9C || c == 0xFF ||
           (c >= 0xDF && c != 0xF7);
}

/** @brief A character's upper case. */
static BYTE to_upper(BYTE c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7))
        return c - 0x20;
    if (c == 0x9A || c == 0x9C)
        return c - 0x10;
    if (c == 0xFF)
        return 0x9F;
    return c;
}

/** @brief A character's lower case. */
static BYTE to_lower(BYTE c)
{
    if ((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7))
        return c + 0x20;
    if (c == 0x8A || c == 0x8C)
        return c + 0x10;
    if (c == 0x9F)
        return 0xFF;
    return c;
}

/** @brief USER.433. */
BOOL WINAPI IsCharAlpha(char c)
{
    return is_upper(c) || is_lower(c);
}

/** @brief USER.435. */
BOOL WINAPI IsCharUpper(char c)
{
    return is_upper(c);
}

/** @brief USER.436. */
BOOL WINAPI IsCharLower(char c)
{
    return is_lower(c);
}

/** @brief USER.434. */
BOOL WINAPI IsCharAlphaNumeric(char c)
{
    return IsCharAlpha(c) || (c >= '0' && c <= '9');
}

/**
 * @brief USER.431.
 *
 * This and the functions below: a bad string gives NULL, a bad buffer 0 (3.1).
 * @param s a string, changed in place; with a selector of 0 a character
 * @return s, or the character's capital
 */
LPSTR WINAPI AnsiUpper(LPSTR s)
{
    LPSTR p;
    if (!HIWORD((DWORD)s))
        return (LPSTR)MAKELP(0, to_upper((BYTE)LOWORD((DWORD)s)));
    if (GP_BAD(s))
        return NULL;
    for (p = s; *p; p++)
        *p = to_upper(*p);
    return s;
}

/** @brief USER.432 (as AnsiUpper). */
LPSTR WINAPI AnsiLower(LPSTR s)
{
    LPSTR p;
    if (!HIWORD((DWORD)s))
        return (LPSTR)MAKELP(0, to_lower((BYTE)LOWORD((DWORD)s)));
    if (GP_BAD(s))
        return NULL;
    for (p = s; *p; p++)
        *p = to_lower(*p);
    return s;
}

/**
 * @brief USER.437.
 * @param n how many bytes; 0 means 64K (3.1 SDK): all 65536, and the count given
 *          back (it did 65535 and answered FFFFh: USER audit, M10)
 */
UINT WINAPI AnsiUpperBuff(LPSTR s, UINT n)
{
    DWORD i, k = n ? n : 0x10000UL;
    if (GP_BADP(s))
        return 0;
    for (i = 0; i < k; i++)
        s[(UINT)i] = to_upper(s[(UINT)i]);
    return n;
}

/** @brief USER.438 (as AnsiUpperBuff). */
UINT WINAPI AnsiLowerBuff(LPSTR s, UINT n)
{
    DWORD i, k = n ? n : 0x10000UL;
    if (GP_BAD(s))
        return 0;
    for (i = 0; i < k; i++)
        s[(UINT)i] = to_lower(s[(UINT)i]);
    return n;
}

/** @brief USER.472. @return the next character, s itself at the end */
LPSTR WINAPI AnsiNext(LPCSTR s)
{
    if (GP_BAD(s))
        return NULL;
    return (LPSTR)(*s ? s + 1 : s);
}

/** @brief A string for a program, its segment in ES too, as 3.1 leaves it (US63). */
static LPSTR in_es(LPSTR s);
#pragma aux in_es = "mov es, dx" parm [dx ax] value [dx ax] modify exact [es];

/** @brief USER.473. @return the character before s, s itself at the start */
LPSTR WINAPI AnsiPrev(LPCSTR start, LPCSTR s)
{
    if (GP_BAD(start) || GP_BAD(s))
        return NULL;
    return in_es((LPSTR)(s > start ? s - 1 : s));
}

/* ---- sorting ---- */

/** The weight of each character; equal weights sort equal (lstrcmpi) or upper
 *  case first (lstrcmp). Far: out of DGROUP, whose room is windows' and
 *  classes'. */
static BYTE __far weight[256];

/**
 * @brief Makes the weights, once.
 *
 * The order (US2's lstrcmp.0-7): control characters 01h-1Fh, then 20h-2Fh,
 * 3Ah-40h, 5Bh-60h, 7Bh-BFh in code order (8Ah, 8Ch, 9Ah, 9Ch and 9Fh are
 * letters by class, but sorted here), D7h, DFh, the accented letters C0h/E0h
 * ..., F7h after F6h, FFh, then digits 0-9, then A a B b ... Z z.
 */
static void make_weights(void)
{
    static const BYTE plain[][2] = {
        { 0x01, 0x2F }, { 0x3A, 0x40 }, { 0x5B, 0x60 }, { 0x7B, 0xBF }, { 0, 0 }
    };
    BYTE w = 1;
    WORD c;
    int i;
    if (weight['a'])
        return;
    for (i = 0; plain[i][0]; i++)
        for (c = plain[i][0]; c <= plain[i][1]; c++)
            weight[c] = w++;
    weight[0xD7] = w++;
    weight[0xDF] = w++;
    for (c = 0xC0; c <= 0xDE; c++) {
        if (c == 0xD7)
            continue;
        weight[c] = weight[c + 0x20] = w++;
        if (c == 0xD6)
            weight[0xF7] = w++;
    }
    weight[0xFF] = w++;
    for (c = '0'; c <= '9'; c++)
        weight[c] = w++;
    for (c = 'A'; c <= 'Z'; c++)
        weight[c] = weight[c + 0x20] = w++;
}

/**
 * @brief Compares two strings by the characters' weights.
 *
 * US2: the observed sequence is "41 61" (A then a) and "C0 E0", and "A" against
 * "a" gives -1: with the same weights throughout, upper case first.
 * @param icase TRUE without regard to case
 * @return -1, 0 or 1
 */
static int cmp(LPCSTR a, LPCSTR b, BOOL icase)
{
    const BYTE __far *p = (const BYTE __far *)a, __far *q = (const BYTE __far *)b;
    int tie = 0;
    BYTE x, y;
    make_weights();
    do {
        x = *p++;
        y = *q++;
        if (weight[x] != weight[y])     /* (the end's weight is 0) */
            return weight[x] < weight[y] ? -1 : 1;
        if (!tie && x != y)
            tie = is_upper(x) ? -1 : 1;
    } while (x);
    return icase ? 0 : tie;
}

/** @brief Whether a string starts with another, without regard to case (as
 *         lstrcmpi). */
BOOL lstr_startsi(LPCSTR s, LPCSTR with)
{
    make_weights();
    while (*with)
        if (weight[(BYTE)*s++] != weight[(BYTE)*with++])
            return FALSE;
    return TRUE;
}

/** @brief A comparison's result for a program, ES and DX as 3.1 leaves them: the
 *         second string's segment and 0 (US63; 3.1's DX is something else when
 *         the strings differ). Microsoft's WINOLDAP.MOD counts on it: with others
 *         its icon had no title. */
static int leave(int r, WORD seg);
#pragma aux leave = "mov es, dx" "xor dx, dx" parm [ax] [dx] value [ax] modify exact [dx es];

/** @brief USER.430. */
int WINAPI lstrcmp(LPCSTR a, LPCSTR b)
{
    return leave(cmp(a, b, FALSE), FP_SEG(b));
}

/** @brief USER.471. */
int WINAPI lstrcmpi(LPCSTR a, LPCSTR b)
{
    return leave(cmp(a, b, TRUE), FP_SEG(b));
}

/** @brief lstrcmpi, for USER. */
int lstr_cmpi(LPCSTR a, LPCSTR b)
{
    return cmp(a, b, TRUE);
}

/* ---- wsprintf ---- */

/** The most that is written, the NUL included. */
#define WSP_MAX 1024

/** Where wvsprintf writes. */
typedef struct {
    LPSTR p;
    WORD  n;                    /* how much is written */
    BOOL  full;                 /* more would not fit */
} OUT;

/** What stands between the % and the type. */
typedef struct {
    BOOL left, zero, alt, lng;  /* '-', '0', '#', 'l' */
    int  width, prec;           /* prec -1: none given */
} SPEC;

/** @brief Writes n times the character c. */
static void put_n(OUT *o, char c, int n)
{
    for (; n > 0 && !o->full; n--) {
        if (o->n >= WSP_MAX - 1)
            o->full = TRUE;
        else {
            *o->p++ = c;
            o->n++;
        }
    }
}

/** @brief Writes n characters of a string. */
static void put_str(OUT *o, LPCSTR s, int n)
{
    for (; n > 0; n--)
        put_n(o, *s++, 1);
}

/** @brief Reads a number. @param p where it is; moved past it @param most a
 *         larger one counts as this */
static int read_number(LPCSTR *p, int most)
{
    long v = 0;
    while (**p >= '0' && **p <= '9') {
        v = v * 10 + *(*p)++ - '0';
        v = min(v, most);
    }
    return (int)v;
}

/** @brief Reads what stands between the % and the type. @return the type's
 *         place */
static LPCSTR read_spec(LPCSTR p, SPEC *f)
{
    fmemset(f, 0, sizeof *f);
    f->prec = -1;
    for (;; p++) {
        if (*p == '-')
            f->left = TRUE;
        else if (*p == '#')
            f->alt = TRUE;
        else if (*p == '0')
            f->zero = TRUE;
        else
            break;
    }
    f->width = read_number(&p, WSP_MAX);
    if (*p == '.') {
        p++;
        f->prec = read_number(&p, 0x7FFF / 10);
    }
    if (*p == 'l' || *p == 'L') {
        f->lng = TRUE;
        p++;
    }
    return p;
}

/** @brief Writes a number's digits. @param end where they end, with a NUL
 *         @param set the digits @return their start */
static char *digits(char *end, DWORD v, WORD base, const char *set)
{
    *--end = 0;
    do {
        *--end = set[(WORD)(v % base)];
        v /= base;
    } while (v);
    return end;
}

/** @brief Writes a value with its padding. @param pre what stands before it: a
 *         sign, 0x @param zeros a precision's zeros @param pad the padding */
static void put_value(OUT *o, const SPEC *f, const char *pre, int zeros, LPCSTR s, int len, int pad)
{
    if (!f->left && !f->zero)
        put_n(o, ' ', pad);
    put_str(o, pre, lstr_len(pre));
    if (!f->left && f->zero)
        put_n(o, '0', pad);
    put_n(o, '0', zeros);
    put_str(o, s, len);
    if (f->left)
        put_n(o, ' ', pad);
}

/**
 * @brief USER.421. The 3.1 SDK's format: %[-][#][0][width][.precision]
 *        [l]{d,i,u,x,X,c,s,%}; '+' and ' ' are not flags: US2 printed "+d".
 * A precision is the least number of digits for a number, zeros in front
 * (after the sign and 0x), and then the 0 flag pads with spaces; a %c
 * has none (US29 wsp on 3.1: %.2d of 5 "05", %.3d of -5 "-005", %05.3d
 * of 7 "  007", %#.4x of 1Fh "0x001f", %.0d of 0 "0", %.3c "x"; w16
 * ignored it for numbers: USER audit, item 12). The width counts a minus
 * sign but not 0x, which the 0 flag's zeros follow (US54: %#08x of 1Fh
 * "0x0000001f"); precisions are kept however large (US54: %.80s 80
 * characters, %.100d 100; w16 stopped at 64); %c of 0 writes the 0 and
 * goes on (US54: "a%cb" 3); at most 1023 characters are written, the
 * 1024th place the end, and 1024 returned (US54).
 *
 * A %s argument that is NULL or bad: an empty string in its place (3.1, US27:
 * KERNEL's lstrlen of it gives 0; of NULL 3.1 prints whatever it reads there,
 * US29 wsp.null: two bytes, 60h 10h).
 * @param out  receives the text
 * @param fmt  the format
 * @param args the arguments
 * @return the text's length; 0 for a bad buffer, and with an empty text for a
 *         bad format or argument list
 */
int WINAPI wvsprintf(LPSTR out, LPCSTR fmt, const void __far *args)
{
    const WORD __far *a = (const WORD __far *)args;
    char buf[16], *end = buf + sizeof buf, type;
    const char *pre;
    int len, zeros;
    BOOL neg;
    LPCSTR s;
    DWORD v;
    SPEC f;
    OUT o;
    if (GP_BADP(out))
        return 0;
    if (GP_BAD(fmt) || GP_BAD(args)) {
        *out = 0;
        return 0;
    }
    o.p = out;
    o.n = 0;
    o.full = FALSE;
    while (*fmt && !o.full) {
        if (*fmt != '%') {
            put_n(&o, *fmt++, 1);
            continue;
        }
        fmt = read_spec(fmt + 1, &f);
        type = *fmt;
        if (!type)
            break;
        fmt++;
        pre = "";
        neg = FALSE;
        zeros = 0;
        switch (type) {
        case 'd':
        case 'i':
        case 'u':
        case 'x':
        case 'X':
            v = f.lng ? *(const DWORD __far *)a : *a;
            if (type == 'd' || type == 'i') {
                neg = f.lng ? (long)v < 0 : (int)(WORD)v < 0;
                if (neg)
                    v = f.lng ? (DWORD)-(long)v : (WORD)-(int)(WORD)v;
            }
            a += f.lng ? 2 : 1;
            if (type == 'x' || type == 'X')
                s = digits(end, v, 16, type == 'x' ? "0123456789abcdef" : "0123456789ABCDEF");
            else
                s = digits(end, v, 10, "0123456789");
            if (neg)
                pre = "-";
            else if (f.alt && type == 'x')
                pre = "0x";
            else if (f.alt && type == 'X')
                pre = "0X";
            len = lstr_len(s);
            if (f.prec >= 0) {
                f.zero = FALSE;         /* spaces pad */
                zeros = max(f.prec - len, 0);
            }
            break;
        case 'c':
            buf[0] = (char)*a++;
            s = buf;
            len = 1;
            break;
        case 's':
            s = *(LPCSTR __far *)a;
            a += 2;
            if (!s || GP_BAD(s))
                s = "";
            len = lstr_len(s);
            if (f.prec >= 0)
                len = min(len, f.prec);
            break;
        default:
            put_n(&o, type, 1);
            continue;
        }
        put_value(&o, &f, pre, zeros, s, len, f.width - len - zeros - neg);
    }
    *o.p = 0;
    return o.full ? WSP_MAX : (int)o.n;
}

/** @brief USER.420 (as wvsprintf). */
int __far __cdecl wsprintf(LPSTR out, LPCSTR fmt, ...)
{
    return wvsprintf(out, fmt, (const void __far *)(&fmt + 1));
}

/* ---- string resources ---- */

/**
 * @brief USER.176: from string tables of 16 (3.1 SDK resource format).
 * @return the length copied; 0 for a bad buffer (3.1) or no such string
 */
int WINAPI LoadString(HINSTANCE hinst, UINT id, LPSTR buf, int n)
{
    HRSRC r;
    HGLOBAL g;
    const BYTE __far *p;
    UINT i;
    int len = 0;
    if (n <= 0 || !buf || GP_BAD(buf))         /* a bad buffer: 0 (3.1) */
        return 0;
    r = FindResource(hinst, MAKEINTRESOURCE((id >> 4) + 1), RT_STRING);
    if (!r) {
        buf[0] = 0;
        return 0;
    }
    g = LoadResource(hinst, r);
    p = (const BYTE __far *)LockResource(g);
    if (p) {
        for (i = 0; i < (id & 15); i++)
            p += 1 + *p;
        len = *p;
        if (len >= n)
            len = n - 1;
        fmemcpy(buf, p + 1, len);
        GlobalUnlock(g);
    }
    buf[len] = 0;
    FreeResource(g);
    return len;
}
