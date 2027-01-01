#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

/* t11_srv.c: LocalServer implementing a single standard-marshalled COM object
   (no IMarshal -> uses COMPOBJ standard marshalling + OLE2PROX.DLL LRPC!)
   exposing IUnknown, IStream, IStorage, ILockBytes, IEnumSTATSTG, IDataObject,
   and IDropTarget, plus a separate sub-IStream returned by IStorage::OpenStream.
*/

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

static int guid_eq(const GUID FAR* a, const GUID FAR* b)
{
    const BYTE FAR* pa = (const BYTE FAR*)a;
    const BYTE FAR* pb = (const BYTE FAR*)b;
    int i;
    for (i = 0; i < 16; i++) if (pa[i] != pb[i]) return 0;
    return 1;
}

static LPSTR alloc_ole_str(LPCSTR src)
{
    LPMALLOC pm = NULL;
    LPSTR p = NULL;
    if (CoGetMalloc(MEMCTX_TASK, &pm) == 0 && pm) {
        p = (LPSTR)pm->lpVtbl->Alloc(pm, lstrlen(src) + 1);
        if (p) lstrcpy(p, src);
        pm->lpVtbl->Release(pm);
    }
    return p;
}

/* ---------- Sub-stream returned by IStorage::OpenStream("DATA") ---------- */
static DWORD g_subRef = 1;
static ULONG g_subPos = 0;
static const char g_subData[6] = "SUB42";

static HRESULT STDMETHODCALLTYPE __loadds sub_qi(IStream FAR* p, REFIID r, LPVOID FAR* ppv)
{
    if (guid_eq(r, &MY_IID_IUnk) || guid_eq(r, &MY_IID_IStm)) { g_subRef++; *ppv = p; return 0; }
    *ppv = NULL; return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE __loadds sub_ar(IStream FAR* p) { (void)p; return ++g_subRef; }
static ULONG STDMETHODCALLTYPE __loadds sub_rl(IStream FAR* p) { (void)p; return --g_subRef; }
static HRESULT STDMETHODCALLTYPE __loadds sub_read(IStream FAR* p, void HUGEP* pv, ULONG cb, ULONG FAR* pcbRead)
{
    ULONG n = (g_subPos < 5) ? (5 - g_subPos) : 0;
    (void)p;
    if (n > cb) n = cb;
    if (n) _fmemcpy((void FAR*)pv, g_subData + g_subPos, (UINT)n);
    g_subPos += n;
    if (pcbRead) *pcbRead = n;
    return 0;
}
static HRESULT STDMETHODCALLTYPE __loadds sub_notimpl(IStream FAR* p) { (void)p; return E_NOTIMPL; }
static IStreamVtbl g_subVtbl = {
    sub_qi, sub_ar, sub_rl, sub_read,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, const void HUGEP*, ULONG, ULONG FAR*))sub_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, LARGE_INTEGER, DWORD, ULARGE_INTEGER FAR*))sub_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, ULARGE_INTEGER))sub_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, IStream FAR*, ULARGE_INTEGER, ULARGE_INTEGER FAR*, ULARGE_INTEGER FAR*))sub_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, DWORD))sub_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*))sub_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, ULARGE_INTEGER, ULARGE_INTEGER, DWORD))sub_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, ULARGE_INTEGER, ULARGE_INTEGER, DWORD))sub_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, STATSTG FAR*, DWORD))sub_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, IStream FAR* FAR*))sub_notimpl
};
static IStream g_subObj = { &g_subVtbl };

/* ---------- Main multi-interface server object ---------- */
static DWORD g_objRef = 1;
static char  g_stmBuf[32] = "ABCDE";
static ULONG g_stmPos = 0;
static ULONG g_stmLen = 5;
static ULONG g_enumIdx = 0;

static IStream      g_oStm;
static IStorage     g_oStg;
static ILockBytes   g_oLB;
static IEnumSTATSTG g_oEnum;
static IDataObject  g_oData;
static IDropTarget  g_oDrop;

