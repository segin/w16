/**
 * @file help.c
 * @brief Small things on streams, storages, files and data: classes, texts, the
 *        streams \1CompObj and \1Ole, STGMEDIUM, copies of clipboard data.
 */
#include "o2.h"

/* ---- streams read and written whole ---- */

/**
 * @brief Reads from a stream; all the bytes must be there.
 * @param s the stream
 * @param p receives the bytes
 * @param n how many
 * @return OK, E_READFAULT when there are fewer, or the stream's error
 */
HRES stm_read(STM FAR *s, void FAR *p, DWORD n)
{
    DWORD got = 0;
    TRY(s->v->Read(s, p, n, &got));
    return got == n ? OK : E_READFAULT;
}
/**
 * @brief Writes to a stream; all the bytes must go in.
 * @param s the stream
 * @param p the bytes
 * @param n how many
 * @return OK, E_FAIL when not all were written, or the stream's error
 */
HRES stm_write(STM FAR *s, const void FAR *p, DWORD n)
{
    DWORD got = 0;
    TRY(s->v->Write(s, p, n, &got));
    return got == n ? OK : E_FAIL;
}

/**
 * @brief OLE2.18, ReadClassStg: the class a storage's data belongs to.
 * @param g the storage
 * @param out receives the class
 * @return OK, E_ARG, or the storage's error
 */
HRES API READCLASSSTG(STG FAR *g, GUID FAR *out)
{
    STAT st;
    if (!VALID(g) || !WPTR(out, 16))
        return E_ARG;
    TRY(g->v->Stat(g, &st, 1));
    *out = st.clsid;
    return OK;
}
/**
 * @brief OLE2.19, WriteClassStg: sets the class a storage's data belongs to.
 * @param g the storage
 * @param c the class
 * @return OK, E_ARG, or the storage's error
 */
HRES API WRITECLASSSTG(STG FAR *g, RGUID c)
{
    if (!VALID(g) || !ISVALIDIID(c))
        return E_ARG;
    return g->v->SetClass(g, c);
}
/**
 * @brief OLE2.20, ReadClassStm: reads a class from a stream, 16 bytes.
 * @param s the stream
 * @param out receives the class, GUID_NULL when it cannot be read
 * @return OK, E_ARG, E_READFAULT, or the stream's error
 */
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
/**
 * @brief OLE2.21, WriteClassStm: writes a class into a stream, 16 bytes.
 * @param s the stream
 * @param c the class
 * @return OK, E_ARG, or the stream's error
 */
HRES API WRITECLASSSTM(STM FAR *s, RGUID c)
{
    if (!VALID(s) || !ISVALIDIID(c))
        return E_ARG;
    return stm_write(s, c, 16);
}

/**
 * @brief OLE2.24, OleSaveToStream: writes an object into a stream: its class,
 * then what it writes itself.
 * @param p the object's IPersistStream
 * @param s the stream
 * @return OK, E_ARG, or an error of the object or the stream
 */
HRES API OLESAVETOSTREAM(PSTM FAR *p, STM FAR *s)
{
    GUID c;
    if (!VALID(p) || !VALID(s))
        return E_ARG;
    TRY(p->v->GetClassID(p, &c));
    TRY(WRITECLASSSTM(s, &c));
    return p->v->Save(p, s, TRUE);
}
/**
 * @brief OLE2.25, OleLoadFromStream: makes an object from what OleSaveToStream
 * has written.
 * @param s the stream
 * @param iid the interface wanted
 * @param pp receives the object, counted for the caller, or 0
 * @return OK, E_ARG, or an error of the stream, of making the object, or of the
 *         object
 */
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

/**
 * @brief OLE2.33, ReadStringStream: reads a text from a stream: its length with
 * the NUL, 4 bytes, then the text.
 * @param s the stream
 * @param pp receives the text, which the caller frees, or 0 when the length is
 *         0
 * @return OK, E_FAIL for a length above 32,767, E_MEMORY, or the stream's error
 */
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
/**
 * @brief OLE2.34, WriteStringStream: writes a text as ReadStringStream reads
 * it.
 * @param s the stream
 * @param t the text, or 0 for none
 * @return OK or the stream's error
 */
HRES API WRITESTRINGSTREAM(STM FAR *s, LPCSTR t)
{
    DWORD n = t ? lstrlen(t) + 1 : 0;
    TRY(stm_write(s, &n, 4));
    return n ? stm_write(s, t, n) : OK;
}

/**
 * @brief OLE2.43, OpenOrCreateStream: opens a stream in a storage to read and
 * write, and makes it when it is not there.
 * @param g the storage
 * @param name the stream's name
 * @param pp receives the stream
 * @return OK or the storage's error
 */
