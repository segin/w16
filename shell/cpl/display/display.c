/*
 * display.c - the Display applet (DISPLAY.CPL, a w16 extension: Windows
 * 3.1 had none; its Setup changed display drivers).
 *
 * The dialog lists VGA (VGA.DRV, 640 x 480 with 16 colours, w16's
 * default) and every Super VGA mode SVGA.DRV can use on this machine:
 * the VESA BIOS's mode list (VBE functions 00h and 01h, read through DPMI
 * 0300h with a buffer from GlobalDosAlloc), graphics modes of at least
 * 640 x 480 and at most 1920 x 1080 with 16 colours (planar, one 64K
 * window: 800 x 600), 256 colours (packed) or 15, 16, 24 (or 32) bits of
 * direct colour that fit the card's memory (drivers/svga/vbe.c takes the
 * same ones). The current choice is selected and shown.
 *
 * OK with another choice writes SYSTEM.INI: [boot] display.drv (vga.drv
 * or svga.drv), [boot.description] display.drv, the VGA resolution's font
 * files (fonts.fon, fixedfon.fon, oemfonts.fon: w16 has small fonts only,
 * at every resolution), and for Super VGA [svga] Width, Height and
 * BitsPerPixel; then asks to restart w16 (ExitWindows with
 * EW_RESTARTWINDOWS).
 *
 * Test shows a test pattern in the chosen mode for five seconds: GDI's
 * Death (GDI.121) gives the screen up as for a DOS program, the mode is
 * set through the BIOS and drawn through its display window, then
 * Resurrection (GDI.122) gives the screen back to the display driver and
 * every window is drawn again.
 */
#include "display.h"

typedef struct {
    DWORD edi, esi, ebp, resv, ebx, edx, ecx, eax;
    WORD flags, es, ds, fs, gs, ip, cs, sp, ss;
} RMREGS;
int __cdecl __far rm_int(BYTE no, RMREGS __far *r);
WORD __cdecl __far int10r(WORD ax, WORD bx, WORD cx, WORD dx);
WORD __cdecl __far dpmi_seg2sel(WORD seg);
void FAR PASCAL Death(HDC hdc);                                     /* GDI.121 */
void FAR PASCAL Resurrection(HDC hdc, WORD, WORD, WORD, WORD, WORD, WORD); /* GDI.122 */

static void outb(WORD port, BYTE v);
#pragma aux outb = "out dx, al" __parm [__dx] [__al] __modify []

#define MK_FP(s, o) ((void __far *)(((DWORD)(WORD)(s) << 16) | (WORD)(o)))

HINSTANCE g_hinst;
static char s_sysini[] = "SYSTEM.INI";
static char s_boot[] = "boot";
static char s_svga[] = "svga";

/* the choices: mode 0 is VGA.DRV */
typedef struct {
    short w, h;
    BYTE bpp;
    WORD mode;
} CHOICE;
#define MAXCH 64
static CHOICE ch[MAXCH];
static int nch, cur = -1;
static WORD dos_sel, dos_seg;

/* ---- the VESA BIOS ---- */

static int vbe(WORD ax, WORD cx)
{
    RMREGS r;
    BYTE *p = (BYTE *)&r;
    int i;
    for (i = 0; i < sizeof r; i++)
        p[i] = 0;
    r.eax = ax;
    r.ecx = cx;
    r.es = dos_seg;
    return rm_int(0x10, &r) && (WORD)r.eax == 0x004F;
}

#define MI(o) (((BYTE __far *)MK_FP(dos_sel, 0))[o])
#define MIW(o) (*(WORD __far *)MK_FP(dos_sel, o))

static void add(short w, short h, BYTE bpp, WORD mode)
{
    int i, k;
    for (i = 0; i < nch; i++)
        if (ch[i].w == w && ch[i].h == h && ch[i].bpp == bpp)
            return;
    if (nch >= MAXCH)
        return;
    /* in order of width, height and colours */
    for (i = 1; i < nch; i++)
        if (w < ch[i].w || (w == ch[i].w && (h < ch[i].h || (h == ch[i].h && bpp < ch[i].bpp))))
            break;
    for (k = nch; k > i; k--)
        ch[k] = ch[k - 1];
    ch[i].w = w;
    ch[i].h = h;
    ch[i].bpp = bpp;
    ch[i].mode = mode;
    nch++;
}

