/**
 * @file gd20.c
 * @brief Probe GD20: printing as GDI does it for a driver (ARCHITECTURE.md
 *        11.17), on GDP.DRV (tests/drv/gdp.c), a printer driver that prints
 *        nothing and writes down what GDI asks of it: the printing calls
 *        and escapes, their answers, and after each one ("DRV" lines) the
 *        driver's entries GDI called, in order, with their arguments.
 *
 * Run as the shell of Windows 3.1 with Microsoft's GDI or w16's
 * (tests/gdiheap.sh -p build/dos/GD20.EXE [-r], REFRUN_FILES
 * build/dos/GDP.DRV); tools/gdspec.py compares the log with Windows 3.1's
 * (tests/gdi/gd20ref.txt). The boot-test case gdispec runs it.
 */
#include <windows.h>
#include <drivinit.h>
#define GDSPEC_NOPICS                   /* (no bitmap to look at) */
#include "gdspec.h"

extern HDC FAR PASCAL ResetDC(HDC, const DEVMODE FAR *);

typedef WORD (FAR PASCAL *PTAKELOG)(LPSTR, WORD);
typedef void (FAR PASCAL *PSETDC)(HDC);
static PTAKELOG takelog;
static PSETDC setdc;
static char drvlog[12000];

/** @brief Prints what the driver wrote down since the last time. */
static void drv(void)
{
    WORD i, s;
    if (!takelog)
        return;
    takelog(drvlog, sizeof drvlog);
    for (i = s = 0; drvlog[i]; i++)
        if (drvlog[i] == '\r') {
            drvlog[i] = 0;
            out("DRV ");
            out(drvlog + s);
            out("\r\n");
            s = i + 2;
            i++;
        }
}

#define D(e) (O(e), drv())

static int aborts, abort_err, abort_say;
static HDC abort_dc;

/** @brief The abort procedure: counts, answers abort_say. */
BOOL FAR PASCAL __export aproc(HDC dc, int err)
{
    aborts++;
    abort_err = err;
    abort_dc = dc;
    return abort_say;
}

static FARPROC ap;

/** @brief A DC on GDP.DRV, the driver's log asked for as soon as it is there. */
static HDC open_dc(const char *device, const char *output, BOOL ic)
{
    HDC dc = ic ? CreateIC("GDP", device, output, NULL) : CreateDC("GDP", device, output, NULL);
    HMODULE m = GetModuleHandle("GDP");
    if (m) {
        takelog = (PTAKELOG)GetProcAddress(m, MAKEINTRESOURCE(100));
        setdc = (PSETDC)GetProcAddress(m, MAKEINTRESOURCE(101));
        setdc(dc);
    }
    o_word(device, dc != 0);
    drv();
    return dc;
}

/** @brief Which DCs share a device, and when the driver goes. */
static void sec_open(void)
{
    static const char *dev[] = { "Plain", "Share", "One" };
    int i;
    HDC a, b, c, d;
    HMODULE keep = LoadLibrary("GDP.DRV");
    sec("open");
    for (i = 0; i < 3; i++) {
        a = open_dc(dev[i], "LPT1:", FALSE);
        b = open_dc(dev[i], "LPT1:", FALSE);
        c = open_dc(dev[i], "LPT2:", FALSE);
        d = open_dc(dev[i], "LPT1:", TRUE);
        O(IsGDIObject(a));
        O(IsGDIObject(d));
        D(a ? DeleteDC(a) : 0);
        D(b ? DeleteDC(b) : 0);
        D(c ? DeleteDC(c) : 0);
        D(d ? DeleteDC(d) : 0);
    }
    a = open_dc("Refuse", "LPT1:", FALSE);
    a = open_dc("Plain", "none", FALSE);
    if (a)
        D(DeleteDC(a));
    a = open_dc("Plain", "none", TRUE);
    if (a)
        D(DeleteDC(a));
    a = open_dc("Plain", "", FALSE);
    if (a)
        D(DeleteDC(a));
    a = open_dc("Plain", NULL, FALSE);
    if (a)
        D(DeleteDC(a));
    FreeLibrary(keep);
}

