/**
 * @file misc.c
 * @brief USER's links with KERNEL (the signal procedure, IsUserIdle), the stubs'
 *        recorder, the caret, the end of the session, the screen saver,
 *        SystemParametersInfo, and small functions.
 *
 * KERNEL finds USER.314 (SignalProc) with GetProcAddress at boot and calls it
 * when a library is loaded (code 40h) or freed (80h); InitApp also makes it the
 * task's signal procedure (SetTaskSignalProc), which KERNEL calls with 20h when
 * the task ends, or 0666h when it is killed after a fault (Pietrek, Windows
 * Internals, ch. 3; US1 saw Windows 3.1's KERNEL call USER.314 with 40h during
 * the boot). USER then destroys the task's windows, timers and queue.
 */
#include "user.h"

/** SignalProc's codes. */
#define SIG_TASK_END    0x0020
#define SIG_FAULT       0x0666
#define SIG_DLL_FREED   0x0080
/** ExitWindowsExec's exit code: WIN.COM runs the program in its buffer. */
#define EXIT_EXEC       0x44
/** WIN.COM's buffer: the program, then its parameters; the size of each. */
#define EXEC_PART       0x80
/** SOUND.17, DoBeep. */
#define ORD_DOBEEP      17
/** The caret's timer. UNVERIFIED: 3.1's id for it */
#define CARET_TIMER     0xFFFE
/** How often the idle time is looked at, in ms (Pietrek: "every 10 seconds"). */
#define SS_PERIOD       10000
/** The bytes of an icon's CURSORICONINFO header. */
#define ICON_HEADER     12
/** GetFilePortName's answer: cancelled. */
#define FILE_CANCELLED  (-3)

UINT WINAPI U_BEAR11(HWND, UINT, UINT, TIMERPROC);      /* timer.c: SetSystemTimer */
BOOL WINAPI U_BEAR182(HWND, UINT);                      /* KillSystemTimer */
void icon_logfont(LOGFONT __far *lf);           /* mdi.c: the icon titles' font */
void icon_setfont(const LOGFONT __far *lf);
void retitle_icons(void);                       /* all of them placed anew */
extern BOOL bars_stay;
extern HWND hwndErrorBox;                       /* msgbox.c: SysErrorBox's */
extern void __far __pascal K_EXITKERNEL(WORD);

/* ---- stubs (user/stubs.asm, tools/mkuserexp.py): record which
   unimplemented ordinals are called ---- */
static BYTE __far unimpl_seen[64];            /* bit per ordinal 0-511 */
static WORD unimpl_count;

/**
 * @brief Notes that an ordinal w16 does not have was called, once each in the log.
 */
void __far __pascal __loadds UNIMPL(WORD ord)
{
    unimpl_count++;
    if (ord < 512 && !(unimpl_seen[ord >> 3] & (1 << (ord & 7)))) {
        unimpl_seen[ord >> 3] |= 1 << (ord & 7);
        ulogx("unimplemented USER ordinal ", ord);
    }
}

/* ---- task exit ---- */
/**
 * @brief The next window after h in the whole tree: its first child, or the next of it or of what it is in.
 */
static HWND next_in_tree(HWND h)
{
    HWND n = PW(h)->hwndChild;
    while (!n && h && h != hwndDesktop) {
        n = PW(h)->hwndNext;
        h = PW(h)->hwndParent;
    }
    return n;
}

/**
 * @brief Destroys the windows that a module's classes still have when it goes.
 *
 * MCIWND.EXE with MPT.DRV on 3.1: a driver's window is gone after the driver, which has not had a message any more (its
 * code is not there). w16 left it, with a procedure in freed memory: the next WM_ACTIVATEAPP to the task ended the
 * program (Media Player, which had asked Xing's CD-i driver what it can do).
 */
static void module_windows_gone(HMODULE m)
{
    HWND h;
    BOOL any = FALSE;
    if (!m || m == hModUser)
        return;
    for (h = PW(hwndDesktop)->hwndChild; h; h = next_in_tree(h))
        if (((PCLS)PW(h)->cls)->hModule == m) {
            PW(h)->lpfnWndProc = DefWindowProc;
            any = TRUE;
        }
    while (any) {                       /* (from the top again after each: it takes others with it) */
        any = FALSE;
        for (h = PW(hwndDesktop)->hwndChild; h; h = next_in_tree(h))
            if (((PCLS)PW(h)->cls)->hModule == m && !(PW(h)->flags & WF_DESTROYING)) {
                any = destroy_window(h);
                break;
            }
    }
}

/** @brief A module goes: its windows, hooks, classes, icons and cursors. */
static void module_gone(HMODULE m)
{
    module_windows_gone(m);
    hooks_module_gone(m);
    purge_classes(m);
    icons_module_gone(m);
}

/**
 * @brief Destroys an ending task's top-level windows, and their children.
 *
 * From the top again after each (a WM_DESTROY can change the list), passing over
 * those already being destroyed: a task that ended inside a WM_DESTROY left its
 * window linked, and the loop came back to it for ever (USER audit, item 4).
 * Those are then taken out of the tree and freed.
 */
static void destroy_task_windows(HQUEUE hq)
{
    HWND h, n;
    PWND w;
    for (h = PW(hwndDesktop)->hwndChild; h; h = n) {
        w = PW(h);
        n = w->hwndNext;
        if (w->hq == hq && !(w->flags & WF_DESTROYING)) {
            destroy_window(h);
            n = PW(hwndDesktop)->hwndChild;
        }
    }
    for (h = PW(hwndDesktop)->hwndChild; h; h = n) {
        n = PW(h)->hwndNext;
        if (PW(h)->hq == hq)
            destroy_abandoned(h);
    }
}

/** @brief A task ends: everything of it in USER goes. @param fault TRUE if it was
 *         killed after a fault */
static void app_exit(HTASK task, BOOL fault)
{
    HQUEUE hq = K_GETTASKQUEUE(task);
    HMODULE m;
    BOOL last;
    if (!hq)
        return;
    /* the module (InitApp's instance): it goes when this is its last
       instance */
    m = K_GETEXEPTR(q_of(hq)->hinst);
    /* from here on its window procedures are not called (msg.c) */
    hqAppExit = hq;
    /* nobody waits for its replies, and it waits for none (Pietrek ch. 3,
       AppExit: FlushSentMessages; again in destroy_queue for what comes
       while its windows are destroyed) */
    smsg_queue_gone(hq, 0);
    /* its hooks and the hooks for it alone (AppExit: UnhookHooks) */
    hooks_queue_gone(hq, task);
    destroy_task_windows(hq);
    /* the last instance: the module's hooks and classes (ModuleUnload;
       the hooks after a fault too) */
    last = m && GetModuleUsage(m) <= 1;
    if (last)
        module_gone(m);
    else if (m && fault)
        hooks_module_gone(m);
    kill_queue_timers(hq);
    if (hqInput == hq)
        hqInput = 0;
    K_SETTASKQUEUE(task, 0);
    destroy_queue(hq);
    hqAppExit = 0;
    G_GDITASKTERMINATION(task);
}