HRES API OPENORCREATESTREAM(STG FAR *g, LPCSTR name, STM FAR * FAR *pp)
{
    HRES h = g->v->CreateStream(g, name, M_RWX, 0, 0, pp);
    return h == E_EXISTS ? g->v->OpenStream(g, name, 0, M_RWX, 0, pp) : h;
}

/* ---- \1CompObj: what a storage's object is called, and its format ---- */

static const char s_compobj[] = "\1CompObj", s_ole[] = "\1Ole";

/**
 * @brief Writes a clipboard format into a stream: 0 for none, -1 and the number
 * for one of Windows's, or the name of a registered one, which has other
 * numbers elsewhere.
 * @param s the stream
 * @param cf the format, or 0
 * @return OK, E_CLIPFORMAT when it has no name, or the stream's error
 */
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
/**
 * @brief Reads a clipboard format from a stream. A registered one is registered
 * here, too.
 * @param s the stream
 * @param cf receives the format, or 0
 * @return OK, S_MACFORMAT for one of a Macintosh's, whose number is not given,
 *         E_CLIPFORMAT, or the stream's error
 */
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

/**
 * @brief OLE2.75, WriteFmtUserTypeStg: notes in a storage, in its stream
 * \1CompObj, what its object is called and which format its data has.
 * @param g the storage, whose class is set already
 * @param cf the clipboard format, or 0
 * @param type the name for users, or 0
 * @return OK, E_ARG, E_CLIPFORMAT, or the storage's error
 */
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

/**
 * @brief OLE2.74, ReadFmtUserTypeStg: reads what WriteFmtUserTypeStg has noted.
 * Microsoft's library refuses what another version of Windows has written
 * (DV_E_CLIPFORMAT); it is read here, as a document from there would have no
 * type otherwise.
 * @param g the storage
 * @param pcf receives the clipboard format, may be 0
 * @param ptype receives the name, which the caller frees, may be 0
 * @return OK, E_ARG, E_CLIPFORMAT for a stream of another kind, or the
 *         storage's error
 */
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

/**
 * @brief Reads the bits in a storage's stream \1Ole, whoever wrote it.
 * @param g the storage
 * @return the bits, FL_; 0 when there is no such stream
 */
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

/**
 * @brief OLE2.65, WriteOleStg: writes a storage's stream \1Ole. The bits that
 * are there stay. An object's link and moniker are not written yet: they come
 * with the objects.
 * @param g the storage
 * @param obj the object, not used yet
 * @param reserved not used, as in Microsoft's
 * @param ps receives the stream, positioned behind what is written, which the
 *         caller releases; may be 0
 * @return OK, E_ARG, or the storage's error
 */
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

/**
 * @brief OLE2.66, ReadOleStg: reads a storage's stream \1Ole.
 * @param g the storage
 * @param flags receives the bits, FL_, may be 0
 * @param update receives how a link is brought up to date, may be 0
 * @param reserved receives the third number, may be 0
 * @param pmk receives the moniker, always 0 so far; may be 0
 * @param ps receives the stream, positioned behind the head, which the caller
 *         releases; may be 0
 * @return OK, E_ARG, E_CLIPFORMAT for another version, or the storage's error
 */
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

/**
 * @brief Sets or clears a bit in a storage's stream \1Ole, which is made when
 * there is none.
 * @param g the storage
 * @param bit the bit, FL_
 * @param on TRUE to set it, FALSE to clear it
 * @return OK, E_ARG, or the storage's error
 */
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
/**
 * @brief OLE2.63, SetDocumentBitStg: notes whether a storage is a document of
 * its own, not an object in one.
 * @param g the storage
 * @param on TRUE when it is
 * @return OK, E_ARG, or the storage's error
 */
HRES API SETDOCUMENTBITSTG(STG FAR *g, BOOL on) { return bit_set(g, FL_DOCUMENT, on); }
/**
 * @brief OLE2.64, GetDocumentBitStg: is a storage a document of its own?
 * @param g the storage
 * @return OK when it is, NO (S_FALSE) when not, or E_ARG
 */
HRES API GETDOCUMENTBITSTG(STG FAR *g) { return VALID(g) ? bits_get(g) & FL_DOCUMENT ? OK : NO : E_ARG; }
/**
 * @brief OLE2.83, SetConvertStg: notes that the object in a storage is to be
 * converted when it is loaded the next time.
 * @param g the storage
 * @param on TRUE when it is to be
 * @return OK, E_ARG, or the storage's error
 */
HRES API SETCONVERTSTG(STG FAR *g, BOOL on) { return bit_set(g, FL_CONVERT, on); }
/**
 * @brief OLE2.82, GetConvertStg: is the object in a storage to be converted?
 * @param g the storage
 * @return OK when it is, NO (S_FALSE) when not, or E_ARG
 */
