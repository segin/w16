/**
 * @file data.c
 * @brief Formats and who wants to hear of changes: the enumerators of both, the
 *        two advise holders, and the formats a class has in the registration
 *        database.
 */
#include "o2.h"

#define OLE_GUID(n) { n, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } }
const GUID iid_data = OLE_GUID(0x10E);
#define A_NODATA        1L              /* ADVF_ */
#define A_PRIMEFIRST    2L
#define A_ONLYONCE      4L
#define A_DATAONSTOP    0x40L

/**
 * @brief Copies a target device.
 * @param ptd the target device, or 0
 * @param ctx whose memory the copy is to be in: 1 the task's, 2 shared
 * @return the copy, or 0
 */
BYTE FAR *device_copy(const BYTE FAR *ptd, DWORD ctx)
{
    BYTE FAR *p;
    DWORD n;
    if (!ptd)
        return 0;
    n = *(const DWORD FAR *)ptd;
    p = n < 0xFFF0L ? (BYTE FAR *)COMEMALLOC(n, ctx, 0) : 0;
    if (p)
        hmemcpy(p, ptd, n);
    return p;
}

/**
 * @brief Do two formats ask for the same data?
 * @param a the one
 * @param b the other
 * @return TRUE when they do
 */
BOOL fmt_same(const FMT FAR *a, const FMT FAR *b)
{
    DWORD i, n;
    if (a->cf != b->cf || a->aspect != b->aspect || a->lindex != b->lindex || a->tymed != b->tymed || !a->ptd != !b->ptd)
        return FALSE;
    if (!a->ptd)
        return TRUE;
    n = *(const DWORD FAR *)a->ptd;
    for (i = 0; i < n && i < 0xFFF0L; i++)
        if (a->ptd[(WORD)i] != b->ptd[(WORD)i])
            return FALSE;
    return TRUE;
}

/* ---- IEnumFORMATETC and IEnumSTATDATA: a list of their own ---- */

typedef struct LIST {
    const void FAR *v;
    DWORD refs;
    BOOL  advice;                       /* ADVICEs, not FMTs */
    BOOL  bad;                          /* behind the last comes something that cannot be read */
    WORD  n, at;
    ADVICE FAR *e;                      /* of a format's only f counts */
} LIST;
static const void FAR *const list_v[7];

/**
 * @brief Copies an entry, with what it points to.
 * @param to receives the copy, whose device the receiver frees and whose sink it
 *         releases
 * @param from the entry
 * @return FALSE when there is no memory
 */
static BOOL entry_copy(ADVICE FAR *to, const ADVICE FAR *from)
{
    *to = *from;
    to->f.ptd = device_copy(from->f.ptd, CTX_TASK);
    if (from->f.ptd && !to->f.ptd)
        return FALSE;
    if (to->sink)
        ADDREF(to->sink);
    return TRUE;
}

/**
 * @brief Frees what an entry points to.
 * @param e the entry
 */
static void entry_drop(ADVICE FAR *e)
{
    task_free(e->f.ptd);
    if (e->sink)
        RELEASE(e->sink);
}

/**
 * @brief QueryInterface of both enumerators.
 * @param l the enumerator
 * @param iid the interface asked for
 * @param pp receives the enumerator, counted once more, or 0
 * @return OK, E_NOIFACE or E_ARG
 */
static HRES METHOD l_query(LIST FAR *l, RGUID iid, void FAR * FAR *pp)
{
    GUID g = iid_unknown;
    OUT0(pp);
    g.d1 = l->advice ? 0x105 : 0x103;
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, &g))
        return E_NOIFACE;
    l->refs++;
    *pp = l;
    return OK;
}

/**
 * @brief AddRef of both enumerators.
 * @param l the enumerator
 * @return the new count
 */
static DWORD METHOD l_addref(LIST FAR *l)
{
    return ++l->refs;
}

/**
 * @brief Release of both enumerators: with the last one the list goes.
 * @param l the enumerator
 * @return the new count
 */
