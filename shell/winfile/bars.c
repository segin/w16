/**
 * @file bars.c
 * @brief w16 File Manager, the look of Windows for Workgroups 3.11's: the
 * toolbar with the drive box, the one drive bar under it, the status bar
 * with the menus' help, by COMMCTRL.DLL (shell/commctrl).
 *
 * On when SYSTEM.INI has not [w16] FileManagerWfW=0 and COMMCTRL.DLL can
 * be loaded; without it File Manager is Windows 3.1's (g_wfw, tests/
 * wfobs.sh, tests/dropin.sh). Observed on WfW 3.11 (obs WW1-WW5, WN1-WN3):
 * the toolbar's window has ID 3000, the status bar 3001, the drive box
 * (a drop-down list in the toolbar, 8 pixels in and 2 down, 205 wide)
 * 3002; the drive bar, now the frame's child, overlaps the toolbar's
 * bottom line, the MDI client the drive bar's. The buttons and Customize
 * Toolbar's choice: `pool`; what the program shows first: `first`. The
 * toolbar is kept in WINFILE.INI [Settings] when it has been changed:
 * AddOns= (the extensions' names), NumButtons= and ToolbarWindow=.
 */
#include "winfile.h"

#define ID_TOOLBAR          3000
#define ID_STATUS           3001
#define ID_DRIVEBOX         3002
#define DRIVEBOX_X          8
#define DRIVEBOX_CX         205
#define SEP_FIRST           (DRIVEBOX_CX + 8)   /* the place of the drive box */

/* COMMCTRL.DLL's interface (shell/commctrl/cc.h) */
typedef struct {
    int iBitmap, idCommand;
    BYTE fsState, fsStyle;
    int iString;
} TBBUTTON, FAR *LPTBBUTTON;
#define TBSTATE_CHECKED     0x01
#define TBSTATE_ENABLED     0x04
#define TBSTATE_HIDDEN      0x08
#define TBSTYLE_SEP         0x01
#define TB_ENABLEBUTTON     (WM_USER + 1)
#define TB_CHECKBUTTON      (WM_USER + 2)
#define TB_ADDBITMAP        (WM_USER + 19)
#define TB_ADDBUTTONS       (WM_USER + 20)
#define TB_INSERTBUTTON     (WM_USER + 21)
#define TB_DELETEBUTTON     (WM_USER + 22)
#define TB_GETBUTTON        (WM_USER + 23)
#define TB_BUTTONCOUNT      (WM_USER + 24)
#define TB_COMMANDTOINDEX   (WM_USER + 25)
#define TB_SAVERESTORE      (WM_USER + 26)
#define TB_CUSTOMIZE        (WM_USER + 27)
#define TBN_BEGINDRAG       0x0201
#define TBN_ENDDRAG         0x0203
#define TBN_ADJUSTINFO      0x0205
#define TBN_RESET           0x0207
#define TBN_QUERYINSERT     0x0208
#define TBN_QUERYDELETE     0x0209
#define TBN_TOOLBARCHANGE   0x020A
#define TBN_CUSTHELP        0x020B
#define SB_SETTEXT          (WM_USER + 1)
#define SB_SETPARTS         (WM_USER + 4)
typedef HWND (WINAPI *CREATETB)(HWND, DWORD, WORD, int, HINSTANCE, WORD, LPTBBUTTON, int);
typedef HWND (WINAPI *CREATESB)(LONG, LPCSTR, HWND, WORD);
typedef void (WINAPI *MENUHELP)(WORD, WPARAM, LPARAM, HMENU, HINSTANCE, HWND, WORD FAR *);

BOOL g_wfw;                             /* WfW 3.11's look */
BOOL g_toolbar = TRUE, g_drivebar = TRUE, g_newwinnet = TRUE;
HWND g_drives;                          /* the drive bar */
static HINSTANCE cc;
static CREATETB create_tb;
static CREATESB create_sb;
static MENUHELP menu_help;
static HWND tb, sb, box;
static HBITMAP small;                   /* the drive box's pictures (tools/mkwftool.py) */
static HFONT box_font;
static int parts;                       /* the status bar's */
int g_bardrive = -1;                    /* the drive the bars show: the active
                                           directory window's, or the last one's */

