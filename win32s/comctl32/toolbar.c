/*
 * toolbar.c - w16's COMCTL32: the toolbar (ToolbarWindow32),
 * CreateToolbarEx and CreateMappedBitmap. As 3.1's Win32s draws it
 * (W32CC): at the top of its parent (CCS_TOP), a divider line along its
 * top (shadow, then highlight) unless CCS_NODIVIDER, buttons 23 by 22 by
 * default (the bitmaps' 16 by 15 and 7 each way) from 4 pixels down, side
 * by side, each a highlight line top and left, shadow then black bottom
 * and right (pressed or checked: sunken, the image a pixel down and
 * right; checked buttons a dithered face), the image in its middle;
 * separators 8 wide. The images come from TB_ADDBITMAP's bitmaps, mapped
 * as CreateMappedBitmap maps them (black, gray, silver, white to the
 * button text, shadow, face and highlight colours); HINST_COMMCTRL's are
 * w16's own drawings (tools/mkccbmp.py). A click sends the parent
 * WM_COMMAND with the button's command.
 */
#include "cci.h"

#define BM_STDSM 120
#define BM_STDLG 121
#define BM_VIEWSM 124
#define BM_VIEWLG 125

typedef struct {
    TBBUTTON b;
} BTN;

typedef struct {
    HBITMAP bm;                         /* (mapped) */
    int first, count;
} BMS;

typedef struct {
    int n;
    BTN *btn;
    int nbm;
    BMS *bms;
    int nimg;
    int cxb, cyb, cxbm, cybm;
    char **strs;
    int nstr;
    int structsize;
    int pressed, pressin;
    HWND tips, owner;
    HFONT font;
} TB;

/* ---- CreateMappedBitmap ---- */

static COLORREF swap_rb(COLORREF c)
{
    return RGB(GetBValue(c), GetGValue(c), GetRValue(c));
}

HBITMAP WINAPI CreateMappedBitmap(HINSTANCE inst, int id, UINT flags, LPCOLORMAP map, int nmap)
{
    HRSRC rs = FindResourceA(inst, MAKEINTRESOURCEA(id), (LPCSTR)RT_BITMAP);
    HGLOBAL g;
    BITMAPINFOHEADER *bi, *copy;
    RGBQUAD *pal;
    DWORD size, ncol, i, k;
    HDC dc;
    HBITMAP bm;
    COLORMAP std[4];
    (void)flags;
    if (!rs || !(g = LoadResource(inst, rs)) || !(bi = (BITMAPINFOHEADER *)LockResource(g))) {
        SetLastError(ERROR_INVALID_PARAMETER);  /* (3.1's Win32s: 0, 57h for none) */
        return NULL;
    }
    size = SizeofResource(inst, rs);
    copy = (BITMAPINFOHEADER *)cc_alloc(size);
    if (!copy)
        return NULL;
    CopyMemory(copy, bi, size);
    ncol = copy->biClrUsed ? copy->biClrUsed : (copy->biBitCount <= 8 ? 1u << copy->biBitCount : 0);
    pal = (RGBQUAD *)((BYTE *)copy + copy->biSize);
    if (!map) {
        std[0].from = RGB(0, 0, 0);
        std[0].to = GetSysColor(COLOR_BTNTEXT);
        std[1].from = RGB(128, 128, 128);
        std[1].to = GetSysColor(COLOR_BTNSHADOW);
        std[2].from = RGB(192, 192, 192);
        std[2].to = GetSysColor(COLOR_BTNFACE);
        std[3].from = RGB(255, 255, 255);
        std[3].to = GetSysColor(COLOR_BTNHIGHLIGHT);
        map = std;
        nmap = 4;
    }
    for (i = 0; i < ncol; i++) {
        COLORREF c = RGB(pal[i].rgbRed, pal[i].rgbGreen, pal[i].rgbBlue);
        for (k = 0; k < (DWORD)nmap; k++)
            if (c == map[k].from) {
                pal[i].rgbRed = GetRValue(map[k].to);
                pal[i].rgbGreen = GetGValue(map[k].to);
                pal[i].rgbBlue = GetBValue(map[k].to);
                break;
            }
    }
    (void)swap_rb;
    dc = GetDC(NULL);
    bm = CreateDIBitmap(dc, copy, CBM_INIT, (BYTE *)pal + ncol * sizeof(RGBQUAD), (BITMAPINFO *)copy,
                        DIB_RGB_COLORS);
    ReleaseDC(NULL, dc);
    cc_free(copy);
    return bm;
}

