/*
 * string.c - w16's CRTDLL: strings and memory, narrow and wide (str*,
 * mem*, wcs*, Microsoft's _str*, _mem*, _wcs*). Case folding is the C
 * locale's (ASCII); comparisons are of unsigned bytes. strerror's texts
 * are errno.c's.
 */
#include "crt.h"

void *__cdecl memcpy(void *d, const void *s, size_t n)
{
    char *a = (char *)d;
    const char *b = (const char *)s;
    while (n--)
        *a++ = *b++;
    return d;
}

void *__cdecl memmove(void *d, const void *s, size_t n)
{
    char *a = (char *)d;
    const char *b = (const char *)s;
    if (a <= b || a >= b + n)
        while (n--)
            *a++ = *b++;
    else {
        a += n;
        b += n;
        while (n--)
            *--a = *--b;
    }
    return d;
}

void *__cdecl memset(void *d, int c, size_t n)
{
    char *a = (char *)d;
    while (n--)
        *a++ = (char)c;
    return d;
}

int __cdecl memcmp(const void *a, const void *b, size_t n)
{
    const BYTE *p = (const BYTE *)a, *q = (const BYTE *)b;
    for (; n; n--, p++, q++)
        if (*p != *q)
            return *p < *q ? -1 : 1;
    return 0;
}

void *__cdecl memchr(const void *s, int c, size_t n)
{
    const BYTE *p = (const BYTE *)s;
    for (; n; n--, p++)
        if (*p == (BYTE)c)
            return (void *)p;
    return 0;
}

void *__cdecl _memccpy(void *d, const void *s, int c, size_t n)
{
    BYTE *a = (BYTE *)d;
    const BYTE *b = (const BYTE *)s;
    while (n--)
        if ((*a++ = *b++) == (BYTE)c)
            return a;
    return 0;
}

int __cdecl _memicmp(const void *a, const void *b, size_t n)
{
    const BYTE *p = (const BYTE *)a, *q = (const BYTE *)b;
    for (; n; n--, p++, q++) {
        int x = LOWER(*p), y = LOWER(*q);
        if (x != y)
            return x < y ? -1 : 1;
    }
    return 0;
}

void __cdecl _swab(char *s, char *d, int n)
{
    for (; n > 1; n -= 2, s += 2, d += 2) {
        char t = s[0];
        d[0] = s[1];
        d[1] = t;
    }
}

size_t __cdecl strlen(const char *s)
{
    const char *p = s;
    while (*p)
        p++;
    return (size_t)(p - s);
}

char *__cdecl strcpy(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++) != 0)
        ;
    return r;
}

char *__cdecl strncpy(char *d, const char *s, size_t n)
{
    char *r = d;
    while (n && (*d = *s) != 0) {
        d++, s++, n--;
    }
    while (n--)
        *d++ = 0;
    return r;
}

char *__cdecl strcat(char *d, const char *s)
{
    strcpy(d + strlen(d), s);
    return d;
}

char *__cdecl strncat(char *d, const char *s, size_t n)
{
    char *p = d + strlen(d);
    while (n-- && *s)
        *p++ = *s++;
    *p = 0;
    return d;
}

int __cdecl strcmp(const char *a, const char *b)
{
    for (; *a == *b; a++, b++)
        if (!*a)
            return 0;
    return (BYTE)*a < (BYTE)*b ? -1 : 1;
}

int __cdecl strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        if (*a != *b)
            return (BYTE)*a < (BYTE)*b ? -1 : 1;
        if (!*a)
            break;
    }
    return 0;
}

int __cdecl _stricmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = LOWER((BYTE)*a), y = LOWER((BYTE)*b);
        if (x != y)
            return x < y ? -1 : 1;
        if (!x)
            return 0;
    }
}

int __cdecl _strcmpi(const char *a, const char *b)
{
    return _stricmp(a, b);
}

int __cdecl _strnicmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++) {
        int x = LOWER((BYTE)*a), y = LOWER((BYTE)*b);
        if (x != y)
            return x < y ? -1 : 1;
        if (!x)
            break;
    }
    return 0;
}

int __cdecl strcoll(const char *a, const char *b)
{
    return strcmp(a, b);
}

int __cdecl _stricoll(const char *a, const char *b)
{
    return _stricmp(a, b);
}

size_t __cdecl strxfrm(char *d, const char *s, size_t n)
{
    size_t l = strlen(s);
    if (l < n)
        strcpy(d, s);
    return l;
}

