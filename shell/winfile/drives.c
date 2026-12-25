/*
 * drives.c - w16 File Manager: the drive bar (class WFS_Drives, child 1 of
 * a directory window, as wide as its client).
 *
 * Observed (WF1, VGA, MS Sans Serif 8): a drive every 44 pixels from x 4,
 * its picture (27 x 14) at y 4 and its letter, lower case, 4 pixels after
 * it; the current drive in a 1-pixel highlight-coloured frame from a pixel
 * after the drive's start, 42 x 20 at y 1; to the right of the last drive,
 * centred in the rest of the bar, the current drive's letter and volume
 * label ("C: [C_DRIVE]"). Ctrl+letter, a click, and the arrow keys with
 * the bar focused choose a drive.
 */
#include "winfile.h"

int g_ndrives;
BYTE g_drivelist[26];                   /* drive numbers, 0 = A: */
BYTE g_drivepic[26];                    /* BM_DRV* of each */

static char cls_drives[] = "WFS_Drives";

int g_dxdrive = 44;

/** @brief The directory window whose drives the bar shows: its parent, or
 *  in WfW's look, where the frame has the one bar, the active one. */
static LPDIRWIN bar_window(HWND w)
{
    return dirwin_of(g_wfw ? active_dirwin() : GetParent(w));
}

#define DRIVE_CLICK     1               /* the timer: a click, no double click */

int drive_index(int drive)
{
    int i;
    for (i = 0; i < g_ndrives; i++)
        if (g_drivelist[i] == drive)
            return i;
    return -1;
}

/** @brief Whether a drive is a network's that is not connected now. */
BOOL drive_away(int drive)
{
    int i = drive_index(drive);
    return i >= 0 && g_drivepic[i] == BM_DRVNETOFF;
}

/* MSCDEX (INT 2Fh 150Bh): is drive d (0 = A:) a CD-ROM? */
static BOOL is_cdrom(int d)
{
    WORD rax = 0, rbx = 0;
    _asm {
        mov ax, 150Bh
        xor bx, bx
        mov cx, d
        int 2Fh
        mov rax, ax
        mov rbx, bx
    }
    return rbx == 0xADAD && rax != 0;
}

/* the drives Windows knows (GetDriveType), A to Z; a remote one that
   MSCDEX has is a CD-ROM drive (observed on 3.1: StarOffice's CD as D:
   in DOSBox, GetDriveType DRIVE_REMOTE, the CD-ROM picture and
   "D: CD-ROM" in the drive bar, not its volume label) */
void drives_scan(void)
{
    int d;
    lfn_forget();
    g_ndrives = 0;
    for (d = 0; d < 26; d++) {
        UINT t = GetDriveType(d);
        BYTE pic;
        if (t == 0 || t == 1) {
            /* a connection on a letter DOS has no drive for: shown all the
               same in WfW's look (obs FN4) */
            char c[128];
            int k = net_connection(d, c, sizeof c);
            if (!k)
                continue;
            g_drivelist[g_ndrives] = (BYTE)d;
            g_drivepic[g_ndrives++] = k == 1 ? BM_DRVNET : BM_DRVNETOFF;
            continue;
        }
        switch (t) {
        case DRIVE_REMOVABLE:
            pic = BM_DRVFLOPPY;
            break;
        case DRIVE_REMOTE:
            pic = is_cdrom(d) ? BM_DRVCDROM : BM_DRVNET;
            /* WfW's look asks the network whose drive it is (DOSBox's Z:
               is nobody's: a hard disk, obs WW1); connected again later:
               its own picture */
            if (g_wfw && pic == BM_DRVNET) {
                char t[80];
                switch (net_connection(d, t, sizeof t)) {
                case 0:
                    pic = BM_DRVHARD;
                    break;
                case 2:
                    pic = BM_DRVNETOFF;
                    break;
                }
            }
            break;
        default:
            pic = BM_DRVHARD;
            break;
        }
        /* a drive DOS has as its own, but the network too (obs FN2) */
        if (pic == BM_DRVHARD) {
            char c[128];
            int k = net_connection(d, c, sizeof c);
            if (k)
                pic = k == 1 ? BM_DRVNET : BM_DRVNETOFF;
        }
        g_drivelist[g_ndrives] = (BYTE)d;
        g_drivepic[g_ndrives] = pic;
        g_ndrives++;
    }
}

int drives_height(void)
{
    return (g_dytext > CY_DRIVEBM ? g_dytext : CY_DRIVEBM) + 9;
}

static void drive_rect(int i, RECT FAR *r)
{
    r->left = i * g_dxdrive + 1;
    r->top = 1;
    r->right = r->left + g_dxdrive - 2;
    r->bottom = r->top + drives_height() - 3;
}

