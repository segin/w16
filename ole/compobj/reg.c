/**
 * @file reg.c
 * @brief Classes in the registration database: names, class identifiers and
 *        programs, and the classes of OLE 1.
 */
#include "co.h"

#define VALUE_MAX 260

/** @brief A registration error as a result. */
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

/** @brief "CLSID\{...}" and "\sub". @param to GUID_TEXT + 40 bytes */
static void class_path(LPSTR to, RGUID clsid, LPCSTR sub)
{
    lstrcpy(to, "CLSID\\");
    STRINGFROMGUID2(clsid, to + 6, GUID_TEXT);
    if (sub) {
        lstrcat(to, "\\");
        lstrcat(to, sub);
    }
}

static HRES get_value(LPCSTR path, LPSTR buf, WORD max)
{
    LONG cb = max;
    buf[0] = 0;
    return reg_error(RegQueryValue(HKEY_CLASSES_ROOT, path, buf, &cb));
}

/** @brief The value of a class's key, or of one under it. @param sub NULL for
 *         its own */
HRES class_value(RGUID clsid, LPCSTR sub, LPSTR buf, WORD max)
{
    char path[6 + GUID_TEXT + 40];
    class_path(path, clsid, sub);
    return get_value(path, buf, max);
}

static LONG set_value(LPCSTR path, LPCSTR value)
{
    return RegSetValue(HKEY_CLASSES_ROOT, path, REG_SZ, value, lstrlen(value));
}

/** @brief COMPOBJ.80. The caller closes the key. */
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

/** @brief COMPOBJ.36. */
BOOL API COISOLE1CLASS(RGUID c)
{
    return !mem_cmp((const BYTE FAR *)c + 4, (const BYTE FAR *)&IID_IUNKNOWN + 4, sizeof(GUID) - 4) &&
           (HIWORD(c->d1) == OLE1_KNOWN || HIWORD(c->d1) == OLE1_OTHER);
}

/** @brief Registers an OLE 1 class's identifier under its name, and the other
 *         way round. @return FALSE if it is not in the database, or that cannot
 *         be written */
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

/** @brief COMPOBJ.171: an OLE 1 class's identifier. @param force TRUE to make
 *         one up for a class that is not registered */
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

/** @brief COMPOBJ.118: a known OLE 1 class's name. */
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

/** @brief COMPOBJ.78. @return the name's length, 0 if there is none */
int API OLE1CLASSFROMCLSID2(RGUID c, LPSTR name, int max)
{
    if (class_value(c, "Ole1Class", name, max) != S_OK && OLE10_STRINGFROMCLSID(c, name, max) != S_OK)
        return 0;
    return lstrlen(name);
}

/* ---- names and identifiers ---- */

/** @brief COMPOBJ.79. */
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

/** @brief COMPOBJ.61. */
HRES API CLSIDFROMPROGID(LPCSTR name, GUID FAR *c)
{
    return CLSIDFROMOLE1CLASS(name, c, FALSE);
}

/** @brief COMPOBJ.20: from "{...}" or from a class's name. */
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

/** @brief COMPOBJ.62: in the task's memory. */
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

/** @brief COMPOBJ.77: the class of a file name's extension, its dot included. */
HRES API COGETCLASSEXT(LPCSTR ext, GUID FAR *c)
{
    char t[VALUE_MAX];
    HRES r = get_value(ext, t, sizeof t);
    return r == S_OK ? CLSIDFROMPROGID(t, c) : r;
}

/* ---- a class treated as another ---- */

/** @brief COMPOBJ.65. @return S_FALSE, and the class itself, if it is not; passed
 *         on (PROPAGATERESULT) if the class is not registered */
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

/** @brief COMPOBJ.66. @param now the same class for what its AutoTreatAs says,
 *         or for itself again; GUID_NULL for itself again */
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
