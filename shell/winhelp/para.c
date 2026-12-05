/*
 * para.c - w16 Windows Help: walking a display link's items (para.h).
 *
 * LinkData1 of a text record (20h) or table (23h): compressed TopicSize
 * and TopicLength; for a table its column count, table type (0 and 2
 * variable width, with a minimum width), and each column's gap and width;
 * then paragraph info (for a table cell first its column, a word and a
 * byte); then commands. Paragraph info: two bytes, a word, the flags
 * word, and what the flags say follows: a compressed long (1), spacing
 * above (2), below (4), between lines (8), left (10h), right (20h) and
 * first-line (40h) indents, border (100h: a flags byte and a width word),
 * tabs (200h: a count, then each position, 4000h set: a type follows);
 * 400h right-aligned, 800h centred. Values in half points (3.x fonts).
 *
 * A damaged link may say anything: nothing is read past LinkData1's end
 * (a command cut short ends the link).
 */
#include "para.h"

/* n more bytes of LinkData1 from p */
static BOOL fits(HLPITER FAR *it, LPCB p, DWORD n)
{
    return p <= it->e1 && (DWORD)(it->e1 - p) >= n;
}

static BOOL room(HLPITER FAR *it, DWORD n)
{
    return fits(it, it->d1, n);
}

/* a compressed word or long at p, all its bytes within LinkData1 (its
   first byte says whether it takes one or two, two or four) */
static BOOL cword(HLPITER FAR *it, LPCB p)
{
    return fits(it, p, 1) && (!(p[0] & 1) || fits(it, p, 2));
}

static BOOL clong(HLPITER FAR *it, LPCB p)
{
    return fits(it, p, 2) && (!(p[0] & 1) || fits(it, p, 4));
}

BOOL para_begin(HLPITER FAR *it, BYTE type, LPCB d1, DWORD n1, LPCB d2, DWORD n2)
{
    LPCB p = d1;
    it->type = type;
    it->d1 = d1;
    it->e1 = d1 + n1;
    it->d2 = d2;
    it->e2 = d2 + n2;
    it->done = FALSE;
    it->inpara = FALSE;
    it->pending = FALSE;
    it->table.ncols = 0;
    if (n1 < 4 || !clong(it, p))
        return FALSE;
    it->topicsize = hlp_culong(&p);
    it->topiclength = 0;
    if (type == 0x20 || type == 0x23) {
        if (!cword(it, p))
            return FALSE;
        it->topiclength = hlp_cuword(&p);
    }
    if (type == 0x23) {
        WORD i, ncols;
        if (!fits(it, p, 4))
            return FALSE;
        ncols = *p++;
        it->table.tabletype = *p++;
        it->table.minwidth = 0;
        if (it->table.tabletype == 0 || it->table.tabletype == 2) {
            it->table.minwidth = (short)hlp_rw(p);
            p += 2;
        }
        if (!fits(it, p, (DWORD)ncols * 4))
            return FALSE;
        it->table.ncols = (BYTE)ncols;
        for (i = 0; i < ncols; i++) {
            short g = (short)hlp_rw(p), w = (short)hlp_rw(p + 2);
            p += 4;
            if (i < HLP_MAXCOLS) {
                it->table.gap[i] = g;
                it->table.width[i] = w;
            }
        }
        if (it->table.ncols > HLP_MAXCOLS)
            it->table.ncols = HLP_MAXCOLS;
    }
    it->d1 = p;
    return TRUE;
}

static BOOL read_para(HLPITER FAR *it)
{
    LPCB p = it->d1;
    HLPPARA FAR *a = &it->para;
    WORD bits;
    a->column = 0;
    if (it->type == 0x23) {
        if (!room(it, 2))
            return FALSE;
        a->column = (short)hlp_rw(p);
        p += 2;
        if (a->column == -1) {
            it->d1 = p;
            return FALSE;
        }
        p += 3;
    }
    if (!fits(it, p, 6))
        return FALSE;
    p += 4;                     /* two bytes and a word, unused here */
    bits = hlp_rw(p);
    p += 2;
    a->bits = bits;
    a->above = a->below = a->lines = 0;
    a->left = a->right = a->first = 0;
    a->border = 0;
    a->borderwidth = 0;
    a->ntabs = 0;
    if (bits & 0x0001) {
        if (!clong(it, p))
            return FALSE;
        hlp_cslong(&p);
    }
    {
        /* spacing and indents: a compressed word each */
        static const WORD flag[6] = { 0x0002, 0x0004, 0x0008, 0x0010, 0x0020, 0x0040 };
        short FAR *field[6];
        int k;
        field[0] = &a->above;
        field[1] = &a->below;
        field[2] = &a->lines;
        field[3] = &a->left;
        field[4] = &a->right;
        field[5] = &a->first;
        for (k = 0; k < 6; k++)
            if (bits & flag[k]) {
                if (!cword(it, p))
                    return FALSE;
                *field[k] = hlp_csword(&p);
            }
    }
    if (bits & 0x0100) {
        if (!fits(it, p, 3))
            return FALSE;
        a->border = *p++;
        a->borderwidth = (short)hlp_rw(p);
        p += 2;
    }
    if (bits & 0x0200) {
        short n, i;
        if (!cword(it, p))
            return FALSE;
        n = hlp_csword(&p);
        for (i = 0; i < n; i++) {
            WORD t, ty = 0;
            if (!cword(it, p))
                return FALSE;
            t = hlp_cuword(&p);
            if (t & 0x4000) {
                if (!cword(it, p))
                    return FALSE;
                ty = hlp_cuword(&p);
            }
            if (a->ntabs < HLP_MAXTABS) {
                a->tab[a->ntabs] = t & 0x3FFF;
                a->tabtype[a->ntabs] = (BYTE)ty;
                a->ntabs++;
            }
        }
    }
    it->d1 = p;
    return TRUE;
}

