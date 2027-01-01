/*
 * fault.c - while booting Windows, report a processor exception (which
 * module and segment faulted, and the registers) and leave to DOS,
 * instead of DOSX's "Fault outside of MS-DOS Extender". A debugging aid
 * for the drop-in boot (tests/dropin.sh); Windows' own KERNEL hooks these
 * exceptions too (Pietrek, ch. 1), to handle them. A fault inside a
 * module's "__GP" range resumes at its recovery code (gp_handler below);
 * a program's fault gets Windows 3.1's Application Error box and ends the
 * program, Windows going on (fault_box_prep, fault_box: [w16] FaultBox);
 * the rest (KERNEL's own faults, a fault while one is handled, no USER
 * yet) are reported and end Windows. Every fault goes to the crash log.
 */
#include "kernel.h"
#include "kfile.h"
#include "w16ver.h"

u32 KAPI GetProcAddress(u16 h, const char FAR *name);
u16 KAPI GetPrivateProfileInt(const char FAR *sec, const char FAR *key, u16 def,
                              const char FAR *file);
static const char sysini[] = "SYSTEM.INI";

extern u16 __cdecl fault_regs[16];
#define I21_N 64                /* INT 21h calls in the ring (kentry.asm) */
extern u16 __cdecl i21_ring[I21_N * 5];
extern u16 __cdecl i21_pos;
extern void __far fault_entry_00h(void);
extern void __far fault_entry_06h(void);
extern void __far fault_entry_0Bh(void);
extern void __far fault_entry_0Ch(void);
extern void __far fault_entry_0Dh(void);
extern void __far fault_entry_0Eh(void);
#pragma aux fault_entry_00h "*"
#pragma aux fault_entry_06h "*"
#pragma aux fault_entry_0Bh "*"
#pragma aux fault_entry_0Ch "*"
#pragma aux fault_entry_0Dh "*"
#pragma aux fault_entry_0Eh "*"

/* INT 10h in real mode (DPMI 0300h, the host's stack) with AX, BX and
   CX; rmc then holds what it returned. 0 when DPMI refused. */
static struct {
    u32 edi, esi, ebp, res, ebx, edx, ecx, eax;
    u16 flags, es, ds, fs, gs, ip, cs, sp, ss;
} rmc;

static int rm_int10(u16 ax, u16 bx, u16 cx)
{
    regs16 r;
    kmemset(&rmc, 0, sizeof rmc);
    kmemset(&r, 0, sizeof r);
    rmc.eax = ax;
    rmc.ebx = bx;
    rmc.ecx = cx;
    r.ax = 0x0300;
    r.bx = 0x10;
    r.di = FP_OFF((void FAR *)&rmc);
    r.es = FP_SEG((void FAR *)&rmc);
    return !dpmi31(&r);
}

/* Back to text mode before a report goes to the screen, as Windows'
   own KERNEL does before "Error loading ..." (Pietrek, TextMode: USER's
   DisableOEMLayer if it can, else INT 10h AX=0003h). w16 uses INT 10h
   (in real mode, through DPMI 0300h): KERNEL leaves to DOS right after,
   so the display driver's state is not needed any more. 1 when mode 3
   was set (not without a display driver: the screen is text already). */
u16 text_mode(void)
{
    win_screen = 0;                     /* (reports go to the screen now) */
    if (!winboot_active || !module_find("DISPLAY"))
        return 0;
    rm_int10(0x0003, 0, 0);
    return 1;
}

/* the screen's rows (INT 10h AX=1130h: DL = rows - 1, on an EGA or VGA;
   other adapters leave DL as it was, 0: 25) */
static u16 rpt_rows = 25;

static void rows_now(void)
{
    u16 n;
    rpt_rows = 25;
    if (rm_int10(0x1130, 0, 0)) {
        n = (u8)rmc.edx + 1;
        if (n > 25 && n <= 60)
            rpt_rows = n;
    }
}

/* The fault report in 80x50: after mode 3, the VGA's 8x8 ROM font (INT
   10h AX=1112h, BL=0), so the registers, the stack, its frames and the
   INT 21h calls fit on one screen. Only on a VGA (INT 10h AX=1A00h: AL
   1Ah, BL 7 or 8, the active display): another adapter stays at 25 rows
   (an EGA would give 43). DOS's prompt after the report stays in 50
   rows (MODE CO80, or any program's mode set, gives 25 again). */
static void rows50(void)
{
    if (rm_int10(0x1A00, 0, 0) && (u8)rmc.eax == 0x1A &&
        ((u8)rmc.ebx == 7 || (u8)rmc.ebx == 8)) {
        rm_int10(0x1112, 0x0000, 0);
        rm_int10(0x0100, 0, 0x0607);    /* the cursor in lines 6-7 of 8 */
    }
    rows_now();
}

static void hook(u8 n, void (__far *h)(void))
{
    regs16 r;
    r.ax = 0x0203;
    r.bx = n;
    r.cx = FP_SEG(h);
    r.dx = FP_OFF(h);
    r.ds = r.es = 0;
    dpmi31(&r);
}

static void rpt_init(void);

void fault_init(void)
{
    rpt_init();
    hook(0x00, fault_entry_00h);
    hook(0x06, fault_entry_06h);
    hook(0x0B, fault_entry_0Bh);
    hook(0x0C, fault_entry_0Ch);
    hook(0x0D, fault_entry_0Dh);
    hook(0x0E, fault_entry_0Eh);
}

static u16 lar_any(u16 sel);
#pragma aux lar_any = "lar ax, ax" "jz l1" "xor ax, ax" "l1:" parm [ax] value [ax];
static u16 lsl(u16 sel);
#pragma aux lsl = \
    "xor ax, ax" \
    "lsl ax, dx" \
    parm [dx] value [ax] modify exact [ax];

#ifdef KRNL386
/* A 32-bit segment (the descriptor's D/B bit): Win32 code and its stack
   and data run on Win32s's flat selectors (base FFFF0000h, limit 4 GB,
   ARCHITECTURE.md 12.20). The 16-bit exception frame KERNEL gets holds
   only the low words of such a fault's EIP and ESP, so its IP, SP and
   BP are not where the program was: no word is read there (Win32
   address 0-FFFFh, linear FFFF0000h up, is not present), and nothing
   runs on such a stack (SS:SP with SS a 32-bit stack pushes at ESP,
   whose high word is whatever ring 0 left: the box's frames went into
   the VMM's memory, 7-Zip's installer under Win32s). lar_hi: the
   descriptor's upper dword's high word (D/B its bit 6, G bit 7), 0 when
   LAR fails */
static u16 lar_hi(u16 sel);
#pragma aux lar_hi = \
    0x66 0x33 0xC0              /* xor eax, eax */          \
    0x66 0x0F 0xB7 0xD3         /* movzx edx, bx */         \
    0x66 0x0F 0x02 0xC2         /* lar eax, edx */          \
    0x66 0xC1 0xE8 0x10         /* shr eax, 16 */           \
    parm [bx] value [ax] modify exact [ax dx];
/* the 32-bit limit (0 when LSL fails) */
static u32 lsl_32(u16 sel);
#pragma aux lsl_32 = \
    0x66 0x33 0xC0              /* xor eax, eax */          \
    0x66 0x0F 0xB7 0xD3         /* movzx edx, bx */         \
    0x66 0x0F 0x03 0xC2         /* lsl eax, edx */          \
    0x66 0x8B 0xD0              /* mov edx, eax */          \
    0x66 0xC1 0xEA 0x10         /* shr edx, 16 */           \
    parm [bx] value [dx ax] modify exact [ax dx];
#define seg_32(sel) ((lar_hi(sel) & 0x40) != 0)
#else
#define seg_32(sel) 0
#endif

/* the highest 16-bit offset of sel (0 when LSL fails): a 16-bit LSL
   gives a huge segment's limit's low word only, which made good offsets
   look bad */
static u16 lim16(u16 sel)
{
#ifdef KRNL386
    u32 l = lsl_32(sel);
    return l > 0xFFFFUL ? 0xFFFF : (u16)l;
#else
    return lsl(sel);
#endif
}

/* ---- "__GP" tables (Schulman, Undocumented Windows ch. 5, _GP and
   HasGPHandler): a module that validates parameters by letting a load
   fault exports "__GP", a table of { code selector, low offset, high
   offset, recovery offset } ending with a 0 selector; a fault at an
   offset from low up to (not including) high resumes at the recovery
   offset in the same segment. TK38 (3.1): KERNEL (35 entries, as
   KERNEL.342), USER (121), GDI (69) have one, DISPLAY none;
   HasGPHandler(seg:low ... seg:high-1) returns the recovery offset,
   seg:high and seg:low-1 give 0. TK40 (3.1, a stand-in module named
   PENWIN whose resident "__GP" covers a faulting load): the recovery
   code gets the fault's registers, DS, ES and SS, SP 4 lower with the
   faulting IP and then the error code pushed, flags 3202h
   (kentry.asm, fault_exit). Only the resident name is looked at. */
