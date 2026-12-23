/*
 * w16cpl.c - the w16 applet (W16CPL.CPL, a w16 extension: Windows 3.1 has
 * no [w16] section). It shows SYSTEM.INI's [w16] keys (docs/
 * w16-settings.md) and changes them, so that no one has to edit the file
 * by hand.
 *
 * The list holds every key w16 reads (the table below: the enhancements
 * first, then the debugging aids), then any other key the section has,
 * each with its value, or its default when the file does not set it.
 * Choosing a key shows what it does, its default and, for an enhancement,
 * the value that gives stock Windows 3.1; the Value box offers the key's
 * usual values and takes any other text. Default takes the key out of the
 * file (the module that reads it then uses its default); Windows 3.1 sets
 * every enhancement that has one to its stock value. Nothing is written
 * until OK: then each changed key is written (or removed), and since every
 * key is read when its module starts, the applet offers to restart w16.
 *
 * ZOI: no limit on keys or on a value's length; the list, the entries and
 * every string grow in global memory (a segment is the bound).
 */
#include "w16cpl.h"
#include "cplutil.h"

HINSTANCE g_hinst;
static char s_sysini[] = "SYSTEM.INI";
static char s_w16[] = "w16";

/* ---- the keys w16 reads ---- */

#define K_ENH 0     /* an enhancement (ARCHITECTURE.md 6.8) */
#define K_DBG 1     /* a debugging aid */

typedef struct {
    const char *name;
    const char *def;        /* the module's default; NULL: none (not set) */
    const char *stock;      /* Windows 3.1's value; NULL: no such switch */
    BYTE kind;
    const char *choices;    /* "VALUE - label" items, each 0-terminated, a
                               0 after the last; NULL: none */
} KEYDEF;

static const char c_on1[] = "1 - On\0" "0 - Off, as Windows 3.1\0";
static const char c_off1[] = "0 - Off, as Windows 3.1\0" "1 - On\0";
static const char c_dbg[] = "0 - Off\0" "1 - On\0";

static const KEYDEF keys[] = {
    { "ScrollBarMenu",       "1", "0", K_ENH, c_on1 },
    { "DesktopVersion",      "1", "0", K_ENH, c_on1 },
    { "NotepadAccelerators", "1", "0", K_ENH, c_on1 },
    { "ProgmanUnlimited",    "1", "0", K_ENH, c_on1 },
    { "PEError",             "1", "0", K_ENH, c_on1 },
    { "FileManagerWfW",      "1", "0", K_ENH, c_on1 },
    { "PifFieldFix",         "1", "0", K_ENH, c_on1 },
    { "LargeMemory",         "1", "0", K_ENH, c_on1 },
    { "V86HltYield",         "1", "0", K_ENH, c_on1 },
    { "DebugToAux",          "0", "1", K_ENH,
      "0 - To AUX only when it is not the console\0" "1 - Always to AUX, as Windows 3.1\0" },
    { "FontAliases",         "Arial,Times New Roman,Courier New", "", K_ENH,
      "Arial,Times New Roman,Courier New - The default\0" " - None, as Windows 3.1\0" },
    { "RegeditNewStyle",     "2", "0", K_ENH,
      "0 - Windows 3.1's program exactly\0" "1 - Start in the New Style view\0"
      "2 - Start in Windows 3.1's views, View menu offered\0" },
    { "ExtendedUserHeap",    "0", "0", K_ENH, c_off1 },
    { "ExtendedGdiHeap",     "0", "0", K_ENH, c_off1 },
    { "W32SReplace",         "1", NULL, K_ENH,
      "1 - w16's own Win32s device\0" "0 - The file SYSTEM.INI names\0" },
    { "MouseTrailDecay",     "2", NULL, K_ENH,
      "2 - About 0.6 seconds, as Windows 3.1 looks\0" "1 - One image a tick\0" },
    { "TrueTypeHinting",     "29", NULL, K_ENH,
      "29 - Instructions, hinted widths, autohinter\0" "0 - No hinting\0" },
    { "CrashLog",            "1", NULL, K_DBG, "1 - On\0" "0 - Off\0" },
    { "FaultBox",            "1", NULL, K_DBG,
      "1 - Application Error box\0" "0 - Report on the screen, end w16\0" },
    { "debuglog",            NULL, NULL, K_DBG, "C:\\W16DBG.LOG - A log file\0" },
    { "trace",               NULL, NULL, K_DBG, NULL },
    { "tracefrom",           NULL, NULL, K_DBG, NULL },
    { "traceret",            "0", NULL, K_DBG, c_dbg },
    { "tracestop",           "0", NULL, K_DBG, NULL },
    { "tracedump",           "0", NULL, K_DBG, NULL },
    { "tracedumparg",        "0", NULL, K_DBG, NULL },
    { "watchdog",            "0", NULL, K_DBG, "0 - Off\0" "15 - 15 seconds\0" },
    { "hangwatch",           "0", NULL, K_DBG, "0 - Off\0" "30 - 30 seconds\0" },
    { "exitmsg",             "0", NULL, K_DBG, c_dbg },
    { "modmap",              "0", NULL, K_DBG, c_dbg },
    { "schedlog",            "0", NULL, K_DBG, c_dbg },
    { "heapcheck",           "0", NULL, K_DBG, c_dbg },
    { "int21log",            "0", NULL, K_DBG, c_dbg },
    { "profilelog",          "0", NULL, K_DBG, c_dbg },
    { "vxdlog",              "0", NULL, K_DBG, c_dbg },
    { "idle1689",            "0", NULL, K_DBG, c_dbg },
    { "userlog",             "0", NULL, K_DBG, c_dbg },
    { "menulog",             "0", NULL, K_DBG, c_dbg },
    { "gdilog",              "0", NULL, K_DBG, c_dbg },
    { "vmmtrace",            "0", NULL, K_DBG,
      "0 - Off\0" "1 - The VMM's trace\0" "2 - The DOS VMs' trace\0"
      "3 - Watch _MapPhysToLinear\0" "4 - Step W32S.386's Device_Init\0" },
};
#define NKEYS (sizeof keys / sizeof keys[0])

