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
u16 _cdecl h_push[16], _cdecl h_npush;    /* what mode 7 puts on the stack */
u8 far * _cdecl h_area;
extern void far ended(void);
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
            if (ah == 0x45 && !(g_out[FL] & 1) && !g_hit) {     /* (not to the handler) */
                u8 far *f = shared + 0x2E + (*(u8 far * far *)MK_FP(_psp, 0x34))[g_out[AX]], was = *f;
                *f &= ~4; _dos_close(g_out[AX]); *f = was;
            }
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

/** @brief Bytes, in hexadecimal. */
static void dump(const char *nm, u8 far *p, int n)
{
    out("%s:", nm);
    while (n--) out(" %02x", *p++);
    out("\n");
}
static u16 seen[64][4], nseen, seen_on;
static void (_interrupt _far *old2f)();
/** @brief INT 2Fh while seen_on: AX, whose the drive is (DOS's THISCDS), and
 *         what comes back. */
static void _interrupt _far see2f(union INTPACK r)
{
    u16 i = nseen;
    if (seen_on && r.h.ah != 0x12 && i < 64) {
        nseen++;
        seen[i][0] = r.w.ax;
        seen[i][1] = *(u16 far *)MK_FP(*(u16 far *)(shared + 2), *(u16 far *)(shared + 4) + 4);
        /* on with the caller's registers and what it pushed: only noted */
        seen[i][2] = r.w.bx; seen[i][3] = r.w.cx;
    }
    _chain_intr(old2f);
}
/** @brief How the real-mode redirector marks its drive T: and a file open
 *         there, and what it left in the shared block (dosnet.sh). */
static void marks(void)
{
    union REGS r; struct SREGS s;
    int fd = -1;
    u8 far *jft = *(u8 far * far *)MK_FP(_psp, 0x34);
    out("driver %04x\n", hseg);
    dump("shared", shared, 0x40); dump("flags", shared + 0x2E, 0x90); dump("1b0", shared + 0x1B0, 0x20);
    dump("head", MK_FP(hseg, 0), 0x24);
    dump("cds C", cds + 2 * 0x58, 0x58);
    dump("cds T", cds + 19 * 0x58, 0x58);
    if (_dos_open("T:\\READY.TXT", O_RDWR, &fd)) { out("no file\n"); return; }
    segread(&s);
    r.x.ax = 0x1216; r.x.bx = jft[fd]; int86x(0x2F, &r, &r, &s);
    dump("sft", MK_FP(s.es, r.x.di), 0x3B);
    _dos_close(fd);
}
/** @brief What changed in the driver's segment since part s kept it in a
 *         file: where, and the values in the shared block only (what lies
 *         behind it is the driver's own). @param keep keep it */
static void changed(int keep)
{
    static u8 was[0xF00];
    u8 far *p = MK_FP(hseg, 0);
    int fd, i, k;
    unsigned n;
    if (keep) {
        _fmemcpy(was, p, sizeof(was));
        if (!_dos_creat("C:\\WAS.BIN", 0, &fd)) { _dos_write(fd, was, sizeof(was), &n); _dos_close(fd); }
        return;
    }
    if (_dos_open("C:\\WAS.BIN", O_RDONLY, &fd)) return;
    _dos_read(fd, was, sizeof(was), &n); _dos_close(fd); remove("C:\\WAS.BIN");
    out("changed:");
    for (i = 0; i < sizeof(was); i = k) {
        for (k = i; k < sizeof(was) && was[k] != p[k]; k++) ;
        if (k == i) { k++; continue; }
        out(" %03x-%03x", i, k - 1);
        if (i < 0x1F0) { out("("); for (; i < k; i++) out("%02x>%02x ", was[i], p[i]); out(")"); }
    }
    out("\n");
}
/** @brief INT 2Fh while files are used on T:. */
static void t_calls(void)
{
    static const char *what[] = { "open", "read", "close", "find", "attributes", "make directory", "remove it", "free space", "change to it" };
    union REGS r; struct SREGS s;
    static u8 b[128];
    int fd = -1, i, k;
    out("cds T at %04x, int 2f %s, 21 %s\n", (u16)(cds + 19 * 0x58), who(*(u16 far *)MK_FP(0, 0x2F * 4 + 2)), who(*(u16 far *)MK_FP(0, 0x21 * 4 + 2)));
    old2f = _dos_getvect(0x2F); _dos_setvect(0x2F, see2f);
    for (i = 0; i < 9; i++) {
        segread(&s);
        memset(&r, 0, sizeof(r));
        r.x.ax = i == 0 ? 0x3D00 : i == 1 ? 0x3F00 : i == 2 ? 0x3E00 : i == 3 ? 0x4E00 : i == 4 ? 0x4300 : i == 5 ? 0x3900 : i == 6 ? 0x3A00 : i == 7 ? 0x3600 : 0x3B00;
        r.x.bx = fd; r.x.cx = i == 1 ? 7 : 0;
        r.x.dx = i == 1 ? (u16)b : i == 5 || i == 6 ? (u16)"T:\\PRB" : i == 7 ? 20 : i == 8 ? (u16)"T:\\" : (u16)"T:\\READY.TXT";
        nseen = 0; seen_on = 1; int86x(0x21, &r, &r, &s); seen_on = 0;
        if (!i) fd = r.x.cflag ? -1 : r.x.ax;
        out("%s: carry %u ax %04x:", what[i], r.x.cflag, r.x.ax);
        for (k = 0; k < nseen; k++) out(" %04x(cds %04x)", seen[k][0], seen[k][1]);
        out("\n");
    }
    _dos_setvect(0x2F, old2f);
}

