/**
 * @file docfile.c
 * @brief The library's functions, and what an open compound file is as a whole:
 *        opened, committed, closed.
 */
#include "stg.h"

HINSTANCE stg_inst;
static MALLOC_ FAR *shared;

/* ---- memory, time, and other small things ---- */

void FAR *mem_get(u32 n)
{
    void FAR *p;
    if (!shared && BAD(COCREATESTANDARDMALLOC(2, &shared)))
        return 0;
    if (n > 0xFF00uL)
        return 0;
    p = shared->v->Alloc(shared, n ? n : 1);
    if (p)
        fzero(p, (unsigned)n);
    return p;
}

void mem_free(void FAR *p)
{
    if (p)
        shared->v->Free(shared, p);
}

u8 FAR *far_add(void FAR *p, u32 n)
{
    u32 at = LOWORD((DWORD)p) + n;
    return (u8 FAR *)MAKELP(HIWORD((DWORD)p) + HIWORD(at) * 8, LOWORD(at));
}

void time_now(u32 FAR *t)
{
    WORD d, m;
    u32 ft[2];
    dos_now(&d, &m);
    ft[0] = ft[1] = 0;
    CODOSDATETIMETOFILETIME(d, m, ft);
    t[0] = ft[0];
    t[1] = ft[1];
}

int same_guid(RGUID a, RGUID b)
{
    return a->d1 == b->d1 && *(const u32 FAR *)&a->d2 == *(const u32 FAR *)&b->d2 &&
           *(const u32 FAR *)a->d4 == *(const u32 FAR *)b->d4 && *(const u32 FAR *)(a->d4 + 4) == *(const u32 FAR *)(b->d4 + 4);
}

char FAR *task_string(const char FAR *s)
{
    MALLOC_ FAR *m;
    char FAR *p;
    if (BAD(COGETMALLOC(1, &m)))
        return 0;
    p = (char FAR *)m->v->Alloc(m, lstrlen(s) + 1);
    if (p)
        lstrcpy(p, s);
    m->v->Release(m);
    return p;
}

static void task_free(void FAR *p)
{
    MALLOC_ FAR *m;
    if (p && !BAD(COGETMALLOC(1, &m))) {
        m->v->Free(m, p);
        m->v->Release(m);
    }
}

int __cdecl FAR stg_init(WORD inst)
{
    stg_inst = (HINSTANCE)inst;
    UnlockData(0);
    return 1;
}

int API WEP(int how)
{
    (void)how;
    if (shared) {
        shared->v->Release(shared);
        shared = 0;
    }
    return 1;
}

/* ---- modes ---- */

/** @brief What no function takes (section 2.1 of the specification). */
HR mode_check(u32 m)
{
    u32 s = m & M_SHARE, a = m & M_ACCESS;
    if (m & ~0x04071073uL || a == 3 || s > M_DENYNONE)
        return E_FLAG;
    if ((m & M_PRIORITY) && (a || (m & M_TRANSACTED)))
        return E_FLAG;
    if ((m & M_CREATE) && (m & M_CONVERT))
        return E_FLAG;
    if (!(m & (M_TRANSACTED | M_PRIORITY)) && s != M_EXCLUSIVE && (a || s != M_DENYWRITE))
        return E_FLAG;
    return OK;
}

/** @brief Others may write to the file meanwhile. */
static int others_write(u32 mode)
{
    u32 s = mode & M_SHARE;
    return (mode & M_TRANSACTED) && s != M_EXCLUSIVE && s != M_DENYWRITE;
}

/* ---- an open file ---- */

static struct cfb FAR *engine(void) { return (struct cfb FAR *)mem_get(sizeof(struct cfb)); }

