/**
 * @file lrpc.c
 * @brief Calls between tasks (ARCHITECTURE.md 16.14, stage 2): a packet in
 *        shared memory, posted to a hidden window of the other task; the
 *        caller waits in a loop that lets calls back to it through and asks
 *        its message filter about everything else.
 */
#include "co.h"

#define MSG_CALL        (WM_USER + 0)   /* posted, answered by one of those below */
#define MSG_SEND        (WM_USER + 1)   /* sent: answered in place */
#define MSG_NOWAIT      (WM_USER + 2)   /* posted, no answer */
#define MSG_DONE        (WM_USER + 3)
#define MSG_REJECTED    (WM_USER + 4)
#define MSG_LATER       (WM_USER + 5)
#define MSG_DONE2       (WM_USER + 6)
#define MSG_GONE        (WM_USER + 7)   /* an object is not there any more */
#define MSG_DIED        (WM_USER + 8)   /* nor is a task */
#define MSG_PING        (WM_USER + 9)
#define MSG_CALL32      (WM_USER + 12)
#define MSG_SEND32      (WM_USER + 13)
#define MSG_PROBE       (WM_USER + 14)
#define MSG_FAILED      (WM_USER + 15)
#define DEEPEST         10              /* calls within calls */
#define POSTS           48              /* to a full queue */
#define WINDOWS         64              /* tasks at a time */
#define PULSE           1               /* the timer that lets a wait look up */
#define RETRY           0x100           /* the one of a call to be made again, + its slot */
#define HEAD            (sizeof(PKT) - 2)

static const char wnd_class[] = "LrpcWndClass";
static BOOL registered;
static HWND windows[WINDOWS];
static HWND monitor;
static DWORD calls;                     /* so far: each has its number */

/**
 * @brief Is an identifier one of OLE's own, {n-0000-0000-C000-000000000046}?
 * @param iid the identifier
 * @param n its first number
 * @return TRUE when it is that one
 */
BOOL iid_is(RGUID iid, DWORD n)
{
    return iid->d1 == n && !iid->d2 && !iid->d3 && iid->d4[0] == 0xC0 && iid->d4[7] == 0x46 &&
           !iid->d4[1] && !iid->d4[2] && !iid->d4[3] && !iid->d4[4] && !iid->d4[5] && !iid->d4[6];
}

/* ---- the message filter ---- */

struct FILTER;
typedef struct FILTERVTBL {
    HRES  (CALLEE *QueryInterface)(struct FILTER FAR *, RGUID, void FAR * FAR *);
    DWORD (CALLEE *AddRef)(struct FILTER FAR *);
    DWORD (CALLEE *Release)(struct FILTER FAR *);
    DWORD (CALLEE *HandleInComingCall)(struct FILTER FAR *, DWORD, HTASK, DWORD, DWORD);
    DWORD (CALLEE *RetryRejectedCall)(struct FILTER FAR *, HTASK, DWORD, DWORD);
    DWORD (CALLEE *MessagePending)(struct FILTER FAR *, HTASK, DWORD, DWORD);
} FILTERVTBL;
typedef struct FILTER { const FILTERVTBL FAR *v; } FILTER;

/**
 * @brief COMPOBJ.161, CoHandleIncomingCall: asks the running task's message
 * filter what to do with a call that has come.
 * @param caller the calling task's window
 * @param type what kind of call it is, CALLTYPE_
 * @param reserved passed on to the filter
 * @return 0 it is to be carried out, 1 it is rejected, 2 the caller is to try
 *         again later; always 0 without a filter and for calls that cannot be
 *         refused
 */
WORD API COHANDLEINCOMINGCALL(HWND caller, WORD type, DWORD reserved)
{
    LPETASK t = task_rec();
    FILTER FAR *f = t && t->rpc ? (FILTER FAR *)t->rpc->filter : NULL;
    DWORD r, waited;
    if (!f)
        return 0;
    waited = t->rpc->depth ? GetTickCount() - t->rpc->since : 0;
    f->v->AddRef(f);
    r = f->v->HandleInComingCall(f, type, IsWindow(caller) ? GetWindowTask(caller) : 0, waited, reserved);
    f->v->Release(f);
    if (InSendMessage() || type == 3 || type == 5)
        return 0;                       /* (those cannot be refused) */
    return r == 1 || r == 2 ? (WORD)r : 0;
}

/* ---- the packet as a stream ---- */

struct PSTM;
typedef struct PSTMVTBL {
    HRES  (CALLEE *QueryInterface)(struct PSTM FAR *, RGUID, void FAR * FAR *);
    DWORD (CALLEE *AddRef)(struct PSTM FAR *);
    DWORD (CALLEE *Release)(struct PSTM FAR *);
    HRES  (CALLEE *Read)(struct PSTM FAR *, void FAR *, DWORD, DWORD FAR *);
    HRES  (CALLEE *Write)(struct PSTM FAR *, const void FAR *, DWORD, DWORD FAR *);
    HRES  (CALLEE *Seek)(struct PSTM FAR *, long, long, DWORD, DWORD FAR *);
    HRES  (CALLEE *SetSize)(struct PSTM FAR *, DWORD, DWORD);
    HRES  (CALLEE *CopyTo)(struct PSTM FAR *, LPSTM, DWORD, DWORD, DWORD FAR *, DWORD FAR *);
    HRES  (CALLEE *Commit)(struct PSTM FAR *, DWORD);
    HRES  (CALLEE *Revert)(struct PSTM FAR *);
    HRES  (CALLEE *LockRegion)(struct PSTM FAR *, DWORD, DWORD, DWORD, DWORD, DWORD);
    HRES  (CALLEE *UnlockRegion)(struct PSTM FAR *, DWORD, DWORD, DWORD, DWORD, DWORD);
    HRES  (CALLEE *Stat)(struct PSTM FAR *, void FAR *, DWORD);
    HRES  (CALLEE *Clone)(struct PSTM FAR *, LPSTM FAR *);
} PSTMVTBL;
typedef struct PSTM {
    const PSTMVTBL FAR *v;
    DWORD refs;
    LPPKT p;                            /* NULL: it is with the other task for good */
    DWORD at;
    BOOL  own;                          /* freed with the stream */
} PSTM;
typedef PSTM FAR *LPPSTM;
#define STG_E_MEDIUMFULL        0x80030070L
#define STG_E_INVALIDFUNCTION   0x80030001L

