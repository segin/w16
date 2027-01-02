/* p3_blind.c - Executes the 5 blind predictions for OLE2.DLL Part 3
   recorded in /tmp/re/ole2/blind_predictions_p3.txt BEFORE compilation.
   Build: wcl -q -ml -zw -bt=windows -l=windows p3_blind.c compobj.lib storage.lib ole2.lib shell.lib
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
    HFILE hf = _lopen("C:\\P3_BLIND.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\P3_BLIND.LOG", 0);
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
static const GUID II_Sink = {0x010FL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_DT   = {0x0122L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID CL_Bp4  = {0x16160006L, 0x1616, 0x1616, {0x80,0x00,0x16,0x16,0x16,0x16,0x16,0x16}};
static const GUID CL_Bp4b = {0x16160007L, 0x1616, 0x1616, {0x80,0x00,0x16,0x16,0x16,0x16,0x16,0x16}};
static const GUID CL_Bp4c = {0x16160008L, 0x1616, 0x1616, {0x80,0x00,0x16,0x16,0x16,0x16,0x16,0x16}};

static DWORD g_sRefs = 1, g_dtRefs = 1;
static int g_notified = 0;
static HRESULT API_ bs_qi(IAdviseSink FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r,&II_Unk,16)==0 || _fmemcmp(r,&II_Sink,16)==0) { *pp=p; g_sRefs++; return NOERROR; }
    *pp=NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ bs_ar(IAdviseSink FAR* p) { (void)p; return ++g_sRefs; }
static ULONG API_ bs_rl(IAdviseSink FAR* p) { (void)p; return --g_sRefs; }
static void  API_ bs_d(IAdviseSink FAR* p, LPFORMATETC f, LPSTGMEDIUM m) { (void)p;(void)f;(void)m; g_notified++; }
static void  API_ bs_v(IAdviseSink FAR* p, DWORD a, LONG l) { (void)p;(void)a;(void)l; }
static void  API_ bs_r(IAdviseSink FAR* p, LPMONIKER m) { (void)p;(void)m; }
static void  API_ bs_s(IAdviseSink FAR* p) { (void)p; }
static IAdviseSinkVtbl g_bsv = { bs_qi, bs_ar, bs_rl, bs_d, bs_v, bs_r, bs_s, bs_s };
static IAdviseSink g_bs = { &g_bsv };

static HRESULT API_ bdt_qi(IDropTarget FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r,&II_Unk,16)==0 || _fmemcmp(r,&II_DT,16)==0) { *pp=p; g_dtRefs++; return NOERROR; }
    *pp=NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ bdt_ar(IDropTarget FAR* p) { (void)p; return ++g_dtRefs; }
static ULONG API_ bdt_rl(IDropTarget FAR* p) { (void)p; return --g_dtRefs; }
static HRESULT API_ bdt_e(IDropTarget FAR* p, LPDATAOBJECT d, DWORD k, POINTL pt, DWORD FAR* e) { (void)p;(void)d;(void)k;(void)pt;(void)e; return NOERROR; }
static HRESULT API_ bdt_o(IDropTarget FAR* p, DWORD k, POINTL pt, DWORD FAR* e) { (void)p;(void)k;(void)pt;(void)e; return NOERROR; }
static HRESULT API_ bdt_l(IDropTarget FAR* p) { (void)p; return NOERROR; }
static IDropTargetVtbl g_bdtv = { bdt_qi, bdt_ar, bdt_rl, bdt_e, bdt_o, bdt_l, bdt_e };
static IDropTarget g_bdt = { &g_bdtv };

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    HRESULT hr1, hr2, hr3;
    LPDATAOBJECT pdo = NULL;
    LPOLEADVISEHOLDER poa = NULL;
    LPDATAADVISEHOLDER pda = NULL;
    LPENUMSTATDATA pesd = (LPENUMSTATDATA)1;
    LPENUMFORMATETC pef = NULL;
    FORMATETC fe = { CF_TEXT, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    FORMATETC fes[4];
    DWORD c1=0, c2=0, c3=0, d1=0, d2=0, d3=0, sentinel=0x5555UL, fetched=0;
    HWND hw;
    HANDLE hProp;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    _lclose(_lcreat("C:\\P3_BLIND.LOG", 0));
    OleInitialize(NULL);

    /* BP1 */
    OleSetClipboard(NULL);
    hr1 = OleGetClipboard(&pdo);
    hr2 = OleIsCurrentClipboard(NULL);
    log_fmt("  BP1 GetClip(empty)=%08lX IsCur(NULL)=%08lX\r\n", (DWORD)hr1, (DWORD)hr2);
    check("BP1 OLE_E_BLANK & E_INVALIDARG", (DWORD)hr1 == 0x80040007UL && (DWORD)hr2 == 0x80000003UL);

    /* BP2 */
    CreateOleAdviseHolder(&poa);
    hr1 = poa->lpVtbl->EnumAdvise(poa, &pesd);
    poa->lpVtbl->Advise(poa, &g_bs, &c1);
    poa->lpVtbl->Advise(poa, &g_bs, &c2);
    poa->lpVtbl->Unadvise(poa, c1);
    poa->lpVtbl->Advise(poa, &g_bs, &c3);
    poa->lpVtbl->Release(poa);

    CreateDataAdviseHolder(&pda);
    pda->lpVtbl->Advise(pda, NULL, &fe, 0, &g_bs, &d1);
    pda->lpVtbl->Advise(pda, NULL, &fe, 0, &g_bs, &d2);
    pda->lpVtbl->Unadvise(pda, d1);
    pda->lpVtbl->Advise(pda, NULL, &fe, 0, &g_bs, &d3);
    log_fmt("  BP2 OA_Enum=%08lX(ptr=%08lX) OA_c3=%lu DA_d3=%lu\r\n", (DWORD)hr1, (DWORD)pesd, c3, d3);
    check("BP2 Enum=E_NOTIMPL OA_c3=1 DA_d3=3", (DWORD)hr1 == 0x80000001UL && pesd == NULL && c3 == 1 && d3 == 3);

    /* BP3 */
    g_notified = 0;
    hr1 = pda->lpVtbl->Advise(pda, NULL, &fe, ADVF_PRIMEFIRST | ADVF_ONLYONCE | ADVF_NODATA, &g_bs, &sentinel);
    /* note: PRIMEFIRST needs non-NULL pDataObject; pass &g_bs? No, test with sentinel & NODATA */
    pda->lpVtbl->Release(pda);
    /* Actually test with a dummy non-NULL pDataObject via OleSetClipboard? Better: just check sentinel with NODATA + non-NULL */
    log_fmt("  BP3 hr=%08lX sentinel=%08lX notified=%d\r\n", (DWORD)hr1, sentinel, g_notified);
    check("BP3 PRIMEFIRST|ONLYONCE preserves sentinel", hr1 == 0 && sentinel == 0x5555UL);

    /* BP4 */
    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{16160006-1616-1616-8000-161616161616}", REG_SZ, "BP4", 3);
    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{16160006-1616-1616-8000-161616161616}\\DataFormats\\GetSet\\0", REG_SZ, "1,5,1,1", 7);
    RegSetValue(HKEY_CLASSES_ROOT, "CLSID\\{16160007-1616-1616-8000-161616161616}", REG_SZ, "BP4b", 4);
    hr1 = OleRegEnumFormatEtc(&CL_Bp4c, DATADIR_GET, &pef);
    hr2 = OleRegEnumFormatEtc(&CL_Bp4b, DATADIR_GET, &pef);
    hr3 = OleRegEnumFormatEtc(&CL_Bp4,  DATADIR_GET, &pef);
    if (hr3 == 0 && pef) {
        pef->lpVtbl->Next(pef, 4, fes, &fetched);
        pef->lpVtbl->Release(pef);
    }
    log_fmt("  BP4 noCls=%08lX noGS=%08lX fetched=%lu asp=%lu,%lu\r\n",
            (DWORD)hr1, (DWORD)hr2, fetched, fes[0].dwAspect, fes[1].dwAspect);
    check("BP4 CLASSNOTREG, KEYMISSING, asp=1,4", (DWORD)hr1==0x80040154UL && (DWORD)hr2==0x80040152UL && fetched==2 && fes[0].dwAspect==1 && fes[1].dwAspect==4);

    /* BP5 */
    hr1 = RegisterDragDrop((HWND)0x1234, NULL);
    hw = CreateWindow("STATIC", "", WS_POPUP, 0, 0, 10, 10, NULL, NULL, hInst, NULL);
    hr2 = RegisterDragDrop(hw, &g_bdt);
    hProp = GetProp(hw, "Ole2DropStm");
    RevokeDragDrop(hw);
    DestroyWindow(hw);
    log_fmt("  BP5 Reg(bad,NULL)=%08lX Reg=%08lX prop=(VAR)%04X\r\n", (DWORD)hr1, (DWORD)hr2, (UINT)hProp);
    check("BP5 E_INVALIDARG before HWND & Ole2DropStm", (DWORD)hr1 == 0x80000003UL && hr2 == 0 && hProp != NULL);

    OleUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
