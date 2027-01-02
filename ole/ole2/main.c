/**
 * @file main.c
 * @brief The library loaded, a task's OleInitialize, and the classes it has.
 */
#include "o2.h"

HINSTANCE o2_inst;

#define OLE_GUID(n) { n, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } }
const GUID guid_null = { 0, 0, 0, { 0, 0, 0, 0, 0, 0, 0, 0 } };
const GUID iid_unknown = OLE_GUID(0), iid_factory = OLE_GUID(1), iid_marshal = OLE_GUID(3), iid_lockbytes = OLE_GUID(0x0A),
           iid_storage = OLE_GUID(0x0B), iid_stream = OLE_GUID(0x0C), iid_pstream = OLE_GUID(0x109);

/**
 * @brief Compares two identifiers.
 * @param a the one
 * @param b the other
 * @return TRUE when they are the same
 */
int same_guid(RGUID a, RGUID b)
{
    const DWORD FAR *x = (const DWORD FAR *)a, FAR *y = (const DWORD FAR *)b;
    return x[0] == y[0] && x[1] == y[1] && x[2] == y[2] && x[3] == y[3];
}

/**
 * @brief Allocates memory of the running task's, filled with zeros.
 * @param n the bytes wanted
 * @return the memory, or 0
 */
void FAR *task_new(WORD n)
{
    BYTE FAR *p = (BYTE FAR *)COMEMALLOC(n, CTX_TASK, 0);
    WORD i;
    if (p)
        for (i = 0; i < n; i++)
            p[i] = 0;
    return p;
}

/**
 * @brief Frees memory of the running task's.
 * @param p the memory, may be 0
 */
void task_free(void FAR *p)
{
    if (p)
        COMEMFREE(p, CTX_TASK);
}

/**
 * @brief Called once by the library's entry point (entry.asm) when KERNEL has
 * loaded it.
 * @param inst the library's instance
 * @return 1: loading may go on
 */
int __cdecl FAR o2_init(WORD inst)
{
    o2_inst = (HINSTANCE)inst;
    UnlockData(0);
    return 1;
}

/**
 * @brief OLE2.5, the library's exit procedure, called by KERNEL before it
 * unloads the library. There is nothing to be done.
 * @param how WEP_SYSTEM_EXIT or WEP_FREE_DLL, not looked at
 * @return 1
 */
int API WEP(int how)
{
    (void)how;
    return 1;
}

/**
 * @brief OLE2.1, OleBuildVersion: which release of OLE 2 this library stands
 * for.
 * @return CoBuildVersion's answer: the major version in the high word, the
 *         minor one in the low word
 */
DWORD API OLEBUILDVERSION(void)
{
    return COBUILDVERSION();
}

/**
 * @brief OLE2.2, OleInitialize: gets the running task ready for OLE, and for
 * COM with CoInitialize. Further calls are only counted.
 * @param m the allocator the task is to have, or 0 for a standard one
 * @return OK the first time, NO (S_FALSE) when it was called before,
 *         E_WRONGCOMPOBJ when COMPOBJ.DLL is of another release, or
 *         CoInitialize's error
 */
HRES API OLEINITIALIZE(MALLOC_ FAR *m)
{
    ETASK e;
    HTASK t;
    HRES h;
    if (HIWORD(COBUILDVERSION()) != 23)
        return E_WRONGCOMPOBJ;
    if (LOOKUPETASK(&t, &e) && e.oleinits) {
        e.oleinits++;
        SETETASK(t, &e);
        return NO;
    }
    h = COINITIALIZE(m);
    if (BAD(h))
        return h;
    if (!LOOKUPETASK(&t, &e)) {
        COUNINITIALIZE();
        return E_MEMORY;
    }
    if (!rot_enter()) {
        COUNINITIALIZE();
        return E_MEMORY;
    }
    e.oleinits = 1;
    SETETASK(t, &e);
    return OK;
}

/**
 * @brief OLE2.3, OleUninitialize: the counterpart. The last one of the task's
 * calls CoUninitialize.
 */
void API OLEUNINITIALIZE(void)
{
    ETASK e;
    HTASK t;
    if (!LOOKUPETASK(&t, &e) || !e.oleinits)
        return;
    e.oleinits--;
    SETETASK(t, &e);
    if (!e.oleinits) {
        clip_leave();
        rot_leave();
        COUNINITIALIZE();
    }
}

/**
 * @brief OLE2.31, OleGetMalloc: the same as CoGetMalloc.
 * @param ctx 1 for the running task's allocator, 2 for the shared one
 * @param pp receives the allocator, which the caller releases
 * @return as CoGetMalloc
 */
HRES API OLEGETMALLOC(DWORD ctx, MALLOC_ FAR * FAR *pp)
{
    return COGETMALLOC(ctx, pp);
}

