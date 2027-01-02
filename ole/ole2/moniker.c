/**
 * @file moniker.c
 * @brief The five classes of monikers: file, item, anti, pointer, and the
 *        generic composite; their enumerator; and how monikers are put
 *        together and compared.
 *
 * All five are one kind of object. A composite is a list of others, which can
 * be anybody's: what is asked of two composites is asked of their parts.
 *
 * Where Microsoft's library goes wrong, this one does not (ARCHITECTURE.md
 * 16.16): absolute paths are not put behind others, paths are compared by
 * whole names, no ..\ is lost, and what RelativePathTo gives is counted.
 */
#include "o2.h"

#define OLE_GUID(n) { n, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } }
const GUID iid_moniker = OLE_GUID(0x0F), iid_parse = OLE_GUID(0x11A);
static const GUID iid_pfile = OLE_GUID(0x10B), iid_container = OLE_GUID(0x11B), iid_itemcont = OLE_GUID(0x11C);

#define K_COMPOSITE 1                   /* the numbers IsSystemMoniker gives */
#define K_FILE      2
#define K_ANTI      3
#define K_ITEM      4
#define K_POINTER   5
#define NOSERVER    0xFFFF
#define SAVEMARK    0xDEAD              /* stands in every file moniker */
#define PATHMAX     260

typedef struct MK {
    const void FAR *v, FAR *vmar;       /* IMoniker, IMarshal */
    DWORD refs;
    WORD  kind;
    DWORD up;                           /* file: how many ..\ before it; anti: how many it takes away */
    LPSTR text;                         /* file: the path; item: its name */
    LPSTR delim;                        /* item: what is before it */
    WORD  server;                       /* file: the length of \\SERVER\SHARE, 0 with a drive, NOSERVER: relative */
    GUID  clsid;                        /* file: what Load found, for Save */
    DWORD flags, cbextra;
    void FAR *extra;
    UNK FAR *obj;                       /* pointer: to what */
    WORD  n;                            /* composite: its parts */
    IMON FAR * FAR *part;
} MK;

static const void FAR *const mk_v[23], FAR *const mar_v[9];
#define OURS(m)     ((const void FAR *)(m)->v == (const void FAR *)mk_v)
#define KIND(m)     (OURS(m) ? ((MK FAR *)(m))->kind : 0)
#define MON(m)      ((IMON FAR *)(m))
#define OF_MAR(p)   ((MK FAR *)((BYTE FAR *)(p) - 4))

/* ---- texts ---- */

/**
 * @brief Copies a text into the running task's memory.
 * @param s the text
 * @return the copy, or 0
 */
static LPSTR text_new(LPCSTR s)
{
    LPSTR t = (LPSTR)task_new(lstrlen(s) + 1);
    if (t)
        lstrcpy(t, s);
    return t;
}

/**
 * @brief A character as a capital.
 * @param c the character
 * @return the capital
 */
static BYTE capital(char c)
{
    return (BYTE)LOWORD((DWORD)AnsiUpper((LPSTR)MAKELP(0, (BYTE)c)));
}

/**
 * @brief Goes on with the hash of a text, without regard to small and capital
 * letters.
 * @param h the hash so far
 * @param s the text
 * @return the hash
 */
static DWORD text_hash(DWORD h, LPCSTR s)
{
    for (; *s; s = AnsiNext(s))
        h = h + (h << 1) ^ capital(*s);
    return h;
}

/**
 * @brief Is a path one that begins at a drive's or a server's root?
 * @param p the path
 * @return TRUE when it is
 */
static BOOL absolute(LPCSTR p)
{
    return *p == '\\' || (*p && p[1] == ':');
}

/**
 * @brief How long the part of an absolute path is that no .. can take away.
 * @param p the path
 * @return 3 for C:\, the length of \\SERVER for a server's, 0 for a relative one
 */
static int root_len(LPCSTR p)
{
    int n;
    if (*p != '\\')
        return absolute(p) ? 3 : 0;
    for (n = 2; p[n] && p[n] != '\\'; n++) ;
    return n;
}

/**
 * @brief Takes the last name off a path.
 * @param p the path, which becomes shorter
 * @return FALSE when there is none to take
 */
static BOOL path_up(LPSTR p)
{
    int root = root_len(p), n = lstrlen(p), last = -1, i;
    if (n <= root)
        return FALSE;
    if (p[n - 1] == '\\')
        p[--n] = 0;
    for (i = 0; p[i]; i += (int)(AnsiNext(p + i) - (p + i)))
        if (p[i] == '\\')
            last = i;
    p[last < root ? root : last] = 0;
    return TRUE;
}

/**
 * @brief Takes . and .. out of a path with a drive.
 * @param p the path, X:\ and what follows
 * @return FALSE when it cannot be, as with .. above the root or two backslashes:
 *         then p is useless
 */
static BOOL path_clean(LPSTR p)
{
    char t[PATHMAX];
    LPSTR s = p + 3, e;
    int n;
    lstrcpyn(t, p, 4);
    while (*s) {
        for (e = s; *e && *e != '\\'; e = AnsiNext(e)) ;
        n = (int)(e - s);
        if (!n)
            return FALSE;
        if (n == 2 && s[0] == '.' && s[1] == '.') {
            if (!path_up(t))
                return FALSE;
        } else if (n != 1 || s[0] != '.') {
            if (t[lstrlen(t) - 1] != '\\')
                lstrcat(t, "\\");
            lstrcpyn(t + lstrlen(t), s, n + 1);
        }
        s = *e ? e + 1 : e;
    }
    lstrcpy(p, t);
    return TRUE;
}

/**
 * @brief A path that begins with a drive or a backslash as a file moniker has
 * it: whole, and with the server's name instead of a network drive's letter.
 * What cannot be made whole stays as it is.
 * @param s the path, with backslashes only
 * @param t receives the path, PATHMAX bytes
 */
static void path_whole(LPCSTR s, LPSTR t)
{
    char drive[3], name[128];
    UINT n;
    if (s[0] == '\\' && s[1] == '\\') {
        lstrcpy(t, s);
        return;
    }
    t[0] = s[1] == ':' ? s[0] : (char)('A' + dos_drive());
    lstrcpy(t + 1, ":\\");
    lstrcpy(drive, t);
    drive[2] = 0;
    if (s[1] == ':')
        s += 2;
    if (*s != '\\') {
        if (dos_dir(capital(t[0]) - 'A' + 1, name) != 0)
            name[0] = 0;
        lstrcat(t, name);
        if (*name && *s)
            lstrcat(t, "\\");
    }
    n = lstrlen(t);
    if (n + lstrlen(s) >= PATHMAX)
        return;
    lstrcat(t, *s == '\\' ? s + 1 : s);
    lstrcpy(name, "");
    {
        char raw[PATHMAX];
        lstrcpy(raw, t);
        if (!path_clean(t))
            lstrcpy(t, raw);
    }
    n = sizeof name;
    if (GetDriveType(capital(drive[0]) - 'A') == DRIVE_REMOTE && WNetGetConnection(drive, name, &n) == WN_SUCCESS &&
        name[0] == '\\' && lstrlen(name) + lstrlen(t) < PATHMAX) {
        char rest[PATHMAX];
        lstrcpy(rest, t + 2);
        lstrcpy(t, name);
        lstrcat(t, rest);
    }
}

/* ---- making and freeing ---- */

/**
 * @brief Makes an empty moniker.
 * @param kind K_
 * @return the moniker, with one reference, or 0
 */
static MK FAR *mk_new(WORD kind)
{
    MK FAR *m = (MK FAR *)task_new(sizeof *m);
    if (!m)
        return 0;
    m->v = mk_v;
    m->vmar = mar_v;
    m->refs = 1;
    m->kind = kind;
    m->server = NOSERVER;
    return m;
}

/**
 * @brief Empties a moniker: what it has is freed or released.
 * @param m the moniker
 */
static void mk_empty(MK FAR *m)
{
    WORD i;
    task_free(m->text);
    task_free(m->delim);
    task_free(m->extra);
    if (m->obj)
        RELEASE(m->obj);
    for (i = 0; i < m->n; i++)
        RELEASE(m->part[i]);
    task_free(m->part);
    m->text = m->delim = 0;
    m->extra = 0;
    m->obj = 0;
    m->part = 0;
    m->n = 0;
}

/**
 * @brief Makes a file moniker of a path that is ready.
 * @param up how many ..\ there are before it
 * @param path the path
 * @return the moniker, or 0 when there is no memory
 */
static IMON FAR *file_new(DWORD up, LPCSTR path)
{
    MK FAR *m = mk_new(K_FILE);
    int n;
    if (!m)
        return 0;
    m->up = up;
    m->text = text_new(path);
    if (!m->text) {
        task_free(m);
        return 0;
    }
    if (absolute(path)) {
        m->server = 0;
        if (*path == '\\') {
            n = root_len(path);
            if (path[n])
                for (n++; path[n] && path[n] != '\\'; n++) ;
            else
                n++;                    /* (one more without a share, as Microsoft's) */
            m->server = n;
        }
    }
    return MON(m);
}

/**
 * @brief Makes an anti moniker.
 * @param n how many parts it takes away
 * @param pp receives the moniker, or 0
 * @return OK or E_MEMORY
 */
static HRES anti_new(DWORD n, IMON FAR * FAR *pp)
{
    MK FAR *m = mk_new(K_ANTI);
    if (m)
        m->up = n;
    *pp = MON(m);
    return m ? OK : E_MEMORY;
}

