/**
 * @file net.c
 * @brief VREDIR.386: the network functions of INT 21h (AX=5Fxxh) and INT
 * 2Fh (AX=11xxh) that LAN Manager's programs and WFWNET.DRV use
 * (ARCHITECTURE.md 12.29).
 */
#include "vr.h"

/** @brief Who is logged on. @param user 0 or 1 @param name (21)
 * @param password (17) @return 0: nobody */
int net_user(vu32 user, char *name, char *password)
{
    (void)user;
    (void)name;
    (void)password;
    return 0;
}

/** @brief What seg:off of a program is in ring 0. @param c its registers
 * @param what Map_Flat's: 3800h ES:DI, 3C04h DS:SI, 3C14h DS:DX
 * @return the linear address, 0 for none */
static vu8 *client(struct client_regs *c, vu32 what)
{
    struct vregs r;
    zero(&r, sizeof r);
    r.eax = what;
    r.ebp = (vu32)c;
    vmm_map_flat(&r);
    return r.eax == 0xFFFFFFFF ? 0 : (vu8 *)r.eax;
}
static void set_w(vu32 *reg, vu32 v) { *reg = *reg & 0xFFFF0000 | v & 0xFFFF; }

/* ---- structures with strings after them ---- */

/** @brief A program's buffer being filled: fixed fields from the start,
 * strings from the end down. */
struct pack {
    vu8 *b;
    vu32 at, end, need, size;           /* need: what all takes */
    vu32 base;                          /* the buffer's far address */
};
static void pk_open(struct pack *k, vu8 *b, vu32 size, vu32 fixed, vu32 base)
{
    k->b = b;
    k->at = 0;
    k->size = k->end = size;
    k->need = fixed;
    k->base = base;
    if (fixed <= size)
        zero(b, fixed);
    else
        k->size = k->end = 0;
}
static void pk_w(struct pack *k, vu32 v)
{
    if (k->at + 2 <= k->size)
        w16(k->b + k->at, v);
    k->at += 2;
}
static void pk_str(struct pack *k, const char *s, vu32 fixed)
{
    vu32 n = len(s) + 1;
    k->need += n;
    if (k->end >= n && k->end - n >= fixed) {
        k->end -= n;
        copy(k->b + k->end, s, n);
        w32(k->b + k->at, k->base + k->end);
    } else
        k->end = 0;
    k->at += 4;
}

/** @brief NetWkstaGetInfo's structure. @return DOS's error; what all takes in *need */
static vu32 wksta(vu32 level, vu8 *b, vu32 size, vu32 base, vu32 *need)
{
    static const vu16 numbers[] = { 0, 0, 0, 0, 0, 0, 0, 0, 0x258, 0x258, 6, 6, 0, 2, 0xB04, 0, 0x2D, 0, 0, 3, 0, 0, 0, 0 };
    char user[21], pw[17];
    struct pack k;
    vu32 fixed = level == 0 ? 0x52 : level == 1 ? 0x5C : 0x16, i;
    if (level > 1 && level != 10)
        return 0x7C;
    user[0] = pw[0] = 0;
    net_user(0, user, pw);
    zero(pw, sizeof pw);
    pk_open(&k, b, size, fixed, base);
    if (level == 10) {
        pk_str(&k, set.computer, fixed);
        pk_str(&k, user, fixed);
        pk_str(&k, set.workgroup, fixed);
        pk_w(&k, 0x3302);               /* 2.51 */
        pk_str(&k, user[0] ? set.workgroup : "", fixed);
        pk_str(&k, "", fixed);
    } else {
        k.at = 6;
        pk_str(&k, set.windir, fixed);
        pk_str(&k, set.computer, fixed);
        pk_str(&k, user, fixed);
        pk_str(&k, set.workgroup, fixed);
        pk_w(&k, 0x3302);
        for (i = 0; i < sizeof numbers / 2; i++)
            pk_w(&k, numbers[i]);
        pk_str(&k, "", fixed);
        pk_str(&k, "", fixed);
        pk_w(&k, 1);
        if (level == 1) {
            pk_str(&k, user[0] ? set.workgroup : "", fixed);
            pk_str(&k, "", fixed);
            pk_w(&k, 3);
        }
    }
    *need = k.need;
    return k.need > size ? 0x84B : 0;
}

/* ---- the functions ---- */

