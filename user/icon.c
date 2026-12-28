/**
 * @file icon.c
 * @brief Icons, cursors and bitmaps from resources.
 *
 * An HICON or HCURSOR is a global block holding a 12-byte header (hot spot
 * x, y, width, height, bytes per row, planes, bits per pixel), the AND mask
 * and then the XOR image in the display driver's format: the layout
 * Program Manager copies into .GRP files (ARCHITECTURE.md 6.11) and the one
 * DISPLAY's SetCursor takes (CURSORSHAPE, Windows 3.1 DDK). USER makes the
 * device bits through GDI, as US1 saw Windows 3.1's do: SetDIBits into a
 * bitmap, then GetBitmapBits. The system cursors and icons (IDC_*, IDI_*)
 * come from the display driver's resources; LoadIcon/LoadCursor give the
 * same handle for the same resource (a cache, per module and name).
 */
#include "user.h"

extern HMODULE hModDisplay;

/** An icon's or cursor's header; its AND mask and image follow. */
typedef struct ICONHDR {
    int  hotx, hoty, cx, cy, wbytes;
    BYTE planes, bpp;
} ICONHDR;

/** A loaded icon or cursor. */
typedef struct CACHE {
    WORD next;
    HMODULE mod;
    WORD id;                    /* integer name, or an atom of a string name */
    WORD cursor;
    HGLOBAL h;
} CACHE;
typedef CACHE __near *PCACHE;
static WORD cache;

/** The most an icon's side is, and what the system's are chosen for. */
#define SIDE_MAX    1024
#define ICON_SIDE   32
/** An icon or cursor directory: its header's size, an entry's. */
#define DIR_HEAD    6
#define DIR_ENTRY   14
/** The numbers of the display's own cursors and icons. */
#define SYS_FIRST   32512
#define SYS_LAST    32645
/** The first atom of a string. */
#define STRING_ATOM 0xC000u
/** GetIconID's type for a cursor. */
#define TYPE_CURSOR 1

/* ---- blocks ---- */

/** @brief The bytes of a row of a device bitmap's plane. */
static WORD row_bytes(int cx, int bpp)
{
    return ((cx * bpp + 15) / 16) * 2;
}

/** @brief The size of an icon's AND mask. */
static DWORD mask_size(const ICONHDR __far *h)
{
    return (DWORD)h->wbytes * h->cy;
}

/** @brief The size of an icon's image. */
static DWORD image_size(const ICONHDR __far *h)
{
    return (DWORD)row_bytes(h->cx, h->bpp) * h->cy * h->planes;
}

/** @brief An icon's AND mask. */
static BYTE __far *mask_of(ICONHDR __far *h)
{
    return (BYTE __far *)(h + 1);
}

/** @brief An icon's image. */
static BYTE __far *image_of(ICONHDR __far *h)
{
    return mask_of(h) + mask_size(h);
}

/** @brief Makes an icon's block, its bits not filled. @param head its header
 *         (wbytes is set here) @return it, 0 without memory */
static HGLOBAL new_block(ICONHDR *head)
{
    ICONHDR __far *h;
    HGLOBAL g;
    head->wbytes = row_bytes(head->cx, 1);
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, sizeof(ICONHDR) + mask_size(head) + image_size(head));
    if (!g)
        return 0;
    h = (ICONHDR __far *)GlobalLock(g);
    if (!h) {
        GlobalFree(g);
        return 0;
    }
    *h = *head;
    GlobalUnlock(g);
    return g;
}

/**
 * @brief Moves a block's contents into another, which gets its size.
 * @param to   the block to fill; it may be discarded
 * @param from the block to empty; freed
 * @return FALSE without memory, both as they were
 */
static BOOL move_block(HGLOBAL to, HGLOBAL from)
{
    DWORD n = GlobalSize(from);
    if (!GlobalReAlloc(to, n, GMEM_MOVEABLE))
        return FALSE;
    fmemcpy(GlobalLock(to), GlobalLock(from), (WORD)n);
    GlobalUnlock(to);
    GlobalUnlock(from);
    GlobalFree(from);
    return TRUE;
}

/* ---- from a DIB ---- */

