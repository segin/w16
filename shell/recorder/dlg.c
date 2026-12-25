/**
 * @file dlg.c
 * @brief w16 Recorder: its dialog boxes.
 */
#include "recorder.h"

static MACRO FAR *cur;                  /* the one the box is about */
static int curi;                        /* its place in the list; -1: a new one */
static int curmouse;

static void choose(HWND h, int id, LPCSTR a, LPCSTR b, LPCSTR c, int sel)
{
    SendDlgItemMessage(h, id, CB_ADDSTRING, 0, (LPARAM)a);
    SendDlgItemMessage(h, id, CB_ADDSTRING, 0, (LPARAM)b);
    if (c)
        SendDlgItemMessage(h, id, CB_ADDSTRING, 0, (LPARAM)c);
    SendDlgItemMessage(h, id, CB_SETCURSEL, sel, 0L);
}
static int chosen(HWND h, int id) { return (int)SendDlgItemMessage(h, id, CB_GETCURSEL, 0, 0L); }
/* Record Mouse as listed: Ignore Mouse, Everything, Clicks + Drags */
static const BYTE listed[] = { 2, 1, 0 }, meant[] = { MOUSE_NONE, MOUSE_ALL, MOUSE_CLICKS };

void read_prefs(void)
{
    defflags = GetProfileInt("Recorder", "playback", MF_WINDOW | MF_SAMEAPP | MF_NEST) & (MF_WINDOW | MF_SAMEAPP | MF_TIMED | MF_NEST);
    defmouse = GetProfileInt("Recorder", "record", MOUSE_CLICKS);
    if (defmouse < 0 || defmouse > 2)
        defmouse = MOUSE_CLICKS;
}
BOOL CALLBACK __export PrefsProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char b[8];
    (void)l;
    if (m == WM_INITDIALOG) {
        choose(h, ID_TO, "Any Application", "Same Application", NULL, defflags & MF_SAMEAPP ? 1 : 0);
        choose(h, ID_SPEED, "Fast", "Recorded Speed", NULL, defflags & MF_TIMED ? 1 : 0);
        choose(h, ID_MOUSE, "Ignore Mouse", "Everything", "Clicks + Drags", listed[defmouse]);
        choose(h, ID_RELATIVE, "Screen", "Window", NULL, defflags & MF_WINDOW ? 1 : 0);
        return TRUE;
    }
    if (m != WM_COMMAND || w != IDOK && w != IDCANCEL)
        return FALSE;
    if (w == IDOK) {
        defflags = defflags & MF_NEST | (chosen(h, ID_TO) ? MF_SAMEAPP : 0) | (chosen(h, ID_SPEED) ? MF_TIMED : 0) |
            (chosen(h, ID_RELATIVE) ? MF_WINDOW : 0);
        defmouse = meant[chosen(h, ID_MOUSE)];
        wsprintf(b, "%u", defflags);
        WriteProfileString("Recorder", "playback", b);
        wsprintf(b, "%d", defmouse);
        WriteProfileString("Recorder", "record", b);
    }
    EndDialog(h, w == IDOK);
    return TRUE;
}
void dlg_prefs(void) { DialogBox(hinst, MAKEINTRESOURCE(DLG_PREFS), hmain, (DLGPROC)PrefsProc); }