HRES API GETCONVERTSTG(STG FAR *g) { return VALID(g) ? bits_get(g) & FL_CONVERT ? OK : NO : E_ARG; }

/* ---- classes in the registration database ---- */

/**
 * @brief Opens a class's key in the registration database.
 * @param c the class
 * @param key receives the key, which the caller closes
 * @return ERROR_SUCCESS or the registration function's error
 */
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

/**
 * @brief OLE2.80, OleGetAutoConvert: the class that objects of a class are to
 * be converted to without asking.
 * @param c the class
 * @param out receives the other class, or GUID_NULL
 * @return OK, E_ARG, E_NOCLASS when the class is not registered, or E_NOKEY
 *         when it is not to be converted
 */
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
/**
 * @brief OLE2.81, OleSetAutoConvert: has objects of a class converted to
 * another one from now on.
 * @param c the class
 * @param to the other class, or GUID_NULL for none any more
 * @return OK, E_ARG, E_NOCLASS when the class is not registered, or
 *         REGDB_E_WRITEREGDB
 */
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

/**
 * @brief OLE2.98, changes a class into the one that stands for it now, by its
 * keys AutoConvertTo or TreatAs.
 * @param c the class; left as it is when there is none
 */
void API UPDATECLSID(GUID FAR *c)
{
    GUID n;
    if (OLEGETAUTOCONVERT(c, &n) == OK || COGETTREATASCLASS(c, &n) == OK)
        *c = n;
}

/* ---- a file's class ---- */

/**
 * @brief The value of a hexadecimal digit.
 * @param ch the character, capital or small
 * @return 0 to 15, or -1 when it is none
 */
static int hex(int ch)
{
    return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
}
/**
 * @brief Skips blanks and tabs.
 * @param p the text
 * @return the first other character
 */
static LPSTR blanks(LPSTR p) { while (*p == ' ' || *p == '\t') p++; return p; }
/**
 * @brief Reads a decimal number, and the comma behind it if there is one.
 * @param p the text
 * @param n receives the number, which can have a sign
 * @return the place behind it
 */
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
/**
 * @brief Reads bytes written in hexadecimal digits, and the comma behind them
 * if there is one.
 * @param pp the text, which goes on behind them
 * @param out receives the bytes
 * @param most how many at most
 * @return how many there were
 */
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
/**
 * @brief Does a file have the bytes a rule in the registration database asks
 * for?
 * @param f the file
 * @param rule "offset,length,mask,value"; the offset is from the end when it is
 *         negative, and the mask can be left out
 * @return TRUE when it has
 */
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

/**
 * @brief Finds a file's class by the rules below the key FileType.
 * @param f the file
 * @param out receives the class
 * @return TRUE when a rule fits
 */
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

/**
 * @brief OLE2.168, GetClassFile with a class to fall back on: the class a file
 * belongs to: what a compound file says itself; else def, if there is one; else
 * by the rules for its contents, else by its extension.
 * @param name the file's name
 * @param out receives the class, GUID_NULL after an error
 * @param def the class for files that do not say themselves, or GUID_NULL
 * @return OK, E_ARG, E_CANTOPENFILE, or E_BADEXTENSION when nothing is known of
 *         it
 */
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
/**
 * @brief OLE2.57, GetClassFile: the class a file belongs to: what a compound
 * file says itself, else by the rules for its contents, else by its extension.
 * @param name the file's name
 * @param out receives the class, GUID_NULL after an error
 * @return as GetClassFileEx
 */
HRES API GETCLASSFILE(LPCSTR name, GUID FAR *out) { return GETCLASSFILEEX(name, out, &guid_null); }

/* ---- data ---- */

typedef struct MEDIUM {
    DWORD tymed;
    union { HANDLE h; LPSTR file; UNK FAR *p; } u;
    UNK FAR *owner;
} MEDIUM;

/**
 * @brief OLE2.32, ReleaseStgMedium: gives up what is in a medium. What has an
 * owner is that one's to free, and the owner is released.
 * @param m the medium, empty afterwards
 */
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

/**
 * @brief Copies a global block.
 * @param h the block
 * @param flags GlobalAlloc's flags for the copy
 * @return the copy's handle, or 0
 */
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

/**
 * @brief Copies a bitmap, with its dimensions.
 * @param h the bitmap
 * @return the copy, or 0
 */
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

/**
 * @brief Copies a palette.
 * @param h the palette
 * @return the copy, or 0
 */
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

/**
 * @brief OLE2.51, OleDuplicateData: copies clipboard data: a bitmap, a palette,
 * a metafile picture with its metafile, or a global block for all others.
 * @param h the data
 * @param cf its clipboard format
 * @param flags GlobalAlloc's flags for the copy, 0 for GMEM_MOVEABLE
 * @return the copy, which is the caller's, or 0
 */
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
