/**
 * @file help.c
 * @brief Small things on streams, storages, files and data: classes, texts, the
 *        streams \1CompObj and \1Ole, STGMEDIUM, copies of clipboard data.
 */
#include "o2.h"

/* ---- streams read and written whole ---- */

HRES stm_read(STM FAR *s, void FAR *p, DWORD n)
{
    DWORD got = 0;
    TRY(s->v->Read(s, p, n, &got));
    return got == n ? OK : E_READFAULT;
}
HRES stm_write(STM FAR *s, const void FAR *p, DWORD n)
{
    DWORD got = 0;
    TRY(s->v->Write(s, p, n, &got));
    return got == n ? OK : E_FAIL;
}

/** @brief OLE2.18 */
HRES API READCLASSSTG(STG FAR *g, GUID FAR *out)
{
    STAT st;
    if (!VALID(g) || !WPTR(out, 16))
        return E_ARG;
    TRY(g->v->Stat(g, &st, 1));
    *out = st.clsid;
    return OK;
}
/** @brief OLE2.19 */
HRES API WRITECLASSSTG(STG FAR *g, RGUID c)
{
    if (!VALID(g) || !ISVALIDIID(c))
        return E_ARG;
    return g->v->SetClass(g, c);
}
/** @brief OLE2.20 */
HRES API READCLASSSTM(STM FAR *s, GUID FAR *out)
{
    HRES h;
    if (!VALID(s) || !WPTR(out, 16))
        return E_ARG;
    h = stm_read(s, out, 16);
    if (BAD(h))
        *out = guid_null;
    return h;
}
/** @brief OLE2.21 */
HRES API WRITECLASSSTM(STM FAR *s, RGUID c)
{
    if (!VALID(s) || !ISVALIDIID(c))
        return E_ARG;
    return stm_write(s, c, 16);
}

/** @brief OLE2.24: an object's class, then what it writes. */
HRES API OLESAVETOSTREAM(PSTM FAR *p, STM FAR *s)
{
    GUID c;
    if (!VALID(p) || !VALID(s))
        return E_ARG;
    TRY(p->v->GetClassID(p, &c));
    TRY(WRITECLASSSTM(s, &c));
    return p->v->Save(p, s, TRUE);
}
/** @brief OLE2.25 */
HRES API OLELOADFROMSTREAM(STM FAR *s, RGUID iid, void FAR * FAR *pp)
{
    GUID c;
    PSTM FAR *p;
    HRES h;
    OUT0(pp);
    if (!VALID(s) || !ISVALIDIID(iid))
        return E_ARG;
    TRY(READCLASSSTM(s, &c));
    TRY(COCREATEINSTANCE(&c, 0, 5, &iid_pstream, (void FAR * FAR *)&p));
    h = p->v->Load(p, s);
    if (!BAD(h))
        h = QUERY(p, iid, pp);
    RELEASE(p);
    return h;
}

/* ---- texts: their length with the NUL, then they ---- */

/** @brief OLE2.33. @param pp receives the text, the caller's; 0 for none */
HRES API READSTRINGSTREAM(STM FAR *s, LPSTR FAR *pp)
{
    DWORD n;
    LPSTR t;
    HRES h;
    *pp = 0;
    TRY(stm_read(s, &n, 4));
    if (!n)
        return OK;
    if (n > 0x7FFF)
        return E_FAIL;
    t = (LPSTR)task_new((WORD)n);
    if (!t)
        return E_MEMORY;
    h = stm_read(s, t, n);
    if (BAD(h)) {
        task_free(t);
        return h;
    }
    t[(WORD)n - 1] = 0;
    *pp = t;
    return OK;
}
/** @brief OLE2.34 */
HRES API WRITESTRINGSTREAM(STM FAR *s, LPCSTR t)
{
    DWORD n = t ? lstrlen(t) + 1 : 0;
    TRY(stm_write(s, &n, 4));
    return n ? stm_write(s, t, n) : OK;
}

