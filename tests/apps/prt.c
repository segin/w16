/**
 * @file prt.c
 * @brief PRT.EXE prints two pages on a printer, for w16's printer drivers'
 * tests (TTY.DRV, ESCP.DRV; ARCHITECTURE.md 11.16).
 *
 * Command line: DRIVER|DEVICE|OUTPUT|FLAGS (L: landscape, D: the second
 * print quality, B: drawn band by band with NEXTBAND). The first page has
 * the printable area's frame, text in several fonts and sizes, lines,
 * filled figures, a bitmap stretched and a DIB, and SetTextJustification's
 * text; the second one line. C:\CMP.LOG gets the device's capabilities and
 * each call's result.
 */
#include <windows.h>
#include <drivinit.h>

/* (the SDK's, not in drivinit.h here) */
#ifndef DM_ORIENTATION
#define DM_ORIENTATION 0x0001L
#define DM_PRINTQUALITY 0x0400L
#endif
#ifndef DMORIENT_LANDSCAPE
#define DMORIENT_LANDSCAPE 2
#endif
#ifndef DMRES_DRAFT
#define DMRES_DRAFT (-1)
#endif

typedef int (FAR PASCAL *EXTDM)(HWND, HINSTANCE, LPDEVMODE, LPSTR, LPSTR, LPDEVMODE, LPSTR, WORD);

static HFILE lf;
static int aborts;

/** @brief A line of the log. */
static void say(const char *what, long v)
{
    char s[80];
    _lwrite(lf, s, wsprintf(s, "%s = %ld\r\n", (LPSTR)what, v));
}

/** @brief The abort procedure: counts. */
BOOL FAR PASCAL __export AbortProc(HDC dc, int code)
{
    (void)dc;
    (void)code;
    aborts++;
    return TRUE;
}

/** @brief One line of text in a font. @return the next line's top */
static int text(HDC dc, int x, int y, LPCSTR face, int points, int weight, BOOL italic, LPCSTR s)
{
    HFONT f = CreateFont(-MulDiv(points, GetDeviceCaps(dc, LOGPIXELSY), 72), 0, 0, 0, weight, italic, 0, 0,
                         ANSI_CHARSET, 0, 0, 0, 0, face);
    TEXTMETRIC tm;
    HFONT old = SelectObject(dc, f);
    GetTextMetrics(dc, &tm);
    TextOut(dc, x, y, s, lstrlen(s));
    SelectObject(dc, old);
    DeleteObject(f);
    return y + tm.tmHeight + tm.tmExternalLeading;
}

