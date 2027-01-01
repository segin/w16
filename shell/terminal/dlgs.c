/**
 * @file dlgs.c
 * @brief w16 Terminal: the settings dialogs (ARCHITECTURE.md 15.38). Each
 * works on the settings as a file holds them; what OK changes is in trm[].
 */
#include "terminal.h"

static TBYTE old[TRM_SIZE];             /* to see whether anything changed */

/** @brief The button of a group that is on. @param def when none is */
static int radio(HWND dlg, int a, int b, int def)
{
    for (; a <= b; a++)
        if (GetDlgItem(dlg, a) && IsDlgButtonChecked(dlg, a))
            return a;
    return def;
}

/** @brief A number between lo and hi. */
static int number(HWND dlg, int id, int lo, int hi)
{
    BOOL ok;
    UINT v = GetDlgItemInt(dlg, id, &ok, FALSE);
    return !ok || v < (UINT)lo ? lo : v > (UINT)hi ? hi : (int)v;
}

static void text_to(HWND dlg, int id, int at, int size)
{
    SendDlgItemMessage(dlg, id, EM_LIMITTEXT, size - 1, 0);
    SetDlgItemText(dlg, id, (LPSTR)trm + at);
}

static void text_from(HWND dlg, int id, int at, int size)
{
    char s[80];
    GetDlgItemText(dlg, id, s, size);
    trm_text(trm, at, s, size);
}

/** @brief OK or Cancel, for the simple ones. @return 1: OK */
static BOOL ending(HWND dlg, UINT msg, WPARAM wp)
{
    if (msg != WM_COMMAND || wp != IDOK && wp != IDCANCEL)
        return FALSE;
    EndDialog(dlg, wp);
    return wp == IDOK;
}

BOOL FAR PASCAL __export PhoneDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    char s[PHONE_LEN + 1];
    (void)lp;
    if (msg == WM_INITDIALOG) {
        center(dlg);
        SendDlgItemMessage(dlg, 11, EM_LIMITTEXT, PHONE_LEN, 0);
        SetDlgItemText(dlg, 11, trm_phone(trm, s));
        SetDlgItemInt(dlg, 13, trm[T_TIMEOUT], FALSE);
        CheckDlgButton(dlg, 12, trm[T_REDIAL]);
        CheckDlgButton(dlg, 14, trm[T_SIGNAL]);
        return TRUE;
    }
    if (ending(dlg, msg, wp)) {
        GetDlgItemText(dlg, 11, s, sizeof s);
        trm_set_phone(trm, s);
        trm[T_TIMEOUT] = (TBYTE)number(dlg, 13, 30, 255);
        trm[T_REDIAL] = (TBYTE)IsDlgButtonChecked(dlg, 12);
        trm[T_SIGNAL] = (TBYTE)IsDlgButtonChecked(dlg, 14);
    }
    return msg == WM_COMMAND;
}

BOOL FAR PASCAL __export EmulDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg == WM_INITDIALOG) {
        center(dlg);
        CheckDlgButton(dlg, trm[T_EMUL], 1);
        SetFocus(GetDlgItem(dlg, trm[T_EMUL]));
        return FALSE;
    }
    if (ending(dlg, msg, wp))
        trm[T_EMUL] = (TBYTE)radio(dlg, 11, 14, EM_VT100);
    return msg == WM_COMMAND;
}

BOOL FAR PASCAL __export BinaryDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg == WM_INITDIALOG) {
        center(dlg);
        CheckDlgButton(dlg, trm[T_BINARY], 1);
        SetFocus(GetDlgItem(dlg, trm[T_BINARY]));
        return FALSE;
    }
    if (ending(dlg, msg, wp))
        trm[T_BINARY] = (TBYTE)radio(dlg, 12, 13, PX_XMODEM);
    return msg == WM_COMMAND;
}

/* ---- Terminal Preferences ---- */

