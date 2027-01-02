/* s7_mar_srv.c - Cross-process marshalling server for STORAGE.DLL objects:
   marshals an IStorage, an IStream, and an ILockBytes via CoMarshalInterface,
   logs their IMarshal::GetUnmarshalClass, GetMarshalSizeMax, and exact wire bytes,
   and lets s7_mar_cli.exe unmarshal and test shared position / changes / server exit.
   Build: wcl -q -ml -zw -bt=windows -l=windows s7_mar_srv.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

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
static void dump_hex(LPCSTR lbl, const BYTE FAR* p, DWORD n)
{
    static char line[128];
    DWORD i; int pos = 0;
    log_fmt("  %s (%lu bytes):", lbl, n);
    for (i = 0; i < n; i++) {
        if ((i & 15) == 0) {
            if (pos > 0) { line[pos] = 0; log_s(line); pos = 0; }
            log_fmt("\r\n    %04lX:", i);
        }
        pos += wsprintf(line + pos, " %02X", (UINT)p[i]);
    }
    if (pos > 0) { line[pos] = 0; log_s(line); }
    log_s("\r\n");
}

static const GUID MY_IID_IMar = {0x00000003L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_ILB  = {0x0000000AL, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IStg = {0x0000000BL, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IStm = {0x0000000CL, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};

static void marshal_to_file(LPCSTR tag, LPCSTR binpath, const GUID FAR* riid, IUnknown FAR* punk)
{
    IMarshal FAR* pm = NULL;
    LPSTREAM pms = NULL;
    CLSID cid;
    DWORD szMax = 0;
    HRESULT hr;
    HGLOBAL hg = NULL;
    STATSTG st;
    BYTE FAR* pb;
    HFILE hf;

    _fmemset(&cid, 0, sizeof(cid));
    hr = punk->lpVtbl->QueryInterface(punk, &MY_IID_IMar, (LPVOID FAR*)&pm);
    log_fmt("[%s] QI(IMarshal)=%08lX\r\n", tag, (DWORD)hr);
    if (hr == 0 && pm) {
        hr = pm->lpVtbl->GetUnmarshalClass(pm, riid, punk, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL, &cid);
        log_fmt("  GetUnmarshalClass=%08lX CLSID={%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}\r\n",
                (DWORD)hr, cid.Data1, cid.Data2, cid.Data3,
                cid.Data4[0], cid.Data4[1], cid.Data4[2], cid.Data4[3],
                cid.Data4[4], cid.Data4[5], cid.Data4[6], cid.Data4[7]);
        hr = pm->lpVtbl->GetMarshalSizeMax(pm, riid, punk, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL, &szMax);
        log_fmt("  GetMarshalSizeMax=%08lX szMax=%lu (0x%lX)\r\n", (DWORD)hr, szMax, szMax);
        pm->lpVtbl->Release(pm);
    }

    CreateStreamOnHGlobal(NULL, TRUE, &pms);
    hr = CoMarshalInterface(pms, riid, punk, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL);
    log_fmt("  CoMarshalInterface=%08lX\r\n", (DWORD)hr);
    if (hr == 0) {
        pms->lpVtbl->Stat(pms, &st, STATFLAG_NONAME);
        GetHGlobalFromStream(pms, &hg);
        pb = (BYTE FAR*)GlobalLock(hg);
        if (pb) {
            dump_hex("WIRE (VAR handles/ptrs)", pb, st.cbSize.LowPart);
            hf = _lcreat(binpath, 0);
            if (hf != HFILE_ERROR) { _lwrite(hf, (LPCSTR)pb, (UINT)st.cbSize.LowPart); _lclose(hf); }
            GlobalUnlock(hg);
        }
    }
    pms->lpVtbl->Release(pms);
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    LPSTORAGE stg = NULL;
    LPSTREAM stm = NULL;
    LPLOCKBYTES lb = NULL;
    ULONG cb = 0;
    LARGE_INTEGER z = {0, 0};
    ULARGE_INTEGER u0 = {0, 0};
    DWORD t0;
    MSG msg;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    _lclose(_lcreat("C:\\S7_MAR.LOG", 0));
    OleInitialize(NULL);

    /* Create disk docfile (TX) with stream "S" containing "ABCDEFGH", seeked to pos 2 */
    StgCreateDocfile("C:\\S7_DOC.STG", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_TRANSACTED, 0, &stg);
    if (stg) {
        stg->lpVtbl->CreateStream(stg, "S", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
        if (stm) {
            stm->lpVtbl->Write(stm, "ABCDEFGH", 8, &cb);
            z.LowPart = 2; stm->lpVtbl->Seek(stm, z, STREAM_SEEK_SET, NULL);
        }
    }
    CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
    if (lb) lb->lpVtbl->WriteAt(lb, u0, "LB_DATA!", 8, &cb);

    if (stg) marshal_to_file("IStorage",   "C:\\S7_STG.BIN", &MY_IID_IStg, (IUnknown FAR*)stg);
    if (stm) marshal_to_file("IStream",    "C:\\S7_STM.BIN", &MY_IID_IStm, (IUnknown FAR*)stm);
    if (lb)  marshal_to_file("ILockBytes", "C:\\S7_LB.BIN",  &MY_IID_ILB,  (IUnknown FAR*)lb);

    /* Launch client while server is alive, wait 4s, then exit while client tests post-exit! */
    WinExec("C:\\S7_CLI.EXE", SW_SHOWNORMAL);
    t0 = GetTickCount();
    while ((GetTickCount() - t0) < 4000UL) {
        if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessage(&msg); }
        else Yield();
    }

    log_s("[SRV] Releasing & exiting...\r\n");
    if (stm) stm->lpVtbl->Release(stm);
    if (stg) stg->lpVtbl->Release(stg);
    if (lb)  lb->lpVtbl->Release(lb);
    OleUninitialize();
    return 0;
}
