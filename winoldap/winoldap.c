/*
 * winoldap.c - w16's WINOLDAP.MOD: running DOS programs from Standard-mode
 * Windows (ARCHITECTURE.md 9.8). Public domain (CC0 1.0, LICENSE).
 *
 * Everything here was observed black-box on Windows 3.1 (tests/worun.sh,
 * the WO probes; Microsoft's WINOLDAP.MOD, WSWAP.EXE and DSWAP.EXE were
 * never disassembled): KERNEL starts this module as a task for a DOS
 * program, with the command line "args NUL path LF" (WO1). It reads the
 * program's PIF (the published PIF format; the fields Windows 3.1's reads,
 * in its order: WO2), describes the program in WIN.COM's switcher block
 * (INT 2Fh 4A05h SI=5, ARCHITECTURE.md 9.5), disables Windows' devices
 * (DisableOEMLayer) and asks DOSX for the switch (INT 2Fh 4B80h + a DOS
 * call): WSWAP swaps Windows out and WIN.COM runs DSWAP, which runs the
 * program. When the user switches back (Alt+Tab, Ctrl+Esc, Alt+Esc) or the
 * program ends, WSWAP swaps Windows in and the DOS call returns. While the
 * program is swapped out this task keeps an icon; opening it switches back.
 */
#include <windows.h>
#include "winoldap.h"
#include "pifread.h"
#ifndef GCW_ATOM
#define GCW_ATOM (-32)
#endif
#ifndef WM_GETHOTKEY
#define WM_GETHOTKEY 0x0033
#endif

/* KERNEL / USER exports not in OpenWatcom's windows.h */
extern void FAR PASCAL DisableOEMLayer(void);   /* USER.4 */
extern void FAR PASCAL EnableOEMLayer(void);    /* USER.3 */
extern BOOL FAR PASCAL IsWinOldApTask(HTASK);     /* KERNEL.158 */
extern void FAR PASCAL WinOldApCall(WORD mode);   /* KERNEL.151 (Schulman ch. 5) */

/* woasm.asm */
extern DWORD __cdecl woa_block(void);
extern WORD __cdecl woa_segsel(WORD seg);
extern DWORD __cdecl woa_selbase(WORD sel);
extern void __cdecl woa_switch(void);
extern WORD __cdecl woa_memtop(void);
extern DWORD __cdecl woa_diskfree(int drive);
/* shell/start.asm */
extern int __cdecl dos_chdir(const char FAR *path);
extern void __cdecl dos_setdrive(int drive);

/* ---- WIN.COM's switcher block (offsets observed, ARCHITECTURE.md 9.8) ---- */
#define B_TAIL      0x005       /* the program's command tail: length, text, CR */
#define B_GRABBER   0x087       /* the 286 grabber's path */
#define B_SWAPDIR   0x0D7       /* swap directories (WIN.COM) */
#define B_SWAPDIR2  0x11B
#define B_172       0x172       /* WSWAP: 08h when the switch failed */
#define B_173       0x173       /* FFFFh as a switch starts */
#define B_177       0x177
#define B_178       0x178       /* bit 08h: Ctrl+Esc (run the Task List) */
#define B_17A       0x17A       /* 0Fh 10h (the title screen's colours) tasks windows */
#define B_COUNT     0x17C       /* tasks in the list (not counting Windows') */
#define B_17D       0x17D       /* those of them that are Windows' windows */
#define B_17E       0x17E       /* 0Fh as a switch starts */
#define B_DOSMEM    0x183       /* paragraphs DOS programs get */
#define B_LINEAR    0x185       /* linear address of a buffer for Windows' low memory */
#define B_PROGRAM   0x189       /* the program's path (else DOSX's) */
#define B_RECORDS   0x1D9       /* task records: name at +0 */
#define REC_SIZE    0x32
#define NREC        16          /* records 0-15; 15 is Windows itself */
#define R_WINDOWS   15
#define R_1F        0x1F        /* a DOS program's KB Required (word) */
#define R_21        0x21        /* FFFFFFFFh for a Windows application's */
#define R_25        0x25        /* its shortcut key: E0h or 0, the scan code, */
#define R_26        0x26        /* 02h Shift, 04h Ctrl, 08h Alt */
#define R_27        0x27
#define R_FLAGS     0x28        /* 0Ch new DOS program, 04h swapped out, 06h Windows application, 46h Windows */
#define R_KIND      0x29        /* 80h free, 00h DOS program, 28h Windows application, 68h Windows */
#define R_NEXT      0x2A        /* the next record in switching order */
#define R_SESSION   0x2B        /* the swap file (session) it lives in */
#define R_2C        0x2C
#define R_2D        0x2D
#define R_HWND      0x30
#define NAME_MAX    0x1E

