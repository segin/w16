/**
 * @file file.c
 * @brief IFSMGR.386: files, directories and searches of the network's
 * volumes: DOS's calls made requests to a provider (ARCHITECTURE.md 12.52).
 */
#include "ifs.h"

struct file *files = 0;

/* ---- requests ---- */

/** @brief What every request says about the program that asks. */
void fill_request(struct call *k)
{
    ioreq *p = &k->r;
    p->user = 1;
    p->sfn = 0xFF;
    p->pid = sda_psp(k->vm) | CB_VMID(k->vm) << 16;
    p->path = k->a.text;
    p->aux1 = (vu32)k->b.text;
    p->ax = k->c ? k->c->eax & 0xFFFF : 0;
    p->vm = k->vm;
    p->client = (vu32)k->c;
    p->provider = ANY_PROVIDER;
}

/** @brief The volume a name is on. @return 0, with k->vol pinned and the
 * path on it at k->r.path, or DOS's error */
vu32 name_volume(struct call *k, struct name *n)
{
    ioreq *p = &k->r;
    struct vol *v;
    vu32 i;
    p->path = n->text;
    if (n->kind == N_UNC) {
        for (i = 2; n->text[i] && n->text[i] != '\\'; i++) ;
        p->len = n->own ? n->root : i - 2;
        k->vol = vol_mount(k, VT_ANY, 1, n->own ? n->own : ANY_PROVIDER);
        p->len = 0;
        if (!k->vol)
            return p->error;
    } else {
        v = n->kind == N_PRINTER ? printers[n->drive].vol : drives[n->drive].vol;
        if (!v)
            return E_NOPATH;
        v->pins++;
        k->vol = v;
    }
    v = k->vol;
    k->drive = n->kind == N_DRIVE ? n->drive : D_UNC;
    p->flags = 0;
    p->options = 0;
    p->rh = v->rh;
    p->fh = 0;
    p->vol = (vu32)v;
    p->provider = v->provider;
    p->aux1 = (vu32)k->b.text;
    p->error = 0;
    return 0;
}

/** @brief A procedure of the volume's, then the volume is let go. @return DOS's error */
vu32 name_op(struct call *k, fsproc f)
{
    vu32 e = ask_fs(&k->r, f);
    vol_put(k->vol);
    k->vol = 0;
    return e;
}

/** @brief A request about an open file. */
static void about(struct call *k, struct file *f)
{
    ioreq *p = &k->r;
    p->rh = f->vol->rh;
    p->fh = f->fh;
    p->sfn = f->sfn;
    p->vol = (vu32)f->vol;
    p->file = (vu32)f;
    p->provider = f->vol->provider;
    p->error = 0;
    f->pins++;
}

/* ---- open and close ---- */

/** @brief The last part of a path as DOS's table has it: eight and three. */
static void name11(vu8 *d, const char *s)
{
    const char *p = s;
    vu32 i;
    for (; *s; s++)
        if (*s == '\\')
            p = s + 1;
    for (i = 0; i < 11; i++)
        d[i] = ' ';
    for (i = 0; *p && *p != '.' && i < 8; p++)
        d[i++] = *p;
    while (*p && *p != '.')
        p++;
    if (*p)
        for (p++, i = 8; *p && i < 11; p++)
            d[i++] = *p;
}

/**
 * @brief Opens a file.
 * @param n its name @param mode how, as INT 21h AH=3Dh has it in AL
 * @param what 1 open it, 2 empty it, 10h make it @param attr a new one's
 * @param s DOS's entry for it, 0 none (its number at SF_SFN already)
 * @param out the file @param did 1 opened, 2 made, 3 replaced
 * @return DOS's error
 */
