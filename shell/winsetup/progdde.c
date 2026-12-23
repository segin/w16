/**
 * @file progdde.c
 * @brief Program Manager by DDE, with plain messages: groups and items
 *        made; SETUP.INF's groups made anew (WINSETUP /P).
 */
#include <windows.h>
#include <string.h>
#include "winsetup.h"

#define WM_DDE_INITIATE  0x03E0
#define WM_DDE_TERMINATE 0x03E1
#define WM_DDE_ACK       0x03E4
#define WM_DDE_DATA      0x03E5
#define WM_DDE_REQUEST   0x03E6
#define WM_DDE_EXECUTE   0x03E8

static HWND me, pm;             /* our window, Program Manager's */
static UINT got;                /* the answer's message */
static LPARAM got_lp;

/** @brief The conversation's window. */
LRESULT CALLBACK _export DdeWndProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_DDE_ACK && !pm) {
        pm = (HWND)wp;
        GlobalDeleteAtom(LOWORD(lp));
        GlobalDeleteAtom(HIWORD(lp));
        return 0;
    }
    if (m == WM_DDE_ACK || m == WM_DDE_DATA) { got = m; got_lp = lp; return 0; }
    if (m == WM_DDE_TERMINATE) { got = m; pm = 0; return 0; }
    return DefWindowProc(h, m, wp, lp);
}

/** @brief Wait for an answer. @param ms the longest @return the message, 0 none */
static UINT answer(DWORD ms)
{
    DWORD t = GetTickCount();
    MSG m;
    while (!got && GetTickCount() - t < ms) {
        while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
        Yield();
    }
    return got;
}

/** @brief Ask for a conversation with Program Manager. */
static void initiate(void)
{
    ATOM a = GlobalAddAtom("PROGMAN"), t = GlobalAddAtom("PROGMAN");
    pm = 0;
    SendMessage((HWND)-1, WM_DDE_INITIATE, (WPARAM)me, MAKELPARAM(a, t));
    GlobalDeleteAtom(a);
    GlobalDeleteAtom(t);
}

/** @brief Begin; Program Manager is started when it does not run. @return FALSE: no answer */
BOOL pm_begin(void)
{
    static BOOL reg;
    int k;
    if (!reg) {
        WNDCLASS wc;
        memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = DdeWndProc;
        wc.hInstance = inst;
        wc.lpszClassName = "ddeClass";
        reg = RegisterClass(&wc) != 0;
    }
    me = CreateWindow("ddeClass", "", WS_OVERLAPPED, 0, 0, 0, 0, 0, 0, inst, NULL);
    initiate();
    if (!pm && WinExec("PROGMAN.EXE", SW_SHOWNORMAL) > (UINT)HINSTANCE_ERROR)
        for (k = 0; k < 20 && !pm; k++) { got = 0; answer(250); initiate(); }
    if (!pm) { DestroyWindow(me); me = 0; }
    return pm != 0;
}

/** @brief One command, e.g. "[AddItem(%s,%s)]". @return FALSE: refused */
BOOL pm_exec(LPCSTR fmt, ...)
{
    char s[300];
    HGLOBAL g;
    BOOL ok;
    if (!pm) return FALSE;
    wvsprintf(s, fmt, (LPSTR)(&fmt + 1));
    if ((g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, lstrlen(s) + 1)) == 0) return FALSE;
    lstrcpy((LPSTR)GlobalLock(g), s);
    GlobalUnlock(g);
    got = 0;
    PostMessage(pm, WM_DDE_EXECUTE, (WPARAM)me, MAKELPARAM(0, g));
    ok = answer(10000) == WM_DDE_ACK && (LOWORD(got_lp) & 0x8000);
    GlobalFree(g);
    return ok;
}

/** @brief The groups' names, a line each. @return a block of text, 0 */
HGLOBAL pm_groups(void)
{
    HGLOBAL g, r = 0;
    WORD FAR *w;
    if (!pm) return 0;
    got = 0;
    PostMessage(pm, WM_DDE_REQUEST, (WPARAM)me, MAKELPARAM(CF_TEXT, GlobalAddAtom("GROUPS")));
    if (answer(5000) == WM_DDE_DATA && LOWORD(got_lp)) {
        g = (HGLOBAL)LOWORD(got_lp);
        w = (WORD FAR *)GlobalLock(g);
        if ((r = GlobalAlloc(GMEM_MOVEABLE, lstrlen((LPSTR)(w + 2)) + 1)) != 0) { lstrcpy((LPSTR)GlobalLock(r), (LPSTR)(w + 2)); GlobalUnlock(r); }
        if (w[0] & 0x8000) PostMessage(pm, WM_DDE_ACK, (WPARAM)me, MAKELPARAM(0x8000, HIWORD(got_lp)));
        else GlobalDeleteAtom(HIWORD(got_lp));
        if (w[0] & 0x2000) { GlobalUnlock(g); GlobalFree(g); } else GlobalUnlock(g);
    } else if (got == WM_DDE_ACK) GlobalDeleteAtom(HIWORD(got_lp));
    return r;
}

/** @brief End the conversation. */
void pm_end(void)
{
    if (pm) { got = 0; PostMessage(pm, WM_DDE_TERMINATE, (WPARAM)me, 0); answer(3000); }
    if (me) DestroyWindow(me);
    me = pm = 0;
}

/**
 * @brief The default groups anew: SETUP.INF [progman.groups] lines
 *        "section = Name, how it is shown", each section's lines
 *        "Title, command, icon file, icon number". Items that are there
 *        already are replaced, a program that is not there left out.
 */
void default_groups(HWND h)
{
    char l[200], ls[200], sec[40], name[60], show[4], t[60], cmd[80], icon[80], n[8], p[180], at[40];
    LPSTR c = inf_section(&setup_inf, "progman.groups"), d;
    if (!pm_begin()) { say(h, MB_ICONEXCLAMATION, "Setup cannot reach Program Manager."); return; }
    while (inf_line(&c, l, sizeof l)) {
        inf_key(l, sec, sizeof sec);
        inf_field(l, 0, name, sizeof name);
        inf_field(l, 1, show, sizeof show);
        status(name);
        pm_exec("[CreateGroup(%s)]", (LPSTR)name);
        for (d = inf_section(&setup_inf, sec); inf_line(&d, ls, sizeof ls);) {
            inf_field(ls, 0, t, sizeof t);
            inf_field(ls, 1, cmd, sizeof cmd);
            inf_field(ls, 2, icon, sizeof icon);
            inf_field(ls, 3, n, sizeof n);
            join(p, win_dir, cmd);
            if (!exists(p)) continue;
            pm_exec("[ReplaceItem(%s)]", (LPSTR)t);
            at[0] = 0;
            if (icon[0]) wsprintf(at, ",%s,%s", (LPSTR)icon, (LPSTR)(n[0] ? n : "0"));
            pm_exec("[AddItem(%s,%s%s)]", (LPSTR)cmd, (LPSTR)t, (LPSTR)at);
        }
        if (show[0]) pm_exec("[ShowGroup(%s,%s)]", (LPSTR)name, (LPSTR)show);
    }
    pm_end();
    status(0);
}
