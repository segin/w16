/**
 * @file net.c
 * @brief IFSMGR.386: the file systems that have registered, their volumes,
 * network drives and printers and the calls that make, list and end them
 * (INT 21h AH=5Eh, 5Fh; ARCHITECTURE.md 12.52).
 */
#include "ifs.h"

struct local drives[NDRIVE] = { 0 }, printers[NLPT] = { 0 };
vu8 setup[NLPT][65] = { 0 };
static vu32 modes[NLPT] = { 0 };        /* INT 21h AX=5E04h's */
vu32 nproviders = 0;
static fsproc nets[8] = { 0 }, locals[11] = { 0 };
static vu32 nlocals = 0;
static struct vol *vols = 0;
#define FIRST_NET 0x0A
#define IDLE 60000                      /* ms a volume stays for a search that may go on */

/* ---- providers ---- */

/** @brief Service 1: a local file system (32-bit file access). They get
 * their numbers as Microsoft's gives them; nothing is asked of them.
 * @return the number, or -1 */
vu32 __cdecl svc_register_local(fsproc f, vu32 version, vu32 first)
{
    vu32 n = nlocals + 1;
    if (version != 0x16)
        return ERR_PROVIDER;
    if (first == 1) {
        if (locals[0])
            return ERR_PROVIDER;
        locals[0] = f;
        return 0;
    }
    if (n > 10)
        return ERR_PROVIDER;
    locals[n] = f;
    return ++nlocals;
}

/** @brief Service 2: a network's. @return its number, 0Ah on, or -1 */
vu32 __cdecl svc_register_net(fsproc f, vu32 version)
{
    if (version != 0x16 || nproviders == sizeof nets / sizeof nets[0])
        return ERR_PROVIDER;
    nets[nproviders] = f;
    return FIRST_NET + nproviders++;
}

/** @brief Service 26h: a network function (INT 21h AX=5Fxxh, INT 2Fh
 * AX=11xxh). A redirector hooks it; what comes here nobody knows. */
vu32 __cdecl svc_netfunction(ioreq *p, struct client_regs *c, vu32 provider)
{
    (void)c;
    (void)provider;
    p->error = E_FUNC;
    return 0;
}

/* ---- volumes ---- */

/**
 * @brief A volume is asked for: k->r.path its name, what follows the
 * share's comes back there.
 * @param type VT_* @param options 2 a drive or device, 1 a name with a server's
 * @param provider which, or ANY_PROVIDER
 * @return it, pinned (vol_put), or 0 with the error in k->r.error
 */
struct vol *vol_mount(struct call *k, vu32 type, vu32 options, vu32 provider)
{
    ioreq *p = &k->r;
    struct vol *v = (struct vol *)mem(sizeof *v), *o;
    char *path = p->path;
    vu32 i, e = E_NOSERVER;
    if (!v) {
        p->error = E_NOMEM;
        return 0;
    }
    v->pins = 1;
    for (i = 0; i < nproviders; i++) {
        if (provider != ANY_PROVIDER && provider != FIRST_NET + i)
            continue;
        p->flags = (vu8)type;
        p->options = (vu16)options;
        p->error = 0;
        p->path = path;
        p->rh = 0;
        p->fh = (vu32)v;
        p->provider = FIRST_NET + i;
        e = ask_fs(p, nets[i]);
        if (!e)
            break;
    }
    if (e) {
        memfree(v);
        p->error = (vu16)e;
        p->path = path;
        return 0;
    }
    if ((struct vol *)p->fh != v) {     /* one we have already */
        for (o = vols; o && o != (struct vol *)p->fh; o = o->next) ;
        if (o) {
            memfree(v);
            v = o;
            v->pins++;
            p->vol = (vu32)v;
            return v;
        }
    }
    v->rh = p->rh;
    v->f = (struct volprocs *)p->aux1;
    v->provider = p->provider;
    v->type = p->flags;
    v->next = vols;
    vols = v;
    p->vol = (vu32)v;
    return v;
}

