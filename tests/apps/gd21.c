/**
 * @file gd21.c
 * @brief Probe GD21: vector fonts (Roman, Script, Modern; ARCHITECTURE.md
 *        11.18): the size a request becomes, widths and extents, weight,
 *        italic, underline and strike-out, escapement and orientation, the
 *        text calls' modes, and mapping modes.
 *
 * Run as the shell of Windows 3.1 with Microsoft's GDI or w16's
 * (tests/gdiheap.sh -p build/dos/GD21.EXE [-r]) and the reference install's
 * fonts; tools/gdspec.py compares the log with Windows 3.1's
 * (tests/gdi/gd21ref.txt). Under GD1 (tests/gdiboot.sh -l) the log shows
 * the lines GDI has the driver draw. "VAL" lines are for a reader.
 */
#include <windows.h>
#include "gdspec.h"

static const char *faces[] = { "Roman", "Script", "Modern" };

/** @brief A font of a vector face, everything but the size as usual. */
static HFONT vfont(const char *face, int h, int w)
{
    return CreateFont(h, w, 0, 0, 400, 0, 0, 0, OEM_CHARSET, 0, 0, 0, 0, face);
}

/** @brief Writes a number in decimal after a blank. */
static void outnum(long v)
{
    char b[16];
    wsprintf(b, " %ld", v);
    out(b);
}

/**
 * @brief Logs the metrics of a DC's font: readable, and one hash of them.
 * @param dc   the DC
 * @param what the observation's name
 */
static void metrics(HDC dc, const char *what)
{
    TEXTMETRIC tm;
    char face[LF_FACESIZE];
    static int w[256];
    int v[24], n = 0;
    DWORD e;
    fill(&tm, 0, sizeof tm);
    fill(w, 0, sizeof w);
    fill(face, 0, sizeof face);
    GetTextFace(dc, sizeof face, face);
    GetTextMetrics(dc, &tm);
    v[n++] = shash(face);
    v[n++] = tm.tmHeight;
    v[n++] = tm.tmAscent;
    v[n++] = tm.tmDescent;
    v[n++] = tm.tmInternalLeading;
    v[n++] = tm.tmExternalLeading;
    v[n++] = tm.tmAveCharWidth;
    v[n++] = tm.tmMaxCharWidth;
    v[n++] = tm.tmWeight;
    v[n++] = tm.tmItalic;
    v[n++] = tm.tmUnderlined;
    v[n++] = tm.tmStruckOut;
    v[n++] = tm.tmFirstChar;
    v[n++] = tm.tmLastChar;
    v[n++] = tm.tmDefaultChar;
    v[n++] = tm.tmBreakChar;
    v[n++] = tm.tmPitchAndFamily;
    v[n++] = tm.tmCharSet;
    v[n++] = tm.tmOverhang;
    v[n++] = tm.tmDigitizedAspectX;
    v[n++] = tm.tmDigitizedAspectY;
    GetCharWidth(dc, 0, 255, w);
    e = GetTextExtent(dc, "Hello, World", 12);
    v[n++] = LOWORD(e);
    v[n++] = HIWORD(e);
    v[n++] = hash(w, sizeof w);
    out("VAL ");
    out(what);
    out(" ");
    out(face);
    {
        int i;
        for (i = 1; i < n - 1; i++)
            outnum(v[i]);
        out(" |");
        for (i = 'A'; i < 'I'; i++)
            outnum(w[i]);
        out(" |");
        outnum(w[' ']);
        outnum(w[1]);
        outnum(w[200]);
    }
    if (tm.tmAveCharWidth == 1) {
        int i;
        out("\r\nWID ");
        for (i = 32; i < 256; i++) {
            char b[2];
            b[0] = (char)('0' + (w[i] & 15));
            b[1] = 0;
            out(b);
        }
    }
    out("\r\n");
    o_word(what, hash(v, sizeof v));
}