/** @brief USER.314 (above). @param h the task, or the library */
LONG WINAPI U_SIGNALPROC(HANDLE h, WORD code, WORD exitfn, HINSTANCE hinst, HQUEUE hq)
{
    HMODULE m;
    (void)exitfn, (void)hinst, (void)hq;
    ulogx("SignalProc code ", code);
    ulogx("  handle ", (WORD)h);
    switch (code) {
    case SIG_TASK_END:
    case SIG_FAULT:
        drivers_task_exit(code == SIG_FAULT);
        app_exit((HTASK)h, code == SIG_FAULT);
        if (code == SIG_TASK_END)
            user_heaps_shrink();        /* not after a fault (Pietrek ch. 3) */
        break;
    case SIG_DLL_FREED:
        /* after its WEP (Pietrek ch. 3, DelModule; US29 cl, hk) */
        m = K_GETEXEPTR(h);
        module_gone(m ? m : (HMODULE)h);
        break;
    }
    return 0;
}

/**
 * @brief USER.333: KERNEL's idle loop asks this (US1: KERNEL calls USER.333 while
 *        no task runs).
 */
BOOL WINAPI U_ISUSERIDLE(void)
{
    return !input_pending;
}

/* ---- MessageBeep: the sound driver's DoBeep (SOUND.17) with the beep's
   type, as Windows 3.1's USER does (its NE imports name SOUND.17; SN1
   with SNDREC in front of the driver saw USER call DoBeep(type) once for
   every MessageBeep, whatever the type, the device open or not: probe
   tests/soundprobe.sh rec). WIN.INI [windows] Beep turns it off (Pietrek,
   Windows Internals ch. 2: USER reads Beep at its start-up, and
   MessageBeep looks at the flag; "yes" by default, UNVERIFIED for a
   missing key); SystemParametersInfo SPI_GETBEEP/SPI_SETBEEP read and set
   the flag. DoBeep is found by ordinal at the first beep: the driver
   module is loaded before USER (Pietrek ch. 1). ---- */
typedef void (FAR PASCAL *DOBEEPFN)(UINT);
static int beep_on = -1;
static DOBEEPFN do_beep;
static int do_beep_found;

/** @brief WIN.INI's Beep, read once. */
static int beep_flag(void)
{
    if (beep_on < 0) {
        char b[8];
        GetProfileString("windows", "Beep", "yes", b, sizeof b);
        beep_on = lstrcmpi(b, "yes") == 0;
    }
    return beep_on;
}

/** @brief USER.104. */
void WINAPI MessageBeep(UINT type)
{
    if (!beep_flag())
        return;
    if (!do_beep_found) {
        HMODULE m = GetModuleHandle("SOUND");
        do_beep = m ? (DOBEEPFN)GetProcAddress(m, MAKEINTRESOURCE(17)) : 0;
        do_beep_found = 1;
    }
    if (do_beep)
        do_beep(type);
}

/* ---- the caret: one, drawn by inverting, blinking ----
   US13 on Windows 3.1: the caret blinks only while its task reads
   messages (a second without them, it stayed as it was) and no message
   reaches the window procedure: a system timer of USER's (SetSystemTimer,
   WM_SYSTIMER whose lParam is USER's own procedure, run by
   DispatchMessage; 3.0 exported it as CaretBlinkProc, USER.311). The
   period is GetCaretBlinkTime rounded up to the 55 ms tick (530: 550 ms;
   200: 220 ms). The phase goes on while the caret is hidden: ShowCaret
   draws nothing until the next "on" (3.1: 194 ms after ShowCaret, on the
   old schedule); SetCaretPos keeps the phase; CreateCaret starts on, and
   ShowCaret then draws at once. WIN.INI [windows] CursorBlinkRate, 530
   by default (3.1 SDK). Nothing of this runs at interrupt time. */
/** The window that has it, 0 for none. */
static HWND hwndCaret;
static int caret_x, caret_y, caret_cx, caret_cy;
static int caret_hide;          /* how often it is hidden */
static int caret_on;            /* it is on the screen */
static int caret_phase;         /* it would be, were it not hidden */
static UINT caret_blink;        /* the period in ms; 0: not read yet */
static BOOL caret_gray;         /* CreateCaret's (HBITMAP)1: a gray caret */

/** @brief Inverts the caret's rectangle: black (DSTINVERT), or a gray caret
 *         through the 50% pattern aligned with the screen (observed: a focused
 *         scroll bar control's thumb, the pixels where x + y is odd change). */
static void caret_blt(HDC hdc)
{
    DWORD org, borg;
    HBRUSH ob;
    if (!caret_gray) {
        PatBlt(hdc, caret_x, caret_y, caret_cx, caret_cy, DSTINVERT);
        return;
    }
    org = GetDCOrg(hdc);
    UnrealizeObject(hbrGray);
    borg = SetBrushOrg(hdc, (LOWORD(org) + HIWORD(org)) & 1, 0);
    ob = SelectObject(hdc, hbrGray);
    PatBlt(hdc, caret_x, caret_y, caret_cx, caret_cy, PATINVERT);
    SelectObject(hdc, ob);
    SetBrushOrg(hdc, LOWORD(borg), HIWORD(borg));       /* the DC's own back */
}

/** @brief Draws the caret, or takes it away: it inverts. */
static void caret_draw(void)
{
    HDC hdc;
    if (!hwndCaret || !valid_wnd(hwndCaret))
        return;
    hdc = get_dc(hwndCaret, FALSE, 0, DCX_OWNCLIENT);
    caret_blt(hdc);
    release_dc(hwndCaret, hdc);
    caret_on ^= 1;
}

/** @brief Shows it when in the "on" phase and not hidden. */
static void caret_update(void)
{
    int want = caret_phase && !caret_hide;
    if (want != caret_on)
        caret_draw();
}

/** @brief The caret's period in ms. */
static UINT blink_time(void)
{
    if (!caret_blink)
        caret_blink = GetProfileInt("windows", "CursorBlinkRate", 530);
    return caret_blink;
}

/** @brief The caret's timer: the other phase. */
void __far __pascal __loadds caret_blink_proc(HWND h, UINT msg, UINT id, DWORD t)
{
    (void)msg, (void)id, (void)t;
    if (h && h == hwndCaret) {
        caret_phase ^= 1;
        caret_update();
    }
}

/** @brief Starts the caret's timer, or stops it. */
static void caret_timer(BOOL on)
{
    if (!hwndCaret)
        return;
    if (on)
        U_BEAR11(hwndCaret, CARET_TIMER, blink_time(), (TIMERPROC)caret_blink_proc);
    else
        U_BEAR182(hwndCaret, CARET_TIMER);
}

/** @brief The window that has the caret (paint.c's ScrollWindow). */
HWND caret_window(void)
{
    return hwndCaret;
}

/**
 * @brief Where the caret shows on screen (savebits.c). @return FALSE: it does not
 */
BOOL caret_screen_rect(RECT *r)
{
    PWND w;
    if (!hwndCaret || !caret_on || !(w = valid_wnd(hwndCaret)))
        return FALSE;
    SetRect(r, caret_x, caret_y, caret_x + caret_cx, caret_y + caret_cy);
    OffsetRect(r, w->rcClient.left, w->rcClient.top);
    return TRUE;
}

/**
 * @brief Window h is being hidden: if the caret is in it, it is off the screen now
 *        (pos.c).
 */