static HRESULT obj_qi_common(REFIID r, LPVOID FAR* ppv)
{
    if (guid_eq(r, &MY_IID_IUnk) || guid_eq(r, &MY_IID_IStm)) { g_objRef++; *ppv = &g_oStm;  return 0; }
    if (guid_eq(r, &MY_IID_IStg)) { g_objRef++; *ppv = &g_oStg;  return 0; }
    if (guid_eq(r, &MY_IID_ILB))  { g_objRef++; *ppv = &g_oLB;   return 0; }
    if (guid_eq(r, &MY_IID_IESt)) { g_objRef++; *ppv = &g_oEnum; return 0; }
    if (guid_eq(r, &MY_IID_IDat)) { g_objRef++; *ppv = &g_oData; return 0; }
    if (guid_eq(r, &MY_IID_IDrp)) { g_objRef++; *ppv = &g_oDrop; return 0; }
    *ppv = NULL;
    return E_NOINTERFACE;
}

static HRESULT STDMETHODCALLTYPE __loadds o_qi(void FAR* p, REFIID r, LPVOID FAR* ppv) { (void)p; return obj_qi_common(r, ppv); }
static ULONG   STDMETHODCALLTYPE __loadds o_ar(void FAR* p) { (void)p; return ++g_objRef; }
static ULONG   STDMETHODCALLTYPE __loadds o_rl(void FAR* p) { (void)p; return --g_objRef; }
static HRESULT STDMETHODCALLTYPE __loadds o_notimpl(void FAR* p) { (void)p; return E_NOTIMPL; }

/* --- IStream methods --- */
static HRESULT STDMETHODCALLTYPE __loadds stm_read(IStream FAR* p, void HUGEP* pv, ULONG cb, ULONG FAR* pcbRead)
{
    ULONG n = (g_stmPos < g_stmLen) ? (g_stmLen - g_stmPos) : 0;
    (void)p;
    if (n > cb) n = cb;
    if (n) _fmemcpy((void FAR*)pv, g_stmBuf + g_stmPos, (UINT)n);
    g_stmPos += n;
    if (pcbRead) *pcbRead = n;
    return 0;
}
static HRESULT STDMETHODCALLTYPE __loadds stm_write(IStream FAR* p, const void HUGEP* pv, ULONG cb, ULONG FAR* pcbWritten)
{
    ULONG n = cb;
    (void)p;
    if (g_stmPos + n > sizeof(g_stmBuf)) n = sizeof(g_stmBuf) - g_stmPos;
    if (n) _fmemcpy(g_stmBuf + g_stmPos, (const void FAR*)pv, (UINT)n);
    g_stmPos += n;
    if (g_stmPos > g_stmLen) g_stmLen = g_stmPos;
    if (pcbWritten) *pcbWritten = n;
    return 0;
}
static HRESULT STDMETHODCALLTYPE __loadds stm_seek(IStream FAR* p, LARGE_INTEGER dlibMove, DWORD dwOrigin, ULARGE_INTEGER FAR* plibNewPos)
{
    (void)p;
    if (dwOrigin == STREAM_SEEK_SET) g_stmPos = dlibMove.LowPart;
    else if (dwOrigin == STREAM_SEEK_CUR) g_stmPos += dlibMove.LowPart;
    else if (dwOrigin == STREAM_SEEK_END) g_stmPos = g_stmLen + dlibMove.LowPart;
    if (plibNewPos) { plibNewPos->LowPart = g_stmPos; plibNewPos->HighPart = 0; }
    return 0;
}
static HRESULT STDMETHODCALLTYPE __loadds stm_stat(IStream FAR* p, STATSTG FAR* pstatstg, DWORD grfStatFlag)
{
    (void)p;
    _fmemset(pstatstg, 0, sizeof(STATSTG));
    if (!(grfStatFlag & STATFLAG_NONAME)) pstatstg->pwcsName = alloc_ole_str("MYSTM");
    pstatstg->type = STGTY_STREAM;
    pstatstg->cbSize.LowPart = 0x1234UL;
    pstatstg->grfMode = 0x10UL;
    return 0;
}
static IStreamVtbl g_oStmVtbl = {
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, REFIID, LPVOID FAR*))o_qi,
    (ULONG   (STDMETHODCALLTYPE *)(IStream FAR*))o_ar,
    (ULONG   (STDMETHODCALLTYPE *)(IStream FAR*))o_rl,
    stm_read, stm_write, stm_seek,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, ULARGE_INTEGER))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, IStream FAR*, ULARGE_INTEGER, ULARGE_INTEGER FAR*, ULARGE_INTEGER FAR*))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, DWORD))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, ULARGE_INTEGER, ULARGE_INTEGER, DWORD))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, ULARGE_INTEGER, ULARGE_INTEGER, DWORD))o_notimpl,
    stm_stat,
    (HRESULT (STDMETHODCALLTYPE *)(IStream FAR*, IStream FAR* FAR*))o_notimpl
};

