/*
 * winoa386.c - w16's WINOA386.MOD (module WINOLDAP): DOS programs in 386
 * Enhanced mode, one task and one window per DOS virtual machine. MIT
 * licence (LICENSE). ARCHITECTURE.md 12.11; docs/notes/winoa386-handover.md.
 *
 * KERNEL starts SYSTEM\WINOA386.MOD as a task for a DOS program (WinExec
 * of a .COM, .EXE, .BAT or .PIF) with the command line "args NUL path LF",
 * as in Standard mode (ARCHITECTURE.md 9.8), and loads the 386 grabber
 * (SYSTEM.INI [boot] 386grabber=, module GRABBER) for it. This task asks
 * the SHELL VxD (0017h) for a VM, follows SHELL's events and draws a
 * windowed VM's screen through the grabber.
 *
 * Everything here comes from black-box observation of Windows 3.1
 * (Microsoft's WINOA386.MOD was never disassembled or read): VXS.386's
 * records of the calls Microsoft's WINOA386 makes into SHELL, VKD, VMD
 * and the VDD (tests/vxd/vxs.asm, tests/vxsrun.sh; docs/notes/win386-
 * handover.md step 6), GR3's records of its grabber calls (docs/notes/
 * grabber-handover.md "VGA.3GR"), w16's VMM trace of the same calls, and
 * screenshots. SHELL's protocol is also in win386/vmm/shell.c.
 *
 * SHELL's protected-mode API takes the function in DX:
 *   0   version (EAX 030Ah; EBX the System VM's handle)
 *   9   ES:DI a block: +4 0Fh, +8 a 48-bit pointer to the event procedure
 *       (woa386s.asm), which SHELL calls far with (hwnd, message, wParam,
 *       lParam = an event record's linear address)
 *   3   create the VM: ES:DI the block below; EAX back the VM's handle
 *   15h shortcut keys: AX 0 Windows programs' all taken back (and, for w16's
 *       SHELL, our window, ESI, ready for the VM just created), 2 one more, 1
 *       VM EBX's own; 12h may the VM be destroyed? 0Bh, 0Dh, 0Eh, 11h what an
 *       event is about
 *   5   the focus to VM EBX (a full-screen VM gets the display, a windowed
 *       one the keyboard)
 *   6   the VM's state (flags, priorities) into the block ES:DI; 7 from it
 *   0Ch an event record handed back (EDI); 10h, 14h after a switching key;
 *   16h, 4 (destroy), 0Ah when the program has ended.
 * Events (window messages): 414h a hot key in a full-screen VM (wParam 1:
 * Alt+Enter), 41Ah a windowed VM's screen changed, 41Eh a switching key
 * (Alt+Tab, Alt+Esc) took the user out of a full-screen VM, 418h the
 * program has ended.
 */
#include <windows.h>
#include <dde.h>
#include "winoa386.h"
#include "../winoldap/pifread.h"
#include "../drivers/grabber/vga3gr/grab.h"

/* woa386s.asm */
extern DWORD __cdecl __far vxd_find(WORD id);
extern void __cdecl __far vxd_call(DWORD entry, VREGS __far *r);
extern DWORD __cdecl __far woa_eventproc(void);
/* shell/start.asm */
extern int __cdecl dos_chdir(const char FAR *path);
extern void __cdecl dos_setdrive(int drive);

static WORD get_ds(void);
#pragma aux get_ds = "mov ax, ds" value [ax];
/* its directory there, without the first backslash */
static void get_dir(char FAR *to);
#pragma aux get_dir = "push ds" "mov ds, dx" "xor dl, dl" "mov ah, 47h" "int 21h" "pop ds" parm [dx si] modify [ax dx];
static WORD dev_info(HFILE f);  /* INT 21h 4400h */
#pragma aux dev_info = "mov ax, 4400h" "int 21h" "jnc ok" "xor dx, dx" "ok:" parm [bx] value [dx] modify [ax];
static WORD get_drive(void);    /* DOS's current drive, 0 = A: */
#pragma aux get_drive = "mov ah, 19h" "int 21h" "xor ah, ah" value [ax];

/* the grabber (module GRABBER: winoa386.lnk imports these by ordinal) */
extern WORD  __far __pascal PaintScreen(LPEPS);                     /* 1 */
extern void  __far __pascal ScreenFree(LPEPS);                      /* 2 */
extern DWORD __far __pascal GetFontList(LPSTR);                     /* 10 */
extern DWORD __far __pascal SetPaintFnt(LPEPS, int __far *, int __far *); /* 11 */
extern WORD  __far __pascal UpdateScreen(LPEPS, WORD, DWORD);       /* 12 */
extern DWORD __far __pascal CursorOn(LPEPS);                        /* 13 */
extern DWORD __far __pascal CursorPosit(LPEPS);                     /* 14 */
extern WORD  __far __pascal CursorOff(LPEPS);                       /* 15 */
extern DWORD __far __pascal CheckGRBVersion(LPEPS);                 /* 16 */
extern DWORD __far __pascal GetDisplayUpd(LPEPS, WORD, DWORD);      /* 18 */
extern DWORD __far __pascal GrbGetTextColor(LPEPS, DWORD);          /* 21 */
extern void  __far __pascal GrbUnLockApp(LPEPS);                    /* 22 */
extern DWORD __far __pascal TranslateWinToFScreen(LPEPS);           /* 23 */
extern DWORD __far __pascal BeginSelection(LPEPS, int, int);       /* 3: (Y, X) */
extern DWORD __far __pascal KeySelection(LPEPS, int, int);         /* 4: (start/end, way) */
extern DWORD __far __pascal MakeSelctRect(LPEPS, int, int);        /* 5: (Y, X) */
extern DWORD __far __pascal InvertSelection(LPEPS);                /* 6 */
extern DWORD __far __pascal RenderSelection(LPEPS, WORD, DWORD);   /* 7 */
extern void  __far __pascal ConsSelecRec(LPEPS);                   /* 8 */
extern void  __far __pascal EndSelection(LPEPS);                   /* 9 */
extern DWORD __far __pascal AdjustInitEndPt(LPEPS, int, int);      /* 17: (Y, X) */

#define WM_SHELL_HOTKEY 0x414
#define WM_SHELL_FAULT  0x41B          /* a fault ended the VM (wParam 4: #GP) */
#define WM_SHELL_ENDED  0x418
#define WM_SHELL_DISP   0x41A
#define WM_SHELL_CONFLICT 0x41D         /* our VM wants a device another VM has */
#define WM_SHELL_SWITCH 0x41E
#define WM_SHELL_PASTED 0x41C          /* a paste (SHELL 0Fh) is done */
#define WM_SHELL_FOCUS  0x415           /* wParam 0 our VM gets the focus, 1 Windows */
#define WM_SHELL_FULL   0x416           /* the VM was made full screen */
#define WM_SHELL_CLIP   0x417           /* the VM's INT 2Fh 17xxh (wParam: AX) */
#define WM_SHELL_MESSAGE 0x419          /* a device's message for this VM (SHELL_Message) */
#define WM_SHELL_CAST   0x41F           /* a device's message to every window */
#define WM_SHELL_LEAVE  0x421           /* out of the full-screen VM to Windows */
#define WM_HOTKEYS      0x40B           /* Windows programs' shortcut keys to SHELL again */
#ifndef WM_SETHOTKEY
#define WM_SETHOTKEY    0x0032
#define WM_GETHOTKEY    0x0033
#endif
#define WM_START        (WM_USER + 0x80)
#define WM_WHOSE_VM     (WM_USER + 0xA0)        /* is lParam your VM? (between w16's WINOA386s) */

#define SHELL_ID 0x0017
#define VKD_ID   0x000D
#define VMD_ID   0x000C

static HINSTANCE hinst;
static HWND hwnd;
static HICON box_icon;                  /* drawn while iconic: Program Manager's or ours */
static char dde_dir[80];                /* GETWORKINGDIR's answer (UNVERIFIED use) */
static DWORD shell, vkd, vmd;          /* API entries */
static DWORD sysvm, vm;                /* VM handles */
static BOOL windowed, ended, running;
static char title[32];
static char program[128];
static char tail[130];                  /* length, text, CR */
static char directory[68];
/* the grabber's EXTPAINTSTRUC, with room after it: Windows 3.1's WINOA386
   keeps more there (GR3: the event it acts on at +48Ah), and Microsoft's
   VGA.3GR may use what follows the 242h bytes w16 knows (UNVERIFIED) */
static union { EPS e; BYTE b[0x600]; } eps_area;
#define eps (eps_area.e)
#define EPS_EVENT 0x48A                 /* (message, wParam, lParam) */
static int scrw = 640, scrh = 300;      /* the DOS screen in pixels (SetPaintFnt) */
static BOOL sized;                      /* scrw, scrh known: the window has shown the VM */
static BOOL fresh;                      /* windowed from the start: no display event yet */
static BOOL in_syscmd;                  /* Move or Size tracking */
/* EPStatusFlags while windowed: bit 16 (GR3). Windows 3.1's WINOA386
   has 00019088h there by its first display event (tests/grabber3.sh -r:
   the EXTPAINTSTRUC's bytes at 236h); setting those low bits too changed
   nothing seen, and what they mean is UNVERIFIED */
#define EPS_WINDOWED 0x00010000L
static BOOL allowclose;                 /* the PIF's Allow Close When Active */
static WORD prio_fg, prio_bg;           /* the box's priorities */
static int mouse_mode;                  /* [NonWindowsApp] MouseInDosBox: 0 the mouse marks, else the program's */
static int emode;                       /* Edit's modes: */
static BOOL mk_select, mk_drag;         /* Mark: with the mouse ("Select"); its button down */
#define EM_NONE   0
#define EM_MARK   1
#define EM_SCROLL 2
static void apply_dosapp(void);
static void write_dosapp(void);
static BOOL dosapp_done, was_windowed;  /* DOSAPP.INI's settings applied; the box has had its window */
static void to_front(void);
static BOOL dos_mouse(UINT msg, WPARAM wp, LPARAM lp);
static void mouse_gone(void);
static BOOL may_destroy(void);
static void end_mode(void);
static HWND next_window(HWND w);
static HGLOBAL paste_mem;               /* the entries SHELL 0Fh was given, while it pastes */
static void pasted(void);

#pragma pack(1)
static struct {                         /* SHELL function 9's block */
    DWORD d0, d4;
    DWORD off;
    WORD sel, pad;
} evblk;
static struct {                         /* SHELL function 3's block (make_block) */
    BYTE flags[4];                      /* +00 (function 7 writes the low bits) */
    DWORD video;                        /* +04 */
    DWORD prog_off; WORD prog_sel;      /* +08 */
    DWORD tail_off; WORD tail_sel;      /* +0E */
    DWORD dir_off; WORD dir_sel;        /* +14 */
    BYTE mem[16];                       /* +1A the 386 data's +00h-+0Fh */
    WORD hwnd;                          /* +2A */
    WORD hinst;                         /* +2C */
    char title[32];                     /* +2E */
    BYTE hotkey[16];                    /* +4E the 386 data's +18h: the shortcut key */
} cblk;
#define CB_FG (*(WORD *)(cblk.mem + D386_FG))   /* +1E */
#define CB_BG (*(WORD *)(cblk.mem + D386_BG))   /* +20 */
#pragma pack()

/* ---- strings ---- */
static char sbuf[256];

static int message(int id, UINT flags)
{
    LoadString(hinst, id, sbuf, sizeof sbuf);
    return MessageBox(hwnd, sbuf, title[0] ? title : "WINOLDAP", flags);
}

/* ---- SHELL ---- */
static VREGS sr;

static VREGS *shell_call(WORD fn, DWORD eax, DWORD ebx, DWORD ecx, DWORD esi, DWORD edi)
{
    sr.eax = eax;
    sr.ebx = ebx;
    sr.ecx = ecx;
    sr.edx = fn;
    sr.esi = esi;
    sr.edi = edi;
    sr.es = get_ds();
    vxd_call(shell, &sr);
    return &sr;
}

static DWORD focused;                   /* the VM function 5 gave the focus to last */

static void focus(DWORD v, DWORD edi)
{
    focused = v;
    shell_call(5, 0, v, 0, (DWORD)(WORD)hwnd, edi);
}

/* the VM's state from the block, and into it (functions 7 and 6) */
static void set_state(void)
{
    shell_call(7, 0, vm, 0, (DWORD)(WORD)hwnd, (DWORD)(WORD)&cblk);
}
static void get_state(void)
{
    shell_call(6, 0, vm, 0, (DWORD)(WORD)hwnd, (DWORD)(WORD)&cblk);
    prio_fg = CB_FG;
    prio_bg = CB_BG;
}

/* an event's record back with an answer (ECX, and EAX: 3.1's WINOA386 has it
   in both, and 3.1's SHELL gives a DOS program EAX's) */
static void answer(LPARAM rec, DWORD v)
{
    shell_call(0x0C, v, 0, v, 0, rec);
}

static void handback(LPARAM rec)
{
    if (!rec)                           /* (Settings: no event to hand back) */
        return;
    shell_call(0x0C, 0, 0, 0, 0, rec);
}

/* bytes at a linear address (str: a string, up to n - 1 bytes and a
 * NUL), through a selector of KERNEL's for the while */
UINT FAR PASCAL AllocSelector(UINT);
DWORD FAR PASCAL DoEnvironmentSubst(LPSTR, WORD);       /* SHELL.37: %NAME% in place */
BOOL FAR PASCAL RegisterShellHook(HWND, WORD);          /* SHELL.102 */
UINT FAR PASCAL FreeSelector(UINT);
UINT FAR PASCAL SetSelectorBase(UINT, DWORD);
UINT FAR PASCAL SetSelectorLimit(UINT, DWORD);
static void read_linear(DWORD lin, char *buf, int n, BOOL str)
{
    UINT sel = AllocSelector(get_ds());
    LPSTR p;
    int i;
    if (str) buf[0] = 0;
    if (!sel) return;
    SetSelectorBase(sel, lin);
    SetSelectorLimit(sel, (DWORD)n);
    p = (LPSTR)MAKELP(sel, 0);
    if (!str)
        for (i = 0; i < n; i++) buf[i] = p[i];
    else {
        for (i = 0; i < n - 1 && p[i]; i++) buf[i] = p[i];
        buf[i] = 0;
    }
    FreeSelector(sel);
}

/* a device's message for our VM (event 419h: VSBD.386's contention
 * message): function 0Bh gives the text and the caption (EDX, ECX, linear
 * addresses; no caption: ours) and the box's kind (EAX); shown on Windows'
 * screen (Windows 3.1: the box inactive behind it), the box in front again
 * after it if it was; the button goes back with the record */
static void shell_message(LPARAM rec)
{
    static char text[256], cap[80];
    BOOL front = running && !ended && !windowed && focused == vm;
    VREGS *v = shell_call(0x0B, 0, 0, 0, 0, rec);
    DWORD lin = v->edx, lcap = v->ecx;
    UINT flags = LOWORD(v->eax);
    if (v->flags & 1)
        return;
    read_linear(lin, text, sizeof text, TRUE);
    lstrcpy(cap, title[0] ? title : "WINOLDAP");
    if (lcap)
        read_linear(lcap, cap, sizeof cap, TRUE);
    if (front) focus(sysvm, rec);
    answer(rec, MessageBox(hwnd, text, cap, flags | ((flags & 0x3000) ? 0 : MB_TASKMODAL)));
    if (front && running && !ended) focus(vm, (DWORD)(WORD)&cblk);
}

/* ---- Windows' clipboard for DOS programs (INT 2Fh 17xxh, event 417h: the
 * box waits meanwhile). Function 0Eh gives the call's registers: EDX the
 * format, ECX a size, ESI or EDI the box's buffer as a linear address. The
 * answer, DX:AX for the box, goes back with the record. A bitmap and a
 * metafile picture are passed as the SDK's structure with the data behind
 * it (the Windows 3.1 SDK's description of this interface) ---- */
static BOOL clip_open;                  /* the DOS program has it open */

/* off bytes into a block of any size */
static BYTE FAR *at(BYTE FAR *base, DWORD off)
{
    off += LOWORD((DWORD)base);
    return (BYTE FAR *)MAKELP(HIWORD((DWORD)base) + HIWORD(off) * 8, LOWORD(off));
}

/* copies n bytes between a linear address and memory of ours */
static BOOL linear_copy(DWORD lin, BYTE FAR *m, DWORD n, BOOL in)
{
    UINT sel = AllocSelector(get_ds());
    BYTE FAR *p;
    if (!sel) return FALSE;
    SetSelectorLimit(sel, 0xFFFF);
    p = (BYTE FAR *)MAKELP(sel, 0);
    while (n) {
        UINT k = n > 0x4000 ? 0x4000 : (UINT)n;
        SetSelectorBase(sel, lin);
        if (in) hmemcpy(m, p, k); else hmemcpy(p, m, k);
        m = at(m, k);
        lin += k;
        n -= k;
    }
    FreeSelector(sel);
    return TRUE;
}

