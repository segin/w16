/**
 * @file joy.c
 * @brief w16's MMSYSTEM.DLL: the joystick functions, over the joystick
 *        driver SYSTEM.INI [drivers] joystick= names.
 *
 * Observed with Windows 3.1's MMSYSTEM.DLL and a test joystick driver that
 * records what it is sent (tests/mmsystem/joyt.c, JOYT.DRV; the probe's
 * section y, tests/mmsystem/mmdev.c), and done the same here:
 * - At start-up the driver is opened once a joystick: OpenDriver with
 *   lParam2 0, then 1; then 801h on the first handle gives the number of
 *   joysticks, which joyGetNumDevs answers from then on (no further call).
 * - joyGetPos sends 901h with the caller's JOYINFO (a NULL one too);
 *   joyGetDevCaps 802h with the caller's buffer and size; each answers
 *   the driver's answer. A joystick number from the count on: 165
 *   (JOYERR_PARMS), for every function.
 * - The thresholds are MMSYSTEM's own, 0 at first.
 * - joySetCapture: a window that is not there (NULL too) 165; a second
 *   capture of a joystick 166 (JOYERR_NOCANDO); otherwise 802h (54 bytes)
 *   and 901h once, then a timer of the calling task (SetTimer with no
 *   window: WM_TIMER to the task, dispatched by its message loop) polls
 *   the joystick (901h) every period. Each poll posts to the window, for
 *   joystick 1 (joystick 2: each message one more): a button pressed
 *   MM_JOY1BUTTONDOWN (3B5h), let go MM_JOY1BUTTONUP (3B7h), wParam the
 *   changed buttons' bits times 100h and the buttons down, lParam y high
 *   and x low; then MM_JOY1MOVE (3A0h), wParam the buttons down, lParam
 *   y and x. joyReleaseCapture kills the timer, nothing sent.
 * - joySetCalibration sends 902h, lParam1 the six values (x base, x
 *   delta, y base, y delta, z base, z delta, as the six pointers give
 *   them) and lParam2 six more words, which are then copied back to the
 *   caller's six (the driver's old values); the driver's answer back.
 *   No WIN.INI key was written.
 * - Without a joystick driver: 0 joysticks, MMSYSERR_NODRIVER (6) from
 *   the others, joySetCapture's window checked first (MMP section y).
 * UNVERIFIED: MM_JOY1MOVE when only a button changed or with the
 *   position within the threshold, and the "changed only" flag (JOYT's
 *   position moved at every poll); MM_JOY1ZMOVE (3A2h: z beyond the
 *   threshold, here); a period outside the driver's range; joySetCalibration
 *   with a bad joystick.
 */
#include "mmsys.h"

#define JOYERR_NOCANDO      166
#define JDD_GETNUMDEVS      0x0801
#define JDD_GETDEVCAPS      0x0802
#define JDD_GETPOS          0x0901
#define JDD_SETCALIBRATION  0x0902
#define MM_JOY1MOVE         0x3A0
#define MM_JOY1ZMOVE        0x3A2
#define MM_JOY1BUTTONDOWN   0x3B5
#define MM_JOY1BUTTONUP     0x3B7

typedef struct {
    WORD x, y, z, buttons;
} JPOS;

static HDRVR hjoy[2];
static WORD njoy;                       /* from 801h at start-up */
static BOOL have_driver;
static WORD thr[2];
static struct {
    HWND hwnd;
    UINT timer;
    BOOL changed;
    JPOS last;
} cap[2];

/** @brief The joystick driver opened, once a joystick (core.c's load). */
void joy_load(void)
{
    hjoy[0] = OpenDriver("joystick", NULL, 0);
    if (!hjoy[0])
        return;
    have_driver = TRUE;
    hjoy[1] = OpenDriver("joystick", NULL, 1);
    njoy = (WORD)SendDriverMessage(hjoy[0], JDD_GETNUMDEVS, 0, 0);
    if (njoy > 2)
        njoy = 2;
}

/**
 * @brief A joystick number checked.
 * @param id it
 * @return 0, MMSYSERR_NODRIVER or JOYERR_PARMS
 */
static UINT check(WORD id)
{
    if (!have_driver)
        return MMSYSERR_NODRIVER;
    return id < njoy && hjoy[id] ? 0 : JOYERR_PARMS;
}

UINT MMAPI JOYGETNUMDEVS(void)
{
    return njoy;
}

UINT MMAPI JOYGETDEVCAPS(WORD id, DWORD caps, WORD size)
{
    UINT r = check(id);
    return r ? r : (UINT)SendDriverMessage(hjoy[id], JDD_GETDEVCAPS, caps, size);
}

UINT MMAPI JOYGETPOS(WORD id, DWORD info)
{
    UINT r = check(id);
    return r ? r : (UINT)SendDriverMessage(hjoy[id], JDD_GETPOS, info, 0);
}

