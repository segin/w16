/*
 * olecli32.c - w16's OLECLI32.DLL for its own Win32s (ARCHITECTURE.md
 * 12.23a): the OLE 1 client library over Windows 3.1's OLECLI.DLL.
 *
 * Three kinds of object cross between the two:
 *   - an OLE object (LPOLEOBJECT) is OLECLI's 16:16 one; the program gets
 *     a proxy {Win32 vtable, the 16-bit object}, one per 16-bit object,
 *     made the first time OLECLI hands it over (a creation, a callback,
 *     OleEnumObjects, OleQueryProtocol). The vtable's methods are the
 *     Ole* functions (and, for those with none, the 16-bit object's own
 *     methods). A pointer that is not a proxy: OLE_ERROR_OBJECT, as
 *     Win32s answers a null one (W32ALL on 3.1).
 *   - the program's OLECLIENT: OLECLI gets a 16-bit one {vtable with a
 *     callback stub}, one per Win32 client, whose CallBack calls the
 *     program's with the object's proxy.
 *   - the program's OLESTREAM: a 16-bit one for the call that uses it
 *     (OleLoadFromStream, OleSaveToStream), Get and Put going to the
 *     program's with the buffer's flat address.
 * Data handles are converted between KERNEL32's global memory and 16-bit
 * global memory as USER32's clipboard converts them (thunk32.c's
 * t32_data16/t32_data32: memory formats copied, METAFILEPICT converted,
 * GDI handles as they are).
 */
#include "../common/thunk32.h"

u32 __stdcall GlobalAlloc(u32, u32);
void *__stdcall GlobalLock(u32);
u32 __stdcall GlobalUnlock(u32);
u32 __stdcall GlobalSize(u32);
u32 __stdcall GlobalFree(u32);
void __stdcall SetLastError(u32);

#define OLE_ERROR_OBJECT   13u
#define OLE_ERROR_GENERIC  19u
#define OLE_ERROR_ADDRESS  16u

static u32 oc(const char *name, u32 *cache)
{
    return t32_procc("OLECLI", name, cache);
}


/* ---- objects ---- */

typedef void (*FP)(void);

typedef struct OBJ {
    const FP *vtbl;
    u32 o16;
    u32 data;                           /* the last OleGetData copy (the object's) */
    struct OBJ *next;
} OBJ;

static OBJ *objs;
static const FP vtbl32[39];

static OBJ *obj32(u32 o16)
{
    OBJ *o;
    if (!(o16 >> 16))
        return 0;
    for (o = objs; o; o = o->next)
        if (o->o16 == o16)
            return o;
    o = (OBJ *)t32_alloc(sizeof *o);
    if (!o)
        return 0;
    o->vtbl = vtbl32;
    o->o16 = o16;
    o->next = objs;
    objs = o;
    return o;
}

/* a program's object pointer: a proxy's 16-bit object, or 0 */
static u32 o16(const void *p)
{
    OBJ *o;
    for (o = objs; o; o = o->next)
        if ((const void *)o == p)
            return o->o16;
    return 0;
}

static void obj_drop(u32 o16v)
{
    OBJ **pp, *o;
    for (pp = &objs; (o = *pp) != 0; pp = &o->next)
        if (o->o16 == o16v) {
            *pp = o->next;
            if (o->data)
                GlobalFree(o->data);
            t32_mfree(o);
            return;
        }
}

/* ---- clients ---- */

typedef struct CLI {
    u32 vtbl16;                         /* (16-bit OLECLIENT: lpvtbl) */
    u32 cb16;                           /* (its OLECLIENTVTBL: CallBack) */
    u32 c32;
    u32 p16;
    struct CLI *next;
} CLI;

static CLI *clis;

typedef u32 (__stdcall *CLIENTCB)(u32, u32, u32);

/* the 16-bit CallBack(LPOLECLIENT, OLE_NOTIFICATION, LPOLEOBJECT) */
static u32 __stdcall client_in(u32 chi, u32 clo, u32 notif, u32 ohi, u32 olo)
{
    CLI *c = (CLI *)t32_flat((chi << 16) | clo);
    u32 vt;
    if (!c || !c->c32)
        return 0;
    vt = *(u32 *)c->c32;
    return ((CLIENTCB)*(u32 *)vt)(c->c32, (u32)(s32)(s16)notif,
                                  (u32)obj32((ohi << 16) | olo)) & 0xFFFFu;
}

