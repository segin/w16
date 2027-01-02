/* p2_bind.c - Part 2 client: tests BindToObject, BindToStorage, IsRunning,
   GetTimeOfLastChange, BindMoniker (for File, File!Item1, File!Item1!SubItem;
   closed, open+registered, open+unregistered; BINDSPEED deadlines 0/1000/5000;
   error codes) and MkParseDisplayName (paths, ROT, longest prefix, !, @ProgID,
   bad syntax, pchEaten). Talks to p2_srv.exe (logs in C:\P2_SRV.LOG).
   Build: wcl -q -ml -zw -bt=windows -l=windows p2_bind.c compobj.lib storage.lib ole2.lib shell.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <shellapi.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P2_BIND.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\P2_BIND.LOG", 0);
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

static const GUID II_Unk      = {0x0000L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_LockBytes= {0x000AL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_Storage  = {0x000BL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_Stream   = {0x000CL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_OleObj   = {0x0112L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_ItemC    = {0x011CL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    static const char key[] = "CLSID\\{16160002-1616-1616-8000-161616161616}";
    char sub[80];
    LPBC pbc = NULL;
    LPMONIKER mkReg = NULL, mkUnreg = NULL, mkItem = NULL, mkSub = NULL;
    LPMONIKER mkFI = NULL, mkFII = NULL, mkBadItem = NULL, mkFBad = NULL;
    LPMONIKER mkMiss = NULL, mkNoCls = NULL, mkParsed = NULL;
    LPUNKNOWN punk = NULL, pDoc = NULL;
    LPSTORAGE pstg = NULL;
    BIND_OPTS bo;
    FILETIME ft;
    ULONG eaten = 0;
    HRESULT hr;
    HFILE hf;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    SetMessageQueue(96);
    _lclose(_lcreat("C:\\P2_BIND.LOG", 0));
    _lclose(_lcreat("C:\\P2_SRV.LOG", 0));

    /* Register CLSID_P2SRV, ProgID w16.P2Srv, and extension .p2s */
