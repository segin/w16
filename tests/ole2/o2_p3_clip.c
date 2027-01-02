/* p3_clip.c - Part 3 clipboard test (owner + reader): tests OleSetClipboard,
   OleGetClipboard, OleFlushClipboard, OleIsCurrentClipboard, Ole2IsClipboardSet,
   Ole2SetClipboardState, delayed rendering, non-OLE program (p3_nole.exe), and
   second OLE task (p3_ccli.exe). Logs refcounts after every stage.
   Build: wcl -q -ml -zw -bt=windows -l=windows p3_clip.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

#define API_ STDMETHODCALLTYPE __loadds
typedef BOOL (FAR PASCAL *PFN_ISCLIPSET)(void);
typedef void (FAR PASCAL *PFN_SETCLIPST)(BOOL);

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P3_CLIP.LOG", OF_READWRITE | OF_SHARE_DENY_NONE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\P3_CLIP.LOG", 0);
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

static const GUID II_Unk   = {0x0000L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_EFE   = {0x0103L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_DO    = {0x010EL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_Sink  = {0x010FL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

/* Dummy IAdviseSink for ClipDO::DAdvise valid-argument test */
static DWORD g_skRefs = 1;
static HRESULT API_ sk_qi(IAdviseSink FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r,&II_Unk,16)==0 || _fmemcmp(r,&II_Sink,16)==0) { *pp=p; g_skRefs++; return NOERROR; }
    *pp=NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ sk_ar(IAdviseSink FAR* p) { (void)p; return ++g_skRefs; }
static ULONG API_ sk_rl(IAdviseSink FAR* p) { (void)p; return --g_skRefs; }
static void  API_ sk_d(IAdviseSink FAR* p, LPFORMATETC f, LPSTGMEDIUM m) { (void)p;(void)f;(void)m; }
static void  API_ sk_v(IAdviseSink FAR* p, DWORD a, LONG l) { (void)p;(void)a;(void)l; }
static void  API_ sk_r(IAdviseSink FAR* p, LPMONIKER m) { (void)p;(void)m; }
static void  API_ sk_s(IAdviseSink FAR* p) { (void)p; }
static IAdviseSinkVtbl g_skv = { sk_qi, sk_ar, sk_rl, sk_d, sk_v, sk_r, sk_s, sk_s };
static IAdviseSink g_sk = { &g_skv };

/* ---- EnumFormatEtc offering 4 entries: CF_TEXT, dup CF_TEXT, CF_OEMTEXT (ISTREAM - skipped), custom fmt ---- */
static UINT g_cfCustom = 0;
static FORMATETC g_fmts[4];
typedef struct { IEnumFORMATETCVtbl FAR* lpVtbl; DWORD refs; int idx; } TEfe;
static HRESULT API_ ef_qi(IEnumFORMATETC FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r, &II_Unk, 16) == 0 || _fmemcmp(r, &II_EFE, 16) == 0) { *pp = p; ((TEfe FAR*)p)->refs++; return NOERROR; }
    *pp = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ ef_ar(IEnumFORMATETC FAR* p) { return ++((TEfe FAR*)p)->refs; }
static ULONG API_ ef_rl(IEnumFORMATETC FAR* p) { return --((TEfe FAR*)p)->refs; }
static HRESULT API_ ef_next(IEnumFORMATETC FAR* p, ULONG c, LPFORMATETC rg, ULONG FAR* pf)
{
    TEfe FAR* e = (TEfe FAR*)p;
    ULONG n = 0;
    while (n < c && e->idx < 4) { rg[n++] = g_fmts[e->idx++]; }
    if (pf) *pf = n;
    return n == c ? NOERROR : ResultFromScode(S_FALSE);
}
static HRESULT API_ ef_skip(IEnumFORMATETC FAR* p, ULONG c) { ((TEfe FAR*)p)->idx += (int)c; return NOERROR; }
static HRESULT API_ ef_reset(IEnumFORMATETC FAR* p) { ((TEfe FAR*)p)->idx = 0; return NOERROR; }
static HRESULT API_ ef_clone(IEnumFORMATETC FAR* p, LPENUMFORMATETC FAR* pp) { (void)p; *pp=NULL; return ResultFromScode(E_NOTIMPL); }
static IEnumFORMATETCVtbl g_efv = { ef_qi, ef_ar, ef_rl, ef_next, ef_skip, ef_reset, ef_clone };
static TEfe g_ef = { &g_efv, 1, 0 };

