/**
 * @file dlgs.c
 * @brief w16 Calendar: its dialog boxes (the specification's 8).
 *
 * Show Date (a date; the parser's errors each with its message), Alarm
 * Controls (early ring 0-10 minutes, sound), Special Time (a time off the
 * interval, inserted or deleted; AM/PM in 12-hour mode), Day Settings
 * (interval, hour format, starting time), Mark (the five markings), Remove
 * (a range of dates), and the alarm reminder ("Please remember...").
 */
#include "calendar.h"

/** @brief A modal dialog of ours. */
int DoDialog(int id, FARPROC proc)
{
    FARPROC p = MakeProcInstance(proc, vhInst);
    int r = DialogBox(vhInst, MAKEINTRESOURCE(id), vhwndMain, (DLGPROC)p);
    FreeProcInstance(p);
    return r;
}

/** @brief A parse error's message (-1, -2, -3), the control selected. */
static void DateError(HWND h, int ctl, int err)
{
    char fmt[20];
    FmtShortDate(0, fmt);
    MsgBox(h, err == -3 ? IDS_DATERANGE : err == -2 ? IDS_DAYMONTH : IDS_DATEFMT, MB_OK | MB_ICONEXCLAMATION,
           vintl.iDate == 1 ? "dd/mm/yy" : vintl.iDate == 2 ? "yy/mm/dd" : "mm/dd/yy");
    SendDlgItemMessage(h, ctl, EM_SETSEL, 0, MAKELPARAM(0, 32767));
    SetFocus(GetDlgItem(h, ctl));
}

/* ---- Show Date ---- */

BOOL CALLBACK __export FnDate(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char t[16];
    WORD dt;
    int e;
    (void)l;
    switch (m) {
    case WM_INITDIALOG:
        SendDlgItemMessage(h, IDD_TO, EM_LIMITTEXT, 10, 0);
        return TRUE;
    case WM_COMMAND:
        if (w == IDOK) {
            GetDlgItemText(h, IDD_TO, t, sizeof t);
            if ((e = ParseDate(t, &dt)) != 0) {
                DateError(h, IDD_TO, e);
                return TRUE;
            }
            EndDialog(h, 1);
            SelectDate(dt);
        } else if (w == IDCANCEL)
            EndDialog(h, 0);
        return TRUE;
    }
    return FALSE;
}

void CmdShowDate(void)
{
    DoDialog(DLG_DATE, (FARPROC)FnDate);
}

/* ---- Alarm Controls ---- */

BOOL CALLBACK __export FnControls(HWND h, UINT m, WPARAM w, LPARAM l)
{
    BOOL ok;
    UINT v;
    (void)l;
    switch (m) {
    case WM_INITDIALOG:
        SetDlgItemInt(h, IDD_EARLY, vhdr.cMinEarlyRing, FALSE);
        SendDlgItemMessage(h, IDD_EARLY, EM_LIMITTEXT, 2, 0);
        CheckDlgButton(h, IDD_SOUND, vhdr.fSound);
        return TRUE;
    case WM_COMMAND:
        if (w == IDOK) {
            v = GetDlgItemInt(h, IDD_EARLY, &ok, FALSE);
            if (!ok || v > 10) {
                MsgBox(h, IDS_EARLY, MB_OK | MB_ICONEXCLAMATION, NULL);
                SendDlgItemMessage(h, IDD_EARLY, EM_SETSEL, 0, MAKELPARAM(0, 32767));
                SetFocus(GetDlgItem(h, IDD_EARLY));
                return TRUE;
            }
            vhdr.cMinEarlyRing = v;
            vhdr.fSound = IsDlgButtonChecked(h, IDD_SOUND) ? 1 : 0;
            EndDialog(h, 1);
        } else if (w == IDCANCEL)
            EndDialog(h, 0);
        else if (w == IDD_SOUND)
            /* (a plain check box, as Windows 3.1's: checked here) */
            CheckDlgButton(h, IDD_SOUND, !IsDlgButtonChecked(h, IDD_SOUND));
        return TRUE;
    }
    return FALSE;
}

