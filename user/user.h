/*
 * user.h - w16's USER.EXE, internal definitions (ARCHITECTURE.md 10).
 *
 * USER is a large-model DLL (SS != DS: exported functions run on their
 * callers' stacks). Its own data segment (DGROUP) holds the local heap
 * where windows (WND), classes, menus and properties live; an HWND is the
 * near offset of its WND there, as on Windows 3.1 (Pietrek, Windows
 * Internals, ch. 4; Schulman, Undocumented Windows). Exported functions are
 * written U_Name (UAPI: far pascal, DS = DGROUP); tools/mkuserexp.py
 * exports them under their Windows names and stubs every other ordinal.
 */
#ifndef W16_USER_H
#define W16_USER_H

#define OEMRESOURCE
#include <windows.h>
#include <dos.h>

#define UAPI    __far __pascal __loadds
#define UCB     __far __pascal          /* callbacks USER calls */
#define NEAR_P  __near

typedef WORD HQUEUE;

/* ---- imports that windows.h does not declare (user/user.lnk binds them
   by ordinal; sources: the NE import tables of Windows 3.1's USER
   (docs/user/imports.txt), names from docs/exports) ---- */
/* KERNEL */
extern void   __far __pascal K_FATALEXIT(int);                       /* 1 */
extern WORD   __far __pascal K_WAITEVENT(HTASK);                     /* 30 */
extern BOOL   __far __pascal K_POSTEVENT(HTASK);                     /* 31 */
extern HQUEUE __far __pascal K_SETTASKQUEUE(HTASK, HQUEUE);          /* 34 */
extern HQUEUE __far __pascal K_GETTASKQUEUE(HTASK);                  /* 35 */
extern FARPROC __far __pascal K_SETTASKSIGNALPROC(HTASK, FARPROC);   /* 38 */
extern HMODULE __far __pascal K_GETEXEPTR(HANDLE);                   /* 133 */
extern void   __far __pascal K_FARSETOWNER(HANDLE, HANDLE);          /* 403 */
extern WORD   __far __pascal K_DIRECTEDYIELD(HTASK);                 /* 150 */
extern BOOL   __far __pascal K_ISWINOLDAPTASK(HTASK);                /* 158 */
extern WORD   __far __pascal K_GETTASKDS(void);                      /* 155 */
extern DWORD  __far __pascal K_GETHEAPSPACES(WORD);                  /* 138 */
extern UINT   __far __pascal K_LOCALCOUNTFREE(void);                 /* 161 */
extern UINT   __far __pascal K_LOCALHEAPSIZE(void);                  /* 162 */
extern WORD   __far __pascal K_GETEXPWINVER(HMODULE);                /* 167 */
extern void   __far __pascal K_DIAGOUTPUT(LPCSTR);                   /* 340 */
extern WORD   __far __pascal K_OLDYIELD(void);                       /* 117 */
/* GDI */
extern BOOL  __far __pascal G_SETDCORG(HDC, int, int);               /* 117 */
extern int   __far __pascal G_SELECTVISRGN(HDC, HRGN);               /* 105 */
extern HDC   __far __pascal G_GETDCSTATE(HDC);                       /* 179 */
extern void  __far __pascal G_SETDCSTATE(HDC, HDC);                  /* 180 */
extern void  __far __pascal G_MAKEOBJECTPRIVATE(HANDLE, BOOL);       /* 463 */
void delete_private(HANDLE h);          /* init.c: DeleteObject of a private object */
extern HPALETTE __far __pascal G_GDISELECTPALETTE(HDC, HPALETTE, BOOL); /* 361 */
extern DWORD __far __pascal G_GDIREALIZEPALETTE(HDC);              /* 362 */
HWND dc_window(HDC hdc);                /* dc.c */
BOOL palette_device(void);
extern BOOL  __far __pascal G_ISGDIOBJECT(HANDLE);                   /* 462 */
extern void  __far __pascal G_FINALGDIINIT(HBRUSH);                  /* 405 */
extern int   __far __pascal G_DEATH(HDC);                            /* 121 */
extern BOOL  __far __pascal G_RESURRECTION(HDC, WORD, WORD, WORD, WORD, WORD, WORD); /* 122 */
extern HRGN  __far __pascal G_INQUIREVISRGN(HDC);                    /* 131 */
extern HRGN  __far __pascal G_GETCLIPRGN(HDC);                       /* 173: the clip region, screen coordinates */
extern void  __far __pascal G_GDITASKTERMINATION(HTASK);             /* 460 */
/* SYSTEM */
extern WORD  __far __pascal S_CREATESYSTEMTIMER(WORD, FARPROC);      /* 2 */
extern WORD  __far __pascal S_KILLSYSTEMTIMER(WORD);                 /* 3 */
extern void  __far __pascal S_ENABLESYSTEMTIMERS(void);              /* 4 */
extern void  __far __pascal S_DISABLESYSTEMTIMERS(void);             /* 5 */
extern DWORD __far __pascal S_GETSYSTEMMSECCOUNT(void);              /* 6 */
/* KEYBOARD, MOUSE, DISPLAY (the driver interfaces of the 3.1 DDK) */
extern WORD  __far __pascal KB_INQUIRE(void __far *);                /* 1 */
extern void  __far __pascal KB_ENABLE(FARPROC, BYTE __far *);        /* 2 */
extern void  __far __pascal KB_DISABLE(void);                        /* 3 */
extern int   __far __pascal KB_TOASCII(WORD, WORD, BYTE __far *, DWORD __far *, WORD); /* 4 */
extern int   __far __pascal KB_SETSPEED(int);                        /* 7 */
extern void  __far __pascal KB_ANSITOOEMBUFF(LPCSTR, LPSTR, UINT);    /* 134 */
extern void  __far __pascal KB_OEMTOANSIBUFF(LPCSTR, LPSTR, UINT);    /* 135 */
extern WORD  __far __pascal MS_INQUIRE(void __far *);                /* 1 */
extern void  __far __pascal MS_ENABLE(FARPROC);                      /* 2 */
extern void  __far __pascal MS_DISABLE(void);                        /* 3 */
extern WORD  __far __pascal D_INQUIRE(void __far *);                 /* 101 */
extern void  __far __pascal D_SETCURSOR(void __far *);               /* 102 */
extern void  __far __pascal D_MOVECURSOR(int, int);                  /* 103 */
extern void  __far __pascal D_CHECKCURSOR(void);                     /* 104 */

