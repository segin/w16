/**
 * @file menu.c
 * @brief Menus: the API, the menu bar, popup menus and the menu loop.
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

extern LRESULT WINAPI __loadds MDIClientWndProc(HWND, UINT, WPARAM, LPARAM);   /* mdi.c */
HBITMAP frame_bitmap(int which);        /* nc.c, as these */
void sysbox_rect(PWND w, RECT *r);
extern HWND hwndSysMenuOpen;
HWND icon_title_of(HWND h);             /* pos.c */
extern int menu_mode;                   /* input.c: menu loops running */
extern WORD lastkey;                    /* input.c: Alt alone opens the menu */

/** The parts of the frame's bitmaps (frame_bitmap) a bar uses. */
#define FB_CLOSE     0          /* OBM_CLOSE: both system-menu boxes */
#define FB_RESTORE   1
#define FB_RESTORED  2          /* (pushed) */
#define FB_REDUCE    3
#define FB_REDUCED   4

/** The menu class. */
#define MENU_CLASS   MAKEINTRESOURCE(32768)
/** A menu heap's size at the start, and where the heap starts in it. */
#define HEAP_SIZE    0x418
#define HEAP_START   0x12
/** The longest text of an item that is looked at or drawn, with its NUL. */
#define TEXT_MAX     128
/** Popups in popups: as deep as a search and a template go. */
#define SEARCH_DEPTH 16
#define LOAD_DEPTH   64
/** "No position": GetMenuItemCount's and others' answer, AppendMenu's place. */
#define NONE         ((UINT)-1)
/** The flags that say what an item's data is, if it is no text. */
#define MF_NOTEXT    (MF_BITMAP | MF_OWNERDRAW)
/** An item that can't be chosen. */
#define MF_OFF       (MF_GRAYED | MF_DISABLED)
#ifndef MF_MOUSESELECT
#define MF_MOUSESELECT 0x8000
#endif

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

/** @brief A heap's selector now. @param h its block, or 0 */
static WORD heap_sel(HGLOBAL h)
{
    return h ? HIWORD(GlobalHandle((UINT)h)) : 0;
}

/** @brief Makes a menu heap. @return its block, 0 if there is no memory */
static HGLOBAL make_heap(void)
{
    HGLOBAL h = GlobalAlloc(GMEM_DDESHARE | GMEM_MOVEABLE | GMEM_ZEROINIT, HEAP_SIZE);
    if (h && !LocalInit(heap_sel(h), HEAP_START, HEAP_SIZE - 1)) {
        GlobalFree(h);
        h = 0;
    }
    return h;
}

/**
 * @brief Makes the two heaps: user_init (3.1: after the global atom table).
 */
void menu_heaps_init(void)
{
    hMenuHeap = make_heap();
    hMenuStrHeap = make_heap();
    msel = heap_sel(hMenuHeap);
    ssel = heap_sel(hMenuStrHeap);
}

/** @brief GetFreeSystemResources: the menu heap's selector. */
WORD menu_heap_sel(void)
{
    return msel;
}

/** @brief GetFreeSystemResources: the string heap's selector. */
WORD menu_str_heap_sel(void)
{
    return ssel;
}

/** @brief LocalAlloc in the menu heap. @return the block, 0 if it is full */
static WORD m_alloc(UINT flags, UINT n)
{
    WORD r = msel ? lh_alloc(msel, flags, n) : 0;
    msel = heap_sel(hMenuHeap);
    return r;
}

/**
 * @brief LocalReAlloc in the menu heap. @return the block, 0 if it is full
 */
static WORD m_realloc(WORD h, UINT n, UINT flags)
{
    WORD r = lh_realloc(msel, h, n, flags);
    msel = heap_sel(hMenuHeap);
    return r;
}

/**
 * @brief Copies a string to the string heap. @return the copy, 0 if it does not
 *        fit
 */
static WORD str_dup(LPCSTR s)
{
    WORD n = lstr_len(s) + 1, r = ssel ? lh_alloc(ssel, LMEM_FIXED, n) : 0;
    ssel = heap_sel(hMenuStrHeap);
    if (r)
        fmemcpy(MK_FP(ssel, r), s, n);
    return r;
}

/** A text of the string heap, by its handle. */
#define STEXT(t)    ((LPCSTR)MK_FP(ssel, (t)))

/* ---- [w16] menulog=1 (SYSTEM.INI; docs/w16-settings.md): every menu
   call USER receives, its arguments, an item's text bytes and the
   result, appended to C:\W16MENU.LOG. w16's own diagnostics, for callers
   `[w16] trace` cannot see (Win32s builds a Win32 program's menus
   through procedures it gets with GetProcAddress) ---- */
static WORD mlog_on = 0xFFFF;
static int mlog_depth;          /* > 0: inside LoadMenuIndirect */
/** What a line of the log starts with there. */
#define MLOG_INDENT ((LPCSTR)(mlog_depth ? "  " : ""))

/** @brief Whether the log is on; SYSTEM.INI is read once. */
static BOOL mlog_enabled(void)
{
    if (mlog_on == 0xFFFF)
        mlog_on = GetPrivateProfileInt("w16", "menulog", 0, "SYSTEM.INI");
    return mlog_on != 0;
}

/** @brief Appends a text to the log. */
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

/** @brief Appends a line to the log, if it is on. @param fmt as wsprintf's */
static void __cdecl mlog(LPCSTR fmt, ...)
{
    char b[160];
    if (!mlog_enabled())
        return;
    wvsprintf(b, fmt, (const void __far *)(&fmt + 1));
    mlog_write(b);
}

/**
 * @brief Logs an item's data and the line's end: a string's bytes as text, at
 *        most 64, others as \xNN; a bitmap's or owner-draw's value as a number.
 * @param flags the item's
 * @param data  its data
 */
static void mlog_data(UINT flags, LPCSTR data)
{
    char b[300];
    int n = 0, i;
    WORD lim;
    if (!mlog_enabled())
        return;
    n = wsprintf(b, " d=%04X:%04X", FP_SEG(data), FP_OFF(data));
    if (!(flags & MF_NOTEXT) && data && !GP_BAD(data)) {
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

/** An item. */
typedef struct MITEM {          /* 1Ah bytes, as 3.1's ITEM (Schulman ch. 6) */
    UINT   flags;               /* MF_* */
    UINT   id;                  /* or the popup's HMENU */
    WORD   text;                /* string-heap handle, or an HBITMAP with MF_BITMAP */
    RECT   rc;                  /* where it was last laid out (menu coordinates) */
    WORD   hbmCheck, hbmUncheck;
    WORD   unused[4];           /* (to 3.1's size: as many items fit in 64K) */
} MITEM;
typedef MITEM __far *LPMITEM;

/** A menu. */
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

/** @brief A menu, by its handle. @return NULL if h is none */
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

/** @brief A menu's item, by its place. */
static LPMITEM item_at(LPMENU m, UINT i)
{
    return (LPMITEM)MK_FP(msel, m->items + i * sizeof(MITEM));
}

/** @brief Whether m is a menu that has an item i. */
static BOOL has_item(LPMENU m, int i)
{
    return m && i >= 0 && (UINT)i < m->count;
}

/**
 * @brief Makes an empty menu. @param flags MENU_ flags @return it, 0 if the heap
 *        is full
 */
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

/** @brief USER.151. */
HMENU WINAPI CreateMenu(void)
{
    HMENU r = new_menu(0);
    mlog("%sCreateMenu -> %04X\r\n", MLOG_INDENT, r);
    return r;
}

/** @brief USER.415. */
HMENU WINAPI CreatePopupMenu(void)
{
    HMENU r = new_menu(MENU_POPUP);
    mlog("%sCreatePopupMenu -> %04X\r\n", MLOG_INDENT, r);
    return r;
}

/** @brief Frees an item's text. */
static void free_item(LPMITEM it)
{
    if (!(it->flags & MF_NOTEXT) && it->text)
        lh_free(ssel, it->text);
    it->text = 0;
}

/** @brief USER.152: the menu, its texts and its popups. */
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
        LPMENU sub = (it->flags & MF_POPUP) ? valid_menu((HMENU)it->id) : (LPMENU)0;
        /* (not a window's system menu: an MDI child's is in its frame's
           bar while the child is maximised, and the child frees it) */
        if (sub && !(sub->flags & MENU_SYSMENU))
            DestroyMenu((HMENU)it->id);         /* frees only: m stays good */
        free_item(it);
    }
    if (m->items)
        lh_free(msel, m->items);
    lh_free(msel, (WORD)h);
    return TRUE;
}

/** @brief USER.358. */
BOOL WINAPI IsMenu(HMENU h)
{
    return valid_menu(h) != 0;
}

/**
 * @brief Finds an item by command, or a popup by its handle, in the whole
 *        tree.
 *
 * Popups at most 16 deep: a menu inside itself recursed until the stack ran
 * out (USER audit, sweep; DestroyMenu already stops there).
 * @param h      the menu
 * @param what   the command, or the popup's handle
 * @param popups TRUE to look for a popup
 * @param owner  receives the menu that holds it
 * @param depth  how deep h is, 0 at the top
 * @return its place there, -1 if there is none
 */
static int find_cmd(HMENU h, UINT what, BOOL popups, HMENU *owner, int depth)
{
    LPMENU m = valid_menu(h);
    LPMITEM it;
    UINT i;
    int r;
    if (!m || depth > SEARCH_DEPTH)
        return -1;
    for (i = 0; i < m->count; i++) {
        it = item_at(m, i);
        if (it->id == what && !(it->flags & MF_POPUP) == !popups) {
            *owner = h;
            return i;
        }
        if (it->flags & MF_POPUP) {
            r = find_cmd((HMENU)it->id, what, popups, owner, depth + 1);
            if (r >= 0)
                return r;
        }
    }
    return -1;
}

/**
 * @brief Finds an item by position, or by command searching popups too.
 *
 * By command: a command item anywhere in the tree first, then a popup whose
 * handle is the value. w16's HMENUs are small menu-heap offsets (as 3.1's),
 * and one can equal a command: Program Manager, not the shell, renames File >
 * Exit Windows... (id 6Ch) to E&xit with ModifyMenu by command, and w16's
 * search found the File popup itself, handle 6Ch, first - the bar read "Exit".
 * @param h     the menu
 * @param what  the position or command
 * @param flags MF_BYPOSITION or not
 * @param owner receives the menu that holds it
 * @return its place there, -1 if there is none
 */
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
    r = find_cmd(h, what, FALSE, owner, 0);
    return r >= 0 ? r : find_cmd(h, what, TRUE, owner, 0);
}

/**
 * @brief Finds an item, for a look or a change of its flags: nothing may be
 *        allocated while it is held. Arguments as find_item's.
 * @return the item, NULL if there is none
 */
static LPMITEM find_it(HMENU h, UINT what, UINT flags)
{
    HMENU owner = 0;
    int i = find_item(h, what, flags, &owner);
    return i < 0 ? (LPMITEM)0 : item_at(valid_menu(owner), i);
}

/**
 * @brief Makes an item's text field: a string is copied into the string heap,
 *        a bitmap or owner-draw value stays.
 * @param flags the item's
 * @param data  its data
 * @param text  receives the field
 * @return FALSE if the string does not fit
 */
static BOOL item_text(UINT flags, LPCSTR data, WORD *text)
{
    *text = 0;
    if (flags & MF_NOTEXT)
        *text = LOWORD((DWORD)data);
    else if (!(flags & MF_SEPARATOR) && data)
        return (*text = str_dup(data)) != 0;
    return TRUE;
}

/** @brief Fills an item. @param text item_text's */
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
    if ((flags & MF_SEPARATOR) || (!data && !(flags & (MF_NOTEXT | MF_POPUP))))
        it->flags |= MF_SEPARATOR | MF_DISABLED;
}

/**
 * @brief Inserts an item.
 * @param h     the menu
 * @param pos   before which item: NONE, or one that isn't there, the end
 * @param flags MF_ flags, with MF_BYPOSITION or not
 * @param id    its command or popup
 * @param data  its text, bitmap or owner-draw value
 * @return FALSE if there is no room
 */
