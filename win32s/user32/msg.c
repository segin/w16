/*
 * msg.c - messages between Win32 code and 16-bit USER, for w16's USER32
 * (ARCHITECTURE.md 12.23a).
 *
 * A Win32 window procedure is a 16-bit procedure for USER: WIN32S16's
 * callback stub (mode W32S_CB_WNDPROC_DATA) calls wp_in here with the Win32
 * procedure as its data, and wp_in converts the message, calls it and
 * converts back. A message a Win32 program sends or passes on
 * (SendMessage, DefWindowProc, CallWindowProc to a 16-bit procedure) is
 * converted the other way. The differences (Win32 Programmer's Reference,
 * "Win32 messages and Windows 3.1"):
 *   - parameters packed differently: WM_COMMAND, WM_ACTIVATE, WM_HSCROLL,
 *     WM_VSCROLL, WM_MENUSELECT, WM_MENUCHAR, WM_PARENTNOTIFY,
 *     WM_VKEYTOITEM, WM_CHARTOITEM, WM_MDIGETACTIVE, WM_MDISETMENU;
 *   - WM_CTLCOLOR, one message in 16 bits, seven in Win32 (CTLCOLOR_* in
 *     the 16-bit lParam's high word);
 *   - structures whose fields are wider in Win32 (CREATESTRUCT,
 *     MINMAXINFO, WINDOWPOS, NCCALCSIZE_PARAMS, MEASUREITEMSTRUCT,
 *     DRAWITEMSTRUCT, DELETEITEMSTRUCT, COMPAREITEMSTRUCT, MDICREATESTRUCT
 *     for WM_MDICREATE and in an MDI child's WM_CREATE): copied both
 *     ways, the changes copied back;
 *   - pointers: a Win32 pointer gets a 16:16 one over the same memory, a
 *     16:16 one its flat address;
 *   - the controls' messages, WM_USER-based in 16 bits, numbered on their
 *     own in Win32 (EM_ B0h, BM_ F0h, CB_ 140h, STM_ 170h, LB_ 180h), with
 *     some parameters changed (EM_GETSEL, EM_SETSEL, EM_LINESCROLL,
 *     CB_GETEDITSEL, int arrays, RECTs, strings).
 * A control message that 16-bit code sends to a control of 3.1's own with a
 * Win32 procedure on it comes in Win32's number and form too (W32MG); to
 * any other Win32 window it goes as it is (WM_USER is the program's own).
 */
#include "thunk32.h"
#include "user32i.h"

#pragma pack(push, 1)
typedef struct {
    u32 lpCreateParams;
    u16 hInstance, hMenu, hwndParent;
    s16 cy, cx, y, x;
    u32 style, lpszName, lpszClass, dwExStyle;
} CREATESTRUCT16;
typedef struct { POINT16 pt[5]; } MINMAXINFO16;
typedef struct { u16 hwnd, hwndInsertAfter; s16 x, y, cx, cy; u16 flags; } WINDOWPOS16;
typedef struct { RECT16 rgrc[3]; u32 lppos; } NCCALCSIZE16;
typedef struct { u16 CtlType, CtlID, itemID, itemWidth, itemHeight; u32 itemData; } MEASUREITEM16;
typedef struct {
    u16 CtlType, CtlID, itemID, itemAction, itemState, hwndItem, hDC;
    RECT16 rcItem;
    u32 itemData;
} DRAWITEM16;
typedef struct { u16 CtlType, CtlID, itemID, hwndItem; u32 itemData; } DELETEITEM16;
typedef struct {
    u16 CtlType, CtlID, hwndItem, itemID1;
    u32 itemData1;
    u16 itemID2;
    u32 itemData2;
} COMPAREITEM16;
typedef struct {
    u32 szClass, szTitle;
    u16 hOwner;
    s16 x, y, cx, cy;
    u32 style, lParam;
} MDICREATESTRUCT16;
#pragma pack(pop)

typedef struct { u32 lpCreateParams, hInstance, hMenu, hwndParent; s32 cy, cx, y, x;
                 u32 style, lpszName, lpszClass, dwExStyle; } CREATESTRUCT32;
typedef struct { u32 szClass, szTitle, hOwner; s32 x, y, cx, cy; u32 style, lParam; } MDICREATESTRUCT32;
typedef struct { s32 x, y; } POINT32;
typedef struct { s32 left, top, right, bottom; } RECT32;
typedef struct { POINT32 pt[5]; } MINMAXINFO32;
typedef struct { u32 hwnd, hwndInsertAfter; s32 x, y, cx, cy; u32 flags; } WINDOWPOS32;
typedef struct { RECT32 rgrc[3]; u32 lppos; } NCCALCSIZE32;
typedef struct { u32 CtlType, CtlID, itemID, itemWidth, itemHeight, itemData; } MEASUREITEM32;
typedef struct { u32 CtlType, CtlID, itemID, itemAction, itemState, hwndItem, hDC;
                 RECT32 rcItem; u32 itemData; } DRAWITEM32;
typedef struct { u32 CtlType, CtlID, itemID, hwndItem, itemData; } DELETEITEM32;
typedef struct { u32 CtlType, CtlID, hwndItem, itemID1, itemData1, itemID2, itemData2,
                 dwLocaleId; } COMPAREITEM32;

#define LOW(v)  ((u32)(v) & 0xFFFFu)
#define HIGH(v) (((u32)(v) >> 16) & 0xFFFFu)
#define MKL(lo, hi) (LOW(lo) | (LOW(hi) << 16))

/* ---- handles of the program ---- */

u32 __stdcall GetModuleHandleA(const char *);

u32 inst_to16(u32 hinst)
{
    return hinst ? t32_inst16() : 0;
}

u32 inst_to32(u32 h16)
{
    h16 &= 0xFFFFu;
    if (h16 && h16 == t32_inst16())
        return GetModuleHandleA(0);
    return h16;
}

/* ---- Win32 procedures and their 16-bit stubs ---- */

typedef struct { u32 proc32, stub16; } PROCMAP;
static PROCMAP *pm;
static u32 npm, cappm;

int __stdcall IsBadCodePtr(u32);

u32 __stdcall wp_in(u32 proc32, u32 hwnd, u32 msg, u32 wp, u32 lp);

/* is it one of ours, or a Win32 procedure? (a 16:16 address is not
   committed Win32 memory) */
int proc_is32(u32 p)
{
    u32 i;
    if (!p)
        return 0;
    for (i = 0; i < npm; i++) {
        if (pm[i].proc32 == p)
            return 1;
        if (pm[i].stub16 == p)
            return 0;
    }
    return !IsBadCodePtr(p);
}

/* a procedure as 16-bit code may call it */
u32 proc_to16(u32 p)
{
    u32 i, s;
    if (!p || !proc_is32(p))
        return p;
    for (i = 0; i < npm; i++)
        if (pm[i].proc32 == p)
            return pm[i].stub16;
    s = t32_cbx((u32)wp_in, 5, T32_CB_WNDPROC_DATA, p);
    if (!s)
        return 0;
    if (npm == cappm) {
        PROCMAP *n = (PROCMAP *)t32_alloc((cappm + 64) * sizeof *n);
        if (!n)
            return s;
        if (pm) {
            t32_copy(n, pm, npm * sizeof *n);
            t32_mfree(pm);
        }
        pm = n;
        cappm += 64;
    }
    pm[npm].proc32 = p;
    pm[npm].stub16 = s;
    npm++;
    return s;
}

/* a procedure as the program sees it: one of our stubs its Win32
   procedure, a 16-bit one as it is (CallWindowProc knows it) */
u32 proc_to32(u32 p)
{
    u32 i;
    for (i = 0; i < npm; i++)
        if (pm[i].stub16 == p)
            return pm[i].proc32;
    return p;
}

/* ---- control messages ---- */


/* a Win32 control message's 16-bit number (0: not one) */
static u32 ctl_msg16(u32 m)
{
    if (m >= 0xE0u && m <= 0xE4u)       /* SBM_ */
        return 0x400u + (m - 0xE0u);
    if (m == 0xE6u)                     /* SBM_SETRANGEREDRAW */
        return 0x402u;
    if (m >= 0xB0u && m <= 0xD8u)       /* EM_ */
        return 0x400u + (m - 0xB0u);
    if (m >= 0xF0u && m <= 0xF7u)       /* BM_ */
        return 0x400u + (m - 0xF0u);
    if (m >= 0x140u && m <= 0x163u)     /* CB_ */
        return 0x400u + (m - 0x140u);
    if (m >= 0x170u && m <= 0x173u)     /* STM_ */
        return 0x400u + (m - 0x170u);
    if (m >= 0x180u && m <= 0x1B0u)     /* LB_ */
        return 0x401u + (m - 0x180u);
    return 0;
}