/**
 * @brief IStream's QueryInterface on a packet: gives out IUnknown and IStream.
 * @param s the stream
 * @param iid the interface asked for
 * @param pp receives the stream, counted once more, or NULL
 * @return S_OK or E_NOINTERFACE
 */
static HRES METHOD ps_query(LPPSTM s, RGUID iid, void FAR * FAR *pp)
{
    *pp = NULL;
    if (!iid_is(iid, 0) && !iid_is(iid, 0x0C))
        return E_NOINTERFACE;
    s->refs++;
    *pp = s;
    return S_OK;
}

/**
 * @brief IStream's AddRef on a packet.
 * @param s the stream
 * @return the new count
 */
static DWORD METHOD ps_addref(LPPSTM s)
{
    return ++s->refs;
}

/**
 * @brief IStream's Release on a packet: with the last one the stream goes, and
 * the packet with it when it is the stream's own.
 * @param s the stream
 * @return the new count
 */
static DWORD METHOD ps_release(LPPSTM s)
{
    if (--s->refs)
        return s->refs;
    if (s->own && s->p)
        LRPC_SHAREDMEMFREE(s->p);
    COMEMFREE(s, CTX_TASK);
    return 0;
}

/**
 * @brief IStream's Read on a packet.
 * @param s the stream, whose position goes on
 * @param to receives the bytes
 * @param cb how many are wanted
 * @param got receives how many there were, may be NULL
 * @return S_OK, also at the end
 */
static HRES METHOD ps_read(LPPSTM s, void FAR *to, DWORD cb, DWORD FAR *got)
{
    DWORD n = s->p && s->at < s->p->len ? s->p->len - s->at : 0;
    if (n > cb)
        n = cb;
    if (n)
        mem_copy(to, s->p->data + (WORD)s->at, (WORD)n);
    s->at += n;
    if (got)
        *got = n;
    return S_OK;
}

/**
 * @brief Makes room in a packet. It keeps its address: a block below 64 KB
 * keeps its selector when it grows.
 * @param s the stream
 * @param cb the bytes of data there is to be room for
 * @return TRUE, or FALSE when there is no memory or the packet is gone
 */
static BOOL room_for(LPPSTM s, DWORD cb)
{
    LPPKT q;
    DWORD room;
    if (!s->p)
        return FALSE;
    if (cb <= s->p->room)
        return TRUE;
    room = (cb + 0x7F) & ~0x7FL;
    q = LRPC_SHAREDMEMREALLOC(s->p, HEAD + room);
    if (!q)
        return FALSE;
    s->p = q;
    q->room = room;
    return TRUE;
}

/**
 * @brief IStream's Write on a packet, which grows for it.
 * @param s the stream, whose position goes on
 * @param from the bytes
 * @param cb how many
 * @param put receives how many were written, all or 0, may be NULL
 * @return S_OK, or STG_E_MEDIUMFULL when there is no room
 */
static HRES METHOD ps_write(LPPSTM s, const void FAR *from, DWORD cb, DWORD FAR *put)
{
    if (put)
        *put = 0;
    if (cb > 0xF000L || !room_for(s, s->at + cb))
        return STG_E_MEDIUMFULL;
    mem_copy(s->p->data + (WORD)s->at, from, (WORD)cb);
    s->at += cb;
    if (s->at > s->p->len)
        s->p->len = s->at;
    if (put)
        *put = cb;
    return S_OK;
}

/**
 * @brief IStream's Seek on a packet.
 * @param s the stream
 * @param lo how far to go
 * @param hi the high part, not looked at
 * @param from 0 from the start, 1 from where it is, 2 from the end
 * @param now receives the new position, 64 bits, may be NULL
 * @return S_OK, or STG_E_INVALIDFUNCTION for a place no packet has
 */
static HRES METHOD ps_seek(LPPSTM s, long lo, long hi, DWORD from, DWORD FAR *now)
{
    DWORD at;
    (void)hi;
    if (!s->p || from > 2)
        return STG_E_INVALIDFUNCTION;
    at = (from == 0 ? 0 : from == 1 ? s->at : s->p->len) + lo;
    if (at > 0xF000L)
        return STG_E_INVALIDFUNCTION;
    s->at = at;
    if (now) {
        now[0] = at;
        now[1] = 0;
    }
    return S_OK;
}

/**
 * @brief IStream's SetSize on a packet. What is new is 0.
 * @param s the stream
 * @param lo the bytes its data is to have
 * @param hi the high part, must be 0
 * @return S_OK, or STG_E_MEDIUMFULL when there is no room
 */