void CmdAlarmControls(void)
{
    if (DoDialog(DLG_CONTROLS, (FARPROC)FnControls)) {
        MarkDirty();
        FindNextAlarm(&vftCur);
        CheckAlarms();
    }
}

/* ---- Special Time ---- */

BOOL CALLBACK __export FnSpecial(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char t[20];
    WORD tm;
    int e;
    switch (m) {
    case WM_INITDIALOG: {
        WORD cur = DayCurTm();
        SendDlgItemMessage(h, IDD_STIME, EM_LIMITTEXT, 10, 0);
        if (cur != TMNIL && cur % vhdr.cMinInterval) {
            FmtTime(cur, t, FALSE);
            SetDlgItemText(h, IDD_STIME, t);
        }
        CheckRadioButton(h, IDD_AM, IDD_PM, cur != TMNIL && cur >= 720 ? IDD_PM : IDD_AM);
        EnableWindow(GetDlgItem(h, IDD_AM), !vfHour24);
        EnableWindow(GetDlgItem(h, IDD_PM), !vfHour24);
        EnableWindow(GetDlgItem(h, IDD_INSERT), GetWindowTextLength(GetDlgItem(h, IDD_STIME)) > 0);
        EnableWindow(GetDlgItem(h, IDD_DELETE), GetWindowTextLength(GetDlgItem(h, IDD_STIME)) > 0);
        return TRUE;
    }
    case WM_COMMAND:
        /* (plain radio buttons, as Windows 3.1's: checked here) */
        if (w == IDD_AM || w == IDD_PM) {
            CheckRadioButton(h, IDD_AM, IDD_PM, w);
            return TRUE;
        }
        if (w == IDD_STIME && HIWORD(l) == EN_CHANGE) {
            BOOL any = GetWindowTextLength(GetDlgItem(h, IDD_STIME)) > 0;
            EnableWindow(GetDlgItem(h, IDD_INSERT), any);
            EnableWindow(GetDlgItem(h, IDD_DELETE), any);
            return TRUE;
        }
        if (w == IDD_INSERT || w == IDD_DELETE) {
            GetDlgItemText(h, IDD_STIME, t, sizeof t);
            if ((e = ParseTime(t, &tm)) != 0) {
                MsgBox(h, IDS_BADTIME, MB_OK | MB_ICONEXCLAMATION, NULL);
                SetFocus(GetDlgItem(h, IDD_STIME));
                return TRUE;
            }
            /* (12-hour mode: the AM or PM button's half of the day) */
            if (!vfHour24) {
                BOOL pm = IsDlgButtonChecked(h, IDD_PM);
                if (pm && tm < 720)
                    tm += 720;
                else if (!pm && tm >= 720)
                    tm -= 720;
            }
            if (!(tm % vhdr.cMinInterval)) {
                MsgBox(h, IDS_NOTSPECIAL, MB_OK | MB_ICONEXCLAMATION, NULL);
                return TRUE;
            }
            if (w == IDD_INSERT) {
                if (GetDr(vdtSel, FALSE) && QrFind(GetDr(vdtSel, FALSE), tm)) {
                    MsgBox(h, IDS_DUPTIME, MB_OK | MB_ICONEXCLAMATION, NULL);
                    return TRUE;
                }
                if (!QrSet(vdtSel, tm, "", QR_SPECIAL)) {
                    MsgBox(h, IDS_NOMORE, MB_OK | MB_ICONEXCLAMATION, NULL);
                    return TRUE;
                }
            } else if (!QrDelete(vdtSel, tm)) {
                MsgBox(h, IDS_NOSUCHTIME, MB_OK | MB_ICONEXCLAMATION, NULL);
                return TRUE;
            }
            EndDialog(h, 1);
            FindNextAlarm(&vftCur);
            DayGoto(tm);
            return TRUE;
        }
        if (w == IDCANCEL)
            EndDialog(h, 0);
        return TRUE;
    }
    return FALSE;
}

