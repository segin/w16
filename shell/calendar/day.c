/**
 * @file day.c
 * @brief w16 Calendar: the Day view.
 *
 * As the specification's 6.3: rows of times (the interval's, 15, 30 or 60
 * minutes, and any stored appointment off the interval, such as a special
 * time), each with its alarm bell, its time (12-hour mode's suffix only on
 * the top row and on 12:00 PM) and its text; the current row's text is the
 * floating appointment edit (ID 100, 80 characters), whose changes go into
 * the day's record when it loses the focus or the view moves.
 */
#include "calendar.h"

#define MAXROWS 64

static WORD vtmTop;                 /* the top row's time */
static WORD vrgtm[MAXROWS];         /* the rows' times */
static int vctld = 1, vitldCur;     /* rows shown, the current one */
static int vyFirstRow, vxBell, vxTime, vxAmPm, vxAppt;
static WORD vtmEdit = TMNIL;        /* the row the edit holds */

/** @brief The next row's time after tm (TMNIL: none that day). */
static WORD NextSlot(WORD tm)
{
    WORD iv = vhdr.cMinInterval, grid = tm - tm % iv + iv;
    BYTE FAR *dr = GetDr(vdtSel, FALSE), FAR *q;
    WORD best = grid;
    if (dr && (q = QrNextAfter(dr, tm)) != NULL && *(WORD FAR *)(q + 2) < best)
        best = *(WORD FAR *)(q + 2);
    return best > 1439 ? TMNIL : best;
}

/** @brief The previous row's time before tm (TMNIL: none). */
static WORD PrevSlot(WORD tm)
{
    WORD iv = vhdr.cMinInterval, grid, best = TMNIL;
    BYTE FAR *dr = GetDr(vdtSel, FALSE);
    if (!tm)
        return TMNIL;
    grid = (tm - 1) - (tm - 1) % iv;
    best = grid;
    if (dr) {
        BYTE FAR *q = dr + sizeof(DRH) + ((DRH FAR *)dr)->cbNotes, FAR *e = q + ((DRH FAR *)dr)->cbTqr;
        for (; q < e && q[0] >= 5; q += q[0]) {
            WORD t = *(WORD FAR *)(q + 2);
            if (t < tm && (best == TMNIL || t > best))
                best = t;
        }
    }
    return best;
}

/** @brief The layout: rows that fit and where the columns start. */
void DayLayout(void)
{
    RECT r;
    int cyAvail;
    HDC dc;
    char t[16];
    int n;
    DWORD ext;
    GetClientRect(vhwndDisplay, &r);
    cyAvail = r.bottom - 2 * cyBorder - cyExtLead;
    vctld = cyAvail / vcyLine;
    if (vctld < 1)
        vctld = 1;
    if (vctld > MAXROWS)
        vctld = MAXROWS;
    vyFirstRow = (cyAvail % vcyLine) / 2 + 2;
    dc = GetDC(vhwndDisplay);
    n = FmtTime(600, t, TRUE);
    ext = GetTextExtent(dc, t, 1);
    vxBell = LOWORD(ext);
    vxTime = 2 * LOWORD(ext) + vcxBell;
    vxAmPm = vxTime + LOWORD(GetTextExtent(dc, "10:00 ", 6)) - 1;
    vxAppt = vxAmPm + 3 * cxMaxChar;
    ReleaseDC(vhwndDisplay, dc);
    (void)n;
}

static void BuildRows(void)
{
    int i;
    WORD tm = vtmTop;
    for (i = 0; i < vctld; i++) {
        vrgtm[i] = tm;
        if (tm != TMNIL)
            tm = NextSlot(tm);
    }
}

static int RowOf(WORD tm)
{
    int i;
    for (i = 0; i < vctld; i++)
        if (vrgtm[i] == tm)
            return i;
    return -1;
}

WORD DayCurTm(void)
{
    return vrgtm[vitldCur];
}