/**
 * @brief Makes one moniker of a list of parts that cannot be put together any
 * further.
 * @param list the parts, whose references go over to the result; released after
 *         an error, too
 * @param n how many
 * @param pp receives a composite, the part itself when there is one, or 0 when
 *         there is none
 * @return OK or E_MEMORY
 */
static HRES list_done(IMON FAR * FAR *list, WORD n, IMON FAR * FAR *pp)
{
    MK FAR *m;
    WORD i;
    *pp = 0;
    if (n < 2) {
        if (n)
            *pp = list[0];
        return OK;
    }
    m = mk_new(K_COMPOSITE);
    if (m) {
        m->part = (IMON FAR * FAR *)task_new(n * sizeof *list);
        if (m->part) {
            for (i = 0; i < n; i++)
                m->part[i] = list[i];
            m->n = n;
            *pp = MON(m);
            return OK;
        }
        task_free(m);
    }
    for (i = 0; i < n; i++)
        RELEASE(list[i]);
    return E_MEMORY;
}

/**
 * @brief The parts of a moniker: a composite's, or the moniker itself.
 * @param m where the moniker is
 * @param n receives how many there are
 * @return the parts, not counted; good as long as the moniker
 */
static IMON FAR * FAR *parts(IMON FAR * FAR *m, WORD FAR *n)
{
    if (KIND(*m) == K_COMPOSITE) {
        *n = ((MK FAR *)*m)->n;
        return ((MK FAR *)*m)->part;
    }
    *n = 1;
    return m;
}

/**
 * @brief Puts two monikers together: what the first one's end and the second
 * one's beginning make of each other, and the rest beside it.
 * @param a the left one, or 0
 * @param b the right one, or 0
 * @param pp receives the result, or 0 when nothing is left
 * @return OK, E_MEMORY, or the error of putting two parts together
 */
HRES mk_compose(IMON FAR *a, IMON FAR *b, IMON FAR * FAR *pp)
{
    IMON FAR * FAR *x = 0, FAR * FAR *y = 0, FAR * FAR *list, FAR *now = 0, FAR *r;
    WORD na = 0, nb = 0, n, i;
    HRES h = OK;
    *pp = 0;
    if (a)
        x = parts(&a, &na);
    if (b)
        y = parts(&b, &nb);
    list = (IMON FAR * FAR *)task_new((na + nb + 1) * sizeof *list);
    if (!list)
        return E_MEMORY;
    for (n = 0; n < na; n++) {
        list[n] = x[n];
        ADDREF(list[n]);
    }
    for (i = 0; i < nb && !BAD(h); ) {
        if (!now) {
            now = y[i++];
            ADDREF(now);
        }
        /* (until something stays beside its neighbour) */
        while (now && n) {
            r = 0;
            h = list[n - 1]->v->ComposeWith(list[n - 1], now, TRUE, &r);
            if (h == E_NEEDGENERIC || BAD(h))
                break;
            RELEASE(list[n - 1]);
            n--;
            RELEASE(now);
            now = r;
        }
        if (h == E_NEEDGENERIC)
            h = OK;
        if (BAD(h) || !now)
            continue;
        list[n++] = now;
        now = 0;
        for (; i < nb; i++) {
            list[n] = y[i];
            ADDREF(list[n]);
            n++;
        }
    }
    if (BAD(h)) {
        if (now)
            RELEASE(now);
        for (; n; n--)
            RELEASE(list[n - 1]);
    } else
        h = list_done(list, n, pp);
    task_free(list);
    return h;
}

/**
 * @brief Copies some of a composite's parts as a moniker of their own.
 * @param list the parts
 * @param n how many
 * @param pp receives the moniker, or 0 when n is 0
 * @return OK or E_MEMORY
 */
static HRES some(IMON FAR * FAR *list, WORD n, IMON FAR * FAR *pp)
{
    WORD i;
    for (i = 0; i < n; i++)
        ADDREF(list[i]);
    return list_done(list, n, pp);
}

/* ---- two monikers compared ---- */

/**
 * @brief How much two paths have in common, in whole names.
 * @param a the one
 * @param b the other
 * @return the length, 0 when it is nothing
 */
static int path_common(LPCSTR a, LPCSTR b)
{
    int i, best = 0, least = absolute(a) ? *a == '\\' ? 3 : 2 : 1;
    for (i = 0; ; i++) {
        if ((!a[i] || a[i] == '\\') && (!b[i] || b[i] == '\\') && i >= least)
            best = i;
        if (!a[i] || !b[i] || capital(a[i]) != capital(b[i]))
            break;
    }
    return best == 2 && a[1] == ':' ? 3 : best;
}

/**
 * @brief What two monikers that are no composites begin with both.
 * @param a one of this library's
 * @param b the other, anybody's
 * @param pp receives the prefix, or 0
 * @return S_US, S_ME, S_HIM, OK when it is neither whole, E_NOPREFIX, or
 *         E_MEMORY
 */
static HRES leaf_common(MK FAR *a, IMON FAR *b, IMON FAR * FAR *pp)
{
    MK FAR *o = (MK FAR *)b;
    char t[PATHMAX];
    DWORD up;
    int n;
    *pp = 0;
    if (KIND(b) != a->kind)
        return E_NOPREFIX;
    switch (a->kind) {
    case K_ANTI:
        *pp = a->up <= o->up ? MON(a) : b;
        ADDREF(*pp);
        return a->up == o->up ? S_US : a->up < o->up ? S_ME : S_HIM;
    case K_FILE:
        if (a->up != o->up) {
            up = a->up < o->up ? a->up : o->up;
            if (!up)
                return E_NOPREFIX;
            *pp = file_new(up, "");
            return !*pp ? E_MEMORY : a->up == up && !*a->text ? S_ME : o->up == up && !*o->text ? S_HIM : OK;
        }
        n = absolute(a->text) == absolute(o->text) ? path_common(a->text, o->text) : 0;
        if (!n)
            return E_NOPREFIX;
        lstrcpyn(t, a->text, n + 1);
        *pp = file_new(a->up, t);
        if (!*pp)
            return E_MEMORY;
        return n == lstrlen(a->text) ? n == lstrlen(o->text) ? S_US : S_ME : n == lstrlen(o->text) ? S_HIM : OK;
    }
    if (b->v->IsEqual(b, MON(a)) != OK)
        return E_NOPREFIX;
    *pp = MON(a);
    ADDREF(a);
    return S_US;
}

/**
 * @brief The way from one file to another.
 * @param a the one
 * @param b the other
 * @param pp receives the way, a file moniker that can begin with ..\, or the
 *         other itself when there is none
 * @return OK, S_HIM when it is the other itself, E_UNEXPECTED when one of them
 *         begins with ..\, or E_MEMORY
 */
static HRES file_way(MK FAR *a, MK FAR *b, IMON FAR * FAR *pp)
{
    LPCSTR s, t;
    DWORD up = 0;
    int n;
    *pp = 0;
    if (a->up || b->up)
        return E_UNEXPECTED;
    n = absolute(a->text) == absolute(b->text) ? path_common(a->text, b->text) : 0;
    if (!n) {
        *pp = MON(b);
        ADDREF(b);
        return S_HIM;
    }
    s = a->text + n;
    if (*s == '\\')
        s++;
    for (; *s; s++)
        if (!s[1] || s[1] == '\\')
            up++;
    t = b->text + n;
    if (*t == '\\')
        t++;
    *pp = file_new(up, t);
    return *pp ? OK : E_MEMORY;
}

/**
 * @brief What two monikers begin with both, part by part.
 * @param a the one
 * @param b the other
 * @param pp receives the prefix, or 0
 * @return S_US, S_ME, S_HIM, OK, E_NOPREFIX, or another error
 */
static HRES list_common(IMON FAR *a, IMON FAR *b, IMON FAR * FAR *pp)
{
    IMON FAR * FAR *x, FAR * FAR *y, FAR * FAR *list, FAR *last = 0;
    WORD na, nb, k;
    HRES h = S_US;
    *pp = 0;
    x = parts(&a, &na);
    y = parts(&b, &nb);
    list = (IMON FAR * FAR *)task_new((na + 1) * sizeof *list);
    if (!list)
        return E_MEMORY;
    for (k = 0; k < na && k < nb; k++) {
        h = OURS(x[k]) ? leaf_common((MK FAR *)x[k], y[k], &last) : x[k]->v->CommonPrefixWith(x[k], y[k], &last);
        if (h != S_US)
            break;
        if (na == 1) {                  /* (the composite's own part, as Microsoft's) */
            RELEASE(last);
            last = y[k];
            ADDREF(last);
        }
        list[k] = last;
        last = 0;
    }
    if (h == S_US)
        h = k < na ? S_HIM : k < nb ? S_ME : S_US;
    else if (!BAD(h)) {
        list[k] = last;
        if ((h == S_ME && k + 1 < na) || (h == S_HIM && k + 1 < nb))
            h = OK;
        k++;
    } else if (h == E_NOPREFIX && k)
        h = OK;
    if (BAD(h))
        for (; k; k--)
            RELEASE(list[k - 1]);
    else if (BAD(list_done(list, k, pp)))
        h = E_MEMORY;
    task_free(list);
    return h;
}

/**
 * @brief The way from one moniker to another: what, put behind the first,
 * gives the second.
 * @param a the one
 * @param b the other
 * @param pp receives the way, or the other itself
 * @return OK, S_HIM when it is the other itself, or an error
 */
