/*
 * tooltips.c - w16's COMCTL32: tooltips (tooltips_class32). As 3.1's
 * Win32s makes them (W32TT): a popup (WS_POPUP | WS_CLIPSIBLINGS) owned
 * by the window given; tools described by the first version's TOOLINFO,
 * 40 bytes (cbSize, uFlags, hwnd, uId, rect, hinst, lpszText; any other
 * size refused); a tool with its own string reads back with flag 20h.
 * The tip: the text in MS Sans Serif 8 (unless WM_SETFONT), black, 4
 * pixels in and 2 down, on the pale yellow RGB(255,255,225) (dithered
 * on 16 colours), the box the text and 8 across, its height and 4 down,
 * the top and left edge light gray, the bottom and right black; it shows
 * at the pointer's x, below it, half a second (the double-click time,
 * TTDT_INITIAL) after the pointer comes to rest on a tool, sending the
 * tool's window TTN_SHOW, and goes after TTDT_AUTOPOP (ten times the
 * initial delay unless set) or when the pointer leaves or a button goes
 * down, sending TTN_POP. Texts LPSTR_TEXTCALLBACK are asked for with
 * TTN_NEEDTEXT. TTF_SUBCLASS tools relay their own mouse messages;
 * others the application relays (TTM_RELAYEVENT).
 */
#include "cci.h"

#define TI_SIZE 40                      /* (Win32s's TOOLINFO: the first version) */
#define TF_OWNTEXT 0x20                 /* (the flag a tool with its own string reads back with) */
#define T_INITIAL 1
#define T_AUTOPOP 2
#define T_WATCH 3

typedef struct {
    UINT flags;
    HWND hwnd;
    UINT id;
    RECT rect;
    HINSTANCE hinst;
    char *text;                         /* its own string, or LPSTR_TEXTCALLBACKA, or a resource ID */
} TOOL;

typedef struct {
    TOOL *tools;
    int n, cap;
    int cur;                            /* the tool under the pointer (-1: none) */
    int shown;                          /* the tip is up */
    int active;
    int always;                         /* TTS_ALWAYSTIP (kept here: the style is plain) */
    int initial, autopop, reshow;       /* the delays (ms; -1: the default) */
    HFONT font;
    char text[256];
} TT;

static int delay(TT *p, int which)
{
    int base = p->initial >= 0 ? p->initial : (int)GetDoubleClickTime();
    if (which == T_INITIAL)
        return base;
    if (which == T_AUTOPOP)
        return p->autopop >= 0 ? p->autopop : base * 10;
    return p->reshow >= 0 ? p->reshow : base / 5;
}

static HFONT tt_font(TT *p)
{
    return p->font ? p->font : cc_small_font();
}

/* ---- the subclassed tool windows (a table: 3.1's window properties
   hold only 16 bits) ---- */

#define MAXSUB 64
static struct {
    HWND h, tip;
    WNDPROC old;
} subs[MAXSUB];

static LRESULT CALLBACK sub_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int i;
    WNDPROC old = 0;
    HWND tip = 0;
    for (i = 0; i < MAXSUB; i++)
        if (subs[i].h == h) {
            old = subs[i].old;
            tip = subs[i].tip;
            break;
        }
    if (!old)
        return DefWindowProcA(h, m, w, l);
    if ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) && IsWindow(tip)) {
        MSG msg;
        DWORD pos = GetMessagePos();
        msg.hwnd = h;
        msg.message = m;
        msg.wParam = w;
        msg.lParam = l;
        msg.time = GetMessageTime();
        msg.pt.x = (short)LOWORD(pos);
        msg.pt.y = (short)HIWORD(pos);
        SendMessageA(tip, TTM_RELAYEVENT, 0, (LPARAM)&msg);
    }
    if (m == WM_NCDESTROY) {
        SetWindowLongA(h, GWL_WNDPROC, (LONG)old);
        subs[i].h = 0;
    }
    return CallWindowProcA(old, h, m, w, l);
}

