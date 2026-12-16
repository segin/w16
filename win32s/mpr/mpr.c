/**
 * @file mpr.c
 * @brief w16's MPR.DLL for its own Win32s: its entry. The functions, each
 *        failing as Win32s's do, are generated from mpr.spec
 *        (tools/mkthunk32.py; ARCHITECTURE.md 12.23a).
 */
typedef unsigned long u32;

/**
 * @brief The DLL's entry: nothing to set up.
 * @return 1 (loaded)
 */
u32 __stdcall mpr_entry(u32 hi, u32 reason, u32 res)
{
    (void)hi, (void)reason, (void)res;
    return 1;
}

void __stdcall SetLastError(u32 e);

/**
 * @brief WNetFormatNetworkNameA/W (six arguments, the Win32 SDK's; not in
 *        Watcom's MPR.LIB, so not generated): 78h with last error 78h, as
 *        the rest of Win32s's MPR.
 * @return 78h (ERROR_CALL_NOT_IMPLEMENTED)
 */
u32 __stdcall WNetFormatNetworkNameA(u32 a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5)
{
    (void)a0, (void)a1, (void)a2, (void)a3, (void)a4, (void)a5;
    SetLastError(0x78);
    return 0x78;
}

/** @brief The wide form of WNetFormatNetworkNameA. @return 78h */
u32 __stdcall WNetFormatNetworkNameW(u32 a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5)
{
    (void)a0, (void)a1, (void)a2, (void)a3, (void)a4, (void)a5;
    SetLastError(0x78);
    return 0x78;
}

/**
 * @brief WNetSetConnectionA/W (three arguments, the Win32 SDK's; not in
 *        Watcom's MPR.LIB): 78h with last error 78h.
 * @return 78h (ERROR_CALL_NOT_IMPLEMENTED)
 */
u32 __stdcall WNetSetConnectionA(u32 a0, u32 a1, u32 a2)
{
    (void)a0, (void)a1, (void)a2;
    SetLastError(0x78);
    return 0x78;
}

/** @brief The wide form of WNetSetConnectionA. @return 78h */
u32 __stdcall WNetSetConnectionW(u32 a0, u32 a1, u32 a2)
{
    (void)a0, (void)a1, (void)a2;
    SetLastError(0x78);
    return 0x78;
}
