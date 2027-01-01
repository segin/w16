/**
 * @file class.c
 * @brief Class objects: those registered, for their own task and for others,
 *        and those got from libraries and servers; the libraries a task has
 *        loaded for that.
 */
#include "co.h"

#define CLSCTX_INPROC_SERVER    1L
#define CLSCTX_INPROC_HANDLER   2L
#define CLSCTX_LOCAL_SERVER     4L
#define CLSCTX_ALL              7L
#define REGCLS_SINGLEUSE        0L
#define REGCLS_MULTIPLEUSE      1L
#define REGCLS_MULTI_SEPARATE   2L

#define PATH_MAX        260
#define COMMAND_MAX     244             /* a server's command line (3.1) */
#define CLASS_BUCKETS   17
#define CLASS_BLOCK     10
#define LIBS_MORE       8
#define START_YIELDS    9               /* how long a server may take to register */
#define NOTIFY_MSG      WM_USER         /* to a class object's window */

static COHEAD FAR *heads;               /* in shared memory */

/* ---- a task's map of class objects ---- */

static LPMAP map_new(void)
{
    LPMAP m = COMEMALLOC(sizeof(MAP), CTX_TASK, NULL);
    return m ? MAP_MAKE(CTX_TASK, sizeof(LPUNK), sizeof(GUID), CLASS_BLOCK, MKVDEFAULTHASHKEY, CLASS_BUCKETS, m)
             : NULL;
}

static LPUNK map_get(LPMAP m, RGUID clsid)
{
    LPUNK p = NULL;
    if (m)
        MAP_LOOKUP(clsid, sizeof *clsid, &p, m);
    return p;
}

/** @brief Puts an object in a map, counted, the one before released. */
static BOOL map_put(LPMAP FAR *pm, RGUID clsid, LPUNK p)
{
    LPUNK was;
    if (!*pm)
        *pm = map_new();
    if (!*pm)
        return FALSE;
    was = map_get(*pm, clsid);
    ADDREF(p);
    if (!MAP_SETAT(clsid, sizeof *clsid, &p, *pm)) {
        RELEASE(p);
        return FALSE;
    }
    if (was)
        RELEASE(was);
    return TRUE;
}

static void map_drop(LPMAP m, RGUID clsid)
{
    LPUNK p = map_get(m, clsid);
    if (!p)
        return;
    MAP_REMOVEKEY(clsid, sizeof *clsid, m);
    RELEASE(p);
}

/* ---- those registered ---- */

static COHEAD FAR *head_of(RGUID clsid, BOOL make)
{
    COHEAD FAR *h;
    for (h = heads; h; h = h->next)
        if (ISEQUALGUID(&h->clsid, clsid))
            return h;
    if (!make)
        return NULL;
    h = COMEMALLOC(sizeof *h, CTX_SHARED, NULL);
    if (!h)
        return NULL;
    mem_zero(h, sizeof *h);
    h->clsid = *clsid;
    h->next = heads;
    heads = h;
    return h;
}

/** @brief Tells a node's window, if it has one. */
static void tell(LPCONODE n)
{
    if (n->notify && IsWindow((HWND)LOWORD(n->notify)))
        SendMessage((HWND)LOWORD(n->notify), NOTIFY_MSG, 0, 0);
}

/** @brief Takes a node out of its list, and its class's head when it was the
 *         last. */
static void node_free(LPCONODE n)
{
    COHEAD FAR *h = n->head, FAR * FAR *ph;
    LPCONODE FAR *pp;
    for (pp = &h->first; *pp; pp = &(*pp)->next)
        if (*pp == n) {
            *pp = n->next;
            break;
        }
    COMEMFREE(n, CTX_SHARED);
    if (h->first)
        return;
    for (ph = &heads; *ph; ph = &(*ph)->next)
        if (*ph == h) {
            *ph = h->next;
            break;
        }
    COMEMFREE(h, CTX_SHARED);
}

