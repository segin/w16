/**
 * @file toolbar.c
 * @brief COMMCTRL.DLL: the toolbar (class ToolbarWindow), CreateToolbar.
 *
 * Observed (CCP.EXE, obs CC1-CC3; VGA): at the top of its parent, a pixel
 * past its sides, 29 high with WS_BORDER. The buttons start 8 pixels from
 * the left and 2 down, 24 by 22, each one's right line the next one's
 * left; a separator is as wide as its iBitmap says, 8 when that was 0 (a
 * place for a control of the program's). A button: a black line with open
 * corners, highlight at the top and left, two pixels of shadow at the
 * right and bottom, its 16 by 15 picture 3 pixels in and down. Held down:
 * a shadow line at the top and left only, the picture a pixel further;
 * checked: a ground of highlight and face pixels in turn, which shows
 * where the picture has the face or the highlight colour; disabled: the
 * picture's other pixels in the shadow colour, highlight under them.
 *
 * The parent gets WM_COMMAND, wParam the toolbar's ID, lParam an item and
 * a TBN_* code: TBN_BEGINDRAG with the command when a button goes down,
 * TBN_ENDDRAG when it comes up, then (on the button) the command itself,
 * lParam 0. With CCS_ADJUSTABLE a double click beside the buttons opens
 * Customize Toolbar (custom.c), and a button dragged with Shift goes to
 * another place or, out of the bar, away (the original's loop for that
 * was not observed: its drag does not end under the test driver's mouse).
 */
#include "cc.h"

LPTBBUTTON tb_lock(LPTB t)
{
    return t->hbtn ? (LPTBBUTTON)GlobalLock(t->hbtn) : NULL;
}

void tb_unlock(LPTB t)
{
    if (t->hbtn)
        GlobalUnlock(t->hbtn);
}

/** @brief Tells the parent something.
 *  @return what it answers */
LRESULT tb_notify(LPTB t, int item, WORD code)
{
    return SendMessage(GetParent(t->hwnd), WM_COMMAND, GetDlgCtrlID(t->hwnd), MAKELONG(item, code));
}

/* ---- the buttons ---- */

BOOL tb_insert(LPTB t, int at, const TBBUTTON FAR *b)
{
    HGLOBAL h;
    LPTBBUTTON p, q;
    int i;
    if (at < 0 || at > t->n)
        at = t->n;
    if (t->n >= 1000 || !(h = cc_alloc((DWORD)(t->n + 1) * sizeof *p, (LPVOID FAR *)&p)))
        return FALSE;
    q = tb_lock(t);
    for (i = 0; i < at; i++)
        p[i] = q[i];
    p[at] = *b;
    if ((b->fsStyle & TBSTYLE_SEP) && !b->iBitmap)
        p[at].iBitmap = 8;
    for (; i < t->n; i++)
        p[i + 1] = q[i];
    tb_unlock(t);
    if (t->hbtn)
        GlobalFree(t->hbtn);
    GlobalUnlock(h);
    t->hbtn = h;
    t->n++;
    InvalidateRect(t->hwnd, NULL, TRUE);
    return TRUE;
}

BOOL tb_delete(LPTB t, int at)
{
    LPTBBUTTON p;
    if (at < 0 || at >= t->n)
        return FALSE;
    p = tb_lock(t);
    for (; at < t->n - 1; at++)
        p[at] = p[at + 1];
    tb_unlock(t);
    t->n--;
    InvalidateRect(t->hwnd, NULL, TRUE);
    return TRUE;
}

/** @brief Item i's rectangle; the item under x when i is -1.
 *  @return for i -1: the item, or -1 (past the last) */
static int layout(LPTB t, int i, int x, LPRECT r)
{
    LPTBBUTTON b = tb_lock(t);
    int k, at = 8, w, hit = -1;
    for (k = 0; k < t->n; k++) {
        if (b[k].fsState & TBSTATE_HIDDEN)
            w = 0;
        else
            w = (b[k].fsStyle & TBSTYLE_SEP) ? b[k].iBitmap : TB_CX - 1;
        if (k == i) {
            SetRect(r, at, 2, at + ((b[k].fsStyle & TBSTYLE_SEP) || !w ? w : TB_CX), 2 + TB_CY);
            break;
        }
        if (i < 0 && x >= at && x < at + w) {
            hit = k;
            break;
        }
        at += w;
    }
    tb_unlock(t);
    return hit;
}

