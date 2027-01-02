/**
 * @file rot.c
 * @brief The running object table: which monikers' objects are running, in all
 *        tasks.
 *
 * It is one object, in the library's data, which all tasks see. An entry has
 * the moniker as it is saved and the object as a packet, each in shared memory:
 * every task makes its own of them. Entries of tasks that ended without a word
 * are taken out when the table is next looked at. (Microsoft's keeps them, and
 * says that the object is running.)
 */
#include "o2.h"

#define BUCKETS 61                      /* the order EnumRunning has is theirs */

typedef struct ENTRY {
    struct ENTRY FAR *next;
    DWORD hash, time[2];
    HTASK task;
    HGLOBAL name, obj;                  /* memory streams: the moniker, the object's packet */
} ENTRY;

static ENTRY FAR *buckets[BUCKETS];
static WORD users;                      /* tasks with OleInitialize */
static DWORD refs;
static const void FAR *const rot_v[10];
static const void FAR *const FAR *rot = rot_v;

/**
 * @brief Frees an entry that is out of its bucket.
 * @param e the entry
 */
static void entry_free(ENTRY FAR *e)
{
    STM FAR *s = e->obj ? (STM FAR *)CLONEMEMSTM(e->obj) : 0;
    if (s) {
        CORELEASEMARSHALDATA(s);
        RELEASE(s);
    }
    RELEASEMEMSTM(&e->obj, FALSE);
    RELEASEMEMSTM(&e->name, FALSE);
    COMEMFREE(e, 2);
}

/**
 * @brief Takes out the entries of tasks that are no more.
 * @param also a task whose entries go as well, or 0
 */
static void prune(HTASK also)
{
    ENTRY FAR * FAR *p, FAR *e;
    WORD i;
    for (i = 0; i < BUCKETS; i++)
        for (p = &buckets[i]; (e = *p) != 0; )
            if (e->task == also || !IsTask(e->task)) {
                *p = e->next;
                entry_free(e);
            } else
                p = &e->next;
}

/**
 * @brief An entry's moniker, made anew for the running task.
 * @param e the entry
 * @return the moniker, counted for the caller, or 0
 */
static IMON FAR *name_of(ENTRY FAR *e)
{
    STM FAR *s = (STM FAR *)CLONEMEMSTM(e->name);
    IMON FAR *m = 0;
    if (s) {
        mk_load(s, &m);
        RELEASE(s);
    }
    return m;
}

/**
 * @brief Looks for a moniker's entry. Of several the one that was registered
 * last is found.
 * @param m the moniker
 * @param from the entry found before, to go on behind it; 0 to begin
 * @return the entry, or 0
 */
static ENTRY FAR *find(IMON FAR *m, ENTRY FAR *from)
{
    ENTRY FAR *e;
    IMON FAR *o;
    DWORD h;
    BOOL same;
    if (!from)
        prune(0);
    if (BAD(m->v->Hash(m, &h)))
        return 0;
    for (e = from ? from->next : buckets[(WORD)(h % BUCKETS)]; e; e = e->next)
        if (e->hash == h && (o = name_of(e)) != 0) {
            same = m->v->IsEqual(m, o) == OK;
            RELEASE(o);
            if (same)
                return e;
        }
    return 0;
}

/**
 * @brief Looks for an entry by the number Register gave.
 * @param reg the number
 * @return the place that points to the entry, or 0
 */
static ENTRY FAR * FAR *by_number(DWORD reg)
{
    ENTRY FAR * FAR *p;
    WORD i;
    for (i = 0; reg && i < BUCKETS; i++)
        for (p = &buckets[i]; *p; p = &(*p)->next)
            if ((DWORD)*p == reg)
                return p;
    return 0;
}

/**
 * @brief A moniker reduced as far as it goes, as the table knows it.
 * @param m the moniker
 * @param pp receives the reduced one, counted for the caller
 * @return OK or an error
 */
