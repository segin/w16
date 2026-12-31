/**
 * @file msgd.c
 * @brief MSGD.DLL, for MSGL.EXE (msgl.c): notes the messages of every task's windows but the most frequent, in memory: sent ones (WH_CALLWNDPROC) and those taken from the queue (WH_GETMESSAGE).
 */
#include <windows.h>

struct one { DWORD time; WORD msg, wp, hwnd, kind; DWORD lp; };
#define ROOM 3000
extern WORD __cdecl _lib_regs[];
static HHOOK a, b;
static struct one FAR *log_;
static WORD n;
static HGLOBAL g;

/** @brief All but what comes all the time: the mouse, timers, idling and what painting asks for */
static BOOL wanted(WORD m)
{
    return !(m >= 0x200 && m <= 0x209) && m != WM_TIMER && m != 0x118 && m != WM_ENTERIDLE && m != WM_NCHITTEST && m != WM_SETCURSOR &&
           m != WM_NCMOUSEMOVE && m != WM_GETTEXT && m != WM_CTLCOLOR && m != WM_ERASEBKGND && m != WM_NCPAINT && m != WM_PAINT;
}

static void note(WORD kind, HWND h, WORD m, WORD wp, DWORD lp)
{
    struct one FAR *p;
    if (!log_ || n >= ROOM || !wanted(m)) return;
    p = log_ + n++;
    p->time = GetTickCount();
    p->msg = m;
    p->wp = wp;
    p->hwnd = (WORD)h;
    p->kind = kind;
    p->lp = lp;
}

LRESULT CALLBACK __loadds __export MSGD_SENT(int code, WPARAM w, LPARAM l)
{
    WORD FAR *p = (WORD FAR *)l;        /* lParam (2), wParam, message, window */
    if (code >= 0) note(0, (HWND)p[4], p[3], p[2], *(DWORD FAR *)p);
    return CallNextHookEx(a, code, w, l);
}

LRESULT CALLBACK __loadds __export MSGD_TAKEN(int code, WPARAM w, LPARAM l)
{
    MSG FAR *m = (MSG FAR *)l;
    if (code >= 0) note(1 + (w == PM_REMOVE), m->hwnd, m->message, m->wParam, m->lParam);
    return CallNextHookEx(b, code, w, l);
}

int CALLBACK __loadds __export MSGD_ON(HINSTANCE h)
{
    g = GlobalAlloc(GMEM_FIXED | GMEM_SHARE | GMEM_ZEROINIT, (DWORD)ROOM * sizeof(struct one));
    log_ = (struct one FAR *)GlobalLock(g);
    a = SetWindowsHookEx(WH_CALLWNDPROC, (HOOKPROC)MSGD_SENT, h, 0);
    b = SetWindowsHookEx(WH_GETMESSAGE, (HOOKPROC)MSGD_TAKEN, h, 0);
    return a && b;
}

/** @brief One of them as text. @return FALSE: there are no more yet */
BOOL CALLBACK __loadds __export MSGD_LINE(WORD i, LPSTR out)
{
    char c[24], t[24];
    struct one FAR *p = log_ + i;
    if (i >= n) return FALSE;
    if (!IsWindow((HWND)p->hwnd) || !GetClassName((HWND)p->hwnd, c, sizeof c)) lstrcpy(c, "-");
    if (!IsWindow((HWND)p->hwnd) || !GetWindowText((HWND)p->hwnd, t, sizeof t)) t[0] = 0;
    wsprintf(out, "%7lu %s %04X w %04X l %08lX %s \"%s\"\r\n", p->time, (LPSTR)(p->kind == 0 ? "sent " : p->kind == 1 ? "peek " : "taken"), p->msg, p->wp, p->lp, (LPSTR)c, (LPSTR)t);
    return TRUE;
}

int __cdecl __far libmain(void) { return 1; }
