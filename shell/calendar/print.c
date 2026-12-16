/**
 * @file print.c
 * @brief w16 Calendar: Page Setup, Print Setup and printing (the
 *        specification's 8.7 and 11).
 *
 * Page Setup holds a header ("&f"), a footer ("Page &p") and four margins
 * in inches (".75", ".75", "1", "1"; digits and [intl] sDecimal). Printing
 * a range of dates prints each day that has appointments or notes: a blank
 * line, the long date, a blank line, each appointment ('*' for an alarm,
 * the time, the text, wrapped), then the notes; a day goes to a new page
 * when it would not fit on what is left of the current one. The header
 * and footer take &l &c &r (left, centre, right), &f (the file's name), &p
 * (the page, &p+N plus N), &t (the time), &d (the date) and &&.
 */
#include "calendar.h"
#include <commdlg.h>

#ifndef PDERR_DEFAULTDIFFERENT
#define PDERR_DEFAULTDIFFERENT 0x100C
#endif

static char vrgszPage[6][50];       /* header, footer, left, right, top, bottom */
static HGLOBAL vhDevMode, vhDevNames;
static BOOL vfAbort;
static HWND vhDlgPrint;

void PageSetupDefaults(void)
{
    int i;
    for (i = 0; i < 6; i++)
        LoadStr(IDS_HEADER + i, vrgszPage[i], sizeof vrgszPage[i]);
    PageSetupDecimal('.', vintl.sDecimal);
}

/** @brief The margins' decimal character changed with [intl] sDecimal. */
void PageSetupDecimal(char cOld, char cNew)
{
    int i, k;
    for (i = 2; i < 6; i++)
        for (k = 0; vrgszPage[i][k]; k++)
            if (vrgszPage[i][k] == cOld)
                vrgszPage[i][k] = cNew;
}

/** @brief Inches (as text) in device units across n units an inch. */
static int Inches(LPCSTR s, int perInch)
{
    int whole = 0, frac = 0, div = 1;
    BOOL point = FALSE;
    for (; *s; s++) {
        if (*s == vintl.sDecimal && !point)
            point = TRUE;
        else if (*s >= '0' && *s <= '9') {
            if (point) {
                if (div < 10000) {
                    frac = frac * 10 + (*s - '0');
                    div *= 10;
                }
            } else
                whole = whole * 10 + (*s - '0');
        }
    }
    return whole * perInch + MulDiv(frac, perInch, div);
}

static HDC PrinterDC(void)
{
    PRINTDLG pd;
    MemSet(&pd, 0, sizeof pd);
    pd.lStructSize = sizeof pd;
    pd.hwndOwner = vhwndMain;
    pd.hDevMode = vhDevMode;
    pd.hDevNames = vhDevNames;
    pd.Flags = PD_RETURNDC | PD_RETURNDEFAULT;
    if (!vhDevNames) {
        if (!PrintDlg(&pd))
            return NULL;
        vhDevMode = pd.hDevMode;
        vhDevNames = pd.hDevNames;
        return pd.hDC;
    }
    {
        LPDEVNAMES dn = (LPDEVNAMES)GlobalLock(vhDevNames);
        HDC dc = CreateDC((LPSTR)dn + dn->wDriverOffset, (LPSTR)dn + dn->wDeviceOffset,
                          (LPSTR)dn + dn->wOutputOffset,
                          vhDevMode ? (const void FAR *)GlobalLock(vhDevMode) : NULL);
        if (vhDevMode)
            GlobalUnlock(vhDevMode);
        GlobalUnlock(vhDevNames);
        return dc;
    }
}

BOOL CanPrint(void)
{
    char t[80];
    GetProfileString("windows", "device", "", t, sizeof t);
    return t[0] != 0 || vhDevNames != 0;
}