static LPCONODE node_new(RGUID clsid, LPUNK obj, DWORD oid, DWORD ctx, DWORD flags, WORD is16)
{
    COHEAD FAR *h = head_of(clsid, TRUE);
    LPCONODE n;
    if (!h)
        return NULL;
    n = COMEMALLOC(sizeof *n, CTX_SHARED, NULL);
    if (!n)
        return NULL;
    mem_zero(n, sizeof *n);
    h->flags = flags;
    n->head = h;
    n->next = h->first;
    h->first = n;
    n->oid = oid;
    n->obj = obj;
    n->clsctx = ctx;
    n->avail = oid != 0;
    n->task = GetCurrentTask();
    n->is16 = is16;
    return n;
}

/** @brief Whether this task registered an object for its own use. */
static BOOL registered_here(RGUID clsid, LPUNK obj)
{
    COHEAD FAR *h = head_of(clsid, FALSE);
    LPCONODE n;
    for (n = h ? h->first : NULL; n; n = n->next)
        if (n->obj == obj && n->task == GetCurrentTask() && (n->clsctx & CLSCTX_INPROC_SERVER))
            return TRUE;
    return FALSE;
}

/** @brief COMPOBJ.5. @param reg receives what COREVOKECLASSOBJECT takes */
HRES API COREGISTERCLASSOBJECT(RGUID clsid, LPUNK obj, DWORD ctx, DWORD flags, DWORD FAR *reg)
{
    LPETASK t;
    LPCONODE n;
    DWORD oid = 0;
    HRES r;
    if (IsBadWritePtr(reg, sizeof *reg))
        return E_INVALIDARG;
    *reg = 0;
    if (!ISVALIDINTERFACE(obj) || (ctx & ~CLSCTX_ALL) || (ctx & CLSCTX_INPROC_HANDLER) ||
        flags > REGCLS_MULTI_SEPARATE || ((ctx & CLSCTX_INPROC_SERVER) && flags == REGCLS_SINGLEUSE))
        return E_INVALIDARG;
    t = task_rec();
    if (!t)
        return E_OUTOFMEMORY;
    if (flags == REGCLS_MULTIPLEUSE)
        ctx |= CLSCTX_INPROC_SERVER;
    if (ctx & CLSCTX_LOCAL_SERVER) {
        r = rem_register(obj, &oid);
        if (r != S_OK)
            return r;
    }
    n = node_new(clsid, obj, oid, ctx, flags, TRUE);
    if (n) {
        ADDREF(obj);
        if (!(ctx & CLSCTX_INPROC_SERVER) || map_put(&t->servers, clsid, obj)) {
            *reg = (DWORD)n;
            return S_OK;
        }
        node_free(n);
        RELEASE(obj);
    }
    if (oid)
        rem_revoke(obj, oid);
    return E_OUTOFMEMORY;
}

/** @brief COMPOBJ.6. */
HRES API COREVOKECLASSOBJECT(DWORD reg)
{
    LPCONODE n = (LPCONODE)reg;
    LPETASK t = task_rec();
    LPUNK obj;
    GUID clsid;
    HRES r = S_OK;
    DWORD ctx, oid;
    if (!reg)
        return E_INVALIDARG;
    obj = n->obj;
    ctx = n->clsctx;
    oid = n->oid;
    clsid = n->head->clsid;
    tell(n);
    node_free(n);
    if (oid)
        rem_revoke(obj, oid);
    if (t && (ctx & CLSCTX_INPROC_SERVER)) {
        if (map_get(t->servers, &clsid) == obj)
            map_drop(t->servers, &clsid);
        else
            r = E_UNEXPECTED;           /* (another one registered over it) */
    }
    RELEASE(obj);
    return r;
}

/** @brief A task ended without revoking its class objects: they are gone. */
void classes_forget_task(HTASK task)
{
    COHEAD FAR *h, FAR *hn;
    LPCONODE n, nn;
    for (h = heads; h; h = hn) {
        hn = h->next;
        for (n = h->first; n; n = nn) {
            nn = n->next;
            if (n->task == task)
                node_free(n);
        }
    }
}