/** @brief A scratch file for streams that transactions have changed. */
HR root_scratch(struct root FAR *r)
{
    HR h;
    if (r->sc)
        return OK;
    h = file_memory(&r->sf);
    if (BAD(h))
        return h;
    r->sc = engine();
    h = r->sc ? cfb_create(r->sc, &r->sf->io) : E_MEMORY;
    if (BAD(h)) {
        if (r->sc)
            cfb_close(r->sc);
        mem_free(r->sc);
        r->sc = 0;
        file_close(r->sf);
        r->sf = 0;
    }
    return h;
}

static void root_free(struct root FAR *r)
{
    if (r->c)
        cfb_close(r->c);
    if (r->sc)
        cfb_close(r->sc);
    mem_free(r->c);
    mem_free(r->sc);
    file_close(r->sf);
    file_close(r->snap);
    file_close(r->f);
    mem_free(r);
}

void root_close(struct root FAR *r)
{
    if (r->c && !(r->mode & M_TRANSACTED) && (r->mode & M_ACCESS))
        cfb_flush(r->c, 1);
    root_free(r);
}

/** @brief The state of somebody who works on a copy, as the file's. */
static HR put_back(struct root FAR *r)
{
    struct cfb FAR *b = engine();
    struct info FAR *i;
    eid e;
    HR h;
    if (!b)
        return E_MEMORY;
    i = (struct info FAR *)mem_get(sizeof *i);
    h = i ? cfb_open(b, &r->f->io) : E_MEMORY;
    if (BAD(h)) {
        mem_free(i);
        mem_free(b);
        return h;
    }
    h = cfb_begin(b);
    if (!BAD(h)) {
        while (!BAD(h = b->s.op->after(&b->s, 0, 0, &e)) && !BAD(h = b->s.op->remove(&b->s, 0, e))) ;
        if (h == E_NOTFOUND)
            h = copy_tree(&r->c->s, 0, &b->s, 0);
        if (!BAD(h))
            h = r->c->s.op->get(&r->c->s, 0, i);
        if (!BAD(h))
            h = b->s.op->set(&b->s, 0, i, I_CLSID | I_BITS | I_CTIME | I_MTIME);
        b->sig++;
        if (!BAD(h))
            h = cfb_end(b, 1);
        if (BAD(h))
            cfb_abort(b);
        else
            r->sig = b->sig;
    }
    cfb_close(b);
    mem_free(b);
    mem_free(i);
    return h;
}

/** @brief The transaction of the whole file into it. */
HR root_commit(struct root FAR *r, u32 flags)
{
    struct trans FAR *t = r->top->t;
    u32 sig, got;
    HR h;
    if (!(r->mode & M_ACCESS))
        return E_ACCESS;
    h = file_commit_lock(r->f, 1);
    if (BAD(h))
        return h;
    if (r->snap && (flags & 2)) {
        h = r->f->io.read(&r->f->io, 0x34, &sig, 4, &got);
        if (!BAD(h) && (got != 4 || sig != r->sig))
            h = E_NOTCURRENT;
    }
    if (!BAD(h) && (r->snap || !(flags & 1))) {
        h = cfb_begin(r->c);
        if (!BAD(h)) {
            h = trans_commit(t);
            if (!BAD(h) && r->snap)
                h = put_back(r);
            if (!BAD(h)) {
                if ((r->mode & M_SHARE) != M_EXCLUSIVE && !r->snap)
                    r->sig = ++r->c->sig;
                h = cfb_end(r->c, !(flags & 4));
            }
            if (BAD(h))
                cfb_abort(r->c);
        }
    } else if (!BAD(h)) {                   /* in place: shorter, but not safe */
        h = trans_commit(t);
        if (!BAD(h))
            h = cfb_flush(r->c, !(flags & 4));
    }
    trans_settle(t, !BAD(h));
    file_commit_lock(r->f, 0);
    return h;
}

