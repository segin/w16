/*
 * print.c - w16 Notepad: Print, Page Setup, Print Setup.
 *
 * Observed on Windows 3.1 (no printer installed in the reference copy):
 *   - Print is grayed while WIN.INI [windows] device= names no printer.
 *   - Print Setup is COMMDLG's PrintDlg(PD_PRINTSETUP); with no printer
 *     COMMDLG itself says "No default printer..." under "Print Setup".
 *   - Page Setup is Notepad's own dialog (template 14 of the original,
 *     laid out the same here): Header "&f", Footer "Page &p", margins
 *     .75 .75 1 1 (inches); margins that are not numbers: "The Margin
 *     values are not correct..." (IDS_BADMARGIN). The settings last while
 *     Notepad runs (WIN.INI is not written).
 *   - Header and footer codes (the original's string 42 lists the code
 *     letters "fFpPtTdDcCrRlL"): &f file name, &p page number, &t time,
 *     &d date, &l &c &r left/centre/right alignment of what follows,
 *     && an ampersand.
 * UNVERIFIED (needs a printer driver in a scratch install): the printed
 * page itself (font, where header and footer sit, default alignment), the
 * Printing dialog's text and the /P flow's messages.
 */
#include "notepad.h"
#include <commdlg.h>

#define STR_MAX     64
#define STARTDOC_MAX 31                 /* SDK: a job's name, at most */

static char header[STR_MAX], footer[STR_MAX];
static char margin[4][16];              /* left, right, top, bottom */
static BOOL setup_loaded;

static HGLOBAL dev_mode, dev_names;     /* from Print Setup */

/**
 * @brief Whether margins are in centimetres: WIN.INI [intl] iMeasure=0.
 * @param dec gets [intl] sDecimal's character (default '.')
 * @return TRUE when metric
 */
static BOOL metric(char *dec)
{
    char d[4];
    GetProfileString("intl", "sDecimal", ".", d, sizeof d);
    *dec = d[0] ? d[0] : '.';
    return GetProfileInt("intl", "iMeasure", 1) == 0;
}

static void load_setup(void)
{
    int i;
    char dec;
    if (setup_loaded)
        return;
    setup_loaded = TRUE;
    LoadString(g_hinst, IDS_HEADER, header, sizeof header);
    LoadString(g_hinst, IDS_FOOTER, footer, sizeof footer);
    for (i = 0; i < 4; i++)
        LoadString(g_hinst, IDS_LEFT + i, margin[i], sizeof margin[i]);
    if (metric(&dec)) {
        /* observed on Windows 3.1 (tests/scripts/np/npmetric.txt,
           iMeasure=0 sDecimal=,): the same margins in centimetres, two
           decimals with sDecimal: "1,91" (.75 inch) and "2,54" (1 inch) */
        for (i = 0; i < 4; i++)
            wsprintf(margin[i], i < 2 ? "1%c91" : "2%c54", dec);
    }
}

/* A margin in thousandths of an inch: digits with at most one point
   ('.' or [intl] sDecimal), blanks around them; with [intl] iMeasure=0
   the number is centimetres; -1 if it is not such a number. UNVERIFIED:
   which values the original accepts beyond these (it also checks that the
   margins fit the page), and whether it takes '.' when sDecimal is
   another character. */
static long margin_mils(const char *s)
{
    long in = 0, mils = 0;
    int scale = 100;
    BOOL point = FALSE, digits = FALSE;
    char dec;
    BOOL cm = metric(&dec);
    while (*s == ' ')
        s++;
    for (; *s && *s != ' '; s++) {
        if ((*s == '.' || *s == dec) && !point) {
            point = TRUE;
        } else if (*s >= '0' && *s <= '9') {
            digits = TRUE;
            if (!point) {
                in = in * 10 + (*s - '0');
                if (in > (cm ? 77 : 30))    /* MulDiv needs ints */
                    return -1;
            } else {
                mils += (*s - '0') * scale;
                scale /= 10;
            }
        } else {
            return -1;
        }
    }
    while (*s == ' ')
        s++;
    if (*s || !digits)
        return -1;
    if (cm)
        return ((in * 1000 + mils) * 100 + 127) / 254;  /* cm to inches */
    return in * 1000 + mils;
}

