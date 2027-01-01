/**
 * @file task.c
 * @brief The library's start and end, and the record it keeps of each task that
 *        called CoInitialize. OLE2.DLL reads and writes that record
 *        (LookupETask, SetETask).
 */
#include "co.h"

HINSTANCE co_inst;

/** A task's record in the library's own heap. */
typedef struct REC {
    struct REC NEAR *next;
    HTASK task;
    ETASK e;
} REC;
static REC NEAR *recs;
static WORD starts;                     /* how many CoInitialize made a record */

/** @brief The library is loaded (entry.asm). @return 0 fails the load */
int __cdecl FAR co_init(WORD inst)
{
    co_inst = (HINSTANCE)inst;
    UnlockData(0);
    return 1;
}

/** @brief COMPOBJ.74. */
int API WEP(int how)
{
    if (how != WEP_SYSTEM_EXIT)
        malloc_exit();
    return 1;
}

/** @brief COMPOBJ.1. */
DWORD API COBUILDVERSION(void)
{
    return MAKELONG(730, 23);
}

/** @brief COMPOBJ.168: what OLE2THK.DLL asks for. */
DWORD API DWCOGETINTVERSION(void)
{
    return 0x01200136L;
}

static void forget(REC NEAR *r)
{
    REC NEAR * FAR *pp;
    for (pp = &recs; *pp; pp = &(*pp)->next)
        if (*pp == r) {
            *pp = r->next;
            LocalFree((HLOCAL)(WORD)r);
            return;
        }
}

/**
 * @brief The current task's record.
 *
 * A task that ended without CoUninitialize leaves its record, and its handle
 * may come again: its allocator, which went with it, tells.
 */
static REC NEAR *find(HTASK task)
{
    REC NEAR *r;
    for (r = recs; r; r = r->next)
        if (r->task == task)
            break;
    if (r && !ISVALIDINTERFACE(r->e.task)) {
        classes_forget_task(task);
        forget(r);
        r = NULL;
    }
    return r;
}

LPETASK task_rec(void)
{
    REC NEAR *r = find(GetCurrentTask());
    return r ? &r->e : NULL;
}

/** @brief COMPOBJ.94. @param e receives a copy of the record @return FALSE
 *         without CoInitialize */
BOOL API LOOKUPETASK(HTASK FAR *task, LPETASK e)
{
    LPETASK t = task_rec();
    *task = GetCurrentTask();
    if (!t)
        return FALSE;
    *e = *t;
    return TRUE;
}

/** @brief COMPOBJ.95. */
BOOL API SETETASK(HTASK task, LPETASK e)
{
    REC NEAR *r = find(task);
    if (!r) {
        r = (REC NEAR *)LocalAlloc(LPTR, sizeof(REC));
        if (!r)
            return FALSE;
        r->task = task;
        r->next = recs;
        recs = r;
    }
    r->e = *e;
    return TRUE;
}

/** @brief COMPOBJ.2. @param mal the task's allocator, NULL for a standard one
 *  @return S_FALSE if it was called before */
HRES API COINITIALIZE(LPMAL mal)
{
    LPETASK t = task_rec();
    ETASK e;
    if (t) {
        t->inits++;
        return S_FALSE;
    }
    if (mal && !ISVALIDINTERFACE(mal))
        return E_INVALIDARG;
    mem_zero(&e, sizeof e);
    e.shared = shared_malloc();
    if (!e.shared || !oids_make())
        return E_OUTOFMEMORY;
    if (mal)
        mal->v->AddRef(mal);
    else if (COCREATESTANDARDMALLOC(CTX_TASK, &mal) != S_OK)
        return E_OUTOFMEMORY;
    e.shared->v->AddRef(e.shared);
    e.task = mal;
    e.inits = 1;
    e.id = MAKELONG(GetCurrentTask(), ++starts);
    if (SETETASK(GetCurrentTask(), &e))
        return S_OK;
    e.shared->v->Release(e.shared);
    mal->v->Release(mal);
    return E_OUTOFMEMORY;
}

/** @brief COMPOBJ.3. The last one gives everything back, while the record, and
 *         so the allocator, is still there for those called. */
void API COUNINITIALIZE(void)
{
    LPETASK t = task_rec();
    LPMAL mal, sh;
    LPUNK state;
    if (!t)
        return;
    if (t->inits > 1) {
        t->inits--;
        return;
    }
    rem_end(t);
    classes_flush(t, TRUE);
    COFREEALLLIBRARIES();
    state = t->state;
    t->state = NULL;
    if (state)
        RELEASE(state);
    mal = t->task;
    sh = t->shared;
    forget(find(GetCurrentTask()));
    sh->v->Release(sh);
    mal->v->Release(mal);
}

/** @brief COMPOBJ.34. */
DWORD API COGETCURRENTPROCESS(void)
{
    LPETASK t = task_rec();
    return t ? t->id : 0;
}

/** @brief COMPOBJ.110: an object kept for the task (OLE2DISP.DLL's). */
HRES API COSETSTATE(LPUNK p)
{
    LPETASK t = task_rec();
    LPUNK was;
    if (!t)
        return E_FAIL;
    was = t->state;
    if (p)
        ADDREF(p);
    t->state = p;
    if (was)
        RELEASE(was);
    return S_OK;
}

/** @brief COMPOBJ.115. @return S_FALSE, *pp as it was, if there is none */
HRES API COGETSTATE(LPUNK FAR *pp)
{
    LPETASK t = task_rec();
    if (!t)
        return E_FAIL;
    if (!t->state)
        return S_FALSE;
    ADDREF(t->state);
    *pp = t->state;
    return S_OK;
}

/** @brief COMPOBJ.117: for Win32s, whose handles its OLE2THK.DLL keeps. */
WORD API REMOVEW32SHANDLE(WORD h)
{
    (void)h;
    return 0;
}

/** @brief COMPOBJ.154. */
void API EXPORTEDSTUB(void)
{
}