/** @brief OLE2.43 */
HRES API OPENORCREATESTREAM(STG FAR *g, LPCSTR name, STM FAR * FAR *pp)
{
    HRES h = g->v->CreateStream(g, name, M_RWX, 0, 0, pp);
    return h == E_EXISTS ? g->v->OpenStream(g, name, 0, M_RWX, 0, pp) : h;
}

/* ---- \1CompObj: what a storage's object is called, and its format ---- */

static const char s_compobj[] = "\1CompObj", s_ole[] = "\1Ole";

/** @brief A clipboard format: 0, -1 and a number, or the length of its name. */
static HRES format_out(STM FAR *s, WORD cf)
{
    DWORD d[2];
    char name[256];
    if (cf >= 0xC000) {
        if (!GetClipboardFormatName(cf, name, sizeof name))
            return E_CLIPFORMAT;
        return WRITESTRINGSTREAM(s, name);
    }
    d[0] = cf ? 0xFFFFFFFFL : 0;
    d[1] = cf;
    return stm_write(s, d, cf ? 8 : 4);
}
static HRES format_in(STM FAR *s, WORD FAR *cf)
{
    DWORD n;
    char name[256];
    *cf = 0;
    TRY(stm_read(s, &n, 4));
    if (!n)
        return OK;
    if (n == 0xFFFFFFFFL || n == 0xFFFFFFFEL) {
        DWORD v;
        TRY(stm_read(s, &v, 4));
        if (n == 0xFFFFFFFEL)
            return S_MACFORMAT;
        *cf = (WORD)v;
        return OK;
    }
    if (n > sizeof name)
        return E_CLIPFORMAT;
    TRY(stm_read(s, name, n));
    name[(WORD)n - 1] = 0;
    *cf = RegisterClipboardFormat(name);
    return *cf ? OK : E_CLIPFORMAT;
}

/** @brief OLE2.75 */
HRES API WRITEFMTUSERTYPESTG(STG FAR *g, WORD cf, LPCSTR type)
{
    struct { DWORD mark, version, rest; GUID clsid; } head;
    const DWORD none = 0;
    STM FAR *s;
    LPSTR id = 0;
    HRES h;
    if (!VALID(g))
        return E_ARG;
    head.mark = 0xFFFE0001L;
    head.version = LOWORD(GetVersion());
    head.rest = 0xFFFFFFFFL;
    TRY(READCLASSSTG(g, &head.clsid));
    TRY(g->v->CreateStream(g, s_compobj, M_RWX | 0x1000, 0, 0, &s));
    h = stm_write(s, &head, sizeof head);
    if (!BAD(h))
        h = WRITESTRINGSTREAM(s, type);
    if (!BAD(h))
        h = format_out(s, cf);
    if (!BAD(h)) {
        if (BAD(PROGIDFROMCLSID(&head.clsid, &id)))
            id = 0;
        h = WRITESTRINGSTREAM(s, id);
        if (!BAD(h) && id)                  /* (only behind a name, as Microsoft's) */
            h = stm_write(s, &none, 4);
        task_free(id);
    }
    RELEASE(s);
    return h;
}

/** @brief OLE2.74. Microsoft's refuses a stream another version of Windows has
 * written (DV_E_CLIPFORMAT): a document from there would have no type here. */
HRES API READFMTUSERTYPESTG(STG FAR *g, WORD FAR *pcf, LPSTR FAR *ptype)
{
    BYTE head[28];
    WORD cf = 0;
    LPSTR type = 0;
    STM FAR *s;
    HRES h;
    if (!VALID(g) || (pcf && !WPTR(pcf, 2)) || (ptype && !WPTR(ptype, 4)))
        return E_ARG;
    if (pcf)
        *pcf = 0;
    if (ptype)
        *ptype = 0;
    TRY(g->v->OpenStream(g, s_compobj, 0, 0x10, 0, &s));
    h = stm_read(s, head, sizeof head);
    if (!BAD(h) && *(DWORD FAR *)head != 0xFFFE0001L)
        h = E_CLIPFORMAT;
    if (!BAD(h))
        h = READSTRINGSTREAM(s, &type);
    if (!BAD(h))
        h = format_in(s, &cf);
    RELEASE(s);
    if (!BAD(h) && pcf)
        *pcf = cf;
    if (!BAD(h) && ptype)
        *ptype = type;
    else
        task_free(type);
    return h;
}

