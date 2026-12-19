/*
 * tk97.c - W32SYS.DLL's ordinals that Win32s's own WIN32S16.DLL imports
 * (8 and 9: WIN32S16 calls 9 as its task starts, with a selector it has
 * just made; ARCHITECTURE.md 12.24), called directly: started as the
 * shell or from load=, it writes C:\TK97.LOG:
 *   ord N SEL:OFF        GetProcAddress(W32SYS, N) for N = 1..40 (0:0
 *                        when there is none), with the selector's access
 *                        rights and limit
 *   call N CASE ...      for each [TK97] calls= ordinal (default 9), each
 *                        case: the registers given (AX=1111h BX=2222h
 *                        CX=3333h DX=4444h SI=5555h DI=6666h), eight
 *                        argument words, then the registers after, the
 *                        bytes the callee took off the stack beyond its
 *                        return address, and the argument selector's
 *                        base, limit and rights before and after
 * [TK97] module= and file= probe another library alike (default W32SYS,
 * W32SYS.DLL).
 * Values only, through KERNEL's own calls and LAR/LSL; nothing of Win32s's
 * code is looked at.
 */
#include <windows.h>

static HFILE lf;

static void put(LPCSTR s)
{
    _lwrite(lf, s, lstrlen(s));
}

static void hex(DWORD v, int digits)
{
    char b[10];
    int i;
    for (i = digits - 1; i >= 0; i--) {
        b[i] = "0123456789ABCDEF"[(WORD)v & 15];
        v >>= 4;
    }
    b[digits] = ' ';
    b[digits + 1] = 0;
    put(b);
}

static WORD lar(WORD sel);
#pragma aux lar = "xor ax, ax" "lar ax, dx" "jz l1" "xor ax, ax" "l1:" \
    parm [dx] value [ax] modify exact [ax];
static DWORD lsl(WORD sel);
#pragma aux lsl = ".386" "xor eax, eax" "movzx edx, dx" "lsl eax, edx" "jz l1" \
    "xor eax, eax" "l1:" "mov edx, eax" "shr edx, 16" \
    parm [dx] value [dx ax] modify exact [ax dx];

static WORD g_in[6], g_out[6], g_args[8], g_sp;
static WORD get_ds(void);
#pragma aux get_ds = "mov ax, ds" value [ax] modify exact [ax];
static FARPROC g_fn;

static void docall(void)
{
    _asm {
        push bp
        push si
        push di
        push es
        push ds
        mov bp, sp
        push word ptr g_args+14
        push word ptr g_args+12
        push word ptr g_args+10
        push word ptr g_args+8
        push word ptr g_args+6
        push word ptr g_args+4
        push word ptr g_args+2
        push word ptr g_args
        mov ax, word ptr g_in
        mov bx, word ptr g_in+2
        mov cx, word ptr g_in+4
        mov dx, word ptr g_in+6
        mov si, word ptr g_in+8
        mov di, word ptr g_in+10
        call dword ptr g_fn
        push ds
        push ax
        mov ax, ss
        mov ds, ax
        mov ax, [bp]            ; (our DS, saved first)
        mov ds, ax
        pop ax
        mov word ptr g_out, ax
        pop ax                  ; (the DS it returned with: dropped)
        mov word ptr g_out+2, bx
        mov word ptr g_out+4, cx
        mov word ptr g_out+6, dx
        mov word ptr g_out+8, si
        mov word ptr g_out+10, di
        mov ax, sp
        mov word ptr g_sp, ax
        mov ax, bp
        sub ax, word ptr g_sp
        mov word ptr g_sp, ax   ; bytes still on the stack (16 - taken)
        mov sp, bp
        pop ds
        pop es
        pop di
        pop si
        pop bp
    }
}

/* DPMI: one LDT descriptor, base 0, limit FFFFFFFFh, these rights */
static WORD dpmi_sel(WORD rights)
{
    WORD sel = 0;
    _asm {
        xor ax, ax
        mov cx, 1
        int 31h
        jc fail
        mov sel, ax
        mov bx, ax
        mov ax, 7
        xor cx, cx
        xor dx, dx
        int 31h
        mov bx, sel
        mov ax, 8
        mov cx, 0FFFFh
        mov dx, 0FFFFh
        int 31h
        mov bx, sel
        mov ax, 9
        mov cx, rights
        int 31h
    fail:
    }
    return sel;
}

static void desc(WORD sel)
{
    put("[");
    hex(GetSelectorBase(sel), 8);
    hex(lsl(sel), 8);
    hex(lar(sel), 4);
    put("] ");
}

static void one(int ord, LPCSTR name, WORD sel)
{
    int i;
    static const WORD in[6] = { 0x1111, 0x2222, 0x3333, 0x4444, 0x5555, 0x6666 };
    for (i = 0; i < 6; i++)
        g_in[i] = in[i];
    put("call ");
    hex(ord, 2);
    put(name);
    put(" args ");
    for (i = 0; i < 8; i++)
        hex(g_args[i], 4);
    put("sel ");
    hex(sel, 4);
    desc(sel);
    docall();
    put("-> ax bx cx dx si di ");
    for (i = 0; i < 6; i++)
        hex(g_out[i], 4);
    put("took ");
    hex(16 - g_sp, 4);
    put("sel ");
    desc(sel);
    put("\r\n");
}