static HRES reduced(IMON FAR *m, IMON FAR * FAR *pp)
{
    HRES FAR PASCAL CREATEBINDCTX(DWORD, BC FAR * FAR *);
    BC FAR *bc;
    HRES h;
    *pp = 0;
    if (!VALID(m))
        return E_ARG;
    TRY(CREATEBINDCTX(0, &bc));
    h = m->v->Reduce(m, bc, 0, 0, pp);
    RELEASE(bc);
    return !BAD(h) && !*pp ? E_ARG : h;
}

/* ---- IRunningObjectTable ---- */

/**
 * @brief IRunningObjectTable's QueryInterface.
 * @param t the table
 * @param iid the interface asked for
 * @param pp receives the table, counted once more, or 0
 * @return OK, E_NOIFACE or E_ARG
 */
static HRES METHOD r_query(void FAR *t, RGUID iid, void FAR * FAR *pp)
{
    GUID g = iid_unknown;
    OUT0(pp);
    g.d1 = 0x10;                        /* IID_IRunningObjectTable */
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, &g))
        return E_NOIFACE;
    refs++;
    *pp = t;
    return OK;
}

/**
 * @brief IRunningObjectTable's AddRef.
 * @param t the table, not used, as there is one
 * @return the new count
 */
static DWORD METHOD r_addref(void FAR *t)
{
    (void)t;
    return ++refs;
}

/**
 * @brief IRunningObjectTable's Release. The table stays as long as a task has
 * OleInitialize.
 * @param t the table, not used, as there is one
 * @return the new count
 */
static DWORD METHOD r_release(void FAR *t)
{
    (void)t;
    return refs ? --refs : 0;
}

/**
 * @brief IRunningObjectTable's Register: an object is running under this name
 * from now on.
 * @param t the table
 * @param flags 1, ROTFLAGS_REGISTRATIONKEEPSALIVE, for an entry that keeps the
 *         object alive; else 0
 * @param obj the object
 * @param m its moniker
 * @param reg receives the number Revoke takes, 0 after an error
 * @return OK, S_REGISTERED when something is registered under the name already:
 *         this one is found first then; E_ARG, E_NOTIMPL for a pointer moniker,
 *         E_MEMORY, or another error
 */
static HRES METHOD r_register(void FAR *t, DWORD flags, UNK FAR *obj, IMON FAR *m, DWORD FAR *reg)
{
    ENTRY FAR *e, FAR * FAR *b;
    STM FAR *s;
    BOOL twice;
    HRES h;
    (void)t;
    if (!WPTR(reg, 4))
        return E_ARG;
    *reg = 0;
    if (flags > 1 || !VALID(obj) || !VALID(m))
        return E_ARG;
    TRY(reduced(m, &m));
    twice = find(m, 0) != 0;
    e = (ENTRY FAR *)COMEMALLOC(sizeof *e, 2, 0);
    if (!e) {
        RELEASE(m);
        return E_MEMORY;
    }
    e->next = 0;
    e->name = e->obj = 0;
    e->task = GetCurrentTask();
    COFILETIMENOW(e->time);
    h = m->v->Hash(m, &e->hash);
    if (!BAD(h)) {
        s = (STM FAR *)CREATEMEMSTM(0, &e->name);
        h = s ? mk_save(m, s) : E_MEMORY;
        if (s)
            RELEASE(s);
    }
    RELEASE(m);
    if (!BAD(h)) {
        s = (STM FAR *)CREATEMEMSTM(0, &e->obj);
        h = s ? COMARSHALINTERFACE(s, &iid_unknown, obj, 0, 0, flags ? 1 : 2) : E_MEMORY;
        if (s)
            RELEASE(s);
        if (BAD(h))
            RELEASEMEMSTM(&e->obj, FALSE);      /* (no packet to give back) */
    }
    if (BAD(h)) {
        entry_free(e);
        return h;
    }
    b = &buckets[(WORD)(e->hash % BUCKETS)];
    e->next = *b;
    *b = e;
    *reg = (DWORD)e;
    return twice ? S_REGISTERED : OK;
}

/**
 * @brief IRunningObjectTable's Revoke: the object is not to be found any more.
 * @param t the table
 * @param reg the number Register gave
 * @return OK, or E_ARG when there is no such entry
 */
