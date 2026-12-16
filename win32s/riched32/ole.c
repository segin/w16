/**
 * @file ole.c
 * @brief w16's RICHED32: the IRichEditOle EM_GETOLEINTERFACE gives, and
 *        the OLE objects in the text.
 *
 * 3.1's Win32s's RICHEDIT gives one (W32RE: EM_GETOLEINTERFACE TRUE and an
 * interface whose GetObjectCount and GetLinkCount are 0). An object goes
 * in with InsertObject (W32RO, tests/win32s/w32ro.c: a static metafile
 * object from OleCreateStaticFromData): it stands on a space of its own
 * (WM_GETTEXT "Before  after"), the caret after it, no
 * IRichEditOleCallback method called; GetObject gives its cp, class,
 * interfaces, its extent in HIMETRIC (1000 by 500 from IOleObject's),
 * the aspect, and REO_STATIC (40000000h) for a static object's class;
 * GetClientSite gives a client site of the control's. It is drawn with
 * IViewObject::Draw (as OleDraw does), its extent in screen pixels, on
 * the line's baseline. The interfaces are called through their tables
 * (slots as OLE 2's headers number them), so that RICHED32 needs no
 * OLE32 to load. Not done yet: linked and embedded (non-static) objects'
 * RTF (\object), activation, the callback's part.
 */
#include "re.h"
#include <ole2.h>
#include <richole.h>

/** A COM method by slot. */
#define VT(p, i) (((void **)*(void **)(p))[i])
typedef ULONG(__stdcall *FREF)(void *);
typedef HRESULT(__stdcall *FEXTENT)(void *, DWORD, SIZEL *);
typedef HRESULT(__stdcall *FQI)(void *, const BYTE *, void **);
typedef HRESULT(__stdcall *FDELOBJ)(void *, void *);
typedef HRESULT(__stdcall *FDRAW)(void *, DWORD, LONG, void *, void *, HDC, HDC, const RECTL *, const RECTL *,
                                  void *, DWORD);

static void addref_(void *p)
{
    if (p)
        ((FREF)VT(p, 1))(p);
}

static void release_(void *p)
{
    if (p)
        ((FREF)VT(p, 2))(p);
}

#define E_NOTIMPL_ 0x80004001UL
#define E_NOINTERFACE_ 0x80004002UL

typedef struct REOLE REOLE;

struct REOLE {
    const void *const *vtbl;
    LONG refs;
    RE *e;
};

static const BYTE iid_unknown[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };
static const BYTE iid_reole[16] = { 0x00, 0x0D, 0x02, 0x00, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };
static const BYTE iid_site[16] = { 0x18, 0x01, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };
static const BYTE iid_link[16] = { 0x1D, 0x01, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };
static const BYTE iid_view[16] = { 0x0D, 0x01, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };
/** CLSID_StaticMetafile and CLSID_StaticDib: 00000315- and 00000316-0000-0000-C000-000000000046 */
static const BYTE clsid_static[16] = { 0x15, 0x03, 0, 0, 0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46 };

