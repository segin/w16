/*
 * init.c - USER's initialisation (ARCHITECTURE.md 10.2, the boot contract
 * observed with probe US1 on Windows 3.1).
 *
 * KERNEL loads USER.EXE last of the boot modules and runs its entry point
 * (uentry.asm) with the boot task current; USER sets up the keyboard, the
 * mouse, the display's cursor, its DCs, colours and fonts, writing the
 * INIT=/INITDONE= lines of BOOTLOG.TXT through DiagOutput. KERNEL then
 * loads the shell and calls FinalUserInit (USER.400) before running it.
 */
#include "user.h"

HINSTANCE hInstUser;
HMODULE hModUser;
HMODULE hModDisplay;
HFONT hfontSys;
int cxSysChar, cySysChar;
WORD booted;
HBRUSH hbrGray;
static HBITMAP hbmGray;

/* Windows 3.1's values on VGA (probe US2, tests/apps/us2ref.h); those
   that follow from WIN.INI or the display are set in init_metrics */
int sysmet[SM_CMETRICS + 8] = {
    640, 480, 17, 17, 20, 1, 1, 4, 4, 17,       /* 0-9 */
    17, 32, 32, 32, 32, 18, 640, 460, 0, 1,     /* 10-19 */
    17, 17, 0, 0, 0, 0, 0, 0, 102, 26,          /* 20-29 */
    18, 18, 4, 4, 102, 26, 4, 4, 75, 72,        /* 30-39 */
    0, 0, 0, 0, 0, 0, 0, 0                      /* 40-47 */
};

/* GetSysColor's defaults: Windows 3.1's with no WIN.INI [colors] (US2) */
COLORREF syscolor[COLOR_BTNHIGHLIGHT + 1] = {
    0xC0C0C0L, 0xC0C0C0L, 0x800000L, 0xFFFFFFL, 0xFFFFFFL, 0xFFFFFFL,  /* 0-5 */
    0x000000L, 0x000000L, 0x000000L, 0xFFFFFFL, 0xC0C0C0L, 0xC0C0C0L,  /* 6-11 */
    0xFFFFFFL, 0x800000L, 0xFFFFFFL, 0xC0C0C0L, 0x808080L, 0xC0C0C0L,  /* 12-17 */
    0x000000L, 0x000000L, 0xFFFFFFL                                  /* 18-20 */
};
HBRUSH sysbrush[COLOR_BTNHIGHLIGHT + 1];

/* the [colors] key names of WIN.INI, in COLOR_* order (3.1 SDK) */
static const char *const colornames[] = {
    "Scrollbar", "Background", "ActiveTitle", "InactiveTitle", "Menu", "Window",
    "WindowFrame", "MenuText", "WindowText", "TitleText", "ActiveBorder",
    "InactiveBorder", "AppWorkspace", "Hilight", "HilightText", "ButtonFace",
    "ButtonShadow", "GrayText", "ButtonText", "InactiveTitleText", "ButtonHilight"
};

void diag(LPCSTR s)
{
    K_DIAGOUTPUT(s);
}

static WORD ulog_on = 0xFFFF;
void ulog(LPCSTR s)
{
    HFILE h;
    if (ulog_on == 0xFFFF)
        ulog_on = GetPrivateProfileInt("w16", "userlog", 0, "SYSTEM.INI");
    if (!ulog_on)
        return;
    h = _lopen("C:\\USER.LOG", OF_WRITE);
    if (h == HFILE_ERROR)
        h = _lcreat("C:\\USER.LOG", 0);
    if (h == HFILE_ERROR)
        return;
    _llseek(h, 0, 2);
    _lwrite(h, s, lstr_len(s));
    _lclose(h);
}

void ulogx(LPCSTR s, WORD v)
{
    char b[8];
    int i;
    ulog(s);
    for (i = 3; i >= 0; i--, v >>= 4)
        b[i] = "0123456789ABCDEF"[v & 15];
    b[4] = '\r', b[5] = '\n', b[6] = 0;
    ulog(b);
}

