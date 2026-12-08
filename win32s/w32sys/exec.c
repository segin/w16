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
 *   - W32SYS.DLL starts WIN32S.EXE (module W32SXXXX, installed at
 *     <sysdir>\WIN32S\WIN32S.EXE) via LoadModule, passing an lpCmdShow block
 *     of 8 WORDs: { 2, nCmdShow, 6 private words }. KERNEL copies all 16
 *     bytes into the new task's PDB first FCB (PDB:5Ch-6Bh).
 *   - W32SKRNL loads the word at PDB:62h (lpCmdShow[3]) as a selector, and
 *     w16's WIN32S.EXE (win32s/win32sexe/main.c) checks count == 2 and
 *     readability of the selector at PDB:62h to distinguish a W32SYS launch
 *     from a direct invocation.
 *   - ExecPE returns LoadModule's HINSTANCE (>= 32) on success or a WinExec
 *     error code (< 32, e.g. 21 when Win32s cannot start).
 */
#include "w32sys.h"

HINSTANCE g_w32sys_hinst;

/* Linked list of active W32S_LAUNCH_BLOCK handles (no fixed process cap). */
static HGLOBAL g_launch_head;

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

/* ---- Active launch-block list (reaped when WIN32S.EXE tasks exit) ---- */

static void reap_launch_blocks(void)
{
    HGLOBAL prev = (HGLOBAL)0;
    HGLOBAL cur = g_launch_head;

    while (cur) {
        W32S_LAUNCH_BLOCK FAR *blk = (W32S_LAUNCH_BLOCK FAR *)GlobalLock(cur);
        HGLOBAL next;
        if (!blk)
            break;
        next = blk->next;
        if (blk->h_inst && GetModuleUsage(blk->h_inst) == 0) {
            if (prev) {
                W32S_LAUNCH_BLOCK FAR *pblk =
                    (W32S_LAUNCH_BLOCK FAR *)GlobalLock(prev);
                if (pblk) {
                    pblk->next = next;
                    GlobalUnlock(prev);
                }
            } else {
                g_launch_head = next;
            }
            GlobalUnlock(cur);
            GlobalFree(cur);
            cur = next;
            continue;
        }
        GlobalUnlock(cur);
        prev = cur;
        cur = next;
    }
}

static void free_all_launch_blocks(void)
{
    HGLOBAL cur = g_launch_head;
    g_launch_head = (HGLOBAL)0;
    while (cur) {
        W32S_LAUNCH_BLOCK FAR *blk = (W32S_LAUNCH_BLOCK FAR *)GlobalLock(cur);
        HGLOBAL next = blk ? blk->next : (HGLOBAL)0;
        if (blk)
            GlobalUnlock(cur);
        GlobalFree(cur);
        cur = next;
    }
}

/* ---- Library init and shutdown (called by entry.asm) ---- */

int __cdecl __far w32sys_init(WORD hinst)
{
    g_w32sys_hinst = (HINSTANCE)hinst;
    g_launch_head = (HGLOBAL)0;
    return 1;
}

