/**
 * @file clp.c
 * @brief w16 Clipboard Viewer: .CLP files read and written.
 *
 * Windows 3.1's layout: a header (C350h, the number of formats), one
 * 85-byte header a format (its number, its data's length and offset, a
 * registered format's name), then the data. Global-memory formats are
 * their bytes; a bitmap is its BITMAP (14 bytes, bmBits 0) and its bits;
 * a picture its METAFILEPICT (8 bytes, hMF 0) and the metafile's bits; a
 * palette its LOGPALETTE (version, count, entries). CF_OWNERDISPLAY and
 * the private and GDI-object ranges are not written.
 */
#include <windows.h>
#include "clipbrd.h"

#define MAXFMT 32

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
static BOOL savable(UINT f)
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
static HGLOBAL serialise(UINT f, HANDLE h, DWORD *len)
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
 * @brief The clipboard written to a .CLP file.
 * @param h the viewer @param path the file
 * @return TRUE if written
 */
BOOL clp_save(HWND h, LPCSTR path)
{
    CLPHEADER fh;
    CLPFORMAT fm[MAXFMT];
    HGLOBAL data[MAXFMT];
    UINT f, n = 0, i;
    DWORD off;
    HFILE fd;
    BOOL ok = TRUE;
    HCURSOR oc = SetCursor(LoadCursor(NULL, IDC_WAIT));
    if (!OpenClipboard(h)) {
        SetCursor(oc);
        return FALSE;
    }
    for (f = EnumClipboardFormats(0); f && n < MAXFMT; f = EnumClipboardFormats(f)) {
        DWORD len;
        HGLOBAL g;
        if (!savable(f))
            continue;
        g = serialise(f, GetClipboardData(f), &len);
        if (!g)
            continue;
        {
            BYTE *z = (BYTE *)&fm[n];
            for (i = 0; i < sizeof fm[n]; i++)
                z[i] = 0;
        }
        fm[n].format = f;
        fm[n].len = len;
        if (f >= 0xC000u)
            GetClipboardFormatName(f, fm[n].name, CLP_NAMELEN);
        data[n++] = g;
    }
    CloseClipboard();
    fh.id = CLP_ID;
    fh.count = n;
    off = sizeof fh + (DWORD)n * sizeof(CLPFORMAT);
    for (i = 0; i < n; i++) {
        fm[i].off = off;
        off += fm[i].len;
    }
    fd = _lcreat(path, 0);
    if (fd == HFILE_ERROR) {
        ok = FALSE;
    } else {
        if (_lwrite(fd, (LPCSTR)&fh, sizeof fh) != sizeof fh ||
            (n && _lwrite(fd, (LPCSTR)fm, n * sizeof(CLPFORMAT)) != n * sizeof(CLPFORMAT)))
            ok = FALSE;
        for (i = 0; ok && i < n; i++) {
            BYTE FAR *p = (BYTE FAR *)GlobalLock(data[i]);
            if (fm[i].len && _hwrite(fd, (LPCSTR)p, fm[i].len) != (long)fm[i].len)
                ok = FALSE;
            GlobalUnlock(data[i]);
        }
        _lclose(fd);
    }
    for (i = 0; i < n; i++)
        GlobalFree(data[i]);
    SetCursor(oc);
    if (!ok)
        msg_box(h, IDS_CANTSAVE, IDS_TITLE, MB_OK | MB_ICONEXCLAMATION);
    return ok;
}

/**
 * @brief A format's data from the file made a clipboard handle again.
 * @param f the format @param g its bytes (freed here unless kept)
 * @param len their length
 * @return the handle for SetClipboardData (0: none)
 */
static HANDLE deserialise(UINT f, HGLOBAL g, DWORD len)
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

/**
 * @brief A .CLP file's formats put on the clipboard (which is emptied
 *        first: the viewer its owner).
 * @param h the viewer @param path the file
 * @return TRUE if the file was read
 */
BOOL clp_open(HWND h, LPCSTR path)
{
    OFSTRUCT of;
    CLPHEADER fh;
    CLPFORMAT fm;
    HFILE fd = OpenFile(path, &of, OF_READ);
    UINT i;
    HCURSOR oc;
    if (fd == HFILE_ERROR) {
        msg_box(h, IDS_CANTOPEN, IDS_TITLE, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    if (_lread(fd, (LPSTR)&fh, sizeof fh) != sizeof fh || fh.id != CLP_ID) {
        _lclose(fd);
        msg_box(h, IDS_BADFILE, IDS_TITLE, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    if (!OpenClipboard(h)) {
        _lclose(fd);
        return FALSE;
    }
    oc = SetCursor(LoadCursor(NULL, IDC_WAIT));
    EmptyClipboard();
    for (i = 0; i < fh.count; i++) {
        HGLOBAL g;
        UINT f;
        _llseek(fd, sizeof fh + (long)i * sizeof fm, 0);
        if (_lread(fd, (LPSTR)&fm, sizeof fm) != sizeof fm)
            break;
        f = fm.format;
        if (f >= 0xC000u) {
            fm.name[CLP_NAMELEN - 1] = 0;
            f = RegisterClipboardFormat(fm.name);
        }
        if (!f || !savable(f))
            continue;
        g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, fm.len ? fm.len : 1);
        if (!g) {
            msg_box(h, IDS_NOMEMORY, IDS_TITLE, MB_OK | MB_ICONEXCLAMATION);
            break;
        }
        _llseek(fd, fm.off, 0);
        if (_hread(fd, GlobalLock(g), fm.len) != (long)fm.len) {
            GlobalUnlock(g);
            GlobalFree(g);
            continue;
        }
        GlobalUnlock(g);
        {
            HANDLE hd = deserialise(f, g, fm.len);
            if (hd)
                SetClipboardData(f, hd);
        }
    }
    CloseClipboard();
    _lclose(fd);
    SetCursor(oc);
    return TRUE;
}