static HRES METHOD ps_setsize(LPPSTM s, DWORD lo, DWORD hi)
{
    if (hi || lo > 0xF000L || !room_for(s, lo))
        return STG_E_MEDIUMFULL;
    if (lo > s->p->len)
        mem_zero(s->p->data + (WORD)s->p->len, (WORD)(lo - s->p->len));
    s->p->len = lo;
    return S_OK;
}

/**
 * @brief IStream's CopyTo on a packet: copies from the position on into another
 * stream.
 * @param s the stream, whose position goes on
 * @param to the other stream
 * @param lo how many bytes
 * @param hi the high part; not 0 for all there are
 * @param got receives how many were read, 64 bits, may be NULL
 * @param put receives how many were written, 64 bits, may be NULL
 * @return S_OK, or the other stream's error
 */
static HRES METHOD ps_copyto(LPPSTM s, LPSTM to, DWORD lo, DWORD hi, DWORD FAR *got, DWORD FAR *put)
{
    DWORD n = s->p && s->at < s->p->len ? s->p->len - s->at : 0, w = 0;
    HRES r;
    if (!hi && lo < n)
        n = lo;
    r = n ? to->v->Write(to, s->p->data + (WORD)s->at, n, &w) : S_OK;
    s->at += n;
    if (got)
        got[0] = n, got[1] = 0;
    if (put)
        put[0] = w, put[1] = 0;
    return r;
}

/**
 * @brief IStream's Commit on a packet. There is nothing to be done.
 * @param s the stream, not used
 * @param how not used
 * @return S_OK
 */
static HRES METHOD ps_commit(LPPSTM s, DWORD how)
{
    (void)s, (void)how;
    return S_OK;
}

/**
 * @brief IStream's Revert on a packet. There is nothing to be done.
 * @param s the stream, not used
 * @return S_OK
 */
static HRES METHOD ps_revert(LPPSTM s)
{
    (void)s;
    return S_OK;
}

/**
 * @brief IStream's LockRegion and UnlockRegion on a packet, which cannot be
 * locked.
 * @param s the stream, not used
 * @param a not used
 * @param b not used
 * @param c not used
 * @param d not used
 * @param e not used
 * @return STG_E_INVALIDFUNCTION
 */
static HRES METHOD ps_region(LPPSTM s, DWORD a, DWORD b, DWORD c, DWORD d, DWORD e)
{
    (void)s, (void)a, (void)b, (void)c, (void)d, (void)e;
    return STG_E_INVALIDFUNCTION;
}

/**
 * @brief IStream's Stat on a packet: its length, no name.
 * @param s the stream
 * @param to receives a STATSTG
 * @param how not used
 * @return S_OK
 */
static HRES METHOD ps_stat(LPPSTM s, void FAR *to, DWORD how)
{
    (void)how;
    mem_zero(to, 72);                   /* a STATSTG */
    ((DWORD FAR *)to)[1] = 2;           /* STGTY_STREAM */
    ((DWORD FAR *)to)[2] = s->p ? s->p->len : 0;
    return S_OK;
}

/**
 * @brief IStream's Clone on a packet: a packet has one stream only.
 * @param s the stream, not used
 * @param pp receives NULL
 * @return STG_E_INVALIDFUNCTION
 */
static HRES METHOD ps_clone(LPPSTM s, LPSTM FAR *pp)
{
    (void)s;
    *pp = NULL;
    return STG_E_INVALIDFUNCTION;
}

static const PSTMVTBL FAR ps_vtbl = { ps_query, ps_addref, ps_release, ps_read, ps_write, ps_seek, ps_setsize,
    ps_copyto, ps_commit, ps_revert, ps_region, ps_region, ps_stat, ps_clone };

/**
 * @brief Makes an IStream over a packet's data, positioned at its start.
 * @param p the packet
 * @param own TRUE when the packet is to be freed with the stream
 * @return the stream, with one reference, or NULL when there is no memory
 */
LPSTM pkt_stream(LPPKT p, BOOL own)
{
    LPPSTM s = COMEMALLOC(sizeof *s, CTX_TASK, NULL);
    if (!s)
        return NULL;
    s->v = &ps_vtbl;
    s->refs = 1;
    s->p = p;
    s->at = 0;
    s->own = own;
    return (LPSTM)s;
}

/**
 * @brief The packet a stream of pkt_stream's is over.
 * @param s the stream
 * @return the packet; NULL when it is with the other task for good
 */
LPPKT stream_pkt(LPSTM s)
{
    return ((LPPSTM)s)->p;
}

/* ---- those who look on ---- */

/**
 * @brief COMPOBJ.90, registers a window that gets a copy of every packet, for
 * programs that watch calls. There can be one at a time.
 * @param w the window
 * @return TRUE, or FALSE when there is one already or w is 0
 */
BOOL API LRPCREGISTERMONITOR(HWND w)
{
    if (!w || monitor && IsWindow(monitor))
        return FALSE;
    monitor = w;
    return TRUE;
}

/**
 * @brief COMPOBJ.91, the counterpart of LrpcRegisterMonitor.
 * @param w the window that is registered
 * @return TRUE, or FALSE when it is another one
 */
BOOL API LRPCREVOKEMONITOR(HWND w)
{
    if (!w || w != monitor)
        return FALSE;
    monitor = 0;
    return TRUE;
}

/**
 * @brief COMPOBJ.155, LrpcRegisterMonitor for 32-bit programs.
 * @param w the window
 * @return as LrpcRegisterMonitor
 */
BOOL API LRPCREGISTERWIN32SMONITOR(HWND w)
{
    return LRPCREGISTERMONITOR(w);
}

/**
 * @brief COMPOBJ.96, frees what came with a message to the monitor's window.
 * @param msg the message
 * @param lp its lParam, the copy of a packet
 */
