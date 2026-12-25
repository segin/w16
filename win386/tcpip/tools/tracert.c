/**
 * @file tracert.c
 * @brief TRACERT.EXE, w16's own: the way to a computer, router by router
 * (ARCHITECTURE.md 12.44). For DOS boxes; the switches, columns and messages
 * of Microsoft TCP/IP-32 3.11b's.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stack.h"

static struct echo_options opt;
static struct echo_reply reply;
static BYTE options[40], back[64];
static const char zeros[64];
static char name[256], target[256];     /* a router's name; the computer's itself */
static DWORD to;

static void usage(void)
{
    printf("Shows the routers on the way to a computer.\n\n"
           "tracert [-d] [-h hops] [-j routers] [-w ms] computer\n\n"
           "    -d          Show addresses only, no names.\n"
           "    -h hops     Give up after this many routers (30).\n"
           "    -j routers  Go by way of these.\n"
           "    -w ms       Wait this long for each answer (3000).\n");
    exit(1);
}
/** @brief Who it is, by name if there is one. */
static void who(DWORD ip, int names)
{
    if (names && ip == to && *target) printf("%s ", target);
    else if (names && name_of(ip, name)) printf("%s ", name);
    printf("[%s] ", dotted(ip));
}
#define NUMBER(least, most) number(argv + c++, least, most, "A value must be supplied for option %s.\n")

int main(int argc, char **argv)
{
    DWORD ms = 3000, st, last;
    unsigned hop, most = 30;
    int c, probe, given = 0, named = 0, names = 1, lastaddr = -1, used = 0, start;
    char *a;
    interruptible();
    if (argc < 2) usage();
    for (c = 1; c < argc; c++) {
        a = argv[c];
        if (*a != '-') {
            if ((to = address(a)) != NOADDRESS) named = names && name_of(to, target);
            else if (!address_of(a, &to, target)) fail("Unable to resolve target system name %s.\n", a);
            else named = 1;
            given = 1;
            continue;
        }
        switch (a[1]) {
        case '?': usage();
        case 'd': names = 0; break;
        case 'h': most = (unsigned)NUMBER(1, 255); break;
        case 'w': ms = NUMBER(1, 0xFFFFFFFFul); break;
        case 'j':
            if (used) fail("Too many options have been specified.\n", 0);
            start = used; options[used++] = 0x83; used++; options[used++] = 4;
            while (c + 1 < argc - 1 && argv[c + 1][0] != '-') {
                DWORD via = address(argv[++c]);
                if (via == NOADDRESS) fail("%s is not a valid source route address.\n", argv[c]);
                if (used + 8 > sizeof options) fail("Too many options have been specified.\n", 0);
                memcpy(options + used, &via, 4); used += 4;
            }
            lastaddr = used; used += 4;
            options[start + 1] = (BYTE)(used - start);
            break;
        default: printf("%s is not a valid command option.\n", a); usage();
        }
    }
    if (!given) { printf("A target name or address must be specified.\n"); usage(); }
    if (!named) *target = 0;
    if (lastaddr >= 0) memcpy(options + lastaddr, &to, 4);
    opt.data = options; opt.n = (BYTE)used;
    reply.data = back; reply.room = sizeof back;
    if (!echo_open()) fail("Unable to contact IP driver. Error code 0.\n", 0);
    if (named) printf("Tracing route to %s [%s]\nover a maximum of %u hops:\n", target, dotted(to), most);
    else printf("Tracing route to [%s] over a maximum of %u hops:\n", dotted(to), most);
    for (hop = 1; hop <= most; hop++) {
        printf("%3u  ", hop);
        opt.ttl = (BYTE)hop;
        last = 0;
        for (probe = 0; probe < 3; probe++) {
            st = echo(to, ms, zeros, sizeof zeros, &opt, &reply);
            fflush(stdout);
            if (st == 11010) { printf("   *     "); continue; }
            if (st && st != 11013) {    /* that is as far as it goes */
                if (st < 11000) printf("Transmit error: code %lu.\n", st);
                else {
                    if (reply.from) { who(reply.from, names); printf(" reports: "); }
                    printf("%s\n", echo_text(st));
                }
                goto end;
            }
            last = reply.from;
            if (reply.ms) printf("%4lu ms  ", reply.ms); else printf(" <10 ms  ");
        }
        if (!last) { printf("Request timed out.\n"); continue; }
        who(last, names); printf("\n");
        if (!st) break;                 /* there */
        if (st == 11013 && reply.ms < 1000) wait_ms(1000 - reply.ms);
    }
end:
    printf("\n");
    return 0;
}
