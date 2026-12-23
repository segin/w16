/**
 * @file ifsprobe.c
 * @brief IFSPROBE.EXE: what the driver behind IFS$HLP$ (IFSHLP.SYS) does
 *        (tests/dossys.sh, boot case ifshlp): its handshake, each function
 *        of its far entry, and which interrupts reach an attached handler,
 *        with which registers and what on the stack. All to COM1;
 *        addresses are named by whose they are (H the driver's segment,
 *        P the program's) and never printed, so that two drivers' logs
 *        compare. (OpenWatcom 16-bit DOS, small model; ifsasm.asm)
 */
#include <conio.h>
#include <dos.h>
#include <i86.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;

/** the registers as ifsasm.asm keeps them */
enum { AX, BX, CX, DX, SI, DI, BP, DS, ES, FL, SPX, SSX, STK };

u16 _cdecl g_in[12], _cdecl g_out[12], _cdecl g_hit, _cdecl h_mode, _cdecl h_ax, _cdecl h_fl, _cdecl h_rec[40];
u32 _cdecl h_next, _cdecl g_api;
u8 far * _cdecl h_sda;
u16 _cdecl h_ext;              /* an extended error the handler sets in DOS's data */
u16 far * _cdecl g_seq, _cdecl h_seq;   /* CHAINSEE.SYS's running number, and it at the handler */
extern void doint(int vec);
extern void api(int words);
extern void far handler(void);
extern void _cdecl int_back(void);

static u16 hseg, mycs, myds;
static u16 cbhits;
/** @brief A second table's callback. */
static void _loadds far cb(void) { cbhits++; }

static u8 far *shared, far *indos, far *cds;
static const char *part = "1";

/** @brief Log a line's part: to COM1, polled, as the file system is what is
 *         being watched. @param f printf's */
static void out(const char *f, ...)
{
    static char b[300];
    char *p;
    va_list a;
    va_start(a, f); vsprintf(b, f, a); va_end(a);
    for (p = b; *p; p++) { while (!(inp(0x3FD) & 0x20)) ; outp(0x3F8, *p); }
}

/** the address the redirector marks its drives and files with (MS-DOS 4's
 *  IFS fields: CDS+52h, SFT+37h), from the shared block */
#define MARK (*(u32 far *)(shared + 0x1C8))

/** @brief A word that may be a segment, by whose it is. @param v it @return a name */
static const char *who(u16 v)
{
    static char b[4][8]; static int k;
    k = (k + 1) & 3;
    if (v == hseg) return "H";
    if (v == mycs) return "Pc";
    if (v == myds) return "Pd";
    sprintf(b[k], "%04x", v);
    return b[k];
}

/** @brief One call of the far entry. @param n words @param f the function
 *  @param a @param b its arguments @return AX */
static u16 call(int n, u16 f, u16 a, u16 b, u16 c)
{
    g_in[0] = f; g_in[1] = a; g_in[2] = b; g_in[3] = c;
    api(n);
    return g_out[AX];
}

/** @brief Log a function's answer. @param f the function */
static void apilog(int n, u16 f, u16 a, u16 b, u16 c)
{
    call(n, f, a, b, c);
    out("api %u(%s): ax %04x dx %s\n", f, n > 1 ? "..." : "", f == 0 ? 0 : g_out[AX], who(g_out[DX]));
}

/** @brief Attach the handler, or detach it. @param on which @return AX */
static u16 attach(int on)
{
    return on ? call(3, 1, FP_OFF(handler), FP_SEG(handler), 0) : call(1, 2, 0, 0, 0);
}

/** @brief Registers for the next interrupt. */
static void set(u16 ax, u16 bx, u16 cx, u16 dx)
{
    g_in[AX] = ax; g_in[BX] = bx; g_in[CX] = cx; g_in[DX] = dx;
    g_in[SI] = 0x5151; g_in[DI] = 0xD1D1; g_in[BP] = 0xB9B9; g_in[DS] = myds; g_in[ES] = myds;
}

/** @brief The handler's entry, as logged: what differs from the caller's
 *         registers, and the stack up to the interrupt's frame. */
static void entrylog(void)
{
    static const char *nm[] = { "ax", "bx", "cx", "dx", "si", "di", "bp", "ds", "es" };
    int i;
    for (i = 0; i < 9; i++)
        if (h_rec[i] != g_in[i]) out(" %s %s", nm[i], who(h_rec[i]));
    out(" ss %s if%d |", h_rec[SSX] == h_rec[DS] ? "same" : who(h_rec[SSX]), (h_rec[FL] >> 9) & 1);
    for (i = 0; i < 24; i++) {
        u16 v = h_rec[STK + i];
        if (v == FP_OFF(int_back) && h_rec[STK + i + 1] == mycs) { out(" FRAME"); break; }
        if (i + 1 < 24 && h_rec[STK + i + 1] == hseg) out(" off");
        else out(" %s", who(v));
    }
    out("\n");
}

/** @brief One interrupt, and whether the handler got it.
 *  @param name what is asked @param vec the vector */
static int one(const char *name, int vec)
{
    u16 was;
    g_hit = 0; h_mode = 0;
    out("%s:", name);
    was = g_seq[4];
    doint(vec);
    if (!g_hit) {
        out(" not");
        if (vec == 0x21) {
            if (g_out[FL] & 1) out(", error %u", g_out[AX]);
            if (g_seq[4] != was) out(", 2f passed on %u, last %04x", g_seq[4] - was, g_seq[6]);
        }
        out("\n");
        return 0;
    }
    if (h_rec[SSX] != myds) *indos = 0;     /* (left from within DOS) */
    entrylog();
    return 1;
}

