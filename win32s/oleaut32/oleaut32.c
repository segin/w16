/*
 * oleaut32.c - w16's OLEAUT32.DLL for its own Win32s (ARCHITECTURE.md
 * 12.23a): its entry (the interfaces added to OLE32's proxy engine) and
 * what is neither native (native.c), a conversion (conv.c, typeinfo.c),
 * dispatch (invoke.c) nor a call to 16-bit OLE 2's own (gen_fn.c).
 */
#include "../ole32/ole32i.h"
#include "oleauti.h"

void aut_ifaces_init(void);
u32 __stdcall LHashValOfNameSys(u32, u32, const wchar *);

u32 __stdcall LHashValOfNameSysA(u32 syskind, u32 lcid, const char *name)
{
    wchar *w = a2w(name);
    u32 r = LHashValOfNameSys(syskind, lcid, w);
    t32_mfree(w);
    return r;
}

u32 __stdcall oleaut32_entry(u32 inst, u32 reason, u32 reserved)
{
    (void)inst; (void)reserved;
    if (reason == 1)                    /* DLL_PROCESS_ATTACH */
        aut_ifaces_init();
    return 1;
}