/** @brief What was in the file becomes a stream, CONTENTS, of the new one. */
static HR convert(struct root FAR *r, struct file FAR *was)
{
    static const char contents[] = "CONTENTS";
    struct store FAR *s = &r->c->s;
    u32 n, at, k, got;
    void FAR *b = mem_get(4096);
    eid e;
    HR h = b ? was->io.size(&was->io, &n) : E_MEMORY;
    if (!BAD(h))
        h = s->op->create(s, 0, contents, T_STREAM, &e);
    for (at = 0; !BAD(h) && at < n; at += k) {
        k = n - at < 4096 ? n - at : 4096;
        h = was->io.read(&was->io, at, b, k, &got);
        if (!BAD(h) && got != k)
            h = E_READFAULT;
        if (!BAD(h))
            h = s->op->write(s, e, at, b, k);
    }
    mem_free(b);
    return h;
}

/**
 * @brief A compound file from its bytes.
 * @param f    the bytes, ours from now on, also when this fails
 * @param make it is to be made; was: of what it had before, or 0
 */
static HR root_open(struct file FAR *f, u32 mode, int make, struct file FAR *was, STG FAR * FAR *out)
{
    struct root FAR *r = (struct root FAR *)mem_get(sizeof *r);
    struct node FAR *n;
    HR h;
    if (!r) {
        file_close(f);
        return E_MEMORY;
    }
    r->f = f;
    r->mode = mode;
    r->c = engine();
    if (!r->c) {
        root_free(r);
        return E_MEMORY;
    }
    if (make) {
        h = cfb_create(r->c, &f->io);
        if (!BAD(h) && was)
            h = convert(r, was);
        if (!BAD(h))
            h = cfb_flush(r->c, 1);
        if (!BAD(h) && others_write(mode)) {
            cfb_close(r->c);
            make = 0;
        }
    } else
        h = OK;
    if (!BAD(h) && !make) {
        if (others_write(mode)) {           /* its own copy: nobody changes that */
            h = file_memory(&r->snap);
            if (!BAD(h))
                h = file_copy(f, r->snap);
        }
        if (!BAD(h))
            h = cfb_open(r->c, r->snap ? &r->snap->io : &f->io);
        if (BAD(h)) {
            mem_free(r->c);                 /* (cfb_open has closed it) */
            r->c = 0;
        }
    }
    if (!BAD(h)) {
        r->sig = r->c->sig;
        n = node_new(0, r, K_STORAGE, mode);
        if (n) {
            n->s = &r->c->s;
            n->e = 0;
            r->top = n;
            if (mode & M_TRANSACTED)
                h = node_trans(n);
            if (BAD(h)) {
                n->magic = 0;
                mem_free(n);
            } else
                *out = (STG FAR *)n;
        } else
            h = E_MEMORY;
    }
    if (BAD(h))
        root_free(r);
    return h;
}

/* ---- making one ---- */

static HR make(struct file FAR *f, u32 mode, int there, STG FAR * FAR *pp)
{
    struct file FAR *was = 0;
    u32 n = 0;
    HR h = file_access(f, mode);
    if (!BAD(h) && there)
        h = f->io.size(&f->io, &n);
    if (!BAD(h) && n && (mode & M_CONVERT)) {
        h = file_memory(&was);
        if (!BAD(h))
            h = file_copy(f, was);
    }
    if (!BAD(h) && n)
        h = f->io.resize(&f->io, 0);
    if (BAD(h))
        file_close(f);
    else {
        h = root_open(f, mode, 1, was, pp);
        if (!BAD(h) && was)
            h = S_CONVERTED;
    }
    file_close(was);
    return h;
}

static int bad_name(const char FAR *s) { return !s || IsBadStringPtr(s, 260); }

