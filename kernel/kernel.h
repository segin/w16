/*
 * kernel.h - internal declarations for the w16 KERNEL module.
 *
 * Build model: large model, SS != DS (-zu), 286 instructions, no C runtime.
 * Exported API functions use KAPI: far, Pascal calling convention, and
 * __loadds so DS is KERNEL's DGROUP regardless of the caller's DS.
 *
 * Details recalled from published descriptions but not yet checked against
 * real Windows 3.1 are marked "UNVERIFIED:" (grep for it).
 */
#ifndef W16_KERNEL_H
#define W16_KERNEL_H

#include "w16/types.h"
#include "w16/ne.h"
#include "regs.h"
#include "bootinfo.h"

#define FAR     __far
#define KAPI    __far __pascal __loadds
#define KAPI_ES __far __pascal __loadds __saveregs

/* The registers KERNEL's exports keep. Observed on Windows 3.1 (TK24,
   TK31): besides what any Pascal procedure keeps (SI, DI, BP, DS), they
   keep BX and CX in most cases and ES in some (KAPI_ES: those observed
   to), and Microsoft's own modules rely on it (Write after GetVersion,
   MOUSE.DRV after GetDOSEnvironment). Not ES in the others: GlobalFree,
   for one, must not give its caller back an ES holding the freed
   selector. kapi.h (tools/kapiprag.py, at build time) gives every KAPI
   and KAPI_ES function a convention that changes only AX, DX and ES, so
   the compiler saves BX and CX; __saveregs saves ES. Where 3.1 leaves
   something its callers use in CX (GlobalLock, the local heap: TK43),
   kentry.asm's export thunks set it. UNVERIFIED: the carry flag, which
   3.1 also keeps in some exports. */
#pragma aux kapi_conv "^" parm reverse routine [] value struct float struct caller [] modify [ax dx es]
#include "kapi.h"

#define NULL    ((void *)0)

/* On the way out of some exports 3.1 leaves ES = 0 (both kernels) and,
   KRNL386, FS = 0 (TK61 "live": LockSegment, UnlockSegment, GlobalFix,
   GlobalUnfix, GlobalPageLock, GlobalPageUnlock; FS also GlobalSize and
   GlobalFlags). KRNL386 C code never uses FS or GS (-zfp -zgp). */
void api_es0(void);
#pragma aux api_es0 = "push 0" "pop es" modify exact [es];
#ifdef KRNL386
void api_fs0(void);
#pragma aux api_fs0 = 0x6A 0x00 0x0F 0xA1 modify exact [];      /* push 0; pop fs */
void api_fsgs0(void);
#pragma aux api_fsgs0 = 0x6A 0x00 0x0F 0xA1 0x6A 0x00 0x0F 0xA9 modify exact [];
                                                /* push 0; pop fs; push 0; pop gs */
#else
#define api_fs0()
#define api_fsgs0()
#endif

#define MK_FP(s, o)  ((void __far *)(((u32)(u16)(s) << 16) | (u16)(o)))
#define FP_SEG(p)    ((u16)((u32)(void __far *)(p) >> 16))
#define FP_OFF(p)    ((u16)(u32)(void __far *)(p))

/* ---- asm helpers (kentry.asm) ---- */
extern int  __cdecl dos21(regs16 FAR *r);       /* returns carry */
extern int  __cdecl dpmi31(regs16 FAR *r);      /* returns carry */
extern void __cdecl task_switch(u16 FAR *save, u16 ss, u16 sp);
extern void __far task_tramp(void);
#pragma aux task_tramp "*"
extern int __cdecl seg_move(u16 sel, u16 tmp, u16 nwords, u32 newbase);  /* 0: DPMI refused the base */
extern void __cdecl kcopyw(u16 dsel, u16 ssel, u16 nwords);    /* :0 to :0 */
extern void __cdecl kzerow(u16 sel, u16 nwords);               /* sel:0 */
extern u16  __cdecl notify_call(u32 proc, u16 h);   /* DS = ES = SS */
extern void __far int21_handler(void);
extern void __far int3d_handler(void);
#pragma aux int3d_handler "*"
extern void __far unimpl_entry(void);
extern void __far trace_entry(void);
#pragma aux trace_entry "*"
#pragma aux int21_handler "*"           /* asm labels: no name decoration */
#pragma aux unimpl_entry "*"
extern u32  __cdecl old21;

