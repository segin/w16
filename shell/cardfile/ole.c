/*
 * ole.c - w16 Cardfile: pictures as OLE 1.0 objects (OLECLI.DLL).
 *
 * Cardfile 3.1 keeps every picture as an OLE object: a pasted bitmap
 * becomes a static object of class "BITMAP" (CF6), a bitmap from a 3.0
 * file one too (CF8), objects from other programs are embedded or linked.
 * In the file an object is what OleSaveToStream writes, preceded by its
 * number and followed by the character size, the rectangle and the type
 * (crd.c). Its length is not stored; ole_skip finds it by parsing the
 * stream as KB Q99340 describes the OLE 1.0 stream (facts only).
 *
 * OLECLI calls made (for checking against w16's own OLECLI, ARCHITECTURE.md
 * 16): OleRegisterClientDoc, OleRenameClientDoc, OleSavedClientDoc,
 * OleRevokeClientDoc, OleLoadFromStream, OleSaveToStream, OleDraw,
 * OleQueryBounds, OleQueryType, OleCreateFromClip, OleCreateLinkFromClip,
 * OleQueryCreateFromClip, OleQueryLinkFromClip, OleCreate, OleClone,
 * OleCopyToClipboard, OleActivate, OleUpdate, OleClose, OleDelete,
 * OleRelease, OleQueryReleaseStatus, OleGetLinkUpdateOptions,
 * OleSetLinkUpdateOptions, OleQueryOpen, OleSetHostNames, OleRename.
 */
#include "cardfile.h"


static LHCLIENTDOC doc;
static char s_stdfile[] = "StdFileEditing";
static char s_static[] = "Static";

static void bounds_to_size(PICTURE *p, RECT *r);

/* ---- the client: one for all objects ---- */

static OLECLIENTVTBL client_vtbl;
static OLECLIENT client;

int CALLBACK __export ClientCallBack(LPOLECLIENT c, OLE_NOTIFICATION n, LPOLEOBJECT o)
{
    (void)c;
    switch (n) {
    case OLE_CHANGED:
    case OLE_SAVED:
    case OLE_CLOSED:
        if (g_pic.kind == PIC_OBJECT && g_pic.obj == o) {
            RECT r;
            if (n != OLE_CLOSED && OleQueryBounds(o, &r) == OLE_OK)
                bounds_to_size(&g_pic, &r);
            g_carddirty = TRUE;
            InvalidateRect(g_edit, NULL, TRUE);
        }
        return TRUE;
    case OLE_QUERY_PAINT:
    case OLE_QUERY_RETRY:
        return TRUE;
    default:
        return TRUE;
    }
}