/** @brief The edit over the current row, holding its text. */
static void PlaceEdit(void)
{
    RECT r;
    char t[90];
    GetClientRect(vhwndDisplay, &r);
    if (vrgtm[vitldCur] == TMNIL) {
        ShowWindow(vhwndApptEdit, SW_HIDE);
        vtmEdit = TMNIL;
        return;
    }
    /* (2 pixels short of the view's edge, as Windows 3.1's: its windows
       dumped by tests/caldlgdump.sh) */
    MoveWindow(vhwndApptEdit, vxAppt, vyFirstRow + vitldCur * vcyLine, r.right - vxAppt - 2 * cxBorder, cyChar,
               TRUE);
    QrText(vdtSel, vrgtm[vitldCur], t, sizeof t);
    SetWindowText(vhwndApptEdit, t);
    /* (the caret after the text, as Windows 3.1's: a file's first row
       opened, tests/calrun.sh calendar-open) */
    SendMessage(vhwndApptEdit, EM_SETSEL, 0, MAKELPARAM(lstrlen(t), lstrlen(t)));
    SendMessage(vhwndApptEdit, EM_SETMODIFY, FALSE, 0);
    vtmEdit = vrgtm[vitldCur];
    if (vfDayView)
        ShowWindow(vhwndApptEdit, SW_SHOW);
}

/**
 * @brief The edit's text into the day's record (when changed).
 */
void DayCommit(void)
{
    char t[90];
    if (vtmEdit == TMNIL || !SendMessage(vhwndApptEdit, EM_GETMODIFY, 0, 0))
        return;
    GetWindowText(vhwndApptEdit, t, sizeof t);
    if (!QrSet(vdtSel, vtmEdit, t, QrFlags(vdtSel, vtmEdit))) {
        MsgBox(vhwndMain, IDS_NOMORE, MB_OK | MB_ICONEXCLAMATION, NULL);
        return;
    }
    SendMessage(vhwndApptEdit, EM_SETMODIFY, FALSE, 0);
    FindNextAlarm(&vftCur);
}

/**
 * @brief The scroll bar: the day's rows less those shown, at the top
 *        row's index (Windows 3.1's thumb sits there).
 */
static void SetScroll(void)
{
    int n = 0, top = 0;
    WORD t = 0;
    for (;;) {
        if (t == vtmTop)
            top = n;
        n++;
        if ((t = NextSlot(t)) == TMNIL)
            break;
    }
    n -= vctld;
    if (n < 1)
        n = 1;
    SetScrollRange(vhwndDisplay, SB_VERT, 0, n, FALSE);
    SetScrollPos(vhwndDisplay, SB_VERT, top, TRUE);
}

/** @brief The time of the day's row with index k (0 the first). */
static WORD SlotAt(int k)
{
    WORD t = 0, n;
    while (k-- > 0 && (n = NextSlot(t)) != TMNIL)
        t = n;
    return t;
}

/** @brief Is x over the appointments' column? */
BOOL DayInText(int x)
{
    return x >= vxAppt;
}

/** @brief The view built again for the selected date (rows from the top). */
void DayRefresh(void)
{
    DayLayout();
    BuildRows();
    if (vitldCur >= vctld)
        vitldCur = vctld - 1;
    while (vitldCur > 0 && vrgtm[vitldCur] == TMNIL)
        vitldCur--;
    SetScroll();
    PlaceEdit();
}

/**
 * @brief tm brought into view (at the top, as far as the day allows) and
 *        made the current row.
 */
void DayGoto(WORD tm)
{
    WORD t = 0, last;
    int i, below;
    DayCommit();
    DayLayout();
    /* the row at or before tm */
    for (last = 0; (t = NextSlot(last)) != TMNIL && t <= tm; last = t)
        ;
    vtmTop = last;
    /* (the day's end kept at the bottom) */
    for (below = 0, t = vtmTop; below < vctld - 1 && (t = NextSlot(t)) != TMNIL; below++)
        ;
    for (i = below; i < vctld - 1 && PrevSlot(vtmTop) != TMNIL; i++)
        vtmTop = PrevSlot(vtmTop);
    BuildRows();
    vitldCur = RowOf(last);
    if (vitldCur < 0)
        vitldCur = 0;
    SetScroll();
    PlaceEdit();
    InvalidateRect(vhwndDisplay, NULL, TRUE);
}

void DaySetFocusEdit(void)
{
    if (vfDayView && vtmEdit != TMNIL)
        SetFocus(vhwndApptEdit);
    else
        SetFocus(vhwndDisplay);
}

