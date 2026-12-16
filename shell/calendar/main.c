/**
 * @file main.c
 * @brief w16 Calendar: start-up, the windows, commands, files and alarms.
 *
 * The windows (the specification's 6.1): "CalWndMain" (the frame, its
 * client COLOR_APPWORKSPACE) holds a fixed-size card, a "CalWndSub" with a
 * border, centred; the card holds a header bar (the clock, a small
 * horizontal scroll bar whose arrows are Previous and Next, the selected
 * date), the display (Day or Month view, with its scroll bars and, in the
 * Day view, the floating appointment edit, ID 100) and under a line the
 * three-line scratchpad (ID 101). Sizes come from the system font, the
 * system metrics and the 16 x 16 alarm bell as the specification's 6.2
 * gives them. A one-second timer keeps the clock and the alarms.
 */
#include "calendar.h"
#include <commdlg.h>
#include <shellapi.h>

int WINAPI ShellAbout(HWND, LPCSTR, LPCSTR, HICON);

HINSTANCE vhInst;
HWND vhwndMain, vhwndSub, vhwndHeader, vhwndScrollH, vhwndDisplay, vhwndApptEdit, vhwndNotes;
BOOL vfDayView = TRUE;
D3 vd3Sel, vd3Today;
WORD vdtSel, vdtToday;
FT vftCur;
int cxChar, cyChar, cxMaxChar, cyExtLead, vcyLine, cxBorder, cyBorder;
int vcxSub, vcySub, vcxClientSub, vcxDisplay, vcyHeader, vcyDisplay, vySep, vyMonthGridTop, vcyMonthGrid;
int vxTimeHdr, vxDate;
static int vxNotes, vyNotes, vcxNotes, vcyNotes, vxScrollH, vcxScrollH;
HBITMAP vhbmBell;
int vcxBell = 16, vcyBell = 16;
FT vftNextAlarm = { DTNIL, 0 }, vftAlarmFirst = { DTNIL, 0 };
static int vcBeep;
static BOOL vfFlash, vfAcking, vfTimeChanged;
static HACCEL vhAccel;
static WORD vdtNotes = DTNIL;      /* the date the scratchpad shows */

static const char szMain[] = "CalWndMain";
static const char szSub[] = "CalWndSub";

LRESULT CALLBACK __export CalWndProc(HWND h, UINT m, WPARAM w, LPARAM l);

void LoadStr(int ids, LPSTR out, int cb)
{
    if (!LoadString(vhInst, ids, out, cb))
        *out = 0;
}

/**
 * @brief A message box with a string resource (%% in it the argument).
 */
int MsgBox(HWND h, int ids, UINT style, LPCSTR arg)
{
    char fmt[300], msg[400], cap[40];
    int i = 0, k = 0;
    LoadStr(ids, fmt, sizeof fmt);
    LoadStr(IDS_APPNAME, cap, sizeof cap);
    while (fmt[i] && k < (int)sizeof msg - 1) {
        if (fmt[i] == '%' && fmt[i + 1] == '%' && arg) {
            int j = 0;
            while (arg[j] && k < (int)sizeof msg - 1)
                msg[k++] = arg[j++];
            i += 2;
        } else
            msg[k++] = fmt[i++];
    }
    msg[k] = 0;
    return MessageBox(h, msg, cap, style);
}

/** @brief "Calendar - NAME" (or "(Untitled)"). */
void CalSetTitle(void)
{
    char t[200], name[100], app[40];
    LoadStr(IDS_APPNAME, app, sizeof app);
    if (vszFile[0]) {
        LPCSTR p = vszFile, q;
        for (q = vszFile; *q; q++)
            if (*q == '\\' || *q == ':')
                p = q + 1;
        lstrcpyn(name, p, sizeof name);
        AnsiUpper(name);
    } else
        LoadStr(IDS_UNTITLED, name, sizeof name);
    wsprintf(t, "%s - %s", (LPSTR)app, (LPSTR)name);
    SetWindowText(vhwndMain, t);
}

void MarkDirty(void)
{
    vfDirty = TRUE;
}

/* ---- the scratchpad ---- */

void LoadNotes(void)
{
    char t[CBNOTESMAX];
    NotesGet(vdtSel, t, sizeof t);
    vdtNotes = vdtSel;
    SetWindowText(vhwndNotes, t);
    SendMessage(vhwndNotes, EM_SETMODIFY, FALSE, 0);
}