/* ---- a drive's label and free space, kept until a window reads the
   drive again (dir_read: drive_forget). 3.1 keeps the free space too
   (FM_GETDRIVEINFO's FFFFFFFFh until a reread, WF21); each paint of the
   drive bar and the status bar asked DOS, a disk read on a floppy ---- */
#define DI_LABEL    1
#define DI_FREE     2
static struct {
    BYTE known;                         /* DI_* */
    BOOL freeok;
    char label[12];
    DWORD fr, tot;
} drive_info[26];                       /* the letters A to Z */

void drive_forget(int drive)
{
    if (drive >= 0 && drive < 26)
        drive_info[drive].known = 0;
}

/* the volume label of a drive, "" if none; FALSE if it cannot be read */
BOOL volume_label(int drive, LPSTR out, int n)
{
    FINDBUF f;
    char spec[8], t[12];
    BOOL keep = drive >= 0 && drive < 26;
    if (keep && (drive_info[drive].known & DI_LABEL)) {
        s_cpy(out, drive_info[drive].label, n);
        return TRUE;
    }
    t[0] = 0;
    spec[0] = (char)('A' + drive);
    s_cpy(spec + 1, ":\\*.*", sizeof spec - 1);
    if (dos_findfirst(spec, ATTR_VOLUME, &f) == 0 && (f.attr & ATTR_VOLUME)) {
        int i, k = 0;
        for (i = 0; f.dosname[i] && k < (int)sizeof t - 1; i++)
            if (f.dosname[i] != '.')        /* the label has no dot */
                t[k++] = f.dosname[i];
        t[k] = 0;
    }
    if (!t[0] && lfn_drive(drive)) {    /* (DOS's first: obs LF4) */
        char l[32];
        lfn_label(drive, l);
        s_cpy(t, l, sizeof t);
    }
    if (keep) {
        s_cpy(drive_info[drive].label, t, sizeof drive_info[drive].label);
        drive_info[drive].known |= DI_LABEL;
    }
    s_cpy(out, t, n);
    return TRUE;
}

/* the drive's free and total bytes (dos_freespace's answer: 0 ok) */
int drive_free(int drive, DWORD FAR *fr, DWORD FAR *tot)
{
    if (drive < 0 || drive >= 26)
        return dos_freespace(drive + 1, fr, tot);
    if (!(drive_info[drive].known & DI_FREE)) {
        drive_info[drive].freeok = dos_freespace(drive + 1, &drive_info[drive].fr,
                                                 &drive_info[drive].tot) == 0;
        drive_info[drive].known |= DI_FREE;
    }
    *fr = drive_info[drive].fr;
    *tot = drive_info[drive].tot;
    return drive_info[drive].freeok ? 0 : -1;
}

static void draw_drive(HDC dc, int x, int pic)
{
    if (g_wfw)
        bars_drawdrive(dc, x, 4, pic);
    else
        bm_draw_drive(dc, x, 4, pic);
}