/* ---- uentry.asm ---- */
extern LONG __far __cdecl call_wndproc(WNDPROC f, WORD ax, HWND, UINT, WPARAM, LPARAM);
/* desk.c */
BOOL desk_pattern(LPCSTR s);
BOOL desk_wallpaper(LPCSTR s);
void desk_init(void);
void desk_paint(HDC dc, const RECT __far *r);
int border_width(int n);                /* init.c: the frame's metrics; n clamped */
extern int  __far __cdecl call_enumproc(WNDENUMPROC f, HWND, LPARAM);
extern int  __far __cdecl call_grayproc(FARPROC f, HDC, LPARAM, int);
extern LONG __far __cdecl call_hookproc(HOOKPROC f, int code, WPARAM, LPARAM);
extern void __far __cdecl keybd_event_entry(void);   /* KEYBOARD's event procedure */
extern void __far __cdecl mouse_event_entry(void);   /* MOUSE's event procedure */
WORD __far __cdecl lh_alloc(WORD sel, UINT flags, UINT size);    /* Local* in */
WORD __far __cdecl lh_realloc(WORD sel, WORD h, UINT size, UINT flags); /* the heap */
WORD __far __cdecl lh_free(WORD sel, WORD h);                     /* in segment */
UINT __far __cdecl lh_size(WORD sel, WORD h);                     /* sel */
WORD __far __cdecl lh_deref(WORD sel, WORD h);    /* block h's offset now */
WORD __far __cdecl seg_limit(WORD sel);
BOOL __far __cdecl at_init(WORD sel, int n);                      /* atom calls */
ATOM __far __cdecl at_add(WORD sel, LPCSTR s);                    /* on the */
ATOM __far __cdecl at_find(WORD sel, LPCSTR s);                   /* atom table */
ATOM __far __cdecl at_delete(WORD sel, ATOM a);                   /* of the heap */
UINT __far __cdecl at_name(WORD sel, ATOM a, LPSTR buf, int n);   /* in sel */
WORD get_ds(void);
#pragma aux get_ds = "mov ax, ds" value [ax];
WORD get_ss(void);
#pragma aux get_ss = "mov ax, ss" value [ax];
WORD irq_off(void);
#pragma aux irq_off = "pushf" "pop ax" "cli" value [ax];
/* the flags back, interrupts enabled explicitly when they were: in 386
 * Enhanced mode Windows' code runs below IOPL, where POPF leaves IF alone,
 * and interrupts stayed off after every message call (ARCHITECTURE.md
 * 12.14: QuickTime's movie at half speed, timer ticks held off) */
