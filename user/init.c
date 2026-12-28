/**
 * @file init.c
 * @brief USER's initialisation (ARCHITECTURE.md 10.2, the boot contract observed
 *        with probe US1 on Windows 3.1), the system's metrics and colours, w16's
 *        log.
 *
 * KERNEL loads USER.EXE last of the boot modules and runs its entry point
 * (uentry.asm) with the boot task current; USER sets up the keyboard, the mouse,
 * the display's cursor, its DCs, colours and fonts, writing the INIT=/INITDONE=
 * lines of BOOTLOG.TXT through DiagOutput. KERNEL then loads the shell and calls
 * FinalUserInit (USER.400) before running it.
 */
#include "user.h"

/** How many system metrics there are, w16's room for more included. */
#define NMETRICS        (SM_CMETRICS + 8)
/** How many system colours. */
#define NCOLORS         (COLOR_BTNHIGHLIGHT + 1)
/** WIN.INI's BorderWidth: the default, the most (3.1, US61). */
#define DEF_BORDER      3
#define MAX_BORDER      50
/** The room for the key list of WIN.INI [fonts], and for a value. */
#define FONT_KEYS       2048
#define FONT_NAME       80
/** The atom table's size. UNVERIFIED; atoms grow anyway */
#define ATOM_BUCKETS    37
/** The desktop's class. */
#define DESKTOP_CLASS   MAKEINTRESOURCE(32769)
/** w16's log. */
#define LOG_FILE        "C:\\USER.LOG"

void net_switch(void);                  /* net.c */
void load_taskman_name(void);           /* defwnd.c */

HINSTANCE hInstUser;
HMODULE hModUser;
HMODULE hModDisplay;
HFONT hfontSys;
int cxSysChar, cySysChar;               /* the system font's average width, its height */
WORD booted;                            /* FinalUserInit has run */
HBRUSH hbrGray;                         /* the 50% pattern */

/** The metrics: Windows 3.1's on VGA (probe US2, tests/apps/us2ref.h); those that
 *  follow from WIN.INI or the display are set in init_metrics. */
int sysmet[NMETRICS] = {
    640, 480, 17, 17, 20, 1, 1, 4, 4, 17,       /* 0-9 */
    17, 32, 32, 32, 32, 18, 640, 460, 0, 1,     /* 10-19 */
    17, 17, 0, 0, 0, 0, 0, 0, 102, 26,          /* 20-29 */
    18, 18, 4, 4, 102, 26, 4, 4, 75, 72,        /* 30-39 */
    0, 0, 0, 0, 0, 0, 0, 0                      /* 40-47 */
};

/** The colours: Windows 3.1's with no WIN.INI [colors] (US2). */
COLORREF syscolor[NCOLORS] = {
    0xC0C0C0L, 0xC0C0C0L, 0x800000L, 0xFFFFFFL, 0xFFFFFFL, 0xFFFFFFL,  /* 0-5 */
    0x000000L, 0x000000L, 0x000000L, 0xFFFFFFL, 0xC0C0C0L, 0xC0C0C0L,  /* 6-11 */
    0xFFFFFFL, 0x800000L, 0xFFFFFFL, 0xC0C0C0L, 0x808080L, 0xC0C0C0L,  /* 12-17 */
    0x000000L, 0x000000L, 0xFFFFFFL                                  /* 18-20 */
};
/** Their brushes. */
HBRUSH sysbrush[NCOLORS];

/** The [colors] key names of WIN.INI, in COLOR_* order (3.1 SDK). */
static const char *const colornames[NCOLORS] = {
    "Scrollbar", "Background", "ActiveTitle", "InactiveTitle", "Menu", "Window",
    "WindowFrame", "MenuText", "WindowText", "TitleText", "ActiveBorder",
    "InactiveBorder", "AppWorkspace", "Hilight", "HilightText", "ButtonFace",
    "ButtonShadow", "GrayText", "ButtonText", "InactiveTitleText", "ButtonHilight"
};

/* ---- logs ---- */

/** @brief Writes a line of BOOTLOG.TXT (KERNEL.340). */
void diag(LPCSTR s)
{
    K_DIAGOUTPUT(s);
}