/* the pictures' order in the bitmap is tools/mkwftool.py's */
static const struct { int cmd, pic; } pool[] = {
    { IDM_MOVE, 12 }, { IDM_COPY, 11 }, { IDM_DELETE, 13 }, { IDM_RENAME, 14 }, { IDM_ATTRIBS, 15 },
    { IDM_PRINT, 16 }, { IDM_MAKEDIR, 17 }, { IDM_SEARCH, 18 }, { IDM_SELECT, 19 },
    { IDM_CONNECT, 0 }, { IDM_DISCONNECT, 1 }, { IDM_CONNECTIONS, 0 },
    { IDM_SHAREAS, 2 }, { IDM_STOPSHARE, 3 },
    { IDM_VNAME, 4 }, { IDM_VDETAILS, 5 }, { IDM_VOTHER, 20 },
    { IDM_BYNAME, 6 }, { IDM_BYTYPE, 7 }, { IDM_BYSIZE, 8 }, { IDM_BYDATE, 9 }, { IDM_VINCLUDE, 21 },
    { IDM_FONT, 22 }, { IDW_NEWWINDOW, 10 }, { IDW_CASCADE, 23 }, { IDW_TILEHORZ, 24 }, { IDW_TILEVERT, 26 },
    { IDW_HELPINDEX, 25 },
};
#define NPOOL       ((int)(sizeof pool / sizeof pool[0]))
#define NPICS       27

/* the first buttons; 0 a separator */
static const int first[] = {
    IDM_CONNECT, IDM_DISCONNECT, 0, IDM_SHAREAS, IDM_STOPSHARE, 0,
    IDM_VNAME, IDM_VDETAILS, 0, IDM_BYNAME, IDM_BYTYPE, IDM_BYSIZE, IDM_BYDATE,
};
#define NFIRST      ((int)(sizeof first / sizeof first[0]))

/** @brief Whether to have WfW's look, COMMCTRL.DLL loaded for it. */
void bars_init(void)
{
    UINT mode;
    if (!GetPrivateProfileInt("w16", "FileManagerWfW", 1, "SYSTEM.INI"))
        return;
    mode = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    cc = LoadLibrary("COMMCTRL.DLL");
    SetErrorMode(mode);
    if (cc < HINSTANCE_ERROR) {
        cc = NULL;
        return;
    }
    create_tb = (CREATETB)GetProcAddress(cc, MAKEINTRESOURCE(7));
    create_sb = (CREATESB)GetProcAddress(cc, MAKEINTRESOURCE(6));
    menu_help = (MENUHELP)GetProcAddress(cc, MAKEINTRESOURCE(2));
    g_wfw = create_tb && create_sb && menu_help;
}

void bars_free(void)
{
    if (small)
        DeleteObject(small);
    small = NULL;
    if (box_font)
        DeleteObject(box_font);
    box_font = NULL;
    if (cc)
        FreeLibrary(cc);
    cc = NULL;
}

/* ---- the buttons ---- */

/** @brief Whether a command is there: the network's only with a network
 *  that has it. */
static BOOL there(int cmd)
{
    switch (cmd) {
    case IDM_CONNECT:
    case IDM_DISCONNECT:
        return net_has(NET_CONNECT);
    case IDM_CONNECTIONS:
        return net_has(NET_CONNECTIONS);
    case IDM_SHAREAS:
    case IDM_STOPSHARE:
        return net_has(NET_SHARE);
    }
    return TRUE;
}

/** @brief A button of the pool. @return FALSE if it has none for cmd */
static BOOL button(int cmd, LPTBBUTTON b)
{
    int i;
    b->fsState = TBSTATE_ENABLED;
    b->fsStyle = 0;
    b->iString = -1;
    b->idCommand = cmd;
    b->iBitmap = 0;
    for (i = 0; i < NPOOL; i++)
        if (pool[i].cmd == cmd) {
            b->iBitmap = pool[i].pic;
            return TRUE;
        }
    return FALSE;
}

static void separator(int at, int width, BYTE state)
{
    TBBUTTON b;
    b.iBitmap = width;
    b.idCommand = 0;
    b.fsState = state;
    b.fsStyle = TBSTYLE_SEP;
    b.iString = -1;
    SendMessage(tb, TB_INSERTBUTTON, at, (LPARAM)(LPTBBUTTON)&b);
}

/** @brief The first buttons, after the drive box's place: without a
 *  network its buttons stay away or hidden, and so do their separators
 *  (WINFILE.INI then has CD00 CE00 FEFF FEFF: obs WW2). */
static void first_buttons(void)
{
    int i, at;
    TBBUTTON b;
    while (SendMessage(tb, TB_BUTTONCOUNT, 0, 0))
        SendMessage(tb, TB_DELETEBUTTON, 0, 0);
    separator(0, SEP_FIRST, TBSTATE_ENABLED);
    for (i = 0; i < NFIRST; i++) {
        at = (int)SendMessage(tb, TB_BUTTONCOUNT, 0, 0);
        if (!first[i]) {
            BOOL on = i == 2 ? net_has(NET_CONNECT) : i == 5 ? net_has(NET_SHARE) : TRUE;
            separator(at, 0, on ? TBSTATE_ENABLED : TBSTATE_HIDDEN | TBSTATE_ENABLED);
            continue;
        }
        if ((first[i] == IDM_SHAREAS || first[i] == IDM_STOPSHARE) && !there(first[i]))
            continue;
        button(first[i], &b);
        if (!there(first[i]))
            b.fsState |= TBSTATE_HIDDEN;
        SendMessage(tb, TB_INSERTBUTTON, at, (LPARAM)(LPTBBUTTON)&b);
    }
    ext_buttons();
}

