/**
 * @file serv.c
 * @brief IFSMGR.386: the services for other drivers: memory, waiting,
 * events, time, capitals, texts for errors, request blocks (ARCHITECTURE.md
 * 12.52).
 */
#include "ifs.h"

vu32 ticks(void)
{
    struct vregs r;
    r.eflags = 0;
    vmm_system_time(&r);
    return r.eax;
}

/* ---- memory ----
 * Also asked for at interrupt time, when the VMM's own heap must not be
 * used: pieces of it are cut up here, and new ones fetched when it can be. */

#define PIECE   0x10000                 /* so much of the VMM's at a time */
#define LARGE   0x4000                  /* from here on a piece of its own */
#define SPARE   0x6000                  /* so much is to be free for interrupts */
#define NPIECE  64
/** @brief Before each block; blocks follow one another up to one of size 0. */
struct block { vu32 size, used; };
#define FREE    0
#define USED    0x57363142
#define OWN     0x57363143              /* a piece of its own */
static struct { struct block *first; vu32 room; } pieces[NPIECE] = { 0 };
static vu32 npieces = 0;
static struct block *late = 0;          /* pieces of their own given back at interrupt time */
static vu32 (__cdecl *reclaimers[8])(vu32 size, vu32 r) = { 0 };
static vu32 nreclaim = 0;

/** @brief Can the VMM's heap be asked now? */
static int calm(void)
{
    struct vregs r;
    r.ecx = 1;
    r.eflags = 0;
    vmm_reenter_count(&r);
    return !r.ecx;
}

static int more(void)
{
    struct block *b, *end;
    vu32 f;
    if (npieces == NPIECE || !(b = (struct block *)_HeapAllocate(PIECE, 0)))
        return 0;
    b->size = PIECE - sizeof *b;
    b->used = FREE;
    end = (struct block *)((vu8 *)b + b->size);
    end->size = 0;
    end->used = USED;
    f = cli_();
    pieces[npieces].first = b;
    pieces[npieces].room = b->size;
    npieces++;
    sti_(f);
    return 1;
}

/** @brief Service 11h: memory for interrupt time is seen to. */
void __cdecl svc_fillheap(void)
{
    struct block *b;
    vu32 i, room = 0, f;
    if (!calm())
        return;
    for (;;) {
        f = cli_();
        if ((b = late) != 0)
            late = *(struct block **)(b + 1);
        sti_(f);
        if (!b)
            break;
        _HeapFree((vu32)b, 0);
    }
    for (i = 0; i < npieces; i++)
        room += pieces[i].room;
    if (room < SPARE)
        more();
}

/** @brief A block of the pieces: the first that is large enough. */
static struct block *cut(vu32 n)
{
    struct block *b, *x;
    vu32 i, f;
    for (i = 0; i < npieces; i++) {
        if (pieces[i].room < n)
            continue;
        f = cli_();
        for (b = pieces[i].first; b->size; b = (struct block *)((vu8 *)b + b->size)) {
            if (b->used != FREE)
                continue;
            while ((x = (struct block *)((vu8 *)b + b->size))->size && x->used == FREE)
                b->size += x->size;
            if (b->size < n)
                continue;
            if (b->size >= n + 32) {
                x = (struct block *)((vu8 *)b + n);
                x->size = b->size - n;
                x->used = FREE;
                b->size = n;
            }
            b->used = USED;
            pieces[i].room -= b->size;
            sti_(f);
            return b;
        }
        sti_(f);
    }
    return 0;
}

/** @brief Service 0Dh: n bytes. @return 0: there are not so many (now) */
void *__cdecl svc_getheap(vu32 n)
{
    struct block *b = 0;
    int quiet = calm();
    vu32 want = (n + sizeof *b + 7) & ~7u, i;
    if (n > 0x4000000)
        return 0;
    if (want < 24)
        want = 24;
    if (want >= LARGE && quiet) {
        b = (struct block *)_HeapAllocate(want, 0);
        if (b) {
            b->size = want;
            b->used = OWN;
        }
    }
    if (!b)
        b = cut(want);
    if (!b && quiet && want < PIECE - 64 && more())
        b = cut(want);
    if (!b && quiet) {                  /* others may have some to spare */
        vu32 k;
        for (i = 0; !b && i < nreclaim; i++)
            for (k = 0; !b && k < 16 && reclaimers[i](n, 0); k++)
                b = cut(want);
        if (!b)
            b = cut(want);
    }
    if (!b)
        return 0;
    zero(b + 1, b->size - sizeof *b);
    return b + 1;
}