static void unlink(struct vol *v)
{
    struct vol **pp;
    for (pp = &vols; *pp && *pp != v; pp = &(*pp)->next) ;
    if (*pp)
        *pp = v->next;
}

/** @brief The provider is told that we are done with a volume. */
static void disconnect(struct vol *v)
{
    struct call *k;
    vu32 e;
    if (v->dead)
        return;
    k = call_new();
    v->dead = 1;
    unlink(v);
    searches_end(v);
    if (k) {
        k->vm = cur_vm();
        fill_request(k);
        k->r.path = 0;
        k->r.rh = v->rh;
        k->r.vol = (vu32)v;
        k->r.provider = v->provider;
        /* (Microsoft's asks what it is first, and its VREDIR refuses otherwise) */
        ask_fs(&k->r, v->f->query);
        k->r.error = 0;
        k->r.fh = (vu32)v;
        e = ask_fs(&k->r, v->f->disconnect);
        if (debug) {
            dbg("IFS disconnected "); dbgx((vu32)v); dbgx(e); dbg("\r\n");
        }
        call_free(k);
    }
    memfree(v);
}

/** @brief Does nobody need v any more? (Microsoft's disconnects a volume right
 * after its last use, too.) */
static int unused(struct vol *v)
{
    return !v->drives && !v->files && !v->pins && !v->named && !v->dead && search_age(v) > IDLE;
}

void vol_put(struct vol *v)
{
    v->pins--;
    if (unused(v))
        disconnect(v);
}

/** @brief Twice a second: volumes that were left for a search. */
void vol_poll(void)
{
    struct vol *v;
again:
    for (v = vols; v; v = v->next)
        if (unused(v)) {
            disconnect(v);
            goto again;
        }
}

/** @brief A drive or printer lets go of its volume; its files are closed.
 * @param by a drive, or D_LPT + a printer */
static void let_go(struct local *l, vu32 by)
{
    struct vol *v = l->vol;
    struct file *f;
    if (!v)
        return;
again:
    for (f = files; f; f = f->next)
        if (f->vol == v && f->drive == by && !f->dead) {
            file_drop(f);
            goto again;
        }
    l->vol = 0;
    l->word = 0;
    if (!--v->drives)
        searches_end(v);
    if (unused(v))
        disconnect(v);
}

/* ---- drives in DOS's table, in each VM's copy of it ---- */

static void cds_set(vu32 vm, vu32 drive, int on)
{
    vu8 *d = cds_of(vm, drive);
    if (!d)
        return;
    if (on) {
        zero(d, CDS_MARK);
        d[0] = (vu8)('A' + drive);
        d[1] = ':';
        d[2] = '\\';
        R16(d + CDS_END) = 2;
        R32(d + CDS_ID) = (vu32)drives[drive].vol;
        if (dos.cdslen > CDS_MARK)
            R32(d + CDS_MARK) = dos.mark;
        R16(d + CDS_FLAGS) = CDSF_NET | CDSF_USED;
    } else if (R16(d + CDS_FLAGS) & CDSF_NET) {
        R16(d + CDS_FLAGS) = 0;
        R32(d + CDS_ID) = R16(d + CDS_USER) = 0;
        d[3] = 0;
    }
}

static void all_vms(vu32 drive, int on)
{
    struct vregs r;
    vu32 vm = sys_vm;
    do {
        cds_set(vm, drive, on);
        r.eflags = 0;
        r.ebx = vm;
        vmm_next_vm(&r);
        vm = r.ebx;
    } while (vm != sys_vm);
}
void net_new_vm(vu32 vm)
{
    vu32 i;
    for (i = 0; i < NDRIVE; i++) {
        vu8 *d = cds_of(vm, i);
        if (!d)
            break;
        if (drives[i].vol ? !(R16(d + CDS_FLAGS) & CDSF_NET) : (R16(d + CDS_FLAGS) & CDSF_NET) && R32(d + CDS_ID))
            cds_set(vm, i, drives[i].vol != 0);
    }
}

/* ---- connections ---- */

