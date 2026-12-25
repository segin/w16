/**
 * @file tool.c
 * @brief What w16's TCP/IP programs in DOS boxes do alike (stack.h):
 * messages, numbers behind switches, Ctrl+C, waiting.
 */
#include <conio.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include "stack.h"

static volatile int inside, stopped;

/* Ctrl+C: at once, but not in the middle of a driver's call */
static void stop(int sig) { (void)sig; if (inside) { stopped = 1; signal(SIGINT, stop); } else exit(3); }
void interruptible(void) { signal(SIGINT, stop); }
void in_call(int now) { inside = now; if (!now && stopped) exit(3); }

void fail(const char *f, const char *a) { printf(f, a); exit(1); }
DWORD number(char **v, DWORD least, DWORD most, const char *missing)
{
    DWORD n;
    if (!v[1]) fail(missing, v[0]);
    n = strtoul(v[1], 0, 0);
    if (n < least || n > most) fail("Bad value for option %s.\n", v[0]);
    return n;
}
void wait_ms(DWORD ms)
{
    DWORD start = ticks();
    while (ticks() - start < ms) { kbhit(); idle(); }   /* (kbhit: DOS looks for Ctrl+C) */
}