/** @brief The first page. */
static void page(HDC dc)
{
    static BYTE dib[sizeof(BITMAPINFOHEADER) + 4 * sizeof(RGBQUAD) + 4 * 8];
    static const char para[] = "Justified between two margins, with words";
    int w = GetDeviceCaps(dc, HORZRES), h = GetDeviceCaps(dc, VERTRES);
    int ix = GetDeviceCaps(dc, LOGPIXELSX), iy = GetDeviceCaps(dc, LOGPIXELSY), y, i, j;
    BITMAPINFOHEADER *b = (BITMAPINFOHEADER *)dib;
    RGBQUAD *q = (RGBQUAD *)(dib + sizeof *b);
    HBRUSH br;
    HPEN pen;
    HDC mem;
    HBITMAP bm;
    DWORD ext;
    SetBkMode(dc, TRANSPARENT);
    MoveTo(dc, 0, 0);
    LineTo(dc, w - 1, 0);
    LineTo(dc, w - 1, h - 1);
    LineTo(dc, 0, h - 1);
    LineTo(dc, 0, 0);
    y = iy / 4;
    y = text(dc, ix / 4, y, "Arial", 24, 700, FALSE, "w16 printer driver test");
    y = text(dc, ix / 4, y, "Times New Roman", 12, 400, FALSE, "Twelve points: The quick brown fox jumps over the lazy dog.");
    y = text(dc, ix / 4, y, "Times New Roman", 12, 400, TRUE, "In italics, \"quoted\", caf\xE9, \xA3 100, \xBD.");
    y = text(dc, ix / 4, y, "Courier New", 10, 400, FALSE, "Ten points, fixed: 0123456789 |{}[]|");
    y = text(dc, ix / 4, y, "MS Sans Serif", 8, 400, FALSE, "Eight points of a raster font.");
    SelectObject(dc, GetStockObject(DEVICE_DEFAULT_FONT));
    ext = GetTextExtent(dc, para, sizeof para - 1);
    say("extent low", LOWORD(ext));
    say("extent high", HIWORD(ext));
    SetTextJustification(dc, 5 * ix - LOWORD(ext), 6);
    TextOut(dc, ix / 4, y, para, sizeof para - 1);
    SetTextJustification(dc, 0, 0);
    TextOut(dc, ix / 4, y + iy / 4, "The device's default font.", 26);
    y += iy / 2;
    /* figures: a hatched rectangle, a gray ellipse, a thick pen, dashes */
    br = SelectObject(dc, CreateHatchBrush(HS_DIAGCROSS, 0));
    Rectangle(dc, ix / 4, y, ix * 3 / 2, y + iy);
    DeleteObject(SelectObject(dc, CreateSolidBrush(RGB(160, 160, 160))));
    Ellipse(dc, ix * 7 / 4, y, ix * 3, y + iy);
    DeleteObject(SelectObject(dc, br));
    pen = SelectObject(dc, CreatePen(PS_SOLID, ix / 20, 0));
    MoveTo(dc, ix * 13 / 4, y);
    LineTo(dc, ix * 9 / 2, y + iy);
    DeleteObject(SelectObject(dc, CreatePen(PS_DASH, 0, 0)));
    MoveTo(dc, ix * 13 / 4, y + iy);
    LineTo(dc, ix * 9 / 2, y);
    DeleteObject(SelectObject(dc, pen));
    RoundRect(dc, ix * 19 / 4, y, ix * 6, y + iy, ix / 4, iy / 4);
    y += iy * 5 / 4;
    /* a bitmap of the screen's kind, monochrome: a frame and a cross */
    mem = CreateCompatibleDC(dc);
    bm = SelectObject(mem, CreateBitmap(32, 32, 1, 1, NULL));
    PatBlt(mem, 0, 0, 32, 32, WHITENESS);
    Rectangle(mem, 2, 2, 30, 30);
    MoveTo(mem, 2, 2);
    LineTo(mem, 30, 30);
    MoveTo(mem, 2, 29);
    LineTo(mem, 30, 1);
    say("BitBlt", BitBlt(dc, ix / 4, y, 32, 32, mem, 0, 0, SRCCOPY));
    say("StretchBlt", StretchBlt(dc, ix, y, ix, iy, mem, 0, 0, 32, 32, SRCCOPY));
    DeleteObject(SelectObject(mem, bm));
    DeleteDC(mem);
    /* a DIB of four grays, 8 by 8, an inch across */
    b->biSize = sizeof *b;
    b->biWidth = b->biHeight = 8;
    b->biPlanes = 1;
    b->biBitCount = 4;
    b->biClrUsed = 4;
    for (i = 0; i < 4; i++)
        q[i].rgbBlue = q[i].rgbGreen = q[i].rgbRed = (BYTE)(i * 85);
    for (i = 0; i < 8; i++)
        for (j = 0; j < 4; j++)
            dib[sizeof *b + 4 * sizeof *q + i * 4 + j] = (BYTE)(((i / 2 + j) % 4) * 0x11);
    say("StretchDIBits", StretchDIBits(dc, ix * 5 / 2, y, ix, iy, 0, 0, 8, 8,
                                       dib + sizeof *b + 4 * sizeof *q, (BITMAPINFO FAR *)b,
                                       DIB_RGB_COLORS, SRCCOPY));
    PatBlt(dc, ix * 4, y, ix, iy, BLACKNESS);
    SetTextColor(dc, RGB(255, 255, 255));
    text(dc, ix * 4 + ix / 10, y + iy / 3, "Arial", 14, 700, FALSE, "White");
    SetTextColor(dc, 0);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    static const int caps[] = { DRIVERVERSION, TECHNOLOGY, HORZSIZE, VERTSIZE, HORZRES, VERTRES, LOGPIXELSX,
                                LOGPIXELSY, BITSPIXEL, PLANES, NUMCOLORS, RASTERCAPS, TEXTCAPS };
    LPSTR a[4];
    BYTE dm[256];
    LPDEVMODE d = (LPDEVMODE)dm;
    char s[40];
    HINSTANCE drv;
    EXTDM ext;
    BOOL band = FALSE;
    HDC dc;
    int i, n = 0, zero = 0;
    RECT r;
    (void)prev;
    (void)show;
    a[0] = a[1] = a[2] = a[3] = (LPSTR)"";
    for (a[n++] = cmd; *cmd && n < 4; cmd++)
        if (*cmd == '|') {
            *cmd = 0;
            a[n++] = cmd + 1;
        }
    lf = _lcreat("C:\\CMP.LOG", 0);
    wsprintf(s, "%s.DRV", a[0]);
    drv = LoadLibrary(s);
    ext = drv >= HINSTANCE_ERROR ? (EXTDM)GetProcAddress(drv, "ExtDeviceMode") : NULL;
    if (!ext) {
        say("no driver", drv);
        _lclose(lf);
        return 1;
    }
    say("size", ext(0, drv, NULL, a[1], a[2], NULL, NULL, 0));
    ext(0, drv, d, a[1], a[2], NULL, NULL, DM_COPY);
    d->dmFields = 0;
    for (; *a[3]; a[3]++)
        switch (*a[3]) {
        case 'L':
            d->dmOrientation = DMORIENT_LANDSCAPE;
            d->dmFields |= DM_ORIENTATION;
            break;
        case 'D':
            d->dmPrintQuality = DMRES_DRAFT;
            d->dmFields |= DM_PRINTQUALITY;
            break;
        case 'B':
            band = TRUE;
            break;
        }
    dc = CreateDC(a[0], a[1], a[2], (LPSTR)d);
    say("CreateDC", dc != 0);
    for (i = 0; i < sizeof caps / sizeof caps[0]; i++) {
        wsprintf(s, "caps %d", caps[i]);
        say(s, GetDeviceCaps(dc, caps[i]));
    }
    say("SETABORTPROC", Escape(dc, SETABORTPROC, 0, (LPCSTR)MakeProcInstance((FARPROC)AbortProc, inst), NULL) > 0);
    say("STARTDOC", Escape(dc, STARTDOC, 8, "PRT page", NULL));
    if (band) {
        while (Escape(dc, NEXTBAND, 0, NULL, &r) > 0 && r.right > r.left)
            page(dc);
    } else {
        page(dc);
        say("NEWFRAME", Escape(dc, NEWFRAME, 0, NULL, NULL));
    }
    text(dc, 0, 0, "Arial", 12, 400, FALSE, "The second page.");
    say("NEWFRAME", Escape(dc, NEWFRAME, 0, NULL, NULL));
    say("ENDDOC", Escape(dc, ENDDOC, 0, NULL, NULL));
    say("aborts", aborts > zero);
    DeleteDC(dc);
    FreeLibrary(drv);
    _lclose(lf);
    return 0;
}
