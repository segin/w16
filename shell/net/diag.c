/**
 * @file diag.c
 * @brief NET.EXE: DIAGNOSTICS: two computers, one that answers and one that
 * asks, over NetBIOS or IPX, as Windows for Workgroups 3.11's do it, so either
 * may be Microsoft's (ARCHITECTURE.md 15.27); and an adapter's state.
 *
 * NetBIOS: the one that answers has the name Z1Y2X3JPCMSTEST, the other
 * X3Y2Z1JPCTESTMS (or given ones). 100 messages of 32 words 1; the answer's
 * first word is the sum of all, 0C80h.
 * IPX, socket 4343h: 256 words each. The question to all: 1s; the answer
 * after a second: 3s. 99 messages of 1s and one of 2s; the answer, five
 * times: the sum of the 100 messages' words, 6500h.
 */
#include <conio.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "net.h"

static union REGS r;
static struct SREGS s;

static unsigned long ticks(void) { return *(volatile unsigned long far *)MK_FP(0x40, 0x6C); }

/** @brief Waits for so many of the clock's ticks, 18 a second. */
static void wait_ticks(unsigned n)
{
    unsigned long from = ticks();
    while (ticks() - from < n && ticks() >= from) ;
}

static int key_pressed(void)
{
    if (!kbhit()) return 0;
    if (!getch()) getch();
    return 1;
}

/** @brief One letter of several. */
static int choose(const char *question, const char *letters)
{
    static char answer[80];
    int i;
    for (i = 0; i < 5; i++) {
        say("%s", question);
        if (!read_line(answer, sizeof answer)) return 0;
        if (*answer && strchr(letters, toupper(*answer))) return toupper(*answer);
    }
    return 0;
}

static void good(void)
{
    say("\nThe other computer's answer is right.\nMessages are sent and received as they should be.\n");
}

static void bad(void)
{
    say("\nThe other computer's answer is wrong!\nMessages do not arrive as they were sent: look at the network card, the cable and\nthe plugs of both computers.\n");
}

/* ---- NetBIOS ---- */

struct ncb {
    unsigned char command, result, session, number;
    void far *buffer;
    unsigned length;
    char to[16], name[16];
    unsigned char receive, send;
    void far *post;
    unsigned char adapter, done;
    char reserved[14];
};

static int netbios(struct ncb *n)
{
    r.x.ax = 0x100;
    r.x.bx = FP_OFF(n);
    segread(&s);
    s.es = FP_SEG(n);
    int86x(0x5C, &r, &r, &s);
    return n->result;
}

/** @brief A command that is waited for */
static int command(struct ncb *n, int what, int adapter, void *buffer, unsigned length)
{
    n->command = what;
    n->adapter = adapter;
    n->buffer = buffer;
    n->length = length;
    n->post = 0;
    return netbios(n);
}

static int there(int adapter)
{
    static struct ncb n;
    memset(&n, 0, sizeof n);
    return command(&n, 0x7F, adapter, NULL, 0) == 3;
}

static int adapters(void)
{
    int a, all = 0;
    if (!_dos_getvect(0x5C)) return 0;
    for (a = 0; a < 8; a++)
        if (there(a)) all |= 1 << a;
    return all;
}

static struct ncb listens[8];
static unsigned packet[32];

static int name_command(int what, int adapter, const char *name)
{
    static struct ncb n;
    memset(&n, 0, sizeof n);
    memcpy(n.name, name, 16);
    return command(&n, what, adapter, NULL, 0);
}

static void ask_by_netbios(int all, const char *server, const char *client)
{
    static struct ncb n;
    int a, i, e = 1;
    say("A computer that answers is there; it is asked.\n");
    for (a = 0; a < 8; a++) {
        if (!(all & 1 << a) || name_command(0x30, a, client)) continue;
        memset(&n, 0, sizeof n);
        memcpy(n.to, server, 16);
        memcpy(n.name, client, 16);
        n.receive = n.send = 45;
        if (!(e = command(&n, 0x10, a, NULL, 0))) {
            for (i = 0; i < 32; i++) packet[i] = 1;
            for (i = 0; i < 100 && !(e = command(&n, 0x14, a, packet, sizeof packet)); i++) ;
            if (!e) {
                memset(packet, 0, sizeof packet);
                e = command(&n, 0x15, a, packet, sizeof packet);
            }
            command(&n, 0x12, a, NULL, 0);
            name_command(0x31, a, client);
            if (e) say("\nThe connection was lost (NetBIOS error %02X).\n", e);
            else if (packet[0] == 0x0C80) good();
            else bad();
            return;
        }
        name_command(0x31, a, client);
    }
    say("\nIt could not be called (NetBIOS error %02X).\n", e);
}

