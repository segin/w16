/*
 * native.c - w16's OLEAUT32 for its own Win32s (ARCHITECTURE.md 12.23a):
 * what lives in Win32 memory alone, BSTRs, SafeArrays and VARIANTs'
 * copies and clearing. A BSTR is Unicode with its length in bytes in the
 * DWORD before it and a 0 after it; a SAFEARRAY {cDims, fFeatures,
 * cbElements, cLocks, pvData, rgsabound[cDims]}, the bounds stored last
 * dimension first, the first index the one that varies fastest.
 * W32ALL on 3.1 (W32ALL_LIBS=OLEAUT32) gave the answers to bad arguments.
 */
#include "../ole32/ole32i.h"
#include "oleauti.h"

u32 __stdcall GetProcessHeap(void);
void *__stdcall HeapAlloc(u32, u32, u32);
int __stdcall HeapFree(u32, u32, void *);

#define DISP_E_ARRAYISLOCKED 0x8002000Du
#define DISP_E_BADINDEX   0x8002000Bu

static void *mem(u32 n)
{
    return HeapAlloc(GetProcessHeap(), 8 /* HEAP_ZERO_MEMORY */, n ? n : 1);
}

static void mfree(void *p)
{
    if (p)
        HeapFree(GetProcessHeap(), 0, p);
}

/* ---- BSTR ---- */

static wchar *bstr_bytes(const void *src, u32 bytes)
{
    u8 *b = (u8 *)mem(4 + bytes + 2);
    if (!b)
        return 0;
    *(u32 *)b = bytes;
    if (src)
        t32_copy(b + 4, src, bytes);
    return (wchar *)(b + 4);
}

static u32 wl(const wchar *w)
{
    u32 n = 0;
    while (w[n])
        n++;
    return n;
}

wchar *__stdcall SysAllocString(const wchar *s)
{
    return s ? bstr_bytes(s, wl(s) * 2) : 0;
}

wchar *__stdcall SysAllocStringLen(const wchar *s, u32 n)
{
    return bstr_bytes(s, n * 2);
}

wchar *__stdcall SysAllocStringByteLen(const char *s, u32 n)
{
    return bstr_bytes(s, n);
}

void __stdcall SysFreeString(wchar *b)
{
    if (b)
        mfree((u8 *)b - 4);
}

u32 __stdcall SysStringLen(const wchar *b)
{
    return b ? ((const u32 *)b)[-1] / 2 : 0;
}

u32 __stdcall SysStringByteLen(const wchar *b)
{
    return b ? ((const u32 *)b)[-1] : 0;
}

/* (*pb dereferenced: a null one faults, as on 3.1's Win32s) */
u32 __stdcall SysReAllocStringLen(wchar **pb, const wchar *s, u32 n)
{
    wchar *b = bstr_bytes(s, n * 2);
    if (!b)
        return 0;
    SysFreeString(*pb);
    *pb = b;
    return 1;
}

u32 __stdcall SysReAllocString(wchar **pb, const wchar *s)
{
    return SysReAllocStringLen(pb, s, s ? wl(s) : 0);
}

/* ---- VARIANT: 16 bytes, vt then the value at 8 ---- */

typedef u32 (__stdcall *MV)(void *);
#define VREL(o) ((MV)((void **)*(void **)(o))[2])(o)
#define VADDREF(o) ((MV)((void **)*(void **)(o))[1])(o)

u32 __stdcall SafeArrayCopy(void *psa, void **out);

#define VT(v) (*(u16 *)(v))
#define VP(v) (*(void **)((u8 *)(v) + 8))

void __stdcall VariantInit(void *v)
{
    if (v)
        VT(v) = VT_EMPTY;
}

u32 __stdcall VariantClear(void *v)
{
    u16 vt;
    if (!v)
        return E_INVALIDARG;
    vt = VT(v);
    if (!(vt & VT_BYREF)) {
        if (vt & VT_ARRAY)
            SafeArrayDestroy(VP(v));
        else if (vt == VT_BSTR)
            SysFreeString((wchar *)VP(v));
        else if ((vt == VT_DISPATCH || vt == VT_UNKNOWN) && VP(v))
            VREL(VP(v));
    }
    VT(v) = VT_EMPTY;
    return S_OK;
}