/**
 * @brief Whether a window may take a button's message in 3.1's numbers:
 *        not one of the other built-in controls (list box, combo box, edit,
 *        static, scroll bar), whose own messages share those numbers.
 * @param hwnd the window
 * @return nonzero for a button or any other class
 */
static int bm_target(u32 hwnd)
{
    static const char *const other[] = { "listbox", "combobox", "edit", "static", "scrollbar",
                                         "combolbox" };
    char c[16];
    u32 i, k;
    if (!GetClassNameA(hwnd, c, sizeof c))
        return 1;
    for (i = 0; i < sizeof other / sizeof other[0]; i++) {
        for (k = 0; other[i][k]; k++)
            if ((c[k] | 0x20) != other[i][k])
                break;
        if (!other[i][k] && !c[k])
            return 0;
    }
    return 1;
}

/**
 * @brief The Win32 number of a control message that 16-bit code sends to
 *        one of 3.1's own control classes (Win32s gives a Win32 procedure
 *        put on such a control Win32's numbers: W32MG).
 * @param hwnd the control
 * @param m the message, WM_USER and up
 * @return the number, 0 when the window or the message is not one of them
 */
static u32 ctl_msg32(u32 hwnd, u32 m)
{
    static const struct { const char *cls; u8 lo, hi; u16 to; } t[] = {
        { "edit", 0, 0x22, 0xB0 }, { "listbox", 1, 0x23, 0x180 }, { "combolbox", 1, 0x23, 0x180 },
        { "combobox", 0, 0x18, 0x140 }, { "button", 0, 6, 0xF0 }, { "static", 0, 1, 0x170 },
        { "scrollbar", 0, 4, 0xE0 }
    };
    char c[16];
    u32 i, k, d = m - 0x400u;
    if (m < 0x400u || d > 0x23u || !GetClassNameA(hwnd, c, sizeof c))
        return 0;
    for (i = 0; i < sizeof t / sizeof t[0]; i++) {
        for (k = 0; t[i].cls[k]; k++)
            if ((c[k] | 0x20) != t[i].cls[k])
                break;
        if (!t[i].cls[k] && !c[k])
            return d >= t[i].lo && d <= t[i].hi ? t[i].to + d - t[i].lo : 0;
    }
    return 0;
}

/* list and combo box strings, but in owner-drawn boxes without strings
   (item data there) */
static int box_has_strings(u32 hwnd, int combo)
{
    u32 st = GetWindowLongA(hwnd, -16);
    if (combo)
        return !(st & 0x30u) || (st & 0x200u);      /* CBS_OWNERDRAW*, CBS_HASSTRINGS */
    return !(st & 0x30u) || (st & 0x40u);           /* LBS_OWNERDRAW*, LBS_HASSTRINGS */
}

/* ---- registered messages other DLLs convert (COMDLG32's FINDMSGSTRING:
   its lParam the program's FINDREPLACE, the dialog's 16-bit one in 16 bits) */

typedef u32 (__stdcall *MSGMAP)(u32 lp, u32 to32);
static struct { u32 msg; MSGMAP fn; } msgmaps[8];

u32 __stdcall W32sMapMessage(u32 msg, u32 fn)
{
    u32 i;
    for (i = 0; i < 8; i++)
        if (!msgmaps[i].msg || msgmaps[i].msg == msg) {
            msgmaps[i].msg = msg;
            msgmaps[i].fn = (MSGMAP)fn;
            return 1;
        }
    return 0;
}

static u32 map_msg(u32 msg, u32 lp, u32 to32)
{
    u32 i;
    if (msg < 0xC000u)
        return lp;
    for (i = 0; i < 8 && msgmaps[i].msg; i++)
        if (msgmaps[i].msg == msg)
            return msgmaps[i].fn(lp, to32);
    return lp;
}

/* a Win32 procedure's 16-bit one (COMDLG32's hooks) */
u32 __stdcall W32sProcTo16(u32 p)
{
    return proc_to16(p);
}

/* ---- an edit control's word-break procedure (EM_SETWORDBREAKPROC) ---- */

typedef int (__stdcall *BREAK32)(char *, int, int, int);

/* 3.1's (LPSTR text, int at, int count, int code) for the Win32 one */
static u32 __stdcall break_in(u32 proc, u32 seg, u32 off, u32 at, u32 n, u32 code)
{
    return (u32)((BREAK32)proc)((char *)t32_flat(MKL(off, seg)), (s16)at, (s16)n, (s16)code);
}

static PROCMAP breaks[16];              /* (more are not made: the control keeps its own) */
static u32 nbreaks;

static u32 break_to16(u32 p)
{
    u32 i;
    if (!p || !proc_is32(p))
        return p;
    for (i = 0; i < nbreaks; i++)
        if (breaks[i].proc32 == p)
            return breaks[i].stub16;
    if (nbreaks == sizeof breaks / sizeof breaks[0])
        return 0;
    breaks[nbreaks].stub16 = t32_cbx((u32)break_in, 5, T32_CB_WORDS_DATA, p);
    if (!breaks[nbreaks].stub16)
        return 0;
    breaks[nbreaks].proc32 = p;
    return breaks[nbreaks++].stub16;
}

static u32 break_to32(u32 p)
{
    u32 i;
    for (i = 0; i < nbreaks; i++)
        if (breaks[i].stub16 == p)
            return breaks[i].proc32;
    return p;
}

/* ---- the conversions ---- */

u32 __stdcall GetSubMenu(u32 hmenu, u32 pos);
u32 __stdcall GetMenuItemCount(u32 hmenu);
static int is_mdiclient(u32 hwnd);

/* a size or place that may be CW_USEDEFAULT, and an ID or index that may
   be -1 ("none") */
#define DEF32(v)    ((v) == (s16)0x8000 ? (s32)0x80000000 : (s32)(v))
#define DEF16(v)    ((v) == (s32)0x80000000 ? (s16)0x8000 : (s16)(v))
#define ID32(v)     ((v) == 0xFFFFu ? 0xFFFFFFFFu : (u32)(v))

typedef struct { u32 dwData, cbData, lpData; } COPYDATA;     /* (alike in 16 bits) */

/* WM_MENUSELECT's item: a popup is its handle in 16 bits, its place in
   its menu in Win32 */
static u32 popup_place(u32 menu, u32 popup)
{
    u32 i, n = (u32)GetMenuItemCount(menu);
    for (i = 0; n != 0xFFFFFFFFu && i < n; i++)
        if (LOW(GetSubMenu(menu, i)) == popup)
            return i;
    return popup;
}

/* what a conversion leaves to undo */
enum { K_NONE, K_FREE, K_CREATE, K_MINMAX, K_WINPOS, K_NCCALC, K_NCRECT, K_MEASURE,
       K_DRAW, K_DELETE, K_COMPARE, K_RECT, K_GETSEL, K_MDIACTIVE, K_INTS, K_INTSOUT,
       K_LBTEXT, K_MDICREATE, K_GETBREAK, K_SBRANGE };

typedef struct {
    u32 kind;
    u32 lp0, wp0;           /* the message's own */
    u32 p16;                /* a 16:16 pointer to free */
    u32 p16b;
    void *mem;              /* a buffer to free */
    u32 n;
    union {
        CREATESTRUCT16 cs16;
        CREATESTRUCT32 cs32;
        MINMAXINFO16 mm16;
        MINMAXINFO32 mm32;
        WINDOWPOS16 wp16;
        WINDOWPOS32 wp32;
        MEASUREITEM16 mi16;
        MEASUREITEM32 mi32;
        DRAWITEM16 di16;
        DRAWITEM32 di32;
        DELETEITEM16 de16;
        DELETEITEM32 de32;
        COMPAREITEM16 ci16;
        COMPAREITEM32 ci32;
        RECT16 r16;
        RECT32 r32;
        MDICREATESTRUCT16 mc16;
        u8 raw[64];
    } u;
    union {
        MDICREATESTRUCT32 mc32;
        NCCALCSIZE16 nc16;
        NCCALCSIZE32 nc32;
        WINDOWPOS16 wp16;
        WINDOWPOS32 wp32;
    } v;
} CONV;

static void r16_from32(RECT16 *d, const RECT32 *s)
{
    d->left = (s16)s->left; d->top = (s16)s->top;
    d->right = (s16)s->right; d->bottom = (s16)s->bottom;
}