vu32 file_open(struct call *k, struct name *n, vu32 mode, vu32 what, vu32 attr, vu8 *s, struct file **out, vu32 *did)
{
    ioreq *p = &k->r;
    struct file *f;
    struct vol *v;
    vu32 e;
    if (n->wild)
        return E_NOFILE;
    if (n->isdir)
        return E_NOFILE;
    if (!(f = (struct file *)mem(sizeof *f)))
        return E_NOMEM;
    if ((e = name_volume(k, n)) != 0) {
        memfree(f);
        return e;
    }
    v = k->vol;
    zero(k->procs, sizeof k->procs);
    f->sfn = s ? R16(s + SF_SFN) : 0xFF;
    p->flags = (vu8)(v->local ? mode : mode & 0x7F);
    p->options = (vu16)what;
    p->len = attr;
    p->sfn = f->sfn;
    p->pos = p->aux2 = 0;
    p->file = (vu32)f;
    p->aux1 = (vu32)k->procs;
    e = ask_fs(p, v->f->open);
    if (!e && (!k->procs[0] || !k->procs[1] || !k->procs[2]))
        e = E_ACCESS;
    if (e) {
        memfree(f);
        vol_put(v);
        return e;
    }
    f->vol = v;
    f->fh = p->fh;
    f->read = (fsproc)k->procs[0];
    f->write = (fsproc)k->procs[1];
    f->f = (struct fileprocs *)k->procs[2];
    f->vm = k->vm;
    f->drive = (vu8)(n->kind == N_DRIVE ? n->drive : n->kind == N_PRINTER ? D_LPT + n->drive : D_UNC);
    f->sft = s;
    v->files++;
    f->next = files;
    files = f;
    *did = p->options & 3;
    if (s) {
        R16(s + SF_MODE) = R16(s + SF_MODE) & 0x8000 | (vu16)(v->local ? mode & 0xFF : mode & 0x7F);
        s[SF_ATTR] = (vu8)p->len;
        R16(s + SF_FLAGS) = (vu16)(SFF_NET | (v->type == VT_IPC ? 0 : SFF_CLEAN) | (mode & 0x80 ? 0x1000 : 0)
                                   | (n->kind == N_DRIVE ? n->drive : n->kind == N_PRINTER ? 0x3F : 0x3E));
        R16(s + SF_WHO) = R16(s + SF_WHO + 2) = 1;
        R16(s + SF_TIME) = (vu16)p->aux2;
        R16(s + SF_DATE) = (vu16)(p->aux2 >> 16);
        R32(s + SF_SIZE) = p->pos;
        R32(s + SF_POS) = 0;
        R32(s + SF_ID) = (vu32)f;
        name11(s + SF_NAME, n->text);
        if (dos.sftlen > SF_MARK)
            R32(s + SF_MARK) = dos.mark;
    }
    vol_put(v);
    *out = f;
    return 0;
}

static void unlink(struct file *f)
{
    struct file **pp;
    for (pp = &files; *pp && *pp != f; pp = &(*pp)->next) ;
    if (*pp)
        *pp = f->next;
}

/** @brief A handle of f is closed. @param last 1: it was the last; 2: the
 * last of a program's; 0 neither @return DOS's error; with the last one f is gone */
vu32 file_close(struct file *f, ioreq *from, int last)
{
    struct call *k;
    struct vol *v = f->vol;
    vu32 e = 0;
    if (f->dead) {
        if (last == 1 && !f->pins) {
            unlink(f);
            memfree(f);
        }
        return 0;
    }
    if (!(k = call_new()))
        return E_NOMEM;
    k->r.pid = from ? from->pid : 0;
    k->r.vm = f->vm ? f->vm : sys_vm;   /* (its own has gone: a provider uses it all the same) */
    if (last == 1) {                    /* (nobody finds it any more) */
        unlink(f);
        f->sft = 0;
    }
    about(k, f);
    k->r.flags = (vu8)(last == 1 ? 2 : last == 2 ? 1 : 0);
    e = ask_fs(&k->r, f->f->close);
    f->pins--;
    call_free(k);
    if (last == 1) {
        v->pins++;
        v->files--;
        memfree(f);
        vol_put(v);
    }
    return e;
}

/** @brief Closes f at its provider, whoever has it open: reads and writes fail
 * from now on; its handles can still be closed. */