void API LRPCFREEMONITORDATA(WORD msg, DWORD lp)
{
    if (msg >= MSG_CALL && msg <= MSG_DONE2 || msg == MSG_FAILED)
        LRPC_SHAREDMEMFREE((void FAR *)lp);
}

/**
 * @brief Posts a copy of a packet to the monitor's window, if there is one.
 * @param msg the message the packet goes with
 * @param p the packet
 */
static void show(WORD msg, LPPKT p)
{
    LPPKT q;
    if (!monitor || !IsWindow(monitor))
        return;
    q = LRPC_SHAREDMEMALLOC(HEAD + p->len);
    if (!q)
        return;
    mem_copy(q, p, (WORD)(HEAD + p->len));
    if (!PostMessage(monitor, msg, 0, (LPARAM)q))
        LRPC_SHAREDMEMFREE(q);
}

/* ---- the window ---- */

/**
 * @brief Is a window there, and its task, too? The window of a task that ended
 * in the middle of a call can still be there.
 * @param w the window
 * @return TRUE when both are
 */
BOOL alive(HWND w)
{
    return IsWindow(w) && IsTask(GetWindowTask(w));
}

/**
 * @brief Posts a message to another task's window. While its queue is full,
 * that task gets time to empty it.
 * @param w the window
 * @param msg the message
 * @param wp its wParam
 * @param lp its lParam
 * @return TRUE, or FALSE when the task is gone or its queue stays full
 */
static BOOL post(HWND w, WORD msg, WORD wp, DWORD lp)
{
    int i;
    for (i = 0; i < POSTS; i++) {
        if (!alive(w))
            return FALSE;
        if (PostMessage(w, msg, wp, lp))
            return TRUE;
        if (GetWindowTask(w) != GetCurrentTask())
            DirectedYield(GetWindowTask(w));
    }
    return FALSE;
}

/**
 * @brief Sends a packet back to the task that called. When that is gone, the
 * packet is freed.
 * @param msg what has become of the call: MSG_DONE, MSG_FAILED, MSG_REJECTED or
 *         MSG_LATER
 * @param p the packet
 */
static void answer(WORD msg, LPPKT p)
{
    HWND w = (HWND)LOWORD(p->client);
    show(msg, p);
    if (!alive(w) || GetWindowTask(w) != (HTASK)HIWORD(p->client))
        LRPC_SHAREDMEMFREE(p);
    else if (!post(w, msg, 0, (DWORD)p))
        SendMessage(w, msg, 0, (LPARAM)p);      /* (its queue is full of other things) */
}

/**
 * @brief Carries out a call that has come for one of the running task's
 * objects: asks the message filter, has the object called, and answers.
 * @param msg how the call came: MSG_CALL, MSG_SEND, MSG_NOWAIT or a 32-bit
 *         program's
 * @param p the packet, which is the caller's again, or freed, afterwards
 */
static void incoming(WORD msg, LPPKT p)
{
    LPETASK t = task_rec();
    RPC FAR *r = t ? t->rpc : NULL;
    BOOL sent = msg == MSG_SEND || msg == MSG_SEND32, nowait = msg == MSG_NOWAIT;
    WORD type, how;
    DWORD was;
    LPSTM s;
    if (!r) {
        p->status = RPC_E_CONNECTION_TERMINATED;
    } else {
        if (!r->depth)
            type = nowait ? 3 : 1;
        else if (nowait)
            type = 5;
        else
            type = r->out && GetWindowTask(r->out->call->server) == (HTASK)HIWORD(p->client) ? 2 : 4;
        how = p->lock == LOCK_GIVE ? 0 : COHANDLEINCOMINGCALL((HWND)LOWORD(p->client), type, 0);
        if (how && !sent && !nowait) {
            answer(how == 1 ? MSG_REJECTED : MSG_LATER, p);
            return;
        }
        was = r->intype;
        r->intype = MAKELONG(type, sent);
        s = pkt_stream(p, FALSE);
        p->status = s ? rem_invoke(p, s) : E_OUTOFMEMORY;
        if (s) {
            p = stream_pkt(s);
            s->v->Release(s);
        }
        t = task_rec();
        if (t && t->rpc)
            t->rpc->intype = was;
    }
    if (sent) {
        show(p->status == S_OK ? MSG_DONE : MSG_FAILED, p);
        return;
    }
    if (nowait)
        LRPC_SHAREDMEMFREE(p);
    else
        answer(p->status == S_OK ? MSG_DONE : MSG_FAILED, p);
}

/**
 * @brief Takes an answer that has come. The call it belongs to, found by its
 * number, is then not waited for any longer. The answer to a call that was
 * given up is freed.
 * @param msg what has become of the call
 * @param p the packet
 */
static void answered(WORD msg, LPPKT p)
{
    LPETASK t = task_rec();
    OUTCALL FAR *o;
    for (o = t && t->rpc ? t->rpc->out : NULL; o; o = o->next)
        if (o->seq && o->seq == p->seq)
            break;
    if (!o) {                           /* given up since */
        LRPC_SHAREDMEMFREE(p);
        return;
    }
    o->pkt = p;
    if (msg == MSG_REJECTED || msg == MSG_LATER) {
        o->c.type = msg == MSG_REJECTED ? 1 : 2;
        o->c.rejected = TRUE;
    } else {
        o->c.hr = msg == MSG_FAILED ? p->status : S_OK;
        o->c.waiting = FALSE;
    }
}

