/**
 * @file netstat.c
 * @brief NETSTAT.EXE, w16's own: connections, counters and routes
 * (ARCHITECTURE.md 12.44). For DOS boxes; the switches and lines of Microsoft
 * TCP/IP-32 3.11b's.
 */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stack.h"

#define TCP  1
#define UDP  2
#define IP   4
#define ICMP 8
static int all, numbers, details, protos = TCP | UDP | IP | ICMP;

static void usage(void)
{
    fprintf(stderr, "\nShows TCP/IP's connections and counters.\n\n"
           "NETSTAT [-a] [-e] [-n] [-s] [-p protocol] [-r] [seconds]\n\n"
           "  -a           Also what waits for connections or datagrams.\n"
           "  -e           What the network cards sent and received. May go with -s.\n"
           "  -n           Addresses and ports as numbers.\n");
    fprintf(stderr, "  -p protocol  Only this one: tcp or udp; with -s also ip or icmp.\n"
           "  -r           The routing table.\n"
           "  -s           Each protocol's counters.\n"
           "  -v           With -e or -s: more of them.\n"
           "  seconds      Show it again and again, this far apart, until Ctrl+C.\n\n");
    exit(1);
}
static WORD port_of(DWORD p) { return (WORD)p << 8 | (WORD)p >> 8; }
/** @brief A name for an address, looked up once. */
static const char *who(DWORD ip)
{
    static struct { DWORD ip; char name[64]; } known[8];
    static char name[256];
    static int next;
    int i;
    if (!ip) return dotted(ip);
    for (i = 0; i < 8; i++) if (known[i].ip == ip) return known[i].name;
    i = next++ & 7;
    known[i].ip = ip;
    strncpy(known[i].name, name_of(ip, name) ? name : dotted(ip), 63);
    return known[i].name;
}
/** @brief address:port, in one of two buffers. */
static const char *end_of(DWORD ip, DWORD port, const char *proto, int ours)
{
    static char text[2][112];
    char service[32];
    const char *name = numbers ? dotted(ip) : ours && *our_name() ? our_name() : who(ip);
    if (!numbers && service_of(port_of(port), proto, service)) sprintf(text[ours], "%s:%s", name, service);
    else sprintf(text[ours], "%s:%u", name, port_of(port));
    return text[ours];
}
static void connections(void)
{
    static const char *const states[] = { "", "CLOSED", "LISTENING", "SYN_SENT", "SYN_RECEIVED", "ESTABLISHED", "FIN_WAIT_1",
        "FIN_WAIT_2", "CLOSE_WAIT", "CLOSING", "LAST_ACK", "TIME_WAIT" };
    struct tcp_entry far *t;
    struct udp_entry far *u;
    int i, n;
    printf("\nActive Connections\n\n  Proto  Local Address          Foreign Address        State\n");
    if (protos & TCP && (t = get_table(E_TCP, 0, 0x101, sizeof *t, &n)) != 0) {
        for (i = 0; i < n; i++) if (all || t[i].state != 2)
            printf("  %-5s  %-21s  %-21s  %s\n", "TCP", end_of(t[i].here, t[i].hport, "tcp", 1), end_of(t[i].there, t[i].tport, "tcp", 0),
                   states[t[i].state < 12 ? (int)t[i].state : 0]);
        _ffree(t);
    }
    if (protos & UDP && all && (u = get_table(E_UDP, 0, 0x101, sizeof *u, &n)) != 0) {
        for (i = 0; i < n; i++) printf("  %-5s  %-21s  %-21s  %s\n", "UDP", end_of(u[i].here, u[i].hport, "udp", 1), "*:*", "");
        _ffree(u);
    }
}
static void cards(void)
{
    static const char *const names[] = { "Bytes", "Unicast packets", "Non-unicast packets", "Discards", "Errors" };
    static struct if_entry e;
    DWORD in[6], out[5];
    int i, k;
    memset(in, 0, sizeof in); memset(out, 0, sizeof out);
    for (i = 0; i < card_count(); i++) {
        if (get_info(E_IF, card_instance(i), &e, sizeof e)) continue;
        for (k = 0; k < 6; k++) in[k] += e.in[k];
        for (k = 0; k < 5; k++) out[k] += e.out[k];
    }
    printf("Interface Statistics\n\n                           Received            Sent\n\n");
    for (k = 0; k < 5; k++) printf("%-20s %14lu  %14lu\n", names[k], in[k], out[k]);
    printf("%-20s %14lu\n", "Unknown protocols", in[5]);
    if (details) for (i = 0; i < card_count(); i++) {
        if (get_info(E_IF, card_instance(i), &e, sizeof e)) continue;
        e.name[256] = 0;
        printf("\n    Interface Index        = %lu\n    Description            = %s\n", e.index, e.name);
        printf("    Type                   = %lu\n    Mtu                    = %lu\n    Speed                  = %lu\n", e.type, e.mtu, e.speed);
        printf("    Physical Address       = %02X-%02X-%02X-%02X-%02X-%02X\n", e.addr[0], e.addr[1], e.addr[2], e.addr[3], e.addr[4], e.addr[5]);
        printf("    Administrative Status  = %lu\n    Operational Status     = %lu\n", e.admin, e.oper);
        printf("    Last Changed           = %lu\n    Output Queue Length    = %lu\n", e.changed, e.queue);
    }
}
/** @brief Lines "  name = number". @param names of the fields, 0: not shown,
 *  a leading '*': only with -v, behind the others; the first of TCP's, which
 *  has no name here, is a kind of clock */