/** @brief A program's text, in capitals. @return its length */
static vu32 text(char *d, const char *s, vu32 size)
{
    vu32 i;
    for (i = 0; i < size - 1 && s[i]; i++) {
        vu8 c = upcase_table[(vu8)s[i]];
        d[i] = c > 1 ? c : s[i];
    }
    d[i] = 0;
    return i;
}

/** @brief The n-th network drive or printer. @param which where its number goes: a
 * drive, or D_LPT + a printer @return 0: there are not so many */
static struct local *nth(vu32 n, vu32 *which)
{
    vu32 i;
    for (i = 0; i < NDRIVE; i++)
        if (drives[i].vol && !n--) {
            *which = i;
            return &drives[i];
        }
    for (i = 0; i < NLPT; i++)
        if (printers[i].vol && !n--) {
            *which = D_LPT + i;
            return &printers[i];
        }
    return 0;
}
static void local_name(vu32 which, char *d)
{
    if (which < D_LPT) {
        d[0] = (char)('A' + which);
        d[1] = ':';
        d[2] = 0;
    } else {
        copy(d, "LPT1", 5);
        d[3] = (char)('1' + which - D_LPT);
    }
}

/** @brief A volume's name, and what is known of it. */
static vu32 query(struct call *k, struct vol *v, char *name)
{
    ioreq *p = &k->r;
    p->rh = v->rh;
    p->vol = (vu32)v;
    p->flags = v->type;
    p->options = 1;
    p->path = name;
    p->error = 0;
    name[0] = 0;
    return ask_fs(p, v->f->query);
}

/** @brief Makes a network drive or printer, or a connection without one.
 * @param type 3 a printer, 4 a drive @param local its name, "" none
 * @param remote \\SERVER\SHARE @param pw its password @return DOS's error */
static vu32 connect(struct call *k, vu32 type, const char *local, char *remote, char *pw, vu32 word)
{
    struct local *l = 0;
    struct vol *v;
    vu32 which = 0, asked = VT_ANY;
    int i;
    if (local[0]) {
        if (type == 4 && local[0] >= 'A' && local[0] <= 'Z' && (local[1] == ':' || !local[1])) {
            vu8 *d;
            which = local[0] - 'A';
            l = &drives[which];
            d = cds_of(k->vm, which);
            if (!d)
                return E_DRIVE;
            /* (Microsoft's puts a network drive over a disk of the machine,
             * whose files are then out of reach: not here) */
            if (l->vol || R16(d + CDS_FLAGS) & (CDSF_USED | CDSF_NET))
                return E_ASSIGNED;
            asked = VT_DISK;
        } else if (type == 3 && (i = name_lpt(local)) >= 0) {
            which = D_LPT + i;
            l = &printers[i];
            if (l->vol)
                return E_ASSIGNED;
            asked = VT_PRINT;
        } else
            return type == 3 || type == 4 ? E_DRIVE : E_FUNC;
    }
    k->r.path = remote;
    k->r.aux2 = (vu32)pw;
    v = vol_mount(k, asked, 2, ANY_PROVIDER);
    if (!v)
        return k->r.error;
    if (l) {
        if (l->vol) {                   /* (somebody else, meanwhile) */
            vol_put(v);
            return E_ASSIGNED;
        }
        v->drives++;
        l->vol = v;
        l->word = (vu16)word;
        if (which < D_LPT)
            all_vms(which, 1);
        else
            setup[which - D_LPT][0] = 0;
    } else
        v->named = 1;
    vol_put(v);
    return 0;
}

/** @brief Ends one. @return DOS's error */
static vu32 cancel(struct call *k, char *name)
{
    struct vol *v;
    int i;
    if (name[0] == '\\' && name[1] == '\\') {
        for (v = vols; v; v = v->next)
            if (v->named && !v->dead) {
                v->pins++;
                i = !query(k, v, k->b.text) && same(k->b.text, name);
                if (i)
                    v->named = 0;
                vol_put(v);
                if (i)
                    return 0;
            }
        return E_NOPATH;
    }
    if ((i = name_lpt(name)) >= 0) {
        if (!printers[i].vol)
            return E_NOPATH;
        print_end(i);
        let_go(&printers[i], D_LPT + i);
        return 0;
    }
    if (name[0] >= 'A' && name[0] <= 'Z' && name[1] == ':' && !name[2]) {
        i = name[0] - 'A';
        if (!drives[i].vol)
            return E_NOPATH;
        all_vms(i, 0);
        let_go(&drives[i], i);
        return 0;
    }
    return E_DRIVE;
}

