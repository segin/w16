/**
 * @file main.c
 * @brief w16 Print Manager: the window, its menus, the list of queues and
 * jobs, the settings (WIN.INI [spooler]) and the main loop, which prints
 * while there is nothing else to do.
 *
 * As Windows 3.1's PRINTMAN.EXE, observed (tests/scripts/printman,
 * tests/scripts/input/printman.txt): the class "PrintManager", which GDI
 * and other programs may look for; three buttons and a line about what is
 * selected; a printer's line, its jobs under it, a blank line; the
 * selection moved with the arrows, Home and End (a queue's first and last
 * job), Page Up and Down; a waiting job moved in its queue with the mouse
 * or Ctrl and the arrows, a frame showing where to until the button or
 * Ctrl is let go. Line heights and places are those of 3.1 with its 8 point
 * font, in proportion for another.
 */
#include "printman.h"

extern void FAR PASCAL DOS3Call(void);          /* KERNEL.102, registers */

HINSTANCE inst;
HWND wnd;
static HWND buttons[3], status;
static HACCEL accel;
static HFONT font, bold;
static int rowcy, bcx, bcy, top;        /* a line, a button, where the list starts */
static int cxClient, cyClient;

static int selq;                        /* the queue selected */
static JOB *selj;                       /* its job, NULL: the printer's line */
static int first;                       /* the first line shown */
static JOB *movej;                      /* the job being moved (with selq), NULL none */
static int moveto;                      /* where to: its place in the queue */
static BOOL bymouse, armed;             /* the mouse moves it; the button is down on it */
static int downy;

/* settings */
static int priority = IDM_MEDIUM, alerts = IDM_FLASH;
static BOOL show_time = TRUE, show_size = TRUE, net_update = TRUE, net_direct = TRUE;
static BOOL network;

static BOOL active;                     /* one of our windows is */
static int boxes;                       /* message boxes up */
static UINT help_msg;                   /* "ShellHelp"'s */
static const char s_sec[] = "spooler", s_help[] = "PRINTMAN.HLP";
static char title[40];

#define LINEOFF     0               /* a line's text below its top */
#define WM_ALERT    (WM_USER + 0x500)   /* ask a driver's message now */
#define TIMER_FLASH 1
#define TIMER_PRINT 2                   /* printing goes on under a box */

/* ---- texts ---- */

/** @brief Loads string id with %1 to %4 replaced. */
static void text(char *d, int size, int id, LPCSTR a1, LPCSTR a2, LPCSTR a3)
{
    char f[256];
    int i, n = 0;
    LoadString(inst, id, f, sizeof f);
    for (i = 0; f[i] && n < size - 1; i++) {
        if (f[i] == '%' && f[i + 1] >= '1' && f[i + 1] <= '3') {
            LPCSTR a = f[++i] == '1' ? a1 : f[i] == '2' ? a2 : a3;
            while (a && *a && n < size - 1)
                d[n++] = *a++;
        } else
            d[n++] = f[i];
    }
    d[n] = 0;
}

/** @brief A queue's state in words. */
static void state_text(const QUEUE *q, char *d, int size)
{
    LoadString(inst, IDS_STATE + q->state, d, size);
}

/** @brief The time and date as a job shows them ("9:53 PM 3/4/1993"), in
 * WIN.INI's [intl] order and signs. */
void now_text(char *d)
{
    WORD cxr = 0, dxr = 0, year = 0;
    char sd[4], st[4], ap[8], t[16];
    int h, m, order;
    _asm {
        mov ah, 2Ch
        call DOS3Call
        mov cxr, cx
        mov ah, 2Ah
        call DOS3Call
        mov year, cx
        mov dxr, dx
    }
    h = HIBYTE(cxr);
    m = LOBYTE(cxr);
    GetProfileString("intl", "sDate", "/", sd, sizeof sd);
    GetProfileString("intl", "sTime", ":", st, sizeof st);
    order = GetProfileInt("intl", "iDate", 0);
    ap[0] = 0;
    if (!GetProfileInt("intl", "iTime", 0)) {
        ap[0] = ' ';
        GetProfileString("intl", h < 12 ? "s1159" : "s2359", h < 12 ? "AM" : "PM", ap + 1, sizeof ap - 1);
        h = h % 12 ? h % 12 : 12;
    }
    wsprintf(t, GetProfileInt("intl", "iTLZero", 0) ? "%02d%s%02d" : "%d%s%02d", h, (LPSTR)st, m);
    m = HIBYTE(dxr);
    h = LOBYTE(dxr);
    if (order == 1)
        wsprintf(d, "%s%s %d%s%d%s%d", (LPSTR)t, (LPSTR)ap, h, (LPSTR)sd, m, (LPSTR)sd, year);
    else if (order == 2)
        wsprintf(d, "%s%s %d%s%d%s%d", (LPSTR)t, (LPSTR)ap, year, (LPSTR)sd, m, (LPSTR)sd, h);
    else
        wsprintf(d, "%s%s %d%s%d%s%d", (LPSTR)t, (LPSTR)ap, m, (LPSTR)sd, h, (LPSTR)sd, year);
}

/* ---- the list's lines ---- */

/** @brief The lines before queue i's. */
static int line_of(int i)
{
    int k, n = 0;
    for (k = 0; k < i; k++)
        n += queues[k].njobs + 2;
    return n;
}

/** @brief All lines. */
static int lines(void)
{
    return nqueues ? line_of(nqueues) - 1 : 0;
}