/** @brief A document with the 3.1 calls, right and wrong orders. */
static void sec_doc(const char *device)
{
    HDC dc = open_dc(device, "LPT1:", FALSE);
    DOCINFO di;
    RECT rc;
    int q = 3;
    di.cbSize = sizeof di;
    di.lpszDocName = "A title";
    di.lpszOutput = NULL;
    sec(*device == 'B' ? "banddoc" : "doc");
    O(IsGDIObject(dc));
    O(QueryAbort(dc, 0));
    aborts = 0;
    abort_say = TRUE;
    D(SetAbortProc(dc, (ABORTPROC)ap) != 0);
    O(aborts);
    O(QueryAbort(dc, 5));
    O(aborts);
    O(abort_err);
    O(abort_dc == dc);
    abort_say = FALSE;
    O(QueryAbort(dc, 0));
    abort_say = 0x1234;
    O(QueryAbort(dc, 0));
    abort_say = TRUE;
    D(EndPage(dc));                     /* no page begun */
    D(StartDoc(dc, &di));
    D(EndPage(dc));
    D(StartPage(dc));
    D(StartPage(dc));
    D(Rectangle(dc, 10, 10, 50, 500));
    O(GetClipBox(dc, &rc));
    o_rect("clip box", &rc);
    aborts = 0;
    D(EndPage(dc));
    O(aborts);
    O(GetClipBox(dc, &rc));
    o_rect("clip box", &rc);
    D(EndPage(dc));
    D(StartPage(dc));
    D(PatBlt(dc, 0, 390, 20, 20, BLACKNESS));
    D(EndPage(dc));
    D(EndDoc(dc));
    di.lpszOutput = "FILE.OUT";
    D(StartDoc(dc, &di));
    D(StartPage(dc));
    D(PatBlt(dc, 1, 2, 3, 4, BLACKNESS));
    D(AbortDoc(dc));
    D(EndPage(dc));
    D(StartDoc(dc, &di));
    D(EndDoc(dc));
    di.lpszDocName = NULL;
    di.lpszOutput = NULL;
    D(StartDoc(dc, &di));
    D(EndDoc(dc));
    di.lpszDocName = "0123456789012345678901234567890123456789";
    di.cbSize = 9;
    D(StartDoc(dc, &di));
    D(AbortDoc(dc));
    D(Escape(dc, QUERYESCSUPPORT, 2, (LPSTR)&q, NULL));
    q = 99;
    D(Escape(dc, QUERYESCSUPPORT, 2, (LPSTR)&q, NULL));
    D(DeleteDC(dc));
}