/** @brief COMPOBJ.159: a 32-bit server's class object (OLE2THK.DLL). */
BOOL API ADDCOINFO(DWORD oid, LPUNK obj, DWORD ctx, DWORD FAR *reg, DWORD flags, RGUID clsid)
{
    LPCONODE n = node_new(clsid, obj, oid, ctx, flags, FALSE);
    *reg = (DWORD)n;
    return n != NULL;
}

/** @brief COMPOBJ.165: takes it out again. @param clsid and the rest receive what
 *         it was, each may be NULL */
HRES API DELETECOINFO(DWORD reg, GUID FAR *clsid, DWORD FAR *oid, LPUNK FAR *obj, DWORD FAR *ctx)
{
    LPCONODE n = (LPCONODE)reg;
    if (IsBadReadPtr(n, sizeof *n))
        return E_INVALIDARG;
    if (clsid)
        *clsid = n->head->clsid;
    if (oid)
        *oid = n->oid;
    if (obj)
        *obj = n->obj;
    if (ctx)
        *ctx = n->clsctx;
    node_free(n);
    return S_OK;
}

/** @brief COMPOBJ.99. */
BOOL API MYREMISFACTORYREGISTERED(RGUID clsid, LPUNK obj)
{
    COHEAD FAR *h = head_of(clsid, FALSE);
    LPCONODE n;
    for (n = h ? h->first : NULL; n; n = n->next)
        if (n->obj == obj)
            return TRUE;
    return FALSE;
}

/** @brief COMPOBJ.87: this task's class object for others. Each of the addresses
 *         may be NULL. @param used TRUE for one that was taken already, too
 *  @return S_FALSE if there is none */
HRES API REMGETINFOFORCID(RGUID clsid, DWORD FAR *flags, LPUNK FAR *factory, DWORD FAR * FAR *notify,
                          DWORD FAR * FAR *avail, BOOL used)
{
    COHEAD FAR *h = head_of(clsid, FALSE);
    LPCONODE n;
    for (n = h ? h->first : NULL; n; n = n->next)
        if (n->task == GetCurrentTask() && n->oid && (used || n->avail))
            break;
    if (!n)
        return S_FALSE;
    if (flags)
        *flags = h->flags;
    if (notify)
        *notify = &n->notify;
    if (avail)
        *avail = &n->avail;
    if (!factory)
        return S_OK;
    *factory = NULL;
    if (!n->is16)
        return E_NOINTERFACE;
    return n->obj->v->QueryInterface(n->obj, &IID_ICLASSFACTORY, (void FAR * FAR *)factory);
}

HRES API MYREMGETINFOFORCID(RGUID clsid, DWORD FAR *flags, LPUNK FAR *factory, DWORD FAR * FAR *notify,
                            DWORD FAR * FAR *avail, BOOL used)
{
    return REMGETINFOFORCID(clsid, flags, factory, notify, avail, used);
}

/** @brief COMPOBJ.169: another task's class object that can still be had.
 *  @param take TRUE to take it: one for a single use is then no other's */
HRES API MYREMLOOKUPFACTORY(RGUID clsid, BOOL take, DWORD FAR *oid)
{
    COHEAD FAR *h = head_of(clsid, FALSE);
    LPCONODE n;
    for (n = h ? h->first : NULL; n; n = n->next)
        if (n->avail && n->task != GetCurrentTask() && IsTask(n->task))
            break;
    if (!n)
        return CO_E_OBJNOTREG;
    *oid = n->oid;
    if (take && h->flags == REGCLS_SINGLEUSE) {
        n->avail = 0;
        tell(n);
    }
    return S_OK;
}

/* ---- the libraries a task has loaded ---- */

static LIBENT FAR *lib_slot(LPETASK t, HINSTANCE h)
{
    WORD i;
    for (i = 0; t->libs && i < t->libs->n; i++)
        if (t->libs->e[i].h == h)
            return &t->libs->e[i];
    return NULL;
}