static BYTE FAR *blk;           /* through a selector for its segment */
static char dosx_path[80];      /* what B_PROGRAM held before we wrote it */

static HINSTANCE hinst;
static HWND hwnd;
static int rec = -1;            /* our record */
static char title[NAME_MAX + 2];
static char program[128];       /* full path */
static char tail[130];          /* command tail text (DOS allows 127) */
static char grabber[128];
static BOOL started, ended;
static DWORD linear;
static HGLOBAL hbuf;

/* ---- strings ---- */
static char sbuf[300];

static int message(int id, UINT flags)
{
    LoadString(hinst, id, sbuf, sizeof sbuf);
    return MessageBox(hwnd, sbuf, title[0] ? title : "WINOLDAP", flags);
}

/* string 9: "X" becomes the drive letter, the K figure goes after
   "Desired disk space:" (as Windows 3.1 shows them) */
static void disk_message(char drive, WORD kb)
{
    char *p, num[12];
    int i;
    LoadString(hinst, IDS_NODISK, sbuf, sizeof sbuf);
    for (p = sbuf; *p && *p != 'X'; p++)
        ;
    if (*p) {               /* the letter stands 20 blanks (measured on the screen) into the field */
        *p = ' ';
        for (i = 1; i < 20 && p[i] == ' '; i++)
            ;
        if (i == 20)
            p[20] = drive;
    }
    for (p = sbuf; *p && *p != ':'; p++)
        ;
    if (*p) {
        wsprintf(num, " %u K", kb);
        for (i = 0; num[i] && p[1 + i]; i++)
            p[1 + i] = num[i];
    }
    MessageBox(hwnd, sbuf, title, MB_OK | MB_ICONEXCLAMATION);
}

/* ---- the PIF (winoldap/pifread.c: as Windows 3.1's WINOLDAP reads it) ---- */
static PIFDATA pif;
static char param_buf[64];         /* the Parameters dialog's */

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

/* "C:\DIR\NAME.EXT" -> "NAME" (as given) */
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

static BOOL exists(const char *name, char *full)
{
    OFSTRUCT of;
    if (OpenFile(name, &of, OF_READ | OF_EXIST) == HFILE_ERROR)
        return FALSE;
    if (full)
        lstrcpy(full, of.szPathName);
    return TRUE;
}

/* a variable from our DOS environment */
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

/* ---- the block ---- */
static BYTE FAR *recp(int r)
{
    return blk + B_RECORDS + r * REC_SIZE;
}

/** @brief The highest record that is free. @return -1: none */
static int free_record(void)
{
    int r;
    for (r = R_WINDOWS - 1; r >= 0; r--)
        if (recp(r)[R_KIND] == 0x80)
            return r;
    return -1;
}

static void set_name(BYTE FAR *r, const char FAR *s)
{
    int i;
    for (i = 0; i < NAME_MAX && s[i]; i++)
        r[i] = s[i];
    r[i] = 0;
}

/* move record r to the front of the switching order (after Windows') */
static void move_front(int r)
{
    BYTE FAR *w = recp(R_WINDOWS);
    int p = R_WINDOWS, guard;
    if (r < 0 || r >= R_WINDOWS || w[R_NEXT] == r)
        return;
    for (guard = 0; guard < NREC; guard++) {    /* unlink */
        BYTE FAR *q = recp(p);
        if (q[R_NEXT] == r) {
            q[R_NEXT] = recp(r)[R_NEXT];
            break;
        }
        p = q[R_NEXT];
        if (p >= NREC || p == R_WINDOWS)
            return;
    }
    recp(r)[R_NEXT] = w[R_NEXT];
    w[R_NEXT] = (BYTE)r;
}

/**
 * @brief A record out of the switching order and free.
 * @param r its number
 */
static void drop_record(int r)
{
    int p = R_WINDOWS, guard;
    for (guard = 0; guard < NREC; guard++) {
        BYTE FAR *q = recp(p);
        if (q[R_NEXT] == r) {
            q[R_NEXT] = recp(r)[R_NEXT];
            break;
        }
        p = q[R_NEXT];
        if (p >= NREC)
            break;
    }
    recp(r)[R_FLAGS] = 0;
    recp(r)[R_KIND] = 0x80;
    recp(r)[R_SESSION] = recp(r)[R_2C] = recp(r)[R_2D] = 0;
    *(WORD FAR *)(recp(r) + R_HWND) = 0xFFFF;
    if (blk[B_COUNT])
        blk[B_COUNT]--;
}

