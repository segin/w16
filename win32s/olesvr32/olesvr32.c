/*
 * olesvr32.c - w16's OLESVR32.DLL for its own Win32s (ARCHITECTURE.md
 * 12.23a): the OLE 1 server library over Windows 3.1's OLESVR.DLL.
 *
 * A server program's own structures (OLESERVER, OLESERVERDOC and its
 * objects' OLEOBJECT) are called by OLESVR through their vtables: each
 * gets a 16-bit twin {16-bit vtable of callback stubs, the Win32 one},
 * one per Win32 structure, whose methods call the program's with their
 * arguments made Win32 (strings' flat addresses, RECTs, data handles
 * through thunk32.c's t32_data32/t32_data16, the twin of a structure the
 * program hands back). The OLECLIENT that OLESVR gives GetObject gets a
 * Win32 twin whose CallBack calls OLESVR's with the object's 16-bit twin;
 * OleRevokeObject takes it back.
 *
 * W32ALL on 3.1 (W32ALL_LIBS=OLESVR32): a server or document handle of 0
 * gives 0 and the last error 57h; OleRevokeObject(0) OLE_ERROR_ADDRESS.
 */
#include "../common/thunk32.h"

u32 __stdcall GlobalFree(u32);
void __stdcall SetLastError(u32);

#define OLE_ERROR_OBJECT   13u
#define OLE_ERROR_ADDRESS  16u
#define OLE_ERROR_GENERIC  19u

static u32 os(const char *name, u32 *cache)
{
    return t32_procc("OLESVR", name, cache);
}

typedef void (*FP)(void);

/* ---- 16-bit twins of the program's structures ---- */

enum { K_SRV, K_DOC, K_OBJ };
#define NSTUB 10

typedef struct TW {
    u32 vtbl16;                         /* (the 16-bit structure: lpvtbl) */
    u32 stub[NSTUB];                    /* (its vtable) */
    u32 p32;
    u32 p16;
    u32 kind;
    struct TW *next;
} TW;

static TW *tws;
static u32 stubs[3][NSTUB];
static void make_stubs(void);

static u32 twin16(u32 p32, u32 kind)
{
    TW *t;
    u32 i;
    if (!p32)
        return 0;
    for (t = tws; t; t = t->next)
        if (t->p32 == p32 && t->kind == kind)
            return t->p16;
    make_stubs();
    t = (TW *)t32_alloc(sizeof *t);
    if (!t)
        return 0;
    t->p16 = t32_ptr(t, sizeof *t);
    t->vtbl16 = t->p16 + 4;
    for (i = 0; i < NSTUB; i++)
        t->stub[i] = stubs[kind][i];
    t->p32 = p32;
    t->kind = kind;
    t->next = tws;
    tws = t;
    return t->p16;
}

/* the Win32 structure of a 16-bit twin, and its method n */
static u32 tw32(u32 hi, u32 lo)
{
    TW *t = (TW *)t32_flat((hi << 16) | lo);
    return t ? t->p32 : 0;
}

static u32 meth(u32 p32, u32 n)
{
    return ((u32 *)*(u32 *)p32)[n];
}

typedef u32 (__stdcall *M1)(u32);
typedef u32 (__stdcall *M2)(u32, u32);
typedef u32 (__stdcall *M3)(u32, u32, u32);
typedef u32 (__stdcall *M4)(u32, u32, u32, u32);
typedef u32 (__stdcall *M5)(u32, u32, u32, u32, u32);
typedef u32 (__stdcall *M6)(u32, u32, u32, u32, u32, u32);

#define FAR16(h, l) (((u32)(h) << 16) | (l))
#define STR(h, l) t32_flat(FAR16(h, l))
#define ST(r) ((r) & 0xFFFFu)

/* an out LPOLESERVERDOC / LPOLEOBJECT FAR *: the twin of what the
   program put there */
static void put_twin(u32 p16, u32 v32, u32 kind)
{
    u32 *d = p16 ? (u32 *)t32_flat(p16) : 0;
    if (d)
        *d = twin16(v32, kind);
}