/** @brief What the Record and the Properties box have both, from the macro. */
static void fill(HWND h)
{
    char t[24];
    LPCSTR n;
    int i;
    for (i = 0; (n = key_nth(i)) != NULL; i++)
        SendDlgItemMessage(h, ID_KEY, CB_ADDSTRING, 0, (LPARAM)n);
    if (cur->key) {
        key_name(cur->key, t);
        if (SendDlgItemMessage(h, ID_KEY, CB_SELECTSTRING, (WPARAM)-1, (LPARAM)(LPSTR)t) < 0 || !t[1])
            SetDlgItemText(h, ID_KEY, t);
    }
    SendDlgItemMessage(h, ID_NAME, EM_LIMITTEXT, NAMEMAX, 0L);
    SendDlgItemMessage(h, ID_KEY, CB_LIMITTEXT, 19, 0L);
    SetDlgItemText(h, ID_NAME, cur->name);
    CheckDlgButton(h, ID_CTRL, (cur->flags & MF_CTRL_) != 0);
    CheckDlgButton(h, ID_SHIFT, (cur->flags & MF_SHIFT_) != 0);
    CheckDlgButton(h, ID_ALT, (cur->flags & MF_ALT_) != 0);
    choose(h, ID_TO, "Any Application", "Same Application", NULL, cur->flags & MF_SAMEAPP ? 1 : 0);
    choose(h, ID_SPEED, "Fast", "Recorded Speed", NULL, cur->flags & MF_TIMED ? 1 : 0);
    CheckDlgButton(h, ID_LOOP, (cur->flags & MF_LOOP) != 0);
    CheckDlgButton(h, ID_NEST, (cur->flags & MF_NEST) != 0);
    if (cur->text) {
        SetDlgItemText(h, ID_TEXT, GlobalLock(cur->text));
        GlobalUnlock(cur->text);
    }
}
static BOOL wrong(HWND h, int text, int id)
{
    say(h, text, NULL, MB_OK);
    SetFocus(GetDlgItem(h, id));
    SendDlgItemMessage(h, id, id == ID_KEY ? CB_SETEDITSEL : EM_SETSEL, 0, id == ID_KEY ? MAKELPARAM(0, -1) : MAKELPARAM(0, -1));
    return FALSE;
}
/** @brief Back into the macro. @return FALSE: something is not right (said) */
static BOOL take(HWND h)
{
    char name[NAMEMAX + 1], key[24];
    BYTE k = 0;
    WORD f, n;
    HGLOBAL t = NULL;
    GetDlgItemText(h, ID_NAME, name, sizeof name);
    GetDlgItemText(h, ID_KEY, key, sizeof key);
    if (key[0] && !(k = key_find(key)))
        return wrong(h, S_BADKEY, ID_KEY);
    f = cur->flags & ~(MF_KEYS_ | MF_SAMEAPP | MF_TIMED | MF_LOOP | MF_NEST);
    if (k)
        f |= (IsDlgButtonChecked(h, ID_CTRL) ? MF_CTRL_ : 0) | (IsDlgButtonChecked(h, ID_SHIFT) ? MF_SHIFT_ : 0) | (IsDlgButtonChecked(h, ID_ALT) ? MF_ALT_ : 0);
    if (!k && !name[0])
        return wrong(h, S_NEEDNAME, ID_NAME);
    if (k && by_key(k, f, curi) >= 0)
        return wrong(h, S_DUPKEY, ID_KEY);
    if (!k && by_name(name, curi) >= 0)
        return wrong(h, S_DUPNAME, ID_NAME);
    f |= (chosen(h, ID_TO) ? MF_SAMEAPP : 0) | (chosen(h, ID_SPEED) ? MF_TIMED : 0) |
        (IsDlgButtonChecked(h, ID_LOOP) ? MF_LOOP : 0) | (IsDlgButtonChecked(h, ID_NEST) ? MF_NEST : 0);
    n = GetWindowTextLength(GetDlgItem(h, ID_TEXT));
    if (n) {
        t = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, n + 1);
        if (!t)
            return wrong(h, E_NOMEMORY, ID_TEXT);
        GetDlgItemText(h, ID_TEXT, GlobalLock(t), n + 1);
        GlobalUnlock(t);
    }
    if (cur->text)
        GlobalFree(cur->text);
    cur->text = t;
    cur->cbtext = n ? n + 1 : 0;
    cur->key = k;
    cur->flags = f;
    lstrcpy(cur->name, name);
    return TRUE;
}
BOOL CALLBACK __export MacroProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char b[80], f[64];
    if (m == WM_INITDIALOG) {
        fill(h);
        if (curi < 0) {
            choose(h, ID_MOUSE, "Ignore Mouse", "Everything", "Clicks + Drags", listed[curmouse]);
            choose(h, ID_RELATIVE, "Screen", "Window", NULL, cur->flags & MF_WINDOW ? 1 : 0);
            EnableWindow(GetDlgItem(h, ID_RELATIVE), curmouse != MOUSE_NONE);
        } else {
            SetDlgItemText(h, ID_RELATIVE, cur->flags & MF_WINDOW ? "Window" : "Screen");
            LoadString(hinst, !cur->cx ? S_NOMOUSE : cur->cx == (WORD)GetSystemMetrics(SM_CXSCREEN) && cur->cy == (WORD)GetSystemMetrics(SM_CYSCREEN) ? S_SCREEN : S_OTHERSCREEN, f, sizeof f);
            wsprintf(b, f, cur->cx, cur->cy);
            SetDlgItemText(h, ID_NOTE, b);
        }
        return TRUE;
    }
    if (m != WM_COMMAND)
        return FALSE;
    if (w == ID_MOUSE && HIWORD(l) == CBN_SELCHANGE && curi < 0) {
        EnableWindow(GetDlgItem(h, ID_RELATIVE), chosen(h, ID_MOUSE) != 0);
        return TRUE;
    }
    if (w == IDOK) {
        if (!take(h))
            return TRUE;
        if (curi < 0) {
            curmouse = meant[chosen(h, ID_MOUSE)];
            cur->flags = cur->flags & ~MF_WINDOW | (chosen(h, ID_RELATIVE) ? MF_WINDOW : 0);
        }
        EndDialog(h, 1);
        return TRUE;
    }
    if (w == IDCANCEL) {
        EndDialog(h, 0);
        return TRUE;
    }
    return FALSE;
}
BOOL dlg_record(MACRO FAR *m, int *mouse)
{
    int r;
    cur = m;
    curi = -1;
    curmouse = *mouse;
    r = DialogBox(hinst, MAKEINTRESOURCE(DLG_RECORD), hmain, (DLGPROC)MacroProc);
    *mouse = curmouse;
    return r == 1;
}
BOOL dlg_props(int i)
{
    RECEVENT FAR *e;
    cur = &macros[i];
    curi = i;
    if (DialogBox(hinst, MAKEINTRESOURCE(DLG_PROPS), hmain, (DLGPROC)MacroProc) != 1)
        return FALSE;
    e = (RECEVENT FAR *)GlobalLock(cur->code);
    e[0].msg = cur->flags;
    GlobalUnlock(cur->code);
    return TRUE;
}

