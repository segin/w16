/*
 * menu.c - menus: the API, the menu bar, popup menus and the menu loop.
 *
 * A menu is a block in USER's local heap (HMENU is its near handle) with an
 * array of items in another block; each item has its flags (MF_*), its id
 * or popup, and its text (a local copy) or bitmap. Menus are loaded from
 * the 3.x menu template (3.1 SDK: MENUITEMTEMPLATEHEADER, then items, a
 * popup's items following it, MF_END marking the last of each level).
 *
 * Measured on Windows 3.1 (ARCHITECTURE.md 10.4): the menu bar is
 * SM_CYMENU high plus a black line under it; each top-level item is its
 * text's width plus a system-font character cell (8 pixels on VGA) on each
 * side, the first starting at the bar's left edge; the text cell's top is
 * the bar's top; the mnemonic's underline is under the character cell,
 * one row below the font's ascent.
 */
#include "user.h"

HBRUSH sys_brush(HBRUSH b);
int cxSysCharMenu(void);

/* ---- the menu heaps ----
   Windows 3.1 keeps menus out of USER's DGROUP: at start-up USER
   allocates two moveable global blocks of 418h bytes (GMEM_DDESHARE |
   GMEM_MOVEABLE | GMEM_ZEROINIT) and makes each a local heap with
   LocalInit(h, 12h, 417h); menu structures and their item arrays go in
   the first, the items' strings in the second (Pietrek, Windows
   Internals, ch. 1, LoadWindows; Schulman, Undocumented Windows, ch. 6,
   "USER Heaps"). Probe US14 confirmed it on 3.1: both are local heaps in
   USER-owned 420h-byte blocks, a CreateMenu block (fixed, 14h bytes) and
   the item arrays are in one, item texts (their length + 1) in the other,
   and nothing of a menu lands in DGROUP; each grows to 64K (2712 empty
   menus; 2503 items in one menu; 510 items of 120 characters).
   An HMENU is the near handle of a fixed block in the menu heap. The
   heaps are reached through far pointers made from their selector
   (MK_FP), the Local* calls through uentry.asm's lh_* (DS switched to the
   heap's selector and back). A heap's selector is refreshed after each
   allocation in it (a moveable segment that grows could get a new one),
   so no far pointer into a heap is kept across a call that allocates. */
HGLOBAL hMenuHeap, hMenuStrHeap;
static WORD msel, ssel;         /* their selectors */

static WORD heap_sel(HGLOBAL h)
{
    return h ? HIWORD(GlobalHandle((UINT)h)) : 0;
}

static HGLOBAL make_heap(void)
{
    HGLOBAL h = GlobalAlloc(GMEM_DDESHARE | GMEM_MOVEABLE | GMEM_ZEROINIT, 0x418);
    if (h && !LocalInit(heap_sel(h), 0x12, 0x417)) {
        GlobalFree(h);
        h = 0;
    }
    return h;
}

/* user_init: the two heaps (3.1: after the global atom table) */
void menu_heaps_init(void)
{
    hMenuHeap = make_heap();
    hMenuStrHeap = make_heap();
    msel = heap_sel(hMenuHeap);
    ssel = heap_sel(hMenuStrHeap);
}

/* GetFreeSystemResources: the selectors of the menu heaps */
WORD menu_heap_sel(void)
{
    return msel;
}

WORD menu_str_heap_sel(void)
{
    return ssel;
}

static WORD m_alloc(UINT flags, UINT n)
{
    WORD r = msel ? lh_alloc(msel, flags, n) : 0;
    msel = heap_sel(hMenuHeap);
    return r;
}

static WORD m_realloc(WORD h, UINT n, UINT flags)
{
    WORD r = lh_realloc(msel, h, n, flags);
    msel = heap_sel(hMenuHeap);
    return r;
}

/* a copy of s in the string heap, 0 if it does not fit */
static WORD str_dup(LPCSTR s)
{
    WORD n = lstr_len(s) + 1, r = ssel ? lh_alloc(ssel, LMEM_FIXED, n) : 0;
    ssel = heap_sel(hMenuStrHeap);
    if (r)
        fmemcpy(MK_FP(ssel, r), s, n);
    return r;
}

#define STEXT(t)    ((LPCSTR)MK_FP(ssel, (t)))

/* ---- [w16] menulog=1 (SYSTEM.INI; docs/w16-settings.md): every menu
   call USER receives, its arguments, an item's text bytes and the
   result, appended to C:\W16MENU.LOG. w16's own diagnostics, for callers
   `[w16] trace` cannot see (Win32s builds a Win32 program's menus
   through procedures it gets with GetProcAddress) ---- */
static WORD mlog_on = 0xFFFF;
static int mlog_depth;          /* > 0: inside LoadMenuIndirect */

static BOOL mlog_enabled(void)
{
    if (mlog_on == 0xFFFF)
        mlog_on = GetPrivateProfileInt("w16", "menulog", 0, "SYSTEM.INI");
    return mlog_on != 0;
}

static void mlog_write(LPCSTR s)
{
    HFILE f = _lopen("C:\\W16MENU.LOG", OF_WRITE);
    if (f == HFILE_ERROR)
        f = _lcreat("C:\\W16MENU.LOG", 0);
    if (f == HFILE_ERROR)
        return;
    _llseek(f, 0, 2);
    _lwrite(f, s, lstr_len(s));
    _lclose(f);
}

static void __cdecl mlog(LPCSTR fmt, ...)
{
    char b[160];
    if (!mlog_enabled())
        return;
    wvsprintf(b, fmt, (const void __far *)(&fmt + 1));
    mlog_write(b);
}

/* an item's data and the line's end: a string's bytes as text, at most
   64, others as \xNN; a bitmap's or owner-draw's value as a number */
static void mlog_data(UINT flags, LPCSTR data)
{
    char b[300];
    int n = 0, i;
    WORD lim;
    if (!mlog_enabled())
        return;
    n = wsprintf(b, " d=%04X:%04X", FP_SEG(data), FP_OFF(data));
    if (!(flags & (MF_BITMAP | MF_OWNERDRAW)) && data && !GP_BAD(data)) {
        lim = seg_limit(FP_SEG(data));
        b[n++] = ' ', b[n++] = '"';
        for (i = 0; i < 64 && (DWORD)FP_OFF(data) + i <= lim && data[i]; i++) {
            BYTE c = (BYTE)data[i];
            if (c >= 0x20 && c < 0x7F && c != '\\')
                b[n++] = c;
            else
                n += wsprintf(b + n, "\\x%02X", c);
        }
        b[n++] = '"';
    }
    b[n++] = '\r', b[n++] = '\n', b[n] = 0;
    mlog_write(b);
}

typedef struct MITEM {          /* 1Ah bytes, as 3.1's ITEM (Schulman ch. 6) */
    UINT   flags;               /* MF_* */
    UINT   id;                  /* or the popup's HMENU */
    WORD   text;                /* string-heap handle, or an HBITMAP with MF_BITMAP */
    RECT   rc;                  /* where it was last laid out (menu coordinates) */
    WORD   hbmCheck, hbmUncheck;
    WORD   unused[4];           /* (to 3.1's size: as many items fit in 64K) */
} MITEM;
typedef MITEM __far *LPMITEM;

typedef struct MENU {           /* 14h bytes, as 3.1's (Schulman ch. 6; US14) */
    WORD   magic;               /* 'MU' */
    WORD   items;               /* menu-heap block of MITEMs */
    WORD   count;
    WORD   flags;               /* MENU_POPUP, MENU_SYSMENU */
    HWND   hwnd;                /* the window it is the bar or popup of */
    int    cx, cy;              /* laid-out size */
    int    tabx;                /* a popup's accelerator column */
    WORD   unused[2];
} MENU;
typedef MENU __far *LPMENU;
#define MENU_MAGIC   0x554D
#define MENU_POPUP   1
#define MENU_SYSMENU 2

static LPMENU valid_menu(HMENU h)
{
    LPMENU m;
    WORD o = (WORD)h;
    if (!o || (o & 1) || !msel || (DWORD)o + sizeof(MENU) - 1 > seg_limit(msel) ||
        lh_size(msel, o) < sizeof(MENU))
        return 0;
    m = (LPMENU)MK_FP(msel, o);
    return m->magic == MENU_MAGIC ? m : 0;
}

static LPMITEM item_at(LPMENU m, UINT i)
{
    return (LPMITEM)MK_FP(msel, m->items + i * sizeof(MITEM));
}

static HMENU new_menu(WORD flags)
{
    WORD h = m_alloc(LPTR, sizeof(MENU));
    LPMENU m;
    if (!h)
        return 0;
    m = (LPMENU)MK_FP(msel, h);
    m->magic = MENU_MAGIC;
    m->flags = flags;
    return (HMENU)h;
}

HMENU WINAPI CreateMenu(void)
{
    HMENU r = new_menu(0);
    mlog("%sCreateMenu -> %04X\r\n", (LPCSTR)(mlog_depth ? "  " : ""), r);
    return r;
}

HMENU WINAPI CreatePopupMenu(void)
{
    HMENU r = new_menu(MENU_POPUP);
    mlog("%sCreatePopupMenu -> %04X\r\n", (LPCSTR)(mlog_depth ? "  " : ""), r);
    return r;
}

static void free_item(LPMITEM it)
{
    if (!(it->flags & (MF_BITMAP | MF_OWNERDRAW)) && it->text)
        lh_free(ssel, it->text);
    it->text = 0;
}

BOOL WINAPI DestroyMenu(HMENU h)
{
    LPMENU m = valid_menu(h);
    UINT i;
    mlog("DestroyMenu %04X%s\r\n", h, (LPCSTR)(m ? "" : " (not a menu)"));
    if (!m)
        return FALSE;
    m->magic = 0;               /* (a menu that holds itself ends here) */
    for (i = 0; i < m->count; i++) {
        LPMITEM it = item_at(m, i);
        /* (not a window's system menu: an MDI child's is in its frame's
           bar while the child is maximised, and the child frees it) */
        if ((it->flags & MF_POPUP) && valid_menu((HMENU)it->id) &&
            !(valid_menu((HMENU)it->id)->flags & MENU_SYSMENU))
            DestroyMenu((HMENU)it->id);         /* frees only: m stays good */
        free_item(it);
    }
    if (m->items)
        lh_free(msel, m->items);
    lh_free(msel, (WORD)h);
    return TRUE;
}

BOOL WINAPI IsMenu(HMENU h)
{
    return valid_menu(h) != 0;
}

/* the index of an item by position, or by command searching popups too;
   the menu that holds it in *owner. -1: none */
/* by command: a command item anywhere in the tree first, then a popup
   whose handle is the value. w16's HMENUs are small menu-heap offsets
   (as 3.1's), and one can equal a command: Program Manager, not the
   shell, renames File > Exit Windows... (id 6Ch) to E&xit with
   ModifyMenu by command, and w16's search found the File popup itself,
   handle 6Ch, first - the bar read "Exit" */
static int find_cmd_in(HMENU h, UINT what, BOOL popups, HMENU *owner, int depth);

static int find_cmd(HMENU h, UINT what, BOOL popups, HMENU *owner)
{
    return find_cmd_in(h, what, popups, owner, 0);
}

/* popups at most 16 deep: a menu inside itself recursed until the stack
   ran out (USER audit, sweep; DestroyMenu already stops there) */
static int find_cmd_in(HMENU h, UINT what, BOOL popups, HMENU *owner, int depth)
{
    LPMENU m = valid_menu(h);
    UINT i;
    if (!m || depth > 16)
        return -1;
    for (i = 0; i < m->count; i++) {
        LPMITEM it = item_at(m, i);
        if (it->flags & MF_POPUP) {
            int r;
            if (popups && (UINT)it->id == what) {
                *owner = h;
                return i;
            }
            r = find_cmd_in((HMENU)it->id, what, popups, owner, depth + 1);
            if (r >= 0)
                return r;
            m = valid_menu(h);
        } else if (it->id == what && !popups) {
            *owner = h;
            return i;
        }
    }
    return -1;
}

static int find_item(HMENU h, UINT what, UINT flags, HMENU *owner)
{
    LPMENU m = valid_menu(h);
    int r;
    if (!m)
        return -1;
    if (flags & MF_BYPOSITION) {
        if (what >= m->count)
            return -1;
        *owner = h;
        return what;
    }
    r = find_cmd(h, what, FALSE, owner);
    return r >= 0 ? r : find_cmd(h, what, TRUE, owner);
}

/* the item itself (for a look or a change of its flags: nothing may be
   allocated while it is held) */
static LPMITEM find_it(HMENU h, UINT what, UINT flags)
{
    HMENU owner = 0;
    int i = find_item(h, what, flags, &owner);
    return i < 0 ? (LPMITEM)0 : item_at(valid_menu(owner), i);
}

/* an item's text field for flags and data: a string copied into the
   string heap (FALSE if it does not fit), a bitmap or owner-draw value */
static BOOL item_text(UINT flags, LPCSTR data, WORD *text)
{
    *text = 0;
    if (flags & (MF_BITMAP | MF_OWNERDRAW))
        *text = LOWORD((DWORD)data);
    else if (!(flags & MF_SEPARATOR) && data)
        return (*text = str_dup(data)) != 0;
    return TRUE;
}

