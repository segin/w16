/**
 * @file ipconfig.c
 * @brief IPCONFIG.EXE, w16's own: what TCP/IP's addresses are, and DHCP's
 * leases given back and renewed (ARCHITECTURE.md 12.38). For a DOS box.
 *
 * The lines are Microsoft's of TCP/IP-32 3.11b, letter by letter: scripts
 * read them.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stack.h"

#define MAXCARD 8
/* DHCP.BIN: a card's place in it, and where its options begin */
#define RECORD  512
#define OPTIONS 0x33

/** a network card */
struct card {
    DWORD index, type, hwlen;
    BYTE hw[8];
    char name[129];
    int dhcp;
    DWORD server, got, ends;            /* seconds since 1980, local time */
};
static struct card cards[MAXCARD];
static int ncards;
static DWORD table[1024];               /* answers */
static BYTE info[2048];                 /* VDHCP's */
static char dir[128], text[256];
static DWORD wins[2];
static int havewins;
static WORD nodetype;
static char scope[256];
static char domain[65];
static DWORD servers[16];
static int nservers;                    /* name servers, DHCP's */

static void usage(void)
{
    printf("usage: ipconfig [/? | /all | /release | /renew]\n\n"
           "       /?       Show this text.\n"
           "       /all     Show everything there is to know.\n"
           "       /release Give back the addresses that came from a DHCP server.\n"
           "       /renew   Get them again, or for longer.\n\n"
           "Without any of these: each network adapter's IP address, subnet mask\n"
           "and default gateway. An adapter's name behind /release or /renew: only\n"
           "that one.\n");
    exit(1);
}
static void give_up(const char *what) { printf("Error: %s\n", what); exit(1); }

/** @brief The cards, last one first (Microsoft's order). @return 0: TCP/IP
 *         does not answer, or there is none */
static int find_cards(void)
{
    DWORD list[64], n = sizeof list, k;
    DWORD api = driver(DEV_VDHCP);
    int i, j;
    ncards = nservers = 0;
    domain[0] = 0;
    if (ask(E_LIST, 0, 0x100, 0x100, 0, 0, list, &n)) return 0;
    for (i = (int)(n / 8) - 1; i >= 0 && ncards < MAXCARD; i--) {
        struct card *c = &cards[ncards];
        if (list[2 * i] != E_IF) continue;
        k = sizeof table;
        memset(table, 0, 0x60);
        if (ask(E_IF, list[2 * i + 1], 0x200, 0x100, 1, 0, table, &k) || table[1] == 24) continue;
        memset(c, 0, sizeof *c);
        c->index = table[0]; c->type = table[1];
        c->hwlen = table[4] < 8 ? table[4] : 8;
        memcpy(c->hw, table + 5, 8);
        j = table[22] < 128 ? (int)table[22] : 128;
        memcpy(c->name, table + 23, j);
        j = strlen(c->name);
        if (j && c->name[j - 1] == '.') c->name[--j] = 0;
        if (j > 8 && !stricmp(c->name + j - 8, " Adapter")) c->name[j - 8] = 0;
        ncards++;
    }
    /* what DHCP says of them */
    if (api && !call_driver(api, 1, sizeof info, info, 0, 0, 0)) {
        n = *(DWORD *)info;
        for (k = 0; k < n && k < MAXCARD; k++) {
            DWORD *w = (DWORD *)(info + 4 + 0x2C * (int)k);
            if (w[0] + w[1] > sizeof info) break;
            for (i = 0; i < ncards; i++) {
                struct card *c = &cards[i];
                if (w[1] != c->hwlen || memcmp(info + (int)w[0], c->hw, (int)w[1])) continue;
                c->dhcp = 1; c->got = w[4]; c->ends = w[5]; c->server = w[6];
            }
            for (i = 0; i < (int)w[7] / 4; i++) {
                DWORD ip = ((DWORD *)(info + (int)w[8]))[i];
                for (j = 0; j < nservers && servers[j] != ip; j++) ;
                if (j == nservers && j < 16) servers[nservers++] = ip;
            }
            if (!domain[0] && w[9] && w[9] < sizeof domain) { memcpy(domain, info + (int)w[10], (int)w[9]); domain[(int)w[9]] = 0; }
        }
    }
    return ncards;
}