static int readable(u16 sel, u16 off, u16 len);

static u16 gp_find(u16 cs, u16 ip)
{
    module FAR *m;
    u16 i;
    u32 t, off;
    const u16 FAR *e;
    for (m = module_first; m; m = m->next)
        for (i = 0; i < m->seg_count; i++)
            if (m->seg[i].sel && (m->seg[i].sel | 7) == (cs | 7))
                goto found;
    return 0;
found:
    /* (the resident names only, as 3.1: GetProcAddress went on to read a
       module's non-resident names from its file, DOS calls and a global
       allocation inside the fault) */
    {
        static const u8 gp_name[] = "\4__GP";
        u16 ord, sel, offs;
        int is_const;
        if (!(m->flags & NEF_LIBRARY) ||     /* (as GetProcAddress gave) */
            !mod_find_resident(m, gp_name, &ord) ||
            !module_entry(m, ord, &sel, &offs, &is_const) || is_const)
            return 0;
        t = ((u32)sel << 16) | offs;
    }
    /* (each entry inside the segment before it is read: KERNEL audit,
       medium 19) */
    /* (and the segment readable and present, the offset not wrapping
       at 64K, which went round for ever) */
    for (off = FP_OFF(t); off + 7 <= 0xFFFFUL && readable(FP_SEG(t), (u16)off, 8); off += 8) {
        e = (const u16 FAR *)MK_FP(FP_SEG(t), (u16)off);
        if (!e[0])
            break;
        if ((e[0] | 7) == (cs | 7) && ip >= e[1] && ip < e[2])
            return e[3];
    }
    return 0;
}

/* KERNEL's own "__GP" (KERNEL.342): empty. 3.1's KERNEL lets its
   string and validation functions fault and recovers through its table
   (35 entries); w16's check pointers before using them (kstr.asm,
   kmisc.c), so it has no ranges to list. */
u16 gp_table[4];
#pragma aux gp_table "__GP"

/* KERNEL.338 */
u16 KAPI HasGPHandler(u32 addr)
{
    return gp_find((u16)(addr >> 16), (u16)addr);
}

/* readable and present (VERR passes a not-present one, whose load
   faults again: KERNEL audit, medium 20) */
static u16 seg_ok(u16 sel);
#pragma aux seg_ok = \
    "xor ax, ax" \
    "verr dx" \
    "jnz no" \
    "lar ax, dx" \
    "and ax, 8000h" \
    "no:" \
    parm [dx] value [ax] modify exact [ax];

/* called by fault_exit (kentry.asm): the recovery offset for a GP,
   stack or not-present fault in a "__GP" range, else 0 */
u16 __cdecl __far gp_handler(void)
{
    u16 *f = fault_regs, r;
    if (f[0] != 0x0B && f[0] != 0x0C && f[0] != 0x0D)
        return 0;
    if (seg_32(f[3]) || seg_32(f[6]))
        return 0;               /* (resumed on SS:SP: never a 32-bit stack) */
    r = gp_find(f[3], f[2]);
    if (r) {
        /* (fault_exit resumes on SS:SP with six words pushed: only on a
           present, writable data segment that is not expand-down, with
           those 12 bytes below SP; else the fault goes to the box: a
           stack fault in a "__GP" range faulted again in KERNEL) */
        u16 ar = lar_any(f[6]);
        if (!f[6] || !seg_ok(f[6]) || (ar & 0x0800) || !(ar & 0x0200) || (ar & 0x0400) ||
            f[5] < 12 || (u32)f[5] > (u32)lim16(f[6]) + 1)
            return 0;
        if (f[14] && !seg_ok(f[14]))
            f[14] = 0;
        if (f[15] && !seg_ok(f[15]))
            f[15] = 0;
    }
    return r;
}

/* ---- reading memory the report does not own ----
   The fault report reads the faulting stack, the module list and the
   names in it: any of them can be what went wrong. Every read is checked
   first: the selector must be readable and present (VERR, LAR), not an
   expand-down segment (whose valid offsets lie above its limit), and the
   bytes inside the limit (LSL), and not a 32-bit segment (seg_32: a
   16-bit offset there is not the program's). A read that does not pass
   is not made; the raw value is printed instead. */
static int readable(u16 sel, u16 off, u16 len)
{
    u16 ar;
    if (!len)
        return 1;
    if ((u32)off + len - 1 > 0xFFFFUL || !seg_ok(sel) || seg_32(sel))
        return 0;
    ar = lar_any(sel);
    if (!(ar & 0x0800) && (ar & 0x0400))        /* expand-down data */
        return 0;
    return (u32)off + len - 1 <= (u32)lim16(sel);
}

/* " (MODULE:n base ... limit ...)" for the module segment sel belongs
   to; where() writes to the screen in a report, to kdbg in a note */
