/*
 * group.c - program groups: .GRP files and the PMGroup MDI child windows.
 *
 * .GRP layout, as observed in files written by Windows 3.1 Setup and by
 * the original Program Manager (offsets in bytes, little-endian):
 *   00  "PMCC"
 *   04  checksum: makes the 16-bit word sum of the file zero (an odd
 *       final byte is not summed: see checksum)
 *   06  cbGroup: size of the group data (tags excluded)
 *   08  nCmdShow of the group window
 *   0A  rcNormal: window rectangle in MDI client coordinates
 *   12  ptMin: position when minimized (-1,-1 = not set)
 *   16  pName: offset of the group name
 *   18  cxIcon, cyIcon (32, 32), then the cached icons' format: bits
 *       per pixel and planes as bytes (VGA 01 04, 24 bits 18 01: see
 *       needs_convert), and a word 0000 (preserved)
 *   20  cItems: number of item slots
 *   22  rgiItems[cItems]: item offsets, 0 = empty slot
 * Item record (24 bytes): x, y (position in client coordinates), iIcon,
 *   cbHeader, cbANDPlane, cbXORPlane, pHeader, pANDPlane, pXORPlane,
 *   pName, pCommand, pIconPath. The icon header is 12 bytes: hotspot x,
 *   y, cx, cy, row bytes (the AND mask's, 4 at any depth), planes,
 *   bits per pixel; the bits are in the display driver's format (VGA: 4
 *   planes of 1 bit; 24 bits: 1 plane, 96 bytes a row).
 * Layout of a file Program Manager writes: header, rgiItems, group name,
 *   then for each item its record, name, command, icon path, icon header,
 *   AND bits and XOR bits.
 * Tags follow cbGroup: records { WORD id, WORD item, WORD cb (whole
 *   record), BYTE data[cb - 6] }, the first { 8000h, FFFFh, 10, "PMCC" },
 *   the last { FFFFh, FFFFh, 0 }. There are none if no item has any.
 *   8102h  hotkey: WORD, low byte virtual key, high byte modifiers
 *          (06h = Ctrl+Alt)
 *   8103h  run minimized: no data
 *   8101h  working directory (expected; not yet seen: when the command
 *          has no path, the working directory is prepended to it)
 *
 * Observed: on exit the original rewrites only groups that changed; one
 * merely looked at is left byte for byte as it was.
 *
 * Item order, as observed: an item keeps its slot in rgiItems while the
 * group is written as it changes (a new one takes the next free slot, or
 * a replaced one's); the z-order, top first, is kept apart (new items go
 * on top) and becomes the slot order when the group is saved on exit
 * (tests/scripts/dde/many.txt, arrange.txt: 3.1 wrote newest first
 * then). The initially selected item is the top one. Selecting an item (mouse or
 * arrow keys) raises it to the top. Typing a letter first sends the
 * current item to the bottom, then raises the first item, from the top,
 * whose name starts with that letter. Deleting closes the gap and leaves
 * cItems as it was (empty slots at the end). An item's data blocks have
 * an order of their own: new items' data goes at the end of the file, a
 * deleted item's is removed.
 *
 * Each group lives in global memory as a list of items, and is written
 * back from that model in the layout above. There are no fixed limits
 * (Zero-One-Infinity) beyond the format's own: offsets are 16-bit, so a
 * group file stays below 64K.
 */
#include "progman.h"

#define CX_SPACING      75              /* observed item grid */
#define CY_SPACING      72
#define X_FIRST         21
/* observed: the icon is drawn 2 pixels right of and below the item's
   position, its title starts 1 pixel below the icon */
#define ICON_DX         2
#define ICON_DY         2
#define TITLE_DY        (ICON_DY + 32 + 1)

#define HDR_SIZE        0x22
#define ITEM_SIZE       24
#define TAG_HOTKEY      0x8102
#define TAG_MINIMIZE    0x8103

typedef struct item {
    struct item FAR *dnext;             /* data order */
    int x, y;
    WORD iicon;
    LPSTR name, cmd, iconpath;
    LPSTR icon;                         /* header + AND + XOR bits */
    WORD cbhdr, cband, cbxor;
    LPSTR tags;                         /* this item's tag records */
    WORD cbtags;
    HICON hicon;
    BOOL own_icon;
    WORD lorder;                        /* place in a DDE request's list */
    BOOL late;                          /* icon bits after the records */
    WORD iorder;                        /* their order there */
    WORD rec;                           /* serialize: the record's offset */
    BOOL written;                       /* serialize: late bits written */
    int tw, th;                         /* its title's text size; th 0: not
                                           measured since the name was set */
    HINSTANCE inst;                     /* the program it last started */
} item;

typedef struct group {
    struct group FAR *next;
    HWND hwnd;
    int ininum;                         /* N of GroupN= in PROGMAN.INI */
    LPSTR name;
    WORD show;
    RECT rc;
    POINT pmin;
    BYTE hdr18[8];                      /* header bytes 18h..1Fh */
    item FAR * FAR *z;                  /* z-order, top first */
    item FAR * FAR *s;                  /* slot order: rgiItems as written */
    WORD nz, cap;                       /* used slots, cItems */
    item FAR *dfirst;                   /* data order */
    LPSTR gtags;                        /* other group-level tags */
    WORD cbgtags;
    item FAR *sel;
    BOOL dirty;                         /* items changed since written */
    WORD nadded;                        /* items added since loading */
    BOOL have_replaced;                 /* DDE ReplaceItem: next position */
    int replaced_x, replaced_y;
    WORD replaced_z;
    LPSTR path;                         /* the .GRP file, as PROGMAN.INI names it */
    LPSTR full;                         /* its full name (NULL: path is) */
    BOOL rewrite;                       /* converted on loading: write it */
} group;

static group FAR *first;

static void remove_item(HWND hwnd, group FAR *g, item FAR *t);
static BOOL fetch_bits(item FAR *t, const char FAR *name, int index);
static HFONT title_font;
static HICON def_icon;
static char cls_group[] = "PMGroup";
/* a new group's header bytes 18h..1Fh: the icon size, then the display's
   bits per pixel and planes (display_format) */
static const BYTE new_hdr18[8] = { 32, 0, 32, 0, 1, 4, 0, 0 };

/* The display's bits per pixel and planes, as group files keep them
   (header bytes 1Ch, 1Dh; each icon header's last two bytes, the other
   way round). Observed on Windows 3.1 at 4 (VGA: 1, 4), 8, 16 and 24 bits
   per pixel (8, 1; 16, 1; 24, 1). */
static void display_format(BYTE FAR *bits, BYTE FAR *planes)
{
    HDC dc = GetDC(NULL);
    *bits = (BYTE)GetDeviceCaps(dc, BITSPIXEL);
    *planes = (BYTE)GetDeviceCaps(dc, PLANES);
    ReleaseDC(NULL, dc);
}

/* ---- little helpers ---- */

static WORD rd16(const BYTE FAR *p, WORD off)
{
    return p[off] | (p[off + 1] << 8);
}

static void wr16(BYTE FAR *p, WORD off, WORD v)
{
    p[off] = (BYTE)v;
    p[off + 1] = (BYTE)(v >> 8);
}

static void copy(void FAR *d, const void FAR *s, WORD n)
{
    BYTE FAR *dp = d;
    const BYTE FAR *sp = s;
    while (n--)
        *dp++ = *sp++;
}

/* Is a NUL-terminated string at off inside the data? */
static BOOL str_ok(const BYTE FAR *p, WORD size, WORD off)
{
    if (off == 0 || off >= size)
        return FALSE;
    while (off < size)
        if (!p[off++])
            return TRUE;
    return FALSE;
}

/* The 16-bit sum of the file's words. An odd last byte is left out
   (observed, ARCHITECTURE.md 9.6: 3.1 took an odd-sized file whose last
   byte was 79h only with the checksum made without it; summed as a low
   byte or as a high byte, the file was invalid or damaged). */
static WORD checksum(const BYTE FAR *p, WORD size)
{
    WORD sum = 0, i;
    for (i = 0; i + 1 < size; i += 2)
        sum += rd16(p, i);
    return sum;
}

static group FAR *grp_of(HWND hwnd)
{
    group FAR *g;
    for (g = first; g; g = g->next)
        if (g->hwnd == hwnd)
            return g;
    return NULL;
}

static int zindex(group FAR *g, item FAR *t)
{
    WORD i;
    for (i = 0; i < g->nz; i++)
        if (g->z[i] == t)
            return i;
    return -1;
}

static int sindex(group FAR *g, item FAR *t)
{
    WORD i;
    for (i = 0; i < g->nz; i++)
        if (g->s[i] == t)
            return i;
    return -1;
}

/* Put t at z-index zat and slot sat (room made by grow_slots). */
static void place(group FAR *g, item FAR *t, WORD zat, WORD sat)
{
    WORD k;
    if (zat > g->nz)
        zat = g->nz;
    if (sat > g->nz)
        sat = g->nz;
    for (k = g->nz; k > zat; k--)
        g->z[k] = g->z[k - 1];
    g->z[zat] = t;
    for (k = g->nz; k > sat; k--)
        g->s[k] = g->s[k - 1];
    g->s[sat] = t;
    g->nz++;
}

/* Take t out of both orders (each closes its gap). */
static void unplace(group FAR *g, item FAR *t)
{
    int i = zindex(g, t), j = sindex(g, t);
    if (i < 0 || j < 0)
        return;
    for (; i + 1 < (int)g->nz; i++)
        g->z[i] = g->z[i + 1];
    for (; j + 1 < (int)g->nz; j++)
        g->s[j] = g->s[j + 1];
    g->nz--;
}

/* ---- items ---- */

static void free_item(item FAR *t)
{
    if (t->own_icon)
        DestroyIcon(t->hicon);
    mem_free(t->name);
    mem_free(t->cmd);
    mem_free(t->iconpath);
    mem_free(t->icon);
    mem_free(t->tags);
    mem_free((LPSTR)t);
}

/* An icon file as named in a group (a new string): a bare name
   ("write.exe") is searched for as programs are; our own stock icons
   ("PROGMAN.EXE") come from this very program, wherever it lives. */
LPSTR icon_file(const char FAR *name)
{
    OFSTRUCT of;
    char own[144];                      /* DOS paths: OFSTRUCT's own bound */
    if (!s_icmp(name, "PROGMAN.EXE") && GetModuleFileName(g_hinst, own, sizeof own))
        return s_dup(own);
    if (OpenFile(name, &of, OF_EXIST) != HFILE_ERROR)
        return s_dup(of.szPathName);
    return s_dup(name);
}

/* An HICON from the cached bits if they suit this display, else from the
   icon's file, else the default icon. */
static void make_icon(item FAR *t)
{
    HDC dc;
    BYTE FAR *h = (BYTE FAR *)t->icon;
    t->hicon = def_icon;
    t->own_icon = FALSE;
    /* CreateIcon reads as many bits as the header's size asks for: the
       cached blocks must hold them (a damaged file's might not) */
    if (h && t->cbhdr >= 12 && rd16(h, 4) && rd16(h, 6) &&
        /* a row of all planes within a segment (65024 bytes, which keeps
           the sizes below from wrapping in DWORDs: a damaged header) */
        (DWORD)rd16(h, 4) * h[10] * h[11] <= 0x7F000UL &&
        t->cband >= (DWORD)((rd16(h, 4) + 15UL) / 16) * 2 * rd16(h, 6) &&
        t->cbxor >= ((rd16(h, 4) * (DWORD)h[11] + 15) / 16) * 2 * rd16(h, 6) * h[10]) {
        dc = GetDC(NULL);
        if (h[10] == GetDeviceCaps(dc, PLANES) && h[11] == GetDeviceCaps(dc, BITSPIXEL)) {
            HICON i = CreateIcon(g_hinst, rd16(h, 4), rd16(h, 6), h[10], h[11],
                                 h + t->cbhdr, h + t->cbhdr + t->cband);
            if (i) {
                t->hicon = i;
                t->own_icon = TRUE;
            }
        }
        ReleaseDC(NULL, dc);
    }
    /* The cached bits are for another display (or missing): take the icon
       from its file instead, for showing only; the file keeps its cache.
       UNVERIFIED: whether the original also rewrites the cached bits. */
    if (!t->own_icon && t->iconpath && t->iconpath[0]) {
        LPSTR path = icon_file(t->iconpath);
        HICON i = path ? icon_extract(path, t->iicon) : NULL;
        mem_free(path);
        if (i) {
            t->hicon = i;
            t->own_icon = TRUE;
        }
    }
}

/* Append item t at the end of the data order; it is the newest in the
   DDE listing's order (lorder) too. */
static void data_append(group FAR *g, item FAR *t)
{
    item FAR * FAR *pp = &g->dfirst;
    while (*pp)
        pp = &(*pp)->dnext;
    t->dnext = NULL;
    *pp = t;
    t->late = FALSE;                    /* the whole item at the end */
    t->lorder = 0x7FFF - g->nadded++;
}

static void data_remove(group FAR *g, item FAR *t)
{
    item FAR * FAR *pp;
    for (pp = &g->dfirst; *pp; pp = &(*pp)->dnext)
        if (*pp == t) {
            *pp = t->dnext;
            return;
        }
}

/* Make room for one more slot. */
static BOOL grow_slots(group FAR *g)
{
    item FAR * FAR *z;
    if (g->nz < g->cap)
        return TRUE;
    if ((DWORD)(g->cap + 1) * sizeof(item FAR *) > 0xFFF0UL)
        return FALSE;                   /* one segment of slots, as in parse */
    z = (item FAR * FAR *)mem_realloc((LPSTR)g->z, (DWORD)(g->cap + 1) * sizeof(item FAR *));
    if (!z)
        return FALSE;
    g->z = z;
    z = (item FAR * FAR *)mem_realloc((LPSTR)g->s, (DWORD)(g->cap + 1) * sizeof(item FAR *));
    if (!z)
        return FALSE;
    g->s = z;
    g->cap++;
    return TRUE;
}

/* Move the item at z-index i to the top (observed on selection). The
   new order is saved on exit (observed, tests/boottest.sh w16groups:
   Windows 3.1's Program Manager wrote MAIN.GRP with the selected Read Me
   item first in rgiItems, the group otherwise unchanged). */
static void raise_item(group FAR *g, int i)
{
    item FAR *t = g->z[i];
    if (i > 0)
        g->dirty = TRUE;
    for (; i > 0; i--)
        g->z[i] = g->z[i - 1];
    g->z[0] = t;
    /* the slot order too (observed, boot-test case pmitems: Read Me
       selected and dragged, the group written with it first) */
    for (i = sindex(g, t); i > 0; i--)
        g->s[i] = g->s[i - 1];
    if (i == 0)
        g->s[0] = t;
}

