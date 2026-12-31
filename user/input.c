/**
 * @file input.c
 * @brief Keyboard and mouse input, the cursor, focus and activation.
 *
 * The keyboard and mouse drivers call USER's event procedures at interrupt
 * time (KEYBOARD.Enable, MOUSE.Enable: Windows 3.1 DDK). USER records each
 * event in the system queue (a ring here), moves the cursor (DISPLAY's
 * MoveCursor) and wakes the task whose queue gets input. GetMessage and
 * PeekMessage take events from the head of the ring when they belong to
 * their queue, in order, and turn them into window messages.
 */
#include "user.h"

/** The system queue's length: 3.1's holds 120 events, and a key or
 *  button going down needs two places free, so that the matching up
 *  always fits (US29 sq: 100 presses and releases with nobody reading
 *  left 59 downs and 61 ups, the last an up, for keys and the left button
 *  alike). w16 dropped whatever came once full, ups too, leaving keys and
 *  buttons held down (USER audit, item 17). */
#define NSYSQ 120

/** A key state byte: down, and toggled. */
#define KS_DOWN     0x80
#define KS_TOGGLE   1
/** A key message's lParam: extended key, Alt down, it was down before, it goes
 *  up. */
#define LP_EXTENDED 0x01000000L
#define LP_ALT      0x20000000L
#define LP_WASDOWN  0x40000000L
#define LP_UP       0x80000000L
/** The keyboard driver's arguments: AH's bit for a key going up, BH's for an
 *  extended key (DDK). */
#define KBD_UP      0x8000
#define KBD_EXT     0x0100
/** The mouse driver's status (DDK). */
#define MS_MOVE     0x0001
#define MS_LDOWN    0x0002
#define MS_LUP      0x0004
#define MS_RDOWN    0x0008
#define MS_RUP      0x0010
#define MS_MDOWN    0x0020
#define MS_MUP      0x0040
#define MS_ABSOLUTE 0x8000
/** From a client-area mouse message to the one outside it, and from a press to
 *  its double click. */
#define TO_NC       (WM_NCMOUSEMOVE - WM_MOUSEMOVE)
#define TO_DBLCLK   (WM_LBUTTONDBLCLK - WM_LBUTTONDOWN)
/** WM_ACTIVATE's flag for a minimised window. */
#define ACT_ICON    0x20

LRESULT call_hook(int type, int code, WPARAM wp, LPARAM lp);    /* hook.c */
void start_taskman(int x, int y);       /* the Task List (defwnd.c) */
HWND window_below(HWND above, POINT pt);        /* win.c */
BOOL sysmodal_blocks(HWND h);           /* misc.c */
extern HWND hwndErrorBox;               /* msgbox.c: SysErrorBox's */

/** An event of the system queue. */
typedef struct SYSEV {
    WORD  msg;                  /* WM_KEYDOWN.. / WM_MOUSEMOVE.. */
    WORD  wParam;               /* virtual key */
    DWORD lParam;               /* key data, or the point */
    DWORD time;
} SYSEV;

/* What the event procedures touch at interrupt time lives in far data
   (class FAR_DATA, a fixed segment: user/user.lnk), not in the data
   segment, which is moveable and moves when the local heap grows; an
   interrupt arriving while it is being copied would write into the old
   copy. Windows 3.1's USER has a small fixed data segment besides its
   moveable one too (segment 44: 10.1). */
static SYSEV __far sysq[NSYSQ];
static volatile WORD __far sq_head, __far sq_count;
WORD __far input_pending;
/* when the last key or mouse event came (ms; 0: none since the screen
   saver was last started): the screen saver's idle check (misc.c) */
DWORD __far time_last_input;
BYTE __far keystate[256];       /* the driver's async state (KEYBOARD.Enable) */
static BYTE __far qkeystate[256];     /* GetKeyState's: as of the last message */
POINT __far ptCursor;
WORD lastkey;                   /* the last key pressed: Alt alone opens the menu */
HWND hwndCapture, hwndFocus, hwndActive;
HQUEUE __far hqInput;
static HCURSOR hcurCurrent;
static HCURSOR hcurSetByMsg;    /* the cursor the last WM_SETCURSOR left */
int menu_mode;                  /* menu loops running: the arrow stays */
static int cursor_level;        /* ShowCursor's count */
static RECT __far rcClip;
static int __far mthresh1 = 2, __far mthresh2, __far mspeed = 1;   /* acceleration */
/* the buttons swapped (SwapMouseButton): read at interrupt time, so a far
   variable, not sysmet[] in DGROUP (tools/irqcheck.py) */
BOOL __far mouse_swapped;
static int __far cxScreen, __far cyScreen;  /* sysmet's, for interrupt time */

static DWORD lastclick_time;
static POINT lastclick_pt;
static UINT lastclick_msg;
static HWND lastclick_hwnd;
static UINT dblclk_time = 452;  /* WIN.INI DoubleClickSpeed (US2: 01C4h) */

/* ---- the events, at interrupt time ----
   (tools/irqcheck.py follows KBD_EVENT and MOUSE_EVENT_C through the
   functions they call: none may use DS) */

/** @brief Whether a message is the mouse's. */
static BOOL is_mouse(WORD msg)
{
    return msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST;
}

/** @brief Whether a message is a mouse button going down. */
static BOOL is_press(WORD msg)
{
    return msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN;
}

/** @brief Whether a message is a key or a mouse button going down. */
static BOOL is_down(WORD msg)
{
    return msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || is_press(msg);
}

/** @brief The MK_ key state now. */
static WORD mk_state(void)
{
    WORD keys = 0;
    if (keystate[VK_LBUTTON] & KS_DOWN)
        keys |= MK_LBUTTON;
    if (keystate[VK_RBUTTON] & KS_DOWN)
        keys |= MK_RBUTTON;
    if (keystate[VK_MBUTTON] & KS_DOWN)
        keys |= MK_MBUTTON;
    if (keystate[VK_SHIFT] & KS_DOWN)
        keys |= MK_SHIFT;
    if (keystate[VK_CONTROL] & KS_DOWN)
        keys |= MK_CONTROL;
    return keys;
}

/** @brief Notes a button in an array of key states. @param ks the array
 *         @param msg the button's message; others change nothing */
static void note_button(BYTE __far *ks, WORD msg)
{
    switch (msg) {
    case WM_LBUTTONDOWN: ks[VK_LBUTTON] |= KS_DOWN; break;
    case WM_LBUTTONUP:   ks[VK_LBUTTON] &= ~KS_DOWN; break;
    case WM_RBUTTONDOWN: ks[VK_RBUTTON] |= KS_DOWN; break;
    case WM_RBUTTONUP:   ks[VK_RBUTTON] &= ~KS_DOWN; break;
    case WM_MBUTTONDOWN: ks[VK_MBUTTON] |= KS_DOWN; break;
    case WM_MBUTTONUP:   ks[VK_MBUTTON] &= ~KS_DOWN; break;
    }
}

/**
 * @brief Puts an event in the system queue and wakes the task that gets input.
 *
 * A mouse event keeps the buttons and keys as they were when it happened (3.1,
 * US25: a press and a release made while the program was busy came as
 * WM_LBUTTONDOWN with MK_LBUTTON, the moves between with it, the release and
 * the moves after without; w16 gave them all the state at the time they were
 * read).
 *
 * A move after a move still queued replaces it: the program gets one
 * WM_MOUSEMOVE at the latest point, not one for every place the pointer passed
 * while it was busy (3.1, US25: eight moves fed while the probe read no
 * messages, one a tick or all in one tick, came as one message at the last
 * point; a press or a release in between keeps the moves on either side of
 * it). Without this a drag loop that draws at each move (the scroll-bar
 * thumb's outline) fell behind the pointer.
 * @param msg the message
 * @param wp  a key's virtual-key code
 * @param lp  its lParam: key data, or the point on the screen
 */
