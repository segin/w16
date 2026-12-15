/**
 * @file oledlg.c
 * @brief w16's OLEDLG (the OLE UI dialogs) for its own Win32s
 * (ARCHITECTURE.md 12.23a): what the dialogs share. Win32s's OLEDLG is
 * native 32-bit code over OLE32; so is w16's. As W32OD shows 3.1's:
 * - the checks of a dialog's structure: none 65h (OLEUI_ERR_STRUCTURENULL),
 *   cbStruct not its size 67h, an owner that is not a window 68h, a hook
 *   that is not code 6Ah; a hook that is code fails the dialog, 0 (3.1's
 *   Win32s: no dialog, no call; UNVERIFIED why);
 * - the dialogs' templates, in dialog units of MS Sans Serif 8 (USER makes
 *   it bold), DS_MODALFRAME, a caption and system menu, placed in the
 *   owner's client;
 * - the W functions: 70h (OLEUI_ERR_DIALOGFAILURE);
 * - two window classes of its own: OLE2UIiconbox (an object's icon and
 *   label, a METAFILEPICT drawn into it) and OLE2UIresimage (the Result
 *   box's picture: w16's own drawings, Microsoft's being artwork).
 */
#include "odi.h"

HINSTANCE od_inst;

/* ---- structure checks ---- */

/**
 * @brief The checks of a dialog's structure every dialog makes first.
 * @param p the structure (an OLEUISTD at its start)
 * @param size its expected cbStruct
 * @return OLEUI_SUCCESS, OLEUI_FALSE for a hook, or the error
 */
UINT od_check(const void *p, DWORD size)
{
    const OLEUISTD *s = (const OLEUISTD *)p;
    if (!p)
        return OLEUI_ERR_STRUCTURENULL;
    if (IsBadReadPtr(p, sizeof(DWORD)) || s->cbStruct != size)
        return OLEUI_ERR_CBSTRUCTINCORRECT;
    if (s->hWndOwner && !IsWindow(s->hWndOwner))
        return OLEUI_ERR_HWNDOWNERINVALID;
    if (s->lpszCaption && IsBadStringPtrA(s->lpszCaption, 256))
        return OLEUI_ERR_LPSZCAPTIONINVALID;
    if (s->lpfnHook) {
        if (IsBadCodePtr((FARPROC)s->lpfnHook))
            return OLEUI_ERR_LPFNHOOKINVALID;
        return OLEUI_FALSE;             /* (3.1's Win32s: a hook fails the dialog) */
    }
    if (s->hInstance && s->lpszTemplate && !FindResourceA(s->hInstance, s->lpszTemplate, (LPCSTR)RT_DIALOG))
        return OLEUI_ERR_FINDTEMPLATEFAILURE;
    return OLEUI_SUCCESS;
}

/* ---- templates ---- */

/**
 * @brief A string written into a template as UTF-16 (byte to WCHAR).
 * @param p where
 * @param s the string
 * @return the place after it
 */
static WORD *wstr(WORD *p, const char *s)
{
    do
        *p++ = (WORD)(BYTE)*s;
    while (*s++);
    return p;
}

/**
 * @brief The next DWORD boundary (a template item's).
 * @param p a place in a template
 * @return the place rounded up
 */
static WORD *align4(WORD *p)
{
    return (WORD *)(((DWORD)p + 3) & ~3UL);
}

static DLGPROC cur_proc;

/**
 * @brief Every dialog's procedure: its own one (kept in DWL_USER), its plain font freed with it.
 * @param d the dialog
 * @param m the message
 * @param w its wParam
 * @param l its lParam
 * @return what the dialog's procedure answers
 */
static BOOL CALLBACK wrap(HWND d, UINT m, WPARAM w, LPARAM l)
{
    void plain_free_(HWND);
    DLGPROC p;
    BOOL r;
    /* (each dialog's own procedure in its DWL_USER: a dialog opened from
       another's, Change Icon from Insert Object, has its own. Taken at the
       dialog's first message, during its creation: its controls' messages
       come before WM_INITDIALOG, an owner-drawn list's WM_MEASUREITEM
       among them (W32OD: Edit Links' rows 13 high and Change Icon's 36,
       as 3.1's, not the default 16)) */
    p = (DLGPROC)GetWindowLongA(d, DWL_USER);
    if (!p && cur_proc) {
        SetWindowLongA(d, DWL_USER, (LONG)cur_proc);
        p = cur_proc;
    }
    r = p ? p(d, m, w, l) : FALSE;
    if (m == WM_DESTROY)
        plain_free_(d);
    return r;
}

