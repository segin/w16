/**
 * @file ole.c
 * @brief w16 Paintbrush as an OLE 1.0 server (OLESVR.DLL): class PBrush,
 *        "Paintbrush Picture", StdFileEditing, verb 0 Edit, embedding.
 *
 * Started with -Embedding (or /Embedding), Paintbrush registers its server
 * (OLE_SERVER_MULTI: an instance an object) and stays hidden until the
 * client shows the object. The client's StdNewDocument or StdEditDocument
 * comes as Create or Edit (a new picture; Edit's then comes in SetData as
 * Native), CreateFromTemplate opens a file as the new object's picture,
 * Open opens a file (a link's source). The document's one object is the
 * whole picture (item ""); its formats, in EnumFormats's order: Native (a
 * BMP file's bytes, as 3.1's), OwnerLink and ObjectLink ("PBrush", the
 * document, the item), CF_METAFILEPICT (a StretchDIBits record, left out
 * with Options > Omit Picture Format), CF_DIB and CF_BITMAP.
 * While embedded, the title is "Paintbrush - Paintbrush Picture in <the
 * client's document>", File's Save is "&Update" and Exit is "E&xit &&
 * Return to <the client's document>". Update tells the client
 * (OleSavedServerDoc); Exit with changes asks first, then the document and
 * the server are revoked and Paintbrush ends when OLESVR has released it.
 * At its start Paintbrush also adds its classes to the registration
 * database and bmp= and pcx= to WIN.INI's [extensions], when they are not
 * there yet.
 * Not done yet: linking a cutout (Edit > Copy's OLE formats, the item
 * "left top right bottom"), the document's registration when it is not
 * embedded (links to a file open in Paintbrush), 3.1's Update dialog
 * (here a message box; UNVERIFIED its wording).
 */
#define SERVERONLY
#include "pbrush.h"
#include <ole.h>

BOOL g_embedded;                        /**< started by OLE */
static char host[80];                   /**< the client's document, from SetHostNames */

static OLESERVERVTBL svtbl;
static OLESERVERDOCVTBL dvtbl;
static OLEOBJECTVTBL ovtbl;

static struct {
    OLESERVER s;
    LHSERVER lh;
    BOOL released;
} srv;

static struct {
    OLESERVERDOC d;
    LHSERVERDOC lh;
    BOOL live;
} doc;

static struct {
    OLEOBJECT o;
    LPOLECLIENT client;
} obj;

static OLECLIPFORMAT cf_native, cf_ownerlink, cf_objectlink;

/* ---- the picture as data ---- */

/**
 * @brief The picture as a packed DIB (header, colours, bits), 4 bits a
 *        pixel (1 for a black and white picture), after `skip` bytes left
 *        for a caller's header.
 * @param skip bytes before the DIB
 * @return the global block, or NULL
 */
static HGLOBAL picture_dib(WORD skip)
{
    struct {
        BITMAPINFOHEADER h;
        RGBQUAD c[16];
    } bi;
    int bpp = g_mono ? 1 : 4, colors = 1 << bpp;
    DWORD row = ((DWORD)g_imgw * bpp + 31) / 32 * 4, bytes = row * g_imgh;
    DWORD head = sizeof bi.h + colors * sizeof(RGBQUAD);
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, skip + head + bytes);
    LPSTR p = g ? GlobalLock(g) : 0;
    if (!p) {
        if (g)
            GlobalFree(g);
        return 0;
    }
    pb_zero(&bi, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = g_imgw;
    bi.h.biHeight = g_imgh;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = bpp;
    bi.h.biSizeImage = bytes;
    {
        /* the screen's resolution in pixels a metre (96 dpi: 3780, as 3.1's) */
        HDC screen = GetDC(0);
        bi.h.biXPelsPerMeter = ((long)GetDeviceCaps(screen, LOGPIXELSX) * 10000 + 127) / 254;
        bi.h.biYPelsPerMeter = ((long)GetDeviceCaps(screen, LOGPIXELSY) * 10000 + 127) / 254;
        ReleaseDC(0, screen);
    }
    GetDIBits(g_imgdc, g_img, 0, g_imgh, p + skip + (WORD)head, (LPBITMAPINFO)&bi, DIB_RGB_COLORS);
    hmemcpy(p + skip, &bi, head);
    GlobalUnlock(g);
    return g;
}

