/*
 * task.c - tasks: the task database (TDB), starting and ending tasks,
 * the non-preemptive scheduler (Yield, WaitEvent, PostEvent, ...),
 * InitTask, and the task APIs.
 *
 * Layout and behaviour observed black-box on Windows 3.1 with
 * tests/apps/tk15.c (Standard and 386 Enhanced mode agree; ARCHITECTURE.md
 * 9.2 lists the findings). The layout is the one published in Pietrek,
 * "Windows Internals" (1993), Table 3-2, and his chapter 6 describes the
 * scheduler (facts only; each one used here was checked by the probe
 * unless marked UNVERIFIED).
 *
 * TDB (a 200h-byte block in DOS memory; hTask is its selector, which is
 * also its global handle):
 *   00h next task      02h SS:SP when switched out   06h events
 *   08h priority       0Ch the TDB itself            14h FPU control word
 *   1Ah expected Windows version                     1Ch hInstance
 *   1Eh hModule        20h message queue             22h parent task
 *   60h PDB selector   62h DTA (far)                 66h drive + 80h
 *   67h directory ("\DIR", 41h bytes)                AAh DirectedYield task
 *   ACh implicit DLLs still to initialise (w16: a block of hModules)
 *   B0h code alias of the TDB   B2h - F1h MakeProcInstance thunks
 *   (procinst.c)       F2h module name (8 bytes)     FAh 'TD'
 *   100h the PDB (DOS PSP), which has a selector of its own
 *
 * Scheduling (observed traces agree with Pietrek's description): the task
 * list is ordered by priority; a task that is switched to moves behind the
 * other tasks of its priority, and a new task goes in front of them. The
 * scheduler runs the first task in the list with an event (DirectedYield's
 * task first, if it has one). Yield adds an event to the caller while it
 * looks (OldYield), WaitEvent takes one away and waits while there is
 * none. A task's directory, PSP and FPU control word are switched with it.
 */
#include "kernel.h"

void sig_default_set(u16 t);

/* InitTask's stack limit lies this far above the lowest address of the
   stack (observed on Windows 3.1: SP - limit = stack size - 96h). */
#define STACK_SLOP      0x0096

#define TDB_SIZE        0x200
#define TDB_NEXT        0x00
#define TDB_SSSP        0x02
#define TDB_EVENTS      0x06
#define TDB_PRIO        0x08
#define TDB_SELF        0x0C
#define TDB_FPCW        0x14
#define TDB_VERSION     0x1A
#define TDB_HINST       0x1C
#define TDB_HMOD        0x1E
#define TDB_QUEUE       0x20
#define TDB_PARENT      0x22
#define TDB_PDB         0x60
#define TDB_DTA         0x62
#define TDB_DRIVE       0x66
#define TDB_DIR         0x67
#define TDB_DIRLEN      0x41
#define TDB_YIELDTO     0xAA
#define TDB_LIBINIT     0xAC
#define TDB_ALIAS       0xB0
#define TDB_NAME        0xF2
#define TDB_SIG         0xFA
#define TDB_PSP         0x100
#define TDB_MAGIC       0x4454          /* "TD" */

#define TW(t, o)        (*(u16 FAR *)MK_FP((t), (o)))
#define TB(t, o)        (*(u8 FAR *)MK_FP((t), (o)))

u16 psp_sel;                    /* KERNEL's own PSP (the top PDB) */
u16 cur_task;                   /* the running task, 0 while booting */
u16 cur_pdb;                    /* its PDB */
u16 dos_owner_task;             /* task whose PSP/DTA/CWD is currently in DOS */
u8  dos_nosync;                 /* non-zero while syncing or under kernel_psp */
static u8 kpsp_depth;           /* nesting count for kernel_psp(1) */
static u16 task_head;
static u16 num_tasks;
static u16 in_sched;
static u16 boot_sssp[2];        /* KERNEL's stack while tasks run */
static u16 last_exit;           /* exit code of the last task */

/* What KERNEL keeps about a task besides its TDB (a block of its own). */
typedef struct taskx {
    struct taskx FAR *next;
    u16 self;                   /* selector of this block */
    u16 htask;
    module FAR *m;
    u16 dg_sel, dg_hnd;         /* its DGROUP */
    u16 stack_size, heap_size, sp;
    u16 hprev;
    u16 handles;                /* SetHandleCount's count (0: 20) */
    u8 box_up;                  /* fault.c: its Application Error box is up */
    u8 inited;                  /* its InitTask has run */
} taskx;

static taskx FAR *tx_first;

static taskx FAR *tx_of(u16 t)
{
    taskx FAR *x;
    for (x = tx_first; x; x = x->next)
        if (x->htask == t)
            return x;
    return NULL;
}

/* fault.c: task t's Application Error box: set > 0 marks it up, < 0
   down, 0 asks; returns whether it was up (no task record: as if up) */
int task_box_busy(u16 t, int set)
{
    taskx FAR *x = tx_of(t);
    int was;
    if (!x)
        return 1;
    was = x->box_up;
    if (set > 0)
        x->box_up = 1;
    else if (set < 0)
        x->box_up = 0;
    return was;
}

/* file.c (SetHandleCount): the current task's handle count, and setting
   it (n: 0 reads it). Outside a task (booting) one count for KERNEL. */
u16 task_handles(u16 n)
{
    static u16 boot_handles = 20;
    taskx FAR *x = cur_task ? tx_of(cur_task) : NULL;
    u16 FAR *p = x ? &x->handles : &boot_handles;
    if (!*p)
        *p = 20;
    if (n)
        *p = n;
    return *p;
}

static u16 bios;                        /* 0040h's selector */

u16 get_winflags(void)
{
    /* the processor and the coprocessor, asked once (DPMI 0400h and the
       BIOS equipment word do not change: KERNEL audit 2026-12-09 P5) */
    static u16 hw;
    u16 f;
    if (!hw) {
        u16 cpu = dpmi_cpu_type();
        hw = WF_PMODE | WF_STANDARD;
        if (cpu >= 4)
            hw |= WF_CPU486;
        else if (cpu == 3)
            hw |= WF_CPU386;
        else
            hw |= WF_CPU286;
        /* BIOS equipment word (0040:0010), bit 1: math coprocessor present
           (the selector asked for once; DPMI's refusal, 0, is not used:
           the second KERNEL audit, medium 14) */
        if (!bios)
            bios = dpmi_seg_to_desc(0x0040);
        if (bios && (*(u16 FAR *)MK_FP(bios, 0x0010) & 2))
            hw |= WF_80x87;
    }
    f = hw;
#ifdef KRNL386
    /* 386 Enhanced mode (TK57: 0C29h there, 0419h in Standard mode;
       WF_PAGING with a paging file: k386c.c) */
    if (k386_enhanced)
        f = (f & ~WF_STANDARD) | WF_ENHANCED | (k386_paging ? WF_PAGING : 0);
#endif
    return f;
}

module FAR *task_module(void)
{
    taskx FAR *x = cur_task ? tx_of(cur_task) : NULL;
    return x ? x->m : NULL;
}

u16 task_pdb(void)
{
    return cur_task ? cur_pdb : 0;
}

/* The module whose instance (DGROUP) sel is, through the tasks: for
   instances after the first, which the module's own table does not
   list. */
module FAR *task_module_of_sel(u16 sel)
{
    taskx FAR *x;
    for (x = tx_first; x; x = x->next)
        if ((x->dg_sel | 3) == (sel | 3))
            return x->m;
    return NULL;
}

/* Another instance's DGROUP of m than `not`, or 0. */
u16 task_other_dgroup(module FAR *m, u16 not_hnd, u16 *sel)
{
    taskx FAR *x;
    for (x = tx_first; x; x = x->next)
        if (x->m == m && x->dg_hnd != not_hnd) {
            *sel = x->dg_sel;
            return x->dg_hnd;
        }
    return 0;
}

/* The instance a new instance of m gets as hPrevInstance. UNVERIFIED with
   more than two instances (observed: the second gets the first). */
u16 task_prev_instance(module FAR *m)
{
    taskx FAR *x;
    for (x = tx_first; x; x = x->next)
        if (x->m == m)
            return x->dg_hnd;
    return 0;
}

static int is_task(u16 t)
{
    u16 x;
    for (x = task_head; x; x = TW(x, TDB_NEXT))
        if ((x | 3) == (t | 3))
            return 1;
    return 0;
}

static u16 boot_tdb;            /* the boot task (task_boot_tdb) */

static u16 task_of(u16 t)
{
    u16 x;
    if (!t)
        return 0;
    if (boot_tdb && (t | 3) == (boot_tdb | 3))
        return boot_tdb;
    for (x = task_head; x; x = TW(x, TDB_NEXT))
        if ((x | 3) == (t | 3))
            return x;
    return 0;
}

/* GetExePtr's ES (kentry.asm GETEXEPTRX): the task an hInstance, a task
   handle or a block a task owns belongs to, as Windows 3.1's KRNL386
   leaves it in ES (TK43: GetExePtr of a program's hInstance or of a block
   it allocated gives ES its TDB; Win32s's WIN32S16.DLL reads the module
   name at TDB F2h from there); 0 if none */
u16 __cdecl task_of_handle(u16 h)
{
    u16 x, owner;
    if (!h)
        return 0;
    if ((x = task_of(h)) != 0)
        return x;
    for (x = task_head; x; x = TW(x, TDB_NEXT))
        if ((TW(x, TDB_HINST) | 1) == (h | 1))
            return x;
    owner = FarGetOwner(h);
    if (owner)
        for (x = task_head; x; x = TW(x, TDB_NEXT))
            if ((TW(x, TDB_PDB) | 3) == (owner | 3))
                return x;
    return 0;
}

/* the hModule of task t (GetExePtr of a block a task owns) */
u16 task_hmodule(u16 t)
{
    return t ? TW(t, TDB_HMOD) : 0;
}

/* ---- DOS: real-mode calls through DPMI 0300h ---- */

/* (each call's own record, on its stack: one shared record would be
   overwritten by a call made while another is in DOS; KERNEL audit,
   medium 26) */
