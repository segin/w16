/*
 * oleauti.h - w16's OLEAUT32 for its own Win32s (ARCHITECTURE.md 12.23a),
 * internal: Win32 Automation over Microsoft's 16-bit OLE 2 (OLE2DISP,
 * TYPELIB), its interfaces through OLE32's proxy engine (ole32i.h, the
 * W32sOle_ exports).
 */
#ifndef OLEAUTI_H
#define OLEAUTI_H

#define VT_EMPTY 0
#define VT_NULL 1
#define VT_I2 2
#define VT_I4 3
#define VT_R4 4
#define VT_R8 5
#define VT_CY 6
#define VT_DATE 7
#define VT_BSTR 8
#define VT_DISPATCH 9
#define VT_ERROR 10
#define VT_BOOL 11
#define VT_VARIANT 12
#define VT_UNKNOWN 13
#define VT_UI1 17
#define VT_ARRAY 0x2000
#define VT_BYREF 0x4000

#define FADF_BSTR 0x100
#define FADF_UNKNOWN 0x200
#define FADF_DISPATCH 0x400
#define FADF_VARIANT 0x800

/* native.c */
wchar *__stdcall SysAllocString(const wchar *s);
wchar *__stdcall SysAllocStringLen(const wchar *s, u32 n);
void __stdcall SysFreeString(wchar *b);
u32 __stdcall SysStringLen(const wchar *b);
u32 __stdcall VariantClear(void *v);
u32 __stdcall VariantCopy(void *d, const void *s);
void __stdcall VariantInit(void *v);
void *__stdcall SafeArrayCreate(u32 vt, u32 dims, const u32 *bounds);
u32 __stdcall SafeArrayDestroy(void *psa);
u32 __stdcall SafeArrayPtrOfIndex(void *psa, const s32 *idx, void **pv);
u32 __stdcall SafeArrayPutElement(void *psa, const s32 *idx, void *pv);

/* conv.c */
u32 bstr16_from32(const wchar *b);
wchar *bstr32_from16(u32 b16, int free16);
u32 bstr16_len(u32 b16);
void bstr16_free(u32 b16);
void variant_in16(void *d16, const void *s32, void **tmp);
void variant_done16(void *d16, void *tmp);
void variant_in32(void *d32, const void *s16, void **tmp);
void variant_done32(void *d32, void *tmp);
void variant_out32(void *d32, const void *s16);
void variant_out16(void *d16, const void *s32);
u32 safearray16_from32(void *psa);
void *safearray32_from16(u32 sa, int destroy16);
void dispparams_in16(void *d16, const void *s32, void **tmp);
void dispparams_done16(void *tmp);
void dispparams_in32(void *d32, const void *s16, void **tmp);
void dispparams_done32(void *tmp);
void excepinfo_out32(void *d32, const void *s16);
void excepinfo_out16(void *d16, const void *s32);

/* typeinfo.c */
u32 desc16_release(void *p);
void *typeattr32(u32 p16, u32 owner16);
void *funcdesc32(u32 p16, u32 owner16);
void *vardesc32(u32 p16, u32 owner16);
void *tlibattr32(u32 p16, u32 owner16);
void *bindptr32(u32 p16, u32 desckind, u32 typeinfo16);
wchar *s32_lpstr(u32 p16);
u32 names16(const wchar *const *names, u32 n, void **tmp);
void *names32(u32 arr16, u32 n, void **tmp);
void names_done(void *tmp);
#endif