/** @brief The same through the escapes, whole pages and bands. */
static void sec_escape(const char *device)
{
    HDC dc = open_dc(device, "LPT1:", FALSE), m;
    RECT rc, bx;
    POINT p;
    int i, on;
    sec(*device == 'B' ? "bandesc" : "esc");
    abort_say = TRUE;
    D(Escape(dc, SETABORTPROC, 0, (LPSTR)ap, NULL) != 0);
    D(Escape(dc, STARTDOC, 5, "Title", NULL));
    D(LineTo(dc, 100, 700));
    aborts = 0;
    D(Escape(dc, NEWFRAME, 0, NULL, NULL));
    O(aborts);
    /* by bands */
    for (i = 0; i < 4; i++) {
        SetRect(&rc, 0x55, 0x55, 0x55, 0x55);
        D(Escape(dc, NEXTBAND, 0, NULL, (LPSTR)&rc));
        o_rect("band", &rc);
        O(GetClipBox(dc, &bx));
        o_rect("clip box", &bx);
        if (IsRectEmpty(&rc))
            break;
        D(PatBlt(dc, 10, 10, 20, 600, BLACKNESS));
    }
    D(PatBlt(dc, 10, 10, 20, 600, BLACKNESS));
    D(Escape(dc, ENDDOC, 0, NULL, NULL));
    O(GetClipBox(dc, &bx));
    o_rect("clip box after", &bx);
    D(Escape(dc, STARTDOC, 5, "Title", NULL));
    D(PatBlt(dc, 1, 1, 2, 2, BLACKNESS));
    D(Escape(dc, ABORTDOC, 0, NULL, NULL));
    on = 1;
    D(Escape(dc, DRAFTMODE, 2, (LPSTR)&on, NULL));
    D(Escape(dc, GETPHYSPAGESIZE, 0, NULL, (LPSTR)&p));
    O(p.x);
    D(Escape(dc, FLUSHOUTPUT, 0, NULL, NULL));
    D(Escape(dc, 99, 0, NULL, NULL));
    /* the abort procedure and SaveDC */
    O(SaveDC(dc));
    D(Escape(dc, SETABORTPROC, 0, NULL, NULL));
    aborts = 0;
    O(QueryAbort(dc, 0));
    O(aborts);
    O(RestoreDC(dc, -1));
    O(QueryAbort(dc, 0));
    O(aborts);
    /* a memory DC of the printer's */
    m = CreateCompatibleDC(dc);
    O(m != 0);
    D(0);
    D(Escape(m, NEXTBAND, 0, NULL, (LPSTR)&rc));
    D(Escape(m, SETABORTPROC, 0, (LPSTR)ap, NULL));
    D(StartPage(m));
    D(EndPage(m));
    D(DeleteDC(m));
    D(DeleteDC(dc));
}

/** @brief Bitmaps and DIBs to a device that only does BitBlt. */
static void sec_bits(void)
{
    static struct { BITMAPINFOHEADER h; RGBQUAD c[2]; } bi;
    static BYTE bits[8 * 4];
    HDC dc = open_dc("Plain", "LPT1:", FALSE), m, s;
    HBITMAP b, o, b4, o4;
    BITMAP bm;
    sec("bits");
    m = CreateCompatibleDC(dc);
    b = CreateCompatibleBitmap(dc, 16, 16);
    GetObject(b, sizeof bm, &bm);
    O(bm.bmPlanes);
    O(bm.bmBitsPixel);
    D(0);
    o = SelectObject(m, b);
    O(o != 0);
    D(PatBlt(m, 0, 0, 16, 16, WHITENESS));
    D(BitBlt(dc, 5, 6, 16, 16, m, 0, 0, SRCCOPY));
    D(BitBlt(dc, 5, 6, 30, 30, m, -4, 3, SRCCOPY));
    D(StretchBlt(dc, 5, 6, 32, 24, m, 0, 0, 16, 16, SRCCOPY));
    D(BitBlt(m, 0, 0, 8, 8, dc, 3, 3, SRCCOPY));
    D(BitBlt(dc, 0, 0, 8, 8, dc, 3, 3, SRCCOPY));
    fill(&bi, 0, sizeof bi);
    bi.h.biSize = 40;
    bi.h.biWidth = bi.h.biHeight = 8;
    bi.h.biPlanes = bi.h.biBitCount = 1;
    D(SetDIBitsToDevice(dc, 1, 2, 8, 8, 0, 0, 0, 8, bits, (BITMAPINFO FAR *)&bi, DIB_RGB_COLORS));
    D(StretchDIBits(dc, 1, 2, 8, 8, 0, 0, 8, 8, bits, (BITMAPINFO FAR *)&bi, DIB_RGB_COLORS, SRCCOPY));
    D(StretchDIBits(dc, 1, 2, 24, 16, 0, 0, 8, 8, bits, (BITMAPINFO FAR *)&bi, DIB_RGB_COLORS, SRCCOPY));
    D(SetDIBits(dc, b, 0, 8, bits, (BITMAPINFO FAR *)&bi, DIB_RGB_COLORS));
    D(GetDIBits(dc, b, 0, 8, bits, (BITMAPINFO FAR *)&bi, DIB_RGB_COLORS));
    /* a screen's colour bitmap */
    s = CreateCompatibleDC(hscr);
    b4 = CreateCompatibleBitmap(hscr, 16, 16);
    o4 = SelectObject(s, b4);
    D(BitBlt(dc, 5, 6, 16, 16, s, 0, 0, SRCCOPY));
    D(BitBlt(m, 5, 6, 16, 16, s, 0, 0, SRCCOPY));
    SelectObject(s, o4);
    DeleteObject(b4);
    DeleteDC(s);
    L(SetPixel(dc, 7, 8, RGB(1, 2, 3)));
    D(0);
    L(GetPixel(dc, 7, 8));
    D(0);
    SelectObject(m, o);
    DeleteObject(b);
    DeleteDC(m);
    D(DeleteDC(dc));
}