void CmdPrintSetup(void)
{
    PRINTDLG pd;
    MemSet(&pd, 0, sizeof pd);
    pd.lStructSize = sizeof pd;
    pd.hwndOwner = vhwndMain;
    pd.hDevMode = vhDevMode;
    pd.hDevNames = vhDevNames;
    pd.Flags = PD_PRINTSETUP;
    if (!PrintDlg(&pd) && CommDlgExtendedError() == PDERR_DEFAULTDIFFERENT) {
        if (pd.hDevMode)
            GlobalFree(pd.hDevMode);
        if (pd.hDevNames)
            GlobalFree(pd.hDevNames);
        pd.hDevMode = pd.hDevNames = NULL;
        PrintDlg(&pd);
    }
    vhDevMode = pd.hDevMode;
    vhDevNames = pd.hDevNames;
}

/* ---- Page Setup ---- */

BOOL CALLBACK __export FnPageSetup(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int i, k;
    (void)l;
    switch (m) {
    case WM_INITDIALOG:
        for (i = 0; i < 6; i++) {
            SetDlgItemText(h, IDD_HEADER + i, vrgszPage[i]);
            SendDlgItemMessage(h, IDD_HEADER + i, EM_LIMITTEXT, 49, 0);
        }
        return TRUE;
    case WM_COMMAND:
        if (w == IDOK) {
            char t[6][50];
            HDC dc;
            for (i = 0; i < 6; i++)
                GetDlgItemText(h, IDD_HEADER + i, t[i], 50);
            for (i = 2; i < 6; i++)
                for (k = 0; t[i][k]; k++)
                    if ((t[i][k] < '0' || t[i][k] > '9') && t[i][k] != vintl.sDecimal) {
                        MsgBox(h, IDS_MARGINS, MB_OK | MB_ICONEXCLAMATION, NULL);
                        SetFocus(GetDlgItem(h, IDD_HEADER + i));
                        return TRUE;
                    }
            if ((dc = PrinterDC()) != NULL) {
                int hr = GetDeviceCaps(dc, HORZRES), vr = GetDeviceCaps(dc, VERTRES);
                int lx = GetDeviceCaps(dc, LOGPIXELSX), ly = GetDeviceCaps(dc, LOGPIXELSY);
                int L = Inches(t[2], lx), R = Inches(t[3], lx), T = Inches(t[4], ly), B = Inches(t[5], ly);
                DeleteDC(dc);
                if (L >= hr || R >= hr || T >= vr || B >= vr || L + R >= hr || T + B >= vr) {
                    MsgBox(h, IDS_MARGINS, MB_OK | MB_ICONEXCLAMATION, NULL);
                    SetFocus(GetDlgItem(h, IDD_LEFT));
                    return TRUE;
                }
            }
            for (i = 0; i < 6; i++)
                lstrcpy(vrgszPage[i], t[i]);
            EndDialog(h, 1);
        } else if (w == IDCANCEL)
            EndDialog(h, 0);
        return TRUE;
    }
    return FALSE;
}

void CmdPageSetup(void)
{
    DoDialog(DLG_PAGESETUP, (FARPROC)FnPageSetup);
}

/* ---- printing ---- */

typedef struct {
    HDC dc;
    int cyLine, cxSpace, chars, charsHF, left;
    int line, lineTop, lineLimit, page, lines;
    int yHeader, yFooter, xLeft;
    BOOL emit;
    char start[10];
} PJ;