/** @brief What reaches the handler for the redirector's own drive T: and a
 *         file there: ours in its place for the moment, then with the
 *         drive's entry changed byte by byte. */
static void t_handler(void)
{
    static char p_t[] = "T:\\READY.TXT";
    static u8 b[128];
    u32 far *hp = (u32 far *)MK_FP(hseg, 0x12);
    u32 was = *hp;
    u8 far *e = cds + 19 * 0x58, k;
    u16 far *net = (u16 far *)MK_FP(hseg, 0x37);
    int fd = -1, i;
    char nm[40];
    _dos_open(p_t, O_RDONLY, &fd);
    for (i = 0; i < 9; i++) {
        static const u16 ax[] = { 0x3D00, 0x3F00, 0x4200, 0x4E00, 0x4300, 0x3600, 0x3B00, 0x4409, 0x4400 };
        set(ax[i], i == 7 ? 20 : fd, i == 1 ? 7 : 0, i == 1 ? (u16)b : i == 5 ? 20 : i == 6 || i == 0 || i == 3 || i == 4 ? (u16)p_t : 0);
        sprintf(nm, "T: %04x", ax[i]);
        *hp = (u32)(void far *)handler; one(nm, 0x21); *hp = was;
    }
    for (i = 0x43; i < 0x58; i++) {
        k = e[i];
        e[i] = i == 0x44 ? 0x80 : (u8)~k;
        set(0x3D00, 0, 0, (u16)p_t);
        sprintf(nm, "T: 3d00, cds %02x other", i);
        *hp = (u32)(void far *)handler; one(nm, 0x21); *hp = was;
        e[i] = k;
    }
    k = *(u8 far *)net; *(u8 far *)net = 0;
    set(0x3D00, 0, 0, (u16)p_t);
    *hp = (u32)(void far *)handler; one("T: 3d00, 37h 0", 0x21); *hp = was;
    *(u8 far *)net = k;
    if (fd >= 0) _dos_close(fd);
}

/* ---- the flag table, at 52h of the driver ---- */
/** its byte for a drive (1 = A:), an open file, a printer's digit, a function */
#define FLAGS (shared + 0x2E)
/** how deep in the redirector: its handler counts it */
#define BUSY shared[0x12F]
/** something is waiting for DOS to be idle */
#define WAITING shared[0x13]

/** @brief DOS's number for an open file. @param h its handle @return it */
static u16 sftno(int h) { return (*(u8 far * far *)MK_FP(_psp, 0x34))[h]; }

/** @brief Where DOS keeps an open file. @param h its handle @return its SFT */
static u8 far *sftof(int h)
{
    union REGS r; struct SREGS s;
    segread(&s);
    r.x.ax = 0x1216; r.x.bx = sftno(h); int86x(0x2F, &r, &r, &s);
    return MK_FP(s.es, r.x.di);
}

/** @brief INT 2Fh AH=11h once more, by what decides with the flags: the
 *         drive of the name DOS works on, of the transfer area, the file's
 *         owner; and the position the handler gives back. @param h a file */