static BOOL insert_item(HMENU h, UINT pos, UINT flags, UINT id, LPCSTR data)
{
    LPMENU m = valid_menu(h);
    LPMITEM it;
    HMENU owner = h;
    int at = -1;                        /* the end */
    WORD blk, text;
    if (!m)
        return FALSE;
    if (pos != NONE) {
        at = find_item(h, pos, flags, &owner);
        if (at >= 0)
            m = valid_menu(owner);
    }
    if (at < 0)
        at = m->count;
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
        if (text && !(flags & MF_NOTEXT))
            lh_free(ssel, text);
        return FALSE;
    }
    m->items = blk;
    it = item_at(m, at);
    if ((UINT)at < m->count)
        fmemcpy(it + 1, it, (m->count - at) * sizeof(MITEM));
    m->count++;
    fmemset(it, 0, sizeof(MITEM));
    store_item(it, flags, id, data, text);
    return TRUE;
}

/** @brief USER.411. */
BOOL WINAPI AppendMenu(HMENU h, UINT flags, UINT id, LPCSTR data)
{
    BOOL r = insert_item(h, NONE, flags | MF_BYPOSITION, id, data);
    mlog("%sAppendMenu %04X f=%04X id=%04X -> %d", MLOG_INDENT, h, flags, id, r);
    mlog_data(flags, data);
    return r;
}

/** @brief USER.410. */
BOOL WINAPI InsertMenu(HMENU h, UINT pos, UINT flags, UINT id, LPCSTR data)
{
    BOOL r = insert_item(h, pos, flags, id, data);
    mlog("InsertMenu %04X pos=%04X f=%04X id=%04X -> %d", h, pos, flags, id, r);
    mlog_data(flags, data);
    return r;
}

/** @brief Takes an item out. @param destroy TRUE to destroy its popup too */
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
    m->count--;
    if ((UINT)i < m->count)
        fmemcpy(it, it + 1, (m->count - i) * sizeof(MITEM));
    return TRUE;
}

/** @brief USER.412. */
BOOL WINAPI RemoveMenu(HMENU h, UINT what, UINT flags)
{
    BOOL r = remove_item(h, what, flags, FALSE);
    mlog("RemoveMenu %04X %04X f=%04X -> %d\r\n", h, what, flags, r);
    return r;
}

/** @brief USER.413. */
BOOL WINAPI DeleteMenu(HMENU h, UINT what, UINT flags)
{
    BOOL r = remove_item(h, what, flags, TRUE);
    mlog("DeleteMenu %04X %04X f=%04X -> %d\r\n", h, what, flags, r);
    return r;
}

/** @brief USER.414. */
BOOL WINAPI ModifyMenu(HMENU h, UINT what, UINT flags, UINT id, LPCSTR data)
{
    LPMITEM it;
    UINT oflags, oid;
    WORD text;
    mlog("ModifyMenu %04X %04X f=%04X id=%04X", h, what, flags, id);
    mlog_data(flags, data);
    if (!find_it(h, what, flags) || !item_text(flags, data, &text)) {
        mlog("  -> 0\r\n");
        return FALSE;
    }
    it = find_it(h, what, flags);       /* again: the string may have moved things */
    oflags = it->flags;
    oid = it->id;
    free_item(it);
    store_item(it, flags, id, data, text);
    /* a popup replaced by something else is destroyed (3.1 SDK, ModifyMenu;
       it was left: USER audit, H15) */
    if ((oflags & MF_POPUP) && (!(flags & MF_POPUP) || id != oid))
        DestroyMenu((HMENU)oid);
    return TRUE;
}

/** @brief USER.153: the five above, by its flags. */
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

/** @brief USER.263. @return -1 if h is no menu */
int WINAPI GetMenuItemCount(HMENU h)
{
    LPMENU m = valid_menu(h);
    mlog("GetMenuItemCount %04X -> %d\r\n", h, m ? m->count : -1);
    return m ? m->count : -1;
}

/** @brief USER.264. @return the command; -1 for a popup or no such item */
UINT WINAPI GetMenuItemID(HMENU h, int pos)
{
    LPMENU m = valid_menu(h);
    LPMITEM it;
    UINT id;
    if (!has_item(m, pos))
        return NONE;
    it = item_at(m, pos);
    id = (it->flags & MF_POPUP) ? NONE : it->id;
    mlog("GetMenuItemID %04X %d -> %04X\r\n", h, pos, id);
    return id;
}

/** @brief USER.159. @return the popup; 0 if the item is none */
HMENU WINAPI GetSubMenu(HMENU h, int pos)
{
    LPMENU m = valid_menu(h);
    LPMITEM it;
    HMENU sub;
    if (!has_item(m, pos))
        return 0;
    it = item_at(m, pos);
    sub = (it->flags & MF_POPUP) ? (HMENU)it->id : 0;
    mlog("GetSubMenu %04X %d -> %04X\r\n", h, pos, sub);
    return sub;
}

/**
 * @brief USER.250. @return the item's flags; a popup's with its count of items in
 *        the high byte; -1 if there is no such item
 */
UINT WINAPI GetMenuState(HMENU h, UINT what, UINT flags)
{
    LPMITEM it = find_it(h, what, flags);
    UINT r;
    if (!it)
        r = NONE;
    else if (it->flags & MF_POPUP) {
        LPMENU sub = valid_menu((HMENU)it->id);
        r = ((sub ? sub->count : 0) << 8) | (it->flags & 0xFF);
    } else
        r = it->flags;
    mlog("GetMenuState %04X %04X f=%04X -> %04X\r\n", h, what, flags, r);
    return r;
}

/**
 * @brief USER.161. @return the length copied; 0 for a bad buffer (3.1, US27)
 */
int WINAPI GetMenuString(HMENU h, UINT what, LPSTR buf, int n, UINT flags)
{
    LPMITEM it = find_it(h, what, flags);
    int len;
    if (!it || n <= 0 || GP_BADP(buf))
        return 0;
    if ((it->flags & (MF_NOTEXT | MF_SEPARATOR)) || !it->text) {
        buf[0] = 0;
        return 0;
    }
    lstr_cpyn(buf, STEXT(it->text), n);
    len = lstr_len(buf);
    mlog("GetMenuString %04X %04X f=%04X n=%d -> %d", h, what, flags, n, len);
    mlog_data(0, buf);
    return len;
}

/**
 * @brief USER.154. @return the item's MF_CHECKED before; -1 if there is none
 */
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

/**
 * @brief USER.155. @return the item's MF_GRAYED and MF_DISABLED before; -1 if there
 *        is none
 */
BOOL WINAPI EnableMenuItem(HMENU h, UINT what, UINT flags)
{
    LPMITEM it = find_it(h, what, flags);
    UINT old;
    mlog("EnableMenuItem %04X %04X f=%04X%s\r\n", h, what, flags, (LPCSTR)(it ? "" : " (none)"));
    if (!it)
        return (BOOL)-1;
    old = it->flags & MF_OFF;
    it->flags = (it->flags & ~MF_OFF) | (flags & MF_OFF);
    return old;
}

/** @brief USER.162. */
BOOL WINAPI HiliteMenuItem(HWND hw, HMENU h, UINT what, UINT flags)
{
    LPMITEM it = find_it(h, what, flags);
    if (!it)
        return FALSE;
    it->flags = (it->flags & ~MF_HILITE) | (flags & MF_HILITE);
    DrawMenuBar(hw);
    return TRUE;
}

/**
 * @brief USER.418. @param un, ck the marks unchecked and checked, 0 for USER's
 */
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

/** @brief USER.417: OBM_CHECK's on VGA. */
DWORD WINAPI GetMenuCheckMarkDimensions(void)
{
    return MAKELONG(14, 14);    /* OBM_CHECK on VGA: 14x14 (display resource) */
}

/** @brief USER.157. @return 0 for a child window */
HMENU WINAPI GetMenu(HWND h)
{
    PWND w = valid_wnd(h);
    return w && !(w->style & WS_CHILD) ? (HMENU)w->hMenu : 0;
}

/** @brief USER.158. */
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

/**
 * @brief USER.160: the frame has changed.
 *
 * SetWindowPos(SWP_FRAMECHANGED), so that the menu bar's height is taken again
 * and the frame drawn (US46 on 3.1: WM_WINDOWPOSCHANGING 0037h, WM_NCCALCSIZE,
 * WM_NCPAINT, WM_WINDOWPOSCHANGED 1837h).
 */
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
/**
 * @brief Reads a word of a template.
 * @param p    where it is; moved past it
 * @param left the bytes left; so many fewer
 * @param v    receives it
 * @return FALSE if the template ends before it
 */
static BOOL read_word(const BYTE __far **p, DWORD *left, UINT *v)
{
    if (*left < 2)
        return FALSE;
    *v = *(const WORD __far *)*p;
    *p += 2;
    *left -= 2;
    return TRUE;
}

/**
 * @brief Loads a level of a template into a menu.
 * @param h    the menu
 * @param p    the level's first item
 * @param left the bytes left of the template's segment
 * @return what follows the level; NULL if the template runs past its segment
 *         or nests its popups deeper than LOAD_DEPTH (a made-up one nested
 *         them until the stack ran out; USER audit, H15)
 */
static const BYTE __far *load_items(HMENU h, const BYTE __far *p, DWORD *left)
{
    static int depth;
    UINT flags, id;
    LPCSTR text;
    do {
        id = 0;
        if (!read_word(&p, left, &flags) || (!(flags & MF_POPUP) && !read_word(&p, left, &id)))
            return NULL;
        text = (LPCSTR)p;
        while (*left && *p)
            p++, (*left)--;
        if (!*left)
            return NULL;
        p++, (*left)--;
        if (flags & MF_POPUP) {
            HMENU sub;
            if (depth >= LOAD_DEPTH)
                return NULL;
            sub = CreatePopupMenu();
            depth++;
            p = load_items(sub, p, left);
            depth--;
            if (!p) {
                DestroyMenu(sub);
                return NULL;
            }
            AppendMenu(h, flags & ~MF_END, (UINT)sub, text);
        } else if (!id && !*text && !(flags & ~MF_END))
            AppendMenu(h, MF_SEPARATOR, 0, NULL);
        else
            AppendMenu(h, flags & ~MF_END, id, text);
    } while (!(flags & MF_END));
    return p;
}

/** @brief Logs a template's first 1024 bytes. @param left its size at most */
static void mlog_template(const BYTE __far *p, DWORD left)
{
    char b[80];
    UINT i, j, n, size = left < 1024 ? (UINT)left : 1024;
    if (!mlog_enabled())
        return;
    mlog("LoadMenuIndirect %04X:%04X version %04X header %04X:", FP_SEG(p), FP_OFF(p),
         ((const WORD __far *)p)[0], ((const WORD __far *)p)[1]);
    for (i = 0; i < size; i += 16) {
        n = wsprintf(b, "\r\n ");
        for (j = i; j < i + 16 && j < size; j++)
            n += wsprintf(b + n, " %02X", p[j]);
        mlog_write(b);
    }
    mlog_write("\r\n");
}

/** @brief USER.220. @return the menu; 0 for a bad template (3.1, US27) */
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
    mlog_template(p, left);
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

/** @brief USER.150. @return the menu; 0 for a bad name (3.1, US27) */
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

/** @brief Makes a system menu. @param mdi TRUE for an MDI child's */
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
    AppendMenu(m, MF_SEPARATOR, 0, NULL);
    if (mdi)
        AppendMenu(m, MF_STRING, SC_NEXTWINDOW, "Nex&t\tCtrl+F6");
    else
        AppendMenu(m, MF_STRING, SC_TASKLIST, "S&witch To...\tCtrl+Esc");
    return m;
}

/** @brief Makes the shared system menu: user_init, after the menu heaps. */
void sysmenu_init(void)
{
    sysmenu_tpl = make_sysmenu(FALSE);
}

/** @brief Whether a window is an MDI child. */
static BOOL is_mdi_child(PWND w)
{
    PWND p = (w->style & WS_CHILD) ? valid_wnd(w->hwndParent) : (PWND)0;
    return p && ((PCLS)p->cls)->lpfnWndProc == (WNDPROC)MDIClientWndProc;
}

/** @brief The shared system menu for a window, made (again) if need be. */
static HMENU sysmenu_shared(PWND w)
{
    BOOL mdi = is_mdi_child(w);
    HMENU *tpl = mdi ? &sysmenu_mdi_tpl : &sysmenu_tpl;
    if (!valid_menu(*tpl))
        *tpl = make_sysmenu(mdi);
    return *tpl;
}

/**
 * @brief The system menu a window's menu loop shows: its own copy, or the shared
 *        one.
 */
static HMENU sysmenu_of(PWND w)
{
    return valid_menu((HMENU)w->hSysMenu) ? (HMENU)w->hSysMenu : sysmenu_shared(w);
}