static char p_local[] = "C:\\NOSUCH\\X.TXT", p_unc[] = "\\\\SRV\\SH\\X.TXT", p_z[] = "Z:\\X.TXT",
            p_rel[] = "X.TXT", p_dev[] = "NUL", p_lpt[] = "LPT1", p_lpt3[] = "LPT3", p_empty[] = "", p_a[]="A:X", p_usl[]="//SRV/SH/X",
            p_com[] = "COM1";
static const char *paths[] = { p_local, p_unc, p_z, p_rel, p_dev, p_lpt, p_lpt3, p_empty, p_usl, p_com };

/** @brief Which INT 21h functions reach the handler, by path, handle and drive. */
static void int21(int hfile)
{
    static const u8 skip[] = { 0x00, 0x01, 0x07, 0x08, 0x06, 0x0A, 0x0C, 0x31, 0x4C, 0x02, 0x05, 0x09, 0x03, 0x04, 0x25, 0x26,
                               0x1A, 0x2B, 0x2D, 0x50, 0x55, 0x53, 0x5D };
    static const u16 bxs[] = { 0, 1, 2, 3, 4, 5, 19, 20, 99, 0xFFFF };
    static const u16 dls[] = { 0, 3, 4, 26, 27, 255 };
    char nm[60];
    u16 ah, i, al;
    static char pcopy[80];
    static u8 fcb[44], esc[300];
    for (ah = 0; ah < 0x70; ah++) {
        int any = 0;
        if (memchr(skip, ah, sizeof(skip)) || ah == 0x4B) continue;
        if (ah == 0x69 || ah == 0x44 || ah == 0x57 || ah == 0x5E || ah == 0x5F || ah == 0x33 || ah == 0x37) continue;
        if ((ah >= 0x0F && ah <= 0x17) || (ah >= 0x21 && ah <= 0x24) || ah == 0x27 || ah == 0x28 || ah == 0x29) {
            /* FCB calls: each drive byte (not those that need an open one:
               DOS itself hangs with a made-up FCB) */
            if (ah == 0x10 || ah == 0x12 || (ah >= 0x14 && ah <= 0x15) || ah == 0x21 || ah == 0x22 || ah == 0x24 || ah == 0x27
                || ah == 0x28) continue;
            for (i = 0; i < 4; i++) {
                memset(fcb, 0, sizeof(fcb)); memcpy(fcb + 1, "NOSUCH  TXT", 11);
                fcb[0] = i == 0 ? 0 : i == 1 ? 3 : i == 2 ? 26 : 1;
                if (i == 3) continue;
                set(ah << 8, 0, 1, (u16)fcb);
                sprintf(nm, "21/%02x fcb drive %u", ah, fcb[0]);
                one(nm, 0x21);
            }
            continue;
        }
        if (ah == 0x3E && hfile < 0) continue;
        for (i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
            if (ah != 0x39 && ah != 0x3A && ah != 0x3B && ah != 0x3C && ah != 0x3D && ah != 0x41 && ah != 0x43
                && ah != 0x4E && ah != 0x56 && ah != 0x5B && ah != 0x5A && ah != 0x60 && ah != 0x6C) break;
            if ((ah == 0x3C || ah == 0x5B || ah == 0x5A || ah == 0x6C || ah == 0x39) && (i == 3 || i == 7)) continue;
            strcpy(pcopy, paths[i]);
            set(ah << 8, 0x40, 0, (u16)pcopy);
            if (ah == 0x60 || ah == 0x6C) g_in[SI] = (u16)pcopy;
            if (ah == 0x60) g_in[DI] = (u16)esc;
            if (ah == 0x56) g_in[DI] = (u16)p_local;
            if (ah == 0x6C) g_in[DX] = 1;
            sprintf(nm, "21/%02x path %s", ah, paths[i]);
            any |= one(nm, 0x21);
            if (ah == 0x3D && !(g_out[FL] & 1) && !g_hit) _dos_close(g_out[AX]);
        }
        if (i) continue;
        for (i = 0; i < sizeof(bxs) / 2; i++) {
            if (ah != 0x3E && ah != 0x3F && ah != 0x40 && ah != 0x42 && ah != 0x45 && ah != 0x46 && ah != 0x5C && ah != 0x68) break;
            if (ah == 0x3E && bxs[i] < 6) continue;
            if (ah == 0x3F && bxs[i] < 5) continue;
            set(ah << 8, bxs[i], 0, (u16)esc);
            if (ah == 0x46) { if (bxs[i] < 5) continue; g_in[CX] = 19; }
            sprintf(nm, "21/%02x handle %u", ah, bxs[i]);
            one(nm, 0x21);
            if (ah == 0x45 && !(g_out[FL] & 1) && !g_hit) _dos_close(g_out[AX]);
        }
        if (i) continue;
        for (i = 0; i < sizeof(dls) / 2; i++) {
            if (ah == 0x0E && i) break;
            set(ah << 8, 0, 0, ah == 0x0E ? 2 : dls[i]);
            if (ah == 0x38) { g_in[DX] = (u16)esc; if (i) break; }
            if (ah == 0x47) g_in[SI] = (u16)esc;
            sprintf(nm, "21/%02x dl %u", ah, dls[i]);
            one(nm, 0x21);
        }
    }
    for (al = 0; al < 0x12; al++)
        for (i = 0; i < 4; i++) {
            static const u16 hs[] = { 1, 5, 20, 26 };
            if (al >= 2 && al <= 5 || al == 0x0C || al == 0x0D || al == 0x0F || al == 0x01) continue;
            set(0x4400 | al, hs[i], 0, 0);
            sprintf(nm, "21/44%02x bx %u", al, hs[i]);
            one(nm, 0x21);
        }
    for (al = 0; al < 2; al++)
        for (i = 0; i < 3; i++) {
            static const u16 hs[] = { 1, 5, 20 };
            set(0x5700, hs[i], 0, 0);
            if (al) break;
            sprintf(nm, "21/5700 bx %u", hs[i]);
            one(nm, 0x21);
        }
    for (al = 0; al < 5; al++) {
        set(0x5E00 | al, 0, 0, (u16)esc); g_in[DI] = (u16)esc;
        sprintf(nm, "21/5e%02x", al); one(nm, 0x21);
    }
    for (al = 0; al < 10; al++) {
        static u8 e2[160];
        set(0x5F00 | al, 0, 0, 25); g_in[SI] = (u16)esc; g_in[DI] = (u16)e2;
        sprintf(nm, "21/5f%02x", al); one(nm, 0x21);
    }
    for (al = 0; al < 12; al++) {
        if (al < 7) continue;
        set(0x5D00 | al, 0, 0, 25);
        if (al == 0x0A) continue;
        sprintf(nm, "21/5d%02x", al); one(nm, 0x21);
    }
    set(0x4B00, 0, 0, (u16)p_unc); { static u8 pb[22]; g_in[BX] = (u16)pb; } one("21/4b00 unc", 0x21);
    set(0x4B00, 0, 0, (u16)p_local); one("21/4b00 local", 0x21);
    for (i = 1; i < 5; i++) { set(0x3700 | (i - 1), 0, 0, '/'); if (i == 2) continue; sprintf(nm, "21/37%02x", i - 1); one(nm, 0x21); }
}

