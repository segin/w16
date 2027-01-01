/* pair_srv.c - the OLE 2 test pair's server: one class of objects, a number in a
 * box. Its verbs: 0 adds 10 (it is shown), 1 adds 1 without showing.
 * Started by OLE, it registers the class and ends with its last object. */
#define LOGNAME "C:\\PAIR_SRV.LOG"
#include "pair.h"

typedef struct OBJ {
    IOleObjectVtbl FAR *ole;
    IDataObjectVtbl FAR *data;
    IPersistStorageVtbl FAR *ps;
    DWORD refs, value;
    BOOL changed;
    LPOLECLIENTSITE site;
    LPOLEADVISEHOLDER holder;
    LPDATAADVISEHOLDER dholder;
} OBJ;
static OBJ o;
static DWORD reg;
#define E_NOTIMPL_ ResultFromScode(E_NOTIMPL)

/* ---- its picture and its text ---- */

static HRESULT get(LPFORMATETC f, LPSTGMEDIUM m)
{
    char t[24];
    m->pUnkForRelease = NULL;
    wsprintf(t, "value=%lu", o.value);
    if (f->cfFormat == CF_TEXT && f->tymed & TYMED_HGLOBAL) {
        m->tymed = TYMED_HGLOBAL;
        m->hGlobal = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, 24);
        lstrcpy(GlobalLock(m->hGlobal), t);
        GlobalUnlock(m->hGlobal);
        return NOERROR;
    }
    if (f->cfFormat == CF_METAFILEPICT && f->tymed & TYMED_MFPICT) {
        HDC hdc = CreateMetaFile(NULL);
        METAFILEPICT FAR *p;
        SetWindowOrg(hdc, 0, 0);
        SetWindowExt(hdc, 200, 100);
        Rectangle(hdc, 0, 0, 200, 100);
        TextOut(hdc, 20, 40, t, lstrlen(t));
        m->tymed = TYMED_MFPICT;
        m->hGlobal = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof(METAFILEPICT));
        p = (METAFILEPICT FAR *)GlobalLock(m->hGlobal);
        p->mm = MM_ANISOTROPIC;
        p->xExt = 5000;
        p->yExt = 2500;
        p->hMF = CloseMetaFile(hdc);
        GlobalUnlock(m->hGlobal);
        return NOERROR;
    }
    return ResultFromScode(DATA_E_FORMATETC);
}

static void changed(void)
{
    o.changed = TRUE;
    if (o.dholder)
        o.dholder->lpVtbl->SendOnDataChange(o.dholder, (LPDATAOBJECT)&o.data, 0, 0);
}

/* ---- IUnknown, three times ---- */

static HRESULT query(REFIID iid, LPVOID FAR *pp)
{
    *pp = is(iid, &I_Unknown) || is(iid, &I_OleObject) ? (LPVOID)&o.ole : is(iid, &I_DataObject) ? (LPVOID)&o.data
        : is(iid, &I_Persist) || is(iid, &I_PersistStorage) ? (LPVOID)&o.ps : NULL;
    if (!*pp)
        return ResultFromScode(E_NOINTERFACE);
    o.refs++;
    return NOERROR;
}

static ULONG release(void)
{
    if (--o.refs)
        return o.refs;
    say("the object is not used any more");
    if (o.site)
        o.site->lpVtbl->Release(o.site);
    if (o.holder)
        o.holder->lpVtbl->Release(o.holder);
    if (o.dholder)
        o.dholder->lpVtbl->Release(o.dholder);
    o.site = NULL, o.holder = NULL, o.dholder = NULL;
    PostQuitMessage(0);
    return 0;
}
#define UNKNOWN(T) \
static HRESULT API_ T##_q(T FAR *p, REFIID iid, LPVOID FAR *pp) { (void)p; return query(iid, pp); } \
static ULONG API_ T##_a(T FAR *p) { (void)p; return ++o.refs; } \
static ULONG API_ T##_r(T FAR *p) { (void)p; return release(); }
UNKNOWN(IOleObject)
UNKNOWN(IDataObject)
UNKNOWN(IPersistStorage)

/* ---- IOleObject ---- */