static int parse_int(const char *p, const char **end)
{
    int v = 0;
    while (*p == ' ' || *p == '\t')
        p++;
    while (*p >= '0' && *p <= '9')
        v = v * 10 + (*p++ - '0');
    *end = p;
    return v;
}

static void load_colors(void)
{
    char buf[32];
    int i;
    for (i = 0; i <= COLOR_BTNHIGHLIGHT; i++) {
        if (GetProfileString("colors", colornames[i], "", buf, sizeof buf)) {
            const char *p = buf;
            int r = parse_int(p, &p), g = parse_int(p, &p), b = parse_int(p, &p);
            syscolor[i] = RGB(r, g, b);
        }
    }
}

/* DeleteObject of an object USER made private (MakeObjectPrivate, so
   that it outlives the task that happened to be current): public again
   first. Measured on 3.1's GDI (GetHeapSpaces before and after, the
   install's own GDI.EXE under w16's USER): DeleteObject of a private
   region returned TRUE and freed nothing; every update region USER made
   stayed, and Control Panel's Desktop applet, whose blink sample is
   shown and hidden every 1.2 s, used up GDI's heap in a few minutes
   (CreateRectRgn then failed, and USER hung) */
void delete_private(HANDLE h)
{
    if (!h)
        return;
    G_MAKEOBJECTPRIVATE(h, FALSE);
    DeleteObject(h);
}

void make_sysbrushes(void)
{
    int i;
    for (i = 0; i <= COLOR_BTNHIGHLIGHT; i++) {
        if (sysbrush[i])
            delete_private(sysbrush[i]);
        sysbrush[i] = CreateSolidBrush(syscolor[i]);
        G_MAKEOBJECTPRIVATE(sysbrush[i], TRUE);
    }
}

/**
 * @brief The frames' width and what follows from it.
 * @param n WIN.INI's or SPI_SETBORDER's number
 * @return the number used, 1 to 50 (3.1, US61)
 */
int border_width(int n)
{
    int was = sysmet[SM_CXFRAME];
    if (n < 1)
        n = 1;
    if (n > 50)
        n = 50;
    sysmet[SM_CXFRAME] = sysmet[SM_CYFRAME] = n + 1;
    /* the least size of a window has both frames in it */
    sysmet[SM_CXMINTRACK] += 2 * (n + 1 - was);
    sysmet[SM_CYMINTRACK] += 2 * (n + 1 - was);
    sysmet[SM_CXMIN] = sysmet[SM_CXMINTRACK];
    sysmet[SM_CYMIN] = sysmet[SM_CYMINTRACK];
    return n;
}

