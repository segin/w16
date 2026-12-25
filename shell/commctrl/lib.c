/**
 * @file lib.c
 * @brief COMMCTRL.DLL: start and end, memory and drawing helpers, and the
 * functions that are neither toolbar nor status bar: MenuHelp,
 * ShowHideMenuCtl, GetEffectiveClientRect, CreateMappedBitmap,
 * WritePrivateProfileStruct and GetPrivateProfileStruct (cc.h).
 */
#include "cc.h"

HINSTANCE cc_inst;
static HFONT font;                      /* the status bar's, made when needed */

LRESULT CCAPI StatusWndProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CCAPI ToolbarWndProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CCAPI HeaderWndProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CCAPI UpDownWndProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CCAPI TrackBarWndProc(HWND, UINT, WPARAM, LPARAM);

/** @brief A block of global memory, zeroed.
 *  @param n its size  @param p gets its address  @return its handle, or 0 */
HGLOBAL cc_alloc(DWORD n, LPVOID FAR *p)
{
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, n);
    if (h)
        *p = GlobalLock(h);
    return h;
}

/** @brief Frees a block by its (locked) address. */
void cc_free(LPVOID p)
{
    HGLOBAL h;
    if (!p)
        return;
    h = LOWORD(GlobalHandle(SELECTOROF(p)));
    GlobalUnlock(h);
    GlobalFree(h);
}

void cc_copy(LPVOID d, const void FAR *s, WORD n)
{
    LPBYTE a = d;
    const BYTE FAR *b = s;
    while (n--)
        *a++ = *b++;
}

/** @brief Fills a rectangle with a system colour. */
void cc_fill(HDC dc, int x0, int y0, int x1, int y1, int color)
{
    RECT r;
    HBRUSH b;
    if (x1 <= x0 || y1 <= y0)
        return;
    SetRect(&r, x0, y0, x1, y1);
    b = CreateSolidBrush(GetSysColor(color));
    FillRect(dc, &r, b);
    DeleteObject(b);
}

/** @brief A one-pixel edge: left and top in one colour, right and bottom
 *  in the other; the first has both corners between them (obs CC1 C3). */
void cc_edge(HDC dc, const RECT FAR *r, BOOL sunken)
{
    int tl = sunken ? COLOR_BTNSHADOW : COLOR_BTNHIGHLIGHT;
    int br = sunken ? COLOR_BTNHIGHLIGHT : COLOR_BTNSHADOW;
    cc_fill(dc, r->left, r->top, r->right, r->top + 1, tl);
    cc_fill(dc, r->left, r->top, r->left + 1, r->bottom, tl);
    cc_fill(dc, r->left + 1, r->bottom - 1, r->right, r->bottom, br);
    cc_fill(dc, r->right - 1, r->top + 1, r->right, r->bottom, br);
}

/** @brief The status bar's font: MS Sans Serif 10 (observed: height -13,
 *  weight 400 on VGA). */
HFONT cc_font(void)
{
    if (!font) {
        LOGFONT lf;
        LPBYTE b = (LPBYTE)&lf;
        HDC dc = GetDC(NULL);
        int i;
        for (i = 0; i < (int)sizeof lf; i++)
            b[i] = 0;
        lf.lfHeight = -MulDiv(10, GetDeviceCaps(dc, LOGPIXELSY), 72);
        ReleaseDC(NULL, dc);
        lf.lfWeight = FW_NORMAL;
        lf.lfPitchAndFamily = VARIABLE_PITCH | FF_SWISS;
        lstrcpy(lf.lfFaceName, "MS Sans Serif");
        font = CreateFontIndirect(&lf);
    }
    return font;
}

static void add_class(LPCSTR name, WNDPROC proc)
{
    WNDCLASS wc;
    if (GetClassInfo(cc_inst, name, &wc))
        return;
    wc.style = CS_GLOBALCLASS | CS_DBLCLKS;
    wc.lpfnWndProc = proc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = sizeof(LONG);
    wc.hInstance = cc_inst;
    wc.hIcon = NULL;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = name;
    RegisterClass(&wc);
}

void CCAPI InitCommonControls(void)
{
}

