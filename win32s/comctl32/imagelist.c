/*
 * imagelist.c - w16's COMCTL32: image lists (ImageList_*). An image list
 * is two bitmaps, the images side by side and (ILC_MASK) their masks,
 * monochrome, white where the image is transparent; grown by cGrow images
 * at a time. Drawing: ILD_NORMAL the image over its background colour
 * (CLR_NONE: transparent through the mask), ILD_TRANSPARENT through the
 * mask, ILD_MASK the mask; ILD_SELECTED/ILD_FOCUS blended with the
 * highlight colour (every other pixel); an overlay image (1 to 4,
 * INDEXTOOVERLAYMASK) drawn over it. Dragging: an image shown with XOR
 * over the screen while ImageList_DragMove moves it.
 */
#include "cci.h"

typedef struct IL {
    int cx, cy, n, cap, grow;
    UINT flags;
    HBITMAP img, mask;
    COLORREF bk;
    int overlay[5];
} IL;

static HDC mem_dc(HBITMAP b, HBITMAP *old)
{
    HDC dc = CreateCompatibleDC(NULL);
    *old = (HBITMAP)SelectObject(dc, b);
    return dc;
}

static void done_dc(HDC dc, HBITMAP old)
{
    SelectObject(dc, old);
    DeleteDC(dc);
}

/* room for n more images */
static BOOL grow(IL *p, int more)
{
    HDC sdc, ddc, dsc;
    HBITMAP ni, nm = 0, o1, o2;
    int cap;
    if (p->n + more <= p->cap)
        return TRUE;
    cap = p->n + more + p->grow;
    sdc = GetDC(NULL);
    ni = CreateCompatibleBitmap(sdc, cap * p->cx, p->cy);
    ReleaseDC(NULL, sdc);
    if (!ni)
        return FALSE;
    if (p->flags & ILC_MASK) {
        nm = CreateBitmap(cap * p->cx, p->cy, 1, 1, NULL);
        if (!nm) {
            DeleteObject(ni);
            return FALSE;
        }
    }
    if (p->img) {
        ddc = mem_dc(ni, &o1);
        dsc = mem_dc(p->img, &o2);
        BitBlt(ddc, 0, 0, p->n * p->cx, p->cy, dsc, 0, 0, SRCCOPY);
        done_dc(dsc, o2);
        done_dc(ddc, o1);
        DeleteObject(p->img);
    }
    if (nm && p->mask) {
        ddc = mem_dc(nm, &o1);
        dsc = mem_dc(p->mask, &o2);
        BitBlt(ddc, 0, 0, p->n * p->cx, p->cy, dsc, 0, 0, SRCCOPY);
        done_dc(dsc, o2);
        done_dc(ddc, o1);
        DeleteObject(p->mask);
    }
    p->img = ni;
    p->mask = nm;
    p->cap = cap;
    return TRUE;
}

HIMAGELIST WINAPI ImageList_Create(int cx, int cy, UINT flags, int initial, int growby)
{
    IL *p;
    int i;
    if (cx <= 0 || cy <= 0)
        return NULL;
    p = (IL *)cc_alloc(sizeof *p);
    if (!p)
        return NULL;
    p->cx = cx;
    p->cy = cy;
    p->flags = flags;
    p->grow = growby > 0 ? growby : 4;
    p->bk = CLR_NONE;
    for (i = 0; i < 5; i++)
        p->overlay[i] = -1;
    if (!grow(p, initial > 0 ? initial : 1)) {
        cc_free(p);
        return NULL;
    }
    return (HIMAGELIST)p;
}

BOOL WINAPI ImageList_Destroy(HIMAGELIST h)
{
    IL *p = (IL *)h;
    if (!p)
        return FALSE;
    if (p->img)
        DeleteObject(p->img);
    if (p->mask)
        DeleteObject(p->mask);
    cc_free(p);
    return TRUE;
}