void CmdSpecialTime(void)
{
    DayCommit();
    DoDialog(DLG_SPECIAL, (FARPROC)FnSpecial);
}

/* ---- Day Settings ---- */

BOOL CALLBACK __export FnDaySettings(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char t[20];
    WORD tm;
    BOOL h24;
    (void)l;
    switch (m) {
    case WM_INITDIALOG:
        CheckRadioButton(h, IDD_I15, IDD_I60, IDD_I15 + vhdr.mdInterval);
        CheckRadioButton(h, IDD_H12, IDD_H24, vfHour24 ? IDD_H24 : IDD_H12);
        FmtTime(vhdr.tmStart, t, TRUE);
        SetDlgItemText(h, IDD_START, t);
        SendDlgItemMessage(h, IDD_START, EM_LIMITTEXT, 10, 0);
        return TRUE;
    case WM_COMMAND:
        /* (plain radio buttons, as Windows 3.1's: checked here) */
        if (w >= IDD_I15 && w <= IDD_I60) {
            CheckRadioButton(h, IDD_I15, IDD_I60, w);
            return TRUE;
        }
        if (w == IDD_H12 || w == IDD_H24) {
            CheckRadioButton(h, IDD_H12, IDD_H24, w);
            return TRUE;
        }
        if (w == IDOK) {
            /* (the starting time read in the hour format chosen) */
            BOOL old = vfHour24;
            h24 = IsDlgButtonChecked(h, IDD_H24) != 0;
            vfHour24 = h24;
            GetDlgItemText(h, IDD_START, t, sizeof t);
            if (ParseTime(t, &tm)) {
                vfHour24 = old;
                MsgBox(h, IDS_BADTIME, MB_OK | MB_ICONEXCLAMATION, NULL);
                SetFocus(GetDlgItem(h, IDD_START));
                return TRUE;
            }
            vhdr.mdInterval = IsDlgButtonChecked(h, IDD_I15) ? 0 : IsDlgButtonChecked(h, IDD_I30) ? 1 : 2;
            vhdr.cMinInterval = vhdr.mdInterval == 0 ? 15 : vhdr.mdInterval == 1 ? 30 : 60;
            vhdr.fHour24 = h24;
            vhdr.tmStart = tm;
            EndDialog(h, 1);
        } else if (w == IDCANCEL)
            EndDialog(h, 0);
        return TRUE;
    }
    return FALSE;
}

void CmdDaySettings(void)
{
    if (vfDayView)
        DayCommit();
    if (DoDialog(DLG_DAYSET, (FARPROC)FnDaySettings)) {
        MarkDirty();
        UpdateHeader();
        if (vfDayView)
            DayGoto(vhdr.tmStart);
    }
}

/* ---- Mark ---- */

BOOL CALLBACK __export FnMark(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int i;
    (void)l;
    switch (m) {
    case WM_INITDIALOG: {
        DD *d = GetDd(vdtSel);
        for (i = 0; i < 5; i++)
            CheckDlgButton(h, IDD_MARK1 + i, d && (d->tdd & (MARK_BOX << i)) ? 1 : 0);
        return TRUE;
    }
    case WM_COMMAND:
        if (w == IDOK) {
            WORD tdd = 0;
            DD *d;
            for (i = 0; i < 5; i++)
                if (IsDlgButtonChecked(h, IDD_MARK1 + i))
                    tdd |= MARK_BOX << i;
            d = tdd ? MakeDd(vdtSel) : GetDd(vdtSel);
            if (d) {
                d->tdd = tdd;
                PruneDd(vdtSel);
            }
            MarkDirty();
            EndDialog(h, 1);
        } else if (w == IDCANCEL)
            EndDialog(h, 0);
        return TRUE;
    }
    return FALSE;
}