/** @brief Service 0Eh: memory given back. What was not ours, or is given
 * back twice, is left alone. */
void *__cdecl svc_retheap(void *p)
{
    struct block *b = (struct block *)p - 1;
    vu32 i, f;
    if (!p)
        return p;
    if (b->used == OWN) {
        b->used = FREE;
        if (calm())
            _HeapFree((vu32)b, 0);
        else {
            f = cli_();
            *(struct block **)(b + 1) = late;
            late = b;
            sti_(f);
        }
        return p;
    }
    if (b->used != USED)
        return p;
    for (i = 0; i < npieces; i++)
        if (b >= pieces[i].first && (vu8 *)b < (vu8 *)pieces[i].first + PIECE) {
            f = cli_();
            b->used = FREE;
            pieces[i].room += b->size;
            sti_(f);
            break;
        }
    return p;
}
void *mem(vu32 n) { return svc_getheap(n); }
void memfree(void *p) { svc_retheap(p); }

/** @brief Service 0Ch: a procedure to be called when there is no memory left, with
 * the bytes wanted (and an address: Microsoft's, not known what of; 0 here).
 * Not 0 back: it gave some, and is asked again if that was not enough (VXX's
 * svcs). */
vu32 __cdecl svc_reclaim(vu32 (__cdecl *f)(vu32 size, vu32 r))
{
    if (nreclaim < sizeof reclaimers / sizeof reclaimers[0])
        reclaimers[nreclaim++] = f;
    return 0;
}

/* ---- request blocks ---- */

static struct call *calls = 0;

struct call *call_new(void)
{
    struct call *k;
    vu32 f = cli_();
    k = calls;
    if (k)
        calls = k->next;
    sti_(f);
    if (!k && !(k = (struct call *)mem(sizeof *k)))
        return 0;
    zero(&k->r, sizeof k->r);
    k->next = 0;
    k->taken = 1;
    k->c = 0;
    k->vol = 0;
    k->vm = 0;
    k->failed = 0;
    k->drive = D_UNC;
    k->a.text[0] = k->b.text[0] = 0;
    k->r.user = 1;
    k->r.sfn = 0xFF;
    return k;
}
void call_free(struct call *k)
{
    vu32 f = cli_();
    if (k->taken) {
        k->taken = 0;
        k->next = calls;
        calls = k;
    }
    sti_(f);
}
/** @brief Service 18h: a request block given back. @return its error */
vu32 __cdecl svc_freereq(ioreq *p)
{
    vu32 e = (vu32)(short)p->error;
    call_free((struct call *)p);
    return e;
}

/* ---- waiting ---- */

/** @brief Who waits for what; on his stack. sem 0: his semaphore is being made;
 * key 0: he has been woken meanwhile. */
struct waiter { struct waiter *next; void *volatile key; volatile vu32 sem; };
static struct waiter *waiting = 0;
static vu32 sems[32] = { 0 };           /* not in use */
static vu32 nsems = 0;

/** @brief A waiter leaves the list, if he is in it. Interrupts are off. */
static void leave(const struct waiter *w)
{
    struct waiter **pp;
    for (pp = &waiting; *pp && *pp != w; pp = &(*pp)->next) ;
    if (*pp)
        *pp = w->next;
}

/**
 * @brief Service 12h: waits until somebody wakes those who wait for key.
 *
 * The caller looked, with interrupts off, whether he must; so he is in the list
 * before anything lets them in. Making a semaphore does (when more wait at
 * once than ever before): what he waits for may be over by then
 * (ARCHITECTURE.md 12.52).
 */
vu32 __cdecl svc_block(void *key)
{
    struct waiter w, **pp;
    struct vregs r;
    vu32 f = cli_();
    w.key = key;
    w.next = 0;
    w.sem = nsems ? sems[--nsems] : 0;
    for (pp = &waiting; *pp; pp = &(*pp)->next) ;
    *pp = &w;
    r.eflags = 0;
    if (!w.sem) {
        r.ecx = 0;                      /* no tokens */
        vmm_create_sem(&r);
        cli_();
        if (r.eflags & VF_CF) {
            leave(&w);
            sti_(f);
            return 0;
        }
        w.sem = r.eax;
    }
    if (w.key) {
        r.eflags = 0;
        r.eax = w.sem;
        r.ecx = 1 | 4;                  /* interrupts are served meanwhile, and let in */
        vmm_wait_sem(&r);
        cli_();
        leave(&w);                      /* (he is not in it any more) */
    }
    if (nsems < sizeof sems / sizeof sems[0])
        sems[nsems++] = w.sem;
    sti_(f | VF_IF);
    return 0;
}

