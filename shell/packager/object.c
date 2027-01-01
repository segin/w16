/**
 * @file object.c
 * @brief w16 Object Packager as an OLE 1.0 client: the objects a pane can
 *        hold, pasted, linked or read from a package, and the link its
 *        server plays a packaged file through.
 */
#include "packager.h"

static LHCLIENTDOC doc;
static OLECLIENTVTBL vtbl;
static OLECLIENT client;
static WORD counter;

static THING *owner_of(LPOLEOBJECT o)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (panes[i].now.ole == o)
            return &panes[i].now;
        if (panes[i].undo.ole == o)
            return &panes[i].undo;
    }
    return NULL;
}

int CALLBACK _export ClientCallBack(LPOLECLIENT c, OLE_NOTIFICATION n, LPOLEOBJECT o)
{
    THING *t = owner_of(o);
    (void)c;
    if (!t)
        return TRUE;
    if (n == OLE_CHANGED || n == OLE_SAVED) {
        ole_measure(t);
        dirty = TRUE;
        update_all();
    } else if (n == OLE_CLOSED) {
        /* started without a window only to show the content: done */
        if (!IsWindowVisible(frame))
            PostMessage(frame, WM_CLOSE, 0, 0);
        else
            BringWindowToTop(frame);
    }
    return TRUE;
}

BOOL ole_start(void)
{
    vtbl.CallBack = (int (CALLBACK *)(LPOLECLIENT, OLE_NOTIFICATION, LPOLEOBJECT))
        MakeProcInstance((FARPROC)ClientCallBack, inst);
    client.lpvtbl = &vtbl;
    return OleRegisterClientDoc("Package", str(IDS_UNTITLED), 0, &doc) == OLE_OK;
}

void ole_stop(void)
{
    if (doc)
        OleRevokeClientDoc(doc);
    doc = 0;
}

/** @brief A call on o that goes on by itself: messages handled until it is
 *  done. @return how it ended */
OLESTATUS ole_wait(LPOLEOBJECT o, OLESTATUS st)
{
    if (st != OLE_WAIT_FOR_RELEASE)
        return st;
    while (OleQueryReleaseStatus(o) == OLE_BUSY)
        if (!pump())
            break;
    return OleQueryReleaseError(o);
}

void ole_release(LPOLEOBJECT o)
{
    if (o)
        ole_wait(o, OleDelete(o));
}

static LPSTR new_name(void)
{
    static char name[24];
    wsprintf(name, "Object %u", ++counter);
    return name;
}

/** @brief Its size in pixels, and its type. */
void ole_measure(THING *t)
{
    RECT r;
    t->oletype = OT_STATIC;
    OleQueryType(t->ole, &t->oletype);
    if (OleQueryBounds(t->ole, &r) == OLE_OK) {
        /* (HIMETRIC, the bottom below the top) */
        t->cx = MulDiv(r.right > r.left ? r.right - r.left : r.left - r.right, dpix, 2540);
        t->cy = MulDiv(r.top > r.bottom ? r.top - r.bottom : r.bottom - r.top, dpiy, 2540);
    }
    if (t->cx < 1)
        t->cx = 1;
    if (t->cy < 1)
        t->cy = 1;
}

/** @brief What the object's link data says: the class (lstrcpyn'd to 64),
 *  and the document, for a link. */
static BOOL link_names(LPOLEOBJECT o, LPSTR cls, LPSTR docname)
{
    HANDLE h = 0;
    LPCSTR p;
    if ((OleGetData(o, cfObjectLink, &h) != OLE_OK || !h) &&
        (OleGetData(o, cfOwnerLink, &h) != OLE_OK || !h))
        return FALSE;
    p = GlobalLock(h);
    if (!p)
        return FALSE;
    if (cls)
        lstrcpyn(cls, p, 64);
    if (docname)
        lstrcpyn(docname, p + lstrlen(p) + 1, 128);
    GlobalUnlock(h);
    return TRUE;
}

