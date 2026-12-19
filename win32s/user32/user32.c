/*
 * user32.c - w16's USER32.DLL for its own Win32s: the functions whose
 * arguments need more than the generated thunks (tools/mkthunk32.py,
 * user32.spec) give: classes and windows (procedures, the program's
 * instance, its class menus), window and class longs, painting
 * structures, callbacks (enumerations, timers, hooks, GrayString),
 * menus, scroll information, the clipboard, system parameters.
 * Messages: msg.c; resources and dialogs: res.c; rectangles, characters
 * and wsprintf: misc.c; DDE: dde.c.
 *
 * As Win32s's (Win32s Programmer's Reference): HWNDs and the other
 * handles are the 16-bit ones, zero-extended; the program's windows and
 * classes are its 16-bit task's (WIN32S.EXE's instance, W32S_Instance16).
 */
#include "thunk32.h"
#include "user32i.h"

#define LOW(v)  ((u32)(v) & 0xFFFFu)
#define HIGH(v) (((u32)(v) >> 16) & 0xFFFFu)

u32 __stdcall LoadMenuA(u32 hinst, u32 name);
u32 __stdcall GetCurrentThreadId(void);
u32 __stdcall GetCurrentProcessId(void);

/* CW_USEDEFAULT, 80000000h in Win32, is 8000h in 16 bits */
static u32 coord16(u32 v)
{
    return v == 0x80000000u ? 0x8000u : LOW(v);
}

static int ieq(const char *a, const char *b)
{
    while (*a && *b) {
        char x = *a++, y = *b++;
        if (x >= 'a' && x <= 'z') x = (char)(x - 32);
        if (y >= 'a' && y <= 'z') y = (char)(y - 32);
        if (x != y)
            return 0;
    }
    return *a == *b;
}

/* ---- the classes' menus (a menu name is a resource of the Win32
   module's, which 16-bit USER cannot load: the window gets it at
   CreateWindow) ---- */

typedef struct { char name[64]; u32 hinst, menu; } CLSMENU;
static CLSMENU clsmenu[64];
static u32 nclsmenu;

/* a class name as a key: an integer atom as "#n" */
static void class_key(char *d, const char *cls)
{
    u32 i = 0;
    if (!((u32)cls >> 16)) {
        u32 v = (u32)cls, k = 6;
        char t[8];
        t[--k] = 0;
        do t[--k] = (char)('0' + v % 10); while ((v /= 10) && k > 1);
        t[--k] = '#';
        cls = t + k;
        while (cls[i] && i < 63) { d[i] = cls[i]; i++; }
        d[i] = 0;
        return;
    }
    while (cls[i] && i < 63) { d[i] = cls[i]; i++; }
    d[i] = 0;
}

static void class_menu_set(const char *cls, u32 hinst, u32 menu)
{
    char k[64];
    u32 i;
    class_key(k, cls);
    for (i = 0; i < nclsmenu; i++)
        if (ieq(clsmenu[i].name, k))
            break;
    if (i == nclsmenu) {
        if (nclsmenu == sizeof clsmenu / sizeof clsmenu[0])
            return;
        nclsmenu++;
    }
    t32_copy(clsmenu[i].name, k, sizeof k);
    clsmenu[i].hinst = hinst;
    clsmenu[i].menu = menu;
}

static CLSMENU *class_menu(const char *cls)
{
    char k[64];
    u32 i;
    if (!nclsmenu)
        return 0;
    class_key(k, cls);
    for (i = 0; i < nclsmenu; i++)
        if (ieq(clsmenu[i].name, k))
            return &clsmenu[i];
    return 0;
}

static CLSMENU *window_class_menu(u32 hwnd)
{
    char b[64];
    u32 n;
    if (!nclsmenu)
        return 0;
    n = GetClassNameA(hwnd, b, sizeof b);
    b[n < 63 ? n : 63] = 0;
    return class_menu(b);
}

/* ---- classes ---- */

#pragma pack(push, 1)
typedef struct {
    u16 style;
    u32 lpfnWndProc;
    s16 cbClsExtra, cbWndExtra;
    u16 hInstance, hIcon, hCursor, hbrBackground;
    u32 lpszMenuName, lpszClassName;
} WNDCLASS16;
#pragma pack(pop)

typedef struct {
    u32 style, lpfnWndProc;
    s32 cbClsExtra, cbWndExtra;
    u32 hInstance, hIcon, hCursor, hbrBackground, lpszMenuName, lpszClassName;
} WNDCLASS32;

static u32 register_class(const WNDCLASS32 *wc)
{
    WNDCLASS16 c;
    u32 p, cls, r;
    T16ARGS a;
    USER16(f, "REGISTERCLASS");
    if (!wc)
        return 0;
    c.style = (u16)wc->style;
    c.lpfnWndProc = proc_to16(wc->lpfnWndProc);
    c.cbClsExtra = (s16)wc->cbClsExtra;
    c.cbWndExtra = (s16)wc->cbWndExtra;
    c.hInstance = (u16)inst_to16(wc->hInstance ? wc->hInstance : 1);
    c.hIcon = (u16)wc->hIcon;
    c.hCursor = (u16)wc->hCursor;
    c.hbrBackground = (u16)wc->hbrBackground;
    c.lpszMenuName = 0;                 /* (class_menu_set) */
    c.lpszClassName = cls = t32_str((const char *)wc->lpszClassName);
    p = t32_ptr(&c, sizeof c);
    a.n = 0;
    t32_d(&a, p);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(p);
    t32_unstr(cls, (const char *)wc->lpszClassName);
    if (r && wc->lpszMenuName)
        class_menu_set((const char *)wc->lpszClassName, wc->hInstance, wc->lpszMenuName);
    return r;
}

u32 __stdcall RegisterClassA__(const WNDCLASS32 *wc)
{
    return register_class(wc);
}

/* WNDCLASSEX: cbSize first, hIconSm last (no small icons in 3.1) */
u32 __stdcall RegisterClassExA__(const u32 *wcx)
{
    return wcx ? register_class((const WNDCLASS32 *)(wcx + 1)) : 0;
}

static u32 class_info(u32 hinst, const char *name, WNDCLASS32 *wc)
{
    WNDCLASS16 c;
    T16ARGS a;
    u32 p, s, r;
    CLSMENU *cm;
    USER16(f, "GETCLASSINFO");
    if (!wc)
        return 0;
    s = t32_str(name);
    p = t32_ptr(&c, sizeof c);
    a.n = 0;
    t32_w(&a, inst_to16(hinst));
    t32_d(&a, s);
    t32_d(&a, p);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(p);
    t32_unstr(s, name);
    if (!r)
        return 0;
    wc->style = c.style;
    wc->lpfnWndProc = proc_to32(c.lpfnWndProc);
    wc->cbClsExtra = c.cbClsExtra;
    wc->cbWndExtra = c.cbWndExtra;
    wc->hInstance = inst_to32(c.hInstance);
    wc->hIcon = c.hIcon;
    wc->hCursor = c.hCursor;
    wc->hbrBackground = c.hbrBackground;
    wc->lpszMenuName = c.lpszMenuName >> 16 ? t32_flat(c.lpszMenuName) : c.lpszMenuName;
    cm = class_menu(name);
    if (cm)
        wc->lpszMenuName = cm->menu;
    wc->lpszClassName = (u32)name;
    return r;
}

/* the class's atom, as 16-bit USER's GetClassInfo gives it, sign-extended
   (3.1's Win32s, W32RE: RICHEDIT's FFFFC660h) */
u32 __stdcall GetClassInfoA__(u32 hinst, const char *name, WNDCLASS32 *wc)
{
    return (u32)(s32)(s16)class_info(hinst, name, wc);
}

u32 __stdcall GetClassInfoExA__(u32 hinst, const char *name, u32 *wcx)
{
    if (!wcx || !class_info(hinst, name, (WNDCLASS32 *)(wcx + 1)))
        return 0;
    wcx[11] = wcx[6];                   /* hIconSm: the icon */
    return 1;
}

u32 __stdcall UnregisterClassA__(const char *name, u32 hinst)
{
    T16ARGS a;
    u32 s, r;
    USER16(f, "UNREGISTERCLASS");
    s = t32_str(name);
    a.n = 0;
    t32_d(&a, s);
    t32_w(&a, inst_to16(hinst ? hinst : 1));
    r = t32_call(f, &a) & 0xFFFFu;
    t32_unstr(s, name);
    return r;
}

static u32 word_call(const char *name, u32 *cache, u32 h, u32 i)
{
    T16ARGS a;
    if (!*cache)
        *cache = t32_proc("USER", name);
    a.n = 0;
    t32_w(&a, h);
    t32_w(&a, i);
    return t32_call(*cache, &a);
}