/** @brief An extension's buttons at the end (ext.c, FMEVENT_TOOLBARLOAD).
 *  @param inst the extension, id its bitmap, or inst 0 and id a bitmap
 *  @return the place of its first picture */
int bars_addbitmap(int n, HINSTANCE inst, WORD id)
{
    return (int)SendMessage(tb, TB_ADDBITMAP, n, MAKELONG(inst, id));
}

void bars_addbutton(int cmd, int pic, BYTE style)
{
    TBBUTTON b;
    int at = (int)SendMessage(tb, TB_BUTTONCOUNT, 0, 0);
    if (style & TBSTYLE_SEP) {
        separator(at, 0, TBSTATE_ENABLED);
        return;
    }
    if (SendMessage(tb, TB_COMMANDTOINDEX, cmd, 0) >= 0)
        return;
    b.iBitmap = pic;
    b.idCommand = cmd;
    b.fsState = TBSTATE_ENABLED;
    b.fsStyle = style;
    b.iString = -1;
    SendMessage(tb, TB_INSERTBUTTON, at, (LPARAM)(LPTBBUTTON)&b);
}

/** @brief Takes away the buttons of commands lo to hi (an extension that
 *  goes). */
void bars_dropbuttons(int lo, int hi)
{
    int i = (int)SendMessage(tb, TB_BUTTONCOUNT, 0, 0);
    TBBUTTON b;
    while (--i > 0) {
        SendMessage(tb, TB_GETBUTTON, i, (LPARAM)(LPTBBUTTON)&b);
        if (!(b.fsStyle & TBSTYLE_SEP) && b.idCommand >= lo && b.idCommand <= hi)
            SendMessage(tb, TB_DELETEBUTTON, i, 0);
    }
}

/** @brief Saves the buttons in WINFILE.INI, or takes them from there. The
 *  drive box's place is not among them. */
static BOOL saved(BOOL save)
{
    static LPCSTR where[2] = { INI_SETTINGS, INI_FILE };
    LRESULT r;
    int i;
    TBBUTTON b;
    if (save) {
        char t[256];
        ext_names(t, sizeof t);
        ini_write_str("AddOns", t);
        SendMessage(tb, TB_DELETEBUTTON, 0, 0);
        SendMessage(tb, TB_SAVERESTORE, TRUE, (LPARAM)(LPSTR FAR *)where);
        separator(0, SEP_FIRST, TBSTATE_ENABLED);
        return TRUE;
    }
    r = SendMessage(tb, TB_SAVERESTORE, FALSE, (LPARAM)(LPSTR FAR *)where);
    if (!r)
        return FALSE;
    separator(0, SEP_FIRST, TBSTATE_ENABLED);
    /* a network that came or went since */
    for (i = (int)SendMessage(tb, TB_BUTTONCOUNT, 0, 0) - 1; i > 0; i--) {
        SendMessage(tb, TB_GETBUTTON, i, (LPARAM)(LPTBBUTTON)&b);
        if (b.fsStyle & TBSTYLE_SEP) {
            if ((b.fsState & TBSTATE_HIDDEN) && net_has(NET_CONNECT)) {
                SendMessage(tb, TB_DELETEBUTTON, i, 0);
                separator(i, 0, TBSTATE_ENABLED);
            }
        } else if (!there(b.idCommand)) {
            SendMessage(tb, WM_USER + 4 /* TB_HIDEBUTTON */, b.idCommand, 1);
        }
    }
    return TRUE;
}

/** @brief A command's name for Customize Toolbar: its menu's and its own
 *  text, "File - Move...".
 *  @return FALSE if the menus do not have it */
static BOOL cmd_name(int cmd, LPSTR out, int n)
{
    HMENU bar = GetMenu(g_frame);
    char m[40], t[80];
    int i, k, j, p = 0;
    for (i = 0; i < GetMenuItemCount(bar); i++) {
        HMENU sub = GetSubMenu(bar, i);
        if (!sub)
            continue;
        for (k = 0; k < GetMenuItemCount(sub); k++) {
            if (GetMenuItemID(sub, k) != (UINT)cmd)
                continue;
            GetMenuString(bar, i, m, sizeof m, MF_BYPOSITION);
            GetMenuString(sub, k, t, sizeof t, MF_BYPOSITION);
            for (j = 0; m[j] && p < n - 1; j++)
                if (m[j] != '&')
                    out[p++] = m[j];
            out[p] = 0;
            s_cat(out, " - ", n);
            p = s_len(out);
            for (j = 0; t[j] && t[j] != '\t' && p < n - 1; j++)
                if (t[j] != '&')
                    out[p++] = t[j];
            out[p] = 0;
            return TRUE;
        }
    }
    return FALSE;
}