/** @brief A job's place in its queue, from 0. */
static int place(const QUEUE *q, const JOB *j)
{
    const JOB *k;
    int n = 0;
    for (k = q->jobs; k && k != j; k = k->next)
        n++;
    return n;
}

/** @brief The job at a place, NULL past the end. */
static JOB *job_at(const QUEUE *q, int n)
{
    JOB *j = q->jobs;
    while (j && n--)
        j = j->next;
    return j;
}

/** @brief The selection's line. */
static int sel_line(void)
{
    return line_of(selq) + (selj ? 1 + place(&queues[selq], selj) : 0);
}

/** @brief What is on a line. @return FALSE for a blank one or none */
static BOOL at_line(int n, int *q, JOB **j)
{
    int i;
    for (i = 0; i < nqueues; i++) {
        if (n <= queues[i].njobs) {
            *q = i;
            *j = n ? job_at(&queues[i], n - 1) : NULL;
            return n >= 0;
        }
        n -= queues[i].njobs + 2;
        if (n < 0)
            return FALSE;
    }
    return FALSE;
}

/** @brief The whole lines the list shows. */
static int shown(void)
{
    int n = (cyClient - top) / rowcy;
    return n < 1 ? 1 : n;
}

/** @brief A line's rectangle. */
static void line_rect(int n, RECT *r)
{
    SetRect(r, 0, top + (n - first) * rowcy, cxClient, top + (n - first + 1) * rowcy);
}

/** @brief The scroll bar as the lines want it; the list never past its end. */
static void set_scroll(void)
{
    int max = lines() - shown();
    if (max < 0)
        max = 0;
    if (first > max)
        first = max;
    SetScrollRange(wnd, SB_VERT, 0, max, FALSE);
    SetScrollPos(wnd, SB_VERT, first, TRUE);
}

/** @brief The list and the line above painted again. */
static void repaint(void)
{
    RECT r;
    SetRect(&r, 0, top, cxClient, cyClient);
    InvalidateRect(wnd, &r, TRUE);
}

/** @brief The line about the selection, and which buttons are for it. */
static void show_status(void)
{
    char s[200], t[200], st[40];
    QUEUE *q;
    if (!status)
        return;
    if (!nqueues) {
        SetWindowText(status, "");
        EnableWindow(buttons[0], FALSE);
        EnableWindow(buttons[1], FALSE);
        EnableWindow(buttons[2], FALSE);
        return;
    }
    q = &queues[selq];
    if (selj)
        text(s, sizeof s, selj == q->jobs ? IDS_CURRENT : IDS_WAITING, selj->title, q->name, q->port);
    else {
        state_text(q, st, sizeof st);
        text(s, sizeof s, IDS_PRINTERIS, q->name, q->port, st);
    }
    GetWindowText(status, t, sizeof t);
    if (lstrcmp(s, t))
        SetWindowText(status, s);
    if (IsWindowEnabled(buttons[2]) != (selj != NULL)) {
        EnableWindow(buttons[0], !selj);
        EnableWindow(buttons[1], !selj);
        EnableWindow(buttons[2], selj != NULL);
    } else if (!selj && !IsWindowEnabled(buttons[0])) {
        EnableWindow(buttons[0], TRUE);
        EnableWindow(buttons[1], TRUE);
    }
}

/**
 * @brief The queues have changed: the selection kept where it still can be
 * (a job gone: the one that took its place, else the printer's line), all
 * shown again.
 * @param q the queue whose state alone changed, NULL any
 */
void show_queue(QUEUE *q)
{
    static int lastplace;
    JOB *j;
    (void)q;
    if (selj) {
        for (j = queues[selq].jobs; j && j != selj; j = j->next)
            ;
        if (!j)
            selj = job_at(&queues[selq], lastplace);
    }
    lastplace = selj ? place(&queues[selq], selj) : 0;
    if (movej) {                        /* what is moved must still wait */
        for (j = queues[selq].jobs; j && j != movej; j = j->next)
            ;
        if (!j || j == queues[selq].jobs || moveto >= queues[selq].njobs) {
            movej = NULL;
            if (bymouse)
                ReleaseCapture();
        }
    }
    set_scroll();
    show_status();
    repaint();
}

/** @brief Selects a line's queue or job and scrolls it into view. */
static void select(int q, JOB *j)
{
    int n;
    RECT r;
    if (q == selq && j == selj)
        return;
    line_rect(sel_line(), &r);
    InvalidateRect(wnd, &r, TRUE);
    selq = q;
    selj = j;
    n = sel_line();
    if (n < first || n >= first + shown()) {
        first = n < first ? n : n - shown() + 1;
        set_scroll();
        repaint();
    }
    line_rect(n, &r);
    InvalidateRect(wnd, &r, TRUE);
    show_queue(NULL);
}

/* ---- painting ---- */

/** @brief The mark of the paused queue: a ring with two bars (w16's own). */
static void pause_mark(HDC hdc, int x, int y)
{
    HBRUSH b = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Ellipse(hdc, x, y, x + 12, y + 12);
    SelectObject(hdc, b);
    MoveTo(hdc, x + 4, y + 3);
    LineTo(hdc, x + 4, y + 9);
    MoveTo(hdc, x + 7, y + 3);
    LineTo(hdc, x + 7, y + 9);
}

/** @brief The mark of a printing queue and of its first job: a small
 * printer (w16's own). */
