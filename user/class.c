/**
 * @file class.c
 * @brief Window classes.
 *
 * A class is a CLS in USER's local heap (DGROUP), then cbClsExtra bytes,
 * with the layout of Schulman's CLASS (Undocumented Windows, ch. 6), which
 * probe US15 read on 3.1: hcNext, the 'NK' signature, the name's atom (in
 * USER's DGROUP atom table: GlobalFindAtom does not find it), hDCE, the
 * window count, then the WNDCLASS with hInstance the module and both
 * string pointers 0 (3.1's block: 24h + the extra bytes, and one atom).
 * w16 keeps a string menu name as a copy in its string heap (uheap.c),
 * lpszMenuName pointing to it. Classes are found by name (atoms compare
 * without regard to case) and module; system classes (USER's module)
 * by name alone (3.1 SDK, RegisterClass). GetClassInfo returns the
 * class's atom (Windows 3.1 returns C302h-style values for the system
 * classes and 8000h-8004h for the integer-atom classes #32768-#32772:
 * probe US2).
 */
#include "user.h"

/** Integer atoms are below, strings' from here on. */
#define STRING_ATOM  0xC000u
/** GetClassWord's index of the class's atom (GCW_ATOM, 3.1 SDK). */
#define CLASS_ATOM   (-32)
/** A class of USER's own. */
#define IS_SYSTEM(c) ((c)->hModule == hModUser)

static WORD classes;            /* near list */

/* ---- names ---- */

/** @brief An instance's module, 0 for none. */
static HMODULE module_of(HINSTANCE hinst)
{
    return hinst ? K_GETEXEPTR(hinst) : 0;
}

/**
 * @brief The number of an integer name: an atom's value or "#nnnnn".
 * @return 0 for a string name
 */
static WORD int_name(LPCSTR name)
{
    if (ISATOM(name))
        return LOWORD((DWORD)name);
    if (name[0] == '#') {
        WORD v = 0;
        LPCSTR p = name + 1;
        while (*p >= '0' && *p <= '9')
            v = v * 10 + (*p++ - '0');
        if (!*p && v)
            return v;
    }
    return 0;
}

/** @brief The atom a name is known by. @return 0 if no class could have it */
static ATOM name_atom(LPCSTR name)
{
    WORD v = int_name(name);
    return v ? v : FindAtom(name);
}

/**
 * @brief Finds a class by name, compared without regard to case, as atoms are.
 * @param hinst whose: its module's own class goes before the system's
 * @return it, or 0
 */
PCLS find_class(LPCSTR name, HINSTANCE hinst)
{
    HMODULE m = module_of(hinst);
    ATOM a = name_atom(name);
    PCLS c, sys = 0;
    if (!a)
        return 0;
    for (c = (PCLS)classes; c; c = (PCLS)c->next) {
        if (c->atom != a)
            continue;
        if (c->hModule == m && m && !IS_SYSTEM(c))
            return c;
        if (c->style & CS_GLOBALCLASS)
            sys = c;
        if (IS_SYSTEM(c))
            sys = sys ? sys : c;
    }
    return sys;
}

/**
 * @brief A class's menu name, as GetClassInfo gives it. A string is in the string
 *        heap: good until the next allocation there.
 */
LPCSTR class_menu_name(PCLS c)
{
    LPCSTR n = c->lpszMenuName;
    if (!ISATOM(n))
        n = (LPCSTR)UH_PTR(&uhStr, LOWORD((DWORD)n));  /* the heap's selector now */
    return n;
}

/** @brief Gives an atom of a class's name back. */
static void drop_atom(ATOM a)
{
    if (a >= STRING_ATOM)
        DeleteAtom(a);
}

/** @brief Whether a module has a class of an atom. */
static BOOL is_registered(ATOM a, HMODULE m)
{
    PCLS c = (PCLS)classes;
    while (c && (c->atom != a || c->hModule != m))
        c = (PCLS)c->next;
    return c != 0;
}

/**
 * @brief Adds a class.
 * @param wc     it, its strings good
 * @param system TRUE for one of USER's own
 * @return the class; 0 if the module has one of that name, or without memory
 */