int WINAPI ImageList_GetImageCount(HIMAGELIST h)
{
    return h ? ((IL *)h)->n : 0;
}

BOOL WINAPI ImageList_GetIconSize(HIMAGELIST h, int *cx, int *cy)
{
    IL *p = (IL *)h;
    if (!p || !cx || !cy)
        return FALSE;
    *cx = p->cx;
    *cy = p->cy;
    return TRUE;
}

BOOL WINAPI ImageList_SetIconSize(HIMAGELIST h, int cx, int cy)
{
    IL *p = (IL *)h;
    if (!p || cx <= 0 || cy <= 0)
        return FALSE;
    if (p->img)
        DeleteObject(p->img);
    if (p->mask)
        DeleteObject(p->mask);
    p->img = p->mask = 0;
    p->cx = cx;
    p->cy = cy;
    p->n = p->cap = 0;
    return grow(p, 1);
}

COLORREF WINAPI ImageList_SetBkColor(HIMAGELIST h, COLORREF c)
{
    IL *p = (IL *)h;
    COLORREF o;
    if (!p)
        return CLR_NONE;
    o = p->bk;
    p->bk = c;
    return o;
}

COLORREF WINAPI ImageList_GetBkColor(HIMAGELIST h)
{
    return h ? ((IL *)h)->bk : CLR_NONE;
}

BOOL WINAPI ImageList_SetOverlayImage(HIMAGELIST h, int image, int overlay)
{
    IL *p = (IL *)h;
    if (!p || overlay < 1 || overlay > 4)
        return FALSE;
    p->overlay[overlay] = image;
    return TRUE;
}

/* image i from a bitmap (and its mask, or a mask made from a colour) */
static void put(IL *p, int i, HBITMAP bm, HBITMAP mask, COLORREF key, int keyed, int sx)
{
    HDC dd, sd;
    HBITMAP o1, o2;
    dd = mem_dc(p->img, &o1);
    sd = mem_dc(bm, &o2);
    BitBlt(dd, i * p->cx, 0, p->cx, p->cy, sd, sx, 0, SRCCOPY);
    if (p->mask) {
        HDC md;
        HBITMAP o3;
        md = mem_dc(p->mask, &o3);
        if (keyed) {
            /* the mask: white where the key colour is; that colour black
               in the image (so that SRCINVERT-style drawing shows it) */
            COLORREF obk = SetBkColor(sd, key);
            BitBlt(md, i * p->cx, 0, p->cx, p->cy, sd, sx, 0, SRCCOPY);
            SetBkColor(sd, obk);
            SetBkColor(dd, RGB(255, 255, 255));
            SetTextColor(dd, RGB(0, 0, 0));
            BitBlt(dd, i * p->cx, 0, p->cx, p->cy, md, i * p->cx, 0, 0x00220326);  /* DSna */
        } else if (mask) {
            HDC xd;
            HBITMAP o4;
            xd = mem_dc(mask, &o4);
            BitBlt(md, i * p->cx, 0, p->cx, p->cy, xd, sx, 0, SRCCOPY);
            done_dc(xd, o4);
        } else
            PatBlt(md, i * p->cx, 0, p->cx, p->cy, BLACKNESS);
        done_dc(md, o3);
    }
    done_dc(sd, o2);
    done_dc(dd, o1);
}

static int add(IL *p, HBITMAP bm, HBITMAP mask, COLORREF key, int keyed)
{
    BITMAP b;
    int k, n, first;
    if (!p || !bm || !GetObjectA(bm, sizeof b, &b))
        return -1;
    n = b.bmWidth / p->cx;
    if (n <= 0)
        return -1;
    if (!grow(p, n))
        return -1;
    first = p->n;
    for (k = 0; k < n; k++)
        put(p, p->n + k, bm, mask, key, keyed, k * p->cx);
    p->n += n;
    return first;
}

int WINAPI ImageList_Add(HIMAGELIST h, HBITMAP bm, HBITMAP mask)
{
    return add((IL *)h, bm, mask, 0, 0);
}

