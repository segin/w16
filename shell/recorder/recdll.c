/**
 * @file recdll.c
 * @brief w16's RECORDER.DLL: the keyboard and the mouse recorded
 * (WH_JOURNALRECORD) and played back (WH_JOURNALPLAYBACK), and the macros'
 * shortcut keys (WH_KEYBOARD), for RECORDER.EXE (rec.h; ARCHITECTURE.md
 * 15.26). Hooks run in whatever task takes input: everything they need is
 * in this library's data and in shared blocks.
 */
#include "rec.h"

#define HOLDMAX         9900            /* ms input is held for RECORDER.EXE at most */
#define NMARK           sizeof(RECEVENT)
#define ISMOUSE(m)      ((m) >= WM_MOUSEFIRST && (m) <= WM_MOUSELAST)
#define ISDOWN(m)       ((m) == WM_LBUTTONDOWN || (m) == WM_RBUTTONDOWN || (m) == WM_MBUTTONDOWN)
#define ISUP(m)         ((m) == WM_LBUTTONUP || (m) == WM_RBUTTONUP || (m) == WM_MBUTTONUP)
#define KEYDOWN(m)      ((m) == WM_KEYDOWN || (m) == WM_SYSKEYDOWN)
#ifndef HC_SYSMODALON
#define HC_SYSMODALON   4
#define HC_SYSMODALOFF  5
#endif

extern HINSTANCE hinst;                 /* entry.asm */
static HWND hrec;                       /* RECORDER.EXE's window */
static HHOOK hkey, hjr, hjp;
static BOOL breaks = TRUE, keyson = TRUE;
static DWORD eating;                    /* keys are swallowed until then: after Ctrl+Break */

static struct { BYTE key, id; WORD flags; } hot[256];
static int nhot;

static int len(LPCSTR s) { int n = 0; while (s[n]) n++; return n; }
static BOOL same(LPCSTR a, LPCSTR b) { return lstrcmpi(a, b) == 0; }

/** @brief The window that stands for a control: its top-level one. */
static HWND top(HWND h)
{
    HWND p;
    while (h && (GetWindowLong(h, GWL_STYLE) & WS_CHILD) && (p = GetParent(h)) != NULL)
        h = p;
    return h;
}
void FAR PASCAL __loadds WindowId(HWND h, LPSTR to)
{
    char path[144], cls[64];
    LPSTR p, q;
    to[0] = 0;
    if (!h || h == GetDesktopWindow()) {
        lstrcpy(to, "\r");
        return;
    }
    path[0] = cls[0] = 0;
    GetModuleFileName((HINSTANCE)GetWindowWord(h, GWW_HINSTANCE), path, sizeof path);
    GetClassName(h, cls, sizeof cls);
    for (p = q = path; *p; p++)
        if (*p == '\\' || *p == ':')
            q = p + 1;
    for (p = q; *p && *p != '.'; p++) ;
    *p = 0;
    lstrcpy(to, q);
    lstrcat(to, "!");
    lstrcat(to, cls);
}
/** @brief Is it a menu, a list that dropped down, a box's own popup: does
 *         it belong to that window? */
static BOOL belongs(HWND h, HWND to)
{
    char cls[16];
    HWND o;
    if (h == to)
        return TRUE;
    GetClassName(h, cls, sizeof cls);
    if (!lstrcmp(cls, "#32768") || !lstrcmp(cls, "ComboLBox"))
        return GetWindowTask(h) == GetWindowTask(to) || !lstrcmp(cls, "#32768");
    for (o = GetWindow(h, GW_OWNER); o; o = GetWindow(o, GW_OWNER))
        if (o == to)
            return TRUE;
    return FALSE;
}

/* ---- recording ---- */

static HGLOBAL rmem, rnames;            /* the events; the windows' names */
static WORD rcount, rroom, rflags, namesize, nameroom;
static int rmouse, rbuttons;
static BOOL recording, rstarted, rheld[3];
static DWORD rlast;

