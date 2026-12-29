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
 * With a printer's port and Print Manager in use (WIN.INI [windows]
 * spooler=, yes by default) a job is spooled as 3.1's: each page goes to a
 * file of its own, and Print Manager (PRINTMAN.EXE, started when it is not
 * running) is told of the job, prints it once it is closed and throws the
 * files away. The job's block, the pages' and the messages are 3.1's, seen
 * with a program standing in for Print Manager (tests/apps/pmx.c;
 * ARCHITECTURE.md 11.15): Microsoft's Print Manager works with this GDI,
 * and w16's with Microsoft's.
 *
 * Otherwise (spooler=no, a port no printer is connected to, a file) a job
 * goes straight to its output: a port ("LPT1:", "COM2:") is opened through
 * DOS by its device name, any other output is a file made anew, and
 * "FILE:" asks for a file's name in a "Print To File" box. The DC's abort
 * procedure (SETABORTPROC) is called as the data goes out; FALSE from it
 * ends the job (SP_APPABORT).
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
#define OF_CREATE 0x1000
#define OF_DELETE 0x0200
#define OF_REOPEN 0x8000
#define OF_SHARE_EXCLUSIVE 0x0010
HFILE WINAPI _lcreat(LPCSTR, int);
int WINAPI GetTempFileName(BYTE, LPCSTR, WORD, LPSTR);
WORD WINAPI WinExec(LPCSTR, WORD);
void WINAPI Yield(void);
UINT WINAPI GetWindowsDirectory(LPSTR, UINT);
LONG WINAPI _llseek(HFILE, LONG, int);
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
#define SP_OUTOFMEMORY (-5)

#define NJOBS 16
#define JCB_PAGES 7                     /* a job's block has room for so many at first */
#define PAGE_PARTS 8                    /* a page's messages and one */
#define SW_SHOWMINNOACTIVE 7
#define ALL_WINDOWS ((HWND)0xFFFF)

#pragma pack(1)
/** @brief A spooled job's block, global memory shared with Print Manager
 * (offsets as 3.1's; "unused" what no use was seen of). */
typedef struct {
    WORD flags;                         /* JF_* */
    WORD pages;                         /* finished ones, their handles in page[] */
    WORD room;                          /* page[]'s size (it grows) */
    WORD port;                          /* the printer's index (GetSpoolJob SP_PRINTERNAME) */
    BYTE unused1[0x108];
    DWORD size;                         /* bytes in all, messages included */
    BYTE unused2[6];
    char title[32];
    HGLOBAL page[JCB_PAGES];
} JCB;
#define JF_CLOSED   0x0001              /* complete: Print Manager may print it */
#define JF_ENDED    0x0002              /* deleted by the user: the program gets SP_USERABORT */
#define JF_KNOWN    0x1000              /* Print Manager has it */
#define JF_OURFILES 0x2000              /* the pages' files are GDI's own: deleted after use */

/** @brief A page's block. */
typedef struct {
    int file;                           /* open while it is written, else -1 */
    WORD room;                          /* part[]'s size */
    WORD parts;                         /* 1 and the messages */
    DWORD size;
    BYTE of[136];                       /* its file's OFSTRUCT (the path at +8) */
    struct {
        WORD unused;
        WORD cb, at;                    /* a message: its bytes in the file, where (the low word) */
    } part[PAGE_PARTS];                          /* from 1 on */
} SPAGE;
#pragma pack()

/* what Print Manager is told */
#define PM_NEWJOB   0x1001              /* wParam the job's block, lParam the printer */
#define PM_DELJOB   0x1002              /* the same */
#define PM_NEWS     0x1004              /* sent with 0, posted with 1: a page more, the job closed */
#define WM_JOBNEWS  0x0040              /* to every window: wParam 2, lParam 1 opened or
                                           2 closed, the block */