static int nenum;

/** @brief EnumFonts' callback. */
int FAR PASCAL __export efont(const LOGFONT FAR *lf, const TEXTMETRIC FAR *tm, int type, LPARAM l)
{
    out("FONT ");
    out(lf->lfFaceName);
    out(" h=");
    outhex(lf->lfHeight);
    out(" tmh=");
    outhex(tm->tmHeight);
    out(" type=");
    outhex(type);
    out("\r\n");
    nenum++;
    return (int)l;
}

/** @brief EnumObjects' callback. */
int FAR PASCAL __export eobj(const void FAR *p, LPARAM l)
{
    const WORD FAR *w = p;
    int i;
    if (nenum < 100) {
        out("OBJ ");
        for (i = 0; i < 5; i++) {
            outhex(w[i]);
            out(" ");
        }
        out("\r\n");
    }
    nenum++;
    return (int)l;
}

/** @brief Fonts and objects of a printer and the screen, enumerated. */
static void sec_enum(void)
{
    FONTENUMPROC f = (FONTENUMPROC)MakeProcInstance((FARPROC)efont, hinst);
    GOBJENUMPROC g = (GOBJENUMPROC)MakeProcInstance((FARPROC)eobj, hinst);
    HDC dc = open_dc("Plain", "LPT1:", FALSE), m;
    TEXTMETRIC tm;
    char face[32];
    HFONT ft;
    int i;
    sec("enum");
    for (i = 0; i < 4; i++) {
        static const char *n[] = { NULL, "Gdp Font", "Helv", "Arial" };
        nenum = 0;
        D(EnumFonts(dc, n[i], f, (LPSTR)1));
        O(nenum);
        nenum = 0;
        D(EnumFontFamilies(dc, n[i], f, (LPSTR)1));
        O(nenum);
    }
    for (i = 0; i <= 3; i++) {
        nenum = 0;
        D(EnumObjects(dc, i, g, (LPSTR)1));
        O(nenum);
    }
    D(EnumObjects(dc, 1, g, (LPSTR)0));
    for (i = 1; i <= 2; i++) {
        nenum = 0;
        O(EnumObjects(hscr, i, g, (LPSTR)3));
        O(nenum);
    }
    O(EnumObjects(0, 1, g, (LPSTR)3));
    m = CreateCompatibleDC(NULL);
    nenum = 0;
    O(EnumObjects(m, OBJ_PEN, g, (LPSTR)3));
    O(nenum);
    DeleteDC(m);
    ft = SelectObject(dc, CreateFont(20, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 0, "Gdp Font"));
    GetTextFace(dc, sizeof face, face);
    o_word(face, shash(face));
    GetTextMetrics(dc, &tm);
    O(tm.tmHeight);
    DeleteObject(SelectObject(dc, ft));
    D(DeleteDC(dc));
}

/** @brief A raster font's text on a printer, plain and in a page's bands. */
static void sec_ptext(const char *device)
{
    HDC dc = open_dc(device, "LPT1:", FALSE);
    HFONT old;
    sec(*device == 'B' ? "bandtext" : "ptext");
    abort_say = TRUE;
    old = SelectObject(dc, CreateFont(-10, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 0, "MS Serif"));
    D(Escape(dc, STARTDOC, 5, "Title", NULL));
    D(TextOut(dc, 20, 20, "text", 4));
    D(TextOut(dc, 20, 396, "over", 4));
    D(Escape(dc, NEWFRAME, 0, NULL, NULL));
    D(Escape(dc, ENDDOC, 0, NULL, NULL));
    DeleteObject(SelectObject(dc, old));
    D(DeleteDC(dc));
}