void SaveNotes(void)
{
    char t[CBNOTESMAX + 8];
    if (vdtNotes == DTNIL || !SendMessage(vhwndNotes, EM_GETMODIFY, 0, 0))
        return;
    /* (soft line breaks kept, as Windows 3.1's keeps them for printing) */
    SendMessage(vhwndNotes, EM_FMTLINES, TRUE, 0);
    GetWindowText(vhwndNotes, t, CBNOTESMAX);
    SendMessage(vhwndNotes, EM_FMTLINES, FALSE, 0);
    NotesSet(vdtNotes, t);
    SendMessage(vhwndNotes, EM_SETMODIFY, FALSE, 0);
}

/* ---- the header ---- */

static void PaintHeader(HDC dc)
{
    char t[80];
    int n;
    RECT r;
    HBRUSH br = CreateSolidBrush(GetSysColor(COLOR_WINDOW));
    SetBkColor(dc, GetSysColor(COLOR_WINDOW));
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    n = FmtTime(vftCur.tm, t, TRUE);
    lstrcpy(t + n, "  ");
    TextOut(dc, cxChar, cyExtLead, t, n + 2);
    GetClientRect(vhwndHeader, &r);
    /* (the line under the header bar is the view's top row, as Windows
       3.1's: tests/calrun.sh, a pixel lower than when the header drew it) */
    r.left = vxDate;
    FillRect(dc, &r, br);
    DeleteObject(br);
    n = FmtLongDate(vdtSel, t, TRUE);
    TextOut(dc, vxDate + 2, cyExtLead, t, n);
}

void UpdateHeader(void)
{
    InvalidateRect(vhwndHeader, NULL, FALSE);
}

/* ---- selection and views ---- */

/**
 * @brief A date selected (1980-2099): the scratchpad and the view follow.
 */
void SelectDate(WORD dt)
{
    if (dt > DTMAX)
        dt = DTMAX;
    if (vfDayView)
        DayCommit();
    SaveNotes();
    vdtSel = dt;
    D3FromDt(dt, &vd3Sel);
    LoadNotes();
    UpdateHeader();
    if (vfDayView)
        DayRefresh();
    else
        MonthBuild();
    InvalidateRect(vhwndDisplay, NULL, TRUE);
}

void ShowView(BOOL fDay)
{
    if (vfDayView)
        DayCommit();
    vfDayView = fDay;
    ShowWindow(vhwndApptEdit, SW_HIDE);
    if (fDay) {
        DayRefresh();
        InvalidateRect(vhwndDisplay, NULL, TRUE);
        DaySetFocusEdit();
    } else {
        MonthBuild();
        InvalidateRect(vhwndDisplay, NULL, TRUE);
        SetFocus(vhwndDisplay);
    }
}

/* ---- the layout (the specification's 6.2) ---- */

static void Metrics(void)
{
    HDC dc = GetDC(NULL);
    TEXTMETRIC tm;
    BITMAP bm;
    int cxV = GetSystemMetrics(SM_CXVSCROLL), cyH = GetSystemMetrics(SM_CYHSCROLL);
    int cxHThumb = GetSystemMetrics(SM_CXHTHUMB);
    int tmax, ldmax, cxNotesReq, cxHeaderReq, il;
    GetTextMetrics(dc, &tm);
    ReleaseDC(NULL, dc);
    cyChar = tm.tmHeight;
    cxChar = tm.tmAveCharWidth;
    cxMaxChar = tm.tmMaxCharWidth;
    cyExtLead = tm.tmExternalLeading;
    if (cyExtLead < cyChar / 8)
        cyExtLead = cyChar / 8;
    if (cyExtLead < 1)
        cyExtLead = 1;
    vcyLine = cyChar + cyExtLead;
    cxBorder = GetSystemMetrics(SM_CXBORDER);
    cyBorder = GetSystemMetrics(SM_CYBORDER);
    if (vhbmBell && GetObject(vhbmBell, sizeof bm, &bm)) {
        vcxBell = bm.bmWidth;
        vcyBell = bm.bmHeight;
    }
    tmax = TimeMaxChars();
    ldmax = LongDateMaxChars();
    cxNotesReq = (tmax + 44) * cxChar + vcxBell + cxV + cxBorder;
    cxHeaderReq = (tmax + ldmax + 4) * cxChar + 3 * cxBorder + 2 * cxHThumb;
    vcxSub = cxNotesReq > cxHeaderReq ? cxNotesReq : cxHeaderReq;
    vcxClientSub = vcxSub - 2 * cxBorder;
    vcxDisplay = vcxClientSub - cxV + cxBorder;
    vcyHeader = 2 * cyBorder + cyH;
    if (cyExtLead + vcyLine > vcyHeader)
        vcyHeader = cyExtLead + vcyLine;
    vyMonthGridTop = 2 * vcyLine + cyExtLead + cyBorder;
    il = cyBorder - tm.tmInternalLeading;
    if (il < 0)
        il = 0;
    vcyMonthGrid = 9 * (il + cyChar) + 55 * cyBorder + 1;
    vcyDisplay = vyMonthGridTop + vcyMonthGrid + cyH;
    vySep = vcyHeader + vcyDisplay;
    vyNotes = vySep + 3 * cyBorder;     /* (Windows 3.1's: 279, its CreateWindow recorded) */
    vcyNotes = 3 * vcyLine;
    vcxNotes = (tmax + 45) * cxChar + cxBorder;
    if (vcxNotes > vcxClientSub)
        vcxNotes = vcxClientSub;
    vxNotes = (vcxClientSub - vcxNotes) / 2;
    vcySub = vySep + 3 * cyBorder + 3 * vcyLine + cyExtLead;
    vxScrollH = (tmax + 7) * cxChar;
    vcxScrollH = 2 * (cxHThumb + cxBorder);
    vxDate = vxScrollH + vcxScrollH + cxChar;
}

