/*
 * user32.c - w16's USER32.DLL for its own Win32s: each function converts
 * its arguments and calls 16-bit USER, as Win32s's USER32 does (Win32s
 * Programmer's Reference: Win32 USER calls are thunked to Windows' USER;
 * HWNDs and the other handles are the 16-bit ones, zero-extended).
 *
 * The 16-bit calls go through W32SKRNL's W32S_* exports (win16.c): a
 * USER procedure found by name, called with its arguments as words in
 * Pascal order; Win32 strings and structures get a 16:16 pointer of their
 * own for the call; a Win32 window procedure gets a 16-bit procedure that
 * calls it (WIN32S16's callback stubs). The program's 16-bit instance is
 * WIN32S.EXE's (W32S_Instance16): its classes and windows are that task's.
 *
 * Messages carry what 16-bit USER sends (UNVERIFIED for messages whose
 * lParam points at a structure: they reach the Win32 procedure as 16:16
 * pointers, not yet converted).
 */
#include <windows.h>

typedef unsigned long u32;
typedef unsigned short u16;

/* ---- W32SKRNL's 16-bit helpers ---- */

typedef u32 (__stdcall *F0)(void);
typedef u32 (__stdcall *FGETPROC)(const char *, const char *);
typedef u32 (__stdcall *FCALL)(u32, u32, const u16 *);
typedef u32 (__stdcall *FPTR)(const void *, u32);
typedef void (__stdcall *FFREE)(u32);
typedef u32 (__stdcall *FCB)(u32, u32, u32);

static F0 k_instance;
static FGETPROC k_getproc;
static FCALL k_call;
static FPTR k_ptr;
static FFREE k_free;
static FCB k_cb;

static BOOL helpers(void)
{
    HMODULE k;
    if (k_call)
        return TRUE;
    k = GetModuleHandleA("W32SKRNL");
    if (!k)
        k = GetModuleHandleA("KERNEL32");
    if (!k)
        return FALSE;
    k_instance = (F0)GetProcAddress(k, "W32S_Instance16");
    k_getproc = (FGETPROC)GetProcAddress(k, "W32S_GetProc16");
    k_ptr = (FPTR)GetProcAddress(k, "W32S_Ptr16");
    k_free = (FFREE)GetProcAddress(k, "W32S_FreePtr16");
    k_cb = (FCB)GetProcAddress(k, "W32S_Callback16");
    k_call = (FCALL)GetProcAddress(k, "W32S_Call16");
    return k_call && k_getproc && k_ptr && k_free && k_cb && k_instance;
}

/* a USER procedure, looked up once */
#define PROC16(var, name) \
    static u32 var; if (!var && helpers()) var = k_getproc("USER", name)

/* the argument words */
typedef struct {
    u16 w[32];
    u32 n;
} ARGS;

static void aw(ARGS *a, u32 v)  { a->w[a->n++] = (u16)v; }
static void ad(ARGS *a, u32 v)  { a->w[a->n++] = (u16)(v >> 16); a->w[a->n++] = (u16)v; }

#ifdef USER32_TRACE
static void hexd(char *b, u32 v)
{
    int i;
    for (i = 7; i >= 0; i--, v >>= 4)
        b[i] = "0123456789ABCDEF"[v & 15];
    b[8] = 0;
}
#endif

static u32 call(u32 proc, const ARGS *a)
{
    u32 r;
    if (!proc || !k_call)
        return 0;
#ifdef USER32_TRACE
    {
        char b[48];
        hexd(b, proc);
        b[8] = ' ';
        hexd(b + 9, a->n);
        b[17] = '\r';
        b[18] = '\n';
        b[19] = 0;
        OutputDebugStringA("USER32 call ");
        OutputDebugStringA(b);
    }
#endif
    r = k_call(proc, a->n, a->w);
#ifdef USER32_TRACE
    {
        char b[24];
        hexd(b, r);
        b[8] = '\r';
        b[9] = '\n';
        b[10] = 0;
        OutputDebugStringA("USER32 back ");
        OutputDebugStringA(b);
    }
#endif
    return r;
}

static u32 slen(const char *s)
{
    u32 n = 0;
    while (s[n])
        n++;
    return n;
}

/* a string's 16:16 pointer (an integer resource name, HIWORD 0, as it is);
   free with unptr */
static u32 str16(const char *s)
{
    if (!s || !((u32)s >> 16))
        return (u32)s;
    return k_ptr(s, slen(s) + 1);
}

static void unptr(u32 p16, const void *orig)
{
    if (p16 && ((u32)orig >> 16))
        k_free(p16);
}

static u16 inst16(void)
{
    return helpers() ? (u16)k_instance() : 0;
}

/* CW_USEDEFAULT, 80000000h in Win32, is 8000h in 16 bits */
static u16 coord16(int v)
{
    return v == (int)CW_USEDEFAULT ? 0x8000u : (u16)v;
}

/* ---- the 16-bit MSG ---- */

#pragma pack(push, 1)
typedef struct {
    u16 hwnd, message, wParam;
    u32 lParam, time;
    short x, y;
} MSG16;

