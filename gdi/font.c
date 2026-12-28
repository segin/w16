/*
 * font.c - raster fonts: the font table, AddFontResource, the font mapper
 * and realizing a DC's font.
 *
 * Fonts are RT_FONT resources (.FNT, DDK "Font File Format") of .FON
 * modules, listed by the module's FONTDIR resource. GDI's initialisation
 * loads FONTS.FON (the module KERNEL loaded from SYSTEM.INI [boot]
 * fonts.fon), the fixedfon.fon file and OEMFONTS.FON (3.1's BOOTLOG.TXT
 * shows LoadStart/LoadSuccess for these three inside GDI's load,
 * ARCHITECTURE.md 9.4); USER adds WIN.INI's [fonts] with AddFontResource,
 * which returned the number of fonts in the file (6 for SSERIFE.FON, 1 for
 * a TrueType .FOT; GD2).
 *
 * A realized font is the font resource itself, locked, with dfBitsPointer
 * set to its bits (GD1: the driver got selector:0042h, the FONTINFO part
 * of the .FNT image, with dfBitsPointer = selector:dfBitsOffset). The
 * display driver's RealizeObject is asked first and returns 0 (no device
 * fonts) on VGA.
 *
 * The mapper (font_map) is 3.1's as probe GD11 found it: every raster
 * font is a candidate at the integer scale its size gives, and a font
 * that has to be scaled is realized as a scaled copy of its own
 * (font_scale), which is what the driver gets (ARCHITECTURE.md 11.10).
 * TrueType fonts (.FOT) are ttfont.c's: candidates at exactly the size
 * asked, realized as sizes of their own (ARCHITECTURE.md 11.12). Vector
 * fonts are sizes of their own too, which GDI draws itself (vector.c,
 * ARCHITECTURE.md 11.18).
 */
#include "gdi.h"

/* the font table: FONTENTs in GDI's heaps (heap.c), linked by XP */
XP fonts;

#define RT_FONTDIR 7
#define RT_FONT 8

/* the module's FONTDIR resource. Its name varies (VGASYS.FON: the
   integer 40h), so look it up in the resource table of the module
   database, KERNEL's in-memory copy of the NE header (Pietrek ch. 3; the
   NE format) */
static HRSRC find_fontdir(HINSTANCE h)
{
    HMODULE hm = GetModuleHandle((LPCSTR)MAKELP(0, h));
    BYTE __far *ne = hm ? GlobalLock(hm) : 0;
    BYTE __far *rt, *p;
    HRSRC r = 0;
    if (ne && ne[0] == 'N' && ne[1] == 'E' && *(WORD __far *)(ne + 0x24) != *(WORD __far *)(ne + 0x26)) {
        rt = ne + *(WORD __far *)(ne + 0x24);
        p = rt + 2;
        while (*(WORD __far *)p) {
            WORD type = *(WORD __far *)p, cnt = *(WORD __far *)(p + 2);
            if (type == (0x8000 | RT_FONTDIR) && cnt) {
                WORD id = *(WORD __far *)(p + 8 + 6);
                if (id & 0x8000)
                    r = FindResource(h, MAKEINTRESOURCE(id & 0x7FFF), MAKEINTRESOURCE(RT_FONTDIR));
                else {
                    char name[64];
                    BYTE __far *q = rt + id;
                    int k, n = q[0] < 63 ? q[0] : 63;
                    for (k = 0; k < n; k++)
                        name[k] = q[1 + k];
                    name[n] = 0;
                    r = FindResource(h, name, MAKEINTRESOURCE(RT_FONTDIR));
                }
                break;
            }
            p += 8 + 12 * cnt;
        }
    }
    if (ne)
        GlobalUnlock(hm);
    if (!r)
        r = FindResource(h, "FONTDIR", MAKEINTRESOURCE(RT_FONTDIR));
    return r;
}

/* a path's file name (after its last '\\', '/' or ':') */
static LPCSTR base_name(LPCSTR file)
{
    LPCSTR b = file;
    for (; *file; file++)
        if (*file == '\\' || *file == '/' || *file == ':')
            b = file + 1;
    return b;
}

/* read the FONTDIR of a module: one entry per font */
static int font_add_module(HINSTANCE h, LPCSTR file)
{
    HRSRC r = find_fontdir(h);
    HGLOBAL g;
    BYTE __far *p;
    WORD n, i;
    int added = 0;
    if (!r)
        return 0;
    g = LoadResource(h, r);
    p = g ? LockResource(g) : 0;
    if (!p) {
        if (g)
            FreeResource(g);
        return 0;
    }
    n = *(WORD __far *)p;
    p += 2;
    for (i = 0; i < n; i++) {
        XP xf = xalloc(sizeof(FONTENT));
        LPFONT f = xptr(xf);
        BYTE __far *e = p + 2;
        const char __far *dev, *face;
        int k;
        if (!xf)
            break;
        f->hMod = h;
        f->adds = 1;
        f->resId = *(WORD __far *)p;
        f->points = *(short __far *)(e + 68);
        f->height = *(short __far *)(e + 88);
        f->avgWidth = *(short __far *)(e + 91);
        f->weight = *(short __far *)(e + 83);
        f->italic = e[80];
        f->underline = e[81];
        f->strikeout = e[82];
        f->charset = e[85];
        f->pitch = e[90];
        f->type = *(short __far *)(e + 66);
        f->il = *(short __far *)(e + 76);
        f->first = e[95];
        f->last = e[96];
        f->dflt = e[97];
        f->brk = e[98];
        dev = (const char __far *)e + 0x71;
        face = dev;
        while (*face)
            face++;
        face++;
        for (k = 0; k < LF_FACESIZE - 1 && face[k]; k++)
            f->face[k] = face[k];
        for (k = 0; file && k < 12 && file[k]; k++)
            f->file[k] = file[k];           /* (file: base_name's) */
        f->sx = f->sy = 1;
        /* a .FOT: TrueType (ttfont.c) */
        tt_dirent(xf, h);
        f = xptr(xf);
        /* at the table's end: the mapper takes the first of equal
           candidates, in the order the fonts were added (GD11's test
           fonts on 3.1, ARCHITECTURE.md 11.10) */
        {
            XP __far *pp = &fonts;
            while (*pp)
                pp = &((LPFONT)xptr(*pp))->next;
            f = xptr(xf);
            *pp = xf;
        }
        added++;
        f = xptr(xf);
        gdi_log("font: ");
        gdi_log(f->face);
        gdi_loghex(" height", f->height);
        p = (BYTE __far *)face;
        while (*p)
            p++;
        p++;
    }
    GlobalUnlock(g);
    FreeResource(g);
    return added;
}

static void font_load_boot(LPCSTR file)
{
    HINSTANCE h = LoadLibrary(file);
    if (h >= 32)
        font_add_module(h, base_name(file));
}

/* the face of the fixed system font (SYSTEM.INI [boot] fixedfon.fon):
   "System" asked with FIXED_PITCH is mapped as that face (GD11 on 3.1:
   Fixedsys, also where Courier's size is nearer) */
static char fixed_face[LF_FACESIZE];

void font_init(void)
{
    char buf[80];
    XP x;
    /* WIN.INI [TrueType] TTEnable (the Fonts applet's TrueType
       Options); UNVERIFIED: what 3.1 does with .FOT files then */
    tt_enabled = GetProfileInt("TrueType", "TTEnable", 1) != 0;
    /* SYSTEM.INI [w16] TrueTypeHinting: the autohinter's TTFX_HINT_*
       flags (1 vertical, 2 horizontal, 4 dropout control; 0 none) */
    tt_hint = (BYTE)GetPrivateProfileInt("w16", "TrueTypeHinting", TT_HINT_DEFAULT, "SYSTEM.INI");
    /* SYSTEM.INI [w16] FontAliases (font_alias) */
    GetPrivateProfileString("w16", "FontAliases", "Arial,Times New Roman,Courier New",
                            font_aliases, sizeof font_aliases, "SYSTEM.INI");
    font_load_boot("FONTS.FON");
    GetPrivateProfileString("boot", "fixedfon.fon", "", buf, sizeof buf, "SYSTEM.INI");
    if (buf[0]) {
        for (x = fonts; x && ((LPFONT)xptr(x))->next; x = ((LPFONT)xptr(x))->next)
            ;
        font_load_boot(buf);
        x = x ? ((LPFONT)xptr(x))->next : fonts;
        if (x) {
            LPFONT f = xptr(x);
            int i;
            for (i = 0; i < LF_FACESIZE - 1 && f->face[i]; i++)
                fixed_face[i] = f->face[i];
        }
    }
    font_load_boot("OEMFONTS.FON");
}

/* the entries of a file (by name) or a module (file's selector 0) in the
   table; with add, each counts one more AddFontResource */
static int font_count(LPCSTR file, int add)
{
    LPCSTR name = SELECTOROF(file) ? base_name(file) : 0;
    XP x;
    int n = 0;
    for (x = fonts; x; x = ((LPFONT)xptr(x))->next) {
        LPFONT f = xptr(x);
        /* (an empty name is no file's: a module added by its handle has
           none) */
        if (name ? f->file[0] && !str_icmp(f->file, name) : f->hMod == (HINSTANCE)OFFSETOF(file)) {
            n++;
            if (add && f->adds < 0xFF)
                f->adds++;
        }
    }
    return n;
}

int GDIAPI AddFontResource(LPCSTR file)                            /* GDI.119 */
{
    HINSTANCE h;
    int n;
    if (!file)
        return 0;
    /* GD5 on 3.1: a file added again is not loaded again; it stays until
       removed as many times */
    n = font_count(file, 1);
    if (n)
        return n;
    if (!SELECTOROF(file)) {            /* a module handle */
        return font_add_module((HINSTANCE)OFFSETOF(file), 0);
    }
    /* GD11 on 3.1: a file that is not there gives 0, without KERNEL's
       "Cannot find" box */
    {
        WORD em = SetErrorMode(0x8000);     /* SEM_NOOPENFILEERRORBOX */
        h = LoadLibrary(file);
        SetErrorMode(em);
    }
    if (h < 32)
        return 0;
    n = font_add_module(h, base_name(file));
    if (!n)
        FreeLibrary(h);                 /* no fonts in it */
    return n;
}