static int same16(const BYTE *a, const BYTE *b)
{
    int i;
    for (i = 0; i < 16; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static unsigned long __stdcall qi(REOLE *t, const BYTE *iid, void **out)
{
    if (!out)
        return 0x80070057UL;            /* E_INVALIDARG */
    if (iid && (same16(iid, iid_unknown) || same16(iid, iid_reole))) {
        t->refs++;
        *out = t;
        return 0;
    }
    *out = 0;
    return E_NOINTERFACE_;
}

static unsigned long __stdcall addref(REOLE *t)
{
    return (unsigned long)++t->refs;
}

static unsigned long __stdcall release(REOLE *t)
{
    LONG r = --t->refs;
    if (!r)
        re_free(t);
    return (unsigned long)r;
}

static unsigned long __stdcall count0(REOLE *t)
{
    (void)t;
    return 0;
}

static unsigned long __stdcall countobjs(REOLE *t)
{
    return (unsigned long)t->e->nobjs;
}

/* ---- the client site GetClientSite gives ---- */

typedef struct {
    const void *const *vtbl;
    LONG refs;
} SITE;

static unsigned long __stdcall site_qi(SITE *t, const BYTE *iid, void **out)
{
    if (!out)
        return 0x80070057UL;
    if (iid && (same16(iid, iid_unknown) || same16(iid, iid_site))) {
        t->refs++;
        *out = t;
        return 0;
    }
    *out = 0;
    return E_NOINTERFACE_;
}

static unsigned long __stdcall site_addref(SITE *t)
{
    return (unsigned long)++t->refs;
}

static unsigned long __stdcall site_release(SITE *t)
{
    LONG r = --t->refs;
    if (!r)
        re_free(t);
    return (unsigned long)r;
}

static unsigned long __stdcall site_notimpl1(SITE *t, DWORD a)
{
    (void)t, (void)a;
    return E_NOTIMPL_;
}

static unsigned long __stdcall site_getmoniker(SITE *t, DWORD a, DWORD b, void **m)
{
    (void)t, (void)a, (void)b;
    if (m)
        *m = 0;
    return E_NOTIMPL_;
}

static unsigned long __stdcall site_getcontainer(SITE *t, void **c)
{
    (void)t;
    if (c)
        *c = 0;
    return E_NOINTERFACE_;
}

static unsigned long __stdcall site_ok0(SITE *t)
{
    (void)t;
    return 0;
}

static unsigned long __stdcall site_ok1(SITE *t, BOOL f)
{
    (void)t, (void)f;
    return 0;
}

/** IOleClientSite's methods: QueryInterface ... RequestNewObjectLayout. */
static const void *const site_vtbl[] = {
    (void *)site_qi, (void *)site_addref, (void *)site_release, (void *)site_ok0 /* SaveObject */,
    (void *)site_getmoniker, (void *)site_getcontainer, (void *)site_ok0 /* ShowObject */,
    (void *)site_ok1 /* OnShowWindow */, (void *)site_notimpl1 /* RequestNewObjectLayout */
};

static unsigned long __stdcall getclientsite(REOLE *t, void **o)
{
    SITE *c;
    (void)t;
    if (!o)
        return 0x80070057UL;
    c = re_alloc(sizeof *c);
    *o = c;
    if (!c)
        return 0x8007000EUL;            /* E_OUTOFMEMORY */
    c->vtbl = site_vtbl;
    c->refs = 1;
    return 0;
}

/* ---- the objects ---- */

#define REO_IOB_SELECTION_ (-1L)
#define REO_IOB_USE_CP_ (-2L)

static unsigned long __stdcall getobject(REOLE *t, LONG i, REOBJECT *o, DWORD f)
{
    RE *e = t->e;
    REOBJ *b = 0;
    if (!o)
        return 0x80070057UL;
    if (i == REO_IOB_SELECTION_)
        b = re_obj_at(e, e->selmin);
    else if (i == REO_IOB_USE_CP_)
        b = re_obj_at(e, o->cp);
    else if (i >= 0 && i < e->nobjs)
        b = &e->objs[i];
    if (!b)
        return 0x80070057UL;            /* (no such object) */
    o->cp = b->cp;
    memcpy(&o->clsid, b->clsid, 16);
    o->poleobj = (f & REO_GETOBJ_POLEOBJ) ? (LPOLEOBJECT)b->obj : 0;
    o->pstg = (f & REO_GETOBJ_PSTG) ? (LPSTORAGE)b->stg : 0;
    o->polesite = (f & REO_GETOBJ_POLESITE) ? (LPOLECLIENTSITE)b->site : 0;
    addref_(o->poleobj);
    addref_(o->pstg);
    addref_(o->polesite);
    o->sizel = b->size;
    o->dvaspect = b->aspect;
    o->dwFlags = b->flags;
    o->dwUser = b->user;
    return 0;
}

static unsigned long __stdcall insertobject(REOLE *t, REOBJECT *o)
{
    REOBJ b;
    if (!o || !o->poleobj)
        return 0x80070057UL;
    ZeroMemory(&b, sizeof b);
    memcpy(b.clsid, &o->clsid, 16);
    b.obj = o->poleobj;
    b.stg = o->pstg;
    b.site = o->polesite;
    b.size = o->sizel;
    b.aspect = o->dvaspect ? o->dvaspect : 1;
    b.flags = o->dwFlags;
    b.user = o->dwUser;
    {
        /* is it a link (IOleLink)? 3.1's asks first (W32RO's logging
           object); a static object is none */
        void *k = 0;
        if (!((FQI)VT(b.obj, 0))(b.obj, iid_link, &k) && k)
            release_(k);
    }
    if (!b.size.cx && !b.size.cy)
        /* (the object's own extent: W32RO, 1000 by 500 from its metafile) */
        ((FEXTENT)VT(b.obj, 18))(b.obj, b.aspect, &b.size);
    if (same16(b.clsid, clsid_static) || (b.clsid[0] == 0x16 && same16(b.clsid + 1, clsid_static + 1)))
        b.flags |= 0x40000000UL;        /* REO_STATIC (W32RO) */
    return re_insert_object(t->e, o->cp == (LONG)REO_CP_SELECTION ? -1 : o->cp, &b) ? 0 : 0x8007000EUL;
}

static unsigned long __stdcall convertobject(REOLE *t, LONG i, const void *c, const char *s)
{
    (void)t, (void)i, (void)c, (void)s;
    return E_NOTIMPL_;
}

static unsigned long __stdcall activateas(REOLE *t, const void *a, const void *b)
{
    (void)t, (void)a, (void)b;
    return E_NOTIMPL_;
}

static unsigned long __stdcall sethostnames(REOLE *t, const char *a, const char *b)
{
    (void)t, (void)a, (void)b;
    return 0;
}

static unsigned long __stdcall setlinkavailable(REOLE *t, LONG i, BOOL f)
{
    (void)t, (void)i, (void)f;
    return E_NOTIMPL_;
}

static unsigned long __stdcall setdvaspect(REOLE *t, LONG i, DWORD a)
{
    (void)t, (void)i, (void)a;
    return E_NOTIMPL_;
}

static unsigned long __stdcall handsoffstorage(REOLE *t, LONG i)
{
    (void)t, (void)i;
    return E_NOTIMPL_;
}

static unsigned long __stdcall savecompleted(REOLE *t, LONG i, void *st)
{
    (void)t, (void)i, (void)st;
    return E_NOTIMPL_;
}

static unsigned long __stdcall inplacedeactivate(REOLE *t)
{
    (void)t;
    return 0;
}

static unsigned long __stdcall contexthelp(REOLE *t, BOOL f)
{
    (void)t, (void)f;
    return 0;
}

static unsigned long __stdcall getclipboarddata(REOLE *t, void *r, DWORD f, void **o)
{
    (void)t, (void)r, (void)f;
    if (o)
        *o = 0;
    return E_NOTIMPL_;
}

static unsigned long __stdcall importdataobject(REOLE *t, void *d, UINT c, HGLOBAL m)
{
    (void)t, (void)d, (void)c, (void)m;
    return E_NOTIMPL_;
}

/** IRichEditOle's methods, in its order. */
static const void *const vtbl[] = {
    (void *)qi, (void *)addref, (void *)release, (void *)getclientsite, (void *)countobjs, (void *)count0,
    (void *)getobject, (void *)insertobject, (void *)convertobject, (void *)activateas, (void *)sethostnames,
    (void *)setlinkavailable, (void *)setdvaspect, (void *)handsoffstorage, (void *)savecompleted,
    (void *)inplacedeactivate, (void *)contexthelp, (void *)getclipboarddata, (void *)importdataobject
};

/**
 * @brief A new IRichEditOle for a control (one reference).
 */
void *re_ole_new(RE *e)
{
    REOLE *o = re_alloc(sizeof *o);
    if (!o)
        return 0;
    o->vtbl = vtbl;
    o->refs = 1;
    o->e = e;
    return o;
}

/**
 * @brief The object at cp, or NULL.
 */
REOBJ *re_obj_at(RE *e, LONG cp)
{
    int i;
    for (i = 0; i < e->nobjs && e->objs[i].cp <= cp; i++)
        if (e->objs[i].cp == cp)
            return &e->objs[i];
    return 0;
}

/**
 * @brief How many objects stand in a..b.
 */
int re_objs_in(RE *e, LONG a, LONG b)
{
    int i, n = 0;
    for (i = 0; i < e->nobjs; i++)
        if (e->objs[i].cp >= a && e->objs[i].cp < b)
            n++;
    return n;
}

/**
 * @brief An object's rectangle in the client area (W32RO on 3.1:
 *        EM_POSFROMCHAR's point at its top left, its extent in screen
 *        pixels: 110,4,148,23 for 1000 by 500 HIMETRIC).
 */
static void obj_rect(RE *e, const REOBJ *o, RECT *r)
{
    int x, y;
    HDC dc = GetDC(0);
    re_pos_of(e, o->cp, &x, &y);
    r->left = x;
    r->top = y;
    r->right = x + MulDiv(o->size.cx, GetDeviceCaps(dc, LOGPIXELSX), 2540);
    r->bottom = y + MulDiv(o->size.cy, GetDeviceCaps(dc, LOGPIXELSY), 2540);
    ReleaseDC(0, dc);
}

REOBJ *re_obj_hit(RE *e, int x, int y, RECT *r)
{
    int i;
    POINT p;
    p.x = x;
    p.y = y;
    for (i = 0; i < e->nobjs; i++) {
        obj_rect(e, &e->objs[i], r);
        if (PtInRect(r, p))
            return &e->objs[i];
    }
    return 0;
}

void re_obj_press(REOBJ *o)
{
    /* (3.1's asks the object for IViewObject twice as the button goes
       down on it: W32RO's logging object; what for is not seen) */
    int k;
    for (k = 0; k < 2; k++) {
        void *v = 0;
        if (!((FQI)VT(o->obj, 0))(o->obj, iid_view, &v) && v)
            release_(v);
    }
}

typedef HRESULT(__stdcall *FDOVERB)(void *, LONG, const MSG *, void *, LONG, HWND, const RECT *);

HRESULT re_obj_activate(RE *e, REOBJ *o, const MSG *m)
{
    RECT r;
    obj_rect(e, o, &r);
    /* IOleObject::DoVerb (slot 11): the primary verb, the message, the
       object's client site, lindex 0, the control and the object's
       rectangle (W32RO on 3.1; a static object answers OLE_E_STATIC) */
    return ((FDOVERB)VT(o->obj, 11))(o->obj, 0, m, o->site, 0, e->h, &r);
}

static void obj_release(REOBJ *o)
{
    release_(o->obj);
    release_(o->stg);
    release_(o->site);
}

/**
 * @brief The objects after an edit replacing a..b with m characters: those
 *        in a..b gone (released), those after moved.
 */
void re_objs_edit(RE *e, LONG a, LONG b, LONG m)
{
    int i, k = 0;
    for (i = 0; i < e->nobjs; i++) {
        REOBJ o = e->objs[i];
        if (o.cp >= a && o.cp < b) {
            /* the callback's DeleteObject (slot 7) first (W32RO on 3.1:
               an object typed over) */
            if (e->olecb)
                ((FDELOBJ)VT(e->olecb, 7))(e->olecb, o.obj);
            obj_release(&o);
            continue;
        }
        if (o.cp >= b)
            o.cp += m - (b - a);
        e->objs[k++] = o;
    }
    e->nobjs = k;
}

/**
 * @brief An object added at its cp (its interfaces' references taken).
 */
BOOL re_obj_add(RE *e, const REOBJ *o)
{
    int i;
    if (e->nobjs == e->capobjs) {
        int n = e->capobjs ? e->capobjs * 2 : 8;
        REOBJ *t = re_realloc(e->objs, n * sizeof *t);
        if (!t)
            return FALSE;
        e->objs = t;
        e->capobjs = n;
    }
    for (i = e->nobjs; i > 0 && e->objs[i - 1].cp > o->cp; i--)
        e->objs[i] = e->objs[i - 1];
    e->objs[i] = *o;
    e->nobjs++;
    addref_(o->obj);
    addref_(o->stg);
    addref_(o->site);
    return TRUE;
}

/**
 * @brief Every object released (the control going).
 */
void re_objs_free(RE *e)
{
    int i;
    for (i = 0; i < e->nobjs; i++)
        obj_release(&e->objs[i]);
    re_free(e->objs);
    e->objs = 0;
    e->nobjs = e->capobjs = 0;
}

/**
 * @brief An object drawn in a rectangle (IViewObject::Draw, as OleDraw).
 */
static void draw_(REOBJ *o, HDC dc, const RECT *r, BOOL meta)
{
    void *v = 0;
    RECTL b;
    if (((FQI)VT(o->obj, 0))(o->obj, iid_view, &v) || !v)
        return;
    b.left = r->left;
    b.top = r->top;
    b.right = r->right;
    b.bottom = r->bottom;
    /* (into a metafile with its window's bounds, which OLE wants there) */
    ((FDRAW)VT(v, 3))(v, o->aspect, -1, 0, 0, 0, dc, &b, meta ? &b : 0, 0, 0);
    release_(v);
}

void re_obj_draw(REOBJ *o, HDC dc, const RECT *r)
{
    draw_(o, dc, r, FALSE);
}

/**
 * @brief An object's picture as a metafile, as 3.1's writes it into RTF
 *        (W32RO: SetWindowOrg 0,0 and SetWindowExt of the HIMETRIC extent,
 *        then the object drawn in 0,0 to the extent: OLE's SaveDC,
 *        IntersectClipRect, the picture, RestoreDC).
 * @return the metafile (DeleteMetaFile it), or NULL
 */
HMETAFILE re_obj_metafile(REOBJ *o)
{
    HDC dc = CreateMetaFileA(0);
    RECT r;
    if (!dc)
        return 0;
    SetWindowOrgEx(dc, 0, 0, 0);
    SetWindowExtEx(dc, o->size.cx, o->size.cy, 0);
    r.left = r.top = 0;
    r.right = o->size.cx;
    r.bottom = o->size.cy;
    draw_(o, dc, &r, TRUE);
    return CloseMetaFile(dc);
}
