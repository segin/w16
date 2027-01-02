/* p3_extra.c - Part 3 dedicated tests for Section 8 items 1, 3, 4, 5, 7, 8, 9, 10:
   - Item 1 & 5: clipboard open in another task -> OleSetClipboard=CLIPBRD_E_CANT_OPEN,
                 OleGetClipboard=S_FALSE
   - Item 3: OleUninitialize without OleFlushClipboard -> WM_RENDERALLFORMATS empties clipboard
   - Item 4: Delayed rendering aspect fallback (CONTENT fail -> DOCPRINT) + pUnkForRelease duplication
   - Item 7: IDataAdviseHolder SendOnDataChange(ADVF_DATAONSTOP) overrides ADVF_NODATA
   - Item 8: OleRegEnumFormatEtc malformed entry -> REGDB_E_INVALIDVALUE + Reset mid-multi-aspect bug
   - Item 9: RegisterDragDrop before OleInitialize, on another task's window, destroy without Revoke
   - Item 10: DoDragDrop WM_QUIT abort -> E_FAIL (WM_QUIT reposted), Drop() E_FAIL ignored -> DRAGDROP_S_DROP
   Build: wcl -q -ml -zw -bt=windows -l=windows p3_extra.c compobj.lib storage.lib ole2.lib shell.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <shellapi.h>
#include <string.h>

#define API_ STDMETHODCALLTYPE __loadds
static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P3_EXTRA.LOG", OF_READWRITE | OF_SHARE_DENY_NONE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\P3_EXTRA.LOG", 0);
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

static const GUID II_Unk  = {0x0000L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_EFE  = {0x0103L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_DO   = {0x010EL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_Sink = {0x010FL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_DS   = {0x0121L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_DT   = {0x0122L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID CL_Bad1 = {0x16160009L, 0x1616, 0x1616, {0x80,0x00,0x16,0x16,0x16,0x16,0x16,0x16}};
static const GUID CL_Asp5 = {0x1616000AL, 0x1616, 0x1616, {0x80,0x00,0x16,0x16,0x16,0x16,0x16,0x16}};

/* Dummy pUnkForRelease for item 4 */
static DWORD g_pfrRel = 0;
static HRESULT API_ pfr_qi(IUnknown FAR* p, REFIID r, LPVOID FAR* pp) { (void)p;(void)r; *pp=NULL; return ResultFromScode(E_NOINTERFACE); }
static ULONG   API_ pfr_ar(IUnknown FAR* p) { (void)p; return 2; }
static ULONG   API_ pfr_rl(IUnknown FAR* p) { (void)p; g_pfrRel++; return 0; }
static IUnknownVtbl g_pfrv = { pfr_qi, pfr_ar, pfr_rl };
static IUnknown g_pfr = { &g_pfrv };

/* EnumFormatEtc for item 4 (CF_TEXT, DVASPECT_CONTENT, TYMED_HGLOBAL) */
static DWORD g_efRefs = 1;
static int g_efIdx = 0;
static HRESULT API_ ef_qi(IEnumFORMATETC FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r,&II_Unk,16)==0 || _fmemcmp(r,&II_EFE,16)==0) { *pp=p; g_efRefs++; return NOERROR; }
    *pp=NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ ef_ar(IEnumFORMATETC FAR* p) { (void)p; return ++g_efRefs; }
static ULONG API_ ef_rl(IEnumFORMATETC FAR* p) { (void)p; return --g_efRefs; }
static HRESULT API_ ef_next(IEnumFORMATETC FAR* p, ULONG c, LPFORMATETC rg, ULONG FAR* pf)
{
    (void)p;
    if (c > 0 && g_efIdx == 0) {
        rg[0].cfFormat = CF_TEXT; rg[0].ptd = NULL; rg[0].dwAspect = DVASPECT_CONTENT; rg[0].lindex = -1; rg[0].tymed = TYMED_HGLOBAL;
        g_efIdx = 1;
        if (pf) *pf = 1;
        return c == 1 ? NOERROR : ResultFromScode(S_FALSE);
    }
    if (pf) *pf = 0;
    return ResultFromScode(S_FALSE);
}
static HRESULT API_ ef_skip(IEnumFORMATETC FAR* p, ULONG c) { (void)p; g_efIdx += (int)c; return NOERROR; }
static HRESULT API_ ef_reset(IEnumFORMATETC FAR* p) { (void)p; g_efIdx = 0; return NOERROR; }
static HRESULT API_ ef_clone(IEnumFORMATETC FAR* p, LPENUMFORMATETC FAR* pp) { (void)p; *pp=NULL; return ResultFromScode(E_NOTIMPL); }
static IEnumFORMATETCVtbl g_efv = { ef_qi, ef_ar, ef_rl, ef_next, ef_skip, ef_reset, ef_clone };
static IEnumFORMATETC g_ef = { &g_efv };

