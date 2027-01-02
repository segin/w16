/**
 * @file bind.c
 * @brief Bind contexts, BindMoniker, and MkParseDisplayName: from a text to a
 *        moniker.
 */
#include "o2.h"

/** An object a bind context holds: bound (no name), or a parameter. */
typedef struct HELD {
    struct HELD FAR *next;
    UNK FAR *obj;
    LPSTR name;
} HELD;
typedef struct CTX {
    const void FAR *v;
    DWORD refs;
    BINDOPTS o;
    HELD FAR *bound, FAR *params;       /* the last one first */
} CTX;

/**
 * @brief Adds an object to one of a bind context's lists, which counts it.
 * @param list the list
 * @param name a parameter's name, or 0
 * @param obj the object
 * @return OK or E_MEMORY
 */
static HRES hold(HELD FAR * FAR *list, LPCSTR name, UNK FAR *obj)
{
    HELD FAR *h = (HELD FAR *)task_new(sizeof *h);
    if (!h)
        return E_MEMORY;
    if (name) {
        h->name = (LPSTR)task_new(lstrlen(name) + 1);
        if (!h->name) {
            task_free(h);
            return E_MEMORY;
        }
        lstrcpy(h->name, name);
    }
    h->obj = obj;
    ADDREF(obj);
    h->next = *list;
    *list = h;
    return OK;
}

/**
 * @brief Takes an object out of a list and releases it.
 * @param p the place that points to it
 */
static void let_go(HELD FAR * FAR *p)
{
    HELD FAR *h = *p;
    UNK FAR *u = h->obj;
    *p = h->next;
    task_free(h->name);
    task_free(h);
    RELEASE(u);
}

/**
 * @brief Looks for a parameter. Small and capital letters are not the same.
 * @param c the bind context
 * @param name the parameter's name
 * @return the place that points to it, or 0
 */
static HELD FAR * FAR *param(CTX FAR *c, LPCSTR name)
{
    HELD FAR * FAR *p;
    LPCSTR a, b;
    for (p = &c->params; *p; p = &(*p)->next) {
        for (a = (*p)->name, b = name; *a && *a == *b; a++, b++) ;
        if (*a == *b)
            return p;
    }
    return 0;
}

/* ---- IBindCtx ---- */

/**
 * @brief IBindCtx's QueryInterface.
 * @param c the bind context
 * @param iid the interface asked for
 * @param pp receives the bind context, counted once more, or 0
 * @return OK, E_NOIFACE or E_ARG
 */
static HRES METHOD c_query(CTX FAR *c, RGUID iid, void FAR * FAR *pp)
{
    GUID g = iid_unknown;
    OUT0(pp);
    g.d1 = 0x0E;                        /* IID_IBindCtx */
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, &g))
        return E_NOIFACE;
    c->refs++;
    *pp = c;
    return OK;
}

/**
 * @brief IBindCtx's AddRef.
 * @param c the bind context
 * @return the new count
 */
static DWORD METHOD c_addref(CTX FAR *c)
{
    return ++c->refs;
}

/**
 * @brief IBindCtx's ReleaseBoundObjects: the one registered last goes first.
 * @param c the bind context
 * @return OK
 */
static HRES METHOD c_releaseall(CTX FAR *c)
{
    while (c->bound)
        let_go(&c->bound);
    return OK;
}

/**
 * @brief IBindCtx's Release: with the last one all it holds is released, and it
 * goes.
 * @param c the bind context
 * @return the new count
 */
static DWORD METHOD c_release(CTX FAR *c)
{
    DWORD n = --c->refs;
    if (!n) {
        c->refs = 1;                    /* (what is released may use it) */
        c_releaseall(c);
        while (c->params)
            let_go(&c->params);
        task_free(c);
    }
    return n;
}

/**
 * @brief IBindCtx's RegisterObjectBound: keeps an object until the binding is
 * done. The same one can be registered several times.
 * @param c the bind context
 * @param obj the object, which is counted; 0 for nothing
 * @return OK, E_ARG or E_MEMORY
 */
static HRES METHOD c_register(CTX FAR *c, UNK FAR *obj)
{
    if (!obj)
        return OK;
    return VALID(obj) ? hold(&c->bound, 0, obj) : E_ARG;
}

