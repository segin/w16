/**
 * @file file.c
 * @brief w16 Paintbrush: pictures read and written as Windows 3.x DIB
 *        files (.BMP): 1, 4, 8 and 24 bits a pixel, uncompressed or RLE.
 *
 * Reading: BITMAPFILEHEADER ("BM"), then a BITMAPINFOHEADER (a Windows
 * 2.x bitmap, without "BM" or with a BITMAPCOREHEADER, is refused for
 * now: UNVERIFIED 3.1's message), the colours and the bits, which GDI
 * turns into the picture (SetDIBits; RLE too). Writing: the picture as a
 * 4-bit DIB (a black-and-white picture: 1-bit), uncompressed.
 * Not done yet: PCX (read and write) and MSP (read).
 */
#include "pbrush.h"

/**
 * @brief Reads a picture.
 * @param path the file
 * @return FALSE when it could not be read
 */
BOOL file_load(LPCSTR path)
{
    OFSTRUCT of;
    BITMAPFILEHEADER fh;
    HFILE f = OpenFile(path, &of, OF_READ | OF_SHARE_DENY_WRITE);
    HGLOBAL g;
    LPBITMAPINFOHEADER bi;
    LONG size;
    BOOL ok = FALSE;
    if (f == HFILE_ERROR)
        return FALSE;
    size = _llseek(f, 0, 2);
    _llseek(f, 0, 0);
    if (size < (LONG)(sizeof fh + sizeof(BITMAPINFOHEADER)) ||
        _lread(f, &fh, sizeof fh) != sizeof fh || fh.bfType != 0x4D42) {
        _lclose(f);
        return FALSE;
    }
    g = GlobalAlloc(GMEM_MOVEABLE, size - sizeof fh);
    bi = g ? (LPBITMAPINFOHEADER)GlobalLock(g) : 0;
    if (bi && _hread(f, bi, size - sizeof fh) == size - (LONG)sizeof fh &&
        bi->biSize == sizeof(BITMAPINFOHEADER) && bi->biWidth > 0 && bi->biHeight > 0 &&
        bi->biWidth <= 4000 && bi->biHeight <= 4000) {
        int colors = bi->biClrUsed ? (int)bi->biClrUsed : bi->biBitCount <= 8 ? 1 << bi->biBitCount : 0;
        LPSTR bits = (LPSTR)bi + (WORD)bi->biSize + colors * sizeof(RGBQUAD);
        if (fh.bfOffBits >= sizeof fh)
            bits = (LPSTR)bi + (WORD)(fh.bfOffBits - sizeof fh);
        g_mono = bi->biBitCount == 1;
        if (pb_new_image((int)bi->biWidth, (int)bi->biHeight)) {
            SetDIBits(g_imgdc, g_img, 0, (UINT)bi->biHeight, bits, (LPBITMAPINFO)bi, DIB_RGB_COLORS);
            InvalidateRect(g_paint, NULL, FALSE);
            ok = TRUE;
        }
    }
    if (bi)
        GlobalUnlock(g);
    if (g)
        GlobalFree(g);
    _lclose(f);
    return ok;
}

/**
 * @brief Writes the picture as a DIB file.
 * @param path the file
 * @return FALSE when it could not be written
 */
BOOL file_save(LPCSTR path)
{
    OFSTRUCT of;
    BITMAPFILEHEADER fh;
    struct {
        BITMAPINFOHEADER h;
        RGBQUAD c[16];
    } bi;
    int bpp = g_mono ? 1 : 4, colors = 1 << bpp;
    DWORD row = ((DWORD)g_imgw * bpp + 31) / 32 * 4, bytes = row * g_imgh;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, bytes);
    LPSTR bits = g ? GlobalLock(g) : 0;
    HFILE f;
    BOOL ok;
    if (!bits) {
        if (g)
            GlobalFree(g);
        return FALSE;
    }
    pb_zero(&bi, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = g_imgw;
    bi.h.biHeight = g_imgh;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = bpp;
    bi.h.biCompression = BI_RGB;
    bi.h.biSizeImage = bytes;
    GetDIBits(g_imgdc, g_img, 0, g_imgh, bits, (LPBITMAPINFO)&bi, DIB_RGB_COLORS);
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof fh + sizeof bi.h + colors * sizeof(RGBQUAD);
    fh.bfSize = fh.bfOffBits + bytes;
    fh.bfReserved1 = fh.bfReserved2 = 0;
    f = OpenFile(path, &of, OF_CREATE | OF_WRITE);
    ok = f != HFILE_ERROR;
    if (ok) {
        ok = _lwrite(f, (LPCSTR)&fh, sizeof fh) == sizeof fh &&
             _lwrite(f, (LPCSTR)&bi, sizeof bi.h + colors * sizeof(RGBQUAD)) == sizeof bi.h + colors * sizeof(RGBQUAD) &&
             _hwrite(f, bits, bytes) == (LONG)bytes;
        _lclose(f);
    }
    GlobalUnlock(g);
    GlobalFree(g);
    return ok;
}