/** @brief STORAGE.1 */
HR API STGCREATEDOCFILE(const char FAR *name, u32 mode, u32 reserved, STG FAR * FAR *pp)
{
    struct file FAR *f;
    int there;
    HR h;
    OUT0(pp);
    if (name && bad_name(name))
        return E_NAME;
    if (reserved)
        return E_PARAM;
    h = mode_check(mode);
    if (BAD(h))
        return h;
    if (!(mode & M_ACCESS) || (mode & M_PRIORITY) || ((mode & M_DELETE) && (mode & M_CONVERT)))
        return E_FLAG;
    h = name ? file_open(name, mode, 1, &f) : file_temp(mode, &f);
    there = h == E_EXISTS;
    if (BAD(h) && !there)
        return h;
    if (there && !(mode & (M_CREATE | M_CONVERT))) {
        file_close(f);
        return E_EXISTS;
    }
    if (!there && name)
        f->temp = 1;                        /* not left behind when this fails */
    h = make(f, mode, there || !name, pp);
    if (!BAD(h))
        f->temp = (mode & M_DELETE) != 0;
    return h;
}

/** @brief STORAGE.2 */
HR API STGCREATEDOCFILEONILOCKBYTES(LB FAR *lb, u32 mode, u32 reserved, STG FAR * FAR *pp)
{
    struct file FAR *f;
    HR h;
    OUT0(pp);
    if (!RPTR(lb, 4) || !RPTR(lb->v, sizeof *lb->v))
        return E_POINTER;
    if (reserved)
        return E_PARAM;
    if (!(mode & (M_CREATE | M_CONVERT)))
        return E_EXISTS;
    h = mode_check(mode);
    if (BAD(h))
        return h;
    if (mode & M_PRIORITY)
        return E_FLAG;
    if (mode & M_DELETE)
        return E_FUNCTION;
    h = file_lb(lb, &f);
    return BAD(h) ? h : make(f, mode, 1, pp);
}

/* ---- opening one ---- */

/** @brief The elements that are not wanted are there, but empty. */
static HR exclude(struct node FAR *n, SNBP snb)
{
    struct store FAR *s = n->s;
    struct info FAR *i = (struct info FAR *)mem_get(sizeof *i);
    eid e, k;
    HR h = OK;
    if (!i)
        return E_MEMORY;
    for (; *snb && !BAD(h); snb++) {
        h = s->op->find(s, n->e, *snb, &e);
        if (h == E_NOTFOUND) {
            h = OK;
            continue;
        }
        if (!BAD(h))
            h = s->op->get(s, e, i);
        if (BAD(h))
            break;
        if (i->type == T_STREAM)
            h = s->op->resize(s, e, 0);
        else {
            while (!BAD(h = s->op->after(s, e, 0, &k)) && !BAD(h = s->op->remove(s, e, k))) ;
            if (h == E_NOTFOUND)
                h = OK;
        }
    }
    mem_free(i);
    return h;
}

static HR open_it(struct file FAR *f, u32 mode, SNBP snb, STG FAR * FAR *pp)
{
    HR h = file_access(f, mode);
    if (BAD(h)) {
        file_close(f);
        return h;
    }
    h = root_open(f, mode, 0, 0, pp);
    if (h == E_HEADER)
        h = E_EXISTS;                       /* it is there, but is none */
    if (!BAD(h) && snb) {
        h = exclude((struct node FAR *)*pp, snb);
        if (BAD(h)) {
            (*pp)->v->Release(*pp);
            *pp = 0;
        }
    }
    return h;
}

static HR open_check(u32 mode, SNBP snb, u32 reserved)
{
    HR h = mode_check(mode);
    if (BAD(h))
        return h;
    if (mode & M_DELETE)
        return E_FUNCTION;
    if (reserved)
        return E_PARAM;
    if (snb) {
        if (!RPTR(snb, 4))
            return E_PARAM;
        if ((mode & M_ACCESS) != M_READWRITE)
            return E_ACCESS;
    }
    return OK;
}

