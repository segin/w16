/**
 * @file gd19.c
 * @brief Probe GD19: fonts beyond GD11 to GD16 (ARCHITECTURE.md 11.17):
 *        names GDI replaces by itself, output precision, quality and clip
 *        precision in the mapper, the outline text metrics, glyph outlines
 *        and bitmaps, text turned by an angle, and the text calls' edges.
 *
 * Run as the shell of Windows 3.1 with Microsoft's GDI or w16's
 * (tests/gdiheap.sh -p build/dos/GD19.EXE [-r]) and the reference install's
 * fonts; tools/gdspec.py compares the log with Windows 3.1's
 * (tests/gdi/gd19ref.txt). The boot-test case gdispec runs it.
 */
#include <windows.h>
#include "gdspec.h"

extern DWORD FAR PASCAL GetAspectRatioFilter(HDC);

/** @brief Selects a font, logs what it became, puts the old one back. */
static void shows(HDC dc, const char *what, HFONT f)
{
    HFONT old = SelectObject(dc, f);
    TEXTMETRIC tm;
    char face[LF_FACESIZE];
    int n;
    fill(face, 0, sizeof face);
    fill(&tm, 0, sizeof tm);
    n = GetTextFace(dc, sizeof face, face);
    GetTextMetrics(dc, &tm);
    out("FACE ");
    out(what);
    out(" -> ");
    out(face);
    out("\r\n");
    o_word(what, shash(face));
    O(n);
    O(tm.tmHeight);
    O(tm.tmInternalLeading);
    O(tm.tmWeight);
    O(tm.tmItalic);
    O(tm.tmPitchAndFamily);
    O(tm.tmCharSet);
    SelectObject(dc, old);
    DeleteObject(f);
}

/** @brief Names GDI knows of itself. */
static void sec_names(void)
{
    static const char *n[] = {
        "Helv", "TmsRmn", "Tms Rmn", "Helvetica", "Arial MT", "ArialMT", "ArialPS", "Times", "Times Roman",
        "TimesNewRomanPS", "TimesNewRomanMT", "Bookman", "Palatino", "AvantGarde", "Avant Garde",
        "New Century Schlbk", "NewCenturySchlbk", "Helvetica-Narrow", "NHelvetica Narrow", "Zapf Chancery",
        "ZapfChancery", "Zapf Dingbats", "ZapfDingbats", "Courier", "System", "Terminal", "Fixedsys",
        "No Such Face", "MS Sans Serif", "helv", "times", "TIMES ROMAN", "Symbol", "Wingdings", NULL
    };
    HDC dc = CreateCompatibleDC(NULL);
    int i, k;
    static const int h[] = { -13, 16, -40 };
    sec("names");
    for (i = 0; n[i]; i++)
        for (k = 0; k < 3; k++)
            shows(dc, n[i], CreateFont(h[k], 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 0, n[i]));
    DeleteDC(dc);
}

/** @brief Precision, quality, weight, pitch and family. */
static void sec_mapper(void)
{
    static const char *n[] = { "", "Arial", "Courier", "Symbol", "System", "MS Serif", "Zzz", NULL };
    static const int h[] = { -13, -29, 0 };
    HDC dc = CreateCompatibleDC(NULL);
    int i, k, p;
    sec("precis");
    for (i = 0; n[i]; i++)
        for (k = 0; k < 3; k++)
            for (p = 0; p <= 8; p++)
                shows(dc, n[i], CreateFont(h[k], 0, 0, 0, 400, 0, 0, 0, 0, (BYTE)p, 0, 0, 0, n[i]));
    sec("qual");
    for (i = 0; n[i]; i++)
        for (k = 0; k < 3; k++)
            for (p = 1; p <= 3; p++)
                shows(dc, n[i], CreateFont(h[k], 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, (BYTE)p, 0, n[i]));
    sec("clipp");
    for (i = 0; n[i]; i++)
        for (p = 0; p < 3; p++) {
            static const BYTE c[] = { 0x10, 0x20, 0x80 };
            shows(dc, n[i], CreateFont(-29, 0, 0, 0, 400, 0, 0, 0, 0, 0, c[p], 0, 0, n[i]));
        }
    sec("fam");
    for (i = 0; n[i]; i++)
        for (p = 0; p < 0x60; p += 0x10)
            for (k = 0; k < 3; k++)
                shows(dc, n[i], CreateFont(-20, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, (BYTE)(p | k), n[i]));
    sec("wght");
    for (i = 0; n[i]; i++)
        for (p = 0; p <= 1100; p += 100) {
            shows(dc, n[i], CreateFont(-16, 0, 0, 0, p, 0, 0, 0, 0, 0, 0, 0, 0, n[i]));
            shows(dc, n[i], CreateFont(-16, 0, 0, 0, p, 1, 0, 0, 0, 0, 0, 0, 0, n[i]));
        }
    sec("chset");
    for (i = 0; n[i]; i++)
        for (p = 0; p < 4; p++) {
            static const BYTE c[] = { 1, 2, 128, 255 };
            shows(dc, n[i], CreateFont(-16, 0, 0, 0, 400, 0, 0, 0, c[p], 0, 0, 0, 0, n[i]));
        }
    DeleteDC(dc);
}

