#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

/* t11_cli.c: Full request + reply stream capture for all repaired calls,
   new reply codes (IEnumSTATSTG::Next full & short, IDataObject::GetData HGLOBAL,
   IDropTarget::DragOver IN/OUT, server-failed DestroyElement), and two blind
   reply predictions (IStream::Seek, ILockBytes::ReadAt).
   Logs the ENTIRE stream [00..cbData) for both request and reply, and verifies
   every returned value.
*/

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\T11_STM.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\T11_STM.LOG", 0);
    if (hf == HFILE_ERROR) return;
    _llseek(hf, 0, 2);
    _lwrite(hf, s, lstrlen(s));
    _lclose(hf);
}
static void log_fmt(LPCSTR fmt, ...)
{
    char buf[256];
    wvsprintf(buf, fmt, (LPCSTR)(&fmt + 1));
    log_s(buf);
}

static void log_hex_all(LPCSTR label, const BYTE FAR* p, DWORD cbData)
{
    static char line[128];
    DWORD i;
    int pos = 0;
    HFILE hf;
    DWORD lim = GetSelectorLimit(SELECTOROF(p));
    DWORD off = OFFSETOF(p);
    DWORD maxb = (lim >= off) ? (lim - off + 1) : 0;
    if (cbData > maxb) {
        log_fmt("  %s [00..%02lX) TRUNCATED to %lu (ptr=%04X:%04X lim=%04lX)\r\n",
                label, cbData, maxb, SELECTOROF(p), OFFSETOF(p), lim);
        cbData = maxb;
    } else {
        log_fmt("  %s [00..%02lX):", label, cbData);
    }
    hf = _lopen("C:\\T11_STM.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) return;
    _llseek(hf, 0, 2);
    for (i = 0; i < cbData; i++) {
        if ((i & 15) == 0) {
            if (pos > 0) { _lwrite(hf, line, pos); pos = 0; }
            pos = wsprintf(line, "\r\n    %04lX:", i);
        }
        pos += wsprintf(line + pos, " %02X", (UINT)p[i]);
    }
    if (pos > 0) _lwrite(hf, line, pos);
    _lwrite(hf, "\r\n", 2);
    _lclose(hf);
}

typedef BOOL (FAR PASCAL *PFN_REGMON)(HWND);
typedef BOOL (FAR PASCAL *PFN_REVMON)(HWND);
typedef void (FAR PASCAL *PFN_FREEMON)(WORD, DWORD);
static PFN_FREEMON g_pFreeMon = NULL;

static const GUID CLSID_T11     = {0xAA000011L, 0x1111, 0x2222, {0xAA,0xBB,0xCC,0xDD,0xEE,0xFF,0x11,0x01}};
static const GUID CLSID_T11_DAT = {0xAA000011L, 0x1111, 0x2222, {0xAA,0xBB,0xCC,0xDD,0xEE,0xFF,0x11,0x02}};
static const GUID CLSID_T11_DRP = {0xAA000011L, 0x1111, 0x2222, {0xAA,0xBB,0xCC,0xDD,0xEE,0xFF,0x11,0x03}};
static const GUID MY_IID_IUnk = {0x00000000L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_ICF  = {0x00000001L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_ILB  = {0x0000000AL, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IStg = {0x0000000BL, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IStm = {0x0000000CL, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IESt = {0x0000000DL, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IDat = {0x0000010EL, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IDrp = {0x00000122L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};

static int g_capture = 0;

LRESULT FAR PASCAL __export __loadds MonWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg >= WM_USER && msg <= WM_USER + 0x0F) {
        if (g_capture && lp && (msg == WM_USER || msg == WM_USER + 1 || msg == WM_USER + 3 || msg == WM_USER + 6 || msg == WM_USER + 0x0F)) {
            const BYTE FAR* pkt = (const BYTE FAR*)lp;
            DWORD cbData = *(DWORD FAR*)(pkt + 0x04);
            DWORD iMethod = *(DWORD FAR*)(pkt + 0x30);
            DWORD iid0 = *(DWORD FAR*)(pkt + 0x20);
            DWORD pktHr = *(DWORD FAR*)(pkt + 0x34);
            log_fmt("  [MON msg=%04X iid0=%08lX iMethod=%lu cbData=%lu (0x%lX) pktHr=%08lX]\r\n",
                    msg, iid0, iMethod, cbData, cbData, pktHr);
            log_hex_all((msg <= WM_USER + 2) ? "REQ" : "REP", pkt + 0x50, cbData);
        }
        if (g_pFreeMon) g_pFreeMon((WORD)msg, (DWORD)lp);
        return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

static void drain_mon(HWND hwndMon)
{
    MSG msg;
    while (PeekMessage(&msg, hwndMon, 0, 0, PM_REMOVE)) DispatchMessage(&msg);
}

static void free_ole_mem(LPVOID pv)
{
    LPMALLOC pm = NULL;
    if (!pv) return;
    if (CoGetMalloc(MEMCTX_TASK, &pm) == 0 && pm) {
        pm->lpVtbl->Free(pm, pv);
        pm->lpVtbl->Release(pm);
    }
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    WNDCLASS wc;
    HWND hwndMon;
    HMODULE hComp;
    PFN_REGMON pRegMon;
    PFN_REVMON pRevMon;
    IClassFactory FAR* pCF = NULL;
    IUnknown FAR* pUnk = NULL;
    IStream FAR* pStm = NULL;
    IStorage FAR* pStg = NULL;
    ILockBytes FAR* pLB = NULL;
    IEnumSTATSTG FAR* pEnum = NULL;
    IDataObject FAR* pData = NULL;
    IDropTarget FAR* pDrop = NULL;
    HRESULT hr;
    int fails = 0;

    (void)hPrev;(void)lpCmd;(void)nShow;
    _lcreat("C:\\T11_STM.LOG", 0);

    OleInitialize(NULL);
    hComp = GetModuleHandle("COMPOBJ");
    pRegMon = (PFN_REGMON)GetProcAddress(hComp, MAKEINTRESOURCE(90));
    pRevMon = (PFN_REVMON)GetProcAddress(hComp, MAKEINTRESOURCE(91));
    g_pFreeMon = (PFN_FREEMON)GetProcAddress(hComp, MAKEINTRESOURCE(96));

    _fmemset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = MonWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = "T11MonCls";
    RegisterClass(&wc);
    hwndMon = CreateWindow("T11MonCls", "", 0, 0, 0, 0, 0, NULL, NULL, hInst, NULL);
    log_fmt("RegMon=%d hwndMon=%04X\r\n", pRegMon(hwndMon), (UINT)hwndMon);

    hr = CoGetClassObject(&CLSID_T11, CLSCTX_LOCAL_SERVER, NULL, &MY_IID_ICF, (LPVOID FAR*)&pCF);
    drain_mon(hwndMon);
    log_fmt("CoGetClassObject=%08lX\r\n", hr);
    if (!pCF) goto cleanup;

    /* Obtain the multi-interface remote object and QI all interfaces */
    hr = pCF->lpVtbl->CreateInstance(pCF, NULL, &MY_IID_IUnk, (LPVOID FAR*)&pUnk);
    drain_mon(hwndMon);
    log_fmt("CreateInstance(IUnk)=%08lX pUnk=%08lX\r\n", hr, (DWORD)pUnk);
    if (!pUnk) goto cleanup;

    hr = pUnk->lpVtbl->QueryInterface(pUnk, &MY_IID_IStm, (LPVOID FAR*)&pStm);
    drain_mon(hwndMon);
    log_fmt("QI IStm=%08lX pStm=%08lX\r\n", hr, (DWORD)pStm);
    hr = pUnk->lpVtbl->QueryInterface(pUnk, &MY_IID_IStg, (LPVOID FAR*)&pStg);
    drain_mon(hwndMon);
    log_fmt("QI IStg=%08lX pStg=%08lX\r\n", hr, (DWORD)pStg);
    hr = pUnk->lpVtbl->QueryInterface(pUnk, &MY_IID_ILB,  (LPVOID FAR*)&pLB);
    drain_mon(hwndMon);
    log_fmt("QI ILB=%08lX pLB=%08lX\r\n", hr, (DWORD)pLB);
    hr = CoCreateInstance(&CLSID_T11_DAT, NULL, CLSCTX_LOCAL_SERVER, &MY_IID_IDat, (LPVOID FAR*)&pData);
    drain_mon(hwndMon);
    log_fmt("Create IData=%08lX pData=%08lX\r\n", hr, (DWORD)pData);
    hr = CoCreateInstance(&CLSID_T11_DRP, NULL, CLSCTX_LOCAL_SERVER, &MY_IID_IDrp, (LPVOID FAR*)&pDrop);
    drain_mon(hwndMon);
    log_fmt("Create IDrop=%08lX pDrop=%08lX\r\n", hr, (DWORD)pDrop);

    /* 1. IStream::Read("ABCDE", 5) */
    if (pStm) {
        char buf[16]; ULONG cb = 0; int ok;
        _fmemset(buf, 0, sizeof(buf));
        log_s("=== 1. IStream::Read(buf, 5, &cb) ===\r\n");
        g_capture = 1;
        hr = pStm->lpVtbl->Read(pStm, buf, 5, &cb);
        drain_mon(hwndMon);
        g_capture = 0;
        ok = (hr == 0 && cb == 5 && _fmemcmp(buf, "ABCDE", 5) == 0);
        if (!ok) fails++;
        log_fmt("  RESULT hr=%08lX cb=%lu data=%.5s CHECK=%s\r\n", hr, cb, (LPSTR)buf, ok ? "PASS" : "FAIL");
    }

    /* 2. IStream::Write("HELLO", 5) */
    if (pStm) {
        ULONG cb = 0; int ok;
        log_s("=== 2. IStream::Write(\"HELLO\", 5, &cb) ===\r\n");
        g_capture = 1;
        hr = pStm->lpVtbl->Write(pStm, "HELLO", 5, &cb);
        drain_mon(hwndMon);
        g_capture = 0;
        ok = (hr == 0 && cb == 5);
        if (!ok) fails++;
        log_fmt("  RESULT hr=%08lX cb=%lu CHECK=%s\r\n", hr, cb, ok ? "PASS" : "FAIL");
    }

    /* 3. BLIND REPLY B1_REP: IStream::Seek(0x12, STREAM_SEEK_CUR, &np) -> 0x0A + 0x12 = 0x1C */
    if (pStm) {
        LARGE_INTEGER mv; ULARGE_INTEGER np; int ok;
        mv.LowPart = 0x12UL; mv.HighPart = 0;
        np.LowPart = 0; np.HighPart = 0;
        log_s("=== 3. [B1_REP] IStream::Seek(0x12, STREAM_SEEK_CUR, &np) ===\r\n");
        g_capture = 1;
        hr = pStm->lpVtbl->Seek(pStm, mv, STREAM_SEEK_CUR, &np);
        drain_mon(hwndMon);
        g_capture = 0;
        ok = (hr == 0 && np.LowPart == 0x1CUL && np.HighPart == 0);
        if (!ok) fails++;
        log_fmt("  RESULT hr=%08lX newPos=0x%lX CHECK=%s\r\n", hr, np.LowPart, ok ? "PASS" : "FAIL");
    }

    /* 4. IStream::Stat(&stat, STATFLAG_DEFAULT) */
    if (pStm) {
        STATSTG stat; int ok;
        _fmemset(&stat, 0, sizeof(stat));
        log_s("=== 4. IStream::Stat(&stat, STATFLAG_DEFAULT) ===\r\n");
        g_capture = 1;
        hr = pStm->lpVtbl->Stat(pStm, &stat, STATFLAG_DEFAULT);
        drain_mon(hwndMon);
        g_capture = 0;
        ok = (hr == 0 && stat.pwcsName && lstrcmp(stat.pwcsName, "MYSTM") == 0 && stat.type == 2 && stat.cbSize.LowPart == 0x1234UL);
        if (!ok) fails++;
        log_fmt("  RESULT hr=%08lX name=%s type=%lu sz=0x%lX CHECK=%s\r\n",
                hr, stat.pwcsName ? stat.pwcsName : "(null)", stat.type, stat.cbSize.LowPart, ok ? "PASS" : "FAIL");
        free_ole_mem(stat.pwcsName);
    }

    /* 5. IStorage::OpenStream("DATA", ...) + Read("SUB42") through returned IStream */
    if (pStg) {
        IStream FAR* pSub = NULL; char sbuf[16]; ULONG cb = 0; int ok, ok2;
        log_s("=== 5. IStorage::OpenStream(\"DATA\", NULL, 0x10, 0, &pSub) ===\r\n");
        g_capture = 1;
        hr = pStg->lpVtbl->OpenStream(pStg, "DATA", NULL, 0x10UL, 0UL, &pSub);
        drain_mon(hwndMon);
        g_capture = 0;
        ok = (hr == 0 && pSub != NULL);
        if (!ok) fails++;
        log_fmt("  RESULT hr=%08lX pSub=%08lX CHECK=%s\r\n", hr, (DWORD)pSub, ok ? "PASS" : "FAIL");
        if (pSub) {
            _fmemset(sbuf, 0, sizeof(sbuf));
            log_s("=== 5b. pSub->Read(sbuf, 5, &cb) ===\r\n");
            g_capture = 1;
            hr = pSub->lpVtbl->Read(pSub, sbuf, 5, &cb);
            drain_mon(hwndMon);
            g_capture = 0;
            ok2 = (hr == 0 && cb == 5 && _fmemcmp(sbuf, "SUB42", 5) == 0);
            if (!ok2) fails++;
            log_fmt("  RESULT hr=%08lX cb=%lu data=%.5s CHECK=%s\r\n", hr, cb, (LPSTR)sbuf, ok2 ? "PASS" : "FAIL");
            pSub->lpVtbl->Release(pSub);
            drain_mon(hwndMon);
        }
    }

    /* 6. IStorage::DestroyElement("SUB1") (succeeds) */
    if (pStg) {
        int ok;
        log_s("=== 6. IStorage::DestroyElement(\"SUB1\") [OK] ===\r\n");
        g_capture = 1;
        hr = pStg->lpVtbl->DestroyElement(pStg, "SUB1");
        drain_mon(hwndMon);
        g_capture = 0;
        ok = (hr == 0);
        if (!ok) fails++;
        log_fmt("  RESULT hr=%08lX CHECK=%s\r\n", hr, ok ? "PASS" : "FAIL");
    }

    /* 7. BLIND REPLY B2_REP: ILockBytes::ReadAt(0x20, buf, 4, &cb) -> "WXYZ", 4 */
    if (pLB) {
        ULARGE_INTEGER off; char buf[16]; ULONG cb = 0; int ok;
        off.LowPart = 0x20UL; off.HighPart = 0;
        _fmemset(buf, 0, sizeof(buf));
        log_s("=== 7. [B2_REP] ILockBytes::ReadAt(0x20, buf, 4, &cb) ===\r\n");
        g_capture = 1;
        hr = pLB->lpVtbl->ReadAt(pLB, off, buf, 4, &cb);
        drain_mon(hwndMon);
        g_capture = 0;
        ok = (hr == 0 && cb == 4 && _fmemcmp(buf, "WXYZ", 4) == 0);
        if (!ok) fails++;
        log_fmt("  RESULT hr=%08lX cb=%lu data=%.4s CHECK=%s\r\n", hr, cb, (LPSTR)buf, ok ? "PASS" : "FAIL");
    }

    /* 8. IEnumSTATSTG::Next (2 of 3 -> S_OK, then 3 requested with 1 left -> S_FALSE) */
    if (pStg) {
        hr = pStg->lpVtbl->EnumElements(pStg, 0, NULL, 0, &pEnum);
        drain_mon(hwndMon);
        log_fmt("EnumElements=%08lX pEnum=%08lX\r\n", hr, (DWORD)pEnum);
        if (pEnum) {
            STATSTG arr[3]; ULONG fetched = 0; int ok;
            _fmemset(arr, 0, sizeof(arr));
            log_s("=== 8a. IEnumSTATSTG::Next(2, arr, &fetched) [several] ===\r\n");
            g_capture = 1;
            hr = pEnum->lpVtbl->Next(pEnum, 2, arr, &fetched);
            drain_mon(hwndMon);
            g_capture = 0;
            ok = (hr == 0 && fetched == 2 &&
                  arr[0].pwcsName && lstrcmp(arr[0].pwcsName, "EL0") == 0 && arr[0].cbSize.LowPart == 0x111UL &&
                  arr[1].pwcsName && lstrcmp(arr[1].pwcsName, "EL1") == 0 && arr[1].cbSize.LowPart == 0x222UL);
            if (!ok) fails++;
            log_fmt("  RESULT hr=%08lX fetched=%lu [0]=%s/0x%lX [1]=%s/0x%lX CHECK=%s\r\n",
                    hr, fetched,
                    arr[0].pwcsName ? arr[0].pwcsName : "(null)", arr[0].cbSize.LowPart,
                    arr[1].pwcsName ? arr[1].pwcsName : "(null)", arr[1].cbSize.LowPart,
                    ok ? "PASS" : "FAIL");
            free_ole_mem(arr[0].pwcsName);
            free_ole_mem(arr[1].pwcsName);

            _fmemset(arr, 0, sizeof(arr));
            fetched = 99;
            log_s("=== 8b. IEnumSTATSTG::Next(3, arr, &fetched) [fewer: 1 of 3] ===\r\n");
            g_capture = 1;
            hr = pEnum->lpVtbl->Next(pEnum, 3, arr, &fetched);
            drain_mon(hwndMon);
            g_capture = 0;
            ok = (hr == ResultFromScode(S_FALSE) && fetched == 1 &&
                  arr[0].pwcsName && lstrcmp(arr[0].pwcsName, "EL2") == 0 && arr[0].type == 1 && arr[0].cbSize.LowPart == 0x333UL);
            if (!ok) fails++;
            log_fmt("  RESULT hr=%08lX fetched=%lu [0]=%s/t=%lu/0x%lX CHECK=%s\r\n",
                    hr, fetched,
                    arr[0].pwcsName ? arr[0].pwcsName : "(null)", arr[0].type, arr[0].cbSize.LowPart,
                    ok ? "PASS" : "FAIL");
            free_ole_mem(arr[0].pwcsName);
        }
    }

    /* 9. IDataObject::GetData(&fmt, &med) with TYMED_HGLOBAL */
    if (pData) {
        FORMATETC fmt; STGMEDIUM med; LPSTR ps = NULL; int ok = 0;
        _fmemset(&fmt, 0, sizeof(fmt));
        fmt.cfFormat = CF_TEXT;
        fmt.dwAspect = DVASPECT_CONTENT;
        fmt.lindex = -1L;
        fmt.tymed = TYMED_HGLOBAL;
        _fmemset(&med, 0, sizeof(med));
        log_s("=== 9. IDataObject::GetData(CF_TEXT, TYMED_HGLOBAL) ===\r\n");
        g_capture = 1;
        hr = pData->lpVtbl->GetData(pData, &fmt, &med);
        drain_mon(hwndMon);
        g_capture = 0;
        if (hr == 0 && med.tymed == TYMED_HGLOBAL && med.hGlobal) {
            ps = (LPSTR)GlobalLock(med.hGlobal);
            if (ps && lstrcmp(ps, "HGLOB_OK") == 0) ok = 1;
            log_fmt("  RESULT hr=%08lX tymed=%lu hGlobal=%04X text=%s CHECK=%s\r\n",
                    hr, med.tymed, (UINT)med.hGlobal, ps ? ps : "(null)", ok ? "PASS" : "FAIL");
            GlobalUnlock(med.hGlobal);
            GlobalFree(med.hGlobal);
        } else {
            log_fmt("  RESULT hr=%08lX tymed=%lu hGlobal=%04X CHECK=FAIL\r\n", hr, med.tymed, (UINT)med.hGlobal);
        }
        if (!ok) fails++;
    }

    /* 10. IDropTarget::DragOver (IN/OUT DWORD* pdwEffect: 0x07 -> 0x02) */
    if (pDrop) {
        POINTL pt; DWORD eff = 0x07UL; int ok;
        pt.x = 0x11L; pt.y = 0x22L;
        log_s("=== 10. IDropTarget::DragOver(0x09, {0x11,0x22}, &eff=0x07->0x02) [IN/OUT] ===\r\n");
        g_capture = 1;
        hr = pDrop->lpVtbl->DragOver(pDrop, 0x09UL, pt, &eff);
        drain_mon(hwndMon);
        g_capture = 0;
        ok = (hr == 0 && eff == 0x02UL);
        if (!ok) fails++;
        log_fmt("  RESULT hr=%08lX eff=0x%lX CHECK=%s\r\n", hr, eff, ok ? "PASS" : "FAIL");
    }

    /* 11. Server-failed call: IStorage::DestroyElement("NOPE") -> STG_E_FILENOTFOUND (80030002) */
    if (pStg) {
        int ok;
        log_s("=== 11. IStorage::DestroyElement(\"NOPE\") [SERVER FAIL] ===\r\n");
        g_capture = 1;
        hr = pStg->lpVtbl->DestroyElement(pStg, "NOPE");
        drain_mon(hwndMon);
        g_capture = 0;
        ok = (hr == STG_E_FILENOTFOUND);
        if (!ok) fails++;
        log_fmt("  RESULT hr=%08lX CHECK=%s\r\n", hr, ok ? "PASS" : "FAIL");
    }

    pCF->lpVtbl->LockServer(pCF, FALSE);
    drain_mon(hwndMon);

cleanup:
    if (pDrop) pDrop->lpVtbl->Release(pDrop);
    if (pData) pData->lpVtbl->Release(pData);
    if (pEnum) pEnum->lpVtbl->Release(pEnum);
    if (pLB)   pLB->lpVtbl->Release(pLB);
    if (pStg)  pStg->lpVtbl->Release(pStg);
    if (pStm)  pStm->lpVtbl->Release(pStm);
    if (pUnk)  pUnk->lpVtbl->Release(pUnk);
    if (pCF)   pCF->lpVtbl->Release(pCF);
    pRevMon(hwndMon);
    DestroyWindow(hwndMon);
    OleUninitialize();
    log_fmt("SUMMARY fails=%d\r\nDONE\r\n", fails);
    return 0;
}