/** @brief Every size of the three faces, and widths. */
static void sec_size(void)
{
    static const int ws[] = { 1, 3, 5, 8, 12, 17, 19, 25, 40, 100, -7 };
    static const int hs[] = { 0, 10, -10, 32, 37, -24, 90 };
    char n[32];
    HDC dc = CreateCompatibleDC(NULL);
    int k, h, i;
    sec("size");
    for (k = 0; k < 3; k++) {
        for (h = -130; h <= 130; h += h > -48 && h < 48 ? 1 : 7) {
            HFONT o = SelectObject(dc, vfont(faces[k], h, 0));
            wsprintf(n, "%s %d", (LPSTR)faces[k], h);
            metrics(dc, n);
            DeleteObject(SelectObject(dc, o));
        }
        for (h = 0; h < sizeof hs / sizeof hs[0]; h++)
            for (i = 0; i < sizeof ws / sizeof ws[0]; i++) {
                HFONT o = SelectObject(dc, vfont(faces[k], hs[h], ws[i]));
                wsprintf(n, "%s %d x %d", (LPSTR)faces[k], hs[h], ws[i]);
                metrics(dc, n);
                DeleteObject(SelectObject(dc, o));
            }
    }
    DeleteDC(dc);
}

/** @brief Logs which font a DC has: its face and height (and for a reader its metrics). */
static void which(HDC dc, const char *what)
{
    TEXTMETRIC tm;
    char face[LF_FACESIZE];
    GetTextFace(dc, sizeof face, face);
    GetTextMetrics(dc, &tm);
    out("VAL ");
    out(what);
    out(" ");
    out(face);
    outnum(tm.tmHeight);
    outnum(tm.tmAscent);
    outnum(tm.tmDescent);
    outnum(tm.tmInternalLeading);
    outnum(tm.tmExternalLeading);
    outnum(tm.tmAveCharWidth);
    outnum(tm.tmMaxCharWidth);
    outnum(tm.tmWeight);
    out(" \r\n");
    o_word(what, shash(face) + tm.tmHeight);
}

/** @brief When the mapper takes a vector font, by set, face, family and height. */
static void sec_vmap(void)
{
    static const char *f[] = { "Roman", "Modern", "Script", "", "Arial", "System", "No Such Face", "Terminal" };
    static const int hs[] = { 0, -10, 12, 20, 60 };
    static const BYTE cs[] = { 0, 1, 2, 255 };
    static const BYTE pf[] = { 0, 0x10, 0x20, 0x31, 0x32, 0x41, 0x50 };
    static const BYTE op[] = { 0, 3, 4, 6 };
    char n[60];
    HDC dc = CreateCompatibleDC(NULL);
    int i, j, k, l, m;
    sec("vmap");
    for (i = 0; i < 8; i++) {
        if (i == 4)
            sec("vmap2");
        for (j = 0; j < 5; j++)
            for (k = 0; k < 4; k++)
                for (l = 0; l < 7; l++) {
                    HFONT o = SelectObject(dc, CreateFont(hs[j], 0, 0, 0, 400, 0, 0, 0, cs[k], 0, 0, 0, pf[l], f[i]));
                    wsprintf(n, "'%s' %d cs%d pf%d", (LPSTR)f[i], hs[j], cs[k], pf[l]);
                    which(dc, n);
                    DeleteObject(SelectObject(dc, o));
                }
    }
    for (i = 0; i < 4; i++)
        for (m = 0; m < 4; m++)
            for (l = 0; l < 3; l++) {
                HFONT o = SelectObject(dc, CreateFont(-20, 0, 0, 0, l == 1 ? 700 : 400, l == 2, 0, 0,
                                                      OEM_CHARSET, op[m], 0, i == 3 ? 2 : 0, 0, f[i]));
                wsprintf(n, "'%s' op%d %d", (LPSTR)f[i], op[m], l);
                which(dc, n);
                DeleteObject(SelectObject(dc, o));
            }
    DeleteDC(dc);
}