/** @brief INT 2Fh and INT 2Ah: every AH with some ALs. */
static void int2f(void)
{
    static const u8 als[] = { 0, 1, 2, 3, 5, 7, 8, 0x0A, 0x80, 0xFF };
    char nm[40];
    u16 ah, i;
    for (ah = 0; ah < 256; ah++)
        for (i = 0; i < 256; i++) {
            if (ah != 0x11 && ah != 0x16 && ah != 0xB8 && ah != 0xBF && !memchr(als, i, sizeof(als))) continue;
            if (ah == 0x12 || ah == 0x13 || ah == 0x08 || ah == 0x43 || ah == 0x19 || ah == 0x01) continue;
            if (ah == 0x11 && i > 0x30 || (ah == 0x16 && i > 0x10 && i != 0x80)) continue;
            set((ah << 8) | i, 0, 0, 0);
            sprintf(nm, "2f/%02x%02x", ah, i);
            one(nm, 0x2F);
            if (!g_hit && (g_out[AX] != g_in[AX] || g_out[BX] != 0 || g_out[CX] || g_out[DX]))
                out("%s: ax %04x bx %s cx %s dx %s es %s\n", nm, g_out[AX], who(g_out[BX]), who(g_out[CX]), who(g_out[DX]), who(g_out[ES]));
        }
    for (ah = 0; ah < 256; ah++) {
        set(ah << 8, 0, 0, 0);
        sprintf(nm, "2a/%02x", ah);
        one(nm, 0x2A);
        if (!g_hit && g_out[AX] != g_in[AX]) out("%s: ax %04x\n", nm, g_out[AX]);
    }
}

/** @brief The three shared blocks' values that do not vary. */
static void data(const char *when)
{
    u16 i;
    out("shared %s:", when);
    for (i = 0; i < 0x28; i += 2) {
        u16 v = *(u16 far *)(shared + i);
        if (i == 0x14 || i == 0x16 || i == 0x18 || i == 0x1A) out(" %s", v ? "t" : "0");
        else if (i == 0 || i == 2 || i == 0x0C || i == 0x0E || i == 0x24) out(" p");
        else out(" %s", who(v));
    }
    out("; lpt %04x %04x %04x %04x equip %04x\n", *(u16 far *)MK_FP(0x40, 8), *(u16 far *)MK_FP(0x40, 10),
            *(u16 far *)MK_FP(0x40, 12), *(u16 far *)MK_FP(0x40, 14), *(u16 far *)MK_FP(0x40, 0x10));
}

/** @brief The vectors in the driver's segment. */
static void vectors(const char *when)
{
    int i;
    out("vectors %s:", when);
    for (i = 0; i < 256; i++) if (*(u16 far *)MK_FP(0, i * 4 + 2) == hseg) out(" %02x", i);
    out("\n");
}

/** @brief An interrupt with the handler returning far: what the caller gets. */
static void ret(const char *nm, int vec, u16 ax, u16 fl)
{
    static const char *vn[] = { "21", "2f", "2a", "17", "08" };
    int i;
    u16 was[5];
    for (i = 0; i < 5; i++) was[i] = g_seq[1 + i * 3];
    h_ax = ax; h_fl = fl; g_hit = 0;
    doint(vec);
    if (h_rec[SSX] != myds) *indos = 0;
    out("%s, mode %u returns ax %04x flags %04x: hits %u ax %04x bx %04x cx %04x dx %04x si %04x di %04x bp %04x fl %04x\n",
            nm, h_mode, ax, fl, g_hit, g_out[AX], g_out[BX], g_out[CX], g_out[DX], g_out[SI], g_out[DI], g_out[BP], g_out[FL] & 0xED5);
    if (g_out[ES] != g_in[ES] || g_out[DS] != g_in[DS]) out("    es %s ds %s\n", who(g_out[ES]), who(g_out[DS]));
    for (i = 0; i < 5; i++)
        if (i != 4 && g_seq[1 + i * 3] != was[i])
            out("    passed on %s: %s the handler, %u times, ax %04x\n", vn[i], !g_hit ? "without" : g_seq[2 + i * 3] > h_seq ? "after" : "before",
                g_seq[1 + i * 3] - was[i], g_seq[3 + i * 3]);
    
}