/** @brief Whether w16 keeps its log: [w16] userlog=1. */
static BOOL log_on(void)
{
    static int on = -1;                 /* not read yet */
    if (on < 0)
        on = GetPrivateProfileInt("w16", "userlog", 0, "SYSTEM.INI") != 0;
    return on;
}

/** @brief Adds a text to C:\USER.LOG, if it is kept. The file is closed again each
 *         time: Windows may stop at any point. */
void ulog(LPCSTR s)
{
    HFILE h;
    if (!log_on())
        return;
    h = _lopen(LOG_FILE, OF_WRITE);
    if (h == HFILE_ERROR)
        h = _lcreat(LOG_FILE, 0);
    if (h == HFILE_ERROR)
        return;
    _llseek(h, 0, 2);
    _lwrite(h, s, lstr_len(s));
    _lclose(h);
}

/** @brief Adds a text and a number, in hex, on a line. */
void ulogx(LPCSTR s, WORD v)
{
    char b[8];
    int i;
    if (!log_on())
        return;
    ulog(s);
    for (i = 3; i >= 0; i--, v >>= 4)
        b[i] = "0123456789ABCDEF"[v & 15];
    b[4] = '\r';
    b[5] = '\n';
    b[6] = 0;
    ulog(b);
}

/* ---- colours and brushes ---- */

/**
 * @brief Reads a number, the blanks before it skipped. @param end receives where it
 *        ends
 */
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

/** @brief Takes the colours from WIN.INI [colors]: "red green blue". */
static void load_colors(void)
{
    char buf[32];
    const char *p;
    int i, r, g, b;
    for (i = 0; i < NCOLORS; i++) {
        if (!GetProfileString("colors", colornames[i], "", buf, sizeof buf))
            continue;
        r = parse_int(buf, &p);
        g = parse_int(p, &p);
        b = parse_int(p, &p);
        syscolor[i] = RGB(r, g, b);
    }
}

/**
 * @brief Deletes an object USER made private (MakeObjectPrivate, so that it outlives
 *        the task that happened to be current): public again first.
 *
 * Measured on 3.1's GDI (GetHeapSpaces before and after, the install's own GDI.EXE
 * under w16's USER): DeleteObject of a private region returned TRUE and freed nothing;
 * every update region USER made stayed, and Control Panel's Desktop applet, whose blink
 * sample is shown and hidden every 1.2 s, used up GDI's heap in a few minutes
 * (CreateRectRgn then failed, and USER hung).
 * @param h the object, or 0
 */
void delete_private(HANDLE h)
{
    if (!h)
        return;
    G_MAKEOBJECTPRIVATE(h, FALSE);
    DeleteObject(h);
}

/** @brief Makes the colours' brushes, in place of those there were. */
void make_sysbrushes(void)
{
    int i;
    for (i = 0; i < NCOLORS; i++) {
        delete_private(sysbrush[i]);
        sysbrush[i] = CreateSolidBrush(syscolor[i]);
        G_MAKEOBJECTPRIVATE(sysbrush[i], TRUE);
    }
}

/** @brief Makes the 8 x 8 50% gray pattern (rows 55h, AAh), as USER does at boot
 *         (US1). */
static void make_gray(void)
{
    static WORD bits[8] = { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA };
    HBITMAP bm = CreateBitmap(8, 8, 1, 1, bits);
    hbrGray = CreatePatternBrush(bm);
    DeleteObject(bm);
    G_MAKEOBJECTPRIVATE(hbrGray, TRUE);
}

/* ---- metrics ---- */

/**
 * @brief The frames' width and what follows from it: the least size of a window has
 *        both frames in it.
 * @param n WIN.INI's or SPI_SETBORDER's number
 * @return the number used, 1 to 50 (3.1, US61)
 */
int border_width(int n)
{
    int more;
    n = max(n, 1);
    n = min(n, MAX_BORDER);
    more = 2 * (n + 1 - sysmet[SM_CXFRAME]);
    sysmet[SM_CXFRAME] = sysmet[SM_CYFRAME] = n + 1;
    sysmet[SM_CXMINTRACK] += more;
    sysmet[SM_CYMINTRACK] += more;
    sysmet[SM_CXMIN] = sysmet[SM_CXMINTRACK];
    sysmet[SM_CYMIN] = sysmet[SM_CYMINTRACK];
    return n;
}