u32 __stdcall VariantCopy(void *d, const void *s)
{
    u16 vt;
    if (!d || !s)
        return E_INVALIDARG;
    if (d == s)
        return S_OK;
    VariantClear(d);
    t32_copy(d, s, 16);
    vt = VT(s);
    if (!(vt & VT_BYREF)) {
        if (vt & VT_ARRAY) {
            void *c = 0;
            u32 r = VP(s) ? SafeArrayCopy(VP(s), &c) : S_OK;
            VP(d) = c;
            if (r) {
                VT(d) = VT_EMPTY;
                return r;
            }
        } else if (vt == VT_BSTR && VP(s)) {
            VP(d) = SysAllocStringLen((const wchar *)VP(s), SysStringLen((const wchar *)VP(s)));
            if (!VP(d)) {
                VT(d) = VT_EMPTY;
                return E_OUTOFMEMORY;
            }
        } else if ((vt == VT_DISPATCH || vt == VT_UNKNOWN) && VP(s))
            VADDREF(VP(s));
    }
    return S_OK;
}

static u32 vt_size(u16 vt)
{
    switch (vt & ~VT_BYREF) {
    case VT_UI1: return 1;
    case VT_I2: case VT_BOOL: return 2;
    case VT_I4: case VT_R4: case VT_ERROR: return 4;
    case VT_R8: case VT_CY: case VT_DATE: return 8;
    case VT_BSTR: case VT_DISPATCH: case VT_UNKNOWN: return 4;
    case VT_VARIANT: return 16;
    }
    return 0;
}

/* VariantCopyInd: a VT_BYREF variant's value copied in, the rest as
   VariantCopy */
u32 __stdcall VariantCopyInd(void *d, const void *s)
{
    u8 tmp[16];
    u16 vt;
    u32 n;
    if (!d || !s)
        return E_INVALIDARG;
    vt = VT(s);
    if (!(vt & VT_BYREF))
        return VariantCopy(d, s);
    if ((vt & ~VT_BYREF) == VT_VARIANT)
        return VariantCopyInd(d, VP(s));
    t32_zero(tmp, 16);
    VT(tmp) = (u16)(vt & ~VT_BYREF);
    n = vt & VT_ARRAY ? 4 : vt_size(vt);
    if (!n || !VP(s))
        return E_INVALIDARG;
    t32_copy(tmp + 8, VP(s), n);
    if (d == s)
        VT(d) = VT_EMPTY;               /* (nothing to clear: it held a reference) */
    return VariantCopy(d, tmp);
}

/* ---- SAFEARRAY ---- */

typedef struct {
    u16 cDims, fFeatures;
    u32 cbElements, cLocks;
    void *pvData;
    struct { u32 cElements; s32 lLbound; } b[1];
} SA;

#define FADF_AUTO 0x1
#define FADF_STATIC 0x2
#define FADF_EMBEDDED 0x4
#define FADF_FIXEDSIZE 0x10

static u32 sa_count(const SA *s)
{
    u32 n = 1, i;
    for (i = 0; i < s->cDims; i++)
        n *= s->b[i].cElements;
    return s->cDims ? n : 0;
}

u32 __stdcall SafeArrayAllocDescriptor(u32 dims, void **out)
{
    SA *s;
    if (!dims || dims > 0xFFFFu || !out)
        return E_INVALIDARG;
    s = (SA *)mem(16 + 8 * dims);
    *out = s;
    if (!s)
        return E_OUTOFMEMORY;
    s->cDims = (u16)dims;
    return S_OK;
}

u32 __stdcall SafeArrayAllocData(void *psa)
{
    SA *s = (SA *)psa;
    if (!s)
        return E_INVALIDARG;
    s->pvData = mem(sa_count(s) * s->cbElements);
    return s->pvData ? S_OK : E_OUTOFMEMORY;
}

void *__stdcall SafeArrayCreate(u32 vt, u32 dims, const u32 *bounds)
{
    SA *s = 0;
    u32 i, size = vt_size((u16)vt);
    if (!bounds || !dims || !size || vt == VT_EMPTY || vt == VT_NULL)
        return 0;
    if (SafeArrayAllocDescriptor(dims, (void **)&s))
        return 0;
    for (i = 0; i < dims; i++) {        /* (stored last dimension first) */
        s->b[dims - 1 - i].cElements = bounds[2 * i];
        s->b[dims - 1 - i].lLbound = (s32)bounds[2 * i + 1];
    }
    s->cbElements = size;
    s->fFeatures = vt == VT_BSTR ? FADF_BSTR : vt == VT_UNKNOWN ? FADF_UNKNOWN :
                   vt == VT_DISPATCH ? FADF_DISPATCH : vt == VT_VARIANT ? FADF_VARIANT : 0;
    if (SafeArrayAllocData(s)) {
        mfree(s);
        return 0;
    }
    return s;
}

