/* s4_ilb.c - Instrumented ILockBytes tracing exact ReadAt/WriteAt/Flush/SetSize/
   LockRegion/UnlockRegion/Stat call sequences and failure propagation in STORAGE.DLL.
   Build: wcl -q -ml -zw -bt=windows -l=windows s4_ilb.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

static HFILE g_hf = HFILE_ERROR;
static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s) { if (g_hf != HFILE_ERROR) _lwrite(g_hf, s, lstrlen(s)); }
static void log_fmt(LPCSTR fmt, ...)
{
    static char buf[256];
    wvsprintf(buf, fmt, (LPCSTR)(&fmt + 1));
    log_s(buf);
}
static void check(LPCSTR name, int cond)
{
    if (cond) { g_pass++; log_fmt("  CHECK %-42s PASS\r\n", name); }
    else      { g_fail++; log_fmt("  CHECK %-42s FAIL\r\n", name); }
}

static const GUID MY_IID_IUnk = {0x00000000L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_ILB  = {0x0000000AL, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};

static int guid_eq(const GUID FAR* a, const GUID FAR* b)
{
    const BYTE FAR* pa = (const BYTE FAR*)a;
    const BYTE FAR* pb = (const BYTE FAR*)b;
    int i;
    for (i = 0; i < 16; i++) if (pa[i] != pb[i]) return 0;
    return 1;
}

/* Custom in-memory ILockBytes backed by an HGLOBAL, with call logging + fault injection */
static HGLOBAL g_hMem = NULL;
static DWORD g_cbSize = 0;
static DWORD g_cbAlloc = 0;
static ULONG g_ref = 1;
static int g_trace = 1;
static HRESULT g_failFlush = 0;
static HRESULT g_failSetSize = 0;
static HRESULT g_failLock = 0;
static HRESULT g_failStat = 0;
static HRESULT g_failWrite = 0;
static DWORD g_grfLocksSup = LOCK_ONLYONCE | LOCK_EXCLUSIVE;