/** @brief A font of fixed pitch for the list; or a size of one. */
int FAR PASCAL __export FontProc(const LOGFONT FAR *lf, const TEXTMETRIC FAR *tm, int type, LPARAM lp)
{
    HWND list = (HWND)LOWORD(lp);
    char s[8];
    int h;
    (void)type;
    if (HIWORD(lp)) {                   /* the sizes of one */
        if (type & TRUETYPE_FONTTYPE) {
            static const int usual[] = { 8, 10, 12, 14, 15, 18, 20, 24 };
            for (h = 0; h < 8; h++) {
                wsprintf(s, "%d", usual[h]);
                SendMessage(list, LB_ADDSTRING, 0, (LPARAM)(LPSTR)s);
            }
            return 0;
        }
        wsprintf(s, "%d", tm->tmHeight);
        if (SendMessage(list, LB_FINDSTRING, (WPARAM)-1, (LPARAM)(LPSTR)s) == LB_ERR)
            SendMessage(list, LB_ADDSTRING, 0, (LPARAM)(LPSTR)s);
        return 1;
    }
    if ((lf->lfPitchAndFamily & 3) == FIXED_PITCH && lf->lfCharSet != OEM_CHARSET)
        SendMessage(list, LB_ADDSTRING, 0, (LPARAM)lf->lfFaceName);
    return 1;
}

static void sizes(HWND dlg)
{
    char face[LF_FACESIZE], s[8];
    HDC hdc = GetDC(dlg);
    FARPROC p = MakeProcInstance((FARPROC)FontProc, hinst);
    int i = (int)SendDlgItemMessage(dlg, 51, LB_GETCURSEL, 0, 0);
    SendDlgItemMessage(dlg, 52, LB_RESETCONTENT, 0, 0);
    if (i != LB_ERR) {
        SendDlgItemMessage(dlg, 51, LB_GETTEXT, i, (LPARAM)(LPSTR)face);
        EnumFonts(hdc, face, (FONTENUMPROC)p, (LPSTR)MAKELPARAM(GetDlgItem(dlg, 52), 1));
        wsprintf(s, "%d", !lstrcmpi(face, (LPSTR)trm + T_FONT) ? cyChar : 0);
        if (SendDlgItemMessage(dlg, 52, LB_SELECTSTRING, (WPARAM)-1, (LPARAM)(LPSTR)s) == LB_ERR)
            SendDlgItemMessage(dlg, 52, LB_SETCURSEL, 0, 0);
    }
    FreeProcInstance(p);
    ReleaseDC(dlg, hdc);
}

