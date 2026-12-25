/**
 * @file queue.c
 * @brief w16 Print Manager: the printers' queues and the printing.
 *
 * GDI's spooler hands over a job as a block of global memory (JCB below;
 * gdi/spool.c has the same, ARCHITECTURE.md 11.15 how it was seen), each of
 * its pages a block that names the page's file. A job is printed once it is
 * closed (3.1's does no sooner), a block of 2048 bytes a step, page after
 * page; then the files that are GDI's own are deleted and the blocks freed.
 * A job thrown away while its program still writes keeps its block, cut to
 * 32 bytes and marked, so that the program is told (SP_USERABORT).
 */
#include "printman.h"

#pragma pack(1)
/** @brief A job's block. */
typedef struct {
    WORD flags;                         /* JF_* */
    WORD pages;
    WORD room;
    WORD port;
    BYTE unused1[0x108];
    DWORD size;
    BYTE unused2[6];
    char title[32];
    HGLOBAL page[1];                    /* pages of them */
} JCB;
#define JF_CLOSED   0x0001
#define JF_ENDED    0x0002
#define JF_OURFILES 0x2000

/** @brief A page's block. */
typedef struct {
    int file;
    WORD room;
    WORD parts;                         /* 1 and a driver's messages in it */
    DWORD size;
    BYTE of[136];                       /* its file (the path at +8) */
    struct {
        WORD unused;
        WORD cb, at;                    /* a message: its length, its place */
    } part[1];
} SPAGE;
#pragma pack()

#define BLOCK 2048

QUEUE queues[MAXQUEUES];
int nqueues;

/** @brief Reads the printers from GDI (the queues are empty). */
void queues_load(void)
{
    static char names[MAXQUEUES * 98];
    char *p = names;
    int i, n;
    n = (int)GetSpoolJob(25, 0);
    if (n > MAXQUEUES)
        n = MAXQUEUES;
    for (i = 0; i < (int)sizeof names; i++)
        names[i] = 0;
    *(WORD *)names = sizeof names;
    GetSpoolJob(20, (LONG)(LPSTR)names);
    nqueues = 0;
    for (i = 0; i < n && *p; i++) {
        QUEUE *q = &queues[nqueues++];
        lstrcpyn(q->port, p, sizeof q->port);
        p += lstrlen(p) + 1;
        lstrcpyn(q->name, p, sizeof q->name);
        p += lstrlen(p) + 1;
        q->state = Q_IDLE;
        q->njobs = 0;
        q->jobs = NULL;
        q->started = q->asked = FALSE;
        q->in = q->out = -1;
        q->buf = NULL;
        q->message = NULL;
        q->remote[0] = 0;
        q->netlist = q->watched = q->sending = FALSE;
        q->nnet = 0;
        q->net = NULL;
    }
}

/** @brief The jobs in all queues. */
int jobs_left(void)
{
    int i, n = 0;
    for (i = 0; i < nqueues; i++)
        n += queues[i].njobs;
    return n;
}

/** @brief A job's bytes, as far as they are spooled. */
DWORD job_size(const JOB *j)
{
    JCB FAR *b = (JCB FAR *)GlobalLock(j->jcb);
    DWORD n = 0;
    if (b) {
        n = b->size;
        GlobalUnlock(j->jcb);
    }
    return n;
}

/** @brief Is the job complete? */
static BOOL closed(const JOB *j)
{
    JCB FAR *b = (JCB FAR *)GlobalLock(j->jcb);
    BOOL r = FALSE;
    if (b) {
        r = b->flags & JF_CLOSED;
        GlobalUnlock(j->jcb);
    }
    return r;
}

/**
 * @brief A new job (message 1001h).
 * @param jcb  its block
 * @param port the printer's index
 * @return 1 taken, 0 no room
 */
LONG job_new(HGLOBAL jcb, int port)
{
    JCB FAR *b;
    QUEUE *q = &queues[port];
    JOB *j, **pp;
    if (port < 0 || port >= nqueues || q->njobs >= MAXJOBS)
        return 0;
    b = (JCB FAR *)GlobalLock(jcb);
    if (!b)
        return 0;
    j = (JOB NEAR *)LocalAlloc(LPTR, sizeof(JOB));
    if (j) {
        j->jcb = jcb;
        lstrcpyn(j->title, b->title, sizeof j->title);
        now_text(j->when);
        for (pp = &q->jobs; *pp; pp = &(*pp)->next)
            ;
        *pp = j;
        q->njobs++;
        if (q->remote[0] && q->state == Q_STALLED)
            q->state = Q_IDLE;          /* (the network is tried again, as 3.1 does) */
    }
    GlobalUnlock(jcb);
    if (!j)
        return 0;
    spooler_status();
    show_queue(NULL);
    return 1;
}

