/**
 * @file layout.c
 * @brief w16's RICHED32: lines, painting, positions, the caret and the
 *        scroll bars.
 *
 * As 3.1's Win32s's (W32RE): the formatting rectangle 3 pixels in from the
 * client's left and right, 4 from its top and 3 from its bottom (EM_GETRECT
 * 3,4,395,235 in a 398 by 238 client); lines broken at the last space that
 * fits (a word longer than the line broken where it must); a line as high
 * as its tallest font, its characters on one baseline; indents and tab
 * stops in twips at the screen's dots an inch, tab stops past the
 * paragraph's every 720 twips; the vertical scroll bar only while the text
 * is longer than the window (WS_VSCROLL taken out of the style meanwhile,
 * W32RE: 50800044h for a control made with WS_VSCROLL); EN_REQUESTRESIZE's
 * rectangle the window's in its parent with the height the text needs.
 * UNVERIFIED (not yet compared pixel for pixel): the caret's size, how a
 * selection is shown (here inverted), the end-of-line hit testing.
 */
#include "re.h"

static int dpix, dpiy;

static void dpi(void)
{
    if (!dpix) {
        HDC dc = GetDC(NULL);
        dpix = GetDeviceCaps(dc, LOGPIXELSX);
        dpiy = GetDeviceCaps(dc, LOGPIXELSY);
        ReleaseDC(NULL, dc);
    }
}

int re_twips_x(int tw)
{
    dpi();
    return MulDiv(tw, dpix, 1440);
}

int re_twips_y(int tw)
{
    dpi();
    return MulDiv(tw, dpiy, 1440);
}

/* ---- fonts ---- */

/**
 * @brief A character format's font for a device of dpiy dots an inch.
 */
static FONTC *make_font(const CHARFORMATA *f, HDC dc, int dy)
{
    FONTC *c = re_alloc(sizeof *c);
    LOGFONTA lf;
    TEXTMETRICA tm;
    HFONT old;
    if (!c)
        return 0;
    ZeroMemory(&lf, sizeof lf);
    lf.lfHeight = -MulDiv(f->yHeight, dy, 1440);
    lf.lfWeight = (f->dwEffects & CFE_BOLD) ? FW_BOLD : FW_NORMAL;
    lf.lfItalic = (f->dwEffects & CFE_ITALIC) != 0;
    lf.lfUnderline = (f->dwEffects & CFE_UNDERLINE) != 0;
    lf.lfStrikeOut = (f->dwEffects & CFE_STRIKEOUT) != 0;
    lf.lfCharSet = f->bCharSet;
    lf.lfPitchAndFamily = f->bPitchAndFamily;
    lstrcpynA(lf.lfFaceName, f->szFaceName, sizeof lf.lfFaceName);
    c->font = CreateFontIndirectA(&lf);
    old = SelectObject(dc, c->font);
    GetTextMetricsA(dc, &tm);
    if (!GetCharWidthA(dc, 0, 255, c->wd)) {
        int i;
        for (i = 0; i < 256; i++) {
            SIZE s;
            char ch = (char)i;
            GetTextExtentPoint32A(dc, &ch, 1, &s);
            c->wd[i] = s.cx;
        }
    }
    SelectObject(dc, old);
    {
        /* a synthesised bold or italic's widths hold its overhang, which
           the next character draws over (W32RE: "bold," and "italic" as
           3.1's lay them out) */
        int i;
        for (i = 0; i < 256; i++)
            c->wd[i] -= tm.tmOverhang;
    }
    c->asc = tm.tmAscent;
    c->desc = tm.tmDescent;
    c->h = tm.tmHeight;
    return c;
}

static void free_font(FONTC *c)
{
    if (c) {
        DeleteObject(c->font);
        re_free(c);
    }
}

/**
 * @brief The screen font of a character format (cached).
 */
FONTC *re_font(RE *e, WORD cf)
{
    if (cf >= e->capfonts) {
        int n = cf + 16;
        FONTC **t = re_realloc(e->fonts, n * sizeof *t);
        if (!t)
            return 0;
        e->fonts = t;
        e->capfonts = n;
    }
    if (!e->fonts[cf]) {
        HDC dc = GetDC(e->h);
        dpi();
        e->fonts[cf] = make_font(&e->cfs[cf], dc, dpiy);
        ReleaseDC(e->h, dc);
    }
    return e->fonts[cf];
}

void re_fonts_clear(RE *e)
{
    int i;
    for (i = 0; i < e->capfonts; i++) {
        free_font(e->fonts[i]);
        e->fonts[i] = 0;
    }
}

