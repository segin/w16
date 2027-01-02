/**
 * @file stg.h
 * @brief w16's STORAGE.DLL (ARCHITECTURE.md 16.15): what its parts for Windows
 *        share. What a compound file is is cfb.h's business.
 *
 * Exported functions are FAR PASCAL and load the library's data segment,
 * interfaces' methods are FAR __cdecl. All objects are in shared memory: a
 * storage given to another task is the same object there. Only its files are
 * each task's own (file.c).
 */
#ifndef W16_STG_H
#define W16_STG_H

#include <windows.h>
#include "cfb.h"

#undef API
#define API     FAR PASCAL __loadds
#define METHOD  FAR __cdecl __loadds
#define CALLEE  FAR __cdecl             /* a method of anybody's */

#define S_FALSE_        1uL
#define S_CONVERTED     0x00030200uL
#define E_NOIFACE       0x80000004uL
#define E_AGGREGATE     0x80040110uL
#define E_TOOMANY       0x80030004uL
#define E_HANDLE        0x80030006uL
#define E_POINTER       0x80030009uL
#define E_WRITEFAULT    0x8003001DuL
#define E_SHARE         0x80030020uL
#define E_LOCKED        0x80030021uL
#define E_PARAM         0x80030057uL
#define E_NAME          0x800300FCuL
#define E_UNKNOWN       0x800300FDuL
#define E_FLAG          0x800300FFuL
#define E_NOTCURRENT    0x80030101uL
#define E_REVERTED      0x80030102uL
#define E_NOSHARE       0x80030106uL
#define E_NOTFILE       0x80030107uL

#define M_ACCESS        3uL
#define M_WRITE         1uL
#define M_READWRITE     2uL
#define M_SHARE         0x70uL
#define M_EXCLUSIVE     0x10uL
#define M_DENYWRITE     0x20uL
#define M_DENYREAD      0x30uL
#define M_DENYNONE      0x40uL
#define M_CREATE        0x1000uL
#define M_TRANSACTED    0x10000uL
#define M_CONVERT       0x20000uL
#define M_PRIORITY      0x40000uL
#define M_DELETE        0x04000000uL

typedef struct GUID { u32 d1; u16 d2, d3; u8 d4[8]; } GUID;
typedef const GUID FAR *RGUID;
typedef struct STAT {
    char FAR *name;
    u32 type, size, sizehi, mtime[2], ctime[2], atime[2], mode, locks;
    GUID clsid;
    u32 bits, reserved;
} STAT;
typedef char FAR * FAR *SNBP;           /* names, 0 behind the last */

/* ---- others' interfaces, as far as they are called ---- */
struct UNK;
#define UNKNOWN_METHODS(T) \
    HR  (CALLEE *QueryInterface)(T FAR *, RGUID, void FAR * FAR *); \
    u32 (CALLEE *AddRef)(T FAR *); \
    u32 (CALLEE *Release)(T FAR *);