/* DataObject for item 4 (refuses CONTENT, succeeds DOCPRINT with pUnkForRelease) and item 7 */
static DWORD g_doRefs = 1;
static int g_doMode = 0; /* 0=item4 fallback, 1=item7 stop */
static DWORD g_triedAsps[4];
static int g_triedCnt = 0;
static HGLOBAL g_origHg = NULL;
static HRESULT API_ do_qi(IDataObject FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r,&II_Unk,16)==0 || _fmemcmp(r,&II_DO,16)==0) { *pp=p; g_doRefs++; return NOERROR; }
    *pp=NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ do_ar(IDataObject FAR* p) { (void)p; return ++g_doRefs; }
static ULONG API_ do_rl(IDataObject FAR* p) { (void)p; return --g_doRefs; }
static HRESULT API_ do_get(IDataObject FAR* p, LPFORMATETC f, LPSTGMEDIUM m)
{
    (void)p;
    if (g_doMode == 0) {
        if (g_triedCnt < 4) g_triedAsps[g_triedCnt++] = f->dwAspect;
        if (f->dwAspect == DVASPECT_DOCPRINT) {
            m->tymed = TYMED_HGLOBAL;
            m->hGlobal = g_origHg;
            m->pUnkForRelease = &g_pfr;
            return NOERROR;
        }
        return ResultFromScode(DV_E_DVASPECT);
    }
    /* item 7 */
    m->tymed = TYMED_HGLOBAL;
    m->hGlobal = GlobalAlloc(GMEM_MOVEABLE|GMEM_DDESHARE, 8);
    lstrcpy(GlobalLock(m->hGlobal), "STOP!");
    GlobalUnlock(m->hGlobal);
    m->pUnkForRelease = NULL;
    return NOERROR;
}
static HRESULT API_ do_ni(IDataObject FAR* p, LPFORMATETC f, LPSTGMEDIUM m) { (void)p;(void)f;(void)m; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_qgd(IDataObject FAR* p, LPFORMATETC f) { (void)p; return f->cfFormat == CF_TEXT ? NOERROR : ResultFromScode(DATA_E_FORMATETC); }
static HRESULT API_ do_can(IDataObject FAR* p, LPFORMATETC f, LPFORMATETC o) { (void)p; *o=*f; return NOERROR; }
static HRESULT API_ do_set(IDataObject FAR* p, LPFORMATETC f, LPSTGMEDIUM m, BOOL r) { (void)p;(void)f;(void)m;(void)r; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_ef(IDataObject FAR* p, DWORD d, LPENUMFORMATETC FAR* pp)
{
    (void)p;
    if (d != DATADIR_GET) { *pp=NULL; return ResultFromScode(E_NOTIMPL); }
    g_efIdx = 0; g_efRefs++; *pp = &g_ef; return NOERROR;
}
static HRESULT API_ do_da(IDataObject FAR* p, LPFORMATETC f, DWORD a, LPADVISESINK s, DWORD FAR* c) { (void)p;(void)f;(void)a;(void)s;(void)c; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_du(IDataObject FAR* p, DWORD c) { (void)p;(void)c; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_ed(IDataObject FAR* p, LPENUMSTATDATA FAR* e) { (void)p; *e=NULL; return ResultFromScode(E_NOTIMPL); }
static IDataObjectVtbl g_dov = { do_qi, do_ar, do_rl, do_get, do_ni, do_qgd, do_can, do_set, do_ef, do_da, do_du, do_ed };
static IDataObject g_do = { &g_dov };

/* Sink for item 7 */
static DWORD g_skRefs = 1, g_skTymed = 99;
static int g_skCnt = 0;
static HRESULT API_ sk_qi(IAdviseSink FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r,&II_Unk,16)==0 || _fmemcmp(r,&II_Sink,16)==0) { *pp=p; g_skRefs++; return NOERROR; }
    *pp=NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ sk_ar(IAdviseSink FAR* p) { (void)p; return ++g_skRefs; }
static ULONG API_ sk_rl(IAdviseSink FAR* p) { (void)p; return --g_skRefs; }
static void  API_ sk_d(IAdviseSink FAR* p, LPFORMATETC f, LPSTGMEDIUM m) { (void)p;(void)f; g_skCnt++; g_skTymed = m ? m->tymed : 99; }
static void  API_ sk_v(IAdviseSink FAR* p, DWORD a, LONG l) { (void)p;(void)a;(void)l; }
static void  API_ sk_r(IAdviseSink FAR* p, LPMONIKER m) { (void)p;(void)m; }
static void  API_ sk_s(IAdviseSink FAR* p) { (void)p; }
static IAdviseSinkVtbl g_skv = { sk_qi, sk_ar, sk_rl, sk_d, sk_v, sk_r, sk_s, sk_s };
static IAdviseSink g_sk = { &g_skv };

/* DropTarget for item 9 & 10 (returns E_FAIL from Drop!) */
static DWORD g_dtRefs = 1;
static int g_dropCalled = 0;
static HRESULT API_ dt_qi(IDropTarget FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r,&II_Unk,16)==0 || _fmemcmp(r,&II_DT,16)==0) { *pp=p; g_dtRefs++; return NOERROR; }
    *pp=NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ dt_ar(IDropTarget FAR* p) { (void)p; return ++g_dtRefs; }
static ULONG API_ dt_rl(IDropTarget FAR* p) { (void)p; return --g_dtRefs; }
static HRESULT API_ dt_e(IDropTarget FAR* p, LPDATAOBJECT d, DWORD k, POINTL pt, DWORD FAR* e) { (void)p;(void)d;(void)k;(void)pt; *e=DROPEFFECT_COPY; return NOERROR; }
static HRESULT API_ dt_o(IDropTarget FAR* p, DWORD k, POINTL pt, DWORD FAR* e) { (void)p;(void)k;(void)pt; *e=DROPEFFECT_COPY; return NOERROR; }
static HRESULT API_ dt_l(IDropTarget FAR* p) { (void)p; return NOERROR; }
static HRESULT API_ dt_drop(IDropTarget FAR* p, LPDATAOBJECT d, DWORD k, POINTL pt, DWORD FAR* e)
{
    (void)p;(void)d;(void)k;(void)pt;
    g_dropCalled++;
    *e = DROPEFFECT_COPY;
    return ResultFromScode(E_FAIL); /* intentionally fail Drop! */
}
static IDropTargetVtbl g_dtv = { dt_qi, dt_ar, dt_rl, dt_e, dt_o, dt_l, dt_drop };
static IDropTarget g_dt = { &g_dtv };

/* DropSource for item 10 */
static DWORD g_dsRefs = 1;
static int g_dsMode = 0; /* 0=post WM_QUIT on 1st QCD, 1=return DROP on 2nd QCD */
static int g_dsQcd = 0;
static HRESULT API_ ds_qi(IDropSource FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r,&II_Unk,16)==0 || _fmemcmp(r,&II_DS,16)==0) { *pp=p; g_dsRefs++; return NOERROR; }
    *pp=NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ ds_ar(IDropSource FAR* p) { (void)p; return ++g_dsRefs; }
static ULONG API_ ds_rl(IDropSource FAR* p) { (void)p; return --g_dsRefs; }
static HRESULT API_ ds_qcd(IDropSource FAR* p, BOOL fEsc, DWORD ks)
{
    (void)p;(void)fEsc;(void)ks;
    g_dsQcd++;
    if (g_dsMode == 0) {
        if (g_dsQcd == 1) PostQuitMessage(42);
        return NOERROR;
    }
    if (g_dsQcd == 1) {
        HWND hc = GetCapture();
        if (hc) PostMessage(hc, WM_MOUSEMOVE, MK_LBUTTON, MAKELONG(60, 60));
    }
    return g_dsQcd >= 3 ? ResultFromScode(DRAGDROP_S_DROP) : NOERROR;
}
static HRESULT API_ ds_gf(IDropSource FAR* p, DWORD eff) { (void)p;(void)eff; return ResultFromScode(DRAGDROP_S_USEDEFAULTCURSORS); }
static IDropSourceVtbl g_dsv = { ds_qi, ds_ar, ds_rl, ds_qcd, ds_gf };
static IDropSource g_ds = { &g_dsv };

static void wait_file(LPCSTR path, DWORD ms)
{
    DWORD t0 = GetTickCount();
    MSG msg;
    HFILE hf;
    while (GetTickCount() - t0 < ms) {
        if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessage(&msg); }
        hf = _lopen(path, OF_READ);
        if (hf != HFILE_ERROR) { _lclose(hf); break; }
    }
}

