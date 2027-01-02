/* p3_adv.c - Part 3 test: CreateOleAdviseHolder (38), CreateDataAdviseHolder (39),
   OleRegEnumFormatEtc (91), OleGetEnumFormatEtc (93). Tests >=3 inputs per rule
   and verifies final refcounts of every object.
   Build: wcl -q -ml -zw -bt=windows -l=windows p3_adv.c compobj.lib storage.lib ole2.lib shell.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <shellapi.h>
#include <string.h>

#define API_ STDMETHODCALLTYPE __loadds
typedef HRESULT (FAR PASCAL *PFN_OGEFE)(DWORD, LPENUMFORMATETC FAR*);

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P3_ADV.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\P3_ADV.LOG", 0);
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
static const GUID II_DO    = {0x010EL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_Sink  = {0x010FL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID CL_RegFmt= {0x16160003L, 0x1616, 0x1616, {0x80,0x00,0x16,0x16,0x16,0x16,0x16,0x16}};
static const GUID CL_NoGS  = {0x16160004L, 0x1616, 0x1616, {0x80,0x00,0x16,0x16,0x16,0x16,0x16,0x16}};
static const GUID CL_NoCls = {0x16160005L, 0x1616, 0x1616, {0x80,0x00,0x16,0x16,0x16,0x16,0x16,0x16}};

/* ---- Test IAdviseSink ---- */
typedef struct {
    IAdviseSinkVtbl FAR* lpVtbl;
    DWORD refs;
    int id;
    int dataCnt, saveCnt, closeCnt, renameCnt;
    DWORD lastTymed;
    LPOLEADVISEHOLDER unadvHolder;
    DWORD unadvCookie;
} TSink;

static HRESULT API_ s_qi(IAdviseSink FAR* p, REFIID r, LPVOID FAR* pp)
{
    TSink FAR* s = (TSink FAR*)p;
    if (_fmemcmp(r, &II_Unk, 16) == 0 || _fmemcmp(r, &II_Sink, 16) == 0) { *pp = p; s->refs++; return NOERROR; }
    *pp = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ s_ar(IAdviseSink FAR* p) { return ++((TSink FAR*)p)->refs; }
static ULONG API_ s_rl(IAdviseSink FAR* p) { return --((TSink FAR*)p)->refs; }
static void  API_ s_data(IAdviseSink FAR* p, LPFORMATETC f, LPSTGMEDIUM m)
{
    TSink FAR* s = (TSink FAR*)p;
    (void)f;
    s->dataCnt++;
    s->lastTymed = m ? m->tymed : 999UL;
}
static void  API_ s_view(IAdviseSink FAR* p, DWORD a, LONG l) { (void)p;(void)a;(void)l; }
static void  API_ s_ren(IAdviseSink FAR* p, LPMONIKER m) { (void)m; ((TSink FAR*)p)->renameCnt++; }
static void  API_ s_sav(IAdviseSink FAR* p)
{
    TSink FAR* s = (TSink FAR*)p;
    s->saveCnt++;
    if (s->unadvHolder && s->unadvCookie) {
        DWORD c = s->unadvCookie; s->unadvCookie = 0;
        s->unadvHolder->lpVtbl->Unadvise(s->unadvHolder, c);
    }
}
static void  API_ s_cls(IAdviseSink FAR* p) { ((TSink FAR*)p)->closeCnt++; }
static IAdviseSinkVtbl g_sv = { s_qi, s_ar, s_rl, s_data, s_view, s_ren, s_sav, s_cls };
static TSink g_s1 = { &g_sv, 1, 1, 0,0,0,0, 0, NULL, 0 };
static TSink g_s2 = { &g_sv, 1, 2, 0,0,0,0, 0, NULL, 0 };

/* ---- Test IDataObject (can succeed or fail GetData on demand) ---- */
static DWORD g_doRefs = 1;
static int g_doFail = 0;
static int g_doGetCnt = 0;
static HRESULT API_ d_qi(IDataObject FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r, &II_Unk, 16) == 0 || _fmemcmp(r, &II_DO, 16) == 0) { *pp = p; g_doRefs++; return NOERROR; }
    *pp = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ d_ar(IDataObject FAR* p) { (void)p; return ++g_doRefs; }