typedef struct UNK { const struct { UNKNOWN_METHODS(struct UNK) } FAR *v; } UNK;
typedef struct LB { const struct LBV FAR *v; } LB;
struct LBV {
    UNKNOWN_METHODS(struct LB)
    HR (CALLEE *ReadAt)(struct LB FAR *, u32 at, u32 hi, void FAR *, u32, u32 FAR *);
    HR (CALLEE *WriteAt)(struct LB FAR *, u32 at, u32 hi, const void FAR *, u32, u32 FAR *);
    HR (CALLEE *Flush)(struct LB FAR *);
    HR (CALLEE *SetSize)(struct LB FAR *, u32, u32 hi);
    HR (CALLEE *LockRegion)(struct LB FAR *, u32 at, u32 hi, u32 n, u32 nhi, u32 type);
    HR (CALLEE *UnlockRegion)(struct LB FAR *, u32 at, u32 hi, u32 n, u32 nhi, u32 type);
    HR (CALLEE *Stat)(struct LB FAR *, STAT FAR *, u32);
};
typedef struct STM { const struct STMV FAR *v; } STM;
struct STMV {
    UNKNOWN_METHODS(struct STM)
    HR (CALLEE *Read)(struct STM FAR *, void FAR *, u32, u32 FAR *);
    HR (CALLEE *Write)(struct STM FAR *, const void FAR *, u32, u32 FAR *);
    HR (CALLEE *Seek)(struct STM FAR *, u32, u32 hi, u32 from, u32 FAR *);
    HR (CALLEE *SetSize)(struct STM FAR *, u32, u32 hi);
    HR (CALLEE *CopyTo)(struct STM FAR *, struct STM FAR *, u32, u32 hi, u32 FAR *, u32 FAR *);
    HR (CALLEE *Commit)(struct STM FAR *, u32);
    HR (CALLEE *Revert)(struct STM FAR *);
    HR (CALLEE *LockRegion)(struct STM FAR *, u32, u32, u32, u32, u32);
    HR (CALLEE *UnlockRegion)(struct STM FAR *, u32, u32, u32, u32, u32);
    HR (CALLEE *Stat)(struct STM FAR *, STAT FAR *, u32);
    HR (CALLEE *Clone)(struct STM FAR *, struct STM FAR * FAR *);
};
typedef struct STG { const struct STGV FAR *v; } STG;
struct STGV {
    UNKNOWN_METHODS(struct STG)
    HR (CALLEE *CreateStream)(struct STG FAR *, const char FAR *, u32, u32, u32, STM FAR * FAR *);
    HR (CALLEE *OpenStream)(struct STG FAR *, const char FAR *, void FAR *, u32, u32, STM FAR * FAR *);
    HR (CALLEE *CreateStorage)(struct STG FAR *, const char FAR *, u32, u32, u32, struct STG FAR * FAR *);
    HR (CALLEE *OpenStorage)(struct STG FAR *, const char FAR *, struct STG FAR *, u32, SNBP, u32, struct STG FAR * FAR *);
    HR (CALLEE *CopyTo)(struct STG FAR *, u32, RGUID, SNBP, struct STG FAR *);
    HR (CALLEE *MoveElementTo)(struct STG FAR *, const char FAR *, struct STG FAR *, const char FAR *, u32);
    HR (CALLEE *Commit)(struct STG FAR *, u32);
    HR (CALLEE *Revert)(struct STG FAR *);
    HR (CALLEE *EnumElements)(struct STG FAR *, u32, void FAR *, u32, void FAR * FAR *);
    HR (CALLEE *DestroyElement)(struct STG FAR *, const char FAR *);
    HR (CALLEE *RenameElement)(struct STG FAR *, const char FAR *, const char FAR *);
    HR (CALLEE *SetElementTimes)(struct STG FAR *, const char FAR *, const u32 FAR *, const u32 FAR *, const u32 FAR *);
    HR (CALLEE *SetClass)(struct STG FAR *, RGUID);
    HR (CALLEE *SetStateBits)(struct STG FAR *, u32, u32);
    HR (CALLEE *Stat)(struct STG FAR *, STAT FAR *, u32);
};
typedef struct MALLOC_ { const struct {
    UNKNOWN_METHODS(struct MALLOC_)
    void FAR *(CALLEE *Alloc)(struct MALLOC_ FAR *, u32);
    void FAR *(CALLEE *Realloc)(struct MALLOC_ FAR *, void FAR *, u32);
    void (CALLEE *Free)(struct MALLOC_ FAR *, void FAR *);
} FAR *v; } MALLOC_;

/* COMPOBJ.DLL's */
HR   FAR PASCAL COGETMALLOC(u32, MALLOC_ FAR * FAR *);
HR   FAR PASCAL COCREATESTANDARDMALLOC(u32, MALLOC_ FAR * FAR *);
HR   FAR PASCAL COMARSHALINTERFACE(STM FAR *, RGUID, UNK FAR *, u32, void FAR *, u32);
HR   FAR PASCAL COUNMARSHALINTERFACE(STM FAR *, RGUID, void FAR * FAR *);
HR   FAR PASCAL CORELEASEMARSHALDATA(STM FAR *);
BOOL FAR PASCAL COFILETIMETODOSDATETIME(const u32 FAR *, WORD FAR *, WORD FAR *);
BOOL FAR PASCAL CODOSDATETIMETOFILETIME(WORD, WORD, u32 FAR *);

/* ---- entry.asm ---- */
WORD __cdecl FAR dos_lock(WORD unlock, WORD h, u32 at, u32 n);  /* DOS's error, 0 */
WORD __cdecl FAR dos_commit(WORD h);
void __cdecl FAR dos_now(WORD FAR *date, WORD FAR *time);
WORD __cdecl FAR dos_settime(WORD h, WORD date, WORD time);
WORD __cdecl FAR dos_isdevice(WORD h);