/* ---- \1Ole: what sort of object it is ---- */

typedef struct OLEHEAD { DWORD version, flags, update, reserved, moniker; } OLEHEAD;
#define OLE_VERSION 0x02000001L
#define FL_DOCUMENT 2L
#define FL_CONVERT  4L

/** @brief A storage's \1Ole bits as they are, whoever wrote them. @return 0
 * when it has none */
static DWORD bits_get(STG FAR *g)
{
    OLEHEAD o;
    STM FAR *s;
    HRES h;
    if (BAD(g->v->OpenStream(g, s_ole, 0, 0x10, 0, &s)))
        return 0;
    h = stm_read(s, &o, sizeof o);
    RELEASE(s);
    return BAD(h) ? 0 : o.flags;
}

/** @brief OLE2.65. The bits that are there stay. reserved goes nowhere, as in
 * Microsoft's. (An object's link and moniker: with the objects, to come.)
 * @param ps receives the stream, open behind what is written, or 0 */
HRES API WRITEOLESTG(STG FAR *g, UNK FAR *obj, DWORD reserved, STM FAR * FAR *ps)
{
    OLEHEAD o = { OLE_VERSION, 0, 0, 0, 0 };
    STM FAR *s;
    HRES h;
    (void)obj;
    (void)reserved;
    if (ps)
        *ps = 0;
    if (!VALID(g))
        return E_ARG;
    o.flags = bits_get(g);
    TRY(OPENORCREATESTREAM(g, s_ole, &s));
    h = s->v->SetSize(s, sizeof o, 0);
    if (!BAD(h))
        h = stm_write(s, &o, sizeof o);
    if (BAD(h) || !ps)
        RELEASE(s);
    else
        *ps = s;
    return h;
}

/** @brief OLE2.66. Each output can be 0. @param pmk the moniker: none yet */
HRES API READOLESTG(STG FAR *g, DWORD FAR *flags, DWORD FAR *update, DWORD FAR *reserved, void FAR * FAR *pmk, STM FAR * FAR *ps)
{
    OLEHEAD o;
    STM FAR *s;
    HRES h;
    if (ps)
        *ps = 0;
    if (pmk)
        *pmk = 0;
    if (!VALID(g))
        return E_ARG;
    TRY(g->v->OpenStream(g, s_ole, 0, 0x10, 0, &s));
    h = stm_read(s, &o, sizeof o);
    if (!BAD(h) && o.version != OLE_VERSION)
        h = E_CLIPFORMAT;
    if (!BAD(h)) {
        if (flags) *flags = o.flags;
        if (update) *update = o.update;
        if (reserved) *reserved = o.reserved;
    }
    if (BAD(h) || !ps)
        RELEASE(s);
    else
        *ps = s;
    return h;
}

/** @brief A bit there set or cleared; the stream made when there is none. */
static HRES bit_set(STG FAR *g, DWORD bit, BOOL on)
{
    OLEHEAD o = { OLE_VERSION, 0, 0, 0, 0 }, was;
    STM FAR *s;
    HRES h;
    if (!VALID(g))
        return E_ARG;
    TRY(OPENORCREATESTREAM(g, s_ole, &s));
    if (!BAD(stm_read(s, &was, sizeof was)))
        o = was;
    o.flags = on ? o.flags | bit : o.flags & ~bit;
    h = s->v->Seek(s, 0, 0, 0, 0);
    if (!BAD(h))
        h = stm_write(s, &o, sizeof o);
    RELEASE(s);
    return h;
}
/** @brief OLE2.63 */
HRES API SETDOCUMENTBITSTG(STG FAR *g, BOOL on) { return bit_set(g, FL_DOCUMENT, on); }
/** @brief OLE2.64 */
HRES API GETDOCUMENTBITSTG(STG FAR *g) { return VALID(g) ? bits_get(g) & FL_DOCUMENT ? OK : NO : E_ARG; }
/** @brief OLE2.83: the object is to be converted when it is loaded. */
HRES API SETCONVERTSTG(STG FAR *g, BOOL on) { return bit_set(g, FL_CONVERT, on); }
/** @brief OLE2.82 */
HRES API GETCONVERTSTG(STG FAR *g) { return VALID(g) ? bits_get(g) & FL_CONVERT ? OK : NO : E_ARG; }

