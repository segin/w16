/**
 * @file dosini.c
 * @brief CONFIG.SYS and AUTOEXEC.BAT made fit for w16: enough FILES=, a
 *        STACKS= line, the Windows directory on the path, a TEMP
 *        directory; an XMS driver missed is told of. The user may let
 *        Setup do it (the old files are kept), look at it first, have it
 *        put beside them (.WIN), or not have it.
 */
#include <windows.h>
#include <string.h>
#include "winsetup.h"

#define ROOM 12000

static char far *text[2];       /* CONFIG.SYS, AUTOEXEC.BAT as they shall be */
static HGLOBAL gtext[2];
static BOOL changed[2], no_xms;
static char files[2][16];       /* "C:\CONFIG.SYS" */

/** @brief The line at p: where the next begins. */
static LPSTR next(LPSTR p) { while (*p && *p != '\n') p++; return *p ? p + 1 : p; }

/** @brief Does a line begin with a word (after blanks and '@')? @return what follows it, 0: no */
static LPSTR begins(LPSTR p, const char *w)
{
    while (*p == ' ' || *p == '\t' || *p == '@') p++;
    for (; *w; w++, p++) if ((char)(DWORD)AnsiUpper((LPSTR)(DWORD)(BYTE)*p) != *w) return 0;
    return p;
}

/** @brief The first line that begins so. @param rest what follows the word */
static LPSTR line_with(LPSTR t, const char *w, LPSTR *rest)
{
    LPSTR r;
    for (; *t; t = next(t)) if ((r = begins(t, w)) != 0) { if (rest) *rest = r; return t; }
    return 0;
}

/** @brief Put a string in at p; the line it replaces (n bytes) goes. */
static BOOL put(int k, LPSTR p, UINT n, const char *s)
{
    UINT len = lstrlen(s), all = lstrlen(text[k]), at = (UINT)(p - text[k]), i;
    if (all - n + len + 1 > ROOM) return FALSE;
    if (len > n) for (i = all - at - n + 1; i--;) p[len + i] = p[n + i];
    else for (i = 0; i <= all - at - n; i++) p[len + i] = p[n + i];
    _fmemcpy(p, s, len);
    return changed[k] = TRUE;
}

/** @brief Is a word in a line, whatever its capitals? */
static BOOL has(LPSTR p, const char *w)
{
    LPSTR e = next(p);
    int n = lstrlen(w), i;
    for (; p + n <= e; p++) {
        for (i = 0; i < n && (char)(DWORD)AnsiUpper((LPSTR)(DWORD)(BYTE)p[i]) == w[i]; i++) ;
        if (i == n) return TRUE;
    }
    return FALSE;
}

/** @brief NAME=n in CONFIG.SYS at least so much. */
static void at_least(const char *name, UINT want)
{
    char s[40];
    LPSTR r, p = line_with(text[0], name, &r);
    UINT v = 0;
    wsprintf(s, "%s=%u\r\n", (LPSTR)name, want);
    if (!p) { put(0, text[0] + lstrlen(text[0]), 0, s); return; }
    while (*r == ' ' || *r == '=' || *r == '\t') r++;
    while (*r >= '0' && *r <= '9') v = v * 10 + *r++ - '0';
    if (v < want) put(0, p, (UINT)(next(p) - p), s);
}

/** @brief A file into memory, a line's end at its end. */
static BOOL load(int k)
{
    HFILE f;
    UINT n = 0;
    changed[k] = FALSE;
    if ((gtext[k] = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, ROOM + 200)) == 0) return FALSE;
    text[k] = (char far *)GlobalLock(gtext[k]);
    f = _lopen(files[k], OF_READ);
    if (f != HFILE_ERROR) {
        if (_llseek(f, 0, 2) > ROOM - 1500) { _lclose(f); return FALSE; }
        _llseek(f, 0, 0);
        n = _lread(f, text[k], ROOM - 1500);
        _lclose(f);
    }
    while (n && text[k][n - 1] == 26) n--;
    text[k][n] = 0;
    if (n && text[k][n - 1] != '\n') lstrcat(text[k], "\r\n");
    return TRUE;
}