/** @brief The records of Windows' windows away: they are made anew for each
 *         switch (Windows 3.1's; SWHK, tests/swap.sh hotwin). */
static void drop_windows(void)
{
    int r;
    for (r = 0; r < R_WINDOWS; r++)
        if ((recp(r)[R_KIND] & 0xA0) == 0x20)
            drop_record(r);
    blk[B_17D] = 0;
    recp(R_WINDOWS)[R_KIND] |= 0x40;
}

/**
 * @brief A window's shortcut key into its record, as the keyboard sends it.
 * @param r the record
 * @param w the window: WM_GETHOTKEY says which (virtual key, HOTKEYF_)
 */
static void hot_key(BYTE FAR *r, HWND w)
{
    WORD k = IsWindow(w) ? (WORD)SendMessage(w, WM_GETHOTKEY, 0, 0L) : 0;
    BYTE f = HIBYTE(k), scan = k ? (BYTE)MapVirtualKey(LOBYTE(k), 0) : 0;
    r[R_25] = scan && (f & 0x08) ? 0xE0 : 0;    /* an extended key */
    r[R_26] = scan;
    r[R_27] = !scan ? 0 : (BYTE)((f & 0x01 ? 0x02 : 0) | (f & 0x02 ? 0x04 : 0) | (f & 0x04 ? 0x08 : 0));
}

/**
 * @brief Is it one of the windows a DOS program can switch to?
 * @param w a top-level window
 * @return TRUE: seen, no other window's, with a title, not a DOS program's
 */
static BOOL listed(HWND w)
{
    /* (GCW_ATOM: a DOS program's whose task KERNEL does not know as one:
       ours on Microsoft's KERNEL) */
    return w != hwnd && GetClassWord(w, GCW_ATOM) != GetClassWord(hwnd, GCW_ATOM) && IsWindowVisible(w) && !GetWindow(w, GW_OWNER) &&
        !IsWinOldApTask(GetWindowTask(w)) && GetWindowTextLength(w);
}

/** @brief A record for a window, first in the switching order. */
static void add_window(HWND w)
{
    int r = free_record();
    BYTE FAR *q;
    char t[NAME_MAX + 1];
    if (r < 0)
        return;
    q = recp(r);
    q[R_1F] = q[R_1F + 1] = 0;
    q[R_21] = q[R_21 + 1] = q[R_21 + 2] = q[R_21 + 3] = 0xFF;
    q[R_FLAGS] = 0x06;
    q[R_KIND] = 0x28;
    q[R_SESSION] = R_WINDOWS;
    q[R_2C] = 0x10;
    q[R_2D] = 0;
    q[R_NEXT] = recp(R_WINDOWS)[R_NEXT];
    recp(R_WINDOWS)[R_NEXT] = (BYTE)r;
    blk[B_COUNT]++;
    blk[B_17D]++;
    t[0] = 0;
    GetWindowText(w, t, sizeof t);
    AnsiToOem(t, t);
    set_name(q, t);
    *(WORD FAR *)(q + R_HWND) = (WORD)w;
    hot_key(q, w);
}

/**
 * @brief The switching order for DOS programs: Windows' windows and the DOS
 *        programs swapped out as they lie on the screen, the top one first
 *        (3.1: records from 14 down for the windows from the bottom up).
 * @param room so many records must stay free
 */
static void list_windows(int room)
{
    HWND w;
    int r, n = 0;
    BOOL any = FALSE;
    drop_windows();
    for (r = 0; r < R_WINDOWS; r++)
        if (recp(r)[R_KIND] == 0x80)
            n++;
    n -= room;
    /* (too many: those at the bottom are left out, Windows itself stands
       for them) */
    for (w = GetWindow(GetDesktopWindow(), GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT))
        if (listed(w) && --n < 0)
            break;
    if (w) {
        char t[NAME_MAX + 1];
        LoadString(hinst, IDS_MORE, t, sizeof t);
        set_name(recp(R_WINDOWS), t);
        recp(R_WINDOWS)[R_KIND] &= ~0x40;
        w = GetWindow(w, GW_HWNDPREV);
    } else
        w = GetWindow(GetWindow(GetDesktopWindow(), GW_CHILD), GW_HWNDLAST);
    for (; w; w = GetWindow(w, GW_HWNDPREV)) {
        if (listed(w)) {
            add_window(w);
            any = TRUE;
            continue;
        }
        for (r = 0; r < R_WINDOWS; r++)
            if (!(recp(r)[R_KIND] & 0xA0) && *(WORD FAR *)(recp(r) + R_HWND) == (WORD)w) {
                move_front(r);
                hot_key(recp(r), w);
            }
    }
    /* Windows 3.1's WINOLDAP looks for another window here and never
       finds one when the shell has no window (it stops, ARCHITECTURE.md
       9.7); WSWAP needs a Windows application in its list to come back
       to, so w16 enters the desktop then */
    if (!any)
        add_window(GetDesktopWindow());
}

