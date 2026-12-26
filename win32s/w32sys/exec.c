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

/**
 * @brief GetPEExeInfo (W32SYS.4): the program's name from its path, up to
 * the first dot after the last backslash or colon (TK104 on 3.1; the file
 * need not be there).
 * @param size buf's bytes: at most size - 1 characters are given
 * @param what 1 or 2: the name; anything else: FALSE, nothing written
 */
BOOL W32SYSAPI GetPEExeInfo(LPCSTR path, LPSTR buf, UINT size, UINT what)
{
    LPCSTR n = path;
    if ((what != 1u && what != 2u) || !size)
        return FALSE;
    for (; *path; path++)
        if (*path == '\\' || *path == ':')
            n = path + 1;
    for (; *n && *n != '.' && size > 1u; size--)
        *buf++ = *n++;
    *buf = '\0';
    return TRUE;
}

/* the messages W32SError has (each number's, seen on 3.1 with TK104, in
   w16's words where they name the system) */
#define E_STDMODE   48u
#define E_PROGRAMS  49u
#define E_PAGING    50u
#define E_DLLINIT   51u
#define E_OLD       64u
#define E_DEVICE    2000u

/**
 * @brief W32SError (W32SYS.10): a system-modal box with a message.
 * @param n the message's number; one not known: "General Error". Win32s's
 *        16-bit side uses 16 to 32 when a program cannot be loaded
 * @param a,b texts for the message (NULL: none), at most 159 characters
 * @return MessageBox's (0 for a program without a message queue)
 */
int W32SYSAPI W32SError(UINT n, LPCSTR a, LPCSTR b)
{
    LPCSTR m;
    char t[2][160], box[480];
    LPCSTR given[2];
    int i;
    WORD k;
    given[0] = a;
    given[1] = b;
    for (i = 0; i < 2; i++) {
        k = given[i] && !IsBadReadPtr(given[i], 1u) ? w_slen(given[i]) : 0u;
        if (k > 159u)
            k = 159u;
        if (k)
            w_copy(t[i], given[i], k);
        t[i][k] = '\0';
    }
    switch (n) {
    case 16u: m = "Loading Error"; break;
    case 17u: m = "DLL %s not found"; break;
    case 18u: m = "Error while loading %s"; break;
    case 19u: m = "%s: Invalid format"; break;
    case 20u: m = "Error while reading %s"; break;
    case 21u: m = "The procedure entry point \"%s\" could\nnot be located in the Dynamic Link Library\n\"%s\"."; break;
    case 22u: m = "Not enough memory.\nClose one or more applications."; break;
    case 32u: m = "The application \"%s\" failed to initialize\nproperly. Click on OK to\nterminate the application."; break;
    case 52u: m = "%s\nUnhandled Exception detected. (Code: %s)\nApplication will be terminated."; break;
    case E_STDMODE: m = "w16 is running in standard mode.\nWin32s can run only in 386 enhanced mode"; break;
    case E_PROGRAMS: m = "Improper installation.\nWin32s requires WIN32S.EXE and WIN32S16.DLL to run.\nRe-install Win32s"; break;
    case E_PAGING: m = "Improper installation.\nWin32s requires w16 to run with virtual memory enabled.\nRe-install Win32s"; break;
    case E_DLLINIT: m = "Initialization of a dynamic link library failed.\nThe process is terminating abnormally."; break;
    case E_OLD: m = "At least one system component is out of date.\nPlease re-install first"; break;
    case E_DEVICE: m = "Improper installation.\nWin32s requires W32S.386 in order to run.\nRe-install Win32s"; break;
    case E_DEVICE + 1u: m = "Improper installation.\nWin32s requires W32SKRNL.DLL in order to run.\nRe-install Win32s"; break;
    case E_DEVICE + 2u: m = "Missing numeric co-processor virtual device driver (VMCPD)."; break;
    default: m = "General Error"; break;
    }
    wsprintf(box, m, (LPSTR)t[0], (LPSTR)t[1]);
    return MessageBox(0, box, "Win32s - Error", MB_ICONHAND | MB_SYSTEMMODAL);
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
 * points 23h bytes into its own ExecPE too); the system component check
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
                            const void FAR *lpCmdTail, WORD nCmdShow, const WORD FAR *more)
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
    if (more && IsBadReadPtr(more, 8u))
        more = NULL;
    if (!lpName || IsBadReadPtr(lpName, 1u) || lpName[0] == '\0')
        return W32E_NOTFOUND;
    fh = OpenFile(lpName, &of, OF_SHARE_DENY_WRITE);
    if (fh == HFILE_ERROR)
        return (of.nErrCode && of.nErrCode < 32u) ? (UINT)of.nErrCode : W32E_NOTFOUND;
    if (!pe_check(fh)) {
        _lclose(fh);
        return W32E_BADEXE;
    }
    _lclose(fh);
    /* Win32s needs 386 Enhanced mode and its device (9.8, 12.20) */
    info.winflags = GetWinFlags();
    if (!(info.winflags & WF_ENHANCED)) {
        W32SError(E_STDMODE, NULL, NULL);
        return W32E_TOLD;               /* (a success to the caller: 3.1, TK104) */
    }
    if (!(info.winflags & 0x0800UL)) {  /* WF_PAGING */
        W32SError(E_PAGING, NULL, NULL);
        return W32E_TOLD;
    }
    if (w32sys_find_vxd() == 0UL) {
        W32SError(E_DEVICE, NULL, NULL);
        return W32E_OLDPART;
    }

    /* <system>\win32s\WIN32S.EXE, as Microsoft's builds it */
    n = (WORD)GetSystemDirectory(host_path, sizeof host_path - 20);
    w_copy(host_path + n, "\\win32s\\WIN32S.EXE", 19);
    {
        OFSTRUCT o2;
        UINT mode = SetErrorMode(0x8000u);
        HFILE h2 = OpenFile(host_path, &o2, OF_EXIST);
        SetErrorMode(mode);
        if (h2 == HFILE_ERROR && !find_win32s_exe(host_path, sizeof host_path)) {
            W32SError(E_PROGRAMS, NULL, NULL);
            return W32E_NOTFOUND;
        }
    }

    /* the tail: the full path, a blank, the given tail, CR (the full path
       alone when a Win32 program's start information has a command line) */
    if (more && *(const DWORD FAR *)(more + 2) != 0UL)
        raw_tail = NULL;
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
    show_blk[4] = SELECTOROF(more);     /* (12.24: the program segment's 64h) */
    show_blk[5] = 0u;
    show_blk[6] = show_blk[7] = 0xFFFFu;

    parms.hEnv = 0u;
    parms.lpCmdLine = (LPSTR)tail;
    parms.lpCmdShow = show_blk;
    parms.dwReserved = 0UL;

    res = (UINT)LoadModule(host_path, &parms);
    if (res < 32u) {
        if (res == W32E_NOTFOUND || res == W32E_NOPATH)
            W32SError(E_PROGRAMS, NULL, NULL);
        return res;
    }
    /* what the new task told (0: it runs); 21 for a file Win32s would not
       take was seen on 3.1 (TK104), the others are the specification's */
    switch (info.result) {
    case 0UL: return res;
    case 8UL: case 0xC0000017UL: return 8u;
    case 0x40UL: W32SError(E_OLD, NULL, NULL); return W32E_OLDPART;
    case 0x45AUL: W32SError(E_DLLINIT, NULL, NULL); return W32E_WIN32;
    case 2000UL: case 2001UL: case 2002UL:
        W32SError((UINT)info.result, NULL, NULL);
        return W32E_OLDPART;
    }
    return W32E_WIN32;
}
#undef info
