/* p1_mem.c - Part 1 test (Server/Main): CreateStreamOnHGlobal, GetHGlobalFromStream,
   CreateILockBytesOnHGlobal, GetHGlobalFromILockBytes, CreateMemStm, CloneMemStm,
   ReleaseMemStm, CreateMemBytes, CMemStmUnmarshal, all IStream/ILockBytes/IMarshal
   methods, and cross-task unmarshal test with p1_mem_cli.exe.
   Build: wcl -q -ml -zw -bt=windows -l=windows p1_mem.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

typedef LPSTREAM    (FAR PASCAL *PFN_CREATEMEMSTM)(DWORD, LPHANDLE);
typedef LPSTREAM    (FAR PASCAL *PFN_CLONEMEMSTM)(HANDLE);
typedef void        (FAR PASCAL *PFN_RELEASEMEMSTM)(LPHANDLE, BOOL);
typedef LPLOCKBYTES (FAR PASCAL *PFN_CREATEMEMBYTES)(HANDLE);
typedef LPMARSHAL   (FAR PASCAL *PFN_MEMSTMUNMARSHAL)(void);

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P1_MEM.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\P1_MEM.LOG", 0);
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
    if (cond) { g_pass++; log_fmt("  CHECK %-46s PASS\r\n", name); }
    else      { g_fail++; log_fmt("  CHECK %-46s FAIL\r\n", name); }
}

static void dump_hex(LPCSTR label, LPBYTE p, DWORD len)
{
    DWORD i;
    log_fmt("  %s (%lu bytes, VAR handle bytes at end):\r\n    ", label, len);
    for (i = 0; i < len; i++) {
        log_fmt("%02X ", (UINT)p[i]);
        if ((i & 15) == 15 && i + 1 < len) log_s("\r\n    ");
    }
    log_s("\r\n");
}

static const GUID II_Marshal   = {0x0003L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_LockBytes = {0x000AL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_Stream    = {0x000CL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    HRESULT hr;
    LPSTREAM pstm = NULL, pclone = NULL, pmst = NULL, pwire = NULL;
    LPLOCKBYTES plb = NULL, pmlb = NULL;
    LPMARSHAL pmar = NULL;
    HGLOBAL hg = NULL, hg2 = NULL, hWire = NULL;
    HANDLE hMem = NULL;
    ULONG cb = 0;
    LARGE_INTEGER li;
    ULARGE_INTEGER uli, u0 = {0, 0}, u5 = {5, 0}, u10 = {10, 0};
    STATSTG st;
    CLSID clsid;
    DWORD szMax = 0;
    static char buf[32];
    HINSTANCE hOle2;
    PFN_CREATEMEMSTM pCrMemStm;
    PFN_CLONEMEMSTM pClMemStm;
    PFN_RELEASEMEMSTM pRelMemStm;
    PFN_CREATEMEMBYTES pCrMemBytes;
    PFN_MEMSTMUNMARSHAL pUnm;
    HFILE hf;
    LPBYTE pb;
    DWORD t0;
    MSG msg;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    _lclose(_lcreat("C:\\P1_MEM.LOG", 0));
    OleInitialize(NULL);

    log_s("=== 1. CreateStreamOnHGlobal & IStream Methods ===\r\n");
    hr = CreateStreamOnHGlobal(NULL, TRUE, &pstm);
    check("CreateStreamOnHGlobal(NULL, TRUE) -> S_OK", hr == 0 && pstm != NULL);

    hr = GetHGlobalFromStream(pstm, &hg);
    check("GetHGlobalFromStream -> S_OK & non-NULL", hr == 0 && hg != NULL);

    hr = pstm->lpVtbl->Write(pstm, "ABCDEFGHIJ", 10, &cb);
    check("IStream::Write 10B", hr == 0 && cb == 10);

    li.LowPart = 0; li.HighPart = 0;
    hr = pstm->lpVtbl->Seek(pstm, li, STREAM_SEEK_SET, &uli);
    check("IStream::Seek(0, SET) -> pos=0", hr == 0 && uli.LowPart == 0);

    _fmemset(buf, 0, sizeof(buf));
    hr = pstm->lpVtbl->Read(pstm, buf, 4, &cb);
    check("IStream::Read 4B == ABCD", hr == 0 && cb == 4 && _fmemcmp(buf, "ABCD", 4) == 0);

    /* Read across EOF */
    hr = pstm->lpVtbl->Read(pstm, buf, 20, &cb);
    log_fmt("  Read across EOF hr=%08lX cb=%lu\r\n", (DWORD)hr, cb);
    check("IStream::Read across EOF -> S_OK cb=6", hr == 0 && cb == 6 && _fmemcmp(buf, "EFGHIJ", 6) == 0);

    /* Seek beyond EOF */
    li.LowPart = 20; li.HighPart = 0;
    hr = pstm->lpVtbl->Seek(pstm, li, STREAM_SEEK_SET, &uli);
    check("IStream::Seek(20, SET) past EOF -> pos=20", hr == 0 && uli.LowPart == 20);

    /* Seek negative with CUR -> E_FAIL */
    li.LowPart = (DWORD)(-50L); li.HighPart = -1L;
    hr = pstm->lpVtbl->Seek(pstm, li, STREAM_SEEK_CUR, &uli);
    log_fmt("  Seek(-50, CUR) hr=%08lX\r\n", (DWORD)hr);
    check("IStream::Seek negative -> E_FAIL (80000008)", (DWORD)hr == 0x80000008UL);

    /* Invalid origin -> E_FAIL */
    li.LowPart = 0; li.HighPart = 0;
    hr = pstm->lpVtbl->Seek(pstm, li, 99, &uli);
    log_fmt("  Seek(origin=99) hr=%08lX\r\n", (DWORD)hr);
    check("IStream::Seek bad origin -> E_FAIL", (DWORD)hr == 0x80000008UL);

    /* SetSize up & down */
    uli.LowPart = 16; uli.HighPart = 0;
    hr = pstm->lpVtbl->SetSize(pstm, uli);
    check("IStream::SetSize(16) -> S_OK", hr == 0);
    uli.LowPart = 8; uli.HighPart = 0;
    hr = pstm->lpVtbl->SetSize(pstm, uli);
    check("IStream::SetSize(8) -> S_OK", hr == 0);

    /* Stat */
    _fmemset(&st, 0xCC, sizeof(st));
    hr = pstm->lpVtbl->Stat(pstm, &st, STATFLAG_NONAME);
    log_fmt("  IStream::Stat hr=%08lX type=%lu cb=%lu locks=%lu\r\n", (DWORD)hr, st.type, st.cbSize.LowPart, st.grfLocksSupported);
    check("IStream::Stat type=0 cb=8 locks=0", hr == 0 && st.type == 0 && st.cbSize.LowPart == 8 && st.grfLocksSupported == 0);

    /* CopyTo -> E_NOTIMPL */
    hr = pstm->lpVtbl->CopyTo(pstm, pstm, u5, NULL, NULL);
    log_fmt("  IStream::CopyTo hr=%08lX\r\n", (DWORD)hr);
    check("IStream::CopyTo -> E_NOTIMPL (80000001)", (DWORD)hr == 0x80000001UL);

    /* Commit, Revert, LockRegion, UnlockRegion */
    check("IStream::Commit -> S_OK", pstm->lpVtbl->Commit(pstm, 0) == 0);
    check("IStream::Revert -> S_OK", pstm->lpVtbl->Revert(pstm) == 0);
    hr = pstm->lpVtbl->LockRegion(pstm, u0, u5, LOCK_ONLYONCE);
    log_fmt("  IStream::LockRegion hr=%08lX\r\n", (DWORD)hr);
    check("IStream::LockRegion -> 80030001", (DWORD)hr == 0x80030001UL);
    hr = pstm->lpVtbl->UnlockRegion(pstm, u0, u5, LOCK_ONLYONCE);
    check("IStream::UnlockRegion -> 80030001", (DWORD)hr == 0x80030001UL);

    /* Clone: independent seek position, shared data */
    li.LowPart = 2; li.HighPart = 0;
    pstm->lpVtbl->Seek(pstm, li, STREAM_SEEK_SET, NULL);
    hr = pstm->lpVtbl->Clone(pstm, &pclone);
    check("IStream::Clone -> S_OK", hr == 0 && pclone != NULL);
    if (pclone) {
        hr = pclone->lpVtbl->Read(pclone, buf, 2, &cb);
        check("Clone inherits pos=2 (reads CD)", hr == 0 && cb == 2 && _fmemcmp(buf, "CD", 2) == 0);
        li.LowPart = 0; li.HighPart = 0;
        pstm->lpVtbl->Seek(pstm, li, STREAM_SEEK_CUR, &uli);
        check("Orig pos unchanged (still 2)", uli.LowPart == 2);
        pclone->lpVtbl->Release(pclone);
    }

    log_s("=== 2. CreateILockBytesOnHGlobal & ILockBytes Methods ===\r\n");
    hr = CreateILockBytesOnHGlobal(NULL, TRUE, &plb);
    check("CreateILockBytesOnHGlobal(NULL, TRUE)", hr == 0 && plb != NULL);
    hr = GetHGlobalFromILockBytes(plb, &hg2);
    check("GetHGlobalFromILockBytes -> S_OK", hr == 0 && hg2 != NULL);

    hr = plb->lpVtbl->WriteAt(plb, u0, "LOCKBYTES!", 10, &cb);
    check("ILockBytes::WriteAt 10B", hr == 0 && cb == 10);

    _fmemset(buf, 0, sizeof(buf));
    hr = plb->lpVtbl->ReadAt(plb, u5, buf, 20, &cb);
    check("ILockBytes::ReadAt(5, 20) -> 5B YTES!", hr == 0 && cb == 5 && _fmemcmp(buf, "YTES!", 5) == 0);

    /* ReadAt past EOF */
    uli.LowPart = 50; uli.HighPart = 0;
    hr = plb->lpVtbl->ReadAt(plb, uli, buf, 4, &cb);
    check("ILockBytes::ReadAt past EOF -> S_OK cb=0", hr == 0 && cb == 0);

    hr = plb->lpVtbl->SetSize(plb, u10);
    check("ILockBytes::SetSize(10) -> S_OK", hr == 0);
    check("ILockBytes::Flush -> S_OK", plb->lpVtbl->Flush(plb) == 0);
    hr = plb->lpVtbl->LockRegion(plb, u0, u5, LOCK_ONLYONCE);
    log_fmt("  ILockBytes::LockRegion hr=%08lX\r\n", (DWORD)hr);
    check("ILockBytes::LockRegion -> S_OK", hr == 0);
    check("ILockBytes::UnlockRegion -> S_OK", plb->lpVtbl->UnlockRegion(plb, u0, u5, LOCK_ONLYONCE) == 0);

    _fmemset(&st, 0xCC, sizeof(st));
    hr = plb->lpVtbl->Stat(plb, &st, STATFLAG_NONAME);
    log_fmt("  ILockBytes::Stat hr=%08lX type=%lu cb=%lu locks=%lu\r\n", (DWORD)hr, st.type, st.cbSize.LowPart, st.grfLocksSupported);
    check("ILockBytes::Stat type=0 cb=10 locks=0", hr == 0 && st.type == 0 && st.cbSize.LowPart == 10 && st.grfLocksSupported == 0);

    log_s("=== 3. Cross-Task Exports (CreateMemStm/Bytes, Clone, Release, Unmarshal) ===\r\n");
    hOle2 = GetModuleHandle("OLE2");
    pCrMemStm   = (PFN_CREATEMEMSTM)GetProcAddress(hOle2, MAKEINTRESOURCE(101));
    pClMemStm   = (PFN_CLONEMEMSTM)GetProcAddress(hOle2, MAKEINTRESOURCE(166));
    pRelMemStm  = (PFN_RELEASEMEMSTM)GetProcAddress(hOle2, MAKEINTRESOURCE(165));
    pCrMemBytes = (PFN_CREATEMEMBYTES)GetProcAddress(hOle2, MAKEINTRESOURCE(96));
    pUnm        = (PFN_MEMSTMUNMARSHAL)GetProcAddress(hOle2, MAKEINTRESOURCE(73));

    pmst = pCrMemStm(16, &hMem);
    check("CreateMemStm(16, &hMem) non-NULL", pmst != NULL && hMem != NULL);
    if (pmst) {
        LPSTREAM pmst2 = pClMemStm(hMem);
        check("CloneMemStm(hMem) non-NULL", pmst2 != NULL);
        if (pmst2) pmst2->lpVtbl->Release(pmst2);
        pmlb = pCrMemBytes(hMem);
        check("CreateMemBytes(hMem) non-NULL", pmlb != NULL);
        if (pmlb) pmlb->lpVtbl->Release(pmlb);
        pmst->lpVtbl->Release(pmst);
        pRelMemStm(&hMem, FALSE);
        check("ReleaseMemStm(&hMem, FALSE) zeroes hMem", hMem == NULL);
    }
    pmar = pUnm();
    check("CMemStmUnmarshal() non-NULL", pmar != NULL);
    if (pmar) { pmar->lpVtbl->Release(pmar); pmar = NULL; }

    log_s("=== 4. IMarshal & Cross-Task Unmarshal (p1_mem_cli.exe) ===\r\n");
    /* Marshal pstm */
    hr = pstm->lpVtbl->QueryInterface(pstm, &II_Marshal, (LPVOID FAR*)&pmar);
    check("IStream QI(IMarshal) -> S_OK", hr == 0 && pmar != NULL);
    if (pmar) {
        hr = pmar->lpVtbl->GetUnmarshalClass(pmar, &II_Stream, pstm, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL, &clsid);
        log_fmt("  IStream GetUnmarshalClass=%08lX Data1=%08lX\r\n", (DWORD)hr, clsid.Data1);
        check("IStream UnmarshalClass == 00000301", hr == 0 && clsid.Data1 == 0x0301UL);
        hr = pmar->lpVtbl->GetMarshalSizeMax(pmar, &II_Stream, pstm, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL, &szMax);
        log_fmt("  IStream GetMarshalSizeMax=%08lX sz=%lu\r\n", (DWORD)hr, szMax);
        check("IStream GetMarshalSizeMax == 2", hr == 0 && szMax == 2);
        pmar->lpVtbl->Release(pmar); pmar = NULL;
    }
    CreateStreamOnHGlobal(NULL, TRUE, &pwire);
    hr = CoMarshalInterface(pwire, &II_Stream, (LPUNKNOWN)pstm, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL);
    check("CoMarshalInterface(IStream) -> S_OK", hr == 0);
    pwire->lpVtbl->Stat(pwire, &st, STATFLAG_NONAME);
    GetHGlobalFromStream(pwire, &hWire);
    pb = (LPBYTE)GlobalLock(hWire);
    dump_hex("IStream WIRE", pb, st.cbSize.LowPart);
    hf = _lcreat("C:\\P1_MSTM.BIN", 0);
    if (hf != HFILE_ERROR) { _lwrite(hf, pb, (UINT)st.cbSize.LowPart); _lclose(hf); }
    GlobalUnlock(hWire);
    pwire->lpVtbl->Release(pwire); pwire = NULL;

    /* Marshal plb */
    hr = plb->lpVtbl->QueryInterface(plb, &II_Marshal, (LPVOID FAR*)&pmar);
    check("ILockBytes QI(IMarshal) -> S_OK", hr == 0 && pmar != NULL);
    if (pmar) {
        hr = pmar->lpVtbl->GetUnmarshalClass(pmar, &II_LockBytes, plb, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL, &clsid);
        log_fmt("  ILockBytes GetUnmarshalClass=%08lX Data1=%08lX\r\n", (DWORD)hr, clsid.Data1);
        check("ILockBytes UnmarshalClass == 00000302", hr == 0 && clsid.Data1 == 0x0302UL);
        hr = pmar->lpVtbl->GetMarshalSizeMax(pmar, &II_LockBytes, plb, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL, &szMax);
        log_fmt("  ILockBytes GetMarshalSizeMax=%08lX sz=%lu\r\n", (DWORD)hr, szMax);
        check("ILockBytes GetMarshalSizeMax == 2", hr == 0 && szMax == 2);
        pmar->lpVtbl->Release(pmar); pmar = NULL;
    }
    CreateStreamOnHGlobal(NULL, TRUE, &pwire);
    hr = CoMarshalInterface(pwire, &II_LockBytes, (LPUNKNOWN)plb, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL);
    check("CoMarshalInterface(ILockBytes) -> S_OK", hr == 0);
    pwire->lpVtbl->Stat(pwire, &st, STATFLAG_NONAME);
    GetHGlobalFromStream(pwire, &hWire);
    pb = (LPBYTE)GlobalLock(hWire);
    dump_hex("ILockBytes WIRE", pb, st.cbSize.LowPart);
    hf = _lcreat("C:\\P1_MLB.BIN", 0);
    if (hf != HFILE_ERROR) { _lwrite(hf, pb, (UINT)st.cbSize.LowPart); _lclose(hf); }
    GlobalUnlock(hWire);
    pwire->lpVtbl->Release(pwire); pwire = NULL;

    /* Launch p1_mcli.exe and wait for C:\P1_CLI.OK */
    {
        UINT we = WinExec("C:\\P1_MCLI.EXE", SW_SHOWMINNOACTIVE);
        log_fmt("  WinExec(P1_MCLI.EXE) -> %u\r\n", we);
    }
    t0 = GetTickCount();
    while (GetTickCount() - t0 < 8000UL) {
        if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessage(&msg); }
        hf = _lopen("C:\\P1_CLI.OK", OF_READ);
        if (hf != HFILE_ERROR) { _lclose(hf); break; }
    }

    pstm->lpVtbl->Release(pstm);
    plb->lpVtbl->Release(plb);
    OleUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}