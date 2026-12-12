/**
 * @file verbs.c
 * @brief w16's OLEDLG: OleUIAddVerbMenuA (an object's verbs on a
 * menu), OleUICanConvertOrActivateAs (whether the registry offers a
 * class another to become or open as), OleUIUpdateLinksA (each link of a
 * container brought up to date), and the dialogs not written yet (Edit Links, Change Source, Object Properties: their structure
 * checked, then OLEUI_ERR_DIALOGFAILURE).
 */
#include "odi.h"

/* the menu item: no verbs "&Object" greyed; one "Verb ShortType &Object";
   more a popup "ShortType &Object" of the verbs, a separator and
   "&Convert..." when asked */
BOOL WINAPI OleUIAddVerbMenuA(LPOLEOBJECT obj, LPCSTR shortType, HMENU menu, UINT pos, UINT idMin, UINT idMax,
                              BOOL addConvert, UINT idConvert, HMENU *sub)
{
    IEnumOLEVERB *e = 0;
    OLEVERB v;
    HMENU pop;
    char text[256], verb[128];
    int n = 0;
    UINT id;
    if (sub)
        *sub = 0;
    if (!menu || !IsMenu(menu)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DeleteMenu(menu, pos, MF_BYPOSITION);
    if (!obj || FAILED(obj->lpVtbl->EnumVerbs(obj, &e)) || !e) {
        InsertMenuA(menu, pos, MF_BYPOSITION | MF_GRAYED | MF_STRING, idMin, "&Object");
        return FALSE;
    }
    pop = CreatePopupMenu();
    id = idMin;
    while (e->lpVtbl->Next(e, 1, &v, 0) == S_OK) {
        if (v.lVerb >= 0 && (v.grfAttribs & OLEVERBATTRIB_ONCONTAINERMENU) && (!idMax || id <= idMax)) {
            verb[0] = 0;
            if (v.lpszVerbName) {
                WideCharToMultiByte(CP_ACP, 0, v.lpszVerbName, -1, verb, sizeof verb, 0, 0);
                CoTaskMemFree(v.lpszVerbName);
            }
            AppendMenuA(pop, MF_STRING | v.fuFlags, id++, verb);
            n++;
        } else if (v.lpszVerbName)
            CoTaskMemFree(v.lpszVerbName);
    }
    e->lpVtbl->Release(e);
    if (n == 1 && !addConvert) {
        GetMenuStringA(pop, 0, verb, sizeof verb, MF_BYPOSITION);
        DestroyMenu(pop);
        wsprintfA(text, "%s %s &Object", verb, shortType ? shortType : "");
        InsertMenuA(menu, pos, MF_BYPOSITION | MF_STRING, idMin, text);
        return TRUE;
    }
    if (addConvert) {
        AppendMenuA(pop, MF_SEPARATOR, 0, 0);
        AppendMenuA(pop, MF_STRING, idConvert, "&Convert...");
    }
    wsprintfA(text, "%s &Object", shortType ? shortType : "");
    InsertMenuA(menu, pos, MF_BYPOSITION | MF_POPUP, (UINT)pop, text);
    if (sub)
        *sub = pop;
    return TRUE;
}

/**
 * @brief Whether a comma-separated list names a string (case ignored).
 * @param v the list
 * @param what the string
 * @return TRUE when it does
 */
static BOOL names(const char *v, const char *what)
{
    int n = lstrlenA(what);
    while (n && *v) {
        int k = 0;
        while (v[k] && v[k] != ',')
            k++;
        if (k == n && CompareStringA(LOCALE_USER_DEFAULT, NORM_IGNORECASE, v, k, what, n) == 2)
            return TRUE;
        v += k;
        if (*v)
            v++;
    }
    return FALSE;
}

/**
 * @brief a class another class can read (or read and write) in the registry's
 * Conversion lists, named by the class's ProgID
 */
BOOL WINAPI OleUICanConvertOrActivateAs(REFCLSID clsid, BOOL linked, WORD fmt)
{
    char prog[128], key[64], sub[160], v[512];
    LPOLESTR wp = 0;
    HKEY h;
    DWORD i;
    BOOL r = FALSE;
    (void)fmt;
    if (!clsid || IsEqualCLSID(clsid, &CLSID_NULL))
        return FALSE;
    if (FAILED(ProgIDFromCLSID(clsid, &wp)) || !wp)
        return FALSE;
    WideCharToMultiByte(CP_ACP, 0, wp, -1, prog, sizeof prog, 0, 0);
    CoTaskMemFree(wp);
    if (RegOpenKeyA(HKEY_CLASSES_ROOT, "CLSID", &h) != ERROR_SUCCESS)
        return FALSE;
    for (i = 0; !r && RegEnumKeyA(h, i, key, sizeof key) == ERROR_SUCCESS; i++) {
        LONG len = sizeof v;
        wsprintfA(sub, "%s\\Conversion\\Readwritable\\Main", key);
        if (RegQueryValueA(h, sub, v, &len) == ERROR_SUCCESS && names(v, prog))
            r = TRUE;
        if (!r && !linked) {
            len = sizeof v;
            wsprintfA(sub, "%s\\Conversion\\Readable\\Main", key);
            if (RegQueryValueA(h, sub, v, &len) == ERROR_SUCCESS && names(v, prog))
                r = TRUE;
        }
    }
    RegCloseKey(h);
    return r;
}

/**
 * @brief each link the container has updated in turn (no progress box:
 * UNVERIFIED what 3.1's shows)
 */
BOOL WINAPI OleUIUpdateLinksA(LPOLEUILINKCONTAINERA c, HWND owner, LPSTR caption, int n)
{
    DWORD link = 0;
    BOOL ok = TRUE;
    (void)owner, (void)caption, (void)n;
    if (!c)
        return FALSE;
    while ((link = c->lpVtbl->GetNextLink(c, link)) != 0)
        if (FAILED(c->lpVtbl->UpdateLink(c, link, TRUE, FALSE)))
            ok = FALSE;
    return ok;
}

/* ---- not written yet ---- */

/**
 * @brief Edit Links: not written yet; the structure checked, then OLEUI_ERR_DIALOGFAILURE.
 * @param p the dialog's structure
 * @return an error
 */
UINT WINAPI OleUIEditLinksA(LPOLEUIEDITLINKSA p)
{
    UINT r = od_check(p, sizeof *p);
    return r != OLEUI_SUCCESS ? r : OLEUI_ERR_DIALOGFAILURE;
}

/**
 * @brief Change Source: not written yet; the structure checked, then OLEUI_ERR_DIALOGFAILURE.
 * @param p the dialog's structure
 * @return an error
 */
UINT WINAPI OleUIChangeSourceA(LPOLEUICHANGESOURCEA p)
{
    UINT r = od_check(p, sizeof *p);
    return r != OLEUI_SUCCESS ? r : OLEUI_ERR_DIALOGFAILURE;
}

/**
 * @brief Object Properties: not written yet; the structure checked, then OLEUI_ERR_DIALOGFAILURE.
 * @param p the dialog's structure
 * @return an error
 */
UINT WINAPI OleUIObjectPropertiesA(LPOLEUIOBJECTPROPSA p)
{
    if (!p)
        return OLEUI_ERR_STRUCTURENULL;
    if (p->cbStruct != sizeof *p)
        return OLEUI_ERR_CBSTRUCTINCORRECT;
    return OLEUI_ERR_DIALOGFAILURE;
}
