/**
 * @file net.c
 * @brief VREDIR.386: the network functions of INT 21h (AX=5Fxxh) and INT
 * 2Fh (AX=11xxh) that LAN Manager's programs and WFWNET.DRV use
 * (ARCHITECTURE.md 12.29).
 */
#include "vr.h"

static char user_name[2][21] = { 1 }, user_password[2][17] = { 1 };  /* two may be logged on */
char user_domain[17] = { 1 };           /* INT 2Fh AX=118Eh's */
static char user_other[17] = { 1 };     /* 118Ch's */

static vu8 others[2][88] = { 1 };       /* other services (services()) */

void net_start(void)
{
    zero(user_name, sizeof user_name);
    zero(user_password, sizeof user_password);
    zero(user_domain, sizeof user_domain);
    zero(user_other, sizeof user_other);
    zero(others, sizeof others);
}

/** @brief Who is logged on. @param user 0 or 1 @param name (21)
 * @param password (17) @return 0: nobody */
int net_user(vu32 user, char *name, char *password)
{
    if (user > 1 || !user_name[user][0])
        return 0;
    copys(name, user_name[user], 21);
    copys(password, user_password[user], 17);
    return 1;
}

/** @brief INT 2Fh AX=1181h: a user logs on; his name and password at DS:DX.
 * Servers are told when they are asked something next. */