static u32 word_set(const char *name, u32 *cache, u32 h, u32 i, u32 v, int dword)
{
    T16ARGS a;
    if (!*cache)
        *cache = t32_proc("USER", name);
    a.n = 0;
    t32_w(&a, h);
    t32_w(&a, i);
    if (dword)
        t32_d(&a, v);
    else
        t32_w(&a, v);
    return t32_call(*cache, &a);
}

static u32 gcw, gcl, scw, scl, gww, gwl, sww, swl;

u32 __stdcall GetClassLongA(u32 hwnd, u32 idx)
{
    s32 i = (s32)idx;
    switch (i) {
    case -24:                           /* GCL_WNDPROC */
        return proc_to32(word_call("GETCLASSLONG", &gcl, hwnd, idx));
    case -8: {                          /* GCL_MENUNAME */
        u32 v = word_call("GETCLASSLONG", &gcl, hwnd, idx);
        CLSMENU *cm = window_class_menu(hwnd);
        if (cm)
            return cm->menu;
        return v >> 16 ? t32_flat(v) : v;
    }
    case -16:                           /* GCL_HMODULE */
        return inst_to32(word_call("GETCLASSWORD", &gcw, hwnd, idx));
    case -10: case -12: case -14: case -18: case -20: case -26: case -32:
        return LOW(word_call("GETCLASSWORD", &gcw, hwnd, idx));
    }
    return word_call("GETCLASSLONG", &gcl, hwnd, idx);
}

u32 __stdcall SetClassLongA(u32 hwnd, u32 idx, u32 v)
{
    s32 i = (s32)idx;
    switch (i) {
    case -24:
        return proc_to32(word_set("SETCLASSLONG", &scl, hwnd, idx, proc_to16(v), 1));
    case -8:
        return 0;                       /* (UNVERIFIED) */
    case -16:
        return inst_to32(word_set("SETCLASSWORD", &scw, hwnd, idx, inst_to16(v), 0));
    case -10: case -12: case -14: case -18: case -20: case -26: case -32:
        return LOW(word_set("SETCLASSWORD", &scw, hwnd, idx, v, 0));
    }
    return word_set("SETCLASSLONG", &scl, hwnd, idx, v, 1);
}

/* a dialog box's window (its class #32770)? DWL_DLGPROC is a procedure there */
static int is_dialog(u32 hwnd)
{
    return LOW(word_call("GETCLASSWORD", &gcw, hwnd, (u32)-32)) == 0x8002u;
}

/* GWL_USERDATA, which 3.1 has not: two properties */
static const char ud_lo[] = "W32sUserDataLo", ud_hi[] = "W32sUserDataHi";

static u32 prop_get(u32 hwnd, const char *name)
{
    T16ARGS a;
    u32 s, r;
    USER16(f, "GETPROP");
    s = t32_str(name);
    a.n = 0;
    t32_w(&a, hwnd);
    t32_d(&a, s);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(s);
    return r;
}

static void prop_set(u32 hwnd, const char *name, u32 v)
{
    T16ARGS a;
    u32 s;
    USER16(f, "SETPROP");
    USER16(rm, "REMOVEPROP");
    s = t32_str(name);
    a.n = 0;
    t32_w(&a, hwnd);
    t32_d(&a, s);
    if (v) {
        t32_w(&a, v);
        t32_call(f, &a);
    } else {
        t32_call(rm, &a);
    }
    t32_free(s);
}

/* ---- window properties ----
   Win32s keeps a property's whole 32-bit value (tests/win32s/w32ut.c,
   [W32UT] prop=1: 12345678 back as set, by name and by atom), where 3.1's
   USER keeps a word. The low word is the property itself, as 16-bit code
   sees it; a high word that is not 0 is a second property, named
   shadow_pfx "#" and the name's atom in hex (made for every property,
   its high word 0 too, as Win32s 1.30c's: two 16-bit properties each),
   which EnumPropsA skips.
   (Photoshop 4.0.1 keeps a 16:16 window procedure in one, and called its
   offset alone.) */
static const char shadow_pfx[] = "W32sHi:";

/** @brief The shadow property's name.
 *  @param b a buffer of 300 bytes @param name the property's name or atom
 *  @return b */
static char *shadow_name(char *b, u32 name)
{
    u32 n = sizeof shadow_pfx - 1, i;
    t32_copy(b, shadow_pfx, n);
    b[n++] = '#';
    for (i = 0; i < 4; i++)
        b[n++] = "0123456789ABCDEF"[(name >> (12 - 4 * i)) & 15];
    b[n] = 0;
    return b;
}

/** @brief A property name's atom: an atom as it is, a string's global
 *  atom (USER's properties hold one while the window has the property).
 *  @param name a string or an atom @return the atom (0: none) */
static u32 name_atom(u32 name)
{
    static u32 gfa;
    T16ARGS a;
    u32 s, r;
    if (!(name >> 16))
        return name;
    if (!gfa)
        gfa = t32_proc("USER", "GLOBALFINDATOM");      /* (USER.268-271, as 3.1's) */
    s = t32_str((const char *)name);
    a.n = 0;
    t32_d(&a, s);
    r = t32_call(gfa, &a) & 0xFFFFu;
    t32_free(s);
    return r;
}

/** @brief A 16-bit USER property call (GetProp, RemoveProp: two
 *  arguments; SetProp: three).
 *  @param f the procedure @param hwnd the window @param name a string or
 *  an atom @param set 1 with a value @param v the value (a word)
 *  @return its answer, a word */
static u32 prop16(u32 f, u32 hwnd, u32 name, int set, u32 v)
{
    T16ARGS a;
    u32 s = name >> 16 ? t32_str((const char *)name) : name, r;
    a.n = 0;
    t32_w(&a, hwnd);
    t32_d(&a, s);
    if (set)
        t32_w(&a, v);
    r = t32_call(f, &a) & 0xFFFFu;
    if (name >> 16)
        t32_free(s);
    return r;
}

/**
 * @brief Whether a window is there (16-bit IsWindow): SetPropA, RemovePropA
 *        and EnumPropsA fail on one that is not with ERROR_INVALID_PARAMETER
 *        (87), EnumPropsA answering 0; GetPropA gives 0 and leaves the last
 *        error (Win32s 1.30c: W32UT, [W32UT] prop=1).
 * @param hwnd the window
 * @return nonzero if it is there
 */
static int prop_win_ok(u32 hwnd)
{
    T16ARGS a;
    USER16(f, "ISWINDOW");
    a.n = 0;
    t32_w(&a, hwnd);
    if (t32_call(f, &a) & 0xFFFFu)
        return 1;
    SetLastError(0x57);
    return 0;
}

/** @brief GetPropA: the value, both words. @param hwnd the window
 *  @param name a string or an atom @return the value (0: none) */
u32 __stdcall GetPropA(u32 hwnd, const char *name)
{
    char b[16];
    u32 at = name_atom((u32)name);
    USER16(f, "GETPROP");
    if (!at)
        return 0;
    return prop16(f, hwnd, (u32)name, 0, 0)
         | prop16(f, hwnd, (u32)shadow_name(b, at), 0, 0) << 16;
}

/** @brief SetPropA: both words kept. @param hwnd the window
 *  @param name a string or an atom @param v the value
 *  @return nonzero if it was set */
u32 __stdcall SetPropA(u32 hwnd, const char *name, u32 v)
{
    char b[16];
    u32 r, at;
    USER16(f, "SETPROP");
    USER16(rm, "REMOVEPROP");
    if (!prop_win_ok(hwnd))
        return 0;
    r = prop16(f, hwnd, (u32)name, 1, LOW(v));
    if (!r || !(at = name_atom((u32)name)))
        return r;
    /* (the high word's property made for every value, 0 too: Win32s
       1.30c's 16-bit EnumProps gives two properties for each, W32UT) */
    (void)rm;
    prop16(f, hwnd, (u32)shadow_name(b, at), 1, HIGH(v));
    return r;
}

/** @brief RemovePropA: the value it had, both words. @param hwnd the
 *  window @param name a string or an atom @return the value (0: none) */
u32 __stdcall RemovePropA(u32 hwnd, const char *name)
{
    char b[16];
    u32 at = name_atom((u32)name), hi;
    USER16(rm, "REMOVEPROP");
    if (!prop_win_ok(hwnd) || !at)
        return 0;
    hi = prop16(rm, hwnd, (u32)shadow_name(b, at), 0, 0);   /* (first: the name's atom lives while the property does) */
    return prop16(rm, hwnd, (u32)name, 0, 0) | hi << 16;
}