static void push_event(WORD msg, WORD wp, DWORD lp)
{
    BOOL mouse = is_mouse(msg), room;
    SYSEV *e;
    WORD f;
    if (mouse)
        wp = mk_state();
    f = irq_off();
    e = &sysq[(sq_head + sq_count - 1 + NSYSQ) % NSYSQ];        /* the last */
    room = msg == WM_MOUSEMOVE && sq_count && e->msg == WM_MOUSEMOVE;
    if (!room && sq_count < (is_down(msg) ? NSYSQ - 2 : NSYSQ)) {
        room = TRUE;
        e = &sysq[(sq_head + sq_count) % NSYSQ];
        sq_count++;
        input_pending = 1;
    }
    if (room) {
        e->msg = msg;
        e->wParam = wp;
        e->lParam = lp;
        e->time = tickcount;
        time_last_input = tickcount ? tickcount : 1;
    }
    irq_restore(f);
    if (hqInput)
        set_wakebit(hqInput, mouse ? QS_MOUSE : QS_KEY);
}

static BYTE __far alt_switched;       /* Alt+Tab or Alt+Esc since Alt went down */
BYTE __far switch_ended;              /* and its switching loop has ended (switch.c) */

/* EnableHardwareInput (USER.331): the keyboard's and the mouse's events
   dropped while it is off; the old state back (3.1, US54: TRUE, TRUE for
   two calls with TRUE). Journal playback's events still come. */
static BOOL __far hw_input = TRUE;
static BOOL __far hw_playback;          /* journal_poll's own call */

/**
 * @brief USER.331, EnableHardwareInput: the keyboard's and the mouse's events
 *        dropped while it is off. Journal playback's events still come.
 * @return the old state (3.1, US54: TRUE, TRUE for two calls with TRUE)
 */
BOOL WINAPI U_ENABLEHARDWAREINPUT(BOOL on)
{
    BOOL was = hw_input;
    hw_input = on != 0;
    return was;
}

/**
 * @brief KEYBOARD's event procedure (DDK).
 * @param ax AL the virtual key, AH bit 7: released
 * @param bx BL the scan code, BH bit 0: an extended key
 * @param si, di not used
 */
void __far __pascal __loadds KBD_EVENT(WORD ax, WORD bx, WORD si, WORD di)
{
    BYTE vk = (BYTE)ax;
    BOOL up = (ax & KBD_UP) != 0, alt = (keystate[VK_MENU] & KS_DOWN) != 0;
    DWORD lp = 1 | ((DWORD)(bx & (0xFF | KBD_EXT)) << 16);
    WORD msg;
    (void)si, (void)di;
    if (!hw_input && !hw_playback)
        return;
    if (up) {
        lp |= LP_UP | LP_WASDOWN;
        keystate[vk] &= ~KS_DOWN;
    } else {
        if (keystate[vk] & KS_DOWN)
            lp |= LP_WASDOWN;
        else
            keystate[vk] ^= KS_TOGGLE;
        keystate[vk] |= KS_DOWN;
    }
    /* the Alt key's own press has the context bit too (3.1, US43:
       WM_SYSKEYDOWN 12h with 2038h) */
    if (alt || (vk == VK_MENU && !up))
        lp |= LP_ALT;
    if (alt || vk == VK_MENU || vk == VK_F10)
        msg = up ? WM_SYSKEYUP : WM_SYSKEYDOWN;
    else
        msg = up ? WM_KEYUP : WM_KEYDOWN;
    /* Alt let go after Alt+Tab or Alt+Esc: WM_KEYUP, without the context
       bit once the switching loop has ended (3.1, US43: E038h in the
       loop, also when Alt went up before the loop began; C038h to a
       window after Esc or another key had ended it) */
    if (vk == VK_MENU && !up)
        alt_switched = switch_ended = 0;
    else if (vk == VK_MENU && alt_switched) {
        msg = WM_KEYUP;
        if (switch_ended)
            lp &= ~LP_ALT;
    } else if (!up && alt && (vk == VK_TAB || vk == VK_ESCAPE))
        alt_switched = 1;
    push_event(msg, vk, lp);
}

/**
 * @brief Moves the pointer, within ClipCursor's rectangle; if it moves, there
 *        is a WM_MOUSEMOVE.
 * @param x, y where to, on the screen
 * @return where it is then
 */
static DWORD move_pointer(int x, int y)
{
    if (x < rcClip.left)
        x = rcClip.left;
    if (x >= rcClip.right)
        x = rcClip.right - 1;
    if (y < rcClip.top)
        y = rcClip.top;
    if (y >= rcClip.bottom)
        y = rcClip.bottom - 1;
    if (x != ptCursor.x || y != ptCursor.y) {
        ptCursor.x = x;
        ptCursor.y = y;
        D_MOVECURSOR(x, y);
        push_event(WM_MOUSEMOVE, 0, MAKELONG(x, y));
    }
    return MAKELONG(x, y);
}

/**
 * @brief The mouse's acceleration (WIN.INI MouseThreshold1/2, MouseSpeed: 2, 0
 *        and 1 on 3.1 as SPI_GETMOUSE reports them, US2).
 *
 * Past the first threshold the motion doubles, past the second with speed 2 it
 * doubles again - each axis by its own motion (3.1: File Manager's drag of 5,2
 * 10,2 15,3 15,3 mickeys dropped 4 pixels higher than w16's when either axis
 * past the threshold doubled both).
 * @param d the motion along an axis, in mickeys
 * @return it in pixels
 */
static int faster(int d)
{
    int size = iabs(d);
    if (mspeed < 1 || size <= mthresh1)
        return d;
    return mspeed >= 2 && size > mthresh2 ? d * 4 : d * 2;
}

/** @brief A mouse button's event. @param pt the pointer */
static void button_event(WORD msg, DWORD pt)
{
    note_button(keystate, msg);
    push_event(msg, 0, pt);
}

/**
 * @brief MOUSE's event procedure (DDK).
 * @param ax     the status, MS_ bits
 * @param bx, cx the motion in mickeys, or the place, 0 to FFFFh
 * @param dx     the number of buttons
 * @param si, di not used
 */
void __far __pascal __loadds MOUSE_EVENT_C(WORD ax, WORD bx, WORD cx, WORD dx, WORD si, WORD di)
{
    DWORD pt;
    (void)dx, (void)si, (void)di;
    if (!hw_input)
        return;
    if (!(ax & MS_MOVE))
        pt = MAKELONG(ptCursor.x, ptCursor.y);
    else if (ax & MS_ABSOLUTE)
        pt = move_pointer((int)(((DWORD)bx * cxScreen) >> 16), (int)(((DWORD)cx * cyScreen) >> 16));
    else
        pt = move_pointer(ptCursor.x + faster((int)bx), ptCursor.y + faster((int)cx));
    /* swapped buttons (SwapMouseButton, WIN.INI SwapMouseButtons): the
       physical left button is the right one from here on */
    if (mouse_swapped)
        ax = (ax & ~(MS_LDOWN | MS_LUP | MS_RDOWN | MS_RUP)) | ((ax & (MS_LDOWN | MS_LUP)) << 2) |
             ((ax & (MS_RDOWN | MS_RUP)) >> 2);
    if (ax & MS_LDOWN)
        button_event(WM_LBUTTONDOWN, pt);
    if (ax & MS_LUP)
        button_event(WM_LBUTTONUP, pt);
    if (ax & MS_RDOWN)
        button_event(WM_RBUTTONDOWN, pt);
    if (ax & MS_RUP)
        button_event(WM_RBUTTONUP, pt);
    if (ax & MS_MDOWN)
        button_event(WM_MBUTTONDOWN, pt);
    if (ax & MS_MUP)
        button_event(WM_MBUTTONUP, pt);
}

/* ---- WH_JOURNALPLAYBACK (3.1 SDK): while such a hook is set, input
   comes from it. HC_GETNEXT fills an EVENTMSG (message, paramL, paramH:
   the screen point, or virtual key and scan code in paramL); a non-zero
   answer is a wait in milliseconds before the event, asked again while
   waiting (US9 and the SHELL probes play their drags so); HC_SKIP moves
   on. Polled at task time from GetMessage/PeekMessage. UNVERIFIED: real
   input is not shut out meanwhile. ---- */
