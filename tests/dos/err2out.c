/**
 * @file err2out.c
 * @brief ERR2OUT.EXE: a DOS program run with its standard error on its
 *        standard output (handle 2 made a copy of handle 1), so that a
 *        shell's ">" catches both (tests/expandrun.sh: EXPAND.EXE's
 *        messages). Its exit code is the program's.
 *   usage: ERR2OUT PROGRAM [ARGS...]
 */
#include <process.h>
#include <dos.h>

/**
 * @brief Runs the program.
 * @param argc @param argv the program and its arguments from argv[1]
 * @return the program's exit code, 255 if it did not start
 */
int main(int argc, char **argv)
{
    union REGS r;
    int rc;
    if (argc < 2)
        return 255;
    r.h.ah = 0x46;              /* force duplicate: handle 2 = handle 1 */
    r.x.bx = 1;
    r.x.cx = 2;
    intdos(&r, &r);
    rc = spawnvp(P_WAIT, argv[1], (const char * const *)(argv + 1));
    return rc < 0 ? 255 : rc;
}
