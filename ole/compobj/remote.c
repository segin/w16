/**
 * @file remote.c
 * @brief Objects used from other tasks (ARCHITECTURE.md 16.14, stage 2): the
 *        table of their numbers, a stub manager at the object's end, a proxy
 *        manager at the other, and the 24 bytes that stand for an object in a
 *        stream.
 *
 * The parts for each interface come from proxy and stub libraries, which the
 * registration database names (Interface\{iid}\ProxyStubClsid).
 */
#include "co.h"

#define OIDS            512             /* objects at a time, of all tasks */
#define STRONG          1
#define WEAK            2
#define FLAG_NORMAL     0               /* MSHLFLAGS_ */
#define FLAG_STRONG     1
#define FLAG_WEAK       2
#define INPROC_SERVER   1
#define LOCAL_SERVER    4

/* ---- the objects' numbers ---- */

#pragma pack(push, 1)
typedef struct OIDENT {
    DWORD oid;                          /* slot, and a count that tells uses of it apart; 0 free */
    DWORD server;                       /* window, task */
    void FAR *stub;
} OIDENT;
typedef struct OIDTAB {                 /* as OLE2THK.DLL sees it */
    WORD   n;
    OIDENT e[OIDS];
} OIDTAB;
#pragma pack(pop)
static OIDTAB FAR *oids;
static WORD uses;

/**
 * @brief Makes the table of all objects that can be reached from other tasks,
 * in shared memory, if it is not there.
 * @return TRUE, or FALSE when there is no memory
 */
BOOL oids_make(void)
{
    if (oids && COMEMCTXOF(oids) == CTX_SHARED)
        return TRUE;
    oids = COMEMALLOC(sizeof(OIDTAB), CTX_SHARED, NULL);
    if (!oids)
        return FALSE;
    mem_zero(oids, sizeof(OIDTAB));
    oids->n = OIDS;
    return TRUE;
}

/**
 * @brief COMPOBJ.106, gives OLE2THK.DLL what it shares with this library.
 * @param what 0 for the table of objects; 1 to 3 are Win32s's own
 * @return the table, or NULL
 */
void FAR *API PGETLRPCDATA(WORD what)
{
    return what ? NULL : oids;          /* (1 to 3 are Win32s's) */
}

/**
 * @brief Finds an object in the table. One whose task has ended is taken out.
 * @param oid the object's number
 * @return its entry, or NULL when it is not there any more
 */
static OIDENT FAR *oid_entry(DWORD oid)
{
    WORD i = LOWORD(oid);
    HWND w;
    if (!oids || !oid || i >= OIDS || oids->e[i].oid != oid)
        return NULL;
    w = (HWND)LOWORD(oids->e[i].server);
    if (alive(w) && GetWindowTask(w) == (HTASK)HIWORD(oids->e[i].server))
        return &oids->e[i];
    oids->e[i].oid = 0;                 /* (its task ended without a word) */
    return NULL;
}

/**
 * @brief COMPOBJ.83, gives an object of the running task's a number, by which
 * other tasks reach it.
 * @param stub the object's stub manager
 * @param oid receives the number; 0 when the stub manager has one already, or
 *         after an error
 * @return S_OK, or E_OUTOFMEMORY when the table is full or the task has no
 *         window
 */
HRES API REMALLOCOID(void FAR *stub, DWORD FAR *oid)
{
    HWND w = LRPCGETTHREADWINDOW();
    DWORD me = MAKELONG(w, GetCurrentTask());
    WORD i, at = OIDS;
    *oid = 0;
    if (!w || !oids)
        return E_OUTOFMEMORY;
    for (i = 0; i < OIDS; i++) {
        if (oids->e[i].oid && oids->e[i].server == me && oids->e[i].stub == stub)
            return S_OK;
        if (at == OIDS && (!oids->e[i].oid || !oid_entry(oids->e[i].oid)))
            at = i;
    }
    if (at == OIDS)
        return E_OUTOFMEMORY;
    if (!++uses)
        uses = 1;
    oids->e[at].oid = *oid = MAKELONG(at, uses);
    oids->e[at].server = me;
    oids->e[at].stub = stub;
    return S_OK;
}

/**
 * @brief COMPOBJ.84, takes an object's number away. All tasks that use the
 * object are told.
 * @param oid the number
 * @return S_OK, or CO_E_OBJNOTREG when there is no such object
 */
HRES API REMFREEOID(DWORD oid)
{
    WORD i = LOWORD(oid);
    if (!oids || !oid || i >= OIDS || oids->e[i].oid != oid)
        return CO_E_OBJNOTREG;
    oids->e[i].oid = 0;
    tell_all(WM_USER + 7, oid);
    return S_OK;
}

/**
 * @brief Is an object one of the running task's?
 * @param e its entry in the table
 * @return TRUE when it is
 */
static BOOL is_mine(OIDENT FAR *e)
{
    return (HTASK)HIWORD(e->server) == GetCurrentTask();
}

/**
 * @brief COMPOBJ.86, makes a channel to an object.
 * @param oid the object's number
 * @param pc receives the channel, with one reference that is the caller's, or
 *         NULL
 * @return S_OK, CO_E_OBJNOTREG, or E_OUTOFMEMORY
 */
HRES API REMCONNECTTOOBJECT(DWORD oid, LPCHAN FAR *pc)
{
    OIDENT FAR *e = oid_entry(oid);
    *pc = NULL;
    if (!e)
        return CO_E_OBJNOTREG;
    *pc = chan_new(oid, e->server);
    return *pc ? S_OK : E_OUTOFMEMORY;
}

/* ---- a task's list of both kinds ---- */

/**
 * @brief Adds to the running task's list of what connects it with others: stub
 * managers for its own objects, and proxy managers for other tasks' objects.
 * @param clsid the class of a proxy manager's object, may be NULL
 * @param oid the object's number, 0 when it is not connected yet
 * @param ident the object, or the proxy manager
 * @param stub the object's stub manager, NULL for a proxy manager
 * @return TRUE, or FALSE when there is no memory
 */
static BOOL shunk_add(RGUID clsid, DWORD oid, LPUNK ident, void FAR *stub)
{
    LPETASK t = task_rec();
    SHUNK s;
    if (!t)
        return FALSE;
    if (!t->shunks) {
        LPARR a = COMEMALLOC(sizeof(ARR), CTX_TASK, NULL);
        t->shunks = a ? ARR_MAKE(CTX_TASK, sizeof(SHUNK), a) : NULL;
        if (!t->shunks)
            return FALSE;
    }
    s.clsid = clsid ? *clsid : GUID_NULL;
    s.oid = oid;
    s.r14 = 0;
    s.ident = ident;
    s.stub = stub;
    return ARR_SETATGROW(t->shunks->n, &s, t->shunks);
}

/**
 * @brief An entry of that list by its index.
 * @param t the task's record, may be NULL
 * @param i the index
 * @return the entry, or NULL behind the last one
 */
static SHUNK FAR *shunk_at(LPETASK t, int i)
{
    return t && t->shunks && i < t->shunks->n ? (SHUNK FAR *)(t->shunks->data + i * sizeof(SHUNK)) : NULL;
}

/**
 * @brief Looks for an object's or a proxy manager's entry in that list.
 * @param t the task's record
 * @param ident the proxy manager, when stub is NULL
 * @param stub the stub manager, or NULL
 * @return the entry's index, or -1
 */
static int shunk_of(LPETASK t, LPUNK ident, void FAR *stub)
{
    SHUNK FAR *s;
    int i;
    for (i = 0; (s = shunk_at(t, i)) != NULL; i++)
        if (stub ? s->stub == stub : s->ident == ident && !s->stub)
            return i;
    return -1;
}

/**
 * @brief Takes an entry out of the running task's list.
 * @param ident the proxy manager, when stub is NULL
 * @param stub the stub manager, or NULL
 */
