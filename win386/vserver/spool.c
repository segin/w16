/**
 * @file spool.c
 * @brief VSERVER.386: print jobs (ARCHITECTURE.md 12.28). A job is a file
 * NNNN.SPL in the shared printer's directory (the Windows directory). When
 * it is closed Print Manager is told, prints it and deletes the file; while
 * Print Manager does not run the jobs wait here.
 *
 * How they talk, as seen on Windows for Workgroups 3.11 (12.27): Print
 * Manager gives the API a procedure (function 3) and a buffer (function 4:
 * its far pointer and size). For finished jobs, and for what clients want
 * done with others, the server writes records of 66h bytes there and calls
 * the procedure in the System VM with their number as its one argument; the
 * buffer is Print Manager's then, until it gives it back with function 4.
 * Functions 7 and 8 lock and unlock a shared printer's 64 KB of memory both
 * see, where Print Manager keeps its queue: clients are told from there.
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
vu32 __cdecl _Free_LDT_Selector(vu32 vm, vu32 sel, vu32 flags);
extern vu32 p_print_event;

/* A record: +0 what (1 a new job, 2 hold, 3 go on, 4 delete, 5
 * move), +2 the job (Print Manager's number; of a new one the server's), +4 where
 * to move it (0 first); of a new one +6 its file, +13h
 * its user, +28h the share, +35h a comment */
#define RECORD  0x66
#define NOPS    16

/* what clients want done with Print Manager's jobs */
static struct { vu16 job, op, arg; } ops[NOPS] = { 1 };
static vu32 nops = 0;

/** @brief A shared printer's queue memory. */
static struct queue {
    vu32 lin, sel;
    struct share *sh;
} queues[8] = { 1 };

struct job jobs[NJOB] = { 1 };
static vu32 next = 1, cleared = 0;
static vu32 callback = 0;               /* Print Manager's procedure, selector:offset */
static vu32 bufptr = 0, bufsize = 0;    /* its buffer when it is ours to fill, the same */
static vu32 pending = 0;                /* the event is on its way */
static struct client_regs keep = { 1 };

static void clear(void)
{
    if (!cleared) {
        zero(jobs, sizeof jobs);
        zero(queues, sizeof queues);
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
        copys(j->name, name, 49);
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
    if (i == NJOB && !nops)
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
    room = bufsize;
    for (i = 0; i < NJOB && (n + 1) * RECORD <= room; i++) {
        struct job *j = &jobs[i];
        vu8 *p = (vu8 *)lin + n * RECORD;
        if (j->used != 2)
            continue;
        zero(p, RECORD);
        w16(p, 1);
        w16(p + 2, j->id);
        copys((char *)p + 6, j->file, 13);
        copys((char *)p + 0x13, j->user[0] ? j->user : j->client, 21);
        copys((char *)p + 0x28, j->sh->name, 13);
        copys((char *)p + 0x35, j->name, 49);
        j->used = 0;                    /* Print Manager's from here */
        n++;
    }
    for (; nops && (n + 1) * RECORD <= room; n++) {
        vu8 *p = (vu8 *)lin + n * RECORD;
        zero(p, RECORD);
        w16(p, ops[0].op);
        w16(p + 2, ops[0].job);
        w16(p + 4, ops[0].arg);
        copy(ops, ops + 1, --nops * sizeof ops[0]);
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
    {
        static struct dosregs d = { 1 };
        char *p = (char *)xlin + 0x20;
        copys(p, j->sh->path, 116);
        if (p[len(p) - 1] != '\\')
            copys(p + len(p), "\\", 2);
        copys(p + len(p), j->file, 13);
        zero(&d, sizeof d);
        d.ax = 0x4100;
        d.ds = xseg;
        d.dx = xoff + 0x20;
        dos(&d);
    }
    j->used = 0;
}

/** @brief Something for Print Manager to do with one of its jobs. */
vu32 spool_op(vu32 job, vu32 op, vu32 arg)
{
    if (!callback)
        return 0x867;                   /* no such job */
    if (nops == NOPS)
        return 0x92D;
    ops[nops].job = (vu16)job;
    ops[nops].arg = (vu16)arg;
    ops[nops++].op = (vu16)op;
    tell();
    return 0;
}

/** @brief A shared printer's queue as Print Manager has it, or 0. */
vu8 *spool_queue(const struct share *sh)
{
    int i;
    clear();
    for (i = 0; i < 8; i++)
        if (queues[i].sh == sh && queues[i].lin && callback)
            return (vu8 *)queues[i].lin;
    return 0;
}

/** @brief Print Manager's calls of the API. */
vu32 spool_api(vu32 fn, vu32 lin, struct client_regs *c)
{
    static char name[13] = { 1 };
    struct share *sh;
    vu8 *b = (vu8 *)lin;
    int i, k = -1;
    clear();
    switch (fn) {
    case 0x03:
        callback = b ? r32(b) : 0;
        return 0;
    case 0x04:
        if (!r32(b))
            bufptr = 0;
        else if (!bufptr) {
            bufptr = r32(b);
            bufsize = r16(b + 4);
            tell();
        }
        return 0;
    case 0x07:                          /* a printer's queue memory: AX a selector for it */
        copys(name, (char *)b, 13);
        if (!(sh = share_find(name)))
            return 0;
        for (i = 0; i < 8; i++) {
            if (queues[i].sh == sh)
                break;
            if (k < 0 && (!queues[i].sh || queues[i].sh->used != 1))
                k = i;
        }
        if (i == 8) {
            if ((i = k) < 0)
                return 0;
            queues[i].sh = sh;
        }
        if (!queues[i].lin && !(queues[i].lin = _HeapAllocate(0x10000, HEAPZERO)))
            return 0;
        if (!queues[i].sel) {
            vu32 a = queues[i].lin, dpl = c->cs & 3;
            queues[i].sel = _Allocate_LDT_Selector(sys_vm, a & 0xFF000000 | a >> 16 & 0xFF
                                                   | (0x92 | dpl << 5) << 8, a << 16 | 0xFFFF, 1, 0);
        }
        return queues[i].sel;
    case 0x08:                          /* given back: its selector at +2 */
        for (i = 0; i < 8; i++)
            if (queues[i].sel && queues[i].sel == r16(b + 2)) {
                _Free_LDT_Selector(sys_vm, queues[i].sel, 0);
                queues[i].sel = 0;
            }
        return 0;
    }
    return 0;
}