/* Move the item at z-index i to the bottom (observed on letter keys). */
static void lower_item(group FAR *g, int i)
{
    item FAR *t = g->z[i];
    if (i + 1 < (int)g->nz)
        g->dirty = TRUE;
    for (; i + 1 < (int)g->nz; i++)
        g->z[i] = g->z[i + 1];
    g->z[g->nz - 1] = t;
    if ((i = sindex(g, t)) >= 0) {      /* the slot order too */
        for (; i + 1 < (int)g->nz; i++)
            g->s[i] = g->s[i + 1];
        g->s[g->nz - 1] = t;
    }
}

/* ---- parsing ---- */

static LPSTR dup_at(const BYTE FAR *p, WORD off)
{
    return s_dup((const char FAR *)p + off);
}

/* Would Windows 3.1 take this file? Observed with tools/mkbadgrp.py's
   files (tests/scripts/dde/grp*.txt): it says "invalid or damaged" for a
   wrong signature or checksum, cbGroup past the file or inside the
   header, a group name without its NUL in the file, an item record or
   its title or command past cbGroup, cached icon bits smaller than their
   header's size asks for, a tag running past the file, and tags without
   their closing FFFFh record (one shorter than its own 6 bytes hangs
   3.1; w16 calls it damaged too). It takes a group name past cbGroup
   (read from the tags) and icon blocks that overlap.
   The icon bits' size (observed, ARCHITECTURE.md 9.6): their header's
   row bytes x height x planes, its bits per pixel left out (the row
   bytes are the AND mask's, 4 at any depth: so 128 bytes pass for a
   24-bit icon); an AND mask a byte short passes. Only icons that are used as they are
   are checked (icons true): at VGA's planes, in a group whose header
   names the display's format. 3.1 converts the others (needs_convert):
   on SVGA.DRV at 24 bits per pixel a 24-bit item's 127 bytes were
   converted, not called damaged. */
static BOOL valid_file(const BYTE FAR *p, WORD fsize, BOOL icons)
{
    WORD size, n, slot, at;
    if (fsize < HDR_SIZE || p[0] != 'P' || p[1] != 'M' || p[2] != 'C' || p[3] != 'C' ||
        checksum(p, fsize) != 0)
        return FALSE;
    size = rd16(p, 6);
    n = rd16(p, 0x20);
    if (size < HDR_SIZE || size > fsize || HDR_SIZE + 2UL * n > size ||
        !str_ok(p, fsize, rd16(p, 0x16)))
        return FALSE;
    for (slot = 0; slot < n; slot++) {
        WORD it = rd16(p, HDR_SIZE + 2 * slot), cy;
        if (!it)
            continue;
        if (it > size - ITEM_SIZE || !str_ok(p, size, rd16(p, it + 18)) ||
            !str_ok(p, size, rd16(p, it + 20)))
            return FALSE;
        if (icons && rd16(p, it + 6) >= 12 && (DWORD)rd16(p, it + 12) + 12 <= size) {
            const BYTE FAR *h = p + rd16(p, it + 12);
            cy = rd16(h, 6);
            if (rd16(p, it + 10) < (DWORD)rd16(h, 8) * cy * h[10])
                return FALSE;
        }
    }
    for (at = size; at < fsize; ) {     /* the tags, to their end record */
        WORD cb;
        if (fsize - at < 6)
            return FALSE;
        if (rd16(p, at) == 0xFFFF)
            return TRUE;
        cb = rd16(p, at + 4);
        if (cb < 6 || cb > fsize - at)
            return FALSE;
        at += cb;
    }
    return at == size;                  /* no tags at all */
}

/* Are g's cached icons for another display? Observed on Windows 3.1 on
   SVGA.DRV and VGA (ARCHITECTURE.md 9.6; tests/pmformat.sh): a group
   whose header names another format than the display's (bytes 1Ch, 1Dh)
   is converted, whatever its items hold; at 8, 16 and 24 bits per pixel
   so is one with any item whose cached bits are not the display's
   format and size (a 24-bit icon's XOR bits a byte short too),
   minimised or not. At VGA's
   4 planes, a group whose header says VGA keeps items of other formats
   as they are: 3.1 drew an 8- or 24-bit item's bits as garbage and
   faulted in GDI on a 24-bit one cut short; w16 keeps them too but
   shows the icon from its file (make_icon). */
static BOOL needs_convert(group FAR *g)
{
    BYTE bits, planes;
    WORD i;
    display_format(&bits, &planes);
    if (g->hdr18[4] != bits || g->hdr18[5] != planes)
        return TRUE;
    if (g_newdriver && g->nz)
        return TRUE;                    /* another display driver (main.c) */
    if (planes > 1)
        return FALSE;
    for (i = 0; i < g->nz; i++) {
        item FAR *t = g->s[i];
        const BYTE FAR *h = (const BYTE FAR *)t->icon;
        if (!h || t->cbhdr < 12)
            continue;
        if (h[10] != planes || h[11] != bits ||
            t->cbxor != ((rd16(h, 4) * (DWORD)bits + 15) / 16) * 2 * rd16(h, 6) * planes)
            return TRUE;
    }
    return FALSE;
}

/* Convert g's cached icons to the display's format, as 3.1 does on
   loading (observed): every item, in the slot order, gets its icon again
   from its icon file (an icon that cannot be read: Program Manager's
   own icon 6, the path kept, as DDE AddItem's); the header names the
   display's format, and the file is written at once. Its layout then:
   the items' records and strings as before, every icon's bits after
   them in the slot order, items added later after those. */
static void convert_icons(group FAR *g)
{
    WORD i;
    display_format(&g->hdr18[4], &g->hdr18[5]);
    for (i = 0; i < g->nz; i++) {
        item FAR *t = g->s[i];
        mem_free(t->icon);
        t->icon = NULL;
        t->cbhdr = t->cband = t->cbxor = 0;
        if (!t->iconpath[0] || !fetch_bits(t, t->iconpath, t->iicon)) {
            t->iicon = 6;
            fetch_bits(t, "PROGMAN.EXE", 6);
        }
        t->late = TRUE;
        t->iorder = i;
    }
    g->rewrite = TRUE;
}

static BOOL parse(group FAR *g, const BYTE FAR *p, WORD fsize)
{
    WORD size, n, i, slot;
    item FAR * FAR *byslot;
    BOOL ok = FALSE;

    {
        BYTE bits, planes;
        display_format(&bits, &planes);
        if (!valid_file(p, fsize, planes > 1 && fsize > 0x1D &&
                                  p[0x1C] == bits && p[0x1D] == planes))
            return FALSE;
    }
    size = rd16(p, 6);
    n = rd16(p, 0x20);
    /* the slot arrays (far pointers) fit one segment: past 16380 slots
       their offsets would wrap (only a made-up file has that many: the
       slots' item records could not all fit the group's 64K) */
    if ((DWORD)n * sizeof(item FAR *) > 0xFFF0UL)
        return FALSE;
    g->name = dup_at(p, rd16(p, 0x16));
    g->show = rd16(p, 8);
    g->rc.left = (int)rd16(p, 0x0A);
    g->rc.top = (int)rd16(p, 0x0C);
    g->rc.right = (int)rd16(p, 0x0E);
    g->rc.bottom = (int)rd16(p, 0x10);
    g->pmin.x = (int)rd16(p, 0x12);
    g->pmin.y = (int)rd16(p, 0x14);
    copy(g->hdr18, p + 0x18, 8);
    g->cap = n;
    g->z = (item FAR * FAR *)mem_alloc((DWORD)(n ? n : 1) * sizeof(item FAR *));
    g->s = (item FAR * FAR *)mem_alloc((DWORD)(n ? n : 1) * sizeof(item FAR *));
    byslot = (item FAR * FAR *)mem_alloc((DWORD)(n ? n : 1) * sizeof(item FAR *));
    if (!g->name || !g->z || !g->s || !byslot)
        goto out;

    for (slot = 0; slot < n; slot++) {
        WORD it = rd16(p, HDR_SIZE + 2 * slot);
        item FAR *t;
        WORD ph, pa, px;
        /* (size - ITEM_SIZE: it + ITEM_SIZE would wrap past 64K) */
        if (!it || it > size - ITEM_SIZE)
            continue;                   /* empty slot */
        if (!str_ok(p, size, rd16(p, it + 18)) || !str_ok(p, size, rd16(p, it + 20)))
            continue;
        t = (item FAR *)mem_alloc(sizeof(item));
        if (!t)
            goto out;
        t->x = (int)rd16(p, it);
        t->y = (int)rd16(p, it + 2);
        t->iicon = rd16(p, it + 4);
        t->name = dup_at(p, rd16(p, it + 18));
        t->cmd = dup_at(p, rd16(p, it + 20));
        t->iconpath = str_ok(p, size, rd16(p, it + 22)) ? dup_at(p, rd16(p, it + 22)) : s_dup("");
        t->cbhdr = rd16(p, it + 6);
        t->cband = rd16(p, it + 8);
        t->cbxor = rd16(p, it + 10);
        ph = rd16(p, it + 12);
        pa = rd16(p, it + 14);
        px = rd16(p, it + 16);
        /* the three blocks inside the group data, and together no larger
           than it (overlapping blocks of a damaged file could add up to
           more than a segment) */
        if ((DWORD)ph + t->cbhdr <= size && (DWORD)pa + t->cband <= size &&
            (DWORD)px + t->cbxor <= size && (DWORD)t->cbhdr + t->cband + t->cbxor <= size &&
            (t->icon = mem_alloc((DWORD)t->cbhdr + t->cband + t->cbxor)) != NULL) {
            copy(t->icon, p + ph, t->cbhdr);
            copy(t->icon + t->cbhdr, p + pa, t->cband);
            copy(t->icon + t->cbhdr + t->cband, p + px, t->cbxor);
            /* icon bits apart from their item, after the records (a
               group converted to another display's format, see
               convert_icons): written back there, in their order */
            if (ph > rd16(p, it + 22) + (DWORD)s_len(t->iconpath) + 1 &&
                ph > rd16(p, it + 20) + (DWORD)s_len(t->cmd) + 1) {
                t->late = TRUE;
                t->iorder = ph;
            }
        } else {
            t->cbhdr = t->cband = t->cbxor = 0;
        }
        if (!t->name || !t->cmd || !t->iconpath) {
            free_item(t);
            goto out;
        }
        byslot[slot] = t;
        g->s[g->nz] = t;
        g->z[g->nz++] = t;
        {   /* data order: by record offset (lorder holds it meanwhile);
               in the list at once, so a failure later frees it */
            item FAR * FAR *pp = &g->dfirst;
            t->lorder = it;
            while (*pp && (*pp)->lorder <= it)
                pp = &(*pp)->dnext;
            t->dnext = *pp;
            *pp = t;
        }
    }

    /* listed (DDE request) in rgiItems order, after those added since */
    for (i = 0; i < g->nz; i++)
        g->z[i]->lorder = 0x8000 + i;
    g->nadded = 0;

    /* tags: keep each with its item (by slot), others with the group */
    if (fsize > size) {
        WORD at = size;
        while (at + 6 <= fsize) {
            WORD id = rd16(p, at), it = rd16(p, at + 2), cb = rd16(p, at + 4);
            LPSTR FAR *dst;
            WORD FAR *dcb;
            /* (fsize - at: at + cb would wrap past 64K) */
            if (id == 0xFFFF || cb < 6 || cb > fsize - at)
                break;
            if (id == 0x8000) {         /* PMCC: written afresh */
                at += cb;
                continue;
            }
            if (it < n && byslot[it]) {
                dst = &byslot[it]->tags;
                dcb = &byslot[it]->cbtags;
            } else {
                dst = &g->gtags;
                dcb = &g->cbgtags;
            }
            {
                LPSTR nb = mem_realloc(*dst, (DWORD)*dcb + cb);
                if (!nb)
                    goto out;
                copy(nb + *dcb, p + at, cb);
                *dst = nb;
                *dcb += cb;
            }
            at += cb;
        }
    }
    if (needs_convert(g))
        convert_icons(g);
    for (i = 0; i < g->nz; i++)
        make_icon(g->z[i]);
    ok = TRUE;
out:
    mem_free((LPSTR)byslot);
    return ok;
}

/* ---- serializing ---- */

/* Item t's icon bits at `at` (its record at rec). */
static void put_icon(BYTE FAR *p, WORD at, WORD rec, item FAR *t)
{
    wr16(p, rec + 12, at);
    wr16(p, rec + 14, at + t->cbhdr);
    wr16(p, rec + 16, at + t->cbhdr + t->cband);
    copy(p + at, t->icon, t->cbhdr + t->cband + t->cbxor);
}

/* The icon bits of the late items from `from` up to `to` (not included)
   in the data order, at `at`, in their own order (iorder; the records
   are written, t->rec holds each one's offset); returns the end. */
static WORD put_late(BYTE FAR *p, WORD at, item FAR *from, item FAR *to)
{
    item FAR *t, FAR *best;
    for (;;) {
        best = NULL;
        for (t = from; t && t != to; t = t->dnext)
            if (t->late && !t->written && (!best || t->iorder < best->iorder))
                best = t;
        if (!best)
            break;
        best->written = TRUE;
        put_icon(p, at, best->rec, best);
        at += best->cbhdr + best->cband + best->cbxor;
    }
    for (t = from; t && t != to; t = t->dnext)
        t->written = FALSE;
    return at;
}

/* Build the .GRP file for g in a new global block; *size receives its
   length. NULL if it would not fit the format (64K) or memory. */