#define REG(s, v) (wsprintf(sub, "%s%s", (LPSTR)key, (LPSTR)(s)), RegSetValue(HKEY_CLASSES_ROOT, sub, REG_SZ, v, lstrlen(v)))
    REG("", "w16 P2 Server");
    REG("\\LocalServer", "C:\\P2_SRV.EXE");
    REG("\\ProgID", "w16.P2Srv");
    RegSetValue(HKEY_CLASSES_ROOT, "w16.P2Srv", REG_SZ, "w16 P2 Server", 13);
    RegSetValue(HKEY_CLASSES_ROOT, "w16.P2Srv\\CLSID", REG_SZ, key + 6, 38);
    RegSetValue(HKEY_CLASSES_ROOT, ".p2s", REG_SZ, "w16.P2Srv", 9);

    /* Create test files */
    hf = _lcreat("C:\\P2_REG.P2S", 0);   _lwrite(hf, "REG", 3);   _lclose(hf);
    hf = _lcreat("C:\\P2_UNREG.P2S", 0); _lwrite(hf, "UNREG", 5); _lclose(hf);
    hf = _lcreat("C:\\P2_PLAIN.QZQ", 0); _lwrite(hf, "PLAIN", 5); _lclose(hf);

    OleInitialize(NULL);
    CreateBindCtx(0, &pbc);

    CreateFileMoniker("C:\\P2_REG.P2S", &mkReg);
    CreateFileMoniker("C:\\P2_UNREG.P2S", &mkUnreg);
    CreateItemMoniker("!", "Item1", &mkItem);
    CreateItemMoniker("!", "SubItem", &mkSub);
    CreateItemMoniker("!", "NoSuch", &mkBadItem);
    CreateGenericComposite(mkReg, mkItem, &mkFI);
    CreateGenericComposite(mkFI, mkSub, &mkFII);
    CreateGenericComposite(mkReg, mkBadItem, &mkFBad);
    CreateFileMoniker("C:\\P2_NOFILE.P2S", &mkMiss);
    CreateFileMoniker("C:\\P2_PLAIN.QZQ", &mkNoCls);

    log_s("=== 1. BindToObject Errors (missing file, no class) ===\r\n");
    hr = mkMiss->lpVtbl->BindToObject(mkMiss, pbc, NULL, &II_Unk, (LPVOID FAR*)&punk);
    log_fmt("  BindToObject(missing) -> %08lX\r\n", (DWORD)hr);
    check("BindToObject(missing) -> MK_E_CANTOPENFILE", (DWORD)hr == 0x800401EAUL);

    hr = mkNoCls->lpVtbl->BindToObject(mkNoCls, pbc, NULL, &II_Unk, (LPVOID FAR*)&punk);
    log_fmt("  BindToObject(no class) -> %08lX\r\n", (DWORD)hr);
    check("BindToObject(no class) -> MK_E_INVALIDEXT", (DWORD)hr == 0x800401E6UL);

    log_s("=== 2. BindToStorage (IStorage, ILockBytes, IStream, bad IID) ===\r\n");
    punk = (LPUNKNOWN)1;
    hr = mkReg->lpVtbl->BindToStorage(mkReg, pbc, NULL, &II_LockBytes, (LPVOID FAR*)&punk);
    log_fmt("  BindToStorage(ILockBytes) -> %08lX ptr=%08lX\r\n", (DWORD)hr, (DWORD)punk);
    check("BindToStorage(ILockBytes) -> E_FAIL", (DWORD)hr == 0x80000008UL);
    punk = (LPUNKNOWN)1;
    hr = mkReg->lpVtbl->BindToStorage(mkReg, pbc, NULL, &II_Stream, (LPVOID FAR*)&punk);
    log_fmt("  BindToStorage(IStream) -> %08lX ptr=%08lX\r\n", (DWORD)hr, (DWORD)punk);
    check("BindToStorage(IStream) -> S_OK & NULL", hr == 0 && punk == NULL);
    hr = mkReg->lpVtbl->BindToStorage(mkReg, pbc, NULL, &II_OleObj, (LPVOID FAR*)&punk);
    log_fmt("  BindToStorage(IOleObject) -> %08lX\r\n", (DWORD)hr);
    check("BindToStorage(IOleObject) -> E_NOINTERFACE", (DWORD)hr == 0x80000004UL);

    log_s("=== 3. Bind File (closed -> launches p2_srv -> registers in ROT) ===\r\n");
    hr = mkReg->lpVtbl->IsRunning(mkReg, pbc, NULL, NULL);
    check("Before bind: IsRunning(mkReg) -> S_FALSE", (DWORD)hr == 1UL);

    hr = mkReg->lpVtbl->BindToObject(mkReg, pbc, NULL, &II_Unk, (LPVOID FAR*)&pDoc);
    log_fmt("  BindToObject(mkReg closed) -> %08lX\r\n", (DWORD)hr);
    check("BindToObject(mkReg closed) -> S_OK", hr == 0 && pDoc != NULL);

    hr = mkReg->lpVtbl->IsRunning(mkReg, pbc, NULL, NULL);
    check("After bind: IsRunning(mkReg) -> S_OK (in ROT)", hr == 0);

    ft.dwLowDateTime = 0; ft.dwHighDateTime = 0;
    hr = mkReg->lpVtbl->GetTimeOfLastChange(mkReg, pbc, NULL, &ft);
    log_fmt("  GetTimeOfLastChange(mkReg) -> %08lX\r\n", (DWORD)hr);
    check("GetTimeOfLastChange(mkReg) -> S_OK", hr == 0);

    /* BindMoniker helper (while running in ROT) */
    punk = NULL;
    hr = BindMoniker(mkReg, 0, &II_Unk, (LPVOID FAR*)&punk);
    check("BindMoniker(mkReg, 0) -> S_OK", hr == 0 && punk != NULL);
    if (punk) { punk->lpVtbl->Release(punk); punk = NULL; }

    /* Wrong interface on running object -> E_NOINTERFACE */
    hr = mkReg->lpVtbl->BindToObject(mkReg, pbc, NULL, &II_OleObj, (LPVOID FAR*)&punk);
    log_fmt("  BindToObject(wrong IID) -> %08lX\r\n", (DWORD)hr);
    check("BindToObject(wrong IID) -> E_NOINTERFACE", (DWORD)hr == 0x80000004UL);

    log_s("=== 4. Bind File!Item1, File!Item1!SubItem, BINDSPEED, Bad Item ===\r\n");
    /* BINDSPEED_INDEFINITE (deadline=0), IMMEDIATE (<2500), MODERATE (>=2500) */
    bo.cbStruct = 16; bo.grfFlags = 0; bo.grfMode = STGM_READWRITE; bo.dwTickCountDeadline = 0;
    pbc->lpVtbl->SetBindOptions(pbc, &bo);
    hr = mkFI->lpVtbl->BindToObject(mkFI, pbc, NULL, &II_ItemC, (LPVOID FAR*)&punk);
    log_fmt("  Bind(File!Item1, dl=0) -> %08lX\r\n", (DWORD)hr);
    check("Bind(File!Item1, dl=0 -> INDEFINITE=1) S_OK", hr == 0 && punk != NULL);
    if (punk) { punk->lpVtbl->Release(punk); punk = NULL; }
    pbc->lpVtbl->ReleaseBoundObjects(pbc);

    bo.dwTickCountDeadline = 1000;
    pbc->lpVtbl->SetBindOptions(pbc, &bo);
    hr = mkFI->lpVtbl->BindToObject(mkFI, pbc, NULL, &II_Unk, (LPVOID FAR*)&punk);
    check("Bind(File!Item1, dl=1000 -> IMMEDIATE=3) S_OK", hr == 0 && punk != NULL);
    if (punk) { punk->lpVtbl->Release(punk); punk = NULL; }
    pbc->lpVtbl->ReleaseBoundObjects(pbc);

    bo.dwTickCountDeadline = 5000;
    pbc->lpVtbl->SetBindOptions(pbc, &bo);
    hr = mkFII->lpVtbl->BindToObject(mkFII, pbc, NULL, &II_Unk, (LPVOID FAR*)&punk);
    log_fmt("  Bind(File!Item1!SubItem, dl=5000) -> %08lX\r\n", (DWORD)hr);
    check("Bind(File!Item1!SubItem, dl=5000 -> MOD=2)", hr == 0 && punk != NULL);
    if (punk) { punk->lpVtbl->Release(punk); punk = NULL; }
    pbc->lpVtbl->ReleaseBoundObjects(pbc);

    /* Non-existent item -> MK_E_NOOBJECT */
    hr = mkFBad->lpVtbl->BindToObject(mkFBad, pbc, NULL, &II_Unk, (LPVOID FAR*)&punk);
    log_fmt("  Bind(File!NoSuch) -> %08lX\r\n", (DWORD)hr);
    check("Bind(File!NoSuch) -> MK_E_NOOBJECT (800401E5)", (DWORD)hr == 0x800401E5UL);
    pbc->lpVtbl->ReleaseBoundObjects(pbc);

    /* Running but NOT registered in ROT */
    hr = mkUnreg->lpVtbl->BindToObject(mkUnreg, pbc, NULL, &II_Unk, (LPVOID FAR*)&punk);
    check("Bind(unregistered file) -> S_OK", hr == 0 && punk != NULL);
    if (punk) {
        HRESULT ir = mkUnreg->lpVtbl->IsRunning(mkUnreg, pbc, NULL, NULL);
        log_fmt("  IsRunning(unregistered running) -> %08lX\r\n", (DWORD)ir);
        check("IsRunning(unregistered) -> S_FALSE (1)", (DWORD)ir == 1UL);
        punk->lpVtbl->Release(punk); punk = NULL;
    }

    log_s("=== 5. MkParseDisplayName ===\r\n");
    /* 5a. File path in ROT */
    eaten = 0; mkParsed = NULL;
    hr = MkParseDisplayName(pbc, "C:\\P2_REG.P2S", &eaten, &mkParsed);
    log_fmt("  MkParse('C:\\P2_REG.P2S') hr=%08lX eaten=%lu\r\n", (DWORD)hr, eaten);
    check("MkParse(ROT file) -> S_OK eaten=13", hr == 0 && eaten == 13 && mkParsed != NULL);
    if (mkParsed) { mkParsed->lpVtbl->Release(mkParsed); mkParsed = NULL; }

    /* 5b. File!Item1 (longest prefix + Doc::ParseDisplayName) */
    eaten = 0; mkParsed = NULL;
    hr = MkParseDisplayName(pbc, "C:\\P2_REG.P2S!Item1", &eaten, &mkParsed);
    log_fmt("  MkParse('C:\\P2_REG.P2S!Item1') hr=%08lX eaten=%lu\r\n", (DWORD)hr, eaten);
    check("MkParse(File!Item1) -> S_OK eaten=19", hr == 0 && eaten == 19 && mkParsed != NULL);
    if (mkParsed) { mkParsed->lpVtbl->Release(mkParsed); mkParsed = NULL; }

    /* 5c. @ProgID -> calls CF::ParseDisplayName */
    eaten = 0; mkParsed = NULL;
    hr = MkParseDisplayName(pbc, "@w16.P2Srv!Foo", &eaten, &mkParsed);
    log_fmt("  MkParse('@w16.P2Srv!Foo') hr=%08lX eaten=%lu\r\n", (DWORD)hr, eaten);
    check("MkParse('@w16.P2Srv!Foo') -> S_OK eaten=14", hr == 0 && eaten == 14 && mkParsed != NULL);
    if (mkParsed) { mkParsed->lpVtbl->Release(mkParsed); mkParsed = NULL; }

    /* 5d. Bad @ProgID starting with digit -> MK_E_SYNTAX, eaten=0 */
    eaten = 99; mkParsed = NULL;
    hr = MkParseDisplayName(pbc, "@123bad", &eaten, &mkParsed);
    log_fmt("  MkParse('@123bad') hr=%08lX eaten=%lu\r\n", (DWORD)hr, eaten);
    check("MkParse('@123bad') -> MK_E_SYNTAX eaten=0", (DWORD)hr == 0x800401E4UL && eaten == 0);

    /* 5e. Missing file -> STG_E_FILENOTFOUND (80030002) or MK_E_SYNTAX */
    eaten = 99; mkParsed = NULL;
    hr = MkParseDisplayName(pbc, "C:\\NO_SUCH_FILE.P2S", &eaten, &mkParsed);
    log_fmt("  MkParse(missing file) hr=%08lX eaten=%lu\r\n", (DWORD)hr, eaten);
    check("MkParse(missing file) fails & eaten=0", hr != 0 && eaten == 0);

    /* Release pDoc so p2_srv exits cleanly */
    if (pDoc) { pDoc->lpVtbl->Release(pDoc); pDoc = NULL; }
    pbc->lpVtbl->ReleaseBoundObjects(pbc);
    mkReg->lpVtbl->Release(mkReg); mkUnreg->lpVtbl->Release(mkUnreg);
    mkItem->lpVtbl->Release(mkItem); mkSub->lpVtbl->Release(mkSub);
    mkBadItem->lpVtbl->Release(mkBadItem); mkFI->lpVtbl->Release(mkFI);
    mkFII->lpVtbl->Release(mkFII); mkFBad->lpVtbl->Release(mkFBad);
    mkMiss->lpVtbl->Release(mkMiss); mkNoCls->lpVtbl->Release(mkNoCls);
    pbc->lpVtbl->Release(pbc);
    OleUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