static u32 cli16(u32 c32)
{
    static u32 stub;
    CLI *c;
    if (!c32)
        return 0;
    for (c = clis; c; c = c->next)
        if (c->c32 == c32)
            return c->p16;
    if (!stub)
        stub = t32_cb((u32)client_in, 5, T32_CB_WORDS);
    c = (CLI *)t32_alloc(sizeof *c);
    if (!c)
        return 0;
    c->p16 = t32_ptr(c, sizeof *c);
    c->vtbl16 = c->p16 + 4;             /* (the same selector: cb16 is 4 bytes on) */
    c->cb16 = stub;
    c->c32 = c32;
    c->next = clis;
    clis = c;
    return c->p16;
}

/* ---- streams ---- */

typedef struct {
    u32 vtbl16;
    u32 get16, put16;
    u32 s32;
} STM;

typedef u32 (__stdcall *STMIO)(u32, void *, u32);

static u32 stm_io(u32 shi, u32 slo, u32 bhi, u32 blo, u32 nhi, u32 nlo, int put)
{
    STM *s = (STM *)t32_flat((shi << 16) | slo);
    u32 vt;
    if (!s || !s->s32)
        return 0;
    vt = *(u32 *)s->s32;
    return ((STMIO)((u32 *)vt)[put])(s->s32, (void *)t32_flat((bhi << 16) | blo),
                                     (nhi << 16) | nlo);
}

static u32 __stdcall get_in(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f) { return stm_io(a, b, c, d, e, f, 0); }
static u32 __stdcall put_in(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f) { return stm_io(a, b, c, d, e, f, 1); }

static u32 stm16(STM *s, u32 s32)
{
    static u32 g, p;
    u32 p16;
    if (!s32)
        return 0;
    if (!g) {
        g = t32_cb((u32)get_in, 6, T32_CB_WORDS);
        p = t32_cb((u32)put_in, 6, T32_CB_WORDS);
    }
    p16 = t32_ptr(s, sizeof *s);
    s->vtbl16 = p16 + 4;
    s->get16 = g;
    s->put16 = p;
    s->s32 = s32;
    return p16;
}

/* ---- calls ---- */

static u32 st(u32 r)
{
    return r & 0xFFFFu;                 /* OLESTATUS: an int */
}

/* f(LPOLEOBJECT) */
static u32 obj_only(const char *name, u32 *cache, const void *obj)
{
    T16ARGS a;
    u32 o = o16(obj);
    if (!o)
        return OLE_ERROR_OBJECT;
    a.n = 0;
    t32_d(&a, o);
    return st(t32_call(oc(name, cache), &a));
}

/* f(LPOLEOBJECT, WORD) */
static u32 obj_w(const char *name, u32 *cache, const void *obj, u32 w)
{
    T16ARGS a;
    u32 o = o16(obj);
    if (!o)
        return OLE_ERROR_OBJECT;
    a.n = 0;
    t32_d(&a, o);
    t32_w(&a, w);
    return st(t32_call(oc(name, cache), &a));
}

/* f(LHCLIENTDOC) */
static u32 doc_only(const char *name, u32 *cache, u32 doc)
{
    T16ARGS a;
    a.n = 0;
    t32_d(&a, doc);
    return st(t32_call(oc(name, cache), &a));
}

/* a new object through an LPOLEOBJECT FAR * */
static u32 out_obj(u32 r, u32 o, void **out)
{
    if (out)
        *out = o ? (void *)obj32(o) : 0;
    return st(r);
}

u32 __stdcall OleDelete(void *obj)
{
    static u32 f;
    u32 o = o16(obj), r = obj_only("OLEDELETE", &f, obj);
    if (o && (r == 0 || r == 1))        /* OLE_OK, OLE_WAIT_FOR_RELEASE */
        obj_drop(o);
    return r;
}

u32 __stdcall OleRelease(void *obj)
{
    static u32 f;
    u32 o = o16(obj), r = obj_only("OLERELEASE", &f, obj);
    if (o && (r == 0 || r == 1))
        obj_drop(o);
    return r;
}

