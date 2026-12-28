/**
 * @file hook.c
 * @brief Window hooks (SetWindowsHook, SetWindowsHookEx, CallNextHookEx, DefHookProc,
 *        UnhookWindowsHook(Ex), CallMsgFilter).
 *
 * Each hook type (WH_MSGFILTER -1 .. WH_SHELL 10) has a chain, newest first; a hook is
 * task-local when installed with a task, else system wide. w16 calls WH_MSGFILTER and
 * WH_SYSMSGFILTER from CallMsgFilter, and WH_SHELL with
 * HSHELL_WINDOWCREATED/DESTROYED/ACTIVATESHELLWINDOW (3.1 SDK), WH_JOURNALPLAYBACK from
 * input.c, WH_GETMESSAGE from GetMessage and PeekMessage and WH_CALLWNDPROC from
 * SendMessage (msg.c), WH_CBT, WH_KEYBOARD and WH_MOUSE through the functions below; the
 * other types are kept but not yet called (UNVERIFIED which places Windows 3.1 calls
 * them from).
 *
 * A hook is a block of the object heap (uheap.c; 3.1 keeps its 10h-byte hook blocks in
 * DGROUP: US15), reached through HK(); no pointer into the heap is kept across a call to
 * a hook procedure.
 */
#include "user.h"

/** The hook types: WH_MSGFILTER (-1) .. WH_SHELL (10). */
#define NHOOKTYPES 12
/** An HHOOK's high word: "HK". */
#define HOOK_SIG   0x4B48

/** A hook. */
typedef struct HOOK {
    WORD   next;                /* the next one of its type */
    int    type;                /* WH_ */
    HOOKPROC proc;
    HTASK  task;                /* 0: every task */
    HINSTANCE hinst;
    WORD   old;                 /* installed with the 3.0 SetWindowsHook */
    HQUEUE hq;                  /* the installing task's queue */
    HMODULE module;             /* where the procedure is (hinst's module) */
    WORD   busy;                /* calls of the procedure running */
    WORD   dead;                /* unhooked while busy: freed after */
} HOOK;
typedef HOOK __far *PHOOK;
/** A hook's block; good until the next allocation in the object heap. */
#define HK(h)   ((PHOOK)UH_PTR(&uhObj, (h)))

/** Each type's first hook. */
static WORD chains[NHOOKTYPES];

/**
 * @brief Where a type's chain starts. @return NULL for a type that is none
 */
static WORD *chain(int type)
{
    return type >= WH_MSGFILTER && type < WH_MSGFILTER + NHOOKTYPES ? &chains[type - WH_MSGFILTER] : 0;
}

/**
 * @brief Makes a hook.
 *
 * WH_MSGFILTER is task-specific whatever the call says (3.1 SDK, SetWindowsHook: "the
 * only exception is WH_MSGFILTER, which is task-specific"; WH_SYSMSGFILTER is the
 * system-wide one). Kept system-wide, Program Manager's F1 filter took Notepad's menu and
 * dialog messages once USER's loops called CallMsgFilter (boot tests helpmenus, tabs,
 * runfront and more). System-wide only: the journal hooks and WH_SYSMSGFILTER (3.1, US54:
 * SetWindowsHookEx of these for a task 0).
 * @param task the task it is for, 0 for every one
 * @param old  TRUE for SetWindowsHook's
 * @return 0 if it cannot be
 */
static WORD add_hook(int type, HOOKPROC proc, HINSTANCE hinst, HTASK task, BOOL old)
{
    WORD *c = chain(type), hh;
    PHOOK h;
    if (!c || !proc)
        return 0;
    if (task && (type == WH_JOURNALRECORD || type == WH_JOURNALPLAYBACK || type == WH_SYSMSGFILTER))
        return 0;
    hh = uh_alloc(&uhObj, LMEM_FIXED | LMEM_ZEROINIT, sizeof(HOOK));
    if (!hh)
        return 0;
    h = HK(hh);
    if (type == WH_MSGFILTER && !task)
        task = GetCurrentTask();
    h->type = type;
    h->proc = proc;
    h->hinst = hinst;
    h->task = task;
    h->old = old;
    h->hq = cur_hq();
    h->module = K_GETEXEPTR(hinst ? (HANDLE)hinst : (HANDLE)SELECTOROF(proc));
    h->next = *c;
    *c = hh;
    return hh;
}

/** @brief USER.291. No module: no hook (3.1, US61) */
HHOOK WINAPI SetWindowsHookEx(int type, HOOKPROC proc, HINSTANCE hinst, HTASK task)
{
    WORD h;
    if (!hinst || !K_GETEXEPTR(hinst))
        return 0;
    h = add_hook(type, proc, hinst, task, FALSE);
    return h ? (HHOOK)MAKELONG(h, HOOK_SIG) : 0;
}