/** @brief Which font wins at every height, no face asked, by set, family and precision. */
static void sec_vwin(void)
{
    static const struct { BYTE cs, pf, op; int w, wt; const char *face; } q[] = {
        { 255, 0, 0, 0, 400, "" }, { 255, 0x10, 0, 0, 400, "" }, { 255, 0x20, 0, 0, 400, "" },
        { 255, 0x30, 0, 0, 400, "" }, { 255, 0x40, 0, 0, 400, "" }, { 255, 0x50, 0, 0, 400, "" },
        { 255, 0x02, 0, 0, 400, "" }, { 255, 0x01, 0, 0, 400, "" }, { 255, 0, 3, 0, 400, "" },
        { 255, 0, 1, 0, 400, "" }, { 255, 0, 5, 0, 400, "" }, { 255, 0, 0, 10, 400, "" },
        { 255, 0, 0, 0, 700, "" }, { 1, 0x32, 0, 0, 400, "" }, { 1, 0x40, 0, 0, 400, "" },
        { 1, 0, 3, 0, 400, "" }, { 0, 0x40, 0, 0, 400, "" }, { 255, 0, 0, 0, 400, "Terminal" },
        { 255, 0, 0, 0, 400, "Modern" }, { 0, 0, 0, 0, 400, "Script" }, { 2, 0, 0, 0, 400, "Script" },
        { 1, 0x10, 0, 0, 400, "Modern" }, { 1, 0x01, 0, 0, 400, "Script" }, { 1, 0, 4, 0, 400, "Script" }
    };
    HDC dc = CreateCompatibleDC(NULL);
    int i, h;
    sec("vwin");
    for (i = 0; i < sizeof q / sizeof q[0]; i++) {
        char prev[LF_FACESIZE], n[64];
        WORD v = 0;
        prev[0] = 0;
        out("WIN ");
        for (h = -150; h <= 150; h += h >= -40 && h < 40 ? 1 : 10) {
            char face[LF_FACESIZE];
            TEXTMETRIC tm;
            HFONT o = SelectObject(dc, CreateFont(h, q[i].w, 0, 0, q[i].wt, 0, 0, 0, q[i].cs, q[i].op, 0, 0,
                                                  q[i].pf, q[i].face));
            GetTextFace(dc, sizeof face, face);
            GetTextMetrics(dc, &tm);
            if (lstrcmp(face, prev)) {
                wsprintf(n, "%d:%s ", h, (LPSTR)face);
                out(n);
                lstrcpy(prev, face);
            }
            v = v * 31 + shash(face) + tm.tmHeight;
            DeleteObject(SelectObject(dc, o));
        }
        out("\r\n");
        wsprintf(n, "cs%d pf%d op%d w%d wt%d '%s'", q[i].cs, q[i].pf, q[i].op, q[i].w, q[i].wt, (LPSTR)q[i].face);
        o_word(n, v);
    }
    DeleteDC(dc);
}

/** @brief One text on white: metrics, extent, picture. */
static void show(const char *what, HFONT f, int x, int y, const char *s)
{
    HFONT o = SelectObject(mdc, f);
    metrics(mdc, what);
    white();
    O(TextOut(mdc, x, y, s, lstrlen(s)));
    pic(what);
    DeleteObject(SelectObject(mdc, o));
}

/** @brief Every character, at three sizes, a few to a picture. */
static void sec_glyphs(void)
{
    static const int hs[] = { 32, -20, 64 };
    char n[32], s[2];
    int i, j, k;
    mono(64, 72);
    SetBkMode(mdc, TRANSPARENT);
    for (k = 0; k < 3; k++) {
        static const char *part[] = { "glyphr", "glyphs", "glyphm" };
        sec(part[k]);
        for (j = 0; j < 3; j++) {
            HFONT o = SelectObject(mdc, vfont(faces[k], hs[j], 0));
            for (i = 28; i < 260; i++) {
                s[0] = (char)i;
                white();
                TextOut(mdc, 4, 4, s, 1);
                wsprintf(n, "%s %d char %d", (LPSTR)faces[k], hs[j], i & 255);
                if (j == 0 && i < 128)
                    pic(n);
                else
                    pichash(n);
            }
            DeleteObject(SelectObject(mdc, o));
        }
    }
    mono_free();
}

