/**
 * @file nbtstat.c
 * @brief NBTSTAT.EXE, w16's own: NetBIOS over TCP/IP's names and sessions
 * (ARCHITECTURE.md 12.44). For DOS boxes; the switches and lines of Microsoft
 * TCP/IP-32 3.11b's.
 */
#include <ctype.h>
#include <dos.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stack.h"

static DWORD vnbt, status;
static BYTE far *out;

static void usage(void)
{
    fprintf(stderr, "\nShows the names and sessions of NetBIOS over TCP/IP.\n\n"
           "NBTSTAT -a name | -A address | -c | -n | -r | -R | -s | -S [seconds]\n\n"
           "  -a name     The names that a computer has, asked by one of them.\n"
           "  -A address  The same, asked by its IP address.\n"
           "  -c          Other computers' names, and addresses, known at present.\n");
    fprintf(stderr, "  -n          This computer's own names.\n"
           "  -r          How names were found and registered.\n"
           "  -R          Forgets the known names, and reads LMHOSTS again.\n"
           "  -s          Sessions, with the other computers' names.\n"
           "  -S          Sessions, with their addresses.\n"
           "  seconds     Show it again and again, this far apart, until Ctrl+C.\n");
    exit(2);
}
/** @brief One of VNBT's functions; the answer is in out. @param in what goes
 *  with it, the status comes back there @return 0: it worked */
static int nbt(WORD fn, const void *in, WORD n)
{
    static BYTE both[32];
    WORD size;
    for (size = 600; ; size *= 2) {
        _ffree(out);
        if (!(out = _fmalloc(size))) fail("Unable to allocate required memory.\n", 0);
        _fmemset(out, 0, size);
        memset(both, 0, sizeof both);
        if (in) memcpy(both, in, n);
        in_call(1);
        call_driver(vnbt, FP_OFF((void far *)both), fn, out, size, FP_SEG((void far *)both), n < 4 ? 4 : n);
        in_call(0);
        status = *(DWORD *)both;
        if (status != 9 || size > 30000) return status != 0;
    }
}
static WORD word_at(int at) { return *(WORD far *)(out + at); }
static DWORD dword_at(int at) { return *(DWORD far *)(out + at); }
/** @brief A NetBIOS name's 16 bytes, printable. @return a buffer of its own */
static char *printable(int at)
{
    static char t[17];
    int i;
    for (i = 0; i < 16; i++) { t[i] = out[at + i]; if ((BYTE)t[i] < 0x20 || t[i] == 0x7F) t[i] = '.'; }
    return t;
}
static const char *kind(BYTE flags) { return flags & 0x80 ? "GROUP" : "UNIQUE"; }
static DWORD own;                       /* this computer's address, asked before the table */
static void node(void) { printf("\nNode IpAddress: [%s] Scope Id: [%s]\n", dotted(swapped(own)), ""); }
/** @brief The lines of an adapter status. */
static void names(void)
{
    static const char *const states[] = { "Registering", "??", "??", "??", "Registered", "Deregistered", "Conflict", "Conflict - Deregistered" };
    int i, at = 0x3C;
    printf("   Name               Type         Status\n---------------------------------------------\n");
    for (i = 0; i < (int)word_at(0x3A); i++, at += 18)
        printf("%-15.15s<%02X>  %-10s  %s\n", printable(at), out[at + 15], kind(out[at + 17]), out[at + 17] & 8 ? "??" : states[out[at + 17] & 7]);
}
static void own_names(void)
{
    BYTE in[24];
    memset(in, 0, sizeof in);
    in[0x11] = 1;                       /* (100h: an adapter status) */
    own = nbt(0x71, 0, 0) ? 0 : dword_at(0);
    if (nbt(0x68, in, sizeof in) || !word_at(0x3A)) { printf("No names in cache"); return; }
    node();
    printf("\n            NetBIOS Local Name Table\n\n");
    names();
}
static void cache(void)
{
    int i, at = 0x3C;
    own = nbt(0x71, 0, 0) ? 0 : dword_at(0);
    if (nbt(0x69, 0, 0) || !word_at(0x3A)) { printf("No names in cache"); return; }
    node();
    printf("\n              NetBIOS Remote Cache Name Table\n\n    Name              Type       Host Address    Life [sec]\n"
           "------------------------------------------------------------\n");
    for (i = 0; i < (int)word_at(0x3A); i++, at += 27)
        printf("%-15.15s<%02X>  %-10s  %-20.20s%-ld\n", printable(at), out[at + 15], kind(out[at + 17]), dotted(swapped(dword_at(at + 0x13))), dword_at(at + 0x17));
}
/** @brief Another computer's names. @param by_address -A */
static void remote(const char *who, int by_address)
{
    BYTE in[30];
    DWORD ip = 0;
    int i;
    memset(in, 0, sizeof in);
    if (by_address) {
        ip = address(who);
        if (ip == NOADDRESS || !ip) { printf("\nThis is not an IP address, like 11.11.12.13: \"%s\"\n", who); exit(1); }
        ip = swapped(ip);
        in[0x0E] = '*';
    } else for (i = 0; i < 15; i++) in[0x0E + i] = *who ? (BYTE)toupper(*who++) : ' ';
    *(DWORD *)in = ip;
    in[4] = 1; in[8] = 0x12; in[0x0A] = 0x11;   /* one address, 18 bytes, a NetBIOS name */
    if (nbt(0x73, in, sizeof in) || !word_at(0x3A)) { printf("Host not found."); return; }
    printf("\n       NetBIOS Remote Machine Name Table\n\n");
    names();
    printf("\nMAC Address = %02X-%02X-%02X-%02X-%02X-%02X\n", out[0], out[1], out[2], out[3], out[4], out[5]);
}
static void amount(DWORD n)
{
    static const char *const units[] = { "B  ", "KB ", "MB ", "GB " };
    int i;
    for (i = 0; i < 3 && n > 1000; i++) n /= 1000;
    printf("%6lu%s", n, units[i]);
}
static void sessions(int addresses)
{
    static const char *const states[] = { "ReconnectIdle", "Idle", "Associated", "Connecting", "In-coming", "Accepting", "Out-going", "Connected",
        "Disconnecting", "Disconnected" };
    DWORD i, st;
    int at = 4;
    char t[24];
    if (nbt(0x67, 0, 0) || !dword_at(0)) { printf("\nNo Connections"); return; }
    printf("\n                 NetBIOS Connection Table\n\nLocal Name             State    In/Out  Remote Host           Input   Output\n"
           "----------------------------------------------------------------------------\n");
    for (i = 0; i < dword_at(0); i++, at += 49) {
        if (!out[at + 8]) printf("%-21s", "");
        else if (out[at + 23] < 0x20 || out[at + 23] >= 0x80) printf("%-15.15s<%02X>  ", printable(at + 8), out[at + 23]);
        else printf("%-16.16s     ", printable(at + 8));
        st = dword_at(at);
        printf("%s", st < 10 ? states[(int)st] : st == 20 ? "Listening" : "Unbound");
        if (!dword_at(at + 4)) { printf("%-25s\n", ""); continue; }
        printf(out[at + 48] ? "  Out" : "  In");
        if (addresses) { sprintf(t, "%s", dotted(dword_at(at + 4))); printf("   %-19.19s", t); }
        else printf("   %-15.15s<%02X>", printable(at + 24), out[at + 39]);
        amount(dword_at(at + 40)); amount(dword_at(at + 44));
        printf("\n");
    }
}
static void resolved(void)
{
    int i, at;
    if (nbt(0x66, 0, 0)) { printf("\nRetrieval of Broadcast Resolved names failed."); return; }
    printf("\n\nNetBIOS Names Resolution and Registration Statistics\n----------------------------------------------------\n");
    printf("Resolved By Broadcast     = %lu\nResolved By Name Server   = %lu\n\n", dword_at(0), dword_at(8));
    printf("Registered By Broadcast   = %lu\nRegistered By Name Server = %lu\n", dword_at(4), dword_at(12));
    for (i = 0, at = 0x14; i < 8 && out[at]; i++, at += 16) {
        if (!i) printf("\n\n    NetBIOS Names Resolved By Broadcast\n---------------------------------------------\n");
        if (out[at + 15] != ' ') printf("       %15.15s<%02X>\n", printable(at), out[at + 15]); else printf("       %16.16s\n", printable(at));
    }
}