/**
 * @brief Builds a dialog's template (Win32's DLGTEMPLATE, MS Sans Serif 8).
 * @param d       the dialog
 * @param caption its caption, or NULL for the dialog's own
 * @param owned   1: it has an owner; 0: none (DS_ABSALIGN); 2: a property
 *                sheet's page (a child, no caption or frame)
 * @param size    receives the template's size in bytes
 * @return the template in local memory (LocalFree it), or NULL
 */
static DLGTEMPLATE *od_build(const OD_DLG *d, LPCSTR caption, int owned, int *size)
{
    WORD *buf, *p;
    DLGTEMPLATE *t;
    int i, n = 512;
    for (i = 0; i < d->n; i++)
        n += 64 + 2 * (d->c[i].text ? lstrlenA(d->c[i].text) : 0) +
             2 * (d->c[i].cls && HIWORD((DWORD)d->c[i].cls) ? lstrlenA(d->c[i].cls) : 0);
    buf = (WORD *)LocalAlloc(LPTR, n);
    if (!buf)
        return 0;
    t = (DLGTEMPLATE *)align4(buf);
    t->style = owned == 2 ? WS_CHILD | WS_TABSTOP | DS_SETFONT | 0x0404 /* (3.1's page: 50010444h shown) */
                          : WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT |
                                (owned ? 0 : DS_ABSALIGN) | d->style;
    t->dwExtendedStyle = 0;
    t->cdit = (WORD)d->n;
    t->x = d->x;
    t->y = d->y;
    t->cx = d->cx;
    t->cy = d->cy;
    p = (WORD *)(t + 1);
    *p++ = 0;
    *p++ = 0;
    p = wstr(p, caption ? caption : d->caption);
    *p++ = 8;
    p = wstr(p, "MS Sans Serif");
    for (i = 0; i < d->n; i++) {
        const OD_CTL *c = &d->c[i];
        DLGITEMTEMPLATE *it;
        p = align4(p);
        it = (DLGITEMTEMPLATE *)p;
        it->style = c->style;
        it->dwExtendedStyle = 0;
        it->x = c->x;
        it->y = c->y;
        it->cx = c->cx;
        it->cy = c->cy;
        it->id = (WORD)c->id;
        p = (WORD *)(it + 1);
        if (HIWORD((DWORD)c->cls))
            p = wstr(p, c->cls);
        else {
            *p++ = 0xFFFF;
            *p++ = LOWORD((DWORD)c->cls);
        }
        p = wstr(p, c->text ? c->text : "");
        *p++ = 0;
    }
    *size = (int)((BYTE *)p - (BYTE *)t);
    if ((void *)t != (void *)buf) {
        /* (the template first in its block, for LocalFree) */
        BYTE *a = (BYTE *)buf, *b = (BYTE *)t;
        int k;
        for (k = 0; k < *size; k++)
            a[k] = b[k];
        t = (DLGTEMPLATE *)buf;
    }
    return t;
}

/**
 * @brief A dialog's template in global memory, for a common dialog's
 *        ENABLETEMPLATEHANDLE.
 * @param d       the dialog
 * @param caption its caption, or NULL
 * @return the handle (GlobalFree it), or NULL
 */
HGLOBAL od_template_(const OD_DLG *d, LPCSTR caption, int kind);

HGLOBAL od_template(const OD_DLG *d, LPCSTR caption)
{
    return od_template_(d, caption, 1);
}

/**
 * @brief A dialog's template in global memory, a dialog's or a page's.
 * @param d       the dialog
 * @param caption its caption, or NULL
 * @param kind    1 a dialog with an owner, 2 a property sheet's page
 * @return the handle (GlobalFree it), or NULL
 */
HGLOBAL od_template_(const OD_DLG *d, LPCSTR caption, int kind)
{
    int n;
    DLGTEMPLATE *t = od_build(d, caption, kind, &n);
    HGLOBAL g = t ? GlobalAlloc(GMEM_MOVEABLE, n) : 0;
    void *q = g ? GlobalLock(g) : 0;
    if (q) {
        int k;
        for (k = 0; k < n; k++)
            ((BYTE *)q)[k] = ((BYTE *)t)[k];
        GlobalUnlock(g);
    }
    if (t)
        LocalFree(t);
    return g;
}

/**
 * @brief Runs a dialog: from the caller's template when it names one, else ours.
 * @param d    the dialog
 * @param s    the caller's structure's standard part, or NULL
 * @param proc its procedure
 * @param l    WM_INITDIALOG's lParam
 * @return DialogBox's result
 */
