/*
 * util.c - w16 Cardfile: strings, memory and file helpers (no C runtime).
 */
#include "cardfile.h"
#include <string.h>                     /* _fmemcpy, _fmemset: intrinsics */

int s_len(const char FAR *s)
{
    int n = 0;
    while (s[n])
        n++;
    return n;
}

/* copy at most size - 1 characters and terminate */
void s_cpy(char FAR *d, const char FAR *s, int size)
{
    int i;
    for (i = 0; i < size - 1 && s[i]; i++)
        d[i] = s[i];
    if (size > 0)
        d[i] = 0;
}

void s_cat(char FAR *d, const char FAR *s, int size)
{
    int n = s_len(d);
    if (n < size)
        s_cpy(d + n, s, size - n);
}

void mem_cpy(void FAR *d, const void FAR *s, WORD n)
{
    char FAR *dd = d;
    const char FAR *ss = s;
    if (dd < ss || SELECTOROF(dd) != SELECTOROF(ss)) {
        _fmemcpy(dd, ss, n);            /* rep movsw, inline: no C library */
    } else {                            /* overlapping, upwards */
        dd += n;
        ss += n;
        while (n--)
            *--dd = *--ss;
    }
}

void mem_set(void FAR *d, int c, WORD n)
{
    _fmemset(d, c, n);                  /* rep stosw, inline */
}

/* a character as AnsiUpper makes it, from a table made once (AnsiUpper
   is a call into USER: one per character made Find, Go To and
   Ctrl+Shift+letter slow on large cards and decks; an outside audit, P1,
   P7) */
BYTE up_char(char c)
{
    static BYTE up[256];
    static BOOL made;
    if (!made) {
        int i;
        for (i = 0; i < 256; i++)
            up[i] = (BYTE)i;
        AnsiUpperBuff((LPSTR)up, 256);
        made = TRUE;
    }
    return up[(BYTE)c];
}

/* the length of s, at most max (a clipboard block without a NUL) */
WORD s_nlen(const char FAR *s, WORD max)
{
    WORD n = 0;
    while (n < max && s[n])
        n++;
    return n;
}

int s_cmpn(const char FAR *a, const char FAR *b, int n)
{
    for (; n > 0; n--, a++, b++)
        if (*a != *b || !*a)
            return (BYTE)*a - (BYTE)*b;
    return 0;
}

LPSTR s_utoa(LPSTR d, DWORD v)
{
    char b[12];
    int i = 11;
    b[11] = 0;
    do {
        b[--i] = (char)('0' + (WORD)(v % 10));
        v /= 10;
    } while (v);
    s_cpy(d, b + i, 12);
    return d;
}

const char FAR *base_name(const char FAR *path)
{
    const char FAR *b = path;
    for (; *path; path = AnsiNext(path))
        if (*path == '\\' || *path == ':' || *path == '/')
            b = path + 1;
    return b;
}

/* _lread and _lwrite a piece of at most 32K at a time: a count of 0xFFFF
   cannot be told from HFILE_ERROR (an outside audit, H3: a 65535-byte
   card text read as a success when the read failed). buf + n stays in
   buf's segment. */
BOOL f_read(HFILE f, void FAR *buf, WORD n)
{
    char FAR *p = buf;
    while (n) {
        WORD k = n > 0x8000u ? 0x8000u : n;
        if (_lread(f, p, k) != k)
            return FALSE;
        p += k;
        n -= k;
    }
    return TRUE;
}

BOOL f_write(HFILE f, const void FAR *buf, WORD n)
{
    const char FAR *p = buf;
    while (n) {
        WORD k = n > 0x8000u ? 0x8000u : n;
        if (_lwrite(f, p, k) != k)
            return FALSE;
        p += k;
        n -= k;
    }
    return TRUE;
}

/* copy n bytes from the current position of one file to another's: in
   pieces of 32K when a global block is to be had (each _lread and
   _lwrite is a DOS call, and on a 286 a trip to real mode), else of 512 */
BOOL f_copy(HFILE from, HFILE to, DWORD n)
{
    static char small[512];
    HGLOBAL h = n > sizeof small ? GlobalAlloc(GMEM_MOVEABLE, n < 0x8000ul ? n : 0x8000ul) : NULL;
    char FAR *buf = h ? (char FAR *)GlobalLock(h) : NULL;
    WORD size = buf ? (WORD)(n < 0x8000ul ? n : 0x8000ul) : sizeof small;
    BOOL ok = TRUE;
    if (!buf)
        buf = small;
    while (n && ok) {
        WORD k = n > size ? size : (WORD)n;
        ok = f_read(from, buf, k) && f_write(to, buf, k);
        n -= k;
    }
    if (h) {
        GlobalUnlock(h);
        GlobalFree(h);
    }
    return ok;
}

/* The original's message strings mark the place of the file name with
   "%%" (and a few with "%s"): put arg there. */
void fmt_msg(LPSTR out, int size, LPCSTR fmt, LPCSTR arg)
{
    int j = 0;
    for (; *fmt && j < size - 1; fmt++) {
        if (*fmt == '%' && (fmt[1] == '%' || fmt[1] == 's')) {
            const char FAR *a = arg ? arg : "";
            while (*a && j < size - 1)
                out[j++] = *a++;
            fmt++;
        } else {
            out[j++] = *fmt;
        }
    }
    out[j] = 0;
}

#ifdef CF_DEBUG
/* a trace line appended to C:\CFDBG.TXT (debugging builds only) */
void dbg(const char FAR *s)
{
    OFSTRUCT of;
    HFILE f = OpenFile("C:\\CFDBG.TXT", &of, OF_WRITE);
    if (f == HFILE_ERROR)
        f = OpenFile("C:\\CFDBG.TXT", &of, OF_CREATE | OF_WRITE);
    if (f == HFILE_ERROR)
        return;
    _llseek(f, 0, 2);
    _lwrite(f, s, s_len(s));
    _lwrite(f, "\r\n", 2);
    _lclose(f);
}
#endif
