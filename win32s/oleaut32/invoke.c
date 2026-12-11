/*
 * invoke.c - w16's OLEAUT32 for its own Win32s (ARCHITECTURE.md 12.23a):
 * dispatching to Win32 objects. ITypeInfo::Invoke on a Win32 object
 * cannot be 16-bit TYPELIB's (it would call the object's methods as 16-bit
 * ones): here it finds the FUNCDESC, coerces the arguments to the
 * parameters' types (VariantChangeType, OLE2DISP's) and calls the
 * object's vtable entry (__stdcall, oacall.asm). On it: DispInvoke,
 * DispGetIDsOfNames, DispGetParam, CreateStdDispatch; and
 * CreateDispTypeInfo's INTERFACEDATA made 16-bit.
 */
#include "../ole32/ole32i.h"
#include "oleauti.h"

u32 __cdecl oa_call(void *fn, const u32 *args, u32 n, u32 *edx, double *st0);

#define DISP_E_MEMBERNOTFOUND   0x80020003u
#define DISP_E_PARAMNOTFOUND    0x80020004u
#define DISP_E_TYPEMISMATCH     0x80020005u
#define DISP_E_NONAMEDARGS      0x80020007u
#define DISP_E_EXCEPTION        0x80020009u
#define DISP_E_BADINDEX         0x8002000Bu
#define DISP_E_BADPARAMCOUNT    0x8002000Eu
#define DISPID_PROPERTYPUT      0xFFFFFFFDu
#define VT_VOID 24
#define VT_HRESULT 25
#define VT_PTR 26
#define IDLFLAG_FRETVAL 8

#define D32(p, o) (*(u32 *)((u8 *)(p) + (o)))
#define W16(p, o) (*(u16 *)((u8 *)(p) + (o)))
#define VT(v) W16(v, 0)
#define VD(v) D32(v, 8)

static u32 disp16(const char *name, u32 *cache)
{
    return ole16("OLE2DISP", name, cache);
}

/* ---- VariantChangeType: OLE2DISP's ---- */

static u32 change(void *dest, const void *src, u32 lcid, u32 flags, u32 vt, int ex)
{
    static u32 f, fx;
    u8 s16[16], d16[16], v32[16];
    void *t = 0;
    u32 ps, pd, r;
    T16ARGS a;
    if (!dest || !src)
        return E_INVALIDARG;
    variant_in16(s16, src, &t);
    t32_zero(d16, 16);
    ps = t32_ptr(s16, 16);
    pd = t32_ptr(d16, 16);
    a.n = 0;
    t32_d(&a, pd);
    t32_d(&a, ps);
    if (ex)
        t32_d(&a, lcid);
    t32_w(&a, flags);
    t32_w(&a, vt);
    r = hr32(t32_call(ex ? disp16("VARIANTCHANGETYPEEX", &fx) : disp16("VARIANTCHANGETYPE", &f), &a));
    t32_free(ps);
    t32_free(pd);
    variant_done16(s16, t);
    if (!(r & 0x80000000u)) {
        variant_out32(v32, d16);
        VariantClear(dest);             /* (dest may be src: converted already) */
        t32_copy(dest, v32, 16);
    }
    return r;
}

u32 __stdcall VariantChangeType(void *dest, const void *src, u32 flags, u32 vt)
{
    return change(dest, src, 0, flags, vt, 0);
}

u32 __stdcall VariantChangeTypeEx(void *dest, const void *src, u32 lcid, u32 flags, u32 vt)
{
    return change(dest, src, lcid, flags, vt, 1);
}

/* ---- calling a type info's methods ---- */

typedef u32 (__stdcall *TI1)(void *, void *);
typedef u32 (__stdcall *TI2)(void *, u32, void *);
typedef void (__stdcall *TIR)(void *, void *);
#define VTBL(o) (*(void ***)(o))

static u32 arg_size(u16 vt)
{
    switch (vt) {
    case VT_R8: case VT_DATE: case VT_CY: return 2;
    case VT_VARIANT: return 4;
    }
    return 1;
}

/* a coerced argument's value pushed */
static u32 push_value(u32 *a, u32 n, const void *v, u16 vt)
{
    switch (vt) {
    case VT_I2: case VT_BOOL:
        a[n++] = (u32)(s32)(s16)W16(v, 8);
        break;
    case VT_UI1:
        a[n++] = *((const u8 *)v + 8);
        break;
    case VT_R8: case VT_DATE: case VT_CY:
        a[n++] = D32(v, 8);
        a[n++] = D32(v, 12);
        break;
    case VT_VARIANT:
        a[n++] = D32(v, 0);
        a[n++] = D32(v, 4);
        a[n++] = D32(v, 8);
        a[n++] = D32(v, 12);
        break;
    default:
        a[n++] = D32(v, 8);
        break;
    }
    return n;
}