/** @brief Heights, one word. */
static void sec_heights(void)
{
    char n[32];
    int h, k;
    mono(128, 100);
    SetBkMode(mdc, TRANSPARENT);
    sec("high");
    for (k = 0; k < 3; k++)
        for (h = 1; h < 100; h += h < 40 ? 1 : 9) {
            wsprintf(n, "%s %d", (LPSTR)faces[k], h);
            show(n, vfont(faces[k], h, 0), 2, 2, "Egj");
            if (h % 5 == 0)
                show(n, vfont(faces[k], h, 7), 2, 2, "Egj");
        }
    mono_free();
}

/** @brief Weight, italic, underline, strike-out. */
static void sec_attr(void)
{
    static const int wt[] = { 0, 300, 500, 550, 599, 600, 601, 700, 900, 1000 };
    static const int hs[] = { -12, 32, 60 };
    char n[40];
    int i, j, k;
    mono(128, 80);
    SetBkMode(mdc, TRANSPARENT);
    sec("attr");
    for (k = 0; k < 3; k++)
        for (j = 0; j < 3; j++) {
            for (i = 0; i < 10; i++) {
                wsprintf(n, "%s %d wt%d", (LPSTR)faces[k], hs[j], wt[i]);
                show(n, CreateFont(hs[j], 0, 0, 0, wt[i], 0, 0, 0, 255, 0, 0, 0, 0, faces[k]), 2, 2, "Hgo");
            }
            for (i = 1; i < 16; i++) {
                wsprintf(n, "%s %d biu%d", (LPSTR)faces[k], hs[j], i);
                show(n, CreateFont(hs[j], 0, 0, 0, i & 1 ? 700 : 400, i & 2, i & 4, i & 8, 255, 0, 0, 0, 0,
                                   faces[k]), 2, 2, "Hgo");
            }
        }
    mono_free();
}

/** @brief Escapement and orientation, together and apart. */
static void sec_vturn(void)
{
    static const int a[] = { 0, 1, 5, 100, 300, 450, 600, 900, 1350, 1800, 2250, 2700, 3300, 3599, -900, 3600, 4500 };
    char n[48];
    int i, k, t;
    mono(128, 128);
    SetBkMode(mdc, TRANSPARENT);
    sec("vturn");
    for (k = 0; k < 3; k++)
        for (i = 0; i < 17; i++)
            for (t = 0; t < 5; t++) {
                int al = t == 3 ? TA_BASELINE | TA_CENTER : t == 4 ? TA_BOTTOM | TA_RIGHT : 0;
                if (k && t > 2)
                    continue;
                wsprintf(n, "%s e%d o%d a%d", (LPSTR)faces[k], t == 2 ? 0 : a[i], t == 1 ? 0 : a[i], al);
                SetTextAlign(mdc, al);
                show(n, CreateFont(24, 0, t == 2 ? 0 : a[i], t == 1 ? 0 : a[i], 400, 0, t == 3, t == 4, 255,
                                   0, 0, 0, 0, faces[k]), 64, 64, "ELg");
                SetTextAlign(mdc, 0);
            }
    /* handedness: CLIP_LH_ANGLES */
    show("lh", CreateFont(24, 0, 300, 300, 400, 0, 0, 0, 255, 0, 0x10, 0, 0, "Roman"), 64, 64, "ELg");
    show("wide", CreateFont(24, 20, 300, 300, 700, 1, 0, 0, 255, 0, 0, 0, 0, "Roman"), 64, 64, "ELg");
    mono_free();
}

/** @brief Bold's metrics at every height, italic too, and at one width. */
static void sec_bold(void)
{
    char n[40];
    HFONT o;
    int h, k, i;
    mono(16, 16);
    sec("vbold");
    for (k = 0; k < 3; k++)
        for (h = 1; h < 120; h += h < 70 ? 1 : 7)
            for (i = 0; i < 3; i++) {
                wsprintf(n, "%s %d bold%d", (LPSTR)faces[k], h, i);
                o = SelectObject(mdc, CreateFont(h, i == 2 ? 11 : 0, 0, 0, 700, i == 1, 0, 0, 255, 0, 0, 0, 0,
                                                 faces[k]));
                metrics(mdc, n);
                DeleteObject(SelectObject(mdc, o));
            }
    mono_free();
}

