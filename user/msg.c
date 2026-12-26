/*
 * msg.c - message queues and the message functions.
 *
 * One queue per task (InitApp creates it; KERNEL keeps it in the TDB:
 * SetTaskQueue/GetTaskQueue). Posted messages wait in a ring in the queue
 * (8 entries unless SetMessageQueue says otherwise: the 3.1 SDK's
 * default); input, WM_PAINT and WM_TIMER are made when GetMessage or
 * PeekMessage looks for them, in that order after posted messages (Pietrek,
 * Windows Internals, ch. 7). A task waits in KERNEL's WaitEvent; whoever
 * gives it something to do sets a wake bit in its queue and PostEvents it.
 * SendMessage to another task's window queues the call there and waits
 * for the reply, handling messages sent to its own queue meanwhile.
 */
#include "user.h"

HQUEUE hqFirst;
HQUEUE hqBoot;

QUEUE __far *q_of(HQUEUE hq)
{
    return (QUEUE __far *)MAKELP(hq, 0);
}

HQUEUE cur_hq(void)
{
    return K_GETTASKQUEUE(0);
}

HQUEUE create_queue(HTASK task, WORD size)
{
    HGLOBAL g;
    QUEUE __far *q;
    if (!size)
        size = 8;
    /* (a queue past one segment: its size wrapped and a few bytes held
       thousands of messages; USER audit, H2) */
    if (sizeof(QUEUE) + (DWORD)(size - 1) * sizeof(QMSG) > 0xFFF0UL)
        return 0;
    /* fixed: the event procedures and the timer tick set its wake bits
       at interrupt time, and a moveable block can be in the middle of
       moving then (GlobalLock does not stop that in protected mode) */
    g = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT | GMEM_SHARE,
                    sizeof(QUEUE) + (size - 1) * sizeof(QMSG));
    if (!g)
        return 0;
    q = (QUEUE __far *)GlobalLock(g);
    q->task = task;
    q->size = size;
    q->next = hqFirst;
    hqFirst = FP_SEG(q);
    return FP_SEG(q);
}

void destroy_queue(HQUEUE hq)
{
    HQUEUE __far *l;
    WORD f;
    if (!hq)
        return;
    kill_queue_timers(hq);
    smsg_queue_gone(hq, 0);
    f = irq_off();
    for (l = &hqFirst; *l; l = &q_of(*l)->next)
        if (*l == hq) {
            *l = q_of(hq)->next;
            break;
        }
    if (hqInput == hq)
        hqInput = 0;
    irq_restore(f);
    GlobalFree(LOWORD(GlobalHandle(hq)));
}

/* SetWakeBit2 (Pietrek, Windows Internals ch. 7): the bits are set, and
   the task gets an event only when it waits for one of them (its wake
   mask), the mask then cleared: one event per wait. w16 posted an event
   for every bit set, waiting or not: a task that read its messages
   without waiting piled them up (Program Manager had 60 with its caret
   blinking), and its WaitEvent then returned at once that many times */
void set_wakebit(HQUEUE hq, WORD bits)
{
    QUEUE __far *q;
    WORD f, post;
    if (!hq)
        return;
    q = q_of(hq);
    f = irq_off();
    q->wakebits |= bits;
    q->changebits |= bits;
    post = (bits & q->wakemask) != 0;
    if (post)
        q->wakemask = 0;
    irq_restore(f);
    if (post && q->task)
        K_POSTEVENT(q->task);
}

void inc_paint(HQUEUE hq)
{
    if (hq) {
        q_of(hq)->npaint++;
        set_wakebit(hq, QS_PAINT);
    }
}

void dec_paint(HQUEUE hq)
{
    QUEUE __far *q;
    if (!hq)
        return;
    q = q_of(hq);
    if (q->npaint && !--q->npaint)
        q->wakebits &= ~QS_PAINT;
}

