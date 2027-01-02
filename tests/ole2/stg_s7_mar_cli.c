/* s7_mar_cli.c - Cross-process marshalling client for STORAGE.DLL objects.
   Unmarshals IStorage, IStream, ILockBytes from C:\S7_*.BIN, checks shared
   position & uncommitted changes, then waits for server exit and tests again.
   Build: wcl -q -ml -zw -bt=windows -l=windows s7_mar_cli.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\S7_MAR.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\S7_MAR.LOG", 0);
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

static const GUID MY_IID_ILB  = {0x0000000AL, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IStg = {0x0000000BL, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IStm = {0x0000000CL, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};

static HRESULT unmarshal_from_file(LPCSTR binpath, const GUID FAR* riid, LPVOID FAR* ppv)
{
    static BYTE buf[512];
    HFILE hf = _lopen(binpath, OF_READ);
    UINT n;
    LPSTREAM pms = NULL;
    ULONG cb = 0;
    LARGE_INTEGER z = {0, 0};
    HRESULT hr;
    *ppv = NULL;
    if (hf == HFILE_ERROR) return STG_E_FILENOTFOUND;
    n = _lread(hf, buf, sizeof(buf));
    _lclose(hf);
    CreateStreamOnHGlobal(NULL, TRUE, &pms);
    pms->lpVtbl->Write(pms, buf, n, &cb);
    pms->lpVtbl->Seek(pms, z, STREAM_SEEK_SET, NULL);
    hr = CoUnmarshalInterface(pms, riid, ppv);
    pms->lpVtbl->Release(pms);
    return hr;
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    LPSTORAGE stg = NULL;
    LPSTREAM stm = NULL;
    LPLOCKBYTES lb = NULL;
    HRESULT hr;
    ULONG cb = 0;
    char buf[16];
    ULARGE_INTEGER u0 = {0, 0};
    LARGE_INTEGER z = {0, 0};
    DWORD t0;
    MSG msg;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    OleInitialize(NULL);
    log_s("=== [CLI] UNMARSHAL WHILE SERVER ALIVE ===\r\n");

    hr = unmarshal_from_file("C:\\S7_STG.BIN", &MY_IID_IStg, (LPVOID FAR*)&stg);
    log_fmt("  Unmarshal IStorage hr=%08lX ptr=(VAR)%08lX\r\n", (DWORD)hr, (DWORD)stg);
    check("Unmarshal IStorage", hr == 0 && stg != NULL);

    hr = unmarshal_from_file("C:\\S7_STM.BIN", &MY_IID_IStm, (LPVOID FAR*)&stm);
    log_fmt("  Unmarshal IStream  hr=%08lX ptr=(VAR)%08lX\r\n", (DWORD)hr, (DWORD)stm);
    check("Unmarshal IStream", hr == 0 && stm != NULL);

    hr = unmarshal_from_file("C:\\S7_LB.BIN", &MY_IID_ILB, (LPVOID FAR*)&lb);
    log_fmt("  Unmarshal ILockBytes hr=%08lX ptr=(VAR)%08lX\r\n", (DWORD)hr, (DWORD)lb);
    check("Unmarshal ILockBytes", hr == 0 && lb != NULL);

    /* Check if IStream inherited pos=2 and sees uncommitted "CDEFGH" */
    if (stm) {
        ULARGE_INTEGER pos = {0, 0};
        stm->lpVtbl->Seek(stm, z, STREAM_SEEK_CUR, &pos);
        _fmemset(buf, 0, sizeof(buf));
        hr = stm->lpVtbl->Read(stm, buf, 4, &cb);
        log_fmt("  CLI IStream pos=%lu Read hr=%08lX cb=%lu data='%.4s'\r\n", pos.LowPart, (DWORD)hr, cb, (LPSTR)buf);
        check("CLI IStream sees uncommitted data", hr == 0 && cb == 4);
    }
    if (lb) {
        _fmemset(buf, 0, sizeof(buf));
        hr = lb->lpVtbl->ReadAt(lb, u0, buf, 8, &cb);
        log_fmt("  CLI ILockBytes ReadAt hr=%08lX cb=%lu data='%.8s'\r\n", (DWORD)hr, cb, (LPSTR)buf);
        check("CLI ILockBytes reads LB_DATA!", hr == 0 && cb == 8 && _fmemcmp(buf, "LB_DATA!", 8) == 0);
    }

    /* Wait 6s so server exits, then test post-exit behavior! */
    t0 = GetTickCount();
    while ((GetTickCount() - t0) < 6000UL) {
        if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessage(&msg); }
        else Yield();
    }
    log_s("=== [CLI] AFTER SERVER EXITED ===\r\n");
    if (stm) {
        _fmemset(buf, 0, sizeof(buf));
        hr = stm->lpVtbl->Read(stm, buf, 2, &cb);
        log_fmt("  Post-exit IStream::Read hr=%08lX cb=%lu data='%.2s'\r\n", (DWORD)hr, cb, (LPSTR)buf);
        stm->lpVtbl->Release(stm);
    }
    if (stg) {
        LPSTREAM s2 = NULL;
        hr = stg->lpVtbl->OpenStream(stg, "S", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &s2);
        log_fmt("  Post-exit IStorage::OpenStream hr=%08lX\r\n", (DWORD)hr);
        if (s2) s2->lpVtbl->Release(s2);
        stg->lpVtbl->Release(stg);
    }
    if (lb) {
        _fmemset(buf, 0, sizeof(buf));
        hr = lb->lpVtbl->ReadAt(lb, u0, buf, 8, &cb);
        log_fmt("  Post-exit ILockBytes::ReadAt hr=%08lX cb=%lu\r\n", (DWORD)hr, cb);
        lb->lpVtbl->Release(lb);
    }

    OleUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
