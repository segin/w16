/*
 * main.c - library lifecycle, CRT-free helpers, and exported procedures for
 * w16's WIN32S16.DLL (ARCHITECTURE.md 12.18, 12.20, 12.23).
 *
 * UNVERIFIED: Microsoft's WIN32S16.DLL export names, ordinals, and exact
 * handoff protocol with WIN32S.EXE, W32SYS.DLL, and W32SKRNL.DLL have not
 * been observed (clean-room rules forbid reading Microsoft's binaries; a
 * run-time trace of KERNEL.GetProcAddress calls targeting WIN32S16 and of
 * WIN32S.EXE / W32SYS.DLL's imports would settle them). The exports below
 * expose every observed 16-bit responsibility cleanly for w16's own Win32s
 * components.
 */
#include "win32s16.h"

HINSTANCE   g_hinst;
W32S16_INFO g_info;
BOOL        g_session_up;
DWORD       g_proc_count;

/* ---- CRT-free memory and string helpers ---- */

void w32s_zero(void FAR *p, WORD n)
{
    BYTE FAR *b = (BYTE FAR *)p;
    while (n--)
        *b++ = 0;
}

void w32s_copy(void FAR *dst, const void FAR *src, WORD n)
{
    BYTE FAR *d = (BYTE FAR *)dst;
    const BYTE FAR *s = (const BYTE FAR *)src;
    while (n--)
        *d++ = *s++;
}

WORD w32s_slen(LPCSTR s)
{
    WORD n = 0;
    if (!s)
        return 0;
    while (s[n])
        n++;
    return n;
}

char w32s_upper(char c)
{
    if (c >= 'a' && c <= 'z')
        return (char)(c - ('a' - 'A'));
    return c;
}

/* ---- DLL initialization and teardown (called from entry.asm) ---- */

/*
 * UNVERIFIED: whether Microsoft's WIN32S16 starts its W32S.386 session
 * (00h -> 16h -> 16h -> 1Ah -> flat selectors) inside LibMain or on an
 * explicit entry call from WIN32S.EXE; a KERNEL/VXYApi timestamp trace on
 * 3.1 would settle it. Starting lazily or on LibMain when W32S.386 is
 * present works either way: LibMain succeeds even if W32S.386 is absent
 * (e.g. Standard mode) so callers can query and report cleanly.
 */
int __cdecl __far w32s16_init(WORD hinst)
{
    HMODULE hk;
    FARPROC ah;

    g_hinst      = (HINSTANCE)hinst;
    g_session_up = FALSE;
    g_proc_count = 0;
    w32s_zero(&g_info, sizeof g_info);
    thunk_init();

    /* Query KERNEL's __AHINCR (ordinal 114, 8 in protected mode) dynamically */
    hk = GetModuleHandle("KERNEL");
    ah = hk ? GetProcAddress(hk, MAKEINTRESOURCE(114)) : NULL;
    if (ah && OFFSETOF(ah))
        w32s_ahincr = OFFSETOF(ah);

    if (GetWinFlags() & WF_ENHANCED)
        vxd_session_start();

    return 1;
}

void __cdecl __far w32s16_shutdown(void)
{
    modtab_unhook_exe_all();
    modtab_destroy_all();
    vxd_session_stop();
    g_proc_count = 0;
}

/* ---- Exported API (UNVERIFIED names/ordinals; see header comment) ---- */

BOOL W32S16API W32S16_InitSession(void)
{
    return vxd_session_start();
}

void W32S16API W32S16_EndSession(void)
{
    modtab_unhook_exe_all();
    modtab_destroy_all();
    vxd_session_stop();
    g_proc_count = 0;
}

BOOL W32S16API W32S16_GetInfo(W32S16_INFO FAR *out)
{
    if (!out || out->cb < sizeof(W32S16_INFO))
        return FALSE;
    if (!g_session_up)
        return FALSE;
    w32s_copy(out, &g_info, sizeof(W32S16_INFO));
    return TRUE;
}

BOOL W32S16API W32S16_LoadKrnl(LPCSTR path)
{
    return vxd_load_w32skrnl(path);
}

BOOL W32S16API W32S16_RegisterKrnl(DWORD exc_buf_lin, DWORD exc_entry_w32)
{
    if (!g_session_up)
        return FALSE;
    if (!exc_buf_lin)
        exc_buf_lin = g_info.exc_buf_lin;
    return vxd_register_krnl(exc_buf_lin, exc_entry_w32);
}

BOOL W32S16API W32S16_VxdCall(W32S_REGS FAR *regs)
{
    if (!regs || !g_session_up)
        return FALSE;
    return w32s_call_vxd(regs) != 0;
}

DWORD W32S16API W32S16_VxdAlloc(DWORD lin_addr, DWORD size, DWORD type, DWORD prot)
{
    if (!g_session_up)
        return 0;
    return vxd_alloc16(lin_addr, size, type, prot);
}

/*
 * Register the start of a Win32 process hosted by WIN32S.EXE (`hExeInst`).
 * Ensures the W32S.386 session is active (restarting it if the previous
 * session ended with the last Win32 process, as observed in 12.20) and
 * rewrites WIN32S.EXE's module-table path to `win32_path` (TK87).
 */