static void shunk_drop(LPUNK ident, void FAR *stub)
{
    LPETASK t = task_rec();
    int i = shunk_of(t, ident, stub);
    if (i >= 0)
        ARR_REMOVEAT(i, 1, t->shunks);
}

/* ---- the libraries of proxies and stubs ---- */

struct PROXY_;
typedef struct RPROXYVTBL {             /* IRpcProxy */
    HRES  (CALLEE *QueryInterface)(struct PROXY_ FAR *, RGUID, void FAR * FAR *);
    DWORD (CALLEE *AddRef)(struct PROXY_ FAR *);
    DWORD (CALLEE *Release)(struct PROXY_ FAR *);
    HRES  (CALLEE *Connect)(struct PROXY_ FAR *, LPCHAN);
    void  (CALLEE *Disconnect)(struct PROXY_ FAR *);
} RPROXYVTBL;
typedef struct PROXY_ { const RPROXYVTBL FAR *v; } RPROXY;
struct STUB_;
typedef struct RSTUBVTBL {              /* IRpcStub */
    HRES  (CALLEE *QueryInterface)(struct STUB_ FAR *, RGUID, void FAR * FAR *);
    DWORD (CALLEE *AddRef)(struct STUB_ FAR *);
    DWORD (CALLEE *Release)(struct STUB_ FAR *);
    HRES  (CALLEE *Connect)(struct STUB_ FAR *, LPUNK);
    void  (CALLEE *Disconnect)(struct STUB_ FAR *);
    HRES  (CALLEE *Invoke)(struct STUB_ FAR *, RGUID, int, LPSTM, DWORD, void FAR *);
    BOOL  (CALLEE *IsIIDSupported)(struct STUB_ FAR *, RGUID);
    DWORD (CALLEE *CountRefs)(struct STUB_ FAR *);
} RSTUBVTBL;
typedef struct STUB_ { const RSTUBVTBL FAR *v; } RSTUB;
struct PSF;
typedef struct PSFVTBL {                /* IPSFactory */
    HRES  (CALLEE *QueryInterface)(struct PSF FAR *, RGUID, void FAR * FAR *);
    DWORD (CALLEE *AddRef)(struct PSF FAR *);
    DWORD (CALLEE *Release)(struct PSF FAR *);
    HRES  (CALLEE *CreateProxy)(struct PSF FAR *, LPUNK, RGUID, RPROXY FAR * FAR *, void FAR * FAR *);
    HRES  (CALLEE *CreateStub)(struct PSF FAR *, RGUID, LPUNK, RSTUB FAR * FAR *);
} PSFVTBL;
typedef struct PSF { const PSFVTBL FAR *v; } PSF;

/**
 * @brief Makes one of OLE's own identifiers, {n-0000-0000-C000-000000000046}.
 * @param g receives the identifier
 * @param n its first number
 */
static void ole_guid(GUID FAR *g, DWORD n)
{
    mem_zero(g, sizeof *g);
    g->d1 = n;
    g->d4[0] = 0xC0;
    g->d4[7] = 0x46;
}

/**
 * @brief Gets the object that makes proxies and stubs for an interface, from
 * the library the registration database names (Interface\{iid}\ProxyStubClsid).
 * @param iid the interface
 * @param pp receives the object's IPSFactory, counted for the caller, or NULL
 * @return S_OK, E_NOINTERFACE when no library is registered, or
 *         CoGetClassObject's error
 */
static HRES factory_for(RGUID iid, PSF FAR * FAR *pp)
{
    char path[10 + GUID_TEXT + 20], text[GUID_TEXT + 8];
    LONG cb = sizeof text;
    GUID clsid, psf;
    *pp = NULL;
    lstrcpy(path, "Interface\\");
    STRINGFROMGUID2(iid, path + 10, GUID_TEXT);
    lstrcat(path, "\\ProxyStubClsid");
    if (RegQueryValue(HKEY_CLASSES_ROOT, path, text, &cb) != ERROR_SUCCESS || !GUIDFROMSTRING(text, &clsid))
        return E_NOINTERFACE;
    ole_guid(&psf, 9);
    return COGETCLASSOBJECT(&clsid, INPROC_SERVER, NULL, &psf, (void FAR * FAR *)pp);
}

/* ---- the object's end: a stub manager ---- */

typedef struct ISTUB {                  /* for one interface */
    struct ISTUB FAR *next;
    GUID  iid;
    RSTUB FAR *s;
} ISTUB;
struct SMGR;
typedef struct SMVTBL {                 /* IStubManager */
    HRES  (CALLEE *QueryInterface)(struct SMGR FAR *, RGUID, void FAR * FAR *);
    DWORD (CALLEE *AddRef)(struct SMGR FAR *);
    DWORD (CALLEE *Release)(struct SMGR FAR *);
    void  (CALLEE *SetOID)(struct SMGR FAR *, DWORD);
    void  (CALLEE *Connect)(struct SMGR FAR *, LPUNK);
    void  (CALLEE *Disconnect)(struct SMGR FAR *);
    DWORD (CALLEE *GetOID)(struct SMGR FAR *);
    LPUNK (CALLEE *GetObject)(struct SMGR FAR *, BOOL);
    void  (CALLEE *AddConnection)(struct SMGR FAR *, DWORD);
    void  (CALLEE *ReleaseConnection)(struct SMGR FAR *, DWORD, BOOL);
    HRES  (CALLEE *Invoke)(struct SMGR FAR *, RGUID, int, LPSTM, DWORD, void FAR *);
} SMVTBL;
typedef struct SMGR {
    const SMVTBL FAR *v;
    DWORD refs;
    LPUNK obj;                          /* counted; NULL when it is not connected */
    DWORD oid;
    DWORD strong, weak;
    ISTUB FAR *stubs;
} SMGR;
typedef SMGR FAR *LPSMGR;

/**
 * @brief IStubManager's AddRef.
 * @param m the stub manager
 * @return the new count
 */
static DWORD METHOD sm_addref(LPSMGR m)
{
    return ++m->refs;
}

/**
 * @brief Disconnects and releases all stubs of a stub manager.
 * @param m the stub manager
 */
static void stubs_free(LPSMGR m)
{
    ISTUB FAR *s;
    while ((s = m->stubs) != NULL) {
        m->stubs = s->next;
        s->s->v->Disconnect(s->s);
        s->s->v->Release(s->s);
        COMEMFREE(s, CTX_TASK);
    }
}

/**
 * @brief IStubManager's Release: with the last one, its stubs and itself go.
 * @param m the stub manager
 * @return the new count
 */
static DWORD METHOD sm_release(LPSMGR m)
{
    if (--m->refs)
        return m->refs;
    m->refs = 1;
    stubs_free(m);
    COMEMFREE(m, CTX_TASK);
    return 0;
}

/**
 * @brief IStubManager's QueryInterface: gives out IUnknown and IStubManager.
 * @param m the stub manager
 * @param iid the interface asked for
 * @param pp receives the stub manager, counted once more, or NULL
 * @return S_OK or E_NOINTERFACE
 */
static HRES METHOD sm_query(LPSMGR m, RGUID iid, void FAR * FAR *pp)
{
    *pp = NULL;
    if (!iid_is(iid, 0) && !iid_is(iid, 6))
        return E_NOINTERFACE;
    m->refs++;
    *pp = m;
    return S_OK;
}

/**
 * @brief IStubManager's SetOID.
 * @param m the stub manager
 * @param oid the number its object has from now on
 */
static void METHOD sm_setoid(LPSMGR m, DWORD oid)
{
    m->oid = oid;
}

/**
 * @brief IStubManager's Connect: gives the stub manager its object, in place of
 * the one it had.
 * @param m the stub manager
 * @param obj the object, counted here, or NULL
 */
