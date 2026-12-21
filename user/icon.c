/*
 * icon.c - icons, cursors and bitmaps from resources.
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

typedef struct ICONHDR {
    int  hotx, hoty, cx, cy, wbytes;
    BYTE planes, bpp;
} ICONHDR;

typedef struct CACHE {
    WORD next;
    HMODULE mod;
    WORD id;                    /* integer name, or an atom of a string name */
    WORD cursor;
    HGLOBAL h;
} CACHE;
typedef CACHE __near *PCACHE;
static WORD cache;

static int dib_colors(const BITMAPINFOHEADER __far *bi)
{
    if (bi->biClrUsed)
        return (int)bi->biClrUsed;
    return bi->biBitCount <= 8 ? 1 << bi->biBitCount : 0;
}

/* make an icon/cursor block from an RT_ICON/RT_CURSOR resource (DIB) */
static HGLOBAL make_block(const BYTE __far *res, BOOL cursor)
{
    const BITMAPINFOHEADER __far *bi;
    int hotx = 0, hoty = 0, cx, cy, wb, nc, planes, bpp;
    const BYTE __far *xorbits, *andbits;
    HGLOBAL g;
    BYTE __far *p;
    DWORD xorsize, andsize;
    HBITMAP bm;
    static struct { BITMAPINFOHEADER h; RGBQUAD c[2]; } mono = {
        { sizeof(BITMAPINFOHEADER), 0, 0, 1, 1, 0, 0, 0, 0, 2, 0 },
        { { 0, 0, 0, 0 }, { 255, 255, 255, 0 } }
    };
    if (cursor) {
        hotx = ((const WORD __far *)res)[0];
        hoty = ((const WORD __far *)res)[1];
        res += 4;
    }
    bi = (const BITMAPINFOHEADER __far *)res;
    if (bi->biSize != sizeof(BITMAPINFOHEADER))
        return 0;                       /* UNVERIFIED: 2.x-format resources */
    cx = (int)bi->biWidth;
    cy = (int)bi->biHeight / 2;
    /* an icon's "hot spot" is its centre (3.1: Program Manager's .GRP
       files keep 16,16 in the icon headers DumpIcon gives) */
    if (!cursor) {
        hotx = cx / 2;
        hoty = cy / 2;
    }
    nc = dib_colors(bi);
    /* (a resource that is no icon: none, rather than a block's size
       wrapped or a lock of nothing written through; USER audit, H27) */
    if (cx <= 0 || cy <= 0 || cx > 1024 || cy > 1024 || nc < 0 || nc > 256)
        return 0;
    xorbits = res + bi->biSize + nc * sizeof(RGBQUAD);
    {
        DWORD xrow = ((cx * bi->biBitCount + 31) / 32) * 4;
        andbits = xorbits + xrow * cy;
    }
    wb = ((cx + 15) / 16) * 2;
    if (cursor || bi->biBitCount == 1) {
        planes = bpp = 1;
        if (!cursor) {
            planes = GetDeviceCaps(hdcScreen, PLANES);
            bpp = GetDeviceCaps(hdcScreen, BITSPIXEL);
        }
    } else {
        planes = GetDeviceCaps(hdcScreen, PLANES);
        bpp = GetDeviceCaps(hdcScreen, BITSPIXEL);
    }
    andsize = (DWORD)wb * cy;
    xorsize = (DWORD)(((cx * bpp + 15) / 16) * 2) * cy * planes;
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, sizeof(ICONHDR) + andsize + xorsize);
    if (!g)
        return 0;
    p = (BYTE __far *)GlobalLock(g);
    if (!p) {
        GlobalFree(g);
        return 0;
    }
    {
        ICONHDR __far *h = (ICONHDR __far *)p;
        h->hotx = hotx;
        h->hoty = hoty;
        h->cx = cx;
        h->cy = cy;
        h->wbytes = wb;
        h->planes = (BYTE)planes;
        h->bpp = (BYTE)bpp;
    }
    /* the AND mask: a mono bitmap from the DIB's mask */
    mono.h.biWidth = cx;
    mono.h.biHeight = cy;
    bm = CreateBitmap(cx, cy, 1, 1, NULL);
    if (bm) {
        SetDIBits(hdcScreen, bm, 0, cy, andbits, (BITMAPINFO __far *)&mono, DIB_RGB_COLORS);
        GetBitmapBits(bm, andsize, p + sizeof(ICONHDR));
        DeleteObject(bm);
    }
    /* the XOR image, in the device's format */
    {
        BITMAPINFOHEADER __far *xb;
        HGLOBAL hx = GlobalAlloc(GMEM_MOVEABLE, bi->biSize + nc * sizeof(RGBQUAD));
        xb = hx ? (BITMAPINFOHEADER __far *)GlobalLock(hx) : 0;
        if (!xb) {
            if (hx)
                GlobalFree(hx);
            GlobalUnlock(g);
            GlobalFree(g);
            return 0;
        }
        fmemcpy(xb, bi, (WORD)(bi->biSize + nc * sizeof(RGBQUAD)));
        xb->biHeight = cy;
        if (planes == 1 && bpp == 1)
            bm = CreateBitmap(cx, cy, 1, 1, NULL);
        else
            bm = CreateCompatibleBitmap(hdcScreen, cx, cy);
        if (bm) {
            SetDIBits(hdcScreen, bm, 0, cy, xorbits, (BITMAPINFO __far *)xb, DIB_RGB_COLORS);
            GetBitmapBits(bm, xorsize, p + sizeof(ICONHDR) + andsize);
            DeleteObject(bm);
        }
        GlobalUnlock(hx);
        GlobalFree(hx);
    }
    GlobalUnlock(g);
    return g;
}

