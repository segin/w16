/* pair_cli.c - the OLE 2 test pair's container: embeds an object of pair_srv.c,
 * changes it, saves it, loads and runs it again, and says what comes of it. */
#define LOGNAME "C:\\PAIR_CLI.LOG"
#include "pair.h"

static DWORD refs = 1;
static LPSTORAGE stg;
static LPOLEOBJECT obj;
static int changes, views, saves, closes;

static HRESULT query(REFIID iid, LPVOID FAR *pp);
#define UNKNOWN(T) \
static HRESULT API_ T##_q(T FAR *p, REFIID iid, LPVOID FAR *pp) { (void)p; return query(iid, pp); } \
static ULONG API_ T##_a(T FAR *p) { (void)p; return ++refs; } \
static ULONG API_ T##_r(T FAR *p) { (void)p; return --refs; }
UNKNOWN(IOleClientSite)
UNKNOWN(IAdviseSink)

static HRESULT save(void)
{
    LPPERSISTSTORAGE ps;
    HRESULT r = obj->lpVtbl->QueryInterface(obj, &I_PersistStorage, (LPVOID FAR *)&ps);
    if (r != NOERROR)
        return r;
    r = OleSave(ps, stg, TRUE);
    if (r == NOERROR)
        r = ps->lpVtbl->SaveCompleted(ps, NULL);
    ps->lpVtbl->Release(ps);
    return r;
}
static HRESULT API_ cs_save(IOleClientSite FAR *p)
{
    HRESULT r = save();
    (void)p;
    say("  site: SaveObject=%08lX", r);
    return r;
}
static HRESULT API_ cs_mk(IOleClientSite FAR *p, DWORD a, DWORD b, LPMONIKER FAR *m) { (void)p, (void)a, (void)b; *m = NULL; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ cs_cont(IOleClientSite FAR *p, LPOLECONTAINER FAR *c) { (void)p; *c = NULL; return ResultFromScode(E_NOTIMPL); }
static HRESULT API_ cs_show(IOleClientSite FAR *p) { (void)p; say("  site: ShowObject"); return NOERROR; }
static HRESULT API_ cs_onshow(IOleClientSite FAR *p, BOOL b) { (void)p; say("  site: OnShowWindow %d", b); return NOERROR; }
static HRESULT API_ cs_layout(IOleClientSite FAR *p) { (void)p; return ResultFromScode(E_NOTIMPL); }
static IOleClientSiteVtbl sv = { IOleClientSite_q, IOleClientSite_a, IOleClientSite_r, cs_save, cs_mk, cs_cont, cs_show, cs_onshow, cs_layout };
static IOleClientSite site = { &sv };

static void API_ as_data(IAdviseSink FAR *p, LPFORMATETC f, LPSTGMEDIUM m)
{
    LPSTR s = m->tymed == TYMED_HGLOBAL ? GlobalLock(m->hGlobal) : (LPSTR)"-";
    (void)p;
    say("  sink: OnDataChange %d %lu \"%s\"", f->cfFormat, m->tymed, s);
    if (m->tymed == TYMED_HGLOBAL)
        GlobalUnlock(m->hGlobal);
    changes++;
}
static void API_ as_view(IAdviseSink FAR *p, DWORD a, LONG i) { (void)p, (void)a, (void)i; views++; }
static void API_ as_rename(IAdviseSink FAR *p, LPMONIKER m) { (void)p, (void)m; }
static void API_ as_save(IAdviseSink FAR *p) { (void)p; say("  sink: OnSave"); saves++; }
static void API_ as_close(IAdviseSink FAR *p) { (void)p; say("  sink: OnClose"); closes++; }
static IAdviseSinkVtbl av = { IAdviseSink_q, IAdviseSink_a, IAdviseSink_r, as_data, as_view, as_rename, as_save, as_close };
static IAdviseSink sink = { &av };

static HRESULT query(REFIID iid, LPVOID FAR *pp)
{
    *pp = is(iid, &I_Unknown) || is(iid, &I_OleClientSite) ? (LPVOID)&site : is(iid, &I_AdviseSink) ? (LPVOID)&sink : NULL;
    if (!*pp)
        return ResultFromScode(E_NOINTERFACE);
    refs++;
    return NOERROR;
}

/* lets the other one talk */
static void wait(WORD ms)
{
    DWORD t = GetTickCount();
    MSG m;
    while (GetTickCount() - t < ms)
        if (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
}

/* what the cache draws: the black pixels of a small picture */
static int drawn(void)
{
    HDC s = GetDC(NULL), h = CreateCompatibleDC(s);
    HBITMAP b = CreateBitmap(100, 50, 1, 1, NULL), was = SelectObject(h, b);
    RECT r;
    HRESULT k;
    int x, y, n = 0;
    SetRect(&r, 0, 0, 100, 50);
    PatBlt(h, 0, 0, 100, 50, WHITENESS);
    SetRect(&r, 5, 5, 95, 45);
    k = OleDraw((LPUNKNOWN)obj, DVASPECT_CONTENT, h, &r);
    for (y = 0; y < 50; y++)
        for (x = 0; x < 100; x++)
            n += GetPixel(h, x, y) == 0;
    SelectObject(h, was);
    DeleteObject(b);
    DeleteDC(h);
    ReleaseDC(NULL, s);
    say("OleDraw=%08lX, %d black", k, n);
    return n;
}

static void text(void)
{
    LPDATAOBJECT d;
    FORMATETC f = { CF_TEXT, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM m;
    HRESULT r = obj->lpVtbl->QueryInterface(obj, &I_DataObject, (LPVOID FAR *)&d);
    if (r != NOERROR) {
        say("no IDataObject: %08lX", r);
        return;
    }
    m.tymed = 0;
    r = d->lpVtbl->GetData(d, &f, &m);
    say("GetData=%08lX %s", r, r == NOERROR ? GlobalLock(m.hGlobal) : (LPSTR)"-");
    if (r == NOERROR) {
        GlobalUnlock(m.hGlobal);
        ReleaseStgMedium(&m);
    }
    d->lpVtbl->Release(d);
}

static void advise(void)
{
    LPDATAOBJECT d;
    FORMATETC f = { CF_TEXT, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    DWORD c = 0;
    HRESULT r = obj->lpVtbl->Advise(obj, &sink, &c);
    say("Advise=%08lX", r);
    if (obj->lpVtbl->QueryInterface(obj, &I_DataObject, (LPVOID FAR *)&d) == NOERROR) {
        r = d->lpVtbl->DAdvise(d, &f, 0, &sink, &c);
        say("DAdvise=%08lX", r);
        d->lpVtbl->Release(d);
    }
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    static const char key[] = "CLSID\\{16160001-1616-1616-8000-161616161616}";
    char sub[80];
    LPLOCKBYTES lb;
    LPDATAOBJECT d;
    FORMATETC f = { CF_TEXT, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM med;
    SIZEL z;
    LPSTR name = NULL;
    MSG click;
    RECT rc;
    HRESULT r;
    (void)inst, (void)prev, (void)cmd, (void)show;
    SetMessageQueue(96);
#define REG(s, v) (wsprintf(sub, "%s%s", (LPSTR)key, (LPSTR)(s)), RegSetValue(HKEY_CLASSES_ROOT, sub, REG_SZ, v, lstrlen(v)))
    REG("", "w16 test object");
    REG("\\LocalServer", "C:\\PAIR_SRV.EXE");
    REG("\\InprocHandler", "ole2.dll");
    REG("\\ProgID", "w16.Pair");
    REG("\\Verb\\0", "&Edit,0,2");
    REG("\\MiscStatus", "0");
    REG("\\Insertable", "");
    RegSetValue(HKEY_CLASSES_ROOT, "w16.Pair", REG_SZ, "w16 test object", 15);
    RegSetValue(HKEY_CLASSES_ROOT, "w16.Pair\\CLSID", REG_SZ, key + 6, 38);
    r = OleInitialize(NULL);
    say("OleInitialize=%08lX", r);
    CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
    r = StgCreateDocfileOnILockBytes(lb, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_DIRECT, 0, &stg);
    say("storage %08lX", r);

    say("1. a new object");
    r = OleCreate(&CLSID_PAIR, &I_OleObject, OLERENDER_DRAW, NULL, &site, stg, (LPVOID FAR *)&obj);
    say("OleCreate=%08lX", r);
    if (r != NOERROR)
        goto out;
    OleSetContainedObject((LPUNKNOWN)obj, TRUE);
    advise();
    obj->lpVtbl->SetHostNames(obj, "Container", "Document");
    drawn();
    text();
    z.cx = z.cy = 0;
    r = obj->lpVtbl->GetExtent(obj, DVASPECT_CONTENT, &z);
    say("GetExtent=%08lX %ld,%ld", r, z.cx, z.cy);
    z.cx = 1234, z.cy = 567;
    say("SetExtent=%08lX", obj->lpVtbl->SetExtent(obj, DVASPECT_CONTENT, &z));
    r = obj->lpVtbl->GetUserType(obj, USERCLASSTYPE_FULL, &name);
    say("GetUserType=%08lX %s", r, name ? name : (LPSTR)"-");

    say("2. its verbs");
    click.hwnd = 0, click.message = WM_LBUTTONDBLCLK, click.wParam = 1, click.lParam = 0x00100020L, click.time = 1;
    click.pt.x = -5, click.pt.y = 7;
    SetRect(&rc, 1, 2, 300, 200);
    r = obj->lpVtbl->DoVerb(obj, 0, &click, &site, -1, 0, &rc);
    say("DoVerb 0=%08lX", r);
    wait(500);
    r = obj->lpVtbl->DoVerb(obj, 1, NULL, &site, -1, 0, NULL);
    say("DoVerb 1=%08lX", r);
    wait(500);
    text();
    drawn();

    say("3. data for it");
    if (obj->lpVtbl->QueryInterface(obj, &I_DataObject, (LPVOID FAR *)&d) == NOERROR) {
        med.tymed = TYMED_HGLOBAL;
        med.pUnkForRelease = NULL;
        med.hGlobal = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, 8);
        lstrcpy(GlobalLock(med.hGlobal), "777");
        GlobalUnlock(med.hGlobal);
        r = d->lpVtbl->SetData(d, &f, &med, FALSE);
        say("SetData=%08lX", r);
        ReleaseStgMedium(&med);
        d->lpVtbl->Release(d);
    }
    wait(500);
    say("IsRunning %d", OleIsRunning(obj));

    say("4. saved and closed");
    say("save=%08lX", save());
    wait(300);
    obj->lpVtbl->DoVerb(obj, 1, NULL, &site, -1, 0, NULL);
    r = obj->lpVtbl->Close(obj, OLECLOSE_SAVEIFDIRTY);
    say("Close=%08lX", r);
    wait(700);
    say("IsRunning %d", OleIsRunning(obj));
    drawn();
    say("release %lu", obj->lpVtbl->Release(obj));

    say("5. loaded and run again");
    r = OleLoad(stg, &I_OleObject, &site, (LPVOID FAR *)&obj);
    say("OleLoad=%08lX", r);
    if (r == NOERROR) {
        say("IsRunning %d", OleIsRunning(obj));
        drawn();
        r = OleRun((LPUNKNOWN)obj);
        say("OleRun=%08lX, IsRunning %d", r, OleIsRunning(obj));
        advise();
        text();
        r = obj->lpVtbl->DoVerb(obj, 1, NULL, &site, -1, 0, NULL);
        say("DoVerb 1=%08lX", r);
        wait(500);
        text();
        say("Close=%08lX", obj->lpVtbl->Close(obj, OLECLOSE_NOSAVE));
        wait(700);
        say("release %lu", obj->lpVtbl->Release(obj));
    }
    say("told: %d changes, %d saves, %d closes", changes, saves, closes);
out:
    stg->lpVtbl->Release(stg);
    lb->lpVtbl->Release(lb);
    CoDisconnectObject((LPUNKNOWN)&site, 0);
    OleUninitialize();
    say("references left: %lu", refs);
    say("DONE");
    return 0;
}
