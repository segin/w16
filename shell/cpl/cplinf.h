/**
 * @file cplinf.h
 * @brief What the Drivers and the Printers applets share: INF files read
 * line by line, and files copied from a driver's disk into the System
 * directory (cplinf.c).
 */
#ifndef W16_CPLINF_H
#define W16_CPLINF_H

#define INFL_PATH 144                   /* a path and its 0 */

/** @brief A text file read line by line. */
typedef struct {
    HFILE f;
    int at, n;
    char buf[512];
} INFLINES;

BOOL infl_open(INFLINES *l, const char *path);
BOOL infl_next(INFLINES *l, char *s, int size);
char *infl_skip(char *s);
BOOL infl_section(char *s, const char *name);
void infl_field(char **pp, char *d, int size);
char *infl_key(char *s, char *key, int size);
void infl_disk(const char *path, const char *disk, char *name, char *dir, int size);
BOOL cpl_file_there(const char *name);
int cpl_install_file(const char *dir, const char *file);

#endif