/** @brief TBN_ADJUSTINFO: the i-th button there is to choose from (ours,
 *  then the extensions'), a TBBUTTON and its name in global memory. */
static HGLOBAL adjust_info(int i)
{
    static HGLOBAL h;                   /* (the library does not free it) */
    TBBUTTON b;
    char name[128];
    int k;
    LPTBBUTTON p;
    if (h)
        GlobalFree(h);
    h = NULL;
    name[0] = 0;
    for (k = 0; k < NPOOL; k++)
        if (there(pool[k].cmd) && cmd_name(pool[k].cmd, name, sizeof name) && i-- == 0)
            break;
    if (k < NPOOL) {
        button(pool[k].cmd, &b);
    } else {
        int cmd, pic;
        BYTE style;
        if (!ext_button(i, &cmd, &pic, &style, name, sizeof name))
            return NULL;
        b.iBitmap = pic;
        b.idCommand = cmd;
        b.fsState = TBSTATE_ENABLED;
        b.fsStyle = style;
        b.iString = -1;
    }
    h = GlobalAlloc(GMEM_MOVEABLE, sizeof b + s_len(name) + 1);
    if (!h)
        return NULL;
    p = (LPTBBUTTON)GlobalLock(h);
    *p = b;
    lstrcpy((LPSTR)(p + 1), name);
    GlobalUnlock(h);
    return h;
}

/* ---- the drive box ---- */

/** @brief A drive as the box and the windows' titles name it: its volume
 *  label in brackets, a network drive's resource; "" for a disk drive
 *  whose disk nobody looked at.
 *  @param look read a disk's label too */
void drive_name(int drive, LPSTR out, int n, BOOL look)
{
    int k = drive_index(drive);
    char t[16];
    out[0] = 0;
    if (k >= 0 && g_drivepic[k] == BM_DRVCDROM) {
        s_cpy(out, load_str(IDS_CDROM), n);
        return;
    }
    if (net_connection(drive, out, n))
        return;
    if (k < 0 || (g_drivepic[k] == BM_DRVFLOPPY && !look))
        return;
    volume_label(drive, t, sizeof t);
    if (t[0]) {
        s_cpy(out, "[", n);
        s_cat(out, t, n);
        s_cat(out, "]", n);
    }
}

static void box_text(int i, LPSTR t, int n)
{
    char v[80];
    BOOL off;
    drive_name(g_drivelist[i], v, sizeof v, FALSE);
    t[0] = (char)('A' + g_drivelist[i]);
    t[1] = ':';
    t[2] = 0;
    off = g_drivepic[i] == BM_DRVFLOPPY;
    if (!off)
        s_cat(t, " ", n);
    s_cat(t, v, n);
}