static DWORD clip_set(UINT fmt, DWORD size, DWORD lin)
{
    HGLOBAL g, bits;
    BYTE FAR *m;
    HANDLE h = 0;
    if (!size || size > 0x100000L || !(g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, size)))
        return 0;
    m = (BYTE FAR *)GlobalLock(g);
    if (!linear_copy(lin, m, size, TRUE)) {
        GlobalUnlock(g);
        GlobalFree(g);
        return 0;
    }
    if (fmt == CF_BITMAP && size > sizeof(BITMAP)) {
        BITMAP FAR *b = (BITMAP FAR *)m;
        if ((DWORD)b->bmWidthBytes * b->bmHeight * b->bmPlanes <= size - sizeof(BITMAP)) {
            b->bmBits = (void FAR *)(m + sizeof(BITMAP));
            h = CreateBitmapIndirect(b);
        }
    } else if (fmt == CF_METAFILEPICT && size > sizeof(METAFILEPICT)) {
        METAFILEPICT FAR *mp = (METAFILEPICT FAR *)m, FAR *np;
        DWORD k = size - sizeof(METAFILEPICT);
        h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, (DWORD)sizeof(METAFILEPICT));
        bits = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, k);
        if (h && bits) {
            hmemcpy(GlobalLock(bits), m + sizeof(METAFILEPICT), k);
            GlobalUnlock(bits);
            np = (METAFILEPICT FAR *)GlobalLock(h);
            *np = *mp;
            np->hMF = SetMetaFileBits(bits);
            GlobalUnlock(h);
        } else {
            if (h) GlobalFree(h);
            if (bits) GlobalFree(bits);
            h = 0;
        }
    } else if (fmt != CF_BITMAP && fmt != CF_METAFILEPICT) {
        GlobalUnlock(g);
        if (SetClipboardData(fmt, g))
            return 1;
        GlobalFree(g);
        return 0;
    }
    GlobalUnlock(g);
    GlobalFree(g);
    return h && SetClipboardData(fmt, h) ? 1 : 0;
}

/* format fmt's size, and with lin its data there */
static DWORD clip_get(UINT fmt, DWORD lin)
{
    HANDLE h = GetClipboardData(fmt);
    BYTE FAR *m;
    DWORD n = 0;
    if (!h)
        return 0;
    if (fmt == CF_BITMAP) {
        BITMAP b;
        HGLOBAL g;
        if (!GetObject(h, sizeof b, (LPSTR)&b))
            return 0;
        n = (DWORD)b.bmWidthBytes * b.bmHeight * b.bmPlanes;
        if (!lin)
            return n + sizeof b;
        if (!(g = GlobalAlloc(GMEM_MOVEABLE, n + sizeof b)))
            return 0;
        m = (BYTE FAR *)GlobalLock(g);
        GetBitmapBits(h, n, m + sizeof b);
        b.bmBits = NULL;
        *(BITMAP FAR *)m = b;
        n += sizeof b;
        if (!linear_copy(lin, m, n, FALSE)) n = 0;
        GlobalUnlock(g);
        GlobalFree(g);
        return n;
    }
    if (fmt == CF_METAFILEPICT) {
        METAFILEPICT FAR *mp = (METAFILEPICT FAR *)GlobalLock(h);
        HMETAFILE copy;
        HGLOBAL bits;
        if (!mp)
            return 0;
        copy = CopyMetaFile(mp->hMF, NULL);
        bits = copy ? GetMetaFileBits(copy) : 0;
        if (bits) {
            n = GlobalSize(bits) + sizeof(METAFILEPICT);
            if (lin) {
                linear_copy(lin, (BYTE FAR *)mp, sizeof(METAFILEPICT), FALSE);
                linear_copy(lin + sizeof(METAFILEPICT), (BYTE FAR *)GlobalLock(bits), GlobalSize(bits), FALSE);
                GlobalUnlock(bits);
            }
            GlobalFree(bits);
        }
        GlobalUnlock(h);
        return n;
    }
    n = GlobalSize(h);
    if (lin && n) {
        m = (BYTE FAR *)GlobalLock(h);
        if (!m || !linear_copy(lin, m, n, FALSE)) n = 0;
        if (m) GlobalUnlock(h);
    }
    return n;
}

static void dos_clipboard(UINT fn, LPARAM rec)
{
    VREGS *v = shell_call(0x0E, fn, 0, fn, 0, rec);
    UINT fmt = LOWORD(v->edx);
    DWORD size = v->ecx, lin = fn == 5 ? v->edi : v->esi, a = 0;
    HDC dc;
    if (v->flags & 1)
        return;
    switch (fn) {
    case 0: a = 0x0002; break;          /* the interface's version */
    case 1: a = clip_open || OpenClipboard(hwnd) != 0; if (a) clip_open = TRUE; break;
    case 2: a = clip_open && EmptyClipboard() != 0; break;
    case 3: a = clip_open ? clip_set(fmt, size, lin) : 0; break;
    case 4: a = clip_open ? clip_get(fmt, 0) : 0; break;
    case 5: a = clip_open ? clip_get(fmt, lin) != 0 : 0; break;
    case 8: a = clip_open && CloseClipboard() != 0; clip_open = FALSE; break;
    case 9: a = GlobalCompact(size); break;
    case 10:
        dc = GetDC(NULL);
        a = (WORD)GetDeviceCaps(dc, fmt);
        ReleaseDC(NULL, dc);
        break;
    }
    answer(rec, a);
}

/* the DOS program ended with the clipboard open: others need it */
static void clip_end(void)
{
    if (clip_open)
        CloseClipboard();
    clip_open = FALSE;
}

/* ---- shortcut keys. SHELL watches for them while a DOS box has the
 * keyboard: the box's own (function 15h, AX 1) and those of Windows'
 * programs (WM_SETHOTKEY's). Of the latter all are taken back (AX 0), then
 * each window's given (AX 2), again when windows come and go ---- */

/**
 * @brief A WM_SETHOTKEY word as SHELL's 16 bytes, which a PIF has too: the
 *        scan code, the shift keys, which of them count, the extended key.
 * @param hk the word
 * @param b where they go
 */
static void hotkey_block(WORD hk, WORD *b)
{
    WORD m = HIBYTE(hk);                /* HOTKEYF_: 1 Shift, 2 Ctrl, 4 Alt */
    int i;
    for (i = 0; i < 8; i++)
        b[i] = 0;
    b[0] = MapVirtualKey(LOBYTE(hk), 0);
    b[1] = (m & 1 ? 3 : 0) | (m & 2 ? 4 : 0) | (m & 4 ? 8 : 0);
    b[2] = 0x0F;
    b[3] = m & 8 ? 1 : 0;
}

/**
 * @brief A PIF's shortcut key as a WM_SETHOTKEY word.
 * @param b its 16 bytes; Shift, Ctrl and Alt either one's or the left or
 *          the right one's
 * @return the word, 0: no such key
 */
static WORD hotkey_word(const WORD *b)
{
    WORD vk = LOBYTE(MapVirtualKey(b[0], 1));
    if (!vk)
        return 0;
    return vk | (b[1] & 0x0003 ? 0x100 : 0) | (b[1] & 0xC004 ? 0x200 : 0) |
           (b[1] & 0x3008 ? 0x400 : 0) | (LOBYTE(b[3]) ? 0x800 : 0);
}

/**
 * @brief WM_SETHOTKEY: USER has the box's key while Windows has the
 *        keyboard, SHELL while another box has it.
 * @param h the box's window
 * @param hk the key (Program Manager's, of the item that started the box);
 *           0: the PIF's, which WinMain asks for
 * @return DefWindowProc's answer
 */
static LRESULT set_hotkey(HWND h, WORD hk)
{
    WORD *b = (WORD *)cblk.hotkey;
    BOOL own = !hk;
    LRESULT r;
    if (own && cblk.flags[1] & 0x40)
        hk = hotkey_word(b);
    r = DefWindowProc(h, WM_SETHOTKEY, hk, 0);
    if (!hk)
        return r;
    if (!r || LOWORD(r) == 0xFFFF) {
        if (own)
            cblk.flags[1] &= ~0x40;
        message(IDS_HOTKEY, MB_OK | MB_ICONEXCLAMATION);
        return r;
    }
    if (!own) {
        hotkey_block(hk, b);
        cblk.flags[1] |= 0x40;          /* (SHELL makes the VM with it, if not made yet) */
        if (running && !ended)
            shell_call(0x15, 1, vm, 0, (DWORD)(WORD)hwnd, (DWORD)(WORD)b);
    }
    return r;
}

static UINT wm_created, wm_destroyed;   /* RegisterShellHook's messages */
static BOOL hotkeys_due;

/** @brief Whether a window is a DOS box's. */
static BOOL is_box(HWND w)
{
    char cls[8];
    return GetClassName(w, cls, sizeof cls) && !lstrcmp(cls, "tty");
}

/**
 * @brief The Windows programs' keys to SHELL. One box does it for all (the
 *        one with the lowest handle): SHELL has one table, and asking the
 *        windows lets other tasks run.
 */
static void windows_hotkeys(void)
{
    static WORD b[8];
    HGLOBAL g = 0;
    struct seen { WORD key; HTASK task; } FAR *seen = NULL;
    WORD n = 0, room = 0, i;
    HWND w;
    for (w = GetWindow(GetDesktopWindow(), GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT))
        if ((WORD)w < (WORD)hwnd && is_box(w)) {
            PostMessage(w, WM_HOTKEYS, 0, 0);
            return;
        }
    /* Program Manager gives a new window its key after the same message
       that brought us here */
    Yield();
    Yield();
    if (!running || ended)
        return;
    shell_call(0x15, 0, vm, 0, (DWORD)(WORD)hwnd, 0);
    for (w = GetWindow(GetDesktopWindow(), GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT)) {
        WORD hk;
        if (is_box(w))
            continue;                   /* (SHELL has a DOS box's already: set_hotkey) */
        hk = (WORD)SendMessage(w, WM_GETHOTKEY, 0, 0);
        if (!LOBYTE(hk))
            continue;
        /* a program's several windows with one key: once */
        for (i = 0; i < n && !(seen[i].key == hk && seen[i].task == GetWindowTask(w)); i++)
            ;
        if (i < n)
            continue;
        if (n == room) {
            HGLOBAL m;
            if (seen)
                GlobalUnlock(g);
            room += 32;
            m = g ? GlobalReAlloc(g, (DWORD)room * sizeof *seen, GMEM_MOVEABLE)
                  : GlobalAlloc(GMEM_MOVEABLE, (DWORD)room * sizeof *seen);
            if (!m) {
                seen = NULL;
                break;
            }
            g = m;
            seen = (struct seen FAR *)GlobalLock(g);
        }
        seen[n].key = hk;
        seen[n++].task = GetWindowTask(w);
        hotkey_block(hk, b);
        if (b[0])
            shell_call(0x15, 2, vm, 0, (DWORD)(WORD)hwnd, (DWORD)(WORD)b);
    }
    if (seen)
        GlobalUnlock(g);
    if (g)
        GlobalFree(g);
}

/* ---- the PIF (winoldap/pifread.c: as Windows 3.1's WINOA386 reads it) ---- */
static PIFDATA pif;
static BOOL batch;                      /* a .BAT run through COMMAND.COM */

/* SHELL function 3's block from the PIF, as Windows 3.1's WINOA386 fills
   it (tests/pifread.sh: VXS.386's record of the block for each fixture,
   one setting changed at a time; ARCHITECTURE.md 12.11):
     +00  the 386 flags (+10h): E0h (reserved Alt+Tab, Alt+Esc, Alt+Space)
          as they are, 01h exclusive (the PIF's 04h), 02h background (02h),
          04h windowed (the PIF's 08h full screen clear)
     +01  the 386 data's +11h as it is (Alt+Enter ... 10h detect idle
          time, 20h no high memory area, 40h a shortcut key, 80h EMS locked)
     +02  +12h as it is (01h XMS locked, 02h fast paste, 04h lock
          application memory), 08h a batch file
     +03  40h close window on exit (63h's 10h)
     +04  the video dword (+14h)
     +1A  the 386 data's first 16 bytes: KB desired, required, the
          priorities, EMS and XMS limit and required
   A PIF without a usable 386 section (a 2.x PIF, a damaged one) gives
   the defaults with KB desired and required from 20h and 22h, video 17h,
   full screen with 16Fh's 80h (else windowed), exclusive with its 10h,
   background with 63h's 01h (63h FFh gave it; which bit: ed2x63_*) */
static void make_block(void)
{
    BYTE f0 = pif.d386[D386_F0];
    int i;
    if (!pif.found && pif.opened) {     /* (no PIF at all: the defaults, UNVERIFIED) */
        BYTE b = (BYTE)pif.w_16f;
        *(WORD *)(pif.d386 + D386_MAX) = pif.maxmem;
        *(WORD *)(pif.d386 + D386_MIN) = pif.minmem;
        f0 = (BYTE)(((b & 0x80) ? 0x08 : 0) | ((b & 0x10) ? 0x04 : 0) |
                    ((pif.flags & 0x01) ? 0x02 : 0));
    }
    cblk.flags[0] = (BYTE)((f0 & 0xE0) | ((f0 & 0x04) ? 0x01 : 0) |
                           ((f0 & 0x02) ? 0x02 : 0) | ((f0 & 0x08) ? 0 : 0x04));
    cblk.flags[1] = pif.d386[D386_F1];
    cblk.flags[2] = (BYTE)(pif.d386[D386_F2] | (batch ? 0x08 : 0));
    cblk.flags[3] = (BYTE)((pif.flags & PIFF_CLOSE) || !pif.opened ? 0x40 : 0);
    cblk.video = *(DWORD *)(pif.d386 + D386_VIDEO);
    for (i = 0; i < 16; i++)
        cblk.mem[i] = pif.d386[i];
    for (i = 0; i < 16; i++)
        cblk.hotkey[i] = pif.d386[D386_HOTKEY + i];
}

static int has_ext(const char *p, const char *ext)
{
    int n = lstrlen(p), m = lstrlen(ext);
    return n >= m && !lstrcmpi(p + n - m, ext);
}

static const char *base_name(const char *p)
{
    const char *b = p;
    for (; *p; p++)
        if (*p == '\\' || *p == ':' || *p == '/')
            b = p + 1;
    return b;
}

static void stem(const char *p, char *out, int max)
{
    const char *b = base_name(p);
    int n = 0;
    while (b[n] && b[n] != '.' && n < max - 1) {
        out[n] = b[n];
        n++;
    }
    out[n] = 0;
}

static void trim(char *s)
{
    int n = lstrlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = 0;
}

static UINT open_error;                 /* DOS's, when exists says no */
static BOOL exists(const char *name, char *full)
{
    OFSTRUCT of;
    if (OpenFile(name, &of, OF_READ | OF_EXIST) == HFILE_ERROR) {
        open_error = of.nErrCode;
        return FALSE;
    }
    if (full)
        lstrcpy(full, of.szPathName);
    return TRUE;
}

/* a directory there (INT 21h 4300h; a drive's root always) */
static WORD dos_attr(const char FAR *p);
#pragma aux dos_attr = "push ds" "mov ds, cx" "mov ax, 4300h" "int 21h" "mov ax, cx" "jnc ok" \
    "xor ax, ax" "ok:" "pop ds" parm [cx dx] value [ax] modify [cx dx];

static BOOL dir_exists(const char *d)
{
    char b[68];
    int n = lstrlen(d);
    if ((n == 2 && d[1] == ':') || (n == 3 && d[1] == ':' && d[2] == '\\'))
        return TRUE;
    lstrcpyn(b, d, sizeof b);
    if (n > 3 && b[n - 1] == '\\')
        b[n - 1] = 0;
    return (dos_attr(b) & 0x10) != 0;
}

/* the Parameters dialog ("?" as the PIF's parameters) */
static char param_buf[127];

