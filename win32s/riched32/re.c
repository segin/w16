/**
 * @file re.c
 * @brief w16's RICHED32: the DLL and the RICHEDIT class: its messages and
 *        what it tells its parent.
 *
 * The class as 3.1's Win32s registers it (W32RE): RICHEDIT, global,
 * CS_DBLCLKS and CS_PARENTDC, 4 window bytes, no cursor (the control sets
 * the I-beam), COLOR_WINDOW + 1. A new control: no event mask, a limit of
 * 32767, EM_GETOPTIONS the style's ECO_ bits, not modified, WM_GETFONT 0.
 * What the parent gets, as 3.1's sends it (W32RE): for text changed,
 * EN_REQUESTRESIZE, EN_SELCHANGE, then WM_COMMAND EN_CHANGE; for a format
 * set, EN_REQUESTRESIZE then EN_CHANGE; a whole EM_STREAMIN first empties
 * the text (EN_REQUESTRESIZE, EN_SELCHANGE, EN_UPDATE) then reads it (the
 * three of a change; its EN_SELCHANGEs, and WM_SETTEXT's, only when the
 * selection was not 0-0 already); EN_UPDATE before painting; each only
 * when the event mask has it. EM_EXSETSEL answers the selection's end, EM_SETCHARFORMAT
 * the characters set, EM_SETPARAFORMAT the paragraphs' length, WM_SETTEXT
 * leaves the control modified (EM_GETMODIFY -1), EM_GETCHARFORMAT of the
 * default answers 0 with a mask of 0, EM_SETBKGNDCOLOR the colour before.
 */
#include "re.h"

HINSTANCE re_inst;

#define RE_DATA(h) ((RE *)GetWindowLongA((h), 0))
#define ECO_STYLE (ECO_AUTOVSCROLL | ECO_AUTOHSCROLL | ECO_NOHIDESEL | ECO_READONLY | ECO_WANTRETURN | \
                   ECO_SAVESEL | ECO_SELECTIONBAR | ECO_VERTICAL)

/* ---- the parent told ---- */

static LRESULT to_parent_notify(RE *e, UINT code, NMHDR *n)
{
    n->hwndFrom = e->h;
    n->idFrom = (UINT)GetWindowLongA(e->h, GWL_ID);
    n->code = code;
    return SendMessageA(GetParent(e->h), WM_NOTIFY, n->idFrom, (LPARAM)n);
}

static void to_parent_command(RE *e, UINT code)
{
    SendMessageA(GetParent(e->h), WM_COMMAND, MAKEWPARAM(GetWindowLongA(e->h, GWL_ID), code), (LPARAM)e->h);
}

/**
 * @brief EN_REQUESTRESIZE: the window's rectangle in its parent, as high as
 *        the text needs.
 */
static void request_resize(RE *e)
{
    REQRESIZE r;
    RECT w, c;
    if (!(e->mask & ENM_REQUESTRESIZE))
        return;
    re_layout(e);
    GetWindowRect(e->h, &w);
    GetClientRect(e->h, &c);
    MapWindowPoints(HWND_DESKTOP, GetParent(e->h), (POINT *)&w, 2);
    r.rc = w;
    r.rc.bottom = w.top + e->dochigh + e->fmt.top + (c.bottom - e->fmt.bottom) +
                  ((w.bottom - w.top) - (c.bottom - c.top));
    to_parent_notify(e, EN_REQUESTRESIZE, &r.nmhdr);
}

void re_notify_sel(RE *e)
{
    SELCHANGE s;
    if (!(e->mask & ENM_SELCHANGE))
        return;
    s.chrg.cpMin = e->selmin;
    s.chrg.cpMax = e->selmax;
    s.seltyp = e->selmin == e->selmax ? SEL_EMPTY : (e->selmax - e->selmin > 1 ? SEL_TEXT | SEL_MULTICHAR : SEL_TEXT);
    to_parent_notify(e, EN_SELCHANGE, &s.nmhdr);
}

void re_notify_change(RE *e, BOOL selchange)
{
    request_resize(e);
    if (selchange)
        re_notify_sel(e);
    if (e->mask & ENM_CHANGE)
        to_parent_command(e, EN_CHANGE);
}

void re_notify_format(RE *e)
{
    request_resize(e);
    if (e->mask & ENM_CHANGE)
        to_parent_command(e, EN_CHANGE);
}

/* ---- the selection ---- */

/**
 * @brief Sets the selection (a the anchor, b the end that moves).
 */
void re_set_sel(RE *e, LONG a, LONG b, BOOL notify)
{
    LONG oa = e->selmin, ob = e->selmax;
    if (a < 0)
        a = 0;
    if (b < 0 || b > e->len)
        b = e->len;
    if (a > e->len)
        a = e->len;
    a = doc_snap(e, a);
    b = doc_snap(e, b);
    e->anchor = a;
    e->selmin = a < b ? a : b;
    e->selmax = a < b ? b : a;
    if (e->selmin != oa || e->selmax != ob) {
        e->inscf = 0xFFFF;
        if (oa != ob || e->selmin != e->selmax)
            re_invalidate(e);
        if (notify)
            re_notify_sel(e);
    }
    re_caret(e);
}

static LONG sel_caret(RE *e)
{
    return e->selmin == e->anchor ? e->selmax : e->selmin;
}

/**
 * @brief After an edit: the layout, scroll bars, caret, painting.
 */
static void changed(RE *e)
{
    e->dirty = TRUE;
    re_layout(e);
    re_scrollbars(e);
    re_scroll_to_caret(e);
    re_invalidate(e);
    re_caret(e);
}

/**
 * @brief Replaces the selection with text (the insertion format), the
 *        caret after it.
 */