/** @brief The card centred in the frame (or at its corner when bigger). */
static void PlaceSub(void)
{
    RECT r;
    int x, y;
    GetClientRect(vhwndMain, &r);
    x = (r.right - vcxSub) / 2;
    y = (r.bottom - vcySub) / 2;
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    MoveWindow(vhwndSub, x, y, vcxSub, vcySub, TRUE);
}

static void CreateChildren(void)
{
    /* (no WS_CLIPCHILDREN on these three, as Windows 3.1's) */
    vhwndSub = CreateWindow(szSub, NULL, WS_CHILD | WS_VISIBLE | WS_BORDER, 0, 0, vcxSub,
                            vcySub, vhwndMain, NULL, vhInst, NULL);
    vhwndHeader = CreateWindow(szSub, NULL, WS_CHILD | WS_VISIBLE, 0, 0, vcxClientSub,
                               vcyHeader, vhwndSub, NULL, vhInst, NULL);
    vhwndScrollH = CreateWindow("scrollbar", NULL, WS_CHILD | WS_VISIBLE | SBS_HORZ, vxScrollH, 0, vcxScrollH,
                                vcyHeader, vhwndHeader, (HMENU)ID_SCROLLH, vhInst, NULL);
    /* (a border wider than the card's client: its scroll bar a pixel to
       the right, as Windows 3.1's 397 for a client of 396, its CreateWindow
       recorded by tests/caltrace.sh) */
    vhwndDisplay = CreateWindow(szSub, NULL, WS_CHILD | WS_VISIBLE | WS_VSCROLL, 0, vcyHeader,
                                vcxClientSub + cxBorder, vcyDisplay, vhwndSub, NULL, vhInst, NULL);
    vhwndApptEdit = CreateWindow("edit", NULL, WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, cyChar, vhwndDisplay,
                                 (HMENU)ID_APPTEDIT, vhInst, NULL);
    SendMessage(vhwndApptEdit, EM_LIMITTEXT, 80, 0);
    vhwndNotes = CreateWindow("edit", NULL, WS_CHILD | WS_VISIBLE | ES_MULTILINE, vxNotes, vyNotes, vcxNotes,
                              vcyNotes, vhwndSub, (HMENU)ID_NOTES, vhInst, NULL);
    SendMessage(vhwndNotes, EM_LIMITTEXT, CBNOTESMAX - 1, 0);
}

/* ---- files ---- */

static BOOL AskSave(void)
{
    int r;
    char name[100];
    if (vfDayView)
        DayCommit();
    SaveNotes();
    if (!vfDirty)
        return TRUE;
    if (vszFile[0])
        lstrcpyn(name, vszFile, sizeof name);
    else
        LoadStr(IDS_UNTITLED, name, sizeof name);
    r = MsgBox(vhwndMain, IDS_SAVECHANGES, MB_YESNOCANCEL | MB_ICONEXCLAMATION, name);
    if (r == IDCANCEL)
        return FALSE;
    if (r == IDYES)
        return SendMessage(vhwndMain, WM_COMMAND, vszFile[0] ? IDM_SAVE : IDM_SAVEAS, 0) != 0;
    return TRUE;
}

/**
 * @brief The view after New or Open: Today, or the file's first date when
 *        Today has nothing.
 */
static void AfterLoad(BOOL fOpened)
{
    WORD dt = vdtToday;
    if (fOpened && vcdd && !GetDd(vdtToday))
        dt = vrgdd[0].dt;
    vdtNotes = DTNIL;
    CalSetTitle();
    FindNextAlarm(&vftCur);
    vdtSel = dt;
    D3FromDt(dt, &vd3Sel);
    LoadNotes();
    UpdateHeader();
    ShowView(TRUE);
    DayGoto(vhdr.tmStart);
}