void caret_hidden_with(HWND h)
{
    if (hwndCaret && caret_on && (hwndCaret == h || IsChild(h, hwndCaret)))
        caret_on = 0;
}

/** @brief Takes the caret off the screen, or puts it back (savebits.c). */
void caret_toggle(void)
{
    caret_draw();
}

/**
 * @brief Inverts the caret again within a rectangle of the screen, its state kept.
 */
void caret_invert_in(const RECT *rc)
{
    PWND w;
    HDC hdc;
    int sv;
    if (!hwndCaret || !(w = valid_wnd(hwndCaret)))
        return;
    hdc = get_dc(hwndCaret, FALSE, 0, DCX_OWNCLIENT);
    sv = SaveDC(hdc);
    IntersectClipRect(hdc, rc->left - w->rcClient.left, rc->top - w->rcClient.top,
                      rc->right - w->rcClient.left, rc->bottom - w->rcClient.top);
    caret_blt(hdc);
    RestoreDC(hdc, sv);
    release_dc(hwndCaret, hdc);
}

/**
 * @brief USER.163. @param bm (HBITMAP)1 for a gray one, else a black one
 * @param cx, cy its size; 0: a border's
 */
void WINAPI CreateCaret(HWND h, HBITMAP bm, int cx, int cy)
{
    DestroyCaret();
    hwndCaret = h;
    caret_cx = cx ? cx : sysmet[SM_CXBORDER];
    caret_cy = cy ? cy : sysmet[SM_CYBORDER];
    caret_hide = 1;
    caret_on = 0;
    caret_phase = 1;
    caret_gray = bm == (HBITMAP)1;
    caret_timer(TRUE);
}

/** @brief USER.164. */
void WINAPI DestroyCaret(void)
{
    if (hwndCaret && caret_on)
        caret_draw();
    caret_timer(FALSE);
    hwndCaret = 0;
}

/** @brief USER.166. @param h its window, 0 for whichever */
void WINAPI HideCaret(HWND h)
{
    if (!hwndCaret || (h && h != hwndCaret))
        return;
    caret_hide++;
    caret_update();
}

/** @brief USER.167. @param h its window, 0 for whichever */
void WINAPI ShowCaret(HWND h)
{
    if (!hwndCaret || (h && h != hwndCaret) || !caret_hide)
        return;
    caret_hide--;
    caret_update();
}

/** @brief USER.165. */
void WINAPI SetCaretPos(int x, int y)
{
    BOOL was = caret_on;
    if (was)
        caret_draw();
    caret_x = x;
    caret_y = y;
    if (was)
        caret_draw();
}

/** @brief USER.183. */
void WINAPI GetCaretPos(POINT __far *p)
{
    if (GP_BADP(p))
        return;
    p->x = caret_x;
    p->y = caret_y;
}

/**
 * @brief USER.168: the new rate from now on (UNVERIFIED: 3.1 restarted the count, the
 *        first change 313 ms after the call, then every 220 ms).
 */
void WINAPI SetCaretBlinkTime(UINT t)
{
    caret_blink = t ? t : 1;
    caret_timer(TRUE);
}

/** @brief USER.169. */
UINT WINAPI GetCaretBlinkTime(void)
{
    return blink_time();
}

/* ---- odds and ends ---- */
/**
 * @brief Lists the top-level windows of the other tasks.
 *
 * Pietrek ch. 1, QueryQuitEnum: "Don't bother with windows in the current
 * task/queue"; observed with TK77's own window, boot-test case exitexec. w16
 * asked the caller's windows too: Win32s 1.30c's Setup, calling ExitWindowsExec,
 * answered its own WM_QUERYENDSESSION with "Please exit the Program normally" and
 * Windows did not end. A list, the windows as they were: one closed in its
 * WM_QUERYENDSESSION broke the walk (USER audit, H28).
 * @param list receives them, the caller's to free
 * @param n    receives how many
 * @return FALSE without memory
 */
static BOOL other_windows(HWND __near **list, UINT *n)
{
    HQUEUE me = cur_hq();
    UINT k = 0;
    HWND h;
    for (h = PW(hwndDesktop)->hwndChild; h; h = PW(h)->hwndNext)
        if (PW(h)->hq != me)
            k++;
    *n = k;
    *list = k ? (HWND __near *)LocalAlloc(LPTR, k * sizeof(HWND)) : (HWND __near *)0;
    if (k && !*list)
        return FALSE;
    k = 0;
    for (h = PW(hwndDesktop)->hwndChild; h && k < *n; h = PW(h)->hwndNext)
        if (PW(h)->hq != me)
            (*list)[k++] = h;
    return TRUE;
}

/** @brief Asks windows whether the session may end. Those that agreed get
 *         WM_ENDSESSION FALSE when another refuses (3.1 SDK, WM_ENDSESSION: it is
 *         sent to every application that returned nonzero; USER audit, H28).
 *         @return FALSE if one refuses */
static BOOL may_end(const HWND __near *list, UINT n)
{
    UINT i, k;
    for (i = 0; i < n; i++) {
        if (!valid_wnd(list[i]) || send_message(list[i], WM_QUERYENDSESSION, 0, 0))
            continue;
        for (k = 0; k < i; k++)
            send_message(list[k], WM_ENDSESSION, FALSE, 0);
        return FALSE;
    }
    return TRUE;
}

/**
 * @brief USER.7: ends Windows.
 *
 * As 3.1's USER does (US1 trace of ExitWindows, Microsoft's USER between
 * forwarders; Pietrek ch. 1): at the end the cursor off
 * (DISPLAY.SetCursor(NULL)), MOUSE.Disable, KEYBOARD.Disable,
 * SYSTEM.DisableSystemTimers, and GDI's Death on the screen's DC, which puts the
 * display back in text mode. w16's USER skipped these and the graphics screen
 * stayed up at the DOS prompt.
 * @param rc low word: the exit code
 * @return FALSE if a window refuses, or without memory
 */
BOOL WINAPI ExitWindows(DWORD rc, UINT reserved)
{
    HWND __near *list;
    UINT n, i;
    BOOL ok;
    (void)reserved;
    ulogx("ExitWindows ", LOWORD(rc));
    if (!other_windows(&list, &n))
        return FALSE;
    ok = may_end(list, n);
    if (ok) {
        /* BOOTLOG.TXT gets these from 3.1's USER here (KERNEL calls
           ExitWindows when the shell ends: US1/userboot); UNVERIFIED what
           3.1 asks the TSRs */
        diag("INIT=TSRQuery\r\n");
        diag("INITDONE=TSRQuery\r\n");
        for (i = 0; i < n; i++)
            send_message(list[i], WM_ENDSESSION, TRUE, 0);
    }
    if (list)
        LocalFree((HLOCAL)list);
    if (!ok)
        return FALSE;
    drivers_exit_session();             /* DRV_EXITSESSION ... (driver.c) */
    net_close();                        /* the network driver (net.c) */
    input_disable();
    G_DEATH(hdcScreen);
    K_EXITKERNEL(LOWORD(rc));           /* KERNEL.2, ExitKernel */
    return FALSE;
}