int __cdecl __far cc_libmain(HINSTANCE inst)
{
    cc_inst = inst;
    add_class("ToolbarWindow", ToolbarWndProc);
    add_class("msctls_statusbar", StatusWndProc);
    add_class("msctls_headerbar", HeaderWndProc);
    add_class("msctls_updown", UpDownWndProc);
    add_class("msctls_trackbar", TrackBarWndProc);
    return 1;
}

int CCAPI WEP(int how)
{
    (void)how;
    if (font)
        DeleteObject(font);
    font = NULL;
    header_end();
    return 1;
}

/* ---- MenuHelp and the controls a menu item shows ---- */

/** @brief A menu item's description in a status bar, for WM_MENUSELECT.
 *  @param ids ids[0]: added to a command's ID; ids[1]: to a popup's place
 *  on the main menu; then pairs { string, popup menu } for popups whose
 *  place may change, up to a pair of zeros. The strings are the program's. */
void CCAPI MenuHelp(WORD msg, WPARAM wp, LPARAM lp, HMENU main, HINSTANCE inst, HWND status, WORD FAR *ids)
{
    char s[256];
    WORD id = 0, flags = LOWORD(lp);
    if (!status || msg != WM_MENUSELECT)
        return;
    if (flags == 0xFFFF && !HIWORD(lp)) {       /* the menu went */
        SendMessage(status, SB_SIMPLE, FALSE, 0);
        return;
    }
    s[0] = 0;
    if (flags & MF_SEPARATOR) {
        id = 0;
    } else if (flags & MF_POPUP) {
        WORD FAR *k;
        int i, n;
        for (k = ids + 2; k[0]; k += 2)
            if ((HMENU)k[1] == (HMENU)wp) {
                id = k[0];
                break;
            }
        if (!id && ids[1]) {
            n = GetMenuItemCount(main);
            for (i = 0; i < n; i++)
                if (GetSubMenu(main, i) == (HMENU)wp) {
                    id = ids[1] + i;
                    break;
                }
        }
    } else if (wp >= 0xF000) {
        /* the system menu's: the library's own (obs WW6) */
        LoadString(cc_inst, IDS_SYSMENU + ((wp - 0xF000) >> 4), s, sizeof s);
    } else if (wp) {
        id = ids[0] + wp;
    }
    if (id)
        LoadString(inst, id, s, sizeof s);
    SendMessage(status, SB_SETTEXT, 255 | SBT_NOBORDERS, (LPARAM)(LPSTR)s);
    SendMessage(status, SB_SIMPLE, TRUE, 0);
    UpdateWindow(status);
}

/** @brief Shows or hides the control of a menu item and (un)checks it.
 *  @param info { menu, 0 } then pairs { item ID, control ID }, to a zero */
BOOL CCAPI ShowHideMenuCtl(HWND h, WORD id, int FAR *info)
{
    HMENU menu = (HMENU)info[0];
    int FAR *k;
    HWND c;
    for (k = info + 2; k[0]; k += 2)
        if ((WORD)k[0] == id)
            break;
    if (!k[0])
        return FALSE;
    c = GetDlgItem(h, k[1]);
    if (GetMenuState(menu, id, MF_BYCOMMAND) & MF_CHECKED) {
        CheckMenuItem(menu, id, MF_BYCOMMAND | MF_UNCHECKED);
        if (c)
            ShowWindow(c, SW_HIDE);
    } else {
        CheckMenuItem(menu, id, MF_BYCOMMAND | MF_CHECKED);
        if (c)
            ShowWindow(c, SW_SHOW);
    }
    return TRUE;
}

/** @brief The client rectangle less the controls that are shown.
 *  @param info pairs as ShowHideMenuCtl's (a control: visible by its own
 *  style, whether the frame is on the screen yet or not) */
void CCAPI GetEffectiveClientRect(HWND h, LPRECT rc, int FAR *info)
{
    int FAR *k;
    RECT r, x;
    GetClientRect(h, rc);
    for (k = info + 2; k[0]; k += 2) {
        HWND c = GetDlgItem(h, k[1]);
        if (!c || !(GetWindowLong(c, GWL_STYLE) & WS_VISIBLE))
            continue;
        GetWindowRect(c, &r);
        ScreenToClient(h, (LPPOINT)&r.left);
        ScreenToClient(h, (LPPOINT)&r.right);
        if (SubtractRect(&x, rc, &r))
            *rc = x;
    }
}