void file_drop(struct file *f)
{
    struct call *k = call_new();
    struct vol *v = f->vol;
    if (f->dead)
        return;
    f->dead = 1;
    if (!k)
        return;
    k->r.vm = f->vm ? f->vm : sys_vm;   /* (its own has gone: a provider uses it all the same) */
    if (f->sft)
        k->r.pid = R16(f->sft + SF_PSP) | CB_VMID(f->vm) << 16;
    about(k, f);
    k->r.flags = 2;
    ask_fs(&k->r, f->f->close);
    f->pins--;
    call_free(k);
    v->files--;
    if (!f->sft && !f->pins) {
        unlink(f);
        memfree(f);
    }
}

/** @brief Files of VMs that are gone, closed in the System VM. */
static void __cdecl bury(struct event *e, ioreq *p)
{
    struct file *f;
    (void)e;
again:
    for (f = files; f; f = f->next)
        if (!f->vm && !f->pins) {
            struct vol *v = f->vol;
            v->pins++;
            file_drop(f);               /* (no entry of DOS's: f is freed) */
            vol_put(v);
            goto again;
        }
    svc_freereq(p);
}
static struct event burial = { 0, 0, 0, bury, 0, EV_REQUEST };

/**
 * @brief A VM ends without its programs having ended (mostly they have: see
 * ifs_nuke_vm): its files are closed at once, as by Microsoft's IFSMGR. What
 * cannot be closed now (a call waits in it; the VM is the current one, which
 * cannot wait any more) is left to an event.
 */
void files_of_vm(vu32 vm)
{
    struct file *f, *next;
    int any = 0;
again:
    if (cur_vm() != vm)
        for (f = files; f; f = f->next)
            if (f->vm == vm && !f->dead && !f->pins) {
                struct vol *v = f->vol;
                v->pins++;
                file_drop(f);           /* (its entry of DOS's, if any, keeps it until below) */
                vol_put(v);
                goto again;
            }
    for (f = files; f; f = next) {
        next = f->next;
        if (f->vm != vm)
            continue;
        if (f->sft)
            R16(f->sft + SF_REFS) = 0;
        f->sft = 0;
        f->vm = 0;
        if (f->dead && !f->pins) {
            unlink(f);
            memfree(f);
        } else
            any = 1;
    }
    if (any && !burial.handle)
        svc_queue(&burial);
}

/* ---- reading, writing ---- */

/** @brief Reads or writes at the file's place. @param s DOS's entry @param n
 * bytes; how many there were @return DOS's error */
vu32 file_rw(struct call *k, struct file *f, vu8 *s, int writing, vu8 *d, vu32 *n)
{
    ioreq *p = &k->r;
    vu32 e, want = *n;
    if (f->dead) {
        *n = 0;
        return E_ACCESS;
    }
    if (!want && !writing)
        return 0;
    about(k, f);
    p->flags = 0;
    p->options = writing && f->vol->through ? 4 : 0;
    p->len = want;
    p->data = d;
    p->pos = R32(s + SF_POS);
    e = ask_fs(p, writing ? f->write : f->read);
    f->pins--;
    *n = p->len > want ? want : p->len;
    if (e) {
        *n = 0;
        return e;
    }
    R32(s + SF_POS) += *n;
    if (R32(s + SF_POS) > f->end)
        f->end = R32(s + SF_POS);
    return 0;
}

/* ---- searches ----
 * The transfer area has the provider's own 21 bytes; IFSMGR's are the first (80h
 * and the drive, from 1; 9Fh a name with a server's) and 13h, 14h: which search
 * here, and a number that tells it from an earlier one in the same place. */

#define NSEARCH 128
static struct { struct vol *vol; vu32 used; vu8 tag, first; } searches[NSEARCH] = { 0 };