/** @brief How many colours a DIB's table has. */
static int dib_colors(const BITMAPINFOHEADER __far *bi)
{
    if (bi->biClrUsed)
        return (int)bi->biClrUsed;
    return bi->biBitCount <= 8 ? 1 << bi->biBitCount : 0;
}

/**
 * @brief Gets a DIB's bits in a bitmap's format.
 * @param bm   a bitmap of that format, deleted here; 0: nothing is done
 * @param cy   the DIB's height
 * @param bits its bits
 * @param bi   its header and colours
 * @param out  receives them
 * @param size how many bytes
 */
static void convert(HBITMAP bm, int cy, const BYTE __far *bits, const BITMAPINFO __far *bi,
                    BYTE __far *out, DWORD size)
{
    if (!bm)
        return;
    SetDIBits(hdcScreen, bm, 0, cy, bits, (BITMAPINFO __far *)bi, DIB_RGB_COLORS);
    GetBitmapBits(bm, size, out);
    DeleteObject(bm);
}

/**
 * @brief Makes a block from an RT_ICON or RT_CURSOR resource (a DIB).
 *
 * An icon's "hot spot" is its centre (3.1: Program Manager's .GRP files keep
 * 16,16 in the icon headers DumpIcon gives).
 * @param res    the resource
 * @param cursor TRUE for a cursor: monochrome, its hot spot before the DIB
 * @return the block; 0 without memory, or for a resource that is none (none,
 *         rather than a block's size wrapped or a lock of nothing written
 *         through; USER audit, H27). UNVERIFIED: 2.x-format resources
 */
static HGLOBAL make_block(const BYTE __far *res, BOOL cursor)
{
    static struct { BITMAPINFOHEADER h; RGBQUAD c[2]; } mono = {
        { sizeof(BITMAPINFOHEADER), 0, 0, 1, 1, 0, 0, 0, 0, 2, 0 },
        { { 0, 0, 0, 0 }, { 255, 255, 255, 0 } }
    };
    const BITMAPINFOHEADER __far *bi;
    BITMAPINFO __far *xb;
    const BYTE __far *bits;
    ICONHDR head, __far *h;
    HGLOBAL g, gb;
    WORD hsize;
    int nc;
    if (cursor) {
        head.hotx = ((const WORD __far *)res)[0];
        head.hoty = ((const WORD __far *)res)[1];
        res += 4;
    }
    bi = (const BITMAPINFOHEADER __far *)res;
    if (bi->biSize != sizeof(BITMAPINFOHEADER))
        return 0;
    head.cx = (int)bi->biWidth;
    head.cy = (int)bi->biHeight / 2;
    nc = dib_colors(bi);
    if (head.cx <= 0 || head.cy <= 0 || head.cx > SIDE_MAX || head.cy > SIDE_MAX || nc < 0 || nc > 256)
        return 0;
    if (!cursor) {
        head.hotx = head.cx / 2;
        head.hoty = head.cy / 2;
    }
    head.planes = cursor ? 1 : (BYTE)GetDeviceCaps(hdcScreen, PLANES);
    head.bpp = cursor ? 1 : (BYTE)GetDeviceCaps(hdcScreen, BITSPIXEL);
    /* the DIB's header with the image's height alone, not the mask's too */
    hsize = (WORD)bi->biSize + nc * sizeof(RGBQUAD);
    gb = GlobalAlloc(GMEM_MOVEABLE, hsize);
    if (!gb)
        return 0;
    g = new_block(&head);
    if (!g) {
        GlobalFree(gb);
        return 0;
    }
    xb = (BITMAPINFO __far *)GlobalLock(gb);
    fmemcpy(xb, bi, hsize);
    xb->bmiHeader.biHeight = head.cy;
    h = (ICONHDR __far *)GlobalLock(g);
    bits = res + hsize;
    convert(head.planes == 1 && head.bpp == 1 ? CreateBitmap(head.cx, head.cy, 1, 1, NULL)
                                              : CreateCompatibleBitmap(hdcScreen, head.cx, head.cy),
            head.cy, bits, xb, image_of(h), image_size(h));
    /* the mask follows the image, its rows whole DWORDs */
    bits += (DWORD)((head.cx * bi->biBitCount + 31) / 32) * 4 * head.cy;
    mono.h.biWidth = head.cx;
    mono.h.biHeight = head.cy;
    convert(CreateBitmap(head.cx, head.cy, 1, 1, NULL), head.cy, bits, (BITMAPINFO __far *)&mono,
            mask_of(h), mask_size(h));
    GlobalUnlock(g);
    GlobalUnlock(gb);
    GlobalFree(gb);
    return g;
}

