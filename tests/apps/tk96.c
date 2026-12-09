/*
 * tk96.c - the in-Windows half of the QEMU + gdb tracer (tools/gdbtrace.py,
 * tests/win32s/gdbtrace.sh): it tells the tracer, on QEMU's debug console
 * (port E9h, -debugcon), the linear addresses the tracer is to break on,
 * waits until the tracer has set its breakpoints, then lets the run go
 * on, and at the end lists every global block (owner, segment, base), so
 * that the tracer's hits can be named MODULE:segment:offset.
 *
 * Started from WIN.INI load= before the program under observation (run=).
 * Lines it writes (each ends with LF):
 *   GDBTRACE flag LIN       a word the tracer sets to 1 when it is ready
 *   GDBTRACE proc NAME LIN  an exported procedure's entry, e.g. KERNEL.45
 *                           (the list: WIN.INI [TK96] procs=MOD.ORD,...;
 *                           a module not loaded yet is loaded, and stays)
 *   GDBTRACE go             the flag was seen (or 60 seconds passed)
 *   GDBTRACE exec RESULT    [TK96] exec= started with WinExec, its result
 *   GDBTRACE exp MOD.ORD SEL OFF   [TK96] exports=MOD,...: each export
 *   BLK OWNER SEG BASE SIZE TYPE   one line a global block (TOOLHELP),
 *                           after [TK96] wait= seconds (default 25)
 *   GDBTRACE done
 * Everything here is w16's own code; the addresses come from
 * GetProcAddress and GetSelectorBase, and TOOLHELP's lists.
 */
#include <windows.h>
#include <toolhelp.h>

typedef BOOL (FAR PASCAL *P1)(void FAR *);
typedef BOOL (FAR PASCAL *P3)(void FAR *, WORD);
typedef BOOL (FAR PASCAL *PM)(void FAR *, HMODULE);

static volatile WORD ready;             /* the tracer writes 1 here */

static void outb(WORD port, BYTE v);
#pragma aux outb = "out dx, al" parm [dx] [al] modify exact [];

