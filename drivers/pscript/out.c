/**
 * @file out.c
 * @brief The PostScript PSCRIPT.DRV writes: buffered into the job, the
 *        document's prologue and trailer, each page's set-up, colours,
 *        clipping and filled rectangles.
 *
 * The document follows the Document Structuring Conventions 3.0 (%%Page
 * comments, the prologue in %%BeginProlog), language level 1. The
 * prologue's procedures (in w16dict):
 * - M, L: moveto, lineto through a dot's centre; S: stroke; C: setrgbcolor;
 * - R (x0 y0 x1 y1): a filled rectangle;
 * - CL (x0 y0 x1 y1): a clip rectangle, in a gsave;
 * - IMK (x y polarity w h): an image mask of w by h dots at x, y (a
 *   glyph, a monochrome bitmap), its rows in hexadecimal after it;
 * - T3 (name): a Type 3 font of GDI's glyphs, each an image mask a cell
 *   high whose origin is the cell's top left, defined with GD (code advance
 *   w h data) into the current font's CD array;
 * - IMC (x y dw dh sw sh): a colour image of sw by sh pixels drawn dw by
 *   dh dots, its rows (red, green, blue) in hexadecimal after it;
 * - Courier-L: Courier with ISO Latin-1's encoding (Windows' characters
 *   A0h-FFh), where the interpreter has ISOLatin1Encoding.
 * A page's user space is the device's: one unit a dot (RES an inch), the
 * origin the printable area's top left corner, y down.
 */
#include "ps.h"

/**
 * @brief Writes the buffered output into the job (or drops it without one).
 *
 * The spooler takes output only within a page (StartSpoolPage), so what
 * comes before the first page and after the last goes into a spooler's page
 * as well: the first's, and one of its own.
 *
 * @param p the device
 */
void out_flush(LPPDEV p)
{
    if (p->nbuf && p->job > 0 && !p->aborted) {
        if (!p->spage) {
            if (StartSpoolPage(p->job) < 0)
                p->aborted = 1;
            else
                p->spage = 1;
        }
        if (!p->aborted && WriteSpool(p->job, p->buf, p->nbuf) < 0)
            p->aborted = 1;
    }
    p->nbuf = 0;
}

/**
 * @brief Ends the spooler's page: Print Manager gets it.
 * @param p the device
 */
void out_page(LPPDEV p)
{
    out_flush(p);
    if (p->spage && !p->aborted && EndSpoolPage(p->job) < 0)
        p->aborted = 1;
    p->spage = 0;
}

/**
 * @brief Appends bytes to the output.
 * @param p the device
 * @param s the bytes
 * @param n how many
 */
void out_bytes(LPPDEV p, LPCSTR s, WORD n)
{
    while (n--) {
        if (p->nbuf >= sizeof p->buf)
            out_flush(p);
        p->buf[p->nbuf++] = *s++;
    }
}

/**
 * @brief Appends a string to the output.
 * @param p the device
 * @param s the string
 */
void out_str(LPPDEV p, LPCSTR s)
{
    out_bytes(p, s, lstrlen(s));
}

/**
 * @brief Appends a number in decimal, then a space.
 * @param p the device
 * @param v the number
 */
void out_int(LPPDEV p, long v)
{
    char t[12];
    int i = sizeof t;
    BOOL neg = v < 0;
    unsigned long u = neg ? -v : v;
    t[--i] = ' ';
    do {
        t[--i] = (char)('0' + u % 10);
        u /= 10;
    } while (u);
    if (neg)
        t[--i] = '-';
    out_bytes(p, t + i, sizeof t - i);
}

/**
 * @brief Appends a byte as two hexadecimal digits.
 * @param p the device
 * @param b the byte
 */
void out_hex(LPPDEV p, BYTE b)
{
    static const char hex[] = "0123456789abcdef";
    char t[2];
    t[0] = hex[b >> 4];
    t[1] = hex[b & 15];
    out_bytes(p, t, 2);
}

/**
 * @brief Appends a PostScript string, (...), its characters escaped.
 * @param p the device
 * @param s the characters
 * @param n how many
 */
void out_pstr(LPPDEV p, LPCSTR s, int n)
{
    out_bytes(p, "(", 1);
    for (; n > 0; n--, s++) {
        BYTE c = (BYTE)*s;
        if (c == '(' || c == ')' || c == '\\') {
            out_bytes(p, "\\", 1);
            out_bytes(p, s, 1);
        } else if (c < 32 || c >= 127) {
            char t[4];
            t[0] = '\\';
            t[1] = (char)('0' + (c >> 6));
            t[2] = (char)('0' + ((c >> 3) & 7));
            t[3] = (char)('0' + (c & 7));
            out_bytes(p, t, 4);
        } else
            out_bytes(p, s, 1);
    }
    out_bytes(p, ")", 1);
}

