/**
 * @file ping.c
 * @brief PING.EXE, w16's own: does a computer answer, and how fast
 * (ARCHITECTURE.md 12.44). For DOS boxes; the switches, lines and messages
 * of Microsoft TCP/IP-32 3.11b's, which scripts look for.
 */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stack.h"

static struct echo_options opt;
static struct echo_reply reply;
static int names;                       /* -a */
static BYTE options[40];
static int used, lastaddr = -1;         /* where the last address of a source route goes */

static void usage(void)
{
    printf("Asks computers for an answer, and shows how long each takes.\n\n"
           "ping [-t] [-a] [-n count] [-l size] [-f] [-i ttl] [-v tos] [-r hops]\n"
           "     [-s hops] [-j routers | -k routers] [-w ms] computer\n\n");
    printf("    -t          Go on until Ctrl+C is pressed.\n"
           "    -a          Show the names that belong to addresses.\n"
           "    -n count    Ask this many times (4).\n"
           "    -l size     Send this many bytes each time (32).\n"
           "    -f          Routers may not divide the packet.\n"
           "    -i ttl      How many routers it may pass (32).\n"
           "    -v tos      The packet's type of service.\n");
    printf("    -r hops     Record the way, up to 9 addresses.\n"
           "    -s hops     Record the time at up to 4 routers.\n"
           "    -j routers  Go by way of these, and others between them.\n"
           "    -k routers  Go by way of these only.\n"
           "    -w ms       Wait this long for each answer (1000).\n");
}
#define NUMBER(least, most) number(argv + c++, least, most, "Value must be supplied for option %s.\n")
static BYTE *room(int n)
{
    if (used + n > sizeof options) fail("Too many options have been specified.\n", 0);
    used += n;
    return options + used - n;
}
/** @brief A line's end of the options a reply brought. */
static void show_options(void)
{
    static char name[256];
    BYTE *o = reply.opt, *end = o + reply.optlen;
    int at, first, len;
    DWORD ip;
    while (o < end && *o) {
        if (*o == 1) { o++; continue; }
        len = o + 1 < end ? o[1] : 0;
        if (len < 2 || o + len > end) { if (*o == 0x44) printf("    A malformed timestamp option was received.\n"); else printf("    A malformed source or record route option was received.\n"); return; }
        first = 1;
        if (*o == 7 || *o == 0x83 || *o == 0x89) {
            printf("    Route: ");
            for (at = 3; at + 4 <= len && at + 1 < o[2]; at += 4, first = 0) {
                if (!first) printf("-> \n           ");
                memcpy(&ip, o + at, 4);
                if (names && name_of(ip, name)) printf("%s [%s] ", name, dotted(ip)); else printf("%s ", dotted(ip));
            }
            printf("\n");
        } else if (*o == 0x44 && len >= 4) {
            int with = o[3] & 15;
            printf("    Timestamp: ");
            for (at = 4; at + (with ? 8 : 4) <= len && at + 1 < o[2]; first = 0) {
                if (!first) printf("-> \n               ");
                if (with) {
                    memcpy(&ip, o + at, 4); at += 4;
                    if (names && name_of(ip, name)) printf("%s [%s] : ", name, dotted(ip)); else printf("%s : ", dotted(ip));
                }
                memcpy(&ip, o + at, 4); at += 4;
                printf("%lu ", swapped(ip));
            }
            printf("\n");
        }
        o += len;
    }
}

