/*
 * conv.c - w16's OLEAUT32 for its own Win32s (ARCHITECTURE.md 12.23a):
 * Automation's data between Win32 and 16-bit OLE 2 (OLE2DISP): BSTRs
 * (Unicode and native here, ANSI there and made by OLE2DISP's own
 * SysAllocStringLen), VARIANTs (16 bytes both ways: strings converted,
 * interfaces through OLE32's proxies, a by-reference value passed through
 * a copy that comes back after the call), DISPPARAMS ({rgvarg,
 * rgdispidNamedArgs, cArgs, cNamedArgs}: UINTs a WORD in 16 bits) and
 * EXCEPINFO (32 bytes both ways, BSTRs converted).
 */
#include "../ole32/ole32i.h"
#include "oleauti.h"

/* ---- 16-bit BSTRs ---- */

static u32 disp16(const char *name, u32 *cache)
{
    return ole16("OLE2DISP", name, cache);
}

u32 bstr16_from32(const wchar *b)
{
    static u32 f;
    T16ARGS a;
    char *s;
    u32 n, i, p, r;
    if (!b)
        return 0;
    n = SysStringLen(b);
    s = (char *)t32_alloc(n + 1);
    if (!s)
        return 0;
    for (i = 0; i < n; i++)
        s[i] = b[i] < 256 ? (char)b[i] : '?';
    p = t32_ptr(s, n + 1);
    a.n = 0;
    t32_d(&a, p);
    t32_w(&a, n);                       /* (UINT: a WORD) */
    r = t32_call(disp16("SYSALLOCSTRINGLEN", &f), &a);
    t32_free(p);
    t32_mfree(s);
    return r;
}

u32 bstr16_len(u32 b16)
{
    static u32 f;
    T16ARGS a;
    if (!b16)
        return 0;
    a.n = 0;
    t32_d(&a, b16);
    return t32_call(disp16("SYSSTRINGLEN", &f), &a) & 0xFFFFu;
}

void bstr16_free(u32 b16)
{
    static u32 f;
    T16ARGS a;
    if (!b16)
        return;
    a.n = 0;
    t32_d(&a, b16);
    t32_call(disp16("SYSFREESTRING", &f), &a);
}

wchar *bstr32_from16(u32 b16, int free16)
{
    const u8 *s;
    wchar *b;
    u32 n, i;
    if (!b16)
        return 0;
    n = bstr16_len(b16);
    s = (const u8 *)t32_flat(b16);
    b = SysAllocStringLen(0, n);
    if (b && s)
        for (i = 0; i < n; i++)
            b[i] = s[i];
    if (free16)
        bstr16_free(b16);
    return b;
}

/* ---- VARIANTs ---- */

#define VT(v) (*(u16 *)(v))
#define VD(v) (*(u32 *)((u8 *)(v) + 8))

extern IFDESC if_IDispatch;
extern IFDESC *ext_IUnknown;            /* (OLE32's, gen_if.c finds it) */
#define if_IUnknown (*ext_IUnknown)

static const IFDESC *vt_if(u16 vt)
{
    return (vt & 0xFFF) == VT_DISPATCH ? &if_IDispatch : &if_IUnknown;
}

static u32 plain_size(u16 vt)
{
    switch (vt & 0xFFF) {
    case VT_UI1: return 1;
    case VT_I2: case VT_BOOL: return 2;
    case VT_I4: case VT_R4: case VT_ERROR: return 4;
    case VT_R8: case VT_CY: case VT_DATE: return 8;
    }
    return 0;
}

static u32 variant_clear16(void *v16)
{
    static u32 f;
    T16ARGS a;
    u32 p = t32_ptr(v16, 16), r;
    a.n = 0;
    t32_d(&a, p);
    r = t32_call(disp16("VARIANTCLEAR", &f), &a);
    t32_free(p);
    return r;
}

/* a by-reference value's copy: what the callee sees, and where it goes
   back to */
typedef struct BYREF {
    u16 vt;
    void *orig;                         /* the caller's value */
    u8 copy[16];                        /* the other side's */
    u32 sel;                            /* its 16:16 alias (Win32 to 16) */
    struct BYREF *next;
} BYREF;