/* the modes SVGA.DRV takes (drivers/svga/vbe.c mode_fits) */
static void enum_modes(void)
{
    WORD modes[160], __far *ml, sel;
    DWORD p, vram;
    int n = 0, i;
    nch = 1;
    ch[0].w = 640;
    ch[0].h = 480;
    ch[0].bpp = 4;
    ch[0].mode = 0;
    if (!dos_sel) {
        DWORD d = GlobalDosAlloc(1024);
        if (!d)
            return;
        dos_sel = LOWORD(d);
        dos_seg = HIWORD(d);
    }
    for (i = 0; i < 1024; i++)
        MI(i) = 0;
    MI(0) = 'V'; MI(1) = 'B'; MI(2) = 'E'; MI(3) = '2';
    if (!vbe(0x4F00, 0) || MI(0) != 'V' || MI(1) != 'E')
        return;
    vram = (DWORD)MIW(0x12) << 16;
    p = *(DWORD __far *)MK_FP(dos_sel, 0x0E);
    sel = HIWORD(p) == dos_seg ? dos_sel : dpmi_seg2sel(HIWORD(p));
    if (!sel)
        return;
    ml = (WORD __far *)MK_FP(sel, LOWORD(p));
    while (n < 160 && ml[n] != 0xFFFF) {
        modes[n] = ml[n];
        n++;
    }
    for (i = 0; i < n; i++) {
        WORD attr, pitch, w, h;
        BYTE planes, bits, model, gsz, bpp = 0;
        if (!vbe(0x4F01, modes[i]))
            continue;
        attr = MIW(0);
        pitch = MIW(16);
        w = MIW(18);
        h = MIW(20);
        planes = MI(24);
        bits = MI(25);
        model = MI(27);
        gsz = MI(33);
        if ((attr & 0x19) != 0x19 || w < 640 || h < 480 || w > 1920 || h > 1080)
            continue;
        if ((DWORD)pitch * h > vram)
            continue;
        if (model == 3 && planes == 4 && bits == 4) {
            if ((DWORD)pitch * h <= 0x10000L && pitch <= 128 && !(w == 640 && h == 480))
                bpp = 4;
        } else if (planes == 1 && (model == 4 || model == 6)) {
            if (bits == 8 && model == 4)
                bpp = 8;
            else if (bits == 15 || (bits == 16 && gsz == 5))
                bpp = 15;
            else if (bits == 16)
                bpp = 16;
            else if (bits == 24 || bits == 32)
                bpp = 24;
        }
        /* banked windows, or the linear frame buffer only (386 Enhanced
           mode with VBE 2.0) */
        if (bpp && ((attr & 0x40) == 0 || (attr & 0x80)))
            add((short)w, (short)h, bpp, modes[i]);
    }
}

/* ---- the choices as text ---- */

static void choice_text(int i, char *buf)
{
    char c[40];
    if (!ch[i].mode) {
        LoadString(g_hinst, IDS_VGA, buf, 80);
        return;
    }
    LoadString(g_hinst, ch[i].bpp == 4 ? IDS_C4 : ch[i].bpp == 8 ? IDS_C8 : ch[i].bpp == 15
                        ? IDS_C15 : ch[i].bpp == 16 ? IDS_C16 : IDS_C24, c, sizeof c);
    {
        char f[40];
        LoadString(g_hinst, IDS_SVGA, f, sizeof f);
        wsprintf(buf, f, ch[i].w, ch[i].h, (LPSTR)c);
    }
}

/* the choice SYSTEM.INI names now; -1 another driver (its description in
   buf) */
static int current(char *buf)
{
    char drv[80];
    int i, w, h, b;
    GetPrivateProfileString(s_boot, "display.drv", "", drv, sizeof drv, s_sysini);
    if (!lstrcmpi(drv, "vga.drv"))
        return 0;
    if (!lstrcmpi(drv, "svga.drv")) {
        w = GetPrivateProfileInt(s_svga, "Width", 640, s_sysini);
        h = GetPrivateProfileInt(s_svga, "Height", 480, s_sysini);
        b = GetPrivateProfileInt(s_svga, "BitsPerPixel", 8, s_sysini);
        if (b == 4 && w == 640 && h == 480)
            return 0;
        for (i = 1; i < nch; i++)
            if (ch[i].w == w && ch[i].h == h && ch[i].bpp == b)
                return i;
    }
    GetPrivateProfileString("boot.description", "display.drv", drv, buf, 80, s_sysini);
    return -1;
}

