/**
 * @file server.c
 * @brief w16 Object Packager as an OLE 1.0 server (OLESVR.DLL), class
 *        Package.
 *
 * As 3.1's: one document and one object a copy of the program. Verb 0,
 * Activate Contents, puts the content to use without showing this window
 * (an empty package shows it); when that is done the program ends, and the
 * document gets what has changed. Verb 1, Edit Package, shows the window.
 * Formats: the picture, Native (package.c), OwnerLink.
 */
#define SERVERONLY
#include "packager.h"

char hostapp[80];

static OLESERVERVTBL svtbl;
static OLESERVERDOCVTBL dvtbl;
static OLEOBJECTVTBL ovtbl;

static struct {
    OLESERVER s;
    LHSERVER lh;
    BOOL on, released;
} srv;

static struct {
    OLESERVERDOC d;
    LHSERVERDOC lh;
    BOOL live;
} sdoc;

static struct {
    OLEOBJECT o;
    LPOLECLIENT client;
} obj;

/* ---- the object ---- */

LPVOID CALLBACK _export ItemQueryProtocol(LPOLEOBJECT o, OLE_LPCSTR proto)
{
    return lstrcmpi(proto, "StdFileEditing") ? NULL : (LPVOID)o;
}

OLESTATUS CALLBACK _export ItemRelease(LPOLEOBJECT o)
{
    (void)o;
    obj.client = NULL;
    return OLE_OK;
}

OLESTATUS CALLBACK _export ItemShow(LPOLEOBJECT o, BOOL focus)
{
    (void)o;
    show_frame(focus);
    return OLE_OK;
}

OLESTATUS CALLBACK _export ItemDoVerb(LPOLEOBJECT o, UINT verb, BOOL show, BOOL focus)
{
    if (verb > 1)
        return OLE_ERROR_DOVERB;
    if (verb == 1 || !panes[CONTENT].now.kind)
        return show ? ItemShow(o, focus) : OLE_OK;
    /* (not from here: a program started now would keep the client waiting) */
    PostMessage(frame, WM_RUNCONTENT, 0, 0);
    return OLE_OK;
}

OLESTATUS CALLBACK _export ItemGetData(LPOLEOBJECT o, OLECLIPFORMAT cf, HANDLE FAR *out)
{
    (void)o;
    if (cf == cfNative)
        *out = package_data();
    else if (cf == CF_METAFILEPICT)
        *out = package_picture();
    else if (cf == cfOwnerLink)
        *out = package_owner();
    else
        return OLE_ERROR_FORMAT;
    return *out ? OLE_OK : OLE_ERROR_MEMORY;
}

OLESTATUS CALLBACK _export ItemSetData(LPOLEOBJECT o, OLECLIPFORMAT cf, HANDLE data)
{
    BOOL ok;
    (void)o;
    if (cf != cfNative)
        return OLE_ERROR_FORMAT;
    ok = package_read(data);
    GlobalFree(data);
    dirty = FALSE;
    return ok ? OLE_OK : OLE_ERROR_GENERIC;
}

OLESTATUS CALLBACK _export ItemSetTargetDevice(LPOLEOBJECT o, HGLOBAL td)
{
    (void)o;
    if (td)
        GlobalFree(td);
    return OLE_ERROR_GENERIC;
}

OLESTATUS CALLBACK _export ItemSetBounds(LPOLEOBJECT o, OLE_CONST RECT FAR *r)
{
    (void)o, (void)r;
    return OLE_ERROR_GENERIC;
}

OLECLIPFORMAT CALLBACK _export ItemEnumFormats(LPOLEOBJECT o, OLECLIPFORMAT cf)
{
    (void)o;
    return cf == 0 ? CF_METAFILEPICT : cf == CF_METAFILEPICT ? cfNative : 0;
}

OLESTATUS CALLBACK _export ItemSetColorScheme(LPOLEOBJECT o, OLE_CONST LOGPALETTE FAR *p)
{
    (void)o, (void)p;
    return OLE_ERROR_GENERIC;
}

/* ---- the document ---- */

OLESTATUS CALLBACK _export DocSave(LPOLESERVERDOC d)
{
    (void)d;
    return OLE_OK;
}