/** @brief A header or footer with its codes expanded, as text cols wide. */
static void Expand(PJ *p, LPCSTR fmt, LPSTR out, int cols)
{
    char zone[3][81];
    int z = 1, n[3] = { 0, 0, 0 }, i;
    for (i = 0; i < 3; i++)
        zone[i][0] = 0;
    while (*fmt) {
        char t[90];
        t[0] = 0;
        if (*fmt == '&' && fmt[1]) {
            char c = (char)(fmt[1] | 0x20);
            fmt += 2;
            if (c == 'l') { z = 0; continue; }
            if (c == 'c') { z = 1; continue; }
            if (c == 'r') { z = 2; continue; }
            if (c == 'f') {
                char cap[120];
                LPCSTR q;
                GetWindowText(vhwndMain, cap, sizeof cap);
                for (q = cap; *q && *q != '-'; q++)
                    ;
                lstrcpy(t, *q ? q + 2 : "");
            } else if (c == 'p') {
                int add = 0;
                if (*fmt == '+') {
                    fmt++;
                    while (*fmt >= '0' && *fmt <= '9')
                        add = add * 10 + (*fmt++ - '0');
                }
                wsprintf(t, "%d", p->page + add);
            } else if (c == 't')
                lstrcpy(t, p->start);
            else if (c == 'd')
                FmtShortDate(vftCur.dt, t);
            else if (c == '&')
                lstrcpy(t, "&");
        } else {
            t[0] = *fmt++;
            t[1] = 0;
        }
        for (i = 0; t[i] && n[z] < 80; i++)
            zone[z][n[z]++] = t[i];
        zone[z][n[z]] = 0;
    }
    if (cols > 120)
        cols = 120;
    for (i = 0; i < cols; i++)
        out[i] = ' ';
    out[cols] = 0;
    MemCopy(out, zone[0], n[0] < cols ? n[0] : cols);
    if (n[1] && n[1] <= cols)
        MemCopy(out + (cols - n[1]) / 2, zone[1], n[1]);
    if (n[2] && n[2] <= cols)
        MemCopy(out + cols - n[2], zone[2], n[2]);
}

static void HeaderFooter(PJ *p, BOOL footer)
{
    char t[124];
    Expand(p, vrgszPage[footer ? 1 : 0], t, p->charsHF);
    TextOut(p->dc, p->xLeft, footer ? p->yFooter : p->yHeader, t, lstrlen(t));
}

static void NewPage(PJ *p)
{
    HeaderFooter(p, TRUE);
    Escape(p->dc, NEWFRAME, 0, NULL, NULL);
    p->page++;
    p->line = p->lineTop;
    HeaderFooter(p, FALSE);
}

/** @brief One line out (counted only, in the first pass). */
static void Emit(PJ *p, LPCSTR s, int n)
{
    if (!p->emit) {
        p->lines++;
        return;
    }
    if (p->line >= p->lineLimit)
        NewPage(p);
    TextOut(p->dc, p->xLeft, p->line * p->cyLine, s, n);
    p->line++;
}

/** @brief A day's lines: its date, its appointments, its notes. */
static void FormatDay(PJ *p, WORD dt)
{
    BYTE FAR *dr = GetDr(dt, FALSE), FAR *q, FAR *e;
    char t[200], tm[16];
    int n, width = p->chars + 1;      /* (Windows 3.1's lines are a character wider) */
    BOOL any = FALSE;
    if (!dr)
        return;
    Emit(p, "", 0);
    n = FmtLongDate(dt, t, TRUE);
    Emit(p, t, n);
    Emit(p, "", 0);
    q = dr + sizeof(DRH) + ((DRH FAR *)dr)->cbNotes;
    e = q + ((DRH FAR *)dr)->cbTqr;
    {
        int half = -1;                  /* the last printed time's half of the day */
        for (; q < e && q[0] >= 5; q += q[0]) {
        LPCSTR s = (LPCSTR)(q + 4);
        int len = lstrlen(s), first = 1, tn, k2;
        WORD when = *(WORD FAR *)(q + 2);
        if (q[0] <= 5 && !(q[1] & QR_ALARM))
            continue;
        any = TRUE;
        /* (Windows 3.1's: the time without a leading blank, its AM or PM
           only on the first of each half of the day, padded to the
           widest time; the text at the column after) */
        tn = FmtTime(when, tm, !vfHour24 && half != (when >= 720));
        half = when >= 720;
        for (k2 = 0; tm[k2] == ' '; k2++)
            ;
        lstrcpy(tm, tm + k2);
        tn = lstrlen(tm);
        while (tn < TimeMaxChars() + (vfHour24 ? 0 : 0))
            tm[tn++] = ' ';
        tm[tn] = 0;
        do {
            int k = 0, take, room = width - (first ? 3 + lstrlen(tm) : 11);
            if (room < 10)
                room = 10;
            if (first)
                k = wsprintf(t, "%c  %s", (q[1] & QR_ALARM) ? '*' : ' ', (LPSTR)tm);
            else {
                for (k = 0; k < 11; k++)
                    t[k] = ' ';
                if (*s == ' ') {
                    s++;
                    len--;
                }
            }
            take = len < room ? len : room;
            MemCopy(t + k, s, take);
            Emit(p, t, k + take);
            s += take;
            len -= take;
            first = 0;
        } while (len > 0);
        }
    }
    if (((DRH FAR *)dr)->cbNotes) {
        LPCSTR s = (LPCSTR)(dr + sizeof(DRH));
        if (any)
            Emit(p, "", 0);
        while (*s) {
            int k = 0;
            while (s[k] && s[k] != '\r' && k < width)
                k++;
            Emit(p, s, k);
            s += k;
            while (*s == '\r' || *s == '\n')
                s++;
        }
    }
}

