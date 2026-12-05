/*
 * macro.c - w16 Windows Help: Help macros (Windows 3.1 SDK, Programmer's
 * Reference Vol. 4, ch. 15, "Help Macro Reference": names, short forms,
 * parameters and what each does).
 *
 * A macro string is macros separated by semicolons; a macro is a name and
 * its parameters in parentheses, separated by commas: strings in double
 * quotes or in `...' (which nest), numbers, or macros themselves (for
 * IfThen and friends). In double quotes \" is a quote. Names are not
 * case-sensitive. Unknown macros are ignored (w16: UNVERIFIED whether 3.1
 * says so in a message box). A macro's arguments are as long and as many
 * as its string holds.
 *
 * Done: About, Annotate, AppendItem, Back, BookmarkDefine, BookmarkMore,
 * BrowseButtons, ChangeButtonBinding (CBB), ChangeItemBinding (CIB),
 * CheckItem (CI), CloseWindow, Contents, CopyDialog, CopyTopic,
 * CreateButton (CB), DeleteItem, DeleteMark, DestroyButton, DisableButton
 * (DB), DisableItem (DI), EnableButton (EB), EnableItem (EI), ExecProgram
 * (EP), Exit, FileOpen, FocusWindow, GotoMark, HelpOn, HelpOnTop,
 * History, IfThen, IfThenElse, InsertItem, InsertMenu, IsMark,
 * JumpContents, JumpContext (JC), JumpHelpOn, JumpId (JI), JumpKeyword
 * (JK), Next, Not, PopupContext (PC), PopupId (PI), PositionWindow (PW),
 * Prev, Print, PrinterSetup, RegisterRoutine (RR) with the routines it
 * names, ResetMenu, SaveMark, Search, SetContents, SetHelpOnFile,
 * UncheckItem (UI).
 */
#include "winhelp.h"

#define ARGLEN  513         /* a menu item's macro: at most 512 characters
                               (SDK, Help Macro Syntax) */

/* a macro parsed: its name and arguments, in one block (mem) */
typedef struct {
    LPSTR name;
    int n;
    LPSTR FAR *arg;
    void FAR *mem;
} CALL;

static char helpon[PATHMAX] = "WINHELP.HLP";

/* the Using Help file (SetHelpOnFile's; WINHELP.HLP) */
LPCSTR helpon_file(void)
{
    return helpon;
}

/* ---- parsing ---- */

static LPCSTR skip(LPCSTR s)
{
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
        s++;
    return s;
}

/* a `...' string from s (at its `), copied to out (the quotes kept when
   keep); returns where it ends */
static LPCSTR backquoted(LPCSTR s, LPSTR FAR *out, BOOL keep)
{
    int depth = 1;
    if (keep)
        *(*out)++ = *s;
    s++;
    while (*s) {
        if (*s == '`')
            depth++;
        else if (*s == '\'' && --depth == 0)
            break;
        *(*out)++ = *s++;
    }
    if (*s) {
        if (keep)
            *(*out)++ = *s;
        s++;
    }
    return s;
}

/* a "..." string from s (at its quote): \" is a quote */
static LPCSTR quoted(LPCSTR s, LPSTR FAR *out, BOOL keep)
{
    if (keep)
        *(*out)++ = *s;
    s++;
    while (*s && *s != '"') {
        if (*s == '\\' && s[1] == '"') {
            if (keep)
                *(*out)++ = *s;
            s++;
        }
        *(*out)++ = *s++;
    }
    if (*s) {
        if (keep)
            *(*out)++ = *s;
        s++;
    }
    return s;
}

/* one argument into out: a quoted string (" " or ` '), or everything up
   to the comma or parenthesis that ends it (nested parentheses and
   quoted strings kept whole) */