static HRES list_way(IMON FAR *a, IMON FAR *b, IMON FAR * FAR *pp)
{
    IMON FAR * FAR *x, FAR * FAR *y, FAR *list[2], FAR *rest = 0, FAR *m;
    WORD na, nb, k, n = 0, left;
    HRES h;
    *pp = 0;
    x = parts(&a, &na);
    y = parts(&b, &nb);
    for (k = 0; k < na && k < nb && x[k]->v->IsEqual(x[k], y[k]) == OK; k++) ;
    if (k == na && k == nb)
        goto whole;
    left = na - k;
    list[0] = list[1] = 0;
    if (k < na && k < nb && KIND(x[k]) == K_FILE && KIND(y[k]) == K_FILE && !((MK FAR *)x[k])->up && !((MK FAR *)y[k])->up) {
        h = file_way((MK FAR *)x[k], (MK FAR *)y[k], &m);
        if (BAD(h))
            return h;
        if (h == OK) {
            left--;
            k++;
            if (!((MK FAR *)m)->up && !*((MK FAR *)m)->text)
                RELEASE(m);
            else
                list[1] = m;
            goto found;
        }
        RELEASE(m);
    }
    if (!k) {
        /* (one alone is asked as the first part would be: items cannot say) */
        if (nb == 1 && na > 1)
            return x[0]->v->RelativePathTo(x[0], b, pp);
        goto whole;
    }
found:
    if (left) {
        h = anti_new(left, &list[0]);
        if (BAD(h))
            goto end;
    }
    h = some(y + k, nb - k, &rest);
    if (BAD(h))
        goto end;
    for (n = 0; n < 2; n++)
        if (list[n]) {
            /* (beside each other: the ..\ of the one is not for the other) */
            IMON FAR *pair[2];
            if (!*pp) {
                *pp = list[n];
            } else {
                pair[0] = *pp;
                pair[1] = list[n];
                h = list_done(pair, 2, pp);
            }
            list[n] = 0;
            if (BAD(h))
                goto end;
        }
    if (rest) {
        m = *pp;
        *pp = 0;
        h = mk_compose(m, rest, pp);
        if (m)
            RELEASE(m);
    }
end:
    if (rest)
        RELEASE(rest);
    for (n = 0; n < 2; n++)
        if (list[n])
            RELEASE(list[n]);
    return h;
whole:
    *pp = b;
    ADDREF(b);
    return S_HIM;
}

/* ---- IMoniker: as any object ---- */

/**
 * @brief IMoniker's QueryInterface: IUnknown, IPersist, IPersistStream,
 * IMoniker and IMarshal. (Microsoft's refuses IPersist, though it has it.)
 * @param m the moniker
 * @param iid the interface asked for
 * @param pp receives the interface, counted for the caller, or 0
 * @return OK, E_NOIFACE or E_ARG
 */
static HRES METHOD m_query(MK FAR *m, RGUID iid, void FAR * FAR *pp)
{
    static const GUID iid_persist = OLE_GUID(0x10C);
    OUT0(pp);
    if (!ISVALIDIID(iid))
        return E_ARG;
    if (same_guid(iid, &iid_marshal))
        *pp = &m->vmar;
    else if (same_guid(iid, &iid_unknown) || same_guid(iid, &iid_moniker) || same_guid(iid, &iid_pstream) ||
             same_guid(iid, &iid_persist))
        *pp = m;
    else
        return E_NOIFACE;
    m->refs++;
    return OK;
}

/**
 * @brief IMoniker's AddRef.
 * @param m the moniker
 * @return the new count
 */
static DWORD METHOD m_addref(MK FAR *m)
{
    return ++m->refs;
}

/**
 * @brief IMoniker's Release: with the last one it goes, and what it has.
 * @param m the moniker
 * @return the new count
 */
static DWORD METHOD m_release(MK FAR *m)
{
    DWORD n = --m->refs;
    if (!n) {
        mk_empty(m);
        task_free(m);
    }
    return n;
}

/**
 * @brief The first number of a class's identifier, which tells the five apart.
 * @param kind K_
 * @return the number
 */
static DWORD class_of(WORD kind)
{
    return kind == K_FILE ? 0x303 : kind == K_ITEM ? 0x304 : kind == K_ANTI ? 0x305 : kind == K_POINTER ? 0x306 : 0x309;
}

/**
 * @brief IMoniker's GetClassID.
 * @param m the moniker
 * @param out receives the class
 * @return OK or E_ARG
 */
static HRES METHOD m_class(MK FAR *m, GUID FAR *out)
{
    if (!WPTR(out, 16))
        return E_ARG;
    *out = iid_unknown;
    out->d1 = class_of(m->kind);
    return OK;
}

/**
 * @brief IMoniker's IsDirty. Monikers do not change.
 * @param m the moniker, not used
 * @return NO (S_FALSE)
 */
static HRES METHOD m_dirty(MK FAR *m)
{
    (void)m;
    return NO;
}

/* ---- in a stream ---- */

/**
 * @brief Writes a moniker into a stream: its class, then itself.
 * @param m the moniker, anybody's
 * @param s the stream
 * @return OK, or an error of the moniker or the stream
 */
HRES mk_save(IMON FAR *m, STM FAR *s)
{
    GUID c;
    TRY(m->v->GetClassID(m, &c));
    TRY(stm_write(s, &c, 16));
    return m->v->Save(m, s, TRUE);
}

/**
 * @brief Reads a moniker that mk_save, or OleSaveToStream, has written.
 * @param s the stream
 * @param pp receives the moniker, counted for the caller, or 0
 * @return OK, or an error of the stream or of making the object
 */
HRES mk_load(STM FAR *s, IMON FAR * FAR *pp)
{
    GUID c, own;
    PSTM FAR *p;
    HRES h;
    *pp = 0;
    TRY(stm_read(s, &c, 16));
    own = iid_unknown;
    own.d1 = c.d1;
    /* (ours without the registration database) */
    h = same_guid(&c, &own) ? mk_create(c.d1, &iid_pstream, (void FAR * FAR *)&p) : E_NOCLASS;
    if (h == E_NOCLASS)
        h = COCREATEINSTANCE(&c, 0, 5, &iid_pstream, (void FAR * FAR *)&p);
    if (BAD(h))
        return h;
    h = p->v->Load(p, s);
    if (!BAD(h))
        h = QUERY(p, &iid_moniker, pp);
    RELEASE(p);
    return h;
}

/**
 * @brief Takes another moniker's parts into an empty composite.
 * @param m the composite
 * @param from what it is to be
 * @return OK or E_MEMORY
 */
static HRES adopt(MK FAR *m, IMON FAR *from)
{
    IMON FAR * FAR *x, FAR * FAR *list;
    WORD n, i;
    x = parts(&from, &n);
    list = (IMON FAR * FAR *)task_new(n * sizeof *list);
    if (!list)
        return E_MEMORY;
    for (i = 0; i < n; i++) {
        list[i] = x[i];
        ADDREF(list[i]);
    }
    mk_empty(m);
    m->part = list;
    m->n = n;
    return OK;
}

/**
 * @brief IMoniker's Load: what Save has written becomes this moniker.
 * @param m the moniker
 * @param s the stream
 * @return OK, E_FAIL when it is no such moniker, E_NOTIMPL for a pointer
 *         moniker, E_MEMORY, or the stream's error
 */
static HRES METHOD m_load(MK FAR *m, STM FAR *s)
{
    WORD w[2];
    DWORD n, i;
    IMON FAR *all = 0, FAR *one, FAR *both;
    HRES h;
    if (!VALID(s))
        return E_ARG;
    if (m->kind == K_POINTER)
        return E_NOTIMPL;
    mk_empty(m);
    switch (m->kind) {
    case K_FILE:
        TRY(stm_read(s, w, 2));
        m->up = w[0];
        TRY(READSTRINGSTREAM(s, &m->text));
        if (!m->text && !(m->text = text_new("")))
            return E_MEMORY;
        TRY(stm_read(s, w, 4));
        m->server = w[0];
        if (w[1] != SAVEMARK)
            return E_FAIL;
        TRY(stm_read(s, &m->clsid, 16));
        TRY(stm_read(s, &m->flags, 4));
        TRY(stm_read(s, &m->cbextra, 4));
        if (m->cbextra) {
            m->extra = m->cbextra > 0xFFF0 ? 0 : task_new((WORD)m->cbextra);
            if (!m->extra) {
                m->cbextra = 0;
                return E_MEMORY;
            }
            TRY(stm_read(s, m->extra, m->cbextra));
        }
        return OK;
    case K_ITEM:
        TRY(READSTRINGSTREAM(s, &m->delim));
        TRY(READSTRINGSTREAM(s, &m->text));
        return OK;
    case K_ANTI:
        return stm_read(s, &m->up, 4);
    }
    TRY(stm_read(s, &n, 4));
    for (i = 0; i < n; i++) {
        h = mk_load(s, &one);
        if (!BAD(h)) {
            h = mk_compose(all, one, &both);
            RELEASE(one);
        }
        if (all)
            RELEASE(all);
        if (BAD(h))
            return h;
        all = both;
    }
    if (!all)
        return OK;
    h = adopt(m, all);
    RELEASE(all);
    return h;
}

/**
 * @brief IMoniker's Save. The bytes are those of Microsoft's library.
 * @param m the moniker
 * @param s the stream
 * @param clean not looked at, as monikers are never dirty
 * @return OK, E_NOTIMPL for a pointer moniker or a composite with one, or the
 *         stream's error
 */
