/**
 * @file setup.c
 * @brief The settings of TTY.DRV's and ESCP.DRV's printers: the DEVMODE
 *        (paper, orientation, copies, quality, the driver's options), kept
 *        in WIN.INI's [<device>,<port>] section, and the entries that read
 *        and change it: ExtDeviceMode, DeviceMode (the setup dialog) and
 *        DeviceCapabilities.
 *
 * The WIN.INI keys are w16's own: paper=<DMPAPER>, orient=<1|2>,
 * copies=<n>, quality=<number in the driver's list>, options=<OPT_*>.
 */
#include "prn.h"

/** @name USER (the .lnk files import them) */
/** @{ */
int __far __pascal DialogBoxIndirectParam(WORD inst, WORD tpl, WORD owner, FARPROC proc, DWORD l);
void __far __pascal EndDialog(WORD h, int r);
void __far __pascal CheckRadioButton(WORD h, int first, int last, int id);
WORD __far __pascal IsDlgButtonChecked(WORD h, int id);
void __far __pascal SetDlgItemInt(WORD h, int id, WORD v, BOOL sgn);
WORD __far __pascal GetDlgItemInt(WORD h, int id, BOOL __far *ok, BOOL sgn);
long __far __pascal SendDlgItemMessage(WORD h, int id, WORD m, WORD w, DWORD l);
FARPROC __far __pascal MakeProcInstance(FARPROC f, WORD inst);
void __far __pascal FreeProcInstance(FARPROC f);
void __far __pascal CheckDlgButton(WORD h, int id, WORD on);
/** @} */


#define WM_INITDIALOG 0x0110
#define WM_COMMAND 0x0111
#define CB_ADDSTRING 0x0403
#define CB_GETCURSEL 0x0407
#define CB_SETCURSEL 0x040E
#define IDOK 1
#define IDCANCEL 2

/** The paper sizes, in points: sheets, and the fan-fold papers of printers
 *  with a tractor. */
static const PAPER papers[] = {
    { 1, "Letter 8 1/2 x 11 in", 612, 792 },
    { 5, "Legal 8 1/2 x 14 in", 612, 1008 },
    { 9, "A4 210 x 297 mm", 595, 842 },
    { 39, "Fanfold 14 7/8 x 11 in", 1071, 792 },
    { 40, "Fanfold 8 1/2 x 12 in", 612, 864 },
};
#define NPAPERS (sizeof papers / sizeof papers[0])

/** @brief A paper size by its DMPAPER value; Letter for one not known. */
const PAPER *paper_of(short id)
{
    int i;
    for (i = 0; i < NPAPERS; i++)
        if (papers[i].id == id)
            return &papers[i];
    return &papers[0];
}

/** @brief The number of a DEVMODE's quality in the driver's list. */
static int quality_no(LPDEVMODE dm, const MODEL *m)
{
    int i;
    for (i = 0; i < m->nq; i++)
        if (m->q[i].x == dm->dmPrintQuality && (!dm->dmYResolution || m->q[i].y == dm->dmYResolution))
            return i;
    return dm->dmPrintQuality == -1 ? m->nq - 1 : 0;    /* (DMRES_DRAFT: the last) */
}

/** @brief A DEVMODE's quality. */
const QUALITY *quality_of(LPDEVMODE dm, const MODEL *m)
{
    return &m->q[quality_no(dm, m)];
}

/** @brief Puts a quality of the list into a DEVMODE. */
static void set_quality(LPDEVMODE dm, const MODEL *m, int i)
{
    if (i < 0 || i >= m->nq)
        i = 0;
    dm->dmPrintQuality = m->q[i].x;
    dm->dmYResolution = m->q[i].y;
}

/** @brief The WIN.INI section: "<device>,<port>", the port without its colon. */
static void section(char *sec, LPCSTR device, LPCSTR port)
{
    int n;
    lstrcpy(sec, device && lstrlen(device) < 40 ? device : "Printer");
    lstrcat(sec, ",");
    n = lstrlen(sec);
    if (port && lstrlen(port) < 80)
        lstrcat(sec, port);
    if (lstrlen(sec) > n && sec[lstrlen(sec) - 1] == ':')
        sec[lstrlen(sec) - 1] = 0;
}

/** @brief Keeps every field within what the driver has. */
static void sane(LPDEVMODE dm, const MODEL *m)
{
    dm->dmPaperSize = paper_of(dm->dmPaperSize)->id;
    if (dm->dmOrientation != DMORIENT_LANDSCAPE || !m->landscape)
        dm->dmOrientation = DMORIENT_PORTRAIT;
    if (dm->dmCopies < 1)
        dm->dmCopies = 1;
    set_quality(dm, m, quality_no(dm, m));
    dm->options &= m->options;
}