static void excep(void *ei, u32 hr)
{
    if (ei) {
        t32_zero(ei, 32);
        D32(ei, 28) = hr;               /* scode */
    }
}

static u32 native_invoke(void *ti, void *inst, u32 memid, u32 flags, u32 *dp,
                         void *res, void *ei, u32 *argerr)
{
    void *ta = 0, *fd = 0;
    u8 tv[32][16], retbuf[16];
    u32 a[96], n = 0, i, nf, np, nin, nopt, cargs, r, edx = 0, hasret = 0;
    u16 retvt, rpt = 0;
    double st = 0;
    u8 *params;
    if (!inst || !dp)
        return E_INVALIDARG;
    if (((TI1)VTBL(ti)[3])(ti, &ta) || !ta)
        return E_FAIL;
    nf = W16(ta, 44);
    if (D32(ta, 40) == 5 && W16(ta, 48)) {
        /* a coclass (CreateDispTypeInfo's): its interface's functions */
        typedef u32 (__stdcall *RT)(void *, u32, u32 *);
        typedef u32 (__stdcall *RI)(void *, u32, void **);
        u32 href = 0;
        void *iti = 0;
        ((TIR)VTBL(ti)[19])(ti, ta);
        if (((RT)VTBL(ti)[8])(ti, 0, &href) || ((RI)VTBL(ti)[14])(ti, href, &iti) || !iti)
            return DISP_E_MEMBERNOTFOUND;
        r = native_invoke(iti, inst, memid, flags, dp, res, ei, argerr);
        ((u32 (__stdcall *)(void *))VTBL(iti)[2])(iti);
        return r;
    }
    for (i = 0; i < nf; i++) {
        if (((TI2)VTBL(ti)[5])(ti, i, &fd) || !fd)
            continue;
        if (D32(fd, 0) == memid && (D32(fd, 16) & flags))
            break;
        ((TIR)VTBL(ti)[20])(ti, fd);
        fd = 0;
    }
    ((TIR)VTBL(ti)[19])(ti, ta);
    if (!fd)
        return DISP_E_MEMBERNOTFOUND;
    if (D32(fd, 12) > 1) {              /* (only FUNC_VIRTUAL, FUNC_PUREVIRTUAL: a vtable) */
        ((TIR)VTBL(ti)[20])(ti, fd);
        return DISP_E_MEMBERNOTFOUND;
    }
    np = W16(fd, 24);
    nopt = W16(fd, 26);
    params = (u8 *)D32(fd, 8);
    retvt = W16(fd, 36);
    nin = np;
    if (retvt == VT_HRESULT && np && (W16(params + 16 * (np - 1), 12) & IDLFLAG_FRETVAL)) {
        hasret = 1;
        nin = np - 1;
        rpt = D32(params + 16 * (np - 1), 0) ? W16(D32(params + 16 * (np - 1), 0), 4) : VT_VARIANT;
    }
    cargs = dp[2];
    if (dp[3] && !(dp[3] == 1 && dp[1] && *(u32 *)dp[1] == DISPID_PROPERTYPUT)) {
        ((TIR)VTBL(ti)[20])(ti, fd);
        return DISP_E_NONAMEDARGS;
    }
    if (cargs > nin || nin > 32) {
        ((TIR)VTBL(ti)[20])(ti, fd);
        return DISP_E_BADPARAMCOUNT;
    }
    if (cargs + nopt < nin) {
        ((TIR)VTBL(ti)[20])(ti, fd);
        return DISP_E_BADPARAMCOUNT;    /* (too few too: 3.1's Win32s) */
    }
    a[n++] = (u32)inst;
    r = S_OK;
    for (i = 0; i < nin; i++) {
        u8 *ed = params + 16 * i;
        u16 vt = W16(ed, 4);
        const u8 *src;
        u8 missing[16];
        VariantInit(tv[i]);
        if (i < cargs)
            src = (const u8 *)dp[0] + 16 * (cargs - 1 - i);
        else {
            t32_zero(missing, 16);
            VT(missing) = VT_ERROR;
            D32(missing, 8) = DISP_E_PARAMNOTFOUND;
            src = missing;
        }
        if (vt == VT_PTR) {
            u16 pt = D32(ed, 0) ? W16(D32(ed, 0), 4) : VT_VARIANT;
            if (pt == VT_VARIANT)
                a[n++] = VT(src) == (VT_BYREF | VT_VARIANT) ? VD(src) : (u32)src;
            else if (VT(src) == (VT_BYREF | pt))
                a[n++] = VD(src);
            else {
                r = DISP_E_TYPEMISMATCH;
                if (argerr)
                    *argerr = cargs - 1 - i;
                break;
            }
            continue;
        }
        if (vt == VT_VARIANT) {
            n = push_value(a, n, src, VT_VARIANT);
            continue;
        }
        if (VariantChangeType(tv[i], src, 0, vt)) {
            r = DISP_E_TYPEMISMATCH;
            if (argerr)
                *argerr = cargs - 1 - i;
            break;
        }
        n = push_value(a, n, tv[i], vt);
        (void)arg_size;
    }
    if (!r) {
        u32 fn = ((u32 *)VTBL(inst))[W16(fd, 28) / 4];
        int fl = !hasret && (retvt == VT_R4 || retvt == VT_R8 || retvt == VT_DATE);
        t32_zero(retbuf, 16);
        if (hasret)
            a[n++] = (u32)retbuf;
        r = oa_call((void *)fn, a, n, &edx, fl ? &st : 0);
        if (retvt == VT_HRESULT) {
            if (r & 0x80000000u) {
                excep(ei, r);
                r = DISP_E_EXCEPTION;
            } else if (hasret && res) {
                VariantClear(res);
                if (rpt == VT_VARIANT)
                    t32_copy(res, retbuf, 16);
                else {
                    VT(res) = rpt;
                    t32_copy((u8 *)res + 8, retbuf, 8);
                }
                r = S_OK;
            } else
                r = S_OK;
        } else {
            u32 ret = r;
            r = S_OK;
            if (res && retvt != VT_VOID) {
                VariantClear(res);
                VT(res) = retvt;
                if (fl) {
                    if (retvt == VT_R4) {
                        float x = (float)st;
                        D32(res, 8) = *(u32 *)&x;
                    } else
                        *(double *)((u8 *)res + 8) = st;
                } else {
                    D32(res, 8) = ret;
                    if (retvt == VT_CY)
                        D32(res, 12) = edx;
                }
            }
        }
    }
    for (i = 0; i < nin; i++)
        VariantClear(tv[i]);
    ((TIR)VTBL(ti)[20])(ti, fd);
    return r;
}

