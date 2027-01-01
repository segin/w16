/**
 * @file co.h
 * @brief w16's COMPOBJ.DLL, the component object model of 16-bit OLE 2
 *        (ARCHITECTURE.md 16.14): what its parts share.
 *
 * Exported functions are FAR PASCAL and load the library's data segment;
 * interfaces' methods are FAR __cdecl. The library runs on its callers'
 * stacks (SS is not DS).
 */
#ifndef CO_H
#define CO_H

#include <windows.h>
#include <shellapi.h>

#undef API
#define API     FAR PASCAL __loadds
#define METHOD  FAR __cdecl __loadds
#define CALLEE  FAR __cdecl             /* a method of anybody's */

typedef DWORD HRES;
typedef struct GUID {
    DWORD d1;
    WORD  d2, d3;
    BYTE  d4[8];
} GUID;
typedef const GUID FAR *RGUID;

/* ---- results ---- */
#define S_OK                    0x00000000L
#define S_FALSE                 0x00000001L
#define E_OUTOFMEMORY           0x80000002L
#define E_INVALIDARG            0x80000003L
#define E_NOINTERFACE           0x80000004L
#define E_FAIL                  0x80000008L
#define E_UNEXPECTED            0x8000FFFFL
#define CLASS_E_NOAGGREGATION   0x80040110L
#define REGDB_E_READREGDB       0x80040150L
#define REGDB_E_WRITEREGDB      0x80040151L
#define REGDB_E_CLASSNOTREG     0x80040154L
#define CO_E_NOTINITIALIZED     0x800401F0L
#define CO_E_CANTDETERMINECLASS 0x800401F2L
#define CO_E_CLASSSTRING        0x800401F3L
#define CO_E_IIDSTRING          0x800401F4L
#define CO_E_APPNOTFOUND        0x800401F5L
#define CO_E_DLLNOTFOUND        0x800401F8L
#define CO_E_ERRORINDLL         0x800401F9L
#define CO_E_WRONGOSFORAPP      0x800401FAL
#define CO_E_OBJNOTREG          0x800401FBL
#define CO_E_OBJISREG           0x800401FCL
#define CO_E_OBJNOTCONNECTED    0x800401FDL
#define CO_E_APPDIDNTREG        0x800401FEL
#define SUCCEEDED(h)            ((long)(h) >= 0)
#define SCODE_BITS              0x800FFFFFL     /* an HRES less its propagation count */

/* ---- where memory is from (MEMCTX_) ---- */
#define CTX_TASK        1L
#define CTX_SHARED      2L
#define CTX_SAME        0xFFFFFFFEL     /* as the object at hand */
#define CTX_UNKNOWN     0xFFFFFFFFL

/* ---- interfaces called or made here ---- */
struct UNK;
typedef struct UNKVTBL {
    HRES  (CALLEE *QueryInterface)(struct UNK FAR *, RGUID, void FAR * FAR *);
    DWORD (CALLEE *AddRef)(struct UNK FAR *);
    DWORD (CALLEE *Release)(struct UNK FAR *);
} UNKVTBL;
typedef struct UNK { const UNKVTBL FAR *v; } UNK;
typedef UNK FAR *LPUNK;
#define ADDREF(p)       ((p)->v->AddRef(p))
#define RELEASE(p)      ((p)->v->Release(p))

struct IMAL;
typedef struct IMALVTBL {
    HRES  (CALLEE *QueryInterface)(struct IMAL FAR *, RGUID, void FAR * FAR *);
    DWORD (CALLEE *AddRef)(struct IMAL FAR *);
    DWORD (CALLEE *Release)(struct IMAL FAR *);
    void FAR *(CALLEE *Alloc)(struct IMAL FAR *, DWORD);
    void FAR *(CALLEE *Realloc)(struct IMAL FAR *, void FAR *, DWORD);
    void  (CALLEE *Free)(struct IMAL FAR *, void FAR *);
    DWORD (CALLEE *GetSize)(struct IMAL FAR *, void FAR *);
    int   (CALLEE *DidAlloc)(struct IMAL FAR *, void FAR *);
    void  (CALLEE *HeapMinimize)(struct IMAL FAR *);
} IMALVTBL;
typedef struct IMAL { const IMALVTBL FAR *v; } IMAL;
typedef IMAL FAR *LPMAL;