/* pick the image of an icon/cursor directory that suits the display:
   32x32, the most bits per pixel the display has, and among those the
   most colours it has (an icon entry's bColorCount, 3.1 SDK vol. 4, 1.2.1;
   a cursor's is 0). Observed on 3.1: DRIVERS.CPL's and SND.CPL's icons
   have two 4-bit images, of 8 and of 16 colours, and VGA shows the
   16-colour one (w16 took the first, the 8-colour one, in other colours).
   UNVERIFIED: Windows' choice in other cases */
static WORD pick(const BYTE __far *dir, BOOL cursor)
{
    WORD n = ((const WORD __far *)dir)[2], i, best = 0;
    int bestbits = -1, bestcol = -1;
    int maxbits = GetDeviceCaps(hdcScreen, PLANES) * GetDeviceCaps(hdcScreen, BITSPIXEL);
    int maxcol = GetDeviceCaps(hdcScreen, NUMCOLORS);
    for (i = 0; i < n; i++) {
        const BYTE __far *e = dir + 6 + 14 * i;
        int w, bits, col = 0;
        if (cursor) {
            w = ((const WORD __far *)e)[0];
            bits = ((const WORD __far *)e)[3];
        } else {
            w = e[0];
            bits = ((const WORD __far *)e)[3];
            col = e[2];
        }
        if (w != 32 && n > 1)
            continue;
        if (bits > maxbits)
            continue;
        if (col > maxcol && maxcol > 0)
            col = -1;           /* more colours than shown: a last choice */
        if (bits > bestbits || (bits == bestbits && col > bestcol)) {
            bestbits = bits;
            bestcol = col;
            best = ((const WORD __far *)e)[6];
        }
    }
    if (!best && n)
        best = ((const WORD __far *)(dir + 6))[6];
    return best;
}

/* RT_ICON/RT_CURSOR data as LoadResource gives it: the DIB of the file,
   or already a device-format block when the module's resource handler is
   USER's (LoadDIBIconHandler/LoadDIBCursorHandler below, which w16's
   KERNEL installs for every module loaded after USER, as 3.1's does: 9.4) */