static void r32_from16(RECT32 *d, const RECT16 *s)
{
    d->left = s->left; d->top = s->top; d->right = s->right; d->bottom = s->bottom;
}

static void wpos16_from32(WINDOWPOS16 *d, const WINDOWPOS32 *s)
{
    d->hwnd = (u16)s->hwnd; d->hwndInsertAfter = (u16)s->hwndInsertAfter;
    d->x = (s16)s->x; d->y = (s16)s->y; d->cx = (s16)s->cx; d->cy = (s16)s->cy;
    d->flags = (u16)s->flags;
}

static void wpos32_from16(WINDOWPOS32 *d, const WINDOWPOS16 *s)
{
    d->hwnd = s->hwnd;
    d->hwndInsertAfter = (u32)(s32)(s16)s->hwndInsertAfter;  /* HWND_TOPMOST etc. */
    d->x = s->x; d->y = s->y; d->cx = s->cx; d->cy = s->cy;
    d->flags = s->flags;
}

/*
 * Win32 -> 16 bits. *msg, *wp, *lp in Win32 form become 16-bit ones;
 * posted: a message for a queue (no structure or pointer converted).
 */
void m32to16(CONV *c, u32 hwnd, u32 *msg, u32 *wp, u32 *lp, int posted)
{
    u32 m = *msg, w = *wp, l = *lp, m16;
    c->kind = K_NONE;
    c->lp0 = l;
    c->wp0 = w;
    c->mem = 0;
    c->p16 = c->p16b = 0;
    if (m >= 0xC000u) {
        *lp = map_msg(m, l, 0);
        return;
    }
    switch (m) {
    case 0x111:                         /* WM_COMMAND */
    case 0x06:                          /* WM_ACTIVATE */
    case 0x2E:                          /* WM_VKEYTOITEM */
    case 0x2F:                          /* WM_CHARTOITEM */
        *wp = LOW(w);
        *lp = MKL(l, HIGH(w));
        return;
    case 0x11F:                         /* WM_MENUSELECT */
        *wp = LOW(w);
        if ((HIGH(w) & 0x10u) && HIGH(w) != 0xFFFFu && l) {     /* MF_POPUP */
            u32 h = GetSubMenu(l, LOW(w));
            if (h)
                *wp = LOW(h);
        }
        *lp = MKL(HIGH(w), l);
        return;
    case 0x114:                         /* WM_HSCROLL */
    case 0x115:                         /* WM_VSCROLL */
    case 0x120:                         /* WM_MENUCHAR */
        *wp = LOW(w);
        *lp = MKL(HIGH(w), l);
        return;
    case 0x222:                         /* WM_MDIACTIVATE: the client is told whom, a child
                                           who stops (wParam) and starts (lParam) */
        if (is_mdiclient(hwnd)) {
            *wp = LOW(w);
            *lp = 0;
        } else {
            *wp = LOW(l) == LOW(hwnd);
            *lp = MKL(l, w);
        }
        return;
    case 0x210:                         /* WM_PARENTNOTIFY */
        *wp = LOW(w);
        if (LOW(w) == 1 || LOW(w) == 2)     /* WM_CREATE, WM_DESTROY: the child */
            *lp = MKL(l, HIGH(w));
        return;
    case 0x132: case 0x133: case 0x134: case 0x135:
    case 0x136: case 0x137: case 0x138: /* WM_CTLCOLOR* */
        *msg = 0x19;
        *lp = MKL(l, m - 0x132u);
        return;
    case 0x230:                         /* WM_MDISETMENU */
        *wp = 0;
        *lp = MKL(w, l);
        return;
    case 0x234:                         /* WM_MDIREFRESHMENU */
        *msg = 0x230;
        *wp = 1;
        *lp = 0;
        return;
    case 0x229:                         /* WM_MDIGETACTIVE */
        c->kind = K_MDIACTIVE;
        *lp = 0;
        return;
    }
    if (posted)
        return;
    switch (m) {
    case 0x01:                          /* WM_CREATE */
    case 0x81:                          /* WM_NCCREATE */
        if (l) {
            const CREATESTRUCT32 *s = (const CREATESTRUCT32 *)l;
            CREATESTRUCT16 *d = &c->u.cs16;
            d->lpCreateParams = s->lpCreateParams;
            d->hInstance = (u16)inst_to16(s->hInstance);
            d->hMenu = (u16)s->hMenu;
            d->hwndParent = (u16)s->hwndParent;
            d->cy = DEF16(s->cy); d->cx = DEF16(s->cx); d->y = DEF16(s->y); d->x = DEF16(s->x);
            d->style = s->style;
            d->lpszName = t32_str((const char *)s->lpszName);
            d->lpszClass = t32_str((const char *)s->lpszClass);
            d->dwExStyle = s->dwExStyle;
            c->p16 = t32_ptr(d, sizeof *d);
            c->kind = K_CREATE;
            *lp = c->p16;
        }
        return;
    case 0x220:                         /* WM_MDICREATE */
        if (l) {
            /* the MDICREATESTRUCT with 16-bit fields, its strings 16:16
               (Photoshop 4.0.1 makes its documents' windows so) */
            const MDICREATESTRUCT32 *s = (const MDICREATESTRUCT32 *)l;
            MDICREATESTRUCT16 *d = &c->u.mc16;
            d->szClass = s->szClass >> 16 ? t32_str((const char *)s->szClass) : s->szClass;
            d->szTitle = s->szTitle >> 16 ? t32_str((const char *)s->szTitle) : s->szTitle;
            d->hOwner = (u16)inst_to16(s->hOwner);
            d->x = s->x == (s32)0x80000000 ? (s16)0x8000 : (s16)s->x;     /* CW_USEDEFAULT */
            d->y = s->y == (s32)0x80000000 ? (s16)0x8000 : (s16)s->y;
            d->cx = s->cx == (s32)0x80000000 ? (s16)0x8000 : (s16)s->cx;
            d->cy = s->cy == (s32)0x80000000 ? (s16)0x8000 : (s16)s->cy;
            d->style = s->style;
            d->lParam = s->lParam;
            *lp = c->p16 = t32_ptr(d, sizeof *d);
            c->kind = K_MDICREATE;
        }
        return;
    case 0x0C:                          /* WM_SETTEXT */
    case 0x1A:                          /* WM_WININICHANGE */
    case 0x1B:                          /* WM_DEVMODECHANGE */
        if (l >> 16) {
            *lp = c->p16 = t32_str((const char *)l);
            c->kind = K_FREE;
        }
        return;
    case 0x0D:                          /* WM_GETTEXT */
    case 0x30C:                         /* WM_ASKCBFORMATNAME */
        if (l >> 16) {
            *lp = c->p16 = t32_ptr((const void *)l, w);
            c->kind = K_FREE;
        }
        return;
    case 0x24:                          /* WM_GETMINMAXINFO */
        if (l) {
            u32 i;
            for (i = 0; i < 5; i++) {
                c->u.mm16.pt[i].x = (s16)((MINMAXINFO32 *)l)->pt[i].x;
                c->u.mm16.pt[i].y = (s16)((MINMAXINFO32 *)l)->pt[i].y;
            }
            *lp = c->p16 = t32_ptr(&c->u.mm16, sizeof c->u.mm16);
            c->kind = K_MINMAX;
        }
        return;
    case 0x46:                          /* WM_WINDOWPOSCHANGING */
    case 0x47:                          /* WM_WINDOWPOSCHANGED */
        if (l) {
            wpos16_from32(&c->u.wp16, (const WINDOWPOS32 *)l);
            *lp = c->p16 = t32_ptr(&c->u.wp16, sizeof c->u.wp16);
            c->kind = K_WINPOS;
        }
        return;
    case 0x83:                          /* WM_NCCALCSIZE */
        if (!l)
            return;
        if (w) {
            const NCCALCSIZE32 *s = (const NCCALCSIZE32 *)l;
            u32 i;
            for (i = 0; i < 3; i++)
                r16_from32(&c->v.nc16.rgrc[i], &s->rgrc[i]);
            c->v.nc16.lppos = 0;
            if (s->lppos) {
                wpos16_from32(&c->u.wp16, (const WINDOWPOS32 *)s->lppos);
                c->v.nc16.lppos = c->p16b = t32_ptr(&c->u.wp16, sizeof c->u.wp16);
            }
            *lp = c->p16 = t32_ptr(&c->v.nc16, sizeof c->v.nc16);
            c->kind = K_NCCALC;
        } else {
            r16_from32(&c->u.r16, (const RECT32 *)l);
            *lp = c->p16 = t32_ptr(&c->u.r16, sizeof c->u.r16);
            c->kind = K_NCRECT;
        }
        return;
    case 0x2C:                          /* WM_MEASUREITEM */
        if (l) {
            const MEASUREITEM32 *s = (const MEASUREITEM32 *)l;
            MEASUREITEM16 *d = &c->u.mi16;
            d->CtlType = (u16)s->CtlType; d->CtlID = (u16)s->CtlID;
            d->itemID = (u16)s->itemID; d->itemWidth = (u16)s->itemWidth;
            d->itemHeight = (u16)s->itemHeight; d->itemData = s->itemData;
            *lp = c->p16 = t32_ptr(d, sizeof *d);
            c->kind = K_MEASURE;
        }
        return;
    case 0x2B:                          /* WM_DRAWITEM */
        if (l) {
            const DRAWITEM32 *s = (const DRAWITEM32 *)l;
            DRAWITEM16 *d = &c->u.di16;
            d->CtlType = (u16)s->CtlType; d->CtlID = (u16)s->CtlID;
            d->itemID = (u16)s->itemID; d->itemAction = (u16)s->itemAction;
            d->itemState = (u16)s->itemState; d->hwndItem = (u16)s->hwndItem;
            d->hDC = (u16)s->hDC;
            r16_from32(&d->rcItem, &s->rcItem);
            d->itemData = s->itemData;
            *lp = c->p16 = t32_ptr(d, sizeof *d);
            c->kind = K_FREE;
        }
        return;
    case 0x2D:                          /* WM_DELETEITEM */
        if (l) {
            const DELETEITEM32 *s = (const DELETEITEM32 *)l;
            DELETEITEM16 *d = &c->u.de16;
            d->CtlType = (u16)s->CtlType; d->CtlID = (u16)s->CtlID;
            d->itemID = (u16)s->itemID; d->hwndItem = (u16)s->hwndItem;
            d->itemData = s->itemData;
            *lp = c->p16 = t32_ptr(d, sizeof *d);
            c->kind = K_FREE;
        }
        return;
    case 0x39:                          /* WM_COMPAREITEM */
        if (l) {
            const COMPAREITEM32 *s = (const COMPAREITEM32 *)l;
            COMPAREITEM16 *d = &c->u.ci16;
            d->CtlType = (u16)s->CtlType; d->CtlID = (u16)s->CtlID;
            d->hwndItem = (u16)s->hwndItem; d->itemID1 = (u16)s->itemID1;
            d->itemData1 = s->itemData1; d->itemID2 = (u16)s->itemID2;
            d->itemData2 = s->itemData2;
            *lp = c->p16 = t32_ptr(d, sizeof *d);
            c->kind = K_FREE;
        }
        return;
    case 0x4A:                          /* WM_COPYDATA */
        if (l) {
            const COPYDATA *s = (const COPYDATA *)l;
            COPYDATA *d = (COPYDATA *)c->u.raw;
            *d = *s;
            if (s->lpData)
                d->lpData = c->p16b = t32_ptr((const void *)s->lpData, s->cbData);
            *lp = c->p16 = t32_ptr(d, sizeof *d);
            c->kind = K_FREE;
        }
        return;
    case 0x87:                          /* WM_GETDLGCODE: lParam a MSG */
        if (l) {
            t32_msg_in((MSG16 *)c->u.raw, l);
            *lp = c->p16 = t32_ptr(c->u.raw, sizeof(MSG16));
            c->kind = K_FREE;
        }
        return;
    }
    /* the controls': a button's message (BM_) to another built-in control
       stays as it is (Win32's numbers are the controls' own; 3.1's overlap
       in WM_USER: BM_SETCHECK there is a list box's LB_ADDSTRING, which a
       CheckRadioButton range over a list box turned into an empty item:
       OLEDLG's Edit Links) */
    if (m >= 0xF0u && m <= 0xF7u && !bm_target(hwnd))
        return;
    m16 = ctl_msg16(m);
    if (!m16)
        return;
    *msg = m16;
    switch (m) {
    case 0xE2:                          /* SBM_SETRANGE */
    case 0xE6:                          /* SBM_SETRANGEREDRAW */
        *wp = m == 0xE6u;
        *lp = MKL(w, l);
        return;
    case 0xE3:                          /* SBM_GETRANGE: wParam, lParam int *s */
        *wp = 0;
        *lp = 0;
        c->kind = K_SBRANGE;
        return;
    case 0xD0:                          /* EM_SETWORDBREAKPROC */
        *lp = break_to16(l);
        return;
    case 0xD1:                          /* EM_GETWORDBREAKPROC */
        c->kind = K_GETBREAK;
        return;
    case 0xB0:                          /* EM_GETSEL: wParam, lParam DWORD *s */
        *wp = 0;
        *lp = 0;
        c->kind = K_GETSEL;
        return;
    case 0xB1:                          /* EM_SETSEL */
        *wp = 0;
        *lp = (w == 0xFFFFFFFFu) ? 0xFFFFFFFFu : MKL(w, l);
        return;
    case 0xB6:                          /* EM_LINESCROLL: lines in LOWORD, columns in HIWORD */
        *wp = 0;
        *lp = MKL(l, w);
        return;
    case 0xB2:                          /* EM_GETRECT */
    case 0xB3:                          /* EM_SETRECT */
    case 0xB4:                          /* EM_SETRECTNP */
    case 0x198:                         /* LB_GETITEMRECT */
    case 0x152:                         /* CB_GETDROPPEDCONTROLRECT */
        if (l) {
            r16_from32(&c->u.r16, (const RECT32 *)l);
            *lp = c->p16 = t32_ptr(&c->u.r16, sizeof c->u.r16);
            c->kind = K_RECT;
        }
        return;
    case 0xC2:                          /* EM_REPLACESEL */
    case 0x196:                         /* LB_ADDFILE */
        if (l >> 16) {
            *lp = c->p16 = t32_str((const char *)l);
            c->kind = K_FREE;
        }
        return;
    case 0xC4:                          /* EM_GETLINE: the buffer's size in its first word */
        if (l >> 16) {
            *lp = c->p16 = t32_ptr((const void *)l, *(const u16 *)l > 2 ? *(const u16 *)l : 2);
            c->kind = K_FREE;
        }
        return;
    case 0xCB:                          /* EM_SETTABSTOPS */
    case 0x192:                         /* LB_SETTABSTOPS */
        if (l && w) {
            s16 *v = (s16 *)t32_alloc(w * 2);
            u32 i;
            for (i = 0; v && i < w; i++)
                v[i] = (s16)((const s32 *)l)[i];
            c->mem = v;
            *lp = c->p16 = t32_ptr(v, w * 2);
            c->kind = K_FREE;
        }
        return;
    case 0x191:                         /* LB_GETSELITEMS: wParam ints at lParam */
        if (l && w) {
            s16 *v = (s16 *)t32_alloc(w * 2);
            c->mem = v;
            c->n = w;
            *lp = c->p16 = t32_ptr(v, w * 2);
            c->kind = K_INTSOUT;
        }
        return;
    case 0x140:                         /* CB_GETEDITSEL: DWORD *s */
        *wp = 0;
        *lp = 0;
        c->kind = K_GETSEL;
        return;
    case 0x180: case 0x181: case 0x18C: case 0x18F: case 0x1A2:
                                        /* LB_ADD-, INSERT-, SELECT-, FINDSTRING, -EXACT */
        if ((l >> 16) && box_has_strings(hwnd, 0)) {
            *lp = c->p16 = t32_str((const char *)l);
            c->kind = K_FREE;
        }
        return;
    case 0x18D:                         /* LB_DIR */
    case 0x145:                         /* CB_DIR */
        if (l >> 16) {
            *lp = c->p16 = t32_str((const char *)l);
            c->kind = K_FREE;
        }
        return;
    case 0x143: case 0x14A: case 0x14C: case 0x14D: case 0x158:
                                        /* CB_ADD-, INSERT-, FIND-, SELECTSTRING, -EXACT */
        if ((l >> 16) && box_has_strings(hwnd, 1)) {
            *lp = c->p16 = t32_str((const char *)l);
            c->kind = K_FREE;
        }
        return;
    case 0x189:                         /* LB_GETTEXT */
    case 0x148:                         /* CB_GETLBTEXT */
        if (l >> 16) {
            u32 len = 4;
            if (box_has_strings(hwnd, m == 0x148)) {
                u32 t = SendMessageA(hwnd, m == 0x148 ? 0x149 : 0x18A, w, 0);
                len = (t == 0xFFFFFFFFu ? 0 : t) + 1;
                if (len < 4)
                    len = 4;
            }
            *lp = c->p16 = t32_ptr((const void *)l, len);
            c->kind = K_FREE;
        }
        return;
    }
}