/* ---- classes in the registration database ---- */

/** @brief A class's key. */
static LONG class_key(RGUID c, HKEY FAR *key)
{
    char name[60];
    LPSTR t;
    if (BAD(STRINGFROMCLSID(c, &t)))
        return ERROR_OUTOFMEMORY;
    wsprintf(name, "CLSID\\%s", t);
    task_free(t);
    return RegOpenKey(HKEY_CLASSES_ROOT, name, key);
}
static const char s_auto[] = "AutoConvertTo";

/** @brief OLE2.80 */
HRES API OLEGETAUTOCONVERT(RGUID c, GUID FAR *out)
{
    char t[60];
    LONG n = sizeof t, r;
    HKEY key;
    if (!ISVALIDIID(c) || !WPTR(out, 16))
        return E_ARG;
    *out = guid_null;
    if (class_key(c, &key) != ERROR_SUCCESS)
        return E_NOCLASS;
    t[0] = 0;
    r = RegQueryValue(key, s_auto, t, &n);
    RegCloseKey(key);
    return r == ERROR_SUCCESS && t[0] ? CLSIDFROMSTRING(t, out) : E_NOKEY;
}
/** @brief OLE2.81. @param to the null class: none any more */
HRES API OLESETAUTOCONVERT(RGUID c, RGUID to)
{
    LPSTR t;
    LONG r;
    HKEY key;
    if (!ISVALIDIID(c) || !ISVALIDIID(to))
        return E_ARG;
    if (class_key(c, &key) != ERROR_SUCCESS)
        return E_NOCLASS;
    if (same_guid(to, &guid_null)) {
        RegDeleteKey(key, s_auto);
        r = ERROR_SUCCESS;
    } else if (BAD(STRINGFROMCLSID(to, &t)))
        r = ERROR_OUTOFMEMORY;
    else {
        r = RegSetValue(key, s_auto, REG_SZ, t, lstrlen(t));
        task_free(t);
    }
    RegCloseKey(key);
    return r == ERROR_SUCCESS ? OK : 0x80040151L;       /* REGDB_E_WRITEREGDB */
}

/** @brief OLE2.98: the class that stands for this one now. */
void API UPDATECLSID(GUID FAR *c)
{
    GUID n;
    if (OLEGETAUTOCONVERT(c, &n) == OK || COGETTREATASCLASS(c, &n) == OK)
        *c = n;
}

/* ---- a file's class ---- */

static int hex(int ch)
{
    return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
}
static LPSTR blanks(LPSTR p) { while (*p == ' ' || *p == '\t') p++; return p; }
static LPSTR number(LPSTR p, long FAR *n)
{
    BOOL neg;
    p = blanks(p);
    neg = *p == '-';
    if (neg || *p == '+')
        p++;
    for (*n = 0; *p >= '0' && *p <= '9'; p++)
        *n = *n * 10 + *p - '0';
    if (neg)
        *n = -*n;
    p = blanks(p);
    return *p == ',' ? p + 1 : p;
}
/** @brief Hexadecimal bytes. @return how many */
static WORD bytes(LPSTR FAR *pp, BYTE FAR *out, WORD most)
{
    LPSTR p = blanks(*pp);
    WORD n = 0;
    int a, b;
    while (n < most && (a = hex(p[0])) >= 0 && (b = hex(p[1])) >= 0) {
        out[n++] = (BYTE)(a * 16 + b);
        p += 2;
    }
    p = blanks(p);
    *pp = *p == ',' ? p + 1 : p;
    return n;
}

