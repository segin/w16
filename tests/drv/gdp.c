/**
 * @file gdp.c
 * @brief GDP.DRV: a printer driver that prints nothing and writes down what
 *        GDI asks of it, for the probe GD20 (tests/apps/gd20.c;
 *        ARCHITECTURE.md 11.17): which entries GDI calls for the printing
 *        functions and escapes, in what order and with what arguments.
 *
 * The device's name chooses what the driver says of itself:
 *   Plain   RC_BITBLT, a PDEVICE a DC (dpDCManage's DC_SPDevice)
 *   Share   the same, one PDEVICE for DCs of the same device and port
 *   One     DC_1PDevice: one DC at a time
 *   Band    Plain with RC_BANDING: NEXTBAND gives two bands, then an empty one
 *   Q       Plain that knows RESETDEVICE (128)
 *   Refuse  Enable answers 0
 * The log is text in the driver's data, taken by the probe (GDP.100, which
 * empties it); a word equal to the probe's DC (GDP.101) is written "DC".
 * DDK: Device Driver Adaptation Guide, the printer driver's entries.
 */
#include "../../drivers/ddk.h"

int __far __pascal lstrlen(LPCSTR);

#define RC_BITBLT 1
#define RC_BANDING 2
#define RC_GDI20_OUTPUT 0x10             /* (without it GDI's text comes to StrBlt) */

static char lg[12000];
static WORD nlg;
static WORD probe_dc;

/** The driver's PDEVICE. */
typedef struct {
    WORD type;                          /* not 0: a device, not a bitmap */
    WORD band;
    WORD kind;                          /* the device's first letter */
} PDEV;
typedef PDEV __far *LPPDEV;

/** @brief Adds a string to the log. */
static void lput(LPCSTR s)
{
    while (*s && nlg < sizeof lg - 1)
        lg[nlg++] = *s++;
    lg[nlg] = 0;
}

/** @brief Adds " name=VVVV", or DC when it is the probe's. */
static void lhex(LPCSTR name, WORD v)
{
    char b[5];
    int i;
    lput(" ");
    lput(name);
    lput("=");
    if (v && v == probe_dc) {
        lput("DC");
        return;
    }
    for (i = 3; i >= 0; i--, v >>= 4)
        b[i] = "0123456789ABCDEF"[v & 15];
    b[4] = 0;
    lput(b);
}

/** @brief Adds " name='text'", or " name=NULL". */
static void lstr(LPCSTR name, LPCSTR s)
{
    lput(" ");
    lput(name);
    if (!s) {
        lput("=NULL");
        return;
    }
    lput("='");
    lput(s);
    lput("'");
}

/** @brief Adds a rectangle. */
static void lrect(LPCSTR name, LPRECT r)
{
    if (!r) {
        lstr(name, 0);
        return;
    }
    lhex(name, r->left);
    lhex("", r->top);
    lhex("", r->right);
    lhex("", r->bottom);
}

/** @brief Ends the log's line. */
static void lend(void)
{
    lput("\r\n");
}

/** @brief GDP.100: the log, into the probe's buffer, and empty again. */
WORD EXPORT TakeLog(LPSTR to, WORD n)
{
    WORD i;
    for (i = 0; i < nlg && i + 1 < n; i++)
        to[i] = lg[i];
    to[i] = 0;
    nlg = 0;
    lg[0] = 0;
    return i;
}

/** @brief GDP.101: the DC the probe prints on. */
void EXPORT SetProbeDC(WORD dc)
{
    probe_dc = dc;
}

/** @brief Loaded. */
int __cdecl __far libmain(void)
{
    return 1;
}

/** @brief The far block's bytes set. */
static void fill(void __far *p, BYTE v, WORD n)
{
    BYTE __far *q = p;
    while (n--)
        *q++ = v;
}