/* the tail in its field (05h-86h: length, text, CR): 3.1 writes tails of
   127 and 128 characters there as they are (tests/winoldap.sh lb127,
   lb128); a longer one it writes whole, over the grabber's path at 87h,
   and its switch then fails with "Cannot find the file WINOLDAP.GRB"
   (longbat, 131; longbatargs, 166). w16 cuts it to the 128 that fit and
   runs the program (the audit's H1) */
static void write_tail(void)
{
    int n = lstrlen(tail), i;
    if (n > B_GRABBER - B_TAIL - 2)
        n = B_GRABBER - B_TAIL - 2;
    blk[B_TAIL] = (BYTE)n;
    for (i = 0; i < n; i++)
        blk[B_TAIL + 1 + i] = tail[i];
    blk[B_TAIL + 1 + n] = '\r';
}

/* a string in a field of the block max bytes long (the NUL counted; the
   fields are 3.1's, sized for DOS's 80-byte paths: 87h-D6h, 189h-1D8h) */
static void put_string(int off, const char *s, int max)
{
    int i;
    for (i = 0; i < max - 1 && s[i]; i++)
        blk[off + i] = s[i];
    blk[off + i] = 0;
}

/* debugging aid: when C:\WOA.DBG exists, each switch appends the block
   (540h bytes, binary) to it, for tools/woblk.py-style comparisons with
   WO2's snapshots when Windows does not come back to flush them */
static void debug_block(void)
{
    OFSTRUCT of;
    HFILE f = OpenFile("C:\\WOA.DBG", &of, OF_WRITE);
    if (f == HFILE_ERROR)
        return;
    _llseek(f, 0, 2);
    _lwrite(f, (LPCSTR)blk, 0x540);
    _lclose(f);
}

/* the PIF's settings in a DOS program's record, as Windows 3.1's WINOLDAP
   writes them (tests/pifread.sh: WO2's snapshots, one setting changed at
   a time; what WSWAP and DSWAP do with them is theirs):
     +1Fh  KB Required (22h), at least 128 (also for -1)
     +28h  01h prevent program switch, or the program uses COM1-COM4 or
           the keyboard directly (63h 04h, 80h, 40h; the 286 section's
           4000h, 8000h; 16Fh 10h); 02h graphics (63h 02h); 04h close
           window on exit (63h 10h); 08h DSWAP's MS-DOS Prompt banner
           (COMMAND.COM but for COMMAND /C ...: WO2, boot-test; with the
           parameters "stdargs" 3.1 showed it too, edcmd)
     +29h  the reserved keys: 01h Alt+Tab, 02h Alt+Esc, 04h Ctrl+Esc (the
           286 flags 01h, 02h, 10h); 08h no save screen (20h); 10h no
           screen exchange (63h 08h, or Alt+PrtSc or PrtSc reserved: 04h,
           08h)
   Not acted on (no change seen): 63h 01h and 20h, EDh, 16Fh but 10h,
   170h, the 286 flags' 40h. UNVERIFIED: the XMS KB limit and required
   (WO2 recorded no block at the switch with them set; DSWAP's program
   got less memory) */
/* a tail that runs a command: "/C" (case aside) in it */
static BOOL has_slash_c(const char *t)
{
    for (; *t; t++)
        if (t[0] == '/' && (t[1] | 0x20) == 'c')
            return TRUE;
    return FALSE;
}

