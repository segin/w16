/**
 * @file fn13.c
 * @brief FN13.EXE: what an added TrueType font's weight and PANOSE decide (GitHub issues 15 and 16): its character set, pitch
 *        and family, and whether a small size asked by its name gives the font or a raster font. The fonts C:\KA.TTF, KB.TTF...
 *        are tests/fonts/kinds.py's. Started by run= on QEMU's PC (boot-test case fontkind); C:\FN13.LOG.
 */
#include <windows.h>

#define KINDS 20

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show);

static HFILE lf;
static HDC dc;

static void lg(const char *fmt, ...)
{
    static char line[200];
    _lwrite(lf, line, wvsprintf(line, fmt, (LPSTR)(&fmt + 1)));
}

/* what a request gives: its metrics, and whether it is the font of that name */
static BOOL given(LPCSTR face, int height, int weight, int set, TEXTMETRIC *m)
{
    static LOGFONT f;
    static char got[40];
    HFONT font, old;
    f.lfHeight = height;
    f.lfWeight = weight;
    f.lfCharSet = (BYTE)set;
    lstrcpy(f.lfFaceName, face);
    font = CreateFontIndirect(&f);
    old = SelectObject(dc, font);
    GetTextMetrics(dc, m);
    GetTextFace(dc, sizeof got, got);
    SelectObject(dc, old);
    DeleteObject(font);
    return !lstrcmp(got, face);
}

static void one(int k)
{
    static char ttf[] = "C:\\K?.TTF", fot[] = "C:\\K?.FOT", face[] = "Kind ?";
    static const int weights[] = { 0, 100, 400, 401, 500, 600, 700, 900 }, heights[] = { -4, -6, -8, -9, -10, 8, 11, 14 };
    TEXTMETRIC m;
    int i, j;
    ttf[4] = fot[4] = face[5] = (char)('A' + k);
    i = CreateScalableFontResource(0, fot, ttf, NULL);
    lg("%s: made %d, added %d", (LPSTR)face, i, AddFontResource(fot));
    for (i = 0; i < 3; i++) {
        j = given(face, -40, 0, i, &m);
        lg(", set %d %s", i, (LPSTR)(j ? "itself" : "another"));
        if (j)
            lg(" (%d, %02X, %d)", m.tmCharSet, m.tmPitchAndFamily, m.tmWeight);
    }
    lg("\r\n");
    for (i = 0; i < sizeof weights / sizeof weights[0]; i++) {
        lg("  weight %d:", weights[i]);
        for (j = 0; j < sizeof heights / sizeof heights[0]; j++)
            lg(" %d %s", heights[j], (LPSTR)(given(face, heights[j], weights[i], DEFAULT_CHARSET, &m) ? "itself" : "raster"));
        lg("\r\n");
    }
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    int k;
    (void)inst, (void)prev, (void)cmd, (void)show;
    lf = _lcreat("C:\\FN13.LOG", 0);
    dc = GetDC(0);
    for (k = 0; k < KINDS; k++)
        one(k);
    ReleaseDC(0, dc);
    lg("FN13 done\r\n");
    _lclose(lf);
    return 0;
}
