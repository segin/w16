/**
 * @file inf.c
 * @brief DRIVERS.CPL: the INF files that list drivers, SETUP.INF in the
 * System directory and OEMSETUP.INF on a driver's disk (ARCHITECTURE.md
 * 14.10).
 *
 * Format (Windows 3.1 DDK, "Creating an OEMSETUP.INF file"; the lines of
 * tests/scripts/cpl/oemset*.inf tried on 3.1):
 *   [disks], [oemdisks]
 *       <disk> = <path>, "<disk's name>", <directory or tag file>
 *   [Installable.Drivers]
 *       <key> = <disk>:<file>, "<type>[,<type>]", "<description>",
 *               ["]<disk>:<vxd>[,...]["], ["<parameters>"], "<related key>[,...]"
 * A list needs its quotes: of an unquoted one only the first counts
 * (drqlist).
 * ';' starts a comment line. 3.1 does nothing with the parameters (a "4"
 * or "abc" reaches neither SYSTEM.INI nor the driver), nor does w16.
 */
#include "drivers.h"

/** @brief A text file read line by line. */
typedef struct {
    HFILE f;
    int at, n;
    char buf[512];
} LINES;

/** @brief Opens path. @return FALSE if it is not there */
static BOOL open_lines(LINES *l, const char *path)
{
    OFSTRUCT of;
    l->f = OpenFile(path, &of, OF_READ | OF_SHARE_DENY_NONE);
    l->at = l->n = 0;
    return l->f != HFILE_ERROR;
}

/** @brief The next line without its end, cut at size - 1. @return FALSE at
 * the end of the file */
static BOOL next_line(LINES *l, char *s, int size)
{
    int o = 0;
    BOOL any = FALSE;
    for (;;) {
        char c;
        if (l->at >= l->n) {
            l->n = _lread(l->f, l->buf, sizeof l->buf);
            l->at = 0;
            if (l->n <= 0) {
                l->n = 0;
                break;
            }
        }
        c = l->buf[l->at++];
        any = TRUE;
        if (c == '\n')
            break;
        if (c != '\r' && c != 0x1A && o < size - 1)
            s[o++] = c;
    }
    s[o] = 0;
    return any;
}

/** @brief s past its blanks. */
static char *skip(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    return s;
}

/** @brief Is this line the section head [name] (any case)? */
static BOOL is_section(char *s, const char *name)
{
    char *e;
    s = skip(s);
    if (*s++ != '[')
        return FALSE;
    for (e = s; *e && *e != ']'; e++)
        ;
    *e = 0;
    return !lstrcmpi(s, name);
}

/**
 * @brief Takes the next comma-separated field off a line.
 * @param pp the rest of the line; moved past the field and its comma
 * @param d the field: without its quotes, or, when it has none, without any
 * blanks ("Acme Music" unquoted is AcmeMusic on 3.1, drvend2) and up to a
 * comment's ';' (drqcomm)
 * @param size d's size
 */
static void field(char **pp, char *d, int size)
{
    char *p = skip(*pp);
    int n = 0;
    if (*p == '"') {
        for (p++; *p && *p != '"'; p++)
            if (n < size - 1)
                d[n++] = *p;
        while (*p && *p != ',')
            p++;
    } else {
        for (; *p && *p != ',' && *p != ';'; p++)
            if (n < size - 1 && *p != ' ' && *p != '\t')
                d[n++] = *p;
    }
    d[n] = 0;
    *pp = *p == ',' ? p + 1 : p;
}

/** @brief Splits a line "key = rest". @return the rest, NULL if it is none */
static char *key_of(char *s, char *key, int size)
{
    int n = 0;
    s = skip(s);
    if (*s == ';' || *s == '[')
        return NULL;
    for (; *s && *s != '='; s++)
        if (n < size - 1)
            key[n++] = *s;
    while (n && (key[n - 1] == ' ' || key[n - 1] == '\t'))
        n--;
    key[n] = 0;
    return *s && n ? s + 1 : NULL;
}

/**
 * @brief Reads an INF file's [Installable.Drivers].
 * @param path the file
 * @param d the entries read
 * @param max room in d
 * @return their number; 0 also when the file is not there
 */
int inf_read(const char *path, INFDRV FAR *d, int max)
{
    static LINES l;
    static char line[400];
    static INFDRV e;
    BOOL in = FALSE;
    int n = 0;
    if (!open_lines(&l, path))
        return 0;
    while (n < max && next_line(&l, line, sizeof line)) {
        char *p, spec[32], params[80], *c;
        p = skip(line);
        if (*p == '[') {
            in = is_section(p, "Installable.Drivers");
            continue;
        }
        if (!in || (p = key_of(p, e.key, sizeof e.key)) == NULL)
            continue;
        field(&p, spec, sizeof spec);
        for (c = spec; *c && *c != ':'; c++)
            ;
        if (*c) {
            *c++ = 0;
            lstrcpyn(e.disk, spec, sizeof e.disk);
        } else {
            c = spec;
            e.disk[0] = 0;
        }
        lstrcpyn(e.file, c, sizeof e.file);
        field(&p, e.types, sizeof e.types);
        field(&p, e.desc, sizeof e.desc);
        field(&p, e.vxds, sizeof e.vxds);
        field(&p, params, sizeof params);
        field(&p, e.related, sizeof e.related);
        if (e.file[0] && e.desc[0])
            d[n++] = e;
    }
    _lclose(l.f);
    return n;
}

/**
 * @brief A disk's name and directory from [disks] or [oemdisks].
 * @param path the INF file
 * @param disk the disk's key
 * @param name its name; the key itself when the file does not have it
 * @param dir its last field (the disk's directory in a network copy), or ""
 * @param size name's and dir's size
 */
void inf_disk(const char *path, const char *disk, char *name, char *dir, int size)
{
    static LINES l;
    static char line[256];
    BOOL in = FALSE;
    lstrcpyn(name, disk, size);
    dir[0] = 0;
    if (!open_lines(&l, path))
        return;
    while (next_line(&l, line, sizeof line)) {
        char *p = skip(line), key[16], dummy[80];
        if (*p == '[') {
            char again[80];
            lstrcpyn(again, p, sizeof again);
            in = is_section(p, "disks") || is_section(again, "oemdisks");
            continue;
        }
        if (!in || (p = key_of(p, key, sizeof key)) == NULL || lstrcmpi(key, disk))
            continue;
        field(&p, dummy, sizeof dummy);
        field(&p, name, size);
        field(&p, dir, size);
        break;
    }
    _lclose(l.f);
}

/**
 * @brief The description an INF file has for a driver's file.
 * @param path the INF file
 * @param file the driver's file name
 * @param desc the first line's description that names it
 * @param size desc's size
 * @return FALSE if none names it
 */
BOOL inf_desc(const char *path, LPCSTR file, char *desc, int size)
{
    static LINES l;
    static char line[400];
    BOOL in = FALSE, found = FALSE;
    if (!open_lines(&l, path))
        return FALSE;
    while (!found && next_line(&l, line, sizeof line)) {
        char *p = skip(line), key[32], spec[32], types[64], *c;
        if (*p == '[') {
            in = is_section(p, "Installable.Drivers");
            continue;
        }
        if (!in || (p = key_of(p, key, sizeof key)) == NULL)
            continue;
        field(&p, spec, sizeof spec);
        for (c = spec; *c && *c != ':'; c++)
            ;
        if (lstrcmpi(*c ? c + 1 : spec, file))
            continue;
        field(&p, types, sizeof types);
        field(&p, desc, size);
        found = desc[0] != 0;
    }
    _lclose(l.f);
    return found;
}
