/**
 * @file o2_p3_more.c
 * @brief OLE2.DLL's clipboard, advise holders and registered formats: what the
 *        calls make of many kinds of formats, flags and texts. The results are
 *        in a log.
 */
#include "o2_do.h"
#include <shellapi.h>

/** @brief Logs what is on USER's clipboard, in its order. */
static void on_board(void)
{
    WORD cf = 0;
    if (!OpenClipboard(NULL)) { out("  cannot open\r\n"); return; }
    out("  board:");
    while ((cf = EnumClipboardFormats(cf)) != 0) out(" %s", cf_name(cf));
    out("\r\n");
    CloseClipboard();
    flush();
}

/** @brief Logs all that an enumerator gives. */
static void tell_enum(HRESULT hr, LPENUMFORMATETC e)
{
    FORMATETC f;
    out(" %lx", GetScode(hr));
    if (GetScode(hr) != S_OK || !e) { out("\r\n"); return; }
    while ((hr = e->lpVtbl->Next(e, 1, &f, NULL)) == NOERROR)
        out(" (%s ptd %d asp %ld lindex %ld tymed %ld)", cf_name(f.cfFormat), f.ptd != NULL, f.dwAspect, f.lindex, f.tymed);
    out(" end %lx\r\n", GetScode(hr));
    e->lpVtbl->Release(e);
}