void searches_end(struct vol *v)
{
    vu32 i;
    for (i = 0; i < NSEARCH; i++)
        if (searches[i].vol == v)
            searches[i].vol = 0;
}
/** @brief When was a search on v last used? @return ms ago, or -1: there is none */
vu32 search_age(struct vol *v)
{
    vu32 i, t = ticks(), best = 0xFFFFFFFF;
    for (i = 0; i < NSEARCH; i++)
        if (searches[i].vol == v && t - searches[i].used < best)
            best = t - searches[i].used;
    return best;
}
/** @brief The search a transfer area belongs to. @return its place, or -1 */
static int search_of(const vu8 *d)
{
    vu32 i = d[0x13];
    if ((d[0] & 0xE0) != 0x80 || i >= NSEARCH || !searches[i].vol || searches[i].tag != d[0x14]
            || searches[i].first != d[0])
        return -1;
    return i;
}
int search_ours(vu32 vm, const vu8 *d)
{
    vu32 n = d[0] & 0x1F;
    (void)vm;
    if ((d[0] & 0xE0) != 0x80)
        return 0;
    return search_of(d) >= 0 || (n && n <= NDRIVE && drives[n - 1].vol);
}

/** @brief IFSMGR's own bytes of a transfer area. */
static void search_done(vu8 *d, vu32 i)
{
    d[0] = searches[i].first;
    d[0x13] = (vu8)i;
    d[0x14] = searches[i].tag;
    searches[i].used = ticks();
}

/** @brief The first match of a name. @param d the transfer area: 43 bytes */
vu32 search_first(struct call *k, struct name *n, vu32 attr, vu8 *d)
{
    ioreq *p = &k->r;
    struct vol *v;
    vu32 e, i, old = 0, t = ticks();
    if ((e = name_volume(k, n)) != 0)
        return e;
    v = k->vol;
    p->len = attr;
    p->flags = 0;
    p->data = d;
    p->aux1 = (vu32)d;
    e = ask_fs(p, v->f->search);
    if (!e) {
        for (i = 0; i < NSEARCH && searches[i].vol; i++)
            if (t - searches[i].used > t - searches[old].used)
                old = i;
        if (i == NSEARCH)
            i = old;
        searches[i].vol = v;
        searches[i].tag++;
        searches[i].first = (vu8)(n->kind == N_DRIVE ? 0x81 + n->drive : 0x9F);
        search_done(d, i);
    }
    vol_put(v);
    return e;
}
vu32 search_next(struct call *k, vu8 *d)
{
    ioreq *p = &k->r;
    int i = search_of(d);
    struct vol *v;
    vu32 e;
    if (i < 0)
        return E_NOMORE;
    v = searches[i].vol;
    v->pins++;
    p->rh = v->rh;
    p->fh = 0;
    p->vol = (vu32)v;
    p->provider = v->provider;
    p->len = 0;
    p->flags = 1;
    p->data = d;
    p->aux1 = (vu32)d;
    p->error = 0;
    e = ask_fs(p, v->f->search);
    if (searches[i].vol == v) {
        if (e)
            searches[i].vol = 0;
        else
            search_done(d, i);
    }
    vol_put(v);
    return e;
}

/* ---- INT 21h ---- */

/** @brief Is one of the current program's other handles the same file? */
static int other_handle(vu32 vm, vu32 h, vu32 sfn)
{
    vu8 *psp = low(vm, sda_psp(vm) << 16), *jft = low(vm, R32(psp + 0x34));
    vu32 i, n = R16(psp + 0x32);
    for (i = 0; i < n; i++)
        if (i != h && jft[i] == sfn)
            return 1;
    return 0;
}