static void subclass(HWND h, HWND tip)
{
    int i, free = -1;
    if (!h)
        return;
    for (i = 0; i < MAXSUB; i++) {
        if (subs[i].h == h)
            return;
        if (!subs[i].h && free < 0)
            free = i;
    }
    if (free < 0)
        return;
    subs[free].h = h;
    subs[free].tip = tip;
    subs[free].old = (WNDPROC)GetWindowLongA(h, GWL_WNDPROC);
    SetWindowLongA(h, GWL_WNDPROC, (LONG)sub_proc);
}

static void unsubclass(HWND h)
{
    int i;
    for (i = 0; i < MAXSUB; i++)
        if (subs[i].h == h) {
            if ((WNDPROC)GetWindowLongA(h, GWL_WNDPROC) == sub_proc)
                SetWindowLongA(h, GWL_WNDPROC, (LONG)subs[i].old);
            subs[i].h = 0;
        }
}

/* ---- tools ---- */

static HWND tool_window(const TOOL *t)
{
    return (t->flags & TTF_IDISHWND) ? (HWND)t->id : t->hwnd;
}

static int find(TT *p, HWND hwnd, UINT id)
{
    int i;
    for (i = 0; i < p->n; i++)
        if (p->tools[i].hwnd == hwnd && p->tools[i].id == id)
            return i;
    return -1;
}

static char *copy_text(const char *s)
{
    if (s == LPSTR_TEXTCALLBACKA || !HIWORD((DWORD)s))
        return (char *)s;
    return cc_strdup(s);
}

static void free_text(char *s)
{
    if (s != LPSTR_TEXTCALLBACKA && HIWORD((DWORD)s))
        cc_free(s);
}

static void tool_out(const TOOL *t, TOOLINFOA *o)
{
    o->uFlags = t->flags | (t->text != LPSTR_TEXTCALLBACKA && HIWORD((DWORD)t->text) ? TF_OWNTEXT : 0);
    o->hwnd = t->hwnd;
    o->uId = t->id;
    o->rect = t->rect;
    o->hinst = t->hinst;
    if (o->lpszText && HIWORD((DWORD)o->lpszText)) {
        if (t->text == LPSTR_TEXTCALLBACKA)
            o->lpszText = LPSTR_TEXTCALLBACKA;
        else if (HIWORD((DWORD)t->text))
            lstrcpyA(o->lpszText, t->text);
        else
            LoadStringA(t->hinst, LOWORD((DWORD)t->text), o->lpszText, 80);
    }
}

static void tool_text(HWND tip, TT *p, int i, char *out, int n)
{
    TOOL *t = &p->tools[i];
    out[0] = 0;
    if (t->text == LPSTR_TEXTCALLBACKA) {
        TOOLTIPTEXTA tt;
        ZeroMemory(&tt, sizeof tt);
        tt.hdr.hwndFrom = tip;
        tt.hdr.idFrom = t->id;
        tt.hdr.code = TTN_NEEDTEXTA;
        tt.lpszText = tt.szText;
        tt.uFlags = t->flags;
        SendMessageA(t->hwnd, WM_NOTIFY, t->id, (LPARAM)&tt);
        if (!tt.lpszText)
            return;
        if (!HIWORD((DWORD)tt.lpszText))
            LoadStringA(tt.hinst, LOWORD((DWORD)tt.lpszText), out, n);
        else
            lstrcpynA(out, tt.lpszText, n);
    } else if (!HIWORD((DWORD)t->text)) {
        if (t->text)
            LoadStringA(t->hinst, LOWORD((DWORD)t->text), out, n);
    } else
        lstrcpynA(out, t->text, n);
}

/* the tool at a point in a window's client */
static int tool_at(TT *p, HWND h, POINT pt)
{
    int i;
    for (i = 0; i < p->n; i++) {
        TOOL *t = &p->tools[i];
        if ((t->flags & TTF_IDISHWND) ? (HWND)t->id == h : (t->hwnd == h && PtInRect(&t->rect, pt)))
            return i;
    }
    return -1;
}