/**
 * @brief Copies a menu: items, flags, texts (no popups: a system menu has none).
 * @param from  the menu
 * @param flags MENU_ flags of the copy
 */
static HMENU copy_menu(HMENU from, WORD flags)
{
    HMENU m = new_menu(flags);
    LPMENU f = valid_menu(from);
    char text[TEXT_MAX];
    UINT i, n;
    if (!m || !f)
        return m;
    n = f->count;
    for (i = 0; i < n; i++) {
        LPMITEM it = item_at(valid_menu(from), i);      /* again: AppendMenu allocates */
        UINT fl = it->flags & ~MF_HILITE, id = it->id;
        WORD t = it->text;
        if (fl & MF_SEPARATOR)
            AppendMenu(m, MF_SEPARATOR, 0, NULL);
        else if (fl & MF_NOTEXT)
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

/**
 * @brief USER.156. @param revert TRUE to destroy the window's copy @return the
 *        window's copy, 0 with revert
 */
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

/**
 * @brief Gives USER's heaps back when a task ends normally.
 *
 * Pietrek ch. 3, the signal procedure; US23 on 3.1: DGROUP and both menu heaps
 * back to their start-up sizes after a task ended, even one that did nothing; a
 * task that goes on keeps them grown. With more than 4096 bytes free in DGROUP,
 * DGROUP and the menu heaps shrink as far as they go.
 */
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

/** @brief Enables or grays a command. */
static void enable(HMENU m, UINT id, BOOL on)
{
    EnableMenuItem(m, id, on ? MF_ENABLED : MF_GRAYED);
}

/**
 * @brief Enables the system menu's items for the window's state, before
 *        WM_INITMENU (US4: a normal window's Restore is grayed; the others
 *        UNVERIFIED).
 */
static void sysmenu_states(PWND w, HMENU m)
{
    DWORD s = w->style;
    BOOL icon = (s & WS_MINIMIZE) != 0, zoomed = (s & WS_MAXIMIZE) != 0;
    enable(m, SC_RESTORE, icon || zoomed);
    enable(m, SC_MOVE, !zoomed);
    enable(m, SC_SIZE, (s & WS_THICKFRAME) && !icon && !zoomed);
    enable(m, SC_MINIMIZE, (s & WS_MINIMIZEBOX) && !icon);
    enable(m, SC_MAXIMIZE, (s & WS_MAXIMIZEBOX) && !zoomed);
}

/* ---- the menu bar ---- */
/** @brief Copies an item's text; empty if it has none. @param n buf's size */
static void text_of(LPMITEM it, char *buf, int n)
{
    if ((it->flags & (MF_NOTEXT | MF_SEPARATOR)) || !it->text)
        buf[0] = 0;
    else
        lstr_cpyn(buf, STEXT(it->text), n);
}

/** @brief The padding of a menu-bar item: a system-font character cell (8 on
 *         VGA, measured), which is the dialog base unit, not tmAveCharWidth. */
static int bar_pad(void)
{
    return LOWORD(GetDialogBaseUnits());
}

/** @brief A text's width in the DC's font. */
static int text_width(HDC hdc, LPCSTR s, int n)
{
    return n > 0 ? LOWORD(GetTextExtent(hdc, s, n)) : 0;
}

/** @brief A text's width without its mnemonics' ampersands: of each, the
 *         character after it counts. */
static int plain_width(HDC hdc, const char *s, int n)
{
    char out[TEXT_MAX];
    int i, k = 0;
    for (i = 0; i < n && k < (int)sizeof out; i++) {
        if (s[i] == '&' && ++i >= n)
            break;
        out[k++] = s[i];
    }
    return text_width(hdc, out, k);
}

/** @brief The width of an item's text up to its tab. */
static int item_text_width(HDC hdc, LPMITEM it)
{
    char buf[TEXT_MAX];
    int n;
    text_of(it, buf, sizeof buf);
    for (n = 0; buf[n] && buf[n] != '\t'; n++)
        if (buf[n] == '&' && buf[n + 1])
            n++;                        /* ("&" and a tab: past it) */
    return plain_width(hdc, buf, n);
}

/**
 * @brief The bitmap of an MF_BITMAP item.
 *
 * A number for a bitmap, 0 to 3, is USER's own buttons (US58 on 3.1 and WfW
 * 3.11: a window's system-menu box, an MDI child's, the restore and the
 * minimise button).
 * @param v    the item's bitmap
 * @param half receives OBM_CLOSE's half for a system-menu box (0 a window's, 1
 *             an MDI child's), else -1
 */
static HBITMAP item_bitmap(WORD v, int *half)
{
    static const BYTE own[4] = { FB_CLOSE, FB_CLOSE, FB_RESTORE, FB_REDUCE };
    HBITMAP b = v < 4 ? frame_bitmap(own[v]) : (HBITMAP)v;
    *half = b != frame_bitmap(FB_CLOSE) ? -1 : v != 0;
    return b;
}

/**
 * @brief The width of a bar's bitmap item.
 *
 * OBM_CLOSE in a bar is a maximised MDI child's system-menu box: the bitmap's
 * right half and a black line, as in the child's caption (US18: 19 x 18 in
 * Program Manager's bar on 3.1).
 * @param v the item's bitmap
 */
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

/** @brief A menu's handle (for hwndItem). */
static HMENU menu_of(LPMENU m)
{
    return (HMENU)FP_OFF(m);
}
/** An owner-drawn item's 32 bits. */
#define ITEMDATA(it) MAKELONG((it)->text, (it)->unused[0])

/**
 * @brief Measures an owner-drawn item, once while it stays as it is (3.1,
 *        US54: one WM_MEASUREITEM for each item of a popup tracked and of a
 *        bar shown).
 *
 * The size is kept in the item: unused[1], [2] the size, [3] 1 once measured;
 * store_item clears it.
 * @param m    the item's menu
 * @param i    its place there
 * @param w, h receive its size
 * @return the menu again: the owner may change it, and the heap move, while it
 *         answers; 0 if the item is no more
 */
static LPMENU od_measure(LPMENU m, UINT i, int *w, int *h)
{
    MEASUREITEMSTRUCT mis;
    HMENU hm = menu_of(m);
    LPMITEM it = item_at(m, i);
    if (it->unused[3]) {
        *w = it->unused[1];
        *h = it->unused[2];
        return m;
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
    m = valid_menu(hm);
    if (!has_item(m, i))
        return 0;
    it = item_at(m, i);
    if (it->flags & MF_OWNERDRAW) {
        it->unused[1] = *w;
        it->unused[2] = *h;
        it->unused[3] = 1;
    }
    return m;
}

/** @brief Has the owner draw an item. @param hm its menu @param r where
 *         @param hil whether it is highlighted */
static void od_draw(HDC hdc, HMENU hm, LPMITEM it, const RECT *r, BOOL hil)
{
    DRAWITEMSTRUCT dis;
    if (!od_owner || !valid_wnd(od_owner))
        return;
    dis.CtlType = ODT_MENU;
    dis.CtlID = 0;
    dis.itemID = it->id;
    dis.itemAction = od_select ? ODA_SELECT : ODA_DRAWENTIRE;
    dis.itemState = hil ? ODS_SELECTED : 0;
    if (it->flags & MF_GRAYED)
        dis.itemState |= ODS_GRAYED;
    if (it->flags & MF_DISABLED)
        dis.itemState |= ODS_DISABLED;
    if (it->flags & MF_CHECKED)
        dis.itemState |= ODS_CHECKED;
    dis.hwndItem = (HWND)hm;
    dis.hDC = hdc;
    dis.rcItem = *r;
    dis.itemData = ITEMDATA(it);
    send_message(od_owner, WM_DRAWITEM, 0, (LPARAM)(DRAWITEMSTRUCT __far *)&dis);
}

/** @brief Whether a bar's item starts its right-justified group with an 08h
 *         (layout_bar). */
static BOOL starts_right(LPMITEM it)
{
    return !(it->flags & (MF_NOTEXT | MF_SEPARATOR)) && it->text && *STEXT(it->text) == '\b';
}

/**
 * @brief The width of a bar's item.
 *
 * The text's width plus a system-font cell (8 pixels) on each side (US5: File,
 * Options, Window, Help with texts of 24, 50, 52, 30 pixels start 0, 40, 106,
 * 174 pixels into the bar).
 * @param hdc   the DC, with the bar's font
 * @param pad   the cell's width
 * @param align the window's class has CS_BYTEALIGNCLIENT
 */
static int bar_item_width(HDC hdc, LPMITEM it, int pad, BOOL align)
{
    int w;
    if (it->flags & MF_BITMAP)
        /* its own width, no margins (US18: a maximised MDI child's
           system-menu bitmap, 19 wide, then File at 19; UNVERIFIED for a
           bitmap taller than the bar) */
        w = bitmap_width(it->text);
    else if (it->flags & MF_OWNERDRAW)
        /* its width with the margins of a text (3.1, US54: 50 wide, 20 high,
           at 44,23-110,43 of the window) */
        w = it->rc.left + 2 * pad;
    else {
        w = item_text_width(hdc, it) + 2 * pad;
        /* CS_BYTEALIGNCLIENT: the width to the nearest 8 pixels (Program
           Manager on 3.1, its items highlighted: File 40, Options 64, Window
           72, Help 48 for texts of 24, 50, 52, 30; the same widths after a
           maximised group's 19-pixel bitmap, File then at 19: the widths are
           rounded, not the places) */
        if (align)
            w = (w + 4) / 8 * 8;
    }
    /* a text that starts with 08h: its width (the 08h counted as a character)
       plus one cell, not two, its text still a cell in (US38: "\bFour" 41
       wide, "Four" at 8) */
    return starts_right(it) ? w - pad : w;
}

/**
 * @brief Lays out a window's menu bar.
 * @param w     the window: with CS_BYTEALIGNCLIENT its items' widths are
 *              rounded (probe US5; Program Manager's frame class has it)
 * @param width the bar's width
 * @return the menu, its cy the height without the line under it; 0 if there is
 *         none (its owner may change it when it measures its items)
 */
static LPMENU layout_bar(PWND w, int width)
{
    BOOL align = (((PCLS)w->cls)->style & CS_BYTEALIGNCLIENT) != 0;
    LPMENU m = valid_menu((HMENU)w->hMenu);
    int x = 0, y = 0, h = sysmet[SM_CYMENU], pad = bar_pad(), cx, cy, shift;
    UINT i, right;
    LPMITEM it;
    HFONT old;
    od_owner = HW(w);
    /* owner-drawn items measured first: the bar's rows as high as the
       highest (3.1, US54: an item 20 high in a bar of 18), the width kept
       in the item's rectangle meanwhile */
    for (i = 0; m && i < m->count; i++)
        if (item_at(m, i)->flags & MF_OWNERDRAW) {
            m = od_measure(m, i, &cx, &cy);
            if (!m)
                break;
            item_at(m, i)->rc.left = cx;
            if (cy > h)
                h = cy;
        }
    if (!m)
        return 0;
    old = SelectObject(hdcScreen, GetStockObject(SYSTEM_FONT));
    right = m->count;
    for (i = 0, it = item_at(m, 0); i < m->count; i++, it++) {
        cx = bar_item_width(hdcScreen, it, pad, align);
        if (right == m->count && ((it->flags & MF_HELP) || starts_right(it)))
            right = i;
        if (x + cx > width && x > 0) {
            /* a further row one pixel more down (3.1: File Manager made
               narrow, its bar on two rows, the second's text 19 pixels
               below the first's, the bar 37 high) */
            x = 0;
            y += h + sysmet[SM_CYBORDER];
        }
        SetRect(&it->rc, x, y, x + cx, y + h);
        x += cx;
    }
    SelectObject(hdcScreen, old);
    /* MF_HELP or an 08h: that item and the ones after it at the right end of
       their row (US18: a maximised MDI child's restore button, the bar's last
       19 pixels; US38) */
    shift = width - x;
    if (shift > 0)
        for (i = right; i < m->count; i++) {
            it = item_at(m, i);
            if (it->rc.top == y)
                OffsetRect(&it->rc, shift, 0);
        }
    m->cx = width;
    m->cy = y + h;
    return m;
}

/** @brief The height of a window's menu bar, the line under it included; 0
 *         without a menu. */
int menu_bar_height(PWND w, int width)
{
    LPMENU m = layout_bar(w, width);
    return m ? m->cy + sysmet[SM_CYBORDER] : 0;
}

/**
 * @brief Draws the text before the 08h or tab with its mnemonic: "&&" an
 *        ampersand, and only the last single '&' underlines the character
 *        after it, which may be the 08h or tab that ends the part (US38:
 *        "Ite&m&\bCtrl" on 3.1 is "Item" with a 4-pixel line after it, not
 *        under the m; "&\tX" a 4-pixel line alone).
 * @param x, y where
 * @param s    the text; the character after the part is looked at
 * @param n    the part's length
 */
static void prefix_out(HDC hdc, int x, int y, const char *s, int n)
{
    int under = -1, ulx = 0, i = 0, start;
    HPEN pen, old;
    TEXTMETRIC tm;
    GetTextMetrics(hdc, &tm);
    while (i < n) {
        if (s[i] == '&') {
            if (i + 1 < n && s[i + 1] == '&')
                i++;                    /* "&&": the second one drawn */
            else {
                i++;
                if (s[i]) {
                    ulx = x;
                    under = i;
                }
                if (i >= n)
                    break;
            }
        }
        /* up to the next '&'; the character after one goes with it */
        for (start = i++; i < n && s[i] != '&'; i++)
            ;
        TextOut(hdc, x, y, s + start, i - start);
        x += text_width(hdc, s + start, i - start) - tm.tmOverhang;
    }
    if (under < 0)
        return;
    pen = CreatePen(PS_SOLID, 1, GetTextColor(hdc));
    old = SelectObject(hdc, pen);
    MoveTo(hdc, ulx, y + tm.tmAscent + 1);
    LineTo(hdc, ulx + text_width(hdc, s + under, 1), y + tm.tmAscent + 1);
    SelectObject(hdc, old);
    DeleteObject(pen);
}

/** @brief Draws a part of a text as it is, on one line. */
static void part_out(HDC hdc, int x, int y, const char *s, int n)
{
    RECT r;
    SetRect(&r, x, y, 0x7FFF, y + cySysChar);
    DrawText(hdc, s, n, &r, DT_SINGLELINE | DT_NOCLIP | DT_NOPREFIX);
}

/**
 * @brief Draws an item's text in its parts (US38, Windows 3.1).
 *
 * The text up to its first
 * 08h, or without one up to its first '\t', drawn at the item's left with
 * its mnemonic; in a popup, the text after that 08h up to the first '\t'
 * (none if the tab comes before it) right-aligned at the end of the
 * widest item's text (rightx); the text after the first '\t' left-aligned
 * at the popup's tab column (tabx). Neither of the last two takes '&' as a
 * mnemonic: they are drawn as they are, though the right-aligned part is
 * placed by its width without its ampersands ("Two\b&Amp": "&Amp" drawn
 * ending 9 pixels past the column). A further '\t' or 08h is drawn as a
 * character (the font's box). An 08h first in a popup's item: nothing of
 * the text before the tab is drawn. In a bar, an 08h first is skipped
 * (the item starts the bar's right-justified group, layout_bar), the
 * right-aligned part is never drawn, and the text after a tab is drawn at
 * x tabx of the window (8 on VGA, over the first item's text; UNVERIFIED
 * for a window whose frame is not 4 pixels wide). Microsoft Visual C++
 * 1.52's IDE puts 08h before its File menu's accelerators and '\t' in
 * its other menus.
 * @param x, y   where the item's text starts
 * @param rightx where the right-aligned part ends (a popup's)
 * @param tabx   where the text after the tab starts
 * @param bar    TRUE in a menu bar
 */
static void draw_item_text(HDC hdc, LPMITEM it, int x, int y, int rightx, int tabx, BOOL bar)
{
    char buf[TEXT_MAX], *t = buf;
    int len, bs = -1, tab = -1, i, n, mode;
    text_of(it, buf, sizeof buf);
    if (bar && *t == '\b')
        t++;
    len = lstr_len(t);
    for (i = len; i-- > 0; ) {
        if (t[i] == '\b')
            bs = i;
        if (t[i] == '\t')
            tab = i;
    }
    prefix_out(hdc, x, y, t, bs >= 0 ? bs : tab >= 0 ? tab : len);
    if (!bar && bs > 0) {
        n = (tab >= 0 ? tab : len) - bs - 1;
        if (n > 0)
            part_out(hdc, rightx - plain_width(hdc, t + bs + 1, n), y, t + bs + 1, n);
    }
    if (tab < 0 || tab + 1 == len)
        return;
    if (!bar) {
        part_out(hdc, tabx, y, t + tab + 1, -1);
        return;
    }
    /* in a bar on an opaque background, over what is there (US38:
       "Th&ree\tY" a Y in a white cell over the first item's O) */
    mode = SetBkMode(hdc, OPAQUE);
    part_out(hdc, tabx, y, t + tab + 1, -1);
    SetBkMode(hdc, mode);
}

/** @brief Fills a rectangle with one of USER's colours. */
static void fill(HDC hdc, int x, int y, int cx, int cy, int color)
{
    HBRUSH old = SelectObject(hdc, sysbrush[color]);
    PatBlt(hdc, x, y, cx, cy, PATCOPY);
    SelectObject(hdc, old);
}

/** @brief The colour of an item's text. */
static COLORREF item_ink(LPMITEM it, BOOL hil)
{
    return syscolor[(it->flags & MF_GRAYED) ? COLOR_GRAYTEXT :
                    hil ? COLOR_HIGHLIGHTTEXT : COLOR_MENUTEXT];
}

/**
 * @brief Draws a bitmap of a menu bar, inverted when selected; the restore
 *        button of a maximised MDI child is drawn pushed instead
 *        (OBM_RESTORED) (US18: Windows 3.1's Program Manager, its bar's items
 *        chosen in turn from the keyboard).
 */
static void draw_bar_bitmap(HDC hdc, LPMITEM it, const RECT *r, BOOL hil)
{
    int half, cx, sx = 0;
    HBITMAP b = item_bitmap(it->text, &half), old;
    HBITMAP pushed = b == frame_bitmap(FB_RESTORE) ? frame_bitmap(FB_RESTORED) :
                     b == frame_bitmap(FB_REDUCE) ? frame_bitmap(FB_REDUCED) : 0;
    BITMAP bm;
    FillRect(hdc, r, sysbrush[COLOR_MENU]);
    if (hil && pushed)
        b = pushed;
    if (b && GetObject(b, sizeof bm, (LPSTR)&bm)) {
        cx = bm.bmWidth;
        if (half >= 0) {
            cx = sysmet[SM_CXSIZE];
            sx = half ? cx : 0;
            cx += !half;                /* (no line after a window's: US58) */
        }
        old = SelectObject(hdcMem, b);
        BitBlt(hdc, r->left, r->top, cx, bm.bmHeight, hdcMem, sx, 0, SRCCOPY);
        SelectObject(hdcMem, old);
        if (half > 0)
            fill(hdc, r->left + cx, r->top, 1, r->bottom - r->top, COLOR_WINDOWFRAME);
    }
    if (hil && !pushed)
        InvertRect(hdc, r);
}

/**
 * @brief Draws an item of a menu bar.
 * @param hdc    the window's DC, with the bar's font
 * @param ox, oy the bar's place
 */
static void draw_bar_item(HDC hdc, LPMENU m, LPMITEM it, int ox, int oy)
{
    BOOL hil = (it->flags & MF_HILITE) != 0;
    int back = hil ? COLOR_HIGHLIGHT : COLOR_MENU, pad;
    RECT r = it->rc;
    COLORREF bk;
    OffsetRect(&r, ox, oy);
    if (it->flags & MF_OWNERDRAW) {
        od_draw(hdc, menu_of(m), it, &r, hil);
        return;
    }
    if (it->flags & MF_BITMAP) {
        draw_bar_bitmap(hdc, it, &r, hil);
        return;
    }
    pad = bar_pad();
    FillRect(hdc, &r, sysbrush[back]);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, item_ink(it, hil));
    bk = SetBkColor(hdc, syscolor[back]);
    draw_item_text(hdc, it, r.left + pad, r.top, 0, pad, TRUE);
    SetBkColor(hdc, bk);
}

/**
 * @brief Draws a window's menu bar and the black line under it.
 * @param hdc   the window's DC
 * @param w     the window
 * @param x, y  the bar's place
 * @param width its width
 */
void menu_draw_bar(HDC hdc, PWND w, int x, int y, int width)
{
    LPMENU m = layout_bar(w, width);
    HFONT old;
    UINT i;
    if (!m)
        return;
    m->hwnd = HW(w);
    old = SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    fill(hdc, x, y, width, m->cy, COLOR_MENU);
    for (i = 0; i < m->count; i++)
        draw_bar_item(hdc, m, item_at(m, i), x, y);
    fill(hdc, x, y + m->cy, width, sysmet[SM_CYBORDER], COLOR_WINDOWFRAME);
    SelectObject(hdc, old);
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
#define POP_SUB     16          /* what a submenu's arrow adds to its item */
#define POP_OWNER   16          /* and the popup to an owner-drawn one */
/** OBM_CHECK's size on VGA, and an arrow's: ARROW wide, twice less one high. */
#define CHECK_SIZE  14
#define ARROW       5
/** The raster operations of draw_grayed. */
#define ROP_DPO     0x00FA0089L
#define ROP_PSDPXAX 0x00B8074AL

/**
 * @brief Lays out a popup menu.
 * @param hm the menu
 * @return it, its cx and cy the window's size without the shadow; 0 if it is
 *         none (its owner may change it when it measures its items)
 */
static LPMENU layout_popup(HMENU hm)
{
    LPMENU m = valid_menu(hm);
    int y = 1, text = 0, tabs = 0, owner = 0, w, h, i;
    char buf[TEXT_MAX], *tab;
    HFONT old;
    LPMITEM it;
    if (!m)
        return 0;
    old = SelectObject(hdcScreen, GetStockObject(SYSTEM_FONT));
    for (i = 0; has_item(m, i); i++) {
        it = item_at(m, i);
        h = (it->flags & MF_SEPARATOR) ? cySysChar / 2 - 1 : sysmet[SM_CYMENU];
        if (it->flags & MF_OWNERDRAW) {
            /* the popup 16 wider than it, no text margins (3.1, US54:
               50 wide, the items 1-65 of a popup 66 wide) */
            m = od_measure(m, i, &w, &h);
            if (!m)
                break;
            it = item_at(m, i);
            owner = max(owner, w + POP_OWNER);
        } else {
            /* a submenu's item counts 16 more for its arrow (US53 on 3.1:
               "Sub" alone, 25 wide, a popup 16 wider than for a plain
               item; with "Two" (26), 15; "Long submenu name" (136) with
               "Xx", 16; US51's, 4 wider than its widest plain "Three") */
            w = item_text_width(hdcScreen, it) + ((it->flags & MF_POPUP) ? POP_SUB : 0);
            text = max(text, w);
            text_of(it, buf, sizeof buf);
            for (tab = buf; *tab && *tab != '\t'; tab++)
                ;
            if (*tab) {
                w = text_width(hdcScreen, tab + 1, lstr_len(tab + 1));
                tabs = max(tabs, w);
            }
        }
        SetRect(&it->rc, 1, y, 1, y + h);
        y += h;
    }
    SelectObject(hdcScreen, old);
    if (!m)
        return 0;
    w = POP_LEFT + text + (tabs ? POP_GAP + tabs : 0) + POP_RIGHT + 2;
    m->cx = max(w, owner);
    m->cy = y + 1;
    m->tabx = POP_LEFT + text + POP_GAP;
    for (i = 0; has_item(m, i); i++)
        item_at(m, i)->rc.right = m->cx - 1;
    return m;
}

static HBITMAP bmCheck;

/**
 * @brief Draws an item's check mark, centred in the item's height at its left:
 *        SetMenuItemBitmaps' for the item's state, else OBM_CHECK when checked
 *        (3.1 SDK).
 */
static void draw_check(HDC hdc, LPMITEM it, const RECT *r, BOOL hil)
{
    BOOL checked = (it->flags & MF_CHECKED) != 0;
    HBITMAP b = (HBITMAP)(checked ? it->hbmCheck : it->hbmUncheck), old;
    COLORREF tc, bc;
    BITMAP bm;
    if (!b && checked) {
        if (!bmCheck)
            bmCheck = LoadBitmap(0, MAKEINTRESOURCE(OBM_CHECK));
        b = bmCheck;
    }
    if (!b || !GetObject(b, sizeof bm, (LPSTR)&bm))
        return;
    if (b == bmCheck)
        bm.bmWidth = bm.bmHeight = CHECK_SIZE;
    old = SelectObject(hdcMem, b);
    tc = SetTextColor(hdc, syscolor[hil ? COLOR_HIGHLIGHTTEXT : COLOR_MENUTEXT]);
    bc = SetBkColor(hdc, syscolor[hil ? COLOR_HIGHLIGHT : COLOR_MENU]);
    BitBlt(hdc, r->left, r->top + (r->bottom - r->top - bm.bmHeight) / 2, bm.bmWidth, bm.bmHeight,
           hdcMem, 0, 0, SRCCOPY);
    SetTextColor(hdc, tc);
    SetBkColor(hdc, bc);
    SelectObject(hdcMem, old);
}

/**
 * @brief Draws the text of a grayed item under the highlight: in the highlight
 *        text colour through GrayString's checkerboard (US4: the system menu's
 *        Restore).
 *
 * The checkerboard starts at the item's corner, not the screen's: Windows
 * Write's grayed Undo under the highlight, its item at 49,42 on screen, had
 * the other phase than w16 gave it from the screen; the system menu's Restore
 * (US4) sat at an even place. UNVERIFIED: its shortcut (Ctrl+Z) was one pixel
 * further right on 3.1 than in the item's other states.
 */
static void draw_grayed(HDC hdc, LPMENU m, LPMITEM it, const RECT *r)
{
    int cx = r->right - r->left, cy = r->bottom - r->top;
    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bm = CreateBitmap(cx, cy, 1, 1, NULL), oldbm = SelectObject(mem, bm);
    HFONT oldfont = SelectObject(mem, GetStockObject(SYSTEM_FONT));
    COLORREF tc, bc;
    HBRUSH old;
    /* the text black in a white bitmap, every other pixel white again */
    PatBlt(mem, 0, 0, cx, cy, WHITENESS);
    SetBkMode(mem, TRANSPARENT);
    SetTextColor(mem, RGB(0, 0, 0));
    draw_item_text(mem, it, POP_LEFT, 0, m->tabx - POP_GAP, m->tabx, FALSE);
    UnrealizeObject(hbrGray);
    SetBrushOrg(mem, 0, 0);
    old = SelectObject(mem, hbrGray);
    PatBlt(mem, 0, 0, cx, cy, ROP_DPO);
    SelectObject(mem, old);
    /* where it is black, the brush */
    tc = SetTextColor(hdc, RGB(0, 0, 0));
    bc = SetBkColor(hdc, RGB(255, 255, 255));
    old = SelectObject(hdc, sysbrush[COLOR_HIGHLIGHTTEXT]);
    BitBlt(hdc, r->left, r->top, cx, cy, mem, 0, 0, ROP_PSDPXAX);
    SelectObject(hdc, old);
    SetTextColor(hdc, tc);
    SetBkColor(hdc, bc);
    SelectObject(mem, oldfont);
    SelectObject(mem, oldbm);
    DeleteObject(bm);
    DeleteDC(mem);
}

/**
 * @brief Draws a submenu's arrow: a triangle 5 wide and 9 high pointing right,
 *        its tip 4 pixels in from the frame, centred on the item's height, in
 *        the text's colour.
 *
 * Its item counts 16 more in the width (layout_popup, US53); the open submenu
 * covers it (open_sub). UNVERIFIED grayed.
 */
static void draw_arrow(HDC hdc, const RECT *r)
{
    HBRUSH b = CreateSolidBrush(GetTextColor(hdc)), old = SelectObject(hdc, b);
    int k, cy = 2 * ARROW - 1, top = r->top + (r->bottom - r->top - cy) / 2;
    for (k = 0; k < ARROW; k++)
        PatBlt(hdc, r->right - 7 + k, top + k, 1, cy - 2 * k, PATCOPY);
    SelectObject(hdc, old);
    DeleteObject(b);
}

/** @brief Draws an item of a popup. @param hdc its window's DC, with the
 *         menu's font @param hil whether it is highlighted */
static void draw_popup_item(HDC hdc, LPMENU m, LPMITEM it, BOOL hil)
{
    RECT r = it->rc;
    if (it->flags & MF_SEPARATOR) {
        FillRect(hdc, &r, sysbrush[COLOR_MENU]);
        fill(hdc, r.left, (r.top + r.bottom) / 2, r.right - r.left, 1, COLOR_MENUTEXT);
        return;
    }
    if (it->flags & MF_OWNERDRAW) {
        od_draw(hdc, menu_of(m), it, &r, hil);
        return;
    }
    FillRect(hdc, &r, sysbrush[hil ? COLOR_HIGHLIGHT : COLOR_MENU]);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, item_ink(it, hil));
    draw_check(hdc, it, &r, hil);
    if (hil && (it->flags & MF_GRAYED)) {
        draw_grayed(hdc, m, it, &r);
        return;
    }
    draw_item_text(hdc, it, r.left + POP_LEFT, r.top, r.left + m->tabx - POP_GAP,
                   r.left + m->tabx, FALSE);
    if (it->flags & MF_POPUP)
        draw_arrow(hdc, &r);
}

/** @brief A popup window's area without its shadow. */
static void popup_rect(HWND h, RECT *r)
{
    GetClientRect(h, r);
    r->right--;
    r->bottom--;
}

/** @brief WM_PAINT of a popup's window. */
static void popup_paint(HWND h)
{
    LPMENU m = valid_menu((HMENU)GetWindowWord(h, 0));
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(h, &ps);
    HFONT old;
    LPMITEM it;
    RECT r;
    UINT i;
    if (m) {
        old = SelectObject(hdc, GetStockObject(SYSTEM_FONT));
        popup_rect(h, &r);
        /* the shadow, its corner pixels left as they were */
        fill(hdc, r.right, 1, 1, r.bottom, COLOR_BTNFACE);
        fill(hdc, 1, r.bottom, r.right, 1, COLOR_BTNFACE);
        FrameRect(hdc, &r, sysbrush[COLOR_WINDOWFRAME]);
        for (i = 0; i < m->count; i++) {
            it = item_at(m, i);
            draw_popup_item(hdc, m, it, (it->flags & MF_HILITE) != 0);
        }
        SelectObject(hdc, old);
    }
    EndPaint(h, &ps);
}

/** @brief The window procedure of popup menus (class #32768). */
LRESULT WINAPI __loadds MenuWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    RECT r;
    switch (msg) {
    case WM_PAINT:
        popup_paint(h);
        return 0;
    case WM_ERASEBKGND:
        popup_rect(h, &r);
        FillRect((HDC)wp, &r, sysbrush[COLOR_MENU]);
        return 1;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    }
    return DefWindowProc(h, msg, wp, lp);
}

/* ---- the menu loop ---- */

/** An open popup. */
typedef struct LEVEL {
    HMENU menu;
    HWND  hwnd;
    int   sel;                  /* its selected item, -1 none */
} LEVEL;

/** A menu loop. */
typedef struct MLOOP {
    HWND   owner;               /* the window whose menu it is */
    HMENU  bar;                 /* its menu bar (or 0 for TrackPopupMenu) */
    BOOL   sysmenu;             /* the bar is the system menu */
    int    barsel;              /* selected bar item, -1 none */
    LEVEL  in;                  /* the innermost open popup, menu 0 none */
    LEVEL  up[8];               /* cascading submenus: the levels under it,
                                   outermost first */
    int    nup;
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
    BOOL   mouse;               /* the selection made with the mouse:
                                   WM_MENUSELECT's MF_MOUSESELECT (8000h;
                                   US51 on 3.1, every mouse selection) */
    BOOL   track;               /* TrackPopupMenu's: a release outside it
                                   ends it too, but within keep (US62) */
    RECT   keep;                /* its rectangle (screen; empty: none) */
    BOOL   told;                /* the owner was told that it begins */
} MLOOP;

/** The loop that runs, for WM_CANCELMODE. */
static MLOOP __far *running;
/** A menu loop on a window's bar begins and ends (no names in 3.1's SDK). */
#define WM_LOOPBEGINS 0x0211
#define WM_LOOPENDS   0x0212

/** WM_MENUSELECT's flags as the menu closes. */
#define SEL_CLOSED   0xFFFF
/** lParam's bit of a key that was down already. */
#define LP_REPEAT    0x40000000L

/* ---- what is selected ---- */

/** @brief Tells the owner that an item is selected (WM_MENUSELECT). @param h
 *         the menu it is in @param i its place there */
static void tell(MLOOP *l, HMENU h, int i)
{
    LPMENU m = valid_menu(h);
    LPMITEM it;
    if (l->quiet || !has_item(m, i))
        return;
    it = item_at(m, i);
    send_message(l->owner, WM_MENUSELECT, it->id,
                 MAKELONG(it->flags | (l->mouse ? MF_MOUSESELECT : 0) | (l->sysmenu ? MF_SYSMENU : 0), h));
}

/** @brief Tells the owner what is selected again once a popup has closed: the
 *         item it belonged to (3.1, W32MG: Escape; UNVERIFIED for Left). */
static void tell_selected(MLOOP *l)
{
    if (l->in.menu)
        tell(l, l->in.menu, l->in.sel);
    else
        tell(l, l->bar, l->barsel);
}

/** @brief Inverts the owner's system-menu box, or puts it back. */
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

/**
 * @brief Shows whether the system menu is the selected part of the bar, with
 *        its popup open or not (3.1: Program Manager's bar, Right from its
 *        last item: the box inverted, no popup).
 */
static void set_sysinv(MLOOP *l, BOOL on)
{
    if (on != l->sysinv) {
        invert_sysbox(l);
        l->sysinv = on;
    }
}

/** @brief Selects an item of the innermost popup. @param sel it, -1 for none */
static void select_popup_item(MLOOP *l, int sel)
{
    LPMENU m = valid_menu(l->in.menu);
    HDC hdc;
    HFONT old;
    if (!m || sel == l->in.sel)
        return;
    hdc = GetDC(l->in.hwnd);
    old = SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    od_select = TRUE;
    if (has_item(m, l->in.sel)) {
        item_at(m, l->in.sel)->flags &= ~MF_HILITE;
        draw_popup_item(hdc, m, item_at(m, l->in.sel), FALSE);
    }
    l->in.sel = sel;
    if (has_item(m, sel)) {
        item_at(m, sel)->flags |= MF_HILITE;
        draw_popup_item(hdc, m, item_at(m, sel), TRUE);
        tell(l, l->in.menu, sel);
    }
    od_select = FALSE;
    SelectObject(hdc, old);
    ReleaseDC(l->in.hwnd, hdc);
}

/** @brief The next item that is no separator. @param i from which, -1 the bar's
 *         or popup's end @param dir 1 or -1 @return -1 if there is none */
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

/** @brief Chooses an item, if it can be: the loop ends. */
static void choose(MLOOP *l, HMENU h, int i)
{
    LPMENU m = valid_menu(h);
    LPMITEM it;
    if (!has_item(m, i))
        return;
    it = item_at(m, i);
    if (it->flags & (MF_OFF | MF_SEPARATOR | MF_POPUP))
        return;
    l->result = it->id;
    l->resultsys = l->sysmenu;
    l->done = TRUE;
}

/* ---- popups opened and closed ---- */

/** @brief Makes the popup under the innermost one the innermost. */
static void pop_level(MLOOP *l)
{
    l->in = l->up[--l->nup];
}

/** @brief Closes the innermost popup. */
static void close_level(MLOOP *l)
{
    LPMENU m;
    UINT i;
    if (l->in.hwnd) {
        /* its item unselected first (3.1, US54: ODA_SELECT without
           ODS_SELECTED for the selected owner-drawn item as Esc closed it) */
        if (l->in.sel >= 0)
            select_popup_item(l, -1);
        DestroyWindow(l->in.hwnd);
    }
    m = valid_menu(l->in.menu);
    if (m)
        for (i = 0; i < m->count; i++)
            item_at(m, i)->flags &= ~MF_HILITE;
    l->in.menu = 0;
    l->in.hwnd = 0;
    l->in.sel = -1;
    if (l->nup)
        pop_level(l);
}

/** @brief Closes all popups. */
static void close_popup(MLOOP *l)
{
    while (l->nup)
        close_level(l);
    close_level(l);
}

/**
 * @brief The place of an icon's system menu (a click on it, Alt+Space or
 *        Alt+-): above the icon, its last line (the popup's shadow row) on the
 *        icon's top line; where there is no room above, below the icon's
 *        title.
 *
 * 3.1: Program Manager's icon at 21,408 had its menu at 22,266, one at 21,-18
 * at 22,44 under its two-line title; a group's icon at 168,308 in Program
 * Manager at 172,166. UNVERIFIED why the left edge is 1 pixel in on the
 * desktop and 4 for an MDI child.
 * @param o  the icon
 * @param cy the menu's height
 */
static void icon_menu_place(PWND o, int cy, int *x, int *y)
{
    HWND t;
    *x = o->rcWindow.left + sysmet[(o->style & WS_CHILD) ? SM_CXFRAME : SM_CXBORDER];
    *y = o->rcWindow.top - cy;
    if (*y < 0) {
        t = icon_title_of(HW(o));
        *y = t && (PW(t)->style & WS_VISIBLE) ? PW(t)->rcWindow.bottom : o->rcWindow.bottom;
    }
}

/**
 * @brief Opens a popup, the innermost now.
 * @param l     the menu loop; its level is empty
 * @param popup the menu
 * @param x, y  its place on the screen; moved to where it fits
 */
static void open_popup(MLOOP *l, HMENU popup, int x, int y)
{
    LPMENU m;
    if (!valid_menu(popup))
        return;
    if (!l->quiet)
        send_message(l->owner, WM_INITMENUPOPUP, (WPARAM)popup,
                     l->nup ? MAKELONG(l->up[l->nup - 1].sel, FALSE)
                            : MAKELONG(l->barsel, l->sysmenu));
    od_owner = l->owner;
    m = layout_popup(popup);            /* (the owner may have changed it) */
    if (!m)
        return;
    if (l->sysmenu && valid_wnd(l->owner) && (PW(l->owner)->style & WS_MINIMIZE))
        icon_menu_place(PW(l->owner), m->cy, &x, &y);
    if (x + m->cx > sysmet[SM_CXSCREEN])
        x = sysmet[SM_CXSCREEN] - m->cx;
    if (y + m->cy > sysmet[SM_CYSCREEN])
        y = sysmet[SM_CYSCREEN] - m->cy;
    l->in.menu = popup;
    l->in.sel = -1;
    l->in.hwnd = create_window(0, MENU_CLASS, NULL, WS_POPUP, x, y, m->cx + 1, m->cy + 1,
                               l->owner, 0, hInstUser, NULL);
    if (l->in.hwnd) {
        SetWindowWord(l->in.hwnd, 0, (WORD)popup);
        /* painted by its WM_PAINT, after what is already posted (3.1,
           US54: an owner-drawn popup closed by a posted Esc had no
           ODA_DRAWENTIRE) */
        set_window_pos(l->in.hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE |
                       SWP_SHOWWINDOW | SWP_NOACTIVATE);
    }
}

/**
 * @brief Opens the submenu of the innermost popup's selected item beside it.
 *
 * On its right, 8 pixels over the popup's right side, its arrow under the
 * submenu, its top at the item's (US51 on 3.1, boot-test case submenu: the
 * parent's right edge at 115, the submenu's left edge at 108); on its left
 * when the screen has no room on the right (UNVERIFIED there).
 * @return FALSE if the item has none that can be opened
 */
static BOOL open_sub(MLOOP *l)
{
    LPMENU m = valid_menu(l->in.menu), sm;
    LPMITEM it;
    HMENU sub;
    RECT r;
    int x, y;
    if (!has_item(m, l->in.sel) || !l->in.hwnd || l->nup >= (int)(sizeof l->up / sizeof l->up[0]))
        return FALSE;
    it = item_at(m, l->in.sel);
    if (!(it->flags & MF_POPUP) || (it->flags & MF_OFF))
        return FALSE;
    sub = (HMENU)it->id;
    r = PW(l->in.hwnd)->rcWindow;
    x = r.right - 1 - 8;
    y = r.top + it->rc.top - 1;
    od_owner = l->owner;
    sm = layout_popup(sub);
    if (!sm)
        return FALSE;
    if (x + sm->cx > sysmet[SM_CXSCREEN])
        x = r.left - sm->cx;
    l->up[l->nup++] = l->in;
    l->in.menu = 0;
    l->in.hwnd = 0;
    l->in.sel = -1;
    open_popup(l, sub, x, y);
    if (l->in.hwnd)
        return TRUE;
    pop_level(l);
    return FALSE;
}

/** @brief open_sub, the submenu's first item selected: from the keyboard. */
static BOOL enter_sub(MLOOP *l)
{
    if (!open_sub(l))
        return FALSE;
    select_popup_item(l, 0);
    return TRUE;
}

/* ---- the bar ---- */

/** @brief The place of a bar's item on the screen. */
static void bar_rect(MLOOP *l, int i, RECT *r)
{
    PWND w = PW(l->owner);
    LPMENU m = valid_menu(l->bar);
    *r = item_at(m, i)->rc;
    OffsetRect(r, w->rcClient.left, w->rcClient.top - m->cy - sysmet[SM_CYBORDER]);
}

/** @brief Opens the popup of the bar's selected item, on the bar's line. */
static void open_bar_popup(MLOOP *l)
{
    LPMENU m = valid_menu(l->bar);
    RECT r;
    if (!has_item(m, l->barsel) || !(item_at(m, l->barsel)->flags & MF_POPUP))
        return;
    bar_rect(l, l->barsel, &r);
    open_popup(l, (HMENU)item_at(m, l->barsel)->id, r.left, r.bottom);
}

/** @brief Opens the system menu, on the caption's lower line (US4). */
static void open_sysmenu(MLOOP *l)
{
    RECT r;
    GetWindowRect(l->owner, &r);
    open_popup(l, l->bar, r.left + sysmet[SM_CXFRAME],
               r.top + sysmet[SM_CYFRAME] - 2 + sysmet[SM_CYCAPTION]);
    if (l->in.hwnd)
        set_sysinv(l, TRUE);
}

/**
 * @brief Selects an item of the bar; an open popup closes.
 * @param i    the item, -1 for none; the system menu has but one
 * @param open TRUE to open its popup
 */
static void select_bar(MLOOP *l, int i, BOOL open)
{
    PWND w = PW(l->owner);
    LPMENU m;
    HFONT old;
    HDC hdc;
    int ox, oy;
    close_popup(l);
    if (l->sysmenu) {
        if (open)
            open_sysmenu(l);
        return;
    }
    m = valid_menu(l->bar);
    if (!m)
        return;
    hdc = get_dc(l->owner, TRUE, 0, 0);
    old = SelectObject(hdc, GetStockObject(SYSTEM_FONT));
    ox = w->rcClient.left - w->rcWindow.left;
    oy = w->rcClient.top - w->rcWindow.top - m->cy - sysmet[SM_CYBORDER];
    od_owner = l->owner;
    od_select = TRUE;
    if (has_item(m, l->barsel)) {
        item_at(m, l->barsel)->flags &= ~MF_HILITE;
        draw_bar_item(hdc, m, item_at(m, l->barsel), ox, oy);
    }
    l->barsel = i;
    /* (an empty bar has no item 0: its MF_HILITE went into the menu
       heap's header; USER audit, C6) */
    if (has_item(m, i)) {
        item_at(m, i)->flags |= MF_HILITE;
        draw_bar_item(hdc, m, item_at(m, i), ox, oy);
    }
    od_select = FALSE;
    tell(l, l->bar, i);
    SelectObject(hdc, old);
    release_dc(l->owner, hdc);
    if (open)
        open_bar_popup(l);
}

/** @brief select_bar with the popup's first item selected, as from the
 *         keyboard (3.1: Program Manager's File menu, Right: Options' Auto
 *         Arrange selected; US18's screens). */
static void enter_bar(MLOOP *l, int i, BOOL open)
{
    select_bar(l, i, open);
    if (open && l->in.menu)
        select_popup_item(l, 0);
}

/**
 * @brief The popup of the bar's selected item opens with its first item
 *        selected, for Down, Up and Return on the bar: no WM_MENUSELECT
 *        again for the bar's item (3.1, W32MG). UNVERIFIED for Up and
 *        Return.
 */
static void open_barsel(MLOOP *l)
{
    LPMENU m;
    open_bar_popup(l);
    m = valid_menu(l->in.menu);
    if (m)
        select_popup_item(l, next_item(m, -1, 1));
}

/** @brief Whether the window's system menu can be reached from its bar with
 *         the arrow keys. */
static BOOL sys_reachable(MLOOP *l)
{
    PWND w = valid_wnd(l->owner);
    return !l->quiet && w && !(w->style & WS_CHILD) && (w->style & WS_SYSMENU) &&
           valid_menu(l->menubar) && l->bar == l->menubar;
}

/** @brief Moves the bar's selection to the system menu. @param open TRUE to
 *         open its popup */
static void to_sysmenu(MLOOP *l, BOOL open)
{
    select_bar(l, -1, FALSE);
    l->bar = sysmenu_of(PW(l->owner));
    l->sysmenu = TRUE;
    sysmenu_states(PW(l->owner), l->bar);
    if (open)
        enter_bar(l, 0, TRUE);
    else
        set_sysinv(l, TRUE);
}

/** @brief Moves the selection from the system menu into the bar. @param i the
 *         item, -1 for none @param open TRUE to open its popup */
static void to_menubar(MLOOP *l, int i, BOOL open)
{
    close_popup(l);
    set_sysinv(l, FALSE);
    l->sysmenu = FALSE;
    l->bar = l->menubar;
    l->barsel = -1;
    if (i >= 0)
        enter_bar(l, i, open);
}

/* ---- the keyboard ---- */

/** @brief Left and Right on the bar or in a popup without a submenu there.
 *         @param dir -1 or 1 */
static void key_along(MLOOP *l, int dir)
{
    LPMENU bar = valid_menu(l->bar);
    BOOL open = l->in.menu != 0;
    int i;
    if (l->sysmenu) {
        /* from the system menu into the bar: its first or last item */
        bar = valid_menu(l->menubar);
        if (bar && bar->count)
            to_menubar(l, dir > 0 ? next_item(bar, -1, 1) : next_item(bar, 0, -1), open);
        return;
    }
    if (!bar)
        return;
    i = next_item(bar, max(l->barsel, 0), dir);
    /* past either end of the bar: the system menu (3.1: Program Manager's
       bar, Right from its last item inverts the system-menu box) */
    if (l->barsel >= 0 && sys_reachable(l) && (dir < 0 ? i >= l->barsel : i <= l->barsel))
        to_sysmenu(l, open);
    else
        enter_bar(l, i, open);
}

/** @brief A key. @param vk its virtual-key code */
static void menu_key(MLOOP *l, UINT vk)
{
    LPMENU bar = l->sysmenu ? (LPMENU)0 : valid_menu(l->bar), pop = valid_menu(l->in.menu);
    /* the system menu selected, but not open: these keys open it */
    if ((vk == VK_DOWN || vk == VK_UP || vk == VK_RETURN) && !pop && l->sysmenu && l->sysinv) {
        enter_bar(l, 0, TRUE);
        return;
    }
    switch (vk) {
    case VK_ESCAPE:
        /* a submenu: back one level; a popup of the bar: back to the bar */
        if (l->nup || (l->in.menu && bar)) {
            close_level(l);
            tell_selected(l);
        } else
            l->done = TRUE;
        break;
    case VK_RIGHT:
        if (!pop || !enter_sub(l))
            key_along(l, 1);
        break;
    case VK_LEFT:
        if (l->nup) {
            close_level(l);
            tell_selected(l);
        } else
            key_along(l, -1);
        break;
    case VK_DOWN:
        if (pop)
            select_popup_item(l, next_item(pop, l->in.sel, 1));
        else if (bar)
            open_barsel(l);
        break;
    case VK_UP:
        if (pop)
            select_popup_item(l, next_item(pop, max(l->in.sel, 0), -1));
        else if (bar)
            open_barsel(l);
        break;
    case VK_RETURN:
        if (pop && l->in.sel >= 0) {
            if (!enter_sub(l))
                choose(l, l->in.menu, l->in.sel);
        } else if (has_item(bar, l->barsel)) {
            if (item_at(bar, l->barsel)->flags & MF_POPUP)
                open_barsel(l);
            else
                choose(l, l->bar, l->barsel);   /* a command on the bar itself */
        }
        break;
    }
}

/** @brief The Windows character set's capital of a character. */
static char capital(char c)
{
    return (char)(DWORD)AnsiUpper((LPSTR)MAKELP(0, (BYTE)c));
}

/** @brief Finds the item a letter names. @return its place, -1 for none */
static int mnemonic(LPMENU m, char c)
{
    char buf[TEXT_MAX], *p;
    UINT i;
    c = capital(c);
    for (i = 0; i < m->count; i++) {
        text_of(item_at(m, i), buf, sizeof buf);
        for (p = buf; *p; p++) {
            if (*p != '&' || !p[1])
                continue;
            if (*++p == '&')            /* "&&", a plain "&" (it ended the */
                continue;               /* search: USER audit, M8) */
            if (capital(*p) == c)
                return i;
            break;
        }
    }
    return -1;
}

/**
 * @brief A character that names no item: the owner says what to do (WM_MENUCHAR;
 *        US64 on 3.1, answers in the bar, a popup and the system menu).
 * @param h the menu it was typed in
 * @return the item to take, -1 for none: the menu stays, or ends if that was the
 *         answer
 */
static int ask_owner(MLOOP *l, char c, HMENU h)
{
    DWORD r = l->quiet ? 0 : send_message(l->owner, WM_MENUCHAR, (BYTE)c,
                                          MAKELONG((l->in.menu ? MF_POPUP : 0) | (l->sysmenu ? MF_SYSMENU : 0), h));
    if (HIWORD(r) == 2 && has_item(valid_menu(h), LOWORD(r)))
        return LOWORD(r);
    if (HIWORD(r) == 1 || !valid_wnd(l->owner) || !valid_menu(h))
        l->done = TRUE;
    else
        MessageBeep(0);
    return -1;
}

/** @brief An item of the bar taken by its letter: its popup opened with the
 *         first item selected, or it is chosen. */
static void take_bar_item(MLOOP *l, int i)
{
    if (i == l->barsel)
        open_barsel(l);
    else
        enter_bar(l, i, TRUE);
    if (!l->in.menu)
        choose(l, l->bar, i);
}

/** @brief A character: the item it names, selected and chosen or opened. */
static void menu_char(MLOOP *l, char c)
{
    HMENU h = l->in.menu ? l->in.menu : l->bar;
    LPMENU m = valid_menu(h);
    int i;
    if (!m)
        return;
    i = mnemonic(m, c);
    if (i < 0 && (i = ask_owner(l, c, h)) < 0)
        return;
    if (!l->in.menu) {
        take_bar_item(l, i);
        return;
    }
    select_popup_item(l, i);
    if (enter_sub(l))                   /* a submenu's letter opens it */
        return;
    choose(l, l->in.menu, i);
    /* a grayed item's letter closes the menu, nothing chosen (3.1:
       a maximised group's system menu opened from Program Manager's
       bar with Alt+-, X for the grayed Maximize: the menu went) */
    m = valid_menu(l->in.menu);
    if (has_item(m, i) && (item_at(m, i)->flags & MF_OFF) && !(item_at(m, i)->flags & MF_POPUP))
        l->done = TRUE;
}

/* ---- the mouse ---- */

/** @brief Whether a point of the screen is over a level's popup. */
static BOOL over(const LEVEL *v, POINT pt)
{
    return v->hwnd && valid_wnd(v->hwnd) && valid_menu(v->menu) &&
           PtInRect(&PW(v->hwnd)->rcWindow, pt);
}

/** @brief The item of a level's popup under a point it is over, -1 for none. */
static int item_under(const LEVEL *v, POINT pt)
{
    LPMENU m = valid_menu(v->menu);
    UINT i;
    pt.x -= PW(v->hwnd)->rcWindow.left;
    pt.y -= PW(v->hwnd)->rcWindow.top;
    for (i = 0; i < m->count; i++)
        if (PtInRect(&item_at(m, i)->rc, pt))
            return i;
    return -1;
}

/** @brief The bar's item under a point of the screen, -1 for none. */
static int bar_item_under(MLOOP *l, POINT pt)
{
    LPMENU m = l->sysmenu ? (LPMENU)0 : valid_menu(l->bar);
    RECT r;
    int i;
    for (i = 0; has_item(m, i); i++) {
        bar_rect(l, i, &r);
        if (PtInRect(&r, pt))
            return i;
    }
    return -1;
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
 * @return TRUE over the item whose submenu is open
 */
static BOOL over_open_item(MLOOP *l, POINT pt)
{
    int lv;
    BOOL stays;
    if (over(&l->in, pt))
        return FALSE;
    for (lv = l->nup - 1; lv >= 0 && !over(&l->up[lv], pt); lv--)
        ;
    if (lv < 0)
        return FALSE;
    stays = l->up[lv].sel >= 0 && item_under(&l->up[lv], pt) == l->up[lv].sel;
    while (l->nup > lv + stays)         /* (its own submenu stays) */
        close_level(l);
    /* the level's own selection reported again as it becomes the
       innermost (US51 on 3.1: a drag from a submenu's item, its
       submenu open, on to the next item: WM_MENUSELECT for the
       submenu's item, then for the next) */
    if (!stays)
        tell(l, l->in.menu, l->in.sel);
    return stays;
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
    int i = -1;
    if (!over_open_item(l, pt)) {
        if (over(&l->in, pt)) {
            i = item_under(&l->in, pt);
            if (i >= 0 && i == l->in.sel)
                return;
        } else {
            i = bar_item_under(l, pt);
            if (i >= 0) {
                if (i != l->barsel)
                    select_bar(l, i, TRUE);
                return;
            }
        }
    }
    if (l->in.hwnd)
        select_popup_item(l, i);        /* (none over an open submenu's item) */
    if (i >= 0)
        open_sub(l);
}

/**
 * @brief The button pressed or let go.
 * @param l   the menu loop
 * @param pt  the pointer, in screen coordinates
 * @param up  TRUE for a release
 * @param own FALSE for the release of the button the menu does not track
 * @return TRUE if the press goes on to the window it is for
 */
static BOOL mouse_button(MLOOP *l, POINT pt, BOOL up, BOOL own)
{
    LPMENU m;
    int i;
    if (over_open_item(l, pt)) {
        /* nothing more, but a release there selects the submenu's first item
           (US51 on 3.1, Sub clicked: S1 selected after the release, nothing
           while held) */
        if (up && l->in.sel < 0)
            select_popup_item(l, 0);
        return FALSE;
    }
    if (over(&l->in, pt)) {
        i = item_under(&l->in, pt);
        m = valid_menu(l->in.menu);
        if (i < 0 || (i == l->in.sel && (item_at(m, i)->flags & MF_POPUP)))
            return FALSE;               /* (its submenu is up already) */
        select_popup_item(l, i);
        if (!open_sub(l) && up)
            choose(l, l->in.menu, i);
        return FALSE;
    }
    i = bar_item_under(l, pt);
    if (i >= 0) {
        if (!up)
            select_bar(l, i, TRUE);
        else if (l->barsel == i && !(item_at(valid_menu(l->bar), i)->flags & MF_POPUP))
            choose(l, l->bar, i);       /* released on a command */
        else if (l->in.menu && l->in.sel < 0)
            /* released on the bar item: the popup's first item selected, as
               from the keyboard (3.1, Program Manager's Help clicked) */
            select_popup_item(l, 0);
        return FALSE;
    }
    /* outside. TrackPopupMenu's (3.1, US62): the button let go outside the
       menu ends it, but not inside the caller's rectangle; a press ends it
       anywhere and then goes to the window it is for, with TPM_RIGHTBUTTON
       not. SimCity counts on both: its power plant tool opens the menu again
       if it ended with the button up */
    if (!up) {
        l->done = TRUE;
        return l->track && !l->rbutton;
    }
    if (l->track) {
        /* in the rectangle: it stays, its first item selected; the other
           button's: nothing */
        if (PtInRect(&l->keep, pt)) {
            if (l->in.sel < 0)
                select_popup_item(l, 0);
        } else if (own)
            l->done = TRUE;
    }
    return FALSE;
}

/**
 * @brief A double click on the system-menu box or an icon while its menu is up.
 *
 * On the box: the menu ends, then SC_CLOSE (3.1: nothing of the menu stays).
 * It went to DefWindowProc inside the loop, so the window closed - Program
 * Manager's Exit dialog - under a menu that stayed up and live. On an icon:
 * its click put the menu up, the second press ends it and the icon opens (3.1:
 * Program Manager's icon double-clicked came up restored, no menu).
 * @return FALSE elsewhere: a press like any other
 */
static BOOL double_click(MLOOP *l, POINT pt)
{
    int hit;
    if (!l->sysmenu || !valid_wnd(l->owner))
        return FALSE;
    hit = (int)send_message(l->owner, WM_NCHITTEST, 0, MAKELONG(pt.x, pt.y));
    if (hit == HTSYSMENU)
        l->result = SC_CLOSE;
    else if (hit == HTCAPTION && valid_wnd(l->owner) && (PW(l->owner)->style & WS_MINIMIZE))
        l->result = SC_RESTORE;
    else
        return FALSE;
    l->resultsys = TRUE;
    l->done = TRUE;
    return TRUE;
}

/** @brief Whether a message is the mouse's in a client area. */
static BOOL client_mouse(UINT msg)
{
    return msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST;
}

/** @brief Whether a message is the mouse's outside a client area. */
static BOOL nc_mouse(UINT msg)
{
    return msg >= WM_NCMOUSEMOVE && msg <= WM_NCMBUTTONDBLCLK;
}

/** @brief A bit of a mouse message's wParam: mk if the key is down. */
static WPARAM held(int vk, WPARAM mk)
{
    return GetKeyState(vk) < 0 ? mk : 0;
}

/**
 * @brief A mouse message as the menu loop, its message filter hook and the
 *        owner get it on 3.1 (US62): the owner's, a client area message
 *        whatever is under the pointer, its place in screen coordinates; a
 *        press without its own button in wParam, but not with
 *        TPM_RIGHTBUTTON. SimCity's hook takes a press for one in the
 *        popup by that place, and forgot the item chosen otherwise.
 * @param l the menu loop
 * @param m the message, changed in place; others stay
 */
static void menu_mouse(MLOOP *l, MSG *m)
{
    if (nc_mouse(m->message)) {
        m->message += WM_MOUSEMOVE - WM_NCMOUSEMOVE;
        m->wParam = held(VK_LBUTTON, MK_LBUTTON) | held(VK_RBUTTON, MK_RBUTTON) |
                    held(VK_MBUTTON, MK_MBUTTON) | held(VK_SHIFT, MK_SHIFT) |
                    held(VK_CONTROL, MK_CONTROL);
    } else if (!client_mouse(m->message))
        return;
    if (!l->rbutton && (m->message == WM_LBUTTONDOWN || m->message == WM_LBUTTONDBLCLK))
        m->wParam &= ~MK_LBUTTON;
    m->hwnd = l->owner;
    m->lParam = MAKELONG(m->pt.x, m->pt.y);
}

/* ---- the loop ---- */

/** @brief WM_KEYDOWN and WM_SYSKEYDOWN. */
static void loop_key(MLOOP *l, const MSG *m)
{
    /* Alt ends the menu, and let go opens none (US60 on 3.1: the control menu
       up, Ctrl+Alt+B, a window's hot key: the menu gone, the window switched
       to) */
    if (m->wParam == VK_MENU && !(m->lParam & LP_REPEAT)) {
        lastkey = 0;
        l->done = TRUE;
        return;
    }
    /* the characters for mnemonics come from here: without this a menu opened
       from the keyboard ignored its item letters. Not for Return and Esc, the
       menu's own keys: their WM_CHAR was left in the queue and reached the
       window after the menu (3.1: Notepad's Edit > Time/Date chosen by Enter
       puts the time after the text; w16 put a line break first; Write took
       the '\r' as typing and scrolled back to its caret) */
    if (m->wParam != VK_RETURN && m->wParam != VK_ESCAPE)
        TranslateMessage(m);
    menu_key(l, m->wParam);
}

/**
 * @brief Takes a message for the menu.
 * @param l   the menu loop
 * @param m   the message, as menu_mouse made it
 * @param raw the message as it came, before that; its message is set to 0 when
 *            it is not to go on to its window
 * @return FALSE if it is none of the menu's
 */
static BOOL loop_message(MLOOP *l, MSG *m, MSG *raw)
{
    UINT msg = m->message;
    BOOL right = msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP || msg == WM_RBUTTONDBLCLK;
    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_CHAR || msg == WM_SYSCHAR)
        l->mouse = FALSE;
    else if (client_mouse(msg))
        l->mouse = TRUE;
    /* TPM_RIGHTBUTTON (3.1 SDK: the menu tracks the right button): right
       presses and releases act as left ones */
    if (l->rbutton && right)
        msg = msg == WM_RBUTTONUP ? WM_LBUTTONUP : WM_LBUTTONDOWN;
    switch (msg) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        loop_key(l, m);
        return TRUE;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        return TRUE;
    case WM_CHAR:
    case WM_SYSCHAR:
        menu_char(l, (char)m->wParam);
        return TRUE;
    case WM_MOUSEMOVE:
        /* (the button's state as of this message: GetKeyState) */
        if (GetKeyState(l->rbutton ? VK_RBUTTON : VK_LBUTTON) < 0)
            drag_to(l, m->pt);
        return TRUE;
    case WM_LBUTTONDBLCLK:
        if (double_click(l, m->pt))
            return TRUE;
        /* fall through */
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
        if (!mouse_button(l, m->pt, msg == WM_LBUTTONUP, right || !l->rbutton))
            raw->message = 0;
        return TRUE;
    }
    return FALSE;
}

