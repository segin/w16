/**
 * @file net.c
 * @brief VREDIR.386: the network functions of INT 21h (AX=5Fxxh) and INT
 * 2Fh (AX=11xxh) that LAN Manager's programs and WFWNET.DRV use
 * (ARCHITECTURE.md 12.29).
 */
#include "vr.h"

static char user_name[21] = { 1 }, user_password[17] = { 1 };
char user_domain[17] = { 1 };           /* INT 2Fh AX=118Eh's */
static char user_other[17] = { 1 };     /* 118Ch's */

void net_start(void)
{
    zero(user_name, sizeof user_name);
    zero(user_password, sizeof user_password);
    zero(user_domain, sizeof user_domain);
    zero(user_other, sizeof user_other);
}

/** @brief Who is logged on. @param user 0 or 1 @param name (21)
 * @param password (17) @return 0: nobody */
int net_user(vu32 user, char *name, char *password)
{
    if (user || !user_name[0])
        return 0;
    copys(name, user_name, 21);
    copys(password, user_password, 17);
    return 1;
}

/** @brief INT 2Fh AX=1181h: a user logs on; his name and password at DS:DX.
 * Servers are told when they are asked something next. */
static vu32 logon(const char *s)
{
    vu32 n, l;
    if (!s)
        return E_PARAM;
    n = len(s);
    for (l = 0; l < NLANA; l++)
        nb_drop_name(l, NAME_USER);
    zero(user_password, sizeof user_password);
    copys(user_name, s, sizeof user_name);
    if (n)
        copys(user_password, s + n + 1, sizeof user_password);
    vc_new_user();
    if (n && !same(user_name, set.computer))    /* (his messages; the computer has its own) */
        for (l = 0; l < NLANA; l++)
            if (lana_mask >> l & 1)
                nb_add_name(l, NAME_USER, 0);
    nb_drop_name(NIPX, NAME_USER);
    if (n && nw_ready)
        nb_add_name(NIPX, NAME_USER, 0);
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
        pk_str(&k, user_domain, fixed);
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
            pk_str(&k, user_domain, fixed);
            pk_str(&k, "", fixed);
            pk_w(&k, 3);
        }
    }
    *need = k.need;
    return k.need > size ? 0x84B : 0;
}

/** @brief A remote computer asks SERVER for NetWkstaGetInfo.
 * @param ctx SERVER's @param args the call's arguments, the last one first:
 * where the length goes, the buffer's size and address, the level (addresses
 * are linear) @return its status */
static vu32 __cdecl remote_wksta(vu32 *ctx, vu8 *args)
{
    vu32 need = 0, buf = r32(args + 6), e;
    (void)ctx;
    if (!buf || !r32(args))
        return E_PARAM;
    e = wksta(r16(args + 10), (vu8 *)buf, r16(args + 4), buf, &need);
    w16((vu8 *)r32(args), need);
    return e;
}
static struct { vu32 fn; const char *form; vu32 nulls, data; } remote_desc = { (vu32)remote_wksta, "WrLh", 0, 0 };

void net_server(void)
{
    struct vregs r;
    zero(&r, sizeof r);
    server_version(&r);
    if ((r.eflags & VF_CF) || !(r.eax & 0xFFFF))
        return;                         /* (not loaded) */
    zero(&r, sizeof r);
    r.eax = 63;
    r.esi = (vu32)&remote_desc;
    server_register(&r);
}

/* ---- the functions ---- */

/** @brief A far address in a program's structure as a linear one. */
static vu8 *far_lin(struct client_regs *c, vu32 a)
{
    struct vregs r;
    vu32 b;
    if (!a)
        return 0;
    zero(&r, sizeof r);
    vmm_get_cur_vm(&r);
    if (c->eflags & 0x20000)
        return (vu8 *)((a >> 16 << 4) + (a & 0xFFFF) + CB_HIGH_LINEAR(r.ebx));
    b = _SelectorMapFlat(r.ebx, a >> 16, 0);
    return b == 0xFFFFFFFF ? 0 : (vu8 *)(b + (a & 0xFFFF));
}

/** @brief 5F3Dh: a transaction to a server's pipe, which NETAPI.DLL makes
 * remote administration of. At DS:DX: +0 \\SERVER\PIPE\NAME, +8 the
 * parameters, +0Ch the data, +14h and +18h where the answer's go (far
 * addresses), +1Ch their lengths, +20h the rooms there, +28h milliseconds. */
static vu32 raw_transact(struct ioreq *p, struct client_regs *c)
{
    vu8 *d = p->data;
    char server[17], *s;
    struct trans t;
    struct res *res;
    vu32 e, n;
    if (!d || !(s = (char *)far_lin(c, r32(d))) || s[0] != '\\' || s[1] != '\\')
        return E_PARAM;
    s += 2;
    for (n = 0; *s && *s != '\\'; s++)
        if (n < 16)
            server[n++] = up(*s);
    server[n] = 0;
    if (!n || n > 15 || !*s)
        return E_NOSERVER;
    zero(&t, sizeof t);
    t.cmd = 0x25;
    t.name = s;
    t.par = far_lin(c, r32(d + 8));
    t.data = far_lin(c, r32(d + 0x0C));
    t.rp = far_lin(c, r32(d + 0x14));
    t.rd = far_lin(c, r32(d + 0x18));
    t.np = t.par ? r16(d + 0x1C) : 0;
    t.nd = t.data ? r16(d + 0x1E) : 0;
    t.maxp = t.rp ? r16(d + 0x20) : 0;
    t.maxd = t.rd ? r16(d + 0x22) : 0;
    t.timeout = r32(d + 0x28);
    res = ipc_get(server, 0, &e);
    if (!res)
        return e == E_NOSHARE ? 0x85D : e;
    e = transact(res, p, &t);
    res->pins--;
    return e;
}