static HDC printer_dc_quiet(void);

/* Margins (as typed: left, right, top, bottom) that leave room on the
   printer's page: on 3.1 with Generic / Text Only (8.5 x 11 inches)
   left + right of 8.5 or more, or top + bottom of 11 or more, give "The
   Margin values are not correct" (8.4 and 10.9 do not), the focus back
   in Left; with no printer anything goes (tests/scripts/np/margins.txt,
   margins0.txt; audit H2, M1: such margins printed blank pages without
   end). */
static BOOL margins_fit(char m[4][16])
{
    HDC dc = printer_dc_quiet();
    long w, h;
    BOOL ok;
    if (!dc)
        return TRUE;
    w = MulDiv(GetDeviceCaps(dc, HORZRES), 1000, GetDeviceCaps(dc, LOGPIXELSX));
    h = MulDiv(GetDeviceCaps(dc, VERTRES), 1000, GetDeviceCaps(dc, LOGPIXELSY));
    DeleteDC(dc);
    ok = margin_mils(m[0]) + margin_mils(m[1]) < w &&
         margin_mils(m[2]) + margin_mils(m[3]) < h;
    return ok;
}

BOOL FAR PASCAL __export PageSetupDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    int i;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemText(dlg, IDC_HEADER, header);
        SetDlgItemText(dlg, IDC_FOOTER, footer);
        for (i = 0; i < 4; i++)
            SetDlgItemText(dlg, IDC_LEFT + i, margin[i]);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDOK) {
            char m[4][16];
            for (i = 0; i < 4; i++) {
                GetDlgItemText(dlg, IDC_LEFT + i, m[i], sizeof m[i]);
                if (margin_mils(m[i]) < 0) {
                    msg_box(dlg, IDS_BADMARGIN, NULL, MB_OK | MB_ICONEXCLAMATION);
                    SetFocus(GetDlgItem(dlg, IDC_LEFT + i));
                    SendDlgItemMessage(dlg, IDC_LEFT + i, EM_SETSEL, 0, MAKELONG(0, 0x7FFF));
                    return TRUE;
                }
            }
            if (!margins_fit(m)) {
                msg_box(dlg, IDS_BADMARGIN, NULL, MB_OK | MB_ICONEXCLAMATION);
                SetFocus(GetDlgItem(dlg, IDC_LEFT));
                SendDlgItemMessage(dlg, IDC_LEFT, EM_SETSEL, 0, MAKELONG(0, 0x7FFF));
                return TRUE;
            }
            GetDlgItemText(dlg, IDC_HEADER, header, sizeof header);
            GetDlgItemText(dlg, IDC_FOOTER, footer, sizeof footer);
            for (i = 0; i < 4; i++)
                s_cpy(margin[i], m[i], sizeof margin[i]);
            EndDialog(dlg, TRUE);
            return TRUE;
        }
        if (wp == IDCANCEL) {
            EndDialog(dlg, FALSE);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

void page_setup(void)
{
    FARPROC p = MakeProcInstance((FARPROC)PageSetupDlgProc, g_hinst);
    load_setup();
    DialogBox(g_hinst, MAKEINTRESOURCE(IDD_PAGESETUP), g_main, (DLGPROC)p);
    FreeProcInstance(p);
}

/* ---- the printer ---- */

/* WIN.INI [windows] device=name,driver,port */
static BOOL default_printer(char *buf, int size, char **name, char **drv, char **port)
{
    char *p;
    if (!GetProfileString("windows", "device", "", buf, size) || !buf[0])
        return FALSE;
    *name = buf;
    for (p = buf; *p && *p != ','; p++)
        ;
    if (!*p)
        return FALSE;
    *p++ = 0;
    *drv = p;
    for (; *p && *p != ','; p++)
        ;
    if (!*p)
        return FALSE;
    *p++ = 0;
    *port = p;
    return TRUE;
}

BOOL can_print(void)
{
    char buf[128], *n, *d, *p;
    if (dev_names)
        return TRUE;
    return default_printer(buf, sizeof buf, &n, &d, &p);
}

static HDC printer_dc(void)
{
    char buf[128], *n, *d, *p;
    if (dev_names) {
        DEVNAMES FAR *dn = (DEVNAMES FAR *)GlobalLock(dev_names);
        LPSTR base = (LPSTR)dn;
        HDC dc;
        if (!dn)                        /* audit M4: as no printer */
            return NULL;
        dc = CreateDC(base + dn->wDriverOffset, base + dn->wDeviceOffset,
                      base + dn->wOutputOffset,
                      dev_mode ? GlobalLock(dev_mode) : NULL);
        if (dev_mode)
            GlobalUnlock(dev_mode);
        GlobalUnlock(dev_names);
        return dc;
    }
    if (!default_printer(buf, sizeof buf, &n, &d, &p))
        return NULL;
    return CreateDC(d, n, p, NULL);
}

/* The printer's DC, with KERNEL's "Cannot find" box kept away (a
   printer whose driver file is missing: 3.1's Notepad shows only its own
   "Cannot print the %% file..."; w16's stopped at a system-modal box
   while CreateDC looked for the driver; Notepad audit 2, beyond its
   findings) */
static HDC printer_dc_quiet(void)
{
    UINT mode = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    HDC dc = printer_dc();
    SetErrorMode(mode);
    return dc;
}

void print_setup(void)
{
    PRINTDLG pd;
    BYTE FAR *z = (BYTE FAR *)&pd;
    unsigned i;
    for (i = 0; i < sizeof pd; i++)
        z[i] = 0;
    pd.lStructSize = sizeof pd;
    pd.hwndOwner = g_main;
    pd.hDevMode = dev_mode;
    pd.hDevNames = dev_names;
    pd.Flags = PD_PRINTSETUP;
    if (PrintDlg(&pd)) {
        dev_mode = pd.hDevMode;
        dev_names = pd.hDevNames;
    } else {
        dev_mode = pd.hDevMode;         /* PrintDlg may have made them */
        dev_names = pd.hDevNames;
    }
}

/* Print Setup's DEVMODE and DEVNAMES, which Notepad owns, freed when it
   ends (KERNEL would free them with the task; Notepad audit 2, L3) */
void print_end(void)
{
    if (dev_mode)
        GlobalFree(dev_mode);
    if (dev_names)
        GlobalFree(dev_names);
    dev_mode = dev_names = NULL;
}

/* ---- printing ---- */

static BOOL aborted;
static HWND abort_dlg;

BOOL FAR PASCAL __export AbortProc(HDC dc, int code)
{
    MSG msg;
    (void)dc;
    (void)code;
    while (!aborted && PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
        if (!abort_dlg || !IsDialogMessage(abort_dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    return !aborted;
}

BOOL FAR PASCAL __export AbortDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemText(dlg, IDC_PRINTFILE, g_file[0] ? s_basename(g_file) : "");
        return TRUE;
    case WM_COMMAND:
        if (wp == IDCANCEL) {
            aborted = TRUE;
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* Expand a header/footer into its left, centre and right parts. */
static void expand_hf(const char *src, int page, char part[3][STR_MAX * 2])
{
    int where = 1, n[3] = { 0, 0, 0 };   /* UNVERIFIED: centred unless told */
    char tmp[80];
    const char FAR *add;
    for (; *src; src++) {
        add = NULL;
        tmp[0] = *src;
        tmp[1] = 0;
        if (*src == '&' && src[1]) {
            src++;
            switch (*src) {
            case 'f': case 'F':
                add = g_file[0] ? s_basename(g_file) : "";
                break;
            case 'p': case 'P': {
                int v = page, k = 0, j;
                char rev[8];
                do {
                    rev[k++] = (char)('0' + v % 10);
                    v /= 10;
                } while (v);
                for (j = 0; j < k; j++)
                    tmp[j] = rev[k - 1 - j];
                tmp[k] = 0;
                add = tmp;
                break;
            }
            case 't': case 'T':
                time_part(tmp);
                add = tmp;
                break;
            case 'd': case 'D':
                date_part(tmp);
                add = tmp;
                break;
            case 'l': case 'L':
                where = 0;
                continue;
            case 'c': case 'C':
                where = 1;
                continue;
            case 'r': case 'R':
                where = 2;
                continue;
            default:                    /* "&&" and unknown codes: the char */
                tmp[0] = *src;
                add = tmp;
                break;
            }
        } else {
            add = tmp;
        }
        s_cpy(part[where] + n[where], add, STR_MAX * 2 - n[where]);
        n[where] = s_len(part[where]);
    }
}

static void print_hf(HDC dc, const char *spec, int page, int y, int left, int right)
{
    char part[3][STR_MAX * 2];
    int i;
    for (i = 0; i < 3; i++)
        part[i][0] = 0;
    expand_hf(spec, page, part);
    for (i = 0; i < 3; i++) {
        int len = s_len(part[i]), w, x;
        if (!len)
            continue;
        w = LOWORD(GetTextExtent(dc, part[i], len));
        x = i == 0 ? left : i == 1 ? (left + right - w) / 2 : right - w;
        TextOut(dc, x, y, part[i], len);
    }
}

/* How many of the `count` characters at `s` fit in `width` pixels, tabs
   expanded as TabbedTextOut draws them (audit M2: measured without the
   tabs, a line with tabs ran past the right margin). The extent of up to
   twice what fits is asked, so its 16 bits do not wrap (and a line of
   32768 characters or more is not a negative count, audit H3). */
#define FIT_WHOLE   128

static WORD fit(HDC dc, LPSTR s, WORD count, int width)
{
    WORD lo = 0, hi = 1, mid;
    if (width <= 0)
        return 0;
    if (count > 0x7FFF)
        count = 0x7FFF;
    /* most lines fit whole: one call (Notepad audit 2, P4: the doubling
       asked about 12 extents a line, 3.1's Notepad about 2). Only for
       lines whose extent cannot pass 16 bits: FIT_WHOLE characters, a
       tab at most 8 widths, so up to 64 pixels a character) */
    if (count <= FIT_WHOLE && LOWORD(GetTabbedTextExtent(dc, s, count, 0, NULL)) <= (WORD)width)
        return count;
    while (hi <= count && LOWORD(GetTabbedTextExtent(dc, s, hi, 0, NULL)) <= (WORD)width) {
        lo = hi;
        if (hi == count)
            return count;
        hi = hi > count / 2 ? count : hi * 2;
    }
    while (hi - lo > 1) {
        mid = lo + (hi - lo) / 2;
        if (LOWORD(GetTabbedTextExtent(dc, s, mid, 0, NULL)) <= (WORD)width)
            lo = mid;
        else
            hi = mid;
    }
    return lo;
}

void print_file(void)
{
    HDC dc;
    WORD len, pos = 0;
    LPSTR text;
    TEXTMETRIC tm;
    int lh, dpx, dpy, left, right, top, bottom, y, page = 1, err = 0;
    FARPROC abortp, dlgp;
    char docname[DOS_PATH + 32], name[DOS_PATH];
    int n;

    load_setup();
    /* the messages name an untitled text "(Untitled)" (observed: "Cannot
       print the (Untitled) file...", Notepad audit 2, L1) */
    if (g_file[0])
        s_cpy(name, g_file, sizeof name);
    else
        LoadString(g_hinst, IDS_UNTITLED, name, sizeof name);
    dc = printer_dc_quiet();
    if (!dc) {
        msg_box(g_main, IDS_CANTPRINT, name, MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    text = edit_text(&len);
    if (!text) {
        DeleteDC(dc);
        msg_box(g_main, IDS_PRINTMEM, NULL, MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    GetTextMetrics(dc, &tm);
    lh = tm.tmHeight + tm.tmExternalLeading;
    dpx = GetDeviceCaps(dc, LOGPIXELSX);
    dpy = GetDeviceCaps(dc, LOGPIXELSY);
    left = MulDiv((int)margin_mils(margin[0]), dpx, 1000);
    right = GetDeviceCaps(dc, HORZRES) - MulDiv((int)margin_mils(margin[1]), dpx, 1000);
    top = MulDiv((int)margin_mils(margin[2]), dpy, 1000);
    bottom = GetDeviceCaps(dc, VERTRES) - MulDiv((int)margin_mils(margin[3]), dpy, 1000);
    /* margins Page Setup took for another printer that leave no line on
       this one's page: the margin message, nothing printed (a page with
       no line would come again without end; UNVERIFIED what 3.1 does) */
    if (right - left <= 0 || top + lh > bottom) {
        DeleteDC(dc);
        mem_free(text);
        msg_box(g_main, IDS_BADMARGIN, NULL, MB_OK | MB_ICONEXCLAMATION);
        return;
    }

    aborted = FALSE;
    EnableWindow(g_main, FALSE);
    dlgp = MakeProcInstance((FARPROC)AbortDlgProc, g_hinst);
    abort_dlg = CreateDialog(g_hinst, MAKEINTRESOURCE(IDD_PRINTING), g_main, (DLGPROC)dlgp);
    abortp = MakeProcInstance((FARPROC)AbortProc, g_hinst);
    Escape(dc, SETABORTPROC, 0, (LPSTR)abortp, NULL);
    /* the job's name, which Print Manager shows: as the window's title,
       "Notepad - PR50.TXT", "Notepad - (Untitled)" (observed with GDI's
       calls logged, REFRUN_GDLOG; L1), at most 31 characters (SDK,
       STARTDOC: the most a name holds; a file named longer than DOS
       keeps it on the command line) */
    n = LoadString(g_hinst, IDS_TITLEPREFIX, docname, sizeof docname);
    if (g_file[0]) {
        s_cpy(docname + n, s_basename(g_file), sizeof docname - n);
        AnsiUpper(docname + n);
    } else {
        LoadString(g_hinst, IDS_UNTITLED, docname + n, sizeof docname - n);
    }
    docname[STARTDOC_MAX] = 0;
    if (Escape(dc, STARTDOC, s_len(docname), docname, NULL) > 0) {
        while (!aborted) {
            print_hf(dc, header, page, top - 2 * lh, left, right);
            for (y = top; y + lh <= bottom && pos < len;) {
                WORD e = pos, n;
                while (e < len && text[e] != '\r' && text[e] != '\n')
                    e++;
                /* UNVERIFIED: a line wider than the margins goes on on
                   the next line */
                n = fit(dc, text + pos, e - pos, right - left);
                if (n == 0 && e > pos)
                    n = 1;
                TabbedTextOut(dc, left, y, text + pos, n, 0, NULL, left);
                y += lh;
                pos += n;
                if (pos == e) {
                    if (pos < len && text[pos] == '\r')
                        pos++;
                    if (pos < len && text[pos] == '\n')
                        pos++;
                }
            }
            print_hf(dc, footer, page, bottom + lh, left, right);
            err = Escape(dc, NEWFRAME, 0, NULL, NULL);
            if (err < 0 || pos >= len)
                break;
            page++;
        }
        /* a failed page ends the job as a cancel does (SDK, EndDoc:
           AbortDoc after an error); GDI's errors it has not shown itself
           (SP_NOTREPORTED, Petzold ch. 15) with the original's strings:
           IDS_PRINTDISK, IDS_PRINTMEM, otherwise IDS_CANTPRINT (audit M3;
           UNVERIFIED on 3.1: a full disk was not tried) */
        /* a page that failed (Cancel included: AbortProc's FALSE makes
           NEWFRAME fail) ended the job in GDI: no ENDDOC or ABORTDOC then
           (SDK, ABORTDOC and STARTDOC; Notepad audit 2, M1); Cancel
           between pages, ABORTDOC */
        if (err >= 0)
            Escape(dc, aborted ? ABORTDOC : ENDDOC, 0, NULL, NULL);
    } else {
        err = SP_ERROR;
    }
    /* the Printing dialog goes before a message (audit L1) */
    EnableWindow(g_main, TRUE);
    DestroyWindow(abort_dlg);
    abort_dlg = NULL;
    if (!aborted && err < 0 && (err & SP_NOTREPORTED)) {
        switch (err) {
        case SP_APPABORT:
        case SP_USERABORT:
            break;
        case SP_OUTOFDISK:
            msg_box(g_main, IDS_PRINTDISK, name, MB_OK | MB_ICONEXCLAMATION);
            break;
        case SP_OUTOFMEMORY:
            msg_box(g_main, IDS_PRINTMEM, NULL, MB_OK | MB_ICONEXCLAMATION);
            break;
        default:
            msg_box(g_main, IDS_CANTPRINT, name, MB_OK | MB_ICONEXCLAMATION);
            break;
        }
    }
    FreeProcInstance(abortp);
    FreeProcInstance(dlgp);
    DeleteDC(dc);
    mem_free(text);
}
