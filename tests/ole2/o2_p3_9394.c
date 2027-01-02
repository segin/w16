/* p3_9394.c - Tests OLE2.DLL exports 93 (OleGetEnumFormatEtc),
   94 (DoDragDropMessagesLoop), and 167 (DoDragDropWaitMouseEsc) with success.
   Build: wcl -q -ml -zw -bt=windows -l=windows p3_9394.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

#define API_ STDMETHODCALLTYPE __loadds

typedef HRESULT (FAR PASCAL *PFN_GETEF)(DWORD, LPENUMFORMATETC FAR*);
typedef BOOL    (FAR PASCAL *PFN_DDLOOP)(BOOL FAR*, int FAR*, int FAR*, DWORD FAR*);
typedef void    (FAR PASCAL *PFN_DDWAIT)(BOOL FAR*, int FAR*, int FAR*, DWORD FAR*);
typedef HRESULT (FAR PASCAL *PFN_REMLOOKUP)(LPUNKNOWN, LPUNKNOWN FAR*, LPVOID);

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P3_9394.LOG", OF_READWRITE | OF_SHARE_DENY_NONE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\P3_9394.LOG", 0);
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
    if (cond) { g_pass++; log_fmt("  CHECK %-48s PASS\r\n", name); }
    else      { g_fail++; log_fmt("  CHECK %-48s FAIL\r\n", name); }
}

static const GUID II_Unk = {0x0000L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_DO  = {0x010EL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_EF  = {0x0103L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_DS  = {0x0121L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

/* ---- IEnumFORMATETC (1 entry: CF_TEXT) ---- */
static DWORD g_efRefs = 1;
static ULONG g_efPos = 0;
static HRESULT API_ ef_qi(IEnumFORMATETC FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r, &II_Unk, 16) == 0 || _fmemcmp(r, &II_EF, 16) == 0) { *pp = p; g_efRefs++; return NOERROR; }
    *pp = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ ef_ar(IEnumFORMATETC FAR* p) { (void)p; return ++g_efRefs; }
static ULONG API_ ef_rl(IEnumFORMATETC FAR* p) { (void)p; return --g_efRefs; }
static HRESULT API_ ef_next(IEnumFORMATETC FAR* p, ULONG c, FORMATETC FAR* rg, ULONG FAR* pf)
{
    (void)p;
    if (g_efPos == 0 && c >= 1) {
        rg[0].cfFormat = CF_TEXT; rg[0].ptd = NULL;
        rg[0].dwAspect = DVASPECT_CONTENT; rg[0].lindex = -1; rg[0].tymed = TYMED_HGLOBAL;
        g_efPos = 1;
        if (pf) *pf = 1;
        return (c == 1) ? NOERROR : ResultFromScode(S_FALSE);
    }
    if (pf) *pf = 0;
    return ResultFromScode(S_FALSE);
}
static HRESULT API_ ef_skip(IEnumFORMATETC FAR* p, ULONG c) { (void)p; g_efPos += c; return NOERROR; }
static HRESULT API_ ef_reset(IEnumFORMATETC FAR* p) { (void)p; g_efPos = 0; return NOERROR; }
static HRESULT API_ ef_clone(IEnumFORMATETC FAR* p, LPENUMFORMATETC FAR* pp) { (void)p; *pp = NULL; return ResultFromScode(E_NOTIMPL); }
static IEnumFORMATETCVtbl g_efv = { ef_qi, ef_ar, ef_rl, ef_next, ef_skip, ef_reset, ef_clone };
static IEnumFORMATETC g_ef = { &g_efv };

