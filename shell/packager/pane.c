/**
 * @file pane.c
 * @brief w16 Object Packager: the two panes and the strips above them.
 */
#include "packager.h"

static BOOL is_picture(int which)
{
    return panes[which].now.kind == OLEOBJ && (which == APPEAR || aspicture);
}

/** @brief Is the pane's text a command, which scrolls instead of being cut? */
static void text_of(THING *t, LPSTR out)
{
    char name[128];
    *out = 0;
    if (t->kind == EMBFILE || t->kind == LINKFILE) {
        lstrcpyn(name, basename(t->text), sizeof name);
        wsprintf(out, str(t->kind == EMBFILE ? IDS_COPYOF : IDS_LINKTO), (LPSTR)name);
    } else if (t->kind == CMDLINE)
        lstrcpy(out, t->text);
    else if (t->kind == OLEOBJ)
        ole_describe(t, out);
}

/** @brief How large what the pane shows is. */
static void extent(int which, HDC dc, int *cx, int *cy)
{
    THING *t = &panes[which].now;
    DWORD e;
    *cx = *cy = 0;
    if (is_picture(which)) {
        *cx = t->cx;
        *cy = t->cy;
    } else if (t->kind == CMDLINE) {
        HFONT was = SelectObject(dc, boldfont);
        e = GetTextExtent(dc, t->text, lstrlen(t->text));
        SelectObject(dc, was);
        *cx = LOWORD(e);
        *cy = HIWORD(e);
    }
}

/** @brief The scroll bars as what the pane shows needs them. */
void pane_bars(int which)
{
    PANE *p = &panes[which];
    HDC dc;
    RECT r;
    int cx, cy, mx, my;
    if (!p->wnd)
        return;
    dc = GetDC(p->wnd);
    extent(which, dc, &cx, &cy);
    ReleaseDC(p->wnd, dc);
    GetClientRect(p->wnd, &r);
    mx = max(0, cx - r.right);
    my = max(0, cy - r.bottom);
    p->sx = min(p->sx, mx);
    p->sy = min(p->sy, my);
    SetScrollRange(p->wnd, SB_HORZ, 0, mx ? mx : 1, FALSE);
    SetScrollRange(p->wnd, SB_VERT, 0, my ? my : 1, FALSE);
    SetScrollPos(p->wnd, SB_HORZ, p->sx, TRUE);
    SetScrollPos(p->wnd, SB_VERT, p->sy, TRUE);
    EnableScrollBar(p->wnd, SB_HORZ, mx ? ESB_ENABLE_BOTH : ESB_DISABLE_BOTH);
    EnableScrollBar(p->wnd, SB_VERT, my ? ESB_ENABLE_BOTH : ESB_DISABLE_BOTH);
}

static void paint_icon(HDC dc, THING *t, RECT *r, BOOL on)
{
    RECT b;
    HFONT was = SelectObject(dc, labelfont);
    int cx, cy, ic = GetSystemMetrics(SM_CXICON);
    label_size(dc, t->label, &cx, &cy);
    cx = max(ic, cx - 1);               /* (the picture for others is a pixel larger) */
    cy--;
    if (!t->label[0])
        cy = GetSystemMetrics(SM_CYICON);
    b.left = (r->right - cx) / 2;
    b.top = (r->bottom - cy) / 2;
    b.right = b.left + cx;
    b.bottom = b.top + cy;
    DrawIcon(dc, b.left + (cx - ic) / 2, b.top, t->icon);
    SetTextAlign(dc, TA_CENTER | TA_TOP);
    TextOut(dc, b.left + cx / 2, b.top + GetSystemMetrics(SM_CYICON), t->label, lstrlen(t->label));
    SetTextAlign(dc, TA_LEFT | TA_TOP);
    SelectObject(dc, was);
    if (on)
        DrawFocusRect(dc, &b);
}

static void paint_picture(HDC dc, PANE *p, RECT *r, BOOL on)
{
    THING *t = &p->now;
    RECT b;
    b.left = t->cx < r->right ? (r->right - t->cx) / 2 : -p->sx;
    b.top = t->cy < r->bottom ? (r->bottom - t->cy) / 2 : -p->sy;
    b.right = b.left + t->cx;
    b.bottom = b.top + t->cy;
    OleDraw(t->ole, dc, &b, NULL, NULL);
    if (on)
        DrawFocusRect(dc, &b);
}

static void paint_text(HDC dc, PANE *p, RECT *r, BOOL on)
{
    static char text[TEXTMAX];
    THING *t = &p->now;
    HFONT was = SelectObject(dc, t->kind == EMBFILE || t->kind == LINKFILE ? GetStockObject(SYSTEM_FONT) : boldfont);
    DWORD e;
    int x;
    text_of(t, text);
    e = GetTextExtent(dc, text, lstrlen(text));
    x = ((int)LOWORD(e) < r->right ? (r->right - (int)LOWORD(e)) / 2 : 0) - p->sx;
    TextOut(dc, x, (r->bottom - (int)HIWORD(e)) / 2, text, lstrlen(text));
    SelectObject(dc, was);
    if (!on)
        return;
    if (t->kind != CMDLINE) {           /* round the text; a command has all the pane */
        r->top = (r->bottom - (int)HIWORD(e)) / 2;
        r->bottom = r->top + HIWORD(e);
        r->left = x;
        r->right = x + LOWORD(e);
    }
    DrawFocusRect(dc, r);
}