/* fonts RemoveFontResource took out of the table while a DC still had
   them realized: they go when no DC uses them (SDK: the resource stays
   loaded while it is in use) */
static XP fonts_gone;

/* the integer-scaled copies (ARCHITECTURE.md 11.10): entries of their
   own, each with its scaled image, most recently used first; the ones
   no DC has are kept, up to SCALED_KEEP of them, so that a program that
   makes, uses and deletes the same font over and over (Clock, every
   second) does not have it built again each time */
static XP scaled;
#define SCALED_KEEP 4

static int dc_has(XP x)
{
    HDC l;
    LPDC dc;
    for (l = dc_first(); l && (dc = dc_get(l)) != 0; l = dc->hLink)
        if (dc->xFont == x)
            return 1;
    return 0;
}

/* a real font is in use while a DC has it or a scaled copy of it */
static int font_in_use(XP x)
{
    XP s;
    if (dc_has(x))
        return 1;
    for (s = scaled; s; s = ((LPFONT)xptr(s))->next)
        if (((LPFONT)xptr(s))->base == x && dc_has(s))
            return 1;
    return 0;
}

/* scaled copies no DC has go, but for the keep most recently used (of
   base font xb only, when xb is set: it is going) */
static void scaled_drop(int keep, XP xb)
{
    XP __far *pp = &scaled;
    int unused = 0;
    while (*pp) {
        XP xs = *pp;
        LPFONT s = xptr(xs);
        if ((!xb || s->base == xb) && !dc_has(xs) && ++unused > keep) {
            *pp = s->next;
            if (s->hMem) {
                GlobalUnlock(s->hMem);
                GlobalFree(s->hMem);
            }
            xfree(xs);
            pp = &scaled;               /* (xfree may have moved the heap) */
            unused = 0;
            continue;
        }
        pp = &s->next;
    }
}

static void scaled_reap(void)
{
    scaled_drop(SCALED_KEEP, 0);
}

/* the font's resources, its entry, and its module when it was the
   removed module's last font */
static void font_free(XP xf)
{
    LPFONT f, g;
    HINSTANCE h;
    int unload;
    XP x;
    scaled_drop(0, xf);                 /* (none a DC has: font_in_use) */
    f = xptr(xf);
    tt_free(f);
    f = xptr(xf);
    h = f->hMod;
    unload = f->unload;
    if (f->hRes) {
        GlobalUnlock(f->hRes);
        FreeResource(f->hRes);
    }
    if (f->hMem) {
        GlobalUnlock(f->hMem);
        GlobalFree(f->hMem);
    }
    xfree(xf);
    if (!unload)
        return;
    for (x = fonts_gone; x; x = g->next) {
        g = xptr(x);
        if (g->hMod == h)
            return;                     /* the module's last font frees it */
    }
    FreeLibrary(h);
}

/* while an enumeration's callback runs, nothing is freed (the entry it
   is at may be removed: RemoveFontResource): reaped when it ends */
static int enum_depth, reap_later;

void font_reap(void)
{
    XP __far *pp = &fonts_gone;
    if (enum_depth) {
        reap_later = 1;
        return;
    }
    reap_later = 0;
    scaled_reap();
    while (*pp) {
        XP xf = *pp;
        LPFONT f = xptr(xf);
        if (!font_in_use(xf)) {
            *pp = f->next;
            font_free(xf);
            pp = &fonts_gone;           /* (font_free may have changed the list's heap) */
            continue;
        }
        pp = &f->next;
    }
}

BOOL GDIAPI RemoveFontResource(LPCSTR file)                        /* GDI.136 */
{
    XP __far *pp = &fonts;
    XP gone = 0;
    LPCSTR name = file && SELECTOROF(file) ? base_name(file) : 0;
    int found = 0;
    /* the file's entries out of the table, onto a list of their own,
       when this undoes the last AddFontResource */
    while (*pp) {
        XP xf = *pp;
        LPFONT f = xptr(xf);
        if (name ? f->file[0] && !str_icmp(f->file, name) : f->hMod == (HINSTANCE)OFFSETOF(file)) {
            if (f->adds > 1) {
                f->adds--;
                found = 1;
                pp = &f->next;
                continue;
            }
            *pp = f->next;
            f->next = gone;
            f->unload = name != 0;
            gone = xf;
            found = 1;
            continue;
        }
        pp = &f->next;
    }
    /* each goes now, or with the last DC that has it realized */
    while (gone) {
        XP xf = gone;
        LPFONT f = xptr(xf);
        gone = f->next;
        f->next = fonts_gone;
        fonts_gone = xf;
    }
    font_reap();
    return found;
}

/* ---- mapping ---- */

static int enum_listed(LPFONT f, int pass);

/* the face WIN.INI [FontSubstitutes] gives for the face asked, or that
   face: only a face no installed font has is substituted (GD16 on 3.1:
   with Arial installed, Arial=Liberation Sans changes nothing; "Helv"
   is MS Sans Serif) */
static void substitute(LPCSTR face, char *out)
{
    char name[LF_FACESIZE];
    int i;
    XP x;
    for (i = 0; i < LF_FACESIZE - 1 && face[i]; i++)
        name[i] = face[i];
    name[i] = 0;
    for (i = 0; i < LF_FACESIZE; i++)
        out[i] = name[i];
    if (!name[0])
        return;
    for (x = fonts; x; x = ((LPFONT)xptr(x))->next) {
        LPFONT f = xptr(x);
        if (!str_icmp(f->face, name) && (enum_listed(f, 0) || enum_listed(f, 1)))
            return;
    }
    GetProfileString("FontSubstitutes", name, name, out, LF_FACESIZE);
    if (!str_icmp(out, name) && (!str_icmp(name, "Arial MT") || !str_icmp(name, "ArialPS")))
        GetProfileString("FontSubstitutes", "Arial", "Arial", out, LF_FACESIZE);
    /* names 3.1 knows without a line for them in WIN.INI (GD19, "names"):
       "Arial MT" and "ArialPS" are Arial, Windows 2's "TmsRmn" and "Tms Rmn"
       MS Serif, answered by the name asked */
    if (!str_icmp(out, name) && (!str_icmp(name, "TmsRmn") || !str_icmp(name, "Tms Rmn")))
        lstrcpy(out, "MS Serif");
}

/* w16's font aliases (SYSTEM.INI [w16] FontAliases, a comma-separated
   list; ARCHITECTURE.md 11.12): a name of the list that no installed
   font has and that WIN.INI [FontSubstitutes] gives a TrueType face
   (w16's tree: Arial=Liberation Sans) is listed by EnumFonts and
   EnumFontFamilies as that face's fonts named so, also with no face
   asked, and GetTextFace answers it: a program that looks for "Arial"
   in the font list (Microsoft Query's Cue Cards) finds it. 3.1 lists a
   TrueType substitute under neither name and its GetTextFace gives the
   TrueType face (GD16); FontAliases= (empty) is that. Default: Arial,
   Times New Roman, Courier New. */
char font_aliases[64];

/* the alias's name as FontAliases spells it (after font_alias) */
static char alias_spelled[LF_FACESIZE];

int font_alias(LPCSTR name, char *target)
{
    char subst[LF_FACESIZE];
    const char *p = font_aliases, *q = 0;
    int i;
    XP x;
    while (*p && !q) {
        for (i = 0; p[i] && p[i] != ',' && name[i] &&
             (p[i] | 0x20) == (name[i] | 0x20); i++)
            ;
        if (!name[i] && (!p[i] || p[i] == ','))
            q = p;
        while (*p && *p != ',')
            p++;
        if (*p)
            p++;
    }
    if (!q)
        return 0;
    substitute(name, subst);            /* (an installed face: itself) */
    if (!str_icmp(subst, name))
        return 0;
    for (x = fonts; x; x = ((LPFONT)xptr(x))->next) {
        LPFONT f = xptr(x);
        if (!str_icmp(f->face, subst) && enum_listed(f, 1))
            break;
    }
    if (!x)
        return 0;                       /* no TrueType face of it */
    for (i = 0; i < LF_FACESIZE - 1 && q[i] && q[i] != ','; i++)
        alias_spelled[i] = q[i];
    alias_spelled[i] = 0;
    if (target)
        for (i = 0; i < LF_FACESIZE; i++)
            target[i] = subst[i];
    return 1;
}

/* GetTextFace's name for the DC's realized font (GD16 on 3.1): the
   face asked when WIN.INI [FontSubstitutes] gave the font's face and
   the font is raster or vector ("Helv": "Helv"), the font's own face
   when it is TrueType ("Arial" substituted by Liberation Sans:
   "Liberation Sans"), but a w16 font alias's name (font_alias) */
LPCSTR font_text_face(LPDC dc)
{
    static char asked[LF_FACESIZE];
    char subst[LF_FACESIZE];
    LPFONTOBJ fo = obj_sel(dc->hFont, FONT_MAGIC);
    LPFONT f = dc_font(dc);
    int i;
    if (!fo || !f)
        return f ? f->face : "";
    for (i = 0; i < LF_FACESIZE - 1 && fo->lf.lfFaceName[i]; i++)
        asked[i] = fo->lf.lfFaceName[i];
    asked[i] = 0;
    if (!asked[0] || !str_icmp(asked, f->face))
        return f->face;
    substitute(asked, subst);
    if (str_icmp(subst, f->face))
        return f->face;
    if (!f->tt)
        return asked;
    return font_alias(asked, 0) ? alias_spelled : f->face;
}