/**
 * @brief IBindCtx's RevokeObjectBound: undoes one RegisterObjectBound.
 * @param c the bind context
 * @param obj the object
 * @return OK, or E_NOTBOUND when it is not registered
 */
static HRES METHOD c_revoke(CTX FAR *c, UNK FAR *obj)
{
    HELD FAR * FAR *p;
    for (p = &c->bound; *p; p = &(*p)->next)
        if ((*p)->obj == obj) {
            let_go(p);
            return OK;
        }
    return E_NOTBOUND;
}

/**
 * @brief IBindCtx's SetBindOptions.
 * @param c the bind context
 * @param o the options, whose size must be exactly right
 * @return OK or E_ARG
 */
static HRES METHOD c_set(CTX FAR *c, BINDOPTS FAR *o)
{
    if (!RPTR(o, sizeof *o) || o->size != sizeof *o)
        return E_ARG;
    c->o = *o;
    return OK;
}

/**
 * @brief IBindCtx's GetBindOptions.
 * @param c the bind context
 * @param o its size says how much is wanted; receives that much, with the whole
 *         size in size
 * @return OK, or E_ARG when more is wanted than there is
 */
static HRES METHOD c_get(CTX FAR *c, BINDOPTS FAR *o)
{
    WORD i, n;
    if (!WPTR(o, 4) || o->size > sizeof *o || !WPTR(o, o->size))
        return E_ARG;
    n = (WORD)o->size;
    for (i = 0; i < n; i++)
        ((BYTE FAR *)o)[i] = ((BYTE FAR *)&c->o)[i];
    return OK;
}

/**
 * @brief IBindCtx's GetRunningObjectTable.
 * @param c the bind context, not used
 * @param pp receives the table, counted for the caller, or 0
 * @return as GetRunningObjectTable
 */
static HRES METHOD c_rot(CTX FAR *c, ROT FAR * FAR *pp)
{
    (void)c;
    return GETRUNNINGOBJECTTABLE(0, pp);
}

/**
 * @brief IBindCtx's RegisterObjectParam: keeps an object under a name, in place
 * of the one that had it.
 * @param c the bind context
 * @param name the name
 * @param obj the object, which is counted
 * @return OK, E_ARG or E_MEMORY
 */
static HRES METHOD c_setparam(CTX FAR *c, LPCSTR name, UNK FAR *obj)
{
    HELD FAR * FAR *p;
    UNK FAR *was;
    if (!name || IsBadStringPtr(name, 0xFFFF) || !VALID(obj))
        return E_ARG;
    p = param(c, name);
    if (!p)
        return hold(&c->params, name, obj);
    was = (*p)->obj;
    ADDREF(obj);
    (*p)->obj = obj;
    RELEASE(was);
    return OK;
}

/**
 * @brief IBindCtx's GetObjectParam.
 * @param c the bind context
 * @param name the name
 * @param pp receives the object, counted for the caller, or 0
 * @return OK, E_ARG, or E_FAIL when there is none of this name
 */
static HRES METHOD c_getparam(CTX FAR *c, LPCSTR name, UNK FAR * FAR *pp)
{
    HELD FAR * FAR *p;
    OUT0(pp);
    if (!name || IsBadStringPtr(name, 0xFFFF))
        return E_ARG;
    p = param(c, name);
    if (!p)
        return E_FAIL;
    *pp = (*p)->obj;
    ADDREF(*pp);
    return OK;
}

/**
 * @brief IBindCtx's EnumObjectParam, which Microsoft's library does not have
 * either.
 * @param c the bind context, not used
 * @param pp receives 0
 * @return E_NOTIMPL
 */
static HRES METHOD c_enum(CTX FAR *c, void FAR * FAR *pp)
{
    (void)c;
    OUT0(pp);
    return E_NOTIMPL;
}

/**
 * @brief IBindCtx's RevokeObjectParam.
 * @param c the bind context
 * @param name the name
 * @return OK, E_ARG, or E_FAIL when there is none of this name
 */
