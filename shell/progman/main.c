/*
 * main.c - Program Manager frame window, menus, and PROGMAN.INI.
 *
 * Observed on Windows 3.1 (SNAP.EXE dump): the frame is class "Progman",
 * style WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_CLIPSIBLINGS; the MDI
 * client has ID 1 and style WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN |
 * WS_BORDER; group windows are class "PMGroup" with IDs from 500.
 * PROGMAN.INI: [Settings] Window=left top right bottom showcmd (1 seen),
 * Order=<GroupN numbers, bottom of the z-order first>; [Groups] GroupN=.
 */
#include "progman.h"
#include <dde.h>

HINSTANCE g_hinst;
HWND g_frame, g_client;
BOOL g_autoarrange, g_minonrun, g_savesettings = TRUE;
BOOL g_isshell;                         /* SYSTEM.INI shell= is us */
BOOL g_norun, g_noclose, g_nosave, g_nofilemenu;   /* [Restrictions] */
UINT g_editlevel;
BOOL g_stock_limits;                    /* 3.1's DDE length and item limits */
char g_ini[] = "PROGMAN.INI";

static char cls_frame[] = "Progman";
static char s_settings[] = "Settings";
static char s_groups[] = "Groups";
static HMENU window_menu;
static HMENU file_menu;                 /* by handle: a maximised group's
                                           control menu comes first in the
                                           bar and shifts the positions */

/* Wine delivers commands from a maximized group's control menu (in the
   menu bar) to the frame as WM_SYSCOMMAND, where Windows 3.1 has them
   reach the group (observed, tests under Wine 11: SC_CLOSE at the frame
   closed Program Manager). The frame notes when that menu was last used
   and passes such a command on. */
static HWND menu_child;                 /* group whose control menu was used */
static DWORD menu_closed_at;            /* GetTickCount when the menu closed */

/* ---- settings ---- */

/* Options > Auto Arrange, Minimize on Use, Save Settings on Exit:
   observed, toggling one writes its key at once ("1" or "0"; an
   untouched PROGMAN.INI has none of them) and Order= without leading
   blank, even under NoSaveSettings (tests/scripts/pm/restrict*.txt). */
static void write_order(BOOL leading);

static BOOL ini_bool(const char *key, BOOL def)
{
    return GetPrivateProfileInt(s_settings, key, def, g_ini) != 0;
}

static void ini_put_option(const char *key, BOOL v)
{
    WritePrivateProfileString(s_settings, key, v ? "1" : "0", g_ini);
    write_order(FALSE);
}

static void group_key(char *key, int n)     /* "GroupN": N fits an int */
{
    s_cpy(key, "Group", 12);
    s_utoa(key + 5, n);
}

/* The groups read so far, their windows still to come. */
typedef struct {
    WORD FAR *tried;                    /* GroupN numbers tried */
    LPVOID FAR *model;                  /* the groups read, in order */
    WORD ntried, nmodel;
} loading;

/* Read GroupN= once (n > 0). */
static void load_group_n(int n, loading *l)
{
    char key[12];
    LPSTR path;
    WORD k;
    WORD FAR *grown;
    LPVOID FAR *more;
    if (n <= 0)
        return;
    for (k = 0; k < l->ntried; k++)
        if (l->tried[k] == (WORD)n)
            return;
    grown = (WORD FAR *)mem_realloc((LPSTR)l->tried, (l->ntried + 1UL) * sizeof(WORD));
    if (!grown)
        return;
    l->tried = grown;
    grown[l->ntried++] = n;
    more = (LPVOID FAR *)mem_realloc((LPSTR)l->model, (l->nmodel + 1UL) * sizeof(LPVOID));
    if (!more)
        return;
    l->model = more;
    group_key(key, n);
    if ((path = profile_get(s_groups, key, g_ini)) != NULL) {
        if ((more[l->nmodel] = group_read(path, n)) != NULL)
            l->nmodel++;
        mem_free(path);
    }
}

/* Order lists GroupN numbers bottom to top; create them in that order
   so the last one ends up active. Then every other GroupN= of [Groups],
   in the file's order (observed, tests/scripts/dde/order.txt: with
   Order=" 3 1" Windows 3.1 loaded Group3, Group1, then Group2 and
   Group4, each on top of the last; without Order= all four in turn).
   Every file is read before any window is made (observed: 3.1's box for
   a damaged file comes up over an empty Program Manager, the groups
   before it in Order= not shown yet). */
BOOL g_newdriver;

/**
 * @brief Whether the display driver changed since Program Manager last
 *        ran: PROGMAN.INI [Settings] display.drv against SYSTEM.INI [boot]
 *        display.drv (case aside); a missing key counts as a change.
 *        Observed on Windows 3.1 (tests/scripts/pm/dispdrv.txt,
 *        dispnone.txt): with ega.drv there, or none, on VGA.DRV, every
 *        group's icons were taken again from their files and the group
 *        files written (STARTUP.GRP, with no items, as it was), and
 *        display.drv=vga.drv written to PROGMAN.INI (appended when the key
 *        was missing).
 * @param drv gets SYSTEM.INI's driver
 * @param n its size
 * @return TRUE if it changed
 */
