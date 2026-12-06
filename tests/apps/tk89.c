/*
 * tk89.c - TK89: Windows reading the disk without a pause, as a busy
 * desktop's programs do (tests/qemuboxcheck.sh load; ARCHITECTURE.md
 * 12.10). At each tick of a timer (every 55 ms) it reads 4 KB at 16
 * pseudo-random sectors of SYSTEM\GDI.EXE, so the System VM's DOS calls
 * go to the BIOS's disk (INT 13h) all the time, also while a DOS box
 * starts and loads COMMAND.COM through the same BIOS, then computes for
 * 40 ms: the System VM idles little, and a box switched out runs again
 * only after Windows' time slice. It has no window and runs until
 * Windows ends; it writes nothing (TK.LOG: its start only).
 */
#include <windows.h>

#define TK_REF "tk89ref.h"
#include "tklog.h"

static char buf[4096];

int __cdecl tmain(void)
{
    char path[144];
    OFSTRUCT of;
    HFILE f;
    MSG msg;
    long size;
    WORD x = 1, blocks, i;
    DWORD t;
    int n = GetSystemDirectory(path, sizeof path - 10);
    lstrcpy(path + n, "\\GDI.EXE");
    f = OpenFile(path, &of, OF_READ | OF_SHARE_DENY_NONE);
    out(f == HFILE_ERROR ? "TK89 no file\r\n" : "TK89 reading\r\n");
    if (f == HFILE_ERROR)
        return 1;
    size = _llseek(f, 0, 2);
    if (size <= (long)sizeof buf)
        return 1;
    blocks = (WORD)((size - sizeof buf) >> 9);     /* 512-byte sectors to start at */
    if (!SetTimer(NULL, 0, 55, NULL))
        return 1;
    while (GetMessage(&msg, NULL, 0, 0)) {
        if (msg.message == WM_TIMER) {
            for (i = 0; i < 16; i++) {
                x = x * 25173 + 13849;
                _llseek(f, (long)(x % blocks) << 9, 0);
                _lread(f, buf, sizeof buf);
            }
            t = GetTickCount();
            while (GetTickCount() - t < 40)
                ;
        }
        DispatchMessage(&msg);
    }
    return 0;
}