/* ---- breaking lines ---- */

/** Where lines are laid out: a device and its fonts. */
typedef struct {
    RE *e;
    HDC dc;                             /**< (0: the screen, through re_font) */
    int dx, dy;                         /**< its dots an inch */
    FONTC **fonts;                      /**< its fonts, by format (when not the screen) */
} CTX;

static FONTC *ctx_font(CTX *c, WORD cf)
{
    if (!c->dc)
        return re_font(c->e, cf);
    if (!c->fonts[cf])
        c->fonts[cf] = make_font(&c->e->cfs[cf], c->dc, c->dy);
    return c->fonts[cf];
}

static int tw_x(CTX *c, LONG tw)
{
    return MulDiv(tw, c->dx, 1440);
}

/**
 * @brief The font a paragraph's bullet is drawn in: Symbol, at the size of
 *        the paragraph's first character, no effects (W32RE: B7h, the
 *        bullet 3.1's RICHEDIT draws and writes as \pntext\f1\'b7).
 * @param c the context
 * @param pstart the paragraph's first character
 * @return a new font (free_font it), or NULL
 */
static FONTC *bullet_font(CTX *c, LONG pstart)
{
    CHARFORMATA f = c->e->cfs[c->e->cf[pstart]];
    HDC dc = c->dc ? c->dc : GetDC(c->e->h);
    FONTC *r;
    f.dwEffects = 0;
    f.yOffset = 0;
    f.bCharSet = SYMBOL_CHARSET;
    f.bPitchAndFamily = 0;
    lstrcpyA(f.szFaceName, "Symbol");
    r = make_font(&f, dc, c->dy);
    if (!c->dc)
        ReleaseDC(c->e->h, dc);
    return r;
}

/**
 * @brief The x a tab at x moves to: the paragraph's next stop, then every
 *        720 twips.
 */
static int tab_to(CTX *c, const PARAFORMAT *p, int x)
{
    int i, step = tw_x(c, 720);
    for (i = 0; i < p->cTabCount; i++) {
        int t = tw_x(c, p->rgxTabs[i] & 0x00FFFFFF);
        if (t > x)
            return t;
    }
    if (step < 1)
        step = 1;
    return (x / step + 1) * step;
}

/**
 * @brief A character's advance at x.
 */
static int advance(CTX *c, const PARAFORMAT *p, LONG cp, int x)
{
    RE *e = c->e;
    char ch = e->txt[cp];
    if (ch == '\r' || ch == '\n')
        return 0;
    if (ch == '\t')
        return tab_to(c, p, x) - x;
    if (ch == ' ' && e->nobjs) {
        /* an object: its extent's width (W32RO: 1000 HIMETRIC, 38 pixels) */
        REOBJ *o = re_obj_at(e, cp);
        if (o)
            return MulDiv(o->size.cx, c->dx, 2540);
    }
    return ctx_font(c, e->cf[cp])->wd[(BYTE)ch];
}

/**
 * @brief Lays out from a paragraph's start: lines into out (grown as
 *        needed), until `to` or a height of maxh (0: no limit).
 * @param c     the device
 * @param from  a paragraph's start
 * @param to    where to stop (the lines holding it included)
 * @param width the lines' width (0: no wrapping)
 * @param maxh  the height to fill (0: all)
 * @param out   the lines
 * @param n     their count
 * @param cap   the room in out
 * @return the height laid out
 */
