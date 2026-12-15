/**
 * @file print.c
 * @brief w16 Paintbrush: File > Page Setup, Print Setup and Print.
 *
 * Page Setup and Print are laid out as 3.1's (PB3: tests/scripts/pbrush/
 * print.txt under tests/wrobs.sh, with 3.1's PostScript driver). Page
 * Setup: a header and a footer (codes: &f the file's name, &p the page,
 * &t the time hh:mm:ss, &d the date "Tue Dec 15 2026", &l &c &r the part
 * of the line, left, centre or right, that follows; centred to begin
 * with), margins in inches (0.50 each at first). Print Setup: COMMDLG's
 * PrintDlg (PD_PRINTSETUP); the printer it chose is used from then on,
 * WIN.INI's device= before. Print: Draft or Proof, the whole picture or
 * a part (Partial: the picture on the whole screen, an area dragged over
 * it), copies, scaling in percent, and Use Printer Resolution (a pixel a
 * printer dot; otherwise a pixel as large on paper as on the screen, by
 * the two devices' dots an inch). A printer that cannot draw bitmaps is
 * refused with 3.1's message (PB3: with TTY.DRV).
 * The picture goes to the printer as 4-bit DIB strips through
 * StretchDIBits, page by page when it is larger than the space between
 * the margins (pages across, then down). Printing shows a dialog with
 * Cancel, an abort procedure taking its messages.
 * UNVERIFIED (not compared with 3.1's yet): the printing dialog, where
 * the header and footer go (within the top and bottom margins), Draft
 * (here as Proof), the margins as distances from the printable area's
 * edges, the page order, metric margins ([intl] iMeasure).
 */
#include "pbrush.h"

/** @name Dialog controls (3.1's IDs, PB3) */
/** @{ */
#define ID_TOP 126
#define ID_LEFT 127
#define ID_COPIES 128
#define ID_DRAFT 129
#define ID_PROOF 130
#define ID_WHOLE 131
#define ID_PARTIAL 132
#define ID_BOTTOM 138
#define ID_RIGHT 139
#define ID_HEADER 203
#define ID_FOOTER 204
#define ID_PRINTERRES 205
#define ID_SCALING 209
/** @} */

static char header[80], footer[80];
static int margin[4] = { 50, 50, 50, 50 };     /**< top, bottom, left, right: 1/100 inch */
static BOOL draft, partial, printerres;
static int copies = 1, scaling = 100;
static HGLOBAL devmode, devnames;               /**< Print Setup's choice */
static BOOL aborted;
static HWND abortdlg;

/* ---- the date and time (DOS's) ---- */

unsigned short dos_year(void);
#pragma aux dos_year = "mov ah,2Ah" "int 21h" value [cx] modify [ax dx];
unsigned short dos_monthday(void);
#pragma aux dos_monthday = "mov ah,2Ah" "int 21h" value [dx] modify [ax cx];
unsigned char dos_weekday(void);
#pragma aux dos_weekday = "mov ah,2Ah" "int 21h" value [al] modify [cx dx];
unsigned short dos_hourmin(void);
#pragma aux dos_hourmin = "mov ah,2Ch" "int 21h" value [cx] modify [ax dx];
unsigned short dos_sec(void);
#pragma aux dos_sec = "mov ah,2Ch" "int 21h" value [dx] modify [ax cx];

/* ---- hundredths ---- */

/**
 * @brief Shows hundredths as "0.50".
 */
static void set_hund(HWND d, int id, int v)
{
    char b[12];
    wsprintf(b, "%d.%02d", v / 100, v % 100);
    SetDlgItemText(d, id, b);
}

/**
 * @brief Reads "0.5", "1", "1.25" as hundredths.
 * @return the hundredths, or -1 when it is not a number
 */
static int get_hund(HWND d, int id)
{
    char b[12];
    int i, v = 0, f = 0, n = 0, dot = 0;
    GetDlgItemText(d, id, b, sizeof b);
    for (i = 0; b[i]; i++) {
        if (b[i] == '.' && !dot)
            dot = 1;
        else if (b[i] >= '0' && b[i] <= '9') {
            if (!dot)
                v = v * 10 + b[i] - '0';
            else if (n < 2) {
                f = f * 10 + b[i] - '0';
                n++;
            }
        } else if (b[i] != ' ')
            return -1;
        if (v > 99)
            return -1;
    }
    if (n == 1)
        f *= 10;
    return v * 100 + f;
}