/**
 * @brief Native: the picture as a BMP file's bytes.
 */
static HGLOBAL native_data(void)
{
    HGLOBAL g = picture_dib(sizeof(BITMAPFILEHEADER));
    BITMAPFILEHEADER __far *fh;
    LPBITMAPINFOHEADER bi;
    if (!g)
        return 0;
    fh = (BITMAPFILEHEADER __far *)GlobalLock(g);
    bi = (LPBITMAPINFOHEADER)(fh + 1);
    fh->bfType = 0x4D42;
    fh->bfOffBits = sizeof *fh + bi->biSize + (bi->biBitCount == 1 ? 2 : 16) * sizeof(RGBQUAD);
    fh->bfSize = fh->bfOffBits + bi->biSizeImage;    /* (exact: not the block's rounded size) */
    fh->bfReserved1 = fh->bfReserved2 = 0;
    GlobalUnlock(g);
    return g;
}

/**
 * @brief Native set by the client: a BMP file's bytes become the picture.
 * @return OLE_OK, or OLE_ERROR_FORMAT
 */
static OLESTATUS set_native(HGLOBAL g)
{
    BITMAPFILEHEADER __far *fh = (BITMAPFILEHEADER __far *)GlobalLock(g);
    LPBITMAPINFOHEADER bi;
    OLESTATUS r = OLE_ERROR_FORMAT;
    if (!fh)
        return OLE_ERROR_MEMORY;
    bi = (LPBITMAPINFOHEADER)(fh + 1);
    if (fh->bfType == 0x4D42 && bi->biSize == sizeof *bi && bi->biWidth > 0 && bi->biHeight > 0 &&
        bi->biWidth <= 4000 && bi->biHeight <= 4000) {
        g_mono = bi->biBitCount == 1;
        if (pb_new_image((int)bi->biWidth, (int)bi->biHeight)) {
            HDC screen = GetDC(0);
            SetDIBits(screen, g_img, 0, (UINT)bi->biHeight, (LPSTR)fh + (WORD)fh->bfOffBits, (LPBITMAPINFO)bi,
                      DIB_RGB_COLORS);
            ReleaseDC(0, screen);
            InvalidateRect(g_paint, NULL, FALSE);
            g_dirty = FALSE;
            r = OLE_OK;
        } else
            r = OLE_ERROR_MEMORY;
    }
    GlobalUnlock(g);
    return r;
}

/**
 * @brief OwnerLink and ObjectLink: "PBrush", the document, the item "".
 */
static HGLOBAL link_data(void)
{
    LPCSTR d = g_path[0] ? (LPCSTR)g_path : (LPCSTR)host;
    int n = lstrlen(d);
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, 7 + n + 3);
    LPSTR p = g ? GlobalLock(g) : 0;
    if (!p)
        return g;
    lstrcpy(p, "PBrush");
    lstrcpy(p + 7, d);
    GlobalUnlock(g);
    return g;
}

/**
 * @brief CF_METAFILEPICT: the picture as one StretchDIBits, in HIMETRIC
 *        units of its size on the screen.
 */
