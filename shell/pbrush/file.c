/**
 * @file file.c
 * @brief w16 Paintbrush: pictures read and written. Windows 3.x DIB files
 *        (.BMP: read at 1, 4, 8 and 24 bits a pixel, uncompressed or RLE;
 *        written at 1, 4, 8 or 24), ZSoft PCX (read: 1 bit, 4 planes of 1
 *        bit, 8 bits with the palette at the end, 3 planes of 8 bits;
 *        written: 1 bit, or 4 planes of 1 bit) and Microsoft Paint's MSP
 *        (read only: Windows 1's "DanM", Windows 2's "LinS" run-length).
 *
 * The format is the file's own (its first bytes), not its extension.
 * PCX and MSP are decoded a scanline at a time into a one-row DIB put in
 * with SetDIBits (that row of the whole DIB: start h-1-y, biHeight h), and
 * PCX is written a scanline at a time from GetDIBits, so no buffer is ever
 * a whole picture's. The type a picture was read as is kept (g_ftype):
 * Save writes it so again; Save As offers the five types in the order of
 * 3.1's Save File as Type list (UNVERIFIED its strings). A Windows 2
 * bitmap (no BITMAPINFOHEADER) is refused (UNVERIFIED 3.1's message).
 * Paste From refuses MSP, as 3.1's does.
 */
#include "pbrush.h"

int g_ftype = FT_BMP4;

/* ---- buffered reading and writing ---- */

static HFILE io_f;
static BYTE io_buf[2048];
static int io_n, io_at;
static BOOL io_eof;

/**
 * @brief The next byte of the file being read (0 past its end).
 * @return the byte
 */
static BYTE io_get(void)
{
    if (io_at >= io_n) {
        int n = _lread(io_f, io_buf, sizeof io_buf);
        io_at = 0;
        if (n <= 0 || n > (int)sizeof io_buf) {
            io_n = 0;
            io_eof = TRUE;
            return 0;
        }
        io_n = n;
    }
    return io_buf[io_at++];
}

/**
 * @brief Starts reading at an offset.
 * @param at the offset
 */
static void io_seek(LONG at)
{
    _llseek(io_f, at, 0);
    io_n = io_at = 0;
    io_eof = FALSE;
}

/**
 * @brief Adds a byte to the file being written.
 * @param b the byte
 * @return FALSE when the disk is full
 */
static BOOL io_put(BYTE b)
{
    if (io_n == (int)sizeof io_buf) {
        if (_lwrite(io_f, (LPCSTR)io_buf, io_n) != (UINT)io_n)
            return FALSE;
        io_n = 0;
    }
    io_buf[io_n++] = b;
    return TRUE;
}

/**
 * @brief Writes what io_put has kept.
 * @return FALSE when the disk is full
 */
static BOOL io_flush(void)
{
    BOOL ok = !io_n || _lwrite(io_f, (LPCSTR)io_buf, io_n) == (UINT)io_n;
    io_n = 0;
    return ok;
}

/**
 * @brief A little-endian word.
 */
static WORD rd16(const BYTE *p)
{
    return p[0] | (p[1] << 8);
}

/* ---- the target: the picture, or a new bitmap ---- */

/** A DIB's header and colours. */
typedef struct {
    BITMAPINFOHEADER h;
    RGBQUAD c[256];
} DIBHDR;

/**
 * @brief The bitmap a picture of w by h is read into: the picture itself
 *        (made that size), or a new one compatible with the screen.
 * @param w       the width
 * @param h       the height
 * @param picture TRUE for the picture
 * @param mono    the picture is black and white
 * @return the bitmap, or NULL
 */
static HBITMAP target(int w, int h, BOOL picture, BOOL mono)
{
    HBITMAP bm;
    HDC screen;
    if (picture) {
        g_mono = mono;
        return pb_new_image(w, h) ? g_img : 0;
    }
    screen = GetDC(0);
    bm = CreateCompatibleBitmap(screen, w, h);
    ReleaseDC(0, screen);
    return bm;
}

/**
 * @brief Puts one decoded row into the target.
 * @param bm  the bitmap
 * @param y   the row (from the top)
 * @param h   the bitmap's height
 * @param row the row's bits
 * @param d   the DIB header (biHeight set here)
 */
static void put_row(HBITMAP bm, int y, int h, LPBYTE row, DIBHDR *d)
{
    HDC screen = GetDC(0);
    d->h.biHeight = h;
    SetDIBits(screen, bm, h - 1 - y, 1, row, (LPBITMAPINFO)d, DIB_RGB_COLORS);
    ReleaseDC(0, screen);
}