/** @brief The names' block has this one, anew if need be. @return its offset, FFFFh: no memory */
static WORD name_of(HWND h)
{
    char id[210];
    LPSTR p;
    WORD at = 0;
    int n;
    WindowId(h, id);
    n = len(id) + 1;
    p = GlobalLock(rnames);
    while (at < namesize && lstrcmp(p + at, id))
        at += len(p + at) + 1;
    GlobalUnlock(rnames);
    if (at < namesize)
        return at;
    if (namesize + n > nameroom) {
        HGLOBAL g = nameroom > 14000 ? NULL : GlobalReAlloc(rnames, nameroom + 1024, GMEM_MOVEABLE);
        if (!g)
            return 0xFFFF;
        rnames = g;
        nameroom += 1024;
    }
    p = GlobalLock(rnames);
    lstrcpy(p + namesize, id);
    GlobalUnlock(rnames);
    at = namesize;
    namesize += n;
    return at;
}
/** @brief Recording pauses; RECORDER.EXE asks what to do. */
static void rec_break(WORD why)
{
    SuspendRecord(TRUE);
    PostMessage(hrec, why == E_NOMEMORY ? WM_RECFAILED : WM_RECBREAK, why, 0L);
}
/** @brief Where an event goes: the active window, or another program's
 *         under the mouse; NULL: Recorder's own */
static HWND target_of(EVENTMSG FAR *e)
{
    HWND a = GetActiveWindow(), h = NULL;
    if (ISMOUSE(e->message)) {
        POINT pt;
        h = GetCapture();
        if (!h) {
            pt.x = (int)e->paramL; pt.y = (int)e->paramH;
            h = WindowFromPoint(pt);
        }
        h = top(h);
        if (h && a && belongs(h, a))
            h = a;
    }
    if (!h)
        h = a;
    return h && GetWindowTask(h) == GetWindowTask(hrec) ? NULL : h ? h : GetDesktopWindow();
}
static void record(EVENTMSG FAR *e)
{
    RECEVENT FAR *p;
    HWND h;
    RECT rc;
    WORD at, k = LOBYTE(e->paramL);
    BOOL mouse = ISMOUSE(e->message);
    int i = k == VK_SHIFT ? 0 : k == VK_CONTROL ? 1 : k == VK_MENU ? 2 : -1;
    if (mouse) {
        if (rmouse == MOUSE_NONE || e->message == WM_MOUSEMOVE && rmouse == MOUSE_CLICKS && !rbuttons)
            return;
    }
    if (!rstarted && !ISDOWN(e->message) && !KEYDOWN(e->message))
        return;                         /* (the end of what started it) */
    h = target_of(e);
    if (!h)
        return;
    if (ISDOWN(e->message)) rbuttons++;
    if (ISUP(e->message)) {
        if (!rbuttons)
            return;
        rbuttons--;
    }
    if (!mouse && i >= 0) {             /* (held down, they repeat) */
        if (KEYDOWN(e->message) && rheld[i])
            return;
        rheld[i] = KEYDOWN(e->message);
    }
    if ((at = name_of(h)) == 0xFFFF) {
        rec_break(E_NOMEMORY);
        return;
    }
    if (rcount >= rroom) {
        HGLOBAL g = GlobalReAlloc(rmem, (DWORD)(rroom + 50) * NMARK, GMEM_MOVEABLE);
        if (!g) {
            rec_break(E_NOMEMORY);
            return;
        }
        rmem = g;
        rroom += 50;
    }
    p = (RECEVENT FAR *)GlobalLock(rmem) + rcount;
    p->msg = e->message;
    p->lo = e->paramL;
    p->hi = e->paramH;
    if (mouse && rflags & MF_WINDOW) {
        GetWindowRect(h, &rc);
        p->lo -= rc.left;
        p->hi -= rc.top;
    }
    p->time = !rstarted || (LONG)(e->time - rlast) < 0 ? 0 :
        e->time - rlast > 65000uL * TICK ? 65000u : (WORD)((e->time - rlast + TICK / 2) / TICK);
    p->win = at;
    GlobalUnlock(rmem);
    rlast = e->time;
    rstarted = TRUE;
    rcount++;
    if (rcount >= MAXEVENTS / NMARK)
        rec_break(E_TOOLONG);
}
LRESULT FAR PASCAL __loadds JRHook(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_SYSMODALON && recording)
        rec_break(E_RECMODAL);
    else if (code == HC_ACTION && recording)
        record((EVENTMSG FAR *)lp);
    return CallNextHookEx(hjr, code, wp, lp);
}
void FAR PASCAL __loadds SuspendRecord(BOOL on)
{
    if (on) {
        if (hjr)
            UnhookWindowsHookEx(hjr);
        hjr = NULL;
        recording = FALSE;
    } else if (rmem) {
        rbuttons = 0;
        rheld[0] = rheld[1] = rheld[2] = FALSE;
        rlast = GetTickCount();
        rstarted = FALSE;
        recording = TRUE;
        hjr = SetWindowsHookEx(WH_JOURNALRECORD, (HOOKPROC)JRHook, hinst, NULL);
    }
}
/** @param h a movable, shared block; it is the library's until StopRecord */
void FAR PASCAL __loadds StartRecord(HGLOBAL h, int mouse, WORD flags)
{
    rmem = h;
    rroom = (WORD)(GlobalSize(h) / NMARK);
    rcount = 1;
    rmouse = mouse;
    rflags = flags & ~(MF_CAPS | MF_NUM | MF_SCROLL);
    if (GetKeyState(VK_CAPITAL) & 1) rflags |= MF_CAPS;
    if (GetKeyState(VK_NUMLOCK) & 1) rflags |= MF_NUM;
    if (GetKeyState(VK_SCROLL) & 1) rflags |= MF_SCROLL;
    nameroom = 1024;
    namesize = 0;
    rnames = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE | GMEM_ZEROINIT, nameroom);
    if (!rnames) {
        PostMessage(hrec, WM_RECFAILED, E_NOMEMORY, 0L);
        return;
    }
    SuspendRecord(FALSE);
}