static void tt_notify(HWND tip, TT *p, UINT code)
{
    NMHDR nm;
    if (p->cur < 0)
        return;
    nm.hwndFrom = tip;
    nm.idFrom = p->tools[p->cur].id;
    nm.code = code;
    SendMessageA(p->tools[p->cur].hwnd, WM_NOTIFY, nm.idFrom, (LPARAM)&nm);
}

static void hide(HWND tip, TT *p)
{
    KillTimer(tip, T_AUTOPOP);
    if (p->shown) {
        p->shown = 0;
        ShowWindow(tip, SW_HIDE);
        tt_notify(tip, p, TTN_POP);
    }
}

static void show(HWND tip, TT *p)
{
    HDC dc;
    HFONT o;
    SIZE sz;
    POINT c;
    TEXTMETRICA tm;
    int cw = GetSystemMetrics(SM_CXSCREEN), ch = GetSystemMetrics(SM_CYSCREEN), w, hgt, x, y;
    if (p->cur < 0)
        return;
    tool_text(tip, p, p->cur, p->text, sizeof p->text);
    if (!p->text[0])
        return;
    dc = GetDC(tip);
    o = (HFONT)SelectObject(dc, tt_font(p));
    GetTextExtentPointA(dc, p->text, lstrlenA(p->text), &sz);
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(tip, dc);
    w = sz.cx + 8;
    hgt = tm.tmHeight + 4;
    GetCursorPos(&c);
    x = c.x;
    y = c.y + 19;                       /* (below the arrow: 3.1's Win32s, W32TT; UNVERIFIED for other pointers) */
    if (x + w > cw)
        x = cw - w;
    if (y + hgt > ch)
        y = c.y - hgt - 1;
    if (x < 0)
        x = 0;
    SetWindowPos(tip, HWND_TOP, x, y, w, hgt, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    p->shown = 1;
    tt_notify(tip, p, TTN_SHOW);
    SetTimer(tip, T_AUTOPOP, delay(p, T_AUTOPOP), NULL);
}

static void paint(HWND h, TT *p)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT r;
    HBRUSH b = CreateSolidBrush(RGB(255, 255, 225));
    HFONT o;
    GetClientRect(h, &r);
    {
        RECT in = r;
        InflateRect(&in, -1, -1);
        FillRect(dc, &in, b);
    }
    DeleteObject(b);
    /* the edges: light gray above and left, black below and right */
    {
        HPEN lt = CreatePen(PS_SOLID, 1, RGB(192, 192, 192)), op;
        op = (HPEN)SelectObject(dc, lt);
        MoveToEx(dc, r.left, r.bottom - 2, NULL);
        LineTo(dc, r.left, r.top);
        LineTo(dc, r.right - 1, r.top);
        SelectObject(dc, GetStockObject(BLACK_PEN));
        MoveToEx(dc, r.right - 1, r.top, NULL);
        LineTo(dc, r.right - 1, r.bottom - 1);
        LineTo(dc, r.left - 1, r.bottom - 1);
        SelectObject(dc, op);
        DeleteObject(lt);
    }
    o = (HFONT)SelectObject(dc, tt_font(p));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0, 0, 0));
    TextOutA(dc, 4, 2, p->text, lstrlenA(p->text));
    SelectObject(dc, o);
    EndPaint(h, &ps);
}