/** @brief CreateFont's own checks. */
static void sec_make(void)
{
    LOGFONT lf;
    HFONT f;
    int i;
    sec("make");
    for (i = 0; i < 6; i++) {
        static const int w[] = { 0, 1000, 1001, 32767, -1, 400 };
        f = CreateFont(10, 0, 0, 0, w[i], 0, 0, 0, 0, 0, 0, 0, 0, i == 5 ? NULL : "x");
        O(f != 0);
        if (f) {
            fill(&lf, 0x55, sizeof lf);
            GetObject(f, sizeof lf, &lf);
            O(lf.lfWeight);
            O(lf.lfFaceName[0]);
            DeleteObject(f);
        }
    }
    fill(&lf, 0, sizeof lf);
    fill(lf.lfFaceName, 'A', 32);
    f = CreateFontIndirect(&lf);
    O(f != 0);
    fill(&lf, 0x55, sizeof lf);
    O(GetObject(f, sizeof lf, &lf));
    O(hash(lf.lfFaceName, 32));
    DeleteObject(f);
}

/** @brief The text calls' edges. */
static void sec_text(void)
{
    HDC dc = CreateCompatibleDC(NULL);
    static int w[300];
    static int dx[4] = { 5, 6, 7, 8 };
    SIZE sz;
    char b[40];
    RECT rc;
    int i;
    sec("text");
    L(GetTextExtent(dc, "abc", 0));
    L(GetTextExtent(dc, "", 0));
    O(GetTextExtentPoint(dc, "abc", 0, &sz));
    O(sz.cx);
    O(sz.cy);
    O(GetTextExtentPoint(dc, "abc", 3, &sz));
    O(sz.cx);
    O(sz.cy);
    O(GetTextExtentPoint(0, "abc", 3, &sz));
    fill(w, 0x55, sizeof w);
    O(GetCharWidth(dc, 'b', 'a', w));
    O(GetCharWidth(dc, 250, 260, w));
    O(w[5]);
    O(w[6]);
    O(w[10]);
    O(GetCharWidth(dc, 0, 5, w));
    O(w[0]);
    O(GetCharWidth(0, 0, 5, w));
    fill(b, 0x55, sizeof b);
    O(GetTextFace(dc, 3, b));
    O(hash(b, 8));
    O(GetTextFace(dc, 1, b));
    O(hash(b, 8));
    O(GetTextFace(dc, 0, b));
    O(GetTextFace(dc, 20, NULL));
    O(GetTextFace(dc, 0, NULL));
    O(GetTextFace(0, 20, b));
    L(GetAspectRatioFilter(dc));
    L(SetMapperFlags(dc, 1));
    L(SetMapperFlags(dc, 1));
    L(GetAspectRatioFilter(dc));
    SetMapperFlags(dc, 0);
    L(GetAspectRatioFilter(0));
    O(GetAspectRatioFilterEx(dc, &sz));
    O(sz.cx);
    O(sz.cy);
    DeleteDC(dc);
    mono(64, 24);
    SetRect(&rc, 10, 4, 40, 14);
    o_rect("the rectangle", &rc);
    for (i = 0; i <= 9; i++) {
        white();
        O(ExtTextOut(mdc, 5, 3, i, &rc, "Hgj", 3, NULL));
        pichash("ExtTextOut options, the hash");
        pic("ExtTextOut options");
    }
    SetBkColor(mdc, 0);
    SetTextColor(mdc, 0xFFFFFFL);
    white();
    O(ExtTextOut(mdc, 5, 3, ETO_OPAQUE, &rc, "", 0, NULL));
    pic("ExtTextOut nothing");
    white();
    O(ExtTextOut(mdc, 5, 3, 0, NULL, "Hgj", 3, dx));
    pic("ExtTextOut dx");
    white();
    SetTextCharacterExtra(mdc, 3);
    O(TextOut(mdc, 1, 1, "ab c", 4));
    pic("character extra");
    L(GetTextExtent(mdc, "ab c", 4));
    SetTextCharacterExtra(mdc, -2);
    white();
    O(TextOut(mdc, 1, 1, "ab c", 4));
    pic("character extra -2");
    L(GetTextExtent(mdc, "ab c", 4));
    SetTextCharacterExtra(mdc, 0);
    SetTextJustification(mdc, 9, 2);
    white();
    O(TextOut(mdc, 1, 1, "a b c", 5));
    pic("justified");
    L(GetTextExtent(mdc, "a b c", 5));
    SetTextJustification(mdc, -5, 2);
    white();
    O(TextOut(mdc, 1, 1, "a b c", 5));
    pic("justified -5");
    L(GetTextExtent(mdc, "a b c", 5));
    SetTextJustification(mdc, 0, 0);
    SetTextColor(mdc, 0);
    SetBkColor(mdc, 0xFFFFFFL);
    for (i = 0; i < 24; i++) {
        SetTextAlign(mdc, i);
        MoveTo(mdc, 30, 14);
        white();
        O(TextOut(mdc, 30, 14, "ab", 2));
        pic("aligned");
        L(GetCurrentPosition(mdc));
    }
    O(TextOut(mdc, 0, 0, "ab", 0));
    mono_free();
}