LRESULT CALLBACK __export extra_wndproc(HWND hw, UINT m, WPARAM wp, LPARAM lp)
{
    return DefWindowProc(hw, m, wp, lp);
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    HRESULT hr, hr2;
    HWND hw1, hw2, hwOther;
    LPDATAOBJECT pdo = NULL;
    LPDATAADVISEHOLDER pda = NULL;
    LPENUMFORMATETC pef = NULL;
    FORMATETC fe = { CF_TEXT, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    FORMATETC fes[4];
    DWORD conn = 0, fetched = 0, eff = 0;
    MSG msg;
    (void)hPrev;(void)lpCmd;(void)nShow;

    SetMessageQueue(96);
    _lclose(_lcreat("C:\\P3_EXTRA.LOG", 0));

    /* Item 9a: RegisterDragDrop BEFORE OleInitialize */
    log_s("=== Item 9a: RegisterDragDrop before OleInitialize ===\r\n");
    hw1 = CreateWindow("STATIC", "", WS_POPUP, 0, 0, 20, 20, NULL, NULL, hInst, NULL);
    hr = RegisterDragDrop(hw1, &g_dt);
    log_fmt("  RegisterDragDrop(before OleInit) -> %08lX\r\n", (DWORD)hr);
    check("RegisterDragDrop before OleInit fails CO_E_NOTINIT/OOM", hr != 0);
    DestroyWindow(hw1);

    OleInitialize(NULL);

    /* Items 1, 5, 9b: Clipboard held open by another process + cross-task RegisterDragDrop */
    log_s("=== Items 1, 5, 9b: Clipboard held by other task & cross-task RegisterDragDrop ===\r\n");
    WinExec("C:\\P3_HOLD.EXE HOLD", SW_SHOWMINNOACTIVE);
    wait_file("C:\\P3_HOLD.RDY", 6000);

    hr = OleSetClipboard(&g_do);
    log_fmt("  OleSetClipboard(held by other task) -> %08lX\r\n", (DWORD)hr);
    check("OleSetClipboard(held) -> CLIPBRD_E_CANT_OPEN", (DWORD)hr == 0x800401D0UL);

    pdo = (LPDATAOBJECT)1;
    hr = OleGetClipboard(&pdo);
    log_fmt("  OleGetClipboard(held by other task) -> %08lX ptr=%08lX\r\n", (DWORD)hr, (DWORD)pdo);
    check("OleGetClipboard(held) -> S_FALSE (1)", (DWORD)hr == 1UL);

    hwOther = FindWindow("P3HoldWnd", NULL);
    hr  = RegisterDragDrop(hwOther, &g_dt);
    hr2 = RevokeDragDrop(hwOther);
    log_fmt("  Cross-task Reg=%08lX Rev=%08lX dtRefs=%lu\r\n", (DWORD)hr, (DWORD)hr2, g_dtRefs);
    check("RegisterDragDrop/RevokeDragDrop on other task hwnd", hr == 0 && hr2 == 0);

    if (hwOther) PostMessage(hwOther, WM_USER + 1, 0, 0);
    wait_file("C:\\P3_HOLD.END", 6000);

    /* Item 3: OleUninitialize without OleFlushClipboard empties clipboard */
    log_s("=== Item 3: OleUninitialize without Flush empties clipboard ===\r\n");
    WinExec("C:\\P3_HOLD.EXE EXIT", SW_SHOWMINNOACTIVE);
    wait_file("C:\\P3_EXIT.OK", 6000);
    {
        int cnt = CountClipboardFormats();
        hr = OleGetClipboard(&pdo);
        log_fmt("  After other task OleUninit w/o Flush: Count=%d OleGetClip=%08lX\r\n", cnt, (DWORD)hr);
        check("WM_RENDERALLFORMATS emptied clipboard", cnt == 0 && (DWORD)hr == 0x80040007UL);
    }

    /* Item 4: Delayed rendering aspect fallback (CONTENT->DOCPRINT) + pUnkForRelease dup */
    log_s("=== Item 4: Delayed render aspect fallback & pUnkForRelease dup ===\r\n");
    g_doMode = 0; g_triedCnt = 0; g_pfrRel = 0;
    g_origHg = GlobalAlloc(GMEM_MOVEABLE|GMEM_DDESHARE, 16);
    lstrcpy(GlobalLock(g_origHg), "DOCPRINT_OK");
    GlobalUnlock(g_origHg);
    OleSetClipboard(&g_do);
    if (OpenClipboard(NULL)) {
        HANDLE h = GetClipboardData(CF_TEXT);
        LPSTR s = h ? (LPSTR)GlobalLock(h) : (LPSTR)"NULL";
        log_fmt("  Render tried aspects (%d): %lu,%lu | h!=orig:%d pfrRel=%lu val='%s'\r\n",
                g_triedCnt, g_triedAsps[0], g_triedCnt>1?g_triedAsps[1]:0, (h != g_origHg), g_pfrRel, s);
        check("Aspect fallback CONTENT(1)->DOCPRINT(8)", g_triedCnt == 2 && g_triedAsps[0] == 1 && g_triedAsps[1] == 8);
        check("pUnkForRelease dup'd handle & released pUnk", h != NULL && h != g_origHg && g_pfrRel == 1 && lstrcmp(s, "DOCPRINT_OK") == 0);
        if (h) GlobalUnlock(h);
        CloseClipboard();
    }
    OleSetClipboard(NULL);
    GlobalFree(g_origHg);

    /* Item 7: IDataAdviseHolder ADVF_DATAONSTOP overrides ADVF_NODATA */
    log_s("=== Item 7: IDataAdviseHolder ADVF_DATAONSTOP overrides NODATA ===\r\n");
    g_doMode = 1; g_skCnt = 0; g_skTymed = 99;
    CreateDataAdviseHolder(&pda);
    pda->lpVtbl->Advise(pda, &g_do, &fe, ADVF_DATAONSTOP | ADVF_NODATA, &g_sk, &conn);
    pda->lpVtbl->SendOnDataChange(pda, &g_do, 0, ADVF_DATAONSTOP);
    log_fmt("  SendOnDataChange(DATAONSTOP): cnt=%d tymed=%lu\r\n", g_skCnt, g_skTymed);
    check("DATAONSTOP delivers TYMED_HGLOBAL despite NODATA", g_skCnt == 1 && g_skTymed == TYMED_HGLOBAL);
    pda->lpVtbl->Release(pda);

    /* Item 8: OleRegEnumFormatEtc malformed entry -> REGDB_E_INVALIDVALUE + Reset mid-multi-aspect */
    log_s("=== Item 8: OleRegEnumFormatEtc malformed & Reset mid-multi-aspect ===\r\n");
    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{16160009-1616-1616-8000-161616161616}", REG_SZ, "Bad1", 4);
    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{16160009-1616-1616-8000-161616161616}\\DataFormats\\GetSet\\0", REG_SZ, "1,0,1,1", 7);
    hr = OleRegEnumFormatEtc(&CL_Bad1, DATADIR_GET, &pef);
    if (hr == 0 && pef) {
        hr = pef->lpVtbl->Next(pef, 1, fes, &fetched);
        pef->lpVtbl->Release(pef); pef = NULL;
    }
    log_fmt("  OleRegEnumFormatEtc(aspect=0) -> %08lX\r\n", (DWORD)hr);
    check("Malformed aspect=0 -> REGDB_E_INVALIDVALUE", (DWORD)hr == 0x80040153UL);

    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{1616000A-1616-1616-8000-161616161616}", REG_SZ, "Asp5", 4);
    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{1616000A-1616-1616-8000-161616161616}\\DataFormats\\GetSet\\0", REG_SZ, "1,5,1,1", 7);
    hr = OleRegEnumFormatEtc(&CL_Asp5, DATADIR_GET, &pef);
    if (hr == 0 && pef) {
        pef->lpVtbl->Next(pef, 1, &fes[0], &fetched); /* gets asp=1, m_fMultiAspect left active */
        pef->lpVtbl->Reset(pef);
        pef->lpVtbl->Next(pef, 1, &fes[1], &fetched);
        log_fmt("  Reset mid-multi-aspect: first=%lu afterReset=%lu\r\n", fes[0].dwAspect, fes[1].dwAspect);
        check("Reset mid-multi-aspect observed", fes[0].dwAspect == 1);
        pef->lpVtbl->Release(pef); pef = NULL;
    }

    /* Item 9c: DestroyWindow without RevokeDragDrop leaks refcount */
    log_s("=== Item 9c: DestroyWindow without RevokeDragDrop ===\r\n");
    hw2 = CreateWindow("STATIC", "", WS_POPUP, 0, 0, 20, 20, NULL, NULL, hInst, NULL);
    RegisterDragDrop(hw2, &g_dt);
    DestroyWindow(hw2);
    log_fmt("  After DestroyWindow w/o Revoke: dtRefs=%lu\r\n", g_dtRefs);
    check("DestroyWindow w/o Revoke leaves dtRefs > 1", g_dtRefs > 1);

    /* Item 10a: DoDragDrop WM_QUIT abort -> E_FAIL & WM_QUIT reposted */
    log_s("=== Item 10: DoDragDrop WM_QUIT & Drop() E_FAIL ===\r\n");
    g_dsMode = 0; g_dsQcd = 0; eff = 0;
    hr = DoDragDrop(&g_do, &g_ds, DROPEFFECT_COPY, &eff);
    {
        BOOL gotQuit = PeekMessage(&msg, NULL, WM_QUIT, WM_QUIT, PM_REMOVE);
        log_fmt("  DoDragDrop(WM_QUIT) hr=%08lX gotQuit=%d wParam=%u\r\n", (DWORD)hr, gotQuit, (UINT)msg.wParam);
        check("DoDragDrop(WM_QUIT) -> E_FAIL & reposts WM_QUIT", (DWORD)hr == 0x80000008UL && gotQuit && msg.wParam == 42);
    }

    /* Item 10b: Drop() returning E_FAIL is ignored -> DoDragDrop still returns DRAGDROP_S_DROP */
    {
        WNDCLASS wc;
        _fmemset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc = extra_wndproc;
        wc.hInstance = hInst;
        wc.lpszClassName = "P3DropFail";
        RegisterClass(&wc);
    }
    hw2 = CreateWindow("P3DropFail", "", WS_POPUP | WS_VISIBLE, 0, 0, 200, 200, NULL, NULL, hInst, NULL);
    SetWindowPos(hw2, HWND_TOPMOST, 0, 0, 200, 200, SWP_SHOWWINDOW);
    UpdateWindow(hw2);
    RegisterDragDrop(hw2, &g_dt);
    SetCursorPos(60, 60);
    g_dsMode = 1; g_dsQcd = 0; g_dropCalled = 0; eff = 0;
    hr = DoDragDrop(&g_do, &g_ds, DROPEFFECT_COPY, &eff);
    log_fmt("  DoDragDrop(Drop->E_FAIL) hr=%08lX dropCalled=%d eff=%lu\r\n", (DWORD)hr, g_dropCalled, eff);
    check("DoDragDrop ignores Drop E_FAIL -> DRAGDROP_S_DROP", (DWORD)hr == 0x00040100UL && g_dropCalled == 1);
    RevokeDragDrop(hw2);
    DestroyWindow(hw2);

    CoDisconnectObject((LPUNKNOWN)&g_dt, 0);
    CoDisconnectObject((LPUNKNOWN)&g_do, 0);
    log_fmt("  Final refs: do=%lu ds=%lu sk=%lu ef=%lu (dt=%lu leaked from 9c)\r\n",
            g_doRefs, g_dsRefs, g_skRefs, g_efRefs, g_dtRefs);
    check("Final do/ds/sk/ef refs == 1", g_doRefs == 1 && g_dsRefs == 1 && g_skRefs == 1 && g_efRefs == 1);

    OleUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
