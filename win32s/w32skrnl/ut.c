/**
 * @file ut.c
 * @brief Win32s's Universal Thunks: UTRegister and UTUnRegister
 *        (KERNEL32), the way a Win32 DLL calls a 16-bit DLL of its own
 *        and is called back from it (ARCHITECTURE.md 12.22).
 *
 * From the Win32s Programmer's Reference's interface:
 * - UTRegister(hModule, lpsz16BITDLL, lpszInitName, lpszProcName,
 *   ppfn32Thunk, pfnUT32CallBack, lpBuff) loads the 16-bit DLL (KERNEL's
 *   LoadLibrary: its "File Error" box when it is not found), finds
 *   lpszProcName in it, and, with lpszInitName, calls that function as
 *   DWORD FAR PASCAL UTInit(UT16CBPROC lpfnUT16CallBack, LPVOID lpBuff)
 *   (lpBuff 16:16; a 0 answer fails the registration); *ppfn32Thunk gets
 *   DWORD WINAPI UT32Proc(LPVOID lpBuff, DWORD dwUserDefined,
 *   LPVOID *lpTranslationList), which calls the 16-bit
 *   DWORD FAR PASCAL UTProc(LPVOID lpBuff, DWORD dwUserDefined).
 * - Each pointer the translation list (NULL-ended) points at is a pointer
 *   in the buffer, made 16:16 for the call and given back after it.
 * - The 16-bit callback, DWORD FAR PASCAL UT16CBProc(LPVOID lpBuff,
 *   DWORD dwUserDefined, LPVOID FAR *lpTranslationList), calls
 *   DWORD WINAPI UT32CBProc(LPVOID lpBuff, DWORD dwUserDefined) with the
 *   buffer and the listed pointers flat.
 * - One registration per module; UTUnRegister(hModule) ends it and frees
 *   the 16-bit DLL.
 * Photoshop 4.0.1 (PSUT32.DLL over PSUT16.DLL) uses them: without them it
 * called address 0 where Win32s 1.30c loads PSUT16.DLL.
 * Observed with tests/win32s/w32utrun.sh (W32UT and ITD.DLL) under Windows
 * 3.1 and Win32s 1.30c: a registration and a call through the thunk with
 * a buffer (the UTProc's answer back, the buffer written through its
 * 16:16 pointer) and the 16-bit callback (UTInit's, called back from
 * UTProc: the buffer flat, the user value, the answer); the last error
 * 183 after a registration that loaded its DLL, as it was over one already
 * loaded or one that did not load (its initialisation abandoned: KERNEL's
 * InitTask from it, kentry.asm).
 * UNVERIFIED: the size of the 16:16 aliases Win32s gives the buffer and
 * the translated pointers (64 KB here), what it answers for a second
 * registration of a module (FALSE here).
 */
#include "w32skrnl.h"

#ifdef W32SKRNL_TRACE
static void ut_log(const char *s, u32 v)
{
    char b[12];
    u32 i;
    for (i = 0; i < 8; i++)
        b[i] = "0123456789ABCDEF"[(v >> (28 - 4 * i)) & 15];
    b[8] = '\r'; b[9] = '\n'; b[10] = 0;
    OutputDebugStringA(s);
    OutputDebugStringA(b);
}
#else
#define ut_log(s, v) ((void)0)
#endif

#define UT_MAX 16
#define UT_SPAN 0xFFFFu                 /* the aliases' size */

typedef u32 (W32API *UT32CB)(void *buf, u32 user);

static struct ut_reg {
    u32 hmod;                           /* the Win32 module, 0: a free slot */
    u32 h16;                            /* the 16-bit DLL's instance */
    u32 proc16;                         /* its UTProc (16:16) */
    u32 cb16;                           /* the 16-bit callback (16:16), 0: none */
    UT32CB cb32;                        /* the Win32 callback */
    u32 pid;                            /* the process that registered it */
} ut[UT_MAX];

/** @brief The registering process's id (0: none current). @return it */
static u32 cur_pid(void)
{
    return w32s_cur_proc ? w32s_cur_proc->pid : 0;
}

/**
 * @brief A KERNEL function called with its words (Pascal).
 * @param name its name
 * @param n the words
 * @param w them, in push order
 * @return DX:AX
 */
static u32 kernel16(const char *name, u32 n, const u16 *w)
{
    u32 f = W32S_GetProc16("KERNEL", name), r;
    ut_log("UT kernel16 proc ", f);
    r = f ? W32S_Call16(f, n, w) : 0;
    ut_log("UT kernel16 result ", r);
    return r;
}

/**
 * @brief GetProcAddress of the 16-bit DLL.
 * @param h16 its instance
 * @param name the function's name
 * @return its 16:16 address, 0 if not there
 */