int main(int argc, char **argv)
{
    int c, what = 0;
    long seconds = -1;
    char *a, *end, *who = "";
    for (c = 1; c < argc; c++) {
        a = argv[c];
        if (*a != '-') {
            if (!what) usage();
            seconds = strtol(a, &end, 0);
            if (end == a) usage();
            break;
        }
        if (!*++a) usage();
        for (; *a; a++) {
            if (!strchr("sncRSraAN", *a)) usage();
            what = *a;
            if (what == 'a' || what == 'A') { if (!argv[c + 1]) usage(); who = argv[++c]; break; }
        }
    }
    if (!what) usage();
    interruptible();
    if (!(vnbt = driver(DEV_VNBT))) fail("NetBIOS over TCP/IP is not running.\n", 0);
    for (;;) {
        printf("\n");
        switch (what) {
        case 'n': case 'N': own_names(); break;
        case 'c': cache(); break;
        case 'a': case 'A': remote(who, what == 'A'); break;
        case 's': case 'S': sessions(what == 'S'); break;
        case 'r': resolved(); break;
        case 'R': printf(nbt(0x65, 0, 0) ? "\nThe name cache could not be purged.\n" : "\nSuccessful purge and preload of the NBT Remote Cache Name Table."); break;
        }
        if (seconds < 0) return 0;
        fflush(stdout);
        wait_ms(seconds * 1000);
    }
}
