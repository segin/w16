/**
 * @file win.c
 * @brief Windows: creation, destruction, the window tree, window data,
 *        enumeration, coordinates and properties.
 *
 * Each window is a WND in USER's local heap followed by its cbWndExtra
 * bytes; the HWND is its near offset (Pietrek, Windows Internals, ch. 4).
 * Siblings are linked through hwndNext in Z order, topmost first; the
 * desktop is the root of the top-level windows.
 *
 * Every message sent can destroy the window it goes to, its parent or any
 * other: after one a window is looked up again (valid_wnd) before its WND
 * is touched (USER audit, items 10 and C11).
 */
#include "user.h"

/* what other files of USER have and user.h does not declare */
LRESULT WINAPI ListBoxWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp);      /* listbox.c */
LRESULT WINAPI ComboLBoxWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
extern LRESULT WINAPI __loadds ComboBoxWndProc(HWND, UINT, WPARAM, LPARAM); /* combo.c */
void free_place(HWND h);                        /* pos.c */
void free_place_ex(HWND h, BOOL quiet);
void minimize_new(HWND h);
BOOL show_msgs(HWND h, BOOL show);
void free_scroll(PWND w);                       /* scroll.c */
void purge_window_msgs(HQUEUE hq, HWND h);      /* msg.c */
void free_window_dcs(HWND h);                   /* dc.c */
void savebits_forget(HWND h);                   /* savebits.c */
void dlg_free_editseg(HWND h);                  /* dlg.c */

static void free_window(PWND w);
static void remove_window(HWND h);
void free_props(PWND w);

/** The desktop, the root of the window tree. */
HWND hwndDesktop;
/** No byte alignment: set around Tile's and Cascade's moves (mdi.c). */
BOOL no_byte_align;

/** WND.flags: the window is freed (user.h has the other bits). */
#define WF_FREED        0x8000L
/** The class of a window. */
#define CLASS_OF(w)     ((PCLS)(w)->cls)
/** The width and height of a rectangle. */
#define RCW(r)          ((r).right - (r).left)
#define RCH(r)          ((r).bottom - (r).top)
/** The atoms of the system's own window classes, dialogs' among them. */
#define ATOM_SYSFIRST   32768u
#define ATOM_DIALOG     32770u
#define ATOM_ICONTITLE  32772u
#define ATOM_SYSLAST    32772u

/**
 * @brief Moves a window sideways so that its client area (class style
 *        CS_BYTEALIGNCLIENT) or itself (CS_BYTEALIGNWINDOW) starts at a
 *        multiple of 8 on screen. An icon is not moved (3.1: Notepad's,
 *        minimised at 21 like the rest).
 *
 * - CS_BYTEALIGNCLIENT: the nearest multiple (probe US5: asked for x 10
 *   and 333, Windows 3.1 put such windows at 12 and 332, their client
 *   areas at 16 and 336), but the next one up for a window being made
 *   (3.1: Notepad made at 22,22 by CW_USEDEFAULT, its client at 26, came
 *   at 28, client 32: boot-test case taskman; at 0 it comes at 4). Not for
 *   a child.
 * - CS_BYTEALIGNWINDOW: the nearest multiple (dialogs, #32770: US4's
 *   message boxes are at 136, 168, 120 where centring gives 137, 169,
 *   122), only as the window is made, not when it is moved (US18 on 3.1: a
 *   dialog-class window made at x 221 went to 224, moved to 213 and to 230
 *   it stayed there; Terminal centres its dialogs at 220); children too
 *   (US33 dlgf: child dialogs 11 and 12 pixels into a client area at x 304
 *   made at 8 and 16).
 *
 * The nearest multiple is so left of the screen as well, hence the mask: a
 * division rounds towards zero, 8 pixels right of where 3.1 puts a window
 * dragged partly off the left edge.
 * @param w    the window, its rectangles set
 * @param made TRUE while CreateWindow makes it, FALSE for a move
 */
void byte_align(PWND w, BOOL made)
{
    WORD cs = CLASS_OF(w)->style;
    int left, dx;
    if (no_byte_align || (w->style & WS_MINIMIZE))
        return;
    if (!(w->style & WS_CHILD) && (cs & CS_BYTEALIGNCLIENT)) {
        left = w->rcClient.left;
        dx = ((left + (made ? 7 : 4)) & ~7) - left;
    } else if (made && (cs & CS_BYTEALIGNWINDOW)) {
        left = w->rcWindow.left;
        dx = ((left + 4) & ~7) - left;
    } else
        return;
    if (dx) {
        OffsetRect(&w->rcWindow, dx, 0);
        OffsetRect(&w->rcClient, dx, 0);
    }
}

/* ---- where a window's WND is ----
   Normally (the layout 3.1's tools know, Schulman ch. 6) the WND and its
   extra bytes are one fixed block of USER's DGROUP and the HWND is its
   offset: PW(h) is DGROUP:h.
   [w16] ExtendedUserHeap=1 (SYSTEM.INI, read at start-up; off by default)
   moves them out: the HWND is still the offset of a fixed DGROUP block,
   but a 4-byte stub {heap number with STUB_SIG, offset}, and the WND
   follows a word holding the HWND in a block of one of up to NWNDHEAPS
   window heaps (local heaps in 64K global blocks of their own, made whole
   so their selectors never change). A window then costs DGROUP the stub
   alone, as Windows 95 did, and thousands fit; but a program that reads
   USER's data directly (Spy-type tools, desktop replacements, debuggers,
   some hook DLLs; TOOLHELP's heap walk shows stubs where WNDs were) does
   not find the WND at DGROUP:HWND. Everything else reaches windows through
   PW/HW/valid_wnd, the one code path both layouts share. */
/** The most window heaps. */
#define NWNDHEAPS 16
/** STUB.sig: 'W' in the high byte, the heap's number in the low one. */
#define STUB_SIG  0x5700
/** What an HWND points to with ExtendedUserHeap=1. */
typedef struct STUB {
    WORD sig;                   /**< STUB_SIG and the number of the window heap */
    WORD off;                   /**< the block there: the HWND, then the WND */
} STUB;
/** The window heaps, the first nwndheaps made. */
static UHEAP uhWnd[NWNDHEAPS];
static int nwndheaps;
/** PW of a handle that is no window (ExtendedUserHeap=1). */
static WND dummy_wnd;
/** The word a window heap's block begins with, the HWND. */
#define STUB_HWND(hp, st)   (*(WORD __far *)MK_FP((hp)->sel, (st)->off))
/** The WND after it. */
#define STUB_WND(hp, st)    ((PWND)MK_FP((hp)->sel, (st)->off + sizeof(WORD)))

/**
 * @brief Makes one more window heap. Its block is shared (USER's, as
 *        uheap.c's): else it was the task's whose CreateWindow made it, and
 *        every window in it went when that task ended (USER audit
 *        2026-12-09, C2).
 * @return FALSE when there are NWNDHEAPS or there is no memory
 */
static BOOL add_wnd_heap(void)
{
    HGLOBAL g;
    WORD sel;
    if (nwndheaps >= NWNDHEAPS)
        return FALSE;
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_DDESHARE, 0xFFF0);
    if (!g)
        return FALSE;
    sel = HIWORD(GlobalHandle((UINT)g));
    if (!LocalInit(sel, 0x12, 0xFFEF)) {
        GlobalFree(g);
        return FALSE;
    }
    uhWnd[nwndheaps].h = g;
    uhWnd[nwndheaps].sel = sel;
    nwndheaps++;
    return TRUE;
}

/**
 * @brief The window heap a stub names.
 * @param st a stub, or what may be one
 * @return the heap; NULL when st is no stub
 */
static UHEAP *stub_heap(const STUB __near *st)
{
    WORD i = st->sig ^ STUB_SIG;        /* the high byte 0 for a stub */
    return i < (WORD)nwndheaps ? &uhWnd[i] : (UHEAP *)0;
}

/**
 * @brief PW(): the WND of a handle believed live.
 * @param h the handle
 * @return the WND; NULL for 0. Nothing else is checked (valid_wnd does),
 *         but with ExtendedUserHeap=1 what is no stub gives an empty WND
 */
PWND wnd_of(WORD h)
{
    const STUB __near *st;
    UHEAP *hp;
    if (!h)
        return 0;
    if (!ext_user_heap)
        return (PWND)MK_FP(get_ds(), h);
    st = (const STUB __near *)h;
    hp = stub_heap(st);
    return hp ? STUB_WND(hp, st) : (PWND)(WND __near *)&dummy_wnd;
}

/**
 * @brief HW(): the handle of a window.
 * @param w its WND, or NULL
 * @return the handle, 0 for NULL
 */
HWND hwnd_of(PWND w)
{
    if (!w)
        return 0;
    return ext_user_heap ? (HWND)((WORD __far *)w)[-1] : (HWND)FP_OFF(w);
}

/**
 * @brief Gets the memory of a new window, zeroed; with ExtendedUserHeap=1 in
 *        the first window heap with room, a new one if none has any.
 * @param size of the WND and its extra bytes
 * @return the window's handle, 0 if there is no room
 */
static HWND alloc_wnd(WORD size)
{
    STUB __near *st;
    WORD i, off;
    if (!ext_user_heap)
        return (HWND)LocalAlloc(LPTR, size);
    st = (STUB __near *)LocalAlloc(LPTR, sizeof(STUB));
    if (!st)
        return 0;
    for (i = 0; i < (WORD)nwndheaps || add_wnd_heap(); i++) {
        off = uh_alloc(&uhWnd[i], LMEM_FIXED | LMEM_ZEROINIT, size + sizeof(WORD));
        if (off) {
            st->sig = STUB_SIG | i;
            st->off = off;
            STUB_HWND(&uhWnd[i], st) = (WORD)st;
            return (HWND)(WORD)st;
        }
    }
    LocalFree((HLOCAL)st);
    return 0;
}

/**
 * @brief Frees a window's memory; its handle can come back as another window.
 * @param h the window
 */
static void free_wnd(HWND h)
{
    STUB __near *st = (STUB __near *)(WORD)h;
    if (h == hwndActivePrev)
        hwndActivePrev = 0;
    if (ext_user_heap)
        uh_free(&uhWnd[st->sig & 0xFF], st->off);
    LocalFree((HLOCAL)h);
}

/** A word of USER's DGROUP. */
#define DSWORD(o)       (*(WORD __near *)(o))
/** DGROUP:6, where the local heap's information block is (0: no heap). */
#define DS_LOCALINFO    DSWORD(6)
/** The information block: its first block, the same for both KERNELs; the
    last block and the signature "LH" are where each has them. */
#define LI_FIRST        0x06
#define LI_LAST286      0x08
#define LI_LAST386      0x0A
#define LI_MAGIC286     0x22
#define LI_MAGIC386     0x28
#define LI_SIG          0x484C
/** A block's two words before its data: the previous block's address with
    these flags in the low bits, and the next one's. */
#define LA_SIZE         4
#define LA_FLAGS        3
#define LA_FIXEDBUSY    1
/** local_last_field's answer for a heap it does not know. */
#define LI_UNKNOWN      0xFF

