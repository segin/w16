/*
 * w32a.c - W32A.EXE, a Win32 probe of Win32s's OLEAUT32 (ARCHITECTURE.md
 * 12.23a) called with real arguments: BSTRs, a SafeArray (its bounds, its
 * elements' order, Redim), VARIANT conversions, STDOLE.TLB's type
 * information (attributes, functions, names: the 16-bit layouts w16
 * converts), and dispatching to a Win32 object (CreateDispTypeInfo,
 * CreateStdDispatch, IDispatch::Invoke). C:\W32A.LOG gets a line each;
 * C:\W32A.END when done. Built by tests/win32s/w32arun.sh.
 */
#define COBJMACROS
#define NONAMELESSUNION                 /* (C: V_VT and the rest through the named unions) */
#include <windows.h>
#include <ole2.h>
#include <oleauto.h>

int memcmp(const void *a, const void *b, size_t n)
{
    const BYTE *x = (const BYTE *)a, *y = (const BYTE *)b;
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x < *y ? -1 : 1;
    return 0;
}

static void put(const char *s)
{
    DWORD n;
    HANDLE f = CreateFileA("C:\\W32A.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, s, lstrlenA(s), &n, NULL);
    CloseHandle(f);
}

static void line(const char *what, DWORD v)
{
    char b[120];
    wsprintfA(b, "%s %08lX\r\n", what, v);
    put(b);
}

static void wtext(const char *what, const WCHAR *w)
{
    char b[200];
    int i, n = wsprintfA(b, "%s ", what);
    for (i = 0; w && w[i] && n < 190; i++)
        b[n++] = w[i] < 128 ? (char)w[i] : '?';
    b[n++] = '\r';
    b[n++] = '\n';
    b[n] = 0;
    put(b);
}

static WCHAR *wz(WCHAR *b, const char *a)
{
    int i;
    for (i = 0; a[i]; i++)
        b[i] = (BYTE)a[i];
    b[i] = 0;
    return b;
}

/* the Win32 object CreateStdDispatch dispatches to: IUnknown's three,
   then Add(a, b), returning a + b */
static ULONG STDMETHODCALLTYPE o_addref(void *t) { (void)t; return 1; }
static HRESULT STDMETHODCALLTYPE o_qi(void *t, REFIID r, void **pv) { (void)t; (void)r; *pv = NULL; return E_NOINTERFACE; }
static LONG STDMETHODCALLTYPE o_add(void *t, LONG a, LONG b) { (void)t; return a + b; }
static void *o_vtbl[4] = { (void *)o_qi, (void *)o_addref, (void *)o_addref, (void *)o_add };
static void *obj = o_vtbl;

void w32amain(void)
{
    WCHAR w[64], w2[64];
    BSTR b, b2;
    SAFEARRAY *sa;
    SAFEARRAYBOUND sb[2];
    LONG idx[2], v, lb, ub, *pd;
    VARIANT va, vb;
    ITypeLib *tl = NULL;
    ITypeInfo *ti = NULL;
    TYPEATTR *ta;
    FUNCDESC *fd;
    TLIBATTR *la;
    BSTR names[8];
    UINT nn, i, k, cnt;
    char path[MAX_PATH], buf[96];
    double d;
    short s;
    HRESULT r;

    CloseHandle(CreateFileA("C:\\W32A.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    line("build", OaBuildVersion());
    line("init", OleInitialize(NULL));

    /* BSTRs */
    b = SysAllocString(wz(w, "hello"));
    line("bstr.len", SysStringLen(b));
    line("bstr.bytes", SysStringByteLen(b));
    line("bstr.realloc", SysReAllocString(&b, wz(w, "hello, world")));
    line("bstr.len2", SysStringLen(b));
    SysFreeString(b);
    b = SysAllocStringLen(NULL, 5);
    line("bstr.null.len", SysStringLen(b));
    SysFreeString(b);

    /* a SafeArray of 3 x 4 LONGs */
    sb[0].cElements = 3; sb[0].lLbound = 1;
    sb[1].cElements = 4; sb[1].lLbound = 10;
    sa = SafeArrayCreate(VT_I4, 2, sb);
    line("sa.ok", sa != NULL);
    if (sa) {
        line("sa.dims", SafeArrayGetDim(sa));
        line("sa.elsize", SafeArrayGetElemsize(sa));
        SafeArrayGetUBound(sa, 1, &ub);
        SafeArrayGetLBound(sa, 2, &lb);
        line("sa.ubound1", (DWORD)ub);
        line("sa.lbound2", (DWORD)lb);
        line("sa.badindex", SafeArrayGetUBound(sa, 3, &ub));
        for (idx[0] = 1; idx[0] <= 3; idx[0]++)
            for (idx[1] = 10; idx[1] <= 13; idx[1]++) {
                v = idx[0] * 100 + idx[1];
                SafeArrayPutElement(sa, idx, &v);
            }
        idx[0] = 2; idx[1] = 12;
        v = 0;
        line("sa.get", SafeArrayGetElement(sa, idx, &v));
        line("sa.value", (DWORD)v);
        line("sa.access", SafeArrayAccessData(sa, (void **)&pd));
        line("sa.data1", (DWORD)pd[1]);     /* (the order: which index varies fastest) */
        line("sa.data3", (DWORD)pd[3]);
        line("sa.locked", SafeArrayDestroy(sa));
        SafeArrayUnaccessData(sa);
        sb[0].cElements = 2; sb[0].lLbound = 10;
        line("sa.redim", SafeArrayRedim(sa, sb));
        SafeArrayGetUBound(sa, 2, &ub);
        line("sa.redim.ubound2", (DWORD)ub);
        line("sa.destroy", SafeArrayDestroy(sa));
    }

    /* VARIANTs */
    VariantInit(&va);
    VariantInit(&vb);
    V_VT(&va) = VT_I4;
    V_I4(&va) = 123;
    line("var.tobstr", VariantChangeType(&vb, &va, 0, VT_BSTR));
    line("var.tobstr.vt", V_VT(&vb));
    wtext("var.tobstr.text", V_BSTR(&vb));
    line("var.tor8", VariantChangeType(&va, &vb, 0, VT_R8));
    line("var.tor8.vt", V_VT(&va));
    line("var.tor8.is123", V_R8(&va) == 123.0);
    line("var.clear", VariantClear(&vb));
    line("var.bad", VariantChangeType(&vb, &va, 0, VT_DISPATCH));
    b = NULL;
    line("var.bstrfromr8", VarBstrFromR8(3.5, 0x409, 0, &b));
    wtext("var.bstrfromr8.text", b);
    SysFreeString(b);
    v = 0;
    line("var.i4fromstr", VarI4FromStr(wz(w, "42"), 0x409, 0, &v));
    line("var.i4fromstr.value", (DWORD)v);
    s = 0;
    line("var.boolfromi4", VarBoolFromI4(5, &s));
    line("var.boolfromi4.value", (WORD)s);
    line("var.i2fromr8.overflow", VarI2FromR8(100000.0, &s));

    /* STDOLE.TLB's type information */
    GetSystemDirectoryA(path, sizeof path);
    lstrcatA(path, "\\STDOLE.TLB");
    for (i = 0; path[i]; i++)
        w2[i] = (BYTE)path[i];
    w2[i] = 0;
    r = LoadTypeLib(w2, &tl);
    line("tlb", r);
    if (tl) {
        cnt = ITypeLib_GetTypeInfoCount(tl);
        line("tlb.count", cnt);
        if (ITypeLib_GetLibAttr(tl, &la) == S_OK) {
            StringFromGUID2(&la->guid, w, 64);
            wtext("tlb.guid", w);
            line("tlb.syskind", la->syskind);
            line("tlb.version", (la->wMajorVerNum << 16) | la->wMinorVerNum);
            line("tlb.flags", la->wLibFlags);
            ITypeLib_ReleaseTLibAttr(tl, la);
        }
        for (i = 0; i < cnt && i < 6; i++) {
            TYPEKIND tk;
            b = NULL;
            ITypeLib_GetDocumentation(tl, i, &b, NULL, NULL, NULL);
            wtext("type.name", b);
            SysFreeString(b);
            ITypeLib_GetTypeInfoType(tl, i, &tk);
            line("type.kind", tk);
            if (ITypeLib_GetTypeInfo(tl, i, &ti) != S_OK)
                continue;
            if (ITypeInfo_GetTypeAttr(ti, &ta) == S_OK) {
                StringFromGUID2(&ta->guid, w, 64);
                wtext("type.guid", w);
                line("type.typekind", ta->typekind);
                line("type.funcs", ta->cFuncs);
                line("type.vars", ta->cVars);
                line("type.impl", ta->cImplTypes);
                line("type.vft", ta->cbSizeVft);
                line("type.flags", ta->wTypeFlags);
                line("type.version", (ta->wMajorVerNum << 16) | ta->wMinorVerNum);
                line("type.alias.vt", ta->tdescAlias.vt);
                for (k = 0; k < 8; k++) {        /* (to the first failure, not cFuncs) */
                    if (ITypeInfo_GetFuncDesc(ti, k, &fd) != S_OK)
                        continue;
                    nn = 0;
                    ITypeInfo_GetNames(ti, fd->memid, names, 8, &nn);
                    wsprintfA(buf, "func %lX inv %d kind %d cc %d params %d opt %d vft %d ret %d",
                              fd->memid, fd->invkind, fd->funckind, fd->callconv, fd->cParams,
                              fd->cParamsOpt, fd->oVft, fd->elemdescFunc.tdesc.vt);
                    line(buf, nn);
                    if (nn)
                        wtext("func.name", names[0]);
                    while (nn)
                        SysFreeString(names[--nn]);
                    if (fd->cParams)
                        line("func.param0.vt", fd->lprgelemdescParam[0].tdesc.vt);
                    ITypeInfo_ReleaseFuncDesc(ti, fd);
                }
                ITypeInfo_ReleaseTypeAttr(ti, ta);
            }
            ITypeInfo_Release(ti);
            ti = NULL;
        }
        ITypeLib_Release(tl);
    }

    /* dispatching to a Win32 object */
    {
        PARAMDATA pd2[2];
        METHODDATA md;
        INTERFACEDATA id;
        IUnknown *u = NULL;
        IDispatch *dp = NULL;
        WCHAR wn[8];
        LPOLESTR nm = wn;
        DISPID did = 0;
        DISPPARAMS dps;
        VARIANT args[2], res;
        UINT aerr = 0;
        pd2[0].szName = wz(w, "a"); pd2[0].vt = VT_I4;
        pd2[1].szName = wz(w2, "b"); pd2[1].vt = VT_I4;
        md.szName = wz(wn, "Add");
        md.ppdata = pd2;
        md.dispid = 7;
        md.iMeth = 3;
        md.cc = CC_STDCALL;
        md.cArgs = 2;
        md.wFlags = DISPATCH_METHOD;
        md.vtReturn = VT_I4;
        id.pmethdata = &md;
        id.cMembers = 1;
        line("dti", CreateDispTypeInfo(&id, 0x409, &ti));
        if (ti) {
            line("stddisp", CreateStdDispatch(NULL, &obj, ti, &u));
            if (u) {
                line("stddisp.qi", IUnknown_QueryInterface(u, &IID_IDispatch, (void **)&dp));
                if (dp) {
                    line("disp.ids", IDispatch_GetIDsOfNames(dp, &IID_NULL, &nm, 1, 0x409, &did));
                    line("disp.id", (DWORD)did);
                    VariantInit(&args[0]);
                    VariantInit(&args[1]);
                    V_VT(&args[1]) = VT_I4; V_I4(&args[1]) = 2;      /* a (the last is the first) */
                    V_VT(&args[0]) = VT_I2; V_I2(&args[0]) = 3;      /* b, coerced */
                    dps.rgvarg = args;
                    dps.rgdispidNamedArgs = NULL;
                    dps.cArgs = 2;
                    dps.cNamedArgs = 0;
                    VariantInit(&res);
                    line("disp.invoke", IDispatch_Invoke(dp, did, &IID_NULL, 0x409, DISPATCH_METHOD,
                                                         &dps, &res, NULL, &aerr));
                    line("disp.result.vt", V_VT(&res));
                    line("disp.result", (DWORD)V_I4(&res));
                    dps.cArgs = 1;
                    line("disp.badcount", IDispatch_Invoke(dp, did, &IID_NULL, 0x409, DISPATCH_METHOD,
                                                           &dps, &res, NULL, &aerr));
                    IDispatch_Release(dp);
                }
                IUnknown_Release(u);
            }
            ITypeInfo_Release(ti);
        }
    }

    (void)d;
    OleUninitialize();
    put("W32A end\r\n");
    CloseHandle(CreateFileA("C:\\W32A.END", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    ExitProcess(0);
}