/* the result of a Win32 -> 16 message, and what it changed copied back */
u32 m32to16_done(CONV *c, u32 msg32, u32 r)
{
    switch (c->kind) {
    case K_MDICREATE:
        if (c->u.mc16.szClass >> 16)
            t32_unstr(c->u.mc16.szClass, (const char *)((MDICREATESTRUCT32 *)c->lp0)->szClass);
        if (c->u.mc16.szTitle >> 16)
            t32_unstr(c->u.mc16.szTitle, (const char *)((MDICREATESTRUCT32 *)c->lp0)->szTitle);
        r = LOW(r);                     /* the child's HWND */
        break;
    case K_CREATE:
        t32_unstr(c->u.cs16.lpszName, (const char *)((CREATESTRUCT32 *)c->lp0)->lpszName);
        t32_unstr(c->u.cs16.lpszClass, (const char *)((CREATESTRUCT32 *)c->lp0)->lpszClass);
        break;
    case K_MINMAX: {
        u32 i;
        for (i = 0; i < 5; i++) {
            ((MINMAXINFO32 *)c->lp0)->pt[i].x = c->u.mm16.pt[i].x;
            ((MINMAXINFO32 *)c->lp0)->pt[i].y = c->u.mm16.pt[i].y;
        }
        break;
    }
    case K_WINPOS:
        wpos32_from16((WINDOWPOS32 *)c->lp0, &c->u.wp16);
        break;
    case K_NCCALC: {
        NCCALCSIZE32 *d = (NCCALCSIZE32 *)c->lp0;
        u32 i;
        for (i = 0; i < 3; i++)
            r32_from16(&d->rgrc[i], &c->v.nc16.rgrc[i]);
        if (d->lppos)
            wpos32_from16((WINDOWPOS32 *)d->lppos, &c->u.wp16);
        break;
    }
    case K_NCRECT:
    case K_RECT:
        r32_from16((RECT32 *)c->lp0, &c->u.r16);
        break;
    case K_MEASURE:
        ((MEASUREITEM32 *)c->lp0)->itemWidth = c->u.mi16.itemWidth;
        ((MEASUREITEM32 *)c->lp0)->itemHeight = c->u.mi16.itemHeight;
        break;
    case K_GETSEL:
        if (c->wp0)
            *(u32 *)c->wp0 = LOW(r);
        if (c->lp0)
            *(u32 *)c->lp0 = HIGH(r);
        break;
    case K_MDIACTIVE:
        if (c->lp0)
            *(u32 *)c->lp0 = HIGH(r);
        r = LOW(r);
        break;
    case K_GETBREAK:
        r = break_to32(r);
        break;
    case K_SBRANGE:
        if (c->wp0)
            *(s32 *)c->wp0 = (s16)LOW(r);
        if (c->lp0)
            *(s32 *)c->lp0 = (s16)HIGH(r);
        break;
    case K_INTSOUT: {
        u32 i, n = (s32)r > 0 ? r : 0;
        if (n > c->n)
            n = c->n;
        for (i = 0; i < n; i++)
            ((s32 *)c->lp0)[i] = ((s16 *)c->mem)[i];
        break;
    }
    }
    t32_free(c->p16);
    t32_free(c->p16b);
    t32_mfree(c->mem);
    /* the controls' results: a 16-bit -1 (LB_ERR, CB_ERR) is -1 (item
       data, LB_GETITEMDATA and CB_GETITEMDATA, as it is) */
    if (ctl_msg16(msg32) && c->kind != K_GETSEL && c->kind != K_GETBREAK && c->kind != K_SBRANGE && msg32 != 0x199u && msg32 != 0x150u &&
        HIGH(r) == 0 && LOW(r) >= 0xFFFEu)
        r = (u32)(s32)(s16)LOW(r);
    return r;
}