static void LoadFile(LPCSTR path)
{
    char p[144];
    lstrcpyn(p, path, sizeof p - 4);
    {
        /* (.CAL when the name has no extension) */
        LPCSTR q, b = p;
        BOOL dot = FALSE;
        for (q = p; *q; q++)
            if (*q == '\\' || *q == ':')
                b = q + 1;
        for (q = b; *q; q++)
            if (*q == '.')
                dot = TRUE;
        if (!dot)
            lstrcat(p, ".CAL");
    }
    if (!CalOpen(p)) {
        MsgBox(vhwndMain, IDS_CANTOPEN, MB_OK | MB_ICONEXCLAMATION, p);
        CalNew();
        AfterLoad(FALSE);
        return;
    }
    AfterLoad(TRUE);
}

static BOOL FileDialog(BOOL fSave, LPSTR path)
{
    OPENFILENAME of;
    char filter[80];
    int i;
    LoadStr(IDS_FILTER, filter, sizeof filter);
    for (i = 0; filter[i]; i++)
        if (filter[i] == '|')
            filter[i] = 0;
    MemSet(&of, 0, sizeof of);
    of.lStructSize = sizeof of;
    of.hwndOwner = vhwndMain;
    of.lpstrFilter = filter;
    of.lpstrFile = path;
    of.nMaxFile = 144;
    of.lpstrDefExt = "cal";
    of.Flags = fSave ? OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY : OFN_FILEMUSTEXIST;
    path[0] = 0;
    if (fSave ? !GetSaveFileName(&of) : !GetOpenFileName(&of))
        return FALSE;
    if (!fSave)
        vfReadOnly = (of.Flags & OFN_READONLY) != 0;
    return TRUE;
}

static BOOL DoSave(LPCSTR path)
{
    HCURSOR old = SetCursor(LoadCursor(NULL, IDC_WAIT));
    BOOL ok;
    if (vfDayView)
        DayCommit();
    SaveNotes();
    ok = CalSave(path);
    SetCursor(old);
    if (!ok) {
        MsgBox(vhwndMain, IDS_NOSAVE, MB_OK | MB_ICONEXCLAMATION, path);
        return FALSE;
    }
    CalSetTitle();
    return TRUE;
}

/* ---- alarms (the specification's 9) ---- */

/**
 * @brief The first armed appointment at or after from, into vftNextAlarm.
 */
void FindNextAlarm(const FT *from)
{
    BOOL f;
    int i = FindDd(from->dt, &f);
    vftNextAlarm.dt = DTNIL;
    for (; i < (int)vcdd; i++) {
        BYTE FAR *dr, FAR *q, FAR *e;
        if (!vrgdd[i].cAlarms || !(dr = GetDr(vrgdd[i].dt, FALSE)))
            continue;
        q = dr + sizeof(DRH) + ((DRH FAR *)dr)->cbNotes;
        e = q + ((DRH FAR *)dr)->cbTqr;
        for (; q < e && q[0] >= 5; q += q[0]) {
            FT t;
            t.dt = vrgdd[i].dt;
            t.tm = *(WORD FAR *)(q + 2);
            if ((q[1] & QR_ALARM) && FtCmp(&t, from) >= 0) {
                vftNextAlarm = t;
                return;
            }
        }
    }
}

/**
 * @brief An alarm due (early ring included): the beeps, and the reminder
 *        now in the foreground or by flashing in the background.
 */
void CheckAlarms(void)
{
    FT trig = vftCur;
    FtAddMin(&trig, vhdr.cMinEarlyRing);
    if (vftNextAlarm.dt == DTNIL || FtCmp(&trig, &vftNextAlarm) < 0)
        return;
    if (vhdr.fSound) {
        MessageBeep(0);
        vcBeep = 3;
    }
    if (vftAlarmFirst.dt == DTNIL)
        vftAlarmFirst = vftNextAlarm;
    if (GetActiveWindow() == vhwndMain)
        AckAlarms();
    else {
        FT n = vftNextAlarm;
        vfFlash = TRUE;
        FtAddMin(&n, 1);
        FindNextAlarm(&n);
    }
}