static void store_item(LPMITEM it, UINT flags, UINT id, LPCSTR data, WORD text)
{
    /* (not MF_APPEND: 0100h is MF_OWNERDRAW too, and ChangeMenu takes its
       MF_APPEND off itself; owner-drawn items lost their flag) */
    it->flags = flags & ~(MF_BYPOSITION | MF_CHANGE | MF_DELETE | MF_REMOVE | MF_INSERT);
    /* a separator stays one with 0100h on too (Win32s's MF_APPEND: 7-Zip's
       File menu, 410 high on 3.1, was 9 taller with them owner-drawn) */
    if (flags & MF_SEPARATOR)
        it->flags &= ~MF_OWNERDRAW;
    it->id = id;
    it->text = text;
    /* an owner-drawn item's data: all 32 bits (the 3.1 SDK's itemData) */
    it->unused[0] = (flags & MF_OWNERDRAW) ? HIWORD((DWORD)data) : 0;
    it->unused[3] = 0;          /* (measured again: od_measure) */
    /* a separator is also disabled (probe US18: 3.1's GetMenuState gives
       0802h for one made by AppendMenu, InsertMenu or a template) */
    if ((flags & MF_SEPARATOR) || (!data && !(flags & (MF_BITMAP | MF_OWNERDRAW | MF_POPUP))))
        it->flags |= MF_SEPARATOR | MF_DISABLED;
}

static BOOL insert_item(HMENU h, UINT pos, UINT flags, UINT id, LPCSTR data)
{
    LPMENU m = valid_menu(h);
    HMENU owner = h;
    UINT at;
    WORD blk, text;
    if (!m)
        return FALSE;
    if (pos == (UINT)-1)
        at = m->count;
    else if (flags & MF_BYPOSITION)
        at = pos > m->count ? m->count : pos;
    else {
        int i = find_item(h, pos, 0, &owner);
        if (i < 0) {
            owner = h;
            at = m->count;
        } else
            at = i;
    }
    /* (the items' block's size is a WORD: 2521 items wrapped it to a few
       bytes; USER audit, C8) */
    if ((DWORD)(m->count + 1) * sizeof(MITEM) > 0xFF00UL)
        return FALSE;
    if (!item_text(flags, data, &text))
        return FALSE;
    m = valid_menu(owner);
    blk = m->items ? m_realloc(m->items, (m->count + 1) * sizeof(MITEM), LMEM_MOVEABLE | LMEM_ZEROINIT)
                   : m_alloc(LMEM_FIXED | LMEM_ZEROINIT, sizeof(MITEM));
    m = valid_menu(owner);              /* the heap's selector may be new */
    if (!blk) {
        if (text && !(flags & (MF_BITMAP | MF_OWNERDRAW)))
            lh_free(ssel, text);
        return FALSE;
    }
    m->items = blk;
    if (at < m->count)
        fmemcpy(item_at(m, at + 1), item_at(m, at), (m->count - at) * sizeof(MITEM));
    m->count++;
    {
        LPMITEM it = item_at(m, at);
        fmemset(it, 0, sizeof(MITEM));
        store_item(it, flags, id, data, text);
    }
    return TRUE;
}

BOOL WINAPI AppendMenu(HMENU h, UINT flags, UINT id, LPCSTR data)
{
    BOOL r = insert_item(h, (UINT)-1, flags | MF_BYPOSITION, id, data);
    mlog("%sAppendMenu %04X f=%04X id=%04X -> %d", (LPCSTR)(mlog_depth ? "  " : ""), h, flags, id, r);
    mlog_data(flags, data);
    return r;
}

BOOL WINAPI InsertMenu(HMENU h, UINT pos, UINT flags, UINT id, LPCSTR data)
{
    BOOL r = insert_item(h, pos, flags, id, data);
    mlog("InsertMenu %04X pos=%04X f=%04X id=%04X -> %d", h, pos, flags, id, r);
    mlog_data(flags, data);
    return r;
}

static BOOL remove_item(HMENU h, UINT what, UINT flags, BOOL destroy)
{
    HMENU owner = 0;
    int i = find_item(h, what, flags, &owner);
    LPMENU m;
    LPMITEM it;
    if (i < 0)
        return FALSE;
    m = valid_menu(owner);
    it = item_at(m, i);
    if (destroy && (it->flags & MF_POPUP))
        DestroyMenu((HMENU)it->id);
    free_item(it);
    if ((UINT)i + 1 < m->count)
        fmemcpy(item_at(m, i), item_at(m, i + 1), (m->count - i - 1) * sizeof(MITEM));
    m->count--;
    return TRUE;
}

BOOL WINAPI RemoveMenu(HMENU h, UINT what, UINT flags)
{
    BOOL r = remove_item(h, what, flags, FALSE);
    mlog("RemoveMenu %04X %04X f=%04X -> %d\r\n", h, what, flags, r);
    return r;
}

BOOL WINAPI DeleteMenu(HMENU h, UINT what, UINT flags)
{
    BOOL r = remove_item(h, what, flags, TRUE);
    mlog("DeleteMenu %04X %04X f=%04X -> %d\r\n", h, what, flags, r);
    return r;
}

BOOL WINAPI ModifyMenu(HMENU h, UINT what, UINT flags, UINT id, LPCSTR data)
{
    LPMITEM it;
    WORD text;
    mlog("ModifyMenu %04X %04X f=%04X id=%04X", h, what, flags, id);
    mlog_data(flags, data);
    if (!find_it(h, what, flags) || !item_text(flags, data, &text)) {
        mlog("  -> 0\r\n");
        return FALSE;
    }
    it = find_it(h, what, flags);       /* again: the string may have moved things */
    {
        /* a popup replaced by something else is destroyed (3.1 SDK,
           ModifyMenu; it was left: USER audit, H15) */
        UINT oflags = it->flags, oid = it->id;
        free_item(it);
        store_item(it, flags, id, data, text);
        if ((oflags & MF_POPUP) && (!(flags & MF_POPUP) || id != oid))
            DestroyMenu((HMENU)oid);
    }
    return TRUE;
}

BOOL WINAPI ChangeMenu(HMENU h, UINT what, LPCSTR data, UINT id, UINT flags)
{
    mlog("ChangeMenu %04X %04X f=%04X id=%04X", h, what, flags, id);
    mlog_data(flags, data);
    if (flags & MF_APPEND)
        return AppendMenu(h, flags & ~MF_APPEND, id, data);
    if (flags & MF_DELETE)
        return DeleteMenu(h, what, flags & ~MF_DELETE);
    if (flags & MF_REMOVE)
        return RemoveMenu(h, what, flags & ~MF_REMOVE);
    if (flags & MF_CHANGE)
        return ModifyMenu(h, what, flags & ~MF_CHANGE, id, data);
    return InsertMenu(h, what, flags & ~MF_INSERT, id, data);
}

int WINAPI GetMenuItemCount(HMENU h)
{
    LPMENU m = valid_menu(h);
    mlog("GetMenuItemCount %04X -> %d\r\n", h, m ? m->count : -1);
    return m ? m->count : -1;
}

UINT WINAPI GetMenuItemID(HMENU h, int pos)
{
    LPMENU m = valid_menu(h);
    LPMITEM it;
    if (!m || pos < 0 || (UINT)pos >= m->count)
        return (UINT)-1;
    it = item_at(m, pos);
    mlog("GetMenuItemID %04X %d -> %04X\r\n", h, pos, (it->flags & MF_POPUP) ? (UINT)-1 : it->id);
    return (it->flags & MF_POPUP) ? (UINT)-1 : it->id;
}

HMENU WINAPI GetSubMenu(HMENU h, int pos)
{
    LPMENU m = valid_menu(h);
    LPMITEM it;
    if (!m || pos < 0 || (UINT)pos >= m->count)
        return 0;
    it = item_at(m, pos);
    mlog("GetSubMenu %04X %d -> %04X\r\n", h, pos, (it->flags & MF_POPUP) ? it->id : 0);
    return (it->flags & MF_POPUP) ? (HMENU)it->id : 0;
}

UINT WINAPI GetMenuState(HMENU h, UINT what, UINT flags)
{
    LPMITEM it = find_it(h, what, flags);
    UINT r;
    if (!it)
        r = (UINT)-1;
    else if (it->flags & MF_POPUP) {
        LPMENU sub = valid_menu((HMENU)it->id);
        r = ((sub ? sub->count : 0) << 8) | (it->flags & 0xFF);
    } else
        r = it->flags;
    mlog("GetMenuState %04X %04X f=%04X -> %04X\r\n", h, what, flags, r);
    return r;
}

/* a bad buffer: 0 (3.1, US27) */
int WINAPI GetMenuString(HMENU h, UINT what, LPSTR buf, int n, UINT flags)
{
    LPMITEM it = find_it(h, what, flags);
    if (!it || n <= 0 || GP_BADP(buf))
        return 0;
    if ((it->flags & (MF_BITMAP | MF_OWNERDRAW | MF_SEPARATOR)) || !it->text) {
        buf[0] = 0;
        return 0;
    }
    lstr_cpyn(buf, STEXT(it->text), n);
    mlog("GetMenuString %04X %04X f=%04X n=%d -> %d", h, what, flags, n, lstr_len(buf));
    mlog_data(0, buf);
    return lstr_len(buf);
}

BOOL WINAPI CheckMenuItem(HMENU h, UINT what, UINT flags)
{
    LPMITEM it = find_it(h, what, flags);
    UINT old;
    mlog("CheckMenuItem %04X %04X f=%04X%s\r\n", h, what, flags, (LPCSTR)(it ? "" : " (none)"));
    if (!it)
        return (BOOL)-1;
    old = it->flags & MF_CHECKED;
    it->flags = (it->flags & ~MF_CHECKED) | (flags & MF_CHECKED);
    return old;
}

BOOL WINAPI EnableMenuItem(HMENU h, UINT what, UINT flags)
{
    LPMITEM it = find_it(h, what, flags);
    UINT old;
    mlog("EnableMenuItem %04X %04X f=%04X%s\r\n", h, what, flags, (LPCSTR)(it ? "" : " (none)"));
    if (!it)
        return (BOOL)-1;
    old = it->flags & (MF_GRAYED | MF_DISABLED);
    it->flags = (it->flags & ~(MF_GRAYED | MF_DISABLED)) | (flags & (MF_GRAYED | MF_DISABLED));
    return old;
}

BOOL WINAPI HiliteMenuItem(HWND hw, HMENU h, UINT what, UINT flags)
{
    LPMITEM it = find_it(h, what, flags);
    if (!it)
        return FALSE;
    it->flags = (it->flags & ~MF_HILITE) | (flags & MF_HILITE);
    DrawMenuBar(hw);
    return TRUE;
}

BOOL WINAPI SetMenuItemBitmaps(HMENU h, UINT what, UINT flags, HBITMAP un, HBITMAP ck)
{
    LPMITEM it = find_it(h, what, flags);
    mlog("SetMenuItemBitmaps %04X %04X f=%04X %04X %04X\r\n", h, what, flags, un, ck);
    if (!it)
        return FALSE;
    it->hbmUncheck = (WORD)un;
    it->hbmCheck = (WORD)ck;
    return TRUE;
}

DWORD WINAPI GetMenuCheckMarkDimensions(void)
{
    return MAKELONG(14, 14);    /* OBM_CHECK on VGA: 14x14 (display resource) */
}

HMENU WINAPI GetMenu(HWND h)
{
    PWND w = valid_wnd(h);
    return w && !(w->style & WS_CHILD) ? (HMENU)w->hMenu : 0;
}

BOOL WINAPI SetMenu(HWND h, HMENU menu)
{
    PWND w = valid_wnd(h);
    LPMENU m;
    mlog("SetMenu %04X %04X\r\n", h, menu);
    if (!w || (w->style & WS_CHILD))
        return FALSE;
    w->hMenu = (WORD)menu;
    if ((m = valid_menu(menu)) != 0)
        m->hwnd = h;
    set_window_pos(h, 0, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                   SWP_NOACTIVATE | SWP_FRAMECHANGED);
    return TRUE;
}

/* the frame changed: SetWindowPos(SWP_FRAMECHANGED), so that the menu
   bar's height is taken again and the frame drawn (US46 on 3.1:
   WM_WINDOWPOSCHANGING 0037h, WM_NCCALCSIZE, WM_NCPAINT,
   WM_WINDOWPOSCHANGED 1837h) */
void WINAPI DrawMenuBar(HWND h)
{
    PWND w = valid_wnd(h);
    if (w && !(w->style & WS_CHILD) && w->hMenu && is_visible(w))
        set_window_pos(h, 0, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOSIZE | SWP_NOMOVE |
                       SWP_NOZORDER | SWP_NOACTIVATE);
}

/* ---- loading ----
   A template is read only up to its segment's limit (*left bytes): one
   that runs past it gives NULL (US27: a caller's template past a
   segment's end; the emulators the tests run in do not fault there, and
   a block of zeros went on for ever) */
static const BYTE __far *load_items(HMENU h, const BYTE __far *p, DWORD *left)
{
    for (;;) {
        UINT flags, id = 0;
        LPCSTR text;
        if (*left < 2)
            return NULL;
        flags = *(const WORD __far *)p;
        p += 2, *left -= 2;
        if (!(flags & MF_POPUP)) {
            if (*left < 2)
                return NULL;
            id = *(const WORD __far *)p;
            p += 2, *left -= 2;
        }
        text = (LPCSTR)p;
        while (*left && *p)
            p++, (*left)--;
        if (!*left)
            return NULL;
        p++, (*left)--;
        if (flags & MF_POPUP) {
            /* (no deeper than 64: a made-up template nested its popups
               until the stack ran out; USER audit, H15) */
            static int depth;
            HMENU sub;
            if (depth >= 64)
                return NULL;
            sub = CreatePopupMenu();
            depth++;
            p = load_items(sub, p, left);
            depth--;
            if (!p) {
                DestroyMenu(sub);
                return NULL;
            }
            AppendMenu(h, (flags & ~MF_END) | MF_POPUP, (UINT)sub, text);
        } else if (!id && !*text && !(flags & ~MF_END))
            AppendMenu(h, MF_SEPARATOR, 0, NULL);
        else
            AppendMenu(h, flags & ~MF_END, id, text);
        if (flags & MF_END)
            return p;
    }
}