int WINAPI ImageList_AddMasked(HIMAGELIST h, HBITMAP bm, COLORREF key)
{
    return add((IL *)h, bm, 0, key, 1);
}

BOOL WINAPI ImageList_Replace(HIMAGELIST h, int i, HBITMAP bm, HBITMAP mask)
{
    IL *p = (IL *)h;
    if (!p || i < 0 || i >= p->n || !bm)
        return FALSE;
    put(p, i, bm, mask, 0, 0, 0);
    return TRUE;
}

/* an icon: drawn into the image, its mask into the mask (i -1: added) */
int WINAPI ImageList_ReplaceIcon(HIMAGELIST h, int i, HICON icon)
{
    IL *p = (IL *)h;
    HDC dd, md;
    HBITMAP o1, o2;
    RECT r;
    if (!p || !icon || i >= p->n)
        return -1;
    if (i < 0) {
        if (!grow(p, 1))
            return -1;
        i = p->n++;
    }
    dd = mem_dc(p->img, &o1);
    r.left = i * p->cx;
    r.top = 0;
    r.right = r.left + p->cx;
    r.bottom = p->cy;
    FillRect(dd, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
    DrawIcon(dd, r.left, 0, icon);
    done_dc(dd, o1);
    if (p->mask) {
        /* the mask: where the icon left the black background, transparent
           (an icon black in places is shown through them: UNVERIFIED
           Win32s's way) */
        HDC ad = mem_dc(p->img, &o1);
        md = mem_dc(p->mask, &o2);
        SetBkColor(ad, RGB(0, 0, 0));
        BitBlt(md, r.left, 0, p->cx, p->cy, ad, r.left, 0, SRCCOPY);
        done_dc(md, o2);
        done_dc(ad, o1);
    }
    return i;
}

BOOL WINAPI ImageList_Remove(HIMAGELIST h, int i)
{
    IL *p = (IL *)h;
    HDC dc;
    HBITMAP o;
    if (!p || i >= p->n)
        return FALSE;
    if (i < 0) {                        /* (-1: all) */
        p->n = 0;
        return TRUE;
    }
    if (i < p->n - 1) {
        dc = mem_dc(p->img, &o);
        BitBlt(dc, i * p->cx, 0, (p->n - 1 - i) * p->cx, p->cy, dc, (i + 1) * p->cx, 0, SRCCOPY);
        done_dc(dc, o);
        if (p->mask) {
            dc = mem_dc(p->mask, &o);
            BitBlt(dc, i * p->cx, 0, (p->n - 1 - i) * p->cx, p->cy, dc, (i + 1) * p->cx, 0, SRCCOPY);
            done_dc(dc, o);
        }
    }
    p->n--;
    return TRUE;
}

/* ---- drawing ---- */

static void blend(HDC dc, int x, int y, int cx, int cy, COLORREF c)
{
    /* every other pixel the colour (ILD_BLEND's 50%) */
    static const WORD pat[8] = { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA };
    HBITMAP b = CreateBitmap(8, 8, 1, 1, pat);
    HBRUSH br = CreatePatternBrush(b), ob;
    COLORREF otx = SetTextColor(dc, c), obk = SetBkColor(dc, RGB(255, 255, 255));
    ob = (HBRUSH)SelectObject(dc, br);
    (void)obk;
    PatBlt(dc, x, y, cx, cy, 0x00A000C9);   /* DPa: the colour on every other pixel */
    SelectObject(dc, ob);
    SetTextColor(dc, otx);
    SetBkColor(dc, obk);
    DeleteObject(br);
    DeleteObject(b);
}

static void draw_one(IL *p, int i, HDC dc, int x, int y, int cx, int cy, COLORREF bk, UINT style)
{
    HDC id, md = 0;
    HBITMAP o1, o2 = 0;
    COLORREF otx, obk;
    if (cx <= 0 || cx > p->cx)
        cx = p->cx;
    if (cy <= 0 || cy > p->cy)
        cy = p->cy;
    id = mem_dc(p->img, &o1);
    if (p->mask)
        md = mem_dc(p->mask, &o2);
    otx = SetTextColor(dc, RGB(0, 0, 0));
    obk = SetBkColor(dc, RGB(255, 255, 255));
    if (style & ILD_MASK) {
        if (md)
            BitBlt(dc, x, y, cx, cy, md, i * p->cx, 0, SRCCOPY);
    } else if (md && (bk == CLR_NONE || (style & ILD_TRANSPARENT))) {
        BitBlt(dc, x, y, cx, cy, md, i * p->cx, 0, SRCAND);
        BitBlt(dc, x, y, cx, cy, id, i * p->cx, 0, SRCPAINT);
    } else {
        if (md && bk != CLR_NONE && bk != CLR_DEFAULT) {
            HBRUSH b = CreateSolidBrush(bk);
            RECT r;
            r.left = x;
            r.top = y;
            r.right = x + cx;
            r.bottom = y + cy;
            FillRect(dc, &r, b);
            DeleteObject(b);
            BitBlt(dc, x, y, cx, cy, md, i * p->cx, 0, SRCAND);
            BitBlt(dc, x, y, cx, cy, id, i * p->cx, 0, SRCPAINT);
        } else
            BitBlt(dc, x, y, cx, cy, id, i * p->cx, 0, SRCCOPY);
    }
    SetTextColor(dc, otx);
    SetBkColor(dc, obk);
    if (md)
        done_dc(md, o2);
    done_dc(id, o1);
    if (style & (ILD_SELECTED | ILD_FOCUS))
        blend(dc, x, y, cx, cy, GetSysColor(COLOR_HIGHLIGHT));
}

BOOL WINAPI ImageList_DrawEx(HIMAGELIST h, int i, HDC dc, int x, int y, int cx, int cy,
                             COLORREF bk, COLORREF fg, UINT style)
{
    IL *p = (IL *)h;
    int ov;
    (void)fg;
    if (!p || !dc || i < 0 || i >= p->n)
        return FALSE;
    draw_one(p, i, dc, x, y, cx, cy, bk == CLR_DEFAULT ? p->bk : bk, style);
    ov = (style & ILD_OVERLAYMASK) >> 8;
    if (ov >= 1 && ov <= 4 && p->overlay[ov] >= 0 && p->overlay[ov] < p->n)
        draw_one(p, p->overlay[ov], dc, x, y, cx, cy, CLR_NONE, ILD_TRANSPARENT);
    return TRUE;
}

BOOL WINAPI ImageList_Draw(HIMAGELIST h, int i, HDC dc, int x, int y, UINT style)
{
    return ImageList_DrawEx(h, i, dc, x, y, 0, 0, CLR_DEFAULT, CLR_DEFAULT, style);
}

BOOL WINAPI ImageList_GetImageInfo(HIMAGELIST h, int i, IMAGEINFO *ii)
{
    IL *p = (IL *)h;
    if (!p || !ii || i < 0 || i >= p->n)
        return FALSE;
    ii->hbmImage = p->img;
    ii->hbmMask = p->mask;
    ii->Unused1 = ii->Unused2 = 0;
    ii->rcImage.left = i * p->cx;
    ii->rcImage.top = 0;
    ii->rcImage.right = ii->rcImage.left + p->cx;
    ii->rcImage.bottom = p->cy;
    return TRUE;
}

/* an icon of image i: its image and mask as an icon's */
HICON WINAPI ImageList_GetIcon(HIMAGELIST h, int i, UINT flags)
{
    IL *p = (IL *)h;
    ICONINFO ii;
    HBITMAP img, mask, o1, o2;
    HDC sdc, d1, s1;
    HICON ic;
    if (!p || i < 0 || i >= p->n)
        return NULL;
    sdc = GetDC(NULL);
    img = CreateCompatibleBitmap(sdc, p->cx, p->cy);
    ReleaseDC(NULL, sdc);
    mask = CreateBitmap(p->cx, p->cy, 1, 1, NULL);
    d1 = mem_dc(img, &o1);
    s1 = mem_dc(p->img, &o2);
    BitBlt(d1, 0, 0, p->cx, p->cy, s1, i * p->cx, 0, SRCCOPY);
    done_dc(s1, o2);
    done_dc(d1, o1);
    d1 = mem_dc(mask, &o1);
    if (p->mask) {
        s1 = mem_dc(p->mask, &o2);
        BitBlt(d1, 0, 0, p->cx, p->cy, s1, i * p->cx, 0, SRCCOPY);
        done_dc(s1, o2);
    } else
        PatBlt(d1, 0, 0, p->cx, p->cy, BLACKNESS);
    done_dc(d1, o1);
    (void)flags;
    ii.fIcon = TRUE;
    ii.xHotspot = ii.yHotspot = 0;
    ii.hbmMask = mask;
    ii.hbmColor = img;
    ic = CreateIconIndirect(&ii);
    DeleteObject(img);
    DeleteObject(mask);
    return ic;
}

/* ImageList_LoadImage: a bitmap resource as a strip of cx wide images */
HIMAGELIST WINAPI ImageList_LoadImageA(HINSTANCE inst, LPCSTR name, int cx, int grow_by,
                                       COLORREF key, UINT type, UINT flags)
{
    HBITMAP bm;
    BITMAP b;
    HIMAGELIST il;
    (void)flags;
    if (type != IMAGE_BITMAP) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    bm = LoadBitmapA(inst, name);
    if (!bm || !GetObjectA(bm, sizeof b, &b)) {
        SetLastError(ERROR_INVALID_PARAMETER);  /* (3.1's Win32s: 0, 57h) */
        return NULL;
    }
    if (cx <= 0)
        cx = b.bmHeight;
    il = ImageList_Create(cx, b.bmHeight, key != CLR_NONE ? ILC_MASK : 0, b.bmWidth / cx, grow_by);
    if (il) {
        if (key != CLR_NONE)
            ImageList_AddMasked(il, bm, key);
        else
            ImageList_Add(il, bm, NULL);
    }
    DeleteObject(bm);
    return il;
}

HIMAGELIST WINAPI ImageList_LoadImageW(HINSTANCE inst, LPCWSTR name, int cx, int grow_by,
                                       COLORREF key, UINT type, UINT flags)
{
    (void)inst; (void)name; (void)cx; (void)grow_by; (void)key; (void)type; (void)flags;
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);   /* (3.1's Win32s: a stub) */
    return NULL;
}

