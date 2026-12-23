/**
 * @file net.c
 * @brief w16 Print Manager: the network's queues.
 *
 * As Windows 3.1's Print Manager deals with a network driver (seen with a
 * driver that logs its calls, tests/drv/nett.c; the functions and structures
 * are the Windows 3.1 DDK's): a printer whose port is redirected
 * (WNetGetConnection) is shown with its queue's name. While the network
 * display is updated ([spooler] netupdate=, the default) the driver watches
 * each such queue for us (WNetWatchQueue, message 0500h with the queue's
 * number when it changed) and the list has the queue's jobs that are the
 * user's (WNetGetUser), read with WNetLockQueueData; else it has our own
 * jobs on their way there. GDI gives the network its jobs itself unless
 * [spooler] netspool=yes ("Print Net Jobs Direct" not checked): then they
 * come here and are sent with WNetOpenJob and WNetCloseJob (port.c).
 */
#include "printman.h"

#pragma pack(1)
/** @brief A queue as the driver describes it: the jobs and texts follow. */
typedef struct {
    WORD name, comment, status, jobs, printers;
} NETQUEUE;
/** @brief A job in it. */
typedef struct {
    WORD id, user, parms, position, status;
    DWORD submitted, size;
    WORD copies, comment;
} NETJOB;
#pragma pack()

typedef WORD (FAR PASCAL *FN_W)(WORD);
typedef WORD (FAR PASCAL *FN_S)(LPCSTR);
typedef WORD (FAR PASCAL *FN_SW)(LPCSTR, WORD);
typedef WORD (FAR PASCAL *FN_SP)(LPSTR, WORD FAR *);
typedef WORD (FAR PASCAL *FN_SSP)(LPCSTR, LPSTR, WORD FAR *);
typedef WORD (FAR PASCAL *FN_WSP)(WORD, LPSTR, WORD FAR *);
typedef WORD (FAR PASCAL *FN_LOCK)(LPCSTR, LPCSTR, NETQUEUE FAR * FAR *);
typedef WORD (FAR PASCAL *FN_WATCH)(HWND, LPCSTR, LPCSTR, WORD);
typedef WORD (FAR PASCAL *FN_P)(WORD FAR *);

#define CAP_PRINTING 7
#define PRT_WATCH    0x0300             /* WatchQueue and UnwatchQueue */
#define PRT_LOCK     0x0C00             /* LockQueueData and UnlockQueueData */

BOOL net_update = TRUE, net_direct = TRUE;
static char user[64];
static WORD user_error;                 /* why there is no user's name */

/** @brief One of USER's functions for the network driver. */
FARPROC net_fn(LPCSTR name)
{
    return GetProcAddress(GetModuleHandle("USER"), name);
}

/** @brief What the driver can do. */
WORD net_caps(int i)
{
    FN_W f = (FN_W)net_fn("WNETGETCAPS");
    return f ? f(i) : 0;
}

/** @brief Can the driver show what is in its queues? */
BOOL net_can_look(void)
{
    return (net_caps(CAP_PRINTING) & PRT_LOCK) == PRT_LOCK;
}

/**
 * @brief The words for a network function's result: ours, or for a network
 *        error the driver's (WNetGetError, WNetGetErrorText).
 */
void net_text(WORD err, char *d, int size)
{
    d[0] = 0;
    if (err == WN_NET_ERROR) {
        FN_P ge = (FN_P)net_fn("WNETGETERROR");
        FN_WSP gt = (FN_WSP)net_fn("WNETGETERRORTEXT");
        WORD code, n = size;
        if (ge && gt && !ge(&code) && !gt(code, d, &n) && d[0])
            return;
        d[0] = 0;
    }
    LoadString(inst, IDS_WN + err, d, size);
}

/** @brief A box with a network function's error. */
void net_error(HWND owner, WORD err)
{
    char s[300], t[20];
    net_text(err, s, sizeof s);
    LoadString(inst, IDS_ERROR, t, sizeof t);
    box(owner, s, t, MB_OK | MB_ICONSTOP);
}