static void rec_pif(BYTE FAR *r)
{
    WORD kb = pif.minmem, f = pif.flags286;
    BYTE fl = 0, k = 0;
    if (!pif.opened || kb == 0xFFFF || kb < 128)
        kb = 128;
    *(WORD FAR *)(r + R_1F) = kb;
    if ((pif.flags & (PIFF_NOSWITCH | PIFF_COM1 | PIFF_COM2)) || (f & 0xC000) || (pif.w_16f & 0x10))
        fl |= 0x01;
    if (pif.flags & PIFF_GRAPHICS)
        fl |= 0x02;
    if ((pif.flags & PIFF_CLOSE) || !pif.opened)
        fl |= 0x04;
    if (!lstrcmpi(base_name(program), "COMMAND.COM") && !has_slash_c(tail))
        fl |= 0x08;
    if (f & 0x01) k |= 0x01;
    if (f & 0x02) k |= 0x02;
    if (f & 0x10) k |= 0x04;
    if (f & 0x20) k |= 0x08;
    if ((f & 0x0C) || (pif.flags & PIFF_NOSCREEN))
        k |= 0x10;
    r[R_FLAGS] = fl;
    r[R_KIND] = k;
}

/* ---- the switch ---- */
static void do_switch(void)
{
    HWND target;
    /* the buffer WSWAP keeps Windows' low memory in while the program
       runs: allocated for each switch and freed after it, as Windows 3.1's
       (its INT 31h 0006h comes before every INT 2Fh 4B80h, and the address
       at 185h changes between switches). Its size is block 183h (the
       paragraphs DOS programs get) times 16 plus 1000 bytes, fixed and
       zero-initialised: Microsoft's WINOLDAP on w16's KERNEL asks
       GlobalAlloc(0040h, 9DB08h) with 183h = 9D72h, and on Windows 3.1's
       KRNL286 the buffer's selector has limit DB0Fh (9DB10h bytes); with
       16 KB less DOS memory (LOADFIX -16) 183h = 9926h and the limit 964Fh
       (99650h = 99648h rounded to a paragraph). WSWAP writes more than
       640 KB - 1600h:0 there: on w16's KRNL286 the image starts at 03FBh,
       so a buffer of (top - 1600h) x 16 bytes was overrun.
       Taken before the block is touched: without it nothing changes there
       (w16 had already entered a new program's record, which stayed in
       WSWAP's list with no task behind it; 3.1's WINOLDAP went on with
       the switch, and Windows did not come back: winoldap.sh nomem) */
    hbuf = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT,
                       ((DWORD)*(WORD FAR *)(blk + B_DOSMEM) << 4) + 1000);
    if (!hbuf) {
        message(IDS_NOMEM, MB_OK | MB_ICONEXCLAMATION);
        if (!started) {
            ended = TRUE;
            DestroyWindow(hwnd);
        }
        return;
    }
    blk[B_172] = 0;                 /* (00h as each switch starts: WO2) */
    blk[B_173] = blk[B_173 + 1] = 0xFF;
    blk[B_178] &= ~0x08;
    blk[B_17E] = R_WINDOWS;
    list_windows(started ? 0 : 1);
    if (!started) {
        write_tail();
        put_string(B_GRABBER, grabber, B_SWAPDIR - B_GRABBER);
        blk[B_17A] = R_WINDOWS;
        blk[B_17A + 1] = 0x10;
        put_string(B_PROGRAM, program, B_RECORDS - B_PROGRAM);
    } else
        put_string(B_PROGRAM, dosx_path, B_RECORDS - B_PROGRAM);
    if (!started) {
        BYTE FAR *r;
        rec = free_record();
        if (rec < 0) {
            GlobalFree(hbuf);
            hbuf = NULL;
            drop_windows();
            message(IDS_TOOMANY, MB_OK | MB_ICONEXCLAMATION);
            ended = TRUE;
            DestroyWindow(hwnd);
            return;
        }
        r = recp(rec);
        set_name(r, title);
        *(WORD FAR *)(r + R_HWND) = (WORD)hwnd;
        rec_pif(r);
        hot_key(r, hwnd);
        r[R_NEXT] = recp(R_WINDOWS)[R_NEXT];
        recp(R_WINDOWS)[R_NEXT] = (BYTE)rec;
        blk[B_COUNT]++;
    } else
        move_front(rec);
    linear = woa_selbase(SELECTOROF(GlobalLock(hbuf)));
    *(DWORD FAR *)(blk + B_LINEAR) = linear;
    started = TRUE;
    debug_block();
    DisableOEMLayer();
    woa_switch();
    /* DOSX's path back at 189h: Microsoft's WINOLDAP leaves it there
       after the program, and WSWAP, started again for a restart
       (ExitWindows(EW_RESTARTWINDOWS), ExitWindowsExec), runs what 189h
       names. With the program's path left there, a restart after an
       MS-DOS Prompt ran COMMAND.COM instead of DOSX, with Windows 3.1's
       WIN.COM too (boot-test woarestart; WIN.COM's audit,
       docs/notes/win-audit-triage.md H1, in git history) */
    if (dosx_path[0])
        put_string(B_PROGRAM, dosx_path, B_RECORDS - B_PROGRAM);
    EnableOEMLayer();
    GlobalUnlock(hbuf);
    GlobalFree(hbuf);
    hbuf = NULL;
    if (blk[B_172] && recp(rec)[R_KIND] != 0x80) {
        /* the switch failed (172h = 08h with no room for the swap file,
           after the disk-space warning): Windows 3.1's WINOLDAP ends then
           and its icon goes. UNVERIFIED: what it does with the record;
           w16 gives it back */
        drop_record(rec);
    }
    /* the window to go to; the windows' records are gone then */
    target = NULL;
    if (blk[B_17E] < R_WINDOWS && (recp(blk[B_17E])[R_KIND] & 0xA0) == 0x20)
        target = (HWND)*(WORD FAR *)(recp(blk[B_17E]) + R_HWND);
    drop_windows();
    if (recp(rec)[R_KIND] == 0x80) {            /* the program has ended */
        ended = TRUE;
        *(WORD FAR *)(recp(rec) + R_HWND) = 0xFFFF;
        DestroyWindow(hwnd);
        return;
    }
    /* swapped out: WSWAP left at 17Eh the record to come back to; for a
       Windows application, its window to the top with our icon next in Z
       order, so that USER's Alt+Tab from there comes back to this program
       (as with Windows 3.1: with two prompts swapped out, Alt+Tab returned
       to the one left last); an icon is opened (3.1: SWHK's messages). Record 15, Windows
       itself (Alt+Shift+Esc): all as it was left */
    if (!(blk[B_178] & 0x08)) {     /* (after Ctrl+Esc: the Task List) */
        if (target && target != hwnd && IsWindow(target) && target != GetDesktopWindow()) {
            BringWindowToTop(hwnd);
            if (IsIconic(target))
                ShowWindow(target, SW_SHOWNORMAL);
            else
                SetWindowPos(target, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        }
    }
    if (blk[B_178] & 0x08) {                    /* Ctrl+Esc */
        /* the Task List as USER starts it: SYSTEM.INI [boot] taskman.exe=
           with "0 0" (probe TM1 as taskman.exe= on 3.1: Microsoft's
           WINOLDAP's Ctrl+Esc ran it with that command line, SW_SHOWNORMAL;
           ARCHITECTURE.md 15.5) */
        char cmd[0x92];
        int n = GetPrivateProfileString("boot", "taskman.exe", "taskman.exe", cmd, 0x82, "SYSTEM.INI");
        lstrcpy(cmd + n, " 0 0");
        WinExec(cmd, SW_SHOWNORMAL);
    }
}