INT_PTR od_run(const OD_DLG *d, const OLEUISTD *s, DLGPROC proc, LPARAM l)
{
    DLGTEMPLATE *t;
    INT_PTR r;
    int n;
    HWND owner = s ? s->hWndOwner : 0;
    if (s && s->hInstance && s->lpszTemplate)
        return DialogBoxParamA(s->hInstance, s->lpszTemplate, owner, proc, l);
    t = od_build(d, s && s->lpszCaption ? s->lpszCaption : 0, owner != 0, &n);
    if (!t)
        return -1;
    /* the dialog procedure wrapped, so a plain font made for it is freed
       with it */
    cur_proc = proc;
    r = DialogBoxIndirectParamA(od_inst, t, owner, wrap, l);
    LocalFree(t);
    return r;
}

/**
 * @brief controls in a normal-weight copy of the dialog's font (3.1's Win32s,
 * W32OD: the Result texts and Convert's current type, where the rest of
 * the dialog is bold); the font goes with the dialog
 */
void od_plain_font(HWND d, const int *ids)
{
    HFONT f = (HFONT)SendMessageA(d, WM_GETFONT, 0, 0), n;
    LOGFONTA lf;
    if (!f || !GetObjectA(f, sizeof lf, &lf))
        return;
    lf.lfWeight = FW_NORMAL;
    n = CreateFontIndirectA(&lf);
    if (!n)
        return;
    SetPropA(d, "OD_PLAIN", (HANDLE)n);     /* (a GDI handle: 16 bits hold it) */
    for (; *ids; ids++)
        SendDlgItemMessageA(d, *ids, WM_SETFONT, (WPARAM)n, 0);
}

/**
 * @brief The plain font a dialog was given, freed.
 * @param d the dialog
 */
void plain_free_(HWND d)
{
    HFONT n = (HFONT)RemovePropA(d, "OD_PLAIN");
    if (n)
        DeleteObject(n);
}

/* ---- strings ---- */

/**
 * @brief the user type of a class: its registry name (the CLSID's own value, or
 * OleRegGetUserType's), else "Unknown"
 */
void od_usertype(REFCLSID clsid, char *out, int n)
{
    LPOLESTR w = 0;
    out[0] = 0;
    if (SUCCEEDED(OleRegGetUserType(clsid, USERCLASSTYPE_FULL, &w)) && w) {
        WideCharToMultiByte(CP_ACP, 0, w, -1, out, n, 0, 0);
        CoTaskMemFree(w);
    }
    if (!out[0]) {
        LPOLESTR prog = 0;
        if (SUCCEEDED(ProgIDFromCLSID(clsid, &prog)) && prog) {
            char p[128];
            LONG len = n;
            WideCharToMultiByte(CP_ACP, 0, prog, -1, p, sizeof p, 0, 0);
            CoTaskMemFree(prog);
            if (RegQueryValueA(HKEY_CLASSES_ROOT, p, out, &len) != ERROR_SUCCESS)
                out[0] = 0;
        }
    }
    if (!out[0])
        lstrcpynA(out, "Unknown", n);
}

/**
 * @brief A CLSID as "{...}" text.
 * @param clsid the class
 * @param out receives the text (40 bytes)
 */
void od_clsid_str(REFCLSID clsid, char *out)
{
    LPOLESTR w = 0;
    out[0] = 0;
    if (SUCCEEDED(StringFromCLSID(clsid, &w)) && w) {
        WideCharToMultiByte(CP_ACP, 0, w, -1, out, 40, 0, 0);
        CoTaskMemFree(w);
    }
}

/**
 * @brief "{...}" text as a CLSID.
 * @param s the text
 * @param clsid receives the class
 * @return FALSE when it is not a CLSID
 */
BOOL od_str_clsid(const char *s, CLSID *clsid)
{
    WCHAR w[48];
    MultiByteToWideChar(CP_ACP, 0, s, -1, w, 48);
    return SUCCEEDED(CLSIDFromString(w, clsid));
}

/* ---- the icon box: a METAFILEPICT (icon and label) drawn in it ---- */

#define IBX_GET 0                       /* (the window word: the METAFILEPICT handle) */

/**
 * @brief The icon box (OLE2UIiconbox): a METAFILEPICT kept and drawn; IBXM_IMAGESET, IBXM_IMAGEGET, IBXM_IMAGEFREE.
 * @param h the box
 * @param m the message
 * @param w its wParam
 * @param l its lParam
 * @return the message's answer
 */