/**
 * @brief Picks the image of an icon or cursor directory that suits the
 *        display: 32x32, the most bits per pixel the display has, and among
 *        those the most colours it has (an icon entry's bColorCount, 3.1 SDK
 *        vol. 4, 1.2.1; a cursor's is 0).
 *
 * Observed on 3.1: DRIVERS.CPL's and SND.CPL's icons have two 4-bit images, of
 * 8 and of 16 colours, and VGA shows the 16-colour one (w16 took the first, the
 * 8-colour one, in other colours). UNVERIFIED: Windows' choice in other cases.
 * @param dir    the directory
 * @param cursor TRUE for a cursor's
 * @return the image's id, 0 for an empty directory
 */
static WORD pick(const BYTE __far *dir, BOOL cursor)
{
    int maxbits = GetDeviceCaps(hdcScreen, PLANES) * GetDeviceCaps(hdcScreen, BITSPIXEL);
    int maxcol = GetDeviceCaps(hdcScreen, NUMCOLORS), bestbits = -1, bestcol = -1, side, bits, col;
    WORD n = ((const WORD __far *)dir)[2], i, best = 0;
    const BYTE __far *e = dir + DIR_HEAD;
    const WORD __far *v;
    for (i = 0; i < n; i++, e += DIR_ENTRY) {
        v = (const WORD __far *)e;
        side = cursor ? v[0] : e[0];
        col = cursor ? 0 : e[2];
        bits = v[3];
        if ((side != ICON_SIDE && n > 1) || bits > maxbits)
            continue;
        if (col > maxcol && maxcol > 0)
            col = -1;           /* more colours than shown: a last choice */
        if (bits > bestbits || (bits == bestbits && col > bestcol)) {
            bestbits = bits;
            bestcol = col;
            best = v[6];
        }
    }
    return best || !n ? best : ((const WORD __far *)(dir + DIR_HEAD))[6];
}

/* ---- the resource handlers ---- */

/**
 * @brief Whether a resource's data is a DIB.
 *
 * RT_ICON and RT_CURSOR data as LoadResource gives it: the DIB of the file, or
 * already a device-format block when the module's resource handler is USER's
 * (LoadDIBIconHandler and LoadDIBCursorHandler below, which w16's KERNEL installs
 * for every module loaded after USER, as 3.1's does: 9.4).
 */
static BOOL is_dib(const BYTE __far *p, BOOL cursor)
{
    return *(const DWORD __far *)(p + (cursor ? 4 : 0)) == sizeof(BITMAPINFOHEADER);
}

/**
 * @brief Makes a block of a loaded resource. @param p its data, or NULL @param size
 *        its size in the file @return the block, 0 on failure
 */
static HGLOBAL block_from_resource(const BYTE __far *p, WORD size, BOOL cursor)
{
    const ICONHDR __far *h;
    HGLOBAL g;
    DWORD need;
    WORD n;
    if (!p)
        return 0;
    if (is_dib(p, cursor))
        return make_block(p, cursor);
    n = (WORD)GlobalSize(GlobalHandle(FP_SEG(p)));
    /* the resource's own size is that of the DIB in the file; a block the
       DIB handler made (below) is in the device's format, which may be
       bigger (256 colours: a 32 x 32 icon of 16 colours takes 744 bytes in
       the file and 1166 as the device's): the whole of it, then */
    h = (const ICONHDR __far *)p;
    need = sizeof(ICONHDR) + mask_size(h) + image_size(h);
    if (size && need > size && need <= n)
        size = (WORD)need;
    if (size && size < n)
        n = size;
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, n);
    if (g) {
        fmemcpy(GlobalLock(g), p, n);
        GlobalUnlock(g);
    }
    return g;
}

