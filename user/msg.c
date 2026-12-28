/**
 * @file msg.c
 * @brief Message queues and the message functions.
 *
 * One queue per task (InitApp creates it; KERNEL keeps it in the TDB:
 * SetTaskQueue/GetTaskQueue). Posted messages wait in a ring in the queue (8
 * entries unless SetMessageQueue says otherwise: the 3.1 SDK's default); input,
 * WM_PAINT and WM_TIMER are made when GetMessage or PeekMessage looks for them,
 * in that order after posted messages (Pietrek, Windows Internals, ch. 7). A
 * task waits in KERNEL's WaitEvent; whoever gives it something to do sets a wake
 * bit in its queue and PostEvents it. SendMessage to another task's window queues
 * the call there and waits for the reply, handling messages sent to its own queue
 * meanwhile.
 */
#include "user.h"

/** The queue size without SetMessageQueue, in messages (3.1 SDK). */
#define DEF_QUEUE       8
/** The most bytes a queue may have: one segment. */
#define QUEUE_MAX       0xFFF0UL
/** Messages of which one posted right after the same takes its place. */
#define MERGE_FIRST     0x0390
#define MERGE_LAST      0x03B0
/** What a waiting task wakes for. */
#define WAKE_ALL        (QS_ALLINPUT | QS_SENDMESSAGE)
/** What a sender gets when its receiver's task ends before replying (probe US29,
 *  section se). */
#define SMSG_DEAD_RESULT 0L

LRESULT call_hook(int type, int code, WPARAM wp, LPARAM lp);    /* hook.c */
void idle_cursor_check(HQUEUE hq);              /* input.c */
void journal_poll(void);
BOOL journal_active(void);
void repaint_check(void);                       /* misc.c */
LONG WINAPI U_SIGNALPROC(HANDLE, WORD, WORD, HINSTANCE, HQUEUE);
HGLOBAL WINAPI U_LOADDIBICONHANDLER(HGLOBAL, HMODULE, HRSRC);   /* icon.c */
HGLOBAL WINAPI U_LOADDIBCURSORHANDLER(HGLOBAL, HMODULE, HRSRC);

/** All queues; the boot task's. */
HQUEUE hqFirst;
HQUEUE hqBoot;
/**
 * The queue of the task that is ending while USER cleans up after it (misc.c
 * app_exit; Pietrek ch. 3, AppExit's HQAppExit).
 *
 * Its windows are destroyed without a call into the program: TK82 on 3.1, a
 * program that ends with INT 21h 4Ch with a window, a child, an owned popup or a
 * MessageBox still up, got not one message more after the exit call (WM_DESTROY,
 * WM_NCDESTROY, WM_ACTIVATE included), and its windows were gone afterwards. Its
 * C runtime has been shut down by then: w16 sent them WM_DESTROY and the rest,
 * and Acrobat Reader 2.0's window procedure, ending this way after its "Adobe
 * Type Manager was not found" box, faulted on its runtime's cleared data and took
 * Windows down. USER's own window procedures (the controls, a MessageBox's
 * dialog) still run, so that what they hold in USER's heaps is freed: a control
 * the program subclassed gets its class's procedure.
 */
HQUEUE hqAppExit;
/** The inter-task SendMessages in flight ("the records" below). */
static WORD smsgs;

/* ---- queues ---- */

/** @brief A queue. (Called at interrupt time.) */
QUEUE __far *q_of(HQUEUE hq)
{
    return (QUEUE __far *)MAKELP(hq, 0);
}

/** @brief The current task's queue. */
HQUEUE cur_hq(void)
{
    return K_GETTASKQUEUE(0);
}

/**
 * @brief Makes a queue.
 *
 * Fixed: the event procedures and the timer tick set its wake bits at interrupt
 * time, and a moveable block can be in the middle of moving then (GlobalLock does
 * not stop that in protected mode).
 * @param size in messages, 0 for the default
 * @return 0 without memory, or for a queue past one segment (its size wrapped and
 *         a few bytes held thousands of messages; USER audit, H2)
 */
HQUEUE create_queue(HTASK task, WORD size)
{
    DWORD bytes;
    HGLOBAL g;
    QUEUE __far *q;
    if (!size)
        size = DEF_QUEUE;
    bytes = sizeof(QUEUE) + (DWORD)(size - 1) * sizeof(QMSG);
    if (bytes > QUEUE_MAX)
        return 0;
    g = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT | GMEM_SHARE, bytes);
    if (!g)
        return 0;
    q = (QUEUE __far *)GlobalLock(g);
    q->task = task;
    q->size = size;
    q->next = hqFirst;
    hqFirst = FP_SEG(q);
    return FP_SEG(q);
}