/* --- IStorage methods --- */
static HRESULT STDMETHODCALLTYPE __loadds stg_openstm(IStorage FAR* p, LPCSTR pwcsName, void FAR* res1, DWORD grfMode, DWORD res2, IStream FAR* FAR* ppstm)
{
    (void)p; (void)res1; (void)grfMode; (void)res2;
    if (pwcsName && lstrcmp(pwcsName, "DATA") == 0) {
        g_subPos = 0;
        g_subRef++;
        *ppstm = &g_subObj;
        return 0;
    }
    *ppstm = NULL;
    return STG_E_FILENOTFOUND;
}
static HRESULT STDMETHODCALLTYPE __loadds stg_destroy(IStorage FAR* p, LPCSTR pwcsName)
{
    (void)p;
    if (pwcsName && lstrcmp(pwcsName, "SUB1") == 0) return 0;
    return STG_E_FILENOTFOUND; /* 0x80030002 */
}
static HRESULT STDMETHODCALLTYPE __loadds stg_enum(IStorage FAR* p, DWORD r1, void FAR* r2, DWORD r3, IEnumSTATSTG FAR* FAR* ppenum)
{
    (void)p; (void)r1; (void)r2; (void)r3;
    g_enumIdx = 0;
    g_objRef++;
    *ppenum = &g_oEnum;
    return 0;
}
static IStorageVtbl g_oStgVtbl = {
    (HRESULT (STDMETHODCALLTYPE *)(IStorage FAR*, REFIID, LPVOID FAR*))o_qi,
    (ULONG   (STDMETHODCALLTYPE *)(IStorage FAR*))o_ar,
    (ULONG   (STDMETHODCALLTYPE *)(IStorage FAR*))o_rl,
    (HRESULT (STDMETHODCALLTYPE *)(IStorage FAR*, LPCSTR, DWORD, DWORD, DWORD, IStream FAR* FAR*))o_notimpl,
    stg_openstm,
    (HRESULT (STDMETHODCALLTYPE *)(IStorage FAR*, LPCSTR, DWORD, DWORD, DWORD, IStorage FAR* FAR*))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStorage FAR*, LPCSTR, IStorage FAR*, DWORD, SNB, DWORD, IStorage FAR* FAR*))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStorage FAR*, DWORD, IID const FAR*, SNB, IStorage FAR*))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStorage FAR*, LPCSTR, IStorage FAR*, LPCSTR, DWORD))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStorage FAR*, DWORD))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStorage FAR*))o_notimpl,
    stg_enum,
    stg_destroy,
    (HRESULT (STDMETHODCALLTYPE *)(IStorage FAR*, LPCSTR, LPCSTR))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStorage FAR*, LPCSTR, FILETIME const FAR*, FILETIME const FAR*, FILETIME const FAR*))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStorage FAR*, REFCLSID))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStorage FAR*, DWORD, DWORD))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IStorage FAR*, STATSTG FAR*, DWORD))o_notimpl
};