static HRES METHOD m_save(MK FAR *m, STM FAR *s, BOOL clean)
{
    WORD w[2], i;
    DWORD n;
    (void)clean;
    if (!VALID(s))
        return E_ARG;
    switch (m->kind) {
    case K_FILE:
        w[0] = (WORD)m->up;
        TRY(stm_write(s, w, 2));
        TRY(WRITESTRINGSTREAM(s, m->text));
        w[0] = m->server;
        w[1] = SAVEMARK;
        TRY(stm_write(s, w, 4));
        TRY(stm_write(s, &m->clsid, 16));
        TRY(stm_write(s, &m->flags, 4));
        TRY(stm_write(s, &m->cbextra, 4));
        return m->cbextra ? stm_write(s, m->extra, m->cbextra) : OK;
    case K_ITEM:
        TRY(WRITESTRINGSTREAM(s, m->delim));
        return WRITESTRINGSTREAM(s, m->text);
    case K_ANTI:
        return stm_write(s, &m->up, 4);
    case K_POINTER:
        return E_NOTIMPL;
    }
    n = m->n;
    TRY(stm_write(s, &n, 4));
    for (i = 0; i < m->n; i++)
        TRY(mk_save(m->part[i], s));
    return OK;
}

/**
 * @brief IMoniker's GetSizeMax: how many bytes Save writes at most. The numbers
 * are those of Microsoft's library, which allows some more.
 * @param m the moniker
 * @param out receives the bytes, 64 bits
 * @return OK, E_ARG, or E_NOTIMPL for a pointer moniker
 */
static HRES METHOD m_size(MK FAR *m, DWORD FAR *out)
{
    DWORD all = 20, one[2];
    WORD i;
    if (!WPTR(out, 8))
        return E_ARG;
    out[1] = 0;
    switch (m->kind) {
    case K_FILE:
        all = lstrlen(m->text) + m->cbextra + 36;
        break;
    case K_ITEM:
        all = 26 + (m->delim ? lstrlen(m->delim) : 0) + (m->text ? lstrlen(m->text) : 0);
        break;
    case K_POINTER:
        return E_NOTIMPL;
    case K_COMPOSITE:
        for (i = 0; i < m->n; i++) {
            TRY(m->part[i]->v->GetSizeMax(m->part[i], one));
            all += one[0];
        }
    }
    out[0] = all;
    return OK;
}

/* ---- binding ---- */

/**
 * @brief The name DOS knows a file moniker's file by.
 * @param m the file moniker
 * @param t receives the name, PATHMAX bytes
 * @return FALSE when it is too long
 */
static BOOL file_name(MK FAR *m, LPSTR t)
{
    DWORD i;
    if (m->up * 3 + lstrlen(m->text) >= PATHMAX)
        return FALSE;
    *t = 0;
    for (i = 0; i < m->up; i++)
        lstrcat(t, "..\\");
    lstrcat(t, m->text);
    return TRUE;
}

/**
 * @brief Opens a file moniker's file in its server: an object of the file's
 * class is made and has to load it.
 * @param m the file moniker
 * @param bc the bind context, for the mode
 * @param f a factory for the object, or 0 for the class the file belongs to
 * @param iid the interface wanted
 * @param pp receives the object, counted for the caller
 * @return OK, E_CANTOPENFILE or E_BADEXTENSION when there is no file or no
 *         class, E_INTERMEDIATE when the object loads no files, or its error
 */
static HRES file_open(MK FAR *m, BC FAR *bc, FACT FAR *f, RGUID iid, void FAR * FAR *pp)
{
    char t[PATHMAX];
    BINDOPTS o;
    GUID c;
    UNK FAR *u;
    PFILE FAR *p;
    HRES h;
    if (!*m->text)
        return E_ARG;
    if (!file_name(m, t))
        return E_CANTOPENFILE;
    if (f)
        h = f->v->CreateInstance(f, 0, &iid_unknown, (void FAR * FAR *)&u);
    else {
        TRY(GETCLASSFILE(t, &c));
        UPDATECLSID(&c);
        h = COCREATEINSTANCE(&c, 0, 5, &iid_unknown, (void FAR * FAR *)&u);
    }
    if (BAD(h))
        return h;
    if (BAD(QUERY(u, &iid_pfile, &p)))
        h = E_INTERMEDIATE;
    else {
        o.size = sizeof o;
        h = bc->v->GetBindOptions(bc, &o);
        if (!BAD(h))
            h = p->v->Load(p, t, o.mode);
        RELEASE(p);
        if (!BAD(h))
            h = QUERY(u, iid, pp);
    }
    RELEASE(u);
    return h;
}

/** What keeps a container locked until the bind context lets go of it. */
typedef struct LOCK { const void FAR *v; DWORD refs; CONT FAR *c; } LOCK;

/**
 * @brief QueryInterface of a container's lock: IUnknown only.
 * @param k the lock
 * @param iid the interface asked for
 * @param pp receives the lock, counted once more, or 0
 * @return OK or E_NOIFACE
 */
static HRES METHOD l_query(LOCK FAR *k, RGUID iid, void FAR * FAR *pp)
{
    *pp = 0;
    if (!same_guid(iid, &iid_unknown))
        return E_NOIFACE;
    k->refs++;
    *pp = k;
    return OK;
}

/**
 * @brief AddRef of a container's lock.
 * @param k the lock
 * @return the new count
 */
static DWORD METHOD l_addref(LOCK FAR *k)
{
    return ++k->refs;
}

/**
 * @brief Release of a container's lock: with the last one the container is
 * unlocked and released.
 * @param k the lock
 * @return the new count
 */
static DWORD METHOD l_release(LOCK FAR *k)
{
    DWORD n = --k->refs;
    if (!n) {
        k->c->v->LockContainer(k->c, FALSE);
        RELEASE(k->c);
        task_free(k);
    }
    return n;
}
#define F(f) ((const void FAR *)(f))
static const void FAR *const lock_v[3] = { F(l_query), F(l_addref), F(l_release) };

/**
 * @brief Gets the container an item is in, and keeps it locked as long as the
 * bind context has it registered.
 * @param bc the bind context
 * @param left the moniker of the container
 * @param pp receives its IOleItemContainer, counted for the caller
 * @return OK, E_MEMORY, or the error of binding
 */
static HRES container(BC FAR *bc, IMON FAR *left, CONT FAR * FAR *pp)
{
    LOCK FAR *k;
    HRES h;
    TRY(left->v->BindToObject(left, bc, 0, &iid_itemcont, (void FAR * FAR *)pp));
    k = (LOCK FAR *)task_new(sizeof *k);
    h = k ? QUERY(*pp, &iid_container, &k->c) : E_MEMORY;
    if (BAD(h)) {
        task_free(k);
        RELEASE(*pp);
        return h;
    }
    k->v = lock_v;
    k->refs = 1;
    k->c->v->LockContainer(k->c, TRUE);
    h = bc->v->RegisterObjectBound(bc, (UNK FAR *)k);
    l_release(k);
    if (BAD(h))
        RELEASE(*pp);
    return h;
}

/**
 * @brief How long an item's server may take, by the bind context's deadline.
 * (As Microsoft's: the number is taken as milliseconds from now.)
 * @param bc the bind context
 * @return BINDSPEED_INDEFINITE 1, _MODERATE 2 or _IMMEDIATE 3
 */
static DWORD speed(BC FAR *bc)
{
    BINDOPTS o;
    o.size = sizeof o;
    if (BAD(bc->v->GetBindOptions(bc, &o)) || !o.deadline)
        return 1;
    return o.deadline < 2500 ? 3 : 2;
}

/**
 * @brief Asks the running object table for a moniker's object.
 * @param bc the bind context
 * @param m the moniker
 * @param iid the interface wanted
 * @param pp receives the object, counted for the caller
 * @param found set to TRUE when the object is running
 * @return the result of asking it for the interface
 */
static HRES running(BC FAR *bc, IMON FAR *m, RGUID iid, void FAR * FAR *pp, BOOL FAR *found)
{
    ROT FAR *r;
    UNK FAR *u;
    HRES h = bc->v->GetRunningObjectTable(bc, &r);
    *found = FALSE;
    if (BAD(h))
        return h;
    h = r->v->GetObject(r, m, &u);
    RELEASE(r);
    if (h != OK)
        return h;
    *found = TRUE;
    h = QUERY(u, iid, pp);
    RELEASE(u);
    return h;
}

/**
 * @brief What the last part of a composite has on its left.
 * @param m the composite
 * @param left what is left of the composite, or 0
 * @param pp receives all but the last part, behind left, counted for the caller
 * @return OK or an error
 */
static HRES before_last(MK FAR *m, IMON FAR *left, IMON FAR * FAR *pp)
{
    IMON FAR *m2;
    HRES h;
    *pp = 0;
    if (!m->n)
        return E_UNEXPECTED;
    TRY(some(m->part, m->n - 1, &m2));
    if (!left) {
        *pp = m2;
        return OK;
    }
    h = mk_compose(left, m2, pp);
    if (m2)
        RELEASE(m2);
    return h;
}
#define LAST(m) ((m)->part[(m)->n - 1])

/**
 * @brief IMoniker's BindToObject: gets the object, and starts its server when it
 * is not running.
 * @param m the moniker
 * @param bc the bind context
 * @param left what is left of the moniker, or 0
 * @param iid the interface wanted
 * @param pp receives the object, counted for the caller, or 0
 * @return OK, E_ARG, E_NOTIMPL for an anti moniker, or what went wrong on the
 *         way: E_CANTOPENFILE, E_BADEXTENSION, E_NOOBJECT, E_NOIFACE, ...
 */
