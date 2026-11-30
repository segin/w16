/*
 * find.c - w16 Notepad: Find and Find Next.
 *
 * Observed on Windows 3.1: Search > Find is COMMDLG's modeless Find
 * dialog, "Match Whole Word Only" and Help hidden, Down chosen, the text
 * box empty at first (later, the last text). Find Next selects the next
 * match after the selection (Up: before it); none: "Cannot find "%%""
 * with the information icon. The dialog stays up.
 */
#include "notepad.h"
#include <commdlg.h>

UINT g_findmsg;
HWND g_finddlg;
static char what[128];                  /* the text to find */
static BOOL down = TRUE, match_case;

static FINDREPLACE fr;

/* Each character as Find compares it: AnsiLower's (USER's language
   driver: accented letters too) unless Match Case is on, then itself.
   Made once a search, AnsiLower called once a character code, not twice
   for every character of the text (Notepad audit 2, P1: about 100000
   far calls for a search through 50K on an 80286). */
static BYTE fold[256];

static void make_fold(void)
{
    int c;
    fold[0] = 0;                        /* (a NULL pointer to AnsiLower) */
    for (c = 1; c < 256; c++)
        fold[c] = match_case ? (BYTE)c : (BYTE)(DWORD)AnsiLower((LPSTR)(DWORD)(BYTE)c);
}

/* the n characters at t match w (folded) */
static BOOL same_at(const BYTE FAR *t, const BYTE *w, WORD n)
{
    for (; n; t++, w++, n--)
        if (fold[*t] != *w)
            return FALSE;
    return TRUE;
}

/* Search from the selection; select the match or say there is none.
   The text is searched in the control's block (edit_lock), not a copy
   (P3: 64K copied for every Find Next). */
static void search(HWND owner)
{
    WORD len, n = s_len(what), i;
    DWORD sel = SendMessage(g_edit, EM_GETSEL, 0, 0);
    const BYTE FAR *text;
    BYTE w[sizeof what], w0;
    BOOL found = FALSE;
    if (!n)
        return;
    make_fold();
    for (i = 0; i < n; i++)
        w[i] = fold[(BYTE)what[i]];
    w0 = w[0];
    text = (const BYTE FAR *)edit_lock(&len);
    if (!text) {
        /* a control with no block: nothing to find */
        msg_box(owner, IDS_CANTFIND, what, MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (down) {
        /* n <= len - i, not i + n <= len: that wraps past 64K near the
           end of a big text (audit H1) */
        for (i = HIWORD(sel); i <= len && n <= len - i; i++)
            if (fold[text[i]] == w0 && same_at(text + i + 1, w + 1, n - 1)) {
                found = TRUE;
                break;
            }
    } else if (LOWORD(sel) >= n && LOWORD(sel) <= len) {
        for (i = LOWORD(sel) - n + 1; i-- > 0;)
            if (fold[text[i]] == w0 && same_at(text + i + 1, w + 1, n - 1)) {
                found = TRUE;
                break;
            }
    }
    edit_unlock();
    if (found) {
        SendMessage(g_edit, EM_SETSEL, 0, MAKELONG(i, i + n));
        sync_scroll();
    } else {
        msg_box(owner, IDS_CANTFIND, what, MB_OK | MB_ICONINFORMATION);
    }
}

void find_dialog(void)
{
    BYTE FAR *z = (BYTE FAR *)&fr;
    unsigned i;
    if (g_finddlg) {
        SetFocus(g_finddlg);
        return;
    }
    for (i = 0; i < sizeof fr; i++)
        z[i] = 0;
    fr.lStructSize = sizeof fr;
    fr.hwndOwner = g_main;
    fr.hInstance = g_hinst;
    fr.Flags = FR_HIDEWHOLEWORD | (down ? FR_DOWN : 0) | (match_case ? FR_MATCHCASE : 0);
    fr.lpstrFindWhat = what;
    fr.wFindWhatLen = sizeof what;
    g_finddlg = FindText(&fr);
}

LRESULT find_message(LPARAM lp)
{
    FINDREPLACE FAR *f = (FINDREPLACE FAR *)lp;
    if (f->Flags & FR_DIALOGTERM) {
        g_finddlg = NULL;
        return 0;
    }
    down = (f->Flags & FR_DOWN) != 0;
    match_case = (f->Flags & FR_MATCHCASE) != 0;
    if (f->Flags & FR_FINDNEXT)
        search(g_finddlg ? g_finddlg : g_main);
    return 0;
}


/* F3: the last search again; nothing searched for yet, the Find dialog
   (UNVERIFIED: what the original does then) */
void find_next(void)
{
    if (!what[0]) {
        find_dialog();
        return;
    }
    search(g_finddlg ? g_finddlg : g_main);
}

