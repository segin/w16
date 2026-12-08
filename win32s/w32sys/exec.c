/*
 * exec.c - Win32 program launch (ordinal 3, KERNEL ExecPE handoff) and
 * library lifecycle for w16's W32SYS.DLL (ARCHITECTURE.md 9.8, 12.20, 12.24).
 *
 * Observed behaviour (kernel/loader.c, kernel/task.c, tests/apps/tk80.c,
 * tests/apps/tk80d.c, ARCHITECTURE.md 9.8, 12.20, 20.2):
 *   - KERNEL's WinExec of a PE file loads W32SYS.DLL once (under
 *     SetErrorMode(8000h)) and calls ordinal 3 (Pascal far call) with:
 *       (LPCSTR lpName, const void FAR *lpCmdTail, WORD nCmdShow)
 *     where lpName has ".EXE" added if missing and has NOT been path-searched,
 *     and lpCmdTail is a DOS counted tail (length byte, text, CR).
 *   - W32SYS.DLL starts WIN32S.EXE (module W32SXXXX) with LoadModule: see
 *     ExecPE below for the block it passes (observed).
 */
#include "w32sys.h"

HINSTANCE g_w32sys_hinst;

/* ---- CRT-free memory and string helpers ---- */

void w_zero(void FAR *p, WORD n)
{
    BYTE FAR *b = (BYTE FAR *)p;
    while (n--)
        *b++ = 0u;
}

void w_copy(void FAR *dst, const void FAR *src, WORD n)
{
    BYTE FAR *d = (BYTE FAR *)dst;
    const BYTE FAR *s = (const BYTE FAR *)src;
    while (n--)
        *d++ = *s++;
}

WORD w_slen(LPCSTR s)
{
    WORD n = 0u;
    if (!s)
        return 0u;
    while (s[n])
        n++;
    return n;
}

char w_upper(char c)
{
    if (c >= 'a' && c <= 'z')
        return (char)(c - ('a' - 'A'));
    return c;
}

/* ---- Library init and shutdown (called by entry.asm) ---- */

int __cdecl __far w32sys_init(WORD hinst)
{
    g_w32sys_hinst = (HINSTANCE)hinst;
    return 1;
}

void __cdecl __far w32sys_shutdown(void)
{
}

/* ---- Locating WIN32S.EXE ---- */

static BOOL try_host_path(LPCSTR dir, LPCSTR tail, char FAR *out, WORD cap)
{
    WORD dlen = w_slen(dir);
    WORD tlen = w_slen(tail);
    WORD need_slash = (dlen > 0u && dir[dlen - 1u] != '\\' && dir[dlen - 1u] != ':') ? 1u : 0u;
    OFSTRUCT of;
    UINT mode;
    HFILE ok;

    if (dlen + need_slash + tlen + 1u > cap)
        return FALSE;
    w_copy(out, dir, dlen);
    if (need_slash)
        out[dlen] = '\\';
    w_copy(out + dlen + need_slash, tail, (WORD)(tlen + 1u));

    mode = SetErrorMode(0x8000u);
    ok = OpenFile(out, &of, OF_EXIST);
    SetErrorMode(mode);
    return ok != HFILE_ERROR;
}

/*
 * Locate WIN32S.EXE: first in <sysdir>\WIN32S\WIN32S.EXE (the observed
 * Win32s 1.30c layout, ARCHITECTURE.md 9.8), then alongside W32SYS.DLL or
 * in <sysdir>\WIN32S.EXE so flat test directories also work.
 *
 * UNVERIFIED: whether Microsoft's W32SYS.DLL reads the WIN32S.EXE path from
 * WIN32S.INI or only builds <sysdir>\WIN32S\WIN32S.EXE. Settled by logging
 * DOS file opens and profile reads during WinExec of a PE file on Windows 3.1
 * with Win32s 1.30c.
 */
