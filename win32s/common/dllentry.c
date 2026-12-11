/* dllentry.c - the entry of w16's generated-only thunk DLLs (SHELL32) */
#include "thunk32.h"

u32 __stdcall dll_entry(u32 hi, u32 reason, u32 res)
{
    (void)hi, (void)res;
    if (reason == 1)                    /* DLL_PROCESS_ATTACH */
        return t32_init();
    return 1;
}