static void METHOD sm_connect(LPSMGR m, LPUNK obj)
{
    LPUNK was = m->obj;
    if (obj)
        ADDREF(obj);
    m->obj = obj;
    if (was)
        RELEASE(was);
}

/**
 * @brief IStubManager's Disconnect: nobody in another task uses the object from
 * now on. Its number is taken away and it is released.
 * @param m the stub manager; it may be gone afterwards
 */
static void METHOD sm_disconnect(LPSMGR m)
{
    LPUNK obj = m->obj;
    if (!obj)
        return;
    sm_addref(m);
    m->obj = NULL;
    REMFREEOID(m->oid);
    shunk_drop(NULL, m);                /* (the list's count goes below) */
    stubs_free(m);
    RELEASE(obj);
    sm_release(m);
    sm_release(m);
}

/**
 * @brief IStubManager's GetOID.
 * @param m the stub manager
 * @return its object's number
 */
static DWORD METHOD sm_getoid(LPSMGR m)
{
    return m->oid;
}

/**
 * @brief IStubManager's GetObject.
 * @param m the stub manager
 * @param count TRUE to count the object for the caller
 * @return the object, or NULL when it is disconnected
 */
static LPUNK METHOD sm_object(LPSMGR m, BOOL count)
{
    if (m->obj && count)
        ADDREF(m->obj);
    return m->obj;
}

/**
 * @brief Tells an object that wants to know (IExternalConnection) that another
 * task holds on to it, or no longer does.
 * @param m the object's stub manager
 * @param add TRUE for a connection more, FALSE for one less
 * @param last TRUE when the object may close itself with the last connection
 */
static void tell_object(LPSMGR m, BOOL add, BOOL last)
{
    typedef struct EXT {
        const struct EXTVTBL {
            FARPROC query;
            DWORD (CALLEE *AddRef)(struct EXT FAR *);
            DWORD (CALLEE *Release)(struct EXT FAR *);
            DWORD (CALLEE *AddConnection)(struct EXT FAR *, DWORD, DWORD);
            DWORD (CALLEE *ReleaseConnection)(struct EXT FAR *, DWORD, DWORD, BOOL);
        } FAR *v;
    } EXT;
    EXT FAR *e;
    GUID g;
    ole_guid(&g, 0x19);
    if (!m->obj || m->obj->v->QueryInterface(m->obj, &g, (void FAR * FAR *)&e) != S_OK || !e)
        return;
    if (add)
        e->v->AddConnection(e, STRONG, 0);
    else
        e->v->ReleaseConnection(e, STRONG, 0, last);
    e->v->Release(e);
}

/**
 * @brief IStubManager's AddConnection: counts a connection that keeps the
 * object alive, or a weak one.
 * @param m the stub manager
 * @param kind STRONG or WEAK
 */
static void METHOD sm_add(LPSMGR m, DWORD kind)
{
    if (kind == STRONG) {
        m->strong++;
        tell_object(m, TRUE, FALSE);
    } else if (kind == WEAK)
        m->weak++;
}

/**
 * @brief IStubManager's ReleaseConnection: counts one less. With the last one
 * the object is disconnected.
 * @param m the stub manager; it may be gone afterwards
 * @param kind STRONG or WEAK
 * @param last FALSE to leave the object connected also without connections
 */
static void METHOD sm_sub(LPSMGR m, DWORD kind, BOOL last)
{
    sm_addref(m);
    if (kind == STRONG && m->strong) {
        m->strong--;
        tell_object(m, FALSE, last);
        if (!m->strong && last)
            sm_disconnect(m);
    } else if (kind == WEAK && m->weak) {
        m->weak--;
        if (!m->weak && !m->strong && last)
            sm_disconnect(m);
    }
    sm_release(m);
}

/**
 * @brief The stub that calls one interface of an object; made when the
 * interface is first called.
 * @param m the object's stub manager
 * @param iid the interface
 * @param pp receives the stub, not counted for the caller
 * @return S_OK, RPC_E_CONNECTION_TERMINATED when the object is disconnected,
 *         E_NOINTERFACE, or the library's error
 */
static HRES stub_for(LPSMGR m, RGUID iid, RSTUB FAR * FAR *pp)
{
    ISTUB FAR *s;
    PSF FAR *f;
    LPUNK u;
    HRES r;
    for (s = m->stubs; s; s = s->next)
        if (ISEQUALGUID(&s->iid, iid)) {
            *pp = s->s;
            return S_OK;
        }
    if (!m->obj)
        return RPC_E_CONNECTION_TERMINATED;
    r = m->obj->v->QueryInterface(m->obj, iid, (void FAR * FAR *)&u);
    if (r != S_OK)
        return r;
    RELEASE(u);
    r = factory_for(iid, &f);
    if (r != S_OK)
        return r;
    s = COMEMALLOC(sizeof *s, CTX_TASK, NULL);
    r = s ? f->v->CreateStub(f, iid, m->obj, &s->s) : E_OUTOFMEMORY;
    f->v->Release(f);
    if (r != S_OK) {
        if (s)
            COMEMFREE(s, CTX_TASK);
        return r;
    }
    s->iid = *iid;
    s->next = m->stubs;
    m->stubs = s;
    *pp = s->s;
    return S_OK;
}

/**
 * @brief IStubManager's Invoke: carries out a call. Those of the interface
 * IStubManager itself are for the manager: method 0 asks whether the object has
 * an interface, method 1 counts a connection more or less. All others go to the
 * interface's stub.
 * @param m the stub manager
 * @param iid the interface the method is of
 * @param method the method's number
 * @param st the packet, as a stream
 * @param ctx where the caller is, passed on to the stub
 * @param pctx more about that, passed on
 * @return S_OK when the method was called, or an error
 */
static HRES METHOD sm_invoke(LPSMGR m, RGUID iid, int method, LPSTM st, DWORD ctx, void FAR *pctx)
{
    RSTUB FAR *s = NULL;
    GUID g;
    DWORD how[3], n;
    HRES r;
    if (!iid_is(iid, 6)) {
        r = stub_for(m, iid, &s);
        if (r != S_OK)
            return r;
        s->v->AddRef(s);
        r = s->v->Invoke(s, iid, method, st, ctx, pctx);
        s->v->Release(s);
        return r;
    }
    if (method == 0) {
        st->v->Read(st, &g, sizeof g, &n);
        return n == sizeof g ? stub_for(m, &g, &s) : E_UNEXPECTED;
    }
    if (method != 1)
        return E_UNEXPECTED;
    st->v->Read(st, how, sizeof how, &n);
    if (n != sizeof how)
        return E_UNEXPECTED;
    if (how[0])
        sm_add(m, how[1]);
    else
        sm_sub(m, how[1], (BOOL)how[2]);
    return S_OK;
}

static const SMVTBL FAR sm_vtbl = { sm_query, sm_addref, sm_release, sm_setoid, sm_connect, sm_disconnect, sm_getoid,
    sm_object, sm_add, sm_sub, sm_invoke };

/**
 * @brief Finds the stub manager of one of the running task's objects.
 * @param obj the object
 * @param make TRUE to make one when it has none
 * @param pm receives the stub manager, not counted for the caller, or NULL
 * @return S_OK, CO_E_OBJNOTREG when it has none, CO_E_NOTINITIALIZED, or
 *         E_OUTOFMEMORY
 */