static void board(void)
{
    static const DWORD kinds[][3] = { {1,1,-1}, {1,4,-1}, {1,0xFFFFFFFF,-1}, {1,1,0}, {4,1,-1}, {2,1,-1}, {0,1,-1}, {3,1,-1} };
    WORD x1 = RegisterClipboardFormat("Stream only"), x2 = RegisterClipboardFormat("Memory or stream");
    WORD x3 = RegisterClipboardFormat("Storage only"), x4 = RegisterClipboardFormat("Another");
    WORD ask[9];
    LPDATAOBJECT d;
    LPENUMFORMATETC e;
    FORMATETC f = { 0, NULL, 1, -1, 1 }, g;
    STGMEDIUM m;
    HRESULT hr;
    int i, k;
    offer_it(CF_TEXT, 1, TYMED_HGLOBAL); offer_it(x1, 1, TYMED_ISTREAM); offer_it(x2, 1, TYMED_HGLOBAL | TYMED_ISTREAM);
    offer_it(CF_BITMAP, 1, TYMED_GDI); offer_it(CF_METAFILEPICT, 4, TYMED_MFPICT); offer_it(CF_METAFILEPICT, 1, TYMED_MFPICT);
    offer_it(CF_DIB, 2, TYMED_HGLOBAL); offer_it(x4, 1, TYMED_HGLOBAL); offer_it(CF_PALETTE, 1, TYMED_GDI); offer_it(x3, 1, TYMED_ISTORAGE);
    flush(); hr = OleSetClipboard(&the_data); flush(); out("set %lx refs %ld enum %ld\r\n", GetScode(hr), data_refs, enum_refs);
    on_board();
    if (OpenClipboard(NULL)) {
        ask[0] = CF_BITMAP; ask[1] = CF_METAFILEPICT; ask[2] = x2; ask[3] = CF_DIB; ask[4] = x4; ask[5] = CF_TEXT; ask[6] = CF_OEMTEXT;
        for (i = 0; i < 7; i++) { out("  ask %s\r\n", cf_name(ask[i])); out("  got %d\r\n", GetClipboardData(ask[i]) != 0); }
        CloseClipboard();
    }
    flush();
    hr = OleFlushClipboard(); out("flush %lx refs %ld\r\n", GetScode(hr), data_refs);
    on_board();
    hr = OleIsCurrentClipboard(&the_data); out("current %lx\r\n", GetScode(hr));
    d = NULL; hr = OleGetClipboard(&d); out("get %lx\r\n", GetScode(hr)); flush();
    if (d) {
        e = NULL; hr = d->lpVtbl->EnumFormatEtc(d, DATADIR_GET, &e); out("  formats"); tell_enum(hr, e);
        e = NULL; hr = d->lpVtbl->EnumFormatEtc(d, DATADIR_SET, &e); out("  to set"); tell_enum(hr, e); flush();
        ask[0] = CF_TEXT; ask[1] = CF_BITMAP; ask[2] = CF_METAFILEPICT; ask[3] = x1; ask[4] = x2; ask[5] = CF_PALETTE; ask[6] = CF_OEMTEXT; ask[7] = 0;
        for (i = 0; i < 8; i++)
            for (k = 0; k < 8; k++) {
                f.cfFormat = ask[i]; f.dwAspect = kinds[k][0]; f.tymed = kinds[k][1]; f.lindex = kinds[k][2];
                if (ask[i] == CF_BITMAP && k == 0) f.tymed = TYMED_GDI;
                if (ask[i] == CF_METAFILEPICT && k == 0) f.tymed = TYMED_MFPICT;
                out("  %s asp %ld tymed %ld lindex %ld: query %lx", cf_name(ask[i]), f.dwAspect, f.tymed, f.lindex, GetScode(d->lpVtbl->QueryGetData(d, &f)));
                m.tymed = 99; m.hGlobal = 0; m.pUnkForRelease = NULL;
                hr = d->lpVtbl->GetData(d, &f, &m); out(" get %lx", GetScode(hr));
                if (hr == NOERROR) { out(" tymed %ld owner %d", m.tymed, m.pUnkForRelease != NULL); drop_medium(&m); }
                out("\r\n"); flush();
            }
        f.cfFormat = CF_TEXT; f.dwAspect = 1; f.lindex = -1; f.tymed = TYMED_HGLOBAL;
        m.tymed = TYMED_HGLOBAL; m.hGlobal = GlobalAlloc(GMEM_MOVEABLE, 100); m.pUnkForRelease = NULL;
        hr = d->lpVtbl->GetDataHere(d, &f, &m); out("  here %lx", GetScode(hr)); GlobalFree(m.hGlobal); flush();
        g.cfFormat = 77; g.tymed = 77; g.ptd = (DVTARGETDEVICE FAR *)7; hr = d->lpVtbl->GetCanonicalFormatEtc(d, &f, &g); out(" same %lx %u %ld %d\r\n", GetScode(hr), g.cfFormat, g.tymed, g.ptd != NULL);
        d->lpVtbl->Release(d);
    }
    n_offer = -1; hr = OleSetClipboard(&the_data); out("no list %lx\r\n", GetScode(hr)); on_board();
    n_offer = 0; hr = OleSetClipboard(&the_data); out("empty list %lx\r\n", GetScode(hr)); on_board();
    OleSetClipboard(NULL); out("refs %ld %ld\r\n", data_refs, enum_refs); on_board();
}

/* ---- sinks ---- */

typedef struct SINK { IAdviseSinkVtbl FAR *v; DWORD refs; char id; } SINK;
static HRESULT API_ s_query(IAdviseSink FAR *p, REFIID r, LPVOID FAR *pp)
{
    *pp = NULL;
    if (_fmemcmp(r, &I_unk, 16) && _fmemcmp(r, &I_sink, 16)) return ResultFromScode(E_NOINTERFACE);
    ((SINK FAR *)p)->refs++; *pp = p; return NOERROR;
}
static ULONG API_ s_addref(IAdviseSink FAR *p) { return ++((SINK FAR *)p)->refs; }
static ULONG API_ s_release(IAdviseSink FAR *p) { return --((SINK FAR *)p)->refs; }
static void API_ s_data(IAdviseSink FAR *p, LPFORMATETC f, LPSTGMEDIUM m) { out(" %c:data %u asp %ld tymed %ld owner %d", ((SINK FAR *)p)->id, f->cfFormat, f->dwAspect, m ? m->tymed : 99L, m && m->pUnkForRelease); }
static void API_ s_view(IAdviseSink FAR *p, DWORD a, LONG l) { (void)a; (void)l; out(" %c:view", ((SINK FAR *)p)->id); }
static void API_ s_name(IAdviseSink FAR *p, LPMONIKER m) { out(" %c:name %d", ((SINK FAR *)p)->id, m != NULL); }
static void API_ s_save(IAdviseSink FAR *p) { out(" %c:save", ((SINK FAR *)p)->id); }
static void API_ s_close(IAdviseSink FAR *p) { out(" %c:close", ((SINK FAR *)p)->id); }
static IAdviseSinkVtbl sink_v = { s_query, s_addref, s_release, s_data, s_view, s_name, s_save, s_close };
static SINK A = { &sink_v, 1, 'a' }, B = { &sink_v, 1, 'b' };