/** @brief Whether a message is a press of the left button. */
static BOOL left_press(UINT msg)
{
    return msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK ||
           msg == WM_NCLBUTTONDOWN || msg == WM_NCLBUTTONDBLCLK;
}

/** @brief The menu has closed. */
static void tell_end(MLOOP *l)
{
    if (!l->quiet && valid_wnd(l->owner))
        send_message(l->owner, WM_MENUSELECT, 0, MAKELONG(SEL_CLOSED, 0));
    if (l->told && valid_wnd(l->owner))
        send_message(l->owner, WM_LOOPENDS, 0, 0);
}

/** @brief DefWindowProc's WM_CANCELMODE: a menu of the window closes, nothing
 *         chosen (3.1: US64). @param h the window */
void menu_cancel(HWND h)
{
    if (running && running->owner == h && !running->done) {
        running->result = 0;
        running->done = TRUE;
        PostMessage(h, WM_NULL, 0, 0);          /* the loop looks */
    }
}

/**
 * @brief The loop: messages for the menu are read here; others are passed on.
 *        Then the menu closes, and the command chosen is posted.
 */
static void run_menu(MLOOP *l)
{
    HWND oldcap = GetCapture();
    MLOOP __far *outer = running;
    MSG msg, raw;
    raw.message = 0;
    /* the arrow while a menu is up, whatever the window under it chose
       (3.1: the arrow over Notepad's Help menu, opened from the keyboard
       with the pointer over the edit control; the menu class has no
       cursor, US2). The caret goes on blinking (3.1: Notepad's caret seen
       both on and off while its Help menu is up) */
    menu_mode++;
    running = l;
    SetCursor(load_icon_cursor(0, IDC_ARROW, TRUE));
    while (!l->done) {
        if (!GetMessage(&msg, 0, 0, 0)) {
            PostQuitMessage(msg.wParam);
            break;
        }
        raw = msg;
        menu_mouse(l, &msg);
        /* WH_MSGFILTER (US30 filter on 3.1: MSGF_MENU in TrackPopupMenu's
           loop); nonzero: the hook has dealt with it */
        if (CallMsgFilter(&msg, MSGF_MENU) || loop_message(l, &msg, &raw))
            continue;
        TranslateMessage(&msg);
        DispatchMessage(&msg);
        if (!valid_wnd(l->owner))
            break;
    }
    running = outer;
    close_popup(l);
    set_sysinv(l, FALSE);
    if (!l->sysmenu && valid_menu(l->bar) && valid_wnd(l->owner))
        select_bar(l, -1, FALSE);
    tell_end(l);
    if (oldcap)
        SetCapture(oldcap);
    menu_mode--;
    if (l->done && l->track && !l->result && left_press(raw.message) && valid_wnd(raw.hwnd))
        PostMessage(raw.hwnd, raw.message, raw.wParam, raw.lParam);
    if (l->result && !l->quiet && valid_wnd(l->owner))
        PostMessage(l->owner, l->resultsys ? WM_SYSCOMMAND : WM_COMMAND, l->result, 0);
}