static BOOL driver_changed(char *drv, int n)
{
    char old[80];
    GetPrivateProfileString("boot", "display.drv", "", drv, n, "SYSTEM.INI");
    GetPrivateProfileString(s_settings, "display.drv", "", old, sizeof old, g_ini);
    return lstrcmpi(old, drv) != 0;
}

void load_groups(void)
{
    char drv[80];
    BOOL changed = driver_changed(drv, sizeof drv);
    LPSTR order = profile_get(s_settings, "Order", g_ini);
    LPSTR keys = profile_keys(s_groups, g_ini);
    const char FAR *p = order;
    loading l;
    WORD k;
    int n;

    g_newdriver = changed;

    l.tried = NULL;
    l.model = NULL;
    l.ntried = l.nmodel = 0;
    if (order)
        while ((n = s_atoi(&p)) > 0)
            load_group_n(n, &l);
    for (p = keys; p && *p; p += s_len(p) + 1) {
        const char FAR *d = p + 5;
        if (s_len(p) > 5 && (p[0] | 0x20) == 'g' && (p[1] | 0x20) == 'r' &&
            (p[2] | 0x20) == 'o' && (p[3] | 0x20) == 'u' && (p[4] | 0x20) == 'p' &&
            *d >= '0' && *d <= '9') {
            n = s_atoi(&d);
            if (!*d)                    /* "Group12", nothing after */
                load_group_n(n, &l);
        }
    }
    for (k = 0; k < l.nmodel; k++)
        group_open(l.model[k]);
    /* the top group is the active one, an icon too (observed on 3.1:
       Order=" 2 4 1 3" with Games minimised came up with Games' icon
       active, its title highlighted; minimising it had passed the
       activation on to Main here) */
    {
        HWND top = GetWindow(g_client, GW_CHILD);
        while (top && !group_name(top))
            top = GetWindow(top, GW_HWNDNEXT);
        if (top && top != (HWND)(WORD)SendMessage(g_client, WM_MDIGETACTIVE, 0, 0))
            SendMessage(g_client, WM_MDIACTIVATE, (WPARAM)top, 0);
    }
    mem_free(order);
    mem_free(keys);
    mem_free((LPSTR)l.tried);
    mem_free((LPSTR)l.model);
    if (g_newdriver && drv[0])
        WritePrivateProfileString(s_settings, "display.drv", drv, g_ini);
    g_newdriver = FALSE;
}

/* Order=: the groups' GroupN numbers in z-order, bottom first. Observed:
   written on exit each preceded by a blank ("Order= 2 3 4 1"), but when a
   group is created only separated by blanks ("Order=2 3 4 1 5"). */
LPSTR order_string(BOOL leading)
{
    LPSTR buf = s_dup("");
    HWND w, last = NULL;
    char num[8];
    int n;
    if (!buf)
        return NULL;
    for (w = GetWindow(g_client, GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT))
        last = w;
    for (w = last; w; w = GetWindow(w, GW_HWNDPREV))
        if ((n = group_ininum(w)) != 0) {
            num[0] = ' ';
            s_utoa(num + 1, n);
            if (!s_append(&buf, buf[0] || leading ? num : num + 1))
                break;
        }
    return buf;
}

static void write_order(BOOL leading)
{
    LPSTR buf = order_string(leading);
    /* no groups: no Order= (observed: 3.1 with an empty [Groups] wrote
       none, tests/scripts/pm/audnogrp.txt) */
    if (buf && buf[0])
        WritePrivateProfileString(s_settings, "Order", buf, g_ini);
    mem_free(buf);
}

/* Record a new group file under the lowest free GroupN (observed: with
   Group1..4 taken, the new one became Group5). Order= is rewritten when
   the window exists, by the caller. */
int ini_add_group(const char FAR *path)
{
    char key[12];
    int n;
    for (n = 1;; n++) {
        LPSTR have;
        group_key(key, n);
        have = profile_get(s_groups, key, g_ini);
        if (!have)
            break;
        mem_free(have);
    }
    WritePrivateProfileString(s_groups, key, path, g_ini);
    return n;
}

/* On saving: GroupN= as the file's full name, if it is not that yet
   (observed: 3.1 wrote Group1=MAIN.GRP back as C:\WINDOWS\MAIN.GRP) */
void ini_save_group(int n, const char FAR *path)
{
    char key[12];
    LPSTR have;
    group_key(key, n);
    have = profile_get(s_groups, key, g_ini);
    if (!have || s_icmp(have, path))
        WritePrivateProfileString(s_groups, key, path, g_ini);
    mem_free(have);
}