/**
 * @brief The window procedure of the hidden window each task has, to which
 * packets are posted.
 * @param w the window
 * @param msg the message, one of the MSG_ above or another
 * @param wp its wParam
 * @param lp its lParam, the packet for most of them
 * @return 0 for calls and answers, 1 for MSG_PROBE, else what DefWindowProc
 *         returns
 */
LONG FAR PASCAL __loadds lrpc_wnd(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    LPPKT p = (LPPKT)lp;
    switch (msg) {
    case MSG_CALL: case MSG_SEND: case MSG_NOWAIT: case MSG_CALL32: case MSG_SEND32:
        if (!IsBadReadPtr(p, sizeof(PKT))) {
            show(msg, p);
            incoming(msg, p);
        }
        return 0;
    case MSG_DONE: case MSG_REJECTED: case MSG_LATER: case MSG_DONE2: case MSG_FAILED:
        if (!IsBadReadPtr(p, sizeof(PKT)))
            answered(msg, p);
        return 0;
    case MSG_GONE:
        rem_gone(lp);
        return 0;
    case MSG_DIED:
        rem_died(lp);
        return 0;
    case MSG_PING:
        return 0;
    case MSG_PROBE:
        return 1;
    }
    return DefWindowProc(w, msg, wp, lp);
}

/**
 * @brief A task's record of its calls, which is made when it has none.
 * @param t the task's record, may be NULL
 * @param window TRUE when its hidden window must be there, too
 * @return the record, or NULL before CoInitialize, or when there is no memory
 *         or no window
 */
RPC FAR *rpc_of(LPETASK t, BOOL window)
{
    RPC FAR *r;
    WNDCLASS wc;
    int i;
    if (!t)
        return NULL;
    r = t->rpc;
    if (!r) {
        r = COMEMALLOC(sizeof(RPC), CTX_TASK, NULL);
        if (!r)
            return NULL;
        mem_zero(r, sizeof(RPC));
        t->rpc = r;
    }
    if (!window || r->wnd && IsWindow(r->wnd))
        return r;
    if (!registered) {
        mem_zero(&wc, sizeof wc);
        wc.lpfnWndProc = lrpc_wnd;
        wc.cbWndExtra = 12;
        wc.hInstance = co_inst;
        wc.lpszClassName = wnd_class;
        registered = RegisterClass(&wc) != 0;
    }
    r->wnd = CreateWindow(wnd_class, "", WS_POPUP, 0, 0, 0, 0, 0, 0, co_inst, NULL);
    if (!r->wnd)
        return NULL;
    SetWindowLong(r->wnd, 0, (LONG)r);
    for (i = 0; i < WINDOWS; i++)
        if (!windows[i] || !alive(windows[i])) {
            windows[i] = r->wnd;
            break;
        }
    return r;
}

/**
 * @brief COMPOBJ.92, LrpcGetThreadWindow: the running task's hidden window for
 * calls, which is made when there is none.
 * @return the window, or 0
 */
HWND API LRPCGETTHREADWINDOW(void)
{
    RPC FAR *r = rpc_of(task_rec(), TRUE);
    return r ? r->wnd : 0;
}

/**
 * @brief Posts a message to the hidden windows of all other tasks.
 * @param msg the message
 * @param lp its lParam
 */
void tell_all(WORD msg, DWORD lp)
{
    int i;
    for (i = 0; i < WINDOWS; i++)
        if (windows[i] && alive(windows[i]) && GetWindowTask(windows[i]) != GetCurrentTask())
            PostMessage(windows[i], msg, 0, lp);
}

/**
 * @brief Takes the running task out of all calls: tells the others, and
 * destroys its hidden window.
 * @param r the task's record of its calls
 */
void lrpc_end(RPC FAR *r)
{
    int i;
    if (!r->wnd)
        return;
    tell_all(MSG_DIED, MAKELONG(r->wnd, GetCurrentTask()));
    for (i = 0; i < WINDOWS; i++)
        if (windows[i] == r->wnd)
            windows[i] = 0;
    if (IsWindow(r->wnd))
        DestroyWindow(r->wnd);
    r->wnd = 0;
}

/* ---- waiting ---- */

/**
 * @brief Is a message a key that leads to another task: Alt+Tab, Alt+Esc or Alt
 * itself?
 * @param m the message
 * @return TRUE when it is
 */
static BOOL leads_away(MSG FAR *m)
{
    return (m->message == WM_SYSKEYDOWN || m->message == WM_SYSKEYUP) &&
           (m->wParam == VK_TAB || m->wParam == VK_ESCAPE || m->wParam == VK_MENU);
}

/**
 * @brief COMPOBJ.164, Sees to keys and the mouse while the task waits for an
 * answer. What leads to other tasks always works.
 * @param how 1 to leave the rest in the queue for later, 2 to throw it away,
 *         with a beep for a key or a button pressed
 */