/* ---- the loop's callers ---- */

/** @brief Readies a menu loop: nothing open or selected. @param h the owner */
static void begin(MLOOP *l, HWND h)
{
    fmemset(l, 0, sizeof *l);
    l->owner = h;
    l->barsel = -1;
    l->in.sel = -1;
}

/** @brief Tells the owner that a menu loop on its bar or system menu begins
 *         (US64 on 3.1: before WM_INITMENU). UNVERIFIED: for TrackPopupMenu,
 *         nothing is sent there. */
static void tell_begin(MLOOP *l)
{
    l->told = TRUE;
    send_message(l->owner, WM_LOOPBEGINS, 0, 0);
}

/** @brief Readies a menu loop on a window's menu bar, and tells the window
 *         (WM_INITMENU). @return FALSE without a menu bar */
static BOOL begin_bar(MLOOP *l, HWND h)
{
    PWND w = valid_wnd(h);
    if (!w || !valid_menu((HMENU)w->hMenu))
        return FALSE;
    begin(l, h);
    l->bar = (HMENU)w->hMenu;
    if (!(w->style & WS_CHILD))
        l->menubar = l->bar;
    tell_begin(l);
    send_message(h, WM_INITMENU, (WPARAM)l->bar, 0);
    return valid_menu(l->bar) != 0;
}

