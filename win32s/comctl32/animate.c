/*
 * animate.c - w16's COMCTL32: the animation control (SysAnimate32). An
 * AVI clip, from an "AVI" resource (ACM_OPEN with an instance) or a file
 * (no instance), of one video stream, uncompressed or RLE8, 8 bits a
 * pixel, with its index (idx1: a clip without one is refused, as 3.1's
 * Win32s refuses it): its frames kept as they are and drawn one by one into a frame of
 * the clip's size (RLE8 frames change the frame before them), on a timer
 * at the clip's rate (Win32s has no threads to play them on). Without
 * ACS_CENTER the control takes the clip's size; with it the clip is in
 * the middle. ACS_TRANSPARENT: the first pixel's colour shows the
 * background (the parent's WM_CTLCOLORSTATIC brush, as the rest of the
 * control). ACS_AUTOPLAY plays it all, over and over, once open. ACN_START
 * and ACN_STOP reach the parent as WM_COMMAND.
 */
#include "cci.h"

typedef struct {
    BYTE *file;                         /* the whole clip (a copy) */
    DWORD size;
    const BYTE **frames;                /* each frame's data in it */
    DWORD *flen;
    int nframes, cap;
    BITMAPINFOHEADER *bi;               /* the format and palette (a copy, the palette's room for 256) */
    int w, h;
    DWORD usec;                         /* microseconds a frame */
    BYTE *buf;                          /* the frame as it stands (8 bits, bottom-up, rows 4-aligned) */
    int cur;                            /* the frame in buf (-1: none) */
    int from, to, rep, playing;
    int rle;                            /* the frames RLE8 (else whole frames) */
    int indexed;                        /* an 'idx1' chunk seen */
} AN;

static DWORD rd32(const BYTE *p)
{
    return p[0] | (DWORD)p[1] << 8 | (DWORD)p[2] << 16 | (DWORD)p[3] << 24;
}

static int fcc(const BYTE *p, const char *s)
{
    return p[0] == (BYTE)s[0] && p[1] == (BYTE)s[1] && p[2] == (BYTE)s[2] && p[3] == (BYTE)s[3];
}

static void close_clip(AN *p)
{
    cc_free(p->file);
    cc_free(p->frames);
    cc_free(p->flen);
    cc_free(p->bi);
    cc_free(p->buf);
    p->file = 0;
    p->frames = 0;
    p->flen = 0;
    p->bi = 0;
    p->buf = 0;
    p->nframes = p->cap = 0;
    p->cur = -1;
    p->playing = 0;
}

static void add_frame(AN *p, const BYTE *d, DWORD n)
{
    if (p->nframes == p->cap) {
        int nc = p->cap ? p->cap * 2 : 16;
        const BYTE **f = (const BYTE **)cc_alloc(nc * sizeof *f);
        DWORD *l = (DWORD *)cc_alloc(nc * sizeof *l);
        if (!f || !l) {
            cc_free(f);
            cc_free(l);
            return;
        }
        if (p->frames) {
            CopyMemory(f, p->frames, p->nframes * sizeof *f);
            CopyMemory(l, p->flen, p->nframes * sizeof *l);
        }
        cc_free(p->frames);
        cc_free(p->flen);
        p->frames = f;
        p->flen = l;
        p->cap = nc;
    }
    p->frames[p->nframes] = d;
    p->flen[p->nframes] = n;
    p->nframes++;
}

/* the chunks in [d, end): the headers and the 'movi' list's frames */
static void walk(AN *p, const BYTE *d, const BYTE *end, int in_movi)
{
    while (d + 8 <= end) {
        DWORD n = rd32(d + 4);
        const BYTE *b = d + 8;
        if (b + n > end)
            n = (DWORD)(end - b);
        if (fcc(d, "LIST") || fcc(d, "RIFF")) {
            if (n >= 4)
                walk(p, b + 4, b + n, in_movi || fcc(b, "movi"));
        } else if (fcc(d, "avih") && n >= 40) {
            p->usec = rd32(b);
            p->w = (int)rd32(b + 32);
            p->h = (int)rd32(b + 36);
        } else if (fcc(d, "strf") && n >= sizeof(BITMAPINFOHEADER) && !p->bi) {
            p->bi = (BITMAPINFOHEADER *)cc_alloc(sizeof(BITMAPINFOHEADER) + 256 * sizeof(RGBQUAD));
            if (p->bi)
                CopyMemory(p->bi, b, n < sizeof(BITMAPINFOHEADER) + 256 * sizeof(RGBQUAD) ? n :
                           sizeof(BITMAPINFOHEADER) + 256 * sizeof(RGBQUAD));
        } else if (fcc(d, "idx1")) {
            p->indexed = 1;
        } else if (in_movi && (d[2] == 'd' && (d[3] == 'b' || d[3] == 'c'))) {
            add_frame(p, b, n);
        }
        d = b + ((n + 1) & ~1UL);
    }
}