/** @brief Service 13h. */
vu32 __cdecl svc_wakeup(void *key)
{
    struct waiter **pp, *w;
    struct vregs r;
    vu32 f = cli_();
    for (pp = &waiting; (w = *pp) != 0; )
        if (w->key == key) {
            *pp = w->next;
            if (!w->sem) {
                w->key = 0;             /* (he does not wait yet) */
                continue;
            }
            r.eflags = 0;
            r.eax = w->sem;
            vmm_signal_sem(&r);
        } else
            pp = &w->next;
    sti_(f);
    return (vu32)key;
}

/** @brief Service 14h: the VM's interrupts and events have their turn. */
void __cdecl svc_yield(void)
{
    struct vregs r;
    r.eflags = 0;
    vmm_begin_nest_v86(&r);
    r.ebx = cur_vm();
    vmm_enable_ints(&r);
    vmm_resume_exec(&r);
    vmm_end_nest(&r);
}

/** @brief A procedure of a provider's: FFFFh back means that the request goes
 * on by itself; service 0Bh says when it is done. @return DOS's error */
vu32 ask_fs(ioreq *p, fsproc proc)
{
    vu32 e, f, t = debug > 1 ? ticks() : 0;
    e = proc(p) & 0xFFFF;
    if (e == 0xFFFF) {
        f = cli_();
        while (p->error == 0xFFFF) {
            svc_block(p);
            cli_();
        }
        sti_(f);
        e = p->error;
    }
    if (debug > 1) {                    /* what was asked, how long it took, the answer */
        dbg("IFS asked "); dbgx(p->ax); dbgx(p->flags); dbgx(ticks() - t); dbgx(e);
        if (p->path)
            dbg(p->path);
        dbg("\r\n");
    }
    return e;
}

/* ---- events: in the System VM ---- */

/** @brief Its time has come: it is called as an event. */
static void soon(struct event *e)
{
    struct vregs r;
    vu32 f = cli_();
    e->flags |= EV_QUEUED;
    r.eflags = 0;
    r.eax = 0x400000;                   /* Time_Critical_Boost */
    r.ebx = e->flags & EV_VM ? e->r8 : sys_vm;
    r.ecx = 1 | 8;                      /* interrupts on, never at once */
    r.edx = (vu32)e;
    r.esi = p_event;
    r.edi = 0;
    vmm_priority_event(&r);
    e->handle = r.esi;
    sti_(f);
}

/** @brief A time-out: EDX the event. */
void __cdecl event_timeout(struct vregs *r) { soon((struct event *)r->edx); }

void __cdecl event_run(struct vregs *r)
{
    struct event *e = (struct event *)r->edx;
    struct call *k = 0;
    e->handle = 0;
    if (e->flags & EV_REQUEST) {
        k = call_new();
        if (!k) {                       /* no memory: later */
            svc_sched(e, 100);
            return;
        }
        k->r.event = (vu32)e;
    }
    e->fn(e, k ? &k->r : 0);
}

/** @brief Service 16h. */
vu32 __cdecl svc_queue(struct event *e)
{
    soon(e);
    return e->handle;
}

/** @brief Service 15h: e in ms milliseconds, 0 soon. */
vu32 __cdecl svc_sched(struct event *e, vu32 ms)
{
    struct vregs r;
    vu32 f;
    if (!ms)
        return svc_queue(e);
    f = cli_();
    e->flags &= ~EV_QUEUED;
    r.eflags = 0;
    r.eax = ms;
    r.edx = (vu32)e;
    r.esi = p_timeout;
    vmm_time_out(&r);
    e->handle = r.esi;
    sti_(f);
    return ms;
}

/** @brief Service 17h: e is not to come. */
vu32 __cdecl svc_kill(struct event *e)
{
    struct vregs r;
    vu32 f = cli_(), h = e->handle;
    e->handle = 0;
    if (h) {
        r.eflags = 0;
        r.esi = h;
        r.ebx = e->flags & EV_VM ? e->r8 : sys_vm;
        if (e->flags & EV_QUEUED)
            vmm_cancel_event(&r);
        else
            vmm_cancel_time_out(&r);
    }
    sti_(f);
    return 0;
}