/** @brief Is the network's queue shown for a printer, and not our jobs? */
static BOOL looking(void)
{
    WORD c = net_caps(CAP_PRINTING);
    return net_update && (c & (PRT_WATCH | PRT_LOCK)) == (PRT_WATCH | PRT_LOCK);
}

/** @brief A queue's jobs of the network thrown away. */
static void forget(QUEUE *q)
{
    JOB *j;
    while ((j = q->net) != NULL) {
        q->net = j->next;
        LocalFree((HLOCAL)j);
    }
    q->nnet = 0;
}

/** @brief The time of a job in seconds from 1970 on, as text. */
static void when_text(DWORD t, char *d)
{
    static const BYTE days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int n = (int)(t / 86400L), y = 1970, m = 0, min = (int)(t % 86400L / 60);
    for (;;) {
        int len = y % 4 ? 365 : 366;
        if (n < len)
            break;
        n -= len;
        y++;
    }
    for (;;) {
        int len = days[m] + (m == 1 && y % 4 == 0);
        if (n < len)
            break;
        n -= len;
        m++;
    }
    time_text(d, y, m + 1, n + 1, min / 60, min % 60);
}

/** @brief Reads a queue's state and the user's jobs in it from the driver. */
void net_look(QUEUE *q)
{
    FN_LOCK lock = (FN_LOCK)net_fn("WNETLOCKQUEUEDATA");
    FN_S unlock = (FN_S)net_fn("WNETUNLOCKQUEUEDATA");
    NETQUEUE FAR *b;
    NETJOB FAR *n;
    WORD i, err = user_error, id = 0, place = 0;
    JOB *j, **pp;
    BOOL here = FALSE, found = FALSE;
    if (!q->netlist)
        return;
    for (j = q->net; j; j = j->next) {
        place++;
        if (j == selj) {
            here = TRUE;
            id = j->id;
            break;
        }
    }
    if (here)
        selj = NULL;
    forget(q);
    if (!err)
        err = lock(q->port, user, &b);
    q->neterr = err;
    if (err)
        return;
    q->netstate = b->status;
    pp = &q->net;
    n = (NETJOB FAR *)(b + 1);
    for (i = 0; i < b->jobs && q->nnet < MAXJOBS; i++, n++) {
        LPSTR t = (LPSTR)b + n->comment;
        if (lstrcmpi((LPSTR)b + n->user, user))
            continue;
        j = (JOB NEAR *)LocalAlloc(LPTR, sizeof(JOB));
        if (!j)
            break;
        j->id = n->id;
        j->position = n->position;
        j->status = n->status;
        j->size = n->size == 0xFFFFFFFFL ? 0 : n->size;
        if (*t)
            lstrcpyn(j->title, t, sizeof j->title);
        else
            LoadString(inst, IDS_NOTITLE, j->title, sizeof j->title);
        when_text(n->submitted, j->when);
        *pp = j;
        pp = &j->next;
        q->nnet++;
        if (here && !found && (j->id == id || q->nnet == (int)place))
            selj = j;                   /* the same job, or the one in its place */
        if (here && j->id == id)
            found = TRUE;
    }
    unlock(q->port);
}

/** @brief Stops the watching of the queues. */
void net_close(void)
{
    FN_S f = (FN_S)net_fn("WNETUNWATCHQUEUE");
    int i;
    for (i = 0; i < nqueues; i++) {
        QUEUE *q = &queues[i];
        if (q->watched)
            f(q->port);
        q->watched = q->netlist = FALSE;
        forget(q);
    }
}

/** @brief Finds out which printers are the network's, and watches their
 * queues (again: View Refresh, a connection made, the setting changed). */
