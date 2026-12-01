/*
 * print.c - w16 Cardfile: Print, Print All, Page Setup, Print Setup.
 *
 * Page Setup's defaults are the original's strings 45-50: header "&f",
 * footer "Page &p", margins .75 left and right, 1.00 top and bottom
 * (inches). Header and footer codes (string 51 lists the letters): &f
 * the file name, &p the page number, &d the date, &t the time, &l &c &r
 * align what follows left, centre or right, && an ampersand.
 *
 * UNVERIFIED: the printed layout. No printer output of the original was
 * observed; cards print one under another as on screen (border, index
 * line, double line, text, picture) at the printer's resolution, the
 * page's header and footer centred by default.
 */
#include "cardfile.h"

char g_header[64], g_footer[64];
char g_margin[4][16];                   /* left, right, top, bottom */

void page_defaults(void)
{
    int i;
    LoadString(g_hinst, IDS_DEFHEADER, g_header, sizeof g_header);
    LoadString(g_hinst, IDS_DEFFOOTER, g_footer, sizeof g_footer);
    for (i = 0; i < 4; i++)
        LoadString(g_hinst, IDS_DEFLEFT + i, g_margin[i], sizeof g_margin[i]);
}

/* "1.25" in hundredths of an inch; -1 if not a positive number. Any size
   is taken: 3.1's Page Setup takes 700, 400, 32.8 and 3000 inches (an
   outside audit, M10: w16 counted in an int, refused 400 and 3000 and
   took 700 as 44.64). Past HUNDREDTHS_MAX it stays there. */
#define HUNDREDTHS_MAX  1000000L        /* 10000 inches */

static long hundredths(LPCSTR s)
{
    long v = 0;
    int frac = -1;
    BOOL any = FALSE;
    while (*s == ' ')
        s++;
    for (; *s; s++) {
        if (*s >= '0' && *s <= '9') {
            any = TRUE;
            if (frac < 2) {
                v = v * 10 + (*s - '0');
                if (frac >= 0)
                    frac++;
            }
            if (v > HUNDREDTHS_MAX)
                v = HUNDREDTHS_MAX;
        } else if (*s == '.' && frac < 0) {
            frac = 0;
        } else if (*s != ' ') {
            return -1;
        }
    }
    if (!any)
        return frac < 0 ? 0 : -1;       /* empty: 0 (3.1 takes it); "." not */
    if (frac < 0)
        frac = 0;
    for (; frac < 2; frac++)
        v *= 10;
    return v > HUNDREDTHS_MAX ? HUNDREDTHS_MAX : v;
}

/* a margin in the printer's pixels (dpi per inch), at most limit */
static int margin_px(LPCSTR s, int dpi, int limit)
{
    long h = hundredths(s);
    DWORD v = h < 0 ? 0 : (DWORD)h * (WORD)dpi / 100;   /* (unsigned: __U4D) */
    return v > (DWORD)limit ? limit : (int)v;
}

static HDC printer_dc(void);

/* Do the margins leave room on the printer's page? Observed on 3.1:
   with no printer Page Setup takes 700, 400, 32.8 and 3000 inches; with
   Generic / Text Only it refuses them with string 12, as for "abc" and
   "-1" (Cardfile audit, M10). The rule is taken to be Notepad's (left +
   right less than the page's width, top + bottom less than its height:
   ARCHITECTURE.md 15.1); UNVERIFIED for Cardfile beyond these values. */
static BOOL margins_fit(char m[4][16])
{
    UINT mode = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    HDC dc = printer_dc();
    DWORD w, h;
    SetErrorMode(mode);
    if (!dc)
        return TRUE;
    w = (DWORD)GetDeviceCaps(dc, HORZRES) * 100 / (WORD)GetDeviceCaps(dc, LOGPIXELSX);
    h = (DWORD)GetDeviceCaps(dc, VERTRES) * 100 / (WORD)GetDeviceCaps(dc, LOGPIXELSY);
    DeleteDC(dc);
    return (DWORD)hundredths(m[0]) + hundredths(m[1]) < w &&
           (DWORD)hundredths(m[2]) + hundredths(m[3]) < h;
}

