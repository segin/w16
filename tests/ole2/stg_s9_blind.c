/* s9_blind.c - Verifies the 5 blind predictions recorded before building/running.
   Build: wcl -q -ml -zw -bt=windows -l=windows s9_blind.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\S9_BLIND.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\S9_BLIND.LOG", 0);
    if (hf == HFILE_ERROR) return;
    _llseek(hf, 0, 2);
    _lwrite(hf, s, lstrlen(s));
    _lclose(hf);
}
static void log_fmt(LPCSTR fmt, ...)
{
    static char buf[256];
    wvsprintf(buf, fmt, (LPCSTR)(&fmt + 1));
    log_s(buf);
}
static void check(LPCSTR name, int cond)
{
    if (cond) { g_pass++; log_fmt("  CHECK %-44s PASS\r\n", name); }
    else      { g_fail++; log_fmt("  CHECK %-44s FAIL\r\n", name); }
}

/* Minimal logging ILockBytes for BP4 */
static const GUID MY_IID_IUnk = {0x00000000L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_ILB  = {0x0000000AL, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static int guid_eq(const GUID FAR* a, const GUID FAR* b)
{
    const BYTE FAR* pa = (const BYTE FAR*)a; const BYTE FAR* pb = (const BYTE FAR*)b; int i;
    for (i = 0; i < 16; i++) if (pa[i] != pb[i]) return 0;
    return 1;
}
static HGLOBAL g_hMem = NULL;
static DWORD g_cbSz = 0, g_cbAl = 0;
static ULONG g_ref = 1;
static int g_bp4Log = 0;
static int g_sawLock17 = 0, g_sawUnlock17 = 0, g_sawFlush = 0;

static HRESULT STDMETHODCALLTYPE __loadds b_qi(ILockBytes FAR* p, REFIID r, LPVOID FAR* ppv)
{ if (guid_eq(r, &MY_IID_IUnk) || guid_eq(r, &MY_IID_ILB)) { g_ref++; *ppv = p; return 0; } *ppv = NULL; return E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE __loadds b_ar(ILockBytes FAR* p) { (void)p; return ++g_ref; }
static ULONG STDMETHODCALLTYPE __loadds b_rl(ILockBytes FAR* p) { (void)p; return --g_ref; }
static HRESULT STDMETHODCALLTYPE __loadds b_read(ILockBytes FAR* p, ULARGE_INTEGER off, void HUGEP* pv, ULONG cb, ULONG FAR* pcb)
{
    ULONG n = 0; BYTE FAR* base; (void)p;
    if (off.HighPart == 0 && off.LowPart < g_cbSz) {
        n = g_cbSz - off.LowPart; if (n > cb) n = cb;
        base = (BYTE FAR*)GlobalLock(g_hMem);
        if (base) { _fmemcpy((void FAR*)pv, base + off.LowPart, (UINT)n); GlobalUnlock(g_hMem); }
    }
    if (pcb) *pcb = n; return 0;
}
static HRESULT STDMETHODCALLTYPE __loadds b_write(ILockBytes FAR* p, ULARGE_INTEGER off, const void HUGEP* pv, ULONG cb, ULONG FAR* pcb)
{
    DWORD need = off.LowPart + cb; BYTE FAR* base; (void)p;
    if (g_bp4Log) log_fmt("    BP4 WriteAt(0x%lX, %lu)\r\n", off.LowPart, cb);
    if (need > g_cbAl) { g_hMem = GlobalReAlloc(g_hMem, need + 4096, GMEM_MOVEABLE | GMEM_ZEROINIT); g_cbAl = need + 4096; }
    base = (BYTE FAR*)GlobalLock(g_hMem);
    if (base) { _fmemcpy(base + off.LowPart, (const void FAR*)pv, (UINT)cb); GlobalUnlock(g_hMem); }
    if (need > g_cbSz) g_cbSz = need;
    if (pcb) *pcb = cb; return 0;
}
static HRESULT STDMETHODCALLTYPE __loadds b_flush(ILockBytes FAR* p)
{ (void)p; if (g_bp4Log) { log_s("    BP4 Flush()\r\n"); g_sawFlush = 1; } return 0; }
static HRESULT STDMETHODCALLTYPE __loadds b_setsize(ILockBytes FAR* p, ULARGE_INTEGER cb)
{
    (void)p;
    if (cb.LowPart > g_cbAl) { g_hMem = GlobalReAlloc(g_hMem, cb.LowPart + 4096, GMEM_MOVEABLE | GMEM_ZEROINIT); g_cbAl = cb.LowPart + 4096; }
    g_cbSz = cb.LowPart; return 0;
}
static HRESULT STDMETHODCALLTYPE __loadds b_lock(ILockBytes FAR* p, ULARGE_INTEGER off, ULARGE_INTEGER cb, DWORD lt)
{
    (void)p;
    if (g_bp4Log) {
        log_fmt("    BP4 LockRegion(0x%08lX, %lu, %lu)\r\n", off.LowPart, cb.LowPart, lt);
        if (off.LowPart == 0x7FFFFF80UL && cb.LowPart == 17 && lt == 4) g_sawLock17 = 1;
    }
    return 0;
}
static HRESULT STDMETHODCALLTYPE __loadds b_unlock(ILockBytes FAR* p, ULARGE_INTEGER off, ULARGE_INTEGER cb, DWORD lt)
{
    (void)p;
    if (g_bp4Log) {
        log_fmt("    BP4 UnlockRegion(0x%08lX, %lu, %lu)\r\n", off.LowPart, cb.LowPart, lt);
        if (off.LowPart == 0x7FFFFF80UL && cb.LowPart == 17 && lt == 4) g_sawUnlock17 = 1;
    }
    return 0;
}
static HRESULT STDMETHODCALLTYPE __loadds b_stat(ILockBytes FAR* p, STATSTG FAR* pst, DWORD fl)
{
    (void)p;(void)fl; _fmemset(pst, 0, sizeof(STATSTG));
    pst->type = STGTY_LOCKBYTES; pst->cbSize.LowPart = g_cbSz; pst->grfLocksSupported = LOCK_ONLYONCE;
    return 0;
}
static ILockBytesVtbl g_bVtbl = { b_qi, b_ar, b_rl, b_read, b_write, b_flush, b_setsize, b_lock, b_unlock, b_stat };
static ILockBytes g_bLB = { &g_bVtbl };

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    HRESULT hr;
    LPLOCKBYTES lb = NULL;
    LPSTORAGE stg = NULL;
    LPSTREAM stm = NULL;
    ULONG cb = 0;
    ULARGE_INTEGER u0 = {0, 0}, uli;
    LARGE_INTEGER z = {0, 0};
    STATSTG st;
    static BYTE buf[2048];
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    _lclose(_lcreat("C:\\S9_BLIND.LOG", 0));
    CoInitialize(NULL);

    /* BP1: Beta-1 signature D0 CF 11 E0 0E 11 FC 0D -> predict STG_E_OLDFORMAT (80030104) */
    log_s("=== BP1: Beta-1 signature ===\r\n");
    _fmemset(buf, 0, 512);
    buf[0]=0xD0; buf[1]=0xCF; buf[2]=0x11; buf[3]=0xE0; buf[4]=0x0E; buf[5]=0x11; buf[6]=0xFC; buf[7]=0x0D;
    CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
    lb->lpVtbl->WriteAt(lb, u0, buf, 512, &cb);
    hr = StgOpenStorageOnILockBytes(lb, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, NULL, 0, &stg);
    if (stg) { stg->lpVtbl->Release(stg); stg = NULL; }
    lb->lpVtbl->Release(lb); lb = NULL;
    log_fmt("  BP1 observed hr=%08lX (predicted 80030104)\r\n", (DWORD)hr);
    check("BP1 Beta-1 sig == 80030104", (DWORD)hr == 0x80030104UL);

    /* BP2: StgSetTimes with pmtime == NULL -> predict STG_E_UNKNOWN (800300FD) */
    log_s("=== BP2: StgSetTimes(pmtime=NULL) ===\r\n");
    hr = StgSetTimes("C:\\BP_FILE.STG", NULL, NULL, NULL);
    log_fmt("  BP2 observed hr=%08lX (predicted 800300FD)\r\n", (DWORD)hr);
    check("BP2 StgSetTimes(NULL) == 800300FD", (DWORD)hr == 0x800300FDUL);

    /* BP3: Empty docfile exact bytes */
    log_s("=== BP3: Empty docfile exact bytes ===\r\n");
    CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
    StgCreateDocfileOnILockBytes(lb, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_DIRECT, 0, &stg);
    stg->lpVtbl->Release(stg); stg = NULL;
    lb->lpVtbl->Stat(lb, &st, STATFLAG_NONAME);
    lb->lpVtbl->ReadAt(lb, u0, buf, 1536, &cb);
    lb->lpVtbl->Release(lb); lb = NULL;
    {
        static const BYTE expHdr[80] = {
            0xD0,0xCF,0x11,0xE0,0xA1,0xB1,0x1A,0xE1,
            0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,
            0x3B,0x00, 0x03,0x00, 0xFE,0xFF, 0x09,0x00, 0x06,0x00,
            0,0,0,0,0,0,0,0,0,0,
            0x01,0x00,0x00,0x00, 0x01,0x00,0x00,0x00, 0x00,0x00,0x00,0x00, 0x00,0x10,0x00,0x00,
            0xFE,0xFF,0xFF,0xFF, 0x00,0x00,0x00,0x00, 0xFE,0xFF,0xFF,0xFF, 0x00,0x00,0x00,0x00,
            0x00,0x00,0x00,0x00
        };
        static const BYTE expFat[8] = { 0xFD,0xFF,0xFF,0xFF, 0xFE,0xFF,0xFF,0xFF };
        static const BYTE expRoot[22] = { 'R',0,'o',0,'o',0,'t',0,' ',0,'E',0,'n',0,'t',0,'r',0,'y',0,0,0 };
        static const BYTE expMeta[16] = { 0x16,0x00,0x05,0x00, 0xFF,0xFF,0xFF,0xFF, 0xFF,0xFF,0xFF,0xFF, 0xFF,0xFF,0xFF,0xFF };
        static const BYTE expTail[8]  = { 0xFE,0xFF,0xFF,0xFF, 0x00,0x00,0x00,0x00 };
        int ok = (st.cbSize.LowPart == 1536 &&
                  _fmemcmp(buf, expHdr, 80) == 0 &&
                  _fmemcmp(buf + 0x200, expFat, 8) == 0 &&
                  _fmemcmp(buf + 0x400, expRoot, 22) == 0 &&
                  _fmemcmp(buf + 0x440, expMeta, 16) == 0 &&
                  _fmemcmp(buf + 0x474, expTail, 8) == 0);
        int i;
        for (i = 0x50; i < 0x200; i++) if (buf[i] != 0xFF) ok = 0;
        for (i = 0x208; i < 0x400; i++) if (buf[i] != 0xFF) ok = 0;
        log_fmt("  BP3 sz=%lu match=%d\r\n", st.cbSize.LowPart, ok);
        check("BP3 exact empty docfile bytes", ok);
    }

    /* BP4: Transacted Commit(STGC_OVERWRITE) lock/flush sequence */
    log_s("=== BP4: Transacted Commit(STGC_OVERWRITE) sequence ===\r\n");
    g_hMem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 8192); g_cbAl = 8192; g_cbSz = 0;
    StgCreateDocfileOnILockBytes(&g_bLB, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_TRANSACTED, 0, &stg);
    stg->lpVtbl->CreateStream(stg, "X", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
    stm->lpVtbl->Write(stm, "0123456789ABCDEF", 16, &cb);
    stm->lpVtbl->Release(stm); stm = NULL;
    g_bp4Log = 1;
    hr = stg->lpVtbl->Commit(stg, STGC_OVERWRITE);
    g_bp4Log = 0;
    stg->lpVtbl->Release(stg); stg = NULL;
    GlobalFree(g_hMem);
    log_fmt("  BP4 Commit hr=%08lX lock17=%d flush=%d unlock17=%d\r\n", (DWORD)hr, g_sawLock17, g_sawFlush, g_sawUnlock17);
    check("BP4 Commit(OVERWRITE) lock17+flush+unlock17", hr == 0 && g_sawLock17 && g_sawFlush && g_sawUnlock17);

    /* BP5: Mini-stream promotion (10 -> 4096) & demotion (4096 -> 5) */
    log_s("=== BP5: Mini-stream promotion & demotion ===\r\n");
    CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
    StgCreateDocfileOnILockBytes(lb, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_DIRECT, 0, &stg);
    stg->lpVtbl->CreateStream(stg, "P", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
    stm->lpVtbl->Write(stm, "0123456789", 10, &cb);
    uli.LowPart = 4096; uli.HighPart = 0;
    stm->lpVtbl->SetSize(stm, uli);
    stm->lpVtbl->Seek(stm, z, STREAM_SEEK_SET, NULL);
    _fmemset(buf, 0xCC, 16);
    stm->lpVtbl->Read(stm, buf, 16, &cb);
    {
        int ok1 = (cb == 16 && _fmemcmp(buf, "0123456789", 10) == 0 && buf[10]==0 && buf[15]==0);
        uli.LowPart = 5; uli.HighPart = 0;
        stm->lpVtbl->SetSize(stm, uli);
        stm->lpVtbl->Seek(stm, z, STREAM_SEEK_SET, NULL);
        _fmemset(buf, 0xCC, 16);
        stm->lpVtbl->Read(stm, buf, 16, &cb);
        stm->lpVtbl->Stat(stm, &st, STATFLAG_NONAME);
        stm->lpVtbl->Release(stm); stm = NULL;
        stg->lpVtbl->Release(stg); stg = NULL;
        /* Inspect header csectMiniFat (+0x40) and Root Entry._ulSize (+0x478) */
        lb->lpVtbl->ReadAt(lb, u0, buf, 1536, &cb);
        lb->lpVtbl->Release(lb); lb = NULL;
        {
            DWORD cmfat = *(DWORD FAR*)(buf + 0x40);
            DWORD rootSz = *(DWORD FAR*)(buf + 0x478);
            int ok2 = (ok1 && st.cbSize.LowPart == 5 && _fmemcmp(buf, "\xD0\xCF\x11\xE0", 4) == 0 && cmfat == 1 && rootSz == 64);
            log_fmt("  BP5 promo=%d cbSize=%lu csectMiniFat=%lu rootMiniSz=%lu\r\n", ok1, st.cbSize.LowPart, cmfat, rootSz);
            check("BP5 promo & demotion back to mini-stream", ok2);
        }
    }

    CoUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