static HRES METHOD c_dropparam(CTX FAR *c, LPCSTR name)
{
    HELD FAR * FAR *p;
    if (!name || IsBadStringPtr(name, 0xFFFF))
        return E_ARG;
    p = param(c, name);
    if (!p)
        return E_FAIL;
    let_go(p);
    return OK;
}
#define F(f) ((const void FAR *)(f))
static const void FAR *const ctx_v[13] = {
    F(c_query), F(c_addref), F(c_release), F(c_register), F(c_revoke), F(c_releaseall), F(c_set), F(c_get), F(c_rot),
    F(c_setparam), F(c_getparam), F(c_enum), F(c_dropparam)
};

/* ---- the functions ---- */

/**
 * @brief OLE2.26, CreateBindCtx: what a binding needs to know, and keeps until
 * it is done. It begins with the mode STGM_READWRITE and no deadline.
 * @param reserved not looked at
 * @param pp receives the bind context, counted for the caller, or 0
 * @return OK, E_ARG or E_MEMORY
 */
HRES API CREATEBINDCTX(DWORD reserved, BC FAR * FAR *pp)
{
    CTX FAR *c;
    (void)reserved;
    OUT0(pp);
    c = (CTX FAR *)task_new(sizeof *c);
    if (!c)
        return E_MEMORY;
    c->v = ctx_v;
    c->refs = 1;
    c->o.size = sizeof c->o;
    c->o.mode = 2;
    *pp = (BC FAR *)c;
    return OK;
}

/**
 * @brief OLE2.22, BindMoniker: gets a moniker's object, with a bind context of
 * its own.
 * @param m the moniker
 * @param opt must be 0
 * @param iid the interface wanted
 * @param pp receives the object, counted for the caller, or 0
 * @return OK, E_ARG, or BindToObject's error
 */
HRES API BINDMONIKER(IMON FAR *m, DWORD opt, RGUID iid, void FAR * FAR *pp)
{
    BC FAR *bc;
    HRES h;
    OUT0(pp);
    if (!VALID(m) || opt)
        return E_ARG;
    TRY(CREATEBINDCTX(0, &bc));
    h = m->v->BindToObject(m, bc, 0, iid, pp);
    RELEASE(bc);
    return h;
}

/* ---- texts ---- */

/**
 * @brief Is there a file of this name? A directory is none.
 * @param name the name
 * @return TRUE when there is
 */
static BOOL is_file(LPCSTR name)
{
    OFSTRUCT of;
    LPCSTR s;
    /* (DOS takes names with more than 8.3 for shorter ones) */
    int dot = -1, n = 0;
    for (s = name; *s; s = AnsiNext(s)) {
        if (*s == '\\' || *s == ':') {
            dot = -1;
            n = 0;
            continue;
        }
        if (*s == '.') {
            if (dot >= 0)
                return FALSE;
            dot = n;
        }
        n++;
        if (dot < 0 ? n > 8 : n - dot > 4)
            return FALSE;
    }
    return n && OpenFile(name, &of, OF_EXIST) != HFILE_ERROR;
}

/**
 * @brief Finds the longest beginning of a text that is a file: one that is in
 * the running object table, else one on the disk.
 * @param bc the bind context
 * @param s the text
 * @param eaten receives how many characters it has
 * @param pp receives its file moniker, counted for the caller
 * @return OK, E_SYNTAX when the text cannot be a file at all, E_NOTFOUND, or
 *         another error
 */
static HRES file_first(BC FAR *bc, LPCSTR s, DWORD FAR *eaten, IMON FAR * FAR *pp)
{
    char t[260], u[260];
    ROT FAR *r;
    IMON FAR *m;
    LPSTR p;
    int all = lstrlen(s), k, n;
    BOOL hit;
    if (all >= sizeof t)
        all = sizeof t - 1;
    lstrcpyn(t, s, all + 1);
    for (p = t; *p; p = AnsiNext(p))
        if (*p == '/')
            *p = '\\';
    if (!all || (t[1] == ':' && (!t[2] || (t[2] == '\\' && !t[3]))))
        return E_SYNTAX;
    if (*t != '\\' && t[1] != ':')
        return E_NOTFOUND;
    TRY(bc->v->GetRunningObjectTable(bc, &r));
    lstrcpy(u, t);
    for (k = 0; k < 2; k++) {
        lstrcpy(t, u);
        for (n = all; n > 1; n = (int)(AnsiPrev(t, t + n) - t)) {
            t[n] = 0;
            /* (a name, not the backslash behind one) */
            hit = *AnsiPrev(t, t + n) != '\\' && (!k || is_file(t)) && !BAD(CREATEFILEMONIKER(t, &m));
            if (!hit)
                continue;
            if (k || r->v->IsRunning(r, m) == OK) {
                RELEASE(r);
                *eaten = n;
                *pp = m;
                return OK;
            }
            RELEASE(m);
        }
    }
    RELEASE(r);
    return E_NOTFOUND;
}