/* ImageList_Merge: image 1 with image 2 over it at (dx, dy) */
HIMAGELIST WINAPI ImageList_Merge(HIMAGELIST h1, int i1, HIMAGELIST h2, int i2, int dx, int dy)
{
    IL *a = (IL *)h1, *b = (IL *)h2;
    IL *n;
    HDC dc, sdc;
    HBITMAP o;
    int cx, cy;
    if (!a || !b || i1 < 0 || i1 >= a->n || i2 < 0 || i2 >= b->n)
        return NULL;
    cx = a->cx > b->cx + dx ? a->cx : b->cx + dx;
    cy = a->cy > b->cy + dy ? a->cy : b->cy + dy;
    n = (IL *)ImageList_Create(cx, cy, ILC_MASK, 1, 1);
    if (!n)
        return NULL;
    n->n = 1;
    dc = mem_dc(n->img, &o);
    PatBlt(dc, 0, 0, cx, cy, BLACKNESS);
    draw_one(a, i1, dc, 0, 0, 0, 0, CLR_NONE, ILD_TRANSPARENT);
    draw_one(b, i2, dc, dx, dy, 0, 0, CLR_NONE, ILD_TRANSPARENT);
    done_dc(dc, o);
    dc = mem_dc(n->mask, &o);
    PatBlt(dc, 0, 0, cx, cy, WHITENESS);
    draw_one(a, i1, dc, 0, 0, 0, 0, CLR_NONE, ILD_MASK);
    sdc = dc;
    {
        HDC md;
        HBITMAP om;
        if (b->mask) {
            md = mem_dc(b->mask, &om);
            BitBlt(sdc, dx, dy, b->cx, b->cy, md, i2 * b->cx, 0, SRCAND);
            done_dc(md, om);
        }
    }
    done_dc(dc, o);
    return (HIMAGELIST)n;
}