/* ---- the layout ---- */

static int divider(HWND h)
{
    return (GetWindowLongA(h, GWL_STYLE) & CCS_NODIVIDER) ? 0 : 2;
}

static int btn_w(TB *p, BTN *b)
{
    return (b->b.fsStyle & TBSTYLE_SEP) ? (b->b.iBitmap > 0 ? b->b.iBitmap : 8) : p->cxb;
}

static void btn_rect(HWND h, TB *p, int i, RECT *r)
{
    int k, x = 0;
    for (k = 0; k < i; k++)
        if (!(p->btn[k].b.fsState & TBSTATE_HIDDEN))
            x += btn_w(p, &p->btn[k]);
    r->left = x;
    r->right = x + btn_w(p, &p->btn[i]);
    r->top = divider(h) + 2;
    r->bottom = r->top + p->cyb;
}

static int tb_height(HWND h, TB *p)
{
    return divider(h) + 2 + p->cyb + 2;
}

static void tb_place(HWND h, TB *p)
{
    RECT r;
    HWND par = GetParent(h);
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    if (!par || (st & CCS_NORESIZE))
        return;
    GetClientRect(par, &r);
    if ((st & CCS_BOTTOM) == CCS_BOTTOM)
        SetWindowPos(h, 0, 0, r.bottom - tb_height(h, p), r.right, tb_height(h, p),
                     SWP_NOZORDER | SWP_NOACTIVATE);
    else
        SetWindowPos(h, 0, 0, 0, r.right, tb_height(h, p), SWP_NOZORDER | SWP_NOACTIVATE);
}

/* ---- drawing ---- */

static void draw_image(TB *p, HDC dc, int img, int x, int y, int disabled)
{
    int k;
    for (k = 0; k < p->nbm; k++) {
        BMS *s = &p->bms[k];
        if (img >= s->first && img < s->first + s->count) {
            HDC sd = CreateCompatibleDC(dc);
            HBITMAP o = (HBITMAP)SelectObject(sd, s->bm);
            int sx = (img - s->first) * p->cxbm;
            if (!disabled)
                BitBlt(dc, x, y, p->cxbm, p->cybm, sd, sx, 0, SRCCOPY);
            else {
                /* embossed: the image's dark pixels as highlight a pixel
                   down and right, then as shadow (Windows 95's disabled
                   look, here from the colour image's black) */
                HDC md = CreateCompatibleDC(dc);
                HBITMAP mono = CreateBitmap(p->cxbm, p->cybm, 1, 1, NULL);
                HBITMAP om = (HBITMAP)SelectObject(md, mono);
                HBRUSH hb = CreateSolidBrush(GetSysColor(COLOR_BTNHIGHLIGHT)),
                       sb = CreateSolidBrush(GetSysColor(COLOR_BTNSHADOW)), ob;
                SetBkColor(sd, GetSysColor(COLOR_BTNFACE));
                BitBlt(md, 0, 0, p->cxbm, p->cybm, sd, sx, 0, SRCCOPY);
                SetTextColor(dc, RGB(0, 0, 0));
                SetBkColor(dc, RGB(255, 255, 255));
                ob = (HBRUSH)SelectObject(dc, hb);
                BitBlt(dc, x + 1, y + 1, p->cxbm, p->cybm, md, 0, 0, 0x00B8074A);  /* PSDPxax */
                SelectObject(dc, sb);
                BitBlt(dc, x, y, p->cxbm, p->cybm, md, 0, 0, 0x00B8074A);
                SelectObject(dc, ob);
                DeleteObject(hb);
                DeleteObject(sb);
                SelectObject(md, om);
                DeleteObject(mono);
                DeleteDC(md);
            }
            SelectObject(sd, o);
            DeleteDC(sd);
            return;
        }
    }
}