void variant_in16(void *d16, const void *s32, void **tmp)
{
    u16 vt = VT(s32);
    t32_copy(d16, s32, 16);
    if (vt & VT_BYREF) {
        BYREF *b = (BYREF *)t32_alloc(sizeof *b);
        void *p = (void *)VD(s32);
        u32 n = plain_size(vt);
        if (!b)
            return;
        b->vt = vt;
        b->orig = p;
        b->next = (BYREF *)*tmp;
        *tmp = b;
        if (!p) {
            VD(d16) = 0;
            return;
        }
        if (n)
            t32_copy(b->copy, p, n);
        else if ((vt & 0xFFF) == VT_BSTR)
            *(u32 *)b->copy = bstr16_from32(*(const wchar **)p);
        else if ((vt & 0xFFF) == VT_VARIANT)
            variant_in16(b->copy, p, tmp);
        else if ((vt & 0xFFF) == VT_DISPATCH || (vt & 0xFFF) == VT_UNKNOWN) {
            void *t;
            *(u32 *)b->copy = in16(*(void **)p, vt_if(vt), &t);
            in16_done(t);               /* (the twin lives while referenced) */
        }
        b->sel = t32_ptr(b->copy, 16);
        VD(d16) = b->sel;
        return;
    }
    switch (vt) {
    case VT_BSTR:
        VD(d16) = bstr16_from32((const wchar *)VD(s32));
        break;
    case VT_DISPATCH:
    case VT_UNKNOWN: {
        void *t;
        /* (the twin's reference is the variant's: VariantClear releases it) */
        VD(d16) = in16((void *)VD(s32), vt_if(vt), &t);
        break;
    }
    default:
        if (vt & VT_ARRAY)
            VD(d16) = safearray16_from32((void *)VD(s32));
        break;
    }
}

/* after the call: by-reference values back to the caller's; the copies
   cleared */
void variant_done16(void *d16, void *tmp)
{
    BYREF *b = (BYREF *)tmp, *n;
    for (; b; b = n) {
        n = b->next;
        if (b->orig) {
            u16 vt = b->vt;
            u32 sz = plain_size(vt);
            if (sz)
                t32_copy(b->orig, b->copy, sz);
            else if ((vt & 0xFFF) == VT_BSTR) {
                wchar *w = bstr32_from16(*(u32 *)b->copy, 1);
                SysFreeString(*(wchar **)b->orig);
                *(wchar **)b->orig = w;
            } else if ((vt & 0xFFF) == VT_VARIANT) {
                VariantClear(b->orig);
                variant_out32(b->orig, b->copy);
            } else if ((vt & 0xFFF) == VT_DISPATCH || (vt & 0xFFF) == VT_UNKNOWN) {
                void *o = p32_get(*(u32 *)b->copy, vt_if(vt));
                void *old = *(void **)b->orig;
                if (o != old) {
                    if (old)
                        ((u32 (__stdcall *)(void *))((void **)*(void **)old)[2])(old);
                    *(void **)b->orig = o;
                } else if (o)
                    ((u32 (__stdcall *)(void *))((void **)*(void **)o)[2])(o);
            }
        }
        t32_free(b->sel);
        t32_mfree(b);
    }
    if (d16 && !(VT(d16) & VT_BYREF))
        variant_clear16(d16);
}

/* a 16-bit VARIANT the 16-bit side handed over: its contents moved to a
   Win32 one */
void variant_out32(void *d32, const void *s16)
{
    u16 vt = VT(s16);
    t32_copy(d32, s16, 16);
    if (vt & VT_BYREF)
        return;                         /* (a pointer into 16-bit memory: left as it is) */
    switch (vt) {
    case VT_BSTR:
        VD(d32) = (u32)bstr32_from16(VD(s16), 1);
        break;
    case VT_DISPATCH:
    case VT_UNKNOWN:
        VD(d32) = (u32)p32_get(VD(s16), vt_if(vt));
        break;
    default:
        if (vt & VT_ARRAY)
            VD(d32) = (u32)safearray32_from16(VD(s16), 1);
        break;
    }
}