typedef struct rmcall {
    u32 edi, esi, ebp, res, ebx, edx, ecx, eax;
    u16 flags, es, ds, fs, gs, ip, cs, sp, ss;
} rmcall;

static u16 rm_int(u8 n, u16 ax, u16 bx, u16 dx, u16 si)
{
    regs16 r;
    rmcall rmc;
    kmemset(&rmc, 0, sizeof rmc);
    rmc.eax = ax;
    rmc.ebx = bx;
    rmc.edx = dx;
    rmc.esi = si;
    r.ax = 0x0300;
    r.bx = n;
    r.cx = 0;
    r.di = FP_OFF((void FAR *)&rmc);
    r.es = FP_SEG((void FAR *)&rmc);
    r.ds = 0;
    dpmi31(&r);
    return (u16)rmc.eax;
}

/* INT n in real mode with AX and ES (DOS 49h: free the block at ES) */
static void rm_int_es(u8 n, u16 ax, u16 es)
{
    regs16 r;
    rmcall rmc;
    kmemset(&rmc, 0, sizeof rmc);
    rmc.eax = ax;
    rmc.es = es;
    r.ax = 0x0300;
    r.bx = n;
    r.cx = 0;
    r.di = FP_OFF((void FAR *)&rmc);
    r.es = FP_SEG((void FAR *)&rmc);
    r.ds = 0;
    dpmi31(&r);
}

static u16 seg_of(u16 sel)
{
    return (u16)(dpmi_get_base(sel) >> 4);
}

/* DOS's current PSP (a segment; INT 21h 51h in real mode) and the
   running task's PDB as a segment: for [w16] int21log (fault.c) */
void dos_psp_note(u16 *real, u16 *task)
{
    regs16 r;
    rmcall rmc;
    kmemset(&rmc, 0, sizeof rmc);
    rmc.eax = 0x5100;
    r.ax = 0x0300;
    r.bx = 0x21;
    r.cx = 0;
    r.di = FP_OFF((void FAR *)&rmc);
    r.es = FP_SEG((void FAR *)&rmc);
    r.ds = 0;
    dpmi31(&r);
    *real = (u16)rmc.ebx;
    *task = cur_task ? seg_of(TW(cur_task, TDB_PDB)) : 0;
}

/* DOS's current PSP back to seg (int21log's own file writes switch it:
   during a task switch's sync it must stay as the call left it) */
void dos_psp_restore(u16 seg)
{
    rm_int(0x21, 0x5000, seg, 0, 0);
}

/* Make pdb DOS's current PSP (the PDBs are in DOS memory). Windows
   switches it lazily (Pietrek); w16 does it with every task switch. */
static void set_psp(u16 pdb)
{
    rm_int(0x21, 0x5000, seg_of(pdb), 0, 0);
}

/* The task's DTA (TDB 62h) becomes the DOS extender's: DOSX keeps one
   protected-mode DTA, set by INT 21h AH=1Ah, and copies FindFirst's
   results there. w16's INT 21h hook records each task's (kentry.asm);
   the switch sets it back. (Without this File Manager listed another
   task's buffer as its directory.) */
static u16 seg_writable(u16 sel);       /* VERW, and present */
#pragma aux seg_writable = ".286p" "xor ax, ax" "verw dx" "jnz l1" "lar ax, dx" \
    "and ax, 8000h" "l1:" parm [dx] value [ax] modify exact [ax];

static void set_dta(u16 t)
{
    regs16 r;
    u16 off = TW(t, TDB_DTA), sel = TW(t, TDB_DTA + 2);
    if (!sel)
        return;
    /* a DTA in a block the task has freed since (or discarded): DS
       loaded with it faulted in KERNEL. The PDB's, as at the start */
    if (!seg_writable(sel)) {
        off = TW(t, TDB_DTA) = 0x80;
        sel = TW(t, TDB_DTA + 2) = TW(t, TDB_PDB);
    }
    r.ax = 0x1A00;
    r.dx = off;
    r.ds = sel;
    r.es = 0;
    r.bx = r.cx = r.si = r.di = 0;
    dos21(&r);
}

static u16 dos(u16 ax, u16 dx, u16 ds)
{
    regs16 r;
    r.ax = ax;
    r.dx = dx;
    r.ds = ds;
    r.es = 0;
    r.bx = r.cx = r.si = r.di = 0;
    if (dos21(&r))
        return 0xFFFF;
    return r.ax;
}

/* The current drive and directory into the TDB (66h, 67h), as observed:
   80h + drive (82h for C:) and "\WINDOWS". */
static void save_dir(u16 t)
{
    regs16 r;
    r.ax = 0x1900;                      /* (no carry to look at) */
    r.ds = r.es = 0;
    dos21(&r);
    TB(t, TDB_DRIVE) = (u8)(0x80 | (r.ax & 0xFF));
    TB(t, TDB_DIR) = '\\';
    r.ax = 0x4700;
    r.dx = 0;
    r.si = TDB_DIR + 1;
    r.ds = t;
    r.es = 0;
    r.bx = r.cx = r.di = 0;
    if (dos21(&r))
        TB(t, TDB_DIR + 1) = 0;
}

static void restore_dir(u16 t, u16 from)
{
    u16 i;
    if (from && TB(from, TDB_DRIVE) == TB(t, TDB_DRIVE)) {
        for (i = 0; i < TDB_DIRLEN && TB(from, TDB_DIR + i) == TB(t, TDB_DIR + i); i++)
            if (!TB(t, TDB_DIR + i))
                return;                 /* the same: nothing to do */
    }
    if (!TB(t, TDB_DRIVE))
        return;
    dos(0x0E00, TB(t, TDB_DRIVE) & 0x7F, 0);
    dos(0x3B00, TDB_DIR, t);
}

/* Lazy DOS context switch (called from kentry.asm's INT 21h hook when
   cur_task != dos_owner_task): save the previous DOS owner's drive/dir,
   then load cur_task's PSP, DTA, and drive/dir. */
void __cdecl sync_dos_context(void)
{
    u16 prev = dos_owner_task;
    u16 t = cur_task;
    if (!t || t == prev || dos_nosync)
        return;
    dos_nosync++;
    if (prev)
        save_dir(prev);
    set_psp(TW(t, TDB_PDB));
    set_dta(t);
    restore_dir(t, prev);
    dos_owner_task = t;
    dos_nosync--;
}

/* ---- FPU control word ---- */

static void fpu_save(u16 FAR *w);
#pragma aux fpu_save = ".8087" "fnstcw es:[bx]" "fwait" parm [es bx];
static void fpu_load(u16 FAR *w);
#pragma aux fpu_load = ".8087" "fnclex" "fldcw es:[bx]" parm [es bx];

/* ---- the task list ---- */

static void list_unlink(u16 t)
{
    u16 x;
    if (task_head == t) {
        task_head = TW(t, TDB_NEXT);
        thhook_sync();
        return;
    }
    for (x = task_head; x; x = TW(x, TDB_NEXT))
        if (TW(x, TDB_NEXT) == t) {
            TW(x, TDB_NEXT) = TW(t, TDB_NEXT);
            break;
        }
    thhook_sync();
}

/* In front of the first task whose priority is not below t's. */
static void list_insert(u16 t)
{
    signed char p = (signed char)TB(t, TDB_PRIO);
    u16 x, prev = 0;
    for (x = task_head; x && (signed char)TB(x, TDB_PRIO) < p; x = TW(x, TDB_NEXT))
        prev = x;
    TW(t, TDB_NEXT) = x;
    if (prev)
        TW(prev, TDB_NEXT) = t;
    else
        task_head = t;
    thhook_sync();
}

/* Behind the other tasks of its priority. */
static void list_requeue(u16 t)
{
    /* (not past 7Fh, where the signed priority wrapped and the task
       went to the front: audit, L16) */
    int up = (signed char)TB(t, TDB_PRIO) < 0x7F;
    if (up)
        TB(t, TDB_PRIO)++;
    list_unlink(t);
    list_insert(t);
    if (up)
        TB(t, TDB_PRIO)--;
}

/* ---- the scheduler ---- */

static void sti(void);
#pragma aux sti = "sti" modify exact [];

/* The idle loop runs with interrupts enabled: USER's GetMessage calls
   WaitEvent with them disabled (observed: with them left so, USER's
   timer procedure, called from IRQ 0 through SYSTEM.DRV, ran 12 times in
   15 seconds instead of every 100 ms, and no WM_TIMER arrived). */
/* Nothing to run: the idle calls, each pass. Windows 3.1 (VX17,
   tests/kidlerun.sh, ARCHITECTURE.md 12.15; KRNL386 and KRNL286, 386
   Enhanced and Standard mode alike): an INT 28h (DOS idle) and then an
   INT 2Fh AX=1689h (the kernel idle call, Pietrek ch. 6; BX=0 while no
   mouse button is down), both made in protected mode, where a program's
   handlers see them; none through DPMI 0300h. What becomes of them is
   the DOS extender's: WIN386 reflects every INT 28h to V86 mode and takes
   1689h itself (with another VM to run, the System VM gives up its time
   slice until its next interrupt; otherwise the VMM's idle callbacks
   run), Microsoft's DOSX sends one INT 28h in ten to real mode and no
   1689h (MS5, tests/dos/ms5.asm). Before, w16 made INT 28h through 0300h
   and no 1689h: under WIN386 a waiting Windows kept its time slices
   while a DOS box was busy. (w16 once made 1689h through 0300h as well,
   in real mode: under Microsoft's DOSX the mouse then stopped for good
   after the first motion in up to half the boots with motion from the
   start; boot-test input, bootnolock.txt; drivers/mouse/README.md.) The
   idle loop runs with interrupts enabled: USER's GetMessage calls
   WaitEvent with them disabled (observed: with them left so, USER's
   timer procedure, called from IRQ 0 through SYSTEM.DRV, ran 12 times in
   15 seconds instead of every 100 ms, and no WM_TIMER arrived). */
u16 idle_1689;          /* [w16] idle1689=1 (a test option): 1689h through
                           real mode too on every pass, as a stress
                           accelerator (tests/mousestress.sh -a) */