/** A print job: its output, open; or a spooled one, its block. */
typedef struct {
    BOOL used;
    HFILE file;
    BOOL net;                           /* file is a network driver's: WNetCloseJob ends it */
    HDC hdc;
    int pages;
    HGLOBAL jcb;                        /* spooled: the block (0: straight to the output) */
    HGLOBAL page;                       /* its page being written */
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
 * @param h the handle OpenJob gave (its index and 1; a spooled one's: its
 *          block's handle shifted right by one, as 3.1's)
 * @return the job, or NULL
 */
static JOB *job_of(HANDLE h)
{
    int i;
    if ((int)h > NJOBS) {
        for (i = 0; i < NJOBS; i++)
            if (jobs[i].used && jobs[i].jcb && jobs[i].jcb >> 1 == h)
                return &jobs[i];
        return 0;
    }
    i = (int)h - 1;
    return i >= 0 && jobs[i].used && !jobs[i].jcb ? &jobs[i] : 0;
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

#define PTF_NAME 100                    /* the edit control */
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
            ((GETDLGITEMTEXT)user_fn("GETDLGITEMTEXT"))(h, PTF_NAME, ptf_name, sizeof ptf_name);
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

#pragma pack(1)
/** @brief The start of a 16-bit dialog template. */
typedef struct {
    DWORD style;
    BYTE items;
    int x, y, cx, cy;
} DLGTPL;
/** @brief The start of one of its controls. */
typedef struct {
    int x, y, cx, cy, id;
    DWORD style;
    BYTE cls;
} DLGITEM;
#pragma pack()

/**
 * @brief Appends a control to a 16-bit dialog template.
 * @param p     where
 * @param x     its place, dialog units
 * @param y     ...
 * @param cx    its size
 * @param cy    ...
 * @param id    its number
 * @param style its style
 * @param cls   its class (80h a button, 81h an edit control, 82h a text)
 * @param text  its text
 * @return the place after it
 */
static LPBYTE tpl_item(LPBYTE p, int x, int y, int cx, int cy, int id, DWORD style, BYTE cls, LPCSTR text)
{
    DLGITEM FAR *d = (DLGITEM FAR *)p;
    d->x = x;
    d->y = y;
    d->cx = cx;
    d->cy = cy;
    d->id = id;
    d->style = style;
    d->cls = cls;
    p = tpl_str((LPBYTE)(d + 1), text);
    *p++ = 0;                           /* (no creation data) */
    return p;
}

/** @brief Writes the Print To File box's template. @param t where: 512 bytes, zeroed */
static void ptf_template(LPBYTE t)
{
    DLGTPL FAR *d = (DLGTPL FAR *)t;
    LPBYTE p = (LPBYTE)(d + 1);
    d->style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT;
    d->items = 4;
    d->x = d->y = 60;
    d->cx = 180;
    d->cy = 50;
    *p++ = 0;                           /* no menu */
    *p++ = 0;                           /* the dialog class */
    p = tpl_str(p, "Print To File");
    *(int FAR *)p = 8;
    p = tpl_str(p + 2, "MS Sans Serif");
    p = tpl_item(p, 6, 8, 70, 8, -1, WS_CHILD | WS_VISIBLE, 0x82, "&Output File Name:");
    p = tpl_item(p, 6, 18, 120, 12, PTF_NAME,
                 WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 0x81, "");
    p = tpl_item(p, 132, 6, 42, 14, IDOK, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                 0x80, "OK");
    tpl_item(p, 132, 24, 42, 14, IDCANCEL, WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0x80, "Cancel");
}

/**
 * @brief Asks for the output file's name ("FILE:").
 * @param out receives the name
 * @param n   its room
 * @return TRUE when one was given
 */
static BOOL ask_file(LPSTR out, int n)
{
    DIALOGBOXINDIRECTPARAM dlg = (DIALOGBOXINDIRECTPARAM)user_fn("DIALOGBOXINDIRECTPARAM");
    HGLOBAL g = dlg ? GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 512) : 0;
    LPBYTE t = g ? (LPBYTE)GlobalLock(g) : 0;
    FARPROC thunk;
    int r;
    if (!t) {
        if (g)
            GlobalFree(g);
        return FALSE;
    }
    ptf_template(t);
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

/* ---- the printers and their ports ---- */

#define NPORTS 16                       /* Print Manager's limit too */

/** @brief One line of WIN.INI's [PrinterPorts]. */
typedef struct {
    char name[32];
    char port[64];                      /* without its last colon */
    WORD dns, txt;                      /* the two timeouts, seconds */
} PRINTER;

static HGLOBAL printers_h;              /* PRINTER[NPORTS] and room for a line */
static int nprinters;
static HWND spooler;                    /* Print Manager's window */
static BOOL spool_off;                  /* GetSpoolJob CP_SETSPOOLER 0 */

/**
 * @brief The next field of a WIN.INI line.
 * @param p the rest
 * @param d receives it
 * @param n its room
 * @return what follows its comma
 */
static LPSTR field(LPSTR p, LPSTR d, int n)
{
    int k = 0;
    while (*p == ' ')
        p++;
    for (; *p && *p != ','; p++)
        if (k < n - 1)
            d[k++] = *p;
    while (k && d[k - 1] == ' ')
        k--;
    d[k] = 0;
    return *p ? p + 1 : p;
}

/** @brief A number in a string. */
static WORD num(LPCSTR p)
{
    WORD v = 0;
    while (*p >= '0' && *p <= '9')
        v = v * 10 + (*p++ - '0');
    return v;
}

/** @brief Takes a port's last colon off ("LPT1:" is LPT1). */
static void no_colon(LPSTR p)
{
    int n = lstrlen(p);
    if (n && p[n - 1] == ':')
        p[n - 1] = 0;
}

/**
 * @brief Reads the printers of WIN.INI's [PrinterPorts], in the file's
 *        order; one connected to several ports once for each.
 * @return the array, locked; NULL without memory
 */
static PRINTER FAR *printers(void)
{
    PRINTER FAR *t;
    LPSTR keys, line, k, p;
    if (printers_h)
        return (PRINTER FAR *)GlobalLock(printers_h);
    printers_h = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE | GMEM_ZEROINIT,
                             NPORTS * sizeof(PRINTER) + 1024 + 256);
    if (!printers_h)
        return 0;
    t = (PRINTER FAR *)GlobalLock(printers_h);
    keys = (LPSTR)(t + NPORTS);
    line = keys + 1024;
    nprinters = 0;
    GetProfileString("PrinterPorts", 0, "", keys, 1024);
    for (k = keys; *k && nprinters < NPORTS; k += lstrlen(k) + 1) {
        char w[8];
        GetProfileString("PrinterPorts", k, "", line, 256);
        p = field(line, w, sizeof w);   /* the driver */
        while (*p && nprinters < NPORTS) {
            PRINTER FAR *r = t + nprinters++;
            lstrcpyn(r->name, k, sizeof r->name);
            p = field(p, r->port, sizeof r->port);
            no_colon(r->port);
            p = field(p, w, sizeof w);
            r->dns = num(w);
            p = field(p, w, sizeof w);
            r->txt = num(w);
        }
    }
    return t;
}

/** @brief The printer whose port an output is. @return its index, or -1 */
static int printer_on(LPCSTR out)
{
    PRINTER FAR *t = printers();
    char port[64];
    int i, r = -1;
    if (!t)
        return -1;
    lstrcpyn(port, out, sizeof port);
    no_colon(port);
    for (i = 0; i < nprinters && r < 0; i++)
        if (!str_icmp(t[i].port, port) && str_icmp(port, "None") && str_icmp(port, "FILE"))
            r = i;
    GlobalUnlock(printers_h);
    return r;
}

/** @brief Is Print Manager to be used? */
static BOOL spooling(void)
{
    char v[8];
    if (spool_off)
        return FALSE;
    GetProfileString("windows", "spooler", "yes", v, sizeof v);
    return v[0] != 'n' && v[0] != 'N' && v[0] != '0';
}

/* ---- Print Manager ---- */

/** @brief Sends or posts Print Manager a message. @return its answer */
static LONG tell(BOOL post, HWND to, UINT msg, WPARAM w, LPARAM l)
{
    typedef LONG (__far __pascal *SENDMESSAGE)(HWND, UINT, WPARAM, LPARAM);
    typedef BOOL (__far __pascal *ISWINDOW)(HWND);
    FARPROC f = user_fn(post ? "POSTMESSAGE" : "SENDMESSAGE");
    if (!f || !to)
        return 0;
    if (to != ALL_WINDOWS && !((ISWINDOW)user_fn("ISWINDOW"))(to)) {
        spooler = 0;                    /* it ended without a word */
        return 0;
    }
    return ((SENDMESSAGE)f)(to, msg, w, l);
}

/** @brief Has Print Manager started when it is not running (as an icon, as
 * 3.1 does). @return FALSE when there is none */
static BOOL have_manager(void)
{
    typedef BOOL (__far __pascal *ISWINDOW)(HWND);
    FARPROC f = user_fn("ISWINDOW");
    char path[144];
    int n;
    if (spooler && f && ((ISWINDOW)f)(spooler))
        return TRUE;
    spooler = 0;
    if (!f)
        return FALSE;                   /* (no USER yet) */
    n = GetWindowsDirectory(path, sizeof path - 10);
    if (n && path[n - 1] != '\\')
        path[n++] = '\\';
    lstrcpy(path + n, "PrintMan");
    if (WinExec(path, SW_SHOWMINNOACTIVE) < 32)
        return FALSE;
    for (n = 0; n < 50 && !spooler; n++)
        Yield();                        /* (it registers its window as it starts) */
    return spooler != 0;
}

/** @brief Tells of a job: news for Print Manager, sent and posted. */
static void news(void)
{
    tell(FALSE, spooler, PM_NEWS, 0, 0);
    tell(TRUE, spooler, PM_NEWS, 1, 0);
}

/**
 * @brief Has the user deleted this spooled job (or closed Print Manager)?
 */
static BOOL ended(JOB *j)
{
    JCB FAR *p = (JCB FAR *)GlobalLock(j->jcb);
    BOOL r = !p || (p->flags & JF_ENDED);
    if (p)
        GlobalUnlock(j->jcb);
    return r;
}

/** @brief A page's file away. */
static void drop_page(HGLOBAL h, BOOL file)
{
    SPAGE FAR *g = h ? (SPAGE FAR *)GlobalLock(h) : 0;
    if (g) {
        if (g->file != HFILE_ERROR)
            _lclose(g->file);
        if (file)
            OpenFile((LPCSTR)g->of + 8, g->of, OF_DELETE);
        GlobalUnlock(h);
    }
    if (h)
        GlobalFree(h);
}

/** @brief A spooled job that Print Manager does not have (any more) away. */
static void drop_job(JOB *j)
{
    JCB FAR *p = (JCB FAR *)GlobalLock(j->jcb);
    WORD i;
    if (p && !(p->flags & JF_ENDED))
        for (i = 0; i < p->pages; i++)
            drop_page(p->page[i], (p->flags & JF_OURFILES) != 0);
    if (p)
        GlobalUnlock(j->jcb);
    GlobalFree(j->jcb);
}

/** @brief A new job's block. */
static HGLOBAL new_jcb(LPCSTR title, int port, WORD flags)
{
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE | GMEM_ZEROINIT, sizeof(JCB));
    JCB FAR *p = h ? (JCB FAR *)GlobalLock(h) : 0;
    if (!p)
        return 0;
    p->flags = flags;
    p->room = JCB_PAGES;
    p->port = port;
    lstrcpyn(p->title, title ? title : "", sizeof p->title);
    GlobalUnlock(h);
    return h;
}