/** @brief DDK: the device enabled; style bit 0 the GDIINFO, bit 15 an IC. */
WORD EXPORT Enable(LPVOID p, WORD style, LPCSTR dev, LPCSTR out, LPVOID init)
{
    char k = dev && *dev ? *dev : 'P';
    lput("Enable");
    lhex("style", style);
    lstr("device", dev);
    lstr("output", out);
    lput(init ? " init" : " init=NULL");
    lend();
    if (k == 'R')
        return 0;
    if (style & 1) {
        GDIINFO __far *g = p;
        POINT __far *q = &g->dpMLoWin;
        fill(g, 0, sizeof *g);
        g->dpVersion = 0x30A;
        g->dpTechnology = 2;            /* DT_RASPRINTER */
        g->dpHorzSize = 100;
        g->dpVertSize = 200;
        g->dpHorzRes = 400;
        g->dpVertRes = 800;
        g->dpBitsPixel = 1;
        g->dpPlanes = 1;
        g->dpNumBrushes = -1;
        g->dpNumPens = 2;
        g->dpNumFonts = 1;
        g->dpNumColors = 2;
        g->dpDEVICEsize = sizeof(PDEV);
        g->dpLines = 2;                 /* LC_POLYLINE */
        g->dpPolygonals = 8;            /* PC_SCANLINE */
        g->dpText = 0x2000;             /* TC_RA_ABLE */
        g->dpClip = 1;
        g->dpRaster = RC_GDI20_OUTPUT | RC_BITBLT | (k == 'B' ? RC_BANDING : 0);
        g->dpAspectX = 100;
        g->dpAspectY = 100;
        g->dpAspectXY = 141;
        g->dpStyleLen = 200;
        for (; q <= &g->dpTwpVpt; q++)
            q->x = q->y = 100;
        g->dpMLoVpt.y = g->dpMHiVpt.y = g->dpELoVpt.y = g->dpEHiVpt.y = g->dpTwpVpt.y = -100;
        g->dpLogPixelsX = g->dpLogPixelsY = 100;
        g->dpDCManage = k == 'S' ? 0 : k == 'O' ? 2 : 1;
        return sizeof *g;
    }
    ((LPPDEV)p)->type = 1;
    ((LPPDEV)p)->band = 0;
    ((LPPDEV)p)->kind = k;
    return 1;
}

/** @brief DDK: disabled. */
void EXPORT Disable(LPVOID p)
{
    (void)p;
    lput("Disable");
    lend();
}

/** @brief DDK: a printer's escapes. */
short EXPORT Control(LPVOID p, short fn, LPVOID in, LPVOID out)
{
    LPPDEV d = p;
    lput("Control");
    lhex("fn", fn);
    if (!in)
        lput(" in=NULL");
    else if (fn == 10)
        lstr("in", in);
    else if (fn == 3)                   /* (NEXTBAND: a POINT nobody has filled in) */
        lput(" in");
    else
        lhex("in", *(LPWORD)in);
    if (!out)
        lput(" out=NULL");
    else if (fn == 10) {
        lhex("out.size", *(LPWORD)out);
        lstr("name", *(LPCSTR __far *)((LPWORD)out + 1));
        lstr("output", *(LPCSTR __far *)((LPWORD)out + 3));
    } else
        lput(" out");
    lend();
    switch (fn) {
    case 3: {                           /* NEXTBAND */
        LPRECT r = out;
        if (!r)
            return -1;
        d->band++;
        r->left = 0;
        r->right = d->band < 3 ? 400 : 0;
        r->top = d->band < 3 ? (d->band - 1) * 400 : 0;
        r->bottom = d->band < 3 ? d->band * 400 : 0;
        if (d->band == 3)
            d->band = 0;
        return 1;
    }
    case 8: {                           /* QUERYESCSUPPORT */
        short e = *(LPSHORT)in;
        return (e >= 1 && e <= 12) || (e == 128 && d->kind == 'Q');
    }
    case 12:                            /* GETPHYSPAGESIZE */
        ((LPPOINT)out)->x = 420;
        ((LPPOINT)out)->y = 840;
        return 1;
    }
    return fn == 10 ? 7 : 1;
}

/** @brief DDK: colours are RGB, physical too. */
DWORD EXPORT ColorInfo(LPVOID p, DWORD c, DWORD __far *pc)
{
    (void)p;
    if (pc)
        *pc = c & 0xFFFFFFL;
    return c & 0xFFFFFFL;
}

/** @brief DDK: pens and brushes a word; no fonts of its own. */
DWORD EXPORT RealizeObject(LPVOID p, short style, LPVOID in, LPVOID out, LPVOID xf)
{
    (void)p;
    (void)xf;
    if (style < 0)
        return 1;
    if (style != 1 && style != 2)
        return 0;
    if (out)
        *(LPWORD)out = *(LPWORD)in;
    return 4;
}

/** @brief DDK: figures. */
short EXPORT Output(LPVOID p, short style, short n, LPPOINT pt, LPVOID pen, LPVOID br, LPVOID dm, LPRECT clip)
{
    (void)p;
    (void)pen;
    (void)br;
    (void)dm;
    if (style == 80 || style == 81)
        return 1;
    lput("Output");
    lhex("style", style);
    lhex("n", n);
    lhex("x", pt->x);
    lhex("y", pt->y);
    lrect("clip", clip);
    lend();
    return 1;
}