/**
 * @brief Finds out which KERNEL's layout the local heap's information block
 *        has, by its size and the place of its signature.
 * @param info the block's address, DS_LOCALINFO
 * @return the offset of its field with the last block: LI_LAST286,
 *         LI_LAST386, or LI_UNKNOWN
 */
static BYTE local_last_field(WORD info)
{
    WORD size;
    if (info < 0x10 || (info & 3))
        return LI_UNKNOWN;
    size = DSWORD(info - LA_SIZE + 2) - (info - LA_SIZE);
    if (size >= LI_MAGIC386 + 6 && DSWORD(info + LI_MAGIC386) == LI_SIG)
        return LI_LAST386;
    if (size >= LI_MAGIC286 + 6 && DSWORD(info + LI_MAGIC286) == LI_SIG)
        return LI_LAST286;
    return LI_UNKNOWN;
}

/**
 * @brief The size of a fixed block of USER's local heap, checked here rather
 *        than by KERNEL's LocalSize: every use of a window handle asks.
 *        Matches KERNEL's local.c.
 * @param p what may be the block's address
 * @return its usable size, 0 if p is no fixed block in use
 */
static WORD local_fixed_size(WORD p)
{
    static BYTE last_field;             /* 0: not looked yet */
    WORD info, last, block, prev, next;
    if (!p || (p & 3))
        return 0;
    info = DS_LOCALINFO;
    if (!last_field)
        last_field = local_last_field(info);
    if (last_field == LI_UNKNOWN || !info)
        return LocalSize((HLOCAL)p);
    last = DSWORD(info + last_field);
    block = p - LA_SIZE;
    if (block <= DSWORD(info + LI_FIRST) || block >= last)
        return 0;
    prev = DSWORD(block);
    if ((prev & LA_FLAGS) != LA_FIXEDBUSY)
        return 0;
    prev &= ~LA_FLAGS;
    next = DSWORD(block + 2);
    if (next <= block || next > last || prev >= block || prev < DSWORD(info + LI_FIRST))
        return 0;
    if (DSWORD(prev + 2) != block || (DSWORD(next) & ~LA_FLAGS) != block)
        return 0;
    return next - block - LA_SIZE;
}

/**
 * @brief The WND of a handle, if it is a live window: a fixed block of
 *        USER's local heap, large enough, not freed, that points to a class.
 *        The class must be such a block too, with the class signature (any
 *        block of WND's size with a word at 1Ch passed before: USER audit,
 *        item 9). A class with windows is never freed (UnregisterClass and
 *        the module's end leave it), so a window's class is a live one.
 * @param h any value
 * @return the WND, NULL if h is no window
 */
PWND valid_wnd(HWND h)
{
    WORD size = local_fixed_size((WORD)h);
    PWND w;
    if (!ext_user_heap) {
        if (size < sizeof(WND))
            return 0;
        w = (PWND)MK_FP(get_ds(), (WORD)h);
    } else {
        const STUB __near *st = (const STUB __near *)(WORD)h;
        UHEAP *hp;
        if (size < sizeof(STUB) || !(hp = stub_heap(st)) || (st->off & 1) ||
            uh_size(hp, st->off) < sizeof(WND) + sizeof(WORD) || STUB_HWND(hp, st) != (WORD)h)
            return 0;
        w = STUB_WND(hp, st);
    }
    if (!w->cls || (w->flags & WF_FREED) || local_fixed_size(w->cls) < sizeof(CLS) ||
        CLASS_OF(w)->sig != CLS_SIG)
        return 0;
    return w;
}

/* ---- the window tree ---- */

/**
 * @brief The top-level window a window is in.
 * @param h the window
 * @return itself or the ancestor that is no child window; 0 if h is no window
 */
HWND top_level(HWND h)
{
    PWND w = valid_wnd(h);
    while (w && (w->style & WS_CHILD) && w->hwndParent)
        w = PW(w->hwndParent);
    return HW(w);
}

/**
 * @brief Takes a window out of its parent's list of children. Its hwndParent
 *        stays. Nothing happens to one that is not in the list.
 * @param w the window
 */
void unlink_window(PWND w)
{
    PWND p = PW(w->hwndParent);
    HWND h = HW(w);
    HWND __far *link;
    if (!p)
        return;
    for (link = &p->hwndChild; *link; link = &PW(*link)->hwndNext)
        if (*link == h) {
            *link = w->hwndNext;
            break;
        }
    w->hwndNext = 0;
}

/**
 * @brief Puts a window into its parent's list of children.
 * @param w     the window, in no list
 * @param after HWND_TOP, HWND_BOTTOM or the sibling it goes below (the
 *              bottom if that is none). At the top a top-level window that is
 *              not topmost goes under the topmost ones (WS_EX_TOPMOST:
 *              SetWindowPos HWND_TOPMOST, as Windows 3.1's Task List makes
 *              itself)
 */
void link_window(PWND w, HWND after)
{
    PWND p = PW(w->hwndParent), s;
    HWND h = HW(w);
    HWND __far *link;
    if (!p)
        return;
    link = &p->hwndChild;
    if (after == HWND_TOP) {
        if (w->hwndParent == hwndDesktop && !(w->exstyle & WS_EX_TOPMOST))
            while (*link && *link != h && ((s = PW(*link))->exstyle & WS_EX_TOPMOST))
                link = &s->hwndNext;
    } else {
        HWND above = 0;                 /* the window the link just passed belongs to */
        while (*link && (above != after || after == HWND_BOTTOM)) {
            above = *link;
            link = &PW(above)->hwndNext;
        }
    }
    w->hwndNext = *link;
    *link = h;
}

/**
 * @brief Whether a window and all its ancestors have WS_VISIBLE.
 * @param w the window
 * @return TRUE if so
 */
BOOL is_visible(PWND w)
{
    for (; w; w = PW(w->hwndParent))
        if (!(w->style & WS_VISIBLE))
            return FALSE;
    return TRUE;
}

/** A window's text; it has one (WND.text not 0). */
#define TEXTPTR(w)  ((LPCSTR)UH_PTR(&uhStrs[TEXTHEAP(w)], (w)->text))

/**
 * @brief Sets a window's text: a block of a string heap (uheap.c; 3.1 keeps
 *        it out of DGROUP too: US15), WND+32 its handle, 0 for none (an empty
 *        text frees it, as 3.1's does), the heap's number in the flags.
 * @param w the window
 * @param s the text, NULL as an empty one
 * @return FALSE if there is no room for it, the text as it was (3.1's
 *         CreateWindow fails then: US15)
 */
static BOOL set_text(PWND w, LPCSTR s)
{
    WORD heap, t = 0;
    if (s && *s && !(t = uh_text(s, &heap)))
        return FALSE;
    if (w->text)
        uh_free(&uhStrs[TEXTHEAP(w)], w->text);
    w->text = t;
    w->flags = (w->flags & ~WF_TEXTHEAP) | (t ? (DWORD)heap << 16 : 0);
    return TRUE;
}

/**
 * @brief WM_GETMINMAXINFO's defaults (3.1 SDK): the maximised size covers the
 *        screen, the frame off it; the smallest size is the system's, for a
 *        child or popup without a caption its frame (TK75 on 3.1: a popup and
 *        a child with a thick frame alone, made 30 x 10, stayed so; sized to
 *        20 x 5 they came out 20 x 8. UNVERIFIED: the width, here the frame's
 *        as the height).
 * @param w  the window
 * @param mm receives them; ptReserved is not set
 */
void minmax(PWND w, MINMAXINFO __far *mm)
{
    int cxf, cyf;
    if (w->style & WS_THICKFRAME) {
        cxf = sysmet[SM_CXFRAME];
        cyf = sysmet[SM_CYFRAME];
    } else if ((w->style & WS_DLGFRAME) || (w->exstyle & WS_EX_DLGMODALFRAME)) {
        cxf = sysmet[SM_CXDLGFRAME];
        cyf = sysmet[SM_CYDLGFRAME];
    } else {
        cxf = sysmet[SM_CXBORDER];
        cyf = sysmet[SM_CYBORDER];
    }
    mm->ptMaxSize.x = sysmet[SM_CXSCREEN] + 2 * cxf;
    mm->ptMaxSize.y = sysmet[SM_CYSCREEN] + 2 * cyf;
    mm->ptMaxPosition.x = -cxf;
    mm->ptMaxPosition.y = -cyf;
    if ((w->style & (WS_CHILD | WS_POPUP)) && (w->style & WS_CAPTION) != WS_CAPTION) {
        mm->ptMinTrackSize.x = 2 * cxf;
        mm->ptMinTrackSize.y = 2 * cyf;
    } else {
        mm->ptMinTrackSize.x = sysmet[SM_CXMINTRACK];
        mm->ptMinTrackSize.y = sysmet[SM_CYMINTRACK];
    }
    mm->ptMaxTrackSize = mm->ptMaxSize;
}

/* ---- creation ---- */

/** The next CW_USEDEFAULT place: of eight, each a caption and its lines right
    of and below the last, then the first again (3.1, US61). */
static int cascade;

/**
 * @brief Whether WH_SHELL hears of a window: top-level ones without an
 *        owner (US60 on 3.1: no owned popup, no child, no combo box's
 *        list, menu or icon title); as CreateWindow ends, after the window
 *        has been shown, and first in DestroyWindow, before it is hidden.
 *        SHELL.DLL tells Program Manager and WINOA386 (RegisterShellHook).
 * @param h the window
 * @return TRUE if so
 */
static BOOL told_of(HWND h)
{
    PWND w = valid_wnd(h);
    ATOM a;
    if (!w || (w->style & WS_CHILD) || w->hwndOwner || h == hwndDesktop ||
        w->lpfnWndProc == (WNDPROC)ComboLBoxWndProc)
        return FALSE;
    a = CLASS_OF(w)->atom;
    return a < ATOM_SYSFIRST || a > ATOM_SYSLAST || a == ATOM_DIALOG;
}

/**
 * @brief A new window's place in the family: its parent or owner, its menu or
 *        child identifier, and the style bits that follow from them.
 *
 * An overlapped window gets a caption (3.1 SDK), every top-level one
 * WS_CLIPSIBLINGS. A CS_PARENTDC class's child (the system controls, or a
 * class of the program's) drops WS_CLIPSIBLINGS unless its parent clips its
 * children; the combo box keeps it (US33 cs on 3.1: BUTTON, STATIC, EDIT,
 * LISTBOX, SCROLLBAR made with it read back without, COMBOBOX and a class
 * without CS_PARENTDC with it, any of them in a WS_CLIPCHILDREN parent with
 * it; SetWindowLong keeps it).
 * @param w      the new window, its class and instance set
 * @param style  the style asked for
 * @param parent the parent or owner asked for
 * @param menu   the menu or identifier asked for; 0: the class's menu
 * @return the style it gets
 */
