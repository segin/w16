/*
 * ole32i.h - w16's OLE32.DLL for its own Win32s (ARCHITECTURE.md 12.23a),
 * internal: Win32 OLE 2 over Microsoft's 16-bit OLE 2 (COMPOBJ, STORAGE,
 * OLE2), as Win32s's is.
 *
 * An interface crosses between the two worlds through a proxy:
 *   - P32, a Win32 object standing for a 16-bit interface: its vtable's
 *     methods (generated from ifaces.spec by tools/mkole32.py) convert
 *     the arguments and call the 16-bit object's;
 *   - P16, a 16-bit object standing for a Win32 interface (a twin): its
 *     16-bit vtable's entries are callback stubs whose handlers convert
 *     the arguments the other way and call the Win32 object's.
 * One proxy per (object, interface); each counts the references it holds
 * on the object it stands for, as many as were handed out through it.
 * 16-bit OLE 2's interface methods are cdecl (the last argument pushed
 * first, the caller removing them; its API functions are PASCAL): the
 * proxies call them with t32_callc, the twins' stubs are T32_CB_CDECL
 * (observed: OLE2's WriteClassStm called a twin's Write with its NULL
 * count first on the stack).
 * Strings are Unicode on the Win32 side, ANSI on the 16-bit side; memory
 * a callee allocates for its caller (strings, target devices) is copied
 * from one task allocator to the other.
 */
#ifndef OLE32I_H
#define OLE32I_H
#include "../common/thunk32.h"

typedef void (*FP)(void);

typedef struct IFDESC {
    const char *name;
    u8 iid[16];
    u32 n;                              /* methods */
    const FP *vt32;                     /* P32's vtable */
    const FP *h16;                      /* P16's handlers, method by method */
    const u8 *w16;                      /* their argument words (this included) */
    u32 vt16;                           /* P16's 16-bit vtable (made at first use) */
} IFDESC;

extern IFDESC *const ole_ifaces[];
extern const u32 ole_nifaces;
const IFDESC *if_by_iid(const void *iid);
const IFDESC *if_by_name(const char *name);
void __stdcall W32sOleAddInterfaces(IFDESC *const *list, u32 n);

/* the generated code's helpers */
#define P32_I16(th) (((const u32 *)(th))[1])
u32 call16m(u32 i16, u32 idx, const T16ARGS *a);
void *p32_get(u32 i16, const IFDESC *d);        /* a 16-bit out pointer, its reference ours */
u32 in16(void *i32, const IFDESC *d, void **tmp);   /* a Win32 in pointer for 16 bits */
void in16_done(void *tmp);
void *in32(u32 i16, const IFDESC *d, void **tmp);   /* a 16-bit in pointer for Win32 */
void in32_done(void *tmp);
u32 out16(void *i32, const IFDESC *d);          /* a Win32 out pointer for 16 bits */
void *p16_this(u32 hi, u32 lo);                 /* a twin's Win32 interface */

u32 __stdcall p32_QueryInterface(void *t, const void *iid, void **ppv);
u32 __stdcall p32_AddRef(void *t);
u32 __stdcall p32_Release(void *t);
u32 __stdcall p16_QueryInterface(u32 ph, u32 pl, u32 ih, u32 il, u32 th, u32 tl);
u32 __stdcall p16_AddRef(u32 th, u32 tl);
u32 __stdcall p16_Release(u32 th, u32 tl);

/* strings: Unicode (Win32 OLE) and ANSI (16-bit OLE 2) */
typedef unsigned short wchar;
u32 wlen(const wchar *w);
char *w2a(const wchar *w);                      /* t32_alloc'd; 0 for 0 */
wchar *a2w(const char *a);
u32 s16_from32(const wchar *w);                 /* a 16-bit task allocator copy */
wchar *s32_from16(u32 p16);                     /* a Win32 task allocator copy */
void free16(u32 p16);                           /* 16-bit task allocator's Free */
u32 alloc16(u32 n, void **flat);                /* 16-bit task allocator's Alloc */

/* the Win32 task allocator (native) */
void *__stdcall CoTaskMemAlloc(u32 n);
void __stdcall CoTaskMemFree(void *p);
void *__stdcall CoTaskMemRealloc(void *p, u32 n);

/* 16-bit OLE 2's procedures */
u32 ole16(const char *module, const char *name, u32 *cache);
u32 hr32(u32 r);                                /* a 16-bit OLE 2 HRESULT as Win32's */
u32 hr16(u32 r);
#define COMPOBJ(name, c) ole16("COMPOBJ", name, c)
#define STORAGE(name, c) ole16("STORAGE", name, c)
#define OLE2(name, c) ole16("OLE2", name, c)

/* HRESULTs */
#define S_OK            0x00000000u
#define S_FALSE         0x00000001u
#define E_NOTIMPL       0x80004001u
#define E_NOINTERFACE   0x80004002u
#define E_POINTER       0x80004003u
#define E_FAIL          0x80004005u
#define E_UNEXPECTED    0x8000FFFFu
#define E_OUTOFMEMORY   0x8007000Eu
#define E_INVALIDARG    0x80070057u
#define CO_E_NOTINITIALIZED 0x800401F0u

/* structures (struct.c): sizes on the 16-bit side, conversions; "free"
   frees what a conversion made */
#define STATSTG16_SIZE 72u
void STATSTG_to32(void *d32, const void *s16);  /* the name moved across */
void STATSTG_to16(void *d16, const void *s32);
#define FORMATETC16_SIZE 18u
void FORMATETC_in16(void *d16, const void *s32, void **tmp);
void FORMATETC_in32(void *d32, const void *s16, void **tmp);
void FORMATETC_out32(void *d32, const void *s16);   /* ptd moved across */
void FORMATETC_out16(void *d16, const void *s32);
void struct_done(void *tmp);
u32 snb16(const void *snb32, void **tmp);       /* SNB: Unicode strings -> ANSI */
void *snb32(u32 snb16, void **tmp);
void array_to32(const char *kind, void *d32, const u8 *s16, u32 n, const IFDESC *d);
void array_to16(const char *kind, void *d16, const u8 *s32, u32 n, const IFDESC *d);
#define STGMEDIUM16_SIZE 12u
void STGMEDIUM_in16(void *d16, const void *s32, const void *fmt32, void **tmp);
void STGMEDIUM_in32(void *d32, const void *s16, const void *fmt16, void **tmp);
void STGMEDIUM_out32(void *d32, const void *s16);   /* the 16-bit medium released */
void STGMEDIUM_out16(void *d16, const void *s32);   /* the Win32 medium released */
void STGMEDIUM_back32(void *d32, const void *s16);  /* GetDataHere's data back */
void STGMEDIUM_back16(void *d16, const void *s32);
/* after a call with a medium converted in: given (the callee owns the
   copy now: the caller's original released) or not (the copy freed) */
void medium_after16(void *tmp, int given, void *orig32);
void medium_after32(void *tmp, int given, void *orig16);
u32 __stdcall ReleaseStgMedium(void *m);
#define STATDATA16_SIZE 30u
void STATDATA_out32(void *d32, const void *s16);
void STATDATA_out16(void *d16, const void *s32);
#define OLEVERB16_SIZE 16u
void OLEVERB_out32(void *d32, const void *s16);
void OLEVERB_out16(void *d16, const void *s32);
#define OIFI16_SIZE 10u                 /* OLEINPLACEFRAMEINFO */
void OIFI_to32(void *d32, const void *s16);
void OIFI_to16(void *d16, const void *s32);
#endif
