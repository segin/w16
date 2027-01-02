/**
 * @file o2.h
 * @brief w16's OLE2.DLL (ARCHITECTURE.md 16.16): what its parts share.
 *
 * Exported functions are FAR PASCAL and load the library's data segment;
 * interfaces' methods are FAR __cdecl. Objects are in the memory of the task
 * that has them; only what tasks share is in shared memory.
 */
#ifndef W16_O2_H
#define W16_O2_H

#include <windows.h>
#include <shellapi.h>

#undef API
#define API     FAR PASCAL __loadds
#define METHOD  FAR __cdecl __loadds
#include "../ifs.h"

#define OK              0x00000000L
#define NO              0x00000001L     /* S_FALSE */
#define E_NOTIMPL       0x80000001L
#define E_MEMORY        0x80000002L
#define E_ARG           0x80000003L
#define E_NOIFACE       0x80000004L
#define E_FAIL          0x80000008L
#define E_FUNCTION      0x80030001L
#define E_NOTFOUND      0x80030002L
#define E_READFAULT     0x8003001EL
#define E_EXISTS        0x80030050L
#define E_WRONGCOMPOBJ  0x8004000EL
#define E_CLIPFORMAT    0x8004006AL
#define E_NOKEY         0x80040152L     /* REGDB_E_KEYMISSING */
#define E_NOCLASS       0x80040154L     /* REGDB_E_CLASSNOTREG */
#define S_REDUCED       0x000401E2L     /* MK_S_REDUCED_TO_SELF */
#define S_ME            0x000401E4L     /* MK_S_ME, _HIM, _US: which of two is the whole prefix */
#define S_HIM           0x000401E5L
#define S_US            0x000401E6L
#define S_REGISTERED    0x000401E7L     /* MK_S_MONIKERALREADYREGISTERED */
#define E_NEEDGENERIC   0x800401E2L
#define E_UNAVAILABLE   0x800401E3L
#define E_SYNTAX        0x800401E4L
#define E_NOOBJECT      0x800401E5L
#define E_BADEXTENSION  0x800401E6L
#define E_INTERMEDIATE  0x800401E7L     /* the server has no IPersistFile */
#define E_NOTBINDABLE   0x800401E8L
#define E_NOTBOUND      0x800401E9L
#define E_CANTOPENFILE  0x800401EAL
#define E_NOINVERSE     0x800401ECL
#define E_NOSTORAGE     0x800401EDL
#define E_NOPREFIX      0x800401EEL
#define E_UNEXPECTED    0x8000FFFFL
#define S_MACFORMAT     0x00040002L     /* OLE_S_MAC_CLIPFORMAT */
#define BAD(h)          ((long)(h) < 0)
#define TRY(x)          do { HRES h_ = (x); if (BAD(h_)) return h_; } while (0)

#define CTX_TASK        1L
#define M_RWX           0x12L           /* to read and write, for us alone */

/* ---- interfaces besides ifs.h's ---- */
struct PSTM;                            /* IPersistStream */
typedef struct PSTM { const struct {
    UNKNOWN_METHODS(struct PSTM)
    HRES (CALLEE *GetClassID)(struct PSTM FAR *, GUID FAR *);
    HRES (CALLEE *IsDirty)(struct PSTM FAR *);
    HRES (CALLEE *Load)(struct PSTM FAR *, STM FAR *);
    HRES (CALLEE *Save)(struct PSTM FAR *, STM FAR *, BOOL);
    HRES (CALLEE *GetSizeMax)(struct PSTM FAR *, DWORD FAR *);
} FAR *v; } PSTM;

