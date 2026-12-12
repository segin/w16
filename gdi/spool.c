/**
 * @file spool.c
 * @brief GDI's spooler interface (GDI.240-247): where a printer driver's
 *        output goes.
 *
 * A printer driver opens a job when its STARTDOC escape comes (OpenJob,
 * with the output its DC was made for and the document's title), writes
 * the printer's language into it (WriteSpool), marks its pages
 * (StartSpoolPage, EndSpoolPage) and closes it at ENDDOC (CloseJob), or
 * deletes it at ABORTDOC (DeleteJob). WriteDialog shows the driver's
 * message (a paper to change) and returns the button chosen.
 *
 * Here a job goes straight to its output, without Print Manager (3.1's
 * spooler=no; UNVERIFIED how 3.1 queues it with spooler=yes): a port
 * ("LPT1:", "COM2:") is opened through DOS by its device name, any other
 * output is a file made anew, and "FILE:" asks for a file's name in a
 * "Print To File" box. The DC's abort procedure (SETABORTPROC) is called
 * as the data goes out; FALSE from it ends the job (SP_APPABORT).
 */
#include "gdi.h"

/** @name What GDI's header leaves out (KERNEL's file functions, USER's
 *  window constants) */
/** @{ */
typedef unsigned int UINT;
typedef WORD HWND;
typedef WORD WPARAM;
typedef LONG LPARAM;
typedef int HFILE;
typedef BYTE __far *LPBYTE;
#define HFILE_ERROR (-1)
#define OF_WRITE 0x0001
#define OF_SHARE_DENY_NONE 0x0040
HFILE WINAPI _lcreat(LPCSTR, int);
UINT WINAPI _lwrite(HFILE, const void __far *, UINT);
LPSTR WINAPI lstrcpyn(LPSTR, LPCSTR, int);
FARPROC WINAPI MakeProcInstance(FARPROC, HINSTANCE);
void WINAPI FreeProcInstance(FARPROC);
#define GMEM_MOVEABLE 0x0002
#define GMEM_ZEROINIT 0x0040
#define WS_POPUP 0x80000000L
#define WS_CHILD 0x40000000L
#define WS_VISIBLE 0x10000000L
#define WS_CAPTION 0x00C00000L
#define WS_BORDER 0x00800000L
#define WS_SYSMENU 0x00080000L
#define WS_TABSTOP 0x00010000L
#define DS_MODALFRAME 0x80L
#define DS_SETFONT 0x40L
#define ES_AUTOHSCROLL 0x80L
#define BS_DEFPUSHBUTTON 0x01L
#define IDOK 1
#define IDCANCEL 2
#define WM_INITDIALOG 0x0110
#define WM_COMMAND 0x0111
#define MB_OKCANCEL 0x0001
#define MB_ICONEXCLAMATION 0x0030
/** @} */

#define SP_ERROR (-1)
#define SP_APPABORT (-2)
#define SP_USERABORT (-3)
#define SP_OUTOFDISK (-4)

#define NJOBS 8

/** A print job: its output, open. */
typedef struct {
    BOOL used;
    HFILE file;
    HDC hdc;
    int pages;
} JOB;

static JOB jobs[NJOBS];

/** @name USER's functions, looked up at run time (GDI imports nothing from USER) */
/** @{ */
typedef int (__far __pascal *MESSAGEBOX)(HWND, LPCSTR, LPCSTR, UINT);
typedef int (__far __pascal *DIALOGBOXINDIRECTPARAM)(HINSTANCE, HGLOBAL, HWND, FARPROC, LPARAM);
/** @} */

/**
 * @brief A function of USER's, by name.
 * @param name its name
 * @return its address, or NULL
 */
static FARPROC user_fn(LPCSTR name)
{
    HINSTANCE u = GetModuleHandle("USER");
    return u ? GetProcAddress(u, name) : 0;
}

/**
 * @brief The job a handle names.
 * @param h the handle OpenJob gave (its index and 1)
 * @return the job, or NULL
 */
static JOB *job_of(HANDLE h)
{
    int i = (int)h - 1;
    return i >= 0 && i < NJOBS && jobs[i].used ? &jobs[i] : 0;
}

/**
 * @brief Whether an output names a port: "LPTn:", "COMn:" (and "PRN:", "AUX:").
 * @param out the output
 * @param dev receives its DOS device name ("LPT1")
 * @return TRUE for a port
 */