/** @brief A finished page into its job's block. @return FALSE without memory */
static BOOL add_page(HGLOBAL *jcb, HGLOBAL page, DWORD size)
{
    JCB FAR *p = (JCB FAR *)GlobalLock(*jcb);
    if (p->pages == p->room) {
        HGLOBAL h;
        WORD room = p->room + 8;
        GlobalUnlock(*jcb);
        h = GlobalReAlloc(*jcb, sizeof(JCB) + (DWORD)(room - JCB_PAGES) * sizeof(HGLOBAL),
                          GMEM_MOVEABLE | GMEM_ZEROINIT);
        if (!h || h != *jcb)
            return FALSE;               /* (moveable: the handle stays) */
        p = (JCB FAR *)GlobalLock(*jcb);
        p->room = room;
    }
    p->page[p->pages++] = page;
    p->size += size;
    GlobalUnlock(*jcb);
    return TRUE;
}

/** @brief Gives Print Manager a job. @return FALSE when it has no room */
static BOOL hand_over(HGLOBAL jcb, WORD flags)
{
    JCB FAR *p = (JCB FAR *)GlobalLock(jcb);
    int port = p->port;
    p->flags |= flags;
    GlobalUnlock(jcb);
    if (!tell(FALSE, spooler, PM_NEWJOB, jcb, port))
        return FALSE;
    p = (JCB FAR *)GlobalLock(jcb);
    p->flags |= JF_KNOWN;
    GlobalUnlock(jcb);
    return TRUE;
}

