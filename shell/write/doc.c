/*
 * doc.c - w16 Write: the document in memory.
 *
 * Text is one gap buffer of bytes, paragraphs ending in CR LF. Character
 * properties are runs {cpLim, atom}; paragraph properties are one entry
 * per paragraph {cpLim, atom}, the last being Write's end paragraph whose
 * cpLim is cpMac + 2 (the file's last PAP FOD reaches fcMac + 2, WR1).
 * An atom is an interned property byte string exactly as an FPROP
 * stores it (docs/wri-format.md), so saving writes what was read and
 * equal properties compare as equal numbers.
 *
 * No fixed limits (ZOI): every table is a huge growable block.
 */
#include "write.h"

DOC g_doc;

typedef struct {
    DWORD lim;
    DWORD atom;
} ENT;                                  /* 8 bytes: never straddles 64K */

/* ---- tables of ENT ---- */

static void ent_get(HMEM *m, DWORD i, ENT *e)
{
    *e = *(ENT FAR *)hm_ptr(m, i << 3);
}

static void ent_put(HMEM *m, DWORD i, const ENT *e)
{
    *(ENT FAR *)hm_ptr(m, i << 3) = *e;
}

static BOOL ent_insert(HMEM *m, DWORD *n, DWORD i, const ENT *e)
{
    if ((*n + 1) << 3 > m->size) {
        DWORD sz = m->size + (m->size >> 1) + 64;
        if (!hm_resize(m, sz))
            return FALSE;
    }
    hm_move(m, (i + 1) << 3, i << 3, (*n - i) << 3);
    ent_put(m, i, e);
    (*n)++;
    return TRUE;
}

/* room for k more entries, so that the inserts after it cannot fail */
static BOOL ent_reserve(HMEM *m, DWORD n, DWORD k)
{
    DWORD need = (n + k) << 3;
    if (need > m->size && !hm_resize(m, need + (m->size >> 1) + 64))
        return FALSE;
    return TRUE;
}

static void ent_remove(HMEM *m, DWORD *n, DWORD i, DWORD k)
{
    hm_move(m, i << 3, (i + k) << 3, (*n - i - k) << 3);
    *n -= k;
}

/* first entry whose lim > cp (n if none) */
static DWORD ent_find(HMEM *m, DWORD n, DWORD cp)
{
    DWORD lo = 0, hi = n;
    while (lo < hi) {
        DWORD mid = (lo + hi) >> 1;
        ENT e;
        ent_get(m, mid, &e);
        if (e.lim > cp)
            hi = mid;
        else
            lo = mid + 1;
    }
    return lo;
}

/* ---- atoms ---- */

ATOM32 atom_intern(DOC *d, const BYTE FAR *b, WORD len)
{
    DWORD i, off;
    BYTE tmp[CHP_MAX + 1];
    for (i = 0; i < d->natoms; i++) {
        off = *(DWORD FAR *)hm_ptr(&d->atoms, i << 2);
        hm_get(&d->pool, off, tmp, 1);
        if (tmp[0] != len)
            continue;
        hm_get(&d->pool, off + 1, tmp, len);
        if (!m_cmp(tmp, b, len))
            return i;
    }
    if ((d->natoms + 1) << 2 > d->atoms.size && !hm_resize(&d->atoms, d->atoms.size * 2 + 64))
        return 0;
    if (d->poolLen + len + 1 > d->pool.size && !hm_resize(&d->pool, d->pool.size * 2 + len + 256))
        return 0;
    *(DWORD FAR *)hm_ptr(&d->atoms, d->natoms << 2) = d->poolLen;
    tmp[0] = (BYTE)len;
    hm_put(&d->pool, d->poolLen, tmp, 1);
    hm_put(&d->pool, d->poolLen + 1, b, len);
    d->poolLen += len + 1;
    return d->natoms++;
}

WORD atom_get(DOC *d, ATOM32 a, BYTE FAR *b)
{
    DWORD off;
    BYTE n;
    if (a >= d->natoms)
        return 0;
    off = *(DWORD FAR *)hm_ptr(&d->atoms, a << 2);
    hm_get(&d->pool, off, &n, 1);
    hm_get(&d->pool, off + 1, b, n);
    return n;
}