/* The mapper's rules for raster fonts, as GD11 found them on 3.1
   (ARCHITECTURE.md 11.10; black-box, 3.1's own fonts and test fonts of
   our own): every font of the table is one candidate, at the integer
   scale its own size gives; the lowest penalty wins, the first in the
   table on a tie.

   The height factor y: the requested height over the font's (cell
   heights for a positive lfHeight, character heights for a negative
   one), rounded up from a quarter below the next whole number
   (want / ref + 1/4, down), 1 to 8. A font smaller than asked whose
   factor would be more than its own height less 3 is no candidate. The
   width factor x: lfWidth over dfAvgWidth to the nearest whole number,
   1 to 5, a half up except from 1 to 2; with lfWidth 0, y (5 at most).

   Penalties: the scaled height smaller than asked 150 a pixel (and 1
   more for an unscaled font), bigger 600 and 150 a pixel; with lfWidth,
   50 a pixel of the scaled average width's difference; scaling across
   60 + 15 x, down 11 + 20 y (y 2 to 5), 600, 1100, 1600 (y 6, 7, 8); x
   and y unequal 410 * the larger / the smaller - 10. Character set 65000
   (not for DEFAULT_CHARSET), face 10000, family 9000, a fixed pitch
   asked of a variable font 15000, a variable one of a fixed font 350.
   The scaling terms are a fit (every request on 3.1's fonts, all but 1
   of 12525 on test fonts: ARCHITECTURE.md 11.10). UNVERIFIED (not probed
   yet): the weight (3 a hundred) and italic (4) penalties. */
static int xfor(int w, int aw)
{
    int x, bx = 1;
    long bp = -1;
    for (x = 1; x <= 5; x++) {
        long d = (long)aw * x - w, p;
        if (d < 0)
            d = -d;
        p = 2 * d + (x > 1);
        if (bp < 0 || p <= bp) {
            bp = p;
            bx = x;
        }
    }
    return bx;
}

/* penalty's notes for font_map: the font is a raster font of exactly
   the size asked, in a character set the request takes; a TrueType font
   below 10 pixels per em */
static BYTE exact, tt_small;
static BYTE known_face;                 /* (map_request:) some font has the face asked */

/**
 * @brief How far a font is from a request.
 * @param f    the font
 * @param lf   the request
 * @param face the face to look for, "" for any
 * @param h    the height, never 0
 * @param px   receives the factor across
 * @param py   receives the factor down
 * @return the penalty, 7FFFFFFFh for no candidate
 */
static long penalty(LPFONT f, const LOGFONT __far *lf, const char *face, int h, int *px, int *py)
{
    long p = 0, d;
    int ref, want, k, x, w = lf->lfWidth < 0 ? -lf->lfWidth : lf->lfWidth;
    BOOL other = face[0] && str_icmp(face, f->face);
    *px = *py = 1;
    exact = tt_small = 0;
    if (f->tt && !tt_usable(f))
        return 0x7FFFFFFFL;             /* TrueType off, or its .TTF not found */
    if (!f->tt && (f->type & 4 || !f->height))
        return 0x7FFFFFFFL;
    /* GD11 on 3.1, TrueType: a face asked of a TrueType font is taken
       in any character set ("Symbol" asked in ANSI or OEM is Symbol),
       and a TrueType font of another face costs less than a raster font
       of the face but another family scaled far ("System" asked as
       FF_ROMAN, -44, is Times New Roman: System's would cost 9000 + 926)
       yet more than one scaled less ("Small Fonts" -44 FF_ROMAN is its
       8-pixel font x 5, 9000 + 846; "Courier" -44 FF_ROMAN its 20 x 2,
       9000 + 741), and one of the face asked 200 wide ("Courier" 16 x
       200 is Courier's 16-pixel font, 9925 here, a tie the earlier entry
       wins; "System" x 200 is Arial: System's would cost 10425): 9924,
       with TrueType's 1 below 9925 in all. One request is left
       ("Small Fonts" 39 FF_ROMAN: 3.1 keeps Small Fonts at 9996): the
       scaling terms are a fit (ARCHITECTURE.md 11.10) */
    /* (the character sets: map_request) */
    if (lf->lfCharSet != f->charset && lf->lfCharSet != 1)
        p += 65000L;
    /* a family asked that is not the font's 9000, 8000 for a font of none
       (GD21, "vwin": "" FF_DECORATIVE is Wingdings); without a face 100 more
       between Roman, Swiss and Modern on one side and Script and Decorative
       on the other ("" OEM_CHARSET is Roman for FF_SWISS, Script for
       FF_DECORATIVE) */
    k = lf->lfPitchAndFamily >> 4;
    x = f->pitch >> 4;
    if (k && k != x) {
        p += x ? 9000 : 8000;
        if (x && !face[0] && (k >= 4) != (x >= 4))
            p += 100;
    }
    /* OUT_STROKE_PRECIS: a vector font where there is a choice; the other
       precisions but the default never one (GD21, "vmap", "vwin") */
    if (lf->lfOutPrecision == 3 ? !(f->type & 1) || f->tt : lf->lfOutPrecision && (f->type & 1) && !f->tt)
        p += 19000;
    /* the pitch counts for nothing in a TrueType font of the face asked
       (GD19, "fam": Arial with FIXED_PITCH is Arial) */
    if (!f->tt || !face[0] || other) {
        if ((lf->lfPitchAndFamily & 3) == 1 && (f->pitch & 1))
            p += 15000;                  /* fixed asked, variable font */
        if ((lf->lfPitchAndFamily & 3) == 2 && !(f->pitch & 1))
            p += 350;                    /* variable asked, fixed font */
    }
    if (other)
        p += f->tt ? 9924 : 10000;
    /* GD11 on 3.1, no face, default pitch: a fixed-pitch raster font of
       exactly the size asked loses to TrueType ("" -20 is Arial, not
       Courier's 20-pixel font; "" -12 Arial, not Fixedsys) but not to a
       variable one ("" -16 is MS Sans Serif). UNVERIFIED: how much */
    /* (but not when its family is asked: GD19, "" -20 FF_MODERN is Courier) */
    if (!(lf->lfPitchAndFamily & 3) && !(f->pitch & 1) && !f->tt &&
        (lf->lfPitchAndFamily & 0xF0) != (f->pitch & 0xF0))
        p += 2;
    if (f->tt) {
        /* TrueType: any size, exactly, at 1 more than a raster font of
           exactly the size asked (GD11 on 3.1, no face: "" -16 is MS
           Sans Serif's 20-pixel font, -20, which no raster font is
           unscaled, Arial; a raster font scaled or a pixel off costs
           far more) */
        p += 1;
        /* small sizes (the size estimated from the FONTDIR: a cell height
           times the em over ascent + descent). Below 10 pixels per em
           with a face asked: font_map's second pass. No face: 2 or less
           costs more than a raster font a pixel bigger (GD11: "" -2
           FF_SWISS is Small Fonts' 3-pixel font; "" 4 and "" -6 Arial) */
        {
            long ppem = h < 0 ? -(long)h : f->height ? (long)h * f->points / f->height : h;
            tt_small = ppem < 10;
            if (!face[0] && ppem <= 2)
                p += 800;
        }
        d = (lf->lfWeight ? lf->lfWeight : 400) - f->weight;
        p += 3L * (d < 0 ? -d : d) / 100;
        /* a bold face for less than its weight is worse than the regular one
           made bolder (GD19, "wght": Arial 600 is Arial, emboldened, "" -16
           600 MS Sans Serif, but "" -16 600 italic Arial Italic) */
        if (d < 0 && f->weight > 400)
            p += 10;
        if (!!lf->lfItalic != !!f->italic)
            p += 4;
        return p;
    }
    tt_small = 0;
    if (lf->lfOutPrecision == 4)        /* OUT_TT_PRECIS: TrueType where there is a choice */
        p += 8;
    if (h > 0) {
        want = h;
        ref = f->height;
    } else {
        want = -h;
        ref = f->height - f->il;
    }
    if (ref < 1)
        ref = 1;
    if (f->type & 1) {
        /* a vector font: any size exactly, yet the nearer its own the better
           (GD21, "vwin": "" OEM_CHARSET is Roman's 32 dots up to 35, then
           Script's 37; "Terminal" is Script, not Terminal x 8, from 150) */
        d = want > ref ? want - ref : ref - want;
        p += (d <= 100 ? 3 * d : 300 + (d - 100) / 4) + (want < ref ? 3 : 0);
                                        /* (less than a fixed font's 350 at 150 dots: ""
                                           FF_MODERN with VARIABLE_PITCH is Modern) */
        /* a face no font has, with a cell height: rather TrueType's fixed
           font than Modern ("No Such Face", FF_MODERN) */
        if (other && !known_face && h > 0)
            p += 350;
        d = (lf->lfWeight ? lf->lfWeight : 400) - f->weight;
        p += 3L * (d < 0 ? -d : d) / 100;
        if (!!lf->lfItalic != !!f->italic)
            p += 4;
        return p;
    }
    k = (int)((4L * want + ref) / (4L * ref));
    if (k < 1)
        k = 1;
    if (k > 8)
        k = 8;
    if (lf->lfQuality == 2)             /* PROOF_QUALITY: never scaled (GD19, "qual") */
        k = 1;
    if (want > ref && k > ref - 3)
        return 0x7FFFFFFFL;              /* no candidate */
    d = (long)ref * k - want;
    exact = k == 1 && !d && !w &&
            (lf->lfCharSet == f->charset || lf->lfCharSet == 1);
    /* a raster font of another face, but of exactly the size asked, before
       a TrueType one (GD19, "fam": "MS Serif" -20 with
       FIXED_PITCH is Courier's 20-pixel font) */
    if (exact && other && known_face)
        p -= 10000 - 9924;
    if (d < 0)
        p += 150L * -d + (k == 1);
    else if (d > 0)
        p += 600 + 150L * d;
    if (w)
        x = lf->lfQuality == 2 ? 1 : xfor(w, f->avgWidth);
    else
        x = k < 5 ? k : 5;
    if (w) {
        d = (long)f->avgWidth * x - w;
        p += 50L * (d < 0 ? -d : d);
    }
    if (x > 1)
        p += 60 + 15 * x;
    if (k > 1)
        p += k <= 5 ? 11 + 20 * k : k == 6 ? 600 : k == 7 ? 1100 : 1600;
    if (x != k)
        p += (x > k ? 410L * x / k : 410L * k / x) - 10;
    d = (lf->lfWeight ? lf->lfWeight : 400) - f->weight;
    p += 3L * (d < 0 ? -d : d) / 100;
    if (!!lf->lfItalic != !!f->italic)
        p += 4;
    *px = x;
    *py = k;
    return p;
}