/** @brief Makes a block of a DIB in a block. @param g the
 *         block with the DIB; it stays @return the new one, 0 if g holds none */
static HGLOBAL block_of(HGLOBAL g, BOOL cursor)
{
    const BYTE __far *p = (const BYTE __far *)GlobalLock(g);
    HGLOBAL blk;
    if (!p)
        return 0;
    blk = is_dib(p, cursor) ? make_block(p, cursor) : 0;
    GlobalUnlock(g);
    return blk;
}

/** @brief Reads a resource from its file. @return a block with it, 0 on
 *         failure */
static HGLOBAL read_resource(HMODULE mod, HRSRC res)
{
    DWORD size = SizeofResource(mod, res);
    HGLOBAL g = size ? GlobalAlloc(GMEM_MOVEABLE, size) : 0;
    HFILE f = g ? AccessResource(mod, res) : HFILE_ERROR;
    BOOL ok = FALSE;
    if (f != HFILE_ERROR) {
        ok = _lread(f, GlobalLock(g), (UINT)size) == (UINT)size;
        GlobalUnlock(g);
        _lclose(f);
    }
    if (g && !ok) {
        GlobalFree(g);
        g = 0;
    }
    return g;
}

/**
 * @brief The resource handlers' work (USER.356, 357): reads the resource's DIB
 *        from the file and returns a discardable block in device format (TK26:
 *        3.1's icon blocks are discardable, 0100h).
 *
 * KERNEL calls them as handler(hMem, hModule, hResInfo), SetResourceHandler's
 * interface (3.1 SDK). A block that holds data (not discarded) is the resource
 * itself, as KERNEL's default handler, which 3.1's handler calls first, gives
 * it back (TK81): Win32s's icon handler fills an AllocResource block with a
 * Win32 program's icon and calls this one with it. w16 read the file's bytes
 * instead, WIN32S.EXE's own, and the icon was lost.
 * @param hmem   the discarded block to reuse, one with data, or 0
 * @param cursor TRUE for a cursor
 * @return the block, 0 on failure
 */
static HGLOBAL dib_handler(HGLOBAL hmem, HMODULE mod, HRSRC res, BOOL cursor)
{
    BOOL full = hmem && !(GlobalFlags(hmem) & GMEM_DISCARDED);
    HGLOBAL raw = full ? hmem : read_resource(mod, res), blk;
    char b[80];
    if (!raw)
        return 0;
    blk = block_of(raw, cursor);
    if (full) {
        wsprintf(b, "DIB %s handler: a block that holds data, %s\r\n",
                 (LPCSTR)(cursor ? "cursor" : "icon"), (LPCSTR)(blk ? "a DIB" : "not a DIB"));
        ulog(b);
        if (!blk || move_block(hmem, blk))
            return hmem;
        GlobalFree(blk);
        return 0;
    }
    GlobalFree(raw);
    if (!blk)
        return 0;
    if (hmem && move_block(hmem, blk))
        return hmem;
    GlobalReAlloc(blk, 0, GMEM_MODIFY | GMEM_DISCARDABLE);
    return blk;
}

/**
 * @brief USER.459, DumpIcon (Schulman ch. 6): the parts of an icon's or
 *        cursor's block (CURSORICONINFO, which is ICONHDR).
 *
 * The third parameter is the AND mask's, as Program Manager's .GRP files show,
 * not the XOR image's as written there. Program Manager writes its .GRP icons
 * with it (cbANDPlane, cbXORPlane) - a stub answering 0 left its pointers
 * unset, and it faulted on w16's USER when an item was dropped on it. Observed
 * on Windows 3.1 on SVGA.DRV (SV1's icon section, and 3.1's group files at 8,
 * 16 and 24 bits per pixel): the low word stays 128 for a 32 x 32 icon at any
 * depth (w16 gave the bytes of one plane of the XOR image, the same only at
 * VGA's 1 bit per plane, so 3.1's Program Manager on w16's USER wrote 3072-byte
 * AND masks at 24 bits).
 * @param info the block, locked
 * @param len  receives the header's length, or NULL
 * @param andp receives where the AND mask is, or NULL
 * @param xorp receives where the XOR image is, or NULL
 * @return the AND mask's bytes; in the high word the XOR image's (all planes)
 */