static void flagged(int h)
{
    static const char *nm[] = { "Z:", "z:", "C:", "Zx", "[:", "\\\\" };
    static const u8 dta[] = { 0xFF, 0x9A, 0x1A, 0x5A, 0xDA, 0xBA, 0x83, 0x80, 0x9F };
    static const u8 fns[] = { 6, 8, 9, 0x21 };
    static u8 area[128];
    u16 dos = *(u16 far *)(shared + 2), i, k, al;
    u8 far *path = MK_FP(dos, *(u16 far *)MK_FP(dos, *(u16 far *)(shared + 4) + 0x14)), a, b;
    u32 far *cd = (u32 far *)MK_FP(dos, *(u16 far *)(shared + 4) + 4), c0 = *cd;
    u8 far *f = sftof(h), keep[0x3B];
    char t[40];
    a = path[0]; b = path[1];
    for (k = 0; k < 6; k++) {
        out("name %s:", nm[k]);
        for (al = 1; al < 0x30; al++) {
            path[0] = nm[k][0]; path[1] = nm[k][1]; *cd = 0;
            set(0x1100 | al, 0, 0, 0); g_in[ES] = FP_SEG(f); g_in[DI] = FP_OFF(f);
            g_hit = 0; h_mode = 0; doint(0x2F);
            if (g_hit) out(" %02x", al);
        }
        out("\n");
    }
    path[0] = a; path[1] = b; *cd = c0;
    { union REGS r; r.h.ah = 0x1A; r.x.dx = (u16)area; intdos(&r, &r); }
    for (k = 0; k < sizeof(dta); k++) for (i = 0x1A; i < 0x1D; i += 2) {
        area[0] = dta[k];
        set(0x1100 | i, 0, 0, 0); sprintf(t, "transfer area %02x, 11%02x", dta[k], i); one(t, 0x2F);
    }
    _fmemcpy(keep, f, 0x3B);
    for (k = 0; k < 8; k++) for (i = 0; i < 4; i++) {
        *(u16 far *)(f + 7) = k == 1 ? 0 : k == 2 ? 2 : 1;
        *(u16 far *)(f + 9) = k == 3 ? 0 : k == 4 ? 0x0101 : 1;
        *(u16 far *)(f + 0x1D) = k == 5 ? 0xFF : k == 6 ? 0x12FF : k == 7 ? sftno(h) + 1 : sftno(h);
        *(u32 far *)(f + 0x15) = 0x00123456;
        set(0x1100 | fns[i], 0x0B0B, 0x0C0C, 0x0D0D); g_in[ES] = FP_SEG(f); g_in[DI] = FP_OFF(f);
        sprintf(t, "file %u, 11%02x", k, fns[i]);
        if (one(t, 0x2F) && k == 0) for (al = 0; al < 2; al++) {
            h_mode = 3; set(0x1100 | fns[i], 0x0B0B, 0x0C0C, 0x0D0D); g_in[ES] = FP_SEG(f); g_in[DI] = FP_OFF(f);
            ret(t, 0x2F, 0x1234, 0x202 + al);
            out("    position %08lx\n", *(u32 far *)(f + 0x15));
        }
    }
    _fmemcpy(f, keep, 0x3B);
}

/** @brief The printers' part: their three areas, the count of characters. */
static void areas(void)
{
    int i, k;
    for (k = 0; k < 3; k++) { out(" ["); for (i = 0; i < 16; i++) out("%x ", shared[0x132 + k * 16 + i]); out("]"); }
    out(" count %u\n", *(u16 far *)(shared + 0x130));
}

/** @brief INT 17h, INT 2Fh AH=02h, BFh and 1123h with LPT1 and LPT3 the
 *         redirector's. */