#define PATTERN 64
/** @brief "offset,length,mask,value": are the file's bytes there as it says? */
static BOOL fits(HFILE f, LPSTR rule)
{
    BYTE mask[PATTERN], want[PATTERN], have[PATTERN];
    long off, n;
    WORD i, m;
    rule = number(rule, &off);
    rule = number(rule, &n);
    if (n <= 0 || n > PATTERN)
        return FALSE;
    m = bytes(&rule, mask, (WORD)n);
    if (bytes(&rule, want, (WORD)n) != (WORD)n)
        return FALSE;
    if (_llseek(f, off, off < 0 ? 2 : 0) == -1 || _lread(f, have, (UINT)n) != (UINT)n)
        return FALSE;
    for (i = 0; i < (WORD)n; i++)
        if ((have[i] & (i < m ? mask[i] : 0xFF)) != want[i])
            return FALSE;
    return TRUE;
}

static BOOL by_pattern(HFILE f, GUID FAR *out)
{
    HKEY types, type;
    char cls[60], sub[40], rule[200];
    DWORD i, k;
    LONG n;
    BOOL found = FALSE;
    if (RegOpenKey(HKEY_CLASSES_ROOT, "FileType", &types) != ERROR_SUCCESS)
        return FALSE;
    for (i = 0; !found && RegEnumKey(types, i, cls, sizeof cls) == ERROR_SUCCESS; i++) {
        if (RegOpenKey(types, cls, &type) != ERROR_SUCCESS)
            continue;
        for (k = 0; !found && RegEnumKey(type, k, sub, sizeof sub) == ERROR_SUCCESS; k++) {
            n = sizeof rule;
            found = RegQueryValue(type, sub, rule, &n) == ERROR_SUCCESS && fits(f, rule) && !BAD(CLSIDFROMSTRING(cls, out));
        }
        RegCloseKey(type);
    }
    RegCloseKey(types);
    return found;
}

/** @brief OLE2.168: the class in a compound file; else def, if there is one;
 * else by patterns in the file, else by its extension. */
HRES API GETCLASSFILEEX(LPCSTR name, GUID FAR *out, RGUID def)
{
    STG FAR *g;
    HFILE f;
    LPCSTR s, ext = 0;
    BOOL found;
    if (!name || IsBadStringPtr(name, 0xFFFF) || !WPTR(out, 16))
        return E_ARG;
    *out = guid_null;
    if (!BAD(STGOPENSTORAGE(name, 0, 0x40040L, 0, 0, &g))) {
        HRES h = READCLASSSTG(g, out);
        RELEASE(g);
        if (!BAD(h) && !same_guid(out, &guid_null))
            return OK;
    }
    if (!same_guid(def, &guid_null)) {
        *out = *def;
        return OK;
    }
    f = _lopen(name, OF_READ | OF_SHARE_DENY_NONE);
    if (f == HFILE_ERROR)
        return E_CANTOPENFILE;
    found = by_pattern(f, out);
    _lclose(f);
    if (found)
        return OK;
    for (s = name; *s; s = AnsiNext(s))
        ext = *s == '.' ? s : *s == '\\' || *s == '/' || *s == ':' ? (LPCSTR)0 : ext;
    if (ext && !BAD(COGETCLASSEXT(ext, out)))
        return OK;
    *out = guid_null;
    return E_BADEXTENSION;
}
/** @brief OLE2.57 */
HRES API GETCLASSFILE(LPCSTR name, GUID FAR *out) { return GETCLASSFILEEX(name, out, &guid_null); }

/* ---- data ---- */

typedef struct MEDIUM {
    DWORD tymed;
    union { HANDLE h; LPSTR file; UNK FAR *p; } u;
    UNK FAR *owner;
} MEDIUM;