/* the generated proxies' ITypeInfo::Invoke (ifaces.spec: L): on a Win32
   object, native; a 16-bit caller of a Win32 type info: not carried */
u32 __stdcall ITypeInfo_Invoke_32(void *ti, void *inst, u32 memid, u32 flags, u32 *dp,
                                  void *res, void *ei, u32 *argerr)
{
    return native_invoke(ti, inst, memid, flags & 0xFFFFu, dp, res, ei, argerr);
}

u32 __stdcall ITypeInfo_Invoke_16(u32 w0, u32 w1, u32 w2, u32 w3, u32 w4, u32 w5, u32 w6,
                                  u32 w7, u32 w8, u32 w9, u32 w10, u32 w11, u32 w12, u32 w13,
                                  u32 w14)
{
    (void)w0; (void)w1; (void)w2; (void)w3; (void)w4; (void)w5; (void)w6; (void)w7;
    (void)w8; (void)w9; (void)w10; (void)w11; (void)w12; (void)w13; (void)w14;
    return 0x80000001u;                 /* (E_NOTIMPL, 16-bit) */
}

u32 __stdcall DispInvoke(void *inst, void *ti, u32 memid, u32 flags, u32 *dp, void *res,
                         void *ei, u32 *argerr)
{
    typedef u32 (__stdcall *INV)(void *, void *, u32, u32, u32 *, void *, void *, u32 *);
    if (!ti)
        return E_INVALIDARG;
    return ((INV)VTBL(ti)[11])(ti, inst, memid, flags & 0xFFFFu, dp, res, ei, argerr);
}

u32 __stdcall DispGetIDsOfNames(void *ti, wchar **names, u32 n, s32 *ids)
{
    typedef u32 (__stdcall *GIN)(void *, wchar **, u32, s32 *);
    if (!ti)
        return E_INVALIDARG;
    return ((GIN)VTBL(ti)[10])(ti, names, n, ids);
}