static BOOL jwaiting;
static DWORD jdue;

/**
 * @brief WH_JOURNALRECORD (system-wide): each event as it is taken from the
 * system queue (US30 jr on 3.1: HC_ACTION with WM_KEYDOWN, WM_KEYUP and
 * the virtual key in paramL's low byte, as the messages are removed). The
 * EVENTMSG as playback takes it (above); paramH a key's repeat count,
 * 8000h for an extended key (Home: 3.1's Recorder's files, boot-test case
 * recorder).
 */
static void journal_record(const SYSEV *e)
{
    EVENTMSG ev;
    if (!hook_set(WH_JOURNALRECORD))
        return;
    ev.message = e->msg;
    if (is_mouse(e->msg)) {
        ev.paramL = LOWORD(e->lParam);
        ev.paramH = HIWORD(e->lParam);
    } else {
        ev.paramL = (BYTE)e->wParam | ((WORD)(BYTE)HIWORD(e->lParam) << 8);
        ev.paramH = LOWORD(e->lParam) & 0x7FFF | (HIWORD(e->lParam) & 0x100 ? 0x8000 : 0);
    }
    ev.time = e->time;
    call_hook(WH_JOURNALRECORD, HC_ACTION, 0, (LPARAM)(EVENTMSG __far *)&ev);
}

/** @brief Whether a WH_JOURNALPLAYBACK hook is set. */
BOOL journal_active(void)
{
    return hook_set(WH_JOURNALPLAYBACK);
}

/** @brief Plays back an event as if the devices gave it. */
static void journal_play(const EVENTMSG *ev)
{
    WORD ax, bx;
    DWORD pt;
    if (is_mouse(ev->message)) {
        pt = move_pointer((int)ev->paramL, (int)ev->paramH);
        if (ev->message != WM_MOUSEMOVE)
            button_event(ev->message, pt);
    } else if (ev->message >= WM_KEYFIRST && ev->message <= WM_KEYLAST) {
        ax = ev->paramL & 0xFF;
        bx = ev->paramL >> 8 & 0xFF;
        if (ev->message == WM_KEYUP || ev->message == WM_SYSKEYUP)
            ax |= KBD_UP;
        if (ev->paramH & 0x8000)
            bx |= KBD_EXT;
        hw_playback = TRUE;
        KBD_EVENT(ax, bx, 0, 0);
        hw_playback = FALSE;
    }
}

/** @brief Asks a WH_JOURNALPLAYBACK hook for its next event, and plays it back
 *         once it is due: from GetMessage and PeekMessage. */
void journal_poll(void)
{
    EVENTMSG ev;
    LRESULT r;
    if (!journal_active()) {
        jwaiting = FALSE;
        return;
    }
    fmemset(&ev, 0, sizeof ev);
    r = call_hook(WH_JOURNALPLAYBACK, HC_GETNEXT, 0, (LPARAM)(EVENTMSG __far *)&ev);
    if (r > 0 && !jwaiting) {
        jwaiting = TRUE;
        jdue = GetTickCount() + r;
        return;
    }
    if (jwaiting && (long)(GetTickCount() - jdue) < 0)
        return;
    jwaiting = FALSE;
    journal_play(&ev);
    call_hook(WH_JOURNALPLAYBACK, HC_SKIP, 0, 0);
}

/**
 * @brief Reads WIN.INI's settings and puts the pointer in the middle: user_init.
 */
void input_init(void)
{
    cxScreen = sysmet[SM_CXSCREEN];
    cyScreen = sysmet[SM_CYSCREEN];
    SetRect(&rcClip, 0, 0, cxScreen, cyScreen);
    ptCursor.x = cxScreen / 2;
    ptCursor.y = cyScreen / 2;
    dblclk_time = GetProfileInt("windows", "DoubleClickSpeed", 452);
    mthresh1 = GetProfileInt("windows", "MouseThreshold1", 2);
    mthresh2 = GetProfileInt("windows", "MouseThreshold2", 0);
    mspeed = GetProfileInt("windows", "MouseSpeed", 1);
    mouse_swapped = sysmet[SM_SWAPBUTTON];
    /* the display's cursor procedure, as fast as the system timer goes
       (US1: CreateSystemTimer(0, DISPLAY.CheckCursor)) */
    S_CREATESYSTEMTIMER(0, (FARPROC)D_CHECKCURSOR);
}

/**
 * @brief Starts the timers, the keyboard and the mouse, and shows the cursor.
 */
void input_enable(void)
{
    S_ENABLESYSTEMTIMERS();
    KB_ENABLE((FARPROC)keybd_event_entry, keystate);
    keyboard_speed_init();
    MS_ENABLE((FARPROC)mouse_event_entry);
    D_MOVECURSOR(ptCursor.x, ptCursor.y);
    set_cursor_shape(load_icon_cursor(0, IDC_ARROW, TRUE));
}

/** @brief Stops the cursor, the mouse, the keyboard and the timers. */
void input_disable(void)
{
    D_SETCURSOR(0);
    MS_DISABLE();
    KB_DISABLE();
    S_DISABLESYSTEMTIMERS();
}

/**
 * @brief USER.4.
 *
 * This and EnableOEMLayer (USER.3): WINOLDAP's screen switch around a DOS program in
 * Standard mode (Schulman ch. 6; Pietrek ch. 1). US10 on 3.1, Microsoft's
 * USER between forwarders: DisableOEMLayer is DISPLAY.SetCursor(NULL),
 * MOUSE.Disable, KEYBOARD.Disable, SYSTEM.DisableSystemTimers and GDI's
 * Death on the screen's DC (the display driver's Disable: BIOS mode 3);
 * EnableOEMLayer is GDI's Resurrection on it (mode 12h again),
 * SYSTEM.EnableSystemTimers, KEYBOARD.Enable, MOUSE.Enable, the whole
 * screen invalidated (windows then get WM_PAINT, erasing and their frames
 * in BeginPaint) and the cursor shape set again. The installable drivers
 * get DRV_DISABLE first and DRV_ENABLE last (TMS.DRV on 3.1, driver.c):
 * TIMER.DRV gives INT 8 back before SYSTEM.DRV does and takes it again
 * after (without that SYSTEM's Disable cut it out of the chain, and the
 * multimedia timer stopped after a DOS program). UNVERIFIED: where
 * DRV_DISABLE comes against SetCursor and MOUSE.Disable, DRV_ENABLE against
 * MOUSE.Enable and the repaint.
 */
void WINAPI DisableOEMLayer(void)
{
    ulog("DisableOEMLayer\r\n");
    drivers_oem(FALSE);
    input_disable();
    G_DEATH(hdcScreen);
}

