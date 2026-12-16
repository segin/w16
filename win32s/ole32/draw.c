/**
 * @file draw.c
 * @brief w16's OLE32: IViewObject::Draw into a metafile, as Win32s's.
 *
 * Win32s's OLE32 plays an object's metafile picture into a metafile DC
 * itself: 16-bit OLE 2, which w16's OLE32 hands every other Draw to, is not
 * asked (W32RO with OLE 2's GDI calls recorded, tests/win32s/w32rogdi.sh:
 * on Windows 3.1 OLE 2 makes no metafile call at all). OLE 2's own playing
 * writes the picture's window origin both before and after its extent
 * (SetWindowOrg, SetWindowExt, SetWindowOrg); Win32s's writes it after the
 * extent alone (SetWindowExt, SetWindowOrg), the rest the same: RICHEDIT's
 * RTF picture of an object was one record longer on w16. So OLE 2 draws
 * into a metafile of w16's, and its records go to the caller's DC through
 * EnumMetaFile and PlayMetaFileRecord, a SetWindowOrg that is followed by
 * SetWindowExt and the same SetWindowOrg left out. Any other DC: OLE 2's
 * drawing, as before.
 */
#include "ole32i.h"

u32 __stdcall GetDeviceCaps(u32 hdc, s32 index);
u32 __stdcall CreateMetaFileA(const char *name);
u32 __stdcall CloseMetaFile(u32 hdc);
u32 __stdcall DeleteMetaFile(u32 hmf);
u32 __stdcall GetMetaFileBitsEx(u32 hmf, u32 cb, void *buf);
u32 __stdcall EnumMetaFile(u32 hdc, u32 hmf, void *proc, u32 lp);
u32 __stdcall PlayMetaFileRecord(u32 hdc, void *ht, const void *rec, u32 n);
u32 __stdcall GetProcessHeap(void);
void *__stdcall HeapAlloc(u32 heap, u32 flags, u32 n);
u32 __stdcall HeapFree(u32 heap, u32 flags, void *p);

#define TECHNOLOGY      2
#define DT_METAFILE     5
#define META_SETWINDOWORG 0x020B
#define META_SETWINDOWEXT 0x020C

u32 __stdcall IViewObject_Draw_32g(void *th, u32 a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5, u32 a6,
                                   u32 a7, u32 a8, u32 a9);
u32 __stdcall IViewObject2_Draw_32g(void *th, u32 a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5, u32 a6,
                                    u32 a7, u32 a8, u32 a9);

typedef u32(__stdcall *DRAWFN)(void *, u32, u32, u32, u32, u32, u32, u32, u32, u32, u32);

/** The replay's state: which records (in order) are left out. */
typedef struct {
    u32 hdc;
    const u8 *skip;                     /**< one byte a record, 1: left out */
    u32 n, i;
} REPLAY;

/**
 * @brief EnumMetaFile's procedure: each record played into the caller's
 *        DC unless it is left out.
 */
static s32 __stdcall replay_rec(u32 hdc, void *ht, const u16 *rec, s32 nobj, u32 lp)
{
    REPLAY *r = (REPLAY *)lp;
    (void)hdc;
    if (r->i < r->n && r->skip[r->i++])
        return 1;
    PlayMetaFileRecord(r->hdc, ht, rec, (u32)nobj);
    return 1;
}

/**
 * @brief The records of hmf to hdc, a doubled window origin left out.
 * @param hmf  OLE 2's drawing
 * @param hdc  the caller's metafile DC
 */
static void replay(u32 hmf, u32 hdc)
{
    u32 size = GetMetaFileBitsEx(hmf, 0, 0), at, n = 0, k;
    u8 *bits, *skip;
    u32 *pos;
    REPLAY r;
    if (!size)
        return;
    bits = HeapAlloc(GetProcessHeap(), 0, size);
    if (!bits)
        return;
    GetMetaFileBitsEx(hmf, size, bits);
    /* the records after the header (its size in words at +2), each its
       size in words, then its function; the last one 0 */
    pos = HeapAlloc(GetProcessHeap(), 0, (size / 6 + 1) * sizeof(u32));
    skip = HeapAlloc(GetProcessHeap(), 8 /* zeroed */, size / 6 + 1);
    if (pos && skip) {
        at = *(u16 *)(bits + 2) * 2;
        while (at + 6 <= size) {
            u32 words = *(u32 *)(bits + at);
            if (words < 3 || !*(u16 *)(bits + at + 4))
                break;
            pos[n++] = at;
            at += words * 2;
        }
        /* SetWindowOrg, SetWindowExt, the same SetWindowOrg: the first
           one is OLE 2's own (Win32s's playing writes it once, after) */
        for (k = 0; k + 2 < n; k++) {
            const u8 *a = bits + pos[k], *b = bits + pos[k + 1], *c = bits + pos[k + 2];
            if (*(u16 *)(a + 4) == META_SETWINDOWORG && *(u16 *)(b + 4) == META_SETWINDOWEXT
                && *(u16 *)(c + 4) == META_SETWINDOWORG && *(u32 *)a == 5 && *(u32 *)c == 5
                && *(u32 *)(a + 6) == *(u32 *)(c + 6))
                skip[k] = 1;
        }
        r.hdc = hdc;
        r.skip = skip;
        r.n = n;
        r.i = 0;
        EnumMetaFile(hdc, hmf, (void *)replay_rec, (u32)&r);
    }
    if (pos)
        HeapFree(GetProcessHeap(), 0, pos);
    if (skip)
        HeapFree(GetProcessHeap(), 0, skip);
    HeapFree(GetProcessHeap(), 0, bits);
}

/**
 * @brief Draw: into a metafile DC through a metafile of w16's (above),
 *        any other DC as generated.
 * @param a5 hdcDraw
 */
static u32 draw(DRAWFN gen, void *th, u32 a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5, u32 a6, u32 a7,
                u32 a8, u32 a9)
{
    u32 t, r, hmf;
    if (!a5 || GetDeviceCaps(a5, TECHNOLOGY) != DT_METAFILE || (t = CreateMetaFileA(0)) == 0)
        return gen(th, a0, a1, a2, a3, a4, a5, a6, a7, a8, a9);
    r = gen(th, a0, a1, a2, a3, a4, t, a6, a7, a8, a9);
    hmf = CloseMetaFile(t);
    if (hmf) {
        if (!(r & 0x80000000u))
            replay(hmf, a5);
        DeleteMetaFile(hmf);
    }
    return r;
}

/** @brief IViewObject::Draw (slot 3). */
u32 __stdcall IViewObject_Draw_32(void *th, u32 a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5, u32 a6, u32 a7,
                                  u32 a8, u32 a9)
{
    return draw(IViewObject_Draw_32g, th, a0, a1, a2, a3, a4, a5, a6, a7, a8, a9);
}

/** @brief IViewObject2::Draw (IViewObject's, inherited). */
u32 __stdcall IViewObject2_Draw_32(void *th, u32 a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5, u32 a6, u32 a7,
                                   u32 a8, u32 a9)
{
    return draw(IViewObject2_Draw_32g, th, a0, a1, a2, a3, a4, a5, a6, a7, a8, a9);
}
