/**
 * @file cdp.c
 * @brief CDP.EXE, the CARDS.DLL probe (ARCHITECTURE.md 25).
 *
 * Loads CARDS.DLL (Windows for Workgroups 3.11's or w16's, copied to C:\
 * by tests/cards/crun.sh), calls every export and logs to C:\CDP.LOG what
 * the interface decides, not what the pictures look like (w16's deck is
 * its own): return values, the card's size, and the pixels a drawing
 * mode settles whatever the art: the twelve corner pixels that keep the
 * table, the black outline, what modes 3, 4 and 5 leave inside the card.
 * Run as the shell of the reference Windows 3.1; the two logs must be the
 * same.
 */
#include <windows.h>

typedef BOOL (FAR PASCAL *INITPROC)(int FAR *, int FAR *);
typedef BOOL (FAR PASCAL *DRAWPROC)(HDC, int, int, int, int, DWORD);
typedef BOOL (FAR PASCAL *DRAWEXTPROC)(HDC, int, int, int, int, int, int, DWORD);
typedef VOID (FAR PASCAL *TERMPROC)(void);
typedef BOOL (FAR PASCAL *ANIMPROC)(HDC, int, int, int, int);

static const char logname[] = "C:\\CDP.LOG";
static char line[300];
static INITPROC pInit;
static DRAWPROC pDraw;
static DRAWEXTPROC pDrawExt;
static TERMPROC pTerm;
static ANIMPROC pAnim;
static HDC hdcMem;
static int dxc, dyc;

#define TABLE RGB(0, 128, 0)
#define X0 20
#define Y0 20

/**
 * @brief Appends a line to the log.
 * @param fmt wsprintf format
 */
static void lg(const char *fmt, ...)
{
    HFILE f;
    int n = wvsprintf(line, fmt, (LPSTR)(&fmt + 1));
    line[n++] = '\r';
    line[n++] = '\n';
    f = _lopen(logname, OF_WRITE);
    if (f == HFILE_ERROR)
        f = _lcreat(logname, 0);
    else
        _llseek(f, 0, 2);
    _lwrite(f, line, n);
    _lclose(f);
}

/**
 * @brief Fills the drawing surface with the table's colour.
 */
static void clear(void)
{
    HBRUSH hbr = CreateSolidBrush(TABLE), old;
    old = SelectObject(hdcMem, hbr);
    PatBlt(hdcMem, 0, 0, 200, 160, PATCOPY);
    SelectObject(hdcMem, old);
    DeleteObject(hbr);
}

/**
 * @brief A pixel of the card drawn at X0, Y0, as six hex digits.
 * @param x in the card
 * @param y in the card
 * @param s receives the text
 */
static void px(int x, int y, char *s)
{
    COLORREF c = GetPixel(hdcMem, X0 + x, Y0 + y);
    wsprintf(s, "%06lX", c & 0xFFFFFFL);
}

/**
 * @brief Draws with cdtDrawExt and logs its result and the pixels the
 * interface decides.
 * @param what label
 * @param dx width
 * @param dy height
 * @param cd card
 * @param md mode
 * @param bg background colour
 * @param border also log the outline's pixels
 * @param inside also log a pixel in the middle
 */