static LRESULT CALLBACK iconbox_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case IBXM_IMAGESET: {
        HGLOBAL old = (HGLOBAL)GetWindowLongA(h, IBX_GET);
        SetWindowLongA(h, IBX_GET, (LONG)w);
        InvalidateRect(h, NULL, TRUE);
        return (LRESULT)old;
    }
    case IBXM_IMAGEGET:
        return GetWindowLongA(h, IBX_GET);
    case IBXM_IMAGEFREE: {
        HGLOBAL old = (HGLOBAL)GetWindowLongA(h, IBX_GET);
        SetWindowLongA(h, IBX_GET, 0);
        if (old)
            OleUIMetafilePictIconFree(old);
        return 0;
    }
    case WM_ERASEBKGND: {
        RECT r;
        HBRUSH b = (HBRUSH)SendMessageA(GetParent(h), WM_CTLCOLORDLG, w, (LPARAM)GetParent(h));
        GetClientRect(h, &r);
        FillRect((HDC)w, &r, b ? b : GetSysColorBrush(COLOR_WINDOW));
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        HGLOBAL g = (HGLOBAL)GetWindowLongA(h, IBX_GET);
        if (g && IsWindowEnabled(h)) {
            RECT r;
            GetClientRect(h, &r);
            od_draw_metapict(dc, g, &r);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_NCDESTROY:
        /* (the box's picture is its dialog's to free) */
        break;
    }
    return DefWindowProcA(h, m, w, l);
}

/**
 * @brief a METAFILEPICT's icon centred at the top of r, its label under: the
 * metafile played at its own size (its HIMETRIC extents in pixels)
 */
void od_draw_metapict(HDC dc, HGLOBAL g, const RECT *r)
{
    METAFILEPICT *mp = (METAFILEPICT *)GlobalLock(g);
    int cx, cy, x, y, sm;
    POINT oo;
    SIZE ve, we;
    if (!mp)
        return;
    cx = MulDiv(mp->xExt, GetDeviceCaps(dc, LOGPIXELSX), 2540);
    cy = MulDiv(mp->yExt, GetDeviceCaps(dc, LOGPIXELSY), 2540);
    x = r->left + (r->right - r->left - cx) / 2;
    y = r->top + (r->bottom - r->top - cy) / 2;
    sm = SetMapMode(dc, MM_ANISOTROPIC);
    SetViewportOrgEx(dc, x, y, &oo);
    SetViewportExtEx(dc, cx, cy, &ve);
    SetWindowExtEx(dc, mp->xExt, mp->yExt, &we);
    PlayMetaFile(dc, mp->hMF);
    SetMapMode(dc, sm);
    SetViewportOrgEx(dc, oo.x, oo.y, 0);
    GlobalUnlock(g);
}

/* ---- the Result box's picture: w16's own drawings of the choice ---- */

/**
 * @brief A page (w16's own drawing) at x, y.
 * @param dc where
 * @param x its left
 * @param y its top
 */
static void doc(HDC dc, int x, int y)
{
    POINT p[6];
    HBRUSH ob = (HBRUSH)SelectObject(dc, GetStockObject(WHITE_BRUSH));
    HPEN op = (HPEN)SelectObject(dc, GetStockObject(BLACK_PEN));
    p[0].x = x;      p[0].y = y;
    p[1].x = x + 11; p[1].y = y;
    p[2].x = x + 15; p[2].y = y + 4;
    p[3].x = x + 15; p[3].y = y + 20;
    p[4].x = x;      p[4].y = y + 20;
    p[5] = p[0];
    Polygon(dc, p, 6);
    SelectObject(dc, ob);
    SelectObject(dc, op);
}

/**
 * @brief A bar chart on a page (w16's own drawing).
 * @param dc where
 * @param x the page's left
 * @param y its top
 */
static void chart(HDC dc, int x, int y)
{
    RECT b;
    SetRect(&b, x + 3, y + 10, x + 5, y + 17);
    FillRect(dc, &b, (HBRUSH)GetStockObject(BLACK_BRUSH));
    SetRect(&b, x + 6, y + 6, x + 8, y + 17);
    FillRect(dc, &b, GetSysColorBrush(COLOR_HIGHLIGHT));
    SetRect(&b, x + 9, y + 12, x + 11, y + 17);
    FillRect(dc, &b, (HBRUSH)GetStockObject(GRAY_BRUSH));
}

/**
 * @brief The Result box's picture (OLE2UIresimage): RIM_IMAGESET picks one, drawn by w16.
 * @param h the window
 * @param m the message
 * @param w its wParam
 * @param l its lParam
 * @return the message's answer
 */