void API MFHARDWARESYSMESSAGES(WORD how)
{
    static const WORD ranges[3][2] = { { WM_KEYFIRST, WM_KEYLAST }, { WM_MOUSEFIRST, WM_MOUSELAST },
        { WM_NCMOUSEMOVE, WM_NCMBUTTONDBLCLK } };
    MSG m;
    int i;
    BOOL beep = FALSE;
    while (PeekMessage(&m, 0, WM_SYSCOMMAND, WM_SYSCOMMAND, PM_NOREMOVE) && m.message == WM_SYSCOMMAND &&
           ((m.wParam & 0xFFF0) == SC_TASKLIST || (m.wParam & 0xFFF0) == SC_SCREENSAVE)) {
        PeekMessage(&m, 0, WM_SYSCOMMAND, WM_SYSCOMMAND, PM_REMOVE);
        DispatchMessage(&m);
    }
    for (i = 0; i < 3; i++)
        while (PeekMessage(&m, 0, ranges[i][0], ranges[i][1], PM_NOREMOVE) && m.message != WM_QUIT) {
            if (how != 2 && !leads_away(&m))
                break;
            if (!PeekMessage(&m, 0, ranges[i][0], ranges[i][1], PM_REMOVE) || m.message == WM_QUIT)
                break;
            if (leads_away(&m))
                DispatchMessage(&m);
            else if (m.message == WM_KEYDOWN || m.message == WM_LBUTTONDOWN || m.message == WM_RBUTTONDOWN ||
                     m.message == WM_NCLBUTTONDOWN)
                beep = TRUE;
        }
    if (beep)
        MessageBeep(0);
}

/**
 * @brief COMPOBJ.93, the timer procedure of a call that was rejected: the time
 * to make it again has come, and it is marked so.
 * @param w the task's hidden window
 * @param msg WM_TIMER, not used
 * @param id the timer: RETRY and the call's place
 * @param now the time, not used
 */
void API TIMERCALLBACKPROC(HWND w, UINT msg, UINT id, DWORD now)
{
    LPETASK t = task_rec();
    OUTCALL FAR *o;
    (void)msg, (void)now;
    KillTimer(w, id);
    for (o = t && t->rpc ? t->rpc->out : NULL; o; o = o->next)
        if (o->call->timer == 1 && o->call->slot + RETRY == id)
            o->call->timer = 2;
}

/**
 * @brief Takes one message of a range from the queue and has it handled.
 * @param w the window it is for, or 0 for any of the task's
 * @param lo the first message of the range
 * @param hi the last one
 * @param ended set to TRUE when it was WM_QUIT, which is not handled
 * @param code receives WM_QUIT's exit code
 * @return TRUE when a message was handled
 */
static BOOL take(HWND w, WORD lo, WORD hi, BOOL FAR *ended, int FAR *code)
{
    MSG m;
    if (!PeekMessage(&m, w, lo, hi, PM_REMOVE))
        return FALSE;
    if (m.message == WM_QUIT) {
        *ended = TRUE;
        *code = m.wParam;
        return FALSE;
    }
    DispatchMessage(&m);
    return TRUE;
}

/**
 * @brief Decides what to do with a call that was rejected, by asking the
 * message filter: make it again now, later with a timer, or give it up.
 * @param r the task's record of its calls
 * @param c the call
 * @return S_OK when it is to be made again, RPC_E_CALL_REJECTED,
 *         RPC_E_SERVER_DIED, or the error the call has
 */
static HRES again(RPC FAR *r, CALL FAR *c)
{
    FILTER FAR *f = (FILTER FAR *)r->filter;
    DWORD wait = 0xFFFFFFFFL;
    c->rejected = FALSE;
    if (c->type >= 3)
        return c->hr ? c->hr : RPC_E_CALL_REJECTED;
    if (!alive(c->server))
        return RPC_E_SERVER_DIED;
    if (f) {
        f->v->AddRef(f);
        wait = f->v->RetryRejectedCall(f, GetWindowTask(c->server), GetTickCount() - r->since, c->type);
        f->v->Release(f);
    }
    if (wait == 0xFFFFFFFFL)
        return RPC_E_CALL_REJECTED;
    if (wait >= 100 && SetTimer(r->wnd, RETRY + c->slot, LOWORD(wait), (TIMERPROC)TIMERCALLBACKPROC))
        c->timer = 1;
    else
        c->timer = 2;
    return S_OK;
}

/**
 * @brief Waits until a call has been answered. Meanwhile calls to this task are
 * carried out, and the message filter is asked about everything else that
 * comes.
 * @param r the task's record of its calls
 * @param c the call
 * @return S_OK or the call's result when it was answered, RPC_E_CALL_CANCELED
 *         when the filter gave it up, RPC_E_CALL_REJECTED, RPC_E_SERVER_DIED,
 *         or RPC_E_CANTTRANSMIT_CALL
 */
static HRES wait_for(RPC FAR *r, CALL FAR *c)
{
    FILTER FAR *f;
    MSG m;
    BOOL ended = FALSE, some;
    int code = 0;
    HRES h = S_OK;
    DWORD began = r->since, how;
    if (!r->depth)
        r->since = GetTickCount();
    c->slot = ++r->depth;
    c->was = r->intype;
    SetTimer(r->wnd, PULSE, 250, NULL);
    while (c->waiting) {
        if (c->rejected) {
            h = again(r, c);
            if (h != S_OK)
                break;
        }
        if (c->timer == 2) {
            c->timer = 0;
            if (!post(c->server, c->msg, c->wp, c->lp)) {
                h = alive(c->server) ? RPC_E_CANTTRANSMIT_CALL : RPC_E_SERVER_DIED;
                break;
            }
        }
        some = take(r->wnd, WM_USER, WM_USER + 15, &ended, &code);
        if (!c->waiting)
            break;
        if (!alive(c->server)) {
            h = RPC_E_SERVER_DIED;
            break;
        }
        some |= take(0, 0x3E0, 0x3E8, &ended, &code);   /* DDE's */
        some |= take(r->wnd, WM_TIMER, WM_TIMER, &ended, &code);
        some |= take(0, 0x118, 0x118, &ended, &code);   /* a caret's */
        if (some)
            continue;
        if (HIWORD(GetQueueStatus(QS_KEY | QS_MOUSE | QS_TIMER | QS_PAINT))) {
            f = (FILTER FAR *)r->filter;
            how = 2;
            if (f) {
                f->v->AddRef(f);
                how = f->v->MessagePending(f, IsWindow(c->server) ? GetWindowTask(c->server) : 0,
                                           GetTickCount() - r->since, r->depth > 1 ? 2 : 1);
                f->v->Release(f);
            }
            if (!how && c->waiting) {
                h = RPC_E_CALL_CANCELED;
                break;
            }
            MFHARDWARESYSMESSAGES(how == 2 ? 2 : 1);
            if (!c->waiting || c->rejected)
                continue;
        }
        /* (others run now; the timer lets us look again) */
        if (PeekMessage(&m, r->wnd, WM_USER, WM_USER + 15, PM_NOREMOVE))
            continue;
        WaitMessage();
    }
    if (c->timer)
        KillTimer(r->wnd, RETRY + c->slot);
    if (!--r->depth) {
        KillTimer(r->wnd, PULSE);
    } else
        r->since = began;
    r->intype = c->was;
    c->slot = c->timer = 0;
    if (ended)
        PostQuitMessage(code);
    return h == S_OK ? c->hr : h;
}

