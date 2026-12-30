/**
 * @file nb.c
 * @brief NETRDR.EXE: NetBIOS, INT 5Ch. Every command waits until it is done.
 */
#include <dos.h>
#include <string.h>
#include "rdr.h"

struct ncb ncb;
u8 adapters;
static u8 number[8];                    /* our name's, on each adapter */

extern void int_5c(struct ncb far *n);
#pragma aux int_5c = "push bp" "mov ax,100h" "int 5Ch" "pop bp" parm [es bx] modify exact [ax cx dx si di];

/** @brief NetBIOS's errors as DOS's */
static int error_of(u8 e)
{
    switch (e) {
    case 0: case 6: return 0;
    case 5: case 0x0B: case 0x18: case 8: case 0x0A: return E_GONE;
    case 0x14: return E_NOPATH;
    case 0x12: return E_NOTLISTEN;
    case 0x0D: case 0x16: case 0x19: return 52;
    case 0x0E: return E_NAMES;
    case 0x11: return 69;
    case 0x09: case 0x21: case 0x22: return E_BUSY;
    }
    return e >= 0x40 ? 57 : E_NETERR;
}

static int go(u8 command, u8 adapter)
{
    ncb.command = command;
    ncb.adapter = adapter;
    ncb.post = 0;
    int_5c(&ncb);
    return error_of(ncb.result);
}

static void padded(char *to, const char *name, char last)
{
    int i;
    for (i = 0; i < 15 && name[i]; i++) to[i] = name[i];
    for (; i < 15; i++) to[i] = ' ';
    to[15] = last;
}

int nb_start(void)
{
    int a, e = 0;
    if (!_dos_getvect(0x5C)) return 1;
    for (a = 0; a < 8; a++) {
        memset(&ncb, 0, sizeof ncb);
        if (!go(0x7F, a) || ncb.result != 3) continue;          /* (no such command, says one that is there) */
        padded(ncb.name, my_name, 0);
        if ((e = go(0x30, a)) != 0) break;
        number[a] = ncb.number;
        adapters |= 1 << a;
    }
    if (e) nb_stop();
    return e ? e : adapters ? 0 : 1;
}

void nb_stop(void)
{
    int a;
    for (a = 0; a < 8; a++)
        if (adapters & 1 << a) {
            padded(ncb.name, my_name, 0);
            go(0x31, a);
        }
    adapters = 0;
}

int nb_call(const char *server, u8 *adapter, u8 *session)
{
    int a, e = E_NOPATH, one;
    for (a = 0; a < 8; a++) {
        if (!(adapters & 1 << a)) continue;
        memset(&ncb, 0, sizeof ncb);
        padded(ncb.to, server, 0x20);
        padded(ncb.name, my_name, 0);
        ncb.receive = 60;               /* half seconds; what takes longer than that is lost */
        ncb.send = 60;
        if (!(one = go(0x10, a))) {
            *adapter = a;
            *session = ncb.session;
            return 0;
        }
        if (one != E_GONE) e = one;
    }
    return e;
}

int nb_send(u8 adapter, u8 session, void far *data, u16 n)
{
    ncb.session = session;
    ncb.buffer = data;
    ncb.length = n;
    return go(0x14, adapter);
}

int nb_receive(u8 adapter, u8 session, void far *data, u16 *n)
{
    int e;
    ncb.session = session;
    ncb.buffer = data;
    ncb.length = *n;
    e = go(0x15, adapter);
    *n = ncb.length;
    return ncb.result == 6 ? E_MORE : e;
}

void nb_hangup(u8 adapter, u8 session)
{
    ncb.session = session;
    go(0x12, adapter);
}