BOOL CALLBACK __export PageDlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    int i;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemText(d, IDC_HEADER, g_header);
        SetDlgItemText(d, IDC_FOOTER, g_footer);
        for (i = 0; i < 4; i++)
            SetDlgItemText(d, IDC_LEFT + i, g_margin[i]);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDOK) {
            char m[4][16];
            for (i = 0; i < 4; i++) {
                GetDlgItemText(d, IDC_LEFT + i, m[i], sizeof m[i]);
                if (hundredths(m[i]) < 0) {
                    msg_box(IDS_BADMARGINS, NULL, MB_OK | MB_ICONEXCLAMATION);
                    SetFocus(GetDlgItem(d, IDC_LEFT + i));
                    return TRUE;
                }
            }
            if (!margins_fit(m)) {
                msg_box(IDS_BADMARGINS, NULL, MB_OK | MB_ICONEXCLAMATION);
                SetFocus(GetDlgItem(d, IDC_LEFT));
                return TRUE;
            }
            GetDlgItemText(d, IDC_HEADER, g_header, sizeof g_header);
            GetDlgItemText(d, IDC_FOOTER, g_footer, sizeof g_footer);
            for (i = 0; i < 4; i++)
                s_cpy(g_margin[i], m[i], sizeof g_margin[i]);
            EndDialog(d, TRUE);
            return TRUE;
        }
        if (wp == IDCANCEL) {
            EndDialog(d, FALSE);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

void dlg_pagesetup(void)
{
    FARPROC p = MakeProcInstance((FARPROC)PageDlgProc, g_hinst);
    DialogBox(g_hinst, MAKEINTRESOURCE(IDD_PAGESETUP), g_frame, (DLGPROC)p);
    FreeProcInstance(p);
}

/* ---- the printer ---- */

static HGLOBAL dev_mode, dev_names;

void print_setup(void)
{
    PRINTDLG pd;
    mem_set(&pd, 0, sizeof pd);
    pd.lStructSize = sizeof pd;
    pd.hwndOwner = g_frame;
    pd.hDevMode = dev_mode;
    pd.hDevNames = dev_names;
    pd.Flags = PD_PRINTSETUP;
    if (PrintDlg(&pd)) {
        dev_mode = pd.hDevMode;
        dev_names = pd.hDevNames;
    }
}

/* The printer Print Setup chose, else the default one. PD_RETURNDEFAULT
   wants hDevMode and hDevNames NULL (SDK, PRINTDLG): passing the ones
   kept from Print Setup or the last print made the next print fail (an
   outside audit, H7). */
static HDC printer_dc(void)
{
    PRINTDLG pd;
    if (dev_names) {
        DEVNAMES FAR *dn = (DEVNAMES FAR *)GlobalLock(dev_names);
        LPSTR base = (LPSTR)dn;
        HDC dc;
        if (!dn)
            return NULL;
        dc = CreateDC(base + dn->wDriverOffset, base + dn->wDeviceOffset,
                      base + dn->wOutputOffset, dev_mode ? GlobalLock(dev_mode) : NULL);
        if (dev_mode)
            GlobalUnlock(dev_mode);
        GlobalUnlock(dev_names);
        return dc;
    }
    mem_set(&pd, 0, sizeof pd);
    pd.lStructSize = sizeof pd;
    pd.hwndOwner = g_frame;
    pd.Flags = PD_RETURNDC | PD_RETURNDEFAULT;
    if (!PrintDlg(&pd))
        return NULL;
    if (pd.hDevMode)
        GlobalFree(pd.hDevMode);
    if (pd.hDevNames)
        GlobalFree(pd.hDevNames);
    return pd.hDC;
}

static BOOL user_abort;
static HWND abort_dlg;

BOOL CALLBACK __export AbortDlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg == WM_INITDIALOG) {
        SetDlgItemText(d, IDC_PRINTFILE, g_path[0] ? base_name(g_path) : load_str(IDS_UNTITLED));
        return TRUE;
    }
    if (msg == WM_COMMAND && wp == IDCANCEL) {
        user_abort = TRUE;
        return TRUE;
    }
    return FALSE;
}

