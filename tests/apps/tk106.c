/**
 * @file tk106.c
 * @brief TK106.EXE: the registers KERNEL calls a local heap's LocalNotify
 *        procedure with. OLE 2's COMPOBJ reads the heap's information block
 *        through BX there (boot-test case lnotify).
 *
 * Each call's registers that hold the information block's address, the
 * heap's selector or an argument are named in TK.LOG.
 */
#include <windows.h>

extern void __cdecl log_write(const char FAR *buf, WORD len);
extern void __cdecl __far rec_cb6(void);
extern WORD __cdecl cb_count, __cdecl cb_ret;
extern BYTE __cdecl cb_log[];
typedef DWORD (FAR PASCAL *LN)(FARPROC);

static void put(LPCSTR s) { log_write(s, lstrlen(s)); }

/** @brief Names what a register holds. */
static void reg(LPCSTR n, WORD v, WORD info, WORD ds, WORD arg)
{
    char b[40];
    wsprintf(b, " %s=%s", n, (LPSTR)(v == info ? "info" : v == ds ? "heap" : v == arg ? "arg" : v ? "?" : "0"));
    put(b);
}

int __cdecl tmain(void)
{
    static const char *const names[] = { "ax", "bx", "cx", "dx", "si", "di", "ds", "es" };
    HGLOBAL g = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, 0x1000);
    WORD sel = SELECTOROF(GlobalLock(g)), info, i, j;
    HLOCAL a, c;
    LN ln = (LN)GetProcAddress(GetModuleHandle("KERNEL"), MAKEINTRESOURCE(14));
    LocalInit(sel, 0, 0xFFF);
    info = *(WORD FAR *)MAKELP(sel, 6);
    cb_ret = 0;
    _asm push ds
    _asm mov ds, sel
    ln((FARPROC)rec_cb6);
    a = LocalAlloc(LMEM_MOVEABLE, 0x100);
    c = LocalAlloc(LMEM_MOVEABLE | LMEM_DISCARDABLE, 0x100);
    LocalAlloc(LMEM_FIXED, 0x2000);
    LocalAlloc(LMEM_FIXED, 0x800);
    LocalAlloc(LMEM_FIXED, 0x700);
    LocalAlloc(LMEM_MOVEABLE, 0x7FF);
    LocalReAlloc(a, 0xC00, LMEM_MOVEABLE);
    _asm pop ds
    (void)a; (void)c;
    for (i = 0; i < cb_count && i < 16; i++) {
        WORD FAR *e = (WORD FAR *)&cb_log[i * 32];
        put(e[11] == 0 ? "full:" : e[11] == 1 ? "moved:" : "discard:");
        for (j = 0; j < 8; j++)
            if (names[j][0] != 'd' || names[j][1] != 'x' || e[11] == 0)    /* (any, but for "full") */
                reg(names[j], e[j + 1], info, sel, e[9]);
        if (e[11] == 0) {
            char b[40];
            wsprintf(b, " free %x needed %x", e[10], e[9]);
            put(b);
        }
        put("\r\n");
    }
    put("TK106 end\r\n");
    return 0;
}