/* ---- the test pattern ---- */

static BYTE line[1920 * 4];

static DWORD field(BYTE c, BYTE sz, BYTE pos)
{
    return (DWORD)(c >> (8 - sz)) << pos;
}

/* the pattern's colour at x, y: an index of the 16 (bars, the bottom
   third four greys, a white frame) and its RGB */
static const BYTE bars16[8] = { 15, 14, 11, 10, 13, 12, 9, 0 };
static const BYTE bars_rgb[8][3] = {
    { 255, 255, 255 }, { 255, 255, 0 }, { 0, 255, 255 }, { 0, 255, 0 },
    { 255, 0, 255 }, { 255, 0, 0 }, { 0, 0, 255 }, { 0, 0, 0 }
};

static void pattern(int x, int y, int w, int h, BYTE *idx, BYTE rgb[3])
{
    if (x < 2 || y < 2 || x >= w - 2 || y >= h - 2) {
        *idx = 15;
        rgb[0] = rgb[1] = rgb[2] = 255;
    } else if (y < h * 2 / 3) {
        int b = x * 8 / w;
        *idx = bars16[b];
        rgb[0] = bars_rgb[b][0];
        rgb[1] = bars_rgb[b][1];
        rgb[2] = bars_rgb[b][2];
    } else {
        int g = (int)((long)x * 255 / (w - 1));
        static const BYTE q[4] = { 0, 8, 7, 15 };
        *idx = q[g >> 6];
        rgb[0] = rgb[1] = rgb[2] = (BYTE)g;
    }
}