static LRESULT CALLBACK resimage_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case RIM_IMAGESET:
        SetWindowLongA(h, 0, (LONG)w);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case RIM_IMAGEQUERY:
        return GetWindowLongA(h, 0);
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        int kind = (int)GetWindowLongA(h, 0);
        RECT r;
        GetClientRect(h, &r);
        if (kind == RESULTIMAGE_PASTE) {
            /* a clipboard with a page on it */
            int x = (r.right - 18) / 2, y = (r.bottom - 24) / 2;
            RECT b;
            HBRUSH clip = CreateSolidBrush(RGB(128, 128, 0));
            SetRect(&b, x, y + 2, x + 18, y + 24);
            FillRect(dc, &b, clip);
            FrameRect(dc, &b, (HBRUSH)GetStockObject(BLACK_BRUSH));
            DeleteObject(clip);
            SetRect(&b, x + 6, y, x + 12, y + 4);
            FillRect(dc, &b, (HBRUSH)GetStockObject(GRAY_BRUSH));
            doc(dc, x + 5, y + 6);
        } else if (kind != RESULTIMAGE_NONE) {
            int x = (r.right - 44) / 2, y = (r.bottom - 22) / 2;
            doc(dc, x, y);
            if (kind == RESULTIMAGE_EMBEDICON || kind == RESULTIMAGE_LINKICON) {
                HICON ic = LoadIconA(NULL, IDI_APPLICATION);
                DrawIcon(dc, x + 22, y - 6, ic);
            } else {
                doc(dc, x + 26, y);
                chart(dc, x + 26, y);
                chart(dc, x, y);
            }
            if (kind == RESULTIMAGE_LINK || kind == RESULTIMAGE_LINKICON) {
                MoveToEx(dc, x + 17, y + 10, 0);
                LineTo(dc, x + 25, y + 10);
                LineTo(dc, x + 22, y + 7);
                MoveToEx(dc, x + 25, y + 10, 0);
                LineTo(dc, x + 22, y + 13);
            }
        }
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcA(h, m, w, l);
}

/* ---- the W forms and the rest of the exports ---- */

#define WFAIL(name, T) UINT WINAPI name(T p) { (void)p; return OLEUI_ERR_DIALOGFAILURE; }
WFAIL(OleUIBusyW, LPOLEUIBUSYW)
WFAIL(OleUIChangeIconW, LPOLEUICHANGEICONW)
WFAIL(OleUIChangeSourceW, LPOLEUICHANGESOURCEW)
WFAIL(OleUIConvertW, LPOLEUICONVERTW)
WFAIL(OleUIEditLinksW, LPOLEUIEDITLINKSW)
WFAIL(OleUIInsertObjectW, LPOLEUIINSERTOBJECTW)
WFAIL(OleUIObjectPropertiesW, LPOLEUIOBJECTPROPSW)
WFAIL(OleUIPasteSpecialW, LPOLEUIPASTESPECIALW)

BOOL WINAPI OleUIAddVerbMenuW(LPOLEOBJECT o, LPCWSTR s, HMENU m, UINT pos, UINT first, UINT last, BOOL conv,
                              UINT idconv, HMENU *sub)
{
    (void)o, (void)s, (void)m, (void)pos, (void)first, (void)last, (void)conv, (void)idconv, (void)sub;
    return FALSE;                       /* (3.1's Win32s: 0, no error) */
}

/**
 * @brief The W form: FALSE (3.1's Win32s).
 * @return FALSE
 */
BOOL WINAPI OleUIUpdateLinksW(LPOLEUILINKCONTAINERW c, HWND h, LPWSTR t, int n)
{
    (void)c, (void)h, (void)t, (void)n;
    return FALSE;
}

/**
 * @brief (no C run-time library: ZeroMemory's)
 */
void *memset(void *d, int c, size_t n)
{
    BYTE *p = (BYTE *)d;
    while (n--)
        *p++ = (BYTE)c;
    return d;
}

/**
 * @brief the entry (not named DllMain: OpenWatcom would bring its own start-up)
 */
BOOL WINAPI oledlg_entry(HINSTANCE inst, DWORD reason, LPVOID res)
{
    (void)res;
    if (reason == DLL_PROCESS_ATTACH) {
        WNDCLASSA wc;
        od_inst = inst;
        ZeroMemory(&wc, sizeof wc);
        wc.style = CS_GLOBALCLASS;
        wc.lpfnWndProc = iconbox_proc;
        wc.cbWndExtra = 4;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
        wc.lpszClassName = "OLE2UIiconbox";
        RegisterClassA(&wc);
        wc.lpfnWndProc = resimage_proc;
        wc.lpszClassName = "OLE2UIresimage";
        RegisterClassA(&wc);
    }
    return TRUE;
}