/* ---- dragging: the image XORed over the screen ---- */

static struct {
    IL *il;
    int i, hx, hy;
    HWND lock;
    int x, y, shown;
} drag;

static void drag_draw(void)
{
    HDC dc;
    if (!drag.il)
        return;
    dc = drag.lock ? GetDCEx(drag.lock, NULL, DCX_CACHE | DCX_LOCKWINDOWUPDATE) : GetDC(NULL);
    if (!dc)
        dc = GetDC(NULL);
    draw_one(drag.il, drag.i, dc, drag.x - drag.hx, drag.y - drag.hy, 0, 0, CLR_NONE, ILD_NORMAL);
    {
        HDC id;
        HBITMAP o;
        id = mem_dc(drag.il->img, &o);
        BitBlt(dc, drag.x - drag.hx, drag.y - drag.hy, drag.il->cx, drag.il->cy, id,
               drag.i * drag.il->cx, 0, DSTINVERT);
        done_dc(id, o);
    }
    ReleaseDC(drag.lock, dc);
}

BOOL WINAPI ImageList_BeginDrag(HIMAGELIST h, int i, int hx, int hy)
{
    IL *p = (IL *)h;
    if (!p || i < 0 || i >= p->n)
        return FALSE;
    drag.il = p;
    drag.i = i;
    drag.hx = hx;
    drag.hy = hy;
    drag.shown = 0;
    return TRUE;
}