/** @brief 5F81h: the transports, 6 bytes each. */
static vu32 transports(struct ioreq *p, struct client_regs *c)
{
    vu8 rec[6 * NLANA], *b = p->data;
    vu32 n = nb_list(rec) * 6, size = c->ecx & 0xFFFF;
    if (c->ebx & 0xFFFF)
        return 0x7C;
    if (size < n) {
        copy(b, rec, size / 6 * 6);
        set_w(&c->ecx, size / 6 * 6);
        set_w(&c->edx, n);
        return 0x6F;
    }
    copy(b, rec, n);
    set_w(&c->ecx, n);
    return 0;
}

/** @brief 5F41h, 5F42h: NetServiceEnum, NetServiceGetInfo: the one service
 * there is. */
static vu32 services(struct client_regs *c, int one)
{
    vu32 level = c->ebx & 0xFFFF, size = c->ecx & 0xFFFF, n;
    vu8 *b = client(c, 0x3800);
    if (one)
        return 0x888;                   /* (as Microsoft's answers for its own, too) */
    if (level > 2)
        return 0x7C;
    n = level == 0 ? 16 : level == 1 ? 24 : 88;
    if (!b)
        return E_PARAM;
    set_w(&c->edx, 1);
    if (size < n) {
        set_w(&c->ecx, 0);
        return 0xEA;
    }
    zero(b, n);
    copys((char *)b, "WORKSTATION", 16);
    if (level)
        w16(b + 16, 3);
    if (level == 2)
        copys((char *)b + 24, "New Redirector", 64);
    set_w(&c->ecx, 1);
    return 0;
}

/** @brief 1184h: settings, by BX. @return DOS's error */
static vu32 config(struct client_regs *c)
{
    vu32 what = c->ebx & 0xFFFF;
    char *b = (char *)client(c, 0x3800);
    if (what == 7) {
        set_w(&c->eax, 1);
        return 0;
    }
    if (what == 0 || what == 13 || what == 14)
        return 0;
    if (!b)
        return E_PARAM;
    switch (what) {
    case 2:
        copy(b, set.windir, len(set.windir));   /* (without a NUL, as Microsoft's) */
        return 0;
    case 3:
        copys(b, set.computer, 16);
        return 0;
    case 5:
        copys(b, set.workgroup, 16);
        return 0;
    case 6:
        b[0] = 0;
        return 0;
    }
    return E_FUNC;
}

/**
 * @brief IFSMGR's service 26h, a network function (vrd.asm).
 * @param p a request block: the error goes there; +14 DS:DX
 * @param c the program's registers
 * @param id the provider meant, FFFFFFFFh any
 * @return 0: done, 1: not ours
 */
int __cdecl vr_netfunction(struct ioreq *p, struct client_regs *c, vu32 id)
{
    vu32 e, ax = c->eax & 0xFFFF, need = 0;
    if ((id != 0xFFFFFFFF && id != provider) || !started)
        return 1;
    switch (ax) {
    case 0x5F30:                        /* the version: 2.51 */
        set_w(&c->eax, 0xFB);
        e = 0;
        break;
    case 0x5F41: e = services(c, 0); break;
    case 0x5F42: e = services(c, 1); break;
    case 0x5F44: {
        vu8 *b = client(c, 0x3800);
        e = b ? wksta(c->ebx & 0xFFFF, b, c->ecx & 0xFFFF, c->es << 16 | c->edi & 0xFFFF, &need) : E_PARAM;
        if (e == 0x84B)
            set_w(&c->edx, need);
        break;
    }
    case 0x5F4C: case 0x5F53:
        set_w(&c->ebx, 0);
        set_w(&c->ecx, 0);
        e = 0x17E6;                     /* no list of servers */
        break;
    case 0x5F81: e = transports(p, c); break;
    case 0x1180: case 0x118B: case 0x118D: {    /* who is logged on; where */
        char user[21], pw[17], *b = (char *)client(c, 0x3800);
        user[0] = 0;
        net_user(0, user, pw);
        if (b && (c->ecx & 0xFFFF))
            copys(b, ax == 0x118D && user[0] ? set.workgroup : user, c->ecx & 0xFFFF);
        if (ax == 0x1180 && !user[0])
            set_w(&c->ecx, 0);
        e = 0;
        break;
    }
    case 0x1184: e = config(c); break;
    default:
        dbg("VR fn "); dbgx(c->eax); dbgx(c->ebx); dbgx(c->ecx); dbg("\r\n");
        return 1;
    }
    p->error = (vu16)e;
    return 0;
}