static HRES METHOD r_revoke(void FAR *t, DWORD reg)
{
    ENTRY FAR * FAR *p = by_number(reg), FAR *e;
    (void)t;
    if (!p)
        return E_ARG;
    e = *p;
    *p = e->next;
    entry_free(e);
    return OK;
}

/**
 * @brief IRunningObjectTable's IsRunning. The moniker is taken as it is.
 * @param t the table
 * @param m the moniker
 * @return OK when its object is running, NO (S_FALSE) when not, or E_ARG
 */
static HRES METHOD r_running(void FAR *t, IMON FAR *m)
{
    (void)t;
    if (!VALID(m))
        return E_ARG;
    return find(m, 0) ? OK : NO;
}

/**
 * @brief IRunningObjectTable's GetObject. An object that has been disconnected
 * since is passed over for an older one of the same name.
 * @param t the table
 * @param m the moniker
 * @param pp receives the object, or a proxy for it, counted for the caller; or 0
 * @return OK, E_UNAVAILABLE when it is not running, or another error
 */
static HRES METHOD r_object(void FAR *t, IMON FAR *m, UNK FAR * FAR *pp)
{
    ENTRY FAR *e = 0;
    STM FAR *s;
    HRES h = E_UNAVAILABLE;
    (void)t;
    OUT0(pp);
    TRY(reduced(m, &m));
    while (BAD(h) && (e = find(m, e)) != 0) {
        s = (STM FAR *)CLONEMEMSTM(e->obj);
        if (!s)
            break;
        h = COUNMARSHALINTERFACE(s, &iid_unknown, (void FAR * FAR *)pp);
        RELEASE(s);
    }
    RELEASE(m);
    return BAD(h) ? E_UNAVAILABLE : OK;
}

/**
 * @brief IRunningObjectTable's NoteChangeTime: an object has changed.
 * @param t the table
 * @param reg the number Register gave
 * @param ft when
 * @return OK or E_ARG
 */
static HRES METHOD r_note(void FAR *t, DWORD reg, const DWORD FAR *ft)
{
    ENTRY FAR * FAR *p = by_number(reg);
    (void)t;
    if (!p || !RPTR(ft, 8))
        return E_ARG;
    (*p)->time[0] = ft[0];
    (*p)->time[1] = ft[1];
    return OK;
}

/**
 * @brief IRunningObjectTable's GetTimeOfLastChange.
 * @param t the table
 * @param m the moniker
 * @param ft receives when its object was registered, or when it changed last
 * @return OK, E_UNAVAILABLE when it is not running, or another error
 */
static HRES METHOD r_time(void FAR *t, IMON FAR *m, DWORD FAR *ft)
{
    ENTRY FAR *e;
    (void)t;
    if (!WPTR(ft, 8))
        return E_ARG;
    TRY(reduced(m, &m));
    e = find(m, 0);
    RELEASE(m);
    if (!e)
        return E_UNAVAILABLE;
    ft[0] = e->time[0];
    ft[1] = e->time[1];
    return OK;
}

/**
 * @brief IRunningObjectTable's EnumRunning: all monikers that are registered
 * now. What comes and goes later does not change the enumerator.
 * @param t the table
 * @param pp receives the enumerator, or 0
 * @return OK, E_ARG or E_MEMORY
 */
static HRES METHOD r_enum(void FAR *t, ENUMMON FAR * FAR *pp)
{
    IMON FAR * FAR *list;
    ENTRY FAR *e;
    WORD i, n = 0, k = 0;
    HRES h;
    (void)t;
    OUT0(pp);
    prune(0);
    for (i = 0; i < BUCKETS; i++)
        for (e = buckets[i]; e; e = e->next)
            n++;
    list = (IMON FAR * FAR *)task_new((n + 1) * sizeof *list);
    if (!list)
        return E_MEMORY;
    for (i = BUCKETS; i--; )            /* (from the last on, as Microsoft's) */
        for (e = buckets[i]; e && k < n; e = e->next)
            if ((list[k] = name_of(e)) != 0)
                k++;
    h = enum_new(list, k, TRUE, pp);
    for (; k; k--)
        RELEASE(list[k - 1]);
    task_free(list);
    return h;
}
#define F(f) ((const void FAR *)(f))
static const void FAR *const rot_v[10] = {
    F(r_query), F(r_addref), F(r_release), F(r_register), F(r_revoke), F(r_running), F(r_object), F(r_note), F(r_time), F(r_enum)
};