/**
 * @brief A DIB header of w pixels at bpp bits (black and white colours for 1).
 */
static void dib_header(DIBHDR *d, int w, int h, int bpp)
{
    pb_zero(d, sizeof *d);
    d->h.biSize = sizeof d->h;
    d->h.biWidth = w;
    d->h.biHeight = h;
    d->h.biPlanes = 1;
    d->h.biBitCount = bpp;
    if (bpp == 1)
        d->c[1].rgbRed = d->c[1].rgbGreen = d->c[1].rgbBlue = 255;
}

/** Two locked blocks for a decode or an encode: a raw line and a DIB row. */
typedef struct {
    HGLOBAL g[2];
    LPBYTE p[2];
} BUFS;

/**
 * @brief Allocates and locks the two blocks.
 * @return FALSE when there is no room (bufs_free still to be called)
 */
static BOOL bufs_get(BUFS *b, DWORD a, DWORD c)
{
    int i;
    DWORD n[2];
    n[0] = a;
    n[1] = c;
    for (i = 0; i < 2; i++) {
        b->g[i] = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, n[i] + 4);
        b->p[i] = b->g[i] ? (LPBYTE)GlobalLock(b->g[i]) : 0;
    }
    return b->p[0] && b->p[1];
}

/**
 * @brief Unlocks and frees the two blocks.
 */
static void bufs_free(BUFS *b)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (b->p[i])
            GlobalUnlock(b->g[i]);
        if (b->g[i])
            GlobalFree(b->g[i]);
    }
}

/* ---- PCX ---- */

/**
 * @brief Reads a PCX file row by row (its 128-byte header in hdr).
 * @return the bitmap, or NULL
 */
static HBITMAP read_pcx(const BYTE *hdr, LONG size, int *w, int *h, BOOL picture)
{
    int bpp = hdr[3], planes = hdr[65], bpl = rd16(hdr + 66), x, y, p, i, outbpp, rowb, run = 0;
    BYTE val = 0;
    DIBHDR d;
    BUFS b;
    HBITMAP bm = 0;
    *w = rd16(hdr + 8) - rd16(hdr + 4) + 1;
    *h = rd16(hdr + 10) - rd16(hdr + 6) + 1;
    if (*w < 1 || *h < 1 || *w > 4000 || *h > 4000 || hdr[2] != 1 || bpl < (*w * bpp + 7) / 8)
        return 0;
    if (bpp == 1 && planes == 1)
        outbpp = 1;
    else if (bpp == 1 && planes == 4)
        outbpp = 4;
    else if (bpp == 8 && planes == 1)
        outbpp = 8;
    else if (bpp == 8 && planes == 3)
        outbpp = 24;
    else
        return 0;
    dib_header(&d, *w, *h, outbpp);
    if (outbpp == 4)
        for (i = 0; i < 16; i++) {
            d.c[i].rgbRed = hdr[16 + i * 3];
            d.c[i].rgbGreen = hdr[17 + i * 3];
            d.c[i].rgbBlue = hdr[18 + i * 3];
        }
    else if (outbpp == 8) {
        /* the palette: 0Ch then 768 bytes, at the file's end */
        io_seek(size - 769);
        if (io_get() != 0x0C)
            return 0;
        for (i = 0; i < 256; i++) {
            d.c[i].rgbRed = io_get();
            d.c[i].rgbGreen = io_get();
            d.c[i].rgbBlue = io_get();
        }
    }
    rowb = (int)(((long)*w * outbpp + 31) / 32 * 4);
    if (bufs_get(&b, (DWORD)bpl * planes, rowb))
        bm = target(*w, *h, picture, outbpp == 1);
    if (bm) {
        LPBYTE line = b.p[0], row = b.p[1];
        io_seek(128);
        for (y = 0; y < *h; y++) {
            /* the scanline's planes (a run may go on past a plane's end) */
            for (i = 0; i < bpl * planes; i++) {
                if (!run) {
                    BYTE c = io_get();
                    if ((c & 0xC0) == 0xC0) {
                        run = c & 0x3F;
                        val = io_get();
                    } else {
                        run = 1;
                        val = c;
                    }
                    if (!run) {
                        run = 1;
                        val = 0;
                    }
                }
                line[i] = val;
                run--;
            }
            pb_zero(row, rowb);
            if (outbpp == 1 || outbpp == 8)
                for (i = 0; i < bpl && i < rowb; i++)
                    row[i] = line[i];
            else if (outbpp == 4)
                for (x = 0; x < *w; x++) {
                    int v = 0, m = 0x80 >> (x & 7);
                    for (p = 0; p < 4; p++)
                        if (line[p * bpl + (x >> 3)] & m)
                            v |= 1 << p;
                    row[x >> 1] |= (BYTE)((x & 1) ? v : v << 4);
                }
            else
                for (x = 0; x < *w; x++) {
                    row[x * 3] = line[2 * bpl + x];     /* (a DIB's: blue, green, red) */
                    row[x * 3 + 1] = line[bpl + x];
                    row[x * 3 + 2] = line[x];
                }
            put_row(bm, y, *h, row, &d);
        }
        if (picture)
            g_ftype = outbpp == 8 ? FT_BMP8 : outbpp == 24 ? FT_BMP24 : FT_PCX;
    }
    bufs_free(&b);
    return bm;
}