u32 __stdcall GetWindowLongA(u32 hwnd, u32 idx)
{
    s32 i = (s32)idx;
    switch (i) {
    case -4:                            /* GWL_WNDPROC */
        return proc_to32(word_call("GETWINDOWLONG", &gwl, hwnd, idx));
    case -6:                            /* GWL_HINSTANCE */
        return inst_to32(word_call("GETWINDOWWORD", &gww, hwnd, idx));
    case -8:                            /* GWL_HWNDPARENT */
    case -12:                           /* GWL_ID */
        return LOW(word_call("GETWINDOWWORD", &gww, hwnd, idx));
    case -21:                           /* GWL_USERDATA */
        return prop_get(hwnd, ud_lo) | (prop_get(hwnd, ud_hi) << 16);
    case 4:                             /* DWL_DLGPROC */
        if (is_dialog(hwnd))
            return proc_to32(word_call("GETWINDOWLONG", &gwl, hwnd, idx));
        break;
    }
    return word_call("GETWINDOWLONG", &gwl, hwnd, idx);
}

u32 __stdcall SetWindowLongA(u32 hwnd, u32 idx, u32 v)
{
    s32 i = (s32)idx;
    switch (i) {
    case -4:
        return proc_to32(word_set("SETWINDOWLONG", &swl, hwnd, idx, proc_to16(v), 1));
    case -6:
        return inst_to32(word_set("SETWINDOWWORD", &sww, hwnd, idx, inst_to16(v), 0));
    case -8:
    case -12:
        return LOW(word_set("SETWINDOWWORD", &sww, hwnd, idx, v, 0));
    case -21: {
        u32 old = GetWindowLongA(hwnd, idx);
        prop_set(hwnd, ud_lo, LOW(v));
        prop_set(hwnd, ud_hi, HIGH(v));
        return old;
    }
    case 4:
        if (is_dialog(hwnd))
            return proc_to32(word_set("SETWINDOWLONG", &swl, hwnd, idx, proc_to16(v), 1));
        break;
    }
    return word_set("SETWINDOWLONG", &swl, hwnd, idx, v, 1);
}

/* ---- windows ---- */

u32 __stdcall CreateWindowExA__(u32 ex, const char *cls, const char *title, u32 style,
                              u32 x, u32 y, u32 w, u32 h, u32 parent, u32 menu,
                              u32 hinst, u32 param)
{
    u32 c16, t16, r, pp = 0;
    u16 ccs[2];
    T16ARGS a;
    USER16(f, "CREATEWINDOWEX");
    if (!t32_init())
        return 0;
    /* the class's menu, for a window that is not a child */
    if (!menu && !(style & 0x40000000u)) {
        CLSMENU *cm = class_menu(cls);
        if (cm)
            menu = LoadMenuA(cm->hinst, cm->menu);
    }
    /* MDICLIENT's CLIENTCREATESTRUCT: two words in 16 bits */
    if (param && ((u32)cls >> 16) && ieq(cls, "MDICLIENT")) {
        ccs[0] = (u16)((u32 *)param)[0];
        ccs[1] = (u16)((u32 *)param)[1];
        param = pp = t32_ptr(ccs, sizeof ccs);
    }
    c16 = t32_str(cls);
    t16 = t32_str(title);
    a.n = 0;
    t32_d(&a, ex);
    t32_d(&a, c16);
    t32_d(&a, t16);
    t32_d(&a, style);
    t32_w(&a, coord16(x));
    t32_w(&a, coord16(y));
    t32_w(&a, coord16(w));
    t32_w(&a, coord16(h));
    t32_w(&a, parent);
    t32_w(&a, menu);
    t32_w(&a, inst_to16(hinst ? hinst : 1));
    t32_d(&a, param);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_unstr(c16, cls);
    t32_unstr(t16, title);
    t32_free(pp);
    return r;
}

u32 __stdcall IsWindowUnicode(u32 hwnd)
{
    (void)hwnd;
    return 0;
}

u32 __stdcall SetForegroundWindow(u32 hwnd)
{
    T16ARGS a;
    USER16(f, "SETACTIVEWINDOW");
    a.n = 0;
    t32_w(&a, hwnd);
    return t32_call(f, &a) & 0xFFFFu;  /* (the window active before: 3.1's Win32s) */
}

#pragma pack(push, 1)
typedef struct {
    u16 length, flags, showCmd;
    POINT16 ptMin, ptMax;
    RECT16 rcNormal;
} WINDOWPLACEMENT16;
#pragma pack(pop)

static u32 placement(const char *proc, u32 *cache, u32 hwnd, u32 *wp, int set)
{
    WINDOWPLACEMENT16 p;
    T16ARGS a;
    u32 p16, r;
    if (!wp)
        return 0;
    if (!*cache)
        *cache = t32_proc("USER", proc);
    p.length = sizeof p;
    p.flags = (u16)wp[1];
    p.showCmd = (u16)wp[2];
    t32_pt_in(&p.ptMin, (u32)&wp[3]);
    t32_pt_in(&p.ptMax, (u32)&wp[5]);
    t32_rect_in(&p.rcNormal, (u32)&wp[7]);
    p16 = t32_ptr(&p, sizeof p);
    a.n = 0;
    t32_w(&a, hwnd);
    t32_d(&a, p16);
    r = t32_call(*cache, &a) & 0xFFFFu;
    t32_free(p16);
    if (!set) {
        wp[0] = 44;
        wp[1] = p.flags;
        wp[2] = p.showCmd;
        t32_pt_out((u32)&wp[3], &p.ptMin);
        t32_pt_out((u32)&wp[5], &p.ptMax);
        t32_rect_out((u32)&wp[7], &p.rcNormal);
    }
    return r;
}

u32 __stdcall GetWindowPlacement__(u32 hwnd, u32 *wp)
{
    static u32 f;
    return placement("GETWINDOWPLACEMENT", &f, hwnd, wp, 0);
}

u32 __stdcall SetWindowPlacement__(u32 hwnd, u32 *wp)
{
    static u32 f;
    return placement("SETWINDOWPLACEMENT", &f, hwnd, wp, 1);
}

u32 __stdcall MapWindowPoints__(u32 from, u32 to, u32 pts, u32 n)
{
    POINT16 *v;
    T16ARGS a;
    u32 p, i;
    s32 dx, dy;
    USER16(f, "MAPWINDOWPOINTS");
    v = (POINT16 *)t32_alloc((n + 1) * sizeof *v);
    if (!v)
        return 0;
    for (i = 0; i < n; i++)
        t32_pt_in(&v[i], pts + i * 8);
    v[n].x = v[n].y = 0;                /* the origin: the result's offsets */
    p = t32_ptr(v, (n + 1) * sizeof *v);
    a.n = 0;
    t32_w(&a, from);
    t32_w(&a, to);
    t32_d(&a, p);
    t32_w(&a, n + 1);
    t32_call(f, &a);
    t32_free(p);
    for (i = 0; i < n; i++)
        t32_pt_out(pts + i * 8, &v[i]);
    dx = v[n].x;
    dy = v[n].y;
    t32_mfree(v);
    return LOW(dx) | ((u32)LOW(dy) << 16);
}

u32 __stdcall GetWindowThreadProcessId__(u32 hwnd, u32 *pid)
{
    static u32 gt;
    T16ARGS a;
    u32 task, cur;
    USER16(f, "GETWINDOWTASK");
    if (!gt)
        gt = t32_proc("KERNEL", "GETCURRENTTASK");
    a.n = 0;
    t32_w(&a, hwnd);
    task = t32_call(f, &a) & 0xFFFFu;
    a.n = 0;
    cur = t32_call(gt, &a) & 0xFFFFu;
    if (task && task == cur) {
        if (pid)
            *pid = GetCurrentProcessId();
        return GetCurrentThreadId();
    }
    if (pid)
        *pid = task;
    return task;
}

/* ---- enumerations: one 16-bit procedure each, the Win32 one and its
   lParam in a context the 16-bit lParam points at ---- */

typedef u32 (__stdcall *ENUM2)(u32, u32);
typedef u32 (__stdcall *ENUM3)(u32, u32, u32);
typedef u32 (__stdcall *ENUM4)(u32, u32, u32, u32);
typedef struct { u32 proc, lp; } ENUMCTX;

/* (HWND, LPARAM): hwnd, the lParam's high and low words */
static u32 __stdcall enum_wnd_in(u32 hwnd, u32 hi, u32 lo)
{
    ENUMCTX *c = (ENUMCTX *)(lo | (hi << 16));
    return ((ENUM2)c->proc)(hwnd, c->lp) ? 1 : 0;
}

static u32 enum_stub(void)
{
    static u32 s;
    if (!s)
        s = t32_cb((u32)enum_wnd_in, 3, T32_CB_WORDS);
    return s;
}

u32 __stdcall EnumWindows__(u32 proc, u32 lp)
{
    ENUMCTX c;
    T16ARGS a;
    USER16(f, "ENUMWINDOWS");
    if (!proc)
        return 0;
    c.proc = proc;
    c.lp = lp;
    a.n = 0;
    t32_d(&a, enum_stub());
    t32_d(&a, (u32)&c);
    return t32_call(f, &a) & 0xFFFFu;
}

