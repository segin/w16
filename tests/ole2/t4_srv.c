#include <windows.h>
#include <compobj.h>
#include <string.h>

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\T4_SRV.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\T4_SRV.LOG", 0);
    if (hf == HFILE_ERROR) return;
    _llseek(hf, 0, 2);
    _lwrite(hf, s, lstrlen(s));
    _lclose(hf);
}

static const GUID MY_IID_IUnk = {0x00000000L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_ICF  = {0x00000001L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IMF  = {0x00000016L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID CLSID_T4SRV = {0xCAFEBABEL, 0x1234, 0x5678, {0x9A,0xBC,0xDE,0xF0,0x11,0x22,0x33,0x44}};

static int g_incoming_calls = 0;
static int g_lock_calls = 0;
static DWORD g_dwReg = 0;
static int g_done = 0;

/* Server IClassFactory */
typedef struct { IClassFactoryVtbl FAR *lpVtbl; ULONG cRef; } SrvCF;
static HRESULT FAR __cdecl __loadds CF_QI(IClassFactory FAR *T, REFIID r, LPVOID FAR *ppv) {
    if (IsEqualGUID(r, &MY_IID_IUnk) || IsEqualGUID(r, &MY_IID_ICF)) { *ppv = T; ((SrvCF FAR*)T)->cRef++; return S_OK; }
    *ppv = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG FAR __cdecl __loadds CF_AddRef(IClassFactory FAR *T) { return ++((SrvCF FAR*)T)->cRef; }
static ULONG FAR __cdecl __loadds CF_Release(IClassFactory FAR *T) { return --((SrvCF FAR*)T)->cRef; }
static HRESULT FAR __cdecl __loadds CF_CreateInstance(IClassFactory FAR *T, IUnknown FAR *pOut, REFIID r, LPVOID FAR *ppv) {
    (void)T; (void)pOut; (void)r; *ppv = NULL; return ResultFromScode(E_NOTIMPL);
}
static HRESULT FAR __cdecl __loadds CF_LockServer(IClassFactory FAR *T, BOOL fLock) {
    char line[80];
    (void)T;
    g_lock_calls++;
    wsprintf(line, "SRV LockServer(%d) call#%d\r\n", fLock, g_lock_calls);
    log_s(line);
    if (!fLock) g_done = 1;
    return S_OK;
}
static IClassFactoryVtbl g_CFVtbl = { CF_QI, CF_AddRef, CF_Release, CF_CreateInstance, CF_LockServer };
static SrvCF g_cf;

/* Server IMessageFilter: rejects 1st incoming call with SERVERCALL_RETRYLATER (2), accepts subsequent */
typedef struct { IMessageFilterVtbl FAR *lpVtbl; ULONG cRef; } SrvMF;
static HRESULT FAR __cdecl __loadds MF_QI(IMessageFilter FAR *T, REFIID r, LPVOID FAR *ppv) {
    if (IsEqualGUID(r, &MY_IID_IUnk) || IsEqualGUID(r, &MY_IID_IMF)) { *ppv = T; ((SrvMF FAR*)T)->cRef++; return S_OK; }
    *ppv = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG FAR __cdecl __loadds MF_AddRef(IMessageFilter FAR *T) { return ++((SrvMF FAR*)T)->cRef; }
static ULONG FAR __cdecl __loadds MF_Release(IMessageFilter FAR *T) { return --((SrvMF FAR*)T)->cRef; }
static DWORD FAR __cdecl __loadds MF_HandleIncoming(IMessageFilter FAR *T, DWORD dwCallType, HTASK htaskCaller, DWORD dwTick, DWORD dwRes) {
    char line[128];
    (void)T; (void)dwRes;
    g_incoming_calls++;
    wsprintf(line, "SRV HandleInComingCall #%d type=%lu caller=%04X tick=%lu -> %s\r\n",
        g_incoming_calls, dwCallType, (UINT)htaskCaller, dwTick,
        (g_incoming_calls == 1) ? "RETRYLATER" : "ISHANDLED");
    log_s(line);
    return (g_incoming_calls == 1) ? SERVERCALL_RETRYLATER : SERVERCALL_ISHANDLED;
}
static DWORD FAR __cdecl MF_RetryRejected(IMessageFilter FAR *T, HTASK h, DWORD t, DWORD r) { (void)T;(void)h;(void)t;(void)r; return 0xFFFFFFFFUL; }
static DWORD FAR __cdecl MF_MessagePending(IMessageFilter FAR *T, HTASK h, DWORD t, DWORD p) { (void)T;(void)h;(void)t;(void)p; return PENDINGMSG_WAITDEFPROCESS; }
static IMessageFilterVtbl g_MFVtbl = { MF_QI, MF_AddRef, MF_Release, MF_HandleIncoming, MF_RetryRejected, MF_MessagePending };
static SrvMF g_mf;

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    MSG msg;
    DWORD t0;
    HRESULT hr;
    char line[128];
    (void)hInst; (void)hPrev; (void)lpCmd; (void)nShow;

    { HFILE hf = _lcreat("C:\\T4_SRV.LOG", 0); if (hf != HFILE_ERROR) _lclose(hf); }
    CoInitialize(NULL);

    g_mf.lpVtbl = &g_MFVtbl; g_mf.cRef = 1;
    hr = CoRegisterMessageFilter((IMessageFilter FAR *)&g_mf, NULL);
    wsprintf(line, "SRV CoRegisterMessageFilter=%08lX\r\n", hr);
    log_s(line);

    g_cf.lpVtbl = &g_CFVtbl; g_cf.cRef = 1;
    hr = CoRegisterClassObject(&CLSID_T4SRV, (IUnknown FAR *)&g_cf, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &g_dwReg);
    wsprintf(line, "SRV CoRegisterClassObject=%08lX cookie=%08lX (VAR)\r\n", hr, g_dwReg);
    log_s(line);

    /* Launch client now that server is registered! */
    WinExec("T4_CLI.EXE", SW_SHOWNORMAL);

    t0 = GetTickCount();
    while ((DWORD)(GetTickCount() - t0) < 8000UL && !g_done) {
        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (g_lock_calls == 1 && g_dwReg != 0) {
            /* After first LockServer(TRUE), wait briefly then revoke so client observes disconnect! */
            DWORD tw = GetTickCount();
            while ((DWORD)(GetTickCount() - tw) < 600UL) {
                while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessage(&msg); }
                Yield();
            }
            hr = CoRevokeClassObject(g_dwReg);
            g_dwReg = 0;
            wsprintf(line, "SRV CoRevokeClassObject=%08lX\r\n", hr);
            log_s(line);
        }
        Yield();
    }

    if (g_dwReg) CoRevokeClassObject(g_dwReg);
    CoRegisterMessageFilter(NULL, NULL);
    CoUninitialize();
    log_s("T4_SRV DONE\r\n");
    return 0;
}
