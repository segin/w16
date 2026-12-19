/*
 * stubs.c - w16's MMSYSTEM.DLL: the exports not written yet
 * (ARCHITECTURE.md 23): mmDrvInstall and mciParseCommand (the joystick
 * functions are joy.c's). Each takes the arguments 3.1's pops and answers
 * 0.
 */
#include "mmsys.h"

/* Not documented; how many bytes of arguments each pops was measured on
   Windows 3.1 (tests/mmsystem/mmp.c, section pops) */
UINT MMAPI MMDRVINSTALL(WORD a0, DWORD a1, WORD a2)
{
    (void)a0;
    (void)a1;
    (void)a2;
    return 0;
}

/* UNVERIFIED: 3.1's faults with ten zero words (MMP, pops) */
DWORD MMAPI MCIPARSECOMMAND(WORD a0, DWORD a1, DWORD a2, DWORD a3, WORD a4)
{
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    return 0;
}
