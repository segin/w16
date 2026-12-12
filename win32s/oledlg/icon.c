/**
 * @file icon.c
 * @brief w16's OLEDLG: the METAFILEPICTs of an icon and its label
 * (OLE32's OleGetIconOfClass and OleGetIconOfFile make them; the dialogs
 * show them in the icon box and give them back as hMetaPict).
 */
#include "odi.h"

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