typedef struct {
    u16 style;
    u32 lpfnWndProc;
    short cbClsExtra, cbWndExtra;
    u16 hInstance, hIcon, hCursor, hbrBackground;
    u32 lpszMenuName, lpszClassName;
} WNDCLASS16;
#pragma pack(pop)

static void msg_in(MSG *m, const MSG16 *s)
{
    m->hwnd = (HWND)(u32)s->hwnd;
    m->message = s->message;
    m->wParam = s->wParam;
    m->lParam = s->lParam;
    m->time = s->time;
    m->pt.x = s->x;
    m->pt.y = s->y;
}

static void msg_out(MSG16 *d, const MSG *m)
{
    d->hwnd = (u16)(u32)m->hwnd;
    d->message = (u16)m->message;
    d->wParam = (u16)m->wParam;
    d->lParam = m->lParam;
    d->time = m->time;
    d->x = (short)m->pt.x;
    d->y = (short)m->pt.y;
}

/* ---- the API ---- */

ATOM WINAPI RegisterClassA(const WNDCLASSA *wc)
{
    WNDCLASS16 c;
    u32 p, menu, cls;
    ATOM r;
    ARGS a;
    PROC16(f, "REGISTERCLASS");
    if (!wc || !helpers())
        return 0;
    c.style = (u16)wc->style;
    /* the procedure: a 16-bit one that calls the Win32 one with (HWND,
       UINT, WPARAM, LPARAM) */
    c.lpfnWndProc = k_cb((u32)wc->lpfnWndProc, 5, 0);
    c.cbClsExtra = (short)wc->cbClsExtra;
    c.cbWndExtra = (short)wc->cbWndExtra;
    c.hInstance = inst16();
    c.hIcon = (u16)(u32)wc->hIcon;
    c.hCursor = (u16)(u32)wc->hCursor;
    c.hbrBackground = (u16)(u32)wc->hbrBackground;
    c.lpszMenuName = menu = str16(wc->lpszMenuName);
    c.lpszClassName = cls = str16(wc->lpszClassName);
    p = k_ptr(&c, sizeof c);
    a.n = 0;
    ad(&a, p);
    r = (ATOM)call(f, &a);
    k_free(p);
    unptr(menu, wc->lpszMenuName);
    unptr(cls, wc->lpszClassName);
    return r;
}

HWND WINAPI CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR title, DWORD style, int x, int y,
                            int w, int h, HWND parent, HMENU menu, HINSTANCE hi, LPVOID param)
{
    u32 c16, t16, r;
    ARGS a;
    PROC16(f, "CREATEWINDOWEX");
    (void)hi;
    if (!helpers())
        return NULL;
    c16 = str16(cls);
    t16 = str16(title);
    a.n = 0;
    ad(&a, ex);
    ad(&a, c16);
    ad(&a, t16);
    ad(&a, style);
    aw(&a, coord16(x));
    aw(&a, coord16(y));
    aw(&a, coord16(w));
    aw(&a, coord16(h));
    aw(&a, (u32)parent);
    aw(&a, (u32)menu);
    aw(&a, inst16());
    ad(&a, (u32)param);                 /* (UNVERIFIED: passed as it is) */
    r = call(f, &a) & 0xFFFFu;
    unptr(c16, cls);
    unptr(t16, title);
    return (HWND)r;
}

static u32 hwnd_call(const char *name, HWND hw, u32 *cache)
{
    ARGS a;
    if (!*cache && helpers())
        *cache = k_getproc("USER", name);
    a.n = 0;
    aw(&a, (u32)hw);
    return call(*cache, &a);
}

BOOL WINAPI ShowWindow(HWND hw, int cmd)
{
    ARGS a;
    PROC16(f, "SHOWWINDOW");
    a.n = 0;
    aw(&a, (u32)hw);
    aw(&a, (u32)cmd);
    return (BOOL)(call(f, &a) & 0xFFFFu);
}

BOOL WINAPI UpdateWindow(HWND hw)
{
    static u32 f;
    hwnd_call("UPDATEWINDOW", hw, &f);
    return TRUE;                        /* (void in 16 bits) */
}

BOOL WINAPI DestroyWindow(HWND hw)
{
    static u32 f;
    return (BOOL)(hwnd_call("DESTROYWINDOW", hw, &f) & 0xFFFFu);
}

VOID WINAPI PostQuitMessage(int code)
{
    ARGS a;
    PROC16(f, "POSTQUITMESSAGE");
    a.n = 0;
    aw(&a, (u32)code);
    call(f, &a);
}

UINT WINAPI SetTimer(HWND hw, UINT id, UINT ms, TIMERPROC proc)
{
    ARGS a;
    u32 p16 = 0;
    PROC16(f, "SETTIMER");
    if (proc && helpers())
        p16 = k_cb((u32)proc, 5, 0);    /* (HWND, UINT, UINT, DWORD), as a window procedure */
    a.n = 0;
    aw(&a, (u32)hw);
    aw(&a, id);
    aw(&a, ms > 0xFFFFu ? 0xFFFFu : ms);
    ad(&a, p16);
    return call(f, &a) & 0xFFFFu;
}