static BOOL is_dib(const BYTE __far *p, BOOL cursor)
{
    return *(const DWORD __far *)(p + (cursor ? 4 : 0)) == sizeof(BITMAPINFOHEADER);
}

static HGLOBAL block_from_resource(const BYTE __far *p, WORD size, BOOL cursor)
{
    HGLOBAL g;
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
    {
        const ICONHDR __far *h = (const ICONHDR __far *)p;
        DWORD need = sizeof(ICONHDR) + (DWORD)h->wbytes * h->cy +
                     (DWORD)(((h->cx * h->bpp + 15) / 16) * 2) * h->cy * h->planes;
        if (size && need > size && need <= n)
            size = (WORD)need;
    }
    if (size && size < n)
        n = size;
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, n);
    if (g) {
        fmemcpy(GlobalLock(g), p, n);
        GlobalUnlock(g);
    }
    return g;
}

/* The resource handlers (USER.356, 357; KERNEL calls them as
   handler(hMem, hModule, hResInfo), SetResourceHandler's interface, 3.1
   SDK): read the resource's DIB from the file and return a discardable
   block in device format (TK26: 3.1's icon blocks are discardable, 0100h).
   hMem is the discarded block to reuse, or 0. */
static HGLOBAL dib_handler(HGLOBAL hmem, HMODULE mod, HRSRC res, BOOL cursor)
{
    DWORD size = SizeofResource(mod, res);
    HGLOBAL raw, blk;
    HFILE f;
    BYTE __far *p, __far *q;
    DWORD n;
    /* a block that holds data (not discarded) is the resource itself, as
       KERNEL's default handler, which 3.1's handler calls first, gives it
       back (TK81): Win32s's icon handler fills an AllocResource block with
       a Win32 program's icon and calls this one with it. w16 read the
       file's bytes instead, WIN32S.EXE's own, and the icon was lost */
    if (hmem && !(GlobalFlags(hmem) & GMEM_DISCARDED)) {
        p = (BYTE __far *)GlobalLock(hmem);
        blk = p && is_dib(p, cursor) ? make_block(p, cursor) : 0;
        {
            char b[80];
            wsprintf(b, "DIB %s handler: a block that holds data, %s\r\n",
                     (LPCSTR)(cursor ? "cursor" : "icon"), (LPCSTR)(blk ? "a DIB" : "not a DIB"));
            ulog(b);
        }
        if (p)
            GlobalUnlock(hmem);
        if (!blk)
            return hmem;
        n = GlobalSize(blk);
        if (!GlobalReAlloc(hmem, n, GMEM_MOVEABLE)) {
            GlobalFree(blk);
            return 0;
        }
        fmemcpy(GlobalLock(hmem), GlobalLock(blk), (WORD)n);
        GlobalUnlock(hmem);
        GlobalUnlock(blk);
        GlobalFree(blk);
        return hmem;
    }
    if (!size)
        return 0;
    raw = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!raw)
        return 0;
    p = (BYTE __far *)GlobalLock(raw);
    f = AccessResource(mod, res);
    if (f == HFILE_ERROR || _lread(f, p, (UINT)size) != (UINT)size) {
        if (f != HFILE_ERROR)
            _lclose(f);
        GlobalUnlock(raw);
        GlobalFree(raw);
        return 0;
    }
    _lclose(f);
    blk = is_dib(p, cursor) ? make_block(p, cursor) : 0;
    GlobalUnlock(raw);
    GlobalFree(raw);
    if (!blk)
        return 0;
    n = GlobalSize(blk);
    if (hmem && GlobalReAlloc(hmem, n, GMEM_MOVEABLE)) {
        q = (BYTE __far *)GlobalLock(hmem);
        fmemcpy(q, GlobalLock(blk), (WORD)n);
        GlobalUnlock(hmem);
        GlobalUnlock(blk);
        GlobalFree(blk);
        return hmem;
    }
    GlobalReAlloc(blk, 0, GMEM_MODIFY | GMEM_DISCARDABLE);
    return blk;
}

