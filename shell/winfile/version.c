/**
 * @file version.c
 * @brief w16 File Manager, Properties in WfW 3.11's look: a file's version
 * information by VER.DLL (loaded when it is wanted, so that File Manager
 * runs without it).
 *
 * "Version:" and "Copyright:" show FileVersion and LegalCopyright, or "Not
 * marked"; the others the file has are listed by name below, with the
 * chosen one's text beside (observed: obs WW3, WW7). The strings are those
 * of the file's first translation (\VarFileInfo\Translation), else of
 * American English in Windows' or the ASCII code page.
 */
#include "winfile.h"

typedef DWORD (WINAPI *PVERSIZE)(LPSTR, DWORD FAR *);
typedef BOOL (WINAPI *PVERINFO)(LPSTR, DWORD, DWORD, LPVOID);
typedef UINT (WINAPI *PLANGNAME)(UINT, LPSTR, UINT);
typedef BOOL (WINAPI *PVERVALUE)(LPVOID, LPSTR, LPVOID FAR *, UINT FAR *);

static HINSTANCE ver;
static HGLOBAL hinfo;
static LPVOID info;
static PVERVALUE value;
static char language[64];               /* its name */
static char lang[32];                   /* "\StringFileInfo\040904E4\" */

/* the keys, as the resource has them, and what the list calls them */
static const struct { LPCSTR key, name; } items[] = {
    { "Comments", "Comments" }, { "CompanyName", "Company Name" },
    { "FileDescription", "File Description" }, { "InternalName", "Internal Name" },
    { "", "Language" }, { "LegalTrademarks", "Legal Trademarks" }, { "OriginalFilename", "Original Filename" },
    { "PrivateBuild", "Private Build Description" }, { "ProductName", "Product Name" },
    { "ProductVersion", "Product Version" }, { "SpecialBuild", "Special Build Description" },
};
#define NITEMS  ((int)(sizeof items / sizeof items[0]))

/** @brief One string of the file's version resource, or NULL. */
static LPSTR string(LPCSTR key)
{
    char t[64];
    LPVOID p = NULL;
    UINT n = 0;
    if (!info)
        return NULL;
    if (!*key)
        return language[0] ? language : NULL;
    s_cpy(t, lang, sizeof t);
    s_cat(t, key, sizeof t);
    return value(info, t, &p, &n) && n && p && *(LPSTR)p ? (LPSTR)p : NULL;
}

/** @brief Finds the block of strings to use. @return FALSE if none */
static BOOL find_lang(void)
{
    static const char hex[] = "0123456789ABCDEF";
    static LPCSTR other[2] = { "040904E4", "04090000" };
    LPVOID p;
    UINT n;
    int i;
    char t[32];
    if (value(info, "\\VarFileInfo\\Translation", &p, &n) && n >= 4) {
        WORD l = ((WORD FAR *)p)[0], c = ((WORD FAR *)p)[1];
        s_cpy(lang, "\\StringFileInfo\\", sizeof lang);
        for (i = 0; i < 4; i++) {
            lang[16 + i] = hex[(l >> (12 - 4 * i)) & 15];
            lang[20 + i] = hex[(c >> (12 - 4 * i)) & 15];
        }
        lang[24] = 0;
        if (value(info, lang, &p, &n)) {
            s_cat(lang, "\\", sizeof lang);
            return TRUE;
        }
    }
    for (i = 0; i < 2; i++) {
        s_cpy(t, "\\StringFileInfo\\", sizeof t);
        s_cat(t, other[i], sizeof t);
        if (value(info, t, &p, &n)) {
            s_cpy(lang, t, sizeof lang);
            s_cat(lang, "\\", sizeof lang);
            return TRUE;
        }
    }
    return FALSE;
}

/** @brief The version information of a file put in Properties' box; none:
 *  its part of the box disabled. */
void version_init(HWND box, LPCSTR path)
{
    UINT mode = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    PVERSIZE size;
    PVERINFO get;
    DWORD h = 0, n;
    int i, k;
    LPSTR s;
    BOOL any = FALSE;
    version_free();
    language[0] = 0;
    ver = LoadLibrary("VER.DLL");
    SetErrorMode(mode);
    if (ver < HINSTANCE_ERROR) {
        ver = NULL;
    } else {
        size = (PVERSIZE)GetProcAddress(ver, "GetFileVersionInfoSize");
        get = (PVERINFO)GetProcAddress(ver, "GetFileVersionInfo");
        value = (PVERVALUE)GetProcAddress(ver, "VerQueryValue");
        if (size && get && value && (n = size((LPSTR)path, &h)) != 0 && n < 0xFFF0UL &&
            (hinfo = GlobalAlloc(GMEM_MOVEABLE, n)) != NULL) {
            info = GlobalLock(hinfo);
            if (!get((LPSTR)path, h, n, info) || !find_lang()) {
                GlobalUnlock(hinfo);
                GlobalFree(hinfo);
                hinfo = NULL;
                info = NULL;
            } else {
                PLANGNAME name = (PLANGNAME)GetProcAddress(ver, "VerLanguageName");
                LPVOID p;
                UINT k2;
                if (name && value(info, "\\VarFileInfo\\Translation", &p, &k2) && k2 >= 4)
                    name(*(WORD FAR *)p, language, sizeof language);
            }
        }
    }
    {
        /* the text's top beside the list's (the edit's border puts it a
           pixel down) */
        RECT a, b;
        GetWindowRect(GetDlgItem(box, IDD_VERLIST), &a);
        GetWindowRect(GetDlgItem(box, IDD_VERTEXT), &b);
        ScreenToClient(box, (LPPOINT)&a.left);
        ScreenToClient(box, (LPPOINT)&b.left);
        SetWindowPos(GetDlgItem(box, IDD_VERTEXT), NULL, b.left, a.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    }
    s = string("FileVersion");
    SetDlgItemText(box, IDD_VERSION, s ? s : load_str(IDS_NOTMARKED));
    s = string("LegalCopyright");
    SetDlgItemText(box, IDD_COPYRIGHT, s ? s : load_str(IDS_NOTMARKED));
    for (i = 0; i < NITEMS; i++)
        if (string(items[i].key)) {
            k = (int)SendDlgItemMessage(box, IDD_VERLIST, LB_ADDSTRING, 0, (LPARAM)items[i].name);
            SendDlgItemMessage(box, IDD_VERLIST, LB_SETITEMDATA, k, i);
            any = TRUE;
        }
    if (any) {
        SendDlgItemMessage(box, IDD_VERLIST, LB_SETCURSEL, 0, 0);
        version_select(box);
    } else {
        EnableWindow(GetDlgItem(box, IDD_VERFRAME), FALSE);
        EnableWindow(GetDlgItem(box, IDD_VERLIST), FALSE);
        EnableWindow(GetDlgItem(box, IDD_VERTEXT), FALSE);
    }
}

/** @brief The chosen item's text. */
void version_select(HWND box)
{
    int i = (int)SendDlgItemMessage(box, IDD_VERLIST, LB_GETCURSEL, 0, 0);
    LPSTR s = NULL;
    if (i >= 0)
        s = string(items[(int)SendDlgItemMessage(box, IDD_VERLIST, LB_GETITEMDATA, i, 0)].key);
    SetDlgItemText(box, IDD_VERTEXT, s ? s : (LPSTR)"");
}

void version_free(void)
{
    if (hinfo) {
        GlobalUnlock(hinfo);
        GlobalFree(hinfo);
    }
    hinfo = NULL;
    info = NULL;
    if (ver)
        FreeLibrary(ver);
    ver = NULL;
}