/** @brief INT 17h, with LPT2 made one of the network's. */
static void int17(void)
{
    static const u16 ax[] = { 0x0041, 0x0100, 0x0200, 0x0300, 0x1234 };
    char nm[40];
    int i, dx, on;
    for (on = 0; on < 2; on++) {
        if (on) call(2, 3, 1, 0, 0);
        for (i = 0; i < 5; i++) for (dx = 0; dx < 5; dx++) {
            set(ax[i], 0, 0, dx);
            sprintf(nm, "17/%04x dx %u%s", ax[i], dx, on ? " on" : "");
            one(nm, 0x17);
        }
    }
    call(2, 4, 1, 0, 0);
}

/** @brief Make Z: a network drive, as a redirector does (its current
 *         directory structure). */
static void netdrive(void)
{
    u8 far *e = cds + 25 * 0x58;
    _fmemcpy(e, "Z:\\", 4);
    *(u16 far *)(e + 0x43) = 0xC000;
    *(u16 far *)(e + 0x49) = *(u16 far *)(e + 0x4B) = *(u16 far *)(e + 0x4D) = 0xFFFF;
    *(u16 far *)(e + 0x4F) = 2;
    /* whose it is, DOS 4's: the driver's own header, as Windows for
       Workgroups' redirector fills these in */
    *(u32 far *)(e + 0x52) = MARK;
}

/** @brief Mark an open file as the network's. @param h its handle */
static void nethandle(int h)
{
    union REGS r; struct SREGS s;
    u8 far *jft = *(u8 far * far *)MK_FP(_psp, 0x34);
    segread(&s);
    r.x.ax = 0x1216; r.x.bx = jft[h]; int86x(0x2F, &r, &r, &s);
    if (r.x.cflag) { out("no SFT\n"); return; }
    *(u16 far *)MK_FP(s.es, r.x.di + 5) |= 0x8000;
    *(u32 far *)MK_FP(s.es, r.x.di + 0x37) = MARK;
}

/** @brief What makes a drive or an open file the driver's: the real
 *         redirector's fields, and each of them changed. @param h a file */
static void whose(int h)
{
    static const u8 cd[] = { 0x00, 0xC0, 0, 0, 0, 0, 0x78, 0x30, 0xCA, 0x80, 0xB2, 0x2E, 2, 0, 0 };        /* 43h.. */
    static const u8 sf[] = { 0x7E, 0x80, 1, 0, 1, 0, 0x5C, 0x3F, 8, 0x3C, 0xD0, 0x1C, 0x40, 0x0D, 3, 0, 0, 0, 0, 0, 2, 0, 0x2C, 0x83, 0x12 };   /* 5.. */
    static const u8 v[] = { 0, 1, 0x80, 0xFF };
    u8 far *e = cds + 25 * 0x58, far *f, keep[0x3B];
    union REGS r; struct SREGS s;
    u8 far *jft = *(u8 far * far *)MK_FP(_psp, 0x34);
    int i, j;
    char nm[60], rd[8];
    netdrive();
    segread(&s);
    r.x.ax = 0x1216; r.x.bx = jft[h]; int86x(0x2F, &r, &r, &s);
    f = MK_FP(s.es, r.x.di);
    _fmemcpy(keep, f, 0x3B);
    for (i = -1; i < 0x15; i++) for (j = 0; j < 4; j++) {
        _fmemcpy(e + 0x43, cd, sizeof(cd)); *(u32 far *)(e + 0x52) = MARK;
        if (i >= 0) { if (e[0x43 + i] == v[j] || (i == 1 && !(v[j] & 0x80))) continue; e[0x43 + i] = v[j]; } else if (j) break;
        set(0x3D00, 0, 0, (u16)p_z);
        if (i < 0) sprintf(nm, "cds as real"); else sprintf(nm, "cds %02x = %02x", 0x43 + i, v[j]);
        one(nm, 0x21);
    }
    for (i = -1; i < 0x36; i++) for (j = 0; j < 4; j++) {
        _fmemcpy(f + 5, sf, sizeof(sf)); f[0x2F] = 0; f[0x35] = 0x5E; f[0x36] = 0x3F;
        *(u32 far *)(f + 0x37) = MARK;
        *(u16 far *)(f + 0x31) = _psp;
        if (i >= 0) { if (f[5 + i] == v[j]) continue; f[5 + i] = v[j]; } else if (j) break;
        set(0x3F00, h, 0, (u16)nm);
        if (i < 0) sprintf(nm, "sft as real"); else sprintf(nm, "sft %02x = %02x", 5 + i, v[j]);
        if ((i >= 0x2C && i <= 0x2D) || (i==1 && !(v[j] & 0x80))) { _fmemcpy(f, keep, 0x3B); continue; }
        one(nm, 0x21);
        _fmemcpy(f, keep, 0x3B);
    }
}

