/**
 * @file reg.c
 * @brief Classes in the registration database: names, class identifiers and
 *        programs, and the classes of OLE 1.
 */
#include "co.h"

#define VALUE_MAX 260

/**
 * @brief Changes an error of the registration database's into a result.
 * @param r what the registration function returned
 * @return S_OK, REGDB_E_CLASSNOTREG when there is no such key,
 *         REGDB_E_WRITEREGDB, E_OUTOFMEMORY, or REGDB_E_READREGDB for the rest
 */
HRES reg_error(LONG r)
{
    switch (r) {
    case ERROR_SUCCESS:
        return S_OK;
    case ERROR_BADKEY:
        return REGDB_E_CLASSNOTREG;
    case ERROR_CANTWRITE:
        return REGDB_E_WRITEREGDB;
    case ERROR_OUTOFMEMORY:
        return E_OUTOFMEMORY;
    }
    return REGDB_E_READREGDB;
}

/**
 * @brief Puts a class's path in the database together: CLSID\{...}, and a key
 * below it.
 * @param to receives the path, GUID_TEXT + 40 bytes
 * @param clsid the class
 * @param sub the key below it, or NULL for the class's own
 */
static void class_path(LPSTR to, RGUID clsid, LPCSTR sub)
{
    lstrcpy(to, "CLSID\\");
    STRINGFROMGUID2(clsid, to + 6, GUID_TEXT);
    if (sub) {
        lstrcat(to, "\\");
        lstrcat(to, sub);
    }
}

/**
 * @brief Reads a key's value.
 * @param path the key, below HKEY_CLASSES_ROOT
 * @param buf receives the text, empty after an error
 * @param max the bytes buf has room for
 * @return S_OK, or reg_error's result
 */
static HRES get_value(LPCSTR path, LPSTR buf, WORD max)
{
    LONG cb = max;
    buf[0] = 0;
    return reg_error(RegQueryValue(HKEY_CLASSES_ROOT, path, buf, &cb));
}

/**
 * @brief Reads the value of a class's key, or of a key below it.
 * @param clsid the class
 * @param sub the key below it, ProgID for example, or NULL for the class's own
 * @param buf receives the text
 * @param max the bytes buf has room for
 * @return S_OK, or reg_error's result
 */
HRES class_value(RGUID clsid, LPCSTR sub, LPSTR buf, WORD max)
{
    char path[6 + GUID_TEXT + 40];
    class_path(path, clsid, sub);
    return get_value(path, buf, max);
}

/**
 * @brief Writes a key's value, and makes the key when it is not there.
 * @param path the key, below HKEY_CLASSES_ROOT
 * @param value the text
 * @return ERROR_SUCCESS, or the registration function's error
 */
static LONG set_value(LPCSTR path, LPCSTR value)
{
    return RegSetValue(HKEY_CLASSES_ROOT, path, REG_SZ, value, lstrlen(value));
}

/**
 * @brief COMPOBJ.80, CoOpenClassKey: opens a class's key.
 * @param clsid the class
 * @param key receives the key, which the caller closes
 * @return S_OK, or REGDB_E_CLASSNOTREG when the class is not registered or is
 *         GUID_NULL
 */
HRES API COOPENCLASSKEY(RGUID clsid, HKEY FAR *key)
{
    char path[6 + GUID_TEXT];
    if (ISEQUALGUID(clsid, &GUID_NULL))
        return REGDB_E_CLASSNOTREG;
    class_path(path, clsid, NULL);
    return reg_error(RegOpenKey(HKEY_CLASSES_ROOT, path, key));
}

/* ---- OLE 1's classes: the numbers given to those known when OLE 2 was made
   (asked of 3.1's COMPOBJ, OLE10_StringFromCLSID); any other has one made from
   its name ---- */

#define OLE1_KNOWN  0x0003
#define OLE1_OTHER  0x0004