/* ---- the jobs ---- */

#define NET_NOT    0                    /* not a network's queue */
#define NET_TAKEN  1
#define NET_FAILED 2

/**
 * @brief Asks the network driver to take a job, as 3.1's OpenJob does
 *        before anything else (seen with tests/drv/nett.c), unless network
 *        jobs go through Print Manager ([spooler] netspool=yes), which asks
 *        it then.
 * @param output  the port
 * @param title   the job's title
 * @param managed Print Manager would have the job
 * @param f       gets the file the job is written to
 * @return NET_*
 */
static int net_open(LPCSTR output, LPCSTR title, BOOL managed, HFILE *f)
{
    typedef WORD (__far __pascal *OPEN)(LPCSTR, LPCSTR, WORD, WORD __far *);
    FARPROC fn = user_fn("WNETOPENJOB");
    char port[80], s[4];
    WORD h = 0;
    lstrcpyn(port, output, sizeof port);
    no_colon(port);
    if (!fn || !str_icmp(port, "FILE"))
        return NET_NOT;
    if (managed) {
        GetProfileString("spooler", "netspool", "no", s, sizeof s);
        if (s[0] == 'y' || s[0] == 'Y')
            return NET_NOT;
    }
    switch (((OPEN)fn)(port, title ? title : "", 1, &h)) {
    case 0:                             /* WN_SUCCESS */
    case 0x45:                          /* WN_CANT_SET_COPIES: a warning */
        *f = h;
        return NET_TAKEN;
    case 1:                             /* WN_NOT_SUPPORTED */
    case 0x43:                          /* WN_BAD_QUEUE: no queue's port */
        return NET_NOT;
    }
    return NET_FAILED;
}