/** @brief USER.3 (DisableOEMLayer's comment says how). */
void WINAPI EnableOEMLayer(void)
{
    ulog("EnableOEMLayer\r\n");
    G_RESURRECTION(hdcScreen, 0, 0, 0, 0, 0, 0);
    S_ENABLESYSTEMTIMERS();
    KB_ENABLE((FARPROC)keybd_event_entry, keystate);
    MS_ENABLE((FARPROC)mouse_event_entry);
    savebits_forget_all();
    RedrawWindow(hwndDesktop, NULL, 0, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
    set_cursor_shape(hcurCurrent);
    drivers_oem(TRUE);
}

/* ---- the cursor ---- */
/** @brief Shows a cursor, unless it is hidden. @param h it, 0 for none */
void set_cursor_shape(HCURSOR h)
{
    hcurCurrent = h;
    /* (unlocked only when locked: with the cursor hidden the count went
       below its lock; USER audit, M1) */
    if (cursor_level >= 0 && h) {
        D_SETCURSOR(GlobalLock(h));
        GlobalUnlock(h);
    } else
        D_SETCURSOR(0);
}

/** @brief USER.247 (it was a stub answering 0). */
HCURSOR WINAPI GetCursor(void)
{
    return hcurCurrent;
}

/** @brief USER.69. @return the cursor before */
HCURSOR WINAPI SetCursor(HCURSOR h)
{
    HCURSOR old = hcurCurrent;
    if (h != hcurCurrent)
        set_cursor_shape(h);
    return old;
}

/** @brief USER.71. @return the count; the cursor shows from 0 on */
int WINAPI ShowCursor(BOOL show)
{
    cursor_level += show ? 1 : -1;
    if ((show && cursor_level == 0) || (!show && cursor_level == -1))
        set_cursor_shape(hcurCurrent);
    return cursor_level;
}

/**
 * @brief USER.17.
 *
 * This and the functions below take a caller's POINT, RECT and key state array
 * through gp_copy (gp.asm): a bad one is left as it was, nothing set from it (3.1,
 * US27).
 */
void WINAPI GetCursorPos(POINT __far *p)
{
    gp_copy(p, &ptCursor, sizeof(POINT));
}

/**
 * @brief Queues a mouse move where the pointer stands: a window appeared, went or
 *        moved there, so the window now under it sets the cursor.
 *
 * 3.1: the I-beam came up over Notepad's new edit control without the mouse
 * moving; an hourglass left by a program that had finished stayed until the mouse
 * moved. UNVERIFIED: the events 3.1 queues for it.
 * @param r only if the pointer is in it; NULL for anywhere
 */
void pointer_changed(const RECT *r)
{
    POINT p;
    WORD f = irq_off();
    p.x = ptCursor.x;
    p.y = ptCursor.y;
    irq_restore(f);
    if (!r || PtInRect(r, p))
        push_event(WM_MOUSEMOVE, 0, MAKELONG(p.x, p.y));
}

/**
 * @brief Lets the window under the pointer choose the cursor again: a task is about
 *        to wait for messages, and the cursor is not what that window last chose.
 *
 * A program changed it - an hourglass while busy - and has gone idle (3.1 showed
 * Notepad's I-beam as soon as it was ready, the mouse untouched; UNVERIFIED how
 * 3.1 decides when).
 * @param hq the task's queue
 */
void idle_cursor_check(HQUEUE hq)
{
    HWND w;
    if (hcurCurrent == hcurSetByMsg || hwndCapture || menu_mode)
        return;
    w = WindowFromPoint(ptCursor);
    /* or the desktop, which no task owns: Windows Write turned on its
       ruler with the pointer on the desktop below its window; 3.1 showed
       the arrow again after, w16 kept Write's I-beam */
    if (w && valid_wnd(w) && (PW(w)->hq == hq || w == hwndDesktop)) {
        hcurSetByMsg = hcurCurrent;     /* once per change */
        pointer_changed(NULL);
    }
}

/** @brief USER.70. */
void WINAPI SetCursorPos(int x, int y)
{
    WORD f = irq_off();
    ptCursor.x = x;
    ptCursor.y = y;
    irq_restore(f);
    D_MOVECURSOR(x, y);
    push_event(WM_MOUSEMOVE, 0, MAKELONG(x, y));
}

/** @brief USER.16. @param r NULL for the whole screen */
void WINAPI ClipCursor(const RECT __far *r)
{
    RECT a;
    if (r) {
        if (gp_copy(&a, r, sizeof a) == sizeof a)
            rcClip = a;
    } else
        SetRect(&rcClip, 0, 0, sysmet[SM_CXSCREEN], sysmet[SM_CYSCREEN]);
}

/** @brief USER.309. */
void WINAPI GetClipCursor(RECT __far *r)
{
    gp_copy(r, &rcClip, sizeof(RECT));
}

/* ---- key state ---- */
/** @brief USER.106: as of the last message. */
int WINAPI GetKeyState(int vk)
{
    BYTE s = qkeystate[vk & 0xFF];
    return (s & KS_DOWN ? 0xFF80 : 0) | (s & KS_TOGGLE);
}

/** @brief USER.249: as it is now. */
int WINAPI GetAsyncKeyState(int vk)
{
    return keystate[vk & 0xFF] & KS_DOWN ? 0x8000 : 0;
}

/** @brief USER.222. */
void WINAPI GetKeyboardState(BYTE __far *b)
{
    gp_copy(b, qkeystate, sizeof qkeystate);
}

/** @brief USER.223. */
void WINAPI SetKeyboardState(BYTE __far *b)
{
    BYTE t[256];
    if (gp_copy(t, b, sizeof t) == sizeof t)
        fmemcpy(qkeystate, t, sizeof t);
}

/**
 * @brief The acceleration, for SystemParametersInfo's SPI_GETMOUSE and SPI_SETMOUSE
 *        (Control Panel's Mouse Tracking Speed: w16 used to answer 2, 0, 1
 *        whatever was set and ignore SPI_SETMOUSE, so the bar did nothing).
 * @param get receives both thresholds and the speed, or NULL
 * @param set the new ones, or NULL
 */
void mouse_accel(int __far *get, const int __far *set)
{
    if (get) {
        get[0] = mthresh1;
        get[1] = mthresh2;
        get[2] = mspeed;
    }
    if (set) {
        mthresh1 = set[0];
        mthresh2 = set[1];
        mspeed = set[2];
    }
}

/** @brief USER.21. */
UINT WINAPI GetDoubleClickTime(void)
{
    return dblclk_time;
}

/** @brief USER.20. @param t ms; 0 for 500 */
void WINAPI SetDoubleClickTime(UINT t)
{
    dblclk_time = t ? t : 500;
}

/* ---- capture, focus, activation ---- */
/** @brief USER.18. @return the window that had it */
HWND WINAPI SetCapture(HWND h)
{
    HWND old = hwndCapture;
    hwndCapture = h;
    if (h && valid_wnd(h))
        hqInput = PW(h)->hq;
    return old;
}

/** @brief USER.19. */
void WINAPI ReleaseCapture(void)
{
    BOOL was = hwndCapture != 0;
    PWND w = valid_wnd(hwndActive);
    hwndCapture = 0;
    hqInput = w ? w->hq : 0;
    /* a mouse move where the pointer is, so that the window under it
       sets the cursor at once (3.1, US22: after ReleaseCapture, with the
       pointer still, the window got WM_SETCURSOR and WM_NCMOUSEMOVE or
       WM_MOUSEMOVE at that point - over a sizing border the sizing arrow
       came up without a move; the message came after ReleaseCapture had
       returned) */
    if (was)
        pointer_changed(NULL);
}

/** @brief USER.236. */
HWND WINAPI GetCapture(void)
{
    return hwndCapture;
}

static BOOL focus_hooked;       /* WH_CBT has been called for it already */

/**
 * @brief Moves the focus, without an activation. @param h the window, 0 for none
 */
void set_focus(HWND h)
{
    HWND old = hwndFocus;
    if (h == old)
        return;
    /* WH_CBT (US30 cbt on 3.1: C9 new, old for every change, the
       focus taken away by a minimise too); nonzero: no change */
    if (!focus_hooked && cbt_hook(HCBT_SETFOCUS, (WPARAM)h, MAKELONG(old, 0)))
        return;
    focus_hooked = FALSE;
    if (hwndFocus != old)
        return;
    /* GetFocus answers the new window already inside WM_KILLFOCUS (US12
       on 3.1: A's WM_KILLFOCUS saw B, and 0 for SetFocus(NULL)) */
    hwndFocus = h;
    if (old && valid_wnd(old))
        send_message(old, WM_KILLFOCUS, h, 0);
    if (hwndFocus != h)     /* the old window moved it on (3.1, US61) */
        return;
    if (h && valid_wnd(h))
        send_message(h, WM_SETFOCUS, old, 0);
}

HWND hwndFocusPending;          /* SetFocus's window while it activates (dlg.c) */

/**
 * @brief Whether a window may take the focus.
 *
 * A disabled or minimised window, or one inside such a window, does not take
 * the focus: SetFocus answers 0 and nothing changes, no activation (US39 on
 * 3.1: dis, dchild, min). Microsoft Query calls SetFocus on its main window
 * while another task's MessageBox (its Cue Cards') has disabled it: w16
 * activated the main window again, the box took no keys, and closing Query
 * closed the Cue Cards under their own box (a divide fault).
 */
static BOOL can_focus(HWND h)
{
    PWND w;
    while (h && h != hwndDesktop) {
        w = valid_wnd(h);
        if (!w || (w->style & (WS_DISABLED | WS_MINIMIZE)))
            return FALSE;
        if (!(w->style & WS_CHILD))
            break;
        h = w->hwndParent;
    }
    return TRUE;
}

/** @brief set_focus without WH_CBT. */
static void set_focus_quiet(HWND h)
{
    focus_hooked = TRUE;
    set_focus(h);
    focus_hooked = FALSE;
}

/** @brief USER.22. @return the window that had the focus; 0 if h can't take
 *         it */
HWND WINAPI SetFocus(HWND h)
{
    HWND old = hwndFocus, top, pend;
    if (!h) {
        set_focus(0);
        return old;
    }
    if (!valid_wnd(h) || !can_focus(h))
        return 0;
    top = top_level(h);
    /* WH_CBT before the activation it brings (US30 cbt on 3.1, the
       window inactive: C9 b m, then C5 a, C9 a m from the activation,
       and the focus then goes to b with no more calls) */
    if (h != hwndFocus && cbt_hook(HCBT_SETFOCUS, (WPARAM)h, MAKELONG(old, 0)))
        return 0;
    if (!valid_wnd(h))
        return 0;
    if (top != hwndActive) {
        /* the window the focus is going to, while its top-level
           window is activated for it: a dialog keeps it rather than
           giving its first tab stop the focus (DefDlgProc's
           WM_ACTIVATE; US33 idf, Character Map's grid) */
        pend = hwndFocusPending;
        hwndFocusPending = h;
        activate_window(top, FALSE);
        hwndFocusPending = pend;
        /* the window that lost the focus gave it to another one
           meanwhile: that keeps it (3.1, US61) */
        if (hwndActive != top)
            return hwndFocus;
        /* the answer is the focus the activation left (US39 en on
           3.1: SetFocus of an inactive window, or of its child, with
           the focus in another window answered the activated window
           itself) */
        old = hwndFocus;
        /* the activation has given h the focus: it loses it to itself and
           gets it again (US64 on 3.1; not for the window that has the focus
           in the active window already). GitHub issue 2's program ignored
           the command after its box without these */
        if (old == h) {
            send_message(h, WM_KILLFOCUS, h, 0);
            if (hwndFocus == h && valid_wnd(h))
                send_message(h, WM_SETFOCUS, h, 0);
            return old;
        }
    }
    set_focus_quiet(h);
    return old;
}

/** @brief USER.23. */
HWND WINAPI GetFocus(void)
{
    return hwndFocus;
}

/** @brief USER.60. */
HWND WINAPI GetActiveWindow(void)
{
    return hwndActive;
}

/**
 * @brief Sends WM_ACTIVATEAPP to every top-level window of a queue, in Z order, the
 *        hidden and owned ones too (3.1, US43: B's main, disabled and hidden
 *        windows each got it; C's owned popup before C).
 * @param hq    the queue
 * @param on    TRUE as its program becomes the active one
 * @param other the other program's task
 */
static void activate_app(HQUEUE hq, BOOL on, HTASK other)
{
    HWND t, next;
    for (t = PW(hwndDesktop)->hwndChild; t; t = next) {
        PWND tw = valid_wnd(t);
        if (!tw)
            break;
        next = tw->hwndNext;
        if (tw->hq == hq && t != hwndSwitch)
            send_message(t, WM_ACTIVATEAPP, on, MAKELONG(other, 0));
        if (next && !valid_wnd(next))
            break;
    }
}

/* SetWindowPos's activation: the Z order is its (pos.c) */
BOOL activate_in_pos;
HWND hwndActivePrev;            /* the window active before this one (pos.c) */

/** @brief WM_ACTIVATE's flag for a window: whether it is an icon (3.1, US43:
 *         an icon activated got 0001h with 0020h, a popup minimised and so
 *         deactivated 0000h with 0020h). */
static WORD icon_flag(HWND h)
{
    return PW(h)->style & WS_MINIMIZE ? ACT_ICON : 0;
}

/** @brief Whether a window is there and active, after messages that may have
 *         changed that. */
static BOOL still_active(HWND h)
{
    return valid_wnd(h) && hwndActive == h;
}

/** @brief Asks WH_CBT about an activation (US30 cbt on 3.1: C5 with fMouse and
 *         the active window). @return FALSE for none, or if h has gone */
static BOOL may_activate(HWND h, HWND old, BOOL mouse)
{
    struct { BOOL fMouse; HWND hWndActive; } ca;
    if (!hook_set(WH_CBT))
        return TRUE;
    ca.fMouse = mouse;
    ca.hWndActive = old;
    return !cbt_hook(HCBT_ACTIVATE, (WPARAM)h, (LPARAM)(void __far *)&ca) && valid_wnd(h);
}

/** @brief Tells two queues' windows that the active program changes. @param
 *         oldhq the one that was, may be 0 @param newhq the one that is */
static void switch_app(HQUEUE oldhq, HQUEUE newhq)
{
    HTASK ot = oldhq ? q_of(oldhq)->task : 0, nt = newhq ? q_of(newhq)->task : 0;
    if (oldhq)
        activate_app(oldhq, FALSE, nt);
    activate_app(newhq, TRUE, ot);
}

/**
 * @brief Makes a window the active one.
 * @param h     a top-level window; 0 for none
 * @param mouse TRUE for a click
 */
void activate_window(HWND h, BOOL mouse)
{
    HWND old = hwndActive, o;
    HQUEUE oldhq = 0, newhq;
    BOOL in_pos = activate_in_pos;
    activate_in_pos = FALSE;
    if (h == old || (h && (!valid_wnd(h) || !may_activate(h, old, mouse))))
        return;
    if (valid_wnd(old)) {
        oldhq = PW(old)->hq;
        send_message(old, WM_NCACTIVATE, FALSE, MAKELONG(h, 0));   /* (who comes: 3.1, W32MG) */
        if (valid_wnd(old))
            send_message(old, WM_ACTIVATE, WA_INACTIVE, MAKELONG(h, icon_flag(old)));
        if (h && !valid_wnd(h))
            return;
    }
    /* (who comes back when this one goes: pos.c) */
    hwndActivePrev = valid_wnd(old) ? old : 0;
    hwndActive = h;
    if (!h) {
        if (oldhq)
            activate_app(oldhq, FALSE, 0);
        hqInput = 0;
        return;
    }
    hqInput = newhq = PW(h)->hq;
    /* the owner's last active popup (GetLastActivePopup) */
    for (o = h; valid_wnd(PW(o)->hwndOwner); o = PW(o)->hwndOwner)
        ;
    PW(o)->hwndLastActive = h;
    /* to the top before WM_ACTIVATEAPP (3.1, US43: the window's
       WM_WINDOWPOSCHANGING and -CHANGED after the old one's WM_ACTIVATE);
       SetWindowPos's own activation has done it */
    if (!in_pos)
        set_window_pos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);       /* (0003h: 3.1, US61) */
    if (oldhq != newhq)
        switch_app(oldhq, newhq);
    if (!still_active(h))
        return;
    /* a palette device: the window may realize its palette in the
       foreground now (SDK, WM_QUERYNEWPALETTE). UNVERIFIED: where in the
       activation 3.1 sends it, and whether it does on VGA too (not sent
       there, so VGA's message logs stay as observed) */
    if (palette_device()) {
        send_message(h, WM_QUERYNEWPALETTE, 0, 0);
        if (!still_active(h))
            return;
    }
    send_message(h, WM_NCACTIVATE, TRUE, 0);
    if (!valid_wnd(h))
        return;
    send_message(h, WM_ACTIVATE, mouse ? WA_CLICKACTIVE : WA_ACTIVE, MAKELONG(old, icon_flag(h)));
    /* the focus stays inside the active window or goes: an icon made
       active keeps none (DefWindowProc gives it the focus only when not
       minimised), and the keys go to the icon as WM_SYSKEYDOWN. It used
       to stay in the window before: with Program Manager minimised and
       Notepad's icon active, Alt+Esc went to Program Manager.
       An open window takes it itself, past WH_CBT (US30 cbt on 3.1,
       its SETFOCUS refused in the activation: the next SETFOCUS names
       the activated window as the old focus); an icon's goes without
       WH_CBT too (3.1, US43, an icon activated by Alt+Tab: the old focus
       got WM_KILLFOCUS with no HCBT_SETFOCUS) */
    if (still_active(h) && hwndFocus && hwndFocus != h && !IsChild(h, hwndFocus))
        set_focus_quiet((PW(h)->style & WS_MINIMIZE) ? 0 : h);
}