u32 __stdcall OleClose(void *obj) { static u32 f; return obj_only("OLECLOSE", &f, obj); }
u32 __stdcall OleCopyToClipboard(void *obj) { static u32 f; return obj_only("OLECOPYTOCLIPBOARD", &f, obj); }
u32 __stdcall OleUpdate(void *obj) { static u32 f; return obj_only("OLEUPDATE", &f, obj); }
u32 __stdcall OleReconnect(void *obj) { static u32 f; return obj_only("OLERECONNECT", &f, obj); }
u32 __stdcall OleQueryOpen(void *obj) { static u32 f; return obj_only("OLEQUERYOPEN", &f, obj); }
u32 __stdcall OleQueryOutOfDate(void *obj) { static u32 f; return obj_only("OLEQUERYOUTOFDATE", &f, obj); }
u32 __stdcall OleQueryReleaseStatus(void *obj) { static u32 f; return obj_only("OLEQUERYRELEASESTATUS", &f, obj); }
u32 __stdcall OleQueryReleaseError(void *obj) { static u32 f; return obj_only("OLEQUERYRELEASEERROR", &f, obj); }
u32 __stdcall OleQueryReleaseMethod(void *obj) { static u32 f; return obj_only("OLEQUERYRELEASEMETHOD", &f, obj); }
u32 __stdcall OleRequestData(void *obj, u32 cf) { static u32 f; return obj_w("OLEREQUESTDATA", &f, obj, cf); }
u32 __stdcall OleSetLinkUpdateOptions(void *obj, u32 opt) { static u32 f; return obj_w("OLESETLINKUPDATEOPTIONS", &f, obj, opt); }

u32 __stdcall OleEnumFormats(void *obj, u32 cf)
{
    static u32 f;
    if (!o16(obj))
        return 0;                       /* (a format: none) */
    return obj_w("OLEENUMFORMATS", &f, obj, cf);
}

u32 __stdcall OleRevertClientDoc(u32 doc) { static u32 f; return doc_only("OLEREVERTCLIENTDOC", &f, doc); }
u32 __stdcall OleRevokeClientDoc(u32 doc) { static u32 f; return doc_only("OLEREVOKECLIENTDOC", &f, doc); }
u32 __stdcall OleSavedClientDoc(u32 doc) { static u32 f; return doc_only("OLESAVEDCLIENTDOC", &f, doc); }
u32 __stdcall OleUnlockServer(u32 srv) { static u32 f; return doc_only("OLEUNLOCKSERVER", &f, srv); }

u32 __stdcall OleQueryClientVersion(void)
{
    static u32 f;
    T16ARGS a;
    a.n = 0;
    return t32_call(oc("OLEQUERYCLIENTVERSION", &f), &a);
}

u32 __stdcall OleIsDcMeta(u32 hdc)
{
    static u32 f;
    T16ARGS a;
    a.n = 0;
    t32_w(&a, hdc);
    return st(t32_call(oc("OLEISDCMETA", &f), &a));
}

u32 __stdcall OleActivate(void *obj, u32 verb, u32 show, u32 focus, u32 hwnd, const void *rc)
{
    static u32 f;
    T16ARGS a;
    RECT16 r;
    u32 o = o16(obj), pr = 0, ret;
    if (!o)
        return OLE_ERROR_OBJECT;
    if (rc) {
        t32_rect_in(&r, (u32)rc);
        pr = t32_ptr(&r, sizeof r);
    }
    a.n = 0;
    t32_d(&a, o);
    t32_w(&a, verb);
    t32_w(&a, show);
    t32_w(&a, focus);
    t32_w(&a, hwnd);
    t32_d(&a, pr);
    ret = t32_call(oc("OLEACTIVATE", &f), &a);
    t32_free(pr);
    return st(ret);
}

u32 __stdcall OleSetBounds(void *obj, const void *rc)
{
    static u32 f;
    T16ARGS a;
    RECT16 r;
    u32 o = o16(obj), pr = 0, ret;
    if (!o)
        return OLE_ERROR_OBJECT;
    if (rc) {
        t32_rect_in(&r, (u32)rc);
        pr = t32_ptr(&r, sizeof r);
    }
    a.n = 0;
    t32_d(&a, o);
    t32_d(&a, pr);
    ret = t32_call(oc("OLESETBOUNDS", &f), &a);
    t32_free(pr);
    return st(ret);
}

u32 __stdcall OleQueryBounds(void *obj, void *rc)
{
    static u32 f;
    T16ARGS a;
    RECT16 r;
    u32 o = o16(obj), pr, ret;
    if (!o)
        return OLE_ERROR_OBJECT;
    t32_zero(&r, sizeof r);
    pr = t32_ptr(&r, sizeof r);
    a.n = 0;
    t32_d(&a, o);
    t32_d(&a, rc ? pr : 0);
    ret = t32_call(oc("OLEQUERYBOUNDS", &f), &a);
    t32_free(pr);
    if (rc)
        t32_rect_out((u32)rc, &r);
    return st(ret);
}

