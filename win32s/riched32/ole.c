/**
 * @file ole.c
 * @brief w16's RICHED32: the IRichEditOle EM_GETOLEINTERFACE gives.
 *
 * 3.1's Win32s's RICHEDIT gives one (W32RE: EM_GETOLEINTERFACE TRUE and an
 * interface whose GetObjectCount and GetLinkCount are 0). w16's holds no
 * objects yet: it answers IUnknown and IRichEditOle
 * ({00020D00-0000-0000-C000-000000000046}), counts nothing, and its other
 * methods are E_NOTIMPL.
 * Not done yet: OLE objects in the text (InsertObject, drawing them, RTF's
 * \object).
 */
#include "re.h"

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

/* the methods with arguments: none does anything yet */
static unsigned long __stdcall getclientsite(REOLE *t, void **o)
{
    (void)t;
    if (o)
        *o = 0;
    return E_NOTIMPL_;
}

static unsigned long __stdcall getobject(REOLE *t, LONG i, void *o, DWORD f)
{
    (void)t, (void)i, (void)o, (void)f;
    return 0x80070057UL;                /* (no object i) */
}

static unsigned long __stdcall insertobject(REOLE *t, void *o)
{
    (void)t, (void)o;
    return E_NOTIMPL_;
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
    (void *)qi, (void *)addref, (void *)release, (void *)getclientsite, (void *)count0, (void *)count0,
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
