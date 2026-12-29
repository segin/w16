/**
 * @file vxdldr.c
 * @brief w16's VXDLDR.386, device 0027h of Windows for Workgroups 3.11
 * (ARCHITECTURE.md 12.53): loads virtual device drivers made for it (*.D32)
 * while Windows runs, and takes them away again. IOS.386 asks for its disk
 * drivers here.
 *
 * A driver loaded here is not in the VMM's list of devices: nobody can call
 * its services by INT 20h, and it gets Sys_Dynamic_Device_Init and
 * Sys_Dynamic_Device_Exit alone.
 */
#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

void __cdecl vmm_map_flat(struct vregs *r);
vu32 __cdecl _HeapAllocate(vu32 n, vu32 flags);
vu32 __cdecl _HeapFree(vu32 p, vu32 flags);
void __cdecl dosmgr_indos_ptr(struct vregs *r);
void __cdecl dosmgr_crit_status(struct vregs *r);
void __cdecl dos_call(struct vregs *r);
void __cdecl vxd_call_proc(vu32 proc, struct vregs *r);

vu32 cli_(void);
void sti_(vu32 f);
#pragma aux cli_ = "pushfd" "pop eax" "cli" value [eax] modify exact [eax];
#pragma aux sti_ = "push eax" "popfd" parm [eax] modify exact [];

#define VERSION     0x0100
#define PAGE        0x1000

#define SYS_DYNAMIC_DEVICE_INIT 0x1B
#define SYS_DYNAMIC_DEVICE_EXIT 0x1C

/* what goes wrong */
#define E_NOMEM     1
#define E_DOSBUSY   2
#define E_OPEN      3
#define E_READ      4
#define E_TWICE     5                   /* a driver of that name is loaded */
#define E_BADFILE   6
#define E_REFUSED   7                   /* the driver says no */
#define E_UNKNOWN   8                   /* no such driver, not a driver's record */

/* ---- what others see ---- */

/** @brief An object of a loaded driver. */
struct object {
    vu32 base, size;                    /* 0, 0: left out */
    int kind;                           /* K_* */
    vu32 again;                         /* 1: still there from the last time */
};
#define K_INIT      16                  /* above: given back once the driver has started */
#define K_LEFTOUT   -1                  /* for real mode */
#define KIND_STATIC(k)   ((k) == 5 || (k) == 6)         /* stays when the driver goes */
#define KIND_PAGEABLE(k) ((k) == 3 || (k) == 4 || (k) == 9)

#pragma pack(1)
/** @brief A driver's record, as services 1 and 5 hand it out. */
struct driver {
    struct driver *next;                /* 00 */
    vu8 loaded;                         /* 04 */
    struct vxd_ddb *ddb;                /* 05 */
    vu16 id;                            /* 09 as the file's header has it */
    char *name;                         /* 0B the module's */
    vu32 magic;                         /* 0F */
    vu32 count;                         /* 13 */
    struct object *objects;             /* 17 */
    struct object object[1];            /* 1B */
};
#define MAGIC 0x444C5658                /* XVLD */

/* ---- the file ---- */

/** @brief A linear executable's header, as far as it matters. */
struct le_header {
    vu16 magic;                         /* 00 */
    vu16 order;
    vu32 level;
    vu16 cpu, os;                       /* 08 */
    vu32 version, flags, pages;         /* 0C */
    vu32 eip_object, eip, esp_object, esp;      /* 18 */
    vu32 page_size, last_page;          /* 28 */
    vu32 fixup_size, fixup_sum, loader_size, loader_sum;        /* 30 */
    vu32 objects, nobjects, page_map, iterated; /* 40 */
    vu32 resources, nresources, names, entries; /* 50 */
    vu32 directives, ndirectives;       /* 60 */
    vu32 fixup_pages, fixups;           /* 68 */
    vu32 modules, nmodules, procs, sums;        /* 70 */
    vu32 data_pages;                    /* 80 from the start of the file */
    vu8 rest[0xC0 - 0x84];
    vu16 device, ddk;                   /* C0 */
};
/** @brief One of its objects. */
struct le_object {
    vu32 size, base, flags, page, npages, unused;
};
#pragma pack()