/* ---- file.c: what a compound file is on ---- */
struct use {                            /* a task's way to it */
    struct use FAR *next;
    HTASK task;
    HFILE h;
    LB FAR *lb;
    int refs;                           /* to the file's objects, that the task has */
    u8  first;                          /* who opened it: the locks are his */
};
#define F_MEMORY 0
#define F_PATH   1
#define F_LB     2
struct file {
    struct io io;
    u8  kind, temp, locks;              /* temp: deleted at the end; locks: can be locked */
    u8  held;                           /* which of its slot's four bytes, a bit each */
    int slot, prio;                     /* -1: none */
    WORD how;                           /* OpenFile's flags */
    u32 len, max;
    u8 FAR *mem;
    struct use FAR *uses;
    char path[144];
};
HR   file_open(const char FAR *name, u32 mode, int create, struct file FAR * FAR *out);
HR   file_lb(LB FAR *lb, struct file FAR * FAR *out);
HR   file_memory(struct file FAR * FAR *out);
HR   file_temp(u32 mode, struct file FAR * FAR *out);
HR   file_here(struct file FAR *f, LB FAR *lb);     /* this task uses it too */
void file_gone(struct file FAR *f);                 /* and does not any more */
void file_ref(struct file FAR *f, int n);           /* it has so many references more */
LB FAR *file_lock_bytes(struct file FAR *f);
HR   file_access(struct file FAR *f, u32 mode);     /* the locks of an opener */
HR   file_commit_lock(struct file FAR *f, int on);
void file_close(struct file FAR *f);
HR   file_copy(struct file FAR *from, struct file FAR *to);
HR   dos_error(WORD e);

/* ---- objects ---- */
struct root {                           /* an open compound file */
    struct file FAR *f, FAR *snap, FAR *sf;
    struct cfb FAR *c, FAR *sc;         /* the file's (or its copy's), the scratch one's */
    struct node FAR *top;
    u32 mode, sig;
};
#define K_STORAGE 1
#define K_STREAM  2
#define K_ENUM    3
struct node {                           /* an open element, or an enumerator */
    const void FAR *v, FAR *vroot, FAR *vmar;   /* its interfaces' tables */
    u32 magic, refs, mode, pos;
    struct node FAR *up, FAR *kids, FAR *next;
    struct root FAR *r;
    struct store FAR *s;                /* where what it has is: e there */
    eid e, outer;                       /* outer: the element, as its storage knows it */
    struct trans FAR *t;                /* its own changes, when transacted */
    u8  kind, dead, rd, wr, touched;
    char last[NAMELEN];                 /* an enumerator's: the last one given */
};
#define MAGIC 0x4B363153uL
#define LIVE(n) (!IsBadReadPtr(n, sizeof(struct node)) && (n)->magic == MAGIC)
#define OFFVROOT 4
#define OFFVMAR  8

struct node FAR *node_new(struct node FAR *up, struct root FAR *r, int kind, u32 mode);
void node_kill(struct node FAR *n);     /* STG_E_REVERTED from now on, and what is below */
void node_free(struct node FAR *n);
HR   node_trans(struct node FAR *n);    /* changes of its own from now on */
HR   node_query(struct node FAR *n, RGUID iid, void FAR * FAR *pp);
u32  node_addref(struct node FAR *n);
u32  node_release(struct node FAR *n);
u32  node_unref(struct node FAR *n, int mine);
void node_touch(struct node FAR *n);
HR   root_commit(struct root FAR *r, u32 flags);
void root_close(struct root FAR *r);
HR   root_scratch(struct root FAR *r);
HR   mode_check(u32 mode);
int  same_guid(RGUID a, RGUID b);
char FAR *task_string(const char FAR *s);       /* the caller's to free; 0: no memory */
HR   copy_lb(struct root FAR *r, STM FAR *to);

extern const struct STGV stg_v;
extern const struct STMV stm_v;
extern const void FAR *const root_v[], FAR *const mar_v[], FAR *const enum_v[];
extern const GUID iid_unknown, iid_marshal, iid_lockbytes, iid_storage, iid_stream, iid_root, iid_enum;
extern HINSTANCE stg_inst;

#define WPTR(p, n) ((p) && !IsBadWritePtr((void FAR *)(p), (UINT)(n)))
#define RPTR(p, n) ((p) && !IsBadReadPtr((const void FAR *)(p), (UINT)(n)))
#define OUT0(pp) do { if (!WPTR(pp, 4)) return E_POINTER; *(pp) = 0; } while (0)

#endif
