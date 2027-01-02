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

/**
 * @brief Called once by the library's entry point (entry.asm) when KERNEL has
 * loaded it.
 * @param inst the library's instance
 * @return 1: loading may go on
 */
int __cdecl FAR co_init(WORD inst)
{
    co_inst = (HINSTANCE)inst;
    UnlockData(0);
    return 1;
}

/**
 * @brief COMPOBJ.74, the library's exit procedure, called by KERNEL before it
 * unloads the library.
 * @param how WEP_SYSTEM_EXIT when Windows ends: nothing is freed then, as
 *         everything goes
 * @return 1
 */
int API WEP(int how)
{
    if (how != WEP_SYSTEM_EXIT)
        malloc_exit();
    return 1;
}

/**
 * @brief COMPOBJ.1, CoBuildVersion: which release of OLE 2 this library stands
 * for.
 * @return the major version, 23, in the high word, the minor one, 730, in the
 *         low word
 */
DWORD API COBUILDVERSION(void)
{
    return MAKELONG(730, 23);
}

/**
 * @brief COMPOBJ.168, the interface version OLE2THK.DLL asks for, to know
 * whether it can work with this library.
 * @return the version of Microsoft's 2.03
 */
DWORD API DWCOGETINTVERSION(void)
{
    return 0x01200136L;
}

/**
 * @brief Takes a task's record out of the list and frees it. What the record
 * points to is not released.
 * @param r the record
 */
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
 * @brief Finds a task's record. A task that ended without CoUninitialize leaves
 * its record behind, and its handle may be another task's by now: when the
 * record's allocator, which went with the task, is not there any more, the
 * record is dropped.
 * @param task the task
 * @return the record, or NULL when the task has none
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

/**
 * @brief The running task's record: what COMPOBJ.DLL knows of it since
 * CoInitialize.
 * @return the record, or NULL before CoInitialize
 */
LPETASK task_rec(void)
{
    REC NEAR *r = find(GetCurrentTask());
    return r ? &r->e : NULL;
}

/**
 * @brief COMPOBJ.94, gives a copy of the running task's record to OLE2.DLL and
 * OLE2THK.DLL.
 * @param task receives the running task
 * @param e receives the copy
 * @return TRUE, or FALSE before CoInitialize: then e is left as it was
 */
BOOL API LOOKUPETASK(HTASK FAR *task, LPETASK e)
{
    LPETASK t = task_rec();
    *task = GetCurrentTask();
    if (!t)
        return FALSE;
    *e = *t;
    return TRUE;
}

/**
 * @brief COMPOBJ.95, writes a task's record back, or makes one for a task that
 * has none.
 * @param task the task
 * @param e what the record is to hold
 * @return TRUE, or FALSE when there is no memory for a new one
 */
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

/**
 * @brief COMPOBJ.2, CoInitialize: makes the running task's record, with its
 * allocator. Further calls are only counted.
 * @param mal the allocator the task is to have, counted here, or NULL for a
 *         standard one
 * @return S_OK the first time, S_FALSE when it was called before, E_INVALIDARG
 *         for an mal that is no interface, or E_OUTOFMEMORY
 */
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

/**
 * @brief COMPOBJ.3, CoUninitialize: the counterpart. The last one of the task's
 * ends its connections, gives up its class objects, libraries and state, and
 * then its record; the allocator stays usable until that is done.
 */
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

/**
 * @brief COMPOBJ.34, CoGetCurrentProcess: a number for the running task that no
 * other task gets, also not a later one with the same handle.
 * @return the number, 0 before CoInitialize
 */
DWORD API COGETCURRENTPROCESS(void)
{
    LPETASK t = task_rec();
    return t ? t->id : 0;
}

/**
 * @brief COMPOBJ.110, CoSetState: keeps an object for the running task, in
 * place of the one kept before. OLE2DISP.DLL has its data in it.
 * @param p the object, counted here, or NULL for none
 * @return S_OK, or E_FAIL before CoInitialize
 */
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

/**
 * @brief COMPOBJ.115, CoGetState: the object CoSetState keeps for the running
 * task.
 * @param pp receives the object, counted for the caller; left as it was when
 *         there is none
 * @return S_OK, S_FALSE when there is none, or E_FAIL before CoInitialize
 */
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

/**
 * @brief COMPOBJ.117, RemoveW32sHandle: would forget a 32-bit program's handle.
 * There is nothing to do here, as Win32s's OLE2THK.DLL keeps those itself.
 * @param h the handle, not used
 * @return 0
 */
WORD API REMOVEW32SHANDLE(WORD h)
{
    (void)h;
    return 0;
}

/**
 * @brief COMPOBJ.154, ExportedStub: does nothing. It is there because programs
 * can import it.
 */
void API EXPORTEDSTUB(void)
{
}