/** @brief Tracks a window's system menu. @param first TRUE to select its first
 *         item, as from the keyboard (US4) */
static void track_sysmenu(HWND h, BOOL first)
{
    PWND w = valid_wnd(h);
    MLOOP l;
    if (!w)
        return;
    begin(&l, h);
    l.bar = sysmenu_of(w);
    l.sysmenu = TRUE;
    if (!(w->style & WS_CHILD))
        l.menubar = (HMENU)w->hMenu;
    sysmenu_states(w, l.bar);
    tell_begin(&l);
    send_message(h, WM_INITMENU, (WPARAM)l.bar, 0);
    select_bar(&l, 0, TRUE);
    if (first)
        select_popup_item(&l, 0);
    run_menu(&l);
}

/** @brief A press on a window's system-menu box. */
void menu_track_sys(HWND h)
{
    track_sysmenu(h, FALSE);
}

/** @brief An icon's system menu from a click on it: as from the keyboard, its
 *         first item selected (3.1: Restore). */
void menu_track_icon(HWND h)
{
    track_sysmenu(h, TRUE);
}

/**
 * @brief DefWindowProc's SC_KEYMENU.
 *
 * Alt+Space, or Alt (F10) alone in a window without a menu bar: the system
 * menu. Alt+letter without a menu bar used to open it as well, so Alt+H in a
 * dialog or in Clock put up the system menu.
 *
 * It is the active window's menu, whichever window got the message (US64 on 3.1;
 * GitHub issue 2's program activates its main window in its tool window's
 * WM_SYSKEYDOWN, and the SC_KEYMENU then comes to the tool window). Not for a
 * child's own system menu (Alt+- in an MDI child: boot test mdimax).
 * UNVERIFIED: with another program's window active; w16 takes the window's own
 * then.
 * @param h   the window
 * @param key the key; 0: Alt or F10 alone; ' ': the system menu
 */