/* USER.459, DumpIcon(lpInfo, lpLen, lplpAND, lplpXOR) (Schulman ch. 6;
   the third parameter is the AND mask's, as Program Manager's .GRP files
   show, not the XOR image's as written there): the parts of an icon/cursor
   block (CURSORICONINFO, which is the
   ICONHDR above): the header's length, where the XOR image and the AND
   mask are; the result's low word the AND mask's bytes, its high word
   the XOR image's (all planes). Program Manager writes its .GRP icons
   with it (cbANDPlane, cbXORPlane) - a stub answering 0 left its pointers
   unset, and it faulted on w16's USER when an item was dropped on it.
   Observed on Windows 3.1 on SVGA.DRV (SV1's icon section, and 3.1's
   group files at 8, 16 and 24 bits per pixel): the low word stays 128
   for a 32 x 32 icon at any depth (w16 gave the bytes of one plane of
   the XOR image, the same only at VGA's 1 bit per plane, so 3.1's
   Program Manager on w16's USER wrote 3072-byte AND masks at 24 bits). */
DWORD WINAPI U_DUMPICON(BYTE __far *info, WORD __far *len, BYTE __far * __far *andp,
                        BYTE __far * __far *xorp)
{
    const ICONHDR __far *h = (const ICONHDR __far *)info;
    DWORD plane, andsize;
    if (!info)
        return 0;
    andsize = (DWORD)h->wbytes * h->cy;
    plane = (DWORD)(((h->cx * h->bpp + 15) / 16) * 2) * h->cy;   /* one plane */
    if (len)
        *len = sizeof(ICONHDR);
    if (andp)
        *andp = info + sizeof(ICONHDR);
    if (xorp)
        *xorp = info + sizeof(ICONHDR) + andsize;
    return MAKELONG((WORD)andsize, (WORD)(plane * h->planes));
}

/* USER.455, GetIconID(hRes, type): the id of the image LoadIcon would
   take from an icon (type 3) or cursor (1) group directory block (the
   RT_GROUP_ICON/CURSOR resource as read; Schulman ch. 6). SHELL's
   ExtractIcon asks it (ARCHITECTURE.md 13). The choice is pick()'s. */
WORD WINAPI U_GETICONID(HGLOBAL h, DWORD type)
{
    const BYTE __far *dir = h ? (const BYTE __far *)GlobalLock(h) : 0;
    WORD id;
    if (!dir)
        return 0;
    id = pick(dir, type == 1);
    GlobalUnlock(h);
    return id;
}

/* USER.456, LoadIconHandler(hRes, bNew): the RT_ICON image in hRes (a
   DIB when bNew, as SHELL reads it from the file) made a device icon in
   that same block, reallocated (Schulman ch. 6); the block is the
   HICON. UNVERIFIED: bNew FALSE (2.x-format icons): left as they are. */
HICON WINAPI U_LOADICONHANDLER(HGLOBAL h, BOOL bnew)
{
    BYTE __far *p;
    HGLOBAL blk;
    DWORD n;
    if (!h || !bnew)
        return (HICON)h;
    p = (BYTE __far *)GlobalLock(h);
    if (!p)
        return 0;
    blk = is_dib(p, FALSE) ? make_block(p, FALSE) : 0;
    GlobalUnlock(h);
    if (!blk)
        return 0;
    n = GlobalSize(blk);
    if (!GlobalReAlloc(h, n, GMEM_MOVEABLE)) {
        GlobalFree(blk);
        return 0;
    }
    fmemcpy(GlobalLock(h), GlobalLock(blk), (WORD)n);
    GlobalUnlock(h);
    GlobalUnlock(blk);
    GlobalFree(blk);
    return (HICON)h;
}

HGLOBAL WINAPI U_LOADDIBICONHANDLER(HGLOBAL hmem, HMODULE mod, HRSRC res)
{
    return dib_handler(hmem, mod, res, FALSE);
}

