/**
 * @file driver.c
 * @brief Installable drivers: OpenDriver, CloseDriver, SendDriverMessage,
 *        DefDriverProc, GetDriverModuleHandle, GetDriverInfo, GetNextDriver,
 *        the boot drivers of SYSTEM.INI [boot] drivers=, and the messages
 *        drivers get when a task or Windows ends (ARCHITECTURE.md 10.7).
 *
 * Sources: Windows 3.1 SDK, Programmer's Reference Vol. 1 ch. 25, Vol. 2
 * (the functions, DriverProc), Vol. 3 (DRIVERINFOSTRUCT); the rest is
 * what probe DRP (tests/drv/drp.c, with its driver DRT.DLL) saw on 3.1's
 * USER, and US1's boot trace (MMSYSTEM's DRV_LOAD with handle 1, then its
 * OpenDriver("timer") = 2):
 *   - A handle is the lowest free number from 1, taken when OpenDriver
 *     starts (a driver opened inside another's DRV_LOAD gets the next);
 *     the open instances form a list in the order their opens finished,
 *     which GetNextDriver walks (GND_REVERSE backwards; with
 *     GND_FIRSTINSTANCEONLY only each module's first instance in the
 *     list, also backwards).
 *   - OpenDriver(name, NULL): [drivers] name=FILE OPTIONS in SYSTEM.INI,
 *     else name is the file itself (options ""); with a section, name
 *     must be in it. The file is loaded (LoadLibrary, once per instance:
 *     its usage counts the instances) and its DRIVERPROC export called.
 *     A module's first instance gets message 0, DRV_LOAD and DRV_ENABLE
 *     (identifier 0); a DRV_LOAD answered 0 ends there (the module freed,
 *     no more messages). Every instance gets DRV_OPEN with identifier =
 *     its handle, lParam1 = the options (never NULL), lParam2 = OpenDriver's
 *     lParam; its answer is the identifier later messages carry, and 0
 *     fails the open (a first instance then gets DRV_DISABLE, DRV_FREE).
 *     The alias GetDriverInfo gives is the name as passed.
 *   - CloseDriver: DRV_CLOSE with the instance's identifier and the two
 *     parameters; 0 keeps the instance open and is returned. Otherwise
 *     the identifier becomes 0, and the module's last instance gets
 *     DRV_DISABLE and DRV_FREE.
 *   - DRV_DISABLE carries the instance's identifier, DRV_FREE always 0.
 *   - DefDriverProc: 1 for DRV_LOAD, DRV_ENABLE, DRV_DISABLE, DRV_FREE and
 *     DRV_INSTALL of a handle that is open (or being opened); 0 otherwise.
 *   - GetDriverInfo: only with length = sizeof(DRIVERINFOSTRUCT) (134);
 *     else 0 and nothing written.
 *   - Boot drivers ([boot] drivers=, e.g. mmsystem.dll) are opened at the
 *     first InitApp once Windows is up (the shell's, US1): message 0,
 *     DRV_LOAD, DRV_ENABLE, no DRV_OPEN (identifier 0).
 *   - A task that ends (USER's signal procedure) leaves its drivers open;
 *     each module's first instance gets DRV_EXITAPPLICATION
 *     (DRVEA_NORMALEXIT) in the task's context.
 *   - ExitWindows: each module's first instance gets DRV_EXITSESSION, then
 *     DRV_DISABLE and DRV_FREE; the other instances nothing.
 *   - Around a DOS program in Standard mode (DisableOEMLayer,
 *     EnableOEMLayer; tests/timer/tdos.sh, TMS.DRV under 3.1's USER): the
 *     timer driver gets DRV_DISABLE with its identifier, in WINOLDAP's
 *     task, while SYSTEM.DRV's timers and the keyboard are still enabled
 *     and the display still in mode 12h, and DRV_ENABLE with its
 *     identifier after SYSTEM.EnableSystemTimers and KEYBOARD.Enable; 3.1's
 *     TIMER.DRV gives INT 8 back and takes it again then. A boot driver
 *     opened after MMSYSTEM (DRT.DLL) gets DRV_DISABLE before the timer
 *     driver (INT 8 still the timer driver's) and DRV_ENABLE after it
 *     (INT 8 the timer driver's again): DRV_DISABLE goes through the list
 *     backwards, DRV_ENABLE forwards. Nothing in 386 Enhanced mode.
 * UNVERIFIED: the order among several modules at task and Windows exit
 * (the probe has one module), whether MMSYSTEM gets DRV_DISABLE and
 * DRV_ENABLE around a DOS program (DRT.DLL, another boot driver, does),
 * DRVEA_ABNORMALEXIT for a task killed after a fault, how many drivers
 * 3.1 can have open (64 here), and what message 0 means.
 */