static void print_mark(HDC hdc, int x, int y)
{
    HBRUSH b = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, x + 2, y, x + 10, y + 5);
    Rectangle(hdc, x, y + 4, x + 12, y + 9);
    Rectangle(hdc, x + 2, y + 7, x + 10, y + 12);
    SelectObject(hdc, b);
    MoveTo(hdc, x + 8, y + 6);
    LineTo(hdc, x + 10, y + 6);
}

/** @brief One line of the list. */
static void paint_line(HDC hdc, int n)
{
    RECT r;
    char s[200], st[40];
    int i;
    JOB *j;
    QUEUE *q;
    BOOL sel;
    HPEN pen;
    COLORREF fg;
    line_rect(n, &r);
    if (!at_line(n, &i, &j)) {
        SetBkColor(hdc, GetSysColor(COLOR_WINDOW));
        ExtTextOut(hdc, 0, 0, ETO_OPAQUE, &r, "", 0, NULL);
        return;
    }
    q = &queues[i];
    sel = i == selq && j == selj;
    fg = GetSysColor(sel ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT);
    SetTextColor(hdc, fg);
    SetBkColor(hdc, GetSysColor(sel ? COLOR_HIGHLIGHT : COLOR_WINDOW));
    pen = SelectObject(hdc, CreatePen(PS_SOLID, 1, fg));
    if (!j) {
        state_text(q, st, sizeof st);
        text(s, sizeof s, IDS_HEADER, q->name, q->port, st);
        ExtTextOut(hdc, 24 * rowcy / 16, r.top + LINEOFF, ETO_OPAQUE, &r, s, lstrlen(s), NULL);
        if (q->state == Q_PAUSED)
            pause_mark(hdc, 3, r.top + LINEOFF);
        else if (q->state == Q_PRINTING || q->state == Q_ALERT)
            print_mark(hdc, 3, r.top + LINEOFF);
    } else {
        ExtTextOut(hdc, 48 * rowcy / 16, r.top + LINEOFF, ETO_OPAQUE, &r, j->title, lstrlen(j->title), NULL);
        if (j == q->jobs)
            print_mark(hdc, 27 * rowcy / 16, r.top + LINEOFF);
        else {
            wsprintf(s, "%d", place(q, j) + 1);
            TextOut(hdc, 27 * rowcy / 16, r.top + LINEOFF, s, lstrlen(s));
        }
        if (show_size) {
            DWORD size = job_size(j);
            DWORD k = (size + 1023) / 1024;
            if (j == q->jobs) {
                DWORD p = size ? j->done / (size / 100 ? size / 100 : 1) : 0;
                wsprintf(s, "%ld%% of %ldK", p > 100 ? 100L : p, k);
            } else
                wsprintf(s, "%ldK", k);
            SetTextAlign(hdc, TA_RIGHT);
            TextOut(hdc, 360 * rowcy / 16, r.top + LINEOFF, s, lstrlen(s));
            SetTextAlign(hdc, TA_LEFT);
        }
        if (show_time)
            TextOut(hdc, 372 * rowcy / 16, r.top + LINEOFF, j->when, lstrlen(j->when));
    }
    DeleteObject(SelectObject(hdc, pen));
}

/** @brief The frame where the job moved would go. */
static void frame(void)
{
    HDC hdc;
    RECT r;
    if (!movej || moveto == place(&queues[selq], movej))
        return;                         /* (none where the job is) */
    line_rect(line_of(selq) + 1 + moveto, &r);
    hdc = GetDC(wnd);
    IntersectClipRect(hdc, 0, top, cxClient, cyClient);
    DrawFocusRect(hdc, &r);
    ReleaseDC(wnd, hdc);
}

/** @brief WM_PAINT. */
static void paint(void)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(wnd, &ps);
    HFONT old = SelectObject(hdc, font);
    HBRUSH b;
    RECT r;
    int n, last;
    if (ps.rcPaint.bottom > top) {
        n = first + (ps.rcPaint.top > top ? (ps.rcPaint.top - top) / rowcy : 0);
        last = first + (ps.rcPaint.bottom - top - 1) / rowcy;
        for (; n <= last; n++)
            if (n < lines())
                paint_line(hdc, n);
    }
    if (movej && moveto != place(&queues[selq], movej)) {
        line_rect(line_of(selq) + 1 + moveto, &r);
        DrawFocusRect(hdc, &r);
    }
    SelectObject(hdc, old);
    /* the ground between the buttons and the line below them */
    b = CreateSolidBrush(GetSysColor(COLOR_WINDOWFRAME));
    SetRect(&r, 0, top - 2, cxClient, top - 1);
    FillRect(hdc, &r, b);
    DeleteObject(b);
    EndPaint(wnd, &ps);
}

/* ---- boxes ---- */

/** @brief A message box; printing goes on under it. */
static int box(HWND owner, LPCSTR s, LPCSTR cap, UINT flags)
{
    int r;
    if (!boxes++)
        SetTimer(wnd, TIMER_PRINT, 100, NULL);
    r = MessageBox(owner, s, cap, flags);
    if (!--boxes)
        KillTimer(wnd, TIMER_PRINT);
    return r;
}

/** @brief Gives up a move that has not ended. */
static void cancel_move(void)
{
    if (!movej)
        return;
    frame();
    movej = NULL;
    armed = FALSE;
    if (bymouse)
        ReleaseCapture();
}