BOOL FAR PASCAL __export PrefsDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    static const char *const sets[] = { "None", "United Kingdom", "Denmark/Norway", "Finland", "France", "French Canadian",
        "Germany", "Italy", "Spain", "Sweden", "Switzerland" };
    static const int boxes[][2] = { { 11, T_WRAP }, { 12, T_ECHO }, { 13, T_SOUND }, { 21, T_CRIN }, { 22, T_CROUT },
        { 48, T_BLINK }, { 95, T_WINKEYS } };
    FARPROC p;
    HDC hdc;
    char s[LF_FACESIZE];
    int i;
    UINT n;
    switch (msg) {
    case WM_INITDIALOG:
        center(dlg);
        for (i = 0; i < 7; i++)
            CheckDlgButton(dlg, boxes[i][0], trm[boxes[i][1]]);
        CheckDlgButton(dlg, 93, !trm[T_NOSCROLL]);
        CheckDlgButton(dlg, 94, (trm[T_TERM] & 0x40) != 0);
        CheckDlgButton(dlg, trm[T_COLUMNS], 1);         /* (the buttons' numbers are the file's) */
        CheckDlgButton(dlg, trm[T_CURSOR], 1);
        SetDlgItemInt(dlg, 92, trm_word(trm, T_BUFFER), FALSE);
        for (i = 0; i <= 10; i++)
            SendDlgItemMessage(dlg, 91, LB_ADDSTRING, 0, (LPARAM)(LPSTR)sets[i]);
        SendDlgItemMessage(dlg, 91, LB_SETCURSEL, trm_word(trm, T_COUNTRY), 0);
        hdc = GetDC(dlg);
        p = MakeProcInstance((FARPROC)FontProc, hinst);
        EnumFonts(hdc, NULL, (FONTENUMPROC)p, (LPSTR)MAKELPARAM(GetDlgItem(dlg, 51), 0));
        FreeProcInstance(p);
        ReleaseDC(dlg, hdc);
        if (SendDlgItemMessage(dlg, 51, LB_SELECTSTRING, (WPARAM)-1, (LPARAM)((LPSTR)trm + T_FONT)) == LB_ERR)
            SendDlgItemMessage(dlg, 51, LB_SETCURSEL, 0, 0);
        sizes(dlg);
        return TRUE;
    case WM_COMMAND:
        if (wp == 51 && HIWORD(lp) == LBN_SELCHANGE)
            sizes(dlg);
        if (!ending(dlg, msg, wp))
            return TRUE;
        for (i = 0; i < 7; i++)
            trm[boxes[i][1]] = (TBYTE)IsDlgButtonChecked(dlg, boxes[i][0]);
        trm[T_NOSCROLL] = (TBYTE)!IsDlgButtonChecked(dlg, 93);
        trm[T_TERM] = (TBYTE)(trm[T_TERM] & ~0x40 | (IsDlgButtonChecked(dlg, 94) ? 0x40 : 0));
        trm[T_COLUMNS] = (TBYTE)radio(dlg, 31, 32, 31);
        trm[T_CURSOR] = (TBYTE)radio(dlg, 41, 42, 41);
        trm_put(trm, T_BUFFER, number(dlg, 92, EM_MINLINES, EM_MAXLINES));
        i = (int)SendDlgItemMessage(dlg, 91, LB_GETCURSEL, 0, 0);
        trm_put(trm, T_COUNTRY, i == LB_ERR ? 0 : i);
        i = (int)SendDlgItemMessage(dlg, 51, LB_GETCURSEL, 0, 0);
        if (i != LB_ERR) {
            SendDlgItemMessage(dlg, 51, LB_GETTEXT, i, (LPARAM)(LPSTR)s);
            if (lstrcmpi(s, (LPSTR)trm + T_FONT) || lstrcmpi(s, "Fixedsys")) {
                trm_text(trm, T_FONT, s, 32);
                i = (int)SendDlgItemMessage(dlg, 52, LB_GETCURSEL, 0, 0);
                if (i != LB_ERR) {
                    SendDlgItemMessage(dlg, 52, LB_GETTEXT, i, (LPARAM)(LPSTR)s);
                    for (i = 0, n = 0; s[i]; i++)
                        n = n * 10 + s[i] - '0';
                    trm_put(trm, T_FONTSIZE, n);
                }
            }
        }
        return TRUE;
    }
    return FALSE;
}

/* ---- Function Keys ---- */

static TBYTE keyset[32 * (TITLE_LEN + COMMAND_LEN)];    /* as they are in the dialog */
static int shown;                       /* the level shown */

static void key_texts(HWND dlg, BOOL show)
{
    int i;
    for (i = 0; i < 8; i++) {
        char *t = (char *)keyset + (8 * shown + i) * (TITLE_LEN + COMMAND_LEN), *c = t + TITLE_LEN;
        if (show) {
            SetDlgItemText(dlg, 11 + i, t);
            SetDlgItemText(dlg, 21 + i, c);
        } else {
            GetDlgItemText(dlg, 11 + i, t, TITLE_LEN);
            GetDlgItemText(dlg, 21 + i, c, COMMAND_LEN);
        }
    }
}

