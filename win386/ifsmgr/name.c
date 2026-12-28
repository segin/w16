/**
 * @file name.c
 * @brief IFSMGR.386: names of files as programs give them: whose they are
 * (DOS's, a network drive's, a server's, a network printer's), and made
 * whole for a provider: capitals, eight characters and three, no . and ..
 * (ARCHITECTURE.md 12.52).
 */
#include "ifs.h"

/** @brief A client's far address, where any VM finds it. In V86 mode its
 * segments are paragraphs; else selectors (not called with those now). */
char *pointer(struct call *k, vu32 seg, vu32 off)
{
    return (char *)low(k->vm, (seg & 0xFFFF) << 16 | (off & 0xFFFF));
}

static int slash(char c) { return c == '\\' || c == '/'; }

/** @brief Is s LPT1 to LPT4 or PRN, with a colon or not? @return 0 to 3, or -1 */
int name_lpt(const char *s)
{
    int n = -1;
    if (up(s[0]) == 'P' && up(s[1]) == 'R' && up(s[2]) == 'N') {
        n = 0;
        s += 3;
    } else if (up(s[0]) == 'L' && up(s[1]) == 'P' && up(s[2]) == 'T' && s[3] >= '1' && s[3] <= '4') {
        n = s[3] - '1';
        s += 4;
    } else
        return -1;
    if (*s == ':')
        s++;
    return *s ? -1 : n;
}

/** @brief A name's last part as DOS looks for devices: eight characters, no
 * extension. @return 0: it has none, or a longer one */
static int last_part(const char *s, char *d)
{
    const char *p = s;
    vu32 n = 0;
    if (s[0] && s[1] == ':')
        s += 2, p = s;
    for (; *s; s++)
        if (slash(*s))
            p = s + 1;
    for (; *p && *p != '.' && *p != ':' && *p != ' '; p++) {
        if (n == 8)
            return 0;
        d[n++] = up(*p);
    }
    if (!n)
        return 0;
    while (n < 8)
        d[n++] = ' ';
    d[8] = 0;
    return 1;
}

/** @brief Which printer a last part is. @return 0 to 3, or -1 */
static int printer_of(const char *name8)
{
    char t[9];
    vu32 i;
    for (i = 0; i < 8 && name8[i] != ' '; i++)
        t[i] = name8[i];
    t[i] = 0;
    return name_lpt(t);
}

/** @brief Parts of a path go to the end of a name: capitals, eight and three.
 * @param d the name @param root as short as .. may make it
 * @param wild ? may be in the last part @return DOS's error */
static vu32 parts(struct name *nm, const char *s, vu32 root, int wild)
{
    char *d = nm->text;
    vu32 at = len(d), n, most;
    vu8 c;
    for (;;) {
        while (slash(*s))
            s++;
        if (!*s)
            return 0;
        if (nm->wild)                   /* (not in the middle) */
            return E_NOPATH;
        if (s[0] == '.' && (!s[1] || slash(s[1])))
            s++;
        else if (s[0] == '.' && s[1] == '.' && (!s[2] || slash(s[2]))) {
            if (at <= root)
                return E_NOPATH;
            while (d[--at] != '\\') ;
            d[at] = 0;
            s += 2;
        } else {
            const char *start = s;
            if (at + 14 >= sizeof nm->text)
                return E_NOPATH;
            d[at++] = '\\';
            for (n = 0, most = 8; (c = upcase_table[(vu8)*s]) != 0 && c != '\\'; s++) {
                if (c == '.' && most == 8) {
                    if (s == start)
                        return E_NOFILE;
                    d[at++] = '.';
                    n = 0;
                    most = 3;
                    continue;
                }
                if (c == 1 || c == '.') {
                    d[at] = 0;
                    while (*s && !slash(*s))
                        s++;
                    return *s ? E_NOPATH : E_NOFILE;
                }
                if (c == '*')
                    for (nm->wild = 1; n < most; n++)
                        d[at++] = '?';
                else if (n < most) {
                    if (c == '?')
                        nm->wild = 1;
                    d[at++] = c;
                    n++;
                }
            }
            if (d[at - 1] == '.')       /* (NAME. is NAME) */
                at--;
            d[at] = 0;
            if (slash(*s) && !s[1])     /* (a \ at the end) */
                return E_NOPATH;
        }
        if (nm->wild && !wild)
            return E_NOFILE;
    }
}

/** @brief A name that begins with \\: \\SERVER\SHARE as it is, then a path. */
static vu32 unc(struct name *n, const char *s, int wild)
{
    vu32 at = 0, k, start;
    char *d = n->text;
    n->kind = N_UNC;
    d[at++] = '\\';
    d[at++] = '\\';
    s += 2;
    for (k = 0; k < 2; k++) {
        start = at;
        for (; *s && !slash(*s) && at < 100; s++) {
            vu8 c = upcase_table[(vu8)*s];
            d[at++] = c > 1 ? c : *s;
        }
        d[at] = 0;
        if (at == start || (*s && !slash(*s)))
            return E_NOPATH;
        if (!*s)
            break;
        if (!k) {
            d[at++] = '\\';
            s++;
        }
    }
    n->root = at;
    if (!k)                             /* a server only: the provider says no */
        return 0;
    if (same(d + start, "PIPE") || same(d + start, "MAILSLOT")) {
        for (; *s && at < sizeof n->text - 1; s++) {
            vu8 c = upcase_table[(vu8)*s];
            d[at++] = c > 1 ? c : *s;
        }
        d[at] = 0;
        return *s ? E_NOPATH : 0;
    }
    return parts(n, s, at, wild);
}

vu32 name_parse(struct call *k, const char *s, struct name *n, int wild)
{
    const char *all = s;
    char dev[9];
    vu8 *cds;
    vu32 drive, e;
    int i, has;
    n->kind = N_DOS;
    n->wild = n->isdir = 0;
    n->root = 0;
    n->text[0] = 0;
    if (!s[0])
        return 0;
    if (s[1] == ':') {
        drive = up(s[0]) - 'A';
        s += 2;
        if (!*s)
            return 0;
    } else
        drive = *low(k->vm, dos.sda + SDA_DRIVE);
    if (slash(s[0]) && slash(s[1]))
        return unc(n, s, wild);
    has = last_part(s, dev);
    if (has && (i = printer_of(dev)) >= 0 && printers[i].vol) {
        n->kind = N_PRINTER;
        n->drive = (vu8)i;
        copy(n->text, "\\DEV\\LPT1", 10);
        n->text[8] = (char)('1' + i);
        return 0;
    }
    if (drive >= NDRIVE || !drives[drive].vol)
        return 0;
    if (has && is_device(k->vm, dev)) {
        n->kind = N_DEVICE;
        n->last = 0;
        for (i = 0; all[i]; i++)
            if (slash(all[i]) || (i == 1 && all[i] == ':'))
                n->last = i + 1;
        return 0;
    }
    n->kind = N_DRIVE;
    n->drive = (vu8)drive;
    if (!slash(s[0]) && (cds = cds_of(k->vm, drive)) != 0) {
        const char *cur = (const char *)cds + R16(cds + CDS_END);
        if ((vu8 *)cur < cds + CDS_FLAGS && slash(*cur) && cur[1] && (e = parts(n, cur, 0, 0)) != 0)
            return e;
        n->wild = 0;
    }
    e = parts(n, s, 0, wild);
    n->isdir = !n->text[0];
    return e;
}