/** @brief Events from..to-1 out; their time goes to the one after them. */
static void cut(RECEVENT FAR *e, WORD from, WORD to)
{
    DWORD t = 0;
    WORD i;
    for (i = from; i < to; i++)
        t += e[i].time;
    if (to < rcount) {
        t += e[to].time;
        e[to].time = t > 65000u ? 65000u : (WORD)t;
    }
    for (i = to; i < rcount; i++)
        e[i - (to - from)] = e[i];
    rcount -= to - from;
}
static BOOL key_is(RECEVENT FAR *e, BYTE k) { return !ISMOUSE(e->msg) && LOBYTE(e->lo) == k; }
/** @brief What was only the way out of the recording, and switching between
 *         windows: that is "its window to the top" with the next event. */
static void tidy(RECEVENT FAR *e)
{
    WORD i, j, k;
    BYTE v, tab;
    while (rcount > 1) {
        k = rcount - 1;
        v = LOBYTE(e[k].lo);
        if (e[k].msg != WM_MOUSEMOVE && (ISMOUSE(e[k].msg) || v != VK_MENU && v != VK_TAB && v != VK_ESCAPE && v != VK_CONTROL && v != VK_SHIFT && v != VK_CANCEL))
            break;
        /* (keys that belong to one before them stay: Esc in a dialog box is
           let go without Alt) */
        if (e[k].msg != WM_MOUSEMOVE && (v == VK_TAB || v == VK_ESCAPE)) {
            for (j = k; j > 1 && !key_is(e + j - 1, VK_MENU); j--) ;
            if (j <= 1 || !KEYDOWN(e[j - 1].msg))
                break;
        } else if (e[k].msg != WM_MOUSEMOVE && !KEYDOWN(e[k].msg)) {
            /* a shift key let go: is there only itself since it went down? */
            for (j = k; j > 1 && !(key_is(e + j - 1, v) && KEYDOWN(e[j - 1].msg)); j--) ;
            if (j > 1) {
                for (i = j; i < k; i++)
                    if (ISMOUSE(e[i].msg) ? e[i].msg != WM_MOUSEMOVE : LOBYTE(e[i].lo) != VK_TAB && LOBYTE(e[i].lo) != VK_ESCAPE)
                        break;
                if (i < k)
                    break;              /* (a real one: Ctrl+C) */
                rcount = j - 1;
                continue;
            }
        }
        rcount--;
    }
    if (rmouse != MOUSE_ALL)
        for (i = 1; i < rcount; i++) {
            if (!key_is(e + i, VK_MENU) || !KEYDOWN(e[i].msg))
                continue;
            tab = 0;
            for (j = i + 1; j < rcount && !ISMOUSE(e[j].msg); j++) {
                v = LOBYTE(e[j].lo);
                if (v == VK_TAB || v == VK_ESCAPE) tab |= v == VK_TAB ? 2 : 1;
                else if (v == VK_MENU && !KEYDOWN(e[j].msg)) break;
                else if (v != VK_SHIFT && v != VK_MENU) { tab = 0; break; }
            }
            if (!tab || j >= rcount || !key_is(e + j, VK_MENU))
                continue;
            cut(e, i, j + 1);
            if (i < rcount)
                e[i].msg |= EVF_ACTIVATE | (tab & 2 ? EVF_RESTORE : 0);
            i--;
        }
    if (rcount > 1)
        e[1].time = 0;
}
int FAR PASCAL __loadds StopRecord(RECORDED FAR *r, BOOL keep)
{
    RECEVENT FAR *e;
    LPSTR n, to;
    WORD i, size = 0;
    int error = 0;
    HGLOBAL g;
    SuspendRecord(TRUE);
    if (!rmem)
        return E_NOMEMORY;
    if (keep && rnames) {
        e = (RECEVENT FAR *)GlobalLock(rmem);
        tidy(e);
        size = rcount * NMARK;
        if (rcount > 1 && !ISMOUSE(e[rcount - 1].msg & 0x3FFF) && KEYDOWN(e[rcount - 1].msg & 0x3FFF))
            size += NMARK;              /* (a key that was not let go) */
        GlobalUnlock(rmem);
        if (rcount < 2)
            error = 1006;
        else if ((g = GlobalReAlloc(rmem, (DWORD)size + namesize, GMEM_MOVEABLE)) == NULL)
            error = E_NOMEMORY;
        else {
            rmem = g;
            e = (RECEVENT FAR *)GlobalLock(rmem);
            if (size > rcount * NMARK) {
                e[rcount] = e[rcount - 1];
                e[rcount].msg = (e[rcount].msg & 0x3FFF) + 1;   /* (WM_KEYUP, WM_SYSKEYUP) */
                e[rcount].time = 0;
                rcount++;
            }
            e[0].msg = rflags;
            e[0].lo = rcount;
            e[0].hi = e[0].time = e[0].win = 0;
            r->cx = r->cy = 0;
            for (i = 1; i < rcount; i++) {
                e[i].win += size;
                if (ISMOUSE(e[i].msg & 0x3FFF)) {
                    r->cx = GetSystemMetrics(SM_CXSCREEN);
                    r->cy = GetSystemMetrics(SM_CYSCREEN);
                }
            }
            n = GlobalLock(rnames);
            to = (LPSTR)e + size;
            for (i = 0; i < namesize; i++)
                to[i] = n[i];
            GlobalUnlock(rnames);
            GlobalUnlock(rmem);
            r->h = rmem;
            r->cb = size + namesize;
            r->flags = rflags;
        }
    }
    if (rnames)
        GlobalFree(rnames);
    if (!keep || error)
        GlobalFree(rmem);
    rmem = rnames = NULL;
    return error;
}