/** @brief A page's file deleted (when it is GDI's), its block freed. */
static void drop_page(HGLOBAL h, BOOL file)
{
    SPAGE FAR *g = h ? (SPAGE FAR *)GlobalLock(h) : NULL;
    OFSTRUCT of;
    if (!g)
        return;
    if (file)
        OpenFile((LPCSTR)g->of + 8, &of, OF_DELETE);
    GlobalUnlock(h);
    GlobalFree(h);
}

/** @brief Ends the first job's printing: its files and port closed. */
static void stop(QUEUE *q, BOOL flush)
{
    if (q->in >= 0)
        _lclose(q->in);
    q->in = -1;
    port_close(q, flush);
    if (q->buf)
        LocalFree((HLOCAL)q->buf);
    q->buf = NULL;
    if (q->message)
        LocalFree((HLOCAL)q->message);
    q->message = NULL;
    q->started = FALSE;
}

/**
 * @brief Takes a job out of its queue and throws it away.
 * @param q the queue
 * @param j the job
 * @param files delete its pages' files whatever its block says
 */
static void remove_job(QUEUE *q, JOB *j, BOOL files)
{
    JCB FAR *b;
    JOB **pp;
    WORD i;
    if (j == q->jobs) {
        if (q->buf)
            stop(q, FALSE);
        if (q->state != Q_PAUSED)
            q->state = Q_IDLE;
    }
    for (pp = &q->jobs; *pp && *pp != j; pp = &(*pp)->next)
        ;
    if (*pp) {
        *pp = j->next;
        q->njobs--;
    }
    b = (JCB FAR *)GlobalLock(j->jcb);
    if (b) {
        BOOL done = b->flags & JF_CLOSED;
        for (i = 0; i < b->pages; i++)
            drop_page(b->page[i], files || (b->flags & JF_OURFILES));
        if (!done)
            b->flags |= JF_ENDED;
        GlobalUnlock(j->jcb);
        if (done)
            GlobalFree(j->jcb);
        else                            /* its program is still at it: told by GDI */
            GlobalReAlloc(j->jcb, 32, GMEM_MOVEABLE);
    }
    LocalFree((HLOCAL)j);
    GetSpoolJob(27, 0);                 /* (SP_DISKFREED) */
    spooler_status();
}

/** @brief The user throws a job away. */
void job_drop(QUEUE *q, JOB *j)
{
    remove_job(q, j, FALSE);
}

/** @brief A program has deleted its job (message 1002h; its block no longer
 * says that the files are GDI's). */
void job_gone(HGLOBAL jcb)
{
    int i;
    JOB *j;
    for (i = 0; i < nqueues; i++)
        for (j = queues[i].jobs; j; j = j->next)
            if (j->jcb == jcb) {
                remove_job(&queues[i], j, TRUE);
                show_queue(NULL);
                return;
            }
}

/** @brief Print Manager ends: every job away. */
void jobs_drop_all(void)
{
    int i;
    for (i = 0; i < nqueues; i++)
        while (queues[i].jobs)
            remove_job(&queues[i], queues[i].jobs, FALSE);
}

/** @brief A driver's message has been answered. */
void queue_alert_answer(QUEUE *q, BOOL go_on)
{
    if (q->message)
        LocalFree((HLOCAL)q->message);
    q->message = NULL;
    if (q->state == Q_ALERT)
        q->state = Q_PRINTING;
    q->since = GetTickCount();
    if (!go_on && q->jobs) {
        job_drop(q, q->jobs);
        show_queue(q);
    }
}

/**
 * @brief Fills the queue's block from the current page, or takes up a
 *        driver's message in it.
 * @return 1; 0 when the page is at its end; -1 when its file is shorter
 *         than the page
 */
static int fill(QUEUE *q, SPAGE FAR *g)
{
    int n = BLOCK;
    if (q->pos >= g->size)
        return 0;
    if (g->size - q->pos < (DWORD)n)
        n = (int)(g->size - q->pos);
    if (q->part < g->parts) {
        DWORD at = q->base + g->part[q->part].at;
        if (at < q->pos) {              /* (only the place's low word is kept) */
            q->base += 0x10000L;
            at += 0x10000L;
        }
        if (at == q->pos) {
            WORD cb = g->part[q->part].cb;
            q->part++;
            q->message = (char NEAR *)LocalAlloc(LPTR, cb + 1);
            if (q->message)
                _lread(q->in, q->message, cb);
            else
                _llseek(q->in, cb, 1);
            q->pos += cb;
            if (q->message)
                driver_message(q);
            return 1;
        }
        if (at - q->pos < (DWORD)n)
            n = (int)(at - q->pos);
    }
    if (_lread(q->in, (LPSTR)q->buf, n) != (UINT)n)
        return -1;
    q->pos += n;
    q->have = n;
    q->sent = 0;
    return 1;
}