/** @brief 5F81h: the transports, 6 bytes each. */
static vu32 transports(struct ioreq *p, struct client_regs *c)
{
    vu8 rec[6 * NLANA + 6], *b = p->data;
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

/** @brief 1184h: settings, by BL (BH is used for something else, 0Dh only:
 * WFWNET.DRV keeps a few bytes here). @return DOS's error */
static vu32 config(struct client_regs *c)
{
    static vu8 kept[256] = { 1 };
    static vu32 nkept = 0;
    vu32 what = c->ebx & 0xFF, n = c->ecx & 0xFFFF;
    char *b = (char *)client(c, 0x3800);
    if (what == 7) {
        set_w(&c->eax, 1);
        return 0;
    }
    if (what == 0)
        return 0;
    if (what == 13) {                   /* CX bytes at ES:DI are kept */
        nkept = !b ? 0 : n > sizeof kept ? sizeof kept : n;
        copy(kept, b, nkept);
        return 0;
    }
    if (what == 14) {                   /* and given back */
        if (n > nkept)
            n = nkept;
        if (b)
            copy(b, kept, n);
        set_w(&c->ecx, n);
        return 0;
    }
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
    case 0x5F3D: case 0x5F54: e = raw_transact(p, c); break;
    case 0x5F40: {                      /* NetMessageBufferSend: DS:DX +0 to whom, +4 the text, +8 its length */
        vu8 *d = p->data, *to = d ? far_lin(c, r32(d)) : 0, *text = d ? far_lin(c, r32(d + 4)) : 0;
        e = to && text ? message_send((char *)to, text, r16(d + 8)) : E_PARAM;
        break;
    }
    case 0x5F41: e = services(c, 0); break;
    case 0x5F42: e = services(c, 1); break;
    case 0x5F44: {
        vu8 *b = client(c, 0x3800);
        e = b ? wksta(c->ebx & 0xFFFF, b, c->ecx & 0xFFFF, c->es << 16 | c->edi & 0xFFFF, &need) : E_PARAM;
        if (e == 0x84B)
            set_w(&c->edx, need);
        break;
    }
    case 0x5F4C: {                      /* NetServerEnum: servers */
        vu8 *b = client(c, 0x3800);
        vu32 n = 0, all = 0;
        e = b ? server_list(p, c->ebx & 0xFFFF, b, c->ecx & 0xFFFF, c->es << 16 | c->edi & 0xFFFF, 2, 0, &n, &all)
              : E_PARAM;
        set_w(&c->eax, 0);
        set_w(&c->ebx, n);
        set_w(&c->ecx, all);
        break;
    }
    case 0x5F53: {                      /* NetServerEnum2: DS:DX +0 level, +2 buffer, +6 size, +8 kinds, +0Ch workgroup */
        vu8 *d = p->data, *b = d ? far_lin(c, r32(d + 2)) : 0;
        vu32 n = 0, all = 0;
        e = d ? server_list(p, r16(d), b, b ? r16(d + 6) : 0, r32(d + 2), r32(d + 8),
                            (char *)far_lin(c, r32(d + 0x0C)), &n, &all) : E_PARAM;
        set_w(&c->eax, 0);
        set_w(&c->ebx, n);
        set_w(&c->ecx, all);
        break;
    }
    case 0x5F81: e = transports(p, c); break;
    case 0x1181:
        e = logon((const char *)p->data);
        p->error = (vu16)e;
        return e ? 0 : 2;
    case 0x118C: case 0x118E: {
        const char *b = (const char *)client(c, 0x3800);
        if (b)
            copys(ax == 0x118C ? user_other : user_domain, b, 17);
        e = 0;
        break;
    }
    case 0x1180: case 0x118B: case 0x118D: {    /* who is logged on; where */
        char *b = (char *)client(c, 0x3800);
        if (b && (c->ecx & 0xFFFF))
            copys(b, ax == 0x1180 ? user_name : ax == 0x118B ? user_other : user_domain, c->ecx & 0xFFFF);
        if (ax == 0x1180)
            set_w(&c->ecx, 0);
        e = 0;
        break;
    }
    case 0x1184: e = config(c); break;
    default:
        dbg("VR fn "); dbgx(c->eax); dbgx(c->ebx); dbgx(c->ecx); dbg("\r\n");
        return 1;
    }
    dbg("VR fn "); dbgx(ax); dbgx(c->ebx); dbgx(c->ecx); dbgx(e); dbg("\r\n");
    p->error = (vu16)e;
    return 0;
}
