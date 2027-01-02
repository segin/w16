/**
 * @file ifs.h
 * @brief OLE 2's interfaces as w16's libraries call each other's (ole/storage,
 *        ole/ole2): the published order of methods, HRESULTs as DWORDs, 64-bit
 *        numbers as two.
 */
#ifndef W16_OLE_IFS_H
#define W16_OLE_IFS_H

typedef DWORD HRES;
#ifndef CALLEE
#define CALLEE  FAR __cdecl             /* a method of anybody's */
#endif

typedef struct GUID { DWORD d1; WORD d2, d3; BYTE d4[8]; } GUID;
typedef const GUID FAR *RGUID;
typedef struct STAT {
    char FAR *name;
    DWORD type, size, sizehi, mtime[2], ctime[2], atime[2], mode, locks;
    GUID clsid;
    DWORD bits, reserved;
} STAT;
typedef char FAR * FAR *SNBP;           /* names, 0 behind the last */

/* ---- others' interfaces, as far as they are called ---- */
struct UNK;
#define UNKNOWN_METHODS(T) \
    HRES  (CALLEE *QueryInterface)(T FAR *, RGUID, void FAR * FAR *); \
    DWORD (CALLEE *AddRef)(T FAR *); \
    DWORD (CALLEE *Release)(T FAR *);
typedef struct UNK { const struct { UNKNOWN_METHODS(struct UNK) } FAR *v; } UNK;
typedef struct LB { const struct LBV FAR *v; } LB;
struct LBV {
    UNKNOWN_METHODS(struct LB)
    HRES (CALLEE *ReadAt)(struct LB FAR *, DWORD at, DWORD hi, void FAR *, DWORD, DWORD FAR *);
    HRES (CALLEE *WriteAt)(struct LB FAR *, DWORD at, DWORD hi, const void FAR *, DWORD, DWORD FAR *);
    HRES (CALLEE *Flush)(struct LB FAR *);
    HRES (CALLEE *SetSize)(struct LB FAR *, DWORD, DWORD hi);
    HRES (CALLEE *LockRegion)(struct LB FAR *, DWORD at, DWORD hi, DWORD n, DWORD nhi, DWORD type);
    HRES (CALLEE *UnlockRegion)(struct LB FAR *, DWORD at, DWORD hi, DWORD n, DWORD nhi, DWORD type);
    HRES (CALLEE *Stat)(struct LB FAR *, STAT FAR *, DWORD);
};
typedef struct STM { const struct STMV FAR *v; } STM;
struct STMV {
    UNKNOWN_METHODS(struct STM)
    HRES (CALLEE *Read)(struct STM FAR *, void FAR *, DWORD, DWORD FAR *);
    HRES (CALLEE *Write)(struct STM FAR *, const void FAR *, DWORD, DWORD FAR *);
    HRES (CALLEE *Seek)(struct STM FAR *, DWORD, DWORD hi, DWORD from, DWORD FAR *);
    HRES (CALLEE *SetSize)(struct STM FAR *, DWORD, DWORD hi);
    HRES (CALLEE *CopyTo)(struct STM FAR *, struct STM FAR *, DWORD, DWORD hi, DWORD FAR *, DWORD FAR *);
    HRES (CALLEE *Commit)(struct STM FAR *, DWORD);
    HRES (CALLEE *Revert)(struct STM FAR *);
    HRES (CALLEE *LockRegion)(struct STM FAR *, DWORD, DWORD, DWORD, DWORD, DWORD);
    HRES (CALLEE *UnlockRegion)(struct STM FAR *, DWORD, DWORD, DWORD, DWORD, DWORD);
    HRES (CALLEE *Stat)(struct STM FAR *, STAT FAR *, DWORD);
    HRES (CALLEE *Clone)(struct STM FAR *, struct STM FAR * FAR *);
};
typedef struct STG { const struct STGV FAR *v; } STG;
struct STGV {
    UNKNOWN_METHODS(struct STG)
    HRES (CALLEE *CreateStream)(struct STG FAR *, const char FAR *, DWORD, DWORD, DWORD, STM FAR * FAR *);
    HRES (CALLEE *OpenStream)(struct STG FAR *, const char FAR *, void FAR *, DWORD, DWORD, STM FAR * FAR *);
    HRES (CALLEE *CreateStorage)(struct STG FAR *, const char FAR *, DWORD, DWORD, DWORD, struct STG FAR * FAR *);
    HRES (CALLEE *OpenStorage)(struct STG FAR *, const char FAR *, struct STG FAR *, DWORD, SNBP, DWORD, struct STG FAR * FAR *);
    HRES (CALLEE *CopyTo)(struct STG FAR *, DWORD, RGUID, SNBP, struct STG FAR *);
    HRES (CALLEE *MoveElementTo)(struct STG FAR *, const char FAR *, struct STG FAR *, const char FAR *, DWORD);
    HRES (CALLEE *Commit)(struct STG FAR *, DWORD);
    HRES (CALLEE *Revert)(struct STG FAR *);
    HRES (CALLEE *EnumElements)(struct STG FAR *, DWORD, void FAR *, DWORD, void FAR * FAR *);
    HRES (CALLEE *DestroyElement)(struct STG FAR *, const char FAR *);
    HRES (CALLEE *RenameElement)(struct STG FAR *, const char FAR *, const char FAR *);
    HRES (CALLEE *SetElementTimes)(struct STG FAR *, const char FAR *, const DWORD FAR *, const DWORD FAR *, const DWORD FAR *);
    HRES (CALLEE *SetClass)(struct STG FAR *, RGUID);
    HRES (CALLEE *SetStateBits)(struct STG FAR *, DWORD, DWORD);
    HRES (CALLEE *Stat)(struct STG FAR *, STAT FAR *, DWORD);
};
typedef struct MALLOC_ { const struct {
    UNKNOWN_METHODS(struct MALLOC_)
    void FAR *(CALLEE *Alloc)(struct MALLOC_ FAR *, DWORD);
    void FAR *(CALLEE *Realloc)(struct MALLOC_ FAR *, void FAR *, DWORD);
    void (CALLEE *Free)(struct MALLOC_ FAR *, void FAR *);
} FAR *v; } MALLOC_;

#endif