/* ---- the entries: one a line of the list ---- */

typedef struct {
    int def;            /* index in keys[]; -1: another key of the file */
    HGLOBAL name;       /* the key's name (another key's only) */
    HGLOBAL val;        /* the value while set */
    BYTE set;           /* the file has (will have) the key */
    BYTE changed;
} ENTRY;

static HGLOBAL g_ents;          /* ENTRY[], grows */
static int g_n;
static BOOL g_filling;          /* the Value box is set by us */

#define ENT(i) (((ENTRY FAR *)GlobalLock(g_ents))[i])

static HGLOBAL gstr(const char FAR *s, int n)
{
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (DWORD)n + 1);
    if (h) {
        char FAR *p = (char FAR *)GlobalLock(h);
        int k;
        for (k = 0; k < n; k++)
            p[k] = s[k];
        p[n] = 0;
        GlobalUnlock(h);
    }
    return h;
}

/* a key's value from SYSTEM.INI, in a block that grows until it fits */
static HGLOBAL read_value(const char FAR *key)
{
    UINT size = 256;
    for (;;) {
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, size);
        UINT n;
        if (!h)
            return NULL;
        n = GetPrivateProfileString(s_w16, key, "", GlobalLock(h), size, s_sysini);
        GlobalUnlock(h);
        if (n < size - 1 || size >= 0xF000u)
            return h;
        GlobalFree(h);
        size = size > 0x7800u ? 0xF000u : size * 2;
    }
}

static int add_entry(int def, HGLOBAL name, HGLOBAL val, BOOL set)
{
    ENTRY FAR *e;
    if (!g_ents)
        g_ents = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 16 * sizeof(ENTRY));
    else if ((g_n % 16) == 0) {
        HGLOBAL h = GlobalReAlloc(g_ents, (DWORD)(g_n + 16) * sizeof(ENTRY),
                                  GMEM_MOVEABLE | GMEM_ZEROINIT);
        if (!h)
            return 0;
        g_ents = h;
    }
    if (!g_ents)
        return 0;
    e = (ENTRY FAR *)GlobalLock(g_ents) + g_n;
    e->def = def;
    e->name = name;
    e->val = val;
    e->set = (BYTE)set;
    e->changed = 0;
    GlobalUnlock(g_ents);
    g_n++;
    return 1;
}

static void free_entries(void)
{
    int i;
    if (g_ents) {
        ENTRY FAR *e = (ENTRY FAR *)GlobalLock(g_ents);
        for (i = 0; i < g_n; i++) {
            if (e[i].name)
                GlobalFree(e[i].name);
            if (e[i].val)
                GlobalFree(e[i].val);
        }
        GlobalUnlock(g_ents);
        GlobalFree(g_ents);
    }
    g_ents = NULL;
    g_n = 0;
}