static LPCSTR parse_arg(LPCSTR s, LPSTR out)
{
    LPSTR o = out;
    s = skip(s);
    if (*s == '"') {
        s = quoted(s, &o, FALSE);
    } else if (*s == '`') {
        s = backquoted(s, &o, FALSE);
    } else {
        int depth = 0;
        while (*s && !(depth == 0 && (*s == ',' || *s == ')'))) {
            if (*s == '"') {
                s = quoted(s, &o, TRUE);
                continue;
            }
            if (*s == '`') {
                s = backquoted(s, &o, TRUE);
                continue;
            }
            if (*s == '(')
                depth++;
            else if (*s == ')')
                depth--;
            *o++ = *s++;
        }
        while (o > out && (o[-1] == ' ' || o[-1] == '\t'))
            o--;
    }
    *o = 0;
    return skip(s);
}

static void call_free(CALL *c)
{
    if (c->mem)
        hio_free(c->mem);
    c->mem = NULL;
}

/* the next macro of s into c (call_free it after); returns the rest. Its
   name and arguments take no more characters than s has, and no more
   arguments than s has commas, plus one. */
static LPCSTR parse_call(LPCSTR s, CALL *c)
{
    WORD len = lstrlen(s), commas = 0, i;
    LPSTR t;
    c->n = 0;
    for (i = 0; i < len; i++)
        if (s[i] == ',')
            commas++;
    c->mem = hio_alloc((DWORD)(commas + 1) * sizeof(LPSTR) + 2 * (DWORD)len + 2);
    if (!c->mem) {
        c->name = "";
        return s + len;
    }
    c->arg = (LPSTR FAR *)c->mem;
    t = (LPSTR)(c->arg + commas + 1);
    c->name = t;
    s = skip(s);
    while (*s && *s != '(' && *s != ';' && *s != ' ' && *s != '\t' && *s != '\r' && *s != '\n')
        *t++ = *s++;
    *t++ = 0;
    s = skip(s);
    if (*s == '(') {
        s = skip(s + 1);
        if (*s == ')') {
            s++;
        } else {
            for (;;) {
                c->arg[c->n++] = t;
                s = parse_arg(s, t);
                t += lstrlen(t) + 1;
                if (*s == ',' && c->n <= (int)commas) {
                    s++;
                    continue;
                }
                if (*s == ')')
                    s++;
                break;
            }
        }
    }
    s = skip(s);
    if (*s == ';')
        s++;
    return s;
}

static long num(LPCSTR s)
{
    long v = 0;
    BOOL neg = FALSE, hex = FALSE;
    s = skip(s);
    if (*s == '-') {
        neg = TRUE;
        s++;
    }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        hex = TRUE;
        s += 2;
    }
    for (;; s++) {
        int d;
        if (*s >= '0' && *s <= '9')
            d = *s - '0';
        else if (hex && *s >= 'a' && *s <= 'f')
            d = *s - 'a' + 10;
        else if (hex && *s >= 'A' && *s <= 'F')
            d = *s - 'A' + 10;
        else
            break;
        v = v * (hex ? 16 : 10) + d;
    }
    return neg ? -v : v;
}

static BOOL is(CALL *c, LPCSTR a, LPCSTR b)
{
    return !lstrcmpi(c->name, a) || (b && !lstrcmpi(c->name, b));
}

/* "file>window" splits into file and window */
static void split_file(LPSTR arg, LPSTR *window)
{
    LPSTR p;
    *window = NULL;
    for (p = arg; *p; p++)
        if (*p == '>') {
            *p = 0;
            *window = p + 1;
            break;
        }
}

/* ---- marks ---- */

#define MAXMARKS 8
static struct {
    char name[32];
    char file[PATHMAX];
    DWORD off;
} marks[MAXMARKS];
static int nmarks;

static int mark_find(LPCSTR n)
{
    int i;
    for (i = 0; i < nmarks; i++)
        if (!lstrcmp(marks[i].name, n))
            return i;
    return -1;
}

/* ---- menus ---- */

#define MAXITEMS 32
typedef struct {
    char id[32];
    UINT cmd;
    char macro[ARGLEN];
    HMENU menu;
} MITEM;
static MITEM FAR *items;
static int nitems;
static UINT nextcmd = 3000;