/* the other way: a Win32 VARIANT given to 16 bits (its contents moved) */
void variant_out16(void *d16, const void *s32)
{
    u16 vt = VT(s32);
    t32_copy(d16, s32, 16);
    if (vt & VT_BYREF)
        return;
    switch (vt) {
    case VT_BSTR:
        VD(d16) = bstr16_from32((const wchar *)VD(s32));
        SysFreeString((wchar *)VD(s32));
        break;
    case VT_DISPATCH:
    case VT_UNKNOWN:
        VD(d16) = out16((void *)VD(s32), vt_if(vt));
        break;
    default:
        if (vt & VT_ARRAY) {
            VD(d16) = safearray16_from32((void *)VD(s32));
            SafeArrayDestroy((void *)VD(s32));
        }
        break;
    }
}

/* a 16-bit VARIANT passed in to Win32: a copy, cleared after
   (variant_done32), by-reference values copied back */
typedef struct BYREF32 {
    u16 vt;
    u32 orig16;                         /* the 16-bit caller's value (16:16) */
    u8 copy[16];
    struct BYREF32 *next;
} BYREF32;

void variant_in32(void *d32, const void *s16, void **tmp)
{
    u16 vt = VT(s16);
    t32_copy(d32, s16, 16);
    if (vt & VT_BYREF) {
        BYREF32 *b = (BYREF32 *)t32_alloc(sizeof *b);
        u32 p = VD(s16), n = plain_size(vt);
        const void *f = (const void *)t32_flat(p);
        if (!b)
            return;
        b->vt = vt;
        b->orig16 = p;
        b->next = (BYREF32 *)*tmp;
        *tmp = b;
        VD(d32) = (u32)b->copy;
        if (!f) {
            VD(d32) = 0;
            return;
        }
        if (n)
            t32_copy(b->copy, f, n);
        else if ((vt & 0xFFF) == VT_BSTR)
            *(wchar **)b->copy = bstr32_from16(*(const u32 *)f, 0);
        else if ((vt & 0xFFF) == VT_VARIANT)
            variant_in32(b->copy, f, tmp);
        else if ((vt & 0xFFF) == VT_DISPATCH || (vt & 0xFFF) == VT_UNKNOWN) {
            void *t;
            *(void **)b->copy = in32(*(const u32 *)f, vt_if(vt), &t);
            if (*(void **)b->copy)      /* (a reference of the copy's own) */
                ((u32 (__stdcall *)(void *))((void **)**(void ***)b->copy)[1])(*(void **)b->copy);
            in32_done(t);
        }
        return;
    }
    switch (vt) {
    case VT_BSTR:
        VD(d32) = (u32)bstr32_from16(VD(s16), 0);
        break;
    case VT_DISPATCH:
    case VT_UNKNOWN: {
        void *t, *o = in32(VD(s16), vt_if(vt), &t);
        if (o)
            ((u32 (__stdcall *)(void *))((void **)*(void **)o)[1])(o);
        in32_done(t);
        VD(d32) = (u32)o;
        break;
    }
    default:
        if (vt & VT_ARRAY)
            VD(d32) = (u32)safearray32_from16(VD(s16), 0);
        break;
    }
}

void variant_done32(void *d32, void *tmp)
{
    BYREF32 *b = (BYREF32 *)tmp, *n;
    for (; b; b = n) {
        void *f;
        n = b->next;
        f = (void *)t32_flat(b->orig16);
        if (f) {
            u16 vt = b->vt;
            u32 sz = plain_size(vt);
            if (sz)
                t32_copy(f, b->copy, sz);
            else if ((vt & 0xFFF) == VT_BSTR) {
                u32 n16 = bstr16_from32(*(wchar **)b->copy);
                bstr16_free(*(u32 *)f);
                *(u32 *)f = n16;
                SysFreeString(*(wchar **)b->copy);
            } else if ((vt & 0xFFF) == VT_VARIANT) {
                variant_clear16(f);
                variant_out16(f, b->copy);
            } else if ((vt & 0xFFF) == VT_DISPATCH || (vt & 0xFFF) == VT_UNKNOWN) {
                u32 old = *(u32 *)f, nw = out16(*(void **)b->copy, vt_if(vt));
                if (old != nw) {
                    if (old) {
                        T16ARGS a;
                        a.n = 0;
                        t32_d(&a, old);
                        call16m(old, 2, &a);
                    }
                    *(u32 *)f = nw;
                } else if (nw) {
                    T16ARGS a;
                    a.n = 0;
                    t32_d(&a, nw);
                    call16m(nw, 2, &a);
                }
            }
        }
        t32_mfree(b);
    }
    if (d32 && !(VT(d32) & VT_BYREF))
        VariantClear(d32);
}