static int find(LPTB t, int cmd)
{
    LPTBBUTTON b = tb_lock(t);
    int i;
    for (i = 0; i < t->n; i++)
        if (!(b[i].fsStyle & TBSTYLE_SEP) && b[i].idCommand == cmd)
            break;
    tb_unlock(t);
    return i < t->n ? i : -1;
}

static void redraw(LPTB t, int i)
{
    RECT r;
    layout(t, i, 0, &r);
    InvalidateRect(t->hwnd, &r, FALSE);
}

/* ---- drawing ---- */

/** @brief A button's picture.
 *  @param how 0 as it is, 1 its own pixels only (the ground shows where it
 *  has the face or highlight colour), 2 disabled */
static void picture(LPTB t, HDC dc, int x, int y, int img, int how)
{
    HDC sd, md;
    HBITMAP so, mono, mo;
    HBRUSH br, ob;
    int k = 0;
    COLORREF ot, obk;
    while (k < t->nbm && img >= t->bm[k].count)
        img -= t->bm[k++].count;
    if (k >= t->nbm || img < 0)
        return;
    sd = CreateCompatibleDC(dc);
    so = SelectObject(sd, t->bm[k].bm);
    if (how == 0) {
        BitBlt(dc, x, y, 16, 15, sd, img * 16, 0, SRCCOPY);
    } else {
        /* the mask: 1 where the ground shows */
        md = CreateCompatibleDC(dc);
        mono = CreateBitmap(16, 15, 1, 1, NULL);
        mo = SelectObject(md, mono);
        SetBkColor(sd, GetSysColor(COLOR_BTNFACE));
        BitBlt(md, 0, 0, 16, 15, sd, img * 16, 0, SRCCOPY);
        SetBkColor(sd, GetSysColor(COLOR_BTNHIGHLIGHT));
        BitBlt(md, 0, 0, 16, 15, sd, img * 16, 0, SRCPAINT);
        ot = SetTextColor(dc, RGB(0, 0, 0));
        obk = SetBkColor(dc, RGB(255, 255, 255));
        if (how == 1) {
            /* (dc xor picture) and mask, xor picture */
            BitBlt(dc, x, y, 16, 15, sd, img * 16, 0, SRCINVERT);
            BitBlt(dc, x, y, 16, 15, md, 0, 0, SRCAND);
            BitBlt(dc, x, y, 16, 15, sd, img * 16, 0, SRCINVERT);
        } else {
            br = CreateSolidBrush(GetSysColor(COLOR_BTNHIGHLIGHT));
            ob = SelectObject(dc, br);
            BitBlt(dc, x + 1, y + 1, 16, 15, md, 0, 0, 0x00B8074AL);    /* the brush where the mask is 0 */
            DeleteObject(SelectObject(dc, CreateSolidBrush(GetSysColor(COLOR_BTNSHADOW))));
            BitBlt(dc, x, y, 16, 15, md, 0, 0, 0x00B8074AL);
            DeleteObject(SelectObject(dc, ob));
        }
        SetTextColor(dc, ot);
        SetBkColor(dc, obk);
        SelectObject(md, mo);
        DeleteObject(mono);
        DeleteDC(md);
    }
    SelectObject(sd, so);
    DeleteDC(sd);
}