/* --- ILockBytes methods --- */
static HRESULT STDMETHODCALLTYPE __loadds lb_readat(ILockBytes FAR* p, ULARGE_INTEGER ulOffset, void HUGEP* pv, ULONG cb, ULONG FAR* pcbRead)
{
    (void)p;
    if (ulOffset.LowPart == 0x20UL && cb >= 4) {
        _fmemcpy((void FAR*)pv, "WXYZ", 4);
        if (pcbRead) *pcbRead = 4;
        return 0;
    }
    if (pcbRead) *pcbRead = 0;
    return E_FAIL;
}
static ILockBytesVtbl g_oLBVtbl = {
    (HRESULT (STDMETHODCALLTYPE *)(ILockBytes FAR*, REFIID, LPVOID FAR*))o_qi,
    (ULONG   (STDMETHODCALLTYPE *)(ILockBytes FAR*))o_ar,
    (ULONG   (STDMETHODCALLTYPE *)(ILockBytes FAR*))o_rl,
    lb_readat,
    (HRESULT (STDMETHODCALLTYPE *)(ILockBytes FAR*, ULARGE_INTEGER, const void HUGEP*, ULONG, ULONG FAR*))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(ILockBytes FAR*))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(ILockBytes FAR*, ULARGE_INTEGER))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(ILockBytes FAR*, ULARGE_INTEGER, ULARGE_INTEGER, DWORD))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(ILockBytes FAR*, ULARGE_INTEGER, ULARGE_INTEGER, DWORD))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(ILockBytes FAR*, STATSTG FAR*, DWORD))o_notimpl
};

/* --- IEnumSTATSTG methods (3 elements: EL0, EL1, EL2) --- */
static const char* g_enumNames[3] = { "EL0", "EL1", "EL2" };
static const DWORD g_enumTypes[3] = { 2UL, 2UL, 1UL };
static const DWORD g_enumSizes[3] = { 0x111UL, 0x222UL, 0x333UL };

static HRESULT STDMETHODCALLTYPE __loadds enum_next(IEnumSTATSTG FAR* p, ULONG celt, STATSTG FAR* rgelt, ULONG FAR* pceltFetched)
{
    ULONG n = 0;
    (void)p;
    while (n < celt && g_enumIdx < 3) {
        _fmemset(&rgelt[n], 0, sizeof(STATSTG));
        rgelt[n].pwcsName = alloc_ole_str(g_enumNames[g_enumIdx]);
        rgelt[n].type = g_enumTypes[g_enumIdx];
        rgelt[n].cbSize.LowPart = g_enumSizes[g_enumIdx];
        g_enumIdx++;
        n++;
    }
    if (pceltFetched) *pceltFetched = n;
    return (n == celt) ? 0 : ResultFromScode(S_FALSE);
}
static IEnumSTATSTGVtbl g_oEnumVtbl = {
    (HRESULT (STDMETHODCALLTYPE *)(IEnumSTATSTG FAR*, REFIID, LPVOID FAR*))o_qi,
    (ULONG   (STDMETHODCALLTYPE *)(IEnumSTATSTG FAR*))o_ar,
    (ULONG   (STDMETHODCALLTYPE *)(IEnumSTATSTG FAR*))o_rl,
    enum_next,
    (HRESULT (STDMETHODCALLTYPE *)(IEnumSTATSTG FAR*, ULONG))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IEnumSTATSTG FAR*))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IEnumSTATSTG FAR*, IEnumSTATSTG FAR* FAR*))o_notimpl
};