void irq_restore(WORD);
#pragma aux irq_restore = "push ax" "test ah, 2" "jz L1" "sti" "L1:" "popf" parm [ax];

/* ---- windows (win.c) ---- */
typedef struct WND {            /* layout: Pietrek, Windows Internals, table 4-2 */
    HWND   hwndNext;            /* 00 */
    HWND   hwndChild;           /* 02 */
    HWND   hwndParent;          /* 04 */
    HWND   hwndOwner;           /* 06 */
    RECT   rcWindow;            /* 08 screen coordinates */
    RECT   rcClient;            /* 10 screen coordinates */
    HQUEUE hq;                  /* 18 */
    HRGN   hrgnUpdate;          /* 1A window coordinates; 1: whole window */
    WORD   cls;                 /* 1C near pointer to the CLS */
    HINSTANCE hInstance;        /* 1E */
    WNDPROC lpfnWndProc;        /* 20 */
    DWORD  flags;               /* 24 WF_* */
    DWORD  style;               /* 28 */
    DWORD  exstyle;             /* 2C */
    WORD   hMenu;               /* 30 menu, or the child id */
    WORD   text;                /* 32 local handle of the window text (USER's heap) */
    WORD   scroll;              /* 34 scroll bar data (local handle) */
    WORD   props;               /* 36 property list (local handle) */
    HWND   hwndLastActive;      /* 38 */
    WORD   hSysMenu;            /* 3A */
    /* window extra bytes follow (cbWndExtra) */
} WND;
/* A PWND is a far pointer: to the WND in DGROUP (the HWND its offset),
   or, with [w16] ExtendedUserHeap=1, to the window's data in a window heap
   of its own, the HWND then the offset of a small stub block in DGROUP
   that says where (win.c). PW() and HW() go between the two; nothing
   else may assume which. */
typedef WND __far *PWND;
#define WND_EXTRA(w)   ((BYTE __far *)((w) + 1))

/* WND.flags (w16's own) */
#define WF_UPDATENC     0x0001  /* the frame needs WM_NCPAINT */
#define WF_ERASEBKGND   0x0002  /* the update region needs WM_ERASEBKGND */
#define WF_INPAINT      0x0004  /* counted in its queue's paint count */
#define WF_DESTROYING   0x0008
#define WF_ACTIVEFRAME  0x0010  /* drawn active (WM_NCACTIVATE) */
#define WF_CREATED      0x0020
#define WF_MAXIMIZED    0x0040
#define WF_INTERNALPAINT 0x0080
#define WF_SENTCREATE   0x0100
#define WF_HASPOS       0x0200  /* SetWindowPlacement: restored rect known */
#define WF_DLG          0x0400  /* a dialog box (DLGWINDOWEXTRA) */
#define WF_SENDSIZE     0x0800  /* WM_SIZE and WM_MOVE wait for the first show */
#define WF_LISTBOX      0x1000  /* a list box (ListBoxWndProc made it) */
#define WF_PAINTPENDING 0x2000  /* WM_PAINT sent, BeginPaint not called yet */
#define WF_ERASEFAILED  0x4000L /* SetWindowPos's WM_ERASEBKGND answered 0 */
#define WF_UPDATEALL    0x00100000L /* the whole window invalid (WM_NCPAINT 1) */
#define WF_HIDDENPOPUP  0x00200000L /* hidden while its owner is an icon (SW_PARENTCLOSING) */
/* (0x8000: the WND freed, win.c) */
#define WF_TEXTHEAP     0x000F0000L     /* which string heap holds the text */
#define TEXTHEAP(w)     ((WORD)((w)->flags >> 16) & 15)

PWND wnd_of(WORD h);              /* the WND of a handle believed live */
HWND hwnd_of(PWND w);              /* the handle of a WND */
#define PW(h)   wnd_of((WORD)(h))
#define HW(w)   hwnd_of(w)
PWND valid_wnd(HWND h);         /* NULL if h is not a live window */
extern HWND hwndDesktop;