/* wait for an asynchronous operation of o to end */
static OLESTATUS wait_for(LPOLEOBJECT o, OLESTATUS st)
{
    MSG m;
    if (st != OLE_WAIT_FOR_RELEASE)
        return st;
    while (OleQueryReleaseStatus(o) == OLE_BUSY) {
        if (!GetMessage(&m, NULL, 0, 0)) {
            /* WM_QUIT is the main loop's: put it back (an outside
               audit, H10) */
            PostQuitMessage(m.wParam);
            break;
        }
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    return OleQueryReleaseError(o);
}

/* ---- streams: a file, or memory ---- */

typedef struct {
    OLESTREAM s;
    HFILE f;
} STREAM;

static OLESTREAMVTBL stream_vtbl;

/* OLECLI passes blocks larger than 64K (an embedded Paintbrush picture's
   native data is 141K): they are huge, and are read and written a piece
   at a time, moving to the next segment by __AHINCR (KERNEL.114) */
static WORD ahincr(void)
{
    static WORD inc;
    if (!inc)
        inc = LOWORD((DWORD)GetProcAddress(GetModuleHandle("KERNEL"), "__AHINCR"));
    return inc;
}

static char __far *huge_add(char __far *p, WORD n)
{
    DWORD off = (DWORD)OFFSETOF(p) + n;
    WORD sel = SELECTOROF(p) + (WORD)(off >> 16) * ahincr();
    return (char __far *)MAKELP(sel, (WORD)off);
}

/* the most to do at once from p: to the segment's end, at most 32K */
static WORD piece(char __far *p, DWORD left)
{
    DWORD room = 0x10000UL - OFFSETOF(p);
    if (room > 0x8000UL)
        room = 0x8000UL;
    return (WORD)(left < room ? left : room);
}

DWORD CALLBACK __export StreamGet(LPOLESTREAM s, void FAR *buf, DWORD n)
{
    STREAM FAR *st = (STREAM FAR *)s;
    char __far *p = buf;
    DWORD left = n;
    while (left) {
        WORD k = piece(p, left);
        if (_lread(st->f, p, k) != k)
            return 0;
        p = huge_add(p, k);
        left -= k;
    }
    return n;
}

DWORD CALLBACK __export StreamPut(LPOLESTREAM s, OLE_CONST void FAR *buf, DWORD n)
{
    STREAM FAR *st = (STREAM FAR *)s;
    char __far *p = (char __far *)buf;
    DWORD left = n;
    while (left) {
        WORD k = piece(p, left);
        if (_lwrite(st->f, p, k) != k)
            return 0;
        p = huge_add(p, k);
        left -= k;
    }
    return n;
}

/* ---- set-up ---- */

BOOL ole_init(void)
{
    client_vtbl.CallBack = (int (CALLBACK *)(LPOLECLIENT, OLE_NOTIFICATION, LPOLEOBJECT))
        MakeProcInstance((FARPROC)ClientCallBack, g_hinst);
    client.lpvtbl = &client_vtbl;
    stream_vtbl.Get = (DWORD (CALLBACK *)(LPOLESTREAM, void FAR *, DWORD))
        MakeProcInstance((FARPROC)StreamGet, g_hinst);
    stream_vtbl.Put = (DWORD (CALLBACK *)(LPOLESTREAM, OLE_CONST void FAR *, DWORD))
        MakeProcInstance((FARPROC)StreamPut, g_hinst);
    {
        char app[40];
        LoadString(g_hinst, IDS_APPNAME, app, sizeof app);
        OleRegisterClientDoc(app, load_str(IDS_UNTITLED), 0, &doc);
    }
    return TRUE;
}

void ole_done(void)
{
    if (doc)
        OleRevokeClientDoc(doc);
    doc = 0;
}

void ole_rename(LPCSTR path)
{
    if (doc)
        OleRenameClientDoc(doc, path);
}

/* Before a save: the front card's embedded object open in its server.
   3.1 asks "Update Embedded object?" (string 777; Yes, No, Cancel, no
   icon) after the file's name is chosen and before it writes (an
   outside audit, M2; w16 wrote at once and the open object made the save
   fail). FALSE: Cancel, no save. */
BOOL ole_update_open(void)
{
    int r;
    if (g_pic.kind != PIC_OBJECT || !g_pic.obj || g_pic.otype != 0 ||
        OleQueryOpen(g_pic.obj) != OLE_OK)
        return TRUE;
    r = msg_box(IDS_UPDATEEMB, NULL, MB_YESNOCANCEL);
    if (r == IDCANCEL)
        return FALSE;
    if (r == IDYES) {
        wait_for(g_pic.obj, OleUpdate(g_pic.obj));
        g_carddirty = TRUE;
    }
    return TRUE;
}

void ole_saved(void)
{
    if (doc)
        OleSavedClientDoc(doc);
}

/* a name no object of ours has ("Object #-1"), for a moment */
#define TEMP_ID     0xFFFFFFFFul

/* the name an object gets: "Object #n" (string 776) */
static LPSTR obj_name(DWORD id)
{
    static char name[24];
    wsprintf(name, load_str(IDS_OBJECTN), (int)id);
    return name;
}

static void obj_type(PICTURE *p)
{
    LONG t = 0;
    OleQueryType(p->obj, &t);
    p->otype = t == OT_LINK ? 1 : t == OT_EMBEDDED ? 0 : 2;
}

/* size of the object in pixels (OleQueryBounds gives HIMETRIC) */
/* size of the object in pixels (OleQueryBounds gives HIMETRIC), made to
   fit the card body: an embedded Paintbrush picture of 16931 x 11693
   HIMETRIC (640 x 442 pixels) got the rectangle 0,0,237,164 (CF14): at
   most 40 characters wide and 11 lines less a pixel high, the shape
   kept. UNVERIFIED: the rule for wide pictures and the rounding. */
static void bounds_to_size(PICTURE *p, RECT *r)
{
    HDC dc = GetDC(NULL);
    int w = r->right - r->left, h = r->bottom - r->top, mw = 40 * g_cx, mh = 11 * g_cy - 1;
    if (w < 0)
        w = -w;
    if (h < 0)
        h = -h;
    w = MulDiv(w, GetDeviceCaps(dc, LOGPIXELSX), 2540);
    h = MulDiv(h, GetDeviceCaps(dc, LOGPIXELSY), 2540);
    ReleaseDC(NULL, dc);
    if (h > mh && MulDiv(w, mh, h) <= mw) {
        w = MulDiv(w, mh, h);
        h = mh;
    } else if (w > mw) {
        h = MulDiv(h, mw, w);
        w = mw;
    }
    p->cx = w;
    p->cy = h;
}

static void obj_size(PICTURE *p)
{
    RECT r;
    if (OleQueryBounds(p->obj, &r) == OLE_OK)
        bounds_to_size(p, &r);
}

/* the names the server shows: "Paintbrush - Paintbrush Picture in
   (Untitled)" (object scenario): Cardfile and the file's name */
static void host_names(LPOLEOBJECT o)
{
    char app[40];
    LoadString(g_hinst, IDS_APPNAME, app, sizeof app);
    wait_for(o, OleSetHostNames(o, app, g_path[0] ? base_name(g_path) : load_str(IDS_UNTITLED)));
}

/* ---- loading and saving ---- */

BOOL ole_load(HFILE f, PICTURE *p, DWORD FAR *pos)
{
    STREAM st;
    OLESTATUS r;
    DWORD end;
    st.s.lpstbl = &stream_vtbl;
    st.f = f;
    _llseek(f, *pos, 0);
    r = OleLoadFromStream(&st.s, s_stdfile, &client, doc, obj_name(p->id), &p->obj);
    if (r != OLE_OK && r != OLE_WAIT_FOR_RELEASE) {
        _llseek(f, *pos, 0);
        r = OleLoadFromStream(&st.s, s_static, &client, doc, obj_name(p->id), &p->obj);
    }
    /* where the stream ended, before messages are dispatched: something
       done meanwhile may move the file's position (an outside audit,
       H10) */
    end = _llseek(f, 0, 1);
    if (r == OLE_WAIT_FOR_RELEASE)
        r = wait_for(p->obj, r);
    if (r != OLE_OK || !p->obj) {
        p->obj = NULL;
        return FALSE;
    }
    *pos = end;
    p->kind = PIC_OBJECT;
    return TRUE;
}

BOOL ole_save(HFILE f, PICTURE *p)
{
    STREAM st;
    st.s.lpstbl = &stream_vtbl;
    st.f = f;
    return OleSaveToStream(p->obj, &st.s) == OLE_OK;
}

/* ---- parsing a stored object (Q99340) ---- */

static BOOL rd_long(HFILE f, DWORD *v)
{
    return f_read(f, v, 4);
}

static BOOL skip(HFILE f, DWORD n)
{
    return _llseek(f, n, 1) != -1;
}

/* a length-prefixed string; its first bytes go to name if given */
static BOOL rd_string(HFILE f, char *name, int size)
{
    DWORD n;
    if (!rd_long(f, &n))
        return FALSE;
    if (name) {
        WORD k = n < (DWORD)size - 1 ? (WORD)n : size - 1;
        if (!f_read(f, name, k))
            return FALSE;
        name[k] = 0;
        return skip(f, n - k);
    }
    return skip(f, n);
}

static BOOL skip_sized(HFILE f)
{
    DWORD n;
    return rd_long(f, &n) && skip(f, n);
}

static BOOL is_picture_class(const char *c)
{
    return !lstrcmp(c, "METAFILEPICT") || !lstrcmp(c, "BITMAP") || !lstrcmp(c, "DIB");
}

static BOOL skip_presentation(HFILE f)
{
    DWORD ver, id, cf;
    char cls[16];
    if (!rd_long(f, &ver) || !rd_long(f, &id))
        return FALSE;
    if (id == 0)
        return TRUE;                    /* no presentation */
    if (!rd_string(f, cls, sizeof cls))
        return FALSE;
    if (is_picture_class(cls))
        return skip(f, 8) && skip_sized(f);
    if (!rd_long(f, &cf))
        return FALSE;
    if (cf == 0 && !rd_string(f, NULL, 0))
        return FALSE;
    return skip_sized(f);
}

/* the end of the object stored at pos, or 0 */
DWORD ole_skip(HFILE f, DWORD pos)
{
    DWORD ver, fmt;
    if (_llseek(f, pos, 0) != (LONG)pos || !rd_long(f, &ver) || !rd_long(f, &fmt) ||
        !rd_string(f, NULL, 0))
        return 0;
    switch (fmt) {
    case 3:                             /* static */
        if (!skip(f, 8) || !skip_sized(f))
            return 0;
        break;
    case 2:                             /* embedded */
        if (!rd_string(f, NULL, 0) || !rd_string(f, NULL, 0) || !skip_sized(f) ||
            !skip_presentation(f))
            return 0;
        break;
    case 1:                             /* linked */
        if (!rd_string(f, NULL, 0) || !rd_string(f, NULL, 0) || !rd_string(f, NULL, 0) ||
            !skip(f, 8) || !skip_presentation(f))
            return 0;
        break;
    default:
        return 0;
    }
    return _llseek(f, 0, 1);
}

/* ---- drawing, copying, deleting ---- */

void ole_draw(PICTURE *p, HDC dc, RECT *r)
{
    if (p->obj)
        OleDraw(p->obj, dc, r, NULL, NULL);
}

/* The picture no longer holds the object before the release is waited
   for: messages dispatched meanwhile (a paint, a command) must not draw
   or release it again (an outside audit, H10). */
void ole_free(PICTURE *p)
{
    LPOLEOBJECT o = p->obj;
    p->obj = NULL;                      /* ole_draw draws nothing now */
    if (o)
        wait_for(o, OleRelease(o));
}

BOOL ole_clone(PICTURE *from, PICTURE *to)
{
    *to = *from;
    to->id = g_lastobj++;
    if (wait_for(from->obj, OleClone(from->obj, &client, doc, obj_name(to->id), &to->obj)) != OLE_OK) {
        to->kind = PIC_NONE;
        to->obj = NULL;
        return FALSE;
    }
    return TRUE;
}

BOOL ole_copy(PICTURE *p)
{
    BOOL ok;
    if (!OpenClipboard(g_frame))
        return FALSE;
    EmptyClipboard();
    ok = OleCopyToClipboard(p->obj) == OLE_OK;
    CloseClipboard();
    return ok;
}

void ole_activate(PICTURE *p, int verb)
{
    RECT r;
    OLESTATUS st;
    if (p->otype == 2) {
        msg_box(IDS_NOTOLE, NULL, MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    GetClientRect(g_edit, &r);
    st = wait_for(p->obj, OleActivate(p->obj, verb, TRUE, TRUE, g_frame, NULL));
    (void)r;
    if (st != OLE_OK)
        msg_box(IDS_NOSERVER, NULL, MB_OK | MB_ICONEXCLAMATION);
}

/* ---- pasting and inserting ---- */

BOOL ole_can_paste(void)
{
    return OleQueryCreateFromClip(s_stdfile, olerender_draw, 0) == OLE_OK ||
           OleQueryCreateFromClip(s_static, olerender_draw, 0) == OLE_OK;
}

BOOL ole_can_link(void)
{
    return OleQueryLinkFromClip(s_stdfile, olerender_draw, 0) == OLE_OK;
}

/* the new picture replaces the card's (at the top left) */
static BOOL new_object(LPOLEOBJECT o, DWORD id)
{
    if (!o)
        return FALSE;
    pic_free(&g_pic);
    g_pic.kind = PIC_OBJECT;
    g_pic.obj = o;
    g_pic.id = id;
    g_pic.x = g_pic.y = 0;
    obj_type(&g_pic);
    obj_size(&g_pic);
    return TRUE;
}

/* how to paste: as the clipboard offers (an object if it can be one,
   else a picture), as a link, or as a picture (a static object) */
#define PASTE_AUTO      0
#define PASTE_LINK      1
#define PASTE_STATIC    2

static BOOL paste_as(int how);

BOOL ole_paste(BOOL link)
{
    return paste_as(link ? PASTE_LINK : PASTE_AUTO);
}

static BOOL paste_as(int how)
{
    LPOLEOBJECT o = NULL;
    OLESTATUS st = OLE_ERROR_GENERIC;
    DWORD id = g_lastobj;
    if (!OpenClipboard(g_frame)) {
        msg_box(IDS_NOCLIP, NULL, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    if (how == PASTE_LINK)
        st = OleCreateLinkFromClip(s_stdfile, &client, doc, obj_name(id), &o, olerender_draw, 0);
    else {
        if (how == PASTE_AUTO)
            st = OleCreateFromClip(s_stdfile, &client, doc, obj_name(id), &o, olerender_draw, 0);
        if (st != OLE_OK && st != OLE_WAIT_FOR_RELEASE)
            st = OleCreateFromClip(s_static, &client, doc, obj_name(id), &o, olerender_draw, 0);
    }
    CloseClipboard();
    if (st == OLE_WAIT_FOR_RELEASE)
        st = wait_for(o, st);
    if (st != OLE_OK) {
        msg_box(IDS_NOPICCLIP, NULL, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    g_lastobj++;
    return new_object(o, id);
}

/* Insert Object: the classes registered for StdFileEditing */
static char sel_class[64];

BOOL CALLBACK __export InsertDlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        {
            char key[64], sub[100], name[80];
            DWORD i;
            for (i = 0; RegEnumKey(HKEY_CLASSES_ROOT, i, key, sizeof key) == ERROR_SUCCESS; i++) {
                LONG n = sizeof name;
                HKEY h;
                if (key[0] == '.')
                    continue;
                s_cpy(sub, key, sizeof sub);
                s_cat(sub, "\\protocol\\StdFileEditing\\server", sizeof sub);
                if (RegOpenKey(HKEY_CLASSES_ROOT, sub, &h) != ERROR_SUCCESS)
                    continue;
                RegCloseKey(h);
                if (RegQueryValue(HKEY_CLASSES_ROOT, key, name, &n) == ERROR_SUCCESS && name[0])
                    SendDlgItemMessage(d, IDC_TYPELIST, LB_ADDSTRING, 0, (LPARAM)(LPSTR)name);
            }
            SendDlgItemMessage(d, IDC_TYPELIST, LB_SETCURSEL, 0, 0);
        }
        /* the focus on the list (object scenario) */
        SetFocus(GetDlgItem(d, IDC_TYPELIST));
        return FALSE;
    case WM_COMMAND:
        if (wp == IDOK || (wp == IDC_TYPELIST && HIWORD(lp) == LBN_DBLCLK)) {
            char name[80], key[64];
            DWORD i;
            int sel = (int)SendDlgItemMessage(d, IDC_TYPELIST, LB_GETCURSEL, 0, 0);
            if (sel < 0)
                return TRUE;
            SendDlgItemMessage(d, IDC_TYPELIST, LB_GETTEXT, sel, (LPARAM)(LPSTR)name);
            /* find the class with this readable name */
            sel_class[0] = 0;
            for (i = 0; RegEnumKey(HKEY_CLASSES_ROOT, i, key, sizeof key) == ERROR_SUCCESS; i++) {
                char v[80];
                LONG n = sizeof v;
                if (key[0] != '.' && RegQueryValue(HKEY_CLASSES_ROOT, key, v, &n) == ERROR_SUCCESS &&
                    !lstrcmp(v, name)) {
                    s_cpy(sel_class, key, sizeof sel_class);
                    break;
                }
            }
            EndDialog(d, sel_class[0] != 0);
            return TRUE;
        }
        if (wp == IDCANCEL) {
            EndDialog(d, FALSE);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

void ole_insert(void)
{
    FARPROC p = MakeProcInstance((FARPROC)InsertDlgProc, g_hinst);
    int r = DialogBox(g_hinst, MAKEINTRESOURCE(IDD_INSERTOBJECT), g_frame, (DLGPROC)p);
    LPOLEOBJECT o = NULL;
    OLESTATUS st;
    DWORD id = g_lastobj;
    FreeProcInstance(p);
    if (r != TRUE)
        return;
    st = OleCreate(s_stdfile, &client, sel_class, doc, obj_name(id), &o, olerender_draw, 0);
    if (st == OLE_WAIT_FOR_RELEASE)
        st = wait_for(o, st);
    if (st != OLE_OK) {
        msg_box(IDS_NOSERVER2, NULL, MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    g_lastobj++;
    new_object(o, id);
    g_carddirty = TRUE;
    InvalidateRect(g_edit, NULL, TRUE);
    /* the server opens on the new object by itself once it has the host
       names (OleActivate would show it maximized: object scenario) */
    host_names(o);
}

/* a file dropped on the card, in Text or Picture mode: an Object
   Packager object made from the file (an embedded "Package" holding the
   file and its program's icon), in place of the card's picture, at the
   top left; the first file only (dropfile, dropframe: 3.1's .CRD holds
   such an object). When Packager can't make it (an empty file: Packager
   says so first), "Not enough memory to retrieve the object." */
void ole_drop(HDROP h)
{
    char path[144];
    LPOLEOBJECT o = NULL;
    OLESTATUS st;
    DWORD id = g_lastobj;
    DragQueryFile(h, 0, path, sizeof path);
    DragFinish(h);
    st = OleCreateFromFile(s_stdfile, &client, "Package", path, doc, obj_name(id), &o,
                           olerender_draw, 0);
    if (st == OLE_WAIT_FOR_RELEASE)
        st = wait_for(o, st);
    if (st != OLE_OK) {
        if (o)
            wait_for(o, OleDelete(o));
        msg_box(IDS_NOMEMGETOBJ, NULL, MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    g_lastobj++;
    new_object(o, id);
    g_carddirty = TRUE;
    InvalidateRect(g_edit, NULL, TRUE);
}

/* ---- Links ---- */

#define LINKS_ACTIVATE  2               /* DialogBox's results */
#define LINKS_EDIT      3

BOOL CALLBACK __export LinksDlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        {
            OLEOPT_UPDATE u = oleupdate_always;
            OleGetLinkUpdateOptions(g_pic.obj, &u);
            CheckRadioButton(d, IDC_LINKAUTO, IDC_LINKMANUAL,
                             u == oleupdate_always ? IDC_LINKAUTO : IDC_LINKMANUAL);
        }
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_LINKAUTO:
        case IDC_LINKMANUAL:
            CheckRadioButton(d, IDC_LINKAUTO, IDC_LINKMANUAL, wp);
            wait_for(g_pic.obj, OleSetLinkUpdateOptions(g_pic.obj, wp == IDC_LINKAUTO
                                                                    ? oleupdate_always
                                                                    : oleupdate_oncall));
            g_carddirty = TRUE;
            return TRUE;
        case IDC_UPDATENOW:
            wait_for(g_pic.obj, OleUpdate(g_pic.obj));
            g_carddirty = TRUE;
            InvalidateRect(g_edit, NULL, TRUE);
            return TRUE;
        case IDC_ACTIVATE:
        case IDC_EDITLINK:
            /* activated once the dialog is gone (ole_links): 3.1's
               "Link unavailable." comes with the Link dialog closed
               (Cardfile audit, M8) */
            EndDialog(d, wp == IDC_EDITLINK ? LINKS_EDIT : LINKS_ACTIVATE);
            return TRUE;
        case IDC_CANCELLINK:
            {
                /* the static copy is made under a name of its own (an
                   object's name is unique in its document, SDK
                   OleObjectConvert; an outside audit, H9), and takes the
                   link's once the link is gone */
                LPOLEOBJECT o = NULL;
                if (wait_for(g_pic.obj, OleObjectConvert(g_pic.obj, s_static, &client, doc,
                                                         obj_name(TEMP_ID), &o)) == OLE_OK && o) {
                    ole_free(&g_pic);
                    OleRename(o, obj_name(g_pic.id));
                    g_pic.obj = o;
                    g_pic.otype = 2;
                    g_carddirty = TRUE;
                }
                EndDialog(d, TRUE);
            }
            return TRUE;
        case IDOK:
        case IDCANCEL:
            EndDialog(d, wp == IDOK);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

void ole_links(void)
{
    FARPROC p;
    int r;
    if (g_pic.kind != PIC_OBJECT || g_pic.otype != 1)
        return;
    p = MakeProcInstance((FARPROC)LinksDlgProc, g_hinst);
    r = DialogBox(g_hinst, MAKEINTRESOURCE(IDD_LINKS), g_frame, (DLGPROC)p);
    FreeProcInstance(p);
    if (r == LINKS_ACTIVATE || r == LINKS_EDIT)
        ole_activate(&g_pic, r == LINKS_EDIT ? 1 : 0);
}

/* ---- Paste Special ---- */

static BOOL reg_text(LPCSTR key, char *out, int size);

/* a type for the list, with what pasting it makes */
static void ps_add(HWND d, LPCSTR name, int how)
{
    int i = (int)SendDlgItemMessage(d, IDC_TYPELIST, LB_ADDSTRING, 0, (LPARAM)name);
    if (i >= 0)
        SendDlgItemMessage(d, IDC_TYPELIST, LB_SETITEMDATA, i, how);
}

/* Observed on 3.1 (Cardfile audit, M7): with an embedded Paintbrush
   picture copied, the list is "Paintbrush Picture Object" (the class's
   name and string 783), "Picture"; Source: the class's name, then the
   owner's document and item. "Picture" pasted makes a static object of
   the metafile (class METAFILEPICT); w16 pasted the object whatever was
   chosen. UNVERIFIED: "Bitmap" when a metafile is offered too (OLECLI's
   static object takes the metafile first), and how document and item
   are joined (here: one after the other). */
BOOL CALLBACK __export PasteSpecialDlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        {
            char name[80], obj[120];
            name[0] = 0;
            if (OpenClipboard(d)) {
                HGLOBAL h = GetClipboardData(RegisterClipboardFormat("OwnerLink"));
                LPSTR p = h ? GlobalLock(h) : NULL;
                if (p) {
                    DWORD size = GlobalSize(h);
                    WORD n = size < 0xFFFFul ? (WORD)size : 0xFFFF, a, b;
                    a = s_nlen(p, n);           /* class \0 document \0 item \0 */
                    b = a < n ? a + 1 + s_nlen(p + a + 1, n - a - 1) : a;
                    if (!reg_text(p, name, sizeof name))
                        s_cpy(name, p, sizeof name);
                    SetDlgItemText(d, IDC_PSSOURCE, name);
                    if (b < n) {
                        s_cpy(obj, p + a + 1, sizeof obj);
                        s_cat(obj, p + b + 1, sizeof obj);
                        SetDlgItemText(d, IDC_PSITEM, obj);
                    }
                    GlobalUnlock(h);
                }
                CloseClipboard();
            }
            if (ole_can_paste()) {
                s_cpy(obj, name, sizeof obj);
                if (obj[0])
                    s_cat(obj, " ", sizeof obj);
                s_cat(obj, load_str(IDS_OBJECT), sizeof obj);
                ps_add(d, obj, PASTE_AUTO);
            }
        }
        if (IsClipboardFormatAvailable(CF_BITMAP))
            ps_add(d, load_str(IDS_BITMAP), PASTE_STATIC);
        if (IsClipboardFormatAvailable(CF_METAFILEPICT))
            ps_add(d, load_str(IDS_PICTURE), PASTE_STATIC);
        SendDlgItemMessage(d, IDC_TYPELIST, LB_SETCURSEL, 0, 0);
        EnableWindow(GetDlgItem(d, IDC_PSLINK), ole_can_link());
        return TRUE;
    case WM_COMMAND:
        if (wp == IDC_PSLINK) {
            EndDialog(d, 1 + PASTE_LINK);
            return TRUE;
        }
        if (wp == IDC_PSPASTE || wp == IDOK) {
            int i = (int)SendDlgItemMessage(d, IDC_TYPELIST, LB_GETCURSEL, 0, 0);
            int how = i >= 0 ? (int)SendDlgItemMessage(d, IDC_TYPELIST, LB_GETITEMDATA, i, 0)
                             : PASTE_AUTO;
            EndDialog(d, 1 + how);
            return TRUE;
        }
        if (wp == IDCANCEL) {
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

void ole_paste_special(void)
{
    FARPROC p = MakeProcInstance((FARPROC)PasteSpecialDlgProc, g_hinst);
    int r = DialogBox(g_hinst, MAKEINTRESOURCE(IDD_PASTESPECIAL), g_frame, (DLGPROC)p);
    FreeProcInstance(p);
    if (r > 0 && paste_as(r - 1)) {
        g_carddirty = TRUE;
        InvalidateRect(g_edit, NULL, TRUE);
    }
}

/* ---- the Edit menu's object items ---- */

/* the object's class (from its OwnerLink or ObjectLink data) */
static BOOL obj_class(PICTURE *p, char *cls, int size)
{
    static UINT owner, objlink;
    HANDLE h = NULL;
    LPSTR d;
    OLESTATUS st;
    if (!owner) {
        owner = RegisterClipboardFormat("OwnerLink");
        objlink = RegisterClipboardFormat("ObjectLink");
    }
    st = OleGetData(p->obj, p->otype == 1 ? objlink : owner, &h);
    /* OLE_WARN_DELETE_DATA: the data is ours to free (SDK OleGetData;
       an outside audit, M11) */
    if ((st != OLE_OK && st != OLE_WARN_DELETE_DATA) || !h)
        return FALSE;
    d = GlobalLock(h);
    s_cpy(cls, d, size);
    GlobalUnlock(h);
    if (st == OLE_WARN_DELETE_DATA)
        GlobalFree(h);
    return cls[0] != 0;
}

/* a registry value without its '&', read straight into out (an outside
   audit, C4: it was read into an 80-byte buffer allowed out's size, 200
   for a verb's menu text) */
static BOOL reg_text(LPCSTR key, char *out, int size)
{
    LONG n = size;
    int i, j = 0;
    if (RegQueryValue(HKEY_CLASSES_ROOT, key, out, &n) != ERROR_SUCCESS || !out[0])
        return FALSE;
    out[size - 1] = 0;
    for (i = 0; out[i]; i++)
        if (out[i] != '&')
            out[j++] = out[i];
    out[j] = 0;
    return TRUE;
}

static HMENU verbs_popup;

/* Edit > Object (position 14): "&Object", grayed, without an object that
   has verbs; else, observed with an embedded Paintbrush picture (CF14),
   "Edit Paintbrush Picture &Object": the verb (registry, '&' dropped),
   the class's readable name, "&Object" (string 779; the shapes "v c o"
   and "c o", strings 784 and 785). With more than one verb: "<class>
   &Object" and a popup of the verbs (UNVERIFIED: no such object was
   observed). */
static void object_item(HMENU edit, BOOL obj)
{
    char cls[64], name[80], key[120], verb[200], text[200];
    int nverbs = 0, i;
    HMENU pop = NULL;
    if (verbs_popup) {
        /* the verbs' popup goes with its item: DeleteMenu destroys it.
           ModifyMenu over a popup item destroys the popup too on 3.1's
           USER (SDK, ModifyMenu), and DestroyMenu after it destroyed it
           twice (an outside audit, H8) */
        DeleteMenu(edit, EDIT_OBJECT_POS, MF_BYPOSITION);
        InsertMenu(edit, EDIT_OBJECT_POS, MF_BYPOSITION | MF_STRING, IDM_OBJECT,
                   load_str(IDS_OBJECTMENU));
        verbs_popup = NULL;
    }
    if (!obj || g_pic.otype == 2 || !obj_class(&g_pic, cls, sizeof cls) ||
        !reg_text(cls, name, sizeof name)) {
        ModifyMenu(edit, EDIT_OBJECT_POS, MF_BYPOSITION | MF_STRING | MF_GRAYED, IDM_OBJECT,
                   load_str(IDS_OBJECTMENU));
        return;
    }
    for (i = 0; i < 16; i++) {
        wsprintf(key, "%s\\protocol\\StdFileEditing\\verb\\%d", (LPSTR)cls, i);
        if (!reg_text(key, verb, sizeof verb))
            break;
        nverbs++;
        if (nverbs == 2) {
            pop = CreatePopupMenu();
            wsprintf(key, "%s\\protocol\\StdFileEditing\\verb\\0", (LPSTR)cls);
            reg_text(key, text, sizeof text);
            AppendMenu(pop, MF_STRING, IDM_VERB0, text);
        }
        if (pop)
            AppendMenu(pop, MF_STRING, IDM_VERB0 + i, verb);
    }
    if (pop) {
        s_cpy(text, name, sizeof text);
        s_cat(text, " ", sizeof text);
        s_cat(text, load_str(IDS_OBJECTMENU), sizeof text);
        verbs_popup = pop;
        ModifyMenu(edit, EDIT_OBJECT_POS, MF_BYPOSITION | MF_POPUP, (UINT)pop, text);
        return;
    }
    if (nverbs == 1) {
        wsprintf(key, "%s\\protocol\\StdFileEditing\\verb\\0", (LPSTR)cls);
        reg_text(key, text, sizeof text);
    } else {
        s_cpy(text, load_str(IDS_EDITVERB), sizeof text);
    }
    s_cat(text, " ", sizeof text);
    s_cat(text, name, sizeof text);
    s_cat(text, " ", sizeof text);
    s_cat(text, load_str(IDS_OBJECTMENU), sizeof text);
    ModifyMenu(edit, EDIT_OBJECT_POS, MF_BYPOSITION | MF_STRING, IDM_VERB0, text);
}

void ole_menu(HMENU edit)
{
    BOOL obj = !g_listview && g_pic.kind == PIC_OBJECT;
    /* the object's verb in Picture mode only: 3.1 grays "&Object" in Text
       mode, the object on the card or not (Cardfile audit, with C4) */
    BOOL verbs = obj && g_picmode;
    EnableMenuItem(edit, IDM_PASTELINK, MF_BYCOMMAND |
                   (!g_listview && g_picmode && ole_can_link() ? MF_ENABLED : MF_GRAYED));
    /* grayed with an empty clipboard (dialogs scenario); UNVERIFIED: in
       Text mode with a picture on the clipboard */
    EnableMenuItem(edit, IDM_PASTESPECIAL, MF_BYCOMMAND |
                   (!g_listview && (ole_can_paste() || IsClipboardFormatAvailable(CF_BITMAP) ||
                                    IsClipboardFormatAvailable(CF_METAFILEPICT))
                        ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(edit, IDM_LINKS, MF_BYCOMMAND |
                   (obj && g_pic.otype == 1 ? MF_ENABLED : MF_GRAYED));
    object_item(edit, verbs);
    /* Picture mode only (grayed in Text mode, enabled in Picture mode) */
    EnableMenuItem(edit, IDM_INSERTOBJECT, MF_BYCOMMAND | (!g_listview && g_picmode ? MF_ENABLED : MF_GRAYED));
}

void ole_command(WORD id)
{
    switch (id) {
    case IDM_PASTELINK:
        if (ole_paste(TRUE)) {
            g_carddirty = TRUE;
            InvalidateRect(g_edit, NULL, TRUE);
        }
        break;
    case IDM_PASTESPECIAL:
        ole_paste_special();
        break;
    case IDM_LINKS:
        ole_links();
        break;
    case IDM_OBJECT:
        if (g_pic.kind == PIC_OBJECT)
            ole_activate(&g_pic, 0);
        break;
    case IDM_INSERTOBJECT:
        ole_insert();
        break;
    default:
        if (id >= IDM_VERB0 && id < IDM_VERB0 + 16 && g_pic.kind == PIC_OBJECT)
            ole_activate(&g_pic, id - IDM_VERB0);
        break;
    }
}