/**
 * @brief USER.59. @return the window that was active; 0 for a child window
 */
HWND WINAPI SetActiveWindow(HWND h)
{
    HWND old = hwndActive;
    PWND w = valid_wnd(h);
    if (w && (w->style & WS_CHILD))
        return 0;
    activate_window(h, FALSE);
    return old;
}

/* ---- turning events into messages ---- */

/** What GetMessage or PeekMessage asks for. */
typedef struct {
    HQUEUE hq;                  /* the reader's queue */
    HWND   hwnd;                /* only for this window and its children, or 0 */
    UINT   lo, hi;              /* only messages in this range; 0, 0 for any */
    BOOL   remove;
    BOOL   keys_left;           /* a key was passed over for the filter */
} WANT;

/** What came of an event. */
enum {
    EV_FOUND,                   /* a message */
    EV_NONE,                    /* no message: another task's event is first */
    EV_LEFT,                    /* left in the queue: the next one */
    EV_USED                     /* taken, without a message: from the head again */
};

/** @brief Whether SysErrorBox's box is up. */
static BOOL error_box_up(void)
{
    return hwndErrorBox && valid_wnd(hwndErrorBox);
}

/** @brief Whether a window is SysErrorBox's box or in it. */
static BOOL in_error_box(HWND h)
{
    return h == hwndErrorBox || IsChild(hwndErrorBox, h);
}