static void init_metrics(void)
{
    int bw = GetProfileInt("windows", "BorderWidth", 3);
    TEXTMETRIC tm;
    HFONT old;
    sysmet[SM_CXSCREEN] = sysmet[SM_CXFULLSCREEN] = GetDeviceCaps(hdcScreen, HORZRES);
    sysmet[SM_CYSCREEN] = GetDeviceCaps(hdcScreen, VERTRES);
    old = SelectObject(hdcScreen, GetStockObject(SYSTEM_FONT));
    GetTextMetrics(hdcScreen, &tm);
    SelectObject(hdcScreen, old);
    cySysChar = tm.tmHeight;
    {
        /* UNVERIFIED formula: (width of the 52 letters / 26 + 1) / 2 gives
           Windows 3.1's 8 for the VGA system font (US2) */
        static char letters[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
        cxSysChar = (LOWORD(GetTextExtent(hdcScreen, letters, 52)) / 26 + 1) / 2;
    }
    /* UNVERIFIED derivations, equal to the observed values with the VGA
       system font (16 pixels high): caption 20, menu 18 */
    sysmet[SM_CYCAPTION] = cySysChar + 4;
    sysmet[SM_CYMENU] = cySysChar + 2;
    sysmet[SM_CYFULLSCREEN] = sysmet[SM_CYSCREEN] - sysmet[SM_CYCAPTION];
    sysmet[SM_MOUSEPRESENT] = 1;
    sysmet[SM_SWAPBUTTON] = GetProfileInt("windows", "SwapMouseButtons", 0) != 0;
    sysmet[SM_CXICONSPACING] = GetProfileInt("desktop", "IconSpacing", 75);
    if (sysmet[SM_CXICONSPACING] < sysmet[SM_CXICON])
        sysmet[SM_CXICONSPACING] = sysmet[SM_CXICON];
    sysmet[SM_CYICONSPACING] = GetProfileInt("desktop", "IconVerticalSpacing", sysmet[SM_CYICONSPACING]);
    if (sysmet[SM_CYICONSPACING] < sysmet[SM_CYICON])
        sysmet[SM_CYICONSPACING] = sysmet[SM_CYICON];
    sysmet[SM_MENUDROPALIGNMENT] = GetProfileInt("windows", "MenuDropAlignment", 0) != 0;
    border_width(bw);
    sysmet[SM_CXDOUBLECLK] = GetProfileInt("windows", "DoubleClickWidth", 4);
    sysmet[SM_CYDOUBLECLK] = GetProfileInt("windows", "DoubleClickHeight", 4);
}

/* the 8x8 50% gray pattern (rows 55h, AAh) USER makes at boot (US1) */
static void make_gray(void)
{
    static WORD bits[8] = { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA };
    hbmGray = CreateBitmap(8, 8, 1, 1, bits);
    hbrGray = CreatePatternBrush(hbmGray);
    DeleteObject(hbmGray);
    G_MAKEOBJECTPRIVATE(hbrGray, TRUE);
}

static void load_fonts(void)
{
    /* every value of WIN.INI [fonts], in file order; the key list in a
       block of its own while it is read (2K of DGROUP for good was most
       of what made w16's USER's static data larger than 3.1's: US15) */
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, 2048 + 80);
    char __far *keys, __far *val, __far *k;
    if (!g)
        return;
    keys = (char __far *)GlobalLock(g);
    val = keys + 2048;
    GetProfileString("fonts", NULL, "", keys, 2048);
    for (k = keys; *k; k += lstr_len(k) + 1)
        if (GetProfileString("fonts", k, "", val, 80))
            AddFontResource(val);
    GlobalUnlock(g);
    GlobalFree(g);
}

static BYTE kbinfo[16];
static BYTE msinfo[16];
static BYTE cursorinfo[8];
extern void UCB check_cursor_proc(void);

void net_switch(void);

int __far __cdecl user_init(HINSTANCE hinst)
{
    hInstUser = hinst;
    hModUser = K_GETEXEPTR(hinst);
    ulog("USER init\r\n");
    InitAtomTable(37);                  /* UNVERIFIED size; atoms grow anyway */
    uheaps_init();                      /* the global atom table's heap & co. */

    diag("INIT=Keyboard\r\n");
    KB_INQUIRE(kbinfo);
    diag("INITDONE=Keyboard\r\n");

    diag("INIT=Mouse\r\n");
    if (MS_INQUIRE(msinfo) && msinfo[0])
        diag("STATUS=Mouse driver installed\r\n");
    diag("INITDONE=Mouse\r\n");

    diag("INIT=Display\r\n");
    hModDisplay = GetModuleHandle("DISPLAY");
    dc_init();              /* GDI loads "DISPLAY.drv" for the first CreateDC */
    D_INQUIRE(cursorinfo);
    diag("INITDONE=Display\r\n");

    diag("INIT=Display Resources\r\n");

    init_metrics();
    load_colors();
    make_sysbrushes();
    make_gray();
    timer_init();
    input_init();
    register_system_classes();
    menu_heaps_init();
    sysmenu_init();
    sbmenu_init();                      /* [w16] ScrollBarMenu (scroll.c) */
    deskver_init();                     /* [w16] DesktopVersion (deskver.c) */
    diag("INITDONE=Display Resources\r\n");

    diag("INIT=Fonts\r\n");
    load_fonts();
    diag("INITDONE=Fonts\r\n");

    net_switch();                       /* WIN /N (net.c) */
    diag("INIT=Lang Driver\r\n");
    diag("INITDONE=Lang Driver\r\n");

    hwndDesktop = create_window(0, MAKEINTRESOURCE(32769), NULL,
                                WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | WS_VISIBLE,
                                0, 0, sysmet[SM_CXSCREEN], sysmet[SM_CYSCREEN],
                                0, 0, hInstUser, NULL);
    switch_init();
    input_enable();
    desk_init();                        /* pattern and wallpaper (desk.c) */
    redraw_screen();
    return 1;
}