BOOL FAR PASCAL DialogProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        SetWindowText(h, title);
        SendDlgItemMessage(h, IDC_PARAMS, EM_LIMITTEXT, sizeof param_buf - 1, 0);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDOK || wp == IDCANCEL) {
            GetDlgItemText(h, IDC_PARAMS, param_buf, sizeof param_buf);
            EndDialog(h, wp == IDOK);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static BOOL get_env(const char *name, char *out, int max)
{
    LPSTR e = GetDOSEnvironment();
    int n = lstrlen(name);
    while (*e) {
        int i;
        for (i = 0; i < n && e[i] && (e[i] | 0x20) == (name[i] | 0x20); i++)
            ;
        if (i == n && e[n] == '=') {
            lstrcpyn(out, e + n + 1, max);
            return TRUE;
        }
        e += lstrlen(e) + 1;
    }
    return FALSE;
}

/* ---- the grabber's fonts: GetFontList names four files (SYSTEM.INI
   [386Enh] keys, default EGA80WOA.FON, EGA40WOA.FON, CGA80WOA.FON,
   CGA40WOA.FON) with their cells; WINOA386 puts them in AltFnt[0..3]
   (80x25, 40x25, 80x43/50, 40x43/50) and the first in DefFont (GR3) ---- */
static char font_file[4][16];           /* the files added (AddFontResource) */
static HFONT font_made[4];              /* the fonts made (CreateFont) */
static int font_w[4], font_h[4];        /* their cells */

static void load_fonts(void)
{
    /* Microsoft's VGA.3GR writes more than the 4 x 17 bytes w16's does
       (a smaller buffer here lost WinMain's return address): room to
       spare, UNVERIFIED how much it writes */
    char list[512];
    int i;
    GetFontList((LPSTR)list);
    for (i = 0; i < 4; i++) {
        char *e = list + i * 17;
        int h = *(int *)(e + 13), w = *(int *)(e + 15);  /* words */
        HFONT f;
        /* a file that is not there is left out quietly (then the OEM
           font, 8x12 like EGA80WOA's cells; w16's tree has all four,
           fonts/ega80woa.txt etc.; Windows 3.1's WINOA386 stops with KERNEL's
           "Cannot find" box) */
        if (!exists(e, NULL))
            continue;
        if (AddFontResource(e) <= 0)
            continue;
        lstrcpyn(font_file[i], e, sizeof font_file[i]);
        f = CreateFont(h, w, 0, 0, FW_NORMAL, 0, 0, 0, OEM_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, FIXED_PITCH | FF_MODERN, "Terminal");
        font_made[i] = f;
        font_w[i] = w;
        font_h[i] = h;
        eps.AltFnt[i].hFont = (WORD)f;
        eps.AltFnt[i].height = h;
        eps.AltFnt[i].width = w;
    }
    if (!eps.AltFnt[0].hFont) {
        eps.AltFnt[0].hFont = (WORD)GetStockObject(OEM_FIXED_FONT);
        eps.AltFnt[0].height = 12;
        eps.AltFnt[0].width = 8;
    }
    eps.DefFont = eps.AltFnt[0];
}

/* ---- the Fonts dialog's sizes (Windows 3.1, DB1 under tests/woaobs.sh
   woafonts.txt; w16's import trace of 3.1's WINOA386): SYSTEM.INI
   [386Enh] woafont= (dosapp.fon) is added with AddFontResource beside
   the grabber's four; the list is every cell size of those files,
   " 4 x  6" ... "16 x 12" (sorted). The sizes come from the files' font
   resources (3.1 loads each file as a library and reads its fonts) ---- */
#define NSIZES 24
static struct { int w, h; } sizes[NSIZES];
static int nsizes;
static char woafont[80];                /* the dosapp.fon added, "" none */
static HFONT user_font;                 /* the font the Fonts dialog chose, 0 none */
static int user_w, user_h;

static void add_size(int w, int h)
{
    int i;
    if (w <= 0 || h <= 0)
        return;
    for (i = 0; i < nsizes; i++)
        if (sizes[i].w == w && sizes[i].h == h)
            return;
    if (nsizes < NSIZES) {
        sizes[nsizes].w = w;
        sizes[nsizes].h = h;
        nsizes++;
    }
}

/* the cells of every font resource of a .FON (its FNT headers:
   dfPixWidth at 86, dfPixHeight at 88, dfAvgWidth at 91) */
static void file_sizes(const char *file)
{
    HINSTANCE lib = LoadLibrary(file);
    int i;
    if ((UINT)lib < 32)
        return;
    for (i = 1; i < 64; i++) {
        HRSRC r = FindResource(lib, MAKEINTRESOURCE(i), RT_FONT);
        HGLOBAL g;
        BYTE FAR *f;
        if (!r)
            continue;
        g = LoadResource(lib, r);
        f = g ? (BYTE FAR *)LockResource(g) : NULL;
        if (f) {
            int w = *(WORD FAR *)(f + 86), h = *(WORD FAR *)(f + 88);
            if (!w)
                w = *(WORD FAR *)(f + 91);
            add_size(w, h);
            GlobalUnlock(g);
        }
        if (g)
            FreeResource(g);
    }
    FreeLibrary(lib);
}

static void load_sizes(void)
{
    int i;
    char path[128];
    OFSTRUCT of;
    GetPrivateProfileString("386Enh", "woafont", "dosapp.fon", path, sizeof path, "SYSTEM.INI");
    if (path[0] && OpenFile(path, &of, OF_READ | OF_EXIST) != HFILE_ERROR &&
        AddFontResource(of.szPathName) > 0)
        lstrcpyn(woafont, of.szPathName, sizeof woafont);
    for (i = 0; i < 4; i++)
        if (font_made[i])
            add_size(font_w[i], font_h[i]);
    if (woafont[0])
        file_sizes(woafont);
}

/* a Terminal font of that cell */
static HFONT make_font(int w, int h)
{
    return CreateFont(h, w, 0, 0, FW_NORMAL, 0, 0, 0, OEM_CHARSET, OUT_DEFAULT_PRECIS,
                      CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, FIXED_PITCH | FF_MODERN, "Terminal");
}

/* at the end: the fonts deleted and the files removed again, as Windows
   3.1's WINOA386 leaves them (observed with tests/vmtasksoak.sh: after a
   box has ended, GDI has no more fonts than before and the *WOA.FON
   modules are gone). w16's kept four fonts and the files' modules for
   every box ever run, so that a long session's DOS boxes used up GDI's
   heap. */
static void free_fonts(void)
{
    int i;
    for (i = 0; i < 4; i++) {
        if (font_made[i])
            DeleteObject(font_made[i]);
        font_made[i] = 0;
        if (font_file[i][0])
            RemoveFontResource(font_file[i]);
        font_file[i][0] = 0;
    }
    if (user_font)
        DeleteObject(user_font);
    user_font = 0;
    if (woafont[0])
        RemoveFontResource(woafont);
    woafont[0] = 0;
}

/* ---- the window ---- */
static void scroll_ranges(void);
static void track_cursor(void);

/* the frame's parts (3.1 VGA: frame 4, caption 20, scroll bars 17: a
   bar takes 16 pixels of the client, its outer line on the frame's) */
#define FX  GetSystemMetrics(SM_CXFRAME)
#define FY  GetSystemMetrics(SM_CYFRAME)
#define CAP GetSystemMetrics(SM_CYCAPTION)
#define VS  (GetSystemMetrics(SM_CXVSCROLL) - 1)
#define HS  (GetSystemMetrics(SM_CYHSCROLL) - 1)

/* the whole DOS screen with both scroll bars: Windows 3.1's WINOA386's
   answer to WM_GETMINMAXINFO for the maximised and the largest tracking
   size (DB1: 664 x 344 for 80 x 25 with the 8 x 12 font, 664 x 444 for
   80 x 50, 664 x 524 for 640 x 480 graphics, 824 x 494 for the 10 x 18
   font, 344 x 194 for 4 x 6) */
static void full_window(int *w, int *h)
{
    *w = scrw + 2 * FX + VS;
    *h = scrh + 2 * FY + CAP + HS;
}

static void window_size(void)
{
    RECT r;
    int x, sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    DWORD style = GetWindowLong(hwnd, GWL_STYLE);
    SetRect(&r, 0, 0, scrw, scrh);
    AdjustWindowRect(&r, style & ~(WS_HSCROLL | WS_VSCROLL), FALSE);
    x = 0;
    /* wider than the screen: a frame's width in from the left, as wide
       as the screen less two frames (Windows 3.1's 80x25 window at 640
       pixels: 4 to 636, measured on its screen) */
    if (r.right - r.left > sw) {
        x = GetSystemMetrics(SM_CXFRAME);
        r.right = r.left + sw - 2 * x;
        r.bottom += GetSystemMetrics(SM_CYHSCROLL);    /* the whole height still shows */
    }
    if (r.bottom - r.top > sh)
        r.bottom = r.top + sh;
    SetWindowPos(hwnd, NULL, x, 0, r.right - r.left, r.bottom - r.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

/* WM_GETMINMAXINFO (3.1, DB1: the maximised and the largest tracking
   size are the whole DOS screen with both scroll bars, no larger than
   USER's own; when that fits on Windows' screen, the window maximises
   where it is; before the window has shown the VM, USER's) */
static void get_minmax(MINMAXINFO FAR *mm)
{
    int w, h;
    RECT r;
    if (!sized)
        return;
    full_window(&w, &h);
    if (mm->ptMaxSize.x > w) mm->ptMaxSize.x = w;
    if (mm->ptMaxSize.y > h) mm->ptMaxSize.y = h;
    if (mm->ptMaxTrackSize.x > w) mm->ptMaxTrackSize.x = w;
    if (mm->ptMaxTrackSize.y > h) mm->ptMaxTrackSize.y = h;
    if (w <= GetSystemMetrics(SM_CXSCREEN) + 2 * FX && h <= GetSystemMetrics(SM_CYSCREEN) + 2 * FY) {
        GetWindowRect(hwnd, &r);
        mm->ptMaxPosition.x = r.left;
        mm->ptMaxPosition.y = r.top;
    }
}

/* a maximised window no bigger than the DOS screen needs (3.1, DB1:
   80 x 25 maximises to 648 x 328, 80 x 50 to 648 x 428, the 10 x 18 font
   to 648 x 478 with both scroll bars, 640 x 480 graphics to 648 x 488):
   the client area without scroll bars no larger than the DOS screen */
static void trim_maximised(void)
{
    RECT r;
    int w, h, nw, nh;
    GetWindowRect(hwnd, &r);
    w = nw = r.right - r.left;
    h = nh = r.bottom - r.top;
    if (w - 2 * FX > scrw) nw = scrw + 2 * FX;
    if (h - 2 * FY - CAP > scrh) nh = scrh + 2 * FY + CAP;
    if (nw != w || nh != h)
        SetWindowPos(hwnd, NULL, 0, 0, nw, nh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

/* scroll bars: shown where the client area is smaller than the DOS
   screen, their ranges in pixels, rounded up to whole character cells
   (3.1, DB1: a 608 x 157 client on 640 x 300 has 0-32 and 0-144); in
   graphics modes the cells of the font for 80 x 25 (3.1: 640 x 480 in a
   428 x 121 client 0-216 and 0-360, a line down 12, a page 120) */
static int cell_w(void) { return eps.FntWid ? eps.FntWid : (eps.DefFont.width ? eps.DefFont.width : 8); }
static int cell_h(void) { return eps.FntHgt ? eps.FntHgt : (eps.DefFont.height ? eps.DefFont.height : 12); }

static int round_up(int v, int c)
{
    return (v + c - 1) / c * c;
}

static BOOL has_bars(void)
{
    DWORD st = GetWindowLong(hwnd, GWL_STYLE);
    return (st & (WS_HSCROLL | WS_VSCROLL)) != 0;
}

static void scroll_ranges(void)
{
    RECT r;
    int cw, ch, hmax, vmax;
    BOOL hb, vb;
    if (IsIconic(hwnd))
        return;
    GetWindowRect(hwnd, &r);
    /* the client area without scroll bars */
    cw = r.right - r.left - 2 * FX;
    ch = r.bottom - r.top - 2 * FY - (CAP - GetSystemMetrics(SM_CYBORDER));
    hb = cw < scrw;
    vb = ch - (hb ? HS : 0) < scrh;
    if (vb && !hb)
        hb = cw - VS < scrw;
    if (hb) ch -= HS;
    if (vb) cw -= VS;
    hmax = hb ? round_up(scrw - cw, cell_w()) : 0;
    vmax = vb ? round_up(scrh - ch, cell_h()) : 0;
    if ((int)eps.ColOrg > hmax || (int)eps.RowOrg > vmax) {
        /* (the window grew: what it shows moves, all of it repainted) */
        if ((int)eps.ColOrg > hmax) eps.ColOrg = hmax;
        if ((int)eps.RowOrg > vmax) eps.RowOrg = vmax;
        InvalidateRect(hwnd, NULL, FALSE);
    }
    SetScrollRange(hwnd, SB_HORZ, 0, hmax, FALSE);
    SetScrollPos(hwnd, SB_HORZ, eps.ColOrg, TRUE);
    SetScrollRange(hwnd, SB_VERT, 0, vmax, FALSE);
    SetScrollPos(hwnd, SB_VERT, eps.RowOrg, TRUE);
}

static void paint_font(void)
{
    int w = scrw, h = scrh;
    SetPaintFnt(&eps, (int __far *)&w, (int __far *)&h);
    if (w > 0 && h > 0 && (w != scrw || h != scrh || !sized)) {
        scrw = w;
        scrh = h;
        sized = TRUE;
        scroll_ranges();
        InvalidateRect(hwnd, NULL, TRUE);
    }
}

/* ---- the control menu (3.1: GetSystemMenu, its own texts for the
   standard items, without accelerators, then the Edit popup (its MENU
   resource 500), Settings and Fonts appended: w16's import trace of
   Windows 3.1's WINOA386) ---- */
static void build_menu(void)
{
    static const UINT std[] = { SC_RESTORE, SC_MOVE, SC_SIZE, SC_MINIMIZE, SC_MAXIMIZE, SC_CLOSE };
    HMENU m = GetSystemMenu(hwnd, FALSE);
    HMENU e = LoadMenu(hinst, MAKEINTRESOURCE(IDM_EDIT));
    char edit[16], t[40];
    int i;
    LoadString(hinst, IDS_EDIT, edit, sizeof edit);
    for (i = 0; i < 6; i++) {
        LoadString(hinst, std[i], t, sizeof t);
        ModifyMenu(m, std[i], MF_BYCOMMAND | MF_STRING, std[i], t);
    }
    if (e)
        AppendMenu(m, MF_POPUP, (UINT)e, edit);
    LoadString(hinst, IDM_SETTINGS, t, sizeof t);
    AppendMenu(m, MF_STRING, IDM_SETTINGS, t);
    LoadString(hinst, IDM_FONTS, t, sizeof t);
    AppendMenu(m, MF_STRING, IDM_FONTS, t);
}

/* the items' states when the menu opens (3.1, DB1): Close grayed while
   the program runs unless the PIF allows it; Copy only with something
   marked; Paste not while marking; Scroll only with scroll bars and not
   while marking; a maximised window smaller than the screen can be
   moved (USER grays Move for every maximised window) */
static BOOL selection;                  /* something marked (Mark) */

static void init_menu(void)
{
    HMENU m = GetSystemMenu(hwnd, FALSE);
    RECT r;
    BOOL win = windowed && !IsIconic(hwnd);
    EnableMenuItem(m, SC_CLOSE, (allowclose || ended) ? MF_ENABLED : MF_GRAYED);
    /* (Ctrl+Esc is the program's: the PIF's Reserve Shortcut Keys) */
    EnableMenuItem(m, SC_TASKLIST, (cblk.flags[1] & 0x08) ? MF_GRAYED : MF_ENABLED);
    EnableMenuItem(m, IDM_SETTINGS, ended ? MF_GRAYED : MF_ENABLED);
    EnableMenuItem(m, IDM_COPY, (emode == EM_MARK && selection) ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_PASTE, emode != EM_NONE || paste_mem || ended ? MF_GRAYED : MF_ENABLED);
    EnableMenuItem(m, IDM_SCROLL, (win && emode != EM_MARK && has_bars()) ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_MARK, win && emode != EM_SCROLL ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_FONTS, win ? MF_ENABLED : MF_GRAYED);
    if (IsZoomed(hwnd)) {
        GetWindowRect(hwnd, &r);
        if (r.right - r.left < GetSystemMetrics(SM_CXSCREEN) + 2 * FX ||
            r.bottom - r.top < GetSystemMetrics(SM_CYSCREEN) + 2 * FY)
            EnableMenuItem(m, SC_MOVE, MF_ENABLED);
    }
}

/* the caption: the title, with "Mark " or "Scroll " before it in those
   modes (3.1, DB1: "Scroll MS-DOS Prompt", "Mark MS-DOS Prompt") */
static void set_caption(void)
{
    char t[64], p[16];
    if (emode == EM_NONE && !paste_mem) {
        SetWindowText(hwnd, title);
        return;
    }
    LoadString(hinst, emode == EM_MARK ? (mk_select ? IDS_SELECT : IDS_MARK) : emode == EM_SCROLL ? IDS_SCROLL : IDS_PASTE,
               p, sizeof p);
    wsprintf(t, "%s %s", (LPSTR)p, (LPSTR)title);
    SetWindowText(hwnd, t);
}

/* full screen -> window (Alt+Enter: event 414h; 3.1's order of calls) */
static void to_window(LPARAM rec)
{
    focus(sysvm, rec);
    get_state();
    cblk.flags[0] |= 0x04;
    set_state();
    windowed = TRUE;
    eps.EPStatusFlags |= EPS_WINDOWED;
    eps.EPStatusFlags &= ~EPS_STATEVALID;
    paint_font();
    ShowWindow(hwnd, SW_SHOWNORMAL);
    /* sized for the DOS screen the first time; later the window it had
       (3.1: GV1's 640 x 480 screen sent full screen and back came to the
       632 x 344 window the 80 x 25 prompt had had) */
    if (!was_windowed)
        window_size();
    was_windowed = TRUE;
    apply_dosapp();
    scroll_ranges();
    CursorOn(&eps);
    InvalidateRect(hwnd, NULL, TRUE);
    handback(rec);
    if (GetActiveWindow() == hwnd)
        focus(vm, 0);
}

/* window -> full screen (Alt+Enter in the window) */
static void to_full(LPARAM rec)
{
    focus(sysvm, rec);
    get_state();
    cblk.flags[0] &= ~0x04;
    set_state();
    windowed = FALSE;
    eps.EPStatusFlags &= ~EPS_WINDOWED;
    CursorOff(&eps);
    handback(rec);
    ShowWindow(hwnd, SW_SHOWMINNOACTIVE);
    focus(vm, (DWORD)(WORD)&cblk);
}

static BOOL no_window;                  /* the "cannot run in a window" box is up */

/* a windowed VM's screen changed (event 41Ah) */
/* ---- Program Manager's answers about the program it started (3.1's
   WINOA386, w16's import trace of it and DB1's DDE questions, ARCHITECTURE.md
   12.11): right after its window is made it broadcasts WM_DDE_INITIATE
   (app "SHELL", topic "APPPROPERTIES"), takes the first server whose ACK
   names that topic, posts it WM_DDE_REQUEST for GETICON, GETDESCRIPTION
   and GETWORKINGDIR with its instance handle as the format word (Program
   Manager answers the instance an item of its started), takes the DDE
   messages that come in a loop of PeekMessage, then posts
   WM_DDE_TERMINATE and deletes its atoms. Program Manager's data (status
   3000h, CF_TEXT): GETICON the icon (+4 width, +6 height, +8 planes, +9
   bits per pixel, +0Ah the AND mask's offset, +0Eh the XOR image's, from
   the block's start; CreateIcon makes it), GETDESCRIPTION the item's
   description (the window's title then), GETWORKINGDIR its working
   directory. A program started otherwise (File > Run) gets NACKs. ---- */
static const char *const dde_names[5] = { "SHELL", "APPPROPERTIES", "GETICON", "GETDESCRIPTION", "GETWORKINGDIR" };
static ATOM dde_atom[5];
static HWND dde_srv;
static int dde_answers;
static BOOL dde_asking;

static void dde_data(LPARAM lp)
{
    HGLOBAL h = (HGLOBAL)LOWORD(lp);
    ATOM item = (ATOM)HIWORD(lp);
    BYTE FAR *d = h ? (BYTE FAR *)GlobalLock(h) : NULL;
    WORD status;
    if (!d)
        return;
    status = *(WORD FAR *)d;
    if (item == dde_atom[2] && GlobalSize(h) >= 18) {
        DWORD oa = *(DWORD FAR *)(d + 10), ox = *(DWORD FAR *)(d + 14);
        if (oa < GlobalSize(h) && ox < GlobalSize(h)) {
            HICON i = CreateIcon(hinst, *(WORD FAR *)(d + 4), *(WORD FAR *)(d + 6), d[8], d[9],
                                 d + (WORD)oa, d + (WORD)ox);
            if (i)
                box_icon = i;
        }
    } else if (item == dde_atom[3] && d[4]) {
        lstrcpyn(title, (LPCSTR)(d + 4), sizeof title);
        SetWindowText(hwnd, title);
    } else if (item == dde_atom[4])
        lstrcpyn(dde_dir, (LPCSTR)(d + 4), sizeof dde_dir);
    GlobalUnlock(h);
    if (status & 0x8000)                /* fAckReq */
        PostMessage(dde_srv, WM_DDE_ACK, (WPARAM)hwnd, MAKELONG(0x8000, item));
    if (status & 0x2000)                /* fRelease */
        GlobalFree(h);
}

static void dde_message(UINT msg, WPARAM wp, LPARAM lp)
{
    char t[20];
    if (!dde_asking)
        return;
    if (msg == WM_DDE_ACK && !dde_srv) {
        /* an answer to the INITIATE: the topic must be ours */
        if (HIWORD(lp) && GlobalGetAtomName((ATOM)HIWORD(lp), t, sizeof t)) {
            AnsiUpper(t);
            if (!lstrcmp(t, dde_names[1]))
                dde_srv = (HWND)wp;
        }
    } else if ((HWND)wp == dde_srv && msg == WM_DDE_DATA) {
        dde_data(lp);
        dde_answers++;
    } else if ((HWND)wp == dde_srv && msg == WM_DDE_ACK)
        dde_answers++;                  /* (a NACK: our own icon stays) */
}

static void dde_ask(void)
{
    MSG m;
    int i, n;
    for (i = 0; i < 5; i++)
        dde_atom[i] = GlobalAddAtom(dde_names[i]);
    dde_srv = 0;
    dde_answers = 0;
    dde_asking = TRUE;
    SendMessage((HWND)0xFFFF, WM_DDE_INITIATE, (WPARAM)hwnd, MAKELONG(dde_atom[0], dde_atom[1]));
    if (dde_srv) {
        for (i = 2; i < 5; i++)
            PostMessage(dde_srv, WM_DDE_REQUEST, (WPARAM)hwnd, MAKELONG((WORD)hinst, dde_atom[i]));
        /* (3.1: about 16 rounds of PeekMessage for the DDE messages) */
        for (n = 0; n < 64 && dde_answers < 3; n++)
            while (PeekMessage(&m, hwnd, WM_DDE_FIRST, WM_DDE_LAST, PM_REMOVE)) {
                TranslateMessage(&m);
                DispatchMessage(&m);
            }
        PostMessage(dde_srv, WM_DDE_TERMINATE, (WPARAM)hwnd, 0);
    }
    dde_asking = FALSE;
    for (i = 0; i < 5; i++)
        GlobalDeleteAtom(dde_atom[i]);
}

static void paint_rects(const RECT *rc);

static void update(LPARAM rec)
{
    DWORD f;
    HDC dc;
    if (!windowed || IsIconic(hwnd)) {
        handback(rec);
        return;
    }
    *(WORD *)(eps_area.b + EPS_EVENT) = WM_SHELL_DISP;
    *(WORD *)(eps_area.b + EPS_EVENT + 2) = 0;
    *(DWORD *)(eps_area.b + EPS_EVENT + 4) = rec;
    f = GetDisplayUpd(&eps, 0, rec);
    if (eps.state.mode == 0x13 && !no_window) {
        /* 320 x 200 in 256 colours (Windows 3.1: "This application cannot
           run in a window due to the way it uses the display. ...", then
           the box full screen; system modal: 3.1 passes 1030h, its import
           trace) */
        no_window = TRUE;
        GrbUnLockApp(&eps);
        handback(rec);
        message(IDS_NOWINDOW, MB_OK | MB_ICONEXCLAMATION | MB_SYSTEMMODAL);
        if (running && !ended && windowed)
            to_full(0);
        no_window = FALSE;
        return;
    }
    if (LOWORD(f) & (fDisp_Ctlr | fDisp_VRAM)) {
        dc = GetDC(hwnd);
        eps.ps.hdc = dc;
        /* the whole client area: the grabber paints what changed within
           rcPaint, which the last WM_PAINT had left at its own rectangle
           (typed characters outside it were never painted) */
        GetClientRect(hwnd, &eps.ps.rcPaint);
        eps.EPStatusFlags &= ~EPS_STATEVALID;      /* (3.1, GR3) */
        paint_font();
        paint_font();                   /* (3.1: SetPaintFnt twice, GR3) */
        if (fresh) {
            window_size();
            was_windowed = TRUE;
            apply_dosapp();
            scroll_ranges();
            CursorOn(&eps);
            GetClientRect(hwnd, &eps.ps.rcPaint);
        }
        paint_rects(&eps.ps.rcPaint);
        UpdateScreen(&eps, 0, rec);
        ReleaseDC(hwnd, dc);
        CursorPosit(&eps);
    } else {
        GrbUnLockApp(&eps);
        if (LOWORD(f) & fDisp_Curs)
            CursorPosit(&eps);
    }
    handback(rec);
    if (fresh) {
        fresh = FALSE;
        InvalidateRect(hwnd, NULL, FALSE);
    }
    if (LOWORD(f) & fDisp_Curs)
        track_cursor();
}

/* the program has ended (event 418h) */
/* the VM goes (function 4) and the window with it */
static BOOL inactive;                   /* ended, kept: close window on exit off */
static int exit_code;                   /* the task's: the DOS program's, or why it did not start */

static void destroy_vm(void)
{
    shell_call(4, 1, vm, 0, 0xB0, 0);
    if (windowed) {
        CursorOff(&eps);
        windowed = FALSE;
    }
    ScreenFree(&eps);
    DestroyWindow(hwnd);
}

static void program_ended(LPARAM rec)
{
    write_dosapp();
    ended = TRUE;
    focus(sysvm, rec);
    clip_end();
    get_state();
    exit_code = LOBYTE(LOWORD(shell_call(0x16, 0, 0, 0, (DWORD)(WORD)hwnd, rec)->ecx));
    handback(rec);
    if (!(cblk.flags[3] & 0x40)) {
        /* close window on exit off (the PIF's 63h 10h clear; block +03h):
           Windows 3.1's WINOA386 keeps the VM and shows its screen in a
           window titled "(Inactive TITLE)" until the user closes it, with
           SHELL 6 (AX 0, CX 47h), 6 (CX FFFFh), 7 (4) (tests/pifread.sh
           ednoclose, VXS.386); then function 4 */
        char t[48];
        inactive = TRUE;
        cblk.flags[0] |= 0x04;
        set_state();
        wsprintf(t, "(Inactive %s)", (LPSTR)title);
        SetWindowText(hwnd, t);
        if (!windowed) {
            windowed = TRUE;
            eps.EPStatusFlags |= EPS_WINDOWED;
            eps.EPStatusFlags &= ~EPS_STATEVALID;
            paint_font();
        }
        ShowWindow(hwnd, SW_SHOWNORMAL);
        window_size();
        scroll_ranges();
        InvalidateRect(hwnd, NULL, TRUE);
        focus(sysvm, 0);                /* (3.1: function 5 last) */
        return;
    }
    shell_call(4, 1, vm, 0, 0xB0, 0);
    if (windowed) {
        CursorOff(&eps);
        windowed = FALSE;
    }
    ScreenFree(&eps);
    DestroyWindow(hwnd);
}

/* a switching key took the user out of the full-screen VM (event 41Eh):
   SHELL tells which (10h), and Windows gets the focus */
/* the next window in Windows' switching order after w (top-level,
   visible, titled, not owned), wrapping round; NULL if none */
static HWND next_window(HWND w)
{
    HWND d = GetDesktopWindow(), c, first = GetWindow(d, GW_CHILD);
    int pass;
    c = w ? GetWindow(w, GW_HWNDNEXT) : first;
    for (pass = 0; pass < 2; pass++) {
        for (; c; c = GetWindow(c, GW_HWNDNEXT))
            if (IsWindowVisible(c) && !GetWindow(c, GW_OWNER) &&
                !(GetWindowLong(c, GWL_STYLE) & WS_CHILD) && GetWindowTextLength(c))
                return c;
        c = first;
    }
    return NULL;
}

/* a switching key took the user out of the full-screen VM (event 41Eh).
   Windows 3.1 (VXS.386, Alt+Tab and Alt+Esc from the MS-DOS Prompt):
   WINOA386 offers SHELL the windows in switching order, each with its
   title (function 10h: EBX FFFFFFFFh for a Windows window, else the
   window's VM; ECX the window; DS:SI a block whose title at +1Ch ES:DI
   points to, its dwords 0Fh 9 0Fh 0 0Fh 0Fh 0 as 3.1's). SHELL shows the
   title full screen while Alt is held: EAX 1 back for "the next one"
   (Tab again), EAX 0 with ECX (and EBX) the window chosen. Alt+Esc: the
   first answer is EAX 0. Then function 0Ch with EAX 1 (the System VM
   gets the focus) and the chosen window is activated. */
#pragma pack(1)
static struct { DWORD d[7]; char title[80]; } swblk = { { 0x0F, 9, 0x0F, 0, 0x0F, 0x0F, 0 } };
#pragma pack()

static void switched(LPARAM rec)
{
    HWND c = hwnd, chosen = NULL;
    VREGS *r;
    DWORD t0 = GetTickCount();
    /* EAX 1 comes back at once while Alt is held (Microsoft's SHELL, VXS:
       3.1's WINOA386 asked again about 170 ms later): the next window is
       offered after a pause in which other tasks run. UNVERIFIED how 3.1
       tells "Tab again" from "still held"; at most 30 s */
    while (GetTickCount() - t0 < 30000L) {
        c = next_window(c);
        if (!c)
            break;
        GetWindowText(c, swblk.title, sizeof swblk.title);
        r = shell_call(0x10, 0, c == hwnd ? vm : (GetClassWord(c, GCW_HMODULE) == GetClassWord(hwnd, GCW_HMODULE) ?
                       GetWindowLong(c, 0) : 0xFFFFFFFFL),
                       (DWORD)(WORD)c, (DWORD)(WORD)&swblk, (DWORD)(WORD)swblk.title);
        if (LOWORD(r->eax) != 1) {
            chosen = (HWND)LOWORD(r->ecx);
            break;
        }
        {
            DWORD t = GetTickCount();
            MSG m;
            while (GetTickCount() - t < 150)
                PeekMessage(&m, NULL, 0, 0, PM_NOREMOVE);
        }
    }
    shell_call(0x0C, 1, 0, 0, 0, rec);
    if (!chosen || !IsWindow(chosen))
        chosen = next_window(hwnd);
    if (chosen == hwnd)
        focus(vm, (DWORD)(WORD)&cblk);  /* back to the box itself */
    else if (chosen) {
        if (IsIconic(chosen) && GetClassWord(chosen, GCW_HMODULE) != GetClassWord(hwnd, GCW_HMODULE))
            ShowWindow(chosen, SW_RESTORE);
        SetActiveWindow(chosen);
        if (is_box(chosen))
            PostMessage(chosen, WM_START, 1, 0);
    }
}

/* what to paint, filled in before PaintScreen and UpdateScreen as 3.1's
   WINOA386 does (GR3: a window painted whole, scrolled and uncovered;
   before UpdateScreen always for the whole client area): PGVDRect the
   rectangle in screen pixels (rc plus ColOrg and RowOrg), PTVDRect its
   cells (left and top rounded down, right and bottom up), TDXpos and
   TDYpos where those cells begin in the client area. Microsoft's VGA.3GR
   paints within PTVDRect: without it, it painted nothing at the first
   paint (the black window) and only a part of later changes */
static void paint_rects(const RECT *rc)
{
    int cw = cell_w(), ch = cell_h();
    eps.PGVDRect.l = rc->left + eps.ColOrg;
    eps.PGVDRect.t = rc->top + eps.RowOrg;
    eps.PGVDRect.r = rc->right + eps.ColOrg;
    eps.PGVDRect.b = rc->bottom + eps.RowOrg;
    eps.PTVDRect.l = eps.PGVDRect.l / cw;
    eps.PTVDRect.t = eps.PGVDRect.t / ch;
    eps.PTVDRect.r = (eps.PGVDRect.r + cw - 1) / cw;
    eps.PTVDRect.b = (eps.PGVDRect.b + ch - 1) / ch;
    eps.TDXpos = eps.PTVDRect.l * cw - eps.ColOrg;
    eps.TDYpos = eps.PTVDRect.t * ch - eps.RowOrg;
}

static void paint(void)
{
    PAINTSTRUCT ps;
    BeginPaint(hwnd, &ps);
    /* the icon: the class has none, WINOA386 draws it (3.1's import
       trace: the desktop behind it through DefWindowProc's
       WM_ICONERASEBKGND, then DrawIcon at 0,0 with Program Manager's icon,
       or its own; WM_ERASEBKGND is left alone meanwhile) */
    if (IsIconic(hwnd)) {
        DefWindowProc(hwnd, WM_ICONERASEBKGND, (WPARAM)ps.hdc, 0);
        if (box_icon)
            DrawIcon(ps.hdc, 0, 0, box_icon);
    }
    /* (a box windowed from the start: nothing painted before the VM's
       first display event, as Windows 3.1's WINOA386, whose first
       WM_PAINT is BeginPaint and EndPaint alone; a PaintScreen before
       the VM had set its mode left the screen black, the events after it
       bringing only what changed) */
    if (windowed && !IsIconic(hwnd) && !fresh) {
        eps.ps = ps;
        TranslateWinToFScreen(&eps);
        GetDisplayUpd(&eps, 0xFFFF, 0);
        /* (3.1: the state taken again at the first paint, GR3) */
        if (!(eps.EPStatusFlags & EPS_PAINTED))
            eps.EPStatusFlags &= ~EPS_STATEVALID;
        paint_font();
        paint_rects(&ps.rcPaint);
        PaintScreen(&eps);
        eps.EPStatusFlags |= EPS_PAINTED;
    }
    EndPaint(hwnd, &ps);
}

/* scrolling: a line is a character cell, a page the client area in
   whole cells (3.1, DB1: 120 in 121 rows of 8-pixel cells), the thumb
   in pixels; SetScrollPos, then ScrollWindow and UpdateWindow (w16's
   import trace of 3.1's WINOA386) */
static void do_scroll(int bar, WORD code, int pos)
{
    RECT c;
    int min, max, page, *cur, old, cell;
    GetClientRect(hwnd, &c);
    GetScrollRange(hwnd, bar, &min, &max);
    if (bar == SB_HORZ) {
        cur = (int *)&eps.ColOrg;
        cell = cell_w();
        page = c.right / cell * cell;
    } else {
        cur = (int *)&eps.RowOrg;
        cell = cell_h();
        page = c.bottom / cell * cell;
    }
    if (page < cell)
        page = cell;
    old = *cur;
    switch (code) {
    case SB_LINEUP: *cur -= cell; break;
    case SB_LINEDOWN: *cur += cell; break;
    case SB_PAGEUP: *cur -= page; break;
    case SB_PAGEDOWN: *cur += page; break;
    case SB_THUMBTRACK:                 /* (in text modes, a cell at a time) */
        if (eps.state.mode > 3 && eps.state.mode != 7) return;
        pos = pos / cell * cell;
    case SB_THUMBPOSITION: *cur = pos; break;
    case SB_TOP: *cur = 0; break;
    case SB_BOTTOM: *cur = max; break;
    default: return;
    }
    if (*cur > max) *cur = max;
    if (*cur < 0) *cur = 0;
    if (*cur != old) {
        UpdateWindow(hwnd);
        SetScrollPos(hwnd, bar, *cur, TRUE);
        if (bar == SB_HORZ)
            ScrollWindow(hwnd, old - *cur, 0, NULL, NULL);
        else
            ScrollWindow(hwnd, 0, old - *cur, NULL, NULL);
        UpdateWindow(hwnd);
        CursorPosit(&eps);
    }
}

/* the VM's cursor kept in view (3.1, DB1: the cursor's row moved out of
   the window brings that row to the top, its column to the left edge) */
static void track_cursor(void)
{
    RECT c;
    int x, y, cw = cell_w(), ch = cell_h(), min, max;
    if (!eps.FntWid || !eps.FntHgt || emode != EM_NONE || IsIconic(hwnd))
        return;
    GetClientRect(hwnd, &c);
    x = eps.state.curx * cw;
    y = eps.state.cury * ch;
    if (y < (int)eps.RowOrg || y + ch > (int)eps.RowOrg + c.bottom) {
        GetScrollRange(hwnd, SB_VERT, &min, &max);
        if (max > 0)
            do_scroll(SB_VERT, SB_THUMBPOSITION, y > max ? max : y);
    }
    if (x < (int)eps.ColOrg || x + cw > (int)eps.ColOrg + c.right) {
        GetScrollRange(hwnd, SB_HORZ, &min, &max);
        if (max > 0)
            do_scroll(SB_HORZ, SB_THUMBPOSITION, x > max ? max : x);
    }
}

/* ---- Edit > Scroll: the keys scroll the window (3.1, DB1: Up and Down
   a row, Left and Right a column, Page Up and Page Down a page down,
   Home and End to the left and right end; Ctrl changes nothing; Esc
   ends it) ---- */
/* ---- Edit > Mark and Copy (3.1's calls of the grabber, GR3: docs/notes/
   grabber-handover.md "Call sequences"): Mark is BeginSelection at the
   window's corner and CursorOff, a block cursor (WINOA386 inverts the
   cells itself: the grabber's InvertSelection only answers); an arrow
   moves it (KeySelection with 0, EndSelection, BeginSelection there);
   Shift and an arrow marks (KeySelection with 1, AdjustInitEndPt the
   first time, the old block inverted back, ConsSelecRec, MakeSelctRect,
   the new block inverted); Enter copies (RenderSelection(-1, 0) gives
   the clipboard's format and data: CF_OEMTEXT, a bitmap in graphics),
   then ConsSelecRec, the block inverted back, EndSelection, CursorOn.
   SHELL's status gets 10h while marking (3.1: function 6 with AX 0, CX
   FFFFh, then 7 with 14h; 4 again after) ---- */
static int mk_x0, mk_y0, mk_x1, mk_y1;  /* the anchor and the end cell's corner, screen pixels */
static BOOL mk_shown;

static void mk_invert(void)
{
    HDC dc;
    RECT r;
    int cw = cell_w(), ch = cell_h();
    r.left = (mk_x0 < mk_x1 ? mk_x0 : mk_x1) - (int)eps.ColOrg;
    r.top = (mk_y0 < mk_y1 ? mk_y0 : mk_y1) - (int)eps.RowOrg;
    r.right = (mk_x0 > mk_x1 ? mk_x0 : mk_x1) + cw - (int)eps.ColOrg;
    r.bottom = (mk_y0 > mk_y1 ? mk_y0 : mk_y1) + ch - (int)eps.RowOrg;
    dc = GetDC(hwnd);
    InvertRect(dc, &r);
    ReleaseDC(hwnd, dc);
    mk_shown = !mk_shown;
}

static void mk_status(BOOL on)
{
    get_state();
    if (on) cblk.flags[0] |= 0x10; else cblk.flags[0] &= ~0x10;
    set_state();
    cblk.flags[0] &= ~0x10;
}

static void mark_begin(void)
{
    DWORD p;
    mk_shown = FALSE;
    mk_x0 = mk_x1 = (int)eps.ColOrg / cell_w() * cell_w();
    mk_y0 = mk_y1 = (int)eps.RowOrg / cell_h() * cell_h();
    p = BeginSelection(&eps, mk_y0, mk_x0);
    (void)p;
    CursorOff(&eps);
    mk_invert();
    mk_status(TRUE);
}

static void mark_end(BOOL copy)
{
    if (copy) {
        DWORD r = RenderSelection(&eps, 0xFFFF, 0);
        if (LOWORD(r) && OpenClipboard(hwnd)) {
            EmptyClipboard();
            SetClipboardData(HIWORD(r), (HANDLE)LOWORD(r));
            CloseClipboard();
        }
    }
    ConsSelecRec(&eps);
    InvertSelection(&eps);
    if (mk_shown)
        mk_invert();
    EndSelection(&eps);
    CursorOn(&eps);
    mk_status(FALSE);
}

static void mark_key(WORD vk)
{
    int way;
    DWORD p;
    BOOL shift = GetKeyState(VK_SHIFT) < 0;
    switch (vk) {
    case VK_RIGHT: way = 0; break;
    case VK_LEFT: way = 1; break;
    case VK_DOWN: way = 2; break;
    case VK_UP: way = 3; break;
    default: return;
    }
    if (!shift) {
        p = KeySelection(&eps, 0, way);
        if (mk_shown)
            mk_invert();
        EndSelection(&eps);
        mk_x0 = mk_x1 = LOWORD(p);
        mk_y0 = mk_y1 = HIWORD(p);
        BeginSelection(&eps, mk_y0, mk_x0);
        selection = FALSE;
        mk_invert();
        return;
    }
    p = KeySelection(&eps, 1, way);
    if (!selection)
        AdjustInitEndPt(&eps, mk_y0, mk_x0);
    InvertSelection(&eps);
    if (mk_shown)
        mk_invert();
    ConsSelecRec(&eps);
    /* the end point the grabber gives is the far corner of the end cell */
    mk_x1 = (int)LOWORD(p) - cell_w();
    mk_y1 = (int)HIWORD(p) - cell_h();
    if (!selection) {
        mk_x1 = mk_x0 + (way == 0 ? cell_w() : way == 1 ? -cell_w() : 0);
        mk_y1 = mk_y0 + (way == 2 ? cell_h() : way == 3 ? -cell_h() : 0);
    }
    if (mk_x1 < 0) mk_x1 = 0;
    if (mk_y1 < 0) mk_y1 = 0;
    if (mk_x1 > scrw - cell_w()) mk_x1 = scrw - cell_w();
    if (mk_y1 > scrh - cell_h()) mk_y1 = scrh - cell_h();
    MakeSelctRect(&eps, mk_y1 + cell_h(), mk_x1 + cell_w());
    InvertSelection(&eps);
    mk_invert();
    selection = TRUE;
}

/* ---- Mark with the mouse (3.1, tests/scripts/woaobs/woamouse.txt: a
   drag outside Mark mode does nothing; in Mark mode the left button
   makes the caption "Select ..." and takes away the block cursor, the
   selection starting at the cell under the pointer and following it while
   the button is down; it stays when the button is let go (the caption
   too), a new press starts another, Enter copies it). The grabber is
   called as for the keyboard's marking. UNVERIFIED: what 3.1 shows of
   the selection while dragging, scrolling at the window's edge ---- */
static void mouse_cell(LPARAM lp, int *x, int *y)
{
    int cw = cell_w(), ch = cell_h();
    int px = (int)(short)LOWORD(lp) + (int)eps.ColOrg, py = (int)(short)HIWORD(lp) + (int)eps.RowOrg;
    if (px < 0) px = 0;
    if (py < 0) py = 0;
    if (px > scrw - 1) px = scrw - 1;
    if (py > scrh - 1) py = scrh - 1;
    *x = px / cw * cw;
    *y = py / ch * ch;
}

static void mark_mouse_down(LPARAM lp)
{
    int x, y;
    mouse_cell(lp, &x, &y);
    if (mk_shown)
        mk_invert();
    EndSelection(&eps);
    mk_x0 = mk_x1 = x;
    mk_y0 = mk_y1 = y;
    BeginSelection(&eps, y, x);
    MakeSelctRect(&eps, y + cell_h(), x + cell_w());
    InvertSelection(&eps);
    mk_invert();
    selection = TRUE;
    mk_drag = TRUE;
    SetCapture(hwnd);
    if (!mk_select) {
        mk_select = TRUE;
        set_caption();
    }
}

static void mark_mouse_move(LPARAM lp)
{
    int x, y;
    mouse_cell(lp, &x, &y);
    if (x == mk_x1 && y == mk_y1)
        return;
    InvertSelection(&eps);
    if (mk_shown)
        mk_invert();
    ConsSelecRec(&eps);
    mk_x1 = x;
    mk_y1 = y;
    MakeSelctRect(&eps, mk_y1 + cell_h(), mk_x1 + cell_w());
    InvertSelection(&eps);
    mk_invert();
}

static void mark_mouse_up(void)
{
    mk_drag = FALSE;
    ReleaseCapture();
}

static void end_mode_copy(BOOL copy)
{
    if (emode == EM_MARK)
        mark_end(copy);
    else if (emode == EM_SCROLL && running && !ended)
        mk_status(FALSE);
}

static void end_mode(void)
{
    if (emode == EM_NONE)
        return;
    end_mode_copy(FALSE);
    if (mk_drag)
        mark_mouse_up();
    emode = EM_NONE;
    selection = FALSE;
    mk_select = FALSE;
    set_caption();
    if (running && !ended && windowed && GetActiveWindow() == hwnd)
        focus(vm, 0);                   /* the keys to the VM again */
}

static void scroll_key(WORD vk)
{
    switch (vk) {
    case VK_UP: do_scroll(SB_VERT, SB_LINEUP, 0); break;
    case VK_DOWN: do_scroll(SB_VERT, SB_LINEDOWN, 0); break;
    case VK_PRIOR: do_scroll(SB_VERT, SB_PAGEUP, 0); break;
    case VK_NEXT: do_scroll(SB_VERT, SB_PAGEDOWN, 0); break;
    case VK_LEFT: do_scroll(SB_HORZ, SB_LINEUP, 0); break;
    case VK_RIGHT: do_scroll(SB_HORZ, SB_LINEDOWN, 0); break;
    case VK_HOME: do_scroll(SB_HORZ, SB_TOP, 0); break;
    case VK_END: do_scroll(SB_HORZ, SB_BOTTOM, 0); break;
    case 'C':                           /* Ctrl+C */
        if (GetKeyState(VK_CONTROL) >= 0) break;
    case VK_ESCAPE:
    case VK_RETURN: end_mode(); break;
    }
}

static void begin_mode(int m)
{
    end_mode();
    mouse_gone();
    emode = m;
    selection = FALSE;
    mk_select = FALSE;
    set_caption();
    if (running && !ended && windowed && focused != sysvm)
        focus(sysvm, 0);                /* the keys to the window */
    if (m == EM_MARK)
        mark_begin();
    else if (running && !ended)
        mk_status(TRUE);                /* (the program waits, its screen stays) */
}

/* Copy (Enter in Mark mode, or Edit > Copy) */
static void copy_mark(void)
{
    if (emode != EM_MARK)
        return;
    end_mode_copy(TRUE);
    if (mk_drag)
        mark_mouse_up();
    emode = EM_NONE;
    selection = FALSE;
    mk_select = FALSE;
    set_caption();
    if (running && !ended && windowed && GetActiveWindow() == hwnd)
        focus(vm, 0);
}

/* ---- Edit > Paste (Windows 3.1's WINOA386: VXSP.386's record of its
   SHELL calls, tests/scripts/woaobs/woapaste*.txt): the clipboard's text
   (CF_OEMTEXT) as keys, an entry of 4 bytes each: the character, the
   scan code of the key that gives it and its shift state (2: Shift),
   e.g. 'a' 61h 1Eh 0, 'C' 43h 2Eh 2, '!' 21h 02h 2, Tab 09h 0Fh 0; CR
   0Dh 1Ch 0 and LF left out; a character no key gives FFh FFFFh after it
   (DOSBox-X's banner box: BAh). Then SHELL 6 (AX 0, CX FFFFh), 7 with
   02h added to the status, 0Fh (EBX the VM, ES:EDI the entries, ECX how
   many, ESI the text's length with its NUL), the caption "Paste TITLE"
   until SHELL's event 41Ch, then 6 and 7 with the status again ---- */
static BOOL paste_bg;                   /* Background was off before */
static void paste_status(BOOL on)
{
    get_state();
    if (on)
        paste_bg = !(cblk.flags[0] & 0x02);
    if (paste_bg) {
        if (on) cblk.flags[0] |= 0x02; else cblk.flags[0] &= ~0x02;
        set_state();
    }
}

static void paste(void)
{
    HANDLE h;
    LPSTR t;
    BYTE FAR *e;
    UINT n, len, i, k;
    VREGS *r;
    if (!running || ended || emode != EM_NONE || paste_mem || !OpenClipboard(hwnd))
        return;
    h = GetClipboardData(CF_OEMTEXT);
    t = h ? GlobalLock(h) : NULL;
    if (!t) {
        CloseClipboard();
        message(IDS_NOTEXT, MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    len = lstrlen(t);
    for (n = i = 0; i < len; i++)
        if (t[i] != '\n' || !i || t[i - 1] != '\r')
            n++;
    paste_mem = n ? GlobalAlloc(GMEM_FIXED, (DWORD)n * 4) : 0;
    e = paste_mem ? (BYTE FAR *)GlobalLock(paste_mem) : NULL;
    if (!e) {
        if (paste_mem) GlobalFree(paste_mem);
        paste_mem = 0;
        GlobalUnlock(h);
        CloseClipboard();
        return;
    }
    for (i = k = 0; i < len; i++) {
        BYTE c = (BYTE)t[i];
        char a[2];
        int v;
        if (c == '\n' && i && t[i - 1] == '\r')
            continue;                   /* (the line's end is CR's key) */
        a[0] = (char)c;
        a[1] = 0;
        OemToAnsi(a, a);
        v = c == '\r' ? VK_RETURN : VkKeyScan((BYTE)a[0]);
        e[k * 4] = c;
        /* a key with Ctrl or Alt, or none: no key (UNVERIFIED for Ctrl
           and Alt: 3.1's values for them were not seen) */
        if (v == -1 || (HIBYTE(v) & 0x06)) {
            e[k * 4 + 1] = 0xFF;
            e[k * 4 + 2] = 0xFF;
            e[k * 4 + 3] = 0xFF;
        } else {
            e[k * 4 + 1] = (BYTE)MapVirtualKey(LOBYTE(v), 0);
            e[k * 4 + 2] = (BYTE)((HIBYTE(v) & 1) ? 2 : 0);
            e[k * 4 + 3] = 0;
        }
        k++;
    }
    GlobalUnlock(h);
    CloseClipboard();
    set_caption();
    paste_status(TRUE);
    sr.eax = 0;
    sr.ebx = vm;
    sr.ecx = n;
    sr.edx = 0x0F;
    sr.esi = len + 1;
    sr.edi = 0;
    sr.es = HIWORD((DWORD)e);
    vxd_call(shell, &sr);
    r = &sr;
    if (LOWORD(r->eax) != 0)
        pasted();                       /* (refused: as if done) */
}

/* the paste is done (event 41Ch) */
static void pasted(void)
{
    if (paste_mem) {
        GlobalUnlock(paste_mem);
        GlobalFree(paste_mem);
        paste_mem = 0;
    }
    set_caption();
    if (running && !ended) {
        paste_status(FALSE);
    }
}

/* the VM's program ended by the user (Settings' Terminate, Close with
   Allow Close When Active): the VM goes as when its program ends
   (SHELL function 4, which stops a VM still running) */
static void destroy_vm(void);

static void terminate_vm(void)
{
    if (!running || ended)
        return;
    clip_end();
    ended = TRUE;
    focus(sysvm, 0);
    destroy_vm();
}

/* ---- Settings (3.1's template 4; w16's import trace of 3.1's
   WINOA386: CheckRadioButton(5, 6), CheckDlgButton 9 and 8, the two
   priorities with SetDlgItemInt, the title; a number that is not one
   (or over 10000) beeps and its old value comes back; OK reads the
   buttons and the numbers and ends the dialog) ---- */
#ifndef STM_SETICON
#define STM_SETICON (WM_USER + 0)
#endif

static void check_prio(HWND h, int id, WORD old)
{
    BOOL ok;
    UINT v = GetDlgItemInt(h, id, &ok, FALSE);
    if (!ok || v > 10000) {
        MessageBeep(MB_ICONEXCLAMATION);
        SetDlgItemInt(h, id, old, FALSE);
    }
}

BOOL FAR PASCAL SettingsProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_INITDIALOG:
        CheckRadioButton(h, IDC_WINDOW, IDC_FULLSCREEN, windowed ? IDC_WINDOW : IDC_FULLSCREEN);
        CheckDlgButton(h, IDC_EXCLUSIVE, (cblk.flags[0] & 0x01) != 0);
        CheckDlgButton(h, IDC_BACKGROUND, (cblk.flags[0] & 0x02) != 0);
        SetDlgItemInt(h, IDC_FGPRIO, prio_fg, FALSE);
        SetDlgItemInt(h, IDC_BGPRIO, prio_bg, FALSE);
        SetWindowText(h, title);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_WINDOW:
        case IDC_FULLSCREEN:
            CheckRadioButton(h, IDC_WINDOW, IDC_FULLSCREEN, wp);
            return TRUE;
        case IDC_EXCLUSIVE:
        case IDC_BACKGROUND:
            CheckDlgButton(h, wp, !IsDlgButtonChecked(h, wp));
            return TRUE;
        case IDC_FGPRIO:
        case IDC_BGPRIO:
            if (HIWORD(lp) == EN_KILLFOCUS)
                check_prio(h, wp, wp == IDC_FGPRIO ? prio_fg : prio_bg);
            return TRUE;
        case IDC_TERMINATE:
            EndDialog(h, IDC_TERMINATE);
            return TRUE;
        case IDOK: {
            UINT f;
            check_prio(h, IDC_FGPRIO, prio_fg);
            check_prio(h, IDC_BGPRIO, prio_bg);
            f = (IsDlgButtonChecked(h, IDC_EXCLUSIVE) ? 0x01 : 0) |
                (IsDlgButtonChecked(h, IDC_WINDOW) ? 0x04 : 0) |
                (IsDlgButtonChecked(h, IDC_BACKGROUND) ? 0x02 : 0);
            prio_fg = GetDlgItemInt(h, IDC_FGPRIO, NULL, FALSE);
            prio_bg = GetDlgItemInt(h, IDC_BGPRIO, NULL, FALSE);
            EndDialog(h, 0x100 | f);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(h, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

BOOL FAR PASCAL TerminateProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        SetWindowText(h, title);
        SendDlgItemMessage(h, 970, STM_SETICON, (WPARAM)LoadIcon(NULL, IDI_HAND), 0);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDOK || wp == IDCANCEL) {
            EndDialog(h, wp == IDOK);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* ---- Device Conflict (Windows 3.1, tests/scripts/vcd: warn, winown, evt,
   dlg): our VM wants a device another one has. SHELL function 0Dh with
   the event's record says whose it is (EDX) and its name (ESI, flat,
   eight characters); the box offers the two programs by their titles, the
   one that has the device chosen; function 0Ch gives the record back with
   the VM chosen in ECX (EAX FFFFh, as Windows 3.1's) ---- */
static char cf_name[9], cf_owner[80];

/* the title of the program that runs in VM v */
static void vm_program(DWORD v, char *buf, int n)
{
    HWND w;
    char cls[20], mine[20];
    buf[0] = 0;
    if (v == sysvm) {
        LoadString(hinst, IDS_WINDOWS, buf, n);
        return;
    }
    GetClassName(hwnd, mine, sizeof mine);
    for (w = GetWindow(GetDesktopWindow(), GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT)) {
        GetClassName(w, cls, sizeof cls);
        if (!lstrcmp(cls, mine) && SendMessage(w, WM_WHOSE_VM, 0, v)) {
            GetWindowText(w, buf, n);
            return;
        }
    }
}

BOOL FAR PASCAL ConflictProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemText(h, IDC_OWNER, cf_owner);
        SetDlgItemText(h, IDC_CONTENDER, title);
        SetDlgItemText(h, IDC_CONFLICT, cf_name);
        SendDlgItemMessage(h, 970, STM_SETICON, (WPARAM)LoadIcon(NULL, IDI_EXCLAMATION), 0);
        CheckRadioButton(h, IDC_OWNER, IDC_CONTENDER, IDC_OWNER);
        SetFocus(GetDlgItem(h, IDC_OWNER));
        return FALSE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_OWNER:
        case IDC_CONTENDER:
            CheckRadioButton(h, IDC_OWNER, IDC_CONTENDER, wp);
            return TRUE;
        case IDOK:
            EndDialog(h, IsDlgButtonChecked(h, IDC_CONTENDER) ? 2 : 1);
            return TRUE;
        case IDCANCEL:
            EndDialog(h, 1);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static void conflict(LPARAM rec)
{
    DWORD owner;
    BOOL front = running && !ended && focused == vm;
    VREGS *v = shell_call(0x0D, 0, vm, 0, (DWORD)(WORD)hwnd, rec);
    int r;
    owner = v->edx;
    read_linear(v->esi, cf_name, 8, FALSE);
    cf_name[8] = 0;
    vm_program(owner, cf_owner, sizeof cf_owner);
    if (front) focus(sysvm, 1);
    r = DialogBox(hinst, MAKEINTRESOURCE(IDD_CONFLICT), hwnd,
                  (DLGPROC)MakeProcInstance((FARPROC)ConflictProc, hinst));
    shell_call(0x0C, 0xFFFF, (DWORD)(WORD)hwnd, r == 2 ? vm : owner, 0, rec);
    if (front && running && !ended && (!windowed || GetActiveWindow() == hwnd))
        focus(vm, windowed ? 1 : (DWORD)(WORD)&cblk);
}

static void to_full(LPARAM rec);
static void to_window(LPARAM rec);
static void apply_settings(UINT f);

/* Settings' OK: the tasking options and the priorities (function 7), then
   the display (as Alt+Enter) */
static void apply_settings(UINT f)
{
    WORD fg = prio_fg, bg = prio_bg;    /* (the dialog's) */
    if (running && !ended)
        get_state();
    cblk.flags[0] = (BYTE)((cblk.flags[0] & ~0x03) | (f & 0x03));
    CB_FG = prio_fg = fg;
    CB_BG = prio_bg = bg;
    if (!running || ended)
        return;
    set_state();
    if ((f & 0x04) && !windowed)
        to_window(0);
    else if (!(f & 0x04) && windowed)
        to_full(0);
}

/* may the VM be destroyed? (function 12h: every device is asked) */
static BOOL may_destroy(void)
{
    return !(shell_call(0x12, 0, vm, 0, (DWORD)(WORD)hwnd, 0)->flags & 1);
}

static BOOL settings(void)
{
    int r;
    end_mode();
    /* the keys to Windows while the dialog is up, to the VM after (3.1:
       SHELL 5 to the System VM with EDI 4, after it 5 to the VM with
       EDI 1) */
    if (running && !ended && windowed)
        focus(sysvm, 4);
    if (running && !ended)
        get_state();                    /* (as they are now) */
    r = DialogBox(hinst, MAKEINTRESOURCE(IDD_SETTINGS), hwnd,
                  (DLGPROC)MakeProcInstance((FARPROC)SettingsProc, hinst));
    if (r == IDC_TERMINATE) {
        /* (no warning for a program that may be closed at any time) */
        if ((allowclose && may_destroy()) || DialogBox(hinst, MAKEINTRESOURCE(IDD_TERMINATE), hwnd,
                      (DLGPROC)MakeProcInstance((FARPROC)TerminateProc, hinst)) == 1)
            terminate_vm();
        return TRUE;
    }
    if (r & 0x100)
        apply_settings(r & 0xFF);
    if (running && !ended && windowed && GetActiveWindow() == hwnd)
        focus(vm, 1);
    return TRUE;
}

/* ---- Fonts (Windows 3.1's "Font Selection", DB1: its controls' ids,
   styles and rectangles; MS Sans Serif 8 bold, base units 7 x 13; the
   window at 120,87, 514 x 296 for the box at 4,0). The list's sizes
   (above); Window Preview (class WOAWinPreview, 180 x 135: Windows'
   screen at 9/32, the box's window as the size would make it, measured
   on 3.1's screens: at the window's place, as wide as its client area's
   columns in that size and 11 pixels higher than its rows, a black
   outline, a light gray frame, the caption with its three boxes 8 pixels
   high, the rest black; the dialog draws a black line round it); Selected
   Font (class WOAFontPreview, 327 x 43: a DIR listing in that font, light
   gray on black, from 2,2, clipped 2 pixels in); "Each character is: N
   screen pixels wide / M screen pixels high"; Save Settings on Exit. OK
   puts the font in every slot of the grabber's and sizes the window for
   it: as many columns and rows as its client area has now, no larger
   than the whole DOS screen (3.1, DB1: 8 x 12's 632 x 344 to 648 x 477
   with 10 x 18, then 4 x 6's 256 x 172 at the same place) ---- */
static int fd_w, fd_h;                  /* the size the dialog shows */
static BOOL save_settings = TRUE;
static const char *const sample[] = {
    "C:\\WIN31> dir",
    "Directory of C:\\WIN31",
    "SYSTEM       <DIR>     03-01-92   3:10a",
    "WIN      COM     26926 03-01-92   3:10a",
    "BEAR     EXE     46080 03-01-92   3:10a",
    "SETUP    EXE    337232 03-01-92   3:10a",
    "TUTOR    EXE     46080 03-01-92   3:10a",
};

/* the cell the window shows now */
static void cur_cell(int *w, int *h)
{
    *w = user_font ? user_w : cell_w();
    *h = user_font ? user_h : cell_h();
}

/* the columns and rows the client area holds now */
static void cur_cells(int *cols, int *rows)
{
    RECT c;
    int w, h;
    cur_cell(&w, &h);
    GetClientRect(hwnd, &c);
    *cols = c.right / w;
    *rows = c.bottom / h;
}

LRESULT FAR PASCAL WinPreviewProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT c, r, w;
        HBRUSH b;
        int cols, rows, x0, y0, W, H;
        BeginPaint(h, &ps);
        GetClientRect(h, &c);
        b = CreateSolidBrush(GetSysColor(COLOR_BACKGROUND));
        FillRect(ps.hdc, &c, b);
        DeleteObject(b);
        /* the window as it is with its client area's columns and rows in
           that size (its frame, caption and scroll bars kept), at 9/32,
           a pixel less each way (3.1's previews of 4 x 6 to 10 x 18 from
           an 8 x 12 window of 632 x 344 with a horizontal bar: 89 x 53 to
           176 x 95; from a 10 x 18 one of 648 x 477 with both bars) */
        cur_cells(&cols, &rows);
        GetWindowRect(hwnd, &w);
        GetClientRect(hwnd, &r);
        x0 = w.left * 9 / 32;
        y0 = w.top * 9 / 32;
        W = (w.right - w.left - r.right + cols * fd_w) * 9 / 32 - 1;
        H = (w.bottom - w.top - r.bottom + rows * fd_h) * 9 / 32 - 1;
        SetRect(&r, x0, y0, x0 + W, y0 + H);
        b = CreateSolidBrush(GetSysColor(COLOR_WINDOWFRAME));
        FrameRect(ps.hdc, &r, b);
        DeleteObject(b);
        InflateRect(&r, -1, -1);
        b = CreateSolidBrush(GetSysColor(COLOR_ACTIVEBORDER));
        FillRect(ps.hdc, &r, b);
        DeleteObject(b);
        InflateRect(&r, -1, -1);
        FillRect(ps.hdc, &r, GetStockObject(BLACK_BRUSH));
        b = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));
        SetRect(&r, x0 + 3, y0 + 3, x0 + 8, y0 + 11);
        FillRect(ps.hdc, &r, b);
        SetRect(&r, x0 + W - 14, y0 + 3, x0 + W - 9, y0 + 11);
        FillRect(ps.hdc, &r, b);
        SetRect(&r, x0 + W - 8, y0 + 3, x0 + W - 3, y0 + 11);
        FillRect(ps.hdc, &r, b);
        DeleteObject(b);
        b = CreateSolidBrush(GetSysColor(COLOR_ACTIVECAPTION));
        SetRect(&r, x0 + 9, y0 + 3, x0 + W - 15, y0 + 11);
        FillRect(ps.hdc, &r, b);
        DeleteObject(b);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProc(h, msg, wp, lp);
}

LRESULT FAR PASCAL FontPreviewProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        RECT c, clip;
        HFONT f, old;
        int i;
        BeginPaint(h, &ps);
        GetClientRect(h, &c);
        FillRect(ps.hdc, &c, GetStockObject(BLACK_BRUSH));
        f = make_font(fd_w, fd_h);
        old = SelectObject(ps.hdc, f);
        SetTextColor(ps.hdc, RGB(192, 192, 192));
        SetBkColor(ps.hdc, RGB(0, 0, 0));
        SetRect(&clip, 2, 2, c.right - 2, c.bottom - 2);
        for (i = 0; i < (int)(sizeof sample / sizeof sample[0]) && 2 + i * fd_h < clip.bottom; i++)
            ExtTextOut(ps.hdc, 2, 2 + i * fd_h, ETO_CLIPPED, &clip, sample[i], lstrlen(sample[i]), NULL);
        SelectObject(ps.hdc, old);
        DeleteObject(f);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProc(h, msg, wp, lp);
}

static void fonts_show(HWND d)
{
    int i = (int)SendDlgItemMessage(d, IDC_FONTLIST, LB_GETCURSEL, 0, 0);
    if (i != LB_ERR) {
        DWORD v = SendDlgItemMessage(d, IDC_FONTLIST, LB_GETITEMDATA, i, 0);
        fd_w = LOWORD(v);
        fd_h = HIWORD(v);
    }
    SetDlgItemInt(d, IDC_CHARW, fd_w, FALSE);
    SetDlgItemInt(d, IDC_CHARH, fd_h, FALSE);
    /* (painted now: WM_PAINT waits behind the box's display events) */
    InvalidateRect(GetDlgItem(d, IDC_WINPREVIEW), NULL, FALSE);
    UpdateWindow(GetDlgItem(d, IDC_WINPREVIEW));
    InvalidateRect(GetDlgItem(d, IDC_FONTPREVIEW), NULL, FALSE);
    UpdateWindow(GetDlgItem(d, IDC_FONTPREVIEW));
}

/* the controls' rectangles in 3.1's dialog (DB1, pixels in its client
   area): its base units are 6 x 13 there, where w16's USER (as 3.1's
   Settings dialog) has 7 x 13 for the same font, so the template's
   units cannot give them all (UNVERIFIED why they differ); each control
   is put where 3.1 has it */
static const int fonts_rc[][5] = {
    { 201, 9, 7, 35, 13 }, { IDC_FONTLIST, 8, 25, 98, 137 }, { IDOK, 350, 24, 98, 23 },
    { IDCANCEL, 350, 52, 98, 23 }, { IDC_SAVESET, 350, 98, 149, 16 }, { 203, 142, 7, 191, 13 },
    { 206, 9, 179, 490, 75 }, { 204, 350, 195, 131, 13 }, { IDC_CHARW, 350, 211, 21, 13 },
    { 208, 376, 211, 114, 13 }, { 209, 376, 228, 114, 13 }, { IDC_CHARH, 350, 228, 21, 13 },
    { IDC_WINPREVIEW, 142, 28, 180, 135 }, { IDC_FONTPREVIEW, 16, 203, 327, 43 },
};

BOOL FAR PASCAL FontsProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_INITDIALOG: {
        int i, cw, ch;
        char t[16];
        for (i = 0; i < (int)(sizeof fonts_rc / sizeof fonts_rc[0]); i++)
            MoveWindow(GetDlgItem(h, fonts_rc[i][0]), fonts_rc[i][1], fonts_rc[i][2],
                       fonts_rc[i][3], fonts_rc[i][4], FALSE);
        /* the list in the fixed system font (3.1: 8 x 16 cells, items 16
           pixels apart; it opens VGAFIX.FON at start) */
        SendDlgItemMessage(h, IDC_FONTLIST, WM_SETFONT, (WPARAM)GetStockObject(SYSTEM_FIXED_FONT), 0);
        cur_cell(&cw, &ch);
        for (i = 0; i < nsizes; i++) {
            int k;
            wsprintf(t, "%2d x %2d", sizes[i].w, sizes[i].h);
            k = (int)SendDlgItemMessage(h, IDC_FONTLIST, LB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
            SendDlgItemMessage(h, IDC_FONTLIST, LB_SETITEMDATA, k, MAKELONG(sizes[i].w, sizes[i].h));
        }
        wsprintf(t, "%2d x %2d", cw, ch);
        SendDlgItemMessage(h, IDC_FONTLIST, LB_SELECTSTRING, (WPARAM)-1, (LPARAM)(LPSTR)t);
        fd_w = cw;
        fd_h = ch;
        CheckDlgButton(h, IDC_SAVESET, save_settings);
        fonts_show(h);
        /* the list has the focus, its caret round the size (3.1); given
           once the dialog shows (the list given it before drew no caret
           when it painted) */
        PostMessage(h, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(h, IDC_FONTLIST), 1);
        return FALSE;
    }
    case WM_PAINT: {
        /* the black line round Window Preview */
        PAINTSTRUCT ps;
        RECT r;
        HBRUSH b;
        BeginPaint(h, &ps);
        GetWindowRect(GetDlgItem(h, IDC_WINPREVIEW), &r);
        ScreenToClient(h, (POINT FAR *)&r.left);
        ScreenToClient(h, (POINT FAR *)&r.right);
        InflateRect(&r, 1, 1);
        b = CreateSolidBrush(GetSysColor(COLOR_WINDOWFRAME));
        FrameRect(ps.hdc, &r, b);
        DeleteObject(b);
        EndPaint(h, &ps);
        return TRUE;
    }
    case WM_COMMAND:
        switch (wp) {
        case IDC_FONTLIST:
            if (HIWORD(lp) == LBN_SELCHANGE)
                fonts_show(h);
            else if (HIWORD(lp) == LBN_DBLCLK)
                PostMessage(h, WM_COMMAND, IDOK, 0);
            return TRUE;
        case IDOK:
            save_settings = IsDlgButtonChecked(h, IDC_SAVESET) != 0;
            EndDialog(h, 1);
            return TRUE;
        case IDCANCEL:
            EndDialog(h, 0);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* the new font in every slot, the window sized for it */
static void set_font(int w, int h)
{
    int cols, rows, i, nw, nh, mw, mh;
    HFONT f;
    cur_cells(&cols, &rows);
    f = make_font(w, h);
    if (!f)
        return;
    if (user_font)
        DeleteObject(user_font);
    user_font = f;
    user_w = w;
    user_h = h;
    eps.DefFont.hFont = (WORD)f;
    eps.DefFont.height = h;
    eps.DefFont.width = w;
    for (i = 0; i < 6; i++)
        eps.AltFnt[i] = eps.DefFont;
    if (!windowed || IsIconic(hwnd))
        return;
    CursorOff(&eps);
    eps.EPStatusFlags &= ~EPS_STATEVALID;
    eps.ColOrg = eps.RowOrg = 0;
    paint_font();
    nw = cols * w + 2 * FX;
    nh = rows * h + 2 * FY + CAP;
    mw = scrw + 2 * FX;
    if (mw > GetSystemMetrics(SM_CXSCREEN) + 2 * FX)
        mw = GetSystemMetrics(SM_CXSCREEN) + 2 * FX;
    mh = scrh + 2 * FY + CAP - GetSystemMetrics(SM_CYBORDER);
    if (nw > mw) nw = mw;
    if (nh > mh) nh = mh;
    if (!IsZoomed(hwnd))
        SetWindowPos(hwnd, NULL, 0, 0, nw, nh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    scroll_ranges();
    CursorOn(&eps);
    InvalidateRect(hwnd, NULL, TRUE);
}

static void fonts(void)
{
    if (!nsizes)
        load_sizes();
    if (running && !ended && windowed)
        focus(sysvm, 4);
    if (DialogBox(hinst, MAKEINTRESOURCE(IDD_FONTS), hwnd,
                  (DLGPROC)MakeProcInstance((FARPROC)FontsProc, hinst)) == 1) {
        int cw, ch;
        cur_cell(&cw, &ch);
        if (fd_w != cw || fd_h != ch)
            set_font(fd_w, fd_h);
    }
    if (running && !ended && windowed && GetActiveWindow() == hwnd)
        focus(vm, 1);
}

/* ---- DOSAPP.INI (Windows 3.1, tests/scripts/woaobs/woafonts2.txt: a box
   given 10 x 18, moved and ended came back with that font at that place;
   given 4 x 6 then, its line read
     [DOS Applications]
     C:\WINPR.PIF=1 4 6 328 178 22 0 1 65535 65535 65535 65535 44 36 300 208
   the PIF as started, in capitals; 1 (UNVERIFIED what it is), the font's
   cell, the window for the whole DOS screen in that font, then the
   window's WINDOWPLACEMENT: length 22, flags, showCmd, the minimised and
   maximised positions, the normal rectangle). Written when the program
   ends with Save Settings on Exit checked (3.1: nothing with it
   cleared), read when the box first shows its window ---- */
static char appkey[128];
static int dosapp[16];
static BOOL have_dosapp;

static void read_dosapp(void)
{
    char b[128];
    const char *p = b;
    int i;
    GetPrivateProfileString("DOS Applications", appkey, "", b, sizeof b, "DOSAPP.INI");
    for (i = 0; i < 16; i++) {
        long v = 0;
        while (*p == ' ')
            p++;
        if (*p < '0' || *p > '9')
            return;
        while (*p >= '0' && *p <= '9')
            v = v * 10 + (*p++ - '0');
        dosapp[i] = (int)v;
    }
    have_dosapp = dosapp[5] == 22;
}

static void apply_dosapp(void)
{
    WINDOWPLACEMENT wp;
    int i;
    if (!have_dosapp || dosapp_done)
        return;
    dosapp_done = TRUE;
    if (!nsizes)
        load_sizes();
    for (i = 0; i < nsizes; i++)
        if (sizes[i].w == dosapp[1] && sizes[i].h == dosapp[2]) {
            HFONT f = make_font(dosapp[1], dosapp[2]);
            int k;
            if (!f)
                break;
            if (user_font)
                DeleteObject(user_font);
            user_font = f;
            user_w = dosapp[1];
            user_h = dosapp[2];
            eps.DefFont.hFont = (WORD)f;
            eps.DefFont.height = user_h;
            eps.DefFont.width = user_w;
            for (k = 0; k < 6; k++)
                eps.AltFnt[k] = eps.DefFont;
            CursorOff(&eps);
            eps.EPStatusFlags &= ~EPS_STATEVALID;
            paint_font();
            CursorOn(&eps);
            break;
        }
    wp.length = sizeof wp;
    wp.flags = dosapp[6];
    wp.showCmd = dosapp[7];
    wp.ptMinPosition.x = dosapp[8];
    wp.ptMinPosition.y = dosapp[9];
    wp.ptMaxPosition.x = dosapp[10];
    wp.ptMaxPosition.y = dosapp[11];
    SetRect(&wp.rcNormalPosition, dosapp[12], dosapp[13], dosapp[14], dosapp[15]);
    if (wp.showCmd != SW_SHOWNORMAL && wp.showCmd != SW_SHOWMAXIMIZED)
        wp.showCmd = SW_SHOWNORMAL;
    SetWindowPlacement(hwnd, &wp);
    scroll_ranges();
    InvalidateRect(hwnd, NULL, TRUE);
}

static void write_dosapp(void)
{
    WINDOWPLACEMENT wp;
    char b[128];
    int cw, ch;
    if (!save_settings || !was_windowed || !appkey[0])
        return;
    wp.length = sizeof wp;
    if (!GetWindowPlacement(hwnd, &wp))
        return;
    cur_cell(&cw, &ch);
    wsprintf(b, "1 %d %d %d %d %u %u %u %u %u %u %u %d %d %d %d", cw, ch,
             scrw + 2 * FX, scrh + 2 * FY + CAP, wp.length, wp.flags, wp.showCmd,
             (UINT)wp.ptMinPosition.x, (UINT)wp.ptMinPosition.y,
             (UINT)wp.ptMaxPosition.x, (UINT)wp.ptMaxPosition.y,
             wp.rcNormalPosition.left, wp.rcNormalPosition.top,
             wp.rcNormalPosition.right, wp.rcNormalPosition.bottom);
    WritePrivateProfileString("DOS Applications", appkey, b, "DOSAPP.INI");
}

/* the box in front: its window, or full screen */
static void to_front(void)
{
    if (!running || ended)
        return;
    if (windowed) {
        if (IsIconic(hwnd))
            ShowWindow(hwnd, SW_RESTORE);
        SetActiveWindow(hwnd);
        if (focused != vm)
            focus(vm, 0);
    } else
        focus(vm, (DWORD)(WORD)&cblk);
}

/* ---- the mouse for the DOS program in the window (VMD's function 1: EBX the
 * VM, CX the buttons, ECX's high word what happened as INT 33h 000Ch has it,
 * EDI the place, x in the high word), when a DOS mouse driver takes it (VMD's
 * function 2) and MouseInDosBox= is not 0. The place is in the driver's
 * virtual screen: 640 across, 8 a row in text modes. Windows keeps the mouse
 * in Mark and Scroll, for an inactive box and for the click that makes it
 * active ---- */
static DWORD ms_last;                   /* the place told last */
static UINT ms_buttons;                 /* the buttons it was told are down */

static BOOL mouse_wanted(void)
{
    VREGS r;
    if (!mouse_mode || !vmd || !running || ended || !windowed || IsIconic(hwnd) ||
        emode != EM_NONE || paste_mem || focused != vm)
        return FALSE;
    r.eax = 2;
    r.ebx = vm;
    r.ecx = r.edx = r.esi = r.edi = 0;
    r.es = get_ds();
    vxd_call(vmd, &r);
    return !(r.flags & 1);
}

static void mouse_tell(UINT buttons, UINT what, DWORD at)
{
    VREGS r;
    r.eax = 1;
    r.ebx = vm;
    r.ecx = (DWORD)what << 16 | buttons;
    r.edx = r.esi = 0;
    r.edi = at;
    r.es = get_ds();
    vxd_call(vmd, &r);
    ms_last = at;
    ms_buttons = buttons;
}

static BOOL dos_mouse(UINT msg, WPARAM wp, LPARAM lp)
{
    int x = (int)(short)LOWORD(lp) + (int)eps.ColOrg, y = (int)(short)HIWORD(lp) + (int)eps.RowOrg;
    UINT b = (wp & MK_LBUTTON ? 1 : 0) | (wp & MK_RBUTTON ? 2 : 0) | (wp & MK_MBUTTON ? 4 : 0), what;
    BYTE m = eps.state.mode;
    DWORD at;
    if (!mouse_wanted())
        return FALSE;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x > scrw - 1) x = scrw - 1;
    if (y > scrh - 1) y = scrh - 1;
    if (m <= 3 || m == 7) {
        x = x / cell_w() * (m <= 1 ? 16 : 8);
        y = y / cell_h() * 8;
    } else {
        int h = m == 0x0F || m == 0x10 ? 350 : m == 0x11 || m == 0x12 ? 480 : 200;
        x = MulDiv(x, 640, scrw);
        y = MulDiv(y, h, scrh);
    }
    at = MAKELONG(y, x);
    what = msg == WM_LBUTTONDOWN ? 0x02 : msg == WM_LBUTTONUP ? 0x04 : msg == WM_RBUTTONDOWN ? 0x08 :
           msg == WM_RBUTTONUP ? 0x10 : msg == WM_MBUTTONDOWN ? 0x20 : msg == WM_MBUTTONUP ? 0x40 : 0;
    if (!what && at == ms_last && b == ms_buttons)
        return TRUE;                    /* (within the same cell) */
    if (at != ms_last)
        what |= 0x01;
    if (b && !ms_buttons)
        SetCapture(hwnd);
    else if (!b && ms_buttons)
        ReleaseCapture();
    mouse_tell(b, what, at);
    return TRUE;
}

/* the box loses the mouse with buttons down: let go for the program */
static void mouse_gone(void)
{
    if (!ms_buttons || !vmd)
        return;
    if (GetCapture() == hwnd)
        ReleaseCapture();
    if (running && !ended)
        mouse_tell(0, (ms_buttons & 1 ? 0x04 : 0) | (ms_buttons & 2 ? 0x10 : 0) | (ms_buttons & 4 ? 0x40 : 0), ms_last);
    ms_buttons = 0;
}

static BOOL sys_command(WPARAM wp)
{
    switch (wp) {
    case IDM_MARK:
        if (windowed) begin_mode(EM_MARK);
        return TRUE;
    case IDM_SCROLL:
        if (windowed) begin_mode(EM_SCROLL);
        return TRUE;
    case IDM_COPY:
        copy_mark();
        return TRUE;
    case IDM_PASTE:
        paste();
        return TRUE;
    case IDM_FONTS:
        end_mode();
        fonts();
        return TRUE;
    case IDM_SETTINGS:
        settings();
        return TRUE;
    }
    return FALSE;
}

LRESULT FAR PASCAL WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg >= 0xC000 && (msg == wm_created || msg == wm_destroyed)) {
        if (!hotkeys_due)               /* (once for many) */
            hotkeys_due = PostMessage(h, WM_HOTKEYS, 0, 0);
        return 0;
    }
    if (msg >= WM_MOUSEMOVE && msg <= WM_MBUTTONDBLCLK && dos_mouse(msg, wp, lp))
        return 0;
    switch (msg) {
    case WM_MOUSEACTIVATE:
        /* (the click that makes the box active is not the program's) */
        if (mouse_mode && windowed && !ended && LOWORD(lp) == HTCLIENT && GetActiveWindow() != h)
            return MA_ACTIVATEANDEAT;
        break;
    case WM_SHELL_HOTKEY:
        if (wp == 1) {
            if (windowed) to_full(lp); else to_window(lp);
        } else if (wp == 2) {
            /* the box's shortcut key, pressed in another box */
            handback(lp);
            to_front();
        } else {
            /* Alt+Space: to a window, its control menu opened */
            if (running && !ended && !windowed)
                to_window(lp);
            else
                handback(lp);
            PostMessage(h, WM_SYSCOMMAND, SC_KEYMENU, (LPARAM)' ');
        }
        return 0;
    case WM_SHELL_FOCUS:
        if (running && !ended) {
            if (wp == 1)
                focus(sysvm, 0);
            else
                to_front();
        }
        handback(lp);
        return 0;
    case WM_SHELL_FULL:
        get_state();
        if (windowed && !(cblk.flags[0] & 0x04)) {
            end_mode();
            CursorOff(&eps);
            windowed = FALSE;
            eps.EPStatusFlags &= ~EPS_WINDOWED;
            ShowWindow(h, SW_SHOWMINNOACTIVE);
        }
        handback(lp);
        return 0;
    case WM_SHELL_CLIP:
        dos_clipboard(LOBYTE(wp), lp);
        return 0;
    case WM_SHELL_CAST: {
        /* function 11h: the message's parameter, then its text */
        static char b[256];
        VREGS *v = shell_call(0x11, 0, 0, 0, 0, lp);
        if (!(v->flags & 1)) {
            read_linear(v->esi, b, sizeof b, FALSE);
            SendMessage((HWND)0xFFFF, 0x0034, *(WORD *)b, (LPARAM)(LPSTR)(b + 2));
        }
        handback(lp);
        return 0;
    }
    case WM_SHELL_LEAVE: {
        HWND w = next_window(h);
        focus(sysvm, 0);
        handback(lp);
        if (w && w != h) {
            SetActiveWindow(w);
            /* another box that is full screen takes the screen (3.1:
               tests/scripts/input/woahot.txt); one in a window ignores it */
            if (is_box(w))
                PostMessage(w, WM_START, 1, 0);
        }
        return 0;
    }
    case WM_SETHOTKEY:
        return set_hotkey(h, wp);
    case WM_HOTKEYS:
        hotkeys_due = FALSE;
        if (running && !ended)
            windows_hotkeys();
        return 0;
    case WM_SHELL_DISP:
        update(lp);
        return 0;
    case WM_SHELL_SWITCH:
        switched(lp);
        return 0;
    case WM_SHELL_CONFLICT:
        conflict(lp);
        return 0;
    case WM_WHOSE_VM:
        return running && (DWORD)lp == vm;
    case WM_SHELL_ENDED:
        program_ended(lp);
        return 0;
    case WM_SHELL_PASTED:
        pasted();
        handback(lp);                   /* (3.1's SHELL: lParam 0) */
        if (wp == 2)
            message(IDS_PASTEERR, MB_OK | MB_ICONEXCLAMATION);
        return 0;
    case WM_SHELL_MESSAGE:
        shell_message(lp);
        return 0;
    case WM_SHELL_FAULT:
        /* Windows 3.1 (VX12 G): a stop box with the window's title, then
         * the VM goes as when its program ends */
        message(IDS_GPFAULT, MB_OK | MB_ICONSTOP);
        program_ended(lp);
        return 0;
    case WM_PAINT:
        paint();
        return 0;
    case WM_ERASEBKGND:
        if (IsIconic(h))
            return 1;
        break;
    case WM_QUERYDRAGICON:
        return (LRESULT)(WORD)box_icon;
    case WM_DDE_INITIATE:
    case WM_DDE_TERMINATE:
    case WM_DDE_ACK:
    case WM_DDE_DATA:
        dde_message(msg, wp, lp);
        return 0;
    case WM_GETMINMAXINFO:
        get_minmax((MINMAXINFO FAR *)lp);
        return 0;
    case WM_SIZE:
        if (wp == SIZE_MAXIMIZED)
            trim_maximised();
        if (wp != SIZE_MINIMIZED && sized && windowed) {
            scroll_ranges();
            if (emode == EM_SCROLL && !has_bars())
                end_mode();
        }
        break;
    case WM_INITMENU:
        init_menu();
        break;
    case WM_MENUSELECT:
        /* the menu closed (Alt+Space gave Windows the keys: SHELL):
           the VM has them again */
        /* (posted twice: the command the menu chose, posted after this,
           comes first; Move and Size track the keys in it) */
        if (LOWORD(lp) == 0xFFFF && !HIWORD(lp) && running && !ended && windowed &&
            emode == EM_NONE && GetActiveWindow() == h)
            PostMessage(h, WM_START + 2, 0, 0);
        break;
    case WM_START + 2:
        PostMessage(h, WM_START + 1, 0, 0);
        return 0;
    case WM_START + 1:
        if (running && !ended && windowed && emode == EM_NONE && !in_syscmd && GetActiveWindow() == h)
            focus(vm, 0);
        return 0;
    case WM_LBUTTONDOWN:
        /* (MouseInDosBox=0: a drag marks without Edit > Mark) */
        if (!mouse_mode && emode == EM_NONE && windowed && !IsIconic(h) && !paste_mem)
            begin_mode(EM_MARK);
        if (emode == EM_MARK && windowed) {
            mark_mouse_down(lp);
            return 0;
        }
        break;
    case WM_RBUTTONDOWN:
        if (emode == EM_MARK) {         /* copies, as Enter */
            if (mk_drag)
                mark_mouse_up();
            copy_mark();
            return 0;
        }
        break;
    case WM_MOUSEMOVE:
        if (emode == EM_MARK && mk_drag)
            mark_mouse_move(lp);
        break;
    case WM_LBUTTONUP:
        if (mk_drag) {
            mark_mouse_up();
            return 0;
        }
        break;
    case WM_KEYDOWN:
        if (emode == EM_SCROLL) {
            scroll_key(wp);
            return 0;
        }
        if (emode == EM_MARK) {
            if (wp == VK_ESCAPE || (wp == 'C' && GetKeyState(VK_CONTROL) < 0))
                end_mode();
            else if (wp == VK_RETURN)
                copy_mark();
            else
                mark_key(wp);
            return 0;
        }
        break;
    case WM_HSCROLL:
        do_scroll(SB_HORZ, wp, LOWORD(lp));
        return 0;
    case WM_VSCROLL:
        do_scroll(SB_VERT, wp, LOWORD(lp));
        return 0;
    case WM_QUERYOPEN:
        /* opening the icon: the box full screen again (3.1: SHELL 5) */
        if (running && !ended && !windowed) {
            focus(vm, (DWORD)(WORD)&cblk);
            return FALSE;
        }
        break;
    case WM_ACTIVATE:
        if (wp == WA_INACTIVE)
            mouse_gone();
        if (running && !ended) {
            /* (only when another VM has it: 3.1's windowed start gives
               the VM the focus once, tests/pifread.sh edwin) */
            if (wp != WA_INACTIVE && !HIWORD(lp) && windowed) {
                if (focused != vm)
                    focus(vm, 0);       /* the keyboard to the windowed VM */
            }
            else if (wp != WA_INACTIVE && HIWORD(lp) && !windowed && GetFocus() == h) {
                /* the icon activated by Alt+Tab or Alt+Esc: full screen */
                PostMessage(h, WM_START, 1, 0);
            } else if (wp == WA_INACTIVE && windowed && focused != sysvm)
                focus(sysvm, 0);
        }
        break;
    case WM_START:
        if (running && !ended && !windowed && GetActiveWindow() == h)
            focus(vm, (DWORD)(WORD)&cblk);
        return 0;
    case WM_SYSCOMMAND:
        if (sys_command(wp))
            return 0;
        if ((wp & 0xFFF0) == SC_MOVE || (wp & 0xFFF0) == SC_SIZE) {
            /* the keys stay Windows' while the window is moved or sized
               (they went on to the VM: the arrows wrote into it) */
            LRESULT r;
            in_syscmd = TRUE;
            r = DefWindowProc(h, msg, wp, lp);
            in_syscmd = FALSE;
            if (running && !ended && windowed && emode == EM_NONE && GetActiveWindow() == h)
                focus(vm, 0);
            return r;
        }
        if ((wp & 0xFFF0) == SC_CLOSE && !ended) {
            /* Allow Close When Active (3.1: "Application still active.
               Choose OK to end it.", OK and Cancel; OK ends the program) */
            if (allowclose) {
                if (may_destroy() && message(IDS_CLOSEACTIVE, MB_OKCANCEL | MB_ICONEXCLAMATION | MB_SYSTEMMODAL) == IDOK)
                    terminate_vm();
            } else
                message(IDS_STILLACTIVE, MB_OK | MB_ICONEXCLAMATION);
            return 0;
        }
        if (((wp & 0xFFF0) == SC_RESTORE || (wp & 0xFFF0) == SC_MAXIMIZE) && !windowed && running && !ended) {
            focus(vm, (DWORD)(WORD)&cblk);
            return 0;
        }
        break;
    case WM_QUERYENDSESSION:
        if (!ended) {
            if (allowclose && may_destroy())
                return message(IDS_CLOSEACTIVE, MB_OKCANCEL | MB_ICONEXCLAMATION | MB_SYSTEMMODAL) == IDOK;
            message(IDS_QUITFIRST, MB_OK | MB_ICONEXCLAMATION);
            return FALSE;
        }
        return TRUE;
    case WM_ENDSESSION:
        if (wp && running && !ended)
            terminate_vm();
        return 0;
    case WM_CLOSE:
        if (!ended) {
            message(IDS_STILLACTIVE, MB_OK | MB_ICONEXCLAMATION);
            return 0;
        }
        if (inactive) {                 /* the inactive window closed */
            inactive = FALSE;
            destroy_vm();
            return 0;
        }
        break;
    case WM_DESTROY:
        RegisterShellHook(h, 0);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(h, msg, wp, lp);
}

/* ---- start-up ---- */
#define EXIT_FILE   0x81                /* the task's exit codes when nothing starts (3.1's) */
#define EXIT_MEMORY 0x82
#define EXIT_SETUP  0x84

static BOOL refuse(int id, int code)
{
    exit_code = code;
    message(id, MB_OK | MB_ICONEXCLAMATION);
    return FALSE;
}

/* which message for a program OpenFile (exists) did not find: DOS's error */
static int find_error(void)
{
    return open_error == 4 ? IDS_NOHANDLES : open_error == 5 ? IDS_NOACCESS :
           open_error == 32 || open_error == 33 ? IDS_SHARING : IDS_NOFILE;
}

/* a character device's name (INT 21h 4400h: DX bit 7) */
static BOOL is_device(const char *name)
{
    HFILE f = _lopen(name, READ);
    WORD i;
    if (f == HFILE_ERROR)
        return FALSE;
    i = dev_info(f);
    _lclose(f);
    return (i & 0x80) != 0;
}

/* [NonWindowsApp] CommandEnvSize=N: COMMAND.COM's environment, " /e:N"
   before its other switches unless they say so already */
static void env_size(char *t, int max, BOOL force)
{
    UINT n = GetPrivateProfileInt("NonWindowsApp", "CommandEnvSize", 0, "SYSTEM.INI");
    char b[140];
    const char *p;
    if (!n || (!force && lstrcmpi(base_name(program), "COMMAND.COM")))
        return;
    if (HIWORD(GetVersion()) < 0x0314)  /* (since DOS 3.20) */
        return;
    if (n < 160) n = 160;
    if (n > 32768U) n = 32768U;
    for (p = t; *p; p++)
        if (p[0] == '/' && (p[1] | 0x20) == 'c')
            break;
        else if (p[0] == '/' && (p[1] | 0x20) == 'e')
            return;
    wsprintf(b, " /e:%u%s", n, (LPSTR)t);
    lstrcpyn(t, b, max);
}

static BOOL setup(LPSTR cmd)
{
    char path[128], args[130], name[80], pifpath[128], t[130];
    BOOL from_pif;
    int i, n;

    /* "args NUL path LF" (WO1) */
    for (n = 0; cmd[n] && n < (int)sizeof args - 1; n++)
        args[n] = cmd[n];
    args[n] = 0;
    cmd += n + 1;
    for (i = 0; cmd[i] && cmd[i] != '\n' && cmd[i] != '\r' && i < (int)sizeof path - 1; i++)
        path[i] = cmd[i];
    path[i] = 0;

    /* the PIF: the one given, NAME.PIF beside the program or on the path,
       _DEFAULT.PIF (as Standard mode's WINOLDAP looks) */
    if (has_ext(path, ".PIF"))
        lstrcpy(pifpath, path);
    else {
        lstrcpy(pifpath, path);
        n = lstrlen(pifpath);
        while (n > 0 && pifpath[n - 1] != '.' && pifpath[n - 1] != '\\')
            n--;
        if (n > 0 && pifpath[n - 1] == '.')
            pifpath[n - 1] = 0;
        lstrcat(pifpath, ".PIF");
        if (!exists(pifpath, NULL)) {
            stem(path, name, sizeof name);
            lstrcat(name, ".PIF");
            if (!exists(name, pifpath))
                lstrcpy(pifpath, "_DEFAULT.PIF");
        }
    }
    pif_read(pifpath, &pif, PIF_386);
    DoEnvironmentSubst(pif.title, sizeof pif.title);
    DoEnvironmentSubst(pif.program, sizeof pif.program);
    DoEnvironmentSubst(pif.directory, sizeof pif.directory);
    if (pif.params[0] != '?')
        DoEnvironmentSubst(pif.params, sizeof pif.params);
    /* DOSAPP.INI's key: the file as started, in capitals */
    lstrcpyn(appkey, path, sizeof appkey);
    AnsiUpper(appkey);
    read_dosapp();
    /* the title: the PIF's, else the PIF's (or the program's) name in
       capitals (3.1: a blank title in C:\PROBE.PIF gave "PROBE") */
    lstrcpy(title, pif.title);
    if (!title[0]) {
        stem(path, title, sizeof title);
        AnsiUpper(title);
    }
    if (has_ext(path, ".PIF")) {
        if (!lstrcmpi(pif.program, "COMMAND.COM") && get_env("COMSPEC", program, sizeof program))
            ;
        else if (!exists(pif.program, program)) {
            /* 3.1: "Cannot find file." titled with the program as the PIF
               names it */
            lstrcpyn(title, pif.program, sizeof title);
            return refuse(find_error(), EXIT_FILE);
        }
    } else if (!exists(path, program)) {
        i = find_error();
        stem(path, title, sizeof title);
        return refuse(i, EXIT_FILE);
    }
    /* a DOS program's name ends in .COM, .EXE or .BAT ([NonWindowsApp]
       ExtentionChecking=0, spelt so, takes any), and a device is none */
    if (GetPrivateProfileInt("NonWindowsApp", "ExtentionChecking", 1, "SYSTEM.INI") &&
        !has_ext(program, ".COM") && !has_ext(program, ".EXE") && !has_ext(program, ".BAT"))
        return refuse(IDS_NOTPROGRAM, EXIT_FILE);
    if (is_device(program))
        return refuse(IDS_NOFILE, EXIT_FILE);
    /* the parameters: those given to WinExec as they are, else the 386
       section's (never the base's) after a blank, blanks and case kept
       (3.1: "  ea  eb  " gave "   ea  eb  "); "?" asks for them */
    from_pif = !args[0];
    lstrcpy(t, from_pif ? pif.params : args);
    if (!from_pif)
        trim(t);
    if (from_pif && t[0] == '?' && !t[1]) {
        t[0] = 0;
        if (DialogBox(hinst, MAKEINTRESOURCE(IDD_PARAMS), NULL, (DLGPROC)MakeProcInstance((FARPROC)DialogProc, hinst)) <= 0)
            return FALSE;
        lstrcpy(t, param_buf);
    }
    if (from_pif && t[0]) {
        char t2[130];
        t2[0] = ' ';
        lstrcpyn(t2 + 1, t, sizeof t2 - 1);
        lstrcpy(t, t2);
    }
    /* a batch file runs through COMMAND.COM: " /c FILE" and a blank
       before the parameters (3.1: " /c C:\WC1.BAT  enhargs"; block +02h
       08h) */
    if (has_ext(program, ".BAT") && get_env("COMSPEC", name, sizeof name)) {
        char t2[130];
        batch = TRUE;
        wsprintf(t2, " /c %s %s", (LPSTR)program, (LPSTR)t);
        lstrcpyn(t, t2, sizeof t);
        lstrcpy(program, name);
    }
    env_size(t, sizeof t, batch);
    n = lstrlen(t);
    if (n > 126) n = 126;
    tail[0] = (char)n;
    for (i = 0; i < n; i++)
        tail[1 + i] = t[i];
    tail[1 + n] = '\r';
    tail[2 + n] = 0;

    /* the start-up directory: the PIF's, else the current drive; one that
       is not there stops it (3.1's box, titled with the PIF's title) */
    if (pif.directory[0]) {
        lstrcpy(directory, pif.directory);
        if (!dir_exists(directory)) {
            return refuse(IDS_NODIR, EXIT_FILE);
        }
    } else {
        /* (with its directory: WfW 3.11's box is where the program that
           started it is, C:\ under WS2.EXE from C:\, not where Windows was
           started) */
        directory[0] = (char)('A' + get_drive());
        directory[1] = ':';
        directory[2] = '\\';
        directory[3] = 0;
        get_dir(directory + 3);
    }
    make_block();
    prio_fg = *(WORD *)(cblk.mem + D386_FG);
    prio_bg = *(WORD *)(cblk.mem + D386_BG);
    return TRUE;
}

int PASCAL WinMain(HINSTANCE hi, HINSTANCE hprev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    MSG msg;
    VREGS *r;
    WORD ds_ = get_ds();
    DWORD ep;
    (void)show;

    hinst = hi;
    if (!hprev) {
        wc.style = 0;
        wc.lpfnWndProc = WndProc;
        wc.cbClsExtra = 0;
        wc.cbWndExtra = 4;          /* the VM's handle (switching) */
        wc.hInstance = hi;
        wc.hIcon = NULL;            /* (drawn at WM_PAINT: paint) */
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = GetStockObject(BLACK_BRUSH);
        wc.lpszMenuName = NULL;
        wc.lpszClassName = "tty";      /* Windows 3.1's (DB1) */
        RegisterClass(&wc);
        /* the Fonts dialog's previews (3.1's class names, DB1) */
        wc.cbWndExtra = 0;
        wc.hIcon = NULL;
        wc.hbrBackground = NULL;
        wc.lpfnWndProc = WinPreviewProc;
        wc.lpszClassName = "WOAWinPreview";
        RegisterClass(&wc);
        wc.lpfnWndProc = FontPreviewProc;
        wc.lpszClassName = "WOAFontPreview";
        RegisterClass(&wc);
    }
    mouse_mode = GetPrivateProfileInt("NonWindowsApp", "MouseInDosBox", 2, "SYSTEM.INI");
    if (!setup(cmd))
        return exit_code;

    /* the VxDs (3.1's order: SHELL, then VMD and VKD) */
    shell = vxd_find(SHELL_ID);
    if (!shell) {
        refuse(IDS_NOSHELL, EXIT_SETUP);
        return exit_code;
    }
    r = shell_call(0, 0x1684, 0xFFFF0017L, 0, 0, 0);
    sysvm = r->ebx;
    vmd = vxd_find(VMD_ID);
    vkd = vxd_find(VKD_ID);
    if (vmd) { sr.eax = 0; vxd_call(vmd, &sr); }
    if (vkd) { sr.eax = 0; vxd_call(vkd, &sr); }

    /* the grabber */
    eps.RNG1DSSEL = 0;
    GrbGetTextColor(&eps, 0x00FFFFFFL);
    GrbGetTextColor(&eps, 0);
    load_fonts();
    CheckGRBVersion(&eps);
    eps.WhtBrshH = (WORD)GetStockObject(WHITE_BRUSH);
    eps.BlkBrshH = (WORD)GetStockObject(BLACK_BRUSH);
    eps.hThisInst = (WORD)hi;

    /* the window: an icon while the VM is full screen */
    hwnd = CreateWindow("tty", title,
                        WS_OVERLAPPEDWINDOW | WS_HSCROLL | WS_VSCROLL | WS_CLIPSIBLINGS | WS_MINIMIZE,
                        0, 0, CW_USEDEFAULT, 0, NULL, NULL, hi, NULL);
    if (!hwnd) {
        free_fonts();
        return 0;
    }
    eps.WindHand = (WORD)hwnd;
    SetScrollRange(hwnd, SB_HORZ, 0, 0, FALSE);
    SetScrollRange(hwnd, SB_VERT, 0, 0, FALSE);
    box_icon = LoadIcon(hi, MAKEINTRESOURCE(1));
    dde_ask();                          /* (3.1: before the control menu) */
    build_menu();
    allowclose = (pif.d386[D386_F0] & 0x01) != 0;
    SendMessage(hwnd, WM_SETHOTKEY, 0, 0);
    ShowWindow(hwnd, SW_SHOWMINNOACTIVE);

    /* SHELL: our event procedure and the flat selector (function 9) */
    ep = woa_eventproc();
    evblk.d4 = 0x0F;
    evblk.off = LOWORD(ep);
    evblk.sel = HIWORD(ep);
    r = shell_call(9, 0, 0, 0, 0, (DWORD)(WORD)&evblk);
    eps.RNG1DSSEL = LOWORD(r->edx);

    /* the VM (function 3): the block as 3.1's WINOA386 fills it */
    cblk.prog_off = (WORD)program; cblk.prog_sel = ds_;
    cblk.tail_off = (WORD)tail; cblk.tail_sel = ds_;
    cblk.dir_off = (WORD)directory; cblk.dir_sel = ds_;
    cblk.hwnd = (WORD)hwnd;
    cblk.hinst = (WORD)hi;
    lstrcpyn(cblk.title, title, sizeof cblk.title);
    /* the registers as 3.1's WINOA386 gives them: EAX 1902h, EBX F0h,
       ESI 8 for every PIF observed; ECX 07C7h with the 386 data's +12h
       (XMS locked, fast paste, lock memory) in bits 16-23 (tests/
       pifread.sh; their meaning is UNVERIFIED) */
    r = shell_call(3, 0x1902, 0xF0, 0x07C7 | ((DWORD)pif.d386[D386_F2] << 16), 8, (DWORD)(WORD)&cblk);
    if ((r->flags & 1) || !r->eax) {
        /* once more with Windows' memory put together. (Function 3 has made
           the block's pointers linear: again as they were) */
        GlobalCompact((DWORD)-1);
        cblk.prog_off = (WORD)program; cblk.prog_sel = ds_;
        cblk.tail_off = (WORD)tail; cblk.tail_sel = ds_;
        cblk.dir_off = (WORD)directory; cblk.dir_sel = ds_;
        r = shell_call(3, 0x1902, 0xF0, 0x07C7 | ((DWORD)pif.d386[D386_F2] << 16), 8, (DWORD)(WORD)&cblk);
    }
    if ((r->flags & 1) || !r->eax) {
        refuse(IDS_NOMEM, EXIT_MEMORY);
        ended = TRUE;
        DestroyWindow(hwnd);
        free_fonts();
        return exit_code;
    }
    vm = r->eax;
    SetWindowLong(hwnd, 0, vm);
    eps.ThisVMHand = vm;
    eps.VM1_Hnd = vm;
    running = TRUE;
    if (cblk.flags[0] & 0x04) {
        /* windowed from the start (the PIF's Display Usage; 3.1: SHELL 5
           to the System VM (EDI 0), 5 to the VM (EDI 1), 15h, then the
           window shows the VM's screen: tests/pifread.sh edwin) */
        focus(sysvm, 0);
        focus(vm, 1);
        shell_call(0x15, 0, vm, 0, (DWORD)(WORD)hwnd, 0);
        windowed = TRUE;
        fresh = TRUE;
        eps.EPStatusFlags |= EPS_WINDOWED;
        eps.EPStatusFlags &= ~EPS_STATEVALID;
        /* (3.1: the window shown at USER's size, painted empty; sized,
           its scroll bars set and the caret made at the VM's first
           display event: no grabber call before that one, whose
           GetDisplayUpd and SetPaintFnt then see the VM's own mode and
           paint its whole screen; w16 called SetPaintFnt first and the
           grabber then painted only the cells changed after it) */
        ShowWindow(hwnd, SW_SHOWNORMAL);
        UpdateWindow(hwnd);
    } else {
        focus(vm, MAKELONG(1, ds_));
        shell_call(0x15, 0, vm, 0, (DWORD)(WORD)hwnd, 0);
    }

    wm_created = RegisterWindowMessage("OTHERWINDOWCREATED");
    wm_destroyed = RegisterWindowMessage("OTHERWINDOWDESTROYED");
    RegisterShellHook(hwnd, 1);
    hotkeys_due = PostMessage(hwnd, WM_HOTKEYS, 0, 0);
    while (GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    free_fonts();
    return exit_code;
}