/* ---- playing ---- */

#define DEPTH 5
static struct play {
    HGLOBAL h;
    RECEVENT FAR *e;                    /* (locked) */
    WORD i;                             /* the next one */
    BYTE id;
} plays[DEPTH];
static int nplay;
static BOOL prepared, dummy, ending;    /* ev is ready; the hook gave a move that means nothing; only keys are let go yet */
static EVENTMSG ev;
static DWORD due, lastdown, sinced, lasttime, hold;     /* hold: until then nothing is played */
static HWND pbwin;                      /* RECORDER.EXE's answer */
static BOOL asked, answered;
static BYTE before[256], down[256];
static int waited;

static void unhook(void)
{
    if (hjp)
        UnhookWindowsHookEx(hjp);
    hjp = NULL;
}
static void hook(void)
{
    if (!hjp)
        hjp = SetWindowsHookEx(WH_JOURNALPLAYBACK, (HOOKPROC)JPHook, hinst, NULL);
}
/** @brief The lock keys as a macro's flags have them; no key is down (the
 *         shortcut key is still). */
static void locks(WORD flags)
{
    BYTE k[256];
    int i;
    GetKeyboardState(k);
    for (i = 0; i < 256; i++)
        k[i] &= 1;
    k[VK_CAPITAL] = (BYTE)(flags & MF_CAPS ? 1 : 0);
    k[VK_NUMLOCK] = (BYTE)(flags & MF_NUM ? 1 : 0);
    k[VK_SCROLL] = (BYTE)(flags & MF_SCROLL ? 1 : 0);
    SetKeyboardState(k);
}
/** @brief The lock keys as they were, the others as they are by now. */
static void restore_keys(void)
{
    BYTE k[256];
    int i;
    GetKeyboardState(k);
    for (i = 0; i < 256; i++)
        k[i] &= 1;
    k[VK_CAPITAL] = before[VK_CAPITAL] & 1;
    k[VK_NUMLOCK] = before[VK_NUMLOCK] & 1;
    k[VK_SCROLL] = before[VK_SCROLL] & 1;
    for (i = VK_SHIFT; i <= VK_MENU; i++)
        if (GetAsyncKeyState(i) < 0)
            k[i] |= 0x80;
    SetKeyboardState(k);
}
int FAR PASCAL __loadds StartPlayback(HGLOBAL h, BYTE id)
{
    struct play *p;
    int i;
    for (i = 0; i < nplay; i++)
        if (plays[i].id == id)
            return E_NESTED;
    if (nplay == DEPTH)
        return E_TOODEEP;
    p = &plays[nplay];
    p->h = h;
    p->e = (RECEVENT FAR *)GlobalLock(h);
    if (!p->e)
        return E_NOMEMORY;
    p->i = 1;
    p->id = id;
    if (!nplay) {
        GetKeyboardState(before);
        for (i = 0; i < 256; i++)
            down[i] = 0;
        ending = FALSE;
        lastdown = 0;
    }
    nplay++;
    prepared = dummy = asked = answered = FALSE;
    lasttime = GetTickCount();
    hold = 0;
    locks(p->e[0].msg);
    hook();
    return 0;
}
/** @brief The last macro begun is over. */
static void pop(void)
{
    GlobalUnlock(plays[--nplay].h);
    prepared = dummy = asked = answered = FALSE;
    if (!nplay) {
        unhook();
        hold = 0;
        restore_keys();
    } else {
        lasttime = GetTickCount();
        locks(plays[nplay - 1].e[0].msg);
    }
}
/** @param all every macro that plays, not only the last one begun */
void FAR PASCAL __loadds StopPlayback(BOOL all, BOOL byuser)
{
    if (byuser)
        PostMessage(hrec, WM_PLAYSTOPPED, 0, 0L);
    if (!nplay)
        return;
    if (all)
        while (nplay > 1)
            pop();
    pop();
}
/** @brief Something is wrong: what is held down is let go, then the end. */
static void play_error(int error)
{
    struct play *p = &plays[nplay - 1];
    if (error)
        PostMessage(hrec, WM_PLAYERROR, error, MAKELONG(p->i * NMARK, p->id));
    prepared = dummy = FALSE;
    ending = TRUE;
}
/** @brief The next key or button to let go into ev. @return FALSE: none */
static BOOL release(void)
{
    int k;
    POINT pt;
    for (k = 1; k < 256 && !down[k]; k++) ;
    if (k == 256)
        return FALSE;
    if (k == VK_LBUTTON || k == VK_RBUTTON || k == VK_MBUTTON) {
        GetCursorPos(&pt);
        ev.message = k == VK_LBUTTON ? WM_LBUTTONUP : k == VK_RBUTTON ? WM_RBUTTONUP : WM_MBUTTONUP;
        ev.paramL = pt.x; ev.paramH = pt.y;
    } else {
        ev.message = WM_KEYUP;
        ev.paramL = (WORD)k | (WORD)MapVirtualKey(k, 0) << 8; ev.paramH = 1;
    }
    down[k] = 0;
    return TRUE;
}
/** @brief The window of an event, if it can be had now. @return 1 yes, 0
 *         not yet, -1 an error was told */
