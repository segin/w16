/**
 * @file wdprobe.c
 * @brief WDCTRL's real-mode initialisation, run by the WIN386 loader
 *        before protected mode: whether the first two hard disks are on a
 *        WD1003-compatible controller w16's WDCTRL (win386/vxd/wdctrl.c)
 *        can drive itself. Its answer is WDCTRL's reference data
 *        (Sys_Critical_Init's EDX).
 *
 * In order:
 * - a /D:F switch on WIN386's command line, or [386Enh] 32BitDiskAccess
 *   off (the default), leaves WDCTRL out without a word; WDCTRLDISABLE=
 *   in the environment (1, Y or T) leaves it out with a message and a key;
 *   WDCTRLDEBUG= (1, Y or T) breaks (INT 3) first;
 * - [386Enh] WDCtrlDrive0 / WDCtrlDrive1 on take those drives as they are,
 *   unchecked (WDCtrlAltStatus0 / 1: their alternate status port, 3F6h);
 * - else: the BIOS's hard disk count (INT 13h 08h); on a Compaq
 *   ("03COMPAQ" at F000:FFE8h) whose CMOS 1Bh is set, CMOS 0Eh bits 5-6
 *   must not both be clear; QEMM386's stealth (its API 1E00h, CL); the
 *   disks quiet (INT 2Fh 1607h, device 0010h, CX 1; a sector read from
 *   each, DOS's buffers flushed, InDOS raised, two timer ticks); DOS's INT
 *   13h handlers (INT 2Fh AH=13h) exchanged for a trap of w16's own for
 *   the checks (a call to it is fatal), the BIOS's must be in ROM (A000h
 *   up) unless a driver answers 1607h CX 3 with CX 0 (or QEMM's stealth
 *   has it); IRQ 14 unmasked; the controller idle (1F7h & F9h == 50h);
 * - for each disk (80h: INT 41h's table, 81h: INT 46h's): the BIOS's
 *   geometry (08h) that of its table (heads, sectors, cylinders less 2 or
 *   3: phases 0-3), and three sectors (1/1/1, sector 503, near the end)
 *   read by the BIOS (phase 4), the controller's registers after it as a
 *   WD1003's (phases 5-10: error 0, count 0, the sector, the cylinder,
 *   the drive and head with A0h, the status), then read again straight
 *   from the controller (polling: the alternate status port first) and
 *   compared;
 * - the trap taken out, InDOS lowered, 1607h CX 2.
 * EDX: bit 0 drive 80h, bit 1 81h, bits 2-3 their alternate status ports.
 * A disk none passes: "validation failed at phase pp, vv" (vv the value
 * found), a key, WDCTRL left out.
 *
 * Observed under Windows 3.1 on QEMU's PC (SeaBIOS reads by LBA, so its
 * controller holds the next sector's LBA, 30h, where a WD1003 has the
 * sector number: tests/fastdisk.sh): "The Microsoft Windows 32-bit disk
 * driver (WDCTRL) validation failed at" / "phase 07, 30" / "" / "To
 * continue starting Windows without using the 32-bit" / "disk driver,
 * press any key.", and Windows then started; with WDCtrlDrive0=on the
 * disk was taken unchecked. UNVERIFIED: the other messages' wording (w16's
 * own), the second number of phases other than 7, the fatal errors'.
 * The rest follows a clean-room behavioural specification of Windows
 * 3.1's WDCTRL. Sources: the WD1003 / AT task file (ports 1F0h-1F7h,
 * 3F6h), IBM's INT 13h and fixed disk parameter table, the Windows 3.1
 * DDK (INT 2Fh 1607h, BlockDev_API_Hw_Detect_Start/End, Int13 chain
 * check), MS-DOS's INT 2Fh AH=13h and INT 21h AH=34h.
 */
#include <dos.h>
#include <conio.h>
#include <string.h>
#include <i86.h>
#include <stdlib.h>

char __far *ini_386_value(const char *key);    /* ldr.c */
void text_mode_once(void);                      /* ldr.c */
struct r13 { unsigned ax, bx, cx, dx, es; };
extern unsigned __cdecl far13(struct r13 *r, unsigned off, unsigned seg);   /* ldrasm.asm */

#define ABORT 0x8001u                   /* leave WDCTRL out, the message said */