/** @brief Where the lines go at every height, and the weight bold starts at. */
static void sec_lines(void)
{
    static const int e[] = { 100, 200, 600, 700, 1200, 1500 };
    char n[40];
    HFONT o;
    int h, k, i;
    mono(40, 128);
    SetBkMode(mdc, TRANSPARENT);
    sec("vline");
    for (k = 0; k < 3; k++)
        for (h = 1; h < 120; h += h < 40 ? 1 : 7) {
            wsprintf(n, "%s %d", (LPSTR)faces[k], h);
            show(n, CreateFont(h, 0, 0, 0, 400, 0, 1, 1, 255, 0, 0, 0, 0, faces[k]), 2, 2, " ");
            wsprintf(n, "%s %d italic", (LPSTR)faces[k], h);
            show(n, CreateFont(h, 12, 0, 0, 400, 1, 1, 1, 255, 0, 0, 0, 0, faces[k]), 0, 2, " ");
        }
    sec("vext");
    for (i = 548; i < 602; i += 3) {
        wsprintf(n, "weight %d", i);
        show(n, CreateFont(20, 0, 0, 0, i, 0, 0, 0, 255, 0, 0, 0, 0, "Roman"), 2, 2, "E");
    }
    for (h = 13; h < 24; h++) {
        wsprintf(n, "italic %d", h);
        show(n, CreateFont(h, 0, 0, 0, h & 1 ? 700 : 400, 1, 0, 0, 255, 0, 0, 0, 0, "Modern"), 2, 2, "EVg");
    }
    show("bold 100", CreateFont(100, 10, 0, 0, 700, 0, 1, 0, 255, 0, 0, 0, 0, "Modern"), 2, 2, "EVg");
    /* extents of escapement and orientation apart */
    for (i = 0; i < 6; i++)
        for (k = 0; k < 6; k++) {
            wsprintf(n, "e%d o%d", e[i], e[k]);
            o = SelectObject(mdc, CreateFont(100, 0, e[i], e[k], 400, 0, 0, 0, 255, 0, 0, 0, 0, "Roman"));
            out(n);
            out("\r\n");
            L(GetTextExtent(mdc, "HHHHHHHHHH", 10));
            L(GetTextExtent(mdc, "i", 1));
            L(GetTextExtent(mdc, "iW", 2));
            DeleteObject(SelectObject(mdc, o));
        }
    mono_free();
}