struct FACTORY;
typedef struct FACTORYVTBL {
    HRES  (CALLEE *QueryInterface)(struct FACTORY FAR *, RGUID, void FAR * FAR *);
    DWORD (CALLEE *AddRef)(struct FACTORY FAR *);
    DWORD (CALLEE *Release)(struct FACTORY FAR *);
    HRES  (CALLEE *CreateInstance)(struct FACTORY FAR *, LPUNK, RGUID, void FAR * FAR *);
    HRES  (CALLEE *LockServer)(struct FACTORY FAR *, BOOL);
} FACTORYVTBL;
typedef struct FACTORY { const FACTORYVTBL FAR *v; } FACTORY;

struct STM;
typedef struct STMVTBL {
    HRES  (CALLEE *QueryInterface)(struct STM FAR *, RGUID, void FAR * FAR *);
    DWORD (CALLEE *AddRef)(struct STM FAR *);
    DWORD (CALLEE *Release)(struct STM FAR *);
    HRES  (CALLEE *Read)(struct STM FAR *, void FAR *, DWORD, DWORD FAR *);
    HRES  (CALLEE *Write)(struct STM FAR *, const void FAR *, DWORD, DWORD FAR *);
} STMVTBL;
typedef struct STM { const STMVTBL FAR *v; } STM;
typedef STM FAR *LPSTM;

/* ---- the two collection classes (coll.c), as OLE2.DLL holds them ---- */
#pragma pack(push, 1)
typedef struct ARR {
    BYTE FAR *data;
    WORD  cb;                   /* an element's size */
    int   n, max, grow;
    DWORD ctx;
} ARR;
typedef ARR FAR *LPARR;

typedef struct NODE {
    struct NODE FAR *next;
    WORD  bucket;
    BYTE  key[1];               /* the key, or KEYREF; then the value */
} NODE;
typedef struct KEYREF {
    BYTE FAR *p;
    WORD  cb;
} KEYREF;
typedef struct SLAB {
    struct SLAB FAR *next;
    WORD  max, used;
    BYTE  data[1];
} SLAB;
typedef WORD (FAR PASCAL *HASHFN)(const void FAR *, WORD);
typedef struct MAP {
    WORD  cbval, cbkey;         /* cbkey 0: keys of any length */
    WORD  cbin;                 /* a key's bytes in its node */
    NODE FAR * FAR *table;
    WORD  buckets;
    HASHFN hash;
    int   n;
    NODE FAR *free;
    SLAB FAR *slabs;
    int   block;                /* nodes in a slab */
    DWORD ctx;
} MAP;
typedef MAP FAR *LPMAP;

/* ---- a task's record (task.c); OLE2.DLL reads and writes oleinits ---- */
typedef struct LIBENT {
    HINSTANCE h;                /* 0: free */
    DWORD loads, autofree;
    FARPROC canunload;          /* DllCanUnloadNow, or NULL */
} LIBENT;
typedef struct LIBS {
    WORD n;
    LIBENT FAR *e;
} LIBS;
typedef struct RPC {            /* a task's calls to and from others */
    BYTE  r0[0x2E];
    LPUNK filter;               /* its IMessageFilter */
} RPC;
typedef struct ETASK {
    DWORD id;                   /* CoGetCurrentProcess */
    DWORD inits, oleinits, r0C;
    LPMAL task, shared;
    DWORD r18, r1C;
    LIBS FAR *libs;
    LPMAP servers, handlers;    /* class -> its class object in this task */
    LPARR shunks;
    RPC FAR *rpc;
    WORD  r34, r36, r38;
    LPUNK state;                /* CoSetState's */
} ETASK;
typedef ETASK FAR *LPETASK;

/* ---- a class object registered (class.c), as OLE2THK.DLL sees it ---- */
struct COHEAD;
typedef struct CONODE {
    struct CONODE FAR *next;
    struct COHEAD FAR *head;
    DWORD oid;                  /* 0: for its own task alone */
    LPUNK obj;
    DWORD clsctx;
    DWORD avail;
    HTASK task;
    DWORD notify;               /* a window told when it is revoked or taken */
    WORD  is16;                 /* 0: obj is a 32-bit one, never called here */
} CONODE;
typedef struct COHEAD {
    GUID  clsid;
    DWORD flags;
    WORD  r14;
    CONODE FAR *first;
    struct COHEAD FAR *next;    /* (w16's: behind what others know) */
} COHEAD;
#pragma pack(pop)
typedef CONODE FAR *LPCONODE;
typedef char etask_is_62[sizeof(ETASK) == 62 ? 1 : -1];
typedef char node_is_32[sizeof(CONODE) == 32 ? 1 : -1];
typedef char map_is_32[sizeof(MAP) == 32 && sizeof(ARR) == 16 ? 1 : -1];