/* a bad template or name: 0 (3.1, US27; LoadMenu too) */
HMENU WINAPI LoadMenuIndirect(const void __far *tmpl)
{
    const BYTE __far *p = (const BYTE __far *)tmpl;
    HMENU h;
    WORD lim, extra;
    DWORD left;
    if (GP_BAD(tmpl) || !tmpl)
        return 0;
    lim = seg_limit(FP_SEG(p));
    left = FP_OFF(p) > lim ? 0 : (DWORD)lim - FP_OFF(p) + 1;
    if (left < 4)
        return 0;
    /* a version other than 0 gives NULL (US48 on 3.1: versions 1 and 2,
       offsets 0, 4 and 8). Win32s hands a Win32 program's menu over as
       an extended template (version 1, offset 4) and builds the menu
       itself with CreateMenu and AppendMenu when this fails; w16 read it
       as a 3.x template, and 7-Zip's File Manager had its popups' items
       in its menu bar, their texts a letter short */
    if (((const WORD __far *)p)[0] != 0) {
        mlog("LoadMenuIndirect %04X:%04X version %04X -> 0\r\n", FP_SEG(p), FP_OFF(p),
             ((const WORD __far *)p)[0]);
        return 0;
    }
    extra = ((const WORD __far *)p)[1];         /* the header and its extra bytes */
    if (left < 4 + (DWORD)extra)
        return 0;
    if (mlog_enabled()) {
        char b[80];
        DWORD i;
        mlog("LoadMenuIndirect %04X:%04X version %04X header %04X:", FP_SEG(p), FP_OFF(p),
             ((const WORD __far *)p)[0], extra);
        for (i = 0; i < left && i < 1024; i += 16) {
            int n = 0, j;
            b[n++] = '\r', b[n++] = '\n', b[n++] = ' ';
            for (j = 0; j < 16 && i + j < left && i + j < 1024; j++)
                n += wsprintf(b + n, " %02X", p[(UINT)(i + j)]);
            b[n] = 0;
            mlog_write(b);
        }
        mlog_write("\r\n");
    }
    p += 4 + extra;
    left -= 4 + extra;
    mlog_depth++;
    h = CreateMenu();
    if (h && !load_items(h, p, &left)) {
        DestroyMenu(h);
        h = 0;
    }
    mlog_depth--;
    mlog("LoadMenuIndirect -> %04X\r\n", h);
    return h;
}

HMENU WINAPI LoadMenu(HINSTANCE hinst, LPCSTR name)
{
    HRSRC r = GP_BAD(name) ? 0 : FindResource(hinst, name, RT_MENU);
    HGLOBAL g;
    HMENU h = 0;
    void __far *p;
    mlog("LoadMenu %04X %04X:%04X%s\r\n", hinst, FP_SEG(name), FP_OFF(name), (LPCSTR)(r ? "" : " (none)"));
    if (!r)
        return 0;
    g = LoadResource(hinst, r);
    p = LockResource(g);
    if (p) {
        h = LoadMenuIndirect(p);
        GlobalUnlock(g);
    }
    FreeResource(g);
    return h;
}

/* ---- the system menu (UNVERIFIED wording and order: Windows 3.1's
   own resource is to be compared on screen) ----
   US23 on 3.1: windows share one system menu that USER keeps from
   start-up (Pietrek, LoadWindows: the template is loaded there); a
   window's system menu costs nothing in the menu heaps until
   GetSystemMenu(h, FALSE) gives it a copy of its own (130h bytes in the
   menu heap and 64h in the string heap; a second call returns the same
   copy, another window gets another); GetSystemMenu(h, TRUE) destroys
   the copy and returns 0; DestroyWindow destroys it. A child window
   with WS_SYSMENU gets the same items as a top-level one (also US18);
   MDI children get Close Ctrl+F4 and Next Ctrl+F6 (a second shared menu,
   made on first use: UNVERIFIED whether 3.1 keeps one). A window's menu loop shows its copy
   if it has one, the shared menu otherwise. */
static HMENU sysmenu_tpl, sysmenu_mdi_tpl;

static HMENU make_sysmenu(BOOL mdi)
{
    HMENU m = new_menu(MENU_POPUP | MENU_SYSMENU);
    AppendMenu(m, MF_STRING, SC_RESTORE, "&Restore");
    AppendMenu(m, MF_STRING, SC_MOVE, "&Move");
    AppendMenu(m, MF_STRING, SC_SIZE, "&Size");
    AppendMenu(m, MF_STRING, SC_MINIMIZE, "Mi&nimize");
    AppendMenu(m, MF_STRING, SC_MAXIMIZE, "Ma&ximize");
    AppendMenu(m, MF_SEPARATOR, 0, NULL);
    AppendMenu(m, MF_STRING, SC_CLOSE, mdi ? "&Close\tCtrl+F4" : "&Close\tAlt+F4");
    if (mdi) {
        AppendMenu(m, MF_SEPARATOR, 0, NULL);
        AppendMenu(m, MF_STRING, SC_NEXTWINDOW, "Nex&t\tCtrl+F6");
    } else {
        AppendMenu(m, MF_SEPARATOR, 0, NULL);
        AppendMenu(m, MF_STRING, SC_TASKLIST, "S&witch To...\tCtrl+Esc");
    }
    return m;
}

/* user_init, after the menu heaps: the shared system menu */
void sysmenu_init(void)
{
    sysmenu_tpl = make_sysmenu(FALSE);
}

extern LRESULT WINAPI __loadds MDIClientWndProc(HWND, UINT, WPARAM, LPARAM);

static BOOL is_mdi_child(PWND w)
{
    PWND p = (w->style & WS_CHILD) ? valid_wnd(w->hwndParent) : (PWND)0;
    return p && ((PCLS)p->cls)->lpfnWndProc == (WNDPROC)MDIClientWndProc;
}

/* the shared system menu for a window */
static HMENU sysmenu_shared(PWND w)
{
    if (!is_mdi_child(w)) {
        if (!valid_menu(sysmenu_tpl))
            sysmenu_tpl = make_sysmenu(FALSE);
        return sysmenu_tpl;
    }
    if (!valid_menu(sysmenu_mdi_tpl))
        sysmenu_mdi_tpl = make_sysmenu(TRUE);
    return sysmenu_mdi_tpl;
}

/* the system menu a window's menu loop shows: its own copy, or the
   shared one */
static HMENU sysmenu_of(PWND w)
{
    return valid_menu((HMENU)w->hSysMenu) ? (HMENU)w->hSysMenu : sysmenu_shared(w);
}

/* a copy of menu `from`: items, flags, texts (no popups: a system menu
   has none) */
static HMENU copy_menu(HMENU from, WORD flags)
{
    HMENU m = new_menu(flags);
    LPMENU f = valid_menu(from);
    UINT i, n;
    if (!m || !f)
        return m;
    n = f->count;
    for (i = 0; i < n; i++) {
        char text[128];
        LPMITEM it = item_at(valid_menu(from), i);      /* again: AppendMenu allocates */
        UINT fl = it->flags & ~MF_HILITE, id = it->id;
        WORD t = it->text;
        if (fl & MF_SEPARATOR)
            AppendMenu(m, MF_SEPARATOR, 0, NULL);
        else if (fl & (MF_BITMAP | MF_OWNERDRAW))
            AppendMenu(m, fl, id, (LPCSTR)MAKELP(0, t));
        else {
            text[0] = 0;
            if (t)
                lstr_cpyn(text, STEXT(t), sizeof text);  /* out of the heap first */
            AppendMenu(m, fl, id, text);
        }
    }
    return m;
}

HMENU WINAPI GetSystemMenu(HWND h, BOOL revert)
{
    PWND w = valid_wnd(h);
    if (!w)
        return 0;
    if (revert) {
        if (w->hSysMenu)
            DestroyMenu((HMENU)w->hSysMenu);
        w->hSysMenu = 0;
        return 0;
    }
    if (!valid_menu((HMENU)w->hSysMenu))
        w->hSysMenu = (WORD)copy_menu(sysmenu_shared(w), MENU_POPUP | MENU_SYSMENU);
    return (HMENU)w->hSysMenu;
}

/* USER's heaps given back when a task ends normally (Pietrek ch. 3,
   the signal procedure; US23 on 3.1: DGROUP and both menu heaps back to
   their start-up sizes after a task ended, even one that did nothing; a
   task that goes on keeps them grown): with more than 4096 bytes free in
   DGROUP, DGROUP and the menu heaps shrink as far as they go. */
void user_heaps_shrink(void)
{
    UINT freeb = K_LOCALCOUNTFREE(), size = K_LOCALHEAPSIZE();
    if (freeb <= 4096 || size < freeb)
        return;
    /* Pietrek's LocalHeapSize() - LocalCountFree() - 400h: never below
       the blocks in use or LocalInit's span anyway; w16's USER uses less
       than 400h of its DGROUP heap, where the difference would wrap */
    LocalShrink(0, size - freeb > 0x400 ? size - freeb - 0x400 : 0);
    if (msel)
        LocalShrink((HLOCAL)msel, 0);
    if (ssel)
        LocalShrink((HLOCAL)ssel, 0);
}

/* the system menu's items enabled for the window's state, before
   WM_INITMENU (US4: a normal window's Restore is grayed; the others
   UNVERIFIED) */
static void sysmenu_states(PWND w, HMENU m)
{
    DWORD s = w->style;
    BOOL mm = (s & (WS_MINIMIZE | WS_MAXIMIZE)) != 0;
    EnableMenuItem(m, SC_RESTORE, mm ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, SC_MOVE, (s & WS_MAXIMIZE) ? MF_GRAYED : MF_ENABLED);
    EnableMenuItem(m, SC_SIZE, (!(s & WS_THICKFRAME) || mm) ? MF_GRAYED : MF_ENABLED);
    EnableMenuItem(m, SC_MINIMIZE, (!(s & WS_MINIMIZEBOX) || (s & WS_MINIMIZE)) ? MF_GRAYED : MF_ENABLED);
    EnableMenuItem(m, SC_MAXIMIZE, (!(s & WS_MAXIMIZEBOX) || (s & WS_MAXIMIZE)) ? MF_GRAYED : MF_ENABLED);
}

void sysmenu_states_of(HWND h, HMENU m)
{
    PWND w = valid_wnd(h);
    if (w)
        sysmenu_states(w, m);
}

/* ---- the menu bar ---- */
static void text_of(LPMITEM it, char *buf, int n)
{
    if ((it->flags & (MF_BITMAP | MF_OWNERDRAW | MF_SEPARATOR)) || !it->text)
        buf[0] = 0;
    else
        lstr_cpyn(buf, STEXT(it->text), n);
}

static int item_text_width(HDC hdc, LPMITEM it)
{
    char buf[128], out[128];
    int i, k = 0;
    text_of(it, buf, sizeof buf);
    for (i = 0; buf[i] && buf[i] != '\t'; i++) {
        if (buf[i] == '&') {
            i++;
            if (!buf[i])
                break;
        }
        out[k++] = buf[i];
    }
    return k ? LOWORD(GetTextExtent(hdc, out, k)) : 0;
}

/* lay out the bar for a width; returns its height without the line under it */
/* align: the window's class has CS_BYTEALIGNCLIENT (probe US5: then the
   items start on 8-pixel boundaries, rounded to the nearest; Program
   Manager's frame class has it) */
HBITMAP frame_bitmap(int which);

/* MF_BITMAP with a number for a bitmap, 0 to 3: USER's own buttons (US58 on
   3.1 and WfW 3.11: a window's system-menu box, an MDI child's, the restore
   and the minimise button). *half: OBM_CLOSE's half for a box, else -1 */
static HBITMAP item_bitmap(WORD v, int *half)
{
    HBITMAP b = (HBITMAP)v;
    *half = v == 0 ? 0 : v == 1 || b == frame_bitmap(0) ? 1 : -1;
    return v < 2 ? frame_bitmap(0) : v == 2 ? frame_bitmap(1) : v == 3 ? frame_bitmap(3) : b;
}

/* OBM_CLOSE in a bar is a maximised MDI child's system-menu box: the
   bitmap's right half and a black line, as in the child's caption (US18:
   19 x 18 in Program Manager's bar on 3.1) */
static int bitmap_width(WORD v)
{
    BITMAP bm;
    int half;
    HBITMAP b = item_bitmap(v, &half);
    if (half >= 0)
        return sysmet[SM_CXSIZE] + 1;
    return b && GetObject(b, sizeof bm, (LPSTR)&bm) ? bm.bmWidth : 0;
}

/* ---- owner-drawn items (MF_OWNERDRAW; 3.1 SDK): measured by
   WM_MEASUREITEM and drawn by WM_DRAWITEM, CtlType ODT_MENU, itemID the
   command, itemData the 32 bits given, hwndItem the menu, sent to the
   window whose menu it is (the bar's window; the tracking window for a
   popup: od_owner, set when either is laid out or opened). Drawing is the
   owner's: nothing is drawn under it first (UNVERIFIED on 3.1). ---- */
static HWND od_owner;
static BOOL od_select;          /* a highlight change: ODA_SELECT */

/* the menu whose items m holds (for hwndItem) */
static HMENU menu_of(LPMENU m)
{
    return (HMENU)FP_OFF(m);
}
#define ITEMDATA(it) MAKELONG((it)->text, (it)->unused[0])