/** @brief What the ways back from the handler do. */
static void returns(void)
{
    static const u16 fls[] = { 0x202, 0x203, 0x242, 0x2C6 };
    static const struct { const char *nm; int vec; u16 ax, bx, dx; } q[] = {
        { "5e00", 0x21, 0x5E00, 0, 0 }, { "5f00", 0x21, 0x5F00, 0, 0 }, { "5f02", 0x21, 0x5F02, 0, 0 },
        { "2f/0501", 0x2F, 0x0501, 0, 0 }, { "2f/0500", 0x2F, 0x0500, 0, 0 }, { "2f/1100", 0x2F, 0x1100, 0, 0 },
        { "2f/1101", 0x2F, 0x1101, 0, 0 }, { "2f/111d", 0x2F, 0x111D, 0, 0 }, { "2f/111e", 0x2F, 0x111E, 0, 0 },
        { "2f/0200", 0x2F, 0x0200, 0, 0 }, { "2f/1605", 0x2F, 0x1605, 0, 0 }, { "2f/1606", 0x2F, 0x1606, 0, 0 },
        { "2f/1608", 0x2F, 0x1608, 0, 0 }, { "2f/1609", 0x2F, 0x1609, 0, 0 }, { "2f/1607", 0x2F, 0x1607, 0, 0 }, { "2f/1600", 0x2F, 0x1600, 0, 0 },
        { "2f/b800", 0x2F, 0xB800, 0, 0 }, { "2f/b809", 0x2F, 0xB809, 0, 0 }, { "2f/bf00", 0x2F, 0xBF00, 0, 0 }, { "2f/bf01", 0x2F, 0xBF01, 0, 0 },
        { "2f/bf80", 0x2F, 0xBF80, 0, 0 }, { "2f/f700", 0x2F, 0xF700, 0, 0 },
        { "2a/00", 0x2A, 0, 0, 0 }, { "2a/80", 0x2A, 0x8001, 0, 0 }, { "2a/84", 0x2A, 0x8400, 0, 0 }, { "2a/06", 0x2A, 0x0600, 0, 0 },
        { "17/02 dx 1", 0x17, 0x0200, 0, 1 } };
    int i, j;
    call(2, 3, 1, 0, 0);
    for (i = 0; i < sizeof(q) / sizeof(q[0]); i++)
        for (j = 0; j < 4; j++) {
            h_mode = 3;
            set(q[i].ax, q[i].bx, 0, q[i].dx);
            ret(q[i].nm, q[i].vec, 0x1234, fls[j]);
            if (!g_hit) break;
        }
    { static const u16 w[] = { 0x5E02, 0x5F00 };
      h_next = *(u32 far *)(shared + 0x24);
      out("(to the shared block's last address)\n");
      for (i = 0; i < 2; i++) { h_mode = 2; set(w[i], 0, 0, 0); ret("5e/5f", 0x21, 0, 0); } }
    call(2, 4, 1, 0, 0);
}

/** @brief The clock kept in the shared block, on several dates; the
 *         deadlines' calls; other registers given back. */
static void clocks(void)
{
    static const struct { u16 y; u8 m, d, h, mi, s; } dt[] = { { 1980, 1, 1, 0, 0, 0 }, { 1980, 3, 1, 0, 0, 1 }, { 1981, 1, 1, 12, 34, 56 },
        { 1993, 12, 31, 23, 59, 9 }, { 1994, 5, 6, 7, 8, 9 }, { 2000, 2, 29, 1, 0, 0 }, { 2026, 12, 23, 10, 0, 0 } };
    u32 far *t = (u32 far *)(shared + 0x1C), far *sec = (u32 far *)(shared + 0x14), far *ms = (u32 far *)(shared + 0x18);
    u32 far *tick = (u32 far *)MK_FP(0x40, 0x6C), t0, a;
    union REGS r;
    int i, k;
    for (i = 0; i < 7; i++) {
        attach(0);
        r.h.ah = 0x2B; r.x.cx = dt[i].y; r.h.dh = dt[i].m; r.h.dl = dt[i].d; intdos(&r, &r);
        r.h.ah = 0x2D; r.h.ch = dt[i].h; r.h.cl = dt[i].mi; r.h.dh = dt[i].s; r.h.dl = 0; intdos(&r, &r);
        attach(1);
        a = *sec; t0 = *tick; while (*tick - t0 < 12) ;
        out("%u-%u-%u: at once %s, then %lu\n", dt[i].y, dt[i].m, dt[i].d, a == *sec ? "the same" : a ? "other" : "0", (*sec + 1) / 2 * 2);
    }
    for (k = 0; k < 2; k++) {
        a = *ms; t0 = *tick; while (*tick - t0 < 20) ;
        out("20 ticks: %lu\n", *ms - a);
    }
    for (i = 0; i < 2; i++) for (k = 0; k < 2; k++) {
        static const u16 back[] = { 300, 2000 };
        int n;
        h_mode = 5; g_hit = 0;
        _disable(); a = t[i] = *ms + back[k]; _enable();
        for (n = 0; n < 50; n++) { t0 = *tick; while (*tick == t0) ; if (g_hit) break; }
        out("deadline %d, in %u ms: tick %d hits %u, bx %04x, deadline moved %ld:", i, back[k], n, g_hit, h_rec[BX], (long)(t[i] - a));
        memcpy(g_in, h_rec, 18);
        entrylog();
        g_hit = 0;
        for (n = 0; n < 9; n++) { t0 = *tick; while (*tick == t0) ; }
        out("  then %u more in 9 ticks\n", g_hit);
        t[i] = 0x7FFFFFFF;
    }
    { static const u16 er[] = { 0x34, 0x963, 0x83A, 0x41 };
      h_sda = *(u8 far * far *)shared;
      for (i = 0; i < 8; i++) for (k = 0; k < 2; k++) {
        h_ext = i >= 4 ? er[i & 3] : 0;
        h_mode = 3; set(k ? 0x5F02 : 0x3D00, 0, 0, (u16)"\\\\S\\X\\Y"); ret(k ? "5f02" : "open", 0x21, er[i & 3], 0x203);
        h_ext = 0;
        r.h.ah = 0x59; r.x.bx = 0; intdos(&r, &r);
        out("    extended error %u class %u action %u locus %u\n", r.x.ax, r.h.bh, r.h.bl, r.h.ch);
      } }
    call(2, 3, 1, 0, 0);
    { static const u16 q[][2] = { { 0x21, 0x5E02 }, { 0x21, 0x5F00 }, { 0x21, 0x5F02 }, { 0x2F, 0x0501 }, { 0x2F, 0x111D }, { 0x2F, 0x111E }, { 0x2F, 0x1605 }, { 0x2F, 0x1606 }, { 0x2F, 0x1180 }, { 0x2F, 0x1101 }, { 0x21, 0x5D07 }, { 0x21, 0x5D08 },
          { 0x2F, 0xBF02 }, { 0x2F, 0xBF03 }, { 0x2F, 0xBF00 }, { 0x2F, 0xBF01 }, { 0x2F, 0xBF80 } };
      for (i = 0; i < 16; i++) { char nm[20]; h_mode = 4; set(q[i][1], 0x0B0B, 0x0C0C, 0x0D0D); sprintf(nm, "%x/%04x", q[i][0], q[i][1]); ret(nm, q[i][0], 0x1234, 0x202);
        h_mode = 4; set(q[i][1], 0x0B0B, 0x0C0C, 0x0D0D); ret(nm, q[i][0], 0x1234, 0x203); } }
}