u32 __stdcall EnumChildWindows__(u32 parent, u32 proc, u32 lp)
{
    ENUMCTX c;
    T16ARGS a;
    USER16(f, "ENUMCHILDWINDOWS");
    if (!proc)
        return 0;
    c.proc = proc;
    c.lp = lp;
    a.n = 0;
    t32_w(&a, parent);
    t32_d(&a, enum_stub());
    t32_d(&a, (u32)&c);
    return t32_call(f, &a) & 0xFFFFu;
}

u32 __stdcall EnumThreadWindows(u32 tid, u32 proc, u32 lp)
{
    static u32 gt;
    ENUMCTX c;
    T16ARGS a;
    u32 task;
    USER16(f, "ENUMTASKWINDOWS");
    if (!proc || tid != GetCurrentThreadId())
        return 0;
    if (!gt)
        gt = t32_proc("KERNEL", "GETCURRENTTASK");
    a.n = 0;
    task = t32_call(gt, &a) & 0xFFFFu;
    c.proc = proc;
    c.lp = lp;
    a.n = 0;
    t32_w(&a, task);
    t32_d(&a, enum_stub());
    t32_d(&a, (u32)&c);
    return t32_call(f, &a) & 0xFFFFu;
}

/* EnumPropsA: Win32s's order is the oldest first, each name its atom
   (tests/win32s/w32ut.c, [W32UT] prop=1: a string-named property's name
   came as its atom too), where 3.1's EnumProps gives the newest first,
   string atoms by name: the properties gathered by 16-bit EnumProps, then
   given out in reverse; GetPropA's shadows left out */
#define PROPS_MAX 256
typedef struct PROPENT { u32 atom, data; } PROPENT;
static PROPENT *props_buf;
static u32 props_n;

static u32 __stdcall enum_props_in(u32 hwnd, u32 sel, u32 off, u32 h)
{
    u32 s = (sel << 16) | off, i;
    (void)hwnd;
    if (sel) {
        s = t32_flat(s);
        for (i = 0; shadow_pfx[i] && ((const char *)s)[i] == shadow_pfx[i]; i++)
            ;
        if (!shadow_pfx[i])
            return 1;                   /* a shadow: not the program's */
        s = name_atom(s);
    }
    if (props_n < PROPS_MAX) {
        props_buf[props_n].atom = s;
        props_buf[props_n].data = LOW(h);
        props_n++;
    }
    return 1;
}

static u32 enum_props(u32 hwnd, u32 proc, u32 lp, int ex)
{
    static u32 stub;
    PROPENT buf[PROPS_MAX], *pb = props_buf;
    u32 pn = props_n, n, i;
    char b[32];
    s32 r = -1;
    T16ARGS a;
    USER16(f, "ENUMPROPS");
    USER16(g, "GETPROP");
    if (!proc)
        return (u32)-1;
    if (!prop_win_ok(hwnd))
        return 0;
    if (!stub)
        stub = t32_cb((u32)enum_props_in, 4, T32_CB_WORDS);
    props_buf = buf;
    props_n = 0;
    a.n = 0;
    t32_w(&a, hwnd);
    t32_d(&a, stub);
    t32_call(f, &a);
    n = props_n;
    props_buf = pb;
    props_n = pn;
    for (i = n; i-- > 0;) {
        u32 v = buf[i].data
              | prop16(g, hwnd, (u32)shadow_name(b, buf[i].atom), 0, 0) << 16;
        r = ex ? ((ENUM4)proc)(hwnd, buf[i].atom, v, lp) : ((ENUM3)proc)(hwnd, buf[i].atom, v);
        if (!r)
            break;
    }
    /* (Win32s 1.30c's answer, W32UT [W32UT] prop=1: -1 with no
       properties, 1 when the callback stopped it, 0 when it went to the
       end; the last error left as it was) */
    return n ? (u32)(r ? 0 : 1) : (u32)-1;
}

/** @brief EnumPropsA. @param hwnd the window @param proc the callback
 *  @return -1 (no properties), 1 (the callback stopped), 0 (to the end),
 *  0 with ERROR_INVALID_PARAMETER for a window that is not there */
u32 __stdcall EnumPropsA(u32 hwnd, u32 proc)
{
    return enum_props(hwnd, proc, 0, 0);
}

/** @brief EnumPropsExA, as EnumPropsA with the lParam given to the
 *  callback. @param hwnd the window @param proc the callback @param lp
 *  the lParam @return as EnumPropsA's */
u32 __stdcall EnumPropsExA(u32 hwnd, u32 proc, u32 lp)
{
    return enum_props(hwnd, proc, lp, 1);
}

/* ---- painting ---- */

/* the 16-bit PAINTSTRUCT (32 bytes) in the Win32 one's rgbReserved */
u32 __stdcall BeginPaint__(u32 hwnd, u32 *ps)
{
    T16ARGS a;
    u32 p, hdc;
    u16 *s;
    USER16(f, "BEGINPAINT");
    if (!ps)
        return 0;
    s = (u16 *)(ps + 8);
    p = t32_ptr(s, 32);
    a.n = 0;
    t32_w(&a, hwnd);
    t32_d(&a, p);
    hdc = t32_call(f, &a) & 0xFFFFu;
    t32_free(p);
    ps[0] = s[0];
    ps[1] = s[1];
    t32_rect_out((u32)&ps[2], (const RECT16 *)&s[2]);
    ps[6] = s[6];
    ps[7] = s[7];
    return hdc;
}

u32 __stdcall EndPaint(u32 hwnd, u32 *ps)
{
    T16ARGS a;
    u32 p;
    USER16(f, "ENDPAINT");
    if (!ps)
        return 0;
    p = t32_ptr(ps + 8, 32);
    a.n = 0;
    t32_w(&a, hwnd);
    t32_d(&a, p);
    t32_call(f, &a);
    t32_free(p);
    return 1;
}

u32 __stdcall DrawIconEx(u32 hdc, u32 x, u32 y, u32 icon, u32 cx, u32 cy, u32 step,
                         u32 hbr, u32 flags)
{
    T16ARGS a;
    USER16(f, "DRAWICON");
    (void)cx, (void)cy, (void)step, (void)hbr, (void)flags;
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, x);
    t32_w(&a, y);
    t32_w(&a, icon);
    return t32_call(f, &a) & 0xFFFFu;
}

u32 __stdcall GetSysColorBrush(u32 i);

static void fill(u32 hdc, s32 l, s32 t, s32 r, s32 b, u32 color)
{
    RECT16 rc;
    T16ARGS a;
    u32 p;
    USER16(f, "FILLRECT");
    if (r <= l || b <= t)
        return;
    rc.left = (s16)l; rc.top = (s16)t; rc.right = (s16)r; rc.bottom = (s16)b;
    p = t32_ptr(&rc, sizeof rc);
    a.n = 0;
    t32_w(&a, hdc);
    t32_d(&a, p);
    t32_w(&a, GetSysColorBrush(color));
    t32_call(f, &a);
    t32_free(p);
}

/* one ring of an edge: top and left in tl, bottom and right in br */
static void ring(u32 hdc, s32 *r, u32 sides, u32 tl, u32 br)
{
    if (sides & 2) fill(hdc, r[0], r[1], r[2], r[1] + 1, tl);     /* BF_TOP */
    if (sides & 1) fill(hdc, r[0], r[1], r[0] + 1, r[3], tl);     /* BF_LEFT */
    if (sides & 8) fill(hdc, r[0], r[3] - 1, r[2], r[3], br);     /* BF_BOTTOM */
    if (sides & 4) fill(hdc, r[2] - 1, r[1], r[2], r[3], br);     /* BF_RIGHT */
    if (sides & 1) r[0]++;
    if (sides & 2) r[1]++;
    if (sides & 4) r[2]--;
    if (sides & 8) r[3]--;
}

/* Windows 95's look in 3.1's colours: the light COLOR_BTNHIGHLIGHT (14h),
   the face COLOR_BTNFACE (0Fh), the shadow COLOR_BTNSHADOW (10h), the
   dark shadow COLOR_WINDOWFRAME (6) */
u32 __stdcall DrawEdge(u32 hdc, s32 *rc, u32 edge, u32 flags)
{
    s32 r[4];
    if (!rc)
        return 0;
    r[0] = rc[0]; r[1] = rc[1]; r[2] = rc[2]; r[3] = rc[3];
    if (edge & 3)                       /* BDR_RAISEDOUTER, BDR_SUNKENOUTER */
        ring(hdc, r, flags, (edge & 1) ? 0x0Fu : 0x10u, (edge & 1) ? 6u : 0x14u);
    if (edge & 0xC)                     /* BDR_RAISEDINNER, BDR_SUNKENINNER */
        ring(hdc, r, flags, (edge & 4) ? 0x14u : 6u, (edge & 4) ? 0x10u : 0x0Fu);
    if (flags & 0x800)                  /* BF_MIDDLE */
        fill(hdc, r[0], r[1], r[2], r[3], 0x0Fu);
    if (flags & 0x2000) {               /* BF_ADJUST */
        rc[0] = r[0]; rc[1] = r[1]; rc[2] = r[2]; rc[3] = r[3];
    }
    return 1;
}