static vu32 logon(const char *s, vu32 user)
{
    vu32 n, l;
    if (!s || user > 1)
        return E_PARAM;
    n = len(s);
    if (user) {                         /* (the second gets no messages) */
        copys(user_name[1], s, sizeof user_name[1]);
        zero(user_password[1], sizeof user_password[1]);
        if (n)
            copys(user_password[1], s + n + 1, sizeof user_password[1]);
        vc_new_user(1);
        return 0;
    }
    for (l = 0; l < NLANA; l++)
        nb_drop_name(l, NAME_USER);
    zero(user_password[0], sizeof user_password[0]);
    copys(user_name[0], s, sizeof user_name[0]);
    if (n)
        copys(user_password[0], s + n + 1, sizeof user_password[0]);
    vc_new_user(0);
    if (n && !same(user_name[0], set.computer))    /* (his messages; the computer has its own) */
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

/* ---- 5F3Fh: a remote function by descriptors (the Remote Administration
   Protocol: a string of letters says what each parameter, and each field of
   a structure, is) ---- */

#define RAP_PARMS 0x168                 /* the most the parameters may take */

/** @brief The next letter of a descriptor. @param d moved past it
 * @param n receives the number after it, 1 without one @return 0 at the end */
static int rap_letter(const char **d, vu32 *n)
{
    int ch = **d;
    if (!ch)
        return 0;
    ++*d;
    for (*n = 0; **d >= '0' && **d <= '9'; ++*d)
        *n = *n * 10 + (**d - '0') & 0xFFFF;
    if (!*n)
        *n = 1;
    return ch;
}

/** @brief How long a field is in a structure, 0 for a letter not known. */
static vu32 rap_field(int ch, vu32 n)
{
    return ch == 'B' ? n : ch == 'W' ? 2 * n : ch == 'D' ? 4 * n : ch == 'N' ? 2 :
           ch == 'z' || ch == 'l' || ch == 'b' || ch == 'O' ? 4 : 0;
}

/**
 * @brief One structure of an answer: the texts' offsets in it made far
 *        addresses.
 * @param b    the buffer
 * @param have the bytes in it
 * @param at   where the structure starts, moved past it
 * @param d    its descriptor
 * @param conv what the server's offsets are too large by
 * @param base the buffer's far address
 * @param naux receives N's value, how many auxiliary structures follow
 * @return FALSE when the structure is not all there
 */
static int rap_fix(vu8 *b, vu32 have, vu32 *at, const char *d, vu32 conv, vu32 base, vu32 *naux)
{
    vu32 n, sz, v;
    int ch;
    while ((ch = rap_letter(&d, &n)) != 0) {
        sz = rap_field(ch, n);
        if (!sz || *at + sz > have)
            return 0;
        if (ch == 'N')
            *naux = r16(b + *at);
        else if (ch == 'z' || ch == 'l' || ch == 'b') {
            v = r32(b + *at);
            if (v) {
                v = (v & 0xFFFF) - conv & 0xFFFF;
                w32(b + *at, v < have ? base & 0xFFFF0000 | base + v & 0xFFFF : 0);
            }
        }
        *at += sz;
    }
    return 1;
}

/**
 * @brief A structure to send: as it is, its texts after all of them.
 * @param c    the program's registers
 * @param out  where to, NULL to count only
 * @param n    the structure's bytes
 * @param d    its descriptor
 * @param room what out has
 * @return the bytes with the texts, 0 when an address is bad or it does not fit
 */
static vu32 rap_pack(struct client_regs *c, vu8 *out, const vu8 *in, vu32 n, const char *d, vu32 room)
{
    vu32 at = 0, end = n, k, sz, l;
    const char *t;
    int ch;
    if (n > room)
        return 0;
    if (out)
        copy(out, in, n);
    while ((ch = rap_letter(&d, &k)) != 0 && (sz = rap_field(ch, k)) != 0 && at + sz <= n) {
        if (ch == 'z' && r32(in + at)) {
            if (!(t = (const char *)far_lin(c, r32(in + at))))
                return 0;
            l = len(t) + 1;
            if (end + l > room)
                return 0;
            if (out) {
                copy(out + end, t, l);
                w32(out + at, end);
            }
            end += l;
        }
        at += sz;
    }
    return end;
}

/**
 * @brief 5F3Fh: remote function CX. DS:BX the server's name's address; below
 *        it the parameters, as a Pascal call pushes them; ES:SI what they
 *        are, ES:DI what the data is, ES:DX what its auxiliary structures.
 * @return DOS's or the function's error
 */
static vu32 remote_function(struct ioreq *p, struct client_regs *c)
{
    static const char pipe[] = "\\PIPE\\LANMAN";
    vu8 *args = client(c, 0x3C10), *at, *out, *a, *send = 0, ans[64];
    const char *pd = (const char *)client(c, 0x3804), *dd = (const char *)client(c, 0x3800);
    const char *ad = (const char *)client(c, 0x3814), *d, *s, *z;
    char server[17];
    vu32 n, i, e, np, conv, status, v, base = 0, ndata = 0, room = 0, back = 4, count = 1, unknown = 0, aux = 0, sent;
    struct trans t;
    struct res *res;
    int ch;
    if (!args || !pd || !dd)
        return E_PARAM;
    s = (const char *)far_lin(c, r32(args));
    if (!s || s[0] != '\\' || s[1] != '\\')
        return E_NOSERVER;
    for (n = 0, s += 2; s[n] && s[n] != '\\'; n++) {
        if (n == 15)
            return E_NOSERVER;
        server[n] = up(s[n]);
    }
    server[n] = 0;
    if (!n)
        return E_NOSERVER;
    if (len(pd) + len(dd) + 4 > RAP_PARMS)
        return 0x85C;
    out = (vu8 *)_HeapAllocate(RAP_PARMS, 0);
    if (!out)
        return E_NOMEM;
    zero(&t, sizeof t);
    w16(out, c->ecx);
    np = 2;
    copy(out + np, pd, len(pd) + 1), np += len(pd) + 1;
    copy(out + np, dd, len(dd) + 1), np += len(dd) + 1;
    e = 0;
    for (d = pd, at = args; !e && (ch = rap_letter(&d, &n)) != 0; ) {
        switch (ch) {
        case 'W': case 'P': case 'L': case 'T':
            at -= 2;
            v = r16(at);
            if (ch == 'T') {            /* (the data's length: not sent as a parameter) */
                ndata = v;
                break;
            }
            if (np + 2 > RAP_PARMS) { e = 0x85C; break; }
            w16(out + np, v), np += 2;
            if (ch == 'L') room = v;
            break;
        case 'D':
            at -= 4;
            if (np + 4 > RAP_PARMS) { e = 0x85C; break; }
            w32(out + np, r32(at)), np += 4;
            break;
        case 'z':
            at -= 4;
            z = (const char *)far_lin(c, r32(at));
            i = z ? len(z) + 1 : 1;
            if (np + i > RAP_PARMS) { e = 0x85C; break; }
            copy(out + np, z ? z : "", i), np += i;
            break;
        case 'b':                       /* n bytes sent as they are */
            at -= 4;
            a = far_lin(c, r32(at));
            if (!a) { e = E_PARAM; break; }
            if (np + n > RAP_PARMS) { e = 0x85C; break; }
            copy(out + np, a, n), np += n;
            break;
        case 'r': at -= 4; base = r32(at); break;
        case 's': at -= 4; send = far_lin(c, r32(at)); break;
        case 'e': at -= 4; back += 2; count = 0; break;
        case 'h': at -= 4; back += 2; break;
        case 'i': at -= 4; back += 4; break;
        case 'g': at -= 4; back += n; break;
        case 'O': at -= 4; break;
        default: unknown = 1; break;    /* (sent all the same, as Microsoft's) */
        }
    }
    for (d = dd; (ch = rap_letter(&d, &n)) != 0; )
        aux |= ch == 'N';
    if (!e && aux) {
        i = ad ? len(ad) + 1 : 1;
        if (np + i > RAP_PARMS) e = 0x85C;
        else copy(out + np, ad ? ad : "", i), np += i;
    }
    if (!e && back > sizeof ans)
        e = 0x85C;
    a = 0;
    if (!e && send && ndata) {
        sent = rap_pack(c, 0, send, ndata, dd, 0xFFFF);
        if (!sent)
            e = E_PARAM;
        else if (!(a = (vu8 *)_HeapAllocate(sent, 0)))
            e = E_NOMEM;
        else {
            t.nd = rap_pack(c, a, send, ndata, dd, sent);
            t.data = a;
        }
    }
    if (!e) {
        t.cmd = 0x25;
        t.name = pipe;
        t.par = out;
        t.np = np;
        t.rp = ans;
        t.maxp = back;
        t.rd = base ? far_lin(c, base) : 0;
        t.maxd = t.rd ? room : 0;
        t.timeout = 5000;
        res = ipc_get(server, 0, &e);
        if (!res)
            e = e == E_NOSHARE ? 0x85D : e;
        else {
            e = transact(res, p, &t);
            res->pins--;
        }
    }
    _HeapFree((vu32)out, 0);
    if (a)
        _HeapFree((vu32)a, 0);
    if (e)
        return e;
    if (t.maxp < 4)
        return E_PARAM;
    status = r16(ans);
    conv = r16(ans + 2);
    /* the answers, in the parameters' order */
    for (d = pd, at = args, i = 4; (ch = rap_letter(&d, &n)) != 0; ) {
        v = ch == 'e' || ch == 'h' ? 2 : ch == 'i' ? 4 : ch == 'g' ? n : 0;
        at -= ch == 'W' || ch == 'P' || ch == 'L' || ch == 'T' ? 2 : v || ch == 'D' || ch == 'z' || ch == 'b' ||
              ch == 'r' || ch == 's' || ch == 'O' ? 4 : 0;
        if (!v || i + v > t.maxp)
            continue;                   /* (no more came: a refusal has only the status) */
        if ((a = far_lin(c, r32(at))) != 0)
            copy(a, ans + i, v);
        if (ch == 'e')
            count = r16(ans + i);
        i += v;
    }
    if (t.rd && t.maxd && (!status || status == 0xEA))
        for (i = 0; count; count--) {
            n = 0;
            if (!rap_fix(t.rd, t.maxd, &i, dd, conv, base, &n))
                break;
            while (n && ad && *ad && rap_fix(t.rd, t.maxd, &i, ad, conv, base, &v))
                n--;
        }
    return unknown ? 0x85C : status;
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

/** @brief The same name, capitals told apart. */
static int is(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

/** @brief The services programs know of: our own, and two more that INT 2Fh
 * AX=1182h brings (DS:BX a record as NetServiceGetInfo's level 2; one whose
 * status, in the byte at +10h, has none of its two lowest bits is no service). */
static vu32 service_set(struct client_regs *c)
{
    vu8 *b = client(c, 0x3C10);
    int i, free = -1;
    if ((c->edx & 0xFF) > 1)
        return 0x88F;
    if (!b)
        return E_PARAM;
    for (i = 1; i >= 0; i--) {
        if (!(others[i][16] & 3))
            free = i;
        else if ((c->edx & 0xFF) && is((char *)others[i], (char *)b)) {
            copy(others[i], b, 88);
            return 0;
        }
    }
    if (c->edx & 0xFF)
        return 0x888;                   /* there is none of that name */
    if (free < 0)
        return 0x885;
    copy(others[free], b, 88);
    others[free][15] = 0;
    return 0;
}

/** @brief The redirector's own service's record (service_info_2). @param own 88 bytes */
static void own_service(vu8 *own)
{
    zero(own, 88);
    copys((char *)own, "WORKSTATION", 16);
    w16(own + 16, 3);
    copys((char *)own + 24, "New Redirector", 64);
}

/** @brief 5F42h, NetServiceControl: DL what to do, only 0 (tell its state) is
 * known; DS:BX a packet: +0 the service's name, +4 the buffer's size, +6 the
 * buffer, which gets all 88 bytes of its record. */
static vu32 service_control(struct client_regs *c)
{
    vu8 *d = client(c, 0x3C10), *b, own[88];
    const vu8 *found = 0;
    const char *name;
    int i;
    if (c->edx & 0xFF)
        return 0x88F;                   /* (before anything else is looked at) */
    if (!d)
        return E_PARAM;
    if (r16(d + 4) < 88)
        return 0x84B;
    name = (const char *)far_lin(c, r32(d));
    b = far_lin(c, r32(d + 6));
    own_service(own);
    if (name && is((char *)own, name))
        found = own;
    for (i = 0; i < 2 && name; i++)
        if ((others[i][16] & 3) && is((char *)others[i], name))
            found = others[i];
    if (!found)
        return 0x888;
    if (!b)
        return E_PARAM;
    copy(b, found, 88);
    return 0;
}

/** @brief 5F41h: NetServiceEnum. */
static vu32 services(struct client_regs *c)
{
    vu32 level = c->ebx & 0xFFFF, size = c->ecx & 0xFFFF, n, all = 1, i, n_out;
    vu8 *b = client(c, 0x3800);
    vu8 own[88];
    if (level > 2)
        return 0x7C;
    n = level == 0 ? 16 : level == 1 ? 24 : 88;
    if (!b)
        return E_PARAM;
    own_service(own);
    for (i = 0; i < 2; i++)
        all += (others[i][16] & 3) != 0;
    set_w(&c->ecx, all);                /* how many there are; DX: how many came (no error) */
    n_out = 0;
    if (size >= n)
        copy(b, own, n), n_out = 1;
    for (i = 0; i < 2 && n_out; i++)
        if ((others[i][16] & 3) && (n_out + 1) * n <= size)
            copy(b + n * n_out++, others[i], n);
    set_w(&c->edx, n_out);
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
    case 0x5F3F: e = remote_function(p, c); break;
    case 0x5F40: {                      /* NetMessageBufferSend: DS:DX +0 to whom, +4 the text, +8 its length */
        vu8 *d = p->data, *to = d ? far_lin(c, r32(d)) : 0, *text = d ? far_lin(c, r32(d + 4)) : 0;
        e = to && text ? message_send((char *)to, text, r16(d + 8)) : E_PARAM;
        break;
    }
    case 0x5F41: e = services(c); break;
    case 0x5F42: e = service_control(c); break;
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
    case 0x5F88: e = list_of(p, p->data); break;
    case 0x1182: e = service_set(c); break;
    case 0x1181:
        e = logon((const char *)p->data, user_of(p));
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
            copys(b, ax == 0x1180 ? user_name[0] : ax == 0x118B ? user_other : user_domain, c->ecx & 0xFFFF);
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