DWORD WINAPI U_DUMPICON(BYTE __far *info, WORD __far *len, BYTE __far * __far *andp,
                        BYTE __far * __far *xorp)
{
    ICONHDR __far *h = (ICONHDR __far *)info;
    if (!info)
        return 0;
    if (len)
        *len = sizeof(ICONHDR);
    if (andp)
        *andp = mask_of(h);
    if (xorp)
        *xorp = image_of(h);
    return MAKELONG((WORD)mask_size(h), (WORD)image_size(h));
}

/**
 * @brief USER.455, GetIconID (Schulman ch. 6): the id of the image LoadIcon would
 *        take. SHELL's ExtractIcon asks it (ARCHITECTURE.md 13).
 * @param h    a group directory: the RT_GROUP_ICON or RT_GROUP_CURSOR resource as
 *             read
 * @param type 3 for an icon's, 1 for a cursor's
 */
WORD WINAPI U_GETICONID(HGLOBAL h, DWORD type)
{
    const BYTE __far *dir = h ? (const BYTE __far *)GlobalLock(h) : 0;
    WORD id;
    if (!dir)
        return 0;
    id = pick(dir, type == TYPE_CURSOR);
    GlobalUnlock(h);
    return id;
}

/**
 * @brief USER.456, LoadIconHandler (Schulman ch. 6): the RT_ICON image in a
 *        block made a device icon in that same block, reallocated.
 * @param h    the block: a DIB, as SHELL reads it from the file
 * @param bnew FALSE for a 2.x-format icon: left as it is (UNVERIFIED)
 * @return the block, which is the HICON; 0 on failure
 */
HICON WINAPI U_LOADICONHANDLER(HGLOBAL h, BOOL bnew)
{
    HGLOBAL blk;
    if (!h || !bnew)
        return (HICON)h;
    blk = block_of(h, FALSE);
    if (!blk)
        return 0;
    if (move_block(h, blk))
        return (HICON)h;
    GlobalFree(blk);
    return 0;
}

/** @brief USER.357, LoadDIBIconHandler. */
HGLOBAL WINAPI U_LOADDIBICONHANDLER(HGLOBAL hmem, HMODULE mod, HRSRC res)
{
    return dib_handler(hmem, mod, res, FALSE);
}

/** @brief USER.356, LoadDIBCursorHandler. */
HGLOBAL WINAPI U_LOADDIBCURSORHANDLER(HGLOBAL hmem, HMODULE mod, HRSRC res)
{
    return dib_handler(hmem, mod, res, TRUE);
}

/* ---- loading ---- */

/** @brief Loads an icon or cursor: the image of its directory that suits the
 *         display. @return a block of its own, 0 on failure */
static HGLOBAL load_image(HMODULE mod, LPCSTR name, BOOL cursor)
{
    HRSRC r = FindResource(mod, name, cursor ? RT_GROUP_CURSOR : RT_GROUP_ICON);
    HGLOBAL g = r ? LoadResource(mod, r) : 0, h;
    const BYTE __far *p;
    WORD id;
    if (!g)
        return 0;
    p = (const BYTE __far *)LockResource(g);
    id = p ? pick(p, cursor) : 0;
    if (p)
        GlobalUnlock(g);
    FreeResource(g);
    r = id ? FindResource(mod, MAKEINTRESOURCE(id), cursor ? RT_CURSOR : RT_ICON) : 0;
    if (!r)
        return 0;
    g = LoadResource(mod, r);
    p = (const BYTE __far *)LockResource(g);
    h = block_from_resource(p, (WORD)SizeofResource(mod, r), cursor);
    if (p)
        GlobalUnlock(g);
    FreeResource(g);
    return h;
}

/**
 * @brief Loads an icon or cursor, once for each module and name.
 * @param hinst  the program; 0 for the system's: the display's own, or USER's
 * @param name   its name or number
 * @param cursor TRUE for a cursor
 * @return it, 0 on failure
 */
