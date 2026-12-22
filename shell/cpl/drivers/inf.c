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

/**
 * @brief Reads an INF file's [Installable.Drivers].
 * @param path the file
 * @param d the entries read
 * @param max room in d
 * @return their number; 0 also when the file is not there
 */
int inf_read(const char *path, INFDRV FAR *d, int max)
{
    static INFLINES l;
    static char line[400];
    static INFDRV e;
    BOOL in = FALSE;
    int n = 0;
    if (!infl_open(&l, path))
        return 0;
    while (n < max && infl_next(&l, line, sizeof line)) {
        char *p, spec[32], params[80], *c;
        p = infl_skip(line);
        if (*p == '[') {
            in = infl_section(p, "Installable.Drivers");
            continue;
        }
        if (!in || (p = infl_key(p, e.key, sizeof e.key)) == NULL)
            continue;
        infl_field(&p, spec, sizeof spec);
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
        infl_field(&p, e.types, sizeof e.types);
        infl_field(&p, e.desc, sizeof e.desc);
        infl_field(&p, e.vxds, sizeof e.vxds);
        infl_field(&p, params, sizeof params);
        infl_field(&p, e.related, sizeof e.related);
        if (e.file[0] && e.desc[0])
            d[n++] = e;
    }
    _lclose(l.f);
    return n;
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
    static INFLINES l;
    static char line[400];
    BOOL in = FALSE, found = FALSE;
    if (!infl_open(&l, path))
        return FALSE;
    while (!found && infl_next(&l, line, sizeof line)) {
        char *p = infl_skip(line), key[32], spec[32], types[64], *c;
        if (*p == '[') {
            in = infl_section(p, "Installable.Drivers");
            continue;
        }
        if (!in || (p = infl_key(p, key, sizeof key)) == NULL)
            continue;
        infl_field(&p, spec, sizeof spec);
        for (c = spec; *c && *c != ':'; c++)
            ;
        if (lstrcmpi(*c ? c + 1 : spec, file))
            continue;
        infl_field(&p, types, sizeof types);
        infl_field(&p, desc, size);
        found = desc[0] != 0;
    }
    _lclose(l.f);
    return found;
}