BOOL FAR PASCAL __export KeysDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    int i;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        center(dlg);
        for (i = 0; i < 32; i++) {
            char *t = (char *)keyset + i * (TITLE_LEN + COMMAND_LEN);
            lstrcpy(t, (LPSTR)trm + T_TITLES + TITLE_LEN * i);
            lstrcpy(t + TITLE_LEN, (LPSTR)trm + T_COMMANDS + COMMAND_LEN * i);
        }
        for (i = 0; i < 8; i++) {
            SendDlgItemMessage(dlg, 11 + i, EM_LIMITTEXT, TITLE_LEN - 1, 0);
            SendDlgItemMessage(dlg, 21 + i, EM_LIMITTEXT, COMMAND_LEN - 1, 0);
        }
        shown = level;
        CheckDlgButton(dlg, 31 + shown, 1);
        CheckDlgButton(dlg, 91, (trm[T_TERM] & 0x80) != 0);
        key_texts(dlg, TRUE);
        return TRUE;
    case WM_COMMAND:
        if (wp >= 31 && wp <= 34 && (int)wp - 31 != shown) {
            key_texts(dlg, FALSE);
            shown = (int)wp - 31;
            key_texts(dlg, TRUE);
        }
        if (!ending(dlg, msg, wp))
            return TRUE;
        key_texts(dlg, FALSE);
        for (i = 0; i < 32; i++) {
            char *t = (char *)keyset + i * (TITLE_LEN + COMMAND_LEN);
            if (lstrcmp(t, (LPSTR)trm + T_TITLES + TITLE_LEN * i) || lstrcmp(t + TITLE_LEN, (LPSTR)trm + T_COMMANDS + COMMAND_LEN * i))
                trm_set_key(trm, i / 8, i % 8, t, t + TITLE_LEN);
        }
        trm[T_TERM] = (TBYTE)(trm[T_TERM] & 0x7F | (IsDlgButtonChecked(dlg, 91) ? 0x80 : 0));
        level = shown;
        return TRUE;
    }
    return FALSE;
}

/* ---- Text Transfers ---- */

/** @brief The part of the dialog that goes with the kind of flow control. */
static void text_part(HWND dlg, int kind)
{
    static const BYTE ids[3][7] = { { 16, 0 }, { 20, 21, 22, 23, 24, 0 }, { 30, 31, 32, 33, 34, 35, 0 } };
    int k, i;
    for (k = 0; k < 3; k++)
        for (i = 0; ids[k][i]; i++)
            ShowWindow(GetDlgItem(dlg, ids[k][i]), k == kind ? SW_SHOW : SW_HIDE);
    for (i = 0; i < 3; i++)             /* what Communications says */
        ShowWindow(GetDlgItem(dlg, 17 + i), !kind && trm[T_FLOW] == 0x33 + i ? SW_SHOW : SW_HIDE);
}

/** @brief A box can be used when the button beside it is on. */
static void text_boxes(HWND dlg)
{
    EnableWindow(GetDlgItem(dlg, 23), IsDlgButtonChecked(dlg, 21));
    EnableWindow(GetDlgItem(dlg, 33), IsDlgButtonChecked(dlg, 31));
    EnableWindow(GetDlgItem(dlg, 35), IsDlgButtonChecked(dlg, 32));
    EnableWindow(GetDlgItem(dlg, 42), IsDlgButtonChecked(dlg, 41));
}