static void Tick(BOOL fForce)
{
    FT now, prev = vftCur;
    if (vfFlash)
        FlashWindow(vhwndMain, TRUE);
    if (vcBeep > 0) {
        MessageBeep(0);
        vcBeep--;
    }
    GetNow(&now);
    if (!fForce && now.dt == vftCur.dt && now.tm == vftCur.tm)
        return;
    vftCur = now;
    if (fForce && FtCmp(&vftCur, &prev) < 0 && vftNextAlarm.dt != DTNIL)
        vfTimeChanged = TRUE;
    if (!IsIconic(vhwndMain))
        InvalidateRect(vhwndHeader, NULL, FALSE);
    if (vftCur.dt != vdtToday) {
        vdtToday = vftCur.dt;
        D3FromDt(vdtToday, &vd3Today);
        if (!vfDayView) {
            MonthBuild();
            InvalidateRect(vhwndDisplay, NULL, FALSE);
        }
    }
    if (vfTimeChanged && GetActiveWindow() == vhwndMain) {
        vfTimeChanged = FALSE;
        MsgBox(vhwndMain, IDS_CLOCK, MB_OK | MB_ICONINFORMATION, NULL);
        FindNextAlarm(&vftCur);
    }
    CheckAlarms();
}

void AckAlarms(void)
{
    if (vfAcking)
        return;
    vfAcking = TRUE;
    vfFlash = FALSE;
    FlashWindow(vhwndMain, FALSE);
    while (vftAlarmFirst.dt != DTNIL)
        DoDialog(DLG_ACK, (FARPROC)FnAckAlarms);
    vfAcking = FALSE;
}

/* ---- commands ---- */

static void EnableMenus(HMENU m)
{
    HWND f = GetFocus();
    BOOL edit = f == vhwndApptEdit || f == vhwndNotes;
    DWORD sel = edit ? (DWORD)SendMessage(f, EM_GETSEL, 0, 0) : 0;
    BOOL has = edit && LOWORD(sel) != HIWORD(sel);
    BOOL text = FALSE;
    UINT fmt = 0;
    if (edit && OpenClipboard(vhwndMain)) {
        while ((fmt = EnumClipboardFormats(fmt)) != 0)
            if (fmt == CF_TEXT)
                text = TRUE;
        CloseClipboard();
    }
    EnableMenuItem(m, IDM_PRINT, CanPrint() ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_CUT, has ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_COPY, has ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_PASTE, text ? MF_ENABLED : MF_GRAYED);
    CheckMenuItem(m, IDM_DAY, vfDayView ? MF_CHECKED : MF_UNCHECKED);
    CheckMenuItem(m, IDM_MONTH, vfDayView ? MF_UNCHECKED : MF_CHECKED);
    EnableMenuItem(m, IDM_ALARMSET, f == vhwndApptEdit ? MF_ENABLED : MF_GRAYED);
    CheckMenuItem(m, IDM_ALARMSET,
                  f == vhwndApptEdit && (QrFlags(vdtSel, DayCurTm()) & QR_ALARM) ? MF_CHECKED : MF_UNCHECKED);
    EnableMenuItem(m, IDM_SPECIAL, vfDayView ? MF_ENABLED : MF_GRAYED);
}