/* ---- winboot.c ---- */
extern int winboot_active;
extern int winboot_done;         /* FinalUserInit called: USER up */
int  winboot_wanted(void);
u16  winboot(void);
void diag_load_start(const char FAR *name);
void diag_load_end(const char FAR *name, u16 rc);

/* ---- kmisc.c / kmisc2.c ---- */
u16  error_mode(void);
void file_error_box(const char FAR *name, const char *ext);
void cannot_find_box(const char FAR *name, const char *ext);  /* kmisc2.c: OF_PROMPT's box */

/* ---- fault.c ---- */
void fault_init(void);
u16  text_mode(void);                    /* 1: mode 3 was set */
void wd_start(u16 seconds);
void wd_progress(void);
void wd_stop(void);
void wd_summary(void);

/* ---- dosx.c ---- */
void dosx_init(void);

/* ---- util.c ---- */
void kmemset(void FAR *d, u8 v, u16 n);
void kmemcpy(void FAR *d, const void FAR *s, u16 n);
u16  kstrlen(const char FAR *s);
int  kstricmp(const char FAR *a, const char FAR *b);
int  kstrnicmp_p(const char FAR *a, const u8 FAR *pstr);  /* vs length-prefixed */
void kputs(const char FAR *s);
void kputs_out(const char FAR *s);      /* standard output, never the hook */
extern void (__far *kputs_hook)(const char FAR *s);    /* fault.c */
void kputhex(u16 v);
void kdbg(const char FAR *s);           /* util.c: w16's diagnostics */
void kdbg_file(const char FAR *s);
void kdbghex(u16 v);
void kdbg_init(const char FAR *path);
extern u16 win_screen;
void kputdec(u16 v);
void kexit_to_dos(u8 code);
void tasks_dos_release(void);           /* task.c: Windows ending with tasks */

/* ---- dpmi.c ---- */
extern u16 cpl;                 /* privilege level we run at */
extern u16 sel_inc;             /* selector increment (__AHINCR) */
extern u16 sel_shift;           /* log2(sel_inc) (__AHSHIFT) */
u16  dpmi_alloc_desc(u16 n);
void dpmi_free_desc(u16 sel);
int  dpmi_set_desc(u16 sel, u32 base, u32 limit, int code);
u32  dpmi_get_base(u16 sel);
u16  dpmi_seg_to_desc(u16 para);
int  dpmi_alloc_mem(u32 size, u32 *lin, u32 *handle);
int  dpmi_free_mem(u32 handle);
int  dpmi_resize_mem(u32 handle, u32 size, u32 *lin, u32 *newhandle);
u16  dpmi_cpu_type(void);
int  dpmi_get_ldt(u16 sel, u8 FAR *d);         /* 000Bh, 8 bytes */
int  dpmi_set_ldt(u16 sel, const u8 FAR *d);   /* 000Ch */
int  dpmi_set_limit(u16 sel, u32 limit);
int  dpmi_set_base(u16 sel, u32 base);
int  dpmi_set_rights(u16 sel, u16 rights);

/* ---- global.c ---- */
#define GMEM_FIXED          0x0000
#define GMEM_MOVEABLE       0x0002
#define GMEM_NOCOMPACT      0x0010
#define GMEM_NODISCARD      0x0020
#define GMEM_ZEROINIT       0x0040
#define GMEM_MODIFY         0x0080
#define GMEM_DISCARDABLE    0x0100
#define GMEM_NOT_BANKED     0x1000
#define GMEM_SHARE          0x2000
#define GMEM_NOTIFY         0x4000
#define GMEM_LOCKCOUNT      0x00FF
#define GMEM_DISCARDED      0x4000