/**
 * @brief A 16-bit MDICREATESTRUCT in Win32 form (CW_USEDEFAULT widened).
 * @param e the Win32 one @param m the 16-bit one
 */
static void mdics32_from16(MDICREATESTRUCT32 *e, const MDICREATESTRUCT16 *m)
{
    e->szClass = m->szClass >> 16 ? t32_flat(m->szClass) : m->szClass;
    e->szTitle = m->szTitle >> 16 ? t32_flat(m->szTitle) : m->szTitle;
    e->hOwner = inst_to32(m->hOwner);
    e->x = DEF32(m->x);
    e->y = DEF32(m->y);
    e->cx = DEF32(m->cx);
    e->cy = DEF32(m->cy);
    e->style = m->style;
    e->lParam = m->lParam;
}

/**
 * @brief Is the window an MDI client (class MDICLIENT)?
 * @param hwnd the window @return nonzero if so
 */
static int is_mdiclient(u32 hwnd)
{
    static const char want[] = "MDICLIENT";
    char b[16];
    T16ARGS a;
    u32 p, i, n;
    USER16(f, "GETCLASSNAME");
    if (!hwnd)
        return 0;
    p = t32_ptr(b, sizeof b);
    a.n = 0;
    t32_w(&a, hwnd);
    t32_d(&a, p);
    t32_w(&a, sizeof b);
    n = t32_call(f, &a) & 0xFFFFu;
    t32_free(p);
    if (n != sizeof want - 1)
        return 0;
    for (i = 0; i < n; i++)
        if ((b[i] & ~0x20) != want[i])
            return 0;
    return 1;
}

/**
 * @brief The parameters of a control's message that 16-bit code sends to a
 *        Win32 procedure on a control of 3.1's own.
 * @param m the message's Win32 number
 * @return the number to give, 0: as it came (a word-break procedure)
 */
static u32 ctl16to32(CONV *c, u32 hwnd, u32 m, u32 *wp, u32 *lp)
{
    u32 w = *wp, l = *lp, i;
    switch (m) {
    case 0xB1:                          /* EM_SETSEL: start and end in lParam */
        if (l == 0xFFFFFFFFu) {
            *wp = 0xFFFFFFFFu;
            *lp = 0;
        } else {
            *wp = (u32)(s32)(s16)LOW(l);
            *lp = (u32)(s32)(s16)HIGH(l);
        }
        break;
    case 0xB6:                          /* EM_LINESCROLL */
        *wp = (u32)(s32)(s16)HIGH(l);
        *lp = (u32)(s32)(s16)LOW(l);
        break;
    case 0xE2:                          /* SBM_SETRANGE */
        *wp = (u32)(s32)(s16)LOW(l);
        *lp = (u32)(s32)(s16)HIGH(l);
        return w ? 0xE6u : m;
    case 0xE3:                          /* SBM_GETRANGE */
        *wp = (u32)&c->u.r32.left;
        *lp = (u32)&c->u.r32.top;
        c->u.r32.left = c->u.r32.top = 0;
        c->kind = K_SBRANGE;
        break;
    case 0xD0: case 0xD1:               /* EM_SET-, GETWORDBREAKPROC */
        return 0;
    case 0xB2: case 0xB3: case 0xB4: case 0x198: case 0x152:    /* a RECT */
        if (l) {
            r32_from16(&c->u.r32, (const RECT16 *)t32_flat(l));
            *lp = (u32)&c->u.r32;
            c->kind = K_NCRECT;
        }
        break;
    case 0xC2: case 0xC4: case 0x196: case 0x18D: case 0x145:   /* a string or a buffer */
        if (l >> 16)
            *lp = t32_flat(l);
        break;
    case 0x180: case 0x181: case 0x189: case 0x18C: case 0x18F: case 0x1A2:
        if ((l >> 16) && box_has_strings(hwnd, 0))
            *lp = t32_flat(l);
        else if ((l >> 16) && m == 0x189u)
            *lp = t32_flat(l);          /* (the item's data goes there) */
        break;
    case 0x143: case 0x148: case 0x14A: case 0x14C: case 0x14D: case 0x158:
        if ((l >> 16) && (m == 0x148u || box_has_strings(hwnd, 1)))
            *lp = t32_flat(l);
        break;
    case 0xCB: case 0x192:              /* EM_, LB_SETTABSTOPS */
        if ((l >> 16) && w) {
            s32 *v = (s32 *)t32_alloc(w * 4);
            const s16 *s = (const s16 *)t32_flat(l);
            for (i = 0; v && i < w; i++)
                v[i] = s[i];
            c->mem = v;
            *lp = (u32)v;
        }
        break;
    case 0x191:                         /* LB_GETSELITEMS */
        if ((l >> 16) && w) {
            c->mem = t32_alloc(w * 4);
            c->n = c->mem ? w : 0;
            *wp = c->n;
            *lp = (u32)c->mem;
            c->kind = K_INTSOUT;
        }
        break;
    }
    return m;
}

