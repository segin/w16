/**
 * @file ifs.h
 * @brief w16's IFSMGR.386 (IFSMgr, device 0484h): Windows for Workgroups
 * 3.11's installable file system manager, w16's own (ARCHITECTURE.md
 * 12.52). What its parts share.
 *
 * ifsd.asm    the DDB, the services' table, entry points, dynamic links
 * main.c      start and end, the API, small things
 * serv.c      services: memory, waiting, events, time, texts, request blocks
 * mail.c      this computer's mailslots
 * net.c       providers, their volumes, network drives and printers
 * local.c     disks of the machine given to a local file system
 * name.c      names: drives, current directories, UNC names, devices
 * dos.c       DOS's tables; INT 21h
 * file.c      files, directories, searches: what a provider is asked
 * redir.c     INT 2Fh AH=11h: what DOS asks of a network for its own calls
 * print.c     INT 17h for a network printer
 */
#ifndef W16_IFS_H
#define W16_IFS_H

#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

/* DOS's errors */
#define E_FUNC      1
#define E_NOFILE    2
#define E_NOPATH    3
#define E_HANDLES   4
#define E_ACCESS    5
#define E_HANDLE    6
#define E_NOMEM     8
#define E_DRIVE     15
#define E_CURDIR    16
#define E_DEVICE    17
#define E_NOMORE    18
#define E_NOTSUPP   50
#define E_NOSERVER  53
#define E_DEVGONE   55
#define E_DEVTYPE   66
#define E_NOSHARE   67
#define E_ASSIGNED  85
#define E_PASSWORD  86
#define E_PARAM     87
#define E_TIMEOUT   121
#define E_LEVEL     124
#define E_THERE     183
#define E_MOREDATA  234
#define E_LONGMAIL  111                 /* a mailslot's message is longer than its program said */
#define E_NOUSE     2250
#define E_OPENFILES 2401

typedef struct ioreq ioreq;
typedef int (__cdecl *fsproc)(ioreq *);

#pragma pack(1)
/** @brief A request block, as Microsoft's IFSMGR and its providers fill it. */
struct ioreq {
    vu32 len;                           /* 00 bytes; attributes; a server's name's length */
    vu8 flags, user;                    /* 04 what is asked; 1 the program's user */
    vu16 sfn;                           /* 06 DOS's number of the file, FFh none */
    vu32 pid;                           /* 08 the program's PSP, its VM's number above */
    char *path;                         /* 0C */
    vu32 aux1;                          /* 10 */
    vu8 *data;                          /* 14 */
    vu16 options, error;                /* 18 */
    vu32 rh, fh;                        /* 1C the provider's volume, its file */
    vu32 pos, aux2;                     /* 24 */
    vu32 event;                         /* 2C */
    vu32 r30, size, tid, valid;         /* 30 what a volume query tells */
    vu32 r40, time;
    vu32 r48[13];
    vu32 file, vol, r84, provider;      /* 7C */
    vu32 ax, r90, vm, client;           /* 8C; its registers */
    vu32 r9c[27];
};                                      /* 108 */

/** @brief An event (services 15h to 17h): fn(event, request block). */
struct event {
    vu32 r0, handle, r8;
    void (__cdecl *fn)(struct event *e, ioreq *p);
    void *ctx;
    vu32 flags;                         /* EV_* */
};
#define EV_QUEUED   2                   /* handle is an event's, not a time-out's */
#define EV_VM       0x20                /* in the VM at r8, not the System VM */
#define EV_REQUEST  0x10                /* fn wants a request block: it may wait */

/** @brief A volume's procedures, as a provider hands them out. */
struct volprocs {
    vu32 head;                          /* 0D010314h */
    fsproc del, dir, attrib, flush, space, open, rename, search, query, disconnect, pipe, ioctl, param;
};
/** @brief A file's. */
struct fileprocs {
    vu32 head;                          /* 07010314h */
    fsproc seek, close, commit, lock, times, pipe, buffering;
};
#pragma pack()

/** @brief A volume: a provider's connection to a share. */
struct vol {
    struct vol *next;
    vu32 rh;                            /* the provider's number for it */
    struct volprocs *f;
    vu32 provider;
    vu8 type;                           /* VT_*, as the provider says */
    vu8 dead;                           /* being disconnected */
    vu8 named;                          /* connected without a drive (INT 21h AX=5F03h, no local name) */
    vu32 drives;                        /* drives and printers on it */
    vu32 files;                         /* open */
    vu32 pins;                          /* calls in it */
    vu8 local;                          /* a disk of the machine's (local.c) */
    vu8 through;                        /* and what is written goes to it at once */
    fsproc mount;                       /* who has it */
};
#define VT_ANY      0
#define VT_DISK     1
#define VT_PRINT    2
#define VT_COMM     3
#define VT_IPC      4

