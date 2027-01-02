/**
 * @file o2_do.h
 * @brief For the tests of OLE2.DLL's data transfer: a data object that offers a
 *        list of formats and logs what it is asked for.
 */
#include "o2_mk.h"

#define API_ STDMETHODCALLTYPE __loadds
static const GUID I_data = {0x10E, 0, 0, {0xC0,0,0,0,0,0,0,0x46}}, I_enumf = {0x103, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID I_sink = {0x10F, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

/** @brief ReleaseStgMedium by its number: OpenWatcom's ole2.lib has another function's for it. */
static void drop_medium(LPSTGMEDIUM m)
{
    ((void (FAR PASCAL *)(LPSTGMEDIUM))GetProcAddress(GetModuleHandle("OLE2"), MAKEINTRESOURCE(32)))(m);
}

/** @brief A format by its name: a number for USER's own. */
static LPSTR cf_name(WORD cf)
{
    static char t[2][64];
    static int k;
    k ^= 1;
    if (cf < 0xC000 || !GetClipboardFormatName(cf, t[k], 64)) wsprintf(t[k], "%u", cf);
    return t[k];
}

static FORMATETC offer[12];             /* what it offers */
static int n_offer, quiet, gets;
static DWORD data_refs = 1, enum_refs = 1;
static int enum_at;

static HRESULT API_ f_query(IEnumFORMATETC FAR *p, REFIID r, LPVOID FAR *pp) { (void)r; *pp = p; enum_refs++; return NOERROR; }
static ULONG API_ f_addref(IEnumFORMATETC FAR *p) { (void)p; return ++enum_refs; }
static ULONG API_ f_release(IEnumFORMATETC FAR *p) { (void)p; return --enum_refs; }
static HRESULT API_ f_next(IEnumFORMATETC FAR *p, ULONG n, LPFORMATETC f, ULONG FAR *got)
{
    ULONG k = 0;
    (void)p;
    while (k < n && enum_at < n_offer) f[(int)k++] = offer[enum_at++];
    if (got) *got = k;
    return ResultFromScode(k == n ? S_OK : S_FALSE);
}
static HRESULT API_ f_skip(IEnumFORMATETC FAR *p, ULONG n) { (void)p; enum_at += (int)n; return NOERROR; }
static HRESULT API_ f_reset(IEnumFORMATETC FAR *p) { (void)p; enum_at = 0; return NOERROR; }
static HRESULT API_ f_clone(IEnumFORMATETC FAR *p, LPENUMFORMATETC FAR *pp) { (void)p; *pp = NULL; return ResultFromScode(E_NOTIMPL); }
static IEnumFORMATETCVtbl enum_v = { f_query, f_addref, f_release, f_next, f_skip, f_reset, f_clone };
static IEnumFORMATETC the_enum = { &enum_v };

/** @brief A format's place in the offer, or -1. */
static int offered(LPFORMATETC f)
{
    int i;
    for (i = 0; i < n_offer; i++)
        if (offer[i].cfFormat == f->cfFormat && offer[i].dwAspect == f->dwAspect && (offer[i].tymed & f->tymed)) return i;
    return -1;
}
static HRESULT API_ d_query(IDataObject FAR *p, REFIID r, LPVOID FAR *pp)
{
    *pp = NULL;
    if (_fmemcmp(r, &I_unk, 16) && _fmemcmp(r, &I_data, 16)) return ResultFromScode(E_NOINTERFACE);
    data_refs++;
    *pp = p;
    return NOERROR;
}
static ULONG API_ d_addref(IDataObject FAR *p) { (void)p; return ++data_refs; }
static ULONG API_ d_release(IDataObject FAR *p) { (void)p; return --data_refs; }
static HRESULT API_ d_get(IDataObject FAR *p, LPFORMATETC f, LPSTGMEDIUM m)
{
    int i = offered(f);
    (void)p;
    gets++;
    if (!quiet) out("    GetData %s asp %ld tymed %ld lindex %ld %s\r\n", cf_name(f->cfFormat), f->dwAspect, f->tymed, f->lindex, i < 0 ? (LPSTR)"no" : (LPSTR)"yes");
    if (i < 0) return ResultFromScode(DATA_E_FORMATETC);
    m->pUnkForRelease = NULL;
    m->tymed = offer[i].tymed & f->tymed;
    if (f->cfFormat == CF_BITMAP) { m->tymed = TYMED_GDI; m->hGlobal = CreateBitmap(8, 8, 1, 1, NULL); return NOERROR; }
    if (f->cfFormat == CF_PALETTE) { m->tymed = TYMED_GDI; m->hGlobal = GetStockObject(DEFAULT_PALETTE); return NOERROR; }
    m->hGlobal = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, 32);
    if (f->cfFormat == CF_METAFILEPICT) {
        METAFILEPICT FAR *q = (METAFILEPICT FAR *)GlobalLock(m->hGlobal);
        q->mm = MM_ANISOTROPIC; q->xExt = q->yExt = 100; q->hMF = CloseMetaFile(CreateMetaFile(NULL));
        m->tymed = TYMED_MFPICT;
    } else {
        m->tymed = TYMED_HGLOBAL;
        lstrcpy((LPSTR)GlobalLock(m->hGlobal), "some data");
    }
    GlobalUnlock(m->hGlobal);
    return NOERROR;
}
static HRESULT API_ d_here(IDataObject FAR *p, LPFORMATETC f, LPSTGMEDIUM m) { (void)p; (void)f; (void)m; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ d_ask(IDataObject FAR *p, LPFORMATETC f) { (void)p; return ResultFromScode(offered(f) < 0 ? DATA_E_FORMATETC : S_OK); }
static HRESULT API_ d_same(IDataObject FAR *p, LPFORMATETC f, LPFORMATETC o) { (void)p; *o = *f; return ResultFromScode(DATA_S_SAMEFORMATETC); }
static HRESULT API_ d_set(IDataObject FAR *p, LPFORMATETC f, LPSTGMEDIUM m, BOOL r) { (void)p; (void)f; (void)m; (void)r; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ d_enum(IDataObject FAR *p, DWORD dir, LPENUMFORMATETC FAR *pp)
{
    (void)p;
    *pp = NULL;
    if (dir != DATADIR_GET || n_offer < 0) return ResultFromScode(E_NOTIMPL);
    enum_at = 0; enum_refs++; *pp = &the_enum;
    return NOERROR;
}
static HRESULT API_ d_adv(IDataObject FAR *p, LPFORMATETC f, DWORD a, LPADVISESINK s, DWORD FAR *c) { (void)p; (void)f; (void)a; (void)s; (void)c; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ d_unadv(IDataObject FAR *p, DWORD c) { (void)p; (void)c; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ d_enuma(IDataObject FAR *p, LPENUMSTATDATA FAR *pp) { (void)p; *pp = NULL; return ResultFromScode(E_NOTIMPL); }
static IDataObjectVtbl data_v = { d_query, d_addref, d_release, d_get, d_here, d_ask, d_same, d_set, d_enum, d_adv, d_unadv, d_enuma };
static IDataObject the_data = { &data_v };

/** @brief Adds a format to the offer. */
static void offer_it(WORD cf, DWORD aspect, DWORD tymed)
{
    FORMATETC f = { 0, NULL, 1, -1, 1 };
    f.cfFormat = cf; f.dwAspect = aspect; f.tymed = tymed;
    offer[n_offer++] = f;
}