/** @brief Calls with an open file's handle in BX. */
static int with_handle(struct call *k, vu32 ah)
{
    struct client_regs *c = k->c;
    ioreq *p = &k->r;
    vu32 h = c->ebx & 0xFFFF, e, n, al = c->eax & 0xFF, at = (c->ecx & 0xFFFF) << 16 | c->edx & 0xFFFF;
    vu8 *s;
    struct file *f = file_of_handle(k->vm, h, &s);
    if (!f)
        return 0;
    k->drive = f->drive;
    if (ah == 0x3E) {
        vu32 sfn = f->sfn, refs = R16(s + SF_REFS), other = other_handle(k->vm, h, sfn);
        handle_set(k, h, 0xFF);
        R16(s + SF_REFS) = refs > 1 ? (vu16)(refs - 1) : 0;
        e = file_close(f, p, refs <= 1 ? 1 : other ? 0 : 2);
        return e ? fail(k, e) : good(k);
    }
    if (ah == 0x3F || ah == 0x40) {
        n = c->ecx & 0xFFFF;
        e = file_rw(k, f, s, ah == 0x40, (vu8 *)pointer(k, c->ds, c->edx), &n);
        if (e)
            return fail(k, e);
        R16(&c->eax) = (vu16)n;
        return good(k);
    }
    if (f->dead)
        return fail(k, E_ACCESS);
    about(k, f);
    p->flags = 0;
    e = 0;
    switch (ah) {
    case 0x42:
        if (al > 2) {
            e = E_FUNC;
            break;
        }
        p->flags = (vu8)(al == 2 ? 2 : 0);
        p->pos = al == 1 ? R32(s + SF_POS) + at : at;
        if (al == 2 && f->drive >= D_LPT)
            p->pos += f->end;
        else
            e = ask_fs(p, f->f->seek);
        if (!e) {
            R32(s + SF_POS) = p->pos;
            R16(&c->eax) = (vu16)p->pos;
            R16(&c->edx) = (vu16)(p->pos >> 16);
        }
        break;
    case 0x57:
        /* extended attributes, MS-DOS 4's (its COPY asks): none, no error. MS-DOS 5
           answers 4 and 5, and leaves CX */
        if (dos.version >> 8 == 4 ? al >= 2 && al <= 4 : dos.version >> 8 > 4 && (al == 4 || al == 5)) {
            if (dos.version >> 8 == 4)
                R16(&c->ecx) = 0;
            break;
        }
        if (al > 1) {
            e = E_FUNC;
            break;
        }
        p->flags = (vu8)al;
        if (al)
            p->aux2 = (c->edx & 0xFFFF) << 16 | c->ecx & 0xFFFF;
        e = ask_fs(p, f->f->times);
        if (!e && !al) {
            R16(&c->ecx) = (vu16)p->aux2;
            R16(&c->edx) = (vu16)(p->aux2 >> 16);
        }
        break;
    case 0x5C:
        if (al > 1) {
            e = E_FUNC;
            break;
        }
        p->flags = (vu8)al;
        p->pos = at;
        p->aux2 = (c->esi & 0xFFFF) << 16 | c->edi & 0xFFFF;
        if (f->drive < D_LPT)
            e = ask_fs(p, f->f->lock);
        break;
    case 0x68:
        p->pos = R32(s + SF_POS);
        e = ask_fs(p, f->f->commit);
        break;
    default:                            /* 5F32h to 5F36h: pipes; at DS:SI and ES:DI */
        p->path = k->a.text;
        p->data = (vu8 *)pointer(k, c->ds, c->esi);
        switch (ah & 0xFF) {
        case 0x32:                      /* information, DX its level */
            p->flags = 0x22;
            p->options = (vu16)c->edx;
            p->len = c->ecx & 0xFFFF;
            e = ask_fs(p, f->f->pipe);
            break;
        case 0x33:                      /* its state */
            p->flags = 0x21;
            p->len = 0;
            e = ask_fs(p, f->f->pipe);
            if (!e)
                R16(&c->eax) = p->options;
            break;
        case 0x34:                      /* set to CX */
            p->flags = 1;
            p->options = (vu16)c->ecx;
            p->len = c->ecx & 0xFFFF;
            e = ask_fs(p, f->f->pipe);
            break;
        case 0x35:                      /* what is there, without taking it */
            p->flags = 0x23;
            p->len = c->ecx & 0xFFFF;
            e = ask_fs(p, f->f->pipe);
            if (!e) {
                R16(&c->ebx) = (vu16)p->len;
                R16(&c->ecx) = (vu16)p->pos;
                R16(&c->edx) = (vu16)p->aux2;
                R16(&c->esi) = 0;
                R16(&c->edi) = p->options;
            }
            break;
        case 0x3B:                      /* how it collects what is written: set, read; SI the level, DS:DX */
        case 0x3C:
            p->flags = (vu8)((ah & 0xFF) == 0x3B);
            p->options = (vu16)c->esi;
            p->len = c->ecx & 0xFFFF;
            p->data = (vu8 *)pointer(k, c->ds, c->edx);
            e = ask_fs(p, f->f->buffering);
            break;
        case 0x36:                      /* CX bytes sent, up to DX back */
            p->flags = 0x26;
            p->aux1 = (vu32)p->data;
            p->pos = c->ecx & 0xFFFF;
            p->data = (vu8 *)pointer(k, c->es, c->edi);
            p->len = c->edx & 0xFFFF;
            e = ask_fs(p, f->f->pipe);
            if (!e || e == E_MOREDATA)
                R16(&c->ecx) = (vu16)p->len;
            break;
        }
    }
    f->pins--;
    return e ? fail(k, e) : good(k);
}