/** @brief The first live hook from one on. */
static WORD live(WORD h)
{
    while (h && HK(h)->dead)
        h = HK(h)->next;
    return h;
}

/**
 * @brief The first live hook from one on that the current task's events call (a task's
 *        own and the system-wide ones).
 */
static WORD live_mine(WORD h)
{
    HTASK me = GetCurrentTask();
    while (h && (HK(h)->dead || (HK(h)->task && HK(h)->task != me)))
        h = HK(h)->next;
    return h;
}

/**
 * @brief USER.121, the 3.0 interface.
 *
 * Returns the previous hook procedure (3.1 SDK), which the caller passes to DefHookProc;
 * another task's WH_MSGFILTER hook is no previous one of this task's (DefHookProc ran it
 * in the wrong task: USER audit, H4).
 * @return -1 if it failed (3.1, US54: a type past WH_SHELL)
 */
HOOKPROC WINAPI SetWindowsHook(int type, HOOKPROC proc)
{
    WORD *c = chain(type), first = c ? live_mine(*c) : 0;
    HOOKPROC prev = first ? HK(first)->proc : 0;
    if (!add_hook(type, proc, 0, 0, TRUE))
        return (HOOKPROC)-1L;
    return prev;
}

/** @brief Takes a hook out of its chain and frees it. */
static void free_hook(WORD h)
{
    WORD *c = chain(HK(h)->type), __far *l;
    for (l = c; *l; l = &HK(*l)->next)
        if (*l == h) {
            *l = HK(h)->next;
            break;
        }
    uh_free(&uhObj, h);
}

/** @brief Whether a number is a hook's: a block of the heap that its type's chain
 *         has. */
static BOOL is_hook(WORD h)
{
    WORD *c, i;
    if (!h || (h & 1) || uh_size(&uhObj, h) < sizeof(HOOK) || !(c = chain(HK(h)->type)))
        return FALSE;
    for (i = *c; i && i != h; i = HK(i)->next)
        ;
    return i != 0;
}

/**
 * @brief Takes a hook away.
 *
 * One whose procedure is running (it unhooks itself, then calls CallNextHookEx with its
 * own handle, as programs do) stays in the chain, passed over, until that call returns:
 * freed at once, its next link was read from a freed block (USER audit, item 6).
 * @return FALSE if h is no hook, or one unhooked already
 */
static BOOL unhook(WORD h)
{
    if (!is_hook(h) || HK(h)->dead)
        return FALSE;
    if (HK(h)->busy)
        HK(h)->dead = 1;
    else
        free_hook(h);
    return TRUE;
}

/** @brief The hook of a handle that programs have, 0 for a bad one. */
static WORD hook_of(HHOOK hh)
{
    WORD h = LOWORD((DWORD)hh);
    return HIWORD((DWORD)hh) == HOOK_SIG && is_hook(h) ? h : 0;
}

/** @brief USER.292. */
BOOL WINAPI UnhookWindowsHookEx(HHOOK hh)
{
    return unhook(hook_of(hh));
}

/** @brief USER.234. */
BOOL WINAPI UnhookWindowsHook(int type, HOOKPROC proc)
{
    WORD *c = chain(type), h;
    if (!c)
        return FALSE;
    for (h = live(*c); h; h = live(HK(h)->next))
        if (HK(h)->proc == proc)
            return unhook(h);
    return FALSE;
}

/**
 * @brief Calls a hook's procedure; the hook is held (busy) during the call. AX = DS = ES
 *        = SS (TK71)
 */
static LRESULT call_one(WORD h, int code, WPARAM wp, LPARAM lp)
{
    HOOKPROC f = HK(h)->proc;
    LRESULT r;
    HK(h)->busy++;
    r = call_hookproc(f, code, wp, lp);
    if (!--HK(h)->busy && HK(h)->dead)
        free_hook(h);
    return r;
}

/** @brief Calls the first hook, from one on, that the current task's events call.
 *         @return its answer, 0 if there is none */
static LRESULT call_from(WORD h, int code, WPARAM wp, LPARAM lp)
{
    h = live_mine(h);
    return h ? call_one(h, code, wp, lp) : 0;
}

/** @brief USER.293. */
LRESULT WINAPI CallNextHookEx(HHOOK hh, int code, WPARAM wp, LPARAM lp)
{
    WORD h = hook_of(hh);
    return h ? call_from(HK(h)->next, code, wp, lp) : 0;
}

/** @brief USER.235, the 3.0 interface: calls the next hook. @param next where the caller
 *         keeps the procedure SetWindowsHook returned */
LRESULT WINAPI DefHookProc(int code, WPARAM wp, LPARAM lp, HOOKPROC __far *next)
{
    WORD h;
    int t;
    if (!next || !*next)
        return 0;
    for (t = 0; t < NHOOKTYPES; t++)
        for (h = live_mine(chains[t]); h; h = live_mine(HK(h)->next))
            if (HK(h)->proc == *next)
                return call_one(h, code, wp, lp);
    return 0;
}