static ULONG API_ d_rl(IDataObject FAR* p) { (void)p; return --g_doRefs; }
static HRESULT API_ d_get(IDataObject FAR* p, LPFORMATETC f, LPSTGMEDIUM m)
{
    (void)p;(void)f;
    g_doGetCnt++;
    if (g_doFail) return ResultFromScode(E_FAIL);
    m->tymed = TYMED_HGLOBAL;
    m->hGlobal = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, 8);
    lstrcpy(GlobalLock(m->hGlobal), "ADV");
    GlobalUnlock(m->hGlobal);
    m->pUnkForRelease = NULL;
    return NOERROR;
}
static HRESULT API_ d_ni1(IDataObject FAR* p, LPFORMATETC f, LPSTGMEDIUM m) { (void)p;(void)f;(void)m; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ d_qgd(IDataObject FAR* p, LPFORMATETC f) { (void)p;(void)f; return NOERROR; }
static HRESULT API_ d_can(IDataObject FAR* p, LPFORMATETC f, LPFORMATETC o) { (void)p;(void)f;(void)o; return ResultFromScode(DATA_S_SAMEFORMATETC); }
static HRESULT API_ d_set(IDataObject FAR* p, LPFORMATETC f, LPSTGMEDIUM m, BOOL r) { (void)p;(void)f;(void)m;(void)r; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ d_ef(IDataObject FAR* p, DWORD d, LPENUMFORMATETC FAR* e) { (void)p;(void)d; *e=NULL; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ d_da(IDataObject FAR* p, LPFORMATETC f, DWORD a, LPADVISESINK s, DWORD FAR* c) { (void)p;(void)f;(void)a;(void)s;(void)c; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ d_du(IDataObject FAR* p, DWORD c) { (void)p;(void)c; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ d_ed(IDataObject FAR* p, LPENUMSTATDATA FAR* e) { (void)p; *e=NULL; return ResultFromScode(E_NOTIMPL); }
static IDataObjectVtbl g_dov = { d_qi, d_ar, d_rl, d_get, d_ni1, d_qgd, d_can, d_set, d_ef, d_da, d_du, d_ed };
static IDataObject g_do = { &g_dov };

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    HRESULT hr;
    LPOLEADVISEHOLDER poa = NULL;
    LPDATAADVISEHOLDER pda = NULL;
    LPENUMSTATDATA pesd = NULL, pesd2 = NULL;
    LPENUMFORMATETC pef = NULL, pef2 = NULL;
    DWORD c1=0, c2=0, c3=0, c4=0, fetched=0;
    FORMATETC fe = { CF_TEXT, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    FORMATETC feBadIdx = { CF_TEXT, NULL, DVASPECT_CONTENT, 0, TYMED_HGLOBAL };
    FORMATETC fes[6];
    STATDATA sds[4];
    HINSTANCE hOle2;
    PFN_OGEFE pOGEFE;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    _lclose(_lcreat("C:\\P3_ADV.LOG", 0));
    OleInitialize(NULL);

    log_s("=== 1. IOleAdviseHolder (CreateOleAdviseHolder) ===\r\n");
    hr = CreateOleAdviseHolder(NULL);
    log_fmt("  CreateOleAdviseHolder(NULL) -> %08lX\r\n", (DWORD)hr);
    check("CreateOleAdviseHolder(NULL) -> E_INVALIDARG", (DWORD)hr == 0x80000003UL);

    hr = CreateOleAdviseHolder(&poa);
    check("CreateOleAdviseHolder(&poa) -> S_OK", hr == 0 && poa != NULL);

    hr = poa->lpVtbl->Advise(poa, (LPADVISESINK)&g_s1, &c1);
    hr = poa->lpVtbl->Advise(poa, (LPADVISESINK)&g_s1, &c2); /* same sink twice */
    hr = poa->lpVtbl->Advise(poa, (LPADVISESINK)&g_s2, &c3);
    log_fmt("  OA Advise cookies: c1=%lu c2=%lu c3=%lu (s1.refs=%lu s2.refs=%lu)\r\n", c1, c2, c3, g_s1.refs, g_s2.refs);
    check("OA cookies 1,2,3 & dup sink allowed", c1 == 1 && c2 == 2 && c3 == 3 && g_s1.refs == 3 && g_s2.refs == 2);

    /* Unadvise(1) then Advise -> reuses slot 1! */
    hr = poa->lpVtbl->Unadvise(poa, c1);
    check("OA Unadvise(1) -> S_OK", hr == 0 && g_s1.refs == 2);
    hr = poa->lpVtbl->Unadvise(poa, 99);
    log_fmt("  OA Unadvise(99) -> %08lX\r\n", (DWORD)hr);
    check("OA Unadvise(99) -> OLE_E_NOCONNECTION", (DWORD)hr == 0x80040004UL);
    hr = poa->lpVtbl->Advise(poa, (LPADVISESINK)&g_s1, &c4);
    log_fmt("  OA Advise after Unadvise(1) -> c4=%lu\r\n", c4);
    check("OA reuses lowest free slot (c4==1)", hr == 0 && c4 == 1);

    /* EnumAdvise -> E_NOTIMPL */
    pesd = (LPENUMSTATDATA)1;
    hr = poa->lpVtbl->EnumAdvise(poa, &pesd);
    log_fmt("  OA EnumAdvise -> %08lX ptr=%08lX\r\n", (DWORD)hr, (DWORD)pesd);
    check("OA EnumAdvise -> E_NOTIMPL & NULL", (DWORD)hr == 0x80000001UL && pesd == NULL);

    /* SendOnSave with reentrant Unadvise(c2), SendOnClose, SendOnRename */
    g_s1.unadvHolder = poa; g_s1.unadvCookie = c2;
    poa->lpVtbl->SendOnSave(poa);
    poa->lpVtbl->SendOnClose(poa);
    poa->lpVtbl->SendOnRename(poa, NULL);
    log_fmt("  OA SendOn*: s1(sav=%d cls=%d ren=%d) s2(sav=%d cls=%d ren=%d)\r\n",
            g_s1.saveCnt, g_s1.closeCnt, g_s1.renameCnt, g_s2.saveCnt, g_s2.closeCnt, g_s2.renameCnt);
    check("OA SendOnSave/Close/Rename + reentrant Unadv", g_s1.saveCnt == 1 && g_s2.saveCnt == 1 && g_s1.closeCnt == 1 && g_s2.closeCnt == 1);

    poa->lpVtbl->Release(poa); poa = NULL;
    log_fmt("  After OA Release: s1.refs=%lu s2.refs=%lu\r\n", g_s1.refs, g_s2.refs);
    check("OA Release drops all sink refs to 1", g_s1.refs == 1 && g_s2.refs == 1);

    log_s("=== 2. IDataAdviseHolder (CreateDataAdviseHolder) ===\r\n");
    hr = CreateDataAdviseHolder(&pda);
    check("CreateDataAdviseHolder -> S_OK", hr == 0 && pda != NULL);

    /* Bad lindex -> DV_E_LINDEX (80040068) */
    hr = pda->lpVtbl->Advise(pda, &g_do, &feBadIdx, 0, (LPADVISESINK)&g_s1, &c1);
    log_fmt("  DA Advise(lindex=0) -> %08lX\r\n", (DWORD)hr);
    check("DA Advise(lindex=0) -> DV_E_LINDEX", (DWORD)hr == 0x80040068UL);

    /* Monotonic cookies (1, 2 -> Unadvise(1) -> next is 3, NOT reused!) */
    g_s1.dataCnt = 0; g_s2.dataCnt = 0; g_doGetCnt = 0; g_doFail = 0;
    hr = pda->lpVtbl->Advise(pda, &g_do, &fe, 0, (LPADVISESINK)&g_s1, &c1);
    hr = pda->lpVtbl->Advise(pda, &g_do, &fe, ADVF_NODATA, (LPADVISESINK)&g_s2, &c2);
    pda->lpVtbl->Unadvise(pda, c1);
    hr = pda->lpVtbl->Advise(pda, &g_do, &fe, ADVF_ONLYONCE, (LPADVISESINK)&g_s1, &c3);
    log_fmt("  DA cookies: c1=%lu c2=%lu c3=%lu\r\n", c1, c2, c3);
    check("DA cookies monotonic (1,2,3; never reused)", c1 == 1 && c2 == 2 && c3 == 3);

    /* ADVF_PRIMEFIRST | ADVF_ONLYONCE: notifies immediately, does NOT register or write *pdwConnection */
    c4 = 0x7777UL; g_s1.dataCnt = 0;
    hr = pda->lpVtbl->Advise(pda, &g_do, &fe, ADVF_PRIMEFIRST | ADVF_ONLYONCE, (LPADVISESINK)&g_s1, &c4);
    log_fmt("  DA PRIMEFIRST|ONLYONCE hr=%08lX c4=%08lX dataCnt=%d tymed=%lu\r\n", (DWORD)hr, c4, g_s1.dataCnt, g_s1.lastTymed);
    check("DA PRIMEFIRST|ONLYONCE notifies & skips reg", hr == 0 && c4 == 0x7777UL && g_s1.dataCnt == 1 && g_s1.lastTymed == TYMED_HGLOBAL);

    /* ADVF_PRIMEFIRST with failing GetData: skips OnDataChange */
    g_doFail = 1; g_s1.dataCnt = 0; c4 = 0;
    hr = pda->lpVtbl->Advise(pda, &g_do, &fe, ADVF_PRIMEFIRST, (LPADVISESINK)&g_s1, &c4);
    log_fmt("  DA PRIMEFIRST (GetData fail) hr=%08lX dataCnt=%d c4=%lu\r\n", (DWORD)hr, g_s1.dataCnt, c4);
    check("DA PRIMEFIRST skips OnDataChange on GetData fail", hr == 0 && g_s1.dataCnt == 0 && c4 == 4);

    /* SendOnDataChange with failing GetData: STILL notifies with TYMED_NULL! */
    g_s1.dataCnt = 0; g_s2.dataCnt = 0; g_s1.lastTymed = 99; g_s2.lastTymed = 99;
    hr = pda->lpVtbl->SendOnDataChange(pda, &g_do, 0, 0);
    log_fmt("  DA SendOnDataChange(fail) s1(cnt=%d tm=%lu) s2(cnt=%d tm=%lu)\r\n",
            g_s1.dataCnt, g_s1.lastTymed, g_s2.dataCnt, g_s2.lastTymed);
    check("DA SendOnDataChange calls sinks w/ TYMED_NULL", hr == 0 && g_s1.dataCnt == 2 && g_s1.lastTymed == 0 && g_s2.dataCnt == 1);

    /* EnumAdvise on DA holder (c3 ONLYONCE was removed; c2 and c4 remain!) */
    hr = pda->lpVtbl->EnumAdvise(pda, &pesd);
    check("DA EnumAdvise -> S_OK", hr == 0 && pesd != NULL);
    if (pesd) {
        hr = pesd->lpVtbl->Next(pesd, 0, sds, &fetched);
        check("DA Enum::Next(0) -> S_OK fetched=0", hr == 0 && fetched == 0);
        hr = pesd->lpVtbl->Next(pesd, 4, sds, &fetched);
        log_fmt("  DA Enum::Next(4) hr=%08lX fetched=%lu (c=%lu,%lu)\r\n",
                (DWORD)hr, fetched, fetched>0?sds[0].dwConnection:0, fetched>1?sds[1].dwConnection:0);
        check("DA Enum returns 2 remaining (c2=2, c4=4)", (DWORD)hr == 1UL && fetched == 2);
        { DWORD k; for (k = 0; k < fetched; k++) if (sds[k].pAdvSink) sds[k].pAdvSink->lpVtbl->Release(sds[k].pAdvSink); }
        pesd->lpVtbl->Reset(pesd);
        check("DA Enum::Skip(1) -> S_OK", pesd->lpVtbl->Skip(pesd, 1) == 0);
        check("DA Enum::Skip(5) -> S_FALSE", (DWORD)pesd->lpVtbl->Skip(pesd, 5) == 1UL);
        hr = pesd->lpVtbl->Clone(pesd, &pesd2);
        check("DA Enum::Clone -> S_OK", hr == 0 && pesd2 != NULL);
        if (pesd2) pesd2->lpVtbl->Release(pesd2);
        pesd->lpVtbl->Release(pesd);
    }

    pda->lpVtbl->Release(pda); pda = NULL;
    log_fmt("  After DA Release: s1.refs=%lu s2.refs=%lu do.refs=%lu\r\n", g_s1.refs, g_s2.refs, g_doRefs);
    check("DA Release drops all refs to 1", g_s1.refs == 1 && g_s2.refs == 1 && g_doRefs == 1);

    log_s("=== 3. OleRegEnumFormatEtc (91) & OleGetEnumFormatEtc (93) ===\r\n");
    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{16160003-1616-1616-8000-161616161616}", REG_SZ, "P3Fmt", 5);
    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{16160003-1616-1616-8000-161616161616}\\DataFormats\\GetSet\\0", REG_SZ, "1,1,1,1", 7);
    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{16160003-1616-1616-8000-161616161616}\\DataFormats\\GetSet\\1", REG_SZ, "P3CustomFmt,1,1,2", 17);
    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{16160003-1616-1616-8000-161616161616}\\DataFormats\\GetSet\\2", REG_SZ, "3,5,32,3", 8);
    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{16160004-1616-1616-8000-161616161616}", REG_SZ, "P3NoGS", 6);

    /* Missing CLSID, missing GetSet, invalid direction */
    hr = OleRegEnumFormatEtc(&CL_NoCls, DATADIR_GET, &pef);
    log_fmt("  OleRegEnumFormatEtc(no CLSID) -> %08lX\r\n", (DWORD)hr);
    check("Missing CLSID -> REGDB_E_CLASSNOTREG", (DWORD)hr == 0x80040154UL);
    hr = OleRegEnumFormatEtc(&CL_NoGS, DATADIR_GET, &pef);
    log_fmt("  OleRegEnumFormatEtc(no GetSet) -> %08lX\r\n", (DWORD)hr);
    check("Missing GetSet -> REGDB_E_KEYMISSING", (DWORD)hr == 0x80040152UL);
    hr = OleRegEnumFormatEtc(&CL_RegFmt, 3, &pef);
    log_fmt("  OleRegEnumFormatEtc(dir=3) -> %08lX\r\n", (DWORD)hr);
    check("Invalid direction 3 -> E_INVALIDARG", (DWORD)hr == 0x80000003UL);

    /* DATADIR_GET: entry 0 (CF_TEXT, asp=1) + entry 2 (CF_METAFILEPICT, asp=5 -> expands to 1 & 4!) = 3 items */
    hr = OleRegEnumFormatEtc(&CL_RegFmt, DATADIR_GET, &pef);
    check("OleRegEnumFormatEtc(GET) -> S_OK", hr == 0 && pef != NULL);
    if (pef) {
        hr = pef->lpVtbl->Next(pef, 0, fes, &fetched);
        check("RegEnum::Next(0) -> S_OK fetched=0", hr == 0 && fetched == 0);
        hr = pef->lpVtbl->Next(pef, 6, fes, &fetched);
        log_fmt("  RegEnum(GET) Next(6) hr=%08lX fetched=%lu: (%u,%lu) (%u,%lu) (%u,%lu)\r\n",
                (DWORD)hr, fetched,
                fetched>0?fes[0].cfFormat:0, fetched>0?fes[0].dwAspect:0,
                fetched>1?fes[1].cfFormat:0, fetched>1?fes[1].dwAspect:0,
                fetched>2?fes[2].cfFormat:0, fetched>2?fes[2].dwAspect:0);
        check("RegEnum(GET) expands asp=5 -> 3 items", (DWORD)hr == 1UL && fetched == 3 && fes[0].cfFormat == CF_TEXT && fes[1].dwAspect == 1 && fes[2].dwAspect == 4);
        pef->lpVtbl->Reset(pef);
        hr = pef->lpVtbl->Next(pef, 1, fes, NULL);
        check("RegEnum::Next(1, pceltFetched=NULL) -> S_OK", hr == 0);
        check("RegEnum::Skip(1) -> S_OK", pef->lpVtbl->Skip(pef, 1) == 0);
        hr = pef->lpVtbl->Clone(pef, &pef2);
        check("RegEnum::Clone -> S_OK", hr == 0 && pef2 != NULL);
        if (pef2) pef2->lpVtbl->Release(pef2);
        pef->lpVtbl->Release(pef); pef = NULL;
    }

    /* Export 93: OleGetEnumFormatEtc with unknown key -> S_FALSE */
    hOle2 = GetModuleHandle("OLE2");
    pOGEFE = (PFN_OGEFE)GetProcAddress(hOle2, MAKEINTRESOURCE(93));
    hr = pOGEFE(0x12345678UL, &pef);
    log_fmt("  OleGetEnumFormatEtc(unknown) -> %08lX\r\n", (DWORD)hr);
    check("OleGetEnumFormatEtc(unknown) -> S_FALSE", (DWORD)hr == 1UL);

    OleUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