#define F_DYNAMIC 0x00038000            /* a device driver, and one to be loaded here */

/** @brief The file being loaded. */
struct file {
    vu32 handle;
    vu32 at;                            /* where its LE header is */
    vu32 data;                          /* where its pages are */
    struct le_header h;
    vu8 *t;                             /* the tables, from the header's start */
    vu32 size;                          /* of them */
};

static struct driver *drivers = 0;
static vu8 running = 0;                 /* Windows is up: DOS may be busy */

#define R16(p) (*(vu16 *)(p))
#define R32(p) (*(vu32 *)(p))

static void copy(void *d, const void *s, vu32 n)
{
    vu8 *a = (vu8 *)d;
    const vu8 *b = (const vu8 *)s;
    while (n--)
        *a++ = *b++;
}

/* ---- DOS ---- */

/** @brief A call of DOS's. @return 0: it failed */
static int dos(struct vregs *r, vu32 ax, vu32 bx, vu32 cx, vu32 dx)
{
    r->eax = ax;
    r->ebx = bx;
    r->ecx = cx;
    r->edx = dx;
    r->eflags = 0;
    dos_call(r);
    return !(r->eflags & VF_CF);
}

static int dos_busy(void)
{
    struct vregs r;
    if (!running)
        return 0;
    r.eflags = 0;
    dosmgr_crit_status(&r);
    if (!(r.eflags & VF_ZF))
        return 1;
    r.eflags = 0;
    dosmgr_indos_ptr(&r);
    return R16(r.eax) != 0;             /* (and whether a critical error is being handled) */
}

/** @brief Reads n bytes at a place. @return E_READ, 0 */
static vu32 read_at(struct file *f, vu32 at, void *d, vu32 n)
{
    struct vregs r;
    vu8 *p = (vu8 *)d;
    if (!dos(&r, 0x4200, f->handle, at >> 16, at & 0xFFFF))
        return E_READ;
    while (n) {
        vu32 part = n > 0x8000 ? 0x8000 : n;
        if (!dos(&r, 0x3F00, f->handle, part, (vu32)p) || (r.eax & 0xFFFF) != part)
            return E_READ;
        p += part;
        n -= part;
    }
    return 0;
}

/* ---- checking it ---- */

/** @brief Is there room for n bytes at an offset of the tables? */
static int inside(const struct file *f, vu32 at, vu32 n)
{
    return at <= f->size && n <= f->size - at;
}

/** @brief In a 16-bit executable: the driver is its resource 14h, number 1. */
static vu32 find_resource(struct file *f, vu32 at)
{
    vu8 *t;
    vu32 e, i, n, size, shift;
    if ((e = read_at(f, at, &f->h, 0x40)) != 0)
        return e;
    size = R16((vu8 *)&f->h + 0x26);            /* the resident names follow the resources */
    i = R16((vu8 *)&f->h + 0x24);
    if (size <= i + 2)
        return E_BADFILE;
    size -= i;
    if (!(t = (vu8 *)_HeapAllocate(size, 0)))
        return E_NOMEM;
    if (!(e = read_at(f, at + i, t, size))) {
        e = E_BADFILE;
        shift = R16(t);
        for (i = 2; i + 8 <= size && R16(t + i) && shift < 16; i += 8 + n * 12) {
            vu8 *p = t + i + 8;
            n = R16(t + i + 2);
            if (n * 12 > size - i - 8)
                break;
            if (R16(t + i) != 0x8014)
                continue;
            for (; n && R16(p + 6) != 0x8001; n--, p += 12) ;
            if (n) {
                f->at = (vu32)R16(p) << shift;
                e = 0;
            }
            break;
        }
    }
    _HeapFree((vu32)t, 0);
    return e;
}

