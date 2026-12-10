/*
 * tk99.c - SSE and the coprocessor's state per VM (ARCHITECTURE.md 12.26;
 * tests/sseprobe.sh): started as the shell in 386 Enhanced mode on a
 * processor with SSE (DOSBox-X's pentium_iii), it writes C:\TK.LOG:
 *   cpuid fxsr=F sse=S        CPUID function 1's EDX bits 24 and 25
 *   addps R                   the four sums of (1,2,3,4) + (10,20,30,40),
 *                             as the floats' hex (41300000 41B00000
 *                             42040000 42300000): SSE works here (without
 *                             CR4.OSFXSR the ADDPS is an invalid opcode
 *                             and the program ends at it)
 *   box N                     WinExec of C:\VX21.COM (tests/dos/vx21.asm,
 *                             shown: a box in the background gets no time)
 *                             in a DOS box, which holds its own XMM7 and
 *                             x87 ST0 while it gives its time away; TK99
 *                             meanwhile holds its own in the same
 *                             registers and yields until C:\VX21.TXT is
 *                             there (at most 60 s)
 *   mine xmm7=ok|bad x87=ok|bad   its own registers after the box ran
 *   VX21 ...                  the box's line (its own registers)
 * With one state for all VMs, each side sees the other's values.
 */
#include <windows.h>
#include <string.h>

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
    b[digits] = 0;
    put(b);
}

/* CPUID function 1: EDX's high word (bits 16-31) */
static WORD cpuid_hi(void);
#pragma aux cpuid_hi = \
    0x66 0xB8 0x01 0x00 0x00 0x00   /* mov eax, 1 */ \
    0x0F 0xA2                       /* cpuid */ \
    0x66 0xC1 0xEA 0x10             /* shr edx, 16 */ \
    value [dx] modify [ax bx cx dx];

/* XMM0 = [si], XMM1 = [si+16], XMM0 += XMM1, [di] = XMM0 */
static void sse_add(void *a, void *out);
#pragma aux sse_add = \
    0x0F 0x10 0x04                  /* movups xmm0, [si] */ \
    0x0F 0x10 0x4C 0x10             /* movups xmm1, [si+16] */ \
    0x0F 0x58 0xC1                  /* addps xmm0, xmm1 */ \
    0x0F 0x11 0x05                  /* movups [di], xmm0 */ \
    parm [si] [di] modify exact [];

static void set_x7(void *a);
#pragma aux set_x7 = 0x0F 0x10 0x3C /* movups xmm7, [si] */ parm [si] modify exact [];
static void get_x7(void *a);
#pragma aux get_x7 = 0x0F 0x11 0x3D /* movups [di], xmm7 */ parm [di] modify exact [];
/* FNOP: with CR0.TS set it takes exception 7, so the VMM brings this VM's
   state back before XMM7 is read (DOSBox-X raises it for x87 instructions
   only, not for SSE's or WAIT, as Intel's processors do) */
static void fwait(void);
#pragma aux fwait = 0xD9 0xD0 modify exact [];
static void fild_w(void *a);
#pragma aux fild_w = 0xDF 0x04 /* fild word [si] */ parm [si] modify exact [];
static void fistp_w(void *a);
#pragma aux fistp_w = 0xDF 0x1D /* fistp word [di] */ parm [di] modify exact [];

static DWORD in_f[8] = {
    0x3F800000UL, 0x40000000UL, 0x40400000UL, 0x40800000UL,     /* 1 2 3 4 */
    0x41200000UL, 0x41A00000UL, 0x41F00000UL, 0x42200000UL      /* 10 20 30 40 */
};
static DWORD out_f[4];
static char pat[16] = "TK99 own pattern";
static char got[16];
static short num = 1234, back;

int __cdecl __far tmain(void)
{
    WORD hi;
    int i, sse;
    UINT r;
    DWORD t0;
    OFSTRUCT of;
    HFILE f;
    char line[80];
    MSG m;

    lf = _lcreat("C:\\TK.LOG", 0);
    if (lf == HFILE_ERROR) return 1;
    hi = cpuid_hi();
    sse = (hi >> 9) & 1;
    put("cpuid fxsr="); hex((hi >> 8) & 1, 1);
    put(" sse="); hex(sse, 1); put("\r\n");
    if (sse) {
        sse_add(in_f, out_f);
        put("addps");
        for (i = 0; i < 4; i++) { put(" "); hex(out_f[i], 8); }
        put("\r\n");
        set_x7(pat);
    }
    fild_w(&num);
    r = WinExec("C:\\VX21.COM", SW_SHOWNORMAL);
    put("box "); hex(r, 4); put("\r\n");
    t0 = GetTickCount();
    while (OpenFile("C:\\VX21.TXT", &of, OF_EXIST) == HFILE_ERROR && GetTickCount() - t0 < 60000UL) {
        while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) DispatchMessage(&m);
        Yield();
    }
    /* (VX21 closes its file just before it ends) */
    t0 = GetTickCount();
    while (GetTickCount() - t0 < 2000UL) Yield();
    put("mine xmm7=");
    if (sse) {
        fwait();
        get_x7(got);
        put(_fmemcmp(got, pat, 16) ? "bad" : "ok");
    } else
        put("none");
    fistp_w(&back);
    put(" x87="); put(back == num ? "ok" : "bad"); put("\r\n");
    f = OpenFile("C:\\VX21.TXT", &of, OF_READ);
    if (f != HFILE_ERROR) {
        i = _lread(f, line, sizeof line - 1);
        if (i > 0) { line[i] = 0; put(line); }
        _lclose(f);
    } else
        put("VX21 no result\r\n");
    _lclose(lf);
    return 0;
}
