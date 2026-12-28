/**
 * @file timer.c
 * @brief SetTimer, KillTimer and the tick count.
 *
 * USER drives its timers from one SYSTEM.DRV timer (CreateSystemTimer; the
 * system driver calls it at interrupt time). Each tick counts the timers
 * down; a timer that expires marks itself ready and sets QS_TIMER in its
 * queue. WM_TIMER is made when the task asks for messages, so ready timers
 * never pile up (Pietrek, Windows Internals, ch. 7).
 *
 * The tick runs at interrupt time, so nothing it reads may move or be half
 * changed under it: the timers are not in USER's local heap (they were,
 * and an interrupt landing while USER's heap was being changed walked a
 * list through a block that was no timer - the heap's end sentinel as a
 * queue selector: a fault, or wild writes and lost wake-ups, depending on
 * where the heap's blocks fell), but in fixed global blocks of TCHUNK
 * timers each, chained, never moved or freed; the tick touches only those
 * and the queues (locked global blocks). A slot is filled before it is
 * marked used and marked unused before it is reused, with interrupts off.
 * Chunks are added as needed: no fixed limit (UNVERIFIED: Windows 3.1 has
 * a limit of its own, to be observed).
 */
#include "user.h"

/** The tick, in ms; UNVERIFIED: Windows' rate follows its timers. */
#define TICK 55
/** The timers of a chunk. */
#define TCHUNK 16

/** A timer. */
typedef struct TIMER {
    WORD   used;
    WORD   seq;                 /* newer timers first, as the list had them */
    HQUEUE hq;
    HWND   hwnd;
    UINT   id;
    UINT   rate;                /* ms */
    long   left;                /* ms until it fires */
    TIMERPROC proc;
    WORD   ready;
    WORD   sys;                 /* SetSystemTimer: WM_SYSTIMER */
} TIMER;
typedef TIMER __far *PTIMER;

/** A block of timers. */
typedef struct CHUNK {
    struct CHUNK __far *next;
    TIMER  slot[TCHUNK];
} CHUNK;

static CHUNK __far * __far chunks;      /* in USER's fixed data, as tickcount */
static WORD __far nextseq;
volatile DWORD __far tickcount;
static WORD systimer;

/** Goes through all slots, used or not: t in chunk c, its place i. */
#define FOR_TIMERS(c, i, t) \
    for (c = chunks; c; c = c->next) \
        for (i = 0, t = c->slot; i < TCHUNK; i++, t++)

/* ---- the clock ---- */

/**
 * @brief The system timer's tick, at interrupt time: DS is not loaded; only
 *        far (fixed) data.
 */
void __far __pascal timer_tick(void)
{
    CHUNK __far *c;
    PTIMER t;
    int i;
    tickcount += TICK;
    FOR_TIMERS(c, i, t) {
        if (!t->used || t->ready)
            continue;
        t->left -= TICK;
        if (t->left <= 0) {
            t->ready = 1;
            q_of(t->hq)->ntimer++;
            set_wakebit(t->hq, QS_TIMER);
        }
    }
}

/** @brief Starts the tick: user_init. */
void timer_init(void)
{
    systimer = S_CREATESYSTEMTIMER(TICK, (FARPROC)timer_tick);
}

/** @brief USER.13. @return ms since the start */
DWORD WINAPI GetTickCount(void)
{
    return S_GETSYSTEMMSECCOUNT();
}

/** @brief USER.15. @return ms since the start */
DWORD WINAPI GetCurrentTime(void)
{
    return S_GETSYSTEMMSECCOUNT();
}

/** @brief USER.14. @return 03E8h (US2) */
DWORD WINAPI GetTimerResolution(void)
{
    return 1000;
}

/* ---- slots ---- */

/**
 * @brief One ready timer fewer to deliver; QS_TIMER goes off with the last.
 *        Interrupts are off.
 *
 * Killing or resetting a ready timer took the count down and left QS_TIMER
 * on: GetMessage, with the bit on and nothing to give, neither waited nor
 * yielded and went round again until some other message came. Program
 * Manager's blinking caret did it when File > Run's dialog went away with the
 * caret timer ready: WINOLDAP, started from that dialog, got no turn for its
 * switch timer until later keys came (boot-test woados, intermittent since
 * master 8690c87).
 * @param q the timer's queue
 */
