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

/**
 * @brief Makes an empty map from classes to their class objects, in the running
 * task's memory.
 * @return the map, or NULL when there is no memory
 */
static LPMAP map_new(void)
{
    LPMAP m = COMEMALLOC(sizeof(MAP), CTX_TASK, NULL);
    return m ? MAP_MAKE(CTX_TASK, sizeof(LPUNK), sizeof(GUID), CLASS_BLOCK, MKVDEFAULTHASHKEY, CLASS_BUCKETS, m)
             : NULL;
}

/**
 * @brief Looks for a class's object in a map.
 * @param m the map, may be NULL
 * @param clsid the class
 * @return the class object, not counted for the caller, or NULL
 */
static LPUNK map_get(LPMAP m, RGUID clsid)
{
    LPUNK p = NULL;
    if (m)
        MAP_LOOKUP(clsid, sizeof *clsid, &p, m);
    return p;
}

/**
 * @brief Puts a class's object into a map and counts it. The one that was there
 * is released.
 * @param pm the map; it is made when it is NULL
 * @param clsid the class
 * @param p the class object
 * @return TRUE, or FALSE when there is no memory
 */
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

/**
 * @brief Takes a class's object out of a map and releases it.
 * @param m the map, may be NULL
 * @param clsid the class
 */
static void map_drop(LPMAP m, RGUID clsid)
{
    LPUNK p = map_get(m, clsid);
    if (!p)
        return;
    MAP_REMOVEKEY(clsid, sizeof *clsid, m);
    RELEASE(p);
}

/* ---- those registered ---- */

/**
 * @brief Finds what heads the list of a class's registered class objects, in
 * shared memory.
 * @param clsid the class
 * @param make TRUE to make a head when there is none
 * @return the head, or NULL when there is none or no memory
 */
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

/**
 * @brief Tells the window that is registered with a class object that it has
 * been taken or revoked.
 * @param n the class object's node
 */
static void tell(LPCONODE n)
{
    if (n->notify && IsWindow((HWND)LOWORD(n->notify)))
        SendMessage((HWND)LOWORD(n->notify), NOTIFY_MSG, 0, 0);
}

/**
 * @brief Takes a registered class object out of its class's list and frees its
 * node, and the list's head with the last one. The object is not released.
 * @param n the node
 */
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

/**
 * @brief Adds a class object of the running task's to those registered. It is
 * not counted here.
 * @param clsid the class
 * @param obj the class object
 * @param oid its number for other tasks, 0 when it is for its own task only
 * @param ctx the contexts it is for, CLSCTX_
 * @param flags how often it can be had, REGCLS_
 * @param is16 FALSE for a 32-bit program's, which is never called from here
 * @return the node, or NULL when there is no memory
 */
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

/**
 * @brief Has the running task registered an object for its own use?
 * @param clsid the class
 * @param obj the class object
 * @return TRUE when it has
 */
static BOOL registered_here(RGUID clsid, LPUNK obj)
{
    COHEAD FAR *h = head_of(clsid, FALSE);
    LPCONODE n;
    for (n = h ? h->first : NULL; n; n = n->next)
        if (n->obj == obj && n->task == GetCurrentTask() && (n->clsctx & CLSCTX_INPROC_SERVER))
            return TRUE;
    return FALSE;
}

/**
 * @brief COMPOBJ.5, CoRegisterClassObject: makes a class object known to its
 * own task, to others, or both.
 * @param clsid the class
 * @param obj the class object, which is counted
 * @param ctx who it is for: CLSCTX_INPROC_SERVER, CLSCTX_LOCAL_SERVER or both
 * @param flags REGCLS_SINGLEUSE, REGCLS_MULTIPLEUSE or REGCLS_MULTI_SEPARATE
 * @param reg receives the number CoRevokeClassObject takes, 0 after an error
 * @return S_OK, CO_E_OBJISREG when the object is registered already,
 *         E_OUTOFMEMORY, or E_INVALIDARG
 */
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

/**
 * @brief COMPOBJ.6, CoRevokeClassObject: a class object cannot be had any more,
 * and is released.
 * @param reg the number CoRegisterClassObject gave
 * @return S_OK, E_UNEXPECTED when another one has been registered over it for
 *         its own task, or E_INVALIDARG for 0
 */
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

/**
 * @brief Takes out the class objects of a task that ended without revoking
 * them. They are not released, as their memory is gone.
 * @param task the task
 */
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

/**
 * @brief COMPOBJ.159, registers a 32-bit server's class object, for
 * OLE2THK.DLL.
 * @param oid the object's number for other tasks
 * @param obj the class object, never called from here
 * @param ctx the contexts it is for
 * @param reg receives the number DeleteCoInfo takes, 0 after an error
 * @param flags how often it can be had, REGCLS_
 * @param clsid the class
 * @return TRUE, or FALSE when there is no memory
 */
