/**
 * @file month.c
 * @brief w16 Calendar: the Month view.
 *
 * As the specification's 6.4: the month and year centred at the top, the
 * weekday letters over seven columns, a grid of four to six weeks in the
 * window frame's colour; Today's day between '>' and '<', the day markings
 * (a box, parentheses, a circle, a cross, an underline), the selected day
 * inverted with a bar caret under it while the view has the focus. A click
 * selects a day, a double click or Enter opens its Day view; the arrows
 * move by days and weeks, Page Up and Down by months; the scroll bar runs
 * over the 1,440 months of 1980-2099.
 */
#include "calendar.h"

static WORD vrgwMonth[42];
static int vdowFirst, vcDays, vcWeeks;
static BOOL vfCaret;

void MonthBuild(void)
{
    D3 d;
    int i;
    BOOL f;
    d.wMonth = vd3Sel.wMonth;
    d.wYear = vd3Sel.wYear;
    d.wDay = 0;
    vdowFirst = DayOfWeek(DtFromD3(&d));
    vcDays = DaysInMonth(d.wMonth, d.wYear);
    vcWeeks = (vdowFirst + vcDays + 6) / 7;
    for (i = 0; i < 42; i++)
        vrgwMonth[i] = 0;
    for (i = 0; i < vcDays; i++)
        vrgwMonth[vdowFirst + i] = (WORD)(i + 1);
    if (vd3Today.wMonth == d.wMonth && vd3Today.wYear == d.wYear)
        vrgwMonth[vdowFirst + vd3Today.wDay] |= 0x40;
    {
        int k = FindDd(DtFromD3(&d), &f);
        WORD last = DtFromD3(&d) + vcDays;
        for (; k < (int)vcdd && vrgdd[k].dt < last; k++) {
            D3 e;
            D3FromDt(vrgdd[k].dt, &e);
            vrgwMonth[vdowFirst + e.wDay] |= vrgdd[k].tdd & MARK_ALL;
        }
    }
    /* (no scroll bar while the month fits: Windows 3.1's shows none) */
    SetScrollRange(vhwndDisplay, SB_VERT, 0, 0, TRUE);
}

/**
 * @brief A cell's rectangle (column 0-6, week 0-5): from its left line to
 *        the next, from its top line to the next.
 *
 * Windows 3.1's, its GDI calls recorded (tests/caltrace.sh): a seventh of
 * the width a column, its line at its left edge less one (the first
 * column's out of sight), the last column and the last week reaching the
 * view's right and bottom edges.
 */
static void CellRect(int col, int week, RECT *r)
{
    RECT c;
    int cx, cy;
    GetClientRect(vhwndDisplay, &c);
    cx = c.right / 7;
    cy = (c.bottom - vyMonthGridTop) / (vcWeeks ? vcWeeks : 1);
    r->left = col * cx - cxBorder;
    r->right = col == 6 ? c.right : (col + 1) * cx - cxBorder;
    r->top = vyMonthGridTop + week * cy;
    r->bottom = week == vcWeeks - 1 ? c.bottom : r->top + cy;
}

/**
 * @brief Where n characters go in a cell, as Windows 3.1's: centred by the
 *        average character width, not by their extent ("1", "M" and "S" at
 *        one place), a pixel below the middle.
 */
static void CellText(const RECT *r, int n, int *x, int *y)
{
    *x = r->left + (r->right - r->left - n * cxChar) / 2;
    *y = r->top + (r->bottom - r->top - cyChar) / 2 + cyBorder;
}

static void Fill(HDC dc, int x, int y, int cx, int cy)
{
    PatBlt(dc, x, y, cx, cy, PATCOPY);
}