/** @brief NetBIOS's settings: DHCP.BIN's, else VNBT's. */
static void find_netbios(void)
{
    static struct { WORD cards; struct { WORD lana; DWORD ip, wins[2], dns[2]; } c[8]; WORD type, scopelen; char scope[256]; } nb;
    DWORD api = driver(DEV_VNBT), w;
    BYTE *b = (BYTE *)&w, *r = (BYTE *)table;
    char *d;
    FILE *f;
    int i, n, len;
    if (api && !call_driver(api, 0, 0x74, &nb, sizeof nb, 0, 0)) {
        havewins = 1;
        for (i = 0; i < 2; i++) {
            w = nb.c[0].wins[i];
            if (w && w != 0x7F000000ul) wins[i] = (DWORD)b[0] << 24 | (DWORD)b[1] << 16 | (DWORD)b[2] << 8 | b[3];
        }
        nodetype = nb.type;
        /* the scope's parts have their lengths before them */
        for (i = 0, d = scope; i < (int)nb.scopelen && i < 255 && nb.scope[i]; ) {
            n = (BYTE)nb.scope[i++];
            if (d != scope) *d++ = '.';
            while (n-- && i < 255) *d++ = nb.scope[i++];
        }
        *d = 0;
    }
    sprintf(text, "%s\\DHCP.BIN", dir);
    if ((f = fopen(text, "rb")) == 0) return;
    while ((n = fread(r, 1, RECORD, f)) >= 0x33) {
        for (i = 0; i < ncards; i++)
            if (cards[i].hwlen && *(DWORD *)(r + 0x28) == cards[i].hwlen && !memcmp(r + 0x2D, cards[i].hw, cards[i].hwlen < 6 ? (int)cards[i].hwlen : 6)) break;
        if (i == ncards) continue;
        for (i = OPTIONS; i + 2 < n && *(WORD *)(r + i) != 0xFFFF && i + 2 + r[i + 1] <= n; i += 2 + len) {
            len = r[i + 1];
            if (r[i] == 44 && len >= 4) { havewins = 1; wins[1] = 0; memcpy(wins, r + i + 2, len < 8 ? 4 : 8); }
            if (r[i] == 46 && len && r[i + 2]) nodetype = r[i + 2];
            if (r[i] == 47 && len && r[i + 2]) { memcpy(scope, r + i + 2, len); scope[len] = 0; }
        }
    }
    fclose(f);
}

/** @brief A setting that is on or off. */
static const char *onoff(const char *section, const char *key)
{
    ini(dir, section, key, text, sizeof text);
    return (*text >= '0' && *text <= '9' ? strtol(text, 0, 0) != 0 : !stricmp(text, "yes")) ? "Yes" : "No";
}

/** @brief A time, as Microsoft's writes it. @param t seconds since 1980 */
static const char *when(DWORD t)
{
    static const char day[7][4] = { "Tue", "Wed", "Thu", "Fri", "Sat", "Sun", "Mon" };  /* (1980 began on a Tuesday) */
    static const char mon[12][4] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    static const BYTE days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    static char s[48];
    DWORD d = t / 86400ul, rest = t % 86400ul;
    int y = 1980, m, wd = (int)(d % 7), h = (int)(rest / 3600), n;
    if (!t || t >= 0x7FFFFFFFul) return "";             /* (for ever) */
    for (; d >= (n = y & 3 ? 365 : 366); y++) d -= n;
    for (m = 0; d >= (n = days[m] + (m == 1 && !(y & 3))); m++) d -= n;
    d++;
    sprintf(s, "%s %2d%s. %s %d  %d:%02d:%02d %cm", day[wd], (int)d,
        d == 1 || d == 21 || d == 31 ? "st" : d == 2 || d == 22 ? "nd" : d == 3 || d == 23 ? "rd" : "th",
        mon[m], y, h % 12 ? h % 12 : 12, (int)(rest / 60 % 60), (int)(rest % 60), h < 12 ? 'a' : 'p');
    return s;
}