static int lay(CTX *c, LONG from, LONG to, int width, int maxh, LINE **out, int *n, int *cap)
{
    RE *e = c->e;
    LONG cp = from;
    int y = 0;
    while (cp < e->len && cp < to) {
        LONG end = doc_parend(e, cp), start = cp, brk;
        const PARAFORMAT *p = &e->pfs[e->pf[end]];
        int first = tw_x(c, p->dxStartIndent), rest = tw_x(c, p->dxStartIndent + p->dxOffset);
        int right = tw_x(c, p->dxRightIndent);
        BOOL par = TRUE;
        if (p->wNumbering == PFN_BULLET) {
            /* a bulleted paragraph's text after the bullet, or at the
               offset when that is further (W32RE: 6 pixels on with an
               offset of 0, 24 with 360 twips), every line of it */
            FONTC *b = bullet_font(c, cp);
            int bw = b ? b->wd[0xB7] : 0, off = tw_x(c, p->dxOffset);
            free_font(b);
            first = rest = first + (bw > off ? bw : off);
        }
        do {
            /* one line from cp */
            int ind = par ? first : rest, x = ind, asc = 0, desc = 0, w = 0, k;
            LONG i = cp, sp = -1;
            LINE *l;
            for (;;) {
                int a;
                char ch;
                if (i > end) {
                    i = end + 2;        /* (the paragraph mark ends the line) */
                    break;
                }
                ch = e->txt[i];
                a = advance(c, p, i, x);
                if (width && i > cp && ch != ' ' && x + a > width - right) {
                    /* broken after the last space that fits, else here */
                    if (sp > cp)
                        i = sp;
                    break;
                }
                if (ch == ' ')
                    sp = i + 1;
                x += a;
                i++;
            }
            brk = i > e->len ? e->len : i;
            /* the line's height: its characters' fonts; the paragraph
               mark's only on a line of nothing else (W32RE: a mark in a
               taller font leaves its line as it was) */
            for (k = 0; cp + k < brk; k++) {
                FONTC *f;
                int up;
                if (e->txt[cp + k] == '\r' || e->txt[cp + k] == '\n')
                    continue;
                f = ctx_font(c, e->cf[cp + k]);
                up = f->asc + MulDiv(e->cfs[e->cf[cp + k]].yOffset, c->dy, 1440);
                if (e->nobjs && e->txt[cp + k] == ' ') {
                    /* an object stands on the baseline, as high as its
                       extent (W32RO) */
                    REOBJ *o = re_obj_at(e, cp + k);
                    if (o)
                        up = MulDiv(o->size.cy, c->dy, 2540);
                }
                if (up > asc)
                    asc = up;
                if (f->desc > desc)
                    desc = f->desc;
            }
            if (!asc && !desc) {
                FONTC *f = ctx_font(c, e->cf[end]);
                asc = f->asc;
                desc = f->desc;
            }
            /* its width, trailing spaces and the mark left out */
            {
                LONG j;
                int xx = ind;
                LONG last = brk;
                while (last > cp && (e->txt[last - 1] == '\n' || e->txt[last - 1] == '\r' ||
                                     e->txt[last - 1] == ' '))
                    last--;
                for (j = cp; j < last; j++)
                    xx += advance(c, p, j, xx);
                w = xx - ind;
            }
            if (*n == *cap) {
                int nc = *cap ? *cap * 2 : 64;
                LINE *t = re_realloc(*out, nc * sizeof *t);
                if (!t)
                    return y;
                *out = t;
                *cap = nc;
            }
            l = &(*out)[(*n)++];
            l->cp = cp;
            l->n = brk - cp;
            l->y = y;
            l->asc = asc;
            l->h = asc + desc;
            l->w = w;
            l->par = par;
            if (!width || p->wAlignment == PFA_LEFT || !p->wAlignment)
                l->x = ind;
            else if (p->wAlignment == PFA_RIGHT)
                l->x = width - right - w;
            else
                l->x = ind + (width - right - ind - w) / 2;
            y += l->h;
            par = FALSE;
            if (maxh && y > maxh) {
                (*n)--;
                return y - l->h;
            }
            cp = brk;
        } while (cp <= end && cp < e->len);
        (void)start;
    }
    return y;
}

/**
 * @brief The window's lines laid out again, if the document changed.
 */
void re_layout(RE *e)
{
    CTX c;
    int width;
    if (!e->dirty)
        return;
    ZeroMemory(&c, sizeof c);
    c.e = e;
    dpi();
    c.dx = dpix;
    c.dy = dpiy;
    /* (a pixel kept for the caret at a line's end: W32RE, a centred and a
       right-aligned line where 3.1 puts them) */
    width = (e->style & ES_MULTILINE) ? e->fmt.right - e->fmt.left - 1 : 0;
    if (e->targetwidth)
        width = MulDiv(e->targetwidth, dpix, 1440);
    if (width < 1 && (e->style & ES_MULTILINE))
        width = 1;
    e->nlines = 0;
    e->dochigh = lay(&c, 0, e->len, width, 0, &e->lines, &e->nlines, &e->caplines);
    e->docwide = 0;
    {
        int i;
        for (i = 0; i < e->nlines; i++)
            if (e->lines[i].x + e->lines[i].w > e->docwide)
                e->docwide = e->lines[i].x + e->lines[i].w;
    }
    e->dirty = FALSE;
}

/**
 * @brief The line holding cp (the last one for the document's end).
 */