/* ---- the window ---- */
LRESULT FAR PASCAL WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    /* no text to WM_GETTEXT (3.1: GetWindowText of Microsoft's WINOLDAP's
       window gives "", probe TM1, and the Task List does not list it,
       while USER titles its icon with the program's name, the window's
       own text: ARCHITECTURE.md 15.5) */
    case WM_GETTEXT:
        if (wp && lp)
            *(LPSTR)lp = 0;
        return 0;
    case WM_GETTEXTLENGTH:
        return 0;
    case WM_QUERYOPEN:
        PostMessage(h, WM_USER, 0, 0);
        return FALSE;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_RESTORE || (wp & 0xFFF0) == SC_MAXIMIZE) {
            PostMessage(h, WM_USER, 0, 0);
            return 0;
        }
        if ((wp & 0xFFF0) == SC_CLOSE) {
            message(IDS_STILLACTIVE, MB_OK | MB_ICONEXCLAMATION);
            return 0;
        }
        break;
    case WM_QUERYENDSESSION:
        message(IDS_QUITFIRST, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    case WM_CLOSE:
        if (!ended) {
            message(IDS_STILLACTIVE, MB_OK | MB_ICONEXCLAMATION);
            return 0;
        }
        break;
    case WM_TIMER:
        KillTimer(h, 1);
        /* fall through */
    case WM_USER:
        if (!ended)
            do_switch();
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(h, msg, wp, lp);
}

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

