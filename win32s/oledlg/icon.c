/**
 * @file icon.c
 * @brief w16's OLEDLG: the METAFILEPICTs of an icon and its label
 * (OLE32's OleGetIconOfClass and OleGetIconOfFile make them; the dialogs
 * show them in the icon box and give them back as hMetaPict).
 */
#include "odi.h"
#include <shellapi.h>

/**
 * @brief Frees a METAFILEPICT and its metafile.
 * @param g the picture (may be NULL)
 */
void OleUIMetafilePictIconFree(HGLOBAL g)
{
    METAFILEPICT *mp;
    if (!g)
        return;
    mp = (METAFILEPICT *)GlobalLock(g);
    if (mp) {
        if (mp->hMF)
            DeleteMetaFile(mp->hMF);
        GlobalUnlock(g);
    }
    GlobalFree(g);
}

/**
 * @brief A class's icon and label as a METAFILEPICT (OleGetIconOfClass).
 * @param clsid the class
 * @param label the label, or NULL for the class's own
 * @return the picture, or NULL
 */
HGLOBAL od_icon_of_class(REFCLSID clsid, const char *label)
{
    WCHAR w[128];
    if (label)
        MultiByteToWideChar(CP_ACP, 0, label, -1, w, 128);
    return OleGetIconOfClass(clsid, label ? w : 0, label ? FALSE : TRUE);
}

/**
 * @brief A class's icon as an HICON: its DefaultIcon ("path,index"), else
 *        its LocalServer's first icon, else the generic application icon.
 * @param clsid the class
 * @return the icon (DestroyIcon it unless it is the generic one)
 */
HICON od_hicon_of_class(REFCLSID clsid)
{
    static const char *const keys[] = { "DefaultIcon", "LocalServer" };
    char key[128], v[260];
    LPOLESTR w;
    LONG n;
    int i, k, idx;
    HICON ic;
    if (StringFromCLSID(clsid, &w) != S_OK)
        return LoadIconA(0, IDI_APPLICATION);
    lstrcpyA(key, "CLSID\\");
    for (i = 0; w[i] && i < 40; i++)
        key[6 + i] = (char)w[i];
    key[6 + i] = 0;
    CoTaskMemFree(w);
    for (k = 0; k < 2; k++) {
        char sub[160];
        wsprintfA(sub, "%s\\%s", (LPSTR)key, (LPSTR)keys[k]);
        n = sizeof v;
        if (RegQueryValueA(HKEY_CLASSES_ROOT, sub, v, &n) != ERROR_SUCCESS || !v[0])
            continue;
        idx = 0;
        for (i = lstrlenA(v); i > 0 && v[i - 1] != ','; i--)
            ;
        if (k == 0 && i > 0) {
            idx = 0;
            for (n = i; v[n] >= '0' && v[n] <= '9'; n++)
                idx = idx * 10 + v[n] - '0';
            v[i - 1] = 0;
        }
        /* (a server's command line: the program's path alone) */
        for (i = 0; v[i] && v[i] != ' '; i++)
            ;
        v[i] = 0;
        ic = ExtractIconA(od_inst, v, idx);
        if (ic && ic != (HICON)1)
            return ic;
    }
    return LoadIconA(0, IDI_APPLICATION);
}

/**
 * @brief A file's icon and name as a METAFILEPICT (OleGetIconOfFile).
 * @param file the file's path
 * @param link whether the label marks a link
 * @return the picture, or NULL
 */
HGLOBAL od_icon_of_file(const char *file, BOOL link)
{
    WCHAR w[260];
    MultiByteToWideChar(CP_ACP, 0, file, -1, w, 260);
    return OleGetIconOfFile(w, link);
}