static void int28(void);
#pragma aux int28 = "push ds" "push es" "int 28h" "pop es" "pop ds" \
    modify [ax bx cx dx si di];
static void int2f_1689(u16 bx);
#pragma aux int2f_1689 = "push ds" "push es" "mov ax, 1689h" "int 2Fh" \
    "pop es" "pop ds" parm [bx] modify [ax bx cx dx si di];

/* USER's IsUserIdle (USER.333; US1 saw Windows 3.1's KERNEL call it
   while no task ran; Pietrek ch. 6: its result decides 1689h's BX, 0
   when USER is idle); 1 (idle) while there is no USER */
typedef u16 (__far __pascal *useridle_fn)(void);
static useridle_fn user_idle;

static u16 is_user_idle(void)
{
    if (!user_idle) {
        module FAR *u = module_find("USER");
        u16 sel, off;
        int is_const;
        if (!u || !module_entry(u, 333, &sel, &off, &is_const) || is_const)
            return 1;
        user_idle = (useridle_fn)(((u32)sel << 16) | off);
    }
    return user_idle();
}

static void idle(void)
{
    u16 bx;
    sti();
#ifdef KRNL386
    k386_sane = 1;              /* KERNEL runs: Reboot's sanity byte */
#endif
    wd_progress();                      /* [w16] hangwatch (winboot.c) */
    bx = is_user_idle() ? 0 : 1;
    int28();                            /* DOS idle */
    int2f_1689(bx);                     /* kernel idle */
    if (idle_1689)
        rm_int(0x2F, 0x1689, 1, 0, 0);
}

/* [w16] schedlog=1 (winboot.c): every switch is printed, with what
   asked for it (a debugging aid) */
u16 sched_log;
static const char *sched_why = "";

static void log_name(u16 t)
{
    char n[9];
    u16 i;
    if (!t) {
        kdbg("-");
        return;
    }
    for (i = 0; i < 8 && TB(t, TDB_NAME + i); i++)
        n[i] = TB(t, TDB_NAME + i);
    n[i] = 0;
    kdbg(n);
}

/* A task's vectors for INT 0, 2, 4, 6, 7, 3Eh and 75h (Pietrek: TDB
   32h-4Dh). Observed (tests/apps/tk16.c "vec", 3.1): a task's INT 21h
   25h for INT 0 shows in its TDB at once; a task started afterwards has
   the vector as it was at the start, and its TDB says so; the first
   task keeps its own. w16 had one vector for all tasks (KERNEL audit
   #14). The TDB holds the task's vectors (kentry.asm writes the running
   task's at 25h, and int_vec_cur, the vectors installed); a switch
   installs the new task's that differ (DPMI 0205h). */
static const u8 int_vec_no[7] = { 0x00, 0x02, 0x04, 0x06, 0x07, 0x3E, 0x75 };
static u32 int_vec_default[7];
u32 int_vec_cur[7];                     /* kentry.asm writes it too */
static u16 int_vec_have;

static void int_vec_init(void)
{
    regs16 r;
    u16 i;
    if (int_vec_have)
        return;
    for (i = 0; i < 7; i++) {
        r.ax = 0x0204;
        r.bx = int_vec_no[i];
        r.ds = r.es = 0;
        dpmi31(&r);
        int_vec_default[i] = int_vec_cur[i] = ((u32)r.cx << 16) | r.dx;
    }
    int_vec_have = 1;
}

static void int_vec_tdb(u16 t)
{
    u16 i;
    int_vec_init();
    for (i = 0; i < 7; i++)
        *(u32 FAR *)MK_FP(t, 0x32 + 4 * i) = int_vec_default[i];
}

static void int_vec_switch(u16 t)
{
    regs16 r;
    u16 i;
    u32 v;
    if (!int_vec_have)
        return;
    for (i = 0; i < 7; i++) {
        v = *(u32 FAR *)MK_FP(t, 0x32 + 4 * i);
        if (v == int_vec_cur[i] || !v)
            continue;
        r.ax = 0x0205;
        r.bx = int_vec_no[i];
        r.cx = (u16)(v >> 16);
        r.dx = (u16)v;
        r.ds = r.es = 0;
        if (!dpmi31(&r))                /* (only what DPMI took: audit, */
            int_vec_cur[i] = v;         /* L21) */
    }
}

/* LSL's limit, 0 when the selector has none (LSL leaves AX alone then:
   the second KERNEL audit, medium 12) */
static u16 lar16(u16 sel);
#pragma aux lar16 = ".286p" "xor ax, ax" "lar ax, dx" parm [dx] value [ax];
static u16 seg_limit(u16 sel);
#pragma aux seg_limit = ".286p" "xor ax, ax" "lsl ax, dx" parm [dx] value [ax];

/* fault.c: the running task's own INT 0 handler (INT 21h AH=25h: a C
   runtime's), 0 while its vector is still the one tasks start with */
u32 task_int0(void)
{
    u32 v;
    if (!cur_task || !int_vec_have)
        return 0;
    v = *(u32 FAR *)MK_FP(cur_task, 0x32);
    return v != int_vec_default[0] ? v : 0;
}

/* fault.c: a stack for task t's Application Error box when the faulting
   one is not to be trusted: its own stack's top (its DGROUP, the
   instance data's pStackBot at 0Eh, else the SP it started with) */
u16 task_box_stack(u16 t, u16 *ss, u16 *sp)
{
    taskx FAR *x = tx_of(t);
    u16 top;
    if (!x || !x->dg_sel || seg_limit(x->dg_sel) < 0x10)
        return 0;
    top = *(u16 FAR *)MK_FP(x->dg_sel, 0x0E);
    if (top < 0x400 || top - 1 > seg_limit(x->dg_sel))
        top = x->sp;
    if (top < 0x400)
        return 0;
    *ss = x->dg_sel;
    *sp = (top - 2) & ~1u;
    return 1;
}

extern void __far task_lost(void);      /* kentry.asm */
#pragma aux task_lost "_*"

/**
 * @brief A task to switch to whose stack's selector is no longer one (a
 * Win32 program's stack is its Win32s session's: it ended first). Loading
 * SS faulted in KERNEL, which ended Windows; now the task ends alone, on
 * the stack it started with.
 * @param t the task
 * @return 0: it has no stack left at all and cannot run
 */
static int stack_check(u16 t)
{
    u16 ss, sp, i;
    u16 FAR *f;
    if (seg_writable(TW(t, TDB_SSSP + 2)))
        return 1;
    kdbg("w16: a task's stack is gone: ");
    log_name(t);
    kdbg("\r\n");
    if (!task_box_stack(t, &ss, &sp))
        return 0;
    sp -= 22;                           /* what task_switch pops */
    f = (u16 FAR *)MK_FP(ss, sp);
    for (i = 0; i < 9; i++)
        f[i] = 0;
    f[9] = FP_OFF((void FAR *)task_lost);
    f[10] = FP_SEG((void FAR *)task_lost);
    TW(t, TDB_SSSP) = sp;
    TW(t, TDB_SSSP + 2) = ss;
    return 1;
}

static void switch_to(u16 t)
{
    u16 from = cur_task;
    static u16 have87 = 0xFFFF;

    if (!stack_check(t)) {
        TW(t, TDB_EVENTS) = 0;
        in_sched = 0;
        return;
    }

    heap_check("task switch", 0);
    wd_progress();                      /* [w16] hangwatch (winboot.c) */

    if (sched_log) {
        kdbg("w16 sw ");
        log_name(from);
        kdbg(" -> ");
        log_name(t);
        kdbg(" (");
        kdbg(sched_why);
        kdbg(")\r\n");
    }

    if (have87 == 0xFFFF)
        have87 = (get_winflags() & WF_80x87) != 0;
    list_requeue(t);
    if (from) {
        th_task_out();                  /* toolhelp.c: 0Dh */
        if (have87)
            fpu_save((u16 FAR *)MK_FP(from, TDB_FPCW));
    }
    cur_task = t;
    cur_pdb = TW(t, TDB_PDB);
    int_vec_switch(t);
    if (have87)
        fpu_load((u16 FAR *)MK_FP(t, TDB_FPCW));
    in_sched = 0;
#ifdef KRNL386
    k386_sane = 1;              /* KERNEL runs: Reboot's sanity byte */
#endif
    task_switch(from ? (u16 FAR *)MK_FP(from, TDB_SSSP) : NULL,
                TW(t, TDB_SSSP + 2), TW(t, TDB_SSSP));
    th_task_in();                       /* back in `from`: 0Eh */
}

/* Run the next task with an event; returns when the caller is run again
   (at once if that is the caller). */
static void reschedule(void)
{
    u16 t;
    if (in_sched || (boot_tdb && cur_task == boot_tdb))
        return;                         /* nothing to switch to yet */
    /* LockCurrentTask: the locked task keeps running while it has an
       event (Yield gives it one); one that waits lets others run (TK62
       "lock"; KERNEL audit, medium 25) */
    if (cur_task && kmisc_locked_task() == cur_task && TW(cur_task, TDB_EVENTS))
        return;
    in_sched = 1;
    if (cur_task) {
        t = TW(cur_task, TDB_YIELDTO);
        TW(cur_task, TDB_YIELDTO) = 0;
        if (t && is_task(t) && TW(t, TDB_EVENTS)) {
            if (t != cur_task)
                switch_to(t);           /* clears in_sched */
            in_sched = 0;
            return;
        }
    }
    for (;;) {
        /* a locked task that has an event again goes first (it gave the
           processor away only while it waited: LockCurrentTask, KERNEL
           audit 2026-12-09 M11; UNVERIFIED on 3.1 beyond TK62 "lock") */
        t = kmisc_locked_task();
        if (!(t && is_task(t) && TW(t, TDB_EVENTS)))
            for (t = task_head; t && !TW(t, TDB_EVENTS); t = TW(t, TDB_NEXT))
                ;
        if (t)
            break;
        idle();
    }
    if (t != cur_task)
        switch_to(t);
    in_sched = 0;
}

/* ---- starting a task ---- */

