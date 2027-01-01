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

/** @brief The table, in shared memory, from the first CoInitialize on. */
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

/** @brief COMPOBJ.106. */
void FAR *API PGETLRPCDATA(WORD what)
{
    return what ? NULL : oids;          /* (1 to 3 are Win32s's) */
}

/** @brief An object's entry, NULL when it is not there any more. */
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

/** @brief COMPOBJ.83. @param oid receives 0 when the stub has one already */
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

/** @brief COMPOBJ.84: the object is gone; those who use it are told. */
HRES API REMFREEOID(DWORD oid)
{
    WORD i = LOWORD(oid);
    if (!oids || !oid || i >= OIDS || oids->e[i].oid != oid)
        return CO_E_OBJNOTREG;
    oids->e[i].oid = 0;
    tell_all(WM_USER + 7, oid);
    return S_OK;
}

/** @brief Is it an object of the current task? */
static BOOL is_mine(OIDENT FAR *e)
{
    return (HTASK)HIWORD(e->server) == GetCurrentTask();
}

/** @brief COMPOBJ.86. */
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

static SHUNK FAR *shunk_at(LPETASK t, int i)
{
    return t && t->shunks && i < t->shunks->n ? (SHUNK FAR *)(t->shunks->data + i * sizeof(SHUNK)) : NULL;
}

/** @brief The entry of an object or a proxy manager, which is told by both. */
static int shunk_of(LPETASK t, LPUNK ident, void FAR *stub)
{
    SHUNK FAR *s;
    int i;
    for (i = 0; (s = shunk_at(t, i)) != NULL; i++)
        if (stub ? s->stub == stub : s->ident == ident && !s->stub)
            return i;
    return -1;
}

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

static void ole_guid(GUID FAR *g, DWORD n)
{
    mem_zero(g, sizeof *g);
    g->d1 = n;
    g->d4[0] = 0xC0;
    g->d4[7] = 0x46;
}

/** @brief The library that knows an interface. */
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

static DWORD METHOD sm_addref(LPSMGR m)
{
    return ++m->refs;
}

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

static DWORD METHOD sm_release(LPSMGR m)
{
    if (--m->refs)
        return m->refs;
    m->refs = 1;
    stubs_free(m);
    COMEMFREE(m, CTX_TASK);
    return 0;
}

static HRES METHOD sm_query(LPSMGR m, RGUID iid, void FAR * FAR *pp)
{
    *pp = NULL;
    if (!iid_is(iid, 0) && !iid_is(iid, 6))
        return E_NOINTERFACE;
    m->refs++;
    *pp = m;
    return S_OK;
}

static void METHOD sm_setoid(LPSMGR m, DWORD oid)
{
    m->oid = oid;
}

static void METHOD sm_connect(LPSMGR m, LPUNK obj)
{
    LPUNK was = m->obj;
    if (obj)
        ADDREF(obj);
    m->obj = obj;
    if (was)
        RELEASE(was);
}

/** @brief Nobody else uses the object from now on. */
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

static DWORD METHOD sm_getoid(LPSMGR m)
{
    return m->oid;
}

static LPUNK METHOD sm_object(LPSMGR m, BOOL count)
{
    if (m->obj && count)
        ADDREF(m->obj);
    return m->obj;
}

/** @brief Objects that want to know who holds on to them (IExternalConnection). */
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

static void METHOD sm_add(LPSMGR m, DWORD kind)
{
    if (kind == STRONG) {
        m->strong++;
        tell_object(m, TRUE, FALSE);
    } else if (kind == WEAK)
        m->weak++;
}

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

/** @brief The stub for an interface, made when it is first called. */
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

/** @brief A call: one of the interface IStubManager is for us (0: is there such an
 *         interface, 1: a connection more or less), others are the stubs'. */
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

/** @brief An object's stub manager. @param make one, if there is none */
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

/** @brief A call has come for one of this task's objects (lrpc.c). */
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

/** @brief A connection more or less at the object's end. */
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

/** @brief Has the object an interface? */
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

/** @brief The proxies cut off; the object stays as it is. */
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

static DWORD METHOD pi_addref(LPUNK u)
{
    return ++((LPPMGR)u)->refs;
}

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

/** @brief The proxy for an interface, which the object is known, or said, to have. */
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

static HRES METHOD pm_query(void FAR *p, RGUID iid, void FAR * FAR *pp)
{
    LPUNK o = OF_FACE(p)->outer;
    return o->v->QueryInterface(o, iid, pp);
}

static DWORD METHOD pm_addref(void FAR *p)
{
    return ADDREF(OF_FACE(p)->outer);
}

static DWORD METHOD pm_release(void FAR *p)
{
    return RELEASE(OF_FACE(p)->outer);
}