static DWORD join_family(PWND w, DWORD style, HWND parent, HMENU menu)
{
    PCLS c = CLASS_OF(w);
    PWND pw = valid_wnd(parent);
    w->hMenu = (WORD)menu;
    if (style & WS_CHILD) {
        w->hwndParent = parent;
        if ((c->style & CS_PARENTDC) && pw && !(pw->style & WS_CLIPCHILDREN) &&
            c->lpfnWndProc != (WNDPROC)ComboBoxWndProc)
            style &= ~WS_CLIPSIBLINGS;
        return style;
    }
    w->hwndParent = hwndDesktop;
    if (pw)
        w->hwndOwner = top_level(parent);
    if (!menu && c->lpszMenuName)
        w->hMenu = (WORD)LoadMenu(w->hInstance, class_menu_name(c));
    if (!(style & WS_POPUP))
        style |= WS_CAPTION;
    return style | WS_CLIPSIBLINGS;
}

/**
 * @brief The size of a window whose size is CW_USEDEFAULT: from its place to
 *        a frame from the screen's right and down to the row of icons
 *        (started first on 3.1 on 640x480: Terminal 636x408 at 0,0; later
 *        ones end at the same right and bottom, and so does one made at
 *        30,30: US61).
 * @param cs its x and y are set; cx and cy are changed
 */
static void default_size(CREATESTRUCT __far *cs)
{
    cs->cx = sysmet[SM_CXSCREEN] - cs->x - sysmet[SM_CXFRAME];
    cs->cy = sysmet[SM_CYSCREEN] - cs->y - sysmet[SM_CYICONSPACING];
}

/**
 * @brief Settles CW_USEDEFAULT in a new window's place and size. Only an
 *        overlapped window has defaults; another gets 0.
 * @param cs the style, place and size as asked for; the last two are changed
 * @param c  the window's class
 * @return the show command: SW_SHOW; with an x of CW_USEDEFAULT and a height
 *         given, that height (UNVERIFIED, and unlikely: the SDK's place for a
 *         show command is y)
 */
static int default_place(CREATESTRUCT __far *cs, PCLS c)
{
    int show = SW_SHOW, step, frame;
    if (cs->style & (WS_CHILD | WS_POPUP)) {
        if (cs->x == CW_USEDEFAULT)
            cs->x = cs->y = 0;
        if (cs->cx == CW_USEDEFAULT)
            cs->cx = cs->cy = 0;
        return show;
    }
    if (cs->x != CW_USEDEFAULT) {
        if (cs->cx == CW_USEDEFAULT)
            default_size(cs);
        return show;
    }
    if (cs->cy != CW_USEDEFAULT && cs->cy)
        show = cs->cy;
    /* (22 on VGA: on 3.1 the second window, after Notepad at 0, came at
       22,22: Clock under TM2, ARCHITECTURE.md 15.5) */
    step = sysmet[SM_CYCAPTION] + 2 * sysmet[SM_CYBORDER];
    cs->x = cs->y = (cascade++ % 8) * step;
    if (cs->y + step > sysmet[SM_CYSCREEN] / 2)
        cascade = 0;
    if (cs->cx == CW_USEDEFAULT) {
        default_size(cs);
        /* CS_BYTEALIGNCLIENT: a client area a whole number of 8 pixels
           wide (Notepad 632x408, then moved to x 4) */
        if (c->style & CS_BYTEALIGNCLIENT) {
            frame = (cs->style & WS_THICKFRAME) ? sysmet[SM_CXFRAME] : sysmet[SM_CXBORDER];
            cs->cx -= (cs->cx - 2 * frame) % 8;
        }
    } else {
        /* a given size: moved back onto the screen (3.1, US61) */
        if (cs->x + cs->cx > sysmet[SM_CXSCREEN])
            cs->x = max(sysmet[SM_CXSCREEN] - cs->cx, 0);
        if (cs->y + cs->cy > sysmet[SM_CYSCREEN])
            cs->y = max(sysmet[SM_CYSCREEN] - cs->cy, 0);
    }
    return show;
}

/**
 * @brief Asks WH_CBT's HCBT_CREATEWND, before any message (US30 cbt on 3.1:
 *        C3 first; also for the icon title window). The hook gets a copy: what
 *        it changes there does not reach the window.
 * @param h  the new window
 * @param cs what it is made with, its place on the screen
 * @return FALSE: no window, a hook's answer was not 0
 */
static BOOL hook_allows(HWND h, const CREATESTRUCT __far *cs)
{
    CREATESTRUCT copy;
    struct { CREATESTRUCT __far *lpcs; HWND hwndInsertAfter; } cw;
    copy = *cs;
    cw.lpcs = &copy;
    cw.hwndInsertAfter = (cs->style & WS_CHILD) ? (HWND)HWND_BOTTOM : (HWND)HWND_TOP;
    return !cbt_hook(HCBT_CREATEWND, (WPARAM)h, (LPARAM)(void __far *)&cw);
}

/**
 * @brief Sends a new window WM_GETMINMAXINFO and keeps its size within the
 *        tracking sizes (the smallest: TK75 on 3.1, an overlapped window and
 *        an MDI child with a caption and a thick frame made 30 x 10 or 0 x 0
 *        came out 102 x 26; a popup or plain child with a thick frame and no
 *        caption stayed 30 x 10).
 * @param h  the window
 * @param cs its size, which is changed, as is the window's rectangle
 * @return FALSE when the window is gone
 */
static BOOL limit_size(HWND h, CREATESTRUCT __far *cs)
{
    MINMAXINFO mm;
    PWND w = PW(h);
    minmax(w, &mm);
    send_message(h, WM_GETMINMAXINFO, 0, (LPARAM)(MINMAXINFO __far *)&mm);
    if (!(w = valid_wnd(h)))
        return FALSE;
    cs->cx = max(max(min(cs->cx, mm.ptMaxTrackSize.x), mm.ptMinTrackSize.x), 0);
    cs->cy = max(max(min(cs->cy, mm.ptMaxTrackSize.y), mm.ptMinTrackSize.y), 0);
    w->rcWindow.right = w->rcWindow.left + cs->cx;
    w->rcWindow.bottom = w->rcWindow.top + cs->cy;
    return TRUE;
}

/**
 * @brief Sends a new window its first WM_SIZE and WM_MOVE, or leaves them to
 *        the first show (WF_SENDSIZE).
 *
 * An overlapped (top-level, not popup) window gets them when it is first
 * shown (3.1 trace: Notepad's main window got none in CreateWindow; its
 * WM_SIZE handler places its edit control, which did not exist yet, so w16's
 * early WM_SIZE left the edit at 0,0 instead of 8,2); a child or a popup
 * right after WM_CREATE, hidden or visible (TK71 on 3.1: WM_NCCREATE,
 * WM_NCCALCSIZE, WM_CREATE, WM_SIZE, WM_MOVE, then WM_PARENTNOTIFY and the
 * show). w16 held them back for every hidden window, and StarOffice's
 * StarView, whose MDI children and controls take their size from WM_SIZE,
 * faulted later in its own message 046Eh.
 *
 * w16's list boxes, combo boxes' lists among them, still get theirs at the
 * first show: their whole-item height worked out from an at-create WM_SIZE
 * used the system font's items before the dialog font came, 98 high where
 * 3.1's is 92: boot-test case combo. UNVERIFIED what 3.1's list box does
 * with that WM_SIZE.
 * @param h      the window; it can be gone afterwards
 * @param style  the style it was made with
 * @param parent the parent it was made with
 */
static void first_size(HWND h, DWORD style, HWND parent)
{
    PWND w = PW(h), pw;
    int x, y;
    if (!(style & (WS_CHILD | WS_POPUP)) || w->lpfnWndProc == (WNDPROC)ListBoxWndProc ||
        w->lpfnWndProc == (WNDPROC)ComboLBoxWndProc) {
        w->flags |= WF_SENDSIZE;
        return;
    }
    send_message(h, WM_SIZE, SIZE_RESTORED, MAKELONG(RCW(w->rcClient), RCH(w->rcClient)));
    if (!(w = valid_wnd(h)))
        return;
    x = w->rcClient.left;
    y = w->rcClient.top;
    if ((style & WS_CHILD) && (pw = valid_wnd(parent)) != 0) {
        x -= pw->rcClient.left;
        y -= pw->rcClient.top;
    }
    send_message(h, WM_MOVE, 0, MAKELONG(x, y));
}

/**
 * @brief Gets a new window's memory and fills it in: its class, its place in the
 *        family, its text. It is in no list yet.
 * @param c    the class
 * @param cs   what it is made with; the style is changed to the one it gets
 * @param show receives whether it is to be shown at the end: WS_VISIBLE goes until
 *             then
 * @return the window, 0 if there is no room
 */
static HWND new_window(PCLS c, CREATESTRUCT __far *cs, BOOL *show)
{
    LPCSTR title = cs->lpszName;
    HWND h = alloc_wnd(sizeof(WND) + c->cbWndExtra);
    PWND w;
    if (!h)
        return 0;
    w = PW(h);
    w->cls = (WORD)c;
    c->cwnd++;
    w->hInstance = cs->hInstance;
    w->lpfnWndProc = c->lpfnWndProc;
    w->exstyle = cs->dwExStyle;
    w->hq = hwndDesktop ? cur_hq() : 0;
    cs->style = join_family(w, cs->style, cs->hwndParent, cs->hMenu);
    *show = (cs->style & WS_VISIBLE) && hwndDesktop;
    if (*show)
        cs->style &= ~WS_VISIBLE;
    w->style = cs->style;
    if (title && !ISATOM(title) && !set_text(w, title)) {
        /* the class's menu too (USER audit, item 19) */
        if (!(w->style & WS_CHILD) && !cs->hMenu && w->hMenu)
            DestroyMenu((HMENU)w->hMenu);
        c->cwnd--;
        free_wnd(h);
        return 0;
    }
    return h;
}

/**
 * @brief Changes a child's place from its parent's client area to the screen, or back.
 * @param cs   its style and parent; its place is changed
 * @param sign 1 to the screen, -1 back
 */
static void shift_child(CREATESTRUCT __far *cs, int sign)
{
    PWND pw = (cs->style & WS_CHILD) ? valid_wnd(cs->hwndParent) : (PWND)0;
    if (pw) {
        cs->x += sign * pw->rcClient.left;
        cs->y += sign * pw->rcClient.top;
    }
}

/**
 * @brief Puts a new window at its place, on the screen and in its parent's list. The
 *        first one is the desktop.
 */
static void place_new(HWND h, const CREATESTRUCT __far *cs)
{
    PWND w = PW(h);
    SetRect(&w->rcWindow, cs->x, cs->y, cs->x + cs->cx, cs->y + cs->cy);
    w->rcClient = w->rcWindow;
    if (w->hwndParent)
        link_window(w, (cs->style & WS_CHILD) ? HWND_BOTTOM : HWND_TOP);
    else if (!hwndDesktop)
        hwndDesktop = h;
}