/* Make the task for an instance of m whose DGROUP is dg (handle and
   selector), and link it into the task list with one event, so the
   scheduler starts it. tail is the command tail as LoadModule takes it
   (a length byte, the text, CR); show is LoadModule's {2, nCmdShow}. Returns the hTask, 0
   if out of memory. */
extern u32 ptr_room(const void FAR *p, int write);   /* kmisc.c */

u16 task_create(module FAR *m, u16 dg_sel, u16 dg_hnd, u16 hprev,
                const u8 FAR *tail, const u16 FAR *show, u16 libinit)
{
    ne_header FAR *h = NE_HDR(m);
    u16 t, seg, pdb, alias, i, xsel, sp, n, k, ext;
    int whole;
    u32 dsize, room;
    taskx FAR *x;
    u8 FAR *p;

    if (!h->auto_data || h->auto_data > m->seg_count ||
        !h->cs || h->cs > m->seg_count || !h->ss || h->ss > m->seg_count)
        return 0;
    /* the start-up frame (below) must fit below SP inside DGROUP: a
       malformed file's SP under 26 or past DGROUP's end wrote it outside
       (KERNEL audit, medium 29). (The stack is DGROUP whatever the
       file's SS says, as it was.) */
    dsize = (m->dg_min ? m->dg_min : 0x10000UL) + h->stack_size;
    if (dsize > 0xFFF0UL)               /* DGROUP's end (loader.c) */
        dsize = 0xFFF0UL;
    sp = h->sp ? h->sp : (u16)(dsize & ~1UL);
    if (sp < 26 || (u32)sp > (u32)sel_lim16(dg_sel) + 1)
        return 0;
    /* the command tail (TK68 on Windows 3.1, KRNL286 and KRNL386, both
       modes): the PDB's length byte is the tail's length as given, up to
       255. A program's tail fills 81h-FFh at most (127 characters): with
       126 or fewer the CR follows (InitTask makes it a NUL), with more
       there is none in the PDB (3.1's PDB selector reaches past FFh, and
       the byte at 100h is whatever lies there; w16 puts the CR there, in
       a few bytes more of the PDB, so lpCmdLine still ends). WINOLDAP's
       tail ("args NUL path LF", loader.c start_oldapp; the only one that
       ends in LF) is kept whole: the PDB grows to hold it (3.1's PDB
       selector limit grows with it, 220h-280h for 80h-FFh bytes on
       KRNL386; w16 covers the tail and its LF) */
    /* (only what the tail's selector holds: LoadModule's caller gives
       it, and a read past its limit faulted in KERNEL) */
    room = tail ? ptr_room(tail, 0) : 0;
    n = room ? tail[0] : 0;
    if (room && n > room - 1)
        n = (u16)(room - 1);
    whole = room > 1 + (u32)n && tail[1 + n] == '\n';
    k = whole || n < 0x7F ? n : 0x7F;
    ext = 0x81 + k + 1 > 0x100 ? (0x81 + k + 1 - 0x100 + 15) & ~15 : 0;
    t = galloc_dos(TDB_SIZE + ext, 0, &seg);
    if (!t)
        return 0;
    FarSetOwner(t, t);          /* observed: a TDB owns itself */
    if (!galloc(GMEM_FIXED, sizeof(taskx), 0, &xsel)) {
        GlobalFree(t);
        return 0;
    }
    x = MK_FP(xsel, 0);
    pdb = dpmi_alloc_desc(1);
    if (!pdb || !dpmi_set_desc(pdb, ((u32)seg << 4) + TDB_PSP, 0xFF + ext, 0)) {
        if (pdb)
            dpmi_free_desc(pdb);
        GlobalFree(xsel);
        GlobalFree(t);
        return 0;
    }
    alias = galias_code(t, pdb);
    if (!alias) {
        dpmi_free_desc(pdb);
        GlobalFree(xsel);
        GlobalFree(t);
        return 0;
    }

    /* the PDB: a child PSP of KERNEL's (DOS 55h), as observed: its parent
       field and GetCurrentPDB's DX are KERNEL's PSP, the environment is
       KERNEL's (one selector for every task), the command tail is the one
       given, and the first FCB holds 2 and nCmdShow (Pietrek; observed
       for the first task) */
    kernel_psp(1);
    rm_int(0x21, 0x5500, 0, seg + (TDB_PSP >> 4), *(u16 FAR *)MK_FP(psp_sel, 2));
    p = MK_FP(pdb, 0);
    *(u16 FAR *)(p + 0x16) = psp_sel;
    *(u16 FAR *)(p + 0x2C) = *(u16 FAR *)MK_FP(psp_sel, 0x2C);
    p[0x80] = (u8)n;
    for (i = 0; i < k; i++)
        p[0x81 + i] = tail[1 + i];
    /* the CR; WINOLDAP's tail ends in LF, which stays (WO1 on 3.1:
       "0F 00 'Z:\COMMAND.COM' 0A" at 80h after InitTask) */
    p[0x81 + k] = whole ? '\n' : '\r';
    /* the first FCB (5Ch-6Bh): LoadModule's lpCmdShow block, 16 bytes
       of it, as DOS's EXEC copies its first FCB (observed on Windows 3.1:
       Win32s's W32SYS.DLL starts WIN32S.EXE with a block of 0Ch,
       nCmdShow and a far pointer to a structure in its frame (60h, 62h),
       which Win32s's side reads: ARCHITECTURE.md 12.20, 12.24). Only as much as the block's
       selector reaches (WinExec's own block holds what DOS's child PSP
       has there after its two words). */
    if (show) {
        u32 r16 = ptr_room(show, 0);    /* (0 for a bad selector: one byte
                                           was read from it, H24) */
        u16 n16 = r16 >= 16 ? 16 : (u16)r16;
        for (i = 0; i < n16; i++)
            p[0x5C + i] = ((const u8 FAR *)show)[i];
        /* [w16] int21log=1 (a debugging aid): the block, and 144 bytes at
           the far pointer in its words 2 and 3 (Win32s's, at PDB 60h:
           what W32SYS.DLL hands WIN32S.EXE; tests/win32s/w32sysobs.sh) */
        {
            extern u16 __cdecl i21_log;
            if (i21_log && n16 == 16) {
                static const char hx[] = "0123456789ABCDEF";
                char t[16 + 48 * 3];
                u16 k, j, sel = *(const u16 FAR *)((const u8 FAR *)show + 6), n2;
                u16 off = *(const u16 FAR *)((const u8 FAR *)show + 4);
                for (k = 0; k < 4; k++) {
                    const u8 FAR *q = k ? (const u8 FAR *)MK_FP(sel, off + 48 * (k - 1))
                                        : (const u8 FAR *)show;
                    u32 room = k ? ptr_room(q, 0) : 16;
                    n2 = room >= 48 ? 48 : (u16)room;
                    if (k && !n2)
                        break;
                    kmemcpy(t, k ? "w16: show[2] " : "w16: show ", k ? 13 : 10);
                    j = k ? 13 : 10;
                    for (i = 0; i < n2; i++) {
                        t[j++] = hx[q[i] >> 4];
                        t[j++] = hx[q[i] & 15];
                        t[j++] = ' ';
                    }
                    t[j++] = '\r';
                    t[j++] = '\n';
                    t[j] = 0;
                    kdbg_file(t);
                }
                /* the selectors in the structure's words 5 and 6 (+0Ah,
                   +0Ch): their module and segment, code or data */
                for (k = 5; k <= 6; k++) {
                    const u16 FAR *w = (const u16 FAR *)MK_FP(sel, off);
                    u16 v, sn, ar;
                    module FAR *m;
                    if (ptr_room(w, 0) < 2u * (k + 1))
                        break;
                    v = w[k];
                    m = v ? module_of(v) : NULL;
                    kdbg_file(k == 5 ? "w16: show[2] word 5 " : "w16: show[2] word 6 ");
                    if (!m) {
                        kdbg_file("no module\r\n");
                        continue;
                    }
                    kdbg_file(m->name);
                    if (k == 6) {       /* its exports' addresses (1-32) */
                        extern u32 KAPI GetProcAddress(u16 h, const char FAR *name);
                        u16 o;
                        char b[24];
                        for (o = 1; o <= 32; o++) {
                            u32 a = GetProcAddress(m->ne_sel, (const char FAR *)MK_FP(0, o));
                            u16 q2;
                            if (!a)
                                continue;
                            b[0] = ' ';
                            b[1] = hx[(o >> 4) & 15];
                            b[2] = hx[o & 15];
                            b[3] = '=';
                            for (q2 = 0; q2 < 4; q2++)
                                b[4 + q2] = hx[((u16)(a >> 16) >> (12 - 4 * q2)) & 15];
                            b[8] = ':';
                            for (q2 = 0; q2 < 4; q2++)
                                b[9 + q2] = hx[((u16)a >> (12 - 4 * q2)) & 15];
                            b[13] = 0;
                            kdbg_file(b);
                        }
                    }
                    for (sn = 0; sn < m->seg_count; sn++)
                        if (m->seg[sn].sel && (m->seg[sn].sel | 3) == (v | 3))
                            break;
                    {
                        char b[24];
                        ar = (u16)(lar16(v) >> 8);
                        kmemcpy(b, " seg ", 5);
                        b[5] = hx[((sn + 1) >> 4) & 15];
                        b[6] = hx[(sn + 1) & 15];
                        kmemcpy(b + 7, (ar & 0x08) ? " code\r\n" : " data\r\n", 8);
                        kdbg_file(b);
                    }
                }
            }
        }
    } else {
        *(u16 FAR *)(p + 0x5C) = 2;
        *(u16 FAR *)(p + 0x5E) = 1;             /* UNVERIFIED */
    }
    kernel_psp(0);

    /* the TDB */
    TW(t, TDB_EVENTS) = 0;
    TW(t, TDB_SELF) = t;
    TW(t, TDB_FPCW) = 0x037F;           /* observed */
    TW(t, TDB_VERSION) = *(u16 FAR *)MK_FP(m->ne_sel, 0x3E);
    TW(t, TDB_HINST) = dg_hnd;
    TW(t, TDB_HMOD) = m->ne_sel;
    TW(t, TDB_PARENT) = cur_task;       /* UNVERIFIED for the first task */
    TW(t, TDB_PDB) = pdb;
    TW(t, TDB_DTA) = 0x80;
    TW(t, TDB_DTA + 2) = pdb;
    if (cur_task && cur_task != dos_owner_task && TB(cur_task, TDB_DRIVE)) {
        TB(t, TDB_DRIVE) = TB(cur_task, TDB_DRIVE);
        kmemcpy(MK_FP(t, TDB_DIR), MK_FP(cur_task, TDB_DIR), TDB_DIRLEN);
    } else {
        save_dir(t);
    }
    TW(t, TDB_LIBINIT) = libinit;
    TW(t, TDB_ALIAS) = alias;
    sig_default_set(t);
    procinst_init_tdb(t);
    for (i = 0; i < 8 && m->name[i]; i++)
        TB(t, TDB_NAME + i) = (u8)m->name[i];
    TW(t, TDB_SIG) = TDB_MAGIC;
    int_vec_tdb(t);

    /* the start-up frame on the task's stack (kentry.asm, task_switch and
       task_tramp): its entry point, then the registers a task starts
       with, observed on Windows 3.1: AX = 0, BX = stack size, CX = heap
       size, DX = 0, SI = hPrevInstance, DI = hInstance, BP = 0, ES = PDB,
       DS = SS = DGROUP, SP = the end of the stack (static data, then the
       stack, then the local heap) */
    {
        /* kentry.asm's frame, Windows 3.1's: DX BX ES CX AX DI SI DS BP,
           then the address the task goes on at */
        u16 FAR *s = MK_FP(dg_sel, sp - 26);
        s[12] = m->seg[h->cs - 1].sel;  /* entry CS:IP */
        s[11] = h->ip;
        s[10] = FP_SEG((void FAR *)task_tramp);
        s[9] = FP_OFF((void FAR *)task_tramp);
        s[8] = 0;                       /* BP */
        s[7] = dg_sel;                  /* DS */
        s[6] = hprev;                   /* SI */
        s[5] = dg_hnd;                  /* DI */
        s[4] = 0;                       /* AX */
        s[3] = h->heap_size;            /* CX */
        s[2] = pdb;                     /* ES */
        s[1] = h->stack_size;           /* BX */
        s[0] = 0;                       /* DX */
    }
    TW(t, TDB_SSSP) = sp - 26;
    TW(t, TDB_SSSP + 2) = dg_sel;

    x->self = xsel;
    x->htask = t;
    x->m = m;
    x->dg_sel = dg_sel;
    x->dg_hnd = dg_hnd;
    x->stack_size = h->stack_size;
    x->heap_size = h->heap_size;
    x->sp = sp;
    x->hprev = hprev;
    x->inited = 0;
    x->next = tx_first;
    tx_first = x;

    list_insert(t);
    num_tasks++;
    TW(t, TDB_EVENTS) = 1;
    return t;
}