/**
 * @brief Run-length encodes one plane's line as PCX does: a byte of C0h
 *        or more, or a run, as (C0h | count) then the byte.
 * @return FALSE when the disk is full
 */
static BOOL pcx_line(LPBYTE s, int n)
{
    int i = 0;
    while (i < n) {
        BYTE v = s[i];
        int k = 1;
        while (i + k < n && s[i + k] == v && k < 63)
            k++;
        if (k > 1 || v >= 0xC0) {
            if (!io_put((BYTE)(0xC0 | k)) || !io_put(v))
                return FALSE;
        } else if (!io_put(v))
            return FALSE;
        i += k;
    }
    return TRUE;
}

/**
 * @brief Writes a bitmap as a PCX file (version 5): 1 bit for a black and
 *        white picture, else 4 planes of 1 bit with the 16 colours in the
 *        header.
 * @return FALSE when it could not be written
 */
static BOOL write_pcx(HDC dc, HBITMAP bm, int w, int h)
{
    BYTE hdr[128];
    DIBHDR d;
    BUFS b;
    int planes = g_mono ? 1 : 4, bpl = ((w + 7) / 8 + 1) & ~1, rowb, x, y, p, i, dpi;
    BOOL ok = TRUE;
    HDC screen = GetDC(0);
    dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(0, screen);
    dib_header(&d, w, h, g_mono ? 1 : 4);
    rowb = (int)(((long)w * d.h.biBitCount + 31) / 32 * 4);
    if (!bufs_get(&b, (DWORD)bpl * planes, rowb)) {
        bufs_free(&b);
        return FALSE;
    }
    /* the colours: a row of the DIB first fills d.c */
    GetDIBits(dc, bm, 0, 1, b.p[1], (LPBITMAPINFO)&d, DIB_RGB_COLORS);
    pb_zero(hdr, sizeof hdr);
    hdr[0] = 0x0A;
    hdr[1] = 5;
    hdr[2] = 1;
    hdr[3] = 1;
    hdr[8] = (BYTE)(w - 1);
    hdr[9] = (BYTE)((w - 1) >> 8);
    hdr[10] = (BYTE)(h - 1);
    hdr[11] = (BYTE)((h - 1) >> 8);
    hdr[12] = hdr[14] = (BYTE)dpi;
    hdr[13] = hdr[15] = (BYTE)(dpi >> 8);
    for (i = 0; i < 16; i++) {
        hdr[16 + i * 3] = d.c[i].rgbRed;
        hdr[17 + i * 3] = d.c[i].rgbGreen;
        hdr[18 + i * 3] = d.c[i].rgbBlue;
    }
    hdr[65] = (BYTE)planes;
    hdr[66] = (BYTE)bpl;
    hdr[67] = (BYTE)(bpl >> 8);
    hdr[68] = 1;                            /* (the palette info: colour or black and white) */
    for (i = 0; i < 128 && ok; i++)
        ok = io_put(hdr[i]);
    for (y = 0; y < h && ok; y++) {
        LPBYTE line = b.p[0], row = b.p[1];
        d.h.biHeight = h;
        GetDIBits(dc, bm, h - 1 - y, 1, row, (LPBITMAPINFO)&d, DIB_RGB_COLORS);
        pb_zero(line, bpl * planes);
        if (planes == 1)
            for (i = 0; i < (w + 7) / 8; i++)
                line[i] = row[i];
        else
            for (x = 0; x < w; x++) {
                int v = (x & 1) ? row[x >> 1] & 15 : row[x >> 1] >> 4, m = 0x80 >> (x & 7);
                for (p = 0; p < 4; p++)
                    if (v & (1 << p))
                        line[p * bpl + (x >> 3)] |= (BYTE)m;
            }
        for (p = 0; p < planes && ok; p++)
            ok = pcx_line(line + p * bpl, bpl);
    }
    bufs_free(&b);
    return ok && io_flush();
}

