/**
 * @file netdos.c
 * @brief NETDOS.EXE: what DOS programs do with files, for a network drive in
 * a DOS session (tests/scripts/smbcli/dosvm.bat). (OpenWatcom 16-bit DOS,
 * small model)
 *
 *   NETDOS up               standard input to standard output, in capitals
 *   NETDOS same A B         are two files the same?
 *   NETDOS kid FILE         FILE written by this program and by one it starts,
 *                           through the handle it hands down; then shown
 *   NETDOS list PATTERN     found by file control blocks, one changed on the way
 *   NETDOS leave FILE       ends with FILE and another handle of it open
 *   NETDOS chmod FILE A     its attributes
 *   NETDOS hold FILE        writes to FILE, makes C:\DONE, and never ends
 */
#include <dos.h>
#include <io.h>
#include <fcntl.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char a[4096], b[4096];

static int same(const char *x, const char *y)
{
    int f, g;
    unsigned n, m;
    unsigned long at = 0;
    if (_dos_open(x, 0, &f)) { printf("no %s\n", x); return 1; }
    if (_dos_open(y, 0, &g)) { printf("no %s\n", y); return 1; }
    do {
        _dos_read(f, a, sizeof a, &n);
        _dos_read(g, b, sizeof b, &m);
        if (n != m || memcmp(a, b, n)) { printf("different after %lu\n", at); return 1; }
        at += n;
    } while (n);
    _dos_close(f);
    _dos_close(g);
    printf("%lu bytes the same\n", at);
    return 0;
}

static int kid(const char *self, const char *file)
{
    int f, r;
    unsigned n;
    char num[10];
    if ((r = _dos_creat(file, 0, &f)) != 0) { printf("creat: %d\n", r); return 1; }
    _dos_write(f, "the parent, ", 12, &n);
    sprintf(num, "%d", f);
    r = spawnl(P_WAIT, self, self, "write", num, NULL);
    printf("the child came back with %d\n", r);
    r = _dos_write(f, ", the parent again", 18, &n);
    printf("written %u (%d), place %ld\n", n, r, lseek(f, 0, 1));
    _dos_close(f);
    r = _dos_open(file, 0, &f);
    _dos_read(f, a, sizeof a, &n);
    a[n] = 0;
    _dos_close(f);
    printf("%d %u: %s\n", r, n, a);
    return 0;
}

static int list(const char *pattern)
{
    static unsigned char fcb[44], tr[128];
    union REGS r;
    bdos(0x1A, (unsigned)tr, 0);
    r.x.ax = 0x2900;
    r.x.si = (unsigned)pattern;
    r.x.di = (unsigned)fcb;
    intdos(&r, &r);
    for (r.h.al = (unsigned char)bdos(0x11, (unsigned)fcb, 0); r.h.al != 0xFF;
            r.h.al = (unsigned char)bdos(0x12, (unsigned)fcb, 0))
        printf("%.11s %02x %lu\n", tr + 1, tr[12], *(unsigned long *)(tr + 29));
    return 0;
}

int main(int argc, char **argv)
{
    unsigned n, i;
    int f, g;
    if (argc < 2) return 1;
    if (!strcmp(argv[1], "up")) {
        unsigned long all = 0;
        for (;;) {
            if (_dos_read(0, a, 100, &n) || !n) break;
            for (i = 0; i < n; i++)
                if (a[i] >= 'a' && a[i] <= 'z') a[i] -= 32;
            _dos_write(1, a, n, &i);
            all += n;
        }
        fprintf(stderr, "%lu\n", all);
        return 0;
    }
    if (!strcmp(argv[1], "write")) {
        f = atoi(argv[2]);
        n = 0;
        i = _dos_write(f, "the child", 9, &n);
        _dos_close(f);
        return i ? 100 : n;
    }
    if (argc < 3) return 1;
    if (!strcmp(argv[1], "same") && argc > 3) return same(argv[2], argv[3]);
    if (!strcmp(argv[1], "kid")) return kid(argv[0], argv[2]);
    if (!strcmp(argv[1], "list")) return list(argv[2]);
    if (!strcmp(argv[1], "chmod") && argc > 3) {
        printf("%u", _dos_setfileattr(argv[2], atoi(argv[3])));
        n = 99;
        f = _dos_getfileattr(argv[2], &n);
        printf(" %d %u\n", f, n);
        return 0;
    }
    if (!strcmp(argv[1], "hold")) {
        if (_dos_creat(argv[2], 0, &f)) return 1;
        _dos_write(f, "held", 4, &n);
        if (!_dos_creat("C:\\DONE", 0, &g)) _dos_close(g);
        for (;;) int86(0x28, (union REGS *)a, (union REGS *)a);
    }
    if (!strcmp(argv[1], "leave")) {
        if (_dos_creat(argv[2], 0, &f)) return 1;
        g = dup(f);
        _dos_write(f, "left ", 5, &n);
        _dos_write(g, "open", 4, &n);
        bdos(0x4C, 0, 7);
    }
    return 1;
}