/* Give task t a copy of the environment at env:0 (LoadModule's parameter
   block). Observed: the task gets a new block (32 bytes for "TK16=YES"
   and the double NUL), not the selector given, and the block was still
   there after the task had ended. UNVERIFIED: what follows the double
   NUL (nothing here; DOS would add the program's path); when Windows
   frees the block (here: never). */
void task_set_env(u16 t, u16 env)
{
    u32 lim = gsize_of_sel(env);
    u16 n = 0, sel;
    const u8 FAR *e = MK_FP(env, 0);
    if (!lim) {
        /* (not an environment: medium 12; nor a discarded block's
           selector or an expand-down one, which VERR passes and whose
           offset 0 faults: ptr_room) */
        lim = ptr_room(e, 0);
        if (!lim)
            return;
    }
    while ((u32)n + 1 < lim && n < 0x7FFF && (e[n] || e[n + 1]))
        n++;
    /* KERNEL's: it outlives the task (observed, TK16 "env: block size":
       GlobalSize gives its size after the task ended; KERNEL audit,
       medium 28) */
    if (!galloc(GMEM_FIXED, n + 2, 0, &sel))
        return;
    kmemcpy(MK_FP(sel, 0), e, n + 2 <= lim ? n + 2 : (u16)lim);
    /* ends in two NULs also when it ran to its segment's end or 32K
       without them (medium 12) */
    *(u16 FAR *)MK_FP(sel, n) = 0;
    *(u16 FAR *)MK_FP(TW(t, TDB_PDB), 0x2C) = sel;
}

/* Start the new task t from a running task: it runs until it yields
   (observed: LoadModule returned after the new task's first Yield).
   Through Yield, as 3.1's CloseApplEnv (Pietrek ch. 3). */
void task_start(u16 t)
{
    (void)t;
    sched_why = "start";
    if (cur_task)
        Yield();
}

/* Run the tasks (from KERNEL's own stack, after the first task is made);
   returns the exit code of the last one when no task is left. */
u16 task_boot(void)
{
    u16 t;
    in_sched = 1;
    for (t = task_head; t && !TW(t, TDB_EVENTS); t = TW(t, TDB_NEXT))
        ;
    if (!t) {
        in_sched = 0;           /* (left set: KERNEL audit, L18) */
        return 0xFF;
    }
    list_requeue(t);
    cur_task = t;
    cur_pdb = TW(t, TDB_PDB);
    thhook_sync();
    dos_owner_task = 0;
    int_vec_switch(t);
    in_sched = 0;
    task_switch((u16 FAR *)boot_sssp, TW(t, TDB_SSSP + 2), TW(t, TDB_SSSP));
    /* back here when the last task has ended */
    dos_owner_task = 0;
    set_psp(psp_sel);
    return last_exit;
}

/* ---- ending a task ---- */

/* Windows ends with tasks still running (a fault report, FatalExit,
   ExitKernel without USER's ExitWindows): what each one holds in DOS
   goes with it, as at a task's own end (task_exit_c below): the files
   open in its PDB's handle table, and the DOS memory blocks it owns.
   DOS ends only KERNEL's own PSP at KERNEL's 4Ch; the tasks' PDBs are not
   its children, so their files stayed open in DOS's file table and their
   blocks allocated (DOSST before and after Windows: after a fault report
   ended it a 16 KB block owned by the faulting task's PDB was left in
   the middle of DOS's memory, 4FB4h of 9105h paragraphs free; after
   ExitWindows nothing). The next Windows then started in a DOS whose
   free memory was cut in two, with file handles fewer by each crash.
   Called on KERNEL's way out (util.c, kexit_to_dos), its own PSP current,
   which it leaves current. */
static int is_task_pdb(u16 seg)
{
    u16 t, n = 0;
    for (t = task_head; t && n < 256; t = TW(t, TDB_NEXT), n++)
        if (TW(t, TDB_PDB) && TW(t, TDB_PDB) != psp_sel && seg_of(TW(t, TDB_PDB)) == seg)
            return 1;
    return 0;
}

void tasks_dos_release(void)
{
    u16 t, n = 0, sel, mcb, first;
    regs16 r;
    rmcall rmc;
    for (t = task_head; t && n < 256; t = TW(t, TDB_NEXT), n++) {
        u16 pdb = TW(t, TDB_PDB), i, cnt, jseg;
        if (!pdb || pdb == psp_sel || sel_lim16(pdb) < 0x37)
            continue;
        set_psp(pdb);
        cnt = *(u16 FAR *)MK_FP(pdb, 0x32);
        for (i = 0; i < cnt && i < 255; i++) {
            kmemset(&r, 0, sizeof r);
            r.ax = 0x3E00;
            r.bx = i;
            dos21(&r);
        }
        jseg = *(u16 FAR *)MK_FP(pdb, 0x36);
        if (jseg && jseg != seg_of(pdb))
            rm_int_es(0x21, 0x4900, jseg);
    }
    set_psp(psp_sel);
    /* the blocks the tasks own: DOS's memory arena from its first MCB
       (INT 21h 52h: the word before ES:BX), read through one selector */
    kmemset(&rmc, 0, sizeof rmc);
    rmc.eax = 0x5200;
    r.ax = 0x0300;
    r.bx = 0x21;
    r.cx = 0;
    r.di = FP_OFF((void FAR *)&rmc);
    r.es = FP_SEG((void FAR *)&rmc);
    r.ds = 0;
    if (dpmi31(&r) || !(sel = dpmi_alloc_desc(1)))
        return;
    if (dpmi_set_desc(sel, ((u32)rmc.es << 4) + (u16)rmc.ebx - 2, 1, 0)) {
        first = *(u16 FAR *)MK_FP(sel, 0);
        for (mcb = first, n = 0; n < 4096; n++) {
            u8 kind;
            u16 owner, size;
            if (!dpmi_set_desc(sel, (u32)mcb << 4, 15, 0))
                break;
            kind = *(u8 FAR *)MK_FP(sel, 0);
            owner = *(u16 FAR *)MK_FP(sel, 1);
            size = *(u16 FAR *)MK_FP(sel, 3);
            if (kind != 'M' && kind != 'Z')
                break;
            if (owner > 8 && is_task_pdb(owner))
                rm_int_es(0x21, 0x4900, mcb + 1);       /* (DOS merges free blocks
                                                           after it, not this one) */
            if (kind == 'Z' || (u32)mcb + size + 1 > 0xFFFFUL)
                break;
            mcb += size + 1;
        }
    }
    dpmi_free_desc(sel);
}

/* INT 21h AH=4Ch from a task (kentry.asm), on KERNEL's exit stack.
   Observed on Windows 3.1 when a task ends: the blocks it allocated, its
   DGROUP and (with its last instance) its module and the DLLs it imports
   are freed, a DLL it loaded with LoadLibrary stays; the other tasks keep
   their directories. Order as in Pietrek: free the task's blocks, unlink
   it, close its files, free its module, then its PDB and TDB. */
void loader_task_end(u16 t);            /* loader.c */

/* the task whose end is freeing its module (its WEPs run): one that
   ends it again from there (INT 21h 4Ch, an unimplemented import) ran
   its end a second time, the task count past 0, its blocks freed twice,
   or Windows ended as for the last task */