static HRES smgr_of(LPUNK obj, BOOL make, LPSMGR FAR *pm)
{
    LPETASK t = task_rec();
    LPUNK u;
    LPSMGR m;
    SHUNK FAR *s;
    HRES r;
    int i;
    *pm = NULL;
    if (!t)
        return CO_E_NOTINITIALIZED;
    r = obj->v->QueryInterface(obj, &IID_IUNKNOWN, (void FAR * FAR *)&u);
    if (r != S_OK)
        return r;
    for (i = 0; (s = shunk_at(t, i)) != NULL; i++)
        if (s->stub && s->ident == u) {
            *pm = s->stub;
            RELEASE(u);
            return S_OK;
        }
    if (!make) {
        RELEASE(u);
        return CO_E_OBJNOTREG;
    }
    m = COMEMALLOC(sizeof *m, CTX_TASK, NULL);
    r = E_OUTOFMEMORY;
    if (m) {
        mem_zero(m, sizeof *m);
        m->v = &sm_vtbl;
        m->refs = 1;                    /* (the list's) */
        m->obj = u;                     /* (with its count) */
        r = REMALLOCOID(m, &m->oid);
        if (r == S_OK && shunk_add(NULL, m->oid, u, m)) {
            *pm = m;
            return S_OK;
        }
        if (r == S_OK) {
            REMFREEOID(m->oid);
            r = E_OUTOFMEMORY;
        }
        COMEMFREE(m, CTX_TASK);
    }
    RELEASE(u);
    return r;
}

/**
 * @brief Carries out a call that has come for one of the running task's objects
 * (called from lrpc.c).
 * @param p the packet
 * @param s the same as a stream
 * @return S_OK when the method was called, RPC_E_CONNECTION_TERMINATED when the
 *         object is not there any more, or an error
 */
HRES rem_invoke(LPPKT p, LPSTM s)
{
    OIDENT FAR *e = oid_entry(p->oid);
    LPSMGR m;
    HRES r;
    if (!e || !is_mine(e))
        return RPC_E_CONNECTION_TERMINATED;
    m = e->stub;
    sm_addref(m);
    r = sm_invoke(m, &p->iid, (int)p->method, s, 0, NULL);
    sm_release(m);
    return r;
}

/* ---- the other end: a proxy manager ---- */

typedef struct IPROXY {                 /* for one interface */
    struct IPROXY FAR *next;
    GUID  iid;
    RPROXY FAR *p;
    LPUNK face;                         /* the interface itself: counts for the manager */
} IPROXY;
struct PMGR;
typedef struct PMVTBL {                 /* IProxyManager */
    HRES  (CALLEE *QueryInterface)(void FAR *, RGUID, void FAR * FAR *);
    DWORD (CALLEE *AddRef)(void FAR *);
    DWORD (CALLEE *Release)(void FAR *);
    HRES  (CALLEE *CreateServer)(void FAR *, RGUID);
    HRES  (CALLEE *Connect)(void FAR *, DWORD, RGUID);
    HRES  (CALLEE *LockConnection)(void FAR *, BOOL, BOOL);
    void  (CALLEE *GetClassID)(void FAR *, GUID FAR *);
    DWORD (CALLEE *GetOID)(void FAR *);
    BOOL  (CALLEE *IsConnected)(void FAR *);
    HRES  (CALLEE *EstablishIID)(void FAR *, RGUID, void FAR * FAR *);
    void  (CALLEE *Disconnect)(void FAR *);
} PMVTBL;
typedef struct PMGR {
    const UNKVTBL FAR *inner;           /* its own IUnknown */
    const PMVTBL FAR *v;                /* IProxyManager: counts for the whole */
    LPUNK outer;                        /* the whole: a handler, or itself */
    DWORD refs;
    DWORD oid;
    GUID  clsid;
    LPCHAN chan;                        /* NULL: not connected */
    DWORD strong;                       /* connections it holds at the object's end */
    IPROXY FAR *faces;
} PMGR;
typedef PMGR FAR *LPPMGR;
typedef struct PMFACE { const PMVTBL FAR *v; } PMFACE;
#define OF_FACE(p)      ((LPPMGR)((BYTE FAR *)(p) - 4))

/**
 * @brief Counts a connection more or less at the object's end, with a call to
 * its stub manager.
 * @param c the channel to the object
 * @param lock TRUE for one more, FALSE for one less
 * @param kind STRONG or WEAK
 * @param last TRUE when the object may be disconnected with the last one
 * @return S_OK or the call's error
 */
static HRES far_lock(LPCHAN c, BOOL lock, DWORD kind, BOOL last)
{
    GUID g;
    DWORD how[3];
    LPSTM s;
    HRES r;
    ole_guid(&g, 6);
    r = c->v->GetStream(c, &g, 1, FALSE, FALSE, sizeof how, &s);
    if (r != S_OK)
        return r;
    stream_pkt(s)->lock = lock ? LOCK_TAKE : LOCK_GIVE;
    how[0] = lock;
    how[1] = kind;
    how[2] = last;
    s->v->Write(s, how, sizeof how, NULL);
    r = c->v->Call(c, s);
    s->v->Release(s);
    return r;
}

/**
 * @brief Asks an object in another task whether it has an interface.
 * @param c the channel to the object
 * @param iid the interface
 * @return S_OK when it has, E_NOINTERFACE when not, or the call's error
 */
static HRES far_query(LPCHAN c, RGUID iid)
{
    GUID g;
    LPSTM s;
    HRES r;
    ole_guid(&g, 6);
    r = c->v->GetStream(c, &g, 0, FALSE, FALSE, sizeof g, &s);
    if (r != S_OK)
        return r;
    s->v->Write(s, iid, sizeof *iid, NULL);
    r = c->v->Call(c, s);
    s->v->Release(s);
    return r;
}

/**
 * @brief Cuts a proxy manager off from its object. The object is not told.
 * @param m the proxy manager
 */
static void pm_cut(LPPMGR m)
{
    LPCHAN c = m->chan;
    IPROXY FAR *f;
    if (!c)
        return;
    m->chan = NULL;
    m->strong = 0;
    c->cut = TRUE;
    for (f = m->faces; f; f = f->next)
        f->p->v->Disconnect(f->p);
    c->v->Release(c);
}

/**
 * @brief Gives up a proxy manager's connection: the object's end is told, then
 * the manager is cut off.
 * @param m the proxy manager
 */
static void pm_let_go(LPPMGR m)
{
    LPCHAN c = m->chan;
    if (!c)
        return;
    c->v->AddRef(c);
    if (m->strong && !c->cut)
        far_lock(c, FALSE, STRONG, TRUE);
    pm_cut(m);
    c->v->Release(c);
}

/**
 * @brief AddRef of a proxy manager's own IUnknown, which the object around it
 * holds.
 * @param u the proxy manager
 * @return the new count
 */
static DWORD METHOD pi_addref(LPUNK u)
{
    return ++((LPPMGR)u)->refs;
}

/**
 * @brief Release of a proxy manager's own IUnknown: with the last one it lets
 * its object go, and frees its proxies and itself.
 * @param u the proxy manager
 * @return the new count
 */
static DWORD METHOD pi_release(LPUNK u)
{
    LPPMGR m = (LPPMGR)u;
    IPROXY FAR *f;
    if (--m->refs)
        return m->refs;
    m->refs = 0x8000;                   /* (what follows may count) */
    shunk_drop((LPUNK)m, NULL);
    pm_let_go(m);
    while ((f = m->faces) != NULL) {
        m->faces = f->next;
        f->p->v->Release(f->p);
        COMEMFREE(f, CTX_TASK);
    }
    COMEMFREE(m, CTX_TASK);
    return 0;
}

/**
 * @brief Gets one interface of an object in another task: the proxy for it,
 * made when it is first wanted. Whether the object has the interface is not
 * asked here.
 * @param m the proxy manager
 * @param iid the interface
 * @param pp receives the interface, counted for the caller, or NULL
 * @return S_OK, E_NOINTERFACE when there is no library for it, or the library's
 *         error
 */
