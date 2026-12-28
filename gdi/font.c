/**
 * @file font.c
 * @brief Raster fonts: the font table, AddFontResource, the font mapper and
 *        realizing a DC's font.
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

#define RT_FONTDIR 7
#define RT_FONT 8
#define TC_RA_ABLE 0x2000               /* dpText: draws raster fonts (bold: TXF_BOLD's bit) */
#define FREE_NEVER 0xFF                 /* FONTENT.adds at its most */
#define SEM_NOOPENFILEERRORBOX 0x8000

/* LOGFONT's values */
#define ANSI_CHARSET 0
#define DEFAULT_CHARSET 1
#define SYMBOL_CHARSET 2
#define FIXED_PITCH 1
#define VARIABLE_PITCH 2
#define PITCH_MASK 3
#define FF_ROMAN 0x10
#define FF_MODERN 0x30
#define FF_SCRIPT 0x40
#define FF_MASK 0xF0
#define OUT_STROKE_PRECIS 3
#define OUT_TT_PRECIS 4
#define OUT_TT_ONLY_PRECIS 7
#define PROOF_QUALITY 2
#define FW_NORMAL 400
#define FW_BOLD 700

/* dfType, dfPitchAndFamily (TEXTMETRIC's too) */
#define PF_VECTOR 1
#define PF_BITS_IS_ADDRESS 4
#define TMPF_VARIABLE 1                 /* (named TMPF_FIXED_PITCH: set for a variable one) */
#define TMPF_VECTOR 2
#define TMPF_TRUETYPE 4

/* the start of a .FNT file, before its FONTINFO */
typedef struct {
    WORD dfVersion;
    DWORD dfSize;
    char dfCopyright[60];
} FNTHEAD;

/* a character's bitmap: 2.x and 3.x */
typedef struct { WORD width, off; } GLYPH2;
typedef struct { WORD width; DWORD off; } GLYPH3;

/* a .FNT file: the header's two versions, each with its characters after it */
typedef struct { FNTHEAD head; FONTINFOP fi; GLYPH2 glyph[1]; } FNT2;
typedef struct {
    FNTHEAD head;
    FONTINFOP fi;
    DWORD dfFlags;
    BYTE rest[26];
    GLYPH3 glyph[1];
} FNT3;
typedef FNT2 __far *LPFNT2;
typedef FNT3 __far *LPFNT3;
#define FNT2_HEAD 0x76                  /* bytes before the characters */
#define FNT3_HEAD 0x94
#define DFF_FIXED 1
#define DFF_PROPORTIONAL 2
/** The .FNT file a FONTINFO is in. */
#define FNT_OF(fi) ((LPFNT3)((BYTE __far *)(fi) - sizeof(FNTHEAD)))
typedef char fnt_size_check[sizeof(FNT2) == FNT2_HEAD + 4 && sizeof(FNT3) == FNT3_HEAD + 6 ? 1 : -1];

/* a FONTDIR resource's entry: the font's resource number, its header up to
   dfReserved, then the device's name and the face, each with a zero */
typedef struct { WORD ordinal; FNTHEAD head; FONTINFOP fi; } DIRENT;
typedef DIRENT __far *LPDIRENT;
#define DIR_HEADER 0x71                 /* the header's bytes there */
#define DIR_FI (DIR_HEADER - sizeof(FNTHEAD))   /* ... of its FONTINFO */

/* the font table: FONTENTs in GDI's heaps (heap.c), linked by XP */
XP fonts;

/** An entry's font. */
#define FONT(x) ((LPFONT)xptr(x))
/** All fonts of the table, one after the other. */
#define EACH_FONT(x) for (x = fonts; x; x = FONT(x)->next)

/* ---- small things ---- */

/** @brief Copies a face name, cut to what a LOGFONT holds. */
static void face_copy(char __far *to, LPCSTR from)
{
    int i;
    for (i = 0; i < LF_FACESIZE - 1 && from[i]; i++)
        to[i] = from[i];
    to[i] = 0;
}

/** @brief Frees a locked global block, if there is one. */
static void block_free(HGLOBAL h)
{
    if (h) {
        GlobalUnlock(h);
        GlobalFree(h);
    }
}

/** @brief A 12-point character height in the device's dots, negative as in a LOGFONT. */
static int twelve_points(LPDC dc)
{
    return -mul_div(12, dc->dev->info.dpLogPixelsY, 72);
}

/* ---- the font table: a module's fonts ---- */

/**
 * @brief The name of a module's first FONTDIR resource, looked up in the
 *        resource table of the module database, KERNEL's in-memory copy of
 *        the NE header (Pietrek ch. 3; the NE format): it varies
 *        (VGASYS.FON: the integer 40h).
 * @param ne   the module database
 * @param name receives a name that is not a number, 64 characters
 * @return it, or NULL: the module has none
 */
static LPCSTR fontdir_name(const BYTE __far *ne, char *name)
{
    const BYTE __far *rt = ne + *(const WORD __far *)(ne + 0x24), __far *p;
    if (ne[0] != 'N' || ne[1] != 'E' || *(const WORD __far *)(ne + 0x24) == *(const WORD __far *)(ne + 0x26))
        return 0;
    /* (a type: its number, its resources, a DWORD, then 12 bytes for each) */
    for (p = rt + 2; *(const WORD __far *)p; p += 8 + 12 * *(const WORD __far *)(p + 2)) {
        WORD id;
        int n;
        if (*(const WORD __far *)p != (0x8000 | RT_FONTDIR) || !*(const WORD __far *)(p + 2))
            continue;
        id = *(const WORD __far *)(p + 8 + 6);
        if (id & 0x8000)
            return MAKEINTRESOURCE(id & 0x7FFF);
        n = min(rt[id], 63);
        mem_copy(name, rt + id + 1, n);
        name[n] = 0;
        return name;
    }
    return 0;
}

/** @brief A module's FONTDIR resource, 0 for none. */
static HRSRC find_fontdir(HINSTANCE h)
{
    HMODULE hm = GetModuleHandle((LPCSTR)MAKELP(0, h));
    BYTE __far *ne = hm ? GlobalLock(hm) : 0;
    char buf[64];
    LPCSTR name;
    HRSRC r = 0;
    if (ne) {
        name = fontdir_name(ne, buf);
        if (name)
            r = FindResource(h, name, MAKEINTRESOURCE(RT_FONTDIR));
        GlobalUnlock(hm);
    }
    return r ? r : FindResource(h, "FONTDIR", MAKEINTRESOURCE(RT_FONTDIR));
}

/**
 * @brief Opens a module's FONTDIR.
 * @param h the module
 * @param g receives the resource, for fontdir_close
 * @param n receives its entries
 * @return the first entry, or NULL: it has none
 */
static LPDIRENT fontdir_open(HINSTANCE h, HGLOBAL *g, WORD *n)
{
    HRSRC r = find_fontdir(h);
    WORD __far *p;
    *g = r ? LoadResource(h, r) : 0;
    if (!*g)
        return 0;
    p = LockResource(*g);
    if (!p) {
        FreeResource(*g);
        return 0;
    }
    *n = *p;
    return (LPDIRENT)(p + 1);
}

/** @brief Ends the use of a FONTDIR. */
static void fontdir_close(HGLOBAL g)
{
    GlobalUnlock(g);
    FreeResource(g);
}

/** @brief The string after a string. */
static LPCSTR after(LPCSTR s)
{
    while (*s++)
        ;
    return s;
}

/** @brief A FONTDIR entry's face name; the next entry comes after it. */
static LPCSTR dir_face(LPDIRENT e)
{
    return after((LPCSTR)e + sizeof(WORD) + DIR_HEADER);
}

/**
 * @brief A path's file name (after its last '\\', '/' or ':')
 */
static LPCSTR base_name(LPCSTR file)
{
    LPCSTR b = file;
    for (; *file; file++)
        if (*file == '\\' || *file == '/' || *file == ':')
            b = file + 1;
    return b;
}

/**
 * @brief Puts one font into the table, at its end: the mapper takes the first
 *        of equal candidates, in the order the fonts were added (GD11's test
 *        fonts on 3.1, ARCHITECTURE.md 11.10).
 * @param h    its module
 * @param e    its FONTDIR entry
 * @param file the module's file name (base_name's), or NULL
 * @return FALSE: no memory
 */
static BOOL font_add(HINSTANCE h, LPDIRENT e, LPCSTR file)
{
    LPFONTINFO fi = &e->fi;
    XP xf = xalloc(sizeof(FONTENT)), __far *pp;
    LPFONT f;
    int k;
    if (!xf)
        return FALSE;
    f = xptr(xf);
    f->hMod = h;
    f->adds = 1;
    f->resId = e->ordinal;
    f->type = fi->dfType;
    f->points = fi->dfPoints;
    f->il = fi->dfInternalLeading;
    f->italic = fi->dfItalic;
    f->underline = fi->dfUnderline;
    f->strikeout = fi->dfStrikeOut;
    f->weight = fi->dfWeight;
    f->charset = fi->dfCharSet;
    f->height = fi->dfPixHeight;
    f->pitch = fi->dfPitchAndFamily;
    f->avgWidth = fi->dfAvgWidth;
    f->first = fi->dfFirstChar;
    f->last = fi->dfLastChar;
    f->dflt = fi->dfDefaultChar;
    f->brk = fi->dfBreakChar;
    face_copy(f->face, dir_face(e));
    for (k = 0; file && k < sizeof f->file - 1 && file[k]; k++)
        f->file[k] = file[k];
    f->sx = f->sy = 1;
    tt_dirent(xf, h);                   /* a .FOT: TrueType (ttfont.c) */
    for (pp = &fonts; *pp; pp = &FONT(*pp)->next)
        ;
    *pp = xf;
    f = xptr(xf);
    gdi_log("font: ");
    gdi_log(f->face);
    gdi_loghex(" height", f->height);
    return TRUE;
}