u32 __stdcall DrawFrameControl(u32 hdc, s32 *rc, u32 type, u32 state)
{
    if (!hdc || !rc) {
        SetLastError(0x57);
        return 0;
    }
    if (type == 4 && (state & 0x1F) == 0x10)    /* DFC_BUTTON, DFCS_BUTTONPUSH */
        return DrawEdge(hdc, rc, (state & 0x200) ? 0xA : 0x5, 0x80F);  /* DFCS_PUSHED */
    return DrawEdge(hdc, rc, 0xA, 0x80F);       /* (UNVERIFIED: the other kinds) */
}

u32 __stdcall DrawTextA__(u32 hdc, const char *s, u32 n, u32 rc, u32 fmt)
{
    RECT16 r;
    T16ARGS a;
    u32 p, pr = 0, len, ret;
    USER16(f, "DRAWTEXT");
    if (!s)
        return 0;
    len = (s32)n < 0 ? t32_slen(s) + 1 : n;
    p = t32_ptr(s, len);
    if (rc) {
        t32_rect_in(&r, rc);
        pr = t32_ptr(&r, sizeof r);
    }
    a.n = 0;
    t32_w(&a, hdc);
    t32_d(&a, p);
    t32_w(&a, n);
    t32_d(&a, pr);
    t32_w(&a, fmt);
    ret = (u32)(s32)(s16)t32_call(f, &a);
    t32_free(p);
    if (rc) {
        t32_rect_out(rc, &r);
        t32_free(pr);
    }
    return ret;
}

/* GrayString's output procedure (HDC, LPARAM, int): hdc, lParam's
   words, the count */
static u32 gray_proc;

static u32 __stdcall gray_in(u32 hdc, u32 hi, u32 lo, u32 n)
{
    return ((ENUM3)gray_proc)(hdc, lo | (hi << 16), (u32)(s32)(s16)n) ? 1 : 0;
}

u32 __stdcall GrayStringA__(u32 hdc, u32 hbr, u32 proc, u32 lp, u32 n, u32 x, u32 y,
                          u32 w, u32 h)
{
    static u32 stub;
    T16ARGS a;
    u32 p = 0, prev = gray_proc, r;
    USER16(f, "GRAYSTRING");
    a.n = 0;
    t32_w(&a, hdc);
    t32_w(&a, hbr);
    if (proc) {
        if (!stub)
            stub = t32_cb((u32)gray_in, 4, T32_CB_WORDS);
        gray_proc = proc;
        t32_d(&a, stub);
        t32_d(&a, lp);
    } else {
        t32_d(&a, 0);
        p = (lp >> 16) ? t32_ptr((const void *)lp, n ? n : t32_slen((const char *)lp) + 1) : lp;
        t32_d(&a, p);
    }
    t32_w(&a, n);
    t32_w(&a, x);
    t32_w(&a, y);
    t32_w(&a, w);
    t32_w(&a, h);
    r = t32_call(f, &a) & 0xFFFFu;
    if (!proc && (lp >> 16))
        t32_free(p);
    gray_proc = prev;
    return r;
}

/* ---- timers: a TIMERPROC's stub, once for each procedure ---- */

static u32 tp32[32], tp16[32], ntp;

static u32 timer_stub(u32 proc)
{
    u32 i;
    for (i = 0; i < ntp; i++)
        if (tp32[i] == proc)
            return tp16[i];
    /* (HWND, UINT, UINT, DWORD) as a window procedure's words */
    i = t32_cb(proc, 5, T32_CB_WNDPROC);
    if (i && ntp < 32) {
        tp32[ntp] = proc;
        tp16[ntp++] = i;
    }
    return i;
}

u32 __stdcall SetTimer(u32 hwnd, u32 id, u32 ms, u32 proc)
{
    T16ARGS a;
    USER16(f, "SETTIMER");
    a.n = 0;
    t32_w(&a, hwnd);
    t32_w(&a, id);
    t32_w(&a, ms > 0xFFFFu ? 0xFFFFu : ms);
    t32_d(&a, proc ? timer_stub(proc) : 0);
    return t32_call(f, &a) & 0xFFFFu;
}

u32 __stdcall KillTimer__(u32 hwnd, u32 id)
{
    T16ARGS a;
    USER16(f, "KILLTIMER");
    a.n = 0;
    t32_w(&a, hwnd);
    t32_w(&a, id);
    return t32_call(f, &a) & 0xFFFFu;
}

/* ---- hooks ---- */

typedef struct {
    u32 used, type, proc32, stub16, hhook;
    u32 lp16, lp32;                     /* the hook call in progress */
    u8 tmp[32];
} HOOK;
static HOOK hooks[16];

#pragma pack(push, 1)
typedef struct { u32 lParam; u16 wParam, message, hwnd; } CWPSTRUCT16;
typedef struct { POINT16 pt; u16 hwnd, wHitTestCode; u32 dwExtraInfo; } MOUSEHOOK16;
#pragma pack(pop)

/* (int code, WPARAM, LPARAM): the hook's index, code, wParam, lParam's words */
static u32 __stdcall hook_in(u32 idx, u32 code, u32 wp, u32 hi, u32 lo)
{
    HOOK *h = &hooks[idx];
    u32 lp = lo | (hi << 16), lp32 = lp, r, plp16 = h->lp16, plp32 = h->lp32;
    void *flat = lp ? (void *)t32_flat(lp) : 0;
    switch (h->type) {
    case (u32)-1:                       /* WH_MSGFILTER */
    case 3:                             /* WH_GETMESSAGE */
    case 6:                             /* WH_SYSMSGFILTER */
        if (flat) {
            t32_msg_out((u32)h->tmp, (const MSG16 *)flat);
            lp32 = (u32)h->tmp;
        }
        break;
    case 4:                             /* WH_CALLWNDPROC */
        if (flat) {
            const CWPSTRUCT16 *s = (const CWPSTRUCT16 *)flat;
            u32 *d = (u32 *)h->tmp;
            d[0] = s->lParam; d[1] = s->wParam; d[2] = s->message; d[3] = s->hwnd;
            lp32 = (u32)d;
        }
        break;
    case 7:                             /* WH_MOUSE */
        if (flat) {
            const MOUSEHOOK16 *s = (const MOUSEHOOK16 *)flat;
            u32 *d = (u32 *)h->tmp;
            d[0] = (u32)(s32)s->pt.x; d[1] = (u32)(s32)s->pt.y;
            d[2] = s->hwnd; d[3] = s->wHitTestCode; d[4] = s->dwExtraInfo;
            lp32 = (u32)d;
        }
        break;
    case 2:                             /* WH_KEYBOARD */
        break;
    default:                            /* (UNVERIFIED: the others' structures) */
        lp32 = (u32)flat;
        break;
    }
    h->lp16 = lp;
    h->lp32 = lp32;
    r = ((ENUM3)h->proc32)((u32)(s32)(s16)code, wp, lp32);
    if (flat && (h->type == 3 || h->type == (u32)-1 || h->type == 6)) {
        MSG16 m;
        t32_msg_in(&m, (u32)h->tmp);
        *(MSG16 *)flat = m;             /* WH_GETMESSAGE may change it */
    }
    h->lp16 = plp16;
    h->lp32 = plp32;
    return r;
}

u32 __stdcall SetWindowsHookExA(u32 type, u32 proc, u32 hmod, u32 tid)
{
    static u32 gt;
    T16ARGS a;
    u32 i, task = 0, r;
    USER16(f, "SETWINDOWSHOOKEX");
    (void)hmod;
    if (!proc)
        return 0;
    for (i = 0; i < 16 && hooks[i].used; i++)
        ;
    if (i == 16)
        return 0;
    hooks[i].stub16 = t32_cbx((u32)hook_in, 4, T32_CB_WORDS_DATA, i);
    if (!hooks[i].stub16)
        return 0;
    if (tid) {
        if (!gt)
            gt = t32_proc("KERNEL", "GETCURRENTTASK");
        a.n = 0;
        task = t32_call(gt, &a) & 0xFFFFu;
    }
    a.n = 0;
    t32_w(&a, type);
    t32_d(&a, hooks[i].stub16);
    t32_w(&a, t32_inst16());
    t32_w(&a, task);
    r = t32_call(f, &a);
    if (!r)
        return 0;
    hooks[i].used = 1;
    hooks[i].type = type;
    hooks[i].proc32 = proc;
    hooks[i].hhook = r;
    hooks[i].lp16 = hooks[i].lp32 = 0;
    return r;
}

