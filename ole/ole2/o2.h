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
#define E_BADEXTENSION  0x800401E6L
#define E_CANTOPENFILE  0x800401EAL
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

#define ADDREF(p)       ((p)->v->AddRef(p))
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

/* ---- help.c: streams read and written whole ---- */
HRES stm_read(STM FAR *s, void FAR *p, DWORD n);
HRES stm_write(STM FAR *s, const void FAR *p, DWORD n);
HRES FAR PASCAL READCLASSSTM(STM FAR *, GUID FAR *);
HRES FAR PASCAL WRITECLASSSTM(STM FAR *, RGUID);
HRES FAR PASCAL OLEGETAUTOCONVERT(RGUID, GUID FAR *);

#endif