/** @brief A line of the events' list. */
static void event_line(RECEVENT FAR *base, WORD i, LPSTR to)
{
    static const char *const mouse[] = { "Mouse Move", "Left Button Down", "Left Button Up", "Left Double Click", "Right Button Down",
        "Right Button Up", "Right Double Click", "Middle Button Down", "Middle Button Up", "Middle Double Click" };
    RECEVENT FAR *e = base + i;
    WORD m = e->msg & 0x3FFF;
    char k[24];
    LPCSTR win = (LPCSTR)base + e->win, what;
    if (win[0] == '\r')
        win = "(desktop)";
    wsprintf(to, "%04u ", i);
    if (e->msg & EVF_ACTIVATE)
        lstrcat(to, e->msg & EVF_RESTORE ? "(Restore) " : "(Activate) ");
    to += lstrlen(to);
    if (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST)
        wsprintf(to, "%s, (%d,%d), %.100s, %lu msec", (LPSTR)mouse[m - WM_MOUSEFIRST], (int)e->lo, (int)e->hi, win, e->time * (DWORD)TICK);
    else {
        what = m == WM_KEYDOWN ? "Key Down" : m == WM_KEYUP ? "Key Up" : m == WM_SYSKEYDOWN ? "Syskey Down" : "Syskey Up";
        key_name(LOBYTE(e->lo), k);
        wsprintf(to, "%s, %s, %.100s, %lu msec", what, (LPSTR)k, win, e->time * (DWORD)TICK);
    }
}
BOOL CALLBACK __export EventsProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char b[220];
    RECEVENT FAR *e;
    WORD i;
    (void)l;
    if (m == WM_INITDIALOG) {
        key_text(cur->key, cur->flags, b);
        SetDlgItemText(h, ID_NOTE, cur->key ? (LPSTR)b : cur->name);
        e = (RECEVENT FAR *)GlobalLock(cur->code);
        SendDlgItemMessage(h, ID_EVENTS, WM_SETREDRAW, 0, 0L);
        for (i = 1; i < e[0].lo; i++) {
            event_line(e, i, b);
            if (SendDlgItemMessage(h, ID_EVENTS, LB_ADDSTRING, 0, (LPARAM)(LPSTR)b) < 0)
                break;
        }
        SendDlgItemMessage(h, ID_EVENTS, WM_SETREDRAW, 1, 0L);
        SendDlgItemMessage(h, ID_EVENTS, LB_SETCURSEL, 0, 0L);
        GlobalUnlock(cur->code);
        return TRUE;
    }
    if (m == WM_COMMAND && (w == IDOK || w == IDCANCEL)) {
        EndDialog(h, 1);
        return TRUE;
    }
    return FALSE;
}
void dlg_events(int i)
{
    cur = &macros[i];
    DialogBox(hinst, MAKEINTRESOURCE(DLG_EVENTS), hmain, (DLGPROC)EventsProc);
}

BOOL CALLBACK __export PausedProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    RECT r;
    char b[100];
    if (m == WM_INITDIALOG) {
        GetWindowRect(h, &r);
        SetWindowPos(h, NULL, (GetSystemMetrics(SM_CXSCREEN) - r.right + r.left) / 2, (GetSystemMetrics(SM_CYSCREEN) - r.bottom + r.top) / 2,
            0, 0, SWP_NOSIZE | SWP_NOZORDER);
        CheckRadioButton(h, ID_SAVE, ID_CANCELREC, ID_SAVE);
        if ((WORD)l == E_TOOLONG)
            EnableWindow(GetDlgItem(h, ID_RESUME), FALSE);
        if ((WORD)l >= 2000) {
            LoadString(hinst, (WORD)l, b, sizeof b);
            MessageBox(h, b, "Recorder", MB_OK | MB_ICONEXCLAMATION);
        }
        SetFocus(GetDlgItem(h, ID_SAVE));
        return FALSE;
    }
    if (m != WM_COMMAND)
        return FALSE;
    if (w == IDOK) {
        EndDialog(h, IsDlgButtonChecked(h, ID_RESUME) ? ID_RESUME : IsDlgButtonChecked(h, ID_CANCELREC) ? ID_CANCELREC : ID_SAVE);
        return TRUE;
    }
    if (w == IDCANCEL) {
        EndDialog(h, IsWindowEnabled(GetDlgItem(h, ID_RESUME)) ? ID_RESUME : ID_SAVE);
        return TRUE;
    }
    return FALSE;
}
int dlg_paused(WORD why)
{
    int r = DialogBoxParam(hinst, MAKEINTRESOURCE(DLG_PAUSED), hmain, (DLGPROC)PausedProc, why);
    return r > 0 ? r : ID_SAVE;
}