HGLOBAL WINAPI U_LOADDIBCURSORHANDLER(HGLOBAL hmem, HMODULE mod, HRSRC res)
{
    return dib_handler(hmem, mod, res, TRUE);
}

HICON load_icon_cursor(HINSTANCE hinst, LPCSTR name, BOOL cursor)
{
    HMODULE mod;
    HRSRC r;
    HGLOBAL gd, gi, h;
    const BYTE __far *dir;
    WORD id, key;
    PCACHE c;
    if (!hinst) {
        WORD n = LOWORD((DWORD)name);
        /* the display's system cursors and icons; USER's own others */
        mod = (ISATOM(name) && n >= 32512 && n < 32646) ? hModDisplay : hModUser;
    } else
        mod = K_GETEXEPTR(hinst);
    /* (a string name's atom is added once, for a new entry: an AddAtom
       on every call raised its count for good) */
    key = ISATOM(name) ? LOWORD((DWORD)name) : FindAtom(name);
    for (c = (PCACHE)cache; key && c; c = (PCACHE)c->next)
        if (c->mod == mod && c->id == key && c->cursor == (WORD)cursor)
            return (HICON)c->h;
    r = FindResource(mod ? mod : hinst, name, cursor ? RT_GROUP_CURSOR : RT_GROUP_ICON);
    if (!r)
        return 0;
    gd = LoadResource(mod, r);
    dir = (const BYTE __far *)LockResource(gd);
    if (!dir)
        return 0;
    id = pick(dir, cursor);
    GlobalUnlock(gd);
    FreeResource(gd);
    r = FindResource(mod, MAKEINTRESOURCE(id), cursor ? RT_CURSOR : RT_ICON);
    if (!r)
        return 0;
    gi = LoadResource(mod, r);
    h = block_from_resource((const BYTE __far *)LockResource(gi), (WORD)SizeofResource(mod, r),
                            cursor);
    GlobalUnlock(gi);
    FreeResource(gi);
    if (!h)
        return 0;
    if (!ISATOM(name))
        key = AddAtom(name);
    c = (PCACHE)LocalAlloc(LPTR, sizeof(CACHE));
    if (c) {
        c->mod = mod;
        c->id = key;
        c->cursor = cursor;
        c->h = h;
        c->next = cache;
        cache = (WORD)c;
    }
    return (HICON)h;
}

/* A module goes (its last instance ended, or the library was freed):
   its icons and cursors go from the cache, as Windows 3.1 frees a
   module's resources with it. w16 kept them for good: a cache entry and
   its block for each program run (tests/vmtasksoak.sh: a USER heap item
   and a global block for every run of Notepad, Calculator, Cardfile or
   Write), and the next module given the same handle was answered with
   the old one's icon. A block that is still the cursor or a class's icon
   or cursor stays (only its entry goes). */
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
        if (c->id >= 0xC000u)
            DeleteAtom(c->id);
        LocalFree((HLOCAL)c);
    }
}

/* a bad name: 0 (3.1, US27; LoadBitmap too) */
HICON WINAPI LoadIcon(HINSTANCE hinst, LPCSTR name)
{
    if (GP_BAD(name))
        return 0;
    return load_icon_cursor(hinst, name, FALSE);
}

HCURSOR WINAPI LoadCursor(HINSTANCE hinst, LPCSTR name)
{
    if (GP_BAD(name))
        return 0;
    return (HCURSOR)load_icon_cursor(hinst, name, TRUE);
}