/* ---- the functions ---- */

/**
 * @brief A task begins with OLE: the table is there for it.
 * @return TRUE
 */
BOOL rot_enter(void)
{
    users++;
    return TRUE;
}

/**
 * @brief The running task ends with OLE. What it has registered is taken out, as
 * nobody can reach its objects afterwards.
 */
void rot_leave(void)
{
    prune(GetCurrentTask());
    if (users)
        users--;
}

/**
 * @brief OLE2.30, GetRunningObjectTable.
 * @param reserved not looked at
 * @param pp receives the table, counted for the caller, or 0
 * @return OK, E_ARG, or E_UNEXPECTED when no task has called OleInitialize
 */
HRES API GETRUNNINGOBJECTTABLE(DWORD reserved, ROT FAR * FAR *pp)
{
    (void)reserved;
    OUT0(pp);
    if (!users)
        return E_UNEXPECTED;
    refs++;
    *pp = (ROT FAR *)&rot;
    return OK;
}

/* ---- for Win32s: entries by their names as texts ---- */

/**
 * @brief Looks for an entry whose moniker reads as a text.
 * @param name the text; small and capital letters are the same
 * @param pm receives the entry's moniker, counted for the caller, or 0
 * @return the entry, or 0
 */
static ENTRY FAR *by_name(LPCSTR name, IMON FAR * FAR *pm)
{
    HRES FAR PASCAL CREATEBINDCTX(DWORD, BC FAR * FAR *);
    ENTRY FAR *e, FAR *found = 0;
    IMON FAR *m;
    BC FAR *bc;
    LPSTR t;
    WORD i;
    *pm = 0;
    if (!name || IsBadStringPtr(name, 0xFFFF) || BAD(CREATEBINDCTX(0, &bc)))
        return 0;
    prune(0);
    for (i = 0; i < BUCKETS && !found; i++)
        for (e = buckets[i]; e && !found; e = e->next) {
            m = name_of(e);
            if (!m)
                continue;
            if (!BAD(m->v->GetDisplayName(m, bc, 0, &t))) {
                if (!lstrcmpi(t, name))
                    found = e;
                task_free(t);
            }
            if (found)
                *pm = m;
            else
                RELEASE(m);
        }
    RELEASE(bc);
    return found;
}

/**
 * @brief OLE2.99, GetObject for OLE2THK.DLL, by the moniker's text.
 * @param name the text
 * @param pp receives the object, counted for the caller, or 0
 * @return OK, E_UNAVAILABLE when it is not running, or another error
 */
HRES API ROT32_GETOBJECT(LPCSTR name, UNK FAR * FAR *pp)
{
    IMON FAR *m;
    HRES h;
    OUT0(pp);
    if (!by_name(name, &m))
        return E_UNAVAILABLE;
    h = r_object(0, m, pp);
    RELEASE(m);
    return h;
}

/**
 * @brief OLE2.119, IsRunning for OLE2THK.DLL, by the moniker's text.
 * @param name the text
 * @return OK when its object is running, else NO (S_FALSE)
 */
HRES API ROT32_ISRUNNING(LPCSTR name)
{
    IMON FAR *m;
    if (!by_name(name, &m))
        return NO;
    RELEASE(m);
    return OK;
}

/**
 * @brief OLE2.163, GetTimeOfLastChange for OLE2THK.DLL, by the moniker's text.
 * @param name the text
 * @param ft receives the time
 * @return OK, E_UNAVAILABLE when it is not running, or E_ARG
 */
HRES API ROT32_GETTIMEOFLASTCHANGE(LPCSTR name, DWORD FAR *ft)
{
    IMON FAR *m;
    HRES h;
    if (!by_name(name, &m))
        return E_UNAVAILABLE;
    h = r_time(0, m, ft);
    RELEASE(m);
    return h;
}