static void dither(HDC dc, const RECT *r)
{
    static const WORD pat[8] = { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA };
    HBITMAP b = CreateBitmap(8, 8, 1, 1, pat);
    HBRUSH br = CreatePatternBrush(b);
    COLORREF ot = SetTextColor(dc, GetSysColor(COLOR_BTNFACE)),
             ob = SetBkColor(dc, GetSysColor(COLOR_BTNHIGHLIGHT));
    FillRect(dc, r, br);
    SetTextColor(dc, ot);
    SetBkColor(dc, ob);
    DeleteObject(br);
    DeleteObject(b);
}

static void tb_paint(HWND h, TB *p)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT c, r, in;
    int i;
    GetClientRect(h, &c);
    cc_fill(dc, &c, COLOR_BTNFACE);
    if (divider(h)) {
        r = c;
        r.bottom = 1;
        cc_fill(dc, &r, COLOR_BTNSHADOW);
        r.top = 1;
        r.bottom = 2;
        cc_fill(dc, &r, COLOR_BTNHIGHLIGHT);
    }
    for (i = 0; i < p->n; i++) {
        BTN *b = &p->btn[i];
        int down, dis, chk;
        if (b->b.fsState & TBSTATE_HIDDEN)
            continue;
        btn_rect(h, p, i, &r);
        if (b->b.fsStyle & TBSTYLE_SEP)
            continue;
        chk = (b->b.fsState & TBSTATE_CHECKED) != 0;
        down = chk || (b->b.fsState & TBSTATE_PRESSED) || (p->pressed == i + 1 && p->pressin);
        dis = !(b->b.fsState & TBSTATE_ENABLED);
        in = r;
        InflateRect(&in, -1, -1);
        if (chk && !(p->pressed == i + 1 && p->pressin))
            dither(dc, &in);
        if (down) {
            cc_frame(dc, &r, COLOR_WINDOWFRAME, COLOR_BTNHIGHLIGHT);
            in = r;
            InflateRect(&in, -1, -1);
            cc_frame(dc, &in, COLOR_BTNSHADOW, COLOR_BTNFACE);
        } else
            cc_edge_item(dc, &r);
        draw_image(p, dc, b->b.iBitmap, r.left + (p->cxb - p->cxbm) / 2 + (down ? 1 : 0),
                   r.top + (p->cyb - p->cybm) / 2 + (down ? 1 : 0), dis);
        if (b->b.iString >= 0 && b->b.iString < p->nstr && p->strs[b->b.iString]) {
            RECT t = r;
            t.top = r.top + (p->cyb - p->cybm) / 2 + p->cybm;
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, GetSysColor(dis ? COLOR_GRAYTEXT : COLOR_BTNTEXT));
            DrawTextA(dc, p->strs[b->b.iString], -1, &t, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
    }
    EndPaint(h, &ps);
}

/* ---- buttons and bitmaps ---- */

static int find_cmd(TB *p, int id)
{
    int i;
    for (i = 0; i < p->n; i++)
        if (p->btn[i].b.idCommand == id)
            return i;
    return -1;
}

static BOOL insert(HWND h, TB *p, int at, int n, const BYTE *src)
{
    BTN *nb;
    int i, size = p->structsize ? p->structsize : sizeof(TBBUTTON);
    if (n <= 0 || !src)
        return FALSE;
    if (at < 0 || at > p->n)
        at = p->n;
    nb = (BTN *)cc_alloc((p->n + n) * sizeof *nb);
    if (!nb)
        return FALSE;
    for (i = 0; i < at; i++)
        nb[i] = p->btn[i];
    for (i = 0; i < n; i++)
        CopyMemory(&nb[at + i].b, src + i * size, size < (int)sizeof(TBBUTTON) ? size : sizeof(TBBUTTON));
    for (i = at; i < p->n; i++)
        nb[i + n] = p->btn[i];
    cc_free(p->btn);
    p->btn = nb;
    p->n += n;
    InvalidateRect(h, NULL, TRUE);
    return TRUE;
}