/** @brief What w16 wants of both. */
static void rules(void)
{
    static const char *xms[] = { "HIMEM", "QEMM", "386MAX", "BLUEMAX", "XMGR", "FDXMS", "JEMMEX" };
    char s[300], tmp[160], ifs[160];
    LPSTR p, r;
    int k;
    WORD v = HIWORD(GetVersion());
    no_xms = TRUE;
    for (p = text[0]; *p; p = next(p))
        if (begins(p, "DEVICE")) for (k = 0; k < sizeof xms / sizeof xms[0]; k++) if (has(p, xms[k])) no_xms = FALSE;
    join(ifs, win_dir, "HIMEM.SYS");
    if (no_xms && exists(ifs)) {        /* w16's own, before the drivers that need it */
        wsprintf(s, "DEVICE=%s\r\n", (LPSTR)ifs);
        put(0, text[0], 0, s);
        no_xms = FALSE;
    }
    at_least("FILES", 30);
    if (!line_with(text[1], "SMARTDRV", 0)) at_least("BUFFERS", 20);
    if (!line_with(text[0], "STACKS", 0) && v >= 0x0314) put(0, text[0] + lstrlen(text[0]), 0, "STACKS=9,256\r\n");
    /* the network's helper, where there is one to help */
    join(ifs, win_dir, "IFSHLP.SYS");
    GetPrivateProfileString("386Enh", "network", "", tmp, sizeof tmp, "SYSTEM.INI");
    if (exists(ifs) && has(tmp, "VREDIR")) {
        for (p = text[0]; *p && !has(p, "IFSHLP.SYS"); p = next(p)) ;
        if (!*p) { wsprintf(s, "DEVICE=%s\r\n", (LPSTR)ifs); put(0, text[0] + lstrlen(text[0]), 0, s); }
    }
    /* the path: a line of its own, before anything that may not return */
    p = line_with(text[1], "PATH", &r);
    if (!p) p = line_with(text[1], "SET PATH", &r);
    if (!p) { wsprintf(s, "PATH %s\r\n", (LPSTR)win_dir); put(1, line_with(text[1], "ECHO OFF", 0) == text[1] ? next(text[1]) : text[1], 0, s); }
    else if (!has(p, win_dir)) {
        while (*r == ' ' || *r == '=' || *r == '\t') r++;
        wsprintf(s, "%s;", (LPSTR)win_dir);
        put(1, r, 0, s);
    }
    if (!line_with(text[1], "SET TEMP", 0)) {
        p = line_with(text[1], "PATH", 0);
        if (!p) p = line_with(text[1], "SET PATH", 0);
        join(tmp, win_dir, "TEMP");
        wsprintf(s, "SET TEMP=%s\r\n", (LPSTR)tmp);
        put(1, next(p), 0, s);
    }
}

/** @brief The two texts, to be looked at and altered. */
BOOL CALLBACK _export ReviewDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    int k;
    if (m == WM_INITDIALOG) {
        center(h);
        for (k = 0; k < 2; k++) { SendDlgItemMessage(h, IDC_OLD + k, EM_LIMITTEXT, ROOM - 1, 0); SetDlgItemText(h, IDC_OLD + k, text[k]); }
        return TRUE;
    }
    if (m == WM_COMMAND && wp == IDOK) { for (k = 0; k < 2; k++) GetDlgItemText(h, IDC_OLD + k, text[k], ROOM); EndDialog(h, IDOK); return TRUE; }
    if (m == WM_COMMAND && wp == IDCANCEL) { EndDialog(h, IDCANCEL); return TRUE; }
    lp = lp;
    return FALSE;
}