/** @brief One button at x, y (its line's corner). */
void tb_draw_button(LPTB t, HDC dc, int x, int y, const TBBUTTON FAR *b)
{
    BOOL down = (b->fsState & TBSTATE_PRESSED) != 0, chk = (b->fsState & TBSTATE_CHECKED) != 0;
    BOOL off = !(b->fsState & TBSTATE_ENABLED) || (b->fsState & TBSTATE_HIDDEN);
    int x1 = x + TB_CX - 1, y1 = y + TB_CY - 1, d = down || chk;
    cc_fill(dc, x + 1, y, x1, y + 1, COLOR_WINDOWFRAME);
    cc_fill(dc, x + 1, y1, x1, y1 + 1, COLOR_WINDOWFRAME);
    cc_fill(dc, x, y + 1, x + 1, y1, COLOR_WINDOWFRAME);
    cc_fill(dc, x1, y + 1, x1 + 1, y1, COLOR_WINDOWFRAME);
    if (chk && !down) {
        static const WORD pat[8] = { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA };
        HBITMAP bm = CreateBitmap(8, 8, 1, 1, (LPSTR)pat);
        HBRUSH br = CreatePatternBrush(bm);
        COLORREF ot = SetTextColor(dc, GetSysColor(COLOR_BTNFACE));
        COLORREF ob = SetBkColor(dc, GetSysColor(COLOR_BTNHIGHLIGHT));
        RECT r;
        SetRect(&r, x + 1, y + 1, x1, y1);
        FillRect(dc, &r, br);
        SetTextColor(dc, ot);
        SetBkColor(dc, ob);
        DeleteObject(br);
        DeleteObject(bm);
    } else {
        cc_fill(dc, x + 1, y + 1, x1, y1, COLOR_BTNFACE);
        if (down) {
            cc_fill(dc, x + 1, y + 1, x1, y + 2, COLOR_BTNSHADOW);
            cc_fill(dc, x + 1, y + 1, x + 2, y1, COLOR_BTNSHADOW);
        } else {
            cc_fill(dc, x + 1, y + 1, x1 - 1, y + 2, COLOR_BTNHIGHLIGHT);
            cc_fill(dc, x + 1, y + 1, x + 2, y1 - 1, COLOR_BTNHIGHLIGHT);
            cc_fill(dc, x1 - 1, y + 1, x1, y1, COLOR_BTNSHADOW);
            cc_fill(dc, x1 - 2, y + 2, x1 - 1, y1, COLOR_BTNSHADOW);
            cc_fill(dc, x + 1, y1 - 1, x1, y1, COLOR_BTNSHADOW);
            cc_fill(dc, x + 2, y1 - 2, x1, y1 - 1, COLOR_BTNSHADOW);
        }
    }
    picture(t, dc, x + 3 + d, y + 3 + d, b->iBitmap, off ? 2 : chk && !down ? 1 : 0);
}

static void paint(LPTB t)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(t->hwnd, &ps);
    LPTBBUTTON b = tb_lock(t);
    TBBUTTON one;
    RECT r;
    int i;
    for (i = 0; i < t->n; i++) {
        if ((b[i].fsStyle & TBSTYLE_SEP) || (b[i].fsState & TBSTATE_HIDDEN))
            continue;
        layout(t, i, 0, &r);
        one = b[i];
        if (i == t->pressed && t->in)
            one.fsState |= TBSTATE_PRESSED;
        tb_draw_button(t, dc, r.left, r.top, &one);
    }
    tb_unlock(t);
    EndPaint(t->hwnd, &ps);
}