/**
 * @brief What the font table has of a face.
 * @param face the face
 * @param cs   a character set, 1 for any
 * @return 1 a raster font, 2 a TrueType one, 4 one in the character set cs,
 *         8 a font of another face in that character set, 16 one that is in
 *         SYMBOL_CHARSET, 32 a vector font, added
 */
static int face_has(const char *face, int cs)
{
    int r = 0;
    XP x;
    for (x = fonts; x; x = ((LPFONT)xptr(x))->next) {
        LPFONT f = xptr(x);
        BOOL here;
        if (!enum_listed(f, 0) && !enum_listed(f, 1))
            continue;
        here = cs == 1 || cs == f->charset;
        if (str_icmp(face, f->face))
            r |= here ? 8 : 0;
        else
            r |= (f->tt ? 2 : 1) | (font_vector(f) ? 32 : 0) | (here ? 4 : 0) | (f->charset == 2 ? 16 : 0);
    }
    return r;
}

/**
 * @brief A request made ready for the penalties: what the face asked means
 *        when no font has it, or not in the character set asked (GD19,
 *        "precis", "fam", "wght", "chset" on 3.1).
 *
 * - Symbol (a face with a raster font in the symbol character set) is taken
 *   whatever set is asked; Wingdings, TrueType only, is not.
 * - A face that has no font in the set asked, when others do, counts for
 *   nothing: "Arial" in SYMBOL_CHARSET is Symbol.
 * - A face no font has: with a height, a normal or bold weight, an ANSI or
 *   the default character set, no family and no fixed pitch it is Times New
 *   Roman; with a family or a fixed pitch the TrueType font of it that the
 *   penalties find; else it counts for nothing.
 * - OUT_TT_ONLY_PRECIS (7) with a height: a face without a TrueType font is
 *   one no font has.
 *
 * @param lf   the request, changed
 * @param face the face to look for (substituted), changed
 */
static void map_request(LOGFONT *lf, char *face)
{
    BOOL only = lf->lfOutPrecision == 7 && lf->lfHeight;
    int has;
    known_face = 1;
    if (!only)
        lf->lfOutPrecision = lf->lfOutPrecision == 7 ? 0 : lf->lfOutPrecision;
    if (!face[0] && !only)
        return;
    has = face_has(face, lf->lfCharSet);
    /* a PostScript printer's name for its symbol font (GD19, "names") */
    if (!(has & 3) && (!str_icmp(face, "Zapf Dingbats") || !str_icmp(face, "ZapfDingbats"))) {
        face[0] = 0;
        lf->lfCharSet = 2;
        return;
    }
    if ((has & 16) && ((has & 1) || !str_icmp(face, "Symbol")))
        lf->lfCharSet = 2;
    else if ((has & 3) && !(has & 4) && (has & 8)) {
        face[0] = 0;
        if (!only)
            return;
    }
    if (only ? has & 2 : has & 3)
        return;
    known_face = 0;
    if (lf->lfHeight && (lf->lfWeight == 400 || lf->lfWeight == 700) && lf->lfCharSet <= 1) {
        if (!(lf->lfPitchAndFamily & 0xF0) && (lf->lfPitchAndFamily & 3) != 1) {
            char def[LF_FACESIZE];
            substitute("Times New Roman", def);
            if (face_has(def, 1) & 2)
                lstrcpy(face, def);
        }
    } else
        face[0] = 0;
}

/* the best font for lf (device units), with its factors */
static XP font_map(const LOGFONT __far *plf, int h0, int *psx, int *psy)
{
    LOGFONT req, *lf = &req;
    char face[LF_FACESIZE];
    XP x, best = 0;
    long bp = 0x7FFFFFFFL;
    int h = plf->lfHeight ? plf->lfHeight : h0, sx, sy;
    XP bexact = 0;
    int best_small = 0;
    req = *plf;
    substitute(lf->lfFaceName, face);
    if ((lf->lfPitchAndFamily & 3) == 1 && fixed_face[0] && !str_icmp(face, "System")) {
        int i;
        for (i = 0; i < LF_FACESIZE; i++)
            face[i] = fixed_face[i];
    }
    map_request(lf, face);
    *psx = *psy = 1;
    for (x = fonts; x; x = ((LPFONT)xptr(x))->next) {
        long p;
        if (lf->lfOutPrecision == 7 && !((LPFONT)xptr(x))->tt)
            continue;                   /* OUT_TT_ONLY_PRECIS */
        p = penalty(xptr(x), lf, face, h, &sx, &sy);
        if (p < bp) {
            bp = p;
            best = x;
            best_small = tt_small;
            *psx = sx;
            *psy = sy;
        }
        if (exact)                      /* the last in the table */
            bexact = x;
    }
    /* GD13 and GD11 on 3.1: a TrueType font chosen below 10 pixels per
       em for a face asked gives way to a raster font of exactly the size
       in a character set the request takes, whatever its face, the
       last such in the table ("Arial" -7 is Small Fonts' 8-pixel font,
       -8 MS Serif's 10-pixel one, which SMALLE.FON lists after Small
       Fonts' 10-pixel one; -6,
       which no raster font is, and -10 are Arial; "Symbol" -9 is Symbol,
       no raster font of its character set being 9) */
    if (best_small && face[0] && bexact && !(face_has(face, 1) & 32)) {
        best = bexact;
        *psx = *psy = 1;
    }
    return best;
}

/* The font as the driver gets it: a .FNT image at offset 0 of its own
   segment, FONTINFO at 42h, dfBitsPointer = selector:dfBitsOffset.
   VGA.DRV sets RC_BIGFONT, so GDI hands it Windows 3.x fonts only (DDK,
   GDIINFO): a 2.x raster font is converted. Observed (GD1, the System
   font): dfFlags 2 (DFF_PROPORTIONAL), the 3.x header fields zero, the
   character table of 3.x entries (width, 32-bit offset) at 94h, the bits
   right after it (dfBitsOffset 5DAh for 225 + 1 characters) and the face
   name moved by as much (dfFace 171Ah). */
static LPFONTINFO font_scale(LPFONT s, LPFONTINFO bf);

static LPFONTINFO font_info(XP xf)
{
    LPFONT f = xptr(xf);
    HRSRC r;
    BYTE __far *p, __far *base;
    LPFONTINFO fi;
    if (f->fi)
        return f->fi;
    if (f->base && f->tt) {             /* a TrueType size */
        LPFONTINFO fi = tt_info(xf);
        f = xptr(xf);
        f->fi = fi;
        return fi;
    }
    if (f->base) {                      /* a scaled copy */
        LPFONTINFO bf = font_info(f->base);
        f = xptr(xf);
        f->fi = !bf ? 0 : font_vector(f) ? vec_info(xf, bf) : font_scale(f, bf);
        return f->fi;
    }
    r = FindResource(f->hMod, MAKEINTRESOURCE(f->resId), MAKEINTRESOURCE(RT_FONT));
    if (!r)
        return 0;
    f->hRes = LoadResource(f->hMod, r);
    p = f->hRes ? LockResource(f->hRes) : 0;
    if (!p)
        return 0;
    base = p;
    fi = (LPFONTINFO)(p + 0x42);
    if (*(WORD __far *)p < 0x300 && !(fi->dfType & 1)) {
        WORD n = fi->dfLastChar - fi->dfFirstChar + 2, i;
        DWORD oldBits = fi->dfBitsOffset, size = SizeofResource(f->hMod, r);
        DWORD newBits = 0x94 + (DWORD)n * 6, newSize;
        long delta = (long)newBits - (long)oldBits;
        WORD __far *ot = (WORD __far *)(p + 0x76);
        BYTE __far *q;
        LPFONTINFO nf;
        if (*(DWORD __far *)(p + 2) && *(DWORD __far *)(p + 2) < size)
            size = *(DWORD __far *)(p + 2);
        newSize = size + delta;
        /* a malformed file (characters, bits or the new size out of
           range) is not converted: no font */
        if (fi->dfLastChar < fi->dfFirstChar || oldBits > size || oldBits < 0x76 + 4L * n ||
            newSize > 0xFFF0L)
            q = 0;
        else {
            f->hMem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, newSize);
            q = f->hMem ? GlobalLock(f->hMem) : 0;
        }
        if (!q) {
            if (f->hMem)
                GlobalFree(f->hMem);
            f->hMem = 0;
            GlobalUnlock(f->hRes);
            FreeResource(f->hRes);
            f->hRes = 0;
            return 0;
        }
        mem_copy(q, p, 0x76);
        *(WORD __far *)q = 0x300;
        *(DWORD __far *)(q + 2) = newSize;
        nf = (LPFONTINFO)(q + 0x42);
        *(DWORD __far *)(q + 0x76) = (fi->dfPitchAndFamily & 1) ? 2 : 1;
        for (i = 0; i < n; i++) {
            *(WORD __far *)(q + 0x94 + i * 6) = ot[i * 2];
            *(DWORD __far *)(q + 0x94 + i * 6 + 2) = ot[i * 2 + 1] + delta;
        }
        mem_copy(q + (WORD)newBits, p + (WORD)oldBits, (WORD)(size - oldBits));
        nf->dfBitsOffset = newBits;
        if (nf->dfFace >= oldBits)
            nf->dfFace += delta;
        if (nf->dfDevice >= oldBits)
            nf->dfDevice += delta;
        GlobalUnlock(f->hRes);
        FreeResource(f->hRes);
        f->hRes = 0;
        base = q;
        fi = nf;
    }
    fi->dfBitsPointer = MAKELP(SELECTOROF(base), OFFSETOF(base) + (WORD)fi->dfBitsOffset);
    f->fi = fi;
    return fi;
}