/** @brief A free slot, the table made or made longer for it. */
static LIBENT FAR *lib_new(LPETASK t)
{
    LIBENT FAR *e = lib_slot(t, 0), FAR *more;
    WORD n;
    if (e)
        return e;
    if (!t->libs) {
        t->libs = COMEMALLOC(sizeof(LIBS), CTX_TASK, NULL);
        if (!t->libs)
            return NULL;
        mem_zero(t->libs, sizeof(LIBS));
    }
    n = t->libs->n;
    more = COMEMALLOC((n + LIBS_MORE) * (DWORD)sizeof(LIBENT), CTX_TASK, NULL);
    if (!more)
        return NULL;
    mem_zero(more, (n + LIBS_MORE) * sizeof(LIBENT));
    mem_copy(more, t->libs->e, n * sizeof(LIBENT));
    COMEMFREE(t->libs->e, CTX_TASK);
    t->libs->e = more;
    t->libs->n = n + LIBS_MORE;
    return &more[n];
}

/** @brief COMPOBJ.10. However often a task loads a library, KERNEL counts one.
 *  @param autofree TRUE if COFREEUNUSEDLIBRARIES may free it
 *  @return its instance, or LoadLibrary's error (below 32) */
HINSTANCE API COLOADLIBRARY(LPSTR name, BOOL autofree)
{
    LPETASK t = task_rec();
    LIBENT FAR *e;
    HINSTANCE h;
    WORD mode;
    if (!t)
        return 0;
    mode = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    h = LoadLibrary(name);
    SetErrorMode(mode);
    if (h < HINSTANCE_ERROR)
        return h;
    e = lib_slot(t, h);
    if (e)
        FreeLibrary(h);
    else {
        e = lib_new(t);
        if (!e) {
            FreeLibrary(h);
            return 0;
        }
        e->h = h;
        e->loads = e->autofree = 0;
        e->canunload = GetProcAddress(h, "DllCanUnloadNow");
    }
    e->loads++;
    if (autofree)
        e->autofree++;
    return h;
}

static void lib_drop(LIBENT FAR *e)
{
    HINSTANCE h = e->h;
    mem_zero(e, sizeof *e);
    FreeLibrary(h);
}

/** @brief COMPOBJ.11. */
void API COFREELIBRARY(HINSTANCE h)
{
    LPETASK t = task_rec();
    LIBENT FAR *e = t && h ? lib_slot(t, h) : NULL;
    if (e && !--e->loads)
        lib_drop(e);
}

/** @brief COMPOBJ.12. */
void API COFREEALLLIBRARIES(void)
{
    LPETASK t = task_rec();
    LIBS FAR *l = t ? t->libs : NULL;
    WORD i;
    if (!l)
        return;
    t->libs = NULL;
    for (i = 0; i < l->n; i++)
        if (l->e[i].h)
            lib_drop(&l->e[i]);
    COMEMFREE(l->e, CTX_TASK);
    COMEMFREE(l, CTX_TASK);
}

/** @brief Releases the class objects a task has from libraries. @param all TRUE
 *         for those it registered too: it ends */
void classes_flush(LPETASK t, BOOL all)
{
    LPMAP FAR *pm = &t->handlers, m;
    DWORD pos;
    GUID clsid;
    LPUNK p;
    WORD k;
    for (k = 0; k < 2; k++, pm = &t->servers) {
        m = *pm;
        if (!m)
            continue;
        pos = MAP_START(m);
        while (pos) {
            MAP_NEXT(&pos, &clsid, NULL, &p, m);
            if (!p || (!all && pm == &t->servers && registered_here(&clsid, p)))
                continue;
            MAP_REMOVEKEY(&clsid, sizeof clsid, m);
            RELEASE(p);
        }
        if (all) {
            *pm = NULL;
            MAP_REMOVEALL(m);
            COMEMFREE(m, CTX_TASK);
        }
    }
}

/** @brief COMPOBJ.17: libraries that say they have nothing left go; not with
 *         WIN.INI's [windows] AllowOptimalDllUnload=0, until the task ends. */