/** @brief GetOutlineTextMetrics, every field. */
static void sec_otm(void)
{
    static WORD buf[200];
    OUTLINETEXTMETRIC *o = (OUTLINETEXTMETRIC *)buf;
    static const struct { const char *face; int h, w, wt; BYTE it; int map; } t[] = {
        { "Arial", -24, 0, 400, 0, 1 }, { "Arial", -13, 0, 700, 0, 1 }, { "Times New Roman", -40, 0, 400, 1, 1 },
        { "Courier New", 30, 0, 400, 0, 1 }, { "Symbol", -20, 0, 400, 0, 1 }, { "Arial", -100, 0, 400, 0, 2 },
        { "Arial", -24, 20, 400, 0, 1 }, { "Wingdings", -20, 0, 400, 0, 1 }, { "Times New Roman", -11, 0, 400, 0, 5 }
    };
    HDC dc = CreateCompatibleDC(NULL);
    HFONT old;
    WORD n, i, k;
    sec("otm");
    O(GetOutlineTextMetrics(dc, 0, NULL));
    O(GetOutlineTextMetrics(dc, sizeof buf, o));
    for (i = 0; i < sizeof t / sizeof t[0]; i++) {
        SetMapMode(dc, t[i].map);
        old = SelectObject(dc, CreateFont(t[i].h, t[i].w, 0, 0, t[i].wt, t[i].it, 0, 0,
                                          t[i].face[0] == 'S' || t[i].face[0] == 'W' ? 2 : 0, 0, 0, 0, 0, t[i].face));
        n = GetOutlineTextMetrics(dc, 0, NULL);
        o_word(t[i].face, n);
        fill(buf, 0x55, sizeof buf);
        O(GetOutlineTextMetrics(dc, sizeof buf, o));
        O(sizeof *o);
        for (k = 0; k < sizeof *o / 2; k++) {
            char nm[16];
            wsprintf(nm, "at %02X", k * 2);
            o_word(nm, buf[k]);
        }
        out("NAMES ");
        for (k = 0; k < 4; k++) {
            WORD at = (WORD)(&o->otmpFamilyName)[k];
            if (at < sizeof buf) {
                out((char *)buf + at);
                out("|");
                o_word("name", shash((char *)buf + at));
            }
        }
        out("\r\n");
        fill(buf, 0x55, sizeof buf);
        O(GetOutlineTextMetrics(dc, 20, o));
        O(hash(buf, 40));
        fill(buf, 0x55, sizeof buf);
        O(GetOutlineTextMetrics(dc, n - 1, o));
        O(buf[0]);
        DeleteObject(SelectObject(dc, old));
    }
    O(GetOutlineTextMetrics(0, 0, NULL));
    DeleteDC(dc);
}

