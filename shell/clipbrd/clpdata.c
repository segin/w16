/**
 * @file clpdata.c
 * @brief Clipboard formats as .CLP files hold them: for the Clipboard
 *        Viewer (clp.c) and the ClipBook Server (shell/clipsrv).
 *
 * Global-memory formats are their bytes; a bitmap is its BITMAP (14 bytes,
 * bmBits 0) and its bits; a picture its METAFILEPICT (8 bytes, hMF 0) and
 * the metafile's bits; a palette its LOGPALETTE (version, count, entries).
 * CF_OWNERDISPLAY and the private and GDI-object ranges are not written.
 */
#include <windows.h>
#include "clpdata.h"

/* a 16-bit BITMAP as the file has it */
#pragma pack(1)
typedef struct {
    short bmType, bmWidth, bmHeight, bmWidthBytes;
    BYTE  bmPlanes, bmBitsPixel;
    DWORD bmBits;
} CLPBITMAP;
typedef struct {
    short mm, xExt, yExt;
    WORD  hMF;
} CLPMFP;
#pragma pack()

/**
 * @brief Is the format one the file can hold?
 * @param f the format @return TRUE if it is saved
 */
BOOL clp_savable(UINT f)
{
    if (f == CF_OWNERDISPLAY)
        return FALSE;
    if (f >= CF_PRIVATEFIRST && f <= CF_GDIOBJLAST)
        return FALSE;
    return TRUE;
}

/**
 * @brief A format's data as the file has it, in a new global block.
 * @param f the format @param h its clipboard handle
 * @param len the block's bytes
 * @return the block (0: none)
 */
HGLOBAL clp_pack(UINT f, HANDLE h, DWORD *len)
{
    HGLOBAL g = 0;
    BYTE FAR *p;
    *len = 0;
    if (!h)
        return 0;
    if (f == CF_BITMAP || f == CF_DSPBITMAP) {
        BITMAP bm;
        DWORD n;
        CLPBITMAP cb;
        if (!GetObject((HBITMAP)h, sizeof bm, &bm))
            return 0;
        n = (DWORD)bm.bmWidthBytes * bm.bmHeight * bm.bmPlanes;
        g = GlobalAlloc(GMEM_MOVEABLE, sizeof cb + n);
        if (!g || (p = (BYTE FAR *)GlobalLock(g)) == NULL)
            return g ? (GlobalFree(g), (HGLOBAL)0) : 0;
        cb.bmType = bm.bmType;
        cb.bmWidth = bm.bmWidth;
        cb.bmHeight = bm.bmHeight;
        cb.bmWidthBytes = bm.bmWidthBytes;
        cb.bmPlanes = bm.bmPlanes;
        cb.bmBitsPixel = bm.bmBitsPixel;
        cb.bmBits = 0;
        hmemcpy(p, &cb, sizeof cb);
        GetBitmapBits((HBITMAP)h, n, (LPSTR)(p + sizeof cb));
        *len = sizeof cb + n;
    } else if (f == CF_METAFILEPICT || f == CF_DSPMETAFILEPICT) {
        METAFILEPICT FAR *mp = (METAFILEPICT FAR *)GlobalLock(h);
        HGLOBAL bits;
        DWORD n;
        CLPMFP cm;
        if (!mp)
            return 0;
        cm.mm = mp->mm;
        cm.xExt = mp->xExt;
        cm.yExt = mp->yExt;
        cm.hMF = 0;
        /* (GetMetaFileBits takes the metafile: a copy of it given) */
        bits = GetMetaFileBits(CopyMetaFile(mp->hMF, NULL));
        GlobalUnlock(h);
        n = bits ? GlobalSize(bits) : 0;
        g = GlobalAlloc(GMEM_MOVEABLE, sizeof cm + n);
        if (g && (p = (BYTE FAR *)GlobalLock(g)) != NULL) {
            hmemcpy(p, &cm, sizeof cm);
            if (n)
                hmemcpy(p + sizeof cm, GlobalLock(bits), n);
            *len = sizeof cm + n;
        }
        if (bits) {
            GlobalUnlock(bits);
            GlobalFree(bits);
        }
    } else if (f == CF_PALETTE) {
        WORD n = 0;
        LOGPALETTE FAR *lp;
        GetObject((HPALETTE)h, sizeof n, &n);
        g = GlobalAlloc(GMEM_MOVEABLE, 4 + (DWORD)n * 4);
        if (!g || (lp = (LOGPALETTE FAR *)GlobalLock(g)) == NULL)
            return g ? (GlobalFree(g), (HGLOBAL)0) : 0;
        lp->palVersion = 0x300;
        lp->palNumEntries = n;
        GetPaletteEntries((HPALETTE)h, 0, n, lp->palPalEntry);
        *len = 4 + (DWORD)n * 4;
    } else {
        DWORD n = GlobalSize(h);
        BYTE FAR *s = (BYTE FAR *)GlobalLock(h);
        if (!s)
            return 0;
        g = GlobalAlloc(GMEM_MOVEABLE, n ? n : 1);
        if (g && (p = (BYTE FAR *)GlobalLock(g)) != NULL) {
            hmemcpy(p, s, n);
            *len = n;
        }
        GlobalUnlock(h);
    }
    if (g)
        GlobalUnlock(g);
    return g;
}

/**
 * @brief A format's data from the file made a clipboard handle again.
 * @param f the format @param g its bytes (freed here unless kept)
 * @param len their length
 * @return the handle for SetClipboardData (0: none)
 */
HANDLE clp_unpack(UINT f, HGLOBAL g, DWORD len)
{
    BYTE FAR *p = (BYTE FAR *)GlobalLock(g);
    HANDLE r = 0;
    if (!p)
        return 0;
    if (f == CF_BITMAP || f == CF_DSPBITMAP) {
        CLPBITMAP cb;
        if (len >= sizeof cb) {
            hmemcpy(&cb, p, sizeof cb);
            r = CreateBitmap(cb.bmWidth, cb.bmHeight, cb.bmPlanes, cb.bmBitsPixel, NULL);
            if (r)
                SetBitmapBits((HBITMAP)r, len - sizeof cb, (LPCSTR)(p + sizeof cb));
        }
    } else if (f == CF_METAFILEPICT || f == CF_DSPMETAFILEPICT) {
        CLPMFP cm;
        if (len > sizeof cm) {
            HGLOBAL bits = GlobalAlloc(GMEM_MOVEABLE, len - sizeof cm);
            HGLOBAL mg = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof(METAFILEPICT));
            hmemcpy(&cm, p, sizeof cm);
            if (bits && mg) {
                METAFILEPICT FAR *mp;
                hmemcpy(GlobalLock(bits), p + sizeof cm, len - sizeof cm);
                GlobalUnlock(bits);
                mp = (METAFILEPICT FAR *)GlobalLock(mg);
                mp->mm = cm.mm;
                mp->xExt = cm.xExt;
                mp->yExt = cm.yExt;
                mp->hMF = SetMetaFileBits(bits);
                GlobalUnlock(mg);
                r = mg;
            } else {
                if (bits) GlobalFree(bits);
                if (mg) GlobalFree(mg);
            }
        }
    } else if (f == CF_PALETTE) {
        if (len >= 4)
            r = CreatePalette((LOGPALETTE FAR *)p);
    } else {
        GlobalUnlock(g);
        return g;                       /* the bytes are the format */
    }
    GlobalUnlock(g);
    GlobalFree(g);
    return r;
}