/* the next text piece (NUL-terminated in LinkData2) */
static void piece(HLPITER FAR *it)
{
    LPCB s = it->d2;
    while (s < it->e2 && *s)
        s++;
    it->text = (const char FAR *)it->d2;
    it->len = (WORD)(s - it->d2);
    it->d2 = s < it->e2 ? s + 1 : s;
}

/* a NUL-terminated string at q ending before e: its length, else -1 */
static int str_in(LPCB q, LPCB e)
{
    LPCB s;
    for (s = q; s < e; s++)
        if (!*s)
            return (int)(s - q);
    return -1;
}

int para_next(HLPITER FAR *it)
{
    BYTE c;
    LPCB p;
    for (;;) {
        if (it->done)
            return PI_END;
        if (!it->inpara) {
            if (!read_para(it)) {
                it->done = TRUE;
                return PI_END;
            }
            it->inpara = TRUE;
            it->pending = TRUE;
            return PI_PARA;
        }
        if (it->pending) {
            it->pending = FALSE;
            piece(it);
            if (it->len)
                return PI_TEXT;
        }
        if (!room(it, 1)) {
            it->done = TRUE;
            return PI_END;
        }
        p = it->d1;
        c = *p++;
        it->code = c;
        it->pending = TRUE;
        switch (c) {
        case 0xFF:
            it->d1 = p;
            it->pending = FALSE;
            if (it->type == 0x23) {
                it->inpara = FALSE;
                return PI_CELLEND;
            }
            it->done = TRUE;
            return PI_END;
        case 0x20:
            if (!fits(it, p, 4))
                break;
            it->d1 = p + 4;
            continue;
        case 0x21:
            if (!fits(it, p, 2))
                break;
            it->d1 = p + 2;
            continue;
        case 0x80:
            if (!fits(it, p, 2))
                break;
            it->num = hlp_rw(p);
            it->d1 = p + 2;
            return PI_FONT;
        case 0x81:
            it->d1 = p;
            return PI_BREAK;
        case 0x82:
            it->d1 = p;
            return PI_PAREND;
        case 0x83:
            it->d1 = p;
            return PI_TAB;
        case 0x86:
        case 0x87:
        case 0x88: {
            BYTE ty;
            LONG size;
            if (!fits(it, p, 1) || !clong(it, p + 1))
                break;
            ty = *p++;
            size = hlp_cslong(&p);
            it->hotspots = 0;
            if (ty == 0x22) {
                if (!cword(it, p))
                    break;
                it->hotspots = hlp_cuword(&p);
            }
            /* the picture's bytes are in the link */
            if (size < 0 || !fits(it, p, (DWORD)size))
                break;
            it->align = (BYTE)(c - 0x86);
            it->pictype = ty;
            it->data = p;
            it->dlen = (DWORD)size;
            it->d1 = p + (WORD)size;
            return PI_PICT;
        }
        case 0x89:
            it->d1 = p;
            return PI_HOTEND;
        case 0x8B:
            it->d1 = p;
            return PI_NBSP;
        case 0x8C:
            it->d1 = p;
            return PI_NBHYPH;
        case 0xC8:
        case 0xCC: {
            WORD n;
            int k;
            if (!fits(it, p, 2))
                break;
            n = hlp_rw(p);
            /* the macro: a string within its n bytes */
            if (!fits(it, p + 2, n) || (k = str_in(p + 2, p + 2 + n)) < 0)
                break;
            it->text = (const char FAR *)(p + 2);
            it->len = (WORD)k;
            it->d1 = p + 2 + n;
            return PI_MACRO;
        }
        case 0xE0: case 0xE1: case 0xE2: case 0xE3:
        case 0xE6: case 0xE7:
            if (!fits(it, p, 4))
                break;
            it->off = hlp_rl(p);
            it->file = it->window = NULL;
            it->wnum = 0xFF;
            it->d1 = p + 4;
            return PI_JUMP;
        case 0xEA: case 0xEB: case 0xEE: case 0xEF: {
            WORD n;
            int k;
            LPCB q, e;
            BYTE ty;
            if (!fits(it, p, 2))
                break;
            n = hlp_rw(p);
            q = p + 2;
            if (n < 5 || !fits(it, q, n))
                break;
            e = q + n;
            ty = *q++;
            it->off = hlp_rl(q);
            q += 4;
            it->file = it->window = NULL;
            it->wnum = 0xFF;
            if (ty == 1 && q < e)
                it->wnum = *q++;
            /* the file and the window: strings within the n bytes */
            if ((ty == 4 || ty == 6) && q < e) {
                if ((k = str_in(q, e)) < 0)
                    break;
                it->file = (const char FAR *)q;
                q += k + 1;
            }
            if (ty == 6 && q < e && str_in(q, e) >= 0)
                it->window = (const char FAR *)q;
            it->d1 = e;
            return PI_JUMP;
        }
        default:
            break;
        }
        /* unknown, or cut short: nothing more can be read safely */
        it->done = TRUE;
        return PI_END;
    }
}