static BOOL replace_sel(RE *e, const char *s, LONG n, BOOL undoable, BOOL typing)
{
    LONG a = e->selmin, before = e->len;
    WORD cf = doc_inscf(e);
    if (!doc_replace(e, a, e->selmax, s, n, 0, 0, cf, undoable, typing))
        return FALSE;
    {
        /* after what went in: a, plus the growth, plus what went out */
        LONG out = (e->selmax < before - 2 ? e->selmax : before - 2) - a;
        LONG caret = a + (e->len - before) + (out > 0 ? out : 0);
        e->selmin = e->selmax = e->anchor = doc_snap(e, caret > e->len - 2 ? e->len - 2 : caret);
    }
    e->inscf = 0xFFFF;
    changed(e);
    re_notify_change(e, TRUE);
    return TRUE;
}

/**
 * @brief An OLE object put in (IRichEditOle::InsertObject): a space of its
 *        own at cp (-1: the selection, replaced), the caret after it
 *        (W32RO: 8-8 after one at 7).
 */
BOOL re_insert_object(RE *e, LONG cp, const REOBJ *o)
{
    REOBJ b = *o;
    LONG a = cp < 0 ? e->selmin : doc_snap(e, cp), z = cp < 0 ? e->selmax : a;
    if (a > doc_textlen(e))
        a = z = doc_textlen(e);
    if (!doc_replace(e, a, z, " ", 1, 0, 0, doc_inscf(e), TRUE, FALSE))
        return FALSE;
    b.cp = a;
    if (!re_obj_add(e, &b)) {
        doc_replace(e, a, a + 1, "", 0, 0, 0, e->defcf, FALSE, FALSE);
        return FALSE;
    }
    e->selmin = e->selmax = e->anchor = a + 1;
    e->inscf = 0xFFFF;
    changed(e);
    re_notify_change(e, TRUE);
    return TRUE;
}

/* ---- the clipboard ---- */

static UINT cf_rtf(void)
{
    static UINT f;
    if (!f)
        f = RegisterClipboardFormatA(CF_RTF);
    return f;
}

static void copy(RE *e)
{
    HGLOBAL t, r;
    LONG a = e->selmin, b = e->selmax > doc_textlen(e) ? doc_textlen(e) : e->selmax;
    if (a >= b || !OpenClipboard(e->h))
        return;
    EmptyClipboard();
    t = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, b - a + 1);
    if (t) {
        char *p = GlobalLock(t);
        memcpy(p, e->txt + a, b - a);
        p[b - a] = 0;
        GlobalUnlock(t);
        SetClipboardData(CF_TEXT, t);
    }
    r = rtf_to_global(e, a, b);
    if (r)
        SetClipboardData(cf_rtf(), r);
    CloseClipboard();
}

static void paste(RE *e, UINT fmt)
{
    HGLOBAL g;
    if (e->readonly || !OpenClipboard(e->h))
        return;
    if ((!fmt || fmt == cf_rtf()) && (g = GetClipboardData(cf_rtf())) != 0) {
        const char *p = GlobalLock(g);
        LONG a = e->selmin, before = e->len;
        if (p) {
            rtf_from_string(e, p, e->selmin, e->selmax);
            GlobalUnlock(g);
            e->selmin = e->selmax = e->anchor = doc_snap(e, a + (e->len - before) + (e->selmax - a));
            changed(e);
            re_notify_change(e, TRUE);
        }
    } else if ((!fmt || fmt == CF_TEXT) && (g = GetClipboardData(CF_TEXT)) != 0) {
        const char *p = GlobalLock(g);
        if (p) {
            replace_sel(e, p, lstrlenA(p), TRUE, FALSE);
            GlobalUnlock(g);
        }
    }
    CloseClipboard();
}

/* ---- keys ---- */

static int line_of_caret(RE *e)
{
    return re_line_of(e, sel_caret(e));
}

/**
 * @brief Moves the caret (Shift: the selection's end) to cp.
 */
static void move_to(RE *e, LONG cp, BOOL shift)
{
    re_set_sel(e, shift ? e->anchor : cp, cp, TRUE);
    re_scroll_to_caret(e);
}

static LONG line_end_cp(RE *e, int k)
{
    const LINE *l = &e->lines[k];
    LONG z = l->cp + l->n;
    if (z > l->cp && e->txt[z - 1] == '\n')
        z -= 2;
    return z;
}