/** @brief The FONTINFO of the real font a scaled copy or a size is of. */
LPFONTINFO font_base_info(LPFONT f)
{
    return f->base ? font_info(f->base) : f->fi;
}

extern WORD __cdecl gdi_ahincr;         /* entry.asm: KERNEL's __AHINCR */

/* a byte of a block over 64K (selectors __AHINCR apart) */
BYTE __far *font_huge(BYTE __far *base, DWORD off)
{
    off += OFFSETOF(base);
    return (BYTE __far *)MAKELP(SELECTOROF(base) + (WORD)(off >> 16) * gdi_ahincr, (WORD)off);
}

/* The scaled copy of a font as 3.1's GDI hands it to the driver (GD12,
   GD1's log, ARCHITECTURE.md 11.10): a 3.x font of its own; dfPoints,
   dfVertRes, dfAscent, the leadings and dfPixHeight times y, dfHorizRes,
   dfPixWidth, the widths and dfWidthBytes times x, dfDevice 0; the
   character table at 94h, the face name right after it, the bits after
   the name (at an even offset); each character's bitmap as many columns
   as the unscaled one's times x (8 pixels each, top first), every pixel
   an x by y block. Unscaled fields (dfFlags and on) are the font's. */
static LPFONTINFO font_scale(LPFONT s, LPFONTINFO bf)
{
    BYTE __far *src = (BYTE __far *)bf - 0x42, __far *q;
    WORD n = bf->dfLastChar - bf->dfFirstChar + 2, i, sx = s->sx, sy = s->sy;
    WORD bh = bf->dfPixHeight, h = bh * sy, flen;
    DWORD off, size, bits;
    LPFONTINFO fi;
    /* the face name, after the bits: past 64K in a font that big (as
       many characters as a LOGFONT's) */
    for (flen = 0; flen < LF_FACESIZE - 1 && *font_huge(src, bf->dfFace + flen); flen++)
        ;
    bits = (0x94 + (DWORD)n * 6 + flen + 2) & ~1UL;
    size = bits;
    for (i = 0; i < n; i++) {
        WORD w = *(WORD __far *)(src + 0x94 + i * 6);
        size += (DWORD)((w + 7) >> 3) * sx * h;
    }
    /* the header and the table now; the bits (the block grown to its
       whole size) only when the font is drawn (font_bits): measuring a
       font 1000 pixels high (Clock does) needs no block of 800K */
    s->hMem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, bits);
    q = s->hMem ? GlobalLock(s->hMem) : 0;
    if (!q) {
        if (s->hMem)
            GlobalFree(s->hMem);
        s->hMem = 0;
        return 0;
    }
    mem_copy(q, src, 0x94);
    *(WORD __far *)q = 0x300;
    *(DWORD __far *)(q + 2) = size;
    fi = (LPFONTINFO)(q + 0x42);
    fi->dfPoints *= sy;
    fi->dfVertRes *= sy;
    fi->dfHorizRes *= sx;
    fi->dfAscent *= sy;
    fi->dfInternalLeading *= sy;
    fi->dfExternalLeading *= sy;
    fi->dfPixWidth *= sx;
    fi->dfPixHeight = h;
    fi->dfAvgWidth *= sx;
    fi->dfMaxWidth *= sx;
    fi->dfWidthBytes *= sx;
    fi->dfDevice = 0;
    fi->dfFace = 0x94 + (DWORD)n * 6;
    for (i = 0; i < flen; i++)
        q[(WORD)fi->dfFace + i] = *font_huge(src, bf->dfFace + i);
    fi->dfBitsOffset = bits;
    off = bits;
    for (i = 0; i < n; i++) {
        WORD w = *(WORD __far *)(src + 0x94 + i * 6);
        *(WORD __far *)(q + 0x94 + i * 6) = w * sx;
        *(DWORD __far *)(q + 0x94 + i * 6 + 2) = off;
        off += (DWORD)((w + 7) >> 3) * sx * h;
    }
    fi->dfBitsPointer = MAKELP(SELECTOROF(q), OFFSETOF(q) + (WORD)bits);
    s->bits = 0;
    return fi;
}

/* the bits of a font before it is drawn: a scaled copy's are made the
   first time (its block grows, so its FONTINFO may move: callers take
   f->fi again); FALSE: no room for them (the table's offsets are past
   the block's end: the text cannot be drawn) */
BOOL font_bits(LPFONT s)
{
    LPFONTINFO bf, fi;
    BYTE __far *src, __far *q;
    WORD n, i, sx, sy, bh, h, r, c, dy, j;
    DWORD size;
    BYTE row[64];
    HGLOBAL hn;
    if (!s || !s->base || s->bits || !s->fi || s->tt || font_vector(s))
        return TRUE;
    bf = font_info(s->base);
    if (!bf)
        return TRUE;
    src = (BYTE __far *)bf - 0x42;
    size = *(DWORD __far *)((BYTE __far *)s->fi - 0x42 + 2);
    GlobalUnlock(s->hMem);
    hn = GlobalReAlloc(s->hMem, size, GMEM_MOVEABLE | GMEM_ZEROINIT);
    if (hn)
        s->hMem = hn;
    q = GlobalLock(s->hMem);
    if (!q)
        return FALSE;                   /* (defensive: a moveable block's lock) */
    fi = (LPFONTINFO)(q + 0x42);
    s->fi = fi;
    fi->dfBitsPointer = MAKELP(SELECTOROF(q), OFFSETOF(q) + (WORD)fi->dfBitsOffset);
    if (!hn)
        return FALSE;                   /* no room (tried again next time) */
    s->bits = 1;
    n = bf->dfLastChar - bf->dfFirstChar + 2;
    sx = s->sx;
    sy = s->sy;
    bh = bf->dfPixHeight;
    h = bh * sy;
    for (i = 0; i < n; i++) {
        BYTE __far *e = src + 0x94 + i * 6;
        WORD w = *(WORD __far *)e, ncols = ((w + 7) >> 3) * sx;
        DWORD goff = *(DWORD __far *)(e + 2);
        DWORD off = *(DWORD __far *)(q + 0x94 + i * 6 + 2);
        if (ncols > sizeof row)
            ncols = sizeof row;         /* (a glyph over 512 pixels wide) */
        for (r = 0; r < bh; r++) {
            BYTE b = 0;
            /* the source row's pixels, each x times */
            for (c = 0; c < ncols; c++)
                row[c] = 0;
            for (j = 0; j < w; j++) {
                if (!(j & 7)) {
                    b = *font_huge(src, goff + (DWORD)(j >> 3) * bh + r);
                    if (!b) {
                        j += 7;         /* (the loop's j++ makes it 8) */
                        continue;
                    }
                }
                if (b & (0x80 >> (j & 7))) {
                    WORD p = j * sx, e2 = p + sx;
                    for (; p < e2 && (p >> 3) < ncols; p++)
                        row[p >> 3] |= (BYTE)(0x80 >> (p & 7));
                }
            }
            for (c = 0; c < ncols; c++) {
                if (!row[c])
                    continue;
                for (dy = 0; dy < sy; dy++)
                    *font_huge(q, off + (DWORD)c * h + r * sy + dy) = row[c];
            }
        }
    }
    return TRUE;
}

/* the entry of base font xb scaled sx by sy: one a DC has already, or a
   new one */
static XP font_scaled(XP xb, int sx, int sy, WORD ppem, WORD xppem)
{
    XP xs;
    LPFONT s, b;
    XP __far *pp;
    for (pp = &scaled; (xs = *pp) != 0; pp = &s->next) {
        s = xptr(xs);
        if (s->base == xb && s->sx == sx && s->sy == sy && s->ppem == ppem && s->xppem == xppem) {
            *pp = s->next;              /* the most recently used first */
            s->next = scaled;
            scaled = xs;
            return xs;
        }
    }
    xs = xalloc(sizeof(FONTENT));
    if (!xs)
        return 0;
    s = xptr(xs);
    b = xptr(xb);
    mem_copy(s, b, sizeof(FONTENT));
    s->hRes = 0;
    s->hMem = 0;
    s->fi = 0;
    s->base = xb;
    s->sx = (BYTE)sx;
    s->sy = (BYTE)sy;
    s->ppem = ppem;
    s->xppem = xppem;
    s->bits = 0;
    s->next = scaled;
    scaled = xs;
    return xs;
}

LPFONT dc_font(LPDC dc)
{
    return dc->xFont ? (LPFONT)xptr(dc->xFont) : (LPFONT)0;
}

/* ---- device fonts (DDK: RealizeObject with OBJ_FONT) ----
   A driver may realize a font of its own for a LOGFONT: asked with no
   output object it gives the physical font's size (0: none, VGA's), then
   it fills the physical font, a FONTINFO, and the TEXTXFORM. GDI hands
   that FONTINFO and TEXTXFORM back to the driver's ExtTextOut, StrBlt and
   GetCharWidth, and takes the text metrics from its header. Adobe Type
   Manager provides its Type 1 fonts so, through the display driver's
   entries it hands GDI (ARCHITECTURE.md 11.13): on 3.1 Acrobat Reader's
   Helvetica and Times are ATM's (tmFirstChar 20h, tmDefaultChar 95h);
   w16 asked for the size only and drew TrueType Arial and Times New
   Roman, with other widths and another trademark sign. Device fonts are
   kept with the scaled copies (dropped when no DC has them, the most
   recent few kept), one for each PDEVICE and LOGFONT. */