static BOOL is_port(LPCSTR out, char *dev)
{
    int n = lstrlen(out);
    if (n < 4 || out[n - 1] != ':')
        return FALSE;
    if (!str_nicmp(out, "LPT", 3) || !str_nicmp(out, "COM", 3) || !str_icmp(out, "PRN:") ||
        !str_icmp(out, "AUX:")) {
        lstrcpyn(dev, out, n);          /* (the colon off) */
        return TRUE;
    }
    return FALSE;
}

/* ---- "Print To File": the output file's name asked for ---- */

static char ptf_name[128];

/**
 * @brief The Print To File box's procedure: the name typed kept on OK.
 * @param h the dialog
 * @param m the message
 * @param w its wParam
 * @param l its lParam
 * @return TRUE when handled
 */
BOOL __far __pascal __export ptf_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    typedef UINT (__far __pascal *GETDLGITEMTEXT)(HWND, int, LPSTR, int);
    typedef void (__far __pascal *ENDDIALOG)(HWND, int);
    (void)l;
    if (m == WM_INITDIALOG)
        return TRUE;
    if (m == WM_COMMAND && (w == IDOK || w == IDCANCEL)) {
        if (w == IDOK)
            ((GETDLGITEMTEXT)user_fn("GETDLGITEMTEXT"))(h, 100, ptf_name, sizeof ptf_name);
        ((ENDDIALOG)user_fn("ENDDIALOG"))(h, w == IDOK);
        return TRUE;
    }
    return FALSE;
}

/**
 * @brief Appends a 16-bit dialog template's string (NUL-terminated).
 * @param p where
 * @param s the string
 * @return the place after it
 */
static LPBYTE tpl_str(LPBYTE p, LPCSTR s)
{
    do
        *p++ = *s;
    while (*s++);
    return p;
}

/**
 * @brief Appends a control to a 16-bit dialog template.
 * @return the place after it
 */
static LPBYTE tpl_item(LPBYTE p, int x, int y, int cx, int cy, int id, DWORD style, BYTE cls, LPCSTR text)
{
    *(int FAR *)p = x;
    *(int FAR *)(p + 2) = y;
    *(int FAR *)(p + 4) = cx;
    *(int FAR *)(p + 6) = cy;
    *(int FAR *)(p + 8) = id;
    *(DWORD FAR *)(p + 10) = style;
    p[14] = cls;
    p = tpl_str(p + 15, text);
    *p++ = 0;                           /* (no creation data) */
    return p;
}

/**
 * @brief Asks for the output file's name ("FILE:").
 * @param out receives the name
 * @param n   its room
 * @return TRUE when one was given
 */
static BOOL ask_file(LPSTR out, int n)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 512);
    LPBYTE t = g ? (LPBYTE)GlobalLock(g) : 0, p;
    DIALOGBOXINDIRECTPARAM dlg = (DIALOGBOXINDIRECTPARAM)user_fn("DIALOGBOXINDIRECTPARAM");
    FARPROC thunk;
    int r;
    if (!t || !dlg) {
        if (g)
            GlobalFree(g);
        return FALSE;
    }
    *(DWORD FAR *)t = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT;
    t[4] = 4;                           /* controls */
    *(int FAR *)(t + 5) = 60;
    *(int FAR *)(t + 7) = 60;
    *(int FAR *)(t + 9) = 180;
    *(int FAR *)(t + 11) = 50;
    p = t + 13;
    *p++ = 0;                           /* no menu */
    *p++ = 0;                           /* the dialog class */
    p = tpl_str(p, "Print To File");
    *(int FAR *)p = 8;
    p = tpl_str(p + 2, "MS Sans Serif");
    p = tpl_item(p, 6, 8, 70, 8, -1, WS_CHILD | WS_VISIBLE, 0x82, "&Output File Name:");
    p = tpl_item(p, 6, 18, 120, 12, 100, WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 0x81, "");
    p = tpl_item(p, 132, 6, 42, 14, IDOK, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0x80, "OK");
    tpl_item(p, 132, 24, 42, 14, IDCANCEL, WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0x80, "Cancel");
    GlobalUnlock(g);
    ptf_name[0] = 0;
    thunk = MakeProcInstance((FARPROC)ptf_proc, gdi_inst);
    r = dlg(gdi_inst, g, 0, thunk, 0);
    FreeProcInstance(thunk);
    GlobalFree(g);
    if (r != 1 || !ptf_name[0])
        return FALSE;
    lstrcpyn(out, ptf_name, n);
    return TRUE;
}