/** @brief The window keys go to, 0 for none. */
static HWND key_target(void)
{
    if (error_box_up())
        return hwndErrorBox;
    if (hwndFocus && valid_wnd(hwndFocus))
        return hwndFocus;
    return hwndActive;
}

/**
 * @brief The window that gets a mouse event: the one with the capture, else the
 *        topmost one under the pointer.
 *
 * One of the reading task's windows answering WM_NCHITTEST with HTTRANSPARENT
 * passes it to the window below (3.1 SDK, WM_NCHITTEST; observed: a group box
 * in front of the controls it frames - Control Panel's dialogs - takes no
 * clicks on 3.1). w16 used to give the event to the transparent window, which
 * dropped it: every control inside a group box was dead to the mouse.
 * @param hq the reading task's queue
 * @param pt the pointer, on the screen
 */
static HWND mouse_target(HQUEUE hq, POINT pt)
{
    PWND w;
    HWND h;
    /* a capture of another window while SysErrorBox's box is up (the
       program that faulted may have held it) does not keep the mouse
       from the box */
    if (hwndCapture && valid_wnd(hwndCapture) && (!error_box_up() || in_error_box(hwndCapture)))
        return hwndCapture;
    h = WindowFromPoint(pt);
    /* each step goes to a later sibling or out to a parent: it ends */
    while (h && h != hwndDesktop) {
        w = valid_wnd(h);
        if (!w || w->hq != hq ||
            (int)send_message(h, WM_NCHITTEST, 0, MAKELONG(pt.x, pt.y)) != HTTRANSPARENT)
            break;
        h = window_below(h, pt);
    }
    return h ? h : hwndDesktop;
}

/** @brief Whether a message is in the range asked for. */
static BOOL in_range(const WANT *q, UINT msg)
{
    return (!q->lo && !q->hi) || (msg >= q->lo && msg <= q->hi);
}

/** @brief Whether a window is one asked for. */
static BOOL for_window(const WANT *q, HWND h)
{
    return !q->hwnd || h == q->hwnd || IsChild(q->hwnd, h);
}

/** @brief Whether a mouse event may give a message in the range asked for: in
 *         a client area or outside, a press also as a double click. (Only a
 *         press: 2 was added to every event's message, and a program that
 *         asked for right presses alone had left releases thrown away.) */
static BOOL mouse_in_range(const WANT *q, UINT msg)
{
    if (in_range(q, msg) || in_range(q, msg + TO_NC))
        return TRUE;
    return is_press(msg) && (in_range(q, msg + TO_DBLCLK) || in_range(q, msg + TO_NC + TO_DBLCLK));
}

/**
 * @brief Takes an event from the system queue, closing the gap.
 * @param at its place, from the head
 * @param e  a copy of it
 * @return FALSE if it is not there any more: a nested reader may have taken it
 */
static BOOL consume(WORD at, const SYSEV *e)
{
    WORD f = irq_off(), i;
    SYSEV *q = &sysq[(sq_head + at) % NSYSQ];
    BOOL ok = at < sq_count && q->msg == e->msg && q->time == e->time &&
              q->lParam == e->lParam && q->wParam == e->wParam;
    if (ok) {
        for (i = at; i > 0; i--)        /* the ones before it move up one */
            sysq[(sq_head + i) % NSYSQ] = sysq[(sq_head + i - 1) % NSYSQ];
        sq_head = (sq_head + 1) % NSYSQ;
        sq_count--;
    }
    irq_restore(f);
    return ok;
}

/* ---- the mouse ---- */

/** @brief Makes a mouse message. @param msg the client area's @param hit the
 *         hit-test code @param m receives it */
static void mouse_msg(MSG __far *m, HWND h, UINT msg, int hit, const SYSEV *e, POINT pt)
{
    m->hwnd = h;
    m->time = e->time;
    m->pt = pt;
    if (hit != HTCLIENT) {
        m->message = msg + TO_NC;
        m->wParam = hit;
        m->lParam = e->lParam;
        return;
    }
    if (valid_wnd(h))
        ScreenToClient(h, &pt);
    m->message = msg;
    m->wParam = e->wParam;              /* the keys then (push_event) */
    m->lParam = MAKELONG(pt.x, pt.y);
}

/** @brief A press on a child: WM_PARENTNOTIFY up its parents (3.1 SDK; before
 *         WM_MOUSEACTIVATE, as File Manager's directory window and frame got
 *         it on 3.1 - it starts its drag from there). */
static void parent_notify(HWND h, UINT msg, POINT pt)
{
    HWND parent;
    PWND w;
    POINT p;
    while ((w = valid_wnd(h)) != 0 && (w->style & WS_CHILD) &&
           !(w->exstyle & WS_EX_NOPARENTNOTIFY) && w->hwndParent) {
        parent = w->hwndParent;
        p = pt;
        ScreenToClient(parent, &p);
        send_message(parent, WM_PARENTNOTIFY, msg, MAKELONG(p.x, p.y));
        h = parent;
    }
}

/** @brief Whether a window gets no mouse messages: it or its top-level window
 *         is disabled, or a system-modal window is up. */
static BOOL shut_out(HWND h)
{
    PWND w = valid_wnd(h), top;
    if (!w)
        return FALSE;
    top = valid_wnd(top_level(h));
    return (w->style & WS_DISABLED) || (top && (top->style & WS_DISABLED)) ||
           sysmodal_blocks(top_level(h));
}

/**
 * @brief Activates the window a press is in (not on a release).
 *
 * WM_MOUSEACTIVATE whenever the window clicked is not the active one - a child
 * of the active window included (3.1: File Manager's file list passed it up to
 * the directory window and the frame); activation only for another top-level
 * window.
 * @return FALSE if the press is not to come
 */
