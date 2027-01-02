/* p3_tgt.c - Part 3 Drag & Drop target process.
   Creates a visible window at (100,100)-(400,300), tests RegisterDragDrop and
   RevokeDragDrop error cases & "Ole2DropStm" property, registers IDropTarget,
   logs DragEnter/DragOver/DragLeave/Drop (including cross-task GetData inside Drop)
   to shared C:\P3_DND.LOG, and exits cleanly when signaled.
   Build: wcl -q -ml -zw -bt=windows -l=windows p3_tgt.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

#define API_ STDMETHODCALLTYPE __loadds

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

static const GUID II_Unk = {0x0000L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_DT  = {0x0122L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

static DWORD g_dtRefs = 1;
static int g_overCnt = 0;

static HRESULT API_ dt_qi(IDropTarget FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r, &II_Unk, 16) == 0 || _fmemcmp(r, &II_DT, 16) == 0) { *pp = p; g_dtRefs++; return NOERROR; }
    *pp = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ dt_ar(IDropTarget FAR* p) { (void)p; return ++g_dtRefs; }
static ULONG API_ dt_rl(IDropTarget FAR* p) { (void)p; return --g_dtRefs; }
static HRESULT API_ dt_enter(IDropTarget FAR* p, LPDATAOBJECT pdo, DWORD ks, POINTL pt, DWORD FAR* peff)
{
    (void)p;(void)pdo;
    g_overCnt = 0;
    log_fmt("  [TGT] DragEnter ks=%04lX pt=(%ld,%ld) inEff=%lu\r\n", ks, pt.x, pt.y, *peff);
    *peff = (*peff & DROPEFFECT_COPY) ? DROPEFFECT_COPY : DROPEFFECT_MOVE;
    return NOERROR;
}
static HRESULT API_ dt_over(IDropTarget FAR* p, DWORD ks, POINTL pt, DWORD FAR* peff)
{
    (void)p;
    g_overCnt++;
    if (g_overCnt <= 2)
        log_fmt("  [TGT] DragOver #%d ks=%04lX pt=(%ld,%ld) inEff=%lu\r\n", g_overCnt, ks, pt.x, pt.y, *peff);
    *peff = (ks & MK_CONTROL) ? DROPEFFECT_COPY : DROPEFFECT_MOVE;
    return NOERROR;
}
static HRESULT API_ dt_leave(IDropTarget FAR* p)
{
    (void)p;
    log_fmt("  [TGT] DragLeave (after %d DragOver calls)\r\n", g_overCnt);
    return NOERROR;
}
static HRESULT API_ dt_drop(IDropTarget FAR* p, LPDATAOBJECT pdo, DWORD ks, POINTL pt, DWORD FAR* peff)
{
    FORMATETC fe = { CF_TEXT, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM med;
    HRESULT hr;
    (void)p;
    med.tymed = 0;
    hr = pdo->lpVtbl->GetData(pdo, &fe, &med);
    if (hr == 0 && med.tymed == TYMED_HGLOBAL) {
        log_fmt("  [TGT] Drop ks=%04lX pt=(%ld,%ld) GetData='%s'\r\n", ks, pt.x, pt.y, (LPSTR)GlobalLock(med.hGlobal));
        GlobalUnlock(med.hGlobal);
        GlobalFree(med.hGlobal);
    } else {
        log_fmt("  [TGT] Drop ks=%04lX pt=(%ld,%ld) GetData hr=%08lX\r\n", ks, pt.x, pt.y, (DWORD)hr);
    }
    *peff = DROPEFFECT_COPY;
    return NOERROR;
}
static IDropTargetVtbl g_dtv = { dt_qi, dt_ar, dt_rl, dt_enter, dt_over, dt_leave, dt_drop };
static IDropTarget g_dt = { &g_dtv };

LRESULT CALLBACK __export tgt_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_USER + 1) { PostQuitMessage(0); return 0; }
    return DefWindowProc(hwnd, msg, wp, lp);
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    WNDCLASS wc;
    HWND hwnd;
    MSG msg;
    HRESULT hr1, hr2, hr3, hr4, hr5, hr6;
    HANDLE hProp;
    (void)hPrev;(void)lpCmd;(void)nShow;

    SetMessageQueue(96);
    OleInitialize(NULL);

    _fmemset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = tgt_wndproc;
    wc.hInstance = hInst;
    wc.lpszClassName = "P3DropTgt";
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    RegisterClass(&wc);

    hwnd = CreateWindow("P3DropTgt", "P3 Target", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                        100, 0, 350, 300, NULL, NULL, hInst, NULL);
    SetWindowPos(hwnd, HWND_TOPMOST, 100, 0, 350, 300, SWP_SHOWWINDOW | SWP_NOACTIVATE);
    UpdateWindow(hwnd);

    /* RegisterDragDrop / RevokeDragDrop validation table */
    hr1 = RegisterDragDrop(hwnd, NULL);
    hr2 = RegisterDragDrop((HWND)0x1234, &g_dt);
    hr3 = RevokeDragDrop(hwnd);
    hr4 = RevokeDragDrop((HWND)0x1234);
    hr5 = RegisterDragDrop(hwnd, &g_dt);
    hr6 = RegisterDragDrop(hwnd, &g_dt); /* duplicate */
    hProp = GetProp(hwnd, "Ole2DropStm");
    log_fmt("  [TGT] hwnd=%04X Reg(NULL)=%08lX Reg(badHwnd)=%08lX Rev(unreg)=%08lX Rev(bad)=%08lX Reg=%08lX RegDup=%08lX prop=(VAR)%04X dtRefs=%lu\r\n",
            (UINT)hwnd, (DWORD)hr1, (DWORD)hr2, (DWORD)hr3, (DWORD)hr4, (DWORD)hr5, (DWORD)hr6, (UINT)hProp, g_dtRefs);
    /* Lock g_dt externally so COMPOBJ keeps the stub connected across multiple drags */
    CoLockObjectExternal((LPUNKNOWN)&g_dt, TRUE, FALSE);

    _lclose(_lcreat("C:\\P3_TGT.RDY", 0));

    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    CoLockObjectExternal((LPUNKNOWN)&g_dt, FALSE, TRUE);
    hr1 = RevokeDragDrop(hwnd);
    CoDisconnectObject((LPUNKNOWN)&g_dt, 0);
    log_fmt("  [TGT] Revoke=%08lX final dtRefs=%lu\r\n", (DWORD)hr1, g_dtRefs);
    DestroyWindow(hwnd);
    OleUninitialize();
    _lclose(_lcreat("C:\\P3_TGT.END", 0));
    return 0;
}