static void test_pattern(CHOICE *c)
{
    WORD winsel, pitch, gran, wnd = 0;
    BYTE bits, model, rs, rp, gs, gp, bs, bp;
    int x, y, B;
    DWORD off;
    long bank = -1;
    if (!c->mode) {
        int10r(0x0012, 0, 0, 0);
        winsel = dpmi_seg2sel(0xA000);
        pitch = 80;
        model = 3;
        bits = 4;
        gran = 64;
    } else {
        if (!vbe(0x4F01, c->mode))
            return;
        pitch = MIW(16);
        bits = MI(25);
        model = MI(27);
        gran = MIW(4) ? MIW(4) : 64;
        if ((MI(2) & 5) == 5)
            winsel = dpmi_seg2sel(MIW(8));
        else {
            wnd = 1;
            winsel = dpmi_seg2sel(MIW(10));
        }
        rs = MI(31); rp = MI(32); gs = MI(33); gp = MI(34); bs = MI(35); bp = MI(36);
        if (!rs) {
            if (bits == 15) { rs = gs = bs = 5; rp = 10; gp = 5; bp = 0; }
            else if (bits == 16) { rs = 5; gs = 6; bs = 5; rp = 11; gp = 5; bp = 0; }
            else { rs = gs = bs = 8; rp = 16; gp = 8; bp = 0; }
        }
        int10r(0x4F02, c->mode, 0, 0);
    }
    if (!winsel)
        return;
    B = (bits + 7) >> 3;
    if (model == 4 && bits == 8) {
        /* the DAC: 0-7 the bars, 16-271's ramp in 8-255 */
        int i;
        outb(0x3C8, 0);
        for (i = 0; i < 256; i++) {
            BYTE r, g, b;
            if (i < 8) {
                r = bars_rgb[i][0]; g = bars_rgb[i][1]; b = bars_rgb[i][2];
            } else
                r = g = b = (BYTE)((i - 8) * 255 / 247);
            outb(0x3C9, (BYTE)(r >> 2));
            outb(0x3C9, (BYTE)(g >> 2));
            outb(0x3C9, (BYTE)(b >> 2));
        }
    }
    for (y = 0; y < c->h; y++) {
        int plane, np = model == 3 ? 4 : 1;
        for (plane = 0; plane < np; plane++) {
            WORD n;
            if (model == 3) {
                for (x = 0; x < pitch; x++)
                    line[x] = 0;
                for (x = 0; x < c->w; x++) {
                    BYTE i, rgb[3];
                    pattern(x, y, c->w, c->h, &i, rgb);
                    if ((i >> plane) & 1)
                        line[x >> 3] |= (BYTE)(0x80 >> (x & 7));
                }
                outb(0x3C4, 2);
                outb(0x3C5, (BYTE)(1 << plane));
                n = (WORD)((c->w + 7) >> 3);
            } else {
                for (x = 0; x < c->w; x++) {
                    BYTE i, rgb[3];
                    DWORD v;
                    pattern(x, y, c->w, c->h, &i, rgb);
                    if (bits == 8) {
                        int k;
                        for (k = 0; k < 8 && (i != bars16[k] || y >= c->h * 2 / 3); k++)
                            ;
                        v = y >= c->h * 2 / 3 && x >= 2 && x < c->w - 2 && y < c->h - 2
                            ? 8 + (DWORD)rgb[0] * 247 / 255 : (k < 8 ? k : 0);
                    } else
                        v = field(rgb[0], rs, rp) | field(rgb[1], gs, gp) | field(rgb[2], bs, bp);
                    line[x * B] = (BYTE)v;
                    if (B > 1)
                        line[x * B + 1] = (BYTE)(v >> 8);
                    if (B > 2)
                        line[x * B + 2] = (BYTE)(v >> 16);
                    if (B > 3)
                        line[x * B + 3] = 0;
                }
                n = (WORD)(c->w * B);
            }
            /* through the window, a piece per window position */
            off = (DWORD)y * pitch;
            x = 0;
            while (x < (int)n) {
                DWORD g = (DWORD)gran << 10, o;
                long b = (long)(off / g);
                WORD k;
                if (c->mode && b != bank) {
                    int10r(0x4F05, wnd, 0, (WORD)b);
                    bank = b;
                }
                o = off - (DWORD)b * g;
                k = (WORD)((0x10000L - o) < (DWORD)(n - x) ? 0x10000L - o : (DWORD)(n - x));
                {
                    BYTE __far *d = (BYTE __far *)MK_FP(winsel, (WORD)o);
                    WORD j;
                    for (j = 0; j < k; j++)
                        d[j] = line[x + j];
                }
                x += k;
                off += k;
            }
        }
    }
    if (model == 3) {
        outb(0x3C4, 2);
        outb(0x3C5, 0x0F);
    }
}

static void test(HWND dlg, int i)
{
    char t[200], c[60];
    HDC hdc;
    DWORD t0;
    LoadString(g_hinst, IDS_TESTASK, t, sizeof t);
    LoadString(g_hinst, IDS_TITLE, c, sizeof c);
    if (MessageBox(dlg, t, c, MB_OKCANCEL | MB_ICONINFORMATION) != IDOK)
        return;
    UpdateWindow(dlg);
    hdc = GetDC(NULL);
    Death(hdc);
    test_pattern(&ch[i]);
    t0 = GetTickCount();
    while (GetTickCount() - t0 < 5000)
        ;
    Resurrection(hdc, 0, 0, 0, 0, 0, 0);
    ReleaseDC(NULL, hdc);
    InvalidateRect(NULL, NULL, TRUE);
    LoadString(g_hinst, IDS_TESTDONE, t, sizeof t);
    if (MessageBox(dlg, t, c, MB_YESNO | MB_ICONQUESTION) == IDNO) {
        LoadString(g_hinst, IDS_TESTBAD, t, sizeof t);
        MessageBox(dlg, t, c, MB_OK | MB_ICONEXCLAMATION);
    }
}

/* ---- applying ---- */

static void put(const char *sec, const char *key, const char *val)
{
    WritePrivateProfileString(sec, key, val, s_sysini);
}