static void draw(const char *what, int dx, int dy, int cd, int md, DWORD bg,
                 BOOL border, BOOL inside)
{
    static const int cx[12] = {0, 1, 0, -1, -2, -1, -1, -1, -2, 0, 1, 0};
    static const int cy[12] = {0, 0, 1, 0, 0, 1, -1, -2, -1, -1, -1, -2};
    char a[8], b[8], c[8], d[8], e[8], f[8];
    BOOL r;
    int i;
    clear();
    r = pDrawExt(hdcMem, X0, Y0, dx, dy, cd, md, bg);
    lg("%s cd=%d md=%d %dx%d bg=%06lX: %d", (LPSTR)what, cd, md, dx, dy, bg, r);
    line[0] = 0;
    for (i = 0; i < 12; i += 3) {
        px(cx[i] < 0 ? dx + cx[i] : cx[i], cy[i] < 0 ? dy + cy[i] : cy[i], a);
        px(cx[i + 1] < 0 ? dx + cx[i + 1] : cx[i + 1], cy[i + 1] < 0 ? dy + cy[i + 1] : cy[i + 1], b);
        px(cx[i + 2] < 0 ? dx + cx[i + 2] : cx[i + 2], cy[i + 2] < 0 ? dy + cy[i + 2] : cy[i + 2], c);
        lg("  corner%d %s %s %s", i / 3, (LPSTR)a, (LPSTR)b, (LPSTR)c);
    }
    if (border) {
        px(1, 1, a);
        px(2, 0, b);
        px(dx / 2, 0, c);
        px(0, dy / 2, d);
        px(dx - 1, dy / 2, e);
        px(dx - 2, dy - 2, f);
        lg("  border %s %s %s %s %s %s", (LPSTR)a, (LPSTR)b, (LPSTR)c,
           (LPSTR)d, (LPSTR)e, (LPSTR)f);
    }
    if (inside) {
        px(dx / 2, dy / 2, a);
        px(3, 3, b);
        lg("  inside %s %s", (LPSTR)a, (LPSTR)b);
    }
    /* outside the card: never touched */
    px(-1, -1, a);
    px(dx, dy, b);
    lg("  outside %s %s", (LPSTR)a, (LPSTR)b);
}

/**
 * @brief The probe (called by tests/apps/start.asm).
 * @return 0
 */