static void paint(HWND w, int which)
{
    PANE *p = &panes[which];
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(w, &ps);
    RECT r;
    BOOL on = active() == which;
    GetClientRect(w, &r);
    SetTextColor(dc, GetSysColor(on ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
    SetBkColor(dc, GetSysColor(on ? COLOR_HIGHLIGHT : COLOR_WINDOW));
    if (p->now.kind == ICONPIC)
        paint_icon(dc, &p->now, &r, on);
    else if (is_picture(which))
        paint_picture(dc, p, &r, on);
    else if (p->now.kind)
        paint_text(dc, p, &r, on);
    EndPaint(w, &ps);
}

static void scroll(HWND w, int which, int bar, UINT code, int pos)
{
    PANE *p = &panes[which];
    int *at = bar == SB_HORZ ? &p->sx : &p->sy, lo, hi, page, was = *at, v = was;
    RECT r;
    GetClientRect(w, &r);
    GetScrollRange(w, bar, &lo, &hi);
    page = bar == SB_HORZ ? r.right : r.bottom;
    switch (code) {
    case SB_LINEUP:         v -= 1; break;
    case SB_LINEDOWN:       v += 1; break;
    case SB_PAGEUP:         v -= page; break;
    case SB_PAGEDOWN:       v += page; break;
    case SB_THUMBPOSITION:  v = pos; break;
    case SB_TOP:            v = lo; break;
    case SB_BOTTOM:         v = hi; break;
    default:                return;
    }
    v = max(lo, min(hi, v));
    if (v == was)
        return;
    *at = v;
    SetScrollPos(w, bar, v, TRUE);
    ScrollWindow(w, bar == SB_HORZ ? was - v : 0, bar == SB_HORZ ? 0 : was - v, NULL, NULL);
    UpdateWindow(w);
}

/** @brief Files dropped on the content: the first is taken; with Ctrl and
 *  Shift down only a link to it. */
static void dropped(HDROP d)
{
    static char path[144];
    BOOL link = GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_SHIFT) < 0;
    UINT n = DragQueryFile(d, 0, path, sizeof path);
    DragFinish(d);
    activate(CONTENT);
    if (n && !take_file(path, link))
        say(IDS_READFILE, NULL, MB_OK | MB_ICONEXCLAMATION);
}

LRESULT CALLBACK _export PaneWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    int which = GetWindowWord(w, 0);
    THING *t = &panes[which].now;
    switch (msg) {
    case WM_CREATE:
        SetWindowWord(w, 0, (WORD)(DWORD)((LPCREATESTRUCT)lp)->lpCreateParams);
        if ((WORD)(DWORD)((LPCREATESTRUCT)lp)->lpCreateParams == CONTENT)
            DragAcceptFiles(w, TRUE);
        return 0;
    case WM_ERASEBKGND: {
        RECT r;
        HBRUSH b = CreateSolidBrush(GetSysColor(t->kind ? COLOR_WINDOW : COLOR_APPWORKSPACE));
        GetClientRect(w, &r);
        FillRect((HDC)wp, &r, b);
        DeleteObject(b);
        return 1;
    }
    case WM_PAINT:
        paint(w, which);
        return 0;
    case WM_SIZE:
        pane_bars(which);
        InvalidateRect(w, NULL, TRUE);
        return 0;
    case WM_LBUTTONDOWN:
        activate(which);
        return 0;
    case WM_LBUTTONDBLCLK:
        activate(which);
        if (t->kind == OLEOBJ && GetKeyState(VK_MENU) < 0) {
            if (t->oletype == OT_LINK)
                SendMessage(frame, WM_COMMAND, IDM_LINKS, 0);
        } else if (which == CONTENT)
            run_content(0);
        else if (t->kind == OLEOBJ)
            ole_act(t, 0, which);
        return 0;
    case WM_HSCROLL:
        scroll(w, which, SB_HORZ, wp, LOWORD(lp));
        return 0;
    case WM_VSCROLL:
        scroll(w, which, SB_VERT, wp, LOWORD(lp));
        return 0;
    case WM_DROPFILES:
        dropped((HDROP)wp);
        return 0;
    }
    return DefWindowProc(w, msg, wp, lp);
}

/* ---- the strips ---- */

LRESULT CALLBACK _export SubtitleWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    int which = panes[CONTENT].head == w ? CONTENT : APPEAR;
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        HFONT was = SelectObject(dc, boldfont);
        LPSTR s = str(which == CONTENT ? IDS_CONTENT : IDS_APPEARANCE);
        BOOL on = active() == which;
        SetTextColor(dc, GetSysColor(on ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
        SetBkColor(dc, GetSysColor(on ? COLOR_HIGHLIGHT : COLOR_WINDOW));
        TextOut(dc, 2, 4, s, lstrlen(s));
        SelectObject(dc, was);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        activate(which);
        return 0;
    case WM_COMMAND:                    /* its buttons */
        return SendMessage(frame, WM_COMMAND, wp, lp);
    }
    return DefWindowProc(w, msg, wp, lp);
}