static const char *const ole1_names[] = {
    "ExcelWorksheet", "ExcelChart", "ExcelMacrosheet", "WordDocument", "MSPowerPoint", "MSPowerPointSho",
    "MSGraph", "MSDraw", "Note-It", "WordArt", "PBrush", "Equation", "Package", "SoundRec", "MPlayer",
    "ServerDemo", "Srtest", "SrtInv", "OleDemo", "CoromandelIntegra", "CoromandelObjServer",
    "StanfordGraphics", "DGraphCHART", "DGraphDATA", "PhotoPaint", "CShow", "CorelChart", "CDraw",
    "HJWIN1.0", "ObjMakerOLE", "FYI", "FYIView", "Stickynote", "ShapewareVISIO10", "ImportServer",
    "SrvrTest", NULL, "Cltest", "MS_ClipArt_Gallery", "MSProject", "MSWorksChart", "MSWorksSpreadsheet",
    "MinSvr", "HierarchyList", "BibRef", "MinSvrMI", "TestServ", "AmiProDocument", "WPGraphics",
    "WPCharts", "Charisma", "Charisma_30", "CharPres_30", "Draw", "Designer_40"
};
#define OLE1_COUNT (sizeof ole1_names / sizeof ole1_names[0])

/**
 * @brief COMPOBJ.36, CoIsOle1Class: is a class one of OLE 1's, by the number it
 * has?
 * @param c the class
 * @return TRUE when it is
 */
BOOL API COISOLE1CLASS(RGUID c)
{
    return !mem_cmp((const BYTE FAR *)c + 4, (const BYTE FAR *)&IID_IUNKNOWN + 4, sizeof(GUID) - 4) &&
           (HIWORD(c->d1) == OLE1_KNOWN || HIWORD(c->d1) == OLE1_OTHER);
}

/**
 * @brief Writes an OLE 1 class's identifier into the database: under the
 * class's name, and under CLSID what belongs to it.
 * @param name the class's name
 * @param c the identifier it gets
 * @return TRUE, or FALSE when the name is not in the database or something
 *         cannot be written
 */
static BOOL ole1_register(LPCSTR name, RGUID c)
{
    char path[VALUE_MAX], text[GUID_TEXT], title[VALUE_MAX];
    if (lstrlen(name) > 64 || get_value(name, title, sizeof title) != S_OK)
        return FALSE;
    STRINGFROMGUID2(c, text, sizeof text);
    lstrcpy(path, name);
    lstrcat(path, "\\Clsid");
    if (set_value(path, text) != ERROR_SUCCESS)
        return FALSE;
    class_path(path, c, NULL);
    if (set_value(path, title) != ERROR_SUCCESS)
        return FALSE;
    class_path(path, c, "Ole1Class");
    if (set_value(path, name) != ERROR_SUCCESS)
        return FALSE;
    class_path(path, c, "ProgID");
    return set_value(path, name) == ERROR_SUCCESS;
}

/**
 * @brief COMPOBJ.171, the identifier of an OLE 1 class: the one it was given
 * when OLE 2 was made, or one made from its name. It is registered as well.
 * @param name the class's name
 * @param c receives the identifier, GUID_NULL after CO_E_CLASSSTRING
 * @param force TRUE to make one up for a name that is not registered as an OLE
 *         1 server
 * @return S_OK, CO_E_CLASSSTRING when there is no such class, or
 *         REGDB_E_WRITEREGDB when it could not be registered
 */
HRES API OLE10_CLSIDFROMSTRING(LPCSTR name, GUID FAR *c, BOOL force)
{
    char path[VALUE_MAX], t[VALUE_MAX];
    WORD i, h;
    *c = GUID_NULL;
    for (i = 0; i < OLE1_COUNT; i++)
        if (ole1_names[i] && !lstrcmpi(name, ole1_names[i]))
            break;
    if (i == OLE1_COUNT && !force) {
        if (lstrlen(name) > 64)
            return CO_E_CLASSSTRING;
        lstrcpy(path, name);
        lstrcat(path, "\\protocol\\StdFileEditing");
        if (!*name || get_value(path, t, sizeof t) != S_OK)
            return CO_E_CLASSSTRING;
    }
    *c = IID_IUNKNOWN;
    if (i < OLE1_COUNT)
        c->d1 = MAKELONG(i, OLE1_KNOWN);
    else {
        h = MKVDEFAULTHASHKEY(name, lstrlen(name));
        c->d1 = MAKELONG(h << 8 | h >> 8, OLE1_OTHER);
    }
    return ole1_register(name, c) || force ? S_OK : REGDB_E_WRITEREGDB;
}