/* ---- entry.asm ---- */
WORD __cdecl FAR seg_init(WORD seg, WORD from, WORD to);
WORD __cdecl FAR seg_alloc(WORD seg, WORD cb);
WORD __cdecl FAR seg_realloc(WORD seg, WORD h, WORD cb);
WORD __cdecl FAR seg_free(WORD seg, WORD h);
WORD __cdecl FAR seg_size(WORD seg, WORD h);
void __cdecl FAR mem_copy(void FAR *to, const void FAR *from, WORD n);
void __cdecl FAR mem_zero(void FAR *to, WORD n);
void __cdecl FAR dos_now(WORD FAR *w);  /* year month/day hour/minute second/hundredth */

/* ---- guid.c ---- */
extern const GUID FAR GUID_NULL, FAR IID_IUNKNOWN, FAR IID_ICLASSFACTORY, FAR IID_IMALLOC;
BOOL API ISVALIDINTERFACE(const void FAR *p);
BOOL API ISEQUALGUID(RGUID a, RGUID b);
int  API STRINGFROMGUID2(RGUID g, LPSTR s, int max);
BOOL API GUIDFROMSTRING(LPCSTR s, GUID FAR *g);
HRES API PROPAGATERESULT(HRES was, DWORD sc);
#define GUID_TEXT 39                    /* "{...}" and its NUL */
int mem_cmp(const void FAR *a, const void FAR *b, WORD n);

/* ---- task.c ---- */
extern HINSTANCE co_inst;
LPETASK task_rec(void);                 /* the current task's, or NULL */

/* ---- malloc.c ---- */
HRES API COGETMALLOC(DWORD ctx, LPMAL FAR *pp);
HRES API COCREATESTANDARDMALLOC(DWORD ctx, LPMAL FAR *pp);
void FAR *API COMEMALLOC(DWORD cb, DWORD ctx, const void FAR *same);
void API COMEMFREE(void FAR *p, DWORD ctx);
DWORD API COMEMCTXOF(const void FAR *p);
LPMAL shared_malloc(void);              /* not counted; NULL without memory */
void malloc_exit(void);

/* ---- coll.c ---- */
LPARR API ARR_MAKE(DWORD ctx, WORD cb, LPARR t);
void  API ARR_END(LPARR t);
BOOL  API ARR_SETATGROW(int i, const void FAR *v, LPARR t);
LPMAP API MAP_MAKE(DWORD ctx, WORD cbval, WORD cbkey, int block, HASHFN hash, WORD buckets, LPMAP t);
void  API MAP_REMOVEALL(LPMAP t);
BOOL  API MAP_LOOKUP(const void FAR *key, WORD cbkey, void FAR *val, LPMAP t);
BOOL  API MAP_SETAT(const void FAR *key, WORD cbkey, const void FAR *val, LPMAP t);
BOOL  API MAP_REMOVEKEY(const void FAR *key, WORD cbkey, LPMAP t);
DWORD API MAP_START(LPMAP t);
void  API MAP_NEXT(DWORD FAR *pos, void FAR *key, WORD FAR *cbkey, void FAR *val, LPMAP t);
WORD  API MKVDEFAULTHASHKEY(const void FAR *key, WORD cb);

/* ---- reg.c ---- */
HRES reg_error(LONG r);
HRES class_value(RGUID clsid, LPCSTR sub, LPSTR buf, WORD max);
HRES API COGETTREATASCLASS(RGUID was, GUID FAR *now);
BOOL API COISOLE1CLASS(RGUID c);

/* ---- class.c ---- */
void libs_free_all(LPETASK t);
void classes_flush(LPETASK t, BOOL all);
void classes_forget_task(HTASK t);
void API COFREEALLLIBRARIES(void);

/* ---- remote.c ---- */
HRES rem_register(LPUNK obj, DWORD FAR *oid);
void rem_revoke(LPUNK obj, DWORD oid);
HRES rem_connect(DWORD oid, RGUID iid, void FAR * FAR *pp);
void rem_end(LPETASK t);

#endif
