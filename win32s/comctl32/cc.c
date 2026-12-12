/*
 * cc.c - w16's COMCTL32.DLL for its own Win32s (ARCHITECTURE.md 12.23a):
 * the DLL's entry, InitCommonControls and the classes, drawing and
 * notification helpers.
 */
#include "cci.h"

HINSTANCE cc_inst;

/* (no C library: ZeroMemory and CopyMemory are these) */
void *memset(void *d, int c, size_t n)
{
    BYTE *p = (BYTE *)d;
    while (n--)
        *p++ = (BYTE)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    BYTE *p = (BYTE *)d;
    const BYTE *q = (const BYTE *)s;
    while (n--)
        *p++ = *q++;
    return d;
}

void *cc_alloc(DWORD n)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1);
}

void cc_free(void *p)
{
    if (p)
        HeapFree(GetProcessHeap(), 0, p);
}

char *cc_strdup(const char *s)
{
    int n = 0;
    char *d;
    if (!s)
        return 0;
    while (s[n])
        n++;
    d = (char *)cc_alloc(n + 1);
    if (d)
        CopyMemory(d, s, n + 1);
    return d;
}

void cc_fill(HDC dc, const RECT *r, int color)
{
    HBRUSH b = CreateSolidBrush(GetSysColor(color));
    FillRect(dc, r, b);
    DeleteObject(b);
}

static void hline(HDC dc, int x0, int x1, int y, COLORREF c)
{
    HPEN p = CreatePen(PS_SOLID, 1, c), o = (HPEN)SelectObject(dc, p);
    MoveToEx(dc, x0, y, NULL);
    LineTo(dc, x1, y);
    SelectObject(dc, o);
    DeleteObject(p);
}

static void vline(HDC dc, int x, int y0, int y1, COLORREF c)
{
    HPEN p = CreatePen(PS_SOLID, 1, c), o = (HPEN)SelectObject(dc, p);
    MoveToEx(dc, x, y0, NULL);
    LineTo(dc, x, y1);
    SelectObject(dc, o);
    DeleteObject(p);
}

/* a one-pixel frame: top and left in tl, bottom and right in br */
void cc_frame(HDC dc, const RECT *r, int tl, int br)
{
    COLORREF a = GetSysColor(tl), b = GetSysColor(br);
    hline(dc, r->left, r->right - 1, r->top, a);
    vline(dc, r->left, r->top, r->bottom - 1, a);
    hline(dc, r->left, r->right, r->bottom - 1, b);
    vline(dc, r->right - 1, r->top, r->bottom - 1, b);
}

void cc_sunken(HDC dc, const RECT *r)
{
    cc_frame(dc, r, COLOR_BTNSHADOW, COLOR_BTNHIGHLIGHT);
}

void cc_raised(HDC dc, const RECT *r)
{
    cc_frame(dc, r, COLOR_BTNHIGHLIGHT, COLOR_BTNSHADOW);
}

/* Windows 95's raised edge as 3.1's Win32s draws it (W32CC: the up-down's
   buttons): outer top-left the face, inner top-left the highlight, inner
   bottom-right the shadow, outer bottom-right black */
void cc_edge_raised(HDC dc, const RECT *r)
{
    RECT i = *r;
    cc_frame(dc, &i, COLOR_BTNFACE, COLOR_WINDOWFRAME);
    InflateRect(&i, -1, -1);
    cc_frame(dc, &i, COLOR_BTNHIGHLIGHT, COLOR_BTNSHADOW);
}

/* a header item's or the tab body's (W32CC): a highlight line along the
   top to the shadow's column and down the left; black along the bottom
   and right; inside those, shadow along the bottom from a pixel in and up
   the right from a pixel down */
void cc_edge_item(HDC dc, const RECT *r)
{
    COLORREF hi = GetSysColor(COLOR_BTNHIGHLIGHT), sh = GetSysColor(COLOR_BTNSHADOW),
             bk = GetSysColor(COLOR_WINDOWFRAME);
    hline(dc, r->left, r->right - 1, r->top, hi);
    vline(dc, r->left, r->top, r->bottom - 1, hi);
    hline(dc, r->left, r->right, r->bottom - 1, bk);
    vline(dc, r->right - 1, r->top, r->bottom, bk);
    hline(dc, r->left + 1, r->right - 1, r->bottom - 2, sh);
    vline(dc, r->right - 2, r->top + 1, r->bottom - 1, sh);
}

