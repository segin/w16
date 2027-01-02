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

int same_guid(RGUID a, RGUID b)
{
    const DWORD FAR *x = (const DWORD FAR *)a, FAR *y = (const DWORD FAR *)b;
    return x[0] == y[0] && x[1] == y[1] && x[2] == y[2] && x[3] == y[3];
}

void FAR *task_new(WORD n)
{
    BYTE FAR *p = (BYTE FAR *)COMEMALLOC(n, CTX_TASK, 0);
    WORD i;
    if (p)
        for (i = 0; i < n; i++)
            p[i] = 0;
    return p;
}

void task_free(void FAR *p)
{
    if (p)
        COMEMFREE(p, CTX_TASK);
}

int __cdecl FAR o2_init(WORD inst)
{
    o2_inst = (HINSTANCE)inst;
    UnlockData(0);
    return 1;
}

/** @brief OLE2.5 */
int API WEP(int how)
{
    (void)how;
    return 1;
}

/** @brief OLE2.1 */
DWORD API OLEBUILDVERSION(void)
{
    return COBUILDVERSION();
}

/** @brief OLE2.2: once more, S_FALSE, when the task has done it before. */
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
    e.oleinits = 1;
    SETETASK(t, &e);
    return OK;
}

/** @brief OLE2.3 */
void API OLEUNINITIALIZE(void)
{
    ETASK e;
    HTASK t;
    if (!LOOKUPETASK(&t, &e) || !e.oleinits)
        return;
    e.oleinits--;
    SETETASK(t, &e);
    if (!e.oleinits)
        COUNINITIALIZE();
}

/** @brief OLE2.31 */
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

static HRES METHOD f_query(FACTORY FAR *f, RGUID iid, void FAR * FAR *pp)
{
    OUT0(pp);
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, &iid_factory))
        return E_NOIFACE;
    f->refs++;
    *pp = f;
    return OK;
}
static DWORD METHOD f_addref(FACTORY FAR *f) { return ++f->refs; }
static DWORD METHOD f_release(FACTORY FAR *f)
{
    DWORD n = --f->refs;
    if (!n)
        task_free(f);
    return n;
}

/** @brief One of the library's own objects. Its identifier's first number says
 * which; the rest is the same in all. */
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
    /* monikers, links, the default handler: parts that are to come */
    return E_NOTIMPL;
}
static HRES METHOD f_lock(FACTORY FAR *f, BOOL on)
{
    (void)f;
    (void)on;
    return OK;
}
#define F(f) ((const void FAR *)(f))
static const void FAR *const factory_v[] = { F(f_query), F(f_addref), F(f_release), F(f_create), F(f_lock) };

/** @brief OLE2.4. Any class is served: one that is not ours gets the default
 * handler. */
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

/** @brief OLE2.72 */
BOOL API WISVALIDHANDLE16(HANDLE h, WORD type)
{
    (void)h;
    (void)type;
    return TRUE;
}

/** @brief OLE2.100 */
void FAR *API MAKEDEBUGSTREAM(short margin, short tab, BOOL plain)
{
    (void)margin;
    (void)tab;
    (void)plain;
    return 0;
}