/**
 * @brief Sends a new window WM_NCCREATE, WM_NCCALCSIZE and WM_CREATE.
 *
 * Refused at WM_NCCREATE, it was never made: WM_NCDESTROY alone (US29 nc on 3.1:
 * WM_NCCREATE, WM_NCDESTROY; w16 sent WM_DESTROY too: USER audit, item 18). Refused at
 * WM_CREATE, it is destroyed.
 * @param cs what it is made with; the window procedure can change it
 * @return FALSE if it was refused, or is gone
 */
static BOOL tell_created(HWND h, CREATESTRUCT __far *cs)
{
    LONG r = send_message(h, WM_NCCREATE, 0, (LPARAM)cs);
    PWND w = valid_wnd(h);
    if (!w)
        return FALSE;
    if (!r) {
        send_message(h, WM_NCDESTROY, 0, 0);
        remove_window(h);
        return FALSE;
    }
    calc_client_create(w);
    if (!(w = valid_wnd(h)))
        return FALSE;
    byte_align(w, TRUE);
    r = send_message(h, WM_CREATE, 0, (LPARAM)cs);
    if (!(w = valid_wnd(h)))
        return FALSE;
    if (r == -1) {
        destroy_window(h);
        return FALSE;
    }
    w->flags |= WF_CREATED;
    return TRUE;
}

/** @brief Logs that a class was not found. */
static void log_no_class(LPCSTR name)
{
    ulog("CreateWindow: no class ");
    if (!ISATOM(name))
        ulog(name);
    ulogx("", LOWORD((DWORD)name));
}

/**
 * @brief Makes a window: CreateWindow and CreateWindowEx, their strings
 *        checked, and USER's own windows.
 *
 * WM_GETMINMAXINFO goes to overlapped and thick-frame windows (US29 nc on 3.1: not a
 * popup without a thick frame, with a caption or a maximise box or not; w16 sent it to
 * every popup).
 * @param exstyle the extended style
 * @param clsname the class's name or atom
 * @param title   the text; NULL or an atom: none
 * @param style   the style
 * @param x       place and size, relative to the parent for a child, or
 * @param y       CW_USEDEFAULT
 * @param cx
 * @param cy
 * @param parent  the parent, or the owner of a top-level window
 * @param menu    the menu, or a child's identifier
 * @param hinst   the instance
 * @param param   for WM_CREATE's lpCreateParams
 * @return the window; 0 when it was not made, or is gone already
 */
HWND create_window(DWORD exstyle, LPCSTR clsname, LPCSTR title, DWORD style,
                   int x, int y, int cx, int cy, HWND parent, HMENU menu,
                   HINSTANCE hinst, void __far *param)
{
    PCLS c = find_class(clsname, hinst);
    CREATESTRUCT cs;
    PWND w;
    HWND h;
    BOOL show;
    int sw;
    if (!c) {
        log_no_class(clsname);
        return 0;
    }
    if ((style & WS_CHILD) && !valid_wnd(parent))
        return 0;
    cs.lpCreateParams = param;
    cs.hInstance = hinst;
    cs.hMenu = menu;
    cs.hwndParent = parent;
    cs.cy = cy;
    cs.cx = cx;
    cs.y = y;
    cs.x = x;
    cs.style = style;
    cs.lpszName = title;
    cs.lpszClass = clsname;
    cs.dwExStyle = exstyle;
    h = new_window(c, &cs, &show);
    if (!h)
        return 0;
    style = cs.style;
    sw = default_place(&cs, c);
    shift_child(&cs, 1);                /* up to WM_NCCREATE */
    place_new(h, &cs);
    if (h != hwndDesktop && !hook_allows(h, &cs)) {
        if ((w = valid_wnd(h)) != 0) {
            unlink_window(w);
            free_window(w);
        }
        return 0;
    }
    if (!valid_wnd(h))
        return 0;
    if ((!(style & (WS_CHILD | WS_POPUP)) || (style & WS_THICKFRAME)) && !limit_size(h, &cs))
        return 0;
    shift_child(&cs, -1);
    /* (from here on cs is the window procedure's too) */
    if (!tell_created(h, &cs))
        return 0;
    first_size(h, style, parent);
    /* WS_MINIMIZE: to its icon's place now (US24; pos.c) */
    if ((style & (WS_MINIMIZE | WS_CHILD)) == WS_MINIMIZE && valid_wnd(h))
        minimize_new(h);
    if (!(w = valid_wnd(h)))
        return 0;
    if ((style & WS_CHILD) && !(exstyle & WS_EX_NOPARENTNOTIFY) && valid_wnd(parent))
        send_message(parent, WM_PARENTNOTIFY, WM_CREATE, MAKELONG(h, w->hMenu));
    if (show && valid_wnd(h))
        ShowWindow(h, (style & WS_MINIMIZE) ? SW_SHOWMINIMIZED :
                      (style & WS_MAXIMIZE) ? SW_SHOWMAXIMIZED : sw);
    if (told_of(h))
        shell_notify(HSHELL_WINDOWCREATED, h);
    return valid_wnd(h) ? h : 0;
}

/**
 * @brief USER.41. The parameters are create_window's, with no extended style.
 * @return the window; 0 also for a bad class name or title (3.1, US27)
 */
HWND WINAPI CreateWindow(LPCSTR cls, LPCSTR title, DWORD style, int x, int y,
                         int cx, int cy, HWND parent, HMENU menu, HINSTANCE hinst,
                         void __far *param)
{
    if (GP_BAD(cls) || GP_BAD(title))
        return 0;
    return create_window(0, cls, title, style, x, y, cx, cy, parent, menu, hinst, param);
}

/**
 * @brief USER.452: CreateWindow with an extended style.
 * @return as CreateWindow
 */
HWND WINAPI CreateWindowEx(DWORD ex, LPCSTR cls, LPCSTR title, DWORD style, int x, int y,
                           int cx, int cy, HWND parent, HMENU menu, HINSTANCE hinst,
                           void __far *param)
{
    if (GP_BAD(cls) || GP_BAD(title))
        return 0;
    return create_window(ex, cls, title, style, x, y, cx, cy, parent, menu, hinst, param);
}

/* ---- destruction ---- */

/**
 * @brief Frees a window that is out of the tree, with all that is its own:
 *        timers, hot key, update region, text, menus, properties, scroll bars
 *        and DCs. No message is sent.
 *
 * Its DCs: those not released go back to the cache, reset (US29 dc on 3.1:
 * the next GetDC had none of the pen or mode left), its own one is freed.
 * Before, a DC not released stayed out for good, and a CS_OWNDC window's DC
 * went to the next window given the same handle (USER audit, item 14).
 * @param w the window
 */
static void free_window(PWND w)
{
    HWND h = HW(w);
    kill_window_timers(h);
    if (!(w->style & WS_CHILD))
        hotkey_set(h, 0);
    if (w->hrgnUpdate) {
        if ((WORD)w->hrgnUpdate > 1)
            delete_private(w->hrgnUpdate);
        w->hrgnUpdate = 0;
    }
    if (w->flags & WF_INPAINT) {
        w->flags &= ~WF_INPAINT;
        dec_paint(w->hq);
    }
    if (w->text)
        uh_free(&uhStrs[TEXTHEAP(w)], w->text);
    if (!(w->style & WS_CHILD) && w->hMenu)
        DestroyMenu((HMENU)w->hMenu);
    if (w->hSysMenu)
        DestroyMenu((HMENU)w->hSysMenu);
    free_props(w);
    free_scroll(w);
    free_window_dcs(h);
    CLASS_OF(w)->cwnd--;
    w->cls = 0;
    w->flags |= WF_FREED;
    free_wnd(h);
}

/**
 * @brief The end of a window: its messages out of the queue, itself out of
 *        the tree, freed.
 * @param h the window; nothing happens if it is gone
 */
static void remove_window(HWND h)
{
    PWND w = valid_wnd(h);
    if (!w)
        return;
    purge_window_msgs(w->hq, h);
    unlink_window(w);
    free_window(w);
}

/**
 * @brief Whether a window is another or a descendant of it.
 * @param h the window at the root
 * @param c the window asked about, or 0
 * @return TRUE if so; FALSE for 0
 */
static BOOL in_tree(HWND h, HWND c)
{
    return c && (c == h || IsChild(h, c));
}

/**
 * @brief Whether a window can be given the focus of a child being destroyed.
 * @param h the window, or 0
 * @return FALSE if it is gone or being destroyed itself
 */
static BOOL takes_focus(HWND h)
{
    PWND w = valid_wnd(h);
    return w && !(w->flags & WF_DESTROYING);
}

/* A window and its descendants are destroyed in two passes, as Windows
   3.1 does (US44 on 3.1; Acrobat Reader 2.0's document window closed,
   seen with a WH_CALLWNDPROC hook): first WM_DESTROY to the window and
   then to each descendant, parent before children, while every window
   of the tree still exists; then, children before parent, WM_NCDESTROY
   and the window freed. An MFC program's window object goes at its
   WM_NCDESTROY: w16 sent each child WM_NCDESTROY right after its own
   WM_DESTROY, and Reader, closing its document, sent a message from a
   later sibling's WM_DESTROY to a window whose object was gone (an
   exception 0Dh in its window procedure, ES 0). */

/**
 * @brief The first pass: WM_DESTROY to a window, then to its descendants.
 *
 * A child with the focus gives it to its parent before its WM_DESTROY (US46
 * on 3.1: a child of the window destroyed, with the focus, WM_KILLFOCUS, the
 * parent's WM_SETFOCUS, then WM_DESTROY).
 * @param h the window
 */
static void destroy_send(HWND h)
{
    PWND w = valid_wnd(h);
    HWND c;
    if (!w)
        return;
    w->flags |= WF_DESTROYING;
    clip_window_destroyed(h);           /* clip.c: WM_RENDERALLFORMATS first */
    savebits_forget(h);
    if (h == hwndFocus && (w->style & WS_CHILD) && w->hwndParent) {
        set_focus(w->hwndParent);
        if (!valid_wnd(h))
            return;
    }
    send_message(h, WM_DESTROY, 0, 0);
    /* the children not yet told, from the first each time: a WM_DESTROY
       can destroy or add windows */
    while ((w = valid_wnd(h)) != 0) {
        for (c = w->hwndChild; c && ((w = PW(c))->flags & WF_DESTROYING); c = w->hwndNext)
            ;
        if (!c)
            break;
        destroy_send(c);
    }
}

/**
 * @brief The second pass: WM_NCDESTROY to a window's descendants and then to
 *        itself, each freed after its own.
 *
 * The window destroyed is no longer among its parent's children at its
 * WM_NCDESTROY (US44 on 3.1; GetParent still names the parent). Reader's MDI
 * child, its object deleted there, has its frame update its descendants, and
 * w16 sent the child itself the frame's message.
 * @param h    the window
 * @param root TRUE for the window destroyed, FALSE for a descendant
 */