char *__cdecl strchr(const char *s, int c)
{
    for (;; s++) {
        if (*s == (char)c)
            return (char *)s;
        if (!*s)
            return 0;
    }
}

char *__cdecl strrchr(const char *s, int c)
{
    const char *r = 0;
    for (;; s++) {
        if (*s == (char)c)
            r = s;
        if (!*s)
            return (char *)r;
    }
}

size_t __cdecl strspn(const char *s, const char *set)
{
    const char *p = s;
    while (*p && strchr(set, *p))
        p++;
    return (size_t)(p - s);
}

size_t __cdecl strcspn(const char *s, const char *set)
{
    const char *p = s;
    while (*p && !strchr(set, *p))
        p++;
    return (size_t)(p - s);
}

char *__cdecl strpbrk(const char *s, const char *set)
{
    for (; *s; s++)
        if (strchr(set, *s))
            return (char *)s;
    return 0;
}

char *__cdecl strstr(const char *s, const char *f)
{
    size_t n = strlen(f);
    if (!n)
        return (char *)s;
    for (; *s; s++)
        if (*s == *f && !strncmp(s, f, n))
            return (char *)s;
    return 0;
}

char *__cdecl strtok(char *s, const char *set)
{
    static char *next;
    char *t;
    if (!s)
        s = next;
    if (!s)
        return 0;
    s += strspn(s, set);
    if (!*s) {
        next = 0;
        return 0;
    }
    t = s + strcspn(s, set);
    if (*t)
        *t++ = 0;
    next = t;
    return s;
}

char *__cdecl _strdup(const char *s)
{
    char *d;
    if (!s)
        return 0;
    d = (char *)malloc(strlen(s) + 1);
    return d ? strcpy(d, s) : 0;
}

char *__cdecl _strlwr(char *s)
{
    char *p;
    for (p = s; *p; p++)
        *p = (char)tolower((BYTE)*p);
    return s;
}

char *__cdecl _strupr(char *s)
{
    char *p;
    for (p = s; *p; p++)
        *p = (char)toupper((BYTE)*p);
    return s;
}

char *__cdecl _strrev(char *s)
{
    char *a = s, *b = s + strlen(s);
    while (a < --b) {
        char t = *a;
        *a++ = *b;
        *b = t;
    }
    return s;
}

char *__cdecl _strset(char *s, int c)
{
    char *p;
    for (p = s; *p; p++)
        *p = (char)c;
    return s;
}

char *__cdecl _strnset(char *s, int c, size_t n)
{
    char *p;
    for (p = s; *p && n; p++, n--)
        *p = (char)c;
    return s;
}

/* the single-byte forms of the _mbs* walkers (CRTDLL has both) */
char *__cdecl _strdec(const char *start, const char *p)
{
    return p > start ? (char *)p - 1 : 0;
}

char *__cdecl _strinc(const char *p)
{
    return (char *)p + 1;
}

size_t __cdecl _strncnt(const char *s, size_t n)
{
    size_t l = strlen(s);
    return l < n ? l : n;
}

unsigned int __cdecl _strnextc(const char *s)
{
    return (BYTE)*s;
}

char *__cdecl _strninc(const char *s, size_t n)
{
    return (char *)s + n;
}

char *__cdecl _strspnp(const char *s, const char *set)
{
    s += strspn(s, set);
    return *s ? (char *)s : 0;
}

/* ---- wide ---- */

size_t __cdecl wcslen(const wchar_t *s)
{
    const wchar_t *p = s;
    while (*p)
        p++;
    return (size_t)(p - s);
}

wchar_t *__cdecl wcscpy(wchar_t *d, const wchar_t *s)
{
    wchar_t *r = d;
    while ((*d++ = *s++) != 0)
        ;
    return r;
}

wchar_t *__cdecl wcsncpy(wchar_t *d, const wchar_t *s, size_t n)
{
    wchar_t *r = d;
    while (n && (*d = *s) != 0) {
        d++, s++, n--;
    }
    while (n--)
        *d++ = 0;
    return r;
}

wchar_t *__cdecl wcscat(wchar_t *d, const wchar_t *s)
{
    wcscpy(d + wcslen(d), s);
    return d;
}

wchar_t *__cdecl wcsncat(wchar_t *d, const wchar_t *s, size_t n)
{
    wchar_t *p = d + wcslen(d);
    while (n-- && *s)
        *p++ = *s++;
    *p = 0;
    return d;
}

