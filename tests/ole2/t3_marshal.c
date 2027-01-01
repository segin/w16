#include <windows.h>
#include <dos.h>
#include <compobj.h>
#include <storage.h>
#include <string.h>

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\T3_MAR.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\T3_MAR.LOG", 0);
    if (hf == HFILE_ERROR) return;
    _llseek(hf, 0, 2);
    _lwrite(hf, s, lstrlen(s));
    _lclose(hf);
}

static void write_bin(LPCSTR path, const void FAR *p, UINT len)
{
    HFILE hf = _lcreat(path, 0);
    if (hf == HFILE_ERROR) return;
    _lwrite(hf, p, len);
    _lclose(hf);
}

static const GUID MY_IID_IUnk  = {0x00000000L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_ICF   = {0x00000001L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IMar  = {0x00000003L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_CLSID_TST = {0xAABBCCDDL, 0x1122, 0x3344, {0x55,0x66,0x77,0x88,0x99,0x00,0xAA,0xBB}};

/* Minimal IUnknown object for standard marshalling */
typedef struct {
    IUnknownVtbl FAR *lpVtbl;
    ULONG cRef;
} DummyObj;

static HRESULT FAR __cdecl __loadds D_QI(IUnknown FAR *This, REFIID riid, LPVOID FAR *ppv)
{
    if (IsEqualGUID(riid, &MY_IID_IUnk)) {
        *ppv = This;
        ((DummyObj FAR *)This)->cRef++;
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}
static ULONG FAR __cdecl D_AddRef(IUnknown FAR *This) { return ++((DummyObj FAR *)This)->cRef; }
static ULONG FAR __cdecl D_Release(IUnknown FAR *This) { return --((DummyObj FAR *)This)->cRef; }
static IUnknownVtbl g_DummyVtbl = { D_QI, D_AddRef, D_Release };

/* Minimal in-memory IStream for capturing exact marshalled bytes */
typedef struct {
    IStreamVtbl FAR *lpVtbl;
    ULONG cRef;
    BYTE buf[512];
    ULONG pos;
    ULONG len;
} MemStream;

static HRESULT FAR __cdecl MS_QI(IStream FAR *This, REFIID riid, LPVOID FAR *ppv) { (void)riid; *ppv = This; ((MemStream FAR*)This)->cRef++; return S_OK; }
static ULONG FAR __cdecl MS_AddRef(IStream FAR *This) { return ++((MemStream FAR*)This)->cRef; }
static ULONG FAR __cdecl MS_Release(IStream FAR *This) { return --((MemStream FAR*)This)->cRef; }
static HRESULT FAR __cdecl MS_Read(IStream FAR *This, void HUGEP *pv, ULONG cb, ULONG FAR *pcbRead)
{
    MemStream FAR *ms = (MemStream FAR *)This;
    ULONG avail = (ms->pos < ms->len) ? (ms->len - ms->pos) : 0;
    ULONG n = (cb < avail) ? cb : avail;
    if (n) _fmemcpy(pv, ms->buf + ms->pos, (size_t)n);
    ms->pos += n;
    if (pcbRead) *pcbRead = n;
    return (n == cb) ? S_OK : S_FALSE;
}
static HRESULT FAR __cdecl MS_Write(IStream FAR *This, const void HUGEP *pv, ULONG cb, ULONG FAR *pcbWritten)
{
    MemStream FAR *ms = (MemStream FAR *)This;
    ULONG n = (ms->pos + cb <= sizeof(ms->buf)) ? cb : (sizeof(ms->buf) - ms->pos);
    if (n) _fmemcpy(ms->buf + ms->pos, pv, (size_t)n);
    ms->pos += n;
    if (ms->pos > ms->len) ms->len = ms->pos;
    if (pcbWritten) *pcbWritten = n;
    return S_OK;
}
static HRESULT FAR __cdecl MS_Seek(IStream FAR *This, LARGE_INTEGER dlibMove, DWORD dwOrigin, ULARGE_INTEGER FAR *plibNew)
{
    MemStream FAR *ms = (MemStream FAR *)This;
    long off = (long)dlibMove.LowPart;
    if (dwOrigin == STREAM_SEEK_SET) ms->pos = (ULONG)off;
    else if (dwOrigin == STREAM_SEEK_CUR) ms->pos = (ULONG)((long)ms->pos + off);
    else if (dwOrigin == STREAM_SEEK_END) ms->pos = (ULONG)((long)ms->len + off);
    if (plibNew) { plibNew->LowPart = ms->pos; plibNew->HighPart = 0; }
    return S_OK;
}
static HRESULT FAR __cdecl MS_SetSize(IStream FAR *T, ULARGE_INTEGER s) { (void)T;(void)s; return E_NOTIMPL; }
static HRESULT FAR __cdecl MS_CopyTo(IStream FAR *T, IStream FAR *p, ULARGE_INTEGER c, ULARGE_INTEGER FAR *r, ULARGE_INTEGER FAR *w) { (void)T;(void)p;(void)c;(void)r;(void)w; return E_NOTIMPL; }
static HRESULT FAR __cdecl MS_Commit(IStream FAR *T, DWORD f) { (void)T;(void)f; return S_OK; }
static HRESULT FAR __cdecl MS_Revert(IStream FAR *T) { (void)T; return E_NOTIMPL; }
static HRESULT FAR __cdecl MS_Lock(IStream FAR *T, ULARGE_INTEGER a, ULARGE_INTEGER b, DWORD c) { (void)T;(void)a;(void)b;(void)c; return E_NOTIMPL; }
static HRESULT FAR __cdecl MS_Unlock(IStream FAR *T, ULARGE_INTEGER a, ULARGE_INTEGER b, DWORD c) { (void)T;(void)a;(void)b;(void)c; return E_NOTIMPL; }
static HRESULT FAR __cdecl MS_Stat(IStream FAR *T, STATSTG FAR *p, DWORD f) { (void)T;(void)p;(void)f; return E_NOTIMPL; }
static HRESULT FAR __cdecl MS_Clone(IStream FAR *T, IStream FAR * FAR *p) { (void)T;(void)p; return E_NOTIMPL; }

static IStreamVtbl g_MSVtbl = {
    MS_QI, MS_AddRef, MS_Release, MS_Read, MS_Write, MS_Seek,
    MS_SetSize, MS_CopyTo, MS_Commit, MS_Revert, MS_Lock, MS_Unlock, MS_Stat, MS_Clone
};

static MemStream g_ms;
static DummyObj g_obj;

static void dump_hex(LPCSTR label, LPBYTE p, ULONG n)
{
    char line[256], tmp[8];
    ULONG i;
    wsprintf(line, "%ls (%luB):", label, n);
    log_s(line);
    for (i = 0; i < n && i < 64; i++) {
        wsprintf(tmp, " %02X", p[i]);
        log_s(tmp);
    }
    log_s("\r\n");
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    char line[200];
    HRESULT hr;
    IUnknown FAR *pUnm = NULL;
    DWORD dwReg = 0;
    (void)hInst; (void)hPrev; (void)lpCmd; (void)nShow;

    { HFILE hf = _lcreat("C:\\T3_MAR.LOG", 0); if (hf != HFILE_ERROR) _lclose(hf); }

    /* Test CoRegisterClassObject before CoInitialize -> E_OUTOFMEMORY (80000002)! */
    g_obj.lpVtbl = &g_DummyVtbl; g_obj.cRef = 1;
    hr = CoRegisterClassObject(&MY_CLSID_TST, (IUnknown FAR *)&g_obj, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &dwReg);
    wsprintf(line, "Before CoInit: CoRegisterClassObject=%08lX\r\n", hr);
    log_s(line);

    CoInitialize(NULL);

    /* 1. CoMarshalHresult / CoUnmarshalHresult */
    g_ms.lpVtbl = &g_MSVtbl; g_ms.cRef = 1; g_ms.pos = 0; g_ms.len = 0;
    hr = CoMarshalHresult((IStream FAR *)&g_ms, E_INVALIDARG);
    dump_hex("MarshalHresult(E_INVALIDARG)", g_ms.buf, g_ms.len);
    g_ms.pos = 0;
    {
        HRESULT hrOut = 0;
        hr = CoUnmarshalHresult((IStream FAR *)&g_ms, &hrOut);
        wsprintf(line, "UnmarshalHresult=%08lX val=%08lX\r\n", hr, hrOut);
        log_s(line);
    }

    /* 2. Standard CoMarshalInterface: MSHLFLAGS_NORMAL (0) */
    g_ms.pos = 0; g_ms.len = 0;
    hr = CoMarshalInterface((IStream FAR *)&g_ms, &MY_IID_IUnk, (IUnknown FAR *)&g_obj, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL);
    wsprintf(line, "CoMarshalInterface(NORMAL)=%08lX len=%lu cRef=%lu\r\n", hr, g_ms.len, g_obj.cRef);
    log_s(line);
    dump_hex("STD_NORMAL", g_ms.buf, g_ms.len);
    write_bin("C:\\M_NORM.BIN", g_ms.buf, (UINT)g_ms.len);

    /* Unmarshal in same task -> returns same pointer directly! */
    g_ms.pos = 0; pUnm = NULL;
    hr = CoUnmarshalInterface((IStream FAR *)&g_ms, &MY_IID_IUnk, (LPVOID FAR *)&pUnm);
    wsprintf(line, "CoUnmarshalInterface(same-task)=%08lX same_ptr=%d cRef=%lu\r\n", hr, (pUnm == (IUnknown FAR *)&g_obj), g_obj.cRef);
    log_s(line);
    if (pUnm) pUnm->lpVtbl->Release(pUnm);

    /* 3. Standard CoMarshalInterface: MSHLFLAGS_TABLESTRONG (1) + CoReleaseMarshalData */
    g_ms.pos = 0; g_ms.len = 0;
    hr = CoMarshalInterface((IStream FAR *)&g_ms, &MY_IID_IUnk, (IUnknown FAR *)&g_obj, MSHCTX_LOCAL, NULL, MSHLFLAGS_TABLESTRONG);
    wsprintf(line, "CoMarshalInterface(TABLESTRONG)=%08lX len=%lu\r\n", hr, g_ms.len);
    log_s(line);
    dump_hex("STD_STRONG", g_ms.buf, g_ms.len);
    write_bin("C:\\M_STRG.BIN", g_ms.buf, (UINT)g_ms.len);
    g_ms.pos = 0;
    hr = CoReleaseMarshalData((IStream FAR *)&g_ms);
    wsprintf(line, "CoReleaseMarshalData(TABLESTRONG)=%08lX\r\n", hr);
    log_s(line);

    /* 4. Standard CoMarshalInterface: MSHLFLAGS_TABLEWEAK (2) */
    g_ms.pos = 0; g_ms.len = 0;
    hr = CoMarshalInterface((IStream FAR *)&g_ms, &MY_IID_IUnk, (IUnknown FAR *)&g_obj, MSHCTX_LOCAL, NULL, MSHLFLAGS_TABLEWEAK);
    wsprintf(line, "CoMarshalInterface(TABLEWEAK)=%08lX len=%lu\r\n", hr, g_ms.len);
    log_s(line);
    dump_hex("STD_WEAK", g_ms.buf, g_ms.len);
    write_bin("C:\\M_WEAK.BIN", g_ms.buf, (UINT)g_ms.len);
    g_ms.pos = 0;
    CoReleaseMarshalData((IStream FAR *)&g_ms);

    /* 5. Invalid MSHCTX -> E_INVALIDARG */
    g_ms.pos = 0; g_ms.len = 0;
    hr = CoMarshalInterface((IStream FAR *)&g_ms, &MY_IID_IUnk, (IUnknown FAR *)&g_obj, 99, NULL, MSHLFLAGS_NORMAL);
    wsprintf(line, "CoMarshalInterface(bad ctx=99)=%08lX\r\n", hr);
    log_s(line);

    /* 6. CoLockObjectExternal & CoDisconnectObject */
    hr = CoLockObjectExternal((IUnknown FAR *)&g_obj, TRUE, TRUE);
    wsprintf(line, "CoLockObjectExternal(TRUE)=%08lX cRef=%lu\r\n", hr, g_obj.cRef);
    log_s(line);
    hr = CoLockObjectExternal((IUnknown FAR *)&g_obj, FALSE, TRUE);
    wsprintf(line, "CoLockObjectExternal(FALSE)=%08lX cRef=%lu\r\n", hr, g_obj.cRef);
    log_s(line);
    hr = CoDisconnectObject((IUnknown FAR *)&g_obj, 0);
    wsprintf(line, "CoDisconnectObject=%08lX cRef=%lu\r\n", hr, g_obj.cRef);
    log_s(line);

    /* 7. CoRegisterClassObject invalid flags + valid register/revoke */
    hr = CoRegisterClassObject(&MY_CLSID_TST, (IUnknown FAR *)&g_obj, CLSCTX_INPROC_HANDLER, REGCLS_MULTIPLEUSE, &dwReg);
    wsprintf(line, "CoReg(INPROC_HANDLER)=%08lX\r\n", hr);
    log_s(line);
    hr = CoRegisterClassObject(&MY_CLSID_TST, (IUnknown FAR *)&g_obj, CLSCTX_INPROC_SERVER, REGCLS_SINGLEUSE, &dwReg);
    wsprintf(line, "CoReg(INPROC_SERVER|SINGLEUSE)=%08lX\r\n", hr);
    log_s(line);
    hr = CoRegisterClassObject(&MY_CLSID_TST, (IUnknown FAR *)&g_obj, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &dwReg);
    wsprintf(line, "CoReg(LOCAL_SERVER|MULTIPLEUSE)=%08lX cookie=%08lX (VAR)\r\n", hr, dwReg);
    log_s(line);
    {
        DWORD dwReg2 = 0;
        hr = CoRegisterClassObject(&MY_CLSID_TST, (IUnknown FAR *)&g_obj, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &dwReg2);
        wsprintf(line, "CoReg(same pUnk twice)=%08lX\r\n", hr);
        log_s(line);
    }
    hr = CoRevokeClassObject(dwReg);
    wsprintf(line, "CoRevokeClassObject=%08lX\r\n", hr);
    log_s(line);

    CoUninitialize();
    log_s("T3_MAR DONE\r\n");
    return 0;
}