/* MS Sans Serif 8: the list and tree views' font, and the status bar's,
   unless WM_SETFONT gives one (3.1's Win32s, W32CC) */
HFONT cc_small_font(void)
{
    static HFONT f;
    if (!f) {
        LOGFONTA lf;
        ZeroMemory(&lf, sizeof lf);
        lf.lfHeight = -11;
        lf.lfWeight = FW_NORMAL;
        lstrcpyA(lf.lfFaceName, "MS Sans Serif");
        f = CreateFontIndirectA(&lf);
    }
    return f;
}

HFONT cc_font(HWND h)
{
    HFONT f = (HFONT)SendMessageA(h, WM_GETFONT, 0, 0);
    return f ? f : (HFONT)GetStockObject(SYSTEM_FONT);
}

LRESULT cc_notify(HWND h, UINT code, NMHDR *nm)
{
    nm->hwndFrom = h;
    nm->idFrom = GetDlgCtrlID(h);
    nm->code = code;
    return SendMessageA(GetParent(h), WM_NOTIFY, nm->idFrom, (LPARAM)nm);
}

LRESULT cc_command(HWND h, UINT code)
{
    return SendMessageA(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), code), (LPARAM)h);
}

/* ---- the classes (W32C on 3.1: InitCommonControls registers these) ---- */

typedef struct {
    const char *name;
    WNDPROC proc;
    UINT style;
    int extra;
    LPCSTR cursor;
    int brush;                          /* COLOR_ + 1, or 0 */
} CLS;

static const CLS classes[] = {
    { TOOLBARCLASSNAMEA, toolbar_proc, CS_DBLCLKS, 4, IDC_ARROW, COLOR_BTNFACE + 1 },
    { STATUSCLASSNAMEA, status_proc, CS_DBLCLKS | CS_VREDRAW, 4, IDC_ARROW, COLOR_BTNFACE + 1 },
    { TRACKBAR_CLASSA, trackbar_proc, 0, 4, IDC_ARROW, COLOR_BTNFACE + 1 },
    { PROGRESS_CLASSA, progress_proc, CS_VREDRAW | CS_HREDRAW, 4, IDC_ARROW, COLOR_BTNFACE + 1 },
    { UPDOWN_CLASSA, updown_proc, CS_VREDRAW | CS_HREDRAW, 4, IDC_ARROW, COLOR_BTNFACE + 1 },
    { HOTKEY_CLASSA, hotkey_proc, 0, 24, 0, 0 },
    { WC_HEADERA, header_proc, CS_DBLCLKS, 4, 0, COLOR_BTNFACE + 1 },
    { WC_LISTVIEWA, listview_proc, CS_DBLCLKS, 4, IDC_ARROW, COLOR_WINDOW + 1 },
    { WC_TREEVIEWA, treeview_proc, CS_DBLCLKS, 4, IDC_ARROW, 0 },
    { WC_TABCONTROLA, tab_proc, CS_HREDRAW, 4, IDC_ARROW, COLOR_BTNFACE + 1 },
    { ANIMATE_CLASSA, animate_proc, CS_DBLCLKS, 4, IDC_ARROW, COLOR_BTNFACE + 1 },
    { TOOLTIPS_CLASSA, tooltips_proc, CS_DBLCLKS | CS_SAVEBITS, 4, IDC_ARROW, 0 },
};

static int registered;

void WINAPI InitCommonControls(void)
{
    WNDCLASSA wc;
    int i;
    if (registered)
        return;
    for (i = 0; i < (int)(sizeof classes / sizeof classes[0]); i++) {
        wc.style = classes[i].style | CS_GLOBALCLASS;
        wc.lpfnWndProc = classes[i].proc;
        wc.cbClsExtra = 0;
        wc.cbWndExtra = classes[i].extra;
        wc.hInstance = cc_inst;
        wc.hIcon = NULL;
        wc.hCursor = classes[i].cursor ? LoadCursorA(NULL, classes[i].cursor) : NULL;
        wc.hbrBackground = (HBRUSH)classes[i].brush;
        wc.lpszMenuName = NULL;
        wc.lpszClassName = classes[i].name;
        RegisterClassA(&wc);
    }
    registered = 1;
}

BOOL WINAPI comctl32_entry(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        cc_inst = inst;
        InitCommonControls();           /* (the classes are there with the DLL) */
    }
    return TRUE;
}