typedef struct { LPVOID pdev; LOGFONT lf; TEXTXFORM tx; } DEVKEY;

static DEVKEY __far *dev_key(LPFONT f)
{
    return (DEVKEY __far *)((BYTE __far *)f->fi + f->devsize);
}

static XP dev_font(LPDC dc, const LOGFONT __far *lf)
{
    DRVREALIZE rz = (DRVREALIZE)dc->dev->fn[DRV_REALIZEOBJECT];
    TEXTXFORM tx;
    DWORD size;
    HGLOBAL h;
    BYTE __far *p;
    LPFONTINFO fi;
    DEVKEY __far *k;
    LPFONT f;
    XP x;
    WORD i;
    for (x = scaled; x; x = f->next) {
        f = xptr(x);
        if (f->dev) {
            const BYTE __far *a, __far *b;
            k = dev_key(f);
            if (k->pdev != dc->lpPDevice)
                continue;
            a = (const BYTE __far *)&k->lf;
            b = (const BYTE __far *)lf;
            for (i = 0; i < sizeof(LOGFONT) && a[i] == b[i]; i++)
                ;
            if (i == sizeof(LOGFONT))
                return x;
        }
    }
    if (!rz)
        return 0;
    mem_set(&tx, 0, sizeof tx);
    /* (the size in AX: Adobe Type Manager's leaves DX as it was) */
    size = LOWORD(rz(dc->lpPDevice, OBJ_FONT, (LPVOID)lf, 0, (TEXTXFORM __far *)&tx));
    if (!size || size < sizeof(FONTINFO) || size > 0xF000L)
        return 0;
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, size + sizeof(DEVKEY));
    p = h ? GlobalLock(h) : 0;
    if (!p) {
        if (h)
            GlobalFree(h);
        return 0;
    }
    mem_set(&tx, 0, sizeof tx);
    /* (its result not looked at, as for pens and brushes: dc.c) */
    rz(dc->lpPDevice, OBJ_FONT, (LPVOID)lf, p, (TEXTXFORM __far *)&tx);
    if (!(x = xalloc(sizeof(FONTENT)))) {
        GlobalUnlock(h);
        GlobalFree(h);
        return 0;
    }
    f = xptr(x);
    mem_set(f, 0, sizeof(FONTENT));
    fi = (LPFONTINFO)p;
    f->hMem = h;
    f->fi = fi;
    f->dev = 1;
    f->devsize = (WORD)size;
    k = dev_key(f);
    k->pdev = dc->lpPDevice;
    mem_copy(&k->lf, lf, sizeof(LOGFONT));
    k->tx = tx;
    /* (dfFace: the name's offset in the physical font) */
    if (fi->dfFace && fi->dfFace < size)
        for (i = 0; i < LF_FACESIZE - 1 && fi->dfFace + i < size && p[(WORD)fi->dfFace + i]; i++)
            f->face[i] = p[(WORD)fi->dfFace + i];
    gdi_log("dev_font: ");
    gdi_log(lf->lfFaceName);
    gdi_log(" -> ");
    gdi_log(f->face);
    gdi_log("\r\n");
    /* only a font of the face asked (or of any face, none asked): a
       driver that realizes every LOGFONT (a printer's) does not take the
       place of the TrueType and raster faces (UNVERIFIED: 3.1's mapper
       weighs device fonts against GDI's; Adobe Type Manager's faces are
       the ones asked). A device that cannot draw GDI's fonts (dpText
       without TC_RA_ABLE) has its own for any face (PRT with TTY.DRV on
       3.1's GDI) */
    if ((dc->dev->info.dpText & 0x2000) && lf->lfFaceName[0] && str_icmp(f->face, lf->lfFaceName)) {
        xfree(x);
        GlobalUnlock(h);
        GlobalFree(h);
        return 0;
    }
    f->height = fi->dfPixHeight;
    f->avgWidth = fi->dfAvgWidth;
    f->weight = fi->dfWeight;
    f->italic = fi->dfItalic;
    f->underline = fi->dfUnderline;
    f->strikeout = fi->dfStrikeOut;
    f->charset = fi->dfCharSet;
    f->pitch = fi->dfPitchAndFamily;
    f->sx = f->sy = 1;
    f->bits = 1;
    f->next = scaled;
    scaled = x;
    return x;
}

static LOGFONT __far *first_lf;         /* (dev_first_font's callback's) */

/**
 * @brief EnumDFonts' callback for dev_first_font: the first font kept.
 * @return 0: no more
 */
static int __far __pascal __loadds first_cb(const LOGFONT __far *lf, const void __far *tm,
                                            WORD type, LPVOID data)
{
    (void)tm, (void)type, (void)data;
    mem_copy(first_lf, lf, sizeof(LOGFONT));
    first_lf = 0;
    return 0;
}

/**
 * @brief The first device font a DC's driver enumerates.
 * @param dc the DC
 * @param lf receives its LOGFONT
 * @return TRUE when there is one
 */
static BOOL dev_first_font(LPDC dc, LOGFONT __far *lf)
{
    DRVENUMDFONTS en = (DRVENUMDFONTS)dc->dev->fn[DRV_ENUMDFONTS];
    if (!en)
        return FALSE;
    first_lf = lf;
    en(dc->lpPDevice, 0, (FARPROC)first_cb, 0);
    if (first_lf) {
        first_lf = 0;
        return FALSE;
    }
    return TRUE;
}

LPFONT font_realize(LPDC dc)
{
    LPFONTOBJ fo = obj_sel(dc->hFont, FONT_MAGIC);
    XP x;
    LPFONT f;
    LOGFONT lf;
    int i, dh, dw, dwdev, lw, sx, sy;
    BOOL dflt;
    if (!fo)
        return 0;
    /* the height and width in device units (GD5 on 3.1: in MM_LOMETRIC
       and anisotropic modes the font is chosen by its size on the
       device; a negative height stays a character height) */
    dh = fo->lf.lfHeight;
    dw = fo->lf.lfWidth;
    /* a stock font keeps its size in device units (GD8 on 3.1: the
       default System font at 2:1 is System 16, not 16 x 2; GD5: MM_LOMETRIC
       too). UNVERIFIED for the stock fonts other than SYSTEM_FONT */
    for (i = 10; i < 20 && stock[i] != dc->hFont; i++)
        ;
    /* ... and its LOGFONT's width is not asked for (FN1 on 3.1:
       ANSI_VAR_FONT, Helv 12 x 9, is MS Sans Serif's 13-pixel font,
       average width 5, not one scaled to 9) */
    /* (a printer's device font is asked with it: PR1 on 3.1, ANSI_FIXED_FONT
       on the PostScript driver is its Courier 12 by 9) */
    dwdev = dw;
    if (i < 20)
        dw = 0;
    lw = dw;
    if (dc->mapMode != 1 && i == 20) {
        int v = dc_scale_y(dc, dh);
        v = v < 0 ? -v : v;
        dh = dh < 0 ? -v : v;
        v = dc_scale_x(dc, dw);
        dw = v < 0 ? -v : v;
    }
    if (dc->xFont && dc->hFontOf == dc->hFont && dc->lpPDevOfFont == dc->lpPDevice &&
        dc->fontHt == dh && dc->fontWd == dw)
        return xptr(dc->xFont);
    /* the object's block ends after the face name */
    mem_set(&lf, 0, sizeof lf);
    mem_copy(&lf, &fo->lf, LF_FIXEDPART);
    lf.lfHeight = dh;
    lf.lfWidth = dw;
    for (i = 0; i < LF_FACESIZE - 1 && fo->lf.lfFaceName[i]; i++)
        lf.lfFaceName[i] = fo->lf.lfFaceName[i];
    /* a printer's System and device default fonts are its own default
       font (PR1 on 3.1: the PostScript driver's Courier at 10 points,
       for SYSTEM_FONT and DEVICE_DEFAULT_FONT both): asked of the driver
       with no face and no size */
    dflt = (dc->flags & DCF_PRINTER) && (dc->hFont == stock[13] || dc->hFont == stock[14]);
    if (dflt) {
        lf.lfHeight = lf.lfWidth = 0;
        lf.lfFaceName[0] = 0;
    } else if (dc->flags & DCF_PRINTER)
        lf.lfWidth = dwdev;
    /* the driver first: a device font (none on VGA: RealizeObject gives
       0) */
    sx = sy = 1;
    x = dev_font(dc, &lf);
    /* a driver with no font for no face (Microsoft's PostScript driver):
       its first device font as it enumerates it (UNVERIFIED what 3.1's
       mapper weighs) */
    if (!x && dflt && dev_first_font(dc, &lf))
        x = dev_font(dc, &lf);
    lf.lfWidth = dw;
    /* a printer without a font of its own (Epson's: PRT with ESCP.DRV on
       3.1's GDI): a fixed one, Courier New at 12 points, ten an inch */
    if (!x && dflt) {
        lf.lfPitchAndFamily = 0x31;     /* FIXED_PITCH | FF_MODERN */
        lstrcpy(lf.lfFaceName, "Courier New");
    }
    /* lfHeight 0: a 12-point character height (GD11 on 3.1: 16 pixels
       on VGA, MS Sans Serif's 20-pixel font) */
    if (!x)
        x = font_map(&lf, -mul_div(12, dc->dev->info.dpLogPixelsY, 72), &sx, &sy);
    if (!x)
        return 0;
    if (((LPFONT)xptr(x))->dev) {
        /* (as the driver made it) */
    } else if (((LPFONT)xptr(x))->tt) {
        /* TrueType: a size of its own, at the ppem the height asks */
        WORD xppem;
        int ppem = tt_ppem(x, lf.lfHeight ? lf.lfHeight : -mul_div(12, dc->dev->info.dpLogPixelsY, 72),
                           lf.lfWidth, &xppem);
        /* italic a font lacks: the outline slanted (GD11 on 3.1: tmItalic
           FFh and no overhang, unlike a raster font's) */
        int sim = lf.lfItalic && !((LPFONT)xptr(x))->italic;
        /* dots that are not square (a 9-pin printer's 120 by 216 an inch):
           without a width asked, as wide as the height means there (PRT on
           3.1's GDI) */
        if (!lf.lfWidth && dc->dev->info.dpLogPixelsX != dc->dev->info.dpLogPixelsY)
            xppem = mul_div(ppem, dc->dev->info.dpLogPixelsX, dc->dev->info.dpLogPixelsY);
        x = font_scaled(x, sim ? 2 : 1, fo->lf.lfEscapement % 3600 ? 2 : 1, (WORD)(ppem < 1 ? 1 : ppem), xppem);
        if (!x)
            return 0;
    } else if (font_vector(xptr(x))) {
        /* a vector font: a size of its own too, of cell height and width,
           in logical units (vector.c) */
        WORD aw;
        int h;
        if (!font_info(x))
            return 0;
        h = vec_size(xptr(x), fo->lf.lfHeight ? fo->lf.lfHeight : -mul_div(12, dc->dev->info.dpLogPixelsY, 72),
                     lw, dc, &aw);
        if (!(x = font_scaled(x, 1, 1, (WORD)h, aw)))
            return 0;
    } else if (sx > 1 || sy > 1) {
        x = font_scaled(x, sx, sy, 0, 0);
        if (!x)
            return 0;
    }
    f = xptr(x);
    gdi_log("font_realize: ");
    gdi_log(lf.lfFaceName);
    gdi_loghex(" -> height", f->height);
    gdi_loghex(" x", sx);
    gdi_loghex(" y", sy);
    gdi_log(f->face);
    gdi_log("\r\n");
    if (!font_info(x)) {
        f = xptr(x);
        if (f->base)
            scaled_reap();
        return 0;
    }
    dc->xFont = x;
    dc->hFontOf = dc->hFont;
    dc->lpPDevOfFont = dc->lpPDevice;
    dc->fontHt = dh;
    dc->fontWd = dw;
    /* perhaps the last DC of a removed font or of a scaled copy */
    font_reap();
    return xptr(x);
}

