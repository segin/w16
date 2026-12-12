/**
 * @file devmode.c
 * @brief PSCRIPT.DRV's settings: the DEVMODE (paper, orientation,
 *        copies), kept in WIN.INI's [<device>,<port>] section, and the
 *        entries that read and change it: ExtDeviceMode, DeviceMode (the
 *        Setup dialog: Control Panel, Print Setup) and DeviceCapabilities.
 *
 * The SDK describes the entries (Programmer's Reference vol. 2,
 * ExtDeviceMode, DeviceCapabilities, DeviceMode; DEVMODE in vol. 3); the
 * WIN.INI keys are w16's own: paper=<DMPAPER>, orient=<1|2>, copies=<n>.
 */
#include "ps.h"

/** @name USER (pscript.lnk imports them) */
/** @{ */
int __far __pascal DialogBoxIndirectParam(WORD inst, WORD tpl, WORD owner, FARPROC proc, DWORD l);
void __far __pascal EndDialog(WORD h, int r);
void __far __pascal CheckRadioButton(WORD h, int first, int last, int id);
WORD __far __pascal IsDlgButtonChecked(WORD h, int id);
void __far __pascal SetDlgItemInt(WORD h, int id, WORD v, BOOL sgn);
WORD __far __pascal GetDlgItemInt(WORD h, int id, BOOL __far *ok, BOOL sgn);
long __far __pascal SendDlgItemMessage(WORD h, int id, WORD m, WORD w, DWORD l);
WORD __far __pascal GlobalAlloc(WORD f, DWORD n);
LPVOID __far __pascal GlobalLock(WORD h);
BOOL __far __pascal GlobalUnlock(WORD h);
WORD __far __pascal GlobalFree(WORD h);
FARPROC __far __pascal MakeProcInstance(FARPROC f, WORD inst);
void __far __pascal FreeProcInstance(FARPROC f);
/** @} */

#define WM_INITDIALOG 0x0110
#define WM_COMMAND 0x0111
#define CB_ADDSTRING 0x0403
#define CB_GETCURSEL 0x0407
#define CB_SETCURSEL 0x040E
#define IDOK 1
#define IDCANCEL 2

/** The paper sizes, in points. */
const PAPER papers[NPAPERS] = {
    { DMPAPER_LETTER, "Letter", 612, 792 },
    { DMPAPER_LEGAL, "Legal", 612, 1008 },
    { DMPAPER_A4, "A4", 595, 842 },
};

/**
 * @brief A paper size by its DMPAPER value.
 * @param id the value
 * @return its entry; Letter for one not known
 */
const PAPER *paper_of(short id)
{
    int i;
    for (i = 0; i < NPAPERS; i++)
        if (papers[i].id == id)
            return &papers[i];
    return &papers[0];
}

/**
 * @brief Copies memory.
 * @param d where to
 * @param s where from
 * @param n how many bytes
 */
void mem_copy(void __far *d, const void __far *s, WORD n)
{
    BYTE __far *a = d;
    const BYTE __far *b = s;
    while (n--)
        *a++ = *b++;
}

/**
 * @brief Fills memory.
 * @param d where
 * @param v the byte
 * @param n how many
 */
void mem_set(void __far *d, BYTE v, WORD n)
{
    BYTE __far *a = d;
    while (n--)
        *a++ = v;
}

/**
 * @brief The driver's defaults: Letter, portrait, one copy.
 * @param dm     the DEVMODE to fill
 * @param device the device's name
 */
void dm_default(LPDEVMODE dm, LPCSTR device)
{
    int i;
    mem_set(dm, 0, sizeof *dm);
    for (i = 0; i < 31 && device && device[i]; i++)
        dm->dmDeviceName[i] = device[i];
    dm->dmSpecVersion = DM_SPECVERSION;
    dm->dmDriverVersion = 0x0100;
    dm->dmSize = sizeof *dm;
    dm->dmFields = DM_ORIENTATION | DM_PAPERSIZE | DM_COPIES;
    dm->dmOrientation = DMORIENT_PORTRAIT;
    dm->dmPaperSize = DMPAPER_LETTER;
    dm->dmScale = 100;
    dm->dmCopies = 1;
    dm->dmPrintQuality = RES;
    dm->dmColor = 2;
    dm->dmDuplex = 1;
}

/**
 * @brief The WIN.INI section of a device on a port: "<device>,<port>",
 *        the port without its colon.
 * @param sec    receives it (64 bytes)
 * @param device the device
 * @param port   the port
 */
