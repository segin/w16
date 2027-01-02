/* p3_hold.c - Helper process for p3_extra.c:
   Mode "HOLD": creates window, opens clipboard and holds it open until WM_USER+1.
   Mode "EXIT": OleInitialize, OleSetClipboard(&obj), OleUninitialize WITHOUT Flush!
   Build: wcl -q -ml -zw -bt=windows -l=windows p3_hold.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

#define API_ STDMETHODCALLTYPE __loadds
static const GUID II_Unk = {0x0000L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_DO  = {0x010EL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

static DWORD g_refs = 1;
static HRESULT API_ hd_qi(IDataObject FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r,&II_Unk,16)==0 || _fmemcmp(r,&II_DO,16)==0) { *pp=p; g_refs++; return NOERROR; }
    *pp=NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ hd_ar(IDataObject FAR* p) { (void)p; return ++g_refs; }
static ULONG API_ hd_rl(IDataObject FAR* p) { (void)p; return --g_refs; }
static HRESULT API_ hd_get(IDataObject FAR* p, LPFORMATETC f, LPSTGMEDIUM m)
{
    (void)p;
    if (f->cfFormat == CF_TEXT) {
        m->tymed = TYMED_HGLOBAL;
        m->hGlobal = GlobalAlloc(GMEM_MOVEABLE|GMEM_DDESHARE, 8);
        lstrcpy(GlobalLock(m->hGlobal), "EXIT");
        GlobalUnlock(m->hGlobal);
        m->pUnkForRelease = NULL;
        return NOERROR;
    }
    return ResultFromScode(DATA_E_FORMATETC);
}
static HRESULT API_ hd_ni(IDataObject FAR* p, LPFORMATETC f, LPSTGMEDIUM m) { (void)p;(void)f;(void)m; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ hd_qgd(IDataObject FAR* p, LPFORMATETC f) { (void)p; return f->cfFormat == CF_TEXT ? NOERROR : ResultFromScode(DATA_E_FORMATETC); }
static HRESULT API_ hd_can(IDataObject FAR* p, LPFORMATETC f, LPFORMATETC o) { (void)p; *o=*f; return NOERROR; }
static HRESULT API_ hd_set(IDataObject FAR* p, LPFORMATETC f, LPSTGMEDIUM m, BOOL r) { (void)p;(void)f;(void)m;(void)r; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ hd_ef(IDataObject FAR* p, DWORD d, LPENUMFORMATETC FAR* e) { (void)p;(void)d; *e=NULL; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ hd_da(IDataObject FAR* p, LPFORMATETC f, DWORD a, LPADVISESINK s, DWORD FAR* c) { (void)p;(void)f;(void)a;(void)s;(void)c; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ hd_du(IDataObject FAR* p, DWORD c) { (void)p;(void)c; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ hd_ed(IDataObject FAR* p, LPENUMSTATDATA FAR* e) { (void)p; *e=NULL; return ResultFromScode(E_NOTIMPL); }
static IDataObjectVtbl g_hdv = { hd_qi, hd_ar, hd_rl, hd_get, hd_ni, hd_qgd, hd_can, hd_set, hd_ef, hd_da, hd_du, hd_ed };
static IDataObject g_hd = { &g_hdv };

LRESULT CALLBACK __export hold_wndproc(HWND hw, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_USER + 1) { CloseClipboard(); PostQuitMessage(0); return 0; }
    return DefWindowProc(hw, m, wp, lp);
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    WNDCLASS wc;
    HWND hw;
    MSG msg;
    (void)hPrev;(void)nShow;

    if (lpCmd && lpCmd[0] == 'E') {
        /* Mode EXIT: put object on clipboard, OleUninitialize WITHOUT Flush */
        OleInitialize(NULL);
        OleSetClipboard(&g_hd);
        OleUninitialize();
        _lclose(_lcreat("C:\\P3_EXIT.OK", 0));
        return 0;
    }

    /* Mode HOLD: create window (also used for cross-task RegisterDragDrop test) and hold clipboard open */
    _fmemset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = hold_wndproc;
    wc.hInstance = hInst;
    wc.lpszClassName = "P3HoldWnd";
    RegisterClass(&wc);
    hw = CreateWindow("P3HoldWnd", "Hold", WS_POPUP, 0, 0, 10, 10, NULL, NULL, hInst, NULL);
    OpenClipboard(hw);
    _lclose(_lcreat("C:\\P3_HOLD.RDY", 0));
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    DestroyWindow(hw);
    _lclose(_lcreat("C:\\P3_HOLD.END", 0));
    return 0;
}