/** @brief The text calls' modes, clipping, spacing and mapping modes. */
static void sec_vtext(void)
{
    static int dx[4] = { 30, 12, 25, 9 };
    static const int map[] = { MM_LOMETRIC, MM_HIENGLISH, MM_TWIPS };
    RECT rc;
    HRGN rgn;
    HFONT o;
    int i;
    char n[32];
    mono(128, 64);
    sec("vtext");
    o = SelectObject(mdc, vfont("Roman", 32, 0));
    SetRect(&rc, 10, 12, 70, 28);
    o_rect("rc", &rc);
    for (i = 0; i < 2; i++) {
        SetBkMode(mdc, i ? OPAQUE : TRANSPARENT);
        PatBlt(mdc, 0, 0, 128, 64, i ? BLACKNESS : WHITENESS);
        O(TextOut(mdc, 5, 5, "A g", 3));
        pic("mode");
        PatBlt(mdc, 0, 0, 128, 64, i ? BLACKNESS : WHITENESS);
        O(ExtTextOut(mdc, 5, 5, ETO_CLIPPED, &rc, "Agb", 3, NULL));
        pic("clipped");
        PatBlt(mdc, 0, 0, 128, 64, i ? BLACKNESS : WHITENESS);
        O(ExtTextOut(mdc, 5, 5, ETO_OPAQUE, &rc, "Agb", 3, NULL));
        pic("opaque");
        PatBlt(mdc, 0, 0, 128, 64, i ? BLACKNESS : WHITENESS);
        O(ExtTextOut(mdc, 5, 5, ETO_OPAQUE | ETO_CLIPPED, &rc, "Agb", 3, dx));
        pic("opaque clipped dx");
        PatBlt(mdc, 0, 0, 128, 64, i ? BLACKNESS : WHITENESS);
        O(ExtTextOut(mdc, 5, 5, 0, NULL, "Agbc", 4, dx));
        pic("dx");
        SetTextColor(mdc, i ? RGB(255, 255, 255) : RGB(128, 128, 128));
        SetROP2(mdc, R2_XORPEN);
        white();
        O(TextOut(mdc, 5, 5, "Ag", 2));
        pic("colour, xor");
        SetROP2(mdc, R2_COPYPEN);
        SetTextColor(mdc, 0);
    }
    SetBkMode(mdc, TRANSPARENT);
    for (i = 0; i < 9; i++) {
        SetTextAlign(mdc, (i % 3 == 0 ? TA_LEFT : i % 3 == 1 ? TA_CENTER : TA_RIGHT) |
                          (i < 3 ? TA_TOP : i < 6 ? TA_BASELINE : TA_BOTTOM) | TA_UPDATECP);
        MoveTo(mdc, 60, 30);
        white();
        O(TextOut(mdc, 0, 0, "Ag", 2));
        pic("align");
        L(GetCurrentPosition(mdc));
        O(ExtTextOut(mdc, 0, 0, 0, NULL, "Ag", 2, dx));
        L(GetCurrentPosition(mdc));
    }
    SetTextAlign(mdc, 0);
    SetTextJustification(mdc, 17, 2);
    L(GetTextExtent(mdc, "a b c", 5));
    white();
    TextOut(mdc, 2, 2, "a b c", 5);
    pic("justified");
    SetTextJustification(mdc, 0, 0);
    SetTextCharacterExtra(mdc, 5);
    L(GetTextExtent(mdc, "abc", 3));
    metrics(mdc, "extra");
    white();
    TextOut(mdc, 2, 2, "abc", 3);
    pic("extra");
    SetTextCharacterExtra(mdc, 0);
    rgn = CreateEllipticRgn(5, 5, 80, 40);
    SelectClipRgn(mdc, rgn);
    white();
    TextOut(mdc, 2, 2, "Agb", 3);
    pic("region");
    SelectClipRgn(mdc, NULL);
    DeleteObject(rgn);
    DeleteObject(SelectObject(mdc, o));
    for (i = 0; i < 3; i++) {
        SetMapMode(mdc, map[i]);
        wsprintf(n, "map mode %d", map[i]);
        o = SelectObject(mdc, vfont("Roman", i == 0 ? 80 : i == 1 ? 300 : 440, 0));
        metrics(mdc, n);
        white();
        TextOut(mdc, 0, 0, "Agb", 3);
        pic(n);
        DeleteObject(SelectObject(mdc, o));
    }
    SetMapMode(mdc, MM_LOMETRIC);
    for (i = 60; i < 150; i += 7) {
        wsprintf(n, "lometric %d", i);
        o = SelectObject(mdc, vfont("Roman", i, 0));
        white();
        TextOut(mdc, 0, 0, "gjy", 3);
        pic(n);
        DeleteObject(SelectObject(mdc, o));
    }
    SetMapMode(mdc, MM_ANISOTROPIC);
    for (i = 10; i < 34; i += 3) {
        SetWindowExt(mdc, 10, 10);
        SetViewportExt(mdc, 20, 20);
        wsprintf(n, "down %d", i);
        o = SelectObject(mdc, vfont("Roman", i, 0));
        white();
        TextOut(mdc, 0, 0, "gjy", 3);
        pic(n);
        DeleteObject(SelectObject(mdc, o));
    }
    for (i = 0; i < 4; i++) {
        SetWindowExt(mdc, 10, 10);
        SetViewportExt(mdc, i == 1 ? -20 : 20, i == 2 ? -10 : 10);
        SetViewportOrg(mdc, i == 1 ? 120 : 0, i == 2 ? 60 : 0);
        wsprintf(n, "aniso %d", i);
        o = SelectObject(mdc, CreateFont(24, i == 3 ? 8 : 0, i * 100, i * 100, 400, 0, 0, 0, 255, 0, 0, 0, 0, "Roman"));
        metrics(mdc, n);
        white();
        TextOut(mdc, 5, 5, "Agb", 3);
        pic(n);
        DeleteObject(SelectObject(mdc, o));
    }
    mono_free();
}