/* ---- classes (class.c) ---- */
typedef struct CLS {            /* layout: Schulman, Undocumented Windows ch. 6,
                                   CLASS; offsets checked on 3.1 by US15 */
    WORD   next;                /* 00 hcNext: next class (near) */
    WORD   sig;                 /* 02 wSig: CLS_SIG */
    ATOM   atom;                /* 04 atomCls: the name, in USER's DGROUP atom table */
    WORD   hdce;                /* 06 hDCE: a CS_CLASSDC class's DC (w16: its DCE
                                   record's handle in the object heap), else 0 */
    WORD   cwnd;                /* 08 cClsWnds: windows of the class */
    WORD   style;               /* 0A the WNDCLASS as given, but: */
    WNDPROC lpfnWndProc;        /* 0C */
    int    cbClsExtra, cbWndExtra; /* 10, 12 */
    HMODULE hModule;            /* 14 hInstance: the module (3.1: GCW_HMODULE) */
    HICON  hIcon;               /* 16 */
    HCURSOR hCursor;            /* 18 */
    HBRUSH hbrBackground;       /* 1A */
    LPCSTR lpszMenuName;        /* 1C a resource id, 0, or a far pointer to
                                   w16's copy of a string name (uhStr): its
                                   selector taken again on every use */
    LPCSTR lpszClassName;       /* 20 always 0 (3.1's too) */
    /* class extra bytes follow (24) */
} CLS;
#define CLS_SIG 0x4B4E          /* "NK" (Schulman; US15 read it on 3.1) */
typedef CLS __near *PCLS;
PCLS find_class(LPCSTR name, HINSTANCE hinst);
LPCSTR class_menu_name(PCLS c); /* lpszMenuName as GetClassInfo gives it */
void register_system_classes(void);
void purge_classes(HMODULE m);  /* the module's classes go */
BOOL class_uses(HANDLE h);      /* a class's icon or cursor */
void icons_module_gone(HMODULE m);      /* icon.c: its icons and cursors go */
void free_class_dc(PCLS c);     /* dc.c: CS_CLASSDC's DC */
void hooks_queue_gone(HQUEUE hq, HTASK task);   /* hook.c */
void hooks_module_gone(HMODULE m);
BOOL hook_set(int type);       /* hook.c: a hook of the type is set */
LRESULT cbt_hook(int code, WPARAM wp, LPARAM lp);
LRESULT kbd_hook(int code, WPARAM vk, LPARAM data);
LRESULT mouse_hook(int code, UINT msg, POINT pt, HWND h, int hit);

/* ---- queues (msg.c) ---- */
typedef struct QMSG {
    MSG    msg;
    DWORD  extra;
} QMSG;

typedef struct SMSG {           /* an inter-task SendMessage in flight */
    WORD   next;                /* near, in USER's heap: the receiver's list */
    HQUEUE from;                /* 0: the sender's task has ended */
    HWND   hwnd;
    UINT   msg;
    WPARAM wParam;
    LPARAM lParam;
    LONG   result;
    WORD   done;                /* replied: the sender may go on */
    HQUEUE to;                  /* the receiving queue */
    WORD   held;                /* the receiver is in the call and will
                                   read the record again afterwards */
    WORD   orphan;              /* the sender is gone: the receiver frees it */
    WORD   all;                 /* every record in flight (msg.c, smsgs) */
} SMSG;
typedef SMSG __near *PSMSG;

typedef struct QUEUE {
    HQUEUE next;                /* 00 */
    HTASK  task;                /* 02 */
    WORD   wakebits;            /* QS_* available */
    WORD   changebits;
    WORD   wakemask;            /* what the task waits for (0: not waiting) */
    WORD   npaint;              /* windows with something to paint */
    WORD   quit;                /* PostQuitMessage called */
    int    quitcode;
    WORD   size, head, count;   /* the posted-message ring */
    WORD   sent;                /* SMSG list sent to this queue (near) */
    WORD   insend;              /* SMSG being handled, 0 if none */
    WORD   ntimer;              /* timers due */
    DWORD  msgextra;
    DWORD  msgpos, msgtime;     /* GetMessagePos/Time of the last message */
    HINSTANCE hinst;            /* InitApp's */
    WORD   expwinver;
    HWND   hwndActive, hwndFocus;
    QMSG   msgs[1];             /* size entries */
} QUEUE;
#define QS_SMRESULT 0x8000      /* w16: a reply for this queue has come */