HICON load_icon_cursor(HINSTANCE hinst, LPCSTR name, BOOL cursor)
{
    WORD id = LOWORD((DWORD)name), key;
    HMODULE mod;
    HGLOBAL h;
    PCACHE c;
    if (hinst)
        mod = K_GETEXEPTR(hinst);
    else
        mod = ISATOM(name) && id >= SYS_FIRST && id <= SYS_LAST ? hModDisplay : hModUser;
    /* (a string name's atom is added once, for a new entry: an AddAtom
       on every call raised its count for good) */
    key = ISATOM(name) ? id : FindAtom(name);
    for (c = (PCACHE)cache; key && c; c = (PCACHE)c->next)
        if (c->mod == mod && c->id == key && c->cursor == (WORD)cursor)
            return (HICON)c->h;
    h = load_image(mod ? mod : (HMODULE)hinst, name, cursor);
    if (!h)
        return 0;
    c = (PCACHE)LocalAlloc(LPTR, sizeof(CACHE));
    if (c) {
        c->mod = mod;
        c->id = ISATOM(name) ? id : AddAtom(name);
        c->cursor = cursor;
        c->h = h;
        c->next = cache;
        cache = (WORD)c;
    }
    return (HICON)h;
}

/**
 * @brief A module goes (its last instance ended, or the library was freed): its
 *        icons and cursors go from the cache, as Windows 3.1 frees a module's
 *        resources with it.
 *
 * w16 kept them for good: a cache entry and its block for each program run
 * (tests/vmtasksoak.sh: a USER heap item and a global block for every run of
 * Notepad, Calculator, Cardfile or Write), and the next module given the same
 * handle was answered with the old one's icon. A block that is still the cursor
 * or a class's icon or cursor stays (only its entry goes).
 */
void icons_module_gone(HMODULE m)
{
    WORD __far *link = &cache;
    PCACHE c;
    if (!m || m == hModUser || m == hModDisplay)
        return;
    while (*link) {
        c = (PCACHE)*link;
        if (c->mod != m) {
            link = &c->next;
            continue;
        }
        *link = c->next;
        if (c->h && (HCURSOR)c->h != GetCursor() && !class_uses((HANDLE)c->h))
            GlobalFree(c->h);
        if (c->id >= STRING_ATOM)
            DeleteAtom(c->id);
        LocalFree((HLOCAL)c);
    }
}

/** @brief USER.174. @return 0 for a bad name (3.1, US27) */
HICON WINAPI LoadIcon(HINSTANCE hinst, LPCSTR name)
{
    return GP_BAD(name) ? 0 : load_icon_cursor(hinst, name, FALSE);
}

/** @brief USER.173. @return 0 for a bad name (3.1, US27) */
HCURSOR WINAPI LoadCursor(HINSTANCE hinst, LPCSTR name)
{
    return GP_BAD(name) ? 0 : (HCURSOR)load_icon_cursor(hinst, name, TRUE);
}

/* ---- making and copying ---- */

/**
 * @brief Makes an icon or cursor of given bits.
 * @param head its header, but wbytes
 * @param andb the AND mask
 * @param xorb the image
 * @return it; 0 for bad bits (3.1, US27), no size (3.1, US50), or without
 *         memory
 */
static HGLOBAL create_icon(ICONHDR *head, const void __far *andb, const void __far *xorb)
{
    ICONHDR __far *h;
    HGLOBAL g;
    if (GP_BAD(andb) || GP_BAD(xorb) || head->cx <= 0 || head->cy <= 0)
        return 0;
    g = new_block(head);
    if (!g)
        return 0;
    h = (ICONHDR __far *)GlobalLock(g);
    fmemcpy(mask_of(h), andb, (WORD)mask_size(h));
    fmemcpy(image_of(h), xorb, (WORD)image_size(h));
    GlobalUnlock(g);
    return g;
}