/* the TEXTXFORM the driver gets for the DC's realized font f */
void font_xform(LPDC dc, LPFONT f, TEXTXFORM __far *tx)
{
    LPFONTOBJ fo = obj_sel(dc->hFont, FONT_MAGIC);
    LPFONTINFO fi = f->fi;
    if (f->dev) {                       /* a device font's, the driver's */
        *tx = dev_key(f)->tx;
        return;
    }
    mem_set(tx, 0, sizeof *tx);
    tx->txfHeight = fi->dfPixHeight;
    tx->txfWidth = fi->dfAvgWidth;
    tx->txfWeight = fi->dfWeight;
    /* bold by the driver (dpText TC_EA_DOUBLE: doubling the weight):
       3.1's dialogs show MS Sans Serif 8 bold, which SSERIFE.FON lacks.
       GD11 on 3.1: from a weight 200 above the font's (600 for a 400
       font, 900 for System's 700), the weight then the font's + 300
       (700, 1000), scaled or not. UNVERIFIED: the TEXTXFORM's weight
       (tmWeight shows it) */
    if (font_vector(f)) {               /* (drawn twice by GDI: vector.c) */
        if (fo && fo->lf.lfWeight > 550) {
            tx->txfWeight = 700;
            tx->txfAccelerator |= 0x0200;
            tx->txfOverhang = vec_bold(f);
        }
    } else if (fo && fo->lf.lfWeight >= fi->dfWeight + 200 &&
        (dc->dev->info.dpText & 0x0200)) {
        tx->txfWeight = fi->dfWeight + 300;
        tx->txfAccelerator |= 0x0200;
        tx->txfOverhang = 1;
    }
    /* GD10 (GD1's log) on 3.1: italic, underline and strike-out the font
       lacks are asked with 400h, 800h and 1000h in txfAccelerator (VGA's
       dpText has none of them, so GDI draws them itself: text.c);
       txfItalic is 1, txfUnderline and txfStrikeOut FFh, and the italic
       overhang, (dfPixHeight - 1) / 2, is added to the emboldening's */
    if (fo && fo->lf.lfItalic && !fi->dfItalic) {
        tx->txfItalic = 1;
        tx->txfAccelerator |= 0x0400;
        tx->txfOverhang += font_italic_overhang(fi, tx);
    }
    if (fo && fo->lf.lfUnderline && !fi->dfUnderline) {
        tx->txfUnderline = (char)0xFF;
        tx->txfAccelerator |= 0x0800;
    }
    if (fo && fo->lf.lfStrikeOut && !fi->dfStrikeOut) {
        tx->txfStrikeOut = (char)0xFF;
        tx->txfAccelerator |= 0x1000;
    }
}

/* the italic overhang GDI adds to extents and character widths (0: not
   simulated) */
int font_italic_overhang(LPFONTINFO fi, const TEXTXFORM __far *tx)
{
    return !(tx->txfAccelerator & 0x0400) ? 0 : (fi->dfPixHeight - !(fi->dfType & 1)) / 2;
}

/* ---- enumeration: EnumFonts, EnumFontFamilies ---- */

/* A font's .FNT header (dfVersion to dfReserved, 71h bytes) as its
   module's FONTDIR has it: what enumeration reports of a raster or
   vector font, without loading the font itself. 0: not found. */
static int fontdir_header(LPFONT f, BYTE __far *hdr)
{
    HINSTANCE h = f->hMod;
    WORD id = f->resId, n, i;
    HRSRC r = find_fontdir(h);
    HGLOBAL g;
    BYTE __far *p;
    int found = 0;
    if (!r || !(g = LoadResource(h, r)))
        return 0;
    p = LockResource(g);
    if (p) {
        n = *(WORD __far *)p;
        p += 2;
        for (i = 0; i < n; i++) {
            if (*(WORD __far *)p == id) {
                mem_copy(hdr, p + 2, 0x71);
                found = 1;
                break;
            }
            p += 2 + 0x71;
            while (*p)                  /* the device name, then the face */
                p++;
            p++;
            while (*p)
                p++;
            p++;
        }
        GlobalUnlock(g);
    }
    FreeResource(g);
    return found;
}

/* ENUMLOGFONT and NEWTEXTMETRIC (SDK): what EnumFontFamilies' callback
   gets; EnumFonts' gets their first parts, LOGFONT and TEXTMETRIC */
typedef struct {
    LOGFONT lf;
    char full[64], style[32];
} ENUMLF;
typedef struct {
    TEXTMETRIC tm;
    WORD ntm[5];                        /* ntmFlags (a DWORD), ntmSizeEM,
                                           ntmCellHeight, ntmAvgWidth */
} ENUMTM;
typedef int (__far __pascal *ENUMFONTPROC)(ENUMLF __far *, ENUMTM __far *, int, DWORD);

#define RASTER_FONTTYPE 1
#define TRUETYPE_FONTTYPE 4

/* the entries enumeration lists: raster and vector fonts (pass 0), then
   TrueType ones (pass 1) */
static int enum_listed(LPFONT f, int pass)
{
    if (pass)
        return f->tt && tt_usable(f);
    return !f->tt && f->height && !(f->type & 4);
}

/* whether entry x is the one a family list (no face asked) shows of its
   face: a face TrueType has is shown as its first TrueType entry, after
   the raster and vector faces, each shown as its first entry, in the
   order the fonts were added (FN1 on 3.1: Symbol, a raster and a
   TrueType face, comes last, as its TrueType entry; System, Fixedsys,
   Terminal, then WIN.INI [fonts]' raster and vector faces, then the
   TrueType ones) */
static int enum_first(XP x, int pass)
{
    LPFONT f = xptr(x), g;
    XP y;
    if (!pass)
        for (y = fonts; y; y = g->next) {
            g = xptr(y);
            if (!str_icmp(g->face, f->face) && enum_listed(g, 1))
                return 0;               /* shown as TrueType */
        }
    for (y = fonts; y != x; y = g->next) {
        g = xptr(y);
        if (!str_icmp(g->face, f->face) && enum_listed(g, pass))
            return 0;                   /* an earlier entry of the face */
    }
    return 1;
}

/* EnumFonts and EnumFontFamilies, as GD14 and FN1 show 3.1's (tests/
   gdi/gd14ref.txt, tests/fonts/fn1ref.txt):
   - no face (NULL): one entry a face; a face: every font of it (each
     size of a raster face, each style of a TrueType one; a face both
     have: the raster sizes, then the TrueType styles), the name matched
     without regard to case, or through WIN.INI [FontSubstitutes] ("Helv"
     lists MS Sans Serif's sizes, named "Helv" as asked); "" none.
   - the callback gets the LOGFONT (lfHeight tmHeight, lfWidth
     tmAveCharWidth, lfOutPrecision 1 raster, 3 vector and TrueType,
     lfClipPrecision 2, lfQuality 1, lfPitchAndFamily the family with
     VARIABLE_PITCH or FIXED_PITCH) and TEXTMETRIC, in the DC's logical
     units (MM_LOMETRIC, anisotropic), the type (raster 1, vector 0,
     TrueType 4) and the caller's data; EnumFontFamilies' ENUMLOGFONT and
     NEWTEXTMETRIC have the full name, style and NEWTEXTMETRIC's fields
     for TrueType fonts (for others 3.1 leaves them as memory was).
   - a callback's 0 ends it; the return is the last callback's value, 1
     when nothing was listed, 0 for a metafile DC or no DC.
   - every DC alike: screen, memory, CreateDC and CreateIC of the
     display. TrueType fonts at 24 points of the device (32 pixels per
     em at 96 dpi). A printer's DC has its own before these. */