/** @brief Something is wrong with a queue's port or files: told whatever the
 * alert setting says (as 3.1's); Cancel stalls the queue. */
void trouble(QUEUE *q, int id)
{
    char s[256];
    text(s, sizeof s, id, q->port, q->name, NULL);
    q->asked = TRUE;
    if (box(wnd, s, title, MB_RETRYCANCEL | MB_ICONSTOP) != IDRETRY && q->jobs)
        q->state = Q_STALLED;
    q->since = GetTickCount();
    q->asked = FALSE;
    show_queue(q);
}

/** @brief Asks the driver's messages that wait. */
static void ask_alerts(void)
{
    int i;
    KillTimer(wnd, TIMER_FLASH);
    for (i = 0; i < nqueues; i++) {
        QUEUE *q = &queues[i];
        if (q->state == Q_ALERT && !q->asked) {
            int r;
            q->asked = TRUE;
            r = box(wnd, q->message, q->port, MB_OKCANCEL);
            q->asked = FALSE;
            queue_alert_answer(q, r == IDOK);
        }
    }
}

/** @brief A driver's message has come up in a job: asked at once when Print
 * Manager is in front or always to alert, passed over (Ignore) or kept until
 * it is activated, its title flashing (Flash). */
void driver_message(QUEUE *q)
{
    if (!active && alerts == IDM_IGNORE) {
        LocalFree((HLOCAL)q->message);
        q->message = NULL;
        return;
    }
    q->state = Q_ALERT;
    if (active || alerts == IDM_ALWAYS)
        PostMessage(wnd, WM_ALERT, 0, 0);
    else
        SetTimer(wnd, TIMER_FLASH, 500, NULL);
}

/** @brief Every program told how many jobs are left. */
void spooler_status(void)
{
    SendMessage((HWND)-1, WM_SPOOLERSTATUS, 0, MAKELONG(jobs_left(), 0));
}

/* ---- settings ---- */

/** @brief A yes or no of WIN.INI [spooler]. */
static BOOL yes(LPCSTR key, BOOL def)
{
    char s[8];
    GetProfileString(s_sec, key, def ? "yes" : "no", s, sizeof s);
    return s[0] != 'n' && s[0] != 'N';
}

/** @brief Writes one. */
static void put_yes(LPCSTR key, BOOL v)
{
    WriteProfileString(s_sec, key, v ? "yes" : "no");
}

/** @brief Reads the settings. */
static void load_settings(void)
{
    char s[12];
    GetProfileString(s_sec, "priority", "medium", s, sizeof s);
    priority = !lstrcmpi(s, "low") ? IDM_LOW : !lstrcmpi(s, "high") ? IDM_HIGH : IDM_MEDIUM;
    GetProfileString(s_sec, "inactivealert", "flash", s, sizeof s);
    alerts = !lstrcmpi(s, "always") ? IDM_ALWAYS : !lstrcmpi(s, "ignore") ? IDM_IGNORE : IDM_FLASH;
    show_time = yes("DisplayTime", TRUE);
    show_size = yes("DisplaySize", TRUE);
    net_update = yes("netupdate", TRUE);
    net_direct = yes("netspool", TRUE);
}

/** @brief The window's place, kept as "x y cx cy" when it closes. */
static void save_place(void)
{
    char s[40];
    RECT r;
    if (IsIconic(wnd) || IsZoomed(wnd))
        return;
    GetWindowRect(wnd, &r);
    wsprintf(s, "%d %d %d %d", r.left, r.top, r.right - r.left, r.bottom - r.top);
    WriteProfileString(s_sec, "window", s);
}

/** @brief The next number of a string. */
static BOOL number(LPSTR *p, int *v)
{
    BOOL neg = FALSE, any = FALSE;
    while (**p == ' ')
        (*p)++;
    if (**p == '-')
        neg = TRUE, (*p)++;
    for (*v = 0; **p >= '0' && **p <= '9'; (*p)++, any = TRUE)
        *v = *v * 10 + (**p - '0');
    if (neg)
        *v = -*v;
    return any;
}

/** @brief Network Settings (only with a network). */
BOOL FAR PASCAL __export NetOptionsDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        CheckDlgButton(dlg, IDC_NETUPDATE, net_update);
        CheckDlgButton(dlg, IDC_NETDIRECT, net_direct);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDOK) {
            net_update = IsDlgButtonChecked(dlg, IDC_NETUPDATE) != 0;
            net_direct = IsDlgButtonChecked(dlg, IDC_NETDIRECT) != 0;
            put_yes("netupdate", net_update);
            put_yes("netspool", net_direct);
        }
        if (wp == IDOK || wp == IDCANCEL)
            EndDialog(dlg, wp);
        return TRUE;
    }
    return FALSE;
}

/* ---- commands ---- */

/** @brief The network driver's functions (USER, by name). */
static FARPROC net_fn(LPCSTR name)
{
    return GetProcAddress(GetModuleHandle("USER"), name);
}

/** @brief The network driver's view of a queue; NULL lets the user name one. */
static void net_queue(LPSTR port)
{
    typedef WORD (FAR PASCAL *VIEW)(HWND, LPSTR);
    typedef WORD (FAR PASCAL *GETCON)(LPSTR, LPSTR, UINT FAR *);
    char name[130], s[200];
    UINT n = sizeof name;
    VIEW view = (VIEW)net_fn("WNETVIEWQUEUEDIALOG");
    GETCON con = (GETCON)net_fn("WNETGETCONNECTION");
    name[0] = 0;
    if (port && (!con || con(port, name, &n)))
        name[0] = 0;
    if (port && !name[0] || !view || view(wnd, port ? name : NULL) == 1) {
        text(s, sizeof s, IDS_NETNONE, port ? port : "", NULL, NULL);
        box(wnd, s, title, MB_OK | MB_ICONINFORMATION);
    }
}