void API COFREEUNUSEDLIBRARIES(void)
{
    static int allow = -1;
    LPETASK t = task_rec();
    LIBENT FAR *e;
    WORD i;
    if (!t)
        return;
    classes_flush(t, FALSE);
    if (allow < 0)
        allow = GetProfileInt("windows", "AllowOptimalDllUnload", 1) != 0;
    for (i = 0; t->libs && i < t->libs->n; i++) {
        e = &t->libs->e[i];
        if (!e->h || e->loads != e->autofree || !e->canunload)
            continue;
        if (((HRES (FAR PASCAL *)(void))e->canunload)() == S_OK && allow && t->libs)
            lib_drop(&t->libs->e[i]);
    }
}

/* ---- getting a class object ---- */

static LPSTR base_name(LPSTR path)
{
    LPSTR p, last = path;
    for (p = path; *p; p = AnsiNext(p))
        if (*p == '\\' || *p == '/' || *p == ':')
            last = p + 1;
    return last;
}

/** @brief A library's error as a result. */
static HRES load_error(HINSTANCE h)
{
    switch ((WORD)h) {
    case 0:
    case 8:
        return E_OUTOFMEMORY;
    case 2:
    case 3:
        return CO_E_DLLNOTFOUND;
    case 10:
    case 11:
    case 12:
    case 13:
        return CO_E_WRONGOSFORAPP;
    }
    return CO_E_ERRORINDLL;
}

/** @brief A library's class object, kept in the map until the library is free. */
static HRES from_library(LPSTR path, LPMAP FAR *pm, RGUID clsid, RGUID iid, void FAR * FAR *pp)
{
    HINSTANCE h = COLOADLIBRARY(path, TRUE);
    HRES (FAR PASCAL *get)(RGUID, RGUID, void FAR * FAR *);
    LPUNK u;
    HRES r;
    if ((WORD)h == 2 || (WORD)h == 3) {
        LPSTR base = base_name(path);
        if (base != path)
            h = COLOADLIBRARY(base, TRUE);
    }
    if (h < HINSTANCE_ERROR)
        return load_error(h);
    get = (HRES (FAR PASCAL *)(RGUID, RGUID, void FAR * FAR *))GetProcAddress(h, "DllGetClassObject");
    if (!get) {
        COFREELIBRARY(h);
        return CO_E_ERRORINDLL;
    }
    r = get(clsid, iid, pp);
    if (r != S_OK) {
        COFREELIBRARY(h);
        return r;
    }
    u = *pp;
    if (u->v->QueryInterface(u, &IID_IUNKNOWN, (void FAR * FAR *)&u) == S_OK) {
        map_put(pm, clsid, u);
        RELEASE(u);
    }
    return S_OK;
}

/** @brief The library of a class, by its 16-bit key or its 32-bit one. */
static HRES library_of(RGUID clsid, LPCSTR key, LPCSTR key32, LPSTR path)
{
    LPSTR base;
    HRES r = class_value(clsid, key, path, PATH_MAX);
    if (r == S_OK)
        return r;
    r = class_value(clsid, key32, path, PATH_MAX);
    if (r != S_OK)
        return r;
    /* (those two have 16-bit ones of other names) */
    base = base_name(path);
    if (!lstrcmpi(base, "ole32.dll"))
        lstrcpy(path, "ole2.dll");
    else if (!lstrcmpi(base, "oleprx32.dll"))
        lstrcpy(path, "ole2prox.dll");
    return S_OK;
}

static HRES get_inproc(LPETASK t, RGUID clsid, BOOL handler, RGUID iid, void FAR * FAR *pp)
{
    char path[PATH_MAX];
    LPMAP FAR *pm;
    LPUNK u;
    HRES r;
    if (!t)
        return REGDB_E_CLASSNOTREG;
    pm = handler ? &t->handlers : &t->servers;
    u = map_get(*pm, clsid);
    if (u)
        return u->v->QueryInterface(u, iid, pp);
    r = handler ? library_of(clsid, "InprocHandler", "InprocHandler32", path)
                : library_of(clsid, "InprocServer", "InprocServer32", path);
    if (r != S_OK && handler && COISOLE1CLASS(clsid)) {
        lstrcpy(path, "ole2.dll");
        r = S_OK;
    }
    return r == S_OK ? from_library(path, pm, clsid, iid, pp) : r;
}