static BOOL press_activates(HWND h, UINT msg, int hit)
{
    HWND top = top_level(h);
    int r;
    if (!top || h == hwndActive || top == hwndDesktop)
        return TRUE;
    r = (int)send_message(h, WM_MOUSEACTIVATE, top, MAKELONG(hit, msg));
    if (top != hwndActive && r != MA_NOACTIVATE && r != MA_NOACTIVATEANDEAT)
        activate_window(top, TRUE);
    return r != MA_ACTIVATEANDEAT && r != MA_NOACTIVATEANDEAT;
}

/** @brief Whether a press is the second of a double click; if not, it is
 *         remembered as the first. */
static BOOL double_click(const SYSEV *e, HWND h, POINT pt, int hit)
{
    if (e->msg == lastclick_msg && h == lastclick_hwnd && e->time - lastclick_time <= dblclk_time &&
        iabs(pt.x - lastclick_pt.x) <= sysmet[SM_CXDOUBLECLK] / 2 &&
        iabs(pt.y - lastclick_pt.y) <= sysmet[SM_CYDOUBLECLK] / 2 &&
        valid_wnd(h) &&                 /* (gone after WM_SETCURSOR: USER audit, H6) */
        (hit != HTCLIENT || (((PCLS)PW(h)->cls)->style & CS_DBLCLKS))) {
        lastclick_msg = 0;
        return TRUE;
    }
    lastclick_msg = e->msg;
    lastclick_time = e->time;
    lastclick_pt = pt;
    lastclick_hwnd = h;
    return FALSE;
}

/** @brief The hit-test code of a mouse event. @param h the window that gets
 *         it */
static int hit_test(HWND h, const SYSEV *e)
{
    return hwndCapture ? HTCLIENT : (int)send_message(h, WM_NCHITTEST, 0, e->lParam);
}

/**
 * @brief Makes a message of a mouse event that has been taken from the queue:
 *        its window is asked and told what belongs to it first.
 * @param h the window that gets it
 * @return EV_FOUND, or EV_USED if there is no message
 */
static int mouse_taken(HWND h, const SYSEV *e, POINT pt, MSG __far *m)
{
    BOOL press = is_press(e->msg);
    UINT msg = e->msg;
    int hit = hit_test(h, e);
    if (!valid_wnd(h))
        hit = HTNOWHERE;
    if (press && hit == HTCLIENT) {
        parent_notify(h, msg, pt);
        if (!valid_wnd(h))
            return EV_USED;
    }
    /* a disabled window (one a modal dialog keeps from input)
       gets no mouse messages: the cursor is set, a press
       beeps (3.1 SDK). Program Manager under its Exit dialog
       took the second release of a double-click and came back
       in front of the dialog */
    if (shut_out(h)) {
        if (!menu_mode)
            send_message(h, WM_SETCURSOR, h, MAKELONG(HTERROR, msg));
        if (press)
            MessageBeep(0);
        return EV_USED;
    }
    /* WH_MOUSE: before the press activates anything (US30
       mouse on 3.1: M0 201 before WM_LBUTTONDOWN, nonzero throws
       the message away) */
    if (mouse_hook(HC_ACTION, hit != HTCLIENT ? msg + TO_NC : msg, pt, h, hit) || !valid_wnd(h))
        return EV_USED;
    if (press && !press_activates(h, msg, hit))
        return EV_USED;
    /* not while the mouse is captured (3.1 SDK, WM_SETCURSOR; 3.1:
       the arrow stayed while Notepad's scroll-bar thumb was
       dragged, where the capturing frame's class cursor, an
       I-beam, came up on w16) */
    if (valid_wnd(h) && !menu_mode && !hwndCapture) {
        send_message(h, WM_SETCURSOR, h, MAKELONG(hit, msg));
        hcurSetByMsg = hcurCurrent;
    }
    if (press && double_click(e, h, pt, hit))
        msg += TO_DBLCLK;
    mouse_msg(m, h, msg, hit, e, pt);
    return EV_FOUND;
}

/**
 * @brief Looks at a mouse event.
 * @param q  what is asked for
 * @param at the event's place, from the head
 * @param e  a copy of it
 * @param m  receives the message
 * @return EV_
 */
static int mouse_event(const WANT *q, WORD at, const SYSEV *e, MSG __far *m)
{
    UINT msg = e->msg;
    POINT pt;
    HWND h;
    PWND w;
    int hit;
    pt.x = LOWORD(e->lParam);
    pt.y = HIWORD(e->lParam);
    h = mouse_target(q->hq, pt);
    w = valid_wnd(h);
    /* SysErrorBox's box takes the mouse alone: an event anywhere
       else is thrown away here, whichever task reads it. It used
       to be left at the head for the task under the pointer; when
       that task was waiting on the one that faulted (a SendMessage
       to it, OLE), nothing took it and every key and click behind
       it stayed in the queue: the box, and the whole system, took
       no input while the pointer still moved */
    if (error_box_up() && !in_error_box(h)) {
        if (consume(at, e) && is_press(msg))
            MessageBeep(0);
        return EV_USED;
    }
    /* another task's window takes it from there; the desktop's
       (no queue: it belongs to no task) whoever reads first. A
       mouse event over the desktop used to stay at the head for
       ever, and with it all input behind it: the pointer moved,
       nothing else did */
    if (w && w->hq && w->hq != q->hq) {
        set_wakebit(w->hq, QS_MOUSE);
        return EV_NONE;
    }
    /* an event the caller's filter does not take stays where it
       is (it used to be thrown away: keys typed while a program
       peeked for mouse messages were lost) */
    if (!mouse_in_range(q, msg) || !for_window(q, h))
        return EV_LEFT;
    /* PM_NOREMOVE: the message it would be, the event left in
       place (it used to be taken: the idle check of a dialog's
       modal loop, a PeekMessage, ate keys and clicks) */
    if (!q->remove) {
        if (!w)
            return EV_LEFT;
        hit = hit_test(h, e);
        mouse_msg(m, h, msg, hit, e, pt);
        /* UNVERIFIED for the mouse (US30 saw it for keys) */
        mouse_hook(HC_NOREMOVE, m->message, pt, h, hit);
        return EV_FOUND;
    }
    /* consumed before anything is sent: a window procedure that
       reads messages meanwhile must not get the same event */
    if (!consume(at, e))
        return EV_USED;
    journal_record(e);
    /* GetKeyState's buttons as of this message, as the keys' are
       (3.1: GetKeyState(VK_LBUTTON) answers for the message being
       handled). Before, only the keyboard's messages updated it,
       and it said the button was up while it was held: w16's own
       menus lost a drag from the bar into a popup */
    note_button(qkeystate, msg);
    return w ? mouse_taken(h, e, pt, m) : EV_USED;
}

/* ---- the keyboard ---- */

/** @brief Notes GetKeyState's array, and the last key pressed, as of a key
 *         event taken from the system queue. */
static void key_taken(const SYSEV *e)
{
    BYTE vk = (BYTE)e->wParam;
    if (e->lParam & LP_UP)
        qkeystate[vk] &= ~KS_DOWN;
    else {
        lastkey = vk;
        if (!(qkeystate[vk] & KS_DOWN))
            qkeystate[vk] ^= KS_TOGGLE;
        qkeystate[vk] |= KS_DOWN;
    }
}

/** @brief Whether a key is down as of the last message. */
static BOOL key_down(int vk)
{
    return (qkeystate[vk] & KS_DOWN) != 0;
}

/** @brief Makes a key message. @param m receives it */
static void key_msg(MSG __far *m, HWND h, UINT msg, const SYSEV *e)
{
    m->hwnd = h;
    m->message = msg;
    m->wParam = e->wParam;
    m->lParam = e->lParam;
    m->time = e->time;
    m->pt = ptCursor;
}