static void printers(void)
{
    static const char *nm[] = { "LPT1", "lpt1", "PRN", "LPT2", "LPT3", "LPT1.TXT", "C:LPT1", "C:\\LPT1", "LPT1:", "LPT4", "XLPT1", "\\LPT1",
                                "C:\\A\\LPT3", "C:\\A/PRN", "LPT", "", "LPT1.", "prn.x", "LPT1.ABCD", "C:PRN", "/LPT1", "A\\LPT1", "AUX", "LPT1 " };
    static char buf[80];
    static u8 room[16];
    u32 far *tick = (u32 far *)MK_FP(0x40, 0x6C), t0;
    char t[40];
    int i, k, dx, b;
    FLAGS['1'] |= 0x10; FLAGS['3'] |= 0x10;
    out("areas:"); areas();
    for (b = 0; b < 3; b++) for (dx = 0; dx < 5; dx++) for (k = 0; k < 5; k++) {
        static const u16 ax[] = { 0x0041, 0x0100, 0x0200, 0x0300, 0xFF00 };
        BUSY = b;
        set(ax[k], 0x0B0B, 0x0C0C, dx); sprintf(t, "17/%04x dx %u busy %u", ax[k], dx, b); one(t, 0x17);
        if (!g_hit) out("  ax %04x", g_out[AX]);
        areas();
    }
    for (b = 0; b < 2; b++) for (k = 0; k < 3; k++) for (i = 0; i < 7; i++) for (dx = 0; dx < 2; dx++) {
        /* by what the area says; the handler emptying it (dx) or not */
        static const u8 st[][2] = { { 0xFF, 1 }, { 0xFF, 0 }, { 0, 14 }, { 3, 11 }, { 0, 0 }, { 14, 0 }, { 13, 1 } };
        memset(room, 0, sizeof(room));
        _fmemset(shared + 0x132, 0xEE, 16); shared[0x132] = st[i][0]; shared[0x133] = st[i][1];
        BUSY = b; h_mode = 5; g_hit = 0; h_area = dx ? shared + 0x132 : 0;
        set(k << 8 | 0x61, 0x0B0B, 0x0C0C, 0); doint(0x17); h_area = 0;
        out("17/%02x area %x %x busy %u emptied %u: hits %u (ax %04x bx %04x) ax %04x bx %04x", k, st[i][0], st[i][1], b, dx, g_hit,
            g_hit ? h_rec[AX] : 0, g_hit ? h_rec[BX] : 0, g_out[AX], g_out[BX]);
        areas();
    }
    shared[0x132] = 0; shared[0x133] = 0;
    BUSY = 0;
    for (b = 0; b < 2; b++) for (i = 0; i < 34; i++) {      /* on and on, the handler emptying the area or not */
        h_mode = 5; g_hit = 0; set(0x0061 + i % 26, 0x0B0B, 0x0C0C, 0);
        doint(0x17);
        out("char %d: hits %u ax %04x", i, g_hit, g_out[AX]); areas();
        if (g_hit) { h_mode = 0; memcpy(g_in, h_rec, 18); entrylog(); if (b) { shared[0x132] = 0; shared[0x133] = 14; } }
    }
    out("waiting:"); h_mode = 5; g_hit = 0; t0 = *tick; while (*tick - t0 < 200) ; out(" hits %u", g_hit); areas();
    for (b = 0; b < 3; b++) for (k = 0; k < 7; k++) for (dx = 0; dx < 4; dx++) {
        static const u16 ax[] = { 0x0201, 0x0202, 0x0203, 0x0204, 0x0205, 0xBF02, 0xBF03 };
        shared[0x132] = b == 0 ? 0xFF : b == 1 ? 0 : 3;
        set(ax[k], ax[k] >> 8 == 2 ? 0x0B0B : dx, 0x0C0C, dx); sprintf(t, "2f/%04x printer %u area %u", ax[k], dx, b); one(t, 0x2F);
        if (!g_hit) out("  ax %04x\n", g_out[AX]);
    }
    for (i = 0; i < sizeof(nm) / sizeof(nm[0]); i++) {
        strcpy(buf, nm[i]); memset(room, 0xEE, sizeof(room));
        set(0x1123, 0, 0, 0); g_in[SI] = (u16)buf; g_in[DI] = (u16)room;
        g_hit = 0; h_mode = 0; k = g_seq[4]; doint(0x2F);
        out("1123 \"%s\": hits %u passed on %u carry %u ax %04x room %02x %02x %02x\n", nm[i], g_hit, g_seq[4] - k, g_out[FL] & 1, g_out[AX], room[0], room[1], room[2]);
    }
    for (i = 0; i < 6; i++) {
        static const u16 ax[] = { 0x5D07, 0x5D08, 0x5D07, 0x5D08, 0x5D07, 0x5D09 }, d[] = { 0x5555, 1, 0x5555, 0x7702, 0x5555, 0 };
        set(ax[i], 0, 0, d[i]); g_hit = 0; h_mode = 0; doint(0x21);
        out("%04x dx %04x: carry %u dx %04x\n", ax[i], d[i], g_out[FL] & 1, g_out[DX]);
    }
    FLAGS['1'] &= ~0x10; FLAGS['3'] &= ~0x10;
}