/* measured once while the item stays as it is (3.1, US54: one
   WM_MEASUREITEM for each item of a popup tracked and of a bar shown;
   unused[1], [2] the size, [3] 1 once measured; store_item clears it) */
static void od_measure(LPMITEM it, int *w, int *h)
{
    MEASUREITEMSTRUCT mis;
    if (it->unused[3]) {
        *w = it->unused[1];
        *h = it->unused[2];
        return;
    }
    mis.CtlType = ODT_MENU;
    mis.CtlID = 0;
    mis.itemID = it->id;
    mis.itemWidth = 0;
    mis.itemHeight = cySysChar;     /* (3.1, US54: 16 given on VGA) */
    mis.itemData = ITEMDATA(it);
    if (od_owner && valid_wnd(od_owner))
        send_message(od_owner, WM_MEASUREITEM, 0, (LPARAM)(MEASUREITEMSTRUCT __far *)&mis);
    *w = mis.itemWidth;
    *h = mis.itemHeight;
}

/* the same, the size kept in the item at index i of m (the owner may change
   the menu, and the heap move, while it answers) */
static void od_measure_at(LPMENU m, UINT i, int *w, int *h)
{
    HMENU hm = menu_of(m);
    od_measure(item_at(m, i), w, h);
    m = valid_menu(hm);
    if (m && i < m->count && (item_at(m, i)->flags & MF_OWNERDRAW)) {
        LPMITEM it = item_at(m, i);
        it->unused[1] = *w;
        it->unused[2] = *h;
        it->unused[3] = 1;
    }
}

static void od_draw(HDC hdc, HMENU hm, LPMITEM it, const RECT *r, BOOL hil)
{
    DRAWITEMSTRUCT dis;
    if (!od_owner || !valid_wnd(od_owner))
        return;
    dis.CtlType = ODT_MENU;
    dis.CtlID = 0;
    dis.itemID = it->id;
    dis.itemAction = od_select ? ODA_SELECT : ODA_DRAWENTIRE;
    dis.itemState = (hil ? ODS_SELECTED : 0) | ((it->flags & MF_GRAYED) ? ODS_GRAYED : 0) |
                    ((it->flags & MF_DISABLED) ? ODS_DISABLED : 0) |
                    ((it->flags & MF_CHECKED) ? ODS_CHECKED : 0);
    dis.hwndItem = (HWND)hm;
    dis.hDC = hdc;
    dis.rcItem = *r;
    dis.itemData = ITEMDATA(it);
    send_message(od_owner, WM_DRAWITEM, 0, (LPARAM)(DRAWITEMSTRUCT __far *)&dis);
}

static int layout_bar(LPMENU m, int width, BOOL align)
{
    HDC hdc = hdcScreen;
    HFONT old = SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    int x = 0, y = 0, h = sysmet[SM_CYMENU];
    UINT i, help = m->count;
    /* owner-drawn items measured first: the bar's rows as high as the
       highest (3.1, US54: an item 20 high in a bar of 18), the width kept
       in the item's rectangle meanwhile */
    for (i = 0; i < m->count; i++) {
        LPMITEM it = item_at(m, i);
        if (it->flags & MF_OWNERDRAW) {
            int ow, oh;
            HMENU hm = menu_of(m);
            od_measure_at(m, i, &ow, &oh);
            if ((m = valid_menu(hm)) == 0 || i >= m->count)
                break;
            it = item_at(m, i);
            it->rc.left = ow;
            if (oh > h)
                h = oh;
        }
    }
    for (i = 0; i < m->count; i++) {
        LPMITEM it = item_at(m, i);
        /* the text's width plus a system-font cell (8 pixels) on each side
           (US5: File, Options, Window, Help with texts of 24, 50, 52, 30
           pixels start 0, 40, 106, 174 pixels into the bar) */
        int cc = cxSysCharMenu();
        int w = item_text_width(hdc, it) + 2 * cc;
        if (it->flags & MF_BITMAP)
            /* a bitmap: its own width, no margins (US18: a maximised MDI
               child's system-menu bitmap, 19 wide, then File at 19;
               UNVERIFIED for a bitmap taller than the bar) */
            w = bitmap_width(it->text);
        else if (it->flags & MF_OWNERDRAW) {
            /* its width with the margins of a text, the row as high as it
               if higher (3.1, US54: 50 wide, 20 high, at 44,23-110,43 of
               the window) */
            w = it->rc.left + 2 * cc;
        } else if (align)
            /* CS_BYTEALIGNCLIENT: the width to the nearest 8 pixels
               (Program Manager on 3.1, its items highlighted: File 40,
               Options 64, Window 72, Help 48 for texts of 24, 50, 52, 30;
               the same widths after a maximised group's 19-pixel bitmap,
               File then at 19: the widths are rounded, not the places) */
            w = (w + 4) / 8 * 8;
        /* a text that starts with 08h: that item and the ones after it
           right-justified as with MF_HELP, the item its text's width (the
           08h counted as a character) plus one cell, not two, its text
           still a cell in (US38: "\bFour" 41 wide, "Four" at 8) */
        if (!(it->flags & (MF_BITMAP | MF_OWNERDRAW | MF_SEPARATOR)) && it->text &&
            *STEXT(it->text) == '\b') {
            w -= cc;
            if (help == m->count)
                help = i;
        }
        if ((it->flags & MF_HELP) && help == m->count)
            help = i;
        if (x + w > width && x > 0) {
            /* a further row one pixel more down (3.1: File Manager made
               narrow, its bar on two rows, the second's text 19 pixels
               below the first's, the bar 37 high) */
            x = 0;
            y += h + sysmet[SM_CYBORDER];
        }
        SetRect(&it->rc, x, y, x + w, y + h);
        x += w;
    }
    /* MF_HELP: that item and the ones after it at the right end of their
       row (US18: a maximised MDI child's restore button, the bar's last
       19 pixels) */
    if (help < m->count) {
        LPMITEM last = item_at(m, m->count - 1);
        int shift = width - last->rc.right;
        if (shift > 0)
            for (i = help; i < m->count; i++)
                if (item_at(m, i)->rc.top == last->rc.top)
                    OffsetRect(&item_at(m, i)->rc, shift, 0);
    }
    SelectObject(hdc, old);
    m->cx = width;
    m->cy = y + h;
    return m->cy;
}

int menu_bar_height(PWND w, int width)
{
    LPMENU m = valid_menu((HMENU)w->hMenu);
    if (!m)
        return 0;
    od_owner = HW(w);
    return layout_bar(m, width, (((PCLS)w->cls)->style & CS_BYTEALIGNCLIENT) != 0) +
           sysmet[SM_CYBORDER];
}

/* An item's text in parts (US38, Windows 3.1): the text up to its first
   08h, or without one up to its first '\t', drawn at the item's left with
   its mnemonic; in a popup, the text after that 08h up to the first '\t'
   (none if the tab comes before it) right-aligned at the end of the
   widest item's text (rightx); the text after the first '\t' left-aligned
   at the popup's tab column (tabx). Neither of the last two takes '&' as a
   mnemonic: they are drawn as they are, though the right-aligned part is
   placed by its width without its ampersands ("Two\b&Amp": "&Amp" drawn
   ending 9 pixels past the column). A further '\t' or 08h is drawn as a
   character (the font's box). An 08h first in a popup's item: nothing of
   the text before the tab is drawn. In a bar, an 08h first is skipped
   (the item starts the bar's right-justified group, layout_bar), the
   right-aligned part is never drawn, and the text after a tab is drawn at
   x tabx of the window (8 on VGA, over the first item's text; UNVERIFIED
   for a window whose frame is not 4 pixels wide). Microsoft Visual C++
   1.52's IDE puts 08h before its File menu's accelerators and '\t' in
   its other menus. */
static int ext_noprefix(HDC hdc, const char *s, int n)
{
    char out[128];
    int i, k = 0;
    for (i = 0; i < n && k < (int)sizeof out; i++) {
        if (s[i] == '&') {
            i++;
            if (i >= n)
                break;
        }
        out[k++] = s[i];
    }
    return k ? LOWORD(GetTextExtent(hdc, out, k)) : 0;
}

/* the text before the 08h or tab with its mnemonic: "&&" an ampersand,
   and only the last single '&' underlines the character after it, which
   may be the 08h or tab that ends the part (US38: "Ite&m&\bCtrl" on 3.1
   is "Item" with a 4-pixel line after it, not under the m; "&\tX" a
   4-pixel line alone) */
static void prefix_out(HDC hdc, int x, int y, const char *s, int n)
{
    int cx = x, ulx = 0, i, start = 0;
    char ulc = 0;
    TEXTMETRIC tm;
    GetTextMetrics(hdc, &tm);
    for (i = 0; i <= n; i++) {
        if (i == n || s[i] == '&') {
            if (i > start) {
                TextOut(hdc, cx, y, s + start, i - start);
                cx += LOWORD(GetTextExtent(hdc, s + start, i - start)) - tm.tmOverhang;
            }
            if (i < n && s[i + 1] == '&' && i + 1 < n) {
                TextOut(hdc, cx, y, "&", 1);
                cx += LOWORD(GetTextExtent(hdc, "&", 1)) - tm.tmOverhang;
                i++;
            } else if (i < n && s[i + 1]) {
                ulx = cx;
                ulc = s[i + 1];
            }
            start = i + 1;
        }
    }
    if (ulc) {
        int cw = LOWORD(GetTextExtent(hdc, &ulc, 1));
        HPEN pen = CreatePen(PS_SOLID, 1, GetTextColor(hdc));
        HPEN old = SelectObject(hdc, pen);
        MoveTo(hdc, ulx, y + tm.tmAscent + 1);
        LineTo(hdc, ulx + cw, y + tm.tmAscent + 1);
        SelectObject(hdc, old);
        DeleteObject(pen);
    }
}

static void draw_item_text(HDC hdc, LPMITEM it, int x, int y, int rightx, int tabx, BOOL bar)
{
    char buf[128];
    char *t = buf;
    int len, bpos = -1, tpos = -1, i, left;
    RECT r;
    text_of(it, buf, sizeof buf);
    if (bar && *t == '\b')
        t++;
    len = lstr_len(t);
    for (i = 0; i < len; i++) {
        if (t[i] == '\b' && bpos < 0)
            bpos = i;
        if (t[i] == '\t' && tpos < 0)
            tpos = i;
    }
    left = bpos >= 0 ? bpos : tpos >= 0 ? tpos : len;
    if (left)
        prefix_out(hdc, x, y, t, left);
    if (!bar && bpos > 0) {
        int n = (tpos >= 0 ? tpos : len) - bpos - 1;
        if (n > 0) {
            int rx = rightx - ext_noprefix(hdc, t + bpos + 1, n);
            SetRect(&r, rx, y, 0x7FFF, y + cySysChar);
            DrawText(hdc, t + bpos + 1, n, &r, DT_SINGLELINE | DT_NOCLIP | DT_NOPREFIX);
        }
    }
    if (tpos >= 0 && t[tpos + 1]) {
        /* in a bar on an opaque background, over what is there (US38:
           "Th&ree\tY" a Y in a white cell over the first item's O) */
        int mode = bar ? SetBkMode(hdc, OPAQUE) : 0;
        SetRect(&r, tabx, y, 0x7FFF, y + cySysChar);
        DrawText(hdc, t + tpos + 1, -1, &r, DT_SINGLELINE | DT_NOCLIP | DT_NOPREFIX);
        if (bar)
            SetBkMode(hdc, mode);
    }
}

static void draw_bar_item(HDC hdc, LPMENU m, LPMITEM it, int ox, int oy)
{
    BOOL hil = (it->flags & MF_HILITE) != 0;
    RECT r = it->rc;
    OffsetRect(&r, ox, oy);
    if (it->flags & MF_OWNERDRAW) {
        od_draw(hdc, menu_of(m), it, &r, hil);
        return;
    }
    if (it->flags & MF_BITMAP) {
        /* a bitmap, inverted when selected; the restore button of a
           maximised MDI child is drawn pushed instead (OBM_RESTORED)
           (US18: Windows 3.1's Program Manager, its bar's items chosen
           in turn from the keyboard) */
        int half;
        HBITMAP b = item_bitmap(it->text, &half), old;
        BOOL button = b == frame_bitmap(1) || b == frame_bitmap(3);
        BITMAP bm;
        FillRect(hdc, &r, sysbrush[COLOR_MENU]);
        if (hil && button)
            b = frame_bitmap(b == frame_bitmap(1) ? 2 : 4);
        if (b && GetObject(b, sizeof bm, (LPSTR)&bm)) {
            int cx = bm.bmWidth, sx = 0;
            if (half >= 0) {
                cx = sysmet[SM_CXSIZE];
                sx = half ? cx : 0;
                cx += !half;            /* (no line after a window's: US58) */
            }
            old = SelectObject(hdcMem, b);
            BitBlt(hdc, r.left, r.top, cx, bm.bmHeight, hdcMem, sx, 0, SRCCOPY);
            SelectObject(hdcMem, old);
            if (half > 0) {
                HBRUSH ob = SelectObject(hdc, sysbrush[COLOR_WINDOWFRAME]);
                PatBlt(hdc, r.left + cx, r.top, 1, r.bottom - r.top, PATCOPY);
                SelectObject(hdc, ob);
            }
        }
        if (hil && !button)
            InvertRect(hdc, &r);
        return;
    }
    FillRect(hdc, &r, sysbrush[hil ? COLOR_HIGHLIGHT : COLOR_MENU]);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, syscolor[(it->flags & MF_GRAYED) ? COLOR_GRAYTEXT :
                               hil ? COLOR_HIGHLIGHTTEXT : COLOR_MENUTEXT]);
    {
        COLORREF bk = SetBkColor(hdc, syscolor[hil ? COLOR_HIGHLIGHT : COLOR_MENU]);
        draw_item_text(hdc, it, r.left + cxSysCharMenu(), r.top, 0, cxSysCharMenu(), TRUE);
        SetBkColor(hdc, bk);
    }
}

