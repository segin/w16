/*
 * api.c - w16 Windows Help: requests from USER's WinHelp.
 *
 * USER (user/misc.c, probe US7) finds the window of class MS_WINHELP,
 * starting "winhelp.exe -x" when there is none, and sends it the
 * registered message "WM_WINHELP", wParam the caller's window, lParam's
 * low word a shared global block: WORD size, WORD command, DWORD data
 * (HELP_CONTEXT's, HELP_SETCONTENTS' and HELP_CONTEXTPOPUP's number),
 * DWORD reserved, WORD offset of the help file's name, WORD offset of the
 * data (a key's string, HELP_COMMAND's macros, HELP_MULTIKEY's and
 * HELP_SETWINPOS' structures), then the strings.
 *
 * The commands (Windows 3.1 SDK, Programmer's Reference Vol. 2, WinHelp):
 * HELP_CONTEXT, HELP_CONTEXTPOPUP ([MAP] numbers), HELP_KEY,
 * HELP_PARTIALKEY (an empty key: the Search dialog), HELP_MULTIKEY (an
 * alternative keyword table), HELP_COMMAND (macros), HELP_CONTENTS
 * (HELP_INDEX), HELP_SETCONTENTS (HELP_SETINDEX), HELP_HELPONHELP,
 * HELP_SETWINPOS, HELP_FORCEFILE, HELP_QUIT. One WINHELP serves every
 * application: the window shows whichever file the last request named;
 * HELP_QUIT from an application ends it only when no other application
 * that asked for help is still running. The file may be followed by ">"
 * and the name of a secondary window ([WINDOWS]) to show the topic in.
 * A block another program sent may be anything: its offsets and strings
 * are taken only within it.
 */
#include "winhelp.h"

UINT g_wmwinhelp;

/* the windows of the applications that asked for help */
static HWND FAR *apps;
static int napps, maxapps;

/* (windows gone since are dropped first) */
static void app_add(HWND h)
{
    int i, k = 0;
    if (!h)
        return;
    for (i = 0; i < napps; i++)
        if (apps[i] == h)
            return;
    for (i = 0; i < napps; i++)
        if (IsWindow(apps[i]))
            apps[k++] = apps[i];
    napps = k;
    if (napps == maxapps) {
        int m = maxapps ? maxapps * 2 : 16;
        HWND FAR *n = (HWND FAR *)hio_alloc((DWORD)m * sizeof(HWND));
        if (!n)
            return;
        if (apps) {
            m_cpy(n, apps, (WORD)(napps * sizeof(HWND)));
            hio_free(apps);
        }
        apps = n;
        maxapps = m;
    }
    apps[napps++] = h;
}

/* HELP_QUIT: forget the application; quit when no other is left */
static void app_quit(HWND h)
{
    int i, k = 0;
    for (i = 0; i < napps; i++)
        if (apps[i] != h && IsWindow(apps[i]))
            apps[k++] = apps[i];
    napps = k;
    if (!napps)
        PostMessage(g_frame, WM_CLOSE, 0, 0);
}

void show_main(void)
{
    if (!IsWindowVisible(g_frame))
        ShowWindow(g_frame, SW_SHOWNORMAL);
    else if (IsIconic(g_frame))
        ShowWindow(g_frame, SW_RESTORE);
    BringWindowToTop(g_frame);
    SetActiveWindow(g_frame);
}

static BOOL context_number(DWORD id, BOOL popup, LPCSTR window)
{
    DWORD off;
    /* (no file open: no topic) */
    if (!g_hlp || !hlp_mapid(g_hlp, id, &off)) {
        errorbox(IDS_NOTOPIC, NULL);
        return FALSE;
    }
    if (popup) {
        POINT pt;
        int t = hlp_topic_at(g_hlp, off);
        if (t < 0)
            return FALSE;
        GetCursorPos(&pt);
        popup_show(g_hlp, t, pt);
        return TRUE;
    }
    if (window)
        return show_secondary_offset(g_hlp, off, window);
    return show_offset(off, TRUE, 0);
}

static void set_winpos(const BYTE FAR *d, WORD n)
{
    /* HELPWININFO: size, x, y, dx, dy (in 1024ths of the screen), wMax
       (1 maximized, the place then not used; 0 at that place), the
       window's name: "main" (or none) or a secondary window's (SDK) */
    int sx = GetSystemMetrics(SM_CXSCREEN), sy = GetSystemMetrics(SM_CYSCREEN);
    const short FAR *s = (const short FAR *)d;
    int x, y, cx, cy;
    HWND w = g_frame;
    if (n < 12)
        return;
    if (n > 12 && d[12])
        w = window_named((LPCSTR)(d + 12));
    if (!w)
        return;
    if (s[5] == 1) {
        ShowWindow(w, SW_SHOWMAXIMIZED);
        return;
    }
    x = (int)((long)s[1] * sx / 1024);
    y = (int)((long)s[2] * sy / 1024);
    cx = (int)((long)s[3] * sx / 1024);
    cy = (int)((long)s[4] * sy / 1024);
    if (IsZoomed(w) || IsIconic(w))
        ShowWindow(w, SW_RESTORE);
    MoveWindow(w, x, y, cx, cy, TRUE);
    /* (SDK: shown if it was minimized or hidden) */
    if (!IsWindowVisible(w))
        ShowWindow(w, SW_SHOWNORMAL);
}