/* a relayed mouse message: the tool under the pointer, the timers */
static void relay(HWND tip, TT *p, const MSG *m)
{
    POINT pt;
    int i;
    if (!m || !p->active)
        return;
    if (m->message == WM_LBUTTONDOWN || m->message == WM_RBUTTONDOWN || m->message == WM_MBUTTONDOWN ||
        m->message == WM_LBUTTONUP || m->message == WM_RBUTTONUP || m->message == WM_MBUTTONUP) {
        hide(tip, p);
        KillTimer(tip, T_INITIAL);
        return;
    }
    if (m->message != WM_MOUSEMOVE)
        return;
    if (!p->always) {
        HWND a = GetActiveWindow(), own = GetWindow(tip, GW_OWNER);
        if (!a || (a != own && !IsChild(a, m->hwnd) && GetParent(m->hwnd) != a && m->hwnd != a))
            return;
    }
    pt.x = (short)LOWORD(m->lParam);
    pt.y = (short)HIWORD(m->lParam);
    i = tool_at(p, m->hwnd, pt);
    if (i == p->cur) {
        if (!p->shown && i >= 0)
            SetTimer(tip, T_INITIAL, delay(p, T_INITIAL), NULL);  /* (the pointer still moving) */
        return;
    }
    {
        int was = p->shown;
        hide(tip, p);
        p->cur = i;
        if (i >= 0) {
            SetTimer(tip, T_INITIAL, was ? delay(p, 0) : delay(p, T_INITIAL), NULL);
            SetTimer(tip, T_WATCH, 100, NULL);
        } else {
            KillTimer(tip, T_INITIAL);
            KillTimer(tip, T_WATCH);
        }
    }
}

/* the pointer gone from the tool without a message to say so */
static void watch(HWND tip, TT *p)
{
    POINT c;
    HWND under;
    TOOL *t;
    if (p->cur < 0) {
        KillTimer(tip, T_WATCH);
        return;
    }
    t = &p->tools[p->cur];
    GetCursorPos(&c);
    under = WindowFromPoint(c);
    if (t->flags & TTF_IDISHWND) {
        if (under == tool_window(t))
            return;
    } else if (under == t->hwnd) {
        ScreenToClient(t->hwnd, &c);
        if (PtInRect(&t->rect, c))
            return;
    }
    hide(tip, p);
    KillTimer(tip, T_INITIAL);
    KillTimer(tip, T_WATCH);
    p->cur = -1;
}