/** @brief A network job's end: the queue prints it (3.1 does the same for one
 * its program deletes, and looks at no result). */
static void net_close(HFILE f)
{
    typedef WORD (__far __pascal *CLOSE)(WORD, WORD __far *, LPSTR);
    FARPROC fn = user_fn("WNETCLOSEJOB");
    WORD id;
    if (fn)
        ((CLOSE)fn)(f, &id, 0);
}

/**
 * @brief Opens a job's output, when neither the network nor Print Manager
 *        takes the job.
 * @param output the port, "FILE:" or a file's path
 * @param f      receives the file
 * @return 0, SP_USERABORT (no file given) or SP_OUTOFDISK
 */
static int out_open(LPCSTR output, HFILE *f)
{
    char path[128], dev[8];
    BYTE of[136];                       /* (an OFSTRUCT) */
    if (is_port(output, dev))
        *f = OpenFile(dev, of, OF_WRITE | OF_SHARE_DENY_NONE);
    else {
        if (str_icmp(output, "FILE:"))
            lstrcpyn(path, output, sizeof path);
        else if (!ask_file(path, sizeof path))
            return SP_USERABORT;
        *f = _lcreat(path, 0);
    }
    return *f == HFILE_ERROR ? SP_OUTOFDISK : 0;
}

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
    JOB *j = jobs;
    int port, r;
    while (j < jobs + NJOBS && j->used)
        j++;
    if (j == jobs + NJOBS || !output)
        return (HANDLE)SP_ERROR;
    j->page = j->jcb = 0;
    j->hdc = hdc;
    j->pages = 0;
    port = spooling() ? printer_on(output) : -1;
    r = net_open(output, title, port >= 0, &j->file);
    if (r == NET_FAILED)
        return (HANDLE)SP_ERROR;
    j->net = r == NET_TAKEN;
    if (!j->net) {
        if (port >= 0 && have_manager() && (j->jcb = new_jcb(title, port, 0)) != 0) {
            j->used = TRUE;
            tell(FALSE, ALL_WINDOWS, WM_JOBNEWS, 2, MAKELONG(1, j->jcb));
            return (HANDLE)(j->jcb >> 1);
        }
        r = out_open(output, &j->file);
        if (r)
            return (HANDLE)r;
    }
    j->used = TRUE;
    return (HANDLE)(j - jobs + 1);
}

/**
 * @brief Marks a page's start (GDI.246): of a spooled job, its file is made.
 * @param h the job
 * @return 1, or SP_ERROR for a bad job, SP_USERABORT, SP_OUTOFMEMORY or
 *         SP_OUTOFDISK
 */