static DWORD METHOD l_release(LIST FAR *l)
{
    DWORD n = --l->refs;
    WORD i;
    if (!n) {
        for (i = 0; i < l->n; i++)
            entry_drop(&l->e[i]);
        task_free(l->e);
        task_free(l);
    }
    return n;
}

/**
 * @brief Next of both enumerators.
 * @param l the enumerator
 * @param count how many entries are wanted
 * @param out receives them; the caller frees each one's target device and
 *         releases its sink
 * @param got receives how many there were; may be 0
 * @return OK, NO (S_FALSE) when there were fewer, E_BADVALUE when the next one in
 *         the registration database cannot be read, E_ARG or E_MEMORY
 */
static HRES METHOD l_next(LIST FAR *l, DWORD count, void FAR *out, DWORD FAR *got)
{
    WORD size = l->advice ? sizeof(ADVICE) : sizeof(FMT);
    ADVICE a;
    DWORD k = 0;
    HRES h = OK;
    if (got)
        *got = 0;
    if (count > 0x7FF || (count && !WPTR(out, count * size)))
        return E_ARG;
    for (; k < count; k++) {
        if (l->at >= l->n) {
            h = l->bad ? E_BADVALUE : NO;
            break;
        }
        if (!entry_copy(&a, &l->e[l->at])) {
            h = E_MEMORY;
            break;
        }
        l->at++;
        hmemcpy((BYTE FAR *)out + (WORD)k * size, &a, size);
    }
    if (got)
        *got = k;
    return h;
}

/**
 * @brief Skip of both enumerators.
 * @param l the enumerator
 * @param count how many entries to leave out
 * @return OK, or NO (S_FALSE) when there were fewer
 */
static HRES METHOD l_skip(LIST FAR *l, DWORD count)
{
    if (count > (DWORD)(l->n - l->at)) {
        l->at = l->n;
        return NO;
    }
    l->at += (WORD)count;
    return OK;
}

/**
 * @brief Reset of both enumerators: begins again with the first entry.
 * @param l the enumerator
 * @return OK
 */
static HRES METHOD l_reset(LIST FAR *l)
{
    l->at = 0;
    return OK;
}

/**
 * @brief Makes an enumerator.
 * @param e the entries, which are copied; 0 for an empty list the caller fills in
 * @param n how many
 * @param advice TRUE for an IEnumSTATDATA, FALSE for an IEnumFORMATETC
 * @param pp receives the enumerator, with one reference, or 0
 * @return OK or E_MEMORY
 */
static HRES list_new(const ADVICE FAR *e, WORD n, BOOL advice, LIST FAR * FAR *pp)
{
    LIST FAR *l = (LIST FAR *)task_new(sizeof *l);
    *pp = 0;
    if (!l)
        return E_MEMORY;
    l->v = list_v;
    l->refs = 1;
    l->advice = advice;
    l->e = (ADVICE FAR *)task_new((n + 1) * sizeof *e);
    if (!l->e) {
        task_free(l);
        return E_MEMORY;
    }
    for (; e && l->n < n; l->n++)
        if (!entry_copy(&l->e[l->n], &e[l->n])) {
            l_release(l);
            return E_MEMORY;
        }
    *pp = l;
    return OK;
}

/**
 * @brief Clone of both enumerators: another one at the same place.
 * @param l the enumerator
 * @param pp receives the new one, or 0
 * @return OK, E_ARG or E_MEMORY
 */
static HRES METHOD l_clone(LIST FAR *l, LIST FAR * FAR *pp)
{
    OUT0(pp);
    TRY(list_new(l->e, l->n, l->advice, pp));
    (*pp)->at = l->at;
    (*pp)->bad = l->bad;
    return OK;
}
#define F(f) ((const void FAR *)(f))
static const void FAR *const list_v[7] = {
    F(l_query), F(l_addref), F(l_release), F(l_next), F(l_skip), F(l_reset), F(l_clone)
};