static void holders(void)
{
    static const DWORD flags[] = { 0, ADVF_NODATA, ADVF_ONLYONCE, ADVF_PRIMEFIRST, ADVF_PRIMEFIRST | ADVF_NODATA, ADVF_PRIMEFIRST | ADVF_ONLYONCE,
        ADVF_DATAONSTOP, ADVF_DATAONSTOP | ADVF_NODATA, ADVF_DATAONSTOP | ADVF_ONLYONCE, 0x78, 0xFFFFFFFFL };
    LPDATAADVISEHOLDER h;
    LPOLEADVISEHOLDER o;
    LPENUMSTATDATA e;
    STATDATA s;
    FORMATETC f = { CF_TEXT, NULL, 1, -1, TYMED_HGLOBAL }, g = { CF_TEXT, NULL, 4, -1, TYMED_HGLOBAL };
    LPMONIKER m = make("FC:\\X");
    DWORD c, c2;
    HRESULT hr;
    int i, k;
    quiet = 1; n_offer = 0; offer_it(CF_TEXT, 1, TYMED_HGLOBAL); offer_it(CF_TEXT, 4, TYMED_HGLOBAL);
    for (i = 0; i < sizeof flags / sizeof *flags; i++) {
        CreateDataAdviseHolder(&h);
        gets = 0; c = 77; out("flags %lx:", flags[i]);
        hr = h->lpVtbl->Advise(h, &the_data, &f, flags[i], (LPADVISESINK)&A, &c);
        out(" %lx number %ld gets %d |", GetScode(hr), c, gets);
        h->lpVtbl->EnumAdvise(h, &e);
        while (e && e->lpVtbl->Next(e, 1, &s, NULL) == NOERROR) { out(" kept %lx data object %d", s.advf, s.formatetc.cfFormat); s.pAdvSink->lpVtbl->Release(s.pAdvSink); }
        if (e) e->lpVtbl->Release(e);
        for (k = 0; k < 4; k++) {
            gets = 0; out(" | send %lx", k < 2 ? 0L : ADVF_DATAONSTOP);
            hr = h->lpVtbl->SendOnDataChange(h, &the_data, 0, k < 2 ? 0 : ADVF_DATAONSTOP); out(" = %lx gets %d", GetScode(hr), gets);
        }
        hr = h->lpVtbl->SendOnDataChange(h, &the_data, 0, ADVF_NODATA); out(" | nodata = %lx", GetScode(hr));
        hr = h->lpVtbl->Unadvise(h, c); out(" | unadvise %lx\r\n", GetScode(hr));
        h->lpVtbl->Release(h); flush();
    }
    CreateDataAdviseHolder(&h);
    h->lpVtbl->Advise(h, NULL, &f, 0, (LPADVISESINK)&A, &c); h->lpVtbl->Advise(h, NULL, &f, 0, (LPADVISESINK)&B, &c); h->lpVtbl->Advise(h, NULL, &g, 0, (LPADVISESINK)&B, &c2);
    gets = 0; out("three:"); hr = h->lpVtbl->SendOnDataChange(h, &the_data, 0, 0); out(" %lx gets %d\r\n", GetScode(hr), gets);
    gets = 0; out("no object:"); hr = h->lpVtbl->SendOnDataChange(h, NULL, 0, 0); out(" %lx gets %d\r\n", GetScode(hr), gets); flush();
    hr = h->lpVtbl->Advise(h, NULL, &f, 0, NULL, &c); out("no sink %lx", GetScode(hr));
    hr = h->lpVtbl->Advise(h, NULL, NULL, 0, (LPADVISESINK)&A, &c); out(" no format %lx", GetScode(hr));
    hr = h->lpVtbl->Unadvise(h, 99); out(" unadvise 99 %lx 0 ", GetScode(hr)); hr = h->lpVtbl->Unadvise(h, 0); out("%lx\r\n", GetScode(hr));
    h->lpVtbl->Release(h);
    CreateOleAdviseHolder(&o);
    o->lpVtbl->Advise(o, (LPADVISESINK)&A, &c); o->lpVtbl->Advise(o, (LPADVISESINK)&B, &c2);
    out("ole:"); hr = o->lpVtbl->SendOnRename(o, m); out(" %lx", GetScode(hr)); hr = o->lpVtbl->SendOnRename(o, NULL); out(" none %lx", GetScode(hr));
    hr = o->lpVtbl->SendOnSave(o); out(" %lx", GetScode(hr)); hr = o->lpVtbl->SendOnClose(o); out(" %lx", GetScode(hr));
    c = 5; hr = o->lpVtbl->Advise(o, NULL, &c); out(" no sink %lx %ld", GetScode(hr), c); hr = o->lpVtbl->Unadvise(o, 0); out(" unadvise 0 %lx\r\n", GetScode(hr));
    o->lpVtbl->Release(o);
    out("refs %ld %ld %ld\r\n", A.refs, B.refs, data_refs);
    m->lpVtbl->Release(m);
    flush();
}