/** @brief Logs what GetGlyphOutline gives for a character. */
static void glyph(HDC dc, WORD c, WORD fmt, const MAT2 *m)
{
    static WORD buf[1024];
    GLYPHMETRICS gm;
    DWORD n, r;
    WORD i;
    char nm[24];
    fill(&gm, 0x55, sizeof gm);
    n = GetGlyphOutline(dc, c, fmt, &gm, 0, NULL, m);
    wsprintf(nm, "%c format %u", c, fmt);
    o_dword(nm, n);
    O(gm.gmBlackBoxX);
    O(gm.gmBlackBoxY);
    O(gm.gmptGlyphOrigin.x);
    O(gm.gmptGlyphOrigin.y);
    O(gm.gmCellIncX);
    O(gm.gmCellIncY);
    if (!fmt || n == (DWORD)-1L || !n || n > sizeof buf)
        return;
    fill(buf, 0x55, sizeof buf);
    r = GetGlyphOutline(dc, c, fmt, &gm, n, buf, m);
    o_dword(nm, r);
    if (fmt == 1) {
        WORD stride = (WORD)(n / (gm.gmBlackBoxY ? gm.gmBlackBoxY : 1));
        for (i = 0; i < gm.gmBlackBoxY; i++) {
            char line[132];
            WORD x;
            for (x = 0; x < stride * 8 && x < 128; x++)
                line[x] = ((BYTE *)buf)[i * stride + x / 8] & (0x80 >> (x & 7)) ? '#' : '.';
            row(i, line, x, 1);
        }
        O(stride);
        O(hash(buf, (WORD)n));
    } else
        for (i = 0; i < n / 2; i++) {
            wsprintf(nm, "word %02X", i);
            o_word(nm, buf[i]);
        }
}

/** @brief GetGlyphOutline in its three formats, turned and stretched. */
static void sec_ggo(void)
{
    static const MAT2 m[] = {
        { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } },            /* as it is */
        { { 0, 2 }, { 0, 0 }, { 0, 0 }, { 0, 1 } },            /* twice as wide */
        { { 0, 0 }, { 0, 1 }, { 0, -1 }, { 0, 0 } },           /* turned */
        { { 0, 1 }, { 0, 0 }, { 0x8000, 0 }, { 0, 1 } },       /* slanted */
        { { 0, -1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } }            /* mirrored */
    };
    static const char s[] = "HoigA ";
    HDC dc = CreateCompatibleDC(NULL);
    HFONT old;
    int i, k, f;
    GLYPHMETRICS gm;
    sec("ggobad");
    L(GetGlyphOutline(dc, 'A', 0, &gm, 0, NULL, &m[0]));
    old = SelectObject(dc, CreateFont(-24, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 0, "Arial"));
    L(GetGlyphOutline(dc, 'A', 3, &gm, 0, NULL, &m[0]));
    L(GetGlyphOutline(dc, 'A', 1, &gm, 0, NULL, &m[0]));
    {
        BYTE b[8];
        L(GetGlyphOutline(dc, 'A', 1, &gm, 8, b, &m[0]));
        L(GetGlyphOutline(dc, 'A', 1, &gm, 8, NULL, &m[0]));
        L(GetGlyphOutline(dc, 'A', 2, &gm, 8, b, &m[0]));
        L(GetGlyphOutline(dc, 'A', 0, &gm, 8, b, &m[0]));
        L(GetGlyphOutline(dc, 5, 0, &gm, 0, NULL, &m[0]));
        L(GetGlyphOutline(dc, 0x141, 0, &gm, 0, NULL, &m[0]));
    }
    DeleteObject(SelectObject(dc, old));
    for (k = 0; k < 3; k++) {
        static const int h[] = { -24, -13, -60 };
        char nm[8];
        wsprintf(nm, "ggo%c", 'a' + k);
        sec(nm);
        old = SelectObject(dc, CreateFont(h[k], 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 0, "Arial"));
        for (i = 0; s[i]; i++)
            for (f = 0; f < 3; f++)
                glyph(dc, s[i], f, &m[0]);
        DeleteObject(SelectObject(dc, old));
    }
    sec("ggom");
    old = SelectObject(dc, CreateFont(-24, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 0, "Arial"));
    for (i = 1; i < 5; i++)
        for (f = 0; f < 3; f++)
            glyph(dc, 'L', f, &m[i]);
    DeleteObject(SelectObject(dc, old));
    SetMapMode(dc, MM_LOMETRIC);
    old = SelectObject(dc, CreateFont(-60, 0, 0, 0, 400, 0, 0, 0, 0, 0, 0, 0, 0, "Arial"));
    for (f = 0; f < 3; f++)
        glyph(dc, 'L', f, &m[0]);
    DeleteObject(SelectObject(dc, old));
    DeleteDC(dc);
}