static LPSTR serialize(group FAR *g, WORD *size, BOOL full)
{
    DWORD total, cb;
    item FAR *t;
    BOOL anytags = g->cbgtags != 0;
    item FAR *late = NULL;              /* the first late item not written */
    LPSTR buf;
    BYTE FAR *p;
    WORD at, i;

    /* every term widened: 16-bit sums of a large group would wrap */
    total = HDR_SIZE + 2UL * g->cap + (WORD)s_len(g->name) + 1;
    for (t = g->dfirst; t; t = t->dnext) {
        total += ITEM_SIZE + 3UL + (WORD)s_len(t->name) + (DWORD)(WORD)s_len(t->cmd) +
                 (WORD)s_len(t->iconpath) + t->cbhdr + (DWORD)t->cband + t->cbxor;
        if (t->cbtags)
            anytags = TRUE;
    }
    cb = total;
    if (anytags) {
        total += 10UL + 6 + g->cbgtags;
        for (t = g->dfirst; t; t = t->dnext)
            total += t->cbtags;
    }
    if (total > 0xFFF0UL)
        return NULL;
    buf = mem_alloc(total);
    if (!buf)
        return NULL;
    p = (BYTE FAR *)buf;

    p[0] = 'P'; p[1] = 'M'; p[2] = 'C'; p[3] = 'C';
    wr16(p, 6, (WORD)cb);
    wr16(p, 8, g->show);
    wr16(p, 0x0A, g->rc.left);
    wr16(p, 0x0C, g->rc.top);
    wr16(p, 0x0E, g->rc.right);
    wr16(p, 0x10, g->rc.bottom);
    wr16(p, 0x12, g->pmin.x);
    wr16(p, 0x14, g->pmin.y);
    copy(p + 0x18, g->hdr18, 8);
    wr16(p, 0x20, g->cap);
    at = HDR_SIZE + 2 * g->cap;
    wr16(p, 0x16, at);
    copy(p + at, g->name, s_len(g->name) + 1);
    at += s_len(g->name) + 1;

    for (t = g->dfirst; t; t = t->dnext) {
        WORD rec, n;
        if (late && !t->late) {         /* the late bits before this item */
            at = put_late(p, at, late, t);
            late = NULL;
        }
        rec = at;
        t->rec = rec;
        at += ITEM_SIZE;
        wr16(p, rec, t->x);
        wr16(p, rec + 2, t->y);
        wr16(p, rec + 4, t->iicon);
        wr16(p, rec + 6, t->cbhdr);
        wr16(p, rec + 8, t->cband);
        wr16(p, rec + 10, t->cbxor);
        wr16(p, rec + 18, at);
        n = s_len(t->name) + 1;
        copy(p + at, t->name, n);
        at += n;
        wr16(p, rec + 20, at);
        n = s_len(t->cmd) + 1;
        copy(p + at, t->cmd, n);
        at += n;
        wr16(p, rec + 22, at);
        n = s_len(t->iconpath) + 1;
        copy(p + at, t->iconpath, n);
        at += n;
        i = full ? zindex(g, t) : sindex(g, t);
        wr16(p, HDR_SIZE + 2 * i, rec);
        if (t->late) {                  /* with the others, after them */
            if (!late)
                late = t;
            continue;
        }
        put_icon(p, at, rec, t);
        at += t->cbhdr + t->cband + t->cbxor;
    }
    at = put_late(p, at, late, NULL);

    if (anytags) {
        wr16(p, at, 0x8000);
        wr16(p, at + 2, 0xFFFF);
        wr16(p, at + 4, 10);
        p[at + 6] = 'P'; p[at + 7] = 'M'; p[at + 8] = 'C'; p[at + 9] = 'C';
        at += 10;
        /* in data order (observed: items dropped together, which go on
           top of the z-order in reverse, have their tags in the order of
           their data) */
        for (t = g->dfirst; t; t = t->dnext) {
            item FAR *u = t;
            WORD k;
            i = full ? zindex(g, u) : sindex(g, u);
            copy(p + at, u->tags, u->cbtags);
            for (k = 0; k < u->cbtags; k += rd16(p, at + k + 4)) {
                wr16(p, at + k + 2, i);
                if (rd16(p, at + k + 4) < 6)
                    break;
            }
            at += u->cbtags;
        }
        copy(p + at, g->gtags, g->cbgtags);
        at += g->cbgtags;
        wr16(p, at, 0xFFFF);
        wr16(p, at + 2, 0xFFFF);
        wr16(p, at + 4, 0);
        at += 6;
    }
    wr16(p, 4, (WORD)-checksum(p, at));
    *size = at;
    return buf;
}

/* Write g's file; full: in the z-order, which becomes the slot order
   (saving on exit), else in the slot order. */
static BOOL write_file(group FAR *g, BOOL full)
{
    WORD size;
    LPSTR buf = serialize(g, &size, full);
    OFSTRUCT of;
    HFILE f;
    BOOL ok = FALSE;
    /* the file read (its full name): a bare PROGMAN.INI name would be
       made anew in the current directory, which COMMDLG's Browse moves */
    LPCSTR path = g->full ? g->full : g->path;
    if (!buf)
        return FALSE;
    /* The file is rewritten in place: on a disk that cannot hold the new
       one, writing would leave it cut short, the group lost. So not
       without room for it (the clusters it needs beyond its own). */
    if (path[0] && path[1] == ':') {
        unsigned cl = 0;
        long freec = dos_freeclusters((path[0] | 0x20) - 'a' + 1, &cl), old = 0;
        f = OpenFile(path, &of, OF_READ);
        if (f != HFILE_ERROR) {
            old = _llseek(f, 0, 2);
            _lclose(f);
        }
        if (freec >= 0 && cl && old >= 0 &&
            ((DWORD)size + cl - 1) / cl > ((DWORD)old + cl - 1) / cl + (DWORD)freec) {
            mem_free(buf);
            return FALSE;
        }
    }
    f = OpenFile(path, &of, OF_CREATE | OF_WRITE);
    if (f != HFILE_ERROR) {
        ok = _lwrite(f, buf, size) == size;
        _lclose(f);
        if (ok && !g->full)             /* a new file: its full name from now */
            g->full = s_dup(of.szPathName);
    }
    mem_free(buf);
    if (ok && full)
        copy(g->s, g->z, g->nz * sizeof(item FAR *));
    return ok;
}

static BOOL write_group(group FAR *g)
{
    return write_file(g, FALSE);
}

/* ---- loading, creating, freeing ---- */

static group FAR *new_group(const char FAR *path)
{
    group FAR *g = (group FAR *)mem_alloc(sizeof(group));
    if (g && (g->path = s_dup(path)) == NULL) {
        mem_free((LPSTR)g);
        g = NULL;
    }
    return g;
}

static void unlink_group(group FAR *g)
{
    group FAR * FAR *pp;
    for (pp = &first; *pp; pp = &(*pp)->next)
        if (*pp == g) {
            *pp = g->next;
            return;
        }
}

static void free_group(group FAR *g)
{
    item FAR *t = g->dfirst;
    while (t) {
        item FAR *n = t->dnext;
        free_item(t);
        t = n;
    }
    mem_free((LPSTR)g->z);
    mem_free((LPSTR)g->s);
    mem_free(g->name);
    mem_free(g->gtags);
    mem_free(g->path);
    mem_free(g->full);
    mem_free((LPSTR)g);
}

/* Read and parse g's file: 0 done, 1 not there (or unreadable), 2
   invalid or damaged. g->full gets the file's full name (observed: 3.1
   shows Group4=STARTUP.GRP as it is in Group Properties, and saves it
   as C:\WINDOWS\STARTUP.GRP, tests/scripts/pm/audrelgrp.txt). */
static int read_file(group FAR *g)
{
    OFSTRUCT of;
    HFILE f = OpenFile(g->path, &of, OF_READ);
    long len;
    LPSTR buf, full;
    BOOL ok = FALSE;

    if (f == HFILE_ERROR)
        return 1;
    if ((full = s_dup(of.szPathName)) != NULL) {
        mem_free(g->full);
        g->full = full;
    }
    len = _llseek(f, 0, 2);
    _llseek(f, 0, 0);
    if (len > 0 && len <= 0xFFF0L && (buf = mem_alloc(len)) != NULL) {
        if (_lread(f, buf, (WORD)len) == (WORD)len)
            ok = parse(g, (const BYTE FAR *)buf, (WORD)len);
        mem_free(buf);
    }
    _lclose(f);
    if (ok && g->rewrite) {
        g->rewrite = FALSE;
        write_group(g);
    }
    return ok ? 0 : 2;
}

/* Create the MDI child for g (whose model is complete) and link it in. */
static HWND open_window(group FAR *g, BOOL use_rc)
{
    MDICREATESTRUCT mc;

    g->next = first;
    first = g;
    mc.szClass = cls_group;
    mc.szTitle = g->name;
    mc.hOwner = g_hinst;
    /* observed: a group whose file has an empty rectangle (as a newly
       created one has until settings are saved) gets MDI's default
       position and size */
    if (use_rc && g->rc.right > g->rc.left && g->rc.bottom > g->rc.top) {
        mc.x = g->rc.left;
        mc.y = g->rc.top;
        mc.cx = g->rc.right - g->rc.left;
        mc.cy = g->rc.bottom - g->rc.top;
    } else {                            /* MDI's default cascade (observed) */
        mc.x = mc.y = mc.cx = mc.cy = CW_USEDEFAULT;
    }
    mc.style = 0x0115;                  /* observed low word of the style */
    mc.lParam = 0;
    g->hwnd = (HWND)(WORD)SendMessage(g_client, WM_MDICREATE, 0, (LPARAM)(LPVOID)&mc);
    if (!g->hwnd) {
        unlink_group(g);
        return NULL;
    }
    /* observed: group windows accept dropped files (Windows 3.1) */
    DragAcceptFiles(g->hwnd, TRUE);
    return g->hwnd;
}

/* The initial selection: the top item (observed; nothing moves). */
static void initial_select(group FAR *g)
{
    g->sel = g->nz ? g->z[0] : NULL;
}

/* Create the window for a group file. ininum is N of GroupN=. */
/* Read a group file into a model (no window yet): NULL if it cannot be
   used. ininum is N of GroupN=. Observed on 3.1 (tools/mkbadgrp.py's
   files, ARCHITECTURE.md 9.6): a damaged file gets a system-modal
   "Group File Error" box, "Program-group file '<full name>' is invalid
   or damaged. Recreate the group." (OK), and is left out; GroupN= and
   Order= stay as they were. */
LPVOID group_read(const char FAR *grpfile, int ininum)
{
    group FAR *g = new_group(grpfile);

    if (!g)
        return NULL;
    g->ininum = ininum;
    switch (read_file(g)) {
    case 0:
        initial_select(g);
        return (LPVOID)g;
    case 2:
        ask(g_frame, IDS_GROUPERROR, IDS_GROUPDAMAGED, g->path,
            MB_OK | MB_ICONEXCLAMATION | MB_SYSTEMMODAL);
        break;
    default:
        /* observed: a file that is not there gets USER's system error
           box (no caption: "Group File Error" inside it), "Cannot open
           program-group file '<name>'. Do you want Program Manager to try
           to load it in the future?", Yes (the default) and No; No drops
           GroupN= */
        if (!ask_yes_no_system(IDS_GROUPERROR, IDS_GROUPMISSING, g->path))
            ini_remove_group(ininum, NULL);
        break;
    }
    free_group(g);
    return NULL;
}