/* ---- bitmaps in the system colours ---- */

/** @brief A bitmap resource with some of its colours replaced.
 *  @param map what for what (NULL: black, gray, silver, white and w16's
 *  and Microsoft's blue and magenta for the buttons' colours)
 *  @return the bitmap, the display's format, or 0 */
HBITMAP CCAPI CreateMappedBitmap(HINSTANCE inst, int id, WORD flags, LPCOLORMAP map, int n)
{
    COLORMAP std[4];
    HRSRC rs = FindResource(inst, MAKEINTRESOURCE(id), RT_BITMAP);
    HGLOBAL g, cg;
    LPBITMAPINFOHEADER bi, copy;
    RGBQUAD FAR *pal;
    HBITMAP bm = NULL;
    DWORD size;
    WORD ncol, i;
    int k;
    HDC dc;
    (void)flags;
    if (!rs || (size = SizeofResource(inst, rs)) > 0xFFF0UL || !(g = LoadResource(inst, rs)))
        return NULL;
    bi = (LPBITMAPINFOHEADER)LockResource(g);
    if (bi && (cg = cc_alloc(size, (LPVOID FAR *)&copy)) != NULL) {
        cc_copy(copy, bi, (WORD)size);
        ncol = copy->biClrUsed ? (WORD)copy->biClrUsed : copy->biBitCount <= 8 ? 1 << copy->biBitCount : 0;
        pal = (RGBQUAD FAR *)((LPBYTE)copy + (WORD)copy->biSize);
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
            n = 4;
        }
        for (i = 0; i < ncol; i++)
            for (k = 0; k < n; k++)
                if (RGB(pal[i].rgbRed, pal[i].rgbGreen, pal[i].rgbBlue) == map[k].from) {
                    pal[i].rgbRed = GetRValue(map[k].to);
                    pal[i].rgbGreen = GetGValue(map[k].to);
                    pal[i].rgbBlue = GetBValue(map[k].to);
                    break;
                }
        dc = GetDC(NULL);
        bm = CreateDIBitmap(dc, copy, CBM_INIT, (LPSTR)(pal + ncol), (LPBITMAPINFO)copy, DIB_RGB_COLORS);
        ReleaseDC(NULL, dc);
        cc_free(copy);
    }
    if (bi)
        UnlockResource(g);
    FreeResource(g);
    return bm;
}

/* ---- structures in INI files: two hexadecimal digits a byte ---- */

BOOL CCAPI WritePrivateProfileStruct(LPCSTR sec, LPCSTR key, LPVOID p, UINT n, LPCSTR file)
{
    static const char hex[] = "0123456789ABCDEF";
    LPSTR t;
    UINT i;
    BOOL ok;
    if (!p)
        return WritePrivateProfileString(sec, key, NULL, file);
    if (n > 0x3FFF || !cc_alloc(2UL * n + 1, (LPVOID FAR *)&t))
        return FALSE;
    for (i = 0; i < n; i++) {
        t[2 * i] = hex[((LPBYTE)p)[i] >> 4];
        t[2 * i + 1] = hex[((LPBYTE)p)[i] & 15];
    }
    ok = WritePrivateProfileString(sec, key, t, file);
    cc_free(t);
    return ok;
}

static int digit(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : (c | 0x20) >= 'a' && (c | 0x20) <= 'f' ? (c | 0x20) - 'a' + 10 : -1;
}

/** @brief Reads it back; FALSE unless exactly n bytes are there. */
BOOL CCAPI GetPrivateProfileStruct(LPCSTR sec, LPCSTR key, LPVOID p, UINT n, LPCSTR file)
{
    LPSTR t;
    UINT i;
    BOOL ok;
    if (n > 0x3FFF || !cc_alloc(2UL * n + 3, (LPVOID FAR *)&t))
        return FALSE;
    ok = (UINT)GetPrivateProfileString(sec, key, "", t, 2 * n + 3, file) == 2 * n && n;
    for (i = 0; ok && i < 2 * n; i++)
        ok = digit(t[i]) >= 0;
    for (i = 0; ok && i < n; i++)
        ((LPBYTE)p)[i] = (BYTE)(digit(t[2 * i]) << 4 | digit(t[2 * i + 1]));
    cc_free(t);
    return ok;
}