OLESTATUS CALLBACK _export DocClose(LPOLESERVERDOC d)
{
    (void)d;
    PostMessage(frame, WM_CLOSE, 1, 0);
    return OLE_OK;
}

OLESTATUS CALLBACK _export DocSetHostNames(LPOLESERVERDOC d, OLE_LPCSTR app, OLE_LPCSTR name)
{
    (void)d;
    lstrcpyn(hostapp, app, sizeof hostapp);
    set_title(name);
    return OLE_OK;
}

OLESTATUS CALLBACK _export DocSetDocDimensions(LPOLESERVERDOC d, OLE_CONST RECT FAR *r)
{
    (void)d, (void)r;
    return OLE_ERROR_GENERIC;
}

OLESTATUS CALLBACK _export DocGetObject(LPOLESERVERDOC d, OLE_LPCSTR item, LPOLEOBJECT FAR *out,
                                        LPOLECLIENT client)
{
    (void)d, (void)item;
    obj.client = client;
    *out = &obj.o;
    return OLE_OK;
}

OLESTATUS CALLBACK _export DocRelease(LPOLESERVERDOC d)
{
    (void)d;
    sdoc.live = FALSE;
    return OLE_OK;
}

OLESTATUS CALLBACK _export DocSetColorScheme(LPOLESERVERDOC d, OLE_CONST LOGPALETTE FAR *p)
{
    (void)d, (void)p;
    return OLE_ERROR_GENERIC;
}

OLESTATUS CALLBACK _export DocExecute(LPOLESERVERDOC d, HGLOBAL g)
{
    (void)d, (void)g;
    return OLE_ERROR_COMMAND;
}

/* ---- the server ---- */

static OLESTATUS opened(LHSERVERDOC lh, LPOLESERVERDOC FAR *out, OLE_LPCSTR name, BOOL in)
{
    sdoc.lh = lh;
    sdoc.live = TRUE;
    embedded = in;
    dirty = FALSE;
    if (in)
        set_title(name);
    *out = &sdoc.d;
    return OLE_OK;
}

OLESTATUS CALLBACK _export SrvrOpen(LPOLESERVER s, LHSERVERDOC lh, OLE_LPCSTR name, LPOLESERVERDOC FAR *out)
{
    (void)s;
    new_package();
    if (!take_file(name, FALSE))
        return OLE_ERROR_OPEN;
    return opened(lh, out, name, FALSE);
}

OLESTATUS CALLBACK _export SrvrCreate(LPOLESERVER s, LHSERVERDOC lh, OLE_LPCSTR cls, OLE_LPCSTR name,
                                      LPOLESERVERDOC FAR *out)
{
    (void)s, (void)cls;
    new_package();
    return opened(lh, out, name, TRUE);
}

OLESTATUS CALLBACK _export SrvrCreateFromTemplate(LPOLESERVER s, LHSERVERDOC lh, OLE_LPCSTR cls,
                                                  OLE_LPCSTR name, OLE_LPCSTR templ, LPOLESERVERDOC FAR *out)
{
    (void)s, (void)cls;
    new_package();
    if (!take_file(templ, FALSE))
        return OLE_ERROR_TEMPLATE;
    return opened(lh, out, name, TRUE);
}

OLESTATUS CALLBACK _export SrvrEdit(LPOLESERVER s, LHSERVERDOC lh, OLE_LPCSTR cls, OLE_LPCSTR name,
                                    LPOLESERVERDOC FAR *out)
{
    (void)s, (void)cls;
    new_package();
    return opened(lh, out, name, TRUE);
}

OLESTATUS CALLBACK _export SrvrExit(LPOLESERVER s)
{
    (void)s;
    PostMessage(frame, WM_CLOSE, 1, 0);
    return OLE_OK;
}

OLESTATUS CALLBACK _export SrvrRelease(LPOLESERVER s)
{
    (void)s;
    srv.released = TRUE;
    /* nobody needs us: unless the content is still out with a program */
    if (frame && !IsWindowVisible(frame) && !panes[CONTENT].now.temp[0])
        PostMessage(frame, WM_CLOSE, 1, 0);
    return OLE_OK;
}

OLESTATUS CALLBACK _export SrvrExecute(LPOLESERVER s, HGLOBAL g)
{
    (void)s, (void)g;
    return OLE_ERROR_COMMAND;
}