/* ---- start-up ---- */
static BOOL setup(LPSTR cmd)
{
    char path[128], args[130], name[80 + 4];
    char pifpath[128 + 4];
    BOOL from_pif;
    DWORD b;
    int i, n;

    /* "args NUL path LF" (WO1), read no further than the PDB's end: w16's
       KERNEL cuts a tail at 7Eh bytes, so the NUL or the path can be
       missing (126 characters of arguments: the NUL went, and the path
       was looked for past the PDB selector's limit, FFh; the audit's H2) */
    {
        DWORD lim = GetSelectorLimit(SELECTOROF(cmd));
        DWORD r = lim >= OFFSETOF(cmd) ? lim - OFFSETOF(cmd) + 1 : 0;
        UINT room = r > 0xFFFF ? 0xFFFF : (UINT)r;
        for (n = 0; (UINT)n < room && cmd[n] && n < (int)sizeof args - 1; n++)
            args[n] = cmd[n];
        args[n] = 0;
        if ((UINT)n < room && !cmd[n]) {
            cmd += n + 1;
            room -= n + 1;
        } else
            room = 0;
        for (i = 0; (UINT)i < room && cmd[i] && cmd[i] != '\n' && cmd[i] != '\r' && i < (int)sizeof path - 1; i++)
            path[i] = cmd[i];
        path[i] = 0;
    }

    b = woa_block();
    if (!b) {
        stem(path, title, sizeof title);
        message(IDS_NOSWITCHER, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    blk = (BYTE FAR *)MAKELP(woa_segsel(HIWORD(b)), LOWORD(b));
    if (!SELECTOROF(blk)) {         /* (DPMI 0002h failed: no descriptor) */
        stem(path, title, sizeof title);
        message(IDS_NOSWITCHER, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    /* what to put back at 189h when resuming: DOSX's path as WIN.COM
       wrote it. A second instance finds another program's path there;
       Windows 3.1's then still writes DOSX's (WO2): w16 takes it from the
       block when it is DOSX's, else from an earlier instance (new instances
       get a copy of the first one's data), else builds it as WIN.COM does
       (lower-case "system") */
    if (!dosx_path[0]) {
        for (i = 0; i < 79 && blk[B_PROGRAM + i]; i++)
            dosx_path[i] = blk[B_PROGRAM + i];
        dosx_path[i] = 0;
        if (!has_ext(dosx_path, "\\DOSX.EXE")) {
            /* (WIN.COM's way: "C:\" keeps its one backslash; a Windows
               directory too long for the field leaves it empty) */
            char wd[144];
            UINT k = GetWindowsDirectory(wd, sizeof wd);
            dosx_path[0] = 0;
            if (k && k < sizeof wd) {
                if (wd[k - 1] == '\\')
                    wd[--k] = 0;
                if (k + 16 < sizeof dosx_path)
                    wsprintf(dosx_path, "%s\\system\\dosx.exe", (LPSTR)wd);
            }
        }
    }

    /* the PIF: the one given, else NAME.PIF beside the program, NAME.PIF
       on the search path, _DEFAULT.PIF (the order Windows 3.1 opens them) */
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
    pif_read(pifpath, &pif, PIF_286);   /* (none: the fields stay empty) */

    /* the title: the PIF's, else the PIF's (or the program's) name in
       capitals (3.1: a blank title in C:\PROBE.PIF gave "PROBE") */
    lstrcpy(title, pif.title);
    if (!title[0]) {
        stem(path, title, sizeof title);
        AnsiUpper(title);
    }

    if (has_ext(path, ".PIF")) {
        /* the program the PIF names; COMMAND.COM is COMSPEC's */
        if (!lstrcmpi(pif.program, "COMMAND.COM") && get_env("COMSPEC", program, sizeof program))
            ;
        else if (!exists(pif.program, program)) {
            /* (3.1: string 44, "Make sure the path ...", titled with the
               program as the PIF names it; tests/pifread.sh edprogbad) */
            lstrcpyn(title, pif.program, sizeof title);
            message(IDS_NOPIFFILE, MB_OK | MB_ICONEXCLAMATION);
            return FALSE;
        }
    } else if (!exists(path, program)) {
        stem(path, title, sizeof title);
        message(IDS_NOFILE, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    /* the parameters: arguments given to WinExec as they are (WO2: "hello
       world"), else the PIF's after a blank, as DOS command tails have,
       their own blanks kept (tests/pifread.sh: "  sa  sb  " gave "   sa
       sb  ", 64 characters without a NUL all 64); "?" shows the
       Parameters dialog first */
    from_pif = !args[0];
    lstrcpy(tail, from_pif ? pif.params : args);
    if (!from_pif)
        trim(tail);
    if (from_pif && tail[0] == '?' && tail[1] == 0) {
        tail[0] = 0;
        if (DialogBox(hinst, MAKEINTRESOURCE(IDD_PARAMS), NULL, (DLGPROC)MakeProcInstance((FARPROC)DialogProc, hinst)) <= 0)
            return FALSE;
        lstrcpy(tail, param_buf);
    }
    if (from_pif && tail[0]) {
        char t2[130];
        t2[0] = ' ';
        lstrcpyn(t2 + 1, tail, sizeof t2 - 1);
        lstrcpy(tail, t2);
    }
    /* a batch file named by a PIF runs through COMMAND.COM: " /c FILE"
       and a blank before the parameters (3.1: Z:\COMMAND.COM, " /c
       C:\WC1.BAT  stdargs") */
    if (has_ext(path, ".PIF") && has_ext(program, ".BAT") && get_env("COMSPEC", name, sizeof name)) {
        char t2[sizeof program + sizeof tail + 8];   /* (140 was overrun: H3) */
        wsprintf(t2, " /c %s %s", (LPSTR)program, (LPSTR)tail);
        lstrcpyn(tail, t2, sizeof tail);
        lstrcpy(program, name);
    }
    /* the PIF's start-up directory becomes the current one (WC1 under
       Windows 3.1 found itself in it); the switch block has no field for
       it */
    if (pif.directory[0]) {
        if (pif.directory[1] == ':')
            dos_setdrive((pif.directory[0] | 0x20) - 'a');
        if (dos_chdir(pif.directory)) {
            message(IDS_NODIR, MB_OK | MB_ICONEXCLAMATION);
            return FALSE;
        }
    }

    /* the icon (Windows 3.1's shows while its later messages are up) */
    hwnd = CreateWindow("WOA", title,
                        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPSIBLINGS | WS_MINIMIZE,
                        CW_USEDEFAULT, 0, CW_USEDEFAULT, 0, NULL, NULL, hinst, NULL);
    if (!hwnd)
        return FALSE;
    ShowWindow(hwnd, SW_SHOWMINNOACTIVE);

    /* KERNEL closes the files it keeps open (module files): Windows 3.1's
       WINOLDAP does it here (DOSBox-X file log: they all close after the
       program is checked, before the grabber is looked for; Schulman: what
       WinOldApCall does for a mode other than 0). Without it DOS ran out of
       file handles for WSWAP at the second switch ("Fatal exit! Windows
       cannot be swapped back"). */
    WinOldApCall(1);

    /* the grabber: SYSTEM.INI [boot] 286grabber= */
    GetPrivateProfileString("boot", "286grabber", "", name, sizeof name, "SYSTEM.INI");
    if (!name[0] || !exists(name, grabber)) {
        message(IDS_NOGRABBER, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    /* room for the program's swap file on the swap drive: the memory DOS
       programs get (block 183h, paragraphs; 96ACh = 603 K in DOSBox),
       observed with no TEMP and no hard disk: "A", "603 K" */
    {
        DWORD need = (DWORD)*(WORD FAR *)(blk + B_DOSMEM) << 4;
        char d = blk[B_SWAPDIR];
        if (d >= 'a' && d <= 'z')
            d -= 'a' - 'A';
        if (d >= 'A' && d <= 'Z' && woa_diskfree(d - 'A' + 1) < need) {
            /* a warning: Windows 3.1's switches all the same (WO2) */
            disk_message(d, (WORD)((need + 1023) >> 10));
        }
    }
    if (free_record() < 0) {
        message(IDS_TOOMANY, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    return TRUE;
}

int PASCAL WinMain(HINSTANCE hi, HINSTANCE hprev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    MSG msg;
    (void)show;

    hinst = hi;
    if (!hprev) {
        wc.style = 0;
        wc.lpfnWndProc = WndProc;
        wc.cbClsExtra = wc.cbWndExtra = 0;
        wc.hInstance = hi;
        wc.hIcon = LoadIcon(hi, MAKEINTRESOURCE(1));
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszMenuName = NULL;
        wc.lpszClassName = "WOA";
        RegisterClass(&wc);
    }
    if (!setup(cmd)) {
        if (hwnd) {
            ended = TRUE;
            DestroyWindow(hwnd);
        }
        return 0;
    }
    /* switch from the message loop, a timer tick later, so that WinExec
       returns and its caller runs first (as with Windows 3.1's WINOLDAP:
       a shell's log line after WinExec comes before the DOS program runs) */
    if (!SetTimer(hwnd, 1, 50, NULL))
        PostMessage(hwnd, WM_USER, 0, 0);
    while (!ended && GetMessage(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    if (hbuf)
        GlobalFree(hbuf);
    return 0;
}