u32 __stdcall SetWindowsHookA(u32 type, u32 proc)
{
    return SetWindowsHookExA(type, proc, 0, GetCurrentThreadId());
}

u32 __stdcall UnhookWindowsHookEx__(u32 hhook)
{
    T16ARGS a;
    u32 i, r;
    USER16(f, "UNHOOKWINDOWSHOOKEX");
    a.n = 0;
    t32_d(&a, hhook);
    r = t32_call(f, &a) & 0xFFFFu;
    for (i = 0; i < 16; i++)
        if (hooks[i].used && hooks[i].hhook == hhook)
            hooks[i].used = 0;
    return r;
}

u32 __stdcall UnhookWindowsHookEx(u32 hhook);

u32 __stdcall UnhookWindowsHook__(u32 type, u32 proc)
{
    u32 i;
    for (i = 0; i < 16; i++)
        if (hooks[i].used && hooks[i].type == type && hooks[i].proc32 == proc)
            return UnhookWindowsHookEx(hooks[i].hhook);
    return 0;
}

u32 __stdcall CallNextHookEx(u32 hhook, u32 code, u32 wp, u32 lp)
{
    T16ARGS a;
    u32 i;
    USER16(f, "CALLNEXTHOOKEX");
    /* the structure the hook got: the 16-bit one, with its changes */
    for (i = 0; i < 16; i++) {
        HOOK *h = &hooks[i];
        if (h->used && h->hhook == hhook && h->lp32 == lp && h->lp16) {
            if (h->type == 3 || h->type == (u32)-1 || h->type == 6)
                t32_msg_in((MSG16 *)t32_flat(h->lp16), lp);
            lp = h->lp16;
            break;
        }
    }
    a.n = 0;
    t32_d(&a, hhook);
    t32_w(&a, code);
    t32_w(&a, wp);
    t32_d(&a, lp);
    return t32_call(f, &a);
}

/* ---- dialog values, message boxes ---- */

u32 __stdcall GetDlgItemInt__(u32 hdlg, u32 id, u32 *ok, u32 sgn)
{
    T16ARGS a;
    s16 t = 0;
    u32 p = 0, r;
    USER16(f, "GETDLGITEMINT");
    if (ok)
        p = t32_ptr(&t, 2);
    a.n = 0;
    t32_w(&a, hdlg);
    t32_w(&a, id);
    t32_d(&a, p);
    t32_w(&a, sgn);
    r = t32_call(f, &a) & 0xFFFFu;
    if (ok) {
        *ok = t;
        t32_free(p);
    }
    return sgn ? (u32)(s32)(s16)r : r;
}

/**
 * @brief A system-modal stop box (MB_SYSTEMMODAL | MB_ICONHAND) as
 *        Win32s shows it: USER's SysErrorBox, the caption inside the box,
 *        no icon, the text not wrapped. Observed under Windows 3.1 with
 *        Win32s 1.30c: Photoshop 4.0.1's MessageBoxA of type 1010h ("...
 *        requires at least a 256-color display") so, where w16 showed an
 *        ordinary box with a caption and the stop icon. UNVERIFIED: the
 *        other button sets (mapped here to SysErrorBox's codes) and
 *        whether Windows 3.1's 16-bit MessageBox does the same.
 * @param text the text
 * @param cap the caption
 * @param type MB_ flags (the buttons and the default one used)
 * @return IDOK, IDCANCEL, IDABORT, IDRETRY, IDIGNORE, IDYES or IDNO
 */
static u32 hardbox(const char *text, const char *cap, u32 type)
{
    /* each set's buttons as SysErrorBox codes (1 OK, 2 Cancel, 3 Yes,
       4 No, 5 Retry, 6 Abort, 7 Ignore) and the IDs they answer */
    /* (one button in the middle, centred: observed; two left and right:
       UNVERIFIED) */
    static const unsigned char seb[6][3] = {
        { 0, 1, 0 }, { 1, 0, 2 }, { 6, 5, 7 }, { 3, 4, 2 }, { 3, 0, 4 }, { 5, 0, 2 }
    };
    static const unsigned char first[6] = { 1, 0, 0, 0, 0, 0 };   /* the default's slot for def 0 */
    static const unsigned char id[8] = { 0, 1, 2, 6, 7, 4, 3, 5 };
    T16ARGS a;
    u32 t16, c16, r, set = type & 0xF, def = (type >> 8) & 0xF, i, b[3];
    USER16(f, "SYSERRORBOX");
    if (set > 5)
        set = 0;
    for (i = 0; i < 3; i++)
        b[i] = seb[set][i];
    {
        /* the default: the def'th button there is, counted from the left */
        u32 k = 0, slot = first[set];
        for (i = 0; i < 3; i++)
            if (b[i] && k++ == def) {
                slot = i;
                break;
            }
        if (b[slot])
            b[slot] |= 0x8000;
    }
    t16 = t32_str(text);
    c16 = t32_str(cap);
    a.n = 0;
    t32_d(&a, t16);
    t32_d(&a, c16);
    t32_w(&a, b[0]);
    t32_w(&a, b[1]);
    t32_w(&a, b[2]);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_unstr(t16, text);
    t32_unstr(c16, cap);
    if (r < 1 || r > 3 || !seb[set][r - 1])
        r = 1;
    return id[seb[set][r - 1]];
}

u32 __stdcall MessageBoxA(u32 hwnd, const char *text, const char *cap, u32 type)
{
    T16ARGS a;
    u32 t16, c16, r;
    USER16(f, "MESSAGEBOX");
    if ((type & 0x1000) && (type & 0xF0) == 0x10)       /* MB_SYSTEMMODAL, MB_ICONHAND */
        return hardbox(text, cap, type);
    t16 = t32_str(text);
    c16 = t32_str(cap);
    a.n = 0;
    t32_w(&a, hwnd);
    t32_d(&a, t16);
    t32_d(&a, c16);
    t32_w(&a, type);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_unstr(t16, text);
    t32_unstr(c16, cap);
    return r;
}

u32 __stdcall MessageBoxExA(u32 hwnd, const char *text, const char *cap, u32 type, u32 lang)
{
    (void)lang;
    return MessageBoxA(hwnd, text, cap, type);
}

/* ---- menus: an item is a string unless MF_BITMAP (4) or MF_OWNERDRAW
   (100h) ---- */

static u32 item16(u32 flags, u32 item)
{
    if (flags & 0x104u)
        return item;
    return t32_str((const char *)item);
}

static void item16_done(u32 flags, u32 item, u32 p)
{
    if (!(flags & 0x104u))
        t32_unstr(p, (const char *)item);
}

u32 __stdcall AppendMenuA__(u32 menu, u32 flags, u32 id, u32 item)
{
    T16ARGS a;
    u32 p = item16(flags, item), r;
    USER16(f, "APPENDMENU");
    a.n = 0;
    t32_w(&a, menu);
    t32_w(&a, flags);
    t32_w(&a, id);
    t32_d(&a, p);
    r = t32_call(f, &a) & 0xFFFFu;
    item16_done(flags, item, p);
    return r;
}

static u32 menu5(const char *name, u32 *cache, u32 menu, u32 pos, u32 flags, u32 id, u32 item)
{
    T16ARGS a;
    u32 p = item16(flags, item), r;
    if (!*cache)
        *cache = t32_proc("USER", name);
    a.n = 0;
    t32_w(&a, menu);
    t32_w(&a, pos);
    t32_w(&a, flags);
    t32_w(&a, id);
    t32_d(&a, p);
    r = t32_call(*cache, &a) & 0xFFFFu;
    item16_done(flags, item, p);
    return r;
}

u32 __stdcall InsertMenuA__(u32 menu, u32 pos, u32 flags, u32 id, u32 item)
{
    static u32 f;
    return menu5("INSERTMENU", &f, menu, pos, flags, id, item);
}

u32 __stdcall ModifyMenuA__(u32 menu, u32 pos, u32 flags, u32 id, u32 item)
{
    static u32 f;
    return menu5("MODIFYMENU", &f, menu, pos, flags, id, item);
}

u32 __stdcall ChangeMenuA__(u32 menu, u32 cmd, u32 item, u32 cmdins, u32 flags)
{
    T16ARGS a;
    u32 p = item16(flags, item), r;
    USER16(f, "CHANGEMENU");
    a.n = 0;
    t32_w(&a, menu);
    t32_w(&a, cmd);
    t32_d(&a, p);
    t32_w(&a, cmdins);
    t32_w(&a, flags);
    r = t32_call(f, &a) & 0xFFFFu;
    item16_done(flags, item, p);
    return r;
}

/* ---- keyboard ---- */