BOOL post_message(HQUEUE hq, HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    QUEUE __far *q;
    QMSG __far *m;
    WORD f;
    if (!hq)
        return FALSE;
    q = q_of(hq);
    f = irq_off();
    /* 0390h-03B0h: one posted right after the same message to the same
       window takes its place (3.1, US54: two 0390h, one taken, the
       second's wParam) */
    if (msg >= 0x0390 && msg <= 0x03B0 && q->count) {
        m = &q->msgs[(q->head + q->count - 1) % q->size];
        if (m->msg.message == msg && m->msg.hwnd == h) {
            irq_restore(f);
            goto fill;
        }
    }
    if (q->count >= q->size) {
        irq_restore(f);
        return FALSE;
    }
    m = &q->msgs[(q->head + q->count) % q->size];
    q->count++;
    irq_restore(f);
fill:
    m->msg.hwnd = h;
    m->msg.message = msg;
    m->msg.wParam = wp;
    m->msg.lParam = lp;
    m->msg.time = GetTickCount();
    m->msg.pt = ptCursor;
    m->extra = 0;
    set_wakebit(hq, QS_POSTMESSAGE);
    return TRUE;
}

BOOL WINAPI PostMessage(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PWND w;
    if (h == (HWND)0xFFFF) {
        HWND t;
        for (t = PW(hwndDesktop)->hwndChild; t; t = PW(t)->hwndNext)
            post_message(PW(t)->hq, t, msg, wp, lp);
        return TRUE;
    }
    if (!h)
        return post_message(cur_hq(), 0, msg, wp, lp);
    w = valid_wnd(h);
    if (!w)
        return FALSE;
    return post_message(w->hq, h, msg, wp, lp);
}

BOOL WINAPI PostAppMessage(HTASK t, UINT msg, WPARAM wp, LPARAM lp)
{
    return post_message(K_GETTASKQUEUE(t), 0, msg, wp, lp);
}

void WINAPI PostQuitMessage(int code)
{
    HQUEUE hq = cur_hq();
    if (!hq)
        return;
    /* a second before the first is taken: its code is not used (3.1,
       US54) */
    if (q_of(hq)->quit)
        return;
    q_of(hq)->quit = 1;
    q_of(hq)->quitcode = code;
    set_wakebit(hq, QS_POSTMESSAGE);
}

static void move_windows(HWND h, HQUEUE old, HQUEUE hq)
{
    for (; h; h = PW(h)->hwndNext) {
        if (PW(h)->hq == old)
            PW(h)->hq = hq;
        move_windows(PW(h)->hwndChild, old, hq);
    }
}

BOOL WINAPI SetMessageQueue(int size)
{
    HQUEUE old = cur_hq(), hq;
    HTASK t = GetCurrentTask();
    if (size <= 0)
        size = 8;               /* observed (US50): 0 succeeds; UNVERIFIED its size */
    /* the old queue's windows move to the new one (3.1 SDK: call it before
       creating windows; its messages are lost) */
    hq = create_queue(t, size);
    if (!hq)
        return FALSE;
    if (old) {
        QUEUE __far *o = q_of(old), __far *n = q_of(hq);
        n->hinst = o->hinst;
        n->expwinver = o->expwinver;
        /* every window of the old queue, child windows too, and its
           timers and sent messages: only the top-level windows moved, and
           the rest kept the freed queue (USER audit, item 15) */
        move_windows(PW(hwndDesktop)->hwndChild, old, hq);
        move_queue_timers(old, hq);
        smsg_queue_gone(old, hq);
        if (hqInput == old)
            hqInput = hq;
        destroy_queue(old);
    }
    K_SETTASKQUEUE(0, hq);
    return TRUE;
}

/* ---- calling window procedures ---- */