/**
 * @brief COMPOBJ.118, the name of an OLE 1 class that was known when OLE 2 was
 * made, by its identifier. It is registered as well.
 * @param c the class
 * @param name receives the name
 * @param max the bytes name has room for
 * @return S_OK, E_UNEXPECTED for another class, or E_OUTOFMEMORY when the name
 *         does not fit
 */
HRES API OLE10_STRINGFROMCLSID(RGUID c, LPSTR name, int max)
{
    WORD i = LOWORD(c->d1);
    if (!COISOLE1CLASS(c) || HIWORD(c->d1) != OLE1_KNOWN || i >= OLE1_COUNT || !ole1_names[i])
        return E_UNEXPECTED;
    if (lstrlen(ole1_names[i]) >= max)
        return E_OUTOFMEMORY;
    lstrcpy(name, ole1_names[i]);
    ole1_register(name, c);
    return S_OK;
}

/**
 * @brief COMPOBJ.78, Ole1ClassFromCLSID2: the name of an OLE 1 class, from the
 * database or from the list of those known.
 * @param c the class
 * @param name receives the name
 * @param max the bytes name has room for
 * @return the name's length, or 0 when it has none
 */
int API OLE1CLASSFROMCLSID2(RGUID c, LPSTR name, int max)
{
    if (class_value(c, "Ole1Class", name, max) != S_OK && OLE10_STRINGFROMCLSID(c, name, max) != S_OK)
        return 0;
    return lstrlen(name);
}

/* ---- names and identifiers ---- */

/**
 * @brief COMPOBJ.79, CLSIDFromOle1Class: the identifier that belongs to a
 * class's name: the one registered with it, else that of an OLE 1 class.
 * @param name the name
 * @param c receives the identifier
 * @param force TRUE to make one up when the name is not registered
 * @return S_OK, CO_E_CLASSSTRING, or REGDB_E_WRITEREGDB
 */
HRES API CLSIDFROMOLE1CLASS(LPCSTR name, GUID FAR *c, BOOL force)
{
    char path[VALUE_MAX], t[VALUE_MAX];
    if (lstrlen(name) < VALUE_MAX - 8) {
        lstrcpy(path, name);
        lstrcat(path, "\\Clsid");
        if (*name && get_value(path, t, sizeof t) == S_OK && t[0] == '{')
            return GUIDFROMSTRING(t, c) ? S_OK : CO_E_CLASSSTRING;
    }
    return OLE10_CLSIDFROMSTRING(name, c, force);
}

/**
 * @brief COMPOBJ.61, CLSIDFromProgID: the identifier that belongs to a class's
 * name.
 * @param name the name
 * @param c receives the identifier
 * @return S_OK, CO_E_CLASSSTRING when it is not registered, or
 *         REGDB_E_WRITEREGDB
 */
HRES API CLSIDFROMPROGID(LPCSTR name, GUID FAR *c)
{
    return CLSIDFROMOLE1CLASS(name, c, FALSE);
}

/**
 * @brief COMPOBJ.20, CLSIDFromString: an identifier from its text {...}, or
 * from a class's name.
 * @param s the text or the name; NULL for GUID_NULL
 * @param c receives the identifier
 * @return S_OK, CO_E_CLASSSTRING when it is neither, REGDB_E_WRITEREGDB, or
 *         E_INVALIDARG for a bad pointer
 */
HRES API CLSIDFROMSTRING(LPCSTR s, GUID FAR *c)
{
    if (IsBadWritePtr(c, sizeof *c))
        return E_INVALIDARG;
    if (!s) {
        *c = GUID_NULL;
        return S_OK;
    }
    if (IsBadReadPtr(s, 1))
        return E_INVALIDARG;
    if (*s == '{')
        return GUIDFROMSTRING(s, c) ? S_OK : CO_E_CLASSSTRING;
    return CLSIDFROMOLE1CLASS(s, c, FALSE);
}