void __cdecl __far w32sys_shutdown(void)
{
    free_all_launch_blocks();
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
 * UNVERIFIED details (marked in ARCHITECTURE.md 12.24):
 *   1. Standard mode / missing W32S.386: whether Microsoft's W32SYS.DLL shows
 *      a MessageBox before returning 21 (here we return W32E_WIN32 = 21
 *      quietly so Program Manager can show w16's standard error box).
 *   2. System component version checks: Microsoft's W32SYS.DLL checks
 *      OLE32.DLL's version via VER.DLL and displays "At least one system
 *      component is out of date" when missing (ARCHITECTURE.md 20.2). Omitted
 *      here because w16 does not yet ship OLE32.DLL and the full component
 *      list has not been observed.
 *   3. Exact contents of PDB:60h, PDB:64h-6Bh, the block at selector PDB:62h,
 *      and the command tail passed to WIN32S.EXE.
 *   4. Whether W32SYS.DLL calls any WIN32S16.DLL entry before LoadModule or
 *      leaves WIN32S16 initialization to WIN32S.EXE (docs/notes/win386-vm-
 *      handover.md records WIN32S.EXE starting before WIN32S16 calls W32S.386).
 */
UINT W32SYSAPI ExecPE(LPCSTR lpName, const void FAR *lpCmdTail, WORD nCmdShow)
{
    OFSTRUCT of;
    HFILE fh;
    char host_path[144];
    const BYTE FAR *raw_tail = (const BYTE FAR *)lpCmdTail;
    WORD tail_len = 0u;
    WORD exe_len, cmd_len, blk_size;
    WORD exe_off, cmd_off, tail_off;
    HGLOBAL hBlk;
    W32S_LAUNCH_BLOCK FAR *blk;
    BYTE FAR *base;
    WORD show_blk[8];
    W32S_LOADPARMS parms;
    UINT res;

    reap_launch_blocks();

    /* Win32s requires 386 Enhanced mode and the W32S.386 VxD (9.8, 12.20). */
    if (!(GetWinFlags() & WF_ENHANCED))
        return W32E_WIN32;
    if (w32sys_find_vxd() == 0UL)
        return W32E_WIN32;

    if (!lpName || IsBadReadPtr(lpName, 1u) || lpName[0] == '\0')
        return W32E_NOTFOUND;

    /* KERNEL passes lpName without path-searching it (TK80); resolve and
     * validate it as a PE32 i386 executable. */
    fh = OpenFile(lpName, &of, OF_READ);
    if (fh == HFILE_ERROR)
        return (of.nErrCode && of.nErrCode < 32u) ? (UINT)of.nErrCode : W32E_NOTFOUND;
    if (!pe_validate_exe(fh)) {
        _lclose(fh);
        return W32E_BADEXE;
    }
    _lclose(fh);

    if (!find_win32s_exe(host_path, sizeof host_path))
        return W32E_WIN32;

    if (raw_tail && !IsBadReadPtr(raw_tail, 1u)) {
        tail_len = (WORD)raw_tail[0];
        if (tail_len > 0u && IsBadReadPtr(raw_tail + 1u, (UINT)tail_len))
            tail_len = 0u;
    }

    exe_len = w_slen(of.szPathName);
    cmd_len = (WORD)(exe_len + (tail_len ? (1u + tail_len) : 0u) + 1u);
    exe_off = (WORD)sizeof(W32S_LAUNCH_BLOCK);
    cmd_off = (WORD)(exe_off + exe_len + 1u);
    tail_off = (WORD)(cmd_off + cmd_len);
    blk_size = (WORD)(tail_off + 1u + tail_len + 2u);

    /* Allocate the shared launch block whose selector goes into PDB:62h.
     * GMEM_FIXED | GMEM_SHARE keeps the selector valid and readable across
     * LoadModule and throughout WIN32S.EXE's start-up. */
    hBlk = GlobalAlloc(GMEM_FIXED | GMEM_SHARE | GMEM_ZEROINIT, (DWORD)blk_size);
    if (!hBlk)
        return W32E_NOMEM;
    blk = (W32S_LAUNCH_BLOCK FAR *)GlobalLock(hBlk);
    if (!blk) {
        GlobalFree(hBlk);
        return W32E_NOMEM;
    }

    blk->cb = (DWORD)blk_size;
    blk->magic = W32S_LAUNCH_MAGIC;
    blk->version = 0x0130u;
    blk->cmd_show = nCmdShow;
    blk->h_self = hBlk;
    blk->next = (HGLOBAL)0;
    blk->h_inst = (HINSTANCE)0;
    blk->exe_path_off = exe_off;
    blk->cmdline_off = cmd_off;
    blk->tail_off = tail_off;

    base = (BYTE FAR *)blk;
    w_copy(base + exe_off, of.szPathName, (WORD)(exe_len + 1u));
    w_copy(base + cmd_off, of.szPathName, exe_len);
    if (tail_len > 0u) {
        base[cmd_off + exe_len] = ' ';
        w_copy(base + cmd_off + exe_len + 1u, raw_tail + 1u, tail_len);
        base[cmd_off + exe_len + 1u + tail_len] = '\0';
    } else {
        base[cmd_off + exe_len] = '\0';
    }

    base[tail_off] = (BYTE)tail_len;
    if (tail_len > 0u)
        w_copy(base + tail_off + 1u, raw_tail + 1u, tail_len);
    base[tail_off + 1u + tail_len] = '\r';
    base[tail_off + 2u + tail_len] = '\0';

    /* Build the 16-byte lpCmdShow block KERNEL copies into PDB:5Ch-6Bh
     * (ARCHITECTURE.md 12.20, kernel/task.c, win32s/win32sexe/main.c). */
    show_blk[0] = 2u;                   /* PDB:5Ch: LoadModule pair marker */
    show_blk[1] = nCmdShow;             /* PDB:5Eh: nCmdShow */
    show_blk[2] = 0u;                   /* PDB:60h: UNVERIFIED private word 0 */
    show_blk[3] = SELECTOROF(blk);      /* PDB:62h: selector loaded by W32SKRNL */
    show_blk[4] = 0u;                   /* PDB:64h: UNVERIFIED private word 2 */
    show_blk[5] = 0u;                   /* PDB:66h: UNVERIFIED private word 3 */
    show_blk[6] = 0u;                   /* PDB:68h: UNVERIFIED private word 4 */
    show_blk[7] = 0u;                   /* PDB:6Ah: UNVERIFIED private word 5 */

    parms.hEnv = 0u;
    parms.lpCmdLine = (LPSTR)(base + tail_off);
    parms.lpCmdShow = show_blk;
    parms.dwReserved = 0UL;

    res = (UINT)LoadModule(host_path, &parms);
    if (res < 32u) {
        GlobalUnlock(hBlk);
        GlobalFree(hBlk);
        return res;
    }

    blk->h_inst = (HINSTANCE)res;
    blk->next = g_launch_head;
    g_launch_head = hBlk;
    GlobalUnlock(hBlk);
    return res;
}