void CmdMark(void)
{
    if (DoDialog(DLG_MARK, (FARPROC)FnMark) && !vfDayView) {
        MonthBuild();
        InvalidateRect(vhwndDisplay, NULL, TRUE);
    }
}

/* ---- Remove (and the date range Print shares) ---- */

/**
 * @brief From and To read (To empty: From alone); FALSE with the message.
 */
BOOL GetRange(HWND h, WORD *from, WORD *to)
{
    char a[16], b[16];
    GetDlgItemText(h, IDD_FROM, a, sizeof a);
    GetDlgItemText(h, IDD_TO, b, sizeof b);
    if (!b[0])
        lstrcpy(b, a);
    if (ParseDate(a, from) || ParseDate(b, to) || *from > *to) {
        MsgBox(h, IDS_BADRANGE, MB_OK | MB_ICONEXCLAMATION, NULL);
        SetFocus(GetDlgItem(h, IDD_FROM));
        return FALSE;
    }
    return TRUE;
}

BOOL CALLBACK __export FnRemove(HWND h, UINT m, WPARAM w, LPARAM l)
{
    char t[16];
    WORD a, b;
    (void)l;
    switch (m) {
    case WM_INITDIALOG:
        FmtShortDate(vdtSel, t);
        SetDlgItemText(h, IDD_FROM, t);
        SendDlgItemMessage(h, IDD_FROM, EM_LIMITTEXT, 10, 0);
        SendDlgItemMessage(h, IDD_TO, EM_LIMITTEXT, 10, 0);
        return TRUE;
    case WM_COMMAND:
        if (w == IDOK) {
            if (!GetRange(h, &a, &b))
                return TRUE;
            EndDialog(h, 1);
            DayCommit();
            SaveNotes();
            CalRemove(a, b);
            FindNextAlarm(&vftCur);
            SelectDate(vdtSel);
        } else if (w == IDCANCEL)
            EndDialog(h, 0);
        return TRUE;
    }
    return FALSE;
}

void CmdRemove(void)
{
    DoDialog(DLG_REMOVE, (FARPROC)FnRemove);
}

/* ---- the alarm reminder ---- */

BOOL CALLBACK __export FnAckAlarms(HWND h, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    switch (m) {
    case WM_INITDIALOG: {
        /* every alarm from the first not yet seen to now (and early ring) */
        FT end = vftCur;
        BOOL f;
        int i;
        FtAddMin(&end, vhdr.cMinEarlyRing + 1);
        i = FindDd(vftAlarmFirst.dt, &f);
        for (; i < (int)vcdd && vrgdd[i].dt <= end.dt; i++) {
            BYTE FAR *dr, FAR *q, FAR *e;
            if (!vrgdd[i].cAlarms || !(dr = GetDr(vrgdd[i].dt, FALSE)))
                continue;
            q = dr + sizeof(DRH) + ((DRH FAR *)dr)->cbNotes;
            e = q + ((DRH FAR *)dr)->cbTqr;
            for (; q < e && q[0] >= 5; q += q[0]) {
                FT t;
                char s[120];
                int n;
                t.dt = vrgdd[i].dt;
                t.tm = *(WORD FAR *)(q + 2);
                if (!(q[1] & QR_ALARM) || FtCmp(&t, &vftAlarmFirst) < 0 || FtCmp(&t, &end) >= 0)
                    continue;
                n = FmtTime(t.tm, s, TRUE);
                s[n++] = ' ';
                lstrcpyn(s + n, (LPCSTR)(q + 4), sizeof s - n);
                SendDlgItemMessage(h, IDD_ALARMLIST, LB_ADDSTRING, 0, (LPARAM)(LPSTR)s);
            }
        }
        vftAlarmFirst.dt = DTNIL;
        FindNextAlarm(&end);
        return TRUE;
    }
    case WM_COMMAND:
        if (w == IDOK || w == IDCANCEL)
            EndDialog(h, 1);
        return TRUE;
    }
    return FALSE;
}