int GDIAPI StartSpoolPage(HANDLE h)                                /* GDI.246 */
{
    JOB *j = job_of(h);
    SPAGE FAR *g;
    char name[144];
    if (!j)
        return SP_ERROR;
    if (!j->jcb)
        return 1;
    if (ended(j))
        return SP_USERABORT;
    if (j->page)
        return SP_ERROR;
    j->page = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE | GMEM_ZEROINIT, sizeof(SPAGE));
    g = j->page ? (SPAGE FAR *)GlobalLock(j->page) : 0;
    if (!g)
        return SP_OUTOFMEMORY;
    g->room = PAGE_PARTS;
    g->parts = 1;
    GetTempFileName(0, "spl", 0, name);
    g->file = OpenFile(name, g->of, OF_CREATE | OF_WRITE | OF_SHARE_EXCLUSIVE);
    if (g->file == HFILE_ERROR) {
        GlobalUnlock(j->page);
        GlobalFree(j->page);
        j->page = 0;
        return SP_OUTOFDISK;
    }
    GlobalUnlock(j->page);
    return 1;
}

/**
 * @brief Marks a page's end (GDI.247): of a spooled job, it goes into the
 *        job's block; with the first one Print Manager gets the job.
 * @param h the job
 * @return 1, or SP_ERROR for a bad job, SP_USERABORT or SP_OUTOFMEMORY
 */
