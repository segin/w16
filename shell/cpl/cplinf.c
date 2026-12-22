/**
 * @file cplinf.c
 * @brief Shared by DRIVERS.CPL and MAIN.CPL's Printers: INF files' lines,
 * sections, fields and disks, and a driver's file copied, expanded, into
 * the System directory (ARCHITECTURE.md 14.10, 14.11).
 */
#include <windows.h>
#include <lzexpand.h>
#include "cplutil.h"
#include "cplinf.h"

extern void FAR PASCAL DOS3Call(void);      /* KERNEL.102: INT 21h */

/* ---- INF files ---- */

/** @brief Opens path. @return FALSE if it is not there */
BOOL infl_open(INFLINES *l, const char *path)
{
    OFSTRUCT of;
    l->f = OpenFile(path, &of, OF_READ | OF_SHARE_DENY_NONE);
    l->at = l->n = 0;
    return l->f != HFILE_ERROR;
}

/** @brief The next line without its end, cut at size - 1. @return FALSE at
 * the end of the file */
BOOL infl_next(INFLINES *l, char *s, int size)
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
char *infl_skip(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    return s;
}

/** @brief Is this line the section head [name] (any case)? */
BOOL infl_section(char *s, const char *name)
{
    char *e;
    s = infl_skip(s);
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
void infl_field(char **pp, char *d, int size)
{
    char *p = infl_skip(*pp);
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
char *infl_key(char *s, char *key, int size)
{
    int n = 0;
    s = infl_skip(s);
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
 * @brief A disk's name and directory from [disks] or [oemdisks].
 * @param path the INF file
 * @param disk the disk's key
 * @param name its name; the key itself when the file does not have it
 * @param dir its last field (the disk's directory in a network copy), or ""
 * @param size name's and dir's size
 */
void infl_disk(const char *path, const char *disk, char *name, char *dir, int size)
{
    static INFLINES l;
    static char line[256];
    BOOL in = FALSE;
    lstrcpyn(name, disk, size);
    dir[0] = 0;
    if (!infl_open(&l, path))
        return;
    while (infl_next(&l, line, sizeof line)) {
        char *p = infl_skip(line), key[16], dummy[80];
        if (*p == '[') {
            char again[80];
            lstrcpyn(again, p, sizeof again);
            in = infl_section(p, "disks") || infl_section(again, "oemdisks");
            continue;
        }
        if (!in || (p = infl_key(p, key, sizeof key)) == NULL || lstrcmpi(key, disk))
            continue;
        infl_field(&p, dummy, sizeof dummy);
        infl_field(&p, name, size);
        infl_field(&p, dir, size);
        break;
    }
    _lclose(l.f);
}

/* ---- files ---- */

/** @brief OpenFile(OF_EXIST) or, of a compressed copy, LZOpenFile, without
 * the critical error box of an empty drive. */
BOOL cpl_file_there(const char *name)
{
    OFSTRUCT of;
    UINT old = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    HFILE f = LZOpenFile(name, &of, OF_READ | OF_SHARE_DENY_NONE);
    if (f >= 0)
        LZClose(f);
    SetErrorMode(old);
    return f >= 0;
}

/** @brief INT 21h 56h: renames a file. */
static BOOL dos_rename(const char *from, const char *to)
{
    WORD ok = 0;
    WORD fseg = SELECTOROF((const char FAR *)from), foff = OFFSETOF((const char FAR *)from);
    WORD tseg = SELECTOROF((const char FAR *)to), toff = OFFSETOF((const char FAR *)to);
    _asm {
        push ds
        push di
        mov di, toff
        mov es, tseg
        mov dx, foff
        mov ds, fseg
        mov ah, 56h
        call DOS3Call
        pop di
        pop ds
        mov ax, 1
        jnc rnok
        xor ax, ax
    rnok:
        mov ok, ax
    }
    return ok;
}

/**
 * @brief Copies a file into the System directory, expanded, under a
 * temporary name first (a failed copy leaves the old file).
 * @param dir where it is
 * @param file its name
 * @return 1 done, 0 not there, -1 cannot be written
 */
int cpl_install_file(const char *dir, const char *file)
{
    char src[INFL_PATH + 16], dst[INFL_PATH], tmp[INFL_PATH];
    OFSTRUCT os, od;
    HFILE hs, hd;
    LONG r;
    UINT old;
    cpl_join(src, sizeof src, dir, file);
    cpl_sysdir(dst, sizeof dst - 14);
    lstrcpy(tmp, dst);
    lstrcat(dst, file);
    lstrcat(tmp, "W16DRV.TMP");
    old = SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    hs = LZOpenFile(src, &os, OF_READ | OF_SHARE_DENY_NONE);
    SetErrorMode(old);
    if (hs < 0)
        return 0;
    OpenFile(dst, &od, OF_PARSE);
    if (!lstrcmpi(os.szPathName, od.szPathName)) {
        LZClose(hs);                    /* the System directory itself */
        return 1;
    }
    hd = LZOpenFile(tmp, &od, OF_CREATE);
    if (hd < 0) {
        LZClose(hs);
        return -1;
    }
    r = LZCopy(hs, hd);
    LZClose(hs);
    LZClose(hd);
    if (r < 0) {
        cpl_delete(tmp);
        return -1;
    }
    cpl_delete(dst);
    if (!dos_rename(tmp, dst)) {
        cpl_delete(tmp);
        return -1;
    }
    return 1;
}