static u32 proc16(u32 h16, const char *name)
{
    u32 n = 0, p16, r;
    u16 w[3];
    while (name[n])
        n++;
    p16 = W32S_Ptr16(name, n + 1);
    w[0] = (u16)h16;
    w[1] = (u16)(p16 >> 16);
    w[2] = (u16)p16;
    r = kernel16("GETPROCADDRESS", 3, w);
    W32S_FreePtr16(p16);
    return r;
}

/**
 * @brief A Win32 thunk's call of the 16-bit UTProc: the buffer and the
 *        listed pointers made 16:16 for it, given back after.
 * @param i the registration
 * @param buf the buffer
 * @param user the user value
 * @param xlat the translation list (NULL-ended), or NULL
 * @return UTProc's DX:AX
 */
static u32 ut32_call(u32 i, void *buf, u32 user, void **xlat)
{
    static u32 l2s;
    struct ut_reg *r = &ut[i];
    u32 n = 0, buf16, res;
    u16 w[4];
    if (!r->hmod || !r->proc16)
        return 0;
    /* the list's fields made 16:16 and left so (Win32s 1.30c: the field
       still 16:16 after the call, its offset below 8000h; tests/win32s/
       w32ut.c), by WIN32S16's UTLinearToSelectorOffset, whose selectors
       are kept */
    if (xlat && !l2s)
        l2s = W32S_GetProc16("WIN32S16", "UTLINEARTOSELECTOROFFSET");
    if (xlat && l2s)
        for (; xlat[n] && n < 32; n++) {
            u32 *field = (u32 *)xlat[n];
            if (*field) {
                w[0] = (u16)(*field >> 16);
                w[1] = (u16)*field;
                *field = W32S_Call16(l2s, 2, w);
            }
        }
    buf16 = buf ? W32S_Ptr16(buf, UT_SPAN) : 0;
    w[0] = (u16)(buf16 >> 16);
    w[1] = (u16)buf16;
    w[2] = (u16)(user >> 16);
    w[3] = (u16)user;
    res = W32S_Call16(r->proc16, 4, w);
    if (buf16)
        W32S_FreePtr16(buf16);
    return res;
}

/* the Win32 thunks, one a registration */
#define UT32(n) static u32 W32API ut32_##n(void *b, u32 u, void **x) { return ut32_call(n, b, u, x); }
UT32(0) UT32(1) UT32(2) UT32(3) UT32(4) UT32(5) UT32(6) UT32(7)
UT32(8) UT32(9) UT32(10) UT32(11) UT32(12) UT32(13) UT32(14) UT32(15)
static void *const ut32_fn[UT_MAX] = {
    ut32_0, ut32_1, ut32_2, ut32_3, ut32_4, ut32_5, ut32_6, ut32_7,
    ut32_8, ut32_9, ut32_10, ut32_11, ut32_12, ut32_13, ut32_14, ut32_15
};

/**
 * @brief The 16-bit callback's Win32 side (WIN32S16's W32S_CB_WORDS_DATA:
 *        the slot's data, then UT16CBProc's six words).
 * @param i the registration
 * @param bseg @param boff the buffer (16:16)
 * @param uhi @param ulo the user value
 * @param xseg @param xoff the translation list (16:16 pointers to 16:16 pointers)
 * @return UT32CBProc's answer
 */
static u32 W32API ut16_cb(u32 i, u32 bseg, u32 boff, u32 uhi, u32 ulo, u32 xseg, u32 xoff)
{
    struct ut_reg *r = i < UT_MAX ? &ut[i] : 0;
    u32 *xl, old[32], n = 0, res;
    void *buf;
    if (!r || !r->hmod || !r->cb32)
        return 0;
    buf = (bseg || boff) ? (void *)W32S_Flat16((bseg << 16) | (boff & 0xFFFFu)) : 0;
    xl = (xseg || xoff) ? (u32 *)W32S_Flat16((xseg << 16) | (xoff & 0xFFFFu)) : 0;
    if (xl)
        for (; xl[n] && n < 32; n++) {
            u32 *field = (u32 *)W32S_Flat16(xl[n]);
            old[n] = *field;
            *field = old[n] ? W32S_Flat16(old[n]) : 0;
        }
    res = r->cb32(buf, (uhi << 16) | (ulo & 0xFFFFu));
    while (n--)
        *(u32 *)W32S_Flat16(xl[n]) = old[n];
    return res;
}

/**
 * @brief UTRegister: a Universal Thunk from a Win32 module to a 16-bit DLL.
 * @param hModule the Win32 module (one registration each)
 * @param dll16 the 16-bit DLL's name
 * @param init_name its UTInit, or NULL
 * @param proc_name its UTProc
 * @param ppfn32 gets the Win32 thunk (UT32Proc)
 * @param cb32 the Win32 callback (UT32CBProc), or NULL
 * @param buf the buffer UTInit gets (16:16), or NULL
 * @return TRUE, or FALSE (the DLL or a function not there, UTInit's 0)
 */