/**
 * @brief Writes a colour component, 0-255, as a fraction with three places.
 * @param p the device
 * @param v the component
 */
static void out_frac(LPPDEV p, BYTE v)
{
    WORD k = (WORD)((v * 1000L + 127) / 255);
    char t[6];
    if (k >= 1000) {
        out_str(p, "1 ");
        return;
    }
    t[0] = '.';
    t[1] = (char)('0' + k / 100);
    t[2] = (char)('0' + k / 10 % 10);
    t[3] = (char)('0' + k % 10);
    t[4] = ' ';
    t[5] = 0;
    out_str(p, t);
}

/**
 * @brief Makes a colour current, unless it is already.
 * @param p   the device
 * @param rgb the colour (COLORREF)
 */
void out_color(LPPDEV p, DWORD rgb)
{
    rgb &= 0xFFFFFFL;
    if (p->color == rgb)
        return;
    p->color = rgb;
    out_frac(p, GetRValue(rgb));
    out_frac(p, GetGValue(rgb));
    out_frac(p, GetBValue(rgb));
    out_str(p, "C\n");
}

/**
 * @brief Makes a clip rectangle current: the one GDI gave, or none.
 *
 * A clip is set in a gsave; a new one first undoes the old with grestore,
 * which also undoes the colour, font and dash set since (forgotten here).
 *
 * @param p the device
 * @param r the rectangle, or NULL for the whole page
 */
void out_clip(LPPDEV p, LPRECT r)
{
    if (!r ? !p->clipped
           : p->clipped && r->left == p->clip.left && r->top == p->clip.top &&
                 r->right == p->clip.right && r->bottom == p->clip.bottom)
        return;
    out_scan_flush(p);
    if (p->clipped) {
        out_str(p, "grestore\n");
        p->color = NOCOLOR;
        p->font = 0;
        p->dash = 0;
        p->curt3 = 0;
    }
    p->clipped = 0;
    if (!r)
        return;
    /* (a clip that holds the whole page is none) */
    if (r->left <= 0 && r->top <= 0 && r->right >= p->width && r->bottom >= p->height)
        return;
    p->clipped = 1;
    p->clip = *r;
    out_int(p, r->left);
    out_int(p, r->top);
    out_int(p, r->right);
    out_int(p, r->bottom);
    out_str(p, "CL\n");
}

/**
 * @brief Draws the rectangle the pending scan lines make.
 * @param p the device
 */
void out_scan_flush(LPPDEV p)
{
    if (!p->pend)
        return;
    p->pend = 0;
    out_color(p, p->pcolor);
    out_int(p, p->px0);
    out_int(p, p->py0);
    out_int(p, p->px1);
    out_int(p, p->py1);
    out_str(p, "R\n");
}

/**
 * @brief Fills a rectangle with a colour, [x0, x1) by [y0, y1).
 *
 * A rectangle that continues the pending one (the same columns and colour,
 * the next rows: scan lines of a shape's straight sides) joins it.
 *
 * @param p   the device
 * @param x0  left
 * @param y0  top
 * @param x1  right (excluded)
 * @param y1  bottom (excluded)
 * @param rgb the colour
 */
void out_rect(LPPDEV p, int x0, int y0, int x1, int y1, DWORD rgb)
{
    if (x0 >= x1 || y0 >= y1)
        return;
    if (p->pend && p->px0 == x0 && p->px1 == x1 && p->py1 == y0 && p->pcolor == rgb) {
        p->py1 = y1;
        return;
    }
    out_scan_flush(p);
    p->pend = 1;
    p->px0 = x0;
    p->px1 = x1;
    p->py0 = y0;
    p->py1 = y1;
    p->pcolor = rgb;
}