/**
 * @brief Makes an enumerator of formats.
 * @param f the formats, which are copied
 * @param n how many
 * @param bad TRUE when something that cannot be read comes behind them
 * @param pp receives the enumerator, counted for the caller, or 0
 * @return OK or E_MEMORY
 */
HRES fmts_new(const FMT FAR *f, WORD n, BOOL bad, ENUMFMT FAR * FAR *pp)
{
    LIST FAR *l;
    HRES h = list_new(0, n, FALSE, &l);
    *pp = 0;
    if (BAD(h))
        return h;
    for (; l->n < n; l->n++) {
        l->e[l->n].f = f[l->n];
        l->e[l->n].f.ptd = device_copy(f[l->n].ptd, CTX_TASK);
    }
    l->bad = bad;
    *pp = (ENUMFMT FAR *)l;
    return OK;
}

/* ---- IOleAdviseHolder: numbers are places, used again ---- */

#define MORE 5
typedef struct OHOLD {
    const void FAR *v;
    DWORD refs;
    WORD  n;
    SINK FAR * FAR *sink;
} OHOLD;

/**
 * @brief IOleAdviseHolder's QueryInterface.
 * @param h the holder
 * @param iid the interface asked for
 * @param pp receives the holder, counted once more, or 0
 * @return OK, E_NOIFACE or E_ARG
 */
static HRES METHOD o_query(OHOLD FAR *h, RGUID iid, void FAR * FAR *pp)
{
    GUID g = iid_unknown;
    OUT0(pp);
    g.d1 = 0x111;
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, &g))
        return E_NOIFACE;
    h->refs++;
    *pp = h;
    return OK;
}

/**
 * @brief IOleAdviseHolder's AddRef.
 * @param h the holder
 * @return the new count
 */
static DWORD METHOD o_addref(OHOLD FAR *h)
{
    return ++h->refs;
}

/**
 * @brief IOleAdviseHolder's Release: with the last one all sinks are released.
 * @param h the holder
 * @return the new count
 */
static DWORD METHOD o_release(OHOLD FAR *h)
{
    DWORD n = --h->refs;
    WORD i;
    if (!n) {
        for (i = 0; i < h->n; i++)
            if (h->sink[i])
                RELEASE(h->sink[i]);
        task_free(h->sink);
        task_free(h);
    }
    return n;
}

/**
 * @brief IOleAdviseHolder's Advise. Sinks whose program is gone are let go of on
 * the way.
 * @param h the holder
 * @param s the sink, which is counted; the same one can come several times
 * @param number receives the connection's number, the lowest that is free
 * @return OK, E_ARG or E_MEMORY
 */
static HRES METHOD o_advise(OHOLD FAR *h, SINK FAR *s, DWORD FAR *number)
{
    SINK FAR * FAR *more, FAR *gone;
    WORD i, at;
    if (!VALID(s) || !WPTR(number, 4))
        return E_ARG;
    for (i = 0; i < h->n; i++)
        if (h->sink[i] && !COISHANDLERCONNECTED(h->sink[i])) {
            gone = h->sink[i];
            h->sink[i] = 0;
            RELEASE(gone);
        }
    for (at = 0; at < h->n && h->sink[at]; at++) ;
    if (at == h->n) {
        if (h->n > 0x3000)
            return E_MEMORY;
        more = (SINK FAR * FAR *)task_new((h->n + MORE) * sizeof *more);
        if (!more)
            return E_MEMORY;
        for (i = 0; i < h->n; i++)
            more[i] = h->sink[i];
        task_free(h->sink);
        h->sink = more;
        h->n += MORE;
    }
    h->sink[at] = s;
    ADDREF(s);
    *number = at + 1;
    return OK;
}

/**
 * @brief IOleAdviseHolder's Unadvise.
 * @param h the holder
 * @param number the connection's number
 * @return OK, or E_NOCONNECTION when there is none of this number
 */