static void listen(int a, const char *server)
{
    struct ncb *n = listens + a;
    memset(n, 0, sizeof *n);
    n->to[0] = '*';
    memset(n->to + 1, ' ', 15);
    memcpy(n->name, server, 16);
    n->receive = n->send = 45;
    command(n, 0x91, a, NULL, 0);
}

static void answer_by_netbios(int all, const char *server)
{
    static struct ncb n;
    int a, i, k, e;
    unsigned sum;
    say("This computer answers now. Run NET DIAG on another one.\nAny key ends it.\n");
    for (a = 0; a < 8; a++)
        if (all & 1 << a) listen(a, server);
    while (!key_pressed())
        for (a = 0; a < 8; a++) {
            if (!(all & 1 << a) || listens[a].done == 0xFF) continue;
            if (listens[a].done) { listen(a, server); continue; }
            memset(&n, 0, sizeof n);
            n.session = listens[a].session;
            for (i = 0, sum = 0, e = 0; i < 100 && !(e = command(&n, 0x15, a, packet, sizeof packet)); i++)
                for (k = 0; k < n.length / 2; k++) sum += packet[k];
            if (!e) {
                memset(packet, 0, sizeof packet);
                packet[0] = sum;
                e = command(&n, 0x14, a, packet, sizeof packet);
            }
            command(&n, 0x12, a, NULL, 0);
            say(e ? "A computer has called, but was lost.\n" : "A computer has been answered.\n");
            listen(a, server);
        }
    for (a = 0; a < 8; a++)
        if (all & 1 << a && listens[a].done == 0xFF) {
            memset(&n, 0, sizeof n);
            command(&n, 0x35, a, listens + a, 0);
        }
}

static int by_netbios(int all)
{
    static char server[16] = "Z1Y2X3JPCMSTEST", client[16] = "X3Y2Z1JPCTESTMS", line[80];
    int a, e, found = 0, have = 0;
    if (given[O_NAMES]) {
        say("The name of the computer that answers (the same on both): ");
        if (!read_line(line, sizeof line) || !*line) return 0;
        memset(server, ' ', 15);
        memcpy(server, strupr(line), strlen(line) < 15 ? strlen(line) : 15);
        memcpy(client, server, 16);
        client[0] = client[0] == '~' ? 'A' : client[0] + 1;
    }
    for (a = 0; a < 8; a++) {
        if (!(all & 1 << a)) continue;
        e = name_command(0x30, a, server);
        if (e == 0x16) found = 1;
        else if (!e) have |= 1 << a;
        else say("Adapter %d: NetBIOS error %02X.\n", a, e);
    }
    if (found) {
        for (a = 0; a < 8; a++) if (have & 1 << a) name_command(0x31, a, server);
        ask_by_netbios(all, server, client);
        return 0;
    }
    if (!have) return ERR_NO_NETBIOS;
    e = choose("No computer that answers was found.\nDoes NET DIAG run on another computer of the network now? (Y/N) ", "YN");
    if (e == 'Y') say("\nThen this computer and that one do not reach each other: look at the network card's settings\n"
        "in PROTOCOL.INI, the cable and the plugs.\n");
    else if (e == 'N') answer_by_netbios(have, server);
    for (a = 0; a < 8; a++) if (have & 1 << a) name_command(0x31, a, server);
    return 0;
}

/* ---- IPX ---- */

#define SOCKET 0x4343

struct ecb {
    void far *link, far *event;
    volatile unsigned char busy, result;        /* (they change at interrupt time) */
    unsigned socket;
    char own[16];
    unsigned char near_to[6];
    unsigned pieces;
    void far *head;
    unsigned head_length;
    void far *data;
    unsigned data_length;
};
struct ipx_head {
    unsigned sum, length;
    unsigned char hops, kind;
    unsigned char to_net[4], to[6];
    unsigned to_socket;
    unsigned char from_net[4], from[6];
    unsigned from_socket;
};