/** QEMM386's API 1E00h (its stealth: CL nonzero) */
static unsigned char qemm_1e(void __far *api);
#pragma aux qemm_1e = "push bp" "push dx" "push bx" "mov bp, sp" "mov ax, 1E00h" \
    "xor cx, cx" "call dword ptr [bp]" "add sp, 4" "pop bp" \
    parm [dx bx] value [cl] modify [ax bx cx dx si di es];
static void int3(void);
#pragma aux int3 = "int 3" modify exact [];

static unsigned char buf1[512], buf2[512];
static unsigned bios_off, bios_seg;     /* the BIOS's INT 13h (2Fh AH=13h's ES:BX) */
static unsigned dos_dx, dos_ds;         /* DOS's own (DS:DX) */
static int hooked;
static unsigned char __far *indos;

/** @brief Writes to the console (DOS, handle 1). */
static void say(const char *s)
{
    union REGS r;
    struct SREGS sr;
    text_mode_once();
    segread(&sr);
    r.h.ah = 0x40;
    r.x.bx = 1;
    r.x.cx = strlen(s);
    r.x.dx = (unsigned)s;
    intdosx(&r, &r, &sr);
}

/** @brief Waits for a key (INT 16h). */
static void key(void)
{
    union REGS r;
    r.h.ah = 0;
    int86(0x16, &r, &r);
}

/** @brief Says s and waits for a key: WDCTRL left out. */
static unsigned refuse(const char *s)
{
    say(s);
    key();
    say("\r\n");
    return ABORT;
}

static int on_ini(const char *k)
{
    char __far *q = ini_386_value(k);
    return q && (*q == '1' || *q == 'y' || *q == 'Y' || *q == 't' || *q == 'T' ||
                 ((*q == 'o' || *q == 'O') && (q[1] == 'n' || q[1] == 'N')));
}

/** @brief An environment variable (NAME=) starting with 1, Y or T. */
static int on_env(unsigned envseg, const char *name)
{
    char __far *e = MK_FP(envseg, 0);
    unsigned n = strlen(name);
    while (*e) {
        if (!_fmemicmp(e, name, n) && e[n] == '=') {
            char c = e[n + 1];
            return c == '1' || c == 'y' || c == 'Y' || c == 't' || c == 'T';
        }
        while (*e) e++;
        e++;
    }
    return 0;
}

/** @brief A /D: switch on WIN386's command line with an F in it. */
static int switch_df(void)
{
    unsigned char __far *t = MK_FP(_psp, 0x80);
    unsigned n = t[0], i;
    for (i = 1; i + 2 <= n; i++)
        if (t[i] == '/' && (t[i + 1] | 0x20) == 'd' && t[i + 2] == ':') {
            for (i += 3; i <= n && t[i] != ' ' && t[i] != '/' && t[i] != '\r'; i++)
                if ((t[i] | 0x20) == 'f') return 1;
        }
    return 0;
}

static void hexbyte(char *p, unsigned v)
{
    p[0] = "0123456789ABCDEF"[(v >> 4) & 15];
    p[1] = "0123456789ABCDEF"[v & 15];
}

/** @brief The trap DOS's INT 13h handlers point at during the checks:
 *  nothing may call INT 13h now. */
static void __interrupt __far trap(void)
{
    say("\r\nw16's 32-bit disk driver (WDCTRL): a program used the disk while"
        " it was being checked.\r\nThe system has been halted.\r\n");      /* UNVERIFIED */
    for (;;) { _disable(); }
}

static void fatal(int n)
{
    static char m[] = "\r\nw16's 32-bit disk driver (WDCTRL): fatal error #0 checking the"
                      " hard disk.\r\nThe system has been halted.\r\n";    /* UNVERIFIED */
    m[strlen("\r\nw16's 32-bit disk driver (WDCTRL): fatal error #")] = (char)('0' + n);
    say(m);
    for (;;) { _disable(); }
}

/** @brief INT 2Fh AH=13h: DOS's INT 13h handlers set to DS:DX and ES:BX,
 *  the old ones back. */
static void swap13(unsigned *dx, unsigned *ds, unsigned *bx, unsigned *es)
{
    union REGS r;
    struct SREGS sr;
    segread(&sr);
    r.h.ah = 0x13;
    r.x.dx = *dx;
    sr.ds = *ds;
    r.x.bx = *bx;
    sr.es = *es;
    int86x(0x2F, &r, &r, &sr);
    *dx = r.x.dx;
    *ds = sr.ds;
    *bx = r.x.bx;
    *es = sr.es;
}

