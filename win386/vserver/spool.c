/**
 * @file spool.c
 * @brief VSERVER.386: print jobs (ARCHITECTURE.md 12.28). A job is a file
 * NNNN.SPL in the shared printer's directory (the Windows directory). When
 * it is closed Print Manager is told, prints it and deletes the file; while
 * Print Manager does not run the jobs wait here.
 *
 * How they talk, as seen on Windows for Workgroups 3.11 (12.27): Print
 * Manager gives the API a procedure (function 3) and a buffer (function 4:
 * +2 its selector, +4 its size). For finished jobs the server writes
 * records of 66h bytes from +6 and calls the procedure in the System VM
 * with their number as its one argument; the buffer is Print Manager's
 * then, until it gives it back with function 4. Functions 7 and 8 lock and
 * unlock 64 KB of memory both see, where Print Manager keeps its queue.
 */
#include "srv.h"

void __cdecl vmm_priority_event(struct vregs *r);
void __cdecl vmm_nest(struct vregs *r);
void __cdecl vmm_sim_push(struct vregs *r);
void __cdecl vmm_sim_far_call(struct vregs *r);
void __cdecl vmm_resume_exec(struct vregs *r);
void __cdecl vmm_end_nest(struct vregs *r);
void __cdecl vmm_save_client(struct vregs *r);
void __cdecl vmm_restore_client(struct vregs *r);
vu32 __cdecl _Allocate_LDT_Selector(vu32 vm, vu32 hi, vu32 lo, vu32 count, vu32 flags);
extern vu32 p_print_event;

#define RECORD  0x66                    /* a job in Print Manager's buffer */

struct job jobs[NJOB] = { 1 };
static vu32 next = 1, cleared = 0;
static vu32 callback = 0;               /* Print Manager's procedure, selector:offset */
static vu32 bufptr = 0;                 /* its buffer when it is ours to fill, the same */
static vu32 pending = 0;                /* the event is on its way */
static vu32 queue_sel = 0;
static struct client_regs keep = { 1 };

static void clear(void)
{
    if (!cleared) {
        zero(jobs, sizeof jobs);
        cleared = 1;
    }
}

/** @brief A job begun by a client. @return 0: no room */
struct job *spool_new(struct sess *s, struct share *sh, const char *name)
{
    int i, k;
    vu32 v;
    clear();
    for (i = 0; i < NJOB; i++) {
        struct job *j = &jobs[i];
        if (j->used)
            continue;
        zero(j, sizeof *j);
        j->used = 1;
        j->id = (vu16)next;
        next = next % 9999 + 1;
        j->sh = sh;
        for (k = 3, v = j->id; k >= 0; k--, v /= 10)
            j->file[k] = (char)('0' + v % 10);
        copys(j->file + 4, ".SPL", 5);
        copys(j->name, name, 40);
        copys(j->client, s->client, 16);
        copys(j->user, s->user, 21);
        j->when = now();
        return j;
    }
    return 0;
}

/** @brief Has Print Manager told, if it is there and jobs wait. */
static void tell(void)
{
    struct vregs r;
    int i;
    clear();
    if (!callback || !bufptr || pending)
        return;
    for (i = 0; i < NJOB && jobs[i].used != 2; i++) ;
    if (i == NJOB)
        return;
    pending = 1;
    zero(&r, sizeof r);
    r.ebx = sys_vm;
    r.ecx = 3;                          /* its interrupts on, not in a critical section */
    r.esi = p_print_event;
    vmm_priority_event(&r);
}

/** @brief In the System VM: the jobs written into Print Manager's buffer,
 * its procedure called. */
void __cdecl print_event(struct vregs *r0)
{
    struct vregs r;
    vu32 lin, room, n = 0;
    int i;
    pending = 0;
    if (!callback || !bufptr)
        return;
    lin = _SelectorMapFlat(sys_vm, bufptr >> 16, 0);
    if (lin == 0xFFFFFFFF)
        return;
    lin += bufptr & 0xFFFF;
    room = r16((vu8 *)lin + 4);
    for (i = 0; i < NJOB && 6 + (n + 1) * RECORD <= room; i++) {
        struct job *j = &jobs[i];
        vu8 *p = (vu8 *)lin + 6 + n * RECORD;
        if (j->used != 2)
            continue;
        zero(p, RECORD);
        copys((char *)p, j->file, 13);
        copy(p + 0x0D, j->client, 15);
        copys((char *)p + 0x22, j->sh->name, 13);
        j->used = 0;                    /* Print Manager's from here */
        n++;
    }
    if (!n)
        return;
    bufptr = 0;
    dbg("SRV print "); dbgx(n); dbgx(callback); dbg("\r\n");
    zero(&r, sizeof r);
    r.ebx = r0->ebx;
    r.ebp = r0->ebp;
    r.edi = (vu32)&keep;
    vmm_save_client(&r);
    vmm_nest(&r);
    r.eax = n;
    vmm_sim_push(&r);
    r.ecx = callback >> 16;
    r.edx = callback & 0xFFFF;
    vmm_sim_far_call(&r);
    r.ebp = r0->ebp;
    vmm_resume_exec(&r);
    vmm_end_nest(&r);
    r.ebp = r0->ebp;
    r.esi = (vu32)&keep;
    vmm_restore_client(&r);
}

/** @brief A job's file is closed: it can be printed. An empty one is
 * dropped. */
void spool_done(struct job *j)
{
    j->f = 0;
    j->used = 2;
    tell();
}

/** @brief A job deleted, its file with it (the server's machine only). */
void spool_drop(struct job *j)
{
    if (j->f) {
        struct file *f = j->f;
        j->f = 0;
        f->job = 0;
        smb_close_file(f, 0);
    }
    j->used = 0;
}

/** @brief Print Manager's calls of the API. */
vu32 spool_api(vu32 fn, vu32 lin, struct client_regs *c)
{
    switch (fn) {
    case 0x03:
        callback = lin ? r32((vu8 *)lin) : 0;
        if (!callback)
            bufptr = 0;
        return 0;
    case 0x04:
        bufptr = (vu32)c->es << 16 | c->ebx & 0xFFFF;
        tell();
        return 0;
    case 0x07:
        if (!queue_sel) {
            vu32 b = _HeapAllocate(0x10000, HEAPZERO), dpl = c->cs & 3;
            if (!b)
                return 0;
            queue_sel = _Allocate_LDT_Selector(sys_vm, b & 0xFF000000 | b >> 16 & 0xFF | (0x92 | dpl << 5) << 8,
                                               b << 16 | 0xFFFF, 1, 0);
        }
        return queue_sel;
    }
    return 0xFFFF;                      /* 8: given back (its answer on 3.11) */
}