static void (far *ipx_entry)(void);
extern int ipx_call(unsigned bx, unsigned ax, unsigned dx, unsigned es, unsigned si);
#pragma aux ipx_call = "push bp" "call dword ptr ss:ipx_entry" "pop bp" "xor ah,ah" \
    parm [bx] [ax] [dx] [es] [si] value [ax] modify [ax bx cx dx si di es];

static struct ecb out_ecb, in_ecb;
static struct ipx_head out_head, in_head;
static unsigned out_data[256];
static volatile unsigned in_data[256];

static int ipx_there(void)
{
    r.x.ax = 0x7A00;
    int86x(0x2F, &r, &r, &s);
    if (r.h.al != 0xFF) return 0;
    ipx_entry = MK_FP(s.es, r.x.di);
    return 1;
}

static void ipx_listen(void)
{
    memset(&in_ecb, 0, sizeof in_ecb);
    in_ecb.socket = SOCKET;
    in_ecb.pieces = 2;
    in_ecb.head = &in_head;
    in_ecb.head_length = sizeof in_head;
    in_ecb.data = (void *)in_data;
    in_ecb.data_length = sizeof in_data;
    ipx_call(4, 0, 0, FP_SEG(&in_ecb), FP_OFF(&in_ecb));
}

/** @brief Sends 256 words. @param to a whole address of 12 bytes, NULL: all @param nearby the next station's */
static void ipx_send(const unsigned char *to, const unsigned char *nearby, unsigned word)
{
    int i;
    while (out_ecb.busy) ipx_call(10, 0, 0, 0, 0);
    for (i = 0; i < 256; i++) out_data[i] = word;
    memset(&out_ecb, 0, sizeof out_ecb);
    memset(&out_head, 0, sizeof out_head);
    out_ecb.socket = SOCKET;
    out_ecb.pieces = 2;
    out_ecb.head = &out_head;
    out_ecb.head_length = sizeof out_head;
    out_ecb.data = out_data;
    out_ecb.data_length = sizeof out_data;
    out_head.kind = 4;
    if (to) { memcpy(out_head.to_net, to, 10); memcpy(out_ecb.near_to, nearby, 6); }
    else { memset(out_head.to, 0xFF, 6); memset(out_ecb.near_to, 0xFF, 6); }
    out_head.to_socket = SOCKET;
    ipx_call(3, 0, 0, FP_SEG(&out_ecb), FP_OFF(&out_ecb));
    while (out_ecb.busy) ipx_call(10, 0, 0, 0, 0);
}

/** @brief Waits for something that is not from this computer. @return is there something? */
static int ipx_wait(const unsigned char *own, unsigned n)
{
    unsigned long from = ticks();
    while (ticks() - from < n && ticks() >= from) {
        if (in_ecb.busy) { ipx_call(10, 0, 0, 0, 0); continue; }
        if (!in_ecb.result && memcmp(in_head.from, own + 4, 6)) return 1;
        ipx_listen();
    }
    return 0;
}

static int by_ipx(void)
{
    static unsigned char own[12], other[10], nearby[6];
    unsigned sum, i;
    int e;
    ipx_call(9, 0, 0, FP_SEG(own), FP_OFF(own));
    e = ipx_call(0, 0, SOCKET, 0, 0);
    if (e) { say("The IPX socket cannot be opened (error %02X).\n", e); return 0; }
    ipx_listen();
    ipx_send(NULL, NULL, 1);
    say("Looking for a computer that answers...\n");
    for (;;) {
        e = ipx_wait(own, 73);
        if (!e || in_data[0] == 3) break;
        ipx_listen();
    }
    if (e) {
        memcpy(other, in_head.from_net, 10);
        memcpy(nearby, in_ecb.near_to, 6);
        say("One is there; it is asked.\n");
        for (i = 0; i < 99; i++) { ipx_send(other, nearby, 1); wait_ticks(2); }
        ipx_listen();
        ipx_send(other, nearby, 2);
        if (!ipx_wait(own, 55)) say("\nIt does not answer any more.\n");
        else if (in_data[0] == 0x6500) good();
        else bad();
    } else {
        e = choose("No computer that answers was found.\nDoes NET DIAG run on another computer of the network now? (Y/N) ", "YN");
        if (e == 'Y') say("\nThen this computer and that one do not reach each other: look at the network card's settings,\nthe cable and the plugs.\n");
        else if (e == 'N') {
            say("This computer answers now. Run NET DIAG on another one.\nAny key ends it.\n");
            for (ipx_listen(); !key_pressed(); ) {
                if (!ipx_wait(own, 4)) continue;
                memcpy(other, in_head.from_net, 10);
                memcpy(nearby, in_ecb.near_to, 6);
                sum = 0;
                if (in_data[0] != 1) { ipx_listen(); continue; }
                ipx_listen();
                wait_ticks(18);
                ipx_send(other, nearby, 3);
                while (ipx_wait(own, 37)) {
                    unsigned last = in_data[0];
                    for (i = 0; i < 256; i++) sum += in_data[i];
                    ipx_listen();
                    if (last != 1) break;
                }
                wait_ticks(2);
                for (i = 0; i < 5; i++) ipx_send(other, nearby, sum);
                say("A computer has been answered.\n");
            }
        }
    }
    ipx_call(1, 0, SOCKET, 0, 0);
    return 0;
}

