/*
 * mbh.c - MBH.EXE: a MessageBox of type MB_OK | MB_ICONHAND |
 * MB_SYSTEMMODAL (1010h), as Photoshop 4.0.1 shows its "requires at
 * least a 256-color display" with under Win32s: run under Windows 3.1's
 * USER and w16's, the screen with the box compared (Windows 3.1 draws it
 * as its caption-less system-modal box, the caption inside, no icon).
 * The command line's first character, if any, picks another type: 'q'
 * MB_ICONQUESTION | MB_SYSTEMMODAL, 'n' MB_ICONHAND alone, 'y'
 * MB_YESNO | MB_ICONHAND | MB_SYSTEMMODAL.
 */
#include <windows.h>

extern WORD __cdecl init_regs[7];    /* ax bx cx dx si di es */
extern void __cdecl log_write(const char FAR *buf, WORD len);

int __cdecl tmain(void)
{
    const char FAR *cmd = (const char FAR *)MAKELP(init_regs[6], init_regs[1]);
    UINT type = MB_OK | MB_ICONHAND | MB_SYSTEMMODAL;
    int r;
    char b[16];
    while (*cmd == ' ')
        cmd++;
    if (*cmd == 'q') type = MB_OK | MB_ICONQUESTION | MB_SYSTEMMODAL;
    if (*cmd == 'n') type = MB_OK | MB_ICONHAND;
    if (*cmd == 'y') type = MB_YESNO | MB_ICONHAND | MB_SYSTEMMODAL;
    {
        /* (after start-up has settled: five seconds of messages first) */
        DWORD t0 = GetTickCount();
        MSG m;
        while (GetTickCount() - t0 < 5000)
            if (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) {
                TranslateMessage(&m);
                DispatchMessage(&m);
            }
    }
    log_write("MBH box\r\n", 9);
    r = MessageBox(NULL, "Adobe Photoshop requires at least a 256-color display to run.",
                   "Adobe Photoshop", type);
    wsprintf(b, "MBH %d\r\n", r);
    log_write(b, lstrlen(b));
    return 0;
}