/* ---- SAFEARRAYs: 16-bit OLE 2's {cDims, fFeatures, cbElements (WORD),
   cLocks (WORD), handle, pvData (huge), bounds}; made and read through
   OLE2DISP's own functions, elements one by one ---- */

static u32 sa16(const char *name, u32 *cache, T16ARGS *a)
{
    return t32_call(disp16(name, cache), a);
}

u32 safearray16_from32(void *psa)
{
    static u32 fc, fp, fg;
    u16 *s = (u16 *)psa;
    u32 dims, i, n, vt, p16, bounds[64], pb, r16 = 0, pr;
    T16ARGS a;
    if (!s)
        return 0;
    dims = s[0];
    if (dims > 32)
        return 0;
    vt = (s[1] & FADF_BSTR) ? VT_BSTR : (s[1] & FADF_DISPATCH) ? VT_DISPATCH :
         (s[1] & FADF_UNKNOWN) ? VT_UNKNOWN : (s[1] & FADF_VARIANT) ? VT_VARIANT :
         ((u32 *)psa)[1] == 1 ? VT_UI1 : ((u32 *)psa)[1] == 2 ? VT_I2 :
         ((u32 *)psa)[1] == 4 ? VT_I4 : VT_R8;
    for (i = 0; i < dims; i++) {        /* (the call's order: first dimension first) */
        bounds[2 * i] = ((u32 *)psa)[4 + 2 * (dims - 1 - i)];
        bounds[2 * i + 1] = ((u32 *)psa)[5 + 2 * (dims - 1 - i)];
    }
    pb = t32_ptr(bounds, dims * 8);
    a.n = 0;
    t32_w(&a, vt);
    t32_w(&a, dims);
    t32_d(&a, pb);
    r16 = sa16("SAFEARRAYCREATE", &fc, &a);
    t32_free(pb);
    if (!r16)
        return 0;
    for (n = 1, i = 0; i < dims; i++)
        n *= bounds[2 * i];
    for (i = 0; i < n; i++) {
        /* the element's indexes, first index fastest */
        s32 idx[32];
        u32 k, c = i;
        u8 el[16];
        void *src;
        for (k = 0; k < dims; k++) {
            idx[k] = (s32)bounds[2 * k + 1] + (s32)(c % bounds[2 * k]);
            c /= bounds[2 * k];
        }
        if (SafeArrayPtrOfIndex(psa, idx, &src))
            continue;
        t32_zero(el, 16);
        if (vt == VT_VARIANT) {
            void *t = 0;
            variant_in16(el, src, &t);
            /* (by-reference elements: their values, not copied back) */
        } else if (vt == VT_BSTR)
            *(u32 *)el = bstr16_from32(*(const wchar **)src);
        else if (vt == VT_DISPATCH || vt == VT_UNKNOWN) {
            void *t;
            *(u32 *)el = in16(*(void **)src, vt_if((u16)vt), &t);
            in16_done(t);
        } else
            t32_copy(el, src, ((u32 *)psa)[1]);
        p16 = t32_ptr(idx, dims * 4);
        pr = t32_ptr(el, 16);
        a.n = 0;
        t32_d(&a, r16);
        t32_d(&a, p16);
        t32_d(&a, vt == VT_VARIANT || plain_size((u16)vt) ? pr :
                   *(u32 *)el);         /* (BSTR and interfaces by value) */
        sa16("SAFEARRAYPUTELEMENT", &fp, &a);
        t32_free(p16);
        t32_free(pr);
        if (vt == VT_VARIANT)
            variant_clear16(el);
        else if (vt == VT_BSTR)
            bstr16_free(*(u32 *)el);
    }
    (void)fg;
    return r16;
}