QUEUE __far *q_of(HQUEUE hq);
HQUEUE cur_hq(void);
HQUEUE create_queue(HTASK task, WORD size);
void destroy_queue(HQUEUE hq);
void smsg_queue_gone(HQUEUE hq, HQUEUE nhq);
void set_wakebit(HQUEUE hq, WORD bits);
void inc_paint(HQUEUE hq);
void dec_paint(HQUEUE hq);
LONG send_message(HWND h, UINT msg, WPARAM wp, LPARAM lp);
LONG call_wnd(PWND w, HWND h, UINT msg, WPARAM wp, LPARAM lp);
extern HQUEUE hqAppExit;      /* msg.c: the ending task's queue (misc.c app_exit) */
BOOL app_exit_skips(PWND w, FARPROC f);
BOOL post_message(HQUEUE hq, HWND h, UINT msg, WPARAM wp, LPARAM lp);
extern HQUEUE hqFirst;
extern HQUEUE hqBoot;           /* the queue of the boot task */

/* ---- timers (timer.c) ---- */
void timer_init(void);
void kill_queue_timers(HQUEUE hq);
void kill_window_timers(HWND h);
void move_queue_timers(HQUEUE old, HQUEUE hq);
BOOL timer_message(QUEUE __far *q, HQUEUE hq, HWND hfilter, UINT lo, UINT hi, BOOL remove, MSG __far *m);
extern DWORD __far time_last_input;    /* input.c: the screen saver's idle time */
void screensave_init(void);             /* misc.c: at the first InitApp once up */
void screensave_run(void);              /* misc.c: SC_SCREENSAVE's saver */
extern volatile DWORD __far tickcount;   /* interrupt-time data: fixed segment */

/* ---- WH_SHELL (hook.c) ---- */
#ifndef HSHELL_WINDOWCREATED
#define HSHELL_WINDOWCREATED    1
#define HSHELL_WINDOWDESTROYED  2
#endif
void shell_notify(int code, HWND h);

/* ---- window hot keys (hotkey.c) ---- */
#ifndef WM_SETHOTKEY
#define WM_SETHOTKEY    0x0032
#define WM_GETHOTKEY    0x0033
#endif
#ifndef SC_HOTKEY
#define SC_HOTKEY       0xF150
#endif
WORD hotkey_set(HWND h, WORD key);
WORD hotkey_get(HWND h);
HWND hotkey_pressed(BYTE vk, const BYTE __far *ks);

/* ---- input (input.c) ---- */
void input_init(void);
void input_enable(void);
void keyboard_speed_init(void);     /* misc.c: the typematic rate */
void input_disable(void);
BOOL input_message(HQUEUE hq, HWND hfilter, UINT lo, UINT hi, BOOL remove, MSG __far *m);
extern BYTE __far keystate[256];
extern POINT __far ptCursor;
extern HWND hwndCapture, hwndFocus, hwndActive;
extern HQUEUE __far hqInput;          /* the queue input goes to (the active window's) */
extern WORD __far input_pending;
void set_cursor_shape(HCURSOR h);
void set_focus(HWND h);
void activate_window(HWND h, BOOL mouse);
extern HWND hwndActivePrev;    /* the window active before the active one */

/* ---- painting, DCs (paint.c, dc.c) ---- */
void dc_init(void);
HDC  get_dc(HWND h, BOOL window, HRGN clip, WORD flags);
/* USER's own drawing in a control: its client area's DC even for a
   CS_PARENTDC class (GetDC gives such a window its parent's area, as 3.1
   does for the system controls too: US32) */
#define DCX_OWNCLIENT 4
#define DCX_LOCKOK    8         /* (get_dc: GetDCEx's DCX_LOCKWINDOWUPDATE) */
#define ctl_dc(h) get_dc((h), FALSE, 0, DCX_OWNCLIENT)
void listbox_refit(HWND h, BOOL late);      /* listbox.c */
BOOL is_combo(HWND h);                      /* combo.c */
void edit_show_sel(HWND h);                 /* edit.c */
extern HWND hwndFocusPending;                 /* input.c: SetFocus's window while it activates */
void font_base(HFONT f, int *cx, int *cy);        /* dlg.c: a font's dialog base units */
int  release_dc(HWND h, HDC hdc);
void invalidate_dce_cache(void);
HRGN visible_rgn(PWND w, BOOL client, BOOL clipchildren);
void invalidate(HWND h, HRGN rgn, const RECT *rc, BOOL erase, BOOL children, BOOL nc);
void validate_all(PWND w);
BOOL paint_message(HQUEUE hq, HWND hfilter, MSG __far *m);
void update_window(HWND h, BOOL children);
void sync_paint(HWND h, BOOL cross);            /* paint.c: SetWindowPos's painting */
#define WM_SYNCPAINT 0x0088             /* (Schulman, Undocumented Windows) */
void redraw_screen(void);
extern HDC hdcScreen, hdcMem, hdcState;
extern HRGN hrgnTmp1, hrgnTmp2;