static void paint(HWND w)
{
    int dxpic = g_wfw ? CX_BARDRIVE : CX_DRIVEBM;
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(w, &ps);
    LPDIRWIN d = bar_window(w);
    RECT rc, r;
    HFONT of = SelectObject(dc, g_font);
    HBRUSH frame;
    int i;
    char label[24], t[48];
    GetClientRect(w, &rc);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    for (i = 0; i < g_ndrives; i++) {
        char letter[2];
        int x = i * g_dxdrive + 4;
        BOOL current = g_wfw ? g_drivelist[i] == g_bardrive : d && g_drivelist[i] == d->drive;
        draw_drive(dc, x, g_drivepic[i]);
        letter[0] = (char)('a' + g_drivelist[i]);
        letter[1] = 0;
        /* the case the font had when the window was made (WF05: upper
           case from the start; WF07: still lower after Font) */
        if (d && !d->lowerdrives)
            s_upper(letter);
        TextOut(dc, x + dxpic + 2, 4, letter, 1);
        if (d && GetFocus() == w && i == d->drivefocus && !current) {
            /* the bar's keyboard place on another drive: a dotted
               rectangle round its cell (WF06 S06) */
            drive_rect(i, &r);
            InflateRect(&r, 1, 1);
            SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
            SetBkColor(dc, GetSysColor(COLOR_WINDOW));
            DrawFocusRect(dc, &r);
            SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
        }
        if (current) {
            drive_rect(i, &r);
            if (d && GetFocus() == w && i == d->drivefocus) {
                /* focused: the whole cell filled, the focus rectangle on
                   its edge, the letter in the highlight text colour (WF5
                   E03) */
                InflateRect(&r, 1, 1);
                fill_sys(dc, &r, COLOR_HIGHLIGHT);
                draw_drive(dc, x, g_drivepic[i]);
                SetTextColor(dc, GetSysColor(COLOR_HIGHLIGHTTEXT));
                TextOut(dc, x + dxpic + 2, 4, letter, 1);
                SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
                SetBkColor(dc, GetSysColor(COLOR_WINDOW));
                DrawFocusRect(dc, &r);
                SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
            } else {
                frame = CreateSolidBrush(GetSysColor(COLOR_HIGHLIGHT));
                FrameRect(dc, &r, frame);
                DeleteObject(frame);
            }
        }
    }
    if (d && !g_wfw) {
        int k = drive_index(d->drive);
        label[0] = 0;
        if (k >= 0 && g_drivepic[k] == BM_DRVCDROM)
            fmt(t, sizeof t, load_str(IDS_DRIVECDROM), 'A' + d->drive);
        else if (volume_label(d->drive, label, sizeof label), label[0])
            fmt(t, sizeof t, load_str(IDS_DRIVELABEL), 'A' + d->drive, (LPSTR)label);
        else
            fmt(t, sizeof t, load_str(IDS_DRIVENOLABEL), 'A' + d->drive);
        /* centred between the last drive and the right edge, 6 down */
        r = rc;
        r.left = g_ndrives * g_dxdrive;
        r.top = 6;
        DrawText(dc, t, -1, &r, DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
    }
    SelectObject(dc, of);
    EndPaint(w, &ps);
}

static int hit(HWND w, int x)
{
    int i = x / g_dxdrive;
    (void)w;
    return i < g_ndrives ? i : -1;
}

LRESULT CALLBACK _export DrivesWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    static int clicked;                 /* the drive of a click that waits */
    LPDIRWIN d;
    int i;
    switch (msg) {
    case WM_PAINT:
        paint(w);
        return 0;
    case WM_LBUTTONDOWN:
        i = hit(w, LOWORD(lp));
        if (i >= 0 && (d = bar_window(w)) != NULL) {
            d->drivefocus = i;
            /* a double click opens a window and leaves this one its drive
               (obs WW4, FN9): wait for it */
            clicked = g_drivelist[i];
            if (!SetTimer(w, DRIVE_CLICK, GetDoubleClickTime(), NULL))
                treewin_set_drive(d, clicked);
        }
        return 0;
    case WM_LBUTTONDBLCLK:
        KillTimer(w, DRIVE_CLICK);
        i = hit(w, LOWORD(lp));
        if (i >= 0)
            treewin_open_drive(g_drivelist[i]);
        return 0;
    case WM_TIMER:
        KillTimer(w, DRIVE_CLICK);
        if ((d = bar_window(w)) != NULL)
            treewin_set_drive(d, clicked);
        return 0;
    case WM_SETFOCUS:
        d = bar_window(w);
        if (d) {
            d->drivefocus = drive_index(d->drive);
            d->lastpane = ID_DRIVES;
        }
        InvalidateRect(w, NULL, TRUE);
        break;
    case WM_KILLFOCUS:
        InvalidateRect(w, NULL, TRUE);
        break;
    case 0x022B:                        /* WM_QUERYDROPOBJECT */
        return wp ? 0 : dnd_query(w, lp);
    case 0x022A:                        /* WM_DROPOBJECT */
        return dnd_drop(w, lp);
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTTAB;
    case WM_KEYDOWN:
        d = bar_window(w);
        if (!d)
            break;
        i = drive_index(d->drive);
        if (wp == VK_TAB) {
            /* tree, list, drive bar, tree... (WF5) */
            HWND next;
            if (GetKeyState(VK_SHIFT) < 0)
                next = d->panes == PANES_TREE || dir_empty(d) ? d->treelb : d->dirlb;
            else
                next = d->panes == PANES_DIR ? d->dirlb : d->treelb;
            SetFocus(next);
            return 0;
        }
        /* the arrows move the keyboard place; Space takes its drive, Enter
           opens a window on it; in WfW's look Enter opens and closes the
           tree's directory (obs FN9) */
        i = d->drivefocus;
        if (wp == VK_LEFT && i > 0)
            d->drivefocus = i - 1;
        else if (wp == VK_RIGHT && i + 1 < g_ndrives)
            d->drivefocus = i + 1;
        else if (wp == VK_SPACE && i >= 0 && i < g_ndrives)
            treewin_set_drive(d, g_drivelist[i]);
        else if (wp == VK_RETURN && g_wfw)
            tree_toggle(d);
        else if (wp == VK_RETURN && i >= 0 && i < g_ndrives)
            treewin_open_drive(g_drivelist[i]);
        else
            break;
        InvalidateRect(w, NULL, TRUE);
        return 0;
    }
    return DefWindowProc(w, msg, wp, lp);
}

BOOL drives_register(void)
{
    WNDCLASS wc;
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = DrivesWndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = g_hinst;
    wc.hIcon = NULL;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszMenuName = NULL;
    wc.lpszClassName = cls_drives;
    return RegisterClass(&wc);
}