void *safearray32_from16(u32 sa, int destroy16)
{
    static u32 fd, fl, fu, fg, fs, fx;
    T16ARGS a;
    u32 dims, i, n, vt, bounds[64], size16;
    u16 feat;
    const u16 *h;
    void *psa;
    if (!sa)
        return 0;
    h = (const u16 *)t32_flat(sa);
    dims = h[0];
    feat = h[1];
    size16 = h[2];
    if (dims > 32)
        return 0;
    for (i = 0; i < dims; i++) {
        s32 lo = 0, hi = 0;
        u32 pl = t32_ptr(&lo, 4), ph = t32_ptr(&hi, 4);
        a.n = 0; t32_d(&a, sa); t32_w(&a, i + 1); t32_d(&a, pl);
        sa16("SAFEARRAYGETLBOUND", &fl, &a);
        a.n = 0; t32_d(&a, sa); t32_w(&a, i + 1); t32_d(&a, ph);
        sa16("SAFEARRAYGETUBOUND", &fu, &a);
        t32_free(pl);
        t32_free(ph);
        bounds[2 * i] = (u32)(hi - lo + 1);
        bounds[2 * i + 1] = (u32)lo;
    }
    vt = (feat & FADF_BSTR) ? VT_BSTR : (feat & FADF_DISPATCH) ? VT_DISPATCH :
         (feat & FADF_UNKNOWN) ? VT_UNKNOWN : (feat & FADF_VARIANT) ? VT_VARIANT :
         size16 == 1 ? VT_UI1 : size16 == 2 ? VT_I2 : size16 == 4 ? VT_I4 : VT_R8;
    psa = SafeArrayCreate(vt, dims, bounds);
    if (!psa)
        return 0;
    for (n = 1, i = 0; i < dims; i++)
        n *= bounds[2 * i];
    for (i = 0; i < n; i++) {
        s32 idx[32];
        u32 k, c = i, p16, pr;
        u8 el[16];
        for (k = 0; k < dims; k++) {
            idx[k] = (s32)bounds[2 * k + 1] + (s32)(c % bounds[2 * k]);
            c /= bounds[2 * k];
        }
        t32_zero(el, 16);
        p16 = t32_ptr(idx, dims * 4);
        pr = t32_ptr(el, 16);
        a.n = 0;
        t32_d(&a, sa);
        t32_d(&a, p16);
        t32_d(&a, pr);
        sa16("SAFEARRAYGETELEMENT", &fg, &a);
        t32_free(p16);
        t32_free(pr);
        if (vt == VT_VARIANT) {
            u8 v32[16];
            variant_out32(v32, el);
            SafeArrayPutElement(psa, idx, v32);
            VariantClear(v32);
        } else if (vt == VT_BSTR) {
            wchar *w = bstr32_from16(*(u32 *)el, 1);
            SafeArrayPutElement(psa, idx, w);
            SysFreeString(w);
        } else if (vt == VT_DISPATCH || vt == VT_UNKNOWN) {
            void *o = p32_get(*(u32 *)el, vt_if((u16)vt));
            SafeArrayPutElement(psa, idx, o);
            if (o)
                ((u32 (__stdcall *)(void *))((void **)*(void **)o)[2])(o);
        } else
            SafeArrayPutElement(psa, idx, el);
    }
    if (destroy16) {
        a.n = 0;
        t32_d(&a, sa);
        sa16("SAFEARRAYDESTROY", &fd, &a);
    }
    (void)fs; (void)fx;
    return psa;
}

/* ---- DISPPARAMS: Win32 {rgvarg, rgdispidNamedArgs, cArgs, cNamedArgs}
   (16 bytes), 16-bit {far rgvarg, far rgdispid, WORD, WORD} (12) ---- */

typedef struct {
    u8 *v16;                            /* the 16-bit arguments' copies */
    u32 n, sel, selnames;
    void **tmp;                         /* each argument's by-reference copies */
} DPTMP;