BOOL FAR PASCAL __export TextDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        center(dlg);
        CheckDlgButton(dlg, trm[T_TEXTFLOW], 1);
        CheckDlgButton(dlg, trm[T_CHARMODE], 1);
        CheckDlgButton(dlg, trm[T_LINEMODE], 1);
        SetDlgItemInt(dlg, 23, trm[T_CHARDELAY], FALSE);
        SetDlgItemInt(dlg, 33, trm[T_LINEDELAY], FALSE);
        text_to(dlg, 35, T_PROMPT, 24);
        CheckDlgButton(dlg, 41, trm[T_WORDWRAP]);
        SetDlgItemInt(dlg, 42, trm[T_WRAPCOL], FALSE);
        text_boxes(dlg);
        text_part(dlg, trm[T_TEXTFLOW] - 11);
        SetFocus(GetDlgItem(dlg, trm[T_TEXTFLOW]));
        return FALSE;
    case WM_COMMAND:
        if (wp >= 11 && wp <= 13)
            text_part(dlg, (int)wp - 11);
        if (wp >= 21)
            text_boxes(dlg);
        if (!ending(dlg, msg, wp))
            return TRUE;
        trm[T_TEXTFLOW] = (TBYTE)radio(dlg, 11, 13, 11);
        trm[T_CHARMODE] = (TBYTE)radio(dlg, 21, 22, 21);
        trm[T_LINEMODE] = (TBYTE)radio(dlg, 31, 32, 31);
        trm[T_CHARDELAY] = (TBYTE)number(dlg, 23, 0, 255);
        trm[T_LINEDELAY] = (TBYTE)number(dlg, 33, 0, 255);
        text_from(dlg, 35, T_PROMPT, 24);
        trm[T_WORDWRAP] = (TBYTE)IsDlgButtonChecked(dlg, 41);
        trm[T_WRAPCOL] = (TBYTE)number(dlg, 42, 0, 255);
        return TRUE;
    }
    return FALSE;
}

/* ---- Communications, and the first start's question ---- */

static const unsigned bauds[] = { 110, 300, 600, 1200, 2400, 4800, 9600, 19200 };

static void ports(HWND list)
{
    char s[8];
    int i;
    SendMessage(list, LB_INSERTSTRING, (WPARAM)-1, (LPARAM)(LPSTR)"None");    /* (not sorted) */
    for (i = 1; i <= 4; i++) {
        wsprintf(s, "COM%d:", i);
        SendMessage(list, LB_INSERTSTRING, (WPARAM)-1, (LPARAM)(LPSTR)s);
    }
    SendMessage(list, LB_SETCURSEL, trm[T_CONNECT] ? trm[T_PORT] : 0, 0);
}

/** @brief The port chosen. */
static void port_from(HWND list)
{
    int i = (int)SendMessage(list, LB_GETCURSEL, 0, 0);
    trm[T_CONNECT] = (TBYTE)(i > 0);
    if (i > 0)
        trm[T_PORT] = (TBYTE)i;
}

/** @brief Five bits go with 1 and 1.5 stop bits, more with 1 and 2: the driver
 * takes nothing else. */
static void comm_fits(HWND dlg)
{
    BOOL five = IsDlgButtonChecked(dlg, 22);
    EnableWindow(GetDlgItem(dlg, 32), five);
    EnableWindow(GetDlgItem(dlg, 33), !five);
    if (IsDlgButtonChecked(dlg, five ? 33 : 32))
        CheckRadioButton(dlg, 31, 33, five ? 32 : 31);
}

BOOL FAR PASCAL __export CommDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    int i;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        center(dlg);
        for (i = 0; i < 7 && bauds[i] != trm_word(trm, T_BAUD); i++)
            ;
        CheckDlgButton(dlg, 11 + i, 1);
        CheckDlgButton(dlg, trm[T_DATABITS], 1);
        CheckDlgButton(dlg, trm[T_STOPBITS], 1);
        CheckDlgButton(dlg, trm[T_PARITY], 1);
        CheckDlgButton(dlg, trm[T_FLOW], 1);
        CheckDlgButton(dlg, 91, trm[T_COMM] & 1);
        CheckDlgButton(dlg, 92, (trm[T_COMM] & 2) != 0);
        ports(GetDlgItem(dlg, 61));
        comm_fits(dlg);
        SetFocus(GetDlgItem(dlg, 11 + i));
        return FALSE;
    case WM_COMMAND:
        if (wp >= 22 && wp <= 25)
            comm_fits(dlg);
        if (!ending(dlg, msg, wp))
            return TRUE;
        trm_put(trm, T_BAUD, bauds[radio(dlg, 11, 18, 14) - 11]);
        trm[T_DATABITS] = (TBYTE)radio(dlg, 22, 25, 25);
        trm[T_STOPBITS] = (TBYTE)radio(dlg, 31, 33, 31);
        trm[T_PARITY] = (TBYTE)radio(dlg, 41, 45, 41);
        trm[T_FLOW] = (TBYTE)radio(dlg, 51, 53, 51);
        trm[T_COMM] = (TBYTE)((IsDlgButtonChecked(dlg, 91) ? 1 : 0) | (IsDlgButtonChecked(dlg, 92) ? 2 : 0));
        port_from(GetDlgItem(dlg, 61));
        trm[T_CHOSEN] = 0xFF;
        return TRUE;
    }
    return FALSE;
}