int GDIAPI EndSpoolPage(HANDLE h)                                  /* GDI.247 */
{
    JOB *j = job_of(h);
    SPAGE FAR *g;
    DWORD size;
    HGLOBAL page;
    if (!j)
        return SP_ERROR;
    j->pages++;
    if (!j->jcb)
        return 1;
    if (ended(j))
        return SP_USERABORT;
    if (!j->page)
        return SP_ERROR;
    page = j->page;
    g = (SPAGE FAR *)GlobalLock(page);
    _lclose(g->file);
    g->file = HFILE_ERROR;
    size = g->size;
    GlobalUnlock(page);
    if (!add_page(&j->jcb, page, size))
        return SP_OUTOFMEMORY;
    j->page = 0;
    if (j->pages == 1 && !hand_over(j->jcb, JF_OURFILES))
        return SP_ERROR;
    news();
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
 * @return n, or SP_ERROR, SP_APPABORT, SP_USERABORT or SP_OUTOFDISK
 */
int GDIAPI WriteSpool(HANDLE h, LPSTR data, int n)                 /* GDI.241 */
{
    JOB *j = job_of(h);
    HFILE f;
    if (!j)
        return SP_ERROR;
    if (!dc_abort_ok(j->hdc))
        return SP_APPABORT;
    if (j->jcb) {
        SPAGE FAR *g;
        if (ended(j))
            return SP_USERABORT;
        if (!j->page)
            return SP_ERROR;
        g = (SPAGE FAR *)GlobalLock(j->page);
        f = g->file;
        g->size += (WORD)n;
        GlobalUnlock(j->page);
    } else
        f = j->file;
    if (n > 0 && _lwrite(f, data, n) != (UINT)n)
        return SP_OUTOFDISK;
    return n;
}

/**
 * @brief Closes a job: its output complete (GDI.243). Print Manager prints
 *        a spooled one from now on, and its block is Print Manager's.
 * @param h the job
 * @return 1, or SP_ERROR for a bad job, SP_USERABORT
 */
int GDIAPI CloseJob(HANDLE h)                                      /* GDI.243 */
{
    JOB *j = job_of(h);
    JCB FAR *p;
    if (!j)
        return SP_ERROR;
    if (!j->jcb) {
        if (j->net)
            net_close(j->file);
        else
            _lclose(j->file);
        j->used = FALSE;
        return 1;
    }
    if (j->page) {                      /* (a page the driver left open) */
        if (ended(j)) {
            drop_page(j->page, TRUE);
            j->page = 0;
        } else
            EndSpoolPage(h);
    }
    if (ended(j) || !j->pages) {
        int r = ended(j) ? SP_USERABORT : 1;
        drop_job(j);
        j->used = FALSE;
        return r;
    }
    p = (JCB FAR *)GlobalLock(j->jcb);
    p->flags |= JF_CLOSED;
    GlobalUnlock(j->jcb);
    j->used = FALSE;
    news();
    tell(FALSE, ALL_WINDOWS, WM_JOBNEWS, 2, MAKELONG(2, j->jcb));
    return 1;
}

/**
 * @brief Ends a job unfinished (GDI.244): its output closed (a file keeps
 *        what was written); a spooled one taken from Print Manager.
 * @param h     the job
 * @param flags unused
 * @return 1, or SP_ERROR for a bad job, SP_USERABORT
 */
int GDIAPI DeleteJob(HANDLE h, int flags)                          /* GDI.244 */
{
    JOB *j = job_of(h);
    JCB FAR *p;
    int port;
    (void)flags;
    if (!j)
        return SP_ERROR;
    if (!j->jcb)
        return CloseJob(h);
    if (j->page) {
        drop_page(j->page, TRUE);
        j->page = 0;
    }
    j->used = FALSE;
    if (ended(j)) {
        drop_job(j);
        return SP_USERABORT;
    }
    p = (JCB FAR *)GlobalLock(j->jcb);
    port = p->port;
    if (!(p->flags & JF_KNOWN)) {
        GlobalUnlock(j->jcb);
        drop_job(j);
        return 1;
    }
    p->flags = p->flags & ~JF_OURFILES | JF_CLOSED;
    GlobalUnlock(j->jcb);
    tell(FALSE, spooler, PM_DELJOB, j->jcb, port);
    tell(TRUE, spooler, PM_NEWS, 1, 0);
    return 1;
}

/**
 * @brief Puts a message for the user into a spooled job's page.
 * @param h   the job
 * @param j   the same
 * @param msg the message
 * @param n   its length
 * @return as WriteSpool; SP_ERROR outside a page, or for too many messages
 */
static int page_message(HANDLE h, JOB *j, LPSTR msg, int n)
{
    SPAGE FAR *g;
    BOOL room;
    if (ended(j))
        return SP_USERABORT;
    if (!j->page)
        return SP_ERROR;
    g = (SPAGE FAR *)GlobalLock(j->page);
    room = g->parts < g->room;
    if (room) {
        g->part[g->parts].cb = n;
        g->part[g->parts].at = LOWORD(g->size);
        g->parts++;
    }
    GlobalUnlock(j->page);
    return room ? WriteSpool(h, msg, n) : SP_ERROR;
}

/**
 * @brief Shows a driver's message for a job (GDI.242), OK and Cancel. A
 *        spooled job's goes into the page: Print Manager shows it when it
 *        gets there.
 * @param h   the job
 * @param msg the message
 * @param n   its length
 * @return IDOK or IDCANCEL (a spooled job: n); SP_ERROR for a bad job or
 *         outside a page
 */
int GDIAPI WriteDialog(HANDLE h, LPSTR msg, int n)                 /* GDI.242 */
{
    MESSAGEBOX mb = (MESSAGEBOX)user_fn("MESSAGEBOX");
    JOB *j = job_of(h);
    if (!j)
        return SP_ERROR;
    if (j->jcb)
        return page_message(h, j, msg, n);
    return mb ? mb(0, msg, "Printer", MB_OKCANCEL | MB_ICONEXCLAMATION) : IDOK;
}

/**
 * @brief Puts a file of printer data into a printer's queue (GDI.254). It
 *        stays the caller's: Print Manager does not delete it.
 * @param printer the printer's name (3.1 goes by the port)
 * @param port    its port
 * @param job     the title Print Manager shows
 * @param file    the file
 * @return the job's block, or SP_ERROR, SP_OUTOFMEMORY
 */
HANDLE GDIAPI SpoolFile(LPSTR printer, LPSTR port, LPSTR job, LPSTR file)   /* GDI.254 */
{
    int i = printer_on(port);
    HGLOBAL jcb, page;
    SPAGE FAR *g;
    HFILE f;
    (void)printer;
    if (i < 0 || !spooling() || !have_manager())
        return (HANDLE)SP_ERROR;
    page = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE | GMEM_ZEROINIT, sizeof(SPAGE));
    g = page ? (SPAGE FAR *)GlobalLock(page) : 0;
    jcb = g ? new_jcb(job, i, JF_CLOSED) : 0;
    if (!jcb) {
        if (page)
            GlobalFree(page);
        return (HANDLE)SP_OUTOFMEMORY;
    }
    f = OpenFile(file, g->of, OF_SHARE_DENY_NONE);
    if (f == HFILE_ERROR) {
        GlobalUnlock(page);
        GlobalFree(page);
        GlobalFree(jcb);
        return (HANDLE)SP_ERROR;
    }
    g->file = HFILE_ERROR;
    g->room = PAGE_PARTS;
    g->parts = 1;
    g->size = _llseek(f, 0, 2);
    _lclose(f);
    add_page(&jcb, page, g->size);
    GlobalUnlock(page);
    if (!hand_over(jcb, 0)) {
        GlobalFree(page);
        GlobalFree(jcb);
        return (HANDLE)SP_ERROR;
    }
    return (HANDLE)(jcb >> 1);
}