u32 W32API UTRegister(u32 hModule, const char *dll16, const char *init_name, const char *proc_name,
                      void **ppfn32, void *cb32, void *buf)
{
    u32 i, free_i = UT_MAX, n = 0, p16, h16, init16, err = ERROR_PROC_NOT_FOUND;
    u16 w[4];
    if (!hModule || !dll16 || !proc_name || !ppfn32) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    for (i = 0; i < UT_MAX; i++) {
        if (ut[i].hmod == hModule && ut[i].pid == cur_pid()) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return 0;
        }
        if (!ut[i].hmod && free_i == UT_MAX)
            free_i = i;
    }
    if (free_i == UT_MAX) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    while (dll16[n])
        n++;
    p16 = W32S_Ptr16(dll16, n + 1);
    ut_log("UT name16 ", p16);
    w[0] = (u16)(p16 >> 16);
    w[1] = (u16)p16;
    ut_log("UT register ", hModule);
#ifdef W32SKRNL_TRACE
    OutputDebugStringA("UT dll ");
    OutputDebugStringA(dll16);
    OutputDebugStringA(" init ");
    OutputDebugStringA(init_name ? init_name : "-");
    OutputDebugStringA(" proc ");
    OutputDebugStringA(proc_name);
    OutputDebugStringA("\r\n");
#endif
    h16 = kernel16("LOADLIBRARY", 2, w) & 0xFFFFu;
    ut_log("UT dll16 ", h16);
    W32S_FreePtr16(p16);
    if (h16 < 32)
        return 0;               /* (the last error as it was: Win32s 1.30c's, W32UT) */
    i = free_i;
    ut[i].h16 = h16;
    ut[i].proc16 = proc16(h16, proc_name);
    ut[i].cb32 = (UT32CB)cb32;
    ut[i].cb16 = cb32 ? W32S_Callback16Ex((u32)ut16_cb, 6, 3, i) : 0;     /* W32S_CB_WORDS_DATA */
    ut[i].hmod = hModule;
    ut[i].pid = cur_pid();
    if (!ut[i].proc16)
        goto fail;
    if (init_name) {
        u32 buf16, ok;
        init16 = proc16(h16, init_name);
        if (!init16)
            goto fail;
        buf16 = buf ? W32S_Ptr16(buf, UT_SPAN) : 0;
        w[0] = (u16)(ut[i].cb16 >> 16);
        w[1] = (u16)ut[i].cb16;
        w[2] = (u16)(buf16 >> 16);
        w[3] = (u16)buf16;
        ut_log("UT init ", init16);
        ok = W32S_Call16(init16, 4, w);
        ut_log("UT init returned ", ok);
        if (buf16)
            W32S_FreePtr16(buf16);
        if (!ok) {
            err = 1114;         /* ERROR_DLL_INIT_FAILED (Win32s 1.30c's: W32UT) */
            goto fail;
        }
    }
    *ppfn32 = ut32_fn[i];
    /* (ERROR_ALREADY_EXISTS: Win32s 1.30c's after the process's first
       registration whose 16-bit DLL was loaded for it; over one already
       loaded, TOOLHELP.DLL or GDI.EXE, and on the same DLL loaded afresh
       again after UTUnRegister, the last error as it was: W32UT) */
    w[0] = (u16)h16;
    if ((kernel16("GETMODULEUSAGE", 1, w) & 0xFFFFu) == 1 && w32s_cur_proc
        && !(w32s_cur_proc->flags & W32P_UT_LOADED)) {
        w32s_cur_proc->flags |= W32P_UT_LOADED;
        SetLastError(183);
    }
    return 1;
fail:
    w[0] = (u16)h16;
    kernel16("FREELIBRARY", 1, w);
    ut[i].hmod = 0;
    SetLastError(err);
    return 0;
}

/**
 * @brief UTUnRegister: the module's Universal Thunk ended, its 16-bit DLL
 *        freed.
 * @param hModule the Win32 module
 */
void W32API UTUnRegister(u32 hModule)
{
    u32 i;
    u16 w[1];
    for (i = 0; i < UT_MAX; i++)
        if (ut[i].hmod && ut[i].hmod == hModule && ut[i].pid == cur_pid()) {
            w[0] = (u16)ut[i].h16;
            kernel16("FREELIBRARY", 1, w);
            ut[i].hmod = 0;
            ut[i].proc16 = 0;
        }
}

/**
 * @brief A process's end: the Universal Thunks it left registered ended,
 *        their 16-bit DLLs freed (Win32s 1.30c: W32UT's ITD.DLL loaded
 *        afresh by the next process after one killed in a 16-bit fault,
 *        [W32UT] gp=1).
 * @param pid the process
 */
void ut_process_end(u32 pid)
{
    u32 i;
    u16 w[1];
    for (i = 0; i < UT_MAX; i++)
        if (ut[i].hmod && ut[i].pid == pid) {
            w[0] = (u16)ut[i].h16;
            kernel16("FREELIBRARY", 1, w);
            ut[i].hmod = 0;
            ut[i].proc16 = 0;
        }
}