struct IMON;
struct ROT;
struct BC;
typedef struct ENUMMON { const struct { /* IEnumMoniker */
    UNKNOWN_METHODS(struct ENUMMON)
    HRES (CALLEE *Next)(struct ENUMMON FAR *, DWORD, struct IMON FAR * FAR *, DWORD FAR *);
    HRES (CALLEE *Skip)(struct ENUMMON FAR *, DWORD);
    HRES (CALLEE *Reset)(struct ENUMMON FAR *);
    HRES (CALLEE *Clone)(struct ENUMMON FAR *, struct ENUMMON FAR * FAR *);
} FAR *v; } ENUMMON;
typedef struct BINDOPTS { DWORD size, flags, mode, deadline; } BINDOPTS;
typedef struct BC { const struct {      /* IBindCtx */
    UNKNOWN_METHODS(struct BC)
    HRES (CALLEE *RegisterObjectBound)(struct BC FAR *, UNK FAR *);
    HRES (CALLEE *RevokeObjectBound)(struct BC FAR *, UNK FAR *);
    HRES (CALLEE *ReleaseBoundObjects)(struct BC FAR *);
    HRES (CALLEE *SetBindOptions)(struct BC FAR *, BINDOPTS FAR *);
    HRES (CALLEE *GetBindOptions)(struct BC FAR *, BINDOPTS FAR *);
    HRES (CALLEE *GetRunningObjectTable)(struct BC FAR *, struct ROT FAR * FAR *);
    HRES (CALLEE *RegisterObjectParam)(struct BC FAR *, LPCSTR, UNK FAR *);
    HRES (CALLEE *GetObjectParam)(struct BC FAR *, LPCSTR, UNK FAR * FAR *);
    HRES (CALLEE *EnumObjectParam)(struct BC FAR *, void FAR * FAR *);
    HRES (CALLEE *RevokeObjectParam)(struct BC FAR *, LPCSTR);
} FAR *v; } BC;
typedef struct ROT { const struct {     /* IRunningObjectTable */
    UNKNOWN_METHODS(struct ROT)
    HRES (CALLEE *Register)(struct ROT FAR *, DWORD, UNK FAR *, struct IMON FAR *, DWORD FAR *);
    HRES (CALLEE *Revoke)(struct ROT FAR *, DWORD);
    HRES (CALLEE *IsRunning)(struct ROT FAR *, struct IMON FAR *);
    HRES (CALLEE *GetObject)(struct ROT FAR *, struct IMON FAR *, UNK FAR * FAR *);
    HRES (CALLEE *NoteChangeTime)(struct ROT FAR *, DWORD, const DWORD FAR *);
    HRES (CALLEE *GetTimeOfLastChange)(struct ROT FAR *, struct IMON FAR *, DWORD FAR *);
    HRES (CALLEE *EnumRunning)(struct ROT FAR *, ENUMMON FAR * FAR *);
} FAR *v; } ROT;
typedef struct IMON { const struct {    /* IMoniker */
    UNKNOWN_METHODS(struct IMON)
    HRES (CALLEE *GetClassID)(struct IMON FAR *, GUID FAR *);
    HRES (CALLEE *IsDirty)(struct IMON FAR *);
    HRES (CALLEE *Load)(struct IMON FAR *, STM FAR *);
    HRES (CALLEE *Save)(struct IMON FAR *, STM FAR *, BOOL);
    HRES (CALLEE *GetSizeMax)(struct IMON FAR *, DWORD FAR *);
    HRES (CALLEE *BindToObject)(struct IMON FAR *, BC FAR *, struct IMON FAR *, RGUID, void FAR * FAR *);
    HRES (CALLEE *BindToStorage)(struct IMON FAR *, BC FAR *, struct IMON FAR *, RGUID, void FAR * FAR *);
    HRES (CALLEE *Reduce)(struct IMON FAR *, BC FAR *, DWORD, struct IMON FAR * FAR *, struct IMON FAR * FAR *);
    HRES (CALLEE *ComposeWith)(struct IMON FAR *, struct IMON FAR *, BOOL, struct IMON FAR * FAR *);
    HRES (CALLEE *Enum)(struct IMON FAR *, BOOL, ENUMMON FAR * FAR *);
    HRES (CALLEE *IsEqual)(struct IMON FAR *, struct IMON FAR *);
    HRES (CALLEE *Hash)(struct IMON FAR *, DWORD FAR *);
    HRES (CALLEE *IsRunning)(struct IMON FAR *, BC FAR *, struct IMON FAR *, struct IMON FAR *);
    HRES (CALLEE *GetTimeOfLastChange)(struct IMON FAR *, BC FAR *, struct IMON FAR *, DWORD FAR *);
    HRES (CALLEE *Inverse)(struct IMON FAR *, struct IMON FAR * FAR *);
    HRES (CALLEE *CommonPrefixWith)(struct IMON FAR *, struct IMON FAR *, struct IMON FAR * FAR *);
    HRES (CALLEE *RelativePathTo)(struct IMON FAR *, struct IMON FAR *, struct IMON FAR * FAR *);
    HRES (CALLEE *GetDisplayName)(struct IMON FAR *, BC FAR *, struct IMON FAR *, LPSTR FAR *);
    HRES (CALLEE *ParseDisplayName)(struct IMON FAR *, BC FAR *, struct IMON FAR *, LPCSTR, DWORD FAR *, struct IMON FAR * FAR *);
    HRES (CALLEE *IsSystemMoniker)(struct IMON FAR *, DWORD FAR *);
} FAR *v; } IMON;
typedef struct PFILE { const struct {   /* IPersistFile */
    UNKNOWN_METHODS(struct PFILE)
    HRES (CALLEE *GetClassID)(struct PFILE FAR *, GUID FAR *);
    HRES (CALLEE *IsDirty)(struct PFILE FAR *);
    HRES (CALLEE *Load)(struct PFILE FAR *, LPCSTR, DWORD mode);
} FAR *v; } PFILE;
typedef struct FACT { const struct {    /* IClassFactory */
    UNKNOWN_METHODS(struct FACT)
    HRES (CALLEE *CreateInstance)(struct FACT FAR *, UNK FAR *, RGUID, void FAR * FAR *);
} FAR *v; } FACT;
typedef struct CONT { const struct {    /* IParseDisplayName, IOleContainer, IOleItemContainer */
    UNKNOWN_METHODS(struct CONT)
    HRES (CALLEE *ParseDisplayName)(struct CONT FAR *, BC FAR *, LPCSTR, DWORD FAR *, IMON FAR * FAR *);
    HRES (CALLEE *EnumObjects)(struct CONT FAR *, DWORD, void FAR * FAR *);
    HRES (CALLEE *LockContainer)(struct CONT FAR *, BOOL);
    HRES (CALLEE *GetObject)(struct CONT FAR *, LPCSTR item, DWORD speed, BC FAR *, RGUID, void FAR * FAR *);
    HRES (CALLEE *GetObjectStorage)(struct CONT FAR *, LPCSTR item, BC FAR *, RGUID, void FAR * FAR *);
    HRES (CALLEE *IsRunning)(struct CONT FAR *, LPCSTR item);
} FAR *v; } CONT;