static int add_bitmap(TB *p, int count, const TBADDBITMAP *ab)
{
    BMS *nb;
    HBITMAP bm;
    if (!ab || count <= 0)
        return -1;
    if (ab->hInst == HINST_COMMCTRL) {
        int id = ab->nID == IDB_STD_SMALL_COLOR ? BM_STDSM : ab->nID == IDB_STD_LARGE_COLOR ? BM_STDLG :
                 ab->nID == IDB_VIEW_SMALL_COLOR ? BM_VIEWSM : BM_VIEWLG;
        bm = CreateMappedBitmap(cc_inst, id, 0, NULL, 0);
    } else if (ab->hInst)
        bm = CreateMappedBitmap(ab->hInst, (int)ab->nID, 0, NULL, 0);
    else
        bm = (HBITMAP)ab->nID;          /* (hInst 0: nID a bitmap handle, as it is) */
    if (!bm)
        return -1;
    nb = (BMS *)cc_alloc((p->nbm + 1) * sizeof *nb);
    if (!nb)
        return -1;
    if (p->bms)
        CopyMemory(nb, p->bms, p->nbm * sizeof *nb);
    cc_free(p->bms);
    p->bms = nb;
    nb[p->nbm].bm = bm;
    nb[p->nbm].first = p->nimg;
    nb[p->nbm].count = count;
    p->nbm++;
    p->nimg += count;
    return p->nimg - count;
}

static int add_strings(TB *p, HINSTANCE inst, LPARAM l)
{
    char buf[256];
    const char *s;
    int first = p->nstr;
    if (inst) {
        if (!LoadStringA(inst, (UINT)l, buf, sizeof buf))
            return -1;
        s = buf;
    } else
        s = (const char *)l;
    while (s && *s) {
        char **n = (char **)cc_alloc((p->nstr + 1) * sizeof *n);
        if (!n)
            return -1;
        if (p->strs)
            CopyMemory(n, p->strs, p->nstr * sizeof *n);
        cc_free(p->strs);
        p->strs = n;
        p->strs[p->nstr++] = cc_strdup(s);
        if (inst)
            break;
        while (*s)
            s++;
        s++;
    }
    return first;
}

static int hit(HWND h, TB *p, POINT pt)
{
    RECT r;
    int i;
    for (i = 0; i < p->n; i++) {
        if (p->btn[i].b.fsState & TBSTATE_HIDDEN)
            continue;
        btn_rect(h, p, i, &r);
        if (PtInRect(&r, pt))
            return i;
    }
    return -1;
}

static LRESULT set_state(HWND h, TB *p, int id, BYTE bit, BOOL on)
{
    int i = find_cmd(p, id);
    if (i < 0)
        return FALSE;
    if (on)
        p->btn[i].b.fsState |= bit;
    else
        p->btn[i].b.fsState &= ~bit;
    InvalidateRect(h, NULL, FALSE);
    return TRUE;
}