/**
 * @brief The keys that are USER's own.
 *
 * Print Screen: a copy of the screen on the clipboard; KEYBOARD's BX (the
 * scan-code byte here) 1 the whole screen, 0 the active window (Alt+Print
 * Screen). Only the key-up is delivered (Windows 3.1's USER and KEYBOARD.DRV,
 * KB2 in boot-test case kbdsnap: 640 x 480, then 400 x 300; no WM_KEYDOWN or
 * WM_SYSKEYDOWN for VK_SNAPSHOT).
 *
 * Ctrl+Esc: the active window gets WM_SYSCOMMAND SC_TASKLIST, whatever has the
 * focus (3.1: from Character Map, a dialog, and from Notepad's text the Task
 * List came up - probe TM1; TM2's window got the SC_TASKLIST; the key itself is
 * not delivered here: UNVERIFIED whether 3.1 delivers it too).
 *
 * With nothing active (the active program ended and no window could take over)
 * Alt+Tab and Alt+Esc still switch, Ctrl+Esc still opens the Task List.
 * @param nobody TRUE if there is no window for the key at all
 * @return TRUE if it was one
 */
static BOOL system_key(const SYSEV *e, BOOL nobody)
{
    BYTE vk = (BYTE)e->wParam;
    if (!is_down(e->msg))
        return FALSE;
    if (vk == VK_SNAPSHOT) {
        clip_snapshot(((e->lParam >> 16) & 0xFF) == 0);
        return TRUE;
    }
    if (e->msg == WM_KEYDOWN && vk == VK_ESCAPE && key_down(VK_CONTROL) &&
        (nobody || !key_down(VK_MENU))) {
        if (hwndActive && valid_wnd(hwndActive))
            send_message(top_level(hwndActive), WM_SYSCOMMAND, SC_TASKLIST, 0);
        else
            start_taskman(0, 0);
        return TRUE;
    }
    if (e->msg == WM_SYSKEYDOWN && nobody && (vk == VK_TAB || vk == VK_ESCAPE)) {
        switch_window(0, FALSE);
        return TRUE;
    }
    return FALSE;
}

/**
 * @brief Looks at a key event (mouse_event's arguments).
 * @return EV_
 */
static int key_event(WANT *q, WORD at, const SYSEV *e, MSG __far *m)
{
    UINT msg = e->msg;
    HWND h;
    PWND w;
    BOOL eaten;
    /* a window's hot key (hotkey.c): taken here, whichever task
       reads and whatever it asked for, PM_NOREMOVE included, and
       before any hook: the active window is posted SC_HOTKEY (3.1,
       US60). Not when a key before this one was left in the queue:
       the shift keys as of this one are not known then */
    if (!q->keys_left && is_down(msg) && (h = hotkey_pressed((BYTE)e->wParam, qkeystate)) != 0) {
        if (consume(at, e)) {
            PostMessage(hwndActive, WM_SYSCOMMAND, SC_HOTKEY, MAKELONG(h, 0));
            key_taken(e);
            journal_record(e);
        }
        return EV_USED;
    }
    h = key_target();
    w = valid_wnd(h);
    if (w && w->hq && w->hq != q->hq) {
        set_wakebit(w->hq, QS_KEY);
        return EV_NONE;
    }
    if (!w)
        h = hwndActive;
    if (!in_range(q, msg) || !for_window(q, h)) {
        q->keys_left = TRUE;
        return EV_LEFT;
    }
    if (!q->remove) {
        key_msg(m, h, msg, e);
        /* WH_KEYBOARD at every look (US30 kbd on 3.1: K3 for each
           PM_NOREMOVE PeekMessage) */
        kbd_hook(HC_NOREMOVE, e->wParam, e->lParam);
        return EV_FOUND;
    }
    if (!consume(at, e))
        return EV_USED;
    journal_record(e);
    /* WH_KEYBOARD as the key is taken; nonzero: thrown away (US30
       kbd on 3.1). GetKeyState has it all the same (US60 on 3.1: Ctrl
       and Alt thrown away, B a window's Ctrl+Alt+B), and a key-down
       counts as the last key pressed */
    eaten = kbd_hook(HC_ACTION, e->wParam, e->lParam) != 0;
    key_taken(e);
    if (eaten || system_key(e, !w && !hwndActive))
        return EV_USED;
    if (!w) {
        h = hwndActive;
        if (!h)
            return EV_USED;
        if (msg == WM_KEYDOWN)
            msg = WM_SYSKEYDOWN;
        else if (msg == WM_KEYUP)
            msg = WM_SYSKEYUP;
    }
    key_msg(m, h, msg, e);
    return EV_FOUND;
}

/**
 * @brief Gets the event at a place of the system queue.
 * @param q  what is asked for
 * @param at the place, from the head
 * @param e  receives a copy
 * @return FALSE past the last
 */
static BOOL event_at(const WANT *q, WORD at, SYSEV *e)
{
    WORD f = irq_off();
    BOOL ok = at < sq_count;
    if (ok)
        *e = sysq[(sq_head + at) % NSYSQ];
    else {
        if (!sq_count)
            input_pending = 0;
        /* nothing for this queue: its input wake bits off, unless a
           filter passed over some (they stayed on for good, and
           GetQueueStatus said input was waiting: USER audit, H1) */
        if (!q->hwnd && !q->lo && !q->hi)
            q_of(q->hq)->wakebits &= ~(QS_MOUSE | QS_KEY);
    }
    irq_restore(f);
    return ok;
}

/**
 * @brief Makes a queue's next message from the system queue.
 * @param hq     the reader's queue
 * @param hf     only for this window and its children; 0 for any
 * @param lo, hi only messages in this range; 0, 0 for any
 * @param remove FALSE for PM_NOREMOVE
 * @param m      receives it
 * @return FALSE if there is none
 */
BOOL input_message(HQUEUE hq, HWND hf, UINT lo, UINT hi, BOOL remove, MSG __far *m)
{
    SYSEV e;
    WANT q;
    WORD at = 0;
    int got;
    q.hq = hq;
    q.hwnd = hf;
    q.lo = lo;
    q.hi = hi;
    q.remove = remove;
    q.keys_left = FALSE;
    while (event_at(&q, at, &e)) {
        got = is_mouse(e.msg) ? mouse_event(&q, at, &e, m) : key_event(&q, at, &e, m);
        if (got == EV_NONE)
            return FALSE;
        /* (a message that is not the one asked for after all is gone.
           UNVERIFIED: Windows keeps it for later) */
        if (got == EV_FOUND && !remove)
            return TRUE;
        if (got == EV_FOUND && in_range(&q, m->message) && for_window(&q, m->hwnd))
            return TRUE;
        at = got == EV_LEFT ? at + 1 : 0;
    }
    return FALSE;
}

/* ---- characters ---- */

/** @brief USER.113: WM_CHAR for WM_KEYDOWN, through the keyboard driver. */
BOOL WINAPI TranslateMessage(const MSG __far *m)
{
    BYTE ks[256];
    DWORD ch = 0;
    BOOL sys;
    int n;
    UINT cm;
    if (GP_BAD(m))                      /* a bad MSG: FALSE (3.1, US27) */
        return FALSE;
    /* the four key messages: TRUE whether a character comes of them or
       not (3.1, US54: Shift down and up TRUE; WM_CHAR and a mouse
       message FALSE) */
    if (m->message == WM_KEYUP || m->message == WM_SYSKEYUP)
        return TRUE;
    if (m->message != WM_KEYDOWN && m->message != WM_SYSKEYDOWN)
        return FALSE;
    GetKeyboardState(ks);
    n = KB_TOASCII(m->wParam, HIWORD(m->lParam), ks, &ch, 0);
    if (!n)
        return TRUE;
    /* a dead key: WM_DEADCHAR or WM_SYSDEADCHAR (3.1 SDK) */
    sys = m->message == WM_SYSKEYDOWN;
    if (n < 0) {
        n = -n;
        cm = sys ? WM_SYSDEADCHAR : WM_DEADCHAR;
    } else
        cm = sys ? WM_SYSCHAR : WM_CHAR;
    post_message(cur_hq(), m->hwnd, cm, (BYTE)ch, m->lParam);
    if (n > 1)
        post_message(cur_hq(), m->hwnd, cm, (BYTE)(ch >> 8), m->lParam);
    return TRUE;
}