static HRES METHOD m_bind(MK FAR *m, BC FAR *bc, IMON FAR *left, RGUID iid, void FAR * FAR *pp)
{
    CONT FAR *c;
    FACT FAR *f;
    IMON FAR *l;
    BOOL found;
    HRES h;
    OUT0(pp);
    if (!VALID(bc) || !ISVALIDIID(iid) || (left && !VALID(left)))
        return E_ARG;
    switch (m->kind) {
    case K_ANTI:
        return E_NOTIMPL;
    case K_POINTER:
        return QUERY(m->obj, iid, pp);
    case K_ITEM:
        if (!left || !m->text)
            return E_ARG;
        TRY(container(bc, left, &c));
        h = c->v->GetObject(c, m->text, speed(bc), bc, iid, pp);
        RELEASE(c);
        return h;
    case K_FILE:
        if (left) {                     /* (a class: it makes the object) */
            TRY(left->v->BindToObject(left, bc, 0, &iid_factory, (void FAR * FAR *)&f));
            h = file_open(m, bc, f, iid, pp);
            RELEASE(f);
            return h;
        }
        h = running(bc, MON(m), iid, pp, &found);
        return found ? h : file_open(m, bc, 0, iid, pp);
    }
    if (!left) {
        h = running(bc, MON(m), iid, pp, &found);
        if (found)
            return h;
    }
    TRY(before_last(m, left, &l));
    h = LAST(m)->v->BindToObject(LAST(m), bc, l, iid, pp);
    if (l)
        RELEASE(l);
    return h;
}

/**
 * @brief IMoniker's BindToStorage: gets what an object is stored in. (For a
 * file's IStream Microsoft's says OK and gives none.)
 * @param m the moniker
 * @param bc the bind context, whose mode the storage is opened with
 * @param left what is left of the moniker, or 0
 * @param iid the interface wanted: IStorage for a file; whatever the container
 *         has for an item
 * @param pp receives the storage, counted for the caller, or 0
 * @return OK, E_ARG, E_NOTIMPL for an anti moniker, E_NOSTORAGE, E_NOIFACE, or
 *         another error
 */
static HRES METHOD m_storage(MK FAR *m, BC FAR *bc, IMON FAR *left, RGUID iid, void FAR * FAR *pp)
{
    char t[PATHMAX];
    BINDOPTS o;
    CONT FAR *c;
    IMON FAR *l;
    HRES h;
    OUT0(pp);
    if (!VALID(bc) || !ISVALIDIID(iid) || (left && !VALID(left)))
        return E_ARG;
    switch (m->kind) {
    case K_ANTI:
        return E_NOTIMPL;
    case K_POINTER:
        return QUERY(m->obj, iid, pp);
    case K_ITEM:
        if (!left || !m->text)
            return E_ARG;
        TRY(container(bc, left, &c));
        h = c->v->GetObjectStorage(c, m->text, bc, iid, pp);
        RELEASE(c);
        return h;
    case K_FILE:
        if (same_guid(iid, &iid_stream))
            return E_NOSTORAGE;
        if (same_guid(iid, &iid_lockbytes))
            return E_FAIL;
        if (!same_guid(iid, &iid_storage))
            return E_NOIFACE;
        o.size = sizeof o;
        TRY(bc->v->GetBindOptions(bc, &o));
        return file_name(m, t) ? STGOPENSTORAGE(t, 0, o.mode, 0, 0, (STG FAR * FAR *)pp) : E_CANTOPENFILE;
    }
    TRY(before_last(m, left, &l));
    h = LAST(m)->v->BindToStorage(LAST(m), bc, l, iid, pp);
    if (l)
        RELEASE(l);
    return h;
}

/**
 * @brief IMoniker's IsRunning.
 * @param m the moniker
 * @param bc the bind context
 * @param left what is left of the moniker, or 0
 * @param just a moniker that has just been registered, or 0: then the question
 *         is only whether it is this one
 * @return OK when the object is running, NO (S_FALSE) when not, or an error
 */
static HRES METHOD m_running(MK FAR *m, BC FAR *bc, IMON FAR *left, IMON FAR *just)
{
    CONT FAR *c;
    ROT FAR *r;
    IMON FAR *all;
    HRES h;
    if (!VALID(bc))
        return E_ARG;
    if (m->kind == K_ANTI)
        return NO;
    if (m->kind == K_POINTER)
        return OK;
    TRY(mk_compose(left, MON(m), &all));
    if (!all)
        return NO;
    if (just)
        h = just->v->IsEqual(just, all);
    else {
        h = bc->v->GetRunningObjectTable(bc, &r);
        if (!BAD(h)) {
            h = r->v->IsRunning(r, all);
            RELEASE(r);
        }
    }
    RELEASE(all);
    if (h == OK || just || m->kind == K_FILE)
        return h;
    if (m->kind == K_ITEM) {
        if (!left || !m->text || left->v->IsRunning(left, bc, 0, 0) != OK)
            return NO;
        TRY(container(bc, left, &c));
        h = c->v->IsRunning(c, m->text);
        RELEASE(c);
        return h;
    }
    TRY(before_last(m, left, &all));
    h = LAST(m)->v->IsRunning(LAST(m), bc, all, 0);
    if (all)
        RELEASE(all);
    return h;
}

/**
 * @brief IMoniker's GetTimeOfLastChange: from the running object table, else the
 * file's own time.
 * @param m the moniker
 * @param bc the bind context
 * @param left what is left of the moniker, or 0
 * @param t receives the time
 * @return OK, E_NOOBJECT when there is no file, E_NOTBINDABLE for an item alone,
 *         E_NOTIMPL for anti and pointer monikers, or E_ARG
 */
static HRES METHOD m_time(MK FAR *m, BC FAR *bc, IMON FAR *left, DWORD FAR *t)
{
    char name[PATHMAX];
    WORD date, time, bad;
    ROT FAR *r;
    IMON FAR *all;
    HFILE f;
    HRES h;
    if (!VALID(bc) || !WPTR(t, 8))
        return E_ARG;
    if (m->kind == K_ANTI || m->kind == K_POINTER)
        return E_NOTIMPL;
    if (m->kind == K_ITEM && !left)
        return E_NOTBINDABLE;
    TRY(mk_compose(left, MON(m), &all));
    h = bc->v->GetRunningObjectTable(bc, &r);
    if (!BAD(h)) {
        h = all ? r->v->GetTimeOfLastChange(r, all, t) : E_UNAVAILABLE;
        RELEASE(r);
    }
    if (h != OK) {
        if (m->kind == K_ITEM)
            h = left->v->GetTimeOfLastChange(left, bc, 0, t);
        else if (m->kind == K_COMPOSITE) {
            IMON FAR *l;
            h = before_last(m, left, &l);
            if (!BAD(h)) {
                h = LAST(m)->v->GetTimeOfLastChange(LAST(m), bc, l, t);
                if (l)
                    RELEASE(l);
            }
        } else {
            h = E_NOOBJECT;
            f = KIND(all) == K_FILE && file_name((MK FAR *)all, name) ? _lopen(name, OF_READ | OF_SHARE_DENY_NONE) : HFILE_ERROR;
            if (f != HFILE_ERROR) {
                bad = dos_filetime((WORD)f, &date, &time);
                _lclose(f);
                if (!bad && CODOSDATETIMETOFILETIME(date, time, t))
                    h = OK;
            }
        }
    }
    if (all)
        RELEASE(all);
    return h;
}

/**
 * @brief IMoniker's Reduce: a simpler moniker for the same. Only what others'
 * classes have in a composite can be one.
 * @param m the moniker
 * @param bc the bind context
 * @param how MKRREDUCE_
 * @param left what is left of the moniker, left as it is; or 0
 * @param pp receives the simpler one, or this one, counted for the caller
 * @return OK, S_REDUCED when it is this one, or an error
 */
static HRES METHOD m_reduce(MK FAR *m, BC FAR *bc, DWORD how, IMON FAR * FAR *left, IMON FAR * FAR *pp)
{
    IMON FAR *all = 0, FAR *one, FAR *both;
    BOOL other = FALSE;
    WORD i;
    HRES h;
    (void)left;
    OUT0(pp);
    if (!VALID(bc))
        return E_ARG;
    for (i = 0; i < m->n; i++) {
        IMON FAR *l = all;
        one = 0;
        h = OURS(m->part[i]) ? S_REDUCED : m->part[i]->v->Reduce(m->part[i], bc, how, l ? &l : 0, &one);
        if (h == S_REDUCED && !one) {
            one = m->part[i];
            ADDREF(one);
        } else if (h == OK)
            other = TRUE;
        if (!BAD(h)) {
            h = mk_compose(all, one, &both);
            if (one)
                RELEASE(one);
        }
        if (all)
            RELEASE(all);
        if (BAD(h))
            return h;
        all = both;
    }
    if (other) {
        *pp = all;
        return OK;
    }
    if (all)
        RELEASE(all);
    *pp = MON(m);
    m->refs++;
    return S_REDUCED;
}

/* ---- put together, compared ---- */

/**
 * @brief Puts a path behind another.
 * @param a the left file moniker
 * @param b the right one
 * @param pp receives the result
 * @return OK, E_SYNTAX when the right one is absolute, E_UNEXPECTED when it goes
 *         above the left one's root, or E_MEMORY
 */
