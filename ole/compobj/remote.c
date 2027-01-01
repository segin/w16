/**
 * @file remote.c
 * @brief Objects used from other tasks. NOT WRITTEN YET: what is here keeps the
 *        rest of the library whole (ARCHITECTURE.md 16.14, stage 2); every call
 *        that needs another task fails.
 */
#include "co.h"

static WORD oids;

/** @brief Makes an object known to other tasks. */
HRES rem_register(LPUNK obj, DWORD FAR *oid)
{
    (void)obj;
    *oid = MAKELONG(0, ++oids);
    return S_OK;
}

void rem_revoke(LPUNK obj, DWORD oid)
{
    (void)obj, (void)oid;
}

/** @brief Connects to another task's object. */
HRES rem_connect(DWORD oid, RGUID iid, void FAR * FAR *pp)
{
    (void)oid, (void)iid;
    *pp = NULL;
    return CO_E_OBJNOTCONNECTED;
}

/** @brief A task ends: its message filter goes. */
void rem_end(LPETASK t)
{
    RPC FAR *r = t->rpc;
    t->rpc = NULL;
    if (!r)
        return;
    if (r->filter)
        RELEASE(r->filter);
    COMEMFREE(r, CTX_TASK);
}

/** @brief COMPOBJ.27. @param was receives the one before, its count the
 *         caller's; NULL: it is released */
HRES API COREGISTERMESSAGEFILTER(LPUNK filter, LPUNK FAR *was)
{
    LPETASK t = task_rec();
    LPUNK old = NULL;
    if (was)
        *was = NULL;
    if (!t)
        return filter ? CO_E_NOTINITIALIZED : S_OK;
    if (!t->rpc) {
        t->rpc = COMEMALLOC(sizeof(RPC), CTX_TASK, NULL);
        if (!t->rpc)
            return E_OUTOFMEMORY;
        mem_zero(t->rpc, sizeof(RPC));
    }
    old = t->rpc->filter;
    if (filter)
        ADDREF(filter);
    t->rpc->filter = filter;
    if (was)
        *was = old;
    else if (old)
        RELEASE(old);
    return S_OK;
}

/** @brief COMPOBJ.67: 3.1 has none either. */
HRES API COGETSTANDARDMARSHAL(RGUID iid, LPUNK obj, DWORD ctx, void FAR *pctx, DWORD flags, LPUNK FAR *pp)
{
    (void)iid, (void)obj, (void)ctx, (void)pctx, (void)flags, (void)pp;
    return E_UNEXPECTED;
}

HRES API COMARSHALINTERFACE(LPSTM s, RGUID iid, LPUNK obj, DWORD ctx, void FAR *pctx, DWORD flags)
{
    (void)iid, (void)pctx;
    if (!ISVALIDINTERFACE(s) || !ISVALIDINTERFACE(obj) || ctx || flags > 2)
        return E_INVALIDARG;
    return E_FAIL;
}

HRES API COUNMARSHALINTERFACE(LPSTM s, RGUID iid, void FAR * FAR *pp)
{
    (void)iid;
    if (!IsBadWritePtr(pp, sizeof *pp))
        *pp = NULL;
    return ISVALIDINTERFACE(s) ? E_FAIL : E_INVALIDARG;
}

HRES API CORELEASEMARSHALDATA(LPSTM s)
{
    return ISVALIDINTERFACE(s) ? E_FAIL : E_INVALIDARG;
}

HRES API CODISCONNECTOBJECT(LPUNK obj, DWORD reserved)
{
    (void)reserved;
    return ISVALIDINTERFACE(obj) ? S_OK : E_INVALIDARG;
}

HRES API COLOCKOBJECTEXTERNAL(LPUNK obj, BOOL lock, BOOL last)
{
    (void)lock, (void)last;
    return ISVALIDINTERFACE(obj) ? E_FAIL : E_INVALIDARG;
}

BOOL API COISHANDLERCONNECTED(LPUNK obj)
{
    (void)obj;
    return TRUE;
}