static HGLOBAL metafile_data(void)
{
    HGLOBAL dib = picture_dib(0), g = 0;
    LPBITMAPINFOHEADER bi;
    HDC mdc, screen;
    HMETAFILE mf;
    LPMETAFILEPICT mp;
    int dx, dy;
    if (!dib)
        return 0;
    bi = (LPBITMAPINFOHEADER)GlobalLock(dib);
    mdc = CreateMetaFile(NULL);
    if (mdc) {
        SetWindowOrg(mdc, 0, 0);
        SetWindowExt(mdc, g_imgw, g_imgh);
        StretchDIBits(mdc, 0, 0, g_imgw, g_imgh, 0, 0, g_imgw, g_imgh,
                      (LPSTR)bi + (WORD)bi->biSize + (bi->biBitCount == 1 ? 2 : 16) * sizeof(RGBQUAD),
                      (LPBITMAPINFO)bi, DIB_RGB_COLORS, SRCCOPY);
        mf = CloseMetaFile(mdc);
        g = mf ? GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof(METAFILEPICT)) : 0;
        mp = g ? (LPMETAFILEPICT)GlobalLock(g) : 0;
        if (mp) {
            screen = GetDC(0);
            dx = GetDeviceCaps(screen, LOGPIXELSX);
            dy = GetDeviceCaps(screen, LOGPIXELSY);
            ReleaseDC(0, screen);
            mp->mm = MM_ANISOTROPIC;
            mp->xExt = (int)((long)g_imgw * 2540 / dx);
            mp->yExt = (int)((long)g_imgh * 2540 / dy);
            mp->hMF = mf;
            GlobalUnlock(g);
        } else if (mf)
            DeleteMetaFile(mf);
    }
    GlobalUnlock(dib);
    GlobalFree(dib);
    return g;
}

/**
 * @brief CF_BITMAP: a copy of the picture.
 */