/** @brief The file's header found and checked, its tables read. */
static vu32 read_header(struct file *f)
{
    vu8 mz[0x40];
    vu32 e;
    struct le_header *h = &f->h;
    if ((e = read_at(f, 0, mz, sizeof mz)) != 0)
        return e;
    if (R16(mz) != 0x5A4D)
        return E_BADFILE;
    f->at = R32(mz + 0x3C);
    f->data = 0;
    if ((e = read_at(f, f->at, h, sizeof *h)) != 0)
        return e;
    if (h->magic == 0x454E) {
        if ((e = find_resource(f, f->at)) != 0)
            return e;
        f->data = f->at;                /* (its pages are counted from the resource's start) */
        if ((e = read_at(f, f->at, h, sizeof *h)) != 0)
            return e;
    }
    if (h->magic != 0x454C || h->os != 4 || h->cpu < 2 || (h->flags & F_DYNAMIC) != F_DYNAMIC
            || h->ddk < 0x0300 || h->ddk > 0x030A || h->page_size != PAGE || !h->nobjects)
        return E_BADFILE;
    f->data += h->data_pages;
    if (h->objects < sizeof *h || h->objects > 0x10000 || h->loader_size > 0x100000 || h->fixup_size > 0x100000)
        return E_BADFILE;
    f->size = h->objects + h->loader_size + h->fixup_size;
    if (!(f->t = (vu8 *)_HeapAllocate(f->size + 16, 1)))        /* (16: a fixup's end is looked at late) */
        return E_NOMEM;
    if ((e = read_at(f, f->at, f->t, f->size)) != 0)
        return e;
    if (h->nobjects > 0x1000 || h->pages > 0x10000 || !inside(f, h->objects, h->nobjects * sizeof(struct le_object))
            || !inside(f, h->fixup_pages, (h->pages + 1) * 4) || h->fixups > f->size || h->page_map > f->size
            || !inside(f, h->entries, 9) || !inside(f, h->names, 1) || !inside(f, h->names, f->t[h->names] + 1))
        return E_BADFILE;
    return 0;
}

/** @brief What is to be done with an object. (In this order.) @return 0: not known */
static int kind_of(vu32 flags)
{
    static const struct { vu16 mask, value; signed char kind; } kinds[] = {
        { 0xA754, 0x2044, 1 },          /* code, locked */
        { 0xA714, 0x2014, 17 },         /* code to start with */
        { 0xA774, 0x2060, 2 },          /* data, locked */
        { 0xA734, 0x2030, 18 },         /* data to start with */
        { 0xA754, 0x2004, 3 },          /* code that may be paged (it is not) */
        { 0xA774, 0x2020, 4 },          /* data that may */
        { 0xA714, 0x2204, 5 },          /* code that stays */
        { 0xA734, 0x2220, 6 },          /* data that stays */
        { 0xA754, 0x0044, 7 },          /* 16-bit code, locked */
        { 0xA754, 0x0054, 19 },         /* 16-bit code to start with */
        { 0xA704, 0x0004, K_LEFTOUT },  /* for real mode */
        { 0xA754, 0xA044, 8 },          /* for debugging: locked, */
        { 0xA714, 0xA014, 20 },         /* to start with, */
        { 0xA754, 0xA004, 9 },          /* paged */
    };
    vu32 i;
    for (i = 0; i < sizeof kinds / sizeof kinds[0]; i++)
        if ((flags & kinds[i].mask) == kinds[i].value)
            return kinds[i].kind;
    return 0;
}

/* ---- loading ---- */

/** @brief A driver's objects given back. @param all 0: only those to start with */
static void free_objects(struct driver *d, int all)
{
    struct object *o = d->objects;
    vu32 i;
    for (i = 0; i < d->count; i++, o++)
        if (o->base && (o->kind > K_INIT || (all && !KIND_STATIC(o->kind)))) {
            _HeapFree(o->base, 0);
            o->base = 0;
        }
}

static int listed(const struct driver *d)
{
    const struct driver *p;
    for (p = drivers; p && p != d; p = p->next) ;
    return p != 0;
}

