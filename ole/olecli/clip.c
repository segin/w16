/*
 * clip.c - OLE objects and the clipboard (ARCHITECTURE.md 16.6): the
 * registered formats "Native", "OwnerLink", "ObjectLink" (strings
 * "class\0document\0item\0\0") and pictures. The client opens and empties
 * the clipboard itself (SDK).
 */
#include "olecli.h"
#include <shellapi.h>

/* a block onto the clipboard; one it refuses (not opened) is freed */
static void set_data(WORD cf, HGLOBAL h)
{
    if (h && !SetClipboardData(cf, h))
        GlobalFree(h);
}

/* OleCopyToClipboard: observed formats and order: an embedded object
   "Native", "OwnerLink", CF_METAFILEPICT; a link "OwnerLink" (holding the
   link's class, file and item), "Native", CF_METAFILEPICT */
OLESTATUS clip_copy(LPOBJ o)
{
    HANDLE pic = NULL;
    WORD picfmt = 0;
    if (o->busy)
        return OLE_BUSY;
    if (o->pb && o->hnative) {
        HANDLE h;
        if (pres_getdata(o, CF_METAFILEPICT, &h) == OLE_WARN_DELETE_DATA) {
            pic = h;
            picfmt = CF_METAFILEPICT;
        }
    } else if (o->hpres && o->pres != PRES_GEN) {
        pic = pres_copy(o->presfmt, o->hpres);
        picfmt = o->presfmt;
    }
    if (o->type == OT_EMBEDDED) {
        if (o->hnative)
            set_data(cf_native, copy_global(o->hnative));
        set_data(cf_ownerlink, link_data(o));
    } else if (o->type == OT_LINK) {
        set_data(cf_ownerlink, link_data(o));
        if (o->hnative)
            set_data(cf_native, copy_global(o->hnative));
    }
    if (pic && !SetClipboardData(picfmt, pic)) {
        /* refused (the clipboard not open): the copy is still ours */
        if (picfmt == CF_METAFILEPICT) {
            METAFILEPICT FAR *m = (METAFILEPICT FAR *)GlobalLock(pic);
            if (m) {
                DeleteMetaFile(m->hMF);
                GlobalUnlock(pic);
            }
            GlobalFree(pic);
        } else if (picfmt == CF_BITMAP || picfmt == CF_PALETTE)
            DeleteObject(pic);
        else
            GlobalFree(pic);
    }
    return OLE_OK;
}

static BOOL has_picture(void)
{
    return IsClipboardFormatAvailable(CF_METAFILEPICT) || IsClipboardFormatAvailable(CF_DIB)
        || IsClipboardFormatAvailable(CF_BITMAP);
}

/* Does the class on the clipboard need no picture beside its data:
   Paintbrush's, whose data OLECLI draws itself (pb.c), or one with an
   object handler? (3.1, seen with Packager's Paste: Native and OwnerLink of
   the class Package alone cannot be made an object that draws) */
static BOOL draws_itself(void)
{
    BOOL opened = OpenClipboard(NULL), r = FALSE;
    HANDLE h = GetClipboardData(cf_ownerlink);
    LPCSTR p = h ? (LPCSTR)GlobalLock(h) : NULL;
    char key[110], v[80];
    LONG n = sizeof v;
    if (p) {
        r = !lstrcmpi(p, "PBrush");
        if (!r && lstrlen(p) < 60) {
            wsprintf(key, "%s\\protocol\\StdFileEditing\\handler", p);
            r = RegQueryValue(HKEY_CLASSES_ROOT, key, v, &n) == ERROR_SUCCESS && v[0];
        }
        GlobalUnlock(h);
    }
    if (opened)
        CloseClipboard();
    return r;
}

static OLESTATUS query(LPCSTR protocol, OLEOPT_RENDER r, OLECLIPFORMAT f, BOOL link)
{
    if (!protocol)
        return OLE_ERROR_PROTOCOL;
    /* (observed, tests/ole/obs/audit.txt: a format asked for must be there;
       a picture without one is none; a link is never "Static") */
    if (!lstrcmp(protocol, "Static")) {
        if (link)
            return OLE_ERROR_PROTOCOL;
        if (r == olerender_format)
            return IsClipboardFormatAvailable(f) ? OLE_OK : OLE_ERROR_FORMAT;
        return r != olerender_none && has_picture() ? OLE_OK : OLE_ERROR_FORMAT;
    }
    if (lstrcmp(protocol, "StdFileEditing"))
        return OLE_ERROR_PROTOCOL;
    if (link)
        return IsClipboardFormatAvailable(cf_objectlink) ? OLE_OK : OLE_ERROR_FORMAT;
    if (r == olerender_format && !IsClipboardFormatAvailable(f))
        return OLE_ERROR_FORMAT;
    if (!IsClipboardFormatAvailable(cf_native) || !IsClipboardFormatAvailable(cf_ownerlink))
        return OLE_ERROR_FORMAT;
    return r != olerender_draw || has_picture() || draws_itself() ? OLE_OK : OLE_ERROR_FORMAT;
}

