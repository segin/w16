/**
 * @file echo.c
 * @brief ICMP echoes for PING and TRACERT, by VIP.386's API (stack.h).
 */
#include <dos.h>
#include <string.h>
#include "stack.h"

static DWORD vip;
#pragma pack(1)
typedef struct { BYTE ttl, tos, flags, n; void far *data; } OPTS;
#pragma pack()

int echo_open(void) { return (vip = driver(DEV_VIP)) != 0; }

DWORD echo(DWORD to, DWORD ms, const void far *data, WORD n, const struct echo_options *o, struct echo_reply *r)
{
    typedef DWORD (__far __cdecl *API)(WORD fn, DWORD to, DWORD ms, const void far *data, WORD n, void far *back, WORD far *room, OPTS far *in, OPTS far *out);
    OPTS in, out;
    WORD got = r->room;
    DWORD st, start;
    in.ttl = o->ttl; in.tos = o->tos; in.flags = o->flags; in.n = o->n; in.data = (void far *)o->data;
    out.ttl = out.tos = out.flags = 0; out.n = sizeof r->opt; out.data = r->opt;
    start = ticks();
    in_call(1);
    st = ((API)vip)(0, to, ms, data, n, r->data, &got, &in, &out);
    in_call(0);
    r->ms = ticks() - start;
    r->from = to; r->n = 0;
    r->ttl = out.ttl; r->optlen = 0;
    if (!st) { r->n = got; r->optlen = out.n <= sizeof r->opt ? out.n : 0; }
    else if (got == 4) _fmemcpy(&r->from, r->data, 4);  /* who says so */
    else r->from = 0;
    return st;
}
const char *echo_text(DWORD st)
{
    static const char *const t[] = { "General failure.", "Destination net unreachable.", "Destination host unreachable.", "Destination protocol unreachable.",
        "Destination port unreachable.", "No resources.", "Bad option specified.", "Hardware error.", "Packet needs to be fragmented but DF set.",
        "Request timed out.", "General failure.", "Invalid source route specified.", "TTL expired in transit.", "TTL expired during reassembly.",
        "IP parameter problem.", "Source quench received.", "Specified option is too large.", "Destination specified is invalid." };
    return st > 11000 && st <= 11018 ? t[(int)(st - 11001)] : t[0];
}