int re_line_of(RE *e, LONG cp)
{
    int lo = 0, hi;
    re_layout(e);
    hi = e->nlines - 1;
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (e->lines[mid].cp <= cp)
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo;
}

/**
 * @brief The x within a line of cp.
 */
static int x_in_line(RE *e, const LINE *l, LONG cp)
{
    CTX c;
    LONG end = doc_parend(e, l->cp), i;
    const PARAFORMAT *p = &e->pfs[e->pf[end]];
    int x = l->x;
    ZeroMemory(&c, sizeof c);
    c.e = e;
    dpi();
    c.dx = dpix;
    c.dy = dpiy;
    for (i = l->cp; i < cp && i < l->cp + l->n; i++)
        x += advance(&c, p, i, x);
    return x;
}

void re_pos_of(RE *e, LONG cp, int *x, int *y)
{
    int k = re_line_of(e, cp);
    const LINE *l = &e->lines[k];
    *x = e->fmt.left + x_in_line(e, l, cp) - e->xoff;
    *y = e->fmt.top + l->y - e->yoff;
}

/**
 * @brief The character nearest a client point (the nearer side of the one
 *        under it).
 */
LONG re_cp_at(RE *e, int x, int y)
{
    CTX c;
    int k, xx;
    const LINE *l;
    LONG i, last, end;
    const PARAFORMAT *p;
    re_layout(e);
    y = y - e->fmt.top + e->yoff;
    for (k = 0; k < e->nlines - 1 && y >= e->lines[k].y + e->lines[k].h; k++)
        ;
    l = &e->lines[k];
    end = doc_parend(e, l->cp);
    p = &e->pfs[e->pf[end]];
    ZeroMemory(&c, sizeof c);
    c.e = e;
    dpi();
    c.dx = dpix;
    c.dy = dpiy;
    x = x - e->fmt.left + e->xoff;
    xx = l->x;
    last = l->cp + l->n;
    if (last > l->cp && e->txt[last - 1] == '\n')
        last -= 2;
    for (i = l->cp; i < last; i++) {
        int a = advance(&c, p, i, xx);
        if (x < xx + a / 2 + (a & 1))
            return i;
        xx += a;
    }
    return last;
}

/* ---- painting ---- */

/**
 * @brief Draws a line's characters from its left at (x0, top).
 */
static void draw_line(RE *e, CTX *c, HDC dc, const LINE *l, int x0, int top, COLORREF bk)
{
    LONG end = doc_parend(e, l->cp), i = l->cp, stop = l->cp + l->n;
    const PARAFORMAT *p = &e->pfs[e->pf[end]];
    int x = l->x;
    SetBkColor(dc, bk);
    SetBkMode(dc, TRANSPARENT);
    if (l->par && p->wNumbering == PFN_BULLET) {
        /* the bullet, at the paragraph's indent, on the line's baseline, in
           the colour of the paragraph's first character */
        FONTC *b = bullet_font(c, l->cp);
        if (b) {
            const CHARFORMATA *f = &e->cfs[e->cf[l->cp]];
            HFONT o = SelectObject(dc, b->font);
            SetTextColor(dc, (f->dwEffects & CFE_AUTOCOLOR) ? GetSysColor(COLOR_WINDOWTEXT) : f->crTextColor);
            TextOutA(dc, x0 + tw_x(c, p->dxStartIndent), top + l->asc - b->asc, "\xB7", 1);
            SelectObject(dc, o);
            free_font(b);
        }
    }
    while (i < stop) {
        WORD cf = e->cf[i];
        const CHARFORMATA *f = &e->cfs[cf];
        FONTC *fc;
        LONG j = i;
        int w = 0, base;
        char ch = e->txt[i];
        if (ch == '\r' || ch == '\n') {
            i++;
            continue;
        }
        if (ch == '\t') {
            x = tab_to(c, p, x);
            i++;
            continue;
        }
        if (ch == ' ' && e->nobjs) {
            REOBJ *o = re_obj_at(e, i);
            if (o) {
                /* an object, on the baseline */
                RECT r;
                r.left = x0 + x;
                r.right = r.left + MulDiv(o->size.cx, c->dx, 2540);
                r.bottom = top + l->asc;
                r.top = r.bottom - MulDiv(o->size.cy, c->dy, 2540);
                re_obj_draw(o, dc, &r);
                x += r.right - r.left;
                i++;
                continue;
            }
        }
        fc = ctx_font(c, cf);
        while (j < stop && e->cf[j] == cf && e->txt[j] != '\t' && e->txt[j] != '\r' && e->txt[j] != '\n' &&
               !(e->nobjs && e->txt[j] == ' ' && re_obj_at(e, j)))
            w += fc->wd[(BYTE)e->txt[j++]];
        SelectObject(dc, fc->font);
        SetTextColor(dc, (f->dwEffects & CFE_AUTOCOLOR) ? GetSysColor(COLOR_WINDOWTEXT) : f->crTextColor);
        base = top + l->asc - fc->asc - MulDiv(f->yOffset, c->dy, 1440);
        TextOutA(dc, x0 + x, base, e->txt + i, (int)(j - i));
        x += w;
        i = j;
    }
}