/** @brief The settings WIN.INI keeps for a device on a port. */
static void dm_read(LPDEVMODE dm, LPCSTR device, LPCSTR port)
{
    const MODEL *m = drv_model(device);
    char sec[128];
    int i;
    mem_set(dm, 0, sizeof *dm);
    for (i = 0; i < 31 && device && device[i]; i++)
        dm->dmDeviceName[i] = device[i];
    dm->dmSpecVersion = DM_SPECVERSION;
    dm->dmDriverVersion = 0x0100;
    dm->dmSize = sizeof *dm - sizeof dm->options;
    dm->dmDriverExtra = sizeof dm->options;
    dm->dmFields = DM_ORIENTATION | DM_PAPERSIZE | DM_COPIES | DM_PRINTQUALITY;
    dm->dmScale = 100;
    dm->dmColor = 1;
    dm->dmDuplex = 1;
    section(sec, device, port);
    dm->dmPaperSize = (short)GetProfileInt(sec, "paper", 1);
    dm->dmOrientation = (short)GetProfileInt(sec, "orient", DMORIENT_PORTRAIT);
    dm->dmCopies = (short)GetProfileInt(sec, "copies", 1);
    dm->options = (WORD)GetProfileInt(sec, "options", OPT_OEM | OPT_FORMFEED);
    set_quality(dm, m, GetProfileInt(sec, "quality", 0));
    sane(dm, m);
}

/** @brief Writes a number as a WIN.INI value. */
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

/** @brief Keeps settings in WIN.INI. */
static void dm_write(LPDEVMODE dm, LPCSTR device, LPCSTR port)
{
    char sec[128];
    section(sec, device, port);
    write_int(sec, "paper", dm->dmPaperSize);
    write_int(sec, "orient", dm->dmOrientation);
    write_int(sec, "copies", dm->dmCopies);
    write_int(sec, "quality", quality_no(dm, drv_model(device)));
    write_int(sec, "options", dm->options);
}

/** @brief Takes over the fields another DEVMODE's dmFields names. */
static void dm_merge(LPDEVMODE dm, const DEVMODE __far *in, LPCSTR device)
{
    if (!in || in->dmSpecVersion < 0x0300)
        return;
    if (in->dmFields & DM_ORIENTATION)
        dm->dmOrientation = in->dmOrientation;
    if (in->dmFields & DM_PAPERSIZE)
        dm->dmPaperSize = in->dmPaperSize;
    if (in->dmFields & DM_COPIES)
        dm->dmCopies = in->dmCopies;
    if (in->dmFields & DM_PRINTQUALITY) {
        dm->dmPrintQuality = in->dmPrintQuality;
        dm->dmYResolution = in->dmSize >= 64 ? in->dmYResolution : 0;
    }
    if (in->dmDriverExtra >= sizeof dm->options && in->dmSize == sizeof *dm - sizeof dm->options
            && in->dmDriverVersion == dm->dmDriverVersion)
        dm->options = in->options;
    sane(dm, drv_model(device));
}

/** @brief Enable's settings: WIN.INI's, with init's fields over them. */
void dm_take(LPDEVMODE dm, LPCSTR device, LPCSTR port, LPDEVMODE init)
{
    dm_read(dm, device, port);
    dm_merge(dm, init, device);
}

/* ---- the setup dialog ---- */

#define ID_PAPER 100
#define ID_PORTRAIT 101
#define ID_LANDSCAPE 102
#define ID_COPIES 103
#define ID_QUALITY 104
#define ID_OEM 105
#define ID_FORMFEED 106

static LPDEVMODE dlg_dm;                /* the settings the dialog shows */
static const MODEL *dlg_m;