/** @brief Pipes by name: AX=5F37h (sent, answered, closed), 5F38h (waited for). */
static int pipe_by_name(struct call *k, vu32 al)
{
    struct client_regs *c = k->c;
    ioreq *p = &k->r;
    vu8 *d = (vu8 *)pointer(k, c->ds, c->esi);
    vu32 e, a, name = (c->ds & 0xFFFF) << 16 | c->edx & 0xFFFF;
    if (al == 0x37)
        name = R32(d + 20);
    if ((e = name_parse(k, pointer(k, name >> 16, name), &k->a, 0)) != 0)
        return fail(k, e);
    if (k->a.kind != N_UNC)
        return fail(k, E_NOPATH);
    if ((e = name_volume(k, &k->a)) != 0)
        return fail(k, e);
    if (al == 0x38) {
        p->flags = 0x53;
        p->len = c->ecx & 0xFFFF;
        p->aux2 = (c->ebx & 0xFFFF) << 16 | c->ecx & 0xFFFF;
        e = name_op(k, k->vol->f->pipe);
        return e ? fail(k, e) : good(k);
    }
    p->flags = 0x54;
    p->aux2 = R32(d);
    p->len = R16(d + 8);
    a = R32(d + 10);
    p->data = (vu8 *)pointer(k, a >> 16, a);
    p->pos = R16(d + 14);
    a = R32(d + 16);
    p->aux1 = (vu32)pointer(k, a >> 16, a);
    e = name_op(k, k->vol->f->pipe);
    if (e && e != E_MOREDATA)
        return fail(k, e);
    R16(&c->ecx) = (vu16)p->len;
    a = R32(d + 4);
    if (a)
        R16(pointer(k, a >> 16, a)) = (vu16)p->len;
    return e ? fail(k, e) : good(k);
}

/** @brief AH=3Ch, 3Dh, 5Bh, 6Ch. */
static int opening(struct call *k, vu32 ah)
{
    struct client_regs *c = k->c;
    struct file *f;
    vu32 mode = 2, what = 0x12, attr = c->ecx & 0xFFFF, h, e, did;
    vu8 *s;
    switch (ah) {
    case 0x3D:
        mode = c->eax & 0xFF;
        what = 1;
        attr = 0;
        break;
    case 0x5B:
        what = 0x10;
        break;
    case 0x6C:
        mode = c->ebx & 0xFF;
        what = c->edx & 0xFF;
        if ((what & 0x0F) > 2 || what & 0xE0 || !what)
            return fail(k, E_FUNC);
        break;
    }
    if (k->a.kind == N_PRINTER) {       /* (as Microsoft's opens one) */
        mode = 0x21;
        what = 0x12;
        attr = 0;
    }
    if ((mode & 7) > 3 || (mode & 0x70) > 0x40)
        return fail(k, 12);
    if ((e = handle_new(k, &s, &h)) != 0)
        return fail(k, e);
    e = file_open(k, &k->a, mode, what, attr, s, &f, &did);
    if (e) {
        R16(s + SF_REFS) = 0;
        return fail(k, e);
    }
    R16(s + SF_REFS) = 1;
    handle_set(k, h, f->sfn);
    R16(&c->eax) = (vu16)h;
    if (ah == 0x6C)
        R16(&c->ecx) = (vu16)did;
    return good(k);
}