/** The prologue: w16dict's procedures. */
static const char prolog[] =
    "%%BeginProlog\n"
    "/w16dict 40 dict def w16dict begin\n"
    "/M {exch .5 add exch .5 add moveto} bind def\n"
    "/L {exch .5 add exch .5 add lineto} bind def\n"
    "/S {stroke} bind def /C {setrgbcolor} bind def\n"
    "/BOX {/y1 exch def /x1 exch def /y0 exch def /x0 exch def newpath\n"
    " x0 y0 moveto x1 y0 lineto x1 y1 lineto x0 y1 lineto closepath} bind def\n"
    "/R {BOX fill} bind def\n"
    "/CL {gsave BOX clip newpath} bind def\n"
    "/IMK {/h exch def /w exch def /pol exch def gsave translate w h scale\n"
    " /row w 7 add 8 idiv string def\n"
    " w h pol [w 0 0 h 0 0] {currentfile row readhexstring pop} imagemask grestore} bind def\n"
    "/IMC {/sh exch def /sw exch def /dh exch def /dw exch def gsave translate dw dh scale\n"
    " /row sw 3 mul string def\n"
    " sw sh 8 [sw 0 0 sh 0 0] {currentfile row readhexstring pop} false 3 colorimage\n"
    " grestore} bind def\n"
    "/T3 {/n exch def 9 dict dup begin /FontType 3 def /FontMatrix [1 0 0 1 0 0] def\n"
    " /FontBBox [0 0 1 1] def /Encoding StandardEncoding def /CD 256 array def\n"
    " /BuildChar {exch /CD get exch get dup null eq {pop 0 0 setcharwidth}\n"
    "  {aload pop /d exch def /h exch def /w exch def 0 0 0 w h setcachedevice\n"
    "   w h true [1 0 0 1 0 0] {d} imagemask} ifelse} def\n"
    " end n exch definefont pop} bind def\n"
    "/GD {/d exch def /h exch def /w exch def /x exch def /c exch def\n"
    " currentfont /CD get c [x w h d] put} bind def\n"
    "/ISOLatin1Encoding where {pop /Courier findfont dup length dict begin\n"
    " {1 index /FID ne {def} {pop pop} ifelse} forall\n"
    " /Encoding ISOLatin1Encoding def currentdict end /Courier-L exch definefont pop}\n"
    " {/Courier-L /Courier findfont definefont pop} ifelse\n"
    "end\n"
    "%%EndProlog\n";

/**
 * @brief Writes the document's header and prologue (STARTDOC).
 * @param p the device
 */
void doc_start(LPPDEV p)
{
    const PAPER *pp = paper_of(p->dm.dmPaperSize);
    out_str(p, "%!PS-Adobe-3.0\n%%Creator: w16 PSCRIPT\n%%Title: ");
    out_str(p, p->title[0] ? p->title : "Untitled");
    out_str(p, "\n%%Pages: (atend)\n%%BoundingBox: 0 0 ");
    out_int(p, pp->w);
    out_int(p, pp->h);
    out_str(p, "\n%%Orientation: ");
    out_str(p, p->dm.dmOrientation == DMORIENT_LANDSCAPE ? "Landscape" : "Portrait");
    out_str(p, "\n%%DocumentPaperSizes: ");
    out_str(p, pp->name);
    out_str(p, "\n%%EndComments\n");
    out_str(p, prolog);
    out_str(p, "%%BeginSetup\n");
    /* the paper (level 2 interpreters; level 1 prints on what it has) */
    out_str(p, "/setpagedevice where {pop 1 dict dup /PageSize [");
    out_int(p, pp->w);
    out_int(p, pp->h);
    out_str(p, "] put setpagedevice} if\n");
    if (p->dm.dmCopies > 1) {
        out_str(p, "/#copies ");
        out_int(p, p->dm.dmCopies);
        out_str(p, "def\n");
    }
    out_str(p, "%%EndSetup\n");
}

/**
 * @brief Begins a page: its comment, a save, and the device's user space.
 *
 * Portrait: x right, y down from the printable area's top left. Landscape:
 * the page turned, device x up the paper's long side from its bottom left.
 *
 * @param p the device
 */
void page_start(LPPDEV p)
{
    const PAPER *pp = paper_of(p->dm.dmPaperSize);
    p->page++;
    p->inpage = 1;
    p->clipped = 0;
    p->color = NOCOLOR;
    p->font = 0;
    p->dash = 0;
    p->nt3 = 0;
    p->curt3 = 0;
    out_str(p, "%%Page: ");
    out_int(p, p->page);
    out_int(p, p->page);
    out_str(p, "\nw16dict begin save\n");
    /* the matrix [a b c d tx ty]: 72 / RES points a dot, the margins
       (MARGIN_X 72 dots, 17.28 points; MARGIN_Y 42, 10.08) in */
    if (p->dm.dmOrientation == DMORIENT_LANDSCAPE)
        out_str(p, "[0 .24 .24 0 17.28 10.08] concat\n");
    else {
        out_str(p, "[.24 0 0 -.24 17.28 ");
        out_int(p, pp->h);
        out_str(p, "10.08 sub] concat\n");
    }
    out_str(p, "1 setlinewidth\n");     /* (a dot) */
}

/**
 * @brief Ends a page: its drawing out, restore, showpage.
 * @param p the device
 */
void page_end(LPPDEV p)
{
    out_scan_flush(p);
    if (p->clipped)
        out_str(p, "grestore\n");
    p->clipped = 0;
    out_str(p, "restore end showpage\n");
    p->inpage = 0;
}

/**
 * @brief Ends the document: the trailer with the page count.
 * @param p the device
 */
void doc_end(LPPDEV p)
{
    out_str(p, "%%Trailer\n%%Pages: ");
    out_int(p, p->page);
    out_str(p, "\n%%EOF\n");
    out_flush(p);
}