BOOL ole_class(LPOLEOBJECT o, LPSTR cls)
{
    return link_names(o, cls, NULL);
}

/** @brief A class's name for people, its own without one. */
void class_name(LPCSTR cls, LPSTR out, int size)
{
    LONG n = size;
    if (RegQueryValue(HKEY_CLASSES_ROOT, cls, out, &n) != ERROR_SUCCESS || !*out)
        lstrcpyn(out, cls, size);
}

/** @brief The text shown for an object ("Copy of ..."). @param out 200 bytes */
void ole_describe(THING *t, LPSTR out)
{
    char cls[64], name[128];
    if (!link_names(t->ole, cls, name) || t->oletype == OT_STATIC) {
        wsprintf(out, str(IDS_FROZEN), (LPSTR)str(IDS_AOBJECT));
        return;
    }
    if (t->oletype == OT_LINK) {
        char n[128];
        lstrcpy(n, basename(name));
        wsprintf(out, str(IDS_LINKTO), (LPSTR)n);
    } else {
        class_name(cls, name, sizeof name);
        wsprintf(out, str(IDS_COPYOF), (LPSTR)name);
    }
}

/* ---- made ---- */

/** @brief A finished object put into a pane; the appearance gets its
 *  server's icon when there is none. */
BOOL ole_adopt(int which, LPOLEOBJECT o)
{
    static THING t;
    char cls[64], key[110], exe[128];
    LONG n = sizeof exe;
    _fmemset(&t, 0, sizeof t);
    t.kind = OLEOBJ;
    t.ole = o;
    ole_measure(&t);
    set_thing(which, &t);
    if (which != CONTENT || panes[APPEAR].now.kind)
        return TRUE;
    exe[0] = cls[0] = 0;
    if (panes[CONTENT].now.oletype != OT_STATIC && ole_class(o, cls)) {
        wsprintf(key, "%s\\protocol\\StdFileEditing\\server", (LPSTR)cls);
        if (RegQueryValue(HKEY_CLASSES_ROOT, key, exe, &n) != ERROR_SUCCESS)
            exe[0] = 0;
        class_name(cls, key, LABELMAX);
    } else
        lstrcpy(key, str(IDS_AOBJECT));
    if (!exe[0])
        GetModuleFileName(inst, exe, sizeof exe);
    icon_of(&t, exe, 0, key);
    set_thing(APPEAR, &t);
    thing_free(&panes[APPEAR].undo);
    return TRUE;
}

BOOL ole_can_paste(void)
{
    return OleQueryCreateFromClip("StdFileEditing", olerender_draw, 0) == OLE_OK ||
           OleQueryCreateFromClip("Static", olerender_draw, 0) == OLE_OK;
}

BOOL ole_can_link(void)
{
    return OleQueryLinkFromClip("StdFileEditing", olerender_draw, 0) == OLE_OK;
}

BOOL ole_paste(int which, BOOL link)
{
    LPOLEOBJECT o = NULL;
    OLESTATUS st;
    if (!OpenClipboard(frame))
        return FALSE;
    if (link)
        st = OleCreateLinkFromClip("StdFileEditing", &client, doc, new_name(), &o, olerender_draw, 0);
    else {
        st = OleCreateFromClip("StdFileEditing", &client, doc, new_name(), &o, olerender_draw, 0);
        if (st != OLE_OK && st != OLE_WAIT_FOR_RELEASE)
            st = OleCreateFromClip("Static", &client, doc, new_name(), &o, olerender_draw, 0);
    }
    CloseClipboard();
    if (ole_wait(o, st) != OLE_OK || !o)
        return FALSE;
    return ole_adopt(which, o);
}

LPOLEOBJECT ole_link_file(LPCSTR path, LPCSTR cls)
{
    LPOLEOBJECT o = NULL;
    OLESTATUS st = OleCreateLinkFromFile("StdFileEditing", &client, cls, path, NULL, doc, new_name(), &o,
                                         olerender_none, 0);
    if (ole_wait(o, st) == OLE_OK)
        return o;
    if (o)
        ole_release(o);
    return NULL;
}