LRESULT CALLBACK tooltips_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    TT *p = CC_DATA(h, TT);
    TOOLINFOA *ti = (TOOLINFOA *)l;
    int i;
    switch (m) {
    case WM_NCCREATE:
        p = (TT *)cc_alloc(sizeof *p);
        if (!p)
            return FALSE;
        p->cur = -1;
        p->active = 1;
        p->initial = p->autopop = p->reshow = -1;
        CC_SETDATA(h, p);
        /* a plain popup, whatever the style asked (3.1's Win32s:
           84000000h for TTS_ALWAYSTIP, no caption, no TTS_ bits) */
        p->always = (((CREATESTRUCTA *)l)->style & TTS_ALWAYSTIP) != 0;
        SetWindowLongA(h, GWL_STYLE, WS_POPUP | WS_CLIPSIBLINGS);
        break;
    case WM_NCDESTROY:
        if (p) {
            for (i = 0; i < p->n; i++) {
                if (p->tools[i].flags & TTF_SUBCLASS)
                    unsubclass(tool_window(&p->tools[i]));
                free_text(p->tools[i].text);
            }
            cc_free(p->tools);
            cc_free(p);
        }
        CC_SETDATA(h, 0);
        break;
    case WM_PAINT:
        paint(h, p);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_SETFONT:
        p->font = (HFONT)w;
        return 0;
    case WM_GETFONT:
        return (LRESULT)p->font;
    case WM_TIMER:
        if (w == T_INITIAL) {
            KillTimer(h, T_INITIAL);
            show(h, p);
        } else if (w == T_AUTOPOP) {
            hide(h, p);
        } else if (w == T_WATCH)
            watch(h, p);
        return 0;
    case TTM_ACTIVATE:
        p->active = (BOOL)w;
        if (!w) {
            hide(h, p);
            KillTimer(h, T_INITIAL);
        }
        return 0;
    case TTM_SETDELAYTIME: {
        int v = (short)LOWORD(l);       /* (a negative time: the default) */
        switch (w) {
        case TTDT_AUTOMATIC:
            p->initial = v;
            p->autopop = p->reshow = -1;
            break;
        case TTDT_INITIAL: p->initial = v; break;
        case TTDT_AUTOPOP: p->autopop = v; break;
        case TTDT_RESHOW: p->reshow = v; break;
        }
        return 0;
    }
    case TTM_ADDTOOLA: {
        TOOL *t;
        if (!ti || ti->cbSize != TI_SIZE)
            return FALSE;
        if (p->n == p->cap) {
            TOOL *n = (TOOL *)cc_alloc((p->cap + 8) * sizeof *n);
            if (!n)
                return FALSE;
            if (p->tools)
                CopyMemory(n, p->tools, p->n * sizeof *n);
            cc_free(p->tools);
            p->tools = n;
            p->cap += 8;
        }
        t = &p->tools[p->n++];
        t->flags = ti->uFlags;
        t->hwnd = ti->hwnd;
        t->id = ti->uId;
        t->rect = ti->rect;
        t->hinst = ti->hinst;
        t->text = copy_text(ti->lpszText);
        if (t->flags & TTF_SUBCLASS)
            subclass(tool_window(t), h);
        return TRUE;
    }
    case TTM_DELTOOLA:
        if (!ti || (i = find(p, ti->hwnd, ti->uId)) < 0)
            return 0;
        if (i == p->cur) {
            hide(h, p);
            p->cur = -1;
        } else if (p->cur > i)
            p->cur--;
        if (p->tools[i].flags & TTF_SUBCLASS)
            unsubclass(tool_window(&p->tools[i]));
        free_text(p->tools[i].text);
        for (; i < p->n - 1; i++)
            p->tools[i] = p->tools[i + 1];
        p->n--;
        return 0;
    case TTM_NEWTOOLRECTA:
        if (ti && (i = find(p, ti->hwnd, ti->uId)) >= 0)
            p->tools[i].rect = ti->rect;
        return 0;
    case TTM_GETTOOLINFOA:
        if (!ti || (i = find(p, ti->hwnd, ti->uId)) < 0)
            return FALSE;
        tool_out(&p->tools[i], ti);
        return TRUE;
    case TTM_SETTOOLINFOA:
        if (!ti || (i = find(p, ti->hwnd, ti->uId)) < 0)
            return 0;
        p->tools[i].flags = ti->uFlags;
        p->tools[i].rect = ti->rect;
        p->tools[i].hinst = ti->hinst;
        free_text(p->tools[i].text);
        p->tools[i].text = copy_text(ti->lpszText);
        return 0;
    case TTM_UPDATETIPTEXTA:
        if (ti && (i = find(p, ti->hwnd, ti->uId)) >= 0) {
            free_text(p->tools[i].text);
            p->tools[i].text = copy_text(ti->lpszText);
            if (p->shown && i == p->cur) {
                tool_text(h, p, i, p->text, sizeof p->text);
                InvalidateRect(h, NULL, TRUE);
            }
        }
        return 0;
    case TTM_GETTEXTA:
        if (ti && ti->lpszText && (i = find(p, ti->hwnd, ti->uId)) >= 0)
            tool_text(h, p, i, ti->lpszText, 80);
        return 0;
    case TTM_GETTOOLCOUNT:
        return p->n;
    case TTM_ENUMTOOLSA:
        if (!ti || (int)w < 0 || (int)w >= p->n)
            return FALSE;
        tool_out(&p->tools[w], ti);
        return TRUE;
    case TTM_GETCURRENTTOOLA:
        if (p->cur < 0 || !p->shown)
            return FALSE;
        if (ti)
            tool_out(&p->tools[p->cur], ti);
        return TRUE;
    case TTM_HITTESTA: {
        TTHITTESTINFOA *ht = (TTHITTESTINFOA *)l;
        if (!ht || (i = tool_at(p, ht->hwnd, ht->pt)) < 0)
            return FALSE;
        tool_out(&p->tools[i], &ht->ti);
        return TRUE;
    }
    case TTM_WINDOWFROMPOINT:
        return l ? (LRESULT)WindowFromPoint(*(POINT *)l) : 0;
    case TTM_RELAYEVENT:
        relay(h, p, (const MSG *)l);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