#define GA_REQ_DGROUP       0x0004  /* galloc only: a DGROUP (GlobalFlags 0400h) */
#define GA_REQ_DISCCODE     0x0008  /* galloc only: discardable code */

void global_init(void);
u16  galloc(u16 flags, u32 size, u16 owner, u16 *sel_out); /* returns handle */
void KAPI FarSetOwner(u16 h, u16 owner);
u16  KAPI FarGetOwner(u16 h);
int  gset_code(u16 sel);                    /* make a block executable */
u32  gsize_of_sel(u16 sel);
int  gdiscarded(u16 sel);
u16  KAPI GlobalReAlloc(u16 h, u32 size, u16 flags);
u16  global_grow_heap(u16 h, u32 size);   /* global.c: a local heap grows */
u16  KAPI GlobalFree(u16 h);
u32  KAPI GlobalSize(u16 h);
u32  KAPI_ES GlobalHandle(u16 sel);
u16  galloc_dos(u32 size, u16 owner, u16 *seg);
u16  galias_code(u16 sel, u16 owner);
void gfree_owner(u16 owner);
u16  gowner(u16 h);
u16  KAPI GlobalFix(u16 h);
u16  KAPI GlobalFlags(u16 h);
u16  KAPI AllocCStoDSAlias(u16 sel);
u16  KAPI FreeSelector(u16 sel);
u16  KAPI GlobalUnfix(u16 h);

/* ---- local.c ---- */
int  local_init_task(u16 ds, u16 heap);

/* ---- module.c ---- */
#define DOS_PATHMAX     128     /* DOS: longest full path (TRUENAME buffer) */
#define MODNAME_MAX     8       /* NE: module names are at most 8 chars */

typedef struct modseg {
    u16 sel;                    /* selector of the segment */
    u16 hnd;                    /* its global handle */
} modseg;

/* One per loaded module, in its own global block, beside the module's
   in-memory module table (mdb.c), whose selector is the hModule; modules
   form a list (module_first, and offset 06h of the tables). seg[] has
   seg_count entries. */
typedef struct module {
    struct module FAR *next;
    u16  self;                  /* selector of this block */
    char name[MODNAME_MAX + 1]; /* module name, upper case */
    u16  ne_sel;                /* the module table; also the hModule */
    u16  nonres_sel;            /* non-resident name table, 0 if none */
    u16  ft_sel;                /* while loading: the file's NE tables */
    u16  flags;                 /* NE file header flags (NEF_*) */
    u16  seg_count;
    u16 dg_snap;                /* a program's DGROUP as loaded, for more
                                   instances (loader.c) */
    u16 walk;                   /* loader.c: counted in this usage walk */
    u16 dg_min;                 /* the DGROUP's minimum allocation in the
                                   file (the module table's includes the
                                   heap and the stack, as on 3.1) */
    u16 ending;                 /* loader.c: its WEP is running */
    u16 dg_snap_of;             /* the DGROUP selector dg_snap was taken
                                   from (its fixups name it) */
    u16 lib_ran;                /* loader.c: a DLL's initialisation ran
                                   (or it has none): its WEP may run */
    u16 rsrc_ready;             /* resource.c: its resource table's
                                   handles are KERNEL's (rsrc_init) */
    char path[DOS_PATHMAX];
    modseg seg[1];              /* seg_count entries */
} module;

/* ---- mdb.c: the in-memory module table ---- */
#define MDB_W(sel, off) (*(u16 FAR *)MK_FP((sel), (off)))
#define MDB_USAGE       0x02
#define MDB_ENTRY       0x04    /* in-memory entry table */
#define MDB_NEXT        0x06    /* next module table */
#define MDB_DGROUP      0x08    /* DGROUP's segment table entry */
#define MDB_LOADFILE    0x0A
#define MDB_SEGSIZE     10      /* segment table entry: file's 8 + handle */
#define MDBF_LOADED     0x0040  /* set on every module (observed) */
#define MDBF_WEP        0x4000  /* a DLL whose WEP is to be called */