static void bcast(unsigned cx, unsigned *out)
{
    union REGS r;
    r.x.ax = 0x1607;
    r.x.bx = 0x0010;
    r.x.cx = cx;
    int86(0x2F, &r, &r);
    if (out) *out = r.x.cx;
}

static unsigned long ticks(void)
{
    return *(unsigned long __far *)MK_FP(0x40, 0x6C);
}

/** @brief Waits for the controller (13 ticks at most): BSY clear and DRQ
 *  set. @return 0 ready, 1 timeout, 2 error */
static int wait_drq(unsigned port)
{
    unsigned long t0 = ticks();
    unsigned s;
    _enable();
    for (;;) {
        s = inp(port);
        if (!(s & 0x80)) {
            if (s & 0x01) return 2;
            if (s & 0x08) return 0;
        }
        if (ticks() - t0 > 13) return 1;
    }
}

/**
 * @brief Checks one disk.
 * @param d the drive (80h, 81h)
 * @param alt set to 1 if its alternate status port served
 * @param phase the phase it failed at, @param val the value seen
 * @return nonzero if it passed
 */
static int check_drive(unsigned d, int *alt, unsigned *phase, unsigned *val)
{
    unsigned char __far *f;
    unsigned long v = *(unsigned long __far *)MK_FP(0, d == 0x80 ? 0x104 : 0x118);
    unsigned cyls, heads, spt, precomp, ctrl, pass, c, h, s, cyl, i, n;
    unsigned altok = 1, w;
    struct r13 r;
    unsigned __far *wp;
    f = MK_FP((unsigned)(v >> 16), (unsigned)v);
    cyls = *(unsigned __far *)f;
    heads = f[2];
    precomp = *(unsigned __far *)(f + 5);
    ctrl = f[8];
    spt = f[0x0E];
    *alt = 0;
    memset(&r, 0, sizeof r);
    r.ax = 0x0800;
    r.dx = d;
    if (far13(&r, bios_off, bios_seg) & 1) { *phase = 0; *val = r.ax >> 8; return 0; }
    if (((r.dx >> 8) & 0xFF) + 1 != heads) { *phase = 1; *val = ((r.dx >> 8) + 1) & 0xFF; return 0; }
    if ((r.cx & 0x3F) != spt) { *phase = 2; *val = r.cx & 0x3F; return 0; }
    cyl = ((r.cx & 0xC0) << 2) | (r.cx >> 8);
    if (cyl != cyls - 2 && cyl != cyls - 3) { *phase = 3; *val = cyl & 0xFF; return 0; }
    for (pass = 0; pass < 3; pass++) {
        if (pass == 0) { c = 1; h = 1; s = 1; }
        else if (pass == 1) { s = 503 % spt + 1; n = 503 / spt; h = n % heads; c = n / heads; }
        else { c = cyls - (cyls >> 3); h = heads - 1; s = spt - 1; }
        r.ax = 0x0201;
        r.cx = ((c & 0xFF) << 8) | ((c >> 2) & 0xC0) | s;
        r.dx = (h << 8) | d;
        r.bx = (unsigned)buf1;
        r.es = FP_SEG((void __far *)buf1);
        if (far13(&r, bios_off, bios_seg) & 1) { *phase = 4; *val = r.ax >> 8; return 0; }
        if ((n = inp(0x1F1)) != 0) { *phase = 5; *val = n; return 0; }
        if ((n = inp(0x1F2)) != 0) { *phase = 6; *val = n; return 0; }
        if ((n = inp(0x1F3)) != s) { *phase = 7; *val = n; return 0; }
        n = (inp(0x1F5) << 8) | inp(0x1F4);
        if (n != c) { *phase = 8; *val = n & 0xFF; return 0; }
        if ((n = inp(0x1F6)) != (0xA0 | ((d & 1) << 4) | h)) { *phase = 9; *val = n; return 0; }
        if (((n = inp(0x1F7)) & 0xF9) != 0x50) { *phase = 10; *val = n; return 0; }
        /* the same sector straight from the controller, IRQ 14 masked */
        outp(0xA1, inp(0xA1) | 0x40);
        outp(0x3F6, ctrl);
        outp(0x1F1, precomp == 0xFFFF ? 0 : precomp >> 2);
        outp(0x1F2, 1);
        outp(0x1F3, s);
        outp(0x1F4, c & 0xFF);
        outp(0x1F5, c >> 8);
        outp(0x1F6, 0xA0 | ((d & 1) << 4) | h);
        outp(0x1F7, 0x20);
        w = 1;
        if (altok) {
            w = wait_drq(0x3F6);
            if (w == 0) inp(0x1F7);     /* (the interrupt's request cleared) */
            else altok = 0;
        }
        if (w) {
            w = wait_drq(0x1F7);
            if (w == 1) fatal(1);
            if (w == 2) fatal(2);
        }
        wp = (unsigned __far *)buf2;
        for (i = 0; i < 256; i++) wp[i] = inpw(0x1F0);
        if (memcmp(buf1, buf2, 512)) fatal(3);
        outp(0xA1, inp(0xA1) & ~0x40);
    }
    *alt = altok;
    return 1;
}