static HRESULT API_ oo_setsite(IOleObject FAR *p, LPOLECLIENTSITE s)
{
    (void)p;
    say("SetClientSite %d", s != NULL);
    if (s)
        s->lpVtbl->AddRef(s);
    if (o.site)
        o.site->lpVtbl->Release(o.site);
    o.site = s;
    return NOERROR;
}
static HRESULT API_ oo_getsite(IOleObject FAR *p, LPOLECLIENTSITE FAR *ps)
{
    (void)p;
    *ps = o.site;
    if (o.site)
        o.site->lpVtbl->AddRef(o.site);
    return NOERROR;
}
static HRESULT API_ oo_names(IOleObject FAR *p, LPCSTR a, LPCSTR b)
{
    (void)p;
    say("SetHostNames %s, %s", a, b ? b : (LPCSTR)"-");
    return NOERROR;
}
static HRESULT API_ oo_close(IOleObject FAR *p, DWORD how)
{
    HRESULT r;
    (void)p;
    say("Close %lu", how);
    o.refs++;
    if (how != OLECLOSE_NOSAVE && o.changed && o.site) {
        r = o.site->lpVtbl->SaveObject(o.site);
        say("SaveObject=%08lX", r);
    }
    if (o.dholder)
        o.dholder->lpVtbl->SendOnDataChange(o.dholder, (LPDATAOBJECT)&o.data, 0, ADVF_DATAONSTOP);
    if (o.holder)
        o.holder->lpVtbl->SendOnClose(o.holder);
    CoDisconnectObject((LPUNKNOWN)&o.ole, 0);
    release();
    return NOERROR;
}
static HRESULT API_ oo_setmk(IOleObject FAR *p, DWORD a, LPMONIKER m) { (void)p, (void)a, (void)m; return NOERROR; }
static HRESULT API_ oo_getmk(IOleObject FAR *p, DWORD a, DWORD b, LPMONIKER FAR *m) { (void)p, (void)a, (void)b; *m = NULL; return E_NOTIMPL_; }
static HRESULT API_ oo_init(IOleObject FAR *p, LPDATAOBJECT d, BOOL c, DWORD r) { (void)p, (void)d, (void)c, (void)r; return E_NOTIMPL_; }
static HRESULT API_ oo_clip(IOleObject FAR *p, DWORD r, LPDATAOBJECT FAR *d) { (void)p, (void)r; *d = NULL; return E_NOTIMPL_; }
static HRESULT API_ oo_verb(IOleObject FAR *p, LONG verb, LPMSG m, LPOLECLIENTSITE s, LONG i, HWND w, LPCRECT r)
{
    HRESULT h;
    (void)p, (void)i, (void)w;
    say("DoVerb %ld message %d site %d rect %d", verb, m ? m->message : 0, s != NULL, r ? r->right : 0);
    if (verb == 0 || verb == OLEIVERB_SHOW) {
        o.value += 10;
        if (o.site) {
            h = o.site->lpVtbl->ShowObject(o.site);
            say("ShowObject=%08lX", h);
        }
    } else if (verb == 1)
        o.value++;
    else if (verb != OLEIVERB_HIDE)
        return ResultFromScode(OLEOBJ_S_INVALIDVERB);
    changed();
    return NOERROR;
}
static HRESULT API_ oo_verbs(IOleObject FAR *p, IEnumOLEVERB FAR * FAR *e) { (void)p; *e = NULL; return ResultFromScode(OLE_S_USEREG); }
static HRESULT API_ oo_ok(IOleObject FAR *p) { (void)p; return NOERROR; }
static HRESULT API_ oo_class(IOleObject FAR *p, LPCLSID c) { (void)p; *c = CLSID_PAIR; return NOERROR; }
static HRESULT API_ oo_type(IOleObject FAR *p, DWORD a, LPSTR FAR *s) { (void)p, (void)a; *s = NULL; return ResultFromScode(OLE_S_USEREG); }
static HRESULT API_ oo_setext(IOleObject FAR *p, DWORD a, LPSIZEL s)
{
    (void)p;
    say("SetExtent %lu %ld,%ld", a, s->cx, s->cy);
    return NOERROR;
}
static HRESULT API_ oo_getext(IOleObject FAR *p, DWORD a, LPSIZEL s) { (void)p, (void)a; s->cx = 5000, s->cy = 2500; return NOERROR; }
static HRESULT API_ oo_advise(IOleObject FAR *p, LPADVISESINK s, DWORD FAR *c)
{
    (void)p;
    say("Advise");
    if (!o.holder && CreateOleAdviseHolder(&o.holder) != NOERROR)
        return ResultFromScode(E_OUTOFMEMORY);
    return o.holder->lpVtbl->Advise(o.holder, s, c);
}
static HRESULT API_ oo_unadvise(IOleObject FAR *p, DWORD c) { (void)p; return o.holder ? o.holder->lpVtbl->Unadvise(o.holder, c) : ResultFromScode(E_FAIL); }
static HRESULT API_ oo_enumadv(IOleObject FAR *p, LPENUMSTATDATA FAR *e) { (void)p; *e = NULL; return E_NOTIMPL_; }
static HRESULT API_ oo_misc(IOleObject FAR *p, DWORD a, DWORD FAR *s) { (void)p, (void)a; *s = 0; return ResultFromScode(OLE_S_USEREG); }
static HRESULT API_ oo_colors(IOleObject FAR *p, LPLOGPALETTE l) { (void)p; say("SetColorScheme %d", l ? l->palNumEntries : -1); return NOERROR; }