void re_paint(RE *e, HDC dc, const RECT *clip)
{
    CTX c;
    RECT cl, r;
    HBRUSH b;
    COLORREF bk = e->bksys ? GetSysColor(COLOR_WINDOW) : e->bk;
    HFONT old = SelectObject(dc, GetStockObject(SYSTEM_FONT));
    int k;
    re_layout(e);
    ZeroMemory(&c, sizeof c);
    c.e = e;
    dpi();
    c.dx = dpix;
    c.dy = dpiy;
    GetClientRect(e->h, &cl);
    b = CreateSolidBrush(bk);
    FillRect(dc, clip ? clip : &cl, b);
    DeleteObject(b);
    IntersectClipRect(dc, e->fmt.left, e->fmt.top, e->fmt.right, e->fmt.bottom);
    for (k = 0; k < e->nlines; k++) {
        const LINE *l = &e->lines[k];
        int top = e->fmt.top + l->y - e->yoff;
        if (top + l->h <= e->fmt.top)
            continue;
        if (top >= e->fmt.bottom)
            break;
        draw_line(e, &c, dc, l, e->fmt.left - e->xoff, top, bk);
        /* the selection, inverted */
        if (e->selmin < e->selmax && (e->focus || !e->hidesel) && e->selmax > l->cp &&
            e->selmin < l->cp + l->n) {
            LONG a = e->selmin > l->cp ? e->selmin : l->cp, z = e->selmax < l->cp + l->n ? e->selmax : l->cp + l->n;
            int xa = x_in_line(e, l, a), xz = x_in_line(e, l, z);
            if (z > a && e->txt[z - 1] == '\n')
                xz += re_font(e, e->cf[z - 1])->wd[' '];      /* (the mark shown as a space) */
            SetRect(&r, e->fmt.left - e->xoff + xa, top, e->fmt.left - e->xoff + xz, top + l->h);
            InvertRect(dc, &r);
        }
    }
    SelectObject(dc, old);
}

/* ---- the caret and scrolling ---- */

void re_caret(RE *e)
{
    int x, y, k;
    LONG cp = e->selmin == e->anchor ? e->selmax : e->selmin;     /* (the end that moves) */
    if (!e->focus)
        return;
    k = re_line_of(e, cp);
    re_pos_of(e, cp, &x, &y);
    DestroyCaret();
    CreateCaret(e->h, NULL, 1, e->lines[k].h);
    SetCaretPos(x, y);
    if (e->selmin == e->selmax || !e->hidesel)
        ShowCaret(e->h);
}

/**
 * @brief The scroll bars shown or hidden as the text needs, their ranges
 *        and positions set.
 */
void re_scrollbars(RE *e)
{
    int vis = e->fmt.bottom - e->fmt.top, max;
    re_layout(e);
    if (e->style & WS_VSCROLL) {
        BOOL need = (e->style & ES_DISABLENOSCROLL) || e->dochigh > vis;
        if (need != e->vbar) {
            e->vbar = need;
            ShowScrollBar(e->h, SB_VERT, need);
        }
        max = e->dochigh - vis;
        if (max < 0)
            max = 0;
        if (e->yoff > max)
            e->yoff = max;
        if (need) {
            SetScrollRange(e->h, SB_VERT, 0, max ? max : 1, FALSE);
            SetScrollPos(e->h, SB_VERT, e->yoff, TRUE);
            EnableScrollBar(e->h, SB_VERT, max ? ESB_ENABLE_BOTH : ESB_DISABLE_BOTH);
        }
    }
    if (e->style & WS_HSCROLL) {
        int wv = e->fmt.right - e->fmt.left;
        BOOL need = (e->style & ES_DISABLENOSCROLL) || e->docwide > wv;
        if (need != e->hbar) {
            e->hbar = need;
            ShowScrollBar(e->h, SB_HORZ, need);
        }
        max = e->docwide - wv;
        if (max < 0)
            max = 0;
        if (need) {
            SetScrollRange(e->h, SB_HORZ, 0, max ? max : 1, FALSE);
            SetScrollPos(e->h, SB_HORZ, e->xoff, TRUE);
        }
    }
}