static void uncount(QUEUE __far *q)
{
    if (q->ntimer && !--q->ntimer)
        q->wakebits &= ~QS_TIMER;
}

/** @brief A free slot, in a new chunk if there is none. @return NULL if there
 *         is no memory */
static PTIMER free_slot(void)
{
    CHUNK __far *c;
    PTIMER t;
    int i;
    HGLOBAL g;
    WORD f;
    FOR_TIMERS(c, i, t)
        if (!t->used)
            return t;
    g = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT | GMEM_SHARE, sizeof(CHUNK));
    if (!g)
        return NULL;
    c = (CHUNK __far *)GlobalLock(g);
    f = irq_off();
    c->next = chunks;
    chunks = c;
    irq_restore(f);
    return c->slot;
}

/**
 * @brief Finds a timer.
 * @param h   its window; 0 for one of the current task's without a window
 * @param id  its id
 * @param sys TRUE for a system timer
 * @return it, or NULL
 */
static PTIMER find_timer(HWND h, UINT id, BOOL sys)
{
    HQUEUE hq = h ? 0 : cur_hq();
    CHUNK __far *c;
    PTIMER t;
    int i;
    FOR_TIMERS(c, i, t)
        if (t->used && t->hwnd == h && t->id == id && t->sys == sys && (h || t->hq == hq))
            return t;
    return NULL;
}

/** @brief Gives a timer's slot back. */
static void free_timer(PTIMER t)
{
    WORD f = irq_off();
    if (t->used && t->ready)
        uncount(q_of(t->hq));
    t->used = 0;
    irq_restore(f);
}

/* ---- setting and killing ---- */

/** @brief A new id for a timer without a window (3.1 SDK); never 0. */
static UINT new_id(void)
{
    static UINT nextid = 1;
    UINT id = nextid++;
    if (!nextid)
        nextid = 1;
    return id;
}

/**
 * @brief Sets a timer, a new one or one the window has.
 * @param h    the window, 0 for none
 * @param id   its id, if it has a window
 * @param rate ms; at least a tick
 * @param proc the procedure, or NULL
 * @param sys  TRUE for a system timer
 * @return its id, 1 for a window's timer 0, as the 3.1 SDK's "nonzero" (3.1,
 *         US54); 0 on failure
 */
static UINT set_timer(HWND h, UINT id, UINT rate, TIMERPROC proc, BOOL sys)
{
    PWND w = h ? valid_wnd(h) : 0;
    HQUEUE hq;
    PTIMER t;
    WORD f;
    if (h && !w)
        return 0;
    hq = w ? w->hq : cur_hq();
    if (!hq)
        return 0;
    if (!h)
        id = new_id();
    t = h ? find_timer(h, id, sys) : NULL;
    if (!t) {
        t = free_slot();
        if (!t)
            return 0;
        /* filled while not in use: the tick passes over it */
        t->hwnd = h;
        t->id = id;
        t->hq = hq;
        t->sys = sys;
        t->ready = 0;
        t->seq = ++nextseq;
    }
    if (rate < TICK)
        rate = TICK;
    f = irq_off();
    if (t->ready) {
        t->ready = 0;
        uncount(q_of(t->hq));
    }
    t->rate = rate;
    t->left = rate;
    t->proc = proc;
    t->used = 1;
    irq_restore(f);
    return id ? id : 1;
}

/** @brief USER.10 (set_timer says how). */
UINT WINAPI SetTimer(HWND h, UINT id, UINT rate, TIMERPROC proc)
{
    return set_timer(h, id, rate, proc, FALSE);
}

/** @brief USER.11, SetSystemTimer: SetTimer with WM_SYSTIMER. */
UINT WINAPI U_BEAR11(HWND h, UINT id, UINT rate, TIMERPROC proc)
{
    return set_timer(h, id, rate, proc, TRUE);
}

/** @brief Kills a timer (find_timer's arguments). @return FALSE if there is
 *         none */
static BOOL kill_timer(HWND h, UINT id, BOOL sys)
{
    PTIMER t = find_timer(h, id, sys);
    if (t)
        free_timer(t);
    return t != NULL;
}

/** @brief USER.12. */
BOOL WINAPI KillTimer(HWND h, UINT id)
{
    return kill_timer(h, id, FALSE);
}

/** @brief USER.182, KillSystemTimer (Schulman: "Bear182" in 3.1; it was not
 *         exported: USER audit, M3). */