u32 __stdcall DispGetParam(u32 *dp, u32 pos, u32 vt, void *res, u32 *argerr)
{
    u32 i, idx = 0xFFFFFFFFu, r;
    if (!dp || !res)
        return E_INVALIDARG;
    for (i = 0; dp[1] && i < dp[3]; i++)
        if (((u32 *)dp[1])[i] == pos)
            idx = i;
    if (idx == 0xFFFFFFFFu) {
        if (pos >= dp[2] - dp[3])
            return DISP_E_PARAMNOTFOUND;
        idx = dp[2] - 1 - pos;
    }
    VariantInit(res);
    r = VariantChangeType(res, (u8 *)dp[0] + 16 * idx, 0, vt & 0xFFFFu);
    if (r) {
        if (argerr)
            *argerr = idx;
        return DISP_E_TYPEMISMATCH;
    }
    return S_OK;
}

/* ---- CreateStdDispatch: IDispatch over a type info and an object ---- */

typedef struct {
    const FP *unk;                      /* the inner IUnknown */
    const FP *disp;
    u32 refs;
    void *outer, *inst, *ti;
} SD;

static const u8 IID_IUnknown_[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };
static const u8 IID_IDispatch_[16] = { 0, 4, 2, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };

static int same16(const void *a, const void *b)
{
    const u8 *x = (const u8 *)a, *y = (const u8 *)b;
    u32 i;
    for (i = 0; i < 16; i++)
        if (x[i] != y[i])
            return 0;
    return 1;
}

static u32 __stdcall sdu_qi(SD **t, const void *iid, void **pv)
{
    SD *s = (SD *)t;
    if (!pv)
        return E_POINTER;
    if (iid && same16(iid, IID_IUnknown_))
        *pv = &s->unk;
    else if (iid && same16(iid, IID_IDispatch_))
        *pv = &s->disp;
    else {
        *pv = 0;
        return E_NOINTERFACE;
    }
    s->refs++;
    return S_OK;
}

static u32 __stdcall sdu_addref(SD **t) { return ++((SD *)t)->refs; }

static u32 __stdcall sdu_release(SD **t)
{
    SD *s = (SD *)t;
    u32 r = --s->refs;
    if (!r) {
        ((u32 (__stdcall *)(void *))VTBL(s->ti)[2])(s->ti);
        t32_mfree(s);
    }
    return r;
}

#define SDD(t) ((SD *)((u8 *)(t) - 4))

static u32 __stdcall sdd_qi(void *t, const void *iid, void **pv)
{
    SD *s = SDD(t);
    if (s->outer)
        return ((u32 (__stdcall *)(void *, const void *, void **))VTBL(s->outer)[0])(s->outer, iid, pv);
    return sdu_qi((SD **)s, iid, pv);
}

static u32 __stdcall sdd_addref(void *t)
{
    SD *s = SDD(t);
    return s->outer ? ((u32 (__stdcall *)(void *))VTBL(s->outer)[1])(s->outer) : sdu_addref((SD **)s);
}

static u32 __stdcall sdd_release(void *t)
{
    SD *s = SDD(t);
    return s->outer ? ((u32 (__stdcall *)(void *))VTBL(s->outer)[2])(s->outer) : sdu_release((SD **)s);
}

static u32 __stdcall sdd_count(void *t, u32 *n)
{
    (void)t;
    if (!n)
        return E_INVALIDARG;
    *n = 1;
    return S_OK;
}

static u32 __stdcall sdd_typeinfo(void *t, u32 i, u32 lcid, void **pp)
{
    SD *s = SDD(t);
    (void)lcid;
    if (!pp)
        return E_INVALIDARG;
    *pp = 0;
    if (i)
        return DISP_E_BADINDEX;
    ((u32 (__stdcall *)(void *))VTBL(s->ti)[1])(s->ti);
    *pp = s->ti;
    return S_OK;
}

static u32 __stdcall sdd_ids(void *t, const void *iid, wchar **names, u32 n, u32 lcid, s32 *ids)
{
    (void)iid; (void)lcid;
    return DispGetIDsOfNames(SDD(t)->ti, names, n, ids);
}

static u32 __stdcall sdd_invoke(void *t, u32 id, const void *iid, u32 lcid, u32 flags, u32 *dp,
                                void *res, void *ei, u32 *argerr)
{
    SD *s = SDD(t);
    (void)iid; (void)lcid;
    return DispInvoke(s->inst, s->ti, id, flags, dp, res, ei, argerr);
}

static const FP sd_unk[3] = { (FP)sdu_qi, (FP)sdu_addref, (FP)sdu_release };
static const FP sd_disp[7] = { (FP)sdd_qi, (FP)sdd_addref, (FP)sdd_release, (FP)sdd_count,
                               (FP)sdd_typeinfo, (FP)sdd_ids, (FP)sdd_invoke };