/*
 * 16 bits -> Win32: the message 16-bit code sends a Win32 procedure.
 */
void m16to32(CONV *c, u32 hwnd, u32 *msg, u32 *wp, u32 *lp, int posted)
{
    u32 m = *msg, w = *wp, l = *lp;
    c->kind = K_NONE;
    c->lp0 = l;
    c->wp0 = w;
    c->mem = 0;
    c->p16 = c->p16b = 0;
    (void)hwnd;
    if (m >= 0xC000u) {
        *lp = map_msg(m, l, 1);
        return;
    }
    switch (m) {
    case 0x111:                         /* WM_COMMAND */
    case 0x06:                          /* WM_ACTIVATE */
    case 0x2E:                          /* WM_VKEYTOITEM */
    case 0x2F:                          /* WM_CHARTOITEM */
        *wp = MKL(w, HIGH(l));
        *lp = LOW(l);
        return;
    case 0x11F:                         /* WM_MENUSELECT */
        if ((l & 0x10u) && LOW(l) != 0xFFFFu && HIGH(l))        /* MF_POPUP */
            w = popup_place(HIGH(l), LOW(w));
        *wp = MKL(w, LOW(l));
        *lp = HIGH(l);
        return;
    case 0x114:                         /* WM_HSCROLL */
    case 0x115:                         /* WM_VSCROLL */
    case 0x120:                         /* WM_MENUCHAR */
        *wp = MKL(w, LOW(l));
        *lp = HIGH(l);
        return;
    case 0x222:                         /* WM_MDIACTIVATE */
        if (is_mdiclient(hwnd)) {
            *lp = 0;
        } else {
            *wp = HIGH(l);
            *lp = LOW(l);
        }
        return;
    case 0x210:                         /* WM_PARENTNOTIFY */
        if (w == 1 || w == 2) {
            *wp = MKL(w, HIGH(l));
            *lp = LOW(l);
        }
        return;
    case 0x19:                          /* WM_CTLCOLOR */
        *msg = 0x132u + (HIGH(l) <= 6 ? HIGH(l) : 6);
        *lp = LOW(l);
        return;
    case 0x230:                         /* WM_MDISETMENU */
        if (w) {
            *msg = 0x234;
            *wp = *lp = 0;
        } else {
            *wp = LOW(l);
            *lp = HIGH(l);
        }
        return;
    }
    if (posted)
        return;
    if (m >= 0x400u) {
        u32 n = ctl_msg32(hwnd, m);
        if (n && (n = ctl16to32(c, hwnd, n, wp, lp)) != 0)
            *msg = n;
        return;
    }
    switch (m) {
    case 0x229:                         /* WM_MDIGETACTIVE: lParam a BOOL * in Win32 */
        c->n = 0;
        *lp = (u32)&c->n;
        c->kind = K_MDIACTIVE;
        return;
    case 0x4A:                          /* WM_COPYDATA */
        if (l >> 16) {
            COPYDATA *d = (COPYDATA *)c->u.raw;
            *d = *(const COPYDATA *)t32_flat(l);
            if (d->lpData >> 16)
                d->lpData = t32_flat(d->lpData);
            *lp = (u32)d;
        }
        return;
    case 0x01:                          /* WM_CREATE */
    case 0x81:                          /* WM_NCCREATE */
        if (l) {
            const CREATESTRUCT16 *s = (const CREATESTRUCT16 *)t32_flat(l);
            CREATESTRUCT32 *d = &c->u.cs32;
            d->lpCreateParams = s->lpCreateParams;
            d->hInstance = inst_to32(s->hInstance);
            d->hMenu = s->hMenu;
            d->hwndParent = s->hwndParent;
            d->cy = DEF32(s->cy); d->cx = DEF32(s->cx); d->y = DEF32(s->y); d->x = DEF32(s->x);
            d->style = s->style;
            d->lpszName = s->lpszName >> 16 ? t32_flat(s->lpszName) : s->lpszName;
            d->lpszClass = s->lpszClass >> 16 ? t32_flat(s->lpszClass) : s->lpszClass;
            d->dwExStyle = s->dwExStyle;
            if ((s->lpCreateParams >> 16) && is_mdiclient(s->hwndParent)) {
                /* an MDI child's: lpCreateParams its MDICREATESTRUCT, in
                   Win32 form (the Win32 API's contract) */
                mdics32_from16(&c->v.mc32, (const MDICREATESTRUCT16 *)t32_flat(s->lpCreateParams));
                d->lpCreateParams = (u32)&c->v.mc32;
            }
            *lp = (u32)d;
            c->kind = K_CREATE;
        }
        return;
    case 0x220:                         /* WM_MDICREATE */
        if (l >> 16) {
            /* (a Win32 procedure subclassing an MDI client: Photoshop
               4.0.1's gets its own WM_MDICREATE back and hands it on to
               CallWindowProc) */
            mdics32_from16(&c->v.mc32, (const MDICREATESTRUCT16 *)t32_flat(l));
            *lp = (u32)&c->v.mc32;
        }
        return;
    case 0x0C: case 0x0D: case 0x1A: case 0x1B:
                                        /* WM_SETTEXT, WM_GETTEXT, WM_WININICHANGE, ... */
    case 0x30C:                         /* WM_ASKCBFORMATNAME */
        *lp = (l >> 16) ? t32_flat(l) : l;
        return;
    case 0x24:                          /* WM_GETMINMAXINFO */
        if (l) {
            const MINMAXINFO16 *s = (const MINMAXINFO16 *)t32_flat(l);
            u32 i;
            for (i = 0; i < 5; i++) {
                c->u.mm32.pt[i].x = s->pt[i].x;
                c->u.mm32.pt[i].y = s->pt[i].y;
            }
            *lp = (u32)&c->u.mm32;
            c->kind = K_MINMAX;
        }
        return;
    case 0x46:
    case 0x47:                          /* WM_WINDOWPOSCHANG* */
        if (l) {
            wpos32_from16(&c->u.wp32, (const WINDOWPOS16 *)t32_flat(l));
            *lp = (u32)&c->u.wp32;
            c->kind = K_WINPOS;
        }
        return;
    case 0x83:                          /* WM_NCCALCSIZE */
        if (!l)
            return;
        if (w) {
            const NCCALCSIZE16 *s = (const NCCALCSIZE16 *)t32_flat(l);
            u32 i;
            for (i = 0; i < 3; i++)
                r32_from16(&c->v.nc32.rgrc[i], &s->rgrc[i]);
            c->v.nc32.lppos = 0;
            if (s->lppos) {
                wpos32_from16(&c->u.wp32, (const WINDOWPOS16 *)t32_flat(s->lppos));
                c->v.nc32.lppos = (u32)&c->u.wp32;
            }
            *lp = (u32)&c->v.nc32;
            c->kind = K_NCCALC;
        } else {
            r32_from16(&c->u.r32, (const RECT16 *)t32_flat(l));
            *lp = (u32)&c->u.r32;
            c->kind = K_NCRECT;
        }
        return;
    case 0x2C:                          /* WM_MEASUREITEM */
        if (l) {
            const MEASUREITEM16 *s = (const MEASUREITEM16 *)t32_flat(l);
            MEASUREITEM32 *d = &c->u.mi32;
            d->CtlType = s->CtlType; d->CtlID = ID32(s->CtlID); d->itemID = ID32(s->itemID);
            d->itemWidth = s->itemWidth; d->itemHeight = s->itemHeight;
            d->itemData = s->itemData;
            *lp = (u32)d;
            c->kind = K_MEASURE;
        }
        return;
    case 0x2B:                          /* WM_DRAWITEM */
        if (l) {
            const DRAWITEM16 *s = (const DRAWITEM16 *)t32_flat(l);
            DRAWITEM32 *d = &c->u.di32;
            d->CtlType = s->CtlType; d->CtlID = ID32(s->CtlID); d->itemID = ID32(s->itemID);
            d->itemAction = s->itemAction; d->itemState = s->itemState;
            d->hwndItem = s->hwndItem; d->hDC = s->hDC;
            r32_from16(&d->rcItem, &s->rcItem);
            d->itemData = s->itemData;
            *lp = (u32)d;
        }
        return;
    case 0x2D:                          /* WM_DELETEITEM */
        if (l) {
            const DELETEITEM16 *s = (const DELETEITEM16 *)t32_flat(l);
            DELETEITEM32 *d = &c->u.de32;
            d->CtlType = s->CtlType; d->CtlID = ID32(s->CtlID); d->itemID = ID32(s->itemID);
            d->hwndItem = s->hwndItem; d->itemData = s->itemData;
            *lp = (u32)d;
        }
        return;
    case 0x39:                          /* WM_COMPAREITEM */
        if (l) {
            const COMPAREITEM16 *s = (const COMPAREITEM16 *)t32_flat(l);
            COMPAREITEM32 *d = &c->u.ci32;
            d->CtlType = s->CtlType; d->CtlID = ID32(s->CtlID); d->hwndItem = s->hwndItem;
            d->itemID1 = ID32(s->itemID1); d->itemData1 = s->itemData1;
            d->itemID2 = ID32(s->itemID2); d->itemData2 = s->itemData2;
            d->dwLocaleId = 0;
            *lp = (u32)d;
        }
        return;
    case 0x87:                          /* WM_GETDLGCODE */
        if (l) {
            t32_msg_out((u32)c->u.raw, (const MSG16 *)t32_flat(l));
            *lp = (u32)c->u.raw;
        }
        return;
    }
}