/** @brief The record of the module, a new one or that of the last time. */
static vu32 record(struct file *f, struct driver **out)
{
    const vu8 *name = f->t + f->h.names;
    vu32 i, n = name[0];
    struct driver *d;
    for (d = drivers; d; d = d->next) {
        for (i = 0; i < n && d->name[i] && (vu8)d->name[i] == name[1 + i]; i++) ;
        if (i == n && !d->name[i])
            break;
    }
    if (d) {
        if (d->loaded)
            return E_TWICE;
        if (d->count != f->h.nobjects)
            return E_BADFILE;           /* (another file of that name) */
    } else {
        d = (struct driver *)_HeapAllocate(0x1B + f->h.nobjects * sizeof(struct object), 1);
        if (!d)
            return E_NOMEM;
        d->name = (char *)_HeapAllocate(n + 1, 1);
        if (!d->name) {
            _HeapFree((vu32)d, 0);
            return E_NOMEM;
        }
        copy(d->name, name + 1, n);
        d->magic = MAGIC;
        d->count = f->h.nobjects;
        d->objects = d->object;
    }
    d->id = f->h.device;
    *out = d;
    return 0;
}

/** @brief A record that is not in the list is given back. */
static void forget(struct driver *d)
{
    if (listed(d))
        return;
    d->magic = 0;
    _HeapFree((vu32)d->name, 0);
    _HeapFree((vu32)d, 0);
}

/** @brief The map entry of an object's page. @param page out: its number in the file, 0 zeros */
static vu32 map_entry(const struct file *f, const struct le_object *o, vu32 k, vu32 *page)
{
    const vu8 *m;
    vu32 at = (o->page - 1 + k) * 4;
    if (!o->page || !inside(f, f->h.page_map + at, 4))
        return E_BADFILE;
    m = f->t + f->h.page_map + at;
    *page = m[3] ? 0 : (vu32)m[0] << 16 | (vu32)m[1] << 8 | m[2];
    if ((m[3] && m[3] != 3) || (!m[3] && !*page) || *page > f->h.pages)
        return E_BADFILE;
    return 0;
}

/** @brief Room for each object, and its bytes. */
static vu32 read_objects(struct file *f, struct driver *d)
{
    const struct le_object *o = (const struct le_object *)(f->t + f->h.objects);
    struct object *q = d->objects;
    vu32 i, k, e, page;
    for (i = 0; i < d->count; i++, o++, q++) {
        int kind = kind_of(o->flags);
        if (!kind || o->npages > (o->size + PAGE - 1) / PAGE || o->size > 0x1000000)
            return E_BADFILE;
        q->again = KIND_STATIC(kind) && q->base && q->kind == kind && q->size == o->size;
        if (!q->again && q->base) {     /* (another file than the last time) */
            _HeapFree(q->base, 0);
            q->base = 0;
        }
        q->kind = kind;
        q->size = kind == K_LEFTOUT ? 0 : o->size;
        if (kind == K_LEFTOUT || q->again || !o->size)
            continue;
        if (!(q->base = _HeapAllocate(o->size, 1)))
            return E_NOMEM;
        for (k = 0; k < o->npages; k++) {
            vu32 n = o->size - k * PAGE;
            if ((e = map_entry(f, o, k, &page)) != 0)
                return e;
            if (!page)
                continue;
            if (n > PAGE)
                n = PAGE;
            if (page == f->h.pages && f->h.last_page && n > f->h.last_page)
                n = f->h.last_page;
            if ((e = read_at(f, f->data + (page - 1) * PAGE, (vu8 *)q->base + k * PAGE, n)) != 0)
                return e;
        }
    }
    return 0;
}