int main(int argc, char **argv)
{
    static char name[256];
    char far *data;
    DWORD to = 0, ms = 1000, count = 4, i, st;
    unsigned size = 32, k;
    int c, forever = 0, given = 0, named = 0, routes = 0, answered = 0;
    char *a;
    BYTE *p;
    interruptible();
    if (argc < 2) { usage(); return 1; }
    opt.ttl = 32;
    for (c = 1; c < argc; c++) {
        a = argv[c];
        if (*a != '-') {
            if (given) fail("Bad parameter %s.\n", a);
            if ((to = address(a)) != NOADDRESS) named = names && name_of(to, name);
            else if (!address_of(a, &to, name)) fail("Bad IP address %s.\n", a);
            else named = 1;
            given = 1;
            continue;
        }
        switch (a[1]) {
        case '?': usage(); return 0;
        case 't': forever = 1; break;
        case 'a': names = 1; break;
        case 'f': opt.flags = 2; break;
        case 'n': count = NUMBER(1, 0xFFFFFFFFul); forever = 0; break;
        case 'l': size = (unsigned)NUMBER(0, 65527ul); break;
        case 'i': opt.ttl = (BYTE)NUMBER(0, 255); break;
        case 'v': opt.tos = (BYTE)NUMBER(0, 255); break;
        case 'w': ms = NUMBER(0, 0xFFFFFFFFul); break;
        case 'r':
            k = (int)NUMBER(0, 9);
            p = room(k * 4 + 3); p[0] = 7; p[1] = (BYTE)(k * 4 + 3); p[2] = 4;
            break;
        case 's':
            k = (int)NUMBER(1, 4);
            p = room(k * 8 + 4); p[0] = 0x44; p[1] = (BYTE)(k * 8 + 4); p[2] = 5; p[3] = 1;
            break;
        case 'j': case 'k':
            if (routes++) fail("Only one source route option may be specified.\n", 0);
            p = room(3); p[0] = a[1] == 'j' ? 0x83 : 0x89; p[2] = 4; k = 3;
            while (c + 1 < argc - 1 && argv[c + 1][0] != '-') {
                DWORD hop = address(argv[++c]);
                if (hop == NOADDRESS) fail(a[1] == 'j' ? "Bad route specified for loose source route.\n" : "Bad route specified for strict source route.\n", 0);
                memcpy(room(4), &hop, 4); k += 4;
            }
            lastaddr = (int)(room(4) - options); k += 4;
            p[1] = (BYTE)k;
            break;
        default:
            printf("Bad option %s.\n", a);
            usage();
            return 1;
        }
    }
    if (!given) fail("IP address must be specified.\n", 0);
    if (lastaddr >= 0) memcpy(options + lastaddr, &to, 4);
    opt.data = options; opt.n = (BYTE)used;
    if (!echo_open()) fail("Unable to contact IP driver, error code 0.\n", 0);
    data = _fmalloc(size ? size : 1);
    reply.room = size > 8000 ? size : 8116;
    reply.data = _fmalloc(reply.room);
    if (!data || !reply.data) fail("Unable to allocate required memory.\n", 0);
    for (k = 0; k < size; k++) data[k] = (char)('a' + k % 23);
    if (named) printf("Pinging %s [%s] with %u bytes of data:\n", name, dotted(to), size);
    else printf("Pinging [%s] with %u bytes of data:\n", dotted(to), size);
    for (i = 0; forever || i < count; i++) {
        st = echo(to, ms, data, size, &opt, &reply);
        if (st && !reply.from) {
            if (st < 11000) printf("PING: transmit failed, error code %ld.\n", st); else printf("%s\n", echo_text(st));
            continue;
        }
        printf("Reply from %s: ", dotted(reply.from));
        if (st) printf("%s\n", echo_text(st));
        else {
            answered = 1;
            printf("bytes=%u ", reply.n);
            if (reply.n != size) printf("(sent %u) ", size);
            else for (k = 0; k < size; k++) if (((char far *)reply.data)[k] != data[k]) { printf("- MISCOMPARE at offset %u - ", k); break; }
            if (reply.ms) printf("time=%lums ", reply.ms); else printf("time<10ms ");
            printf("TTL=%u\n", reply.ttl);
            if (reply.optlen) show_options();
        }
        if (!forever && i + 1 == count || reply.ms >= 1000) continue;
        wait_ms(1000 - reply.ms);
    }
    return answered ? 0 : 1;
}