/* the entries: the table's keys, then the file's others */
static void load(void)
{
    HGLOBAL hk = cpl_section_keys(s_sysini, s_w16);
    char FAR *kl = hk ? (char FAR *)GlobalLock(hk) : NULL;
    char FAR *p;
    int i;
    for (i = 0; i < (int)NKEYS; i++) {
        BOOL set = FALSE;
        for (p = kl; p && *p; p += lstrlen(p) + 1)
            if (!lstrcmpi(p, keys[i].name)) {
                set = TRUE;
                break;
            }
        add_entry(i, NULL, set ? read_value(keys[i].name) : NULL, set);
    }
    for (p = kl; p && *p; p += lstrlen(p) + 1) {
        for (i = 0; i < (int)NKEYS && lstrcmpi(p, keys[i].name); i++)
            ;
        if (i == (int)NKEYS)
            add_entry(-1, gstr(p, lstrlen(p)), read_value(p), TRUE);
    }
    if (hk) {
        GlobalUnlock(hk);
        GlobalFree(hk);
    }
}

static const char FAR *ent_name(ENTRY FAR *e)
{
    return e->def >= 0 ? (const char FAR *)keys[e->def].name : (const char FAR *)GlobalLock(e->name);
}

static void ent_name_done(ENTRY FAR *e)
{
    if (e->def < 0)
        GlobalUnlock(e->name);
}

/* ---- the list ---- */

/* the list's line of entry i: "name<TAB>value" */
static void list_line(HWND lb, int i, BOOL replace)
{
    ENTRY FAR *e = &ENT(i);
    const char FAR *name = ent_name(e);
    const char FAR *val = e->set && e->val ? (const char FAR *)GlobalLock(e->val) : "";
    char shown[64];
    HGLOBAL h;
    int n;
    if (!e->set) {
        char fmt[32];
        const char *d = e->def >= 0 ? keys[e->def].def : NULL;
        if (d && *d) {
            LoadString(g_hinst, IDS_DEFAULT, fmt, sizeof fmt);
            n = lstrlen(d);
            /* a long default (FontAliases) is cut: the Value box has it */
            if (n > 40) {
                char cut[44];
                lstrcpyn(cut, d, 38);
                lstrcat(cut, "...");
                wsprintf(shown, fmt, (LPSTR)cut);
            } else
                wsprintf(shown, fmt, (LPSTR)d);
        } else
            LoadString(g_hinst, d ? IDS_EMPTY : IDS_NOTSET, shown, sizeof shown);
        val = shown;
    } else if (!*val)
        LoadString(g_hinst, IDS_EMPTY, shown, sizeof shown), val = shown;
    n = lstrlen(name) + lstrlen(val) + 2;
    h = GlobalAlloc(GMEM_MOVEABLE, n);
    if (h) {
        char FAR *t = (char FAR *)GlobalLock(h);
        lstrcpy(t, name);
        lstrcat(t, "\t");
        lstrcat(t, val);
        if (replace)
            SendMessage(lb, LB_DELETESTRING, i, 0);
        SendMessage(lb, LB_INSERTSTRING, replace ? i : -1, (LPARAM)t);
        GlobalUnlock(h);
        GlobalFree(h);
    }
    if (e->set && e->val)
        GlobalUnlock(e->val);
    ent_name_done(e);
    GlobalUnlock(g_ents);
}

/* the item of a key's choices whose value is v ("v - label"), or NULL */
static const char *choice_of(const char *ch, const char FAR *v)
{
    int n = lstrlen(v);
    for (; ch && *ch; ch += lstrlen(ch) + 1) {
        int k;
        for (k = 0; k < n && ch[k] == v[k]; k++)
            ;
        if (k == n && ch[n] == ' ' && ch[n + 1] == '-' && ch[n + 2] == ' ')
            return ch;
    }
    return NULL;
}

/* the value a text of the Value box means: an item's value, else itself */
static int text_value(const char *ch, const char FAR *t)
{
    int n = lstrlen(t);
    for (; ch && *ch; ch += lstrlen(ch) + 1)
        if (!lstrcmp(ch, t)) {
            const char *d = ch;
            while (!(d[0] == ' ' && d[1] == '-' && d[2] == ' '))
                d++;
            return (int)(d - ch);
        }
    return n;
}

/* the dialog for entry i: the Value box's items and text, the key's kind
   and description */
