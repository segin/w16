#include <windows.h>
#include <windowsx.h>
#include <compobj.h>
#include <storage.h>

/* Custom interface IID_IMyTest and ProxyStub CLSID */
static const GUID IID_IMyTest   = {0x77000001L, 0x1111, 0x2222, {0xAA,0xBB,0xCC,0xDD,0xEE,0xFF,0x07,0x01}};
static const GUID CLSID_T7_PS   = {0x77000002L, 0x1111, 0x2222, {0xAA,0xBB,0xCC,0xDD,0xEE,0xFF,0x07,0x02}};
static const GUID MY_IID_IUnk   = {0x00000000L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IRpcCh = {0x00000004L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IRpcSt = {0x00000005L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IRpcPx = {0x00000007L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IPSF   = {0x00000009L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};

static int guid_eq(const GUID FAR* a, const GUID FAR* b)
{
    const BYTE FAR* pa = (const BYTE FAR*)a;
    const BYTE FAR* pb = (const BYTE FAR*)b;
    int i;
    for (i = 0; i < 16; i++) if (pa[i] != pb[i]) return 0;
    return 1;
}

/* Custom interface IMyTest:
   slot 3 (iMethod=3): HRESULT AddTwo(DWORD a, DWORD b, DWORD FAR* pSum)
   slot 4 (iMethod=4): HRESULT Callback(IUnknown FAR* pCb, DWORD a, DWORD b, DWORD FAR* pSum)
   slot 5 (iMethod=5): HRESULT DieMidCall(void)
*/
typedef struct IMyTest IMyTest;
typedef struct IMyTestVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(IMyTest FAR*, REFIID, LPVOID FAR*);
    ULONG   (STDMETHODCALLTYPE *AddRef)(IMyTest FAR*);
    ULONG   (STDMETHODCALLTYPE *Release)(IMyTest FAR*);
    HRESULT (STDMETHODCALLTYPE *AddTwo)(IMyTest FAR*, DWORD, DWORD, DWORD FAR*);
    HRESULT (STDMETHODCALLTYPE *Callback)(IMyTest FAR*, IUnknown FAR*, DWORD, DWORD, DWORD FAR*);
    HRESULT (STDMETHODCALLTYPE *DieMidCall)(IMyTest FAR*);
} IMyTestVtbl;
struct IMyTest { IMyTestVtbl FAR* lpVtbl; };

/* IRpcChannel (16-bit OLE 2.0) */
typedef struct MyRpcChannel MyRpcChannel;
typedef struct MyRpcChannelVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(MyRpcChannel FAR*, REFIID, LPVOID FAR*);
    ULONG   (STDMETHODCALLTYPE *AddRef)(MyRpcChannel FAR*);
    ULONG   (STDMETHODCALLTYPE *Release)(MyRpcChannel FAR*);
    HRESULT (STDMETHODCALLTYPE *GetStream)(MyRpcChannel FAR*, REFIID, int, BOOL, BOOL, DWORD, IStream FAR* FAR*);
    HRESULT (STDMETHODCALLTYPE *Call)(MyRpcChannel FAR*, IStream FAR*);
    HRESULT (STDMETHODCALLTYPE *GetDestCtx)(MyRpcChannel FAR*, DWORD FAR*, LPVOID FAR*);
    HRESULT (STDMETHODCALLTYPE *IsConnected)(MyRpcChannel FAR*);
} MyRpcChannelVtbl;
struct MyRpcChannel { MyRpcChannelVtbl FAR* lpVtbl; };

/* IRpcProxy (16-bit OLE 2.0) */
typedef struct MyRpcProxy MyRpcProxy;
typedef struct MyRpcProxyVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(MyRpcProxy FAR*, REFIID, LPVOID FAR*);
    ULONG   (STDMETHODCALLTYPE *AddRef)(MyRpcProxy FAR*);
    ULONG   (STDMETHODCALLTYPE *Release)(MyRpcProxy FAR*);
    HRESULT (STDMETHODCALLTYPE *Connect)(MyRpcProxy FAR*, MyRpcChannel FAR*);
    void    (STDMETHODCALLTYPE *Disconnect)(MyRpcProxy FAR*);
} MyRpcProxyVtbl;
struct MyRpcProxy { MyRpcProxyVtbl FAR* lpVtbl; };

/* IRpcStub (16-bit OLE 2.0) */
typedef struct MyRpcStub MyRpcStub;
typedef struct MyRpcStubVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(MyRpcStub FAR*, REFIID, LPVOID FAR*);
    ULONG   (STDMETHODCALLTYPE *AddRef)(MyRpcStub FAR*);
    ULONG   (STDMETHODCALLTYPE *Release)(MyRpcStub FAR*);
    HRESULT (STDMETHODCALLTYPE *Connect)(MyRpcStub FAR*, IUnknown FAR*);
    void    (STDMETHODCALLTYPE *Disconnect)(MyRpcStub FAR*);
    HRESULT (STDMETHODCALLTYPE *Invoke)(MyRpcStub FAR*, REFIID, int, IStream FAR*, DWORD, LPVOID);
    BOOL    (STDMETHODCALLTYPE *IsIIDSupported)(MyRpcStub FAR*, REFIID);
    ULONG   (STDMETHODCALLTYPE *CountRefs)(MyRpcStub FAR*);
} MyRpcStubVtbl;
struct MyRpcStub { MyRpcStubVtbl FAR* lpVtbl; };