static HMENU menu_by_id(LPCSTR id)
{
    HMENU m = GetMenu(g_frame);
    static const char *const std[] = { "mnu_file", "mnu_edit", "mnu_bookmark", "mnu_helpon" };
    int i;
    for (i = 0; i < 4; i++)
        if (!lstrcmpi(id, std[i]))
            return GetSubMenu(m, i);
    for (i = 0; i < nitems; i++)
        if (!lstrcmpi(items[i].id, id) && items[i].menu && !items[i].cmd)
            return items[i].menu;
    return NULL;
}

/* an item AppendItem or InsertItem added (not an InsertMenu menu) */
static int item_find(LPCSTR id)
{
    int i;
    for (i = 0; i < nitems; i++)
        if (items[i].cmd && !lstrcmpi(items[i].id, id))
            return i;
    return -1;
}

BOOL menu_command(UINT cmd)
{
    int i;
    for (i = 0; i < nitems; i++)
        if (items[i].cmd == cmd) {
            /* (a copy: the macro may change the items) */
            LPSTR m = (LPSTR)hio_alloc((DWORD)lstrlen(items[i].macro) + 1);
            if (m) {
                lstrcpy(m, items[i].macro);
                run_macros(m);
                hio_free(m);
            }
            return TRUE;
        }
    return FALSE;
}

/* ---- RegisterRoutine: DLL functions, called with the Pascal convention
   (callr.asm) from the format string's letters (SDK: u unsigned short,
   U unsigned long, i short, I int, s near and S far string, v void: no
   parameters; "SIU" a far string, an int and an unsigned long), after
   an optional return type and "=" (U: a long; otherwise the low word
   counts). The macro must give as many parameters as the format says,
   else the function is not called. The same name registered again
   replaces the routine; each one's library is freed when it goes. */

typedef struct {
    LPSTR name, proto;
    FARPROC fn;
    HINSTANCE lib;
    void FAR *mem;
} ROUT;
static ROUT FAR *routs;
static int nrouts, maxrouts;

extern DWORD __cdecl callr(FARPROC fn, const WORD FAR *w, WORD n);

static void rout_free(ROUT FAR *r)
{
    if (r->lib)
        FreeLibrary(r->lib);
    if (r->mem)
        hio_free(r->mem);
    r->lib = NULL;
    r->mem = NULL;
}

/* at exit: the libraries let go */
void macro_cleanup(void)
{
    int i;
    for (i = 0; i < nrouts; i++)
        rout_free(&routs[i]);
    nrouts = 0;
}

static BOOL rout_add(LPCSTR name, LPCSTR proto, FARPROC fn, HINSTANCE lib)
{
    int i;
    WORD k = lstrlen(name) + 1, kp = lstrlen(proto) + 1;
    ROUT r;
    r.mem = hio_alloc((DWORD)k + kp);
    if (!r.mem)
        return FALSE;
    r.name = (LPSTR)r.mem;
    r.proto = r.name + k;
    lstrcpy(r.name, name);
    lstrcpy(r.proto, proto);
    r.fn = fn;
    r.lib = lib;
    for (i = 0; i < nrouts; i++)
        if (!lstrcmpi(routs[i].name, name)) {
            rout_free(&routs[i]);
            routs[i] = r;
            return TRUE;
        }
    if (nrouts == maxrouts) {
        int m = maxrouts ? maxrouts * 2 : 8;
        ROUT FAR *n = (ROUT FAR *)hio_alloc((DWORD)m * sizeof(ROUT));
        if (!n) {
            hio_free(r.mem);
            return FALSE;
        }
        if (routs) {
            m_cpy(n, routs, (WORD)(nrouts * sizeof(ROUT)));
            hio_free(routs);
        }
        routs = n;
        maxrouts = m;
    }
    routs[nrouts++] = r;
    return TRUE;
}