/** @brief Connects to an object. @param held a strong connection came with it */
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

static HRES METHOD pm_connect(void FAR *p, DWORD oid, RGUID clsid)
{
    LPPMGR m = OF_FACE(p);
    if (clsid)
        m->clsid = *clsid;
    return attach(m, oid, FALSE);
}

/** @brief Starts the class's server and connects to a new object of it. */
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

/** @brief Whether the connection keeps the object alive. */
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

static void METHOD pm_classid(void FAR *p, GUID FAR *g)
{
    *g = OF_FACE(p)->clsid;
}

static DWORD METHOD pm_getoid(void FAR *p)
{
    return OF_FACE(p)->oid;
}

static BOOL METHOD pm_connected(void FAR *p)
{
    LPPMGR m = OF_FACE(p);
    return m->chan && m->chan->v->IsConnected(m->chan) == S_OK;
}

static HRES METHOD pm_establish(void FAR *p, RGUID iid, void FAR * FAR *pp)
{
    return establish(OF_FACE(p), iid, pp);
}

static void METHOD pm_disconnect(void FAR *p)
{
    pm_let_go(OF_FACE(p));
}

static const UNKVTBL FAR pi_vtbl = { pi_query, pi_addref, pi_release };
static const PMVTBL FAR pm_vtbl = { pm_query, pm_addref, pm_release, pm_server, pm_connect, pm_lock, pm_classid,
    pm_getoid, pm_connected, pm_establish, pm_disconnect };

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

/** @brief COMPOBJ.85: a handler's inner part. */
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

/** @brief COMPOBJ.97. @return S_OK an object of ours, its stub manager counted;
 *         S_FALSE one of another task's */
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

/** @brief This task's proxy manager for an object, or a new one. The caller has a
 *         count of it. @param held see attach() */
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

/** @brief One of this task's interfaces of an object, its own or a proxy. */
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

/** @brief Makes an object known to other tasks. */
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

void rem_revoke(LPUNK obj, DWORD oid)
{
    OIDENT FAR *e = oid_entry(oid);
    (void)obj;
    if (e && is_mine(e))
        sm_disconnect(e->stub);
}

/** @brief Connects to another task's object, or this one's. */
HRES rem_connect(DWORD oid, RGUID iid, void FAR * FAR *pp)
{
    *pp = NULL;
    return reach(oid, FLAG_STRONG, iid, pp);
}

/** @brief An object of another task's is gone. */
void rem_gone(DWORD oid)
{
    LPETASK t = task_rec();
    SHUNK FAR *s;
    int i;
    for (i = 0; (s = shunk_at(t, i)) != NULL; i++)
        if (!s->stub && s->oid == oid)
            pm_cut((LPPMGR)s->ident);
}

/** @brief So is a task. */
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

/** @brief A task ends: nobody uses its objects, it uses nobody's. */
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

/** @brief COMPOBJ.27. @param was receives the one before, its count the
 *         caller's; NULL: it is released */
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

/** @brief An object's own IMarshal, or NULL. */
static MARSHAL FAR *own_marshal(LPUNK obj)
{
    MARSHAL FAR *m = NULL;
    GUID g;
    ole_guid(&g, 3);
    return obj->v->QueryInterface(obj, &g, (void FAR * FAR *)&m) == S_OK ? m : NULL;
}

/** @brief An object of the class that takes the rest out of the stream. */
static HRES marshal_class(RGUID clsid, MARSHAL FAR * FAR *pm)
{
    GUID g;
    ole_guid(&g, 3);
    return COCREATEINSTANCE(clsid, NULL, INPROC_SERVER | 2, &g, (void FAR * FAR *)pm);
}

/** @brief COMPOBJ.67: 3.1 has none either. */
HRES API COGETSTANDARDMARSHAL(RGUID iid, LPUNK obj, DWORD ctx, void FAR *pctx, DWORD flags, LPUNK FAR *pp)
{
    (void)iid, (void)obj, (void)ctx, (void)pctx, (void)flags, (void)pp;
    return E_UNEXPECTED;
}

/** @brief COMPOBJ.8. */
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

static HRES wire_read(LPSTM s, WIRE FAR *w)
{
    DWORD n = 0;
    HRES r;
    if (!ISVALIDINTERFACE(s))
        return E_INVALIDARG;
    r = s->v->Read(s, w, sizeof *w, &n);
    return r != S_OK ? r : n == sizeof *w ? S_OK : E_UNEXPECTED;
}

/** @brief COMPOBJ.9. */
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

/** @brief COMPOBJ.16. */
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

/** @brief COMPOBJ.15. */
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

/** @brief COMPOBJ.63. */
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

/** @brief COMPOBJ.28. */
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