/** @brief OLE2.32: what is in a medium is given up; by its owner, if it has one. */
void API RELEASESTGMEDIUM(MEDIUM FAR *m)
{
    OFSTRUCT of;
    BOOL ours;
    if (!RPTR(m, sizeof *m))
        return;
    ours = !m->owner;
    switch ((WORD)m->tymed) {
    case 4: case 8:                         /* a stream, a storage: always */
        if (VALID(m->u.p))
            RELEASE(m->u.p);
        break;
    case 1:
        if (ours && m->u.h)
            GlobalFree(m->u.h);
        break;
    case 2:
        if (ours && m->u.file) {
            OpenFile(m->u.file, &of, OF_DELETE);
            task_free(m->u.file);
        }
        break;
    case 16:
        if (ours && m->u.h)
            DeleteObject(m->u.h);
        break;
    case 32:
        if (ours && m->u.h) {
            METAFILEPICT FAR *mp = (METAFILEPICT FAR *)GlobalLock(m->u.h);
            if (mp) {
                DeleteMetaFile(mp->hMF);
                GlobalUnlock(m->u.h);
            }
            GlobalFree(m->u.h);
        }
        break;
    }
    m->tymed = 0;
    if (m->owner) {
        if (ISVALIDINTERFACE(m->owner))
            RELEASE(m->owner);
        m->owner = 0;
    }
}

static HGLOBAL copy_global(HGLOBAL h, WORD flags)
{
    DWORD n = GlobalSize(h);
    HGLOBAL c = GlobalAlloc(flags, n);
    void FAR *a, FAR *b;
    if (!c)
        return 0;
    a = GlobalLock(h);
    b = GlobalLock(c);
    if (a && b)
        hmemcpy(b, a, n);
    if (a)
        GlobalUnlock(h);
    if (b)
        GlobalUnlock(c);
    if (!a || !b) {
        GlobalFree(c);
        return 0;
    }
    return c;
}

static HBITMAP copy_bitmap(HBITMAP h)
{
    BITMAP bm;
    HBITMAP c;
    SIZE size;
    HGLOBAL mem;
    void FAR *p;
    DWORD n;
    if (!GetObject(h, sizeof bm, &bm))
        return 0;
    n = (DWORD)bm.bmWidthBytes * bm.bmHeight * bm.bmPlanes;
    mem = GlobalAlloc(GMEM_MOVEABLE, n);
    if (!mem)
        return 0;
    p = GlobalLock(mem);
    GetBitmapBits(h, n, p);
    bm.bmBits = 0;
    c = CreateBitmapIndirect(&bm);
    if (c) {
        SetBitmapBits(c, n, p);
        if (GetBitmapDimensionEx(h, &size))
            SetBitmapDimensionEx(c, size.cx, size.cy, 0);
    }
    GlobalUnlock(mem);
    GlobalFree(mem);
    return c;
}

static HPALETTE copy_palette(HPALETTE h)
{
    WORD n = 0;
    LOGPALETTE FAR *p;
    HGLOBAL mem;
    HPALETTE c = 0;
    if (!GetObject(h, sizeof n, &n))
        return 0;
    mem = GlobalAlloc(GMEM_MOVEABLE, 4 + (DWORD)n * 4);
    if (!mem)
        return 0;
    p = (LOGPALETTE FAR *)GlobalLock(mem);
    p->palVersion = 0x300;
    p->palNumEntries = n;
    if (GetPaletteEntries(h, 0, n, p->palPalEntry) == n)
        c = CreatePalette(p);
    GlobalUnlock(mem);
    GlobalFree(mem);
    return c;
}

/** @brief OLE2.51: a copy of clipboard data, the caller's. */
HANDLE API OLEDUPLICATEDATA(HANDLE h, WORD cf, WORD flags)
{
    METAFILEPICT FAR *mp;
    HMETAFILE mf;
    HGLOBAL c;
    if (!h)
        return 0;
    if (cf == CF_BITMAP)
        return copy_bitmap(h);
    if (cf == CF_PALETTE)
        return copy_palette(h);
    c = copy_global(h, flags ? flags : GMEM_MOVEABLE);
    if (!c || cf != CF_METAFILEPICT)
        return c;
    mp = (METAFILEPICT FAR *)GlobalLock(c);
    mf = mp ? CopyMetaFile(mp->hMF, 0) : 0;
    if (mp) {
        mp->hMF = mf;
        GlobalUnlock(c);
    }
    if (!mf) {
        GlobalFree(c);
        return 0;
    }
    return c;
}
