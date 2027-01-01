#include <windows.h>
#include <toolhelp.h>
#include <shellapi.h>
#include <compobj.h>
#include <storage.h>
#include <stdlib.h>

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\T7_SRV.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\T7_SRV.LOG", 0);
    if (hf == HFILE_ERROR) return;
    _llseek(hf, 0, 2);
    _lwrite(hf, s, lstrlen(s));
    _lclose(hf);
}
static void log_fmt(LPCSTR fmt, ...)
{
    char buf[256];
    wvsprintf(buf, fmt, (LPCSTR)(&fmt + 1));
    log_s(buf);
}

static const GUID IID_IMyTest   = {0x77000001L, 0x1111, 0x2222, {0xAA,0xBB,0xCC,0xDD,0xEE,0xFF,0x07,0x01}};
static const GUID CLSID_T7_SRV  = {0x77000003L, 0x1111, 0x2222, {0xAA,0xBB,0xCC,0xDD,0xEE,0xFF,0x07,0x03}};
static const GUID MY_IID_IUnk   = {0x00000000L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_ICF    = {0x00000001L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IMF    = {0x00000016L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};

static int guid_eq(const GUID FAR* a, const GUID FAR* b)
{
    const BYTE FAR* pa = (const BYTE FAR*)a;
    const BYTE FAR* pb = (const BYTE FAR*)b;
    int i;
    for (i = 0; i < 16; i++) if (pa[i] != pb[i]) return 0;
    return 1;
}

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

/* Minimal IStream over file for marshalling TABLESTRONG / TABLEWEAK */
typedef struct {
    IStreamVtbl FAR* lpVtbl;
    DWORD ref;
    HFILE hf;
} FileStm;

static HRESULT STDMETHODCALLTYPE __loadds fs_qi(IStream FAR* p, REFIID riid, LPVOID FAR* ppv)
{
    ((FileStm FAR*)p)->ref++; *ppv = p; (void)riid; return 0;
}
static ULONG STDMETHODCALLTYPE __loadds fs_addref(IStream FAR* p) { return ++((FileStm FAR*)p)->ref; }
static ULONG STDMETHODCALLTYPE __loadds fs_release(IStream FAR* p)
{
    FileStm FAR* s = (FileStm FAR*)p;
    ULONG r = --s->ref;
    if (r == 0 && s->hf != HFILE_ERROR) { _lclose(s->hf); s->hf = HFILE_ERROR; }
    return r;
}
static HRESULT STDMETHODCALLTYPE __loadds fs_read(IStream FAR* p, void __huge* pv, ULONG cb, ULONG FAR* pcb)
{
    UINT n = _lread(((FileStm FAR*)p)->hf, (LPVOID)pv, (UINT)cb);
    if (pcb) *pcb = (n == HFILE_ERROR) ? 0 : n;
    return (n == (UINT)cb) ? 0 : S_FALSE;
}
static HRESULT STDMETHODCALLTYPE __loadds fs_write(IStream FAR* p, const void __huge* pv, ULONG cb, ULONG FAR* pcb)
{
    UINT n = _lwrite(((FileStm FAR*)p)->hf, (LPCSTR)pv, (UINT)cb);
    if (pcb) *pcb = (n == HFILE_ERROR) ? 0 : n;
    return (n == (UINT)cb) ? 0 : STG_E_WRITEFAULT;
}
static HRESULT STDMETHODCALLTYPE __loadds fs_seek(IStream FAR* p, LARGE_INTEGER mv, DWORD orig, ULARGE_INTEGER FAR* np)
{
    LONG r = _llseek(((FileStm FAR*)p)->hf, (LONG)mv.LowPart, (int)orig);
    if (np) { np->LowPart = (DWORD)r; np->HighPart = 0; }
    return 0;
}
static HRESULT STDMETHODCALLTYPE __loadds fs_ni1(IStream FAR* p, ULARGE_INTEGER a) { (void)p;(void)a; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE __loadds fs_ni2(IStream FAR* p, IStream FAR* b, ULARGE_INTEGER c, ULARGE_INTEGER FAR* d, ULARGE_INTEGER FAR* e) { (void)p;(void)b;(void)c;(void)d;(void)e; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE __loadds fs_ni3(IStream FAR* p, DWORD f) { (void)p;(void)f; return 0; }
static HRESULT STDMETHODCALLTYPE __loadds fs_ni4(IStream FAR* p) { (void)p; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE __loadds fs_ni5(IStream FAR* p, ULARGE_INTEGER a, ULARGE_INTEGER b, DWORD c) { (void)p;(void)a;(void)b;(void)c; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE __loadds fs_ni6(IStream FAR* p, STATSTG FAR* a, DWORD b) { (void)p;(void)a;(void)b; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE __loadds fs_ni7(IStream FAR* p, IStream FAR* FAR* a) { (void)p;(void)a; return E_NOTIMPL; }

static IStreamVtbl g_fsVtbl = {
    fs_qi, fs_addref, fs_release, fs_read, fs_write, fs_seek,
    fs_ni1, fs_ni2, fs_ni3, fs_ni4, fs_ni5, fs_ni5, fs_ni6, fs_ni7
};

/* Server IMyTest implementation */
static DWORD g_objRef = 1;
static int g_reject_next = 0;

static HRESULT STDMETHODCALLTYPE __loadds obj_qi(IMyTest FAR* p, REFIID riid, LPVOID FAR* ppv)
{
    if (guid_eq(riid, &MY_IID_IUnk) || guid_eq(riid, &IID_IMyTest)) {
        g_objRef++; *ppv = p; return 0;
    }
    *ppv = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE __loadds obj_addref(IMyTest FAR* p) { (void)p; return ++g_objRef; }
static ULONG STDMETHODCALLTYPE __loadds obj_release(IMyTest FAR* p) { (void)p; return --g_objRef; }
static HRESULT STDMETHODCALLTYPE __loadds obj_addtwo(IMyTest FAR* p, DWORD a, DWORD b, DWORD FAR* pSum)
{
    (void)p;
    *pSum = a + b;
    log_fmt("SRV AddTwo(%lu,%lu)=%lu\r\n", a, b, *pSum);
    if (a == 999UL) g_reject_next = 1;
    return 0;
}
static HRESULT STDMETHODCALLTYPE __loadds obj_callback(IMyTest FAR* p, IUnknown FAR* pCb, DWORD a, DWORD b, DWORD FAR* pSum)
{
    IMyTest FAR* pTest = (IMyTest FAR*)pCb;
    HRESULT hr;
    (void)p;
    log_fmt("SRV Callback calling client AddTwo(%lu,%lu)\r\n", a, b);
    hr = pTest->lpVtbl->AddTwo(pTest, a, b, pSum);
    log_fmt("SRV Callback client returned hr=%08lX sum=%lu\r\n", hr, *pSum);
    return hr;
}
static HRESULT STDMETHODCALLTYPE __loadds obj_die(IMyTest FAR* p)
{
    (void)p;
    log_s("SRV DieMidCall exiting NOW\r\n");
    TerminateApp(0, 1);
    return 0;
}
static IMyTestVtbl g_objVtbl = { obj_qi, obj_addref, obj_release, obj_addtwo, obj_callback, obj_die };
static IMyTest g_obj = { &g_objVtbl };

/* Server IClassFactory */
static DWORD g_cfRef = 1;
static HRESULT STDMETHODCALLTYPE __loadds cf_qi(IClassFactory FAR* p, REFIID riid, LPVOID FAR* ppv)
{
    if (guid_eq(riid, &MY_IID_IUnk) || guid_eq(riid, &MY_IID_ICF)) { g_cfRef++; *ppv = p; return 0; }
    *ppv = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE __loadds cf_addref(IClassFactory FAR* p) { (void)p; return ++g_cfRef; }
static ULONG STDMETHODCALLTYPE __loadds cf_release(IClassFactory FAR* p) { (void)p; return --g_cfRef; }
static HRESULT STDMETHODCALLTYPE __loadds cf_create(IClassFactory FAR* p, IUnknown FAR* outer, REFIID riid, LPVOID FAR* ppv)
{
    (void)p; (void)outer;
    return obj_qi(&g_obj, riid, ppv);
}
static HRESULT STDMETHODCALLTYPE __loadds cf_lock(IClassFactory FAR* p, BOOL fLock) { (void)p;(void)fLock; return 0; }
static IClassFactoryVtbl g_cfVtbl = { cf_qi, cf_addref, cf_release, cf_create, cf_lock };
static IClassFactory g_cf = { &g_cfVtbl };

/* Server IMessageFilter */
static DWORD g_mfRef = 1;
static HRESULT STDMETHODCALLTYPE __loadds mf_qi(IMessageFilter FAR* p, REFIID riid, LPVOID FAR* ppv)
{
    if (guid_eq(riid, &MY_IID_IUnk) || guid_eq(riid, &MY_IID_IMF)) { g_mfRef++; *ppv = p; return 0; }
    *ppv = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE __loadds mf_addref(IMessageFilter FAR* p) { (void)p; return ++g_mfRef; }
static ULONG STDMETHODCALLTYPE __loadds mf_release(IMessageFilter FAR* p) { (void)p; return --g_mfRef; }
static DWORD STDMETHODCALLTYPE __loadds mf_incoming(IMessageFilter FAR* p, DWORD dwCallType, HTASK hCaller, DWORD dwTick, DWORD dwReserved)
{
    (void)p; (void)dwReserved;
    if (g_reject_next) {
        g_reject_next = 0;
        log_fmt("SRV MF HandleInComingCall type=%lu caller=%04X tick=%lu -> RETRYLATER(2)\r\n",
                dwCallType, (UINT)hCaller, dwTick);
        return SERVERCALL_RETRYLATER;
    }
    log_fmt("SRV MF HandleInComingCall type=%lu caller=%04X -> ISHANDLED(0)\r\n",
            dwCallType, (UINT)hCaller);
    return SERVERCALL_ISHANDLED;
}
static DWORD STDMETHODCALLTYPE __loadds mf_retry(IMessageFilter FAR* p, HTASK hCallee, DWORD dwTick, DWORD dwRej)
{
    (void)p;(void)hCallee;(void)dwTick;(void)dwRej; return 0xFFFFFFFFUL;
}
static DWORD STDMETHODCALLTYPE __loadds mf_pending(IMessageFilter FAR* p, HTASK hCallee, DWORD dwTick, DWORD dwPend)
{
    (void)p;(void)hCallee;(void)dwTick;(void)dwPend; return PENDINGMSG_WAITDEFPROCESS;
}
static IMessageFilterVtbl g_mfVtbl = { mf_qi, mf_addref, mf_release, mf_incoming, mf_retry, mf_pending };
static IMessageFilter g_mf = { &g_mfVtbl };

static void write_marshal_file(LPCSTR path, DWORD flags)
{
    FileStm fs;
    HRESULT hr;
    fs.lpVtbl = &g_fsVtbl;
    fs.ref = 1;
    fs.hf = _lcreat(path, 0);
    hr = CoMarshalInterface((IStream FAR*)&fs, &IID_IMyTest, (IUnknown FAR*)&g_obj, MSHCTX_LOCAL, NULL, flags);
    log_fmt("SRV Marshal(%s, flags=%lu)=%08lX\r\n", path, flags, hr);
    _lclose(fs.hf);
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    DWORD dwReg = 0;
    MSG msg;
    DWORD t0 = GetTickCount();
    HRESULT hr;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;
    _lcreat("C:\\T7_SRV.LOG", 0);

    RegSetValue(HKEY_CLASSES_ROOT, "Interface\\{77000001-1111-2222-AABB-CCDDEEFF0701}\\ProxyStubClsid",
                REG_SZ, "{77000002-1111-2222-AABB-CCDDEEFF0702}", 38);
    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{77000002-1111-2222-AABB-CCDDEEFF0702}\\InprocServer",
                REG_SZ, "C:\\T7_PS.DLL", 12);

    CoInitialize(NULL);
    CoRegisterMessageFilter(&g_mf, NULL);
    hr = CoRegisterClassObject(&CLSID_T7_SRV, (IUnknown FAR*)&g_cf, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &dwReg);
    log_fmt("SRV CoRegisterClassObject=%08lX\r\n", hr);

    write_marshal_file("C:\\M_STRG.DAT", MSHLFLAGS_TABLESTRONG);
    write_marshal_file("C:\\M_WEAK.DAT", MSHLFLAGS_TABLEWEAK);

    WinExec("C:\\T7_CLI.EXE", SW_SHOWNORMAL);

    while ((GetTickCount() - t0) < 12000UL) {
        if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) break;
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        } else {
            Yield();
        }
    }
    if (dwReg) CoRevokeClassObject(dwReg);
    CoUninitialize();
    log_s("SRV DONE\r\n");
    return 0;
}