u32 __stdcall ToAscii__(u32 vk, u32 scan, const u8 *ks, u16 *out, u32 flags)
{
    T16ARGS a;
    u32 t = 0, pk, po, r;
    static u32 f;
    if (!f)
        f = t32_proc("KEYBOARD", "TOASCII");
    pk = t32_ptr(ks, 256);
    po = t32_ptr(&t, 4);
    a.n = 0;
    t32_w(&a, vk);
    t32_w(&a, scan);
    t32_d(&a, pk);
    t32_d(&a, po);
    t32_w(&a, flags);
    r = (u32)(s32)(s16)t32_call(f, &a);
    t32_free(pk);
    t32_free(po);
    if (out)
        *out = (u16)t;
    return r;
}

/* ---- scroll bars: SCROLLINFO from the range and the position ---- */

u32 __stdcall SetScrollRange(u32, u32, u32, u32, u32);
u32 __stdcall IsWindow(u32);

/* the scroll bar functions: a window that is not one fails with
   ERROR_INVALID_WINDOW_HANDLE (578h; 3.1's Win32s) */
static int scroll_hwnd(u32 hwnd)
{
    if (hwnd && IsWindow(hwnd))
        return 1;
    SetLastError(0x578);
    return 0;
}

u32 __stdcall GetScrollPos(u32 hwnd, u32 bar)
{
    T16ARGS a;
    USER16(f, "GETSCROLLPOS");
    if (!scroll_hwnd(hwnd))
        return 0;
    a.n = 0;
    t32_w(&a, hwnd);
    t32_w(&a, bar);
    return (u32)(s32)(s16)t32_call(f, &a);
}

u32 __stdcall SetScrollPos(u32 hwnd, u32 bar, u32 pos, u32 redraw)
{
    T16ARGS a;
    USER16(f, "SETSCROLLPOS");
    if (!scroll_hwnd(hwnd))
        return 0;
    a.n = 0;
    t32_w(&a, hwnd);
    t32_w(&a, bar);
    t32_w(&a, pos);
    t32_w(&a, redraw);
    return (u32)(s32)(s16)t32_call(f, &a);
}

u32 __stdcall GetScrollRange(u32 hwnd, u32 bar, s32 *lo, s32 *hi)
{
    T16ARGS a;
    s16 v[2] = { 0, 0 };
    u32 p0, p1;
    USER16(f, "GETSCROLLRANGE");
    if (!scroll_hwnd(hwnd))
        return 0;
    p0 = t32_ptr(&v[0], 2);
    p1 = t32_ptr(&v[1], 2);
    a.n = 0;
    t32_w(&a, hwnd);
    t32_w(&a, bar);
    t32_d(&a, p0);
    t32_d(&a, p1);
    t32_call(f, &a);
    t32_free(p0);
    t32_free(p1);
    if (lo) *lo = v[0];
    if (hi) *hi = v[1];
    return 1;
}

u32 __stdcall GetScrollInfo(u32 hwnd, u32 bar, u32 *si)
{
    if (!si)                            /* (no window: TRUE, 3.1's Win32s) */
        return 0;
    if (si[1] & 1)                      /* SIF_RANGE */
        GetScrollRange(hwnd, bar, (s32 *)&si[2], (s32 *)&si[3]);
    if (si[1] & 2)                      /* SIF_PAGE */
        si[4] = 0;
    if (si[1] & 0x14)                   /* SIF_POS, SIF_TRACKPOS */
        si[5] = si[6] = GetScrollPos(hwnd, bar);
    return 1;
}

u32 __stdcall SetScrollInfo(u32 hwnd, u32 bar, const u32 *si, u32 redraw)
{
    if (!scroll_hwnd(hwnd))
        return 0;
    if (!si)
        return 0;
    if (si[1] & 1)
        SetScrollRange(hwnd, bar, si[2], si[3], (si[1] & 4) ? 0 : redraw);
    if (si[1] & 4)
        SetScrollPos(hwnd, bar, si[5], redraw);
    return GetScrollPos(hwnd, bar);
}

/* ---- the clipboard: memory formats' blocks copied between KERNEL32's
   and 16-bit global memory, METAFILEPICT's converted (its LONGs ints);
   GDI formats' handles as they are ---- */

u32 __stdcall GlobalAlloc(u32, u32);
void *__stdcall GlobalLock(u32);
u32 __stdcall GlobalUnlock(u32);
u32 __stdcall GlobalSize(u32);
u32 __stdcall GlobalFree(u32);

static int mem_format(u32 fmt)
{
    /* CF_BITMAP 2, CF_METAFILEPICT 3, CF_PALETTE 9, CF_DSPBITMAP 82h,
       CF_DSPMETAFILEPICT 83h: handles */
    return fmt != 2 && fmt != 3 && fmt != 9 && fmt != 0x82 && fmt != 0x83 &&
           !(fmt >= 0x300 && fmt <= 0x3FF);     /* CF_GDIOBJFIRST.. */
}

static u32 kern16(const char *name, u32 *cache)
{
    if (!*cache)
        *cache = t32_proc("KERNEL", name);
    return *cache;
}

u32 __stdcall SetClipboardData__(u32 fmt, u32 h)
{
    T16ARGS a;
    u32 h16 = h;
    USER16(f, "SETCLIPBOARDDATA");
    if (h && (fmt == 3 || fmt == 0x83)) {      /* METAFILEPICT: converted */
        h16 = t32_mfp16_from32(h);
        if (!h16)
            return 0;
    } else if (h && mem_format(fmt)) {
        void *p = GlobalLock(h);
        h16 = p ? global16_from(p, GlobalSize(h)) : 0;
        GlobalUnlock(h);
        if (!h16)
            return 0;
    }
    a.n = 0;
    t32_w(&a, fmt);
    t32_w(&a, h16);
    return (t32_call(f, &a) & 0xFFFFu) ? h : 0;
}

static u32 clip_copy[16];

u32 __stdcall GetClipboardData__(u32 fmt)
{
    static u32 gl, gu, gs;
    T16ARGS a;
    u32 h16, p16, n, h;
    void *d;
    USER16(f, "GETCLIPBOARDDATA");
    a.n = 0;
    t32_w(&a, fmt);
    h16 = t32_call(f, &a) & 0xFFFFu;
    if (h16 && (fmt == 3 || fmt == 0x83)) {    /* METAFILEPICT: converted */
        h = t32_mfp32_from16(h16);
        if (fmt == 3) {
            if (clip_copy[fmt])
                GlobalFree(clip_copy[fmt]);
            clip_copy[fmt] = h;
        }
        return h;
    }
    if (!h16 || !mem_format(fmt))
        return h16;
    a.n = 0;
    t32_w(&a, h16);
    n = t32_call(kern16("GLOBALSIZE", &gs), &a);
    a.n = 0;
    t32_w(&a, h16);
    p16 = t32_call(kern16("GLOBALLOCK", &gl), &a);
    if (!p16)
        return 0;
    h = GlobalAlloc(0x2042, n);         /* GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT */
    d = h ? GlobalLock(h) : 0;
    if (d)
        t32_copy(d, (const void *)t32_flat(p16), n);
    if (h)
        GlobalUnlock(h);
    a.n = 0;
    t32_w(&a, h16);
    t32_call(kern16("GLOBALUNLOCK", &gu), &a);
    /* the copy, the program's to read until the next one of this format */
    if (fmt < 16) {
        if (clip_copy[fmt])
            GlobalFree(clip_copy[fmt]);
        clip_copy[fmt] = h;
    }
    return h;
}

u32 __stdcall GetPriorityClipboardFormat__(const u32 *list, u32 n)
{
    u16 *v;
    T16ARGS a;
    u32 p, i, r;
    USER16(f, "GETPRIORITYCLIPBOARDFORMAT");
    v = (u16 *)t32_alloc(n * 2);
    if (!v)
        return 0;
    for (i = 0; i < n; i++)
        v[i] = (u16)list[i];
    p = t32_ptr(v, n * 2);
    a.n = 0;
    t32_d(&a, p);
    t32_w(&a, n);
    r = (u32)(s32)(s16)t32_call(f, &a);
    t32_free(p);
    t32_mfree(v);
    return r;
}

/* ---- system ---- */

u32 __stdcall GetSysColor(u32);

u32 __stdcall GetSysColorBrush(u32 i)
{
    static u32 br[32], f;
    T16ARGS a;
    if (i >= 32)
        return 0;
    if (!br[i]) {
        if (!f)
            f = t32_proc("GDI", "CREATESOLIDBRUSH");
        a.n = 0;
        t32_d(&a, GetSysColor(i));
        br[i] = t32_call(f, &a) & 0xFFFFu;
    }
    return br[i];
}