/** @brief AX=5F46h: all of them, as LAN Manager's NetUseEnum gives them: BX the
 * level, ES:DI, CX the room; the names at its end. */
static int uses(struct call *k)
{
    struct client_regs *c = k->c;
    vu32 level = c->ebx & 0xFFFF, room = c->ecx & 0xFFFF, size = level ? 26 : 14, at = 0, end = room;
    vu32 i, all = 0, given = 0, e = 0, which, n, base = (c->edi & 0xFFFF) | (vu32)c->es << 16;
    vu8 *d = (vu8 *)pointer(k, c->es, c->edi);
    struct local *l;
    if (level > 1)
        return fail(k, E_LEVEL);
    for (i = 0; (l = nth(i, &which)) != 0; i++) {
        struct vol *v = l->vol;
        char *name = k->a.text;
        all++;
        if (e)
            continue;
        v->pins++;
        query(k, v, name);
        vol_put(v);
        n = len(name) + 1;
        if (at + size > end) {
            e = E_MOREDATA;
            continue;
        }
        zero(d + at, size);
        local_name(which, (char *)d + at);
        given++;
        if (at + size + n + (level ? 1 : 0) > end) {
            e = E_MOREDATA;
            continue;
        }
        end -= n;
        copy(d + end, name, n);
        R32(d + at + 10) = base + end;
        if (level) {
            d[--end] = 0;
            R32(d + at + 14) = base + end;
            R16(d + at + 18) = (vu16)(k->r.options ? 2 : 0);    /* the session is lost */
            R16(d + at + 20) = (vu16)(which >= D_LPT);
            R16(d + at + 22) = (vu16)v->files;
            R16(d + at + 24) = (vu16)v->drives;
        }
        at += size;
    }
    R16(&c->ecx) = (vu16)given;
    R16(&c->edx) = (vu16)all;
    return e ? fail(k, e) : good(k);
}

/** @brief All network drives and printers (of a provider) are ended. */
static void drop_all(vu32 provider)
{
    vu32 i;
    for (i = 0; i < NLPT; i++)
        if (printers[i].vol && (provider == ANY_PROVIDER || printers[i].vol->provider == provider)) {
            print_end(i);
            let_go(&printers[i], D_LPT + i);
        }
    for (i = 0; i < NDRIVE; i++)
        if (drives[i].vol && (provider == ANY_PROVIDER || drives[i].vol->provider == provider)) {
            all_vms(i, 0);
            let_go(&drives[i], i);
        }
}

/** @brief INT 21h AH=5Fh (AL), also as INT 2Fh AX=111Eh hands it over.
 * @return 0: DOS's own */