/** @brief Starts a class's server. */
static HRES start_server(RGUID clsid)
{
    char cmd[COMMAND_MAX + 16], FAR *p = cmd, FAR *prog;
    WORD e, mode, i;
    HRES r = class_value(clsid, "LocalServer", cmd, COMMAND_MAX);
    if (r != S_OK)
        r = class_value(clsid, "LocalServer32", cmd, COMMAND_MAX);
    if (r != S_OK)
        return r;
    lstrcat(cmd, " -Embedding");
    while (*p == ' ')
        p++;
    mode = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    e = WinExec(p, SW_SHOWNORMAL);
    if (e == 2 || e == 3) {
        /* once more without its folder */
        for (prog = p, i = 0; p[i] && p[i] != ' '; i++)
            if (p[i] == '\\' || p[i] == '/')
                prog = p + i + 1;
        if (prog != p)
            e = WinExec(prog, SW_SHOWNORMAL);
    }
    SetErrorMode(mode);
    if (e > 32)
        return S_OK;
    if (e == 2 || e == 3)
        return CO_E_APPNOTFOUND;
    return e == 0 || e == 8 ? E_OUTOFMEMORY : e >= 10 && e <= 13 ? CO_E_WRONGOSFORAPP : CO_E_APPDIDNTREG;
}

static HRES get_local(RGUID clsid, RGUID iid, void FAR * FAR *pp)
{
    DWORD oid;
    WORD i;
    HRES r;
    if (MYREMLOOKUPFACTORY(clsid, TRUE, &oid) != S_OK) {
        r = start_server(clsid);
        if (r != S_OK)
            return r;
        for (i = 0; MYREMLOOKUPFACTORY(clsid, TRUE, &oid) != S_OK; i++) {
            if (i == START_YIELDS)
                return CO_E_APPDIDNTREG;
            Yield();
        }
    }
    return rem_connect(oid, iid, pp);
}

/** @brief COMPOBJ.7. */
HRES API COGETCLASSOBJECT(RGUID want, DWORD ctx, void FAR *reserved, RGUID iid, void FAR * FAR *pp)
{
    LPETASK t = task_rec();
    GUID clsid;
    HRES r;
    if (IsBadWritePtr(pp, sizeof *pp))
        return E_INVALIDARG;
    *pp = NULL;
    if (reserved || !ctx || (ctx & ~CLSCTX_ALL))
        return E_INVALIDARG;
    if (ISEQUALGUID(want, &GUID_NULL))
        return CO_E_CANTDETERMINECLASS;
    r = COGETTREATASCLASS(want, &clsid);
    if (!SUCCEEDED(r))
        return r;
    r = REGDB_E_CLASSNOTREG;
    if (ctx & CLSCTX_INPROC_SERVER) {
        r = get_inproc(t, &clsid, FALSE, iid, pp);
        if (r == S_OK)
            return r;
    }
    if (ctx & CLSCTX_INPROC_HANDLER) {
        r = get_inproc(t, &clsid, TRUE, iid, pp);
        if (r == S_OK)
            return r;
    }
    if (ctx & CLSCTX_LOCAL_SERVER)
        r = get_local(&clsid, iid, pp);
    return r;
}

/** @brief COMPOBJ.13. */
HRES API COCREATEINSTANCE(RGUID clsid, LPUNK outer, DWORD ctx, RGUID iid, void FAR * FAR *pp)
{
    FACTORY FAR *f;
    HRES r;
    if (IsBadWritePtr(pp, sizeof *pp))
        return E_INVALIDARG;
    *pp = NULL;
    if (outer) {
        if (!ISVALIDINTERFACE(outer))
            return E_INVALIDARG;
        if (!ISEQUALGUID(iid, &IID_IUNKNOWN))
            return CLASS_E_NOAGGREGATION;
    }
    r = COGETCLASSOBJECT(clsid, ctx, NULL, &IID_ICLASSFACTORY, (void FAR * FAR *)&f);
    if (r != S_OK)
        return r;
    r = f->v->CreateInstance(f, outer, iid, pp);
    f->v->Release(f);
    return r;
}