/* ---- IDataObject ---- */

static HRESULT API_ do_get(IDataObject FAR *p, LPFORMATETC f, LPSTGMEDIUM m)
{
    HRESULT r = get(f, m);
    (void)p;
    say("GetData %d=%08lX", f->cfFormat, r);
    return r;
}
static HRESULT API_ do_here(IDataObject FAR *p, LPFORMATETC f, LPSTGMEDIUM m) { (void)p, (void)f, (void)m; return E_NOTIMPL_; }
static HRESULT API_ do_query(IDataObject FAR *p, LPFORMATETC f)
{
    (void)p;
    return f->cfFormat == CF_TEXT || f->cfFormat == CF_METAFILEPICT ? NOERROR : ResultFromScode(S_FALSE);
}
static HRESULT API_ do_canon(IDataObject FAR *p, LPFORMATETC f, LPFORMATETC g) { (void)p; *g = *f; g->ptd = NULL; return ResultFromScode(DATA_S_SAMEFORMATETC); }
static HRESULT API_ do_set(IDataObject FAR *p, LPFORMATETC f, LPSTGMEDIUM m, BOOL rel)
{
    LPSTR s;
    DWORD v = 0;
    (void)p;
    if (f->cfFormat != CF_TEXT || m->tymed != TYMED_HGLOBAL)
        return ResultFromScode(DATA_E_FORMATETC);
    s = GlobalLock(m->hGlobal);
    say("SetData \"%s\" release %d", s, rel);
    for (; *s >= '0' && *s <= '9'; s++)
        v = v * 10 + *s - '0';
    GlobalUnlock(m->hGlobal);
    o.value = v;
    if (rel)
        ReleaseStgMedium(m);
    changed();
    return NOERROR;
}
static HRESULT API_ do_enum(IDataObject FAR *p, DWORD d, LPENUMFORMATETC FAR *e) { (void)p, (void)d; *e = NULL; return ResultFromScode(OLE_S_USEREG); }
static HRESULT API_ do_advise(IDataObject FAR *p, LPFORMATETC f, DWORD a, LPADVISESINK s, DWORD FAR *c)
{
    (void)p;
    say("DAdvise %d %lu", f->cfFormat, a);
    if (!o.dholder && CreateDataAdviseHolder(&o.dholder) != NOERROR)
        return ResultFromScode(E_OUTOFMEMORY);
    return o.dholder->lpVtbl->Advise(o.dholder, (LPDATAOBJECT)&o.data, f, a, s, c);
}
static HRESULT API_ do_unadvise(IDataObject FAR *p, DWORD c) { (void)p; return o.dholder ? o.dholder->lpVtbl->Unadvise(o.dholder, c) : ResultFromScode(E_FAIL); }
static HRESULT API_ do_enumadv(IDataObject FAR *p, LPENUMSTATDATA FAR *e) { (void)p; *e = NULL; return E_NOTIMPL_; }

/* ---- IPersistStorage ---- */