static BOOL find_win32s_exe(char FAR *out, WORD cap)
{
    char dir[144];
    WORD n;

    n = (WORD)GetSystemDirectory(dir, sizeof dir);
    if (n > 0u && try_host_path(dir, "WIN32S\\WIN32S.EXE", out, cap))
        return TRUE;

    if (g_w32sys_hinst) {
        n = (WORD)GetModuleFileName(g_w32sys_hinst, dir, sizeof dir);
        while (n > 0u && dir[n - 1u] != '\\' && dir[n - 1u] != ':')
            n--;
        dir[n] = '\0';
        if (n > 0u && try_host_path(dir, "WIN32S.EXE", out, cap))
            return TRUE;
    }

    n = (WORD)GetSystemDirectory(dir, sizeof dir);
    if (n > 0u && try_host_path(dir, "WIN32S.EXE", out, cap))
        return TRUE;

    return FALSE;
}

/*
 * ExecPE (W32SYS.3): start a 32-bit PE program on behalf of KERNEL's WinExec.
 *
 * Observed with Microsoft's W32SYS.DLL on Windows 3.1 with Win32s 1.30c
 * (tests/win32s/w32sysobs.sh: w16's KRNL386 logging the lpCmdShow block
 * as the task is made and when LoadModule returns, [w16] int21log=1; the
 * import trace of W32SYS; probe TK95 reading the task's PDB):
 *   - it loads itself once more (LoadLibrary "w32sys"), opens the program
 *     (OpenFile, 20h) and closes it, asks GetWinFlags, and builds the
 *     command tail: OpenFile's full path, a blank, the tail it was given,
 *     CR ("\x0C" "C:\W32M.EXE " CR);
 *   - it starts <system>\win32s\WIN32S.EXE with LoadModule, whose
 *     lpCmdShow block is { 0Ch, nCmdShow, a far pointer to a structure in
 *     ExecPE's own stack frame, then words that differ from run to run };
 *     KERNEL copies it into the task's PDB at 5Ch, where Win32s's side
 *     finds the pointer (60h, 62h);
 *   - the structure (1Ch bytes, below ExecPE's saved BP): a dword result,
 *     FFFFFFFFh, which the new task has set to 0 by the time LoadModule
 *     returns; GetWinFlags' dword; ExecPE's frame (BP); a far pointer 23h
 *     bytes into ExecPE's own code (its third segment); two zero words; a word 1 (with
 *     nCmdShow 1: UNVERIFIED which it is); the tail and the name ExecPE
 *     was given (far pointers);
 *   - LoadModule returned the new instance.
 * UNVERIFIED (ARCHITECTURE.md 12.24): what the far pointer is for (w16's
 * points 23h bytes into its own ExecPE too); what
 * ExecPE returns when the result is not 0; the system component check
 * (it reads win32s\ole32.dll's and other files' headers and versions
 * before starting the program); the code alias it makes (AllocSelector,
 * PrestoChangoSelector).
 */
typedef struct W32S_EXECINFO {
    DWORD  result;          /* +00: FFFFFFFFh; the new task sets it */
    DWORD  winflags;        /* +04: GetWinFlags() */
    WORD   frame;           /* +08: ExecPE's BP */
    WORD   proc_off;        /* +0A: ExecPE + 23h (UNVERIFIED use) */
    WORD   proc_seg;        /* +0C */
    WORD   zero0;           /* +0E */
    WORD   zero1;           /* +10 */
    WORD   show;            /* +12: 1 (UNVERIFIED: nCmdShow?) */
    LPCSTR tail;            /* +14: the tail ExecPE was given */
    LPCSTR name;            /* +18: the name ExecPE was given */
} W32S_EXECINFO;

/* ExecPE's body: entry.asm's EXECPE makes the frame and the structure
   (*ip) in it, at BP-1Eh, as Microsoft's */