/** @brief DOS idle, and the deadlines, by how deep in the redirector. */
static void idle(void)
{
    static const struct { int vec; u16 ax; } q[] = { { 0x2A, 0x8400 }, { 0x2A, 0x8434 }, { 0x2F, 0x1680 }, { 0x28, 0 } };
    u32 far *t = (u32 far *)(shared + 0x1C), far *ms = (u32 far *)(shared + 0x18), far *tick = (u32 far *)MK_FP(0x40, 0x6C), t0;
    char nm[40];
    int i, w, b, k;
    for (i = 0; i < 4; i++) for (w = 0; w < 3; w++) for (b = 0; b < 3; b++) {
        WAITING = w == 2 ? 0x80 : w; BUSY = b;
        sprintf(nm, "%x/%04x waiting %u busy %u", q[i].vec, q[i].ax, w, b);
        set(q[i].ax, 0x0B0B, 0x0C0C, 0x0D0D); one(nm, q[i].vec);
        out("  now %u\n", WAITING);
        if (g_hit) { h_mode = 3; WAITING = 1; set(q[i].ax, 0x0B0B, 0x0C0C, 0x0D0D); ret(nm, q[i].vec, 0x1234, 0x203); }
    }
    WAITING = 0;
    for (i = 0; i < 2; i++) for (b = 0; b < 4; b++) {
        BUSY = b; h_mode = 5; g_hit = 0;
        _disable(); t[i] = *ms + 100; _enable();
        t0 = *tick; while (*tick - t0 < 10) ;
        k = g_hit; t[i] = 0x7FFFFFFF; BUSY = 0;
        out("deadline %d busy %u: %s\n", i, b, k > 1 ? "again and again" : k ? "once" : "not");
    }
}

extern u16 getss(void);
#pragma aux getss = "mov ax, ss" value [ax];
static u16 e_n, e_al, e_ss, e_r[12], e_st[24], e_flag;
/** @brief INT 24h: noted, answered with e_al (a second one: fail). */
static void _interrupt _far crit24(union INTPACK r)
{
    u16 far *p = MK_FP(getss(), r.w.sp);
    u16 i;
    out("  [INT 24h ax %04x di %04x]\n", r.w.ax, r.w.di);
    if (!e_n) {
        e_r[0] = r.w.ax; e_r[1] = r.w.bx; e_r[2] = r.w.cx; e_r[3] = r.w.dx; e_r[4] = r.w.si; e_r[5] = r.w.di; e_r[6] = r.w.bp;
        e_r[7] = r.w.ds; e_r[8] = r.w.es; e_ss = getss(); e_flag = *(u16 far *)*(u32 far *)shared;
        for (i = 0; i < 24; i++) e_st[i] = p[i];
    }
    r.h.al = e_n++ ? 3 : e_al;
}

/** @brief The helper for critical errors, whose address the shared block
 *         has: entered from the handler with everything as it came. */