static void destroy_free(HWND h, BOOL root)
{
    PWND w, cw;
    HWND c;
    while ((w = valid_wnd(h)) != 0 && (c = w->hwndChild) != 0) {
        cw = valid_wnd(c);
        if (!cw)
            break;
        if (!(cw->flags & WF_DESTROYING))
            destroy_send(c);            /* made during the first pass */
        destroy_free(c, FALSE);
        if ((cw = valid_wnd(c)) != 0)   /* still there: unlink it anyway */
            unlink_window(cw);
    }
    if (!w)
        return;
    if (w->flags & WF_DLG)
        dlg_free_editseg(h);
    free_place(h);
    if (root)
        unlink_window(w);
    send_message(h, WM_NCDESTROY, 0, 0);
    remove_window(h);
}

/**
 * @brief Both passes over a window and its descendants. Between them the
 *        focus, if still in a child's tree (at a window it went to in the
 *        first pass), goes to the child's parent, before any WM_NCDESTROY
 *        (US46 on 3.1).
 * @param h the window
 */
static void destroy_tree(HWND h)
{
    PWND w;
    destroy_send(h);
    if ((w = valid_wnd(h)) != 0 && (w->style & WS_CHILD) && in_tree(h, hwndFocus) &&
        takes_focus(w->hwndParent))
        set_focus(w->hwndParent);
    destroy_free(h, TRUE);
}

/**
 * @brief Frees a window whose destruction will never finish: its task ended
 *        inside it (a WM_DESTROY, say). Out of the tree and freed, with its
 *        children, and without messages: the window procedures' task is gone.
 *        Else as DestroyWindow's end: a dialog's edit segment and font and the
 *        saved screen under it go too (they stayed: USER audit, H9).
 * @param h the window
 */
void destroy_abandoned(HWND h)
{
    PWND w = valid_wnd(h), cw;
    HWND c;
    if (!w)
        return;
    w->flags |= WF_DESTROYING;
    while ((w = valid_wnd(h)) != 0 && (c = w->hwndChild) != 0) {
        destroy_abandoned(c);
        if ((cw = valid_wnd(c)) != 0)
            unlink_window(cw);
    }
    if (!w)
        return;
    if (h == hwndCapture)
        hwndCapture = 0;
    if (h == hwndFocus)
        hwndFocus = 0;
    if (h == hwndActive)
        hwndActive = 0;
    if (w->flags & WF_DLG)
        dlg_free_editseg(h);
    savebits_forget(h);
    free_place_ex(h, TRUE);
    remove_window(h);
}

/**
 * @brief The window to activate when the active one has gone: of the visible,
 *        enabled top-level windows but icons' titles, the first of the same
 *        program, an icon too (US30 show on 3.1: with an icon of the program
 *        above its next open window, the icon became active); else the first
 *        open one; else the first icon (3.1: Clock minimised from WIN.INI's
 *        load=, Notepad from run= closed: Program Manager active, not Clock.
 *        w16 activated the icon, and keys went to it: after a screen saver's
 *        end the program the user was in had lost them). An owned popup's
 *        owner comes first: destroy_window.
 * @param hq the queue of the program whose window has gone, or 0
 * @return the window, 0 if there is none
 */
static HWND next_after_destroy(HQUEUE hq)
{
    HWND t, open = 0, icon = 0;
    PWND w;
    for (t = PW(hwndDesktop)->hwndChild; t; t = w->hwndNext) {
        w = PW(t);
        if ((w->style & (WS_VISIBLE | WS_DISABLED)) != WS_VISIBLE ||
            CLASS_OF(w)->atom == ATOM_ICONTITLE)
            continue;
        if (hq && w->hq == hq)
            return t;
        if (w->style & WS_MINIMIZE) {
            if (!icon)
                icon = t;
        } else if (!open)
            open = t;
    }
    return open ? open : icon;
}

/**
 * @brief Destroys the windows a window owns, in z-order (US29 dw.owner on
 *        3.1: W2 W82 O2 O82). The list is looked at again from the top after
 *        each, as a WM_DESTROY can change it, but a window already being
 *        destroyed is passed over: it stayed linked, and the loop came back
 *        to it for ever (USER audit, item 4).
 * @param h the owner
 */
static void destroy_owned(HWND h)
{
    HWND o = PW(hwndDesktop)->hwndChild;
    while (o) {
        PWND w = PW(o);
        if (w->hwndOwner == h && !(w->flags & WF_DESTROYING)) {
            destroy_window(o);
            o = PW(hwndDesktop)->hwndChild;
        } else
            o = w->hwndNext;
    }
}

/**
 * @brief Hides a visible window about to be destroyed. A child as
 *        ShowWindow(SW_HIDE) would: WM_SHOWWINDOW, WM_SETVISIBLE, the move,
 *        then the focus to its parent if it has it (not if a child of it has;
 *        US46 on 3.1); a top-level window without the first two, its focus
 *        gone with the move.
 * @param h      the window
 * @param parent its parent
 * @return FALSE when the window is gone
 */