/* The window for a model group_read made. */
HWND group_open(LPVOID model)
{
    group FAR *g = (group FAR *)model;
    if (!g)
        return NULL;
    if (!open_window(g, TRUE)) {
        free_group(g);
        return NULL;
    }
    if (g->pmin.x != -1 || g->pmin.y != -1) {
        /* where the group sits when minimized */
        WINDOWPLACEMENT wp;
        wp.length = sizeof wp;
        GetWindowPlacement(g->hwnd, &wp);
        wp.flags = WPF_SETMINPOSITION;
        wp.ptMinPosition = g->pmin;
        wp.showCmd = SW_SHOWNA;
        SetWindowPlacement(g->hwnd, &wp);
    }
    if (g->show == SW_SHOWMINIMIZED || g->show == SW_MINIMIZE || g->show == SW_SHOWMINNOACTIVE)
        ShowWindow(g->hwnd, SW_SHOWMINNOACTIVE);
    else if (g->show == SW_SHOWMAXIMIZED)
        SendMessage(g_client, WM_MDIMAXIMIZE, (WPARAM)g->hwnd, 0);
    /* each new group goes on top (after minimizing, which sends a window
       to the bottom), so loading in Order= sequence rebuilds the saved
       z-order */
    SetWindowPos(g->hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    group_rescroll(g->hwnd);
    return g->hwnd;
}

HWND group_load(const char FAR *grpfile, int ininum)
{
    return group_open(group_read(grpfile, ininum));
}

/* Take the current window state into g's model; TRUE if it differs
   from what the file holds. */
static BOOL capture_state(group FAR *g)
{
    WINDOWPLACEMENT wp;
    WORD show;
    BOOL changed;
    wp.length = sizeof wp;
    GetWindowPlacement(g->hwnd, &wp);
    show = IsIconic(g->hwnd) ? SW_SHOWMINIMIZED :
           IsZoomed(g->hwnd) ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    /* a stored show command of 1 or 2 differs only in form */
    changed = !((show == g->show) ||
                (show == SW_SHOWMINIMIZED && (g->show == SW_MINIMIZE ||
                                              g->show == SW_SHOWMINNOACTIVE)));
    changed |= wp.rcNormalPosition.left != g->rc.left || wp.rcNormalPosition.top != g->rc.top ||
               wp.rcNormalPosition.right != g->rc.right ||
               wp.rcNormalPosition.bottom != g->rc.bottom;
    if (changed)
        g->show = show;
    g->rc = wp.rcNormalPosition;
    /* observed: a group never minimized is saved with (-1,-1), which is
       also what GetWindowPlacement reports for it */
    changed |= wp.ptMinPosition.x != g->pmin.x || wp.ptMinPosition.y != g->pmin.y;
    g->pmin = wp.ptMinPosition;
    return changed;
}

/* A new, empty group (File > New > Program Group): write its file and
   show it. Returns the window, or NULL. */
HWND group_create(const char FAR *name, const char FAR *path, int ininum)
{
    group FAR *g = new_group(path);
    if (!g)
        return NULL;
    g->ininum = ininum;
    g->name = s_dup(name);
    /* observed: a new group's file starts with show 0, rectangle and
       minimized position all 0; the window state is saved on exit */
    g->show = 0;
    g->pmin.x = g->pmin.y = 0;
    copy(g->hdr18, new_hdr18, 8);
    display_format(&g->hdr18[4], &g->hdr18[5]);     /* observed at 24 bits */
    /* and one empty item slot (observed: cItems 1 in a new group's file,
       tests/scripts/dde/names.txt), which its first item takes */
    g->z = (item FAR * FAR *)mem_alloc(sizeof(item FAR *));
    g->s = (item FAR * FAR *)mem_alloc(sizeof(item FAR *));
    g->cap = 1;
    if (!g->name || !g->z || !g->s || !open_window(g, FALSE)) {
        free_group(g);
        return NULL;
    }
    if (!write_group(g)) {
        /* through MDI, which keeps its list and Window menu (frees g) */
        SendMessage(g_client, WM_MDIDESTROY, (WPARAM)g->hwnd, 0);
        return NULL;
    }
    return g->hwnd;
}

/* Write the window state back into each .GRP that changed (Save
   Settings on Exit). */
void group_save_all(void)
{
    group FAR *g;
    for (g = first; g; g = g->next) {
        if ((capture_state(g) || g->dirty) && write_file(g, TRUE))
            g->dirty = FALSE;
    }
}

/* GroupN= as each group's full name (on saving, before Order=: a later
   write of another key would lose Order='s leading blank, KERNEL's
   profile cache; observed, tests/scripts/pm/audrelgrp.txt) */
void group_save_paths(void)
{
    group FAR *g;
    for (g = first; g; g = g->next)
        ini_save_group(g->ininum, g->full ? g->full : g->path);
}

void group_destroy_all(void)
{
    while (first) {
        group FAR *g = first;
        first = g->next;
        free_group(g);
    }
    /* GDI objects outlive the program that made them (Windows 3.x) */
    if (title_font)
        DeleteObject(title_font);
    title_font = NULL;
#ifdef W16_WIN2
    if (def_icon)
        DestroyIcon(def_icon);          /* ours; a system icon is left */
    def_icon = NULL;
#endif
}

int group_ininum(HWND hwnd)
{
    group FAR *g = grp_of(hwnd);
    return g ? g->ininum : 0;
}

LPCSTR group_name(HWND hwnd)
{
    group FAR *g = grp_of(hwnd);
    return g ? g->name : NULL;
}

LPCSTR group_path(HWND hwnd)
{
    group FAR *g = grp_of(hwnd);
    return g ? g->path : NULL;
}

WORD group_count(HWND hwnd)
{
    group FAR *g = grp_of(hwnd);
    return g ? g->nz : 0;
}

/* An item slot made, the item then refused (3.1's 51st DDE AddItem:
   observed, the group saved on exit with cItems 51, many.txt) */
void group_slot_only(HWND hwnd)
{
    group FAR *g = grp_of(hwnd);
    if (g && grow_slots(g))
        g->dirty = TRUE;
}

LPCSTR group_selected_name(HWND hwnd)
{
    group FAR *g = grp_of(hwnd);
    return g && g->sel ? g->sel->name : NULL;
}

/* ---- layout and painting ---- */

#ifdef W16_WIN2
/* Windows 2.x's DrawText has neither DT_CALCRECT nor DT_WORDBREAK, so
   titles are wrapped here: as many words per line as fit `width` (a
   word longer than that is broken), each line centred on cx. Returns the
   height; *maxw receives the widest line. Draws only if `draw`. */
static int wrap_title(HDC dc, const char FAR *s, int width, int cx, int top, BOOL draw,
                      int *maxw)
{
    TEXTMETRIC tm;
    int y = top;
    GetTextMetrics(dc, &tm);
    *maxw = 0;
    while (*s) {
        int n = 0, fit = 0, w;
        while (*s == ' ')
            s++;
        if (!*s)
            break;
        for (;;) {                      /* extend word by word */
            int m = n;
            while (s[m] == ' ')
                m++;
            while (s[m] && s[m] != ' ')
                m++;
            if (LOWORD(GetTextExtent(dc, s, m)) > width && fit)
                break;
            fit = n = m;
            if (!s[m] || LOWORD(GetTextExtent(dc, s, m)) > width)
                break;
        }
        while (n > 1 && LOWORD(GetTextExtent(dc, s, n)) > width)
            n--;                        /* one word too long: break it */
        w = LOWORD(GetTextExtent(dc, s, n));
        if (w > *maxw)
            *maxw = w;
        if (draw)
            TextOut(dc, cx - w / 2, y, s, n);
        y += tm.tmHeight;
        s += n;
    }
    return y - top;
}
#endif

static void title_rect(HDC dc, item FAR *t, RECT *r)
{
    int cx = t->x + ICON_DX + 16;
    r->left = cx - CX_SPACING / 2 + 1;
    r->right = cx + CX_SPACING / 2 - 1;
    r->top = t->y + TITLE_DY;
    r->bottom = r->top + 100;
    /* The text's size depends only on the name (and the one title font):
       measured once, not at every paint, hit test and rescroll (each
       a DrawText for every item of the group) */
    if (!t->th) {
        HFONT old = title_font ? SelectObject(dc, title_font) : NULL;
#ifdef W16_WIN2
        {
            int w;
            r->bottom = r->top + wrap_title(dc, t->name, r->right - r->left, cx, r->top, FALSE, &w);
            r->right = r->left + w;
        }
#else
        DrawText(dc, t->name, -1, r, DT_CALCRECT | DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
#endif
        if (old)
            SelectObject(dc, old);
        t->tw = r->right - r->left;
        t->th = r->bottom - r->top;
        if (!t->th)
            t->th = -1;                 /* (measured: nothing) */
    }
    r->bottom = r->top + (t->th > 0 ? t->th : 0);
    /* DT_CALCRECT keeps the left edge; centre the result under the icon */
    r->left = cx - t->tw / 2;
    r->right = r->left + t->tw;
    /* observed highlight: 2 pixels either side of the text and 2 extra
       rows below it (seen for one-line titles) */
    InflateRect(r, 2, 0);
    r->bottom += 2;
}

#ifndef W16_WIN2
static BOOL dragging_item(HWND hwnd, item FAR *t);
#endif

/* Do two rectangles share a pixel? (Our own test: Windows 2.x's
   IntersectRect is not relied on for a result.) */
static BOOL overlaps(const RECT *a, const RECT *b)
{
    return a->left < b->right && b->left < a->right && a->top < b->bottom && b->top < a->bottom;
}

/* u grows to take in r (u->right < u->left: nothing yet) */
static void extend(RECT *u, const RECT *r)
{
    if (u->right < u->left) {
        *u = *r;
        return;
    }
    if (r->left < u->left)
        u->left = r->left;
    if (r->top < u->top)
        u->top = r->top;
    if (r->right > u->right)
        u->right = r->right;
    if (r->bottom > u->bottom)
        u->bottom = r->bottom;
}

static void paint(HWND hwnd, group FAR *g)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    HFONT old = title_font ? SelectObject(dc, title_font) : NULL;
    /* observed: the selection is highlighted only in the active group
       while Program Manager itself is the active window */
    BOOL active = (HWND)(WORD)SendMessage(g_client, WM_MDIGETACTIVE, 0, 0) == hwnd &&
                  GetActiveWindow() == g_frame;
    COLORREF hl = GetSysColor(PM_COLOR_HIGHLIGHT), hltext = GetSysColor(PM_COLOR_HIGHLIGHTTEXT),
             text = GetSysColor(COLOR_WINDOWTEXT);
    WORD i;

    SetBkColor(dc, hl);
    for (i = g->nz; i-- > 0;) {         /* bottom first */
        item FAR *t = g->z[i];
        RECT r, ir;
        BOOL hi = active && t == g->sel;
#ifndef W16_WIN2
        if (dragging_item(hwnd, t))
            continue;
#endif
        /* only the items in the area to paint (a selection's change
           repaints two items, not all of them; drawing outside it would
           be clipped away anyway) */
        title_rect(dc, t, &r);
        SetRect(&ir, t->x + ICON_DX, t->y + ICON_DY, t->x + ICON_DX + 32, t->y + ICON_DY + 32);
        if (!overlaps(&ir, &ps.rcPaint) && !overlaps(&r, &ps.rcPaint))
            continue;
        DrawIcon(dc, t->x + ICON_DX, t->y + ICON_DY, t->hicon);
        SetBkMode(dc, hi ? OPAQUE : TRANSPARENT);
        SetTextColor(dc, hi ? hltext : text);
        if (hi) {
            HBRUSH b = CreateSolidBrush(hl);
            FillRect(dc, &r, b);
            DeleteObject(b);
        }
        InflateRect(&r, -2, 0);
        r.bottom -= 2;
#ifdef W16_WIN2
        {
            int w;
            wrap_title(dc, t->name, CX_SPACING - 2, t->x + ICON_DX + 16, r.top, TRUE, &w);
        }
#else
        DrawText(dc, t->name, -1, &r, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
#endif
    }
    if (old)
        SelectObject(dc, old);
    EndPaint(hwnd, &ps);
}

/* The topmost item at (x, y), or NULL. */
static item FAR *hit(HWND hwnd, group FAR *g, int x, int y)
{
    HDC dc = GetDC(hwnd);
    item FAR *found = NULL;
    int i;
    for (i = 0; i < (int)g->nz && !found; i++) {   /* top first */
        item FAR *t = g->z[i];
        RECT r;
        if (x >= t->x + ICON_DX && x < t->x + ICON_DX + 32 &&
            y >= t->y + ICON_DY && y < t->y + ICON_DY + 32)
            found = t;
        title_rect(dc, t, &r);
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom)
            found = t;
    }
    ReleaseDC(hwnd, dc);
    return found;
}

static void invalidate_item(HWND hwnd, item FAR *t)
{
    HDC dc;
    RECT r;
    if (!t)
        return;
    dc = GetDC(hwnd);
    title_rect(dc, t, &r);
    ReleaseDC(hwnd, dc);
    InvalidateRect(hwnd, &r, TRUE);
    r.left = t->x + ICON_DX;
    r.top = t->y + ICON_DY;
    r.right = r.left + 32;
    r.bottom = r.top + 32;
    InvalidateRect(hwnd, &r, TRUE);
}

static void select_item(HWND hwnd, group FAR *g, item FAR *t)
{
    int i;
    if (!t || t == g->sel)
        return;
    invalidate_item(hwnd, g->sel);
    g->sel = t;
    i = zindex(g, t);
    if (i >= 0)
        raise_item(g, i);               /* observed: selection raises */
    invalidate_item(hwnd, t);
}

/* Keyboard navigation: the nearest item in the given direction. */
static item FAR *neighbour(group FAR *g, int dx, int dy)
{
    item FAR *c = g->sel, FAR *best = NULL;
    long bestd = 0x7FFFFFFFL;
    WORD i;
    if (!c)
        return g->nz ? g->z[0] : NULL;
    for (i = 0; i < g->nz; i++) {
        item FAR *t = g->z[i];
        int ddx = t->x - c->x, ddy = t->y - c->y;
        long d;
        if (t == c)
            continue;
        if ((dx > 0 && ddx <= 0) || (dx < 0 && ddx >= 0) ||
            (dy > 0 && ddy <= 0) || (dy < 0 && ddy >= 0))
            continue;
        /* prefer the same row or column */
        d = dx ? (long)(ddx < 0 ? -ddx : ddx) + 8L * (ddy < 0 ? -ddy : ddy)
               : (long)(ddy < 0 ? -ddy : ddy) + 8L * (ddx < 0 ? -ddx : ddx);
        if (d < bestd) {
            bestd = d;
            best = t;
        }
    }
    return best;
}

static BOOL start_item(item FAR *t);

BOOL group_open_selected(HWND hwnd)
{
    group FAR *g = grp_of(hwnd);
    if (!g || !g->sel)
        return FALSE;
    /* run the program from its own path, in the working directory */
    if (start_item(g->sel) && g_minonrun)
        ShowWindow(g_frame, SW_MINIMIZE);
    return TRUE;
}

/* How many grid columns fit the group's client area. For a minimized
   group that is the area it has when restored (observed: items moved or
   copied into a minimized group fill its normal-size grid). */
static int grid_cols(HWND hwnd)
{
    RECT rc;
    int cols, width;
    group FAR *g = grp_of(hwnd);
    if (g && IsIconic(hwnd)) {
        width = g->rc.right - g->rc.left - 2 * GetSystemMetrics(SM_CXFRAME);
    } else {
        GetClientRect(hwnd, &rc);
        width = rc.right - rc.left;
    }
    cols = width / CX_SPACING;
    return cols < 1 ? 1 : cols;
}

/* Scroll bars: a group whose items reach outside its client area gets a
   bar for that direction, its range from the items' extent less the
   client area, at position 0 (Windows 3.1: Accessories, 416 x 202, its
   third row cut off, shows a vertical bar with the thumb at the top and
   no horizontal one; w16 showed none). Scrolling moves the items, as
   USER's ScrollChildren moves MDI children; the range is worked out
   again when it ends. Which bars: decided once, from the client area
   without bars; a bar one direction needs takes room from the other,
   which may then need its own (observed on 3.1, the second Program
   Manager audit, tests/scripts/pm/audscroll.txt: Main dragged to a size
   its items fill with no bar but not beside either bar shows none,
   whichever bars it had; deciding bar by bar from the current client
   area went back and forth there for ever). UNVERIFIED: the range's
   exact ends, the step of the arrows (8 pixels here) and of a page (the
   client area). */
static BOOL in_rescroll;

void group_rescroll(HWND hwnd)
{
    group FAR *g = grp_of(hwnd);
    RECT c, u, r;
    HDC dc;
    WORD i;
    int bar, cxv = GetSystemMetrics(SM_CXVSCROLL), cyh = GetSystemMetrics(SM_CYHSCROLL);
    DWORD style;
    BOOL need[2];
    if (!g || IsIconic(hwnd) || in_rescroll)
        return;
    in_rescroll = TRUE;
    /* the client area without bars */
    GetClientRect(hwnd, &c);
    style = GetWindowLong(hwnd, GWL_STYLE);
    if (style & WS_VSCROLL)
        c.right += cxv;
    if (style & WS_HSCROLL)
        c.bottom += cyh;
    SetRect(&u, 0, 0, -1, 0);           /* the items' extent: none yet */
    dc = GetDC(hwnd);
    for (i = 0; i < g->nz; i++) {
        item FAR *t = g->z[i];
        title_rect(dc, t, &r);
        extend(&u, &r);
        SetRect(&r, t->x + ICON_DX, t->y + ICON_DY, t->x + ICON_DX + 32, t->y + ICON_DY + 32);
        extend(&u, &r);
    }
    ReleaseDC(hwnd, dc);
    if (u.right < u.left)               /* no items */
        SetRectEmpty(&u);
    need[SB_HORZ] = u.left < 0 || u.right > c.right;
    need[SB_VERT] = u.top < 0 || u.bottom > c.bottom;
    if (need[SB_HORZ] && !need[SB_VERT])
        need[SB_VERT] = u.bottom > c.bottom - cyh;
    if (need[SB_VERT] && !need[SB_HORZ])
        need[SB_HORZ] = u.right > c.right - cxv;
    if (need[SB_VERT])                  /* the client area they leave */
        c.right -= cxv;
    if (need[SB_HORZ])
        c.bottom -= cyh;
    extend(&u, &c);                     /* the ranges: over both */
    for (bar = SB_HORZ; bar <= SB_VERT; bar++) {
        int lo = bar == SB_HORZ ? u.left : u.top;
        int hi = bar == SB_HORZ ? u.right - c.right : u.bottom - c.bottom;
        if (need[bar]) {
            SetScrollRange(hwnd, bar, lo, hi, FALSE);
            SetScrollPos(hwnd, bar, 0, TRUE);
        } else
            SetScrollRange(hwnd, bar, 0, 0, TRUE);      /* hides it */
    }
    in_rescroll = FALSE;
}

static void group_scroll(HWND hwnd, int bar, WPARAM code, int thumb)
{
    group FAR *g = grp_of(hwnd);
    int lo, hi, pos, np, d;
    RECT c;
    WORD i;
    if (!g)
        return;
    GetScrollRange(hwnd, bar, &lo, &hi);
    pos = GetScrollPos(hwnd, bar);
    GetClientRect(hwnd, &c);
    switch (code) {
    case SB_LINEUP:        np = pos - 8; break;
    case SB_LINEDOWN:      np = pos + 8; break;
    case SB_PAGEUP:        np = pos - (bar == SB_VERT ? c.bottom : c.right); break;
    case SB_PAGEDOWN:      np = pos + (bar == SB_VERT ? c.bottom : c.right); break;
    case SB_TOP:           np = lo; break;
    case SB_BOTTOM:        np = hi; break;
    case SB_THUMBPOSITION: np = thumb; break;
    case SB_ENDSCROLL:     group_rescroll(hwnd); return;
    default:               return;
    }
    if (np < lo)
        np = lo;
    if (np > hi)
        np = hi;
    d = np - pos;
    if (!d)
        return;
    for (i = 0; i < g->nz; i++) {
        if (bar == SB_HORZ)
            g->z[i]->x -= d;
        else
            g->z[i]->y -= d;
    }
    SetScrollPos(hwnd, bar, np, TRUE);
    ScrollWindow(hwnd, bar == SB_HORZ ? -d : 0, bar == SB_VERT ? -d : 0, NULL, NULL);
    UpdateWindow(hwnd);
}

/* Arrange Icons: the observed grid, as many columns as fit. The items
   keep their reading order: observed with Auto Arrange on, an item
   dropped at (14,7) came before one at (21,0), and one dropped at
   (364,112) after every item of the row at 72. Taken here as rows of
   the grid's height (y / CY_SPACING), then x; items that tie keep their
   data order. UNVERIFIED beyond those cases. */
static int band(int y)
{
    return y >= 0 ? y / CY_SPACING : -((CY_SPACING - 1 - y) / CY_SPACING);
}

static BOOL before(item FAR *a, item FAR *b)
{
    int ra = band(a->y), rb = band(b->y);
    return ra < rb || (ra == rb && a->x < b->x);
}

void group_arrange(HWND hwnd)
{
    group FAR *g = grp_of(hwnd);
    item FAR *t;
    item FAR * FAR *v;
    WORD n = 0, i, j;
    int cols;
    if (!g)
        return;
    cols = grid_cols(hwnd);
    for (t = g->dfirst; t; t = t->dnext)
        n++;
    v = (item FAR * FAR *)mem_alloc((DWORD)(n ? n : 1) * sizeof(item FAR *));
    if (!v)
        return;
    for (i = 0, t = g->dfirst; t; t = t->dnext) {   /* stable insertion sort */
        for (j = i; j > 0 && before(t, v[j - 1]); j--)
            v[j] = v[j - 1];
        v[j] = t;
        i++;
    }
    for (i = 0; i < n; i++) {
        int x = X_FIRST + (i % cols) * CX_SPACING, y = (i / cols) * CY_SPACING;
        if (v[i]->x != x || v[i]->y != y)
            g->dirty = TRUE;            /* new positions: saved with the group */
        v[i]->x = x;
        v[i]->y = y;
    }
    mem_free((LPSTR)v);
    InvalidateRect(hwnd, NULL, TRUE);
    group_rescroll(hwnd);
}

/* The first free grid cell in reading order. Observed (items dropped
   from File Manager): a cell is taken when any item's own cell-sized
   rectangle (CX_SPACING x CY_SPACING from its position) overlaps it, so
   an item off the grid blocks the cells it straddles; and the grid
   starts at the smallest x and y of the items (an item at x=14 put the
   next one at x=314 rather than 321). An empty group starts at
   (X_FIRST, 0) (observed). UNVERIFIED: whether File > New places items
   the same way (it does for groups on the grid, where both agree). */
static void free_cell(HWND hwnd, group FAR *g, int FAR *x, int FAR *y)
{
    int cols = grid_cols(hwnd), cell, x0 = X_FIRST, y0 = 0;
    WORD i;
    for (i = 0; i < g->nz; i++) {
        if (!i || g->z[i]->x < x0)
            x0 = g->z[i]->x;
        if (!i || g->z[i]->y < y0)
            y0 = g->z[i]->y;
    }
    for (cell = 0;; cell++) {
        int cx = x0 + (cell % cols) * CX_SPACING, cy = y0 + (cell / cols) * CY_SPACING;
        for (i = 0; i < g->nz; i++) {
            item FAR *t = g->z[i];
            if (t->x < cx + CX_SPACING && cx < t->x + CX_SPACING &&
                t->y < cy + CY_SPACING && cy < t->y + CY_SPACING)
                break;
        }
        if (i == g->nz) {
            *x = cx;
            *y = cy;
            return;
        }
    }
}

/* ---- adding and deleting items ---- */

static BOOL add_tag(item FAR *t, WORD id, const void FAR *data, WORD n)
{
    LPSTR nb;
    BYTE FAR *p;
    if ((DWORD)t->cbtags + 6 + n > 0xFFF0UL)
        return FALSE;                   /* (cbtags is a WORD: a group's 64K) */
    nb = mem_realloc(t->tags, (DWORD)t->cbtags + 6 + n);
    if (!nb)
        return FALSE;
    p = (BYTE FAR *)nb + t->cbtags;
    wr16(p, 0, id);
    wr16(p, 2, 0);                      /* the slot, filled in on writing */
    wr16(p, 4, 6 + n);
    copy(p + 6, data, n);
    t->tags = nb;
    t->cbtags += 6 + n;
    return TRUE;
}

#ifndef W16_WIN2
/* Copy an icon's bits (header, AND, XOR) out of an HICON (see
   ARCHITECTURE.md 6.11: w16's USER must keep this layout). Windows 3.x
   keeps an icon as a global block holding exactly the 12-byte header
   that .GRP files store, followed by the bits (as described in published
   accounts of Windows internals; the sizes are checked here). */
static BOOL icon_bits(item FAR *t, HICON hicon)
{
    const BYTE FAR *h = (const BYTE FAR *)GlobalLock((HGLOBAL)hicon);
    DWORD have = GlobalSize((HGLOBAL)hicon);
    WORD rowb, cy, cband, cbxor;
    BOOL ok = FALSE;
    if (!h)
        return FALSE;
    /* the header's row bytes are the AND mask's (4 for 32 pixels at any
       depth, observed in 3.1's files at 8, 16 and 24 bits per pixel); the
       XOR bits' rows are the display's: cx * bits per pixel, in words,
       for each plane */
    cy = rd16(h, 6);
    rowb = ((rd16(h, 4) * h[11] + 15) / 16) * 2;
    cband = ((rd16(h, 4) + 15) / 16) * 2 * cy;
    cbxor = rowb * cy * h[10];
    if (rowb && cy && (DWORD)12 + cband + cbxor <= have &&
        (t->icon = mem_alloc(12UL + cband + cbxor)) != NULL) {
        copy(t->icon, h, 12 + cband + cbxor);
        t->cbhdr = 12;
        t->cband = cband;
        t->cbxor = cbxor;
        ok = TRUE;
    }
    GlobalUnlock((HGLOBAL)hicon);
    return ok;
}

#endif

/* Cache icon `index` of file `name` in t (bits only): from SHELL's
   ExtractIcon (3.x), else read from the file ourselves (iconx.c). */
static BOOL fetch_bits(item FAR *t, const char FAR *name, int index)
{
    LPSTR path = icon_file(name);
    BOOL ok = FALSE;
    if (!path)
        return FALSE;
#ifndef W16_WIN2
    {
        HICON h = ExtractIcon(g_hinst, path, index);
        if ((UINT)h > 1) {
            ok = icon_bits(t, h);
            DestroyIcon(h);
        }
    }
#endif
    if (!ok) {
        t->icon = iconx_bits(path, index, &t->cband, &t->cbxor);
        if (t->icon) {
            t->cbhdr = 12;
            ok = TRUE;
        }
    }
    mem_free(path);
    return ok;
}

/* Is the extension of path one of the program types? */
static BOOL is_program(const char FAR *path)
{
    int n = s_len(path);
    const char FAR *e = path + n;
    while (e > path && e[-1] != '.' && e[-1] != '\\' && e[-1] != ':')
        e--;
    if (e == path || e[-1] != '.')
        return FALSE;
    return !s_icmp(e, "EXE") || !s_icmp(e, "COM") || !s_icmp(e, "PIF") || !s_icmp(e, "BAT");
}

/* The command's program file (its first word) as a new string. */
static LPSTR first_word(const char FAR *cmd)
{
    LPSTR w;
    int n = 0;
    while (*cmd == ' ')
        cmd++;
    while (cmd[n] && cmd[n] != ' ')
        n++;
    w = mem_alloc(n + 1);
    if (w)
        s_cpy(w, cmd, n + 1);
    return w;
}

/* The selected item's icon file (a new string) and index. */
LPSTR group_selected_icon(HWND hwnd, WORD FAR *index)
{
    group FAR *g = grp_of(hwnd);
    if (!g || !g->sel)
        return NULL;
    *index = g->sel->iicon;
    return s_dup(g->sel->iconpath);
}

/* Give item t icon `index` of file `path` (Change Icon, DDE AddItem):
   path and index are stored, the bits cached, the old icon dropped. */
static void set_icon(item FAR *t, const char FAR *path, WORD index)
{
    if (t->own_icon)
        DestroyIcon(t->hicon);
    t->own_icon = FALSE;
    mem_free(t->icon);
    mem_free(t->iconpath);
    t->icon = NULL;
    t->cbhdr = t->cband = t->cbxor = 0;
    t->iconpath = s_dup(path);
    t->iicon = index;
    if (!fetch_bits(t, path, index)) {
        /* observed (DDE AddItem, args.txt): an icon that cannot be read
           (no such file, an index past its icons, -1) keeps the path as
           given, with index 6 and that icon of Program Manager's own */
        t->iicon = 6;
        fetch_bits(t, "PROGMAN.EXE", 6);
    }
    if (!t->iconpath)
        t->iconpath = s_dup("");
    make_icon(t);
}

/* Find the icon for a command: the program's own first icon, or the
   associated program's for a document. Fills iconpath, iicon, bits. */
static void choose_icon(item FAR *t, const char FAR *cmd)
{
    LPSTR file = first_word(cmd);
    char found[144];                    /* DOS paths: OFSTRUCT's own bound */
    OFSTRUCT of;

    t->iicon = 0;
    if (file) {
        if (is_program(file)) {
            if (OpenFile(file, &of, OF_EXIST) != HFILE_ERROR)
                t->iconpath = s_dup(of.szPathName);
        } else if ((UINT)FindExecutable(file, NULL, found) > 32) {
            t->iconpath = s_dup(found);
        }
        mem_free(file);
    }
    if (!t->iconpath) {
        /* observed (DDE AddItem of a program that is not there, 3.1,
           tests/scripts/dde/longname.txt): no icon file, index 6, that
           icon of Program Manager's own */
        t->iconpath = s_dup("");
        t->iicon = 6;
        fetch_bits(t, "PROGMAN.EXE", 6);
    } else if (!fetch_bits(t, t->iconpath, 0)) {
        /* a file without icons: our own default item icon (PROGMAN.EXE,
           third icon; UNVERIFIED what 3.1 does for a DOS program) */
        mem_free(t->iconpath);
        t->iconpath = s_dup("PROGMAN.EXE");
        t->iicon = 2;
        fetch_bits(t, "PROGMAN.EXE", 2);
    }
    if (!t->iconpath)
        t->iconpath = s_dup("");
    make_icon(t);
}

/* ---- an item's command, working directory and options ----
 * Observed (Program Item Properties on Windows 3.1): with a working
 * directory, the stored command is that directory plus the program's file
 * name (and arguments); if the typed command had its own path, that path
 * goes in tag 8101h (with its trailing backslash). Without a working
 * directory the command is stored as typed. Shown back, the working
 * directory is the stored command's directory, and the command is the
 * 8101h path plus the file name and arguments. */

#define TAG_PATH        0x8101

/* Length of the first word, and of its directory part (up to and
   including the last '\' or ':'). */
static int word_len(const char FAR *s)
{
    int n = 0;
    while (s[n] && s[n] != ' ')
        n++;
    return n;
}

static int dir_part(const char FAR *s, int n)
{
    while (n > 0 && s[n - 1] != '\\' && s[n - 1] != ':')
        n--;
    return n;
}

static const char FAR *skip_blanks(const char FAR *s)
{
    while (*s == ' ')
        s++;
    return s;
}

/* The data of this item's tag `id`, or NULL; *n receives its length. */
static const BYTE FAR *find_tag(item FAR *t, WORD id, WORD *n)
{
    WORD at = 0;
    while (at + 6 <= t->cbtags) {
        const BYTE FAR *p = (const BYTE FAR *)t->tags + at;
        WORD cb = rd16(p, 4);
        if (cb < 6)
            break;
        if (rd16(p, 0) == id) {
            *n = cb - 6;
            return p + 6;
        }
        at += cb;
    }
    return NULL;
}

/* A tag's text as a new string: up to its NUL, or its end if a damaged
   file left that out. */
static LPSTR tag_dup(const BYTE FAR *data, WORD n)
{
    WORD k = 0;
    LPSTR s;
    while (k < n && data[k])
        k++;
    s = mem_alloc(k + 1UL);
    if (s)
        copy(s, data, k);
    return s;
}

/* Remove the tags w16 manages (path, hotkey, minimized), keeping others. */
static void drop_own_tags(item FAR *t)
{
    WORD at = 0, out = 0;
    BYTE FAR *p = (BYTE FAR *)t->tags;
    while (at + 6 <= t->cbtags) {
        WORD cb = rd16(p + at, 4), id = rd16(p + at, 0);
        if (cb < 6)
            break;
        if (id != TAG_PATH && id != TAG_HOTKEY && id != TAG_MINIMIZE) {
            copy(p + out, p + at, cb);
            out += cb;
        }
        at += cb;
    }
    t->cbtags = out;
}

/* Fill the fields of t from what the user typed. Returns FALSE when out
   of memory (t is then left for the caller to free or keep). */
static BOOL set_fields(item FAR *t, const char FAR *desc, const char FAR *cmd,
                       const char FAR *dir, WORD hotkey, BOOL minimized)
{
    LPSTR stored = NULL, path = NULL, name;
    int n, d;

    cmd = skip_blanks(cmd);
    dir = dir ? skip_blanks(dir) : "";
    n = word_len(cmd);
    d = dir_part(cmd, n);
    if (dir[0]) {
        stored = s_dup(dir);
        if (stored && stored[s_len(stored) - 1] != '\\' && !s_append(&stored, "\\")) {
            mem_free(stored);
            stored = NULL;
        }
        if (stored && !s_append(&stored, cmd + d)) {
            mem_free(stored);
            stored = NULL;
        }
        if (d && (path = mem_alloc(d + 1)) != NULL)
            s_cpy(path, cmd, d + 1);
        if (d && !path) {
            mem_free(stored);
            return FALSE;
        }
    } else {
        stored = s_dup(cmd);
    }
    if (desc && desc[0]) {
        name = s_dup(desc);
    } else {
        /* UNVERIFIED: an empty description becomes the program's name */
        int k;
        name = mem_alloc(n - d + 1);
        if (name) {
            s_cpy(name, cmd + d, n - d + 1);
            for (k = 0; name[k]; k++)
                if (name[k] == '.')
                    name[k] = 0;
        }
    }
    if (!stored || !name) {             /* out of memory: t as it was */
        mem_free(stored);
        mem_free(name);
        mem_free(path);
        return FALSE;
    }
    mem_free(t->cmd);
    t->cmd = stored;
    mem_free(t->name);
    t->name = name;
    t->th = 0;                          /* the title measured anew */

    /* observed order: hotkey, minimized, path */
    drop_own_tags(t);
    if ((hotkey && !add_tag(t, TAG_HOTKEY, &hotkey, 2)) ||
        (minimized && !add_tag(t, TAG_MINIMIZE, NULL, 0)) ||
        (path && !add_tag(t, TAG_PATH, path, s_len(path) + 1))) {
        mem_free(path);
        return FALSE;
    }
    mem_free(path);
    return TRUE;
}

static BOOL item_props(item FAR *t, itemprops FAR *ip);

/* The item's fields as the Properties dialog shows them. */
BOOL group_get_props(HWND hwnd, itemprops FAR *ip)
{
    group FAR *g = grp_of(hwnd);
    ip->desc = ip->cmd = ip->dir = ip->iconpath = NULL;
    ip->has_pos = FALSE;
    if (!g || !g->sel)
        return FALSE;
    return item_props(g->sel, ip);
}

/** @brief Item t's fields (group_get_props). @param t the item
 *  @param ip gets them @return FALSE without memory */
static BOOL item_props(item FAR *t, itemprops FAR *ip)
{
    const BYTE FAR *path;
    WORD np, nh;
    int n, d;
    ip->desc = ip->cmd = ip->dir = ip->iconpath = NULL;
    ip->has_pos = FALSE;
    n = word_len(t->cmd);
    d = dir_part(t->cmd, n);
    path = find_tag(t, TAG_PATH, &np);
    ip->desc = s_dup(t->name);
    ip->cmd = path ? tag_dup(path, np) : s_dup("");
    if (ip->cmd && !s_append(&ip->cmd, t->cmd + d)) {
        mem_free(ip->cmd);
        ip->cmd = NULL;
    }
    /* the directory without its last backslash, except a root ("C:\") */
    ip->dir = mem_alloc(d + 1);
    if (ip->dir) {
        s_cpy(ip->dir, t->cmd, d + 1);
        if (d > 1 && ip->dir[d - 1] == '\\' && !(d == 3 && ip->dir[1] == ':'))
            ip->dir[d - 1] = 0;
    }
    ip->hotkey = 0;
    path = find_tag(t, TAG_HOTKEY, &nh);
    if (path && nh >= 2)
        ip->hotkey = rd16(path, 0);
    ip->minimized = find_tag(t, TAG_MINIMIZE, &nh) != NULL;
    ip->icon = t->hicon;
    if (!ip->desc || !ip->cmd || !ip->dir) {
        itemprops_free(ip);
        return FALSE;
    }
    return TRUE;
}

void itemprops_free(itemprops FAR *ip)
{
    mem_free(ip->desc);
    mem_free(ip->cmd);
    mem_free(ip->dir);
    mem_free(ip->iconpath);
    ip->desc = ip->cmd = ip->dir = ip->iconpath = NULL;
}

/* File > New > Program Item. */
BOOL group_add_item(HWND hwnd, const itemprops FAR *ip)
{
    group FAR *g = grp_of(hwnd);
    item FAR *t;

    if (!g || !skip_blanks(ip->cmd)[0] || !grow_slots(g))
        return FALSE;
    t = (item FAR *)mem_alloc(sizeof(item));
    if (!t)
        return FALSE;
    {
        /* DDE AddItem without a working directory, of a command with a
           path: the command's directory is the working directory (observed:
           the 7-Zip 16-bit installer's AddItem(C:\7-Zip\7ZFM16.EXE,...,0)
           gave the item a path tag "C:\7-Zip\"; the installer checks it in
           the group file and reported "shortcut verification failed"
           without it). UNVERIFIED for the Properties dialog. */
        LPSTR cdir = NULL;
        BOOL ok;
        const char FAR *c = skip_blanks(ip->cmd);
        int d = dir_part(c, word_len(c));
        if (ip->dde && !skip_blanks(ip->dir ? ip->dir : "")[0] && d) {
            cdir = mem_alloc(d + 1);
            if (!cdir) {
                free_item(t);
                return FALSE;
            }
            s_cpy(cdir, c, d + 1);
        }
        ok = set_fields(t, ip->desc, ip->cmd, cdir ? cdir : ip->dir, ip->hotkey, ip->minimized);
        mem_free(cdir);
        if (!ok) {
            free_item(t);
            return FALSE;
        }
    }
    if (ip->iconpath && ip->iconpath[0])        /* DDE AddItem's icon */
        set_icon(t, ip->iconpath, ip->iconindex);
    else
        choose_icon(t, ip->cmd);
    if (ip->has_pos) {
        t->x = ip->x;
        t->y = ip->y;
    } else if (g->have_replaced) {      /* ReplaceItem: the old position */
        t->x = g->replaced_x;
        t->y = g->replaced_y;
    } else {
        free_cell(hwnd, g, &t->x, &t->y);
    }
    /* on top of the z-order (observed for DDE AddItem: its saved order,
       many.txt); File > New: in the first slot too (audcwd.txt); DDE: in
       the next free slot, or the slot of the item ReplaceItem removed
       (observed, tests/scripts/dde/keep.txt) */
    place(g, t, 0, !ip->dde ? 0 : g->have_replaced ? g->replaced_z : g->nz);
    g->have_replaced = FALSE;
    data_append(g, t);
    if (g_autoarrange)                  /* arranged before it is written */
        group_arrange(hwnd);
    if (!write_group(g)) {
        remove_item(hwnd, g, t);
        free_item(t);
        return FALSE;
    }
    g->dirty = FALSE;
    invalidate_item(hwnd, g->sel);
    g->sel = t;
    invalidate_item(hwnd, t);
    group_rescroll(hwnd);
    return TRUE;
}

/* File > Properties on an item. Observed: the item keeps its place in
   the z-order and its data moves to the end of the file. */
BOOL group_edit_selected(HWND hwnd, const itemprops FAR *ip)
{
    group FAR *g = grp_of(hwnd);
    item FAR *t;
    itemprops old;
    BOOL same_program;
    if (!g || !g->sel || !skip_blanks(ip->cmd)[0])
        return FALSE;
    t = g->sel;
    if (!group_get_props(hwnd, &old))
        return FALSE;
    {                                   /* did the program change? */
        const char FAR *a = skip_blanks(old.cmd), FAR *b = skip_blanks(ip->cmd);
        int na = word_len(a), nb = word_len(b), k;
        same_program = na == nb;
        for (k = 0; same_program && k < na; k++) {
            char x = a[k], y = b[k];
            if (x >= 'a' && x <= 'z')
                x -= 'a' - 'A';
            if (y >= 'a' && y <= 'z')
                y -= 'a' - 'A';
            same_program = x == y;
        }
    }
    itemprops_free(&old);
    invalidate_item(hwnd, t);
    if (!set_fields(t, ip->desc, ip->cmd, ip->dir, ip->hotkey, ip->minimized))
        return FALSE;
    if (ip->iconpath && ip->iconpath[0]) {      /* chosen with Change Icon */
        set_icon(t, ip->iconpath, ip->iconindex);
    } else if (!same_program) {         /* UNVERIFIED: a new program, its icon */
        if (t->own_icon)
            DestroyIcon(t->hicon);
        mem_free(t->icon);
        mem_free(t->iconpath);
        t->icon = NULL;
        t->iconpath = NULL;
        t->cbhdr = t->cband = t->cbxor = 0;
        choose_icon(t, ip->cmd);
    }
    data_remove(g, t);
    data_append(g, t);
    invalidate_item(hwnd, t);
    return write_group(g);
}

/* A copy of item t, data and tags included (icon bits shared by value). */
static item FAR *clone_item(item FAR *t)
{
    item FAR *u = (item FAR *)mem_alloc(sizeof(item));
    DWORD nicon = (DWORD)t->cbhdr + t->cband + t->cbxor;
    if (!u)
        return NULL;
    u->iicon = t->iicon;
    u->name = s_dup(t->name);
    u->cmd = s_dup(t->cmd);
    u->iconpath = s_dup(t->iconpath);
    u->cbhdr = t->cbhdr;
    u->cband = t->cband;
    u->cbxor = t->cbxor;
    if (nicon && (u->icon = mem_alloc(nicon)) != NULL)
        copy(u->icon, t->icon, (WORD)nicon);
    u->cbtags = t->cbtags;
    if (t->cbtags && (u->tags = mem_alloc(t->cbtags)) != NULL)
        copy(u->tags, t->tags, t->cbtags);
    if (!u->name || !u->cmd || !u->iconpath || (nicon && !u->icon) || (t->cbtags && !u->tags)) {
        free_item(u);
        return NULL;
    }
    make_icon(u);
    return u;
}

/* Take item t out of g: the gap closes, cItems stays (observed), and the
   new top item is selected (observed after Move and Delete). */
static void remove_item(HWND hwnd, group FAR *g, item FAR *t)
{
    if (zindex(g, t) < 0)
        return;
    invalidate_item(hwnd, t);
    unplace(g, t);
    data_remove(g, t);
    if (g->sel == t)
        g->sel = g->nz ? g->z[0] : NULL;
    invalidate_item(hwnd, g->sel);
    group_rescroll(hwnd);
}

/* File > Move and File > Copy (observed): the item arrives in `to` on top
   of the z-order, in the first free grid cell, its data at the end, and
   is selected there; Move then removes it from `from`. */
static BOOL transfer(HWND from, HWND to, BOOL copy_only, const POINT *at)
{
    group FAR *src = grp_of(from), FAR *dst = grp_of(to);
    item FAR *t, FAR *u;
    if (!src || !dst || !src->sel || !grow_slots(dst))
        return FALSE;
    t = src->sel;
    u = clone_item(t);
    if (!u)
        return FALSE;
    if (at) {
        u->x = at->x;
        u->y = at->y;
    } else
        free_cell(to, dst, &u->x, &u->y);
    place(dst, u, 0, 0);               /* on top, in the first slot */
    data_append(dst, u);
    if (g_autoarrange)                  /* arranged before it is written */
        group_arrange(to);
    if (!write_group(dst)) {
        remove_item(to, dst, u);
        free_item(u);
        return FALSE;
    }
    dst->dirty = FALSE;
    invalidate_item(to, dst->sel);
    dst->sel = u;
    invalidate_item(to, u);
    group_rescroll(to);
    if (copy_only)
        return TRUE;
    remove_item(from, src, t);
    free_item(t);
    return write_group(src);
}

BOOL group_transfer_selected(HWND from, HWND to, BOOL copy_only)
{
    return transfer(from, to, copy_only, NULL);
}

#ifndef W16_WIN2
/* ---- dragging items (3.x) ----
   As Windows 3.1's Program Manager does it (observed through USER's
   exports, real mouse input): a press on an item notes a square around
   the point, 2 pixels each way (half SM_CXDOUBLECLK/SM_CYDOUBLECLK); a
   move with the button down out of it starts USER's DragObject(MDI
   client, the group, 1, ...) with the item's icon as the cursor; Ctrl
   held copies. The groups answer WM_QUERYDROPOBJECT for such a drag and
   take WM_DROPOBJECT: the item moves (or is copied) with its icon
   centred on the drop point, in the same group or another; while it is
   dragged it is not drawn in its place. DragObject's result is 1.
   UNVERIFIED: the copy rule's key test and the exact place in another
   group; Program Manager's own block arguments (its item and group) are
   kept here instead. */
extern DWORD FAR PASCAL DragObject(HWND, HWND, WORD, WORD, WORD, HCURSOR);

static RECT drag_rc;            /* the square of the last press */
static HWND drag_wnd;           /* the group it was in */
static POINT drag_from;         /* the press, in the group's client area */
static HWND drag_src;           /* the group a drag of ours comes from */
static BOOL drag_copy;

/* the item a drag of ours takes: not drawn in its group meanwhile (3.1) */
static BOOL dragging_item(HWND hwnd, item FAR *t)
{
    group FAR *g = grp_of(hwnd);
    return drag_src == hwnd && g && t == g->sel;
}

static void drag_press(HWND hwnd, int x, int y)
{
    drag_from.x = x;
    drag_from.y = y;
    SetRect(&drag_rc, x, y, x, y);
    InflateRect(&drag_rc, GetSystemMetrics(SM_CXDOUBLECLK) / 2, GetSystemMetrics(SM_CYDOUBLECLK) / 2);
    drag_wnd = hwnd;
}

static void drag_move(HWND hwnd, group FAR *g, int x, int y)
{
    POINT p;
    p.x = x;
    p.y = y;
    if (hwnd != drag_wnd || IsRectEmpty(&drag_rc) || PtInRect(&drag_rc, p) || !g->sel)
        return;
    SetRectEmpty(&drag_rc);
    drag_copy = GetKeyState(VK_CONTROL) < 0;
    drag_src = hwnd;
    invalidate_item(hwnd, g->sel);
    UpdateWindow(hwnd);
    DragObject(g_client, hwnd, 1, 0, 0, g->sel->hicon);
    drag_src = NULL;
    /* DragObject's loop dispatches messages: a DDE DeleteGroup may have
       freed the group meanwhile */
    g = grp_of(hwnd);
    if (g && g->sel)
        invalidate_item(hwnd, g->sel);
}

/* WM_DROPOBJECT of one of our drags on group hwnd: lp the DRAGINFO
   (USER's block: x, y in our client area at words 5 and 6) */
static LRESULT drag_drop(HWND hwnd, group FAR *g, LPARAM lp)
{
    const int FAR *info = (const int FAR *)lp;
    POINT at;
    group FAR *src = grp_of(drag_src);
    item FAR *t;
    if (!src || !src->sel)
        return 0;
    t = src->sel;
    /* the icon centred on the drop point (3.1: Read Me dropped at
       294,138 has its icon's square at 276,120, 36 pixels wide) */
    at.x = info[5] - GetSystemMetrics(SM_CXICON) / 2 - ICON_DX;
    at.y = info[6] - GetSystemMetrics(SM_CYICON) / 2 - ICON_DY;
    if (hwnd == drag_src) {
        if (drag_copy)
            transfer(drag_src, hwnd, TRUE, &at);
        else {
            invalidate_item(hwnd, t);
            t->x = at.x;
            t->y = at.y;
            /* saved with the settings, not now (3.1: an item dragged
               within its group, Program Manager then ended without
               exiting, left the file as it was; with Save Settings on
               Exit off nothing was written on exit either) */
            g->dirty = TRUE;
            if (g_autoarrange)
                group_arrange(hwnd);
            invalidate_item(hwnd, t);
            group_rescroll(hwnd);
        }
    } else
        transfer(drag_src, hwnd, drag_copy, &at);
    return 1;
}
#endif

/* Start every item of the group, as Windows does with StartUp. Each
   item runs as its Properties say (working directory, Run Minimized).
   UNVERIFIED: the original's order; here the order of the file's data. */
void group_run_all(HWND hwnd)
{
    group FAR *g = grp_of(hwnd);
    item FAR *t;
    WORD i, k;
    if (!g)
        return;
    for (i = 0;; i++) {
        /* the i-th item in data order, found afresh each time: a program
           started, or an error box, lets other messages in (a DDE
           DeleteItem or DeleteGroup can free items or the group) */
        if ((g = grp_of(hwnd)) == NULL)
            return;
        for (t = g->dfirst, k = 0; t && k < i; t = t->dnext)
            k++;
        if (!t)
            break;
        start_item(t);
    }
}

/* ---- for the DDE interface ---- */

HWND group_find(const char FAR *name)
{
    group FAR *g;
    for (g = first; g; g = g->next)
        if (!s_icmp(g->name, name))
            return g->hwnd;
    return NULL;
}

void group_show(HWND hwnd, int show)
{
    /* observed (tests/scripts/dde/names.txt): ShowGroup(name,1) for a
       group already shown restored neither activated it nor restored
       the maximised group in front (UNVERIFIED for the other commands) */
    if (show == SW_SHOWNORMAL && IsWindowVisible(hwnd) && !IsIconic(hwnd) && !IsZoomed(hwnd))
        return;
    if (show == SW_SHOWMAXIMIZED)
        SendMessage(g_client, WM_MDIMAXIMIZE, (WPARAM)hwnd, 0);
    else
        ShowWindow(hwnd, show);
    if (show != SW_HIDE && show != SW_MINIMIZE && show != SW_SHOWMINNOACTIVE &&
        show != SW_SHOWNA)
        SendMessage(g_client, WM_MDIACTIVATE, (WPARAM)hwnd, 0);
}

/* A group as the DDE request for its name answers (observed):
     "name",path,items,show
     "item","command",workdir,iconpath,x,y,iconindex,hotkey,minimized
   each line ending CR LF. show is the window's state: 1 restored and
   active, 4 restored (another group active), 7 minimised and not active,
   3 maximised (observed, tests/scripts/dde/names.txt); 2 minimised and
   active (UNVERIFIED). The items: those added since the group was loaded,
   newest first, then the loaded ones in their file's rgiItems order
   (observed: Main of Setup's MAIN.GRP from File Manager to Read Me; the
   7-Zip installer's two new items, Uninstall first; UNVERIFIED for a
   file whose rgiItems order is not its data order). */
static WORD dde_show(HWND hwnd)
{
    BOOL active = (HWND)(WORD)SendMessage(g_client, WM_MDIGETACTIVE, 0, 0) == hwnd;
    if (IsZoomed(hwnd))
        return SW_SHOWMAXIMIZED;
    if (IsIconic(hwnd))
        return active ? SW_SHOWMINIMIZED : SW_SHOWMINNOACTIVE;
    return active ? SW_SHOWNORMAL : SW_SHOWNOACTIVATE;
}

/* A growing text: room doubled as needed (a group of 300 items lists
   some 40K; growing by each piece took seconds, past a client's wait) */
typedef struct {
    LPSTR p;
    WORD len, room;
} text;

static BOOL put(text *b, const char FAR *s)
{
    WORD n = (WORD)s_len(s), k;
    if ((DWORD)b->len + n + 1 > b->room) {
        DWORD room = b->room ? b->room : 256;
        LPSTR q;
        while (room < (DWORD)b->len + n + 1)
            room *= 2;
        if (room > 0xFFF0UL)
            room = 0xFFF0UL;
        if ((DWORD)b->len + n + 1 > room || (q = mem_realloc(b->p, room)) == NULL)
            return FALSE;
        b->p = q;
        b->room = (WORD)room;
    }
    for (k = 0; k <= n; k++)
        b->p[b->len + k] = s[k];
    b->len += n;
    return TRUE;
}

LPSTR group_dde_text(HWND hwnd)
{
    group FAR *g = grp_of(hwnd);
    text b;
    char num[8];
    WORD i, last = 0;
    BOOL ok;
    if (!g)
        return NULL;
    b.p = NULL;
    b.len = b.room = 0;
    ok = put(&b, "\"") && put(&b, g->name) && put(&b, "\",") && put(&b, g->path) && put(&b, ",");
    s_utoa(num, g->nz);
    ok = ok && put(&b, num) && put(&b, ",");
    s_utoa(num, dde_show(hwnd));
    ok = ok && put(&b, num) && put(&b, "\r\n");
    for (i = 0; ok && i < g->nz; i++) {
        item FAR *keep = g->sel;
        itemprops ip;
        item FAR *t = NULL;
        WORD k;
        for (k = 0; k < g->nz; k++)     /* the next in lorder */
            if (g->z[k]->lorder >= last && (!t || g->z[k]->lorder < t->lorder) &&
                (i == 0 || g->z[k]->lorder != last))
                t = g->z[k];
        if (!t)
            break;
        last = t->lorder;
        g->sel = t;
        if (!group_get_props(hwnd, &ip)) {
            g->sel = keep;
            ok = FALSE;
            break;
        }
        g->sel = keep;
        ok = put(&b, "\"") && put(&b, ip.desc) && put(&b, "\",\"") && put(&b, ip.cmd) &&
             put(&b, "\",") && put(&b, ip.dir) && put(&b, ",") && put(&b, t->iconpath) &&
             put(&b, ",");
        s_itoa(num, t->x);
        ok = ok && put(&b, num) && put(&b, ",");
        s_itoa(num, t->y);
        ok = ok && put(&b, num) && put(&b, ",");
        s_utoa(num, t->iicon);
        ok = ok && put(&b, num) && put(&b, ",");
        s_itoa(num, (int)ip.hotkey);    /* observed: signed (99999: -31073) */
        ok = ok && put(&b, num) && put(&b, ip.minimized ? ",1\r\n" : ",0\r\n");
        itemprops_free(&ip);
    }
    if (!ok) {
        mem_free(b.p);
        return NULL;
    }
    return b.p;
}

static item FAR *item_named(group FAR *g, const char FAR *name)
{
    WORD i;
    for (i = 0; i < g->nz; i++)
        if (!s_icmp(g->z[i]->name, name))
            return g->z[i];
    return NULL;
}

BOOL group_delete_named(HWND hwnd, const char FAR *name)
{
    group FAR *g = grp_of(hwnd);
    item FAR *t = g ? item_named(g, name) : NULL;
    if (!t)
        return FALSE;
    remove_item(hwnd, g, t);
    free_item(t);
    return write_group(g);
}

/* DDE ReplaceItem: delete the item; the next AddItem takes its place. */
BOOL group_replace_named(HWND hwnd, const char FAR *name)
{
    group FAR *g = grp_of(hwnd);
    item FAR *t = g ? item_named(g, name) : NULL;
    if (!t)
        return FALSE;
    g->have_replaced = TRUE;
    g->replaced_x = t->x;
    g->replaced_y = t->y;
    g->replaced_z = sindex(g, t);       /* its slot */
    remove_item(hwnd, g, t);
    free_item(t);
    return write_group(g);
}

/* Program Group Properties with a different file (observed): the group
   is written to the new file, the old one is deleted, and the same
   GroupN= entry names the new file. */
BOOL group_set_file(HWND hwnd, const char FAR *path)
{
    group FAR *g = grp_of(hwnd);
    LPSTR old, oldfull, n;
    OFSTRUCT of;
    if (!g)
        return FALSE;
    if (!s_icmp(g->path, path) || (g->full && !s_icmp(g->full, path)))
        return TRUE;
    {   /* the same file under another spelling: writing it and then
           deleting the "old" one would lose the group */
        OFSTRUCT a;
        if (OpenFile(g->full ? g->full : g->path, &of, OF_PARSE) != HFILE_ERROR &&
            OpenFile(path, &a, OF_PARSE) != HFILE_ERROR &&
            !s_icmp(of.szPathName, a.szPathName))
            return TRUE;
    }
    n = s_dup(path);
    if (!n)
        return FALSE;
    old = g->path;
    oldfull = g->full;
    g->path = n;
    g->full = NULL;
    if (!write_group(g)) {
        g->path = old;
        g->full = oldfull;
        mem_free(n);
        return FALSE;
    }
    OpenFile(oldfull ? oldfull : old, &of, OF_DELETE);  /* (no search) */
    mem_free(old);
    mem_free(oldfull);
    ini_set_group(g->ininum, g->path);
    return TRUE;
}

/* Program Group Properties on an existing group: a new description. */
BOOL group_rename(HWND hwnd, const char FAR *name)
{
    group FAR *g = grp_of(hwnd);
    LPSTR n = s_dup(name);
    if (!g || !n) {
        mem_free(n);
        return FALSE;
    }
    mem_free(g->name);
    g->name = n;
    SetWindowText(hwnd, n);
    return write_group(g);
}

/* Delete the selected item (observed: the slot count stays, the gap
   closes). */
BOOL group_delete_selected(HWND hwnd)
{
    group FAR *g = grp_of(hwnd);
    item FAR *t;
    if (!g || !g->sel)
        return FALSE;
    t = g->sel;
    remove_item(hwnd, g, t);
    free_item(t);
    return write_group(g);
}

#ifndef W16_WIN2
/* ---- files dropped from File Manager (WM_DROPFILES) ----
 * Observed on Windows 3.1 (tests/scripts/pm/dragdrop*.txt; files dragged
 * from WINFILE.EXE with journalled mouse input):
 * - Group windows accept files (WS_EX_ACCEPTFILES), over their client
 *   and non-client areas and when minimized; the frame and the MDI
 *   client do not (File Manager shows its no-drop cursor there).
 * - Each file becomes an item: description = the file name without its
 *   extension, first letter capital, the rest small ("Notepad",
 *   "Readme"); command line = the full path as dropped, with the
 *   file's directory as working directory (stored as Program Item
 *   Properties stores it: C:\PMDROP\NOTEPAD.EXE plus tag 8101h
 *   "C:\PMDROP\").
 * - Icon: SHELL's ExtractAssociatedIcon. A program's own first icon
 *   (path, 0); a document's associated program as WIN.INI names it
 *   ("notepad.exe", 0); for a file without an icon of its own (a DOS
 *   program, .COM, .BAT, .PIF) SHELL answers with Program Manager's own
 *   file and an index (1, or 6 for a .PIF): the item keeps the dropped
 *   file as icon path with that index, and the bits of our icon there.
 * - A document with no association: a box "Invalid Path", "There is no
 *   association for <path>." (OK, Cancel - the default -; exclamation
 *   icon). Cancel leaves it out; OK adds it with no icon file ("") and
 *   Program Manager's icon 6 (an empty window).
 * - One file dropped on the client area goes where it was dropped: its
 *   icon centred on the point (item position = point - 18, 18). That
 *   includes a minimized group, whose client area is its icon (dropped at
 *   the icon's (22,16): item at (4,-2)). Several files, or a drop on the
 *   caption, go to the next free grid cells (free_cell), in the order
 *   File Manager lists them.
 * - Each new item goes on top of the z-order (the last one selected) and
 *   its data at the end of the file. The file is written after the drop
 *   with the new items in the last slots, in drop order; with Save
 *   Settings on Exit it is written again on exit, in the z-order (new
 *   items first). UNVERIFIED: when exactly the first write happens (a
 *   copy taken two seconds after a drop, File Manager still active, was
 *   unchanged; once Program Manager had been activated it was written).
 * - With Auto Arrange the group is arranged afterwards.
 * - Neither EditLevel nor NoFileMenu stops a drop (observed).
 * - The original stops at 50 items per group (a drop of 50 files on Main
 *   left 50 items; its message was not seen: the test harness stalls on
 *   it). w16 has no such limit (Zero-One-Infinity).
 * - Program Manager is not activated by a drop. */

typedef HICON (FAR PASCAL *EXTRACTASSOC)(HINSTANCE, LPSTR, UINT FAR *);

/* The icon for a dropped file as ExtractAssociatedIcon answers (see
   above). Fills t->iconpath, iicon and the bits; FALSE if SHELL has no
   answer (the caller then falls back to choose_icon). */
static BOOL dropped_icon(item FAR *t, const char FAR *file)
{
    static EXTRACTASSOC fn;
    char own[144];                      /* DOS paths: OFSTRUCT's own bound */
    LPSTR buf;
    UINT index = 0;
    HICON h;
    BOOL ok;
    int n = s_len(file);
    if (!fn) {
        HMODULE shell = GetModuleHandle("SHELL");
        if (shell)
            fn = (EXTRACTASSOC)GetProcAddress(shell, "ExtractAssociatedIcon");
        if (!fn)
            return FALSE;
    }
    /* SHELL may write a path of its own (an associated program's) */
    buf = mem_alloc(n + 260);
    if (!buf)
        return FALSE;
    s_cpy(buf, file, n + 1);
    h = fn(g_hinst, buf, &index);
    if (!h) {
        mem_free(buf);
        return FALSE;
    }
    ok = icon_bits(t, h);
    DestroyIcon(h);
    if (GetModuleFileName(g_hinst, own, sizeof own) && !s_icmp(buf, own))
        s_cpy(buf, file, n + 1);        /* our own icon: the file's path */
    t->iconpath = s_dup(buf);
    t->iicon = index;
    mem_free(buf);
    if (!ok || !t->iconpath) {
        mem_free(t->icon);
        mem_free(t->iconpath);
        t->icon = t->iconpath = NULL;
        t->cbhdr = t->cband = t->cbxor = 0;
        return FALSE;
    }
    make_icon(t);
    return TRUE;
}

/* Add one dropped file to group g; at_point: put it at (x, y). */
static BOOL drop_file(HWND hwnd, group FAR *g, LPSTR file, BOOL at_point, int x, int y)
{
    item FAR *t;
    LPSTR desc, dir;
    int n = s_len(file), d = dir_part(file, n), e;
    char found[144];                    /* FindExecutable's: DOS paths */

    BOOL noassoc = FALSE;

    /* a document needs an association (observed message) */
    if (!is_program(file) && (UINT)FindExecutable(file, NULL, found) <= 32) {
        if (ask(g_frame, IDS_INVALIDPATH, IDS_NOASSOC, file,
                MB_OKCANCEL | MB_ICONEXCLAMATION | MB_DEFBUTTON2) != IDOK)
            return FALSE;
        noassoc = TRUE;
        /* the box let other messages in: the group may have gone */
        if ((g = grp_of(hwnd)) == NULL)
            return FALSE;
    }
    if (!grow_slots(g))
        return FALSE;
    /* the description: the name without extension, "Capitalised" */
    for (e = n; e > d && file[e - 1] != '.'; e--)
        ;
    if (e == d)
        e = n + 1;
    desc = mem_alloc(e - d);
    dir = mem_alloc(d + 1);
    t = (item FAR *)mem_alloc(sizeof(item));
    if (!desc || !dir || !t) {
        mem_free(desc);
        mem_free(dir);
        mem_free((LPSTR)t);
        return FALSE;
    }
    s_cpy(desc, file + d, e - d);
    AnsiLower(desc);
    AnsiUpperBuff(desc, 1);
    /* the working directory: without its last backslash, except a root */
    s_cpy(dir, file, d + 1);
    if (d > 1 && dir[d - 1] == '\\' && !(d == 3 && dir[1] == ':'))
        dir[d - 1] = 0;
    if (!set_fields(t, desc, file, dir, 0, FALSE)) {
        mem_free(desc);
        mem_free(dir);
        free_item(t);
        return FALSE;
    }
    mem_free(desc);
    mem_free(dir);
    if (noassoc) {                      /* observed: "" and our icon 6 */
        t->iconpath = s_dup("");
        t->iicon = 6;
        fetch_bits(t, "PROGMAN.EXE", 6);
        make_icon(t);
    } else if (!dropped_icon(t, file)) {
        choose_icon(t, file);
    }
    if (at_point) {
        t->x = x;
        t->y = y;
    } else {
        free_cell(hwnd, g, &t->x, &t->y);
    }
    place(g, t, 0, g->nz);              /* on top, in the next slot */
    data_append(g, t);
    invalidate_item(hwnd, g->sel);
    g->sel = t;
    invalidate_item(hwnd, t);
    g->dirty = TRUE;
    return TRUE;
}

static void drop_files(HWND hwnd, HDROP h)
{
    group FAR *g = grp_of(hwnd);
    UINT n = DragQueryFile(h, (UINT)-1, NULL, 0), i;
    WORD before = g ? g->nz : 0;
    POINT pt;
    BOOL in_client = DragQueryPoint(h, &pt);
    for (i = 0; (g = grp_of(hwnd)) != NULL && i < n; i++) {
        UINT len = DragQueryFile(h, i, NULL, 0);
        LPSTR file = mem_alloc(len + 1);
        if (!file)
            break;
        DragQueryFile(h, i, file, len + 1);
        /* the icon centred on the point: ICON_DX plus half an icon */
        drop_file(hwnd, g, file, n == 1 && in_client,
                  pt.x - ICON_DX - GetSystemMetrics(SM_CXICON) / 2,
                  pt.y - ICON_DY - GetSystemMetrics(SM_CYICON) / 2);
        mem_free(file);
    }
    DragFinish(h);
    g = grp_of(hwnd);
    if (g && g_autoarrange)
        group_arrange(hwnd);
    if (g && g->nz > before)
        write_group(g);                 /* the new ones in the last slots */
    if (g)
        group_rescroll(hwnd);
}
#endif

/* ---- the window ---- */

#ifdef PM_DEBUGLOG
void dbg(const char FAR *s, int v);
#endif

LRESULT CALLBACK __export GroupWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    group FAR *g = grp_of(hwnd);
    item FAR *t;

#ifdef PM_DEBUGLOG
    if (msg == WM_SYSCOMMAND)
        dbg("GroupWndProc WM_SYSCOMMAND", wp);
    if (msg == WM_CLOSE)
        dbg("GroupWndProc WM_CLOSE", 0);
#endif
    switch (msg) {
    case WM_PAINT:
        if (g) {
            paint(hwnd, g);
            return 0;
        }
        break;
    case WM_MDIACTIVATE:
    case WM_NCACTIVATE:                 /* also sent when the frame changes */
        if (g)
            invalidate_item(hwnd, g->sel);
        break;
    case WM_SIZE:
        if (g && g_autoarrange && wp != SIZE_MINIMIZED)
            group_arrange(hwnd);
        else if (g && wp != SIZE_MINIMIZED)
            group_rescroll(hwnd);
        break;
    case WM_HSCROLL:
    case WM_VSCROLL:
        group_scroll(hwnd, msg == WM_HSCROLL ? SB_HORZ : SB_VERT, wp, (short)LOWORD(lp));
        return 0;
    case WM_LBUTTONDOWN:
        SendMessage(g_client, WM_MDIACTIVATE, (WPARAM)hwnd, 0);
#ifndef W16_WIN2
        /* a press off the items starts no drag (the last press's square
           stays set when its button came up outside the group) */
        SetRectEmpty(&drag_rc);
#endif
        if (g && (t = hit(hwnd, g, (short)LOWORD(lp), (short)HIWORD(lp))) != NULL) {
            select_item(hwnd, g, t);
#ifndef W16_WIN2
            drag_press(hwnd, (short)LOWORD(lp), (short)HIWORD(lp));
#endif
        }
        return 0;
#ifndef W16_WIN2
    case WM_MOUSEMOVE:
        if (g && (wp & MK_LBUTTON))
            drag_move(hwnd, g, (short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_LBUTTONUP:
        SetRectEmpty(&drag_rc);
        return 0;
    case 0x022B:                        /* WM_QUERYDROPOBJECT */
        if (drag_src && g)
            return 1;
        break;
    case 0x022A:                        /* WM_DROPOBJECT */
        if (drag_src && g)
            return drag_drop(hwnd, g, lp);
        break;
#endif
    case WM_LBUTTONDBLCLK:
        if (g && (t = hit(hwnd, g, (short)LOWORD(lp), (short)HIWORD(lp))) != NULL) {
            select_item(hwnd, g, t);
            group_open_selected(hwnd);
        }
        return 0;
    case WM_KEYDOWN:
        if (!g)
            break;
        switch (wp) {
        case VK_LEFT:  t = neighbour(g, -1, 0); break;
        case VK_RIGHT: t = neighbour(g, 1, 0);  break;
        case VK_UP:    t = neighbour(g, 0, -1); break;
        case VK_DOWN:  t = neighbour(g, 0, 1);  break;
        /* (Home and End move nothing: observed on Windows 3.1 with real
           keys, tests/scripts/input/pmhotlaunch.txt's first runs) */
        default:       return 0;
        }
        select_item(hwnd, g, t);
        return 0;
    case WM_CHAR:
        /* observed: the current item goes to the bottom, then the first
           item from the top whose name starts with the letter is
           selected (and so raised) */
        if (g && g->nz) {
            char c = (char)wp;
            WORD k;
            int cur = g->sel ? zindex(g, g->sel) : -1;
            if (c >= 'a' && c <= 'z')
                c -= 'a' - 'A';
            for (k = 0; k < g->nz; k++) {
                char f = g->z[k]->name[0];
                if (f >= 'a' && f <= 'z')
                    f -= 'a' - 'A';
                if (f == c)
                    break;
            }
            if (k == g->nz)
                return 0;               /* UNVERIFIED: no match, nothing moves */
            if (cur >= 0)
                lower_item(g, cur);
            for (k = 0; k < g->nz; k++) {
                char f = g->z[k]->name[0];
                if (f >= 'a' && f <= 'z')
                    f -= 'a' - 'A';
                if (f == c) {
                    item FAR *t = g->z[k];
                    if (t == g->sel)    /* the only match: raise it again */
                        raise_item(g, k);
                    else
                        select_item(hwnd, g, t);
                    break;
                }
            }
        }
        return 0;
    case WM_SYSCOMMAND:
        /* observed: closing a group (Ctrl+F4, its Close command) only
           minimizes it; it stays in Order= and its file */
        if ((wp & 0xFFF0) != SC_CLOSE)
            break;
        /* fall through */
    case WM_CLOSE:
        ShowWindow(hwnd, SW_MINIMIZE);
        return 0;
#ifndef W16_WIN2
    case WM_DROPFILES:
        drop_files(hwnd, (HDROP)wp);
        return 0;
#endif
    case WM_DESTROY:
        if (g) {
            unlink_group(g);
            free_group(g);
        }
        break;
    }
    return DefMDIChildProc(hwnd, msg, wp, lp);
}

BOOL group_register(void)
{
    WNDCLASS wc;
#ifndef W16_WIN2
    LOGFONT lf;                         /* Windows 2.x: the system font */
#endif

#ifdef W16_WIN2
    {   /* LoadIcon can't read 3.x-format icons: our own reader can */
        LPSTR own = icon_file("PROGMAN.EXE");
        def_icon = own ? icon_extract(own, 2) : NULL;
        mem_free(own);
        if (!def_icon)
            def_icon = LoadIcon(NULL, IDI_APPLICATION);
    }
#else
    def_icon = LoadIcon(g_hinst, MAKEINTRESOURCE(IDI_DEFITEM));
#endif
#ifndef W16_WIN2
    /* the icon title font, as the user configured it (Windows 3.1) */
    if (SystemParametersInfo(SPI_GETICONTITLELOGFONT, sizeof lf, &lf, 0))
        title_font = CreateFontIndirect(&lf);
#else
    {   /* Windows 2.x: 8-point Helv, the small font of the time */
        HDC dc = GetDC(NULL);
        int h = (8 * GetDeviceCaps(dc, LOGPIXELSY) + 36) / 72;
        ReleaseDC(NULL, dc);
        title_font = CreateFont(-h, 0, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                                VARIABLE_PITCH | FF_SWISS, "Helv");
    }
#endif

    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = GroupWndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = g_hinst;
#ifdef W16_WIN2
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);     /* TODO: 2.x icons */
#else
    wc.hIcon = LoadIcon(g_hinst, MAKEINTRESOURCE(IDI_GROUP));
#endif
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = cls_group;
    return RegisterClass(&wc) != 0;
}


/* ---- shortcut keys ----
   As Windows 3.1's Program Manager does it (real keys, tests/scripts/
   input/pmhotlaunch.txt, pmhotwin.txt, pmhotself.txt, pmhotdup.txt): the
   key is given to the windows of the program an item started
   (WM_SETHOTKEY, as they are made), and USER switches to them from any
   program; only while Program Manager is active does the key start an item
   (main.c, WinMain's loop). The key is the .GRP's word: virtual key low,
   modifiers high (01h Shift, 02h Ctrl, 04h Alt, 08h a key of the extended
   part of the keyboard). The 08h is left out here: 3.1 passes it on, and
   USER never matches a key with it, so Ctrl+Alt+Insert started a program
   and never found it again. */

#define HK_MATCH 0x07FF                 /* what is compared */

/** @brief An item's shortcut key, without the extended bit.
 *  @param t the item @return the key, 0 for none */
static WORD item_key(item FAR *t)
{
    WORD n;
    const BYTE FAR *k = find_tag(t, TAG_HOTKEY, &n);
    return k && n >= 2 ? rd16(k, 0) & HK_MATCH : 0;
}

/**
 * @brief The item that has a shortcut key.
 * @param hk the key
 * @param skip an item not to look at (the one being edited), or NULL
 * @param pg gets its group
 * @return the first one, NULL for none
 */
static item FAR *key_item(WORD hk, item FAR *skip, group FAR * FAR *pg)
{
    group FAR *g;
    WORD i;
    for (g = first; g && (hk &= HK_MATCH); g = g->next)
        for (i = 0; i < g->nz; i++)
            if (g->z[i] != skip && item_key(g->z[i]) == hk) {
                *pg = g;
                return g->z[i];
            }
    return NULL;
}

/**
 * @brief Another item's use of a shortcut key (Program Item Properties).
 * @param hk the key
 * @param except the group whose selected item is being edited, NULL for a
 *        new item
 * @param iname gets the other item's name @param gname its group's
 * @return whether there is one
 */
BOOL group_key_used(WORD hk, HWND except, LPCSTR FAR *iname, LPCSTR FAR *gname)
{
    group FAR *g, FAR *e = except ? grp_of(except) : NULL;
    item FAR *t = key_item(hk, e ? e->sel : NULL, &g);
    if (!t)
        return FALSE;
    *iname = t->name;
    *gname = g->name;
    return TRUE;
}

/** @brief Whether an item is still there (messages went by meanwhile).
 *  @param t the item @return TRUE if some group has it */
static BOOL item_there(item FAR *t)
{
    group FAR *g;
    for (g = first; g; g = g->next)
        if (zindex(g, t) >= 0)
            return TRUE;
    return FALSE;
}

/**
 * @brief An item started, from its Properties: its program, in its
 *        directory; WINOA386's questions about it answered from now on
 *        (dde.c), its windows given the item's shortcut key.
 * @param t the item (it may be gone afterwards)
 * @return FALSE: not started
 */
static item FAR *starting;               /* start_item's, in ShellExecute */

static BOOL start_item(item FAR *t)
{
    item FAR *before = starting;
    itemprops ip;
    BOOL ok;
    if (!item_props(t, &ip))
        return FALSE;
    starting = t;
    ok = pm_exec(g_frame, ip.cmd, ip.dir, ip.minimized, FALSE);
    starting = before;
    if (ok) {
        dde_launched(pm_last_inst, &ip);
        if (item_there(t))
            t->inst = pm_last_inst;
    }
    itemprops_free(&ip);
    return ok;
}

/**
 * @brief A program has been started: no item's any more that had the same
 *        instance handle before (KERNEL uses them again).
 * @param inst it
 */
void group_forget_inst(HINSTANCE inst)
{
    group FAR *g;
    WORD i;
    for (g = first; g; g = g->next)
        for (i = 0; i < g->nz; i++)
            if (g->z[i]->inst == inst)
                g->z[i]->inst = 0;
}

#ifndef W16_WIN2
/** @brief The item that started a program. @param inst the program
 *  @return the item, NULL for none */
static item FAR *inst_item(HINSTANCE inst)
{
    group FAR *g;
    WORD i;
    for (g = first; g && inst; g = g->next)
        for (i = 0; i < g->nz; i++)
            if (g->z[i]->inst == inst)
                return g->z[i];
    return NULL;
}

/**
 * @brief A top-level window made somewhere (the shell hook's message): one
 *        of a program an item started gets the item's shortcut key.
 * @param w the window
 */
void group_new_window(HWND w)
{
    item FAR *t;
    WORD hk;
    if (!IsWindow(w))
        return;
    t = inst_item((HINSTANCE)GetWindowWord(w, GWW_HINSTANCE));
    if (t && (hk = item_key(t)) != 0)
        SendMessage(w, WM_SETHOTKEY, hk, 0);
}

/**
 * @brief Program Manager started a second time, by an item of its own (3.1,
 *        pmhotself.txt): the running one's window gets the item's shortcut
 *        key, its description as the title and its icon; with Run
 *        Minimized it goes to its icon.
 *        Its message comes while ShellExecute still runs.
 * @param inst the second one
 * @return TRUE if it has been minimized
 */
BOOL group_self_started(HINSTANCE inst)
{
    static HICON own;                   /* the copy the class has */
    item FAR *t = starting && item_there(starting) ? starting : inst_item(inst);
    WORD n, hk;
    HICON h;
    if (!t)
        return FALSE;
    if ((hk = item_key(t)) != 0)
        SendMessage(g_frame, WM_SETHOTKEY, hk, 0);
    SetWindowText(g_frame, t->name);
    if ((h = t->hicon ? CopyIcon(g_hinst, t->hicon) : NULL) != NULL) {
        SetClassWord(g_frame, GCW_HICON, (WORD)h);
        if (own)
            DestroyIcon(own);
        own = h;
    }
    if (!find_tag(t, TAG_MINIMIZE, &n))
        return FALSE;
    ShowWindow(g_frame, SW_MINIMIZE);
    return TRUE;
}

/**
 * @brief A key pressed in Program Manager: the item that has it as its
 *        shortcut key started.
 * @param hk the key (virtual key low, modifiers high)
 * @return TRUE if an item has it
 */
BOOL group_hotkey(WORD hk)
{
    group FAR *g;
    item FAR *t = key_item(hk, NULL, &g);
    if (!t)
        return FALSE;
    if (start_item(t) && g_minonrun)
        ShowWindow(g_frame, SW_MINIMIZE);
    return TRUE;
}
#endif