static PCLS register_class(const WNDCLASS __far *wc, BOOL system)
{
    HMODULE m = system ? hModUser : module_of(wc->hInstance);
    int extra = max(wc->cbClsExtra, 0);
    LPCSTR menu = wc->lpszMenuName;
    WORD copy = 0;
    PCLS c = 0;
    ATOM a = name_atom(wc->lpszClassName);
    if (a && is_registered(a, m))
        return 0;
    a = int_name(wc->lpszClassName);
    if (!a)
        a = AddAtom(wc->lpszClassName);
    if (!a)
        return 0;
    /* an empty menu name is none (3.1, US54: GetClassInfo gives NULL) */
    if (!ISATOM(menu) && !*menu)
        menu = 0;
    if (!ISATOM(menu))
        copy = uh_strdup(menu);
    if (copy || ISATOM(menu))
        c = (PCLS)LocalAlloc(LPTR, sizeof(CLS) + extra);
    if (!c) {
        uh_free(&uhStr, copy);
        drop_atom(a);
        return 0;
    }
    c->sig = CLS_SIG;
    c->atom = a;
    c->style = wc->style;
    c->lpfnWndProc = wc->lpfnWndProc;
    c->cbClsExtra = extra;
    c->cbWndExtra = max(wc->cbWndExtra, 0);
    c->hModule = m;
    c->hIcon = wc->hIcon;
    c->hCursor = wc->hCursor;
    c->hbrBackground = wc->hbrBackground;
    c->lpszMenuName = copy ? (LPCSTR)UH_PTR(&uhStr, copy) : menu;
    c->next = classes;
    classes = (WORD)c;
    return c;
}

/**
 * @brief USER.57.
 * @return the class's atom for a program that expects Windows 3.10 or later, 1
 *         for an older one (3.0's RegisterClass returned a BOOL): probe US16 on
 *         3.1, Standard and 386 Enhanced, KRNL386 and KRNL286, for string,
 *         "#nnnnn" and integer-atom names, CS_GLOBALCLASS and a local "Button"
 *         class; Pietrek (Windows Internals, ch. 4): "either 0, 1, or the atom
 *         handle of the class name". The version is the registering module's
 *         (wc->hInstance's). 0 on failure, and for a bad WNDCLASS, class name
 *         or menu name (3.1, US27)
 */
ATOM WINAPI RegisterClass(const WNDCLASS __far *wc)
{
    WNDCLASS a;
    PCLS c;
    if (gp_copy(&a, wc, sizeof a) != sizeof a || GP_BAD(a.lpszClassName) || GP_BAD(a.lpszMenuName))
        return 0;
    c = register_class(&a, FALSE);
    if (!c)
        return 0;
    return K_GETEXPWINVER(K_GETEXEPTR(a.hInstance)) >= 0x030A ? c->atom : 1;
}

/**
 * @brief Takes a class out of the list and frees it: its menu name, atom, class DC
 *        and block.
 */
static void free_class(PCLS c)
{
    WORD *link;
    for (link = &classes; *link; link = &((PCLS)*link)->next)
        if (*link == (WORD)c) {
            *link = c->next;
            break;
        }
    if (!ISATOM(c->lpszMenuName))
        uh_free(&uhStr, LOWORD((DWORD)c->lpszMenuName));
    drop_atom(c->atom);
    if (c->hdce)
        free_class_dc(c);
    c->sig = 0;
    LocalFree((HLOCAL)c);
}

/**
 * @brief USER.403: only the caller's module's own class (find_class also answers
 *        with another module's CS_GLOBALCLASS, which went: USER audit, H8).
 * @return FALSE if there is none, or it has windows
 */
BOOL WINAPI UnregisterClass(LPCSTR name, HINSTANCE hinst)
{
    PCLS c = find_class(name, hinst);
    /* (only the caller's module's own class: find_class also answers with
       another module's CS_GLOBALCLASS, which went: USER audit, H8) */
    if (!c || IS_SYSTEM(c) || c->cwnd || c->hModule != module_of(hinst))
        return FALSE;
    free_class(c);
    return TRUE;
}