BOOL FAR PASCAL __export PortDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg == WM_INITDIALOG) {
        center(dlg);
        ports(GetDlgItem(dlg, 61));
        return TRUE;
    }
    if (msg == WM_COMMAND && (wp == IDOK || wp == IDCANCEL || wp == 61 && HIWORD(lp) == LBN_DBLCLK)) {
        port_from(GetDlgItem(dlg, 61));
        EndDialog(dlg, IDOK);
    }
    return msg == WM_COMMAND;
}

/** @brief The first start: which port? */
BOOL port_dialog(void)
{
    return run_dialog(IDD_PORT, (FARPROC)PortDlg) == IDOK;
}

/* ---- Modem Commands ---- */

/* the boxes and the texts they show */
static const BYTE modem_ids[][2] = { { 10, M_DIAL }, { 11, M_DIAL + 1 }, { 12, M_HANGUP }, { 13, M_HANGUP + 1 },
    { 14, M_BINTX }, { 15, M_BINTX + 1 }, { 16, M_BINRX }, { 17, M_BINRX + 1 }, { 21, M_ORIGINATE } };

BOOL FAR PASCAL __export ModemDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    int i;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        center(dlg);
        CheckDlgButton(dlg, trm[T_MODEMKIND], 1);
        for (i = 0; i < 9; i++)
            text_to(dlg, modem_ids[i][0], T_MODEM + 32 * modem_ids[i][1], 32);
        return TRUE;
    case WM_COMMAND:
        if (wp >= 41 && wp <= 44) {     /* the usual ones of that kind */
            trm_modem(trm, (int)wp);
            for (i = 0; i < 9; i++)
                text_to(dlg, modem_ids[i][0], T_MODEM + 32 * modem_ids[i][1], 32);
        }
        if (wp == IDCANCEL)
            hmemcpy(trm + T_MODEMKIND, old + T_MODEMKIND, 1 + 32 * M_COUNT);
        if (!ending(dlg, msg, wp))
            return TRUE;
        for (i = 0; i < 9; i++)
            text_from(dlg, modem_ids[i][0], T_MODEM + 32 * modem_ids[i][1], 32);
        return TRUE;
    }
    return FALSE;
}

/** @brief One of the Settings menu's dialogs. @return TRUE: something is
 * another now */
BOOL settings_dialog(int id)
{
    static const struct { int id; FARPROC proc; } dlgs[] = { { IDD_PHONE, (FARPROC)PhoneDlg }, { IDD_EMUL, (FARPROC)EmulDlg },
        { IDD_PREFS, (FARPROC)PrefsDlg }, { IDD_KEYS, (FARPROC)KeysDlg }, { IDD_TEXT, (FARPROC)TextDlg },
        { IDD_BINARY, (FARPROC)BinaryDlg }, { IDD_COMM, (FARPROC)CommDlg }, { IDD_MODEM, (FARPROC)ModemDlg } };
    hmemcpy(old, trm, TRM_SIZE);
    id -= IDM_PHONE;
    if (run_dialog(dlgs[id].id, dlgs[id].proc) != IDOK || !mem_differ(old, trm, TRM_SIZE))
        return FALSE;
    dirty = TRUE;
    return TRUE;
}