int __cdecl __far tmain(void)
{
    HINSTANCE hlib;
    HDC hdc;
    HBITMAP hbm, hbmOld;
    int dx2, dy2, i, cd, md;
    BOOL r;
    char what[40];

    lg("== CDP");
    hlib = LoadLibrary("CARDS.DLL");
    if ((UINT)hlib < 32) {
        lg("LoadLibrary: %d", (UINT)hlib);
        return 0;
    }
    pInit = (INITPROC)GetProcAddress(hlib, MAKEINTRESOURCE(1));
    pDraw = (DRAWPROC)GetProcAddress(hlib, MAKEINTRESOURCE(2));
    pDrawExt = (DRAWEXTPROC)GetProcAddress(hlib, MAKEINTRESOURCE(3));
    pTerm = (TERMPROC)GetProcAddress(hlib, MAKEINTRESOURCE(4));
    pAnim = (ANIMPROC)GetProcAddress(hlib, MAKEINTRESOURCE(5));
    lg("exports %d %d %d %d %d %d", pInit != 0, pDraw != 0, pDrawExt != 0,
       pTerm != 0, pAnim != 0, GetProcAddress(hlib, "WEP") != 0);
    if (!pInit || !pDraw || !pDrawExt || !pTerm || !pAnim)
        return 0;

    /* ---- cdtInit, counted ---- */
    dxc = dyc = -1;
    r = pInit(&dxc, &dyc);
    lg("init %d %dx%d", r, dxc, dyc);
    dx2 = dy2 = -1;
    r = pInit(&dx2, &dy2);
    lg("init again %d %dx%d", r, dx2, dy2);

    hdc = GetDC(0);
    hdcMem = CreateCompatibleDC(hdc);
    hbm = CreateCompatibleBitmap(hdc, 200, 160);
    ReleaseDC(0, hdc);
    hbmOld = SelectObject(hdcMem, hbm);

    /* ---- the modes, at the card's size ---- */
    lg("== modes");
    for (cd = 0; cd < 52; cd += 5) {
        wsprintf(what, "faceup");
        draw(what, dxc, dyc, cd, 0, RGB(0, 0, 255), TRUE, FALSE);
    }
    draw("hilite", dxc, dyc, 0, 2, RGB(255, 255, 255), FALSE, FALSE);
    draw("hilite", dxc, dyc, 47, 2, RGB(255, 255, 255), FALSE, FALSE);
    for (cd = 53; cd <= 68; cd++)
        draw("facedown", dxc, dyc, cd, 1, RGB(255, 0, 0), cd != 66 && cd < 67, FALSE);
    draw("facedown", dxc, dyc, 0, 1, RGB(255, 0, 0), FALSE, FALSE);
    draw("facedown", dxc, dyc, 70, 1, RGB(255, 0, 0), FALSE, FALSE);
    draw("ghost", dxc, dyc, 0, 3, RGB(0, 0, 128), TRUE, TRUE);
    draw("ghost", dxc, dyc, 0, 3, RGB(255, 255, 0), TRUE, TRUE);
    draw("remove", dxc, dyc, 0, 4, RGB(128, 0, 128), FALSE, TRUE);
    draw("invisghost", dxc, dyc, 0, 5, RGB(0, 0, 128), TRUE, TRUE);
    draw("deckx", dxc, dyc, 0, 6, RGB(0, 0, 128), FALSE, FALSE);
    draw("decko", dxc, dyc, 0, 7, RGB(0, 0, 128), FALSE, FALSE);

    /* ---- another size: no corners kept ---- */
    lg("== stretched");
    draw("remove", 35, 48, 0, 4, RGB(128, 0, 128), FALSE, TRUE);
    /* (not its inside: Windows for Workgroups' outline bitmap has a
       picture inside the border, 575 black pixels, that shrinking shows;
       w16's is a plain outline) */
    draw("ghost", 35, 48, 0, 3, RGB(0, 0, 128), FALSE, FALSE);
    draw("remove", 100, 130, 0, 4, RGB(128, 0, 128), FALSE, TRUE);

    /* ---- cdtDraw: cdtDrawExt at the card's size ---- */
    lg("== draw");
    clear();
    r = pDraw(hdcMem, X0, Y0, 0, 4, RGB(128, 0, 128));
    {
        char a[8], b[8], c[8];
        px(dxc - 1, dyc - 1, a);
        px(dxc, dyc - 1, b);
        px(dxc - 1, dyc, c);
        lg("draw remove %d %s %s %s", r, (LPSTR)a, (LPSTR)b, (LPSTR)c);
    }

    /* ---- cdtAnimate: which backs have frames, how many ---- */
    lg("== animate");
    for (cd = 53; cd <= 68; cd++) {
        line[0] = 0;
        {
            char s[60];
            int n = 0;
            s[0] = 0;
            for (i = -1; i <= 5; i++) {
                clear();
                pDraw(hdcMem, X0, Y0, cd, 1, RGB(255, 0, 0));
                r = pAnim(hdcMem, cd, X0, Y0, i);
                n += wsprintf(s + n, " %d", r);
            }
            lg("animate %d:%s", cd, (LPSTR)s);
        }
    }
    /* after the last frame the back is as before: compare it pixel by
       pixel with a back drawn afresh */
    for (cd = 53; cd <= 68; cd++) {
        int k, x, y, diff = 0;
        HDC h2;
        HBITMAP b2, o2;
        clear();
        pDraw(hdcMem, X0, Y0, cd, 1, RGB(255, 0, 0));
        for (k = 0; pAnim(hdcMem, cd, X0, Y0, k); k++)
            ;
        h2 = CreateCompatibleDC(hdcMem);
        b2 = CreateCompatibleBitmap(hdcMem, 200, 160);
        o2 = SelectObject(h2, b2);
        BitBlt(h2, 0, 0, 200, 160, hdcMem, 0, 0, SRCCOPY);
        clear();
        pDraw(hdcMem, X0, Y0, cd, 1, RGB(255, 0, 0));
        for (y = 0; y < dyc; y += 3)
            for (x = 0; x < dxc; x += 3)
                if (GetPixel(h2, X0 + x, Y0 + y) != GetPixel(hdcMem, X0 + x, Y0 + y))
                    diff++;
        SelectObject(h2, o2);
        DeleteObject(b2);
        DeleteDC(h2);
        if (k)
            lg("animate %d: %d frames, back restored: %s", cd, k,
               (LPSTR)(diff ? "no" : "yes"));
    }

    /* ---- cdtTerm, counted; and cdtInit again ---- */
    lg("== term");
    pTerm();
    r = pDraw(hdcMem, X0, Y0, 4, 0, RGB(0, 0, 255));
    lg("term once, draw %d", r);
    pTerm();
    dx2 = dy2 = -1;
    r = pInit(&dx2, &dy2);
    lg("init after term %d %dx%d", r, dx2, dy2);
    for (md = 0; md <= 7; md++) {
        clear();
        r = pDraw(hdcMem, X0, Y0, md == 1 ? 54 : 4, md, RGB(0, 0, 255));
        lg("  md %d: %d", md, r);
    }
    pTerm();

    SelectObject(hdcMem, hbmOld);
    DeleteObject(hbm);
    DeleteDC(hdcMem);
    FreeLibrary(hlib);
    lg("== end");
    return 0;
}
