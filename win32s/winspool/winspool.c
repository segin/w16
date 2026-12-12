/*
 * winspool.c - w16's WINSPOOL.DRV for its own Win32s: its entry. The functions,
 * each failing as Win32s's do, are generated from winspool.spec
 * (tools/mkthunk32.py; ARCHITECTURE.md 12.23a).
 */
typedef unsigned long u32;

u32 __stdcall winspool_entry(u32 hi, u32 reason, u32 res)
{
    (void)hi, (void)reason, (void)res;
    return 1;
}
