/**
 * @file w32ro.c
 * @brief W32RO.EXE: a Win32 probe of Win32s's RICHEDIT with an OLE object
 *        in its text.
 *
 * A RICHEDIT control gets an IRichEditOleCallback of the probe's (each call
 * logged; GetNewStorage a compound file on global memory) and, through
 * EM_GETOLEINTERFACE's IRichEditOle, a static object made by
 * OleCreateStaticFromData from a data object of the probe's (a metafile:
 * a rectangle and a cross, 1000 by 500 HIMETRIC) inserted at the caret
 * in "Before after". Logged: each step's HRESULT, the object and link
 * counts, GetObject's REOBJECT, the text, the selection type with the
 * object selected, positions, the RTF and text written; the control is
 * left on the screen. C:\W32RO.LOG. Built and run by
 * tests/win32s/w32rorun.sh.
 */
#define COBJMACROS
#include <windows.h>
#include <ole2.h>
#include <richedit.h>
#include <richole.h>

static HANDLE lf;
static HWND re;

/* (no C library: IsEqualGUID is memcmp) */
int memcmp(const void *a, const void *b, size_t n)
{
    const BYTE *x = (const BYTE *)a, *y = (const BYTE *)b;
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x < *y ? -1 : 1;
    return 0;
}

void *memset(void *d, int c, size_t n)
{
    BYTE *x = (BYTE *)d;
    while (n--)
        *x++ = (BYTE)c;
    return d;
}

/**
 * @brief A log line (written through: a fault later still leaves it).
 */