static void helper(void)
{
    static const char *nm[] = { "ax", "bx", "cx", "dx", "si", "di", "bp", "ds", "es" };
    void (_interrupt _far *was)() = _dos_getvect(0x24);
    u8 far *sda = *(u8 far * far *)shared;
    union REGS r;
    int i, k;
    _dos_setvect(0x24, crit24);
    for (i = 0; i < 8; i++) {
        /* (abort ends the program: back to it here) */
        static const u8 al[] = { 3, 0, 1, 1, 2, 3, 0, 1 };
        u32 far *end = (u32 far *)MK_FP(_psp, 0x0A), was_end = *end;
        u16 far *parent = (u16 far *)MK_FP(_psp, 0x16), was_parent = *parent;
        /* the helper finds AX BX CX DX SI DI BP DS ES above an IRET frame:
           eight of ours and the BX of the handler's stack; or all ours; or,
           on DOS's stack, the registers as they came */
        h_npush = i == 3 ? 16 : i > 4 ? 9 : 8;
        if (i == 4) { *end = (u32)ended; *parent = _psp; }
        e_n = 0; e_al = al[i]; g_hit = 0; h_mode = 7; h_next = *(u32 far *)(shared + 0x24);
        for (k = 0; k < 16; k++) h_push[k] = 0xA000 + k;
        set(i > 4 ? 0x3D00 : 0x3600, 0x0B0B, 0x0C0C, i > 4 ? (u16)p_z : 26);
        out("helper from %04x, %u words, answer %u\n", g_in[AX], h_npush, e_al);
        doint(0x21);
        if (i == 4) { *end = was_end; *parent = was_parent; _dos_setvect(0x24, crit24); /* (DOS put it back) */ g_out[BX] = g_out[DS] = 0; r.h.ah = 0x4D; intdos(&r, &r); out("  ended: %04x, parent %s\n", r.x.ax, *(u16 far *)(shared + 0x1C6) == _psp ? "kept" : "not"); }
        out("  back: ax %04x bx %04x cx %04x dx %04x si %04x di %04x bp %04x ds %s es %s carry %u, INT 24h %u times", g_out[AX], g_out[BX], g_out[CX],
            g_out[DX], g_out[SI], g_out[DI], g_out[BP], who(g_out[DS]), who(g_out[ES]), g_out[FL] & 1, e_n);
        for (k = 0; k < 9; k++) out(" %s %s", nm[k], who(e_r[k]));
        out(" ss %s flags %04x\n  stack", e_ss == myds ? "Pd" : "DOS", e_flag);
        for (k = 4; k < 20; k++) out(" %s", who(e_st[k]));
        out("\n  hits %u:", g_hit); entrylog();
        out("  now"); for (k = 0; k < 8; k++) out(" %02x", sda[k]);
        out("; 1e8: %x\n", *(u16 far *)(shared + 0x1C4));
        *indos = 0; sda[0] = 0;
    }
    _dos_setvect(0x24, was);
}

/** @brief What CHAINSEE.SYS /D, a kernel debugger's INT 68h, was asked while
 *         CONFIG.SYS loaded the driver. */
static void debugger(void)
{
    u16 far *p = g_seq + 16, n = *p++, i, k;
    out("INT 68h: %u calls\n", n);
    for (i = 0; i < n && i < 8; i++, p += 12) {
        out("  ax %04x", p[0]);
        if (p[0] >> 8 != 0x43) {
            out(" bx %04x cx %s dx %04x es %s \"", p[1], who(p[2]), p[3], who(p[6]));
            for (k = 0; k < 10 && ((u8 far *)(p + 7))[k]; k++) out("%c", ((u8 far *)(p + 7))[k]);
            out("\"");
        }
        out("\n");
    }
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
    if (r.x.bx == 0 && part[0] != 'r' && part[0] != 's') { out("no CHAINSEE.SYS\n"); return 1; }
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
    if (part[0] == 's') { changed(1); return 0; }
    if (part[0] == 'r') { changed(0); marks(); t_calls(); t_handler(); return 0; }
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
    /* 11, 12, 13: what the real-mode redirector sets: bit 0 the byte at 37h
       of the driver, bit 1 the lowest bit at 66h */
    if (part[1] & 1) shared[0x13] = 1;
    if (part[1] & 2) shared[0x42] |= 1;
    /* 14, 24, 34, 94: Z: and the open file flagged as the redirector does */
    if (part[1] & 4) { FLAGS[26] |= 1; if (h >= 0) FLAGS[sftno(h)] |= 4; }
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
    case 'a': debugger(); break;
    case 'b':           /* the network functions by number, all of them */
        { static u8 room[256]; char nm[8]; u16 k;
          for (k = 0; k < 512; k++) {
              sprintf(nm, "21/%04x", (k & 256 ? 0x5F00 : 0x5E00) | k & 255);
              set((k & 256 ? 0x5F00 : 0x5E00) | k & 255, 0, 0, (u16)room); g_in[SI] = g_in[DI] = (u16)room;
              one(nm, 0x21);
          } }
        break;
    case 'c': netdrive(); if (h >= 0) flagged(h); break;
    case 'd': printers(); break;
    case 'e': idle(); break;
    case 'f': netdrive(); helper(); break;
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
