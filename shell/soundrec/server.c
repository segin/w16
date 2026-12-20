/**
 * @file server.c
 * @brief w16 Sound Recorder as an OLE 1.0 server (OLESVR.DLL), class
 *        SoundRec, "Sound", and its clipboard (Edit > Copy).
 *
 * As 3.1's: at its start the registration database gets the SoundRec
 * class when it is missing or not "Sound" (StdFileEditing's server
 * SoundRec.exe, verbs 0 &Play and 1 &Edit, StdExecute's server, the open
 * command); the server is registered single-instance. The one object is
 * the whole sound; its formats in EnumFormats's order: ObjectLink,
 * OwnerLink ("SoundRec", the file, ""), CF_BITMAP and CF_METAFILEPICT (the
 * icon), Native (the sound as a RIFF WAVE file's bytes). Verb 0 plays the
 * sound, without showing the window unless WIN.INI [SoundRec]
 * ShowWhilePlaying is set (then it hides again when the play ends); verb
 * 1 shows the window. While embedded File's Save is "&Update" and the
 * title "Sound in DOCUMENT". Edit > Copy offers Native, CF_WAVE, the
 * picture and the bitmap rendered when asked for (WM_RENDERFORMAT), and
 * OwnerLink, and ObjectLink for a saved file, at once.
 */
#define SERVERONLY
#include "soundrec.h"
#include <ole.h>

UINT cfNative, cfOwnerLink, cfObjectLink;
BOOL gfClipboard;
static char host[80];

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
} doc;

static struct {
    OLEOBJECT o;
    LPOLECLIENT client;
} obj;

/* ---- the sound as data ---- */

/** @brief The document as a RIFF WAVE file's bytes in a shared block. */
HGLOBAL WaveToMemory(void)
{
    MMIOINFO mi;
    HMMIO h;
    HGLOBAL g = 0;
    _fmemset(&mi, 0, sizeof mi);
    mi.fccIOProc = FOURCC_MEM;
    mi.adwInfo[0] = 4096;               /* (grow in 4 KB steps) */
    h = mmioOpen(NULL, &mi, MMIO_CREATE | MMIO_READWRITE);
    if (!h)
        return 0;
    if (WriteWave(h)) {
        MMIOINFO got;
        DWORD n;
        mmioGetInfo(h, &got, 0);
        n = (DWORD)(got.pchNext - got.pchBuffer);
        mmioSetInfo(h, &got, 0);
        n = mmioSeek(h, 0, SEEK_CUR);
        g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, n ? n : 1);
        if (g) {
            mmioSeek(h, 0, SEEK_SET);
            mmioRead(h, (HPSTR)GlobalLock(g), n);
            GlobalUnlock(g);
        }
    }
    mmioClose(h, 0);
    return g;
}

/** @brief A RIFF WAVE in a block made the document (replace) . */
BOOL WaveFromMemory(HGLOBAL hg, BOOL replace)
{
    MMIOINFO mi;
    HMMIO h;
    LPWAVEFORMAT f;
    UINT cb;
    HGLOBAL hd;
    long n;
    BOOL ok;
    (void)replace;
    _fmemset(&mi, 0, sizeof mi);
    mi.fccIOProc = FOURCC_MEM;
    mi.pchBuffer = (HPSTR)GlobalLock(hg);
    mi.cchBuffer = GlobalSize(hg);
    h = mmioOpen(NULL, &mi, MMIO_READ);
    ok = h && ReadWave(h, &f, &cb, &hd, &n);
    if (h)
        mmioClose(h, 0);
    GlobalUnlock(hg);
    if (!ok)
        return FALSE;
    StopWave();
    FreeWave();
    gpWaveFormat = f;
    gcbWaveFormat = cb;
    ghWaveData = hd;
    gpWaveData = (char _huge *)GlobalLock(hd);
    glWaveSamples = n;
    glWavePosition = 0;
    SetDirty(FALSE);
    UpdateDisplay(TRUE);
    return TRUE;
}

static HGLOBAL link_data(void)
{
    LPCSTR d = gachFileName;
    int n = lstrlen(d);
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, 9 + n + 3);
    LPSTR p = g ? GlobalLock(g) : 0;
    if (!p)
        return g;
    lstrcpy(p, "SoundRec");
    lstrcpy(p + 9, d);
    GlobalUnlock(g);
    return g;
}