/** @brief INT 2Fh AH=11h put directly, with DOS's own THISSFT and THISCDS
 *         (the shared block says where) as DOS would have them: no drive
 *         (a \\\\ name), and a network drive and file. @param h a file */
static void redirector(int h)
{
    u16 dos = *(u16 far *)(shared + 2), i, k, al;
    u32 far *sft = (u32 far *)MK_FP(dos, *(u16 far *)(shared + 4)), far *cd = sft + 1, s0 = *sft, c0 = *cd;
    union REGS r; struct SREGS s;
    u8 far *jft = *(u8 far * far *)MK_FP(_psp, 0x34);
    char nm[40];
    netdrive();
    segread(&s);
    r.x.ax = 0x1216; r.x.bx = jft[h]; int86x(0x2F, &r, &r, &s);
    for (k = 0; k < 4; k++) {
        out("%s:", k == 0 ? "no drive" : k == 1 ? "network drive and file" : k == 2 ? "local drive and file" : "nothing");
        for (al = 1; al < 0x100; al++) {
            if (al == 0x30) al = 0x80;
            *sft = (u32)MK_FP(s.es, r.x.di);
            *cd = k == 0 ? 0xFFFFFFFFul : k == 1 ? (u32)(cds + 25 * 0x58) : k == 2 ? (u32)(cds + 2 * 0x58) : 0;
            if (k == 1) { *(u16 far *)MK_FP(s.es, r.x.di + 5) |= 0x8000; *(u32 far *)MK_FP(s.es, r.x.di + 0x37) = MARK; }
            else { *(u16 far *)MK_FP(s.es, r.x.di + 5) &= 0x7FFF; }
            set(0x1100 | al, 0, 0, 0);
            g_in[ES] = s.es; g_in[DI] = r.x.di;
            g_hit = 0; h_mode = 0; i = g_seq[4];
            doint(0x2F);
            if (g_hit) {
                out(" %02x", al);
                if (h_rec[BX] != 0x76 + al) out("=%x", h_rec[BX]);
                if (al >= 0x80 && k == 3) entrylog();
            }
            else if (g_seq[4] == i) out(" (%02x stays)", al);
            *sft = s0; *cd = c0;
        }
        out("\n");
    }
}

static u16 nb_ax, nb_bx, nb_n, nb_give;
/** @brief A NetBIOS (INT 5Ch), which only notes how it was called. */
static void _interrupt _far nb(union INTPACK r)
{
    nb_ax = r.w.ax; nb_bx = r.w.bx; nb_n++;
    r.w.ax = nb_give;
}

/** @brief INT 2Ah's NetBIOS calls, and what the two address-giving
 *         functions point at. */
static void netbios(void)
{
    static const u16 ax[] = { 0x0000, 0x0100, 0x0101, 0x0200, 0x0300, 0x0400, 0x0401, 0x0500, 0x0600 };
    static const u16 gv[] = { 0, 0x0021, 0x0522, 0x0009 };
    void (_interrupt _far *was)() = _dos_getvect(0x5C);
    u8 far *b;
    int i, k;
    for (k = -1; k < 4; k++) {
        if (k >= 0) { _dos_setvect(0x5C, nb); nb_give = gv[k]; }
        for (i = 0; i < 9; i++) {
            set(ax[i], 0x0B0B, 0x0C0C, 0x0D0D); nb_n = 0; g_hit = 0; h_mode = 0;
            doint(0x2A);
            out("2a/%04x netbios %d: hits %u asked %u (ax %04x bx %04x) back ax %04x bx %04x cx %04x fl %04x\n", ax[i], k, g_hit, nb_n, nb_n ? nb_ax : 0,
                nb_n ? nb_bx : 0, g_out[AX], g_out[BX], g_out[CX], g_out[FL] & 0xC1);
        }
    }
    _dos_setvect(0x5C, was);
    call(1, 12, 0, 0, 0);
    b = MK_FP(g_out[ES], g_out[BX]);
    out("info block:"); for (i = 0; i < 6; i++) out(" %02x", b[i]);
    out(" (INT 17h was %04x:%04x)\n", *(u16 far *)(b + 4), *(u16 far *)(b + 2));
    /* the shared block's rest, before anybody used it */
    for (i = 0x28; i < 0x1CC; i++) { if (!((i - 0x28) & 31)) out("\nrest %02x:", i); if (i < 0x1C8) out(" %x", shared[i]); }
    out("\n");
}

