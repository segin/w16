/*
 * w32od.c - W32OD.EXE, a Win32 probe of Win32s's OLEDLG (ARCHITECTURE.md
 * 12.23a): each OLE UI dialog's argument checks, then the dialog itself,
 * with a timer that finds it in its modal loop and logs it (its caption, place, font and
 * every control: class, ID, style, text, place in the client; a hook
 * makes Win32s's OLEDLG fail the dialog) and cancels it, all but the one WIN.INI's [w32od] show= names (1 Insert Object, 2
 * Change Icon, 3 Convert, 4 Busy, 5 Paste Special), left up for the screen
 * to be taken. C:\W32OD.LOG gets it all.
 */
#include <windows.h>
#include <ole2.h>
#include <oledlg.h>

void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

static HANDLE out;
static int show;

static void put(const char *s)
{
    DWORD n;
    WriteFile(out, s, lstrlenA(s), &n, NULL);
    FlushFileBuffers(out);
}

static void line(const char *what, DWORD v)
{
    char b[160];
    wsprintfA(b, "%s %08lX\r\n", what, v);
    put(b);
}

static HWND dlg, owner;

static BOOL CALLBACK child(HWND h, LPARAM l)
{
    char cls[64], t[128], b[400];
    RECT r;
    (void)l;
    if (GetParent(h) != dlg)
        return TRUE;
    GetClassNameA(h, cls, sizeof cls);
    t[0] = 0;
    GetWindowTextA(h, t, sizeof t);
    GetWindowRect(h, &r);
    MapWindowPoints(HWND_DESKTOP, dlg, (POINT *)&r, 2);
    wsprintfA(b, "  ctl %s id=%d style=%08lX vis=%d en=%d %d,%d %dx%d [%s]\r\n", cls, GetDlgCtrlID(h),
              GetWindowLongA(h, GWL_STYLE), IsWindowVisible(h) != 0, IsWindowEnabled(h) != 0, r.left, r.top,
              r.right - r.left, r.bottom - r.top, t);
    put(b);
    if (!lstrcmpiA(cls, "ListBox")) {
        int n = (int)SendMessageA(h, LB_GETCOUNT, 0, 0), i;
        wsprintfA(b, "    items %d itemh %d\r\n", n, (int)SendMessageA(h, LB_GETITEMHEIGHT, 0, 0));
        put(b);
        for (i = 0; i < n && i < 40; i++) {
            SendMessageA(h, LB_GETTEXT, i, (LPARAM)t);
            wsprintfA(b, "    item [%s]\r\n", t);
            put(b);
        }
        wsprintfA(b, "    sel %d\r\n", (int)SendMessageA(h, LB_GETCURSEL, 0, 0));
        put(b);
    }
    return TRUE;
}

static int which;

/* a click as 3.1's buttons make one (BM_CLICK is Win32's: 3.1's ignore
   it): the check set (a radio button its group's), then BN_CLICKED */
static void click(HWND h, int id)
{
    HWND c = GetDlgItem(h, id);
    DWORD st = GetWindowLongA(c, GWL_STYLE) & 0x0F;
    if (st == BS_AUTORADIOBUTTON || st == BS_RADIOBUTTON) {
        if (id >= 2100 && id <= 2101)
            CheckRadioButton(h, 2100, 2101, id);
        else
            SendMessageA(c, BM_SETCHECK, 1, 0);
    } else if (st == BS_AUTOCHECKBOX || st == BS_CHECKBOX)
        SendMessageA(c, BM_SETCHECK, !SendMessageA(c, BM_GETCHECK, 0, 0), 0);
    SendMessageA(h, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), (LPARAM)c);
}

/* inside the dialog's modal loop: the dialog found (the owner's last
   active popup), logged, and cancelled unless it is the one to show */