u32 __stdcall OleDraw(void *obj, u32 hdc, const void *rc, const void *wrc, u32 hfmt)
{
    static u32 f;
    T16ARGS a;
    RECT16 r, w;
    u32 o = o16(obj), pr = 0, pw = 0, ret;
    if (!o)
        return OLE_ERROR_OBJECT;
    if (rc) {
        t32_rect_in(&r, (u32)rc);
        pr = t32_ptr(&r, sizeof r);
    }
    if (wrc) {
        t32_rect_in(&w, (u32)wrc);
        pw = t32_ptr(&w, sizeof w);
    }
    a.n = 0;
    t32_d(&a, o);
    t32_w(&a, hdc);
    t32_d(&a, pr);
    t32_d(&a, pw);
    t32_w(&a, hfmt);
    ret = t32_call(oc("OLEDRAW", &f), &a);
    t32_free(pr);
    t32_free(pw);
    return st(ret);
}

/* f(LPOLEOBJECT, LPSTR) */
static u32 obj_str(const char *name, u32 *cache, const void *obj, const char *s)
{
    T16ARGS a;
    u32 o = o16(obj), p, r;
    if (!o)
        return OLE_ERROR_OBJECT;
    p = t32_str(s);
    a.n = 0;
    t32_d(&a, o);
    t32_d(&a, p);
    r = t32_call(oc(name, cache), &a);
    t32_unstr(p, s);
    return st(r);
}

u32 __stdcall OleRename(void *obj, const char *s) { static u32 f; return obj_str("OLERENAME", &f, obj, s); }

u32 __stdcall OleSetHostNames(void *obj, const char *app, const char *name)
{
    static u32 f;
    T16ARGS a;
    u32 o = o16(obj), p1, p2, r;
    if (!o)
        return OLE_ERROR_OBJECT;
    p1 = t32_str(app);
    p2 = t32_str(name);
    a.n = 0;
    t32_d(&a, o);
    t32_d(&a, p1);
    t32_d(&a, p2);
    r = t32_call(oc("OLESETHOSTNAMES", &f), &a);
    t32_unstr(p1, app);
    t32_unstr(p2, name);
    return st(r);
}

u32 __stdcall OleRenameClientDoc(u32 doc, const char *s)
{
    static u32 f;
    T16ARGS a;
    u32 p = t32_str(s), r;
    a.n = 0;
    t32_d(&a, doc);
    t32_d(&a, p);
    r = t32_call(oc("OLERENAMECLIENTDOC", &f), &a);
    t32_unstr(p, s);
    return st(r);
}

u32 __stdcall OleQueryName(void *obj, char *buf, u32 *n)
{
    static u32 f;
    T16ARGS a;
    u16 n16;
    u32 o = o16(obj), pb, pn, r;
    if (!o)
        return OLE_ERROR_OBJECT;
    if (!buf || !n)
        return OLE_ERROR_ADDRESS;
    n16 = (u16)(*n > 0xFFFFu ? 0xFFFFu : *n);
    pb = t32_ptr(buf, n16 ? n16 : 1);
    pn = t32_ptr(&n16, 2);
    a.n = 0;
    t32_d(&a, o);
    t32_d(&a, pb);
    t32_d(&a, pn);
    r = t32_call(oc("OLEQUERYNAME", &f), &a);
    t32_free(pb);
    t32_free(pn);
    *n = n16;
    return st(r);
}

/* f(LPOLEOBJECT, x FAR *): a dword (or word) result */
static u32 obj_out(const char *name, u32 *cache, const void *obj, void *out, int dw)
{
    T16ARGS a;
    u32 v = 0, o = o16(obj), p, r;
    if (!o)
        return OLE_ERROR_OBJECT;
    p = t32_ptr(&v, 4);
    a.n = 0;
    t32_d(&a, o);
    t32_d(&a, out ? p : 0);
    r = t32_call(oc(name, cache), &a);
    t32_free(p);
    if (out)
        *(u32 *)out = dw ? v : (u32)(s32)(s16)v;
    return st(r);
}

u32 __stdcall OleQueryType(void *obj, s32 *t) { static u32 f; return obj_out("OLEQUERYTYPE", &f, obj, t, 1); }
u32 __stdcall OleQuerySize(void *obj, u32 *n) { static u32 f; return obj_out("OLEQUERYSIZE", &f, obj, n, 1); }
u32 __stdcall OleGetLinkUpdateOptions(void *obj, u32 *opt) { static u32 f; return obj_out("OLEGETLINKUPDATEOPTIONS", &f, obj, opt, 0); }
u32 __stdcall OleLockServer(void *obj, u32 *srv) { static u32 f; return obj_out("OLELOCKSERVER", &f, obj, srv, 1); }

