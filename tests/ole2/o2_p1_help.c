/* p1_help.c - Part 1 test: all small helper exports (18-21, 24, 25, 32-34, 43,
   51, 57, 63-66, 74, 75, 98, 168). Dumps exact stream bytes for \x01CompObj,
   \x01Ole, WriteStringStream, and OleSaveToStream.
   Build: wcl -q -ml -zw -bt=windows -l=windows p1_help.c compobj.lib storage.lib ole2.lib shell.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <shellapi.h>
#include <string.h>

typedef void    (FAR PASCAL *PFN_RELSTMED)(LPSTGMEDIUM);
typedef HRESULT (FAR PASCAL *PFN_READSTR)(LPSTREAM, LPSTR FAR*);
typedef HRESULT (FAR PASCAL *PFN_WRITESTR)(LPSTREAM, LPCSTR);
typedef HRESULT (FAR PASCAL *PFN_OOCS)(LPSTORAGE, LPCSTR, LPSTREAM FAR*);
typedef HRESULT (FAR PASCAL *PFN_GCFEX)(LPCSTR, LPCLSID, REFCLSID);
typedef void    (FAR PASCAL *PFN_UPDCLSID)(LPCLSID);
typedef HRESULT (FAR PASCAL *PFN_SETDOCBIT)(LPSTORAGE, BOOL);
typedef HRESULT (FAR PASCAL *PFN_GETDOCBIT)(LPSTORAGE);
typedef HRESULT (FAR PASCAL *PFN_WOLE)(LPSTORAGE, LPOLEOBJECT, DWORD, LPSTREAM);
typedef HRESULT (FAR PASCAL *PFN_ROLE)(LPSTORAGE, DWORD FAR*, DWORD FAR*, DWORD FAR*, LPVOID FAR*, LPSTREAM FAR*);

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P1_HELP.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\P1_HELP.LOG", 0);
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

static void dump_stream(LPCSTR label, LPSTORAGE pstg, LPCSTR name)
{
    LPSTREAM pstm = NULL;
    static BYTE raw[128];
    ULONG cb = 0, i;
    HRESULT hr = pstg->lpVtbl->OpenStream(pstg, name, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &pstm);
    if (hr != 0 || !pstm) { log_fmt("  %s: open failed %08lX\r\n", label, (DWORD)hr); return; }
    pstm->lpVtbl->Read(pstm, raw, sizeof(raw), &cb);
    pstm->lpVtbl->Release(pstm);
    log_fmt("  %s (%lu bytes):\r\n    ", label, cb);
    for (i = 0; i < cb; i++) {
        log_fmt("%02X ", (UINT)raw[i]);
        if ((i & 15) == 15 && i + 1 < cb) log_s("\r\n    ");
    }
    log_s("\r\n");
}

static const GUID CL_TestA = {0xAABBCCDDL, 0x1122, 0x3344, {0x55,0x66,0x77,0x88,0x99,0xAA,0xBB,0xCC}};
static const GUID CL_TestB = {0x11223344L, 0x5566, 0x7788, {0x99,0xAA,0xBB,0xCC,0xDD,0xEE,0xFF,0x00}};
static const GUID CL_Null  = {0, 0, 0, {0,0,0,0,0,0,0,0}};
static const GUID II_PersistStream = {0x0109L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_Moniker       = {0x000FL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

static int eq_guid(const GUID FAR* a, const GUID FAR* b)
{
    return _fmemcmp(a, b, 16) == 0;
}

/* Minimal IUnknown to test ReleaseStgMedium with pUnkForRelease */
static DWORD g_unkRel = 0;
static HRESULT STDMETHODCALLTYPE __loadds u_qi(IUnknown FAR* p, REFIID r, LPVOID FAR* pp) { (void)p;(void)r; *pp=NULL; return ResultFromScode(E_NOINTERFACE); }
static ULONG   STDMETHODCALLTYPE __loadds u_ar(IUnknown FAR* p) { (void)p; return 2; }
static ULONG   STDMETHODCALLTYPE __loadds u_rl(IUnknown FAR* p) { (void)p; g_unkRel++; return 0; }
static IUnknownVtbl g_uv = { u_qi, u_ar, u_rl };
static IUnknown g_unk = { &g_uv };

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    HINSTANCE hOle2;
    PFN_RELSTMED pRelMed;
    PFN_READSTR pReadStr;
    PFN_WRITESTR pWriteStr;
    PFN_OOCS pOOCS;
    PFN_GCFEX pGCFEx;
    PFN_UPDCLSID pUpdClsid;
    PFN_SETDOCBIT pSetDocBit;
    PFN_GETDOCBIT pGetDocBit;
    PFN_WOLE pWriteOle;
    PFN_ROLE pReadOle;
    LPSTORAGE pstg = NULL;
    LPSTREAM pstm = NULL;
    LPLOCKBYTES plb = NULL;
    LPMONIKER pmk = NULL, pmk2 = NULL;
    LPPERSISTSTREAM pps = NULL;
    LPMALLOC pm = NULL;
    CLSID cl;
    CLIPFORMAT cf = 0;
    LPSTR psz = NULL;
    DWORD dwFlags = 0, dwOpt = 0;
    HRESULT hr;
    LARGE_INTEGER z = {0, 0};
    ULONG cb = 0;
    STGMEDIUM med;
    HGLOBAL hg, hDup;
    HBITMAP hbm, hbm2;
    HPALETTE hpal, hpal2;
    LOGPALETTE lp;
    HFILE hf;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    _lclose(_lcreat("C:\\P1_HELP.LOG", 0));
    OleInitialize(NULL);
    CoGetMalloc(MEMCTX_TASK, &pm);

    hOle2      = GetModuleHandle("OLE2");
    pRelMed    = (PFN_RELSTMED)GetProcAddress(hOle2, MAKEINTRESOURCE(32));
    pReadStr   = (PFN_READSTR)GetProcAddress(hOle2, MAKEINTRESOURCE(33));
    pWriteStr  = (PFN_WRITESTR)GetProcAddress(hOle2, MAKEINTRESOURCE(34));
    pOOCS      = (PFN_OOCS)GetProcAddress(hOle2, MAKEINTRESOURCE(43));
    pGCFEx     = (PFN_GCFEX)GetProcAddress(hOle2, MAKEINTRESOURCE(168));
    pUpdClsid  = (PFN_UPDCLSID)GetProcAddress(hOle2, MAKEINTRESOURCE(98));
    pSetDocBit = (PFN_SETDOCBIT)GetProcAddress(hOle2, MAKEINTRESOURCE(63));
    pGetDocBit = (PFN_GETDOCBIT)GetProcAddress(hOle2, MAKEINTRESOURCE(64));
    pWriteOle  = (PFN_WOLE)GetProcAddress(hOle2, MAKEINTRESOURCE(65));
    pReadOle   = (PFN_ROLE)GetProcAddress(hOle2, MAKEINTRESOURCE(66));

    CreateILockBytesOnHGlobal(NULL, TRUE, &plb);
    StgCreateDocfileOnILockBytes(plb, STGM_CREATE|STGM_READWRITE|STGM_SHARE_EXCLUSIVE|STGM_DIRECT, 0, &pstg);

    log_s("=== 1. ReadClassStg/WriteClassStg, ReadClassStm/WriteClassStm ===\r\n");
    hr = WriteClassStg(pstg, &CL_TestA);
    check("WriteClassStg -> S_OK", hr == 0);
    cl = CL_Null;
    hr = ReadClassStg(pstg, &cl);
    check("ReadClassStg matches CL_TestA", hr == 0 && eq_guid(&cl, &CL_TestA));

    CreateStreamOnHGlobal(NULL, TRUE, &pstm);
    hr = WriteClassStm(pstm, &CL_TestB);
    check("WriteClassStm -> S_OK", hr == 0);
    pstm->lpVtbl->Seek(pstm, z, STREAM_SEEK_SET, NULL);
    cl = CL_Null;
    hr = ReadClassStm(pstm, &cl);
    check("ReadClassStm matches CL_TestB", hr == 0 && eq_guid(&cl, &CL_TestB));
    /* ReadClassStm at EOF zeroes *pclsid to CLSID_NULL */
    cl = CL_TestA;
    hr = ReadClassStm(pstm, &cl);
    log_fmt("  ReadClassStm at EOF hr=%08lX isNull=%d\r\n", (DWORD)hr, eq_guid(&cl, &CL_Null));
    check("ReadClassStm at EOF fails & zeroes pclsid", hr != 0 && eq_guid(&cl, &CL_Null));
    pstm->lpVtbl->Release(pstm); pstm = NULL;