#define NE_HDR(m)       ((ne_header FAR *)MK_FP((m)->ne_sel, 0))
#define MOD_USAGE(m)    MDB_W((m)->ne_sel, MDB_USAGE)
#define MOD_SEG(m, i)   ((ne_segment FAR *)MK_FP((m)->ne_sel, \
                             NE_HDR(m)->seg_off + MDB_SEGSIZE * (i)))
#define MOD_SEGHND(m, i) MDB_W((m)->ne_sel, NE_HDR(m)->seg_off + MDB_SEGSIZE * (i) + 8)
#define MOD_MODREF(m, i) MDB_W((m)->ne_sel, NE_HDR(m)->modref_off + 2 * (i))

u16 mdb_build(const u8 FAR *ft, const char FAR *path, u16 date, u16 time,
              int is_kernel);

extern module FAR *module_first;        /* KERNEL */
u16 sel_lim16(u16 sel);
void str_init(void);                    /* selector.c: kstr.asm's 386 flag */                 /* selector.c: limit, at most FFFFh */
void     module_register_kernel(const bootinfo FAR *bi);
module FAR *module_load_program(const char FAR *path, u16 *err);
module FAR *module_load_program_init(const char FAR *path, u16 *err, u16 *libinit);
module FAR *module_find(const char FAR *name);
module FAR *module_find_file(const char FAR *name);
module FAR *module_of(u16 h);
module FAR *module_of_exe(u16 h);    /* GetExePtr's: owners, tables a program made */
u16      module_instance(module FAR *m);
int      module_entry(module FAR *m, u16 ordinal, u16 *sel, u16 *off, int *is_const);
module FAR *mod_new(u16 seg_count);
void     mod_link(module FAR *m);
void     mod_unlink(module FAR *m);
void     mod_set_name(module FAR *m);
void     mod_set_path(module FAR *m, const char FAR *path);
int      mod_find_name(module FAR *m, const u8 FAR *pname, u16 *ordinal);
int      mod_find_resident(module FAR *m, const u8 FAR *pname, u16 *ordinal);
int      pstr_fits(const u8 FAR *p);   /* module.c: a counted string inside its segment */
int      mod_base_name(const char FAR *name, char *base);

/* ---- loader.c ---- */
void     loader_init(const char FAR *kernel_path);
u16      loader_read_nonres(module FAR *m);  /* a temporary copy, or 0 */
void     module_end_instance(module FAR *m, u16 dg_hnd, u16 dg_sel);
int      module_init_dll(u16 hmod);

/* ---- resource.c ---- */
void     rsrc_init(module FAR *m);      /* handlers, PRELOAD resources */
void     rsrc_free(module FAR *m);

/* far-call cs:ip as KERNEL calls a DLL's entry point (AX = 1, CX, DX =
   DS, SI = 0, DI, ES = 0, DS), with one Pascal word argument if nargs;
   returns AX (kentry.asm) */
extern u16 __cdecl mod_call(u16 cs, u16 ip, u16 ds, u16 cx, u16 di,
                            u16 nargs, u16 arg);

/* ---- procinst.c ---- */
void procinst_init_tdb(u16 t);

/* ---- thunk.c ---- */
void thunk_init(void);
int  thunk_make(const char FAR *mod, u16 ordinal, const u8 FAR *pname,
                u16 *sel, u16 *off);
void __cdecl unimpl_report(u16 index);
int  thunk_trace(const char FAR *mod, u16 ordinal, u16 *sel, u16 *off);
void trace_print(void);
int  trace_wanted(const char FAR *mod, u16 ordinal);   /* winboot.c */