/**
 * @brief WDCTRL's real-mode initialisation.
 * @param win_ver the WIN386 version (030Ah)
 * @param ref its EDX: the drives taken
 * @return 0 load it, 8001h leave it out (anything said already)
 */
unsigned wdctrl_rm_init(unsigned long win_ver, unsigned long *ref)
{
    unsigned envseg = *(unsigned __far *)MK_FP(_psp, 0x2C);
    unsigned bl = 0, ndrives, k, maxd, cur, qemm = 0, cx, phase[2], val[2], ok = 0, i;
    int alt;
    union REGS r;
    struct SREGS sr;
    struct r13 b;
    unsigned dx, ds, bx, es;
    unsigned char __far *rom;

    *ref = 0;
    if (win_ver < 0x030A) return refuse("w16's 32-bit disk driver (WDCTRL) needs a newer WIN386.\r\n");
    if (switch_df()) return ABORT;
    if (on_env(envseg, "WDCTRLDISABLE"))
        return refuse("w16's 32-bit disk driver (WDCTRL) is disabled (WDCTRLDISABLE).\r\n"
                      "To continue starting w16 without it, press any key.");     /* UNVERIFIED */
    if (on_env(envseg, "WDCTRLDEBUG")) int3();
    if (!on_ini("32BitDiskAccess")) return ABORT;
    if (on_ini("WDCtrlDrive0")) bl |= 1;
    if (on_ini("WDCtrlDrive1")) bl |= 2;
    if (bl) {
        if (on_ini("WDCtrlAltStatus0")) bl |= 4;
        if (on_ini("WDCtrlAltStatus1")) bl |= 8;
        *ref = bl;
        return 0;
    }

    r.x.ax = 0x0800;
    r.x.dx = 0x80;
    int86(0x13, &r, &r);
    if (r.x.cflag)
        return refuse("w16's 32-bit disk driver (WDCTRL): no hard disk found.\r\n"
                      "To continue starting w16 without it, press any key.");     /* UNVERIFIED */
    ndrives = r.h.dl;
    rom = MK_FP(0xF000, 0xFFE8);
    if (!_fmemcmp(rom, "03COMPAQ", 8)) {
        outp(0x70, 0x1B);
        if (inp(0x71)) {
            outp(0x70, 0x0E);
            if (!(inp(0x71) & 0x60)) { phase[0] = val[0] = 0xFF; goto failed; }
        }
    }
    {
        /* QEMM386's stealth: its API (IOCTL read of the device), 1E00h */
        unsigned h;
        static unsigned long api;
        segread(&sr);
        r.x.ax = 0x3D00;
        r.x.dx = (unsigned)"QEMM386$";
        intdosx(&r, &r, &sr);
        if (!r.x.cflag) {
            h = r.x.ax;
            r.x.ax = 0x4402;
            r.x.bx = h;
            r.x.cx = 4;
            r.x.dx = (unsigned)&api;
            intdosx(&r, &r, &sr);
            k = r.x.cflag;
            r.h.ah = 0x3E;
            r.x.bx = h;
            intdos(&r, &r);
            if (!k && api) qemm = qemm_1e((void __far *)api) != 0;
        }
    }

    bcast(1, NULL);
    /* a sector from each disk, DOS's buffers flushed, InDOS raised */
    segread(&sr);
    for (k = 0; k < (ndrives != 1 ? 2u : 1u); k++) {
        r.x.ax = 0x0201;
        r.x.cx = 1;
        r.x.dx = 0x80 + k;
        r.x.bx = (unsigned)buf1;
        sr.es = sr.ds;
        int86x(0x13, &r, &r, &sr);
    }
    r.h.ah = 0x19;
    intdos(&r, &r);
    cur = r.h.al;
    r.h.ah = 0x0E;
    r.h.dl = (unsigned char)cur;
    intdos(&r, &r);
    maxd = r.h.al;
    for (k = 2; k < maxd; k++) {
        r.h.ah = 0x0E;
        r.h.dl = (unsigned char)k;
        intdos(&r, &r);
        r.h.ah = 0x0D;
        intdos(&r, &r);
    }
    r.h.ah = 0x0E;
    r.h.dl = (unsigned char)cur;
    intdos(&r, &r);
    segread(&sr);
    r.h.ah = 0x34;
    intdosx(&r, &r, &sr);
    indos = MK_FP(sr.es, r.x.bx);
    (*indos)++;
    {
        unsigned long t = ticks();
        _enable();
        while (ticks() - t < 2) ;
    }

    dx = bx = FP_OFF(trap);
    ds = es = FP_SEG(trap);
    swap13(&dx, &ds, &bx, &es);
    hooked = 1;
    dos_dx = dx; dos_ds = ds;
    bios_off = bx; bios_seg = es;
    if (ds == FP_SEG(trap) && dx == FP_OFF(trap)) {
        /* (no INT 2Fh AH=13h: nothing exchanged) */
        hooked = 0;
        (*indos)--;
        bcast(2, NULL);
        return refuse("w16's 32-bit disk driver (WDCTRL) needs MS-DOS 3.3 or later"
                      " (INT 2Fh 13h).\r\nTo continue starting w16 without it, press any key.");
    }
    if (bios_seg < 0xA000) {
        bcast(3, &cx);
        if (!(cx == 0 || (bios_seg == dos_ds && qemm))) {
            dx = dos_dx; ds = dos_ds; bx = bios_off; es = bios_seg;
            swap13(&dx, &ds, &bx, &es);
            hooked = 0;
            (*indos)--;
            bcast(2, NULL);
            return refuse("w16's 32-bit disk driver (WDCTRL) cannot be used: software it does"
                          " not know (or a virus)\r\nhas the hard disk's BIOS interrupt.\r\n"
                          "To continue starting w16 without it, press any key.");   /* UNVERIFIED */
        }
    }
    if (inp(0xA1) & 0x40) {
        dx = dos_dx; ds = dos_ds; bx = bios_off; es = bios_seg;
        swap13(&dx, &ds, &bx, &es);
        (*indos)--;
        bcast(2, NULL);
        return refuse("w16's 32-bit disk driver (WDCTRL): the hard disk's interrupt (IRQ 14)"
                      " is masked.\r\nTo continue starting w16 without it, press any key.");
    }
    if (((k = inp(0x1F7)) & 0xF9) != 0x50) {
        static char m[] = "w16's 32-bit disk driver (WDCTRL): the hard disk controller is not"
                          " compatible (status xx).\r\nTo continue starting w16 without it,"
                          " press any key.";
        char *p = strstr(m, "xx");
        hexbyte(p, k);
        dx = dos_dx; ds = dos_ds; bx = bios_off; es = bios_seg;
        swap13(&dx, &ds, &bx, &es);
        (*indos)--;
        bcast(2, NULL);
        return refuse(m);
    }

    for (i = 0; i < 2 && i < ndrives; i++) {
        if (check_drive(0x80 + i, &alt, &phase[i], &val[i]))
            ok |= (1 << i) | (alt ? 4 << i : 0);
    }
    dx = dos_dx; ds = dos_ds; bx = bios_off; es = bios_seg;
    swap13(&dx, &ds, &bx, &es);
    (*indos)--;
    bcast(2, NULL);
    if (ok & 3) {
        *ref = ok;
        return 0;
    }
failed:
    {
        static char m[] = "The w16 32-bit disk driver (WDCTRL) validation failed at\r\n"
                          "phase pp, vv\r\n\r\n"
                          "To continue starting w16 without using the 32-bit\r\n"
                          "disk driver, press any key.";
        char *p = strstr(m, "pp, vv");
        hexbyte(p, phase[0]);
        hexbyte(p + 4, val[0]);
        return refuse(m);
    }
}