/**
 * @brief Puts a module's fonts into the table.
 * @param h    the module
 * @param file its file name (base_name's), or NULL
 * @return how many
 */
static int font_add_module(HINSTANCE h, LPCSTR file)
{
    HGLOBAL g;
    WORD n;
    LPDIRENT e = fontdir_open(h, &g, &n);
    int added = 0;
    if (!e)
        return 0;
    for (; n && font_add(h, e, file); n--, added++)
        e = (LPDIRENT)after(dir_face(e));
    fontdir_close(g);
    return added;
}

/** @brief Loads one of the boot's font files. */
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

/** @brief Reads the font settings and loads the boot's fonts, as GDI starts. */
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
        for (x = fonts; x && FONT(x)->next; x = FONT(x)->next)
            ;
        font_load_boot(buf);
        x = x ? FONT(x)->next : fonts;
        if (x)
            face_copy(fixed_face, FONT(x)->face);
    }
    font_load_boot("OEMFONTS.FON");
}

/**
 * @brief Is a font of a file or a module?
 * @param f    the font
 * @param file the file's path, or a module handle (selector 0)
 */
static BOOL font_of(LPFONT f, LPCSTR file)
{
    if (!SELECTOROF(file))
        return f->hMod == (HINSTANCE)OFFSETOF(file);
    /* (an empty name is no file's: a module added by its handle has none) */
    return f->file[0] && !str_icmp(f->file, base_name(file));
}

/**
 * @brief AddFontResource.
 *
 * GD5 on 3.1: a file added again is not loaded again; it stays until
 * removed as many times. GD11: a file that is not there gives 0, without
 * KERNEL's "Cannot find" box.
 *
 * @param file the file, or a module handle (selector 0)
 * @return the fonts in it
 */
int GDIAPI AddFontResource(LPCSTR file)                            /* GDI.119 */
{
    HINSTANCE h;
    XP x;
    WORD mode;
    int n = 0;
    if (!file)
        return 0;
    EACH_FONT(x) {
        LPFONT f = FONT(x);
        if (font_of(f, file)) {
            n++;
            if (f->adds < FREE_NEVER)
                f->adds++;
        }
    }
    if (n)
        return n;
    if (!SELECTOROF(file))
        return font_add_module((HINSTANCE)OFFSETOF(file), 0);
    mode = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    h = LoadLibrary(file);
    SetErrorMode(mode);
    if (h < 32)
        return 0;
    n = font_add_module(h, base_name(file));
    if (!n)
        FreeLibrary(h);                 /* no fonts in it */
    return n;
}

/* ---- the font table: fonts that go ---- */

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

/** @brief Has any DC a font realized? */
static int dc_has(XP x)
{
    HDC l;
    LPDC dc;
    for (l = dc_first(); l && (dc = dc_get(l)) != 0; l = dc->hLink)
        if (dc->xFont == x)
            return 1;
    return 0;
}

/**
 * @brief A real font is in use while a DC has it or a scaled copy of it.
 */
static int font_in_use(XP x)
{
    XP s;
    if (dc_has(x))
        return 1;
    for (s = scaled; s; s = FONT(s)->next)
        if (FONT(s)->base == x && dc_has(s))
            return 1;
    return 0;
}

/**
 * @brief Scaled copies no DC has go, but for the keep most recently used (of
 * base font xb only, when xb is set: it is going)
 */
static void scaled_drop(int keep, XP xb)
{
    XP __far *pp = &scaled;
    int unused = 0;
    while (*pp) {
        XP xs = *pp;
        LPFONT s = xptr(xs);
        if ((!xb || s->base == xb) && !dc_has(xs) && ++unused > keep) {
            *pp = s->next;
            block_free(s->hMem);
            xfree(xs);
            pp = &scaled;               /* (xfree may have moved the heap) */
            unused = 0;
            continue;
        }
        pp = &s->next;
    }
}

/** @brief Frees the scaled copies there are too many of. */
static void scaled_reap(void)
{
    scaled_drop(SCALED_KEEP, 0);
}

/**
 * @brief The font's resources, its entry, and its module when it was the
 * removed module's last font.
 */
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
    block_free(f->hMem);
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

/**
 * @brief Frees the removed fonts and the scaled copies no DC uses any more.
 */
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

/**
 * @brief RemoveFontResource: undoes one AddFontResource; the last one takes
 *        the fonts out of the table. Each goes then, or with the last DC
 *        that has it realized (font_reap).
 * @param file the file, or a module handle (selector 0)
 * @return FALSE: it has no fonts in the table
 */
BOOL GDIAPI RemoveFontResource(LPCSTR file)                        /* GDI.136 */
{
    XP __far *pp = &fonts;
    BOOL found = FALSE;
    while (*pp) {
        XP xf = *pp;
        LPFONT f = FONT(xf);
        if (!font_of(f, file)) {
            pp = &f->next;
            continue;
        }
        found = TRUE;
        if (f->adds > 1) {
            f->adds--;
            pp = &f->next;
            continue;
        }
        *pp = f->next;
        f->unload = SELECTOROF(file) != 0;
        f->next = fonts_gone;
        fonts_gone = xf;
    }
    font_reap();
    return found;
}

/* ---- faces and their other names ---- */

static int enum_listed(LPFONT f, int pass);

/** @brief Is it one of 3.1's fonts for the lists, raster and vector or TrueType? */
static BOOL enum_any(LPFONT f)
{
    return enum_listed(f, 0) || enum_listed(f, 1);
}

/**
 * @brief The face to look for when one is asked: WIN.INI
 *        [FontSubstitutes]' for it, or itself. Only a face no installed font
 *        has is substituted (GD16 on 3.1: with Arial installed,
 *        Arial=Liberation Sans changes nothing; "Helv" is MS Sans Serif).
 * @param face the face asked
 * @param out  receives the face, LF_FACESIZE characters
 */
