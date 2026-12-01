/*
 * util.c - small freestanding helpers (no C runtime in KERNEL).
 */
#include "kernel.h"

/* words, then the odd byte (they were C loops a byte at a time: the
   second KERNEL audit, performance 7) */
static void mset(u16 dseg, u16 doff, u16 v, u16 n);
#pragma aux mset = \
    "cld" \
    "mov ah, al" \
    "shr cx, 1" \
    "rep stosw" \
    "adc cx, cx" \
    "rep stosb" \
    parm [es] [di] [ax] [cx] modify exact [ax di cx];

static void mcpy(u16 dseg, u16 doff, u16 sseg, u16 soff, u16 n);
#pragma aux mcpy = \
    "push ds" \
    "mov ds, dx" \
    "cld" \
    "shr cx, 1" \
    "rep movsw" \
    "adc cx, cx" \
    "rep movsb" \
    "pop ds" \
    parm [es] [di] [dx] [si] [cx] modify exact [si di cx];

void kmemset(void FAR *d, u8 v, u16 n)
{
    mset(FP_SEG(d), FP_OFF(d), v, n);
}

/* (forward, as before: an overlap with d above s is not for it) */
void kmemcpy(void FAR *d, const void FAR *s, u16 n)
{
    mcpy(FP_SEG(d), FP_OFF(d), FP_SEG(s), FP_OFF(s), n);
}

u16 kstrlen(const char FAR *s)
{
    u16 n = 0;
    while (s[n])
        n++;
    return n;
}