static void show(HWND dlg, int i)
{
    HWND cb = GetDlgItem(dlg, IDC_W_VALUE);
    ENTRY FAR *e;
    const KEYDEF *k;
    const char *ch;
    char t[300], fmt[80];
    const char FAR *v;
    if (i < 0 || i >= g_n)
        return;
    e = &ENT(i);
    k = e->def >= 0 ? &keys[e->def] : NULL;
    g_filling = TRUE;
    SendMessage(cb, CB_RESETCONTENT, 0, 0);
    for (ch = k ? k->choices : NULL; ch && *ch; ch += lstrlen(ch) + 1)
        SendMessage(cb, CB_ADDSTRING, 0, (LPARAM)(LPSTR)ch);
    v = e->set && e->val ? (const char FAR *)GlobalLock(e->val)
      : k && k->def ? (const char FAR *)k->def : "";
    ch = k ? choice_of(k->choices, v) : NULL;
    SetWindowText(cb, ch ? (LPCSTR)ch : (LPCSTR)v);
    if (e->set && e->val)
        GlobalUnlock(e->val);
    g_filling = FALSE;
    /* the kind and the defaults */
    if (!k)
        LoadString(g_hinst, IDS_OTHER, t, sizeof t);
    else {
        char d[24], s[24];
        const char *dv = k->def;
        s[0] = 0;
        if (!dv)
            LoadString(g_hinst, IDS_NODEF, d, sizeof d);
        else if (!*dv)
            LoadString(g_hinst, IDS_EMPTY, d, sizeof d);
        else if (lstrlen(dv) < (int)sizeof d)
            lstrcpy(d, dv);
        else
            lstrcpy(d, "Arial, ...");
        if (k->stock && !*k->stock)
            LoadString(g_hinst, IDS_EMPTY, s, sizeof s);
        else if (k->stock)
            lstrcpy(s, k->stock);
        LoadString(g_hinst, k->kind == K_DBG ? IDS_DBG : k->stock ? IDS_ENH : IDS_ENHNOSTOCK,
                   fmt, sizeof fmt);
        wsprintf(t, fmt, (LPSTR)d, (LPSTR)s);
    }
    SetDlgItemText(dlg, IDC_W_KIND, t);
    if (!k || !LoadString(g_hinst, IDS_DESC + e->def, t, sizeof t))
        t[0] = 0;
    SetDlgItemText(dlg, IDC_W_DESC, t);
    EnableWindow(GetDlgItem(dlg, IDC_W_DEFAULT), e->set || k == NULL);
    GlobalUnlock(g_ents);
}

/* entry i takes value v (n bytes) */
static void set_value(HWND dlg, int i, const char FAR *v, int n)
{
    ENTRY FAR *e = &ENT(i);
    HGLOBAL h = gstr(v, n);
    if (h) {
        if (e->val)
            GlobalFree(e->val);
        e->val = h;
        e->set = 1;
        e->changed = 1;
    }
    GlobalUnlock(g_ents);
    if (h) {
        HWND lb = GetDlgItem(dlg, IDC_W_LIST);
        list_line(lb, i, TRUE);
        SendMessage(lb, LB_SETCURSEL, i, 0);
        EnableWindow(GetDlgItem(dlg, IDC_W_DEFAULT), TRUE);
    }
}

/* the Value box's text (typed or chosen) to entry i */
static void value_changed(HWND dlg, int i, BOOL chosen)
{
    HWND cb = GetDlgItem(dlg, IDC_W_VALUE);
    ENTRY FAR *e;
    const char *ch;
    int n, sel = -1;
    HGLOBAL h;
    if (g_filling || i < 0 || i >= g_n)
        return;
    if (chosen) {
        sel = (int)SendMessage(cb, CB_GETCURSEL, 0, 0);
        if (sel < 0)
            return;
        n = (int)SendMessage(cb, CB_GETLBTEXTLEN, sel, 0);
    } else
        n = GetWindowTextLength(cb);
    h = GlobalAlloc(GMEM_MOVEABLE, (DWORD)n + 1);
    if (!h)
        return;
    {
        char FAR *t = (char FAR *)GlobalLock(h);
        if (chosen)
            SendMessage(cb, CB_GETLBTEXT, sel, (LPARAM)t);
        else
            GetWindowText(cb, t, n + 1);
        e = &ENT(i);
        ch = e->def >= 0 ? keys[e->def].choices : NULL;
        GlobalUnlock(g_ents);
        set_value(dlg, i, t, text_value(ch, t));
        GlobalUnlock(h);
    }
    GlobalFree(h);
}

/* Default: the key leaves the file */
static void to_default(HWND dlg, int i)
{
    ENTRY FAR *e;
    if (i < 0 || i >= g_n)
        return;
    e = &ENT(i);
    if (e->set) {
        e->set = 0;
        e->changed = 1;
    }
    GlobalUnlock(g_ents);
    list_line(GetDlgItem(dlg, IDC_W_LIST), i, TRUE);
    SendDlgItemMessage(dlg, IDC_W_LIST, LB_SETCURSEL, i, 0);
    show(dlg, i);
}