/** @brief A little of each, to read in GD1's log. */
static void sec_log(void)
{
    static const int a[] = { 0, 900, 300 };
    static int dx[3] = { 30, 12, 25 };
    int i;
    mono(128, 128);
    SetBkMode(mdc, TRANSPARENT);
    sec("log");
    for (i = 0; i < 3; i++) {
        out("CASE turned\r\n");
        show("a", CreateFont(32, 0, a[i], a[i], 400, 0, 0, 0, 255, 0, 0, 0, 0, "Roman"), 40, 60, "Eg");
    }
    out("CASE 64\r\n");
    show("b", vfont("Roman", 64, 0), 4, 4, "E");
    out("CASE bold\r\n");
    show("c", CreateFont(32, 0, 0, 0, 700, 0, 0, 0, 255, 0, 0, 0, 0, "Roman"), 4, 4, "E");
    out("CASE italic\r\n");
    show("d", CreateFont(32, 0, 0, 0, 400, 1, 1, 1, 255, 0, 0, 0, 0, "Roman"), 4, 4, "E");
    out("CASE opaque\r\n");
    SetBkMode(mdc, OPAQUE);
    show("e", vfont("Roman", 32, 0), 4, 4, "E");
    SelectObject(mdc, vfont("Roman", 32, 0));
    SetBkMode(mdc, TRANSPARENT);
    out("CASE script 5\r\n");
    show("f", vfont("Script", 5, 0), 2, 2, "Egj");
    out("CASE apart\r\n");
    show("g", CreateFont(24, 0, 300, 0, 400, 0, 0, 0, 255, 0, 0, 0, 0, "Roman"), 64, 64, "ELg");
    out("CASE across\r\n");
    show("h", CreateFont(24, 0, 0, 900, 400, 0, 0, 0, 255, 0, 0, 0, 0, "Roman"), 64, 64, "ELg");
    SetTextAlign(mdc, TA_BASELINE | TA_CENTER);
    out("CASE centred\r\n");
    show("i", CreateFont(24, 0, 300, 300, 400, 0, 1, 0, 255, 0, 0, 0, 0, "Roman"), 64, 64, "ELg");
    SetTextAlign(mdc, TA_BOTTOM | TA_RIGHT);
    out("CASE bottom right\r\n");
    show("j", CreateFont(24, 0, 300, 300, 400, 0, 0, 1, 255, 0, 0, 0, 0, "Roman"), 64, 64, "ELg");
    SetTextAlign(mdc, 0);
    out("CASE turned bold italic\r\n");
    show("k", CreateFont(24, 20, 300, 300, 700, 1, 0, 0, 255, 0, 0, 0, 0, "Roman"), 64, 64, "ELg");
    out("CASE dx\r\n");
    ExtTextOut(mdc, 5, 5, 0, NULL, "Eg", 2, dx);
    mono_free();
}

static const PART all[] = {
    { "size", sec_size }, { "vmap", sec_vmap }, { "vwin", sec_vwin }, { "glyph", sec_glyphs }, { "high", sec_heights },
    { "attr", sec_attr }, { "vturn", sec_vturn }, { "vbold", sec_bold }, { "vline", sec_lines }, { "vtext", sec_vtext }, { "log", sec_log }, { 0, 0 }
};

/** @brief The program: its parts, then the end. */
int __cdecl tmain(void)
{
    WaitEvent(0);
    hinst = (HINSTANCE)init_regs[5];
    InitApp(hinst);
    out("GD21 start\r\n");
    hscr = GetDC(NULL);
    parts(all);
    ReleaseDC(NULL, hscr);
    out("GD21 done\r\n");
    return 0;
}