static HBITMAP icon_bitmap(void)
{
    HDC screen = GetDC(0), dc = CreateCompatibleDC(screen);
    int cx = GetSystemMetrics(SM_CXICON), cy = GetSystemMetrics(SM_CYICON);
    HBITMAP bm = CreateCompatibleBitmap(screen, cx, cy), old;
    RECT r;
    old = SelectObject(dc, bm);
    SetRect(&r, 0, 0, cx, cy);
    FillRect(dc, &r, GetStockObject(WHITE_BRUSH));
    DrawIcon(dc, 0, 0, LoadIcon(ghInst, MAKEINTRESOURCE(IDI_SOUNDREC)));
    SelectObject(dc, old);
    DeleteDC(dc);
    ReleaseDC(0, screen);
    return bm;
}

static HGLOBAL metafile_data(void)
{
    HBITMAP bm = icon_bitmap();
    HDC mdc = CreateMetaFile(NULL), screen, bdc;
    HMETAFILE mf;
    HGLOBAL g = 0;
    LPMETAFILEPICT mp;
    int cx = GetSystemMetrics(SM_CXICON), cy = GetSystemMetrics(SM_CYICON);
    if (!mdc) {
        DeleteObject(bm);
        return 0;
    }
    screen = GetDC(0);
    bdc = CreateCompatibleDC(screen);
    SelectObject(bdc, bm);
    SetWindowOrg(mdc, 0, 0);
    SetWindowExt(mdc, cx, cy);
    StretchBlt(mdc, 0, 0, cx, cy, bdc, 0, 0, cx, cy, SRCCOPY);
    mf = CloseMetaFile(mdc);
    g = mf ? GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof(METAFILEPICT)) : 0;
    mp = g ? (LPMETAFILEPICT)GlobalLock(g) : 0;
    if (mp) {
        mp->mm = MM_ANISOTROPIC;
        mp->xExt = (int)((long)cx * 2540 / GetDeviceCaps(screen, LOGPIXELSX));
        mp->yExt = (int)((long)cy * 2540 / GetDeviceCaps(screen, LOGPIXELSY));
        mp->hMF = mf;
        GlobalUnlock(g);
    } else if (mf)
        DeleteMetaFile(mf);
    DeleteDC(bdc);
    ReleaseDC(0, screen);
    DeleteObject(bm);
    return g;
}

/** @brief One clipboard format's data. */
HANDLE RenderFormat(UINT cf)
{
    if (cf == cfNative || cf == CF_WAVE)
        return WaveToMemory();
    if (cf == cfOwnerLink || cf == cfObjectLink)
        return link_data();
    if (cf == CF_METAFILEPICT)
        return metafile_data();
    if (cf == CF_BITMAP)
        return icon_bitmap();
    return 0;
}

/** @brief Edit > Copy: the formats put on the clipboard, the big ones to
 *  be rendered when asked for. */
BOOL CopyToClipboard(void)
{
    StopWave();
    if (!OpenClipboard(ghwndApp))
        return FALSE;
    EmptyClipboard();
    SetClipboardData(cfNative, NULL);
    SetClipboardData(CF_WAVE, NULL);
    SetClipboardData(CF_METAFILEPICT, NULL);
    SetClipboardData(CF_BITMAP, NULL);
    SetClipboardData(cfOwnerLink, link_data());
    if (!gfEmbedded && lstrcmp(gachFileName, gachUntitled))
        SetClipboardData(cfObjectLink, link_data());
    CloseClipboard();
    gfClipboard = TRUE;
    return TRUE;
}

/** @brief Before Sound Recorder ends: every format still to be rendered
 *  rendered now. */
void RenderAll(void)
{
    UINT cf = 0;
    if (!gfClipboard || !OpenClipboard(ghwndApp))
        return;
    if (GetClipboardOwner() == ghwndApp)
        while ((cf = EnumClipboardFormats(cf)) != 0)
            GetClipboardData(cf);
    CloseClipboard();
    gfClipboard = FALSE;
}

/* ---- the object ---- */

LPVOID CALLBACK _export ItemQueryProtocol(LPOLEOBJECT o, OLE_LPCSTR proto)
{
    return lstrcmp(proto, "StdFileEditing") ? NULL : (LPVOID)o;
}

OLESTATUS CALLBACK _export ItemRelease(LPOLEOBJECT o)
{
    (void)o;
    obj.client = 0;
    return OLE_OK;
}