/** @brief The timer deadlines, the second table, Windows' exit. */
static void others(void)
{
    u32 far *t = (u32 far *)(shared + 0x1C);
    u32 far *tick = (u32 far *)MK_FP(0x40, 0x6C), t0;
    union REGS r; struct SREGS s;
    int i, k;
    static const u8 v[] = { 0x2A, 0x28, 8, 9, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x21 };
    t0 = *tick; while (*tick - t0 < 5) ;
    out("time %s\n", *(u32 far *)(shared + 0x14) ? "kept" : "0");
    { struct dosdate_t d; struct dostime_t m; u32 a = *(u32 far *)(shared + 0x14), n; static const u16 md[] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
      _dos_getdate(&d); _dos_gettime(&m);
      n = (d.year - 1980) * 365ul + (d.year - 1977) / 4 + md[d.month - 1] + ((d.year & 3) == 0 && d.month > 2) + d.day - 1;
      n = n * 86400 + m.hour * 3600ul + m.minute * 60 + m.second;
      out("seconds since 1980 off by %ld\n", (long)(a - n) / 3 * 3); }
    { u32 a = *(u32 far *)(shared + 0x18), b = *(u32 far *)(shared + 0x14); t0 = *tick; while (*tick - t0 < 91) ;
      out("5 s on: seconds %lu, count %lu\n", (*(u32 far *)(shared + 0x14) - b + 1) / 2 * 2, *(u32 far *)(shared + 0x18) - a); }
    h_mode = 5;
    for (i = 0; i < 2; i++)
        for (k = 0; k < 2; k++) {
            g_hit = 0; t[i] = *(u32 far *)(shared + (k ? 0x18 : 0x14)) + (k ? 9 : 2);
            t0 = *tick; while (*tick - t0 < 73 && !g_hit) ;
            t0 = *tick - t0;
            out("deadline %d in %s: hits %u bx %04x after %lu ticks, now %s\n", i, k ? "ticks" : "seconds", g_hit, g_hit ? h_rec[BX] : 0, g_hit ? t0 / 6 * 6 : 0, t[i] == 0x7FFFFFFF ? "none" : "set");
            t0 = *tick; g_hit = 0; while (*tick - t0 < 9) ; out("  then %u more\n", g_hit);
            t[i] = 0x7FFFFFFF;
        }
    /* the second table */
    apilog(1, 12, 0, 0, 0);
    out("info at %s\n", who(g_out[ES]));
    apilog(1, 9, 0, 0, 0); apilog(1, 9, 0, 0, 0); apilog(1, 8, 0, 0, 0);
    vectors("second");
    for (i = 0; i < sizeof(v); i++) {
        call(4, 10, v[i], FP_OFF(cb), FP_SEG(cb));
        out("callback %02x: ax %04x old %s\n", v[i], g_out[AX], g_out[AX] ? "" : g_out[ES] == hseg ? "H" : "other");
    }
    cbhits = 0; t0 = *tick; while (*tick - t0 < 9) ; 
    out("callbacks %s\n", cbhits >= 9 ? "came" : "none");
    cbhits = 0; int86(0x28, &r, &r); out("28: %u\n", cbhits ? 1 : 0);
    apilog(1, 11, 0, 0, 0); apilog(1, 11, 0, 0, 0); apilog(1, 8, 0, 0, 0);
    vectors("second off");
    cbhits = 0; int86(0x28, &r, &r); out("28 off: %u\n", cbhits);
    /* the hand-over to Windows */
    apilog(1, 5, 0, 0, 0); apilog(1, 8, 0, 0, 0); vectors("handed over"); data("handed over");
    set(0x5E00, 0, 0, 0); ret("5e00", 0x21, 0, 0x202);
    apilog(3, 1, FP_OFF(handler), FP_SEG(handler), 0);
    set(0x1605, 0, 0, 0); ret("2f/1605", 0x2F, 0x1605, 0x202);
    apilog(1, 2, 0, 0, 0);
    set(0x1606, 0, 0, 0); ret("2f/1606", 0x2F, 0x1606, 0x202);
    out("bx %04x\n", h_rec[BX]);
    apilog(1, 8, 0, 0, 0); vectors("Windows ended");
    set(0x1606, 0, 0, 0); ret("2f/1606 again", 0x2F, 0x1606, 0x202);
    apilog(1, 2, 0, 0, 0); apilog(3, 1, FP_OFF(handler), FP_SEG(handler), 0);
    (void)s;
}