/* the server: Open, Create, CreateFromTemplate, Edit, Exit, Release,
   Execute */
static u32 __stdcall srv_open(u32 sh, u32 sl, u32 dh, u32 dl, u32 nh, u32 nl, u32 oh, u32 ol)
{
    u32 s = tw32(sh, sl), doc = 0, r;
    r = ((M4)meth(s, 0))(s, FAR16(dh, dl), STR(nh, nl), (u32)&doc);
    put_twin(FAR16(oh, ol), doc, K_DOC);
    return ST(r);
}

static u32 __stdcall srv_create(u32 sh, u32 sl, u32 dh, u32 dl, u32 ch, u32 cl, u32 nh, u32 nl,
                                u32 oh, u32 ol)
{
    u32 s = tw32(sh, sl), doc = 0, r;
    r = ((M5)meth(s, 1))(s, FAR16(dh, dl), STR(ch, cl), STR(nh, nl), (u32)&doc);
    put_twin(FAR16(oh, ol), doc, K_DOC);
    return ST(r);
}

static u32 __stdcall srv_tmpl(u32 sh, u32 sl, u32 dh, u32 dl, u32 ch, u32 cl, u32 nh, u32 nl,
                              u32 th, u32 tl, u32 oh, u32 ol)
{
    u32 s = tw32(sh, sl), doc = 0, r;
    r = ((M6)meth(s, 2))(s, FAR16(dh, dl), STR(ch, cl), STR(nh, nl), STR(th, tl), (u32)&doc);
    put_twin(FAR16(oh, ol), doc, K_DOC);
    return ST(r);
}

static u32 __stdcall srv_edit(u32 sh, u32 sl, u32 dh, u32 dl, u32 ch, u32 cl, u32 nh, u32 nl,
                              u32 oh, u32 ol)
{
    u32 s = tw32(sh, sl), doc = 0, r;
    r = ((M5)meth(s, 3))(s, FAR16(dh, dl), STR(ch, cl), STR(nh, nl), (u32)&doc);
    put_twin(FAR16(oh, ol), doc, K_DOC);
    return ST(r);
}

static u32 __stdcall srv_exit(u32 sh, u32 sl) { u32 s = tw32(sh, sl); return ST(((M1)meth(s, 4))(s)); }
static u32 __stdcall srv_release(u32 sh, u32 sl) { u32 s = tw32(sh, sl); return ST(((M1)meth(s, 5))(s)); }

/* Execute(..., HGLOBAL): the commands' copy, the program's for the call */
static u32 exec32(u32 p32, u32 n, u32 h16)
{
    u32 h = t32_g32_from16(h16), r;
    r = ((M2)meth(p32, n))(p32, h);
    if (h)
        GlobalFree(h);
    return ST(r);
}

static u32 __stdcall srv_execute(u32 sh, u32 sl, u32 h) { return exec32(tw32(sh, sl), 6, h); }

/* the document: Save, Close, SetHostNames, SetDocDimensions, GetObject,
   Release, SetColorScheme, Execute */
static u32 __stdcall doc_save(u32 dh, u32 dl) { u32 d = tw32(dh, dl); return ST(((M1)meth(d, 0))(d)); }
static u32 __stdcall doc_close(u32 dh, u32 dl) { u32 d = tw32(dh, dl); return ST(((M1)meth(d, 1))(d)); }

static u32 __stdcall doc_hostnames(u32 dh, u32 dl, u32 ah, u32 al, u32 bh, u32 bl)
{
    u32 d = tw32(dh, dl);
    return ST(((M3)meth(d, 2))(d, STR(ah, al), STR(bh, bl)));
}

static u32 rect32(u32 p16, s32 *r)
{
    const s16 *s = p16 ? (const s16 *)t32_flat(p16) : 0;
    if (!s)
        return 0;
    r[0] = s[0];
    r[1] = s[1];
    r[2] = s[2];
    r[3] = s[3];
    return (u32)r;
}

static u32 __stdcall doc_dims(u32 dh, u32 dl, u32 rh, u32 rl)
{
    u32 d = tw32(dh, dl);
    s32 r[4];
    return ST(((M2)meth(d, 3))(d, rect32(FAR16(rh, rl), r)));
}