void MonthPaint(HDC dc)
{
    RECT c, r;
    char t[40];
    int i, n, col, week;
    HBRUSH br = CreateSolidBrush(GetSysColor(COLOR_WINDOWFRAME)), ob;
    HPEN pen = CreatePen(PS_SOLID, 1, GetSysColor(COLOR_WINDOWTEXT)), op;
    GetClientRect(vhwndDisplay, &c);
    /* (erased first: the selection is inverted, twice would undo it) */
    {
        HBRUSH wb = CreateSolidBrush(GetSysColor(COLOR_WINDOW));
        FillRect(dc, &c, wb);
        DeleteObject(wb);
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    /* the month and year, and the weekdays' letters */
    /* (centred over the view less its scroll bar's place, by the average
       character width, as 3.1's) */
    n = FmtLongDate(vdtSel, t, FALSE);
    TextOut(dc, (vcxDisplay - n * cxChar) / 2, 2, t, n);
    for (col = 0; col < 7; col++) {
        int x, y;
        LoadStr(IDS_WEEKLETTER + col, t, sizeof t);
        CellRect(col, 0, &r);
        CellText(&r, lstrlen(t), &x, &y);
        TextOut(dc, x, vyMonthGridTop - vcyLine, t, lstrlen(t));
    }
    /* the grid */
    ob = SelectObject(dc, br);
    CellRect(0, 0, &r);
    /* (a line over each week and between the columns; the card's
       border and the separator close the grid, as Windows 3.1's) */
    for (week = 0; week < vcWeeks; week++) {
        RECT w;
        CellRect(0, week, &w);
        Fill(dc, 0, w.top, c.right, cyBorder);
    }
    for (col = 1; col < 7; col++) {
        RECT k;
        CellRect(col, 0, &k);
        Fill(dc, k.left, r.top, cxBorder, c.bottom - r.top);
    }
    /* the days */
    op = SelectObject(dc, pen);
    for (i = 0; i < 42; i++) {
        WORD w = vrgwMonth[i];
        int x, y, cx;
        if (!(w & 0x1F))
            continue;
        CellRect(i % 7, i / 7, &r);
        wsprintf(t, "%d", w & 0x1F);
        n = lstrlen(t);
        cx = LOWORD(GetTextExtent(dc, t, n));
        CellText(&r, n, &x, &y);
        TextOut(dc, x, y, t, n);
        if (w & 0x40) {
            TextOut(dc, r.left + cxBorder, y, ">", 1);
            TextOut(dc, r.right - cxChar - 2 * cxBorder, y, "<", 1);
        }
        if (w & MARK_BOX) {
            /* (Windows 3.1's box, its GDI calls recorded: by the average
               character width, 2 pixels out at the left and above, its
               bottom line on the text's last row plus one) */
            int bw = n * cxChar + 7;
            Fill(dc, x - 2, y - 2, bw, cyBorder);
            Fill(dc, x - 2, y + cyChar, bw, cyBorder);
            Fill(dc, x - 2, y - 2, cxBorder, cyChar + 3);
            Fill(dc, x - 2 + bw - 1, y - 2, cxBorder, cyChar + 3);
        }
        if (w & MARK_PAREN) {
            /* (Windows 3.1's places, by the average character width) */
            TextOut(dc, x - cxChar - 4 * cxBorder, y, "(", 1);
            TextOut(dc, x + n * cxChar + 6 * cxBorder, y, ")", 1);
        }
        if (w & MARK_CIRCLE) {
            /* (Windows 3.1's: a small dot low in the cell's left part) */
            HBRUSH tb = CreateSolidBrush(GetSysColor(COLOR_WINDOWTEXT)), hb = SelectObject(dc, tb);
            Ellipse(dc, r.left + 12, r.bottom - 11, r.left + 16, r.bottom - 7);
            DeleteObject(SelectObject(dc, hb));
        }
        if (w & MARK_CROSS) {
            /* (Windows 3.1's: a small x near the cell's top left corner,
               its GDI calls recorded by tests/caltrace.sh) */
            MoveTo(dc, r.left + 17, r.top + 10);
            LineTo(dc, r.left + 12, r.top + 6);
            MoveTo(dc, r.left + 13, r.top + 10);
            LineTo(dc, r.left + 18, r.top + 6);
        }
        if (w & MARK_UNDER)
            /* (the box's bottom line, as Windows 3.1's) */
            Fill(dc, x - 2, y + cyChar, n * cxChar + 7, cyBorder);
        if ((w & 0x1F) == vd3Sel.wDay + 1) {
            RECT s = r;
            /* (the whole cell inside its lines) */
            s.left += cxBorder;
            s.top += cyBorder;
            InvertRect(dc, &s);
        }
    }
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(pen);
    DeleteObject(br);
    if (vfCaret) {
        int k = vdowFirst + vd3Sel.wDay;
        CellRect(k % 7, k / 7, &r);
        /* (in the cell's last row, as 3.1's) */
        SetCaretPos((r.left + r.right) / 2 - cxChar, r.bottom - cyBorder);
    }
}

void MonthCaret(BOOL fShow)
{
    if (fShow && !vfCaret) {
        CreateCaret(vhwndDisplay, NULL, 2 * cxChar, 0);
        vfCaret = TRUE;
        InvalidateRect(vhwndDisplay, NULL, FALSE);
        ShowCaret(vhwndDisplay);
    } else if (!fShow && vfCaret) {
        DestroyCaret();
        vfCaret = FALSE;
    }
}

void MonthClick(int x, int y, BOOL fDouble)
{
    int col, week;
    for (week = 0; week < vcWeeks; week++)
        for (col = 0; col < 7; col++) {
            RECT r;
            CellRect(col, week, &r);
            if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) {
                WORD w = vrgwMonth[week * 7 + col] & 0x1F;
                D3 d = vd3Sel;
                if (!w)
                    return;
                SetFocus(vhwndDisplay);
                d.wDay = w - 1;
                SelectDate(DtFromD3(&d));
                if (fDouble)
                    ShowView(TRUE);
                return;
            }
        }
}