/* OLECLI.10 */
OLESTATUS OLEAPI OleQueryCreateFromClip(LPCSTR protocol, OLEOPT_RENDER r, OLECLIPFORMAT f)
{
    return query(protocol, r, f, FALSE);
}

/* OLECLI.9 */
OLESTATUS OLEAPI OleQueryLinkFromClip(LPCSTR protocol, OLEOPT_RENDER r, OLECLIPFORMAT f)
{
    return query(protocol, r, f, TRUE);
}

/* the three strings of an OwnerLink or ObjectLink block, in a copy of it
   that ends in NULs (locked; link_free): a name of any length. NULL: no
   block, no memory or no class */
static HGLOBAL parse_link(HANDLE h, LPSTR FAR *cls, LPSTR FAR *file, LPSTR FAR *item)
{
    LPSTR p, src;
    HGLOBAL c;
    DWORD n;
    WORD i = 0, k;
    if (!h)
        return NULL;
    /* the strings are read from the block's first 64K (one segment) */
    n = GlobalSize(h);
    if (n > 0xFFF0)
        n = 0xFFF0;
    c = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, n + 3);
    if (!c)
        return NULL;
    p = (LPSTR)GlobalLock(c);
    src = (LPSTR)GlobalLock(h);
    if (src) {
        hmemcpy(p, src, n);
        GlobalUnlock(h);
    }
    for (k = 0; k < 3; k++) {
        *(k == 0 ? cls : k == 1 ? file : item) = p + i;
        while (p[i])
            i++;
        if (i < (WORD)n + 2)
            i++;
    }
    if (!**cls) {
        GlobalUnlock(c);
        GlobalFree(c);
        return NULL;
    }
    return c;
}

static void link_free(HGLOBAL c)
{
    GlobalUnlock(c);
    GlobalFree(c);
}

/* the clipboard's picture for an object rendered "draw" (metafile first) */
/* FALSE: there is one, and no memory for it */
static BOOL take_picture(LPOBJ o, OLEOPT_RENDER r, OLECLIPFORMAT f)
{
    WORD cf = 0;
    HANDLE h;
    if (r == olerender_none)
        return TRUE;
    if (r == olerender_format)
        cf = f;
    else if (IsClipboardFormatAvailable(CF_METAFILEPICT))
        cf = CF_METAFILEPICT;
    else if (IsClipboardFormatAvailable(CF_DIB))
        cf = CF_DIB;
    else if (IsClipboardFormatAvailable(CF_BITMAP))
        cf = CF_BITMAP;
    if (!cf || cf == cf_native)
        return TRUE;
    h = GetClipboardData(cf);
    if (!h)                             /* (a format asked for: OLE_ERROR_MEMORY, observed) */
        return r != olerender_format;
    h = pres_copy(cf, h);
    if (!h)
        return FALSE;
    if (h && cf == CF_DIB && GlobalSize(h) >= sizeof(BITMAPINFOHEADER)) {
        /* a DIB without a resolution gets the screen's (3.1's OLECLI:
           3780 pixels a metre on VGA in Write's pasted pictures and
           links, WR16, WR30, from SNAP's DIBs with 0; UNVERIFIED: how it
           comes by it) */
        BITMAPINFOHEADER FAR *b = (BITMAPINFOHEADER FAR *)GlobalLock(h);
        if (b && b->biSize < sizeof(BITMAPINFOHEADER)) {
            /* an OS/2 BITMAPCOREHEADER (12 bytes) has no resolution: its
               bytes there are colours */
            GlobalUnlock(h);
            b = NULL;
        }
        if (b) {
            HDC dc = GetDC(NULL);
            if (!b->biXPelsPerMeter)
                b->biXPelsPerMeter = MulDiv(GetDeviceCaps(dc, LOGPIXELSX), 10000, 254);
            if (!b->biYPelsPerMeter)
                b->biYPelsPerMeter = MulDiv(GetDeviceCaps(dc, LOGPIXELSY), 10000, 254);
            ReleaseDC(NULL, dc);
            GlobalUnlock(h);
        }
    }
    pres_set(o, cf, h);
    return TRUE;
}

/* a copied link: its OwnerLink lies on the clipboard before its Native, an
   embedded object's behind it (clip_copy). Observed: 3.1's OleCreateFromClip
   makes a link of the first (tests/ole/obs/audit3.txt) */
static BOOL copied_link(void)
{
    UINT f = 0;
    while ((f = EnumClipboardFormats(f)) != 0) {
        if (f == cf_ownerlink)
            return TRUE;
        if (f == cf_native)
            return FALSE;
    }
    return FALSE;
}