u32 __stdcall SafeArrayDestroyData(void *psa)
{
    SA *s = (SA *)psa;
    u32 n, i;
    if (!s)
        return S_OK;
    if (s->cLocks)
        return DISP_E_ARRAYISLOCKED;
    if (!s->pvData)
        return S_OK;
    n = sa_count(s);
    for (i = 0; i < n; i++) {
        u8 *e = (u8 *)s->pvData + i * s->cbElements;
        if (s->fFeatures & FADF_BSTR)
            SysFreeString(*(wchar **)e), *(wchar **)e = 0;
        else if ((s->fFeatures & (FADF_UNKNOWN | FADF_DISPATCH)) && *(void **)e)
            VREL(*(void **)e), *(void **)e = 0;
        else if (s->fFeatures & FADF_VARIANT)
            VariantClear(e);
    }
    if (!(s->fFeatures & (FADF_STATIC | FADF_AUTO | FADF_EMBEDDED))) {
        mfree(s->pvData);
        s->pvData = 0;
    }
    return S_OK;
}

u32 __stdcall SafeArrayDestroyDescriptor(void *psa)
{
    SA *s = (SA *)psa;
    if (!s)
        return S_OK;
    if (s->cLocks)
        return DISP_E_ARRAYISLOCKED;
    if (!(s->fFeatures & (FADF_STATIC | FADF_AUTO | FADF_EMBEDDED)))
        mfree(s);
    return S_OK;
}

u32 __stdcall SafeArrayDestroy(void *psa)
{
    u32 r = SafeArrayDestroyData(psa);
    return r ? r : SafeArrayDestroyDescriptor(psa);
}

u32 __stdcall SafeArrayGetDim(void *psa) { return ((SA *)psa)->cDims; }
u32 __stdcall SafeArrayGetElemsize(void *psa) { return ((SA *)psa)->cbElements; }

static u32 bound(void *psa, u32 dim, s32 *v, int upper)
{
    SA *s = (SA *)psa;
    if (!s || !v)
        return E_INVALIDARG;
    if (!dim || dim > s->cDims)
        return DISP_E_BADINDEX;
    dim = s->cDims - dim;
    *v = s->b[dim].lLbound + (upper ? (s32)s->b[dim].cElements - 1 : 0);
    return S_OK;
}

u32 __stdcall SafeArrayGetUBound(void *psa, u32 dim, s32 *v) { return bound(psa, dim, v, 1); }
u32 __stdcall SafeArrayGetLBound(void *psa, u32 dim, s32 *v) { return bound(psa, dim, v, 0); }

u32 __stdcall SafeArrayLock(void *psa)
{
    SA *s = (SA *)psa;
    if (!s)
        return E_INVALIDARG;
    s->cLocks++;
    return S_OK;
}

u32 __stdcall SafeArrayUnlock(void *psa)
{
    SA *s = (SA *)psa;
    if (!s)
        return E_INVALIDARG;
    if (!s->cLocks)
        return E_UNEXPECTED;
    s->cLocks--;
    return S_OK;
}

u32 __stdcall SafeArrayAccessData(void *psa, void **pv)
{
    SA *s = (SA *)psa;
    if (!s || !pv)
        return E_INVALIDARG;
    s->cLocks++;
    *pv = s->pvData;
    return S_OK;
}

u32 __stdcall SafeArrayUnaccessData(void *psa)
{
    return SafeArrayUnlock(psa);
}

/* the element's offset: the first index varies fastest */
static int cell(SA *s, const s32 *idx, u32 *off)
{
    u32 c = 0, size = 1, d;
    for (d = 0; d < s->cDims; d++) {
        u32 k = s->cDims - 1 - d;
        s32 i = idx[d] - s->b[k].lLbound;
        if (i < 0 || (u32)i >= s->b[k].cElements)
            return 0;
        c += (u32)i * size;
        size *= s->b[k].cElements;
    }
    *off = c * s->cbElements;
    return 1;
}

u32 __stdcall SafeArrayPtrOfIndex(void *psa, const s32 *idx, void **pv)
{
    SA *s = (SA *)psa;
    u32 off;
    if (!cell(s, idx, &off))
        return DISP_E_BADINDEX;
    *pv = (u8 *)s->pvData + off;
    return S_OK;
}

u32 __stdcall SafeArrayGetElement(void *psa, const s32 *idx, void *pv)
{
    SA *s = (SA *)psa;
    u8 *e;
    u32 off;
    if (!s || !idx || !pv)
        return E_INVALIDARG;
    if (!cell(s, idx, &off))
        return DISP_E_BADINDEX;
    e = (u8 *)s->pvData + off;
    if (s->fFeatures & FADF_VARIANT) {
        VariantInit(pv);
        return VariantCopy(pv, e);
    }
    if (s->fFeatures & FADF_BSTR) {
        wchar *b = *(wchar **)e;
        *(wchar **)pv = b ? SysAllocStringLen(b, SysStringLen(b)) : 0;
        return b && !*(wchar **)pv ? E_OUTOFMEMORY : S_OK;
    }
    t32_copy(pv, e, s->cbElements);
    if ((s->fFeatures & (FADF_UNKNOWN | FADF_DISPATCH)) && *(void **)e)
        VADDREF(*(void **)e);
    return S_OK;
}