/** @brief The class put into the registration database when it is missing. */
static void register_class(void)
{
    char b[40];
    LONG n = sizeof b;
    static const char server[] = "packager.exe";
    if (RegQueryValue(HKEY_CLASSES_ROOT, "Package", b, &n) == ERROR_SUCCESS)
        return;
    lstrcpy(b, str(IDS_CLASSNAME));
    RegSetValue(HKEY_CLASSES_ROOT, "Package", REG_SZ, b, lstrlen(b));
    RegSetValue(HKEY_CLASSES_ROOT, "Package\\protocol\\StdFileEditing\\server", REG_SZ, server,
                sizeof server - 1);
    lstrcpy(b, str(IDS_VERB0TEXT));
    RegSetValue(HKEY_CLASSES_ROOT, "Package\\protocol\\StdFileEditing\\verb\\0", REG_SZ, b, lstrlen(b));
    lstrcpy(b, str(IDS_VERB1TEXT));
    RegSetValue(HKEY_CLASSES_ROOT, "Package\\protocol\\StdFileEditing\\verb\\1", REG_SZ, b, lstrlen(b));
}

static void fill(FARPROC FAR *v, FARPROC const *f, int n)
{
    int i;
    for (i = 0; i < n; i++)
        v[i] = MakeProcInstance(f[i], inst);
}

BOOL server_start(void)
{
    static FARPROC const sf[] = { (FARPROC)SrvrOpen, (FARPROC)SrvrCreate, (FARPROC)SrvrCreateFromTemplate,
                                  (FARPROC)SrvrEdit, (FARPROC)SrvrExit, (FARPROC)SrvrRelease,
                                  (FARPROC)SrvrExecute };
    static FARPROC const df[] = { (FARPROC)DocSave, (FARPROC)DocClose, (FARPROC)DocSetHostNames,
                                  (FARPROC)DocSetDocDimensions, (FARPROC)DocGetObject, (FARPROC)DocRelease,
                                  (FARPROC)DocSetColorScheme, (FARPROC)DocExecute };
    static FARPROC const of[] = { (FARPROC)ItemQueryProtocol, (FARPROC)ItemRelease, (FARPROC)ItemShow,
                                  (FARPROC)ItemDoVerb, (FARPROC)ItemGetData, (FARPROC)ItemSetData,
                                  (FARPROC)ItemSetTargetDevice, (FARPROC)ItemSetBounds,
                                  (FARPROC)ItemEnumFormats, (FARPROC)ItemSetColorScheme };
    register_class();
    fill((FARPROC FAR *)&svtbl, sf, 7);
    fill((FARPROC FAR *)&dvtbl, df, 8);
    fill((FARPROC FAR *)&ovtbl, of, 10);
    srv.s.lpvtbl = &svtbl;
    sdoc.d.lpvtbl = &dvtbl;
    obj.o.lpvtbl = &ovtbl;
    srv.on = OleRegisterServer("Package", &srv.s, &srv.lh, inst, OLE_SERVER_SINGLE) == OLE_OK;
    return srv.on;
}

/** @brief Started with -Embedding FILE: the file is the document. */
BOOL server_open_file(LPCSTR path)
{
    if (!srv.on || OleRegisterServerDoc(srv.lh, path, &sdoc.d, &sdoc.lh) != OLE_OK)
        return FALSE;
    sdoc.live = TRUE;
    return TRUE;
}

/** @brief The package for the client, which is told that we end. */
void server_closed(void)
{
    if (obj.client)
        obj.client->lpvtbl->CallBack(obj.client, OLE_CLOSED, &obj.o);
}

/** @brief File, Update. */
OLESTATUS server_update(void)
{
    return sdoc.live ? OleSavedServerDoc(sdoc.lh) : OLE_OK;
}

/** @brief File, New while embedded: this is no document's package now. */
void server_newdoc(void)
{
    if (sdoc.live) {
        sdoc.live = FALSE;
        OleRevokeServerDoc(sdoc.lh);
    }
    embedded = FALSE;
    obj.client = NULL;
}

void server_stop(void)
{
    server_newdoc();
    if (!srv.on)
        return;
    srv.on = FALSE;
    srv.released = FALSE;
    if (OleRevokeServer(srv.lh) == OLE_WAIT_FOR_RELEASE)
        while (!srv.released && pump())
            ;
}