static HRES METHOD o_unadvise(OHOLD FAR *h, DWORD number)
{
    SINK FAR *s;
    if (!number || number > h->n || !h->sink[(WORD)number - 1])
        return E_NOCONNECTION;
    s = h->sink[(WORD)number - 1];
    h->sink[(WORD)number - 1] = 0;
    RELEASE(s);
    return OK;
}

/**
 * @brief IOleAdviseHolder's EnumAdvise, which Microsoft's library does not have
 * either.
 * @param h the holder, not used
 * @param pp receives 0
 * @return E_NOTIMPL
 */
static HRES METHOD o_enum(OHOLD FAR *h, void FAR * FAR *pp)
{
    (void)h;
    OUT0(pp);
    return E_NOTIMPL;
}

/**
 * @brief Tells all sinks that are connected when it begins, in the order of their
 * numbers. One that is disconnected meanwhile is not told.
 * @param h the holder
 * @param what 0 a new name, 1 saved, 2 closed
 * @param m the new name
 */
static void tell(OHOLD FAR *h, int what, IMON FAR *m)
{
    WORD i, n = h->n;
    SINK FAR *s;
    h->refs++;
    for (i = 0; i < n && i < h->n; i++) {
        s = h->sink[i];
        if (!s)
            continue;
        ADDREF(s);
        if (!what)
            s->v->OnRename(s, m);
        else if (what == 1)
            s->v->OnSave(s);
        else
            s->v->OnClose(s);
        RELEASE(s);
    }
    o_release(h);
}

/**
 * @brief IOleAdviseHolder's SendOnRename.
 * @param h the holder
 * @param m the object's new moniker
 * @return OK or E_ARG
 */
static HRES METHOD o_renamed(OHOLD FAR *h, IMON FAR *m)
{
    if (!VALID(m))
        return E_ARG;
    tell(h, 0, m);
    return OK;
}

/**
 * @brief IOleAdviseHolder's SendOnSave.
 * @param h the holder
 * @return OK
 */
static HRES METHOD o_saved(OHOLD FAR *h)
{
    tell(h, 1, 0);
    return OK;
}

/**
 * @brief IOleAdviseHolder's SendOnClose.
 * @param h the holder
 * @return OK
 */
static HRES METHOD o_closed(OHOLD FAR *h)
{
    tell(h, 2, 0);
    return OK;
}
static const void FAR *const ohold_v[9] = {
    F(o_query), F(o_addref), F(o_release), F(o_advise), F(o_unadvise), F(o_enum), F(o_renamed), F(o_saved), F(o_closed)
};

/**
 * @brief OLE2.38, CreateOleAdviseHolder: keeps an object's sinks for it, and
 * tells them.
 * @param pp receives the holder, counted for the caller, or 0
 * @return OK, E_ARG or E_MEMORY
 */
HRES API CREATEOLEADVISEHOLDER(void FAR * FAR *pp)
{
    OHOLD FAR *h;
    OUT0(pp);
    h = (OHOLD FAR *)task_new(sizeof *h);
    if (!h)
        return E_MEMORY;
    h->v = ohold_v;
    h->refs = 1;
    *pp = h;
    return OK;
}

/* ---- IDataAdviseHolder: numbers are never used again ---- */

typedef struct WANT {                   /* a connection */
    struct WANT FAR *next;
    ADVICE a;
} WANT;
typedef struct DHOLD {
    const void FAR *v;
    DWORD refs, last;                   /* last: the number given last */
    WANT FAR *first;                    /* in the order of their numbers */
} DHOLD;

/**
 * @brief IDataAdviseHolder's QueryInterface.
 * @param h the holder
 * @param iid the interface asked for
 * @param pp receives the holder, counted once more, or 0
 * @return OK, E_NOIFACE or E_ARG
 */
