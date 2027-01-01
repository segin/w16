/**
 * @file us66.c
 * @brief US66.EXE: what DlgDirList and DlgDirListComboBox leave of the program's text, and of the current folder, when the
 *        folder in it is there and when it is not (GitHub issue 7: programs try what was typed as a folder first, and open
 *        it as a file when that fails).
 * Run as the shell (boot-test case uspec); TK.LOG in the Windows directory; ends Windows.
 */
#include <windows.h>

extern WORD __cdecl entry_regs[];
static HFILE lf;
static char line[400], path[130];
static HWND box;

static void lg(const char *fmt, ...)
{
    int n = wvsprintf(line, fmt, (LPSTR)(&fmt + 1));
    line[n++] = '\r';
    line[n++] = '\n';
    _lwrite(lf, line, n);
}

/* INT 21h 39h: no function of 3.1's makes a folder */
static void make_folder(LPCSTR name)
{
    static char n[40];
    unsigned at = (unsigned)n;
    lstrcpy(n, name);
    _asm {
        mov dx, at
        mov ah, 39h
        int 21h
    }
}

static void one(LPCSTR text, UINT attr, BOOL combo)
{
    static char here[100], shown[100];
    OFSTRUCT of;
    int r, n;
    lstrcpy(path, "C:\\US66D\\*.*");
    DlgDirList(box, path, 0, 0, 0);
    SendDlgItemMessage(box, 100, LB_RESETCONTENT, 0, 0);
    SendDlgItemMessage(box, 101, CB_RESETCONTENT, 0, 0);
    SendDlgItemMessage(box, 100, LB_ADDSTRING, 0, (LPARAM)(LPSTR)"old");
    SendDlgItemMessage(box, 101, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"old");
    SetDlgItemText(box, 102, "before");
    lstrcpy(path, text);
    r = combo ? DlgDirListComboBox(box, path, 101, 102, attr) : DlgDirList(box, path, 100, 102, attr);
    OpenFile("X", &of, OF_PARSE);
    lstrcpy(here, of.szPathName);
    GetDlgItemText(box, 102, shown, sizeof shown);
    line[0] = 0;
    n = combo ? (int)SendDlgItemMessage(box, 101, CB_GETLBTEXT, 0, (LPARAM)(LPSTR)line) : (int)SendDlgItemMessage(box, 100, LB_GETTEXT, 0, (LPARAM)(LPSTR)line);
    /* (how many files C:\ and the Windows directory hold is the run's) */
    n = !n || n == LB_ERR ? 0 : !lstrcmp(line, "old") ? 2 : 1;
    lg("%s \"%s\" %02X: %d, text \"%s\", in %s, static \"%s\", list %s", (LPSTR)(combo ? "combo" : "list"), text, attr, r != 0, (LPSTR)path,
       (LPSTR)here, (LPSTR)shown, (LPSTR)(n == 2 ? "left" : n ? "filled" : "empty"));
}

/* what is listed, of C:\US66D (two folders and a file) */
static void items(LPCSTR text, UINT attr, int how)
{
    static char all[200], it[40];
    int i, n, id = how == 1 ? 101 : 100;
    LRESULT r;
    lstrcpy(path, "C:\\US66D\\*.*");
    DlgDirList(box, path, 0, 0, 0);
    SendDlgItemMessage(box, id, how == 1 ? CB_RESETCONTENT : LB_RESETCONTENT, 0, 0);
    lstrcpy(path, text);
    r = how == 2 ? SendDlgItemMessage(box, 100, LB_DIR, attr, (LPARAM)(LPSTR)path) :
        how ? DlgDirListComboBox(box, path, 101, 0, attr) : DlgDirList(box, path, 100, 0, attr);
    all[0] = 0;
    n = (int)SendDlgItemMessage(box, id, how == 1 ? CB_GETCOUNT : LB_GETCOUNT, 0, 0);
    for (i = 0; i < n; i++) {
        SendDlgItemMessage(box, id, how == 1 ? CB_GETLBTEXT : LB_GETTEXT, i, (LPARAM)(LPSTR)it);
        if (lstrlen(all) + lstrlen(it) < sizeof all - 2) { lstrcat(all, " "); lstrcat(all, it); }
    }
    lg("%s \"%s\" %04X: %d:%s", (LPSTR)(how == 2 ? "LB_DIR" : how ? "combo" : "list"), text, attr, how == 2 ? (int)r : r != 0, (LPSTR)all);
}