void *__stdcall OleQueryProtocol(void *obj, const char *prot)
{
    static u32 f;
    T16ARGS a;
    u32 o = o16(obj), p, r;
    if (!o)
        return 0;
    p = t32_str(prot);
    a.n = 0;
    t32_d(&a, o);
    t32_d(&a, p);
    r = t32_call(oc("OLEQUERYPROTOCOL", &f), &a);
    t32_unstr(p, prot);
    return r ? (void *)obj32(r) : 0;
}

u32 __stdcall OleEqual(void *o1, void *o2)
{
    static u32 f;
    T16ARGS a;
    u32 p1 = o16(o1), p2 = o16(o2);
    if (!p1 || !p2)
        return OLE_ERROR_OBJECT;
    a.n = 0;
    t32_d(&a, p1);
    t32_d(&a, p2);
    return st(t32_call(oc("OLEEQUAL", &f), &a));
}

u32 __stdcall OleGetData(void *obj, u32 cf, u32 *h)
{
    static u32 f;
    T16ARGS a;
    u16 h16 = 0;
    u32 o = o16(obj), p, r;
    OBJ *ob = (OBJ *)obj;
    if (!o)
        return OLE_ERROR_OBJECT;
    p = t32_ptr(&h16, 2);
    a.n = 0;
    t32_d(&a, o);
    t32_w(&a, cf);
    t32_d(&a, h ? p : 0);
    r = st(t32_call(oc("OLEGETDATA", &f), &a));
    t32_free(p);
    if (!h)
        return r;
    if (h16 && t32_data_copied(cf)) {
        /* the copy is the object's, as the handle OLECLI gives is: kept
           until the next OleGetData or the object goes */
        if (ob->data)
            GlobalFree(ob->data);
        ob->data = t32_data32(cf, h16);
        *h = ob->data;
    } else
        *h = h16;
    return r;
}

u32 __stdcall OleSetData(void *obj, u32 cf, u32 h)
{
    static u32 f;
    T16ARGS a;
    u32 o = o16(obj), h16, r;
    if (!o) {
        SetLastError(0x57);             /* (3.1's Win32s) */
        return OLE_ERROR_OBJECT;
    }
    h16 = t32_data16(cf, h);
    a.n = 0;
    t32_d(&a, o);
    t32_w(&a, cf);
    t32_w(&a, h16);
    r = st(t32_call(oc("OLESETDATA", &f), &a));
    if (h && t32_data_copied(cf) && (r == 0 || r == 1))
        GlobalFree(h);                  /* (the object owns the data now: its 16-bit copy) */
    return r;
}

/* f(LPOLEOBJECT, HGLOBAL, ...): a block the 16-bit side keeps */
u32 __stdcall OleSetTargetDevice(void *obj, u32 h)
{
    static u32 f;
    T16ARGS a;
    u32 o = o16(obj);
    if (!o)
        return OLE_ERROR_OBJECT;
    a.n = 0;
    t32_d(&a, o);
    t32_w(&a, t32_g16_from32(h));
    return st(t32_call(oc("OLESETTARGETDEVICE", &f), &a));
}

u32 __stdcall OleExecute(void *obj, u32 h, u32 reserved)
{
    static u32 f;
    T16ARGS a;
    u32 o = o16(obj);
    if (!o)
        return OLE_ERROR_OBJECT;
    a.n = 0;
    t32_d(&a, o);
    t32_w(&a, t32_g16_from32(h));
    t32_w(&a, reserved);
    return st(t32_call(oc("OLEEXECUTE", &f), &a));
}

u32 __stdcall OleSetColorScheme(void *obj, const u16 *pal)
{
    static u32 f;
    T16ARGS a;
    u32 o = o16(obj), p = 0, r;
    if (!o)
        return OLE_ERROR_OBJECT;
    if (pal)                            /* LOGPALETTE: the same in 16 bits */
        p = t32_ptr(pal, 4u + 4u * pal[1]);
    a.n = 0;
    t32_d(&a, o);
    t32_d(&a, p);
    r = t32_call(oc("OLESETCOLORSCHEME", &f), &a);
    t32_free(p);
    return st(r);
}

u32 __stdcall OleEnumObjects(u32 doc, void **obj)
{
    static u32 f;
    T16ARGS a;
    u32 v, p, r;
    if (!obj)
        return OLE_ERROR_ADDRESS;
    v = *obj ? o16(*obj) : 0;
    p = t32_ptr(&v, 4);
    a.n = 0;
    t32_d(&a, doc);
    t32_d(&a, p);
    r = t32_call(oc("OLEENUMOBJECTS", &f), &a);
    t32_free(p);
    *obj = v ? (void *)obj32(v) : 0;
    return st(r);
}