static HRES METHOD d_query(DHOLD FAR *h, RGUID iid, void FAR * FAR *pp)
{
    GUID g = iid_unknown;
    OUT0(pp);
    g.d1 = 0x110;
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, &g))
        return E_NOIFACE;
    h->refs++;
    *pp = h;
    return OK;
}

/**
 * @brief IDataAdviseHolder's AddRef.
 * @param h the holder
 * @return the new count
 */
static DWORD METHOD d_addref(DHOLD FAR *h)
{
    return ++h->refs;
}

/**
 * @brief Takes a connection out and frees it.
 * @param p the place that points to it
 */
static void want_drop(WANT FAR * FAR *p)
{
    WANT FAR *w = *p;
    *p = w->next;
    entry_drop(&w->a);
    task_free(w);
}

/**
 * @brief IDataAdviseHolder's Release: with the last one all sinks are released.
 * @param h the holder
 * @return the new count
 */
static DWORD METHOD d_release(DHOLD FAR *h)
{
    DWORD n = --h->refs;
    if (!n) {
        while (h->first)
            want_drop(&h->first);
        task_free(h);
    }
    return n;
}

/**
 * @brief IDataAdviseHolder's Advise.
 * @param h the holder
 * @param d the object, for ADVF_PRIMEFIRST; or 0
 * @param f the format that is wanted
 * @param advf ADVF_; all are taken
 * @param s the sink, which is counted
 * @param number receives the connection's number; left as it is when
 *         ADVF_PRIMEFIRST with ADVF_ONLYONCE has done all there is to do
 * @return OK, E_ARG, E_LINDEX when it is not for the whole, or E_MEMORY
 */
static HRES METHOD d_advise(DHOLD FAR *h, DATA FAR *d, FMT FAR *f, DWORD advf, SINK FAR *s, DWORD FAR *number)
{
    WANT FAR *w, FAR * FAR *p;
    MEDIUM m;
    if ((d && !VALID(d)) || !RPTR(f, sizeof *f) || !VALID(s))
        return E_ARG;
    if (f->lindex != -1)
        return E_LINDEX;
    if ((advf & A_PRIMEFIRST) && d) {
        m.tymed = 0;
        m.u.p = m.owner = 0;
        if ((advf & A_NODATA) || d->v->GetData(d, f, &m) == OK) {
            s->v->OnDataChange(s, f, &m);
            RELEASESTGMEDIUM(&m);
        }
        if (advf & A_ONLYONCE)
            return OK;
    }
    w = (WANT FAR *)task_new(sizeof *w);
    if (!w)
        return E_MEMORY;
    w->a.f = *f;
    w->a.f.ptd = device_copy(f->ptd, CTX_TASK);
    w->a.advf = advf & ~A_PRIMEFIRST;
    w->a.sink = s;
    ADDREF(s);
    w->a.number = ++h->last;
    for (p = &h->first; *p; p = &(*p)->next) ;
    *p = w;
    if (WPTR(number, 4))
        *number = w->a.number;
    return OK;
}

/**
 * @brief IDataAdviseHolder's Unadvise.
 * @param h the holder
 * @param number the connection's number
 * @return OK, or E_NOCONNECTION when there is none of this number
 */
static HRES METHOD d_unadvise(DHOLD FAR *h, DWORD number)
{
    WANT FAR * FAR *p;
    for (p = &h->first; *p; p = &(*p)->next)
        if ((*p)->a.number == number) {
            want_drop(p);
            return OK;
        }
    return E_NOCONNECTION;
}

/**
 * @brief IDataAdviseHolder's EnumAdvise: the connections there are now.
 * @param h the holder
 * @param pp receives the enumerator, or 0
 * @return OK, E_ARG or E_MEMORY
 */
static HRES METHOD d_enum(DHOLD FAR *h, LIST FAR * FAR *pp)
{
    WANT FAR *w;
    LIST FAR *l;
    WORD n = 0;
    HRES r;
    OUT0(pp);
    for (w = h->first; w; w = w->next)
        n++;
    r = list_new(0, n, TRUE, &l);
    if (BAD(r))
        return r;
    for (w = h->first; w; w = w->next, l->n++)
        if (!entry_copy(&l->e[l->n], &w->a)) {
            l_release(l);
            return E_MEMORY;
        }
    *pp = l;
    return OK;
}