void menu_draw_bar(HDC hdc, PWND w, int x, int y, int width)
{
    LPMENU m = valid_menu((HMENU)w->hMenu);
    HFONT old;
    UINT i;
    RECT r;
    if (!m)
        return;
    od_owner = HW(w);
    layout_bar(m, width, (((PCLS)w->cls)->style & CS_BYTEALIGNCLIENT) != 0);
    m->hwnd = HW(w);
    old = SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    SetRect(&r, x, y, x + width, y + m->cy);
    FillRect(hdc, &r, sysbrush[COLOR_MENU]);
    for (i = 0; i < m->count; i++)
        draw_bar_item(hdc, m, item_at(m, i), x, y);
    /* the black line under the bar */
    {
        HBRUSH ob = SelectObject(hdc, sysbrush[COLOR_WINDOWFRAME]);
        PatBlt(hdc, x, y + m->cy, width, sysmet[SM_CYBORDER], PATCOPY);
        SelectObject(hdc, ob);
    }
    SelectObject(hdc, old);
}

/* the padding of a menu-bar item: a system-font character cell (8 on
   VGA, measured), which is the dialog base unit, not tmAveCharWidth */
int cxSysCharMenu(void)
{
    return LOWORD(GetDialogBaseUnits());
}

/* ---- popup menus ----
   Measured (US4: a File menu with a check mark, a separator, a grayed
   item and an accelerator; the system menu): a black frame and a one-pixel
   shadow right and below it, starting a pixel in; items SM_CYMENU high,
   separators 7 with their line 3 down; the text 15 pixels in, the
   accelerators left-aligned 8 pixels after the widest text, 14 pixels
   from the right edge. UNVERIFIED: the margins as rules, the shadow's
   colour (light gray over white here) and the width of a menu without
   accelerators (the same 14 assumed). */
#define POP_LEFT    15
#define POP_GAP     8
#define POP_RIGHT   14
typedef struct POPUP {
    HMENU  menu;
    HWND   hwnd;                /* its window (class #32768) */
    int    sel;                 /* selected item, -1 none */
    HWND   owner;
} POPUP;

static void layout_popup(LPMENU m)
{
    HDC hdc = hdcScreen;
    HFONT old = SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    int y = 0, wmax = 0, tabmax = 0, odmax = 0;
    UINT i;
    for (i = 0; i < m->count; i++) {
        LPMITEM it = item_at(m, i);
        char buf[128], *tab;
        int h = (it->flags & MF_SEPARATOR) ? cySysChar / 2 - 1 : sysmet[SM_CYMENU];
        text_of(it, buf, sizeof buf);
        for (tab = buf; *tab && *tab != '\t'; tab++)
            ;
        {
            /* a submenu's item counts 16 more for its arrow (US53 on 3.1:
               "Sub" alone, 25 wide, a popup 16 wider than for a plain
               item; with "Two" (26), 15; "Long submenu name" (136) with
               "Xx", 16; US51's, 4 wider than its widest plain "Three") */
            int w = item_text_width(hdc, it) + ((it->flags & MF_POPUP) ? 16 : 0);
            if (it->flags & MF_OWNERDRAW) {
                /* the popup 16 wider than it, no text margins (3.1, US54:
                   50 wide, the items 1-65 of a popup 66 wide) */
                od_measure_at(m, i, &w, &h);
                it = item_at(m, i);
                if (w + 16 > odmax)
                    odmax = w + 16;
                w = 0;
            }
            if (w > wmax)
                wmax = w;
            if (*tab) {
                int tw = LOWORD(GetTextExtent(hdc, tab + 1, lstr_len(tab + 1)));
                if (tw > tabmax)
                    tabmax = tw;
            }
        }
        SetRect(&it->rc, 0, y, 0, y + h);
        y += h;
    }
    m->cx = POP_LEFT + wmax + (tabmax ? POP_GAP + tabmax : 0) + POP_RIGHT + 2;
    if (odmax > m->cx)
        m->cx = odmax;
    m->cy = y + 2;
    m->tabx = POP_LEFT + wmax + POP_GAP;
    for (i = 0; i < m->count; i++) {
        LPMITEM it = item_at(m, i);
        it->rc.left = 1;
        it->rc.right = m->cx - 1;
        OffsetRect(&it->rc, 0, 1);
    }
    SelectObject(hdc, old);
}

static HBITMAP bmCheck;

static void draw_popup_item(HDC hdc, LPMENU m, LPMITEM it, BOOL hil)
{
    RECT r = it->rc;
    BOOL grayhil = hil && (it->flags & MF_GRAYED);
    if (it->flags & MF_SEPARATOR) {
        HBRUSH ob;
        FillRect(hdc, &r, sysbrush[COLOR_MENU]);
        ob = SelectObject(hdc, sysbrush[COLOR_MENUTEXT]);
        PatBlt(hdc, r.left, (r.top + r.bottom) / 2, r.right - r.left, 1, PATCOPY);
        SelectObject(hdc, ob);
        return;
    }
    if (it->flags & MF_OWNERDRAW) {
        od_draw(hdc, menu_of(m), it, &r, hil);
        return;
    }
    FillRect(hdc, &r, sysbrush[hil ? COLOR_HIGHLIGHT : COLOR_MENU]);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, syscolor[(it->flags & MF_GRAYED) ? COLOR_GRAYTEXT :
                               hil ? COLOR_HIGHLIGHTTEXT : COLOR_MENUTEXT]);
    /* the check mark: SetMenuItemBitmaps' for the item's state, else
       OBM_CHECK when checked (3.1 SDK), centred in the item's height at
       its left */
    {
        HBITMAP cb = (it->flags & MF_CHECKED) ? (HBITMAP)it->hbmCheck : (HBITMAP)it->hbmUncheck;
        BITMAP bm;
        if (!cb && (it->flags & MF_CHECKED)) {
            if (!bmCheck)
                bmCheck = LoadBitmap(0, MAKEINTRESOURCE(OBM_CHECK));
            cb = bmCheck;
        }
        if (cb && GetObject(cb, sizeof bm, (LPSTR)&bm)) {
            HBITMAP old = SelectObject(hdcMem, cb);
            COLORREF tc = SetTextColor(hdc, syscolor[hil ? COLOR_HIGHLIGHTTEXT : COLOR_MENUTEXT]);
            COLORREF bc = SetBkColor(hdc, syscolor[hil ? COLOR_HIGHLIGHT : COLOR_MENU]);
            int cx = cb == bmCheck ? 14 : bm.bmWidth, cy = cb == bmCheck ? 14 : bm.bmHeight;
            BitBlt(hdc, r.left, r.top + (r.bottom - r.top - cy) / 2, cx, cy, hdcMem, 0, 0, SRCCOPY);
            SetTextColor(hdc, tc);
            SetBkColor(hdc, bc);
            SelectObject(hdcMem, old);
        }
    }
    if (grayhil) {
        /* a grayed item under the highlight: its text in the highlight
           text colour through GrayString's checkerboard (US4: the system
           menu's Restore) */
        HDC mem = CreateCompatibleDC(hdc);
        int cx = r.right - r.left, cy = r.bottom - r.top;
        HBITMAP bm = CreateBitmap(cx, cy, 1, 1, NULL), ob = SelectObject(mem, bm);
        HFONT of = SelectObject(mem, GetStockObject(SYSTEM_FONT));
        HBRUSH obr;
        DWORD org = GetDCOrg(hdc);
        PatBlt(mem, 0, 0, cx, cy, WHITENESS);
        SetBkMode(mem, TRANSPARENT);
        SetTextColor(mem, RGB(0, 0, 0));
        draw_item_text(mem, it, POP_LEFT, 0, m->tabx - POP_GAP, m->tabx, FALSE);
        UnrealizeObject(hbrGray);
        /* the checkerboard starts at the item's corner, not the screen's:
           Windows Write's grayed Undo under the highlight, its item at
           49,42 on screen, had the other phase than w16 gave it from the
           screen; the system menu's Restore (US4) sat at an even place.
           UNVERIFIED: its shortcut (Ctrl+Z) was one pixel further right
           on 3.1 than in the item's other states */
        (void)org;
        SetBrushOrg(mem, 0, 0);
        obr = SelectObject(mem, hbrGray);
        PatBlt(mem, 0, 0, cx, cy, 0x00FA0089L);     /* DPo */
        SelectObject(mem, obr);
        {
            COLORREF tc = SetTextColor(hdc, RGB(0, 0, 0)), bc = SetBkColor(hdc, RGB(255, 255, 255));
            obr = SelectObject(hdc, sysbrush[COLOR_HIGHLIGHTTEXT]);
            BitBlt(hdc, r.left, r.top, cx, cy, mem, 0, 0, 0x00B8074AL);   /* PSDPxax */
            SelectObject(hdc, obr);
            SetTextColor(hdc, tc);
            SetBkColor(hdc, bc);
        }
        SelectObject(mem, of);
        SelectObject(mem, ob);
        DeleteObject(bm);
        DeleteDC(mem);
        return;
    }
    draw_item_text(hdc, it, r.left + POP_LEFT, r.top, r.left + m->tabx - POP_GAP,
                   r.left + m->tabx, FALSE);
    if (it->flags & MF_POPUP) {
        /* a submenu's arrow: a triangle 5 wide and 9 high pointing right,
           its tip 4 pixels in from the frame, centred on the item's
           height, in the text's colour; its item counts 16 more in the
           width (layout_popup, US53); the open submenu covers it (open_sub).
           UNVERIFIED grayed */
        HBRUSH b = CreateSolidBrush(GetTextColor(hdc)), ob = SelectObject(hdc, b);
        int k, top = r.top + (r.bottom - r.top - 9) / 2;
        for (k = 0; k < 5; k++)
            PatBlt(hdc, r.right - 7 + k, top + k, 1, 9 - 2 * k, PATCOPY);
        SelectObject(hdc, ob);
        DeleteObject(b);
    }
}

LRESULT WINAPI __loadds MenuWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HMENU hm = (HMENU)GetWindowWord(h, 0);
        LPMENU m = valid_menu(hm);
        HDC hdc = BeginPaint(h, &ps);
        if (m) {
            HFONT old = SelectObject(hdc, GetStockObject(SYSTEM_FONT));
            UINT i;
            RECT r;
            GetClientRect(h, &r);
            /* the shadow, its corner pixels left as they were */
            r.right--;
            r.bottom--;
            {
                HBRUSH ob = SelectObject(hdc, sysbrush[COLOR_BTNFACE]);
                PatBlt(hdc, r.right, 1, 1, r.bottom, PATCOPY);
                PatBlt(hdc, 1, r.bottom, r.right, 1, PATCOPY);
                SelectObject(hdc, ob);
            }
            FrameRect(hdc, &r, sysbrush[COLOR_WINDOWFRAME]);
            for (i = 0; i < m->count; i++) {
                LPMITEM it = item_at(m, i);
                draw_popup_item(hdc, m, it, (it->flags & MF_HILITE) != 0);
            }
            SelectObject(hdc, old);
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(h, &r);
        r.right--;
        r.bottom--;
        FillRect((HDC)wp, &r, sysbrush[COLOR_MENU]);
        return 1;
    }
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    }
    return DefWindowProc(h, msg, wp, lp);
}

/* ---- the menu loop ---- */
typedef struct MLOOP {
    HWND   owner;               /* the window whose menu it is */
    HMENU  bar;                 /* its menu bar (or 0 for TrackPopupMenu) */
    BOOL   sysmenu;             /* the bar is the system menu */
    int    barsel;              /* selected bar item, -1 none */
    HMENU  popup;               /* open popup */
    HWND   hwndPopup;
    int    sel;
    UINT   result;              /* command chosen, 0 none */
    BOOL   resultsys;
    BOOL   done;
    BOOL   quiet;               /* USER's own menu (the scroll-bar menu):
                                   nothing is sent or posted to the owner,
                                   the command is returned (menu_track_quiet) */
    BOOL   rbutton;             /* TPM_RIGHTBUTTON: the right button
                                   chooses and closes as the left one does */
    HMENU  menubar;             /* the window's menu bar, for the arrow
                                   keys between it and the system menu */
    BOOL   sysinv;              /* the system-menu box is inverted */
    /* cascading submenus: the levels under the innermost one (popup,
       hwndPopup, sel), outermost first */
    struct { HMENU popup; HWND hwnd; int sel; } up[8];
    int    nup;
    BOOL   mouse;               /* the selection made with the mouse:
                                   WM_MENUSELECT's MF_MOUSESELECT (8000h;
                                   US51 on 3.1, every mouse selection) */
    BOOL   track;               /* TrackPopupMenu's: a release outside it
                                   ends it too, but within keep (US62) */
    RECT   keep;                /* its rectangle (screen; empty: none) */
} MLOOP;

#ifndef MF_MOUSESELECT
#define MF_MOUSESELECT 0x8000
#endif

void sysbox_rect(PWND w, RECT *r);
HWND icon_title_of(HWND h);
extern HWND hwndSysMenuOpen;

static void invert_sysbox(MLOOP *l)
{
    PWND w = valid_wnd(l->owner);
    RECT r;
    HDC hdc;
    if (!w || !(w->style & WS_SYSMENU) || (w->style & WS_MINIMIZE))
        return;
    sysbox_rect(w, &r);
    hwndSysMenuOpen = hwndSysMenuOpen ? 0 : l->owner;   /* for repaints */
    hdc = get_dc(l->owner, TRUE, 0, 0);
    InvertRect(hdc, &r);
    release_dc(l->owner, hdc);
}