#include "user.h"

/** How many drivers can be open. */
#define NDRV        64
/** The message before a module's DRV_LOAD (UNVERIFIED what it means). */
#define DRV_FIRST   0
/** The longest file name and options of a driver, with their NULs. */
#define FILE_SIZE   128

typedef LRESULT (__far __pascal *DRVPROC)(DWORD, HDRVR, UINT, LPARAM, LPARAM);

/** An open driver. */
typedef struct DRV {
    WORD used;                  /* the handle is taken */
    WORD listed;                /* in the list (the open has finished) */
    WORD next;                  /* the next handle in the list, 0: none */
    HMODULE hmod;
    DRVPROC proc;
    DWORD id;                   /* DRV_OPEN's answer */
    char alias[FILE_SIZE];
} DRV;

static DRV __far *drv;          /* NDRV entries, handle h at drv[h - 1] */
static WORD drvhead;            /* the first handle in the list */

/* ---- the table and the list ---- */

/** @brief Makes the table, once. @return FALSE without memory */
static BOOL drv_init(void)
{
    HGLOBAL g;
    if (drv)
        return TRUE;
    g = GlobalAlloc(GMEM_FIXED | GMEM_SHARE | GMEM_ZEROINIT, (DWORD)NDRV * sizeof(DRV));
    if (!g)
        return FALSE;
    drv = (DRV __far *)GlobalLock(g);
    return TRUE;
}

/** @brief A handle's entry; good for ever, the table is fixed. */
static DRV __far *entry(WORD h)
{
    return &drv[h - 1];
}

/** @brief The entry of a handle that is taken; NULL for any other. */
static DRV __far *drv_of(HDRVR h)
{
    WORD i = (WORD)h;
    return drv && i && i <= NDRV && entry(i)->used ? entry(i) : NULL;
}

/** @brief The entry of a driver that is open; NULL for any other handle. */
static DRV __far *listed(HDRVR h)
{
    DRV __far *d = drv_of(h);
    return d && d->listed ? d : NULL;
}

/** @brief Whether h is the first instance of its module in the list. */
static BOOL first_instance(WORD h)
{
    WORD k = drvhead;
    while (k && entry(k)->hmod != entry(h)->hmod)
        k = entry(k)->next;
    return k == h;
}

/** @brief Whether a module has an instance, open or being opened. @param
 *         except a handle that does not count */
static BOOL module_open(HMODULE m, WORD except)
{
    WORD k;
    for (k = 1; k <= NDRV; k++)
        if (k != except && entry(k)->used && entry(k)->hmod == m)
            return TRUE;
    return FALSE;
}

/** @brief The link that holds h; the list's end for one that is not in it. */
static WORD *link_to(WORD h)
{
    WORD *link = &drvhead;
    while (*link && *link != h)
        link = &entry(*link)->next;
    return link;
}

/** @brief Takes a driver out of the list. */
static void unlist(WORD h)
{
    WORD *link = link_to(h);
    if (*link)
        *link = entry(h)->next;
    entry(h)->next = 0;
    entry(h)->listed = 0;
}

/** @brief Puts a driver at the list's end. */
static void append(WORD h)
{
    *link_to(0) = h;
    entry(h)->next = 0;
    entry(h)->listed = 1;
}

/** @brief Calls a driver. @param id the identifier it gets */
static LRESULT call(WORD h, DWORD id, UINT msg, LPARAM l1, LPARAM l2)
{
    return entry(h)->proc(id, (HDRVR)h, msg, l1, l2);
}

/* ---- opening and closing ---- */

/** @brief Whether a character stands between words. */
static BOOL is_blank(char c)
{
    return c == ' ' || c == '\t';
}

/**
 * @brief Splits the first word, a file, off a string.
 * @param s    the string: words apart by blanks and commas
 * @param file receives the word
 * @param n    file's size
 * @return the rest, after blanks
 */
static LPSTR split(LPSTR s, LPSTR file, WORD n)
{
    WORD i = 0;
    while (is_blank(*s))
        s++;
    for (; *s && !is_blank(*s) && *s != ','; s++)
        if (i + 1 < n)
            file[i++] = *s;
    file[i] = 0;
    while (is_blank(*s) || *s == ',')
        s++;
    return s;
}

/** @brief Takes the lowest free handle. @return it, 0 if there is none */
static WORD take_handle(void)
{
    WORD h;
    for (h = 1; h <= NDRV; h++)
        if (!entry(h)->used) {
            fmemset(entry(h), 0, sizeof(DRV));
            entry(h)->used = 1;
            return h;
        }
    return 0;
}

/** @brief Gives a handle back, and its instance of the module. */
static void drop_handle(WORD h)
{
    HMODULE m = entry(h)->hmod;
    entry(h)->used = 0;
    if (m)
        FreeLibrary(m);
}