void MonthKey(UINT vk)
{
    long dt = vdtSel;
    int mi;
    D3 d;
    switch (vk) {
    case VK_LEFT: dt -= 1; break;
    case VK_RIGHT: dt += 1; break;
    case VK_UP: dt -= 7; break;
    case VK_DOWN: dt += 7; break;
    case VK_PRIOR:
    case VK_NEXT:
        mi = vd3Sel.wYear * 12 + vd3Sel.wMonth + (vk == VK_NEXT ? 1 : -1);
        if (mi < 0 || mi > 1439)
            return;
        d.wYear = (WORD)(mi / 12);
        d.wMonth = (WORD)(mi % 12);
        d.wDay = vd3Sel.wDay;
        if (d.wDay >= DaysInMonth(d.wMonth, d.wYear))
            d.wDay = DaysInMonth(d.wMonth, d.wYear) - 1;
        SelectDate(DtFromD3(&d));
        return;
    case VK_RETURN:
        ShowView(TRUE);
        return;
    default:
        return;
    }
    if (dt < 0 || dt > (long)DTMAX)
        return;
    SelectDate((WORD)dt);
}

void MonthVScroll(int code, int pos)
{
    int mi = vd3Sel.wYear * 12 + vd3Sel.wMonth;
    D3 d;
    switch (code) {
    case SB_LINEUP: mi--; break;
    case SB_LINEDOWN: mi++; break;
    case SB_PAGEUP: mi -= 12; break;
    case SB_PAGEDOWN: mi += 12; break;
    case SB_THUMBPOSITION: mi = pos; break;
    default: return;
    }
    if (mi < 0)
        mi = 0;
    if (mi > 1439)
        mi = 1439;
    d.wYear = (WORD)(mi / 12);
    d.wMonth = (WORD)(mi % 12);
    d.wDay = vd3Sel.wDay;
    if (d.wDay >= DaysInMonth(d.wMonth, d.wYear))
        d.wDay = DaysInMonth(d.wMonth, d.wYear) - 1;
    SelectDate(DtFromD3(&d));
}