BOOL WINAPI KillTimer(HWND hw, UINT id)
{
    ARGS a;
    PROC16(f, "KILLTIMER");
    a.n = 0;
    aw(&a, (u32)hw);
    aw(&a, id);
    return (BOOL)(call(f, &a) & 0xFFFFu);
}

/* a system resource (no instance), or one of the program's (UNVERIFIED:
   the Win32 program's own resources are not reached yet: its 16-bit
   module has none) */
static HANDLE load_res(const char *proc, u32 *cache, HINSTANCE hi, LPCSTR name)
{
    ARGS a;
    u32 n16, r;
    if (!*cache && helpers())
        *cache = k_getproc("USER", proc);
    n16 = str16(name);
    a.n = 0;
    aw(&a, hi ? inst16() : 0);
    ad(&a, n16);
    r = call(*cache, &a) & 0xFFFFu;
    unptr(n16, name);
    return (HANDLE)r;
}

HCURSOR WINAPI LoadCursorA(HINSTANCE hi, LPCSTR name)
{
    static u32 f;
    return (HCURSOR)load_res("LOADCURSOR", &f, hi, name);
}

HICON WINAPI LoadIconA(HINSTANCE hi, LPCSTR name)
{
    static u32 f;
    return (HICON)load_res("LOADICON", &f, hi, name);
}

/* a message call with a 16-bit MSG over a local copy */
static BOOL get_msg(const char *proc, u32 *cache, MSG *m, HWND hw, UINT lo, UINT hi,
                    UINT remove, BOOL peek)
{
    MSG16 s;
    ARGS a;
    u32 p, r;
    if (!*cache && helpers())
        *cache = k_getproc("USER", proc);
    if (!m || !*cache)
        return FALSE;
    p = k_ptr(&s, sizeof s);
    a.n = 0;
    ad(&a, p);
    aw(&a, (u32)hw);
    aw(&a, lo);
    aw(&a, hi);
    if (peek)
        aw(&a, remove);
    r = call(*cache, &a) & 0xFFFFu;
    k_free(p);
    msg_in(m, &s);
#ifdef USER32_TRACE
    {
        char b[48];
        hexd(b, ((u32)s.hwnd << 16) | s.message);
        b[8] = ' ';
        hexd(b + 9, s.lParam);
        b[17] = '\r';
        b[18] = '\n';
        b[19] = 0;
        OutputDebugStringA("USER32 msg ");
        OutputDebugStringA(b);
    }
#endif
    return (BOOL)r;
}

BOOL WINAPI GetMessageA(LPMSG m, HWND hw, UINT lo, UINT hi)
{
    static u32 f;
    BOOL r = get_msg("GETMESSAGE", &f, m, hw, lo, hi, 0, FALSE);
    return r;
}

BOOL WINAPI PeekMessageA(LPMSG m, HWND hw, UINT lo, UINT hi, UINT remove)
{
    static u32 f;
    return get_msg("PEEKMESSAGE", &f, m, hw, lo, hi, remove, TRUE);
}

static u32 msg_call(const char *proc, u32 *cache, const MSG *m)
{
    MSG16 s;
    ARGS a;
    u32 p, r;
    if (!*cache && helpers())
        *cache = k_getproc("USER", proc);
    if (!m || !*cache)
        return 0;
    msg_out(&s, m);
    p = k_ptr(&s, sizeof s);
    a.n = 0;
    ad(&a, p);
    r = call(*cache, &a);
    k_free(p);
    return r;
}

BOOL WINAPI TranslateMessage(const MSG *m)
{
    static u32 f;
    return (BOOL)(msg_call("TRANSLATEMESSAGE", &f, m) & 0xFFFFu);
}

LONG WINAPI DispatchMessageA(const MSG *m)
{
    static u32 f;
    return (LONG)msg_call("DISPATCHMESSAGE", &f, m);
}

LRESULT WINAPI DefWindowProcA(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
    ARGS a;
    PROC16(f, "DEFWINDOWPROC");
    a.n = 0;
    aw(&a, (u32)hw);
    aw(&a, msg);
    aw(&a, wp);
    ad(&a, (u32)lp);
    return (LRESULT)call(f, &a);
}

int WINAPI MessageBoxA(HWND hw, LPCSTR text, LPCSTR cap, UINT type)
{
    ARGS a;
    u32 t16, c16, r;
    PROC16(f, "MESSAGEBOX");
    if (!helpers())
        return 0;
    t16 = str16(text);
    c16 = str16(cap);
    a.n = 0;
    aw(&a, (u32)hw);
    ad(&a, t16);
    ad(&a, c16);
    aw(&a, type);
    r = call(f, &a) & 0xFFFFu;
    unptr(t16, text);
    unptr(c16, cap);
    return (int)r;
}

BOOL WINAPI user32_entry(HINSTANCE hi, DWORD reason, LPVOID res)
{
    (void)hi, (void)res;
    if (reason == DLL_PROCESS_ATTACH)
        return helpers();
    return TRUE;
}