static int where_dbg;
static void wputs(const char FAR *s) { if (where_dbg) kdbg(s); else kputs(s); }
static void wputhex(u16 v) { if (where_dbg) kdbghex(v); else kputhex(v); }
static void wputdec(u16 v)
{
    char b[6];
    int i = 5;
    b[5] = 0;
    do {
        b[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    wputs(b + i);
}

/* a module's name, copied out (at most MODNAME_MAX characters, even
   when the module's block was overwritten) */
static void wputname(module FAR *m)
{
    char n[MODNAME_MAX + 1];
    u16 i;
    for (i = 0; i < MODNAME_MAX && m->name[i]; i++)
        n[i] = (m->name[i] >= ' ' && m->name[i] < 0x7F) ? m->name[i] : '?';
    n[i] = 0;
    wputs(n);
}

/* the next module of the list, or 0 when it cannot be read */
#define MOD_HEAD_LEN ((u16)(u32)(void FAR *)&((module FAR *)0)->seg)
static module FAR *mod_ok(module FAR *m)
{
    if (!m || !readable(FP_SEG(m), FP_OFF(m), MOD_HEAD_LEN))
        return 0;
    /* (in 32 bits: a count written over to 4000h made 0 bytes to
       check) */
    if (m->seg_count &&
        ((u32)FP_OFF(m) + MOD_HEAD_LEN + (u32)m->seg_count * sizeof(modseg) > 0x10000UL ||
         !readable(FP_SEG(m), FP_OFF(m) + MOD_HEAD_LEN, m->seg_count * (u16)sizeof(modseg))))
        return 0;
    return m;
}

static void wbase(u16 sel)
{
    u32 b = dpmi_get_base(sel);
    wputs("base ");
    wputhex((u16)(b >> 16));
    wputhex((u16)b);
    wputs(" limit ");
#ifdef KRNL386
    {
        /* the whole limit (Win32s's flat selectors': 4 GB); "32-bit": the
           report's offsets there are the low words of EIP, ESP, EBP */
        u32 l = lsl_32(sel);
        if (l > 0xFFFFUL)
            wputhex((u16)(l >> 16));
        wputhex((u16)l);
        if (seg_32(sel))
            wputs(" 32-bit");
    }
#else
    wputhex(lsl(sel));
#endif
}

void where(u16 sel)
{
    module FAR *m;
    u16 i, n;
    for (m = mod_ok(module_first), n = 0; m && n < 1024; m = mod_ok(m->next), n++)
        for (i = 0; i < m->seg_count; i++)
            if (m->seg[i].sel && (m->seg[i].sel | 7) == (sel | 7)) {
                wputs(" (");
                wputname(m);
                wputs(":");
                wputdec(i + 1);
                wputs(" ");
                wbase(sel);
                wputs(")");
                return;
            }
    for (m = mod_ok(module_first), n = 0; m && n < 1024; m = mod_ok(m->next), n++)
        if ((m->ne_sel | 7) == (sel | 7)) {
            wputs(" (module table of ");
            wputname(m);
            wputs(")");
            return;
        }
    if (sel) {
        wputs(" (");
        wbase(sel);
        wputs(")");
    }
}

static void reg(const char *name, u16 v)
{
    kputs(" ");
    kputs(name);
    kputs("=");
    kputhex(v);
}

static u16 ring[I21_N * 5];

extern u16 __cdecl wd_ticks, wd_limit, wd_pos;
extern u16 __cdecl wd_samples[128];
extern void __far wd_int70(void);
#pragma aux wd_int70 "*"

static void print_int21_ring(u16 pos, u16 n);

/* ---- the report's steps ----
   The report runs on a stack of its own (kentry.asm, fault_exit: never
   the faulting one, which may be the fault), with DS and ES KERNEL's.
   It must not fault; should it fault all the same, kentry.asm comes back
   to fault_report_again on a fresh stack, which notes the step that
   faulted, leaves it out from then on and prints the report again from
   the start. A user's report (Visual C++ 1.52's WPS and OLE2VIEW on w16)
   showed "w16: exc" and Windows gone: the report itself had died. */
#define RS_PRINT        0x0000          /* plain printing: never left out */
#define RS_WHERE        0x0001          /* what a selector is */
#define RS_STACK        0x0002          /* the words at SS:SP */
#define RS_FRAMES       0x0004          /* the BP frames */
#define RS_RING         0x0008          /* the last INT 21h calls */
#define RS_TRACE        0x0010          /* [w16] trace */
#define RS_QUIET        0x0020          /* the interrupt vectors, INT 21h */
#define RS_OEM          0x0040          /* USER's DisableOEMLayer */
#define RS_TEXT         0x0080          /* INT 10h text mode, 50 rows */
#define RS_FILE         0x0100          /* the crash log's DOS calls */

extern u8 __cdecl rpt_active;           /* kentry.asm: a report is running */
static u16 rpt_regs[16];                /* the fault being reported */
static u16 rpt_nest[16];                /* the latest fault in the report */
static u16 rpt_pos;                     /* i21_pos at the fault */
static u16 rpt_step;                    /* the step running */
static u16 rpt_skip;                    /* steps that faulted: left out */
static u16 rpt_done;                    /* steps done once (RS_OEM) */
static u16 rpt_count;                   /* faults in the report */
static u16 rpt_test;                    /* [w16] faultreptest: steps that
                                           fault on purpose, once each */
static u32 rpt_host21;                  /* the host's INT 21h vector */
static u8 fbox_on;                      /* [w16] FaultBox (default 1) */
static u8 rpt_boxing;                   /* the crash log of a fault that
                                           gets the box is being written */
static u32 rpt_irq[16];                 /* the IRQ vectors at the boot */
static u16 lim_words, lim_frames;       /* the pass's stack words, frames */

/* ---- the crash log ----
   The whole report goes to a file as well, after the screen has it:
   [w16] CrashLog (default 1; 0: none) puts it in the Windows directory,
   W16CRASH.TXT. Each report is appended, after a separator line, with
   a header (DOS's date and time, w16's version and build); a file over
   64 KB at the start of a report is emptied first. The log gets every
   line the screen does and what the screen leaves out for room: 64
   stack words, 32 frames, the 64 INT 21h calls of the ring.
   The report is printed twice, the same steps each time: first to the
   screen, then (the log's pass) through kputs_hook into the file. The
   screen goes first: its pass is the one a fault inside the report
   restarts (below what it printed, up to three times), and a file step
   before it would spend those restarts, or hang in DOS, before anything
   was on the screen. A fault in the log's pass never goes back to the
   screen's: it is noted in the log, the step that faulted is left out
   and the log gets the report again (at most three times), then the
   report ends. Every DOS call of the log's is the step RS_FILE (after a
   fault in one the file is left alone); one that fails (the disk full,
   the file read-only, INT 21h refusing) ends the log's writing
   silently. "w16: report written to ..." is printed only when the
   whole log was written. */
static char rpt_path[DOS_PATHMAX];      /* the log; "" with CrashLog=0 */
static const char *rpt_trailer;         /* the log's last line, if any */
static u16 rpt_fh;                      /* its handle while open */
static u8 rpt_fopen;                    /* open */
static u8 rpt_file;                     /* the log's pass is running */
static u8 rpt_logged;                   /* it has run (once only) */
static u8 rpt_fail;                     /* a call failed: no more */
static u8 rpt_written;                  /* the whole log was written */
static u16 rpt_fcount;                  /* faults in the log's pass */
static char rpt_buf[512];               /* the log's output, buffered */
static u16 rpt_bn;

/* the screen's pass: kputs to standard output, the rows counted (the
   BIOS wraps a line at its 80th character) */
static u16 scr_row, scr_col;
static u8 scr_known;

static void __far scr_put(const char FAR *s)
{
    u16 i;
    kputs_out(s);
    for (i = 0; s[i]; i++)
        if (s[i] == '\n')
            scr_row++;
        else if (s[i] == '\r')
            scr_col = 0;
        else if (++scr_col == 80) {
            scr_row++;
            scr_col = 0;
        }
}

static u16 pm_vec_get(u8 n, u16 *off)
{
    regs16 r;
    kmemset(&r, 0, sizeof r);
    r.ax = 0x0204;
    r.bx = n;
    dpmi31(&r);
    *off = r.dx;
    return r.cx;
}

static void pm_vec_set(u8 n, u32 v)
{
    regs16 r;
    kmemset(&r, 0, sizeof r);
    r.ax = 0x0205;
    r.bx = n;
    r.cx = (u16)(v >> 16);
    r.dx = (u16)v;
    dpmi31(&r);
}

static u8 irq_vec(u16 i)
{
    return (u8)(i < 8 ? 0x08 + i : 0x70 + i - 8);
}

/* (called from fault_init: before any driver hooks an interrupt) */
static void rpt_init(void)
{
    u16 i, off, sel;
    for (i = 0; i < 16; i++) {
        sel = pm_vec_get(irq_vec(i), &off);
        rpt_irq[i] = ((u32)sel << 16) | off;
    }
    rpt_host21 = old21;
    rpt_test = GetPrivateProfileInt("w16", "faultreptest", 0, sysini);
    fbox_on = GetPrivateProfileInt("w16", "FaultBox", 1, sysini) != 0;
    /* the crash log's path, made now: nothing of Windows is asked once
       it has faulted */
    rpt_path[0] = 0;
    if (GetPrivateProfileInt("w16", "CrashLog", 1, sysini)) {
        static const char name[] = "W16CRASH.TXT";
        u16 n = GetWindowsDirectory(rpt_path, sizeof rpt_path);
        if (n && n < sizeof rpt_path - sizeof name - 1) {
            if (rpt_path[n - 1] != '\\')
                rpt_path[n++] = '\\';
            kmemcpy(rpt_path + n, name, sizeof name);
        } else
            rpt_path[0] = 0;
    }
}

/* a general protection fault: DS loaded with a selector past the LDT's
   end (DOSBox's processor does not fault on a null selector's use) */
static void gp_now(void);
#pragma aux gp_now = "push ds" "mov ax, 0FFFFh" "mov ds, ax" "pop ds" modify [ax];

/* enter a step: 0 when it is to be left out. [w16] faultreptest=MASK
   (w16's own, for tests: the boot-test case faultrep) makes the steps in
   MASK fault once, on purpose. */
static u16 step(u16 s)
{
    if (rpt_skip & s)
        return 0;
    rpt_step = s;
    if (rpt_test & s) {
        rpt_test &= ~s;
        gp_now();
    }
    return 1;
}

static void step_end(void)
{
    rpt_step = RS_PRINT;
}

/* where(), as a step */
static void wh(u16 sel)
{
    if (step(RS_WHERE))
        where(sel);
    step_end();
}

/* The faulting stack: 16 words from SS:SP, then the chain of BP frames
   (a far frame's BP is odd: Windows' prologue), each with the return
   address it holds, as far as the words can be read. */
static void print_stack(u16 ss, u16 sp, u16 bp)
{
    u16 i, w[6];
    if (step(RS_STACK)) {
        kputs("stack:");
        for (i = 0; i < 16 && (u32)sp + 2 * i < 0xFFFFUL && readable(ss, sp + 2 * i, 2); i++) {
            kputs(" ");
            kputhex(*(u16 __far *)MK_FP(ss, sp + 2 * i));
        }
        if (!i)
            kputs(seg_32(ss) ? " (a 32-bit stack: SP is ESP's low word, not read)" : " (not readable)");
        kputs("\r\n");
        /* (the crash log: more words, 16 a line, "stack+0020:" for the
           words from SP+20h) */
        for (; i >= 16 && i < lim_words && (u32)sp + 2 * i < 0xFFFFUL &&
               readable(ss, sp + 2 * i, 2); i++) {
            if (i % 16 == 0) {
                kputs("stack+");
                kputhex(2 * i);
                kputs(":");
            }
            kputs(" ");
            kputhex(*(u16 __far *)MK_FP(ss, sp + 2 * i));
            if (i % 16 == 15)
                kputs("\r\n");
        }
        if (i > 16 && i % 16)
            kputs("\r\n");
    }
    step_end();
    if (!step(RS_FRAMES)) {
        step_end();
        return;
    }
    for (i = 0; i < lim_frames && bp && readable(ss, bp & ~1, 12); i++) {
        kmemcpy(w, MK_FP(ss, bp & ~1), sizeof w);
        rpt_step = RS_PRINT;
        kputs(" frame ");
        kputhex(bp);
        kputs(" ret ");
        if (bp & 1) {
            kputhex(w[2]);
            kputs(":");
            kputhex(w[1]);
            wh(w[2]);
        } else {
            kputhex(w[1]);
        }
        kputs(" args ");
        kputhex(w[3]);
        kputs(" ");
        kputhex(w[4]);
        kputs(" ");
        kputhex(w[5]);
        kputs("\r\n");
        if ((w[0] & ~1) <= (bp & ~1))
            break;
        bp = w[0];
        if (!step(RS_FRAMES))
            break;
    }
    step_end();
}

/* The interrupts quiet: the hardware interrupts' protected-mode vectors
   as they were before the drivers came (they reach the BIOS again, not
   handlers of a Windows that is going), and INT 21h straight to the host
   (no hook of a program or of KERNEL between the report and DOS) */
static void quiet(void)
{
    u16 i;
    if (step(RS_QUIET)) {
        for (i = 0; i < 16; i++)
            if (rpt_irq[i])
                pm_vec_set(irq_vec(i), rpt_irq[i]);
        if (rpt_host21)
            pm_vec_set(0x21, rpt_host21);
    }
    step_end();
}

/* Back to text mode before the report: USER's DisableOEMLayer, as
   Windows' own KERNEL does before a fatal message (Pietrek, TextMode):
   the cursor off, the mouse, keyboard and system timers disabled (the
   mouse's BIOS packet handler removed: left in place, it pointed into a
   Windows that was gone, and DOS sat in a loop of invalid opcodes once
   the mouse moved), the display driver's Disable (BIOS mode 3). Then
   INT 10h AX=0003h in any case (text_mode). Each once only. */
static void oem_off(void)
{
    module FAR *u;
    u32 p;
    if (!(rpt_done & RS_OEM) && step(RS_OEM)) {
        rpt_done |= RS_OEM;
        u = module_find("USER");
        p = u ? GetProcAddress(u->ne_sel, "#4") : 0;   /* DisableOEMLayer */
        if (p)
            ((void (__far __pascal *)(void))p)();
    }
    step_end();
    /* (once too: a report printed again after a fault in it goes on
       below what the first attempt printed, never over it) */
    if (!(rpt_done & RS_TEXT) && step(RS_TEXT)) {
        rpt_done |= RS_TEXT;
        if (text_mode()) {
            rows50();
            scr_row = scr_col = 0;
            scr_known = 1;
        }
    }
    step_end();
    win_screen = 0;
    /* not set here (a fault before USER's screen was up, or a text mode
       that faulted): the rows as they are, from where the cursor is */
    if (!scr_known) {
        scr_known = 1;
        rows_now();
        scr_row = rm_int10(0x0300, 0, 0) ? (u8)(rmc.edx >> 8) : 0;
    }
}

static void report_body(void);
extern void __far fault_box_go(void);
#pragma aux fault_box_go "_*"
extern void __far fault_wep_go(void);  /* kentry.asm wep_catch */
#pragma aux fault_wep_go "_*"
extern u16 __cdecl box_regs[17];
static void report_lines(void);
static void report_end(void);
static void fault_note(void);
static void log_close(void);
static void log_end(void);
static void __far log_put(const char FAR *s);

/* kentry.asm, fault_exit: a fault; reported on the report's stack */
void __cdecl fault_report(void)
{
    kmemcpy(rpt_regs, fault_regs, sizeof rpt_regs);
    rpt_pos = i21_pos;
    kmemcpy(ring, i21_ring, sizeof ring);
    report_body();
}

/* the last resort: the registers as they are, nothing looked up */
static void raw_line(const char *what, const u16 *f)
{
    kputs(what);
    kputhex(f[0]);
    kputs(" at ");
    kputhex(f[3]);
    kputs(":");
    kputhex(f[2]);
    reg("err", f[1]);
    reg("AX", f[7]);
    reg("BX", f[8]);
    reg("CX", f[9]);
    reg("DX", f[10]);
    reg("SI", f[11]);
    reg("DI", f[12]);
    reg("BP", f[13]);
    reg("FL", f[4]);
    reg("DS", f[14]);
    reg("ES", f[15]);
    reg("SS", f[6]);
    reg("SP", f[5]);
    kputs("\r\n");
}

/* kentry.asm, fault_exit: a fault while a report was running */
void __cdecl fault_report_again(void)
{
    regs16 r;
    kmemcpy(rpt_nest, fault_regs, sizeof rpt_nest);
    rpt_skip |= rpt_step;
    rpt_step = RS_PRINT;
    if (rpt_file && rpt_boxing) {
        /* the crash log of a program's fault: the log as far as it got,
           then the box all the same; for a fault in a DLL's WEP the WEP
           returns, as when its log was written (box_ss:box_sp were never
           set for it, and a later report is no box's: the second KERNEL
           audit, H5) */
        /* (rpt_boxing stays set until they are done: a fault in them
           came back to the branch below, which ended Windows; each
           fault here counts, so that a step that keeps faulting is
           passed over) */
        u16 n = rpt_fcount++;
        if (n < 3)
            log_close();
        if (n < 4)
            log_end();
        rpt_boxing = 0;
        kputs_hook = 0;
        if (box_regs[16] == 2)
            fault_wep_go();
        fault_box_go();
    }
    if (rpt_file) {
        /* in the crash log's pass: the screen has the report already */
        if (++rpt_fcount <= 3 && rpt_fopen && !(rpt_skip & RS_FILE)) {
            kputs_hook = log_put;
            fault_note();
            report_lines();
        }
        if (rpt_fcount <= 6)
            log_close();
        log_end();
        report_end();
    }
    kputs_hook = 0;
    if (++rpt_count <= 3) {
        report_body();
        return;
    }
    if (rpt_count == 4) {
        /* printing itself faults: the raw values once more, then out */
        rpt_skip = 0xFFFF;
        raw_line("w16: exception ", rpt_regs);
        raw_line("w16: and in the report: exception ", rpt_nest);
        kexit_to_dos(0xFF);
    }
    /* not even that: out without a word */
    if (rpt_host21)
        pm_vec_set(0x21, rpt_host21);
    kmemset(&r, 0, sizeof r);
    r.ax = 0x4CFF;
    dos21(&r);
}

/* what went wrong in the report, raw (on a line of its own: the fault
   may have come in the middle of one) */
static void fault_note(void)
{
    kputs("\r\n");
    raw_line("w16: a fault in the fault report: exception ", rpt_nest);
    kputs("w16: the report again, without the step that faulted\r\n");
}

/* The screen's INT 21h calls: as many as the rows left hold, the last
   ROWS_AFTER kept for what follows (the log's line, "back to DOS", DOS's
   prompt); at least 8, or 16 (the ring's old size) without a crash log
   to hold the rest. The log gets all 64. */
#define ROWS_AFTER 5
static u16 ring_count(void)
{
    u16 n = 0, lo = rpt_path[0] ? 8 : 16;
    if (rpt_file)
        return I21_N;
    if (rpt_rows > scr_row + 1 + ROWS_AFTER)
        n = rpt_rows - scr_row - 1 - ROWS_AFTER;
    return n < lo ? lo : n > I21_N ? I21_N : n;
}

static void report_lines(void)
{
    u16 *f = rpt_regs;
    if (rpt_count)
        fault_note();
    kputs("w16: exception ");
    kputhex(f[0]);
    kputs(" at ");
    kputhex(f[3]);
    kputs(":");
    kputhex(f[2]);
    wh(f[3]);
    reg("err", f[1]);
    if (f[1] & 0xFFF8) {
        /* the selector the error code names (its RPL is not in the code):
           its access rights and what it is (QuickTime's movie player:
           MMSYSTEM loading SS with an even global handle) */
        reg("ar", lar_any(f[1] | 7));
        wh(f[1] | 7);
    }
    kputs("\r\n");
    reg("AX", f[7]);
    reg("BX", f[8]);
    reg("CX", f[9]);
    reg("DX", f[10]);
    reg("SI", f[11]);
    reg("DI", f[12]);
    reg("BP", f[13]);
    reg("FL", f[4]);
    kputs("\r\n");
    reg("DS", f[14]);
    wh(f[14]);
    reg("ES", f[15]);
    wh(f[15]);
    reg("SS", f[6]);
    wh(f[6]);
    reg("SP", f[5]);
    kputs("\r\n");
    print_stack(f[6], f[5], f[13]);
    if (step(RS_RING))
        print_int21_ring(rpt_pos, ring_count());
    step_end();
    if (step(RS_TRACE))
        trace_print();
    step_end();
}

/* ---- the crash log's DOS calls ---- */

/* one INT 21h call of the log's, as the step RS_FILE: 1 when it was made
   and succeeded */
static int log_call(regs16 *r)
{
    u16 was = rpt_step;
    int ok = 0;
    if (!rpt_fail && step(RS_FILE))
        ok = !dos21(r);
    rpt_step = was;
    return ok;
}

static void log_flush(void)
{
    regs16 r;
    u16 n = rpt_bn;
    rpt_bn = 0;
    if (!n || !rpt_fopen || rpt_fail)
        return;
    kmemset(&r, 0, sizeof r);
    r.ax = 0x4000;
    r.bx = rpt_fh;
    r.cx = n;
    r.dx = FP_OFF((char FAR *)rpt_buf);
    r.ds = FP_SEG((char FAR *)rpt_buf);
    if (!log_call(&r) || r.ax != n)
        rpt_fail = 1;                   /* (the disk full) */
}

/* kputs_hook in the log's pass */
static void __far log_put(const char FAR *s)
{
    while (*s) {
        if (rpt_bn == sizeof rpt_buf)
            log_flush();
        rpt_buf[rpt_bn++] = *s++;
    }
}

static void log_open(void)
{
    regs16 r;
    kmemset(&r, 0, sizeof r);
    r.ax = 0x3D01;                      /* open for writing */
    r.dx = FP_OFF((char FAR *)rpt_path);
    r.ds = FP_SEG((char FAR *)rpt_path);
    if (log_call(&r)) {
        rpt_fh = r.ax;
        rpt_fopen = 1;
        kmemset(&r, 0, sizeof r);
        r.ax = 0x4202;                  /* to the end: DX:AX its size */
        r.bx = rpt_fh;
        if (!log_call(&r)) {
            rpt_fail = 1;
            return;
        }
        if (r.dx == 0 && r.ax == 0)
            return;
        if (r.dx == 0 || (r.dx == 1 && r.ax == 0)) {
            log_put("\r\n========================================"
                    "=======================================\r\n");
            return;
        }
        /* over 64 KB: emptied (made again) */
        kmemset(&r, 0, sizeof r);
        r.ax = 0x3E00;
        r.bx = rpt_fh;
        rpt_fopen = 0;
        log_call(&r);
    }
    kmemset(&r, 0, sizeof r);
    r.ax = 0x3C00;                      /* made (or emptied) */
    r.dx = FP_OFF((char FAR *)rpt_path);
    r.ds = FP_SEG((char FAR *)rpt_path);
    if (!log_call(&r))
        return;
    rpt_fh = r.ax;
    rpt_fopen = 1;
}

static void log_close(void)
{
    regs16 r;
    log_flush();
    if (!rpt_fopen)
        return;
    rpt_fopen = 0;
    kmemset(&r, 0, sizeof r);
    r.ax = 0x3E00;
    r.bx = rpt_fh;
    if (log_call(&r) && !rpt_fail)
        rpt_written = 1;
}

static void put2(u16 v)
{
    char b[3];
    b[0] = (char)('0' + v / 10 % 10);
    b[1] = (char)('0' + v % 10);
    b[2] = 0;
    kputs(b);
}

/* "w16 crash report, 1992-06-15 10:00:05, w16 0.2 (abc1234), KRNL386" */
static void log_header(void)
{
    regs16 r;
    kputs("w16 crash report, ");
    kmemset(&r, 0, sizeof r);
    r.ax = 0x2A00;                      /* the date: CX year, DH month, DL day */
    if (log_call(&r)) {
        kputdec(r.cx);
        kputs("-");
        put2(r.dx >> 8);
        kputs("-");
        put2(r.dx & 0xFF);
        kmemset(&r, 0, sizeof r);
        r.ax = 0x2C00;                  /* the time: CH:CL:DH */
        if (log_call(&r)) {
            kputs(" ");
            put2(r.cx >> 8);
            kputs(":");
            put2(r.cx & 0xFF);
            kputs(":");
            put2(r.dx >> 8);
        }
    } else
        kputs("(no date)");
    kputs(", w16 " W16_VERSION " (" W16_BUILD "), ");
#ifdef KRNL386
    kputs("KRNL386\r\n");
#else
    kputs("KRNL286\r\n");
#endif
}

/* the log's pass over: back to the screen */
static void log_end(void)
{
    kputs_hook = 0;
    rpt_file = 0;
    kernel_psp(0);
}

/* the crash log's pass (once) */
static void crash_log(void)
{
    if (!rpt_path[0] || rpt_logged)
        return;
    rpt_logged = 1;
    rpt_file = 1;
    lim_words = 64;
    lim_frames = 32;
    kernel_psp(1);
    log_open();
    if (rpt_fopen) {
        kputs_hook = log_put;
        log_header();
        report_lines();
        if (rpt_trailer)
            kputs(rpt_trailer);
        log_close();
    }
    log_end();
}

static void report_end(void)
{
    kputs_hook = 0;
    if (rpt_written) {
        kputs("w16: report written to ");
        kputs(rpt_path);
        kputs("\r\n");
    }
    kexit_to_dos(0xFF);
}

static void report_body(void)
{
    quiet();
    oem_off();
    kputs_hook = scr_put;
    lim_words = 16;
    lim_frames = 12;
    report_lines();
    kputs_hook = 0;
    crash_log();
    report_end();
}

static void print_int21_ring(u16 pos, u16 n)
{
    u16 i, k;
    if (n > I21_N)
        n = I21_N;
    kputs("last INT 21h calls (oldest first):\r\n");
    for (i = n; i--; ) {
        /* (the entry i before the latest; pos is the latest's byte) */
        k = (pos / 10 + I21_N - i) % I21_N * 5;
        if (!ring[k + 4])
            continue;
        reg("AX", ring[k]);
        reg("BX", ring[k + 1]);
        reg("DX", ring[k + 2]);
        kputs(" from ");
        kputhex(ring[k + 4]);
        kputs(":");
        kputhex(ring[k + 3]);
        where(ring[k + 4]);
        kputs("\r\n");
    }
}

/* The boot watchdog: SYSTEM.INI [w16] watchdog=SECONDS (w16's own key;
   0 or none: off). While Windows runs, SECONDS without progress (a boot
   log line, a module loaded) make KERNEL report where the processor has
   been (timer samples) and leave to DOS. */
static u8 inb(u16 port);
#pragma aux inb = "in al, dx" parm [dx] value [al];
static void outb(u16 port, u8 v);
#pragma aux outb = "out dx, al" parm [dx] [al];

/* (the RTC's registers A and B and the protected-mode INT 70h vector
   as they were before the watchdog: wd_stop puts them back, so the RTC
   does not go on interrupting 16 times a second after it; each CMOS
   read-modify-write with interrupts off, as the RTC's index register is
   shared: KERNEL audit, L14) */
static u8 wd_on, wd_rtc_a, wd_rtc_b;
static u16 wd_old_cs, wd_old_ip;

static u16 irq_off(void);
#pragma aux irq_off = "pushf" "cli" "pop ax" value [ax];
static void irq_restore(u16 f);
/* (IF explicitly: in 386 Enhanced mode POPF leaves it alone, 12.14) */
#pragma aux irq_restore = "push ax" "test ah, 2" "jz L1" "sti" "L1:" "popf" parm [ax];

static u8 cmos_get(u8 reg)
{
    u16 f = irq_off();
    u8 v;
    outb(0x70, reg);
    v = inb(0x71);
    irq_restore(f);
    return v;
}

static void cmos_set(u8 reg, u8 v)
{
    u16 f = irq_off();
    outb(0x70, reg);
    outb(0x71, v);
    irq_restore(f);
}

/* the longest stretch without progress since wd_start, in RTC ticks
   (16 a second), and the code segment a timer sample half a second
   before its end was in: printed when Windows ends ([w16] exitmsg), so that a
   test can see how close a busy program came to its hangwatch limit */
static u16 wd_max, wd_max_cs;
static u8 wd_measure;

void wd_start(u16 seconds)
{
    regs16 r;
    u16 f;
    if (!seconds)
        return;
    wd_ticks = 0;
    wd_max = 0;
    wd_measure = 1;
    wd_limit = seconds < 4096 ? seconds * 16 : 0xFFFF;   /* (audit, L14) */
    if (wd_on)
        return;
    r.ax = 0x0204;
    r.bx = 0x70;
    r.ds = r.es = 0;
    if (dpmi31(&r))
        return;
    wd_old_cs = r.cx;
    wd_old_ip = r.dx;
    r.ax = 0x0205;
    r.bx = 0x70;
    r.cx = FP_SEG(wd_int70);
    r.dx = FP_OFF(wd_int70);
    r.ds = r.es = 0;
    if (dpmi31(&r))
        return;
    wd_on = 1;
    /* RTC: 16 periodic interrupts a second (rate 12), enabled; IRQ 8 and
       the cascade unmasked */
    wd_rtc_a = cmos_get(0x0A);
    wd_rtc_b = cmos_get(0x0B);
    cmos_set(0x0A, (u8)((wd_rtc_a & 0xF0) | 0x0C));
    cmos_set(0x0B, (u8)(wd_rtc_b | 0x40));
    cmos_get(0x0C);
    f = irq_off();
    outb(0xA1, (u8)(inb(0xA1) & ~0x01));
    outb(0x21, (u8)(inb(0x21) & ~0x04));
    irq_restore(f);
}

void wd_progress(void)
{
    u16 t = wd_ticks;
    if (t > wd_max) {
        wd_max = t;
        /* half a second before the end: inside the stretch, not in the
           KERNEL code that ends it */
        wd_max_cs = wd_samples[((wd_pos - 32) & 255) / 2 + 1];
    }
    wd_ticks = 0;
}

/* [w16] exitmsg with a watchdog on: the longest stretch without progress
   (for hangwatch: without a task switch or a pass of the idle loop) */
void wd_summary(void)
{
    if (!wd_measure || !wd_on)
        return;
    kputs("w16: longest stretch without progress ");
    kputdec(wd_max / 16);
    kputs(".");
    kputdec((u16)((wd_max % 16) * 10 / 16));
    /* (a sample taken in real mode, in DOS or the BIOS, is a paragraph,
       not a selector: no module) */
    kputs(" s; half a second before its end CS=");
    kputhex(wd_max_cs);
    where(wd_max_cs);
    kputs("\r\n");
}

void wd_stop(void)
{
    regs16 r;
    wd_limit = 0;
    wd_measure = 0;
    if (!wd_on)
        return;
    wd_on = 0;
    cmos_set(0x0B, (u8)((cmos_get(0x0B) & ~0x40) | (wd_rtc_b & 0x40)));
    cmos_set(0x0A, (u8)((cmos_get(0x0A) & 0xF0) | (wd_rtc_a & 0x0F)));
    cmos_get(0x0C);
    r.ax = 0x0205;
    r.bx = 0x70;
    r.cx = wd_old_cs;
    r.dx = wd_old_ip;
    r.ds = r.es = 0;
    dpmi31(&r);
}

void __cdecl wd_report(void)
{
    static u16 s[128];
    u16 i, j, pos = wd_pos, ipos = i21_pos;
    kmemcpy(ring, i21_ring, sizeof ring);
    kmemcpy(s, wd_samples, sizeof s);
    text_mode();
    kputs("w16: no boot progress; timer samples (CS:IP, most recent last):\r\n");
    for (i = 0; i < 64; i++) {
        j = ((pos + 4 + i * 4) & 255) / 2;
        if (!s[j + 1])
            continue;
        kputhex(s[j + 1]);
        kputs(":");
        kputhex(s[j]);
        where(s[j + 1]);
        kputs("\r\n");
    }
    print_int21_ring(ipos, 16);
    trace_print();
    kexit_to_dos(0xFE);
}

/* K327 (kentry.asm): note the first parameter errors on standard output,
   with the caller's frame (SS:BP, BP even) and its first words above, the
   API's arguments when the caller is a validation layer's entry, each
   that names a selector with its base and limit */
static u16 get_ss(void);
#pragma aux get_ss = "mov ax, ss" value [ax] modify exact [ax];

void __cdecl k327_note(u16 err, u16 ip, u16 cs, u16 bp)
{
    static u16 count;
    u16 i, w;
    if (++count > 8)
        return;
    kdbg("w16: parameter error ");
    kdbghex(err);
    kdbg(" at ");
    kdbghex(cs);
    kdbg(":");
    kdbghex(ip);
    where_dbg = 1;
    where(cs);
    kdbg("\r\n  frame ");
    kdbghex(bp);
    bp &= ~1u;
    for (i = 0; i < 12 && (u32)bp + 2 * i + 1 <= lim16(get_ss()); i++) {
        w = *(const u16 FAR *)MK_FP(get_ss(), bp + 2 * i);
        kdbg(" ");
        kdbghex(w);
    }
    kdbg("\r\n");
    for (i = 2; i < 12 && (u32)bp + 2 * i + 1 <= lim16(get_ss()); i++) {
        w = *(const u16 FAR *)MK_FP(get_ss(), bp + 2 * i);
        if ((w & 4) && seg_ok(w)) {
            u32 h = GlobalHandle(w);
            kdbg("  ");
            kdbghex(w);
            where(w);
            if ((u16)h) {
                kdbg(" handle ");
                kdbghex((u16)h);
                kdbg(" size ");
                kdbghex((u16)(GlobalSize((u16)h) >> 16));
                kdbghex((u16)GlobalSize((u16)h));
            }
            kdbg("\r\n");
        }
    }
    where_dbg = 0;
}

/* INT 21h AH=4Ch with no current task (kentry.asm): the KERNEL process
   itself ends. While booting Windows, say from where (the stack holds
   AX, DS, then the INT's IRET frame: IP, CS, FLAGS). */
void __cdecl dos_exit_note(u16 FAR *sp)
{
    if (!winboot_active)
        return;
    kputs("w16: INT 21h AH=4Ch with no task, from ");
    kputhex(sp[3]);
    kputs(":");
    kputhex(sp[2]);
    where(sp[3]);
    kputs(" AX=");
    kputhex(sp[0]);
    kputs("\r\n");
    trace_print();
}

/* [w16] int21log=1 (kentry.asm i21_logcall): one debuglog line per INT 21h
   call that goes on to DOS: the calling task's module, CS:IP, the
   registers before (AX BX CX DX SI DI DS ES) and after (AX BX CX DX, C
   for the carry), and the path of the calls that take one. A debugging
   aid: what a program asks of DOS. */
extern u16 __cdecl i21_log;
u16 KAPI_ES IsBadReadPtr(void FAR *p, u16 n);
void dos_psp_note(u16 *real, u16 *task);         /* task.c */
void dos_psp_restore(u16 seg);

static void i21_hex(char *b, u16 *n, u16 v)
{
    static const char hex[] = "0123456789ABCDEF";
    u16 i;
    for (i = 0; i < 4; i++)
        b[(*n)++] = hex[(v >> (12 - 4 * i)) & 15];
}

void __cdecl __far i21_note(u16 FAR *in, u16 FAR *out)
{
    static const u8 path_calls[] = { 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x41,
                                     0x43, 0x4B, 0x4E, 0x56, 0x5A, 0x5B,
                                     0x6C };
    char b[200];
    u16 n = 0, i, k, real, task;
    u16 ah = in[0] >> 8;
    const char FAR *s = 0;
    module FAR *m;
    if (!i21_log)
        return;
    /* in: AX BX CX DX SI DI DS ES, then the saved BP and the caller's
       IRET frame (IP CS FLAGS); out: AX BX CX DX SI DI DS ES FLAGS */
    m = cur_task ? module_of(*(u16 FAR *)MK_FP(cur_task, 0x1E)) : 0;
    for (i = 0; m && m->name[i] && i < 8; i++)
        b[n++] = m->name[i];
    b[n++] = ' ';
    i21_hex(b, &n, in[10]);
    b[n++] = ':';
    i21_hex(b, &n, in[9]);
    for (k = 0; k < 8; k++) {
        b[n++] = ' ';
        i21_hex(b, &n, in[k]);
    }
    b[n++] = ' ';
    b[n++] = '>';
    for (k = 0; k < 4; k++) {
        b[n++] = ' ';
        i21_hex(b, &n, out[k]);
    }
    b[n++] = (out[8] & 1) ? 'C' : ' ';
    dos_psp_note(&real, &task);
    {
        b[n++] = ' ';
        b[n++] = 'P';
        i21_hex(b, &n, real);
        if (real != task) {
            b[n++] = '!';
            i21_hex(b, &n, task);
        }
    }
    for (i = 0; i < sizeof path_calls; i++)
        if (ah == path_calls[i])
            s = (const char FAR *)MK_FP(in[6], ah == 0x6C ? in[4] : in[3]);
    if (s && !IsBadReadPtr((void FAR *)s, 1)) {
        b[n++] = ' ';
        b[n++] = '"';
        for (i = 0; i < 80 && !IsBadReadPtr((void FAR *)(s + i), 1) && s[i]; i++)
            b[n++] = s[i];
        b[n++] = '"';
    }
    b[n++] = '\r';
    b[n++] = '\n';
    b[n] = 0;
    kdbg_file(b);
    dos_psp_restore(real);
}

/* ---- a program's fault: Windows 3.1's Application Error box ----
   Observed on 3.1 (probe TK85, tests/apps/tk85.c, boot-test case
   faultbox: KRNL286, KRNL386 in Standard and 386 Enhanced mode; the
   screens pixel for pixel the same under both kernels). A fault in a
   program, in a DLL it calls (TK85D.DLL, a DLL's initialisation), in
   USER (LB_ADDSTRING with a freed selector: a Not Present Fault in
   USER.EXE), in a callback USER calls (EnumWindows, a TIMERPROC, a window
   procedure in another task's SendMessage, which returns 0 to it): the
   box SysErrorBox("NAME caused KIND in\nmodule FILE at SSSS:OOOO.\n\n",
   "Application Error", 0, Close (default), 0), NAME the task's module
   name, FILE the faulting module's file name, SSSS its logical segment
   number, KIND "a General Protection Fault", "an Illegal Instruction",
   "a Stack Fault", "a Not Present Fault"; no other button. Once it is
   closed the task ends with exit code FFh (TOOLHELP: NFY_STARTTASK, then
   NFY_EXITTASK FFh, NFY_DELMODULE; no NFY_RIP), its windows destroyed,
   the other tasks going on. In 386 Enhanced mode a general protection
   fault (and a read from memory freed with DPMI 0502h) first gets
   SysErrorBox("An error has occurred in your application.\nIf you choose
   Ignore, ...\nIf you choose Close, your application will terminate.",
   NAME, Close (default), 0, Ignore); Close then gives the Application
   Error box, Ignore goes on past the faulting instruction. A divide by
   zero (no INT 0 handler of the program's) gets SysErrorBox("Divide By
   Zero or Overflow Error", "System Error", 0, OK (default), 0) and the
   task ends with exit code 0. INT 3 does nothing visible. A fault in a
   DLL's WEP and the bad pointers KERNEL (hmemcpy) and GDI (Polyline,
   LogParamError 7007h) validate show no box at all.
   w16 differs where 3.1 shows a box for its KERNEL's own fault (3.1:
   "... in module KRNL386.EXE"): w16's KERNEL reports its own faults and
   ends Windows (its faults are w16's bugs). [w16] FaultBox=0: every
   fault reported, Windows ended, as before. */
u16 __cdecl box_regs[17];       /* the fault, [16]: 1 Ignore can resume,
                                   2 a WEP's fault */
u16 __cdecl box_ss, box_sp;     /* the stack the box runs on */
u16 wep_task;           /* loader.c: a WEP runs in this task (FFFFh: none) */
extern u16 __cdecl wep_ss;                              /* kentry.asm */

u32 task_int0(void);                                    /* task.c */
u16 task_box_stack(u16 t, u16 *ss, u16 *sp);

static u16 kds(void);
#pragma aux kds = "mov ax, ds" value [ax] modify exact [ax];

/* the module and logical segment number of code selector cs */
static module FAR *mod_of_cs(u16 cs, u16 *segno)
{
    module FAR *m;
    u16 i, n;
    for (m = mod_ok(module_first), n = 0; m && n < 1024; m = mod_ok(m->next), n++)
        for (i = 0; i < m->seg_count; i++)
            if (m->seg[i].sel && (m->seg[i].sel | 7) == (cs | 7)) {
                *segno = i + 1;
                return m;
            }
    return 0;
}

/* WIN.INI [KERNEL] GPCONTINUE (winboot.c; default 1): bit 0 the Ignore
   question at all, bit 2 for a fault in KERNEL's code, bit 3 in USER's;
   none while DRWATSON is loaded (it handles the fault). After the
   Windows 3.1 KRNL386's behaviour as described for it (KERNEL specs,
   2026-12); UNVERIFIED beyond GPCONTINUE=0 and Dr. Watson
   (tests/faultbox.sh) */
u16 gp_continue = 1;
u32 KAPI GetModuleHandle(const char FAR *name);

#ifdef KRNL386
static int gp_ignore_ok(u16 cs)
{
    u16 seg;
    module FAR *m;
    static const char dw[] = "DRWATSON";
    if (!(gp_continue & 1))
        return 0;
    if ((u16)GetModuleHandle((const char FAR *)dw))
        return 0;                       /* (AX: DX is KERNEL's always) */
    m = mod_of_cs(cs, &seg);
    if (m && !kstricmp(m->name, "KERNEL"))
        return (gp_continue & 4) != 0;
    if (m && !kstricmp(m->name, "USER"))
        return (gp_continue & 8) != 0;
    return 1;
}
#endif

/* set > 0: mark t (0: it was not marked), < 0: unmark; 0: ask. In the
   task's own record (task.c): a table of 8 tasks let a ninth's second
   fault open another box over its first */
int task_box_busy(u16 t, int set);
#define box_busy task_box_busy

/* a writable, present data segment that is not expand-down, with room
   for the box below sp */
static int stack_ok(u16 ss, u16 sp)
{
    u16 ar = lar_any(ss);
    if (!ss || !seg_ok(ss) || (ar & 0x0800) || !(ar & 0x0200) || (ar & 0x0400) ||
        seg_32(ss))
        return 0;
    return sp >= 0x600 && (u32)sp <= (u32)lim16(ss) + 1;
}

static u32 user_proc(u16 ord)
{
    module FAR *u = module_find("USER");
    u16 sel, off;
    int is_const;
    if (!u || !module_entry(u, ord, &sel, &off, &is_const) || is_const || !sel)
        return 0;
    return ((u32)sel << 16) | off;
}

/* kentry.asm, fault_exit, exception 0: the task's own INT 0 handler to
   pass the divide error to (as the processor would through INT 0), or 0 */
u32 __cdecl __far fault_int0(void)
{
    if (fault_regs[0] || !fbox_on || !winboot_active || seg_32(fault_regs[6]))
        return 0;
    return task_int0();
}

static int is_kernel(module FAR *m)
{
    static const char k[] = "KERNEL";
    u16 i;
    for (i = 0; k[i]; i++)
        if (m->name[i] != k[i])
            return 0;
    return !m->name[i];
}

/* kentry.asm, fault_exit: 1 when the fault gets the box (box_regs,
   box_ss and box_sp set), 0 when it is reported and ends Windows */
u16 KAPI_ES GetNumTasks(void);                          /* task.c */
#define TASK_QUEUE(t) (*(u16 FAR *)MK_FP(t, 0x20))

u16 __cdecl __far fault_box_prep(void)
{
    u16 *f = fault_regs, t = cur_task, n;
    module FAR *m;
    if (!fbox_on || !winboot_active)
        return 0;
    switch (f[0]) {
    case 0x00: case 0x06: case 0x0B: case 0x0C: case 0x0D: case 0x0E:
        break;
    default:
        return 0;
    }
    m = mod_of_cs(f[3], &n);
    if (m && is_kernel(m))
        return 0;               /* KERNEL's own */
    if (wep_task && wep_ss && wep_task == (t ? t : 0xFFFF)) {
        kmemcpy(box_regs, f, 32);
        box_regs[16] = 2;       /* a DLL's WEP: it returns 0 (3.1: no box) */
        rpt_boxing = 1;
        return 1;
    }
    /* A program without a message queue yet (before InitApp) gets no box
       on 3.1: it ends, and Windows goes on (tests/apps/pf.asm; GitHub
       issue 13). fault_box sees to it. With no other task Windows would
       end with it, without a word: reported instead. */
    if (!t || (!TASK_QUEUE(t) && GetNumTasks() < 2))
        return 0;
    if ((f[6] | 7) == (kds() | 7))
        return 0;               /* on KERNEL's stacks: its exit path */
    if (!user_proc(320) || box_busy(t, 0))
        return 0;               /* a fault while its box is up */
    kmemcpy(box_regs, f, 32);
    box_regs[16] = 0;
    if (f[0] != 0x0C && stack_ok(f[6], f[5])) {
        box_ss = f[6];
        box_sp = (f[5] - 32) & ~1u;     /* below the faulting frames */
        box_regs[16] = 1;
    } else if (!task_box_stack(t, &box_ss, &box_sp))
        return 0;
    box_busy(t, 1);
    rpt_boxing = 1;
    return 1;
}

/* kentry.asm: the crash log of a fault that gets the box, on the
   report's stack (a fault in it: fault_report_again, then the box) */
void __cdecl __far fault_box_log(void)
{
    kmemcpy(rpt_regs, box_regs, sizeof rpt_regs);
    rpt_pos = i21_pos;
    kmemcpy(ring, i21_ring, sizeof ring);
    rpt_skip = rpt_count = rpt_fcount = 0;
    rpt_logged = rpt_written = rpt_fail = 0;
    rpt_step = RS_PRINT;
    rpt_trailer = box_regs[16] != 2 && !TASK_QUEUE(cur_task) ?
                                      "w16: the program ends, without a box: it had no message queue yet"
                                      " ([w16] FaultBox=1)\r\n" :
                  box_regs[16] == 2 ? "w16: a fault in a DLL's WEP: the WEP returns"
                                      " ([w16] FaultBox=1)\r\n" :
                  box_regs[0] ? "w16: the program ends after Windows' Application Error box"
                                " ([w16] FaultBox=1)\r\n"
                              : "w16: the program ends after Windows' divide error box"
                                " ([w16] FaultBox=1)\r\n";
    crash_log();
    rpt_trailer = 0;
    rpt_boxing = 0;
}

#ifdef KRNL386
/* ---- the length of the instruction at cs:ip (Ignore steps over it):
   16-bit code, the 8086-80386 integer instructions; 0 when unknown;
   KRNL386 only: Ignore is 386 Enhanced mode's) ---- */
static u8 code_at(u16 cs, u16 ip, int *ok)
{
    if (!*ok || !readable(cs, ip, 1)) {
        *ok = 0;
        return 0;
    }
    return *(const u8 FAR *)MK_FP(cs, ip);
}

/* the bytes a ModR/M byte and what follows it take (16- or 32-bit
   addressing) */
static u16 modrm_len(u16 cs, u16 ip, int a32, int *ok)
{
    u8 m = code_at(cs, ip, ok), mod = m >> 6, rm = m & 7;
    u16 n = 1;
    if (mod == 3)
        return 1;
    if (!a32) {
        if (mod == 1)
            return 2;
        if (mod == 2 || (mod == 0 && rm == 6))
            return 3;
        return 1;
    }
    if (rm == 4) {                      /* SIB */
        u8 sib = code_at(cs, ip + 1, ok);
        n++;
        if (mod == 0 && (sib & 7) == 5)
            n += 4;
    }
    if (mod == 1)
        n += 1;
    else if (mod == 2 || (mod == 0 && rm == 5))
        n += 4;
    return n;
}

/* one-byte opcodes: 0 the opcode alone, 1 ModR/M, 2 imm8, 3 imm16/32,
   4 ModR/M + imm8, 5 ModR/M + imm16/32, 6 special, 9 none */
static const char op1[] =
    /*0*/ "1111236611112369"
    /*1*/ "1111236611112300"
    /*2*/ "1111230011112300"
    /*3*/ "1111230011112300"
    /*4*/ "0000000000000000"
    /*5*/ "0000000000000000"
    /*6*/ "0011000035240000"
    /*7*/ "2222222222222222"
    /*8*/ "4544111111111111"
    /*9*/ "0000000000600000"
    /*A*/ "6666000023000000"
    /*B*/ "2222222233333333"
    /*C*/ "4460114560600200"
    /*D*/ "1111220011111111"
    /*E*/ "2222222266620000"
    /*F*/ "0090006600000011";

/* the instruction after one of len bytes at ip: inside the segment (one
   ending at FFFFh has none: IP went round to 0) */
static int resume_ok(u16 cs, u16 ip, u16 len)
{
    return (u32)ip + len < 0x10000UL && (u32)ip + len <= (u32)lim16(cs);
}

static u16 insn_len(u16 cs, u16 ip)
{
    u16 n = 0, len;
    int ok = 1, o32 = 0, a32 = 0;
    u8 op;
    for (;;) {
        op = code_at(cs, ip + n, &ok);
        if (!ok || n > 14)
            return 0;
        if (op == 0x26 || op == 0x2E || op == 0x36 || op == 0x3E || op == 0x64 ||
            op == 0x65 || op == 0xF0 || op == 0xF2 || op == 0xF3)
            n++;
        else if (op == 0x66)
            o32 = 1, n++;
        else if (op == 0x67)
            a32 = 1, n++;
        else
            break;
    }
    n++;
    if (op == 0x0F) {                   /* two-byte opcodes */
        op = code_at(cs, ip + n, &ok);
        n++;
        if (op >= 0x80 && op <= 0x8F)                   /* Jcc near */
            len = n + (o32 ? 4 : 2);
        else if ((op >= 0xA0 && op <= 0xA2) || (op >= 0xA8 && op <= 0xAA) ||
                 op == 0x06 || op == 0x08 || op == 0x09 || (op >= 0xC8 && op <= 0xCF))
            len = n;            /* PUSH/POP FS, GS; CPUID; CLTS; INVD; BSWAP */
        else if (op == 0xA4 || op == 0xAC || op == 0xBA)
            len = n + modrm_len(cs, ip + n, a32, &ok) + 1;      /* + imm8 */
        else if (op == 0x0B || op == 0xFF)
            return 0;                                   /* no instruction */
        else
            len = n + modrm_len(cs, ip + n, a32, &ok);
        return ok && resume_ok(cs, ip, len) ? len : 0;
    }
    switch (op1[op]) {
    case '0': len = n; break;
    case '1': len = n + modrm_len(cs, ip + n, a32, &ok); break;
    case '2': len = n + 1; break;
    case '3': len = n + (o32 ? 4 : 2); break;
    case '4': len = n + modrm_len(cs, ip + n, a32, &ok) + 1; break;
    case '5': len = n + modrm_len(cs, ip + n, a32, &ok) + (o32 ? 4 : 2); break;
    case '6':
        switch (op) {
        case 0x9A: case 0xEA: len = n + (o32 ? 6 : 4); break;   /* far */
        case 0xA0: case 0xA1: case 0xA2: case 0xA3: len = n + (a32 ? 4 : 2); break;
        case 0xC2: case 0xCA: len = n + 2; break;               /* RET n */
        case 0xC8: len = n + 3; break;                          /* ENTER */
        case 0xE8: case 0xE9: len = n + (o32 ? 4 : 2); break;
        case 0xF6: case 0xF7:                                   /* TEST imm */
            len = n + modrm_len(cs, ip + n, a32, &ok);
            if (!(code_at(cs, ip + n, &ok) & 0x30))
                len += op == 0xF6 ? 1 : (o32 ? 4 : 2);
            break;
        default: len = n; break;
        }
        break;
    default:
        return 0;
    }
    /* (not one that runs past the segment's 64K: Ignore went on at its
       start) */
    return ok && resume_ok(cs, ip, len) ? len : 0;
}

#endif

/* the task's module name (TDB F2h, 8 bytes) */
static void task_name(char *b)
{
    u16 i;
    for (i = 0; i < 8; i++) {
        char c = *(const char FAR *)MK_FP(cur_task, 0xF2 + i);
        if (!c)
            break;
        b[i] = c;
    }
    b[i] = 0;
}

static char *cat(char *d, const char FAR *s)
{
    while (*s)
        *d++ = *s++;
    *d = 0;
    return d;
}

static char *cathex(char *d, u16 v)
{
    u16 i;
    for (i = 0; i < 4; i++)
        *d++ = "0123456789ABCDEF"[(v >> (12 - 4 * i)) & 15];
    *d = 0;
    return d;
}

typedef u16 (__far __pascal *seb_fn)(const char FAR *msg, const char FAR *title,
                                     u16 b1, u16 b2, u16 b3);

/* kentry.asm, on the faulting task's stack (r: the fault as box_regs
   had it): the box; returns 0 (the task ends, code FFh), 1 (Ignore:
   r[2] the next instruction) or 2 (the task ends, code 0) */
u16 __cdecl __far fault_box(u16 FAR *r)
{
    seb_fn seb = (seb_fn)user_proc(320);
    char text[160], name[9], *p;
    const char FAR *file;
    module FAR *m;
    u16 seg = 0, res = 0, i;
    if (!TASK_QUEUE(cur_task))
        goto out;                       /* (fault_box_prep: no box) */
    task_name(name);
    if (!r[0]) {
        seb("Divide By Zero or Overflow Error", "System Error", 0, 0x8001, 0);
        res = 2;
        goto out;
    }
#ifdef KRNL386
    if ((r[0] == 0x0D || r[0] == 0x0E) && k386_enhanced && gp_ignore_ok(r[3]) &&
        seb("An error has occurred in your application.\n"
            "If you choose Ignore, you should save your work in a new file.\n"
            "If you choose Close, your application will terminate.",
            name, 0x8008, 0, 7) == 3 && (r[16] & 1)) {
        u16 len = insn_len(r[3], r[2]);
        if (len) {
            r[2] += len;
            /* DS and ES as gp_handler leaves them: one freed while the
               box was up (other tasks run) is 0, not loaded by KERNEL
               on the way back (a fault in KERNEL) */
            if (r[14] && !seg_ok(r[14]))
                r[14] = 0;
            if (r[15] && !seg_ok(r[15]))
                r[15] = 0;
            res = 1;
            goto out;
        }
    }
#endif
    p = cat(text, name);
    p = cat(p, r[0] == 0x06 ? " caused an Illegal Instruction in\nmodule " :
               r[0] == 0x0C ? " caused a Stack Fault in\nmodule " :
               r[0] == 0x0B ? " caused a Not Present Fault in\nmodule " :
               r[0] == 0x0E ? " caused a Page Fault in\nmodule " :
                              " caused a General Protection Fault in\nmodule ");
    m = mod_of_cs(r[3], &seg);
    if (m) {
        file = m->path;
        for (i = 0; m->path[i]; i++)
            if (m->path[i] == '\\' || m->path[i] == ':')
                file = m->path + i + 1;
        if (!*file) {
            p = cat(p, m->name);
            file = (m->flags & 0x8000) ? ".DLL" : ".EXE";
        }
        p = cat(p, file);
    } else {
        p = cat(p, "<unknown>");
        seg = r[3];
    }
    p = cat(p, " at ");
    p = cathex(p, seg);
    p = cat(p, ":");
    p = cathex(p, r[2]);
    /* (and an empty third line: 3.1's box puts two lines from its
       second line cell, three from its first, TK85 cases 4-9; its fault
       text starts in the first) */
    cat(p, ".\n\n");
    seb(text, "Application Error", 0, 0x8008, 0);
out:
    box_busy(cur_task, -1);
    return res;
}