/**
 * @brief Measures the system font.
 *
 * UNVERIFIED formula for its width: (width of the 52 letters / 26 + 1) / 2 gives
 * Windows 3.1's 8 for the VGA system font (US2).
 */
static void measure_font(void)
{
    static const char letters[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    HFONT old = SelectObject(hdcScreen, GetStockObject(SYSTEM_FONT));
    TEXTMETRIC tm;
    GetTextMetrics(hdcScreen, &tm);
    cySysChar = tm.tmHeight;
    cxSysChar = (LOWORD(GetTextExtent(hdcScreen, letters, 52)) / 26 + 1) / 2;
    SelectObject(hdcScreen, old);
}

/** @brief Icons' spacing from WIN.INI, never less than an icon. */
static int icon_space(LPCSTR key, int def, int icon)
{
    int n = GetProfileInt("desktop", key, def);
    return max(n, icon);
}

/**
 * @brief Sets the metrics that follow from the display and WIN.INI.
 *
 * UNVERIFIED derivations for the caption and the menu, equal to the observed values
 * with the VGA system font (16 pixels high): caption 20, menu 18.
 */
static void init_metrics(void)
{
    measure_font();
    sysmet[SM_CXSCREEN] = sysmet[SM_CXFULLSCREEN] = GetDeviceCaps(hdcScreen, HORZRES);
    sysmet[SM_CYSCREEN] = GetDeviceCaps(hdcScreen, VERTRES);
    sysmet[SM_CYCAPTION] = cySysChar + 4;
    sysmet[SM_CYMENU] = cySysChar + 2;
    sysmet[SM_CYFULLSCREEN] = sysmet[SM_CYSCREEN] - sysmet[SM_CYCAPTION];
    sysmet[SM_MOUSEPRESENT] = 1;
    sysmet[SM_SWAPBUTTON] = GetProfileInt("windows", "SwapMouseButtons", 0) != 0;
    sysmet[SM_CXICONSPACING] = icon_space("IconSpacing", 75, sysmet[SM_CXICON]);
    sysmet[SM_CYICONSPACING] = icon_space("IconVerticalSpacing", sysmet[SM_CYICONSPACING],
                                          sysmet[SM_CYICON]);
    sysmet[SM_MENUDROPALIGNMENT] = GetProfileInt("windows", "MenuDropAlignment", 0) != 0;
    border_width(GetProfileInt("windows", "BorderWidth", DEF_BORDER));
    sysmet[SM_CXDOUBLECLK] = GetProfileInt("windows", "DoubleClickWidth", 4);
    sysmet[SM_CYDOUBLECLK] = GetProfileInt("windows", "DoubleClickHeight", 4);
}

/* ---- the start ---- */

/** @brief Loads the fonts of WIN.INI [fonts], in file order. The key list is in a
 *         block of its own while it is read (2K of DGROUP for good was most of what
 *         made w16's USER's static data larger than 3.1's: US15). */
static void load_fonts(void)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, FONT_KEYS + FONT_NAME);
    char __far *keys, __far *val, __far *k;
    if (!g)
        return;
    keys = (char __far *)GlobalLock(g);
    val = keys + FONT_KEYS;
    GetProfileString("fonts", NULL, "", keys, FONT_KEYS);
    for (k = keys; *k; k += lstr_len(k) + 1)
        if (GetProfileString("fonts", k, "", val, FONT_NAME))
            AddFontResource(val);
    GlobalUnlock(g);
    GlobalFree(g);
}

/** What the drivers say of themselves (3.1 DDK: KBINFO, MOUSEINFO, CURSORINFO). */
static BYTE kbinfo[16];
static BYTE msinfo[16];
static BYTE cursorinfo[8];