/**
 * @brief Scrolls so that the caret's line and column are in the window.
 */
void re_scroll_to_caret(RE *e)
{
    LONG cp = e->selmin == e->anchor ? e->selmax : e->selmin;
    int k = re_line_of(e, cp), x, y, vis = e->fmt.bottom - e->fmt.top, w = e->fmt.right - e->fmt.left;
    const LINE *l = &e->lines[k];
    BOOL moved = FALSE;
    if (l->y < e->yoff) {
        e->yoff = l->y;
        moved = TRUE;
    } else if (l->y + l->h > e->yoff + vis && (e->style & (ES_MULTILINE))) {
        e->yoff = l->y + l->h - vis;
        if (e->yoff > l->y)
            e->yoff = l->y;
        moved = TRUE;
    }
    re_pos_of(e, cp, &x, &y);
    x -= e->fmt.left;
    if (x < 0) {
        e->xoff += x - w / 3 < -e->xoff ? -e->xoff : x - w / 3;
        moved = TRUE;
    } else if (x >= w) {
        e->xoff += x - w + w / 3;
        moved = TRUE;
    }
    if (e->xoff < 0)
        e->xoff = 0;
    if (moved) {
        InvalidateRect(e->h, NULL, TRUE);
        re_scrollbars(e);
    }
}

void re_invalidate(RE *e)
{
    InvalidateRect(e->h, NULL, TRUE);
}

/* ---- EM_FORMATRANGE ---- */

/**
 * @brief Lays out (and draws, if render) from chrg.cpMin into rc on hdc:
 *        as much as fits; rc.bottom set to the height used.
 * @return the first character that did not fit
 */
LONG re_format_range(RE *e, FORMATRANGE *fr, BOOL render)
{
    CTX c;
    LINE *lines = 0;
    int n = 0, cap = 0, h, k, width, maxh;
    LONG from, to, next;
    FONTC **fonts;
    HDC dc = fr->hdcTarget ? fr->hdcTarget : fr->hdc;
    ZeroMemory(&c, sizeof c);
    c.e = e;
    c.dc = fr->hdc;
    c.dx = GetDeviceCaps(fr->hdc, LOGPIXELSX);
    c.dy = GetDeviceCaps(fr->hdc, LOGPIXELSY);
    fonts = re_alloc(e->ncfs * sizeof *fonts + 4);
    if (!fonts)
        return fr->chrg.cpMin;
    c.fonts = fonts;
    (void)dc;
    from = doc_parstart(e, fr->chrg.cpMin < 0 ? 0 : fr->chrg.cpMin);
    to = fr->chrg.cpMax < 0 || fr->chrg.cpMax > e->len ? e->len : fr->chrg.cpMax;
    width = MulDiv(fr->rc.right - fr->rc.left, c.dx, 1440);
    maxh = MulDiv(fr->rc.bottom - fr->rc.top, c.dy, 1440);
    h = lay(&c, from, to, width, maxh, &lines, &n, &cap);
    /* the lines before cpMin (its paragraph's earlier ones) left out */
    k = 0;
    while (k < n && lines[k].cp + lines[k].n <= fr->chrg.cpMin)
        k++;
    if (k) {
        int dy0 = lines[k < n ? k : n - 1].y;
        h -= dy0;
    }
    next = n ? lines[n - 1].cp + lines[n - 1].n : from;
    if (next > to)
        next = to;
    if (render) {
        int i, x0 = MulDiv(fr->rc.left, c.dx, 1440), y0 = MulDiv(fr->rc.top, c.dy, 1440);
        int base = k < n ? lines[k].y : 0;
        HFONT old = SelectObject(fr->hdc, GetStockObject(SYSTEM_FONT));
        for (i = k; i < n; i++)
            draw_line(e, &c, fr->hdc, &lines[i], x0, y0 + lines[i].y - base, GetSysColor(COLOR_WINDOW));
        SelectObject(fr->hdc, old);
    }
    fr->rc.bottom = fr->rc.top + MulDiv(h, 1440, c.dy);
    for (k = 0; k < e->ncfs; k++)
        free_font(fonts[k]);
    re_free(fonts);
    re_free(lines);
    return next;
}