void ini_set_group(int n, const char FAR *path)
{
    char key[12];
    group_key(key, n);
    WritePrivateProfileString(s_groups, key, path, g_ini);
}

/* Remove GroupN=. With `order` (from order_string before the group's
   window went away), also write that as Order=: observed, deleting a
   group writes Order= without leading blank and still naming the deleted
   group, until Order= is next written in full. UNVERIFIED as a rule:
   with two groups made by DDE CreateGroup, 3.1 wrote no Order= when
   either or both were deleted (ARCHITECTURE.md 9.6). */
void ini_remove_group(int n, LPSTR order)
{
    char key[12];
    group_key(key, n);
    WritePrivateProfileString(s_groups, key, NULL, g_ini);
    if (order)
        WritePrivateProfileString(s_settings, "Order", order, g_ini);
}

/* Observed: creating a group writes Order= in full, as on exit. */
void ini_groups_changed(void)
{
    write_order(TRUE);
}

/* Start each program named in WIN.INI [windows] key (blank- or
   comma-separated). */
static void run_list(const char *key, BOOL minimized)
{
    LPSTR list = profile_get("windows", key, "WIN.INI");
    LPSTR p = list;
    if (!list)
        return;
    while (*p) {
        LPSTR w;
        while (*p == ' ' || *p == ',' || *p == '\t')
            p++;
        w = p;
        while (*p && *p != ' ' && *p != ',' && *p != '\t')
            p++;
        if (*p)
            *p++ = 0;
        if (*w) {
            /* in the program's own directory (3.1 and WfW 3.11: CWD.EXE,
               tests/apps/cwd.c) */
            char dir[128];
            int i, n = 0;
            for (i = 0; w[i] && i < (int)sizeof dir - 1; i++) {
                dir[i] = w[i];
                if (w[i] == '\\' || w[i] == ':')
                    n = i + 1;
            }
            if (n > 1 && dir[n - 1] == '\\' && dir[n - 2] != ':')
                n--;                    /* C:\DIR, but C:\ */
            dir[n] = 0;
            pm_exec(g_frame, w, n ? dir : NULL, minimized, FALSE);
        }
    }
    mem_free(list);
}

/* As the shell, Program Manager starts the session's programs (observed:
   with w16's Program Manager as the shell and nothing doing this, a
   WIN.INI load= program never ran; with the original it did). load=
   programs start minimized, run= ones normally, then the StartUp group
   (named by PROGMAN.INI [Settings] Startup=, else "StartUp") unless
   Shift is held. */
static void start_session(void)
{
    LPSTR name;
    HWND w;
    run_list("load", TRUE);
    run_list("run", FALSE);
    if (GetKeyState(VK_SHIFT) < 0)
        return;
    name = profile_get(s_settings, "Startup", g_ini);
    for (w = GetWindow(g_client, GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT))
        if (group_name(w) && !s_icmp(group_name(w), name ? name : "StartUp")) {
            group_run_all(w);
            break;
        }
    mem_free(name);
}

/* Window=, Order= and the groups: on exit with Save Settings on Exit, and
   at once with Shift+File>Exit. Observed: never under NoSaveSettings, not
   on exit nor with Shift. */
static void save_settings(BOOL now)
{
    char buf[48];                       /* four ints and a digit */
    WINDOWPLACEMENT wp;
    RECT *r = &wp.rcNormalPosition;

    if (g_nosave || (!g_savesettings && !now))
        return;

    wp.length = sizeof wp;
    GetWindowPlacement(g_frame, &wp);
    s_itoa(buf, r->left);
    s_cat(buf, " ", sizeof buf);
    s_itoa(buf + s_len(buf), r->top);
    s_cat(buf, " ", sizeof buf);
    s_itoa(buf + s_len(buf), r->right);
    s_cat(buf, " ", sizeof buf);
    s_itoa(buf + s_len(buf), r->bottom);
    s_cat(buf, IsZoomed(g_frame) ? " 3" : " 1", sizeof buf);   /* UNVERIFIED: 3 */
    WritePrivateProfileString(s_settings, "Window", buf, g_ini);
    group_save_paths();
    write_order(TRUE);
    group_save_all();
}

/* DDE ExitProgman (not as the shell): save, then end. Observed:
   ExitProgman(1) saves even with Save Settings on Exit off;
   ExitProgman(0) saves as an ordinary exit would. */
void pm_exit(BOOL save)
{
    save_settings(save);
    DestroyWindow(g_frame);
}

