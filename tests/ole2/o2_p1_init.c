/* p1_init.c - Part 1 test: OleBuildVersion, OleInitialize/OleUninitialize
   nesting, OleGetMalloc, DllGetClassObject for all 8 explicit CLSIDs + fallback,
   registered messages/clipboard formats, wIsValidHandle16, MakeDebugStream.
   Build: wcl -q -ml -zw -bt=windows -l=windows p1_init.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>

typedef HRESULT (FAR PASCAL *PFN_DGCO)(REFCLSID, REFIID, LPVOID FAR*);
typedef HRESULT (FAR PASCAL *PFN_OGM)(DWORD, LPMALLOC FAR*);
typedef BOOL    (FAR PASCAL *PFN_ISVH)(HANDLE, WORD);
typedef LPVOID  (FAR PASCAL *PFN_MKDS)(short, DWORD);

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P1_INIT.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\P1_INIT.LOG", 0);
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

#define STDCLSID(nm, v) static const GUID nm = {v, 0, 0, {0xC0,0,0,0,0,0,0,0x46}}
STDCLSID(CL_StdOleLink,  0x0300L);
STDCLSID(CL_MemStm,      0x0301L);
STDCLSID(CL_MemBytes,    0x0302L);
STDCLSID(CL_FileMk,      0x0303L);
STDCLSID(CL_ItemMk,      0x0304L);
STDCLSID(CL_AntiMk,      0x0305L);
STDCLSID(CL_PackMk,      0x0308L);
STDCLSID(CL_CompMk,      0x0309L);
static const GUID CL_Unknown = {0x12345678L, 0x1111, 0x2222, {0x33,0x44,0x55,0x66,0x77,0x88,0x99,0xAA}};

static const GUID II_Unknown      = {0x0000L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_ClassFactory = {0x0001L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_Marshal      = {0x0003L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_Moniker      = {0x000FL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_OleObject    = {0x0112L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    DWORD vOle, vCo;
    HRESULT hr, hr2;
    LPMALLOC pmTask = NULL, pmShr = NULL;
    HINSTANCE hOle2;
    PFN_DGCO pDGCO;
    PFN_OGM  pOGM;
    PFN_ISVH pIsVH;
    PFN_MKDS pMkDS;
    LPCLASSFACTORY pcf = NULL;
    LPUNKNOWN punk = NULL;
    UINT m1, m2, cf1, cf2;
    static const GUID FAR* clList[9];
    static LPCSTR clNames[9];
    int i;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    _lclose(_lcreat("C:\\P1_INIT.LOG", 0));

    log_s("=== 1. OleBuildVersion & OleInitialize / OleUninitialize ===\r\n");
    vOle = OleBuildVersion();
    vCo  = CoBuildVersion();
    log_fmt("  OleBuildVersion=%08lX CoBuildVersion=%08lX\r\n", vOle, vCo);
    check("OleBuildVersion == CoBuildVersion", vOle == vCo);
    check("OleBuildVersion HIWORD == 23", HIWORD(vOle) == 23);

    /* Uninitialize before Initialize should be a harmless no-op */
    OleUninitialize();
    check("OleUninitialize before init is safe", 1);

    hr = OleInitialize(NULL);
    log_fmt("  OleInitialize #1 -> %08lX\r\n", (DWORD)hr);
    check("OleInitialize #1 returns S_OK (0)", hr == 0);

    hr2 = OleInitialize(NULL);
    log_fmt("  OleInitialize #2 (nested) -> %08lX\r\n", (DWORD)hr2);
    check("OleInitialize #2 returns S_FALSE (1)", (DWORD)hr2 == 1UL);

    log_s("=== 2. OleGetMalloc ===\r\n");
    hOle2 = GetModuleHandle("OLE2");
    pOGM  = (PFN_OGM)GetProcAddress(hOle2, MAKEINTRESOURCE(31));
    pDGCO = (PFN_DGCO)GetProcAddress(hOle2, MAKEINTRESOURCE(4));
    pIsVH = (PFN_ISVH)GetProcAddress(hOle2, MAKEINTRESOURCE(72));
    pMkDS = (PFN_MKDS)GetProcAddress(hOle2, MAKEINTRESOURCE(100));
    hr = pOGM(MEMCTX_TASK, &pmTask);
    log_fmt("  OleGetMalloc(TASK) hr=%08lX ptr=(VAR)%08lX\r\n", (DWORD)hr, (DWORD)pmTask);
    check("OleGetMalloc(TASK) succeeds", hr == 0 && pmTask != NULL);
    if (pmTask) pmTask->lpVtbl->Release(pmTask);

    hr = pOGM(MEMCTX_SHARED, &pmShr);
    log_fmt("  OleGetMalloc(SHARED) hr=%08lX ptr=(VAR)%08lX\r\n", (DWORD)hr, (DWORD)pmShr);
    check("OleGetMalloc(SHARED) succeeds", hr == 0 && pmShr != NULL);
    if (pmShr) pmShr->lpVtbl->Release(pmShr);

    log_s("=== 3. DllGetClassObject ===\r\n");
    check("GetProcAddress(OLE2, 4/31/72/100) non-NULL", pDGCO && pOGM && pIsVH && pMkDS);

    /* Error checks on DllGetClassObject */
    hr = pDGCO(&CL_MemStm, &II_Marshal, (LPVOID FAR*)&pcf);
    log_fmt("  DGCO(MemStm, IID_IMarshal) -> %08lX pcf=%08lX\r\n", (DWORD)hr, (DWORD)pcf);
    check("DGCO wrong IID -> E_NOINTERFACE (80000004)", (DWORD)hr == 0x80000004UL && pcf == NULL);

    hr = pDGCO(&CL_MemStm, &II_ClassFactory, NULL);
    log_fmt("  DGCO(ppv=NULL) -> %08lX\r\n", (DWORD)hr);
    check("DGCO ppv=NULL -> E_INVALIDARG (80070057)", (DWORD)hr == 0x80070057UL || (DWORD)hr == 0x80000003UL);

    clList[0]=&CL_StdOleLink; clNames[0]="StdOleLink(0300)";
    clList[1]=&CL_MemStm;     clNames[1]="MemStm(0301)";
    clList[2]=&CL_MemBytes;   clNames[2]="MemBytes(0302)";
    clList[3]=&CL_FileMk;     clNames[3]="FileMk(0303)";
    clList[4]=&CL_ItemMk;     clNames[4]="ItemMk(0304)";
    clList[5]=&CL_AntiMk;     clNames[5]="AntiMk(0305)";
    clList[6]=&CL_PackMk;     clNames[6]="PackMk(0308)";
    clList[7]=&CL_CompMk;     clNames[7]="CompMk(0309)";
    clList[8]=&CL_Unknown;    clNames[8]="Unknown(fallback)";

    for (i = 0; i < 9; i++) {
        pcf = NULL;
        hr = pDGCO(clList[i], &II_ClassFactory, (LPVOID FAR*)&pcf);
        log_fmt("  DGCO %-20s -> %08lX\r\n", clNames[i], (DWORD)hr);
        check(clNames[i], hr == 0 && pcf != NULL);
        if (pcf) {
            hr2 = pcf->lpVtbl->LockServer(pcf, TRUE);
            if (i == 0) check("LockServer(TRUE) -> S_OK", hr2 == 0);
            if (i == 1) {
                hr2 = pcf->lpVtbl->CreateInstance(pcf, NULL, &II_Marshal, (LPVOID FAR*)&punk);
                log_fmt("    MemStm CreateInstance(IMarshal) -> %08lX\r\n", (DWORD)hr2);
                check("MemStm CreateInstance(IMarshal) -> S_OK", hr2 == 0 && punk != NULL);
                if (punk) { punk->lpVtbl->Release(punk); punk = NULL; }
            }
            if (i == 2) {
                hr2 = pcf->lpVtbl->CreateInstance(pcf, NULL, &II_Marshal, (LPVOID FAR*)&punk);
                log_fmt("    MemBytes CreateInstance(IMarshal) -> %08lX\r\n", (DWORD)hr2);
                check("MemBytes CreateInstance(IMarshal) -> S_OK", hr2 == 0 && punk != NULL);
                if (punk) { punk->lpVtbl->Release(punk); punk = NULL; }
            }
            if (i == 3) {
                hr2 = pcf->lpVtbl->CreateInstance(pcf, NULL, &II_Moniker, (LPVOID FAR*)&punk);
                log_fmt("    FileMk CreateInstance(IMoniker) -> %08lX\r\n", (DWORD)hr2);
                check("FileMk CreateInstance(IMoniker) -> S_OK", hr2 == 0 && punk != NULL);
                if (punk) { punk->lpVtbl->Release(punk); punk = NULL; }
            }
            if (i == 8) {
                hr2 = pcf->lpVtbl->CreateInstance(pcf, NULL, &II_OleObject, (LPVOID FAR*)&punk);
                log_fmt("    Unknown CreateInstance(IOleObject) -> %08lX\r\n", (DWORD)hr2);
                check("Unknown CLSID creates default handler", hr2 == 0 && punk != NULL);
                if (punk) { punk->lpVtbl->Release(punk); punk = NULL; }
            }
            pcf->lpVtbl->Release(pcf);
        }
    }

    log_s("=== 4. Registered Messages, Clipboard Formats, Misc Exports ===\r\n");
    m1 = RegisterWindowMessage("OM_POST_WM_COMMAND");
    m2 = RegisterWindowMessage("OLE_MESSAHE");
    cf1 = RegisterClipboardFormat("Embed Source");
    cf2 = RegisterClipboardFormat("Object Descriptor");
    log_fmt("  msgs=(VAR)%04X,%04X cfs=(VAR)%04X,%04X\r\n", m1, m2, cf1, cf2);
    check("Registered messages & clip formats nonzero", m1 != 0 && m2 != 0 && cf1 != 0 && cf2 != 0);

    check("wIsValidHandle16(0,0) == 1", pIsVH(0, 0) == 1);
    check("MakeDebugStream(0,0) == NULL", pMkDS(0, 0) == NULL);

    /* Unwind both OleInitialize calls */
    OleUninitialize();
    /* After 1st uninit, OleGetMalloc still works (CoInitialize still active) */
    pmTask = NULL;
    hr = pOGM(MEMCTX_TASK, &pmTask);
    check("After 1st uninit, task still initialized", hr == 0 && pmTask != NULL);
    if (pmTask) pmTask->lpVtbl->Release(pmTask);

    OleUninitialize();
    /* After final uninit, CoGetMalloc fails (CO_E_NOTINITIALIZED = 800401F0) */
    pmTask = NULL;
    hr = pOGM(MEMCTX_TASK, &pmTask);
    log_fmt("  OleGetMalloc after final uninit -> %08lX\r\n", (DWORD)hr);
    check("After final uninit -> CO_E_NOTINITIALIZED", (DWORD)hr == 0x800401F0UL);

    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
