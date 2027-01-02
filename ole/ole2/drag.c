/**
 * @file drag.c
 * @brief Drag and drop: windows that take something, and the loop that runs
 *        while the user drags it.
 *
 * A window that is registered has its drop target's packet as a property; the
 * task that drags makes its own of it when the pointer comes over the window.
 */
#include "o2.h"

static const char s_prop[] = "Ole2DropStm";
static const GUID iid_target = { 0x122, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
#define S_DROP          0x00040100L     /* DRAGDROP_S_ */
#define S_DEFAULTCURSOR 0x00040102L
#define E_NOTREGISTERED 0x80040100L     /* DRAGDROP_E_ */
#define E_TWICE         0x80040101L
#define E_BADWINDOW     0x80040102L
#define SCROLL          0x80000000L     /* DROPEFFECT_ */
#define ALT             0x20            /* MK_ALT */
#define BUTTONS         (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)

/* ---- windows ---- */

/**
 * @brief OLE2.35, RegisterDragDrop: something can be dropped on a window from now
 * on.
 * @param w the window
 * @param t its drop target, which is counted until RevokeDragDrop
 * @return OK, E_ARG, E_BADWINDOW, E_TWICE when the window has one, E_MEMORY, also
 *         before OleInitialize, or the error of marshalling the target
 */
HRES API REGISTERDRAGDROP(HWND w, TARGET FAR *t)
{
    STM FAR *s;
    HGLOBAL h;
    ETASK e;
    HTASK me;
    HRES r;
    if (!VALID(t))
        return E_ARG;
    if (!IsWindow(w))
        return E_BADWINDOW;
    if (GetProp(w, s_prop))
        return E_TWICE;
    if (!LOOKUPETASK(&me, &e))
        return E_MEMORY;
    s = (STM FAR *)CREATEMEMSTM(0, &h);
    if (!s)
        return E_MEMORY;
    r = COMARSHALINTERFACE(s, &iid_target, (UNK FAR *)t, 0, 0, 1);
    RELEASE(s);
    if (!BAD(r)) {
        if (SetProp(w, s_prop, h))
            return OK;
        s = (STM FAR *)CLONEMEMSTM(h);
        if (s) {
            CORELEASEMARSHALDATA(s);
            RELEASE(s);
        }
        r = E_MEMORY;
    }
    RELEASEMEMSTM(&h, FALSE);
    return r;
}

/**
 * @brief OLE2.36, RevokeDragDrop: undoes RegisterDragDrop.
 * @param w the window, which must still be there
 * @return OK, E_BADWINDOW, or E_NOTREGISTERED
 */
HRES API REVOKEDRAGDROP(HWND w)
{
    STM FAR *s;
    HGLOBAL h;
    if (!IsWindow(w))
        return E_BADWINDOW;
    h = (HGLOBAL)RemoveProp(w, s_prop);
    if (!h)
        return E_NOTREGISTERED;
    s = (STM FAR *)CLONEMEMSTM(h);
    if (s) {
        CORELEASEMARSHALDATA(s);
        RELEASE(s);
    }
    RELEASEMEMSTM(&h, FALSE);
    return OK;
}

/**
 * @brief The window something would be dropped on: the one at a place, or the
 * first above it that is registered.
 * @param p the place on the screen
 * @return the window, or 0
 */
static HWND window_at(POINT p)
{
    HWND w;
    for (w = WindowFromPoint(p); w; w = GetParent(w))
        if (GetProp(w, s_prop))
            return w;
    return 0;
}

/**
 * @brief Gets a registered window's drop target, for the running task.
 * @param w the window
 * @return the target, counted for the caller, or 0
 */
static TARGET FAR *target_of(HWND w)
{
    TARGET FAR *t = 0;
    STM FAR *s = (STM FAR *)CLONEMEMSTM((HGLOBAL)GetProp(w, s_prop));
    if (s) {
        if (BAD(COUNMARSHALINTERFACE(s, &iid_target, (void FAR * FAR *)&t)))
            t = 0;
        RELEASE(s);
    }
    return t;
}

/**
 * @brief OLE2.15: shows the pointer that tells what will happen on release.
 * @param effect DROPEFFECT_
 */
void API SETDRAGDROPCURSOR(DWORD effect)
{
    int n = effect & 4 ? 4 : effect & 1 ? 3 : effect & 2 || effect & SCROLL ? 2 : 1;
    if ((effect & SCROLL) && n > 1)
        n += 3;
    SetCursor(LoadCursor(o2_inst, MAKEINTRESOURCE(n)));
}

/* ---- keys and the mouse ---- */

/**
 * @brief Which mouse buttons and shift keys are down, by the messages so far.
 * @return MK_ bits
 */
static WORD keys_now(void)
{
    return (GetKeyState(VK_LBUTTON) < 0 ? MK_LBUTTON : 0) | (GetKeyState(VK_RBUTTON) < 0 ? MK_RBUTTON : 0) |
           (GetKeyState(VK_MBUTTON) < 0 ? MK_MBUTTON : 0) | (GetKeyState(VK_SHIFT) < 0 ? MK_SHIFT : 0) |
           (GetKeyState(VK_CONTROL) < 0 ? MK_CONTROL : 0) | (GetKeyState(VK_MENU) < 0 ? ALT : 0);
}

/**
 * @brief How long the loop waits when nothing happens.
 * @return milliseconds: the smaller of WIN.INI's DragScrollDelay and
 *         DragScrollInterval
 */
static WORD tick(void)
{
    WORD a = GetProfileInt("windows", "DragScrollDelay", 50), b = GetProfileInt("windows", "DragScrollInterval", 50);
    a = a < b ? a : b;
    return a ? a : 1;
}

/** What wait_event has seen. */
#define SAW_NOTHING 0
#define SAW_MOUSE   1
#define SAW_KEY     2
#define SAW_QUIT    3

/**
 * @brief Waits for the mouse or a key. All other messages are handled meanwhile,
 * calls from other tasks among them.
 * @param m receives the message
 * @param ms how long to wait, in milliseconds
 * @return SAW_; SAW_NOTHING when the time is over
 */
static int wait_event(MSG FAR *m, WORD ms)
{
    DWORD began = GetTickCount();
    for (;;) {
        if (!PeekMessage(m, 0, 0, 0, PM_REMOVE)) {      /* (others run meanwhile) */
            if (GetTickCount() - began >= ms)
                return SAW_NOTHING;
            continue;
        }
        if (m->message == WM_QUIT) {
            PostQuitMessage(m->wParam);
            return SAW_QUIT;
        }
        if (m->message >= WM_MOUSEFIRST && m->message <= WM_MOUSELAST) {
            MSG next;
            /* (only where it is now, not each step on the way; but not for as long
             * as the mouse is moved) */
            while (m->message == WM_MOUSEMOVE && GetTickCount() - began < ms && PeekMessage(&next, 0, WM_MOUSEFIRST, WM_MOUSELAST, PM_NOREMOVE) &&
                   next.message == WM_MOUSEMOVE && PeekMessage(&next, 0, WM_MOUSEMOVE, WM_MOUSEMOVE, PM_REMOVE))
                *m = next;
            return SAW_MOUSE;
        }
        if (m->message >= WM_KEYFIRST && m->message <= WM_KEYLAST)
            return SAW_KEY;
        if (m->message >= WM_NCMOUSEMOVE && m->message <= WM_NCMBUTTONDBLCLK)
            return SAW_NOTHING;
        DispatchMessage(m);
    }
}

/**
 * @brief Is a message Esc pressed?
 * @param m the message
 * @return TRUE when it is
 */
static BOOL is_esc(const MSG FAR *m)
{
    return (m->message == WM_KEYDOWN || m->message == WM_SYSKEYDOWN) && m->wParam == VK_ESCAPE;
}

/**
 * @brief OLE2.94, for OLE2THK.DLL: one turn of a drag's loop.
 * @param esc set to TRUE when Esc is pressed
 * @param x receives where the mouse is, when it has moved
 * @param y likewise
 * @param keys receives MK_ bits; a key changes only those of the keyboard
 * @return TRUE when the program is to end: WM_QUIT is in its queue again
 */
BOOL API DODRAGDROPMESSAGESLOOP(BOOL FAR *esc, int FAR *x, int FAR *y, DWORD FAR *keys)
{
    MSG m;
    switch (wait_event(&m, tick())) {
    case SAW_QUIT:
        return TRUE;
    case SAW_MOUSE:
        *x = LOWORD(m.lParam);
        *y = HIWORD(m.lParam);
        *keys = (m.wParam & 0x3F) | (GetKeyState(VK_MENU) < 0 ? ALT : 0);
        break;
    case SAW_KEY:
        if (is_esc(&m))
            *esc = TRUE;
        *keys = (*keys & BUTTONS) | (keys_now() & ~BUTTONS);
    }
    return FALSE;
}

/**
 * @brief OLE2.167, for OLE2THK.DLL: waits until the mouse does something or Esc is
 * pressed.
 * @param esc set to TRUE when it was Esc
 * @param x receives where the mouse is
 * @param y likewise
 * @param keys receives MK_ bits
 */
void API DODRAGDROPWAITMOUSEESC(BOOL FAR *esc, int FAR *x, int FAR *y, DWORD FAR *keys)
{
    POINT p;
    MSG m;
    for (;;)
        switch (wait_event(&m, 1000)) {
        case SAW_QUIT:
            return;
        case SAW_MOUSE:
            *x = LOWORD(m.lParam);
            *y = HIWORD(m.lParam);
            *keys = (m.wParam & 0x3F) | (GetKeyState(VK_MENU) < 0 ? ALT : 0);
            return;
        case SAW_KEY:
            if (!is_esc(&m))
                break;
            GetCursorPos(&p);
            *esc = TRUE;
            *x = p.x;
            *y = p.y;
            *keys = keys_now();
            return;
        }
}

/* ---- the drag ---- */

typedef struct DRAG {
    DATA FAR *data;
    SOURCE FAR *from;
    DWORD ok;                           /* the effects the source allows */
    HWND  over;                         /* the window the pointer is over, if it is registered */
    TARGET FAR *to;                     /* its target */
    POINT at;
    WORD  keys;
} DRAG;

/**
 * @brief Has the source show what would happen now; or shows it for it.
 * @param d the drag
 * @param e the effect
 */
static void show(DRAG FAR *d, DWORD e)
{
    if (d->from->v->GiveFeedback(d->from, e) == S_DEFAULTCURSOR)
        SETDRAGDROPCURSOR(e);
}

/**
 * @brief The effect a target has chosen, as far as it is allowed.
 * @param d the drag
 * @param h what the target's method has returned
 * @param e what it has chosen
 * @return the effect; none after an error
 */
static DWORD allowed(DRAG FAR *d, HRES h, DWORD e)
{
    return BAD(h) ? 0 : e & (d->ok | SCROLL);
}

/**
 * @brief The pointer leaves the target it is over, if it is over one.
 * @param d the drag
 * @return TRUE when it was
 */
static BOOL leave(DRAG FAR *d)
{
    TARGET FAR *t = d->to;
    d->over = 0;
    d->to = 0;
    if (!t)
        return FALSE;
    t->v->DragLeave(t);
    RELEASE(t);
    return TRUE;
}

/**
 * @brief Tells the target the pointer is over that it is there, and those it has
 * left and come to.
 * @param d the drag
 * @param effect set to 0 when a target has been left
 */
static void turn(DRAG FAR *d, DWORD FAR *effect)
{
    HWND w = window_at(d->at);
    DWORD e;
    HRES h;
    if (w != d->over) {
        if (leave(d)) {
            *effect = 0;
            show(d, 0);
        }
        d->over = w;
        if (w)
            d->to = target_of(w);
        if (d->to) {
            e = d->ok;
            h = d->to->v->DragEnter(d->to, d->data, d->keys, d->at.x, d->at.y, &e);
            show(d, allowed(d, h, e));
        }
    }
    if (d->to) {
        e = d->ok;
        h = d->to->v->DragOver(d->to, d->keys, d->at.x, d->at.y, &e);
        show(d, allowed(d, h, e));
    }
}

/**
 * @brief OLE2.37, DoDragDrop: lets the user drag something, until the source says
 * that it is dropped or given up.
 * @param data what is dragged
 * @param from the source, which is asked at every turn whether to go on
 * @param ok the effects it allows, DROPEFFECT_
 * @param effect receives the effect the target has chosen; 0 when it was given up
 *         or left; as it was when there has been no target at all
 * @return the source's answer that ended it: DRAGDROP_S_DROP, DRAGDROP_S_CANCEL or
 *         an error; E_ARG; E_FAIL when the program is to end
 */
HRES API DODRAGDROP(DATA FAR *data, SOURCE FAR *from, DWORD ok, DWORD FAR *effect)
{
    HCURSOR was;
    DRAG d;
    BOOL esc = FALSE;
    WORD ms;
    HWND w;
    MSG m;
    HRES h;
    DWORD e;
    if (!WPTR(effect, 4) || !VALID(from) || !VALID(data))
        return E_ARG;
    w = clip_window();
    if (!w)
        return E_MEMORY;
    d.data = data;
    d.from = from;
    d.ok = ok;
    d.over = 0;
    d.to = 0;
    GetCursorPos(&d.at);
    d.keys = keys_now();
    ms = tick();
    known_set(KNOWN_DRAG, data);
    was = GetCursor();
    SetCapture(w);
    for (;;) {
        h = from->v->QueryContinueDrag(from, esc, d.keys);
        if (h != OK)
            break;
        turn(&d, effect);
        switch (wait_event(&m, ms)) {
        case SAW_QUIT:
            h = E_FAIL;
            break;
        case SAW_MOUSE:
            d.at = m.pt;
            break;
        case SAW_KEY:
            if (is_esc(&m))
                esc = TRUE;
            break;
        case SAW_NOTHING:
            /* (a move can be lost while another task is called: COMPOBJ.DLL) */
            GetCursorPos(&d.at);
        }
        if (h != OK)
            break;
        d.keys = keys_now();
    }
    ReleaseCapture();
    if (h == S_DROP && d.to) {
        e = ok;
        d.to->v->Drop(d.to, data, d.keys, d.at.x, d.at.y, &e);
        *effect = e;
        RELEASE(d.to);
    } else if (leave(&d))
        *effect = 0;
    SetCursor(was);
    known_set(KNOWN_DRAG, 0);
    return h;
}