int __cdecl __far tmain(void)
{
    HMODULE h;
    int i;
    char calls[64], *p;
    lf = _lcreat("C:\\TK97.LOG", 0);
    {
        /* [TK97] module= the module (default W32SYS), file= its file
           (default W32SYS.DLL): another library's exports probed alike */
        char mod[32], file[80];
        GetProfileString("TK97", "module", "W32SYS", mod, sizeof mod);
        GetProfileString("TK97", "file", "W32SYS.DLL", file, sizeof file);
        h = GetModuleHandle(mod);
        if (!h) {
            HINSTANCE l = LoadLibrary(file);
            h = (UINT)l >= 32 ? GetModuleHandle(mod) : NULL;
        }
    }
    put("w32sys ");
    hex((WORD)h, 4);
    put("\r\n");
    if (!h) {
        _lclose(lf);
        return 0;
    }
    for (i = 1; i <= 40; i++) {
        FARPROC f = GetProcAddress(h, MAKEINTRESOURCE(i));
        put("ord ");
        hex(i, 2);
        hex(SELECTOROF(f), 4);
        hex(OFFSETOF(f), 4);
        if (f) {
            hex(lar(SELECTOROF(f)), 4);
            hex(lsl(SELECTOROF(f)), 8);
        }
        put("\r\n");
    }
    GetProfileString("TK97", "calls", "9", calls, sizeof calls);
    for (p = calls; *p; ) {
        int ord = 0;
        WORD s, dsel, myds;
        while (*p >= '0' && *p <= '9')
            ord = ord * 10 + (*p++ - '0');
        if (*p)
            p++;
        g_fn = GetProcAddress(h, MAKEINTRESOURCE(ord));
        if (!g_fn)
            continue;
        myds = get_ds();
        if (GetProfileInt("TK97", "ptr", 0)) {
            /* [TK97] ptr=1: only a far pointer to 64 CCh bytes (the
               arguments' last), then one to a PE file's path, each
               buffer's bytes after (W32SYS's named exports) */
            static BYTE pb[2][64];
            int k, j;
            for (k = 0; k < 2; k++)
                for (j = 0; j < 64; j++)
                    pb[k][j] = 0xCC;
            lstrcpy((LPSTR)pb[1], "C:\\WINDOWS\\SYSTEM\\WIN32S\\W32SKRNL.DLL");
            if (GetProfileInt("TK97", "own", 0))
                lstrcpy((LPSTR)pb[1], "C:\\W16\\SYSTEM\\WIN32S\\W32SKRNL.DLL");
            for (i = 0; i < 8; i++)
                g_args[i] = 0;
            for (k = 0; k < 2; k++) {
                g_args[0] = OFFSETOF((LPVOID)pb[k]);
                g_args[1] = myds;
                one(ord, k ? "path" : "ptr", myds);
                put("buf ");
                for (j = 0; j < 64; j++)
                    hex(pb[k][j], 2);
                put("\r\n");
            }
            continue;
        }
        /* a fresh selector, as WIN32S16's (DPMI's: base 0, limit 0) */
        s = AllocSelector(0);
        for (i = 0; i < 8; i++)
            g_args[i] = 0;
        g_args[0] = s;
        one(ord, "fresh", s);
        /* a copy of our data segment's */
        dsel = AllocSelector(myds);
        g_args[0] = dsel;
        one(ord, "dscopy", dsel);
        /* a flat 32-bit data selector, as WIN32S16 makes (base 0,
           limit FFFFFFFFh) */
        SetSelectorBase(s, 0);
        SetSelectorLimit(s, 0xFFFFFFFFUL);
        g_args[0] = s;
        one(ord, "flat", s);
        FreeSelector(s);
        FreeSelector(dsel);
        if (ord == 8) {
            /* every word pair a far pointer to a buffer of CCh bytes
               (the fourth: a path), word 6 a small number; the
               buffers' bytes that changed */
            static BYTE buf[4][64];
            int k, j;
            for (k = 0; k < 4; k++)
                for (j = 0; j < 64; j++)
                    buf[k][j] = 0xCC;
            lstrcpy((LPSTR)buf[3], "C:\\WINDOWS\\SYSTEM\\W32SYS.DLL");
            for (k = 0; k < 3; k++) {
                g_args[2 * k] = OFFSETOF((LPVOID)buf[k]);
                g_args[2 * k + 1] = myds;
            }
            g_args[6] = 5;
            one(ord, "ptrs", myds);
            g_args[0] = OFFSETOF((LPVOID)buf[3]);
            g_args[2] = OFFSETOF((LPVOID)buf[3]);
            g_args[4] = OFFSETOF((LPVOID)buf[3]);
            one(ord, "path", myds);
            for (k = 0; k < 4; k++) {
                put("buf ");
                hex(k, 1);
                for (j = 0; j < 64; j++)
                    hex(buf[k][j], 2);
                put("\r\n");
            }
        }
        {
            static const WORD rights[] = { 0xC09A, 0xC092, 0x4092, 0xC0FA, 0xC0F2, 0x40F2 };
            int k;
            for (k = 0; k < 6; k++) {
                WORD d = dpmi_sel(rights[k]);
                if (!d)
                    continue;
                g_args[0] = d;
                one(ord, "dpmi", d);
            }
        }
    }
    put("end\r\n");
    _lclose(lf);
    return 0;
}