/** @brief A network drive or printer. */
struct local {
    struct vol *vol;                    /* 0: none */
    vu16 word;                          /* the program's own (CX of AX=5F03h) */
};
#define NDRIVE 26
#define NLPT 4
extern struct local drives[NDRIVE], printers[NLPT];

/** @brief An open file. */
struct file {
    struct file *next;
    struct vol *vol;
    vu32 fh;
    fsproc read, write;
    struct fileprocs *f;
    vu32 vm;                            /* its VM */
    vu8 *sft;                           /* DOS's entry for it, where any VM finds it; 0: none (a print job's) */
    vu16 sfn;
    vu8 drive;                          /* opened by: 0 to 25 a drive, D_UNC, D_LPT + n */
    vu8 dead;                           /* its drive was disconnected: closed at the provider */
    vu32 pins;
    vu32 end;                           /* a printer's: how much was written */
};
#define D_UNC   0x3E
#define D_LPT   0x40
extern struct file *files;

/** @brief A name taken apart (name.c). */
struct name {
    vu8 kind;                           /* N_* */
    vu8 drive;                          /* N_DRIVE; N_PRINTER: which (0 = LPT1) */
    vu8 wild;                           /* ? in its last part */
    vu8 isdir;                          /* ends at the root */
    char text[260];                     /* \DIR\NAME.EXT, "" the root; \\SERVER\SHARE\DIR\NAME.EXT */
    vu32 last;                          /* N_DEVICE: where its last part begins in the program's name */
    vu32 root;                          /* where in text a UNC name's share ends */
    vu32 own;                           /* N_UNC: a driver's own kind of name (service 2Bh): its
                                           provider, 0 none */
};
#define N_DOS       0                   /* DOS's affair: a local drive, a device, nothing */
#define N_DRIVE     1                   /* a network drive's */
#define N_UNC       2
#define N_PRINTER   3                   /* a network printer */
#define N_DEVICE    4                   /* a device of DOS's, on a network drive */

/** @brief What a call works with: a request block and room for names. */
struct call {
    ioreq r;                            /* first: a request block given back is a call */
    struct call *next;
    vu8 taken;
    struct client_regs *c;
    vu32 vm;
    struct vol *vol;
    vu32 failed;                        /* the error it ended with, 0 none */
    vu32 drive;                         /* where, for the user: 0 = A:, D_UNC */
    struct name a, b;
    vu32 procs[3];                      /* where an open puts the file's */
};

/** @brief DOS's tables (dos.c): real-mode addresses, segment << 16 | offset. */
struct dosinfo {
    vu32 ok;
    vu32 sda, lists, version;
    vu32 cds, lastdrive, cdslen;
    vu32 sft, sftlen;
    vu32 sattr, name1, name2;           /* in the SDA: a search's attributes, where its names are */
    vu32 xact, xmode;                   /* in the SDA: what INT 21h AH=6Ch is to do, how */
    vu32 mark;                          /* the address IFSHLP.SYS has for network drives and files */
    vu32 helper;                        /* IFSHLP.SYS is there */
};
extern struct dosinfo dos;
/* in the SDA */
#define SDA_LOCUS   0x03
#define SDA_ERROR   0x04
#define SDA_ACTION  0x06
#define SDA_CLASS   0x07
#define SDA_DTA     0x0C
#define SDA_PSP     0x10
#define SDA_DRIVE   0x16
#define SDA_USER    0x264               /* (4.00 on) where the program's registers are on its stack */

/* a drive's entry in DOS's table */
#define CDS_FLAGS   0x43
#define CDS_ID      0x49
#define CDS_USER    0x4D
#define CDS_END     0x4F
#define CDS_MARK    0x52
#define CDSF_NET    0x8000
#define CDSF_USED   0x4000
#define CDSF_JOIN   0x2000
#define CDSF_SUBST  0x1000
/* an open file's */
#define SF_REFS     0x00
#define SF_MODE     0x02
#define SF_ATTR     0x04
#define SF_FLAGS    0x05
#define SF_WHO      0x07                /* 1, 1: the network's */
#define SF_TIME     0x0D
#define SF_DATE     0x0F
#define SF_SIZE     0x11
#define SF_POS      0x15
#define SF_ID       0x19                /* our struct file */
#define SF_SFN      0x1D
#define SF_NAME     0x20
#define SF_VM       0x2F
#define SF_PSP      0x31
#define SF_MARK     0x37
#define SFF_NET     0x8000
#define SFF_CLEAN   0x40