/** @brief Calls a type's hooks: the newest that is for the current task. */
LRESULT call_hook(int type, int code, WPARAM wp, LPARAM lp)
{
    WORD *c = chain(type);
    return c && *c ? call_from(*c, code, wp, lp) : 0;
}

/**
 * @brief Takes away the hooks that outlive what they belong to: those for a task, or
 *        those whose procedure is in a module.
 *
 * Pietrek, Windows Internals ch. 3: AppExit's UnhookHooks, and ModuleUnload's for the
 * module when its last instance ends or a task faults. US29 hk on 3.1: a system-wide hook
 * in a DLL, set by a task that then ended, is still called while the DLL stays loaded; so
 * a task's end takes the hooks for that task alone, and a module's end the hooks whose
 * procedure is in it. w16 kept them all: a system-wide hook in a DLL that was freed left
 * its procedure dangling (USER audit, item 6).
 * @param task the task, or 0
 * @param m    the module, or 0
 */
static void unhook_owned(HTASK task, HMODULE m)
{
    WORD h, n;
    PHOOK k;
    int t;
    for (t = 0; t < NHOOKTYPES; t++)
        for (h = chains[t]; h; h = n) {
            k = HK(h);
            n = k->next;
            if ((task && k->task == task) || (m && k->module == m))
                unhook(h);
        }
}

/** @brief A task has ended. */
void hooks_queue_gone(HQUEUE hq, HTASK task)
{
    (void)hq;
    unhook_owned(task, 0);
}

/** @brief A module goes. */
void hooks_module_gone(HMODULE m)
{
    unhook_owned(0, m);
}

/**
 * @brief USER.123.
 *
 * The answer is a BOOL: AX alone (Program Manager's filter returns 0 in AX and whatever
 * was in DX; taken as a DWORD, its "processed" ate the keys of every menu and dialog: boot
 * tests runfront, tabs, helpmenus, ...). A bad MSG: FALSE (3.1, US27)
 */
BOOL WINAPI CallMsgFilter(MSG __far *m, int code)
{
    if (GP_BAD(m))
        return FALSE;
    return LOWORD(call_hook(WH_SYSMSGFILTER, code, 0, (LPARAM)m)) ||
           LOWORD(call_hook(WH_MSGFILTER, code, 0, (LPARAM)m));
}

/**
 * @brief WH_CBT (US30 cbt): nonzero refuses what code announces (these answers are
 *        BOOLs: AX alone, as CallMsgFilter's).
 */
LRESULT cbt_hook(int code, WPARAM wp, LPARAM lp)
{
    return LOWORD(call_hook(WH_CBT, code, wp, lp));
}

/**
 * @brief WH_KEYBOARD (US30 kbd): HC_ACTION as the message is taken from the system queue
 *        (nonzero: thrown away), HC_NOREMOVE at a PM_NOREMOVE look.
 *
 * A key thrown away: WH_CBT's HCBT_KEYSKIPPED with it (US30 skip on 3.1: C7 with the
 * virtual key for the press and the release a refusing WH_KEYBOARD threw away; none for
 * keys taken normally).
 */
LRESULT kbd_hook(int code, WPARAM vk, LPARAM data)
{
    LRESULT r = LOWORD(call_hook(WH_KEYBOARD, code, vk, data));
    if (r && code == HC_ACTION)
        cbt_hook(HCBT_KEYSKIPPED, vk, data);
    return r;
}

/**
 * @brief WH_MOUSE (US30 mouse), as kbd_hook.
 *
 * A mouse message thrown away: HCBT_CLICKSKIPPED with it (US30 skip on 3.1: C6 201, C6
 * 202; lParam the MOUSEHOOKSTRUCT, 3.1 SDK).
 */
LRESULT mouse_hook(int code, UINT msg, POINT pt, HWND h, int hit)
{
    MOUSEHOOKSTRUCT ms;
    if (!hook_set(WH_MOUSE))
        return 0;
    ms.pt = pt;
    ms.hwnd = h;
    ms.wHitTestCode = hit;
    ms.dwExtraInfo = 0;
    if (!LOWORD(call_hook(WH_MOUSE, code, msg, (LPARAM)(MOUSEHOOKSTRUCT __far *)&ms)))
        return 0;
    if (code == HC_ACTION)
        cbt_hook(HCBT_CLICKSKIPPED, msg, (LPARAM)(MOUSEHOOKSTRUCT __far *)&ms);
    return 1;
}

/** @brief WH_SHELL's notifications (3.1 SDK: HSHELL_*). */
void shell_notify(int code, HWND h)
{
    call_hook(WH_SHELL, code, (WPARAM)h, 0);
}

/** @brief Whether a hook of a type is set (for any task). */
BOOL hook_set(int type)
{
    WORD *c = chain(type);
    return c && live(*c);
}