static void Command(WORD id)
{
    char path[144];
    switch (id) {
    case IDM_NEW:
        if (AskSave()) {
            CalNew();
            AfterLoad(FALSE);
        }
        break;
    case IDM_OPEN:
        if (AskSave() && FileDialog(FALSE, path)) {
            BOOL ro = vfReadOnly;
            LoadFile(path);
            vfReadOnly = vfReadOnly || ro;
        }
        break;
    case IDM_SAVE:
        if (vfReadOnly) {
            MsgBox(vhwndMain, IDS_READONLY, MB_OK | MB_ICONEXCLAMATION, vszFile);
            break;
        }
        if (vszFile[0]) {
            lstrcpy(path, vszFile);
            DoSave(path);
            break;
        }
        /* (untitled: Save As) */
    case IDM_SAVEAS:
        if (FileDialog(TRUE, path))
            DoSave(path);
        break;
    case IDM_PRINT:
        CmdPrint();
        break;
    case IDM_PAGESETUP:
        CmdPageSetup();
        break;
    case IDM_PRINTSETUP:
        CmdPrintSetup();
        break;
    case IDM_EXIT:
        PostMessage(vhwndMain, WM_CLOSE, 0, 0);
        break;
    case IDM_CUT: {
        HWND f = GetFocus();
        /* (Del alone clears, Shift+Del and Ctrl+X cut) */
        if (GetKeyState(VK_DELETE) < 0 && GetKeyState(VK_SHIFT) >= 0)
            SendMessage(f, WM_CLEAR, 0, 0);
        else
            SendMessage(f, WM_CUT, 0, 0);
        break;
    }
    case IDM_COPY:
        SendMessage(GetFocus(), WM_COPY, 0, 0);
        break;
    case IDM_PASTE:
        SendMessage(GetFocus(), WM_PASTE, 0, 0);
        break;
    case IDM_REMOVE:
        CmdRemove();
        break;
    case IDM_DAY:
        if (!vfDayView)
            ShowView(TRUE);
        break;
    case IDM_MONTH:
        if (vfDayView)
            ShowView(FALSE);
        break;
    case IDM_TODAY:
        SelectDate(vdtToday);
        break;
    case IDM_PREVIOUS:
    case IDM_NEXT:
        if (vfDayView) {
            if (id == IDM_PREVIOUS && vdtSel > 0)
                SelectDate(vdtSel - 1);
            else if (id == IDM_NEXT && vdtSel < DTMAX)
                SelectDate(vdtSel + 1);
        } else {
            int mi = vd3Sel.wYear * 12 + vd3Sel.wMonth + (id == IDM_NEXT ? 1 : -1);
            D3 d;
            if (mi < 0 || mi > 1439)
                break;
            d.wYear = (WORD)(mi / 12);
            d.wMonth = (WORD)(mi % 12);
            d.wDay = vd3Sel.wDay;
            if (d.wDay >= DaysInMonth(d.wMonth, d.wYear))
                d.wDay = DaysInMonth(d.wMonth, d.wYear) - 1;
            SelectDate(DtFromD3(&d));
        }
        break;
    case IDM_DATE:
        CmdShowDate();
        break;
    case IDM_ALARMSET:
        if (vfDayView && GetFocus() == vhwndApptEdit) {
            WORD tm = DayCurTm();
            char t[90];
            /* (the alarm on what the day holds: text still being typed
               goes in later, as Windows 3.1's lists "10:00 AM" alone for
               an alarm set while typing) */
            QrText(vdtSel, tm, t, sizeof t);
            QrSet(vdtSel, tm, t, (BYTE)(QrFlags(vdtSel, tm) ^ QR_ALARM));
            FindNextAlarm(&vftCur);
            /* (the bell drawn first: Windows 3.1's Day view shows it behind
               the reminder of an alarm due now, which rings at once) */
            InvalidateRect(vhwndDisplay, NULL, FALSE);
            UpdateWindow(vhwndDisplay);
            CheckAlarms();
        }
        break;
    case IDM_ALARMCTRL:
        CmdAlarmControls();
        break;
    case IDM_MARK:
        CmdMark();
        break;
    case IDM_SPECIAL:
        if (vfDayView)
            CmdSpecialTime();
        break;
    case IDM_DAYSET:
        CmdDaySettings();
        break;
    case IDM_HOME:
        if (vfDayView)
            DayGoto(vhdr.tmStart);
        break;
    case IDM_END:
        if (vfDayView)
            DayGoto(vhdr.tmStart + 720 < 1378 ? vhdr.tmStart + 720 : 1378);
        break;
    case IDM_CONTENTS:
        WinHelp(vhwndMain, "calendar.hlp", HELP_INDEX, 0);
        break;
    case IDM_SEARCH:
        WinHelp(vhwndMain, "calendar.hlp", HELP_PARTIALKEY, (DWORD)(LPSTR)"");
        break;
    case IDM_HOWTO:
        WinHelp(vhwndMain, NULL, HELP_HELPONHELP, 0);
        break;
    case IDM_ABOUT: {
        char app[40];
        LoadStr(IDS_APPNAME, app, sizeof app);
        ShellAbout(vhwndMain, app, "", LoadIcon(vhInst, MAKEINTRESOURCE(1)));
        break;
    }
    }
}

/* ---- the window procedure (every Calendar window) ---- */