static void place(LPTB t)
{
    LONG st = GetWindowLong(t->hwnd, GWL_STYLE);
    HWND par = GetParent(t->hwnd);
    RECT c;
    int b = (st & WS_BORDER) ? 1 : 0, ht = TB_CY + 5 + 2 * b;
    if (!par || (st & CCS_NORESIZE))
        return;
    GetClientRect(par, &c);
    SetWindowPos(t->hwnd, NULL, -b, (st & 3) == CCS_BOTTOM ? c.bottom + b - ht : -b, c.right + 2 * b, ht,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

/* ---- the state kept in an INI file ---- */

#define MAXKNOWN    200                 /* buttons a restore chooses from */

/** @brief Saves the buttons' commands or makes them again: NumButtons (a
 *  word) and ToolbarWindow (a word each, FFFFh a separator, FFFEh a hidden
 *  one). The program names the buttons it has (TBN_ADJUSTINFO, once
 *  through); one it does not name but that is on the bar is kept too, and
 *  one nobody knows is left out (obs CC3).
 *  @param where { section, file }
 *  @return whether it worked */
static LRESULT saverestore(LPTB t, BOOL save, LPCSTR FAR *where)
{
    LPWORD ids;
    WORD n = t->n;
    int i, k, have = 0;
    BOOL ok;
    TBBUTTON b;
    LPTBBUTTON p, all;
    if (!save && (!GetPrivateProfileStruct(where[0], "NumButtons", &n, sizeof n, where[1]) || n > 1000))
        return FALSE;
    if (!cc_alloc(2UL * n + 2, (LPVOID FAR *)&ids))
        return FALSE;
    if (save) {
        p = tb_lock(t);
        for (i = 0; i < t->n; i++)
            ids[i] = !(p[i].fsStyle & TBSTYLE_SEP) ? p[i].idCommand :
                     (p[i].fsState & TBSTATE_HIDDEN) ? 0xFFFE : 0xFFFF;
        tb_unlock(t);
        ok = WritePrivateProfileStruct(where[0], "NumButtons", &n, sizeof n, where[1]) &&
             WritePrivateProfileStruct(where[0], "ToolbarWindow", ids, 2 * n, where[1]);
        cc_free(ids);
        return ok;
    }
    ok = GetPrivateProfileStruct(where[0], "ToolbarWindow", ids, 2 * n, where[1]);
    if (ok && cc_alloc((DWORD)MAXKNOWN * sizeof *all, (LPVOID FAR *)&all)) {
        tb_notify(t, 0, TBN_BEGINADJUST);
        for (k = 0;; k++) {
            HGLOBAL g = LOWORD(tb_notify(t, k, TBN_ADJUSTINFO));
            if (!g || !(p = (LPTBBUTTON)GlobalLock(g)))
                break;
            if (have < MAXKNOWN)
                all[have++] = *p;
            GlobalUnlock(g);
        }
        p = tb_lock(t);
        for (i = 0; i < t->n && have < MAXKNOWN; i++)
            all[have++] = p[i];
        tb_unlock(t);
        while (t->n)
            tb_delete(t, t->n - 1);
        for (i = 0; i < (int)n; i++) {
            if (ids[i] >= 0xFFFE) {
                b.iBitmap = b.idCommand = 0;
                b.fsState = ids[i] == 0xFFFE ? TBSTATE_HIDDEN : TBSTATE_ENABLED;
                b.fsStyle = TBSTYLE_SEP;
                b.iString = -1;
                tb_insert(t, -1, &b);
                continue;
            }
            for (k = 0; k < have; k++)
                if (!(all[k].fsStyle & TBSTYLE_SEP) && (WORD)all[k].idCommand == ids[i]) {
                    tb_insert(t, -1, &all[k]);
                    break;
                }
        }
        cc_free(all);
        tb_notify(t, 0, TBN_ENDADJUST);
    }
    cc_free(ids);
    return ok;
}

/* ---- the mouse ---- */

/** @brief Checks button i as a click does: one of a group alone (a group:
 *  buttons side by side that can be checked, the first of which need not
 *  have TBSTYLE_GROUP: obs CC2). */
static void click_check(LPTB t, int i)
{
    LPTBBUTTON b = tb_lock(t);
    if (b[i].fsStyle & TBSTYLE_CHECK) {
        if (b[i].fsStyle & TBSTYLE_GROUP) {
            int k = i;
            while (k > 0 && (b[k - 1].fsStyle & TBSTYLE_CHECK))
                k--;
            for (; k < t->n && (b[k].fsStyle & TBSTYLE_CHECK); k++)
                if (k != i && (b[k].fsState & TBSTATE_CHECKED)) {
                    b[k].fsState &= ~TBSTATE_CHECKED;
                    redraw(t, k);
                }
            b[i].fsState |= TBSTATE_CHECKED;
        } else {
            b[i].fsState ^= TBSTATE_CHECKED;
        }
    }
    tb_unlock(t);
}

/** @brief A button let go after a drag with Shift: to its new place, or
 *  away when let go outside the bar. */
static void drag_end(LPTB t, int x, int y)
{
    int from = t->drag, to;
    RECT c;
    TBBUTTON b;
    LPTBBUTTON p;
    t->drag = -1;
    ReleaseCapture();
    if (from >= t->n)
        return;
    GetClientRect(t->hwnd, &c);
    p = tb_lock(t);
    b = p[from];
    tb_unlock(t);
    if (y < -8 || y > c.bottom + 8 || x < -8) {
        tb_delete(t, from);
    } else {
        to = layout(t, -1, x, NULL);
        if (to < 0)
            to = t->n;
        if (to == from || to == from + 1 || !tb_notify(t, to, TBN_QUERYINSERT))
            return;
        tb_delete(t, from);
        tb_insert(t, to > from ? to - 1 : to, &b);
    }
    tb_notify(t, (int)t->hwnd, TBN_TOOLBARCHANGE);
}

static LRESULT set_state(LPTB t, int cmd, BYTE bit, BOOL on)
{
    int i = find(t, cmd);
    LPTBBUTTON b;
    BYTE was;
    if (i < 0)
        return FALSE;
    b = tb_lock(t);
    was = b[i].fsState;
    b[i].fsState = on ? was | bit : was & ~bit;
    if (b[i].fsState != was) {
        if (bit == TBSTATE_HIDDEN)
            InvalidateRect(t->hwnd, NULL, TRUE);
        else
            redraw(t, i);
    }
    tb_unlock(t);
    return TRUE;
}

LRESULT CCAPI ToolbarWndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    LPTB t = (LPTB)GetWindowLong(h, 0);
    LPTBBUTTON b;
    int i, x = (int)LOWORD(l), y = (int)HIWORD(l);
    LRESULT v;
    if (!t && m != WM_NCCREATE)
        return DefWindowProc(h, m, w, l);
    switch (m) {
    case WM_NCCREATE:
        if (!cc_alloc(sizeof *t, (LPVOID FAR *)&t))
            return FALSE;
        t->hwnd = h;
        t->pressed = t->drag = -1;
        SetWindowLong(h, 0, (LONG)t);
        break;
    case WM_CREATE:
    case WM_SIZE:
        place(t);
        if (m == WM_CREATE)
            return 0;
        break;
    case WM_DESTROY:
        for (i = 0; i < t->nbm; i++)
            if (t->bm[i].own)
                DeleteObject(t->bm[i].bm);
        if (t->hbtn)
            GlobalFree(t->hbtn);
        if (t->strings)
            GlobalFree(t->strings);
        SetWindowLong(h, 0, 0);
        cc_free(t);
        return 0;
    case WM_PAINT:
        paint(t);
        return 0;
    case WM_COMMAND:
    case WM_DRAWITEM:
    case WM_MEASUREITEM:
    case WM_COMPAREITEM:
    case WM_DELETEITEM:
    case WM_VKEYTOITEM:
    case WM_CHARTOITEM:
        /* a control the program put on the bar: its parent's */
        return SendMessage(GetParent(h), m, w, l);
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONDOWN:
        i = layout(t, -1, x, NULL);
        if (y < 2 || y >= 2 + TB_CY)
            i = -1;
        b = tb_lock(t);
        if (i >= 0 && (b[i].fsStyle & TBSTYLE_SEP))
            i = -1;
        if (i < 0) {
            tb_unlock(t);
            if (m == WM_LBUTTONDBLCLK && (GetWindowLong(h, GWL_STYLE) & CCS_ADJUSTABLE))
                tb_customize(t);
            return 0;
        }
        x = b[i].idCommand;
        y = b[i].fsState & TBSTATE_ENABLED;
        tb_unlock(t);
        if ((w & MK_SHIFT) && (GetWindowLong(h, GWL_STYLE) & CCS_ADJUSTABLE)) {
            if (tb_notify(t, i, TBN_QUERYDELETE)) {
                t->drag = i;
                SetCapture(h);
            }
            return 0;
        }
        t->pressed = i;
        t->in = y != 0;
        SetCapture(h);
        redraw(t, i);
        UpdateWindow(h);
        tb_notify(t, x, TBN_BEGINDRAG);
        return 0;
    case WM_MOUSEMOVE:
        if (t->pressed >= 0) {
            BOOL in;
            RECT r;
            layout(t, t->pressed, 0, &r);
            b = tb_lock(t);
            in = PtInRect(&r, MAKEPOINT(l)) && (b[t->pressed].fsState & TBSTATE_ENABLED);
            tb_unlock(t);
            if (in != t->in) {
                t->in = in;
                redraw(t, t->pressed);
            }
        }
        return 0;
    case WM_LBUTTONUP:
        if (t->drag >= 0) {
            drag_end(t, x, y);
            return 0;
        }
        if (t->pressed >= 0) {
            BOOL in = t->in;
            i = t->pressed;
            t->pressed = -1;
            ReleaseCapture();
            b = tb_lock(t);
            x = b[i].idCommand;
            tb_unlock(t);
            redraw(t, i);
            tb_notify(t, x, TBN_ENDDRAG);
            if (in) {
                click_check(t, i);
                SendMessage(GetParent(h), WM_COMMAND, x, 0);
            }
        }
        return 0;
    case WM_CANCELMODE:
        if (t->pressed >= 0 || t->drag >= 0) {
            t->pressed = t->drag = -1;
            ReleaseCapture();
            InvalidateRect(h, NULL, FALSE);
        }
        break;
    case TB_ENABLEBUTTON:
        return set_state(t, w, TBSTATE_ENABLED, LOWORD(l));
    case TB_CHECKBUTTON:
        return set_state(t, w, TBSTATE_CHECKED, LOWORD(l));
    case TB_PRESSBUTTON:
        return set_state(t, w, TBSTATE_PRESSED, LOWORD(l));
    case TB_HIDEBUTTON:
        return set_state(t, w, TBSTATE_HIDDEN, LOWORD(l));
    case TB_ISBUTTONENABLED:
    case TB_ISBUTTONCHECKED:
    case TB_ISBUTTONPRESSED:
    case TB_ISBUTTONHIDDEN:
    case TB_GETSTATE:
        i = find(t, w);
        if (i < 0)
            return m == TB_GETSTATE ? -1 : 0;
        b = tb_lock(t);
        v = b[i].fsState;
        tb_unlock(t);
        return m == TB_GETSTATE ? v :
               v & (m == TB_ISBUTTONENABLED ? TBSTATE_ENABLED : m == TB_ISBUTTONCHECKED ? TBSTATE_CHECKED :
                    m == TB_ISBUTTONPRESSED ? TBSTATE_PRESSED : TBSTATE_HIDDEN);
    case TB_SETSTATE:
        i = find(t, w);
        if (i < 0)
            return FALSE;
        b = tb_lock(t);
        if (b[i].fsState != LOBYTE(l)) {
            BOOL all = (b[i].fsState ^ LOBYTE(l)) & TBSTATE_HIDDEN;
            b[i].fsState = LOBYTE(l);
            if (all)
                InvalidateRect(h, NULL, TRUE);
            else
                redraw(t, i);
        }
        tb_unlock(t);
        return TRUE;
    case TB_ADDBITMAP: {
        TBBITMAPS FAR *q = &t->bm[t->nbm];
        if (t->nbm >= sizeof t->bm / sizeof t->bm[0])
            return -1;
        if (LOWORD(l)) {
            q->bm = CreateMappedBitmap((HINSTANCE)LOWORD(l), HIWORD(l), 0, NULL, 0);
            q->own = TRUE;
        } else {
            /* (one it has already: that one's place) */
            for (i = 0, v = 0; i < t->nbm; v += t->bm[i++].count)
                if (t->bm[i].bm == (HBITMAP)HIWORD(l))
                    return v;
            q->bm = (HBITMAP)HIWORD(l);
            q->own = FALSE;
        }
        if (!q->bm)
            return -1;
        q->count = w;
        for (i = 0, v = 0; i < t->nbm; i++)
            v += t->bm[i].count;
        t->nbm++;
        return v;
    }
    case TB_ADDBUTTONS:
        for (i = 0; i < (int)w; i++)
            if (!tb_insert(t, -1, (LPTBBUTTON)l + i))
                return FALSE;
        return TRUE;
    case TB_INSERTBUTTON:
        return tb_insert(t, w, (LPTBBUTTON)l);
    case TB_DELETEBUTTON:
        return tb_delete(t, w);
    case TB_GETBUTTON:
        if ((int)w < 0 || (int)w >= t->n)
            return FALSE;
        b = tb_lock(t);
        *(LPTBBUTTON)l = b[w];
        tb_unlock(t);
        return TRUE;
    case TB_BUTTONCOUNT:
        return t->n;
    case TB_COMMANDTOINDEX:
        return find(t, w);
    case TB_SAVERESTORE:
        return saverestore(t, w != 0, (LPCSTR FAR *)l);
    case TB_CUSTOMIZE:
        tb_customize(t);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

/** @brief A toolbar with its buttons.
 *  @param nbm how many pictures the bitmap has  @param inst, id its
 *  resource (inst 0: id a bitmap handle, which stays the program's) */
HWND CCAPI CreateToolbar(HWND parent, DWORD style, WORD wid, int nbm, HINSTANCE inst, WORD id,
                         LPTBBUTTON b, int n)
{
    HWND h = CreateWindow("ToolbarWindow", NULL, WS_CHILD | style, 0, 0, 0, 0, parent, (HMENU)wid, cc_inst, NULL);
    if (h) {
        SendMessage(h, TB_ADDBITMAP, nbm, MAKELONG(inst, id));
        SendMessage(h, TB_ADDBUTTONS, n, (LPARAM)b);
    }
    return h;
}