/** @brief AH=3Bh: the directory is one; it goes into DOS's table. */
static int change_dir(struct call *k)
{
    vu32 e, n = len(k->a.text);
    vu8 *d;
    if (k->a.kind != N_DRIVE)
        return fail(k, E_NOPATH);
    if (n > CDS_FLAGS - 4)
        return fail(k, E_NOPATH);
    copy(k->b.text, k->a.text, n + 1);
    if ((e = name_volume(k, &k->a)) != 0)
        return fail(k, e);
    k->r.flags = 2;
    if ((e = name_op(k, k->vol->f->dir)) != 0)
        return fail(k, e == E_NOFILE ? E_NOPATH : e);
    d = cds_of(k->vm, k->a.drive);
    if (d && R16(d + CDS_FLAGS) & CDSF_NET) {
        if (!n)
            copy(k->b.text, "\\", 2), n = 1;
        copy(d + 2, k->b.text, n + 1);
        R16(d + CDS_END) = 2;
    }
    return good(k);
}

/** @brief X:\DIR\NUL: a device of DOS's, which would look for it on the
 * drive; it is asked for the device alone. (So any X:\DIR\NUL is there when it is
 * looked for, with Microsoft's, too.) */
static int device(struct call *k, vu32 ah)
{
    struct client_regs c = *k->c;
    if (ah == 0x43)
        return fail(k, E_NOFILE);
    if (ah != 0x3C && ah != 0x3D && ah != 0x4E && ah != 0x5B && ah != 0x6C)
        return fail(k, E_ACCESS);
    if (!k->a.last)
        return 0;
    if (ah == 0x6C)
        c.esi += k->a.last;
    else
        c.edx += k->a.last;
    v86_int(0x21, &c);
    R16(&k->c->eax) = (vu16)c.eax;
    if (ah == 0x6C)
        R16(&k->c->ecx) = (vu16)c.ecx;
    k->c->eflags = k->c->eflags & ~VF_CF | c.eflags & VF_CF;
    return 1;
}

/** @brief Calls with a name at DS:DX (6Ch: DS:SI). */
static int with_name(struct call *k, vu32 ah)
{
    struct client_regs *c = k->c;
    ioreq *p = &k->r;
    struct volprocs *f;
    vu32 e, al = c->eax & 0xFF;
    e = name_parse(k, pointer(k, c->ds, ah == 0x6C ? c->esi : c->edx), &k->a, ah == 0x4E);
    if (k->a.kind == N_DEVICE)
        return device(k, ah);
    if (k->a.kind == N_DOS) {
        if (ah != 0x56)
            return 0;
        /* a local file renamed to a network's name is moved to nowhere */
        e = name_parse(k, pointer(k, c->es, c->edi), &k->b, 0);
        return k->b.kind == N_DOS || k->b.kind == N_DEVICE ? 0 : fail(k, E_DEVICE);
    }
    if (e)
        return fail(k, e);
    if (ah == 0x3C || ah == 0x3D || ah == 0x5B || ah == 0x6C)
        return opening(k, ah);
    if (k->a.kind == N_PRINTER)
        return fail(k, E_FUNC);
    switch (ah) {
    case 0x3B:
        return change_dir(k);
    case 0x4E: {
        vu8 d[44];
        vu32 a = R32(low(k->vm, dos.sda + SDA_DTA));
        zero(d, sizeof d);
        e = search_first(k, &k->a, c->ecx & 0x3F, d);
        if (e)
            return fail(k, e);
        copy(low(k->vm, a), d, 43);
        return good(k);
    }
    case 0x56: {
        struct name *b = &k->b;
        e = name_parse(k, pointer(k, c->es, c->edi), b, 0);
        if (b->kind == N_DOS || b->kind == N_DEVICE)
            return fail(k, E_DRIVE);
        if (e)
            return fail(k, e);
        if (b->kind != k->a.kind || (b->kind == N_DRIVE && drives[b->drive].vol != drives[k->a.drive].vol))
            return fail(k, E_DEVICE);
        if (b->kind == N_UNC) {         /* the same share? */
            char x = b->text[b->root], y = k->a.text[k->a.root];
            vu32 same_;
            b->text[b->root] = k->a.text[k->a.root] = 0;
            same_ = same(b->text, k->a.text);
            b->text[b->root] = x;
            k->a.text[k->a.root] = y;
            if (!same_)
                return fail(k, E_DEVICE);
        }
        break;
    }
    case 0x43:
        if (al > 1)                     /* (as DOS; Microsoft's does nothing and says that all is well) */
            return fail(k, E_FUNC);
        if (al && c->ecx & 0xFFD8)      /* (no directory, no volume label) */
            return fail(k, E_ACCESS);
        break;
    }
    if ((e = name_volume(k, &k->a)) != 0)
        return fail(k, e);
    f = k->vol->f;
    switch (ah) {
    case 0x39:
    case 0x3A:
        p->flags = (vu8)(ah - 0x39);
        e = name_op(k, f->dir);
        break;
    case 0x41:
        p->len = 6;
        e = name_op(k, f->del);
        break;
    case 0x43:
        p->flags = (vu8)al;
        p->len = al ? c->ecx & 0xFFFF : 0;
        e = name_op(k, f->attrib);
        if (!e && !al)
            R16(&c->eax) = R16(&c->ecx) = (vu16)p->len;
        break;
    case 0x56:
        p->len = 0x16;
        p->aux1 = (vu32)(k->b.text + (k->b.kind == N_UNC ? k->b.root : 0));
        e = name_op(k, f->rename);
        break;
    }
    return e ? fail(k, e) : good(k);
}