u32 __stdcall CreateStdDispatch(void *outer, void *inst, void *ti, void **out)
{
    SD *s;
    if (!inst || !ti || !out)
        return E_INVALIDARG;
    s = (SD *)t32_alloc(sizeof *s);
    *out = s;
    if (!s)
        return E_OUTOFMEMORY;
    s->unk = sd_unk;
    s->disp = sd_disp;
    s->refs = 1;
    s->outer = outer;
    s->inst = inst;
    s->ti = ti;
    ((u32 (__stdcall *)(void *))VTBL(ti)[1])(ti);
    return S_OK;
}

/* ---- CreateDispTypeInfo: INTERFACEDATA {METHODDATA *, cMembers},
   METHODDATA {szName, ppdata, dispid, iMeth, cc, cArgs, wFlags, vtReturn}
   (Win32 28 bytes, 16-bit 22), PARAMDATA {szName, vt} (8, 6) ---- */

extern IFDESC if_ITypeInfo;

u32 __stdcall CreateDispTypeInfo(const u32 *idata, u32 lcid, void **out)
{
    static u32 f;
    const u8 *md;
    u32 nm, i, k, size, np = 0, off, p16, pin, pout, v = 0, r;
    u8 *b;
    T16ARGS a;
    if (!idata || !out)
        return E_INVALIDARG;
    md = (const u8 *)idata[0];
    nm = idata[1];
    size = 6 + nm * 22;
    for (i = 0; i < nm; i++) {
        u32 c = D32(md + 28 * i, 20);
        const u8 *pd = (const u8 *)D32(md + 28 * i, 4);
        np += c;
        size += wlen((const wchar *)D32(md + 28 * i, 0)) + 1 + c * 6;
        for (k = 0; pd && k < c; k++)
            size += wlen((const wchar *)D32(pd + 8 * k, 0)) + 1;
    }
    b = (u8 *)t32_alloc(size);
    if (!b)
        return E_OUTOFMEMORY;
    p16 = t32_ptr(b, size);
    /* the INTERFACEDATA first, then the METHODDATAs, the PARAMDATAs and
       the names */
    D32(b, 0) = p16 + 6;
    W16(b, 4) = (u16)nm;
    off = 6 + nm * 22;
    for (i = 0; i < nm; i++) {
        const u8 *m = md + 28 * i;
        u8 *d = b + 6 + 22 * i;
        u32 c = D32(m, 20);
        const u8 *pd = (const u8 *)D32(m, 4);
        u32 poff = off;
        off += c * 6;
        for (k = 0; pd && k < c; k++) {
            const wchar *pn = (const wchar *)D32(pd + 8 * k, 0);
            u32 l = wlen(pn), z;
            D32(b + poff + 6 * k, 0) = pn ? p16 + off : 0;
            W16(b + poff + 6 * k, 4) = W16(pd + 8 * k, 4);
            for (z = 0; z < l; z++)
                b[off + z] = pn[z] < 256 ? (u8)pn[z] : '?';
            b[off + l] = 0;
            off += l + 1;
        }
        {
            const wchar *mn = (const wchar *)D32(m, 0);
            u32 l = wlen(mn), z;
            D32(d, 0) = mn ? p16 + off : 0;
            for (z = 0; z < l; z++)
                b[off + z] = mn[z] < 256 ? (u8)mn[z] : '?';
            b[off + l] = 0;
            off += l + 1;
        }
        D32(d, 4) = c ? p16 + poff : 0;
        D32(d, 8) = D32(m, 8);          /* dispid */
        W16(d, 12) = (u16)D32(m, 12);   /* iMeth */
        W16(d, 14) = (u16)D32(m, 16);   /* cc */
        W16(d, 16) = (u16)c;
        W16(d, 18) = W16(m, 24);        /* wFlags */
        W16(d, 20) = W16(m, 26);        /* vtReturn */
    }
    (void)np;
    pin = p16;
    pout = t32_ptr(&v, 4);
    a.n = 0;
    t32_d(&a, pin);
    t32_d(&a, lcid);
    t32_d(&a, pout);
    r = hr32(t32_call(disp16("CREATEDISPTYPEINFO", &f), &a));
    t32_free(pout);
    /* (the 16-bit copy stays: the type info keeps pointing at its names;
       a GetIDsOfNames after it was freed faulted in OLE2NLS) */
    *out = (r & 0x80000000u) ? 0 : p32_get(v, &if_ITypeInfo);
    return r;
}