/** @brief Printer Setup: Control Panel's Printers, asked of MAIN.CPL by the
 * messages 3.1's sends it (1, 100 with 1 and 1, 7); then the printers read
 * again if nothing waits. */
static void printer_setup(void)
{
    typedef LONG (FAR PASCAL *APPLET)(HWND, UINT, LPARAM, LPARAM);
    HINSTANCE h;
    UINT old = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    APPLET cpl;
    char s[120];
    SetCursor(LoadCursor(NULL, IDC_WAIT));
    h = LoadLibrary("main.cpl");
    SetErrorMode(old);
    cpl = h >= HINSTANCE_ERROR ? (APPLET)GetProcAddress(h, "CplApplet") : NULL;
    SetCursor(LoadCursor(NULL, IDC_ARROW));
    if (cpl) {
        if (!boxes++)
            SetTimer(wnd, TIMER_PRINT, 100, NULL);
        cpl(NULL, 1, 0, 0);
        cpl(wnd, 100, 1, 1);
        cpl(NULL, 7, 0, 0);
        if (!--boxes)
            KillTimer(wnd, TIMER_PRINT);
    } else {
        LoadString(inst, IDS_NOMAINCPL, s, sizeof s);
        box(wnd, s, title, MB_OK | MB_ICONEXCLAMATION);
    }
    if (h >= HINSTANCE_ERROR)
        FreeLibrary(h);
    if (!jobs_left()) {
        GetSpoolJob(31, 0);             /* (CP_REINIT) */
        queues_load();
        selq = first = 0;
        selj = NULL;
        show_queue(NULL);
    }
}

/** @brief Deletes the job selected, if the user means it. */
static void delete_job(void)
{
    char s[120];
    JOB *j = selj, *k;
    if (!j)
        return;
    cancel_move();
    text(s, sizeof s, IDS_QUITDOC, j->title, NULL, NULL);
    if (box(wnd, s, title, MB_OKCANCEL | MB_ICONEXCLAMATION) == IDCANCEL)
        return;
    for (k = queues[selq].jobs; k && k != j; k = k->next)
        ;                               /* (it may have been printed meanwhile) */
    if (k) {
        job_drop(&queues[selq], j);
        show_queue(NULL);
    }
}

/** @brief May Print Manager go? Asks when jobs wait. */
static BOOL may_close(BOOL session)
{
    char s[120];
    if (!jobs_left())
        return TRUE;
    LoadString(inst, IDS_CLOSING, s, sizeof s);
    return box(wnd, s, title, MB_OKCANCEL | MB_ICONEXCLAMATION | (session ? MB_SYSTEMMODAL : 0)) == IDOK;
}

/** @brief The settings' check marks, and what there is without a network. */
static void init_menu(HMENU m)
{
    int i;
    static const int net[] = { IDM_REFRESH, IDM_NETQUEUE, IDM_OTHERQUEUE, IDM_NETSETTINGS, IDM_CONNECT };
    for (i = IDM_HIGH; i <= IDM_LOW; i++)
        CheckMenuItem(m, i, i == priority ? MF_CHECKED : MF_UNCHECKED);
    for (i = IDM_ALWAYS; i <= IDM_IGNORE; i++)
        CheckMenuItem(m, i, i == alerts ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_TIME, show_time ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_SIZE, show_size ? MF_CHECKED : MF_UNCHECKED);
    for (i = 0; i < 5; i++)
        EnableMenuItem(m, net[i], network ? MF_ENABLED : MF_GRAYED);
}

