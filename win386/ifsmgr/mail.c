/**
 * @file mail.c
 * @brief IFSMGR.386: this computer's mailslots (ARCHITECTURE.md 12.52):
 * drivers' (services 19h, 1Bh), whose messages go to a procedure, and
 * programs' (INT 21h AX=5F4Dh to 5F52h), which are read. Messages for other
 * computers go to the mailslot providers (service 3).
 *
 * A program gives a buffer for its mailslot; its messages are kept here all
 * the same, no more of them than would fit into the buffer.
 */
#include "ifs.h"

/** @brief A message that waits to be read. */
struct letter {
    struct letter *next;
    vu32 n;
    vu8 d[1];
};
struct slot {
    struct slot *next;
    vu32 (__cdecl *fn)(const void *d, vu32 n, vu32 lana, const void *from, vu32 addr);  /* a driver's; 0 */
    vu32 handle, vm, psp;
    vu32 largest, room;                 /* bytes: a message, all of them */
    vu32 count, readers;
    struct letter *first;
    char name[1];
};
static struct slot *slots = 0;
static fsproc providers[4] = { 0 };
static vu32 nmail = 0, last_handle = 0;

/** @brief Service 3: a mailslot provider. @return its number, or -1 */
vu32 __cdecl svc_register_mail(fsproc f, vu32 version)
{
    if (version != 0x16 || nmail == 4)
        return ERR_PROVIDER;
    providers[nmail] = f;
    return nmail++;
}

/** @brief All providers are asked, until one has done it.
 * @return the last one's error */
static vu32 ask(ioreq *p, int all)
{
    vu32 i, e = E_NOSERVER;
    for (i = 0; i < nmail; i++) {
        p->error = 0;
        e = ask_fs(p, providers[i]);
        if (!e && !all)
            break;
    }
    return e;
}

/** @brief A mailslot by its name, as it is written if there is one. */
static struct slot *find(const char *name)
{
    struct slot *s;
    vu32 i;
    for (s = slots; s; s = s->next) {
        for (i = 0; s->name[i] && s->name[i] == name[i]; i++) ;
        if (s->name[i] == name[i])
            return s;
    }
    for (s = slots; s && !same(s->name, name); s = s->next) ;
    return s;
}

static struct slot *make(const char *name)
{
    struct slot *s = (struct slot *)mem(sizeof *s + len(name));
    if (s) {
        copy(s->name, name, len(name) + 1);
        s->handle = ++last_handle & 0x7FFF;
        if (!s->handle)
            s->handle = ++last_handle & 0x7FFF;
    }
    return s;
}

/** @brief The providers hear of a slot made (0) or removed (1), and how many
 * there are then: Microsoft's VREDIR listens on the network while there is one. */
static void tell(struct call *k, struct slot *s, vu32 what)
{
    struct call *own = k ? 0 : call_new();
    struct slot *o;
    ioreq *p;
    vu32 n = 0;
    if (!k && !(k = own))
        return;
    for (o = slots; o; o = o->next)
        n++;
    p = &k->r;
    p->options = (vu16)(what ? n - 1 : n);
    p->flags = (vu8)what;
    p->path = s->name;
    p->fh = (vu32)s;
    p->len = s->room;
    p->pos = s->largest;
    ask(p, 1);
    if (own)
        call_free(own);
}

/** @brief Service 19h: a driver's mailslot. @param handle 0 goes there */
vu32 __cdecl svc_make_mailslot(void *fn, const char *name, vu32 *handle)
{
    struct slot *s = find(name);
    if (s && s->fn && len(name) == len(s->name)) {
        vu32 i;
        for (i = 0; name[i] && name[i] == s->name[i]; i++) ;
        if (!name[i])                   /* (one written otherwise is another) */
            return E_THERE;
    }
    if (!(s = make(name)))
        return E_NOMEM;
    s->fn = (vu32 (__cdecl *)(const void *, vu32, vu32, const void *, vu32))fn;
    s->next = slots;
    slots = s;
    *handle = 0;
    tell(0, s, 0);
    return 0;
}

/** @brief Service 1Bh: a message for a mailslot here (its name without
 * \\MAILSLOT\\). @param n its length, a word @param lana where it came in, a
 * byte @param from its sender's name @param addr its address over IPX
 * @return DOS's error, or what the driver's procedure says */
vu32 __cdecl svc_write_mailslot(const char *name, const void *d, vu32 n, vu32 lana, const void *from, vu32 addr)
{
    struct slot *s = find(name);
    struct letter *l, **pp;
    n &= 0xFFFF;
    if (debug > 1) {
        dbg("IFS mail "); dbgx(n); dbgx(lana); dbg(name); dbg("\r\n");
    }
    if (!s)
        return E_NOFILE;
    if (s->fn)
        return s->fn(d, n, lana & 0xFF, from, addr);
    if (n + 2 > s->room)
        return E_TIMEOUT;
    if (!(l = (struct letter *)mem(sizeof *l + n)))
        return E_NOMEM;
    l->n = n;
    copy(l->d, d, n);
    for (pp = &s->first; *pp; pp = &(*pp)->next) ;
    *pp = l;
    s->room -= n + 2;
    s->count++;
    svc_wakeup(s);
    return 0;
}

static void drop_first(struct slot *s)
{
    struct letter *l = s->first;
    s->first = l->next;
    s->room += l->n + 2;
    s->count--;
    memfree(l);
}

static void drop(struct slot *s)
{
    struct slot **pp;
    for (pp = &slots; *pp && *pp != s; pp = &(*pp)->next) ;
    if (*pp)
        *pp = s->next;
    s->handle = 0;
    svc_wakeup(s);                      /* who reads finds it gone */
    while (s->readers)
        svc_block(&s->readers);
    while (s->first)
        drop_first(s);
    memfree(s);
}