/* IPSFactory (16-bit OLE 2.0) */
typedef struct MyPSFactory MyPSFactory;
typedef struct MyPSFactoryVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(MyPSFactory FAR*, REFIID, LPVOID FAR*);
    ULONG   (STDMETHODCALLTYPE *AddRef)(MyPSFactory FAR*);
    ULONG   (STDMETHODCALLTYPE *Release)(MyPSFactory FAR*);
    HRESULT (STDMETHODCALLTYPE *CreateProxy)(MyPSFactory FAR*, IUnknown FAR*, REFIID, MyRpcProxy FAR* FAR*, LPVOID FAR*);
    HRESULT (STDMETHODCALLTYPE *CreateStub)(MyPSFactory FAR*, REFIID, IUnknown FAR*, MyRpcStub FAR* FAR*);
} MyPSFactoryVtbl;
struct MyPSFactory { MyPSFactoryVtbl FAR* lpVtbl; };

/* === Proxy object (supports aggregation via pUnkOuter) === */
typedef struct {
    MyRpcProxyVtbl FAR* lpProxyVtbl;
    IMyTestVtbl FAR*    lpTestVtbl;
    DWORD               ref;
    IUnknown FAR*       pUnkOuter;
    MyRpcChannel FAR*   pChan;
} T7Proxy;

#define PROXY_FROM_TEST(p) ((T7Proxy FAR*)((BYTE FAR*)(p) - sizeof(LPVOID)))