void menu_track_bar(HWND h, char key)
{
    PWND w = valid_wnd(h);
    MLOOP l;
    int i;
    if (!w)
        return;
    if (!(w->style & WS_CHILD) && h != hwndActive && valid_wnd(hwndActive) && PW(hwndActive)->hq == w->hq) {
        h = hwndActive;
        w = PW(h);
    }
    if (key == ' ' || (!key && (w->style & WS_SYSMENU) && !valid_menu((HMENU)w->hMenu))) {
        track_sysmenu(h, TRUE);
        return;
    }
    i = 0;
    if (!begin_bar(&l, h)) {
        /* (a window with only a system menu is told all the same: 3.1, US64) */
        if (key && (w = valid_wnd(h)) != 0 && (w->style & WS_SYSMENU) && !valid_menu((HMENU)w->hMenu))
            send_message(h, WM_INITMENU, (WPARAM)sysmenu_of(w), 0);
        if (key)
            MessageBeep(0);
        return;
    }
    if (key && (i = mnemonic(valid_menu(l.bar), key)) < 0 && (i = ask_owner(&l, key, l.bar)) < 0) {
        tell_end(&l);
        return;
    }
    if (key)
        take_bar_item(&l, i);
    else
        enter_bar(&l, i, FALSE);
    run_menu(&l);
}