int __cdecl wcscmp(const wchar_t *a, const wchar_t *b)
{
    for (; *a == *b; a++, b++)
        if (!*a)
            return 0;
    return *a < *b ? -1 : 1;
}

int __cdecl wcsncmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    for (; n; n--, a++, b++) {
        if (*a != *b)
            return *a < *b ? -1 : 1;
        if (!*a)
            break;
    }
    return 0;
}

int __cdecl _wcsicmp(const wchar_t *a, const wchar_t *b)
{
    for (;; a++, b++) {
        int x = LOWER(*a), y = LOWER(*b);
        if (x != y)
            return x < y ? -1 : 1;
        if (!x)
            return 0;
    }
}

int __cdecl _wcsnicmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    for (; n; n--, a++, b++) {
        int x = LOWER(*a), y = LOWER(*b);
        if (x != y)
            return x < y ? -1 : 1;
        if (!x)
            break;
    }
    return 0;
}

int __cdecl wcscoll(const wchar_t *a, const wchar_t *b)
{
    return wcscmp(a, b);
}

int __cdecl _wcsicoll(const wchar_t *a, const wchar_t *b)
{
    return _wcsicmp(a, b);
}

size_t __cdecl wcsxfrm(wchar_t *d, const wchar_t *s, size_t n)
{
    size_t l = wcslen(s);
    if (l < n)
        wcscpy(d, s);
    return l;
}

wchar_t *__cdecl wcschr(const wchar_t *s, wchar_t c)
{
    for (;; s++) {
        if (*s == c)
            return (wchar_t *)s;
        if (!*s)
            return 0;
    }
}

wchar_t *__cdecl wcsrchr(const wchar_t *s, wchar_t c)
{
    const wchar_t *r = 0;
    for (;; s++) {
        if (*s == c)
            r = s;
        if (!*s)
            return (wchar_t *)r;
    }
}

size_t __cdecl wcsspn(const wchar_t *s, const wchar_t *set)
{
    const wchar_t *p = s;
    while (*p && wcschr(set, *p))
        p++;
    return (size_t)(p - s);
}

size_t __cdecl wcscspn(const wchar_t *s, const wchar_t *set)
{
    const wchar_t *p = s;
    while (*p && !wcschr(set, *p))
        p++;
    return (size_t)(p - s);
}

wchar_t *__cdecl wcspbrk(const wchar_t *s, const wchar_t *set)
{
    for (; *s; s++)
        if (wcschr(set, *s))
            return (wchar_t *)s;
    return 0;
}

wchar_t *__cdecl wcsstr(const wchar_t *s, const wchar_t *f)
{
    size_t n = wcslen(f);
    if (!n)
        return (wchar_t *)s;
    for (; *s; s++)
        if (*s == *f && !wcsncmp(s, f, n))
            return (wchar_t *)s;
    return 0;
}

wchar_t *__cdecl wcstok(wchar_t *s, const wchar_t *set)
{
    static wchar_t *next;
    wchar_t *t;
    if (!s)
        s = next;
    if (!s)
        return 0;
    s += wcsspn(s, set);
    if (!*s) {
        next = 0;
        return 0;
    }
    t = s + wcscspn(s, set);
    if (*t)
        *t++ = 0;
    next = t;
    return s;
}

wchar_t *__cdecl _wcsdup(const wchar_t *s)
{
    wchar_t *d;
    if (!s)
        return 0;
    d = (wchar_t *)malloc((wcslen(s) + 1) * sizeof(wchar_t));
    return d ? wcscpy(d, s) : 0;
}

wchar_t *__cdecl _wcslwr(wchar_t *s)
{
    wchar_t *p;
    for (p = s; *p; p++)
        *p = towlower(*p);
    return s;
}

wchar_t *__cdecl _wcsupr(wchar_t *s)
{
    wchar_t *p;
    for (p = s; *p; p++)
        *p = towupper(*p);
    return s;
}

wchar_t *__cdecl _wcsrev(wchar_t *s)
{
    wchar_t *a = s, *b = s + wcslen(s);
    while (a < --b) {
        wchar_t t = *a;
        *a++ = *b;
        *b = t;
    }
    return s;
}

wchar_t *__cdecl _wcsset(wchar_t *s, wchar_t c)
{
    wchar_t *p;
    for (p = s; *p; p++)
        *p = c;
    return s;
}

wchar_t *__cdecl _wcsnset(wchar_t *s, wchar_t c, size_t n)
{
    wchar_t *p;
    for (p = s; *p && n; p++, n--)
        *p = c;
    return s;
}
