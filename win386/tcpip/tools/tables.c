/**
 * @file tables.c
 * @brief TCP/IP's tables and counters for NETSTAT, ROUTE and ARP, by
 * VTCP.386's API (stack.h).
 */
#include <dos.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include "stack.h"

static DWORD vtcp;
static struct { DWORD index, instance; } cards[16];
static int ncards;

/** @brief VTCP's one function. @param op 0 ask, 1 set @param ctx where the
 *  last answer stopped, 16 bytes @return TDI's status */
static WORD tdi(WORD op, WORD entity, DWORD instance, WORD class, WORD id, void far *buf, DWORD *size, void *ctx)
{
    typedef WORD (__far __cdecl *API)(WORD op, DWORD far *id, void far *buf, DWORD far *size, void far *ctx);
    DWORD what[5];
    WORD r;
    what[0] = entity; what[1] = instance; what[2] = class; what[3] = 0x100; what[4] = id;
    in_call(1);
    r = ((API)vtcp)(op, what, buf, size, ctx);
    in_call(0);
    return r;
}
WORD get_info(WORD entity, DWORD instance, void far *buf, WORD size)
{
    BYTE ctx[16];
    DWORD n = size;
    memset(ctx, 0, sizeof ctx);
    _fmemset(buf, 0, size);
    return tdi(0, entity, instance, 0x200, 1, buf, &n, ctx);
}
WORD set_entry(WORD entity, DWORD instance, WORD id, void far *entry, WORD size)
{
    BYTE ctx[16];
    DWORD n = size;
    memset(ctx, 0, sizeof ctx);
    return tdi(1, entity, instance, 0x200, id, entry, &n, ctx);
}
void far *get_table(WORD entity, DWORD instance, WORD id, WORD size, int *count)
{
    BYTE ctx[16];
    char far *t = 0, far *more;
    WORD have, r, step = size * 16;
    DWORD n;
    int tries;
    *count = 0;
    for (tries = 0; tries < 20; tries++) {
        memset(ctx, 0, sizeof ctx);
        for (have = 0; have < 60000u - step; ) {
            if (!(more = _frealloc(t, have + step))) { _ffree(t); return 0; }
            t = more;
            n = step;
            r = tdi(0, entity, instance, entity ? 0x200 : 0x100, id, t + have, &n, ctx);
            if (r && r != 9) break;
            if (n > step) n = step;
            have += (WORD)n;
            if (!r || !n) { *count = have / size; return t; }
        }
        if (r != 0x1A) break;           /* (1Ah: it changed meanwhile, again) */
    }
    _ffree(t);
    return 0;
}
int tables_open(void)
{
    static struct if_entry e;
    DWORD ip[23], i;
    if (!(vtcp = driver(DEV_VTCP)) || get_info(E_IP, 0, ip, sizeof ip)) return 0;
    for (i = 0; i < ip[20] && ncards < 16; i++) {
        if (get_info(E_IF, i, &e, sizeof e)) continue;
        cards[ncards].index = e.index; cards[ncards++].instance = i;
    }
    return 1;
}
int card_count(void) { return ncards; }
DWORD card_instance(int i) { return cards[i].instance; }
DWORD instance_of(DWORD index)
{
    int i;
    for (i = 0; i < ncards; i++) if (cards[i].index == index) return cards[i].instance;
    return 0;
}
int print_routes(DWORD to, DWORD by)
{
    int n, m, i, j, shown = 0;
    struct route far *r = get_table(E_IP, 0, 0x101, sizeof *r, &n);
    struct ip_entry far *a = get_table(E_IP, 0, 0x102, sizeof *a, &m);
    for (i = 0; r && i < n; i++) {
        if (to != ANY && r[i].to != to || by != ANY && r[i].by != by) continue;
        for (j = 0; a && j < m && a[j].index != r[i].index; j++) ;
        if (!shown++) printf("  Network Address          Netmask  Gateway Address        Interface  Metric\n");
        printf("  %15s  %15s  %15s  %15s  %6lu\n", dotted(r[i].to), dotted(r[i].mask), dotted(r[i].by), dotted(a && j < m ? a[j].ip : 0), r[i].metric);
    }
    _ffree(r); _ffree(a);
    return shown;
}