/* USER.400, called by KERNEL once the shell is loaded, before it runs */
void load_taskman_name(void);          /* defwnd.c */
void WINAPI FinalUserInit(void)
{
    diag("INIT=Final USER\r\n");
    load_taskman_name();
    G_FINALGDIINIT(hbrGray);
    booted = 1;
    diag("INITDONE=Final USER\r\n");
    diag("INIT=Installable Drivers\r\n");
    /* (the boot drivers, [boot] drivers=, are opened at the shell's
       InitApp: driver.c) */
    diag("INITDONE=Installable Drivers\r\n");
}

int WINAPI GetSystemMetrics(int i)
{
    return i >= 0 && i < SM_CMETRICS + 8 ? sysmet[i] : 0;
}

DWORD WINAPI GetSysColor(int i)
{
    return i >= 0 && i <= COLOR_BTNHIGHLIGHT ? syscolor[i] : 0;
}

void WINAPI SetSysColors(int n, const int __far *idx, const COLORREF __far *rgb)
{
    int i;
    if (GP_BAD(idx) || GP_BAD(rgb))     /* a bad array: nothing (3.1, US27) */
        return;
    for (i = 0; i < n; i++)
        if (idx[i] >= 0 && idx[i] <= COLOR_BTNHIGHLIGHT)
            syscolor[idx[i]] = rgb[i];
    make_sysbrushes();
    SendMessage(HWND_BROADCAST, WM_SYSCOLORCHANGE, 0, 0);
    redraw_screen();
}

DWORD WINAPI GetDialogBaseUnits(void)
{
    return MAKELONG(cxSysChar, cySysChar);
}

/* a heap's percentage free, as GetFreeSystemResources counts it: the
   free and total bytes GetHeapSpaces gives (the most the heap could span,
   growth included), each in whole kilobytes, free * 100 / total */
static UINT heap_percent(WORD h)
{
    DWORD s = h ? K_GETHEAPSPACES(h) : 0;
    WORD total = HIWORD(s) >> 10;
    return total ? (LOWORD(s) >> 10) * 100 / total : 0;     /* at most 6300 */
}

static UINT min_u(UINT a, UINT b)
{
    return a < b ? a : b;
}

/* GetFreeSystemResources (USER.284, 3.1 SDK): the percentage free of
   USER's heaps (GFSR_USERRESOURCES, 2), of GDI's (GFSR_GDIRESOURCES, 1)
   or the lower of the two (GFSR_SYSTEMRESOURCES, 0); USER's is the least
   of its DGROUP's, the menu heap's and the menu-string heap's. Probe US14
   on 3.1 fitted every value it saw, while menus, menu strings and
   windows filled each heap in turn, to heap_percent's rule. */
UINT WINAPI GetFreeSystemResources(UINT what)
{
    static HMODULE hgdi;
    UINT user, gdi;
    if (!hgdi)
        hgdi = GetModuleHandle("GDI");
    user = min_u(heap_percent((WORD)hInstUser),
                 min_u(heap_percent(menu_heap_sel()), heap_percent(menu_str_heap_sel())));
    gdi = heap_percent((WORD)hgdi);
    if (what == GFSR_USERRESOURCES)
        return user;
    if (what == GFSR_GDIRESOURCES)
        return gdi;
    return what == GFSR_SYSTEMRESOURCES ? min_u(user, gdi) : 0;  /* US14: 0 for 3, FFFFh */
}

int WINAPI WEP(int n)
{
    (void)n;
    return 1;
}