/* the system-menu box inverted while the system menu is the selected
   part of the bar, with its popup open or not (3.1: Program Manager's
   bar, Right from its last item: the box inverted, no popup) */
static void set_sysinv(MLOOP *l, BOOL on)
{
    if (on != l->sysinv) {
        invert_sysbox(l);
        l->sysinv = on;
    }
}

static void select_popup_item(MLOOP *l, int sel);

static void close_level(MLOOP *l)
{
    /* its item unselected first (3.1, US54: ODA_SELECT without
       ODS_SELECTED for the selected owner-drawn item as Esc closed it) */
    if (l->hwndPopup && l->sel >= 0)
        select_popup_item(l, -1);
    if (l->hwndPopup) {
        DestroyWindow(l->hwndPopup);
        l->hwndPopup = 0;
    }
    if (l->popup) {
        LPMENU m = valid_menu(l->popup);
        UINT i;
        if (m)
            for (i = 0; i < m->count; i++)
                item_at(m, i)->flags &= ~MF_HILITE;
    }
    l->popup = 0;
    l->sel = -1;
    if (l->nup) {                       /* back to the level under it */
        l->nup--;
        l->popup = l->up[l->nup].popup;
        l->hwndPopup = l->up[l->nup].hwnd;
        l->sel = l->up[l->nup].sel;
    }
}

static void close_popup(MLOOP *l)
{
    while (l->nup)
        close_level(l);
    close_level(l);
}

static void select_popup_item(MLOOP *l, int sel)
{
    LPMENU m = valid_menu(l->popup);
    HDC hdc;
    HFONT old;
    if (!m || sel == l->sel)
        return;
    hdc = GetDC(l->hwndPopup);
    old = SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    od_select = TRUE;
    if (l->sel >= 0 && (UINT)l->sel < m->count) {
        item_at(m, l->sel)->flags &= ~MF_HILITE;
        draw_popup_item(hdc, m, item_at(m, l->sel), FALSE);
    }
    l->sel = sel;
    if (sel >= 0 && (UINT)sel < m->count) {
        LPMITEM it = item_at(m, sel);
        it->flags |= MF_HILITE;
        draw_popup_item(hdc, m, it, TRUE);
        if (!l->quiet)
            send_message(l->owner, WM_MENUSELECT, (it->flags & MF_POPUP) ? (UINT)it->id : it->id,
                         MAKELONG(it->flags | (l->mouse ? MF_MOUSESELECT : 0), l->popup));
    }
    od_select = FALSE;
    SelectObject(hdc, old);
    ReleaseDC(l->hwndPopup, hdc);
}

static void open_popup(MLOOP *l, HMENU popup, int x, int y)
{
    LPMENU m;
    if (!valid_menu(popup))
        return;
    if (!l->quiet)
        send_message(l->owner, WM_INITMENUPOPUP, (WPARAM)popup,
                     l->nup ? MAKELONG(l->up[l->nup - 1].sel, FALSE)
                            : MAKELONG(l->barsel, l->sysmenu));
    if ((m = valid_menu(popup)) == 0)  /* (again: the owner may have changed it) */
        return;
    od_owner = l->owner;
    layout_popup(m);
    /* an icon's system menu (a click on it, Alt+Space or Alt+-): above
       the icon, its last line (the popup's shadow row) on the icon's
       top line; where there is no room above, below the icon's title
       (3.1: Program Manager's icon at 21,408 had its menu at 22,266,
       one at 21,-18 at 22,44 under its two-line title; a group's icon
       at 168,308 in Program Manager at 172,166. UNVERIFIED why the
       left edge is 1 pixel in on the desktop and 4 for an MDI child) */
    if (l->sysmenu && valid_wnd(l->owner) && (PW(l->owner)->style & WS_MINIMIZE)) {
        PWND o = PW(l->owner);
        x = o->rcWindow.left + sysmet[(o->style & WS_CHILD) ? SM_CXFRAME : SM_CXBORDER];
        y = o->rcWindow.top - m->cy;
        if (y < 0) {
            HWND t = icon_title_of(l->owner);
            y = t && (PW(t)->style & WS_VISIBLE) ? PW(t)->rcWindow.bottom : o->rcWindow.bottom;
        }
    }
    if (x + m->cx > sysmet[SM_CXSCREEN])
        x = sysmet[SM_CXSCREEN] - m->cx;
    if (y + m->cy > sysmet[SM_CYSCREEN])
        y = sysmet[SM_CYSCREEN] - m->cy;
    l->popup = popup;
    l->sel = -1;
    l->hwndPopup = create_window(0, MAKEINTRESOURCE(32768), NULL, WS_POPUP, x, y, m->cx + 1, m->cy + 1,
                                 l->owner, 0, hInstUser, NULL);
    if (l->hwndPopup) {
        SetWindowWord(l->hwndPopup, 0, (WORD)popup);
        /* painted by its WM_PAINT, after what is already posted (3.1,
           US54: an owner-drawn popup closed by a posted Esc had no
           ODA_DRAWENTIRE) */
        set_window_pos(l->hwndPopup, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE |
                       SWP_SHOWWINDOW | SWP_NOACTIVATE);
    }
}

/* the innermost popup's selected item's submenu, opened beside the item:
   on its right, 8 pixels over the popup's right side, its top at the
   item's (US51 on 3.1, boot-test case submenu); on its left when the
   screen has no room on the right (UNVERIFIED there) */
static BOOL open_sub(MLOOP *l)
{
    LPMENU m = valid_menu(l->popup), sm;
    LPMITEM it;
    HMENU sub;
    RECT pr;
    int x, y;
    if (!m || l->sel < 0 || (UINT)l->sel >= m->count || !l->hwndPopup ||
        l->nup >= (int)(sizeof l->up / sizeof l->up[0]))
        return FALSE;
    it = item_at(m, l->sel);
    if (!(it->flags & MF_POPUP) || (it->flags & (MF_GRAYED | MF_DISABLED)))
        return FALSE;
    sub = (HMENU)it->id;
    if ((sm = valid_menu(sub)) == 0)
        return FALSE;
    pr = PW(l->hwndPopup)->rcWindow;
    /* 8 pixels over the popup's right side, its arrow under the submenu
       (US51 on 3.1: the parent's right edge at 115, the submenu's left
       edge at 108) */
    x = pr.right - 1 - 8;
    y = pr.top + it->rc.top - 1;
    od_owner = l->owner;
    layout_popup(sm);
    if (x + sm->cx > sysmet[SM_CXSCREEN])
        x = pr.left - sm->cx;
    l->up[l->nup].popup = l->popup;
    l->up[l->nup].hwnd = l->hwndPopup;
    l->up[l->nup].sel = l->sel;
    l->nup++;
    l->popup = 0;
    l->hwndPopup = 0;
    l->sel = -1;
    open_popup(l, sub, x, y);
    if (!l->hwndPopup) {                /* not opened: the level back */
        l->nup--;
        l->popup = l->up[l->nup].popup;
        l->hwndPopup = l->up[l->nup].hwnd;
        l->sel = l->up[l->nup].sel;
        return FALSE;
    }
    return TRUE;
}

static void bar_rect(MLOOP *l, int i, RECT *r)
{
    PWND w = PW(l->owner);
    LPMENU m = valid_menu(l->bar);
    *r = item_at(m, i)->rc;
    OffsetRect(r, w->rcClient.left, w->rcClient.top - m->cy - sysmet[SM_CYBORDER]);
}

static void select_bar(MLOOP *l, int i, BOOL open)
{
    LPMENU m = valid_menu(l->bar);
    HDC hdc;
    PWND w = PW(l->owner);
    close_popup(l);
    if (l->sysmenu) {
        if (open) {
            RECT r;
            GetWindowRect(l->owner, &r);
            /* on the caption's lower line (US4) */
            open_popup(l, l->bar, r.left + sysmet[SM_CXFRAME],
                       r.top + sysmet[SM_CYFRAME] - 2 + sysmet[SM_CYCAPTION]);
            if (l->hwndPopup)
                set_sysinv(l, TRUE);
        }
        return;
    }
    if (!m)
        return;
    hdc = get_dc(l->owner, TRUE, 0, 0);
    {
        HFONT old = SelectObject(hdc, GetStockObject(SYSTEM_FONT));
        int ox = w->rcClient.left - w->rcWindow.left;
        int oy = w->rcClient.top - w->rcWindow.top - m->cy - sysmet[SM_CYBORDER];
        od_owner = l->owner;
        od_select = TRUE;
        if (l->barsel >= 0 && (UINT)l->barsel < m->count) {
            item_at(m, l->barsel)->flags &= ~MF_HILITE;
            draw_bar_item(hdc, m, item_at(m, l->barsel), ox, oy);
        }
        l->barsel = i;
        /* (an empty bar has no item 0: its MF_HILITE went into the menu
           heap's header; USER audit, C6) */
        if (i >= 0 && (UINT)i < m->count) {
            LPMITEM it = item_at(m, i);
            it->flags |= MF_HILITE;
            draw_bar_item(hdc, m, it, ox, oy);
            od_select = FALSE;
            send_message(l->owner, WM_MENUSELECT, (it->flags & MF_POPUP) ? (UINT)it->id : it->id,
                         MAKELONG(it->flags | (l->mouse ? MF_MOUSESELECT : 0), l->bar));
        }
        od_select = FALSE;
        SelectObject(hdc, old);
    }
    release_dc(l->owner, hdc);
    m = valid_menu(l->bar);             /* after WM_MENUSELECT */
    if (open && m && i >= 0 && (UINT)i < m->count && (item_at(m, i)->flags & MF_POPUP)) {
        RECT r;
        bar_rect(l, i, &r);
        open_popup(l, (HMENU)item_at(m, i)->id, r.left, r.bottom);   /* on the bar's line */
    }
}

static int next_item(LPMENU m, int i, int dir);

/**
 * @brief The popup of the bar's selected item opens with its first item
 *        selected, for Down, Up and Return on the bar: no WM_MENUSELECT
 *        again for the bar's item (3.1, W32MG). UNVERIFIED for Up and
 *        Return.
 */
static void open_barsel(MLOOP *l)
{
    LPMENU m = valid_menu(l->bar);
    int i = l->barsel;
    RECT r;
    if (!m || i < 0 || (UINT)i >= m->count || !(item_at(m, i)->flags & MF_POPUP))
        return;
    bar_rect(l, i, &r);
    open_popup(l, (HMENU)item_at(m, i)->id, r.left, r.bottom);
    if (l->popup)
        select_popup_item(l, next_item(valid_menu(l->popup), -1, 1));
}

static int mnemonic(LPMENU m, char c)
{
    UINT i;
    c = (char)(DWORD)AnsiUpper((LPSTR)MAKELP(0, (BYTE)c));
    for (i = 0; i < m->count; i++) {
        LPMITEM it = item_at(m, i);
        char buf[128], *p;
        text_of(it, buf, sizeof buf);
        for (p = buf; *p; p++) {
            if (*p == '&' && p[1] == '&') {
                p++;                    /* "&&", a plain "&" (it ended the search: USER audit, M8) */
                continue;
            }
            if (*p == '&' && p[1]) {
                if ((char)(DWORD)AnsiUpper((LPSTR)MAKELP(0, (BYTE)p[1])) == c)
                    return i;
                break;
            }
        }
    }
    return -1;
}

static void choose(MLOOP *l, HMENU h, int i)
{
    LPMENU m = valid_menu(h);
    LPMITEM it;
    if (!m || i < 0 || (UINT)i >= m->count)
        return;
    it = item_at(m, i);
    if (it->flags & (MF_GRAYED | MF_DISABLED | MF_SEPARATOR))
        return;
    if (it->flags & MF_POPUP)
        return;
    l->result = it->id;
    l->resultsys = l->sysmenu;
    l->done = TRUE;
}

static int next_item(LPMENU m, int i, int dir)
{
    int n = m->count, k;
    for (k = 0; k < n; k++) {
        i = (i + dir + n) % n;
        if (!(item_at(m, i)->flags & MF_SEPARATOR))
            return i;
    }
    return -1;
}

/* the window's system menu can be reached from its bar with the arrow
   keys */
static BOOL sys_reachable(MLOOP *l)
{
    PWND w = valid_wnd(l->owner);
    return !l->quiet && w && !(w->style & WS_CHILD) && (w->style & WS_SYSMENU) &&
           valid_menu(l->menubar) && l->bar == l->menubar;
}

void sysmenu_states_of(HWND h, HMENU m);

/* the bar's selection moves to the system menu, its popup opened if one
   was open */
static void to_sysmenu(MLOOP *l, BOOL open)
{
    select_bar(l, -1, FALSE);
    l->bar = sysmenu_of(PW(l->owner));
    l->sysmenu = TRUE;
    sysmenu_states_of(l->owner, l->bar);
    if (open) {
        select_bar(l, 0, TRUE);
        select_popup_item(l, 0);
    } else
        set_sysinv(l, TRUE);
}

/* the owner told what is selected again once a popup has closed: the item
   it belonged to (3.1, W32MG: Escape; UNVERIFIED for Left) */
static void tell_selected(MLOOP *l)
{
    HMENU h = l->popup ? l->popup : l->bar;
    int i = l->popup ? l->sel : l->barsel;
    LPMENU m = valid_menu(h);
    if (l->quiet || !m || i < 0 || (UINT)i >= m->count)
        return;
    send_message(l->owner, WM_MENUSELECT, (UINT)item_at(m, i)->id, MAKELONG(item_at(m, i)->flags, h));
}