int net_call(struct call *k, vu32 al)
{
    struct client_regs *c = k->c;
    struct local *l;
    char *s = pointer(k, c->ds, c->esi), *d = pointer(k, c->es, c->edi), *pw;
    vu32 which, e, n;
    switch (al) {
    case 7: case 8:                     /* a drive of DOS's put away */
        return 0;
    case 2: case 5:
        l = nth(c->ebx & 0xFFFF, &which);
        if (!l)
            return fail(k, E_NOMORE);
        l->vol->pins++;
        e = query(k, l->vol, k->a.text);
        n = l->vol->type;
        R16(&c->ecx) = l->word;
        vol_put(l->vol);
        if (e)
            return fail(k, e);
        local_name(which, s);
        copy(d, k->a.text, len(k->a.text) + 1);
        R16(&c->ebx) = (vu16)((k->r.options ? 0x100 : 0) | (which < D_LPT ? 4 : 3));
        if (al == 5) {
            R16(&c->eax) = (vu16)k->r.tid;
            R16(&c->edx) = (vu16)k->r.size;
            R16(&c->ebp) = (vu16)k->r.valid;
        }
        return good(k);
    case 3:
        text(k->b.text, s, 16);
        n = text(k->a.text, d, 128);
        pw = k->a.text + n + 1;
        text(pw, d + len(d) + 1, 64);
        e = connect(k, c->ebx & 0xFF, k->b.text, k->a.text, pw, c->ecx & 0xFFFF);
        zero(pw, 64);
        e &= 0xFF;                      /* (as Microsoft's, whatever that makes of longer ones: 2106 is 58) */
        return e ? fail(k, e) : good(k);
    case 4:
        text(k->a.text, s, 128);
        e = cancel(k, k->a.text);
        return e ? fail(k, e) : good(k);
    case 0x46:
        return uses(k);
    case 0x55: {                        /* all of them ended (a user logs on or off): BX 2 and more, open files or not */
        struct file *f;
        if ((c->ebx & 0xFFFF) < 2)
            for (f = files; f; f = f->next)
                if (!f->dead)
                    return fail(k, E_OPENFILES);
        drop_all(ANY_PROVIDER);
        return good(k);
    }
    case 0x47: {                        /* NetUseAdd, ES:DI: +0 the drive, +10 the share, +14 the password, +20 its kind */
        vu32 at;
        if ((c->ebx & 0xFFFF) != 1)
            return fail(k, E_LEVEL);
        if ((c->ecx & 0xFFFF) < 26)
            return fail(k, 2123);
        text(k->b.text, d, 9);
        at = R32(d + 10);
        n = text(k->a.text, pointer(k, at >> 16, at), 128);
        pw = k->a.text + n + 1;
        at = R32(d + 14);
        pw[0] = 0;
        if (at)
            text(pw, pointer(k, at >> 16, at), 64);
        e = connect(k, R16(d + 20) == 1 ? 3 : 4, k->b.text, k->a.text, pw, 0);
        zero(pw, 64);
        return e ? fail(k, e) : good(k);
    }
    case 0x48:                          /* NetUseDel, ES:DI the name */
        text(k->a.text, d, 128);
        e = cancel(k, k->a.text);
        if (e == E_NOPATH && k->a.text[0])
            e = E_NOUSE;
        return e ? fail(k, e) : good(k);
    case 0x49:
        return fail(k, E_NOUSE);
    }
    if ((al >= 0x32 && al <= 0x38) || al == 0x3B || al == 0x3C)         /* named pipes */
        return file_call(k, 0x5F00 | al);
    if (al >= 0x4D && al <= 0x52)
        return mail_call(k, al);
    net_other(k, al);
    return 1;
}

/** @brief A network function for the redirectors: INT 21h AX=5Fxxh, INT 2Fh
 * AX=11xxh; the client's registers are theirs to change. */
void net_other(struct call *k, vu32 al)
{
    struct client_regs *c = k->c;
    ioreq *p = &k->r;
    p->flags = (vu8)al;
    p->len = c->ecx & 0xFFFF;
    p->path = k->a.text;
    p->aux1 = (vu32)k->b.text;
    p->data = (c->ds & 0xFFFF) ? (vu8 *)pointer(k, c->ds, c->edx) : 0;
    p->error = 0;
    ifs_netfunction(p, c, ANY_PROVIDER);
    if (p->error)
        fail(k, p->error);
    else
        good(k);
}

/** @brief INT 21h AH=5Eh: 2, 3 a printer's setup string, set and read; 4, 5 its
 * mode. BX is its place in AX=5F02h's list. */