BOOL CALLBACK __export FnAbortPrint(HDC dc, int code)
{
    MSG msg;
    (void)dc, (void)code;
    while (!vfAbort && PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
        if (!vhDlgPrint || !IsDialogMessage(vhDlgPrint, &msg)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    return !vfAbort;
}

BOOL CALLBACK __export FnDlgAbortPrint(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    if (m == WM_INITDIALOG) {
        char t[100];
        GetWindowText(vhwndMain, t, sizeof t);
        SetDlgItemText(h, IDD_PRINTNAME, t);
        return TRUE;
    }
    if (m == WM_COMMAND && w == IDCANCEL) {
        vfAbort = TRUE;
        return TRUE;
    }
    return FALSE;
}

/** @brief Windows 3.1's message: "Cannot print the [Untitled] file..." */
static void PrintFailed(void)
{
    char name[100];
    LPCSTR p = vszFile, q;
    for (q = vszFile; *q; q++)
        if (*q == '\\' || *q == ':')
            p = q + 1;
    if (*p) {
        lstrcpyn(name, p, sizeof name);
        AnsiUpper(name);
    } else
        lstrcpy(name, "[Untitled]");
    MsgBox(vhwndMain, IDS_NOPRINT, MB_OK | MB_ICONEXCLAMATION, name);
}

static void PrintRange(WORD from, WORD to)
{
    PJ p;
    TEXTMETRIC tm;
    FARPROC abortp, dlgp;
    char title[120];
    BOOL f;
    int i, hr, vr, ly, lx, cxAvg;
    HDC dc = PrinterDC();
    if (!dc) {
        PrintFailed();
        return;
    }
    MemSet(&p, 0, sizeof p);
    p.dc = dc;
    GetTextMetrics(dc, &tm);
    hr = GetDeviceCaps(dc, HORZRES);
    vr = GetDeviceCaps(dc, VERTRES);
    lx = GetDeviceCaps(dc, LOGPIXELSX);
    ly = GetDeviceCaps(dc, LOGPIXELSY);
    p.cyLine = tm.tmHeight + tm.tmExternalLeading;
    p.cxSpace = LOWORD(GetTextExtent(dc, " ", 1));
    cxAvg = (tm.tmAveCharWidth + tm.tmMaxCharWidth) / 2;
    p.xLeft = Inches(vrgszPage[2], lx);
    p.chars = (hr - p.xLeft - Inches(vrgszPage[3], lx)) / (tm.tmAveCharWidth ? tm.tmAveCharWidth : 1);
    p.charsHF = hr / (cxAvg ? cxAvg : 1) - p.xLeft / (p.cxSpace ? p.cxSpace : 1)
                - Inches(vrgszPage[3], lx) / (p.cxSpace ? p.cxSpace : 1);
    p.lineTop = Inches(vrgszPage[4], ly) / p.cyLine;
    p.lineLimit = (vr / p.cyLine - 1 - 3) - Inches(vrgszPage[5], ly) / p.cyLine;
    p.yHeader = ly / 2 - p.cyLine;
    p.yFooter = vr - p.cyLine - ly / 2;
    p.page = 1;
    {
        FT now;
        GetNow(&now);
        wsprintf(p.start, "%02d:%02d:00", now.tm / 60, now.tm % 60);
    }
    vfAbort = FALSE;
    EnableWindow(vhwndMain, FALSE);
    abortp = MakeProcInstance((FARPROC)FnAbortPrint, vhInst);
    Escape(dc, SETABORTPROC, 0, (LPSTR)abortp, NULL);
    GetWindowText(vhwndMain, title, sizeof title);
    dlgp = MakeProcInstance((FARPROC)FnDlgAbortPrint, vhInst);
    vhDlgPrint = CreateDialog(vhInst, MAKEINTRESOURCE(DLG_PRINTING), vhwndMain, (DLGPROC)dlgp);
    if (Escape(dc, STARTDOC, lstrlen(title), title, NULL) <= 0) {
        EnableWindow(vhwndMain, TRUE);
        if (vhDlgPrint)
            DestroyWindow(vhDlgPrint);
        vhDlgPrint = NULL;
        FreeProcInstance(dlgp);
        FreeProcInstance(abortp);
        DeleteDC(dc);
        if (!vfAbort)
            PrintFailed();
        return;
    }
    {
        /* (Windows 3.1's first day starts a line lower) */
        p.line = p.lineTop + 1;
        HeaderFooter(&p, FALSE);
        for (i = FindDd(from, &f); i < (int)vcdd && vrgdd[i].dt <= to && !vfAbort; i++) {
            /* (a day kept on one page when it fits there) */
            p.emit = FALSE;
            p.lines = 0;
            FormatDay(&p, vrgdd[i].dt);
            if (!p.lines)
                continue;
            if (p.line > p.lineTop + 2 && p.line + p.lines > p.lineLimit)
                NewPage(&p);
            p.emit = TRUE;
            FormatDay(&p, vrgdd[i].dt);
        }
        if (!vfAbort) {
            HeaderFooter(&p, TRUE);
            Escape(dc, NEWFRAME, 0, NULL, NULL);
            Escape(dc, ENDDOC, 0, NULL, NULL);
        }
    }
    EnableWindow(vhwndMain, TRUE);
    if (vhDlgPrint)
        DestroyWindow(vhDlgPrint);
    vhDlgPrint = NULL;
    FreeProcInstance(dlgp);
    FreeProcInstance(abortp);
    DeleteDC(dc);
}

BOOL CALLBACK __export FnPrint(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char t[16];
    WORD a, b;
    (void)l;
    switch (m) {
    case WM_INITDIALOG:
        FmtShortDate(vdtSel, t);
        SetDlgItemText(h, IDD_FROM, t);
        SendDlgItemMessage(h, IDD_FROM, EM_LIMITTEXT, 10, 0);
        SendDlgItemMessage(h, IDD_TO, EM_LIMITTEXT, 10, 0);
        return TRUE;
    case WM_COMMAND:
        if (w == IDOK) {
            if (!GetRange(h, &a, &b))
                return TRUE;
            EndDialog(h, 1);
            DayCommit();
            SaveNotes();
            PrintRange(a, b);
        } else if (w == IDCANCEL)
            EndDialog(h, 0);
        return TRUE;
    }
    return FALSE;
}

void CmdPrint(void)
{
    DoDialog(DLG_PRINT, (FARPROC)FnPrint);
}