u32 __stdcall OleRegisterClientDoc(const char *cls, const char *doc, s32 reserved, u32 *h)
{
    static u32 f;
    T16ARGS a;
    u32 v = 0, p1 = t32_str(cls), p2 = t32_str(doc), pv = t32_ptr(&v, 4), r;
    a.n = 0;
    t32_d(&a, p1);
    t32_d(&a, p2);
    t32_d(&a, reserved);
    t32_d(&a, h ? pv : 0);
    r = t32_call(oc("OLEREGISTERCLIENTDOC", &f), &a);
    t32_unstr(p1, cls);
    t32_unstr(p2, doc);
    t32_free(pv);
    if (h)
        *h = v;
    return st(r);
}

u32 __stdcall OleQueryCreateFromClip(const char *prot, u32 render, u32 cf)
{
    static u32 f;
    T16ARGS a;
    u32 p = t32_str(prot), r;
    a.n = 0;
    t32_d(&a, p);
    t32_w(&a, render);
    t32_w(&a, cf);
    r = t32_call(oc("OLEQUERYCREATEFROMCLIP", &f), &a);
    t32_unstr(p, prot);
    return st(r);
}

u32 __stdcall OleQueryLinkFromClip(const char *prot, u32 render, u32 cf)
{
    static u32 f;
    T16ARGS a;
    u32 p = t32_str(prot), r;
    a.n = 0;
    t32_d(&a, p);
    t32_w(&a, render);
    t32_w(&a, cf);
    r = t32_call(oc("OLEQUERYLINKFROMCLIP", &f), &a);
    t32_unstr(p, prot);
    return st(r);
}

/* the creations: strings, the client, the document, the new object */
#define NS 5
typedef struct {
    T16ARGS a;
    u32 s[NS];
    const char *src[NS];
    u32 ns;
    u32 out, pout;
} CALL;

static void c_init(CALL *c)
{
    c->a.n = 0;
    c->ns = 0;
    c->out = 0;
    c->pout = t32_ptr(&c->out, 4);
}

static void c_str(CALL *c, const char *s)
{
    u32 p = t32_str(s);
    c->s[c->ns] = p;
    c->src[c->ns++] = s;
    t32_d(&c->a, p);
}

static u32 c_done(CALL *c, const char *name, u32 *cache, void **out)
{
    u32 r = t32_call(oc(name, cache), &c->a), i;
    for (i = 0; i < c->ns; i++)
        t32_unstr(c->s[i], c->src[i]);
    t32_free(c->pout);
    return out_obj(r, c->out, out);
}

u32 __stdcall OleCreate(const char *prot, u32 client, const char *cls, u32 doc,
                        const char *name, void **out, u32 render, u32 cf)
{
    static u32 f;
    CALL c;
    c_init(&c);
    c_str(&c, prot);
    t32_d(&c.a, cli16(client));
    c_str(&c, cls);
    t32_d(&c.a, doc);
    c_str(&c, name);
    t32_d(&c.a, out ? c.pout : 0);
    t32_w(&c.a, render);
    t32_w(&c.a, cf);
    return c_done(&c, "OLECREATE", &f, out);
}

u32 __stdcall OleCreateInvisible(const char *prot, u32 client, const char *cls, u32 doc,
                                 const char *name, void **out, u32 render, u32 cf, u32 act)
{
    static u32 f;
    CALL c;
    c_init(&c);
    c_str(&c, prot);
    t32_d(&c.a, cli16(client));
    c_str(&c, cls);
    t32_d(&c.a, doc);
    c_str(&c, name);
    t32_d(&c.a, out ? c.pout : 0);
    t32_w(&c.a, render);
    t32_w(&c.a, cf);
    t32_w(&c.a, act);
    return c_done(&c, "OLECREATEINVISIBLE", &f, out);
}

u32 __stdcall OleCreateFromTemplate(const char *prot, u32 client, const char *tmpl, u32 doc,
                                    const char *name, void **out, u32 render, u32 cf)
{
    static u32 f;
    CALL c;
    c_init(&c);
    c_str(&c, prot);
    t32_d(&c.a, cli16(client));
    c_str(&c, tmpl);
    t32_d(&c.a, doc);
    c_str(&c, name);
    t32_d(&c.a, out ? c.pout : 0);
    t32_w(&c.a, render);
    t32_w(&c.a, cf);
    return c_done(&c, "OLECREATEFROMTEMPLATE", &f, out);
}

static u32 from_clip(const char *fn, u32 *cache, const char *prot, u32 client, u32 doc,
                     const char *name, void **out, u32 render, u32 cf)
{
    CALL c;
    c_init(&c);
    c_str(&c, prot);
    t32_d(&c.a, cli16(client));
    t32_d(&c.a, doc);
    c_str(&c, name);
    t32_d(&c.a, out ? c.pout : 0);
    t32_w(&c.a, render);
    t32_w(&c.a, cf);
    return c_done(&c, fn, cache, out);
}