/* ---- Page Setup ---- */

BOOL CALLBACK _export pagesetup_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    static const int ids[4] = { ID_TOP, ID_BOTTOM, ID_LEFT, ID_RIGHT };
    int i, v[4];
    (void)l;
    if (m == WM_INITDIALOG) {
        RECT r;
        GetWindowRect(d, &r);
        SetWindowPos(d, 0, (GetSystemMetrics(SM_CXSCREEN) - (r.right - r.left)) / 2,
                     (GetSystemMetrics(SM_CYSCREEN) - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        SetDlgItemText(d, ID_HEADER, header);
        SetDlgItemText(d, ID_FOOTER, footer);
        SendDlgItemMessage(d, ID_HEADER, EM_LIMITTEXT, sizeof header - 1, 0);
        SendDlgItemMessage(d, ID_FOOTER, EM_LIMITTEXT, sizeof footer - 1, 0);
        for (i = 0; i < 4; i++)
            set_hund(d, ids[i], margin[i]);
        return TRUE;
    }
    if (m != WM_COMMAND)
        return FALSE;
    if (w == IDOK) {
        for (i = 0; i < 4; i++)
            if ((v[i] = get_hund(d, ids[i])) < 0) {
                MessageBox(d, "Please enter a margin in inches.", "Paintbrush", MB_OK | MB_ICONEXCLAMATION);
                SetFocus(GetDlgItem(d, ids[i]));
                return TRUE;
            }
        for (i = 0; i < 4; i++)
            margin[i] = v[i];
        GetDlgItemText(d, ID_HEADER, header, sizeof header);
        GetDlgItemText(d, ID_FOOTER, footer, sizeof footer);
        EndDialog(d, IDOK);
        return TRUE;
    }
    if (w == IDCANCEL) {
        EndDialog(d, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

/* ---- the printer ---- */

/**
 * @brief The printer's DC: Print Setup's choice, else WIN.INI's device=.
 * @return the DC, or NULL (no printer)
 */
static HDC printer_dc(void)
{
    if (devnames) {
        LPDEVNAMES dn = (LPDEVNAMES)GlobalLock(devnames);
        LPVOID dm = devmode ? GlobalLock(devmode) : 0;
        HDC dc = CreateDC((LPSTR)dn + dn->wDriverOffset, (LPSTR)dn + dn->wDeviceOffset,
                          (LPSTR)dn + dn->wOutputOffset, dm);
        if (dm)
            GlobalUnlock(devmode);
        GlobalUnlock(devnames);
        return dc;
    } else {
        char dev[128], *name = dev, *drv = 0, *port = 0, *p;
        GetProfileString("windows", "device", "", dev, sizeof dev);
        for (p = dev; *p; p++)
            if (*p == ',') {
                *p = 0;
                if (!drv)
                    drv = p + 1;
                else if (!port)
                    port = p + 1;
            }
        if (!drv || !port || !*name)
            return 0;
        return CreateDC(drv, name, port, NULL);
    }
}

/**
 * @brief File > Print Setup.
 */
static void print_setup(void)
{
    PRINTDLG pd;
    pb_zero(&pd, sizeof pd);
    pd.lStructSize = sizeof pd;
    pd.hwndOwner = g_frame;
    pd.hDevMode = devmode;
    pd.hDevNames = devnames;
    pd.Flags = PD_PRINTSETUP;
    if (PrintDlg(&pd)) {
        devmode = pd.hDevMode;
        devnames = pd.hDevNames;
    }
}

/* ---- Print's dialog ---- */

BOOL CALLBACK _export print_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    if (m == WM_INITDIALOG) {
        RECT r;
        GetWindowRect(d, &r);
        SetWindowPos(d, 0, (GetSystemMetrics(SM_CXSCREEN) - (r.right - r.left)) / 2,
                     (GetSystemMetrics(SM_CYSCREEN) - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        CheckRadioButton(d, ID_DRAFT, ID_PROOF, draft ? ID_DRAFT : ID_PROOF);
        CheckRadioButton(d, ID_WHOLE, ID_PARTIAL, partial ? ID_PARTIAL : ID_WHOLE);
        CheckDlgButton(d, ID_PRINTERRES, printerres);
        SetDlgItemInt(d, ID_COPIES, 1, FALSE);
        SetDlgItemInt(d, ID_SCALING, scaling, FALSE);
        SetFocus(GetDlgItem(d, ID_COPIES));
        SendDlgItemMessage(d, ID_COPIES, EM_SETSEL, 0, MAKELONG(0, 32767));
        return FALSE;
    }
    if (m != WM_COMMAND)
        return FALSE;
    switch (w) {
    case ID_DRAFT:
    case ID_PROOF:
        CheckRadioButton(d, ID_DRAFT, ID_PROOF, w);
        return TRUE;
    case ID_WHOLE:
    case ID_PARTIAL:
        CheckRadioButton(d, ID_WHOLE, ID_PARTIAL, w);
        return TRUE;
    case IDOK: {
        BOOL ok1, ok2;
        UINT c = GetDlgItemInt(d, ID_COPIES, &ok1, FALSE), s = GetDlgItemInt(d, ID_SCALING, &ok2, FALSE);
        if (!ok1 || c < 1 || c > 99) {
            MessageBox(d, "Please enter a number of copies from 1 to 99.", "Paintbrush", MB_OK | MB_ICONEXCLAMATION);
            SetFocus(GetDlgItem(d, ID_COPIES));
            return TRUE;
        }
        if (!ok2 || s < 1 || s > 400) {
            MessageBox(d, "Please enter a scaling from 1 to 400 percent.", "Paintbrush", MB_OK | MB_ICONEXCLAMATION);
            SetFocus(GetDlgItem(d, ID_SCALING));
            return TRUE;
        }
        copies = c;
        scaling = s;
        draft = IsDlgButtonChecked(d, ID_DRAFT);
        partial = IsDlgButtonChecked(d, ID_PARTIAL);
        printerres = IsDlgButtonChecked(d, ID_PRINTERRES);
        EndDialog(d, IDOK);
        return TRUE;
    }
    case IDCANCEL:
        EndDialog(d, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

/* ---- Partial: an area of the picture dragged out ---- */

static RECT area;
static BOOL area_done, area_ok, dragging;
static POINT a0, a1;

/**
 * @brief The dragged rectangle, inverted (drawn twice: gone).
 */
static void area_xor(HWND h)
{
    HDC dc = GetDC(h);
    RECT r;
    SetRect(&r, a0.x < a1.x ? a0.x : a1.x, a0.y < a1.y ? a0.y : a1.y, a0.x < a1.x ? a1.x : a0.x,
            a0.y < a1.y ? a1.y : a0.y);
    DrawFocusRect(dc, &r);
    ReleaseDC(h, dc);
}

LRESULT CALLBACK _export area_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    POINT p;
    p.x = (short)LOWORD(l);
    p.y = (short)HIWORD(l);
    if (p.x >= g_imgw) p.x = g_imgw - 1;
    if (p.y >= g_imgh) p.y = g_imgh - 1;
    if (p.x < 0) p.x = 0;
    if (p.y < 0) p.y = 0;
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT c;
        GetClientRect(h, &c);
        FillRect(dc, &c, GetStockObject(GRAY_BRUSH));
        BitBlt(dc, 0, 0, g_imgw, g_imgh, g_imgdc, 0, 0, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        dragging = TRUE;
        a0 = a1 = p;
        SetCapture(h);
        area_xor(h);
        return 0;
    case WM_MOUSEMOVE:
        if (dragging) {
            area_xor(h);
            a1 = p;
            area_xor(h);
        }
        return 0;
    case WM_LBUTTONUP:
        if (!dragging)
            return 0;
        area_xor(h);
        dragging = FALSE;
        ReleaseCapture();
        SetRect(&area, a0.x < p.x ? a0.x : p.x, a0.y < p.y ? a0.y : p.y, (a0.x < p.x ? p.x : a0.x) + 1,
                (a0.y < p.y ? p.y : a0.y) + 1);
        area_ok = area.right - area.left > 1 && area.bottom - area.top > 1;
        area_done = TRUE;
        return 0;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) {
            area_ok = FALSE;
            area_done = TRUE;
        }
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

/**
 * @brief Partial: the picture on the whole screen until an area is dragged
 *        over it (Esc: none).
 * @return TRUE with the area in `area`
 */
static BOOL pick_area(void)
{
    static BOOL registered;
    HWND h;
    MSG msg;
    if (!registered) {
        WNDCLASS wc;
        pb_zero(&wc, sizeof wc);
        wc.lpfnWndProc = area_proc;
        wc.hInstance = g_inst;
        wc.hCursor = LoadCursor(0, IDC_CROSS);
        wc.lpszClassName = "pbArea";
        registered = RegisterClass(&wc);
    }
    h = CreateWindow("pbArea", "", WS_POPUP | WS_VISIBLE, 0, 0, GetSystemMetrics(SM_CXSCREEN),
                     GetSystemMetrics(SM_CYSCREEN), g_frame, 0, g_inst, 0);
    if (!h)
        return FALSE;
    SetFocus(h);
    area_done = area_ok = dragging = FALSE;
    while (!area_done && GetMessage(&msg, 0, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    DestroyWindow(h);
    UpdateWindow(g_frame);
    return area_ok;
}

/* ---- printing ---- */

BOOL CALLBACK _export abortdlg_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    if (m == WM_INITDIALOG) {
        RECT r;
        GetWindowRect(d, &r);
        SetWindowPos(d, 0, (GetSystemMetrics(SM_CXSCREEN) - (r.right - r.left)) / 2,
                     (GetSystemMetrics(SM_CYSCREEN) - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        return TRUE;
    }
    if (m == WM_COMMAND && w == IDCANCEL) {
        aborted = TRUE;
        EnableWindow(g_frame, TRUE);
        DestroyWindow(d);
        abortdlg = 0;
        return TRUE;
    }
    return FALSE;
}

BOOL CALLBACK _export abort_proc(HDC dc, int code)
{
    MSG msg;
    (void)dc, (void)code;
    while (!aborted && PeekMessage(&msg, 0, 0, 0, PM_REMOVE))
        if (!abortdlg || !IsDialogMessage(abortdlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    return !aborted;
}

/**
 * @brief The picture's file name for &f ("(Untitled)" without one).
 */
static LPCSTR file_name(void)
{
    LPCSTR p = g_path, q;
    if (!g_path[0])
        return "(Untitled)";
    for (q = g_path; *q; q++)
        if (*q == '\\' || *q == ':')
            p = q + 1;
    return p;
}

/**
 * @brief A header or footer line on the page: its codes expanded, its
 *        left, centre and right parts drawn between x0 and x1 at y.
 */
static void print_line(HDC dc, LPCSTR fmt, int page, int x0, int x1, int y)
{
    static const char days[] = "SunMonTueWedThuFriSat", months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char part[3][160];
    int len[3] = { 0, 0, 0 }, cur = 1, i, k;
    for (; *fmt; fmt++) {
        char b[40];
        LPCSTR add = b;
        b[0] = 0;
        if (*fmt == '&' && fmt[1]) {
            fmt++;
            switch (*fmt | 0x20) {
            case 'l': cur = 0; continue;
            case 'c': cur = 1; continue;
            case 'r': cur = 2; continue;
            case 'f': add = file_name(); break;
            case 'p': wsprintf(b, "%d", page); break;
            case 't': {
                unsigned hm = dos_hourmin(), s = dos_sec();
                wsprintf(b, "%02d:%02d:%02d", hm >> 8, hm & 255, s >> 8);
                break;
            }
            case 'd': {
                unsigned md = dos_monthday(), y = dos_year(), wd = dos_weekday() % 7, mo = (md >> 8) - 1;
                char dn[4], mn[4];
                for (k = 0; k < 3; k++) {
                    dn[k] = days[wd * 3 + k];
                    mn[k] = months[(mo < 12 ? mo : 0) * 3 + k];
                }
                dn[3] = mn[3] = 0;
                wsprintf(b, "%3s %3s %02d %4d", (LPSTR)dn, (LPSTR)mn, md & 255, y);
                break;
            }
            default: b[0] = *fmt; b[1] = 0; break;     /* (&&: an ampersand) */
            }
        } else {
            b[0] = *fmt;
            b[1] = 0;
        }
        for (i = 0; add[i] && len[cur] < (int)sizeof part[0] - 1; i++)
            part[cur][len[cur]++] = add[i];
    }
    SetBkMode(dc, TRANSPARENT);
    for (k = 0; k < 3; k++) {
        int wdt;
        if (!len[k])
            continue;
        wdt = LOWORD(GetTextExtent(dc, part[k], len[k]));
        TextOut(dc, k == 0 ? x0 : k == 1 ? (x0 + x1 - wdt) / 2 : x1 - wdt, y, part[k], len[k]);
    }
}

/**
 * @brief Draws picture columns c0..c1 and rows r0..r1 on the printer at
 *        (x, y), as 4-bit DIB strips scaled num/den.
 * @return FALSE when there was no memory
 */
static BOOL print_part(HDC pdc, int c0, int c1, int r0, int r1, int x, int y, long num, long den)
{
    struct {
        BITMAPINFOHEADER h;
        RGBQUAD c[16];
    } bi;
    DWORD rowb = ((DWORD)g_imgw * 4 + 31) / 32 * 4;
    int strip = (int)(30000L / rowb), r;
    HGLOBAL g;
    LPSTR bits;
    if (strip < 1)
        strip = 1;
    g = GlobalAlloc(GMEM_MOVEABLE, rowb * strip);
    bits = g ? GlobalLock(g) : 0;
    if (!bits) {
        if (g)
            GlobalFree(g);
        return FALSE;
    }
    for (r = r0; r < r1 && !aborted; r += strip) {
        int n = r1 - r < strip ? r1 - r : strip;
        int ya = y + (int)((long)(r - r0) * num / den), yb = y + (int)((long)(r + n - r0) * num / den);
        int xb = x + (int)((long)(c1 - c0) * num / den);
        pb_zero(&bi, sizeof bi);
        bi.h.biSize = sizeof bi.h;
        bi.h.biWidth = g_imgw;
        bi.h.biHeight = n;
        bi.h.biPlanes = 1;
        bi.h.biBitCount = 4;
        /* rows r..r+n-1 (from the top): the DIB's scans from the bottom */
        {
            BITMAPINFOHEADER whole = bi.h;
            whole.biHeight = g_imgh;
            bi.h = whole;
            GetDIBits(g_imgdc, g_img, g_imgh - (r + n), n, bits, (LPBITMAPINFO)&bi, DIB_RGB_COLORS);
            bi.h.biHeight = n;
        }
        StretchDIBits(pdc, x, ya, xb - x, yb - ya, c0, 0, c1 - c0, n, bits, (LPBITMAPINFO)&bi, DIB_RGB_COLORS,
                      SRCCOPY);
    }
    GlobalUnlock(g);
    GlobalFree(g);
    return TRUE;
}

/**
 * @brief Prints the picture (or its area) on pages.
 */
static void print_doc(HDC pdc, RECT *src)
{
    int pdx = GetDeviceCaps(pdc, LOGPIXELSX), pdy = GetDeviceCaps(pdc, LOGPIXELSY);
    int pw = GetDeviceCaps(pdc, HORZRES), ph = GetDeviceCaps(pdc, VERTRES);
    HDC screen = GetDC(0);
    int sdx = GetDeviceCaps(screen, LOGPIXELSX);
    long num, den;
    TEXTMETRIC tm;
    int left, top, right, bottom, line, sw = src->right - src->left, sh = src->bottom - src->top;
    int across, down, px, py, page = 1, copy;
    DOCINFO di;
    char title[180];
    FARPROC ap, dp;
    ReleaseDC(0, screen);
    if (printerres) {
        num = scaling;
        den = 100;
    } else {
        num = (long)pdx * scaling;
        den = (long)sdx * 100;
    }
    GetTextMetrics(pdc, &tm);
    line = tm.tmHeight + tm.tmExternalLeading;
    left = (int)((long)margin[2] * pdx / 100);
    right = pw - (int)((long)margin[3] * pdx / 100);
    top = (int)((long)margin[0] * pdy / 100);
    bottom = ph - (int)((long)margin[1] * pdy / 100);
    if (header[0])
        top += line * 2;
    if (footer[0])
        bottom -= line * 2;
    if (right - left < 16 || bottom - top < 16) {
        MessageBox(g_frame, "The margins leave no room on the page.", "Paintbrush", MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    /* the pages: each holds this many picture pixels across and down */
    {
        long cw = (long)(right - left) * den / num, ch = (long)(bottom - top) * den / num;
        if (cw < 1) cw = 1;
        if (ch < 1) ch = 1;
        across = (int)((sw + cw - 1) / cw);
        down = (int)((sh + ch - 1) / ch);
        aborted = FALSE;
        wsprintf(title, "Paintbrush - %s", file_name());
        pb_zero(&di, sizeof di);
        di.cbSize = sizeof di;
        di.lpszDocName = title;
        ap = MakeProcInstance((FARPROC)abort_proc, g_inst);
        dp = MakeProcInstance((FARPROC)abortdlg_proc, g_inst);
        SetAbortProc(pdc, (ABORTPROC)ap);
        abortdlg = CreateDialog(g_inst, "PRINTING", g_frame, (DLGPROC)dp);
        EnableWindow(g_frame, FALSE);
        if (StartDoc(pdc, &di) > 0) {
            for (copy = 0; copy < copies && !aborted; copy++)
                for (py = 0, page = 1; py < down && !aborted; py++)
                    for (px = 0; px < across && !aborted; px++, page++) {
                        int c0 = src->left + (int)(px * cw), r0 = src->top + (int)(py * ch);
                        int c1 = c0 + (int)cw, r1 = r0 + (int)ch;
                        if (c1 > src->right) c1 = src->right;
                        if (r1 > src->bottom) r1 = src->bottom;
                        if (StartPage(pdc) <= 0) {
                            aborted = TRUE;
                            break;
                        }
                        if (header[0])
                            print_line(pdc, header, page, left, right,
                                       (int)((long)margin[0] * pdy / 100));
                        if (footer[0])
                            print_line(pdc, footer, page, left, right,
                                       ph - (int)((long)margin[1] * pdy / 100) - line);
                        print_part(pdc, c0, c1, r0, r1, left, top, num, den);
                        if (EndPage(pdc) <= 0)
                            aborted = TRUE;
                    }
            if (aborted)
                AbortDoc(pdc);
            else
                EndDoc(pdc);
        } else
            MessageBox(g_frame, "Cannot print the picture.", "Paintbrush", MB_OK | MB_ICONEXCLAMATION);
        EnableWindow(g_frame, TRUE);
        if (abortdlg)
            DestroyWindow(abortdlg);
        abortdlg = 0;
        FreeProcInstance(dp);
        FreeProcInstance(ap);
    }
}

/**
 * @brief File > Print: the printer checked, the dialog, Partial's area,
 *        then the pages.
 */
static void print(void)
{
    HDC pdc = printer_dc();
    FARPROC p;
    RECT src;
    int r;
    if (!pdc) {
        MessageBox(g_frame, "No printer is installed. Use the Control Panel to install one.", "Paintbrush",
                   MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    if (!(GetDeviceCaps(pdc, RASTERCAPS) & (RC_BITBLT | RC_STRETCHDIB | RC_DIBTODEV | RC_STRETCHBLT))) {
        DeleteDC(pdc);
        MessageBox(g_frame, "The currently selected printer cannot print graphics.", "Paintbrush",
                   MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    p = MakeProcInstance((FARPROC)print_proc, g_inst);
    r = DialogBox(g_inst, "PRINTDLG", g_frame, (DLGPROC)p);
    FreeProcInstance(p);
    SetRect(&src, 0, 0, g_imgw, g_imgh);
    if (r == IDOK && (!partial || pick_area())) {
        if (partial)
            src = area;
        print_doc(pdc, &src);
    }
    DeleteDC(pdc);
}

/**
 * @brief The File menu's printing commands.
 * @param id CMD_PRINT, CMD_PAGESETUP or CMD_PRINTSETUP
 */
void print_command(UINT id)
{
    FARPROC p;
    switch (id) {
    case CMD_PAGESETUP:
        p = MakeProcInstance((FARPROC)pagesetup_proc, g_inst);
        DialogBox(g_inst, "PAGESETUP", g_frame, (DLGPROC)p);
        FreeProcInstance(p);
        break;
    case CMD_PRINTSETUP:
        print_setup();
        break;
    case CMD_PRINT:
        print();
        break;
    }
}
