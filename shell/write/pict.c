/*
 * pict.c - w16 Write: pictures and OLE objects in the text.
 *
 * A picture is a paragraph of its own whose PAP has bit 10h of byte 16
 * set; its "text" is a 40-byte header and the picture data, with no
 * CR LF. The headers are documented in the Windows 3.1 SDK (Programmer's
 * Reference vol. 4, ch. 8 "Write File Format", 8.2.2) and were confirmed
 * for objects by WR6/WR7:
 *   picture: 0-7 METAFILEPICT (mm E3h: bitmap bits follow, a Write-only
 *            value; else metafile bits), 8 dxaOffset, 10 dxaSize,
 *            12 dyaSize, 14 cbOldSize, 16 BITMAP (14 bytes, bitmaps),
 *            30 cbHeader, 32 cbSize (dword), 36 mx, 38 my (per mille)
 *   object:  0 mm E4h, 6 object type (1 static), 8 dxaOffset, 10 dxaSize,
 *            12 dyaSize, 16 dwDataSize, 24 dwObjNum (the object's name),
 *            30 cbHeader, 36 mx, 38 my
 * An object's data is OLECLI's stream (OleSaveToStream, ARCHITECTURE.md
 * 16.4): version 0501h, format (1 linked, 2 embedded, 3 static), then for
 * a static object the class name ("DIB", "METAFILEPICT", "BITMAP": dword
 * length with NUL, the name), width and height in HIMETRIC, the data size
 * and the data; embedded and linked objects have class, topic and item
 * names, native data (embedded), then a presentation object of the same
 * shape (the linked case UNVERIFIED here).
 *
 * w16 draws what it can read itself: DIBs and metafiles (static or as
 * an object's presentation) and old bitmaps. Activating objects goes
 * through OLECLI (plan).
 */
#include "write.h"

static DWORD rd(DWORD cp, WORD n)
{
    DWORD v = 0;
    doc_get(&g_doc, cp, (char FAR *)&v, n);
    return v;
}

BOOL pict_read(DWORD cp, DWORD cpLim, PICT *p)
{
    m_set(p, 0, sizeof *p);
    if (cpLim < cp + 40)
        return FALSE;
    p->mm = (WORD)rd(cp, 2);
    p->xExt = (int)rd(cp + 2, 2);
    p->yExt = (int)rd(cp + 4, 2);
    p->dxaOffset = (int)rd(cp + 8, 2);
    p->dxaSize = (int)rd(cp + 10, 2);
    p->dyaSize = (int)rd(cp + 12, 2);
    p->mx = (WORD)rd(cp + 36, 2);
    p->my = (WORD)rd(cp + 38, 2);
    if (!p->mx)
        p->mx = 1000;
    if (!p->my)
        p->my = 1000;
    p->cpData = cp + (WORD)rd(cp + 30, 2);
    /* a header that claims more than the paragraph: no data */
    p->cbData = p->cpData <= cpLim ? cpLim - p->cpData : 0;
    if (p->mm == 0xE3) {
        p->kind = PK_BITMAP;
        doc_get(&g_doc, cp + 16, (char FAR *)&p->bm, 14);
    } else if (p->mm == 0xE4) {
        DWORD c = p->cpData, fmt, n;
        int pass;
        char cls[16];
        if (rd(c, 4) != 0x0501)
            return TRUE;                /* unknown: shown as a frame */
        fmt = rd(c + 4, 4);
        c += 8;
        for (pass = 0; pass < 4; pass++) {
            n = rd(c, 4);               /* class name */
            m_set(cls, 0, sizeof cls);
            doc_get(&g_doc, c + 4, cls, n < sizeof cls ? n : sizeof cls - 1);
            c += 4 + n;
            if (fmt == 3 || pass > 0) {
                /* a presentation: width, height, size, data */
                if (!s_icmp(cls, "METAFILEPICT"))
                    p->kind = PK_MF;
                else if (!s_icmp(cls, "DIB"))
                    p->kind = PK_DIB;
                else if (!s_icmp(cls, "BITMAP"))
                    p->kind = PK_OBITMAP;
                p->cpData = c + 12;
                p->cbData = rd(c + 8, 4);
                /* never past the paragraph */
                if (p->cpData > cpLim)
                    p->cbData = 0;
                else if (p->cbData > cpLim - p->cpData)
                    p->cbData = cpLim - p->cpData;
                if (p->kind == PK_MF && p->cbData < 8)
                    p->cbData = 0;
                if (p->kind == PK_MF && p->cbData) {
                    p->mfMM = (int)rd(p->cpData, 2);
                    p->xExt = (int)rd(p->cpData + 2, 2);
                    p->yExt = (int)rd(p->cpData + 4, 2);
                    p->cpData += 8;
                    p->cbData -= 8;
                }
                return TRUE;
            }
            /* embedded or linked: topic and item names, then for an
               embedded object the native data; then the presentation */
            n = rd(c, 4);
            c += 4 + n;
            n = rd(c, 4);
            c += 4 + n;
            if (fmt == 2) {
                n = rd(c, 4);
                c += 4 + n;
            } else {
                n = rd(c, 4);           /* linked: network name (UNVERIFIED) */
                c += 4 + n;
                c += 8;                 /* DWORD 0, the update option (OLECLI's stream) */
            }
            if (rd(c, 4) != 0x0501)
                return TRUE;
            fmt = rd(c + 4, 4);
            c += 8;
            if (fmt == 0)
                return TRUE;            /* no presentation */
        }
    } else {
        p->kind = PK_MF;
        p->mfMM = p->mm;
    }
    return TRUE;
}