/**
 * @brief Loads a driver's file.
 *
 * No "Cannot find" box for a missing file (3.1: OpenDriver of a name with no
 * file, MMSYSTEM's "joystick" at boot, DRP's "nothere", gave 0 and nothing on
 * the screen).
 * @return FALSE if it is missing, or no driver
 */
static BOOL load_file(DRV __far *d, LPCSTR file)
{
    UINT mode = SetErrorMode(SEM_NOOPENFILEERRORBOX);
    HMODULE m = LoadLibrary(file);
    SetErrorMode(mode);
    if ((UINT)m < 32)
        return FALSE;
    d->hmod = m;
    d->proc = (DRVPROC)GetProcAddress(m, "DRIVERPROC");
    return d->proc != 0;
}

/** @brief Ends a module as its last instance goes: DRV_DISABLE with the
 *         identifier, DRV_FREE. */
static void free_driver(WORD h)
{
    call(h, entry(h)->id, DRV_DISABLE, 0, 0);
    call(h, 0, DRV_FREE, 0, 0);
}

/**
 * @brief Tells a driver that it is opened.
 * @param opts its options
 * @param l    OpenDriver's lParam
 * @param boot TRUE for a boot driver: no DRV_OPEN
 * @return FALSE if it does not want to be
 */
static BOOL start_driver(WORD h, LPSTR opts, LPARAM l, BOOL boot)
{
    BOOL first = !module_open(entry(h)->hmod, h);
    if (first) {
        call(h, 0, DRV_FIRST, 0, 0);
        if (!call(h, 0, DRV_LOAD, 0, 0))
            return FALSE;
        call(h, 0, DRV_ENABLE, 0, 0);
    }
    if (boot)
        return TRUE;
    entry(h)->id = call(h, h, DRV_OPEN, (LPARAM)opts, l);
    if (entry(h)->id)
        return TRUE;
    if (first)
        free_driver(h);
    return FALSE;
}

/**
 * @brief Opens a driver.
 * @param name its name in SYSTEM.INI, or its file
 * @param sec  the section, NULL for [drivers]
 * @param l    OpenDriver's lParam
 * @param boot TRUE for a boot driver
 * @return its handle, 0 on failure
 */
static HDRVR open_driver(LPCSTR name, LPCSTR sec, LPARAM l, BOOL boot)
{
    static char ent[160];       /* (not reentered before it is used up) */
    char file[FILE_SIZE], opts[FILE_SIZE];
    WORD h;
    if (!drv_init() || !name || !*name)
        return 0;
    if (!GetPrivateProfileString(sec ? sec : "drivers", name, "", ent, sizeof ent, "SYSTEM.INI")) {
        if (sec)
            return 0;
        lstr_cpyn(ent, name, sizeof ent);
    }
    lstr_cpyn(opts, split(ent, file, sizeof file), sizeof opts);
    h = take_handle();
    if (!h)
        return 0;
    lstr_cpyn(entry(h)->alias, name, FILE_SIZE);
    if (!load_file(entry(h), file) || !start_driver(h, opts, l, boot)) {
        drop_handle(h);
        return 0;
    }
    append(h);
    return (HDRVR)h;
}

/** @brief USER.252. @return the handle, 0 on failure */
HDRVR WINAPI OpenDriver(LPCSTR name, LPCSTR sec, LPARAM l)
{
    return open_driver(name, sec, l, FALSE);
}

/** @brief USER.253. @return DRV_CLOSE's answer: 0, and the driver stays open;
 *         0 for a bad handle */
LRESULT WINAPI CloseDriver(HDRVR hd, LPARAM l1, LPARAM l2)
{
    DRV __far *d = listed(hd);
    WORD h = (WORD)hd;
    LRESULT r = d ? call(h, d->id, DRV_CLOSE, l1, l2) : 0;
    if (!r)
        return 0;
    d->id = 0;
    if (!module_open(d->hmod, h))
        free_driver(h);
    unlist(h);
    drop_handle(h);
    return r;
}

/* ---- the other functions ---- */

/** @brief USER.251. @return the driver's answer; 0 for a bad handle */
LRESULT WINAPI SendDriverMessage(HDRVR hd, UINT msg, LPARAM l1, LPARAM l2)
{
    DRV __far *d = listed(hd);
    return d ? call((WORD)hd, d->id, msg, l1, l2) : 0;
}

/**
 * @brief USER.255. @return 1 for the messages every driver takes, 0 for others and
 *        for a handle that is not taken
 */