/* ---- MSP ---- */

/**
 * @brief Reads an MSP file (its 32-byte header in hdr): Windows 1's rows
 *        as they are, Windows 2's run-length rows after a map of their
 *        lengths. Black and white; a set bit is white.
 * @return the bitmap, or NULL
 */
static HBITMAP read_msp(const BYTE *hdr, int *w, int *h, BOOL picture)
{
    BOOL rle = hdr[0] == 'L';
    int y, i, n, rowb, bpr;
    DIBHDR d;
    BUFS b;
    HBITMAP bm = 0;
    *w = rd16(hdr + 4);
    *h = rd16(hdr + 6);
    if (*w < 1 || *h < 1 || *w > 4000 || *h > 4000)
        return 0;
    bpr = (*w + 7) / 8;
    rowb = (*w + 31) / 32 * 4;
    dib_header(&d, *w, *h, 1);
    if (bufs_get(&b, 4, rowb))
        bm = target(*w, *h, picture, TRUE);
    if (bm) {
        LPBYTE row = b.p[1];
        io_seek(rle ? 32 + 2L * *h : 32);     /* (Windows 2: past the map) */
        for (y = 0; y < *h; y++) {
            pb_zero(row, rowb);
            if (!rle)
                for (i = 0; i < bpr; i++)
                    row[i] = io_get();
            else
                for (i = 0; i < bpr;) {
                    BYTE c = io_get();
                    if (io_eof)
                        break;
                    if (c == 0) {
                        BYTE v;
                        n = io_get();
                        v = io_get();
                        while (n-- > 0 && i < bpr)
                            row[i++] = v;
                    } else
                        for (n = c; n > 0 && i < bpr; n--)
                            row[i++] = io_get();
                }
            put_row(bm, y, *h, row, &d);
        }
        if (picture)
            g_ftype = FT_MSP;
    }
    bufs_free(&b);
    return bm;
}

/* ---- reading ---- */

/**
 * @brief Reads a picture file: into the picture (made its size), or into
 *        a new bitmap.
 * @param path    the file
 * @param w       receives its width
 * @param h       receives its height
 * @param picture TRUE for the picture
 * @return the bitmap (the picture's for picture), or NULL
 */
static HBITMAP file_read(LPCSTR path, int *w, int *h, BOOL picture)
{
    OFSTRUCT of;
    BYTE hdr[128];
    BITMAPFILEHEADER fh;
    HGLOBAL g;
    LPBITMAPINFOHEADER bi;
    LONG size;
    HBITMAP ok = 0;
    io_f = OpenFile(path, &of, OF_READ | OF_SHARE_DENY_WRITE);
    if (io_f == HFILE_ERROR)
        return 0;
    size = _llseek(io_f, 0, 2);
    io_seek(0);
    pb_zero(hdr, sizeof hdr);
    if (_lread(io_f, hdr, sizeof hdr) < 32) {
        _lclose(io_f);
        return 0;
    }
    if (hdr[0] == 0x0A && size > 128) {
        ok = read_pcx(hdr, size, w, h, picture);
        _lclose(io_f);
        return ok;
    }
    if ((hdr[0] == 'D' && hdr[1] == 'a' && hdr[2] == 'n' && hdr[3] == 'M') ||
        (hdr[0] == 'L' && hdr[1] == 'i' && hdr[2] == 'n' && hdr[3] == 'S')) {
        ok = picture ? read_msp(hdr, w, h, picture) : 0;      /* (not by Paste From) */
        _lclose(io_f);
        return ok;
    }
    /* a DIB file: read whole, as GDI takes it */
    io_seek(0);
    if (size < (LONG)(sizeof fh + sizeof(BITMAPINFOHEADER)) ||
        _lread(io_f, &fh, sizeof fh) != sizeof fh || fh.bfType != 0x4D42) {
        _lclose(io_f);
        return 0;
    }
    g = GlobalAlloc(GMEM_MOVEABLE, size - sizeof fh);
    bi = g ? (LPBITMAPINFOHEADER)GlobalLock(g) : 0;
    if (bi && _hread(io_f, bi, size - sizeof fh) == size - (LONG)sizeof fh &&
        bi->biSize == sizeof(BITMAPINFOHEADER) && bi->biWidth > 0 && bi->biHeight > 0 &&
        bi->biWidth <= 4000 && bi->biHeight <= 4000) {
        int colors = bi->biClrUsed ? (int)bi->biClrUsed : bi->biBitCount <= 8 ? 1 << bi->biBitCount : 0;
        LPSTR bits = (LPSTR)bi + (WORD)bi->biSize + colors * sizeof(RGBQUAD);
        if (fh.bfOffBits >= sizeof fh)
            bits = (LPSTR)bi + (WORD)(fh.bfOffBits - sizeof fh);
        *w = (int)bi->biWidth;
        *h = (int)bi->biHeight;
        ok = target(*w, *h, picture, bi->biBitCount == 1);
        if (ok) {
            HDC screen = GetDC(0);
            SetDIBits(screen, ok, 0, (UINT)bi->biHeight, bits, (LPBITMAPINFO)bi, DIB_RGB_COLORS);
            ReleaseDC(0, screen);
            if (picture)
                g_ftype = bi->biBitCount == 1 ? FT_BMP1 : bi->biBitCount == 8 ? FT_BMP8
                        : bi->biBitCount == 24 ? FT_BMP24 : FT_BMP4;
        }
    }
    if (bi)
        GlobalUnlock(g);
    if (g)
        GlobalFree(g);
    _lclose(io_f);
    if (ok && picture)
        InvalidateRect(g_paint, NULL, FALSE);
    return ok;
}