/** @brief Service 0Bh: a request that went on by itself is done. */
vu32 __cdecl svc_complete(ioreq *p)
{
    if (p->event)
        svc_queue((struct event *)p->event);
    else
        svc_wakeup(p);
    return 0;
}

/* ---- time ---- */

static vu32 base_ms = 0, base_secs = 0; /* ticks, and the seconds since 1970 then */
static const vu8 mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

/** @brief Service 6: seconds since 1970, DOS's time. @param ms the milliseconds */
vu32 __cdecl net_time(vu32 *ms)
{
    vu32 f = cli_(), n = (ticks() - base_ms) / 1000, t;
    base_ms += n * 1000;
    base_secs += n;
    *ms = ticks() - base_ms;
    if (*ms > 999)
        *ms = 999;
    t = base_secs;
    sti_(f);
    return t;
}
vu32 unix_time(vu32 y, vu32 m, vu32 d, vu32 secs)
{
    vu32 i, n = d - 1;
    for (i = 1970; i < y; i++)
        n += i % 4 ? 365 : 366;
    for (i = 0; i < m - 1; i++)
        n += mdays[i] + (i == 1 && y % 4 == 0);
    return n * 86400 + secs;
}
void clock_set(vu32 t)
{
    vu32 f = cli_();
    base_ms = ticks();
    base_secs = t;
    sti_(f);
}

/** @brief Service 7: now, DOS's date (high word) and time. */
vu32 __cdecl dos_time(void)
{
    static vu32 last = 0, packed = 0;
    vu32 ms, t = net_time(&ms), d = t / 86400, s = t % 86400, y = 1970, m = 0, n;
    if (t == last)
        return packed;
    for (;; y++) {
        n = y % 4 ? 365 : 366;
        if (d < n)
            break;
        d -= n;
    }
    for (;; m++) {
        n = mdays[m] + (m == 1 && y % 4 == 0);
        if (d < n)
            break;
        d -= n;
    }
    packed = y < 1980 ? 0x210000
        : (y - 1980) << 25 | (m + 1) << 21 | (d + 1) << 16 | s / 3600 << 11 | s / 60 % 60 << 5 | s % 60 / 2;
    last = t;
    return packed;
}

/* ---- letters ---- */

/** @brief What a character is in a file's name: 1 none that may be there,
 * else its capital. The upper half is DOS's (dos.c asks for it). */
vu8 upcase_table[256] = { 1 };

void serv_start(void)
{
    static const char bad[] = "\"+,:;<=>[]|";
    vu32 i;
    for (i = 0; i < 256; i++)
        upcase_table[i] = (vu8)(i < 0x20 ? i != 0 : i >= 'a' && i <= 'z' ? i - 32 : i);
    for (i = 0; bad[i]; i++)
        upcase_table[(vu8)bad[i]] = 1;
    upcase_table['/'] = '\\';
    svc_fillheap();
}

/** @brief Service 1Dh: a text in capitals; characters no name may have stay. */
char *__cdecl svc_upper(char *s)
{
    char *p;
    vu8 c;
    for (p = s; *p; p++) {
        c = upcase_table[(vu8)*p];
        if (c != 1)
            *p = (char)c;
    }
    return s;
}

/* ---- the words for errors ---- */

struct message { struct message *next; vu32 code; const char *text; };
static struct message *messages[2] = { 0, 0 };

/** @brief Service 28h: the words for an error (list 0) or a driver's name
 * (1). The last of a number counts; the text stays the caller's. */
vu32 __cdecl svc_message(const char *text, vu32 code, vu32 list)
{
    struct message *m;
    if (list > 1)
        return E_PARAM;
    for (m = messages[list]; m; m = m->next)
        if (m->code == code) {
            m->text = text;
            return 0;
        }
    if (!(m = (struct message *)mem(sizeof *m)))
        return E_NOMEM;
    m->code = code;
    m->text = text;
    m->next = messages[list];
    messages[list] = m;
    return 0;
}

/** @brief Service 29h. */
const char *__cdecl svc_find_message(vu32 code, vu32 list)
{
    struct message *m;
    if (list < 2)
        for (m = messages[list]; m; m = m->next)
            if (m->code == code)
                return m->text;
    return 0;
}