/* The queue of the task that is ending while USER cleans up after it
   (misc.c app_exit; Pietrek ch. 3, AppExit's HQAppExit). Its windows are
   destroyed without a call into the program: TK82 on 3.1, a program that
   ends with INT 21h 4Ch with a window, a child, an owned popup or a
   MessageBox still up, got not one message more after the exit call
   (WM_DESTROY, WM_NCDESTROY, WM_ACTIVATE included), and its windows were
   gone afterwards. Its C runtime has been shut down by then: w16 sent
   them WM_DESTROY and the rest, and Acrobat Reader 2.0's window
   procedure, ending this way after its "Adobe Type Manager was not
   found" box, faulted on its runtime's cleared data and took Windows
   down. USER's own window procedures (the controls, a MessageBox's
   dialog) still run, so that what they hold in USER's heaps is freed: a
   control the program subclassed gets its class's procedure. */
HQUEUE hqAppExit;

static BOOL user_proc(FARPROC f)
{
    static HMODULE um;
    if (!um)
        um = K_GETEXEPTR(hInstUser);
    return f && K_GETEXEPTR((HANDLE)(WORD)((DWORD)f >> 16)) == um;
}

/* the procedure to call for window w: its own, or for an ending task's
   window USER's procedure only (0: none) */
static WNDPROC wnd_proc_of(PWND w)
{
    WNDPROC f = w->lpfnWndProc;
    if (!hqAppExit || w->hq != hqAppExit || user_proc((FARPROC)f))
        return f;
    f = w->cls ? ((PCLS)w->cls)->lpfnWndProc : 0;
    return user_proc((FARPROC)f) ? f : 0;
}

/* a dialog procedure of the ending task is not called either */
BOOL app_exit_skips(PWND w, FARPROC f)
{
    return hqAppExit && w && w->hq == hqAppExit && !user_proc(f);
}

LONG call_wnd(PWND w, HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    WNDPROC f = wnd_proc_of(w);
    if (!f)
        return 0;
    return call_wndproc(f, (WORD)w->hInstance, h, msg, wp, lp);
}

extern BOOL hook_set(int type);
extern LRESULT call_hook(int type, int code, WPARAM wp, LPARAM lp);

/* A sent message to its window procedure, through the WH_CALLWNDPROC
   hooks first (3.1 SDK, CallWndProc: lParam points at the message's
   lParam, wParam, message and window, in that order in memory, which
   the hook may change; wParam nonzero for a message another task sent:
   UNVERIFIED which value 3.1 passes). Until 2026-11-15 w16 never called
   them, so a DDE spy (tests/ole/ocspy.c) saw nothing on w16's USER. */
static LONG call_sent(PWND w, HWND h, UINT msg, WPARAM wp, LPARAM lp, BOOL other)
{
    struct { LPARAM lParam; WPARAM wParam; UINT message; HWND hwnd; } c;
    if (!hook_set(WH_CALLWNDPROC))
        return call_wnd(w, h, msg, wp, lp);
    c.lParam = lp;
    c.wParam = wp;
    c.message = msg;
    c.hwnd = h;
    call_hook(WH_CALLWNDPROC, HC_ACTION, other, (LPARAM)(void __far *)&c);
    /* (again whatever the hook left in hwnd: one that destroyed the
       window left the old pointer in use; USER audit, H6) */
    if ((w = valid_wnd(c.hwnd)) == NULL)
        return 0;
    return call_wnd(w, c.hwnd, c.message, c.wParam, c.lParam);
}

LRESULT WINAPI CallWindowProc(FARPROC f, HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PWND w = valid_wnd(h);
    if (!f)
        return 0;               /* (no call to 0:0; USER audit, M4) */
    return call_wndproc((WNDPROC)f, w ? (WORD)w->hInstance : 0, h, msg, wp, lp);
}

/* DestroyWindow: the messages posted to the window and not yet read go
   (3.1 does not deliver them; a WM_NULL that EndDialog posted to wake a
   common dialog's modal loop outlived the dialog, its handle was reused
   by SNAP's next window, and the message reached that) */