u32 __stdcall OleCreateFromClip(const char *prot, u32 client, u32 doc, const char *name,
                                void **out, u32 render, u32 cf)
{
    static u32 f;
    return from_clip("OLECREATEFROMCLIP", &f, prot, client, doc, name, out, render, cf);
}

u32 __stdcall OleCreateLinkFromClip(const char *prot, u32 client, u32 doc, const char *name,
                                    void **out, u32 render, u32 cf)
{
    static u32 f;
    return from_clip("OLECREATELINKFROMCLIP", &f, prot, client, doc, name, out, render, cf);
}

u32 __stdcall OleCreateFromFile(const char *prot, u32 client, const char *cls, const char *file,
                                u32 doc, const char *name, void **out, u32 render, u32 cf)
{
    static u32 f;
    CALL c;
    c_init(&c);
    c_str(&c, prot);
    t32_d(&c.a, cli16(client));
    c_str(&c, cls);
    c_str(&c, file);
    t32_d(&c.a, doc);
    c_str(&c, name);
    t32_d(&c.a, out ? c.pout : 0);
    t32_w(&c.a, render);
    t32_w(&c.a, cf);
    return c_done(&c, "OLECREATEFROMFILE", &f, out);
}

u32 __stdcall OleCreateLinkFromFile(const char *prot, u32 client, const char *cls, const char *file,
                                    const char *item, u32 doc, const char *name, void **out,
                                    u32 render, u32 cf)
{
    static u32 f;
    CALL c;
    c_init(&c);
    c_str(&c, prot);
    t32_d(&c.a, cli16(client));
    c_str(&c, cls);
    c_str(&c, file);
    c_str(&c, item);
    t32_d(&c.a, doc);
    c_str(&c, name);
    t32_d(&c.a, out ? c.pout : 0);
    t32_w(&c.a, render);
    t32_w(&c.a, cf);
    return c_done(&c, "OLECREATELINKFROMFILE", &f, out);
}

u32 __stdcall OleClone(void *obj, u32 client, u32 doc, const char *name, void **out)
{
    static u32 f;
    CALL c;
    u32 o = o16(obj);
    if (!o)
        return OLE_ERROR_OBJECT;
    c_init(&c);
    t32_d(&c.a, o);
    t32_d(&c.a, cli16(client));
    t32_d(&c.a, doc);
    c_str(&c, name);
    t32_d(&c.a, out ? c.pout : 0);
    return c_done(&c, "OLECLONE", &f, out);
}

static u32 obj_prot(const char *fn, u32 *cache, void *obj, const char *prot, u32 client,
                    u32 doc, const char *name, void **out)
{
    CALL c;
    u32 o = o16(obj);
    if (!o)
        return OLE_ERROR_OBJECT;
    c_init(&c);
    t32_d(&c.a, o);
    c_str(&c, prot);
    t32_d(&c.a, cli16(client));
    t32_d(&c.a, doc);
    c_str(&c, name);
    t32_d(&c.a, out ? c.pout : 0);
    return c_done(&c, fn, cache, out);
}

u32 __stdcall OleCopyFromLink(void *obj, const char *prot, u32 client, u32 doc,
                              const char *name, void **out)
{
    static u32 f;
    return obj_prot("OLECOPYFROMLINK", &f, obj, prot, client, doc, name, out);
}

u32 __stdcall OleObjectConvert(void *obj, const char *prot, u32 client, u32 doc,
                               const char *name, void **out)
{
    static u32 f;
    return obj_prot("OLEOBJECTCONVERT", &f, obj, prot, client, doc, name, out);
}

u32 __stdcall OleLoadFromStream(u32 stream, const char *prot, u32 client, u32 doc,
                                const char *name, void **out)
{
    static u32 f;
    STM s;
    CALL c;
    u32 ps, r;
    if (!stream)
        return 5;                       /* OLE_ERROR_STREAM */
    ps = stm16(&s, stream);
    c_init(&c);
    t32_d(&c.a, ps);
    c_str(&c, prot);
    t32_d(&c.a, cli16(client));
    t32_d(&c.a, doc);
    c_str(&c, name);
    t32_d(&c.a, out ? c.pout : 0);
    r = c_done(&c, "OLELOADFROMSTREAM", &f, out);
    t32_free(ps);
    return r;
}