static HRESULT STDMETHODCALLTYPE __loadds my_qi(ILockBytes FAR* p, REFIID r, LPVOID FAR* ppv)
{
    if (guid_eq(r, &MY_IID_IUnk) || guid_eq(r, &MY_IID_ILB)) { g_ref++; *ppv = p; return 0; }
    *ppv = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE __loadds my_ar(ILockBytes FAR* p) { (void)p; return ++g_ref; }
static ULONG STDMETHODCALLTYPE __loadds my_rl(ILockBytes FAR* p) { (void)p; return --g_ref; }

static HRESULT STDMETHODCALLTYPE __loadds my_readat(ILockBytes FAR* p, ULARGE_INTEGER off, void HUGEP* pv, ULONG cb, ULONG FAR* pcbRead)
{
    BYTE FAR* base;
    ULONG n = 0;
    (void)p;
    if (g_trace) log_fmt("  ILB::ReadAt(off=0x%lX, cb=%lu)\r\n", off.LowPart, cb);
    if (off.HighPart == 0 && off.LowPart < g_cbSize) {
        n = g_cbSize - off.LowPart;
        if (n > cb) n = cb;
        base = (BYTE FAR*)GlobalLock(g_hMem);
        if (base) { _fmemcpy((void FAR*)pv, base + off.LowPart, (UINT)n); GlobalUnlock(g_hMem); }
    }
    if (pcbRead) *pcbRead = n;
    return 0;
}

static HRESULT STDMETHODCALLTYPE __loadds my_writeat(ILockBytes FAR* p, ULARGE_INTEGER off, const void HUGEP* pv, ULONG cb, ULONG FAR* pcbWritten)
{
    DWORD need;
    BYTE FAR* base;
    (void)p;
    if (g_trace) log_fmt("  ILB::WriteAt(off=0x%lX, cb=%lu)\r\n", off.LowPart, cb);
    if (g_failWrite != 0) { if (pcbWritten) *pcbWritten = 0; return g_failWrite; }
    need = off.LowPart + cb;
    if (need > g_cbAlloc) {
        HGLOBAL nh = GlobalReAlloc(g_hMem, need + 4096, GMEM_MOVEABLE | GMEM_ZEROINIT);
        if (!nh) return STG_E_MEDIUMFULL;
        g_hMem = nh; g_cbAlloc = need + 4096;
    }
    base = (BYTE FAR*)GlobalLock(g_hMem);
    if (base) { _fmemcpy(base + off.LowPart, (const void FAR*)pv, (UINT)cb); GlobalUnlock(g_hMem); }
    if (need > g_cbSize) g_cbSize = need;
    if (pcbWritten) *pcbWritten = cb;
    return 0;
}

static HRESULT STDMETHODCALLTYPE __loadds my_flush(ILockBytes FAR* p)
{
    (void)p;
    if (g_trace) log_s("  ILB::Flush()\r\n");
    return g_failFlush;
}

static HRESULT STDMETHODCALLTYPE __loadds my_setsize(ILockBytes FAR* p, ULARGE_INTEGER cb)
{
    (void)p;
    if (g_trace) log_fmt("  ILB::SetSize(cb=0x%lX)\r\n", cb.LowPart);
    if (g_failSetSize != 0) return g_failSetSize;
    if (cb.LowPart > g_cbAlloc) {
        HGLOBAL nh = GlobalReAlloc(g_hMem, cb.LowPart + 4096, GMEM_MOVEABLE | GMEM_ZEROINIT);
        if (!nh) return STG_E_MEDIUMFULL;
        g_hMem = nh; g_cbAlloc = cb.LowPart + 4096;
    }
    g_cbSize = cb.LowPart;
    return 0;
}

static HRESULT STDMETHODCALLTYPE __loadds my_lock(ILockBytes FAR* p, ULARGE_INTEGER off, ULARGE_INTEGER cb, DWORD lt)
{
    (void)p;
    if (g_trace) log_fmt("  ILB::LockRegion(off=0x%08lX, cb=%lu, type=%lu)\r\n", off.LowPart, cb.LowPart, lt);
    return g_failLock;
}

static HRESULT STDMETHODCALLTYPE __loadds my_unlock(ILockBytes FAR* p, ULARGE_INTEGER off, ULARGE_INTEGER cb, DWORD lt)
{
    (void)p;
    if (g_trace) log_fmt("  ILB::UnlockRegion(off=0x%08lX, cb=%lu, type=%lu)\r\n", off.LowPart, cb.LowPart, lt);
    return g_failLock;
}

static HRESULT STDMETHODCALLTYPE __loadds my_stat(ILockBytes FAR* p, STATSTG FAR* pst, DWORD fl)
{
    (void)p;
    if (g_trace) log_fmt("  ILB::Stat(flag=%lu) -> sz=0x%lX locks=0x%lX\r\n", fl, g_cbSize, g_grfLocksSup);
    if (g_failStat != 0) return g_failStat;
    _fmemset(pst, 0, sizeof(STATSTG));
    pst->type = STGTY_LOCKBYTES;
    pst->cbSize.LowPart = g_cbSize;
    pst->grfLocksSupported = g_grfLocksSup;
    return 0;
}

static ILockBytesVtbl g_myVtbl = { my_qi, my_ar, my_rl, my_readat, my_writeat, my_flush, my_setsize, my_lock, my_unlock, my_stat };
static ILockBytes g_myLB = { &g_myVtbl };

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    LPSTORAGE stg = NULL;
    LPSTREAM stm = NULL;
    HRESULT hr;
    ULONG cb = 0;
    char buf[16];
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    g_hf = _lcreat("C:\\S4_ILB.LOG", 0);
    CoInitialize(NULL);

    g_hMem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 8192);
    g_cbAlloc = 8192; g_cbSize = 0;

    /* 1. Trace StgCreateDocfileOnILockBytes -> CreateStream -> Write -> Release */
    log_s("=== 1. TRACE: StgCreateDocfileOnILockBytes (DIR, RW, SX, CRE) ===\r\n");
    hr = StgCreateDocfileOnILockBytes(&g_myLB, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_DIRECT, 0, &stg);
    log_fmt("  -> StgCreateDocfileOnILockBytes hr=%08lX\r\n", (DWORD)hr);
    check("CreateDocfileOnILockBytes", hr == 0 && stg != NULL);

    log_s("=== 2. TRACE: CreateStream + Write(10B) + Release ===\r\n");
    stg->lpVtbl->CreateStream(stg, "A", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
    stm->lpVtbl->Write(stm, "0123456789", 10, &cb);
    stm->lpVtbl->Release(stm); stm = NULL;
    stg->lpVtbl->Release(stg); stg = NULL;

    /* 3. Trace StgOpenStorageOnILockBytes -> OpenStream -> Read -> Release */
    log_s("=== 3. TRACE: StgOpenStorageOnILockBytes (DIR, R, SX) ===\r\n");
    hr = StgOpenStorageOnILockBytes(&g_myLB, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE | STGM_DIRECT, NULL, 0, &stg);
    log_fmt("  -> StgOpenStorageOnILockBytes hr=%08lX\r\n", (DWORD)hr);
    check("OpenStorageOnILockBytes", hr == 0 && stg != NULL);
    if (stg) {
        stg->lpVtbl->OpenStream(stg, "A", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &stm);
        _fmemset(buf, 0, sizeof(buf));
        if (stm) { stm->lpVtbl->Read(stm, buf, 10, &cb); stm->lpVtbl->Release(stm); }
        check("Read back 0123456789", cb == 10 && _fmemcmp(buf, "0123456789", 10) == 0);
        stg->lpVtbl->Release(stg); stg = NULL;
    }

    /* 4. Fault injection on custom ILockBytes */
    g_trace = 0;
    log_s("=== 4. FAULT INJECTION ON ILockBytes ===\r\n");

    /* 4a. LockRegion returns E_NOTIMPL with grfLocksSupported=0 */
    g_grfLocksSup = 0; g_failLock = STG_E_INVALIDFUNCTION;
    hr = StgOpenStorageOnILockBytes(&g_myLB, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, NULL, 0, &stg);
    log_fmt("  grfLocksSup=0 + LockRegion=80030001 -> open hr=%08lX\r\n", (DWORD)hr);
    check("Open succeeds when grfLocksSupported=0", hr == 0 && stg != NULL);
    if (stg) { stg->lpVtbl->Release(stg); stg = NULL; }

    /* 4b. LockRegion fails with STG_E_LOCKVIOLATION when grfLocksSupported != 0 */
    g_grfLocksSup = LOCK_ONLYONCE; g_failLock = STG_E_LOCKVIOLATION;
    hr = StgOpenStorageOnILockBytes(&g_myLB, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, NULL, 0, &stg);
    log_fmt("  grfLocksSup=ONLYONCE + Lock=LOCKVIOLATION -> open hr=%08lX\r\n", (DWORD)hr);
    check("Open fails on LockRegion LOCKVIOLATION", hr != 0);
    if (stg) { stg->lpVtbl->Release(stg); stg = NULL; }
    g_failLock = 0;

    /* 4c. Flush fails with STG_E_MEDIUMFULL */
    g_failFlush = STG_E_MEDIUMFULL;
    hr = StgCreateDocfileOnILockBytes(&g_myLB, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &stg);
    log_fmt("  Flush=MEDIUMFULL -> create hr=%08lX\r\n", (DWORD)hr);
    if (stg) { stg->lpVtbl->Release(stg); stg = NULL; }
    g_failFlush = 0;

    /* 4d. SetSize fails with STG_E_MEDIUMFULL */
    g_failSetSize = STG_E_MEDIUMFULL;
    hr = StgCreateDocfileOnILockBytes(&g_myLB, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &stg);
    log_fmt("  SetSize=MEDIUMFULL -> create hr=%08lX\r\n", (DWORD)hr);
    check("Create fails when SetSize fails", hr != 0);
    if (stg) { stg->lpVtbl->Release(stg); stg = NULL; }
    g_failSetSize = 0;

    /* 4e. Stat fails with STG_E_ACCESSDENIED */
    g_failStat = STG_E_ACCESSDENIED;
    hr = StgOpenStorageOnILockBytes(&g_myLB, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, NULL, 0, &stg);
    log_fmt("  Stat=ACCESSDENIED -> open hr=%08lX\r\n", (DWORD)hr);
    check("Open fails when Stat fails", hr != 0);
    if (stg) { stg->lpVtbl->Release(stg); stg = NULL; }
    g_failStat = 0;

    GlobalFree(g_hMem);
    CoUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    if (g_hf != HFILE_ERROR) _lclose(g_hf);
    return 0;
}