/** @brief ResetDC and the environments; the device named Q can be reset. */
static void sec_env(const char *device)
{
    static DEVMODE dm, got;
    HDC dc = open_dc(device, "LPT1:", FALSE), n;
    HRGN r = CreateRectRgn(1, 1, 5, 5);
    sec(*device == 'Q' ? "reset" : "env");
    fill(&dm, 0, sizeof dm);
    lstrcpy(dm.dmDeviceName, "Plain");
    dm.dmSpecVersion = 0x30A;
    dm.dmSize = sizeof dm;
    SetROP2(dc, 3);
    MoveTo(dc, 9, 8);
    SelectClipRgn(dc, r);
    n = ResetDC(dc, &dm);
    drv();
    O(n == dc);
    O(n != 0);
    O(GetROP2(dc));
    L(GetCurrentPosition(dc));
    D(StartPage(dc));
    D(ResetDC(dc, &dm) != 0);
    D(EndPage(dc));
    O(ResetDC(hscr, &dm) != 0);
    O(ResetDC(0, &dm) != 0);
    D(DeleteDC(dc));
    DeleteObject(r);
    if (*device == 'Q')
        return;
    O(GetEnvironment("LPT1:", &got, sizeof got));
    O(SetEnvironment("LPT1:", &dm, sizeof dm));
    O(GetEnvironment("LPT1:", NULL, 0));
    fill(&got, 0x55, sizeof got);
    O(GetEnvironment("LPT1:", &got, 10));
    O(hash(&got, 16));
    O(GetEnvironment("LPT1:", &got, 1000));
    O(hash(&got, sizeof got));
    O(GetEnvironment("lpt1:", &got, sizeof got));
    O(GetEnvironment("LPT1", &got, sizeof got));
    O(GetEnvironment("LPT2:", &got, sizeof got));
    O(SetEnvironment("LPT2:", &dm, 20));
    O(GetEnvironment("LPT2:", NULL, 0));
    O(SetEnvironment("LPT1:", &dm, 0));
    O(GetEnvironment("LPT1:", NULL, 0));
    O(SetEnvironment("LPT1:", NULL, 5));
    O(SetEnvironment("LPT2:", NULL, 0));
    O(GetEnvironment("LPT2:", NULL, 0));
}

static void sec_env1(void) { sec_env("Plain"); }
static void sec_env2(void) { sec_env("Q"); }
static void sec_text1(void) { sec_ptext("Plain"); }
static void sec_text2(void) { sec_ptext("Band"); }
static void sec_doc1(void) { sec_doc("Plain"); }
static void sec_doc2(void) { sec_doc("Band"); }
static void sec_esc1(void) { sec_escape("Plain"); }
static void sec_esc2(void) { sec_escape("Band"); }

static const PART all[] = {
    { "open", sec_open },
    { "doc", sec_doc1 },
    { "esc", sec_esc1 },
    { "bits", sec_bits },
    { "enum", sec_enum },
    { "env", sec_env1 },
    { "reset", sec_env2 },
    { "banddoc", sec_doc2 },
    { "bandesc", sec_esc2 },
    { "ptext", sec_text1 },
    { "bandtext", sec_text2 },
    { NULL, NULL }
};

int __cdecl tmain(void)
{
    HDC keep;
    hinst = (HINSTANCE)init_regs[5];
    WaitEvent(0);
    InitApp(hinst);
    out("GD20 start\r\n");
    hscr = GetDC(NULL);
    ap = MakeProcInstance((FARPROC)aproc, hinst);
    LoadLibrary("GDP.DRV");             /* its log outlives each DC */
    sec("keep");
    keep = open_dc("Plain", "LPT3:", TRUE);
    parts(all);
    DeleteDC(keep);
    ReleaseDC(NULL, hscr);
    out("GD20 done\r\n");
    return 0;
}