static u16 exiting_task;
static taskx FAR *exiting_x;
extern u16 wep_task;                    /* fault.c */
extern u16 __cdecl wep_ss;              /* kentry.asm */
extern void __far fault_wep_go(void);   /* kentry.asm: back from the WEP */
#pragma aux fault_wep_go "_*"

extern u16 __cdecl dll_ent_ss, dll_ent_task;   /* kentry.asm (mod_call) */

void __cdecl task_exit_c(u16 code)
{
    u16 t = cur_task, pdb = cur_pdb, i;
    taskx FAR *x = tx_of(t), FAR *FAR *pp;

    module FAR *m = x ? x->m : NULL;

    if (t && t == exiting_task) {       /* (not from a WEP: the rest of */
        x = exiting_x;                  /* the first end) */
        goto ended;
    }
    if (boot_tdb && t == boot_tdb)
        kexit_to_dos((u8)code);         /* while booting: back to DOS */
    /* a DLL entry this task was in (its end from inside it: a fault in
       the entry) is over: mod_call's record of it goes, or the next task
       given this TDB and its DGROUP selector took its InitTask for that
       entry's and was sent into the dead stack (TK85: TK85L.DLL's entry
       faults, a later case's TK85A faulted under KRNL286) */
    if (dll_ent_ss && dll_ent_task == t)
        dll_ent_ss = dll_ent_task = 0;
    loader_task_end(t);

    /* KRNL386: FS and GS 0 before the task's blocks go (as its
       GlobalFree): a task ending with one of its blocks in FS lived on
       under Microsoft's DOSX with 3.1's KRNL386, which ends Windows at the
       next timer tick with a freed selector in FS (TK61 "task", "deadfs").
       KRNL286 leaves them (3.1's KRNL286 ended Windows there: "Fault in
       MS-DOS Extender") */
    api_fsgs0();
    /* DOS's context the ending task's now, while its blocks are there:
       the handles below are closed in its PSP, and a lazy switch after
       gfree_owner set its DTA from a block it had freed (a fault in
       KERNEL: the second KERNEL audit, C1; TK86 "dta") */
    sync_dos_context();
    in_sched = 1;
    if (TW(t, TDB_LIBINIT))
        GlobalFree(TW(t, TDB_LIBINIT));
    TW(t, TDB_LIBINIT) = 0;
    gfree_owner(pdb);                   /* also the alias, thunk segments,
                                           the list of DLLs to initialise */
    list_unlink(t);
    num_tasks--;
    for (i = 0; i < *(u16 FAR *)MK_FP(pdb, 0x32); i++) {
        regs16 r;
        r.ax = 0x3E00;
        r.bx = i;
        r.ds = r.es = 0;
        dos21(&r);
    }
    /* a handle table SetHandleCount made (DOS 6700h: a DOS block, its
       far pointer at PDB 34h) goes with the task; it stayed allocated
       (KERNEL audit #10) */
    {
        u16 jseg = *(u16 FAR *)MK_FP(pdb, 0x36);
        if (jseg && jseg != seg_of(pdb)) {
            /* (the PDB back on its own 20 handles, all closed, first: the
               WEPs below run with this task DOS's current one, and their
               file calls looked for a free handle in the freed block) */
            u8 FAR *pd = (u8 FAR *)MK_FP(pdb, 0);
            for (i = 0; i < 20; i++)
                pd[0x18 + i] = 0xFF;
            *(u16 FAR *)(pd + 0x32) = 20;
            *(u16 FAR *)(pd + 0x34) = 0x18;
            *(u16 FAR *)(pd + 0x36) = seg_of(pdb);
            rm_int_es(0x21, 0x4900, jseg);
        }
    }
    for (pp = &tx_first; *pp; pp = &(*pp)->next)
        if (*pp == x) {
            *pp = x->next;
            break;
        }
    /* the module and the DLLs it leaves go (their WEPs and the 80h
       signal) with the ending task still the current one, as on 3.1
       (Pietrek: ExitCall frees the module before the task's PDB and TDB);
       it was 0 there (KERNEL audit, low; UNVERIFIED: what GetCurrentTask
       gives in such a WEP on 3.1). No task switch meanwhile: the
       ending task is off the list and would not come back */
    in_sched = 1;
    exiting_task = t;
    exiting_x = x;
    if (m)
        module_end_instance(m, x->dg_hnd, x->dg_sel);
ended:
    exiting_task = 0;
    in_sched = 0;
    cur_task = 0;
    if (dos_owner_task == t) {
        dos_owner_task = 0;
    } else if (dos_owner_task) {
        dos_nosync++;
        save_dir(dos_owner_task);
        dos_nosync--;
        dos_owner_task = 0;
    }
    set_psp(psp_sel);
    cur_pdb = 0;
    thhook_sync();                      /* (no freed TDB in THHOOK while
                                           idle: KERNEL audit, H20) */
    kmisc_task_end(t);
    dpmi_free_desc(pdb);
    if (x)
        GlobalFree(x->self);
    GlobalFree(t);
    last_exit = code;
    in_sched = 1;
    if (!num_tasks) {
        /* No task left: back to KERNEL's start-up, which ends (on
           Windows the last task's end calls ExitWindows, Pietrek). */
        task_switch(NULL, boot_sssp[1], boot_sssp[0]);
    }
    for (;;) {
        for (t = task_head; t && !TW(t, TDB_EVENTS); t = TW(t, TDB_NEXT))
            ;
        if (t)
            break;
        idle();
    }
    switch_to(t);                       /* does not return */
}

/*
 * InitTask (KERNEL.91), register based.
 * In:  BX = stack size, CX = heap size, DI = hInstance, SI = hPrevInstance,
 *      ES = PDB, DS = DGROUP (as at task entry).
 * Out (observed on Windows 3.1): AX = the PDB, ES:BX = command line (NUL
 *      instead of the CR, past its leading blanks), CX = stack limit
 *      (SP at the call - BX + 96h), DX = nCmdShow (LoadModule's or
 *      WinExec's), SI = hPrevInstance, DI = hInstance. Instance words 0Ah
 *      = CX, 0Ch = 0Eh = SP at the call. With a heap size, the local heap is
 *      made in the last CX bytes of DGROUP (as LocalInit(DS, 0, CX));
 *      pHeap goes to instance word 06h. Then the implicit DLLs loaded for
 *      this task are initialised, one after the other on its stack.
 * A second call from a task whose InitTask has run returns AX = 0
 * (observed on Windows 3.1: tests/apps/llp.c, [LLP] inittask=1). DLLs
 * built with a start-up shared with programs call it in their
 * initialisation and take their DLL path when it fails: Photoshop
 * 4.0.1's PSUT16.DLL, loaded by its Universal Thunk; w16 answered as for
 * a new task (over the DLL's instance words and the task's command line)
 * and the DLL took its program path, ending the task with "no main
 * procedure". UNVERIFIED: the other registers on that answer (kept here).
 * UNVERIFIED: InitTask's result when the heap cannot be made; what
 * happens when a DLL's initialisation fails (Pietrek: the task ends with
 * exit code F0h, done here).
 */
void __cdecl inittask_c(regs16 FAR *r)
{
    u16 FAR *inst = MK_FP(r->ds, 0);
    taskx FAR *x = tx_of(cur_task);
    u16 pdb = cur_pdb;
    u8 FAR *psp = MK_FP(pdb, 0);
    u16 sp, top, cmd, end, lib;

    if (!x || x->inited) {
        r->ax = 0;
        return;
    }
    x->inited = 1;
    /* The stack as the caller has it now: SP at the call (past the nine
       registers and the far return address) and the size in BX, both as
       3.1 takes them (tests/apps/pf.asm). Visual Basic 2's programs have
       put their stack somewhere else by now (GitHub issue 13). A limit
       below 0 is 0; 3.1's wraps round. */
    sp = FP_OFF(r) + sizeof *r + 4;
    x->sp = sp;
    x->stack_size = r->bx;
    top = (u32)sp + STACK_SLOP > r->bx ? sp - r->bx + STACK_SLOP : 0;
    inst[5] = top;              /* 0Ah: stack top (lowest address) */
    inst[6] = sp;               /* 0Ch: lowest SP seen so far */
    inst[7] = sp;               /* 0Eh: stack bottom (highest address) */

    /* the CR becomes a NUL; WINOLDAP's LF stays (WO1 on 3.1). w16 made it
       a NUL too, and Microsoft's WINOLDAP, looking for the LF after the
       program's path, went on past the PDB's end into the next TDB in
       memory and wrote its NUL over the 0Ah there: a task's link to the
       next one (0A17h became 0017h), and Windows faulted or hung when the
       next DOS program started */
    end = 0x81 + psp[0x80];
    if (end > sel_lim16(pdb) || psp[end] != '\n') {
        /* a program's tail: its CR, at 100h past 126 characters (in
           w16's few bytes more of the PDB, task_create; TK68) */
        end = 0x81 + (psp[0x80] < 0x7F ? psp[0x80] : 0x7F);
        if (end < 0x100 || (end <= sel_lim16(pdb) && psp[end] == '\r'))
            psp[end] = 0;
    }
    /* UNVERIFIED: TK68 saw 3.1 give a program WinExec'd without
       arguments BX 80h (the length byte) with the CR at 81h kept; TK1's
       check (BX 81h or more, the NUL) is kept here */
    cmd = 0x81;
    while (cmd < end && (psp[cmd] == ' ' || psp[cmd] == '\t'))
        cmd++;

    r->ax = pdb;
    if (x->heap_size && !local_init_task(r->ds, x->heap_size))
        r->ax = 0;
    r->bx = cmd;
    r->cx = top;
    r->dx = *(u16 FAR *)(psp + 0x5C) == 2 ? *(u16 FAR *)(psp + 0x5E) : 1;
    r->si = x->hprev;
    r->di = x->dg_hnd;
    r->es = pdb;

#ifdef KRNL386
    k386_first_task();          /* Enhanced mode: the Reboot device */
#endif
    lib = TW(cur_task, TDB_LIBINIT);
    if (lib) {
        u16 n = *(u16 FAR *)MK_FP(lib, 0), i;
        TW(cur_task, TDB_LIBINIT) = 0;
        for (i = 0; i < n; i++)
            if (!module_init_dll(*(u16 FAR *)MK_FP(lib, 2 + 2 * i))) {
                GlobalFree(lib);
                dos(0x4CF0, 0, 0);      /* ends the task */
            }
        GlobalFree(lib);
    }
}