/* GetSpoolJob's options (numbers and names: Schulman et al., Undocumented
 * Windows) */
#define GSJ_PRINTERNAME      20
#define GSJ_REGISTER         21
#define GSJ_CONNECTEDPORTCNT 25
#define GSJ_LISTEDPORTCNT    29
#define GSJ_REINIT           31
#define GSJ_TXTIMEOUT        32
#define GSJ_DNSTIMEOUT       33
#define GSJ_CHECKSPOOLER     34
#define GSJ_SETSPOOLER       36

/**
 * @brief Lists the ports and their printers, each a string, a zero after the
 *        last.
 * @param t the printers
 * @param d where to; its first word says how many bytes there are
 */
static void list_printers(const PRINTER FAR *t, LPSTR d)
{
    WORD room = *(WORD FAR *)d, n = 0;
    int i;
    d[0] = d[1] = 0;
    for (i = 0; i < nprinters; i++) {
        int a = lstrlen(t[i].port) + 1, b = lstrlen(t[i].name) + 1;
        if (n + a + b + 1 > room)
            break;
        lstrcpy(d + n, t[i].port);
        lstrcpy(d + n + a, t[i].name);
        n += a + b;
    }
    d[n] = 0;
}

/**
 * @brief What Print Manager and Control Panel ask the spooler (GDI.245);
 *        the answers as PMX and PRJ /Q got them on 3.1.
 * @param opt the question
 * @param l   its parameter: SP_PRINTERNAME a buffer, its first word its
 *            size, which gets each port's name and printer; SP_REGISTER
 *            Print Manager's window (0: gone); the timeouts a printer's index
 * @return the printers' number, a timeout in milliseconds, 1 for registered;
 *         CP_CHECKSPOOLER 1 while Print Manager is not running; else 0
 */
DWORD GDIAPI GetSpoolJob(int opt, LONG l)                          /* GDI.245 */
{
    PRINTER FAR *t;
    DWORD r = 0;
    int i;
    switch (opt) {
    case GSJ_LISTEDPORTCNT:
        return printers_h ? nprinters : 0;
    case GSJ_REINIT:
        if (printers_h)
            GlobalFree(printers_h);
        printers_h = 0;
        if (printers())
            GlobalUnlock(printers_h);
        return 0;
    case GSJ_REGISTER:
        spooler = (HWND)l;
        return 1;
    case GSJ_CHECKSPOOLER:
        return spooler == 0;
    case GSJ_SETSPOOLER:
        spool_off = l == 0;
        return 0;
    case GSJ_CONNECTEDPORTCNT:
    case GSJ_PRINTERNAME:
    case GSJ_TXTIMEOUT:
    case GSJ_DNSTIMEOUT:
        t = printers();
        if (!t)
            return 0;
        i = (int)l;
        if (opt == GSJ_CONNECTEDPORTCNT)
            r = nprinters;
        else if (opt == GSJ_PRINTERNAME)
            list_printers(t, (LPSTR)l);
        else if (i >= 0 && i < nprinters)
            r = 1000L * (opt == GSJ_TXTIMEOUT ? t[i].txt : t[i].dns);
        GlobalUnlock(printers_h);
        return r;
    }
    return 0;
}

/**
 * @brief Asks about a spooled job (GDI.248).
 * @param opt 1Eh: is it alive (its block larger than 327 bytes: a deleted
 *            one's is cut)? Else 0
 * @param h   the job
 */
BOOL GDIAPI QueryJob(int opt, HANDLE h)                            /* GDI.248 */
{
    return opt == 0x1E && (int)h > NJOBS && GlobalSize((HGLOBAL)(h << 1)) > 327;
}

/**
 * @brief Asks a program's abort procedure whether to go on (GDI.155, SDK).
 * @param hdc the printer DC
 * @param err the code it gets: 0, or an SP_ error
 * @return FALSE to stop
 */
BOOL GDIAPI QueryAbort(HDC hdc, int err)                           /* GDI.155 */
{
    return dc_abort(hdc, err);
}
