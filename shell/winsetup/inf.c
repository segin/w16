/**
 * @file inf.c
 * @brief Setup information files: SETUP.INF, APPS.INF, OEMSETUP.INF. The
 *        form is the one Microsoft's Device Driver Adaptation Guide gives:
 *        [sections] of lines "key = field, "field", ...", comments from ';'.
 */
#include <windows.h>
#include "winsetup.h"

INF setup_inf;

/** @brief Read a file. @param i filled in @param path it @return FALSE: cannot */
BOOL inf_open(INF *i, const char *path)
{
    HFILE f = _lopen(path, OF_READ);
    long n;
    int k;
    i->g = 0;
    if (f == HFILE_ERROR) return FALSE;
    n = _llseek(f, 0, 2);
    _llseek(f, 0, 0);
    if (n > 0 && n < 0xFFF0 && (i->g = GlobalAlloc(GMEM_MOVEABLE, n + 1)) != 0) {
        i->p = (LPSTR)GlobalLock(i->g);
        if (_lread(f, i->p, (UINT)n) != (UINT)n) n = 0;
        i->p[(UINT)n] = 0;
    }
    _lclose(f);
    if (!i->g) return FALSE;
    lstrcpyn(i->path, path, sizeof i->path);
    lstrcpyn(i->dir, path, sizeof i->dir);
    for (k = lstrlen(i->dir); k && i->dir[k - 1] != '\\' && i->dir[k - 1] != ':'; k--) ;
    i->dir[k] = 0;
    return TRUE;
}

/** @brief Give a file's memory back. */
void inf_close(INF *i)
{
    if (i->g) { GlobalUnlock(i->g); GlobalFree(i->g); }
    i->g = 0;
}

/** @brief One raw line. @param p where @param b room for it, blanks at both ends cut
 *  @return the next one, 0 at the end */
static LPSTR raw(LPSTR p, char *b, int size)
{
    int n = 0;
    BOOL quoted = FALSE;
    if (!*p || *p == 26) return 0;
    while (*p == ' ' || *p == '\t') p++;
    for (; *p && *p != '\n' && *p != 26; p++) {
        if (*p == '"') quoted = !quoted;
        if (*p == ';' && !quoted) { while (*p && *p != '\n') p++; break; }
        if (*p != '\r' && n < size - 1) b[n++] = *p;
    }
    while (n && (b[n - 1] == ' ' || b[n - 1] == '\t')) n--;
    b[n] = 0;
    return *p == '\n' ? p + 1 : p;
}

/** @brief Where a section's lines begin. @param name without brackets @return for inf_line, 0: none */
LPSTR inf_section(INF *i, const char *name)
{
    char b[300];
    LPSTR p = i->g ? i->p : 0;
    int n = lstrlen(name);
    while (p && (p = raw(p, b, sizeof b)) != 0)
        if (b[0] == '[' && b[n + 1] == ']') { b[n + 1] = 0; if (!lstrcmpi(b + 1, name)) return p; }
    return 0;
}

/** @brief The next line of a section. @param cur from inf_section @return FALSE at its end */
BOOL inf_line(LPSTR *cur, char *b, int size)
{
    while (*cur && (*cur = raw(*cur, b, size)) != 0) {
        if (b[0] == '[') break;
        if (b[0]) return TRUE;
    }
    *cur = 0;
    return FALSE;
}

/** @brief A line's key: what is before its '=' (quotes taken off). */
void inf_key(const char *line, char *b, int size)
{
    int n = 0;
    const char *e = line;
    BOOL q = FALSE;
    for (; *e && (q || *e != '='); e++) if (*e == '"') q = !q;
    if (!*e) { b[0] = 0; return; }
    for (; line < e && n < size - 1; line++) if (*line != '"') b[n++] = *line;
    while (n && (b[n - 1] == ' ' || b[n - 1] == '\t')) n--;
    b[n] = 0;
}

/** @brief A line's field after the '=' (or of a line without one).
 *  @param n which, from 0 @return FALSE: the line has not so many */
BOOL inf_field(const char *line, int n, char *b, int size)
{
    const char *p = line, *e = line;
    BOOL q = FALSE;
    int k = 0;
    for (; *e && (q || *e != '='); e++) if (*e == '"') q = !q;
    if (*e) p = e + 1;
    b[0] = 0;
    for (; n; n--) {
        for (q = FALSE; *p && (q || *p != ','); p++) if (*p == '"') q = !q;
        if (!*p) return FALSE;
        p++;
    }
    while (*p == ' ' || *p == '\t') p++;
    for (q = FALSE; *p && (q || *p != ','); p++) {
        if (*p == '"') { q = !q; continue; }
        if (k < size - 1) b[k++] = *p;
    }
    while (k && (b[k - 1] == ' ' || b[k - 1] == '\t')) k--;
    b[k] = 0;
    return TRUE;
}

/** @brief A section's line by its key. @return FALSE: none */
BOOL inf_find(INF *i, const char *sec, const char *key, char *b, int size)
{
    LPSTR c = inf_section(i, sec);
    char k[80];
    while (inf_line(&c, b, size)) { inf_key(b, k, sizeof k); if (!lstrcmpi(k, key)) return TRUE; }
    b[0] = 0;
    return FALSE;
}