/* ---- the registry ---- */

static const char *entries[] = {
    "1,1,1,1", " 1 , 1 , 1 , 1 ", "CF_TEXT,1,1,1", "My Format,1,1,1", " My Format ,1,1,1", "1,1,1", "1,1", "1", "", "1,-1,1,1", "1,16,1,1", "1,17,1,1", "-1,1,1,1",
    "1,1,1,1,5", "0,1,1,1", "1,0,1,1", "1,1,0,1", "1,1,1,0", "1,1,1,2", "1,1,1,7", "1,15,1,3", "3abc,1,32,3", "1,1,x,1", "1,1,-1,1", "1;1;1;1", "65000,1,1,1", "1,,1,1"
};
static void registered(void)
{
    static const char key[] = "CLSID\\{16160020-1616-1616-8000-161616161616}\\DataFormats\\GetSet\\0";
    CLSID c;
    LPENUMFORMATETC e;
    HRESULT hr;
    int i;
    CLSIDFromString("{16160020-1616-1616-8000-161616161616}", &c);
    for (i = 0; i < sizeof entries / sizeof *entries; i++) {
        RegSetValue(HKEY_CLASSES_ROOT, key, REG_SZ, entries[i], lstrlen(entries[i]));
        e = NULL; hr = OleRegEnumFormatEtc(&c, DATADIR_GET, &e);
        out("'%s' get", (LPSTR)entries[i]); tell_enum(hr, e);
        flush();
    }
    RegSetValue(HKEY_CLASSES_ROOT, key, REG_SZ, "1,1,1,2", 7);
    e = NULL; hr = OleRegEnumFormatEtc(&c, DATADIR_SET, &e); out("set"); tell_enum(hr, e);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)inst, (void)prev, (void)cmd, (void)show;
    log_name = "C:\\P3_MORE.LOG";
    OleInitialize(NULL);
    CoGetMalloc(MEMCTX_TASK, &task_mem);
    out("== clipboard\r\n"); board();
    out("== holders\r\n"); holders();
    out("== registry\r\n"); registered();
    out("DONE\r\n");
    flush();
    OleUninitialize();
    return 0;
}