/* Windows 3.1: every enhancement that has a stock value takes it */
static void to_stock(HWND dlg, int cur)
{
    int i;
    for (i = 0; i < g_n; i++) {
        ENTRY FAR *e = &ENT(i);
        int d = e->def;
        GlobalUnlock(g_ents);
        if (d >= 0 && keys[d].kind == K_ENH && keys[d].stock)
            set_value(dlg, i, keys[d].stock, lstrlen(keys[d].stock));
    }
    SendDlgItemMessage(dlg, IDC_W_LIST, LB_SETCURSEL, cur, 0);
    show(dlg, cur);
}

/* OK: the changed keys to SYSTEM.INI; TRUE if any */
static BOOL save(void)
{
    BOOL any = FALSE;
    int i;
    ENTRY FAR *e = (ENTRY FAR *)GlobalLock(g_ents);
    for (i = 0; i < g_n; i++) {
        const char FAR *name;
        if (!e[i].changed)
            continue;
        name = ent_name(&e[i]);
        WritePrivateProfileString(s_w16, name,
                                  e[i].set && e[i].val ? (LPCSTR)GlobalLock(e[i].val) : NULL,
                                  s_sysini);
        if (e[i].set && e[i].val)
            GlobalUnlock(e[i].val);
        ent_name_done(&e[i]);
        any = TRUE;
    }
    GlobalUnlock(g_ents);
    return any;
}

/* ---- the dialogs ---- */

BOOL FAR PASCAL __loadds RestartProc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (m) {
    case WM_INITDIALOG:
        SendDlgItemMessage(dlg, IDC_RS_ICON, STM_SETICON, (WPARAM)LoadIcon(NULL, IDI_EXCLAMATION), 0);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDC_RS_RESTART || wp == IDC_RS_CONTINUE || wp == IDCANCEL) {
            EndDialog(dlg, wp == IDC_RS_RESTART);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

BOOL FAR PASCAL __loadds W16Proc(HWND dlg, UINT m, WPARAM wp, LPARAM lp)
{
    HWND lb = GetDlgItem(dlg, IDC_W_LIST);
    int i;
    switch (m) {
    case WM_INITDIALOG: {
        int tab = 80;
        SendMessage(lb, LB_SETTABSTOPS, 1, (LPARAM)(int FAR *)&tab);
        load();
        for (i = 0; i < g_n; i++)
            list_line(lb, i, FALSE);
        SendMessage(lb, LB_SETCURSEL, 0, 0);
        show(dlg, 0);
        return TRUE;
    }
    case WM_COMMAND:
        i = (int)SendMessage(lb, LB_GETCURSEL, 0, 0);
        switch (wp) {
        case IDOK:
            EndDialog(dlg, save() ? 2 : 1);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, 0);
            return TRUE;
        case IDC_W_LIST:
            if (HIWORD(lp) == LBN_SELCHANGE)
                show(dlg, i);
            return TRUE;
        case IDC_W_VALUE:
            if (HIWORD(lp) == CBN_EDITCHANGE)
                value_changed(dlg, i, FALSE);
            else if (HIWORD(lp) == CBN_SELCHANGE)
                value_changed(dlg, i, TRUE);
            return TRUE;
        case IDC_W_DEFAULT:
            to_default(dlg, i);
            return TRUE;
        case IDC_W_STOCK:
            to_stock(dlg, i);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static void run(HWND parent)
{
    int r = DialogBox(g_hinst, MAKEINTRESOURCE(DLG_W16), parent, W16Proc);
    free_entries();
    if (r == 2 && DialogBox(g_hinst, MAKEINTRESOURCE(DLG_RESTART), parent, RestartProc) == 1)
        ExitWindows(EW_RESTARTWINDOWS, 0);
}

LONG FAR PASCAL __loadds CPlApplet(HWND hwnd, UINT msg, LPARAM l1, LPARAM l2)
{
    switch (msg) {
    case CPL_INIT:
        return 1;
    case CPL_GETCOUNT:
        return 1;
    case CPL_INQUIRE: {
        LPCPLINFO p = (LPCPLINFO)l2;
        p->idIcon = IDI_W16;
        p->idName = IDS_NAME;
        p->idInfo = IDS_INFO;
        p->lData = 0;
        return 0;
    }
    case CPL_DBLCLK:
        run(hwnd);
        return 0;
    case CPL_EXIT:
        return 0;
    }
    (void)l1;
    return 0;
}

int __cdecl __far cpl_libmain(HINSTANCE h)
{
    g_hinst = h;
    return 1;
}

int FAR PASCAL __loadds WEP(int exit)
{
    (void)exit;
    return 1;
}