/* (they take their argument twice: no ++ or -- in it) */
#define ADDREF(p)       (((UNK FAR *)(p))->v->AddRef((UNK FAR *)(p)))
#define RELEASE(p)      ((p)->v->Release(p))
#define QUERY(p, i, pp) ((p)->v->QueryInterface(p, i, (void FAR * FAR *)(pp)))

/* ---- COMPOBJ.DLL's, STORAGE.DLL's ---- */
#pragma pack(push, 1)
typedef struct ETASK {                  /* a task's record there */
    DWORD id, inits;
    DWORD oleinits;                     /* OleInitialize's count: ours */
    BYTE  rest[50];
} ETASK;
#pragma pack(pop)
DWORD FAR PASCAL COBUILDVERSION(void);
HRES FAR PASCAL COINITIALIZE(MALLOC_ FAR *);
void FAR PASCAL COUNINITIALIZE(void);
HRES FAR PASCAL COGETMALLOC(DWORD, MALLOC_ FAR * FAR *);
HRES FAR PASCAL COCREATEINSTANCE(RGUID, UNK FAR *, DWORD, RGUID, void FAR * FAR *);
HRES FAR PASCAL CLSIDFROMSTRING(LPCSTR, GUID FAR *);
HRES FAR PASCAL STRINGFROMCLSID(RGUID, LPSTR FAR *);
HRES FAR PASCAL PROGIDFROMCLSID(RGUID, LPSTR FAR *);
BOOL FAR PASCAL ISVALIDINTERFACE(const void FAR *);
BOOL FAR PASCAL ISVALIDIID(RGUID);
HRES FAR PASCAL COGETTREATASCLASS(RGUID, GUID FAR *);
HRES FAR PASCAL COGETCLASSEXT(LPCSTR, GUID FAR *);
BOOL FAR PASCAL LOOKUPETASK(HTASK FAR *, ETASK FAR *);
BOOL FAR PASCAL SETETASK(HTASK, ETASK FAR *);
void FAR *FAR PASCAL COMEMALLOC(DWORD cb, DWORD ctx, const void FAR *);
void FAR PASCAL COMEMFREE(void FAR *, DWORD ctx);
HRES FAR PASCAL STGOPENSTORAGE(LPCSTR, STG FAR *, DWORD, SNBP, DWORD, STG FAR * FAR *);