/* the picture's data as a global block */
static HGLOBAL data_block(const PICT *p)
{
    HMEM m;
    DWORD o;
    m.h = NULL;
    m.p = NULL;
    m.size = 0;
    if (!p->cbData || !hm_resize(&m, p->cbData))
        return NULL;
    /* straight into the block, a 64K piece at a time */
    for (o = 0; o < p->cbData;) {
        WORD k = hm_span(o, p->cbData - o);
        doc_get(&g_doc, p->cpData + o, (char FAR *)hm_ptr(&m, o), k);
        o += k;
    }
    GlobalUnlock(m.h);
    return m.h;
}

/* a packed DIB that holds what its header says (header, colour table,
   bits) within its n bytes; *ncol its colours. A damaged one is drawn as
   a frame, never read past its end. */
static BOOL dib_fits(const BITMAPINFOHEADER FAR *bi, DWORD n, DWORD *ncol)
{
    DWORD bits, row;
    WORD bpp;
    if (n < sizeof(BITMAPINFOHEADER) || bi->biSize < sizeof(BITMAPINFOHEADER) || bi->biSize > n)
        return FALSE;
    bpp = bi->biBitCount;
    if ((bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24) || bi->biPlanes != 1 ||
        bi->biWidth <= 0 || bi->biWidth > 32767 || bi->biHeight <= 0 || bi->biHeight > 32767)
        return FALSE;
    *ncol = bi->biClrUsed ? bi->biClrUsed : bpp <= 8 ? 1UL << bpp : 0;
    if (*ncol > 256)
        return FALSE;
    row = ((DWORD)bi->biWidth * bpp + 31) / 32 * 4;
    /* compressed bits: as many as the header says */
    bits = bi->biCompression == BI_RGB ? row * (DWORD)bi->biHeight : bi->biSizeImage;
    return bits <= n && bi->biSize + *ncol * 4 <= n - bits;
}

void pict_draw(HDC dc, const PICT *p, int x, int y, int w, int h)
{
    HGLOBAL g = data_block(p);
    BOOL done = FALSE;
    if (g) {
        if (p->kind == PK_MF) {
            HMETAFILE mf = SetMetaFileBits(g);
            if (mf) {
                int save = SaveDC(dc);
                /* clipped to its frame, in device units while they are
                   the DC's: in the metafile's own mode logical
                   coordinates may grow upwards (MM_HIMETRIC) */
                IntersectClipRect(dc, x, y, x + w, y + h);
                SetMapMode(dc, p->mfMM ? p->mfMM : MM_ANISOTROPIC);
                SetViewportOrg(dc, x, y);
                if (p->mfMM == MM_ANISOTROPIC || p->mfMM == MM_ISOTROPIC || !p->mfMM)
                    SetViewportExt(dc, w, h);
                PlayMetaFile(dc, mf);
                RestoreDC(dc, save);
                DeleteMetaFile(mf);     /* frees g too */
                g = NULL;
                done = TRUE;
            }
        } else if (p->kind == PK_DIB) {
            BITMAPINFOHEADER FAR *bi = (BITMAPINFOHEADER FAR *)GlobalLock(g);
            DWORD ncol;
            if (bi && dib_fits(bi, p->cbData, &ncol)) {
                StretchDIBits(dc, x, y, w, h, 0, 0, (int)bi->biWidth, (int)bi->biHeight,
                              (BYTE FAR *)bi + (WORD)bi->biSize + (WORD)ncol * sizeof(RGBQUAD),
                              (BITMAPINFO FAR *)bi, DIB_RGB_COLORS, SRCCOPY);
                done = TRUE;
            }
            if (bi)
                GlobalUnlock(g);
        } else if (p->kind == PK_BITMAP) {
            BYTE FAR *bits = (BYTE FAR *)GlobalLock(g);
            /* the bits CreateBitmap reads (rows of whole words) must be
               there */
            DWORD need = ((DWORD)(WORD)p->bm.bmWidth * p->bm.bmBitsPixel + 15) / 16 * 2 *
                         (WORD)p->bm.bmHeight * p->bm.bmPlanes;
            HBITMAP bm = bits && p->bm.bmWidth > 0 && p->bm.bmHeight > 0 && need <= p->cbData ?
                         CreateBitmap(p->bm.bmWidth, p->bm.bmHeight, p->bm.bmPlanes,
                                      p->bm.bmBitsPixel, bits) : NULL;
            if (bm) {
                HDC mdc = CreateCompatibleDC(dc);
                if (mdc) {
                    HBITMAP old = SelectObject(mdc, bm);
                    SetStretchBltMode(dc, COLORONCOLOR);
                    StretchBlt(dc, x, y, w, h, mdc, 0, 0, p->bm.bmWidth, p->bm.bmHeight, SRCCOPY);
                    SelectObject(mdc, old);
                    DeleteDC(mdc);
                    done = TRUE;
                }
                DeleteObject(bm);
            }
            if (bits)
                GlobalUnlock(g);
        }
        if (g)
            GlobalFree(g);
    }
    if (!done) {                        /* what cannot be drawn: a frame */
        HBRUSH old = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, x, y, x + w, y + h);
        SelectObject(dc, old);
    }
}