static BOOL open_clip(AN *p, const BYTE *data, DWORD size)
{
    if (size < 12 || !fcc(data, "RIFF") || !fcc(data + 8, "AVI "))
        return FALSE;
    p->file = (BYTE *)cc_alloc(size);
    if (!p->file)
        return FALSE;
    CopyMemory(p->file, data, size);
    p->size = size;
    p->indexed = 0;
    walk(p, p->file, p->file + size, 0);
    /* (a clip without its index refused: 3.1's Win32s, W32AN) */
    if (!p->indexed || !p->bi || p->bi->biBitCount != 8 ||
        (p->bi->biCompression != BI_RGB && p->bi->biCompression != BI_RLE8) || !p->nframes) {
        close_clip(p);
        return FALSE;
    }
    if (!p->w || !p->h) {
        p->w = (int)p->bi->biWidth;
        p->h = (int)p->bi->biHeight;
    }
    p->buf = (BYTE *)cc_alloc(((p->w + 3) & ~3) * p->h);
    if (!p->buf) {
        close_clip(p);
        return FALSE;
    }
    p->bi->biWidth = p->w;
    p->bi->biHeight = p->h;
    p->rle = p->bi->biCompression == BI_RLE8;
    p->bi->biCompression = BI_RGB;      /* (frames are drawn from buf, decoded) */
    p->bi->biSizeImage = 0;
    if (!p->bi->biClrUsed)
        p->bi->biClrUsed = 256;
    p->cur = -1;
    return TRUE;
}

/* RLE8 onto the frame before it (a delta: what it leaves stays) */
static void rle8(AN *p, const BYTE *s, DWORD n)
{
    int stride = (p->w + 3) & ~3, x = 0, y = 0;
    const BYTE *end = s + n;
    while (s + 1 < end && y < p->h) {
        BYTE c = *s++, v = *s++;
        if (c) {
            while (c-- && x < p->w)
                p->buf[y * stride + x++] = v;
        } else if (v == 0) {
            x = 0;
            y++;
        } else if (v == 1) {
            break;
        } else if (v == 2) {
            if (s + 1 >= end)
                break;
            x += *s++;
            y += *s++;
        } else {
            int k;
            for (k = 0; k < v && s < end; k++, s++)
                if (x < p->w)
                    p->buf[y * stride + x++] = *s;
            if (v & 1)
                s++;
        }
    }
}

static void decode(AN *p, int f)
{
    int i, stride = (p->w + 3) & ~3;
    if (f == p->cur || f < 0 || f >= p->nframes)
        return;
    /* an RLE frame needs those before it (from the start, unless next) */
    for (i = (f == p->cur + 1 && p->cur >= 0) ? f : 0; i <= f; i++) {
        const BYTE *d = p->frames[i];
        DWORD n = p->flen[i];
        if (!n)
            continue;
        if (p->rle)
            rle8(p, d, n);
        else
            CopyMemory(p->buf, d, n < (DWORD)(stride * p->h) ? n : (DWORD)(stride * p->h));
    }
    p->cur = f;
}

static HBRUSH bg_brush(HWND h, HDC dc)
{
    HWND par = GetParent(h);
    HBRUSH b = par ? (HBRUSH)SendMessageA(par, WM_CTLCOLORSTATIC, (WPARAM)dc, (LPARAM)h) : 0;
    return b ? b : GetSysColorBrush(COLOR_BTNFACE);
}

static void draw(HWND h, AN *p, HDC dc)
{
    RECT c;
    int x = 0, y = 0;
    HBRUSH bg = bg_brush(h, dc);
    GetClientRect(h, &c);
    if (!p->buf || p->cur < 0) {
        FillRect(dc, &c, bg);
        return;
    }
    if (GetWindowLongA(h, GWL_STYLE) & ACS_CENTER) {
        x = (c.right - p->w) / 2;
        y = (c.bottom - p->h) / 2;
    }
    {
        /* the background round the clip */
        HRGN all = CreateRectRgnIndirect(&c), clip = CreateRectRgn(x, y, x + p->w, y + p->h);
        CombineRgn(all, all, clip, RGN_DIFF);
        FillRgn(dc, all, bg);
        DeleteObject(all);
        DeleteObject(clip);
    }
    if (GetWindowLongA(h, GWL_STYLE) & ACS_TRANSPARENT) {
        /* the first pixel's colour (the top-left) shows the background */
        int stride = (p->w + 3) & ~3;
        BYTE key = p->buf[(p->h - 1) * stride];
        LOGBRUSH lb;
        RGBQUAD *pal = (RGBQUAD *)(p->bi + 1), save = pal[key];
        COLORREF bc = GetBkColor(dc);
        if (GetObjectA(bg, sizeof lb, &lb) && lb.lbStyle == BS_SOLID)
            bc = lb.lbColor;
        pal[key].rgbRed = GetRValue(bc);
        pal[key].rgbGreen = GetGValue(bc);
        pal[key].rgbBlue = GetBValue(bc);
        SetDIBitsToDevice(dc, x, y, p->w, p->h, 0, 0, 0, p->h, p->buf, (BITMAPINFO *)p->bi, DIB_RGB_COLORS);
        pal[key] = save;
    } else
        SetDIBitsToDevice(dc, x, y, p->w, p->h, 0, 0, 0, p->h, p->buf, (BITMAPINFO *)p->bi, DIB_RGB_COLORS);
}