/* --- IDataObject methods --- */
static HRESULT STDMETHODCALLTYPE __loadds data_getdata(IDataObject FAR* p, LPFORMATETC pfe, LPSTGMEDIUM pmed)
{
    HGLOBAL hg;
    LPSTR ps;
    (void)p;
    _fmemset(pmed, 0, sizeof(STGMEDIUM));
    if (pfe && pfe->cfFormat == CF_TEXT && (pfe->tymed & TYMED_HGLOBAL)) {
        hg = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, 16);
        if (!hg) return E_OUTOFMEMORY;
        ps = (LPSTR)GlobalLock(hg);
        lstrcpy(ps, "HGLOB_OK");
        GlobalUnlock(hg);
        pmed->tymed = TYMED_HGLOBAL;
        pmed->hGlobal = hg;
        pmed->pUnkForRelease = NULL;
        return 0;
    }
    return ResultFromScode(DV_E_FORMATETC);
}
/* --- Separate DataObject & DropTarget objects (each with its own StubManager) --- */
static DWORD g_datRef = 1;
static HRESULT STDMETHODCALLTYPE __loadds dat_qi(IDataObject FAR* p, REFIID r, LPVOID FAR* ppv)
{ if (guid_eq(r, &MY_IID_IUnk) || guid_eq(r, &MY_IID_IDat)) { g_datRef++; *ppv = p; return 0; } *ppv = NULL; return E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE __loadds dat_ar(IDataObject FAR* p) { (void)p; return ++g_datRef; }
static ULONG STDMETHODCALLTYPE __loadds dat_rl(IDataObject FAR* p) { (void)p; return --g_datRef; }
static IDataObjectVtbl g_oDataVtbl = {
    dat_qi, dat_ar, dat_rl,
    data_getdata,
    (HRESULT (STDMETHODCALLTYPE *)(IDataObject FAR*, LPFORMATETC, LPSTGMEDIUM))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IDataObject FAR*, LPFORMATETC))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IDataObject FAR*, LPFORMATETC, LPFORMATETC))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IDataObject FAR*, LPFORMATETC, LPSTGMEDIUM, BOOL))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IDataObject FAR*, DWORD, LPENUMFORMATETC FAR*))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IDataObject FAR*, FORMATETC FAR*, DWORD, LPADVISESINK, DWORD FAR*))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IDataObject FAR*, DWORD))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IDataObject FAR*, LPENUMSTATDATA FAR*))o_notimpl
};

