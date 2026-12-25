/**
 * @file arp.c
 * @brief ARP.EXE, w16's own: which network card has which address
 * (ARCHITECTURE.md 12.44). For DOS boxes; the switches and lines of Microsoft
 * TCP/IP-32 3.11b's.
 */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stack.h"

static const char *self;                /* argv[0], in front of messages */

static void usage(void)
{
    printf("%s\nShows and changes the table of network cards' addresses (ARP).\n\n"
           "ARP -a [address] [-N own_address]\n"
           "ARP -s address card_address [own_address]\n"
           "ARP -d address [own_address]\n\n", self);
    printf("  -a            Shows the table, or one computer's line of it.\n"
           "  -s            Adds a line, which stays until it is deleted.\n"
           "  -d            Deletes a line.\n"
           "  -N            Only the table of the card that has own_address.\n"
           "  address       A computer's IP address.\n"
           "  card_address  Its card's: six hexadecimal numbers, 00-11-22-33-44-55.\n"
           "  own_address   One of this computer's own, if it has several cards.\n");
    exit(1);
}
static void bad(const char *f, const char *a) { fprintf(stderr, f, self, a); exit(1); }
/** @brief The card that has an address of ours. @return its index, ANY: none */
static DWORD own(const char *s)
{
    static char found[256];
    int i, n;
    DWORD ip, r = ANY;
    struct ip_entry far *a;
    if (strspn(s, "0123456789.") == strlen(s) ? (ip = address(s)) == NOADDRESS : !address_of(s, &ip, found)) bad("%s: bad IP address: %s.\n", s);
    a = get_table(E_IP, 0, 0x102, sizeof *a, &n);
    for (i = 0; a && i < n; i++) if (a[i].ip == ip) { r = a[i].index; break; }
    _ffree(a);
    if (r == ANY) bad("%s: bad argument: %s.\n", s);
    return r;
}
/** @brief All cards' tables, one after the other. @param f for each line */
static int each(DWORD ip, DWORD index, void (*f)(struct arp_entry *, DWORD instance))
{
    static struct arp_entry one;
    struct { DWORD entity, instance; } far *e;
    struct arp_entry far *t;
    int i, j, n, m, hits = 0;
    e = get_table(E_LIST, 0, 0, sizeof *e, &n);
    for (i = 0; e && i < n; i++) {
        if (e[i].entity != E_ARP || !(t = get_table(E_ARP, e[i].instance, 0x101, sizeof *t, &m))) continue;
        for (j = 0; j < m; j++) {
            if (ip != ANY && t[j].ip != ip || index != ANY && t[j].index != index) continue;
            one = t[j];
            f(&one, e[i].instance);
            hits++;
        }
        _ffree(t);
    }
    _ffree(e);
    return hits;
}
static void show(struct arp_entry *e, DWORD instance)
{
    static const char *const types[] = { "", "Other", "Invalid", "Dynamic", "Static" };
    static DWORD last = ANY;
    char mac[28];
    int i, n;
    (void)instance;
    if (e->index != last) {
        struct ip_entry far *a = get_table(E_IP, 0, 0x102, sizeof *a, &n);
        for (i = 0; a && i < n && a[i].index != e->index; i++) ;
        printf("Interface: %s\n  Internet Address      Physical Address      Type\n", dotted(a && i < n ? a[i].ip : 0));
        _ffree(a);
        last = e->index;
    }
    *mac = 0;
    for (i = 0; i < (int)e->len && i < 8; i++) sprintf(mac + strlen(mac), i ? "-%02x" : "%02x", e->addr[i]);
    printf("  %-20s  %-20s  %-10s\n", dotted(e->ip), mac, types[e->type < 5 ? (int)e->type : 0]);
}
static void drop(struct arp_entry *e, DWORD instance)
{
    WORD st;
    (void)instance;
    e->type = 2;
    if ((st = set_entry(E_ARP, instance_of(e->index), 0x101, e, sizeof *e)) != 0) { fprintf(stderr, "%s: Unable to delete the entry: %u.\n", self, st); exit(1); }
}

int main(int argc, char **argv)
{
    static struct arp_entry new;
    static struct if_entry card;
    char *arg[3], *a;
    int c, i, n = 0, action = 0, only = 0;
    unsigned b[6];
    DWORD ip = ANY, index = ANY;
    WORD st;
    interruptible();
    self = argv[0];
    if (argc < 2) usage();
    for (c = 1; c < argc; c++) {
        a = argv[c];
        if (*a == '-' || *a == '/') while (*++a) switch (*a | 0x20) {
            case 'a': case 's': case 'd': action = *a | 0x20; break;
            case 'n': only = 1; break;
            default: usage();
        } else { if (n == 3) usage(); arg[n++] = a; }
    }
    if (!action || action == 'a' && only && !n || action == 's' && n < 2 || action == 'd' && !n) usage();
    if (!tables_open()) { fprintf(stderr, "TCP/IP is not running.\n"); return 1; }
    if (action == 'a') {
        if (n && !(only && n == 1) && (ip = address(arg[0])) == NOADDRESS) bad("%s: bad argument: %s.\n", arg[0]);
        if (only) index = own(arg[n - 1]);
        each(ip, index, show);
        return 0;
    }
    if ((ip = address(arg[0])) == NOADDRESS) bad("%s: bad IP address: %s.\n", arg[0]);
    if (action == 'd') {
        if (n > 1) index = own(arg[1]);
        if (!each(ip, index, drop)) { fprintf(stderr, "The specified entry was not found.\n"); return 1; }
        return 0;
    }
    if (sscanf(arg[1], "%2x-%2x-%2x-%2x-%2x-%2x", b, b + 1, b + 2, b + 3, b + 4, b + 5) != 6) bad("%s: bad argument: %s.\n", arg[1]);
    if (n > 2) index = own(arg[2]);
    else for (i = 0; i < card_count() && index == ANY; i++)     /* the first that is one (24: this computer itself) */
        if (!get_info(E_IF, card_instance(i), &card, sizeof card) && card.type != 24) index = card.index;
    if (index == ANY) { fprintf(stderr, "%s: There is no network card.\n", self); return 1; }
    new.index = index; new.len = 6; new.ip = ip; new.type = 4;
    for (i = 0; i < 6; i++) new.addr[i] = (BYTE)b[i];
    if ((st = set_entry(E_ARP, instance_of(index), 0x101, &new, sizeof new)) != 0) { fprintf(stderr, "%s: Unable to add the entry: %u.\n", self, st); return 1; }
    return 0;
}