void purge_window_msgs(HQUEUE hq, HWND h)
{
    QUEUE __far *q;
    WORD i, k, f;
    if (!hq)
        return;
    q = q_of(hq);
    f = irq_off();
    for (i = k = 0; i < q->count; i++) {
        QMSG __far *m = &q->msgs[(q->head + i) % q->size];
        if (m->msg.hwnd == h)
            continue;
        if (k != i)
            q->msgs[(q->head + k) % q->size] = *m;
        k++;
    }
    q->count = k;
    if (!k)
        q->wakebits &= ~QS_POSTMESSAGE;
    irq_restore(f);
}

/* the reply given: straight to the sender (Pietrek, Windows Internals ch.
   7: ReplyMessage DirectedYields to the sending task). Without it the
   receiver went on and read input that was not for it: Program Manager,
   answering the WM_NCACTIVATE a program just started sent its hidden Run
   dialog, ended the dialog, became active for a moment and took the
   Alt+Space N typed for the program (boot-test icons on a loaded machine;
   3.1 never did) */
static void reply_yield(HQUEUE from)
{
    if (from && from != cur_hq())
        K_DIRECTEDYIELD(q_of(from)->task);
}

/* ---- the records of inter-task SendMessages (SMSG) ----
   A record is the sender's: it frees it when the reply has come, unless
   the receiver is still in the call (held), which then frees it when the
   call returns (orphan). So neither side touches a freed record: a
   ReplyMessage used to let the sender go on and free it while the
   receiver's window procedure still ran, and the receiver then wrote the
   result into the freed block (USER audit, item 1). Every record in
   flight is on one list, so a task that ends can complete the ones sent to
   it and let go of the ones it sent (smsg_queue_gone). */
static WORD smsgs;

/* what a sender gets when its receiver's task ends before replying
   (probe US29, section se) */
#define SMSG_DEAD_RESULT 0L

static void smsg_free(PSMSG s)
{
    WORD *l;
    for (l = &smsgs; *l; l = &((PSMSG)*l)->all)
        if (*l == (WORD)s) {
            *l = s->all;
            break;
        }
    LocalFree((HLOCAL)s);
}

/* s out of its receiver's list if it still waits there: TRUE if it did */
static BOOL smsg_unqueue(PSMSG s)
{
    QUEUE __far *tq;
    WORD __far *l;
    if (!s->to)
        return FALSE;
    tq = q_of(s->to);
    for (l = &tq->sent; *l; l = &((PSMSG)*l)->next)
        if (*l == (WORD)s) {
            *l = s->next;
            s->next = 0;
            if (!tq->sent)
                tq->wakebits &= ~QS_SENDMESSAGE;
            return TRUE;
        }
    return FALSE;
}

static void smsg_reply(PSMSG s, LONG r)
{
    s->result = r;
    s->done = 1;
    set_wakebit(s->from, QS_SMRESULT);
}

/* The queue hq goes (its task has ended, or SetMessageQueue replaced it:
   then by nhq). What was sent to it and not answered is answered with 0
   (Pietrek ch. 3: AppExit's FlushSentMessages; the value: probe US29,
   section se), what its task sent is let go: the receivers no longer
   reply to its queue, and free the record when their call returns. */
void smsg_queue_gone(HQUEUE hq, HQUEUE nhq)
{
    PSMSG s;
    WORD n;
    for (s = (PSMSG)smsgs; s; s = (PSMSG)n) {
        n = s->all;
        if (nhq) {
            if (s->to == hq && smsg_unqueue(s)) {
                QUEUE __far *q = q_of(nhq);
                WORD __far *l;
                for (l = &q->sent; *l; l = &((PSMSG)*l)->next)
                    ;
                *l = (WORD)s;
                s->to = nhq;
                set_wakebit(nhq, QS_SENDMESSAGE);
            } else if (s->to == hq)
                s->to = nhq;
            if (s->from == hq)
                s->from = nhq;
            continue;
        }
        if (s->to == hq) {
            /* its receiver is gone; held: it ended inside the call, which
               never returns */
            smsg_unqueue(s);
            s->to = 0;
            s->held = 0;
            if (s->orphan || !s->from) {
                smsg_free(s);
                continue;
            }
            if (!s->done)
                smsg_reply(s, SMSG_DEAD_RESULT);
        } else if (s->from == hq) {
            /* its sender is gone: nobody waits for the reply */
            s->from = 0;
            if (s->held)
                s->orphan = 1;
            else {
                smsg_unqueue(s);
                smsg_free(s);
            }
        }
    }
}