BOOL WINAPI ImageList_DragEnter(HWND lock, int x, int y)
{
    POINT pt;
    if (!drag.il)
        return TRUE;                    /* (3.1's Win32s: 1 with nothing to drag) */
    pt.x = x;
    pt.y = y;
    if (lock)
        ClientToScreen(lock, &pt);
    drag.lock = 0;
    drag.x = pt.x;
    drag.y = pt.y;
    drag.shown = 1;
    drag_draw();
    return TRUE;
}

BOOL WINAPI ImageList_DragMove(int x, int y)
{
    if (drag.il && drag.shown) {
        drag_draw();
        drag.x = x;
        drag.y = y;
        drag_draw();
    }
    return TRUE;
}

BOOL WINAPI ImageList_DragLeave(HWND lock)
{
    (void)lock;
    if (drag.il && drag.shown) {
        drag_draw();
        drag.shown = 0;
    }
    return TRUE;
}

BOOL WINAPI ImageList_DragShowNolock(BOOL show)
{
    if (!drag.il)
        return FALSE;
    if (!!show != drag.shown) {
        drag_draw();
        drag.shown = !!show;
    }
    return TRUE;
}

void WINAPI ImageList_EndDrag(void)
{
    if (drag.shown)
        drag_draw();
    drag.il = 0;
    drag.shown = 0;
}

HIMAGELIST WINAPI ImageList_GetDragImage(POINT *pt, POINT *hot)
{
    if (!drag.il)
        return NULL;
    if (pt) {
        pt->x = drag.x;
        pt->y = drag.y;
    }
    if (hot) {
        hot->x = drag.hx;
        hot->y = drag.hy;
    }
    return (HIMAGELIST)drag.il;
}