/** @brief USER's start: uentry.asm's libentry. @return 1 */
int __far __cdecl user_init(HINSTANCE hinst)
{
    hInstUser = hinst;
    hModUser = K_GETEXEPTR(hinst);
    ulog("USER init\r\n");
    InitAtomTable(ATOM_BUCKETS);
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

    hwndDesktop = create_window(0, DESKTOP_CLASS, NULL,
                                WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | WS_VISIBLE,
                                0, 0, sysmet[SM_CXSCREEN], sysmet[SM_CYSCREEN],
                                0, 0, hInstUser, NULL);
    switch_init();
    input_enable();
    desk_init();                        /* pattern and wallpaper (desk.c) */
    redraw_screen();
    return 1;
}

/**
 * @brief USER.400: called by KERNEL once the shell is loaded, before it runs. (The boot
 *        drivers, [boot] drivers=, are opened at the shell's InitApp: driver.c.)
 */
void WINAPI FinalUserInit(void)
{
    diag("INIT=Final USER\r\n");
    load_taskman_name();
    G_FINALGDIINIT(hbrGray);
    booted = 1;
    diag("INITDONE=Final USER\r\n");
    diag("INIT=Installable Drivers\r\n");
    diag("INITDONE=Installable Drivers\r\n");
}

/* ---- what programs ask ---- */

/** @brief USER.179. */
int WINAPI GetSystemMetrics(int i)
{
    return i >= 0 && i < NMETRICS ? sysmet[i] : 0;
}

/** @brief USER.180. */
DWORD WINAPI GetSysColor(int i)
{
    return i >= 0 && i < NCOLORS ? syscolor[i] : 0;
}

/** @brief USER.181. A bad array: nothing (3.1, US27) */
void WINAPI SetSysColors(int n, const int __far *idx, const COLORREF __far *rgb)
{
    int i;
    if (GP_BAD(idx) || GP_BAD(rgb))
        return;
    for (i = 0; i < n; i++)
        if (idx[i] >= 0 && idx[i] < NCOLORS)
            syscolor[idx[i]] = rgb[i];
    make_sysbrushes();
    SendMessage(HWND_BROADCAST, WM_SYSCOLORCHANGE, 0, 0);
    redraw_screen();
}

/** @brief USER.243. */
DWORD WINAPI GetDialogBaseUnits(void)
{
    return MAKELONG(cxSysChar, cySysChar);
}

/**
 * @brief A heap's percentage free, as GetFreeSystemResources counts it: the free and
 *        total bytes GetHeapSpaces gives (the most the heap could span, growth
 *        included), each in whole kilobytes, free * 100 / total.
 */
static UINT heap_percent(WORD h)
{
    DWORD s = h ? K_GETHEAPSPACES(h) : 0;
    WORD total = HIWORD(s) >> 10;
    return total ? (LOWORD(s) >> 10) * 100 / total : 0;     /* at most 6300 */
}

/** @brief The least percentage free of USER's heaps: its DGROUP's, the menu heap's
 *         and the menu-string heap's. */
static UINT user_percent(void)
{
    UINT own = heap_percent((WORD)hInstUser);
    UINT menus = heap_percent(menu_heap_sel()), texts = heap_percent(menu_str_heap_sel());
    own = min(own, menus);
    return min(own, texts);
}

/**
 * @brief USER.284 (3.1 SDK): the percentage free of USER's heaps
 *        (GFSR_USERRESOURCES, 2), of GDI's (GFSR_GDIRESOURCES, 1) or the lower of the
 *        two (GFSR_SYSTEMRESOURCES, 0).
 *
 * Probe US14 on 3.1 fitted every value it saw, while menus, menu strings and windows
 * filled each heap in turn, to heap_percent's rule.
 * @return 0 for any other number (US14: for 3, FFFFh)
 */
UINT WINAPI GetFreeSystemResources(UINT what)
{
    static HMODULE hgdi;
    UINT user, gdi;
    if (what == GFSR_USERRESOURCES)
        return user_percent();
    if (what != GFSR_GDIRESOURCES && what != GFSR_SYSTEMRESOURCES)
        return 0;
    if (!hgdi)
        hgdi = GetModuleHandle("GDI");
    gdi = heap_percent((WORD)hgdi);
    if (what == GFSR_GDIRESOURCES)
        return gdi;
    user = user_percent();
    return min(user, gdi);
}

/** @brief The library's end: nothing to do. */
int WINAPI WEP(int n)
{
    (void)n;
    return 1;
}
