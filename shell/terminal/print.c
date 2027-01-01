/**
 * @file print.c
 * @brief w16 Terminal: Printer Echo, what comes in on the printer as well
 * (ARCHITECTURE.md 15.38).
 */
#include "terminal.h"

static HDC hdc;
static HGLOBAL hmode, hnames;           /* Print Setup's choice */
static char line[256];
static int nline, y, high, page, left;
static BOOL on_page;
static HFONT hfont;

/** @brief File, Print Setup. */
void print_setup(void)
{
    PRINTDLG pd;
    mem_zero(&pd, sizeof pd);
    pd.lStructSize = sizeof pd;
    pd.hwndOwner = hwndMain;
    pd.hDevMode = hmode;
    pd.hDevNames = hnames;
    pd.Flags = PD_PRINTSETUP;
    if (PrintDlg(&pd)) {
        hmode = pd.hDevMode;
        hnames = pd.hDevNames;
    }
}

/** @brief Begins. @return FALSE: no printer */
BOOL print_start(void)
{
    PRINTDLG pd;
    DOCINFO di;
    TEXTMETRIC tm;
    LOGFONT lf;
    mem_zero(&pd, sizeof pd);
    pd.lStructSize = sizeof pd;
    pd.hDevMode = hmode;
    pd.hDevNames = hnames;
    pd.Flags = PD_RETURNDC | (hnames ? PD_PRINTSETUP : PD_RETURNDEFAULT);
    if (hnames) {                       /* (the one chosen, without asking again) */
        DEVNAMES FAR *n = (DEVNAMES FAR *)GlobalLock(hnames);
        hdc = CreateDC((LPSTR)n + n->wDriverOffset, (LPSTR)n + n->wDeviceOffset, (LPSTR)n + n->wOutputOffset,
                       hmode ? (const void FAR *)GlobalLock(hmode) : NULL);
        if (hmode)
            GlobalUnlock(hmode);
        GlobalUnlock(hnames);
    } else {
        hdc = PrintDlg(&pd) ? pd.hDC : 0;
        if (pd.hDevMode)
            GlobalFree(pd.hDevMode);
        if (pd.hDevNames)
            GlobalFree(pd.hDevNames);
    }
    di.cbSize = sizeof di;
    di.lpszDocName = szApp;
    di.lpszOutput = NULL;
    if (!hdc || StartDoc(hdc, &di) <= 0) {
        if (hdc)
            DeleteDC(hdc);
        hdc = 0;
        say("Nothing can be printed. Choose a printer with Print Setup on the File menu.", MB_ICONEXCLAMATION);
        return FALSE;
    }
    mem_zero(&lf, sizeof lf);
    lf.lfHeight = -MulDiv(10, GetDeviceCaps(hdc, LOGPIXELSY), 72);
    lf.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
    lstrcpy(lf.lfFaceName, "Courier New");
    hfont = CreateFontIndirect(&lf);
    SelectObject(hdc, hfont);
    GetTextMetrics(hdc, &tm);
    high = tm.tmHeight + tm.tmExternalLeading;
    page = GetDeviceCaps(hdc, VERTRES);
    left = GetDeviceCaps(hdc, LOGPIXELSX) / 4;
    nline = y = 0;
    on_page = FALSE;
    return TRUE;
}

static void end_page(void)
{
    if (on_page)
        EndPage(hdc);
    on_page = FALSE;
    y = 0;
}

static void put_line(void)
{
    if (y + high > page)
        end_page();
    if (!on_page) {
        StartPage(hdc);
        SelectObject(hdc, hfont);
        on_page = TRUE;
    }
    TextOut(hdc, left, y, line, nline);
}

/** @brief What came from the other side. Sequences of the terminal are left out. */
void print_take(const TBYTE *s, int n)
{
    static int skip;                    /* in a sequence: 1 behind ESC, 2 behind ESC [ */
    if (!hdc)
        return;
    for (; n > 0; n--, s++) {
        int c = *s;
        if (c == 27) {
            skip = 1;
            continue;
        }
        if (skip) {
            skip = skip == 1 && c == '[' || skip == 2 && c < 0x40 ? 2 : 0;
            continue;
        }
        if (c == 9)
            do
                line[nline++] = ' ';
            while (nline & 7 && nline < (int)sizeof line - 1);
        else if (c == 8 && nline)
            nline--;
        else if (c >= 32 && c != 127)
            line[nline++] = (char)c;
        else if (c == 10) {
            put_line();
            y += high;
            nline = 0;
        } else if (c == 12) {
            put_line();
            nline = 0;
            end_page();
        }
        if (nline >= (int)sizeof line - 8) {
            put_line();
            y += high;
            nline = 0;
        }
    }
}

void print_end(void)
{
    if (!hdc)
        return;
    if (nline)
        put_line();
    end_page();
    EndDoc(hdc);
    DeleteDC(hdc);
    hdc = 0;
    DeleteObject(hfont);
}