static HRES file_compose(MK FAR *a, MK FAR *b, IMON FAR * FAR *pp)
{
    char t[PATHMAX];
    DWORD i, up = a->up;
    BOOL root = absolute(a->text);
    if (!b->up && !*b->text) {
        *pp = MON(a);
        ADDREF(a);
        return OK;
    }
    if (!a->up && !*a->text) {
        *pp = MON(b);
        ADDREF(b);
        return OK;
    }
    if (absolute(b->text))
        return E_SYNTAX;
    lstrcpyn(t, a->text, PATHMAX);
    for (i = 0; i < b->up; i++)
        if (!path_up(t)) {
            if (root)
                return E_UNEXPECTED;
            up++;
        }
    if (lstrlen(t) + lstrlen(b->text) + 1 >= PATHMAX)
        return E_UNEXPECTED;
    if (*t && t[lstrlen(t) - 1] != '\\')
        lstrcat(t, "\\");
    lstrcat(t, b->text);
    *pp = file_new(up, t);
    return *pp ? OK : E_MEMORY;
}

/**
 * @brief IMoniker's ComposeWith: another moniker put behind this one.
 * @param m the moniker
 * @param right the other
 * @param only TRUE to fail when a generic composite would be needed
 * @param pp receives the result, counted for the caller, or 0 when nothing is
 *         left
 * @return OK, E_NEEDGENERIC, E_ARG, or another error
 */
static HRES METHOD m_compose(MK FAR *m, IMON FAR *right, BOOL only, IMON FAR * FAR *pp)
{
    MK FAR *r = (MK FAR *)right;
    OUT0(pp);
    if (!VALID(right))
        return E_ARG;
    if (m->kind != K_COMPOSITE) {
        if (KIND(right) == K_ANTI) {
            if (m->kind == K_ANTI)
                return anti_new(m->up + r->up, pp);
            return r->up > 1 ? anti_new(r->up - 1, pp) : OK;
        }
        if (m->kind == K_FILE && KIND(right) == K_FILE)
            return file_compose(m, r, pp);
        if (only)
            return E_NEEDGENERIC;
    }
    return mk_compose(MON(m), right, pp);
}

/**
 * @brief IMoniker's Enum: the parts of a composite.
 * @param m the moniker
 * @param forward TRUE from left to right, FALSE from right to left
 * @param pp receives the enumerator, or 0 for the other classes, which have no
 *         parts
 * @return OK, E_NOTIMPL for a pointer moniker, E_ARG or E_MEMORY
 */
static HRES METHOD m_enum(MK FAR *m, BOOL forward, ENUMMON FAR * FAR *pp)
{
    OUT0(pp);
    if (m->kind == K_POINTER)
        return E_NOTIMPL;
    return m->kind == K_COMPOSITE ? enum_new(m->part, m->n, forward, pp) : OK;
}

/**
 * @brief IMoniker's IsEqual. Small and capital letters are the same.
 * @param m the moniker
 * @param o the other
 * @return OK when they are equal, NO (S_FALSE) when not, or E_ARG
 */
static HRES METHOD m_equal(MK FAR *m, IMON FAR *o)
{
    MK FAR *b = (MK FAR *)o;
    WORD i;
    if (!VALID(o))
        return E_ARG;
    if (KIND(o) != m->kind)
        return NO;
    switch (m->kind) {
    case K_FILE:
        return m->up == b->up && !lstrcmpi(m->text, b->text) ? OK : NO;
    case K_ITEM:
        return !lstrcmpi(m->text ? m->text : (LPSTR)"", b->text ? b->text : (LPSTR)"") ? OK : NO;
    case K_ANTI:
        return m->up == b->up ? OK : NO;
    case K_POINTER:
        return m->obj == b->obj ? OK : NO;
    }
    if (m->n != b->n)
        return NO;
    for (i = 0; i < m->n; i++)
        if (m->part[i]->v->IsEqual(m->part[i], b->part[i]) != OK)
            return NO;
    return OK;
}

/**
 * @brief IMoniker's Hash: the same number for equal monikers.
 * @param m the moniker
 * @param out receives the number
 * @return OK, E_ARG, or a part's error
 */
static HRES METHOD m_hash(MK FAR *m, DWORD FAR *out)
{
    DWORD h = 0, one;
    WORD i;
    if (!WPTR(out, 4))
        return E_ARG;
    switch (m->kind) {
    case K_FILE:
        h = text_hash((WORD)m->up, m->text);
        break;
    case K_ITEM:
        h = m->text ? text_hash(0, m->text) : 0;
        break;
    case K_ANTI:
        h = m->up + 0x80000000L;
        break;
    case K_POINTER:
        h = (DWORD)m->obj;
    }
    for (i = 0; i < m->n; i++) {
        TRY(m->part[i]->v->Hash(m->part[i], &one));
        h ^= one;
    }
    *out = h;
    return OK;
}

/**
 * @brief IMoniker's Inverse: what, put behind this moniker, leaves nothing.
 * @param m the moniker
 * @param pp receives an anti moniker, counted for the caller, or 0
 * @return OK, E_NOINVERSE for an anti moniker and what begins with one, E_ARG or
 *         E_MEMORY
 */
static HRES METHOD m_inverse(MK FAR *m, IMON FAR * FAR *pp)
{
    OUT0(pp);
    if (m->kind == K_ANTI || (m->n && KIND(m->part[0]) == K_ANTI))
        return E_NOINVERSE;
    return anti_new(m->n ? m->n : 1, pp);
}

/**
 * @brief IMoniker's CommonPrefixWith: what this moniker and another begin with
 * both.
 * @param m the moniker
 * @param o the other
 * @param pp receives the prefix, counted for the caller, or 0
 * @return S_US when they are equal, S_ME or S_HIM when one is the prefix of the
 *         other, OK for something shorter, E_NOPREFIX, or another error
 */
static HRES METHOD m_common(MK FAR *m, IMON FAR *o, IMON FAR * FAR *pp)
{
    OUT0(pp);
    if (!VALID(o))
        return E_ARG;
    return m->kind == K_COMPOSITE || KIND(o) == K_COMPOSITE ? list_common(MON(m), o, pp) : leaf_common(m, o, pp);
}

/**
 * @brief IMoniker's RelativePathTo: what, put behind this moniker, gives
 * another. (Microsoft's does not count what it takes from a composite.)
 * @param m the moniker
 * @param o the other
 * @param pp receives the way, counted for the caller, or 0
 * @return OK, S_HIM when the way is the other moniker itself, E_NOTBINDABLE for
 *         items, E_NOTIMPL for pointer monikers, E_UNEXPECTED, or another error
 */
static HRES METHOD m_way(MK FAR *m, IMON FAR *o, IMON FAR * FAR *pp)
{
    OUT0(pp);
    if (!VALID(o))
        return E_ARG;
    if (m->kind == K_ITEM)
        return E_NOTBINDABLE;
    if (m->kind == K_POINTER)
        return E_NOTIMPL;
    if (m->kind == K_COMPOSITE || (m->kind == K_FILE && KIND(o) == K_COMPOSITE))
        return list_way(MON(m), o, pp);
    if (m->kind == K_FILE && KIND(o) == K_FILE)
        return file_way(m, (MK FAR *)o, pp);
    *pp = o;
    ADDREF(o);
    return S_HIM;
}

/* ---- names ---- */

/**
 * @brief IMoniker's GetDisplayName: the moniker as a text a user can read.
 * @param m the moniker
 * @param bc the bind context
 * @param left what is left of the moniker, or 0; a composite's text has it, too
 * @param pp receives the text, which the caller frees, or 0
 * @return OK, E_NOTIMPL for a pointer moniker, E_ARG or E_MEMORY
 */
static HRES METHOD m_name(MK FAR *m, BC FAR *bc, IMON FAR *left, LPSTR FAR *pp)
{
    LPSTR t, one;
    DWORD i, n;
    HRES h;
    OUT0(pp);
    if (!VALID(bc))
        return E_ARG;
    switch (m->kind) {
    case K_POINTER:
        return E_NOTIMPL;
    case K_ITEM:
        t = (LPSTR)task_new((m->delim ? lstrlen(m->delim) : 0) + (m->text ? lstrlen(m->text) : 0) + 1);
        if (!t)
            return E_MEMORY;
        lstrcpy(t, m->delim ? m->delim : (LPSTR)"");
        lstrcat(t, m->text ? m->text : (LPSTR)"");
        *pp = t;
        return OK;
    case K_FILE:
    case K_ANTI:
        n = m->up * 3 + (m->text ? lstrlen(m->text) : 0) + 1;
        t = n < 0x8000 ? (LPSTR)task_new((WORD)n) : 0;
        if (!t)
            return E_MEMORY;
        for (i = 0; i < m->up; i++)
            lstrcpy(t + (WORD)i * 3, "..\\");
        if (m->text)
            lstrcat(t, m->text);
        *pp = t;
        return OK;
    }
    t = 0;
    for (i = 0; i <= m->n; i++) {
        IMON FAR *x = i ? m->part[(WORD)i - 1] : left;
        LPSTR both;
        if (!x)
            continue;
        h = x->v->GetDisplayName(x, bc, 0, &one);
        both = BAD(h) ? 0 : (LPSTR)task_new((t ? lstrlen(t) : 0) + lstrlen(one) + 1);
        if (!BAD(h)) {
            if (both) {
                lstrcpy(both, t ? t : (LPSTR)"");
                lstrcat(both, one);
            } else
                h = E_MEMORY;
            task_free(one);
        }
        task_free(t);
        if (BAD(h))
            return h;
        t = both;
    }
    *pp = t;
    return OK;
}

/**
 * @brief IMoniker's ParseDisplayName: has the object read the rest of a text
 * that began with this moniker.
 * @param m the moniker
 * @param bc the bind context
 * @param left what is left of the moniker, or 0
 * @param s the rest of the text
 * @param eaten receives how many characters were used
 * @param pp receives the moniker for them, counted for the caller, or 0
 * @return OK, E_SYNTAX, E_NOTIMPL for an anti moniker, or the error of binding
 *         to IParseDisplayName or of the object
 */