/** @brief Text at an angle: extents, metrics, pictures. */
static void sec_turned(void)
{
    static const int e[] = { 0, 900, 1800, 2700, 450, 300, 3300, -900, 5 };
    TEXTMETRIC tm;
    HFONT old;
    static int w[4];
    static int dx[3] = { 20, 14, 9 };
    RECT rc;
    int i, k;
    mono(96, 96);
    sec("turn");
    SetRect(&rc, 20, 30, 70, 60);
    for (k = 0; k < 4; k++)
        for (i = 0; i < sizeof e / sizeof e[0]; i++) {
            static const char *f[] = { "Arial", "Times New Roman", "MS Sans Serif", "Modern" };
            old = SelectObject(mdc, CreateFont(-20, 0, e[i], k == 1 ? 0 : e[i], k == 1 ? 700 : 400, k == 1, 0, 0,
                                               k == 3 ? 255 : 0, 0, 0, 0, 0, f[k]));
            GetTextMetrics(mdc, &tm);
            o_word(f[k], tm.tmHeight);
            O(tm.tmAscent);
            O(tm.tmOverhang);
            O(tm.tmPitchAndFamily);
            L(GetTextExtent(mdc, "ELg", 3));
            O(GetCharWidth(mdc, 'E', 'F', w));
            O(w[0]);
            SetBkMode(mdc, TRANSPARENT);
            white();
            O(TextOut(mdc, 48, 48, "ELg", 3));
            pic("turned");
            if (k == 0) {
                SetBkMode(mdc, OPAQUE);
                SetTextAlign(mdc, TA_BASELINE | TA_CENTER | TA_UPDATECP);
                MoveTo(mdc, 48, 48);
                PatBlt(mdc, 0, 0, 96, 96, BLACKNESS);
                O(TextOut(mdc, 48, 48, "EL", 2));
                pic("turned, opaque, centred");
                L(GetCurrentPosition(mdc));
                SetTextAlign(mdc, TA_UPDATECP);
                MoveTo(mdc, 48, 48);
                white();
                O(ExtTextOut(mdc, 48, 48, 0, NULL, "ELg", 3, dx));
                pic("turned dx");
                L(GetCurrentPosition(mdc));
                SetTextAlign(mdc, 0);
                PatBlt(mdc, 0, 0, 96, 96, BLACKNESS);
                O(ExtTextOut(mdc, 48, 48, ETO_OPAQUE | ETO_CLIPPED, &rc, "ELg", 3, NULL));
                pic("turned opaque rectangle");
            }
            DeleteObject(SelectObject(mdc, old));
        }
    mono_free();
}

/** @brief Glyphs outside their cells, simulated italic and big sizes. */
static void sec_shapes(void)
{
    static const struct { const char *face, *s; int h, wt; BYTE it, ul, so; } t[] = {
        { "Times New Roman", "fjf", -24, 400, 1, 0, 0 }, { "Arial", "Wjf", -24, 400, 0, 1, 1 },
        { "Wingdings", "abc", -24, 400, 0, 0, 0 }, { "Symbol", "fHE", -24, 400, 1, 0, 0 },
        { "Symbol", "HLE", -24, 700, 0, 0, 0 }, { "Arial", "H", -90, 700, 0, 0, 0 }
    };
    HFONT old;
    TEXTMETRIC tm;
    ABC abc[3];
    int i;
    mono(96, 96);
    sec("shape");
    for (i = 0; i < sizeof t / sizeof t[0]; i++) {
        old = SelectObject(mdc, CreateFont(t[i].h, 0, 0, 0, t[i].wt, t[i].it, t[i].ul, t[i].so,
                                           t[i].face[0] == 'S' || t[i].face[0] == 'W' ? 2 : 0, 0, 0, 0, 0, t[i].face));
        GetTextMetrics(mdc, &tm);
        o_word(t[i].face, tm.tmHeight);
        O(tm.tmOverhang);
        O(tm.tmItalic);
        O(tm.tmWeight);
        L(GetTextExtent(mdc, t[i].s, lstrlen(t[i].s)));
        O(GetCharABCWidths(mdc, 'f', 'h', abc));
        O(abc[0].abcA);
        O(abc[0].abcB);
        O(abc[0].abcC);
        white();
        O(TextOut(mdc, 10, 2, t[i].s, lstrlen(t[i].s)));
        pic("text");
        DeleteObject(SelectObject(mdc, old));
    }
    mono_free();
}

static const PART all[] = {
    { "names", sec_names },
    { "mapper", sec_mapper },
    { "make", sec_make },
    { "text", sec_text },
    { "otm", sec_otm },
    { "ggo", sec_ggo },
    { "turned", sec_turned },
    { "shapes", sec_shapes },
    { NULL, NULL }
};

int __cdecl tmain(void)
{
    hinst = (HINSTANCE)init_regs[5];
    WaitEvent(0);
    InitApp(hinst);
    out("GD19 start\r\n");
    hscr = GetDC(NULL);
    parts(all);
    ReleaseDC(NULL, hscr);
    out("GD19 done\r\n");
    return 0;
}