static void section(char *sec, LPCSTR device, LPCSTR port)
{
    int n;
    lstrcpy(sec, device ? device : "PostScript Printer");
    lstrcat(sec, ",");
    n = lstrlen(sec);
    lstrcat(sec, port ? port : "");
    if (lstrlen(sec) > n && sec[lstrlen(sec) - 1] == ':')
        sec[lstrlen(sec) - 1] = 0;
}

/**
 * @brief The settings WIN.INI keeps for a device on a port (the defaults
 *        where it keeps none).
 * @param dm     receives them
 * @param device the device
 * @param port   the port
 */
void dm_read(LPDEVMODE dm, LPCSTR device, LPCSTR port)
{
    char sec[64];
    dm_default(dm, device);
    section(sec, device, port);
    dm->dmPaperSize = paper_of((short)GetProfileInt(sec, "paper", DMPAPER_LETTER))->id;
    dm->dmOrientation = GetProfileInt(sec, "orient", DMORIENT_PORTRAIT) == DMORIENT_LANDSCAPE
                            ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
    dm->dmCopies = (short)GetProfileInt(sec, "copies", 1);
    if (dm->dmCopies < 1)
        dm->dmCopies = 1;
}

/**
 * @brief Writes a number as a WIN.INI value.
 * @param sec the section
 * @param key the key
 * @param v   the value
 */