#ifdef O2_MONIKERS   /* (part 2) */
    log_s("=== 2. OleSaveToStream & OleLoadFromStream ===\r\n");
    CreateFileMoniker("C:\\TEST.TXT", &pmk);
    pmk->lpVtbl->QueryInterface(pmk, &II_PersistStream, (LPVOID FAR*)&pps);
    CreateStreamOnHGlobal(NULL, TRUE, &pstm);
    hr = OleSaveToStream(pps, pstm);
    check("OleSaveToStream(FileMoniker) -> S_OK", hr == 0);
    pstm->lpVtbl->Seek(pstm, z, STREAM_SEEK_SET, NULL);
    hr = OleLoadFromStream(pstm, &II_Moniker, (LPVOID FAR*)&pmk2);
    check("OleLoadFromStream -> S_OK & non-NULL", hr == 0 && pmk2 != NULL);
    if (pmk2) pmk2->lpVtbl->Release(pmk2);
    pps->lpVtbl->Release(pps);
    pmk->lpVtbl->Release(pmk);
    pstm->lpVtbl->Release(pstm); pstm = NULL;

#endif
    log_s("=== 3. OpenOrCreateStream, WriteStringStream, ReadStringStream ===\r\n");
    hr = pOOCS(pstg, "STRSTM", &pstm);
    check("OpenOrCreateStream (create) -> S_OK", hr == 0 && pstm != NULL);
    pWriteStr(pstm, NULL);
    pWriteStr(pstm, "");
    pWriteStr(pstm, "Hello");
    pstm->lpVtbl->Release(pstm); pstm = NULL;
    dump_stream("STRSTM (NULL + \"\" + \"Hello\")", pstg, "STRSTM");

    hr = pOOCS(pstg, "STRSTM", &pstm);
    check("OpenOrCreateStream (open existing) -> S_OK", hr == 0 && pstm != NULL);
    psz = (LPSTR)1;
    hr = pReadStr(pstm, &psz);
    check("ReadStringStream(NULL) -> S_OK & NULL", hr == 0 && psz == NULL);
    hr = pReadStr(pstm, &psz);
    check("ReadStringStream(\"\") -> S_OK & \"\"", hr == 0 && psz != NULL && psz[0] == 0);
    if (psz) { pm->lpVtbl->Free(pm, psz); psz = NULL; }
    hr = pReadStr(pstm, &psz);
    check("ReadStringStream(\"Hello\") -> \"Hello\"", hr == 0 && psz != NULL && lstrcmp(psz, "Hello") == 0);
    if (psz) { pm->lpVtbl->Free(pm, psz); psz = NULL; }
    pstm->lpVtbl->Release(pstm); pstm = NULL;

    log_s("=== 4. WriteFmtUserTypeStg & ReadFmtUserTypeStg (\\x01CompObj) ===\r\n");
    hr = WriteFmtUserTypeStg(pstg, CF_TEXT, "Test User Type");
    check("WriteFmtUserTypeStg(CF_TEXT) -> S_OK", hr == 0);
    dump_stream("\\x01CompObj", pstg, "\001CompObj");
    cf = 0; psz = NULL;
    hr = ReadFmtUserTypeStg(pstg, &cf, &psz);
    log_fmt("  ReadFmtUserTypeStg hr=%08lX cf=%u type='%s'\r\n", (DWORD)hr, cf, psz ? psz : (LPSTR)"NULL");
    check("ReadFmtUserTypeStg matches CF_TEXT & type", hr == 0 && cf == CF_TEXT && psz && lstrcmp(psz, "Test User Type") == 0);
    if (psz) { pm->lpVtbl->Free(pm, psz); psz = NULL; }

    log_s("=== 5. WriteOleStg, ReadOleStg, SetDocumentBitStg, GetDocumentBitStg (\\x01Ole) ===\r\n");
    hr = pWriteOle(pstg, NULL, 0, NULL);
    check("WriteOleStg -> S_OK", hr == 0);
    hr = pSetDocBit(pstg, TRUE);
    check("SetDocumentBitStg(TRUE) -> S_OK", hr == 0);
    hr = pGetDocBit(pstg);
    check("GetDocumentBitStg -> S_OK (0)", hr == 0);
    dump_stream("\\x01Ole", pstg, "\001Ole");
    hr = pReadOle(pstg, &dwFlags, &dwOpt, NULL, NULL, NULL);
    log_fmt("  ReadOleStg hr=%08lX flags=%08lX opt=%08lX\r\n", (DWORD)hr, dwFlags, dwOpt);
    check("ReadOleStg flags==2 (doc bit set)", hr == 0 && dwFlags == 2UL);
    pSetDocBit(pstg, FALSE);
    hr = pGetDocBit(pstg);
    check("GetDocumentBitStg(FALSE) -> S_FALSE (1)", (DWORD)hr == 1UL);

    log_s("=== 6. ReleaseStgMedium ===\r\n");
    /* TYMED_HGLOBAL with pUnkForRelease == NULL */
    med.tymed = TYMED_HGLOBAL;
    med.hGlobal = GlobalAlloc(GMEM_MOVEABLE, 16);
    med.pUnkForRelease = NULL;
    pRelMed(&med);
    check("ReleaseStgMedium(HGLOBAL) clears tymed", med.tymed == TYMED_NULL);

    /* TYMED_HGLOBAL with pUnkForRelease != NULL: calls pUnk->Release */
    g_unkRel = 0;
    hg = GlobalAlloc(GMEM_MOVEABLE, 16);
    med.tymed = TYMED_HGLOBAL; med.hGlobal = hg; med.pUnkForRelease = &g_unk;
    pRelMed(&med);
    log_fmt("  ReleaseStgMedium(HGLOBAL+pUnk): rel=%lu tymed=%lu pUnk=%08lX\r\n", g_unkRel, med.tymed, (DWORD)med.pUnkForRelease);
    check("ReleaseStgMedium(HGLOBAL+pUnk) calls pUnk", g_unkRel == 1 && med.tymed == 0 && med.pUnkForRelease == NULL);
    GlobalFree(hg);

    /* TYMED_ISTREAM with pUnkForRelease != NULL: ALWAYS releases pstm AND pUnk */
    g_unkRel = 0;
    CreateStreamOnHGlobal(NULL, TRUE, &pstm);
    pstm->lpVtbl->AddRef(pstm); /* ref=2 */
    med.tymed = TYMED_ISTREAM; med.pstm = pstm; med.pUnkForRelease = &g_unk;
    pRelMed(&med);
    {
        ULONG rem = pstm->lpVtbl->Release(pstm);
        log_fmt("  ReleaseStgMedium(ISTREAM+pUnk): rel=%lu rem=%lu\r\n", g_unkRel, rem);
        check("ReleaseStgMedium(ISTREAM+pUnk) releases both", g_unkRel == 1 && rem == 0);
    }
    pstm = NULL;

    log_s("=== 7. OleDuplicateData ===\r\n");
    hg = GlobalAlloc(GMEM_MOVEABLE, 8);
    lstrcpy(GlobalLock(hg), "DUPDATA");
    GlobalUnlock(hg);
    hDup = OleDuplicateData(hg, CF_TEXT, 0);
    check("OleDuplicateData(CF_TEXT, 0) copies data", hDup != NULL && hDup != hg && lstrcmp(GlobalLock(hDup), "DUPDATA") == 0);
    if (hDup) { GlobalUnlock(hDup); GlobalFree(hDup); }
    GlobalFree(hg);

    hbm = CreateBitmap(8, 8, 1, 1, NULL);
    hbm2 = (HBITMAP)OleDuplicateData(hbm, CF_BITMAP, 0);
    check("OleDuplicateData(CF_BITMAP) creates new HBITMAP", hbm2 != NULL && hbm2 != hbm);
    if (hbm2) DeleteObject(hbm2);
    DeleteObject(hbm);

    lp.palVersion = 0x0300; lp.palNumEntries = 1;
    lp.palPalEntry[0].peRed = 0x10; lp.palPalEntry[0].peGreen = 0x20; lp.palPalEntry[0].peBlue = 0x30; lp.palPalEntry[0].peFlags = 0;
    hpal = CreatePalette(&lp);
    hpal2 = (HPALETTE)OleDuplicateData(hpal, CF_PALETTE, 0);
    check("OleDuplicateData(CF_PALETTE) creates new HPAL", hpal2 != NULL && hpal2 != hpal);
    if (hpal2) DeleteObject(hpal2);
    DeleteObject(hpal);

    log_s("=== 8. GetClassFile, GetClassFileEx, UpdateClsid ===\r\n");
    /* Missing file -> MK_E_CANTOPENFILE (800401EA) */
    hr = GetClassFile("C:\\NO_SUCH.XYZ", &cl);
    log_fmt("  GetClassFile(missing) -> %08lX\r\n", (DWORD)hr);
    check("GetClassFile(missing) -> 800401EA", (DWORD)hr == 0x800401EAUL);

    /* Non-compound file with unknown extension -> MK_E_INVALIDEXTENSION (800401E6) */
    hf = _lcreat("C:\\P1_PLAIN.ZZZ", 0);
    _lwrite(hf, "MAGIC999", 8);
    _lclose(hf);
    hr = GetClassFile("C:\\P1_PLAIN.ZZZ", &cl);
    log_fmt("  GetClassFile(unknown ext) -> %08lX\r\n", (DWORD)hr);
    check("GetClassFile(unknown ext) -> 800401E6", (DWORD)hr == 0x800401E6UL);

    /* GetClassFileEx with non-null default CLSID */
    cl = CL_Null;
    hr = pGCFEx("C:\\P1_PLAIN.ZZZ", &cl, &CL_TestA);
    log_fmt("  GetClassFileEx(default) -> %08lX match=%d\r\n", (DWORD)hr, eq_guid(&cl, &CL_TestA));
    check("GetClassFileEx returns rcidDefault", hr == 0 && eq_guid(&cl, &CL_TestA));

    /* Register FileType pattern for MAGIC999 -> CL_TestB */
    RegSetValue(HKEY_CLASSES_ROOT, "FileType\\{11223344-5566-7788-99AA-BBCCDDEEFF00}\\0", REG_SZ, "0,8,,4D41474943393939", 21);
    cl = CL_Null;
    hr = GetClassFile("C:\\P1_PLAIN.ZZZ", &cl);
    log_fmt("  GetClassFile(FileType match) -> %08lX match=%d\r\n", (DWORD)hr, eq_guid(&cl, &CL_TestB));
    check("GetClassFile matches HKCR\\FileType pattern", hr == 0 && eq_guid(&cl, &CL_TestB));

    /* UpdateClsid with CoTreatAsClass (register CLSID key first!) */
    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{AABBCCDD-1122-3344-5566-778899AABBCC}", REG_SZ, "TestA", 5);
    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{11223344-5566-7788-99AA-BBCCDDEEFF00}", REG_SZ, "TestB", 5);
    hr = CoTreatAsClass(&CL_TestA, &CL_TestB);
    cl = CL_TestA;
    pUpdClsid(&cl);
    log_fmt("  UpdateClsid(TreatAs) treatHr=%08lX matchB=%d\r\n", (DWORD)hr, eq_guid(&cl, &CL_TestB));
    check("UpdateClsid follows CoTreatAsClass", hr == 0 && eq_guid(&cl, &CL_TestB));
    CoTreatAsClass(&CL_TestA, &CL_Null);

    pstg->lpVtbl->Release(pstg);
    plb->lpVtbl->Release(plb);
    pm->lpVtbl->Release(pm);
    OleUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