/** @brief Opens a window's bar from the keyboard at an item, its popup's first
 *         item selected (Alt+- with a maximised MDI child: its system menu,
 *         the bar's first item: mdi.c). */
void menu_track_bar_at(HWND h, int i)
{
    MLOOP l;
    if (!begin_bar(&l, h))
        return;
    if (!has_item(valid_menu(l.bar), i)) {
        tell_end(&l);
        return;
    }
    enter_bar(&l, i, TRUE);
    run_menu(&l);
}

/** @brief A press on the menu bar. @param pt the pointer, in screen
 *         coordinates */
void menu_track_point(HWND h, POINT pt)
{
    MLOOP l;
    int i;
    if (!begin_bar(&l, h))
        return;
    l.menubar = l.bar;
    l.mouse = TRUE;
    i = bar_item_under(&l, pt);
    if (i < 0) {
        tell_end(&l);
        return;
    }
    select_bar(&l, i, TRUE);
    run_menu(&l);
}

/**
 * @brief USER.416.
 * @param hm    the menu
 * @param flags TPM_ flags
 * @param x, y  its place on the screen
 * @param r     not used (3.1 SDK)
 * @param h     the owner
 * @param rc    where a release keeps the menu open; NULL for nowhere
 */
BOOL WINAPI TrackPopupMenu(HMENU hm, UINT flags, int x, int y, int r, HWND h, const RECT __far *rc)
{
    MLOOP l;
    LPMENU m;
    (void)r;
    mlog("TrackPopupMenu %04X f=%04X %d,%d %04X\r\n", hm, flags, x, y, h);
    if (!valid_menu(hm) || !valid_wnd(h))
        return FALSE;
    begin(&l, h);
    l.rbutton = (flags & TPM_RIGHTBUTTON) != 0;
    l.track = TRUE;
    if (!rc || GP_BAD(rc) || gp_copy(&l.keep, rc, sizeof l.keep) != sizeof l.keep)
        SetRectEmpty(&l.keep);
    l.mouse = GetKeyState(VK_LBUTTON) < 0 || GetKeyState(VK_RBUTTON) < 0;
    od_owner = h;
    m = layout_popup(hm);
    if (!m)
        return FALSE;
    if (flags & TPM_CENTERALIGN)
        x -= m->cx / 2;
    else if (flags & TPM_RIGHTALIGN)
        x -= m->cx;
    open_popup(&l, hm, x, y);
    /* with its button not down (the other one may be: US62), the first
       item selected, as from the keyboard (US38 on 3.1: TrackPopupMenu
       called from a timer's message, the pointer away from the popup;
       UNVERIFIED with a first item grayed or a separator) */
    if (l.in.hwnd && GetAsyncKeyState(l.rbutton ? VK_RBUTTON : VK_LBUTTON) >= 0)
        select_popup_item(&l, 0);
    run_menu(&l);
    return TRUE;
}

/**
 * @brief Tracks USER's own popup (the scroll-bar menu, scroll.c), as
 *        TrackPopupMenu with TPM_LEFTALIGN | TPM_RIGHTBUTTON.
 *
 * The same loop, keyboard and mouse as every other menu, but the owner gets
 * none of the menu's messages (WM_INITMENUPOPUP, WM_MENUSELECT, WM_COMMAND),
 * which an application could take for its own.
 * @param hm   the menu
 * @param x, y its top left corner on the screen
 * @param h    the owner
 * @return the command chosen, 0 for none
 */
UINT menu_track_quiet(HMENU hm, int x, int y, HWND h)
{
    MLOOP l;
    if (!valid_menu(hm) || !valid_wnd(h))
        return 0;
    begin(&l, h);
    l.quiet = TRUE;
    l.rbutton = TRUE;
    open_popup(&l, hm, x, y);
    if (!l.in.hwnd)
        return 0;
    run_menu(&l);
    return l.result;
}