/** Data that have been fetched for one sink and do for others, too. */
typedef struct HAVE {
    struct HAVE FAR *next;
    FMT    f;
    MEDIUM m;
} HAVE;

/**
 * @brief Gets data for a sink, once for all that want the same.
 * @param have the list of what has been fetched
 * @param d the object
 * @param f the format
 * @return the medium, which stays the list's; an empty one when the object does
 *         not give the data
 */
static MEDIUM FAR *fetch(HAVE FAR * FAR *have, DATA FAR *d, const FMT FAR *f)
{
    static MEDIUM none;
    HAVE FAR *x;
    for (x = *have; x; x = x->next)
        if (fmt_same(&x->f, f))
            return &x->m;
    none.tymed = 0;
    none.u.p = none.owner = 0;
    x = (HAVE FAR *)task_new(sizeof *x);
    if (!x)
        return &none;
    x->f = *f;
    x->f.ptd = device_copy(f->ptd, CTX_TASK);
    if (d->v->GetData(d, &x->f, &x->m) != OK) {
        x->m.tymed = 0;
        x->m.u.p = x->m.owner = 0;
    }
    x->next = *have;
    *have = x;
    return &x->m;
}

/**
 * @brief IDataAdviseHolder's SendOnDataChange: tells all sinks that the data have
 * changed, with the data unless they do not want them.
 * @param h the holder
 * @param d the object
 * @param reserved not looked at
 * @param advf ADVF_DATAONSTOP when the object is about to stop: then those are
 *         told, with data, who asked for that, and no others
 * @return OK or E_ARG
 */
static HRES METHOD d_send(DHOLD FAR *h, DATA FAR *d, DWORD reserved, DWORD advf)
{
    HAVE FAR *have = 0, FAR *x;
    WANT FAR *w;
    SINK FAR *s;
    MEDIUM none;
    FMT f;
    DWORD at = 0, flags, last = h->last;
    BOOL stop = (advf & A_DATAONSTOP) != 0;
    (void)reserved;
    if (!VALID(d))
        return E_ARG;
    h->refs++;
    /* (by their numbers: a sink may take itself or others out) */
    for (;;) {
        for (w = h->first; w && w->a.number <= at; w = w->next) ;
        if (!w || w->a.number > last)
            break;
        at = w->a.number;
        flags = w->a.advf;
        if (stop != ((flags & A_DATAONSTOP) != 0) && (stop || !(flags & A_NODATA)))
            continue;
        s = w->a.sink;
        ADDREF(s);
        f = w->a.f;
        f.ptd = device_copy(w->a.f.ptd, CTX_TASK);
        none.tymed = 0;
        none.u.p = none.owner = 0;
        s->v->OnDataChange(s, &f, !stop && (flags & A_NODATA) ? &none : fetch(&have, d, &f));
        task_free(f.ptd);
        RELEASE(s);
        if (flags & A_ONLYONCE)
            d_unadvise(h, at);
    }
    while ((x = have) != 0) {
        have = x->next;
        RELEASESTGMEDIUM(&x->m);
        task_free(x->f.ptd);
        task_free(x);
    }
    d_release(h);
    return OK;
}
static const void FAR *const dhold_v[7] = {
    F(d_query), F(d_addref), F(d_release), F(d_advise), F(d_unadvise), F(d_enum), F(d_send)
};

/**
 * @brief OLE2.39, CreateDataAdviseHolder: keeps a data object's sinks for it, and
 * tells them.
 * @param pp receives the holder, counted for the caller, or 0
 * @return OK, E_ARG or E_MEMORY
 */