static void check(int id, BOOL on)
{
    CheckMenuItem(GetMenu(g_frame), id, MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
}

/* ---- PROGMAN.INI [Restrictions] ----
 * Observed on Windows 3.1 (tests/scripts/pm/restrict*.txt). A key is on
 * when GetPrivateProfileInt gives non-zero ("1", "2", "-1", " 1"; "yes"
 * is 0, off); EditLevel counts from 1 up (9 acts as 4).
 *   NoRun           File > Run grayed.
 *   NoClose         File > Exit and the system menu's Close grayed; Close,
 *                   Alt+F4 and DDE ExitProgman do nothing. Windows can still
 *                   end (ExitWindows from another program).
 *   NoSaveSettings  Options > Save Settings on Exit grayed and unchecked;
 *                   Window=, Order= and the groups are not saved, on exit or
 *                   with Shift+Exit (options toggled are still written).
 *   NoFileMenu      no File menu; its accelerators (F7, F8, Del, Alt+Enter)
 *                   do nothing, Enter still opens.
 *   EditLevel=1     no groups created, deleted or changed: File > New goes
 *                   straight to Program Item Properties in an open group
 *                   and is grayed for a minimized one; Delete is grayed for
 *                   a group; Program Group Properties shows everything
 *                   disabled (OK too; Cancel is the default button).
 *   EditLevel=2     also no items created, deleted, moved or copied: New,
 *                   Move, Copy, Delete grayed.
 *   EditLevel=3     also the command line: in Program Item Properties the
 *                   Command Line and Browse are disabled.
 *   EditLevel=4     nothing changes: Program Item Properties all disabled
 *                   but Cancel (the default) and Help.
 * DDE commands are not restricted (CreateGroup, AddItem, DeleteItem,
 * DeleteGroup answered as without restrictions), nor are files dropped
 * from File Manager (added under EditLevel 2). */
static void read_restrictions(void)
{
    static char s_restr[] = "Restrictions";
    g_norun = GetPrivateProfileInt(s_restr, "NoRun", 0, g_ini) != 0;
    g_noclose = GetPrivateProfileInt(s_restr, "NoClose", 0, g_ini) != 0;
    g_nosave = GetPrivateProfileInt(s_restr, "NoSaveSettings", 0, g_ini) != 0;
    g_nofilemenu = GetPrivateProfileInt(s_restr, "NoFileMenu", 0, g_ini) != 0;
    g_editlevel = GetPrivateProfileInt(s_restr, "EditLevel", 0, g_ini);
}

/* Is File menu command id grayed for the active group g? Observed (also
   without restrictions): Move and Copy are grayed unless an open group
   has a selected item; Open is grayed in an open group without items;
   with no group at all, Open, Move, Copy, Delete and Properties are
   grayed (tests/scripts/pm/audnogrp.txt). */
static BOOL file_grayed(HWND g, WORD id)
{
    BOOL iconic = g && IsIconic(g);
    BOOL item = g && !iconic && group_selected_name(g) != NULL;
    switch (id) {
    case IDM_NEW:    return g_editlevel >= 2 || (g_editlevel >= 1 && (!g || iconic));
    case IDM_OPEN:   return !g || (!iconic && !item);
    case IDM_MOVE:
    case IDM_COPY:   return g_editlevel >= 2 || !item;
    case IDM_DELETE: return !g || g_editlevel >= 2 || (g_editlevel >= 1 && !item);
    case IDM_PROPERTIES: return !g;
    case IDM_RUN:    return g_norun;
    case IDM_EXIT:   return g_noclose;
    }
    return FALSE;
}

static void file_menu_state(HMENU m)
{
    static const UINT ids[8] = { IDM_NEW, IDM_OPEN, IDM_MOVE, IDM_COPY, IDM_DELETE,
                                 IDM_PROPERTIES, IDM_RUN, IDM_EXIT };
    HWND g = (HWND)(WORD)SendMessage(g_client, WM_MDIGETACTIVE, 0, 0);   /* (once) */
    int i;
    for (i = 0; i < 8; i++)
        /* observed: grayed and disabled (state 3, tests/scripts/pm/audmaxmenu.txt) */
        EnableMenuItem(m, ids[i], MF_BYCOMMAND |
                       (file_grayed(g, ids[i]) ? MF_GRAYED | MF_DISABLED : MF_ENABLED));
}

/* May this command run under [Restrictions]? (Accelerators reach us
   whatever the menu shows; EditLevel 1 is checked by the commands.) */
static BOOL allowed(WORD id)
{
    if (id < IDM_NEW || id > IDM_EXIT)
        return TRUE;
    if (g_nofilemenu)                   /* observed: only Enter still works */
        return id == IDM_OPEN;
    switch (id) {                       /* the rest is the commands' own */
    case IDM_NEW:
    case IDM_MOVE:
    case IDM_COPY:
    case IDM_DELETE: return g_editlevel < 2;
    case IDM_RUN:    return !g_norun;
    case IDM_EXIT:   return !g_noclose;
    }
    return TRUE;
}

/* ---- commands ---- */

#ifdef PM_DEBUGLOG
void dbg(const char FAR *s, int v);
#endif

static void command(HWND hwnd, WORD id)
{
    HWND active = (HWND)(WORD)SendMessage(g_client, WM_MDIGETACTIVE, 0, 0);
#ifdef PM_DEBUGLOG
    dbg("WM_COMMAND", id);
#endif

    if (!allowed(id))
        return;
    switch (id) {
    case IDM_OPEN:
        /* a minimised group: restored (3.1: Ctrl+Tab to the Accessories
           icon, then Enter, opens the group) */
        if (active && IsIconic(active))
            SendMessage(g_client, WM_MDIRESTORE, (WPARAM)active, 0);
        else if (active)
            group_open_selected(active);
        break;
    case IDM_RUN:
        run_dialog(hwnd, (FARPROC)RunDlgProc, IDD_RUN);
        break;
    case IDM_EXIT:
        /* observed: with Shift held, the settings are saved and Program
           Manager stays (UNVERIFIED: also with Save Settings on Exit off) */
        if (GetKeyState(VK_SHIFT) < 0)
            save_settings(TRUE);
        else
            SendMessage(hwnd, WM_CLOSE, 0, 0);
        break;
    case IDM_AUTOARRANGE:
        g_autoarrange = !g_autoarrange;
        check(id, g_autoarrange);
        ini_put_option("AutoArrange", g_autoarrange);
        if (g_autoarrange && active)
            group_arrange(active);
        break;
    case IDM_MINONRUN:
        g_minonrun = !g_minonrun;
        check(id, g_minonrun);
        ini_put_option("MinOnRun", g_minonrun);
        break;
    case IDM_SAVESETTINGS:
        if (g_nosave)
            break;
        g_savesettings = !g_savesettings;
        check(id, g_savesettings);
        ini_put_option("SaveSettings", g_savesettings);
        break;
    case IDM_CASCADE:
        SendMessage(g_client, WM_MDICASCADE, 0, 0);
        break;
    case IDM_TILE:
        SendMessage(g_client, WM_MDITILE, 0, 0);
        break;
    case IDM_ARRANGE:
        if (active && !IsIconic(active))
            group_arrange(active);
        else
            SendMessage(g_client, WM_MDIICONARRANGE, 0, 0);
        break;
    case IDM_HELPCONTENTS:              /* also F1 (an accelerator) */
        help_contents(hwnd);
        break;
    case IDM_HELPSEARCH:
        help_search(hwnd);
        break;
    case IDM_HELPHELP:
        help_on_help(hwnd);
        break;
    case IDM_TUTORIAL:
        pm_exec(hwnd, "WINTUTOR.EXE", NULL, FALSE, FALSE);
        break;
    case IDM_ABOUT:
        cmd_about(hwnd);
        break;
    case IDM_NEW:
        cmd_new(hwnd);
        break;
    case IDM_DELETE:
        cmd_delete(hwnd);
        break;
    case IDM_PROPERTIES:
        cmd_properties(hwnd);
        break;
    case IDM_MOVE:
    case IDM_COPY:
        cmd_movecopy(hwnd, id == IDM_COPY);
        break;
    default:
        /* the Window menu's group list and other MDI commands */
        DefFrameProc(hwnd, g_client, WM_COMMAND, id, 0);
        break;
    }
}

static BOOL exiting;                    /* our own ExitWindows under way */

#ifndef W16_WIN2
#ifndef SM_PENWINDOWS
#define SM_PENWINDOWS 41
#endif

/**
 * @brief Windows for Pen Computing: Program Manager registered as a pen
 *        application while it runs (RegisterPenApp(RPA_DEFAULT, on) of
 *        PENWIN.DLL, whose module GetSystemMetrics(SM_PENWINDOWS) gives
 *        when it is loaded), as the pen SDK has applications do. Nothing
 *        without Pen Windows. UNVERIFIED: not observed (no Pen Windows).
 * @param on TRUE at the start, FALSE at the end
 */
static void pen_register(BOOL on)
{
    HMODULE pen = (HMODULE)GetSystemMetrics(SM_PENWINDOWS);
    void (FAR PASCAL *reg)(WORD, BOOL);
    if (!pen)
        return;
    reg = (void (FAR PASCAL *)(WORD, BOOL))GetProcAddress(pen, "RegisterPenApp");
    if (reg)
        reg(1, on);                     /* RPA_DEFAULT */
}

#define WM_PMHOTKEY (WM_USER + 0x7E)    /* an item's shortcut key (wParam) */
static HHOOK kb_hook;
static FARPROC kb_thunk;

/**
 * @brief The keyboard hook (WH_KEYBOARD, every task's keys): a key with
 *        modifiers that an item has as its shortcut key is taken, and
 *        Program Manager starts or activates the item's program when its
 *        own message comes (group_hotkey). Items' shortcut keys work
 *        from any program on Windows 3.1 (group.c, "shortcut keys").
 * It runs on the pressing task's stack: __loadds gives it Program
 * Manager's DGROUP (the smart callbacks of -zWs take DS from SS).
 * @param code HC_ACTION as the key is taken
 * @param vk the virtual key
 * @param lp the key data (bit 31: released, bit 30: already down)
 * @return nonzero: the key taken
 */
DWORD CALLBACK __export __loadds KbHookProc(int code, WPARAM vk, LPARAM lp)
{
    if (code == HC_ACTION && !(lp & 0xC0000000L) && vk != VK_SHIFT && vk != VK_CONTROL &&
        vk != VK_MENU) {
        WORD mods = (GetKeyState(VK_SHIFT) < 0 ? 0x0100 : 0) | (GetKeyState(VK_CONTROL) < 0 ? 0x0200 : 0) |
                    (GetKeyState(VK_MENU) < 0 ? 0x0400 : 0);
        WORD hk = mods | (BYTE)vk;
        int i;
        /* (on the pressing task's stack: only g_hktab, no pointers to
           locals, which are not in Program Manager's DGROUP here) */
        for (i = 0; mods && i < g_hkn; i++)
            if (g_hktab[i] == hk) {
                PostMessage(g_frame, WM_PMHOTKEY, hk, 0);
                return 1;
            }
    }
    return CallNextHookEx(kb_hook, code, vk, lp);
}

/** @brief The keyboard hook installed (TRUE) or taken off (FALSE).
 *  @param on which */
void pm_kbhook(BOOL on)
{
    if (on && !kb_hook) {
        kb_thunk = MakeProcInstance((FARPROC)KbHookProc, g_hinst);
        kb_hook = SetWindowsHookEx(WH_KEYBOARD, (HOOKPROC)kb_thunk, g_hinst, NULL);
    } else if (!on && kb_hook) {
        UnhookWindowsHookEx(kb_hook);
        FreeProcInstance(kb_thunk);
        kb_hook = NULL;
    }
}
#endif

LRESULT CALLBACK __export FrameWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
#ifdef PM_DEBUGLOG
    if (msg == WM_COMMAND)
        dbg("FrameWndProc WM_COMMAND", wp);
    if (msg == WM_SYSCOMMAND) {
        dbg("FrameWndProc WM_SYSCOMMAND", wp);
        dbg("  lParam lo", LOWORD(lp));
        dbg("  lParam hi", HIWORD(lp));
    }
    if (msg == WM_INITMENUPOPUP) {
        HWND act = (HWND)(WORD)SendMessage(g_client, WM_MDIGETACTIVE, 0, 0);
        dbg("FrameWndProc WM_INITMENUPOPUP hmenu", wp);
        dbg("  system menu flag", HIWORD(lp));
        dbg("  active child's system menu", act ? (int)GetSystemMenu(act, FALSE) : 0);
        dbg("  frame's system menu", (int)GetSystemMenu(hwnd, FALSE));
    }
    if (msg == WM_CLOSE)
        dbg("FrameWndProc WM_CLOSE", 0);
#endif
    switch (msg) {
    case WM_CREATE: {
        CLIENTCREATESTRUCT cc;
        g_frame = hwnd;
#ifdef W16_WIN2
        SetMenu(hwnd, pm_load_menu(g_hinst, MAKEINTRESOURCE(IDM_MAIN)));
#endif
        window_menu = GetSubMenu(GetMenu(hwnd), MENU_WINDOW);
        file_menu = GetSubMenu(GetMenu(hwnd), MENU_FILE);
        cc.hWindowMenu = window_menu;
        cc.idFirstChild = IDM_FIRSTCHILD;
        /* observed: with group icons below its visible area the MDI
           client has a vertical scroll bar (style 52A00000h), so it is
           made with MDI's scroll bars (UNVERIFIED: that the original asks
           for both; MDI shows each only when needed) */
        g_client = CreateWindow(MDI_CLIENT_CLASS, NULL,
                                WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_BORDER
#ifndef W16_WIN2
                                | WS_HSCROLL | WS_VSCROLL
#endif
                                ,
                                0, 0, 0, 0, hwnd, (HMENU)1, g_hinst, (LPVOID)&cc);
        return g_client ? 0 : -1;
    }
    case WM_SIZE:
        /* observed: the MDI client sits at (-1,-1) and is 2 pixels larger
           than the frame's client area, so its border hides under the
           frame's edge */
        if (g_client && wp != SIZE_MINIMIZED)
            MoveWindow(g_client, -1, -1, LOWORD(lp) + 2, HIWORD(lp) + 2, TRUE);
        return 0;
    case WM_COMMAND:
        command(hwnd, wp);
        return 0;
    case WM_INITMENU:
    case WM_INITMENUPOPUP: {
        LRESULT r = DefFrameProc(hwnd, g_client, msg, wp, lp);
        if (msg == WM_INITMENUPOPUP && HIWORD(lp)) {     /* a system menu */
            if (g_noclose && (HMENU)wp == GetSystemMenu(hwnd, FALSE))
                EnableMenuItem((HMENU)wp, SC_CLOSE, MF_BYCOMMAND | MF_GRAYED);
        } else if (!g_nofilemenu) {
            file_menu_state(file_menu);
        }
        return r;
    }
    case WM_MENUSELECT:
        help_menu_select(wp, lp);
        if (LOWORD(lp) == 0xFFFF && !HIWORD(lp)) {      /* the menu closed */
            menu_closed_at = GetTickCount();
        } else {
            HWND act = (HWND)(WORD)SendMessage(g_client, WM_MDIGETACTIVE, 0, 0);
            menu_child = act && (HMENU)HIWORD(lp) == GetSystemMenu(act, FALSE) ? act : NULL;
        }
        break;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_CLOSE && g_noclose && !menu_child)
            return 0;
        if ((wp & 0xFFF0) != SC_KEYMENU && (wp & 0xFFF0) != SC_MOUSEMENU) {
            HWND child = menu_child;
            menu_child = NULL;
            /* within a second of that menu closing: it was its command */
            if (child && IsWindow(child) && GetTickCount() - menu_closed_at < 1000)
                return SendMessage(child, WM_SYSCOMMAND, wp, lp);
        }
        /* Shift+Alt+F4 (Close with Shift held) saves the settings and
           stays, as Shift+File>Exit (observed on 3.1: with Save Settings
           on Exit off, the arranged group icons were written and no Exit
           box came) */
        if ((wp & 0xFFF0) == SC_CLOSE && GetKeyState(VK_SHIFT) < 0) {
            save_settings(TRUE);
            return 0;
        }
        break;
    case WM_DDE_INITIATE:
    case WM_DDE_EXECUTE:
    case WM_DDE_REQUEST:
    case WM_DDE_TERMINATE:
    case WM_DDE_ACK:
        return dde_message(hwnd, msg, wp, lp);
    case WM_CLOSE:
        if (g_noclose)                  /* observed: nothing happens */
            return 0;
        /* Observed: as the shell, Program Manager asks first, in a
           system-modal box "Exit Windows" / "This will end your Windows
           session." (OK, Cancel, information icon), then ends the
           session; not being the shell, it closes without asking. */
        if (g_isshell) {
            if (run_dialog(hwnd, (FARPROC)ExitWinDlgProc, IDD_EXITWIN) != IDOK)
                return 0;
            save_settings(FALSE);
            exiting = TRUE;             /* saved: not again at WM_ENDSESSION */
            ExitWindows(0, 0);          /* returns if an application refused */
            exiting = FALSE;
            return 0;
        }
        save_settings(FALSE);
        DestroyWindow(hwnd);
        return 0;
    case WM_QUERYENDSESSION:
        /* observed: when Windows ends while Program Manager is not the
           shell, nothing is saved (as the shell, it saved before
           ExitWindows) */
        return TRUE;
    case WM_ENDSESSION:
        /* As the shell, Windows ended by another program's ExitWindows:
           the settings are saved as on File > Exit Windows (observed: 3.1
           wrote its moved window's Window=; the second Program Manager
           audit, a probe from load= moving the frame and calling
           ExitWindows) */
        if (wp && g_isshell && !exiting)
            save_settings(FALSE);
        return 0;
#ifndef W16_WIN2
    case WM_PMHOTKEY:
        group_hotkey((WORD)wp, TRUE);
        return 0;
#endif
    case WM_DESTROY:
#ifndef W16_WIN2
        pm_kbhook(FALSE);
        pen_register(FALSE);
#endif
        help_quit(hwnd);               /* UNVERIFIED: the original's */
        help_done();
        PostQuitMessage(0);
        return 0;
    }
    return DefFrameProc(hwnd, g_client, msg, wp, lp);
}