/** @brief USER.407. */
HICON WINAPI CreateIcon(HINSTANCE hinst, int cx, int cy, BYTE planes, BYTE bpp,
                        const void __far *andb, const void __far *xorb)
{
    ICONHDR head;
    char b[80];
    (void)hinst;
    /* [w16] userlog=1: the icons a program makes (Win32s's image lists) */
    wsprintf(b, "CreateIcon %dx%d planes %d bpp %d\r\n", cx, cy, planes, bpp);
    ulog(b);
    head.hotx = cx / 2;
    head.hoty = cy / 2;
    head.cx = cx;
    head.cy = cy;
    head.planes = planes;
    head.bpp = bpp;
    return (HICON)create_icon(&head, andb, xorb);
}

/** @brief USER.406. @param hx, hy the hot spot */
HCURSOR WINAPI CreateCursor(HINSTANCE hinst, int hx, int hy, int cx, int cy,
                            const void __far *andb, const void __far *xorb)
{
    ICONHDR head;
    (void)hinst;
    head.hotx = hx;
    head.hoty = hy;
    head.cx = cx;
    head.cy = cy;
    head.planes = head.bpp = 1;
    return (HCURSOR)create_icon(&head, andb, xorb);
}

/** @brief Whether an icon or cursor came from LoadIcon or LoadCursor. */
static BOOL is_cached(HGLOBAL h)
{
    PCACHE c;
    for (c = (PCACHE)cache; c; c = (PCACHE)c->next)
        if (c->h == h)
            return TRUE;
    return FALSE;
}

/** @brief USER.457. @return FALSE for 0 (US50) */
BOOL WINAPI DestroyIcon(HICON h)
{
    if (!h)
        return FALSE;                   /* observed (US50) */
    if (!is_cached((HGLOBAL)h))
        GlobalFree((HGLOBAL)h);
    return TRUE;
}

/** @brief USER.458. */
BOOL WINAPI DestroyCursor(HCURSOR h)
{
    return DestroyIcon((HICON)h);
}

/**
 * @brief USER.368. @return 0 for no icon, or one that cannot be read, not a block of
 *        nothing (USER audit, H27)
 */
HICON WINAPI CopyIcon(HINSTANCE hinst, HICON h)
{
    DWORD n = h ? GlobalSize((HGLOBAL)h) : 0;
    HGLOBAL g;
    void __far *d, __far *s;
    (void)hinst;
    /* (no icon, or one that cannot be read: 0, not a block of nothing;
       USER audit, H27) */
    if (!n || n > 0xFFFFUL)
        return 0;
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, n);
    if (!g)
        return 0;
    d = GlobalLock(g);
    s = GlobalLock((HGLOBAL)h);
    if (d && s)
        fmemcpy(d, s, (WORD)n);
    GlobalUnlock(g);
    if (s)
        GlobalUnlock((HGLOBAL)h);
    if (!d || !s) {
        GlobalFree(g);
        return 0;
    }
    return (HICON)g;
}

/** @brief USER.369. */
HCURSOR WINAPI CopyCursor(HINSTANCE hinst, HCURSOR h)
{
    return (HCURSOR)CopyIcon(hinst, (HICON)h);
}

/* ---- drawing ---- */

/**
 * @brief Draws an icon at x, y.
 *
 * The masks go through black and white whatever the DC's colours (w16's Program
 * Manager draws its icons with a highlight background colour left in the DC:
 * Windows 3.1's icons stay right).
 */
void draw_icon(HDC hdc, int x, int y, HICON hi)
{
    ICONHDR __far *h = (ICONHDR __far *)GlobalLock((HGLOBAL)hi);
    HBITMAP mask, image, old;
    COLORREF tc, bc;
    if (!h)
        return;
    mask = CreateBitmap(h->cx, h->cy, 1, 1, mask_of(h));
    image = CreateBitmap(h->cx, h->cy, h->planes, h->bpp, image_of(h));
    tc = SetTextColor(hdc, RGB(0, 0, 0));
    bc = SetBkColor(hdc, RGB(255, 255, 255));
    old = SelectObject(hdcMem, mask);
    BitBlt(hdc, x, y, h->cx, h->cy, hdcMem, 0, 0, SRCAND);
    SelectObject(hdcMem, image);
    BitBlt(hdc, x, y, h->cx, h->cy, hdcMem, 0, 0, SRCINVERT);
    SelectObject(hdcMem, old);
    SetTextColor(hdc, tc);
    SetBkColor(hdc, bc);
    DeleteObject(mask);
    DeleteObject(image);
    GlobalUnlock((HGLOBAL)hi);
}