void mail_process_end(vu32 vm, vu32 psp)
{
    struct slot *s;
again:
    for (s = slots; s; s = s->next)
        if (!s->fn && s->handle && s->vm == vm && (!psp || s->psp == psp)) {
            tell(0, s, 1);
            drop(s);
            goto again;
        }
}

static void __cdecl time_over(struct event *e, ioreq *p)
{
    struct slot *s = (struct slot *)e->ctx;
    (void)p;
    e->ctx = 0;
    svc_wakeup(s);
}

/** @brief A program reads (take 1) or looks at the first message.
 * @param ms how long to wait for one, -1 for ever */
static int read(struct call *k, struct slot *s, int take, vu32 ms)
{
    struct client_regs *c = k->c;
    struct event e;
    vu32 f, n;
    char *to = pointer(k, c->es, c->edi);
    if (!s->first && ms) {
        zero(&e, sizeof e);
        e.fn = time_over;
        e.ctx = s;
        if (ms != 0xFFFFFFFF)
            svc_sched(&e, ms);
        s->readers++;
        f = cli_();
        while (!s->first && e.ctx && s->handle)
            svc_block(s), cli_();
        sti_(f);
        svc_kill(&e);
        s->readers--;
        if (!s->handle) {
            svc_wakeup(&s->readers);
            return fail(k, E_HANDLE);
        }
    }
    if (!s->first)
        return fail(k, E_TIMEOUT);
    n = s->first->n;
    if (n > s->largest)                 /* (it stays, with Microsoft's too) */
        return fail(k, E_LONGMAIL);
    copy(to, s->first->d, n);
    if (take)
        drop_first(s);
    R16(&c->eax) = (vu16)n;
    R16(&c->ecx) = (vu16)(s->first ? s->first->n : 0);  /* the next one's */
    R16(&c->edx) = 0;
    return good(k);
}

/** @brief What follows MAILSLOT\ in a name (a \ before it or not), 0 if it does
 * not begin so. */
static char *here(char *name)
{
    static const char start[] = "MAILSLOT\\";
    vu32 i;
    if (*name == '\\')
        name++;
    for (i = 0; start[i]; i++)
        if (name[i] != start[i])
            return 0;
    return name[i] ? name + i : 0;
}

/** @brief INT 21h AX=5F4Dh to 5F52h. @return 1 (done, with an error or not) */
int mail_call(struct call *k, vu32 al)
{
    struct client_regs *c = k->c;
    struct slot *s = 0;
    char *name = k->a.text;
    vu32 psp = sda_psp(k->vm), e, i;
    const char *from;
    if (al == 0x4D || al == 0x52) {     /* a name */
        from = pointer(k, c->ds, c->esi);
        for (i = 0; i < sizeof k->a.text - 1 && from[i]; i++)
            name[i] = from[i] == '/' ? '\\' : from[i];
        name[i] = 0;
        svc_upper(name);
    } else {
        for (s = slots; s; s = s->next)
            if (!s->fn && s->handle && s->handle == (c->ebx & 0xFFFF) && s->vm == k->vm)
                break;
        if (!s)
            return fail(k, E_HANDLE);
    }
    switch (al) {
    case 0x4D:                          /* made: BX the longest message, CX the buffer's size */
        if (!(name = here(name)))
            return fail(k, E_NOPATH);
        if (find(name))
            return fail(k, E_THERE);
        if (!(c->ebx & 0xFFFF) || (c->ebx & 0xFFFF) >= (c->ecx & 0xFFFF))
            return fail(k, E_PARAM);
        if (!(s = make(name)))
            return fail(k, E_NOMEM);
        s->vm = k->vm;
        s->psp = psp;
        s->largest = c->ebx & 0xFFFF;
        s->room = (c->ecx & 0xFFFF) - 1;
        s->next = slots;
        slots = s;
        tell(k, s, 0);
        R16(&c->eax) = (vu16)s->handle;
        return good(k);
    case 0x4E:
        tell(k, s, 1);
        drop(s);
        return good(k);
    case 0x4F: {                        /* what is in it */
        vu32 all = s->room;
        struct letter *l;
        for (l = s->first; l; l = l->next)
            all += l->n + 2;
        R16(&c->eax) = (vu16)s->largest;
        R16(&c->ebx) = (vu16)all;
        R16(&c->ecx) = (vu16)(s->first ? s->first->n : 0);
        R16(&c->edx) = 0;
        R16(&c->esi) = (vu16)s->count;
        return good(k);
    }
    case 0x50:
        return read(k, s, 1, (c->edx & 0xFFFF) << 16 | c->ecx & 0xFFFF);
    case 0x51:
        return read(k, s, 0, 0);
    }
    /* 52h, a message: ES:DI the time it may take, where it is */
    {
        vu8 *d = (vu8 *)pointer(k, c->es, c->edi);
        ioreq *p = &k->r;
        vu32 n = c->ecx & 0xFFFF, at = R32(d + 4);
        const char *text = pointer(k, at >> 16, at & 0xFFFF);
        if (name[0] == '\\' && name[1] == '\\') {
            for (i = 2; name[i] && name[i] != '\\'; i++) ;
            p->len = i - 2;
            p->flags = 2;
            p->path = name;
            p->aux1 = (vu32)k->b.text;
            p->data = (vu8 *)text;
            p->options = (vu16)c->edx;
            p->pos = n;
            p->aux2 = R32(d);
            e = ask(p, 0);
        } else
            e = (name = here(name)) != 0 ? svc_write_mailslot(name, text, n, 0, 0, 0) : E_NOPATH;
        return e ? fail(k, e) : good(k);
    }
}