LRESULT CALLBACK __export CalWndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    PAINTSTRUCT ps;
    if (h == vhwndMain) {
        switch (m) {
        case WM_SIZE:
            if (vhwndSub)
                PlaceSub();
            return 0;
        case WM_SETFOCUS:
            if (vfDayView)
                DaySetFocusEdit();
            else
                SetFocus(vhwndDisplay);
            return 0;
        case WM_INITMENU:
            EnableMenus((HMENU)w);
            return 0;
        case WM_COMMAND:
            Command(w);
            return 1;
        case WM_TIMER:
            Tick(FALSE);
            return 0;
        case WM_TIMECHANGE:
            Tick(TRUE);
            return 0;
        case WM_ACTIVATE:
            if (w && vftAlarmFirst.dt != DTNIL)
                PostMessage(h, WM_USER + 100, 0, 0);
            break;
        case WM_USER + 100:
            AckAlarms();
            return 0;
        case WM_WININICHANGE: {
            char old = vintl.sDecimal;
            BOOL h24 = vfHour24;
            IntlRead();
            vfHour24 = h24;
            if (old != vintl.sDecimal)
                PageSetupDecimal(old, vintl.sDecimal);
            InvalidateRect(vhwndSub, NULL, TRUE);
            InvalidateRect(vhwndHeader, NULL, TRUE);
            InvalidateRect(vhwndDisplay, NULL, TRUE);
            return 0;
        }
        case WM_DROPFILES: {
            char path[144];
            DragQueryFile((HDROP)w, 0, path, sizeof path);
            if (AskSave()) {
                if (IsIconic(h))
                    SendMessage(h, WM_SYSCOMMAND, SC_RESTORE, 0);
                LoadFile(path);
            }
            DragFinish((HDROP)w);
            return 0;
        }
        case WM_CLOSE:
            if (AskSave())
                DestroyWindow(h);
            return 0;
        case WM_QUERYENDSESSION:
            return AskSave();
        case WM_DESTROY:
            KillTimer(h, 1);
            WinHelp(h, "calendar.hlp", HELP_QUIT, 0);
            CalFreeAll();
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProc(h, m, w, l);
    }
    if (h == vhwndSub) {
        if (m == WM_PAINT) {
            RECT r;
            HDC dc = BeginPaint(h, &ps);
            HBRUSH old = SelectObject(dc, CreateSolidBrush(GetSysColor(COLOR_WINDOWFRAME)));
            GetClientRect(h, &r);
            PatBlt(dc, 0, vySep, r.right, cyBorder, PATCOPY);
            DeleteObject(SelectObject(dc, old));
            EndPaint(h, &ps);
            return 0;
        }
        if (m == WM_COMMAND && w == ID_NOTES && HIWORD(l) == EN_KILLFOCUS) {
            SaveNotes();
            return 0;
        }
        return DefWindowProc(h, m, w, l);
    }
    if (h == vhwndHeader) {
        switch (m) {
        case WM_PAINT:
            PaintHeader(BeginPaint(h, &ps));
            EndPaint(h, &ps);
            return 0;
        case WM_HSCROLL:
            if (w == SB_LINELEFT)
                Command(IDM_PREVIOUS);
            else if (w == SB_LINERIGHT)
                Command(IDM_NEXT);
            return 0;
        case WM_LBUTTONDBLCLK:
            if ((short)LOWORD(l) >= vxDate)
                ShowView(TRUE);
            return 0;
        }
        return DefWindowProc(h, m, w, l);
    }
    if (h == vhwndDisplay) {
        switch (m) {
        case WM_PAINT: {
            HDC dc = BeginPaint(h, &ps);
            if (vfDayView)
                DayPaint(dc);
            else
                MonthPaint(dc);
            {
                /* the line under the header bar: the view's top row */
                RECT r;
                HBRUSH ob = SelectObject(dc, CreateSolidBrush(GetSysColor(COLOR_WINDOWFRAME)));
                GetClientRect(h, &r);
                PatBlt(dc, 0, 0, r.right, cyBorder, PATCOPY);
                DeleteObject(SelectObject(dc, ob));
            }
            EndPaint(h, &ps);
            return 0;
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
            if (vfDayView)
                DayClick((short)LOWORD(l), (short)HIWORD(l));
            else
                MonthClick((short)LOWORD(l), (short)HIWORD(l), m == WM_LBUTTONDBLCLK);
            return 0;
        case WM_VSCROLL:
            if (vfDayView)
                DayVScroll(w, LOWORD(l));
            else
                MonthVScroll(w, LOWORD(l));
            return 0;
        case WM_KEYDOWN:
            if (!vfDayView)
                MonthKey(w);
            return 0;
        case WM_SETFOCUS:
            if (!vfDayView)
                MonthCaret(TRUE);
            return 0;
        case WM_KILLFOCUS:
            if (!vfDayView)
                MonthCaret(FALSE);
            return 0;
        case WM_COMMAND:
            if (w == ID_APPTEDIT && HIWORD(l) == EN_KILLFOCUS)
                DayCommit();
            return 0;
        case WM_SETCURSOR:
            if (vfDayView && LOWORD(l) == HTCLIENT) {
                POINT p;
                GetCursorPos(&p);
                ScreenToClient(h, &p);
                /* (the I-beam over the appointments' column) */
                SetCursor(LoadCursor(NULL, DayInText(p.x) ? IDC_IBEAM : IDC_ARROW));
                return TRUE;
            }
            break;
        }
        return DefWindowProc(h, m, w, l);
    }
    return DefWindowProc(h, m, w, l);
}

/**
 * @brief Keys before the accelerators: Tab between the scratchpad and the
 *        view, and the Day view's arrows (the specification's 7.2).
 */
static BOOL PreTranslate(MSG *msg)
{
    HWND f = GetFocus();
    if (msg->message != WM_KEYDOWN)
        return FALSE;
    if (msg->wParam == VK_TAB) {
        if (f == vhwndNotes) {
            if (vfDayView)
                DaySetFocusEdit();
            else
                SetFocus(vhwndDisplay);
        } else
            SetFocus(vhwndNotes);
        return TRUE;
    }
    if (vfDayView && f == vhwndApptEdit && GetKeyState(VK_CONTROL) >= 0) {
        switch (msg->wParam) {
        case VK_DOWN:
        case VK_RETURN:
        case VK_UP:
        case VK_PRIOR:
        case VK_NEXT:
            DayKey(msg->wParam);
            return TRUE;
        }
    }
    return FALSE;
}

int PASCAL WinMain(HINSTANCE hinst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    MSG msg;
    int cx, cy;
    vhInst = hinst;
    IntlRead();
    vhbmBell = LoadBitmap(hinst, MAKEINTRESOURCE(1));
    CalNew();
    GetNow(&vftCur);
    vdtToday = vftCur.dt;
    D3FromDt(vdtToday, &vd3Today);
    vdtSel = vdtToday;
    vd3Sel = vd3Today;
    Metrics();
    PageSetupDefaults();
    if (!prev) {
        MemSet(&wc, 0, sizeof wc);
        /* (Windows 3.1's, both classes: 100Bh, its RegisterClass calls
           recorded by tests/caltrace.sh. CS_BYTEALIGNCLIENT puts the
           client area on a byte boundary: the window at x 4, its client
           at 8, where it was 4 pixels to the left) */
        wc.style = CS_BYTEALIGNCLIENT | CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = CalWndProc;
        wc.hInstance = hinst;
        wc.hIcon = LoadIcon(hinst, MAKEINTRESOURCE(1));
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_APPWORKSPACE + 1);
        wc.lpszMenuName = MAKEINTRESOURCE(1);
        wc.lpszClassName = szMain;
        if (!RegisterClass(&wc))
            return 0;
        wc.hIcon = NULL;
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszMenuName = NULL;
        wc.lpszClassName = szSub;
        if (!RegisterClass(&wc))
            return 0;
    }
    cx = vcxSub + 2 * GetSystemMetrics(SM_CXFRAME) + 3 * cxChar;
    cy = vcySub + GetSystemMetrics(SM_CYCAPTION) + GetSystemMetrics(SM_CYMENU)
         + 2 * (GetSystemMetrics(SM_CYFRAME) + cyChar);
    if (cx > GetSystemMetrics(SM_CXSCREEN))
        cx = GetSystemMetrics(SM_CXSCREEN);
    if (cy > GetSystemMetrics(SM_CYSCREEN))
        cy = GetSystemMetrics(SM_CYSCREEN);
    vhwndMain = CreateWindow(szMain, "", WS_TILEDWINDOW, CW_USEDEFAULT, 0, cx, cy, NULL, NULL, hinst, NULL);
    if (!vhwndMain)
        return 0;
    CreateChildren();
    PlaceSub();
    DragAcceptFiles(vhwndMain, TRUE);
    vhAccel = LoadAccelerators(hinst, MAKEINTRESOURCE(1));
    if (!SetTimer(vhwndMain, 1, 1000, NULL)) {
        MsgBox(NULL, IDS_NOTIMER, MB_OK | MB_ICONHAND | MB_SYSTEMMODAL, NULL);
        DestroyWindow(vhwndMain);
        return 0;
    }
    while (*cmd == ' ')
        cmd++;
    if (cmd[0] == '/' && (cmd[1] | 0x20) == 'p' && (cmd[2] == ' ' || cmd[2] == '\t')) {
        /* /P FILE: printed, then Calendar ends */
        cmd += 2;
        while (*cmd == ' ' || *cmd == '\t')
            cmd++;
        AfterLoad(FALSE);
        LoadFile(cmd);
        CmdPrint();
        PostMessage(vhwndMain, WM_CLOSE, 0, 0);
    } else if (*cmd) {
        AfterLoad(FALSE);
        LoadFile(cmd);
    } else
        AfterLoad(FALSE);
    ShowWindow(vhwndMain, show);
    UpdateWindow(vhwndMain);
    if (show != SW_SHOWMINNOACTIVE)
        DaySetFocusEdit();
    while (GetMessage(&msg, NULL, 0, 0)) {
        if (PreTranslate(&msg))
            continue;
        if (vhAccel && TranslateAccelerator(vhwndMain, vhAccel, &msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return msg.wParam;
}
