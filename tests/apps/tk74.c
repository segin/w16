/*
 * tk74.c - TK74.EXE: FindResource by name through a name table (resource
 * type 15, RT_NAMETABLE; Pietrek and Schulman list the type as
 * "eliminated in Windows 3.1 NE files", but programs linked for Windows
 * 3.0 have one: the Entertainment Pack setups ask for their dialogs by
 * the names in it, and on w16 DialogBox failed, 2026-11-25). Its
 * resources (tk74.rc, the table from tk74nt.py): RCDATA 1 "one", 2 "two",
 * 3 "three", RCDATA "REAL" "real", DIALOG 1, and table entries
 *   FIRST -> RCDATA 1, second -> RCDATA 2, NOBIT -> RCDATA 3 (id without
 *   8000h), MENUONLY -> MENU 1, TNAMED -> RCDATA 1 with the type name
 *   "XYZ", REAL -> RCDATA 2, MISSING -> RCDATA 9, DLGNAME -> DIALOG 1.
 * Writes, for each query, OBS NAME/TYPE=what FindResource found: the
 * RCDATA's text, "dialog" (a resource that is not RCDATA), or 0.
 */
#include <windows.h>

#define TK_REF "tk74ref.h"
#include "tklog.h"

static HINSTANCE hinst;

static void query(LPCSTR name, LPCSTR type, const char *tname)
{
    HRSRC h = FindResource(hinst, name, type);
    out("OBS ");
    out(HIWORD((DWORD)(LPCSTR)name) ? (LPCSTR)name : "1(int)");
    out("/");
    out(tname);
    out("=");
    if (!h)
        out("0");
    else if (type != RT_DIALOG) {
        HGLOBAL g = LoadResource(hinst, h);
        LPSTR p = g ? LockResource(g) : NULL;
        out(p ? p : "(not loaded)");
        if (g) {
            GlobalUnlock(g);
            FreeResource(g);
        }
    } else
        out(SizeofResource(hinst, h) ? "found" : "found, size 0");
    out("\r\n");
}

int __cdecl tmain(void)
{
    hinst = (HINSTANCE)init_regs[5];    /* InitTask's DI */
    out("TK74 start\r\n");
    query("FIRST", RT_RCDATA, "rcdata");
    query("first", RT_RCDATA, "rcdata");
    query("First", RT_RCDATA, "rcdata");
    query("SECOND", RT_RCDATA, "rcdata");
    query("second", RT_RCDATA, "rcdata");
    query("NOBIT", RT_RCDATA, "rcdata");
    query("MENUONLY", RT_RCDATA, "rcdata");
    query("MENUONLY", RT_MENU, "menu");
    query("TNAMED", RT_RCDATA, "rcdata");
    query("REAL", RT_RCDATA, "rcdata");
    query("MISSING", RT_RCDATA, "rcdata");
    query("DLGNAME", RT_DIALOG, "dialog");
    query("DLGNAME", RT_RCDATA, "rcdata");
    query("NONE", RT_RCDATA, "rcdata");
    query("#2", RT_RCDATA, "rcdata");
    query("FIRST", "XYZ", "xyz");
    query("TNAMED", "XYZ", "xyz");
    query("LEVELS", "DATA", "DATA");
    query("levels", "data", "data");
    query("LEVELS", MAKEINTRESOURCE(32513), "32513");
    query("LEVELS", "#32513", "#32513");
    query("#1", "DATA", "DATA");
    query(MAKEINTRESOURCE(1), "DATA", "DATA");
    query("LOWER", "DATA", "DATA");
    query("SECOND2", "DATA", "DATA");
    query("SECOND2", "OTHER", "OTHER");
    query("POP", "WAVE", "WAVE");
    query("POP", "DATA", "DATA");
    query("THING", "MYTYPE", "MYTYPE");
    query("#1", "MYTYPE", "MYTYPE");
    query("LEVELS", "MYTYPE", "MYTYPE");
    query("GONE", "DATA", "DATA");
    query("LOST", "NOTYPE", "NOTYPE");
    query("NONE", "DATA", "DATA");
    query("LEVELS", "NONE", "NONE");
    query("BLEVELS", "BDATA", "BDATA");
    query("blevels", "bdata", "bdata");
    query("BLEVELS", MAKEINTRESOURCE(32513), "32513");
    query("#1", "BDATA", "BDATA");
    query(MAKEINTRESOURCE(1), "BDATA", "BDATA");
    query("#2", "BDATA", "BDATA");
    query("BLOWER", "BDATA", "BDATA");
    query("BSECOND", "BDATA", "BDATA");
    query("BSECOND", "BOTHER", "BOTHER");
    query("BPOP", "BWAVE", "BWAVE");
    query("BPOP", "BDATA", "BDATA");
    query("BTHING", "MYTYPE", "MYTYPE");
    query("BGONE", "BDATA", "BDATA");
    query("BLOST", "BNOTYPE", "BNOTYPE");
    query("BNOBIT", "BDATA", "BDATA");
    query("BRCDATA", "BRC", "BRC");
    query("BRCDATA", MAKEINTRESOURCE(10), "10");
    query("NONE", "BDATA", "BDATA");
    query("FIRST", "BRC", "BRC");
    query("#1", "CTYPE", "CTYPE");
    query("#2", "CTYPE", "CTYPE");
    query("#3", "CTYPE", "CTYPE");
    query("C1", "CTYPE", "CTYPE");
    query("C2", "CTYPE", "CTYPE");
    query("C9", "CTYPE", "CTYPE");
    query("C9", MAKEINTRESOURCE(32516), "32516");
    query("#1", "DTYPE", "DTYPE");
    query("#1", "dtype", "dtype");
    query("#2", "DTYPE", "DTYPE");
    query("#2", "dtype", "dtype");
    query("D1", "DTYPE", "DTYPE");
    query("D2", "dtype", "dtype");
    query("#1", "ETYPE", "ETYPE");
    query("#2", "ETYPE", "ETYPE");
    query("E1", "ETYPE", "ETYPE");
    query("E2", "ETYPE", "ETYPE");
    query("#2", MAKEINTRESOURCE(32516), "32516");
    out("TK74 end\r\n");
    return 0;
}