/* the entry after x, whose place in the table was pos: when a callback
   ran (called), x may have been removed (then the entry now at its
   place: x's next is on fonts_gone) */
static XP enum_next(XP x, WORD *pos, int called)
{
    XP y;
    WORD i = 0;
    if (called) {
        for (y = fonts; y && y != x; y = ((LPFONT)xptr(y))->next)
            i++;
        if (!y) {
            for (y = fonts, i = 0; y && i < *pos; y = ((LPFONT)xptr(y))->next)
                i++;
            return y;                   /* (*pos stays the place) */
        }
        *pos = i;
    }
    (*pos)++;
    return ((LPFONT)xptr(x))->next;
}

/* one entry for enum_fonts1: font x (TrueType when pass is 1) named
   name; 1 when the callback was called (its value in *r), 0 when the
   entry is not listed */
static int enum_entry(HDC hdc, XP x, int pass, LPCSTR name, FARPROC proc, DWORD data, int *r)
{
    LPDC dc = dc_get(hdc);
    ENUMLF elf;
    ENUMTM etm;
    BYTE hdr[0x71];
    WORD ax, ay;
    int i, type;
    *r = 0;
    if (!dc || !proc)
        return 0;
    ax = dc->dev->info.dpLogPixelsX;
    ay = dc->dev->info.dpLogPixelsY;
    mem_set(&elf, 0, sizeof elf);
    mem_set(&etm, 0, sizeof etm);
    if (pass) {
        if (!tt_enum(x, (WORD)mul_div(24, ay, 72), &etm.tm, etm.ntm, elf.full, elf.style))
            return 0;
        etm.tm.tmDigitizedAspectX = ax;
        etm.tm.tmDigitizedAspectY = ay;
        /* the face's pitch and family: TrueType's bits (vector,
           TrueType) whatever the .FOT says */
        etm.tm.tmPitchAndFamily |= 6;
        type = TRUETYPE_FONTTYPE;
    } else {
        if (!fontdir_header(xptr(x), hdr))
            return 0;
        etm.tm.tmHeight = *(short *)(hdr + 88);
        etm.tm.tmAscent = *(short *)(hdr + 74);
        etm.tm.tmDescent = etm.tm.tmHeight - etm.tm.tmAscent;
        etm.tm.tmInternalLeading = *(short *)(hdr + 76);
        etm.tm.tmExternalLeading = *(short *)(hdr + 78);
        etm.tm.tmAveCharWidth = *(short *)(hdr + 91);
        etm.tm.tmMaxCharWidth = *(short *)(hdr + 93);
        etm.tm.tmWeight = *(short *)(hdr + 83);
        etm.tm.tmItalic = hdr[80];
        etm.tm.tmUnderlined = hdr[81];
        etm.tm.tmStruckOut = hdr[82];
        etm.tm.tmFirstChar = hdr[95];
        etm.tm.tmLastChar = hdr[96];
        etm.tm.tmDefaultChar = hdr[97] + hdr[95];
        etm.tm.tmBreakChar = hdr[98] + hdr[95];
        etm.tm.tmPitchAndFamily = hdr[90];
        etm.tm.tmCharSet = hdr[85];
        /* (as GetTextMetrics: X dfVertRes, Y dfHorizRes) */
        etm.tm.tmDigitizedAspectX = *(short *)(hdr + 70);
        etm.tm.tmDigitizedAspectY = *(short *)(hdr + 72);
        type = RASTER_FONTTYPE;
        if (*(short *)(hdr + 66) & 1) {
            /* FN1 on 3.1: a vector font's has TMPF_VECTOR (ROMAN.FON's
               11h is 13h) */
            etm.tm.tmPitchAndFamily |= 2;
            type = 0;
        }
    }
    dc = dc_get(hdc);
    if (!dc)
        return 0;
    tm_logical(dc, &etm.tm);
    elf.lf.lfHeight = etm.tm.tmHeight;
    elf.lf.lfWidth = etm.tm.tmAveCharWidth;
    elf.lf.lfWeight = etm.tm.tmWeight;
    elf.lf.lfItalic = etm.tm.tmItalic;
    elf.lf.lfUnderline = etm.tm.tmUnderlined;
    elf.lf.lfStrikeOut = etm.tm.tmStruckOut;
    elf.lf.lfCharSet = etm.tm.tmCharSet;
    elf.lf.lfOutPrecision = type == RASTER_FONTTYPE ? 1 : 3;
    elf.lf.lfClipPrecision = 2;
    elf.lf.lfQuality = 1;
    /* TEXTMETRIC's pitch bit is set for a variable pitch */
    elf.lf.lfPitchAndFamily = (etm.tm.tmPitchAndFamily & 0xF0) |
                              ((etm.tm.tmPitchAndFamily & 1) ? 2 : 1);
    for (i = 0; i < LF_FACESIZE - 1 && name[i]; i++)
        elf.lf.lfFaceName[i] = name[i];
    *r = ((ENUMFONTPROC)proc)(&elf, &etm, type, data);
    return 1;
}

static int enum_fonts1(HDC hdc, LPCSTR face, FARPROC proc, DWORD data)
{
    LPDC dc = dc_get(hdc);
    char asked[LF_FACESIZE], subst[LF_FACESIZE], name[LF_FACESIZE], own[LF_FACESIZE];
    LPCSTR p;
    XP x;
    WORD pos;
    int pass, r = 1, i, k, alias = 0, called = 0;
    if (!dc || !proc)
        return 0;
    if (face) {
        for (i = 0; i < LF_FACESIZE - 1 && face[i]; i++)
            asked[i] = face[i];
        asked[i] = 0;
        if (!asked[0])
            return 1;
        substitute(asked, subst);
        if ((alias = font_alias(asked, 0)) != 0)
            for (i = 0; i < LF_FACESIZE; i++)
                name[i] = alias_spelled[i];     /* as FontAliases spells it */
    }
    /* a printer's own fonts first, as its driver lists them (GD20, "enum":
       their type is DEVICE_FONTTYPE, the driver's to say) */
    if (dc->flags & DCF_PRINTER) {
        DRVENUMDFONTS en = (DRVENUMDFONTS)dc->dev->fn[DRV_ENUMDFONTS];
        if (en && !(r = (int)en(dc->lpPDevice, face, proc, (LPVOID)data)))
            return 0;
        r = 1;
    }
    for (pass = 0; pass < 2; pass++) {
        for (x = fonts, pos = 0; x; x = enum_next(x, &pos, called)) {
            LPFONT f = xptr(x);
            int named = 0;
            called = 0;
            if (!enum_listed(f, pass))
                continue;
            if (face) {
                if (!str_icmp(asked, f->face))
                    ;
                /* GD16 on 3.1: a substitute's name lists a raster or
                   vector face's fonts only ("Arial" substituted by a
                   TrueType face lists nothing); w16's font aliases
                   (font_alias) a TrueType face's too */
                else if (subst[0] && !str_icmp(subst, f->face) && (!pass || alias))
                    named = 1;          /* listed by the name asked */
                else
                    continue;
            } else if (!enum_first(x, pass))
                continue;
            /* (the font's face copied: the table may move before the
               callback; after it x may be gone: enum_next) */
            for (i = 0; i < LF_FACESIZE - 1 && f->face[i]; i++)
                own[i] = f->face[i];
            own[i] = 0;
            called = enum_entry(hdc, x, pass, !named ? (LPCSTR)own : pass ? (LPCSTR)name : (LPCSTR)asked,
                                proc, data, &k);
            if (!called)
                continue;
            if (!(r = k))
                return 0;
        }
    }
    /* w16's font aliases, no face asked: each after the fonts, as its
       TrueType face's first style, named the alias */
    for (p = face ? "" : font_aliases; *p; ) {
        for (i = 0; i < LF_FACESIZE - 1 && *p && *p != ','; i++, p++)
            name[i] = *p;
        name[i] = 0;
        while (*p && *p != ',')
            p++;
        if (*p)
            p++;
        if (!font_alias(name, subst))
            continue;
        for (x = fonts; x; x = ((LPFONT)xptr(x))->next) {
            LPFONT f = xptr(x);
            if (enum_listed(f, 1) && !str_icmp(subst, f->face) && enum_first(x, 1))
                break;
        }
        if (!x || !enum_entry(hdc, x, 1, name, proc, data, &k))
            continue;
        if (!(r = k))
            return 0;
    }
    return r;
}

static int enum_fonts(HDC hdc, LPCSTR face, FARPROC proc, DWORD data)
{
    int r;
    enum_depth++;
    r = enum_fonts1(hdc, face, proc, data);
    if (!--enum_depth && reap_later)
        font_reap();
    return r;
}

int GDIAPI EnumFonts(HDC hdc, LPCSTR face, FARPROC proc, DWORD data)      /* GDI.70 */
{
    return enum_fonts(hdc, face, proc, data);
}

/* Its own code, not EnumFonts': with the same body the compiler made the
   two one procedure, and Adobe Type Manager hooks each of them by its
   entry (ARCHITECTURE.md 11.13): its second hook found the first's jump
   there and ATM gave up. enum_family only tells them apart. */
static WORD enum_family;

int GDIAPI EnumFontFamilies(HDC hdc, LPCSTR face, FARPROC proc, DWORD data)  /* GDI.330 */
{
    int r;
    enum_family++;
    r = enum_fonts(hdc, face, proc, data);
    enum_family--;
    return r;
}