/** @brief Frees a queue: its timers, what was sent to it and from it. */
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

/**
 * @brief Sets a queue's wake bits (Pietrek, Windows Internals ch. 7:
 *        SetWakeBit2). Called at interrupt time.
 *
 * The task gets an event only when it waits for one of them (its wake mask), the
 * mask then cleared: one event per wait. w16 posted an event for every bit set,
 * waiting or not: a task that read its messages without waiting piled them up
 * (Program Manager had 60 with its caret blinking), and its WaitEvent then returned
 * at once that many times.
 */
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

/** @brief Counts a window more with something to paint. */
void inc_paint(HQUEUE hq)
{
    if (hq) {
        q_of(hq)->npaint++;
        set_wakebit(hq, QS_PAINT);
    }
}

/** @brief Counts one less. */
void dec_paint(HQUEUE hq)
{
    QUEUE __far *q;
    if (!hq)
        return;
    q = q_of(hq);
    if (q->npaint && !--q->npaint)
        q->wakebits &= ~QS_PAINT;
}

/* ---- posted messages ---- */

/** @brief The ring's entry i, counted from its first message. */
static QMSG __far *q_entry(QUEUE __far *q, WORD i)
{
    i += q->head;
    return &q->msgs[i >= q->size ? i - q->size : i];
}

/** @brief The entry a posted message goes to. 0390h-03B0h: one posted right after
 *         the same message to the same window takes its place (3.1, US54: two
 *         0390h, one taken, the second's wParam). @return NULL if the queue is
 *         full */
static QMSG __far *entry_for(QUEUE __far *q, HWND h, UINT msg)
{
    QMSG __far *m;
    if (msg >= MERGE_FIRST && msg <= MERGE_LAST && q->count) {
        m = q_entry(q, q->count - 1);
        if (m->msg.message == msg && m->msg.hwnd == h)
            return m;
    }
    return q->count < q->size ? q_entry(q, q->count++) : (QMSG __far *)0;
}

/** @brief Posts a message to a queue. @param h its window, 0 for none @return
 *         FALSE if the queue is full */