/** WIN.COM's buffer (win_exec_buf): a real-mode address, segment 0 for none. */
static WORD exec_seg, exec_off;
/** @brief Asks WIN.COM for its buffer (INT 2Fh AX=4B20h: DX:CX). */
static void win_exec_buf(void);
#pragma aux win_exec_buf = \
    "mov ax, 4B20h" "xor cx, cx" "xor dx, dx" "int 2Fh" \
    "test ax, ax" "jz l1" "xor dx, dx" "l1:" \
    "mov exec_seg, dx" "mov exec_off, cx" \
    modify [ax bx cx dx si di es];
/** @brief A selector for a real-mode segment (DPMI 0002h), 0 for none. */
static WORD seg_to_sel(WORD seg);
#pragma aux seg_to_sel = \
    "mov ax, 0002h" "int 31h" "jnc l1" "xor ax, ax" "l1:" \
    parm [bx] value [ax] modify [ax];

/** @brief Logs a string, if there is one. */
static void ulog_line(LPCSTR s)
{
    if (!s)
        return;
    ulog(s);
    ulog("\r\n");
}

/**
 * @brief USER.246: ends Windows, runs a DOS program, starts Windows again.
 *
 * Pietrek (Windows Internals ch. 1): it asks WIN.COM for its buffer, copies the
 * program there and ends Windows with 44h, after which WIN.COM runs the program
 * and restarts Windows. Observed on Windows 3.1 (TK77, tests/apps/tk77.c,
 * boot-test case exitexec): Microsoft's USER ends with ExitKernel(44h); its buffer
 * then holds the program as given (a path or a bare name), NUL-terminated, the
 * rest of the first 80h bytes zero, and at 80h the parameters as a DOS command
 * tail (length, text, CR; NULL parameters as 00 00 0Dh; the rest zero), which
 * WIN.COM gives the program. w16 does the same. (It had no ExitWindowsExec:
 * Win32s 1.30c's Setup said "Unable to Restart Windows" at its end.)
 * @return FALSE when no WIN.COM answers or a window refuses to end the session
 */
BOOL WINAPI U_EXITWINDOWSEXEC(LPCSTR exe, LPCSTR params)
{
    char __far *b, __far *tail;
    WORD sel, n;
    win_exec_buf();
    ulogx("ExitWindowsExec: WIN.COM's buffer at segment ", exec_seg);
    ulog_line(exe);
    ulog_line(params);
    if (!exec_seg || !exe || !*exe || !(sel = seg_to_sel(exec_seg)))
        return FALSE;
    b = (char __far *)MAKELP(sel, exec_off);
    tail = b + EXEC_PART;
    fmemset(b, 0, 2 * EXEC_PART);       /* zero-filled, as 3.1 leaves it */
    for (n = 0; exe[n] && n < EXEC_PART - 1; n++)
        b[n] = exe[n];
    n = 0;
    if (params)
        for (; params[n] && n < EXEC_PART - 2; n++)
            tail[1 + n] = params[n];
    tail[0] = (char)n;
    tail[params ? 1 + n : 2] = 0x0D;    /* NULL: 00 00 0Dh, as 3.1 */
    return ExitWindows(EXIT_EXEC, 0);
}

/** @brief USER.186. @return whether they were swapped */
BOOL WINAPI SwapMouseButton(BOOL swap)
{
    BOOL old = sysmet[SM_SWAPBUTTON];
    sysmet[SM_SWAPBUTTON] = swap != 0;
    mouse_swapped = swap != 0;
    return old;
}

/**
 * @brief KEYBOARD's, by way of USER. US2 on the reference: type 4 (enhanced 101/102),
 *        subtype 0, 12 function keys; UNVERIFIED that this does not come from
 *        KEYBOARD.DRV
 */
int WINAPI GetKeyboardType(int which)
{
    /* US2 on the reference: type 4 (enhanced 101/102), subtype 0, 12
       function keys; UNVERIFIED that this does not come from KEYBOARD.DRV */
    return which == 0 ? 4 : which == 1 ? 0 : which == 2 ? 12 : 0;
}

/* ---- the screen saver (3.1 SDK, Programmer's Reference vol. 1 ch. 14
   and WM_SYSCOMMAND; Pietrek, Windows Internals ch. 2 and 6, as facts):
   USER reads WIN.INI [windows] ScreenSaveActive and ScreenSaveTimeOut
   (seconds) at its start-up; SPI_SET* change them. A system timer every
   10 seconds checks the time since the last key or mouse event: past the
   time-out, with no button held, no system-modal window and an active
   window that is not a DOS program's in 386 Enhanced mode, the active
   window is posted WM_SYSCOMMAND SC_SCREENSAVE and the idle time starts
   again from the next input. DefWindowProc runs SYSTEM.INI [boot]
   SCRNSAVE.EXE with /s for it. Observed on 3.1 (tests/scripts/ss): a
   15-second time-out started the saver 15-17.5 s after the last key;
   SC_SCREENSAVE posted to Notepad started it. ---- */
static int ss_loaded, ss_active;
static UINT ss_timeout;         /* seconds */

/** @brief Reads WIN.INI's screen saver settings, once. */
static void ss_load(void)
{
    if (ss_loaded)
        return;
    ss_loaded = 1;
    ss_active = GetProfileInt("windows", "ScreenSaveActive", 0) != 0;
    ss_timeout = GetProfileInt("windows", "ScreenSaveTimeOut", 120);
}

/** @brief SC_SCREENSAVE: runs the saver SYSTEM.INI names, full screen. */
void screensave_run(void)
{
    char path[160];
    int n = GetPrivateProfileString("boot", "SCRNSAVE.EXE", "", path, sizeof path - 3, "SYSTEM.INI");
    if (!n || !lstrcmpi(path, "(None)"))
        return;
    lstrcpy(path + n, " /s");
    WinExec(path, SW_SHOWNORMAL);
}

/* ---- the keyboard's typematic delay and rate ----
   Observed on 3.1 with KBREC.DRV in front of its KEYBOARD.DRV
   (tests/scripts/cpl/kbspeed*.txt): at start-up USER asks SetSpeed(-1)
   (0: the driver can) and then gives it WIN.INI [windows] KeyboardDelay
   (0..3, default 2) in bits 5-6 and KeyboardSpeed (0..31, default 31) in
   bits 0-4: 005Fh by default, 0034h for 1 and 20. Each
   SPI_SETKEYBOARDDELAY or SPI_SETKEYBOARDSPEED gives it both again, the
   new value with the other's current one. The driver programs the
   keyboard (command F3h, drivers/keyboard). */
#define KB_DELAY_MAX 3
#define KB_SPEED_MAX 31
static int kb_delay = -1;       /* -1: not read yet */
static int kb_speed;
static int kb_can;              /* the driver can set them */

/** @brief A value from WIN.INI [windows], kept between 0 and top. */
static int win_int(LPCSTR key, int def, int top)
{
    int v = GetProfileInt("windows", key, def);
    v = max(v, 0);
    return min(v, top);
}

/** @brief Reads the delay and the rate, once. */
static void kb_load(void)
{
    if (kb_delay >= 0)
        return;
    kb_delay = win_int("KeyboardDelay", 2, KB_DELAY_MAX);
    kb_speed = win_int("KeyboardSpeed", 31, KB_SPEED_MAX);
}