static void substitute(LPCSTR face, char *out)
{
    char name[LF_FACESIZE];
    XP x;
    face_copy(name, face);
    face_copy(out, name);
    if (!name[0])
        return;
    EACH_FONT(x)
        if (!str_icmp(FONT(x)->face, name) && enum_any(FONT(x)))
            return;
    GetProfileString("FontSubstitutes", name, name, out, LF_FACESIZE);
    if (str_icmp(out, name))
        return;
    /* names 3.1 knows without a line for them in WIN.INI (GD19, "names"):
       "Arial MT" and "ArialPS" are Arial, Windows 2's "TmsRmn" and "Tms Rmn"
       MS Serif, answered by the name asked */
    if (!str_icmp(name, "Arial MT") || !str_icmp(name, "ArialPS"))
        GetProfileString("FontSubstitutes", "Arial", "Arial", out, LF_FACESIZE);
    else if (!str_icmp(name, "TmsRmn") || !str_icmp(name, "Tms Rmn"))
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

/**
 * @brief A name in a comma-separated list, without regard to case.
 * @param list the list
 * @param name the name
 * @return where it is, or NULL
 */
static const char *list_find(const char *list, LPCSTR name)
{
    while (*list) {
        int i;
        for (i = 0; list[i] && list[i] != ',' && name[i] && (list[i] | 0x20) == (name[i] | 0x20); i++)
            ;
        if (!name[i] && (!list[i] || list[i] == ','))
            return list;
        while (*list && *list++ != ',')
            ;
    }
    return 0;
}

/**
 * @brief Is a name an alias of a TrueType face (font_aliases)? Then
 *        alias_spelled has it as the list spells it.
 * @param name   the name
 * @param target receives the TrueType face, or NULL
 * @return nonzero when it is
 */
int font_alias(LPCSTR name, char *target)
{
    char subst[LF_FACESIZE];
    const char *p = list_find(font_aliases, name);
    int i;
    XP x;
    if (!p)
        return 0;
    substitute(name, subst);            /* (an installed face: itself) */
    if (!str_icmp(subst, name))
        return 0;
    EACH_FONT(x)
        if (!str_icmp(FONT(x)->face, subst) && enum_listed(FONT(x), 1))
            break;
    if (!x)
        return 0;                       /* no TrueType face of it */
    for (i = 0; i < LF_FACESIZE - 1 && p[i] && p[i] != ','; i++)
        alias_spelled[i] = p[i];
    alias_spelled[i] = 0;
    if (target)
        face_copy(target, subst);
    return 1;
}

/**
 * @brief GetTextFace's name for the DC's realized font (GD16 on 3.1): the
 * face asked when WIN.INI [FontSubstitutes] gave the font's face and
 * the font is raster or vector ("Helv": "Helv"), the font's own face
 * when it is TrueType ("Arial" substituted by Liberation Sans:
 * "Liberation Sans"), but a w16 font alias's name (font_alias)
 */
LPCSTR font_text_face(LPDC dc)
{
    static char asked[LF_FACESIZE];
    char subst[LF_FACESIZE];
    LPFONTOBJ fo = obj_sel(dc->hFont, FONT_MAGIC);
    LPFONT f = dc_font(dc);
    if (!fo || !f)
        return f ? f->face : "";
    face_copy(asked, fo->lf.lfFaceName);
    if (!asked[0] || !str_icmp(asked, f->face))
        return f->face;
    substitute(asked, subst);
    if (str_icmp(subst, f->face))
        return f->face;
    if (!f->tt)
        return asked;
    return font_alias(asked, 0) ? alias_spelled : f->face;
}

/* ---- the mapper: a font's penalty ----

   The rules for raster fonts, as GD11 found them on 3.1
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

/* a request, ready for the penalties */
typedef struct {
    LOGFONT lf;
    char face[LF_FACESIZE];             /* the face to look for, "" for any */
    int h;                              /* the height, never 0 */
    BOOL known;                         /* some font has the face asked */
} REQUEST;

/* how a font would be taken */
typedef struct {
    int sx, sy;                         /* the factors across and down */
    BOOL exact;                         /* a raster font of exactly the size asked, in a
                                           character set the request takes */
    BOOL small;                         /* a TrueType font below 10 pixels per em */
} MATCH;

#define NO_CANDIDATE 0x7FFFFFFFL
#define FACE_RASTER 10000               /* another face than the one asked */
#define FACE_TRUETYPE 9924

/** @brief A number without its sign. */
static long distance(long d)
{
    return d < 0 ? -d : d;
}

/**
 * @brief The factor across for a width asked.
 * @param w  the width
 * @param aw the font's average width
 * @return 1 to 5
 */
static int xfor(int w, int aw)
{
    int x, best = 1;
    long bp = NO_CANDIDATE;
    for (x = 1; x <= 5; x++) {
        long p = 2 * distance((long)aw * x - w) + (x > 1);
        if (p <= bp) {
            bp = p;
            best = x;
        }
    }
    return best;
}

/** @brief The penalty for the weight and italic. */
static long pen_style(const REQUEST *q, LPFONT f)
{
    int weight = q->lf.lfWeight ? q->lf.lfWeight : FW_NORMAL;
    return 3 * distance((long)weight - f->weight) / 100 + (!q->lf.lfItalic != !f->italic ? 4 : 0);
}

/**
 * @brief The penalty for the character set, family, precision, pitch and
 *        face.
 *
 * GD11 on 3.1, TrueType: a face asked of a TrueType font is taken in any
 * character set ("Symbol" asked in ANSI or OEM is Symbol: map_request), and a
 * TrueType font of another face costs less than a raster font of the face but
 * another family scaled far ("System" asked as FF_ROMAN, -44, is Times New
 * Roman: System's would cost 9000 + 926) yet more than one scaled less
 * ("Small Fonts" -44 FF_ROMAN is its 8-pixel font x 5, 9000 + 846; "Courier"
 * -44 FF_ROMAN its 20 x 2, 9000 + 741), and one of the face asked 200 wide
 * ("Courier" 16 x 200 is Courier's 16-pixel font, 9925 here, a tie the
 * earlier entry wins; "System" x 200 is Arial: System's would cost 10425):
 * 9924, with TrueType's 1 below 9925 in all. One request is left ("Small
 * Fonts" 39 FF_ROMAN: 3.1 keeps Small Fonts at 9996): the scaling terms are a
 * fit (ARCHITECTURE.md 11.10).
 *
 * @param q     the request
 * @param f     the font
 * @param other the font is not of the face asked
 */
static long pen_kind(const REQUEST *q, LPFONT f, BOOL other)
{
    const LOGFONT *lf = &q->lf;
    int family = lf->lfPitchAndFamily & FF_MASK, own = f->pitch & FF_MASK;
    int pitch = lf->lfPitchAndFamily & PITCH_MASK;
    BOOL variable = f->pitch & TMPF_VARIABLE, vector = (f->type & PF_VECTOR) && !f->tt;
    long p = 0;
    if (lf->lfCharSet != f->charset && lf->lfCharSet != DEFAULT_CHARSET)
        p += 65000L;
    /* a family asked that is not the font's 9000, 8000 for a font of none
       (GD21, "vwin": "" FF_DECORATIVE is Wingdings); without a face 100 more
       between Roman, Swiss and Modern on one side and Script and Decorative
       on the other ("" OEM_CHARSET is Roman for FF_SWISS, Script for
       FF_DECORATIVE) */
    if (family && family != own) {
        p += own ? 9000 : 8000;
        if (own && !q->face[0] && (family >= FF_SCRIPT) != (own >= FF_SCRIPT))
            p += 100;
    }
    /* OUT_STROKE_PRECIS: a vector font where there is a choice; the other
       precisions but the default never one (GD21, "vmap", "vwin") */
    if (lf->lfOutPrecision == OUT_STROKE_PRECIS ? !vector : lf->lfOutPrecision && vector)
        p += 19000;
    /* OUT_TT_PRECIS: TrueType where there is a choice */
    if (lf->lfOutPrecision == OUT_TT_PRECIS && !f->tt)
        p += 8;
    /* the pitch counts for nothing in a TrueType font of the face asked
       (GD19, "fam": Arial with FIXED_PITCH is Arial) */
    if (!f->tt || !q->face[0] || other) {
        if (pitch == FIXED_PITCH && variable)
            p += 15000;
        if (pitch == VARIABLE_PITCH && !variable)
            p += 350;
    }
    if (other)
        p += f->tt ? FACE_TRUETYPE : FACE_RASTER;
    /* GD11 on 3.1, no face, default pitch: a fixed-pitch raster font of
       exactly the size asked loses to TrueType ("" -20 is Arial, not
       Courier's 20-pixel font; "" -12 Arial, not Fixedsys) but not to a
       variable one ("" -16 is MS Sans Serif). UNVERIFIED: how much */
    /* (but not when its family is asked: GD19, "" -20 FF_MODERN is Courier) */
    if (!pitch && !variable && !f->tt && family != own)
        p += 2;
    return p;
}

/**
 * @brief A TrueType font's penalty for the size and style: any size,
 *        exactly, at 1 more than a raster font of exactly the size asked
 *        (GD11 on 3.1, no face: "" -16 is MS Sans Serif's 20-pixel font, -20,
 *        which no raster font is unscaled, Arial; a raster font scaled or a
 *        pixel off costs far more).
 *
 * Small sizes (the size estimated from the FONTDIR: a cell height times the
 * em over ascent + descent). Below 10 pixels per em with a face asked:
 * font_map's second pass. No face: 2 or less costs more than a raster font a
 * pixel bigger (GD11: "" -2 FF_SWISS is Small Fonts' 3-pixel font; "" 4 and
 * "" -6 Arial).
 */
static long pen_truetype(const REQUEST *q, LPFONT f, MATCH *m)
{
    long p = 1 + pen_style(q, f), ppem = q->h;
    if (ppem < 0)
        ppem = -ppem;
    else if (f->height)
        ppem = ppem * f->points / f->height;
    m->small = ppem < 10;
    if (!q->face[0] && ppem <= 2)
        p += 800;
    /* a bold face for less than its weight is worse than the regular one
       made bolder (GD19, "wght": Arial 600 is Arial, emboldened, "" -16
       600 MS Sans Serif, but "" -16 600 italic Arial Italic) */
    if ((q->lf.lfWeight ? q->lf.lfWeight : FW_NORMAL) < f->weight && f->weight > FW_NORMAL)
        p += 10;
    return p;
}

/**
 * @brief A vector font's penalty for the size: any size exactly, yet the
 *        nearer its own the better (GD21, "vwin": "" OEM_CHARSET is Roman's
 *        32 dots up to 35, then Script's 37; "Terminal" is Script, not
 *        Terminal x 8, from 150). Less than a fixed font's 350 at 150 dots:
 *        "" FF_MODERN with VARIABLE_PITCH is Modern.
 * @param q     the request
 * @param want  the height asked
 * @param ref   the font's
 * @param other the font is not of the face asked
 */
static long pen_vector(const REQUEST *q, int want, int ref, BOOL other)
{
    int d = want > ref ? want - ref : ref - want;
    long p = d <= 100 ? 3 * d : 300 + (d - 100) / 4;
    if (want < ref)
        p += 3;
    /* a face no font has, with a cell height: rather TrueType's fixed
       font than Modern ("No Such Face", FF_MODERN) */
    if (other && !q->known && q->h > 0)
        p += 350;
    return p;
}

/**
 * @brief A raster font's penalty for the size, and its scale.
 * @param q     the request
 * @param f     the font
 * @param want  the height asked
 * @param ref   the font's
 * @param other the font is not of the face asked
 * @param m     receives the scale, and exact
 */
static long pen_raster(const REQUEST *q, LPFONT f, int want, int ref, BOOL other, MATCH *m)
{
    const LOGFONT *lf = &q->lf;
    int w = (int)distance(lf->lfWidth), x, y = (int)((4L * want + ref) / (4L * ref));
    long p = 0, d;
    BOOL proof = lf->lfQuality == PROOF_QUALITY;        /* never scaled (GD19, "qual") */
    y = proof ? 1 : min(max(y, 1), 8);
    if (want > ref && y > ref - 3)
        return NO_CANDIDATE;
    x = proof && w ? 1 : w ? xfor(w, f->avgWidth) : min(y, 5);
    d = (long)ref * y - want;
    m->sx = x;
    m->sy = y;
    m->exact = y == 1 && !d && !w &&
               (lf->lfCharSet == f->charset || lf->lfCharSet == DEFAULT_CHARSET);
    /* a raster font of another face, but of exactly the size asked, before
       a TrueType one (GD19, "fam": "MS Serif" -20 with
       FIXED_PITCH is Courier's 20-pixel font) */
    if (m->exact && other && q->known)
        p -= FACE_RASTER - FACE_TRUETYPE;
    if (d < 0)
        p += -150 * d + (y == 1);
    else if (d > 0)
        p += 600 + 150 * d;
    if (w)
        p += 50 * distance((long)f->avgWidth * x - w);
    if (x > 1)
        p += 60 + 15 * x;
    if (y > 1)
        p += y <= 5 ? 11 + 20 * y : y == 6 ? 600 : y == 7 ? 1100 : 1600;
    if (x != y)
        p += (x > y ? 410L * x / y : 410L * y / x) - 10;
    return p;
}

/**
 * @brief How far a font is from a request.
 * @param q the request
 * @param f the font
 * @param m receives how it would be taken
 * @return the penalty, or NO_CANDIDATE
 */
static long penalty(const REQUEST *q, LPFONT f, MATCH *m)
{
    long p, size;
    int ref, want;
    BOOL other = q->face[0] && str_icmp(q->face, f->face);
    m->sx = m->sy = 1;
    m->exact = m->small = FALSE;
    if (f->tt ? !tt_usable(f) : (f->type & PF_BITS_IS_ADDRESS) || !f->height)
        return NO_CANDIDATE;            /* TrueType off, or its .TTF not found */
    p = pen_kind(q, f, other);
    if (f->tt)
        return p + pen_truetype(q, f, m);
    if (q->h > 0) {
        want = q->h;
        ref = f->height;
    } else {
        want = -q->h;
        ref = f->height - f->il;
    }
    ref = max(ref, 1);
    size = f->type & PF_VECTOR ? pen_vector(q, want, ref, other)
                               : pen_raster(q, f, want, ref, other, m);
    return size == NO_CANDIDATE ? size : p + size + pen_style(q, f);
}

/* ---- the mapper: the choice ---- */

/* what face_has finds */
#define HAS_RASTER 1                    /* a raster (or vector) font of the face */
#define HAS_TRUETYPE 2
#define HAS_CHARSET 4                   /* one in the character set */
#define OTHER_CHARSET 8                 /* one of another face in it */
#define HAS_SYMBOL 16                   /* one in SYMBOL_CHARSET */
#define HAS_VECTOR 32

/**
 * @brief What the font table has of a face.
 * @param face the face
 * @param cs   a character set, DEFAULT_CHARSET for any
 * @return HAS_* and OTHER_CHARSET, added
 */
static int face_has(const char *face, int cs)
{
    int r = 0;
    XP x;
    EACH_FONT(x) {
        LPFONT f = FONT(x);
        BOOL here = cs == DEFAULT_CHARSET || cs == f->charset;
        if (!enum_any(f))
            continue;
        if (str_icmp(face, f->face)) {
            if (here)
                r |= OTHER_CHARSET;
            continue;
        }
        r |= f->tt ? HAS_TRUETYPE : HAS_RASTER;
        if (font_vector(f))
            r |= HAS_VECTOR;
        if (here)
            r |= HAS_CHARSET;
        if (f->charset == SYMBOL_CHARSET)
            r |= HAS_SYMBOL;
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
 * - OUT_TT_ONLY_PRECIS with a height: a face without a TrueType font is
 *   one no font has.
 *
 * @param q the request: its LOGFONT and the face to look for (substituted)
 *          changed, known set
 */
static void map_request(REQUEST *q)
{
    LOGFONT *lf = &q->lf;
    char *face = q->face;
    BOOL only = lf->lfOutPrecision == OUT_TT_ONLY_PRECIS && lf->lfHeight;
    int has;
    q->known = TRUE;
    if (!only && lf->lfOutPrecision == OUT_TT_ONLY_PRECIS)
        lf->lfOutPrecision = 0;
    if (!face[0] && !only)
        return;
    has = face_has(face, lf->lfCharSet);
    /* a PostScript printer's name for its symbol font (GD19, "names") */
    if (!(has & (HAS_RASTER | HAS_TRUETYPE)) &&
        (!str_icmp(face, "Zapf Dingbats") || !str_icmp(face, "ZapfDingbats"))) {
        face[0] = 0;
        lf->lfCharSet = SYMBOL_CHARSET;
        return;
    }
    if ((has & HAS_SYMBOL) && ((has & HAS_RASTER) || !str_icmp(face, "Symbol")))
        lf->lfCharSet = SYMBOL_CHARSET;
    else if ((has & (HAS_RASTER | HAS_TRUETYPE)) && !(has & HAS_CHARSET) && (has & OTHER_CHARSET)) {
        face[0] = 0;
        if (!only)
            return;
    }
    if (has & (only ? HAS_TRUETYPE : HAS_RASTER | HAS_TRUETYPE))
        return;
    q->known = FALSE;
    if (!lf->lfHeight || (lf->lfWeight != FW_NORMAL && lf->lfWeight != FW_BOLD) ||
        lf->lfCharSet > DEFAULT_CHARSET)
        face[0] = 0;
    else if (!(lf->lfPitchAndFamily & FF_MASK) && (lf->lfPitchAndFamily & PITCH_MASK) != FIXED_PITCH) {
        char def[LF_FACESIZE];
        substitute("Times New Roman", def);
        if (face_has(def, DEFAULT_CHARSET) & HAS_TRUETYPE)
            lstrcpy(face, def);
    }
}

/**
 * @brief The best font for a request.
 *
 * GD13 and GD11 on 3.1: a TrueType font chosen below 10 pixels per em for a
 * face asked gives way to a raster font of exactly the size in a character
 * set the request takes, whatever its face, the last such in the table
 * ("Arial" -7 is Small Fonts' 8-pixel font, -8 MS Serif's 10-pixel one, which
 * SMALLE.FON lists after Small Fonts' 10-pixel one; -6, which no raster font
 * is, and -10 are Arial; "Symbol" -9 is Symbol, no raster font of its
 * character set being 9).
 *
 * @param lf the request, in device units
 * @param h0 the height for one of 0
 * @param sx receives the factor across
 * @param sy ... and down
 * @return the font, or 0
 */
static XP font_map(const LOGFONT *lf, int h0, int *sx, int *sy)
{
    REQUEST q;
    MATCH m;
    XP x, best = 0, last_exact = 0;
    long bp = NO_CANDIDATE;
    BOOL small = FALSE;
    q.lf = *lf;
    q.h = lf->lfHeight ? lf->lfHeight : h0;
    substitute(lf->lfFaceName, q.face);
    if ((lf->lfPitchAndFamily & PITCH_MASK) == FIXED_PITCH && fixed_face[0] &&
        !str_icmp(q.face, "System"))
        face_copy(q.face, fixed_face);
    map_request(&q);
    *sx = *sy = 1;
    EACH_FONT(x) {
        long p;
        if (q.lf.lfOutPrecision == OUT_TT_ONLY_PRECIS && !FONT(x)->tt)
            continue;
        p = penalty(&q, FONT(x), &m);
        if (p < bp) {
            bp = p;
            best = x;
            small = m.small;
            *sx = m.sx;
            *sy = m.sy;
        }
        if (m.exact)
            last_exact = x;
    }
    if (small && q.face[0] && last_exact && !(face_has(q.face, DEFAULT_CHARSET) & HAS_VECTOR)) {
        *sx = *sy = 1;
        return last_exact;
    }
    return best;
}

/* ---- the font as the driver gets it ----

   A .FNT image at offset 0 of its own segment, FONTINFO at 42h,
   dfBitsPointer = selector:dfBitsOffset. VGA.DRV sets RC_BIGFONT, so GDI
   hands it Windows 3.x fonts only (DDK, GDIINFO): a 2.x raster font is
   converted. Observed (GD1, the System font): dfFlags 2
   (DFF_PROPORTIONAL), the 3.x header fields zero, the character table of
   3.x entries (width, 32-bit offset) at 94h, the bits right after it
   (dfBitsOffset 5DAh for 225 + 1 characters) and the face name moved by as
   much (dfFace 171Ah). */

static LPFONTINFO font_scale(LPFONT s, LPFONTINFO bf);

/** @brief A font's character table's entries: one more than it has characters. */
static WORD glyph_count(LPFONTINFO fi)
{
    return fi->dfLastChar - fi->dfFirstChar + 2;
}

/**
 * @brief Allocates a font's own image.
 * @param f    the font: hMem becomes the block, 0 without memory
 * @param size its bytes
 * @return the image, locked and zeroed, or NULL
 */
static LPFNT3 image_alloc(LPFONT f, DWORD size)
{
    LPFNT3 q;
    f->hMem = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, size);
    if (!f->hMem)
        return 0;
    q = GlobalLock(f->hMem);
    if (!q) {
        GlobalFree(f->hMem);
        f->hMem = 0;
    }
    return q;
}

/** @brief Points a font at its bits, which are in its own segment. */
static void bits_here(LPFONTINFO fi)
{
    LPFNT3 q = FNT_OF(fi);
    fi->dfBitsPointer = MAKELP(SELECTOROF(q), OFFSETOF(q) + (WORD)fi->dfBitsOffset);
}

/**
 * @brief A 2.x raster font made a 3.x one, in hMem.
 * @param f   the font
 * @param p   its resource
 * @param res the resource's bytes
 * @return the new image's FONTINFO; NULL: no memory, or a malformed file
 *         (characters, bits or the new size out of range): no font
 */
static LPFONTINFO font_convert(LPFONT f, LPFNT2 p, DWORD res)
{
    LPFONTINFO fi = &p->fi;
    WORD n = glyph_count(fi), i;
    DWORD oldBits = fi->dfBitsOffset, size = min(p->head.dfSize, res), newSize;
    DWORD newBits = FNT3_HEAD + (DWORD)n * sizeof(GLYPH3);
    long delta = (long)newBits - (long)oldBits;
    LPFNT3 q;
    if (!p->head.dfSize)
        size = res;
    newSize = size + delta;
    if (fi->dfLastChar < fi->dfFirstChar || oldBits > size ||
        oldBits < FNT2_HEAD + (DWORD)n * sizeof(GLYPH2) || newSize > 0xFFF0L)
        return 0;
    q = image_alloc(f, newSize);
    if (!q)
        return 0;
    mem_copy(q, p, FNT2_HEAD);
    q->head.dfVersion = 0x300;
    q->head.dfSize = newSize;
    q->dfFlags = fi->dfPitchAndFamily & TMPF_VARIABLE ? DFF_PROPORTIONAL : DFF_FIXED;
    for (i = 0; i < n; i++) {
        q->glyph[i].width = p->glyph[i].width;
        q->glyph[i].off = p->glyph[i].off + delta;
    }
    mem_copy((BYTE __far *)q + (WORD)newBits, (BYTE __far *)p + (WORD)oldBits, (WORD)(size - oldBits));
    q->fi.dfBitsOffset = newBits;
    if (q->fi.dfFace >= oldBits)
        q->fi.dfFace += delta;
    if (q->fi.dfDevice >= oldBits)
        q->fi.dfDevice += delta;
    return &q->fi;
}

/**
 * @brief Loads a font of a module.
 * @param f the font: hRes, or hMem for a converted one, holds it
 * @return its FONTINFO, or NULL
 */
static LPFONTINFO font_load(LPFONT f)
{
    HRSRC r = FindResource(f->hMod, MAKEINTRESOURCE(f->resId), MAKEINTRESOURCE(RT_FONT));
    LPFNT2 p;
    LPFONTINFO fi;
    if (!r)
        return 0;
    f->hRes = LoadResource(f->hMod, r);
    p = f->hRes ? LockResource(f->hRes) : 0;
    if (!p)
        return 0;
    fi = &p->fi;
    if (p->head.dfVersion < 0x300 && !(fi->dfType & PF_VECTOR)) {
        fi = font_convert(f, p, SizeofResource(f->hMod, r));
        GlobalUnlock(f->hRes);
        FreeResource(f->hRes);
        f->hRes = 0;
    }
    if (fi)
        bits_here(fi);
    return fi;
}

/**
 * @brief A font's FONTINFO, loaded or made the first time.
 * @param xf the font
 * @return it, or NULL
 */
static LPFONTINFO font_info(XP xf)
{
    LPFONT f = FONT(xf);
    LPFONTINFO fi;
    if (f->fi)
        return f->fi;
    if (!f->base)
        fi = font_load(f);
    else if (f->tt)                     /* a TrueType size */
        fi = tt_info(xf);
    else {                              /* a scaled copy, or a vector font's size */
        fi = font_info(f->base);
        f = FONT(xf);
        if (fi)
            fi = font_vector(f) ? vec_info(xf, fi) : font_scale(f, fi);
    }
    f = FONT(xf);
    f->fi = fi;
    return fi;
}

/** @brief The FONTINFO of the real font a scaled copy or a size is of. */
LPFONTINFO font_base_info(LPFONT f)
{
    return f->base ? font_info(f->base) : f->fi;
}

/** @brief A byte of a block over 64K. @param base an address in it @param off from there on */
BYTE __far *font_huge(BYTE __far *base, DWORD off)
{
    return huge_ptr(base, OFFSETOF(base) + off);
}

/**
 * @brief The scaled copy of a font as 3.1's GDI hands it to the driver
 *        (GD12, GD1's log, ARCHITECTURE.md 11.10): a 3.x font of its own.
 *
 * dfPoints, dfVertRes, dfAscent, the leadings and dfPixHeight times y,
 * dfHorizRes, dfPixWidth, the widths and dfWidthBytes times x, dfDevice 0;
 * the character table at 94h, the face name right after it, the bits after
 * the name (at an even offset); each character's bitmap as many columns as
 * the unscaled one's times x (8 pixels each, top first), every pixel an x by
 * y block. Unscaled fields (dfFlags and on) are the font's.
 *
 * Only the header and the table are made now; the bits (the block grown to
 * its whole size) when the font is drawn (font_bits): measuring a font 1000
 * pixels high (Clock does) needs no block of 800K.
 *
 * @param s  the copy, its factors set
 * @param bf the font
 * @return the copy's FONTINFO, or NULL: no memory
 */
static LPFONTINFO font_scale(LPFONT s, LPFONTINFO bf)
{
    LPFNT3 src = FNT_OF(bf), q;
    WORD n = glyph_count(bf), i, sx = s->sx, sy = s->sy, h = bf->dfPixHeight * sy, flen = 0;
    DWORD off, bits, face = FNT3_HEAD + (DWORD)n * sizeof(GLYPH3);
    LPFONTINFO fi;
    /* the face name, after the bits: past 64K in a font that big (as
       many characters as a LOGFONT's) */
    while (flen < LF_FACESIZE - 1 && *font_huge((BYTE __far *)src, bf->dfFace + flen))
        flen++;
    bits = (face + flen + 2) & ~1UL;
    q = image_alloc(s, bits);
    if (!q)
        return 0;
    mem_copy(q, src, FNT3_HEAD);
    fi = &q->fi;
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
    fi->dfFace = face;
    for (i = 0; i < flen; i++)
        ((BYTE __far *)q)[(WORD)face + i] = *font_huge((BYTE __far *)src, bf->dfFace + i);
    fi->dfBitsOffset = bits;
    off = bits;
    for (i = 0; i < n; i++) {
        WORD w = src->glyph[i].width;
        q->glyph[i].width = w * sx;
        q->glyph[i].off = off;
        off += (DWORD)((w + 7) >> 3) * sx * h;
    }
    q->head.dfVersion = 0x300;
    q->head.dfSize = off;               /* (with the bits) */
    bits_here(fi);
    s->bits = 0;
    return fi;
}

#define ROWMAX 64                       /* a scaled glyph's columns: 512 pixels */

/**
 * @brief One row of a glyph, each pixel sx times.
 * @param row   receives it, a byte a column
 * @param ncols its columns, at most ROWMAX
 * @param src   the glyph's font
 * @param at    the row's first byte there
 * @param bh    from one column's byte to the next's
 * @param w     the glyph's pixels
 * @param sx    the factor
 */
static void row_scale(BYTE *row, WORD ncols, BYTE __far *src, DWORD at, WORD bh, WORD w, WORD sx)
{
    WORD x, k, to, end;
    mem_set(row, 0, ncols);
    for (x = 0; x < w; x += 8, at += bh) {
        BYTE b = *font_huge(src, at);
        for (k = 0; b; k++, b <<= 1) {
            if (!(b & 0x80) || x + k >= w)
                continue;
            to = (x + k) * sx;
            end = min(to + sx, ncols * 8);
            for (; to < end; to++)
                row[to >> 3] |= (BYTE)(0x80 >> (to & 7));
        }
    }
}

/**
 * @brief One glyph of a scaled copy.
 * @param q   the copy's image, zeroed bits
 * @param to  the glyph there
 * @param src the font's image
 * @param g   the glyph there
 * @param bh  the font's height
 * @param sx  the factors
 * @param sy  ...
 */
static void glyph_scale(BYTE __far *q, DWORD to, BYTE __far *src, const GLYPH3 __far *g, WORD bh,
                        WORD sx, WORD sy)
{
    BYTE row[ROWMAX];
    WORD ncols = min(((g->width + 7) >> 3) * sx, ROWMAX), h = bh * sy, r, c, dy;
    for (r = 0; r < bh; r++, to += sy) {
        DWORD at = to;
        row_scale(row, ncols, src, g->off + r, bh, g->width, sx);
        for (c = 0; c < ncols; c++, at += h) {
            if (!row[c])
                continue;
            if (LOWORD(at) <= 0xFFFF - sy)      /* (sy rows in one segment) */
                mem_set(huge_ptr(q, at), row[c], sy);
            else
                for (dy = 0; dy < sy; dy++)
                    *(BYTE __far *)huge_ptr(q, at + dy) = row[c];
        }
    }
}

/**
 * @brief The bits of a font before it is drawn: a scaled copy's are made the
 *        first time (its block grows, so its FONTINFO may move: callers take
 *        f->fi again).
 * @param s the font
 * @return FALSE: no room for them (the table's offsets are past the block's
 *         end: the text cannot be drawn)
 */
BOOL font_bits(LPFONT s)
{
    LPFONTINFO bf;
    LPFNT3 src, q;
    WORD n, i;
    DWORD size;
    HGLOBAL hn;
    if (!s || !s->base || s->bits || !s->fi || s->tt || font_vector(s))
        return TRUE;
    bf = font_info(s->base);
    if (!bf)
        return TRUE;
    n = glyph_count(bf);
    src = FNT_OF(bf);
    size = FNT_OF(s->fi)->head.dfSize;
    GlobalUnlock(s->hMem);
    hn = GlobalReAlloc(s->hMem, size, GMEM_MOVEABLE | GMEM_ZEROINIT);
    if (hn)
        s->hMem = hn;
    q = GlobalLock(s->hMem);
    if (!q)
        return FALSE;                   /* (defensive: a moveable block's lock) */
    s->fi = &q->fi;
    bits_here(s->fi);
    if (!hn)
        return FALSE;                   /* no room (tried again next time) */
    s->bits = 1;
    for (i = 0; i < n; i++)
        glyph_scale((BYTE __far *)q, q->glyph[i].off, (BYTE __far *)src, &src->glyph[i],
                    bf->dfPixHeight, s->sx, s->sy);
    return TRUE;
}

/**
 * @brief The entry of a font at a scale or size: one there is already, now
 *        the most recently used, or a new one.
 * @param xb    the font
 * @param sx    the factor across (TrueType: 2 slanted)
 * @param sy    ... and down (TrueType: 2 turned)
 * @param ppem  a TrueType or vector font's size, else 0
 * @param xppem ... across
 * @return the entry, or 0: no memory
 */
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

/** @brief A DC's realized font, NULL for none. */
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

/** @brief What a device font was realized for. */
static DEVKEY __far *dev_key(LPFONT f)
{
    return (DEVKEY __far *)((BYTE __far *)f->fi + f->devsize);
}

/** @brief Are two blocks of n bytes the same? */
static BOOL same_bytes(const void __far *a, const void __far *b, WORD n)
{
    const BYTE __far *p = a, __far *q = b;
    while (n && *p == *q)
        n--, p++, q++;
    return !n;
}

/** @brief The device font there is already for a LOGFONT. @return its entry, or 0 */
static XP dev_find(LPDC dc, const LOGFONT *lf)
{
    XP x;
    for (x = scaled; x; x = FONT(x)->next) {
        LPFONT f = FONT(x);
        DEVKEY __far *k;
        if (!f->dev)
            continue;
        k = dev_key(f);
        if (k->pdev == dc->lpPDevice && same_bytes(&k->lf, lf, sizeof(LOGFONT)))
            return x;
    }
    return 0;
}

/**
 * @brief Has the driver realize a font of its own.
 * @param dc   the DC
 * @param lf   the font asked
 * @param size receives the physical font's bytes
 * @return a locked block with the physical font and its DEVKEY, or 0
 */
static HGLOBAL dev_realize(LPDC dc, const LOGFONT *lf, WORD *size)
{
    DRVREALIZE rz = (DRVREALIZE)dc->dev->fn[DRV_REALIZEOBJECT];
    TEXTXFORM tx;
    HGLOBAL h;
    BYTE __far *p;
    DEVKEY __far *k;
    WORD n;
    if (!rz)
        return 0;
    mem_set(&tx, 0, sizeof tx);
    /* (the size in AX: Adobe Type Manager's leaves DX as it was) */
    *size = n = LOWORD(rz(dc->lpPDevice, OBJ_FONT, (LPVOID)lf, 0, (TEXTXFORM __far *)&tx));
    if (n < sizeof(FONTINFO) || n > 0xF000)
        return 0;
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, (DWORD)n + sizeof(DEVKEY));
    p = h ? GlobalLock(h) : 0;
    if (!p) {
        if (h)
            GlobalFree(h);
        return 0;
    }
    mem_set(&tx, 0, sizeof tx);
    /* (its result not looked at, as for pens and brushes: dc.c) */
    rz(dc->lpPDevice, OBJ_FONT, (LPVOID)lf, p, (TEXTXFORM __far *)&tx);
    k = (DEVKEY __far *)(p + n);
    k->pdev = dc->lpPDevice;
    k->lf = *lf;
    k->tx = tx;
    return h;
}

/**
 * @brief The device's font for a LOGFONT.
 *
 * Only a font of the face asked (or of any face, none asked): a driver that
 * realizes every LOGFONT (a printer's) does not take the place of the
 * TrueType and raster faces (UNVERIFIED: 3.1's mapper weighs device fonts
 * against GDI's; Adobe Type Manager's faces are the ones asked). A device
 * that cannot draw GDI's fonts (dpText without TC_RA_ABLE) has its own for
 * any face (PRT with TTY.DRV on 3.1's GDI).
 *
 * @param dc the DC
 * @param lf the font asked, in device units
 * @return its entry, or 0
 */
static XP dev_font(LPDC dc, const LOGFONT *lf)
{
    HGLOBAL h;
    BYTE __far *p;
    LPFONTINFO fi;
    LPFONT f;
    WORD size, i;
    XP x = dev_find(dc, lf);
    if (x || !(h = dev_realize(dc, lf, &size)))
        return x;
    x = xalloc(sizeof(FONTENT));
    if (!x) {
        block_free(h);
        return 0;
    }
    p = GlobalLock(h);
    GlobalUnlock(h);                    /* (it stays locked: dev_realize) */
    f = FONT(x);
    mem_set(f, 0, sizeof(FONTENT));
    fi = (LPFONTINFO)p;
    /* (dfFace: the name's offset in the physical font) */
    if (fi->dfFace && fi->dfFace < size)
        for (i = 0; i < LF_FACESIZE - 1 && fi->dfFace + i < size && p[(WORD)fi->dfFace + i]; i++)
            f->face[i] = p[(WORD)fi->dfFace + i];
    gdi_log("dev_font: ");
    gdi_log(lf->lfFaceName);
    gdi_log(" -> ");
    gdi_log(f->face);
    gdi_log("\r\n");
    if ((dc->dev->info.dpText & TC_RA_ABLE) && lf->lfFaceName[0] && str_icmp(f->face, lf->lfFaceName)) {
        xfree(x);
        block_free(h);
        return 0;
    }
    f->hMem = h;
    f->fi = fi;
    f->dev = 1;
    f->devsize = size;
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

/* ---- realizing a DC's font ---- */

/**
 * @brief Is a font one of the stock fonts? It keeps its size in device units
 *        (GD8 on 3.1: the default System font at 2:1 is System 16, not 16 x
 *        2; GD5: MM_LOMETRIC too; UNVERIFIED for those other than
 *        SYSTEM_FONT), and its LOGFONT's width is not asked for (FN1 on 3.1:
 *        ANSI_VAR_FONT, Helv 12 x 9, is MS Sans Serif's 13-pixel font,
 *        average width 5, not one scaled to 9).
 */
static BOOL stock_font(HFONT h)
{
    int i;
    for (i = OEM_FIXED_FONT; i < NSTOCK; i++)
        if (stock[i] == h)
            return TRUE;
    return FALSE;
}

/**
 * @brief The device's font for a request.
 * @param dc   the DC
 * @param lf   the request; may be changed
 * @param dflt it is for the device's default font: a driver with no font
 *             for no face (Microsoft's PostScript driver) gives its first
 *             device font as it enumerates it (UNVERIFIED what 3.1's mapper
 *             weighs)
 * @return its entry, or 0 (always on VGA: RealizeObject gives 0)
 */
static XP realize_device(LPDC dc, LOGFONT *lf, BOOL dflt)
{
    XP x = dev_font(dc, lf);
    if (!x && dflt && dev_first_font(dc, lf))
        x = dev_font(dc, lf);
    return x;
}

/**
 * @brief A TrueType font's size for a request, at the ppem the height asks.
 * @param dc   the DC
 * @param x    the font
 * @param lf   the request, in device units
 * @param turn the text is not level
 * @return its entry, or 0
 */
static XP realize_truetype(LPDC dc, XP x, const LOGFONT *lf, BOOL turn)
{
    int dpx = dc->dev->info.dpLogPixelsX, dpy = dc->dev->info.dpLogPixelsY;
    WORD across;
    int ppem = tt_ppem(x, lf->lfHeight ? lf->lfHeight : twelve_points(dc), lf->lfWidth, &across);
    /* italic a font lacks: the outline slanted (GD11 on 3.1: tmItalic
       FFh and no overhang, unlike a raster font's) */
    BOOL slant = lf->lfItalic && !FONT(x)->italic;
    /* dots that are not square (a 9-pin printer's 120 by 216 an inch):
       without a width asked, as wide as the height means there (PRT on
       3.1's GDI) */
    if (!lf->lfWidth && dpx != dpy)
        across = mul_div(ppem, dpx, dpy);
    return font_scaled(x, slant ? 2 : 1, turn ? 2 : 1, max(ppem, 1), across);
}

/**
 * @brief A vector font's size for a request, in logical units (vector.c).
 * @param dc the DC
 * @param x  the font
 * @param h  the height asked, logical
 * @param w  the width
 * @return its entry, or 0
 */
static XP realize_vector(LPDC dc, XP x, int h, int w)
{
    WORD across;
    if (!font_info(x))
        return 0;
    h = vec_size(xptr(x), h ? h : twelve_points(dc), w, dc, &across);
    return font_scaled(x, 1, 1, h, across);
}

/**
 * @brief GDI's own font for a request.
 * @param dc the DC
 * @param lf the request, in device units (lfHeight 0: a 12-point character
 *           height, GD11 on 3.1: 16 pixels on VGA, MS Sans Serif's 20-pixel
 *           font)
 * @param fo the font object
 * @param lw the width asked in logical units
 * @return its entry, or 0
 */
static XP realize_gdi(LPDC dc, const LOGFONT *lf, LPFONTOBJ fo, int lw)
{
    int sx, sy;
    XP x = font_map(lf, twelve_points(dc), &sx, &sy);
    if (!x)
        return 0;
    if (FONT(x)->tt)
        return realize_truetype(dc, x, lf, fo->lf.lfEscapement % 3600 != 0);
    if (font_vector(xptr(x)))
        return realize_vector(dc, x, fo->lf.lfHeight, lw);
    return sx > 1 || sy > 1 ? font_scaled(x, sx, sy, 0, 0) : x;
}

/**
 * @brief Realizes a DC's font, unless it is already.
 *
 * The height and width are taken in device units (GD5 on 3.1: in MM_LOMETRIC
 * and anisotropic modes the font is chosen by its size on the device; a
 * negative height stays a character height).
 *
 * @param dc the DC
 * @return the font, or NULL
 */
LPFONT font_realize(LPDC dc)
{
    LPFONTOBJ fo = obj_sel(dc->hFont, FONT_MAGIC);
    XP x;
    LPFONT f;
    LOGFONT lf;
    int dh, dw, lw;
    BOOL own, printer = (dc->flags & DCF_PRINTER) != 0, dflt;
    if (!fo)
        return 0;
    own = stock_font(dc->hFont);
    dh = fo->lf.lfHeight;
    dw = lw = own ? 0 : fo->lf.lfWidth;
    if (dc->mapMode != MM_TEXT && !own) {
        int v = (int)distance(dc_scale_y(dc, dh));
        dh = dh < 0 ? -v : v;
        dw = (int)distance(dc_scale_x(dc, dw));
    }
    if (dc->xFont && dc->hFontOf == dc->hFont && dc->lpPDevOfFont == dc->lpPDevice &&
        dc->fontHt == dh && dc->fontWd == dw)
        return xptr(dc->xFont);
    /* (the object's block ends after the face name) */
    mem_set(&lf, 0, sizeof lf);
    mem_copy(&lf, &fo->lf, LF_FIXEDPART);
    face_copy(lf.lfFaceName, fo->lf.lfFaceName);
    lf.lfHeight = dh;
    /* (a printer's device font is asked with a stock font's width: PR1 on
       3.1, ANSI_FIXED_FONT on the PostScript driver is its Courier 12 by 9) */
    lf.lfWidth = printer ? fo->lf.lfWidth : dw;
    /* a printer's System and device default fonts are its own default
       font (PR1 on 3.1: the PostScript driver's Courier at 10 points,
       for SYSTEM_FONT and DEVICE_DEFAULT_FONT both): asked of the driver
       with no face and no size */
    dflt = printer && (dc->hFont == stock[SYSTEM_FONT] || dc->hFont == stock[DEVICE_DEFAULT_FONT]);
    if (dflt) {
        lf.lfHeight = lf.lfWidth = 0;
        lf.lfFaceName[0] = 0;
    }
    x = realize_device(dc, &lf, dflt);
    if (!x) {
        lf.lfWidth = dw;
        /* a printer without a font of its own (Epson's: PRT with ESCP.DRV on
           3.1's GDI): a fixed one, Courier New at 12 points, ten an inch */
        if (dflt) {
            lf.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
            lstrcpy(lf.lfFaceName, "Courier New");
        }
        x = realize_gdi(dc, &lf, fo, lw);
    }
    if (!x)
        return 0;
    f = FONT(x);
    gdi_log("font_realize: ");
    gdi_log(lf.lfFaceName);
    gdi_loghex(" -> height", f->height);
    gdi_loghex(" x", f->sx);
    gdi_loghex(" y", f->sy);
    gdi_log(f->face);
    gdi_log("\r\n");
    if (!font_info(x)) {
        if (FONT(x)->base)
            scaled_reap();
        return 0;
    }
    dc->xFont = x;
    dc->hFontOf = dc->hFont;
    dc->lpPDevOfFont = dc->lpPDevice;
    dc->fontHt = dh;
    dc->fontWd = dw;
    font_reap();                        /* perhaps the last DC of a removed font or a scaled copy */
    return xptr(x);
}

/**
 * @brief The TEXTXFORM the driver gets for a DC's realized font.
 *
 * Bold by the driver (dpText TC_EA_DOUBLE: doubling the weight): 3.1's
 * dialogs show MS Sans Serif 8 bold, which SSERIFE.FON lacks. GD11 on 3.1:
 * from a weight 200 above the font's (600 for a 400 font, 900 for System's
 * 700), the weight then the font's + 300 (700, 1000), scaled or not.
 * UNVERIFIED: the TEXTXFORM's weight (tmWeight shows it).
 *
 * GD10 (GD1's log) on 3.1: italic, underline and strike-out the font lacks
 * are asked with 400h, 800h and 1000h in txfAccelerator (VGA's dpText has
 * none of them, so GDI draws them itself: text.c); txfItalic is 1,
 * txfUnderline and txfStrikeOut FFh, and the italic overhang, (dfPixHeight -
 * 1) / 2, is added to the emboldening's.
 *
 * @param dc the DC
 * @param f  its font
 * @param tx receives it
 */
void font_xform(LPDC dc, LPFONT f, TEXTXFORM __far *tx)
{
    LPFONTOBJ fo;
    LPFONTINFO fi = f->fi;
    if (f->dev) {                       /* a device font's, the driver's */
        *tx = dev_key(f)->tx;
        return;
    }
    mem_set(tx, 0, sizeof *tx);
    tx->txfHeight = fi->dfPixHeight;
    tx->txfWidth = fi->dfAvgWidth;
    tx->txfWeight = fi->dfWeight;
    fo = obj_sel(dc->hFont, FONT_MAGIC);
    if (!fo)
        return;
    if (font_vector(f)) {               /* (drawn twice by GDI: vector.c) */
        if (fo->lf.lfWeight > 550) {
            tx->txfWeight = FW_BOLD;
            tx->txfAccelerator |= TXF_BOLD;
            tx->txfOverhang = vec_bold(f);
        }
    } else if (fo->lf.lfWeight >= fi->dfWeight + 200 && (dc->dev->info.dpText & TXF_BOLD)) {
        tx->txfWeight = fi->dfWeight + 300;
        tx->txfAccelerator |= TXF_BOLD;
        tx->txfOverhang = 1;
    }
    if (fo->lf.lfItalic && !fi->dfItalic) {
        tx->txfItalic = 1;
        tx->txfAccelerator |= TXF_ITALIC;
        tx->txfOverhang += font_italic_overhang(fi, tx);
    }
    if (fo->lf.lfUnderline && !fi->dfUnderline) {
        tx->txfUnderline = (char)0xFF;
        tx->txfAccelerator |= TXF_UNDERLINE;
    }
    if (fo->lf.lfStrikeOut && !fi->dfStrikeOut) {
        tx->txfStrikeOut = (char)0xFF;
        tx->txfAccelerator |= TXF_STRIKEOUT;
    }
}

/**
 * @brief The italic overhang GDI adds to extents and character widths.
 * @param fi the font
 * @param tx its TEXTXFORM
 * @return it, 0 when italic is not simulated
 */
int font_italic_overhang(LPFONTINFO fi, const TEXTXFORM __far *tx)
{
    if (!(tx->txfAccelerator & TXF_ITALIC))
        return 0;
    return (fi->dfPixHeight - !(fi->dfType & PF_VECTOR)) / 2;
}

/* ---- enumeration: EnumFonts, EnumFontFamilies ---- */

/**
 * @brief A font's FONTINFO (to dfReserved) as its module's FONTDIR has it:
 *        what enumeration reports of a raster or vector font, without
 *        loading the font itself.
 * @param f  the font
 * @param fi receives it, DIR_FI bytes
 * @return FALSE: not found
 */
static BOOL fontdir_header(LPFONT f, FONTINFOP *fi)
{
    WORD id = f->resId, n;
    HGLOBAL g;
    LPDIRENT e = fontdir_open(f->hMod, &g, &n);
    BOOL found = FALSE;
    if (!e)
        return FALSE;
    for (; n && !found; n--) {
        found = e->ordinal == id;
        if (found)
            mem_copy(fi, &e->fi, DIR_FI);
        else
            e = (LPDIRENT)after(dir_face(e));
    }
    fontdir_close(g);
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

#define VECTOR_FONTTYPE 0
#define RASTER_FONTTYPE 1
#define TRUETYPE_FONTTYPE 4

/**
 * @brief Does enumeration list a font?
 * @param f    the font
 * @param pass 0 for the raster and vector fonts, 1 for the TrueType ones
 */
static int enum_listed(LPFONT f, int pass)
{
    if (pass)
        return f->tt && tt_usable(f);
    return !f->tt && f->height && !(f->type & PF_BITS_IS_ADDRESS);
}

/**
 * @brief Whether entry x is the one a family list (no face asked) shows of its
 * face: a face TrueType has is shown as its first TrueType entry, after
 * the raster and vector faces, each shown as its first entry, in the
 * order the fonts were added (FN1 on 3.1: Symbol, a raster and a
 * TrueType face, comes last, as its TrueType entry; System, Fixedsys,
 * Terminal, then WIN.INI [fonts]' raster and vector faces, then the
 * TrueType ones)
 */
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

/**
 * @brief The entry after x, whose place in the table was pos: when a callback
 * ran (called), x may have been removed (then the entry now at its
 * place: x's next is on fonts_gone)
 */
static XP enum_next(XP x, WORD *pos, int called)
{
    XP y;
    WORD i = 0;
    if (called) {
        for (y = fonts; y && y != x; y = FONT(y)->next)
            i++;
        if (!y) {
            for (y = fonts, i = 0; y && i < *pos; y = FONT(y)->next)
                i++;
            return y;                   /* (*pos stays the place) */
        }
        *pos = i;
    }
    (*pos)++;
    return FONT(x)->next;
}

/** @brief A TEXTMETRIC from a font's header, in its own dots. */
static void tm_of(const FONTINFOP *fi, TEXTMETRIC *tm)
{
    tm->tmHeight = fi->dfPixHeight;
    tm->tmAscent = fi->dfAscent;
    tm->tmDescent = fi->dfPixHeight - fi->dfAscent;
    tm->tmInternalLeading = fi->dfInternalLeading;
    tm->tmExternalLeading = fi->dfExternalLeading;
    tm->tmAveCharWidth = fi->dfAvgWidth;
    tm->tmMaxCharWidth = fi->dfMaxWidth;
    tm->tmWeight = fi->dfWeight;
    tm->tmItalic = fi->dfItalic;
    tm->tmUnderlined = fi->dfUnderline;
    tm->tmStruckOut = fi->dfStrikeOut;
    tm->tmFirstChar = fi->dfFirstChar;
    tm->tmLastChar = fi->dfLastChar;
    tm->tmDefaultChar = fi->dfDefaultChar + fi->dfFirstChar;
    tm->tmBreakChar = fi->dfBreakChar + fi->dfFirstChar;
    tm->tmPitchAndFamily = fi->dfPitchAndFamily;
    tm->tmCharSet = fi->dfCharSet;
    /* (as GetTextMetrics: X dfVertRes, Y dfHorizRes) */
    tm->tmDigitizedAspectX = fi->dfVertRes;
    tm->tmDigitizedAspectY = fi->dfHorizRes;
}

/** @brief A LOGFONT as enumeration gives it, but for the face. */
static void lf_of(const TEXTMETRIC *tm, int type, LOGFONT *lf)
{
    lf->lfHeight = tm->tmHeight;
    lf->lfWidth = tm->tmAveCharWidth;
    lf->lfWeight = tm->tmWeight;
    lf->lfItalic = tm->tmItalic;
    lf->lfUnderline = tm->tmUnderlined;
    lf->lfStrikeOut = tm->tmStruckOut;
    lf->lfCharSet = tm->tmCharSet;
    lf->lfOutPrecision = type == RASTER_FONTTYPE ? 1 : 3;
    lf->lfClipPrecision = 2;
    lf->lfQuality = 1;
    lf->lfPitchAndFamily = (tm->tmPitchAndFamily & FF_MASK) |
                           (tm->tmPitchAndFamily & TMPF_VARIABLE ? VARIABLE_PITCH : FIXED_PITCH);
}

/* an enumeration */
typedef struct {
    HDC hdc;
    FARPROC proc;                       /* the program's callback, */
    DWORD data;                         /* ... its data */
    int r;                              /* ... and its last answer: 0 ends all */
} ENUMERATION;

/**
 * @brief Gives one font to the callback.
 * @param en   the enumeration; its answer goes into r
 * @param x    the font
 * @param pass 1 for a TrueType one
 * @param name the face name to give
 * @return FALSE: the callback was not called
 */
static BOOL enum_entry(ENUMERATION *en, XP x, int pass, LPCSTR name)
{
    LPDC dc = dc_get(en->hdc);
    ENUMLF elf;
    ENUMTM etm;
    FONTINFOP fi;
    WORD dpy;
    int type;
    if (!dc)
        return FALSE;
    mem_set(&elf, 0, sizeof elf);
    mem_set(&etm, 0, sizeof etm);
    if (pass) {
        dpy = dc->dev->info.dpLogPixelsY;
        if (!tt_enum(x, (WORD)mul_div(24, dpy, 72), &etm.tm, etm.ntm, elf.full, elf.style))
            return FALSE;
        etm.tm.tmDigitizedAspectX = dc->dev->info.dpLogPixelsX;
        etm.tm.tmDigitizedAspectY = dpy;
        /* the face's pitch and family: TrueType's bits whatever the .FOT says */
        etm.tm.tmPitchAndFamily |= TMPF_VECTOR | TMPF_TRUETYPE;
        type = TRUETYPE_FONTTYPE;
    } else {
        if (!fontdir_header(xptr(x), &fi))
            return FALSE;
        tm_of(&fi, &etm.tm);
        type = RASTER_FONTTYPE;
        if (fi.dfType & PF_VECTOR) {    /* FN1 on 3.1: ROMAN.FON's 11h is 13h */
            etm.tm.tmPitchAndFamily |= TMPF_VECTOR;
            type = VECTOR_FONTTYPE;
        }
    }
    dc = dc_get(en->hdc);
    if (!dc)
        return FALSE;
    tm_logical(dc, &etm.tm);
    lf_of(&etm.tm, type, &elf.lf);
    face_copy(elf.lf.lfFaceName, name);
    en->r = ((ENUMFONTPROC)en->proc)(&elf, &etm, type, en->data);
    return TRUE;
}

/**
 * @brief No face asked: each face's font enum_first says.
 * @param en   the enumeration
 * @param pass 0 the raster and vector fonts, 1 the TrueType ones
 */
static void enum_faces(ENUMERATION *en, int pass)
{
    char own[LF_FACESIZE];
    XP x;
    WORD pos = 0;
    BOOL called;
    for (x = fonts; x && en->r; x = enum_next(x, &pos, called)) {
        called = FALSE;
        if (!enum_listed(xptr(x), pass) || !enum_first(x, pass))
            continue;
        /* (the font's face copied: the table may move before the
           callback; after it x may be gone: enum_next) */
        face_copy(own, FONT(x)->face);
        called = enum_entry(en, x, pass, own);
    }
}

/**
 * @brief A face asked: all its fonts, or those of the face WIN.INI gives for
 *        it, listed by the name asked. GD16 on 3.1: a substitute's name lists
 *        a raster or vector face's fonts only ("Arial" substituted by a
 *        TrueType face lists nothing); w16's font aliases (font_alias) a
 *        TrueType face's too.
 * @param en    the enumeration
 * @param pass  0 the raster and vector fonts, 1 the TrueType ones
 * @param asked the face asked
 */
static void enum_face(ENUMERATION *en, int pass, LPCSTR asked)
{
    char subst[LF_FACESIZE], alias[LF_FACESIZE], own[LF_FACESIZE];
    XP x;
    WORD pos = 0;
    BOOL called;
    substitute(asked, subst);
    alias[0] = 0;
    if (pass && font_alias(asked, 0))
        face_copy(alias, alias_spelled);        /* as FontAliases spells it */
    for (x = fonts; x && en->r; x = enum_next(x, &pos, called)) {
        LPFONT f = FONT(x);
        called = FALSE;
        if (!enum_listed(f, pass))
            continue;
        if (!str_icmp(asked, f->face)) {
            face_copy(own, f->face);
            called = enum_entry(en, x, pass, own);
        } else if ((!pass || alias[0]) && subst[0] && !str_icmp(subst, f->face))
            called = enum_entry(en, x, pass, pass ? (LPCSTR)alias : asked);
    }
}

/**
 * @brief w16's font aliases, no face asked: each after the fonts, as its
 *        TrueType face's first style, named the alias.
 */
static void enum_aliases(ENUMERATION *en)
{
    char name[LF_FACESIZE], subst[LF_FACESIZE];
    const char *p = font_aliases;
    int i;
    XP x;
    while (*p && en->r) {
        for (i = 0; i < LF_FACESIZE - 1 && *p && *p != ','; i++)
            name[i] = *p++;
        name[i] = 0;
        while (*p && *p++ != ',')
            ;
        if (!font_alias(name, subst))
            continue;
        EACH_FONT(x)
            if (enum_listed(FONT(x), 1) && !str_icmp(subst, FONT(x)->face) && enum_first(x, 1))
                break;
        if (x)
            enum_entry(en, x, 1, name);
    }
}

/**
 * @brief The enumeration, while nothing is freed.
 * @param hdc  the DC
 * @param face the face asked, or NULL
 * @param proc the callback
 * @param data its data
 * @return see above
 */
static int enum_all(HDC hdc, LPCSTR face, FARPROC proc, DWORD data)
{
    LPDC dc = dc_get(hdc);
    char asked[LF_FACESIZE];
    ENUMERATION en;
    int pass;
    if (!dc || !proc)
        return 0;
    if (face) {
        face_copy(asked, face);
        if (!asked[0])
            return 1;
    }
    /* a printer's own fonts first, as its driver lists them (GD20, "enum":
       their type is DEVICE_FONTTYPE, the driver's to say) */
    if (dc->flags & DCF_PRINTER) {
        DRVENUMDFONTS list = (DRVENUMDFONTS)dc->dev->fn[DRV_ENUMDFONTS];
        if (list && !(int)list(dc->lpPDevice, face, proc, (LPVOID)data))
            return 0;
    }
    en.hdc = hdc;
    en.proc = proc;
    en.data = data;
    en.r = 1;
    for (pass = 0; pass < 2; pass++)
        if (face)
            enum_face(&en, pass, asked);
        else
            enum_faces(&en, pass);
    if (!face)
        enum_aliases(&en);
    return en.r;
}

/** @brief EnumFonts and EnumFontFamilies: enum_all, and what waited for its end. */
static int enum_fonts(HDC hdc, LPCSTR face, FARPROC proc, DWORD data)
{
    int r;
    enum_depth++;
    r = enum_all(hdc, face, proc, data);
    if (!--enum_depth && reap_later)
        font_reap();
    return r;
}

/** @brief EnumFonts. @return the last callback's answer (enum_all) */
int GDIAPI EnumFonts(HDC hdc, LPCSTR face, FARPROC proc, DWORD data)      /* GDI.70 */
{
    return enum_fonts(hdc, face, proc, data);
}

/* Its own code, not EnumFonts': with the same body the compiler made the
   two one procedure, and Adobe Type Manager hooks each of them by its
   entry (ARCHITECTURE.md 11.13): its second hook found the first's jump
   there and ATM gave up. enum_family only tells them apart. */
static WORD enum_family;

/** @brief EnumFontFamilies. @return the last callback's answer (enum_all) */
int GDIAPI EnumFontFamilies(HDC hdc, LPCSTR face, FARPROC proc, DWORD data)  /* GDI.330 */
{
    int r;
    enum_family++;
    r = enum_fonts(hdc, face, proc, data);
    enum_family--;
    return r;
}