/**
 * @brief COMPOBJ.62, ProgIDFromCLSID: a class's name, from its key ProgID.
 * @param c the class
 * @param pp receives the name, in the running task's memory, which the caller
 *         frees, or NULL
 * @return S_OK, REGDB_E_CLASSNOTREG when there is none, E_OUTOFMEMORY, or
 *         E_INVALIDARG
 */
HRES API PROGIDFROMCLSID(RGUID c, LPSTR FAR *pp)
{
    char t[VALUE_MAX];
    HRES r;
    if (IsBadWritePtr(pp, sizeof *pp))
        return E_INVALIDARG;
    *pp = NULL;
    r = class_value(c, "ProgID", t, sizeof t);
    if (r != S_OK)
        return r;
    *pp = COMEMALLOC(lstrlen(t) + 1, CTX_TASK, NULL);
    if (!*pp)
        return E_OUTOFMEMORY;
    lstrcpy(*pp, t);
    return S_OK;
}

/**
 * @brief COMPOBJ.77, CoGetClassExt: the class that files with an extension
 * belong to.
 * @param ext the extension with its dot
 * @param c receives the class
 * @return S_OK, or the error of the database or of CLSIDFromProgID
 */
HRES API COGETCLASSEXT(LPCSTR ext, GUID FAR *c)
{
    char t[VALUE_MAX];
    HRES r = get_value(ext, t, sizeof t);
    return r == S_OK ? CLSIDFROMPROGID(t, c) : r;
}

/* ---- a class treated as another ---- */

/**
 * @brief COMPOBJ.65, CoGetTreatAsClass: the class that stands for another one,
 * by its key TreatAs.
 * @param was the class
 * @param now receives the class that stands for it, or the class itself
 * @return S_OK when there is one, S_FALSE when not; S_FALSE with a propagation
 *         count (PropagateResult) when the class is not registered;
 *         E_INVALIDARG
 */
HRES API COGETTREATASCLASS(RGUID was, GUID FAR *now)
{
    char t[VALUE_MAX];
    HKEY key;
    HRES r;
    if (IsBadWritePtr(now, sizeof *now))
        return E_INVALIDARG;
    r = COOPENCLASSKEY(was, &key);
    if (r != S_OK) {
        *now = *was;
        return PROPAGATERESULT(r, S_FALSE);
    }
    RegCloseKey(key);
    if (class_value(was, "TreatAs", t, sizeof t) != S_OK) {
        *now = *was;
        return S_FALSE;
    }
    return CLSIDFROMSTRING(t, now);
}

/**
 * @brief COMPOBJ.66, CoTreatAsClass: has a class treated as another from now
 * on.
 * @param was the class
 * @param now the one that is to stand for it; GUID_NULL for itself again; the
 *         same class for what its key AutoTreatAs says, or for itself again
 *         when it has none
 * @return S_OK, REGDB_E_CLASSNOTREG, REGDB_E_WRITEREGDB, or E_INVALIDARG when
 *         it would be an OLE 1 class
 */
HRES API COTREATASCLASS(RGUID was, RGUID now)
{
    char path[6 + GUID_TEXT + 40], t[VALUE_MAX];
    GUID to = *now;
    HKEY key;
    HRES r = COOPENCLASSKEY(was, &key);
    if (r != S_OK)
        return r;
    if (ISEQUALGUID(was, now)) {
        to = GUID_NULL;
        if (class_value(was, "AutoTreatAs", t, sizeof t) == S_OK && CLSIDFROMSTRING(t, &to) != S_OK)
            to = GUID_NULL;
    }
    if (COISOLE1CLASS(&to))
        r = E_INVALIDARG;
    else if (ISEQUALGUID(&to, &GUID_NULL))
        RegDeleteKey(key, "TreatAs");
    else {
        STRINGFROMGUID2(&to, t, GUID_TEXT);
        class_path(path, was, "TreatAs");
        if (set_value(path, t) != ERROR_SUCCESS)
            r = REGDB_E_WRITEREGDB;
    }
    RegCloseKey(key);
    return r;
}