LRESULT WINAPI DefDriverProc(DWORD id, HDRVR hd, UINT msg, LPARAM l1, LPARAM l2)
{
    (void)id, (void)l1, (void)l2;
    if (!drv_of(hd))
        return 0;
    switch (msg) {
    case DRV_LOAD:
    case DRV_ENABLE:
    case DRV_DISABLE:
    case DRV_FREE:
    case DRV_INSTALL:
        return 1;
    }
    return 0;
}

/** @brief USER.254. @return 0 for a bad handle */
HINSTANCE WINAPI GetDriverModuleHandle(HDRVR hd)
{
    DRV __far *d = listed(hd);
    return d ? d->hmod : 0;
}

/**
 * @brief USER.256. @param dis receives it; its length is set by the caller
 * @return FALSE for a bad handle or length
 */
BOOL WINAPI GetDriverInfo(HDRVR hd, DRIVERINFOSTRUCT __far *dis)
{
    DRV __far *d = listed(hd);
    if (!d || GP_BAD(dis) || dis->length != sizeof(DRIVERINFOSTRUCT))
        return FALSE;
    dis->hDriver = hd;
    dis->hModule = d->hmod;
    lstr_cpyn(dis->szAliasName, d->alias, sizeof dis->szAliasName);
    return TRUE;
}

/**
 * @brief USER.257.
 * @param hd    a driver, 0 for the list's start (its end with GND_REVERSE)
 * @param flags GND_ flags
 * @return the next one, 0 for none
 */
HDRVR WINAPI GetNextDriver(HDRVR hd, DWORD flags)
{
    BOOL firsts = (flags & GND_FIRSTINSTANCEONLY) != 0, back = (flags & GND_REVERSE) != 0;
    WORD h = (WORD)hd, k, last = 0;
    if (!drv || (h && !listed(hd)))
        return 0;
    /* backwards: the last match before h */
    for (k = h && !back ? entry(h)->next : drvhead; k && !(back && k == h); k = entry(k)->next) {
        if (firsts && !first_instance(k))
            continue;
        if (!back)
            return (HDRVR)k;
        last = k;
    }
    return (HDRVR)last;
}

/* ---- the drivers and Windows ---- */

/**
 * @brief Opens the drivers of SYSTEM.INI's [boot] drivers=, at the first InitApp
 *        once Windows is up.
 */
void open_boot_drivers(void)
{
    static BOOL done;
    char list[128];
    char name[80];
    LPSTR p;
    if (done)
        return;
    done = TRUE;
    GetPrivateProfileString("boot", "drivers", "", list, sizeof list, "SYSTEM.INI");
    for (p = list; *p;) {
        p = split(p, name, sizeof name);
        if (!*name)
            break;
        open_driver(name, NULL, 0, TRUE);
    }
}

/**
 * @brief The open drivers now, in the list's order.
 *
 * A copy: a driver closing itself (or another) from its DriverProc
 * ended a walk of the live list early (USER audit, sweep).
 * @param l receives up to NDRV handles
 * @return how many
 */
static WORD list_now(WORD *l)
{
    WORD k, n = 0;
    if (drv)
        for (k = drvhead; k && n < NDRV; k = entry(k)->next)
            l[n++] = k;
    return n;
}

/** @brief Whether a driver of list_now's is still one to send to. */
static BOOL still_first(WORD h)
{
    return entry(h)->used && first_instance(h);
}

/**
 * @brief Sends a message to each module's first instance, with its identifier.
 * @param l1   its lParam1
 * @param back TRUE to go through the list backwards
 */
static void to_firsts(UINT msg, LPARAM l1, BOOL back)
{
    WORD l[NDRV], n = list_now(l), i, h;
    for (i = 0; i < n; i++) {
        h = l[back ? n - 1 - i : i];
        if (still_first(h))
            call(h, entry(h)->id, msg, l1, 0);
    }
}

/** @brief A task ends: USER's signal procedure, in its context. @param killed
 *         TRUE after a fault (DRVEA_ABNORMALEXIT, UNVERIFIED) */
void drivers_task_exit(BOOL killed)
{
    to_firsts(DRV_EXITAPPLICATION, killed ? DRVEA_ABNORMALEXIT : DRVEA_NORMALEXIT, FALSE);
}

/** @brief Around a DOS program in Standard mode: DRV_DISABLE, the list
 *         backwards, or DRV_ENABLE, forwards. @param enable TRUE after it */
void drivers_oem(BOOL enable)
{
    to_firsts(enable ? DRV_ENABLE : DRV_DISABLE, 0, !enable);
}

/** @brief Windows ends (ExitWindows). */
void drivers_exit_session(void)
{
    WORD l[NDRV], i, n;
    to_firsts(DRV_EXITSESSION, 0, FALSE);
    n = list_now(l);
    for (i = 0; i < n; i++)
        if (still_first(l[i]))
            free_driver(l[i]);
}