/* a string at offset o of the block's n bytes, ending within them */
static LPCSTR block_str(const BYTE FAR *p, WORD n, WORD o)
{
    WORD i;
    if (!o || o >= n)
        return NULL;
    for (i = o; i < n; i++)
        if (!p[i])
            return (LPCSTR)(p + o);
    return NULL;
}

LRESULT api_request(HWND from, HGLOBAL block)
{
    BYTE FAR *p;
    WORD cmd, n;
    DWORD data, size;
    char file[PATHMAX];
    LPCSTR str, fname, window = NULL;
    BOOL ok = TRUE, quiet;
    if (!block)
        return FALSE;
    size = GlobalSize(block);
    p = (BYTE FAR *)GlobalLock(block);
    if (!p)
        return FALSE;
    /* (the header within the block) */
    n = size > 0xFFFFUL ? 0xFFFF : (WORD)size;
    if (n < 16) {
        GlobalUnlock(block);
        return FALSE;
    }
    cmd = *(WORD FAR *)(p + 2);
    data = *(DWORD FAR *)(p + 4);
    fname = block_str(p, n, *(WORD FAR *)(p + 12));
    str = block_str(p, n, *(WORD FAR *)(p + 14));
    file[0] = 0;
    if (fname)
        hlp_strcpyn(file, fname, sizeof file);
    /* "file>window": the topic in that secondary window */
    {
        LPSTR q;
        for (q = file; *q; q++)
            if (*q == '>') {
                *q = 0;
                if (q[1] && lstrcmpi(q + 1, "main"))
                    window = fname + (q + 1 - file);
                break;
            }
    }
    if (cmd != HELP_QUIT) {
        app_add(from);
        g_owner = from;
    }
    if (cmd == HELP_HELPONHELP)
        hlp_strcpyn(file, helpon_file(), sizeof file);
    quiet = cmd == HELP_SETCONTENTS || cmd == HELP_QUIT;
    if (cmd != HELP_QUIT && file[0]) {
        if (!open_file(file, quiet)) {
            GlobalUnlock(block);
            if (!g_hlp && !IsWindowVisible(g_frame))
                PostMessage(g_frame, WM_CLOSE, 0, 0);
            return FALSE;
        }
    }
    switch (cmd) {
    case HELP_CONTEXT:
        if (!window)
            show_main();
        ok = context_number(data, FALSE, window);
        break;
    case HELP_CONTEXTPOPUP:
        ok = context_number(data, TRUE, NULL);
        break;
    case HELP_QUIT:
        app_quit(from);
        break;
    case HELP_CONTENTS:
    case HELP_HELPONHELP:
        show_main();
        go_contents();
        break;
    case HELP_SETCONTENTS: {
        DWORD off;
        if (g_hlp && hlp_mapid(g_hlp, data, &off))
            g_contents = off;
        break;
    }
    case HELP_FORCEFILE:
        show_main();
        if (g_cur < 0)
            go_contents();
        break;
    case HELP_KEY:
    case HELP_PARTIALKEY:
        /* the Search dialog comes up without the Help window when the
           key is not one topic's (WS05); the window shows with a topic */
        if (g_cur < 0)
            go_contents();
        if (!str || !*str)
            search_dialog(NULL);
        else
            ok = key_jump(str, cmd == HELP_PARTIALKEY);
        break;
    case HELP_MULTIKEY:
        show_main();
        {
            /* MULTIKEYHELP: WORD size, the table's letter, the key */
            WORD o = *(WORD FAR *)(p + 14);
            LPCSTR key = o && o < n - 3 ? block_str(p, n, o + 3) : NULL;
            if (key) {
                if (g_cur < 0)
                    go_contents();
                ok = multikey_jump((char)p[o + 2], key);
            }
        }
        break;
    case HELP_COMMAND:
        if (str)
            ok = run_macros(str);
        break;
    case HELP_SETWINPOS: {
        WORD o = *(WORD FAR *)(p + 14);
        if (o && o < n)
            set_winpos(p + o, n - o);
        break;
    }
    default:
        ok = FALSE;
        break;
    }
    GlobalUnlock(block);
    (void)ok;
    return TRUE;
}