/* ---- class objects ---- */

typedef struct FACTORY {
    const void FAR *v;
    DWORD refs;
    GUID  clsid;
} FACTORY;

/**
 * @brief QueryInterface of a class object: IUnknown and IClassFactory.
 * @param f the class object
 * @param iid the interface asked for
 * @param pp receives the class object, counted once more, or 0
 * @return OK, E_NOIFACE, or an error for a bad pp
 */
static HRES METHOD f_query(FACTORY FAR *f, RGUID iid, void FAR * FAR *pp)
{
    OUT0(pp);
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, &iid_factory))
        return E_NOIFACE;
    f->refs++;
    *pp = f;
    return OK;
}
/**
 * @brief IClassFactory's AddRef.
 * @param f the class object
 * @return the new count
 */
static DWORD METHOD f_addref(FACTORY FAR *f) { return ++f->refs; }
/**
 * @brief IClassFactory's Release: with the last one the class object goes.
 * @param f the class object
 * @return the new count
 */
static DWORD METHOD f_release(FACTORY FAR *f)
{
    DWORD n = --f->refs;
    if (!n)
        task_free(f);
    return n;
}

/**
 * @brief IClassFactory's CreateInstance: makes one of the library's own objects.
 * The first number of the class's identifier says which; the rest is the same in
 * all. There are those that read the packets of streams and ILockBytes on
 * memory, and empty monikers.
 * @param f the class object
 * @param outer the object it is to be a part of, or 0
 * @param iid the interface wanted
 * @param pp receives the object, counted for the caller, or 0
 * @return OK, E_ARG, E_NOIFACE, E_MEMORY, or E_NOTIMPL for the classes that are
 *         still to come
 */
static HRES METHOD f_create(FACTORY FAR *f, UNK FAR *outer, RGUID iid, void FAR * FAR *pp)
{
    GUID c = f->clsid;
    DWORD n = c.d1;
    OUT0(pp);
    if (!ISVALIDIID(iid) || (outer && !ISVALIDINTERFACE(outer)))
        return E_ARG;
    c.d1 = 0;
    if (same_guid(&c, &iid_unknown) && (n == 0x301 || n == 0x302))
        return outer ? E_NOIFACE : reader_new(n == 0x302, iid, pp);
    if (same_guid(&c, &iid_unknown) && (n == 0x303 || n == 0x304 || n == 0x305 || n == 0x309))
        return outer ? E_NOIFACE : mk_create(n, iid, pp);
    /* links, the default handler: parts that are to come */
    return E_NOTIMPL;
}
/**
 * @brief IClassFactory's LockServer. There is nothing to be done.
 * @param f the class object, not used
 * @param on not used
 * @return OK
 */
static HRES METHOD f_lock(FACTORY FAR *f, BOOL on)
{
    (void)f;
    (void)on;
    return OK;
}
#define F(f) ((const void FAR *)(f))
static const void FAR *const factory_v[] = { F(f_query), F(f_addref), F(f_release), F(f_create), F(f_lock) };

/**
 * @brief OLE2.4, DllGetClassObject: gives COMPOBJ.DLL the class object for a
 * class this library is registered for. Any class is taken, as one that is not
 * OLE's own gets the default handler.
 * @param clsid the class
 * @param iid the interface wanted, IClassFactory most of the time
 * @param pp receives the class object, counted for the caller, or 0
 * @return OK, E_ARG, E_NOIFACE or E_MEMORY
 */
HRES API DLLGETCLASSOBJECT(RGUID clsid, RGUID iid, void FAR * FAR *pp)
{
    FACTORY FAR *f;
    OUT0(pp);
    if (!ISVALIDIID(iid))
        return E_ARG;
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, &iid_factory))
        return E_NOIFACE;
    f = (FACTORY FAR *)task_new(sizeof *f);
    if (!f)
        return E_MEMORY;
    f->v = factory_v;
    f->refs = 1;
    f->clsid = *clsid;
    *pp = f;
    return OK;
}

/* ---- what is left of Microsoft's debug version ---- */

/**
 * @brief OLE2.72, would look whether a handle is good in Microsoft's debug
 * version.
 * @param h the handle, not used
 * @param type what it is of, not used
 * @return TRUE
 */
BOOL API WISVALIDHANDLE16(HANDLE h, WORD type)
{
    (void)h;
    (void)type;
    return TRUE;
}

/**
 * @brief OLE2.100, would make a stream for messages in Microsoft's debug
 * version.
 * @param margin not used
 * @param tab not used
 * @param plain not used
 * @return 0: there is none
 */
void FAR *API MAKEDEBUGSTREAM(short margin, short tab, BOOL plain)
{
    (void)margin;
    (void)tab;
    (void)plain;
    return 0;
}