/**
 * @brief A module goes: its classes with it, CS_GLOBALCLASS ones too.
 *
 * Pietrek, Windows Internals ch. 3: ModuleUnload's PurgeClass when the last
 * instance of a program ends; US29 cl on 3.1: a program's classes are there while a
 * second instance runs and gone after the last, and a DLL's when it is freed. w16
 * never removed them: a class's procedure was left pointing into the freed module,
 * and the module's next run, given the same handle, could not register its classes
 * again (USER audit, item 5). A class some window still has stays.
 */
void purge_classes(HMODULE m)
{
    WORD n;
    PCLS c;
    if (!m || m == hModUser)
        return;
    for (c = (PCLS)classes; c; c = (PCLS)n) {
        n = c->next;
        if (c->hModule == m && !c->cwnd)
            free_class(c);
    }
}

/**
 * @brief Whether some class has h for its icon or cursor (icons_module_gone).
 */
BOOL class_uses(HANDLE h)
{
    PCLS c;
    for (c = (PCLS)classes; c; c = (PCLS)c->next)
        if ((HANDLE)c->hIcon == h || (HANDLE)c->hCursor == h)
            return TRUE;
    return FALSE;
}

/**
 * @brief USER.404. @return the class's atom; FALSE for none, or for a bad class name
 *        or WNDCLASS (3.1, US27)
 */
BOOL WINAPI GetClassInfo(HINSTANCE hinst, LPCSTR name, WNDCLASS __far *wc)
{
    PCLS c;
    if (GP_BAD(name) || GP_BADP(wc))   /* (name: an atom has selector 0) */
        return FALSE;
    c = find_class(name, hinst);
    if (!c)
        return FALSE;
    wc->style = c->style;
    wc->lpfnWndProc = c->lpfnWndProc;
    wc->cbClsExtra = c->cbClsExtra;
    wc->cbWndExtra = c->cbWndExtra;
    /* 3.1: the hInstance asked with (US15); 0 for a system class */
    wc->hInstance = IS_SYSTEM(c) ? 0 : hinst ? hinst : (HINSTANCE)c->hModule;
    wc->hIcon = c->hIcon;
    wc->hCursor = c->hCursor;
    wc->hbrBackground = c->hbrBackground;
    wc->lpszMenuName = class_menu_name(c);
    wc->lpszClassName = name;
    return c->atom;
}

/** @brief USER.58. @return the name's length; 0 for a bad buffer (3.1). An
 *         integer atom's name is "#nnnnn" */
int WINAPI GetClassName(HWND h, LPSTR buf, int n)
{
    PWND w = valid_wnd(h);
    ATOM a;
    char t[8];
    if (!w || n <= 0 || GP_BADP(buf))
        return 0;
    a = ((PCLS)w->cls)->atom;
    if (a >= STRING_ATOM)
        return GetAtomName(a, buf, n);
    wsprintf(t, "#%u", a);
    lstr_cpyn(buf, t, n);
    return lstr_len(buf);
}

/* ---- a class's fields ---- */

/** @brief A window's class, 0 for a bad window. */
static PCLS class_of(HWND h)
{
    PWND w = valid_wnd(h);
    return w ? (PCLS)w->cls : (PCLS)0;
}

/**
 * @brief Where something is in a class's extra bytes. @param i its place @param size
 *        its size @return NULL if it isn't inside them
 */
static void __far *class_field(PCLS c, int i, WORD size)
{
    if (i >= 0 && i + size <= (WORD)c->cbClsExtra)
        return (BYTE __far *)(c + 1) + i;
    return 0;
}

/** @brief A word GetClassWord gives: a field, or in the extra bytes; NULL for
 *         a bad index. */