/** @brief The object in a pane made a picture that no server knows; it is
 *  the pane's undo then. */
BOOL ole_freeze(int which)
{
    LPOLEOBJECT o = NULL, from = panes[which].now.ole;
    if (ole_wait(from, OleObjectConvert(from, "Static", &client, doc, new_name(), &o)) != OLE_OK || !o)
        return FALSE;
    return ole_adopt(which, o);
}

/* ---- in a package ---- */

BOOL ole_store(MEM *m, LPOLEOBJECT o)
{
    return OleSaveToStream(o, &m->s) == OLE_OK;
}

BOOL ole_load(MEM *m, LPOLEOBJECT *out)
{
    DWORD at = m->pos;
    LPOLEOBJECT o = NULL;
    OLESTATUS st = OleLoadFromStream(&m->s, "StdFileEditing", &client, doc, new_name(), &o);
    DWORD end = m->pos;
    if (st != OLE_OK && st != OLE_WAIT_FOR_RELEASE) {
        m->pos = at;
        o = NULL;
        st = OleLoadFromStream(&m->s, "Static", &client, doc, new_name(), &o);
        end = m->pos;
    }
    if (ole_wait(o, st) != OLE_OK || !o)
        return FALSE;
    m->pos = end;
    *out = o;
    return TRUE;
}

/* ---- used ---- */

/** @brief The object's server asked for a verb; what it cannot do is told. */
void ole_act(THING *t, int verb, int which)
{
    OLESTATUS st;
    LPOLEOBJECT o = t->ole;
    if (t->oletype == OT_STATIC)
        return;
    if (OleQueryReleaseStatus(o) == OLE_BUSY) {
        say(IDS_BUSY, NULL, MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    st = ole_wait(o, OleActivate(o, verb, TRUE, TRUE, frame, NULL));
    if (st == OLE_OK && t->oletype == OT_EMBEDDED)
        ole_wait(o, OleSetHostNames(o, "Package", which == CONTENT ? "ContentObject" : "AppearanceObject"));
    else if (st != OLE_OK)
        say(IDS_NOSERVER, NULL, MB_OK | MB_ICONEXCLAMATION);
}

/** @brief Edit's last item for the object in a pane: its class's verbs. */
void object_menu(HMENU edit, THING *t)
{
    static char verb[VERBS][32];
    char cls[64], key[110], name[64], text[120];
    HMENU sub;
    int n, i;
    if (t->kind != OLEOBJ || t->oletype == OT_STATIC || !ole_class(t->ole, cls)) {
        ModifyMenu(edit, OBJECT_POS, MF_BYPOSITION | MF_STRING | MF_GRAYED, IDM_VERB, str(IDS_OBJECT));
        return;
    }
    class_name(cls, name, sizeof name);
    for (n = 0; n < VERBS; n++) {
        LONG size = sizeof verb[0];
        wsprintf(key, "%s\\protocol\\StdFileEditing\\verb\\%d", (LPSTR)cls, n);
        if (RegQueryValue(HKEY_CLASSES_ROOT, key, verb[n], &size) != ERROR_SUCCESS || !verb[n][0])
            break;
    }
    if (n < 2) {
        if (n)
            wsprintf(text, str(IDS_VERB1), (LPSTR)verb[0], (LPSTR)name);
        else
            wsprintf(text, str(IDS_EDITVERB), (LPSTR)name);
        ModifyMenu(edit, OBJECT_POS, MF_BYPOSITION | MF_STRING, IDM_VERB, text);
        return;
    }
    sub = CreatePopupMenu();
    for (i = 0; i < n; i++)
        AppendMenu(sub, MF_STRING, IDM_VERB + i, verb[i]);
    wsprintf(text, str(IDS_VERBN), (LPSTR)name);
    ModifyMenu(edit, OBJECT_POS, MF_BYPOSITION | MF_STRING | MF_POPUP, (UINT)sub, text);
}