BOOL post_message(HQUEUE hq, HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    QMSG __far *m;
    WORD f;
    if (!hq)
        return FALSE;
    f = irq_off();
    m = entry_for(q_of(hq), h, msg);
    irq_restore(f);
    if (!m)
        return FALSE;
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

/** @brief USER.110. @param h the window, 0 for the task itself, HWND_BROADCAST
 *         for every top-level window */
BOOL WINAPI PostMessage(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PWND w;
    HWND t;
    if (h == HWND_BROADCAST) {
        for (t = PW(hwndDesktop)->hwndChild; t; t = w->hwndNext) {
            w = PW(t);
            post_message(w->hq, t, msg, wp, lp);
        }
        return TRUE;
    }
    if (!h)
        return post_message(cur_hq(), 0, msg, wp, lp);
    w = valid_wnd(h);
    return w && post_message(w->hq, h, msg, wp, lp);
}

/** @brief USER.116. */
BOOL WINAPI PostAppMessage(HTASK t, UINT msg, WPARAM wp, LPARAM lp)
{
    return post_message(K_GETTASKQUEUE(t), 0, msg, wp, lp);
}

/** @brief USER.6. A second before the first is taken: its code is not used (3.1,
 *         US54). */
void WINAPI PostQuitMessage(int code)
{
    HQUEUE hq = cur_hq();
    QUEUE __far *q;
    if (!hq || (q = q_of(hq))->quit)
        return;
    q->quit = 1;
    q->quitcode = code;
    set_wakebit(hq, QS_POSTMESSAGE);
}

/**
 * @brief Gives a queue's windows, h and those after and under it, to another.
 */
static void move_windows(HWND h, HQUEUE old, HQUEUE hq)
{
    for (; h; h = PW(h)->hwndNext) {
        if (PW(h)->hq == old)
            PW(h)->hq = hq;
        move_windows(PW(h)->hwndChild, old, hq);
    }
}

/**
 * @brief USER.266: a new queue for the task.
 *
 * The old queue's windows move to the new one (3.1 SDK: call it before creating
 * windows; its messages are lost): every window, child windows too, and its
 * timers and sent messages; only the top-level windows moved, and the rest kept
 * the freed queue (USER audit, item 15).
 * @param size observed (US50): 0 succeeds; UNVERIFIED its size
 */
BOOL WINAPI SetMessageQueue(int size)
{
    HQUEUE old = cur_hq(), hq = create_queue(GetCurrentTask(), max(size, 0));
    if (!hq)
        return FALSE;
    if (old) {
        q_of(hq)->hinst = q_of(old)->hinst;
        q_of(hq)->expwinver = q_of(old)->expwinver;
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

/** @brief Whether a procedure is USER's. */
static BOOL user_proc(FARPROC f)
{
    static HMODULE um;
    if (!um)
        um = K_GETEXEPTR(hInstUser);
    return f && K_GETEXEPTR((HANDLE)(WORD)((DWORD)f >> 16)) == um;
}

/**
 * @brief The procedure to call for a window: its own, or for an ending task's window
 *        USER's procedure only (0: none).
 */
static WNDPROC wnd_proc_of(PWND w)
{
    WNDPROC f = w->lpfnWndProc;
    if (!hqAppExit || w->hq != hqAppExit || user_proc((FARPROC)f))
        return f;
    f = w->cls ? ((PCLS)w->cls)->lpfnWndProc : 0;
    return user_proc((FARPROC)f) ? f : 0;
}

/**
 * @brief Whether a dialog procedure is the ending task's: it is not called either.
 */
BOOL app_exit_skips(PWND w, FARPROC f)
{
    return hqAppExit && w && w->hq == hqAppExit && !user_proc(f);
}

/** @brief Calls a window's procedure. */
LONG call_wnd(PWND w, HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    WNDPROC f = wnd_proc_of(w);
    return f ? call_wndproc(f, (WORD)w->hInstance, h, msg, wp, lp) : 0;
}

/**
 * @brief Gives a sent message to its window procedure, through the WH_CALLWNDPROC
 *        hooks first.
 *
 * 3.1 SDK, CallWndProc: lParam points at the message's lParam, wParam, message and
 * window, in that order in memory, which the hook may change; wParam nonzero for a
 * message another task sent: UNVERIFIED which value 3.1 passes. Until 2026-11-15
 * w16 never called them, so a DDE spy (tests/ole/ocspy.c) saw nothing on w16's
 * USER.
 * @param other whether another task sent it
 */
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

/** @brief USER.122. No call to 0:0 (USER audit, M4). */
LRESULT WINAPI CallWindowProc(FARPROC f, HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PWND w = valid_wnd(h);
    if (!f)
        return 0;               /* (no call to 0:0; USER audit, M4) */
    return call_wndproc((WNDPROC)f, w ? (WORD)w->hInstance : 0, h, msg, wp, lp);
}

/** @brief DestroyWindow: the messages posted to the window and not yet read go
 *         (3.1 does not deliver them; a WM_NULL that EndDialog posted to wake a
 *         common dialog's modal loop outlived the dialog, its handle was reused
 *         by SNAP's next window, and the message reached that). */
void purge_window_msgs(HQUEUE hq, HWND h)
{
    QUEUE __far *q;
    QMSG __far *m;
    WORD i, k, f;
    if (!hq || !(q = q_of(hq))->count)
        return;
    f = irq_off();
    for (i = k = 0; i < q->count; i++) {
        m = q_entry(q, i);
        if (m->msg.hwnd == h)
            continue;
        if (k != i)
            *q_entry(q, k) = *m;
        k++;
    }
    q->count = k;
    if (!k)
        q->wakebits &= ~QS_POSTMESSAGE;
    irq_restore(f);
}

/**
 * @brief The reply given: straight to the sender (Pietrek, Windows Internals ch. 7:
 *        ReplyMessage DirectedYields to the sending task).
 *
 * Without it the receiver went on and read input that was not for it: Program
 * Manager, answering the WM_NCACTIVATE a program just started sent its hidden Run
 * dialog, ended the dialog, became active for a moment and took the Alt+Space N
 * typed for the program (boot-test icons on a loaded machine; 3.1 never did).
 */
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
/** @brief Frees a record. */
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

/**
 * @brief Takes a record out of its receiver's list. @return TRUE if it still waited
 *        there
 */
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

/** @brief Puts a record at the end of a queue's list, and wakes its task. */
static void smsg_queue(PSMSG s, HQUEUE to)
{
    WORD __far *l;
    for (l = &q_of(to)->sent; *l; l = &((PSMSG)*l)->next)
        ;
    *l = (WORD)s;
    s->to = to;
    set_wakebit(to, QS_SENDMESSAGE);
}

/** @brief Answers a record; the sender may go on. */
static void smsg_reply(PSMSG s, LONG r)
{
    s->result = r;
    s->done = 1;
    set_wakebit(s->from, QS_SMRESULT);
}

/** @brief A record of a queue that is replaced (SetMessageQueue). */
static void smsg_move(PSMSG s, HQUEUE hq, HQUEUE nhq)
{
    if (s->to == hq) {
        if (smsg_unqueue(s))
            smsg_queue(s, nhq);
        else
            s->to = nhq;
    }
    if (s->from == hq)
        s->from = nhq;
}

/** @brief A record whose receiver is gone; held: it ended inside the call, which
 *         never returns. */
static void smsg_no_receiver(PSMSG s)
{
    smsg_unqueue(s);
    s->to = 0;
    s->held = 0;
    if (s->orphan || !s->from)
        smsg_free(s);
    else if (!s->done)
        smsg_reply(s, SMSG_DEAD_RESULT);
}

/** @brief A record whose sender is gone: nobody waits for the reply. */
static void smsg_no_sender(PSMSG s)
{
    s->from = 0;
    if (s->held)
        s->orphan = 1;
    else {
        smsg_unqueue(s);
        smsg_free(s);
    }
}

/**
 * @brief A queue goes: its task has ended, or SetMessageQueue replaced it.
 *
 * What was sent to it and not answered is answered with 0 (Pietrek ch. 3:
 * AppExit's FlushSentMessages; the value: probe US29, section se), what its task
 * sent is let go: the receivers no longer reply to its queue, and free the record
 * when their call returns.
 * @param nhq the queue in its place, 0 for none
 */
void smsg_queue_gone(HQUEUE hq, HQUEUE nhq)
{
    PSMSG s;
    WORD n;
    for (s = (PSMSG)smsgs; s; s = (PSMSG)n) {
        n = s->all;
        if (nhq)
            smsg_move(s, hq, nhq);
        else if (s->to == hq)
            smsg_no_receiver(s);
        else if (s->from == hq)
            smsg_no_sender(s);
    }
}

/** @brief Handles the messages other tasks sent to the current one. */
static void receive_sent(void)
{
    HQUEUE hq, from;
    QUEUE __far *q;
    WORD outer;
    PSMSG s;
    PWND w;
    LONG r;
    while ((hq = cur_hq()) != 0 && (q = q_of(hq))->sent) {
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
        if (s->orphan)
            smsg_free(s);
        else if (!s->done) {            /* (else ReplyMessage answered it) */
            from = s->from;
            smsg_reply(s, r);           /* the sender may free it from here on */
            reply_yield(from);
        }
    }
}

/** @brief Waits for a record's answer, handling what is sent to this task
 *         meanwhile. */
static void smsg_wait(PSMSG s)
{
    QUEUE __far *q;
    while (!s->done) {
        receive_sent();
        if (s->done)
            break;
        /* the window went away with the call still queued: unlink it */
        if (!valid_wnd(s->hwnd) && smsg_unqueue(s))
            break;
        q = q_of(cur_hq());
        q->wakemask = QS_SENDMESSAGE | QS_SMRESULT;
        if (s->to)
            K_DIRECTEDYIELD(q_of(s->to)->task);
        if (!s->done && !(q->wakebits & (QS_SENDMESSAGE | QS_SMRESULT)))
            K_WAITEVENT(0);
        q->wakebits &= ~QS_SMRESULT;
    }
}

/** @brief Sends a message to another task's window, and waits for the answer.
 *         @return 0 without memory */
static LONG send_other(HQUEUE me, HQUEUE to, HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PSMSG s = (PSMSG)LocalAlloc(LPTR, sizeof(SMSG));
    LONG r;
    if (!s)
        return 0;
    s->from = me;
    s->hwnd = h;
    s->msg = msg;
    s->wParam = wp;
    s->lParam = lp;
    s->all = smsgs;
    smsgs = (WORD)s;
    smsg_queue(s, to);
    smsg_wait(s);
    r = s->result;
    if (s->held)
        s->orphan = 1;          /* the receiver frees it (receive_sent) */
    else
        smsg_free(s);
    return r;
}

/** @brief Sends a message to every top-level window. A next one that has gone
 *         ends it. */
static void send_all(UINT msg, WPARAM wp, LPARAM lp)
{
    HWND t, n;
    for (t = PW(hwndDesktop)->hwndChild; t; t = n && valid_wnd(n) ? n : 0) {
        n = PW(t)->hwndNext;
        send_message(t, msg, wp, lp);
    }
}

/** @brief SendMessage. @param h the window, HWND_BROADCAST for every top-level
 *         one @return the answer; 0 for a bad window */
LONG send_message(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    PWND w = valid_wnd(h);
    HQUEUE me;
    if (!w) {
        if (h == HWND_BROADCAST)
            send_all(msg, wp, lp);
        return 0;
    }
    me = cur_hq();
    if (!w->hq || w->hq == me || !me || !booted)
        return call_sent(w, h, msg, wp, lp, FALSE);
    return send_other(me, w->hq, h, msg, wp, lp);
}

/** @brief USER.111. */
LRESULT WINAPI SendMessage(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    return send_message(h, msg, wp, lp);
}

/** @brief USER.115: answers the message another task sent, before its procedure
 *         returns. */
void WINAPI ReplyMessage(LRESULT r)
{
    HQUEUE hq = cur_hq(), from;
    PSMSG s = hq ? (PSMSG)q_of(hq)->insend : (PSMSG)0;  /* held: not freed under us */
    if (!s || s->done || s->orphan || !s->from)
        return;
    from = s->from;
    smsg_reply(s, r);
    reply_yield(from);
}

/** @brief USER.192. */
BOOL WINAPI InSendMessage(void)
{
    HQUEUE hq = cur_hq();
    return hq && q_of(hq)->insend != 0;
}

/* ---- getting messages ---- */

/** @brief Whether a message passes a filter. @param lo, hi its range; 0 and 0:
 *         all */
static BOOL in_filter(UINT m, UINT lo, UINT hi)
{
    return (!lo && !hi) || (m >= lo && m <= hi);
}

/** @brief Whether a filter takes timers' messages. (WM_SYSTIMER's range too: a
 *         filter of it alone never had its timers; USER audit, M2.) */
static BOOL takes_timers(UINT lo, UINT hi)
{
    return in_filter(WM_TIMER, lo, hi) || in_filter(WM_SYSTIMER, lo, hi);
}

/**
 * @brief Whether a message's window passes a window filter: it or a child of it.
 */
static BOOL wnd_match(HWND h, HWND filter)
{
    return !filter || h == filter || IsChild(filter, h);
}

/** @brief Takes entry i out of the ring: the first by moving the head on, one
 *         further back by closing the gap. */
static void take_entry(QUEUE __far *q, WORD i)
{
    WORD f = irq_off();
    if (!i) {
        if (++q->head >= q->size)
            q->head = 0;
    } else
        for (; i + 1 < q->count; i++)
            *q_entry(q, i) = *q_entry(q, i + 1);
    if (!--q->count)
        q->wakebits &= ~QS_POSTMESSAGE;
    irq_restore(f);
}

/** @brief The first posted message that passes the filter. @param out receives
 *         it @return FALSE for none */
static BOOL posted_message(HQUEUE hq, HWND hf, UINT lo, UINT hi, BOOL remove, MSG __far *out)
{
    QUEUE __far *q = q_of(hq);
    QMSG __far *m;
    WORD i;
    for (i = 0; i < q->count; i++) {
        m = q_entry(q, i);
        if (!in_filter(m->msg.message, lo, hi) || !wnd_match(m->msg.hwnd, hf))
            continue;
        *out = m->msg;
        q->msgextra = m->extra;
        if (remove)
            take_entry(q, i);
        return TRUE;
    }
    return FALSE;
}

/** @brief WM_QUIT, whatever the filter, once nothing posted is left (3.1, US61:
 *         PeekMessage for WM_USER of one window gave it). @return FALSE without
 *         PostQuitMessage */
static BOOL quit_message(HQUEUE hq, BOOL remove, MSG __far *m)
{
    QUEUE __far *q = q_of(hq);
    if (!q->quit || q->count)
        return FALSE;
    m->hwnd = 0;
    m->message = WM_QUIT;
    m->wParam = q->quitcode;
    m->lParam = 0;
    m->time = GetTickCount();
    m->pt = ptCursor;
    if (remove)
        q->quit = 0;
    return TRUE;
}

/** @brief The task's next message that passes the filter. @return FALSE for
 *         none */
static BOOL next_message(HQUEUE hq, HWND hf, UINT lo, UINT hi, BOOL remove, MSG __far *m)
{
    return posted_message(hq, hf, lo, hi, remove, m) || quit_message(hq, remove, m) ||
           input_message(hq, hf, lo, hi, remove, m) ||
           (in_filter(WM_PAINT, lo, hi) && paint_message(hq, hf, m)) ||
           (takes_timers(lo, hi) && timer_message(q_of(hq), hq, hf, lo, hi, remove, m));
}

/**
 * @brief Sleeps until something may have come for a GetMessage.
 *
 * What may be waiting for this call: sent messages always; posted ones only when
 * one came during this pass (the rest are outside the filter); paints and timers
 * only when the filter takes them. A GetMessage for the DDE range alone (the
 * Entertainment Pack 2 and 3 setups' wait for WM_DDE_ACK) went round its loop for
 * ever, never yielding, while its own progress window waited to be painted:
 * Program Manager never ran to answer, and Windows stood still.
 */
static void wait_message(HQUEUE hq, UINT lo, UINT hi)
{
    QUEUE __far *q = q_of(hq);
    WORD rel;
    q->wakemask = WAKE_ALL;
    rel = QS_SENDMESSAGE | (q->changebits & QS_POSTMESSAGE);
    if (in_filter(WM_PAINT, lo, hi))
        rel |= QS_PAINT;
    if (takes_timers(lo, hi))
        rel |= QS_TIMER;
    if (q->wakebits & rel)
        return;
    if (!input_pending) {
        idle_cursor_check(hq);
        /* a playback's events come by polling: no sleep meanwhile */
        if (!journal_active()) {
            if (!input_pending)
                K_WAITEVENT(0);
            return;
        }
    }
    K_OLDYIELD();
}

/**
 * @brief GetMessage and PeekMessage.
 * @param m     receives the message
 * @param hf    only for this window and its children, 0 for any
 * @param lo, hi the filter
 * @param flags PM_
 * @param wait  TRUE to wait for one
 * @return FALSE for none
 */
static BOOL get_message(MSG __far *m, HWND hf, UINT lo, UINT hi, UINT flags, BOOL wait)
{
    HQUEUE hq = cur_hq();
    QUEUE __far *q;
    if (!hq)
        return FALSE;
    for (;;) {
        repaint_check();
        q_of(hq)->changebits = 0;
        receive_sent();
        journal_poll();         /* WH_JOURNALPLAYBACK's next event, if due */
        if (next_message(hq, hf, lo, hi, (flags & PM_REMOVE) != 0, m))
            break;
        if (!wait) {
            if (!(flags & PM_NOYIELD))
                K_OLDYIELD();
            return FALSE;
        }
        wait_message(hq, lo, hi);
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

/**
 * @brief USER.332: what KERNEL's Yield is for a task with a queue (Pietrek ch.
 *        6).
 *
 * The inter-task SendMessages waiting for the task are answered before it gives
 * up the processor and again when it gets it back, so no sender stays blocked on
 * a task that is only yielding. (A stub here used to make every Yield of such a
 * task do nothing.)
 */
void WINAPI U_USERYIELD(void)
{
    receive_sent();
    K_OLDYIELD();
    receive_sent();
}

/**
 * @brief USER.108. @return FALSE for WM_QUIT; -1 for a bad MSG, the message left in
 *        the queue (3.1, US27)
 */
BOOL WINAPI GetMessage(MSG __far *m, HWND h, UINT lo, UINT hi)
{
    if (GP_BADP(m))
        return -1;
    get_message(m, h, lo, hi, PM_REMOVE, TRUE);
    return m->message != WM_QUIT;
}

/**
 * @brief USER.109. A bad MSG: FALSE, the message left in the queue (3.1, US27)
 */
BOOL WINAPI PeekMessage(MSG __far *m, HWND h, UINT lo, UINT hi, UINT flags)
{
    if (GP_BADP(m))
        return FALSE;
    return get_message(m, h, lo, hi, flags, FALSE);
}

/** @brief USER.112. */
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
        q_of(hq)->wakemask = WAKE_ALL;
        repaint_check();
        receive_sent();
        q = q_of(hq);
        /* a timer by its wake bit: one a filtered GetMessage passed over
           keeps its count but not the bit (timer.c, timer_message) */
        if (q->count || q->quit || q->npaint || (q->wakebits & QS_TIMER) || input_pending)
            return;
        if (PeekMessage(&m, 0, 0, 0, PM_NOREMOVE | PM_NOYIELD))
            return;
        if (journal_active())           /* playback input comes by polling */
            K_OLDYIELD();
        else
            K_WAITEVENT(0);
    }
}

/**
 * @brief Ends the dispatch of a WM_PAINT.
 *
 * A window that did not call BeginPaint: it is validated, as Windows does after
 * sending it WM_NCPAINT/WM_ERASEBKGND (UNVERIFIED which of those). A flag set
 * before the call and cleared by BeginPaint tells (Pietrek, Windows Internals,
 * ch. 7, DispatchMessage): a window that painted and invalidated itself again
 * meanwhile keeps that update region for its next WM_PAINT.
 */
static void painted(HWND h)
{
    PWND w = valid_wnd(h);
    PAINTSTRUCT ps;
    if (w && (w->flags & WF_PAINTPENDING) && (w->hrgnUpdate || (w->flags & WF_INTERNALPAINT))) {
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        w = valid_wnd(h);
    }
    if (w)
        w->flags &= ~WF_PAINTPENDING;
}

/** @brief USER.114. A bad MSG: 0 (3.1, US27) */
LONG WINAPI DispatchMessage(const MSG __far *m)
{
    BOOL paint;
    HWND h;
    PWND w;
    LONG r;
    if (GP_BAD(m))
        return 0;
    if ((m->message == WM_TIMER || m->message == WM_SYSTIMER) && m->lParam)
        return call_wndproc((WNDPROC)m->lParam, 0, m->hwnd, m->message, m->wParam,
                            GetTickCount());
    h = m->hwnd;
    w = valid_wnd(h);
    if (!w)
        return 0;
    paint = m->message == WM_PAINT || m->message == WM_PAINTICON;
    if (paint)
        w->flags |= WF_PAINTPENDING;
    r = call_wnd(w, h, m->message, m->wParam, m->lParam);
    if (paint)
        painted(h);
    return r;
}

/** @brief USER.119. */
DWORD WINAPI GetMessagePos(void)
{
    HQUEUE hq = cur_hq();
    return hq ? q_of(hq)->msgpos : 0;
}

/** @brief USER.120. */
LONG WINAPI GetMessageTime(void)
{
    HQUEUE hq = cur_hq();
    return hq ? q_of(hq)->msgtime : 0;
}

/** @brief USER.288. */
LONG WINAPI GetMessageExtraInfo(void)
{
    HQUEUE hq = cur_hq();
    return hq ? q_of(hq)->msgextra : 0;
}

/**
 * @brief USER.334. @return high word: what waits; low word: what came since the last
 *        look
 */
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

/** @brief USER.335. */
BOOL WINAPI GetInputState(void)
{
    return input_pending != 0;
}

/** @brief USER.118: an atom of USER's own table. */
UINT WINAPI RegisterWindowMessage(LPCSTR s)
{
    return AddAtom(s);
}

/** @brief USER.5, InitApp: the task's queue. @return 0 without memory */
int WINAPI U_INITAPP(HINSTANCE hinst)
{
    HQUEUE hq = cur_hq();
    if (!hq) {
        hq = create_queue(GetCurrentTask(), 0);
        if (!hq)
            return 0;
        K_SETTASKQUEUE(0, hq);
    }
    K_SETTASKSIGNALPROC(0, (FARPROC)U_SIGNALPROC);
    /* the program's icons and cursors load through USER's DIB handlers
       (Pietrek; 9.4: TK28, TK30) */
    SetResourceHandler(hinst, RT_ICON, (RSRCHDLRPROC)U_LOADDIBICONHANDLER);
    SetResourceHandler(hinst, RT_CURSOR, (RSRCHDLRPROC)U_LOADDIBCURSORHANDLER);
    q_of(hq)->hinst = hinst;
    q_of(hq)->expwinver = K_GETEXPWINVER(K_GETEXEPTR(hinst));
    if (booted) {
        open_boot_drivers();            /* the first InitApp's (driver.c) */
        net_open();                     /* [boot] network.drv (net.c) */
        screensave_init();              /* its idle timer (misc.c) */
    }
    return 1;
}