static HRES establish(LPPMGR m, RGUID iid, void FAR * FAR *pp)
{
    IPROXY FAR *f;
    PSF FAR *psf;
    HRES r;
    *pp = NULL;
    if (iid_is(iid, 0)) {
        ADDREF(m->outer);
        *pp = m->outer;
        return S_OK;
    }
    for (f = m->faces; f; f = f->next)
        if (ISEQUALGUID(&f->iid, iid)) {
            ADDREF(f->face);
            *pp = f->face;
            return S_OK;
        }
    r = factory_for(iid, &psf);
    if (r != S_OK)
        return r;
    f = COMEMALLOC(sizeof *f, CTX_TASK, NULL);
    r = f ? psf->v->CreateProxy(psf, m->outer, iid, &f->p, (void FAR * FAR *)&f->face) : E_OUTOFMEMORY;
    psf->v->Release(psf);
    if (r != S_OK) {
        if (f)
            COMEMFREE(f, CTX_TASK);
        return r;
    }
    f->iid = *iid;
    f->next = m->faces;
    m->faces = f;
    if (m->chan)
        r = f->p->v->Connect(f->p, m->chan);
    if (r != S_OK) {
        RELEASE(f->face);
        return r;
    }
    *pp = f->face;                      /* (counted by CreateProxy) */
    return S_OK;
}

/**
 * @brief QueryInterface of a proxy manager's own IUnknown. An interface there
 * is no proxy for yet is asked for at the object first.
 * @param u the proxy manager
 * @param iid the interface asked for
 * @param pp receives the interface, counted for the caller, or NULL
 * @return S_OK, E_NOINTERFACE, CO_E_OBJNOTCONNECTED, or the call's error
 */
static HRES METHOD pi_query(LPUNK u, RGUID iid, void FAR * FAR *pp)
{
    LPPMGR m = (LPPMGR)u;
    IPROXY FAR *f;
    LPCHAN c;
    HRES r;
    *pp = NULL;
    if (iid_is(iid, 0)) {
        m->refs++;
        *pp = m;
        return S_OK;
    }
    if (iid_is(iid, 8)) {
        ADDREF(m->outer);
        *pp = &m->v;
        return S_OK;
    }
    if (iid_is(iid, 3) || iid_is(iid, 0x18))    /* (IMarshal, IStdMarshalInfo: nothing to ask) */
        return E_NOINTERFACE;
    for (f = m->faces; f; f = f->next)
        if (ISEQUALGUID(&f->iid, iid))
            return establish(m, iid, pp);
    if (!m->chan)
        return CO_E_OBJNOTCONNECTED;
    c = m->chan;
    c->v->AddRef(c);
    r = far_query(c, iid);
    c->v->Release(c);
    return r == S_OK ? establish(m, iid, pp) : r;
}

/**
 * @brief IProxyManager's QueryInterface: passed on to the object around the
 * manager.
 * @param p the IProxyManager
 * @param iid the interface asked for
 * @param pp receives the interface
 * @return what the outer object returns
 */
static HRES METHOD pm_query(void FAR *p, RGUID iid, void FAR * FAR *pp)
{
    LPUNK o = OF_FACE(p)->outer;
    return o->v->QueryInterface(o, iid, pp);
}

/**
 * @brief IProxyManager's AddRef: counts for the object around the manager.
 * @param p the IProxyManager
 * @return the outer object's count
 */
static DWORD METHOD pm_addref(void FAR *p)
{
    return ADDREF(OF_FACE(p)->outer);
}

/**
 * @brief IProxyManager's Release: counts for the object around the manager.
 * @param p the IProxyManager
 * @return the outer object's count
 */
static DWORD METHOD pm_release(void FAR *p)
{
    return RELEASE(OF_FACE(p)->outer);
}

/**
 * @brief Connects a proxy manager to an object, and its proxies with it. A
 * connection to another object is given up first.
 * @param m the proxy manager
 * @param oid the object's number
 * @param held TRUE when a strong connection has been counted for it already, as
 *         in a marshalled packet
 * @return S_OK, CO_E_OBJNOTREG, or the call's error
 */
static HRES attach(LPPMGR m, DWORD oid, BOOL held)
{
    LPCHAN c;
    IPROXY FAR *f;
    LPETASK t;
    int i;
    HRES r;
    if (m->chan && m->oid == oid && !m->chan->cut)
        return held ? far_lock(m->chan, FALSE, STRONG, FALSE) : S_OK;
    pm_let_go(m);
    r = REMCONNECTTOOBJECT(oid, &c);
    if (r != S_OK)
        return r;
    if (!held) {
        r = far_lock(c, TRUE, STRONG, FALSE);
        if (r != S_OK) {
            c->v->Release(c);
            return r;
        }
    }
    m->chan = c;
    m->oid = oid;
    m->strong = 1;
    t = task_rec();
    i = shunk_of(t, (LPUNK)m, NULL);
    if (i >= 0)
        shunk_at(t, i)->oid = oid;
    for (f = m->faces; f; f = f->next)
        f->p->v->Connect(f->p, c);
    return S_OK;
}

/**
 * @brief IProxyManager's Connect: connects to an object by its number.
 * @param p the IProxyManager
 * @param oid the object's number
 * @param clsid the object's class, or NULL to keep the one it has
 * @return as attach
 */
static HRES METHOD pm_connect(void FAR *p, DWORD oid, RGUID clsid)
{
    LPPMGR m = OF_FACE(p);
    if (clsid)
        m->clsid = *clsid;
    return attach(m, oid, FALSE);
}

/**
 * @brief IProxyManager's CreateServer: starts the class's server program and
 * connects to a new object of it.
 * @param p the IProxyManager
 * @param clsid the class; NULL or GUID_NULL, as OLE2.DLL gives, for the
 *         handler's own
 * @return S_OK, or the error of getting the class object, of making the object,
 *         or of connecting
 */
static HRES METHOD pm_server(void FAR *p, RGUID clsid)
{
    LPPMGR m = OF_FACE(p);
    FACTORY FAR *f;
    LPUNK u;
    PMFACE FAR *o;
    GUID g;
    HRES r;
    if (!clsid || ISEQUALGUID(clsid, &GUID_NULL))
        clsid = &m->clsid;              /* (OLE2.DLL names none: the handler's) */
    r = COGETCLASSOBJECT(clsid, LOCAL_SERVER, NULL, &IID_ICLASSFACTORY, (void FAR * FAR *)&f);
    if (r != S_OK)
        return r;
    r = f->v->CreateInstance(f, NULL, &IID_IUNKNOWN, (void FAR * FAR *)&u);
    f->v->Release(f);
    if (r != S_OK)
        return r;
    ole_guid(&g, 8);
    r = u->v->QueryInterface(u, &g, (void FAR * FAR *)&o);
    if (r == S_OK) {
        r = pm_connect(p, o->v->GetOID(o), clsid);
        o->v->Release(o);
    }
    RELEASE(u);
    return r;
}

/**
 * @brief IProxyManager's LockConnection: says whether the connection keeps the
 * object alive.
 * @param p the IProxyManager
 * @param lock TRUE to hold it once more, FALSE once less
 * @param last TRUE when the object may close itself with the last one
 * @return S_OK, CO_E_OBJNOTCONNECTED, or the call's error
 */
static HRES METHOD pm_lock(void FAR *p, BOOL lock, BOOL last)
{
    LPPMGR m = OF_FACE(p);
    if (!m->chan)
        return CO_E_OBJNOTCONNECTED;
    if (!lock && !m->strong)
        return S_OK;
    if (lock)
        m->strong++;
    else
        m->strong--;
    return far_lock(m->chan, lock, STRONG, last);
}

/**
 * @brief IProxyManager's GetClassID.
 * @param p the IProxyManager
 * @param g receives the object's class
 */
static void METHOD pm_classid(void FAR *p, GUID FAR *g)
{
    *g = OF_FACE(p)->clsid;
}

/**
 * @brief IProxyManager's GetOID.
 * @param p the IProxyManager
 * @return the number of the object it is, or was last, connected to
 */