/** @brief Gives them to the driver. */
static void kb_apply(void)
{
    if (kb_can)
        KB_SETSPEED(kb_delay << 5 | kb_speed);
}

/**
 * @brief Sets the delay and the rate at start-up: input_enable, after
 *        KEYBOARD.Enable.
 */
void keyboard_speed_init(void)
{
    kb_load();
    kb_can = KB_SETSPEED(-1) == 0;
    kb_apply();
}

/**
 * @brief Looks whether the screen saver is due (above).
 *
 * On the clock time_last_input comes from, USER's tick count: GetTickCount
 * (SYSTEM.DRV's) ran some 30-70 ms behind it, so a key in the last moment before
 * the check came out "in the future", the unsigned difference huge, and the saver
 * started again right after the key that had ended it (boot-test scrnsave@tree*).
 */
void __far __pascal __loadds ss_timer_proc(HWND h, UINT msg, UINT id, DWORD time)
{
    HWND act = hwndActive;
    (void)h, (void)msg, (void)id, (void)time;
    if ((keystate[VK_LBUTTON] | keystate[VK_RBUTTON] | keystate[VK_MBUTTON]) & 0x80)
        return;
    ss_load();
    if (!ss_active || !ss_timeout || !time_last_input || GetSysModalWindow())
        return;
    if (tickcount - time_last_input <= (DWORD)ss_timeout * 1000)
        return;
    if (!act || !valid_wnd(act))
        return;
    if ((GetWinFlags() & WF_ENHANCED) && K_ISWINOLDAPTASK(GetWindowTask(act)))
        return;
    PostMessage(act, WM_SYSCOMMAND, SC_SCREENSAVE, 0);
    time_last_input = 0;
}

/**
 * @brief The first task's InitApp once Windows is up (the shell's): starts the timer,
 *        that task's, as on 3.1 (Pietrek ch. 3: InitApp's SetSystemTimer).
 */
void screensave_init(void)
{
    static BOOL done;
    if (done)
        return;
    done = TRUE;
    ss_load();
    U_BEAR11(0, 0, SS_PERIOD, (TIMERPROC)ss_timer_proc);
}

/* ---- SystemParametersInfo ---- */

/** The sizing grid, in 8 pixels; -1: not read yet. */
static int grid = -1;
/** Icon titles in several lines (mdi.c); -1: not read yet. */
int icon_wrap = -1;

/** @brief Whether icon titles are wrapped. */
BOOL icon_title_wrap(void)
{
    if (icon_wrap < 0)
        icon_wrap = GetProfileInt("Desktop", "IconTitleWrap", 1) != 0;
    return icon_wrap;
}

/** @brief Writes a number into WIN.INI, if SPIF_UPDATEINIFILE asks for it. @param
 *         fmt how, for wsprintf */
static void keep_num(UINT ini, LPCSTR sect, LPCSTR key, LPCSTR fmt, int v)
{
    char b[8];
    if (!(ini & SPIF_UPDATEINIFILE))
        return;
    wsprintf(b, fmt, v);
    WriteProfileString(sect, key, b);
}

/** @brief Writes a number into [windows]. */
static void keep_win(UINT ini, LPCSTR key, UINT v)
{
    keep_num(ini, "windows", key, "%u", v);
}

/** @brief Writes a number into [Desktop]; it may be below 0. */
static void keep_desk(UINT ini, LPCSTR key, int v)
{
    keep_num(ini, "Desktop", key, "%d", v);
}

/** @brief Grows a window with a sizing frame on every side. @param by the pixels a
 *         side; below 0: shrunk */