/* ---- Test IDataObject ---- */
static DWORD g_doRefs = 1;
static int g_renderCnt = 0;
static HRESULT API_ do_qi(IDataObject FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r, &II_Unk, 16) == 0 || _fmemcmp(r, &II_DO, 16) == 0) { *pp = p; g_doRefs++; return NOERROR; }
    *pp = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ do_ar(IDataObject FAR* p) { (void)p; return ++g_doRefs; }
static ULONG API_ do_rl(IDataObject FAR* p) { (void)p; return --g_doRefs; }
static HRESULT API_ do_get(IDataObject FAR* p, LPFORMATETC f, LPSTGMEDIUM m)
{
    (void)p;
    g_renderCnt++;
    log_fmt("  [SRC] GetData cf=%u asp=%lu tymed=%lu\r\n", f->cfFormat, f->dwAspect, f->tymed);
    if ((f->cfFormat == CF_TEXT || f->cfFormat == g_cfCustom) && (f->tymed & TYMED_HGLOBAL)) {
        m->tymed = TYMED_HGLOBAL;
        m->hGlobal = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, 16);
        lstrcpy(GlobalLock(m->hGlobal), f->cfFormat == CF_TEXT ? "OLE_CLIP_TEXT" : "CUSTOM_DATA");
        GlobalUnlock(m->hGlobal);
        m->pUnkForRelease = NULL;
        return NOERROR;
    }
    return ResultFromScode(DATA_E_FORMATETC);
}
static HRESULT API_ do_gh(IDataObject FAR* p, LPFORMATETC f, LPSTGMEDIUM m) { (void)p;(void)f;(void)m; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_qgd(IDataObject FAR* p, LPFORMATETC f)
{
    (void)p;
    if (f->cfFormat == CF_TEXT || f->cfFormat == g_cfCustom) return NOERROR;
    return ResultFromScode(DATA_E_FORMATETC);
}
static HRESULT API_ do_can(IDataObject FAR* p, LPFORMATETC f, LPFORMATETC o) { (void)p; *o = *f; return ResultFromScode(DATA_S_SAMEFORMATETC); }
static HRESULT API_ do_set(IDataObject FAR* p, LPFORMATETC f, LPSTGMEDIUM m, BOOL r) { (void)p;(void)f;(void)m;(void)r; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_ef(IDataObject FAR* p, DWORD d, LPENUMFORMATETC FAR* pp)
{
    (void)p;
    if (d != DATADIR_GET) { *pp = NULL; return ResultFromScode(E_NOTIMPL); }
    g_ef.idx = 0; g_ef.refs++; *pp = (LPENUMFORMATETC)&g_ef; return NOERROR;
}
static HRESULT API_ do_da(IDataObject FAR* p, LPFORMATETC f, DWORD a, LPADVISESINK s, DWORD FAR* c) { (void)p;(void)f;(void)a;(void)s;(void)c; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_du(IDataObject FAR* p, DWORD c) { (void)p;(void)c; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_ed(IDataObject FAR* p, LPENUMSTATDATA FAR* e) { (void)p; *e=NULL; return ResultFromScode(E_NOTIMPL); }
static IDataObjectVtbl g_dov = { do_qi, do_ar, do_rl, do_get, do_gh, do_qgd, do_can, do_set, do_ef, do_da, do_du, do_ed };
static IDataObject g_do = { &g_dov };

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

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    HRESULT hr;
    LPDATAOBJECT pdo = NULL;
    HINSTANCE hOle2;
    PFN_ISCLIPSET pIsSet;
    FORMATETC fe = { CF_TEXT, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    FORMATETC feOut;
    STGMEDIUM med;
    LPENUMFORMATETC pef = NULL;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    SetMessageQueue(96);
    _lclose(_lcreat("C:\\P3_CLIP.LOG", 0));
    OleInitialize(NULL);

    g_cfCustom = RegisterClipboardFormat("P3CustomClip");
    g_fmts[0].cfFormat = CF_TEXT;    g_fmts[0].ptd = NULL; g_fmts[0].dwAspect = DVASPECT_CONTENT; g_fmts[0].lindex = -1; g_fmts[0].tymed = TYMED_HGLOBAL;
    g_fmts[1] = g_fmts[0]; /* duplicate CF_TEXT */
    g_fmts[2].cfFormat = CF_OEMTEXT; g_fmts[2].ptd = NULL; g_fmts[2].dwAspect = DVASPECT_CONTENT; g_fmts[2].lindex = -1; g_fmts[2].tymed = TYMED_ISTREAM; /* skipped */
    g_fmts[3].cfFormat = g_cfCustom; g_fmts[3].ptd = NULL; g_fmts[3].dwAspect = DVASPECT_CONTENT; g_fmts[3].lindex = -1; g_fmts[3].tymed = TYMED_HGLOBAL;

    hOle2 = GetModuleHandle("OLE2");
    pIsSet = (PFN_ISCLIPSET)GetProcAddress(hOle2, MAKEINTRESOURCE(103));

    log_s("=== 1. Empty Clipboard & OleSetClipboard ===\r\n");
    hr = OleSetClipboard(NULL);
    check("OleSetClipboard(NULL) -> S_OK", hr == 0);
    hr = OleGetClipboard(&pdo);
    log_fmt("  OleGetClipboard(empty) -> %08lX\r\n", (DWORD)hr);
    check("OleGetClipboard(empty) -> OLE_E_BLANK", (DWORD)hr == 0x80040007UL);

    hr = OleIsCurrentClipboard(NULL);
    check("OleIsCurrentClipboard(NULL) -> E_INVALIDARG", (DWORD)hr == 0x80000003UL);

    hr = OleSetClipboard(&g_do);
    log_fmt("  OleSetClipboard(&g_do) hr=%08lX doRefs=%lu isSet=%d\r\n", (DWORD)hr, g_doRefs, pIsSet());
    check("OleSetClipboard(&g_do) -> S_OK & isSet=1", hr == 0 && pIsSet() == 1);
    check("OleIsCurrentClipboard(&g_do) -> S_OK", OleIsCurrentClipboard(&g_do) == 0);

    /* Same-task OleGetClipboard returns original object */
    pdo = NULL;
    hr = OleGetClipboard(&pdo);
    log_fmt("  Same-task OleGetClipboard hr=%08lX samePtr=%d\r\n", (DWORD)hr, pdo == &g_do);
    check("Same-task OleGetClipboard returns original ptr", hr == 0 && pdo == &g_do);
    if (pdo) { pdo->lpVtbl->Release(pdo); pdo = NULL; }

    log_s("=== 2. Second OLE Task (p3_ccli.exe) ===\r\n");
    WinExec("C:\\P3_CCLI.EXE", SW_SHOWMINNOACTIVE);
    wait_file("C:\\P3_CCLI.OK", 8000);

    log_s("=== 3. Non-OLE Program (p3_nole.exe) Sees Clipboard & Puts Plain CF_TEXT ===\r\n");
    WinExec("C:\\P3_NOLE.EXE", SW_SHOWMINNOACTIVE);
    wait_file("C:\\P3_NOLE.OK", 8000);

    /* Now clipboard holds plain CF_TEXT ("FROM_USER") from p3_nole.exe! */
    check("After non-OLE took clipboard, IsCurrent=S_FALSE", (DWORD)OleIsCurrentClipboard(&g_do) == 1UL);
    pdo = NULL;
    hr = OleGetClipboard(&pdo);
    log_fmt("  OleGetClipboard(plain CF_TEXT) hr=%08lX\r\n", (DWORD)hr);
    check("OleGetClipboard on non-OLE clip -> S_OK", hr == 0 && pdo != NULL && pdo != &g_do);
    if (pdo) {
        hr = pdo->lpVtbl->QueryGetData(pdo, &fe);
        check("ClipDO::QueryGetData(CF_TEXT) -> S_OK", hr == 0);
        med.tymed = 0;
        hr = pdo->lpVtbl->GetData(pdo, &fe, &med);
        if (hr == 0) {
            LPSTR s = (LPSTR)GlobalLock(med.hGlobal);
            log_fmt("  ClipDO::GetData(CF_TEXT) -> '%s'\r\n", s);
            check("ClipDO::GetData matches FROM_USER", lstrcmp(s, "FROM_USER") == 0);
            GlobalUnlock(med.hGlobal);
            GlobalFree(med.hGlobal);
        }
        {
            DWORD dwConn = 0;
            LPENUMSTATDATA pesd = NULL;
            HRESULT hc  = pdo->lpVtbl->GetCanonicalFormatEtc(pdo, &fe, &feOut);
            HRESULT hd0 = pdo->lpVtbl->DAdvise(pdo, &fe, 0, NULL, NULL);
            HRESULT hd1 = pdo->lpVtbl->DAdvise(pdo, &fe, 0, &g_sk, &dwConn);
            HRESULT hdu = pdo->lpVtbl->DUnadvise(pdo, 1);
            HRESULT hed = pdo->lpVtbl->EnumDAdvise(pdo, &pesd);
            log_fmt("  ClipDO::GetCan=%08lX DAdv(NULL)=%08lX DAdv(valid)=%08lX DUnadv=%08lX EnumD=%08lX\r\n",
                    (DWORD)hc, (DWORD)hd0, (DWORD)hd1, (DWORD)hdu, (DWORD)hed);
            check("ClipDO::GetCanonicalFormatEtc -> S_OK", hc == 0);
            check("ClipDO::SetData -> E_NOTIMPL", (DWORD)pdo->lpVtbl->SetData(pdo, &fe, &med, FALSE) == 0x80000001UL);
            check("ClipDO::DAdvise(NULL) -> E_INVALIDARG", (DWORD)hd0 == 0x80000003UL);
            check("ClipDO::DAdvise(valid) -> E_NOTIMPL/NOTSUP", (DWORD)hd1 == 0x80000001UL || (DWORD)hd1 == 0x80040003UL);
            check("ClipDO::DUnadvise -> E_NOTIMPL/NOTSUP", (DWORD)hdu == 0x80000001UL || (DWORD)hdu == 0x80040003UL);
            check("ClipDO::EnumDAdvise -> E_NOTIMPL/NOTSUP", (DWORD)hed == 0x80000001UL || (DWORD)hed == 0x80040003UL);
        }
        check("ClipDO::EnumFormatEtc(GET) -> S_OK", pdo->lpVtbl->EnumFormatEtc(pdo, DATADIR_GET, &pef) == 0 && pef != NULL);
        if (pef) pef->lpVtbl->Release(pef);
        pdo->lpVtbl->Release(pdo); pdo = NULL;
    }

    log_s("=== 4. OleFlushClipboard & Final Refcounts ===\r\n");
    g_renderCnt = 0;
    OleSetClipboard(&g_do);
    hr = OleFlushClipboard();
    log_fmt("  OleFlushClipboard hr=%08lX renderCnt=%d isCurrent=%08lX doRefs=%lu\r\n",
            (DWORD)hr, g_renderCnt, (DWORD)OleIsCurrentClipboard(&g_do), g_doRefs);
    check("OleFlushClipboard renders & clears current", hr == 0 && g_renderCnt >= 2 && (DWORD)OleIsCurrentClipboard(&g_do) == 1UL);
    OleSetClipboard(NULL);
    CoDisconnectObject((LPUNKNOWN)&g_do, 0);
    log_fmt("  Final refcounts: doRefs=%lu efRefs=%lu\r\n", g_doRefs, g_ef.refs);
    check("Final doRefs==1 & efRefs==1", g_doRefs == 1 && g_ef.refs == 1);

    OleUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
