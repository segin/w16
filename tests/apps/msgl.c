/**
 * @file msgl.c
 * @brief MSGL.EXE: starts C:\MSGL.TXT's program (its first line) and writes the messages MSGD.DLL sees to C:\MSGL.LOG.
 */
#include <windows.h>

extern WORD __cdecl entry_regs[];
extern int CALLBACK MSGD_ON(HINSTANCE);
extern BOOL CALLBACK MSGD_LINE(WORD, LPSTR);

int __cdecl __far tmain(void)
{
    static char line[200], prog[80];
    HFILE f;
    WORD i = 0;
    int n;
    MSG m;
    typedef BOOL (FAR PASCAL *INITAPP)(HINSTANCE);
    ((INITAPP)GetProcAddress(GetModuleHandle("USER"), MAKEINTRESOURCE(5)))((HINSTANCE)entry_regs[5]);
    f = _lopen("C:\\MSGL.TXT", OF_READ);
    n = _lread(f, prog, sizeof prog - 1);
    _lclose(f);
    for (n = 0; prog[n] >= ' '; n++) ;
    prog[n] = 0;
    MSGD_ON(GetModuleHandle("MSGD"));
    f = _lcreat("C:\\MSGL.LOG", 0);
    _lclose(f);
    WinExec(prog, SW_SHOWNORMAL);
    SetTimer(NULL, 1, 1000, NULL);
    while (GetMessage(&m, NULL, 0, 0)) {
        f = _lopen("C:\\MSGL.LOG", OF_WRITE);
        _llseek(f, 0, 2);
        while (MSGD_LINE(i, line)) { _lwrite(f, line, lstrlen(line)); i++; }
        _lclose(f);
    }
    return 0;
}