/* ---- IDataObject ---- */
static DWORD g_doRefs = 1;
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
    if (f->cfFormat == CF_TEXT) {
        m->tymed = TYMED_HGLOBAL;
        m->hGlobal = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, 8);
        lstrcpy(GlobalLock(m->hGlobal), "OK");
        GlobalUnlock(m->hGlobal);
        m->pUnkForRelease = NULL;
        return NOERROR;
    }
    return ResultFromScode(DATA_E_FORMATETC);
}
static HRESULT API_ do_ni(IDataObject FAR* p, LPFORMATETC f, LPSTGMEDIUM m) { (void)p;(void)f;(void)m; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_qgd(IDataObject FAR* p, LPFORMATETC f) { (void)p; return f->cfFormat == CF_TEXT ? NOERROR : ResultFromScode(DATA_E_FORMATETC); }
static HRESULT API_ do_can(IDataObject FAR* p, LPFORMATETC f, LPFORMATETC o) { (void)p; *o=*f; return ResultFromScode(DATA_S_SAMEFORMATETC); }
static HRESULT API_ do_set(IDataObject FAR* p, LPFORMATETC f, LPSTGMEDIUM m, BOOL r) { (void)p;(void)f;(void)m;(void)r; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_ef(IDataObject FAR* p, DWORD d, LPENUMFORMATETC FAR* e)
{
    (void)p;
    if (d == DATADIR_GET) { g_efPos = 0; g_efRefs++; *e = &g_ef; return NOERROR; }
    *e = NULL; return ResultFromScode(E_NOTIMPL);
}
static HRESULT API_ do_da(IDataObject FAR* p, LPFORMATETC f, DWORD a, LPADVISESINK s, DWORD FAR* c) { (void)p;(void)f;(void)a;(void)s;(void)c; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_du(IDataObject FAR* p, DWORD c) { (void)p;(void)c; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_ed(IDataObject FAR* p, LPENUMSTATDATA FAR* e) { (void)p; *e = NULL; return ResultFromScode(E_NOTIMPL); }
static IDataObjectVtbl g_dov = { do_qi, do_ar, do_rl, do_get, do_ni, do_qgd, do_can, do_set, do_ef, do_da, do_du, do_ed };
static IDataObject g_do = { &g_dov };

/* ---- IDropSource (queries OleGetEnumFormatEtc during DoDragDrop) ---- */
static DWORD g_dsRefs = 1;
static DWORD g_oid = 0;
static PFN_GETEF g_pGetEf = NULL;
static HRESULT g_dragEfHr = 0xDEAD;
static UINT g_dragEfCf = 0;
static HRESULT g_dragSkipHr = 0xDEAD;
static HRESULT g_dragCloneHr = 0xDEAD;

static HRESULT API_ ds_qi(IDropSource FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r, &II_Unk, 16) == 0 || _fmemcmp(r, &II_DS, 16) == 0) { *pp = p; g_dsRefs++; return NOERROR; }
    *pp = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ ds_ar(IDropSource FAR* p) { (void)p; return ++g_dsRefs; }
static ULONG API_ ds_rl(IDropSource FAR* p) { (void)p; return --g_dsRefs; }
static HRESULT API_ ds_qcd(IDropSource FAR* p, BOOL fEsc, DWORD ks)
{
    LPENUMFORMATETC pe = NULL, pe2 = NULL;
    FORMATETC fe;
    ULONG n = 0;
    (void)p;(void)fEsc;(void)ks;
    if (g_pGetEf && g_oid) {
        g_dragEfHr = g_pGetEf(g_oid, &pe);
        if (g_dragEfHr == 0 && pe) {
            if (pe->lpVtbl->Next(pe, 1, &fe, &n) == 0 && n == 1)
                g_dragEfCf = fe.cfFormat;
            g_dragSkipHr = pe->lpVtbl->Skip(pe, 5);
            pe->lpVtbl->Reset(pe);
            g_dragCloneHr = pe->lpVtbl->Clone(pe, &pe2);
            if (pe2) pe2->lpVtbl->Release(pe2);
            pe->lpVtbl->Release(pe);
        }
    }
    return ResultFromScode(DRAGDROP_S_CANCEL);
}
static HRESULT API_ ds_gf(IDropSource FAR* p, DWORD eff) { (void)p;(void)eff; return ResultFromScode(DRAGDROP_S_USEDEFAULTCURSORS); }
static IDropSourceVtbl g_dsv = { ds_qi, ds_ar, ds_rl, ds_qcd, ds_gf };
static IDropSource g_ds = { &g_dsv };

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    HINSTANCE hOle2, hComp;
    PFN_DDWAIT pWait;
    PFN_DDLOOP pLoop;
    PFN_REMLOOKUP pRem;
    HWND hw;
    BOOL fEsc, fQuit;
    int x, y;
    DWORD ks, t0, dt, eff;
    MSG msg;
    BYTE shEntry[32];
    HRESULT hr;
    LPENUMFORMATETC pe;
    FORMATETC fe;
    ULONG n;
    UINT cfDO;
    (void)hPrev;(void)lpCmd;(void)nShow;

    SetMessageQueue(64);
    _lclose(_lcreat("C:\\P3_9394.LOG", 0));
    OleInitialize(NULL);

    hOle2 = GetModuleHandle("OLE2");
    hComp = GetModuleHandle("COMPOBJ");
    g_pGetEf = (PFN_GETEF)GetProcAddress(hOle2, MAKEINTRESOURCE(93));
    pLoop    = (PFN_DDLOOP)GetProcAddress(hOle2, MAKEINTRESOURCE(94));
    pWait    = (PFN_DDWAIT)GetProcAddress(hOle2, MAKEINTRESOURCE(167));
    pRem     = (PFN_REMLOOKUP)GetProcAddress(hComp, MAKEINTRESOURCE(97));

    hw = CreateWindow("STATIC", "", WS_POPUP, 0, 0, 10, 10, NULL, NULL, hInst, NULL);

    log_s("=== 1. Export 167: DoDragDropWaitMouseEsc ===\r\n");
    fEsc = 0; x = -1; y = -1; ks = 0;
    PostMessage(hw, WM_MOUSEMOVE, MK_LBUTTON | MK_CONTROL, MAKELPARAM(123, 45));
    pWait(&fEsc, &x, &y, &ks);
    log_fmt("  WaitMouse(MOUSEMOVE): fEsc=%d x=%d y=%d ks=%04lX\r\n", fEsc, x, y, ks);
    check("167 MOUSEMOVE -> fEsc=0 x=123 y=45 ks=0009", fEsc == 0 && x == 123 && y == 45 && (ks & 0x09) == 0x09);

    fEsc = 0; x = -1; y = -1; ks = 0;
    PostMessage(hw, WM_KEYDOWN, VK_ESCAPE, 0);
    pWait(&fEsc, &x, &y, &ks);
    log_fmt("  WaitMouse(VK_ESCAPE): fEsc=%d x=(VAR)%d y=(VAR)%d ks=%04lX\r\n", fEsc, x, y, ks);
    check("167 VK_ESCAPE -> fEsc=1", fEsc == 1);

    log_s("=== 2. Export 94: DoDragDropMessagesLoop ===\r\n");
    fEsc = 0; x = 0; y = 0; ks = 0;
    PostMessage(hw, WM_MOUSEMOVE, MK_LBUTTON | MK_SHIFT, MAKELPARAM(77, 88));
    fQuit = pLoop(&fEsc, &x, &y, &ks);
    log_fmt("  Loop(MOUSEMOVE): ret=%d fEsc=%d x=%d y=%d ks=%04lX\r\n", fQuit, fEsc, x, y, ks);
    check("94 MOUSEMOVE -> ret=0 x=77 y=88 ks=0005", fQuit == 0 && fEsc == 0 && x == 77 && y == 88 && (ks & 0x05) == 0x05);

    fEsc = 0;
    PostMessage(hw, WM_KEYDOWN, VK_ESCAPE, 0);
    fQuit = pLoop(&fEsc, &x, &y, &ks);
    log_fmt("  Loop(VK_ESCAPE): ret=%d fEsc=%d x=%d y=%d ks=%04lX\r\n", fQuit, fEsc, x, y, ks);
    check("94 VK_ESCAPE -> ret=0 fEsc=1 xy kept LBTN kept", fQuit == 0 && fEsc == 1 && x == 77 && y == 88 && (ks & MK_LBUTTON) == MK_LBUTTON);

    fEsc = 0;
    t0 = GetTickCount();
    fQuit = pLoop(&fEsc, &x, &y, &ks);
    dt = GetTickCount() - t0;
    log_fmt("  Loop(empty timeout): ret=%d dt=(VAR)%lu ms\r\n", fQuit, dt);
    check("94 empty queue -> ret=0 on timeout", fQuit == 0);

    PostQuitMessage(99);
    fQuit = pLoop(&fEsc, &x, &y, &ks);
    msg.wParam = 0;
    PeekMessage(&msg, NULL, WM_QUIT, WM_QUIT, PM_REMOVE);
    log_fmt("  Loop(WM_QUIT): ret=%d reposted wParam=%u\r\n", fQuit, msg.wParam);
    check("94 WM_QUIT -> ret=1 & reposts wParam=99", fQuit == 1 && msg.wParam == 99);

    log_s("=== 3. Export 93: OleGetEnumFormatEtc (drag & clip) ===\r\n");
    CoLockObjectExternal((LPUNKNOWN)&g_do, TRUE, FALSE);
    _fmemset(shEntry, 0, sizeof(shEntry));
    hr = pRem((LPUNKNOWN)&g_do, NULL, shEntry);
    if (hr == 0) {
        LPUNKNOWN pStub = *(LPUNKNOWN FAR*)(shEntry + 0x1C);
        g_oid = *(DWORD FAR*)(shEntry + 0x10);
        if (pStub) pStub->lpVtbl->Release(pStub);
    }
    log_fmt("  RemLookupSHUnk hr=%08lX oid=(VAR)%08lX\r\n", (DWORD)hr, g_oid);
    check("RemLookupSHUnk -> S_OK & nonzero OID", hr == 0 && g_oid != 0);

    /* Drag slot: populated by DoDragDrop, cleared on return */
    PostMessage(hw, WM_KEYDOWN, VK_ESCAPE, 0);
    eff = 0;
    hr = DoDragDrop(&g_do, &g_ds, DROPEFFECT_COPY, &eff);
    log_fmt("  In DoDragDrop: 93(oid)=%08lX cf=%u Skip(5)=%08lX Clone=%08lX\r\n",
            (DWORD)g_dragEfHr, g_dragEfCf, (DWORD)g_dragSkipHr, (DWORD)g_dragCloneHr);
    check("93 drag slot -> S_OK, CF_TEXT, Skip/Clone S_OK",
          g_dragEfHr == 0 && g_dragEfCf == CF_TEXT && g_dragSkipHr == 0 && g_dragCloneHr == 0);

    pe = (LPENUMFORMATETC)0x12345678L;
    hr = g_pGetEf(g_oid, &pe);
    log_fmt("  After DoDragDrop: 93(oid)=%08lX pe=%08lX\r\n", (DWORD)hr, (DWORD)pe);
    check("93 after DoDragDrop -> S_FALSE, out untouched", (DWORD)hr == 1UL && pe == (LPENUMFORMATETC)0x12345678L);

    /* Clipboard slot: populated on WM_RENDERFORMAT(DataObject), cleared on OleSetClipboard(NULL) */
    OleSetClipboard(&g_do);
    cfDO = RegisterClipboardFormat("DataObject");
    if (OpenClipboard(hw)) { GetClipboardData(cfDO); CloseClipboard(); }
    pe = NULL; n = 0; fe.cfFormat = 0;
    hr = g_pGetEf(g_oid, &pe);
    if (hr == 0 && pe) {
        pe->lpVtbl->Next(pe, 1, &fe, &n);
        pe->lpVtbl->Release(pe);
    }
    log_fmt("  In Clipboard: 93(oid)=%08lX cf=%u n=%lu\r\n", (DWORD)hr, fe.cfFormat, n);
    check("93 clipboard slot -> S_OK & CF_TEXT", hr == 0 && fe.cfFormat == CF_TEXT && n == 1);

    OleSetClipboard(NULL);
    hr = g_pGetEf(g_oid, &pe);
    log_fmt("  After OleSetClipboard(NULL): 93(oid)=%08lX\r\n", (DWORD)hr);
    check("93 after OleSetClipboard(NULL) -> S_FALSE", (DWORD)hr == 1UL);

    CoLockObjectExternal((LPUNKNOWN)&g_do, FALSE, TRUE);
    CoDisconnectObject((LPUNKNOWN)&g_do, 0);
    DestroyWindow(hw);
    log_fmt("  Final refs: do=%lu ef=%lu ds=%lu\r\n", g_doRefs, g_efRefs, g_dsRefs);
    check("Final do/ef/ds refs == 1", g_doRefs == 1 && g_efRefs == 1 && g_dsRefs == 1);

    OleUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