/* --- IDropTarget methods (DragOver has IN/OUT DWORD* pdwEffect: 0xC8) --- */
static DWORD g_drpRef = 1;
static HRESULT STDMETHODCALLTYPE __loadds drp_qi(IDropTarget FAR* p, REFIID r, LPVOID FAR* ppv)
{ if (guid_eq(r, &MY_IID_IUnk) || guid_eq(r, &MY_IID_IDrp)) { g_drpRef++; *ppv = p; return 0; } *ppv = NULL; return E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE __loadds drp_ar(IDropTarget FAR* p) { (void)p; return ++g_drpRef; }
static ULONG STDMETHODCALLTYPE __loadds drp_rl(IDropTarget FAR* p) { (void)p; return --g_drpRef; }
static HRESULT STDMETHODCALLTYPE __loadds drop_over(IDropTarget FAR* p, DWORD grfKeyState, POINTL pt, DWORD FAR* pdwEffect)
{
    (void)p;
    if (grfKeyState == 0x09UL && pt.x == 0x11L && pt.y == 0x22L && pdwEffect && *pdwEffect == 0x07UL) {
        *pdwEffect = 0x02UL;
        return 0;
    }
    return E_INVALIDARG;
}
static IDropTargetVtbl g_oDropVtbl = {
    drp_qi, drp_ar, drp_rl,
    (HRESULT (STDMETHODCALLTYPE *)(IDropTarget FAR*, LPDATAOBJECT, DWORD, POINTL, DWORD FAR*))o_notimpl,
    drop_over,
    (HRESULT (STDMETHODCALLTYPE *)(IDropTarget FAR*))o_notimpl,
    (HRESULT (STDMETHODCALLTYPE *)(IDropTarget FAR*, LPDATAOBJECT, DWORD, POINTL, DWORD FAR*))o_notimpl
};

/* --- Class Factories --- */
static DWORD g_cfRef = 1;
static HRESULT STDMETHODCALLTYPE __loadds cf_qi(IClassFactory FAR* p, REFIID r, LPVOID FAR* ppv)
{ if (guid_eq(r, &MY_IID_IUnk) || guid_eq(r, &MY_IID_ICF)) { g_cfRef++; *ppv = p; return 0; } *ppv = NULL; return E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE __loadds cf_ar(IClassFactory FAR* p) { (void)p; return ++g_cfRef; }
static ULONG STDMETHODCALLTYPE __loadds cf_rl(IClassFactory FAR* p) { (void)p; return --g_cfRef; }
static HRESULT STDMETHODCALLTYPE __loadds cf_create(IClassFactory FAR* p, IUnknown FAR* o, REFIID r, LPVOID FAR* ppv)
{
    (void)p; (void)o;
    return obj_qi_common(r, ppv);
}
static HRESULT STDMETHODCALLTYPE __loadds cf_create_dat(IClassFactory FAR* p, IUnknown FAR* o, REFIID r, LPVOID FAR* ppv)
{ (void)p; (void)o; return dat_qi(&g_oData, r, ppv); }
static HRESULT STDMETHODCALLTYPE __loadds cf_create_drp(IClassFactory FAR* p, IUnknown FAR* o, REFIID r, LPVOID FAR* ppv)
{ (void)p; (void)o; return drp_qi(&g_oDrop, r, ppv); }
static HRESULT STDMETHODCALLTYPE __loadds cf_lock(IClassFactory FAR* p, BOOL f)
{
    (void)p;
    if (!f) PostQuitMessage(0);
    return 0;
}
static IClassFactoryVtbl g_cfVtbl    = { cf_qi, cf_ar, cf_rl, cf_create,     cf_lock };
static IClassFactoryVtbl g_cfDatVtbl = { cf_qi, cf_ar, cf_rl, cf_create_dat, cf_lock };
static IClassFactoryVtbl g_cfDrpVtbl = { cf_qi, cf_ar, cf_rl, cf_create_drp, cf_lock };
static IClassFactory g_cfObj    = { &g_cfVtbl };
static IClassFactory g_cfDatObj = { &g_cfDatVtbl };
static IClassFactory g_cfDrpObj = { &g_cfDrpVtbl };

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    DWORD dwReg = 0, dwReg2 = 0, dwReg3 = 0;
    MSG msg;
    DWORD t0 = GetTickCount();
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    g_oStm.lpVtbl  = &g_oStmVtbl;
    g_oStg.lpVtbl  = &g_oStgVtbl;
    g_oLB.lpVtbl   = &g_oLBVtbl;
    g_oEnum.lpVtbl = &g_oEnumVtbl;
    g_oData.lpVtbl = &g_oDataVtbl;
    g_oDrop.lpVtbl = &g_oDropVtbl;

    OleInitialize(NULL);
    CoRegisterClassObject(&CLSID_T11,     (IUnknown FAR*)&g_cfObj,    CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &dwReg);
    CoRegisterClassObject(&CLSID_T11_DAT, (IUnknown FAR*)&g_cfDatObj, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &dwReg2);
    CoRegisterClassObject(&CLSID_T11_DRP, (IUnknown FAR*)&g_cfDrpObj, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE, &dwReg3);
    WinExec("C:\\T11_CLI.EXE", SW_SHOWNORMAL);

    while ((GetTickCount() - t0) < 15000UL) {
        if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) break;
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        } else {
            Yield();
        }
    }
    if (dwReg3) CoRevokeClassObject(dwReg3);
    if (dwReg2) CoRevokeClassObject(dwReg2);
    if (dwReg)  CoRevokeClassObject(dwReg);
    OleUninitialize();
    return 0;
}