void net_open(void)
{
    FN_SSP con = (FN_SSP)net_fn("WNETGETCONNECTION");
    FN_SP getuser = (FN_SP)net_fn("WNETGETUSER");
    FN_WATCH watch = (FN_WATCH)net_fn("WNETWATCHQUEUE");
    WORD n, err;
    int i;
    BOOL look;
    WORD id = 0;
    JOB *j;
    if (selj && nqueues && queues[selq].netlist) {
        id = selj->id;                  /* (selected again if it is still there) */
        selj = NULL;
    }
    net_close();
    if (!network)
        return;
    for (i = 0; i < nqueues; i++) {
        QUEUE *q = &queues[i];
        n = sizeof q->remote;
        if (!con || con(q->port, q->remote, &n))
            q->remote[0] = 0;
    }
    look = looking();
    if (!look)
        return;
    n = sizeof user;
    user[0] = 0;
    user_error = getuser(user, &n);
    for (i = 0; i < nqueues; i++) {
        QUEUE *q = &queues[i];
        if (!q->remote[0])
            continue;
        q->netlist = TRUE;
        err = watch(wnd, q->port, user, i);
        q->watched = !err;
        if (err)
            net_error(wnd, err);
        net_look(q);
        if (i == selq) {
            selj = NULL;
            for (j = q->net; j && id; j = j->next)
                if (j->id == id)
                    selj = j;
        }
    }
}

/**
 * @brief Pause, Resume or Delete for a job of the network. The queue tells
 *        when it has changed; 3.1 asks no question before it deletes one.
 * @param q  its queue
 * @param j  the job
 * @param id the button's
 */
void net_command(QUEUE *q, JOB *j, int id)
{
    FN_SW f = (FN_SW)net_fn(id == IDC_PAUSE ? "WNETHOLDJOB" : id == IDC_RESUME ? "WNETRELEASEJOB" : "WNETCANCELJOB");
    WORD err = f ? f(id == IDC_DELETE ? q->remote : q->port, j->id) : WN_NOT_SUPPORTED;
    if (err)
        net_error(wnd, err);
}

/* ---- the queue dialogs ---- */

/** @brief Fills a dialog's list with all jobs of a queue, three lines each. */
static WORD fill(HWND dlg, LPCSTR queue)
{
    static int tabs[] = { 16, 80, 120 };
    HWND list = GetDlgItem(dlg, IDC_NETLIST);
    FN_LOCK lock = (FN_LOCK)net_fn("WNETLOCKQUEUEDATA");
    FN_S unlock = (FN_S)net_fn("WNETUNLOCKQUEUEDATA");
    NETQUEUE FAR *b;
    NETJOB FAR *n;
    char s[200], when[32], f[24];
    WORD i, err;
    SendMessage(list, LB_RESETCONTENT, 0, 0);
    SendMessage(list, LB_SETTABSTOPS, 3, (LPARAM)(int FAR *)tabs);
    err = lock ? lock(queue, NULL, &b) : WN_NOT_SUPPORTED;
    if (err)
        return err;
    LoadString(inst, IDS_PARMS, f, sizeof f);
    n = (NETJOB FAR *)(b + 1);
    for (i = 0; i < b->jobs; i++, n++) {
        LPSTR p = (LPSTR)b;
        when_text(n->submitted, when);
        wsprintf(s, "%u\t%.40s -\t%luK\t%s", n->position, p + n->user,
                 n->size == 0xFFFFFFFFL ? 0L : (n->size + 1023) >> 10, (LPSTR)when);
        SendMessage(list, LB_ADDSTRING, 0, (LPARAM)(LPSTR)s);
        if (p[n->comment]) {
            wsprintf(s, "\t%.120s", p + n->comment);
            SendMessage(list, LB_ADDSTRING, 0, (LPARAM)(LPSTR)s);
        }
        if (p[n->parms]) {
            wsprintf(s, "\t%s%.120s", (LPSTR)f, p + n->parms);
            SendMessage(list, LB_ADDSTRING, 0, (LPARAM)(LPSTR)s);
        }
    }
    unlock(queue);
    return 0;
}