/**
 * @brief Reads a BMP or PCX file into a new bitmap compatible with the
 *        screen (Edit > Paste From; MSP refused).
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
 * @brief Reads a picture (BMP, PCX or MSP), its type kept in g_ftype.
 * @param path the file
 * @return FALSE when it could not be read
 */
BOOL file_load(LPCSTR path)
{
    int w, h;
    return file_read(path, &w, &h, TRUE) != 0;
}

/* ---- writing ---- */

/**
 * @brief Writes the picture as g_ftype says.
 * @param path the file
 * @return FALSE when it could not be written
 */
BOOL file_save(LPCSTR path)
{
    return file_save_bitmap(path, g_imgdc, g_img, g_imgw, g_imgh, g_ftype);
}

/**
 * @brief Writes a bitmap as a PCX file, or a DIB file at 1, 4, 8 or 24
 *        bits a pixel.
 * @param path the file
 * @param dc   a DC compatible with it
 * @param bm   the bitmap
 * @param w    its width
 * @param h    its height
 * @param type FT_PCX, FT_BMP1, FT_BMP4, FT_BMP8 or FT_BMP24
 * @return FALSE when it could not be written
 */
BOOL file_save_bitmap(LPCSTR path, HDC dc, HBITMAP bm, int w, int h, int type)
{
    OFSTRUCT of;
    BITMAPFILEHEADER fh;
    DIBHDR bi;
    int bpp = type == FT_BMP1 ? 1 : type == FT_BMP8 ? 8 : type == FT_BMP24 ? 24 : 4;
    int colors = bpp <= 8 ? 1 << bpp : 0;
    DWORD row, bytes;
    HGLOBAL g;
    LPSTR bits;
    BOOL ok;
    if (type == FT_PCX) {
        io_f = OpenFile(path, &of, OF_CREATE | OF_WRITE);
        if (io_f == HFILE_ERROR)
            return FALSE;
        io_n = 0;
        ok = write_pcx(dc, bm, w, h);
        _lclose(io_f);
        return ok;
    }
    row = ((DWORD)w * bpp + 31) / 32 * 4;
    bytes = row * h;
    g = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bits = g ? GlobalLock(g) : 0;
    if (!bits) {
        if (g)
            GlobalFree(g);
        return FALSE;
    }
    dib_header(&bi, w, h, bpp);
    bi.h.biCompression = BI_RGB;
    bi.h.biSizeImage = bytes;
    GetDIBits(dc, bm, 0, h, bits, (LPBITMAPINFO)&bi, DIB_RGB_COLORS);
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof fh + sizeof bi.h + colors * sizeof(RGBQUAD);
    fh.bfSize = fh.bfOffBits + bytes;
    fh.bfReserved1 = fh.bfReserved2 = 0;
    io_f = OpenFile(path, &of, OF_CREATE | OF_WRITE);
    ok = io_f != HFILE_ERROR;
    if (ok) {
        ok = _lwrite(io_f, (LPCSTR)&fh, sizeof fh) == sizeof fh &&
             _lwrite(io_f, (LPCSTR)&bi, sizeof bi.h + colors * sizeof(RGBQUAD)) ==
                 sizeof bi.h + colors * sizeof(RGBQUAD) &&
             _hwrite(io_f, bits, bytes) == (LONG)bytes;
        _lclose(io_f);
    }
    GlobalUnlock(g);
    GlobalFree(g);
    return ok;
}