static void put(const char *s)
{
    DWORD n;
    HANDLE f = CreateFileA("C:\\W32RO.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, s, lstrlenA(s), &n, NULL);
    WriteFile(f, "\r\n", 2, &n, NULL);
    CloseHandle(f);
}

static void line(const char *what, DWORD v)
{
    char b[200];
    wsprintfA(b, "%s %08lX", what, v);
    put(b);
}

/**
 * @brief Bytes logged with the unprintable ones as \xNN, at most 1500.
 */
static void text(const char *what, const char *s, int n)
{
    static char b[8000];
    int k = wsprintfA(b, "%s [", what), i;
    for (i = 0; i < n && i < 1500; i++) {
        BYTE c = (BYTE)s[i];
        if (c >= 32 && c < 127 && c != '\\')
            b[k++] = (char)c;
        else if (c == '\\') {
            b[k++] = '\\';
            b[k++] = '\\';
        } else
            k += wsprintfA(b + k, "\\x%02X", c);
    }
    if (n > 1500)
        k += wsprintfA(b + k, "...(%d)", n);
    b[k++] = ']';
    b[k] = 0;
    put(b);
}

static LRESULT msg(UINT m, WPARAM w, LPARAM l)
{
    return SendMessageA(re, m, w, l);
}

/* ---- the IRichEditOleCallback ---- */

static const IID iid_cb = { 0x00020D03, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };

static HRESULT STDMETHODCALLTYPE cb_qi(IRichEditOleCallback *t, REFIID r, void **o)
{
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &iid_cb)) {
        *o = t;
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE cb_addref(IRichEditOleCallback *t)
{
    (void)t;
    return 2;
}

static ULONG STDMETHODCALLTYPE cb_release(IRichEditOleCallback *t)
{
    (void)t;
    return 1;
}

/** A compound file on global memory. */
static IStorage *new_storage(void)
{
    ILockBytes *lb = NULL;
    IStorage *s = NULL;
    if (CreateILockBytesOnHGlobal(NULL, TRUE, &lb) == S_OK) {
        StgCreateDocfileOnILockBytes(lb, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &s);
        ILockBytes_Release(lb);
    }
    return s;
}

static HRESULT STDMETHODCALLTYPE cb_getnewstorage(IRichEditOleCallback *t, LPSTORAGE *s)
{
    (void)t;
    *s = new_storage();
    line("cb.GetNewStorage", *s != NULL);
    return *s ? S_OK : E_OUTOFMEMORY;
}

static HRESULT STDMETHODCALLTYPE cb_getinplacecontext(IRichEditOleCallback *t, LPOLEINPLACEFRAME *f,
                                                      LPOLEINPLACEUIWINDOW *d, LPOLEINPLACEFRAMEINFO i)
{
    (void)t, (void)i;
    put("cb.GetInPlaceContext");
    *f = NULL;
    *d = NULL;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE cb_showcontainerui(IRichEditOleCallback *t, BOOL f)
{
    (void)t;
    line("cb.ShowContainerUI", f);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE cb_queryinsertobject(IRichEditOleCallback *t, LPCLSID c, LPSTORAGE s, LONG cp)
{
    char b[120];
    (void)t;
    wsprintfA(b, "cb.QueryInsertObject clsid=%08lX stg=%d cp=%ld", c ? c->Data1 : 0xFFFFFFFFUL, s != NULL, cp);
    put(b);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE cb_deleteobject(IRichEditOleCallback *t, LPOLEOBJECT o)
{
    (void)t;
    line("cb.DeleteObject", o != NULL);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE cb_queryacceptdata(IRichEditOleCallback *t, LPDATAOBJECT d, CLIPFORMAT *f,
                                                    DWORD op, BOOL really, HGLOBAL mf)
{
    char b[120];
    (void)t;
    wsprintfA(b, "cb.QueryAcceptData data=%d cf=%u op=%lu really=%d mf=%d", d != NULL, f ? *f : 0xFFFF, op, really,
              mf != NULL);
    put(b);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE cb_contexthelp(IRichEditOleCallback *t, BOOL f)
{
    (void)t;
    line("cb.ContextSensitiveHelp", f);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE cb_getclipboarddata(IRichEditOleCallback *t, CHARRANGE *r, DWORD op,
                                                     LPDATAOBJECT *d)
{
    char b[120];
    (void)t;
    wsprintfA(b, "cb.GetClipboardData %ld-%ld op=%lu", r ? r->cpMin : -1L, r ? r->cpMax : -1L, op);
    put(b);
    *d = NULL;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE cb_getdragdropeffect(IRichEditOleCallback *t, BOOL drag, DWORD keys, LPDWORD e)
{
    (void)t;
    line("cb.GetDragDropEffect", drag);
    (void)keys, (void)e;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE cb_getcontextmenu(IRichEditOleCallback *t, WORD type, LPOLEOBJECT o, CHARRANGE *r,
                                                   HMENU *m)
{
    (void)t, (void)o, (void)r;
    line("cb.GetContextMenu", type);
    *m = NULL;
    return S_OK;
}

static IRichEditOleCallbackVtbl cbv = {
    cb_qi, cb_addref, cb_release, cb_getnewstorage, cb_getinplacecontext, cb_showcontainerui,
    cb_queryinsertobject, cb_deleteobject, cb_queryacceptdata, cb_contexthelp, cb_getclipboarddata,
    cb_getdragdropeffect, cb_getcontextmenu
};
static IRichEditOleCallback cb = { &cbv };

/* ---- the data object: a metafile picture ---- */

static HMETAFILE mf;

static HRESULT STDMETHODCALLTYPE do_qi(IDataObject *t, REFIID r, void **o)
{
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &IID_IDataObject)) {
        *o = t;
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE do_addref(IDataObject *t)
{
    (void)t;
    return 2;
}

static ULONG STDMETHODCALLTYPE do_release(IDataObject *t)
{
    (void)t;
    return 1;
}

static HRESULT STDMETHODCALLTYPE do_getdata(IDataObject *t, FORMATETC *f, STGMEDIUM *m)
{
    HGLOBAL g;
    METAFILEPICT *p;
    (void)t;
    if (f->cfFormat != CF_METAFILEPICT || !(f->tymed & TYMED_MFPICT))
        return DV_E_FORMATETC;
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof *p);
    p = (METAFILEPICT *)GlobalLock(g);
    p->mm = MM_ANISOTROPIC;
    p->xExt = 1000;
    p->yExt = 500;
    p->hMF = CopyMetaFileA(mf, NULL);
    GlobalUnlock(g);
    m->tymed = TYMED_MFPICT;
    m->hGlobal = g;
    m->pUnkForRelease = NULL;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE do_getdatahere(IDataObject *t, FORMATETC *f, STGMEDIUM *m)
{
    (void)t, (void)f, (void)m;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE do_querygetdata(IDataObject *t, FORMATETC *f)
{
    (void)t;
    return f->cfFormat == CF_METAFILEPICT && (f->tymed & TYMED_MFPICT) ? S_OK : DV_E_FORMATETC;
}

static HRESULT STDMETHODCALLTYPE do_canonical(IDataObject *t, FORMATETC *a, FORMATETC *b)
{
    (void)t, (void)a;
    b->ptd = NULL;
    return DATA_S_SAMEFORMATETC;
}

static HRESULT STDMETHODCALLTYPE do_setdata(IDataObject *t, FORMATETC *f, STGMEDIUM *m, BOOL r)
{
    (void)t, (void)f, (void)m, (void)r;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE do_enumformatetc(IDataObject *t, DWORD d, IEnumFORMATETC **e)
{
    (void)t, (void)d;
    *e = NULL;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE do_dadvise(IDataObject *t, FORMATETC *f, DWORD a, IAdviseSink *s, DWORD *c)
{
    (void)t, (void)f, (void)a, (void)s;
    *c = 0;
    return OLE_E_ADVISENOTSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE do_dunadvise(IDataObject *t, DWORD c)
{
    (void)t, (void)c;
    return OLE_E_ADVISENOTSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE do_enumdadvise(IDataObject *t, IEnumSTATDATA **e)
{
    (void)t;
    *e = NULL;
    return OLE_E_ADVISENOTSUPPORTED;
}

static IDataObjectVtbl dov = {
    do_qi, do_addref, do_release, do_getdata, do_getdatahere, do_querygetdata, do_canonical, do_setdata,
    do_enumformatetc, do_dadvise, do_dunadvise, do_enumdadvise
};
static IDataObject dobj = { &dov };

/* ---- streams ---- */

static char sbuf[16000];
static int slen, scalls;

static DWORD CALLBACK out_cb(DWORD c, LPBYTE p, LONG n, LONG *done)
{
    (void)c;
    scalls++;
    if (slen + n > (LONG)sizeof sbuf - 1)
        n = sizeof sbuf - 1 - slen;
    CopyMemory(sbuf + slen, p, n);
    slen += n;
    *done = n;
    return 0;
}

static int hexv(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/**
 * @brief A \pict's bytes past its metafile's own size (the header's
 *        mtSize, in words) written as x: 3.1 writes more than the
 *        metafile, from memory of its own (W32RO: 192 bytes for 146).
 */
static void mask_pict(void)
{
    int i = 0, k, digits = 0;
    unsigned long size = 0;
    char *p;
    for (p = sbuf; p + 8 < sbuf + slen; p++)
        if (!memcmp(p, "pichgoal", 8))
            break;
    if (p + 8 >= sbuf + slen)
        return;
    i = (int)(p - sbuf) + 8;
    while (i < slen && sbuf[i] != '\r')
        i++;
    for (k = i; k < slen && sbuf[k] != '}'; k++) {
        int v = hexv(sbuf[k]);
        if (v < 0)
            continue;
        /* (mtSize: bytes 6 to 9, little-endian, digits 12 to 19) */
        if (digits >= 12 && digits < 20)
            size |= (unsigned long)v << (((digits - 12) / 2) * 8 + ((digits & 1) ? 0 : 4));
        if (digits >= 20 && (unsigned long)digits >= size * 4)
            sbuf[k] = 'x';
        digits++;
    }
}

static void streamout(const char *what, UINT fmt)
{
    EDITSTREAM es;
    char b[100];
    LRESULT r;
    slen = scalls = 0;
    es.dwCookie = 0;
    es.dwError = 0;
    es.pfnCallback = (EDITSTREAMCALLBACK)out_cb;
    r = msg(EM_STREAMOUT, fmt, (LPARAM)&es);
    wsprintfA(b, "%s ret=%ld err=%lu calls=%d len=%d", what, (long)r, es.dwError, scalls, slen);
    put(b);
    mask_pict();
    text("  data", sbuf, slen);
}

static void sel(const char *what)
{
    CHARRANGE cr;
    char b[120];
    msg(EM_EXGETSEL, 0, (LPARAM)&cr);
    wsprintfA(b, "%s %ld-%ld type=%04lX", what, cr.cpMin, cr.cpMax, (DWORD)msg(EM_SELECTIONTYPE, 0, 0));
    put(b);
}

static void pos(const char *what, LONG cp)
{
    POINTL pt;
    char b[80];
    pt.x = pt.y = -1;
    msg(EM_POSFROMCHAR, (WPARAM)&pt, cp);
    wsprintfA(b, "%s.%ld %ld,%ld", what, cp, pt.x, pt.y);
    put(b);
}

/**
 * @brief A metafile's bits logged (GetMetaFileBitsEx's count, its bytes).
 */
static void mfbits(const char *what, HMETAFILE h)
{
    static BYTE bits[512];
    static char b[1300];
    UINT k = GetMetaFileBitsEx(h, sizeof bits, bits), i, own;
    int j = wsprintfA(b, "%s %u ", what, k);
    /* (past the metafile's own size, mtSize words: x, the block's rest) */
    own = k >= 10 ? (UINT)(*(DWORD *)(bits + 6) * 2) : k;
    for (i = 0; i < k && i < sizeof bits && j < (int)sizeof b - 3; i++)
        j += i < own ? wsprintfA(b + j, "%02X", bits[i]) : wsprintfA(b + j, "xx");
    put(b);
}


/* ---- a logging IOleObject: every call RICHEDIT makes on an object
   logged ("spy.<method> ..."), then passed to the real object it wraps
   (activation: what the control does on a double click and on Enter) ---- */
static IOleObject *spy_in;
static IOleObject spy;

static HRESULT spy_log(const char *m, HRESULT hr)
{
    char b[80];
    wsprintfA(b, "spy.%s %08lX", m, hr);
    put(b);
    return hr;
}

static HRESULT STDMETHODCALLTYPE spy_qi(IOleObject *t, REFIID r, void **o)
{
    char b[80];
    (void)t;
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &IID_IOleObject)) {
        *o = &spy;
        wsprintfA(b, "spy.QueryInterface %08lX self", r->Data1);
        put(b);
        return S_OK;
    }
    wsprintfA(b, "spy.QueryInterface %08lX", r->Data1);
    put(b);
    return IOleObject_QueryInterface(spy_in, r, o);
}
static ULONG STDMETHODCALLTYPE spy_addref(IOleObject *t) { (void)t; return 2; }
static ULONG STDMETHODCALLTYPE spy_release(IOleObject *t) { (void)t; return 1; }
static HRESULT STDMETHODCALLTYPE spy_setclientsite(IOleObject *t, IOleClientSite *c)
{
    (void)t;
    put(c ? "spy.SetClientSite site" : "spy.SetClientSite null");
    return spy_log("SetClientSite", IOleObject_SetClientSite(spy_in, c));
}
static HRESULT STDMETHODCALLTYPE spy_getclientsite(IOleObject *t, IOleClientSite **c)
{
    (void)t;
    return spy_log("GetClientSite", IOleObject_GetClientSite(spy_in, c));
}
static HRESULT STDMETHODCALLTYPE spy_sethostnames(IOleObject *t, LPCOLESTR a, LPCOLESTR b)
{
    (void)t;
    return spy_log("SetHostNames", IOleObject_SetHostNames(spy_in, a, b));
}
static HRESULT STDMETHODCALLTYPE spy_close(IOleObject *t, DWORD o)
{
    char b[40];
    (void)t;
    wsprintfA(b, "spy.Close option=%lu", o);
    put(b);
    return spy_log("Close", IOleObject_Close(spy_in, o));
}
static HRESULT STDMETHODCALLTYPE spy_setmoniker(IOleObject *t, DWORD w, IMoniker *m)
{
    (void)t;
    return spy_log("SetMoniker", IOleObject_SetMoniker(spy_in, w, m));
}
static HRESULT STDMETHODCALLTYPE spy_getmoniker(IOleObject *t, DWORD a, DWORD w, IMoniker **m)
{
    (void)t;
    return spy_log("GetMoniker", IOleObject_GetMoniker(spy_in, a, w, m));
}
static HRESULT STDMETHODCALLTYPE spy_initfromdata(IOleObject *t, IDataObject *d, BOOL c, DWORD r)
{
    (void)t;
    return spy_log("InitFromData", IOleObject_InitFromData(spy_in, d, c, r));
}
static HRESULT STDMETHODCALLTYPE spy_getclipboarddata(IOleObject *t, DWORD r, IDataObject **d)
{
    (void)t;
    return spy_log("GetClipboardData", IOleObject_GetClipboardData(spy_in, r, d));
}
static HRESULT STDMETHODCALLTYPE spy_doverb(IOleObject *t, LONG v, LPMSG m, IOleClientSite *c, LONG l, HWND h,
                                            LPCRECT r)
{
    char b[200];
    (void)t;
    wsprintfA(b, "spy.DoVerb verb=%ld msg=%04X site=%d lindex=%ld hwnd=%d rect=%d,%d,%d,%d", v,
              m ? m->message : 0xFFFF, c != NULL, l, h == re, r ? r->left : -1, r ? r->top : -1,
              r ? r->right : -1, r ? r->bottom : -1);
    put(b);
    return spy_log("DoVerb", IOleObject_DoVerb(spy_in, v, m, c, l, h, r));
}
static HRESULT STDMETHODCALLTYPE spy_enumverbs(IOleObject *t, IEnumOLEVERB **e)
{
    (void)t;
    return spy_log("EnumVerbs", IOleObject_EnumVerbs(spy_in, e));
}
static HRESULT STDMETHODCALLTYPE spy_update(IOleObject *t)
{
    (void)t;
    return spy_log("Update", IOleObject_Update(spy_in));
}
static HRESULT STDMETHODCALLTYPE spy_isuptodate(IOleObject *t)
{
    (void)t;
    return spy_log("IsUpToDate", IOleObject_IsUpToDate(spy_in));
}
static HRESULT STDMETHODCALLTYPE spy_getuserclassid(IOleObject *t, CLSID *c)
{
    (void)t;
    return spy_log("GetUserClassID", IOleObject_GetUserClassID(spy_in, c));
}
static HRESULT STDMETHODCALLTYPE spy_getusertype(IOleObject *t, DWORD f, LPOLESTR *u)
{
    char b[40];
    (void)t;
    wsprintfA(b, "spy.GetUserType form=%lu", f);
    put(b);
    return spy_log("GetUserType", IOleObject_GetUserType(spy_in, f, u));
}
static HRESULT STDMETHODCALLTYPE spy_setextent(IOleObject *t, DWORD a, SIZEL *z)
{
    (void)t;
    return spy_log("SetExtent", IOleObject_SetExtent(spy_in, a, z));
}
static HRESULT STDMETHODCALLTYPE spy_getextent(IOleObject *t, DWORD a, SIZEL *z)
{
    char b[40];
    (void)t;
    wsprintfA(b, "spy.GetExtent aspect=%lu", a);
    put(b);
    return spy_log("GetExtent", IOleObject_GetExtent(spy_in, a, z));
}
static HRESULT STDMETHODCALLTYPE spy_advise(IOleObject *t, IAdviseSink *s, DWORD *c)
{
    (void)t;
    return spy_log("Advise", IOleObject_Advise(spy_in, s, c));
}
static HRESULT STDMETHODCALLTYPE spy_unadvise(IOleObject *t, DWORD c)
{
    (void)t;
    return spy_log("Unadvise", IOleObject_Unadvise(spy_in, c));
}
static HRESULT STDMETHODCALLTYPE spy_enumadvise(IOleObject *t, IEnumSTATDATA **e)
{
    (void)t;
    return spy_log("EnumAdvise", IOleObject_EnumAdvise(spy_in, e));
}
static HRESULT STDMETHODCALLTYPE spy_getmiscstatus(IOleObject *t, DWORD a, DWORD *st)
{
    char b[60];
    HRESULT hr;
    (void)t;
    hr = IOleObject_GetMiscStatus(spy_in, a, st);
    wsprintfA(b, "spy.GetMiscStatus aspect=%lu %08lX status=%08lX", a, hr, st ? *st : 0);
    put(b);
    return hr;
}
static HRESULT STDMETHODCALLTYPE spy_setcolorscheme(IOleObject *t, LOGPALETTE *l)
{
    (void)t;
    return spy_log("SetColorScheme", IOleObject_SetColorScheme(spy_in, l));
}
static IOleObjectVtbl spyv = {
    spy_qi, spy_addref, spy_release, spy_setclientsite, spy_getclientsite, spy_sethostnames, spy_close,
    spy_setmoniker, spy_getmoniker, spy_initfromdata, spy_getclipboarddata, spy_doverb, spy_enumverbs,
    spy_update, spy_isuptodate, spy_getuserclassid, spy_getusertype, spy_setextent, spy_getextent,
    spy_advise, spy_unadvise, spy_enumadvise, spy_getmiscstatus, spy_setcolorscheme
};
static IOleObject spy = { &spyv };

/** @brief A mouse message at a client point of the control. */
static void click(UINT m, int x, int y)
{
    SendMessageA(re, m, m == WM_LBUTTONUP ? 0 : MK_LBUTTON, MAKELPARAM(x, y));
}

static LRESULT CALLBACK frame_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProcA(h, m, w, l);
}

void w32romain(void)
{
    WNDCLASSA wc;
    HWND frame;
    IRichEditOle *ro = NULL;
    IOleClientSite *site = NULL;
    IStorage *stg;
    IOleObject *obj = NULL;
    FORMATETC fe;
    REOBJECT r;
    HRESULT hr;
    char b[700];
    char t[200];
    int n;
    MSG m;
    DWORD start;
    HDC dc;

    DeleteFileA("C:\\W32RO.LOG");
    put("W32RO start");
    line("oleinit", OleInitialize(NULL));
    line("load", LoadLibraryA("RICHED32.DLL") != NULL);
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = frame_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "W32ROF";
    RegisterClassA(&wc);
    frame = CreateWindowA("W32ROF", "W32RO", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 440, 300, NULL, NULL,
                          wc.hInstance, NULL);
    re = CreateWindowExA(0, "RICHEDIT", "", WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE, 8, 8, 400, 240, frame,
                         (HMENU)77, wc.hInstance, NULL);
    line("create", re != NULL);
    {
        CHARFORMATA cf;
        ZeroMemory(&cf, sizeof cf);
        cf.cbSize = sizeof cf;
        cf.dwMask = CFM_FACE | CFM_SIZE | CFM_BOLD;
        cf.yHeight = 200;
        lstrcpyA(cf.szFaceName, "MS Sans Serif");
        msg(EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&cf);
    }
    SendMessageA(re, WM_SETTEXT, 0, (LPARAM)"Before after");
    line("setolecallback", (DWORD)msg(EM_SETOLECALLBACK, 0, (LPARAM)&cb));
    line("getoleinterface", (DWORD)msg(EM_GETOLEINTERFACE, 0, (LPARAM)&ro));
    if (!ro)
        goto end;
    line("objects", (DWORD)ro->lpVtbl->GetObjectCount(ro));
    hr = ro->lpVtbl->GetClientSite(ro, &site);
    wsprintfA(b, "getclientsite %08lX site=%d", hr, site != NULL);
    put(b);
    /* the metafile */
    dc = CreateMetaFileA(NULL);
    SetWindowOrgEx(dc, 0, 0, NULL);
    SetWindowExtEx(dc, 100, 50, NULL);
    Rectangle(dc, 0, 0, 100, 50);
    MoveToEx(dc, 0, 0, NULL);
    LineTo(dc, 100, 50);
    MoveToEx(dc, 100, 0, NULL);
    LineTo(dc, 0, 50);
    mf = CloseMetaFile(dc);
    mfbits("metafile", mf);
    stg = new_storage();
    line("storage", stg != NULL);
    fe.cfFormat = CF_METAFILEPICT;
    fe.ptd = NULL;
    fe.dwAspect = DVASPECT_CONTENT;
    fe.lindex = -1;
    fe.tymed = TYMED_MFPICT;
    hr = OleCreateStaticFromData(&dobj, &IID_IOleObject, OLERENDER_FORMAT, &fe, site, stg, (void **)&obj);
    wsprintfA(b, "createstatic %08lX obj=%d", hr, obj != NULL);
    put(b);
    if (!obj)
        goto end;
    line("setcontained", OleSetContainedObject((IUnknown *)obj, TRUE));
    {
        /* the metafile a copy gives, and the one the object holds */
        HMETAFILE c = CopyMetaFileA(mf, NULL);
        IDataObject *od = NULL;
        mfbits("copymetafile", c);
        DeleteMetaFile(c);
        hr = IOleObject_QueryInterface(obj, &IID_IDataObject, (void **)&od);
        line("object.dataobject", hr);
        if (od) {
            STGMEDIUM sm;
            ZeroMemory(&sm, sizeof sm);
            hr = IDataObject_GetData(od, &fe, &sm);
            line("object.getdata", hr);
            if (hr == S_OK && sm.hGlobal) {
                METAFILEPICT *mp = (METAFILEPICT *)GlobalLock(sm.hGlobal);
                wsprintfA(b, "object.mfp mm=%ld ext=%ld,%ld", mp->mm, mp->xExt, mp->yExt);
                put(b);
                mfbits("object.metafile", mp->hMF);
                GlobalUnlock(sm.hGlobal);
                ReleaseStgMedium(&sm);
            }
            IDataObject_Release(od);
        }
    }
    msg(EM_SETSEL, 7, 7);
    ZeroMemory(&r, sizeof r);
    r.cbStruct = sizeof r;
    r.cp = REO_CP_SELECTION;
    IOleObject_GetUserClassID(obj, &r.clsid);
    r.poleobj = obj;
    r.pstg = stg;
    r.polesite = site;
    r.dvaspect = DVASPECT_CONTENT;
    wsprintfA(b, "clsid %08lX", r.clsid.Data1);
    put(b);
    line("insertobject", ro->lpVtbl->InsertObject(ro, &r));
    line("objects", (DWORD)ro->lpVtbl->GetObjectCount(ro));
    line("links", (DWORD)ro->lpVtbl->GetLinkCount(ro));
    {
        REOBJECT g;
        ZeroMemory(&g, sizeof g);
        g.cbStruct = sizeof g;
        hr = ro->lpVtbl->GetObject(ro, 0, &g, REO_GETOBJ_ALL_INTERFACES);
        wsprintfA(b, "getobject %08lX cp=%ld clsid=%08lX obj=%d stg=%d site=%d size=%ld,%ld aspect=%lu flags=%08lX user=%lu",
                  hr, g.cp, g.clsid.Data1, g.poleobj == obj, g.pstg != NULL, g.polesite != NULL, g.sizel.cx,
                  g.sizel.cy, g.dvaspect, g.dwFlags, g.dwUser);
        put(b);
        if (g.poleobj)
            IOleObject_Release(g.poleobj);
        if (g.pstg)
            IStorage_Release(g.pstg);
        if (g.polesite)
            IOleClientSite_Release(g.polesite);
    }
    {
        /* the object drawn into a metafile three ways (as RICHEDIT's RTF
           picture is made): OleDraw, IViewObject::Draw with the window's
           bounds, and without them; each metafile's records logged */
        static const char *const how[3] = { "draw.oledraw", "draw.wbounds", "draw.nobounds" };
        int k;
        for (k = 0; k < 3; k++) {
            HDC md = CreateMetaFileA(NULL);
            RECT rc;
            RECTL rl;
            IViewObject *vo = NULL;
            SetWindowOrgEx(md, 0, 0, NULL);
            SetWindowExtEx(md, 1000, 500, NULL);
            rc.left = rc.top = 0;
            rc.right = 1000;
            rc.bottom = 500;
            rl.left = rl.top = 0;
            rl.right = 1000;
            rl.bottom = 500;
            if (k == 0)
                hr = OleDraw((IUnknown *)obj, DVASPECT_CONTENT, md, &rc);
            else {
                hr = IOleObject_QueryInterface(obj, &IID_IViewObject, (void **)&vo);
                if (vo) {
                    hr = IViewObject_Draw(vo, DVASPECT_CONTENT, -1, NULL, NULL, NULL, md, &rl,
                                          k == 1 ? &rl : NULL, NULL, 0);
                    IViewObject_Release(vo);
                }
            }
            line(how[k], hr);
            {
                HMETAFILE h = CloseMetaFile(md);
                mfbits(how[k], h);
                DeleteMetaFile(h);
            }
        }
    }
    n = (int)SendMessageA(re, WM_GETTEXT, sizeof t, (LPARAM)t);
    wsprintfA(b, "text len=%d gtl=%ld", n, (long)SendMessageA(re, WM_GETTEXTLENGTH, 0, 0));
    text(b, t, n);
    sel("sel.after");
    msg(EM_SETSEL, 7, 8);
    sel("sel.object");
    msg(EM_SETSEL, 0, -1);
    sel("sel.all");
    pos("pos", 7);
    pos("pos", 8);
    pos("pos", 9);
    streamout("out.rtf", SF_RTF);
    streamout("out.text", SF_TEXT);
    {
        /* activation: a second static object, wrapped in the logging
           IOleObject, at the end; then a double click on it and Enter
           with it selected (each call the control makes logged) */
        IStorage *st2 = new_storage();
        IOleObject *o2 = NULL;
        REOBJECT r2;
        LONG end;
        POINTL pt;
        hr = OleCreateStaticFromData(&dobj, &IID_IOleObject, OLERENDER_FORMAT, &fe, site, st2, (void **)&o2);
        line("act.createstatic", hr);
        if (o2) {
            spy_in = o2;
            end = (LONG)SendMessageA(re, WM_GETTEXTLENGTH, 0, 0);
            msg(EM_SETSEL, end, end);
            ZeroMemory(&r2, sizeof r2);
            r2.cbStruct = sizeof r2;
            r2.cp = REO_CP_SELECTION;
            IOleObject_GetUserClassID(o2, &r2.clsid);
            r2.poleobj = &spy;
            r2.pstg = st2;
            r2.polesite = site;
            r2.dvaspect = DVASPECT_CONTENT;
            line("act.insertobject", ro->lpVtbl->InsertObject(ro, &r2));
            msg(EM_POSFROMCHAR, (WPARAM)&pt, end);
            wsprintfA(b, "act.pos %ld,%ld", pt.x, pt.y);
            put(b);
            put("act.down");
            click(WM_LBUTTONDOWN, (int)pt.x + 4, (int)pt.y + 4);
            sel("act.sel.down");
            click(WM_LBUTTONUP, (int)pt.x + 4, (int)pt.y + 4);
            sel("act.sel.up");
            put("act.dblclk");
            click(WM_LBUTTONDBLCLK, (int)pt.x + 4, (int)pt.y + 4);
            sel("act.sel.dblclk");
            click(WM_LBUTTONUP, (int)pt.x + 4, (int)pt.y + 4);
            sel("act.sel.up2");
            put("act.enter");
            msg(EM_SETSEL, end, end + 1);
            SendMessageA(re, WM_KEYDOWN, VK_RETURN, 0x001C0001);
            SendMessageA(re, WM_CHAR, '\r', 0x001C0001);
            SendMessageA(re, WM_KEYUP, VK_RETURN, 0xC01C0001);
            sel("act.sel.enter");
            line("act.objects", (DWORD)ro->lpVtbl->GetObjectCount(ro));
            put("act.done");
            /* (the clicks gave the control the focus: its caret, blinking,
               would be in the screen compared; the frame takes it back) */
            SetFocus(GetParent(re));
        }
    }
    msg(EM_SETSEL, 0, 0);
end:
    put("W32RO end");
    start = GetTickCount();
    while (GetTickCount() - start < 600000 && GetMessageA(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    ExitProcess(0);
}
