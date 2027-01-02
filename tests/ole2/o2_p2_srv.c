/* p2_srv.c - Part 2 server (based on pair_srv.c): registers CLSID_P2SRV,
   implements IClassFactory + IParseDisplayName on factory, and IPersistFile +
   IOleItemContainer + IOleObject on the document object, plus a nested
   IOleItemContainer on "Item1" to test file!Item1!SubItem. Logs every call
   with a monotonic sequence number to C:\P2_SRV.LOG.
   Build: wcl -q -ml -zw -bt=windows -l=windows p2_srv.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

#define API_ STDMETHODCALLTYPE __loadds
static const GUID CLSID_P2SRV = {0x16160002L, 0x1616, 0x1616, {0x80,0x00,0x16,0x16,0x16,0x16,0x16,0x16}};
#define STDID(nm, v) static const GUID nm = {v, 0, 0, {0xC0,0,0,0,0,0,0,0x46}}
STDID(I_Unk,   0x000L);
STDID(I_CF,    0x001L);
STDID(I_PF,    0x10BL);
STDID(I_Per,   0x10CL);
STDID(I_PDN,   0x11AL);
STDID(I_Cont,  0x11BL);
STDID(I_ItemC, 0x11CL);
STDID(I_OleObj,0x112L);

static int g_seq = 0;
static DWORD g_rotReg = 0, g_cfReg = 0;

static void say(LPCSTR fmt, ...)
{
    char t[220];
    char line[240];
    HFILE h = _lopen("C:\\P2_SRV.LOG", OF_READWRITE | OF_SHARE_DENY_NONE);
    if (h == HFILE_ERROR) h = _lcreat("C:\\P2_SRV.LOG", 0);
    if (h == HFILE_ERROR) return;
    wvsprintf(t, fmt, (LPSTR)(&fmt + 1));
    wsprintf(line, "[%02d] %s\r\n", ++g_seq, (LPSTR)t);
    _llseek(h, 0, 2);
    _lwrite(h, line, lstrlen(line));
    _lclose(h);
}
static int is_iid(REFIID a, const GUID FAR* b) { return _fmemcmp(a, b, 16) == 0; }

/* ---- Sub-item ("Item1") supporting IOleItemContainer for 2-level file!Item1!SubItem ---- */
static DWORD g_subRefs = 1;
static HRESULT API_ sub_qi(IOleItemContainer FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (is_iid(r, &I_Unk) || is_iid(r, &I_PDN) || is_iid(r, &I_Cont) || is_iid(r, &I_ItemC)) {
        *pp = p; g_subRefs++; return NOERROR;
    }
    *pp = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ sub_ar(IOleItemContainer FAR* p) { (void)p; return ++g_subRefs; }
static ULONG API_ sub_rl(IOleItemContainer FAR* p) { (void)p; return --g_subRefs; }
static HRESULT API_ sub_pdn(IOleItemContainer FAR* p, LPBC pbc, LPSTR sz, ULONG FAR* pe, LPMONIKER FAR* ppmk)
{
    (void)p;(void)pbc;
    say("Item1::ParseDisplayName('%s')", sz);
    *pe = lstrlen(sz);
    return CreateItemMoniker("!", sz, ppmk);
}
static HRESULT API_ sub_eo(IOleItemContainer FAR* p, DWORD f, LPENUMUNKNOWN FAR* pp) { (void)p;(void)f; *pp=NULL; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ sub_lc(IOleItemContainer FAR* p, BOOL f) { (void)p; say("Item1::LockContainer(%d)", f); return NOERROR; }
static HRESULT API_ sub_go(IOleItemContainer FAR* p, LPSTR sz, DWORD spd, LPBC pbc, REFIID riid, LPVOID FAR* pp)
{
    (void)p;(void)pbc;
    say("Item1::GetObject('%s', speed=%lu)", sz, spd);
    if (lstrcmpi(sz, "SubItem") == 0) {
        if (is_iid(riid, &I_Unk)) { *pp = p; g_subRefs++; return NOERROR; }
        *pp = NULL; return ResultFromScode(E_NOINTERFACE);
    }
    *pp = NULL; return ResultFromScode(MK_E_NOOBJECT);
}
static HRESULT API_ sub_gos(IOleItemContainer FAR* p, LPSTR sz, LPBC pbc, REFIID riid, LPVOID FAR* pp)
{
    (void)p;(void)pbc;(void)riid;
    say("Item1::GetObjectStorage('%s')", sz);
    *pp = NULL; return ResultFromScode(MK_E_NOSTORAGE);
}
static HRESULT API_ sub_ir(IOleItemContainer FAR* p, LPSTR sz)
{
    (void)p;
    say("Item1::IsRunning('%s')", sz);
    return lstrcmpi(sz, "SubItem") == 0 ? NOERROR : ResultFromScode(S_FALSE);
}
static IOleItemContainerVtbl g_subVtbl = { sub_qi, sub_ar, sub_rl, sub_pdn, sub_eo, sub_lc, sub_go, sub_gos, sub_ir };
static IOleItemContainer g_subItem = { &g_subVtbl };

/* ---- Document objects (2 slots so unregistered bind doesn't clobber registered doc) ---- */
typedef struct {
    IPersistFileVtbl FAR* pf;
    IOleItemContainerVtbl FAR* ic;
    DWORD refs;
    DWORD rotReg;
    char curFile[80];
} DOCOBJ;
static DOCOBJ g_docs[2];
static int g_nDocs = 0;

static HRESULT doc_qi(DOCOBJ FAR* d, REFIID r, LPVOID FAR* pp)
{
    say("Doc::QI(%04lX)", r->Data1);
    if (is_iid(r, &I_Unk) || is_iid(r, &I_Per) || is_iid(r, &I_PF)) { *pp = &d->pf; d->refs++; return NOERROR; }
    if (is_iid(r, &I_PDN) || is_iid(r, &I_Cont) || is_iid(r, &I_ItemC)) { *pp = &d->ic; d->refs++; return NOERROR; }
    *pp = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG doc_rl(DOCOBJ FAR* d)
{
    if (--d->refs == 0) {
        say("Doc::Release -> 0");
        if (d->rotReg) {
            LPRUNNINGOBJECTTABLE prot = NULL;
            if (GetRunningObjectTable(0, &prot) == 0 && prot) {
                prot->lpVtbl->Revoke(prot, d->rotReg);
                prot->lpVtbl->Release(prot);
            }
            d->rotReg = 0;
        }
        if (g_docs[0].refs == 0 && g_docs[1].refs == 0) PostQuitMessage(0);
    }
    return d->refs;
}
#define DOC_FROM_PF(p) ((DOCOBJ FAR*)(p))
#define DOC_FROM_IC(p) ((DOCOBJ FAR*)((BYTE FAR*)(p) - sizeof(IPersistFileVtbl FAR*)))
static HRESULT API_ pf_qi(IPersistFile FAR* p, REFIID r, LPVOID FAR* pp) { return doc_qi(DOC_FROM_PF(p), r, pp); }
static ULONG   API_ pf_ar(IPersistFile FAR* p) { return ++DOC_FROM_PF(p)->refs; }
static ULONG   API_ pf_rl(IPersistFile FAR* p) { return doc_rl(DOC_FROM_PF(p)); }
static HRESULT API_ pf_cid(IPersistFile FAR* p, LPCLSID c) { (void)p; *c = CLSID_P2SRV; return NOERROR; }
static HRESULT API_ pf_dir(IPersistFile FAR* p) { (void)p; return ResultFromScode(S_FALSE); }
static HRESULT API_ pf_load(IPersistFile FAR* p, LPCSTR fn, DWORD mode)
{
    DOCOBJ FAR* d = DOC_FROM_PF(p);
    LPRUNNINGOBJECTTABLE prot = NULL;
    LPMONIKER pmk = NULL;
    lstrcpyn(d->curFile, fn, sizeof(d->curFile));
    say("Doc::IPersistFile::Load('%s', mode=%08lX)", fn, mode);
    if (lstrcmpi(fn, "C:\\P2_REG.P2S") == 0) {
        if (GetRunningObjectTable(0, &prot) == 0 && prot) {
            if (CreateFileMoniker((LPSTR)fn, &pmk) == 0 && pmk) {
                prot->lpVtbl->Register(prot, 0, (LPUNKNOWN)&d->pf, pmk, &d->rotReg);
                say("Doc registered in ROT");
                pmk->lpVtbl->Release(pmk);
            }
            prot->lpVtbl->Release(prot);
        }
    }
    return NOERROR;
}
static HRESULT API_ pf_save(IPersistFile FAR* p, LPCSTR fn, BOOL rem) { (void)p;(void)fn;(void)rem; return NOERROR; }
static HRESULT API_ pf_sc(IPersistFile FAR* p, LPCSTR fn) { (void)p;(void)fn; return NOERROR; }
static HRESULT API_ pf_gc(IPersistFile FAR* p, LPSTR FAR* pfn) { (void)p; *pfn=NULL; return ResultFromScode(E_NOTIMPL); }

static HRESULT API_ ic_qi(IOleItemContainer FAR* p, REFIID r, LPVOID FAR* pp) { return doc_qi(DOC_FROM_IC(p), r, pp); }
static ULONG   API_ ic_ar(IOleItemContainer FAR* p) { return ++DOC_FROM_IC(p)->refs; }
static ULONG   API_ ic_rl(IOleItemContainer FAR* p) { return doc_rl(DOC_FROM_IC(p)); }
static HRESULT API_ ic_pdn(IOleItemContainer FAR* p, LPBC pbc, LPSTR sz, ULONG FAR* pe, LPMONIKER FAR* ppmk)
{
    char tok[32];
    int i = 0;
    (void)p;(void)pbc;
    say("Doc::ParseDisplayName('%s')", sz);
    if (sz[0] == '!') sz++, i = 1;
    {
        int j = 0;
        while (sz[j] && sz[j] != '!' && j < 30) { tok[j] = sz[j]; j++; }
        tok[j] = 0;
        *pe = (ULONG)(i + j);
    }
    return CreateItemMoniker("!", tok, ppmk);
}
static HRESULT API_ ic_eo(IOleItemContainer FAR* p, DWORD f, LPENUMUNKNOWN FAR* pp) { (void)p;(void)f; *pp=NULL; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ ic_lc(IOleItemContainer FAR* p, BOOL f) { (void)p; say("Doc::LockContainer(%d)", f); return NOERROR; }
static HRESULT API_ ic_go(IOleItemContainer FAR* p, LPSTR sz, DWORD spd, LPBC pbc, REFIID riid, LPVOID FAR* pp)
{
    (void)p;(void)pbc;
    say("Doc::GetObject('%s', speed=%lu, iid=%04lX)", sz, spd, riid->Data1);
    if (lstrcmpi(sz, "Item1") == 0) {
        return g_subItem.lpVtbl->QueryInterface(&g_subItem, riid, pp);
    }
    *pp = NULL;
    return ResultFromScode(MK_E_NOOBJECT);
}
static HRESULT API_ ic_gos(IOleItemContainer FAR* p, LPSTR sz, LPBC pbc, REFIID riid, LPVOID FAR* pp)
{
    (void)p;(void)pbc;(void)riid;
    say("Doc::GetObjectStorage('%s')", sz);
    *pp = NULL;
    return ResultFromScode(MK_E_NOSTORAGE);
}
static HRESULT API_ ic_ir(IOleItemContainer FAR* p, LPSTR sz)
{
    (void)p;
    say("Doc::IsRunning('%s')", sz);
    return lstrcmpi(sz, "Item1") == 0 ? NOERROR : ResultFromScode(S_FALSE);
}

static IPersistFileVtbl      g_pfv = { pf_qi, pf_ar, pf_rl, pf_cid, pf_dir, pf_load, pf_save, pf_sc, pf_gc };
static IOleItemContainerVtbl g_icv = { ic_qi, ic_ar, ic_rl, ic_pdn, ic_eo, ic_lc, ic_go, ic_gos, ic_ir };

/* ---- Class factory also offering IParseDisplayName for @ProgID! ---- */
typedef struct {
    IClassFactoryVtbl FAR* cf;
    IParseDisplayNameVtbl FAR* pdn;
} CFOBJ;
static CFOBJ g_cf;

static HRESULT cf_qi_common(REFIID r, LPVOID FAR* pp)
{
    say("CF::QI(%04lX)", r->Data1);
    if (is_iid(r, &I_Unk) || is_iid(r, &I_CF))  { *pp = &g_cf.cf;  return NOERROR; }
    if (is_iid(r, &I_PDN))                      { *pp = &g_cf.pdn; return NOERROR; }
    *pp = NULL; return ResultFromScode(E_NOINTERFACE);
}
static HRESULT API_ cf_qi(IClassFactory FAR* p, REFIID r, LPVOID FAR* pp) { (void)p; return cf_qi_common(r, pp); }
static ULONG   API_ cf_ref(IClassFactory FAR* p) { (void)p; return 1; }
static HRESULT API_ cf_create(IClassFactory FAR* p, LPUNKNOWN o, REFIID r, LPVOID FAR* pp)
{
    DOCOBJ FAR* d = &g_docs[g_nDocs < 2 ? g_nDocs++ : 1];
    (void)p;(void)o;
    say("CF::CreateInstance(iid=%04lX)", r->Data1);
    d->pf = &g_pfv; d->ic = &g_icv; d->refs = 0; d->rotReg = 0;
    return doc_qi(d, r, pp);
}
static HRESULT API_ cf_lock(IClassFactory FAR* p, BOOL f) { (void)p; say("CF::LockServer(%d)", f); return NOERROR; }

static HRESULT API_ cfpdn_qi(IParseDisplayName FAR* p, REFIID r, LPVOID FAR* pp) { (void)p; return cf_qi_common(r, pp); }
static ULONG   API_ cfpdn_ref(IParseDisplayName FAR* p) { (void)p; return 1; }
static HRESULT API_ cfpdn_parse(IParseDisplayName FAR* p, LPBC pbc, LPSTR sz, ULONG FAR* pe, LPMONIKER FAR* ppmk)
{
    (void)p;(void)pbc;
    say("CF::ParseDisplayName('%s')", sz);
    *pe = lstrlen(sz);
    return CreateItemMoniker("@", sz, ppmk);
}

static IClassFactoryVtbl     g_cfv   = { cf_qi, cf_ref, cf_ref, cf_create, cf_lock };
static IParseDisplayNameVtbl g_cfpdnv= { cfpdn_qi, cfpdn_ref, cfpdn_ref, cfpdn_parse };

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    MSG m;
    HRESULT hr;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;
    SetMessageQueue(96);
    g_cf.cf = &g_cfv; g_cf.pdn = &g_cfpdnv;
    say("p2_srv started");
    OleInitialize(NULL);
    hr = CoRegisterClassObject(&CLSID_P2SRV, (LPUNKNOWN)&g_cf.cf, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &g_cfReg);
    say("CoRegisterClassObject=%08lX", (DWORD)hr);
    while (GetMessage(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    CoRevokeClassObject(g_cfReg);
    OleUninitialize();
    say("p2_srv ended");
    return 0;
}