/** @brief Selected Net Queue: every job in the selected printer's queue. */
BOOL FAR PASCAL __export NetQueueDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    char s[160];
    WORD err;
    QUEUE *q;
    if (msg == help_msg && help_msg) {
        help_topic(IDM_NETQUEUE);
        return TRUE;
    }
    switch (msg) {
    case WM_INITDIALOG:
        q = &queues[(int)lp];
        string(s, sizeof s, IDS_ONNET, q->name, q->remote, NULL);
        SetWindowText(dlg, s);
        err = fill(dlg, q->port);
        if (err) {
            net_error(wnd, err);
            EndDialog(dlg, 0);
        }
        return TRUE;
    case WM_COMMAND:
        if (wp == IDC_NETHELP)
            help_topic(IDM_NETQUEUE);
        if (wp == IDOK || wp == IDCANCEL)
            EndDialog(dlg, 0);
        return TRUE;
    }
    return FALSE;
}

/** @brief Other Net Queue: the same for a queue named by the user. */
BOOL FAR PASCAL __export OtherQueueDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    char s[128];
    WORD err;
    (void)lp;
    if (msg == help_msg && help_msg) {
        help_topic(IDM_OTHERQUEUE);
        return TRUE;
    }
    switch (msg) {
    case WM_INITDIALOG:
        SendDlgItemMessage(dlg, IDC_NETNAME, EM_LIMITTEXT, sizeof s - 1, 0);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDOK) {
            GetDlgItemText(dlg, IDC_NETNAME, s, sizeof s);
            err = fill(dlg, s);
            if (err)
                net_error(dlg, err);
        } else if (wp == IDC_NETHELP)
            help_topic(IDM_OTHERQUEUE);
        else if (wp == IDCANCEL)
            EndDialog(dlg, 0);
        return TRUE;
    }
    return FALSE;
}

/** @brief Network Settings. */
BOOL FAR PASCAL __export NetOptionsDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg == help_msg && help_msg) {
        help_topic(IDM_NETSETTINGS);
        return TRUE;
    }
    switch (msg) {
    case WM_INITDIALOG:
        CheckDlgButton(dlg, IDC_NETUPDATE, net_update);
        CheckDlgButton(dlg, IDC_NETDIRECT, net_direct);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_NETUPDATE:
        case IDC_NETDIRECT:
            CheckDlgButton(dlg, wp, !IsDlgButtonChecked(dlg, wp));
            break;
        case IDC_NETHELP:
            help_topic(IDM_NETSETTINGS);
            break;
        case IDOK:
            net_update = IsDlgButtonChecked(dlg, IDC_NETUPDATE) != 0;
            net_direct = IsDlgButtonChecked(dlg, IDC_NETDIRECT) != 0;
            /* fall through */
        case IDCANCEL:
            EndDialog(dlg, wp == IDOK);
        }
        return TRUE;
    }
    return FALSE;
}

/** @brief Runs one of the dialogs. @return its result */
int net_dialog(int id, DLGPROC proc, LPARAM lp)
{
    FARPROC p = MakeProcInstance((FARPROC)proc, inst);
    int r = DialogBoxParam(inst, MAKEINTRESOURCE(id), wnd, (DLGPROC)p, lp);
    FreeProcInstance(p);
    return r;
}

/**
 * @brief Selected Net Queue (q) and Other Net Queue (NULL): the driver's own
 *        dialog when it has one, else ours.
 */
void net_view(QUEUE *q)
{
    typedef WORD (FAR PASCAL *VIEW)(HWND, LPCSTR);
    VIEW view = (VIEW)net_fn("WNETVIEWQUEUEDIALOG");
    if ((net_caps(8) & 0x0010) && view && view(wnd, q ? (LPCSTR)q->port : (LPCSTR)0) != WN_NOT_SUPPORTED)
        return;
    if (q)
        net_dialog(IDD_NETQUEUE, NetQueueDlg, q - queues);
    else
        net_dialog(IDD_OTHERQUEUE, OtherQueueDlg, 0);
}