/* ---- API ---- */

void kernel_psp(int on)
{
    if (on) {
        dos_nosync++;
        if (kpsp_depth++ == 0 && dos_owner_task)
            set_psp(psp_sel);
    } else if (kpsp_depth) {
        if (--kpsp_depth == 0 && dos_owner_task)
            set_psp(TW(dos_owner_task, TDB_PDB));
        if (dos_nosync)
            dos_nosync--;
    }
}

static u16 ss_now(void);
#pragma aux ss_now = "mov ax, ss" value [ax];

/* FatalExitHook's procedure (toolhelp.c) hears of it first (Schulman:
   "BOOL FAR PASCAL FatalExitHookCallback(WORD exitCode)", called
   whenever an application calls FatalExit); it was never called
   (KERNEL audit, low). UNVERIFIED: what its result changes; the task
   ends either way. */
void KAPI FatalAppExit(u16 action, const char FAR *msg);      /* kmisc2.c */

void KAPI FatalExit(u16 code)                                 /* KERNEL.1 */
{
    regs16 r;
    static u8 in_hook;          /* a hook calling FatalExit is not called
                                   again (KERNEL audit, medium 34) */
    u32 hook = fatal_exit_hook();
    if (hook && !in_hook) {
        in_hook = 1;
        mod_call((u16)(hook >> 16), (u16)hook, ss_now(), 0, 0, 1, code);
        in_hook = 0;
    }
    kdbg("w16: FatalExit ");
    kdbghex(code);
    kdbg("\r\n");
    /* with no task running, INT 21h 4Ch would end KERNEL's own process
       without putting the machine back (the second KERNEL audit, low
       11) */
    if (!cur_task)
        kexit_to_dos(0xFF);
    /* the retail KERNEL's FatalExit is FatalAppExit with its own text
       (observed on Windows 3.1, tests/apps/tk52.c case x: with a message
       queue the box "Application requested abnormal termination",
       "Application Error", Close; without one, no box) */
    FatalAppExit(0, "Application requested abnormal termination");
    r.ax = 0x4CFF;              /* (not reached: FatalAppExit ends the task) */
    r.ds = r.es = 0;
    dos21(&r);
}

/* Low word: Windows version, major in the low byte (3.10 -> 0A03h).
   High word: DOS version, major in the high byte. */
u32 KAPI_ES GetVersion(void)                                     /* KERNEL.3 */
{
    regs16 r;
    r.ax = 0x3000;
    r.ds = r.es = 0;
    dos21(&r);
    return ((u32)(((r.ax & 0xFF) << 8) | (r.ax >> 8)) << 16) | 0x0A03;
}

/* Yield (Pietrek ch. 6, Yield and UserYield): with a message queue it
   is USER's UserYield (USER.332), which answers the inter-task
   SendMessages waiting for the task before and after OldYield; without
   one (no USER yet) it is OldYield. LoadModule starts a new task with
   Yield (Pietrek ch. 3, CloseApplEnv): so the starting task answers the
   new one's SendMessages (activation) while it waits, as on 3.1 (the
   USER agent's trace: Notepad started from Program Manager's File > Run
   reaches GetMessage before Program Manager's EndDialog runs); with a
   plain OldYield Program Manager went on and activated itself again. */
typedef void (__far __pascal *voidproc)(void);

void KAPI Yield(void)                                         /* KERNEL.29 */
{
    static u32 user_yield;
    if (!cur_task)
        return;
    TW(cur_task, TDB_YIELDTO) = 0;
    sched_why = "Yield";
    if (TW(cur_task, TDB_QUEUE)) {
        if (!user_yield) {
            module FAR *u = module_find("USER");
            u16 sel, off;
            int is_const;
            if (u && module_entry(u, 332, &sel, &off, &is_const) && !is_const)
                user_yield = ((u32)sel << 16) | off;
        }
        if (user_yield) {
            ((voidproc)user_yield)();
            return;
        }
    }
    OldYield();
}

/* Observed: returns 0; takes one event, and waits for one while there is
   none. UNVERIFIED: the result after waiting. */
u16 KAPI WaitEvent(u16 htask)                                 /* KERNEL.30 */
{
    u16 t = htask ? task_of(htask) : cur_task;
    if (!t)
        return 0;
    for (;;) {
        if (TW(t, TDB_EVENTS)) {
            TW(t, TDB_EVENTS)--;
            return 0;
        }
        if (t != cur_task || t == boot_tdb)
            return 0;           /* UNVERIFIED: another task's, the boot's */
        /* no switch possible (a DLL's WEP as its task ends): reschedule
           returns at once, and this looped for ever (the second KERNEL
           audit, medium 13; UNVERIFIED what 3.1 does there) */
        if (in_sched)
            return 0;
        sched_why = "WaitEvent";
        reschedule();
    }
}

/* Observed: one event more for the task (0: the caller); AX afterwards
   held the hTask. */
static u16 lsl_tdb(u16 s);
#pragma aux lsl_tdb = "lsl ax, ax" "jz l5" "xor ax, ax" "l5:" "cmp ax, 0FFh" "mov ax, 0" "jb l4" "inc ax" "l4:" parm [ax] value [ax];
static int tdb_writable(u16 s);
#pragma aux tdb_writable = "verw ax" "mov ax, 0" "jnz l6" "inc ax" "l6:" parm [ax] value [ax];
/* present and not an expand-down segment, whose limit counts from the
   other end: a bogus handle that was one faulted on the read at FAh
   (KERNEL audit, L22), a not-present one there too (the second KERNEL
   audit, low 10) */
static int not_down(u16 s);
#pragma aux not_down = ".286p" "lar ax, ax" "jnz l7" "test ah, 80h" "jz l7" "and ah, 04h" "jnz l7" "mov ax, 1" "jmp l8" "l7:" "xor ax, ax" "l8:" parm [ax] value [ax];

/* A TDB is taken as it is when it looks like one (writable, "TD" at
   FAh): PostEvent is called at interrupt time (USER's input), when the
   task list may be in the middle of a requeue and a walk of it could
   miss the task (KERNEL audit, low; Pietrek: PostEvent "simply increments
   the value in the TDB_nEvents field"). Else the list is walked as before. */
u16 KAPI PostEvent(u16 htask)                                 /* KERNEL.31 */
{
    u16 t;
    if (!htask)
        t = cur_task;
    else if (tdb_writable(htask) && not_down(htask) && lsl_tdb(htask) &&
             TW(htask, TDB_SIG) == TDB_MAGIC)
        t = htask;
    else
        t = task_of(htask);
    if (t)
        TW(t, TDB_EVENTS)++;
    return t;
}

/* Observed: returns the previous queue; 0 means the current task. */
u16 KAPI SetTaskQueue(u16 htask, u16 q)                       /* KERNEL.34 */
{
    u16 t = htask ? task_of(htask) : cur_task, old;
    if (!t)
        return 0;
    old = TW(t, TDB_QUEUE);
    TW(t, TDB_QUEUE) = q;
    return old;
}

u16 KAPI GetTaskQueue(u16 htask)                              /* KERNEL.35 */
{
    u16 t = htask ? task_of(htask) : cur_task;
    return t ? TW(t, TDB_QUEUE) : 0;
}

/* Observed: AX = the current task, DX = the first task in the list. */
u32 KAPI_ES GetCurrentTask(void)                                 /* KERNEL.36 */
{
    return ((u32)task_head << 16) | cur_task;
}

/* AX = the current task's PDB, DX = KERNEL's own PSP (observed: also
   what a task's PDB has as its parent). */
u32 KAPI_ES GetCurrentPDB(void)                                  /* KERNEL.37 */
{
    return ((u32)psp_sel << 16) | (cur_task ? cur_pdb : psp_sel);
}

/* [w16] DebugToAux (winboot.c): 1 = OutputDebugString always to handle 3 */
u16 debug_to_aux;

/* handle 3 is a device other than the console (IOCTL 4400h: DX bit 7 a
   character device, bits 0 and 1 the console's input and output) */
static int aux_not_console(void)
{
    /* asked once (KERNEL audit 2026-12-09 P5): handle 3 is the one DOS
       gave Windows at its start */
    static int known = -1;
    regs16 r;
    if (known >= 0)
        return known;
    r.ax = 0x4400;
    r.bx = 3;
    r.ds = r.es = 0;
    if (dos21(&r))
        return known = 0;
    return known = (r.dx & 0x80) && !(r.dx & 0x03);
}

void KAPI OutputDebugString(const char FAR *s)                /* KERNEL.115 */
{
    if (s) {
        regs16 r;
        th_outstr(s);                   /* toolhelp.c: 12h */
        /* then, with no debugger, Windows 3.1's retail KRNL286 writes the
           text to DOS handle 3, the standard auxiliary device (TK56 with
           E10 loaded before WIN: INT 21h AH=40h, BX=0003h, CX = the
           length, from KERNEL). Under DOSBox that is the console: 3.1
           paints the text over its own screen (COMMDLG's "Return from
           GetDriveType ..." in Recorder's File > Merge). w16's default
           (an enhancement, ARCHITECTURE.md 6.8): handle 3 only when it is
           not the console (IOCTL 4400h: a character device without the
           console bits, e.g. COM1 on a real machine); [w16] DebugToAux=1
           writes it there always, as 3.1. UNVERIFIED: whose PSP 3.1 uses
           (w16: the current one) */
        if (debug_to_aux || aux_not_console()) {
            r.ax = 0x4000;
            r.bx = 3;
            r.cx = kstrlen(s);
            r.dx = FP_OFF(s);
            r.ds = FP_SEG(s);
            r.es = 0;
            dos21(&r);
        }
        kdbg_file(s);                   /* and [w16] debuglog (util.c) */
    }
}

/* Pietrek: an event for the caller while the scheduler looks, so it
   runs again when no other task has one. */
