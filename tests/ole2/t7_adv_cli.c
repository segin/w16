#include <windows.h>
#include <compobj.h>
#include <storage.h>

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\T7_CLI.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\T7_CLI.LOG", 0);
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

/* File IStream */
typedef struct {
    IStreamVtbl FAR* lpVtbl;
    DWORD ref;
    HFILE hf;
} FileStm;

static HRESULT STDMETHODCALLTYPE __loadds fs_qi(IStream FAR* p, REFIID riid, LPVOID FAR* ppv)
{ ((FileStm FAR*)p)->ref++; *ppv = p; (void)riid; return 0; }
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

/* Client callback object */
static DWORD g_cbRef = 1;
static HRESULT STDMETHODCALLTYPE __loadds cb_qi(IMyTest FAR* p, REFIID riid, LPVOID FAR* ppv)
{
    if (guid_eq(riid, &MY_IID_IUnk) || guid_eq(riid, &IID_IMyTest)) { g_cbRef++; *ppv = p; return 0; }
    *ppv = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE __loadds cb_addref(IMyTest FAR* p) { (void)p; return ++g_cbRef; }
static ULONG STDMETHODCALLTYPE __loadds cb_release(IMyTest FAR* p) { (void)p; return --g_cbRef; }
static HRESULT STDMETHODCALLTYPE __loadds cb_addtwo(IMyTest FAR* p, DWORD a, DWORD b, DWORD FAR* pSum)
{
    (void)p;
    *pSum = a + b + 1000UL;
    log_fmt("CLI CallbackObject AddTwo(%lu,%lu)=%lu\r\n", a, b, *pSum);
    return 0;
}
static HRESULT STDMETHODCALLTYPE __loadds cb_cb(IMyTest FAR* p, IUnknown FAR* a, DWORD b, DWORD c, DWORD FAR* d)
{ (void)p;(void)a;(void)b;(void)c;(void)d; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE __loadds cb_die(IMyTest FAR* p) { (void)p; return E_NOTIMPL; }
static IMyTestVtbl g_cbVtbl = { cb_qi, cb_addref, cb_release, cb_addtwo, cb_cb, cb_die };
static IMyTest g_cbObj = { &g_cbVtbl };

/* Client IMessageFilter */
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
    log_fmt("CLI MF HandleInComingCall type=%lu caller=%04X tick=%lu -> ISHANDLED(0)\r\n",
            dwCallType, (UINT)hCaller, dwTick);
    return SERVERCALL_ISHANDLED;
}
static DWORD STDMETHODCALLTYPE __loadds mf_retry(IMessageFilter FAR* p, HTASK hCallee, DWORD dwTick, DWORD dwRej)
{
    (void)p;
    log_fmt("CLI MF RetryRejectedCall callee=%04X tick=%lu rejType=%lu -> CANCEL(-1)\r\n",
            (UINT)hCallee, dwTick, dwRej);
    return 0xFFFFFFFFUL;
}
static DWORD STDMETHODCALLTYPE __loadds mf_pending(IMessageFilter FAR* p, HTASK hCallee, DWORD dwTick, DWORD dwPend)
{
    (void)p;
    log_fmt("CLI MF MessagePending callee=%04X tick=%lu pendType=%lu\r\n",
            (UINT)hCallee, dwTick, dwPend);
    return PENDINGMSG_WAITDEFPROCESS;
}
static IMessageFilterVtbl g_mfVtbl = { mf_qi, mf_addref, mf_release, mf_incoming, mf_retry, mf_pending };
static IMessageFilter g_mf = { &g_mfVtbl };

static HRESULT unmarshal_file(LPCSTR path, IMyTest FAR* FAR* pp)
{
    FileStm fs;
    HRESULT hr;
    *pp = NULL;
    fs.lpVtbl = &g_fsVtbl; fs.ref = 1;
    fs.hf = _lopen(path, OF_READ);
    if (fs.hf == HFILE_ERROR) return E_FAIL;
    hr = CoUnmarshalInterface((IStream FAR*)&fs, &IID_IMyTest, (LPVOID FAR*)pp);
    _lclose(fs.hf);
    return hr;
}

static HRESULT release_file(LPCSTR path)
{
    FileStm fs;
    HRESULT hr;
    fs.lpVtbl = &g_fsVtbl; fs.ref = 1;
    fs.hf = _lopen(path, OF_READ);
    if (fs.hf == HFILE_ERROR) return E_FAIL;
    hr = CoReleaseMarshalData((IStream FAR*)&fs);
    _lclose(fs.hf);
    return hr;
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    IMyTest FAR* pTest = NULL;
    IMyTest FAR* p1 = NULL;
    IMyTest FAR* p2 = NULL;
    IMyTest FAR* p3 = NULL;
    DWORD sum = 0;
    HRESULT hr;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;
    _lcreat("C:\\T7_CLI.LOG", 0);

    CoInitialize(NULL);
    CoRegisterMessageFilter(&g_mf, NULL);

    /* 1. Custom interface & custom proxy/stub DLL */
    hr = CoCreateInstance(&CLSID_T7_SRV, NULL, CLSCTX_LOCAL_SERVER, &IID_IMyTest, (LPVOID FAR*)&pTest);
    log_fmt("1. CoCreateInstance(custom)=%08lX pTest=%08lX\r\n", hr, (DWORD)pTest);

    if (pTest) {
        hr = pTest->lpVtbl->AddTwo(pTest, 40, 2, &sum);
        log_fmt("1b. AddTwo(40,2)=%08lX sum=%lu\r\n", hr, sum);

        /* 2. Nested call back into waiting client */
        sum = 0;
        hr = pTest->lpVtbl->Callback(pTest, (IUnknown FAR*)&g_cbObj, 7, 8, &sum);
        log_fmt("2. NestedCallback(7,8)=%08lX sum=%lu\r\n", hr, sum);

        /* 3. Cancelled call via RetryRejectedCall -> -1 */
        hr = pTest->lpVtbl->AddTwo(pTest, 999, 1, &sum); /* arms g_reject_next on server */
        log_fmt("3a. ArmReject AddTwo(999,1)=%08lX sum=%lu\r\n", hr, sum);
        hr = pTest->lpVtbl->AddTwo(pTest, 5, 6, &sum);
        log_fmt("3b. CancelledCall AddTwo(5,6)=%08lX\r\n", hr);
    }

    /* 4. TABLESTRONG unmarshalled twice & after CoReleaseMarshalData */
    hr = unmarshal_file("C:\\M_STRG.DAT", &p1);
    log_fmt("4a. TABLESTRONG unmarshal #1=%08lX\r\n", hr);
    hr = unmarshal_file("C:\\M_STRG.DAT", &p2);
    log_fmt("4b. TABLESTRONG unmarshal #2=%08lX samePtr:%d\r\n", hr, (p1 == p2));
    if (p1) { sum = 0; hr = p1->lpVtbl->AddTwo(p1, 10, 20, &sum); log_fmt("4c. p1->AddTwo=%08lX sum=%lu\r\n", hr, sum); }
    if (p1) { p1->lpVtbl->Release(p1); p1 = NULL; }
    if (p2) { p2->lpVtbl->Release(p2); p2 = NULL; }
    hr = release_file("C:\\M_STRG.DAT");
    log_fmt("4d. TABLESTRONG CoReleaseMarshalData=%08lX\r\n", hr);
    hr = unmarshal_file("C:\\M_STRG.DAT", &p3);
    log_fmt("4e. TABLESTRONG unmarshal #3(after release)=%08lX\r\n", hr);
    if (p3) { p3->lpVtbl->Release(p3); p3 = NULL; }

    /* 5. TABLEWEAK unmarshalled twice & after CoReleaseMarshalData */
    hr = unmarshal_file("C:\\M_WEAK.DAT", &p1);
    log_fmt("5a. TABLEWEAK unmarshal #1=%08lX\r\n", hr);
    hr = unmarshal_file("C:\\M_WEAK.DAT", &p2);
    log_fmt("5b. TABLEWEAK unmarshal #2=%08lX samePtr:%d\r\n", hr, (p1 == p2));
    if (p1) { p1->lpVtbl->Release(p1); p1 = NULL; }
    if (p2) { p2->lpVtbl->Release(p2); p2 = NULL; }
    hr = release_file("C:\\M_WEAK.DAT");
    log_fmt("5c. TABLEWEAK CoReleaseMarshalData=%08lX\r\n", hr);
    hr = unmarshal_file("C:\\M_WEAK.DAT", &p3);
    log_fmt("5d. TABLEWEAK unmarshal #3(after release)=%08lX\r\n", hr);
    if (p3) { p3->lpVtbl->Release(p3); p3 = NULL; }

    /* 6. Server terminated mid-call */
    if (pTest) {
        hr = pTest->lpVtbl->DieMidCall(pTest);
        log_fmt("6. DieMidCall=%08lX\r\n", hr);
        pTest->lpVtbl->Release(pTest);
        pTest = NULL;
    }

    CoUninitialize();
    log_s("CLI DONE\r\n");
    return 0;
}
