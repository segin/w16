/**
 * @file route.c
 * @brief ROUTE.EXE, w16's own: the routing table shown and changed
 * (ARCHITECTURE.md 12.44). For DOS boxes; the commands and lines of Microsoft
 * TCP/IP-32 3.11b's.
 */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stack.h"

static void usage(void)
{
    printf("ROUTE\nShows and changes the table of routes to other networks.\n\n"
           "ROUTE [-f] [command [destination] [MASK netmask] [gateway]]\n\n"
           "  -f           Empties the table, before the command if there is one.\n"
           "  command      PRINT shows routes, ADD makes one, DELETE removes one,\n"
           "               CHANGE gives one another gateway.\n");
    printf("  destination  The computer or network that the route leads to.\n"
           "  netmask      Which part of destination counts. Without it: that of\n"
           "               the network's class, or 255.255.255.255 for a computer.\n"
           "  gateway      The router to send to.\n\n"
           "Destination and gateway may be names. With PRINT and DELETE they may be\n"
           "* for any, and the gateway may be left out.\n");
    exit(1);
}
static int bad(const char *f, const char *a) { fprintf(stderr, f, a); return 1; }
/** @brief An address or a name. @return 0: neither */
static int resolve(const char *s, DWORD *ip)
{
    static char found[256];
    if (strspn(s, "0123456789.") == strlen(s)) return (*ip = address(s)) != NOADDRESS;
    return address_of(s, ip, found) && *ip != NOADDRESS;
}
static DWORD usual_mask(DWORD to)
{
    BYTE b = (BYTE)to;
    DWORD m = b < 0x80 ? 0xFFul : b < 0xC0 ? 0xFFFFul : 0xFFFFFFul;
    return !to ? 0 : to & ~m ? 0xFFFFFFFFul : m;
}
/** @brief The card a gateway is reached by. @param r its index and type are
 *  filled in @return 0: none */
static int reach(struct route *r)
{
    int n, i, hit = 0;
    struct ip_entry far *a = get_table(E_IP, 0, 0x102, sizeof *a, &n);
    for (i = 0; a && i < n && !hit; i++) {
        if (a[i].ip == r->by) r->type = 3;
        else if (a[i].ip && (a[i].ip & a[i].mask) == (r->by & a[i].mask)) r->type = 4;
        else continue;
        r->index = a[i].index;
        hit = 1;
    }
    _ffree(a);
    return hit;
}

int main(int argc, char **argv)
{
    static const char *const commands[] = { "PRINT", "ADD", "DELETE", "CHANGE" };
    static struct route new;
    struct route far *t;
    DWORD to = 0, by = ANY, mask = 0;
    int c, i, n, command = -1, clear = 0, want = 0, masked = 0, have_to = 0, have_by = 0, hits = 0;
    WORD st;
    char *a;
    interruptible();
    if (argc < 2) usage();
    for (c = 1; c < argc; c++) {
        a = argv[c];
        if (*a == '-' || *a == '/') {
            while (*++a) if ((*a | 0x20) == 'f') clear = 1; else usage();
        } else if (command < 0) {
            for (command = 0; command < 4 && stricmp(a, commands[command]); command++) ;
            if (command == 4) usage();
        } else if (want) {
            want = 0; masked = 1;
            if (!strcmp(a, "255.255.255.255")) mask = 0xFFFFFFFFul;
            else if (!resolve(a, &mask)) return bad("ROUTE: bad netmask %s.\n", a);
        } else if (!have_to) {
            have_to = 1;
            if (!strcmp(a, "*")) to = ANY;
            else if (!resolve(a, &to)) return bad("ROUTE: bad destination address %s.\n", a);
        } else if (!stricmp(a, "MASK")) want = 1;
        else if (!have_by) {
            have_by = 1;
            if (strcmp(a, "*") && !resolve(a, &by)) return bad("ROUTE: bad gateway address %s.\n", a);
        } else return bad("ROUTE: bad argument %s.\n", a);
    }
    if (want || command < 0 && !clear || command > 0 && !have_to || (command == 1 || command == 3) && (to == ANY || by == ANY)) usage();
    if (!have_to) to = ANY;
    if (!tables_open()) return bad("TCP/IP is not running.\n", 0);
    if (clear) {
        if (!(t = get_table(E_IP, 0, 0x101, sizeof *t, &n))) return bad("ROUTE: Out of memory.\n", 0);
        for (i = 0; i < n; i++) { t[i].type = 2; set_entry(E_IP, 0, 0x101, t + i, sizeof *t); }
        _ffree(t);
    }
    if (command < 0) return 0;
    if (!command) { print_routes(to, by); return 0; }
    if (command != 2) {                 /* (looked at before anything is deleted) */
        new.to = to; new.by = by; new.mask = masked ? mask : usual_mask(to);
        new.metric = 1; new.metrics[0] = new.metrics[1] = new.metrics[2] = new.metric5 = 0xFFFFFFFFul;
        new.proto = 2;
        if (!reach(&new)) return bad("ROUTE: The specified gateway is not reachable on any interface.\n", 0);
    }
    if (command != 1) {
        t = get_table(E_IP, 0, 0x101, sizeof *t, &n);
        for (i = 0; t && i < n; i++) {
            if (to != ANY && t[i].to != to || masked && t[i].mask != mask) continue;
            if (command == 2 && by != ANY && t[i].by != by) continue;
            t[i].type = 2;
            if ((st = set_entry(E_IP, 0, 0x101, t + i, sizeof *t)) != 0) {
                fprintf(stderr, "ROUTE: Unable to %s route: %u.\n", command == 2 ? "delete" : "change", st);
                return 1;
            }
            hits++;
            if (command == 3) { if (!masked) new.mask = t[i].mask; break; }
        }
        if (!hits) return bad("The route specified was not found.\n", 0);
    }
    if (command != 2 && (st = set_entry(E_IP, 0, 0x101, &new, sizeof new)) != 0) {
        fprintf(stderr, "ROUTE: Unable to add route: %u.\n", st);
        return 1;
    }
    return 0;
}