/* OLESVR's 16-bit client, as the program sees it */
typedef struct CL {
    const FP *vtbl;
    u32 c16;
    struct CL *next;
} CL;

static CL *cls;
static const FP cl_vtbl[1];

static u32 cl32(u32 c16)
{
    CL *c;
    if (!c16)
        return 0;
    for (c = cls; c; c = c->next)
        if (c->c16 == c16)
            return (u32)c;
    c = (CL *)t32_alloc(sizeof *c);
    if (!c)
        return 0;
    c->vtbl = cl_vtbl;
    c->c16 = c16;
    c->next = cls;
    cls = c;
    return (u32)c;
}

static u32 cl16(u32 c32)
{
    CL *c;
    for (c = cls; c; c = c->next)
        if ((u32)c == c32)
            return c->c16;
    return 0;
}

/* the program's CallBack(client, notification, object) to OLESVR's */
static u32 __stdcall cl_callback(u32 c32, u32 notif, u32 obj)
{
    T16ARGS a;
    u32 c = cl16(c32), vt;
    if (!c)
        return OLE_ERROR_ADDRESS;
    vt = *(u32 *)t32_flat(c);
    a.n = 0;
    t32_d(&a, c);
    t32_w(&a, notif);
    t32_d(&a, twin16(obj, K_OBJ));
    return (u32)(s32)(s16)t32_call(*(u32 *)t32_flat(vt), &a);
}

static const FP cl_vtbl[1] = { (FP)cl_callback };

static u32 __stdcall doc_getobject(u32 dh, u32 dl, u32 nh, u32 nl, u32 oh, u32 ol, u32 ch, u32 cl)
{
    u32 d = tw32(dh, dl), obj = 0, r;
    r = ((M4)meth(d, 4))(d, STR(nh, nl), (u32)&obj, cl32(FAR16(ch, cl)));
    put_twin(FAR16(oh, ol), obj, K_OBJ);
    return ST(r);
}

static u32 __stdcall doc_release(u32 dh, u32 dl) { u32 d = tw32(dh, dl); return ST(((M1)meth(d, 5))(d)); }

/* LOGPALETTE: the same in 16 bits */
static u32 __stdcall doc_colors(u32 dh, u32 dl, u32 ph, u32 pl)
{
    u32 d = tw32(dh, dl);
    return ST(((M2)meth(d, 6))(d, t32_flat(FAR16(ph, pl))));
}

static u32 __stdcall doc_execute(u32 dh, u32 dl, u32 h) { return exec32(tw32(dh, dl), 7, h); }

/* the object (a server's part of OLEOBJECTVTBL): QueryProtocol, Release,
   Show, DoVerb, GetData, SetData, SetTargetDevice, SetBounds,
   EnumFormats, SetColorScheme */
static u32 __stdcall obj_protocol(u32 oh, u32 ol, u32 ph, u32 pl)
{
    u32 o = tw32(oh, ol), r;
    r = ((M2)meth(o, 0))(o, STR(ph, pl));
    return twin16(r, K_OBJ);
}

static u32 __stdcall obj_release(u32 oh, u32 ol) { u32 o = tw32(oh, ol); return ST(((M1)meth(o, 1))(o)); }
static u32 __stdcall obj_show(u32 oh, u32 ol, u32 f) { u32 o = tw32(oh, ol); return ST(((M2)meth(o, 2))(o, f)); }

static u32 __stdcall obj_doverb(u32 oh, u32 ol, u32 verb, u32 show, u32 focus)
{
    u32 o = tw32(oh, ol);
    return ST(((M4)meth(o, 3))(o, verb, show, focus));
}

/* GetData: the program's handle becomes OLESVR's (which frees it) */
static u32 __stdcall obj_getdata(u32 oh, u32 ol, u32 cf, u32 hh, u32 hl)
{
    u32 o = tw32(oh, ol), h = 0, r, h16;
    u16 *d = (u16 *)t32_flat(FAR16(hh, hl));
    r = ST(((M3)meth(o, 4))(o, cf, (u32)&h));
    h16 = t32_data16(cf, h);
    if (h && t32_data_copied(cf))
        GlobalFree(h);
    if (d)
        *d = (u16)h16;
    return r;
}