BOOL WINAPI ImageList_SetDragCursorImage(HIMAGELIST h, int i, int hx, int hy)
{
    (void)h; (void)i; (void)hx; (void)hy;
    return FALSE;                       /* (3.1's Win32s: 0 for its null arguments; UNVERIFIED otherwise) */
}

/* ---- streams: {magic 'IL', count, cx, cy, flags, then the bitmaps' bits} ---- */

typedef HRESULT (STDMETHODCALLTYPE *SREAD)(void *, void *, ULONG, ULONG *);

static BOOL stm_io(void *stm, void *buf, ULONG n, int write)
{
    ULONG done = 0;
    HRESULT r = ((SREAD)((void **)*(void **)stm)[write ? 4 : 3])(stm, buf, n, &done);
    return r == S_OK && done == n;
}

static BOOL write_bits(void *stm, HBITMAP b, int w, int h, int bpp)
{
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
    HDC dc = GetDC(NULL);
    DWORD size = (DWORD)((w * bpp + 31) / 32 * 4) * h;
    BYTE *bits = (BYTE *)cc_alloc(size);
    BOOL ok;
    ZeroMemory(&bi, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = w;
    bi.h.biHeight = h;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = (WORD)bpp;
    ok = bits && GetDIBits(dc, b, 0, h, bits, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
    ReleaseDC(NULL, dc);
    ok = ok && stm_io(stm, &bi, sizeof bi, 1) && stm_io(stm, bits, size, 1);
    cc_free(bits);
    return ok;
}

static HBITMAP read_bits(void *stm, int mono)
{
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
    HDC dc;
    BYTE *bits;
    DWORD size;
    HBITMAP b = 0;
    if (!stm_io(stm, &bi, sizeof bi, 0))
        return 0;
    size = (DWORD)((bi.h.biWidth * bi.h.biBitCount + 31) / 32 * 4) * bi.h.biHeight;
    bits = (BYTE *)cc_alloc(size);
    if (bits && stm_io(stm, bits, size, 0)) {
        dc = GetDC(NULL);
        if (mono) {
            b = CreateBitmap(bi.h.biWidth, bi.h.biHeight, 1, 1, NULL);
            if (b)
                SetDIBits(dc, b, 0, bi.h.biHeight, bits, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
        } else
            b = CreateDIBitmap(dc, &bi.h, CBM_INIT, bits, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
        ReleaseDC(NULL, dc);
    }
    cc_free(bits);
    return b;
}

BOOL WINAPI ImageList_Write(HIMAGELIST h, LPSTREAM stm)
{
    IL *p = (IL *)h;
    DWORD hd[5];
    if (!p || !stm)
        return FALSE;
    hd[0] = 0x4C49;                     /* 'IL' */
    hd[1] = p->n;
    hd[2] = p->cx;
    hd[3] = p->cy;
    hd[4] = p->flags;
    if (!stm_io(stm, hd, sizeof hd, 1))
        return FALSE;
    if (!write_bits(stm, p->img, p->cap * p->cx, p->cy, 8))
        return FALSE;
    return !p->mask || write_bits(stm, p->mask, p->cap * p->cx, p->cy, 1);
}

HIMAGELIST WINAPI ImageList_Read(LPSTREAM stm)
{
    DWORD hd[5];
    IL *p;
    if (!stm || !stm_io(stm, hd, sizeof hd, 0) || hd[0] != 0x4C49)
        return NULL;
    p = (IL *)ImageList_Create((int)hd[2], (int)hd[3], hd[4], 1, 4);
    if (!p)
        return NULL;
    DeleteObject(p->img);
    if (p->mask)
        DeleteObject(p->mask);
    p->img = read_bits(stm, 0);
    p->mask = (hd[4] & ILC_MASK) ? read_bits(stm, 1) : 0;
    p->n = (int)hd[1];
    p->cap = p->n;
    if (!p->img) {
        ImageList_Destroy((HIMAGELIST)p);
        return NULL;
    }
    return (HIMAGELIST)p;
}