/** @brief DDK: a raster operation. */
BOOL EXPORT BitBlt(LPVOID d, short x, short y, LPVOID s, short sx, short sy, WORD w, WORD h, DWORD rop,
                   LPVOID br, LPVOID dm)
{
    (void)br;
    (void)dm;
    lput("BitBlt");
    if (!*(LPWORD)d)
        lput(" bitmap");
    lhex("x", x);
    lhex("y", y);
    lhex("w", w);
    lhex("h", h);
    lhex("rop", HIWORD(rop));
    if (s) {
        lput(*(LPWORD)s ? " from device" : " from bitmap");
        lhex("sx", sx);
        lhex("sy", sy);
        if (!*(LPWORD)s)
            lhex("planes", ((LPPBITMAP)s)->bmPlanes);
    }
    lend();
    return 1;
}

/** @brief DDK: a pixel. */
DWORD EXPORT Pixel(LPVOID p, short x, short y, DWORD c, LPVOID dm)
{
    (void)p;
    lput("Pixel");
    lhex("x", x);
    lhex("y", y);
    lput(dm ? " set" : " get");
    lend();
    return c;
}

/** @brief DDK: text; characters 8 dots wide. */
DWORD EXPORT ExtTextOut(LPVOID p, short x, short y, LPRECT clip, LPCSTR s, short n, LPFONTINFO f, LPVOID dm,
                        LPVOID xf, LPSHORT w, LPRECT op, WORD opt)
{
    short k;
    (void)p;
    (void)dm;
    (void)xf;
    (void)op;
    (void)w;
    if (n >= 0) {
        lput("ExtTextOut");
        lhex("x", x);
        lhex("y", y);
        lhex("n", n);
        lhex("opt", opt);
        lput(" '");
        for (k = 0; k < n; k++) {
            char c[2];
            c[0] = s[k];
            c[1] = 0;
            lput(c);
        }
        lput("'");
        lrect("clip", clip);
        lend();
    }
    return MAKELONG(8 * (n < 0 ? -n : n), f->dfPixHeight);
}

/** @brief DDK: character widths, 8 dots. */
WORD EXPORT GetCharWidth(LPVOID p, LPWORD b, WORD first, WORD last, LPFONTINFO f, LPVOID dm, LPVOID xf)
{
    (void)p;
    (void)f;
    (void)dm;
    (void)xf;
    for (; first <= last; first++)
        *b++ = 8;
    return 1;
}

typedef short (__far __pascal *ENUMPROC)(LPVOID, LPVOID, WORD, LPVOID);

/** @brief DDK: the device's fonts: "Gdp Font", two sizes. */
WORD EXPORT EnumDFonts(LPVOID p, LPCSTR face, ENUMPROC f, LPVOID data)
{
    static const char name[] = "Gdp Font";
    static LOGFONT lf;
    static BYTE tm[64];                 /* (a TEXTMETRIC, 31 bytes) */
    int i, k, r = 1;
    (void)p;
    lput("EnumDFonts");
    lstr("face", face);
    lend();
    if (face)
        for (i = 0; name[i] || face[i]; i++)
            if (name[i] != face[i])
                return 1;
    for (k = 0; k < (face ? 2 : 1) && r; k++) {
        fill(&lf, 0, sizeof lf);
        fill(tm, 0, sizeof tm);
        lf.lfHeight = 20 + 10 * k;
        lf.lfWidth = 8;
        lf.lfWeight = 400;
        for (i = 0; name[i]; i++)
            lf.lfFaceName[i] = name[i];
        *(LPSHORT)tm = lf.lfHeight;
        *(LPSHORT)(tm + 2) = 15;
        *(LPSHORT)(tm + 10) = 8;
        r = f(&lf, tm, 2, data);
    }
    return r;
}

/** @brief DDK: the device's pens and brushes: two of each. */
WORD EXPORT EnumObj(LPVOID p, WORD style, ENUMPROC f, LPVOID data)
{
    static LPEN pen;
    static LBRUSH br;
    int k, r = 1;
    (void)p;
    lput("EnumObj");
    lhex("style", style);
    lend();
    for (k = 0; k < 2 && r; k++) {
        pen.lopnStyle = k;
        pen.lopnWidth.x = 1;
        pen.lopnColor = k ? 0xFFFFFFL : 0;
        br.lbStyle = 0;
        br.lbColor = k ? 0xFFFFFFL : 0;
        r = ((short (__far __pascal *)(LPVOID, LPVOID))f)(style == 1 ? (LPVOID)&pen : (LPVOID)&br, data);
    }
    return r;
}
