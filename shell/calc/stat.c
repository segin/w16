/*
 * stat.c - w16 Calculator: the Statistics Box.
 *
 * Observed on Windows 3.1 (CA1 statistics probes, SNAP dumps): the
 * modeless dialog "SB" ("Statistics Box", list box 407, RET 411, LOAD 410,
 * CD 404, CAD 405, "n=" 409 and the count 408). Sta opens it (in the
 * scientific view only, not in an error state) and "stat" shows in the
 * calculator. Dat adds the display's text as it is (" 1.50", "FF") and
 * selects it; LOAD makes the selected value the current number; CD
 * deletes the selected entry and selects the last; CAD deletes them all;
 * RET returns to the calculator. Closing the box ends statistics.
 * Ave, Sum and s work on the values (engine.c).
 */
#include <windows.h>
#include "calc.h"
#include "ui.h"

HWND g_statbox;

/* the values, as many as memory and the list box take */
static double vals0[16];
static double *vals = vals0;
static unsigned nvals, maxvals = 16;

static void show_count(void)
{
    char t[8];
    unsigned n = nvals;
    int i = 0, k;
    char d[8];
    do {
        d[i++] = (char)('0' + n % 10);
        n /= 10;
    } while (n);
    for (k = 0; k < i; k++)
        t[k] = d[i - 1 - k];
    t[i] = 0;
    SetDlgItemText(g_statbox, IDD_STATN, t);
}

void ui_stat_add(double v, const char *text)
{
    HWND lb;
    int i;
    if (!g_statbox)
        return;
    if (nvals == maxvals) {
        double *p;
        unsigned k;
        if (maxvals > 0x7FF0u / sizeof(double))
            return;
        p = (double *)ui_alloc(2 * maxvals * sizeof(double));
        if (!p)
            return;
        for (k = 0; k < nvals; k++)
            p[k] = vals[k];
        if (vals != vals0)
            ui_free(vals);
        vals = p;
        maxvals *= 2;
    }
    lb = GetDlgItem(g_statbox, IDD_STATLIST);
    /* the value only once the list has its line (LB_ERR, LB_ERRSPACE) */
    i = (int)SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)(LPCSTR)text);
    if (i < 0)
        return;
    vals[nvals++] = v;
    SendMessage(lb, LB_SETCURSEL, i, 0);
    show_count();
}

int ui_stat_count(void)
{
    return nvals;
}

double ui_stat_get(int i)
{
    return vals[i];
}

BOOL CALLBACK __export StatDlgProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND lb = GetDlgItem(w, IDD_STATLIST);
    int sel, i;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDD_RET:
            SetFocus(g_wnd);
            return TRUE;
        case IDD_LOAD:
            sel = (int)SendMessage(lb, LB_GETCURSEL, 0, 0);
            if (sel >= 0 && (unsigned)sel < nvals) {
                calc_load(vals[sel]);
                ui_update();
            }
            return TRUE;
        case IDD_CD:
            sel = (int)SendMessage(lb, LB_GETCURSEL, 0, 0);
            if (sel >= 0 && (unsigned)sel < nvals) {
                SendMessage(lb, LB_DELETESTRING, sel, 0);
                for (i = sel; (unsigned)i + 1 < nvals; i++)
                    vals[i] = vals[i + 1];
                nvals--;
                if (nvals)
                    SendMessage(lb, LB_SETCURSEL, nvals - 1, 0);
                show_count();
            }
            return TRUE;
        case IDD_CAD:
            SendMessage(lb, LB_RESETCONTENT, 0, 0);
            nvals = 0;
            show_count();
            return TRUE;
        case IDCANCEL:
            stat_close();
            return TRUE;
        }
        break;
    case WM_CLOSE:
        stat_close();
        return TRUE;
    }
    return FALSE;
}

static FARPROC stat_proc;

void stat_open(void)
{
    if (g_statbox) {
        SetFocus(g_statbox);
        return;
    }
    if (!stat_proc)
        stat_proc = MakeProcInstance((FARPROC)StatDlgProc, g_hinst);
    /* no owner (observed: the box sits at its template position on the
       screen, not relative to Calculator) */
    g_statbox = CreateDialog(g_hinst, "SB", NULL, (DLGPROC)stat_proc);
    if (!g_statbox)
        return;
    nvals = 0;
    show_count();
    g.stat = 1;
    SetDlgItemText(g_wnd, IDD_STATTEXT, "stat");
    ShowWindow(g_statbox, SW_SHOWNORMAL);
}

/* Calculator's window is going: the box and the thunk go too */
void stat_end(void)
{
    if (g_statbox) {
        DestroyWindow(g_statbox);
        g_statbox = NULL;
    }
    if (stat_proc) {
        FreeProcInstance(stat_proc);
        stat_proc = NULL;
    }
}

void stat_close(void)
{
    if (!g_statbox)
        return;
    DestroyWindow(g_statbox);
    g_statbox = NULL;
    g.stat = 0;
    nvals = 0;
    SetDlgItemText(g_wnd, IDD_STATTEXT, "");
    SetFocus(g_wnd);
}