/**
 * @brief COMPOBJ.160, CoRunModalLoop: waits for an answer that does not come
 * through this library, as OLE2.DLL does for OLE 1's DDE.
 * @param c what is waited for; CoSetAckState says when it has come
 * @param origin not used
 * @return as wait_for, or 8001FFFDh when it cannot begin
 */
HRES API CORUNMODALLOOP(CALL FAR *c, WORD origin)
{
    RPC FAR *r = rpc_of(task_rec(), TRUE);
    OUTCALL FAR *o;
    HRES h;
    (void)origin;
    if (!r || !c || c->slot || r->depth >= DEEPEST)
        return 0x8001FFFDL;
    c->type = 0;
    c->hr = S_OK;
    c->timer = 0;
    /* (its timer is found through a record of ours) */
    o = COMEMALLOC(sizeof *o, CTX_TASK, NULL);
    if (!o)
        return 0x8001FFFDL;
    mem_zero(o, sizeof *o);
    o->call = c;
    o->next = r->out;
    r->out = o;
    h = wait_for(r, c);
    r->out = o->next;
    COMEMFREE(o, CTX_TASK);
    return h;
}

/**
 * @brief COMPOBJ.162, CoSetAckState: says what has become of something
 * CoRunModalLoop waits for.
 * @param c what is waited for
 * @param waiting FALSE when the answer has come
 * @param rejected TRUE when it was refused
 * @param type how: 1 rejected, 2 later
 * @return 0, or 4 when the task has no calls
 */
WORD API COSETACKSTATE(CALL FAR *c, BOOL waiting, BOOL rejected, DWORD type)
{
    LPETASK t = task_rec();
    if (!t || !t->rpc)
        return 4;
    c->waiting = waiting;
    c->rejected = rejected;
    c->type = type;
    return 0;
}

/* ---- a channel: the way to one object of another task ---- */

/**
 * @brief IRpcChannel's QueryInterface: gives out IUnknown and IRpcChannel.
 * @param c the channel
 * @param iid the interface asked for
 * @param pp receives the channel, counted once more, or NULL
 * @return S_OK or E_NOINTERFACE
 */
static HRES METHOD ch_query(LPCHAN c, RGUID iid, void FAR * FAR *pp)
{
    *pp = NULL;
    if (!iid_is(iid, 0) && !iid_is(iid, 4))
        return E_NOINTERFACE;
    c->refs++;
    *pp = c;
    return S_OK;
}

/**
 * @brief IRpcChannel's AddRef.
 * @param c the channel
 * @return the new count
 */
static DWORD METHOD ch_addref(LPCHAN c)
{
    return ++c->refs;
}

/**
 * @brief IRpcChannel's Release: with the last one the channel goes.
 * @param c the channel
 * @return the new count
 */
static DWORD METHOD ch_release(LPCHAN c)
{
    if (--c->refs)
        return c->refs;
    COMEMFREE(c, CTX_TASK);
    return 0;
}

/**
 * @brief IRpcChannel's ServerAlive: is the object's task still there?
 * @param c the channel
 * @return S_OK or RPC_E_SERVER_DIED
 */
static HRES METHOD ch_server(LPCHAN c)
{
    HWND w = (HWND)LOWORD(c->server);
    return alive(w) && GetWindowTask(w) == (HTASK)HIWORD(c->server) ? S_OK : RPC_E_SERVER_DIED;
}

/**
 * @brief IRpcChannel's ClientAlive: can the running task make calls?
 * @param c the channel, not used
 * @return S_OK, or RPC_E_SERVER_DIED when it has no window for answers
 */
static HRES METHOD ch_client(LPCHAN c)
{
    (void)c;
    return LRPCGETTHREADWINDOW() ? S_OK : RPC_E_SERVER_DIED;
}

/**
 * @brief IRpcChannel's IsConnected: has the channel been cut, or its task
 * ended?
 * @param c the channel
 * @return S_OK, RPC_E_CONNECTION_TERMINATED or RPC_E_SERVER_DIED
 */
static HRES METHOD ch_connected(LPCHAN c)
{
    return c->cut ? RPC_E_CONNECTION_TERMINATED : ch_server(c);
}

/**
 * @brief IRpcChannel's GetDestCtx: where the object is. It is always on this
 * computer.
 * @param c the channel, not used
 * @param ctx receives 0, MSHCTX_LOCAL, may be NULL
 * @param pv receives NULL, may be NULL
 * @return S_OK
 */