/* ---- window management (win.c, pos.c) ---- */
HWND create_window(DWORD exstyle, LPCSTR cls, LPCSTR title, DWORD style,
                   int x, int y, int cx, int cy, HWND parent, HMENU menu,
                   HINSTANCE hinst, void __far *param);
BOOL destroy_window(HWND h);
void destroy_abandoned(HWND h);   /* its task ended inside its destruction */
void clip_window_destroyed(HWND h);     /* clip.c */
void clip_snapshot(BOOL window);        /* clip.c: Print Screen */
void savebits_invalidated(HWND by, HRGN rgn);     /* savebits.c */
void savebits_forget_all(void);
BOOL set_window_pos(HWND h, HWND after, int x, int y, int cx, int cy, UINT flags);
BOOL is_visible(PWND w);                /* the window and its ancestors */
void link_window(PWND w, HWND after);
void unlink_window(PWND w);
HWND top_level(HWND h);
HWND parent_or_owner(HWND h);
void calc_client(PWND w);
void calc_client_create(PWND w);

/* ---- default window procedure (defwnd.c), frames (nc.c) ---- */
LONG def_window_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
void nc_paint(HWND h, HRGN rgn, BOOL active);
void nc_draw(HDC hdc, PWND w, BOOL active);
void nc_paint_asked(HWND h);                    /* WM_NCPAINT */
void nc_activate_paint(HWND h, BOOL active);    /* WM_NCACTIVATE */
void nc_track_button(HWND h, int hit);          /* a press on a caption button */
BOOL nc_has_caption(PWND w);
LONG def_gettext(PWND w, WORD n, LPSTR buf);

/* ---- Alt+Tab, Alt+Esc (switch.c) ---- */
extern HWND hwndSwitch;         /* the switch window, #32771 */
extern BYTE switch_active;      /* its loop runs */
extern BYTE switch_activating;  /* and activates a window */
void switch_init(void);
void switch_windows(HWND h, WPARAM cmd, LPARAM lp);
void switch_window(HWND cur, BOOL tobottom);
int  fast_switch(void);         /* CoolSwitch */
void set_fast_switch(BOOL on);
void redraw_icon_title(HWND h);         /* pos.c */
void replace_icon_title(HWND h);
LONG nc_hittest(PWND w, POINT pt);
void nc_calcsize(PWND w, RECT *rc);

/* ---- the desktop's version stamp (deskver.c; [w16] DesktopVersion) ---- */
void deskver_init(void);
void deskver_paint(HDC hdc, const RECT *rc);

/* ---- menus (menu.c) ---- */
void menu_heaps_init(void);
void sysmenu_init(void);        /* the shared system menu */
void user_heaps_shrink(void);   /* a task ended: give heap space back */
void sbmenu_init(void);
WORD menu_heap_sel(void);       /* the menu heap's selector */
WORD menu_str_heap_sel(void);   /* the menu-string heap's */
int  menu_bar_height(PWND w, int width);
void menu_draw_bar(HDC hdc, PWND w, int x, int y, int width);

/* ---- USER's other heaps (uheap.c) ---- */
typedef struct UHEAP {
    HGLOBAL h;
    WORD    sel;                /* taken again after each allocation */
} UHEAP;
extern UHEAP uhAtoms;           /* the global atom table (3.1's own heap) */
#define NSTRHEAPS 16
extern UHEAP uhStrs[NSTRHEAPS]; /* string heaps: window text (a window's in
                                   uhStrs[TEXTHEAP(w)]); class menu names
                                   in the first */