static char upper(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

int kstricmp(const char FAR *a, const char FAR *b)
{
    while (*a && upper(*a) == upper(*b)) {
        a++;
        b++;
    }
    return upper(*a) - upper(*b);
}

/* Compare a NUL-terminated string with a length-prefixed one; 0 if equal. */
int kstrnicmp_p(const char FAR *a, const u8 FAR *pstr)
{
    u8 n = pstr[0], i;
    for (i = 0; i < n; i++)
        if (!a[i] || upper(a[i]) != upper((char)pstr[1 + i]))
            return 1;
    return a[n] != 0;
}

/* Write to DOS standard output. */
/* KERNEL's messages go to its own standard output: handle 1 of its PSP,
   not of the running task's (where it may be a file the task opened;
   KERNEL audit, low) */
/* (the fault report, fault.c: while set, kputs hands its text to this
   instead: the screen's rows counted, or the crash log's pass) */
void (__far *kputs_hook)(const char FAR *s);

void kputs(const char FAR *s)
{
    if (!*s)
        return;
    if (kputs_hook)
        kputs_hook(s);
    else
        kputs_out(s);
}

/* kputs to standard output, never through kputs_hook */
void kputs_out(const char FAR *s)
{
    regs16 r;
    if (!*s)
        return;
    kmemset(&r, 0, sizeof r);           /* (SI, DI ...: KERNEL audit, L35) */                         /* (0 bytes would truncate a
                                           redirected file: audit, low) */
    kernel_psp(1);
    r.ax = 0x4000;
    r.bx = 1;
    r.cx = kstrlen(s);
    r.dx = FP_OFF(s);
    r.ds = FP_SEG(s);
    r.es = 0;
    dos21(&r);
    kernel_psp(0);
}

/* ---- w16's own diagnostics (kdbg) ----
   Windows 3.1 writes nothing of its own to standard output while it
   runs (its OutputDebugString goes to handle 3, AUX: task.c). w16's
   diagnostics (unimplemented calls, WinOldApCall notes, [w16] schedlog
   and the like) went to handle 1, which a user's session has on the
   console: painted over Windows' screen (KERNEL audit, finding 9). They
   go to the file [w16] debuglog= names, appended, when it is set; else
   to KERNEL's standard output only while no Windows screen is up (make
   test, the boot before USER); else nowhere. Reports that end Windows
   (faults, the watchdog, "Error loading") switch to text mode and still
   use kputs. */
static char dbg_path[DOS_PATHMAX];     /* (was 80: KERNEL audit, L35) */
u16 win_screen;                 /* USER loaded, Windows' screen up */

void kdbg_init(const char FAR *path)
{
    u16 i;
    for (i = 0; path[i] && i < sizeof dbg_path - 1; i++)
        dbg_path[i] = path[i];
    /* a name too long for it is not cut short into another file's */
    dbg_path[path[i] ? 0 : i] = 0;
}

/* to the [w16] debuglog file only (nothing without it) */
void kdbg_file(const char FAR *s)
{
    regs16 r;
    u16 h;
    extern u16 __cdecl i21_in;          /* its own INT 21h calls are not
                                           [w16] int21log's (kentry.asm) */
    u16 was_in = i21_in;
    if (!dbg_path[0])
        return;
    i21_in = 1;
    kmemset(&r, 0, sizeof r);           /* (KERNEL audit, L35) */
    kernel_psp(1);
    r.ax = 0x3D01;                      /* open for writing */
    r.dx = FP_OFF((char FAR *)dbg_path);
    r.ds = FP_SEG((char FAR *)dbg_path);
    r.es = 0;
    if (dos21(&r)) {
        r.ax = 0x3C00;                  /* or create it */
        r.cx = 0;
        r.dx = FP_OFF((char FAR *)dbg_path);
        r.ds = FP_SEG((char FAR *)dbg_path);
        r.es = 0;
        if (dos21(&r)) {
            kernel_psp(0);
            i21_in = was_in;
            return;
        }
    }
    h = r.ax;
    r.ax = 0x4202;                      /* to the end */
    r.bx = h;
    r.cx = r.dx = 0;
    r.ds = r.es = 0;
    dos21(&r);
    r.ax = 0x4000;
    r.bx = h;
    r.cx = kstrlen(s);
    r.dx = FP_OFF(s);
    r.ds = FP_SEG(s);
    r.es = 0;
    dos21(&r);
    r.ax = 0x3E00;
    r.bx = h;
    r.ds = r.es = 0;
    dos21(&r);
    kernel_psp(0);
    i21_in = was_in;
}

void kdbg(const char FAR *s)
{
    if (dbg_path[0])
        kdbg_file(s);
    else if (!win_screen)
        kputs(s);
}

void kdbghex(u16 v)
{
    char b[5];
    int i;
    for (i = 3; i >= 0; i--) {
        u16 d = v & 15;
        b[i] = (char)(d < 10 ? '0' + d : 'A' + d - 10);
        v >>= 4;
    }
    b[4] = 0;
    kdbg(b);
}

void kputhex(u16 v)
{
    char b[5];
    int i;
    for (i = 3; i >= 0; i--) {
        u16 d = v & 15;
        b[i] = (char)(d < 10 ? '0' + d : 'A' + d - 10);
        v >>= 4;
    }
    b[4] = 0;
    kputs(b);
}

void kputdec(u16 v)
{
    char b[6];
    int i = 5;
    b[5] = 0;
    do {
        b[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    kputs(b + i);
}

/* [w16] exitmsg=1 (winboot.c; tests/dropin.sh sets it): "back to DOS"
   is printed when Windows ends. 3.1 prints nothing on a normal exit,
   and the screen may still be in graphics mode then. */
u16 exit_msg;

/* Restore the INT 21h vector and terminate the DOS process. */
void kexit_to_dos(u8 code)
{
    regs16 r;
    if (winboot_active && exit_msg) {   /* a debugging aid */
        kputs("w16: back to DOS, code ");
        kputhex(code);
        kputs("\r\n");
        wd_summary();                   /* [w16] hangwatch's margin */
        trace_print();
    }
    wd_stop();                  /* the RTC as it was (KERNEL audit, L14) */
    kmemset(&r, 0, sizeof r);           /* (KERNEL audit, L35) */
    if (old21) {
        r.ax = 0x0205;
        r.bx = 0x21;
        r.cx = (u16)(old21 >> 16);
        r.dx = (u16)old21;
        dpmi31(&r);
    }
    /* KERNEL's own PSP current for its 4Ch, not the running task's PDB
       (Windows 3.1's KRNL386 ends Windows with its own PSP current,
       observed: win386/vmm/dpmi.c, is_exit). A DPMI host tells the
       client's end from a task's by that PSP: w16's WIN386 took the 4Ch
       of ExitWindows, made in Program Manager's task with its PDB
       current, for that task's end, ended the PDB and returned; KERNEL
       went back into its caller and Program Manager faulted in USER
       (boot-test case exittree) */
    kernel_psp(1);
    if (winboot_active)
        tasks_dos_release();            /* task.c: the tasks' files and tables */
    r.ax = 0x4C00 | code;
    r.ds = r.es = 0;
    dos21(&r);
}