static HRES METHOD ch_destctx(LPCHAN c, DWORD FAR *ctx, void FAR * FAR *pv)
{
    (void)c;
    if (ctx)
        *ctx = 0;
    if (pv)
        *pv = NULL;
    return S_OK;
}

/**
 * @brief IRpcChannel's GetStream: a new packet for a call, as a stream the
 * arguments are written into.
 * @param c the channel
 * @param iid the interface the method is of
 * @param method the method's number
 * @param send TRUE to have the call sent, not posted
 * @param nowait TRUE when no answer is wanted
 * @param size the bytes the arguments will need at least
 * @param ps receives the stream, which the caller releases, or NULL
 * @return S_OK, RPC_E_CONNECTION_TERMINATED, or E_OUTOFMEMORY
 */
static HRES METHOD ch_stream(LPCHAN c, RGUID iid, int method, BOOL send, BOOL nowait, DWORD size, LPSTM FAR *ps)
{
    LPPKT p;
    HWND w;
    *ps = NULL;
    if (c->cut)
        return RPC_E_CONNECTION_TERMINATED;
    w = LRPCGETTHREADWINDOW();
    if (!w || size > 0xF000L)
        return E_OUTOFMEMORY;
    p = LRPC_SHAREDMEMALLOC(HEAD + size);
    if (!p)
        return E_OUTOFMEMORY;
    p->room = size;
    p->kind = 1;
    p->client = MAKELONG(w, GetCurrentTask());
    p->server = c->server;
    p->oid = c->oid;
    p->chan = (DWORD)c;
    p->iid = *iid;
    p->method = method;
    p->nowait = nowait;
    p->send = send && !nowait;
    *ps = pkt_stream(p, TRUE);
    if (*ps)
        return S_OK;
    LRPC_SHAREDMEMFREE(p);
    return E_OUTOFMEMORY;
}

/**
 * @brief IRpcChannel's Call: brings the packet to the object's task and waits
 * for the answer, which is in the same stream afterwards.
 * @param c the channel
 * @param st the stream GetStream gave; empty afterwards when no answer was
 *         wanted or the call was given up
 * @return S_OK when the object was called, or an RPC_E_ error; its own result
 *         is in the packet
 */
static HRES METHOD ch_call(LPCHAN c, LPSTM st)
{
    LPPSTM s = (LPPSTM)st;
    LPPKT p = s->p;
    HWND w = (HWND)LOWORD(c->server);
    LPETASK t = task_rec();
    RPC FAR *r = rpc_of(t, TRUE);
    OUTCALL FAR *o;
    HRES h;
    if (!r || !p)
        return E_UNEXPECTED;
    if (c->cut)
        return RPC_E_CONNECTION_TERMINATED;
    if (!p->nowait && (InSendMessage() || HIWORD(r->intype)))
        return RPC_E_CANTCALLOUT_ININPUTSYNC;
    h = ch_server(c);
    if (h != S_OK) {
        c->cut = TRUE;
        return h;
    }
    p->status = S_OK;
    s->at = 0;
    if (p->nowait) {
        s->p = NULL;                    /* (the other task frees it) */
        if (post(w, MSG_NOWAIT, 0, (DWORD)p))
            return S_OK;
        LRPC_SHAREDMEMFREE(p);
        return RPC_E_CANTTRANSMIT_CALL;
    }
    if (p->send) {
        SendMessage(w, MSG_SEND, 0, (LPARAM)p);
        return p->status;
    }
    if (r->depth >= DEEPEST)
        return RPC_E_CANTTRANSMIT_CALL;
    o = COMEMALLOC(sizeof *o, CTX_TASK, NULL);
    if (!o)
        return E_OUTOFMEMORY;
    mem_zero(o, sizeof *o);
    if (!++calls)
        calls = 1;
    o->seq = p->seq = calls;
    o->call = &o->c;
    o->c.server = w;
    o->c.client = r->wnd;
    o->c.waiting = TRUE;
    o->c.msg = MSG_CALL;
    o->c.lp = (DWORD)p;
    o->next = r->out;
    r->out = o;
    ADDREF((LPUNK)c);
    if (post(w, MSG_CALL, 0, (DWORD)p))
        h = wait_for(r, &o->c);
    else {
        h = alive(w) ? RPC_E_CANTTRANSMIT_CALL : RPC_E_SERVER_DIED;
        o->pkt = p;
    }
    r->out = o->next;
    /* given up while the other task has it: it comes back and is freed then */
    s->p = h == RPC_E_CALL_CANCELED ? NULL : o->pkt ? o->pkt : p;
    COMEMFREE(o, CTX_TASK);
    if (h == RPC_E_SERVER_DIED)
        c->cut = TRUE;
    RELEASE((LPUNK)c);
    return h;
}

static const CHANVTBL FAR ch_vtbl = { ch_query, ch_addref, ch_release, ch_stream, ch_call, ch_destctx, ch_connected,
    ch_server, ch_client };

/**
 * @brief Makes a channel: the way to one object of another task.
 * @param oid the object's number
 * @param server the hidden window of its task and the task's handle
 * @return the channel, with one reference, or NULL when there is no memory
 */
LPCHAN chan_new(DWORD oid, DWORD server)
{
    LPCHAN c = COMEMALLOC(sizeof *c, CTX_TASK, NULL);
    if (!c)
        return NULL;
    c->v = &ch_vtbl;
    c->refs = 1;
    c->oid = oid;
    c->server = server;
    c->cut = FALSE;
    return c;
}