/* ---- the jobs ---- */

/**
 * @brief Opens a job on an output (GDI.240).
 * @param output the port ("LPT1:"), "FILE:", or a file's path
 * @param title  the document's title
 * @param hdc    the printer DC the job is for
 * @return the job's handle, or SP_ERROR, SP_USERABORT (no file given) or
 *         SP_OUTOFDISK
 */
HANDLE GDIAPI OpenJob(LPSTR output, LPSTR title, HDC hdc)         /* GDI.240 */
{
    char path[128], dev[8];
    BYTE of[136];                       /* (an OFSTRUCT) */
    int i;
    HFILE f;
    (void)title;
    for (i = 0; i < NJOBS && jobs[i].used; i++)
        ;
    if (i == NJOBS || !output)
        return (HANDLE)SP_ERROR;
    if (!str_icmp(output, "FILE:")) {
        if (!ask_file(path, sizeof path))
            return (HANDLE)SP_USERABORT;
    } else if (is_port(output, dev))
        lstrcpy(path, dev);
    else
        lstrcpyn(path, output, sizeof path);
    f = is_port(output, dev) ? OpenFile(path, of, OF_WRITE | OF_SHARE_DENY_NONE) : _lcreat(path, 0);
    if (f == HFILE_ERROR)
        return (HANDLE)SP_OUTOFDISK;
    jobs[i].used = TRUE;
    jobs[i].file = f;
    jobs[i].hdc = hdc;
    jobs[i].pages = 0;
    return (HANDLE)(i + 1);
}

/**
 * @brief Marks a page's start (GDI.246).
 * @param h the job
 * @return 1, or SP_ERROR for a bad job
 */
int GDIAPI StartSpoolPage(HANDLE h)                                /* GDI.246 */
{
    return job_of(h) ? 1 : SP_ERROR;
}

/**
 * @brief Marks a page's end (GDI.247).
 * @param h the job
 * @return 1, or SP_ERROR for a bad job
 */
int GDIAPI EndSpoolPage(HANDLE h)                                  /* GDI.247 */
{
    JOB *j = job_of(h);
    if (!j)
        return SP_ERROR;
    j->pages++;
    return 1;
}

/**
 * @brief Writes a driver's output into a job (GDI.241).
 *
 * The DC's abort procedure is called first; FALSE from it ends the job.
 *
 * @param h    the job
 * @param data the bytes
 * @param n    how many
 * @return n, or SP_ERROR, SP_APPABORT or SP_OUTOFDISK
 */
int GDIAPI WriteSpool(HANDLE h, LPSTR data, int n)                 /* GDI.241 */
{
    JOB *j = job_of(h);
    if (!j)
        return SP_ERROR;
    if (!dc_abort_ok(j->hdc))
        return SP_APPABORT;
    if (n > 0 && _lwrite(j->file, data, n) != (UINT)n)
        return SP_OUTOFDISK;
    return n;
}

/**
 * @brief Closes a job: its output complete (GDI.243).
 * @param h the job
 * @return 1, or SP_ERROR for a bad job
 */
int GDIAPI CloseJob(HANDLE h)                                      /* GDI.243 */
{
    JOB *j = job_of(h);
    if (!j)
        return SP_ERROR;
    _lclose(j->file);
    j->used = FALSE;
    return 1;
}

/**
 * @brief Ends a job unfinished (GDI.244): its output closed (a file keeps
 *        what was written).
 * @param h     the job
 * @param flags unused
 * @return 1, or SP_ERROR for a bad job
 */
int GDIAPI DeleteJob(HANDLE h, int flags)                          /* GDI.244 */
{
    (void)flags;
    return CloseJob(h);
}

/**
 * @brief Shows a driver's message for a job (GDI.242), OK and Cancel.
 * @param h   the job
 * @param msg the message
 * @param n   its length
 * @return IDOK or IDCANCEL; SP_ERROR for a bad job
 */
int GDIAPI WriteDialog(HANDLE h, LPSTR msg, int n)                 /* GDI.242 */
{
    MESSAGEBOX mb = (MESSAGEBOX)user_fn("MESSAGEBOX");
    (void)n;
    if (!job_of(h))
        return SP_ERROR;
    return mb ? mb(0, msg, "Printer", MB_OKCANCEL | MB_ICONEXCLAMATION) : IDOK;
}