static int find(RECEVENT FAR *e, WORD flags, HWND *to)
{
    char id[210];
    HWND a = GetActiveWindow();
    LPCSTR want = (LPCSTR)plays[nplay - 1].e + e->win;
    *to = a;
    if (!(flags & MF_SAMEAPP) && !(e->msg & EVF_ACTIVATE))
        return 1;
    if (a) {
        WindowId(a, id);
        if (same(id, want))
            return 1;
    }
    if (answered) {
        answered = asked = FALSE;
        *to = pbwin;
        if (pbwin && IsWindow(pbwin))
            return 1;
        play_error(E_NOWINDOW);
        return -1;
    }
    if (!asked) {
        asked = TRUE;
        hold = GetTickCount() + (e->time * (DWORD)TICK > HOLDMAX ? e->time * (DWORD)TICK : HOLDMAX);
        PostMessage(hrec, WM_WANTWINDOW, e->msg & EVF_RESTORE ? 2 : 1, MAKELONG((WORD)((LPSTR)e - (LPSTR)plays[nplay - 1].e), plays[nplay - 1].h));
    } else if ((LONG)(GetTickCount() - hold) >= 0) {
        asked = FALSE;
        play_error(E_NOWINDOW);
        return -1;
    }
    return 0;
}
/** @brief The next event into ev. @return 1 ready, 0 not yet, -1 the end */
static int prepare(void)
{
    struct play *p;
    RECEVENT FAR *e;
    HWND h, u;
    RECT rc;
    POINT pt;
    WORD flags;
    DWORD now = GetTickCount(), dbl = GetDoubleClickTime() + TICK;
    int r;
    if (ending)
        return release() ? (due = now, 1) : -1;
    if (hold && !asked)                 /* (a shortcut key: RECORDER.EXE starts a macro) */
        return (LONG)(now - hold) < 0 ? 0 : (hold = 0);
    p = &plays[nplay - 1];
    e = p->e + p->i;
    flags = p->e[0].msg;
    if ((r = find(e, flags, &h)) != 1)
        return r;
    hold = 0;
    asked = FALSE;
    ev.message = e->msg & 0x3FFF;
    ev.paramL = e->lo;
    ev.paramH = e->hi;
    due = flags & MF_TIMED ? lasttime + e->time * (DWORD)TICK : now;
    sinced += e->time * (DWORD)TICK;
    if (ISMOUSE(ev.message)) {
        if (flags & MF_WINDOW && h) {
            if (!IsWindowVisible(h) || IsIconic(h)) {
                if (++waited < 20) {
                    sinced -= e->time * (DWORD)TICK;
                    return 0;
                }
                play_error(E_NOPOINT);
                return -1;
            }
            GetWindowRect(h, &rc);
            ev.paramL += rc.left;
            ev.paramH += rc.top;
        }
        waited = 0;
        pt.x = (int)ev.paramL; pt.y = (int)ev.paramH;
        if (pt.x < 0 || pt.y < 0 || pt.x >= GetSystemMetrics(SM_CXSCREEN) || pt.y >= GetSystemMetrics(SM_CYSCREEN)) {
            play_error(E_OFFSCREEN);
            return -1;
        }
        if (ISDOWN(ev.message)) {
            if (flags & MF_SAMEAPP && h && !GetCapture()) {
                u = top(WindowFromPoint(pt));
                if (u && u != h && !belongs(u, h) && GetWindowTask(u) != GetWindowTask(h)) {
                    play_error(E_COVERED);
                    return -1;
                }
            }
            /* two clicks that were none together stay two when it is fast */
            if (!(flags & MF_TIMED) && lastdown && sinced > dbl && now - lastdown < dbl)
                due = lastdown + dbl;
            sinced = 0;
        }
    }
    return 1;
}
LRESULT FAR PASCAL __loadds JPHook(int code, WPARAM wp, LPARAM lp)
{
    EVENTMSG FAR *m = (EVENTMSG FAR *)lp;
    POINT pt;
    DWORD now;
    int r;
    if (code == HC_SYSMODALON && nplay)
        play_error(E_PLAYMODAL);
    if (code == HC_GETNEXT) {
        if (!prepared) {
            r = nplay ? prepare() : hold && (LONG)(GetTickCount() - hold) < 0 ? 0 : -1;
            if (r < 0 && nplay && ending)
                r = prepare();          /* (an error just now) */
            if (r < 0) {
                ending = FALSE;
                if (nplay) StopPlayback(TRUE, FALSE);
                else { hold = 0; unhook(); }
            }
            prepared = r == 1;
            dummy = r != 1;
        }
        if (dummy) {
            GetCursorPos(&pt);
            m->message = WM_MOUSEMOVE;
            m->paramL = pt.x; m->paramH = pt.y;
            m->time = GetTickCount();
            return hjp ? TICK : 0;
        }
        *m = ev;
        now = GetTickCount();
        m->time = now;
        return (LONG)(due - now) > 0 ? (LRESULT)(due - now) : 0;
    }
    if (code == HC_SKIP) {
        if (dummy)
            dummy = FALSE;
        else if (prepared && nplay) {
            struct play *p = &plays[nplay - 1];
            prepared = FALSE;
            lasttime = GetTickCount();
            if (ISDOWN(ev.message)) {
                lastdown = lasttime;
                down[ev.message == WM_LBUTTONDOWN ? VK_LBUTTON : ev.message == WM_RBUTTONDOWN ? VK_RBUTTON : VK_MBUTTON] = 1;
            } else if (ISUP(ev.message))
                down[ev.message == WM_LBUTTONUP ? VK_LBUTTON : ev.message == WM_RBUTTONUP ? VK_RBUTTON : VK_MBUTTON] = 0;
            else if (!ISMOUSE(ev.message))
                down[LOBYTE(ev.paramL)] = (BYTE)KEYDOWN(ev.message);
            if (!ending && ++p->i >= p->e[0].lo) {
                if (p->e[0].msg & MF_LOOP)
                    p->i = 1;
                else {
                    PostMessage(hrec, WM_PLAYDONE, p->id, 0L);
                    pop();
                }
            }
        }
        return 0;
    }
    return CallNextHookEx(hjp, code, wp, lp);
}
/** @brief Input is held until RECORDER.EXE has done its part. */
void FAR PASCAL __loadds Wait(BOOL on)
{
    if (on) {
        hold = GetTickCount() + HOLDMAX;
        hook();
    } else {
        hold = 0;
        if (!nplay)
            unhook();
    }
}
void FAR PASCAL __loadds SetPBWindow(HWND h)
{
    pbwin = h;
    answered = TRUE;
}

