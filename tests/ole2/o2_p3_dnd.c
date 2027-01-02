/* p3_src.c - Part 3 Drag & Drop source process.
   Launches p3_tgt.exe, tests SetDragDropCursor (15), runs two DoDragDrop loops
   whose mouse the source moves itself (drop, leave, Escape), logs every
   QueryContinueDrag and GiveFeedback call, signals p3_tgt to exit, and checks
   final refcounts of pDataObj and pDropSource.
   Build: wcl -q -ml -zw -bt=windows -l=windows p3_src.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

#define API_ STDMETHODCALLTYPE __loadds
typedef void (FAR PASCAL *PFN_SETDDCUR)(DWORD);

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P3_DND.LOG", OF_READWRITE | OF_SHARE_DENY_NONE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\P3_DND.LOG", 0);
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

static const GUID II_Unk = {0x0000L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_DO  = {0x010EL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_DS  = {0x0121L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

/* ---- Minimal IDataObject for drag ---- */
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
    if (f->cfFormat == CF_TEXT && (f->tymed & TYMED_HGLOBAL)) {
        m->tymed = TYMED_HGLOBAL;
        m->hGlobal = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, 16);
        lstrcpy(GlobalLock(m->hGlobal), "DRAG_PAYLOAD");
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
static HRESULT API_ do_ef(IDataObject FAR* p, DWORD d, LPENUMFORMATETC FAR* e) { (void)p;(void)d; *e=NULL; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_da(IDataObject FAR* p, LPFORMATETC f, DWORD a, LPADVISESINK s, DWORD FAR* c) { (void)p;(void)f;(void)a;(void)s;(void)c; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_du(IDataObject FAR* p, DWORD c) { (void)p;(void)c; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ do_ed(IDataObject FAR* p, LPENUMSTATDATA FAR* e) { (void)p; *e=NULL; return ResultFromScode(E_NOTIMPL); }
static IDataObjectVtbl g_dov = { do_qi, do_ar, do_rl, do_get, do_ni, do_qgd, do_can, do_set, do_ef, do_da, do_du, do_ed };
static IDataObject g_do = { &g_dov };

/* ---- IDropSource ---- */
static DWORD g_dsRefs = 1;
static int g_qcdCnt = 0, g_gfCnt = 0;
static HRESULT API_ ds_qi(IDropSource FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r, &II_Unk, 16) == 0 || _fmemcmp(r, &II_DS, 16) == 0) { *pp = p; g_dsRefs++; return NOERROR; }
    *pp = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ ds_ar(IDropSource FAR* p) { (void)p; return ++g_dsRefs; }
static ULONG API_ ds_rl(IDropSource FAR* p) { (void)p; return --g_dsRefs; }
static int g_dragStage = 0;
static DWORD g_since;
static int g_step;

/* Moves the pointer and tells the window that has the mouse, as USER does
   (the emulator's own mouse loses steps on a busy host). */
static void go(int x, int y)
{
    POINT p;
    p.x = x; p.y = y;
    SetCursorPos(x, y);
    ScreenToClient(GetCapture(), &p);
    PostMessage(GetCapture(), WM_MOUSEMOVE, MK_LBUTTON, MAKELONG(p.x, p.y));
}

/* The user's part, by time: to the target; then released there (1), off it and
   released (2), or Esc pressed (3). */
static HRESULT API_ ds_qcd(IDropSource FAR* p, BOOL fEsc, DWORD ks)
{
    (void)p; (void)ks;
    if (!g_qcdCnt++) { g_since = GetTickCount(); g_step = 0; }
    if (fEsc) {
        log_fmt("  [SRC] QueryContinueDrag(fEsc=1) -> CANCEL\r\n");
        return ResultFromScode(DRAGDROP_S_CANCEL);
    }
    if (GetTickCount() - g_since < 600) return NOERROR;
    g_since = GetTickCount();
    g_step++;
    if (g_step == 1) { go(240, 120); return NOERROR; }
    if (g_step == 2 && g_dragStage == 2) { go(10, 10); return NOERROR; }
    if (g_step == 2 && g_dragStage == 3) { PostMessage(GetCapture(), WM_KEYDOWN, VK_ESCAPE, 1L); return NOERROR; }
    log_fmt("  [SRC] QueryContinueDrag(fEsc=0) -> DROP\r\n");
    return ResultFromScode(DRAGDROP_S_DROP);
}
static HRESULT API_ ds_gf(IDropSource FAR* p, DWORD eff)
{
    (void)p;
    g_gfCnt++;
    if (g_gfCnt <= 3)
        log_fmt("  [SRC] GiveFeedback #%d eff=%lu -> USEDEFAULTCURSORS\r\n", g_gfCnt, eff);
    return ResultFromScode(DRAGDROP_S_USEDEFAULTCURSORS);
}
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

LRESULT CALLBACK __export src_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_LBUTTONDOWN && g_dragStage >= 1 && g_dragStage <= 3) {
        HRESULT hr;
        DWORD eff = (g_dragStage == 1) ? 0 : (g_dragStage == 2 ? 77 : 99);
        g_qcdCnt = 0; g_gfCnt = 0;
        hr = DoDragDrop(&g_do, &g_ds, DROPEFFECT_COPY | DROPEFFECT_MOVE, &eff);
        if (g_dragStage == 1) {
            log_fmt("  [SRC] DoDragDrop #1 hr=%08lX eff=%lu qcd=%d gf=%d\r\n", (DWORD)hr, eff, g_qcdCnt, g_gfCnt);
            check("DoDragDrop #1 -> DRAGDROP_S_DROP & COPY", (DWORD)hr == 0x00040100UL && eff == DROPEFFECT_COPY);
            g_dragStage = 2;
            log_s("=== 3. Cross-Process DoDragDrop #2 (LEAVE target) ===\r\n");
            PostMessage(hwnd, WM_LBUTTONDOWN, 0, 0);
        } else if (g_dragStage == 2) {
            log_fmt("  [SRC] DoDragDrop #2 (leave) hr=%08lX eff=%lu qcd=%d gf=%d\r\n", (DWORD)hr, eff, g_qcdCnt, g_gfCnt);
            check("DoDragDrop #2 (left target) -> DROP & eff=0", (DWORD)hr == 0x00040100UL && eff == DROPEFFECT_NONE);
            g_dragStage = 3;
            log_s("=== 4. Cross-Process DoDragDrop #3 (ESC CANCEL) ===\r\n");
            PostMessage(hwnd, WM_LBUTTONDOWN, 0, 0);
        } else if (g_dragStage == 3) {
            log_fmt("  [SRC] DoDragDrop #3 (esc) hr=%08lX eff=%lu qcd=%d gf=%d\r\n", (DWORD)hr, eff, g_qcdCnt, g_gfCnt);
            check("DoDragDrop #3 (Esc) -> DRAGDROP_S_CANCEL eff=0", (DWORD)hr == 0x00040101UL && eff == DROPEFFECT_NONE);
            g_dragStage = 4;
            PostQuitMessage(0);
        }
        return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    WNDCLASS wc;
    HRESULT hr;
    DWORD eff = 0;
    HWND hwndTgt, hwndSrc;
    HINSTANCE hOle2;
    PFN_SETDDCUR pSetCur;
    MSG msg;
    (void)hPrev;(void)lpCmd;(void)nShow;

    SetMessageQueue(96);
    _lclose(_lcreat("C:\\P3_DND.LOG", 0));
    OleInitialize(NULL);

    _fmemset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = src_wndproc;
    wc.hInstance = hInst;
    wc.lpszClassName = "P3DropSrc";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClass(&wc);

    hwndSrc = CreateWindow("P3DropSrc", "", WS_POPUP | WS_VISIBLE | WS_BORDER, 0, 0, 80, 80, NULL, NULL, hInst, NULL);
    SetWindowPos(hwndSrc, HWND_TOPMOST, 0, 0, 80, 80, SWP_SHOWWINDOW);
    UpdateWindow(hwndSrc);

    log_s("=== 1. Launch p3_tgt.exe & Test DoDragDrop Validation / SetDragDropCursor ===\r\n");
    WinExec("C:\\P3_TGT.EXE", SW_SHOWNOACTIVATE);
    wait_file("C:\\P3_TGT.RDY", 8000);
    SetActiveWindow(hwndSrc);
    SetFocus(hwndSrc);

    /* DoDragDrop invalid args */
    hr = DoDragDrop(NULL, &g_ds, DROPEFFECT_COPY, &eff);
    check("DoDragDrop(NULL data) -> E_INVALIDARG", (DWORD)hr == 0x80000003UL);
    hr = DoDragDrop(&g_do, NULL, DROPEFFECT_COPY, &eff);
    check("DoDragDrop(NULL source) -> E_INVALIDARG", (DWORD)hr == 0x80000003UL);
    hr = DoDragDrop(&g_do, &g_ds, DROPEFFECT_COPY, NULL);
    check("DoDragDrop(NULL pdwEffect) -> E_INVALIDARG", (DWORD)hr == 0x80000003UL);

    /* SetDragDropCursor (export 15) */
    hOle2 = GetModuleHandle("OLE2");
    pSetCur = (PFN_SETDDCUR)GetProcAddress(hOle2, MAKEINTRESOURCE(15));
    pSetCur(DROPEFFECT_NONE);
    pSetCur(DROPEFFECT_MOVE);
    pSetCur(DROPEFFECT_COPY);
    pSetCur(DROPEFFECT_LINK);
    pSetCur(DROPEFFECT_SCROLL | DROPEFFECT_NONE);
    check("SetDragDropCursor(15) runs for all effects", 1);

    SetCursorPos(10, 10);
    g_dragStage = 1;
    PostMessage(hwndSrc, WM_LBUTTONDOWN, 0, 0);
    log_s("=== 2. Cross-Process DoDragDrop #1 (DROP on p3_tgt) ===\r\n");
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    /* Tell p3_tgt to exit and wait */
    hwndTgt = FindWindow("P3DropTgt", NULL);
    if (hwndTgt) PostMessage(hwndTgt, WM_USER + 1, 0, 0);
    wait_file("C:\\P3_TGT.END", 5000);
    DestroyWindow(hwndSrc);

    CoDisconnectObject((LPUNKNOWN)&g_do, 0);
    log_fmt("  [SRC] Final refcounts: doRefs=%lu dsRefs=%lu\r\n", g_doRefs, g_dsRefs);
    check("Final doRefs==1 & dsRefs==1", g_doRefs == 1 && g_dsRefs == 1);

    OleUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