static HRES METHOD m_parse(MK FAR *m, BC FAR *bc, IMON FAR *left, LPCSTR s, DWORD FAR *eaten, IMON FAR * FAR *pp)
{
    CONT FAR *c;
    IMON FAR *l;
    HRES h;
    OUT0(pp);
    if (!VALID(bc) || !WPTR(eaten, 4))
        return E_ARG;
    switch (m->kind) {
    case K_ANTI:
        return E_NOTIMPL;
    case K_FILE:
        if (left)
            return E_SYNTAX;
        break;
    case K_ITEM:
        if (!left)
            return E_SYNTAX;
        *eaten = 0;
        break;
    case K_COMPOSITE:
        TRY(before_last(m, left, &l));
        *eaten = 0;
        h = LAST(m)->v->ParseDisplayName(LAST(m), bc, l, s, eaten, pp);
        if (l)
            RELEASE(l);
        return h;
    }
    TRY(m_bind(m, bc, left, &iid_parse, (void FAR * FAR *)&c));
    h = c->v->ParseDisplayName(c, bc, s, eaten, pp);
    RELEASE(c);
    return h;
}

/**
 * @brief IMoniker's IsSystemMoniker.
 * @param m the moniker
 * @param out receives which class it is, MKSYS_
 * @return OK or E_ARG
 */
static HRES METHOD m_system(MK FAR *m, DWORD FAR *out)
{
    if (!WPTR(out, 4))
        return E_ARG;
    *out = m->kind;
    return OK;
}

static const void FAR *const mk_v[23] = {
    F(m_query), F(m_addref), F(m_release), F(m_class), F(m_dirty), F(m_load), F(m_save), F(m_size), F(m_bind), F(m_storage),
    F(m_reduce), F(m_compose), F(m_enum), F(m_equal), F(m_hash), F(m_running), F(m_time), F(m_inverse), F(m_common), F(m_way),
    F(m_name), F(m_parse), F(m_system)
};

/* ---- IMarshal: a packet is what Save writes; a composite's has its parts' ---- */

/**
 * @brief IMarshal's QueryInterface: the moniker's.
 * @param p the IMarshal
 * @param iid the interface asked for
 * @param pp receives the interface
 * @return as m_query
 */
static HRES METHOD k_query(void FAR *p, RGUID iid, void FAR * FAR *pp)
{
    return m_query(OF_MAR(p), iid, pp);
}

/**
 * @brief IMarshal's AddRef: the moniker's.
 * @param p the IMarshal
 * @return the new count
 */
static DWORD METHOD k_addref(void FAR *p)
{
    return m_addref(OF_MAR(p));
}

/**
 * @brief IMarshal's Release: the moniker's.
 * @param p the IMarshal
 * @return the new count
 */
static DWORD METHOD k_release(void FAR *p)
{
    return m_release(OF_MAR(p));
}

/**
 * @brief IMarshal's GetUnmarshalClass: the moniker's own class.
 * @param p the IMarshal
 * @param iid not used
 * @param pv not used
 * @param ctx not used
 * @param pctx not used
 * @param flags not used
 * @param out receives the class
 * @return OK or E_ARG
 */
static HRES METHOD k_class(void FAR *p, RGUID iid, void FAR *pv, DWORD ctx, void FAR *pctx, DWORD flags, GUID FAR *out)
{
    (void)iid; (void)pv; (void)ctx; (void)pctx; (void)flags;
    return m_class(OF_MAR(p), out);
}

/**
 * @brief IMarshal's GetMarshalSizeMax.
 * @param p the IMarshal
 * @param iid not used
 * @param pv not used
 * @param ctx not used
 * @param pctx not used
 * @param flags not used
 * @param out receives the bytes
 * @return OK, E_ARG, or E_NOTIMPL for a pointer moniker
 */
static HRES METHOD k_size(void FAR *p, RGUID iid, void FAR *pv, DWORD ctx, void FAR *pctx, DWORD flags, DWORD FAR *out)
{
    MK FAR *m = OF_MAR(p);
    DWORD n[2];
    (void)iid; (void)pv; (void)ctx; (void)pctx; (void)flags;
    if (!WPTR(out, 4))
        return E_ARG;
    TRY(m_size(m, n));
    *out = n[0] + m->n * 48L;           /* (each part with a head, and each pair) */
    return OK;
}

/**
 * @brief IMarshal's MarshalInterface. A composite's packet is two others: all
 * but its last part, and that.
 * @param p the IMarshal
 * @param s the stream the packet goes into
 * @param iid not used
 * @param pv not used
 * @param ctx where the packet goes, passed on
 * @param pctx more about that, passed on
 * @param flags how often it can be read, passed on
 * @return OK, E_NOTIMPL for a pointer moniker, or another error
 */
static HRES METHOD k_marshal(void FAR *p, STM FAR *s, RGUID iid, void FAR *pv, DWORD ctx, void FAR *pctx, DWORD flags)
{
    MK FAR *m = OF_MAR(p);
    IMON FAR *l;
    HRES h;
    (void)iid; (void)pv;
    if (m->kind != K_COMPOSITE)
        return m_save(m, s, FALSE);
    TRY(before_last(m, 0, &l));
    h = COMARSHALINTERFACE(s, &iid_moniker, (UNK FAR *)l, ctx, pctx, flags);
    RELEASE(l);
    return BAD(h) ? h : COMARSHALINTERFACE(s, &iid_moniker, (UNK FAR *)LAST(m), ctx, pctx, flags);
}

/**
 * @brief IMarshal's UnmarshalInterface: what is in the packet becomes this
 * moniker.
 * @param p the IMarshal, of an empty moniker of the packet's class
 * @param s the stream the packet is in
 * @param iid the interface wanted
 * @param pp receives the interface, counted for the caller, or 0
 * @return OK, E_NOIFACE, or the error of reading it
 */
static HRES METHOD k_unmarshal(void FAR *p, STM FAR *s, RGUID iid, void FAR * FAR *pp)
{
    MK FAR *m = OF_MAR(p);
    IMON FAR *a, FAR *b, FAR *both;
    HRES h;
    OUT0(pp);
    if (m->kind != K_COMPOSITE)
        h = m_load(m, s);
    else {
        TRY(COUNMARSHALINTERFACE(s, &iid_moniker, (void FAR * FAR *)&a));
        h = COUNMARSHALINTERFACE(s, &iid_moniker, (void FAR * FAR *)&b);
        if (!BAD(h)) {
            h = mk_compose(a, b, &both);
            RELEASE(b);
            if (!BAD(h) && both) {
                h = adopt(m, both);
                RELEASE(both);
            }
        }
        RELEASE(a);
    }
    return BAD(h) ? h : m_query(m, iid, pp);
}

/**
 * @brief IMarshal's ReleaseMarshalData. A packet holds on to nothing, but those
 * in a composite's can be of other classes: they are gone through.
 * @param p the IMarshal
 * @param s the stream, positioned at the packet
 * @return OK, or the error of reading it
 */
static HRES METHOD k_drop(void FAR *p, STM FAR *s)
{
    MK FAR *m = OF_MAR(p);
    if (m->kind != K_COMPOSITE)
        return m_load(m, s);
    TRY(CORELEASEMARSHALDATA(s));
    return CORELEASEMARSHALDATA(s);
}

/**
 * @brief IMarshal's DisconnectObject. There is nothing to be done, as no
 * connections are kept.
 * @param p not used
 * @param r not used
 * @return OK
 */
static HRES METHOD k_disconnect(void FAR *p, DWORD r)
{
    (void)p; (void)r;
    return OK;
}
static const void FAR *const mar_v[9] = {
    F(k_query), F(k_addref), F(k_release), F(k_class), F(k_size), F(k_marshal), F(k_unmarshal), F(k_drop), F(k_disconnect)
};

/* ---- IEnumMoniker: a list of its own, so nothing can go meanwhile ---- */

typedef struct LIST {
    const void FAR *v;
    DWORD refs;
    WORD  n, at;
    IMON FAR * FAR *m;
} LIST;

/**
 * @brief IEnumMoniker's QueryInterface: IUnknown and IEnumMoniker.
 * @param e the enumerator
 * @param iid the interface asked for
 * @param pp receives the enumerator, counted once more, or 0
 * @return OK, E_NOIFACE or E_ARG
 */
static HRES METHOD e_query(LIST FAR *e, RGUID iid, void FAR * FAR *pp)
{
    static const GUID iid_enum = OLE_GUID(0x102);
    OUT0(pp);
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, &iid_enum))
        return E_NOIFACE;
    e->refs++;
    *pp = e;
    return OK;
}

/**
 * @brief IEnumMoniker's AddRef.
 * @param e the enumerator
 * @return the new count
 */
static DWORD METHOD e_addref(LIST FAR *e)
{
    return ++e->refs;
}

/**
 * @brief IEnumMoniker's Release: with the last one the enumerator goes, and its
 * references to the monikers.
 * @param e the enumerator
 * @return the new count
 */
static DWORD METHOD e_release(LIST FAR *e)
{
    DWORD n = --e->refs;
    if (!n) {
        while (e->n) {
            e->n--;
            RELEASE(e->m[e->n]);
        }
        task_free(e->m);
        task_free(e);
    }
    return n;
}

/**
 * @brief IEnumMoniker's Next.
 * @param e the enumerator
 * @param count how many monikers are wanted
 * @param out receives them, counted for the caller; 0 in the places left over
 * @param got receives how many there were; may be 0
 * @return OK, or NO (S_FALSE) when there were fewer
 */