BOOL CALLBACK __export AbortProc(HDC dc, int err)
{
    MSG m;
    (void)dc;
    (void)err;
    while (!user_abort && PeekMessage(&m, NULL, 0, 0, PM_REMOVE))
        if (!abort_dlg || !IsDialogMessage(abort_dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
    return !user_abort;
}

/* expand the header/footer codes; returns the alignment chosen */
static int expand(LPCSTR in, LPSTR out, int size, int page)
{
    int j = 0, align = 1;               /* 0 left, 1 centre, 2 right */
    char num[12];
    for (; *in && j < size - 1; in++) {
        if (*in != '&') {
            out[j++] = *in;
            continue;
        }
        in++;
        switch (*in) {
        case 'f': case 'F':
            {
                LPCSTR n = g_path[0] ? base_name(g_path) : load_str(IDS_UNTITLED);
                while (*n && j < size - 1)
                    out[j++] = *n++;
            }
            break;
        case 'p': case 'P':
            {
                LPCSTR n = s_utoa(num, page);
                while (*n && j < size - 1)
                    out[j++] = *n++;
            }
            break;
        case 'l': case 'L':
            align = 0;
            break;
        case 'c': case 'C':
            align = 1;
            break;
        case 'r': case 'R':
            align = 2;
            break;
        case 'd': case 'D':
        case 't': case 'T':
            break;                      /* UNVERIFIED: date and time format */
        case '&':
            out[j++] = '&';
            break;
        case 0:
            in--;
            break;
        }
    }
    out[j] = 0;
    return align;
}

static void hf_line(HDC dc, LPCSTR fmt, int y, int left, int right, int page)
{
    char buf[160];
    int align = expand(fmt, buf, sizeof buf, page), w;
    w = LOWORD(GetTextExtent(dc, buf, s_len(buf)));
    TextOut(dc, align == 0 ? left : align == 2 ? right - w : (left + right - w) / 2, y,
            buf, s_len(buf));
}

/* print card i at y; returns its height. The front card's picture is
   g_pic, already loaded: loading it again would make a second object of
   the same name in the document (an outside audit, H9). */
static int print_one(HDC dc, WORD i, int x, int y, int cx, int cy)
{
    int w = 40 * cx + 3, h = 12 * cy + 5;
    HGLOBAL text = NULL;
    WORD cb = 0;
    PICTURE pic, *pp = &pic;
    LPCARD c = card_hdr(i);
    mem_set(&pic, 0, sizeof pic);
    Rectangle(dc, x, y, x + w, y + h);
    MoveTo(dc, x, y + cy + 1);
    LineTo(dc, x + w, y + cy + 1);
    MoveTo(dc, x, y + cy + 3);
    LineTo(dc, x + w, y + cy + 3);
    TextOut(dc, x + 1, y + 1, c->index, s_len(c->index));
    if (i == g_cur) {
        body_text(c, &text, &cb);
        pp = &g_pic;
    } else if (c->where != WHERE_BLANK) {
        body_read(body_file(c), c->fmt, c->pos, &text, &cb, &pic);
    }
    if (text) {
        RECT r;
        LPSTR t = GlobalLock(text);
        SetRect(&r, x + 1, y + cy + 4, x + w - 1, y + h - 1);
        DrawText(dc, t, cb, &r, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
        GlobalUnlock(text);
        GlobalFree(text);
    }
    if (pp->kind == PIC_BITMAP && pp->bmp) {
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP old = SelectObject(mem, pp->bmp);
        StretchBlt(dc, x + 1 + MulDiv(pp->x, cx, g_cx), y + cy + 4 + MulDiv(pp->y, cy, g_cy),
                   MulDiv(pp->cx, cx, g_cx), MulDiv(pp->cy, cy, g_cy), mem, 0, 0, pp->cx,
                   pp->cy, SRCCOPY);
        SelectObject(mem, old);
        DeleteDC(mem);
    }
    else if (pp->kind == PIC_OBJECT) {
        RECT r;
        SetRect(&r, x + 1 + MulDiv(pp->x, cx, g_cx), y + cy + 4 + MulDiv(pp->y, cy, g_cy), 0, 0);
        r.right = r.left + MulDiv(pp->cx, cx, g_cx);
        r.bottom = r.top + MulDiv(pp->cy, cy, g_cy);
        ole_draw(pp, dc, &r);
    }
    pic_free(&pic);
    return h;
}

void print_cards(BOOL all)
{
    HDC dc = printer_dc();
    TEXTMETRIC tm;
    FARPROC ap, dp;
    int ppx, ppy, left, right, top, bottom, y, page = 1, cx, cy;
    WORD i, first, last;
    char doc[40];
    BOOL failed = FALSE;

    if (!dc) {
        msg_box(IDS_CANTPRINT, NULL, MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    user_abort = FALSE;
    dp = MakeProcInstance((FARPROC)AbortDlgProc, g_hinst);
    ap = MakeProcInstance((FARPROC)AbortProc, g_hinst);
    abort_dlg = CreateDialog(g_hinst, MAKEINTRESOURCE(IDD_PRINTING), g_frame, (DLGPROC)dp);
    EnableWindow(g_frame, FALSE);
    Escape(dc, SETABORTPROC, 0, (LPSTR)ap, NULL);
    LoadString(g_hinst, IDS_APPNAME, doc, sizeof doc);
    if (Escape(dc, STARTDOC, s_len(doc), doc, NULL) <= 0) {
        msg_box(IDS_CANTPRINT, NULL, MB_OK | MB_ICONEXCLAMATION);
        goto done;
    }
    SelectObject(dc, GetStockObject(SYSTEM_FIXED_FONT));
    GetTextMetrics(dc, &tm);
    cx = tm.tmAveCharWidth;
    cy = tm.tmHeight + tm.tmExternalLeading;
    ppx = GetDeviceCaps(dc, LOGPIXELSX);
    ppy = GetDeviceCaps(dc, LOGPIXELSY);
    left = margin_px(g_margin[0], ppx, GetDeviceCaps(dc, HORZRES));
    right = GetDeviceCaps(dc, HORZRES) - margin_px(g_margin[1], ppx, GetDeviceCaps(dc, HORZRES));
    top = margin_px(g_margin[2], ppy, GetDeviceCaps(dc, VERTRES));
    bottom = GetDeviceCaps(dc, VERTRES) - margin_px(g_margin[3], ppy, GetDeviceCaps(dc, VERTRES));
    first = all ? 0 : g_cur;
    last = all ? g_ncards - 1 : g_cur;
    y = top;
    hf_line(dc, g_header, top - cy - cy / 2, left, right, page);
    /* A page that failed (NEWFRAME below 0: an error, or Cancel seen
       while it went out) has ended the job in GDI: neither ENDDOC nor
       ABORTDOC follows. Cancel between pages: ABORTDOC. (SDK, NEWFRAME
       and ABORTDOC; an outside audit, M9.) */
    for (i = first; !user_abort && !failed; i++) {
        if (y + 12 * cy + 5 > bottom && y > top) {
            hf_line(dc, g_footer, bottom + cy / 2, left, right, page);
            if (Escape(dc, NEWFRAME, 0, NULL, NULL) < 0) {
                failed = TRUE;
                break;
            }
            page++;
            y = top;
            hf_line(dc, g_header, top - cy - cy / 2, left, right, page);
        }
        y += print_one(dc, i, left, y, cx, cy) + cy;
        if (i == last)
            break;
    }
    if (!failed) {
        hf_line(dc, g_footer, bottom + cy / 2, left, right, page);
        if (user_abort)
            Escape(dc, ABORTDOC, 0, NULL, NULL);
        else if (Escape(dc, NEWFRAME, 0, NULL, NULL) >= 0)
            Escape(dc, ENDDOC, 0, NULL, NULL);
    }
done:
    EnableWindow(g_frame, TRUE);
    DestroyWindow(abort_dlg);
    abort_dlg = NULL;
    FreeProcInstance(dp);
    FreeProcInstance(ap);
    DeleteDC(dc);
}