static void menu_key(MLOOP *l, UINT vk)
{
    LPMENU bar = valid_menu(l->bar), pop = valid_menu(l->popup);
    switch (vk) {
    case VK_ESCAPE:
        if (l->nup) {
            close_level(l);             /* a submenu: back one level */
            tell_selected(l);
        } else if (l->popup && !l->sysmenu && bar) {
            close_popup(l);
            tell_selected(l);
        } else
            l->done = TRUE;
        break;
    case VK_LEFT:
    case VK_RIGHT:
        /* in a popup: Right opens the selected item's submenu, its first
           item selected; Left closes a submenu */
        if (vk == VK_RIGHT && pop && open_sub(l)) {
            select_popup_item(l, 0);
            break;
        }
        if (vk == VK_LEFT && l->nup) {
            close_level(l);
            tell_selected(l);
            break;
        }
        if (bar && !l->sysmenu) {
            BOOL open = l->popup != 0;
            int i = next_item(bar, l->barsel < 0 ? 0 : l->barsel, vk == VK_LEFT ? -1 : 1);
            /* past either end of the bar: the system menu (3.1: Program
               Manager's bar, Right from its last item inverts the
               system-menu box) */
            if (l->barsel >= 0 && sys_reachable(l) &&
                (vk == VK_LEFT ? i >= l->barsel : i <= l->barsel)) {
                to_sysmenu(l, open);
                break;
            }
            select_bar(l, i, open);
            /* the next popup opens with its first item selected (3.1:
               Program Manager's File menu, Right: Options' Auto Arrange
               selected; US18's screens) */
            if (open && l->popup)
                select_popup_item(l, 0);
        } else if (l->sysmenu && valid_menu(l->menubar) && valid_menu(l->menubar)->count) {
            /* from the system menu into the bar: its first or last item */
            BOOL open = l->popup != 0;
            LPMENU mb = valid_menu(l->menubar);
            int i = vk == VK_RIGHT ? next_item(mb, -1, 1) : next_item(mb, 0, -1);
            close_popup(l);
            set_sysinv(l, FALSE);
            l->sysmenu = FALSE;
            l->bar = l->menubar;
            l->barsel = -1;
            if (i >= 0) {
                select_bar(l, i, open);
                if (open && l->popup)
                    select_popup_item(l, 0);
            }
        }
        break;
    case VK_DOWN:
    case VK_UP:
        if (!pop && l->sysmenu && l->sysinv) {
            select_bar(l, 0, TRUE);             /* the system menu, selected, opened */
            select_popup_item(l, 0);
        } else if (!pop && bar && l->barsel >= 0 && !l->sysmenu)
            open_barsel(l);
        else if (pop)
            select_popup_item(l, next_item(pop, l->sel < 0 ? (vk == VK_DOWN ? -1 : 0) : l->sel,
                                           vk == VK_UP ? -1 : 1));
        break;
    case VK_RETURN:
        if (!pop && l->sysmenu && l->sysinv) {
            select_bar(l, 0, TRUE);
            select_popup_item(l, 0);
        } else if (pop && l->sel >= 0) {
            if (open_sub(l))
                select_popup_item(l, 0);
            else
                choose(l, l->popup, l->sel);
        }
        else if (bar && l->barsel >= 0 && (UINT)l->barsel < bar->count && !l->sysmenu) {
            if (item_at(bar, l->barsel)->flags & MF_POPUP)
                open_barsel(l);
            else
                choose(l, l->bar, l->barsel);   /* a command on the bar itself */
        }
        break;
    }
}

static void menu_char(MLOOP *l, char c)
{
    LPMENU m = valid_menu(l->popup ? l->popup : l->bar);
    int i;
    if (!m)
        return;
    i = mnemonic(m, c);
    if (i < 0) {
        l->done = !l->popup;
        return;
    }
    if (l->popup) {
        select_popup_item(l, i);
        if (open_sub(l)) {              /* a submenu's letter opens it */
            select_popup_item(l, 0);
            return;
        }
        choose(l, l->popup, i);
        /* a grayed item's letter closes the menu, nothing chosen (3.1:
           a maximised group's system menu opened from Program Manager's
           bar with Alt+-, X for the grayed Maximize: the menu went) */
        if ((m = valid_menu(l->popup)) != 0 && (UINT)i < m->count &&
            (item_at(m, i)->flags & (MF_GRAYED | MF_DISABLED)) &&
            !(item_at(m, i)->flags & MF_POPUP))
            l->done = TRUE;
    } else
        select_bar(l, i, TRUE);
}

/**
 * @brief The pointer over a level under the innermost popup (a submenu's
 *        parent): the levels above it close and it is the innermost again,
 *        but over the item whose submenu is open that submenu stays (3.1:
 *        a drag back up a popup past a submenu's item goes on selecting
 *        there; a click on a submenu's item leaves the submenu up after
 *        the release). Before, a drag stopped working in the parent once
 *        a submenu opened, and a click's release closed the submenu it
 *        had opened.
 * @param l  the menu loop
 * @param pt the pointer, in screen coordinates
 * @return 0 not over an outer level (or over the innermost), 1 that level
 *         the innermost now, 2 over the item whose submenu is open
 */
static int to_level_at(MLOOP *l, POINT pt)
{
    int lv;
    if (l->hwndPopup && PtInRect(&PW(l->hwndPopup)->rcWindow, pt))
        return 0;
    for (lv = l->nup - 1; lv >= 0; lv--) {
        HWND w = l->up[lv].hwnd;
        LPMENU m = valid_menu(l->up[lv].popup);
        UINT i;
        int it = -1;
        POINT q = pt;
        if (!valid_wnd(w) || !m || !PtInRect(&PW(w)->rcWindow, pt))
            continue;
        q.x -= PW(w)->rcWindow.left;
        q.y -= PW(w)->rcWindow.top;
        for (i = 0; i < m->count; i++)
            if (PtInRect(&item_at(m, i)->rc, q)) {
                it = (int)i;
                break;
            }
        if (it >= 0 && it == l->up[lv].sel) {
            while (l->nup > lv + 1)     /* its own submenu stays */
                close_level(l);
            return 2;
        }
        while (l->nup > lv)
            close_level(l);
        /* the level's own selection reported again as it becomes the
           innermost (US51 on 3.1: a drag from a submenu's item, its
           submenu open, on to the next item: WM_MENUSELECT for the
           submenu's item, then for the next) */
        if (!l->quiet && l->sel >= 0 && (UINT)l->sel < m->count) {
            LPMITEM si = item_at(m, l->sel);
            send_message(l->owner, WM_MENUSELECT, si->id,
                         MAKELONG(si->flags | (l->mouse ? MF_MOUSESELECT : 0), l->popup));
        }
        return 1;
    }
    return 0;
}

/**
 * @brief The pointer moved with the button held (a drag from the bar into
 *        a popup, as Windows 3.1's menus track it): the item under it
 *        selected (a submenu opened, as a press does), another bar item's
 *        popup opened, nothing selected off the items. Before, moves were
 *        ignored and only the release counted: a drag down from a menu's
 *        name left the selection behind.
 * @param l  the menu loop
 * @param pt the pointer, in screen coordinates
 */
static void drag_to(MLOOP *l, POINT pt)
{
    LPMENU pop, bar = valid_menu(l->bar);
    if (to_level_at(l, pt) == 2) {
        select_popup_item(l, -1);       /* (the submenu: nothing in it) */
        return;
    }
    pop = valid_menu(l->popup);
    if (pop && l->hwndPopup && PtInRect(&PW(l->hwndPopup)->rcWindow, pt)) {
        UINT i;
        pt.x -= PW(l->hwndPopup)->rcWindow.left;
        pt.y -= PW(l->hwndPopup)->rcWindow.top;
        for (i = 0; i < pop->count; i++)
            if (PtInRect(&item_at(pop, i)->rc, pt)) {
                if ((int)i != l->sel) {
                    select_popup_item(l, i);
                    open_sub(l);
                }
                return;
            }
        select_popup_item(l, -1);
        return;
    }
    if (bar && !l->sysmenu) {
        UINT i;
        for (i = 0; i < bar->count; i++) {
            RECT r;
            bar_rect(l, i, &r);
            if (PtInRect(&r, pt)) {
                if ((int)i != l->barsel)
                    select_bar(l, i, TRUE);
                return;
            }
        }
    }
    if (pop && l->hwndPopup)
        select_popup_item(l, -1);
}

/* the loop: messages for the menu are read here; others are passed on */
extern int menu_mode;
extern WORD lastkey;                    /* input.c: Alt alone opens the menu */

/**
 * @brief A mouse message as the menu loop, its message filter hook and the
 *        owner get it on 3.1 (US62): the owner's, a client area message
 *        whatever is under the pointer, its place in screen coordinates; a
 *        press without its own button in wParam, but not with
 *        TPM_RIGHTBUTTON. SimCity's hook takes a press for one in the
 *        popup by that place, and forgot the item chosen otherwise.
 * @param l the menu loop
 * @param m the message, changed in place
 */
static void menu_mouse(MLOOP *l, MSG *m)
{
    if (m->message >= WM_NCMOUSEMOVE && m->message <= WM_NCMBUTTONDBLCLK) {
        m->message += WM_MOUSEMOVE - WM_NCMOUSEMOVE;
        m->wParam = (GetKeyState(VK_LBUTTON) < 0 ? MK_LBUTTON : 0) | (GetKeyState(VK_RBUTTON) < 0 ? MK_RBUTTON : 0) |
                    (GetKeyState(VK_MBUTTON) < 0 ? MK_MBUTTON : 0) | (GetKeyState(VK_SHIFT) < 0 ? MK_SHIFT : 0) |
                    (GetKeyState(VK_CONTROL) < 0 ? MK_CONTROL : 0);
    } else if (m->message < WM_MOUSEFIRST || m->message > WM_MOUSELAST)
        return;
    if (!l->rbutton && (m->message == WM_LBUTTONDOWN || m->message == WM_LBUTTONDBLCLK))
        m->wParam &= ~MK_LBUTTON;
    m->hwnd = l->owner;
    m->lParam = MAKELONG(m->pt.x, m->pt.y);
}