static WORD __far *class_word(PCLS c, int i)
{
    switch (i) {
    case GCW_HBRBACKGROUND: return (WORD __far *)&c->hbrBackground;
    case GCW_HCURSOR:       return (WORD __far *)&c->hCursor;
    case GCW_HICON:         return (WORD __far *)&c->hIcon;
    case GCW_HMODULE:       return (WORD __far *)&c->hModule;
    case GCW_CBWNDEXTRA:    return (WORD __far *)&c->cbWndExtra;
    case GCW_CBCLSEXTRA:    return (WORD __far *)&c->cbClsExtra;
    case GCW_STYLE:         return (WORD __far *)&c->style;
    case CLASS_ATOM:        return (WORD __far *)&c->atom;
    }
    return (WORD __far *)class_field(c, i, sizeof(WORD));
}

/** @brief USER.129. @return 0 for a bad window or index */
WORD WINAPI GetClassWord(HWND h, int i)
{
    PCLS c = class_of(h);
    WORD __far *p = c ? class_word(c, i) : (WORD __far *)0;
    return p ? *p : 0;
}

/** @brief USER.130. @return the old word; 0 for a bad window or index. The
 *         module is not changed (3.1, US54) */
WORD WINAPI SetClassWord(HWND h, int i, WORD v)
{
    PCLS c = class_of(h);
    WORD __far *p, old;
    if (!c || i == GCW_CBWNDEXTRA || i == GCW_CBCLSEXTRA || i == CLASS_ATOM)
        return 0;
    p = class_word(c, i);
    if (!p)
        return 0;
    old = *p;
    if (i != GCW_HMODULE)
        *p = v;
    return old;
}

/** @brief USER.131. @return 0 for a bad window or index */
LONG WINAPI GetClassLong(HWND h, int i)
{
    PCLS c = class_of(h);
    LONG __far *p;
    if (!c)
        return 0;
    if (i == GCL_WNDPROC)
        return (LONG)c->lpfnWndProc;
    if (i == GCL_MENUNAME)
        return (LONG)class_menu_name(c);
    p = (LONG __far *)class_field(c, i, sizeof(LONG));
    return p ? *p : 0;
}

/** @brief USER.132. @return the old long; 0 for a bad window or index */
LONG WINAPI SetClassLong(HWND h, int i, LONG v)
{
    PCLS c = class_of(h);
    LONG __far *p, old;
    if (!c)
        return 0;
    p = i == GCL_WNDPROC ? (LONG __far *)&c->lpfnWndProc
                         : (LONG __far *)class_field(c, i, sizeof(LONG));
    if (!p)
        return 0;
    old = *p;
    *p = v;
    return old;
}

/* ---- the system classes ---- */
extern LONG WINAPI DefWindowProc(HWND, UINT, WPARAM, LPARAM);
extern LONG WINAPI __loadds DesktopWndProc(HWND, UINT, WPARAM, LPARAM);
extern LONG WINAPI __loadds MenuWndProc(HWND, UINT, WPARAM, LPARAM);
extern LONG WINAPI __loadds IconTitleWndProc(HWND, UINT, WPARAM, LPARAM);
extern LONG WINAPI __loadds SwitchWndProc(HWND, UINT, WPARAM, LPARAM);
extern LONG WINAPI __loadds MDIClientWndProc(HWND, UINT, WPARAM, LPARAM);
extern LONG WINAPI __loadds ButtonWndProc(HWND, UINT, WPARAM, LPARAM);
extern LONG WINAPI __loadds StaticWndProc(HWND, UINT, WPARAM, LPARAM);
extern LONG WINAPI __loadds EditWndProc(HWND, UINT, WPARAM, LPARAM);
extern LONG WINAPI __loadds ListBoxWndProc(HWND, UINT, WPARAM, LPARAM);
extern LONG WINAPI __loadds ComboLBoxWndProc(HWND, UINT, WPARAM, LPARAM);
extern LONG WINAPI __loadds ComboBoxWndProc(HWND, UINT, WPARAM, LPARAM);
extern LONG WINAPI __loadds ScrollBarWndProc(HWND, UINT, WPARAM, LPARAM);
extern LONG WINAPI DefDlgProc(HWND, UINT, WPARAM, LPARAM);

/**
 * @brief Registers one of USER's own classes. @param cursor IDC_ number, NULL for
 *        none
 */