UINT MMAPI JOYGETTHRESHOLD(WORD id, DWORD p)
{
    UINT r = check(id);
    if (r)
        return r;
    if (p)
        *(WORD FAR *)p = thr[id];
    return 0;
}

UINT MMAPI JOYSETTHRESHOLD(WORD id, WORD t)
{
    UINT r = check(id);
    if (!r)
        thr[id] = t;
    return r;
}

/** @brief How far apart two readings are on one axis. @param a @param b
 *  them @return the distance */
static WORD dist(WORD a, WORD b)
{
    return a > b ? a - b : b - a;
}

/**
 * @brief The capture timer (the capturing task's): each captured joystick
 *        whose timer it is read, and its messages posted.
 * @param hwnd NULL @param msg WM_TIMER @param id the timer @param t its time
 */
void CALLBACK __loadds __export joy_timer(HWND hwnd, UINT msg, UINT id, DWORD t)
{
    WORD k;
    (void)hwnd, (void)msg, (void)t;
    for (k = 0; k < 2; k++) {
        JPOS p;
        WORD down, up;
        if (!cap[k].hwnd || cap[k].timer != id)
            continue;
        if (SendDriverMessage(hjoy[k], JDD_GETPOS, (LPARAM)(JPOS FAR *)&p, 0))
            continue;
        down = p.buttons & ~cap[k].last.buttons;
        up = cap[k].last.buttons & ~p.buttons;
        if (down)
            PostMessage(cap[k].hwnd, MM_JOY1BUTTONDOWN + k, (down << 8) | p.buttons, MAKELONG(p.x, p.y));
        if (up)
            PostMessage(cap[k].hwnd, MM_JOY1BUTTONUP + k, (up << 8) | p.buttons, MAKELONG(p.x, p.y));
        if (!cap[k].changed || dist(p.x, cap[k].last.x) > thr[k] || dist(p.y, cap[k].last.y) > thr[k])
            PostMessage(cap[k].hwnd, MM_JOY1MOVE + k, p.buttons, MAKELONG(p.x, p.y));
        if (dist(p.z, cap[k].last.z) > thr[k])
            PostMessage(cap[k].hwnd, MM_JOY1ZMOVE + k, p.buttons, p.z);
        cap[k].last = p;
    }
}

UINT MMAPI JOYSETCAPTURE(WORD hwnd, WORD id, WORD period, WORD changed)
{
    BYTE caps[0x36];
    UINT r;
    if (!IsWindow((HWND)hwnd))
        return JOYERR_PARMS;            /* before the driver (3.1: MMP section y) */
    if ((r = check(id)) != 0)
        return r;
    if (cap[id].hwnd)
        return JOYERR_NOCANDO;
    SendDriverMessage(hjoy[id], JDD_GETDEVCAPS, (LPARAM)(LPVOID)caps, sizeof caps);
    if (SendDriverMessage(hjoy[id], JDD_GETPOS, (LPARAM)(JPOS FAR *)&cap[id].last, 0))
        return JOYERR_NOCANDO;          /* (UNVERIFIED) */
    /* the buttons counted from none down: a button down at this reading
       and up at the first poll gave no MM_JOY1BUTTONUP on 3.1 */
    cap[id].last.buttons = 0;
    cap[id].timer = SetTimer(NULL, 0, period, (TIMERPROC)joy_timer);
    if (!cap[id].timer)
        return JOYERR_NOCANDO;
    cap[id].hwnd = (HWND)hwnd;
    cap[id].changed = changed != 0;
    return 0;
}

UINT MMAPI JOYRELEASECAPTURE(WORD id)
{
    UINT r = check(id);
    if (r)
        return r;
    if (cap[id].hwnd) {
        KillTimer(NULL, cap[id].timer);
        cap[id].hwnd = NULL;
        cap[id].timer = 0;
    }
    return 0;
}

UINT MMAPI JOYSETCALIBRATION(WORD id, DWORD xb, DWORD xd, DWORD yb, DWORD yd, DWORD zb, DWORD zd)
{
    WORD nv[6], old[6];
    WORD FAR *p[6];
    UINT r = check(id);
    int i;
    if (r)
        return r;
    p[0] = (WORD FAR *)xb, p[1] = (WORD FAR *)xd, p[2] = (WORD FAR *)yb;
    p[3] = (WORD FAR *)yd, p[4] = (WORD FAR *)zb, p[5] = (WORD FAR *)zd;
    for (i = 0; i < 6; i++) {
        nv[i] = p[i] ? *p[i] : 0;
        old[i] = 0;
    }
    r = (UINT)SendDriverMessage(hjoy[id], JDD_SETCALIBRATION, (LPARAM)(LPVOID)nv, (LPARAM)(LPVOID)old);
    for (i = 0; i < 6; i++)
        if (p[i])
            *p[i] = old[i];
    return r;
}