/** @brief STORAGE.3. pri, a storage open with priority, is released. */
HR API STGOPENSTORAGE(const char FAR *name, STG FAR *pri, u32 mode, SNBP snb, u32 reserved, STG FAR * FAR *pp)
{
    struct file FAR *f;
    char path[260];
    STAT st;
    HR h;
    OUT0(pp);
    if (bad_name(name) && !(pri && !name))
        return E_NAME;
    h = open_check(mode, snb, reserved);
    if (BAD(h))
        return h;
    if (pri) {
        if (!RPTR(pri, 4) || !RPTR(pri->v, sizeof *pri->v))
            return E_PARAM;
        h = pri->v->Stat(pri, &st, 0);
        if (BAD(h))
            return h;
        if (st.name) {
            lstrcpyn(path, st.name, sizeof path);
            task_free(st.name);
            name = path;
        }
        pri->v->Release(pri);
        if (!name)
            return E_NAME;
    }
    h = file_open(name, mode, 0, &f);
    return BAD(h) ? h : open_it(f, mode, snb, pp);
}

/** @brief STORAGE.4 */
HR API STGOPENSTORAGEONILOCKBYTES(LB FAR *lb, STG FAR *pri, u32 mode, SNBP snb, u32 reserved, STG FAR * FAR *pp)
{
    struct file FAR *f;
    HR h;
    OUT0(pp);
    if (!RPTR(lb, 4) || !RPTR(lb->v, sizeof *lb->v))
        return E_POINTER;
    h = open_check(mode, snb, reserved);
    if (BAD(h))
        return h;
    h = file_lb(lb, &f);
    if (pri && RPTR(pri, 4))
        pri->v->Release(pri);
    return BAD(h) ? h : open_it(f, mode, snb, pp);
}

/* ---- asking and setting ---- */

static HR is_one(const u8 FAR *b)
{
    static const u8 a[8] = { 0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1 }, z[8] = { 0x0E, 0x11, 0xFC, 0x0D, 0xD0, 0xCF, 0x11, 0xE0 };
    int i, x = 1, y = 1;
    for (i = 0; i < 8; i++) {
        x &= b[i] == a[i];
        y &= b[i] == z[i];
    }
    return x || y ? OK : S_FALSE_;
}

/** @brief STORAGE.5 */
HR API STGISSTORAGEFILE(const char FAR *name)
{
    OFSTRUCT of;
    u8 b[24];
    HFILE h;
    HR r;
    if (bad_name(name))
        return E_NAME;
    h = OpenFile(name, &of, OF_READ | OF_SHARE_DENY_NONE);
    if (h == HFILE_ERROR)
        return dos_error(of.nErrCode);
    r = dos_isdevice((WORD)h) ? E_NAME : _lread(h, b, 24) == 24 ? is_one(b) : S_FALSE_;
    _lclose(h);
    return r;
}

/** @brief STORAGE.6 */
HR API STGISSTORAGEILOCKBYTES(LB FAR *lb)
{
    u8 b[24];
    u32 got = 0;
    HR h;
    if (!RPTR(lb, 4) || !RPTR(lb->v, sizeof *lb->v))
        return E_POINTER;
    h = lb->v->ReadAt(lb, 0, 0, b, 24, &got);
    return BAD(h) ? h : got == 24 ? is_one(b) : S_FALSE_;
}

/** @brief STORAGE.7. Of the three times DOS has one. */
HR API STGSETTIMES(const char FAR *name, const u32 FAR *ct, const u32 FAR *at, const u32 FAR *mt)
{
    OFSTRUCT of;
    WORD d, t, e;
    HFILE h;
    (void)ct;
    (void)at;
    if (bad_name(name))
        return E_NAME;
    if (!RPTR(mt, 8) || !COFILETIMETODOSDATETIME(mt, &d, &t))
        return E_UNKNOWN;
    h = OpenFile(name, &of, OF_WRITE | OF_SHARE_DENY_NONE);
    if (h == HFILE_ERROR)
        return dos_error(of.nErrCode);
    e = dos_isdevice((WORD)h) ? 0xFC : dos_settime((WORD)h, d, t);
    _lclose(h);
    return e ? dos_error(e) : OK;
}