LRESULT CALLBACK toolbar_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    TB *p = CC_DATA(h, TB);
    int i;
    switch (m) {
    case WM_NCCREATE:
        p = (TB *)cc_alloc(sizeof *p);
        if (!p)
            return FALSE;
        p->cxbm = 16;
        p->cybm = 15;
        p->cxb = 23;
        p->cyb = 22;
        CC_SETDATA(h, p);
        break;
    case WM_CREATE:
        tb_place(h, p);
        return 0;
    case WM_NCDESTROY:
        if (p) {
            for (i = 0; i < p->nbm; i++)
                DeleteObject(p->bms[i].bm);
            for (i = 0; i < p->nstr; i++)
                cc_free(p->strs[i]);
            cc_free(p->strs);
            cc_free(p->bms);
            cc_free(p->btn);
            cc_free(p);
        }
        CC_SETDATA(h, 0);
        break;
    case WM_PAINT:
        tb_paint(h, p);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        POINT pt;
        pt.x = (short)LOWORD(l);
        pt.y = (short)HIWORD(l);
        i = hit(h, p, pt);
        if (i >= 0 && !(p->btn[i].b.fsStyle & TBSTYLE_SEP) && (p->btn[i].b.fsState & TBSTATE_ENABLED)) {
            p->pressed = i + 1;
            p->pressin = 1;
            SetCapture(h);
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (p->pressed) {
            POINT pt;
            RECT r;
            int in;
            pt.x = (short)LOWORD(l);
            pt.y = (short)HIWORD(l);
            btn_rect(h, p, p->pressed - 1, &r);
            in = PtInRect(&r, pt);
            if (in != p->pressin) {
                p->pressin = in;
                InvalidateRect(h, NULL, FALSE);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (p->pressed) {
            BTN *b = &p->btn[p->pressed - 1];
            int was = p->pressin;
            p->pressed = 0;
            p->pressin = 0;
            ReleaseCapture();
            if (was) {
                if (b->b.fsStyle & TBSTYLE_CHECK) {
                    if ((b->b.fsStyle & TBSTYLE_GROUP) == TBSTYLE_GROUP) {
                        /* a group: this one checked, its neighbours not */
                        int k = (int)(b - p->btn), a = k, e = k;
                        while (a > 0 && (p->btn[a - 1].b.fsStyle & TBSTYLE_GROUP) == TBSTYLE_GROUP)
                            a--;
                        while (e < p->n - 1 && (p->btn[e + 1].b.fsStyle & TBSTYLE_GROUP) == TBSTYLE_GROUP)
                            e++;
                        for (; a <= e; a++)
                            p->btn[a].b.fsState &= ~TBSTATE_CHECKED;
                        b->b.fsState |= TBSTATE_CHECKED;
                    } else
                        b->b.fsState ^= TBSTATE_CHECKED;
                }
                InvalidateRect(h, NULL, FALSE);
                SendMessageA(p->owner ? p->owner : GetParent(h), WM_COMMAND,
                             MAKEWPARAM(b->b.idCommand, BN_CLICKED), (LPARAM)h);
            } else
                InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case TB_BUTTONSTRUCTSIZE:
        p->structsize = (int)w;
        return 0;
    case TB_ADDBITMAP:
        return add_bitmap(p, (int)w, (const TBADDBITMAP *)l);
    case TB_ADDBUTTONSA:
        return insert(h, p, -1, (int)w, (const BYTE *)l);
    case TB_INSERTBUTTONA:
        return insert(h, p, (int)w, 1, (const BYTE *)l);
    case TB_DELETEBUTTON:
        if ((int)w < 0 || (int)w >= p->n)
            return FALSE;
        for (i = (int)w; i < p->n - 1; i++)
            p->btn[i] = p->btn[i + 1];
        p->n--;
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case TB_BUTTONCOUNT:
        return p->n;
    case TB_GETBUTTON:
        if ((int)w < 0 || (int)w >= p->n || !l)
            return FALSE;
        CopyMemory((void *)l, &p->btn[w].b, sizeof(TBBUTTON));
        return TRUE;
    case TB_COMMANDTOINDEX:
        return find_cmd(p, (int)w);
    case TB_ENABLEBUTTON:
        return set_state(h, p, (int)w, TBSTATE_ENABLED, LOWORD(l));
    case TB_CHECKBUTTON:
        return set_state(h, p, (int)w, TBSTATE_CHECKED, LOWORD(l));
    case TB_PRESSBUTTON:
        return set_state(h, p, (int)w, TBSTATE_PRESSED, LOWORD(l));
    case TB_HIDEBUTTON:
        return set_state(h, p, (int)w, TBSTATE_HIDDEN, LOWORD(l));
    case TB_INDETERMINATE:
        return set_state(h, p, (int)w, TBSTATE_INDETERMINATE, LOWORD(l));
    case TB_ISBUTTONENABLED:
    case TB_ISBUTTONCHECKED:
    case TB_ISBUTTONPRESSED:
    case TB_ISBUTTONHIDDEN:
    case TB_ISBUTTONINDETERMINATE: {
        BYTE bit = m == TB_ISBUTTONENABLED ? TBSTATE_ENABLED : m == TB_ISBUTTONCHECKED ? TBSTATE_CHECKED :
                   m == TB_ISBUTTONPRESSED ? TBSTATE_PRESSED : m == TB_ISBUTTONHIDDEN ? TBSTATE_HIDDEN :
                   TBSTATE_INDETERMINATE;
        i = find_cmd(p, (int)w);
        return i >= 0 && (p->btn[i].b.fsState & bit) ? TRUE : FALSE;
    }
    case TB_SETSTATE:
        i = find_cmd(p, (int)w);
        if (i < 0)
            return FALSE;
        p->btn[i].b.fsState = (BYTE)LOWORD(l);
        InvalidateRect(h, NULL, FALSE);
        return TRUE;
    case TB_GETSTATE:
        i = find_cmd(p, (int)w);
        return i < 0 ? -1 : p->btn[i].b.fsState;
    case TB_ADDSTRINGA:
        return add_strings(p, (HINSTANCE)w, l);
    case TB_AUTOSIZE:
        tb_place(h, p);
        return 0;
    case TB_GETITEMRECT:
        if ((int)w < 0 || (int)w >= p->n || !l)
            return FALSE;
        btn_rect(h, p, (int)w, (RECT *)l);
        return TRUE;
    case TB_SETBUTTONSIZE:
        p->cxb = LOWORD(l);
        p->cyb = HIWORD(l);
        return TRUE;
    case TB_SETBITMAPSIZE:
        p->cxbm = LOWORD(l);
        p->cybm = HIWORD(l);
        return TRUE;
    case TB_SETPARENT: {
        HWND o = p->owner ? p->owner : GetParent(h);
        p->owner = (HWND)w;
        return (LRESULT)o;
    }
    case TB_GETTOOLTIPS:
        return (LRESULT)p->tips;
    case TB_SETTOOLTIPS:
        p->tips = (HWND)w;
        return 0;
    case TB_GETROWS:
        return 1;
    case TB_GETBITMAPFLAGS:
        return TBBF_LARGE & 0;
    case TB_SETCMDID:
        if ((int)w < 0 || (int)w >= p->n)
            return FALSE;
        p->btn[w].b.idCommand = (int)l;
        return TRUE;
    case TB_GETBITMAP:
        i = find_cmd(p, (int)w);
        return i < 0 ? -1 : p->btn[i].b.iBitmap;
    case TB_CHANGEBITMAP:
        i = find_cmd(p, (int)w);
        if (i < 0)
            return FALSE;
        p->btn[i].b.iBitmap = LOWORD(l);
        InvalidateRect(h, NULL, FALSE);
        return TRUE;
    case TB_GETBUTTONTEXTA:
        i = find_cmd(p, (int)w);
        if (i < 0 || p->btn[i].b.iString < 0 || p->btn[i].b.iString >= p->nstr)
            return -1;
        if (l)
            lstrcpyA((char *)l, p->strs[p->btn[i].b.iString]);
        return lstrlenA(p->strs[p->btn[i].b.iString]);
    case TB_CUSTOMIZE:
    case TB_SAVERESTOREA:
        return 0;                       /* (not yet) */
    }
    return DefWindowProcA(h, m, w, l);
}

HWND WINAPI CreateToolbarEx(HWND parent, DWORD style, UINT id, int nbitmaps, HINSTANCE bminst,
                            UINT_PTR bmid, LPCTBBUTTON buttons, int nbuttons, int dxb, int dyb,
                            int dxbm, int dybm, UINT structsize)
{
    HWND h = CreateWindowA(TOOLBARCLASSNAMEA, NULL, style, 0, 0, 0, 0, parent, (HMENU)id, cc_inst, NULL);
    TBADDBITMAP ab;
    if (!h)
        return NULL;
    SendMessageA(h, TB_BUTTONSTRUCTSIZE, structsize, 0);
    if (dxbm && dybm)
        SendMessageA(h, TB_SETBITMAPSIZE, 0, MAKELONG(dxbm, dybm));
    if (dxb && dyb)
        SendMessageA(h, TB_SETBUTTONSIZE, 0, MAKELONG(dxb, dyb));
    ab.hInst = bminst;
    ab.nID = bmid;
    SendMessageA(h, TB_ADDBITMAP, nbitmaps, (LPARAM)&ab);
    if (buttons && nbuttons)
        SendMessageA(h, TB_ADDBUTTONSA, nbuttons, (LPARAM)buttons);
    SendMessageA(h, TB_AUTOSIZE, 0, 0);
    return h;
}