/** @brief All cards. @param all everything */
static void show(int all)
{
    static const struct { int type; const char *name; } kinds[] = {
        { 1, "Other " }, { 6, "Ethernet " }, { 9, "Token Ring " }, { 15, "FDDI " }, { 23, "PPP " }, { 28, "SLIP " }, { 0, "" } };
    DWORD n, k, *e;
    int i, j, any;
    char *p;
    if (all) {
        if (!ini(dir, "DNS", "HostName", text, 65)) ini(dir, "Network", "ComputerName", text, 65);
        printf("\tHost Name . . . . . . . . . : %s", text);
        if (!ini(dir, "DNS", "DomainName", text, 65)) strcpy(text, domain);
        printf("%s%s\n", *text ? "." : "", text);
        printf("\tDNS Servers . . . . . . . . : ");
        any = 0;
        if (ini(dir, "DNS", "DNSServers", text, sizeof text))
            for (p = strtok(text, ", \t"); p; p = strtok(0, ", \t")) printf(any++ ? "\t%30s%s\n" : "%s%s\n", "", p);
        if (!any) for (i = 0; i < nservers; i++) printf(any++ ? "\t%30s%s\n" : "%s%s\n", "", dotted(servers[i]));
        if (!any) printf("\n");
        find_netbios();
        printf("\tNode Type . . . . . . . . . : %s\n", nodetype == 1 ? "Broadcast" : nodetype == 2 ? "Peer-Peer" :
            nodetype == 4 ? "Mixed" : nodetype == 8 ? "Hybrid" : "");
        printf("\tNetBIOS Scope ID. . . . . . : %s\n", scope);
        printf("\tIP Routing Enabled. . . . . : %s\n", onoff("MSTCP", "EnableRouting"));
        printf("\tWINS Proxy Enabled. . . . . : %s\n", onoff("NBT", "EnableProxy"));
        printf("\tNetBIOS Resolution uses DNS : %s\n\n", onoff("NBT", "EnableDNS"));
    }
    for (i = 0; i < ncards; i++) {
        struct card *c = &cards[i];
        if (i) printf("\n");
        for (j = 0; kinds[j].type && kinds[j].type != (int)c->type; j++) ;
        printf("%sadapter %s:\n\n", kinds[j].name, c->name);
        if (all) {
            if (c->hwlen) {
                printf("\tPhysical Address. . . . . . : ");
                for (j = 0; j < (int)c->hwlen; j++) printf("%s%02X", j ? "-" : "", c->hw[j]);
                printf("\n");
            }
            printf("\tDHCP Enabled. . . . . . . . : %s\n", c->dhcp ? "Yes" : "No");
        }
        n = sizeof table; any = 0;
        if (ask(E_IP, 0, 0x200, 0x100, 0x102, 0, table, &n)) n = 0;
        for (k = 0, e = table; k < n / 24; k++, e += 6) if (e[1] == c->index) {
            any = 1;
            printf("\tIP Address. . . . . . . . . : %s\n\tSubnet Mask . . . . . . . . : %s\n", dotted(e[0]), dotted(e[2]));
        }
        if (!any) printf("\tIP Address. . . . . . . . . : \n\tSubnet Mask . . . . . . . . : \n");
        printf("\tDefault Gateway . . . . . . : ");
        n = sizeof table; any = 0;
        if (ask(E_IP, 0, 0x200, 0x100, 0x101, 0, table, &n)) n = 0;
        for (k = 0, e = table; k < n / 48; k++, e += 12) if (!e[0] && e[1] == c->index) printf(any++ ? "%38s%s\n" : "%s%s\n", "", dotted(e[6]));
        if (!any) printf("\n");
        if (!all) continue;
        if (c->dhcp) printf("\tDHCP Server . . . . . . . . : %s\n", c->server ? dotted(c->server) : "");
        if (havewins) {
            printf("\tPrimary WINS Server . . . . : %s\n", wins[0] ? dotted(wins[0]) : "");
            printf("\tSecondary WINS Server . . . : %s\n", wins[1] ? dotted(wins[1]) : "");
        }
        if (c->dhcp) {
            printf("\tLease Obtained. . . . . . . : %s\n", when(c->got));
            printf("\tLease Expires . . . . . . . : %s\n", when(c->ends));
        }
    }
}

int main(int argc, char **argv)
{
    static const char *names[] = { "all", "release", "renew" };
    int i, k, done = 0, failed = 0;
    static char only[130];
    int what = -1;
    printf("\nw16 IP Configuration\n\n");
    for (i = 1; i < argc; i++) {
        char *a = argv[i];
        if (*a != '/' && *a != '-') {
            if (what > 0 && strlen(only) + strlen(a) < sizeof only - 1) {   /* (a name may have blanks) */
                if (*only) strcat(only, " ");
                strcat(only, a);
                continue;
            }
            printf("Error: Unrecognized command line argument \"%s\"\n\n", a);
            usage();
        }
        if (*++a == '?') usage();
        for (k = 0; k < 3 && stricmp(a, names[k]); k++) ;
        if (k == 3) { printf("Error: Unrecognized command line argument \"%s\"\n\n", a); usage(); }
        if (what >= 0 && what != k) { printf("Error: Command line arguments conflict (/%s and /%s)\n\n", names[k], names[what]); usage(); }
        what = k;
    }
    if (!in_windows()) give_up("This program must be run in a DOS box, in 386 Enhanced mode");
    if (!driver(DEV_WSOCK)) give_up("The sockets driver (WSOCK.386) is not there");
    if (!windows_dir(dir)) give_up("couldn't find the system's directory");
    if (!find_cards() && what < 1) give_up("Failed to retrieve required information from TCP/IP");
    if (what < 1) { show(what == 0); return 0; }
    for (i = 0; i < ncards; i++) {
        struct { DWORD at, n; BYTE hw[8]; } q;
        if (!cards[i].dhcp || *only && stricmp(only, cards[i].name)) continue;
        q.at = 8; q.n = cards[i].hwlen; memcpy(q.hw, cards[i].hw, 8);
        fflush(stdout);
        if (call_driver(driver(DEV_VDHCP), what == 1 ? 3 : 2, sizeof q, &q, 0, 0, 0)) {
            printf("Error: Could not %s IP Address for %s\n", names[what], cards[i].name);
            failed = 1;
        } else { printf("IP Address for %s %sd Ok\n", cards[i].name, what == 1 ? "release" : "renewe"); done = 1; }
    }
    if (*only && !done && !failed) { printf("Error: No DHCP adapter is called \"%s\"\n", only); return 1; }
    if (what == 2 && done && find_cards()) show(0);
    return failed;
}