static DWORD METHOD pm_getoid(void FAR *p)
{
    return OF_FACE(p)->oid;
}

/**
 * @brief IProxyManager's IsConnected.
 * @param p the IProxyManager
 * @return TRUE when it is connected and the object's task is there
 */
static BOOL METHOD pm_connected(void FAR *p)
{
    LPPMGR m = OF_FACE(p);
    return m->chan && m->chan->v->IsConnected(m->chan) == S_OK;
}

/**
 * @brief IProxyManager's EstablishIID: gets an interface the object is known to
 * have, without asking it.
 * @param p the IProxyManager
 * @param iid the interface
 * @param pp receives the interface, counted for the caller, or NULL
 * @return as establish
 */
static HRES METHOD pm_establish(void FAR *p, RGUID iid, void FAR * FAR *pp)
{
    return establish(OF_FACE(p), iid, pp);
}

/**
 * @brief IProxyManager's Disconnect: gives up the connection.
 * @param p the IProxyManager
 */
static void METHOD pm_disconnect(void FAR *p)
{
    pm_let_go(OF_FACE(p));
}

static const UNKVTBL FAR pi_vtbl = { pi_query, pi_addref, pi_release };
static const PMVTBL FAR pm_vtbl = { pm_query, pm_addref, pm_release, pm_server, pm_connect, pm_lock, pm_classid,
    pm_getoid, pm_connected, pm_establish, pm_disconnect };

/**
 * @brief Makes a proxy manager that is not connected yet.
 * @param clsid the class of the object it will be for, or NULL
 * @param outer the object it is a part of, a handler, or NULL when it stands
 *         for itself
 * @return the proxy manager, with one reference, or NULL before CoInitialize or
 *         without memory
 */
static LPPMGR pmgr_new(RGUID clsid, LPUNK outer)
{
    LPPMGR m = task_rec() ? COMEMALLOC(sizeof *m, CTX_TASK, NULL) : NULL;
    if (!m)
        return NULL;
    mem_zero(m, sizeof *m);
    m->inner = &pi_vtbl;
    m->v = &pm_vtbl;
    m->outer = outer ? outer : (LPUNK)m;
    m->refs = 1;
    if (clsid)
        m->clsid = *clsid;
    if (shunk_add(clsid, 0, (LPUNK)m, NULL))
        return m;
    COMEMFREE(m, CTX_TASK);
    return NULL;
}

/**
 * @brief COMPOBJ.85, CreateRemoteHandler: the part of a handler that connects
 * it with its object in another task: a proxy manager.
 * @param clsid the object's class
 * @param outer the handler it becomes a part of, or NULL
 * @param iid the interface wanted, IUnknown when there is an outer
 * @param pp receives it, counted for the caller, or NULL
 * @return S_OK, E_OUTOFMEMORY, or QueryInterface's error
 */
HRES API REMCREATEREMOTEHANDLER(RGUID clsid, LPUNK outer, RGUID iid, void FAR * FAR *pp)
{
    LPPMGR m = pmgr_new(clsid, outer);
    HRES r;
    *pp = NULL;
    if (!m)
        return E_OUTOFMEMORY;
    r = pi_query((LPUNK)m, iid, pp);
    pi_release((LPUNK)m);
    return r;
}

/**
 * @brief COMPOBJ.97, tells what connects an object with other tasks, for
 * OLE2THK.DLL.
 * @param obj the object, or a proxy of one
 * @param ident receives the object itself or the proxy manager, not counted;
 *         may be NULL
 * @param to receives the entry of the task's list
 * @return S_OK for one of the running task's objects: its stub manager is
 *         counted for the caller; S_FALSE for another task's; CO_E_OBJNOTREG or
 *         CO_E_OBJNOTCONNECTED
 */
HRES API REMLOOKUPSHUNK(LPUNK obj, LPUNK FAR *ident, SHUNK FAR *to)
{
    LPETASK t = task_rec();
    LPSMGR m;
    PMFACE FAR *o;
    GUID g;
    int i;
    mem_zero(to, sizeof *to);
    if (ident)
        *ident = NULL;
    if (!t)
        return CO_E_OBJNOTREG;
    if (smgr_of(obj, FALSE, &m) == S_OK) {
        i = shunk_of(t, NULL, m);
        *to = *shunk_at(t, i);
        sm_addref(m);
        if (ident)
            *ident = to->ident;
        return S_OK;
    }
    ole_guid(&g, 8);
    if (obj->v->QueryInterface(obj, &g, (void FAR * FAR *)&o) != S_OK)
        return CO_E_OBJNOTREG;
    i = shunk_of(t, (LPUNK)OF_FACE(o), NULL);
    o->v->Release(o);
    if (i < 0)
        return CO_E_OBJNOTCONNECTED;
    *to = *shunk_at(t, i);
    if (ident)
        *ident = to->ident;
    return S_FALSE;
}

/**
 * @brief The running task's proxy manager for an object: the one it has
 * already, or a new one.
 * @param oid the object's number
 * @param held TRUE when a strong connection has been counted already (see
 *         attach)
 * @param pm receives the proxy manager, counted for the caller
 * @return S_OK, E_OUTOFMEMORY, or attach's error
 */
static HRES pmgr_for(DWORD oid, BOOL held, LPPMGR FAR *pm)
{
    LPETASK t = task_rec();
    SHUNK FAR *s;
    LPPMGR m = NULL;
    HRES r;
    int i;
    for (i = 0; (s = shunk_at(t, i)) != NULL; i++)
        if (!s->stub && s->oid == oid && ((LPPMGR)s->ident)->chan) {
            m = (LPPMGR)s->ident;
            ADDREF(m->outer);
            r = attach(m, oid, held);
            if (r != S_OK) {
                RELEASE(m->outer);
                return r;
            }
            *pm = m;
            return S_OK;
        }
    m = pmgr_new(NULL, NULL);
    if (!m)
        return E_OUTOFMEMORY;
    r = attach(m, oid, held);
    if (r != S_OK) {
        pi_release((LPUNK)m);
        return r;
    }
    *pm = m;
    return S_OK;
}

/**
 * @brief Gets an interface of an object by its number: of the object itself
 * when it is the running task's, else a proxy.
 * @param oid the object's number
 * @param flags how it was marshalled, MSHLFLAGS_: with FLAG_NORMAL the packet's
 *         connection goes over to the caller
 * @param iid the interface
 * @param pp receives the interface, counted for the caller
 * @return S_OK, CO_E_OBJNOTREG when the object is not there any more, or
 *         another error
 */
static HRES reach(DWORD oid, DWORD flags, RGUID iid, void FAR * FAR *pp)
{
    OIDENT FAR *e = oid_entry(oid);
    LPSMGR s;
    LPPMGR m;
    LPUNK o;
    HRES r;
    if (!e)
        return CO_E_OBJNOTREG;
    if (is_mine(e)) {
        s = e->stub;
        sm_addref(s);
        o = s->obj;
        r = o ? o->v->QueryInterface(o, iid, pp) : CO_E_OBJNOTCONNECTED;
        if (flags == FLAG_NORMAL)
            sm_sub(s, STRONG, FALSE);
        sm_release(s);
        return r;
    }
    r = pmgr_for(oid, flags == FLAG_NORMAL, &m);
    if (r != S_OK)
        return r;
    o = m->outer;
    r = establish(m, iid, pp);
    RELEASE(o);
    return r;
}

/* ---- what the rest of the library asks for ---- */

/**
 * @brief Makes an object known to other tasks, with a strong connection that
 * keeps it alive.
 * @param obj the object
 * @param oid receives its number
 * @return S_OK, CO_E_OBJISREG when it is known already, or smgr_of's error
 */
