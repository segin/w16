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
 * - UTUnRegister(hModule) ends the module's registrations and frees one
 *   16-bit DLL (the last registration's).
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
 * Also observed there (W32UT): no check of hModule or of the callback
 * pointer; lpszProcName NULL with a UTInit and no callback a one-shot
 * initialisation (the DLL freed after it, *ppfn32Thunk untouched); names
 * below 10000h ordinals; *ppfn32Thunk written before UTInit, so left set
 * when it fails (1114); a function not there 1, the same function twice
 * for a module 1073 (another function of the same DLL allowed), a DLL not
 * there LoadLibrary's code made a Win32 error (2); the buffer's 16:16
 * offset the address modulo 32 KB (WIN32S16's UTLinearToSelectorOffset);
 * the callback's translated fields left flat after it; a registration
 * whose UTInit failed (1114) frees its DLL but stays registered, so the
 * same function again is 1073 until UTUnRegister; a callback given
 * without a UTInit makes nothing; UTUnRegister frees one 16-bit DLL, the
 * last registration's (ITD.DLL left loaded when GDI.EXE came after it);
 * a Win32 DLL freed with a registration open leaves it open (its 16-bit
 * DLL loaded): ended with the process.
 * UNVERIFIED: LoadLibrary's other codes' Win32 errors (0: 8, 3: 3,
 * 11 to 14 and 21: 11, others 87), a NULL field's value ending the
 * 32-to-16 translation list.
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

#define UT_MAX 32

typedef u32 (W32API *UT32CB)(void *buf, u32 user);

static struct ut_reg {
    u32 hmod;                           /* the Win32 module, 0: a free slot */
    u32 h16;                            /* the 16-bit DLL's instance */
    u32 proc16;                         /* its UTProc (16:16), 0: none */
    u32 cb16;                           /* the 16-bit callback (16:16), 0: none */
    UT32CB cb32;                        /* the Win32 callback */
    u32 pid;                            /* the process that registered it */
    u32 dead;                           /* its UTInit failed: kept, unusable */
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
 * @brief A Win32 address as 16:16 by WIN32S16's UTLinearToSelectorOffset
 *        (its selectors kept, the offset the address modulo 32 KB).
 * @param p the address (NULL: 0)
 * @return the 16:16 pointer
 */
static u32 to16(const void *p)
{
    static u32 l2s;
    u16 w[2];
    if (!p)
        return 0;
    if (!l2s)
        l2s = W32S_GetProc16("WIN32S16", "UTLINEARTOSELECTOROFFSET");
    if (!l2s)
        return 0;
    w[0] = (u16)((u32)p >> 16);
    w[1] = (u16)(u32)p;
    return W32S_Call16(l2s, 2, w);
}

/**
 * @brief GetProcAddress of the 16-bit DLL.
 * @param h16 its instance
 * @param name the function's name, or its ordinal (below 10000h)
 * @return its 16:16 address, 0 if not there
 */
static u32 proc16(u32 h16, const char *name)
{
    u32 n = 0, p16, r;
    u16 w[3];
    if ((u32)name < 0x10000u) {
        w[0] = (u16)h16;
        w[1] = 0;
        w[2] = (u16)(u32)name;
        return kernel16("GETPROCADDRESS", 3, w);
    }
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
 *        listed pointers made 16:16 for it, the fields left so.
 * @param i the registration
 * @param buf the buffer
 * @param user the user value
 * @param xlat the translation list (NULL-ended), or NULL
 * @return UTProc's DX:AX
 */
static u32 ut32_call(u32 i, void *buf, u32 user, void **xlat)
{
    struct ut_reg *r = &ut[i];
    u32 n = 0, buf16;
    u16 w[4];
    if (!r->hmod || !r->proc16 || r->dead)
        return 0;
    /* (Win32s 1.30c: the field still 16:16 after the call, its offset
       below 8000h; tests/win32s/w32ut.c) */
    if (xlat)
        for (; xlat[n] && n < 64; n++) {
            u32 *field = (u32 *)xlat[n];
            if (!*field)
                break;
            *field = to16((void *)*field);
        }
    buf16 = to16(buf);
    w[0] = (u16)(buf16 >> 16);
    w[1] = (u16)buf16;
    w[2] = (u16)(user >> 16);
    w[3] = (u16)user;
    return W32S_Call16(r->proc16, 4, w);
}

/* the Win32 thunks, one a registration */
#define UT32(n) static u32 W32API ut32_##n(void *b, u32 u, void **x) { return ut32_call(n, b, u, x); }
UT32(0) UT32(1) UT32(2) UT32(3) UT32(4) UT32(5) UT32(6) UT32(7)
UT32(8) UT32(9) UT32(10) UT32(11) UT32(12) UT32(13) UT32(14) UT32(15)
UT32(16) UT32(17) UT32(18) UT32(19) UT32(20) UT32(21) UT32(22) UT32(23)
UT32(24) UT32(25) UT32(26) UT32(27) UT32(28) UT32(29) UT32(30) UT32(31)
static void *const ut32_fn[UT_MAX] = {
    ut32_0, ut32_1, ut32_2, ut32_3, ut32_4, ut32_5, ut32_6, ut32_7,
    ut32_8, ut32_9, ut32_10, ut32_11, ut32_12, ut32_13, ut32_14, ut32_15,
    ut32_16, ut32_17, ut32_18, ut32_19, ut32_20, ut32_21, ut32_22, ut32_23,
    ut32_24, ut32_25, ut32_26, ut32_27, ut32_28, ut32_29, ut32_30, ut32_31
};

/**
 * @brief The 16-bit callback's Win32 side (WIN32S16's W32S_CB_WORDS_DATA:
 *        the slot's data, then UT16CBProc's six words).
 * @param i the registration
 * @param bseg @param boff the buffer (16:16)
 * @param uhi @param ulo the user value
 * @param xseg @param xoff the translation list (16:16 pointers to 16:16
 *        pointers; each field made flat and left so, as Win32s 1.30c does)
 * @return UT32CBProc's answer
 */
static u32 W32API ut16_cb(u32 i, u32 bseg, u32 boff, u32 uhi, u32 ulo, u32 xseg, u32 xoff)
{
    struct ut_reg *r = i < UT_MAX ? &ut[i] : 0;
    u32 *xl, n = 0;
    void *buf;
    if (!r || !r->hmod || !r->cb32)
        return 0;
    buf = (bseg || boff) ? (void *)W32S_Flat16((bseg << 16) | (boff & 0xFFFFu)) : 0;
    xl = (xseg || xoff) ? (u32 *)W32S_Flat16((xseg << 16) | (xoff & 0xFFFFu)) : 0;
    if (xl)
        for (; xl[n] && n < 64; n++) {
            u32 *field = (u32 *)W32S_Flat16(xl[n]);
            if (*field)
                *field = W32S_Flat16(*field);
        }
    return r->cb32(buf, (uhi << 16) | (ulo & 0xFFFFu));
}

/**
 * @brief KERNEL's LoadLibrary failure as a Win32 error.
 * @param code its answer (below 32)
 * @return the error
 */
static u32 ll_error(u32 code)
{
    if (code == 0)
        return ERROR_NOT_ENOUGH_MEMORY;
    if (code == 2 || code == 3)
        return code;
    if ((code >= 11 && code <= 14) || code == 21)
        return 11;              /* ERROR_BAD_FORMAT */
    return ERROR_INVALID_PARAMETER;
}

/**
 * @brief UTRegister: a Universal Thunk from a Win32 module to a 16-bit DLL.
 * @param hModule the Win32 module (not checked, as in Win32s 1.30c)
 * @param dll16 the 16-bit DLL's name
 * @param init_name its UTInit, or NULL (a name or an ordinal)
 * @param proc_name its UTProc, or NULL (a name or an ordinal); with no
 *        callback either, a one-shot UTInit: the DLL freed after it
 * @param ppfn32 gets the Win32 thunk (UT32Proc), before UTInit is called
 * @param cb32 the Win32 callback (UT32CBProc), or NULL (unused without a
 *        UTInit)
 * @param buf the buffer UTInit gets (16:16), or NULL
 * @return TRUE, or FALSE: 87 (no place for the thunk), LoadLibrary's error,
 *         1 (a function not there), 1073 (that function registered for
 *         the module already), 1114 (UTInit's 0), 8 (no slot)
 */
u32 W32API UTRegister(u32 hModule, const char *dll16, const char *init_name, const char *proc_name,
                      void **ppfn32, void *cb32, void *buf)
{
    u32 i, free_i = UT_MAX, n = 0, p16, h16, p = 0, err;
    u16 w[4];
    if (!dll16 || (proc_name && !ppfn32)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    for (i = 0; i < UT_MAX; i++)
        if (!ut[i].hmod) {
            free_i = i;
            break;
        }
    if (free_i == UT_MAX) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    while (dll16[n])
        n++;
    p16 = W32S_Ptr16(dll16, n + 1);
    w[0] = (u16)(p16 >> 16);
    w[1] = (u16)p16;
    ut_log("UT register ", hModule);
    {
        /* the process's error mode KERNEL's for the load (SEM_
           NOOPENFILEERRORBOX: no File Error box; Win32s 1.30c's, W32UT) */
        u16 em = (u16)(w32s_cur_proc ? w32s_cur_proc->error_mode : 0u), old;
        old = (u16)kernel16("SETERRORMODE", 1, &em);
        h16 = kernel16("LOADLIBRARY", 2, w) & 0xFFFFu;
        kernel16("SETERRORMODE", 1, &old);
    }
    ut_log("UT dll16 ", h16);
    W32S_FreePtr16(p16);
    if (h16 < 32) {
        SetLastError(ll_error(h16));
        return 0;
    }
    if (!cb32 || !init_name)
        cb32 = 0;               /* (a callback only through UTInit) */
    if (proc_name) {
        p = proc16(h16, proc_name);
        err = 1;
        if (!p)
            goto fail;
        err = 1073;             /* (ERROR_SERVICE_EXISTS: Win32s 1.30c's, W32UT) */
        for (i = 0; i < UT_MAX; i++)
            if (ut[i].hmod == hModule && ut[i].pid == cur_pid() && ut[i].proc16 == p)
                goto fail;
    } else if (!cb32) {
        /* a one-shot UTInit: no registration kept */
        u32 init16 = init_name ? proc16(h16, init_name) : 0, ok = 0, buf16;
        err = 1;
        if (!init16)
            goto fail;
        buf16 = to16(buf);
        w[0] = 0;
        w[1] = 0;
        w[2] = (u16)(buf16 >> 16);
        w[3] = (u16)buf16;
        ok = W32S_Call16(init16, 4, w);
        w[0] = (u16)h16;
        kernel16("FREELIBRARY", 1, w);
        if (!ok) {
            SetLastError(1114);
            return 0;
        }
        return 1;
    }
    i = free_i;
    ut[i].h16 = h16;
    ut[i].proc16 = p;
    ut[i].cb32 = (UT32CB)cb32;
    ut[i].cb16 = cb32 ? W32S_Callback16Ex((u32)ut16_cb, 6, 3, i) : 0;     /* W32S_CB_WORDS_DATA */
    ut[i].hmod = hModule;
    ut[i].pid = cur_pid();
    ut[i].dead = 0;
    if (proc_name)
        *ppfn32 = ut32_fn[i];   /* (set before UTInit: left so when it fails) */
    if (init_name) {
        u32 buf16, ok, init16 = proc16(h16, init_name);
        err = 1;
        if (!init16)
            goto fail_slot;
        buf16 = to16(buf);
        w[0] = (u16)(ut[i].cb16 >> 16);
        w[1] = (u16)ut[i].cb16;
        w[2] = (u16)(buf16 >> 16);
        w[3] = (u16)buf16;
        ut_log("UT init ", init16);
        ok = W32S_Call16(init16, 4, w);
        ut_log("UT init returned ", ok);
        err = 1114;             /* ERROR_DLL_INIT_FAILED (Win32s 1.30c's: W32UT) */
        if (!ok)
            goto fail_slot;
    }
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
fail_slot:
    /* Win32s 1.30c frees the DLL and the callback but keeps the thunk
       registered: the same function again is 1073 until UTUnRegister
       (W32UT). Here it is kept for that, and a call through it gives 0 */
    if (proc_name) {
        ut[i].dead = 1;
        ut[i].h16 = 0;
        ut[i].cb32 = 0;
    } else {
        ut[i].hmod = 0;
        ut[i].proc16 = 0;
    }
fail:
    w[0] = (u16)h16;
    kernel16("FREELIBRARY", 1, w);
    SetLastError(err);
    return 0;
}

/**
 * @brief UTUnRegister: the module's Universal Thunks ended, one 16-bit DLL
 *        freed (the last registration's, as Win32s 1.30c does).
 * @param hModule the Win32 module (not checked)
 */
void W32API UTUnRegister(u32 hModule)
{
    u32 i, h16 = 0;
    u16 w[1];
    for (i = 0; i < UT_MAX; i++)
        if (ut[i].hmod && ut[i].hmod == hModule && ut[i].pid == cur_pid()) {
            if (ut[i].h16)
                h16 = ut[i].h16;
            ut[i].hmod = 0;
            ut[i].proc16 = 0;
        }
    if (h16) {
        w[0] = (u16)h16;
        kernel16("FREELIBRARY", 1, w);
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
            if (w[0])
                kernel16("FREELIBRARY", 1, w);
            ut[i].hmod = 0;
            ut[i].proc16 = 0;
        }
}