static void grow_window(HWND h, int by)
{
    PWND w = PW(h), p = PW(w->hwndParent);
    int x = w->rcWindow.left - by, y = w->rcWindow.top - by;
    if (!(w->style & WS_THICKFRAME) || (w->style & WS_MINIMIZE))
        return;
    if (w->style & WS_CHILD) {
        x -= p->rcClient.left;
        y -= p->rcClient.top;
    }
    SetWindowPos(h, 0, x, y, w->rcWindow.right - w->rcWindow.left + 2 * by,
                 w->rcWindow.bottom - w->rcWindow.top + 2 * by,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

/** @brief Grows a window's children, and theirs. @param depth how far down */
static void grow_children(HWND parent, int by, int depth)
{
    HWND h, next;
    for (h = PW(parent)->hwndChild; h && valid_wnd(h); h = next) {
        next = PW(h)->hwndNext;
        grow_window(h, by);
        if (depth > 1 && valid_wnd(h))
            grow_children(h, by, depth - 1);
    }
}

/**
 * @brief SPI_SETBORDER: the sizing frames anew; the windows grow or shrink with
 *        them, so that what is inside keeps its place (3.1, boot-test case
 *        cplclickus, Desktop).
 *
 * An MDI child at its client's edge is 2 pixels past it then: 3.1 shows no scroll
 * bars for that. Three levels: a frame, its MDI client, the children there.
 */
static void set_border(int n)
{
    int by = -sysmet[SM_CXFRAME];
    border_width(n);
    by += sysmet[SM_CXFRAME];
    if (!by)
        return;
    bars_stay = TRUE;
    grow_children(hwndDesktop, by, 3);
    bars_stay = FALSE;
    redraw_screen();
}

/** @brief SPI_SETDESKPATTERN. @param ui -1: WIN.INI's (Control Panel's), pv then
 *         NULL (3.1, US61) */
static BOOL set_pattern(UINT ui, LPCSTR pv, UINT ini)
{
    BOOL saved = ui == (UINT)-1;
    if (saved ? pv != 0 : GP_BAD(pv))
        return FALSE;
    if (!desk_pattern(saved ? 0 : pv ? pv : ""))
        return FALSE;
    if (!saved && (ini & SPIF_UPDATEINIFILE))
        WriteProfileString("Desktop", "Pattern", pv ? pv : "(None)");
    redraw_screen();
    return TRUE;
}

/** @brief SPI_SETDESKWALLPAPER. @param pv -1: WIN.INI's */
static BOOL set_wallpaper(LPCSTR pv, UINT ini)
{
    BOOL saved = pv == (LPCSTR)-1L, ok;
    if (!saved && GP_BAD(pv))
        return FALSE;
    ok = desk_wallpaper(saved ? 0 : pv ? pv : "");
    if (ok && !saved && (ini & SPIF_UPDATEINIFILE))
        WriteProfileString("Desktop", "Wallpaper", pv && *pv ? pv : "(None)");
    redraw_screen();
    return ok;
}

/** @brief SPI_SETMOUSE: thresholds 1 and 2, speed (3.1 SDK). */
static void set_mouse(const int __far *v, UINT ini)
{
    mouse_accel(NULL, v);
    keep_num(ini, "windows", "MouseThreshold1", "%d", v[0]);
    keep_num(ini, "windows", "MouseThreshold2", "%d", v[1]);
    keep_num(ini, "windows", "MouseSpeed", "%d", v[2]);
}

/** @brief SPI_ICONHORIZONTALSPACING and SPI_ICONVERTICALSPACING: a pointer: asked;
 *         none, ui set, never less than an icon (3.1, US61). */
static void icon_spacing(BOOL across, UINT ui, WORD __far *w, UINT ini)
{
    int *m = &sysmet[across ? SM_CXICONSPACING : SM_CYICONSPACING];
    if (w)
        *w = *m;
    else if (ui) {
        *m = max((int)ui, sysmet[SM_CXICON]);
        keep_desk(ini, across ? "IconSpacing" : "IconVerticalSpacing", ui);
    }
}

/** @brief SPI_SETICONTITLELOGFONT. @param lf the font, NULL (ui 0) for the usual
 *         one @return FALSE for a wrong size */
static BOOL set_title_font(UINT ui, const LOGFONT __far *lf, UINT ini)
{
    if (ui != (lf ? sizeof(LOGFONT) : 0))
        return FALSE;
    icon_setfont(lf);
    retitle_icons();
    if (lf && (ini & SPIF_UPDATEINIFILE)) {
        WriteProfileString("Desktop", "IconTitleFaceName", lf->lfFaceName);
        keep_desk(ini, "IconTitleSize", lf->lfHeight);
        keep_desk(ini, "IconTitleStyle", lf->lfWeight >= FW_BOLD);
    }
    return TRUE;
}

/** @brief The values that are asked for. @param w receives it @return FALSE for
 *         none of them */
static BOOL spi_get(UINT what, WORD __far *w)
{
    switch (what) {
    case SPI_GETBEEP:
        *w = beep_flag();
        return TRUE;
    case SPI_GETMOUSE:          /* WIN.INI's or the last SPI_SETMOUSE (US2: 2, 0, 1) */
        mouse_accel((int __far *)w, NULL);
        return TRUE;
    case SPI_GETBORDER:
        *w = sysmet[SM_CXFRAME] - 1;
        return TRUE;
    case SPI_GETKEYBOARDSPEED:
        kb_load();
        *w = kb_speed;
        return TRUE;
    case SPI_GETKEYBOARDDELAY:
        kb_load();
        *w = kb_delay;
        return TRUE;
    case SPI_GETSCREENSAVETIMEOUT:
        ss_load();
        *w = ss_timeout;
        return TRUE;
    case SPI_GETSCREENSAVEACTIVE:
        ss_load();
        *w = ss_active;
        return TRUE;
    case SPI_GETGRIDGRANULARITY:
        if (grid < 0)
            grid = GetProfileInt("Desktop", "GridGranularity", 0);
        *w = grid;
        return TRUE;
    case SPI_GETICONTITLEWRAP:
        *w = icon_title_wrap();
        return TRUE;
    case SPI_GETMENUDROPALIGNMENT:
        *w = sysmet[SM_MENUDROPALIGNMENT];
        return TRUE;
    case SPI_GETFASTTASKSWITCH: /* WIN.INI [windows] CoolSwitch, default 1 */
        *w = fast_switch();
        return TRUE;
    }
    return FALSE;
}

/** @brief The values that uiParam sets. @return FALSE for none of them */
static BOOL spi_set(UINT what, UINT ui, UINT ini)
{
    switch (what) {
    case SPI_SETBEEP:                   /* (as 3.1 writes it, US61) */
        beep_on = ui != 0;
        if (ini & SPIF_UPDATEINIFILE)
            WriteProfileString("windows", "Beep", beep_on ? "Yes" : "No");
        return TRUE;
    case SPI_SETBORDER:                 /* 1 to 50 (3.1, US61) */
        set_border(ui);
        keep_win(ini, "BorderWidth", ui);
        return TRUE;
    case SPI_SETKEYBOARDSPEED:          /* 0..31 (3.1 SDK) */
        kb_load();
        kb_speed = min(ui, KB_SPEED_MAX);
        kb_apply();
        keep_win(ini, "KeyboardSpeed", kb_speed);
        return TRUE;
    case SPI_SETKEYBOARDDELAY:          /* 0..3 (3.1 SDK) */
        kb_load();
        kb_delay = min(ui, KB_DELAY_MAX);
        kb_apply();
        keep_win(ini, "KeyboardDelay", kb_delay);
        return TRUE;
    case SPI_SETSCREENSAVETIMEOUT:      /* seconds (3.1 SDK) */
        ss_load();
        ss_timeout = ui;
        keep_win(ini, "ScreenSaveTimeOut", ui);
        return TRUE;
    case SPI_SETSCREENSAVEACTIVE:
        ss_load();
        ss_active = ui != 0;
        keep_win(ini, "ScreenSaveActive", ss_active);
        return TRUE;
    case SPI_SETGRIDGRANULARITY:
        grid = ui;
        keep_desk(ini, "GridGranularity", ui);
        return TRUE;
    case SPI_SETICONTITLEWRAP:
        if (icon_title_wrap() != (ui != 0)) {
            icon_wrap = ui != 0;
            retitle_icons();
            keep_desk(ini, "IconTitleWrap", icon_wrap);
        }
        return TRUE;
    case SPI_SETMENUDROPALIGNMENT:      /* (written as given: 3.1, US61) */
        sysmet[SM_MENUDROPALIGNMENT] = ui != 0;
        keep_win(ini, "MenuDropAlignment", ui);
        return TRUE;
    case SPI_SETDOUBLECLKWIDTH:
        sysmet[SM_CXDOUBLECLK] = ui;
        keep_win(ini, "DoubleClickWidth", ui);
        return TRUE;
    case SPI_SETDOUBLECLKHEIGHT:
        sysmet[SM_CYDOUBLECLK] = ui;
        keep_win(ini, "DoubleClickHeight", ui);
        return TRUE;
    case SPI_SETDOUBLECLICKTIME:
        SetDoubleClickTime(ui);
        keep_win(ini, "DoubleClickSpeed", ui);
        return TRUE;
    case SPI_SETMOUSEBUTTONSWAP:
        SwapMouseButton(ui != 0);
        keep_win(ini, "SwapMouseButtons", ui == 1);
        return TRUE;
    case SPI_SETFASTTASKSWITCH:         /* (1 alone: 3.1, US61; written "CoolSwitch=0", US43) */
        set_fast_switch(ui == 1);
        keep_win(ini, "CoolSwitch", ui == 1);
        return TRUE;
    }
    return FALSE;
}

/**
 * @brief SystemParametersInfo, without its message.
 *
 * A bad pvParam: FALSE (3.1, US27). A NULL one: TRUE, nothing written (3.1, US27's
 * N cases; the probe's emulator does not fault on a null selector's memory, so
 * whether 3.1 writes nowhere or lets it fault is not known: UNVERIFIED).
 */
static BOOL spi(UINT what, UINT ui, void __far *pv, UINT ini)
{
    LOGFONT lf;
    /* these take more than a pointer: -1, WIN.INI's */
    if (what == SPI_SETDESKPATTERN)
        return set_pattern(ui, (LPCSTR)pv, ini);
    if (what == SPI_SETDESKWALLPAPER)
        return set_wallpaper((LPCSTR)pv, ini);
    if (GP_BAD(pv))
        return FALSE;
    switch (what) {
    case SPI_SETMOUSE:
        if (pv)                 /* (NULL set the stack's garbage: USER audit, H28) */
            set_mouse((const int __far *)pv, ini);
        return TRUE;
    case SPI_ICONHORIZONTALSPACING:
    case SPI_ICONVERTICALSPACING:
        icon_spacing(what == SPI_ICONHORIZONTALSPACING, ui, (WORD __far *)pv, ini);
        return TRUE;
    case SPI_GETICONTITLELOGFONT:       /* so many bytes of it (3.1, US61) */
        if (pv) {
            icon_logfont(&lf);
            fmemcpy(pv, &lf, min(ui, sizeof lf));
        }
        return TRUE;
    case SPI_SETICONTITLELOGFONT:
        return set_title_font(ui, (const LOGFONT __far *)pv, ini);
    }
    return spi_get(what, pv ? (WORD __far *)pv : (WORD __far *)&lf) || spi_set(what, ui, ini);
}

/** @brief The section a change is announced with, NULL for none. @param asked
 *         TRUE: icon spacing was asked for, not set */
static LPCSTR spi_section(UINT what, BOOL asked)
{
    switch (what) {
    case SPI_SETBEEP:
    case SPI_SETMOUSE:
    case SPI_SETBORDER:
    case SPI_SETKEYBOARDSPEED:
    case SPI_SETKEYBOARDDELAY:
    case SPI_SETSCREENSAVETIMEOUT:
    case SPI_SETSCREENSAVEACTIVE:
    case SPI_SETFASTTASKSWITCH:
    case SPI_SETMENUDROPALIGNMENT:
    case SPI_SETDOUBLECLKWIDTH:
    case SPI_SETDOUBLECLKHEIGHT:
    case SPI_SETDOUBLECLICKTIME:
    case SPI_SETMOUSEBUTTONSWAP:
        return "Windows";
    case SPI_ICONHORIZONTALSPACING:
    case SPI_ICONVERTICALSPACING:
        return asked ? NULL : "Desktop";
    case SPI_SETGRIDGRANULARITY:
    case SPI_SETDESKWALLPAPER:
    case SPI_SETDESKPATTERN:
    case SPI_SETICONTITLEWRAP:
    case SPI_SETICONTITLELOGFONT:
        return "Desktop";
    }
    return NULL;
}

/**
 * @brief USER.483.
 *
 * SPIF_SENDWININICHANGE after a change: WM_WININICHANGE to every top-level window,
 * lParam the section, "Windows" (3.1, US43: SPI_SETFASTTASKSWITCH with flags 3) or
 * "Desktop".
 */
BOOL WINAPI SystemParametersInfo(UINT what, UINT ui, void __far *pv, UINT ini)
{
    BOOL r = spi(what, ui, pv, ini);
    LPCSTR sect = r && (ini & SPIF_SENDWININICHANGE) ? spi_section(what, pv != 0) : NULL;
    if (sect)
        SendMessage(HWND_BROADCAST, WM_WININICHANGE, 0, (LPARAM)sect);
    return r;
}

/** What a WM_WINHELP message carries: a shared global block with the file's name
 *  and the data after it (observed, below). */
typedef struct {
    WORD  size;                 /* the whole block's */
    WORD  command;              /* HELP_ */
    DWORD topic;                /* HELP_CONTEXT's number, else 0 */
    DWORD reserved;
    WORD  file;                 /* the name's offset, 0 for none */
    WORD  data;                 /* the data's, 0 for none */
} HELPREQ;

/** @brief How many bytes of data a WinHelp command has: a key's string, or a
 *         structure whose first word is its size. */
static WORD help_bytes(UINT cmd, DWORD data)
{
    if (!data)
        return 0;
    switch (cmd) {
    case HELP_KEY:
    case HELP_PARTIALKEY:
    case HELP_COMMAND:
        return lstr_len((LPCSTR)data) + 1;
    case HELP_MULTIKEY:
    case HELP_SETWINPOS:
        return *(const WORD __far *)data;
    }
    return 0;
}

/**
 * @brief USER.171.
 *
 * Probe US7 with tests/apps/thelp.c as WINHELP.EXE on 3.1, and the requests of
 * Program Manager and Notepad: the help window is the window of class MS_WINHELP;
 * when there is none, WINHELP.EXE is started with "-x" - except for HELP_QUIT,
 * which then sends nothing. Each request is the registered message "WM_WINHELP"
 * sent to it, wParam the caller's window, lParam's low word the block (HELPREQ).
 * UNVERIFIED: the return values (TRUE here), the topic word for key commands (3.1
 * left garbage there). Notepad shows "Not enough memory" when HELP_QUIT on exit
 * returns FALSE.
 */
int WINAPI WinHelp(HWND h, LPCSTR file, UINT cmd, DWORD data)
{
    HWND hw = FindWindow("MS_WINHELP", NULL);
    HELPREQ __far *p;
    WORD nf, nd;
    DWORD size;
    HGLOBAL g;
    if (!hw) {
        if (cmd == HELP_QUIT)
            return TRUE;
        WinExec("winhelp.exe -x", SW_SHOW);
        hw = FindWindow("MS_WINHELP", NULL);
        if (!hw)
            return FALSE;
    }
    nf = file ? lstr_len(file) + 1 : 0;
    nd = help_bytes(cmd, data);
    /* (a WORD sum wrapped on long data, and the copy overran the block:
       USER audit, H28) */
    size = sizeof(HELPREQ) + (DWORD)nf + nd;
    if (size > 0xFFF0UL)
        return FALSE;
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE | GMEM_ZEROINIT, size);
    if (!g)
        return FALSE;
    p = (HELPREQ __far *)GlobalLock(g);
    p->size = (WORD)size;
    p->command = cmd;
    if (cmd == HELP_CONTEXT || cmd == HELP_SETCONTENTS || cmd == HELP_CONTEXTPOPUP)
        p->topic = data;
    if (nf)
        p->file = sizeof(HELPREQ);
    if (nd)
        p->data = sizeof(HELPREQ) + nf;
    fmemcpy(p + 1, file, nf);
    fmemcpy((BYTE __far *)(p + 1) + nf, (const void __far *)data, nd);
    GlobalUnlock(g);
    SendMessage(hw, RegisterWindowMessage("WM_WINHELP"), (WPARAM)h, MAKELONG(g, 0));
    GlobalFree(g);
    return TRUE;
}


/** SetSysModalWindow's window, or 0. */
static HWND hwndSysModal;

/**
 * @brief USER.188 (3.1 SDK): records the window.
 *
 * UNVERIFIED: 3.1 also keeps input and activation to it (Pietrek ch. 7: hQSysModal
 * comes first when USER wakes a queue for input); w16 only records it (it is not
 * activated: 3.1, US61); mouse input to other top-level windows is dropped (a press
 * beeps) while it lasts (input.c).
 */
HWND WINAPI SetSysModalWindow(HWND h)
{
    HWND old = hwndSysModal;
    hwndSysModal = valid_wnd(h) ? h : 0;
    return old;
}

/** @brief Whether input to a top-level window is kept from it: by SysErrorBox's
 *         box, or a system-modal window that is not it and does not own it. */
BOOL sysmodal_blocks(HWND h)
{
    HWND o;
    if (!h)
        return FALSE;
    if (hwndErrorBox && valid_wnd(hwndErrorBox))
        return h != hwndErrorBox;
    if (!GetSysModalWindow())
        return FALSE;
    for (o = h; o && valid_wnd(o); o = PW(o)->hwndOwner)
        if (o == hwndSysModal)
            return FALSE;
    return TRUE;
}

/** @brief USER.189. */
HWND WINAPI GetSysModalWindow(void)
{
    if (hwndSysModal && !valid_wnd(hwndSysModal))
        hwndSysModal = 0;
    return hwndSysModal;
}

/* ---- the network functions (USER.499-532): net.c ---- */

/**
 * @brief USER.105: draws the caption (or a minimised window's title) the other
 *        way, active or inactive, without changing which window is active.
 *
 * Write imports it. An open window is told with WM_NCACTIVATE, whose default
 * draws it (3.1, US61).
 * @param invert FALSE puts back how it is
 * @return whether it was drawn active before (SDK)
 */
BOOL WINAPI FlashWindow(HWND h, BOOL invert)
{
    PWND w = valid_wnd(h);
    BOOL was, now;
    if (!w)
        return FALSE;
    was = (w->flags & WF_ACTIVEFRAME) != 0;
    now = invert ? !was : (h == hwndActive);
    if (now == was)
        return was;
    if (!(w->style & WS_MINIMIZE)) {
        send_message(h, WM_NCACTIVATE, now, 0);
        return was;
    }
    if (now)
        w->flags |= WF_ACTIVEFRAME;
    else
        w->flags &= ~WF_ACTIVEFRAME;
    if (is_visible(w))
        redraw_icon_title(h);
    return was;
}

/* ---- global atoms (USER.268-271) and the palette front ends (282, 283):
   OLECLI, OLESVR, DDEML and SHELL import them from USER. On 3.1 the
   global atom table is a local atom table kept in a heap of USER's own
   (USER's GlobalAddAtom sets DS to it and calls KERNEL's AddAtom:
   Schulman, Undocumented Windows ch. 5; Pietrek, Windows Internals ch. 1,
   GlobalInitAtom); US15 found it there (a 100h-byte heap at start, which
   GlobalAddAtom grows) and RegisterWindowMessage's and
   RegisterClipboardFormat's atoms not in it (GlobalFindAtom does not find
   them: they are in USER's DGROUP atom table). w16 does the same
   (uheap.c) ---- */
/** @brief USER.268. */
ATOM WINAPI GlobalAddAtom(LPCSTR s)
{
    return ga_add(s);
}

/** @brief USER.269. */
ATOM WINAPI GlobalDeleteAtom(ATOM a)
{
    return ga_delete(a);
}

/** @brief USER.270. */
ATOM WINAPI GlobalFindAtom(LPCSTR s)
{
    return ga_find(s);
}

/** @brief USER.271. */
UINT WINAPI GlobalGetAtomName(ATOM a, LPSTR buf, int n)
{
    return ga_name(a, buf, n);
}

/**
 * @brief USER.282.
 *
 * On a palette device a palette not forced into the background is a foreground
 * palette when the DC is a window's and that window is (in) the active one (SDK:
 * "when the window has the input focus"; memory DCs: background); on VGA nothing is
 * ever mapped and the flag goes to GDI as it came.
 */
HPALETTE WINAPI SelectPalette(HDC hdc, HPALETTE h, BOOL bk)
{
    if (!bk && palette_device()) {
        HWND w = dc_window(hdc), top = w;
        while (top && (PW(top)->style & WS_CHILD) && PW(top)->hwndParent)
            top = PW(top)->hwndParent;
        bk = !top || top != hwndActive;
    }
    return G_GDISELECTPALETTE(hdc, h, bk);
}

/**
 * @brief USER.283: GDI's DX nonzero when the system palette changed (GD2: 3.1's USER
 *        takes it so); then every top-level window gets WM_PALETTECHANGED with the
 *        window that realized.
 */
UINT WINAPI RealizePalette(HDC hdc)
{
    DWORD r = G_GDIREALIZEPALETTE(hdc);
    if (HIWORD(r) && palette_device())
        SendMessage(HWND_BROADCAST, WM_PALETTECHANGED, (WPARAM)dc_window(hdc), 0);
    return LOWORD(r);
}

/* ---- undocumented exports whose argument sizes were not known (they
   were stubs that popped nothing). US11 on Windows 3.1 measured what each
   pops (Schulman, Undocumented Windows ch. 6, for the parameter lists);
   those not here are correctly sized stubs returning 3.1's 0: IsTwoByte-
   CharPrefix (BEAR51, 2 bytes), QuerySendMessage (10), LockInput (6),
   LockMyTask (2), WinOldAppHackOMatic (4), GetUserLocalObjType (2),
   hardware_event (register arguments, pops none), OldExitWindows (none:
   Schulman; not called, it ends Windows). ---- */

/** U_REPAINTSCREEN was called. */
volatile BYTE __far repaint_due;

/**
 * @brief USER.275: no arguments; 1 (US11).
 *
 * UNVERIFIED that it is more than the whole screen painted again. The display
 * driver calls it from its INT 2Fh 4002h handler in 386 Enhanced mode (the DDK's
 * Display Driver Adaptation Guide), which the VDD runs at any point of the System
 * VM's code, USER's own included: so it only notes the repaint and wakes a task;
 * the next GetMessage, PeekMessage or WaitMessage of any task invalidates the
 * screen (repaint_check).
 */
BOOL WINAPI U_REPAINTSCREEN(void)
{
    HQUEUE hq = hqInput ? hqInput : hqFirst;
    repaint_due = 1;
    if (hq && q_of(hq)->task)
        K_POSTEVENT(q_of(hq)->task);
    return TRUE;
}

/** @brief Paints the screen again if that was asked for. */
void repaint_check(void)
{
    if (!repaint_due)
        return;
    repaint_due = 0;
    RedrawWindow(hwndDesktop, NULL, 0, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

/**
 * @brief USER.323, GetMessage2: the back end of GetMessage and PeekMessage (Schulman);
 *        14 bytes (US11: with bWait FALSE and a message waiting, 1).
 */
BOOL WINAPI U_GETMESSAGE2(MSG __far *m, HWND h, UINT lo, UINT hi, UINT remove, BOOL wait)
{
    if (!wait)
        return PeekMessage(m, h, lo, hi, remove);
    return GetMessage(m, h, lo, hi);
}

/**
 * @brief USER.343, GetFilePortName: GDI's "Print to File" dialog (Schulman); 4 bytes.
 *        w16 has no dialog yet: SP_USERABORT (-3), as if cancelled. UNVERIFIED beyond
 *        the size
 */
int WINAPI U_GETFILEPORTNAME(OFSTRUCT __far *of)
{
    (void)of;
    return FILE_CANCELLED;
}

/** @brief USER.372, GetInternalIconHeader: copies the 12 bytes at src (an icon's
 *         CURSORICONINFO header: hot spot, size, width bytes, planes, bits a pixel)
 *         to dst (US11: a pattern at src, 12 bytes of it at dst, nothing more).
 *         Program Manager imports it. UNVERIFIED: the value it returns (3.1's DX
 *         was src's selector) */
DWORD WINAPI U_GETINTERNALICONHEADER(const BYTE __far *src, BYTE __far *dst)
{
    fmemcpy(dst, src, ICON_HEADER);
    return (DWORD)(const void __far *)src;
}