BOOL WINAPI U_BEAR182(HWND h, UINT id)
{
    return kill_timer(h, id, TRUE);
}

/** @brief Kills a queue's timers: its task ends. */
void kill_queue_timers(HQUEUE hq)
{
    CHUNK __far *c;
    PTIMER t;
    int i;
    FOR_TIMERS(c, i, t)
        if (t->used && t->hq == hq)
            free_timer(t);
}

/** @brief Kills a window's timers: it goes. */
void kill_window_timers(HWND h)
{
    CHUNK __far *c;
    PTIMER t;
    int i;
    FOR_TIMERS(c, i, t)
        if (t->used && t->hwnd == h)
            free_timer(t);
}

/**
 * @brief SetMessageQueue: the timers go with the windows to the new queue (not
 *        ready there: the new queue has no count of them).
 */
void move_queue_timers(HQUEUE old, HQUEUE hq)
{
    CHUNK __far *c;
    PTIMER t;
    int i;
    WORD f = irq_off();
    FOR_TIMERS(c, i, t)
        if (t->used && t->hq == old) {
            t->hq = hq;
            if (t->ready) {
                t->ready = 0;
                t->left = TICK;
            }
        }
    q_of(old)->ntimer = 0;
    irq_restore(f);
}

/* ---- WM_TIMER ---- */

/** @brief The message a timer gives. */
static UINT timer_msg(PTIMER t)
{
    return t->sys ? WM_SYSTIMER : WM_TIMER;
}

/**
 * @brief Counts a queue's ready timers again and puts QS_TIMER off: none of
 *        them passed a filter.
 *
 * The count is the number of ready timers still: the others stay ready and
 * come when asked for (US29 tf: on 3.1 a timer passed over by a filtered
 * PeekMessage comes later). Zeroing it, as w16 did, left them ready with no
 * count, and the tick passes over ready timers: they never came again (USER
 * audit, item 3). QS_TIMER goes off all the same, so that a filtered
 * GetMessage waits instead of spinning; the next tick to ready a timer sets it
 * again.
 */
static void recount(QUEUE __far *q, HQUEUE hq)
{
    CHUNK __far *c;
    PTIMER t;
    int i;
    WORD f = irq_off(), n = 0;
    FOR_TIMERS(c, i, t)
        if (t->used && t->hq == hq && t->ready)
            n++;
    q->ntimer = n;
    q->wakebits &= ~QS_TIMER;
    irq_restore(f);
}

/**
 * @brief Makes a queue's next timer message, the newest ready timer's (the
 *        order of the list it was).
 * @param q      the queue
 * @param hq     its handle
 * @param hf     only for this window and its children; 0 for any
 * @param lo, hi only messages in this range; 0, 0 for any
 * @param remove TRUE to take it: the timer starts again
 * @param m      receives it
 * @return FALSE if there is none
 */
BOOL timer_message(QUEUE __far *q, HQUEUE hq, HWND hf, UINT lo, UINT hi, BOOL remove, MSG __far *m)
{
    CHUNK __far *c;
    PTIMER t, best = NULL;
    int i;
    /* (with interrupts off: a tick between the test and the clear kept its
       count but lost its bit; USER audit, C5) */
    WORD f = irq_off(), any = q->ntimer;
    if (!any)
        q->wakebits &= ~QS_TIMER;
    irq_restore(f);
    if (!any)
        return FALSE;
    FOR_TIMERS(c, i, t) {
        if (!t->used || t->hq != hq || !t->ready)
            continue;
        if ((lo || hi) && (timer_msg(t) < lo || timer_msg(t) > hi))
            continue;
        if (best && (WORD)(t->seq - best->seq) >= 0x8000)
            continue;
        if (!hf || t->hwnd == hf || IsChild(hf, t->hwnd))
            best = t;
    }
    if (!best) {
        recount(q, hq);
        return FALSE;
    }
    m->hwnd = best->hwnd;
    m->message = timer_msg(best);
    m->wParam = best->id;
    m->lParam = (LPARAM)best->proc;
    m->time = GetTickCount();
    m->pt = ptCursor;
    if (remove) {
        f = irq_off();
        best->ready = 0;
        best->left = best->rate;
        uncount(q);
        irq_restore(f);
    }
    return TRUE;
}