int net_machine(struct call *k, vu32 al)
{
    struct client_regs *c = k->c;
    vu32 which, n;
    vu8 *s;
    if (al < 2 || al > 5)
        return 0;
    if (!nth(c->ebx & 0xFFFF, &which) || which < D_LPT)
        return fail(k, E_PARAM);
    which -= D_LPT;
    s = setup[which];
    switch (al) {
    case 2:
        n = c->ecx & 0xFFFF;
        if (n > 64)
            return fail(k, E_PARAM);
        copy(s + 1, pointer(k, c->ds, c->esi), n);
        s[0] = (vu8)n;
        break;
    case 3:
        copy(pointer(k, c->es, c->edi), s + 1, s[0]);
        R16(&c->ecx) = s[0];
        break;
    case 4:
        modes[which] = c->edx & 0xFFFF;
        break;
    case 5:
        R16(&c->edx) = (vu16)modes[which];
        break;
    }
    return good(k);
}

/* ---- services about volumes ---- */

/** @brief Service 8: a redirector makes a volume known by itself: the request
 * block as for its mount procedure. */
vu32 __cdecl svc_connect(ioreq *p, vu32 options, vu32 type)
{
    struct vol *v = vol_mount((struct call *)p, type & 0xFF, options & 0xFFFF, ANY_PROVIDER);
    if (!v)
        return p->error;
    vol_put(v);
    return 0;
}
/** @brief Service 9: the volume of a request is not used any more. */
vu32 __cdecl svc_unmount(ioreq *p)
{
    struct vol *v;
    for (v = vols; v && v != (struct vol *)p->vol; v = v->next) ;
    p->vol = 0;
    if (v && unused(v))
        disconnect(v);
    return 0;
}
/** @brief Service 2Ch. */
vu32 __cdecl svc_mount(ioreq *p, vu32 provider)
{
    struct vol *v = vol_mount((struct call *)p, p->flags, p->options, provider);
    if (v)
        vol_put(v);
    return p->error;
}
/** @brief Service 2Dh: ends the network drive of p's volume. */
vu32 __cdecl svc_drop_drive(ioreq *p)
{
    vu32 i;
    for (i = 0; i < NDRIVE; i++)
        if (drives[i].vol && drives[i].vol == (struct vol *)p->vol) {
            all_vms(i, 0);
            let_go(&drives[i], i);
            p->error = 0;
            return 0;
        }
    return p->error = E_DRIVE;
}
/** @brief Service 2Eh, while Windows starts: a volume by its name. */
vu32 __cdecl svc_mount_name(const char *path, vu32 provider, vu32 type)
{
    struct call *k = call_new();
    struct vol *v;
    vu32 e;
    if (!k)
        return E_NOMEM;
    text(k->a.text, path, sizeof k->a.text);
    k->r.path = k->a.text;
    v = vol_mount(k, type, 2, provider);
    e = k->r.error;
    if (v) {
        v->named = 1;
        vol_put(v);
        e = 0;
    }
    call_free(k);
    return e;
}
/** @brief Service 2Fh: is p's path a directory? */
vu32 __cdecl svc_check_dir(ioreq *p)
{
    struct vol *v = (struct vol *)p->vol;
    vu8 f = p->flags;
    if (!v)
        return p->error = E_NOPATH;
    p->flags = 2;
    p->error = (vu16)ask_fs(p, v->f->dir);
    p->flags = f;
    return p->error;
}

/** @brief All drives, printers and volumes of a provider go. */
void net_end(vu32 provider)
{
    struct vol *v;
    drop_all(provider);
again:
    for (v = vols; v; v = v->next)
        if (!v->dead && (provider == ANY_PROVIDER || v->provider == provider)) {
            struct file *f;
            for (f = files; f; f = f->next)
                if (f->vol == v && !f->dead) {
                    file_drop(f);
                    goto again;
                }
            if (v->pins)                /* a call that waits in it: left alone */
                continue;
            disconnect(v);
            goto again;
        }
}
/** @brief Service 27h: the same by a request block. */
vu32 __cdecl svc_remove(ioreq *p)
{
    net_end(p->provider);
    p->error = 0;
    return 0;
}
/** @brief Service 30h: a provider leaves (4: at once). */
vu32 __cdecl svc_deregister(vu32 provider, vu32 what)
{
    (void)what;
    net_end(provider);
    return 0;
}
