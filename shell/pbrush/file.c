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

static HBITMAP file_read(LPCSTR path, int *w, int *h, BOOL picture);

/**
 * @brief Reads a DIB file into a new bitmap compatible with the screen
 *        (Edit > Paste From).
 * @param path the file
 * @param w    receives its width
 * @param h    receives its height
 * @return the bitmap, or NULL
 */
HBITMAP file_load_bitmap(LPCSTR path, int *w, int *h)
{
    return file_read(path, w, h, FALSE);
}

/**
 * @brief Reads a picture.
 * @param path the file
 * @return FALSE when it could not be read
 */
BOOL file_load(LPCSTR path)
{
    int w, h;
    return file_read(path, &w, &h, TRUE) != 0;
}

/**
 * @brief Reads a DIB file: into the picture (made its size), or into a new
 *        bitmap.
 * @param path    the file
 * @param w       receives its width
 * @param h       receives its height
 * @param picture TRUE for the picture
 * @return the bitmap (the picture's for picture), or NULL
 */
static HBITMAP file_read(LPCSTR path, int *w, int *h, BOOL picture)
{
    OFSTRUCT of;
    BITMAPFILEHEADER fh;
    HFILE f = OpenFile(path, &of, OF_READ | OF_SHARE_DENY_WRITE);
    HGLOBAL g;
    LPBITMAPINFOHEADER bi;
    LONG size;
    HBITMAP ok = 0;
    if (f == HFILE_ERROR)
        return 0;
    size = _llseek(f, 0, 2);
    _llseek(f, 0, 0);
    if (size < (LONG)(sizeof fh + sizeof(BITMAPINFOHEADER)) ||
        _lread(f, &fh, sizeof fh) != sizeof fh || fh.bfType != 0x4D42) {
        _lclose(f);
        return 0;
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
        *w = (int)bi->biWidth;
        *h = (int)bi->biHeight;
        if (picture) {
            g_mono = bi->biBitCount == 1;
            if (pb_new_image(*w, *h)) {
                SetDIBits(g_imgdc, g_img, 0, (UINT)bi->biHeight, bits, (LPBITMAPINFO)bi, DIB_RGB_COLORS);
                InvalidateRect(g_paint, NULL, FALSE);
                ok = g_img;
            }
        } else {
            HDC screen = GetDC(0);
            ok = CreateCompatibleBitmap(screen, *w, *h);
            if (ok)
                SetDIBits(screen, ok, 0, (UINT)bi->biHeight, bits, (LPBITMAPINFO)bi, DIB_RGB_COLORS);
            ReleaseDC(0, screen);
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
    return file_save_bitmap(path, g_imgdc, g_img, g_imgw, g_imgh);
}

/**
 * @brief Writes a bitmap as a DIB file (4 bits a pixel; 1 for a black and
 *        white picture).
 * @param path the file
 * @param dc   a DC compatible with it
 * @param bm   the bitmap (not selected into dc)
 * @param w    its width
 * @param h    its height
 * @return FALSE when it could not be written
 */
BOOL file_save_bitmap(LPCSTR path, HDC dc, HBITMAP bm, int w, int h)
{
    OFSTRUCT of;
    BITMAPFILEHEADER fh;
    struct {
        BITMAPINFOHEADER h;
        RGBQUAD c[16];
    } bi;
    int bpp = g_mono ? 1 : 4, colors = 1 << bpp;
    DWORD row = ((DWORD)w * bpp + 31) / 32 * 4, bytes = row * h;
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
    bi.h.biWidth = w;
    bi.h.biHeight = h;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = bpp;
    bi.h.biCompression = BI_RGB;
    bi.h.biSizeImage = bytes;
    GetDIBits(dc, bm, 0, h, bits, (LPBITMAPINFO)&bi, DIB_RGB_COLORS);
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