int __cdecl __far tmain(void)
{
    static const LPCSTR texts[] = {
        "NOTHERE.SNG\\*.SNG", "C:\\NOTHERE.SNG\\*.SNG", "ONE.SNG\\*.SNG", "C:\\US66D\\ONE.SNG\\*.SNG", "NOT\\DEEPER\\*.SNG",
        "SUB\\*.*", "SUB\\*.QQQ", "C:\\US66D\\SUB\\*.*", "SUB", "SUB\\", "C:\\US66D\\SUB", "..", "..\\*.*", ".", "\\", "C:\\", "C:", "C:SUB", "C:SUB\\*.*",
        "*.SNG", "*.QQQ", "C:*.SNG", "\\*.QQQ", "C:\\*.QQQ",
        "ONE.SNG", "NONE.SNG", "C:\\US66D\\ONE.SNG", "C:\\NONE.SNG", "SUB\\TWO.SNG", "SUB\\NONE", "\\NONE", "C:ONE.SNG", "NOT\\NONE",
        "", "Q:\\*.*", "Q:*.*", "Q:", "Q:\\NOT\\*.*", "Q:NONE", "?:\\*.*",
    };
    static const UINT attrs[] = { 0, DDL_DIRECTORY, DDL_DRIVES, DDL_DIRECTORY | DDL_DRIVES, DDL_EXCLUSIVE, DDL_DIRECTORY | DDL_EXCLUSIVE,
        DDL_DRIVES | DDL_EXCLUSIVE, DDL_DIRECTORY | DDL_DRIVES | DDL_EXCLUSIVE, DDL_ARCHIVE | DDL_READONLY };
    int i, k;
    typedef BOOL (FAR PASCAL *INITAPP)(HINSTANCE);
    HINSTANCE me = (HINSTANCE)entry_regs[5];
    ((INITAPP)GetProcAddress(GetModuleHandle("USER"), MAKEINTRESOURCE(5)))(me);
    GetWindowsDirectory(line, 100);
    lstrcat(line, "\\TK.LOG");
    lf = _lcreat(line, 0);
    make_folder("C:\\US66D");
    make_folder("C:\\US66D\\SUB");
    _lclose(_lcreat("C:\\US66D\\ONE.SNG", 0));
    _lclose(_lcreat("C:\\US66D\\SUB\\TWO.SNG", 0));
    box = CreateWindow("STATIC", "", WS_POPUP, 0, 0, 200, 200, 0, 0, me, NULL);
    CreateWindow("LISTBOX", "", WS_CHILD, 0, 0, 90, 90, box, (HMENU)100, me, NULL);
    CreateWindow("COMBOBOX", "", WS_CHILD | CBS_DROPDOWNLIST, 90, 0, 90, 90, box, (HMENU)101, me, NULL);
    CreateWindow("STATIC", "", WS_CHILD, 0, 90, 90, 20, box, (HMENU)102, me, NULL);
    for (k = 0; k < 2; k++)
        for (i = 0; i < sizeof texts / sizeof texts[0]; i++) one(texts[i], DDL_DIRECTORY, k);
    one("NOTHERE.SNG\\*.SNG", 0, FALSE);
    one("ONE.SNG", 0, FALSE);
    for (k = 0; k < 3; k++)
        for (i = 0; i < sizeof attrs / sizeof attrs[0]; i++) {
            items("*.SNG", attrs[i], k);
            items("*.QQQ", attrs[i], k);
        }
    lg("US66 end");
    _lclose(lf);
    return 0;
}