u32 __stdcall SetSysColors(u32 n, const s32 *idx, const u32 *colors)
{
    s16 *v;
    T16ARGS a;
    u32 pi, pc, i;
    USER16(f, "SETSYSCOLORS");
    v = (s16 *)t32_alloc(n * 2);
    if (!v)
        return 0;
    for (i = 0; i < n; i++)
        v[i] = (s16)idx[i];
    pi = t32_ptr(v, n * 2);
    pc = t32_ptr(colors, n * 4);
    a.n = 0;
    t32_w(&a, n);
    t32_d(&a, pi);
    t32_d(&a, pc);
    t32_call(f, &a);
    t32_free(pi);
    t32_free(pc);
    t32_mfree(v);
    return 1;
}

u32 __stdcall GetSystemMetrics(u32);
void lf32_from16(u32 *d32, const void *s16);    /* misc.c */

u32 __stdcall SystemParametersInfoA(u32 action, u32 ui, u32 pv, u32 ini)
{
    T16ARGS a;
    u32 p = 0, r, i, nints = 0;
    s16 t[3];
    u8 lf[50];
    USER16(f, "SYSTEMPARAMETERSINFO");
    switch (action) {
    case 1: case 5: case 10: case 14: case 16: case 18: case 25: case 27: case 35:
        /* SPI_GET*: an int */
        nints = 1;
        break;
    case 13: case 24:                   /* SPI_ICON*SPACING: an int out if pv */
        nints = pv ? 1 : 0;
        break;
    case 3:                             /* SPI_GETMOUSE: three */
        nints = 3;
        break;
    case 20: case 21:                   /* SPI_SETDESKWALLPAPER, SPI_SETDESKPATTERN */
        p = t32_str((const char *)pv);
        break;
    case 31:                            /* SPI_GETICONTITLELOGFONT */
        p = t32_ptr(lf, sizeof lf);
        break;
    case 48:                            /* SPI_GETWORKAREA: no such in 3.1, the screen */
        if (!pv)
            return 0;
        ((s32 *)pv)[0] = ((s32 *)pv)[1] = 0;
        ((s32 *)pv)[2] = GetSystemMetrics(0);
        ((s32 *)pv)[3] = GetSystemMetrics(1);
        return 1;
    case 4:                             /* SPI_SETMOUSE: three ints in */
        if (pv) {
            for (i = 0; i < 3; i++)
                t[i] = (s16)((s32 *)pv)[i];
            p = t32_ptr(t, sizeof t);
        }
        break;
    default:
        if (pv >> 16)
            p = t32_ptr((const void *)pv, 64);  /* (UNVERIFIED) */
        else
            p = pv;
        break;
    }
    if (nints && pv)
        p = t32_ptr(t, sizeof t);
    a.n = 0;
    t32_w(&a, action);
    t32_w(&a, ui);
    t32_d(&a, p);
    t32_w(&a, ini);
    r = t32_call(f, &a) & 0xFFFFu;
    if (nints && pv)
        for (i = 0; i < nints; i++)
            ((s32 *)pv)[i] = t[i];
    if (action == 31 && pv)
        lf32_from16((u32 *)pv, lf);
    if (action == 20 || action == 21)
        t32_unstr(p, (const char *)pv);
    else if (p && p != pv)
        t32_free(p);
    return r;
}

u32 __stdcall ExitWindowsEx(u32 flags, u32 reserved)
{
    T16ARGS a;
    USER16(f, "EXITWINDOWS");
    (void)reserved;
    a.n = 0;
    t32_d(&a, (flags & 2) ? 0x43u : 0);  /* EWX_REBOOT: EW_REBOOTSYSTEM */
    t32_w(&a, 0);
    return t32_call(f, &a) & 0xFFFFu;
}

u32 __stdcall WinHelpA(u32 hwnd, const char *file, u32 cmd, u32 data)
{
    T16ARGS a;
    u32 f16, d16 = data, r;
    s16 hw[8];
    USER16(f, "WINHELP");
    f16 = t32_str(file);
    if ((cmd == 0x101 || cmd == 0x102 || cmd == 0x105) && (data >> 16))
        d16 = t32_str((const char *)data);      /* HELP_KEY, _COMMAND, _PARTIALKEY */
    else if (cmd == 0x201 && data)                /* HELP_MULTIKEY */
        d16 = t32_ptr((const void *)data, *(const u32 *)data);
    else if (cmd == 0x203 && data) {             /* HELP_SETWINPOS: HELPWININFO */
        const s32 *s = (const s32 *)data;
        u32 i;
        for (i = 0; i < 6; i++)
            hw[i] = (s16)s[i];
        hw[0] = 14;
        ((u8 *)hw)[12] = ((const u8 *)&s[6])[0];
        ((u8 *)hw)[13] = ((const u8 *)&s[6])[1];
        d16 = t32_ptr(hw, 14);
    }
    a.n = 0;
    t32_w(&a, hwnd);
    t32_d(&a, f16);
    t32_w(&a, cmd);
    t32_d(&a, d16);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_unstr(f16, file);
    if (d16 != data)
        t32_free(d16);
    return r;
}

/* ---- the DLL's entry ---- */

/* the processes whose first ShowWindow has been made (ShowWindow below):
   USER32's data is every process's, so by process ID, each taken off
   when its process attaches and detaches */
#define SHOWN_MAX 32
static u32 shown_pid[SHOWN_MAX];

/**
 * @brief Takes a process off the list of those whose first ShowWindow
 *        has been made.
 * @param pid the process's ID
 */
static void shown_forget(u32 pid)
{
    u32 i;
    for (i = 0; i < SHOWN_MAX; i++)
        if (shown_pid[i] == pid)
            shown_pid[i] = 0;
}

typedef struct STARTINFO32 {            /* (STARTUPINFOA) */
    u32 cb, reserved, desktop, title, x, y, cx, cy, ccx, ccy, fill, flags;
    u16 show, reserved2;
    u32 reserved3, in, out, err;
} STARTINFO32;
void __stdcall GetStartupInfoA(STARTINFO32 *si);

/**
 * @brief ShowWindow: the process's first call on a top-level window takes
 *        the show command it was started with (GetStartupInfo's
 *        wShowWindow, STARTF_USESHOWWINDOW) in place of SW_SHOWNORMAL or
 *        SW_SHOWDEFAULT, as 3.1's Win32s does (W32UT
 *        startup=1 from WIN.INI's load=: show 7, its first window
 *        SW_SHOWNORMAL iconic, its second not; Photoshop 4.0.1 came up
 *        minimised there). UNVERIFIED: other first commands (SW_SHOW,
 *        SW_HIDE...) and a first window made with WS_VISIBLE.
 * @param hwnd the window
 * @param cmd  the show command
 * @return whether it was visible before (16-bit USER's)
 */
u32 __stdcall ShowWindow(u32 hwnd, u32 cmd)
{
    static u32 sw_c;
    u32 pid = GetCurrentProcessId(), i, free_i = SHOWN_MAX;
    if (hwnd && !(GetWindowLongA(hwnd, (u32)-16) & 0x40000000u)) {     /* (not WS_CHILD) */
        for (i = 0; i < SHOWN_MAX && shown_pid[i] != pid; i++)
            if (!shown_pid[i] && free_i == SHOWN_MAX)
                free_i = i;
        if (i == SHOWN_MAX) {
            STARTINFO32 si;
            u8 *z = (u8 *)&si;
            u32 k;
            for (k = 0; k < sizeof si; k++)
                z[k] = 0;
            si.cb = sizeof si;
            GetStartupInfoA(&si);
            if ((si.flags & 1u) && si.show != 1u && (cmd == 1u || cmd == 10u))
                cmd = si.show;
            if (free_i < SHOWN_MAX)
                shown_pid[free_i] = pid;
        }
    }
    return word_call("SHOWWINDOW", &sw_c, hwnd, cmd) & 0xFFFFu;
}

u32 __stdcall user32_entry(u32 hi, u32 reason, u32 res)
{
    (void)hi, (void)res;
    if (reason == 1 || reason == 0)     /* DLL_PROCESS_ATTACH, _DETACH */
        shown_forget(GetCurrentProcessId());
    if (reason == 1)
        return t32_init();
    return 1;
}

/**
 * @brief Checks one radio button of a range and clears the rest, Win32's
 *        way: BM_SETCHECK to each control with an ID in the range (3.1's
 *        own sends WM_USER+1, a list box's LB_ADDSTRING, to every control
 *        there, buttons or not).
 * @param dlg   the dialog
 * @param first the range's first ID
 * @param last  its last
 * @param check the ID to check
 * @return TRUE
 */
u32 __stdcall CheckRadioButton(u32 dlg, u32 first, u32 last, u32 check)
{
    u32 id;
    for (id = first; id <= last && id - first < 0x10000u; id++) {
        u32 h = GetDlgItem(dlg, id);
        if (h)
            SendMessageA(h, 0xF1, id == check, 0);    /* BM_SETCHECK */
    }
    return 1;
}