/** @brief A command of the menus, the buttons or the keys. */
static void command(int id)
{
    QUEUE *q = &queues[selq];
    switch (id) {
    case IDC_PAUSE:
        if (nqueues && !selj) {
            if (q->state != Q_ALERT)
                q->state = Q_PAUSED;
            show_queue(q);
        }
        SetFocus(wnd);
        break;
    case IDC_RESUME:
        if (nqueues && !selj) {
            if (q->state == Q_PAUSED || q->state == Q_STALLED) {
                q->state = q->jobs ? Q_PRINTING : Q_IDLE;
                q->since = GetTickCount();
            }
            show_queue(q);
        }
        SetFocus(wnd);
        break;
    case IDC_DELETE:
        delete_job();
        SetFocus(wnd);
        break;
    case IDM_HIGH:
    case IDM_MEDIUM:
    case IDM_LOW:
        priority = id;
        WriteProfileString(s_sec, "priority", id == IDM_HIGH ? "high" : id == IDM_LOW ? "low" : "medium");
        break;
    case IDM_ALWAYS:
    case IDM_FLASH:
    case IDM_IGNORE:
        alerts = id;
        WriteProfileString(s_sec, "inactivealert", id == IDM_ALWAYS ? "always" : id == IDM_FLASH ? "flash" : "ignore");
        break;
    case IDM_TIME:
        show_time = !show_time;
        put_yes("DisplayTime", show_time);
        repaint();
        break;
    case IDM_SIZE:
        show_size = !show_size;
        put_yes("DisplaySize", show_size);
        repaint();
        break;
    case IDM_REFRESH:
        show_queue(NULL);
        break;
    case IDM_NETQUEUE:
        if (nqueues)
            net_queue(q->port);
        break;
    case IDM_OTHERQUEUE:
        net_queue(NULL);
        break;
    case IDM_NETSETTINGS: {
        FARPROC p = MakeProcInstance((FARPROC)NetOptionsDlg, inst);
        DialogBox(inst, MAKEINTRESOURCE(IDD_NETOPTIONS), wnd, (DLGPROC)p);
        FreeProcInstance(p);
        break;
    }
    case IDM_CONNECT: {
        typedef WORD (FAR PASCAL *CONDLG)(HWND, WORD);
        CONDLG f = (CONDLG)net_fn("WNETCONNECTIONDIALOG");
        if (f)
            f(wnd, 2);                  /* (WNTYPE_PRINTER) */
        break;
    }
    case IDM_SETUP:
        printer_setup();
        break;
    case IDM_CONTENTS:
        WinHelp(wnd, s_help, HELP_INDEX, 0);
        break;
    case IDM_SEARCH:
        WinHelp(wnd, s_help, HELP_PARTIALKEY, (DWORD)(LPSTR)"");
        break;
    case IDM_USEHELP:
        WinHelp(wnd, s_help, HELP_HELPONHELP, 0);
        break;
    case IDM_ABOUT: {
        char t[40];
        text(t, sizeof t, IDS_TITLE, NULL, NULL, NULL);
        ShellAbout(wnd, t, "", LoadIcon(inst, MAKEINTRESOURCE(IDI_PRINTMAN)));
        break;
    }
    case IDM_EXIT:
        PostMessage(wnd, WM_CLOSE, 0, 0);
        break;
    }
}

/* ---- moving the selection and the jobs ---- */

/** @brief Moves the job over by the frame to its place. */
static void drop(void)
{
    QUEUE *q = &queues[selq];
    JOB *j = movej, **pp;
    int n = moveto;
    frame();
    movej = NULL;
    if (!j)
        return;
    for (pp = &q->jobs; *pp && *pp != j; pp = &(*pp)->next)
        ;
    if (!*pp || !n)
        return;
    *pp = j->next;
    for (pp = &q->jobs; *pp && n--; pp = &(*pp)->next)
        ;
    j->next = *pp;
    *pp = j;
    show_queue(q);
}

/** @brief The frame to another place in the queue (never the first: that one
 * is being printed). */
static void move_frame(int n)
{
    if (n < 1)
        n = 1;
    if (n > queues[selq].njobs - 1)
        n = queues[selq].njobs - 1;
    if (n == moveto)
        return;
    frame();
    moveto = n;
    frame();
}

/** @brief A key. @return FALSE when it is none of the list's */
static BOOL key(WPARAM vk)
{
    int q = selq, n;
    JOB *j;
    if (!nqueues)
        return FALSE;
    if ((vk == VK_UP || vk == VK_DOWN) && GetKeyState(VK_CONTROL) < 0) {
        if (!selj || selj == queues[selq].jobs)
            return TRUE;
        if (!movej) {
            movej = selj;
            bymouse = FALSE;
            moveto = place(&queues[selq], selj);
            frame();
        }
        move_frame(moveto + (vk == VK_UP ? -1 : 1));
        return TRUE;
    }
    if (vk != VK_CONTROL && vk != VK_ESCAPE)
        cancel_move();
    n = sel_line();
    switch (vk) {
    case VK_UP:
        while (--n >= 0 && !at_line(n, &q, &j))
            ;
        if (n >= 0)
            select(q, j);
        return TRUE;
    case VK_DOWN:
        while (++n < lines() && !at_line(n, &q, &j))
            ;
        if (n < lines())
            select(q, j);
        return TRUE;
    case VK_HOME:
        if (queues[selq].jobs)
            select(selq, queues[selq].jobs);
        return TRUE;
    case VK_END:
        if (queues[selq].jobs)
            select(selq, job_at(&queues[selq], queues[selq].njobs - 1));
        return TRUE;
    case VK_PRIOR:
    case VK_NEXT:
        n += vk == VK_PRIOR ? -shown() : shown();
        if (n < 0)
            n = 0;
        if (n > lines() - 1)
            n = lines() - 1;
        if (!at_line(n, &q, &j))
            at_line(vk == VK_PRIOR ? n - 1 : n + 1, &q, &j);
        select(q, j);
        return TRUE;
    }
    return FALSE;
}

/** @brief Scrolls the list. */
static void scroll(WPARAM code, int pos)
{
    int old = first;
    switch (code) {
    case SB_LINEUP:        first--; break;
    case SB_LINEDOWN:      first++; break;
    case SB_PAGEUP:        first -= shown(); break;
    case SB_PAGEDOWN:      first += shown(); break;
    case SB_THUMBPOSITION:
    case SB_THUMBTRACK:    first = pos; break;
    case SB_TOP:           first = 0; break;
    case SB_BOTTOM:        first = lines(); break;
    }
    if (first < 0)
        first = 0;
    if (!bymouse)
        cancel_move();
    set_scroll();
    if (first != old)
        repaint();
}

/* ---- the window ---- */