/** @brief The fixups of a page. @param at where it is @param q its object */
static vu32 fix_page(struct file *f, struct driver *d, const struct object *q, vu32 at, vu32 page)
{
    const vu8 *p = f->t + f->h.fixups, *end, *list;
    const vu8 *tab = f->t + f->h.fixup_pages + (page - 1) * 4;
    vu32 room = f->size - f->h.fixups;
    if (R32(tab) > R32(tab + 4) || R32(tab + 4) > room)
        return E_BADFILE;
    end = p + R32(tab + 4);
    p += R32(tab);
    while (p < end) {
        vu32 how = p[0], what = p[1], n = 1, obj, to;
        p += 2;
        list = p;                       /* one offset, or how many there are at the end */
        if (how & 0x20)
            n = *p++;
        else
            p += 2;
        if ((what & 3) || ((how & 0x0F) != 7 && (how & 0x0F) != 8))
            return E_BADFILE;
        obj = what & 0x40 ? R16(p) : *p;
        p += what & 0x40 ? 2 : 1;
        to = what & 0x10 ? R32(p) : R16(p);
        p += what & 0x10 ? 4 : 2;
        if (how & 0x20) {
            list = p;
            p += n * 2;
        }
        if (p > end || !obj || obj > d->count)
            return E_BADFILE;
        to += d->objects[obj - 1].base;
        for (; n; n--, list += 2) {
            vu32 where = at + (vu32)(int)*(const short *)list;  /* (may begin on the page before) */
            if (where < q->base || where - q->base + 4 > q->size)
                return E_BADFILE;
            R32(where) = (how & 0x0F) == 7 ? to : to - (where + 4);
        }
    }
    return 0;
}

static vu32 fix_objects(struct file *f, struct driver *d)
{
    const struct le_object *o = (const struct le_object *)(f->t + f->h.objects);
    const struct object *q = d->objects;
    vu32 i, k, e, page;
    for (i = 0; i < d->count; i++, o++, q++)
        for (k = 0; q->base && k < o->npages; k++) {
            if ((e = map_entry(f, o, k, &page)) != 0)
                return e;
            if (page && (e = fix_page(f, d, q, q->base + k * PAGE, page)) != 0)
                return e;
        }
    return 0;
}

/** @brief The first entry of the module: its device description block. */
static vu32 find_ddb(struct file *f, struct driver *d)
{
    const vu8 *p = f->t + f->h.entries;
    const struct object *q;
    vu32 obj = R16(p + 2), at = R32(p + 5);
    if (!p[0] || p[1] != 3 || !obj || obj > d->count)
        return E_BADFILE;
    q = &d->objects[obj - 1];
    if (!q->base || KIND_PAGEABLE(q->kind) || at > q->size || q->size - at < sizeof(struct vxd_ddb))
        return E_BADFILE;
    d->ddb = (struct vxd_ddb *)(q->base + at);
    d->ddb->flags |= 0x8000;            /* (one loaded here) */
    return 0;
}

/** @brief A message to a driver. @return 0: carry, it says no */
static int tell(struct driver *d, vu32 message)
{
    struct vregs r;
    r.eax = message;
    r.ebx = r.ecx = r.edx = r.esi = r.ebp = 0;
    r.edi = (vu32)d->ddb;
    r.eflags = 0;
    vxd_call_proc(d->ddb->control, &r);
    return !(r.eflags & VF_CF);
}

static int is_record(const struct driver *d) { return d->magic == MAGIC && d->count; }

/** @brief Service 3: a driver has started. */
static vu32 started(struct driver *d)
{
    vu32 f;
    if (!is_record(d))
        return E_UNKNOWN;
    if (!listed(d)) {
        f = cli_();
        d->next = drivers;
        drivers = d;
        sti_(f);
    }
    d->loaded = 1;
    free_objects(d, 0);
    return 0;
}

/** @brief Service 4: a driver has not. */
static vu32 not_started(struct driver *d)
{
    if (!is_record(d))
        return E_UNKNOWN;
    free_objects(d, 1);
    if (!listed(d)) {
        vu32 i;                         /* (nothing knows of what stays, then) */
        for (i = 0; i < d->count; i++)
            if (d->objects[i].base)
                _HeapFree(d->objects[i].base, 0);
        forget(d);
    }
    return 0;
}

/**
 * @brief Service 1: loads a driver.
 * @param path the file, as DOS takes it: it is looked for nowhere else
 * @param start 1: start it, too @param out its record; with E_REFUSED as well
 */