static HBITMAP bitmap_data(void)
{
    HBITMAP bm = CreateCompatibleBitmap(g_imgdc, g_imgw, g_imgh), old;
    HDC dc;
    if (!bm)
        return 0;
    dc = CreateCompatibleDC(g_imgdc);
    old = SelectObject(dc, bm);
    BitBlt(dc, 0, 0, g_imgw, g_imgh, g_imgdc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteDC(dc);
    return bm;
}

/* ---- the object ---- */

LPVOID CALLBACK _export obj_queryprotocol(LPOLEOBJECT o, OLE_LPCSTR proto)
{
    return lstrcmp(proto, "StdFileEditing") ? NULL : (LPVOID)o;
}

OLESTATUS CALLBACK _export obj_release(LPOLEOBJECT o)
{
    (void)o;
    obj.client = 0;
    return OLE_OK;
}

OLESTATUS CALLBACK _export obj_show(LPOLEOBJECT o, BOOL focus)
{
    (void)o;
    ShowWindow(g_frame, IsIconic(g_frame) ? SW_RESTORE : SW_SHOWNORMAL);
    if (focus)
        SetActiveWindow(g_frame);
    BringWindowToTop(g_frame);
    UpdateWindow(g_frame);
    return OLE_OK;
}

OLESTATUS CALLBACK _export obj_doverb(LPOLEOBJECT o, UINT verb, BOOL show, BOOL focus)
{
    if (verb != 0)
        return OLE_ERROR_DOVERB;
    return show ? obj_show(o, focus) : OLE_OK;
}

OLESTATUS CALLBACK _export obj_getdata(LPOLEOBJECT o, OLECLIPFORMAT cf, HANDLE FAR *out)
{
    (void)o;
    if (cf == cf_native)
        *out = native_data();
    else if (cf == cf_ownerlink || cf == cf_objectlink)
        *out = link_data();
    else if (cf == CF_METAFILEPICT && !GetProfileInt("Paintbrush", "OmitPictureFormat", 0))
        *out = metafile_data();
    else if (cf == CF_DIB)
        *out = picture_dib(0);
    else if (cf == CF_BITMAP)
        *out = bitmap_data();
    else
        return OLE_ERROR_FORMAT;
    return *out ? OLE_OK : OLE_ERROR_MEMORY;
}

OLESTATUS CALLBACK _export obj_setdata(LPOLEOBJECT o, OLECLIPFORMAT cf, HANDLE data)
{
    OLESTATUS r;
    (void)o;
    if (cf != cf_native)
        return OLE_ERROR_FORMAT;
    r = set_native(data);
    GlobalFree(data);
    return r;
}

OLESTATUS CALLBACK _export obj_settargetdevice(LPOLEOBJECT o, HGLOBAL td)
{
    (void)o;
    if (td)
        GlobalFree(td);
    return OLE_OK;
}

OLESTATUS CALLBACK _export obj_setbounds(LPOLEOBJECT o, OLE_CONST RECT FAR *r)
{
    (void)o, (void)r;
    return OLE_OK;
}

OLECLIPFORMAT CALLBACK _export obj_enumformats(LPOLEOBJECT o, OLECLIPFORMAT cf)
{
    BOOL omit = GetProfileInt("Paintbrush", "OmitPictureFormat", 0) != 0;
    (void)o;
    if (cf == 0)
        return cf_native;
    if (cf == cf_native)
        return cf_ownerlink;
    if (cf == cf_ownerlink)
        return cf_objectlink;
    if (cf == cf_objectlink)
        return omit ? CF_DIB : CF_METAFILEPICT;
    if (cf == CF_METAFILEPICT)
        return CF_DIB;
    if (cf == CF_DIB)
        return CF_BITMAP;
    return 0;
}

OLESTATUS CALLBACK _export obj_setcolorscheme(LPOLEOBJECT o, OLE_CONST LOGPALETTE FAR *p)
{
    (void)o, (void)p;
    return OLE_OK;
}

/* ---- the document ---- */

OLESTATUS CALLBACK _export doc_save(LPOLESERVERDOC d)
{
    (void)d;
    if (g_path[0] && !g_embedded)
        return file_save(g_path) ? OLE_OK : OLE_ERROR_GENERIC;
    return OLE_OK;
}

OLESTATUS CALLBACK _export doc_close(LPOLESERVERDOC d)
{
    (void)d;
    if (doc.live) {
        doc.live = FALSE;
        OleRevokeServerDoc(doc.lh);
    }
    /* the object closed by its client: nothing left to do, so the server
       is revoked at once, within StdCloseDocument (3.1's, olesvr@tree: its
       server's TERMINATE before the client's wait ends); the frame goes
       when OLESVR releases the server (srv_release) */
    if (g_embedded && !srv.released)
        if (OleRevokeServer(srv.lh) != OLE_WAIT_FOR_RELEASE)
            PostMessage(g_frame, WM_USER + 1, 0, 0);
    return OLE_OK;
}

OLESTATUS CALLBACK _export doc_sethostnames(LPOLESERVERDOC d, OLE_LPCSTR client, OLE_LPCSTR cdoc)
{
    char t[200];
    HMENU m = GetMenu(g_frame);
    (void)d, (void)client;
    lstrcpyn(host, cdoc, sizeof host);
    wsprintf(t, "Paintbrush - Paintbrush Picture in %s", (LPSTR)host);
    SetWindowText(g_frame, t);
    ModifyMenu(m, CMD_SAVE, MF_BYCOMMAND | MF_STRING, CMD_SAVE, "&Update");
    wsprintf(t, "E&xit && Return to %s", (LPSTR)host);
    ModifyMenu(m, CMD_EXIT, MF_BYCOMMAND | MF_STRING, CMD_EXIT, t);
    return OLE_OK;
}

OLESTATUS CALLBACK _export doc_setdocdimensions(LPOLESERVERDOC d, OLE_CONST RECT FAR *r)
{
    (void)d, (void)r;
    return OLE_OK;
}

OLESTATUS CALLBACK _export doc_getobject(LPOLESERVERDOC d, OLE_LPCSTR item, LPOLEOBJECT FAR *out,
                                         LPOLECLIENT client)
{
    (void)d, (void)item;
    obj.client = client;
    *out = &obj.o;
    return OLE_OK;
}

OLESTATUS CALLBACK _export doc_release(LPOLESERVERDOC d)
{
    (void)d;
    doc.live = FALSE;
    return OLE_OK;
}

OLESTATUS CALLBACK _export doc_setcolorscheme(LPOLESERVERDOC d, OLE_CONST LOGPALETTE FAR *p)
{
    (void)d, (void)p;
    return OLE_OK;
}

OLESTATUS CALLBACK _export doc_execute(LPOLESERVERDOC d, HGLOBAL g)
{
    (void)d, (void)g;
    return OLE_ERROR_COMMAND;
}

/* ---- the server ---- */

/**
 * @brief A document of the server's: the one picture.
 */
static OLESTATUS new_doc(LHSERVERDOC lh, LPOLESERVERDOC FAR *out)
{
    if (doc.live)
        return OLE_ERROR_GENERIC;       /* (an instance an object) */
    doc.lh = lh;
    doc.live = TRUE;
    *out = &doc.d;
    return OLE_OK;
}

OLESTATUS CALLBACK _export srv_open(LPOLESERVER s, LHSERVERDOC lh, OLE_LPCSTR name, LPOLESERVERDOC FAR *out)
{
    (void)s;
    if (!file_load(name))
        return OLE_ERROR_OPEN;
    lstrcpyn(g_path, name, sizeof g_path);
    g_embedded = FALSE;
    pb_title();
    return new_doc(lh, out);
}

OLESTATUS CALLBACK _export srv_create(LPOLESERVER s, LHSERVERDOC lh, OLE_LPCSTR cls, OLE_LPCSTR name,
                                      LPOLESERVERDOC FAR *out)
{
    (void)s, (void)cls, (void)name;
    g_path[0] = 0;
    g_dirty = FALSE;
    return new_doc(lh, out);
}

OLESTATUS CALLBACK _export srv_createfromtemplate(LPOLESERVER s, LHSERVERDOC lh, OLE_LPCSTR cls,
                                                  OLE_LPCSTR name, OLE_LPCSTR templ, LPOLESERVERDOC FAR *out)
{
    (void)s, (void)cls, (void)name;
    if (!file_load(templ))
        return OLE_ERROR_TEMPLATE;
    g_path[0] = 0;
    g_dirty = FALSE;
    return new_doc(lh, out);
}

OLESTATUS CALLBACK _export srv_edit(LPOLESERVER s, LHSERVERDOC lh, OLE_LPCSTR cls, OLE_LPCSTR name,
                                    LPOLESERVERDOC FAR *out)
{
    (void)s, (void)cls, (void)name;
    g_path[0] = 0;
    return new_doc(lh, out);
}

OLESTATUS CALLBACK _export srv_exit(LPOLESERVER s)
{
    (void)s;
    ole_end();
    return OLE_OK;
}

OLESTATUS CALLBACK _export srv_release(LPOLESERVER s)
{
    (void)s;
    srv.released = TRUE;
    /* released: nothing more to do (ole_end may be waiting for this) */
    if (g_frame)
        PostMessage(g_frame, WM_USER + 1, 0, 0);
    return OLE_OK;
}

OLESTATUS CALLBACK _export srv_execute(LPOLESERVER s, HGLOBAL g)
{
    (void)s, (void)g;
    return OLE_ERROR_COMMAND;
}

/* ---- Paintbrush's side ---- */

/**
 * @brief The registration database's PBrush keys and WIN.INI's
 *        [extensions], each set when it is missing.
 */
static void ole_register_class(void)
{
    char b[80];
    LONG n = sizeof b;
    static const char *const keys[][2] = {
        { "PBrush", "Paintbrush Picture" },
        { "PBrush\\protocol\\StdFileEditing\\server", "pbrush.exe" },
        { "PBrush\\protocol\\StdFileEditing\\verb\\0", "Edit" },
    };
    int i;
    for (i = 0; i < 3; i++) {
        n = sizeof b;
        if (RegQueryValue(HKEY_CLASSES_ROOT, keys[i][0], b, &n) != ERROR_SUCCESS || !b[0])
            RegSetValue(HKEY_CLASSES_ROOT, keys[i][0], REG_SZ, keys[i][1], lstrlen(keys[i][1]));
    }
    if (!GetProfileString("extensions", "bmp", "", b, sizeof b))
        WriteProfileString("extensions", "bmp", "pbrush.exe ^.bmp");
    if (!GetProfileString("extensions", "pcx", "", b, sizeof b))
        WriteProfileString("extensions", "pcx", "pbrush.exe ^.pcx");
}

/**
 * @brief Fills a vtable of n entries with procedure instances.
 */
static void fill(FARPROC FAR *v, FARPROC const *f, int n)
{
    int i;
    for (i = 0; i < n; i++)
        v[i] = MakeProcInstance(f[i], g_inst);
}

/**
 * @brief Paintbrush's start: the classes registered; with -Embedding the
 *        server too.
 * @param cmd the command line (its -Embedding or /Embedding taken out)
 * @return TRUE when started by OLE (the window stays hidden)
 */
BOOL ole_start(LPSTR cmd)
{
    static FARPROC const sf[] = { (FARPROC)srv_open, (FARPROC)srv_create, (FARPROC)srv_createfromtemplate,
                                  (FARPROC)srv_edit, (FARPROC)srv_exit, (FARPROC)srv_release,
                                  (FARPROC)srv_execute };
    static FARPROC const df[] = { (FARPROC)doc_save, (FARPROC)doc_close, (FARPROC)doc_sethostnames,
                                  (FARPROC)doc_setdocdimensions, (FARPROC)doc_getobject, (FARPROC)doc_release,
                                  (FARPROC)doc_setcolorscheme, (FARPROC)doc_execute };
    static FARPROC const of[] = { (FARPROC)obj_queryprotocol, (FARPROC)obj_release, (FARPROC)obj_show,
                                  (FARPROC)obj_doverb, (FARPROC)obj_getdata, (FARPROC)obj_setdata,
                                  (FARPROC)obj_settargetdevice, (FARPROC)obj_setbounds,
                                  (FARPROC)obj_enumformats, (FARPROC)obj_setcolorscheme };
    LPSTR p = cmd;
    ole_register_class();
    while (*p == ' ')
        p++;
    {
        char w[10];
        int i;
        for (i = 0; i < 9 && p[1 + i] && p[1 + i] != ' '; i++)
            w[i] = p[1 + i];
        w[i] = 0;
        if (!((*p == '-' || *p == '/') && !lstrcmpi(w, "Embedding")))
            return FALSE;
        p += 1 + i;
        while (*p == ' ')
            p++;
        lstrcpy(cmd, p);                /* (what follows: a file to open, if any) */
    }
    cf_native = RegisterClipboardFormat("Native");
    cf_ownerlink = RegisterClipboardFormat("OwnerLink");
    cf_objectlink = RegisterClipboardFormat("ObjectLink");
    fill((FARPROC FAR *)&svtbl, sf, 7);
    fill((FARPROC FAR *)&dvtbl, df, 8);
    fill((FARPROC FAR *)&ovtbl, of, 10);
    srv.s.lpvtbl = &svtbl;
    doc.d.lpvtbl = &dvtbl;
    obj.o.lpvtbl = &ovtbl;
    if (OleRegisterServer("PBrush", &srv.s, &srv.lh, g_inst, OLE_SERVER_MULTI) != OLE_OK)
        return FALSE;
    g_embedded = TRUE;
    return TRUE;
}

/**
 * @brief File > Update while embedded: the client told of the picture.
 */
void ole_update(void)
{
    if (doc.live)
        OleSavedServerDoc(doc.lh);
    g_dirty = FALSE;
}

/**
 * @brief The end while embedded (Exit, the frame closed, or the client's
 *        StdExit): the document and the server revoked; the frame goes
 *        when OLESVR has released the server.
 */
void ole_end(void)
{
    static BOOL ending;
    MSG msg;
    if (ending)
        return;
    ending = TRUE;
    if (doc.live) {
        doc.live = FALSE;
        OleRevokeServerDoc(doc.lh);
    }
    if (OleRevokeServer(srv.lh) == OLE_WAIT_FOR_RELEASE)
        while (!srv.released && GetMessage(&msg, 0, 0, 0)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    g_embedded = FALSE;
    DestroyWindow(g_frame);
}

/**
 * @brief Exit while embedded, with changes: update the client first?
 * @return FALSE when the user cancelled
 */
BOOL ole_close_query(void)
{
    char m[200];
    int r;
    if (!g_dirty)
        return TRUE;
    wsprintf(m, "This object has changed. Update %s before proceeding?", (LPSTR)host);
    r = MessageBox(g_frame, m, "Paintbrush", MB_YESNOCANCEL | MB_ICONEXCLAMATION);
    if (r == IDCANCEL)
        return FALSE;
    if (r == IDYES)
        ole_update();
    return TRUE;
}