/** @brief The setup dialog's procedure. */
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
        if (dlg_m->nq > 1) {
            for (i = 0; i < dlg_m->nq; i++)
                SendDlgItemMessage(h, ID_QUALITY, CB_ADDSTRING, 0, (DWORD)(LPCSTR)dlg_m->q[i].name);
            SendDlgItemMessage(h, ID_QUALITY, CB_SETCURSEL, quality_no(dlg_dm, dlg_m), 0);
        }
        if (dlg_m->landscape)
            CheckRadioButton(h, ID_PORTRAIT, ID_LANDSCAPE,
                             dlg_dm->dmOrientation == DMORIENT_LANDSCAPE ? ID_LANDSCAPE : ID_PORTRAIT);
        if (dlg_m->options & OPT_OEM)
            CheckDlgButton(h, ID_OEM, (dlg_dm->options & OPT_OEM) != 0);
        if (dlg_m->options & OPT_FORMFEED)
            CheckDlgButton(h, ID_FORMFEED, (dlg_dm->options & OPT_FORMFEED) != 0);
        SetDlgItemInt(h, ID_COPIES, dlg_dm->dmCopies, FALSE);
        return TRUE;
    }
    if (m == WM_COMMAND && w == IDOK) {
        BOOL ok;
        WORD n;
        i = (int)SendDlgItemMessage(h, ID_PAPER, CB_GETCURSEL, 0, 0);
        if (i >= 0 && i < NPAPERS)
            dlg_dm->dmPaperSize = papers[i].id;
        if (dlg_m->nq > 1)
            set_quality(dlg_dm, dlg_m, (int)SendDlgItemMessage(h, ID_QUALITY, CB_GETCURSEL, 0, 0));
        if (dlg_m->landscape)
            dlg_dm->dmOrientation = IsDlgButtonChecked(h, ID_LANDSCAPE) ? DMORIENT_LANDSCAPE
                                                                        : DMORIENT_PORTRAIT;
        dlg_dm->options = 0;
        if ((dlg_m->options & OPT_OEM) && IsDlgButtonChecked(h, ID_OEM))
            dlg_dm->options |= OPT_OEM;
        if ((dlg_m->options & OPT_FORMFEED) && IsDlgButtonChecked(h, ID_FORMFEED))
            dlg_dm->options |= OPT_FORMFEED;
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
#define BS_AUTOCHECKBOX 0x03L

/**
 * @brief Shows the setup dialog on a DEVMODE: what the driver has, one
 *        thing below the other.
 * @return IDOK (dm changed) or IDCANCEL
 */
static int setup_dialog(WORD owner, LPDEVMODE dm, const MODEL *m)
{
    const DWORD ctl = WS_CHILD | WS_VISIBLE, tab = WS_CHILD | WS_VISIBLE | WS_TABSTOP;
    WORD g = GlobalAlloc(0x0042, 1024);
    LPBYTE t = g ? GlobalLock(g) : 0, p, count;
    FARPROC thunk;
    int r, y = 8, n = 0;
    if (!t)
        return IDCANCEL;
    *(DWORD __far *)t = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT;
    count = t + 4;
    *(short __far *)(t + 5) = 20;
    *(short __far *)(t + 7) = 20;
    *(short __far *)(t + 9) = 216;
    p = t + 13;
    *p++ = 0;
    *p++ = 0;
    p = tpl_str(p, m->title);
    *(short __far *)p = 8;
    p = tpl_str(p + 2, "MS Sans Serif");
    p = tpl_item(p, 6, y + 2, 40, 8, -1, ctl, 0x82, "&Paper:");
    p = tpl_item(p, 48, y, 106, 70, ID_PAPER, tab | WS_VSCROLL | CBS_DROPDOWNLIST, 0x85, "");
    n += 2;
    y += 18;
    if (m->nq > 1) {
        p = tpl_item(p, 6, y + 2, 40, 8, -1, ctl, 0x82, "&Quality:");
        p = tpl_item(p, 48, y, 106, 70, ID_QUALITY, tab | WS_VSCROLL | CBS_DROPDOWNLIST, 0x85, "");
        n += 2;
        y += 18;
    }
    if (m->landscape) {
        p = tpl_item(p, 6, y, 148, 24, -1, ctl | BS_GROUPBOX, 0x80, "Orientation");
        p = tpl_item(p, 12, y + 11, 60, 10, ID_PORTRAIT, tab | WS_GROUP | BS_AUTORADIOBUTTON, 0x80,
                     "P&ortrait");
        p = tpl_item(p, 82, y + 11, 60, 10, ID_LANDSCAPE, ctl | BS_AUTORADIOBUTTON, 0x80, "&Landscape");
        n += 3;
        y += 30;
    }
    if (m->options & OPT_OEM) {
        p = tpl_item(p, 6, y, 148, 10, ID_OEM, tab | WS_GROUP | BS_AUTOCHECKBOX, 0x80,
                     "&The printer has the DOS characters");
        n++;
        y += 13;
    }
    if (m->options & OPT_FORMFEED) {
        p = tpl_item(p, 6, y, 148, 10, ID_FORMFEED, tab | WS_GROUP | BS_AUTOCHECKBOX, 0x80,
                     "&Form feed at the end of a page");
        n++;
        y += 16;
    }
    p = tpl_item(p, 6, y + 2, 40, 8, -1, ctl | WS_GROUP, 0x82, "&Copies:");
    p = tpl_item(p, 48, y, 30, 12, ID_COPIES, tab | WS_BORDER, 0x81, "");
    p = tpl_item(p, 164, 6, 46, 14, IDOK, tab | WS_GROUP | BS_DEFPUSHBUTTON, 0x80, "OK");
    tpl_item(p, 164, 24, 46, 14, IDCANCEL, tab, 0x80, "Cancel");
    *count = (BYTE)(n + 4);
    *(short __far *)(t + 11) = y + 20;
    GlobalUnlock(g);
    dlg_dm = dm;
    dlg_m = m;
    thunk = MakeProcInstance((FARPROC)setup_proc, hInst);
    r = DialogBoxIndirectParam(hInst, g, owner, thunk, 0);
    FreeProcInstance(thunk);
    GlobalFree(g);
    return r == IDOK ? IDOK : IDCANCEL;
}

/* ---- the entries ---- */

/**
 * @brief Reads, changes, asks for and keeps the settings (ExtDeviceMode, ordinal 90).
 * @param mode DM_* bits; 0 asks the DEVMODE's size
 * @return the size (mode 0), IDOK or IDCANCEL
 */
short __far __pascal __loadds ExtDeviceMode(WORD owner, WORD hdrv, LPDEVMODE out, LPSTR device,
                                            LPSTR port, LPDEVMODE in, LPSTR profile, WORD mode)
{
    DEVMODE dm;
    int r = IDOK;
    (void)hdrv, (void)profile;
    if (!mode)
        return sizeof(DEVMODE);
    dm_read(&dm, device, port);
    if (mode & DM_MODIFY)
        dm_merge(&dm, in, device);
    if (mode & DM_PROMPT)
        r = setup_dialog(owner, &dm, drv_model(device));
    if (r == IDOK && (mode & DM_UPDATE))
        dm_write(&dm, device, port);
    if (r == IDOK && (mode & DM_COPY) && out)
        mem_copy(out, &dm, sizeof dm);
    return r;
}

/** @brief The setup dialog, its result kept (DeviceMode, ordinal 13).
 *  @return TRUE when OK was chosen */
short __far __pascal __loadds DeviceMode(WORD owner, WORD hdrv, LPSTR device, LPSTR port)
{
    return ExtDeviceMode(owner, hdrv, 0, device, port, 0, 0, DM_PROMPT | DM_UPDATE) == IDOK;
}

/** @brief What the device can do (DeviceCapabilities, ordinal 91).
 *  @return the count or value; -1 for an index not known */
DWORD __far __pascal __loadds DeviceCapabilities(LPSTR device, LPSTR port, WORD index, LPSTR out,
                                                 LPDEVMODE dm)
{
    const MODEL *m = drv_model(device);
    int i;
    (void)port, (void)dm;
    switch (index) {
    case 1:                             /* DC_FIELDS */
        return DM_ORIENTATION | DM_PAPERSIZE | DM_COPIES | DM_PRINTQUALITY;
    case 2:                             /* DC_PAPERS */
        for (i = 0; out && i < NPAPERS; i++)
            ((WORD __far *)out)[i] = papers[i].id;
        return NPAPERS;
    case 3:                             /* DC_PAPERSIZE: tenths of a millimetre */
        for (i = 0; out && i < NPAPERS; i++) {
            ((LPPOINT)out)[i].x = (short)(papers[i].w * 254L / 72);
            ((LPPOINT)out)[i].y = (short)(papers[i].h * 254L / 72);
        }
        return NPAPERS;
    case 4:                             /* DC_MINEXTENT */
        return MAKELONG(2099, 2794);
    case 5:                             /* DC_MAXEXTENT */
        return MAKELONG(3778, 3556);
    case 6: case 7: case 12: case 14:   /* DC_BINS, DUPLEX, BINNAMES, FILEDEPENDENCIES */
        return 0;
    case 8:                             /* DC_SIZE */
        return sizeof(DEVMODE) - 2;
    case 9:                             /* DC_EXTRA */
        return 2;
    case 10:                            /* DC_VERSION */
        return DM_SPECVERSION;
    case 11:                            /* DC_DRIVER */
        return 0x0100;
    case 13:                            /* DC_ENUMRESOLUTIONS */
        for (i = 0; out && i < m->nq; i++) {
            ((long __far *)out)[2 * i] = m->q[i].x;
            ((long __far *)out)[2 * i + 1] = m->q[i].y;
        }
        return m->nq;
    case 15:                            /* DC_TRUETYPE: DCTT_BITMAP */
        return 1;
    case 16:                            /* DC_PAPERNAMES */
        for (i = 0; out && i < NPAPERS; i++)
            lstrcpy(out + i * 64, papers[i].name);
        return NPAPERS;
    case 17:                            /* DC_ORIENTATION */
        return m->landscape ? 90 : 0;
    case 18:                            /* DC_COPIES */
        return 999;
    }
    return (DWORD)-1L;
}
