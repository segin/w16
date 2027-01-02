/* p2_bc_rot.c - Part 2 test: IBindCtx (all methods, BIND_OPTS, bound object
   LIFO order, object params) and IRunningObjectTable (Register/Revoke/IsRunning/
   GetObject/NoteChangeTime/GetTimeOfLastChange/EnumRunning) with second task p2_rot_b.exe.
   Build: wcl -q -ml -zw -bt=windows -l=windows p2_bc_rot.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P2_BCROT.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\P2_BCROT.LOG", 0);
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

/* Simple IUnknown tracking AddRef/Release order */
typedef struct {
    IUnknownVtbl FAR* lpVtbl;
    DWORD refs;
    int id;
} TUnk;

static int g_relOrder[8];
static int g_relCount = 0;
static const GUID II_Unk = {0x0000L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

static HRESULT STDMETHODCALLTYPE __loadds tu_qi(IUnknown FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r, &II_Unk, 16) == 0) { *pp = p; ((TUnk FAR*)p)->refs++; return NOERROR; }
    *pp = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG STDMETHODCALLTYPE __loadds tu_ar(IUnknown FAR* p) { return ++((TUnk FAR*)p)->refs; }
static ULONG STDMETHODCALLTYPE __loadds tu_rl(IUnknown FAR* p)
{
    TUnk FAR* t = (TUnk FAR*)p;
    if (g_relCount < 8) g_relOrder[g_relCount++] = t->id;
    return --t->refs;
}
static IUnknownVtbl g_tuv = { tu_qi, tu_ar, tu_rl };
static TUnk g_u1 = { &g_tuv, 1, 1 };
static TUnk g_u2 = { &g_tuv, 1, 2 };
static TUnk g_u3 = { &g_tuv, 1, 3 };

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    HRESULT hr;
    LPBC pbc = NULL, pbcRes = NULL;
    LPRUNNINGOBJECTTABLE prot = NULL;
    LPUNKNOWN punk = NULL;
    LPENUMSTRING pestr = NULL;
    LPENUMMONIKER pemk = NULL, pemk2 = NULL;
    LPMONIKER pmk1 = NULL, pmk2 = NULL, pmkCrash = NULL, mks[4];
    BIND_OPTS bo;
    BYTE boBuf[24];
    DWORD reg1 = 0, reg1dup = 0, reg2 = 0, reg3 = 0, fetched = 0;
    FILETIME ft1, ft2, ftOut;
    UINT we;
    DWORD t0;
    MSG msg;
    HFILE hf;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    _lclose(_lcreat("C:\\P2_BCROT.LOG", 0));
    OleInitialize(NULL);

    log_s("=== 1. IBindCtx ===\r\n");
    hr = CreateBindCtx(0, &pbc);
    check("CreateBindCtx(0) -> S_OK", hr == 0 && pbc != NULL);

    /* reserved != 0 is accepted and readable via GetObjectParam("OLE2 reserved") */
    hr = CreateBindCtx(1, &pbcRes);
    log_fmt("  CreateBindCtx(1) hr=%08lX\r\n", (DWORD)hr);
    check("CreateBindCtx(1) succeeds", hr == 0 && pbcRes != NULL);
    if (pbcRes) {
        punk = NULL;
        hr = pbcRes->lpVtbl->GetObjectParam(pbcRes, "OLE2 reserved", &punk);
        log_fmt("  GetObjectParam('OLE2 reserved') hr=%08lX val=%08lX\r\n", (DWORD)hr, (DWORD)punk);
        check("GetObjectParam('OLE2 reserved') -> hr=1", (DWORD)hr == 1UL && punk == NULL);
        pbcRes->lpVtbl->Release(pbcRes);
    }

    /* BIND_OPTS defaults & size checks */
    _fmemset(&bo, 0xCC, sizeof(bo));
    bo.cbStruct = sizeof(BIND_OPTS);
    hr = pbc->lpVtbl->GetBindOptions(pbc, &bo);
    log_fmt("  Default BIND_OPTS: cb=%lu flags=%lu mode=%lu deadline=%lu\r\n",
            bo.cbStruct, bo.grfFlags, bo.grfMode, bo.dwTickCountDeadline);
    check("Default BIND_OPTS (16,0,2,0)", hr == 0 && bo.cbStruct == 16 && bo.grfFlags == 0 && bo.grfMode == STGM_READWRITE && bo.dwTickCountDeadline == 0);

    /* Shorter cbStruct (8) in GetBindOptions -> S_OK; longer (20) -> E_INVALIDARG */
    _fmemset(boBuf, 0xAA, sizeof(boBuf));
    *(DWORD FAR*)boBuf = 8;
    hr = pbc->lpVtbl->GetBindOptions(pbc, (BIND_OPTS FAR*)boBuf);
    log_fmt("  GetBindOptions(cb=8) hr=%08lX outCb=%lu\r\n", (DWORD)hr, *(DWORD FAR*)boBuf);
    check("GetBindOptions(cb=8) -> S_OK, outCb=16", hr == 0 && *(DWORD FAR*)boBuf == 16);

    *(DWORD FAR*)boBuf = 20;
    hr = pbc->lpVtbl->GetBindOptions(pbc, (BIND_OPTS FAR*)boBuf);
    log_fmt("  GetBindOptions(cb=20) hr=%08lX\r\n", (DWORD)hr);
    check("GetBindOptions(cb=20) -> E_INVALIDARG", (DWORD)hr == 0x80000003UL);

    /* SetBindOptions: exact 16 required */
    *(DWORD FAR*)boBuf = 8;
    hr = pbc->lpVtbl->SetBindOptions(pbc, (BIND_OPTS FAR*)boBuf);
    check("SetBindOptions(cb=8) -> E_INVALIDARG", (DWORD)hr == 0x80000003UL);
    *(DWORD FAR*)boBuf = 20;
    hr = pbc->lpVtbl->SetBindOptions(pbc, (BIND_OPTS FAR*)boBuf);
    check("SetBindOptions(cb=20) -> E_INVALIDARG", (DWORD)hr == 0x80000003UL);

    bo.cbStruct = 16; bo.grfFlags = BIND_MAYBOTHERUSER; bo.grfMode = STGM_READ; bo.dwTickCountDeadline = 1234;
    hr = pbc->lpVtbl->SetBindOptions(pbc, &bo);
    check("SetBindOptions(cb=16) -> S_OK", hr == 0);
    bo.grfFlags = 0; bo.grfMode = 0; bo.dwTickCountDeadline = 0;
    pbc->lpVtbl->GetBindOptions(pbc, &bo);
    check("GetBindOptions round-trip", bo.grfFlags == BIND_MAYBOTHERUSER && bo.grfMode == STGM_READ && bo.dwTickCountDeadline == 1234);

    /* Bound objects: NULL ok, duplicates ok, LIFO release order, Revoke first match */
    hr = pbc->lpVtbl->RegisterObjectBound(pbc, NULL);
    check("RegisterObjectBound(NULL) -> S_OK", hr == 0);
    g_u1.refs = 1; g_u2.refs = 1; g_relCount = 0;
    pbc->lpVtbl->RegisterObjectBound(pbc, (LPUNKNOWN)&g_u1);
    pbc->lpVtbl->RegisterObjectBound(pbc, (LPUNKNOWN)&g_u2);
    pbc->lpVtbl->RegisterObjectBound(pbc, (LPUNKNOWN)&g_u1); /* duplicate */
    check("Duplicate RegisterObjectBound AddRefs twice", g_u1.refs == 3 && g_u2.refs == 2);
    hr = pbc->lpVtbl->RevokeObjectBound(pbc, (LPUNKNOWN)&g_u1);
    check("RevokeObjectBound removes 1 copy of u1", hr == 0 && g_u1.refs == 2);
    hr = pbc->lpVtbl->RevokeObjectBound(pbc, (LPUNKNOWN)&g_u3);
    log_fmt("  RevokeObjectBound(not bound) hr=%08lX\r\n", (DWORD)hr);
    check("RevokeObjectBound(missing) -> MK_E_NOTBOUND", (DWORD)hr == 0x800401E9UL);
    g_relCount = 0;
    hr = pbc->lpVtbl->ReleaseBoundObjects(pbc);
    log_fmt("  ReleaseBoundObjects order: %d, %d (count=%d)\r\n", g_relOrder[0], g_relOrder[1], g_relCount);
    check("ReleaseBoundObjects releases LIFO (2 then 1)", hr == 0 && g_relCount == 2 && g_relOrder[0] == 2 && g_relOrder[1] == 1);

    /* Object parameters by name: case-sensitive, duplicate replaces, EnumObjectParam -> E_NOTIMPL */
    g_u1.refs = 1; g_u2.refs = 1; g_u3.refs = 1;
    hr = pbc->lpVtbl->RegisterObjectParam(pbc, "MyKey", (LPUNKNOWN)&g_u1);
    check("RegisterObjectParam('MyKey') -> S_OK", hr == 0 && g_u1.refs == 2);
    hr = pbc->lpVtbl->RegisterObjectParam(pbc, "mykey", (LPUNKNOWN)&g_u2);
    check("RegisterObjectParam('mykey') distinct", hr == 0 && g_u2.refs == 2);
    hr = pbc->lpVtbl->RegisterObjectParam(pbc, "MyKey", (LPUNKNOWN)&g_u3);
    check("Duplicate 'MyKey' replaces & releases old", hr == 0 && g_u1.refs == 1 && g_u3.refs == 2);
    punk = NULL;
    hr = pbc->lpVtbl->GetObjectParam(pbc, "MyKey", &punk);
    check("GetObjectParam('MyKey') returns u3", hr == 0 && punk == (LPUNKNOWN)&g_u3);
    if (punk) punk->lpVtbl->Release(punk);
    hr = pbc->lpVtbl->RevokeObjectParam(pbc, "MyKey");
    check("RevokeObjectParam('MyKey') -> S_OK", hr == 0 && g_u3.refs == 1);
    hr = pbc->lpVtbl->RevokeObjectParam(pbc, "NoSuch");
    log_fmt("  RevokeObjectParam(missing) hr=%08lX\r\n", (DWORD)hr);
    check("RevokeObjectParam(missing) -> E_FAIL", (DWORD)hr == 0x80000008UL);
    pestr = (LPENUMSTRING)1;
    hr = pbc->lpVtbl->EnumObjectParam(pbc, &pestr);
    log_fmt("  EnumObjectParam hr=%08lX ptr=%08lX\r\n", (DWORD)hr, (DWORD)pestr);
    check("EnumObjectParam -> E_NOTIMPL & NULL", (DWORD)hr == 0x80000001UL && pestr == NULL);

    log_s("=== 2. IRunningObjectTable & Cross-Task (p2_rot_b.exe) ===\r\n");
    hr = pbc->lpVtbl->GetRunningObjectTable(pbc, &prot);
    check("IBindCtx::GetRunningObjectTable -> S_OK", hr == 0 && prot != NULL);

    CreateFileMoniker("C:\\P2_ROT1.TST", &pmk1);
    CreateFileMoniker("C:\\P2_ROT2.TST", &pmk2);
    g_u1.refs = 1; g_u2.refs = 1;
    hr = prot->lpVtbl->Register(prot, 0, (LPUNKNOWN)&g_u1, pmk1, &reg1);
    log_fmt("  ROT::Register(weak) hr=%08lX cookie=(VAR)%08lX\r\n", (DWORD)hr, reg1);
    check("ROT::Register(0, pmk1) -> S_OK", hr == 0 && reg1 != 0);

    hr = prot->lpVtbl->Register(prot, 0, (LPUNKNOWN)&g_u1, pmk1, &reg1dup);
    log_fmt("  ROT::Register(dup) hr=%08lX cookie=(VAR)%08lX\r\n", (DWORD)hr, reg1dup);
    check("ROT::Register(dup) -> MK_S_MONIKERALREADYREG", (DWORD)hr == 0x000401E7UL && reg1dup != 0);

    hr = prot->lpVtbl->Register(prot, ROTFLAGS_REGISTRATIONKEEPSALIVE, (LPUNKNOWN)&g_u2, pmk2, &reg2);
    check("ROT::Register(KEEPSALIVE, pmk2) -> S_OK", hr == 0 && reg2 != 0);

    /* Invalid flags */
    hr = prot->lpVtbl->Register(prot, 2, (LPUNKNOWN)&g_u2, pmk2, &reg3);
    log_fmt("  ROT::Register(flags=2) hr=%08lX\r\n", (DWORD)hr);
    check("ROT::Register(flags=2) -> E_INVALIDARG", (DWORD)hr == 0x80000003UL);

    /* NoteChangeTime & GetTimeOfLastChange (on reg2, which is unique in bucket) */
    ft1.dwLowDateTime = 1000; ft1.dwHighDateTime = 1;
    ft2.dwLowDateTime = 2000; ft2.dwHighDateTime = 1;
    hr = prot->lpVtbl->NoteChangeTime(prot, reg2, &ft1);
    check("ROT::NoteChangeTime -> S_OK", hr == 0);
    ftOut.dwLowDateTime = 0; ftOut.dwHighDateTime = 0;
    hr = prot->lpVtbl->GetTimeOfLastChange(prot, pmk2, &ftOut);
    check("ROT::GetTimeOfLastChange matches ft1", hr == 0 && ftOut.dwLowDateTime == 1000 && ftOut.dwHighDateTime == 1);
    prot->lpVtbl->NoteChangeTime(prot, reg2, &ft2);
    prot->lpVtbl->GetTimeOfLastChange(prot, pmk2, &ftOut);
    check("ROT::NoteChangeTime updates time (ft2 > ft1)", ftOut.dwLowDateTime == 2000);

    /* EnumRunning: Next(0), Next(1), Next(4), Skip, Reset, Clone */
    hr = prot->lpVtbl->EnumRunning(prot, &pemk);
    check("ROT::EnumRunning -> S_OK", hr == 0 && pemk != NULL);
    if (pemk) {
        fetched = 99;
        hr = pemk->lpVtbl->Next(pemk, 0, mks, &fetched);
        log_fmt("  EnumRunning::Next(0) hr=%08lX fetched=%lu\r\n", (DWORD)hr, fetched);
        check("EnumRunning::Next(0) -> S_OK fetched=0", hr == 0 && fetched == 0);
        hr = pemk->lpVtbl->Next(pemk, 1, mks, &fetched);
        check("EnumRunning::Next(1) -> S_OK fetched=1", hr == 0 && fetched == 1);
        if (fetched == 1 && mks[0]) mks[0]->lpVtbl->Release(mks[0]);
        hr = pemk->lpVtbl->Clone(pemk, &pemk2);
        check("EnumRunning::Clone -> S_OK", hr == 0 && pemk2 != NULL);
        hr = pemk->lpVtbl->Next(pemk, 4, mks, &fetched);
        log_fmt("  EnumRunning::Next(4) hr=%08lX fetched=%lu\r\n", (DWORD)hr, fetched);
        check("EnumRunning::Next(4) -> S_FALSE (1) fetched=2", (DWORD)hr == 1UL && fetched == 2);
        { DWORD k; for (k = 0; k < fetched; k++) if (mks[k]) mks[k]->lpVtbl->Release(mks[k]); }
        hr = pemk->lpVtbl->Reset(pemk);
        check("EnumRunning::Reset -> S_OK", hr == 0);
        hr = pemk->lpVtbl->Skip(pemk, 1);
        check("EnumRunning::Skip(1) -> S_OK", hr == 0);
        hr = pemk->lpVtbl->Skip(pemk, 10);
        check("EnumRunning::Skip(10) -> S_FALSE", (DWORD)hr == 1UL);
        if (pemk2) pemk2->lpVtbl->Release(pemk2);
        pemk->lpVtbl->Release(pemk);
    }

    /* Launch Process B (p2_rot_b.exe) while A holds registrations */
    we = WinExec("C:\\P2_ROT_B.EXE", SW_SHOWMINNOACTIVE);
    log_fmt("  WinExec(P2_ROT_B.EXE) -> (VAR)%u\r\n", we);
    t0 = GetTickCount();
    while (GetTickCount() - t0 < 8000UL) {
        if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessage(&msg); }
        hf = _lopen("C:\\P2_ROTB.OK", OF_READ);
        if (hf != HFILE_ERROR) { _lclose(hf); break; }
    }
    /* Let Process B finish exiting without Revoke */
    t0 = GetTickCount();
    while (GetTickCount() - t0 < 800UL) {
        if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessage(&msg); }
    }

    /* Check Process B's unrevoked entry after Process B exited */
    CreateFileMoniker("C:\\P2_CRASH.TST", &pmkCrash);
    hr = prot->lpVtbl->IsRunning(prot, pmkCrash);
    log_fmt("  After B exit without Revoke: IsRunning(P2_CRASH)=%08lX\r\n", (DWORD)hr);
    log_fmt("  Objects after B: refs %ld %ld %ld\r\n", g_u1.refs, g_u2.refs, g_u3.refs);
    check("Stale entry still reported running by ROT", hr == 0);
    punk = NULL;
    hr = prot->lpVtbl->GetObject(prot, pmkCrash, &punk);
    log_fmt("  After B exit without Revoke: GetObject(P2_CRASH)=%08lX\r\n", (DWORD)hr);
    if (punk) punk->lpVtbl->Release(punk);
    pmkCrash->lpVtbl->Release(pmkCrash);

    /* Revoke & check cookie reuse */
    prot->lpVtbl->Revoke(prot, reg1dup);
    prot->lpVtbl->Revoke(prot, reg1);
    prot->lpVtbl->Revoke(prot, reg2);
    hr = prot->lpVtbl->IsRunning(prot, pmk1);
    check("After Revoke all, IsRunning -> S_FALSE (1)", (DWORD)hr == 1UL);

    pmk1->lpVtbl->Release(pmk1);
    pmk2->lpVtbl->Release(pmk2);
    prot->lpVtbl->Release(prot);
    pbc->lpVtbl->Release(pbc);
    CoDisconnectObject((LPUNKNOWN)&g_u1, 0);
    CoDisconnectObject((LPUNKNOWN)&g_u2, 0);
    OleUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
