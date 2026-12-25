/**
 * @file cwd.c
 * @brief CWD.EXE: the drive and directory it is started in, into C:\\CWD.LOG
 * (a program from WIN.INI's run=: tests/win32s/ownrun.sh OUT CWD.EXE).
 */
#include <windows.h>

/* DOS: the drive; a drive's directory, without its first backslash */
BYTE dos_drive(void);
#pragma aux dos_drive = "mov ah, 19h" "int 21h" value [al] modify [ah bx cx dx];
void dos_dir(LPSTR to);
#pragma aux dos_dir = "push ds" "mov ds, dx" "xor dl, dl" "mov ah, 47h" "int 21h" "pop ds" parm [dx si] modify [ax];
extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);
extern WORD __cdecl init_regs[7];

int __cdecl tmain(void)
{
    static char b[80], line[100];
    HFILE f;
    WaitEvent(0);
    InitApp((HINSTANCE)init_regs[5]);
    b[0] = (char)('A' + dos_drive()); b[1] = ':'; b[2] = '\\';
    dos_dir(b + 3);
    wsprintf(line, "%s\r\n", (LPSTR)b);
    if ((f = _lcreat("C:\\CWD.LOG", 0)) != HFILE_ERROR) { _lwrite(f, line, lstrlen(line)); _lclose(f); }
    ExitWindows(0, 0);
    return 0;
}