OLESTATUS CALLBACK _export ItemOpen(LPOLEOBJECT o, BOOL focus)
{
    (void)o;
    ShowWindow(ghwndApp, IsIconic(ghwndApp) ? SW_RESTORE : SW_SHOWNORMAL);
    BringWindowToTop(ghwndApp);
    if (focus)
        SetActiveWindow(ghwndApp);
    return OLE_OK;
}

OLESTATUS CALLBACK _export ItemDoVerb(LPOLEOBJECT o, UINT verb, BOOL show, BOOL focus)
{
    if (verb == 0) {
        /* Play: hidden unless [SoundRec] ShowWhilePlaying (then hidden
           again at the end if it was) */
        if (!GetProfileInt("SoundRec", "ShowWhilePlaying", 0))
            show = focus = FALSE;
        else if (!IsWindowVisible(ghwndApp))
            gfCloseAtEndOfPlay = TRUE;
        if (show)
            ItemOpen(o, focus);
        PostMessage(ghwndApp, WM_COMMAND, ID_PLAYBTN, 0);
        return OLE_OK;
    }
    if (verb == 1)
        return show ? ItemOpen(o, focus) : OLE_OK;
    return OLE_ERROR_DOVERB;
}

OLESTATUS CALLBACK _export ItemGetData(LPOLEOBJECT o, OLECLIPFORMAT cf, HANDLE FAR *out)
{
    (void)o;
    if (cf != cfNative && cf != CF_WAVE && cf != cfOwnerLink && cf != cfObjectLink &&
        cf != CF_METAFILEPICT && cf != CF_BITMAP)
        return OLE_ERROR_FORMAT;
    *out = RenderFormat(cf);
    if (cf == cfNative && gfEmbedded)
        SetDirty(FALSE);
    return *out ? OLE_OK : OLE_ERROR_MEMORY;
}

OLESTATUS CALLBACK _export ItemSetData(LPOLEOBJECT o, OLECLIPFORMAT cf, HANDLE data)
{
    BOOL ok;
    (void)o;
    if (cf != cfNative)
        return OLE_ERROR_FORMAT;
    ok = WaveFromMemory(data, TRUE);
    GlobalFree(data);
    return ok ? OLE_OK : OLE_ERROR_FORMAT;
}

OLESTATUS CALLBACK _export ItemSetTargetDevice(LPOLEOBJECT o, HGLOBAL td)
{
    (void)o;
    if (td)
        GlobalFree(td);
    return OLE_OK;
}

OLESTATUS CALLBACK _export ItemSetBounds(LPOLEOBJECT o, OLE_CONST RECT FAR *r)
{
    (void)o, (void)r;
    return OLE_OK;
}

OLECLIPFORMAT CALLBACK _export ItemEnumFormats(LPOLEOBJECT o, OLECLIPFORMAT cf)
{
    (void)o;
    if (cf == 0)
        return cfObjectLink;
    if (cf == cfObjectLink)
        return cfOwnerLink;
    if (cf == cfOwnerLink)
        return CF_BITMAP;
    if (cf == CF_BITMAP)
        return CF_METAFILEPICT;
    if (cf == CF_METAFILEPICT)
        return cfNative;
    return 0;
}

OLESTATUS CALLBACK _export ItemSetColorScheme(LPOLEOBJECT o, OLE_CONST LOGPALETTE FAR *p)
{
    (void)o, (void)p;
    return OLE_OK;
}

/* ---- the document ---- */

OLESTATUS CALLBACK _export DocSave(LPOLESERVERDOC d)
{
    (void)d;
    return FileSave(FALSE) ? OLE_OK : OLE_ERROR_GENERIC;
}

OLESTATUS CALLBACK _export DocClose(LPOLESERVERDOC d)
{
    (void)d;
    if (doc.live) {
        doc.live = FALSE;
        OleRevokeServerDoc(doc.lh);
    }
    return OLE_OK;
}

OLESTATUS CALLBACK _export DocSetHostNames(LPOLESERVERDOC d, OLE_LPCSTR client, OLE_LPCSTR cdoc)
{
    char fmt[64], t[200];
    (void)d, (void)client;
    lstrcpyn(host, cdoc, sizeof host);
    LoadString(ghInst, IDS_OBJECTIN, fmt, sizeof fmt);
    wsprintf(t, fmt, (LPSTR)host);
    SetWindowText(ghwndApp, t);
    return OLE_OK;
}

OLESTATUS CALLBACK _export DocSetDocDimensions(LPOLESERVERDOC d, OLE_CONST RECT FAR *r)
{
    (void)d, (void)r;
    return OLE_OK;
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
    doc.live = FALSE;
    return OLE_OK;
}

