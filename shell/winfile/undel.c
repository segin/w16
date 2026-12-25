/**
 * @file undel.c
 * @brief w16 File Manager: File > Undelete, by the library WINFILE.INI
 * [Settings] UNDELETE.DLL= names (MS-DOS 6's undelete for Windows sets
 * it).
 *
 * The interface is the Windows 3.1 SDK's (vol. 1 ch. 16.6, vol. 2
 * UndeleteFile): the library exports UndeleteFile(hwndParent, lpszDir; the
 * parent the directory window: WF28), which
 * shows its own box for the directory and returns -1 on an error, IDOK after a file
 * came back (the directory is read again), IDCANCEL.
 */
#include "winfile.h"

typedef int (WINAPI *PUNDELETE)(HWND, LPSTR);
static HINSTANCE lib;
static PUNDELETE undelete;

/** @brief Loads the library, when there is one, and puts Undelete in the
 *  File menu, below Delete. */
void undelete_init(HMENU bar)
{
    char path[PATHLEN];
    UINT mode;
    HMENU file = GetSubMenu(bar, MENU_FILE);
    int i;
    if (!GetPrivateProfileString(INI_SETTINGS, "UNDELETE.DLL", "", path, sizeof path, INI_FILE))
        return;
    mode = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    lib = LoadLibrary(path);
    SetErrorMode(mode);
    if (lib < HINSTANCE_ERROR) {
        lib = NULL;
        return;
    }
    undelete = (PUNDELETE)GetProcAddress(lib, "UNDELETEFILE");
    if (!undelete) {
        undelete_free();
        return;
    }
    for (i = GetMenuItemCount(file) - 1; i >= 0; i--)
        if (GetMenuItemID(file, i) == IDM_DELETE) {
            InsertMenu(file, i + 1, MF_BYPOSITION | MF_STRING, IDM_UNDELETE, load_str(IDS_MUNDELETE));
            break;
        }
}

void undelete_command(LPDIRWIN d)
{
    char dir[PATHLEN];
    if (!undelete || !d)
        return;
    s_cpy(dir, d->path, sizeof dir);
    if (undelete(d->hwnd, dir) == IDOK) {
        refresh_all();
        tree_refresh(d);
    }
}

void undelete_free(void)
{
    if (lib)
        FreeLibrary(lib);
    lib = NULL;
    undelete = NULL;
}