/* the result of a 16 -> Win32 message, and what the Win32 code changed
   copied back */
u32 m16to32_done(CONV *c, u32 r)
{
    switch (c->kind) {
    case K_MINMAX: {
        MINMAXINFO16 *d = (MINMAXINFO16 *)t32_flat(c->lp0);
        u32 i;
        for (i = 0; i < 5; i++) {
            d->pt[i].x = (s16)c->u.mm32.pt[i].x;
            d->pt[i].y = (s16)c->u.mm32.pt[i].y;
        }
        break;
    }
    case K_WINPOS:
        wpos16_from32((WINDOWPOS16 *)t32_flat(c->lp0), &c->u.wp32);
        break;
    case K_NCCALC: {
        NCCALCSIZE16 *d = (NCCALCSIZE16 *)t32_flat(c->lp0);
        u32 i;
        for (i = 0; i < 3; i++)
            r16_from32(&d->rgrc[i], &c->v.nc32.rgrc[i]);
        if (d->lppos)
            wpos16_from32((WINDOWPOS16 *)t32_flat(d->lppos), &c->u.wp32);
        break;
    }
    case K_NCRECT:
        r16_from32((RECT16 *)t32_flat(c->lp0), &c->u.r32);
        break;
    case K_MEASURE: {
        MEASUREITEM16 *d = (MEASUREITEM16 *)t32_flat(c->lp0);
        d->itemWidth = (u16)c->u.mi32.itemWidth;
        d->itemHeight = (u16)c->u.mi32.itemHeight;
        break;
    }
    case K_MDIACTIVE:
        r = MKL(r, c->n != 0);
        break;
    case K_SBRANGE:
        r = MKL(c->u.r32.left, c->u.r32.top);
        break;
    case K_INTSOUT: {
        s16 *d = (s16 *)t32_flat(c->lp0);
        u32 i;
        for (i = 0; i < c->n && (s32)i < (s32)r; i++)
            d[i] = (s16)((s32 *)c->mem)[i];
        break;
    }
    }
    t32_mfree(c->mem);
    return r;
}

/* The sends in flight whose wParam has more than 16 bits: 16-bit USER
   carries only its low word, and a 32-bit window procedure (wp_in) given
   the same window, message, low word and lParam gets the whole of it back
   (3.1's Win32s: a list view's LVM_GETNEXTITEM -1, W32CC). Only the
   application's own messages (WM_USER to 0xBFFF): the system's pack their
   high words elsewhere (m32to16). */
#define WIDE_MAX 16
static struct { u32 hwnd, msg, wp, lp; } wide[WIDE_MAX];
static int nwide;

static int wide_push(u32 hwnd, u32 msg, u32 wp, u32 lp)
{
    if (msg < 0x400 || msg >= 0xC000u || !(wp >> 16) || nwide >= WIDE_MAX)
        return 0;
    wide[nwide].hwnd = hwnd & 0xFFFFu;
    wide[nwide].msg = msg;
    wide[nwide].wp = wp;
    wide[nwide].lp = lp;
    nwide++;
    return 1;
}

static void wide_find(u32 hwnd, u32 msg, u32 *wp, u32 lp)
{
    int i;
    for (i = nwide - 1; i >= 0; i--)
        if (wide[i].hwnd == (hwnd & 0xFFFFu) && wide[i].msg == msg && (wide[i].wp & 0xFFFFu) == *wp &&
            wide[i].lp == lp) {
            *wp = wide[i].wp;
            return;
        }
}

/* ---- a control's message kept for a Win32 window procedure ----
   A control message a Win32 program sends goes to 16-bit USER in 3.1's
   numbers (EM_GETSEL as WM_USER, ...), which a Win32 window procedure at
   the other end could not tell from WM_USER's own: the message as sent is
   kept here, and the Win32 procedure that gets its 16-bit form is given it
   as it was sent (as Win32s gives a Win32 control, RICHED32's RICHEDIT,
   or a program's subclass of an edit control, its own message); the
   sender then takes the result as it is. */

#define ORIG_MAX 16
static struct {
    u32 hwnd, m16, wp16, lp16;          /* what 16-bit USER delivers */
    u32 m32, wp32, lp32;                /* what was sent */
    int used;
} orig[ORIG_MAX];
static int norig;

static int orig_find(u32 hwnd, u32 msg, u32 wp, u32 lp)
{
    int i;
    for (i = norig - 1; i >= 0; i--)
        if (!orig[i].used && orig[i].hwnd == (hwnd & 0xFFFFu) && orig[i].m16 == msg &&
            (orig[i].wp16 & 0xFFFFu) == (wp & 0xFFFFu) && orig[i].lp16 == lp)
            return i;
    return -1;
}

/* ---- the window procedure stubs' entry ---- */

typedef u32 (__stdcall *WNDPROC32)(u32, u32, u32, u32);

u32 __stdcall wp_in(u32 proc32, u32 hwnd, u32 msg, u32 wp, u32 lp)
{
    CONV c;
    u32 r;
    if (norig && msg >= 0x400u && msg < 0x500u) {
        int k = orig_find(hwnd, msg, wp, lp);
        if (k >= 0) {
            orig[k].used = 1;
            return ((WNDPROC32)proc32)(hwnd, orig[k].m32, orig[k].wp32, orig[k].lp32);
        }
    }
    if (nwide && msg >= 0x400 && msg < 0xC000u)
        wide_find(hwnd, msg, &wp, lp);
    m16to32(&c, hwnd, &msg, &wp, &lp, 0);
    if (msg == 0x110)                   /* WM_INITDIALOG: res.c's fix-ups first */
        dlg_init(hwnd);
    r = ((WNDPROC32)proc32)(hwnd, msg, wp, lp);
    return m16to32_done(&c, r);
}

/* a 16-bit window procedure (or USER's DefWindowProc and the like) called
   with a Win32 message; extra: a first word (DefFrameProc's MDI client) */
u32 call16_msg(u32 proc16, int has_extra, u32 extra, u32 hwnd, u32 msg, u32 wp, u32 lp)
{
    CONV c;
    T16ARGS a;
    u32 r, msg32 = msg, wp32 = wp, lp32 = lp;
    int pushed, kept = -1;
    m32to16(&c, hwnd, &msg, &wp, &lp, 0);
    pushed = c.kind == K_NONE && msg == msg32 && wide_push(hwnd, msg, wp, lp);
    if (msg != msg32 && ctl_msg16(msg32) && norig < ORIG_MAX) {
        kept = norig++;
        orig[kept].hwnd = hwnd & 0xFFFFu;
        orig[kept].m16 = msg;
        orig[kept].wp16 = wp;
        orig[kept].lp16 = lp;
        orig[kept].m32 = msg32;
        orig[kept].wp32 = wp32;
        orig[kept].lp32 = lp32;
        orig[kept].used = 0;
    }
    a.n = 0;
    t32_w(&a, hwnd);
    if (has_extra)
        t32_w(&a, extra);
    t32_w(&a, msg);
    t32_w(&a, wp);
    t32_d(&a, lp);
    r = t32_call(proc16, &a);
    if (pushed)
        nwide--;
    if (kept >= 0) {
        int used = orig[kept].used;
        norig = kept;
        if (used) {
            /* a Win32 procedure had the message as sent: its result as it
               is, the 16-bit copies only freed */
            c.kind = K_NONE;
            m32to16_done(&c, 0, r);
            return r;
        }
    }
    return m32to16_done(&c, msg32, r);
}