HRES API CREATEDATAADVISEHOLDER(void FAR * FAR *pp)
{
    DHOLD FAR *h;
    OUT0(pp);
    h = (DHOLD FAR *)task_new(sizeof *h);
    if (!h)
        return E_MEMORY;
    h->v = dhold_v;
    h->refs = 1;
    *pp = h;
    return OK;
}

/* ---- a class's formats ---- */

/**
 * @brief Takes the next field of an entry, up to a comma.
 * @param p the place in the text, which goes on behind the comma
 * @return the field, ended with a NUL, or 0 when there is none
 */
static LPSTR field(LPSTR FAR *p)
{
    LPSTR s = *p, e;
    if (!s || !*s)
        return 0;
    for (e = s; *e && *e != ','; e = AnsiNext(e)) ;
    *p = *e ? e + 1 : e;
    *e = 0;
    return s;
}

/**
 * @brief Reads a decimal number.
 * @param s the text, or 0
 * @return the number; 0 when there is none
 */
static long number(LPCSTR s)
{
    long n = 0;
    BOOL neg;
    while (s && *s == ' ')
        s++;
    if (!s)
        return 0;
    neg = *s == '-';
    for (s += neg; *s >= '0' && *s <= '9'; s++)
        n = n * 10 + *s - '0';
    return neg ? -n : n;
}

#define FORMATS 64                      /* as many as anybody has */

/**
 * @brief OLE2.91, OleRegEnumFormatEtc: the formats a class has in the
 * registration database, below DataFormats\GetSet. Each entry is "format,
 * aspects, tymed, direction"; it gives a format for every aspect.
 * @param c the class
 * @param dir DATADIR_GET or DATADIR_SET
 * @param pp receives the enumerator, counted for the caller, or 0. Its Next says
 *         E_BADVALUE where an entry cannot be read
 * @return OK, E_ARG, E_NOCLASS when the class is not registered, E_NOKEY when it
 *         has no formats there, or E_MEMORY
 */
HRES API OLEREGENUMFORMATETC(RGUID c, DWORD dir, ENUMFMT FAR * FAR *pp)
{
    HKEY key, sub;
    FMT FAR *f;
    char t[128], name[8];
    LPSTR p, cf, asp, tymed, way;
    WORD n = 0, i;
    LONG size;
    DWORD a, bit;
    BOOL bad = FALSE;
    HRES h;
    OUT0(pp);
    if (!ISVALIDIID(c) || (dir != 1 && dir != 2))
        return E_ARG;
    if (class_key(c, &key) != ERROR_SUCCESS)
        return E_NOCLASS;
    size = RegOpenKey(key, "DataFormats\\GetSet", &sub);
    RegCloseKey(key);
    if (size != ERROR_SUCCESS)
        return E_NOKEY;
    f = (FMT FAR *)task_new(FORMATS * sizeof *f);
    if (!f) {
        RegCloseKey(sub);
        return E_MEMORY;
    }
    for (i = 0; n < FORMATS && !bad; i++) {
        wsprintf(name, "%u", i);
        size = sizeof t;
        t[0] = 0;
        if (RegQueryValue(sub, name, t, &size) != ERROR_SUCCESS)
            break;
        p = t;
        cf = field(&p);
        asp = field(&p);
        tymed = field(&p);
        way = field(&p);
        a = (DWORD)number(asp);
        if (!cf || !way || !a) {
            bad = TRUE;
            break;
        }
        if (!((DWORD)number(way) & dir))
            continue;
        for (bit = a & 15 ? 1 : a; bit && n < FORMATS; bit = bit < 8 ? bit << 1 : 0)
            if (a & bit) {
                f[n].cf = *cf >= '0' && *cf <= '9' ? (WORD)number(cf) : RegisterClipboardFormat(cf);
                f[n].aspect = bit;
                f[n].lindex = -1;
                f[n].tymed = (DWORD)number(tymed);
                n++;
            }
    }
    RegCloseKey(sub);
    h = fmts_new(f, n, bad, pp);
    task_free(f);
    return h;
}
