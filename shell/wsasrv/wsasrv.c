/**
 * @file wsasrv.c
 * @brief w16's WSASRV.EXE: looks up names and addresses for programs that do
 * not want to wait (WSAAsyncGetHostByName and -Addr), one after the other,
 * and tells WINSOCK.DLL of programs that ended (ARCHITECTURE.md 12.36). It
 * has a window nobody sees; WINSOCK.DLL starts it and sends it 1401h (a
 * request, shell/winsock/ws.h) and 1402h (never mind). It works with
 * Microsoft's WINSOCK.DLL as w16's with Microsoft's server.
 */
#include <windows.h>
#include <toolhelp.h>
#include "../winsock/ws.h"

HOSTENT FAR *FAR PASCAL gethostbyaddr(LPCSTR, int, int);
HOSTENT FAR *FAR PASCAL gethostbyname(LPCSTR);
int FAR PASCAL WSAGetLastError(void);
int FAR PASCAL WSACancelBlockingCall(void);
BOOL FAR PASCAL WSAIsBlocking(void);
int FAR PASCAL WSAStartup(WORD, LPVOID);
int FAR PASCAL WSACleanup(void);
DWORD FAR PASCAL WSTaskCleanup(HTASK);

static HWND win;
static REQUEST FAR *first, FAR *now;    /* waiting; being looked up */

/** @brief A request's memory back. */
static void done(REQUEST FAR *q)
{
    GlobalFree((HGLOBAL)HIWORD(q->what));
    GlobalFree((HGLOBAL)HIWORD(q));
}
/** @brief A host as one piece into the program's room. @param need how much it takes
 *  @return 0 or 10055: it does not fit */
static int pack(HOSTENT FAR *h, LPSTR buf, WORD room, WORD FAR *need)
{
    int na, ni, i;
    WORD n;
    LPSTR p;
    LPSTR FAR *al, FAR *li;
    HOSTENT FAR *o = (HOSTENT FAR *)buf;
    n = sizeof *h + lstrlen(h->name) + 1;
    for (na = 0; h->aliases[na]; na++)
        n += lstrlen(h->aliases[na]) + 1;
    for (ni = 0; h->list[ni]; ni++)
        n += h->length;
    n += (na + 1 + ni + 1) * 4;
    *need = n;
    if (room < n || !buf)
        return ENOBUFS;
    al = (LPSTR FAR *)(o + 1);
    li = al + na + 1;
    p = (LPSTR)(li + ni + 1);
    for (i = 0; i < ni; i++) {
        *(DWORD FAR *)p = *(DWORD FAR *)h->list[i];
        li[i] = p;
        p += h->length;
    }
    li[ni] = 0;
    lstrcpy(p, h->name); o->name = p; p += lstrlen(p) + 1;
    for (i = 0; i < na; i++) { lstrcpy(p, h->aliases[i]); al[i] = p; p += lstrlen(p) + 1; }
    al[na] = 0;
    o->aliases = al; o->list = li; o->type = h->type; o->length = h->length;
    return 0;
}
/** @brief All that waits, in the order it came. While one is looked up
 *         messages go on, and may bring more. */
static void work(void)
{
    HOSTENT FAR *h;
    WORD need;
    int error;
    if (now)
        return;
    while ((now = first) != 0) {
        first = (REQUEST FAR *)now->next;
        need = 0;
        h = now->op == 1 ? gethostbyaddr(now->what, now->len, now->type) : gethostbyname(now->what);
        error = h ? 0 : WSAGetLastError();
        if (now->task && IsTask(now->task)) {
            if (h)
                error = pack(h, now->buf, now->buflen, &need);
            PostMessage(now->wnd, now->msg, (WPARAM)now->handle, MAKELPARAM(need, error));
        }
        done(now);
    }
}

LRESULT FAR PASCAL __export ServerProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    REQUEST FAR *FAR *p, FAR *q;
    switch (msg) {
    case WM_REQUEST:
        q = (REQUEST FAR *)lp;
        q->next = 0;
        for (p = &first; *p; p = (REQUEST FAR *FAR *)&(*p)->next) ;
        *p = q;
        work();
        return 0;
    case WM_CANCEL:
        for (p = &first; (q = *p) != 0; p = (REQUEST FAR *FAR *)&q->next)
            if (q->handle == wp) {
                *p = (REQUEST FAR *)q->next;
                done(q);
                return 0;
            }
        if (now && now->handle == wp) {
            now->task = 0;              /* (nobody is told) */
            WSACancelBlockingCall();
            return 0;
        }
        return EINVAL;
    case WM_EXITED:
        for (p = &first; (q = *p) != 0; )
            if (q->task == (HTASK)wp) {
                *p = (REQUEST FAR *)q->next;
                done(q);
            } else
                p = (REQUEST FAR *FAR *)&q->next;
        if (now && now->task == (HTASK)wp) {
            now->task = 0;
            WSACancelBlockingCall();
        }
        if (WSTaskCleanup((HTASK)wp) <= 1)              /* only this one is left */
            PostMessage(w, WM_CLOSE, 0, 0L);
        return 0;
    case WM_CLOSE:
        if (WSAIsBlocking()) {
            WSACancelBlockingCall();
            PostMessage(w, WM_CLOSE, 0, 0L);
            return 0;
        }
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(w, msg, wp, lp);
}

/** @brief TOOLHELP: something happened; a program's end is of interest. */
BOOL FAR PASCAL __export NotifyProc(WORD id, DWORD data)
{
    (void)data;
    if (id == NFY_EXITTASK)
        PostMessage(win, WM_EXITED, (WPARAM)GetCurrentTask(), 0L);
    return FALSE;
}

int PASCAL WinMain(HINSTANCE hi, HINSTANCE hprev, LPSTR cmd, int show)
{
    WNDCLASS c;
    MSG m;
    FARPROC note;
    char room[400];                     /* WSADATA */
    (void)cmd, (void)show;
    if (hprev)
        return 0;
    c.style = 0; c.lpfnWndProc = ServerProc; c.cbClsExtra = c.cbWndExtra = 0; c.hInstance = hi;
    c.hIcon = LoadIcon(0, IDI_APPLICATION); c.hCursor = LoadCursor(0, IDC_ARROW);
    c.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1); c.lpszMenuName = 0; c.lpszClassName = SRV_CLASS;
    if (!RegisterClass(&c))
        return 0;
    win = CreateWindow(SRV_CLASS, SRV_TITLE, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, 0, CW_USEDEFAULT, 0, 0, 0, hi, 0);
    if (!win)
        return 0;
    if (WSAStartup(0x0101, room)) {
        DestroyWindow(win);
        return 0;
    }
    note = MakeProcInstance((FARPROC)NotifyProc, hi);
    NotifyRegister(0, (LPFNNOTIFYCALLBACK)note, NF_NORMAL);
    while (GetMessage(&m, 0, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    NotifyUnRegister(0);
    FreeProcInstance(note);
    WSACleanup();
    return 0;
}