/* ---- an adapter's state ---- */

static int status(int all)
{
    static struct ncb n;
    static struct {
        unsigned char address[6];
        unsigned char version[4];
        unsigned minutes, crc, alignment, collisions, aborted;
        unsigned long sent, received;
        unsigned repeated, no_room;
        char reserved[8];
        unsigned free_ncbs, ncbs, most_ncbs;
        char reserved2[4];
        unsigned sessions, set_sessions, most_sessions, largest, count;
        struct { char name[16]; unsigned char number, flags; } names[18];
    } t;
    static char line[80], digit[4] = "0";
    int a = 0, i, e;
    say("The name of the computer (only Enter: this one): ");
    if (!read_line(line, sizeof line)) return 0;
    for (a = 0; a < 8 && !(all & 1 << a); a++) ;
    if (all & all - 1) {
        say("The adapter's number (0 to 7): ");
        if (!read_line(digit, sizeof digit)) return 0;
        a = *digit - '0';
    }
    if (a < 0 || a > 7 || !(all & 1 << a)) { say("There is no such adapter.\n"); return 0; }
    memset(&n, 0, sizeof n);
    memset(n.to, ' ', 16);
    if (*line) { n.to[15] = 0; memcpy(n.to, strupr(line), strlen(line) < 15 ? strlen(line) : 15); }
    else n.to[0] = '*';
    e = command(&n, 0x33, a, &t, sizeof t);
    if (e && e != 6) { say("\nNo answer (NetBIOS error %02X).\n", e); return 0; }
    say("\nAddress of the card:          %02X-%02X-%02X-%02X-%02X-%02X\n", t.address[0], t.address[1], t.address[2], t.address[3], t.address[4], t.address[5]);
    say("Running for:                  %u minutes\n", t.minutes);
    say("Commands (free, there, most): %u, %u, %u\n", t.free_ncbs, t.ncbs, t.most_ncbs);
    say("Sessions (used, there, most): %u, %u, %u\n", t.sessions, t.set_sessions, t.most_sessions);
    say("Messages sent:                %lu, %u again, %u given up\n", t.sent, t.repeated, t.aborted);
    say("Messages received:            %lu\n", t.received);
    say("No room for a message:        %u times\n", t.no_room);
    say("Errors on the cable:          %u checksums, %u alignments, %u collisions\n", t.crc, t.alignment, t.collisions);
    for (i = 0; i < t.count && i < 18; i++) {
        int last = t.names[i].name[15] & 0xFF;
        t.names[i].name[15] = 0;
        say("Name %2d: %-15s <%02X>  %s%s\n", i + 1, t.names[i].name, last, t.names[i].flags & 0x80 ? "group" : "computer",
            (t.names[i].flags & 7) == 4 ? "" : ", not in use");
    }
    return 0;
}

int diagnose(void)
{
    int all = adapters(), ipx, e;
    if (!all && !start(S_NETBEUI)) all = adapters();    /* (Microsoft's does so, too, even if IPX is there) */
    ipx = ipx_there();
    if (given[O_STATUS]) return all ? status(all) == 0 ? DONE : 0 : ERR_NO_NETBIOS;
    if (!all && !ipx) return ERR_NO_NETBIOS;
    if (all && ipx) {
        e = choose("Both NetBIOS and IPX are there. Which one is to be tested? N, I, or E to end: ", "NIE");
        if (e == 'E' || !e) return DONE;
        ipx = e == 'I';
    } else
        ipx = !all;
    e = ipx ? by_ipx() : by_netbios(all);
    return e ? e : DONE;
}