/* the call's value (FALSE: not called) */
static BOOL call_routine(int r, CALL *c, DWORD *value)
{
    LPCSTR p = routs[r].proto, eq;
    char ret = 0;
    WORD FAR *w;
    WORD k = 0, nw = 0;
    int i, np = 0;
    DWORD v;
    for (eq = p; *eq && *eq != '='; eq++)
        ;
    if (*eq == '=') {
        ret = eq > p ? *p : 0;
        p = eq + 1;
    }
    /* the parameters, and their words */
    for (eq = p; *eq; eq++) {
        if (*eq == 'v')
            continue;
        np++;
        nw += *eq == 'U' || *eq == 'S' ? 2 : 1;
    }
    if (np != c->n)
        return FALSE;
    w = (WORD FAR *)hio_alloc((DWORD)(nw ? nw : 1) * sizeof(WORD));
    if (!w)
        return FALSE;
    for (i = 0; *p; p++) {
        LPSTR a;
        if (*p == 'v')
            continue;
        a = c->arg[i++];
        switch (*p) {
        case 'U': {
            long n = num(a);
            w[k++] = HIWORD(n);
            w[k++] = LOWORD(n);
            break;
        }
        case 'S':
            w[k++] = SELECTOROF(a);
            w[k++] = OFFSETOF(a);
            break;
        case 's':
            w[k++] = OFFSETOF(a);
            break;
        default:                /* u, i, I */
            w[k++] = (WORD)num(a);
            break;
        }
    }
    v = callr(routs[r].fn, w, k);
    hio_free(w);
    *value = ret == 'U' ? v : ret == 'v' ? 1 : LOWORD(v);
    return TRUE;
}

/* ---- running ---- */

static BOOL run_one(CALL *c);

static BOOL eval_cond(LPCSTR m)
{
    CALL c;
    BOOL r;
    parse_call(m, &c);
    r = run_one(&c);
    call_free(&c);
    return r;
}

/* returns the macro's value where it has one (IsMark, Not, routines);
   TRUE otherwise */