/** @brief The box filled with the drives there are. */
void bars_drives(void)
{
    int i;
    char t[96];
    if (!g_wfw || !box)
        return;
    SendMessage(box, WM_SETREDRAW, FALSE, 0);
    SendMessage(box, CB_RESETCONTENT, 0, 0);
    for (i = 0; i < g_ndrives; i++) {
        box_text(i, t, sizeof t);
        SendMessage(box, CB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
    }
    SendMessage(box, CB_SETCURSEL, drive_index(g_bardrive), 0);
    SendMessage(box, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(box, NULL, TRUE);
    InvalidateRect(g_drives, NULL, TRUE);
}

/** @brief The bitmap of small drives, its magenta made the window colour. */
static void load_small(void)
{
    HRSRC r = FindResource(g_hinst, MAKEINTRESOURCE(IDB_TOOLS), RT_BITMAP);
    HGLOBAL h;
    LPBITMAPINFOHEADER bi;
    DWORD FAR *pal;
    HDC dc;
    if (small)
        DeleteObject(small);
    small = NULL;
    if (!r || !(h = LoadResource(g_hinst, r)))
        return;
    bi = (LPBITMAPINFOHEADER)LockResource(h);
    if (bi) {
        dc = GetDC(NULL);
        pal = (DWORD FAR *)((LPBYTE)bi + (WORD)bi->biSize);
        /* a mask is made of it: drawn over any ground (box_draw) */
        small = CreateDIBitmap(dc, bi, CBM_INIT, (LPBYTE)(pal + 16), (LPBITMAPINFO)bi, DIB_RGB_COLORS);
        ReleaseDC(NULL, dc);
        UnlockResource(h);
    }
    FreeResource(h);
}

static void box_draw(const DRAWITEMSTRUCT FAR *d)
{
    char t[96];
    RECT r = d->rcItem;
    BOOL hot = (d->itemState & ODS_SELECTED) != 0;
    TEXTMETRIC tm;
    HFONT of;
    HDC sd, md;
    HBITMAP mono, so, mo;
    int y, k;
    if ((int)d->itemID < 0 || (int)d->itemID >= g_ndrives)
        return;
    SendMessage(box, CB_GETLBTEXT, d->itemID, (LPARAM)(LPSTR)t);
    of = SelectObject(d->hDC, box_font);
    GetTextMetrics(d->hDC, &tm);
    SetTextColor(d->hDC, GetSysColor(hot ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
    SetBkColor(d->hDC, GetSysColor(hot ? COLOR_HIGHLIGHT : COLOR_WINDOW));
    ExtTextOut(d->hDC, r.left + 24, r.top + (r.bottom - r.top - tm.tmHeight) / 2, ETO_OPAQUE | ETO_CLIPPED, &r, t,
               s_len(t), NULL);
    SelectObject(d->hDC, of);
    /* the picture: magenta lets the ground through */
    k = g_drivepic[d->itemID] * 16;
    y = r.top + (r.bottom - r.top - 10) / 2;
    if (small) {
        sd = CreateCompatibleDC(d->hDC);
        md = CreateCompatibleDC(d->hDC);
        so = SelectObject(sd, small);
        mono = CreateBitmap(16, 10, 1, 1, NULL);
        mo = SelectObject(md, mono);
        SetBkColor(sd, RGB(255, 0, 255));
        BitBlt(md, 0, 0, 16, 10, sd, k, 15, SRCCOPY);
        SetTextColor(d->hDC, RGB(0, 0, 0));
        SetBkColor(d->hDC, RGB(255, 255, 255));
        BitBlt(d->hDC, r.left + 4, y, 16, 10, sd, k, 15, SRCINVERT);
        BitBlt(d->hDC, r.left + 4, y, 16, 10, md, 0, 0, SRCAND);
        BitBlt(d->hDC, r.left + 4, y, 16, 10, sd, k, 15, SRCINVERT);
        SelectObject(md, mo);
        SelectObject(sd, so);
        DeleteObject(mono);
        DeleteDC(md);
        DeleteDC(sd);
    }
}

/** @brief A drive of the drive bar: narrower than 3.1's (obs WW1: 23
 *  pixels, a drive every 42). */
void bars_drawdrive(HDC dc, int x, int y, int pic)
{
    HDC sd;
    HBITMAP o;
    if (!small)
        return;
    sd = CreateCompatibleDC(dc);
    o = SelectObject(sd, small);
    BitBlt(dc, x, y, CX_BARDRIVE, CY_DRIVEBM, sd, pic * CX_BARDRIVE, 25, SRCCOPY);
    SelectObject(sd, o);
    DeleteDC(sd);
}

/* ---- making them, their places ---- */

void bars_create(void)
{
    LOGFONT lf;
    HDC dc;
    ini_font(&lf);
    /* the box's font stays MS Sans Serif 8 whatever the lists' */
    dc = GetDC(NULL);
    lf.lfHeight = -MulDiv(8, GetDeviceCaps(dc, LOGPIXELSY), 72);
    ReleaseDC(NULL, dc);
    lf.lfWeight = FW_NORMAL;
    lf.lfItalic = 0;
    s_cpy(lf.lfFaceName, "MS Sans Serif", sizeof lf.lfFaceName);
    box_font = CreateFontIndirect(&lf);
    load_small();
    g_dxdrive = 42;
    g_drives = CreateWindow("WFS_Drives", NULL, WS_CHILD | WS_BORDER | (g_drivebar ? WS_VISIBLE : 0), 0, 0, 0, 0,
                            g_frame, NULL, g_hinst, NULL);
    /* CCS_TOP | CCS_ADJUSTABLE */
    tb = create_tb(g_frame, WS_CHILD | WS_BORDER | 0x21 | (g_toolbar ? WS_VISIBLE : 0), ID_TOOLBAR, NPICS, g_hinst,
                   IDB_TOOLS, NULL, 0);
    sb = create_sb(WS_CHILD | WS_BORDER | (g_statusbar ? WS_VISIBLE : 0), "", g_frame, ID_STATUS);
    if (tb) {
        box = CreateWindow("ComboBox", NULL, WS_CHILD | WS_VISIBLE | WS_VSCROLL | CBS_DROPDOWNLIST |
                           CBS_OWNERDRAWFIXED | CBS_HASSTRINGS, DRIVEBOX_X, 2, DRIVEBOX_CX, 203, tb,
                           (HMENU)ID_DRIVEBOX, g_hinst, NULL);
        if (box)
            SendMessage(box, WM_SETFONT, (WPARAM)box_font, 0);
    }
    bars_drives();
}

/** @brief The buttons, once the menus and extensions are there: those kept
 *  in WINFILE.INI, else the first ones. */
void bars_buttons(void)
{
    if (tb && !saved(FALSE))
        first_buttons();
}

/** @brief The bars and the MDI client in the frame. */
void bars_layout(void)
{
    RECT c, r;
    int y = -1, bottom;
    GetClientRect(g_frame, &c);
    if (tb) {
        SendMessage(tb, WM_SIZE, 0, 0);
        ShowWindow(tb, g_toolbar ? SW_SHOWNA : SW_HIDE);
        if (g_toolbar) {
            GetWindowRect(tb, &r);
            y += r.bottom - r.top - 1;
        }
    }
    MoveWindow(g_drives, -1, y, c.right + 2, drives_height() + 1, TRUE);
    ShowWindow(g_drives, g_drivebar ? SW_SHOWNA : SW_HIDE);
    if (g_drivebar)
        y += drives_height();
    bottom = c.bottom + 1;
    if (sb) {
        SendMessage(sb, WM_SIZE, 0, 0);
        ShowWindow(sb, g_statusbar ? SW_SHOWNA : SW_HIDE);
        if (g_statusbar) {
            GetWindowRect(sb, &r);
            bottom = c.bottom + 1 - (r.bottom - r.top) + 1;
        }
    }
    MoveWindow(g_mdi, -1, y, c.right + 2, max(bottom - y, 0), TRUE);
    /* the windows' captions too: what a bar covered is not all painted by
       the move */
    RedrawWindow(g_mdi, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

/* ---- what they show ---- */

static void enable(int cmd, BOOL on)
{
    SendMessage(tb, TB_ENABLEBUTTON, cmd, MAKELONG(on != 0, 0));
}

static void press(int cmd, BOOL on)
{
    SendMessage(tb, TB_CHECKBUTTON, cmd, MAKELONG(on != 0, 0));
}

/** @brief A number of bytes in three digits: "999 bytes", "0.97KB",
 *  "10.0KB", "976KB", "1.00MB" (cut, not rounded; obs WW5). */
LPSTR s_size(LPSTR out, DWORD n)
{
    static const char unit[] = "KMG";
    DWORD part = 0;
    int u = -1;
    char dec[4], t[8];
    if (n < 1000) {
        wsprintf(out, load_str(IDS_NBYTES), n);
        return out;
    }
    while (n >= 1000 && u < 2) {
        part = n & 1023;
        n >>= 10;
        u++;
    }
    part = part * 1000 / 1024;
    GetProfileString("intl", "sDecimal", ".", dec, sizeof dec);
    if (n >= 100)
        wsprintf(out, "%ld", n);
    else if (n >= 10)
        wsprintf(out, "%ld%s%ld", n, (LPSTR)dec, part / 100);
    else
        wsprintf(out, "%ld%s%02ld", n, (LPSTR)dec, part / 10);
    t[0] = unit[u];
    t[1] = 'B';
    t[2] = 0;
    lstrcat(out, t);
    return out;
}

/** @brief The status bar's texts for the active window. */
static void status_texts(LPDIRWIN d, HWND active, LPSTR left, LPSTR mid, LPSTR right)
{
    char a[24], b[24], u[24];
    left[0] = mid[0] = right[0] = 0;
    if (is_search(active)) {
        wsprintf(left, load_str(IDS_FOUND), g_found);
        return;
    }
    if (!d)
        return;
    if (d->stleft == ST_SELECTED) {
        DWORD bytes;
        LPDENTRY one;
        int n = dir_selected_one(d, &bytes, &one);
        if (n == 1 && one && !(one->attr & ATTR_DIR)) {
            fmt_date(a, one->date);
            fmt_time(b, one->time);
            wsprintf(left, "%s, %s %s", (LPSTR)s_size(u, bytes), (LPSTR)a, (LPSTR)b);
        } else {
            wsprintf(left, load_str(IDS_SELECTEDSIZE), n, (LPSTR)s_size(a, bytes));
        }
    } else if (d->stleft == ST_DRIVE) {
        DWORD fr, tot;
        BOOL ok = drive_free(d->drive, &fr, &tot) == 0;
        if (!ok && net_drive(d->drive)) {       /* 0 bytes, says WfW's (obs FN1) */
            fr = tot = 0;
            ok = TRUE;
        }
        if (ok)
            wsprintf(left, load_str(IDS_DRIVEFREESIZE), 'A' + d->drive, (LPSTR)s_size(a, fr), (LPSTR)s_size(b, tot));
    }
    if (d->panes != PANES_TREE || d->counted)
        wsprintf(mid, load_str(IDS_TOTALSIZE), d->nfiles, (LPSTR)s_size(a, d->bytes));
    /* the window's directory while the first part shows the drive, the one
       directory selected in the list, else nothing (obs FN8) */
    if (net_has(NET_SHARE) && d->stleft != ST_NONE) {
        char name[128], path[PATHLEN];
        s_cpy(path, d->path, sizeof path);
        if (d->stleft == ST_SELECTED) {
            DWORD bytes;
            LPDENTRY one;
            if (dir_selected_one(d, &bytes, &one) != 1 || !one || !(one->attr & ATTR_DIR))
                return;
            path_add(path, one->name, sizeof path);
        }
        if (net_sharename(path, name, sizeof name))
            wsprintf(right, load_str(IDS_SHAREDAS), (LPSTR)name);
        else
            s_cpy(right, load_str(IDS_NOTSHARED), 40);
    }
}

/** @brief The bars after a change: the texts, the buttons of the active
 *  window's view, the drive. */
void bars_update(void)
{
    HWND active = (HWND)LOWORD(SendMessage(g_mdi, WM_MDIGETACTIVE, 0, 0));
    LPDIRWIN d = dirwin_of(active);
    char left[96], mid[96], right[180];
    BOOL search = is_search(active);
    int i, p[3], n;
    if (!sb || !tb)
        return;
    n = net_has(NET_SHARE) ? 3 : 2;
    if (n != parts) {
        TEXTMETRIC tm;
        HDC dc = GetDC(sb);
        HFONT of = SelectObject(dc, (HFONT)SendMessage(sb, WM_GETFONT, 0, 0));
        GetTextMetrics(dc, &tm);
        SelectObject(dc, of);
        ReleaseDC(sb, dc);
        /* (216 and 384 with MS Sans Serif 10, 16 pixels high, on VGA) */
        p[0] = 8 + 13 * tm.tmHeight;
        p[1] = p[0] + 8 + 10 * tm.tmHeight;
        p[2] = -1;
        SendMessage(sb, SB_SETPARTS, n, (LPARAM)(LPVOID)p);
        parts = n;
    }
    status_texts(d, active, left, mid, right);
    SendMessage(sb, SB_SETTEXT, 0, (LPARAM)(LPSTR)left);
    SendMessage(sb, SB_SETTEXT, 1, (LPARAM)(LPSTR)mid);
    if (n == 3)
        SendMessage(sb, SB_SETTEXT, 2, (LPARAM)(LPSTR)right);
    if (d || search) {
        WORD v = d ? d->view & VIEW_DETAILMASK : search_getview();
        press(IDM_VNAME, v == VIEW_NAMEONLY);
        press(IDM_VDETAILS, v == VIEW_EVERYTHING);
        press(IDM_VOTHER, v != VIEW_NAMEONLY && v != VIEW_EVERYTHING);
    }
    if (d) {
        for (i = 0; i < 4; i++)
            press(IDM_BYNAME + i, d->sort == (WORD)(SORT_NAME + i));
        if (d->drive != g_bardrive) {
            g_bardrive = d->drive;
            SendMessage(box, CB_SETCURSEL, drive_index(g_bardrive), 0);
            InvalidateRect(g_drives, NULL, TRUE);
        }
    }
    for (i = IDM_BYNAME; i <= IDM_BYDATE; i++)
        enable(i, !search && (!d || d->panes != PANES_TREE));
    enable(IDM_VINCLUDE, !search);
    enable(IDM_DISCONNECT, net_drives());
    enable(IDM_STOPSHARE, net_shares());
}

/** @brief WM_MENUSELECT: the item's help in the status bar. */
void bars_menuselect(WPARAM wp, LPARAM lp)
{
    static WORD ids[] = { MH_BASE, MH_POPUPS, MH_WINDOWMENU, 0, MH_HELPMENU, 0, 0, 0 };
    HMENU bar = GetMenu(g_frame);
    char t[128];
    int n;
    if (!sb)
        return;
    if (LOWORD(lp) != 0xFFFF && !(LOWORD(lp) & (MF_SYSMENU | MF_SEPARATOR)) &&
        ((LOWORD(lp) & MF_POPUP) ? ext_popuphelp((HMENU)wp, t, sizeof t) :
                                   ext_help((int)wp, (HMENU)HIWORD(lp), t, sizeof t))) {
        SendMessage(sb, SB_SETTEXT, 255 | 0x100, (LPARAM)(LPSTR)t);
        SendMessage(sb, WM_USER + 9 /* SB_SIMPLE */, TRUE, 0);
        return;
    }
    /* the Window and Help menus are the last two, wherever they stand
       (extensions' menus and a maximised window's come before them) */
    n = GetMenuItemCount(bar);
    while (n > 0 && (!GetSubMenu(bar, n - 1) || GetMenuItemID(GetSubMenu(bar, n - 1), 0) != IDW_HELPINDEX))
        n--;
    if (n > 1) {
        ids[5] = (WORD)GetSubMenu(bar, n - 1);
        ids[3] = (WORD)GetSubMenu(bar, n - 2);
    }
    /* (a maximised window's system menu takes the first place) */
    ids[1] = MH_POPUPS - (GetSubMenu(bar, 0) && GetMenuItemID(GetSubMenu(bar, 0), 0) != IDM_OPEN ? 1 : 0);
    menu_help(WM_MENUSELECT, wp, lp, bar, g_hinst, sb, ids);
}

/** @brief A command's help while the mouse holds its button. */
static void button_help(int cmd, BOOL on)
{
    if (on)
        bars_menuselect((WPARAM)cmd, MAKELONG(0, GetMenu(g_frame)));
    else
        bars_menuselect(0, MAKELONG(0xFFFF, 0));
}

/** @brief WM_COMMAND from the toolbar or the drive box.
 *  @return TRUE if it was from one, with the answer in *res */
BOOL bars_command(WPARAM id, LPARAM lp, LRESULT FAR *res)
{
    if (!g_wfw)
        return FALSE;
    *res = 0;
    if (id == ID_DRIVEBOX && LOWORD(lp)) {
        int i;
        LPDIRWIN d = dirwin_of(active_dirwin());
        if (HIWORD(lp) == CBN_CLOSEUP ||
            (HIWORD(lp) == CBN_SELCHANGE && !SendMessage(box, CB_GETDROPPEDSTATE, 0, 0))) {
            i = (int)SendMessage(box, CB_GETCURSEL, 0, 0);
            if (d && HIWORD(lp) == CBN_CLOSEUP)
                SetFocus(d->hwnd);
            if (d && i >= 0 && i < g_ndrives && g_drivelist[i] != d->drive)
                treewin_set_drive(d, g_drivelist[i]);
            g_bardrive = -1;             /* what became of it */
            bars_update();
        }
        return TRUE;
    }
    if (id != ID_TOOLBAR || !HIWORD(lp))
        return FALSE;
    switch (HIWORD(lp)) {
    case TBN_BEGINDRAG:
        button_help(LOWORD(lp), TRUE);
        break;
    case TBN_ENDDRAG:
        button_help(0, FALSE);
        break;
    case TBN_ADJUSTINFO:
        *res = (LRESULT)(WORD)adjust_info(LOWORD(lp));
        break;
    case TBN_QUERYINSERT:
    case TBN_QUERYDELETE:
        /* not before the drive box's place, nor that */
        *res = LOWORD(lp) != 0;
        break;
    case TBN_RESET:
        first_buttons();
        bars_update();
        break;
    case TBN_TOOLBARCHANGE:
        saved(TRUE);
        bars_update();
        break;
    case TBN_CUSTHELP:
        WinHelp(g_frame, load_str(IDS_HELPFILE), HELP_CONTEXT, 5000L + IDM_TOOLBARCUST);
        break;
    }
    return TRUE;
}

/** @brief A key for the drive box (from the message loop: a drop-down list
 *  outside a dialog box closes by F4 only): Enter and Escape close it, Tab
 *  goes back to the window.
 *  @return TRUE if it was one */
BOOL bars_key(const MSG FAR *m)
{
    LPDIRWIN d;
    if (!g_wfw || m->message != WM_KEYDOWN || !box || (m->hwnd != box && GetFocus() != box))
        return FALSE;
    if (m->wParam != VK_ESCAPE && m->wParam != VK_RETURN && m->wParam != VK_TAB)
        return FALSE;
    if (m->wParam == VK_ESCAPE)
        SendMessage(box, CB_SETCURSEL, drive_index(g_bardrive), 0);
    if (SendMessage(box, CB_GETDROPPEDSTATE, 0, 0)) {
        SendMessage(box, CB_SHOWDROPDOWN, FALSE, 0);
    } else {
        d = dirwin_of(active_dirwin());
        if (d)
            SetFocus(d->hwnd);
    }
    return TRUE;
}

/** @brief The frame's owner-draw messages: the drive box's. */
BOOL bars_drawitem(UINT msg, LPARAM lp)
{
    if (!g_wfw)
        return FALSE;
    if (msg == WM_MEASUREITEM) {
        MEASUREITEMSTRUCT FAR *m = (MEASUREITEMSTRUCT FAR *)lp;
        if (m->CtlID != ID_DRIVEBOX)
            return FALSE;
        m->itemHeight = 16;
    } else {
        if (((DRAWITEMSTRUCT FAR *)lp)->CtlID != ID_DRIVEBOX)
            return FALSE;
        box_draw((DRAWITEMSTRUCT FAR *)lp);
    }
    return TRUE;
}

/** @brief Options > Customize Toolbar. */
void bars_customize(void)
{
    if (tb) {
        SendMessage(sb, SB_SETTEXT, 255 | 0x100, (LPARAM)load_str(IDS_CUSTOMIZING));
        SendMessage(sb, WM_USER + 9 /* SB_SIMPLE */, TRUE, 0);
        SendMessage(tb, TB_CUSTOMIZE, 0, 0);
        button_help(0, FALSE);
    }
}

/** @brief F2: the drive box dropped down. */
void bars_dropdrives(void)
{
    if (box && g_toolbar) {
        SetFocus(box);
        SendMessage(box, CB_SHOWDROPDOWN, TRUE, 0);
    }
}

/** @brief New system colours: the pictures again. */
void bars_colors(void)
{
    if (g_wfw) {
        load_small();
        if (tb)
            SendMessage(tb, WM_SYSCOLORCHANGE, 0, 0);
    }
}