/* ---- character properties ----
 * Bytes (observed, WR3): 0: 1 after Regular (and in new documents), 0
 * once any formatting was applied; 1: bit 0 bold, bit 1 italic, bits 2-7
 * font code (low 6 bits); 2: size in half points; 3: bit 0 underline;
 * 4: bits 0-2 font code bits 6-8 (UNVERIFIED: no document seen with more
 * than 64 fonts); 5: vertical position, signed half points (> 0 super).
 * The FPROP keeps bytes up to the last one that differs from the default
 * {1, 0, 24, 0, 0, 0}. */

static const BYTE chp_def[6] = { 1, 0, 24, 0, 0, 0 };

void chp_default(CHPX *c)
{
    c->ftc = 0;
    c->hps = 24;
    c->bold = c->italic = c->underline = 0;
    c->hpsPos = 0;
    c->b0 = 1;
    c->special = 0;
}

void chp_decode(DOC *d, ATOM32 a, CHPX *c)
{
    BYTE b[CHP_MAX + 1];
    WORD n = atom_get(d, a, b);
    for (; n < 6; n++)
        b[n] = chp_def[n];
    c->b0 = b[0];
    c->bold = b[1] & 1;
    c->italic = (b[1] >> 1) & 1;
    c->ftc = (b[1] >> 2) | ((WORD)(b[4] & 7) << 6);
    c->hps = b[2];
    c->underline = b[3] & 1;
    c->special = (b[3] >> 6) & 1;
    c->hpsPos = (signed char)b[5];
}

ATOM32 chp_atom(DOC *d, const CHPX *c)
{
    BYTE b[6];
    int n;
    b[0] = c->b0;
    b[1] = (BYTE)((c->bold ? 1 : 0) | (c->italic ? 2 : 0) | ((c->ftc & 0x3F) << 2));
    b[2] = c->hps;
    b[3] = (BYTE)((c->underline ? 1 : 0) | (c->special ? 0x40 : 0));
    b[4] = (BYTE)((c->ftc >> 6) & 7);
    b[5] = (BYTE)c->hpsPos;
    for (n = 6; n > 0 && b[n - 1] == chp_def[n - 1]; n--)
        ;
    return atom_intern(d, b, (WORD)n);
}

/* ---- paragraph properties ----
 * The layout and the default {61, 0, 30, 0, ..., 240 at 10} are from the
 * Windows 3.1 SDK (Programmer's Reference vol. 4, ch. 8 "Write File
 * Format", 8.3.1): 1: alignment; 4-5 right indent, 6-7 left indent, 8-9
 * first line (relative to the left indent), 10-11 line spacing, twips;
 * 16: bit 0 footer, bits 1-2 header/footer paragraph, bit 3 print on the
 * first page, bit 4 picture; 22 on: tab stops {dxa, jc (3 decimal), 0}.
 * Observed (WR3-WR5): byte 0 is 60 (3Ch) once any paragraph format other
 * than Normal was applied, so such a paragraph stores at least that byte
 * (Left on a centered paragraph: cch 1, "3C"); Normal gives the default
 * (61, nothing stored). The FPROP keeps bytes up to the last that differs
 * from the default; with tab stops, up to and including an empty stop
 * after the last one (WR4). */