/** @brief A font of MS Sans Serif, and its height. */
static HFONT make_font(HDC hdc, int points, int weight, int *cy)
{
    TEXTMETRIC tm;
    HFONT f = CreateFont(-MulDiv(points, GetDeviceCaps(hdc, LOGPIXELSY), 72), 0, 0, 0, weight, 0, 0, 0, ANSI_CHARSET,
                         OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                         "MS Sans Serif");
    HFONT old = SelectObject(hdc, f);
    GetTextMetrics(hdc, &tm);
    SelectObject(hdc, old);
    *cy = tm.tmHeight;
    return f;
}

/** @brief The fonts and the places that follow from them. */
static void measure(void)
{
    HDC hdc = GetDC(wnd);
    int cy;
    font = make_font(hdc, 10, FW_NORMAL, &rowcy);
    bold = make_font(hdc, 8, FW_BOLD, &cy);
    ReleaseDC(wnd, hdc);
    bcy = 2 * cy;
    bcx = MulDiv(70, cy, 13);
    top = bcy + 3;
}

/** @brief The buttons and the status line, made when the window is first
 * more than an icon (as 3.1's, whose icon has no children). */
static void create_children(void)
{
    char s[20];
    int i;
    status = CreateWindow("static", "", WS_CHILD | WS_VISIBLE | WS_BORDER | SS_LEFT | SS_NOPREFIX, 0, 0, 0, 0, wnd,
                          (HMENU)IDC_STATUS, inst, NULL);
    SendMessage(status, WM_SETFONT, (WPARAM)bold, 0);
    for (i = 2; i >= 0; i--) {
        LoadString(inst, 40 + i, s, sizeof s);
        buttons[i] = CreateWindow("button", s, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, i * bcx, 0, bcx, bcy, wnd,
                                  (HMENU)(IDC_PAUSE + i), inst, NULL);
        SendMessage(buttons[i], WM_SETFONT, (WPARAM)bold, 0);
    }
}

/** @brief The main window's procedure. */
LONG FAR PASCAL __export SpoolerWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    RECT r;
    int i, n;
    JOB *j;
    switch (msg) {
    case WM_CREATE:
        wnd = h;
        measure();
        return 0;

    /* ---- GDI's spooler ---- */
    case 0x1001:
        return job_new((HGLOBAL)wp, (int)lp);
    case 0x1002:
        job_gone((HGLOBAL)wp);
        return 1;
    case 0x1004:                        /* (posted, it ends the main loop's wait) */
        return 0;

    case WM_ALERT:
        ask_alerts();
        return 0;
    case WM_TIMER:
        if (wp == TIMER_FLASH) {
            if (active)
                PostMessage(h, WM_ALERT, 0, 0);
            FlashWindow(h, !active);
        } else
            for (n = 0; n < 8; n++)
                for (i = 0; i < nqueues; i++)
                    queue_step(&queues[i]);
        return 0;
    case WM_ACTIVATEAPP:
        active = wp != 0;
        if (active)
            PostMessage(h, WM_ALERT, 0, 0);
        break;
    case WM_SIZE:
        if (wp == SIZE_MINIMIZED)
            break;
        if (!status && IsWindowVisible(h)) {
            create_children();
            show_status();
        }
        cxClient = LOWORD(lp);
        cyClient = HIWORD(lp);
        i = cxClient - (3 * bcx + 2) + 2;
        if (status) {
            MoveWindow(status, 3 * bcx + 2, -1, i > 0 ? i : 0, bcy + 3, TRUE);
            InvalidateRect(status, NULL, TRUE);     /* (it may wrap otherwise now) */
        }
        set_scroll();
        repaint();
        return 0;
    case WM_ERASEBKGND: {
        HBRUSH b = CreateSolidBrush(GetSysColor(COLOR_WINDOW));
        GetClientRect(h, &r);
        FillRect((HDC)wp, &r, b);
        DeleteObject(b);
        return 1;
    }
    case WM_PAINT:
        paint();
        return 0;
    case WM_VSCROLL:
        scroll(wp, LOWORD(lp));
        return 0;
    case WM_KEYDOWN:
        if (key(wp))
            return 0;
        if (wp == VK_ESCAPE && movej) {
            cancel_move();
            return 0;
        }
        break;
    case WM_KEYUP:
        if (wp == VK_CONTROL && movej && !bymouse)
            drop();
        break;
    case WM_LBUTTONDOWN:
        SetFocus(h);
        n = first + ((int)HIWORD(lp) - top) / rowcy;
        if ((int)HIWORD(lp) < top || !at_line(n, &i, &j))
            return 0;
        select(i, j);
        if (j && j != queues[i].jobs) {
            armed = TRUE;
            downy = HIWORD(lp);
            SetCapture(h);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (!armed)
            break;
        n = (int)HIWORD(lp) - downy;
        if (!movej) {
            if (n > -GetSystemMetrics(SM_CYDOUBLECLK) && n < GetSystemMetrics(SM_CYDOUBLECLK))
                return 0;
            movej = selj;
            bymouse = TRUE;
            moveto = place(&queues[selq], selj);
            frame();
        }
        SetCursor(LoadCursor(NULL, IDC_UPARROW));
        n = (int)HIWORD(lp) - top;
        n = first + (n < 0 ? -1 : n / rowcy);
        move_frame(n - line_of(selq) - 1);
        return 0;
    case WM_LBUTTONUP:
        if (armed) {
            armed = FALSE;
            if (movej)
                drop();
            ReleaseCapture();
            SetCursor(LoadCursor(NULL, IDC_ARROW));
        }
        return 0;
    case WM_INITMENUPOPUP:
        if (!HIWORD(lp))
            init_menu(GetMenu(h));      /* (all of it, as 3.1's) */
        return 0;
    case WM_COMMAND:
        command(wp);
        return 0;
    case WM_SETFOCUS:
        break;
    case WM_DROPFILES: {
        char name[144];
        n = DragQueryFile((HDROP)wp, (UINT)-1, NULL, 0);
        for (i = 0; i < n; i++)
            if (DragQueryFile((HDROP)wp, i, name, sizeof name))
                ShellExecute(h, "print", name, NULL, NULL, SW_SHOWMINNOACTIVE);
        DragFinish((HDROP)wp);
        return 0;
    }
    case WM_WININICHANGE:
        if (!jobs_left() && (!lp || !lstrcmpi((LPSTR)lp, "devices") || !lstrcmpi((LPSTR)lp, "PrinterPorts"))) {
            GetSpoolJob(31, 0);
            queues_load();
            selq = first = 0;
            selj = NULL;
            show_queue(NULL);
        }
        break;
    case WM_SYSCOLORCHANGE:
        InvalidateRect(h, NULL, TRUE);
        break;
    case WM_QUERYENDSESSION:
        return may_close(TRUE);
    case WM_ENDSESSION:
        if (wp) {
            save_place();
            jobs_drop_all();
            GetSpoolJob(21, 0);
        }
        return 0;
    case WM_CLOSE:
        if (may_close(FALSE)) {
            save_place();
            DestroyWindow(h);
        }
        return 0;
    case WM_DESTROY:
        GetSpoolJob(21, 0);             /* (no more news) */
        jobs_drop_all();
        WinHelp(h, s_help, HELP_QUIT, 0);
        DragAcceptFiles(h, FALSE);
        DeleteObject(font);
        DeleteObject(bold);
        PostQuitMessage(0);
        return 0;
    default:
        if (msg == help_msg && help_msg) {
            WinHelp(h, s_help, HELP_INDEX, 0);
            return 0;
        }
    }
    return DefWindowProc(h, msg, wp, lp);
}