OLESTATUS CALLBACK _export DocSetColorScheme(LPOLESERVERDOC d, OLE_CONST LOGPALETTE FAR *p)
{
    (void)d, (void)p;
    return OLE_OK;
}

OLESTATUS CALLBACK _export DocExecute(LPOLESERVERDOC d, HGLOBAL g)
{
    (void)d, (void)g;
    return OLE_ERROR_COMMAND;
}

/* ---- the server ---- */

static void embedded_menu(BOOL on)
{
    HMENU m = GetMenu(ghwndApp);
    ModifyMenu(m, IDM_SAVE, MF_BYCOMMAND | MF_STRING, IDM_SAVE, LoadStr(on ? IDS_UPDATE : IDS_SAVE));
    DrawMenuBar(ghwndApp);
}

static OLESTATUS new_doc(LHSERVERDOC lh, LPOLESERVERDOC FAR *out, BOOL embedded)
{
    doc.lh = lh;
    doc.live = TRUE;
    gfEmbedded = embedded;
    embedded_menu(embedded);
    *out = &doc.d;
    return OLE_OK;
}

OLESTATUS CALLBACK _export SrvrOpen(LPOLESERVER s, LHSERVERDOC lh, OLE_LPCSTR name, LPOLESERVERDOC FAR *out)
{
    (void)s;
    if (!FileOpen(name))
        return OLE_ERROR_OPEN;
    return new_doc(lh, out, FALSE);
}

OLESTATUS CALLBACK _export SrvrCreate(LPOLESERVER s, LHSERVERDOC lh, OLE_LPCSTR cls, OLE_LPCSTR name,
                                      LPOLESERVERDOC FAR *out)
{
    (void)s, (void)cls, (void)name;
    FileNew(0, FALSE);
    return new_doc(lh, out, TRUE);
}

OLESTATUS CALLBACK _export SrvrCreateFromTemplate(LPOLESERVER s, LHSERVERDOC lh, OLE_LPCSTR cls,
                                                  OLE_LPCSTR name, OLE_LPCSTR templ, LPOLESERVERDOC FAR *out)
{
    (void)s, (void)cls, (void)name;
    if (!FileOpen(templ))
        return OLE_ERROR_TEMPLATE;
    lstrcpy(gachFileName, gachUntitled);
    return new_doc(lh, out, TRUE);
}

OLESTATUS CALLBACK _export SrvrEdit(LPOLESERVER s, LHSERVERDOC lh, OLE_LPCSTR cls, OLE_LPCSTR name,
                                    LPOLESERVERDOC FAR *out)
{
    (void)s, (void)cls, (void)name;
    FileNew(0, FALSE);
    return new_doc(lh, out, TRUE);
}

OLESTATUS CALLBACK _export SrvrExit(LPOLESERVER s)
{
    (void)s;
    ShowWindow(ghwndApp, SW_HIDE);
    if (srv.on) {
        srv.on = FALSE;
        OleRevokeServer(srv.lh);
    }
    return OLE_OK;
}

OLESTATUS CALLBACK _export SrvrRelease(LPOLESERVER s)
{
    (void)s;
    srv.released = TRUE;
    /* nothing left: the window goes when idle */
    if (ghwndApp && !IsWindowVisible(ghwndApp)) {
        if (srv.on) {
            srv.on = FALSE;
            OleRevokeServer(srv.lh);
        }
        PostMessage(ghwndApp, WM_SR_KILL, 0, 0);
    }
    return OLE_OK;
}

OLESTATUS CALLBACK _export SrvrExecute(LPOLESERVER s, HGLOBAL g)
{
    (void)s, (void)g;
    return OLE_ERROR_COMMAND;
}