/** @brief The program. @return 0 */
int main(int argc, char **argv)
{
    static u16 blk[4], i;
    union REGS r; struct SREGS s;
    int fd, h;
    if (argc > 1) part = argv[1];
    segread(&s); mycs = s.cs; myds = s.ds;
    { u8 far *v = MK_FP(0xB800, 0); int y, x, n;
      for (y = 0; y < 25; y++) { for (n = 80; n && v[(y * 80 + n - 1) * 2] == ' '; n--) ;
        if (!n) continue;
        out("scr |"); for (x = 0; x < n; x++) out("%c", v[(y * 80 + x) * 2] < 32 ? '?' : v[(y * 80 + x) * 2]); out("\n"); } }
    r.x.ax = 0xF600; r.x.bx = 0; int86x(0x2F, &r, &r, &s);
    if (r.x.bx == 0) { out("no CHAINSEE.SYS\n"); return 1; }
    g_seq = MK_FP(s.es, r.x.bx);
    r.h.ah = 0x34; int86x(0x21, &r, &r, &s); indos = MK_FP(s.es, r.x.bx);
    r.h.ah = 0x52; int86x(0x21, &r, &r, &s); cds = *(u8 far * far *)MK_FP(s.es, r.x.bx + 0x16);
    if (_dos_open("IFS$HLP$", O_RDWR, &fd)) { out("no IFS$HLP$\n"); return 1; }
    r.x.ax = 0x4400; r.x.bx = fd; intdos(&r, &r);
    out("device information %04x\n", r.x.dx);
    for (i = 0; i < 4; i++) {
        static const u16 want[] = { 8, 8, 7, 9 };
        blk[0] = i ? 0xE970 : 0; blk[1] = 0x3734; blk[2] = blk[3] = 0;
        if (i == 1) blk[0] = 0xE970;
        r.x.ax = 0x4402; r.x.bx = fd; r.x.cx = want[i]; r.x.dx = (u16)blk; intdos(&r, &r);
        out("ioctl read %u (%s): carry %u ax %04x: %04x %04x\n", want[i], i ? "magic" : "none", r.x.cflag, r.x.ax, blk[0], blk[1]);
    }
    blk[0] = 0x3734; blk[1] = 0xE970;
    r.x.ax = 0x4402; r.x.bx = fd; r.x.cx = 8; r.x.dx = (u16)blk; intdos(&r, &r);
    out("ioctl read 8 (other order): carry %u ax %04x: %04x %04x\n", r.x.cflag, r.x.ax, blk[0], blk[1]);
    blk[0] = 0;
    r.x.ax = 0x4401; r.x.bx = fd; r.x.dx = 0xE0; intdos(&r, &r);
    r.h.ah = 0x3F; r.x.bx = fd; r.x.cx = 8; r.x.dx = (u16)blk; intdos(&r, &r);
    out("read 8: carry %u ax %04x: %04x %04x\n", r.x.cflag, r.x.ax, blk[0], blk[1]);
    _dos_close(fd);
    g_api = *(u32 *)(blk + 2); hseg = blk[3];
    out("#entry %04x:%04x\n", blk[3], blk[2]);
    if (!hseg) { return 1; }
    call(1, 0, 0, 0, 0);
    shared = MK_FP(g_out[DX], g_out[AX]);
    out("#header %04x\n", *(u16 far *)(shared + 0x24));
    vectors("at first"); data("at first");
    apilog(1, 8, 0, 0, 0); apilog(1, 2, 0, 0, 0); apilog(1, 7, 0, 0, 0); apilog(1, 6, 0, 0, 0); apilog(1, 6, 0, 0, 0);
    apilog(1, 8, 0, 0, 0); apilog(1, 7, 0, 0, 0); apilog(1, 8, 0, 0, 0); apilog(1, 7, 0, 0, 0);
    apilog(1, 6, 0, 0, 0); apilog(1, 6, 0, 0, 0); apilog(1, 7, 0, 0, 0); apilog(1, 7, 0, 0, 0); apilog(1, 13, 0, 0, 0); apilog(1, 99, 0, 0, 0); apilog(1, 11, 0, 0, 0);
    for (i = 0; i < 5; i++) { out("lpt %u: ", i); apilog(2, 3, i, 0, 0); data("on"); }
    for (i = 0; i < 5; i++) { out("lpt %u: ", i); apilog(2, 4, i, 0, 0); data("off"); }
    out("attach: %04x\n", attach(1)); out("again: %04x\n", attach(1));
    apilog(1, 8, 0, 0, 0); vectors("attached"); data("attached");
    out("detach: %04x\n", attach(0));
    vectors("detached"); data("detached");
    attach(1);
    apilog(1, 6, 0, 0, 0); apilog(1, 6, 0, 0, 0); apilog(1, 8, 0, 0, 0); apilog(1, 7, 0, 0, 0); apilog(1, 7, 0, 0, 0); apilog(1, 8, 0, 0, 0);
    attach(0);
    h = -1; _dos_open("C:\\CONFIG.SYS", O_RDONLY, &h);
    attach(1);
    switch (part[0]) {
    case '1':           /* what reaches the handler, nothing on the network */
        int21(h); int2f(); int17();
        break;
    case '2':           /* the same with Z: a network drive */
    case '3':           /* and the current one */
        netdrive();
        if (h >= 0) nethandle(h);
        if (part[0] == '3') { r.h.ah = 0x0E; r.h.dl = 25; intdos(&r, &r); }
        int21(h);
        break;
    case '6': if (h >= 0) whose(h); break;
    case '7': clocks(); break;
    case '8': netbios(); break;
    case '9': if (h >= 0) redirector(h); break;
    case '4': returns(); break;
    case '5': others(); break;
    }
    attach(0);
    out("done\n");
    return 0;
}