BOOL API ADDCOINFO(DWORD oid, LPUNK obj, DWORD ctx, DWORD FAR *reg, DWORD flags, RGUID clsid)
{
    LPCONODE n = node_new(clsid, obj, oid, ctx, flags, FALSE);
    *reg = (DWORD)n;
    return n != NULL;
}

/**
 * @brief COMPOBJ.165, takes out what AddCoInfo has registered, for OLE2THK.DLL.
 * The object is not released.
 * @param reg the number AddCoInfo gave
 * @param clsid receives the class, may be NULL
 * @param oid receives the object's number, may be NULL
 * @param obj receives the class object, may be NULL
 * @param ctx receives the contexts, may be NULL
 * @return S_OK, or E_INVALIDARG for a bad number
 */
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

/**
 * @brief COMPOBJ.99, is this object registered for a class, by any task?
 * @param clsid the class
 * @param obj the class object
 * @return TRUE when it is
 */
BOOL API MYREMISFACTORYREGISTERED(RGUID clsid, LPUNK obj)
{
    COHEAD FAR *h = head_of(clsid, FALSE);
    LPCONODE n;
    for (n = h ? h->first : NULL; n; n = n->next)
        if (n->obj == obj)
            return TRUE;
    return FALSE;
}

/**
 * @brief COMPOBJ.87, the running task's class object that is registered for
 * other tasks, with what is known of it.
 * @param clsid the class
 * @param flags receives REGCLS_, may be NULL
 * @param factory receives the object's IClassFactory, counted for the caller;
 *         NULL when it is not wanted
 * @param notify receives the place of the window that is told when it is taken
 *         or revoked, may be NULL
 * @param avail receives the place that says whether it can still be had, may be
 *         NULL
 * @param used TRUE to get one that has been taken already, too
 * @return S_OK, S_FALSE when there is none, E_NOINTERFACE for a 32-bit one, or
 *         QueryInterface's error
 */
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

/**
 * @brief COMPOBJ.156, RemGetInfoForCid under the name OLE2THK.DLL calls it by.
 * @param clsid the class
 * @param flags receives REGCLS_, may be NULL
 * @param factory receives the object's IClassFactory, or NULL when it is not
 *         wanted
 * @param notify receives the place of the window that is told, may be NULL
 * @param avail receives the place that says whether it can be had, may be NULL
 * @param used TRUE to get one that has been taken, too
 * @return as RemGetInfoForCid
 */
HRES API MYREMGETINFOFORCID(RGUID clsid, DWORD FAR *flags, LPUNK FAR *factory, DWORD FAR * FAR *notify,
                            DWORD FAR * FAR *avail, BOOL used)
{
    return REMGETINFOFORCID(clsid, flags, factory, notify, avail, used);
}

/**
 * @brief COMPOBJ.169, looks for another task's class object that can still be
 * had.
 * @param clsid the class
 * @param take TRUE to take it: one for a single use is then nobody else's
 * @param oid receives the object's number
 * @return S_OK, or CO_E_OBJNOTREG when there is none
 */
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

/**
 * @brief Looks for a library among those the task has loaded through
 * CoLoadLibrary.
 * @param t the task's record
 * @param h the library's instance, or 0 for a free place
 * @return its place in the list, or NULL
 */
static LIBENT FAR *lib_slot(LPETASK t, HINSTANCE h)
{
    WORD i;
    for (i = 0; t->libs && i < t->libs->n; i++)
        if (t->libs->e[i].h == h)
            return &t->libs->e[i];
    return NULL;
}

/**
 * @brief A free place in the task's list of libraries, which is made, or made
 * longer, for it.
 * @param t the task's record
 * @return the place, cleared, or NULL when there is no memory
 */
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

/**
 * @brief COMPOBJ.10, CoLoadLibrary: loads a library for the running task.
 * However often the task loads it, KERNEL counts one.
 * @param name the library's file
 * @param autofree TRUE when CoFreeUnusedLibraries may free it
 * @return its instance, LoadLibrary's error (below 32), or 0 before
 *         CoInitialize or without memory
 */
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

/**
 * @brief Takes a library out of the task's list and frees it.
 * @param e its place in the list
 */
static void lib_drop(LIBENT FAR *e)
{
    HINSTANCE h = e->h;
    mem_zero(e, sizeof *e);
    FreeLibrary(h);
}

/**
 * @brief COMPOBJ.11, CoFreeLibrary: the counterpart of CoLoadLibrary. The last
 * one frees the library.
 * @param h the library's instance; one the task has not loaded is left alone
 */