UINT __cdecl __far execpe_c(W32S_EXECINFO FAR *ip, WORD bp, WORD code_off, WORD code_seg,
                            LPCSTR lpName,
                            const void FAR *lpCmdTail, WORD nCmdShow)
{
    static BOOL self_loaded;
#define info (*ip)
    OFSTRUCT of;
    HFILE fh;
    char host_path[144];
    char tail[130];
    const BYTE FAR *raw_tail = (const BYTE FAR *)lpCmdTail;
    WORD tail_len = 0u, exe_len, n;
    WORD show_blk[8];
    W32S_LOADPARMS parms;
    UINT res;

    /* (once: Microsoft's loads itself again, keeping it loaded) */
    if (!self_loaded) {
        LoadLibrary("w32sys");
        self_loaded = TRUE;
    }
    if (!lpName || IsBadReadPtr(lpName, 1u) || lpName[0] == '\0')
        return W32E_NOTFOUND;
    fh = OpenFile(lpName, &of, OF_SHARE_DENY_WRITE);
    if (fh == HFILE_ERROR)
        return (of.nErrCode && of.nErrCode < 32u) ? (UINT)of.nErrCode : W32E_NOTFOUND;
    if (!pe_validate_exe(fh)) {
        _lclose(fh);
        return W32E_BADEXE;
    }
    _lclose(fh);
    /* Win32s needs 386 Enhanced mode and its device (9.8, 12.20) */
    info.winflags = GetWinFlags();
    if (!(info.winflags & WF_ENHANCED) || w32sys_find_vxd() == 0UL)
        return W32E_WIN32;

    /* <system>\win32s\WIN32S.EXE, as Microsoft's builds it */
    n = (WORD)GetSystemDirectory(host_path, sizeof host_path - 20);
    w_copy(host_path + n, "\\win32s\\WIN32S.EXE", 19);
    {
        OFSTRUCT o2;
        UINT mode = SetErrorMode(0x8000u);
        HFILE h2 = OpenFile(host_path, &o2, OF_EXIST);
        SetErrorMode(mode);
        if (h2 == HFILE_ERROR && !find_win32s_exe(host_path, sizeof host_path))
            return W32E_WIN32;
    }

    /* the tail: the full path, a blank, the given tail, CR */
    if (raw_tail && !IsBadReadPtr(raw_tail, 1u)) {
        tail_len = (WORD)raw_tail[0];
        if (tail_len > 0u && IsBadReadPtr(raw_tail + 1u, (UINT)tail_len))
            tail_len = 0u;
    }
    exe_len = w_slen(of.szPathName);
    if (exe_len + 1u + tail_len > 126u)
        tail_len = exe_len + 1u < 126u ? (WORD)(126u - exe_len - 1u) : 0u;
    w_copy(tail + 1, of.szPathName, exe_len);
    tail[1 + exe_len] = ' ';
    if (tail_len)
        w_copy(tail + 2 + exe_len, raw_tail + 1u, tail_len);
    tail[0] = (char)(exe_len + 1u + tail_len);
    tail[2 + exe_len + tail_len] = '\r';
    tail[3 + exe_len + tail_len] = '\0';

    info.result = 0xFFFFFFFFUL;
    info.frame = bp;
    info.proc_off = code_off;
    info.proc_seg = code_seg;
    info.zero0 = info.zero1 = 0u;
    info.show = 1u;
    info.tail = (LPCSTR)lpCmdTail;
    info.name = lpName;

    show_blk[0] = 0x000Cu;
    show_blk[1] = nCmdShow;
    show_blk[2] = OFFSETOF(ip);
    show_blk[3] = SELECTOROF(ip);
    show_blk[4] = show_blk[5] = 0u;     /* (differ from run to run there) */
    show_blk[6] = show_blk[7] = 0xFFFFu;

    parms.hEnv = 0u;
    parms.lpCmdLine = (LPSTR)tail;
    parms.lpCmdShow = show_blk;
    parms.dwReserved = 0UL;

    res = (UINT)LoadModule(host_path, &parms);
    /* (UNVERIFIED: what Microsoft's returns when the task left the result
       other than 0; its LoadModule's instance is what it returned when 0) */
    if (res >= 32u && info.result != 0UL && info.result != 0xFFFFFFFFUL &&
        (WORD)info.result < 32u)
        return (UINT)(WORD)info.result;
    return res;
}
#undef info