/** @brief Messages first; between them the queues print, a block each time,
 * more seldom with a lower priority; nothing to do: WaitMessage. */
static int loop(void)
{
    MSG m;
    int i, quiet = 0;
    BOOL busy = FALSE;
    for (;;) {
        while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT)
                return m.wParam;
            if (!TranslateAccelerator(wnd, accel, &m)) {
                TranslateMessage(&m);
                DispatchMessage(&m);
            }
        }
        if (quiet) {                    /* the others' turn (PeekMessage yields) */
            quiet--;
            continue;
        }
        for (busy = FALSE, i = 0; i < nqueues; i++) {
            busy |= queue_step(&queues[i]);
            if (queues[i].state == Q_PRINTING && !queues[i].asked)
                busy = TRUE;            /* (a port that is not ready: tried again) */
        }
        quiet = priority == IDM_HIGH ? 0 : priority == IDM_MEDIUM ? 1 : 4;
        if (!busy)
            WaitMessage();
    }
}

int PASCAL WinMain(HINSTANCE hinst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    char s[160];
    LPSTR p = s;
    int x = CW_USEDEFAULT, y = 0, cx = CW_USEDEFAULT, cy = 0;
    typedef WORD (FAR PASCAL *GETCAPS)(WORD);
    GETCAPS caps;
    (void)cmd;
    inst = hinst;
    LoadString(inst, IDS_TITLE, title, sizeof title);
    if (prev) {                         /* the one there comes forward */
        HWND h = FindWindow("PrintManager", NULL);
        if (h) {
            if (IsIconic(h))
                ShowWindow(h, SW_RESTORE);
            SetActiveWindow(GetLastActivePopup(h));
        }
        return 0;
    }
    GetProfileString("windows", "spooler", "yes", s, sizeof s);
    if (s[0] == 'n' || s[0] == 'N') {
        LoadString(inst, IDS_DISABLED, s, sizeof s);
        MessageBox(NULL, s, title, MB_OK);
        return 0;
    }
    load_settings();
    caps = (GETCAPS)net_fn("WNETGETCAPS");
    network = caps && caps(2) != 0;     /* (WNNC_NET_TYPE) */
    help_msg = RegisterWindowMessage("ShellHelp");
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = SpoolerWndProc;
    wc.cbClsExtra = wc.cbWndExtra = 0;
    wc.hInstance = inst;
    wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(IDI_PRINTMAN));
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszMenuName = MAKEINTRESOURCE(IDM_MENU);
    wc.lpszClassName = "PrintManager";
    if (!RegisterClass(&wc))
        return 1;
    if (GetProfileString(s_sec, "window", "", s, sizeof s)) {
        int a, b, c, d;
        if (number(&p, &a) && number(&p, &b) && number(&p, &c) && number(&p, &d) && c > 0 && d > 0)
            x = a, y = b, cx = c, cy = d;
    }
    queues_load();
    if (!CreateWindow("PrintManager", title, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, cx, cy, NULL,
                      NULL, inst, NULL))
        return 1;
    DragAcceptFiles(wnd, TRUE);
    accel = LoadAccelerators(inst, MAKEINTRESOURCE(IDA_ACCEL));
    GetSpoolJob(21, (LONG)(WORD)wnd);   /* (SP_REGISTER: GDI's jobs come here) */
    show_queue(NULL);
    ShowWindow(wnd, show);
    UpdateWindow(wnd);
    return loop();
}
