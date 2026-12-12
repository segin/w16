/*
 * netapi32.c - w16's NETAPI32.DLL for its own Win32s: its entry. The functions,
 * each failing as Win32s's do, are generated from netapi32.spec
 * (tools/mkthunk32.py; ARCHITECTURE.md 12.23a).
 */
typedef unsigned long u32;

u32 __stdcall netapi32_entry(u32 hi, u32 reason, u32 res)
{
    (void)hi, (void)reason, (void)res;
    return 1;
}