/* ---- the API ---- */

static u32 user16(const char *name, u32 *cache)
{
    if (!*cache)
        *cache = t32_proc("USER", name);
    return *cache;
}

u32 __stdcall DefWindowProcA(u32 hwnd, u32 msg, u32 wp, u32 lp)
{
    static u32 f;
    return call16_msg(user16("DEFWINDOWPROC", &f), 0, 0, hwnd, msg, wp, lp);
}

u32 __stdcall DefDlgProcA__(u32 hwnd, u32 msg, u32 wp, u32 lp)
{
    static u32 f;
    return call16_msg(user16("DEFDLGPROC", &f), 0, 0, hwnd, msg, wp, lp);
}

u32 __stdcall DefFrameProcA__(u32 hwnd, u32 client, u32 msg, u32 wp, u32 lp)
{
    static u32 f;
    return call16_msg(user16("DEFFRAMEPROC", &f), 1, client, hwnd, msg, wp, lp);
}

u32 __stdcall DefMDIChildProcA__(u32 hwnd, u32 msg, u32 wp, u32 lp)
{
    static u32 f;
    return call16_msg(user16("DEFMDICHILDPROC", &f), 0, 0, hwnd, msg, wp, lp);
}

u32 __stdcall CallWindowProcA__(u32 proc, u32 hwnd, u32 msg, u32 wp, u32 lp)
{
    if (!proc)
        return 0;
    proc = proc_to32(proc);
    if (proc_is32(proc))
        return ((WNDPROC32)proc)(hwnd, msg, wp, lp);
    return call16_msg(proc, 0, 0, hwnd, msg, wp, lp);
}

u32 __stdcall SendMessageA(u32 hwnd, u32 msg, u32 wp, u32 lp)
{
    static u32 f;
    return call16_msg(user16("SENDMESSAGE", &f), 0, 0, hwnd, msg, wp, lp);
}

u32 __stdcall SendDlgItemMessageA(u32 hdlg, u32 id, u32 msg, u32 wp, u32 lp)
{
    u32 h = GetDlgItem(hdlg, id);
    return h ? SendMessageA(h, msg, wp, lp) : 0;
}

u32 __stdcall PostMessageA(u32 hwnd, u32 msg, u32 wp, u32 lp)
{
    static u32 f;
    CONV c;
    T16ARGS a;
    if (!hwnd)
        return 0;                       /* (3.1's Win32s; 16-bit USER posts to the queue) */
    m32to16(&c, hwnd, &msg, &wp, &lp, 1);
    a.n = 0;
    t32_w(&a, hwnd);
    t32_w(&a, msg);
    t32_w(&a, wp);
    t32_d(&a, lp);
    return t32_call(user16("POSTMESSAGE", &f), &a) & 0xFFFFu;
}

u32 __stdcall GetCurrentThreadId(void);

u32 __stdcall PostThreadMessageA(u32 tid, u32 msg, u32 wp, u32 lp)
{
    static u32 f, t;
    CONV c;
    T16ARGS a;
    if (tid != GetCurrentThreadId())
        return 0;
    m32to16(&c, 0, &msg, &wp, &lp, 1);
    a.n = 0;
    if (!t)
        t = t32_proc("KERNEL", "GETCURRENTTASK");
    t32_w(&a, t32_call(t, &a));
    t32_w(&a, msg);
    t32_w(&a, wp);
    t32_d(&a, lp);
    return t32_call(user16("POSTAPPMESSAGE", &f), &a) & 0xFFFFu;
}

/* a message from the queue */
static u32 get_msg(u32 proc, u32 m32, u32 hwnd, u32 lo, u32 hi, u32 rm, int peek)
{
    MSG16 s;
    CONV c;
    T16ARGS a;
    u32 p, r, msg, wp, lp;
    if (!m32 || !proc)
        return 0;
    /* a filter of Win32 messages: the 16-bit ones (WM_CTLCOLOR* are never
       posted) */
    p = t32_ptr(&s, sizeof s);
    a.n = 0;
    t32_d(&a, p);
    t32_w(&a, hwnd);
    t32_w(&a, lo > 0xFFFFu ? 0xFFFFu : lo);
    t32_w(&a, hi > 0xFFFFu ? 0xFFFFu : hi);
    if (peek)
        t32_w(&a, rm);
    r = t32_call(proc, &a) & 0xFFFFu;
    t32_free(p);
    if (peek && !r)
        return 0;
    t32_msg_out(m32, &s);
    msg = s.message;
    wp = s.wParam;
    lp = s.lParam;
    m16to32(&c, s.hwnd, &msg, &wp, &lp, 1);
    ((u32 *)m32)[1] = msg;
    ((u32 *)m32)[2] = wp;
    ((u32 *)m32)[3] = lp;
    return r;
}

u32 __stdcall GetMessageA(u32 m, u32 hwnd, u32 lo, u32 hi)
{
    static u32 f;
    return get_msg(user16("GETMESSAGE", &f), m, hwnd, lo, hi, 0, 0);
}

u32 __stdcall PeekMessageA(u32 m, u32 hwnd, u32 lo, u32 hi, u32 rm)
{
    static u32 f;
    return get_msg(user16("PEEKMESSAGE", &f), m, hwnd, lo, hi, rm, 1);
}

/* a Win32 MSG (from GetMessage) as the 16-bit one */
static void msg_to16(MSG16 *d, u32 m32)
{
    CONV c;
    u32 msg, wp, lp;
    t32_msg_in(d, m32);
    msg = ((u32 *)m32)[1];
    wp = ((u32 *)m32)[2];
    lp = ((u32 *)m32)[3];
    m32to16(&c, d->hwnd, &msg, &wp, &lp, 1);
    d->message = (u16)msg;
    d->wParam = (u16)wp;
    d->lParam = lp;
}

static u32 msg_call(u32 proc, u32 pre, int has_pre, u32 m32)
{
    MSG16 s;
    T16ARGS a;
    u32 p, r;
    if (!m32 || !proc)
        return 0;
    msg_to16(&s, m32);
    p = t32_ptr(&s, sizeof s);
    a.n = 0;
    if (has_pre)
        t32_w(&a, pre);
    t32_d(&a, p);
    r = t32_call(proc, &a);
    t32_free(p);
    return r;
}

u32 __stdcall TranslateMessage__(u32 m)
{
    static u32 f;
    return msg_call(user16("TRANSLATEMESSAGE", &f), 0, 0, m) & 0xFFFFu;
}

u32 __stdcall DispatchMessageA(u32 m)
{
    static u32 f;
    return msg_call(user16("DISPATCHMESSAGE", &f), 0, 0, m);
}

u32 __stdcall IsDialogMessageA__(u32 hdlg, u32 m)
{
    static u32 f;
    return msg_call(user16("ISDIALOGMESSAGE", &f), hdlg, 1, m) & 0xFFFFu;
}

u32 __stdcall TranslateMDISysAccel__(u32 hclient, u32 m)
{
    static u32 f;
    return msg_call(user16("TRANSLATEMDISYSACCEL", &f), hclient, 1, m) & 0xFFFFu;
}

u32 __stdcall CallMsgFilterA__(u32 m, u32 code)
{
    static u32 f;
    MSG16 s;
    T16ARGS a;
    u32 p, r;
    if (!m)
        return 0;
    msg_to16(&s, m);
    p = t32_ptr(&s, sizeof s);
    a.n = 0;
    t32_d(&a, p);
    t32_w(&a, code);
    r = t32_call(user16("CALLMSGFILTER", &f), &a);
    t32_free(p);
    return r & 0xFFFFu;
}

u32 __stdcall TranslateAcceleratorA__(u32 hwnd, u32 hacc, u32 m)
{
    static u32 f;
    MSG16 s;
    T16ARGS a;
    u32 p, r;
    if (!m)
        return 0;
    msg_to16(&s, m);
    p = t32_ptr(&s, sizeof s);
    a.n = 0;
    t32_w(&a, hwnd);
    t32_w(&a, hacc);
    t32_d(&a, p);
    r = t32_call(user16("TRANSLATEACCELERATOR", &f), &a);
    t32_free(p);
    return (u32)(s32)(s16)r;
}

void __stdcall PostQuitMessage(u32 code)
{
    static u32 f;
    T16ARGS a;
    a.n = 0;
    t32_w(&a, code);
    t32_call(user16("POSTQUITMESSAGE", &f), &a);
}