void KAPI OldYield(void)                                      /* KERNEL.117 */
{
    u16 t = cur_task;
    if (!t || in_sched)
        return;
    TW(t, TDB_EVENTS)++;
    sched_why = "OldYield";             /* (for [w16] schedlog: before the
                                           switch it names; audit, low) */
    reschedule();
    TW(t, TDB_EVENTS)--;
}

/* GetDOSEnvironment: the environment (every task shares KERNEL's). */
/* KERNEL.131, through kentry.asm, which keeps BX and ES (observed on
   3.1, TK24: only DX:AX change; MOUSE.DRV relies on ES) */
u32 KAPI GDEnv(void)
{
    u16 pdb = cur_task ? cur_pdb : psp_sel;
    return (u32)*(u16 FAR *)MK_FP(pdb, 0x2C) << 16;
}

u32 KAPI_ES GetWinFlags(void)                                    /* KERNEL.132 */
{
    return get_winflags();
}

/* Observed: with an event for the task, it runs next; without one,
   nothing happens (TDB AAh is 0 afterwards). */
void KAPI DirectedYield(u16 htask)                            /* KERNEL.150 */
{
    if (cur_task)
        TW(cur_task, TDB_YIELDTO) = task_of(htask);
    sched_why = "DirectedYield";
    OldYield();
}

u16 KAPI_ES GetNumTasks(void)                                    /* KERNEL.152 */
{
    return num_tasks;
}

/* Observed: the hInstance (even), not DS. */
u16 KAPI_ES GetTaskDS(void)                                      /* KERNEL.155 */
{
    return cur_task ? TW(cur_task, TDB_HINST) : 0;
}

/* Observed: the argument itself when it is a task's selector (whatever
   its RPL bits: hTask & ~1 came back as hTask & ~1), else 0 (the
   hInstance, hModule, PDB and 0 give 0). */
u16 KAPI_ES IsTask(u16 h)                                      /* KERNEL.320 */
{
    return task_of(h) ? h : 0;
}

/* GetSelectorBase (KERNEL.186): selector.c */

/* ---- the boot task ----
   While Windows boots, KERNEL runs as a task of its own, so that what
   the boot modules do for "the current task" works (USER makes a message
   queue for it: SetTaskQueue(0, ...)): Pietrek (ch. 1, BootStrap) shows
   KERNEL making a TDB with KERNEL's PDB, DTA PDB:80h, one event, module
   -1 and its signature, and deleting it once the shell is loaded
   (SlowBoot). w16's is not in the task list: nothing is scheduled until
   it is gone. UNVERIFIED: the fields Pietrek does not list. */
u16 task_boot_tdb(void)
{
    u16 seg, t = galloc_dos(TDB_SIZE, 0, &seg);
    if (!t)
        return 0;
    TW(t, TDB_SELF) = t;
    TW(t, TDB_EVENTS) = 1;
    TW(t, TDB_PDB) = psp_sel;
    TW(t, TDB_DTA) = 0x80;
    TW(t, TDB_DTA + 2) = psp_sel;
    TW(t, TDB_HMOD) = 0xFFFF;
    TW(t, TDB_VERSION) = NE_HDR(module_first)->expver;
    TW(t, TDB_SIG) = TDB_MAGIC;
    boot_tdb = t;
    cur_task = t;
    cur_pdb = psp_sel;
    dos_owner_task = t;
    thhook_sync();          /* THHOOK's CurTDB is GetCurrentTask's (Schulman;
                               KERNEL audit, L19) */
    return t;
}

/**
 * @brief Whether a task is the boot task (task_boot_tdb makes a new one and
 *        makes it the current task: FatalAppExit asked with it, and ended
 *        w16 for every program that called it).
 * @param t the task
 * @return nonzero if so
 */
int task_is_boot(u16 t)
{
    return boot_tdb && t == boot_tdb;
}

/** @brief No task switch from here on: Windows ends (ExitKernel). */
void task_no_switch(void)
{
    in_sched = 1;
}

void task_boot_tdb_end(void)
{
    u16 t = boot_tdb;
    if (!t)
        return;
    if (dos_owner_task == t)
        dos_owner_task = 0;
    if (cur_task == t) {
        cur_task = 0;
        cur_pdb = 0;
    }
    boot_tdb = 0;
    GlobalFree(t);
    thhook_sync();
}

/* ---- SetSigHandler (KERNEL.140; Schulman, Undocumented Windows ch. 5,
   DoSignal: the handler is at TDB 26h, the default one a RETF in KERNEL).
   TK38 (3.1): SetSigHandler(proc, lpOldProc, lpOldType, type, 1) returns
   0, stores the old handler and type, and puts the type at TDB 24h and
   the handler at 26h; a task starts with type 0 and KERNEL's default
   handler; a NULL handler puts the default one back. UNVERIFIED: the
   fifth argument (1 in every call seen), and what the default handler
   pops (w16: nothing, a plain RETF as Schulman says). ---- */
#define TDB_SIGTYPE     0x24
#define TDB_SIGPROC     0x26
extern void __far sig_default(void);
#pragma aux sig_default "*"

void sig_default_set(u16 t)
{
    TW(t, TDB_SIGTYPE) = 0;
    *(u32 FAR *)MK_FP(t, TDB_SIGPROC) = (u32)(void __far *)sig_default;
}

u16 KAPI SetSigHandler(u32 proc, u32 FAR *old, u16 FAR *oldtype, u16 type, u16 one)
{
    u16 t = cur_task;
    (void)one;
    if (!t)
        return 0;
    if (old)
        *old = *(u32 FAR *)MK_FP(t, TDB_SIGPROC);
    if (oldtype)
        *oldtype = TW(t, TDB_SIGTYPE);
    if (!proc)
        proc = (u32)(void __far *)sig_default;
    *(u32 FAR *)MK_FP(t, TDB_SIGPROC) = proc;
    TW(t, TDB_SIGTYPE) = type;
    return 0;
}

/* ---- signals to USER ----
   Pietrek (ch. 3, ExitCall; Schulman, SetTaskSignalProc): when a task
   ends, KERNEL first calls the task's signal procedure (TDB 2Ah, which
   USER's InitApp sets to its SignalProc) with code 20h, on the task's
   stack, before freeing anything; USER then destroys the task's windows,
   queue and the like (AppExit). A DLL that is loaded or freed while USER
   is there gets USER's SignalProc (USER.314) called directly with 40h or
   80h and the hModule. Observed on 3.1 (TK32, a task that ends with
   INT 21h AX=4C00h): BX = 20h, DI = the third argument = 4C00h (the AX
   of the exit call), hInstance = the task's, hQueue = its queue.
   UNVERIFIED: the order relative to a DLL's initialisation and WEP. */
extern u16 __cdecl sig_call(u32 proc, u16 h, u16 code, u16 di, u16 ds, u16 q);
void KAPI ExitKernel(u16 code);         /* kmisc.c */

void __cdecl task_signal_exit(u16 ax)
{
    u16 t = cur_task;
    u32 p;
    taskx FAR *x;
    if (!t || (boot_tdb && t == boot_tdb))
        return;
    if (t == exiting_task) {
        /* ended again from inside its end: a WEP returns (as for its
           fault), anything else finishes the first end (task_exit_c) */
        if (wep_ss && wep_task == t)
            fault_wep_go();
        return;
    }
    th_task_exit(ax);                   /* toolhelp.c: 62h, BL = AL */
    /* the last task: Windows ends through USER's ExitWindows, called
       here, before the task's signal procedure, on its stack (Pietrek,
       ch. 3, ExitCall: "if (Num_Tasks == 0) ... PExitProc()", ExitKernel
       should it return). Observed (tests/apps/tk55.c, a shell that ends
       at once with exit code 5, Microsoft's USER): on 3.1 WIN's
       ERRORLEVEL is 0 and the screen is back in mode 3 (the display's
       Disable through ExitWindows); w16 ended with 5 in mode 12h */
    if (num_tasks == 1) {
        module FAR *u = module_find("USER");
        u16 sel, off;
        int is_const;
        if (u && module_entry(u, 7, &sel, &off, &is_const) && !is_const) {
            typedef u16 (__far __pascal *ewproc)(u32 rc, u16 reserved);
            ((ewproc)(((u32)sel << 16) | off))(0, 0);
            ExitKernel(0);
        }
    }
    if (TW(t, TDB_QUEUE))               /* a program USER knows (InitApp) */
        kmisc_app_exit(t);
    p = *(u32 FAR *)MK_FP(t, 0x2A);
    if (!p)
        return;
    *(u32 FAR *)MK_FP(t, 0x2A) = 0;     /* once */
    x = tx_of(t);
    sig_call(p, t, 0x20, ax, x ? x->dg_hnd : 0, TW(t, TDB_QUEUE));
}

void module_signal(u16 hmod, u16 code)
{
    module FAR *u = module_find("USER");
    u16 sel, off;
    int is_const;
    if (!u || u->ne_sel == hmod || !module_entry(u, 314, &sel, &off, &is_const) || is_const)
        return;
    sig_call(((u32)sel << 16) | off, hmod, code, 0, 0, 0);
}

/* SetPriority (KERNEL.32): Schulman: the priority byte at TDB 08h, the
   task list sorted by it. Observed on 3.1 (tests/apps/tk50.c): the low
   byte of the second argument is added to the priority in 8 bits (10 +
   7Fh wraps to -119), the sum is clamped to -32..15 and returned
   (sign-extended in AX); 0 means the current task. Changes BX, CX, DX
   and ES on 3.1. UNVERIFIED: a handle that is not a task (3.1 returned 1
   for the program's DS and 1; w16 returns 0 and changes nothing). */
u16 KAPI KSetPriority(u16 htask, u16 delta)
{
    u16 t = htask ? task_of(htask) : cur_task;
    signed char p;
    if (!t)
        return 0;
    p = (signed char)(u8)(TB(t, TDB_PRIO) + (u8)delta);
    if (p < -32)
        p = -32;
    if (p > 15)
        p = 15;
    TB(t, TDB_PRIO) = (u8)p;
    list_unlink(t);
    list_insert(t);
    return (u16)(int)p;
}