static HRESULT STDMETHODCALLTYPE __loadds px_qi(MyRpcProxy FAR* p, REFIID riid, LPVOID FAR* ppv)
{
    T7Proxy FAR* self = (T7Proxy FAR*)p;
    if (guid_eq(riid, &MY_IID_IUnk) || guid_eq(riid, &MY_IID_IRpcPx)) {
        self->ref++;
        *ppv = &self->lpProxyVtbl;
        return 0;
    }
    if (guid_eq(riid, &IID_IMyTest)) {
        if (self->pUnkOuter) self->pUnkOuter->lpVtbl->AddRef(self->pUnkOuter);
        else self->ref++;
        *ppv = &self->lpTestVtbl;
        return 0;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE __loadds px_addref(MyRpcProxy FAR* p) { return ++((T7Proxy FAR*)p)->ref; }
static ULONG STDMETHODCALLTYPE __loadds px_release(MyRpcProxy FAR* p)
{
    T7Proxy FAR* self = (T7Proxy FAR*)p;
    ULONG r = --self->ref;
    if (r == 0) {
        if (self->pChan) { self->pChan->lpVtbl->Release(self->pChan); self->pChan = NULL; }
        GlobalFreePtr(self);
    }
    return r;
}
static void ps_log(LPCSTR fmt, ...)
{
    char buf[128];
    HFILE hf;
    wvsprintf(buf, fmt, (LPCSTR)(&fmt + 1));
    hf = _lopen("C:\\T7_CLI.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\T7_CLI.LOG", 0);
    if (hf == HFILE_ERROR) return;
    _llseek(hf, 0, 2);
    _lwrite(hf, buf, lstrlen(buf));
    _lclose(hf);
}

static HRESULT STDMETHODCALLTYPE __loadds px_connect(MyRpcProxy FAR* p, MyRpcChannel FAR* pCh)
{
    T7Proxy FAR* self = (T7Proxy FAR*)p;
    ps_log("PS px_connect p=%08lX pCh=%08lX\r\n", (DWORD)p, (DWORD)pCh);
    if (self->pChan) self->pChan->lpVtbl->Release(self->pChan);
    self->pChan = pCh;
    if (pCh) pCh->lpVtbl->AddRef(pCh);
    return 0;
}
static void STDMETHODCALLTYPE __loadds px_disconnect(MyRpcProxy FAR* p)
{
    T7Proxy FAR* self = (T7Proxy FAR*)p;
    ps_log("PS px_disconnect p=%08lX\r\n", (DWORD)p);
    if (self->pChan) { self->pChan->lpVtbl->Release(self->pChan); self->pChan = NULL; }
}

/* Delegating IUnknown on IMyTest interface of proxy */
static HRESULT STDMETHODCALLTYPE __loadds pxt_qi(IMyTest FAR* p, REFIID riid, LPVOID FAR* ppv)
{
    T7Proxy FAR* self = PROXY_FROM_TEST(p);
    if (self->pUnkOuter) return self->pUnkOuter->lpVtbl->QueryInterface(self->pUnkOuter, riid, ppv);
    return px_qi((MyRpcProxy FAR*)self, riid, ppv);
}
static ULONG STDMETHODCALLTYPE __loadds pxt_addref(IMyTest FAR* p)
{
    T7Proxy FAR* self = PROXY_FROM_TEST(p);
    if (self->pUnkOuter) return self->pUnkOuter->lpVtbl->AddRef(self->pUnkOuter);
    return px_addref((MyRpcProxy FAR*)self);
}
static ULONG STDMETHODCALLTYPE __loadds pxt_release(IMyTest FAR* p)
{
    T7Proxy FAR* self = PROXY_FROM_TEST(p);
    if (self->pUnkOuter) return self->pUnkOuter->lpVtbl->Release(self->pUnkOuter);
    return px_release((MyRpcProxy FAR*)self);
}

static HRESULT STDMETHODCALLTYPE __loadds pxt_addtwo(IMyTest FAR* p, DWORD a, DWORD b, DWORD FAR* pSum)
{
    T7Proxy FAR* self = PROXY_FROM_TEST(p);
    IStream FAR* pStm = NULL;
    HRESULT hr, hrRet = E_FAIL;
    DWORD args[2];
    ULONG cb;
    if (!self->pChan) return 0x80010099L;
    hr = self->pChan->lpVtbl->GetStream(self->pChan, &IID_IMyTest, 3, FALSE, FALSE, 16, &pStm);
    if (hr != 0) return hr;
    args[0] = a; args[1] = b;
    pStm->lpVtbl->Write(pStm, args, 8, &cb);
    hr = self->pChan->lpVtbl->Call(self->pChan, pStm);
    if (hr == 0) {
        pStm->lpVtbl->Read(pStm, &hrRet, 4, &cb);
        pStm->lpVtbl->Read(pStm, pSum, 4, &cb);
        hr = hrRet;
    }
    pStm->lpVtbl->Release(pStm);
    return hr;
}

static HRESULT STDMETHODCALLTYPE __loadds pxt_callback(IMyTest FAR* p, IUnknown FAR* pCb, DWORD a, DWORD b, DWORD FAR* pSum)
{
    T7Proxy FAR* self = PROXY_FROM_TEST(p);
    IStream FAR* pStm = NULL;
    HRESULT hr, hrRet = E_FAIL;
    DWORD args[2];
    ULONG cb;
    if (!self->pChan) return 0x80010099L;
    hr = self->pChan->lpVtbl->GetStream(self->pChan, &IID_IMyTest, 4, FALSE, FALSE, 64, &pStm);
    if (hr != 0) return hr;
    hr = CoMarshalInterface(pStm, &IID_IMyTest, pCb, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL);
    if (hr == 0) {
        args[0] = a; args[1] = b;
        pStm->lpVtbl->Write(pStm, args, 8, &cb);
        hr = self->pChan->lpVtbl->Call(self->pChan, pStm);
        if (hr == 0) {
            pStm->lpVtbl->Read(pStm, &hrRet, 4, &cb);
            pStm->lpVtbl->Read(pStm, pSum, 4, &cb);
            hr = hrRet;
        }
    }
    pStm->lpVtbl->Release(pStm);
    return hr;
}

static HRESULT STDMETHODCALLTYPE __loadds pxt_die(IMyTest FAR* p)
{
    T7Proxy FAR* self = PROXY_FROM_TEST(p);
    IStream FAR* pStm = NULL;
    HRESULT hr;
    if (!self->pChan) return 0x80010099L;
    hr = self->pChan->lpVtbl->GetStream(self->pChan, &IID_IMyTest, 5, FALSE, FALSE, 8, &pStm);
    if (hr != 0) return hr;
    hr = self->pChan->lpVtbl->Call(self->pChan, pStm);
    pStm->lpVtbl->Release(pStm);
    return hr;
}

static MyRpcProxyVtbl g_pxVtbl = { px_qi, px_addref, px_release, px_connect, px_disconnect };
static IMyTestVtbl g_pxtVtbl = { pxt_qi, pxt_addref, pxt_release, pxt_addtwo, pxt_callback, pxt_die };

/* === Stub object === */
typedef struct {
    MyRpcStubVtbl FAR* lpVtbl;
    DWORD              ref;
    IMyTest FAR*       pSrv;
} T7Stub;

static HRESULT STDMETHODCALLTYPE __loadds st_qi(MyRpcStub FAR* p, REFIID riid, LPVOID FAR* ppv)
{
    if (guid_eq(riid, &MY_IID_IUnk) || guid_eq(riid, &MY_IID_IRpcSt)) {
        ((T7Stub FAR*)p)->ref++;
        *ppv = p;
        return 0;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE __loadds st_addref(MyRpcStub FAR* p) { return ++((T7Stub FAR*)p)->ref; }
static ULONG STDMETHODCALLTYPE __loadds st_release(MyRpcStub FAR* p)
{
    T7Stub FAR* self = (T7Stub FAR*)p;
    ULONG r = --self->ref;
    if (r == 0) {
        if (self->pSrv) { self->pSrv->lpVtbl->Release(self->pSrv); self->pSrv = NULL; }
        GlobalFreePtr(self);
    }
    return r;
}
static HRESULT STDMETHODCALLTYPE __loadds st_connect(MyRpcStub FAR* p, IUnknown FAR* pUnk)
{
    T7Stub FAR* self = (T7Stub FAR*)p;
    if (self->pSrv) { self->pSrv->lpVtbl->Release(self->pSrv); self->pSrv = NULL; }
    if (!pUnk) return 0;
    return pUnk->lpVtbl->QueryInterface(pUnk, &IID_IMyTest, (LPVOID FAR*)&self->pSrv);
}
static void STDMETHODCALLTYPE __loadds st_disconnect(MyRpcStub FAR* p)
{
    T7Stub FAR* self = (T7Stub FAR*)p;
    if (self->pSrv) { self->pSrv->lpVtbl->Release(self->pSrv); self->pSrv = NULL; }
}
static void seek_zero(IStream FAR* pStm)
{
    LARGE_INTEGER li;
    li.LowPart = 0; li.HighPart = 0;
    pStm->lpVtbl->Seek(pStm, li, STREAM_SEEK_SET, NULL);
}

static HRESULT STDMETHODCALLTYPE __loadds st_invoke(MyRpcStub FAR* p, REFIID iid, int iMethod, IStream FAR* pStm, DWORD dwDestCtx, LPVOID pvDestCtx)
{
    T7Stub FAR* self = (T7Stub FAR*)p;
    ULONG cb;
    (void)iid; (void)dwDestCtx; (void)pvDestCtx;
    if (!self->pSrv) return RPC_E_CONNECTION_TERMINATED;
    if (iMethod == 3) {
        DWORD args[2], sum = 0;
        HRESULT hr;
        pStm->lpVtbl->Read(pStm, args, 8, &cb);
        hr = self->pSrv->lpVtbl->AddTwo(self->pSrv, args[0], args[1], &sum);
        seek_zero(pStm);
        pStm->lpVtbl->Write(pStm, &hr, 4, &cb);
        pStm->lpVtbl->Write(pStm, &sum, 4, &cb);
        return 0;
    } else if (iMethod == 4) {
        IUnknown FAR* pCb = NULL;
        DWORD args[2], sum = 0;
        HRESULT hr;
        hr = CoUnmarshalInterface(pStm, &IID_IMyTest, (LPVOID FAR*)&pCb);
        pStm->lpVtbl->Read(pStm, args, 8, &cb);
        if (hr == 0 && pCb) {
            hr = self->pSrv->lpVtbl->Callback(self->pSrv, pCb, args[0], args[1], &sum);
            pCb->lpVtbl->Release(pCb);
        }
        seek_zero(pStm);
        pStm->lpVtbl->Write(pStm, &hr, 4, &cb);
        pStm->lpVtbl->Write(pStm, &sum, 4, &cb);
        return 0;
    } else if (iMethod == 5) {
        return self->pSrv->lpVtbl->DieMidCall(self->pSrv);
    }
    return E_UNEXPECTED;
}
static BOOL STDMETHODCALLTYPE __loadds st_issup(MyRpcStub FAR* p, REFIID iid)
{
    (void)p;
    return guid_eq(iid, &IID_IMyTest);
}
static ULONG STDMETHODCALLTYPE __loadds st_cntrefs(MyRpcStub FAR* p)
{
    return ((T7Stub FAR*)p)->pSrv ? 1 : 0;
}

static MyRpcStubVtbl g_stVtbl = { st_qi, st_addref, st_release, st_connect, st_disconnect, st_invoke, st_issup, st_cntrefs };

/* === IPSFactory === */
static DWORD g_psfRef = 1;
static HRESULT STDMETHODCALLTYPE __loadds psf_qi(MyPSFactory FAR* p, REFIID riid, LPVOID FAR* ppv)
{
    if (guid_eq(riid, &MY_IID_IUnk) || guid_eq(riid, &MY_IID_IPSF)) {
        g_psfRef++;
        *ppv = p;
        return 0;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE __loadds psf_addref(MyPSFactory FAR* p) { (void)p; return ++g_psfRef; }
static ULONG STDMETHODCALLTYPE __loadds psf_release(MyPSFactory FAR* p) { (void)p; return --g_psfRef; }
static HRESULT STDMETHODCALLTYPE __loadds psf_create_px(MyPSFactory FAR* p, IUnknown FAR* pOuter, REFIID riid, MyRpcProxy FAR* FAR* ppPx, LPVOID FAR* ppv)
{
    T7Proxy FAR* px;
    (void)p;
    if (!guid_eq(riid, &IID_IMyTest)) return E_NOINTERFACE;
    px = (T7Proxy FAR*)GlobalAllocPtr(GMEM_FIXED | GMEM_ZEROINIT, sizeof(T7Proxy));
    if (!px) return E_OUTOFMEMORY;
    px->lpProxyVtbl = &g_pxVtbl;
    px->lpTestVtbl = &g_pxtVtbl;
    px->ref = 1;
    px->pUnkOuter = pOuter;
    *ppPx = (MyRpcProxy FAR*)&px->lpProxyVtbl;
    if (ppv) {
        if (pOuter) pOuter->lpVtbl->AddRef(pOuter);
        else px->ref++;
        *ppv = &px->lpTestVtbl;
    }
    return 0;
}
static HRESULT STDMETHODCALLTYPE __loadds psf_create_st(MyPSFactory FAR* p, REFIID riid, IUnknown FAR* pUnkSrv, MyRpcStub FAR* FAR* ppSt)
{
    T7Stub FAR* st;
    HRESULT hr;
    (void)p;
    if (!guid_eq(riid, &IID_IMyTest)) return E_NOINTERFACE;
    st = (T7Stub FAR*)GlobalAllocPtr(GMEM_FIXED | GMEM_ZEROINIT, sizeof(T7Stub));
    if (!st) return E_OUTOFMEMORY;
    st->lpVtbl = &g_stVtbl;
    st->ref = 1;
    if (pUnkSrv) {
        hr = st_connect((MyRpcStub FAR*)st, pUnkSrv);
        if (hr != 0) { GlobalFreePtr(st); return hr; }
    }
    *ppSt = (MyRpcStub FAR*)st;
    return 0;
}

static MyPSFactoryVtbl g_psfVtbl = { psf_qi, psf_addref, psf_release, psf_create_px, psf_create_st };
static MyPSFactory g_psf = { &g_psfVtbl };

HRESULT FAR PASCAL __export __loadds DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID FAR* ppv)
{
    if (!guid_eq(rclsid, &CLSID_T7_PS)) { *ppv = NULL; return CLASS_E_CLASSNOTAVAILABLE; }
    return psf_qi(&g_psf, riid, ppv);
}
HRESULT FAR PASCAL __export __loadds DllCanUnloadNow(void) { return 1; }
int FAR PASCAL __loadds LibMain(HINSTANCE h, WORD ds, WORD cb, LPSTR cmd) { (void)h;(void)ds;(void)cb;(void)cmd; return 1; }
int FAR PASCAL __export __loadds WEP(int n) { (void)n; return 1; }