HRES FAR PASCAL COGETCLASSOBJECT(RGUID, DWORD, void FAR *, RGUID, void FAR * FAR *);
HRES FAR PASCAL COMARSHALINTERFACE(STM FAR *, RGUID, UNK FAR *, DWORD, void FAR *, DWORD);
HRES FAR PASCAL COUNMARSHALINTERFACE(STM FAR *, RGUID, void FAR * FAR *);
HRES FAR PASCAL CORELEASEMARSHALDATA(STM FAR *);
HRES FAR PASCAL CLSIDFROMPROGID(LPCSTR, GUID FAR *);
HRES FAR PASCAL COFILETIMENOW(DWORD FAR *);
BOOL FAR PASCAL CODOSDATETIMETOFILETIME(WORD date, WORD time, DWORD FAR *);

/* ---- entry.asm ---- */
WORD __cdecl FAR dos_dir(WORD drive, LPSTR buf);        /* 1 = A:; 0 or DOS's error */
WORD __cdecl FAR dos_drive(void);                       /* 0 = A: */
WORD __cdecl FAR dos_filetime(WORD h, WORD FAR *date, WORD FAR *time);

/* ---- main.c ---- */
extern HINSTANCE o2_inst;
extern const GUID guid_null, iid_unknown, iid_factory, iid_marshal, iid_lockbytes, iid_storage, iid_stream, iid_pstream;
int  same_guid(RGUID a, RGUID b);
void FAR *task_new(WORD n);             /* zeroed */
void task_free(void FAR *p);
#define VALID(p)        ((p) && ISVALIDINTERFACE(p))
#define WPTR(p, n)      ((p) && !IsBadWritePtr((void FAR *)(p), (UINT)(n)))
#define RPTR(p, n)      ((p) && !IsBadReadPtr((const void FAR *)(p), (UINT)(n)))
#define OUT0(pp)        do { if (!WPTR(pp, 4)) return E_ARG; *(pp) = 0; } while (0)

/* ---- mem.c ---- */
HRES reader_new(BOOL bytes, RGUID iid, void FAR * FAR *pp);     /* who reads packets of memory objects */

void FAR *FAR PASCAL CREATEMEMSTM(DWORD n, HGLOBAL FAR *ph);
void FAR *FAR PASCAL CLONEMEMSTM(HGLOBAL h);
void FAR PASCAL RELEASEMEMSTM(HGLOBAL FAR *ph, BOOL keep);

/* ---- moniker.c ---- */
extern const GUID iid_moniker, iid_parse;
HRES mk_create(DWORD clsid1, RGUID iid, void FAR * FAR *pp);    /* an empty one, by its class's first number */
HRES mk_save(IMON FAR *m, STM FAR *s);
HRES mk_load(STM FAR *s, IMON FAR * FAR *pp);
HRES enum_new(IMON FAR * FAR *m, WORD n, BOOL forward, ENUMMON FAR * FAR *pp);
HRES mk_compose(IMON FAR *a, IMON FAR *b, IMON FAR * FAR *pp);  /* either can be 0 */
HRES FAR PASCAL CREATEFILEMONIKER(LPCSTR, IMON FAR * FAR *);

/* ---- rot.c ---- */
BOOL rot_enter(void);                   /* a task begins with OLE */
void rot_leave(void);                   /* and ends */
HRES FAR PASCAL GETRUNNINGOBJECTTABLE(DWORD, ROT FAR * FAR *);

/* ---- help.c: streams read and written whole ---- */
HRES stm_read(STM FAR *s, void FAR *p, DWORD n);
HRES stm_write(STM FAR *s, const void FAR *p, DWORD n);
HRES FAR PASCAL READCLASSSTM(STM FAR *, GUID FAR *);
HRES FAR PASCAL WRITECLASSSTM(STM FAR *, RGUID);
HRES FAR PASCAL OLEGETAUTOCONVERT(RGUID, GUID FAR *);
void FAR PASCAL UPDATECLSID(GUID FAR *);
HRES FAR PASCAL GETCLASSFILE(LPCSTR, GUID FAR *);
HRES FAR PASCAL READSTRINGSTREAM(STM FAR *, LPSTR FAR *);
HRES FAR PASCAL WRITESTRINGSTREAM(STM FAR *, LPCSTR);

#endif