static void command(HWND h, WORD code)
{
    HWND par = GetParent(h);
    if (par)
        SendMessageA(par, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), code), (LPARAM)h);
}

static void stop(HWND h, AN *p)
{
    if (!p->playing)
        return;
    KillTimer(h, 1);
    p->playing = 0;
    command(h, ACN_STOP);
}

static void show_frame(HWND h, AN *p, int f)
{
    HDC dc;
    decode(p, f);
    dc = GetDC(h);
    draw(h, p, dc);
    ReleaseDC(h, dc);
}

static BOOL play(HWND h, AN *p, int rep, int from, int to)
{
    int ms;
    if (!p->buf) {
        /* no clip: TRUE, and the parent told it started and stopped, after
           (3.1's Win32s, W32AN with a clip it refused) */
        HWND par = GetParent(h);
        if (par) {
            PostMessageA(par, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), ACN_START), (LPARAM)h);
            PostMessageA(par, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), ACN_STOP), (LPARAM)h);
        }
        return TRUE;
    }
    if (to < 0 || to >= p->nframes)
        to = p->nframes - 1;
    if (from < 0 || from > to)
        return FALSE;
    stop(h, p);
    p->from = from;
    p->to = to;
    p->rep = rep;
    show_frame(h, p, from);
    if (from == to && rep != -1 && rep <= 1)
        return TRUE;                    /* (one frame: shown, nothing to play) */
    p->playing = 1;
    command(h, ACN_START);
    ms = (int)(p->usec / 1000);
    SetTimer(h, 1, ms > 0 ? ms : 66, NULL);
    return TRUE;
}

static void tick(HWND h, AN *p)
{
    int f = p->cur + 1;
    if (f > p->to) {
        if (p->rep != -1 && --p->rep <= 0) {
            stop(h, p);
            return;
        }
        f = p->from;
    }
    show_frame(h, p, f);
}

static BOOL open_msg(HWND h, AN *p, HINSTANCE inst, LPCSTR name)
{
    BOOL ok = FALSE;
    stop(h, p);
    close_clip(p);
    if (!name) {
        InvalidateRect(h, NULL, TRUE);
        return TRUE;                    /* (closed) */
    }
    if (inst) {
        HRSRC r = FindResourceA(inst, name, "AVI");
        HGLOBAL g = r ? LoadResource(inst, r) : 0;
        const BYTE *d = g ? (const BYTE *)LockResource(g) : 0;
        if (d)
            ok = open_clip(p, d, SizeofResource(inst, r));
    } else {
        HANDLE f = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD n = GetFileSize(f, NULL), got = 0;
            BYTE *d = n != 0xFFFFFFFFUL ? (BYTE *)cc_alloc(n) : 0;
            if (d && ReadFile(f, d, n, &got, NULL) && got == n)
                ok = open_clip(p, d, n);
            cc_free(d);
            CloseHandle(f);
        }
    }
    if (!ok)
        return FALSE;
    if (!(GetWindowLongA(h, GWL_STYLE) & ACS_CENTER)) {
        RECT r;
        SetRect(&r, 0, 0, p->w, p->h);
        AdjustWindowRectEx(&r, GetWindowLongA(h, GWL_STYLE), FALSE, GetWindowLongA(h, GWL_EXSTYLE));
        SetWindowPos(h, 0, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    decode(p, 0);
    InvalidateRect(h, NULL, TRUE);
    if (GetWindowLongA(h, GWL_STYLE) & ACS_AUTOPLAY)
        play(h, p, -1, 0, -1);
    return TRUE;
}

LRESULT CALLBACK animate_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    AN *p = CC_DATA(h, AN);
    switch (m) {
    case WM_NCCREATE:
        p = (AN *)cc_alloc(sizeof *p);
        if (!p)
            return FALSE;
        p->cur = -1;
        CC_SETDATA(h, p);
        break;
    case WM_NCDESTROY:
        if (p) {
            KillTimer(h, 1);
            close_clip(p);
            cc_free(p);
        }
        CC_SETDATA(h, 0);
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        draw(h, p, dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_TIMER:
        if (w == 1)
            tick(h, p);
        return 0;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case ACM_OPENA:
        return open_msg(h, p, (HINSTANCE)w, (LPCSTR)l);
    case ACM_PLAY:
        return play(h, p, (int)(short)w == -1 ? -1 : (int)w, (short)LOWORD(l), (short)HIWORD(l));
    case ACM_STOP: {
        BOOL was = p->playing;          /* (FALSE with nothing playing: 3.1's Win32s, W32AN) */
        stop(h, p);
        return was;
    }
    }
    return DefWindowProcA(h, m, w, l);
}
