/**
 * @file o2_p3_drag.c
 * @brief OLE2.DLL's drag and drop within one program: the source moves the
 *        pointer itself, step by step, over windows of all kinds, and every call
 *        on both sides is logged. What is said again and again is logged once.
 */
#include "o2_do.h"

static const GUID I_source = {0x121, 0, 0, {0xC0,0,0,0,0,0,0,0x46}}, I_target = {0x122, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static char last[3][80];

/** @brief Logs a line, unless the last one of its kind was the same. */
static void once(int kind, LPSTR t)
{
    if (!lstrcmp(last[kind], t)) return;
    lstrcpy(last[kind], t);
    out("%s\r\n", t);
}
static void fresh(void) { last[0][0] = last[1][0] = last[2][0] = 0; }

/* ---- targets ---- */

static DWORD answer = DROPEFFECT_COPY, scode;   /* what they say */
typedef struct TGT { IDropTargetVtbl FAR *v; DWORD refs; int id; } TGT;
static HRESULT API_ t_query(IDropTarget FAR *p, REFIID r, LPVOID FAR *pp)
{
    *pp = NULL;
    if (_fmemcmp(r, &I_unk, 16) && _fmemcmp(r, &I_target, 16)) return ResultFromScode(E_NOINTERFACE);
    ((TGT FAR *)p)->refs++; *pp = p; return NOERROR;
}
static ULONG API_ t_addref(IDropTarget FAR *p) { return ++((TGT FAR *)p)->refs; }
static ULONG API_ t_release(IDropTarget FAR *p) { return --((TGT FAR *)p)->refs; }
static HRESULT API_ t_enter(IDropTarget FAR *p, LPDATAOBJECT d, DWORD k, POINTL pt, DWORD FAR *e)
{
    fresh();
    out("  T%d enter own %d keys %lx at %ld,%ld effect %lx\r\n", ((TGT FAR *)p)->id, d == &the_data, k, pt.x, pt.y, *e);
    *e = answer; return ResultFromScode(scode);
}
static HRESULT API_ t_over(IDropTarget FAR *p, DWORD k, POINTL pt, DWORD FAR *e)
{
    char t[80];
    wsprintf(t, "  T%d over keys %lx at %ld,%ld effect %lx", ((TGT FAR *)p)->id, k, pt.x, pt.y, *e); once(0, t);
    *e = answer; return ResultFromScode(scode);
}
static HRESULT API_ t_leave(IDropTarget FAR *p) { out("  T%d leave\r\n", ((TGT FAR *)p)->id); fresh(); return ResultFromScode(scode); }
static HRESULT API_ t_drop(IDropTarget FAR *p, LPDATAOBJECT d, DWORD k, POINTL pt, DWORD FAR *e)
{
    out("  T%d drop own %d keys %lx at %ld,%ld effect %lx\r\n", ((TGT FAR *)p)->id, d == &the_data, k, pt.x, pt.y, *e);
    *e = answer; return ResultFromScode(scode);
}
static IDropTargetVtbl tgt_v = { t_query, t_addref, t_release, t_enter, t_over, t_leave, t_drop };
static TGT T1 = { &tgt_v, 1, 1 }, T2 = { &tgt_v, 1, 2 }, T3 = { &tgt_v, 1, 3 };

/* ---- the source, with its steps ---- */

static int run, step;
static DWORD step_at;
static int feedbacks, asked;
static DWORD src_refs = 1;
static HRESULT API_ s_query(IDropSource FAR *p, REFIID r, LPVOID FAR *pp)
{
    *pp = NULL;
    if (_fmemcmp(r, &I_unk, 16) && _fmemcmp(r, &I_source, 16)) return ResultFromScode(E_NOINTERFACE);
    src_refs++; *pp = p; return NOERROR;
}
static ULONG API_ s_addref(IDropSource FAR *p) { (void)p; return ++src_refs; }
static ULONG API_ s_release(IDropSource FAR *p) { (void)p; return --src_refs; }

/** @brief Moves the pointer and tells the window that has the mouse, as USER does when the mouse is moved by hand. */
static void go(int x, int y, WORD keys)
{
    POINT p;
    p.x = x; p.y = y;
    SetCursorPos(x, y);
    ScreenToClient(GetCapture(), &p);
    PostMessage(GetCapture(), WM_MOUSEMOVE, keys, MAKELONG(p.x, p.y));
}

/** @brief Posts a key to the window that has the mouse. */
static void key(WORD vk, BOOL down)
{
    PostMessage(GetCapture(), down ? WM_KEYDOWN : WM_KEYUP, vk, down ? 1L : 0xC0000001L);
}

static HRESULT API_ s_ask(IDropSource FAR *p, BOOL esc, DWORD k)
{
    static const struct { int x, y; LPSTR what; } at[] = {
        { 10, 10, "on a target" }, { 60, 60, "on its child" }, { 500, 350, "on nothing" }, { 310, 10, "on another" }, { 360, 60, "on its child, a target too" },
        { 10, 10, "back, with a button" }, { 12, 10, "an effect that is not allowed" }, { 14, 10, "scrolling" }, { 16, 10, "errors" }, { 18, 10, "none" },
        { 20, 10, "ctrl down" }, { 22, 10, "ctrl up" }, { 24, 10, "escape" }, { 26, 10, "the end" }
    };
    char t[80];
    (void)p;
    if (!asked++ && run) go(run == 3 ? 500 : 10, run == 3 ? 350 : 10 + run, 0);
    wsprintf(t, "  S asked esc %d keys %lx", esc, k); once(1, t);
    if (run && GetTickCount() - step_at > 500) {
        if (run == 1) return ResultFromScode(DRAGDROP_S_CANCEL);
        if (run == 2) return ResultFromScode(E_FAIL);
        if (run >= 3) return ResultFromScode(DRAGDROP_S_DROP);
    }
    if (run || GetTickCount() - step_at < 400) return NOERROR;
    step_at = GetTickCount();
    answer = DROPEFFECT_COPY; scode = S_OK;
    if (step == 14) return ResultFromScode(DRAGDROP_S_DROP);
    fresh();
    out("%s\r\n", at[step].what);
    if (step == 6) answer = DROPEFFECT_LINK;
    if (step == 7) answer = DROPEFFECT_SCROLL | DROPEFFECT_MOVE;
    if (step == 8) scode = E_FAIL;
    if (step == 9) answer = DROPEFFECT_NONE;
    if (step == 10) key(VK_CONTROL, TRUE);
    if (step == 11) key(VK_CONTROL, FALSE);
    if (step == 12) key(VK_ESCAPE, TRUE);
    if (step < 12) go(at[step].x, at[step].y, step == 5 || step == 10 ? MK_LBUTTON : 0);
    step++;
    return NOERROR;
}
static HRESULT API_ s_show(IDropSource FAR *p, DWORD e)
{
    char t[80];
    (void)p;
    feedbacks++;
    wsprintf(t, "  S shows %lx", e); once(2, t);
    return ResultFromScode(DRAGDROP_S_USEDEFAULTCURSORS);
}
static IDropSourceVtbl src_v = { s_query, s_addref, s_release, s_ask, s_show };
static IDropSource the_source = { &src_v };

LRESULT CALLBACK __export proc(HWND w, UINT m, WPARAM wp, LPARAM lp) { return DefWindowProc(w, m, wp, lp); }

/** @brief Makes a window (of a class of its own: a static one lets the mouse through). */
static HWND window(int x, int y, int w, int h, HWND up, HINSTANCE inst)
{
    return CreateWindow("DragTest", "", up ? WS_CHILD | WS_VISIBLE | WS_BORDER : WS_POPUP | WS_VISIBLE | WS_BORDER, x, y, w, h, up, 0, inst, NULL);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    HWND a, b, c;
    WNDCLASS wc;
    DWORD e;
    HRESULT hr;
    (void)prev, (void)cmd, (void)show;
    log_name = "C:\\P3_DRAG.LOG";
    OleInitialize(NULL);
    _fmemset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc; wc.hInstance = inst; wc.lpszClassName = "DragTest"; wc.hbrBackground = COLOR_WINDOW + 1;
    RegisterClass(&wc);
    quiet = 1;
    offer_it(CF_TEXT, 1, TYMED_HGLOBAL);
    a = window(0, 0, 200, 200, 0, inst); window(40, 40, 80, 80, a, inst);
    b = window(300, 0, 200, 200, 0, inst); c = window(40, 40, 80, 80, b, inst);
    BringWindowToTop(b); BringWindowToTop(a);
    out("register %lx", GetScode(RegisterDragDrop(a, (LPDROPTARGET)&T1)));
    out(" %lx", GetScode(RegisterDragDrop(b, (LPDROPTARGET)&T2)));
    out(" %lx refs %ld\r\n", GetScode(RegisterDragDrop(c, (LPDROPTARGET)&T3)), T1.refs);
    for (run = 0; run < 7; run++) {
        out("== run %d\r\n", run); flush();
        step = 0; fresh(); feedbacks = asked = 0;
        answer = DROPEFFECT_COPY; scode = S_OK;
        if (run == 4) scode = E_FAIL;              /* dropped on one that fails, one that wants nothing, one that wants what it cannot have */
        if (run == 5) answer = DROPEFFECT_NONE;
        if (run == 6) answer = DROPEFFECT_LINK;
        step_at = GetTickCount();
        e = 0x77;
        hr = DoDragDrop(&the_data, &the_source, DROPEFFECT_COPY | DROPEFFECT_MOVE, &e);
        out("  = %lx effect %lx refs %ld %ld T1 %ld\r\n", GetScode(hr), e, data_refs, src_refs, T1.refs);
        out("  (VAR) asked %d shown %d\r\n", asked, feedbacks);
        flush();
    }
    out("revoke %lx", GetScode(RevokeDragDrop(a))); RevokeDragDrop(b); RevokeDragDrop(c);
    out(" refs %ld %ld %ld\r\n", T1.refs, T2.refs, T3.refs);
    out("DONE\r\n");
    flush();
    OleUninitialize();
    return 0;
}