static void sysclass(LPCSTR name, UINT style, WNDPROC proc, int wndextra, HBRUSH br, LPCSTR cursor)
{
    WNDCLASS wc;
    wc.style = style;
    wc.lpfnWndProc = proc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = wndextra;
    wc.hInstance = hInstUser;
    wc.hIcon = 0;
    wc.hCursor = cursor ? load_icon_cursor(0, cursor, TRUE) : 0;
    wc.hbrBackground = br;
    wc.lpszMenuName = 0;
    wc.lpszClassName = name;
    register_class(&wc, TRUE);
}

/** @brief Registers USER's own classes: user_init. */
void register_system_classes(void)
{
    /* styles, extra bytes and brushes as Windows 3.1 reports them (US2) */
    sysclass(MAKEINTRESOURCE(32769), CS_DBLCLKS, (WNDPROC)DesktopWndProc, 0,
             (HBRUSH)(COLOR_BACKGROUND + 1), IDC_ARROW);
    sysclass(MAKEINTRESOURCE(32772), 0, (WNDPROC)IconTitleWndProc, 0, 0, IDC_ARROW);
    /* the Alt+Tab switch window (switch.c): CS_SAVEBITS, the desktop's
       brush (US2 on 3.1: style 0803h, hbrBackground 2) */
    sysclass(MAKEINTRESOURCE(32771), CS_VREDRAW | CS_HREDRAW | CS_SAVEBITS, (WNDPROC)SwitchWndProc, 0,
             (HBRUSH)(COLOR_BACKGROUND + 1), IDC_ARROW);
    sysclass(MAKEINTRESOURCE(32768), CS_SAVEBITS, (WNDPROC)MenuWndProc, 2, 0, NULL);
    sysclass("Button", 0x008B, (WNDPROC)ButtonWndProc, 3, 0, IDC_ARROW);
    sysclass("Edit", 0x0088, (WNDPROC)EditWndProc, 6, 0, IDC_IBEAM);
    sysclass("Static", 0x0080, (WNDPROC)StaticWndProc, 6, 0, IDC_ARROW);
    sysclass("ListBox", 0x0088, (WNDPROC)ListBoxWndProc, 2, 0, IDC_ARROW);
    sysclass("ScrollBar", 0x008B, (WNDPROC)ScrollBarWndProc, 10, 0, IDC_ARROW);
    sysclass("ComboBox", 0x0088, (WNDPROC)ComboBoxWndProc, 2, 0, IDC_ARROW);
    sysclass("ComboLBox", 0x0808, (WNDPROC)ComboLBoxWndProc, 2, 0, IDC_ARROW);
    sysclass(MAKEINTRESOURCE(32770), 0x2808, (WNDPROC)DefDlgProc, DLGWINDOWEXTRA, 0, IDC_ARROW);
    sysclass("MDIClient", 0, (WNDPROC)MDIClientWndProc, 16,
             (HBRUSH)(COLOR_APPWORKSPACE + 1), IDC_ARROW);
}

/** @brief USER's data segment. */
static WORD cur_ds(void);
#pragma aux cur_ds = "mov ax, ds" value [ax];

/**
 * @brief USER.216, UserSeeUserDo: TOOLHELP's way into USER's default heap
 *        (Schulman, Undocumented Windows ch. 6, facts only).
 * @param req 1 LocalAlloc(p1, p3) in USER's heap, 2 LocalFree(p1), 3
 *            LocalCompact(p3), 4 USER's data segment, 5 the first class of the
 *            class list (ClassFirst, TOOLHELP); 4 and 5 as Windows 3.1's
 *            (tests/toolhelp/thp.c, section c)
 * @return the result in the low word, the high word 0; -1 for any other
 */
DWORD WINAPI U_USERSEEUSERDO(WORD req, WORD p1, WORD p2, WORD p3)
{
    (void)p2;
    switch (req) {
    case 1: return (WORD)LocalAlloc(p1, p3);
    case 2: return (WORD)LocalFree((HLOCAL)p1);
    case 3: return LocalCompact(p3);
    case 4: return cur_ds();
    case 5: return classes;
    }
    return 0xFFFFFFFFUL;
}
