/*
 * pending.c - w16's COMCTL32: the functions not written yet, each a plain
 * failure (0, or -1 where its failure is -1). Replaced control by control.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>               /* (not commctrl.h: its prototypes are the real ones) */

DWORD WINAPI CreateMappedBitmap(DWORD a0, DWORD a1, DWORD a2, DWORD a3, DWORD a4)
{
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    return 0;
}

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

DWORD WINAPI CreateToolbarEx(DWORD a0, DWORD a1, DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6, DWORD a7, DWORD a8, DWORD a9, DWORD a10, DWORD a11, DWORD a12)
{
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    (void)a6;
    (void)a7;
    (void)a8;
    (void)a9;
    (void)a10;
    (void)a11;
    (void)a12;
    return 0;
}

DWORD WINAPI CreateUpDownControl(DWORD a0, DWORD a1, DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6, DWORD a7, DWORD a8, DWORD a9, DWORD a10, DWORD a11)
{
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    (void)a6;
    (void)a7;
    (void)a8;
    (void)a9;
    (void)a10;
    (void)a11;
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

DWORD WINAPI ImageList_Add(DWORD a0, DWORD a1, DWORD a2)
{
    (void)a0;
    (void)a1;
    (void)a2;
    return (DWORD)-1;
}

DWORD WINAPI ImageList_AddMasked(DWORD a0, DWORD a1, DWORD a2)
{
    (void)a0;
    (void)a1;
    (void)a2;
    return (DWORD)-1;
}

DWORD WINAPI ImageList_BeginDrag(DWORD a0, DWORD a1, DWORD a2, DWORD a3)
{
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    return 0;
}

DWORD WINAPI ImageList_Create(DWORD a0, DWORD a1, DWORD a2, DWORD a3, DWORD a4)
{
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    return 0;
}

DWORD WINAPI ImageList_Destroy(DWORD a0)
{
    (void)a0;
    return 0;
}

DWORD WINAPI ImageList_DragEnter(DWORD a0, DWORD a1, DWORD a2)
{
    (void)a0;
    (void)a1;
    (void)a2;
    return 0;
}

DWORD WINAPI ImageList_DragLeave(DWORD a0)
{
    (void)a0;
    return 0;
}

DWORD WINAPI ImageList_DragMove(DWORD a0, DWORD a1)
{
    (void)a0;
    (void)a1;
    return 0;
}

DWORD WINAPI ImageList_DragShowNolock(DWORD a0)
{
    (void)a0;
    return 0;
}

DWORD WINAPI ImageList_Draw(DWORD a0, DWORD a1, DWORD a2, DWORD a3, DWORD a4, DWORD a5)
{
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return 0;
}

DWORD WINAPI ImageList_DrawEx(DWORD a0, DWORD a1, DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6, DWORD a7, DWORD a8, DWORD a9)
{
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    (void)a6;
    (void)a7;
    (void)a8;
    (void)a9;
    return 0;
}

DWORD WINAPI ImageList_EndDrag(void)
{
    return 0;
}

DWORD WINAPI ImageList_GetBkColor(DWORD a0)
{
    (void)a0;
    return 0;
}

DWORD WINAPI ImageList_GetDragImage(DWORD a0, DWORD a1)
{
    (void)a0;
    (void)a1;
    return 0;
}

DWORD WINAPI ImageList_GetIcon(DWORD a0, DWORD a1, DWORD a2)
{
    (void)a0;
    (void)a1;
    (void)a2;
    return 0;
}

DWORD WINAPI ImageList_GetIconSize(DWORD a0, DWORD a1, DWORD a2)
{
    (void)a0;
    (void)a1;
    (void)a2;
    return 0;
}

DWORD WINAPI ImageList_GetImageCount(DWORD a0)
{
    (void)a0;
    return 0;
}

DWORD WINAPI ImageList_GetImageInfo(DWORD a0, DWORD a1, DWORD a2)
{
    (void)a0;
    (void)a1;
    (void)a2;
    return 0;
}

DWORD WINAPI ImageList_LoadImageA(DWORD a0, DWORD a1, DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6)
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

DWORD WINAPI ImageList_LoadImageW(DWORD a0, DWORD a1, DWORD a2, DWORD a3, DWORD a4, DWORD a5, DWORD a6)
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

DWORD WINAPI ImageList_Merge(DWORD a0, DWORD a1, DWORD a2, DWORD a3, DWORD a4, DWORD a5)
{
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return 0;
}

DWORD WINAPI ImageList_Read(DWORD a0)
{
    (void)a0;
    return 0;
}

DWORD WINAPI ImageList_Remove(DWORD a0, DWORD a1)
{
    (void)a0;
    (void)a1;
    return 0;
}

DWORD WINAPI ImageList_Replace(DWORD a0, DWORD a1, DWORD a2, DWORD a3)
{
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    return 0;
}

DWORD WINAPI ImageList_ReplaceIcon(DWORD a0, DWORD a1, DWORD a2)
{
    (void)a0;
    (void)a1;
    (void)a2;
    return (DWORD)-1;
}

DWORD WINAPI ImageList_SetBkColor(DWORD a0, DWORD a1)
{
    (void)a0;
    (void)a1;
    return 0;
}

DWORD WINAPI ImageList_SetDragCursorImage(DWORD a0, DWORD a1, DWORD a2, DWORD a3)
{
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    return 0;
}

DWORD WINAPI ImageList_SetIconSize(DWORD a0, DWORD a1, DWORD a2)
{
    (void)a0;
    (void)a1;
    (void)a2;
    return 0;
}

DWORD WINAPI ImageList_SetOverlayImage(DWORD a0, DWORD a1, DWORD a2)
{
    (void)a0;
    (void)a1;
    (void)a2;
    return 0;
}

DWORD WINAPI ImageList_Write(DWORD a0, DWORD a1)
{
    (void)a0;
    (void)a1;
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