static void write_int(LPCSTR sec, LPCSTR key, int v)
{
    char t[8];
    int i = sizeof t;
    t[--i] = 0;
    do {
        t[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v && i);
    WriteProfileString(sec, key, t + i);
}

/**
 * @brief Keeps settings in WIN.INI for a device on a port.
 * @param dm     the settings
 * @param device the device
 * @param port   the port
 */
void dm_write(LPDEVMODE dm, LPCSTR device, LPCSTR port)
{
    char sec[64];
    section(sec, device, port);
    write_int(sec, "paper", dm->dmPaperSize);
    write_int(sec, "orient", dm->dmOrientation);
    write_int(sec, "copies", dm->dmCopies);
}

/**
 * @brief Takes another DEVMODE's fields over (those its dmFields names
 *        and this driver has).
 * @param dm the settings changed
 * @param in the other
 */
static void dm_merge(LPDEVMODE dm, const DEVMODE __far *in)
{
    if (!in || in->dmSpecVersion < 0x0300)
        return;
    if (in->dmFields & DM_ORIENTATION)
        dm->dmOrientation = in->dmOrientation == DMORIENT_LANDSCAPE ? DMORIENT_LANDSCAPE
                                                                    : DMORIENT_PORTRAIT;
    if (in->dmFields & DM_PAPERSIZE)
        dm->dmPaperSize = paper_of(in->dmPaperSize)->id;
    if ((in->dmFields & DM_COPIES) && in->dmCopies > 0)
        dm->dmCopies = in->dmCopies;
}

/* ---- the Setup dialog ---- */

#define ID_PAPER 100
#define ID_PORTRAIT 101
#define ID_LANDSCAPE 102
#define ID_COPIES 103

static LPDEVMODE dlg_dm;                /* the settings the dialog shows */

/**
 * @brief The Setup dialog's procedure.
 * @param h the dialog
 * @param m the message
 * @param w its wParam
 * @param l its lParam
 * @return TRUE when handled
 */
BOOL __far __pascal __loadds setup_proc(WORD h, WORD m, WORD w, DWORD l)
{
    int i;
    (void)l;
    if (m == WM_INITDIALOG) {
        for (i = 0; i < NPAPERS; i++) {
            SendDlgItemMessage(h, ID_PAPER, CB_ADDSTRING, 0, (DWORD)(LPCSTR)papers[i].name);
            if (papers[i].id == dlg_dm->dmPaperSize)
                SendDlgItemMessage(h, ID_PAPER, CB_SETCURSEL, i, 0);
        }
        CheckRadioButton(h, ID_PORTRAIT, ID_LANDSCAPE,
                         dlg_dm->dmOrientation == DMORIENT_LANDSCAPE ? ID_LANDSCAPE : ID_PORTRAIT);
        SetDlgItemInt(h, ID_COPIES, dlg_dm->dmCopies, FALSE);
        return TRUE;
    }
    if (m == WM_COMMAND && w == IDOK) {
        BOOL ok;
        WORD n;
        i = (int)SendDlgItemMessage(h, ID_PAPER, CB_GETCURSEL, 0, 0);
        if (i >= 0 && i < NPAPERS)
            dlg_dm->dmPaperSize = papers[i].id;
        dlg_dm->dmOrientation = IsDlgButtonChecked(h, ID_LANDSCAPE) ? DMORIENT_LANDSCAPE
                                                                    : DMORIENT_PORTRAIT;
        n = GetDlgItemInt(h, ID_COPIES, &ok, FALSE);
        if (ok && n > 0 && n < 1000)
            dlg_dm->dmCopies = n;
        EndDialog(h, IDOK);
        return TRUE;
    }
    if (m == WM_COMMAND && w == IDCANCEL) {
        EndDialog(h, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

/**
 * @brief Appends a NUL-terminated string to a dialog template.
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
static LPBYTE tpl_item(LPBYTE p, int x, int y, int cx, int cy, int id, DWORD style, BYTE cls,
                       LPCSTR text)
{
    *(short __far *)p = x;
    *(short __far *)(p + 2) = y;
    *(short __far *)(p + 4) = cx;
    *(short __far *)(p + 6) = cy;
    *(short __far *)(p + 8) = id;
    *(DWORD __far *)(p + 10) = style;
    p[14] = cls;
    p = tpl_str(p + 15, text);
    *p++ = 0;
    return p;
}

#define WS_POPUP 0x80000000L
#define WS_CHILD 0x40000000L
#define WS_VISIBLE 0x10000000L
#define WS_CAPTION 0x00C00000L
#define WS_BORDER 0x00800000L
#define WS_VSCROLL 0x00200000L
#define WS_SYSMENU 0x00080000L
#define WS_GROUP 0x00020000L
#define WS_TABSTOP 0x00010000L
#define DS_MODALFRAME 0x80L
#define DS_SETFONT 0x40L
#define BS_DEFPUSHBUTTON 0x01L
#define BS_AUTORADIOBUTTON 0x09L
#define BS_GROUPBOX 0x07L
#define CBS_DROPDOWNLIST 0x03L
#define ES_NUMBER 0L

/**
 * @brief Shows the Setup dialog on a DEVMODE.
 * @param owner the owner window
 * @param dm    the settings, changed on OK
 * @return IDOK or IDCANCEL
 */
static int setup_dialog(WORD owner, LPDEVMODE dm)
{
    WORD g = GlobalAlloc(0x0042, 1024);
    LPBYTE t = g ? GlobalLock(g) : 0, p;
    FARPROC thunk;
    int r;
    if (!t)
        return IDCANCEL;
    *(DWORD __far *)t = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT;
    t[4] = 9;
    *(short __far *)(t + 5) = 20;
    *(short __far *)(t + 7) = 20;
    *(short __far *)(t + 9) = 200;
    *(short __far *)(t + 11) = 92;
    p = t + 13;
    *p++ = 0;
    *p++ = 0;
    p = tpl_str(p, "PostScript Printer Setup");
    *(short __far *)p = 8;
    p = tpl_str(p + 2, "MS Sans Serif");
    p = tpl_item(p, 6, 8, 40, 8, -1, WS_CHILD | WS_VISIBLE, 0x82, "&Paper:");
    p = tpl_item(p, 48, 6, 90, 60, ID_PAPER,
                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 0x85, "");
    p = tpl_item(p, 6, 24, 132, 36, -1, WS_CHILD | WS_VISIBLE | BS_GROUPBOX, 0x80, "Orientation");
    p = tpl_item(p, 12, 34, 60, 10, ID_PORTRAIT,
                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 0x80, "P&ortrait");
    p = tpl_item(p, 12, 46, 60, 10, ID_LANDSCAPE, WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON, 0x80,
                 "&Landscape");
    p = tpl_item(p, 6, 70, 40, 8, -1, WS_CHILD | WS_VISIBLE | WS_GROUP, 0x82, "&Copies:");
    p = tpl_item(p, 48, 68, 30, 12, ID_COPIES, WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER, 0x81, "");
    p = tpl_item(p, 148, 6, 46, 14, IDOK,
                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_GROUP | BS_DEFPUSHBUTTON, 0x80, "OK");
    tpl_item(p, 148, 24, 46, 14, IDCANCEL, WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0x80, "Cancel");
    GlobalUnlock(g);
    dlg_dm = dm;
    thunk = MakeProcInstance((FARPROC)setup_proc, hInst);
    r = DialogBoxIndirectParam(hInst, g, owner, thunk, 0);
    FreeProcInstance(thunk);
    GlobalFree(g);
    return r == IDOK ? IDOK : IDCANCEL;
}

/* ---- the entries ---- */

/**
 * @brief Reads, changes, asks for and keeps the settings (ExtDeviceMode, ordinal 90).
 * @param owner  the dialog's owner (DM_PROMPT)
 * @param hdrv   the driver's module
 * @param out    receives the result (DM_COPY)
 * @param device the device
 * @param port   the port
 * @param in     settings to take over (DM_MODIFY)
 * @param profile another profile file: unused (WIN.INI's always)
 * @param mode   DM_* bits; 0 asks the DEVMODE's size
 * @return the size (mode 0), IDOK or IDCANCEL, or -1
 */
short __far __pascal __loadds ExtDeviceMode(WORD owner, WORD hdrv, LPDEVMODE out,
                                                     LPSTR device, LPSTR port, LPDEVMODE in,
                                                     LPSTR profile, WORD mode)
{
    DEVMODE dm;
    int r = IDOK;
    (void)hdrv, (void)profile;
    if (!mode)
        return sizeof(DEVMODE);
    dm_read(&dm, device, port);
    if (mode & DM_MODIFY)
        dm_merge(&dm, in);
    if (mode & DM_PROMPT)
        r = setup_dialog(owner, &dm);
    if (r == IDOK && (mode & DM_UPDATE))
        dm_write(&dm, device, port);
    if (r == IDOK && (mode & DM_COPY) && out)
        mem_copy(out, &dm, sizeof dm);
    return r;
}

/**
 * @brief The Setup dialog for a device on a port, its result kept
 *        (DeviceMode, ordinal 13).
 * @param owner  the owner window
 * @param hdrv   the driver's module
 * @param device the device
 * @param port   the port
 * @return TRUE when OK was chosen
 */
short __far __pascal __loadds DeviceMode(WORD owner, WORD hdrv, LPSTR device, LPSTR port)
{
    return ExtDeviceMode(owner, hdrv, 0, device, port, 0, 0, DM_PROMPT | DM_UPDATE) == IDOK;
}

#define DC_FIELDS 1
#define DC_PAPERS 2
#define DC_PAPERSIZE 3
#define DC_MINEXTENT 4
#define DC_MAXEXTENT 5
#define DC_BINS 6
#define DC_DUPLEX 7
#define DC_SIZE 8
#define DC_EXTRA 9
#define DC_VERSION 10
#define DC_DRIVER 11
#define DC_BINNAMES 12
#define DC_ENUMRESOLUTIONS 13
#define DC_FILEDEPENDENCIES 14
#define DC_TRUETYPE 15
#define DC_PAPERNAMES 16
#define DC_ORIENTATION 17
#define DC_COPIES 18

/**
 * @brief What the device can do (DeviceCapabilities, ordinal 91).
 * @param device the device
 * @param port   the port
 * @param index  the DC_* asked
 * @param out    receives an array (papers, sizes, names), or NULL to count
 * @param dm     settings, or NULL
 * @return the count or value; -1 for an index not known
 */
DWORD __far __pascal __loadds DeviceCapabilities(LPSTR device, LPSTR port, WORD index,
                                                          LPSTR out, LPDEVMODE dm)
{
    int i;
    (void)device, (void)port, (void)dm;
    switch (index) {
    case DC_FIELDS:
        return DM_ORIENTATION | DM_PAPERSIZE | DM_COPIES;
    case DC_PAPERS:
        if (out)
            for (i = 0; i < NPAPERS; i++)
                ((WORD __far *)out)[i] = papers[i].id;
        return NPAPERS;
    case DC_PAPERSIZE:
        /* tenths of a millimetre */
        if (out)
            for (i = 0; i < NPAPERS; i++) {
                ((POINT __far *)out)[i].x = (short)(papers[i].w * 254L / 72);
                ((POINT __far *)out)[i].y = (short)(papers[i].h * 254L / 72);
            }
        return NPAPERS;
    case DC_PAPERNAMES:
        if (out)
            for (i = 0; i < NPAPERS; i++)
                lstrcpy(out + i * 64, papers[i].name);
        return NPAPERS;
    case DC_MINEXTENT:
        return MAKELONG(2159, 2794);
    case DC_MAXEXTENT:
        return MAKELONG(2159, 3556);
    case DC_BINS:
    case DC_BINNAMES:
        return 0;
    case DC_DUPLEX:
        return 0;
    case DC_SIZE:
        return sizeof(DEVMODE);
    case DC_EXTRA:
        return 0;
    case DC_VERSION:
        return DM_SPECVERSION;
    case DC_DRIVER:
        return 0x0100;
    case DC_ENUMRESOLUTIONS:
        if (out) {
            ((long __far *)out)[0] = RES;
            ((long __far *)out)[1] = RES;
        }
        return 1;
    case DC_FILEDEPENDENCIES:
        return 0;
    case DC_TRUETYPE:
        return 1;                       /* DCTT_BITMAP: TrueType as images */
    case DC_ORIENTATION:
        return 90;
    case DC_COPIES:
        return 999;
    }
    return (DWORD)-1L;
}