void dispparams_in16(void *d16, const void *s32, void **tmp)
{
    const u32 *s = (const u32 *)s32;
    DPTMP *t = (DPTMP *)t32_alloc(sizeof *t);
    u32 i, n = s[2];
    *tmp = t;
    t32_zero(d16, 12);
    if (!t)
        return;
    t->n = n;
    if (n) {
        t->v16 = (u8 *)t32_alloc(n * 16);
        t->tmp = (void **)t32_alloc(n * sizeof(void *));
        if (t->v16 && t->tmp) {
            for (i = 0; i < n; i++)
                variant_in16(t->v16 + 16 * i, (const u8 *)s[0] + 16 * i, &t->tmp[i]);
            t->sel = t32_ptr(t->v16, n * 16);
        }
    }
    if (s[3] && s[1])
        t->selnames = t32_ptr((const void *)s[1], s[3] * 4);
    ((u32 *)d16)[0] = t->sel;
    ((u32 *)d16)[1] = t->selnames;
    ((u16 *)d16)[4] = (u16)n;
    ((u16 *)d16)[5] = (u16)s[3];
}

void dispparams_done16(void *tmp)
{
    DPTMP *t = (DPTMP *)tmp;
    u32 i;
    if (!t)
        return;
    for (i = 0; t->v16 && t->tmp && i < t->n; i++)
        variant_done16(t->v16 + 16 * i, t->tmp[i]);
    t32_free(t->sel);
    t32_free(t->selnames);
    t32_mfree(t->v16);
    t32_mfree(t->tmp);
    t32_mfree(t);
}

typedef struct {
    u8 *v32;
    u32 n;
    void **tmp;
} DPTMP32;

void dispparams_in32(void *d32, const void *s16, void **tmp)
{
    const u16 *s = (const u16 *)s16;
    DPTMP32 *t = (DPTMP32 *)t32_alloc(sizeof *t);
    u32 i, n = s[4];
    const u8 *args = (const u8 *)t32_flat(*(const u32 *)s16);
    *tmp = t;
    t32_zero(d32, 16);
    if (!t)
        return;
    t->n = n;
    if (n && args) {
        t->v32 = (u8 *)t32_alloc(n * 16);
        t->tmp = (void **)t32_alloc(n * sizeof(void *));
        if (t->v32 && t->tmp)
            for (i = 0; i < n; i++)
                variant_in32(t->v32 + 16 * i, args + 16 * i, &t->tmp[i]);
    }
    ((u32 *)d32)[0] = (u32)t->v32;
    ((u32 *)d32)[1] = t32_flat(((const u32 *)s16)[1]);
    ((u32 *)d32)[2] = n;
    ((u32 *)d32)[3] = s[5];
}

void dispparams_done32(void *tmp)
{
    DPTMP32 *t = (DPTMP32 *)tmp;
    u32 i;
    if (!t)
        return;
    for (i = 0; t->v32 && t->tmp && i < t->n; i++)
        variant_done32(t->v32 + 16 * i, t->tmp[i]);
    t32_mfree(t->v32);
    t32_mfree(t->tmp);
    t32_mfree(t);
}

/* ---- EXCEPINFO: {wCode, wReserved, bstrSource, bstrDescription,
   bstrHelpFile, dwHelpContext, pvReserved, pfnDeferredFillIn, scode}, 32
   bytes both ways; the callee's BSTRs, the caller's to free ---- */

void excepinfo_out32(void *d32, const void *s16)
{
    const u32 *s = (const u32 *)s16;
    u32 *d = (u32 *)d32;
    t32_copy(d32, s16, 32);
    d[1] = (u32)bstr32_from16(s[1], 1);
    d[2] = (u32)bstr32_from16(s[2], 1);
    d[3] = (u32)bstr32_from16(s[3], 1);
    d[6] = 0;                           /* (a 16-bit procedure: not callable from Win32) */
    d[7] = hr32(s[7]);
}

void excepinfo_out16(void *d16, const void *s32)
{
    const u32 *s = (const u32 *)s32;
    u32 *d = (u32 *)d16;
    t32_copy(d16, s32, 32);
    d[1] = bstr16_from32((const wchar *)s[1]);
    d[2] = bstr16_from32((const wchar *)s[2]);
    d[3] = bstr16_from32((const wchar *)s[3]);
    SysFreeString((wchar *)s[1]);
    SysFreeString((wchar *)s[2]);
    SysFreeString((wchar *)s[3]);
    d[6] = 0;
    d[7] = hr16(s[7]);
}