static void run_menu(MLOOP *l)
{
    MSG msg, pass;
    HWND oldcap = GetCapture();
    /* the arrow while a menu is up, whatever the window under it chose
       (3.1: the arrow over Notepad's Help menu, opened from the keyboard
       with the pointer over the edit control; the menu class has no
       cursor, US2) */
    pass.message = 0;
    menu_mode++;
    SetCursor(load_icon_cursor(0, IDC_ARROW, TRUE));
    /* the caret goes on blinking (3.1: Notepad's caret seen both on and
       off while its Help menu is up) */
    while (!l->done) {
        if (!GetMessage(&msg, 0, 0, 0)) {
            PostQuitMessage(msg.wParam);
            break;
        }
        pass = msg;
        menu_mouse(l, &msg);
        /* WH_MSGFILTER (US30 filter on 3.1: MSGF_MENU in TrackPopupMenu's
           loop); nonzero: the hook has dealt with it */
        if (CallMsgFilter(&msg, MSGF_MENU))
            continue;
        /* TPM_RIGHTBUTTON (3.1 SDK: the menu tracks the right button):
           right presses and releases act as left ones */
        if (l->rbutton)
            switch (msg.message) {
            case WM_RBUTTONDOWN: msg.message = WM_LBUTTONDOWN; break;
            case WM_RBUTTONUP: msg.message = WM_LBUTTONUP; break;
            case WM_RBUTTONDBLCLK: msg.message = WM_LBUTTONDOWN; break;
            case WM_NCRBUTTONDOWN: msg.message = WM_NCLBUTTONDOWN; break;
            case WM_NCRBUTTONUP: msg.message = WM_NCLBUTTONUP; break;
            case WM_NCRBUTTONDBLCLK: msg.message = WM_NCLBUTTONDOWN; break;
            }
        if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN || msg.message == WM_CHAR ||
            msg.message == WM_SYSCHAR)
            l->mouse = FALSE;
        else if ((msg.message >= WM_MOUSEFIRST && msg.message <= WM_MOUSELAST) ||
                 (msg.message >= WM_NCMOUSEMOVE && msg.message <= WM_NCMBUTTONDBLCLK))
            l->mouse = TRUE;
        switch (msg.message) {
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            /* Alt ends the menu, and let go opens none (US60 on 3.1: the
               control menu up, Ctrl+Alt+B, a window's hot key: the menu
               gone, the window switched to) */
            if (msg.wParam == VK_MENU && !(msg.lParam & 0x40000000L)) {
                lastkey = 0;
                l->done = TRUE;
                continue;
            }
            /* the characters for mnemonics come from here: without this a
               menu opened from the keyboard ignored its item letters. Not
               for Return and Esc, the menu's own keys: their WM_CHAR was
               left in the queue and reached the window after the menu (3.1:
               Notepad's Edit > Time/Date chosen by Enter puts the time
               after the text; w16 put a line break first; Write took the
               '\r' as typing and scrolled back to its caret) */
            if (msg.wParam != VK_RETURN && msg.wParam != VK_ESCAPE)
                TranslateMessage(&msg);
            menu_key(l, msg.wParam);
            continue;
        case WM_CHAR:
        case WM_SYSCHAR:
            menu_char(l, (char)msg.wParam);
            continue;
        case WM_KEYUP:
        case WM_SYSKEYUP:
            continue;
        case WM_LBUTTONDBLCLK:
        case WM_NCLBUTTONDBLCLK:
            /* a double click on the system box while its menu is up: the
               menu ends, then SC_CLOSE (3.1: nothing of the menu stays).
               It went to DefWindowProc inside the loop, so the window
               closed - Program Manager's Exit dialog - under a menu that
               stayed up and live */
            if (l->sysmenu && valid_wnd(l->owner) &&
                (int)send_message(l->owner, WM_NCHITTEST, 0, MAKELONG(msg.pt.x, msg.pt.y)) == HTSYSMENU) {
                l->result = SC_CLOSE;
                l->resultsys = TRUE;
                l->done = TRUE;
                continue;
            }
            /* a double click on an icon: its click put the menu up, the
               second press ends it and the icon opens (3.1: Program
               Manager's icon double-clicked came up restored, no menu) */
            if (l->sysmenu && valid_wnd(l->owner) && (PW(l->owner)->style & WS_MINIMIZE) &&
                (int)send_message(l->owner, WM_NCHITTEST, 0, MAKELONG(msg.pt.x, msg.pt.y)) == HTCAPTION) {
                l->result = SC_RESTORE;
                l->resultsys = TRUE;
                l->done = TRUE;
                continue;
            }
            /* elsewhere: a press like any other */
            msg.message = msg.message == WM_LBUTTONDBLCLK ? WM_LBUTTONDOWN : WM_NCLBUTTONDOWN;
            /* fall through */
        case WM_LBUTTONDOWN:
        case WM_NCLBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_NCLBUTTONUP: {
            POINT pt = msg.pt;
            LPMENU pop, bar = valid_menu(l->bar);
            /* a level under the innermost: the ones above it close; on the
               item whose submenu is up, nothing more, but a release there
               selects the submenu's first item (US51 on 3.1, Sub clicked:
               S1 selected after the release, nothing while held) */
            if (to_level_at(l, pt) == 2) {
                if ((msg.message == WM_LBUTTONUP || msg.message == WM_NCLBUTTONUP) && l->sel < 0)
                    select_popup_item(l, 0);
                continue;
            }
            pop = valid_menu(l->popup);
            if (pop && l->hwndPopup && PtInRect(&PW(l->hwndPopup)->rcWindow, pt)) {
                UINT i;
                pt.x -= PW(l->hwndPopup)->rcWindow.left;
                pt.y -= PW(l->hwndPopup)->rcWindow.top;
                for (i = 0; i < pop->count; i++)
                    if (PtInRect(&item_at(pop, i)->rc, pt)) {
                        if ((int)i == l->sel && (item_at(pop, i)->flags & MF_POPUP))
                            break;      /* its submenu is up already */
                        select_popup_item(l, i);
                        if (open_sub(l))
                            break;      /* a submenu: opened, nothing chosen */
                        if (msg.message == WM_LBUTTONUP || msg.message == WM_NCLBUTTONUP)
                            choose(l, l->popup, i);
                        break;
                    }
                continue;
            }
            if (bar && !l->sysmenu) {
                UINT i, n = bar->count;
                for (i = 0; i < n; i++) {
                    RECT r;
                    bar_rect(l, i, &r);
                    if (PtInRect(&r, pt)) {
                        if (msg.message == WM_LBUTTONDOWN || msg.message == WM_NCLBUTTONDOWN)
                            select_bar(l, i, TRUE);
                        else if (l->barsel == (int)i && !(item_at(bar, i)->flags & MF_POPUP))
                            choose(l, l->bar, i);       /* released on a command */
                        else if (l->popup && l->sel < 0)
                            /* released on the bar item: the popup's first
                               item selected, as from the keyboard (3.1,
                               Program Manager's Help clicked) */
                            select_popup_item(l, 0);
                        break;
                    }
                }
                if (i < n)
                    continue;
            }
            /* TrackPopupMenu's (3.1, US62): the button let go outside the
               menu ends it, but not inside the caller's rectangle; a press
               ends it anywhere and then goes to the window it is for, with
               TPM_RIGHTBUTTON not. SimCity counts on both: its power plant
               tool opens the menu again if it ended with the button up */
            if (msg.message == WM_LBUTTONDOWN || msg.message == WM_NCLBUTTONDOWN) {
                l->done = TRUE;
                if (l->track && !l->rbutton)
                    continue;
            } else if (l->track) {
                /* in the rectangle: it stays, its first item selected; the
                   other button's: nothing */
                if (PtInRect(&l->keep, msg.pt)) {
                    if (l->sel < 0)
                        select_popup_item(l, 0);
                } else if (pass.message != (l->rbutton ? WM_LBUTTONUP : WM_RBUTTONUP) &&
                           pass.message != (l->rbutton ? WM_NCLBUTTONUP : WM_NCRBUTTONUP))
                    l->done = TRUE;
            }
            pass.message = 0;
            continue;
        }
        case WM_MOUSEMOVE:
        case WM_NCMOUSEMOVE:
            /* (the button's state as of this message: GetKeyState) */
            if (GetKeyState(l->rbutton ? VK_RBUTTON : VK_LBUTTON) < 0)
                drag_to(l, msg.pt);
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessage(&msg);
        if (!valid_wnd(l->owner))
            break;
    }
    close_popup(l);
    set_sysinv(l, FALSE);
    if (!l->sysmenu && valid_menu(l->bar) && valid_wnd(l->owner))
        select_bar(l, -1, FALSE);
    if (!l->quiet && valid_wnd(l->owner))
        send_message(l->owner, WM_MENUSELECT, 0, MAKELONG(0xFFFF, 0));
    if (oldcap)
        SetCapture(oldcap);
    menu_mode--;
    if (l->done && l->track && !l->result && valid_wnd(pass.hwnd) &&
        ((pass.message >= WM_LBUTTONDOWN && pass.message <= WM_LBUTTONDBLCLK && pass.message != WM_LBUTTONUP) ||
         pass.message == WM_NCLBUTTONDOWN || pass.message == WM_NCLBUTTONDBLCLK))
        PostMessage(pass.hwnd, pass.message, pass.wParam, pass.lParam);
    if (l->result && !l->quiet && valid_wnd(l->owner))
        PostMessage(l->owner, l->resultsys ? WM_SYSCOMMAND : WM_COMMAND, l->result, 0);
}

/* DefWindowProc's SC_KEYMENU / SC_MOUSEMENU: lp is the key (0: Alt or F10
   alone; ' ': the system menu) */
void menu_track_bar(HWND h, char key)
{
    MLOOP l;
    PWND w = valid_wnd(h);
    LPMENU bar;
    if (!w)
        return;
    fmemset(&l, 0, sizeof l);
    l.owner = h;
    l.barsel = -1;
    l.sel = -1;
    l.bar = (HMENU)w->hMenu;
    if (!(w->style & WS_CHILD))
        l.menubar = l.bar;
    bar = valid_menu(l.bar);
    /* Alt+Space, or Alt (F10) alone in a window without a menu bar: the
       system menu. Alt+letter without a menu bar used to open it as well,
       so Alt+H in a dialog or in Clock put up the system menu */
    if (key == ' ' || (!bar && !key && (w->style & WS_SYSMENU))) {
        l.bar = sysmenu_of(w);
        l.sysmenu = TRUE;
        sysmenu_states(w, l.bar);
        send_message(h, WM_INITMENU, (WPARAM)l.bar, 0);
        select_bar(&l, 0, TRUE);
        select_popup_item(&l, 0);       /* from the keyboard: the first item (US4) */
    } else if (bar) {
        send_message(h, WM_INITMENU, (WPARAM)l.bar, 0);
        if (key) {
            int i = (bar = valid_menu(l.bar)) != 0 ? mnemonic(bar, key) : -1;
            if (i < 0) {
                MessageBeep(0);
                return;
            }
            select_bar(&l, i, TRUE);
            if (l.popup)
                select_popup_item(&l, 0);
        } else
            select_bar(&l, 0, FALSE);
    } else {
        if (key)
            MessageBeep(0);
        return;
    }
    run_menu(&l);
}

/* the bar of window h opened from the keyboard at item i, its popup's
   first item selected (Alt+- with a maximised MDI child: its system menu,
   the bar's first item: mdi.c) */
void menu_track_bar_at(HWND h, int i)
{
    MLOOP l;
    PWND w = valid_wnd(h);
    LPMENU bar;
    if (!w)
        return;
    fmemset(&l, 0, sizeof l);
    l.owner = h;
    l.barsel = -1;
    l.sel = -1;
    l.bar = (HMENU)w->hMenu;
    if (!valid_menu(l.bar))
        return;
    l.menubar = l.bar;
    send_message(h, WM_INITMENU, (WPARAM)l.bar, 0);
    if ((bar = valid_menu(l.bar)) == 0 || i < 0 || (UINT)i >= bar->count)
        return;
    select_bar(&l, i, TRUE);
    if (l.popup)
        select_popup_item(&l, 0);
    run_menu(&l);
}

BOOL WINAPI TrackPopupMenu(HMENU hm, UINT flags, int x, int y, int r, HWND h, const RECT __far *rc)
{
    MLOOP l;
    LPMENU m = valid_menu(hm);
    (void)r;
    mlog("TrackPopupMenu %04X f=%04X %d,%d %04X\r\n", hm, flags, x, y, h);
    if (!m || !valid_wnd(h))
        return FALSE;
    fmemset(&l, 0, sizeof l);
    l.owner = h;
    l.barsel = -1;
    l.rbutton = (flags & TPM_RIGHTBUTTON) != 0;
    l.track = TRUE;
    if (!rc || GP_BAD(rc) || gp_copy(&l.keep, rc, sizeof l.keep) != sizeof l.keep)
        SetRectEmpty(&l.keep);
    l.mouse = GetKeyState(VK_LBUTTON) < 0 || GetKeyState(VK_RBUTTON) < 0;
    od_owner = h;
    layout_popup(m);
    if (flags & TPM_CENTERALIGN)
        x -= m->cx / 2;
    else if (flags & TPM_RIGHTALIGN)
        x -= m->cx;
    open_popup(&l, hm, x, y);
    /* with its button not down (the other one may be: US62), the first
       item selected, as from the keyboard (US38 on 3.1: TrackPopupMenu
       called from a timer's message, the pointer away from the popup;
       UNVERIFIED with a first item grayed or a separator) */
    if (l.hwndPopup && GetAsyncKeyState(l.rbutton ? VK_RBUTTON : VK_LBUTTON) >= 0)
        select_popup_item(&l, 0);
    run_menu(&l);
    return TRUE;
}

/* USER's own popup at x, y (screen; its top left corner there, as
   TrackPopupMenu with TPM_LEFTALIGN | TPM_RIGHTBUTTON): the same loop,
   keyboard and mouse as every other menu, but the owner h gets none of the
   menu's messages (WM_INITMENUPOPUP, WM_MENUSELECT, WM_COMMAND), which an
   application could take for its own; the command chosen is returned, 0
   for none (the scroll-bar menu, scroll.c) */
UINT menu_track_quiet(HMENU hm, int x, int y, HWND h)
{
    MLOOP l;
    if (!valid_menu(hm) || !valid_wnd(h))
        return 0;
    fmemset(&l, 0, sizeof l);
    l.owner = h;
    l.barsel = -1;
    l.quiet = TRUE;
    l.rbutton = TRUE;
    open_popup(&l, hm, x, y);
    if (!l.hwndPopup)
        return 0;
    run_menu(&l);
    return l.result;
}

/* a click on the menu bar at pt (screen) */
void menu_track_point(HWND h, POINT pt)
{
    MLOOP l;
    PWND w = valid_wnd(h);
    LPMENU bar;
    UINT i;
    if (!w || !(bar = valid_menu((HMENU)w->hMenu)))
        return;
    fmemset(&l, 0, sizeof l);
    l.owner = h;
    l.barsel = -1;
    l.sel = -1;
    l.bar = (HMENU)w->hMenu;
    l.menubar = l.bar;
    l.mouse = TRUE;                     /* (a press on the bar) */
    send_message(h, WM_INITMENU, (WPARAM)l.bar, 0);
    for (i = 0; (bar = valid_menu(l.bar)) != 0 && i < bar->count; i++) {
        RECT r;
        bar_rect(&l, i, &r);
        if (PtInRect(&r, pt)) {
            select_bar(&l, i, TRUE);
            break;
        }
    }
    if (l.barsel < 0)
        return;
    run_menu(&l);
}

/* an icon's system menu from a click on it: as from the keyboard, its
   first item selected (3.1: Restore) */
void menu_track_icon(HWND h)
{
    MLOOP l;
    if (!valid_wnd(h))
        return;
    fmemset(&l, 0, sizeof l);
    l.owner = h;
    l.barsel = -1;
    l.sel = -1;
    l.bar = sysmenu_of(PW(h));
    l.sysmenu = TRUE;
    if (!(PW(h)->style & WS_CHILD))
        l.menubar = (HMENU)PW(h)->hMenu;
    sysmenu_states(PW(h), l.bar);
    send_message(h, WM_INITMENU, (WPARAM)l.bar, 0);
    select_bar(&l, 0, TRUE);
    select_popup_item(&l, 0);
    run_menu(&l);
}

void menu_track_sys(HWND h)
{
    MLOOP l;
    if (!valid_wnd(h))
        return;
    fmemset(&l, 0, sizeof l);
    l.owner = h;
    l.barsel = -1;
    l.sel = -1;
    l.bar = sysmenu_of(PW(h));
    l.sysmenu = TRUE;
    if (!(PW(h)->style & WS_CHILD))
        l.menubar = (HMENU)PW(h)->hMenu;
    sysmenu_states(PW(h), l.bar);
    send_message(h, WM_INITMENU, (WPARAM)l.bar, 0);
    select_bar(&l, 0, TRUE);
    run_menu(&l);
}