static HGLOBAL create_icon(int hotx, int hoty, int cx, int cy, BYTE planes, BYTE bpp,
                           const void __far *andb, const void __far *xorb)
{
    WORD wb = ((cx + 15) / 16) * 2;
    DWORD andsize = (DWORD)wb * cy;
    DWORD xorsize = (DWORD)(((cx * bpp + 15) / 16) * 2) * cy * planes;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, sizeof(ICONHDR) + andsize + xorsize);
    BYTE __far *p;
    ICONHDR __far *h;
    if (!g)
        return 0;
    p = (BYTE __far *)GlobalLock(g);
    h = (ICONHDR __far *)p;
    h->hotx = hotx;
    h->hoty = hoty;
    h->cx = cx;
    h->cy = cy;
    h->wbytes = wb;
    h->planes = planes;
    h->bpp = bpp;
    fmemcpy(p + sizeof(ICONHDR), andb, (WORD)andsize);
    fmemcpy(p + sizeof(ICONHDR) + andsize, xorb, (WORD)xorsize);
    GlobalUnlock(g);
    return g;
}

HICON WINAPI CreateIcon(HINSTANCE hinst, int cx, int cy, BYTE planes, BYTE bpp,
                        const void __far *andb, const void __far *xorb)
{
    char b[80];
    (void)hinst;
    /* [w16] userlog=1: the icons a program makes (Win32s's image lists) */
    wsprintf(b, "CreateIcon %dx%d planes %d bpp %d\r\n", cx, cy, planes, bpp);
    ulog(b);
    if (GP_BAD(andb) || GP_BAD(xorb))   /* bad bits: 0 (3.1, US27) */
        return 0;
    if (cx <= 0 || cy <= 0)             /* no size: 0 (3.1, US50) */
        return 0;
    return (HICON)create_icon(cx / 2, cy / 2, cx, cy, planes, bpp, andb, xorb);
}

HCURSOR WINAPI CreateCursor(HINSTANCE hinst, int hx, int hy, int cx, int cy,
                            const void __far *andb, const void __far *xorb)
{
    (void)hinst;
    if (GP_BAD(andb) || GP_BAD(xorb))
        return 0;
    if (cx <= 0 || cy <= 0)             /* no size: 0 (3.1, US50) */
        return 0;
    return (HCURSOR)create_icon(hx, hy, cx, cy, 1, 1, andb, xorb);
}

static BOOL is_cached(HGLOBAL h)
{
    PCACHE c;
    for (c = (PCACHE)cache; c; c = (PCACHE)c->next)
        if (c->h == h)
            return TRUE;
    return FALSE;
}

BOOL WINAPI DestroyIcon(HICON h)
{
    if (!h)
        return FALSE;                   /* observed (US50) */
    if (!is_cached((HGLOBAL)h))
        GlobalFree((HGLOBAL)h);
    return TRUE;
}

BOOL WINAPI DestroyCursor(HCURSOR h)
{
    return DestroyIcon((HICON)h);
}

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

HCURSOR WINAPI CopyCursor(HINSTANCE hinst, HCURSOR h)
{
    return (HCURSOR)CopyIcon(hinst, (HICON)h);
}

void draw_icon(HDC hdc, int x, int y, HICON hi)
{
    BYTE __far *p = (BYTE __far *)GlobalLock((HGLOBAL)hi);
    ICONHDR __far *h = (ICONHDR __far *)p;
    HBITMAP band, bxor, old;
    DWORD andsize;
    if (!p)
        return;
    andsize = (DWORD)h->wbytes * h->cy;
    band = CreateBitmap(h->cx, h->cy, 1, 1, p + sizeof(ICONHDR));
    bxor = CreateBitmap(h->cx, h->cy, h->planes, h->bpp, p + sizeof(ICONHDR) + andsize);
    /* the masks go through black and white whatever the DC's colours
       (w16's Program Manager draws its icons with a highlight background
       colour left in the DC: Windows 3.1's icons stay right) */
    {
        COLORREF tc = SetTextColor(hdc, RGB(0, 0, 0)), bc = SetBkColor(hdc, RGB(255, 255, 255));
        old = SelectObject(hdcMem, band);
        BitBlt(hdc, x, y, h->cx, h->cy, hdcMem, 0, 0, SRCAND);
        SelectObject(hdcMem, bxor);
        BitBlt(hdc, x, y, h->cx, h->cy, hdcMem, 0, 0, SRCINVERT);
        SelectObject(hdcMem, old);
        SetTextColor(hdc, tc);
        SetBkColor(hdc, bc);
    }
    DeleteObject(band);
    DeleteObject(bxor);
    GlobalUnlock((HGLOBAL)hi);
}