static void receive_sent(HQUEUE hq)
{
    QUEUE __far *q;
    PSMSG s;
    (void)hq;
    while ((hq = cur_hq()) != 0 && (q = q_of(hq))->sent) {
        WORD outer;
        PWND w;
        LONG r;
        HQUEUE from;
        s = (PSMSG)q->sent;
        q->sent = s->next;
        s->next = 0;
        if (!q->sent)
            q->wakebits &= ~QS_SENDMESSAGE;
        outer = q->insend;
        q->insend = (WORD)s;
        s->held = 1;
        w = valid_wnd(s->hwnd);
        r = w ? call_sent(w, s->hwnd, s->msg, s->wParam, s->lParam, TRUE) : 0;
        /* still here: held kept the sender (or its end) from freeing it */
        if ((hq = cur_hq()) != 0)
            q_of(hq)->insend = outer;
        s->held = 0;
        if (s->orphan) {
            smsg_free(s);
            continue;
        }
        if (s->done)            /* ReplyMessage answered it */
            continue;
        from = s->from;
        smsg_reply(s, r);       /* the sender may free it from here on */
        reply_yield(from);
    }
}

LONG send_message(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PWND w = valid_wnd(h);
    HQUEUE me, to;
    PSMSG s;
    LONG r;
    if (h == (HWND)0xFFFF) {
        HWND t, n;
        for (t = PW(hwndDesktop)->hwndChild; t; t = n) {
            n = PW(t)->hwndNext;
            send_message(t, msg, wp, lp);
            if (n && !valid_wnd(n))
                break;
        }
        return 0;
    }
    if (!w)
        return 0;
    me = cur_hq();
    to = w->hq;
    if (!to || to == me || !me || !booted)
        return call_sent(w, h, msg, wp, lp, FALSE);
    /* another task's window */
    s = (PSMSG)LocalAlloc(LPTR, sizeof(SMSG));
    if (!s)
        return 0;
    s->from = me;
    s->to = to;
    s->hwnd = h;
    s->msg = msg;
    s->wParam = wp;
    s->lParam = lp;
    s->all = smsgs;
    smsgs = (WORD)s;
    {
        QUEUE __far *tq = q_of(to);
        WORD __far *l;
        for (l = &tq->sent; *l; l = &((PSMSG)*l)->next)
            ;
        *l = (WORD)s;
    }
    set_wakebit(to, QS_SENDMESSAGE);
    while (!s->done) {
        receive_sent(me);
        if (s->done)
            break;
        /* the window went away with the call still queued: unlink it */
        if (!valid_wnd(h) && smsg_unqueue(s)) {
            s->done = 1;
            break;
        }
        me = cur_hq();
        q_of(me)->wakemask = QS_SENDMESSAGE | QS_SMRESULT;
        if (s->to)
            K_DIRECTEDYIELD(q_of(s->to)->task);
        if (!s->done && !(q_of(me)->wakebits & (QS_SENDMESSAGE | QS_SMRESULT)))
            K_WAITEVENT(0);
        q_of(me)->wakebits &= ~QS_SMRESULT;
    }
    r = s->result;
    if (s->held)
        s->orphan = 1;          /* the receiver frees it (receive_sent) */
    else
        smsg_free(s);
    return r;
}

LRESULT WINAPI SendMessage(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    return send_message(h, msg, wp, lp);
}