/* ---- shortcut keys and Ctrl+Break ---- */

LRESULT FAR PASCAL __loadds KHook(int code, WPARAM wp, LPARAM lp)
{
    WORD f;
    int i;
    if (code != HC_ACTION && code != HC_NOREMOVE)
        return CallNextHookEx(hkey, code, wp, lp);
    if (eating) {
        if ((LONG)(GetTickCount() - eating) >= 0 || wp == VK_CANCEL && HIWORD(lp) & 0x8000)
            eating = 0;
        return 1;
    }
    if (wp == VK_CANCEL && breaks && !(HIWORD(lp) & 0x8000) && (recording || nplay)) {
        eating = GetTickCount() + 2000;
        if (recording)
            rec_break(0);
        else {
            PostMessage(hrec, WM_PLAYSTOPPED, 0, 0L);
            play_error(0);
        }
        return 1;
    }
    if (!(HIWORD(lp) & 0xC000) && keyson && !recording && !hold && !ending
        && (!nplay || plays[nplay - 1].e[0].msg & MF_NEST)) {
        f = (GetKeyState(VK_SHIFT) < 0 ? MF_SHIFT_ : 0) | (GetKeyState(VK_CONTROL) < 0 ? MF_CTRL_ : 0) | (GetKeyState(VK_MENU) < 0 ? MF_ALT_ : 0);
        for (i = 0; i < nhot; i++)
            if (hot[i].key == (BYTE)wp && hot[i].flags == f) {
                if (code == HC_ACTION) {
                    Wait(TRUE);
                    PostMessage(hrec, WM_PLAYKEY, 0, MAKELONG(wp, f));
                }
                return 1;
            }
    }
    return CallNextHookEx(hkey, code, wp, lp);
}
/** @brief With Ctrl down Num Lock comes as Pause. */
static BYTE keyof(BYTE key, WORD flags) { return key == VK_NUMLOCK && flags & MF_CTRL_ ? VK_PAUSE : key; }
BOOL FAR PASCAL __loadds AddHotKey(BYTE key, WORD flags, BYTE id)
{
    if (nhot == sizeof hot / sizeof hot[0])
        return FALSE;
    hot[nhot].key = keyof(key, flags);
    hot[nhot].flags = flags & MF_KEYS_;
    hot[nhot++].id = id;
    return TRUE;
}
/** @brief 0, 0: all of them */
BOOL FAR PASCAL __loadds DelHotKey(BYTE key, WORD flags)
{
    int i;
    if (!key && !flags) {
        nhot = 0;
        return TRUE;
    }
    key = keyof(key, flags);
    for (i = 0; i < nhot; i++)
        if (hot[i].key == key && hot[i].flags == (flags & MF_KEYS_)) {
            hot[i] = hot[--nhot];
            return TRUE;
        }
    return FALSE;
}
void FAR PASCAL __loadds EnaHotKeys(BOOL on) { keyson = on; }
void FAR PASCAL __loadds EnableBreak(BOOL on) { breaks = on; }
WORD FAR PASCAL __loadds InitRDLL(HWND h, BOOL pmode)
{
    (void)pmode;
    hrec = h;
    if (!hkey)
        hkey = SetWindowsHookEx(WH_KEYBOARD, (HOOKPROC)KHook, hinst, NULL);
    return DLLVERSION;
}
void FAR PASCAL __loadds CloseRDLL(void)
{
    StopPlayback(TRUE, FALSE);
    hold = 0;
    unhook();
    SuspendRecord(TRUE);
    if (hkey)
        UnhookWindowsHookEx(hkey);
    hkey = NULL;
    nhot = 0;
}