/* the task's name (its TDB's at F2h, 8 bytes, NULs after it): the
   program's file name without its extension, in upper case, as Win32s
   1.30c gives it (3.1, TK87: task FREECELL, its module W32SXXXX) */
static void task_name_from(LPCSTR path)
{
    LPCSTR b = path, p;
    BYTE FAR *tdb = (BYTE FAR *)MAKELP((WORD)GetCurrentTask(), 0xF2);
    WORD i;
    for (p = path; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            b = p + 1;
    for (i = 0; i < 8 && b[i] && b[i] != '.'; i++)
        tdb[i] = (BYTE)w32s_upper(b[i]);
    for (; i < 8; i++)
        tdb[i] = 0;
}

BOOL W32S16API W32S16_StartProcess(HINSTANCE hExeInst, LPCSTR win32_path)
{
    if (!g_session_up && !vxd_session_start())
        return FALSE;
    if (hExeInst && win32_path && win32_path[0]) {
        modtab_patch_exe_path(hExeInst, win32_path);
        task_name_from(win32_path);
    }
    g_proc_count++;
    return TRUE;
}

/*
 * Notify WIN32S16 that a Win32 process has ended. When the last Win32
 * process ends, performs the observed W32S.386 teardown sequence
 * (0Bh, 01h all-zero, 0Bh twice) and frees session resources (12.20).
 */
void W32S16API W32S16_EndProcess(void)
{
    if (g_proc_count > 1UL) {
        g_proc_count--;
        if (g_session_up)
            vxd_proc_end();
        return;
    }
    g_proc_count = 0;
    modtab_unhook_exe_all();
    modtab_destroy_all();
    vxd_session_stop();
}

/*
 * Read the 8-byte module name at TDB offset F2h via GetExePtr(hInst)'s ES
 * (observed in TK43 and ARCHITECTURE.md 12.20). Returns hModule (AX).
 */
WORD W32S16API W32S16_GetTdbName(WORD hInst, LPSTR out9)
{
    if (!out9)
        return 0;
    return w32s_get_tdb_name_asm(hInst, out9);
}

/*
 * Read the 16-byte LoadModule lpCmdShow block copied by KERNEL into the
 * current task's PDB first FCB at 5Ch..6Bh (observed in ARCHITECTURE.md
 * 12.20: W32SYS.DLL passes {2, nCmdShow, 6 words} and Win32s loads the word
 * at PDB:0062h as a selector).
 */
BOOL W32S16API W32S16_ReadPdbFcb(WORD FAR *out8)
{
    WORD pdb;
    DWORD lim;
    if (!out8)
        return FALSE;
    pdb = K_GETCURRENTPDB();
    if (!pdb)
        return FALSE;
    lim = w32s_lsl32(pdb);
    if (lim < 0x6BUL)
        return FALSE;
    w32s_copy(out8, MAKELP(pdb, 0x005Cu), 16u);
    return TRUE;
}

HINSTANCE W32S16API W32S16_CreateDllModule(LPCSTR modname, LPCSTR filepath,
                                           DWORD w32_base,
                                           const W32S_RSRC_DESC FAR *rsrcs,
                                           WORD nrsrcs)
{
    return modtab_create(modname, filepath, w32_base, rsrcs, nrsrcs);
}

BOOL W32S16API W32S16_DestroyDllModule(HINSTANCE hInst)
{
    return modtab_destroy(hInst);
}

BOOL W32S16API W32S16_HookExeResource(HINSTANCE hExeInst, WORD rsrc_type,
                                      DWORD w32_data_addr, DWORD data_size)
{
    return modtab_hook_exe_rsrc(hExeInst, rsrc_type, w32_data_addr, data_size);
}

BOOL W32S16API W32S16_PatchExePath(HINSTANCE hExeInst, LPCSTR win32_path)
{
    return modtab_patch_exe_path(hExeInst, win32_path);
}

DWORD W32S16API W32S16_Call32(DWORD target32, DWORD esp32,
                              const DWORD FAR *args, WORD nargs, WORD teb_fs)
{
    return thunk_call32(target32, esp32, args, nargs, teb_fs);
}

FARPROC W32S16API W32S16_AllocCallback16(DWORD target32, WORD nwords16,
                                         WORD mode, WORD teb_fs)
{
    return thunk_cb16_alloc(target32, nwords16, mode, teb_fs);
}

BOOL W32S16API W32S16_FreeCallback16(FARPROC cb16)
{
    return thunk_cb16_free(cb16);
}

void W32S16API W32S16_SetThreadStack(DWORD esp32, WORD teb_fs)
{
    thunk_set_thread_stack(esp32, teb_fs);
}

/*
 * WINMM's timeSetEvent: the 16-bit timer callback (TIME_CALLBACK_FUNCTION,
 * at interrupt time, where only PostMessage may be called) posts WINMM's
 * hidden window 0500h with the event's id, the event's data the window
 * (high word) and WINMM's index (low word); the Win32 callback runs from
 * there (UNVERIFIED Win32s's own timing).
 */
void FAR PASCAL __loadds W32S16_TimeCB(WORD id, WORD msg, DWORD user, DWORD dw1, DWORD dw2)
{
    (void)msg, (void)dw1, (void)dw2;
    PostMessage((HWND)HIWORD(user), 0x0500, id, user);
}