void WINAPI ReplyMessage(LRESULT r)
{
    HQUEUE hq = cur_hq();
    PSMSG s;
    if (!hq || !q_of(hq)->insend)
        return;
    s = (PSMSG)q_of(hq)->insend;        /* held: not freed under us */
    if (!s->done && !s->orphan && s->from) {
        HQUEUE from = s->from;
        smsg_reply(s, r);
        reply_yield(from);
    }
}

BOOL WINAPI InSendMessage(void)
{
    HQUEUE hq = cur_hq();
    return hq && q_of(hq)->insend != 0;
}

/* ---- getting messages ---- */
static BOOL in_filter(UINT m, UINT lo, UINT hi)
{
    if (!lo && !hi)
        return TRUE;
    return m >= lo && m <= hi;
}

static BOOL wnd_match(HWND h, HWND filter)
{
    return !filter || h == filter || IsChild(filter, h);
}

static BOOL posted_message(HQUEUE hq, HWND hf, UINT lo, UINT hi, BOOL remove, MSG __far *out)
{
    QUEUE __far *q = q_of(hq);
    WORD i, k, f;
    for (i = 0; i < q->count; i++) {
        QMSG __far *m = &q->msgs[(q->head + i) % q->size];
        if (!in_filter(m->msg.message, lo, hi) || !wnd_match(m->msg.hwnd, hf))
            continue;
        *out = m->msg;
        q->msgextra = m->extra;
        if (remove) {
            f = irq_off();
            /* close the gap */
            for (k = i; k + 1 < q->count; k++)
                q->msgs[(q->head + k) % q->size] = q->msgs[(q->head + k + 1) % q->size];
            q->count--;
            if (!q->count)
                q->wakebits &= ~QS_POSTMESSAGE;
            irq_restore(f);
        }
        return TRUE;
    }
    return FALSE;
}

void idle_cursor_check(HQUEUE hq);
void repaint_check(void);
void journal_poll(void);
BOOL journal_active(void);

static BOOL get_message(MSG __far *m, HWND hf, UINT lo, UINT hi, UINT flags, BOOL wait)
{
    HQUEUE hq = cur_hq();
    QUEUE __far *q;
    BOOL remove = (flags & PM_REMOVE) != 0;
    WORD rel;
    if (!hq)
        return FALSE;
    for (;;) {
        repaint_check();
        q = q_of(hq);
        q->changebits = 0;
        receive_sent(hq);
        journal_poll();         /* WH_JOURNALPLAYBACK's next event, if due */
        if (posted_message(hq, hf, lo, hi, remove, m))
            break;
        q = q_of(hq);
        /* WM_QUIT whatever the filter, once nothing posted is left (3.1,
           US61: PeekMessage for WM_USER of one window gave it) */
        if (q->quit && !q->count) {
            m->hwnd = 0;
            m->message = WM_QUIT;
            m->wParam = q->quitcode;
            m->lParam = 0;
            m->time = GetTickCount();
            m->pt = ptCursor;
            if (remove)
                q->quit = 0;
            break;
        }
        if (input_message(hq, hf, lo, hi, remove, m))
            break;
        if (in_filter(WM_PAINT, lo, hi) && paint_message(hq, hf, m))
            break;
        /* (WM_SYSTIMER's range too: a filter of it alone never had its
           timers; USER audit, M2) */
        if ((in_filter(WM_TIMER, lo, hi) || in_filter(WM_SYSTIMER, lo, hi)) &&
            timer_message(q_of(hq), hq, hf, lo, hi, remove, m))
            break;
        if (!wait) {
            if (!(flags & PM_NOYIELD))
                K_OLDYIELD();
            return FALSE;
        }
        q = q_of(hq);
        q->wakemask = QS_ALLINPUT | QS_SENDMESSAGE;
        /* what may be waiting for this call: sent messages always;
           posted ones only when one came during this pass (the rest
           are outside the filter); paints and timers only when the
           filter takes them. A GetMessage for the DDE range alone (the
           Entertainment Pack 2 and 3 setups' wait for WM_DDE_ACK) went
           round this loop for ever, never yielding, while its own
           progress window waited to be painted: Program Manager never
           ran to answer, and Windows stood still. */
        rel = QS_SENDMESSAGE | (q->changebits & QS_POSTMESSAGE);
        if (in_filter(WM_PAINT, lo, hi))
            rel |= QS_PAINT;
        if (in_filter(WM_TIMER, lo, hi) || in_filter(WM_SYSTIMER, lo, hi))
            rel |= QS_TIMER;
        if (!(q->wakebits & rel) && !input_pending) {
            idle_cursor_check(hq);
            /* a playback's events come by polling: no sleep meanwhile */
            if (journal_active())
                K_OLDYIELD();
            else if (!input_pending)
                K_WAITEVENT(0);
        }
        else if (input_pending && !(q->wakebits & rel))
            K_OLDYIELD();
    }
    q = q_of(hq);
    q->msgtime = m->time;
    q->msgpos = MAKELONG(m->pt.x, m->pt.y);
    /* WH_GETMESSAGE (3.1 SDK, GetMsgProc: lParam the MSG, which the hook
       may change), for PM_NOREMOVE too, wParam the flags (3.1, US61) */
    if (hook_set(WH_GETMESSAGE))
        call_hook(WH_GETMESSAGE, HC_ACTION, flags, (LPARAM)m);
    return TRUE;
}