static BOOL register_frame(void)
{
    WNDCLASS wc;
    /* 3.1's frame class has CS_BYTEALIGNCLIENT (observed: GetClassWord
       GCW_STYLE = 1000h); it puts the client area and the menu bar on
       8-pixel boundaries (ARCHITECTURE.md 10.4) */
    wc.style = CS_BYTEALIGNCLIENT;
    wc.lpfnWndProc = FrameWndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 0;
    wc.hInstance = g_hinst;
#ifdef W16_WIN2
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);     /* TODO: 2.x icons */
    wc.lpszMenuName = NULL;             /* built in WM_CREATE: pm_load_menu */
#else
    wc.hIcon = LoadIcon(g_hinst, MAKEINTRESOURCE(IDI_PROGMAN));
    wc.lpszMenuName = MAKEINTRESOURCE(IDM_MAIN);
#endif
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_APPWORKSPACE + 1);
    wc.lpszClassName = cls_frame;
    return RegisterClass(&wc) != 0;
}

int PASCAL WinMain(HINSTANCE hinst, HINSTANCE hprev, LPSTR cmdline, int show)
{
    char buf[64], name[32];
    const char FAR *p = buf;
    int x = CW_USEDEFAULT, y = 0, cx = CW_USEDEFAULT, cy = 0, wshow = 0;
    HACCEL acc;
    HMENU file;
    MSG msg;

    (void)cmdline;
    g_hinst = hinst;
#ifdef PM_DEBUGLOG
    dbg("WinMain", 0);
#endif
    if (hprev) {
        /* one Program Manager: bring the existing one forward */
        HWND w = FindWindow(cls_frame, NULL);
        if (w) {
            if (IsIconic(w))
                ShowWindow(w, SW_RESTORE);
            SetActiveWindow(w);
        }
        return 0;
    }
#ifdef W16_WIN2
    if (!mdi2_register(hinst))
        return 1;
#endif
    if (!register_frame() || !group_register() || !hotkey_register()
#ifdef W16_WIN2
        || !iconlist_register() || !browse_register()
#endif
        )
        return 1;
    help_init();

    g_autoarrange = ini_bool("AutoArrange", FALSE);
    g_minonrun = ini_bool("MinOnRun", FALSE);
    g_savesettings = ini_bool("SaveSettings", TRUE);
    read_restrictions();
    if (g_nosave)                       /* observed: shown unchecked */
        g_savesettings = FALSE;
    if (GetPrivateProfileString(s_settings, "Window", "", buf, sizeof buf, g_ini)) {
        int l = s_atoi(&p), t = s_atoi(&p), r = s_atoi(&p), b = s_atoi(&p);
        wshow = s_atoi(&p);
        if (r > l && b > t) {
            x = l;
            y = t;
            cx = r - l;
            cy = b - t;
        }
    }

    LoadString(hinst, IDS_APPNAME, name, sizeof name);
    if (!CreateWindow(cls_frame, name,
                      WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                      x, y, cx, cy, NULL, NULL, hinst, NULL)) {
        help_done();                    /* its message hook */
        return 1;
    }

    /* "Exit Windows..." when we are the shell, otherwise "Exit" */
    file = GetSubMenu(GetMenu(g_frame), MENU_FILE);
    /* w16's extension (ARCHITECTURE.md 6.8): none of 3.1's DDE limits
       (group names of 30 characters, titles of 40, 50 items a group);
       0 is stock 3.1. (Read beside shell=: KERNEL keeps one private
       profile in memory, so PROGMAN.INI and SYSTEM.INI are not read
       in turns, each read again from disk.) */
    g_stock_limits = !GetPrivateProfileInt("w16", "ProgmanUnlimited", 1, "SYSTEM.INI");
    {
        LPSTR sh = profile_get("boot", "shell", "SYSTEM.INI");
        int k = sh ? s_len(sh) : 0;
        while (k > 0 && sh[k - 1] != '\\' && sh[k - 1] != ':')
            k--;
        g_isshell = sh && s_icmp(sh + k, "PROGMAN.EXE") == 0;
        mem_free(sh);
        LoadString(hinst, g_isshell ? IDS_EXITWINDOWS : IDS_EXIT, name, sizeof name);
        ModifyMenu(file, IDM_EXIT, MF_BYCOMMAND | MF_STRING, IDM_EXIT, name);
    }
    check(IDM_AUTOARRANGE, g_autoarrange);
    check(IDM_MINONRUN, g_minonrun);
    check(IDM_SAVESETTINGS, g_savesettings);
    if (g_nosave)
        EnableMenuItem(GetMenu(g_frame), IDM_SAVESETTINGS, MF_BYCOMMAND | MF_GRAYED);
    if (g_noclose)
        EnableMenuItem(GetSystemMenu(g_frame, FALSE), SC_CLOSE, MF_BYCOMMAND | MF_GRAYED);
    if (g_nofilemenu) {                 /* observed: the menu is gone */
        DeleteMenu(GetMenu(g_frame), MENU_FILE, MF_BYPOSITION);
        DrawMenuBar(g_frame);
    }

    /* Window= ends with a show command (observed: 1 = SW_SHOWNORMAL). The
       one Windows passes us wins if it asks for minimized. */
    if (show != SW_SHOWMINIMIZED && show != SW_SHOWMINNOACTIVE && show != SW_MINIMIZE &&
        (wshow == SW_SHOWNORMAL || wshow == SW_SHOWMAXIMIZED))
        show = wshow;
    ShowWindow(g_frame, show);
    UpdateWindow(g_frame);
    load_groups();
#ifndef W16_WIN2
    pm_kbhook(TRUE);
    pen_register(TRUE);
#endif
    if (g_isshell)
        start_session();

    acc = LoadAccelerators(hinst, MAKEINTRESOURCE(IDA_MAIN));
    while (GetMessage(&msg, NULL, 0, 0)) {
#ifndef W16_WIN2
        if (g_hkdirty)
            group_hotkeys_rebuild();
#endif
        if (!TranslateMDISysAccel(g_client, &msg) &&
            !TranslateAccelerator(g_frame, acc, &msg)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }
    group_destroy_all();
    return msg.wParam;
}