/* SetData, SetTargetDevice: OLESVR's handle becomes the program's */
static u32 __stdcall obj_setdata(u32 oh, u32 ol, u32 cf, u32 h16)
{
    u32 o = tw32(oh, ol), h = t32_data32(cf, h16);
    if (h16 && t32_data_copied(cf))
        t32_g16_free(h16);
    return ST(((M3)meth(o, 5))(o, cf, h));
}

static u32 __stdcall obj_target(u32 oh, u32 ol, u32 h16)
{
    u32 o = tw32(oh, ol), h = t32_g32_from16(h16);
    t32_g16_free(h16);
    return ST(((M2)meth(o, 6))(o, h));
}

static u32 __stdcall obj_bounds(u32 oh, u32 ol, u32 rh, u32 rl)
{
    u32 o = tw32(oh, ol);
    s32 r[4];
    return ST(((M2)meth(o, 7))(o, rect32(FAR16(rh, rl), r)));
}

static u32 __stdcall obj_formats(u32 oh, u32 ol, u32 cf) { u32 o = tw32(oh, ol); return ST(((M2)meth(o, 8))(o, cf)); }

static u32 __stdcall obj_colors(u32 oh, u32 ol, u32 ph, u32 pl)
{
    u32 o = tw32(oh, ol);
    return ST(((M2)meth(o, 9))(o, t32_flat(FAR16(ph, pl))));
}

static void make_stubs(void)
{
    static const struct { u32 kind, n; void *fn; u32 words; } t[] = {
        { K_SRV, 0, (void *)srv_open, 8 }, { K_SRV, 1, (void *)srv_create, 10 },
        { K_SRV, 2, (void *)srv_tmpl, 12 }, { K_SRV, 3, (void *)srv_edit, 10 },
        { K_SRV, 4, (void *)srv_exit, 2 }, { K_SRV, 5, (void *)srv_release, 2 },
        { K_SRV, 6, (void *)srv_execute, 3 },
        { K_DOC, 0, (void *)doc_save, 2 }, { K_DOC, 1, (void *)doc_close, 2 },
        { K_DOC, 2, (void *)doc_hostnames, 6 }, { K_DOC, 3, (void *)doc_dims, 4 },
        { K_DOC, 4, (void *)doc_getobject, 8 }, { K_DOC, 5, (void *)doc_release, 2 },
        { K_DOC, 6, (void *)doc_colors, 4 }, { K_DOC, 7, (void *)doc_execute, 3 },
        { K_OBJ, 0, (void *)obj_protocol, 4 }, { K_OBJ, 1, (void *)obj_release, 2 },
        { K_OBJ, 2, (void *)obj_show, 3 }, { K_OBJ, 3, (void *)obj_doverb, 5 },
        { K_OBJ, 4, (void *)obj_getdata, 5 }, { K_OBJ, 5, (void *)obj_setdata, 4 },
        { K_OBJ, 6, (void *)obj_target, 3 }, { K_OBJ, 7, (void *)obj_bounds, 4 },
        { K_OBJ, 8, (void *)obj_formats, 3 }, { K_OBJ, 9, (void *)obj_colors, 4 },
    };
    static int done;
    u32 i;
    if (done)
        return;
    for (i = 0; i < sizeof t / sizeof t[0]; i++)
        stubs[t[i].kind][t[i].n] = t32_cb((u32)t[i].fn, t[i].words, T32_CB_WORDS);
    done = 1;
}

/* ---- the functions ---- */

/* f(LHSERVER or LHSERVERDOC): 0 fails with 57h (3.1's Win32s) */
static u32 handle_only(const char *name, u32 *cache, u32 h)
{
    T16ARGS a;
    if (!h) {
        SetLastError(0x57);
        return 0;
    }
    a.n = 0;
    t32_d(&a, h);
    return ST(t32_call(os(name, cache), &a));
}

