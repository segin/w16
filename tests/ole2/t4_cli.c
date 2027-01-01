#include <windows.h>
#include <compobj.h>
#include <string.h>

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\T4_CLI.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\T4_CLI.LOG", 0);
    if (hf == HFILE_ERROR) return;
    _llseek(hf, 0, 2);
    _lwrite(hf, s, lstrlen(s));
    _lclose(hf);
}

static const GUID MY_IID_IUnk  = {0x00000000L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_ICF   = {0x00000001L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IMF   = {0x00000016L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_CLSID_NUL = {0, 0, 0, {0,0,0,0,0,0,0,0}};
static const GUID CLSID_T4SRV  = {0xCAFEBABEL, 0x1234, 0x5678, {0x9A,0xBC,0xDE,0xF0,0x11,0x22,0x33,0x44}};

static int g_retries = 0;

typedef struct { IMessageFilterVtbl FAR *lpVtbl; ULONG cRef; } CliMF;
static HRESULT FAR __cdecl __loadds CMF_QI(IMessageFilter FAR *T, REFIID r, LPVOID FAR *ppv) {
    if (IsEqualGUID(r, &MY_IID_IUnk) || IsEqualGUID(r, &MY_IID_IMF)) { *ppv = T; ((CliMF FAR*)T)->cRef++; return S_OK; }
    *ppv = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG FAR __cdecl __loadds CMF_AddRef(IMessageFilter FAR *T) { return ++((CliMF FAR*)T)->cRef; }
static ULONG FAR __cdecl __loadds CMF_Release(IMessageFilter FAR *T) { return --((CliMF FAR*)T)->cRef; }
static DWORD FAR __cdecl __loadds CMF_HandleIncoming(IMessageFilter FAR *T, DWORD c, HTASK h, DWORD t, DWORD r) { (void)T;(void)c;(void)h;(void)t;(void)r; return SERVERCALL_ISHANDLED; }
static DWORD FAR __cdecl __loadds CMF_RetryRejected(IMessageFilter FAR *T, HTASK hCallee, DWORD dwTick, DWORD dwRejectType) {
    char line[128];
    (void)T;
    g_retries++;
    wsprintf(line, "CLI RetryRejectedCall #%d callee=%04X tick=%lu reject=%lu -> 50ms\r\n",
        g_retries, (UINT)hCallee, dwTick, dwRejectType);
    log_s(line);
    return 50; /* < 100ms immediate retry */
}
static DWORD FAR __cdecl CMF_MessagePending(IMessageFilter FAR *T, HTASK h, DWORD t, DWORD p) { (void)T;(void)h;(void)t;(void)p; return PENDINGMSG_WAITDEFPROCESS; }
static IMessageFilterVtbl g_CMFVtbl = { CMF_QI, CMF_AddRef, CMF_Release, CMF_HandleIncoming, CMF_RetryRejected, CMF_MessagePending };
static CliMF g_cmf;

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    HRESULT hr;
    IClassFactory FAR *pCF = NULL;
    char line[160];
    DWORD t0;
    MSG msg;
    (void)hInst; (void)hPrev; (void)lpCmd; (void)nShow;

    { HFILE hf = _lcreat("C:\\T4_CLI.LOG", 0); if (hf != HFILE_ERROR) _lclose(hf); }
    CoInitialize(NULL);

    g_cmf.lpVtbl = &g_CMFVtbl; g_cmf.cRef = 1;
    CoRegisterMessageFilter((IMessageFilter FAR *)&g_cmf, NULL);

    /* Blind Prediction 3: CoGetClassObject(CLSID_NULL) -> 800401F2 */
    hr = CoGetClassObject(&MY_CLSID_NUL, CLSCTX_LOCAL_SERVER, NULL, &MY_IID_ICF, (LPVOID FAR *)&pCF);
    wsprintf(line, "CLI P3 CoGetClassObject(CLSID_NULL)=%08lX\r\n", hr);
    log_s(line);

    /* Blind Prediction 1: Cross-process CoGetClassObject + LockServer(TRUE) with IMessageFilter retry */
    pCF = NULL;
    hr = CoGetClassObject(&CLSID_T4SRV, CLSCTX_LOCAL_SERVER, NULL, &MY_IID_ICF, (LPVOID FAR *)&pCF);
    wsprintf(line, "CLI P1 CoGetClassObject(T4SRV)=%08lX pCF=%04X:%04X (VAR)\r\n", hr, (UINT)((DWORD)pCF >> 16), (UINT)(DWORD)pCF);
    log_s(line);

    if (pCF) {
        BOOL conn1 = CoIsHandlerConnected((IUnknown FAR *)pCF);
        wsprintf(line, "CLI P2 CoIsHandlerConnected(before revoke)=%d\r\n", conn1);
        log_s(line);

        hr = pCF->lpVtbl->LockServer(pCF, TRUE);
        wsprintf(line, "CLI P1 LockServer(TRUE)=%08lX retries=%d\r\n", hr, g_retries);
        log_s(line);

        /* Wait 1.2s for server to revoke class object (which disconnects stub manager!) */
        t0 = GetTickCount();
        while ((DWORD)(GetTickCount() - t0) < 1200UL) {
            while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessage(&msg); }
            Yield();
        }
        hr = pCF->lpVtbl->LockServer(pCF, FALSE);
        wsprintf(line, "CLI P2 LockServer(FALSE after revoke)=%08lX\r\n", hr);
        log_s(line);

        pCF->lpVtbl->Release(pCF);
    }

    CoRegisterMessageFilter(NULL, NULL);
    CoUninitialize();
    log_s("T4_CLI DONE\r\n");
    return 0;
}