void API COFREELIBRARY(HINSTANCE h)
{
    LPETASK t = task_rec();
    LIBENT FAR *e = t && h ? lib_slot(t, h) : NULL;
    if (e && !--e->loads)
        lib_drop(e);
}

/**
 * @brief COMPOBJ.12, CoFreeAllLibraries: frees all libraries the running task
 * has loaded through CoLoadLibrary.
 */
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

/**
 * @brief Releases the class objects the task has got from libraries.
 * @param t the task's record
 * @param all TRUE when the task ends: those it has registered itself are
 *         released, too, and the maps freed
 */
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

/**
 * @brief COMPOBJ.17, CoFreeUnusedLibraries: asks the libraries that were loaded
 * with autofree whether they can go (DllCanUnloadNow), and frees those that
 * can. With AllowOptimalDllUnload=0 in WIN.INI's [windows] they are asked, but
 * stay until the task ends.
 */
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

/**
 * @brief A file's name without its path.
 * @param path the path
 * @return the name, in path
 */
static LPSTR base_name(LPSTR path)
{
    LPSTR p, last = path;
    for (p = path; *p; p = AnsiNext(p))
        if (*p == '\\' || *p == '/' || *p == ':')
            last = p + 1;
    return last;
}

/**
 * @brief Changes LoadLibrary's error into a result.
 * @param h what LoadLibrary returned, below 32
 * @return E_OUTOFMEMORY, CO_E_DLLNOTFOUND, CO_E_WRONGOSFORAPP, or
 *         CO_E_ERRORINDLL
 */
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

/**
 * @brief Loads a class's library and gets the class object from it. A library
 * that is not in its folder is looked for again by its name alone.
 * @param path the library's file
 * @param pm the task's map, which keeps the class object until the library is
 *         free
 * @param clsid the class
 * @param iid the interface wanted
 * @param pp receives the class object, counted for the caller
 * @return S_OK, load_error's result, CO_E_ERRORINDLL without DllGetClassObject,
 *         or that function's error
 */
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

/**
 * @brief Looks up which library has a class. Where the 32-bit key names OLE's
 * own libraries, the 16-bit ones of other names are meant.
 * @param clsid the class
 * @param key the 16-bit key, InprocServer or InprocHandler
 * @param key32 the 32-bit one, looked at when the other is not there
 * @param path receives the library's file, PATH_MAX bytes
 * @return S_OK, or the database's error
 */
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

/**
 * @brief Gets a class object that runs in the caller's own task: one it has
 * already, else one from the class's library.
 * @param t the running task's record
 * @param clsid the class
 * @param handler TRUE for the class's handler, FALSE for its server
 * @param iid the interface wanted
 * @param pp receives the class object, counted for the caller
 * @return S_OK, or REGDB_E_CLASSNOTREG or another error
 */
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

/**
 * @brief Starts a class's server program with -Embedding. A program that is not
 * in its folder is tried again by its name alone.
 * @param clsid the class
 * @return S_OK when it has been started, CO_E_APPNOTFOUND, CO_E_WRONGOSFORAPP,
 *         E_OUTOFMEMORY, CO_E_APPDIDNTREG, or the database's error
 */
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

/**
 * @brief Gets a class object from another task. Its program is started when
 * there is none, and gets some time to register it.
 * @param clsid the class
 * @param iid the interface wanted
 * @param pp receives a proxy for the class object, counted for the caller
 * @return S_OK, CO_E_APPDIDNTREG when the program does not register it, or
 *         another error
 */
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

/**
 * @brief COMPOBJ.7, CoGetClassObject: a class's object, from the nearest place
 * the caller allows: a server library, a handler library, then a server
 * program. A class that is treated as another is looked for as that one.
 * @param want the class
 * @param ctx where it may come from, CLSCTX_
 * @param reserved NULL
 * @param iid the interface wanted, IClassFactory most of the time
 * @param pp receives the class object, counted for the caller, or NULL
 * @return S_OK, E_INVALIDARG, CO_E_CANTDETERMINECLASS for GUID_NULL, or the
 *         error of the last place that was tried
 */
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

/**
 * @brief COMPOBJ.13, CoCreateInstance: a new object of a class: gets the class
 * object, has it make one, and releases it again.
 * @param clsid the class
 * @param outer the object it is to be a part of, or NULL
 * @param ctx where the class object may come from, CLSCTX_
 * @param iid the interface wanted; IUnknown when there is an outer
 * @param pp receives the object, counted for the caller, or NULL
 * @return S_OK, E_INVALIDARG, CLASS_E_NOAGGREGATION for another interface with
 *         an outer, or the error of CoGetClassObject or CreateInstance
 */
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