BOOL WINAPI DrawIcon(HDC hdc, int x, int y, HICON h)
{
    if (!h)
        return FALSE;
    draw_icon(hdc, x, y, h);
    return TRUE;
}

/* a colour of a 1-bit DIB's table that keeps it monochrome */
static int bw(BYTE r, BYTE g, BYTE b)
{
    return (r == 0 && g == 0 && b == 0) || (r == 255 && g == 255 && b == 255);
}

/* LoadBitmap: a DIB resource made into a device bitmap; hinst NULL means
   the display driver's OBM_* bitmaps. Observed on 3.1 (US40): a 1-bit
   DIB is a monochrome bitmap when its colour table holds only black and
   white (in either order), else a bitmap of the screen's format in its
   own colours (Win32s's Freecell: CARDS.DLL's hearts and diamonds are
   1-bit red and white; w16 drew their pips black) */
HBITMAP WINAPI LoadBitmap(HINSTANCE hinst, LPCSTR name)
{
    HMODULE mod = hinst ? K_GETEXEPTR(hinst) : hModDisplay;
    HRSRC r = GP_BAD(name) ? 0 : FindResource(mod, name, RT_BITMAP);
    HGLOBAL g;
    const BITMAPINFOHEADER __far *bi;
    HBITMAP bm = 0;
    int cx, cy, nc, mono;
    const BYTE __far *bits;
    if (!r)
        return 0;
    g = LoadResource(mod, r);
    bi = (const BITMAPINFOHEADER __far *)LockResource(g);
    if (!bi) {
        FreeResource(g);
        return 0;
    }
    if (bi->biSize == sizeof(BITMAPCOREHEADER)) {
        const BITMAPCOREHEADER __far *bc = (const BITMAPCOREHEADER __far *)bi;
        cx = bc->bcWidth;
        cy = bc->bcHeight;
        mono = bc->bcBitCount == 1 && bc->bcPlanes == 1;
        nc = bc->bcBitCount <= 8 ? 1 << bc->bcBitCount : 0;
        bits = (const BYTE __far *)bi + bc->bcSize + nc * sizeof(RGBTRIPLE);
        if (mono) {
            const RGBTRIPLE __far *t = (const RGBTRIPLE __far *)((const BYTE __far *)bi + bc->bcSize);
            mono = bw(t[0].rgbtRed, t[0].rgbtGreen, t[0].rgbtBlue) &&
                   bw(t[1].rgbtRed, t[1].rgbtGreen, t[1].rgbtBlue);
        }
    } else {
        cx = (int)bi->biWidth;
        cy = (int)bi->biHeight;
        mono = bi->biBitCount == 1 && bi->biPlanes == 1;
        nc = dib_colors(bi);
        bits = (const BYTE __far *)bi + bi->biSize + nc * sizeof(RGBQUAD);
        if (mono) {
            const RGBQUAD __far *q = (const RGBQUAD __far *)((const BYTE __far *)bi + bi->biSize);
            mono = bw(q[0].rgbRed, q[0].rgbGreen, q[0].rgbBlue) &&
                   (nc < 2 || bw(q[1].rgbRed, q[1].rgbGreen, q[1].rgbBlue));
        }
    }
    bm = mono ? CreateBitmap(cx, cy, 1, 1, NULL) : CreateCompatibleBitmap(hdcScreen, cx, cy);
    if (bm)
        SetDIBits(hdcScreen, bm, 0, cy, bits, (BITMAPINFO __far *)bi, DIB_RGB_COLORS);
    GlobalUnlock(g);
    FreeResource(g);
    return bm;
}