static void apply(int i)
{
    char d[80], n[8];
    if (!ch[i].mode) {
        put(s_boot, "display.drv", "vga.drv");
        LoadString(g_hinst, IDS_VGADESC, d, sizeof d);
    } else {
        put(s_boot, "display.drv", "svga.drv");
        wsprintf(n, "%d", ch[i].w);
        put(s_svga, "Width", n);
        wsprintf(n, "%d", ch[i].h);
        put(s_svga, "Height", n);
        wsprintf(n, "%d", ch[i].bpp);
        put(s_svga, "BitsPerPixel", n);
        LoadString(g_hinst, IDS_SVGADESC, d, sizeof d);
    }
    put("boot.description", "display.drv", d);
    /* the VGA resolution's fonts (96 dpi) at every resolution */
    put(s_boot, "fonts.fon", "vgasys.fon");
    put(s_boot, "fixedfon.fon", "vgafix.fon");
    put(s_boot, "oemfonts.fon", "vgaoem.fon");
}

BOOL FAR PASCAL __loadds RestartProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (m) {
    case WM_INITDIALOG:
        SendDlgItemMessage(dlg, IDC_RS_ICON, STM_SETICON, (WPARAM)LoadIcon(NULL, IDI_EXCLAMATION), 0);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDC_RS_RESTART || wp == IDC_RS_CONTINUE || wp == IDCANCEL) {
            EndDialog(dlg, wp == IDC_RS_RESTART);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

BOOL FAR PASCAL __loadds DisplayProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    char t[100];
    int i;
    (void)lp;
    switch (m) {
    case WM_INITDIALOG:
        enum_modes();
        cur = current(t);
        for (i = 0; i < nch; i++) {
            choice_text(i, t);
            SendDlgItemMessage(dlg, IDC_DP_LIST, LB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
        }
        if (cur >= 0)
            choice_text(cur, t);
        else if (!t[0])
            LoadString(g_hinst, IDS_OTHER, t, sizeof t);
        SetDlgItemText(dlg, IDC_DP_CURRENT, t);
        SendDlgItemMessage(dlg, IDC_DP_LIST, LB_SETCURSEL, cur >= 0 ? cur : 0, 0);
        if (nch == 1) {
            LoadString(g_hinst, IDS_NOVBE, t, sizeof t);
            SetDlgItemText(dlg, IDC_DP_NOTE, t);
        }
        return TRUE;
    case WM_COMMAND:
        i = (int)SendDlgItemMessage(dlg, IDC_DP_LIST, LB_GETCURSEL, 0, 0);
        switch (wp) {
        case IDOK:
            if (i >= 0 && i != cur) {
                apply(i);
                EndDialog(dlg, 2);
            } else
                EndDialog(dlg, 1);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, 0);
            return TRUE;
        case IDC_DP_TEST:
            if (i >= 0)
                test(dlg, i);
            return TRUE;
        case IDC_DP_HELP:
            WinHelp(dlg, "CONTROL.HLP", HELP_KEY, (DWORD)(LPSTR)"Display");
            return TRUE;
        case IDC_DP_LIST:
            if (HIWORD(lp) == LBN_DBLCLK)
                PostMessage(dlg, WM_COMMAND, IDOK, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static void run(HWND parent)
{
    if (DialogBox(g_hinst, MAKEINTRESOURCE(DLG_DISPLAY), parent, DisplayProc) == 2 &&
        DialogBox(g_hinst, MAKEINTRESOURCE(DLG_RESTART), parent, RestartProc) == 1)
        ExitWindows(EW_RESTARTWINDOWS, 0);
}

LONG FAR PASCAL __loadds CPlApplet(HWND hwnd, UINT msg, LPARAM l1, LPARAM l2)
{
    switch (msg) {
    case CPL_INIT:
        return 1;
    case CPL_GETCOUNT:
        return 1;
    case CPL_INQUIRE: {
        LPCPLINFO p = (LPCPLINFO)l2;
        p->idIcon = IDI_DISPLAY;
        p->idName = IDS_NAME;
        p->idInfo = IDS_INFO;
        p->lData = 0;
        return 0;
    }
    case CPL_DBLCLK:
        run(hwnd);
        return 0;
    case CPL_EXIT:
        if (dos_sel)
            GlobalDosFree(dos_sel);
        dos_sel = 0;
        return 0;
    }
    (void)l1;
    return 0;
}

int __cdecl __far cpl_libmain(HINSTANCE h)
{
    g_hinst = h;
    return 1;
}

int FAR PASCAL __loadds WEP(int exit)
{
    (void)exit;
    return 1;
}