static void key(RE *e, UINT vk)
{
    BOOL shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0;
    LONG c = sel_caret(e);
    int k, x, y;
    re_layout(e);
    switch (vk) {
    case VK_LEFT:
        if (!shift && e->selmin != e->selmax)
            c = e->selmin;
        else if (ctrl)
            c = doc_wordbreak(e, WB_MOVEWORDLEFT, c);
        else if (c > 0)
            c = c >= 2 && e->txt[c - 1] == '\n' ? c - 2 : c - 1;
        move_to(e, c, shift);
        break;
    case VK_RIGHT:
        if (!shift && e->selmin != e->selmax)
            c = e->selmax;
        else if (ctrl)
            c = doc_wordbreak(e, WB_MOVEWORDRIGHT, c);
        else if (c < e->len - 2)
            c = e->txt[c] == '\r' ? c + 2 : c + 1;
        move_to(e, c, shift);
        break;
    case VK_UP:
    case VK_DOWN:
    case VK_PRIOR:
    case VK_NEXT: {
        int vis = e->fmt.bottom - e->fmt.top;
        k = line_of_caret(e);
        re_pos_of(e, c, &x, &y);
        if (e->caretx < 0)
            e->caretx = x;
        if (vk == VK_UP)
            y -= 1;
        else if (vk == VK_DOWN)
            y += e->lines[k].h;
        else if (vk == VK_PRIOR)
            y -= vis;
        else
            y += vis;
        if ((vk == VK_PRIOR || vk == VK_NEXT) && e->dochigh <= vis) {
            /* nothing to scroll: the text's start or end (W32RE on 3.1) */
            c = vk == VK_PRIOR ? 0 : doc_textlen(e);
            re_set_sel(e, shift ? e->anchor : c, c, TRUE);
            e->caretx = -1;
            return;
        }
        if (vk == VK_PRIOR || vk == VK_NEXT) {
            int old = e->yoff;
            e->yoff += vk == VK_PRIOR ? -vis : vis;
            if (e->yoff > e->dochigh - vis)
                e->yoff = e->dochigh - vis;
            if (e->yoff < 0)
                e->yoff = 0;
            y += old - e->yoff;
            if (e->yoff != old)
                re_invalidate(e);
        }
        if (y < e->fmt.top - e->yoff)
            y = e->fmt.top - e->yoff;
        x = e->caretx;
        c = re_cp_at(e, x, y);
        re_set_sel(e, shift ? e->anchor : c, c, TRUE);
        re_scroll_to_caret(e);
        re_scrollbars(e);
        return;                         /* (the column kept) */
    }
    case VK_HOME:
        c = ctrl ? 0 : e->lines[line_of_caret(e)].cp;
        move_to(e, c, shift);
        break;
    case VK_END:
        c = ctrl ? doc_textlen(e) : line_end_cp(e, line_of_caret(e));
        move_to(e, c, shift);
        break;
    case VK_DELETE:
        if (e->readonly)
            break;
        if (shift) {
            copy(e);
            replace_sel(e, "", 0, TRUE, FALSE);
        } else if (e->selmin != e->selmax)
            replace_sel(e, "", 0, TRUE, FALSE);
        else if (e->selmin < doc_textlen(e)) {
            e->selmax = e->txt[e->selmin] == '\r' ? e->selmin + 2 : e->selmin + 1;
            replace_sel(e, "", 0, TRUE, FALSE);
        }
        break;
    case VK_INSERT:
        if (ctrl)
            copy(e);
        else if (shift)
            paste(e, 0);
        break;
    case VK_BACK:
        if (e->readonly)
            break;
        if (e->selmin == e->selmax) {
            if (!e->selmin)
                break;
            e->selmin = e->selmin >= 2 && e->txt[e->selmin - 1] == '\n' ? e->selmin - 2 : e->selmin - 1;
            e->anchor = e->selmin;
        }
        replace_sel(e, "", 0, TRUE, FALSE);
        break;
    case 'C':
    case 'V':
    case 'X':
    case 'Z':
        if (!ctrl)
            return;
        if (vk == 'C')
            copy(e);
        else if (vk == 'V')
            paste(e, 0);
        else if (vk == 'X') {
            if (!e->readonly) {
                copy(e);
                replace_sel(e, "", 0, TRUE, FALSE);
            }
        } else if (!e->readonly && doc_undo(e)) {
            changed(e);
            re_notify_change(e, TRUE);
        }
        break;
    default:
        return;
    }
    e->caretx = -1;
}

static void chr(RE *e, UINT ch)
{
    char c = (char)ch;
    /* (control characters as characters are nothing, Enter and Tab but:
       Backspace and Ctrl+C, V, X, Z are keys, W32RE on 3.1) */
    switch (ch) {
    case 13:
        if (e->readonly || !(e->style & ES_MULTILINE))
            return;
        replace_sel(e, "\r\n", 2, TRUE, TRUE);
        return;
    case 9:
        if (e->readonly || !(e->style & ES_MULTILINE))
            return;
        replace_sel(e, "\t", 1, TRUE, TRUE);
        return;
    }
    if (ch < 32 || e->readonly)
        return;
    replace_sel(e, &c, 1, TRUE, TRUE);
    e->caretx = -1;
}

/* ---- the formatting rectangle and scrolling ---- */

static void default_rect(RE *e)
{
    RECT c;
    if (e->fmtset)
        return;
    GetClientRect(e->h, &c);
    SetRect(&e->fmt, c.left + 3, c.top + 4, c.right - 3, c.bottom - 3);
    e->dirty = TRUE;
}

static void vscroll(RE *e, UINT code, int pos)
{
    int vis = e->fmt.bottom - e->fmt.top, old = e->yoff, k = re_line_of(e, re_cp_at(e, 0, e->fmt.top));
    int line = e->nlines ? e->lines[k].h : 16;
    switch (code) {
    case SB_LINEUP: e->yoff -= line; break;
    case SB_LINEDOWN: e->yoff += line; break;
    case SB_PAGEUP: e->yoff -= vis; break;
    case SB_PAGEDOWN: e->yoff += vis; break;
    case SB_TOP: e->yoff = 0; break;
    case SB_BOTTOM: e->yoff = e->dochigh - vis; break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION: e->yoff = pos; break;
    default: return;
    }
    if (e->yoff > e->dochigh - vis)
        e->yoff = e->dochigh - vis;
    if (e->yoff < 0)
        e->yoff = 0;
    if (e->yoff != old) {
        re_scrollbars(e);
        re_invalidate(e);
        re_caret(e);
        if (e->mask & ENM_SCROLL)
            to_parent_command(e, EN_VSCROLL);
    }
}

/* ---- finding ---- */

static BOOL same_char(char a, char b, BOOL mcase)
{
    if (a == b)
        return TRUE;
    if (mcase)
        return FALSE;
    return (char)(DWORD)CharUpperA((LPSTR)(DWORD)(BYTE)a) == (char)(DWORD)CharUpperA((LPSTR)(DWORD)(BYTE)b);
}