u32 __stdcall SafeArrayPutElement(void *psa, const s32 *idx, void *pv)
{
    SA *s = (SA *)psa;
    u8 *e;
    u32 off;
    if (!s || !idx)
        return E_INVALIDARG;
    if (!cell(s, idx, &off))
        return DISP_E_BADINDEX;
    e = (u8 *)s->pvData + off;
    if (s->fFeatures & FADF_VARIANT)
        return VariantCopy(e, pv);
    if (s->fFeatures & FADF_BSTR) {
        wchar *b = (wchar *)pv, *c = b ? SysAllocStringLen(b, SysStringLen(b)) : 0;
        if (b && !c)
            return E_OUTOFMEMORY;
        SysFreeString(*(wchar **)e);
        *(wchar **)e = c;
        return S_OK;
    }
    if (s->fFeatures & (FADF_UNKNOWN | FADF_DISPATCH)) {
        if (pv)
            VADDREF(pv);
        if (*(void **)e)
            VREL(*(void **)e);
        *(void **)e = pv;
        return S_OK;
    }
    if (!pv)
        return E_INVALIDARG;
    t32_copy(e, pv, s->cbElements);
    return S_OK;
}

u32 __stdcall SafeArrayCopy(void *psa, void **out)
{
    SA *s = (SA *)psa, *c;
    u32 n, i, size;
    if (!s || !out)
        return E_INVALIDARG;
    size = 16 + 8 * s->cDims;
    c = (SA *)mem(size);
    *out = c;
    if (!c)
        return E_OUTOFMEMORY;
    t32_copy(c, s, size);
    c->cLocks = 0;
    c->fFeatures &= ~(FADF_STATIC | FADF_AUTO | FADF_EMBEDDED);
    n = sa_count(s);
    c->pvData = mem(n * s->cbElements);
    if (!c->pvData) {
        mfree(c);
        *out = 0;
        return E_OUTOFMEMORY;
    }
    for (i = 0; i < n; i++) {
        u8 *se = (u8 *)s->pvData + i * s->cbElements, *de = (u8 *)c->pvData + i * s->cbElements;
        if (s->fFeatures & FADF_VARIANT)
            VariantCopy(de, se);
        else if (s->fFeatures & FADF_BSTR) {
            wchar *b = *(wchar **)se;
            *(wchar **)de = b ? SysAllocStringLen(b, SysStringLen(b)) : 0;
        } else {
            t32_copy(de, se, s->cbElements);
            if ((s->fFeatures & (FADF_UNKNOWN | FADF_DISPATCH)) && *(void **)de)
                VADDREF(*(void **)de);
        }
    }
    return S_OK;
}

/* SafeArrayRedim: the last dimension (the first stored) takes the new
   bound; data kept as far as it reaches */
u32 __stdcall SafeArrayRedim(void *psa, const u32 *nb)
{
    SA *s = (SA *)psa;
    u32 old, newn, keep;
    void *d;
    if (!s || !nb)
        return E_INVALIDARG;
    if (s->cLocks || (s->fFeatures & FADF_FIXEDSIZE))
        return DISP_E_ARRAYISLOCKED;
    old = sa_count(s);
    newn = s->b[0].cElements ? old / s->b[0].cElements * nb[0] : 0;
    d = mem(newn * s->cbElements);
    if (!d)
        return E_OUTOFMEMORY;
    keep = (old < newn ? old : newn) * s->cbElements;
    if (s->pvData)
        t32_copy(d, s->pvData, keep);
    if (newn < old) {                   /* the cut elements released */
        u32 i;
        for (i = newn; i < old; i++) {
            u8 *e = (u8 *)s->pvData + i * s->cbElements;
            if (s->fFeatures & FADF_BSTR)
                SysFreeString(*(wchar **)e);
            else if ((s->fFeatures & (FADF_UNKNOWN | FADF_DISPATCH)) && *(void **)e)
                VREL(*(void **)e);
            else if (s->fFeatures & FADF_VARIANT)
                VariantClear(e);
        }
    }
    mfree(s->pvData);
    s->pvData = d;
    s->b[0].cElements = nb[0];
    s->b[0].lLbound = (s32)nb[1];
    return S_OK;
}

u32 __stdcall OaBuildVersion(void)
{
    return 0x000A0BD3u;                 /* (3.1's Win32s: 10.3027) */
}