static HRESULT API_ ps_class(IPersistStorage FAR *p, LPCLSID c) { (void)p; *c = CLSID_PAIR; return NOERROR; }
static HRESULT API_ ps_dirty(IPersistStorage FAR *p) { (void)p; return o.changed ? NOERROR : ResultFromScode(S_FALSE); }
static HRESULT API_ ps_new(IPersistStorage FAR *p, LPSTORAGE s)
{
    (void)p;
    say("InitNew %d", s != NULL);
    o.value = 5;
    o.changed = TRUE;
    return NOERROR;
}
static HRESULT API_ ps_load(IPersistStorage FAR *p, LPSTORAGE s)
{
    LPSTREAM st;
    HRESULT r = s->lpVtbl->OpenStream(s, "Value", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &st);
    DWORD n = 0;
    (void)p;
    if (r == NOERROR) {
        r = st->lpVtbl->Read(st, &o.value, 4, &n);
        st->lpVtbl->Release(st);
    }
    say("Load=%08lX value %lu", r, o.value);
    o.changed = FALSE;
    return r;
}
static HRESULT API_ ps_save(IPersistStorage FAR *p, LPSTORAGE s, BOOL same)
{
    LPSTREAM st;
    DWORD n = 0;
    HRESULT r = s->lpVtbl->CreateStream(s, "Value", STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &st);
    (void)p;
    if (r == NOERROR) {
        r = st->lpVtbl->Write(st, &o.value, 4, &n);
        st->lpVtbl->Release(st);
    }
    say("Save=%08lX value %lu same %d", r, o.value, same);
    return r;
}
static HRESULT API_ ps_done(IPersistStorage FAR *p, LPSTORAGE s)
{
    (void)p;
    say("SaveCompleted %d", s != NULL);
    o.changed = FALSE;
    if (o.holder)
        o.holder->lpVtbl->SendOnSave(o.holder);
    return NOERROR;
}
static HRESULT API_ ps_off(IPersistStorage FAR *p) { (void)p; return NOERROR; }

static IOleObjectVtbl ov = { IOleObject_q, IOleObject_a, IOleObject_r, oo_setsite, oo_getsite, oo_names, oo_close, oo_setmk,
    oo_getmk, oo_init, oo_clip, oo_verb, oo_verbs, oo_ok, oo_ok, oo_class, oo_type, oo_setext, oo_getext, oo_advise, oo_unadvise,
    oo_enumadv, oo_misc, oo_colors };
static IDataObjectVtbl dv = { IDataObject_q, IDataObject_a, IDataObject_r, do_get, do_here, do_query, do_canon, do_set, do_enum,
    do_advise, do_unadvise, do_enumadv };
static IPersistStorageVtbl pv = { IPersistStorage_q, IPersistStorage_a, IPersistStorage_r, ps_class, ps_dirty, ps_new, ps_load,
    ps_save, ps_done, ps_off };

/* ---- the class ---- */

static HRESULT API_ cf_q(IClassFactory FAR *p, REFIID iid, LPVOID FAR *pp)
{
    *pp = is(iid, &I_Unknown) || is(iid, &I_ClassFactory) ? p : NULL;
    return *pp ? NOERROR : ResultFromScode(E_NOINTERFACE);
}
static ULONG API_ cf_ref(IClassFactory FAR *p) { (void)p; return 1; }
static HRESULT API_ cf_create(IClassFactory FAR *p, LPUNKNOWN outer, REFIID iid, LPVOID FAR *pp)
{
    HRESULT r;
    (void)p;
    o.ole = &ov, o.data = &dv, o.ps = &pv;
    o.refs = 0;
    r = query(iid, pp);
    say("CreateInstance outer %d=%08lX", outer != NULL, r);
    return r;
}
static HRESULT API_ cf_lock(IClassFactory FAR *p, BOOL l) { (void)p; say("LockServer %d", l); return NOERROR; }
static IClassFactoryVtbl cv = { cf_q, cf_ref, cf_ref, cf_create, cf_lock };
static IClassFactory cf = { &cv };

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    MSG m;
    HRESULT r;
    (void)inst, (void)prev, (void)show;
    SetMessageQueue(96);
    say("started with \"%s\"", cmd);
    OleInitialize(NULL);
    r = CoRegisterClassObject(&CLSID_PAIR, (LPUNKNOWN)&cf, CLSCTX_LOCAL_SERVER, REGCLS_SINGLEUSE, &reg);
    say("registered %08lX", r);
    while (GetMessage(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    CoRevokeClassObject(reg);
    OleUninitialize();
    say("ended");
    return 0;
}