int file_call(struct call *k, vu32 ah)
{
    struct client_regs *c = k->c;
    ioreq *p = &k->r;
    struct vol *v;
    vu32 e, d;
    vu8 *t;
    switch (ah) {
    case 0x1C:
    case 0x36:                          /* room on a drive, DL */
        d = c->edx & 0xFF;
        d = d ? d - 1 : *low(k->vm, dos.sda + SDA_DRIVE);
        if (d >= NDRIVE || !(v = drives[d].vol))
            return 0;
        v->pins++;
        k->vol = v;
        p->rh = v->rh;
        p->vol = (vu32)v;
        p->provider = v->provider;
        e = name_op(k, v->f->space);
        if (e) {
            fail(k, e);
            if (ah == 0x36)
                R16(&c->eax) = 0xFFFF;
            else
                *(vu8 *)&c->eax = 0xFF;
            c->eflags &= ~VF_CF;
            return 1;
        }
        R16(&c->ecx) = (vu16)p->len;    /* bytes a sector */
        R16(&c->edx) = (vu16)p->pos;    /* clusters */
        if (ah == 0x36) {
            R16(&c->eax) = p->options;  /* sectors a cluster */
            R16(&c->ebx) = (vu16)p->aux2;       /* free */
        } else
            *(vu8 *)&c->eax = (vu8)p->options;
        return good(k);
    case 0x4F: {
        vu8 b[44];
        t = low(k->vm, R32(low(k->vm, dos.sda + SDA_DTA)));
        if (!search_ours(k->vm, t))
            return 0;
        copy(b, t, 43);
        e = search_next(k, b);
        if (e)
            return fail(k, e);
        copy(t, b, 43);
        return good(k);
    }
    case 0x5F32: case 0x5F33: case 0x5F34: case 0x5F35: case 0x5F36: case 0x5F3B: case 0x5F3C:
        return with_handle(k, ah) ? 1 : fail(k, E_HANDLE);
    case 0x5F37: case 0x5F38:
        return pipe_by_name(k, ah & 0xFF);
    case 0x3E: case 0x3F: case 0x40: case 0x42: case 0x57: case 0x5C: case 0x68:
        return with_handle(k, ah);
    }
    return with_name(k, ah);
}