static const BYTE pap_def[PAP_TABS] = {
    0x3D, 0, 30, 0, 0, 0, 0, 0, 0, 0, 240, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

void pap_default(PAPX *p)
{
    m_set(p, 0, sizeof *p);
    p->b0 = 0x3D;
    p->dyaLine = 240;
}

void pap_decode(DOC *d, ATOM32 a, PAPX *p)
{
    BYTE b[CHP_MAX + 1 + PAP_LEN];
    WORD n = atom_get(d, a, b), i;
    for (i = n; i < PAP_TABS; i++)
        b[i] = pap_def[i];
    for (i = n > PAP_TABS ? n : PAP_TABS; i < PAP_LEN; i++)
        b[i] = 0;
    p->b0 = b[0];
    p->jc = b[1] & 3;
    p->dxaRight = *(int *)(b + 4);
    p->dxaLeft = *(int *)(b + 6);
    p->dxaLeft1 = *(int *)(b + 8);
    p->dyaLine = *(int *)(b + 10);
    p->rhc = b[16];
    p->fGraphics = (b[16] & 0x10) != 0;
    for (i = 0; i < NTABS; i++) {
        int dxa = *(int *)(b + PAP_TABS + 4 * i);
        if (!dxa)
            break;
        p->tab[i].dxa = dxa;
        p->tab[i].jc = b[PAP_TABS + 4 * i + 2];
    }
    p->ntabs = i;
}

ATOM32 pap_atom(DOC *d, const PAPX *p)
{
    BYTE b[PAP_LEN];
    int n, i;
    m_cpy(b, pap_def, PAP_TABS);
    m_set(b + PAP_TABS, 0, PAP_LEN - PAP_TABS);
    b[0] = p->b0;
    b[1] = p->jc;
    *(int *)(b + 4) = p->dxaRight;
    *(int *)(b + 6) = p->dxaLeft;
    *(int *)(b + 8) = p->dxaLeft1;
    *(int *)(b + 10) = p->dyaLine;
    b[16] = p->rhc;
    for (i = 0; i < p->ntabs; i++) {
        *(int *)(b + PAP_TABS + 4 * i) = p->tab[i].dxa;
        b[PAP_TABS + 4 * i + 2] = p->tab[i].jc;
    }
    if (p->ntabs) {
        n = PAP_TABS + 4 * (p->ntabs + 1);
        if (n > PAP_LEN)
            n = PAP_LEN;
    } else {
        for (n = PAP_TABS; n > 0 && b[n - 1] == pap_def[n - 1]; n--)
            ;
    }
    return atom_intern(d, b, (WORD)n);
}

/* ---- section ----
 * SEP bytes after cch (observed, WR4, README.WRI): 0-1: 0, 2; then words
 * yaMac, xaMac, pgnFirst, yaTop, dyaText, xaLeft, dxaText; 0, 1 (bytes);
 * yaHeader, yaFooter; then 720, 0, 1080, 10440 (constant in every file
 * seen; meaning UNVERIFIED); zeros to cch 102. */

/* the first page number FFFFh means "1" (SDK ch. 8, 8.3.3: "reserved;
   must be FFFFh"; WR13: a new document's SEP has it); Page Layout
   stores the number typed (WR4: 2) */
static const WORD sep_template[] = {
    0x0200, 15840, 12240, 0xFFFF, 1440, 12960, 1800, 8640, 0x0100, 1080, 14760,
    720, 0, 1080, 10440
};

void sep_decode(DOC *d, SEPX *s)
{
    const BYTE *b = d->sep + 1;
    WORD v[15];
    int i;
    for (i = 0; i < 15; i++)
        v[i] = (d->hasSep && d->sep[0] >= 2 * i + 2) ? *(WORD *)(b + 2 * i) : sep_template[i];
    s->yaMac = v[1];
    s->xaMac = v[2];
    s->pgnFirst = v[3] == 0xFFFF ? 1 : v[3];
    s->pgnRaw = v[3];
    s->yaTop = v[4];
    s->dyaText = v[5];
    s->xaLeft = v[6];
    s->dxaText = v[7];
    s->yaHeader = v[9];
    s->yaFooter = v[10];
}

void sep_encode(DOC *d, const SEPX *s)
{
    WORD *w = (WORD *)(d->sep + 1);
    int i;
    if (!d->hasSep) {
        m_set(d->sep, 0, sizeof d->sep);
        d->sep[0] = 102;
        for (i = 0; i < 15; i++)
            w[i] = sep_template[i];
        d->hasSep = TRUE;
        d->sedFn = 1;
    }
    w[1] = s->yaMac;
    w[2] = s->xaMac;
    w[3] = s->pgnRaw;
    w[4] = s->yaTop;
    w[5] = s->dyaText;
    w[6] = s->xaLeft;
    w[7] = s->dxaText;
    w[9] = s->yaHeader;
    w[10] = s->yaFooter;
}

/* ---- fonts ---- */

FFN FAR *font_get(DOC *d, WORD ftc)
{
    static FFN f;
    if (ftc < d->nfonts) {
        hm_get(&d->fonts, (DWORD)ftc * sizeof(FFN), &f, sizeof f);
    } else {
        /* a document without a font table (Write 2.x's, e.g. PRACTICE.WRI):
           font codes name families; 0 shows fixed pitch, 1 as sans serif
           (observed on 3.1; other codes UNVERIFIED) */
        f.name[0] = 0;
        f.ffid = ftc == 0 ? FF_MODERN : ftc == 1 ? FF_SWISS : FF_ROMAN;
    }
    return &f;
}

WORD font_code(DOC *d, const char FAR *name, BYTE ffid)
{
    FFN f;
    DWORD i;
    for (i = 0; i < d->nfonts; i++) {
        hm_get(&d->fonts, i * sizeof(FFN), &f, sizeof f);
        if (!s_icmp(f.name, name))
            return (WORD)i;
    }
    if ((d->nfonts + 1) * sizeof(FFN) > d->fonts.size &&
        !hm_resize(&d->fonts, d->fonts.size * 2 + 8 * sizeof(FFN)))
        return 0;
    s_cpy(f.name, name, sizeof f.name);
    f.ffid = ffid;
    hm_put(&d->fonts, d->nfonts * sizeof(FFN), &f, sizeof f);
    d->hasFfntb = TRUE;
    return (WORD)d->nfonts++;
}

/* ---- the document ---- */

void doc_free(DOC *d)
{
    hm_free(&d->text);
    hm_free(&d->runs);
    hm_free(&d->paras);
    hm_free(&d->atoms);
    hm_free(&d->pool);
    hm_free(&d->fonts);
    hm_free(&d->pgtb);
    m_set(d, 0, sizeof *d);
}

static BOOL hm_copy(HMEM *d, const HMEM *s)
{
    d->h = NULL;
    d->p = NULL;
    d->size = 0;
    if (!s->h)
        return TRUE;
    if (!hm_resize(d, s->size))
        return FALSE;
    {
        DWORD o;
        for (o = 0; o < s->size;) {
            WORD k = hm_span(o, s->size - o);
            m_cpy(hm_ptr(d, o), hm_ptr(s, o), k);
            o += k;
        }
    }
    return TRUE;
}

/* a copy of the whole document (Undo keeps one) */
BOOL doc_copy(DOC *d, const DOC *s)
{
    *d = *s;
    /* none of s's blocks in d: a copy that fails half way frees only its
       own (hm_copy clears each as it starts) */
    d->text.h = d->runs.h = d->paras.h = d->atoms.h = d->pool.h = d->fonts.h = d->pgtb.h = NULL;
    if (hm_copy(&d->text, &s->text) && hm_copy(&d->runs, &s->runs) &&
        hm_copy(&d->paras, &s->paras) && hm_copy(&d->atoms, &s->atoms) &&
        hm_copy(&d->pool, &s->pool) && hm_copy(&d->fonts, &s->fonts) &&
        hm_copy(&d->pgtb, &s->pgtb))
        return TRUE;
    doc_free(d);
    return FALSE;
}

/* an empty document: the end paragraph only, the default properties */
void doc_init(DOC *d)
{
    ENT e;
    doc_free(d);
    d->ident = 0xBE31;
    hm_resize(&d->text, 1024);
    d->gapLen = 1024;
    hm_resize(&d->runs, 256);
    hm_resize(&d->paras, 256);
    hm_resize(&d->atoms, 256);
    hm_resize(&d->pool, 1024);
    hm_resize(&d->fonts, 8 * sizeof(FFN));
    hm_resize(&d->pgtb, 64);
    atom_intern(d, (const BYTE FAR *)"", 0);    /* atom 0: the default */
    e.lim = 2;
    e.atom = 0;
    ent_insert(&d->paras, &d->nparas, 0, &e);
}

/* a new document: one font, Arial (FF_SWISS), and 10-point text
   (observed: a new document's first run is {1, 0, 20}, WR1). */
void doc_new(DOC *d)
{
    CHPX c;
    char face[LF_FACESIZE + 1];
    BYTE ffid;
    doc_init(d);
    printer_font(face, &ffid);          /* Arial, or the printer's (WR29) */
    font_code(d, face, ffid);
    chp_default(&c);
    c.hps = 20;
    d->chpNew = chp_atom(d, &c);
    d->dirty = FALSE;
}

static void gap_to(DOC *d, DWORD cp)
{
    if (cp < d->gap)
        hm_move(&d->text, cp + d->gapLen, cp, d->gap - cp);
    else if (cp > d->gap)
        hm_move(&d->text, d->gap, d->gap + d->gapLen, cp - d->gap);
    d->gap = cp;
}

BYTE doc_ch(DOC *d, DWORD cp)
{
    if (cp >= d->gap)
        cp += d->gapLen;
    return *hm_ptr(&d->text, cp);
}

DWORD doc_get(DOC *d, DWORD cp, char FAR *buf, DWORD n)
{
    DWORD k = 0;
    if (cp > d->cpMac)
        return 0;
    if (n > d->cpMac - cp)
        n = d->cpMac - cp;
    if (cp < d->gap) {
        k = d->gap - cp;
        if (k > n)
            k = n;
        hm_get(&d->text, cp, buf, k);
    }
    if (k < n)
        hm_get(&d->text, cp + k + d->gapLen, buf + (WORD)k, n - k);
    return n;
}

void run_get(DOC *d, DWORD i, DWORD *cpLim, ATOM32 *a)
{
    ENT e;
    ent_get(&d->runs, i, &e);
    *cpLim = e.lim;
    *a = e.atom;
}

/* the run holding cp: its index, bounds and atom. At cpMac (and in an
   empty document) the last run, or the default if none. */
DWORD run_at(DOC *d, DWORD cp, DWORD *cpFirst, DWORD *cpLim, ATOM32 *a)
{
    DWORD i = ent_find(&d->runs, d->nruns, cp);
    ENT e;
    if (d->nruns == 0) {
        *cpFirst = *cpLim = 0;
        *a = d->chpNew;
        return 0;
    }
    if (i >= d->nruns)
        i = d->nruns - 1;
    ent_get(&d->runs, i, &e);
    *cpLim = e.lim;
    *a = e.atom;
    if (i) {
        ent_get(&d->runs, i - 1, &e);
        *cpFirst = e.lim;
    } else {
        *cpFirst = 0;
    }
    return i;
}

void para_get(DOC *d, DWORD i, DWORD *cpFirst, DWORD *cpLim, ATOM32 *a)
{
    ENT e;
    ent_get(&d->paras, i, &e);
    *cpLim = e.lim;
    *a = e.atom;
    if (i) {
        ent_get(&d->paras, i - 1, &e);
        *cpFirst = e.lim;
    } else {
        *cpFirst = 0;
    }
}

DWORD para_at(DOC *d, DWORD cp, DWORD *cpFirst, DWORD *cpLim, ATOM32 *a)
{
    DWORD i = ent_find(&d->paras, d->nparas, cp);
    if (i >= d->nparas)
        i = d->nparas - 1;
    para_get(d, i, cpFirst, cpLim, a);
    return i;
}

void para_set(DOC *d, DWORD i, ATOM32 a)
{
    ENT e;
    ent_get(&d->paras, i, &e);
    e.atom = a;
    ent_put(&d->paras, i, &e);
    d->dirty = TRUE;
}

/* merge run i with run i + 1 where both have the same atom */
static void run_merge(DOC *d, DWORD i)
{
    ENT a, b;
    if (i + 1 >= d->nruns)
        return;
    ent_get(&d->runs, i, &a);
    ent_get(&d->runs, i + 1, &b);
    if (a.atom == b.atom) {
        a.lim = b.lim;
        ent_put(&d->runs, i, &a);
        ent_remove(&d->runs, &d->nruns, i + 1, 1);
    }
}

/* make cp a run boundary */
static BOOL run_split(DOC *d, DWORD cp)
{
    DWORD first, lim, i;
    ATOM32 a;
    ENT e;
    if (cp == 0 || cp >= d->cpMac)
        return TRUE;
    i = run_at(d, cp, &first, &lim, &a);
    if (first == cp)
        return TRUE;
    e.lim = cp;
    e.atom = a;
    return ent_insert(&d->runs, &d->nruns, i, &e);
}

/* set while inserting picture data: its bytes make no paragraphs */
static BOOL noSplit;
static DWORD forcePara;                 /* 1 + the paragraph to extend */

BOOL doc_insert(DOC *d, DWORD cp, const char FAR *s, DWORD n, ATOM32 chp)
{
    DWORD i, k, first, lim, pi;
    ATOM32 pa;
    ENT e;
    if (!n)
        return TRUE;
    /* the tables' room first: once the text is in, nothing may fail (a
       run split and a new run; a paragraph per mark inserted) */
    k = 0;
    if (!noSplit)
        for (i = 0; i < n; i++)
            if (s[(WORD)i] == 12 || (s[(WORD)i] == '\r' && i + 1 < n && s[(WORD)i + 1] == '\n'))
                k++;
    if (!ent_reserve(&d->runs, d->nruns, 2) || !ent_reserve(&d->paras, d->nparas, k))
        return FALSE;
    /* text */
    if (d->gapLen < n) {
        DWORD grow = n + (d->cpMac >> 1) + 1024, tail = d->cpMac - d->gap;
        DWORD old = d->text.size;
        if (!hm_resize(&d->text, old + grow))
            return FALSE;
        hm_move(&d->text, d->gap + d->gapLen + grow, d->gap + d->gapLen, tail);
        d->gapLen += grow;
    }
    gap_to(d, cp);
    hm_put(&d->text, cp, s, n);
    d->gap += n;
    d->gapLen -= n;
    /* character runs: make cp a boundary, then extend the run before
       or after when its properties are chp, else a new run */
    if (d->nruns == 0) {
        e.lim = n;
        e.atom = chp;
        ent_insert(&d->runs, &d->nruns, 0, &e);
    } else {
        ENT p;
        if (!run_split(d, cp))
            return FALSE;
        i = ent_find(&d->runs, d->nruns, cp);
        if (i > 0 && (ent_get(&d->runs, i - 1, &p), p.atom == chp)) {
            i--;
        } else if (i < d->nruns && (ent_get(&d->runs, i, &p), p.atom == chp)) {
            /* run i starts at cp */
        } else {
            e.lim = cp;                 /* + n below */
            e.atom = chp;
            if (!ent_insert(&d->runs, &d->nruns, i, &e))
                return FALSE;
        }
        for (k = i; k < d->nruns; k++) {
            ent_get(&d->runs, k, &e);
            e.lim += n;
            ent_put(&d->runs, k, &e);
        }
        /* the split may have left equal neighbours */
        run_merge(d, i);
        if (i > 0)
            run_merge(d, i - 1);
    }
    /* paragraphs: shift, then split at each CR LF inserted */
    if (forcePara) {
        pi = forcePara - 1;
        para_get(d, pi, &first, &lim, &pa);
    } else {
        pi = para_at(d, cp, &first, &lim, &pa);
    }
    for (k = pi; k < d->nparas; k++) {
        ent_get(&d->paras, k, &e);
        e.lim += n;
        ent_put(&d->paras, k, &e);
    }
    for (k = 0; k < n && !noSplit; k++) {
        /* paragraphs end with CR LF, or with a page break (character 12:
           WR21, the paragraph's fcLim right after it) */
        if ((k + 1 < n && s[(WORD)k] == '\r' && s[(WORD)k + 1] == '\n') || s[(WORD)k] == 12) {
            if (s[(WORD)k] != 12)
                k++;
            e.lim = cp + k + 1;
            e.atom = pa;
            if (!ent_insert(&d->paras, &d->nparas, pi, &e))
                return FALSE;
            pi++;
        }
    }
    d->cpMac += n;
    d->dirty = TRUE;
    return TRUE;
}

static DWORD map_cp(DWORD x, DWORD cp, DWORD n)
{
    if (x <= cp)
        return x;
    if (x >= cp + n)
        return x - n;
    return cp;
}

/* the runs' limits mapped past a deletion of n at cp (n 0: as they are),
   the emptied runs dropped and equal neighbours merged, in one pass */
static void runs_compact(DOC *d, DWORD cp, DWORD n)
{
    DWORD i, j = 0, prev = 0;
    ENT e, last;
    for (i = 0; i < d->nruns; i++) {
        ent_get(&d->runs, i, &e);
        e.lim = map_cp(e.lim, cp, n);
        if (e.lim == prev)
            continue;
        prev = e.lim;
        if (j && last.atom == e.atom) {
            last.lim = e.lim;
            ent_put(&d->runs, j - 1, &last);
        } else {
            ent_put(&d->runs, j++, &e);
            last = e;
        }
    }
    d->nruns = j;
}

BOOL doc_delete(DOC *d, DWORD cp, DWORD n)
{
    DWORD i, j;
    ENT e;
    if (!n)
        return TRUE;
    gap_to(d, cp);
    d->gapLen += n;
    if (n == d->cpMac && d->nruns) {    /* typing goes on in these */
        ent_get(&d->runs, 0, &e);
        d->chpNew = e.atom;
    }
    runs_compact(d, cp, n);
    /* paragraphs: one whose mark was deleted joins the next; the end
       paragraph stays (one pass) */
    for (i = j = 0; i < d->nparas; i++) {
        ent_get(&d->paras, i, &e);
        if (i + 1 < d->nparas && e.lim - 1 >= cp && e.lim - 1 < cp + n)
            continue;
        e.lim = map_cp(e.lim, cp, n);
        ent_put(&d->paras, j++, &e);
    }
    d->nparas = j;
    d->cpMac -= n;
    d->dirty = TRUE;
    return TRUE;
}

/* apply fn to the character properties of [cp, cpLim) */
BOOL doc_set_chp(DOC *d, DWORD cp, DWORD cpLim, ATOM32 (*fn)(DOC *, ATOM32, WORD), WORD arg)
{
    DWORD i, first, lim;
    ATOM32 a;
    ENT e;
    if (cp >= cpLim)
        return TRUE;
    if (!run_split(d, cp) || !run_split(d, cpLim))
        return FALSE;
    i = run_at(d, cp, &first, &lim, &a);
    for (; i < d->nruns; i++) {
        ent_get(&d->runs, i, &e);
        e.atom = fn(d, e.atom, arg);
        ent_put(&d->runs, i, &e);
        if (e.lim >= cpLim)
            break;
    }
    runs_compact(d, 0, 0);
    d->dirty = TRUE;
    return TRUE;
}

/* Formatting Write's last paragraph gives it a paragraph mark first
   (WR3, WR4, WR5): CR LF at the end of the text, even when that
   paragraph is empty (the caret stays before it, so what is typed next
   goes into the formatted paragraph); the end paragraph keeps the same
   properties. The mark has the properties typing would have there
   (chp; WR8: the size just chosen with Enlarge, not the last
   character's). */
BOOL doc_terminate_last(DOC *d, ATOM32 chp)
{
    return doc_insert(d, d->cpMac, "\r\n", 2, chp);
}

/* A paragraph of its own at cp (a paragraph start), with properties pap:
   for pictures, whose bytes are no text (no CR LF ends them) */
BOOL doc_insert_para(DOC *d, DWORD cp, const char FAR *s, DWORD n, ATOM32 chp, ATOM32 pap)
{
    ENT e;
    DWORD pi, pf, pl;
    ATOM32 a;
    BOOL ok;
    pi = para_at(d, cp, &pf, &pl, &a);
    if (!ent_reserve(&d->paras, d->nparas, 1))
        return FALSE;
    noSplit = TRUE;
    ok = doc_insert(d, cp, s, n, chp);
    noSplit = FALSE;
    if (!ok)
        return FALSE;
    e.lim = cp + n;
    e.atom = pap;
    return ent_insert(&d->paras, &d->nparas, pi, &e);
}

/* more bytes for the picture paragraph that holds cp - 1 */
BOOL doc_append_para(DOC *d, DWORD cp, const char FAR *s, DWORD n, ATOM32 chp)
{
    BOOL ok;
    DWORD pf, pl;
    ATOM32 pa;
    noSplit = TRUE;
    forcePara = para_at(d, cp ? cp - 1 : 0, &pf, &pl, &pa) + 1;
    ok = doc_insert(d, cp, s, n, chp);
    forcePara = 0;
    noSplit = FALSE;
    return ok;
}

/* overwrite n bytes at cp (a picture's header fields: Move and Size
   Picture), the text's length and properties unchanged */
void doc_put(DOC *d, DWORD cp, const void FAR *s, DWORD n)
{
    const BYTE FAR *b = (const BYTE FAR *)s;
    DWORD i;
    for (i = 0; i < n && cp + i < d->cpMac; i++) {
        DWORD c = cp + i;
        hm_put(&d->text, c < d->gap ? c : c + d->gapLen, b + (WORD)i, 1);
    }
}

/* ---- pictures left out (Save As 3.0 Write, Text, Word for DOS: WR35) ---- */

BOOL doc_has_pictures(DOC *d)
{
    DWORD i, f, l;
    ATOM32 a;
    PAPX p;
    for (i = 0; i < d->nparas; i++) {
        para_get(d, i, &f, &l, &a);
        pap_decode(d, a, &p);
        if (p.fGraphics && l <= d->cpMac)
            return TRUE;
    }
    return FALSE;
}

/* every picture paragraph is left out (WR35: a picture between two
   paragraphs saved as 3.0 Write or as text leaves just them) */
void doc_strip_pictures(DOC *d)
{
    DWORD i, f, l;
    ATOM32 a;
    PAPX p;
    for (i = d->nparas; i-- > 0;) {
        para_get(d, i, &f, &l, &a);
        pap_decode(d, a, &p);
        if (p.fGraphics && l <= d->cpMac)
            doc_delete(d, f, l - f);
    }
    d->ident = 0xBE31;
}
