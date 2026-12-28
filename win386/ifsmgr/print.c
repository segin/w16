/**
 * @file print.c
 * @brief IFSMGR.386: INT 17h for a network printer (ARCHITECTURE.md 12.52):
 * characters are gathered into a print job, which ends with the program that
 * began it, with the connection, or after [IfsMgr] PRINTBUFTIME seconds
 * without another. (LPT1 opened as a file does not come here: file.c.)
 */
#include "ifs.h"

static struct job {
    struct file *f;                     /* 0: none */
    vu32 vm, psp, last, n;
    vu8 busy;
    vu8 entry[0x40];                    /* what file.c wants for its place in the file */
    vu8 d[512];
} jobs[NLPT] = { 0 };

/** @brief What was gathered goes out. @return DOS's error */
static vu32 flush(struct job *j)
{
    struct call *k;
    vu32 n = j->n, e;
    if (!n || !j->f)
        return 0;
    if (!(k = call_new()))
        return E_NOMEM;
    k->vm = j->vm;
    k->r.pid = j->psp | CB_VMID(j->vm) << 16;
    k->r.vm = j->vm;
    j->n = 0;
    e = file_rw(k, j->f, j->entry, 1, j->d, &n);
    call_free(k);
    return e;
}

void print_end(vu32 lpt)
{
    struct job *j = &jobs[lpt];
    if (!j->f || j->busy)
        return;
    j->busy = 1;
    flush(j);
    if (j->f)
        file_close(j->f, 0, 1);
    j->f = 0;
    j->busy = 0;
}
void print_poll(void)
{
    vu32 i, t = ticks();
    for (i = 0; i < NLPT; i++)
        if (jobs[i].f && t - jobs[i].last > printtime * 1000)
            print_end(i);
}
void print_process_end(vu32 vm)
{
    vu32 i, psp = sda_psp(vm);
    for (i = 0; i < NLPT; i++)
        if (jobs[i].f && jobs[i].vm == vm && jobs[i].psp == psp)
            print_end(i);
}

static int begin(struct job *j, vu32 lpt, vu32 vm)
{
    struct call *k = call_new();
    vu32 did, e;
    if (!k)
        return 0;
    k->vm = vm;
    fill_request(k);
    k->a.kind = N_PRINTER;
    k->a.drive = (vu8)lpt;
    k->a.wild = k->a.isdir = 0;
    copy(k->a.text, "\\DEV\\LPT1", 10);
    k->a.text[8] = (char)('1' + lpt);
    e = file_open(k, &k->a, 0x21, 0x12, 0, 0, &j->f, &did);
    call_free(k);
    if (e) {
        j->f = 0;
        return 0;
    }
    j->vm = vm;
    j->psp = sda_psp(vm);
    zero(j->entry, sizeof j->entry);
    copy(j->d, setup[lpt] + 1, setup[lpt][0]);
    j->n = setup[lpt][0];
    return 1;
}

/** @brief The V86 chain's hook: AH 0 a character in AL, 1 begin, 2 the state;
 * DX the printer. */
void __cdecl print_int17(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 ah = c->eax >> 8 & 0xFF, lpt = c->edx & 0xFFFF;
    struct job *j;
    r->eflags |= VF_CF;
    if (lpt >= NLPT || ah > 2 || !printers[lpt].vol)
        return;
    r->eflags &= ~VF_CF;
    if (ah) {
        ((vu8 *)&c->eax)[1] = 0x90;     /* ready, selected */
        return;
    }
    j = &jobs[lpt];
    ((vu8 *)&c->eax)[1] = 0x10;
    if (j->busy) {                      /* (a character from within an interrupt, meanwhile) */
        ((vu8 *)&c->eax)[1] = 0x01;     /* time-out */
        return;
    }
    j->busy = 1;
    if (!j->f && !begin(j, lpt, r->ebx))
        ((vu8 *)&c->eax)[1] = 0x08;     /* an error */
    else {
        j->d[j->n++] = (vu8)c->eax;
        j->last = ticks();
        if (j->n == sizeof j->d && flush(j))
            ((vu8 *)&c->eax)[1] = 0x08;
    }
    j->busy = 0;
}
