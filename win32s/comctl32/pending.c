/*
 * pending.c - w16's COMCTL32: the functions not written yet, each a plain
 * failure (0, or -1 where its failure is -1). Replaced control by control.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>               /* (not commctrl.h: its prototypes are the real ones) */


DWORD WINAPI CreatePropertySheetPageA(DWORD a0)
{
    (void)a0;
    return 0;
}

DWORD WINAPI CreatePropertySheetPageW(DWORD a0)
{
    (void)a0;
    return 0;
}



DWORD WINAPI DestroyPropertySheetPage(DWORD a0)
{
    (void)a0;
    return 0;
}

DWORD WINAPI DrawInsert(DWORD a0, DWORD a1, DWORD a2)
{
    (void)a0;
    (void)a1;
    (void)a2;
    return 0;
}

DWORD WINAPI GetEffectiveClientRect(DWORD a0, DWORD a1, DWORD a2)
{
    (void)a0;
    (void)a1;
    (void)a2;
    return 0;
}































DWORD WINAPI LBItemFromPt(DWORD a0, DWORD a1, DWORD a2, DWORD a3)
{
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    return (DWORD)-1;
}

DWORD WINAPI MakeDragList(DWORD a0)
{
    (void)a0;
    return 0;
}

DWORD WINAPI MenuHelp(DWORD a0, DWORD a1, DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6)
{
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    (void)a6;
    return 0;
}

DWORD WINAPI PropertySheetA(DWORD a0)
{
    (void)a0;
    return (DWORD)-1;
}

DWORD WINAPI PropertySheetW(DWORD a0)
{
    (void)a0;
    return (DWORD)-1;
}

DWORD WINAPI ShowHideMenuCtl(DWORD a0, DWORD a1, DWORD a2)
{
    (void)a0;
    (void)a1;
    (void)a2;
    return 0;
}