/* USER.332, UserYield: what KERNEL's Yield is for a task with a queue
   (Pietrek ch. 6): the inter-task SendMessages waiting for the task are
   answered before it gives up the processor and again when it gets it
   back, so no sender stays blocked on a task that is only yielding.
   (A stub here used to make every Yield of such a task do nothing.) */
void WINAPI U_USERYIELD(void)
{
    HQUEUE hq = cur_hq();
    receive_sent(hq);
    K_OLDYIELD();
    receive_sent(cur_hq());
}

/* A bad MSG: GetMessage -1, PeekMessage FALSE, the message left in the
   queue; DispatchMessage 0 (3.1, US27) */
BOOL WINAPI GetMessage(MSG __far *m, HWND h, UINT lo, UINT hi)
{
    if (GP_BADP(m))
        return -1;
    get_message(m, h, lo, hi, PM_REMOVE, TRUE);
    return m->message != WM_QUIT;
}

BOOL WINAPI PeekMessage(MSG __far *m, HWND h, UINT lo, UINT hi, UINT flags)
{
    if (GP_BADP(m))
        return FALSE;
    return get_message(m, h, lo, hi, flags, FALSE);
}

void WINAPI WaitMessage(void)
{
    HQUEUE hq = cur_hq();
    QUEUE __far *q;
    MSG m;
    if (!hq)
        return;
    for (;;) {
        /* the wake mask first, then the look: a bit set in between still
           posts the event WaitEvent takes (set_wakebit) */
        q_of(hq)->wakemask = QS_ALLINPUT | QS_SENDMESSAGE;
        repaint_check();
        receive_sent(hq);
        q = q_of(hq);
        /* a timer by its wake bit: one a filtered GetMessage passed over
           keeps its count but not the bit (timer.c, timer_message) */
        if (q->count || q->quit || q->npaint || (q->wakebits & QS_TIMER) || input_pending)
            return;
        if (PeekMessage(&m, 0, 0, 0, PM_NOREMOVE | PM_NOYIELD))
            return;
        if (journal_active()) {         /* playback input comes by polling */
            K_OLDYIELD();
            continue;
        }
        K_WAITEVENT(0);
    }
}