u32 __stdcall OleBlockServer(u32 h) { static u32 f; return handle_only("OLEBLOCKSERVER", &f, h); }
u32 __stdcall OleRevokeServer(u32 h) { static u32 f; return handle_only("OLEREVOKESERVER", &f, h); }
u32 __stdcall OleRevertServerDoc(u32 h) { static u32 f; return handle_only("OLEREVERTSERVERDOC", &f, h); }
u32 __stdcall OleRevokeServerDoc(u32 h) { static u32 f; return handle_only("OLEREVOKESERVERDOC", &f, h); }
u32 __stdcall OleSavedServerDoc(u32 h) { static u32 f; return handle_only("OLESAVEDSERVERDOC", &f, h); }

u32 __stdcall OleQueryServerVersion(void)
{
    static u32 f;
    T16ARGS a;
    a.n = 0;
    return t32_call(os("OLEQUERYSERVERVERSION", &f), &a);
}

u32 __stdcall OleUnblockServer(u32 h, u32 *req)
{
    static u32 f;
    T16ARGS a;
    u16 v = 0;
    u32 p, r;
    if (!h) {
        SetLastError(0x57);
        return 0;
    }
    p = t32_ptr(&v, 2);
    a.n = 0;
    t32_d(&a, h);
    t32_d(&a, req ? p : 0);
    r = t32_call(os("OLEUNBLOCKSERVER", &f), &a);
    t32_free(p);
    if (req)
        *req = v;
    return ST(r);
}

u32 __stdcall OleRenameServerDoc(u32 h, const char *name)
{
    static u32 f;
    T16ARGS a;
    u32 p, r;
    if (!h) {
        SetLastError(0x57);
        return 0;
    }
    p = t32_str(name);
    a.n = 0;
    t32_d(&a, h);
    t32_d(&a, p);
    r = t32_call(os("OLERENAMESERVERDOC", &f), &a);
    t32_unstr(p, name);
    return ST(r);
}

u32 __stdcall OleRevokeObject(u32 client)
{
    static u32 f;
    T16ARGS a;
    u32 c = cl16(client);
    if (!c)
        return OLE_ERROR_ADDRESS;       /* (3.1's Win32s, a client of 0) */
    a.n = 0;
    t32_d(&a, c);
    return ST(t32_call(os("OLEREVOKEOBJECT", &f), &a));
}

u32 __stdcall OleRegisterServer(const char *cls, u32 srv, u32 *out, u32 inst, u32 use)
{
    static u32 f;
    T16ARGS a;
    u32 v = 0, p = t32_str(cls), pv = t32_ptr(&v, 4), r;
    (void)inst;
    a.n = 0;
    t32_d(&a, p);
    t32_d(&a, twin16(srv, K_SRV));
    t32_d(&a, out ? pv : 0);
    t32_w(&a, t32_inst16());            /* (the program's 16-bit instance) */
    t32_w(&a, use);
    r = t32_call(os("OLEREGISTERSERVER", &f), &a);
    t32_unstr(p, cls);
    t32_free(pv);
    if (out)
        *out = v;
    return ST(r);
}

u32 __stdcall OleRegisterServerDoc(u32 srv, const char *name, u32 doc, u32 *out)
{
    static u32 f;
    T16ARGS a;
    u32 v = 0, p, pv, r;
    if (!srv) {
        SetLastError(0x57);
        return 0;
    }
    p = t32_str(name);
    pv = t32_ptr(&v, 4);
    a.n = 0;
    t32_d(&a, srv);
    t32_d(&a, p);
    t32_d(&a, twin16(doc, K_DOC));
    t32_d(&a, out ? pv : 0);
    r = t32_call(os("OLEREGISTERSERVERDOC", &f), &a);
    t32_unstr(p, name);
    t32_free(pv);
    if (out)
        *out = v;
    return ST(r);
}

/* ---- the DLL's entry ---- */
u32 __stdcall olesvr32_entry(u32 inst, u32 reason, u32 reserved)
{
    (void)inst; (void)reason; (void)reserved;
    return 1;
}