/** @brief USER.84. */
BOOL WINAPI DrawIcon(HDC hdc, int x, int y, HICON h)
{
    if (!h)
        return FALSE;
    draw_icon(hdc, x, y, h);
    return TRUE;
}

/** @brief Whether a colour of a 1-bit DIB's table keeps it monochrome. */
static int bw(BYTE r, BYTE g, BYTE b)
{
    return (r == 0 && g == 0 && b == 0) || (r == 255 && g == 255 && b == 255);
}

/** What LoadBitmap needs to know of a DIB. */
typedef struct {
    int  cx, cy;
    BOOL mono;                  /* one bit a pixel, black and white */
    const BYTE __far *bits;
} DIB;

/** @brief Reads a DIB's header, of either kind. */
static void read_dib(const BITMAPINFOHEADER __far *bi, DIB *d)
{
    const BITMAPCOREHEADER __far *bc = (const BITMAPCOREHEADER __far *)bi;
    const BYTE __far *colors = (const BYTE __far *)bi + bi->biSize;     /* (both start with it) */
    const RGBTRIPLE __far *t = (const RGBTRIPLE __far *)colors;
    const RGBQUAD __far *q = (const RGBQUAD __far *)colors;
    int n;
    if (bi->biSize == sizeof(BITMAPCOREHEADER)) {
        d->cx = bc->bcWidth;
        d->cy = bc->bcHeight;
        n = bc->bcBitCount <= 8 ? 1 << bc->bcBitCount : 0;
        d->bits = colors + n * sizeof(RGBTRIPLE);
        d->mono = bc->bcBitCount == 1 && bc->bcPlanes == 1 &&
                  bw(t[0].rgbtRed, t[0].rgbtGreen, t[0].rgbtBlue) &&
                  bw(t[1].rgbtRed, t[1].rgbtGreen, t[1].rgbtBlue);
        return;
    }
    d->cx = (int)bi->biWidth;
    d->cy = (int)bi->biHeight;
    n = dib_colors(bi);
    d->bits = colors + n * sizeof(RGBQUAD);
    d->mono = bi->biBitCount == 1 && bi->biPlanes == 1 &&
              bw(q[0].rgbRed, q[0].rgbGreen, q[0].rgbBlue) &&
              (n < 2 || bw(q[1].rgbRed, q[1].rgbGreen, q[1].rgbBlue));
}

/**
 * @brief USER.175: a DIB resource made into a device bitmap.
 *
 * Observed on 3.1 (US40): a 1-bit DIB is a monochrome bitmap when its colour
 * table holds only black and white (in either order), else a bitmap of the
 * screen's format in its own colours (Win32s's Freecell: CARDS.DLL's hearts and
 * diamonds are 1-bit red and white; w16 drew their pips black).
 * @param hinst the program; 0 for the display driver's OBM_ bitmaps
 * @param name  its name or number
 * @return it; 0 on failure, also for a bad name (3.1, US27)
 */
HBITMAP WINAPI LoadBitmap(HINSTANCE hinst, LPCSTR name)
{
    HMODULE mod = hinst ? K_GETEXEPTR(hinst) : hModDisplay;
    HRSRC r = GP_BAD(name) ? 0 : FindResource(mod, name, RT_BITMAP);
    BITMAPINFOHEADER __far *bi;
    HBITMAP bm = 0;
    HGLOBAL g;
    DIB d;
    if (!r)
        return 0;
    g = LoadResource(mod, r);
    bi = (BITMAPINFOHEADER __far *)LockResource(g);
    if (bi) {
        read_dib(bi, &d);
        bm = d.mono ? CreateBitmap(d.cx, d.cy, 1, 1, NULL)
                    : CreateCompatibleBitmap(hdcScreen, d.cx, d.cy);
        if (bm)
            SetDIBits(hdcScreen, bm, 0, d.cy, d.bits, (BITMAPINFO __far *)bi, DIB_RGB_COLORS);
        GlobalUnlock(g);
    }
    FreeResource(g);
    return bm;
}