static BOOL run_one(CALL *c)
{
    LPSTR win;
    POINT pt;
    int i;
    if (!c->name[0])
        return TRUE;
    if (is(c, "JumpId", "JI")) {
        if (c->n >= 2) {
            split_file(c->arg[0], &win);
            return jump_context(g_hlp, c->arg[0][0] ? (LPCSTR)c->arg[0] : (LPCSTR)NULL, c->arg[1], win, FALSE);
        }
    } else if (is(c, "PopupId", "PI")) {
        if (c->n >= 2)
            return jump_context(g_hlp, c->arg[0][0] ? (LPCSTR)c->arg[0] : (LPCSTR)NULL, c->arg[1], NULL, TRUE);
    } else if (is(c, "JumpContext", "JC") || is(c, "PopupContext", "PC")) {
        if (c->n >= 2) {
            BOOL pop = is(c, "PopupContext", "PC");
            HLP FAR *h;
            DWORD off;
            split_file(c->arg[0], &win);
            h = c->arg[0][0] ? hlp_get(c->arg[0]) : g_hlp;
            if (!h || !hlp_mapid(h, (DWORD)num(c->arg[1]), &off)) {
                errorbox(IDS_NOTOPIC, NULL);
                return FALSE;
            }
            if (pop) {
                GetCursorPos(&pt);
                popup_show(h, hlp_topic_at(h, off), pt);
                return TRUE;
            }
            /* "file>window": a secondary window */
            if (win && lstrcmpi(win, "main"))
                return show_secondary_offset(h, off, win);
            if (h != g_hlp && !open_file(c->arg[0], FALSE))
                return FALSE;
            return show_offset(off, TRUE, 0);
        }
    } else if (is(c, "JumpKeyword", "JK")) {
        if (c->n >= 2) {
            split_file(c->arg[0], &win);
            if (c->arg[0][0] && !open_file(c->arg[0], FALSE))
                return FALSE;
            return key_jump(c->arg[1], FALSE);
        }
    } else if (is(c, "JumpContents", NULL)) {
        if (c->n >= 1) {
            split_file(c->arg[0], &win);
            if (!open_file(c->arg[0], FALSE))
                return FALSE;
        }
        go_contents();
    } else if (is(c, "JumpHelpOn", NULL) || is(c, "HelpOn", NULL)) {
        WinHelp(g_frame, helpon, HELP_CONTENTS, 0);
    } else if (is(c, "SetHelpOnFile", NULL)) {
        if (c->n >= 1)
            hlp_strcpyn(helpon, c->arg[0], sizeof helpon);
    } else if (is(c, "SetContents", NULL)) {
        /* the file named (SDK: an error when it cannot be found, or the
           number is not in its [MAP]); it is the Contents topic while
           that file is the main window's */
        if (c->n >= 2) {
            HLP FAR *h;
            DWORD off;
            split_file(c->arg[0], &win);
            h = c->arg[0][0] ? hlp_get(c->arg[0]) : g_hlp;
            if (!h) {
                file_error(c->arg[0]);
                return FALSE;
            }
            if (!hlp_mapid(h, (DWORD)num(c->arg[1]), &off)) {
                errorbox(IDS_NOTOPIC, NULL);
                return FALSE;
            }
            if (h == g_hlp)
                g_contents = off;
        }
    } else if (is(c, "CreateButton", "CB")) {
        if (c->n >= 3)
            add_button(c->arg[0], c->arg[1], c->arg[2]);
    } else if (is(c, "DestroyButton", NULL)) {
        if (c->n >= 1)
            destroy_button(c->arg[0]);
    } else if (is(c, "ChangeButtonBinding", "CBB")) {
        if (c->n >= 2)
            change_button(c->arg[0], c->arg[1]);
    } else if (is(c, "DisableButton", "DB")) {
        if (c->n >= 1)
            enable_button(c->arg[0], FALSE);
    } else if (is(c, "EnableButton", "EB")) {
        if (c->n >= 1)
            enable_button(c->arg[0], TRUE);
    } else if (is(c, "BrowseButtons", NULL)) {
        browse_buttons();
    } else if (is(c, "Back", NULL)) {
        go_back();
    } else if (is(c, "Contents", NULL)) {
        go_contents();
    } else if (is(c, "History", NULL)) {
        show_history();
    } else if (is(c, "Search", NULL)) {
        search_dialog(NULL);
    } else if (is(c, "Next", NULL)) {
        do_command(IDB_NEXT);
    } else if (is(c, "Prev", NULL)) {
        do_command(IDB_PREV);
    } else if (is(c, "Exit", NULL)) {
        PostMessage(g_frame, WM_CLOSE, 0, 0);
    } else if (is(c, "FileOpen", NULL)) {
        file_open_dialog();
    } else if (is(c, "Print", NULL)) {
        print_topic();
    } else if (is(c, "PrinterSetup", NULL)) {
        print_setup();
    } else if (is(c, "CopyDialog", NULL)) {
        copy_dialog();
    } else if (is(c, "CopyTopic", NULL)) {
        copy_topic();
    } else if (is(c, "Annotate", NULL)) {
        annotate();
    } else if (is(c, "BookmarkDefine", NULL)) {
        bookmark_define();
    } else if (is(c, "BookmarkMore", NULL)) {
        bookmark_more();
    } else if (is(c, "HelpOnTop", NULL)) {
        set_ontop(!g_ontop);
    } else if (is(c, "About", NULL)) {
        do_command(IDM_ABOUT);
    } else if (is(c, "ExecProgram", "EP")) {
        if (c->n >= 1) {
            static const int show[] = { SW_SHOWNORMAL, SW_SHOWMINIMIZED, SW_SHOWMAXIMIZED };
            int s = c->n >= 2 ? (int)num(c->arg[1]) : 0;
            return WinExec(c->arg[0], show[s >= 0 && s <= 2 ? s : 0]) > 31;
        }
    } else if (is(c, "CloseWindow", NULL)) {
        /* the window named: "main" or a secondary window's [WINDOWS]
           name (SDK); one that is not there, nothing */
        HWND w = c->n >= 1 ? window_named(c->arg[0]) : NULL;
        if (w == g_frame)
            PostMessage(g_frame, WM_CLOSE, 0, 0);
        else if (w)
            DestroyWindow(w);
    } else if (is(c, "FocusWindow", NULL)) {
        HWND w = c->n >= 1 ? window_named(c->arg[0]) : NULL;
        if (w)
            SetActiveWindow(w);
    } else if (is(c, "PositionWindow", "PW")) {
        /* x, y, width, height in 1024ths of the screen; state 1
           maximized (the place then not used), 0 normal (SDK) */
        HWND w = c->n >= 6 ? window_named(c->arg[5]) : NULL;
        if (w && num(c->arg[4]) == 1) {
            ShowWindow(w, SW_SHOWMAXIMIZED);
        } else if (w) {
            int sx = GetSystemMetrics(SM_CXSCREEN), sy = GetSystemMetrics(SM_CYSCREEN);
            if (IsZoomed(w) || IsIconic(w))
                ShowWindow(w, SW_RESTORE);
            MoveWindow(w, (int)(num(c->arg[0]) * sx / 1024), (int)(num(c->arg[1]) * sy / 1024),
                       (int)(num(c->arg[2]) * sx / 1024), (int)(num(c->arg[3]) * sy / 1024), TRUE);
        }
    } else if (is(c, "SaveMark", NULL)) {
        if (c->n >= 1 && g_hlp) {
            i = mark_find(c->arg[0]);
            if (i < 0 && nmarks < MAXMARKS)
                i = nmarks++;
            if (i >= 0) {
                hlp_strcpyn(marks[i].name, c->arg[0], sizeof marks[i].name);
                lstrcpy(marks[i].file, g_file);
                marks[i].off = g_curoff;
            }
        }
    } else if (is(c, "GotoMark", NULL)) {
        if (c->n >= 1 && (i = mark_find(c->arg[0])) >= 0) {
            if (lstrcmpi(marks[i].file, g_file) && !open_file(marks[i].file, FALSE))
                return FALSE;
            return show_offset(marks[i].off, TRUE, 0);
        }
    } else if (is(c, "DeleteMark", NULL)) {
        if (c->n >= 1 && (i = mark_find(c->arg[0])) >= 0) {
            marks[i] = marks[--nmarks];
        }
    } else if (is(c, "IsMark", NULL)) {
        return c->n >= 1 && mark_find(c->arg[0]) >= 0;
    } else if (is(c, "Not", NULL)) {
        return c->n >= 1 ? !eval_cond(c->arg[0]) : FALSE;
    } else if (is(c, "IfThen", NULL)) {
        if (c->n >= 2 && eval_cond(c->arg[0]))
            run_macros(c->arg[1]);
    } else if (is(c, "IfThenElse", NULL)) {
        if (c->n >= 3)
            run_macros(eval_cond(c->arg[0]) ? c->arg[1] : c->arg[2]);
    } else if (is(c, "InsertMenu", NULL)) {
        if (!items)
            items = (MITEM FAR *)hio_alloc(sizeof(MITEM) * MAXITEMS);
        if (items && c->n >= 2 && nitems < MAXITEMS) {
            HMENU m = CreatePopupMenu(), bar = GetMenu(g_frame);
            int pos = c->n >= 3 ? (int)num(c->arg[2]) : -1;
            hlp_strcpyn(items[nitems].id, c->arg[0], sizeof items[nitems].id);
            items[nitems].cmd = 0;
            items[nitems].menu = m;
            nitems++;
            InsertMenu(bar, pos, MF_BYPOSITION | MF_POPUP, (UINT)m, c->arg[1]);
            DrawMenuBar(g_frame);
        }
    } else if (is(c, "AppendItem", NULL) || is(c, "InsertItem", NULL)) {
        BOOL ins = is(c, "InsertItem", NULL);
        if (!items)
            items = (MITEM FAR *)hio_alloc(sizeof(MITEM) * MAXITEMS);
        if (items && c->n >= 4 && nitems < MAXITEMS) {
            HMENU m = menu_by_id(c->arg[0]);
            if (m) {
                hlp_strcpyn(items[nitems].id, c->arg[1], sizeof items[nitems].id);
                items[nitems].cmd = nextcmd++;
                items[nitems].menu = m;
                hlp_strcpyn(items[nitems].macro, c->arg[3], sizeof items[nitems].macro);
                if (ins && c->n >= 5)
                    InsertMenu(m, (UINT)num(c->arg[4]), MF_BYPOSITION | MF_STRING, items[nitems].cmd, c->arg[2]);
                else
                    AppendMenu(m, MF_STRING, items[nitems].cmd, c->arg[2]);
                nitems++;
            }
        }
    } else if (is(c, "DeleteItem", NULL)) {
        if (c->n >= 1 && (i = item_find(c->arg[0])) >= 0) {
            DeleteMenu(items[i].menu, items[i].cmd, MF_BYCOMMAND);
            items[i] = items[--nitems];
        }
    } else if (is(c, "ChangeItemBinding", "CIB")) {
        if (c->n >= 2 && (i = item_find(c->arg[0])) >= 0)
            hlp_strcpyn(items[i].macro, c->arg[1], sizeof items[i].macro);
    } else if (is(c, "CheckItem", "CI") || is(c, "UncheckItem", "UI")) {
        if (c->n >= 1 && (i = item_find(c->arg[0])) >= 0)
            CheckMenuItem(items[i].menu, items[i].cmd, is(c, "CheckItem", "CI") ? MF_CHECKED : MF_UNCHECKED);
    } else if (is(c, "DisableItem", "DI") || is(c, "EnableItem", "EI")) {
        if (c->n >= 1 && (i = item_find(c->arg[0])) >= 0)
            EnableMenuItem(items[i].menu, items[i].cmd, is(c, "EnableItem", "EI") ? MF_ENABLED : MF_GRAYED);
    } else if (is(c, "ResetMenu", NULL)) {
        HMENU old = GetMenu(g_frame);
        SetMenu(g_frame, LoadMenu(g_inst, MAKEINTRESOURCE(1)));
        DestroyMenu(old);
        nitems = 0;
        bookmark_menu();
    } else if (is(c, "RegisterRoutine", "RR")) {
        if (c->n >= 2) {
            HINSTANCE lib = LoadLibrary(c->arg[0]);
            if ((UINT)lib < 32) {
                /* the name without its extension: NAME.DLL */
                LPSTR dll = (LPSTR)hio_alloc((DWORD)lstrlen(c->arg[0]) + 5);
                if (dll) {
                    lstrcpy(dll, c->arg[0]);
                    lstrcat(dll, ".DLL");
                    lib = LoadLibrary(dll);
                    hio_free(dll);
                }
            }
            if ((UINT)lib >= 32) {
                FARPROC f = GetProcAddress(lib, c->arg[1]);
                if (!f || !rout_add(c->arg[1], c->n >= 3 ? c->arg[2] : "", f, lib))
                    FreeLibrary(lib);
            }
        }
    } else {
        for (i = 0; i < nrouts; i++)
            if (!lstrcmpi(routs[i].name, c->name)) {
                DWORD v;
                return call_routine(i, c, &v) && v != 0;
            }
        return FALSE;
    }
    return TRUE;
}

BOOL run_macros(LPCSTR m)
{
    BOOL ok = TRUE;
    while (m && *m) {
        CALL c;
        m = parse_call(m, &c);
        if (c.name[0] && !run_one(&c))
            ok = FALSE;
        call_free(&c);
    }
    return ok;
}