/* the services linked to (ifsd.asm) */
void __cdecl vmm_get_cur_vm(struct vregs *r);
void __cdecl vmm_get_sys_vm(struct vregs *r);
void __cdecl vmm_reenter_count(struct vregs *r);
void __cdecl vmm_priority_event(struct vregs *r);
void __cdecl vmm_cancel_event(struct vregs *r);
void __cdecl vmm_map_flat(struct vregs *r);
void __cdecl vmm_enable_ints(struct vregs *r);
void __cdecl vmm_begin_crit(struct vregs *r);
void __cdecl vmm_end_crit(struct vregs *r);
void __cdecl vmm_create_sem(struct vregs *r);
void __cdecl vmm_wait_sem(struct vregs *r);
void __cdecl vmm_signal_sem(struct vregs *r);
void __cdecl vmm_next_vm(struct vregs *r);
void __cdecl vmm_time_out(struct vregs *r);
void __cdecl vmm_cancel_time_out(struct vregs *r);
void __cdecl vmm_system_time(struct vregs *r);
void __cdecl vmm_hook_v86_int(struct vregs *r);
void __cdecl vmm_begin_nest_v86(struct vregs *r);
void __cdecl vmm_exec_int(struct vregs *r);
void __cdecl vmm_resume_exec(struct vregs *r);
void __cdecl vmm_end_nest(struct vregs *r);
void __cdecl vmm_save_client(struct vregs *r);
void __cdecl vmm_restore_client(struct vregs *r);
vu32 __cdecl vmm_temp_v86(vu32 n, vu32 flags);
vu32 __cdecl vmm_temp_v86_free(void);
void __cdecl vmm_profile_dec(struct vregs *r);
void __cdecl vmm_profile_bool(struct vregs *r);
void __cdecl vmm_profile_string(struct vregs *r);
vu32 __cdecl _HeapAllocate(vu32 n, vu32 flags);
vu32 __cdecl _HeapFree(vu32 p, vu32 flags);
vu32 __cdecl ifs_netfunction(ioreq *p, struct client_regs *c, vu32 provider);
extern vu32 p_int21, p_int2a, p_int2f, p_int17, p_timeout, p_event, p_nuke_vm, nuke_vm_prev;
void __cdecl vmm_version(struct vregs *r);
void __cdecl vmm_hook_service(struct vregs *r);

/* interrupts off, and back as they were */
vu32 cli_(void);
void sti_(vu32 f);
#pragma aux cli_ = "pushfd" "pop eax" "cli" value [eax] modify exact [eax];
#pragma aux sti_ = "push eax" "popfd" parm [eax] modify exact [];

/* main.c */
extern vu32 sys_vm;
extern vu32 ended;                      /* Windows is being left: nothing is ours any more */
extern vu32 printtime;                  /* seconds a print job of INT 17h waits for more */
extern vu32 debug;                      /* [IfsMgr] Debug */
void dbg(const char *s);
void dbgx(vu32 v);
void copy(void *d, const void *s, vu32 n);
void zero(void *d, vu32 n);
vu32 len(const char *s);
int same(const char *a, const char *b);
char up(char c);
vu32 cur_vm(void);
#define R16(p) (*(vu16 *)(p))           /* (for reading a const block, too) */
#define R32(p) (*(vu32 *)(p))
vu8 *low(vu32 vm, vu32 addr);           /* a real-mode address of a VM's */
vu32 __cdecl drive_info(vu32 drive, vu32 *out);

/* serv.c */
#define ANY_PROVIDER 0xFFFFFFFF
#define ERR_PROVIDER 0xFFFFFFFF
extern vu8 upcase_table[256];
void serv_start(void);
vu32 ticks(void);
void clock_set(vu32 t);
vu32 __cdecl net_time(vu32 *ms);
vu32 unix_time(vu32 y, vu32 m, vu32 d, vu32 secs);
vu32 __cdecl dos_time(void);
void *mem(vu32 n);                      /* zeroed, 0 none */
void memfree(void *p);
struct call *call_new(void);
void call_free(struct call *k);
vu32 __cdecl svc_block(void *key);
char *__cdecl svc_upper(char *s);
vu32 __cdecl svc_wakeup(void *key);
vu32 __cdecl svc_sched(struct event *e, vu32 ms);
vu32 __cdecl svc_queue(struct event *e);
vu32 __cdecl svc_kill(struct event *e);
void __cdecl svc_fillheap(void);
vu32 __cdecl svc_freereq(ioreq *p);
vu32 ask_fs(ioreq *p, fsproc proc);     /* a provider's procedure called, and waited for: DOS's error */

