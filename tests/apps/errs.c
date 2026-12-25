/**
 * @file errs.c
 * @brief ERRS.EXE PROGRAM ARGUMENTS...: runs a DOS program and tells its two
 * outputs apart, which COMMAND.COM cannot: what it wrote to stdout, "note exit"
 * and its exit code, then what it wrote to stderr (tests/scripts/wire/arp.txt).
 */
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <stdio.h>
#include <sys/stat.h>

static const char file[] = "C:\\ERRS.OUT";

int main(int argc, char **argv)
{
    static char b[512];
    int h, old, r, n;
    if (argc < 2) return 1;
    h = open(file, O_RDWR | O_CREAT | O_TRUNC | O_BINARY, S_IREAD | S_IWRITE);
    old = dup(2);
    dup2(h, 2);
    close(h);
    r = spawnvp(P_WAIT, argv[1], (const char *const *)argv + 1);
    dup2(old, 2);
    printf("note exit %d\n", r);
    fflush(stdout);
    setmode(1, O_BINARY);
    h = open(file, O_RDONLY | O_BINARY);
    while ((n = read(h, b, sizeof b)) > 0) write(1, b, n);
    close(h);
    return 0;
}