HRES rem_register(LPUNK obj, DWORD FAR *oid)
{
    LPSMGR m;
    HRES r;
    if (smgr_of(obj, FALSE, &m) == S_OK)
        return CO_E_OBJISREG;
    r = smgr_of(obj, TRUE, &m);
    if (r != S_OK)
        return r;
    sm_add(m, STRONG);
    *oid = m->oid;
    return S_OK;
}

/**
 * @brief The counterpart of rem_register: disconnects the object from all other
 * tasks.
 * @param obj the object, not used
 * @param oid its number
 */
void rem_revoke(LPUNK obj, DWORD oid)
{
    OIDENT FAR *e = oid_entry(oid);
    (void)obj;
    if (e && is_mine(e))
        sm_disconnect(e->stub);
}

/**
 * @brief Gets an interface of an object that another task, or this one, has
 * registered.
 * @param oid the object's number
 * @param iid the interface
 * @param pp receives the interface, counted for the caller, or NULL
 * @return as reach
 */
HRES rem_connect(DWORD oid, RGUID iid, void FAR * FAR *pp)
{
    *pp = NULL;
    return reach(oid, FLAG_STRONG, iid, pp);
}

/**
 * @brief An object of another task's is gone: the proxy managers for it are cut
 * off.
 * @param oid the object's number
 */
void rem_gone(DWORD oid)
{
    LPETASK t = task_rec();
    SHUNK FAR *s;
    int i;
    for (i = 0; (s = shunk_at(t, i)) != NULL; i++)
        if (!s->stub && s->oid == oid)
            pm_cut((LPPMGR)s->ident);
}

/**
 * @brief Another task has ended: the proxy managers for its objects are cut
 * off.
 * @param server its hidden window and its handle, as in the table of objects
 */
void rem_died(DWORD server)
{
    LPETASK t = task_rec();
    SHUNK FAR *s;
    LPPMGR m;
    int i;
    for (i = 0; (s = shunk_at(t, i)) != NULL; i++) {
        m = (LPPMGR)s->ident;
        if (!s->stub && m->chan && m->chan->server == server)
            pm_cut(m);
    }
}

/**
 * @brief The running task ends: its objects are disconnected, its connections
 * to others given up, its message filter released and its window destroyed.
 * @param t the task's record
 */
void rem_end(LPETASK t)
{
    RPC FAR *r = t->rpc;
    SHUNK FAR *s;
    int i;
    LPUNK f;
    for (i = 0; (s = shunk_at(t, i)) != NULL; )
        if (s->stub)
            sm_disconnect(s->stub);     /* (takes itself out) */
        else
            pm_let_go((LPPMGR)shunk_at(t, i++)->ident);
    if (!r)
        return;
    f = r->filter;
    r->filter = NULL;
    lrpc_end(r);
    t->rpc = NULL;
    if (f)
        RELEASE(f);
    COMEMFREE(r, CTX_TASK);
}

/**
 * @brief COMPOBJ.27, CoRegisterMessageFilter: sets the object that decides what
 * happens with calls that come, and with others while the task waits.
 * @param filter the new message filter, counted here, or NULL for none
 * @param was receives the one before, whose count is then the caller's; NULL to
 *         have it released
 * @return S_OK, CO_E_NOTINITIALIZED, or E_OUTOFMEMORY
 */
HRES API COREGISTERMESSAGEFILTER(LPUNK filter, LPUNK FAR *was)
{
    LPETASK t = task_rec();
    RPC FAR *r;
    LPUNK old;
    if (was)
        *was = NULL;
    if (!t)
        return filter ? CO_E_NOTINITIALIZED : S_OK;
    r = rpc_of(t, FALSE);
    if (!r)
        return E_OUTOFMEMORY;
    old = r->filter;
    if (filter)
        ADDREF(filter);
    r->filter = filter;
    if (was)
        *was = old;
    else if (old)
        RELEASE(old);
    return S_OK;
}

/* ---- an object in a stream ---- */

#pragma pack(push, 1)
typedef struct WIRE {
    GUID  clsid;                        /* who takes it out again; none: we */
    DWORD oid, flags;
} WIRE;
#pragma pack(pop)

struct MARSHAL;
typedef struct MARSHALVTBL {            /* IMarshal */
    HRES  (CALLEE *QueryInterface)(struct MARSHAL FAR *, RGUID, void FAR * FAR *);
    DWORD (CALLEE *AddRef)(struct MARSHAL FAR *);
    DWORD (CALLEE *Release)(struct MARSHAL FAR *);
    HRES  (CALLEE *GetUnmarshalClass)(struct MARSHAL FAR *, RGUID, void FAR *, DWORD, void FAR *, DWORD, GUID FAR *);
    HRES  (CALLEE *GetMarshalSizeMax)(struct MARSHAL FAR *, RGUID, void FAR *, DWORD, void FAR *, DWORD, DWORD FAR *);
    HRES  (CALLEE *MarshalInterface)(struct MARSHAL FAR *, LPSTM, RGUID, void FAR *, DWORD, void FAR *, DWORD);
    HRES  (CALLEE *UnmarshalInterface)(struct MARSHAL FAR *, LPSTM, RGUID, void FAR * FAR *);
    HRES  (CALLEE *ReleaseMarshalData)(struct MARSHAL FAR *, LPSTM);
    HRES  (CALLEE *DisconnectObject)(struct MARSHAL FAR *, DWORD);
} MARSHALVTBL;
typedef struct MARSHAL { const MARSHALVTBL FAR *v; } MARSHAL;

/**
 * @brief Asks an object whether it marshals itself.
 * @param obj the object
 * @return its IMarshal, counted for the caller, or NULL
 */
static MARSHAL FAR *own_marshal(LPUNK obj)
{
    MARSHAL FAR *m = NULL;
    GUID g;
    ole_guid(&g, 3);
    return obj->v->QueryInterface(obj, &g, (void FAR * FAR *)&m) == S_OK ? m : NULL;
}

/**
 * @brief Makes an object of the class that reads packets which another object
 * has written itself.
 * @param clsid the class, from the packet
 * @param pm receives its IMarshal, counted for the caller
 * @return S_OK, or CoCreateInstance's error
 */
static HRES marshal_class(RGUID clsid, MARSHAL FAR * FAR *pm)
{
    GUID g;
    ole_guid(&g, 3);
    return COCREATEINSTANCE(clsid, NULL, INPROC_SERVER | 2, &g, (void FAR * FAR *)pm);
}

/**
 * @brief COMPOBJ.67, CoGetStandardMarshal. Microsoft's 2.03 does not have it
 * either.
 * @param iid not used
 * @param obj not used
 * @param ctx not used
 * @param pctx not used
 * @param flags not used
 * @param pp not used
 * @return E_UNEXPECTED
 */
HRES API COGETSTANDARDMARSHAL(RGUID iid, LPUNK obj, DWORD ctx, void FAR *pctx, DWORD flags, LPUNK FAR *pp)
{
    (void)iid, (void)obj, (void)ctx, (void)pctx, (void)flags, (void)pp;
    return E_UNEXPECTED;
}

/**
 * @brief COMPOBJ.8, CoMarshalInterface: writes a packet into a stream from
 * which another task can get an interface. An object that marshals itself
 * writes its own; one of another task's is passed on as that; the rest get a
 * number and a stub manager.
 * @param s the stream, written to where it is
 * @param iid the interface
 * @param obj the object
 * @param ctx where the packet goes: 0, this computer
 * @param pctx NULL
 * @param flags how often it can be read: MSHLFLAGS_NORMAL once,
 *         MSHLFLAGS_TABLESTRONG and MSHLFLAGS_TABLEWEAK until
 *         CoReleaseMarshalData
 * @return S_OK, E_INVALIDARG, CO_E_OBJNOTCONNECTED, or the error of the stream
 *         or the object
 */