static const char *const ways[] = { "unknown", "other", "constant", "rsre", "vanj" };
static void counters(const DWORD *v, const char *const *names, int n, int width)
{
    int i, more;
    for (more = 0; more <= details; more++) {
        if (more && !names[0]) printf("  %-*s = %s (%lu)\n", width, "Retransmission Timeout Algorithm", ways[v[0] < 5 ? (int)v[0] : 0], v[0]);
        for (i = 0; i < n; i++) if (names[i] && (names[i][0] == '*') == more) printf("  %-*s = %lu\n", width, names[i] + more, v[i]);
    }
}
static void statistics(void)
{
    static const char *const ip[] = { "*Forwarding", "*Default Time-To-Live", "Packets Received", "Received Header Errors", "Received Address Errors",
        "Datagrams Forwarded", "Unknown Protocols Received", "Received Packets Discarded", "Received Packets Delivered", "Output Requests",
        "Routing Discards", "Discarded Output Packets", "Output Packet No Route", "*Reassembly Timeout", "Reassembly Required",
        "Reassembly Successful", "Reassembly Failures", "Datagrams Successfully Fragmented", "Datagrams Failing Fragmentation", "Fragments Created" };
    static const char *const icmp[] = { "Messages", "Errors", "Destination Unreachable", "Time Exceeded", "Parameter Problems", "Source Quenchs", "Redirects",
        "Echos", "Echo Replies", "Timestamps", "Timestamp Replies", "Address Masks", "Address Mask Replies" };
    static const char *const tcp[] = { 0, "*Minimum Retransmission Timeout", "*Maximum Retransmission Timeout", "*Maximum Number of Connections",
        "Active Opens", "Passive Opens", "Failed Connection Attempts", "Reset Connections", "Current Connections", "Segments Received", "Segments Sent",
        "Segments Retransmitted" };
    static const char *const udp[] = { "Datagrams Received", "No Ports", "Receive Errors", "Datagrams Sent" };
    DWORD v[26];
    int i;
    if (protos & IP && !get_info(E_IP, 0, v, 92)) { printf("\nIP Statistics\n\n"); counters(v, ip, 20, 34); }
    if (protos & ICMP && !get_info(E_ICMP, 0, v, 104)) {
        printf("\nICMP Statistics\n\n                            Received    Sent\n");
        for (i = 0; i < 13; i++) printf("  %-24s  %-10lu  %-10lu\n", icmp[i], v[i], v[i + 13]);
    }
    if (protos & TCP && !get_info(E_TCP, 0, v, 60)) {
        printf("\nTCP Statistics\n\n");
        counters(v, tcp, 12, 35);
    }
    if (protos & UDP && !get_info(E_UDP, 0, v, 20)) { printf("\nUDP Statistics\n\n"); counters(v, udp, 4, 21); }
}

int main(int argc, char **argv)
{
    static const char *const names[] = { "TCP", "UDP", "IP", "ICMP" };
    int c, i, card = 0, stats = 0, routes = 0, only = 0, want = 0, shown;
    DWORD seconds = 0;
    char *a;
    interruptible();
    for (c = 1; c < argc; c++) {
        a = argv[c];
        if (want) {
            for (i = 0; i < 4 && stricmp(a, names[i]); i++) ;
            if (i == 4) usage();
            protos = 1 << i; want = 0;
        } else if (*a == '-' || *a == '/') while (*++a) switch (*a | 0x20) {
            case 'a': all = 1; break;
            case 'e': card = 1; protos = TCP | UDP | IP; break;
            case 'n': numbers = 1; break;
            case 's': stats = 1; protos = TCP | UDP | IP | ICMP; break;
            case 'p': only = want = 1; break;
            case 'r': routes = 1; break;
            case 'v': details = 1; break;
            default: usage();
        } else {
            if (seconds || *a < '0' || *a > '9') usage();
            seconds = strtoul(a, 0, 10);
        }
    }
    if (want) usage();
    if (!tables_open()) { fprintf(stderr, "TCP/IP is not running.\n"); return 1; }
    for (;;) {
        if (card) cards();
        if (stats) statistics();
        shown = only && protos & (TCP | UDP) || !card && !stats && !routes;
        if (shown) connections();
        if (routes) { printf("\nRoute Table\n"); print_routes(ANY, ANY); if (!shown) connections(); }
        if (!seconds) return 0;
        fflush(stdout);
        wait_ms(seconds * 1000);
    }
}