static BOOL hide_dying(HWND h, HWND parent)
{
    PWND w = PW(h);
    if ((w->style & WS_CHILD) && !show_msgs(h, FALSE))
        return FALSE;
    set_window_pos(h, 0, 0, 0, 0, 0,
                   SWP_HIDEWINDOW | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
    if ((w = valid_wnd(h)) != 0 && (w->style & WS_CHILD) && h == hwndFocus && takes_focus(parent))
        set_focus(parent);
    return valid_wnd(h) != 0;
}

/**
 * @brief DestroyWindow: a window, the windows it owns and all their
 *        descendants.
 *
 * From WF_DESTROYING on, a DestroyWindow of it from inside (an owned
 * window's WM_DESTROY destroying its owner) returns at once. 3.1 starts over
 * then, and over again for ever: US29 dw, the owned window got WM_DESTROY
 * until the stack ran out.
 *
 * 3.1 activates the next window before the window goes (US30 cbt: its
 * ACTIVATE names the dying window as the active one) where w16 does it
 * afterwards; done before, with the same choice of window, Task List's End
 * Task and tiling went wrong: boot test taskman. Left:
 * docs/notes/user-audit-triage.md, in git history.
 * @param h the window
 * @return FALSE if it is no window, is the desktop, or a hook kept it
 */
BOOL destroy_window(HWND h)
{
    PWND w = valid_wnd(h);
    HWND parent, next;
    BOOL hadfocus;
    HQUEUE act_hq;
    if (!w || h == hwndDesktop)
        return FALSE;
    if (w->flags & WF_DESTROYING)
        return TRUE;
    /* WH_CBT (US30 cbt on 3.1: C4 for the window and for its owned
       windows, not for its children); nonzero: it stays */
    if (cbt_hook(HCBT_DESTROYWND, (WPARAM)h, 0) || !(w = valid_wnd(h)))
        return FALSE;
    parent = w->hwndParent;
    if ((w->style & WS_CHILD) && !(w->exstyle & WS_EX_NOPARENTNOTIFY) && parent) {
        send_message(parent, WM_PARENTNOTIFY, WM_DESTROY, MAKELONG(h, w->hMenu));
        if (!(w = valid_wnd(h)))
            return TRUE;
    }
    w->flags |= WF_DESTROYING;
    if (told_of(h)) {
        shell_notify(HSHELL_WINDOWDESTROYED, h);
        if (!(w = valid_wnd(h)))
            return TRUE;
    }
    if (!(w->style & WS_CHILD)) {
        destroy_owned(h);
        if (!(w = valid_wnd(h)))
            return TRUE;
    }
    hadfocus = in_tree(h, hwndFocus);
    if (is_visible(w) && !hide_dying(h, parent))
        return TRUE;
    /* the active window's owner becomes active, before the window goes, if it
       can be, else the program's next window (3.1: US64; GitHub issue 2's
       program, whose tool window became active after a box instead of its
       main window). Another program's comes afterwards: see above */
    if ((w = valid_wnd(h)) != 0 && h == hwndActive && !(w->style & WS_CHILD)) {
        PWND ow = valid_wnd(w->hwndOwner);
        act_hq = w->hq;
        if (ow && (ow->style & (WS_VISIBLE | WS_DISABLED)) == WS_VISIBLE)
            next = w->hwndOwner;
        else
            next = next_after_destroy(act_hq);
        if (next && next != h && PW(next)->hq == act_hq) {
            activate_window(next, FALSE);
            if (!valid_wnd(h))
                return TRUE;
        }
    }
    if (in_tree(h, hwndCapture))
        ReleaseCapture();               /* the input queue goes back with it */
    w = valid_wnd(hwndActive);
    act_hq = w ? w->hq : 0;
    destroy_tree(h);
    if (hwndFocus && !valid_wnd(hwndFocus))
        hwndFocus = 0;
    /* a child that had the focus leaves it to its parent (TK75 on 3.1:
       an MDI child destroyed with WM_MDIDESTROY, the focus then on the
       MDI client; the client destroyed, on its frame. w16 left the focus
       nowhere) */
    if (hadfocus && !hwndFocus && parent != hwndDesktop && takes_focus(parent) &&
        is_visible(PW(parent)))
        set_focus(parent);
    if (hwndActive && !valid_wnd(hwndActive)) {
        hwndActive = 0;
        next = next_after_destroy(act_hq);
        if (next)
            activate_window(next, FALSE);
    }
    return TRUE;
}

/**
 * @brief USER.53.
 * @param h the window
 * @return as destroy_window
 */
BOOL WINAPI DestroyWindow(HWND h)
{
    return destroy_window(h);
}

/* ---- relations and state ---- */

/**
 * @brief USER.47.
 * @param h any value
 * @return TRUE if it is a live window
 */
BOOL WINAPI IsWindow(HWND h)
{
    return valid_wnd(h) != 0;
}

/**
 * @brief USER.286.
 * @return the desktop
 */
HWND WINAPI GetDesktopWindow(void)
{
    return hwndDesktop;
}

/**
 * @brief USER.46.
 *
 * By the styles the window has now (US65: WS_POPUP added or taken away later
 * counts). An owned window without WS_POPUP has no parent: Visual Basic's
 * forms are such windows, and were placed relative to their hidden owner
 * (GitHub issue 6).
 * @param h the window
 * @return a child's parent, a WS_POPUP window's owner, or 0
 */
HWND WINAPI GetParent(HWND h)
{
    PWND w = valid_wnd(h);
    if (!w)
        return 0;
    if (w->style & WS_CHILD)
        return w->hwndParent;
    return (w->style & WS_POPUP) ? w->hwndOwner : 0;
}

/**
 * @brief Whom an edit control or a combo box tells: 3.1 tells the owner of one
 *        that is no child, WS_POPUP or not (US65).
 * @param h the window
 * @return a child's parent, another window's owner, or 0
 */
HWND parent_or_owner(HWND h)
{
    PWND w = valid_wnd(h);
    if (!w)
        return 0;
    return (w->style & WS_CHILD) ? w->hwndParent : w->hwndOwner;
}

/**
 * @brief USER.233: puts a window under another parent, at the top and at the
 *        same place relative to it, hidden meanwhile.
 *
 * Refused for the desktop, and for a parent that is the window itself or its
 * own descendant: 3.1 ends there (US29 sd: SetParent of the desktop; ss: of a
 * window to itself, which it does, GetParent then the window, and hangs; sc:
 * to its child, done too, a cycle) and w16 looped for ever (USER audit, item
 * 13).
 * @param h      the window
 * @param parent the new parent, 0 for the desktop
 * @return the parent before, 0 when nothing was done
 */
HWND WINAPI SetParent(HWND h, HWND parent)
{
    PWND w = valid_wnd(h), pw;
    HWND old;
    BOOL vis;
    int dx, dy;
    if (!w)
        return 0;
    if (!parent)
        parent = hwndDesktop;
    if (!valid_wnd(parent) || h == hwndDesktop || in_tree(h, parent))
        return 0;
    old = w->hwndParent;
    vis = (w->style & WS_VISIBLE) != 0;
    if (vis)
        ShowWindow(h, SW_HIDE);
    if (!(w = valid_wnd(h)) || !(pw = valid_wnd(parent)))
        return 0;
    dx = pw->rcClient.left;
    dy = pw->rcClient.top;
    if ((pw = valid_wnd(old)) != 0) {
        dx -= pw->rcClient.left;
        dy -= pw->rcClient.top;
    }
    unlink_window(w);
    w->hwndParent = parent;
    link_window(w, HWND_TOP);
    OffsetRect(&w->rcWindow, dx, dy);
    OffsetRect(&w->rcClient, dx, dy);
    invalidate_dce_cache();
    if (vis)
        ShowWindow(h, SW_SHOWNA);
    return old;
}

/**
 * @brief USER.48.
 * @param parent the window that may be the ancestor
 * @param h      the window
 * @return TRUE if h is a child window under parent, at any depth
 */
BOOL WINAPI IsChild(HWND parent, HWND h)
{
    PWND w = valid_wnd(h);
    while (w && (w->style & WS_CHILD)) {
        if (w->hwndParent == parent)
            return TRUE;
        w = valid_wnd(w->hwndParent);
    }
    return FALSE;
}

/**
 * @brief USER.262.
 * @param h   the window
 * @param cmd GW_*: which of its relatives
 * @return that window, or 0
 */
HWND WINAPI GetWindow(HWND h, UINT cmd)
{
    PWND w = valid_wnd(h);
    HWND r;
    if (!w)
        return 0;
    switch (cmd) {
    case GW_HWNDFIRST:
        return w->hwndParent ? PW(w->hwndParent)->hwndChild : 0;
    case GW_HWNDLAST:
        if (!w->hwndParent)
            return 0;
        for (r = h; w->hwndNext; w = PW(r))
            r = w->hwndNext;
        return r;
    case GW_HWNDNEXT:
        return w->hwndNext;
    case GW_HWNDPREV:
        if (!w->hwndParent)
            return 0;
        r = PW(w->hwndParent)->hwndChild;
        if (r == h)
            return 0;
        while (r && (w = PW(r))->hwndNext != h)
            r = w->hwndNext;
        return r;
    case GW_OWNER:
        return w->hwndOwner;
    case GW_CHILD:
        return w->hwndChild;
    }
    return 0;
}

/**
 * @brief USER.230.
 * @param h   the window
 * @param cmd GW_HWNDPREV; anything else is GW_HWNDNEXT
 * @return the sibling, or 0
 */
HWND WINAPI GetNextWindow(HWND h, UINT cmd)
{
    return GetWindow(h, cmd == GW_HWNDPREV ? GW_HWNDPREV : GW_HWNDNEXT);
}

/**
 * @brief USER.229.
 * @param h the parent, 0 for the desktop
 * @return its topmost child, or 0
 */
HWND WINAPI GetTopWindow(HWND h)
{
    PWND w = valid_wnd(h ? h : hwndDesktop);
    return w ? w->hwndChild : 0;
}

/**
 * @brief USER.49.
 * @param h the window
 * @return TRUE if it and its ancestors have WS_VISIBLE
 */
BOOL WINAPI IsWindowVisible(HWND h)
{
    PWND w = valid_wnd(h);
    return w && is_visible(w);
}

/**
 * @brief USER.35.
 * @param h the window
 * @return FALSE if it is disabled or no window; TRUE for 0 (US50 on 3.1, where
 *         IsIconic and IsWindowVisible say FALSE; UNVERIFIED for other
 *         invalid handles)
 */
BOOL WINAPI IsWindowEnabled(HWND h)
{
    PWND w = valid_wnd(h);
    if (!h)
        return TRUE;
    return w && !(w->style & WS_DISABLED);
}

/**
 * @brief USER.34. A window disabled gets WM_CANCELMODE first and loses the
 *        focus; a child of it keeps it (US39 dis on 3.1: A disabled with the
 *        focus on its child C, GetFocus still answered C).
 * @param h      the window
 * @param enable TRUE to enable it
 * @return TRUE if it was disabled
 */
BOOL WINAPI EnableWindow(HWND h, BOOL enable)
{
    PWND w = valid_wnd(h);
    BOOL was;
    if (!w)
        return FALSE;
    was = (w->style & WS_DISABLED) != 0;
    if (enable && was) {
        w->style &= ~WS_DISABLED;
        send_message(h, WM_ENABLE, TRUE, 0);
    } else if (!enable && !was) {
        send_message(h, WM_CANCELMODE, 0, 0);
        if ((w = valid_wnd(h)) == 0)
            return was;
        w->style |= WS_DISABLED;
        if (h == hwndFocus)
            set_focus(0);
        send_message(h, WM_ENABLE, FALSE, 0);
    }
    return was;
}

/**
 * @brief USER.31.
 * @param h the window
 * @return TRUE if it is an icon
 */
BOOL WINAPI IsIconic(HWND h)
{
    PWND w = valid_wnd(h);
    return w && (w->style & WS_MINIMIZE);
}

/**
 * @brief USER.272.
 * @param h the window
 * @return TRUE if it is maximised, and for 0 (US50 on 3.1, as IsWindowEnabled)
 */
BOOL WINAPI IsZoomed(HWND h)
{
    PWND w = valid_wnd(h);
    if (!h)
        return TRUE;
    return w && (w->style & WS_MAXIMIZE);
}

/* ---- window text ---- */

/**
 * @brief USER.36.
 * @param h   the window
 * @param buf receives its text
 * @param n   the room there, the NUL included: a WORD, 32768 or more is a
 *            count, not a negative number, and 0 copies nothing yet still
 *            empties the buffer (probe US36 on 3.1: 51193 characters copied
 *            for 51194, NUL at buf[0] for 0)
 * @return the number of characters copied; 0 for a bad window or buffer
 */
int WINAPI GetWindowText(HWND h, LPSTR buf, int n)
{
    if (!valid_wnd(h) || GP_BADP(buf))
        return 0;
    buf[0] = 0;
    if (!n)
        return 0;
    return (int)send_message(h, WM_GETTEXT, (WORD)n, (LPARAM)buf);
}

/**
 * @brief USER.38.
 * @param h the window
 * @return its text's length
 */
int WINAPI GetWindowTextLength(HWND h)
{
    if (!valid_wnd(h))
        return 0;
    return (int)send_message(h, WM_GETTEXTLENGTH, 0, 0);
}

/**
 * @brief USER.37.
 * @param h the window
 * @param s the text; a bad string leaves it as it was (3.1)
 */
void WINAPI SetWindowText(HWND h, LPCSTR s)
{
    if (GP_BAD(s))
        return;
    if (valid_wnd(h))
        send_message(h, WM_SETTEXT, 0, (LPARAM)s);
}

/**
 * @brief DefWindowProc's WM_GETTEXT.
 * @param w   the window
 * @param n   the room in buf, a WORD (US36: 32768 to 65535 copy the text)
 * @param buf receives the text
 * @return its length there; 0 for a bad buffer (3.1)
 */
LONG def_gettext(PWND w, WORD n, LPSTR buf)
{
    if (!n || GP_BADP(buf))
        return 0;
    if (!w->text) {
        buf[0] = 0;
        return 0;
    }
    lstr_cpyn(buf, TEXTPTR(w), n);
    return lstr_len(buf);
}

/**
 * @brief DefWindowProc's WM_GETTEXTLENGTH.
 * @param w the window
 * @return its text's length
 */
LONG def_gettextlength(PWND w)
{
    return w->text ? lstr_len(TEXTPTR(w)) : 0;
}

/**
 * @brief DefWindowProc's WM_SETTEXT.
 * @param w the window
 * @param s the text
 * @return FALSE for a bad string or no room, the text as it was (3.1)
 */
BOOL def_settext(PWND w, LPCSTR s)
{
    if (GP_BAD(s))
        return FALSE;
    return set_text(w, s);
}

/* ---- window words and longs ---- */

/**
 * @brief A field of a window's extra bytes.
 * @param w    the window
 * @param i    its offset there
 * @param size its size
 * @return its address, NULL if it is not all inside them
 */
static void __far *extra_field(PWND w, int i, WORD size)
{
    if (i >= 0 && i + size <= (WORD)CLASS_OF(w)->cbWndExtra)
        return WND_EXTRA(w) + i;
    return 0;
}

/**
 * @brief USER.133.
 * @param h the window
 * @param i GWW_*, or an offset into its extra bytes
 * @return the word; 0 for a bad window or offset
 */
WORD WINAPI GetWindowWord(HWND h, int i)
{
    PWND w = valid_wnd(h);
    WORD __far *p;
    if (!w)
        return 0;
    switch (i) {
    case GWW_HINSTANCE: return (WORD)w->hInstance;
    case GWW_HWNDPARENT: return (w->style & WS_CHILD) ? (WORD)w->hwndParent : (WORD)w->hwndOwner;
    case GWW_ID: return w->hMenu;
    }
    p = extra_field(w, i, 2);
    return p ? *p : 0;
}

/**
 * @brief USER.134. A child's GWW_HWNDPARENT is not changed.
 * @param h the window
 * @param i GWW_*, or an offset into its extra bytes
 * @param v the new word
 * @return the word before; 0 for a bad window or offset
 */
WORD WINAPI SetWindowWord(HWND h, int i, WORD v)
{
    PWND w = valid_wnd(h);
    WORD old, __far *p;
    if (!w)
        return 0;
    switch (i) {
    case GWW_HINSTANCE: old = (WORD)w->hInstance; w->hInstance = (HINSTANCE)v; return old;
    case GWW_ID: old = w->hMenu; w->hMenu = v; return old;
    case GWW_HWNDPARENT:
        if (w->style & WS_CHILD)
            return 0;
        old = (WORD)w->hwndOwner;
        w->hwndOwner = (HWND)v;
        return old;
    }
    p = extra_field(w, i, 2);
    if (!p)
        return 0;
    old = *p;
    *p = v;
    return old;
}

/**
 * @brief USER.135.
 * @param h the window
 * @param i GWL_*, or an offset into its extra bytes
 * @return the long; 0 for a bad window or offset
 */
LONG WINAPI GetWindowLong(HWND h, int i)
{
    PWND w = valid_wnd(h);
    LONG __far *p;
    if (!w)
        return 0;
    switch (i) {
    case GWL_WNDPROC: return (LONG)w->lpfnWndProc;
    case GWL_STYLE: return w->style;
    case GWL_EXSTYLE: return w->exstyle;
    }
    p = extra_field(w, i, 4);
    return p ? *p : 0;
}

/**
 * @brief USER.136. A top-level window keeps WS_CLIPSIBLINGS (3.1, US54);
 *        WS_EX_TOPMOST is SetWindowPos's, kept as it was unless the new
 *        value's high word is set (3.1, US54).
 * @param h the window
 * @param i GWL_*, or an offset into its extra bytes
 * @param v the new long
 * @return the long before; 0 for a bad window or offset
 */
LONG WINAPI SetWindowLong(HWND h, int i, LONG v)
{
    PWND w = valid_wnd(h);
    LONG old, __far *p;
    if (!w)
        return 0;
    switch (i) {
    case GWL_WNDPROC: old = (LONG)w->lpfnWndProc; w->lpfnWndProc = (WNDPROC)v; return old;
    case GWL_STYLE:
        old = w->style;
        if (w->hwndParent == hwndDesktop)
            v |= WS_CLIPSIBLINGS;
        w->style = v;
        if ((old ^ v) & (WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | WS_MINIMIZE))
            invalidate_dce_cache();
        return old;
    case GWL_EXSTYLE:
        old = w->exstyle;
        if (!HIWORD(v))
            v = (v & ~WS_EX_TOPMOST) | (old & WS_EX_TOPMOST);
        w->exstyle = v;
        return old;
    }
    p = extra_field(w, i, 4);
    if (!p)
        return 0;
    old = *p;
    *p = v;
    return old;
}

/* ---- enumeration and search ----
   The windows are listed first and the callback called for each one still
   a window: one it destroys is passed over, one it moves comes once (US29
   en on 3.1: E4 E3 E2 E1 with E3 destroyed and E1 brought to the top at
   E4 gave 4 2 1; children depth first, 1 2 3 g 4 with 2 destroyed and 4
   brought up at 1 gave 1 3 g 4). w16 walked the live list, so a callback
   that reordered or destroyed windows could repeat or end the walk
   (USER audit, item 11). The list is a global block (it can be long). */

/**
 * @brief Lists a window's descendants, depth first.
 * @param parent the window
 * @param l      receives them from entry n on; NULL: they are only counted
 * @param n      the number of entries before them
 * @return the number of entries then
 */
static WORD list_children(HWND parent, HWND __far *l, WORD n)
{
    HWND h;
    for (h = PW(parent)->hwndChild; h; h = PW(h)->hwndNext) {
        if (l)
            l[n] = h;
        n = list_children(h, l, n + 1);
    }
    return n;
}

/**
 * @brief Lists the top-level windows.
 * @param hq only those of this queue, if not 0
 * @param l  receives them; NULL: they are only counted
 * @return their number
 */
static WORD list_top(HQUEUE hq, HWND __far *l)
{
    HWND h;
    PWND w;
    WORD n = 0;
    for (h = PW(hwndDesktop)->hwndChild; h; h = w->hwndNext) {
        w = PW(h);
        if (hq && w->hq != hq)
            continue;
        if (l)
            l[n] = h;
        n++;
    }
    return n;
}

/**
 * @brief Makes the list of windows an enumeration goes through.
 * @param parent every descendant of this window; 0: the top-level windows
 * @param hq     of those only this queue's, if not 0
 * @param n      receives their number
 * @return the list, for list_free; NULL if it is empty or there is no memory
 */
static HWND __far *list_windows(HWND parent, HQUEUE hq, WORD *n)
{
    HWND __far *l;
    HGLOBAL g;
    *n = parent ? list_children(parent, 0, 0) : list_top(hq, 0);
    if (!*n)
        return 0;
    g = GlobalAlloc(GMEM_MOVEABLE, (DWORD)*n * sizeof(HWND));
    if (!g) {
        *n = 0;
        return 0;
    }
    l = (HWND __far *)GlobalLock(g);
    if (parent)
        list_children(parent, l, 0);
    else
        list_top(hq, l);
    return l;
}

/**
 * @brief Frees list_windows' list.
 * @param l the list, or NULL
 */
static void list_free(HWND __far *l)
{
    HGLOBAL g;
    if (!l)
        return;
    g = (HGLOBAL)LOWORD(GlobalHandle(SELECTOROF(l)));
    GlobalUnlock(g);
    GlobalFree(g);
}

/**
 * @brief Calls an enumeration's procedure for each window of a list that is
 *        still one, until it returns 0; frees the list.
 * @param l  the list, or NULL
 * @param n  the number of windows in it
 * @param f  the procedure; NULL: nothing is called (3.1, US50; w16 called
 *           address 0 and faulted, Win32s's EnumWindows(NULL) hung)
 * @param lp for the procedure
 * @return FALSE if it returned 0 or is NULL
 */
static BOOL enum_list(HWND __far *l, WORD n, WNDENUMPROC f, LPARAM lp)
{
    WORD i;
    BOOL r = f != 0;
    for (i = 0; r && i < n; i++)
        if (valid_wnd(l[i]) && !call_enumproc(f, l[i], lp))
            r = FALSE;
    list_free(l);
    return r;
}

/**
 * @brief USER.54: the top-level windows.
 * @param f  the procedure
 * @param lp for it
 * @return as enum_list
 */
BOOL WINAPI EnumWindows(WNDENUMPROC f, LPARAM lp)
{
    WORD n;
    HWND __far *l = list_windows(0, 0, &n);
    return enum_list(l, n, f, lp);
}

/**
 * @brief USER.55: a window's descendants.
 * @param parent the window
 * @param f      the procedure
 * @param lp     for it
 * @return as enum_list; FALSE if parent is no window (US50 on 3.1: for 0)
 */
BOOL WINAPI EnumChildWindows(HWND parent, WNDENUMPROC f, LPARAM lp)
{
    WORD n;
    HWND __far *l;
    if (!valid_wnd(parent))
        return FALSE;
    l = list_windows(parent, 0, &n);
    return enum_list(l, n, f, lp);
}

/**
 * @brief USER.225: a task's top-level windows.
 * @param t  the task
 * @param f  the procedure
 * @param lp for it
 * @return as enum_list; TRUE if the task has none
 */
BOOL WINAPI EnumTaskWindows(HTASK t, WNDENUMPROC f, LPARAM lp)
{
    WORD n;
    HQUEUE hq = K_GETTASKQUEUE(t);
    HWND __far *l = hq ? list_windows(0, hq, &n) : 0;
    if (!l)
        return TRUE;
    return enum_list(l, n, f, lp);
}

/**
 * @brief USER.50. The windows' titles are compared through an 80-byte buffer,
 *        so a title of 80 characters or more is never found (US29 fw on 3.1:
 *        79 found, 80, 100, 127, 150 not; w16's buffer was 128 bytes).
 * @param cls   the class's name or atom, NULL for any
 * @param title the title, NULL for any
 * @return the first top-level window with both; 0 for none, or a bad name or
 *         title (3.1, US27)
 */
HWND WINAPI FindWindow(LPCSTR cls, LPCSTR title)
{
    HWND h;
    PWND w;
    PCLS c;
    ATOM a = 0;
    char buf[80];
    if (GP_BAD(cls) || GP_BAD(title))
        return 0;
    if (cls) {
        c = find_class(cls, 0);
        a = ISATOM(cls) ? LOWORD((DWORD)cls) : c ? c->atom : FindAtom(cls);
        if (!a)
            return 0;
    }
    for (h = PW(hwndDesktop)->hwndChild; h; h = w->hwndNext) {
        w = PW(h);
        if (cls && CLASS_OF(w)->atom != a)
            continue;
        if (!title)
            return h;
        def_gettext(w, sizeof buf, buf);
        if (!lstrcmpi(buf, title))
            return h;
    }
    return 0;
}

/**
 * @brief USER.224.
 * @param h the window
 * @return the task whose queue it has, or 0
 */
HTASK WINAPI GetWindowTask(HWND h)
{
    PWND w = valid_wnd(h);
    return w && w->hq ? q_of(w->hq)->task : 0;
}

/**
 * @brief USER.287.
 * @param h the window
 * @return its popup that was active last, itself if there is none; 0 if it is
 *         no window
 */
HWND WINAPI GetLastActivePopup(HWND h)
{
    PWND w = valid_wnd(h);
    if (!w)
        return 0;
    return w->hwndLastActive && valid_wnd(w->hwndLastActive) ? w->hwndLastActive : h;
}

/* ---- coordinates ----
   A caller's POINTs and RECTs through gp_copy (gp.asm): a bad one is left
   as it was, the part of one below a segment's limit changed (3.1, US27) */

/**
 * @brief Moves a caller's points; stops at the first it cannot change whole.
 * @param p  the points
 * @param n  their number
 * @param dx added to each
 * @param dy
 */
static void offset_points(POINT __far *p, UINT n, int dx, int dy)
{
    POINT a;
    WORD k;
    while (n--) {
        k = gp_copy(&a, p, sizeof a) & ~1;
        a.x += dx;
        a.y += dy;
        if (gp_copy(p, &a, k) != sizeof a)
            return;
        p++;
    }
}

/**
 * @brief USER.28.
 * @param h the window
 * @param p a point in its client area, changed to the screen's coordinates
 */
void WINAPI ClientToScreen(HWND h, POINT __far *p)
{
    PWND w = valid_wnd(h);
    if (w)
        offset_points(p, 1, w->rcClient.left, w->rcClient.top);
}

/**
 * @brief USER.29.
 * @param h the window
 * @param p a point on the screen, changed to its client area's coordinates
 */
void WINAPI ScreenToClient(HWND h, POINT __far *p)
{
    PWND w = valid_wnd(h);
    if (w)
        offset_points(p, 1, -w->rcClient.left, -w->rcClient.top);
}

/**
 * @brief USER.258.
 * @param from the window whose client area the points are in, 0 the screen
 * @param to   the window to whose client area they are changed, 0 the screen
 * @param p    the points
 * @param n    their number
 */
void WINAPI MapWindowPoints(HWND from, HWND to, POINT __far *p, UINT n)
{
    int dx = 0, dy = 0;
    PWND w;
    if ((w = valid_wnd(from)) != 0) {
        dx = w->rcClient.left;
        dy = w->rcClient.top;
    }
    if ((w = valid_wnd(to)) != 0) {
        dx -= w->rcClient.left;
        dy -= w->rcClient.top;
    }
    offset_points(p, n, dx, dy);
}

/**
 * @brief USER.32.
 * @param h the window
 * @param r receives its rectangle on the screen
 */
void WINAPI GetWindowRect(HWND h, RECT __far *r)
{
    PWND w = valid_wnd(h);
    if (w)
        gp_copy(r, &w->rcWindow, sizeof(RECT));
}

/**
 * @brief USER.33.
 * @param h the window
 * @param r receives its client area, from 0,0
 */
void WINAPI GetClientRect(HWND h, RECT __far *r)
{
    PWND w = valid_wnd(h);
    if (w)
        SetRect(r, 0, 0, RCW(w->rcClient), RCH(w->rcClient));
}

/**
 * @brief PtInRect for a rectangle of USER's own, without PtInRect's guarded
 *        copy: every mouse message asks for several windows.
 * @param r  the rectangle
 * @param pt the point
 * @return TRUE if it is inside
 */
static BOOL inside(const RECT __far *r, POINT pt)
{
    return pt.x >= r->left && pt.x < r->right && pt.y >= r->top && pt.y < r->bottom;
}

/**
 * @brief The first window at a point, of a window and the siblings below it.
 * @param h      the window to begin with, or 0
 * @param pt     the point, on the screen
 * @param hidden whether windows without WS_VISIBLE count
 * @return the window, or 0
 */
static HWND first_at(HWND h, POINT pt, BOOL hidden)
{
    PWND w;
    for (; h; h = w->hwndNext) {
        w = PW(h);
        if ((hidden || (w->style & WS_VISIBLE)) && inside(&w->rcWindow, pt))
            break;
    }
    return h;
}

/**
 * @brief Goes down from a window at a point to the innermost visible one
 *        there. A disabled window and an icon keep the point, as does a
 *        window whose frame it is on.
 * @param h  the window
 * @param pt the point, on the screen
 * @return the window it ends at
 */
static HWND innermost(HWND h, POINT pt)
{
    HWND c;
    for (;; h = c) {
        PWND w = PW(h);
        if ((w->style & (WS_DISABLED | WS_MINIMIZE)) || !inside(&w->rcClient, pt) ||
            !(c = first_at(w->hwndChild, pt, FALSE)))
            return h;
    }
}

/**
 * @brief The window under a point below another, one that answered
 *        WM_NCHITTEST with HTTRANSPARENT.
 * @param above that window
 * @param pt    the point, on the screen
 * @return the next sibling under it that contains the point, gone down into
 *         as WindowFromPoint does; without one, the parent
 */
HWND window_below(HWND above, POINT pt)
{
    PWND w = valid_wnd(above);
    HWND h;
    if (!w)
        return 0;
    h = first_at(w->hwndNext, pt, FALSE);
    if (h)
        return innermost(h, pt);
    return w->hwndParent ? w->hwndParent : hwndDesktop;
}

/**
 * @brief USER.30.
 * @param pt a point on the screen
 * @return the innermost visible window there, a disabled one included but
 *         nothing inside it; the desktop if there is no other
 */
HWND WINAPI WindowFromPoint(POINT pt)
{
    HWND h = first_at(PW(hwndDesktop)->hwndChild, pt, FALSE);
    return h ? innermost(h, pt) : hwndDesktop;
}

/**
 * @brief USER.191.
 * @param parent the window
 * @param pt     a point in its client area
 * @return its topmost child there, hidden and disabled ones too; itself if
 *         there is none; 0 outside it
 */
HWND WINAPI ChildWindowFromPoint(HWND parent, POINT pt)
{
    PWND w = valid_wnd(parent);
    HWND c;
    if (!w)
        return 0;
    pt.x += w->rcClient.left;
    pt.y += w->rcClient.top;
    if (!inside(&w->rcWindow, pt))
        return 0;
    c = first_at(w->hwndChild, pt, TRUE);
    return c ? c : parent;
}

/* ---- properties ----
   As 3.1's (US15): a window's properties are one block, WND+36 its
   handle, an entry of an atom and the data per property (4 bytes; 3.1's
   grew by 4 a property), string names global atoms (3.1: GlobalFindAtom
   finds a property's name while a window has it and not after). w16 keeps
   the block in the object heap (uheap.c), not DGROUP. Entries with atom 0
   are unused (a block can be larger than asked for). Atoms from C000h up
   are names this list holds a reference to. */

/** One property. */
typedef struct PROP {
    ATOM atom;                  /**< its name, 0 for an unused entry */
    HANDLE data;                /**< its value */
} PROP;
/** A window's properties; good until something is allocated in the heap. */
#define PROPS(w)        ((PROP __far *)UH_PTR(&uhObj, (w)->props))
/** The first string atom; below are numbers. */
#define ATOM_STRING     0xC000u
/** Room for a global atom's name, 255 characters at most (64 bytes cut it, and
    another atom was made: USER audit, M5). */
#define ATOMNAME        256

/**
 * @brief The number of entries in a window's property block, unused ones too.
 * @param w the window
 * @return the number
 */
static UINT nprops(PWND w)
{
    return w->props ? uh_size(&uhObj, w->props) / sizeof(PROP) : 0;
}

/**
 * @brief The atom of a property's name.
 * @param name the name, or an atom
 * @param add  FALSE to look it up; TRUE to add a reference, also to a string
 *             atom given as a number, so that every entry from C000h up holds
 *             one
 * @return the atom, 0 if there is none
 */
static ATOM prop_atom(LPCSTR name, BOOL add)
{
    char b[ATOMNAME];
    ATOM a;
    if (!ISATOM(name))
        return add ? ga_add(name) : ga_find(name);
    a = LOWORD((DWORD)name);
    if (add && a >= ATOM_STRING && ga_name(a, b, sizeof b))
        return ga_add(b);
    return a;
}

/**
 * @brief Gives up an entry's reference to its name.
 * @param a the entry's atom
 */
static void prop_unref(ATOM a)
{
    if (a >= ATOM_STRING)
        ga_delete(a);
}

/**
 * @brief Finds a window's property.
 * @param w    the window
 * @param name its name, or an atom
 * @return the entry's index, -1 if it has none
 */
static int find_prop(PWND w, LPCSTR name)
{
    UINT i, n = nprops(w);
    PROP __far *p;
    ATOM a;
    if (!n || !(a = prop_atom(name, FALSE)))
        return -1;
    p = PROPS(w);
    for (i = 0; i < n; i++)
        if (p[i].atom == a)
            return i;
    return -1;
}

/**
 * @brief Finds an unused entry for a new property, in a larger block if need
 *        be. The block can come out larger than asked for, and what was there
 *        before it grew is not cleared: the new entries are, here (EnumProps
 *        took them for properties and faulted, US61).
 * @param w the window
 * @return the entry's index, -1 if there is no memory
 */
static int new_prop(PWND w)
{
    UINT i, n = nprops(w);
    PROP __far *p = PROPS(w);
    WORD b;
    for (i = 0; i < n; i++)
        if (!p[i].atom)
            return i;
    b = uh_realloc(&uhObj, w->props, (n + 1) * sizeof(PROP));
    if (!b)
        return -1;
    w->props = b;
    p = PROPS(w);
    for (n = nprops(w); n-- > i; )
        p[n].atom = 0;
    return i;
}

/**
 * @brief USER.26.
 * @param h    the window
 * @param name the property's name, or an atom
 * @param data its value
 * @return FALSE for a bad window or name (3.1, US27) or no memory. A name
 *         that runs past its segment's end: TRUE, nothing set (3.1: KERNEL's
 *         atom code faults on it and recovers, and SetProp still returns TRUE;
 *         UNVERIFIED what 3.1 stores then)
 */
BOOL WINAPI SetProp(HWND h, LPCSTR name, HANDLE data)
{
    PWND w = valid_wnd(h);
    PROP __far *p;
    ATOM a;
    int i;
    if (!w || GP_BAD(name))
        return FALSE;
    if (!ISATOM(name) && HIWORD(gp_strlen(name, 0xFFFF)))
        return TRUE;
    i = find_prop(w, name);
    if (i >= 0) {
        PROPS(w)[i].data = data;
        return TRUE;
    }
    a = prop_atom(name, TRUE);
    if (!a)
        return FALSE;
    i = new_prop(w);
    if (i < 0) {
        prop_unref(a);
        return FALSE;
    }
    p = PROPS(w) + i;
    p->atom = a;
    p->data = data;
    return TRUE;
}

/**
 * @brief USER.25.
 * @param h    the window
 * @param name the property's name, or an atom
 * @return its value; 0 if it has none, or for a bad window or name
 */
HANDLE WINAPI GetProp(HWND h, LPCSTR name)
{
    PWND w = GP_BAD(name) ? 0 : valid_wnd(h);
    int i = w ? find_prop(w, name) : -1;
    return i >= 0 ? PROPS(w)[i].data : 0;
}

/**
 * @brief Removes a property: the last entry takes its place, the block
 *        shrinks.
 * @param w the window
 * @param i the entry's index
 */
static void drop_prop(PWND w, UINT i)
{
    UINT n = nprops(w);
    PROP __far *p = PROPS(w);
    prop_unref(p[i].atom);
    while (n && !p[n - 1].atom)
        n--;
    if (n && i < n - 1)
        p[i] = p[n - 1];
    n--;
    if (!n) {
        uh_free(&uhObj, w->props);
        w->props = 0;
    } else {
        WORD b;
        p[n].atom = 0;
        b = uh_realloc(&uhObj, w->props, n * sizeof(PROP));   /* smaller: in place */
        if (b)
            w->props = b;
    }
}

/**
 * @brief USER.24.
 * @param h    the window
 * @param name the property's name, or an atom
 * @return the value it had; 0 if it had none, or for a bad window or name
 */
HANDLE WINAPI RemoveProp(HWND h, LPCSTR name)
{
    PWND w = GP_BAD(name) ? 0 : valid_wnd(h);
    int i = w ? find_prop(w, name) : -1;
    HANDLE d;
    if (i < 0)
        return 0;
    d = PROPS(w)[i].data;
    drop_prop(w, i);
    return d;
}

/**
 * @brief Frees the properties a destroyed window has left, their names'
 *        references with them.
 * @param w the window
 */
void free_props(PWND w)
{
    UINT i, n = nprops(w);
    for (i = 0; i < n; i++)
        prop_unref(PROPS(w)[i].atom);
    uh_free(&uhObj, w->props);
    w->props = 0;
}

/**
 * @brief USER.27: newest first. The procedure may remove the property it is
 *        given: each entry is read again after the call, nothing in the heap
 *        is held.
 * @param h the window
 * @param f gets the window, the name and the value, with the caller's data
 *          segment in AX, DS and ES: a procedure without MakeProcInstance
 *          works on 3.1, US61 (the hooks' call pushes the same four words)
 * @return -1 no properties, 0 all seen, 1 stopped by the procedure (3.1,
 *         US61); 0 for a bad window (US50 on 3.1: for 0)
 */
int WINAPI EnumProps(HWND h, PROPENUMPROC f)
{
    PWND w = valid_wnd(h);
    int r = -1;
    UINT i;
    PROP pp;
    LPCSTR pn;
    char name[ATOMNAME];
    if (!w)
        return 0;
    for (i = nprops(w); i-- > 0 && r != 1;) {
        if (!(w = valid_wnd(h)) || i >= nprops(w))
            break;
        pp = PROPS(w)[i];
        if (!pp.atom)
            continue;
        pn = MAKEINTATOM(pp.atom);
        if (pp.atom >= ATOM_STRING) {
            ga_name(pp.atom, name, sizeof name);
            pn = name;
        }
        r = !(int)call_hookproc((HOOKPROC)f, (int)h, SELECTOROF(pn),
                                MAKELONG(pp.data, OFFSETOF(pn)));
    }
    return r;
}