/* mail.c */
void mail_init(void);
int mail_call(struct call *k, vu32 al);  /* INT 21h AX=5F4Dh to 5F52h: 1 done */
void mail_process_end(vu32 vm, vu32 psp);       /* psp 0: the whole VM */

/* net.c */
extern vu32 nproviders;
struct vol *vol_mount(struct call *k, vu32 type, vu32 options, vu32 provider);
void vol_put(struct vol *v);            /* a call in it is over */
void vol_poll(void);                    /* volumes nobody uses are disconnected */
int net_call(struct call *k, vu32 al);  /* INT 21h AX=5Fxxh: 1 done, 0 not ours */
int net_machine(struct call *k, vu32 al);       /* AX=5Exxh */
void net_other(struct call *k, vu32 al);        /* the providers' network functions */
void net_end(vu32 provider);            /* all of a provider's gone; ANY_PROVIDER: all */
void net_new_vm(vu32 vm);
vu32 __cdecl svc_unmount(ioreq *p);     /* service 9 */
extern vu8 setup[NLPT][65];             /* setup strings, their lengths first */

/* local.c */
extern vu32 nlocal;                     /* drives a local file system has */
void local_init(void);
void local_start(void);
void local_end(void);
void local_flush(vu32 vm, struct client_regs *c);
void local_last(void);
int local_params(vu32 vm, vu32 drive, struct client_regs *c);
void local_cds(vu32 vm, vu32 drive);

/* name.c */
/** @brief Takes a name apart. @param psp_drive 1: a drive and directory it
 * does not name are the program's @param wild wildcards are allowed
 * @return DOS's error, 0 (also for N_DOS) */
vu32 name_parse(struct call *k, const char *s, struct name *n, int wild);
int name_lpt(const char *s);            /* LPT1 to LPT4, PRN, with : or not: 0 to 3; -1 */
char *pointer(struct call *k, vu32 seg, vu32 off);      /* the client's, where any VM finds it */

/* dos.c */
int dos_start(void);
void __cdecl dos_int21(struct vregs *r);
vu8 *cds_of(vu32 vm, vu32 drive);       /* 0: beyond LASTDRIVE */
vu8 *sft_of(vu32 vm, vu32 sfn);
struct file *file_of_sft(const vu8 *s);
struct file *file_of_handle(vu32 vm, vu32 h, vu8 **s);  /* the current program's */
vu32 handle_new(struct call *k, vu8 **s, vu32 *h);      /* a free handle and entry: 0 or DOS's error */
void handle_set(struct call *k, vu32 h, vu32 sfn);
vu32 sda_psp(vu32 vm);
void set_error(vu32 vm, vu32 e);        /* DOS's extended error */
int fail(struct call *k, vu32 e);       /* the call ends with an error; returns 1 */
int good(struct call *k);               /* without; returns 1 */
extern vu32 path_handler;               /* service 2Bh's, 0 none */
int __cdecl call_path(vu32 proc, vu32 *r);
int is_device(vu32 vm, const char *name8);      /* one of DOS's character devices, a name padded to 8 */
int v86_int(vu32 n, struct client_regs *c);     /* an interrupt in the current VM */

/* file.c */
vu32 file_open(struct call *k, struct name *n, vu32 mode, vu32 what, vu32 attr, vu8 *s, struct file **out, vu32 *did);
vu32 file_close(struct file *f, ioreq *p, int last);
void file_drop(struct file *f);         /* closed at the provider now, whoever has it open */
vu32 file_rw(struct call *k, struct file *f, vu8 *s, int writing, vu8 *d, vu32 *n);
void files_of_vm(vu32 vm);              /* the VM ends */
int file_call(struct call *k, vu32 ah); /* INT 21h: 1 done, 0 DOS's */
vu32 name_volume(struct call *k, struct name *n);       /* k->vol, k->r.path: 0 or DOS's error */
vu32 name_op(struct call *k, fsproc f);  /* then the volume is let go */
vu32 search_first(struct call *k, struct name *n, vu32 attr, vu8 *d);
vu32 search_next(struct call *k, vu8 *d);
int search_ours(vu32 vm, const vu8 *d);
void searches_end(struct vol *v);
vu32 search_age(struct vol *v);         /* ms since the last use of a search on it, -1 none */
void fill_request(struct call *k);

/* redir.c */
void __cdecl redir_int2f(struct vregs *r);

/* print.c */
void __cdecl print_int17(struct vregs *r);
void print_end(vu32 lpt);               /* its job is over */
void print_poll(void);
void print_process_end(vu32 vm);

#endif