void DayPaint(HDC dc)
{
    int i;
    HDC mem = vhbmBell ? CreateCompatibleDC(dc) : NULL;
    HBITMAP old = mem ? SelectObject(mem, vhbmBell) : NULL;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    for (i = 0; i < vctld && vrgtm[i] != TMNIL; i++) {
        char t[90];
        int y = vyFirstRow + i * vcyLine, n;
        BYTE fl = QrFlags(vdtSel, vrgtm[i]);
        if ((fl & QR_ALARM) && mem)
            BitBlt(dc, vxBell, y + (cyChar - vcyBell) / 2, vcxBell, vcyBell, mem, 0, 0, SRCCOPY);
        n = FmtTime(vrgtm[i], t, TRUE);
        /* (the suffix on the top row and on noon only) */
        if (!vfHour24 && i != 0 && vrgtm[i] != 720 && n > 5)
            n = 5;
        TextOut(dc, vxTime, y, t, n);
        if (i != vitldCur || !IsWindowVisible(vhwndApptEdit)) {
            QrText(vdtSel, vrgtm[i], t, sizeof t);
            TextOut(dc, vxAppt, y, t, lstrlen(t));
        }
    }
    if (mem) {
        SelectObject(mem, old);
        DeleteDC(mem);
    }
}

/** @brief The current row moved (scrolling at the ends). */
static void Move(int d)
{
    WORD t;
    DayCommit();
    if (d > 0) {
        if (vitldCur + 1 < vctld && vrgtm[vitldCur + 1] != TMNIL)
            vitldCur++;
        else if ((t = NextSlot(vrgtm[vitldCur])) != TMNIL) {
            vtmTop = NextSlot(vtmTop);
            BuildRows();
            vitldCur = RowOf(t);
        }
    } else {
        if (vitldCur > 0)
            vitldCur--;
        else if ((t = PrevSlot(vtmTop)) != TMNIL) {
            vtmTop = t;
            BuildRows();
            vitldCur = 0;
        }
    }
    SetScroll();
    PlaceEdit();
    InvalidateRect(vhwndDisplay, NULL, TRUE);
    SetFocus(vhwndApptEdit);
}

void DayKey(UINT vk)
{
    switch (vk) {
    case VK_DOWN:
    case VK_RETURN:
        Move(1);
        break;
    case VK_UP:
        Move(-1);
        break;
    case VK_PRIOR:
        DayVScroll(SB_PAGEUP, 0);
        break;
    case VK_NEXT:
        DayVScroll(SB_PAGEDOWN, 0);
        break;
    }
}

void DayClick(int x, int y)
{
    int i = (y - vyFirstRow) / vcyLine;
    (void)x;
    if (y < vyFirstRow || i >= vctld || vrgtm[i] == TMNIL)
        return;
    DayCommit();
    vitldCur = i;
    PlaceEdit();
    InvalidateRect(vhwndDisplay, NULL, TRUE);
    SetFocus(vhwndApptEdit);
}

void DayVScroll(int code, int pos)
{
    int i;
    WORD t;
    DayCommit();
    switch (code) {
    case SB_LINEUP:
        if ((t = PrevSlot(vtmTop)) != TMNIL)
            vtmTop = t;
        break;
    case SB_LINEDOWN:
        if (vrgtm[vctld - 1] != TMNIL && NextSlot(vrgtm[vctld - 1]) != TMNIL)
            vtmTop = NextSlot(vtmTop);
        break;
    case SB_PAGEUP:
        for (i = 0; i < vctld - 1 && (t = PrevSlot(vtmTop)) != TMNIL; i++)
            vtmTop = t;
        break;
    case SB_PAGEDOWN:
        for (i = 0; i < vctld - 1 && vrgtm[vctld - 1] != TMNIL && NextSlot(vrgtm[vctld - 1]) != TMNIL; i++) {
            vtmTop = NextSlot(vtmTop);
            BuildRows();
        }
        break;
    case SB_THUMBPOSITION: {
        WORD t2 = SlotAt(pos);
        vtmTop = t2;
        BuildRows();
        vitldCur = 0;
        SetScroll();
        PlaceEdit();
        InvalidateRect(vhwndDisplay, NULL, TRUE);
        return;
    }
    default:
        return;
    }
    BuildRows();
    if (vitldCur >= vctld || vrgtm[vitldCur] == TMNIL)
        vitldCur = 0;
    SetScroll();
    PlaceEdit();
    InvalidateRect(vhwndDisplay, NULL, TRUE);
}
