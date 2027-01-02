/* p1_mem_cli.c - Part 1 test (Client task): unmarshals C:\P1_MSTM.BIN and
   C:\P1_MLB.BIN written by p1_mem.exe and verifies cross-task data access.
   Build: wcl -q -ml -zw -bt=windows -l=windows p1_mem_cli.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P1_MEM.LOG", OF_READWRITE);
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

static const GUID II_LockBytes = {0x000AL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_Stream    = {0x000CL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

static LPSTREAM load_wire(LPCSTR path)
{
    static BYTE raw[64];
    HFILE hf = _lopen(path, OF_READ);
    UINT n;
    LPSTREAM pwire = NULL;
    ULONG cb = 0;
    LARGE_INTEGER z = {0, 0};
    if (hf == HFILE_ERROR) return NULL;
    n = _lread(hf, raw, sizeof(raw));
    _lclose(hf);
    CreateStreamOnHGlobal(NULL, TRUE, &pwire);
    pwire->lpVtbl->Write(pwire, raw, n, &cb);
    pwire->lpVtbl->Seek(pwire, z, STREAM_SEEK_SET, NULL);
    return pwire;
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    LPSTREAM pwire = NULL, pstm = NULL;
    LPLOCKBYTES plb = NULL;
    HRESULT hr;
    ULONG cb = 0;
    ULARGE_INTEGER u0 = {0, 0};
    static char buf[32];
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    OleInitialize(NULL);
    log_s("  --- [CLI] Unmarshalling in second task ---\r\n");

    pwire = load_wire("C:\\P1_MSTM.BIN");
    if (pwire) {
        hr = CoUnmarshalInterface(pwire, &II_Stream, (LPVOID FAR*)&pstm);
        log_fmt("  [CLI] Unmarshal IStream hr=%08lX\r\n", (DWORD)hr);
        if (hr == 0 && pstm) {
            _fmemset(buf, 0, sizeof(buf));
            hr = pstm->lpVtbl->Read(pstm, buf, 8, &cb);
            log_fmt("  [CLI] IStream Read hr=%08lX cb=%lu data='%s'\r\n", (DWORD)hr, cb, buf);
            pstm->lpVtbl->Release(pstm);
        }
        pwire->lpVtbl->Release(pwire);
    }

    pwire = load_wire("C:\\P1_MLB.BIN");
    if (pwire) {
        hr = CoUnmarshalInterface(pwire, &II_LockBytes, (LPVOID FAR*)&plb);
        log_fmt("  [CLI] Unmarshal ILockBytes hr=%08lX\r\n", (DWORD)hr);
        if (hr == 0 && plb) {
            _fmemset(buf, 0, sizeof(buf));
            hr = plb->lpVtbl->ReadAt(plb, u0, buf, 10, &cb);
            log_fmt("  [CLI] ILockBytes ReadAt hr=%08lX cb=%lu data='%s'\r\n", (DWORD)hr, cb, buf);
            plb->lpVtbl->Release(plb);
        }
        pwire->lpVtbl->Release(pwire);
    }

    _lclose(_lcreat("C:\\P1_CLI.OK", 0));
    OleUninitialize();
    return 0;
}