/* ---- task.c ---- */
extern u16 cur_task, cur_pdb;           /* the running task (0: none) */
extern u16 dos_owner_task;              /* task whose DOS PSP/DTA/CWD is active */
extern u8  dos_nosync;                  /* non-zero: do not lazy-sync in INT 21h */
void __cdecl sync_dos_context(void);    /* kentry.asm: lazy DOS state switch */
u16  __cdecl task_of_handle(u16 h);   /* task.c: GetExePtr's ES */
u16  task_hmodule(u16 t);
u16  task_create(module FAR *m, u16 dg_sel, u16 dg_hnd, u16 hprev,
                 const u8 FAR *tail, const u16 FAR *show, u16 libinit);
void task_start(u16 t);
void task_set_env(u16 t, u16 env);
u16  task_boot(void);
u16  task_boot_tdb(void);               /* makes it */
int  task_is_boot(u16 t);
void task_no_switch(void);
void loader_exit_weps(void);
void module_signal(u16 hmod, u16 code);   /* USER's SignalProc: 40h, 80h */
void task_boot_tdb_end(void);
u16  task_pdb(void);                    /* the running task's PDB, or 0 */
module FAR *task_module(void);          /* the running task's, or NULL */
module FAR *task_module_of_sel(u16 sel);
u16  task_other_dgroup(module FAR *m, u16 not_hnd, u16 *sel);
u16  task_prev_instance(module FAR *m);
void __cdecl inittask_c(regs16 FAR *r);
void __cdecl task_exit_c(u16 code);
void KAPI OldYield(void);
void KAPI Yield(void);
u32  KAPI_ES GetCurrentTask(void);
u16  get_winflags(void);
/* ---- toolhelp.c: THHOOK and the notification hooks ---- */
void thhook_sync(void);
void kmisc_task_end(u16 t);              /* kmisc.c */
void kmisc_app_exit(u16 t);              /* kmisc.c: USER's AppExit's part */
u16 kernel_seg(u16 sel);                 /* module.c: KERNEL's segment n + 1 */
u16 kernel_seg_flags(u16 k);             /* module.c: its GlobalFlags */
void gadopt_kernel(void);                /* global*.c: KERNEL's code into the heap */
u16 kmisc_locked_task(void);             /* kmisc.c: LockCurrentTask's */
void thhook_set_shell(u16 hmod);
int  th_hooked(void);
void th_outstr(const char FAR *s);
void th_loadsegs(module FAR *m);
void th_startdll(module FAR *m, u16 cs, u16 ip);
void th_delmodule(module FAR *m);
void th_task_out(void);
void th_task_in(void);
void th_task_exit(u16 code);
void th_logerror(u16 err, void FAR *info);
void th_logparamerror(u16 err, void FAR *proc, void FAR *param);
u32  fatal_exit_hook(void);
void kernel_psp(int on);                /* task.c: KERNEL's PSP current (1)
                                           or the running task's again (0) */
#define WF_PMODE        0x0001
#define WF_CPU286       0x0002
#define WF_CPU386       0x0004
#define WF_CPU486       0x0008
#define WF_STANDARD     0x0010
#define WF_ENHANCED     0x0020
#define WF_80x87        0x0400
#define WF_PAGING       0x0800
extern u16 psp_sel;
#ifdef KRNL386
/* ---- k386c.c: KRNL386 in 386 Enhanced mode ---- */
extern u16 k386_enhanced;               /* running under WIN386 */
extern u16 k386_paging;                 /* with a paging file (WF_PAGING) */
void k386_init(void);
void k386_first_task(void);
extern u8 __cdecl k386_sane;            /* k386.asm: Reboot's sanity byte */
u16  gpage_lock(u16 h, int up);         /* global386.c: GlobalPageLock */
void thhook_seltab(u32 off, u16 len);   /* toolhelp.c: THHOOK 16h, 18h */
#endif

/* global.c: [w16] heapcheck=1, the heaps checked at each heap call and
   task switch (where: the API or event; caller: its CS:IP or 0) */
extern u16 heap_check_on;
extern u32 api_caller;
void heap_check(const char *where, u32 caller);
void local_heap_check(const char *where, u16 ds);
void heap_fail(const char *why, const char *where, u32 caller, u16 bad, u16 lseg, u16 lbad);

#endif