static HRES METHOD e_next(LIST FAR *e, DWORD count, IMON FAR * FAR *out, DWORD FAR *got)
{
    DWORD k = 0, i;
    if (got)
        *got = 0;
    if (count > 0x3FFF || (count && !WPTR(out, count * 4)))
        return E_ARG;
    for (; k < count && e->at < e->n; k++) {
        out[(WORD)k] = e->m[e->at++];
        ADDREF(out[(WORD)k]);
    }
    for (i = k; i < count; i++)
        out[(WORD)i] = 0;
    if (got)
        *got = k;
    return k == count ? OK : NO;
}

/**
 * @brief IEnumMoniker's Skip.
 * @param e the enumerator
 * @param count how many monikers to leave out
 * @return OK, or NO (S_FALSE) when there were fewer
 */
static HRES METHOD e_skip(LIST FAR *e, DWORD count)
{
    if (count > (DWORD)(e->n - e->at)) {
        e->at = e->n;
        return NO;
    }
    e->at += (WORD)count;
    return OK;
}

/**
 * @brief IEnumMoniker's Reset: begins again with the first.
 * @param e the enumerator
 * @return OK
 */
static HRES METHOD e_reset(LIST FAR *e)
{
    e->at = 0;
    return OK;
}

/**
 * @brief IEnumMoniker's Clone: another enumerator at the same place.
 * (Microsoft's cannot for a composite's.)
 * @param e the enumerator
 * @param pp receives the new one, or 0
 * @return OK, E_ARG or E_MEMORY
 */
static HRES METHOD e_clone(LIST FAR *e, ENUMMON FAR * FAR *pp)
{
    OUT0(pp);
    TRY(enum_new(e->m, e->n, TRUE, pp));
    ((LIST FAR *)*pp)->at = e->at;
    return OK;
}
static const void FAR *const enum_v[7] = {
    F(e_query), F(e_addref), F(e_release), F(e_next), F(e_skip), F(e_reset), F(e_clone)
};

/**
 * @brief Makes an enumerator of monikers.
 * @param m the monikers, which are counted here
 * @param n how many
 * @param forward FALSE to give them from the last to the first
 * @param pp receives the enumerator, with one reference, or 0
 * @return OK or E_MEMORY
 */
HRES enum_new(IMON FAR * FAR *m, WORD n, BOOL forward, ENUMMON FAR * FAR *pp)
{
    LIST FAR *e = (LIST FAR *)task_new(sizeof *e);
    WORD i;
    *pp = 0;
    if (!e)
        return E_MEMORY;
    e->v = enum_v;
    e->refs = 1;
    e->m = (IMON FAR * FAR *)task_new((n + 1) * sizeof *m);
    if (!e->m) {
        task_free(e);
        return E_MEMORY;
    }
    for (i = 0; i < n; i++) {
        e->m[i] = m[forward ? i : n - 1 - i];
        ADDREF(e->m[i]);
    }
    e->n = n;
    *pp = (ENUMMON FAR *)e;
    return OK;
}

/* ---- the functions ---- */

/**
 * @brief Makes an empty moniker for the class object, which Load or
 * UnmarshalInterface fills in.
 * @param clsid1 the first number of the class's identifier
 * @param iid the interface wanted
 * @param pp receives the moniker, counted for the caller, or 0
 * @return OK, E_NOCLASS for a class that is none of these, E_NOIFACE or E_MEMORY
 */
HRES mk_create(DWORD clsid1, RGUID iid, void FAR * FAR *pp)
{
    WORD kind = clsid1 == 0x303 ? K_FILE : clsid1 == 0x304 ? K_ITEM : clsid1 == 0x305 ? K_ANTI : clsid1 == 0x309 ? K_COMPOSITE : 0;
    IMON FAR *m;
    HRES h;
    *pp = 0;
    if (!kind)
        return E_NOCLASS;
    m = kind == K_FILE ? file_new(0, "") : MON(mk_new(kind));
    if (!m)
        return E_MEMORY;
    if (kind == K_ANTI)
        ((MK FAR *)m)->up = 1;
    h = m->v->QueryInterface(m, iid, pp);
    RELEASE(m);
    return h;
}

/**
 * @brief OLE2.28, CreateFileMoniker: a moniker for a file.
 * @param path the file's path. One with a drive, or a backslash at its start, is
 *         made whole; in another .\ is left out and ..\ counted
 * @param pp receives the moniker, counted for the caller, or 0
 * @return OK, E_ARG, or E_MEMORY, as Microsoft's gives it also for a name that
 *         begins with a dot
 */
HRES API CREATEFILEMONIKER(LPCSTR path, IMON FAR * FAR *pp)
{
    char s[PATHMAX], t[PATHMAX];
    LPSTR p;
    DWORD up = 0;
    OUT0(pp);
    if (!path || IsBadStringPtr(path, 0xFFFF) || lstrlen(path) >= PATHMAX - 70)
        return E_ARG;
    lstrcpy(s, path);
    for (p = s; *p; p = AnsiNext(p))
        if (*p == '/')
            *p = '\\';
    p = s;
    if (absolute(s)) {
        path_whole(s, t);
        p = t;
    } else
        while (*p == '.') {
            int n = p[1] == '.' ? 2 : 1;
            if (p[n] && p[n] != '\\')
                return E_MEMORY;
            up += n - 1;
            p += p[n] ? n + 1 : n;
        }
    *pp = file_new(up, p);
    return *pp ? OK : E_MEMORY;
}

/**
 * @brief OLE2.27, CreateItemMoniker: a moniker for something in a container.
 * @param delim what stands before the name in a text, ! for example
 * @param item the name the container knows it by, or 0
 * @param pp receives the moniker, counted for the caller, or 0
 * @return OK, E_ARG or E_MEMORY
 */
HRES API CREATEITEMMONIKER(LPCSTR delim, LPCSTR item, IMON FAR * FAR *pp)
{
    MK FAR *m;
    OUT0(pp);
    if (!delim || IsBadStringPtr(delim, 0xFFFF) || (item && IsBadStringPtr(item, 0xFFFF)))
        return E_ARG;
    m = mk_new(K_ITEM);
    if (!m)
        return E_MEMORY;
    m->delim = text_new(delim);
    m->text = item ? text_new(item) : 0;
    if (!m->delim || (item && !m->text)) {
        m_release(m);
        return E_MEMORY;
    }
    *pp = MON(m);
    return OK;
}

/**
 * @brief OLE2.44, CreateAntiMoniker: a moniker that takes away the part it is
 * put behind.
 * @param pp receives the moniker, counted for the caller, or 0
 * @return OK, E_ARG or E_MEMORY
 */
HRES API CREATEANTIMONIKER(IMON FAR * FAR *pp)
{
    OUT0(pp);
    return anti_new(1, pp);
}

/**
 * @brief OLE2.45, CreatePointerMoniker: a moniker for an object that is there
 * already, good in this task only.
 * @param obj the object, which is counted
 * @param pp receives the moniker, counted for the caller, or 0
 * @return OK, E_ARG or E_MEMORY
 */
HRES API CREATEPOINTERMONIKER(UNK FAR *obj, IMON FAR * FAR *pp)
{
    MK FAR *m;
    OUT0(pp);
    if (!VALID(obj))
        return E_ARG;
    m = mk_new(K_POINTER);
    if (!m)
        return E_MEMORY;
    m->obj = obj;
    ADDREF(obj);
    *pp = MON(m);
    return OK;
}

/**
 * @brief OLE2.29, CreateGenericComposite: puts two monikers together.
 * @param a the left one
 * @param b the right one
 * @param pp receives the result, counted for the caller, or 0 when nothing is
 *         left
 * @return OK, E_ARG, or the error of putting two parts together
 */
HRES API CREATEGENERICCOMPOSITE(IMON FAR *a, IMON FAR *b, IMON FAR * FAR *pp)
{
    OUT0(pp);
    if (!VALID(a) || !VALID(b))
        return E_ARG;
    return mk_compose(a, b, pp);
}

/**
 * @brief OLE2.46, MonikerRelativePathTo: RelativePathTo for classes of monikers
 * that only know their own. Composites are looked at part by part.
 * @param a the moniker to start from
 * @param b the one to get to
 * @param pp receives the way, counted for the caller, or 0
 * @param reserved not looked at
 * @return OK, S_HIM when the way is b itself, or an error
 */
HRES API MONIKERRELATIVEPATHTO(IMON FAR *a, IMON FAR *b, IMON FAR * FAR *pp, BOOL reserved)
{
    (void)reserved;
    OUT0(pp);
    if (!VALID(a) || !VALID(b))
        return E_ARG;
    if (KIND(a) == K_COMPOSITE || KIND(b) == K_COMPOSITE)
        return list_way(a, b, pp);
    *pp = b;
    ADDREF(b);
    return S_HIM;
}

/**
 * @brief OLE2.47, MonikerCommonPrefixWith: CommonPrefixWith for classes of
 * monikers that only know their own. Composites are looked at part by part.
 * @param a the one
 * @param b the other
 * @param pp receives the prefix, counted for the caller, or 0
 * @return as CommonPrefixWith; always E_NOPREFIX when neither is a composite
 */
HRES API MONIKERCOMMONPREFIXWITH(IMON FAR *a, IMON FAR *b, IMON FAR * FAR *pp)
{
    OUT0(pp);
    if (!VALID(a) || !VALID(b))
        return E_ARG;
    return KIND(a) == K_COMPOSITE || KIND(b) == K_COMPOSITE ? list_common(a, b, pp) : E_NOPREFIX;
}