static LONG find(RE *e, UINT flags, LONG a, LONG b, const char *s, LONG *endp)
{
    LONG n = lstrlenA(s), i, j;
    if (b < 0 || b > doc_textlen(e))
        b = doc_textlen(e);
    if (a < 0)
        a = 0;
    for (i = a; i + n <= b; i++) {
        for (j = 0; j < n && same_char(e->txt[i + j], s[j], (flags & FR_MATCHCASE) != 0); j++)
            ;
        if (j < n)
            continue;
        if (flags & FR_WHOLEWORD) {
            BOOL l = i == 0 || !IsCharAlphaNumericA(e->txt[i - 1]);
            BOOL r = i + n >= e->len || !IsCharAlphaNumericA(e->txt[i + n]);
            if (!l || !r)
                continue;
        }
        if (endp)
            *endp = i + n;
        return i;
    }
    return -1;
}

/* ---- the window procedure ---- */

static LRESULT CALLBACK re_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    RE *e = RE_DATA(h);
    if (m == WM_NCCREATE) {
        CREATESTRUCTA *cs = (CREATESTRUCTA *)l;
        e = re_alloc(sizeof *e);
        if (!e || !doc_init(e))
            return FALSE;
        e->h = h;
        e->style = cs->style;
        e->limit = 0x7FFF;
        e->bksys = TRUE;
        e->bk = GetSysColor(COLOR_WINDOW);
        e->readonly = (cs->style & ES_READONLY) != 0;
        e->hidesel = !(cs->style & ES_NOHIDESEL);
        e->options = cs->style & ECO_STYLE;
        e->caretx = -1;
        e->dirty = TRUE;
        SetWindowLongA(h, 0, (LONG)e);
        /* the scroll bars come when the text needs them */
        if (!(cs->style & ES_DISABLENOSCROLL))
            SetWindowLongA(h, GWL_STYLE, cs->style & ~(WS_VSCROLL | WS_HSCROLL));
        if (cs->lpszName && HIWORD((DWORD)cs->lpszName) && cs->lpszName[0]) {
            doc_replace(e, 0, 0, cs->lpszName, lstrlenA(cs->lpszName), 0, 0, e->defcf, FALSE, FALSE);
            e->modified = FALSE;
        }
        return DefWindowProcA(h, m, w, l);
    }
    if (!e)
        return DefWindowProcA(h, m, w, l);
    switch (m) {
    case WM_CREATE:
    case WM_SIZE:
        default_rect(e);
        re_layout(e);
        re_scrollbars(e);
        re_invalidate(e);
        return 0;
    case WM_NCDESTROY:
        re_fonts_clear(e);
        re_free(e->fonts);
        re_free(e->lines);
        doc_done(e);
        re_free(e);
        SetWindowLongA(h, 0, 0);
        break;
    case WM_GETDLGCODE:
        return DLGC_WANTCHARS | DLGC_WANTARROWS | DLGC_HASSETSEL |
               ((e->style & ES_MULTILINE) ? DLGC_WANTALLKEYS : 0);
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc;
        if (e->mask & ENM_UPDATE)
            to_parent_command(e, EN_UPDATE);
        dc = BeginPaint(h, &ps);
        re_paint(e, dc, &ps.rcPaint);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SETFOCUS:
        e->focus = TRUE;
        re_caret(e);
        if (e->selmin != e->selmax)
            re_invalidate(e);
        to_parent_command(e, EN_SETFOCUS);
        return 0;
    case WM_KILLFOCUS:
        e->focus = FALSE;
        DestroyCaret();
        if (e->selmin != e->selmax && e->hidesel)
            re_invalidate(e);
        to_parent_command(e, EN_KILLFOCUS);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            SetCursor(LoadCursorA(NULL, IDC_IBEAM));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN: {
        LONG cp;
        RECT cl;
        POINT pt;
        /* (a click outside the client area is nothing: W32RE on 3.1) */
        GetClientRect(h, &cl);
        pt.x = (short)LOWORD(l);
        pt.y = (short)HIWORD(l);
        if (!PtInRect(&cl, pt))
            return 0;
        if (GetFocus() != h)
            SetFocus(h);
        if (e->nobjs) {
            RECT orc;
            REOBJ *o = re_obj_hit(e, pt.x, pt.y, &orc);
            if (o)
                re_obj_press(o);
        }
        cp = re_cp_at(e, (short)LOWORD(l), (short)HIWORD(l));
        if ((w & MK_SHIFT) && e->dragmode == 1 && cp > e->anchor) {
            /* after a double-click, Shift extends by words: to the end of
               the run at cp, and a paragraph mark it reaches with it, CR
               and LF (W32RE on 3.1: at the document's own mark, past it) */
            LONG z = cp;
            if (z < e->len && e->txt[z] != '\r') {
                int sp = e->txt[z] == ' ' || e->txt[z] == '\t';
                while (z < e->len && e->txt[z] != '\r' && ((e->txt[z] == ' ' || e->txt[z] == '\t') == sp))
                    z++;
            }
            if (z < e->len && e->txt[z] == '\r')
                z += 2;
            re_set_sel(e, e->anchor, z, TRUE);
            SetCapture(h);
            e->capture = TRUE;
            e->caretx = -1;
            return 0;
        }
        re_set_sel(e, (w & MK_SHIFT) ? e->anchor : cp, cp, TRUE);
        SetCapture(h);
        e->capture = TRUE;
        e->dragmode = 0;
        e->caretx = -1;
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        LONG cp = re_cp_at(e, (short)LOWORD(l), (short)HIWORD(l)), a, b;
        if (e->nobjs) {
            /* on an object: its primary verb, then the object alone
               selected (W32RO on 3.1: DoVerb with the message, whatever
               it answers) */
            RECT orc;
            REOBJ *o = re_obj_hit(e, (short)LOWORD(l), (short)HIWORD(l), &orc);
            if (o) {
                MSG mm;
                LONG ocp = o->cp;
                DWORD pos = GetMessagePos();
                mm.hwnd = h;
                mm.message = WM_LBUTTONDBLCLK;
                mm.wParam = w;
                mm.lParam = l;
                mm.time = GetMessageTime();
                mm.pt.x = (short)LOWORD(pos);
                mm.pt.y = (short)HIWORD(pos);
                re_obj_activate(e, o, &mm);
                re_set_sel(e, ocp, ocp + 1, TRUE);
                return 0;
            }
        }
        if (cp < e->len && e->txt[cp] == '\r') {
            /* past a line's end: its paragraph mark (W32RE on 3.1) */
            a = cp;
            b = cp + 2;
        } else {
            a = doc_wordbreak(e, WB_MOVEWORDLEFT, cp + 1 <= e->len ? cp + 1 : cp);
            b = doc_wordbreak(e, WB_MOVEWORDRIGHT, a);
        }
        if (b > doc_textlen(e) && e->txt[a] != '\r')
            b = doc_textlen(e);
        re_set_sel(e, a, b, TRUE);
        SetCapture(h);
        e->capture = TRUE;
        e->dragmode = 1;
        return 0;
    }
    case WM_MOUSEMOVE:
        /* (a drag while the button is down indeed: a WM_MOUSEMOVE that
           only says so selects nothing on 3.1, W32RE) */
        if (e->capture && GetKeyState(VK_LBUTTON) < 0) {
            LONG cp = re_cp_at(e, (short)LOWORD(l), (short)HIWORD(l));
            if (e->dragmode && cp > e->anchor)
                cp = doc_wordbreak(e, WB_MOVEWORDRIGHT, cp);
            re_set_sel(e, e->anchor, cp, TRUE);
            re_scroll_to_caret(e);
        }
        return 0;
    case WM_LBUTTONUP:
        if (e->capture) {
            e->capture = FALSE;
            ReleaseCapture();
        }
        return 0;
    case WM_KEYDOWN:
        key(e, (UINT)w);
        return 0;
    case WM_CHAR:
        chr(e, (UINT)w);
        return 0;
    case WM_VSCROLL:
        vscroll(e, LOWORD(w), (short)HIWORD(w));
        return 0;
    case WM_HSCROLL: {
        int old = e->xoff, wd = e->fmt.right - e->fmt.left;
        switch (LOWORD(w)) {
        case SB_LINELEFT: e->xoff -= 8; break;
        case SB_LINERIGHT: e->xoff += 8; break;
        case SB_PAGELEFT: e->xoff -= wd; break;
        case SB_PAGERIGHT: e->xoff += wd; break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: e->xoff = (short)HIWORD(w); break;
        }
        if (e->xoff > e->docwide - wd)
            e->xoff = e->docwide - wd;
        if (e->xoff < 0)
            e->xoff = 0;
        if (e->xoff != old) {
            re_scrollbars(e);
            re_invalidate(e);
            re_caret(e);
        }
        return 0;
    }
    case WM_SETTEXT: {
        /* (EN_SELCHANGE only for a selection that was not 0-0: W32RE) */
        BOOL moved = e->selmin != 0 || e->selmax != 0;
        doc_undo_clear(e);
        /* (the new text in the last mark's format: W32RO, after SCF_ALL) */
        doc_replace(e, 0, doc_textlen(e), l ? (const char *)l : "", l ? lstrlenA((const char *)l) : 0, 0, 0,
                    e->cf[e->len - 1], FALSE, FALSE);
        e->selmin = e->selmax = e->anchor = 0;
        e->yoff = e->xoff = 0;
        changed(e);
        re_notify_change(e, moved);
        return TRUE;
    }
    case WM_GETTEXT: {
        LONG n = doc_textlen(e);
        if (!w)
            return 0;
        if (n > (LONG)w - 1)
            n = (LONG)w - 1;
        memcpy((char *)l, e->txt, n);
        ((char *)l)[n] = 0;
        return n;
    }
    case WM_GETTEXTLENGTH:
        return doc_textlen(e);
    case WM_SETFONT: {
        LONG i;
        cf_default_from_font(e, (HFONT)w);
        for (i = 0; i < e->len; i++)
            e->cf[i] = e->defcf;
        e->inscf = 0xFFFF;
        e->dirty = TRUE;
        re_layout(e);
        re_scrollbars(e);
        if (l)
            re_invalidate(e);
        re_caret(e);
        return 0;
    }
    case WM_GETFONT:
        return 0;
    case WM_CUT:
        if (!e->readonly) {
            copy(e);
            replace_sel(e, "", 0, TRUE, FALSE);
        }
        return 0;
    case WM_COPY:
        copy(e);
        return 0;
    case WM_PASTE:
        paste(e, 0);
        return 0;
    case WM_CLEAR:
        if (!e->readonly)
            replace_sel(e, "", 0, TRUE, FALSE);
        return 0;
    case WM_UNDO:
    case EM_UNDO:
        if (!doc_undo(e))
            return FALSE;
        changed(e);
        re_notify_change(e, TRUE);
        return TRUE;
    case WM_ENABLE:
        re_invalidate(e);
        return 0;

    /* ---- the edit messages ---- */
    case EM_GETSEL:
        if (w)
            *(DWORD *)w = e->selmin;
        if (l)
            *(DWORD *)l = e->selmax;
        return MAKELONG(e->selmin > 0xFFFF ? 0xFFFF : e->selmin, e->selmax > 0xFFFF ? 0xFFFF : e->selmax);
    case EM_SETSEL:
        if ((LONG)w == -1)
            re_set_sel(e, e->selmax, e->selmax, TRUE);
        else {
            /* (a place past the text: the text's end, not into the hidden
               last paragraph mark, W32RE: 17 in 15 characters gives 15;
               -1 the end) */
            LONG a = (LONG)w, b = (LONG)l;
            if (a > doc_textlen(e))
                a = doc_textlen(e);
            if (b > doc_textlen(e))
                b = doc_textlen(e);
            re_set_sel(e, a, b, TRUE);
        }
        re_scroll_to_caret(e);
        return 0;
    case EM_REPLACESEL:
        if (l)
            replace_sel(e, (const char *)l, lstrlenA((const char *)l), w != 0, FALSE);
        return 0;
    case EM_GETLINECOUNT:
        re_layout(e);
        return e->nlines;
    case EM_LINEINDEX: {
        int k = (int)w;
        re_layout(e);
        if (k == -1)
            k = line_of_caret(e);
        if (k < 0 || k >= e->nlines)
            return -1;
        return e->lines[k].cp;
    }
    case EM_LINELENGTH: {
        int k;
        if ((LONG)w == -1) {
            k = re_line_of(e, e->selmin);
            if (e->selmin == e->selmax)
                /* (the caret's line: W32RE, 5 at the end of "Three") */
                return line_end_cp(e, k) - e->lines[k].cp;
            return (e->selmin - e->lines[k].cp) + (line_end_cp(e, re_line_of(e, e->selmax)) - e->selmax);
        }
        k = re_line_of(e, (LONG)w);
        return line_end_cp(e, k) - e->lines[k].cp;
    }
    case EM_LINEFROMCHAR:
        return re_line_of(e, (LONG)w == -1 ? sel_caret(e) : (LONG)w);
    case EM_EXLINEFROMCHAR:
        return re_line_of(e, (LONG)l);
    case EM_GETLINE: {
        int k = (int)w, n;
        LONG cp;
        re_layout(e);
        if (k < 0 || k >= e->nlines)
            return 0;
        n = *(WORD *)l;
        cp = e->lines[k].cp;
        if (n > e->lines[k].n)
            n = e->lines[k].n;
        if (k == e->nlines - 1 && cp + n > doc_textlen(e))
            n = doc_textlen(e) - cp;
        memcpy((char *)l, e->txt + cp, n);
        return n;
    }
    case EM_GETFIRSTVISIBLELINE:
        re_layout(e);
        return re_line_of(e, re_cp_at(e, e->fmt.left, e->fmt.top));
    case EM_LINESCROLL: {
        int k = re_line_of(e, re_cp_at(e, e->fmt.left, e->fmt.top)) + (int)(LONG)l;
        if (k < 0)
            k = 0;
        if (k >= e->nlines)
            k = e->nlines - 1;
        vscroll(e, SB_THUMBPOSITION, e->lines[k].y);
        return TRUE;
    }
    case EM_SCROLL: {
        int old = e->yoff;
        vscroll(e, (UINT)w, 0);
        return MAKELONG(e->yoff != old, TRUE);
    }
    case EM_SCROLLCARET:
        re_scroll_to_caret(e);
        return 0;
    case EM_GETRECT:
        *(RECT *)l = e->fmt;
        return 0;
    case EM_SETRECT:
    case EM_SETRECTNP:
        if (l) {
            e->fmt = *(RECT *)l;
            e->fmtset = TRUE;
        } else {
            e->fmtset = FALSE;
            default_rect(e);
        }
        e->dirty = TRUE;
        if (m == EM_SETRECT)
            re_invalidate(e);
        return 0;
    case EM_CANUNDO:
        return e->undo.can;
    case EM_EMPTYUNDOBUFFER:
        doc_undo_clear(e);
        return 0;
    case EM_GETMODIFY:
        return e->modified ? -1 : 0;
    case EM_SETMODIFY:
        e->modified = w != 0;
        return 0;
    case EM_SETREADONLY:
        e->readonly = w != 0;
        e->options = w ? e->options | ECO_READONLY : e->options & ~ECO_READONLY;
        SetWindowLongA(h, GWL_STYLE, w ? GetWindowLongA(h, GWL_STYLE) | ES_READONLY
                                       : GetWindowLongA(h, GWL_STYLE) & ~ES_READONLY);
        return TRUE;
    case EM_LIMITTEXT:
        e->limit = w ? (LONG)w : 0x7FFF;
        return 0;
    case EM_EXLIMITTEXT:
        e->limit = l ? (LONG)l : 0x7FFF;
        return 0;
    case EM_GETLIMITTEXT:
        return e->limit;
    case EM_POSFROMCHAR: {
        int x, y;
        if ((LONG)l >= e->len && e->nlines) {
            /* after the hidden last paragraph mark: the start of a line
               below the last (W32RE: 17 in 15 characters, 3,52 under a
               last line at 36 of 16 pixels) */
            const LINE *k;
            re_layout(e);
            k = &e->lines[e->nlines - 1];
            ((POINTL *)w)->x = e->fmt.left - e->xoff;
            ((POINTL *)w)->y = e->fmt.top + k->y + k->h - e->yoff;
            return 0;
        }
        re_pos_of(e, doc_snap(e, (LONG)l), &x, &y);
        ((POINTL *)w)->x = x;
        ((POINTL *)w)->y = y;
        return 0;
    }
    case EM_CHARFROMPOS:
        return re_cp_at(e, ((POINTL *)l)->x, ((POINTL *)l)->y);

    /* ---- RichEdit's ---- */
    case EM_EXGETSEL:
        ((CHARRANGE *)l)->cpMin = e->selmin;
        ((CHARRANGE *)l)->cpMax = e->selmax;
        return 0;
    case EM_EXSETSEL: {
        CHARRANGE *r = (CHARRANGE *)l;
        re_set_sel(e, r->cpMin, r->cpMax, TRUE);
        re_scroll_to_caret(e);
        return e->selmax;
    }
    case EM_GETSELTEXT: {
        LONG n = e->selmax - e->selmin;
        memcpy((char *)l, e->txt + e->selmin, n);
        ((char *)l)[n] = 0;
        return n;
    }
    case EM_SELECTIONTYPE: {
        /* (W32RO: an object alone SEL_OBJECT, all of "Before  after"
           with one SEL_TEXT, SEL_OBJECT and SEL_MULTICHAR) */
        LONG o = re_objs_in(e, e->selmin, e->selmax), t = e->selmax - e->selmin - o;
        if (e->selmin == e->selmax)
            return SEL_EMPTY;
        return (t ? SEL_TEXT : 0) | (t > 1 ? SEL_MULTICHAR : 0) | (o ? SEL_OBJECT : 0) | (o > 1 ? SEL_MULTIOBJECT : 0);
    }
    case EM_GETCHARFORMAT: {
        CHARFORMATA f, *o = (CHARFORMATA *)l;
        DWORD mask;
        UINT n = o->cbSize < sizeof f ? o->cbSize : sizeof f;
        if (w) {
            mask = doc_get_cf(e, e->selmin, e->selmax, &f);
        } else {
            f = e->cfs[e->defcf];
            mask = 0;
            f.dwMask = 0;
        }
        f.cbSize = o->cbSize;
        memcpy(o, &f, n);
        return mask;
    }
    case EM_SETCHARFORMAT: {
        const CHARFORMATA *f = (const CHARFORMATA *)l;
        LONG a = e->selmin, b = e->selmax;
        if ((w & 4) && !(w & SCF_SELECTION)) {
            /* (4, RichEdit 2.0's SCF_ALL: every character and the last
               mark, the default kept: W32RO, the text then written in
               the format given, the font table still with System) */
            doc_set_cf(e, 0, e->len, f);
            e->inscf = 0xFFFF;
            changed(e);
            re_notify_format(e);
            return 1;
        }
        if (!(w & SCF_SELECTION)) {
            /* the default format: the parts given applied to it */
            WORD keep = e->cf[e->len - 1];
            LONG i;
            e->cf[e->len - 1] = e->defcf;
            doc_set_cf(e, e->len - 1, e->len, f);
            e->defcf = e->cf[e->len - 1];
            e->cf[e->len - 1] = keep;
            if (doc_textlen(e) == 0)
                for (i = 0; i < e->len; i++)
                    e->cf[i] = e->defcf;
            changed(e);
            return 1;
        }
        if ((w & SCF_WORD) && a == b) {
            a = doc_wordbreak(e, WB_MOVEWORDLEFT, a + 1);
            b = doc_wordbreak(e, WB_MOVEWORDRIGHT, a);
        }
        if (a == b) {
            WORD keep = e->cf[e->len - 1];
            e->cf[e->len - 1] = doc_inscf(e);
            doc_set_cf(e, e->len - 1, e->len, f);
            e->inscf = e->cf[e->len - 1];
            e->cf[e->len - 1] = keep;
            return 1;
        }
        doc_set_cf(e, a, b, f);
        e->modified = TRUE;
        changed(e);
        re_notify_format(e);
        return b - a;
    }
    case EM_GETPARAFORMAT: {
        PARAFORMAT f, *o = (PARAFORMAT *)l;
        UINT n = o->cbSize < sizeof f ? o->cbSize : sizeof f;
        DWORD mask = doc_get_pf(e, e->selmin, e->selmax, &f);
        f.cbSize = o->cbSize;
        memcpy(o, &f, n);
        return mask;
    }
    case EM_SETPARAFORMAT: {
        LONG a = doc_parstart(e, e->selmin), b = doc_parend(e, e->selmax) + 2;
        doc_set_pf(e, e->selmin, e->selmax, (const PARAFORMAT *)l);
        e->modified = TRUE;
        changed(e);
        re_notify_format(e);
        return b - a;
    }
    case EM_STREAMIN: {
        EDITSTREAM *es = (EDITSTREAM *)l;
        LONG n, a;
        BOOL sel = (w & SFF_SELECTION) != 0;
        /* (a whole read's two EN_SELCHANGEs only when the selection was not
           0-0 already: W32RE, neither when it was) */
        BOOL moved = sel || e->selmin != 0 || e->selmax != 0;
        if (!sel) {
            /* emptied first (3.1's: the notifications of that too) */
            doc_undo_clear(e);
            doc_replace(e, 0, doc_textlen(e), "", 0, 0, 0, e->defcf, FALSE, FALSE);
            e->selmin = e->selmax = e->anchor = 0;
            e->yoff = e->xoff = 0;
            e->dirty = TRUE;
            request_resize(e);
            if (moved)
                re_notify_sel(e);
            if (e->mask & ENM_UPDATE)
                to_parent_command(e, EN_UPDATE);
        }
        a = e->selmin;
        {
            LONG before = e->len, b = e->selmax;
            n = (w & SF_RTF) ? rtf_read(e, es, a, b) : text_read(e, es, a, b);
            if (sel)
                e->selmin = e->selmax = e->anchor = doc_snap(e, a + (e->len - before) + (b - a));
            else
                e->selmin = e->selmax = e->anchor = 0;
        }
        e->inscf = 0xFFFF;
        e->modified = sel ? TRUE : e->modified;
        changed(e);
        re_notify_change(e, moved);
        return n;
    }
    case EM_STREAMOUT: {
        EDITSTREAM *es = (EDITSTREAM *)l;
        BOOL sel = (w & SFF_SELECTION) != 0;
        if (w & SF_RTF)
            return rtf_write(e, es, sel ? e->selmin : 0, sel ? e->selmax : e->len, sel);
        return text_write(e, es, sel ? e->selmin : 0, sel ? e->selmax : doc_textlen(e));
    }
    case EM_GETTEXTRANGE: {
        TEXTRANGEA *r = (TEXTRANGEA *)l;
        LONG a = r->chrg.cpMin, b = r->chrg.cpMax;
        if (b < 0 || b > doc_textlen(e))
            b = doc_textlen(e);
        if (a < 0)
            a = 0;
        if (a > b)
            a = b;
        memcpy(r->lpstrText, e->txt + a, b - a);
        r->lpstrText[b - a] = 0;
        return b - a;
    }
    case EM_FINDTEXT: {
        FINDTEXTA *f = (FINDTEXTA *)l;
        return find(e, (UINT)w, f->chrg.cpMin, f->chrg.cpMax, f->lpstrText, 0);
    }
    case EM_FINDTEXTEX: {
        FINDTEXTEXA *f = (FINDTEXTEXA *)l;
        LONG end = -1, r = find(e, (UINT)w, f->chrg.cpMin, f->chrg.cpMax, f->lpstrText, &end);
        f->chrgText.cpMin = r;
        f->chrgText.cpMax = r < 0 ? -1 : end;
        return r;
    }
    case EM_FINDWORDBREAK:
        return doc_wordbreak(e, (int)w, (LONG)l);
    case EM_SETWORDBREAKPROC: {
        EDITWORDBREAKPROCA old = e->wbproc;
        e->wbproc = (EDITWORDBREAKPROCA)l;
        return (LRESULT)old;
    }
    case EM_GETWORDBREAKPROC:
        return (LRESULT)e->wbproc;
    case EM_GETEVENTMASK:
        return e->mask;
    case EM_SETEVENTMASK: {
        DWORD old = e->mask;
        e->mask = (DWORD)l;
        return old;
    }
    case EM_GETOPTIONS:
        return e->options;
    case EM_SETOPTIONS:
        switch (w) {
        case ECOOP_SET: e->options = (DWORD)l; break;
        case ECOOP_OR: e->options |= (DWORD)l; break;
        case ECOOP_AND: e->options &= (DWORD)l; break;
        case ECOOP_XOR: e->options ^= (DWORD)l; break;
        }
        e->readonly = (e->options & ECO_READONLY) != 0;
        e->hidesel = !(e->options & ECO_NOHIDESEL);
        return e->options;
    case EM_SETBKGNDCOLOR: {
        COLORREF old = e->bksys ? GetSysColor(COLOR_WINDOW) : e->bk;
        e->bksys = w != 0;
        if (!w)
            e->bk = (COLORREF)l;
        re_invalidate(e);
        return old;
    }
    case EM_HIDESELECTION:
        e->hidesel = w != 0;
        re_invalidate(e);
        return 0;
    case EM_CANPASTE:
        return w ? IsClipboardFormatAvailable((UINT)w)
                 : IsClipboardFormatAvailable(CF_TEXT) || IsClipboardFormatAvailable(cf_rtf());
    case EM_PASTESPECIAL:
        paste(e, (UINT)w);
        return 0;
    case EM_REQUESTRESIZE:
        request_resize(e);
        return 0;
    case EM_FORMATRANGE:
        if (!l) {
            e->hasband = FALSE;
            return 0;
        }
        if (!w) {
            /* (kept for EM_DISPLAYBAND: the range as given) */
            e->band = *(FORMATRANGE *)l;
            e->hasband = TRUE;
        }
        return re_format_range(e, (FORMATRANGE *)l, w != 0);
    case EM_DISPLAYBAND:
        /* TRUE with nothing drawn (W32RE on 3.1: the band of a measuring
           EM_FORMATRANGE, a memory DC, left blank) */
        return e->hasband && l;
    case EM_SETTARGETDEVICE:
        e->targetwidth = (LONG)l;
        e->dirty = TRUE;
        changed(e);
        return TRUE;
    case EM_GETOLEINTERFACE:
        /* (3.1's has one: W32RE, no objects, no links) */
        if (!l)
            return FALSE;
        *(LPVOID *)l = re_ole_new(e);
        return *(LPVOID *)l != NULL;
    case EM_SETOLECALLBACK:
        /* (none refused: W32RE on 3.1) */
        if (!l)
            return FALSE;
        e->olecb = (LPVOID)l;
        return TRUE;
    }
    return DefWindowProcA(h, m, w, l);
}

BOOL WINAPI riched32_entry(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    static int users;                   /* the processes that have the DLL */
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        WNDCLASSA wc;
        users++;
        re_inst = inst;
        ZeroMemory(&wc, sizeof wc);
        wc.style = CS_GLOBALCLASS | CS_DBLCLKS | CS_PARENTDC;
        wc.lpfnWndProc = re_proc;
        wc.cbWndExtra = 4;
        wc.hInstance = inst;
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszClassName = "RICHEDIT";
        RegisterClassA(&wc);
    } else if (reason == DLL_PROCESS_DETACH && users && !--users)
        UnregisterClassA("RICHEDIT", inst);
    return TRUE;
}