u32 __stdcall OleSaveToStream(void *obj, u32 stream)
{
    static u32 f;
    T16ARGS a;
    STM s;
    u32 o = o16(obj), ps, r;
    if (!o) {
        SetLastError(0x57);             /* (3.1's Win32s) */
        return OLE_ERROR_OBJECT;
    }
    if (!stream)
        return 5;                       /* OLE_ERROR_STREAM */
    ps = stm16(&s, stream);
    a.n = 0;
    t32_d(&a, o);
    t32_d(&a, ps);
    r = t32_call(oc("OLESAVETOSTREAM", &f), &a);
    t32_free(ps);
    return st(r);
}

/* ---- the proxies' vtable: the Ole* functions; the methods with no
   function of their own call the 16-bit object's ---- */

static u32 vcall(u32 o, u32 slot, T16ARGS *a)
{
    u32 vt = *(u32 *)t32_flat(o);
    return t32_call(((u32 *)t32_flat(vt))[slot], a);
}

static u32 __stdcall m_show(void *obj, u32 show)
{
    T16ARGS a;
    u32 o = o16(obj);
    if (!o)
        return OLE_ERROR_OBJECT;
    a.n = 0;
    t32_d(&a, o);
    t32_w(&a, show);
    return st(vcall(o, 2, &a));
}

static u32 __stdcall m_doverb(void *obj, u32 verb, u32 show, u32 focus)
{
    T16ARGS a;
    u32 o = o16(obj);
    if (!o)
        return OLE_ERROR_OBJECT;
    a.n = 0;
    t32_d(&a, o);
    t32_w(&a, verb);
    t32_w(&a, show);
    t32_w(&a, focus);
    return st(vcall(o, 3, &a));
}

static u32 __stdcall m_copyfromlink(void *obj, u32 client, u32 doc, const char *name, void **out)
{
    CALL c;
    u32 o = o16(obj), r, i;
    if (!o)
        return OLE_ERROR_OBJECT;
    c_init(&c);
    t32_d(&c.a, o);
    t32_d(&c.a, cli16(client));
    t32_d(&c.a, doc);
    c_str(&c, name);
    t32_d(&c.a, out ? c.pout : 0);
    r = vcall(o, 14, &c.a);
    for (i = 0; i < c.ns; i++)
        t32_unstr(c.s[i], c.src[i]);
    t32_free(c.pout);
    return out_obj(r, c.out, out);
}

static u32 __stdcall m_objectlong(void *obj, u32 flags, s32 *l)
{
    T16ARGS a;
    u32 v, o = o16(obj), p, r;
    if (!o)
        return OLE_ERROR_OBJECT;
    v = l ? (u32)*l : 0;
    p = t32_ptr(&v, 4);
    a.n = 0;
    t32_d(&a, o);
    t32_w(&a, flags);
    t32_d(&a, l ? p : 0);
    r = vcall(o, 37, &a);
    t32_free(p);
    if (l)
        *l = (s32)v;
    return st(r);
}

static u32 __stdcall m_changedata(void *obj, u32 h, u32 client, u32 b)
{
    (void)obj; (void)h; (void)client; (void)b;
    return OLE_ERROR_GENERIC;           /* (a server's method: not a client object's) */
}

static const FP vtbl32[39] = {
    (FP)OleQueryProtocol, (FP)OleRelease, (FP)m_show, (FP)m_doverb,
    (FP)OleGetData, (FP)OleSetData, (FP)OleSetTargetDevice, (FP)OleSetBounds,
    (FP)OleEnumFormats, (FP)OleSetColorScheme, (FP)OleDelete, (FP)OleSetHostNames,
    (FP)OleSaveToStream, (FP)OleClone, (FP)m_copyfromlink, (FP)OleEqual,
    (FP)OleCopyToClipboard, (FP)OleDraw, (FP)OleActivate, (FP)OleExecute,
    (FP)OleClose, (FP)OleUpdate, (FP)OleReconnect, (FP)OleObjectConvert,
    (FP)OleGetLinkUpdateOptions, (FP)OleSetLinkUpdateOptions, (FP)OleRename, (FP)OleQueryName,
    (FP)OleQueryType, (FP)OleQueryBounds, (FP)OleQuerySize, (FP)OleQueryOpen,
    (FP)OleQueryOutOfDate, (FP)OleQueryReleaseStatus, (FP)OleQueryReleaseError, (FP)OleQueryReleaseMethod,
    (FP)OleRequestData, (FP)m_objectlong, (FP)m_changedata
};

/* ---- the DLL's entry ---- */
u32 __stdcall olecli32_entry(u32 inst, u32 reason, u32 reserved)
{
    (void)inst; (void)reason; (void)reserved;
    return 1;
}