/** @brief What to do with them. */
BOOL CALLBACK _export ConfigDlg(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_INITDIALOG) { center(h); CheckRadioButton(h, IDC_CHANGE, IDC_NOCHANGE, IDC_CHANGE); return TRUE; }
    if (m == WM_COMMAND && wp == IDOK) {
        EndDialog(h, IsDlgButtonChecked(h, IDC_CHANGE) ? IDC_CHANGE : IsDlgButtonChecked(h, IDC_SAVEAS) ? IDC_SAVEAS : IDC_NOCHANGE);
        return TRUE;
    }
    if (m == WM_COMMAND && wp == IDCANCEL) { EndDialog(h, IDC_NOCHANGE); return TRUE; }
    if (m == WM_COMMAND && wp == IDC_BROWSE) { run_dialog(h, DLG_REVIEW, (FARPROC)ReviewDlg, 0); return TRUE; }
    lp = lp;
    return FALSE;
}

/** @brief Write a text. @param to the file @param keep the one that is there is renamed first: .OLD, then .000... */
static BOOL write_file(int k, const char *to, BOOL keep)
{
    char old[16];
    HFILE f;
    UINT n = lstrlen(text[k]);
    BOOL ok;
    int e = lstrlen(to) - 3, i;
    if (keep && exists(to)) {
        lstrcpy(old, to);
        lstrcpy(old + e, "OLD");
        for (i = 0; exists(old) && i < 1000; i++) wsprintf(old + e, "%03d", i);
        ok = FALSE;
        {   OFSTRUCT a;
            HFILE in = _lopen(to, OF_READ), out;
            char b[256];
            int c;
            if (in != HFILE_ERROR && (out = OpenFile(old, &a, OF_CREATE)) != HFILE_ERROR) {
                ok = TRUE;
                while ((c = _lread(in, b, sizeof b)) > 0) if (_lwrite(out, b, c) != c) ok = FALSE;
                _lclose(out);
            }
            if (in != HFILE_ERROR) _lclose(in); }
        if (!ok) return FALSE;
    }
    f = _lcreat(to, 0);
    if (f == HFILE_ERROR) return FALSE;
    ok = _lwrite(f, text[k], n) == n;
    return _lclose(f) == 0 && ok;
}

/** @brief INT 21h AX=3305h: the drive DOS came from, 1 = A: (DOS 4). */
static BYTE boot_drive(void);
#pragma aux boot_drive = "mov dl, 0" "mov ax, 3305h" "int 21h" value [dl] modify [ax];
/** @brief INT 21h AH=39h. */
static void make_dir(const char *p);
#pragma aux make_dir = "mov ah, 39h" "int 21h" parm [dx] modify [ax];

/**
 * @brief Both files.
 * @param ask show what will be done, and let the user say
 */
void dos_files(HWND h, BOOL ask)
{
    char t[160];
    int k, what = IDC_CHANGE;
    char d = (char)(boot_drive() - 1 + 'A');
    if (d < 'A' || d > 'Z') d = 'C';
    wsprintf(files[0], "%c:\\CONFIG.SYS", d);
    wsprintf(files[1], "%c:\\AUTOEXEC.BAT", d);
    if (load(0) && load(1)) {
        rules();
        if (changed[0] || changed[1]) {
            if (ask) what = run_dialog(h, DLG_CONFIG, (FARPROC)ConfigDlg, 0);
            for (k = 0; k < 2 && what != IDC_NOCHANGE; k++) {
                if (!changed[k]) continue;
                lstrcpy(t, files[k]);
                if (what == IDC_SAVEAS) lstrcpy(t + lstrlen(t) - 3, "WIN");
                if (!write_file(k, t, what == IDC_CHANGE) && what == IDC_CHANGE) {
                    lstrcpy(t + lstrlen(t) - 3, "WIN");
                    say(h, MB_ICONEXCLAMATION, write_file(k, t, FALSE) ? "Setup cannot change %s; its changes are in %s." : "Setup cannot change %s.", (LPSTR)files[k], (LPSTR)t);
                }
            }
            if (what == IDC_CHANGE) { join(t, win_dir, "TEMP"); make_dir(t); }
        }
        if (no_xms) say(h, MB_ICONINFORMATION, "%s loads no XMS driver, such as HIMEM.SYS. w16 needs one: add DEVICE= with its name.", (LPSTR)files[0]);
    }
    for (k = 0; k < 2; k++) if (gtext[k]) { GlobalUnlock(gtext[k]); GlobalFree(gtext[k]); gtext[k] = 0; }
}