static void put(LPCSTR s)
{
    while (*s)
        outb(0xE9, (BYTE)*s++);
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

static DWORD lin(void FAR *p)
{
    return GetSelectorBase(SELECTOROF(p)) + OFFSETOF(p);
}

/* "MOD.ORD": the linear address of that export, 0 if none;
   "MOD#SEG+OFF" (hex OFF): segment SEG's selector base + OFF */
static void proc(LPCSTR item)
{
    char mod[16];
    int i = 0, ord = 0, segno = 0;
    WORD off = 0;
    HMODULE h;
    FARPROC f;
    while (*item && *item != '.' && *item != '#' && i < 15)
        mod[i++] = *item++;
    mod[i] = 0;
    if (*item == '#') {
        item++;
        while (*item >= '0' && *item <= '9')
            segno = segno * 10 + (*item++ - '0');
        if (*item == '+')
            item++;
        for (; *item; item++) {
            char c = *item;
            off = off * 16 + (c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
        }
    }
    if (*item == '.')
        item++;
    while (*item >= '0' && *item <= '9')
        ord = ord * 10 + (*item++ - '0');
    h = GetModuleHandle(mod);
    if (!h) {                           /* (a library not loaded yet: now) */
        char file[24];
        HINSTANCE l;
        lstrcpy(file, mod);
        lstrcat(file, ".DLL");
        l = LoadLibrary(file);
        h = (UINT)l >= 32 ? GetModuleHandle(mod) : NULL;
        if (!h) {
            put("GDBTRACE loadfail ");
            put(mod);
            put(" ");
            hex((WORD)l, 4);
            put("\n");
        }
    }
    if (segno) {
        /* the module database: segment table offset at 22h, 10-byte
           entries, the segment's handle at +8 (selector = handle | 1) */
        WORD FAR *mdb = (WORD FAR *)MAKELP(h, 0);
        DWORD a = 0;
        if (h) {
            WORD FAR *e = (WORD FAR *)MAKELP(h, mdb[0x11] + (segno - 1) * 10);
            a = GetSelectorBase(e[4] | 1) + off;
        }
        put("GDBTRACE proc ");
        put(mod);
        put("#");
        hex(segno, 2);
        put("+");
        hex(off, 4);
        put(" ");
        hex(a, 8);
        put("\n");
        return;
    }
    f = h ? GetProcAddress(h, MAKEINTRESOURCE(ord)) : NULL;
    put("GDBTRACE proc ");
    put(mod);
    put(".");
    hex(ord, 4);
    put(" ");
    hex(f ? lin((void FAR *)f) : 0, 8);
    put("\n");
}

static void wait_ms(DWORD ms)
{
    DWORD t = GetTickCount();
    while (GetTickCount() - t < ms)
        Yield();
}

int __cdecl __far tmain(void)
{
    char procs[256], *p, *q;
    DWORD t;
    HINSTANCE th;

    put("GDBTRACE flag ");
    hex(lin((void FAR *)&ready), 8);
    put("\n");
    GetProfileString("TK96", "procs", "KERNEL.45", procs, sizeof procs);
    for (p = procs; *p; p = q) {
        for (q = p; *q && *q != ','; q++)
            ;
        if (*q)
            *q++ = 0;
        proc(p);
    }
    /* [TK96] exports=MOD,...: every export of each as SEL:OFF (a
       segment's selector stays when it moves), so that the tracer can
       name a call's target */
    GetProfileString("TK96", "exports", "", procs, sizeof procs);
    for (p = procs; *p; p = q) {
        HMODULE h;
        WORD o;
        for (q = p; *q && *q != ','; q++)
            ;
        if (*q)
            *q++ = 0;
        h = GetModuleHandle(p);
        for (o = 1; h && o < 0x1000; o++) {
            FARPROC f = GetProcAddress(h, MAKEINTRESOURCE(o));
            if (!f)
                continue;
            put("GDBTRACE exp ");
            put(p);
            put(".");
            hex(o, 4);
            put(" ");
            hex(SELECTOROF(f), 4);
            hex(OFFSETOF(f), 4);
            put("\n");
        }
    }
    put("GDBTRACE wait\n");
    t = GetTickCount();
    while (!ready && GetTickCount() - t < 60000)
        Yield();
    put(ready ? "GDBTRACE go\n" : "GDBTRACE go (no tracer)\n");
    {
        /* [TK96] exec=: the program to start once the tracer is ready */
        char cmd[128];
        if (GetProfileString("TK96", "exec", "", cmd, sizeof cmd)) {
            UINT r = WinExec(cmd, SW_SHOWNORMAL);
            put("GDBTRACE exec ");
            hex(r, 4);
            put("\n");
        }
    }

    {
        int n = GetProfileInt("TK96", "wait", 25);
        while (n-- > 0)
            wait_ms(1000);
    }
    th = LoadLibrary("TOOLHELP.DLL");
    if ((UINT)th >= 32) {
        P1 gf = (P1)GetProcAddress(th, "GlobalFirst");
        P1 gn = (P1)GetProcAddress(th, "GlobalNext");
        PM mfh = (PM)GetProcAddress(th, "ModuleFindHandle");
        GLOBALENTRY ge;
        MODULEENTRY me;
        BOOL more;
        ge.dwSize = sizeof ge;
        me.dwSize = sizeof me;
        for (more = ((P3)gf)(&ge, GLOBAL_ALL); more; more = ((P3)gn)(&ge, GLOBAL_ALL)) {
            if (!ge.dwAddress || (ge.wType != GT_CODE && ge.wType != GT_DGROUP &&
                                  ge.wType != GT_DATA && ge.wType != GT_TASK &&
                                  ge.wType != GT_MODULE && ge.wType != GT_UNKNOWN))
                continue;
            put("BLK ");
            if (mfh && mfh(&me, (HMODULE)ge.hOwner))
                put(me.szModule);
            else {
                put("?");
                hex((WORD)ge.hOwner, 4);
            }
            put(" ");
            hex(ge.wData, 4);
            put(" ");
            hex(ge.dwAddress, 8);
            put(" ");
            hex(ge.dwBlockSize, 8);
            put(" ");
            hex(ge.wType, 2);
            put("\n");
        }
    }
    put("GDBTRACE done\n");
    return 0;
}
