/**
 * @file iwlib.c
 * @brief IWLIB.DLL, a logging stand-in for IdleWild's library (Microsoft
 *        Entertainment Pack), which SCRNSAVE.SCR hands its work to when
 *        there is one (ARCHITECTURE.md 15.8; tests/scripts/ss/iw*.txt).
 *        Each call goes to C:\IWLIB.LOG with its arguments. A module named
 *        NO... is not loaded; ScrBlank posts WM_QUIT, as the library ends a
 *        saver. To find out more, C:\IWLIB.INI: [ret] and [pop] NAME=n, the
 *        result and the bytes of arguments taken off; [post] NAME=n, message
 *        n posted to the caller; [pop] show=n, the stack's place and n words
 *        of it (how the arguments were found: by the stack at the next call).
 */
#include <windows.h>

int iw_pop;                             /* for iwstub.asm */
static const char *names[] = {
    "FInitScrSave", "TermScrSave", "ScrBlank", "ScrSetIgnore", "ScrLoadServer", "ScrSetServer", "ScrInvokeDlg"
};
static const char defpop[] = { 4, 0, 2, 2, 4, 4, 4 };

/** @brief A line to the log. */
static void put(LPCSTR s)
{
    HFILE f = _lopen("C:\\IWLIB.LOG", OF_WRITE);
    if (f == HFILE_ERROR)
        f = _lcreat("C:\\IWLIB.LOG", 0);
    if (f == HFILE_ERROR)
        return;
    _llseek(f, 0, 2);
    _lwrite(f, s, lstrlen(s));
    _lwrite(f, "\r\n", 2);
    _lclose(f);
}

/** @brief Whether a far address holds a short text. */
static BOOL text(LPCSTR s)
{
    int n;
    if (!SELECTOROF(s) || IsBadReadPtr(s, 1))
        return FALSE;
    for (n = 0; n < 80; n++) {
        if (IsBadReadPtr(s + n, 1))
            return FALSE;
        if (!s[n])
            return TRUE;
        if (s[n] < 32 || s[n] > 126)
            return FALSE;
    }
    return FALSE;
}

/** @brief Log a call. @param i whose @param st its stack: return address,
 *  then arguments @return its result; iw_pop set */
DWORD FAR PASCAL __loadds IwLog(int i, WORD FAR *st)
{
    static const char ini[] = "C:\\IWLIB.INI";
    char b[400], c[40];
    LPCSTR module = (i == 4 || i == 5) ? (LPCSTR)MAKELP(st[3], st[2]) : NULL;
    int n, k, ret, show = GetPrivateProfileInt("pop", "show", 0, ini), args;
    WORD post = GetPrivateProfileInt("post", names[i], i == 2 ? WM_QUIT : 0, ini);
    BOOL no = module && text(module) && lstrlen(module) > 2 && module[0] == 'N' && module[1] == 'O';
    ret = GetPrivateProfileInt("ret", names[i], !no, ini);
    iw_pop = GetPrivateProfileInt("pop", names[i], defpop[i], ini);
    n = wsprintf(b, "%s", (LPSTR)names[i]);
    if (show)
        n += wsprintf(b + n, " sp=%04X", OFFSETOF(st));
    else if (module && text(module))
        n += wsprintf(b + n, " \"%s\"", module);
    args = show ? show : module ? 0 : iw_pop / 2;
    for (k = args; k-- > 0; ) {             /* (the first pushed first) */
        WORD v = st[2 + k];
        if (v && IsWindow((HWND)v)) {
            GetClassName((HWND)v, c, sizeof c);
            n += wsprintf(b + n, " window[%s]", (LPSTR)c);
        } else if (v && v == *(WORD FAR *)MAKELP(GetCurrentTask(), 0x1C))
            n += wsprintf(b + n, " instance");
        else
            n += wsprintf(b + n, " %04X", v);
        if (show && k + 1 < args && text((LPCSTR)MAKELP(st[3 + k], v)))
            n += wsprintf(b + n, "=\"%s\"", (LPSTR)MAKELP(st[3 + k], v));
    }
    wsprintf(b + n, " -> %d", ret);
    put(b);
    if (post)
        PostAppMessage(GetCurrentTask(), post, 0, 0);
    return (DWORD)(LONG)ret;
}

/** @brief The library's start (dllstart.asm). */
int __cdecl __far libmain(void) { put("loaded"); return 1; }
/** @brief Its end. */
int FAR PASCAL __loadds WEP(int code) { (void)code; put("unloaded"); return 1; }