/* the link of a copied link: a Paintbrush one's picture is its Native */
static OLESTATUS paste_link(LPDOC d, LPOLECLIENT c, LPCSTR cls, LPCSTR file, LPCSTR item,
                            LPCSTR name, LPOLEOBJECT FAR *out, OLEOPT_RENDER r,
                            OLECLIPFORMAT f)
{
    LPOBJ o = link_new(d, c, cls, file, item, name, r, f);
    BOOL ok = TRUE;
    if (!o)
        return OLE_ERROR_MEMORY;
    o->pb = is_pbrush(cls) && r != olerender_format;
    if (o->pb && r == olerender_draw)
        ok = (o->hnative = copy_global(GetClipboardData(cf_native))) != 0;
    else if (!o->pb)
        ok = take_picture(o, r, f);
    if (!ok) {
        obj_free(o);
        return OLE_ERROR_MEMORY;
    }
    *out = (LPOLEOBJECT)o;
    return link_connect_running(o);
}

/* OLECLI.12 */
OLESTATUS OLEAPI OleCreateFromClip(LPCSTR protocol, LPOLECLIENT c, LHCLIENTDOC lh,
                                   LPCSTR name, LPOLEOBJECT FAR *out, OLEOPT_RENDER r,
                                   OLECLIPFORMAT f)
{
    LPDOC d = doc_check(lh);
    LPOBJ o;
    HGLOBAL names;
    LPSTR cls, file, item;
    if (!out)
        return OLE_ERROR_ADDRESS;
    *out = NULL;
    if (!d)
        return OLE_ERROR_HANDLE;
    if (!protocol)
        return OLE_ERROR_PROTOCOL;
    if (!lstrcmp(protocol, "Static")) {
        /* (observed, tests/ole/obs/audit2.txt) */
        if (r == olerender_none)
            return OLE_ERROR_OPTION;
        if (r == olerender_format ? !IsClipboardFormatAvailable(f) : !has_picture())
            return OLE_ERROR_FORMAT;
        o = obj_new(c, d, name);
        if (!o)
            return OLE_ERROR_MEMORY;
        o->type = OT_STATIC;
        if (!take_picture(o, r, f)) {
            obj_free(o);
            return OLE_ERROR_MEMORY;
        }
        o->hclass = gstr_new(o->pres == PRES_MF ? "METAFILEPICT" : o->pres == PRES_BM
                             ? "BITMAP" : "DIB");
        *out = (LPOLEOBJECT)o;
        return OLE_OK;
    }
    if (lstrcmp(protocol, "StdFileEditing"))
        return OLE_ERROR_PROTOCOL;
    if (!IsClipboardFormatAvailable(cf_native) ||
        !(names = parse_link(GetClipboardData(cf_ownerlink), &cls, &file, &item)))
        return OLE_ERROR_CLIPBOARD;
    if (copied_link()) {
        OLESTATUS s = paste_link(d, c, cls, file, item, name, out, r, f);
        link_free(names);
        return s;
    }
    o = obj_new(c, d, name);
    if (!o) {
        link_free(names);
        return OLE_ERROR_MEMORY;
    }
    o->type = OT_EMBEDDED;
    o->hclass = gstr_new(cls);
    o->render = r;
    o->renderfmt = f;
    o->pb = is_pbrush(cls) && r != olerender_format;    /* (none: as draw, observed) */
    link_free(names);
    o->hnative = copy_global(GetClipboardData(cf_native));
    if (!o->hclass || !o->hnative || (!o->pb && !take_picture(o, r, f))) {
        obj_free(o);
        return OLE_ERROR_MEMORY;
    }
    obj_set_number(o);
    o->htopic = obj_embedded_topic(o);
    *out = (LPOLEOBJECT)o;
    return OLE_OK;
}

/* OLECLI.11 */
OLESTATUS OLEAPI OleCreateLinkFromClip(LPCSTR protocol, LPOLECLIENT c, LHCLIENTDOC lh,
                                       LPCSTR name, LPOLEOBJECT FAR *out,
                                       OLEOPT_RENDER r, OLECLIPFORMAT f)
{
    LPDOC d = doc_check(lh);
    HGLOBAL names;
    LPSTR cls, file, item;
    OLESTATUS s;
    if (!out)
        return OLE_ERROR_ADDRESS;
    *out = NULL;
    if (!d)
        return OLE_ERROR_HANDLE;
    if (!protocol || lstrcmp(protocol, "StdFileEditing"))
        return OLE_ERROR_PROTOCOL;
    names = parse_link(GetClipboardData(cf_objectlink), &cls, &file, &item);
    if (!names)
        return OLE_ERROR_CLIPBOARD;
    if (r == olerender_draw && has_picture()) {
        /* the clipboard's picture is the presentation (le.c link_new) */
        LPOBJ o = link_new(d, c, cls, file, item, name, r, f);
        link_free(names);
        if (!o)
            return OLE_ERROR_MEMORY;
        if (!take_picture(o, r, f)) {
            obj_free(o);
            return OLE_ERROR_MEMORY;
        }
        *out = (LPOLEOBJECT)o;
        return link_connect_running(o);
    }
    s = link_from_clip(d, c, cls, file, item, name, out, r, f);
    link_free(names);
    return s;
}