static vu32 load(const char *path, int start, struct driver **out)
{
    struct vregs r;
    struct file f;
    struct driver *d = 0;
    vu32 e;
    if (dos_busy())
        return E_DOSBUSY;
    if (!dos(&r, 0x3D40, 0, 0, (vu32)path))
        return E_OPEN;
    f.handle = r.eax & 0xFFFF;
    f.t = 0;
    if (!(e = read_header(&f)) && !(e = record(&f, &d)))
        if ((e = read_objects(&f, d)) != 0 || (e = fix_objects(&f, d)) != 0 || (e = find_ddb(&f, d)) != 0)
            not_started(d);
    dos(&r, 0x3E00, f.handle, 0, 0);
    if (f.t)
        _HeapFree((vu32)f.t, 0);
    if (e)
        return e;
    *out = d;
    if (!start)
        return 0;
    if (tell(d, SYS_DYNAMIC_DEVICE_INIT))
        return started(d);
    not_started(d);
    return E_REFUSED;
}

/** @brief Service 2: a driver goes. @param id its device, or 0: @param name the
 * beginning of the name in its DDB */
static vu32 unload(vu32 id, const char *name)
{
    struct driver *d;
    vu32 i;
    for (d = drivers; d; d = d->next) {
        if (!d->loaded)                 /* (Microsoft's looks no further than one that is gone) */
            continue;
        if (id) {
            if (d->id == id)
                break;
            continue;
        }
        for (i = 0; i < 8 && name[i] && name[i] == d->ddb->name[i]; i++) ;
        if (!name[i])
            break;
    }
    if (!d)
        return E_UNKNOWN;
    if (!tell(d, SYS_DYNAMIC_DEVICE_EXIT))
        return E_REFUSED;
    d->loaded = 0;
    free_objects(d, 1);
    return 0;
}

/* ---- the ways in ---- */

/** @brief The services. */
void __cdecl vxdldr_service(struct vregs *r)
{
    struct driver *d = 0;
    vu32 e = 0;
    switch (r->arg) {
    case 0:
        r->eax = VERSION;
        break;
    case 1:
        e = load((const char *)r->edx, r->eax & 1, &d);
        if (d)
            r->edx = (vu32)d;
        if (!e)
            r->eax = (vu32)d->ddb;
        break;
    case 2:
        e = unload(r->ebx & 0xFFFF, (const char *)r->edx);
        break;
    case 3:
        e = started((struct driver *)r->edx);
        break;
    case 4:
        e = not_started((struct driver *)r->edx);
        break;
    case 5:                             /* (the flags stay) */
        r->eax = (vu32)drivers;
        return;
    }
    r->eflags &= ~VF_CF;
    if (e) {
        r->eax = e;
        r->eflags |= VF_CF;
    }
}

/** @brief A program's DS:DX. */
static const char *ds_dx(void)
{
    struct vregs r;
    r.eax = 0x3C14;                     /* (where DS and EDX are in the client's registers) */
    r.eflags = 0;
    vmm_map_flat(&r);
    return (const char *)r.eax;
}

/** @brief The API of DOS and Windows programs (INT 2Fh AX=1684h, BX=0027h). */
void __cdecl vxdldr_api(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    struct driver *d;
    vu32 e = 0;
    switch (c->eax & 0xFFFF) {
    case 0:
        R16(&c->edx) = VERSION;
        break;
    case 1:
        e = load(ds_dx(), 1, &d);
        break;
    case 2:
        e = unload(c->ebx & 0xFFFF, c->ebx & 0xFFFF ? 0 : ds_dx());
        break;
    default:
        c->eflags |= VF_CF;
        return;
    }
    R16(&c->eax) = (vu16)e;
    c->eflags &= ~VF_CF;
    if (e)
        c->eflags |= VF_CF;
}

/** @brief The control procedure. */
void __cdecl vxdldr_control(struct vregs *r)
{
    r->eflags &= ~VF_CF;
    if (r->eax == INIT_COMPLETE)
        running = 1;
}