/**
 * @brief Has a class read a text that begins with @ and the class's name.
 * @param bc the bind context
 * @param s the text
 * @param eaten receives how many characters were used
 * @param pp receives the moniker, counted for the caller
 * @return OK, E_SYNTAX when the name begins with a digit, or the error of finding
 *         the class or of the class
 */
static HRES class_first(BC FAR *bc, LPCSTR s, DWORD FAR *eaten, IMON FAR * FAR *pp)
{
    char t[80];
    CONT FAR *c;
    GUID id;
    int n = 0;
    HRES h;
    if (s[1] >= '0' && s[1] <= '9')
        return E_SYNTAX;
    while (n < sizeof t - 1 && (s[n + 1] == '.' || (s[n + 1] >= '0' && s[n + 1] <= '9') ||
                                ((s[n + 1] | 32) >= 'a' && (s[n + 1] | 32) <= 'z'))) {
        t[n] = s[n + 1];
        n++;
    }
    t[n] = 0;
    TRY(CLSIDFROMPROGID(t, &id));
    h = COGETCLASSOBJECT(&id, 7, 0, &iid_parse, (void FAR * FAR *)&c);
    if (BAD(h))
        h = COCREATEINSTANCE(&id, 0, 3, &iid_parse, (void FAR * FAR *)&c);
    if (BAD(h))
        return h;
    h = c->v->ParseDisplayName(c, bc, s, eaten, pp);
    RELEASE(c);
    return h;
}

/**
 * @brief OLE2.23, MkParseDisplayName: a moniker from a text a user can write.
 *
 * The beginning is a file or @ and a class's name; what follows is read by the
 * object that the moniker so far is for, again and again.
 *
 * @param bc the bind context
 * @param s the text
 * @param eaten receives how many characters could be read, also after an error
 * @param pp receives the moniker, counted for the caller, or 0
 * @return OK, E_ARG, E_SYNTAX, E_NOTFOUND when there is no such file, or the
 *         error of the object that could not read on
 */
HRES API MKPARSEDISPLAYNAME(BC FAR *bc, LPCSTR s, DWORD FAR *eaten, IMON FAR * FAR *pp)
{
    IMON FAR *m = 0, FAR *more, FAR *both;
    DWORD n = 0;
    HRES h;
    OUT0(pp);
    if (!WPTR(eaten, 4))
        return E_ARG;
    *eaten = 0;
    if (!VALID(bc) || !s || IsBadStringPtr(s, 0xFFFF))
        return E_ARG;
    h = *s == '@' ? class_first(bc, s, &n, &m) : *s == '!' ? E_SYNTAX : file_first(bc, s, &n, &m);
    if (!BAD(h) && !m)
        h = E_SYNTAX;
    while (!BAD(h)) {
        *eaten += n;
        s += (WORD)n;
        if (!*s) {
            *pp = m;
            return OK;
        }
        n = 0;
        more = 0;
        h = m->v->ParseDisplayName(m, bc, 0, s, &n, &more);
        if (!BAD(h) && (!more || !n || n > (DWORD)lstrlen(s)))
            h = E_SYNTAX;               /* (it would never end) */
        if (!BAD(h)) {
            h = mk_compose(m, more, &both);
            if (!BAD(h)) {
                RELEASE(m);
                m = both;
            }
        }
        if (more)
            RELEASE(more);
        if (!BAD(h) && !m)
            h = E_SYNTAX;
    }
    if (m)
        RELEASE(m);
    return h;
}