/**
 * @brief The next block of a queue's first job, or a message in it.
 * @return 1; 0 when there are no more pages; -1 when a page's file is
 *         missing or cut short
 */
static int next_block(QUEUE *q, JOB *j)
{
    int r = 0;
    while (!r) {
        JCB FAR *b = (JCB FAR *)GlobalLock(j->jcb);
        HGLOBAL hpage = q->page < b->pages ? b->page[q->page] : 0;
        SPAGE FAR *g;
        GlobalUnlock(j->jcb);
        if (!hpage)
            return 0;
        g = (SPAGE FAR *)GlobalLock(hpage);
        if (!g)
            return -1;
        if (q->in < 0) {
            OFSTRUCT of;
            q->in = OpenFile((LPCSTR)g->of + 8, &of, OF_READ | OF_SHARE_DENY_NONE);
            q->pos = q->base = 0;
            q->part = 1;
        }
        r = q->in < 0 ? -1 : fill(q, g);
        GlobalUnlock(hpage);
        if (!r) {                       /* the page's end */
            _lclose(q->in);
            q->in = -1;
            q->page++;
        }
    }
    return r;
}

/**
 * @brief Is a queue's port open for another printer's queue? GDI gives every
 *        job to the first printer on a port, but the job's block can name
 *        another (seen on 3.1 so). A paused queue that has not begun does
 *        not have the port.
 */
static BOOL port_taken(const QUEUE *q)
{
    int i;
    for (i = 0; i < nqueues; i++)
        if (&queues[i] != q && queues[i].started && !lstrcmpi(queues[i].port, q->port))
            return TRUE;
    return FALSE;
}

/**
 * @brief Prints a little of a queue's first job.
 * @return TRUE when something went out (more may at once)
 */
BOOL queue_step(QUEUE *q)
{
    JOB *j = q->jobs;
    int n, bad;
    if (q->state == Q_PAUSED || q->state == Q_STALLED || q->state == Q_ALERT || q->asked)
        return FALSE;
    if (!j || !closed(j)) {
        if (q->state != Q_IDLE) {
            q->state = Q_IDLE;
            show_queue(q);
        }
        return FALSE;
    }
    if (!q->started && port_taken(q)) {
        if (q->state != Q_WAITING) {
            q->state = Q_WAITING;
            show_queue(q);
        }
        return FALSE;
    }
    if (q->state != Q_PRINTING) {
        q->state = Q_PRINTING;
        show_status();                  /* (the list once the job is read) */
        q->since = GetTickCount();
    }
    if (!q->buf) {
        q->buf = (BYTE NEAR *)LocalAlloc(LMEM_FIXED, BLOCK);
        if (!q->buf)
            return FALSE;
        q->page = 0;
        q->in = -1;
        q->have = q->sent = 0;
        j->done = 0;
    }
    if (q->sent >= q->have) {
        n = next_block(q, j);
        if (n < 0) {                    /* (told, and the job is gone, as 3.1's) */
            temp_error(q);
            if (q->jobs == j) {
                remove_job(q, j, FALSE);
                show_queue(q);
            }
            return FALSE;
        }
        if (!q->started) {
            show_queue(q);
            UpdateWindow(wnd);          /* (with nothing printed yet) */
        }
        if (n > 0 && q->sent < q->have)
            goto write;
        if (n > 0)                      /* (a driver's message) */
            return TRUE;
        if (!port_empty(q))             /* done, once the port has it all */
            return FALSE;
        stop(q, TRUE);
        remove_job(q, j, FALSE);
        show_queue(q);
        return TRUE;
    }
write:
    if (!q->started) {                  /* (opened once there is something for it) */
        n = port_open(q);
        if (n) {
            stop(q, FALSE);
            q->state = Q_STALLED;
            if (n > 0)
                port_error(q, n);
            show_queue(q);
            return FALSE;
        }
        q->started = TRUE;
    }
    n = port_write(q, q->buf + q->sent, q->have - q->sent, &bad);
    q->sent += n;
    j->done += n;
    if (bad)
        trouble(q, bad);
    return n > 0;
}