LONG WINAPI DispatchMessage(const MSG __far *m)
{
    PWND w;
    LONG r;
    if (GP_BAD(m))
        return 0;
    if ((m->message == WM_TIMER || m->message == WM_SYSTIMER) && m->lParam)
        return call_wndproc((WNDPROC)m->lParam, 0, m->hwnd, m->message, m->wParam,
                            GetTickCount());
    w = valid_wnd(m->hwnd);
    if (!w)
        return 0;
    if (m->message == WM_PAINT || m->message == WM_PAINTICON)
        w->flags |= WF_PAINTPENDING;
    r = call_wnd(w, m->hwnd, m->message, m->wParam, m->lParam);
    if ((m->message == WM_PAINT || m->message == WM_PAINTICON) && (w = valid_wnd(m->hwnd)) != 0 &&
        (w->flags & WF_PAINTPENDING) && (w->hrgnUpdate || (w->flags & WF_INTERNALPAINT))) {
        /* the window did not call BeginPaint: validate it, as Windows does
           after sending it WM_NCPAINT/WM_ERASEBKGND (UNVERIFIED which of
           those). A flag set before the call and cleared by BeginPaint
           tells (Pietrek, Windows Internals, ch. 7, DispatchMessage): a
           window that painted and invalidated itself again meanwhile
           keeps that update region for its next WM_PAINT. */
        PAINTSTRUCT ps;
        BeginPaint(m->hwnd, &ps);
        EndPaint(m->hwnd, &ps);
    }
    if ((m->message == WM_PAINT || m->message == WM_PAINTICON) && (w = valid_wnd(m->hwnd)) != 0)
        w->flags &= ~WF_PAINTPENDING;
    return r;
}

DWORD WINAPI GetMessagePos(void)
{
    HQUEUE hq = cur_hq();
    return hq ? q_of(hq)->msgpos : 0;
}

LONG WINAPI GetMessageTime(void)
{
    HQUEUE hq = cur_hq();
    return hq ? q_of(hq)->msgtime : 0;
}

LONG WINAPI GetMessageExtraInfo(void)
{
    HQUEUE hq = cur_hq();
    return hq ? q_of(hq)->msgextra : 0;
}

DWORD WINAPI GetQueueStatus(UINT flags)
{
    HQUEUE hq = cur_hq();
    QUEUE __far *q;
    DWORD r;
    if (!hq)
        return 0;
    q = q_of(hq);
    r = MAKELONG(q->changebits & flags, q->wakebits & flags);
    q->changebits &= ~flags;
    return r;
}

BOOL WINAPI GetInputState(void)
{
    return input_pending != 0;
}

UINT WINAPI RegisterWindowMessage(LPCSTR s)
{
    UINT r;
    r = AddAtom(s);
    return r;
}

/* InitApp (USER.5): the task's queue */
int WINAPI U_INITAPP(HINSTANCE hinst)
{
    HQUEUE hq = cur_hq();
    if (!hq) {
        hq = create_queue(GetCurrentTask(), 0);
        if (!hq)
            return 0;
        K_SETTASKQUEUE(0, hq);
    }
    {
        extern LONG WINAPI U_SIGNALPROC(HANDLE, WORD, WORD, HINSTANCE, HQUEUE);
        extern HGLOBAL WINAPI U_LOADDIBICONHANDLER(HGLOBAL, HMODULE, HRSRC);
        extern HGLOBAL WINAPI U_LOADDIBCURSORHANDLER(HGLOBAL, HMODULE, HRSRC);
        K_SETTASKSIGNALPROC(0, (FARPROC)U_SIGNALPROC);
        /* the program's icons and cursors load through USER's DIB
           handlers (Pietrek; 9.4: TK28, TK30) */
        SetResourceHandler(hinst, RT_ICON, (RSRCHDLRPROC)U_LOADDIBICONHANDLER);
        SetResourceHandler(hinst, RT_CURSOR, (RSRCHDLRPROC)U_LOADDIBCURSORHANDLER);
    }
    q_of(hq)->hinst = hinst;
    q_of(hq)->expwinver = K_GETEXPWINVER(K_GETEXEPTR(hinst));
    if (booted) {
        open_boot_drivers();            /* the first InitApp's (driver.c) */
        net_open();                     /* [boot] network.drv (net.c) */
        screensave_init();              /* its idle timer (misc.c) */
    }
    return 1;
}