static void register_class(void)
{
    static const char *const keys[][2] = {
        { "SoundRec", NULL },
        { "SoundRec\\protocol\\StdFileEditing\\server", "SoundRec.exe" },
        { "SoundRec\\protocol\\StdFileEditing\\verb\\0", (const char *)IDS_VERBPLAY },
        { "SoundRec\\protocol\\StdFileEditing\\verb\\1", (const char *)IDS_VERBEDIT },
        { "SoundRec\\protocol\\StdFileEditing\\PackageObjects", "" },
        { "SoundRec\\protocol\\StdExecute\\server", "SoundRec.exe" },
        { "SoundRec\\shell\\open\\command", "SoundRec.exe %1" },
    };
    char b[64], sound[32];
    LONG n = sizeof b;
    int i;
    LoadString(ghInst, IDS_SOUND, sound, sizeof sound);
    if (RegQueryValue(HKEY_CLASSES_ROOT, "SoundRec", b, &n) == ERROR_SUCCESS && !lstrcmp(b, sound))
        return;
    for (i = 0; i < 7; i++) {
        char v[40];
        LPCSTR s = keys[i][1];
        if (!i)
            s = sound;
        else if ((UINT)(DWORD)(LPCSTR)s < 1000) {
            LoadString(ghInst, (UINT)(DWORD)(LPCSTR)s, v, sizeof v);
            s = v;
        }
        RegSetValue(HKEY_CLASSES_ROOT, keys[i][0], REG_SZ, s, lstrlen(s));
    }
}

static void fill(FARPROC FAR *v, FARPROC const *f, int n)
{
    int i;
    for (i = 0; i < n; i++)
        v[i] = MakeProcInstance(f[i], ghInst);
}

/** @brief The class registered and the server started. @return FALSE
 *  when OLESVR would not have it */
BOOL ServerInit(void)
{
    static FARPROC const sf[] = { (FARPROC)SrvrOpen, (FARPROC)SrvrCreate, (FARPROC)SrvrCreateFromTemplate,
                                  (FARPROC)SrvrEdit, (FARPROC)SrvrExit, (FARPROC)SrvrRelease,
                                  (FARPROC)SrvrExecute };
    static FARPROC const df[] = { (FARPROC)DocSave, (FARPROC)DocClose, (FARPROC)DocSetHostNames,
                                  (FARPROC)DocSetDocDimensions, (FARPROC)DocGetObject, (FARPROC)DocRelease,
                                  (FARPROC)DocSetColorScheme, (FARPROC)DocExecute };
    static FARPROC const of[] = { (FARPROC)ItemQueryProtocol, (FARPROC)ItemRelease, (FARPROC)ItemOpen,
                                  (FARPROC)ItemDoVerb, (FARPROC)ItemGetData, (FARPROC)ItemSetData,
                                  (FARPROC)ItemSetTargetDevice, (FARPROC)ItemSetBounds,
                                  (FARPROC)ItemEnumFormats, (FARPROC)ItemSetColorScheme };
    cfNative = RegisterClipboardFormat("Native");
    cfOwnerLink = RegisterClipboardFormat("OwnerLink");
    cfObjectLink = RegisterClipboardFormat("ObjectLink");
    register_class();
    fill((FARPROC FAR *)&svtbl, sf, 7);
    fill((FARPROC FAR *)&dvtbl, df, 8);
    fill((FARPROC FAR *)&ovtbl, of, 10);
    srv.s.lpvtbl = &svtbl;
    doc.d.lpvtbl = &dvtbl;
    obj.o.lpvtbl = &ovtbl;
    if (OleRegisterServer("SoundRec", &srv.s, &srv.lh, ghInst, OLE_SERVER_SINGLE) != OLE_OK) {
        gfEmbedded = FALSE;
        return FALSE;
    }
    srv.on = TRUE;
    return TRUE;
}

/** @brief The document registered with OLESVR (a file of its own). */
void ServerRegisterDoc(void)
{
    if (!srv.on || doc.live)
        return;
    if (OleRegisterServerDoc(srv.lh, gachFileName, &doc.d, &doc.lh) == OLE_OK)
        doc.live = TRUE;
    embedded_menu(FALSE);
}

void ServerRevokeDoc(void)
{
    if (doc.live) {
        doc.live = FALSE;
        OleRevokeServerDoc(doc.lh);
    }
}

/** @brief File > Update while embedded: the client told of the sound. */
void ServerSaved(void)
{
    if (doc.live)
        OleSavedServerDoc(doc.lh);
}

void ServerRenamed(void)
{
    if (doc.live && !gfEmbedded)
        OleRenameServerDoc(doc.lh, gachFileName);
}

/** @brief The end: the document and the server revoked. */
void ServerEnd(void)
{
    MSG m;
    ServerRevokeDoc();
    if (srv.on) {
        srv.on = FALSE;
        if (OleRevokeServer(srv.lh) == OLE_WAIT_FOR_RELEASE)
            while (!srv.released && GetMessage(&m, 0, 0, 0)) {
                TranslateMessage(&m);
                DispatchMessage(&m);
            }
    }
}