static void CALLBACK tick(HWND hw, UINT m, UINT id, DWORD t)
{
    HWND h = which == 9 ? GetActiveWindow() : GetLastActivePopup(owner);
    char tt[128], b[300];
    RECT r, c;
    LOGFONTA lf;
    HFONT f;
    (void)hw, (void)m, (void)t;
    if (!h || h == owner)
        return;
    KillTimer(NULL, id);
    dlg = h;
    GetWindowTextA(h, tt, sizeof tt);
    GetWindowRect(h, &r);
    GetClientRect(h, &c);
    wsprintfA(b, "dialog %d [%s] %d,%d %dx%d client %dx%d style=%08lX\r\n", which, tt, r.left, r.top,
              r.right - r.left, r.bottom - r.top, c.right, c.bottom, GetWindowLongA(h, GWL_STYLE));
    put(b);
    f = (HFONT)SendMessageA(h, WM_GETFONT, 0, 0);
    ZeroMemory(&lf, sizeof lf);
    if (f)
        GetObjectA(f, sizeof lf, &lf);
    wsprintfA(b, "  font [%s] %ld %ld\r\n", lf.lfFaceName, lf.lfHeight, lf.lfWeight);
    put(b);
    EnumChildWindows(h, child, 0);
    {
        HWND f = GetFocus();
        wsprintfA(b, "  focus %d active=%d\r\n", f ? GetDlgCtrlID(f) : 0, GetActiveWindow() == h);
        put(b);
    }
    if (which == 1 && which != show) {
        /* the Result text for each choice */
        static const int steps[][2] = { { 2101, 0 }, { 2102, 0 }, { 2104, 1 }, { 2102, 0 }, { 2100, 0 },
                                        { 2104, 0 }, { 0, 0 } };
        int k;
        for (k = 0; steps[k][0]; k++) {
            char t2[300];
            if (steps[k][1])
                SetDlgItemTextA(h, 2107, "C:\\W32OD.EXE");
            click(h, steps[k][0]);
            GetDlgItemTextA(h, 2109, t2, sizeof t2);
            wsprintfA(b, "  click %d: result [%s] file=%d link=%d icon=%d iconbox=%d chicon=%d\r\n", steps[k][0], t2,
                      IsWindowVisible(GetDlgItem(h, 2107)) != 0, IsWindowVisible(GetDlgItem(h, 2102)) != 0,
                      (int)SendDlgItemMessageA(h, 2104, BM_GETCHECK, 0, 0), IsWindowVisible(GetDlgItem(h, 2110)) != 0,
                      IsWindowVisible(GetDlgItem(h, 2105)) != 0);
            put(b);
        }
    }
    if (which == 3 && which != show) {
        char t2[300];
        click(h, 152);
        GetDlgItemTextA(h, 157, t2, sizeof t2);
        wsprintfA(b, "  click 152: result [%s] chicon=%d\r\n", t2, IsWindowVisible(GetDlgItem(h, 153)) != 0);
        put(b);
    }
    if ((which == 10 || which == 11) && which != show) {
        /* Object Properties: each page in turn (PSM_SETCURSEL), the
           sheet's visible dialog child's controls */
        int pg;
        HWND sheet = h;
        for (pg = 0; pg < 4; pg++) {
            HWND c;
            if (!SendMessageA(sheet, WM_USER + 101, pg, 0))
                break;
            for (c = GetWindow(sheet, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
                char cls[32];
                GetClassNameA(c, cls, sizeof cls);
                if (!lstrcmpA(cls, "#32770") && IsWindowVisible(c)) {
                    RECT pr;
                    GetWindowRect(c, &pr);
                    MapWindowPoints(HWND_DESKTOP, sheet, (POINT *)&pr, 2);
                    wsprintfA(b, "  page %d at %d,%d %dx%d\r\n", pg, pr.left, pr.top, pr.right - pr.left,
                              pr.bottom - pr.top);
                    put(b);
                    dlg = c;
                    EnumChildWindows(c, child, 0);
                    dlg = sheet;
                }
            }
        }
    }
    if (which == 8 && which != show) {
        /* Change Source: another file and item, then OK */
        SetDlgItemTextA(h, 1152, "poweroff.com");
        SetDlgItemTextA(h, 1153, "Item2");
        PostMessageA(h, WM_COMMAND, IDOK, (LPARAM)GetDlgItem(h, IDOK));
        arm(9);                         /* (what OK brings up, if anything) */
        return;
    }
    if (which != show)
        PostMessageA(h, WM_COMMAND, IDCANCEL, (LPARAM)GetDlgItem(h, IDCANCEL));
}

static void arm(int w)
{
    which = w;
    SetTimer(NULL, 0, 700, (TIMERPROC)tick);
}

/* ---- a link container of two links, logging what it is asked ---- */

typedef struct { IOleUILinkContainerAVtbl *lpVtbl; } LC;
static const char *const ldisp[2] = { "C:\\DOC1.TXT!Item1", "C:\\PIC.BMP" };
static const ULONG lfile[2] = { 11, 10 };
static const char *const lfull[2] = { "Text Document", "Paintbrush Picture" };
static const char *const lshort[2] = { "Text", "Picture" };
static DWORD lupd[2] = { OLEUPDATE_ALWAYS, OLEUPDATE_ONCALL };

static char *dup_task(const char *t)
{
    LPMALLOC m;
    char *r = 0;
    if (SUCCEEDED(CoGetMalloc(MEMCTX_TASK, &m))) {
        r = (char *)m->lpVtbl->Alloc(m, lstrlenA(t) + 1);
        if (r)
            lstrcpyA(r, t);
        m->lpVtbl->Release(m);
    }
    return r;
}

static void lclog(const char *what, DWORD a, DWORD b)
{
    char t[100];
    wsprintfA(t, "  lc.%s %lu %lu\r\n", what, a, b);
    put(t);
}

static HRESULT STDMETHODCALLTYPE lc_qi(IOleUILinkContainerA *t, REFIID r, void **o)
{
    (void)r;
    *o = t;
    lclog("QueryInterface", 0, 0);
    return S_OK;
}
static ULONG STDMETHODCALLTYPE lc_addref(IOleUILinkContainerA *t) { (void)t; return 2; }
static ULONG STDMETHODCALLTYPE lc_release(IOleUILinkContainerA *t) { (void)t; return 1; }
static DWORD STDMETHODCALLTYPE lc_next(IOleUILinkContainerA *t, DWORD l)
{
    (void)t;
    lclog("GetNextLink", l, 0);
    return l < 2 ? l + 1 : 0;
}
static HRESULT STDMETHODCALLTYPE lc_setopt(IOleUILinkContainerA *t, DWORD l, DWORD u)
{
    (void)t;
    lclog("SetLinkUpdateOptions", l, u);
    if (l >= 1 && l <= 2)
        lupd[l - 1] = u;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE lc_getopt(IOleUILinkContainerA *t, DWORD l, DWORD *u)
{
    (void)t;
    lclog("GetLinkUpdateOptions", l, 0);
    *u = l >= 1 && l <= 2 ? lupd[l - 1] : 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE lc_setsrc(IOleUILinkContainerA *t, DWORD l, LPSTR d, ULONG n, ULONG *e, BOOL v)
{
    char b[400];
    (void)t;
    lclog("SetLinkSource", l, n);
    wsprintfA(b, "    name [%s] validate=%d eaten=%s\r\n", d ? d : "(null)", v, e ? "ptr" : "null");
    put(b);
    if (e)
        *e = n;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE lc_getsrc(IOleUILinkContainerA *t, DWORD l, LPSTR *disp, ULONG *len, LPSTR *full,
                                           LPSTR *shrt, BOOL *avail, BOOL *sel)
{
    (void)t;
    lclog("GetLinkSource", l, 0);
    if (l < 1 || l > 2)
        return E_FAIL;
    if (disp) *disp = dup_task(ldisp[l - 1]);
    if (len) *len = lfile[l - 1];
    if (full) *full = dup_task(lfull[l - 1]);
    if (shrt) *shrt = dup_task(lshort[l - 1]);
    if (avail) *avail = l == 1;
    if (sel) *sel = l == 1;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE lc_open(IOleUILinkContainerA *t, DWORD l) { (void)t; lclog("OpenLinkSource", l, 0); return S_OK; }
static HRESULT STDMETHODCALLTYPE lc_update(IOleUILinkContainerA *t, DWORD l, BOOL e, BOOL r)
{
    (void)t;
    lclog("UpdateLink", l, e * 2 + r);
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE lc_cancel(IOleUILinkContainerA *t, DWORD l) { (void)t; lclog("CancelLink", l, 0); return S_OK; }

static IOleUILinkContainerAVtbl lcv = { lc_qi, lc_addref, lc_release, lc_next, lc_setopt, lc_getopt, lc_setsrc,
                                        lc_getsrc, lc_open, lc_update, lc_cancel };
static LC lc = { &lcv };

/* the same links as a link-info object (Object Properties' Link page):
   the container's methods and GetLastUpdate, 15 Dec 1994 12:34:56 UTC */
typedef struct { IOleUILinkInfoAVtbl *lpVtbl; } LI;
static HRESULT STDMETHODCALLTYPE li_last(IOleUILinkInfoA *t, DWORD l, FILETIME *ft)
{
    SYSTEMTIME st = { 1994, 12, 4, 15, 12, 34, 56, 0 };
    (void)t;
    lclog("li.GetLastUpdate", l, 0);
    SystemTimeToFileTime(&st, ft);
    return S_OK;
}
static IOleUILinkInfoAVtbl liv;
static LI li = { &liv };

static const CLSID clsid_pbrush = { 0x0003000A, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };

/* ---- an object-info object for Object Properties, logging what it is
   asked (its strings in task memory, as the caller frees them) ---- */
typedef struct { IOleUIObjInfoAVtbl *lpVtbl; } OI;

static LPSTR task_str(const char *s)
{
    LPSTR p = (LPSTR)CoTaskMemAlloc(lstrlenA(s) + 1);
    if (p)
        lstrcpyA(p, s);
    return p;
}

static HRESULT STDMETHODCALLTYPE oi_qi(IOleUIObjInfoA *t, REFIID r, void **o) { (void)r; *o = t; lclog("oi.QueryInterface", 0, 0); return S_OK; }
static ULONG STDMETHODCALLTYPE oi_addref(IOleUIObjInfoA *t) { (void)t; return 2; }
static ULONG STDMETHODCALLTYPE oi_release(IOleUIObjInfoA *t) { (void)t; return 1; }
static HRESULT STDMETHODCALLTYPE oi_getobj(IOleUIObjInfoA *t, DWORD o, DWORD *size, LPSTR *type, LPSTR *shrt,
                                           LPSTR *loc, LPSTR *name)
{
    (void)t;
    lclog("oi.GetObjectInfo", o, (size != 0) | (type != 0) << 1 | (shrt != 0) << 2 | (loc != 0) << 3 | (name != 0) << 4);
    if (size) *size = 12345;
    if (type) *type = task_str("Paintbrush Picture");
    if (shrt) *shrt = task_str("Picture");
    if (loc) *loc = task_str("C:\\DOC1.TXT");
    if (name) *name = task_str("Picture1");
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE oi_getconv(IOleUIObjInfoA *t, DWORD o, CLSID *cls, WORD *fmt, CLSID *convdef,
                                            LPCLSID *excl, UINT *nexcl)
{
    (void)t;
    lclog("oi.GetConvertInfo", o, 0);
    if (cls) *cls = clsid_pbrush;
    if (fmt) *fmt = 0;
    if (convdef) *convdef = clsid_pbrush;
    if (excl) *excl = 0;
    if (nexcl) *nexcl = 0;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE oi_convert(IOleUIObjInfoA *t, DWORD o, REFCLSID c) { (void)t; (void)c; lclog("oi.ConvertObject", o, 0); return S_OK; }
static HRESULT STDMETHODCALLTYPE oi_getview(IOleUIObjInfoA *t, DWORD o, HGLOBAL *mf, DWORD *aspect, int *scale)
{
    (void)t;
    lclog("oi.GetViewInfo", o, 0);
    if (mf) *mf = 0;
    if (aspect) *aspect = DVASPECT_CONTENT;
    if (scale) *scale = 100;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE oi_setview(IOleUIObjInfoA *t, DWORD o, HGLOBAL mf, DWORD aspect, int scale, BOOL rel)
{
    char b[100];
    (void)t, (void)mf;
    wsprintfA(b, "  oi.SetViewInfo %lu aspect=%lu scale=%d rel=%d\r\n", o, aspect, scale, rel);
    put(b);
    return S_OK;
}
static IOleUIObjInfoAVtbl oiv = { oi_qi, oi_addref, oi_release, oi_getobj, oi_getconv, oi_convert, oi_getview,
                                  oi_setview };
static OI oi = { &oiv };

void w32odmain(void)
{
    char file[260];
    UINT r;
    HRESULT hr;
    out = CreateFileA("C:\\W32OD.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    show = GetProfileIntA("w32od", "show", 0);
    owner = CreateWindowA("STATIC", "W32OD", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 0, 0, 300, 100, NULL, NULL,
                          GetModuleHandleA(NULL), NULL);
    line("owner", owner != 0);
    {
        POINT o;
        char b[64];
        o.x = o.y = 0;
        ClientToScreen(owner, &o);
        wsprintfA(b, "owner.client %d,%d\r\n", o.x, o.y);
        put(b);
        GetCurrentDirectoryA(sizeof b, b);
        put("cwd ");
        put(b);
        put("\r\n");
    }
    hr = OleInitialize(NULL);
    line("oleinit", hr);

    {
        /* the conversions the registry offers (Convert's lists) */
        static const char *const k[] = {
            "CLSID\\{00000315-0000-0000-C000-000000000046}\\Conversion\\Readable\\Main",
            "CLSID\\{00000316-0000-0000-C000-000000000046}\\Conversion\\Readable\\Main",
            "CLSID\\{0003000A-0000-0000-C000-000000000046}\\Conversion\\Readable\\Main",
            "CLSID\\{00000315-0000-0000-C000-000000000046}\\Conversion\\Readwritable\\Main",
            "CLSID\\{00000316-0000-0000-C000-000000000046}\\Conversion\\Readwritable\\Main", 0 };
        int i;
        for (i = 0; k[i]; i++) {
            char v[256], b[400];
            LONG n = sizeof v;
            if (RegQueryValueA(HKEY_CLASSES_ROOT, k[i], v, &n) != ERROR_SUCCESS)
                lstrcpyA(v, "(none)");
            wsprintfA(b, "reg %d [%s]\r\n", i, v);
            put(b);
        }
    }
    /* ---- argument checks ---- */
    {
        OLEUIINSERTOBJECTA io;
        ZeroMemory(&io, sizeof io);
        line("io.null", OleUIInsertObjectA(NULL));
        line("io.cb0", OleUIInsertObjectA(&io));
        io.cbStruct = sizeof io;
        io.hWndOwner = (HWND)0x1234;
        line("io.badowner", OleUIInsertObjectA(&io));
        io.hWndOwner = 0;
        io.lpfnHook = (LPFNOLEUIHOOK)1;
        io.dwFlags = IOF_SHOWHELP;
        line("io.badhook", OleUIInsertObjectA(&io));
        io.lpfnHook = 0;
        io.dwFlags = 0;
        io.lpszFile = 0;
        line("io.nofile", OleUIInsertObjectA(&io));
    }

    /* ---- the dialogs ---- */
    {
        OLEUIINSERTOBJECTA io;
        ZeroMemory(&io, sizeof io);
        io.cbStruct = sizeof io;
        io.dwFlags = IOF_SELECTCREATENEW;

        io.hWndOwner = owner;
        io.lCustData = 1;
        file[0] = 0;
        io.lpszFile = file;
        io.cchFile = sizeof file;
        arm(1);
        r = OleUIInsertObjectA(&io);
        line("io.result", r);
        line("io.flags", io.dwFlags);
    }
    {
        OLEUICHANGEICONA ci;
        ZeroMemory(&ci, sizeof ci);
        ci.cbStruct = sizeof ci;
        ci.dwFlags = CIF_SELECTDEFAULT;
        ci.hWndOwner = owner;
        ci.lCustData = 2;
        ci.clsid = clsid_pbrush;
        arm(2);
        r = OleUIChangeIconA(&ci);
        line("ci.result", r);
    }
    {
        OLEUICONVERTA cv;
        ZeroMemory(&cv, sizeof cv);
        cv.cbStruct = sizeof cv;
        cv.dwFlags = 0;
        cv.hWndOwner = owner;
        cv.lCustData = 3;
        cv.clsid = clsid_pbrush;
        cv.wFormat = CF_METAFILEPICT;
        cv.dvAspect = DVASPECT_CONTENT;
        arm(3);
        r = OleUIConvertA(&cv);
        line("cv.result", r);
    }
    {
        OLEUIBUSYA bz;
        ZeroMemory(&bz, sizeof bz);
        bz.cbStruct = sizeof bz;
        bz.dwFlags = BZ_DISABLECANCELBUTTON;
        bz.hWndOwner = owner;
        bz.lCustData = 4;
        bz.hTask = (HTASK)GetCurrentThreadId();
        arm(4);
        r = OleUIBusyA(&bz);
        line("bz.result", r);
    }
    {
        OLEUIBUSYA bz;
        ZeroMemory(&bz, sizeof bz);
        bz.cbStruct = sizeof bz;
        bz.hWndOwner = owner;
        bz.dwFlags = BZ_NOTRESPONDINGDIALOG;
        bz.lCustData = 6;
        bz.hTask = (HTASK)GetCurrentThreadId();
        arm(6);
        r = OleUIBusyA(&bz);
        line("bz2.result", r);
    }
    {
        /* Paste Special: text on the clipboard, offered as text (and as a
           picture, which the clipboard lacks) */
        OLEUIPASTESPECIALA ps;
        OLEUIPASTEENTRYA pe[2];
        LPDATAOBJECT dob = 0;
        HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, 16);
        lstrcpyA((char *)GlobalLock(g), "Hello paste");
        GlobalUnlock(g);
        OpenClipboard(owner);
        EmptyClipboard();
        SetClipboardData(CF_TEXT, g);
        CloseClipboard();
        line("ps.getclip", OleGetClipboard(&dob));
        ZeroMemory(pe, sizeof pe);
        pe[0].fmtetc.cfFormat = CF_TEXT;
        pe[0].fmtetc.dwAspect = DVASPECT_CONTENT;
        pe[0].fmtetc.lindex = -1;
        pe[0].fmtetc.tymed = TYMED_HGLOBAL;
        pe[0].lpstrFormatName = "Unformatted Text";
        pe[0].lpstrResultText = "text without any formatting";
        pe[0].dwFlags = OLEUIPASTE_PASTEONLY;
        pe[1].fmtetc.cfFormat = CF_METAFILEPICT;
        pe[1].fmtetc.dwAspect = DVASPECT_CONTENT;
        pe[1].fmtetc.lindex = -1;
        pe[1].fmtetc.tymed = TYMED_MFPICT;
        pe[1].lpstrFormatName = "Picture";
        pe[1].lpstrResultText = "a picture";
        pe[1].dwFlags = OLEUIPASTE_PASTEONLY;
        ZeroMemory(&ps, sizeof ps);
        ps.cbStruct = sizeof ps;
        ps.hWndOwner = owner;
        ps.lpSrcDataObj = dob;
        ps.arrPasteEntries = pe;
        ps.cPasteEntries = 2;
        arm(5);
        r = OleUIPasteSpecialA(&ps);
        line("ps.result", r);
        line("ps.sel", ps.nSelectedIndex);
        if (dob)
            dob->lpVtbl->Release(dob);
    }
    {
        OLEUIEDITLINKSA el;
        ZeroMemory(&el, sizeof el);
        el.cbStruct = sizeof el;
        el.hWndOwner = owner;
        el.lpOleUILinkContainer = (LPOLEUILINKCONTAINERA)&lc;
        arm(7);
        r = OleUIEditLinksA(&el);
        line("el.result", r);
    }
    {
        /* Change Source: the checks, then link 1 (its display name's
           first 11 characters the file) */
        OLEUICHANGESOURCEA cs;
        static char name[] = "C:\\DOC1.TXT!Item1";
        char b[300];
        line("cs.null", OleUIChangeSourceA(NULL));
        ZeroMemory(&cs, sizeof cs);
        line("cs.cb0", OleUIChangeSourceA(&cs));
        ZeroMemory(&cs, sizeof cs);
        cs.cbStruct = sizeof cs;
        cs.hWndOwner = owner;
        line("cs.nolc", OleUIChangeSourceA(&cs));
        cs.lpOleUILinkContainer = (LPOLEUILINKCONTAINERA)&lc;
        cs.dwLink = 1;
        cs.lpszDisplayName = name;
        cs.nFileLength = 11;
        arm(8);
        r = OleUIChangeSourceA(&cs);
        line("cs.result", r);
        wsprintfA(b, "cs.after flags=%08lX file=%lu name=[%s] from=[%s] to=[%s]\r\n", cs.dwFlags,
                  cs.nFileLength, cs.lpszDisplayName ? cs.lpszDisplayName : "(null)",
                  cs.lpszFrom ? cs.lpszFrom : "(null)", cs.lpszTo ? cs.lpszTo : "(null)");
        put(b);
    }
    {
        /* Object Properties: the checks, then an embedded object's sheet */
        OLEUIOBJECTPROPSA op;
        OLEUIGNRLPROPSA gp;
        OLEUIVIEWPROPSA vp;
        OLEUILINKPROPSA lp;
        PROPSHEETHEADERA ph;
        char b[200];
        line("op.null", OleUIObjectPropertiesA(NULL));
        ZeroMemory(&op, sizeof op);
        line("op.cb0", OleUIObjectPropertiesA(&op));
        ZeroMemory(&gp, sizeof gp);
        ZeroMemory(&vp, sizeof vp);
        ZeroMemory(&lp, sizeof lp);
        ZeroMemory(&ph, sizeof ph);
        gp.cbStruct = sizeof gp;
        vp.cbStruct = sizeof vp;
        lp.cbStruct = sizeof lp;
        ph.dwSize = 40;                 /* (Win32s's COMCTL32: the first version's size) */
        ph.hwndParent = owner;
        ph.pszCaption = "Picture1";
        op.cbStruct = sizeof op;
        line("op.nops", OleUIObjectPropertiesA(&op));
        op.lpPS = &ph;
        line("op.nosub", OleUIObjectPropertiesA(&op));
        op.lpGP = &gp;
        op.lpVP = &vp;
        op.lpLP = &lp;
        line("op.noinfo", OleUIObjectPropertiesA(&op));
        op.lpObjInfo = (LPOLEUIOBJINFOA)&oi;
        op.dwObject = 7;
        op.dwFlags = OPF_OBJECTISLINK;
        line("op.linknoinfo", OleUIObjectPropertiesA(&op));
        op.dwFlags = 0;
        vp.nScaleMin = 25;
        vp.nScaleMax = 400;
        arm(10);
        r = OleUIObjectPropertiesA(&op);
        line("op.result", r);
        wsprintfA(b, "op.after flags=%08lX ph.flags=%08lX ph.n=%u ph.ppsp=%d gp.op=%d\r\n", op.dwFlags,
                  ph.dwFlags, ph.nPages, ph.ppsp != 0, gp.lpOP == &op);
        put(b);
        /* a linked object (link 2, C:\PIC.BMP): its sheet, the Link page */
        CopyMemory(&liv, &lcv, sizeof lcv);
        liv.GetLastUpdate = li_last;
        op.dwFlags = OPF_OBJECTISLINK;
        op.lpLinkInfo = (LPOLEUILINKINFOA)&li;
        op.dwLink = 2;
        ph.dwFlags = 0;
        ph.nPages = 0;
        arm(11);
        r = OleUIObjectPropertiesA(&op);
        line("op.linkresult", r);
        wsprintfA(b, "op.linkafter flags=%08lX ph.n=%u lp.op=%d\r\n", op.dwFlags, ph.nPages, lp.lpOP == &op);
        put(b);
    }
    put("W32OD end\r\n");
    OleUninitialize();
    CloseHandle(out);
}