#define uhStr (uhStrs[0])
extern UHEAP uhObj;             /* properties, hooks, DCs, scroll bars... */
extern WORD ext_user_heap;      /* [w16] ExtendedUserHeap=1 (win.c) */
void uheaps_init(void);
WORD uh_alloc(UHEAP *hp, UINT flags, UINT n);   /* a fixed block: 0 none */
WORD uh_realloc(UHEAP *hp, WORD h, UINT n);     /* may move it; 0: failed */
void uh_free(UHEAP *hp, WORD h);
UINT uh_size(UHEAP *hp, WORD h);
WORD uh_strdup(LPCSTR s);                       /* in uhStr */
WORD uh_text(LPCSTR s, WORD *heap);             /* in a string heap: which */
WORD uh_strdup_in(UHEAP *hp, LPCSTR s);
ATOM ga_add(LPCSTR s);                          /* the global atom table */
ATOM ga_find(LPCSTR s);
ATOM ga_delete(ATOM a);
UINT ga_name(ATOM a, LPSTR buf, int n);
/* a block of a heap as a far pointer: never a cast of the handle */
#define UH_PTR(hp, h)  ((void __far *)MK_FP((hp)->sel, (h)))

/* ---- system values (init.c, sysmet.c) ---- */
extern int  sysmet[SM_CMETRICS + 8];
extern COLORREF syscolor[COLOR_BTNHIGHLIGHT + 1];
extern HBRUSH sysbrush[COLOR_BTNHIGHLIGHT + 1];
extern HBRUSH hbrGray;
void mouse_accel(int __far *get, const int __far *set);   /* input.c */
extern BOOL __far mouse_swapped;                           /* input.c */          /* the 50% gray pattern brush */
extern HINSTANCE hInstUser;
extern HMODULE hModUser;
extern HFONT hfontSys;
extern int cxSysChar, cySysChar;        /* system font average width, height */
extern WORD booted;                     /* FinalUserInit has run */

/* ---- strings, misc (str.c, misc.c) ---- */
WORD lstr_len(LPCSTR s);
void lstr_cpyn(LPSTR d, LPCSTR s, WORD n);
int  lstr_cmpi(LPCSTR a, LPCSTR b);
BOOL lstr_startsi(LPCSTR s, LPCSTR with);       /* as lstrcmpi compares */
WORD local_strdup(LPCSTR s);    /* a local (USER heap) copy, 0 for NULL */
void diag(LPCSTR s);            /* DiagOutput, for BOOTLOG.TXT */
void open_boot_drivers(void);           /* driver.c */
void net_open(void);                    /* net.c */
void net_close(void);
void drivers_task_exit(BOOL killed);
void drivers_exit_session(void);
void drivers_oem(BOOL enable);
void ulog(LPCSTR s);            /* w16's own log (C:\USER.LOG, [w16] userlog=1) */
void ulogx(LPCSTR s, WORD v);
#define ISATOM(p)  (HIWORD((DWORD)(p)) == 0)
void fmemcpy(void __far *d, const void __far *s, WORD n);
void fmemset(void __far *d, BYTE v, WORD n);
#define iabs(x)    ((x) < 0 ? -(x) : (x))
#define WM_SYSTIMER 0x0118      /* SetSystemTimer's message (Wine, X11-era) */

/* ---- a caller's memory (gp.asm): every access inside a "__GP" range,
   recovered by KERNEL's fault handler (USER.484; ARCHITECTURE.md 9.4,
   probe US27) ---- */
BOOL  __far __cdecl gp_sel(const void __far *p);        /* the selector loads */
WORD  __far __cdecl gp_copy(void __far *d, const void __far *s, WORD n);
WORD  __far __cdecl gp_fill(void __far *d, BYTE v, WORD n);
DWORD __far __cdecl gp_strlen(LPCSTR s, WORD max);      /* hi 1: it faulted */
/* A pointer whose selector does not load (freed, not present). Windows
   3.1's functions given one fault on its first use and return, having
   done nothing (US27: what each returns is in its comment); w16's check
   first. NULL and an atom (selector 0) pass. */
#define GP_BAD(p)  (!gp_sel((const void __far *)(p)))
/* a pointer that must point somewhere: a null selector is bad too (on a
   processor its first access faults, ending the call as a bad pointer
   does; under DOSBox it would write the real-mode interrupt table at
   linear 0: US27's "NULL ... wrote" lines). GP_BAD alone lets NULL pass,
   for the parameters where it means "none" */
#define GP_BADP(p) (!SELECTOROF((const void __far *)(p)) || GP_BAD(p))

/* ---- resources (icon.c) ---- */
HICON load_icon_cursor(HINSTANCE hinst, LPCSTR name, BOOL cursor);
void draw_icon(HDC hdc, int x, int y, HICON h);

#endif