HRES API COMARSHALINTERFACE(LPSTM s, RGUID iid, LPUNK obj, DWORD ctx, void FAR *pctx, DWORD flags)
{
    MARSHAL FAR *own;
    LPSMGR m;
    PMFACE FAR *o;
    WIRE w;
    DWORD kind;
    HRES r;
    if (!ISVALIDINTERFACE(s) || !ISVALIDINTERFACE(obj) || ctx || flags > FLAG_WEAK)
        return E_INVALIDARG;
    mem_zero(&w, sizeof w);
    w.flags = flags;
    own = own_marshal(obj);
    if (own) {
        r = own->v->GetUnmarshalClass(own, iid, obj, ctx, pctx, flags, &w.clsid);
        if (r == S_OK)
            r = s->v->Write(s, &w, sizeof w, NULL);
        if (r == S_OK)
            r = own->v->MarshalInterface(own, s, iid, obj, ctx, pctx, flags);
        own->v->Release(own);
        return r;
    }
    /* somebody else's object, passed on: it stays his */
    ole_guid(&w.clsid, 8);
    if (obj->v->QueryInterface(obj, &w.clsid, (void FAR * FAR *)&o) == S_OK) {
        LPPMGR p = OF_FACE(o);
        mem_zero(&w.clsid, sizeof w.clsid);
        w.oid = p->oid;
        r = p->chan ? far_lock(p->chan, TRUE, flags == FLAG_WEAK ? WEAK : STRONG, FALSE) : CO_E_OBJNOTCONNECTED;
        o->v->Release(o);
        return r == S_OK ? s->v->Write(s, &w, sizeof w, NULL) : r;
    }
    mem_zero(&w.clsid, sizeof w.clsid);
    r = smgr_of(obj, TRUE, &m);
    if (r != S_OK)
        return r;
    kind = flags == FLAG_WEAK ? WEAK : STRONG;
    sm_add(m, kind);
    w.oid = m->oid;
    r = s->v->Write(s, &w, sizeof w, NULL);
    if (r != S_OK)
        sm_sub(m, kind, TRUE);
    return r;
}

/**
 * @brief Reads the 24 bytes every packet begins with.
 * @param s the stream
 * @param w receives them
 * @return S_OK, E_INVALIDARG when s is no interface, E_UNEXPECTED when there
 *         are fewer, or the stream's error
 */
static HRES wire_read(LPSTM s, WIRE FAR *w)
{
    DWORD n = 0;
    HRES r;
    if (!ISVALIDINTERFACE(s))
        return E_INVALIDARG;
    r = s->v->Read(s, w, sizeof *w, &n);
    return r != S_OK ? r : n == sizeof *w ? S_OK : E_UNEXPECTED;
}

/**
 * @brief COMPOBJ.9, CoUnmarshalInterface: gets an interface out of a packet
 * CoMarshalInterface has written.
 * @param s the stream, read where it is; behind the packet afterwards
 * @param iid the interface wanted
 * @param pp receives the interface, counted for the caller, or NULL
 * @return S_OK, E_INVALIDARG, CO_E_OBJNOTREG when the object is gone, or
 *         another error
 */
HRES API COUNMARSHALINTERFACE(LPSTM s, RGUID iid, void FAR * FAR *pp)
{
    MARSHAL FAR *m;
    WIRE w;
    HRES r;
    if (IsBadWritePtr(pp, sizeof *pp))
        return E_INVALIDARG;
    *pp = NULL;
    r = wire_read(s, &w);
    if (r != S_OK)
        return r;
    if (ISEQUALGUID(&w.clsid, &GUID_NULL))
        return reach(w.oid, w.flags, iid, pp);
    r = marshal_class(&w.clsid, &m);
    if (r != S_OK)
        return r;
    r = m->v->UnmarshalInterface(m, s, iid, pp);
    m->v->Release(m);
    return r;
}

/**
 * @brief COMPOBJ.16, CoReleaseMarshalData: a packet that will not be read, or
 * not any more, no longer holds on to its object.
 * @param s the stream, positioned at the packet
 * @return S_OK, CO_E_OBJNOTREG when the object is gone, or another error
 */
HRES API CORELEASEMARSHALDATA(LPSTM s)
{
    MARSHAL FAR *m;
    OIDENT FAR *e;
    LPCHAN c;
    WIRE w;
    DWORD kind;
    HRES r = wire_read(s, &w);
    if (r != S_OK)
        return r;
    if (!ISEQUALGUID(&w.clsid, &GUID_NULL)) {
        r = marshal_class(&w.clsid, &m);
        if (r == S_OK) {
            r = m->v->ReleaseMarshalData(m, s);
            m->v->Release(m);
        }
        return r;
    }
    e = oid_entry(w.oid);
    if (!e)
        return CO_E_OBJNOTREG;
    kind = w.flags == FLAG_WEAK ? WEAK : STRONG;
    if (is_mine(e)) {
        sm_sub(e->stub, kind, TRUE);
        return S_OK;
    }
    r = REMCONNECTTOOBJECT(w.oid, &c);
    if (r == S_OK) {
        r = far_lock(c, FALSE, kind, TRUE);
        c->v->Release(c);
    }
    return r;
}

/**
 * @brief COMPOBJ.15, CoDisconnectObject: cuts all other tasks off from one of
 * the running task's objects.
 * @param obj the object
 * @param reserved 0, passed on to an object that marshals itself
 * @return S_OK, also when nobody was connected, or E_INVALIDARG
 */
HRES API CODISCONNECTOBJECT(LPUNK obj, DWORD reserved)
{
    MARSHAL FAR *own;
    LPSMGR m;
    HRES r;
    if (!ISVALIDINTERFACE(obj))
        return E_INVALIDARG;
    own = own_marshal(obj);
    if (own) {
        r = own->v->DisconnectObject(own, reserved);
        own->v->Release(own);
        return r;
    }
    if (smgr_of(obj, FALSE, &m) == S_OK)
        sm_disconnect(m);
    return S_OK;
}

/**
 * @brief COMPOBJ.63, CoLockObjectExternal: holds on to an object as another
 * task would, so that it stays alive without one; or no longer.
 * @param obj the object, or a proxy of one
 * @param lock TRUE to hold it, FALSE to let it go
 * @param last TRUE when it may be disconnected with the last connection
 * @return S_OK, E_INVALIDARG, or an error
 */
HRES API COLOCKOBJECTEXTERNAL(LPUNK obj, BOOL lock, BOOL last)
{
    PMFACE FAR *o;
    LPSMGR m;
    GUID g;
    HRES r;
    if (!ISVALIDINTERFACE(obj))
        return E_INVALIDARG;
    ole_guid(&g, 8);
    if (obj->v->QueryInterface(obj, &g, (void FAR * FAR *)&o) == S_OK) {
        r = o->v->LockConnection(o, lock, last);
        o->v->Release(o);
        return r;
    }
    r = smgr_of(obj, lock, &m);
    if (r != S_OK)
        return lock ? r : S_OK;
    if (lock)
        sm_add(m, STRONG);
    else
        sm_sub(m, STRONG, last);
    return S_OK;
}

/**
 * @brief COMPOBJ.28, CoIsHandlerConnected: is a handler connected to its
 * object? Something that is no handler counts as connected.
 * @param obj the handler
 * @return TRUE when it is, FALSE when not or obj is no interface
 */
BOOL API COISHANDLERCONNECTED(LPUNK obj)
{
    PMFACE FAR *o;
    GUID g;
    BOOL yes = TRUE;
    if (!ISVALIDINTERFACE(obj))
        return FALSE;
    ole_guid(&g, 8);
    if (obj->v->QueryInterface(obj, &g, (void FAR * FAR *)&o) == S_OK) {
        yes = o->v->IsConnected(o);
        o->v->Release(o);
    }
    return yes;
}
