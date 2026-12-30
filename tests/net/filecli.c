/**
 * @file filecli.c
 * @brief FILECLI.EXE, a test program (DOS): calls on files and directories by
 * a script, each with what came back, to compare network redirectors
 * (tests/net/netsrv.sh). SMBCLI.EXE (tests/apps/smbcli.c) is the like for Windows.
 *
 *   FILECLI SCRIPT          to standard output
 *
 * Numbers in hexadecimal, H a digit that names an open file:
 *   creat H PATH ATTR, new H PATH ATTR, open H PATH MODE, ext H PATH MODE ACTION ATTR, temp H PATH
 *   read H N, write H N SEED, cut H, seek H HOW OFF, close H, commit H, dup H H2
 *   lock H OFF N, unlock H OFF N, ftime H, sftime H DATE TIME, ioctl H, ioctld X
 *   attr PATH, chattr PATH A, del PATH, ren A B, md, rd, cd PATH, pwd X, true PATH
 *   dir PATTERN ATTR, count PATTERN ATTR, space X
 *   fill PATH TOTAL CHUNK SEED, sum PATH CHUNK
 *   fcbs PATTERN, fcbd PATTERN, fcbr A B, fcbo NAME
 *   net AX BX [S1 [S2]]     INT 21h or, for 11xx, 2Fh: DS:SI = DS:DX = S1, ES:DI = S2 (with room, shown)
 *   pinfo H LEVEL, pstate H, pset H STATE, peek H N, ptrans H N SEED OUT, pwait NAME MS,
 *   pcall NAME N SEED OUT MS  named pipes: INT 21h AX=5F32h to 5F38h
 *   rapc SERVER FN PDESC DDESC AUX ARGS   5F3Fh, as SMBCLI's
 *   svcs LEVEL SIZE, svc NAME DL          5F41h, 5F42h
 *   setup N TEXT, setmode N MODE, prn N   5E02h, 5E04h; 5E03h and 5E05h
 *   mmake NAME SIZE, minfo, mread MS, mdel, mwrite NAME TEXT CLASS   mailslots: 5F4Dh to 5F52h
 *   ncb K CMD L N LEN TO FROM   INT 5Ch: command block K (0 to 7); L, N: a session's and a name's number, or
 *                           =J: as in block J; TO, FROM: names, - none, +LEN a second buffer
 *   nwait K TICKS           what has become of it
 *   ncancel K J, nstat K    block K cancels J; the adapter's state in block K: version, names
 *   cds X, sft H            what is in DOS's tables
 *   sda FROM N              bytes of DOS's swappable data area
 *   sleep TICKS, mode M SCAN   in that video mode Ctrl+Alt+key is pressed (by the keyboard's
 *                           controller); then mode 3 again: has the pop-up come, or does it come late?
 */
#include <conio.h>
#include <dos.h>
#include <i86.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static union REGS r;
static struct SREGS s;
static char line[256], *w[12], buf[0x4100], text[2][160];
static int h[16], nw;

static unsigned long num(int i) { return i < nw ? strtoul(w[i], NULL, 16) : 0; }

static int is(const char *name) { return !strcmp(w[0], name); }

/** @brief INT 21h with r (DS and ES the program's own); says how it ended. @return an error? */
static int dos(void)
{
    static union REGS e;
    static struct SREGS es;
    segread(&s);
    s.es = s.ds;
    intdosx(&r, &r, &s);
    if (!r.x.cflag) { printf("ok"); return 0; }
    e = r;
    segread(&es);
    e.h.ah = 0x59;
    e.x.bx = 0;
    intdosx(&e, &e, &es);
    printf("error %x: %x/%x", r.x.ax, e.x.ax, e.h.bh);
    return 1;
}

static void pattern(char *to, unsigned n, unsigned long at, int seed)
{
    unsigned i;
    for (i = 0; i < n; i++) to[i] = (char)((at + i) * 7 + seed + (at + i >> 8));
}

static void bytes(const char *p, unsigned n)
{
    unsigned i;
    unsigned long sum = 0;
    if (n > 32) {
        for (i = 0; i < n; i++) sum = (sum << 1 | sum >> 31) + (unsigned char)p[i];
        printf(" %x bytes, sum %08lx", n, sum);
        return;
    }
    printf(" %x:", n);
    for (i = 0; i < n; i++) printf(" %02x", (unsigned char)p[i]);
}

static void dir(int show)
{
    static struct find_t f, all[2];
    unsigned e, n = 0;
    unsigned long sum = 0;
    char *p;
    (void)all;
    e = _dos_findfirst(w[1], (unsigned)num(2), &f);
    for (; !e; e = _dos_findnext(&f), n++) {
        if (show) printf("\n    %-12s %02x %08lx", f.name, f.attrib, f.size);
        for (p = f.name; *p; p++) sum = (sum << 3 | sum >> 29) + *p;
        sum += f.size;
    }
    printf("%s%x found, sum %08lx, then error %x", show ? "\n    " : "", n, sum, e);
}

/** @brief A name as an FCB has it: drive, 11 letters */
static void fcb(unsigned char *to, const char *name)
{
    memset(to, 0, 44);
    r.x.ax = 0x2900;
    r.x.si = (unsigned)name;
    r.x.di = (unsigned)to;
    segread(&s);
    s.es = s.ds;
    intdosx(&r, &r, &s);
}

static void fcbs(void)
{
    static unsigned char f[64], g[64], dta[64];
    int n = 0;
    fcb(f, w[1]);
    bdos(0x1A, (unsigned)dta, 0);
    if (is("fcbs")) {
        for (r.h.al = bdos(0x11, (unsigned)f, 0); !r.h.al && n < 100; r.h.al = bdos(0x12, (unsigned)f, 0), n++)
            printf("\n    %.11s %02x", dta + 1, dta[12]);
        printf("\n    %x found", n);
    } else if (is("fcbd")) {
        r.h.al = bdos(0x13, (unsigned)f, 0);
        printf("%x", r.h.al);
    } else if (is("fcbr")) {
        fcb(g, w[2]);
        memcpy(f + 17, g + 1, 11);
        r.h.al = bdos(0x17, (unsigned)f, 0);
        printf("%x", r.h.al);
    } else {
        r.h.al = bdos(0x0F, (unsigned)f, 0);
        printf("open %x, record %x, size %lx,", r.h.al, *(int *)(f + 14), *(long *)(f + 16));
        if (r.h.al) return;
        *(int *)(f + 14) = 16;
        r.h.al = bdos(0x14, (unsigned)f, 0);
        printf(" read %x", r.h.al);
        bytes((char *)dta, 16);
        r.h.al = bdos(0x10, (unsigned)f, 0);
        printf(", close %x", r.h.al);
    }
}

static void tables(int file)
{
    unsigned char far *lists, far *p;
    int i, n, size = _osmajor < 4 ? 0x35 : 0x3B;
    r.h.ah = 0x52;
    segread(&s);
    intdosx(&r, &r, &s);
    lists = MK_FP(s.es, r.x.bx);
    if (!file) {
        p = *(unsigned char far * far *)(lists + 0x16) + (w[1][0] - 'A') * (_osmajor < 4 ? 0x51 : 0x58);
        printf("\"%Fs\" %04x root %d", p, *(unsigned far *)(p + 0x43), *(unsigned far *)(p + 0x4F));
        return;
    }
    n = *((unsigned char far *)*(void far * far *)MK_FP(_psp, 0x34) + h[(int)num(1)]);
    p = *(unsigned char far * far *)(lists + 4);
    while (n >= *(int far *)(p + 4)) {
        n -= *(int far *)(p + 4);
        p = *(unsigned char far * far *)p;
    }
    p += 6 + n * size;
    for (i = 0; i < 0x2B; i++)
        if (i < 7 || i >= 0x11 && i < 0x19 || i >= 0x20) printf(" %02x", p[i]);
}

static unsigned char block[0x1100];

/** @brief INT 21h with ES = DS = ours; says how it ended. @return an error? */
static int call(void)
{
    segread(&s);
    s.es = s.ds;
    intdosx(&r, &r, &s);
    printf(r.x.cflag ? "error %u" : "ok", r.x.ax);
    return r.x.cflag;
}

static void hexes(const unsigned char *p, unsigned n)
{
    unsigned i;
    printf(" %x:", n);
    for (i = 0; i < n && i < 48; i++) printf(" %02x", p[i]);
}

static void pipes(void)
{
    unsigned char *d = block;
    memset(&r, 0, sizeof r);
    memset(d, 0, sizeof block);
    r.x.bx = h[(int)num(1) & 15];
    r.x.si = (unsigned)d;
    if (is("pstate")) { r.x.ax = 0x5F33; if (!call()) printf(" %04x", r.x.ax); }
    else if (is("pset")) { r.x.ax = 0x5F34; r.x.cx = (unsigned)num(2); call(); }
    else if (is("pinfo")) { r.x.ax = 0x5F32; r.x.dx = (unsigned)num(2); r.x.cx = 0x40; if (!call()) hexes(d, 0x14); }
    else if (is("peek")) {
        r.x.ax = 0x5F35;
        r.x.cx = (unsigned)num(2);
        if (!call()) { printf(" there %x, message %x, state %x,", r.x.cx, r.x.dx, r.x.di); hexes(d, r.x.bx); }
    } else if (is("ptrans")) {
        r.x.ax = 0x5F36;
        r.x.cx = (unsigned)num(2);
        r.x.dx = (unsigned)num(4);
        r.x.di = (unsigned)d + 0x800;
        pattern((char *)d, (unsigned)num(2), 0, (int)num(3));
        call();
        hexes(d + 0x800, r.x.cx < 0x800 ? r.x.cx : 0);
    } else if (is("pwait")) {
        r.x.ax = 0x5F38;
        r.x.bx = 0;
        r.x.cx = (unsigned)num(2);
        r.x.dx = (unsigned)strcpy((char *)d, w[1]);
        call();
    } else {
        r.x.ax = 0x5F37;
        *(unsigned long *)d = num(5);
        *(void far **)(d + 4) = d + 0x20;
        *(unsigned *)(d + 8) = (unsigned)num(4);
        *(void far **)(d + 10) = d + 0x800;
        *(unsigned *)(d + 14) = (unsigned)num(2);
        *(void far **)(d + 16) = d + 0x100;
        *(void far **)(d + 20) = strcpy((char *)d + 0x40, w[1]);
        pattern((char *)d + 0x100, (unsigned)num(2), 0, (int)num(3));
        call();
        printf(" count %x", *(unsigned *)(d + 0x20));
        hexes(d + 0x800, r.x.cx < 0x800 ? r.x.cx : 0);
    }
}

static void remote(void)
{
    unsigned char *d = block;
    unsigned at = 0x100, out = 0x1C0, i, n, k = 6, texts = 0x180;
    memset(d, 0, 0x200);
    memset(d + 0x200, 0xEE, sizeof block - 0x200);
    strcpy((char *)d, w[1]);
    strcpy((char *)d + 0x40, w[3]);
    strcpy((char *)d + 0x60, w[4][0] == '-' ? "" : w[4]);
    strcpy((char *)d + 0xA0, w[5][0] == '-' ? "" : w[5]);
    if (w[1][0] != '-') *(void far **)(d + at) = d;
    for (i = 0; w[3][i]; i++)
        switch (w[3][i]) {
        case 'W': at -= 2; *(unsigned *)(d + at) = (unsigned)num(k++); break;
        case 'D': at -= 4; *(unsigned long *)(d + at) = num(k++); break;
        case 'z': at -= 4; *(void far **)(d + at) = strcpy((char *)d + texts, w[k++]); texts += 0x18; break;
        case 'r': at -= 4; *(void far **)(d + at) = d + 0x400; break;
        case 's':
            at -= 4;
            *(void far **)(d + at) = d + 0x400;
            memset(d + 0x400, 0, 0x40);
            strcpy((char *)d + 0x400, w[k++]);
            d[0x40E] = 1;
            *(void far **)(d + 0x410) = strcpy((char *)d + 0x420, "a remark");
            break;
        case 'L': case 'T': at -= 2; *(unsigned *)(d + at) = (unsigned)num(k++); break;
        case 'e': case 'h': case 'i': case 'g': at -= 4; *(void far **)(d + at) = d + out; out += 4; break;
        }
    memset(&r, 0, sizeof r);
    r.x.ax = 0x5F3F;
    r.x.bx = (unsigned)d + 0x100;
    r.x.cx = (unsigned)num(2);
    r.x.si = (unsigned)d + 0x40;
    r.x.di = (unsigned)d + 0x60;
    r.x.dx = (unsigned)d + 0xA0;
    call();
    printf(" words");
    for (i = 0x1C0; i < out; i += 4) printf(" %x/%x", *(unsigned *)(d + i), *(unsigned *)(d + i + 2));
    printf(": ");
    for (i = sizeof block; i > 0x400 && d[i - 1] == 0xEE; i--) ;
    segread(&s);
    for (n = 0x400; n < i && n < 0x500; n++)
        if (n + 3 < i && *(unsigned *)(d + n + 2) == s.ds) {
            printf("<%x>", *(unsigned *)(d + n) - (unsigned)d - 0x400);
            n += 3;
        } else printf("%02x", d[n]);
}

static void mail(void)
{
    static unsigned slot;
    static char box[0x800];
    static struct { unsigned long ms; void far *text; } what;
    memset(&r, 0, sizeof r);
    r.x.bx = slot;
    if (is("mmake")) {
        r.x.ax = 0x5F4D;
        r.x.bx = 0x80;
        r.x.cx = (unsigned)num(2);
        r.x.si = (unsigned)w[1];
        r.x.di = (unsigned)box;
        if (!call()) slot = r.x.ax;
    } else if (is("minfo")) {
        r.x.ax = 0x5F4F;
        if (!call()) printf(" %x %x %x %x %x", r.x.ax, r.x.bx, r.x.cx, r.x.dx, r.x.si);
    } else if (is("mread")) {
        r.x.ax = 0x5F50;
        r.x.cx = (unsigned)num(1);
        r.x.di = (unsigned)block;
        if (!call()) hexes(block, r.x.ax);
    } else if (is("mdel")) {
        r.x.ax = 0x5F4E;
        call();
    } else {
        r.x.ax = 0x5F52;
        r.x.bx = (unsigned)num(3);
        r.x.cx = strlen(w[2]) + 1;
        r.x.dx = 1;
        r.x.si = (unsigned)w[1];
        r.x.di = (unsigned)&what;
        what.ms = 2000;
        what.text = w[2];
        call();
    }
}

static void others(void)
{
    static struct { char far *name; unsigned size; void far *to; } ask;
    memset(&r, 0, sizeof r);
    memset(block, 0, 128);
    if (is("svcs")) {
        r.x.ax = 0x5F41;
        r.x.bx = (unsigned)num(1);
        r.x.cx = (unsigned)num(2);
        r.x.di = (unsigned)block;
        if (!call()) { printf(" of %x came %x \"%s\" %x", r.x.cx, r.x.dx, block, *(unsigned *)(block + 16)); }
    } else if (is("svc")) {
        r.x.ax = 0x5F42;
        r.x.dx = (unsigned)num(2);
        ask.name = w[1];
        ask.size = 88;
        ask.to = block;
        r.x.bx = (unsigned)&ask;
        if (!call()) printf(" \"%s\" %x", block, *(unsigned *)(block + 16));
    } else if (is("setup")) {
        r.x.ax = 0x5E02;
        r.x.bx = (unsigned)num(1);
        r.x.cx = strlen(w[2]);
        r.x.si = (unsigned)w[2];
        call();
    } else if (is("setmode")) {
        r.x.ax = 0x5E04;
        r.x.bx = (unsigned)num(1);
        r.x.dx = (unsigned)num(2);
        call();
    } else {
        r.x.ax = 0x5E03;
        r.x.bx = (unsigned)num(1);
        r.x.di = (unsigned)block;
        if (!call()) printf(" %x \"%.64s\", ", r.x.cx, block);
        r.x.ax = 0x5E05;
        r.x.bx = (unsigned)num(1);
        if (!call()) printf(" mode %x", r.x.dx);
    }
}

static void net(void)
{
    int i, fl;
    memset(text, 0, sizeof text);
    for (i = 0; i < 2; i++)
        if (3 + i < nw) { strcpy(text[i], w[3 + i]); if (text[i][0] == '-') text[i][0] = 0; }
    if (nw > 5) strcpy(text[1] + strlen(text[1]) + 1, w[5]);
    memset(&r, 0, sizeof r);
    r.x.ax = (unsigned)num(1);
    r.x.bx = (unsigned)num(2);
    r.x.cx = sizeof text[1];
    r.x.si = r.x.dx = (unsigned)text[0];
    r.x.di = (unsigned)text[1];
    r.x.cflag = 1;
    segread(&s);
    s.es = s.ds;
    int86x((unsigned)num(1) >> 8 == 0x11 ? 0x2F : 0x21, &r, &r, &s);
    fl = r.x.cflag;
    printf("%s ax %x bx %x \"%s\" \"%s\"", fl ? "error" : "ok", r.x.ax, r.x.bx, text[0], text[1]);
}

static void netbios(void);

static void one(void)
{
    int f = (int)num(1) & 15, i;
    unsigned long at, all = 0, sum = 0;
    unsigned n;
    if (is("ncb") || is("nwait") || is("nstat") || is("ncancel")) { netbios(); return; }
    memset(&r, 0, sizeof r);
    if (is("creat") || is("new") || is("open") || is("ext") || is("temp")) {
        r.x.ax = is("creat") ? 0x3C00 : is("new") ? 0x5B00 : is("temp") ? 0x5A00 : 0x3D00 | (unsigned)num(3) & 0xFF;
        r.x.cx = is("open") ? 0 : (unsigned)num(3);
        r.x.dx = (unsigned)strcpy(buf, w[2]);
        if (is("temp")) r.x.cx = 0;
        if (is("ext")) { r.x.ax = 0x6C00; r.x.bx = (unsigned)num(3); r.x.dx = (unsigned)num(4); r.x.cx = (unsigned)num(5); r.x.si = (unsigned)buf; }
        if (!dos()) {
            h[f] = r.x.ax;
            if (is("ext")) printf(" cx %x", r.x.cx);
            if (is("temp")) printf(" %d letters", strlen(buf));
        }
    } else if (is("read") || is("write") || is("cut")) {
        n = (unsigned)num(2);
        if (n > 0x4000) n = 0x4000;
        r.h.ah = is("read") ? 0x3F : 0x40;
        r.x.bx = h[f];
        r.x.cx = n;
        r.x.dx = (unsigned)buf;
        if (is("write")) pattern(buf, n, 0, (int)num(3));
        if (!dos()) { if (is("read")) bytes(buf, r.x.ax); else printf(" %x", r.x.ax); }
    } else if (is("seek")) {
        at = num(3);
        r.x.ax = 0x4200 | (unsigned)num(2);
        r.x.bx = h[f];
        r.x.cx = at >> 16;
        r.x.dx = (unsigned)at;
        if (!dos()) printf(" %lx", (unsigned long)r.x.dx << 16 | r.x.ax);
    } else if (is("close") || is("commit")) {
        r.h.ah = is("close") ? 0x3E : 0x68;
        r.x.bx = h[f];
        dos();
    } else if (is("dup")) {
        r.h.ah = 0x45;
        r.x.bx = h[f];
        if (!dos()) h[(int)num(2) & 15] = r.x.ax;
    } else if (is("lock") || is("unlock")) {
        at = num(2);
        all = num(3);
        r.x.ax = is("lock") ? 0x5C00 : 0x5C01;
        r.x.bx = h[f];
        r.x.cx = at >> 16;
        r.x.dx = (unsigned)at;
        r.x.si = all >> 16;
        r.x.di = (unsigned)all;
        dos();
    } else if (is("ftime") || is("sftime")) {
        r.x.ax = is("ftime") ? 0x5700 : 0x5701;
        r.x.bx = h[f];
        r.x.dx = (unsigned)num(2);
        r.x.cx = (unsigned)num(3);
        if (!dos() && is("ftime")) printf(" %04x %04x", r.x.dx, r.x.cx);
    } else if (is("ioctl") || is("ioctld")) {
        r.x.ax = is("ioctl") ? 0x4400 : 0x4409;
        r.x.bx = is("ioctl") ? h[f] : w[1][0] - '@';
        if (!dos()) printf(" %04x", r.x.dx);
    } else if (is("attr") || is("chattr")) {
        r.x.ax = is("attr") ? 0x4300 : 0x4301;
        r.x.cx = (unsigned)num(2);
        r.x.dx = (unsigned)w[1];
        if (!dos() && is("attr")) printf(" %x", r.x.cx);
    } else if (is("del") || is("md") || is("rd") || is("cd")) {
        r.h.ah = is("del") ? 0x41 : is("md") ? 0x39 : is("rd") ? 0x3A : 0x3B;
        r.x.dx = (unsigned)w[1];
        dos();
    } else if (is("ren")) {
        r.h.ah = 0x56;
        r.x.dx = (unsigned)w[1];
        r.x.di = (unsigned)w[2];
        dos();
    } else if (is("pwd")) {
        r.h.ah = 0x47;
        r.h.dl = w[1][0] - '@';
        r.x.si = (unsigned)buf;
        if (!dos()) printf(" \"%s\"", buf);
    } else if (is("true")) {
        r.h.ah = 0x60;
        r.x.si = (unsigned)w[1];
        r.x.di = (unsigned)buf;
        if (!dos()) printf(" \"%s\"", buf);
    } else if (is("space")) {
        r.h.ah = 0x36;
        r.h.dl = w[1][0] - '@';
        intdos(&r, &r);
        printf("%s", r.x.ax == 0xFFFF ? "no such drive" : r.x.bx <= r.x.dx && r.x.ax && r.x.cx == 512 ? "ok" : "odd");
    } else if (is("dir") || is("count")) dir(is("dir"));
    else if (is("fill") || is("sum")) {
        int fill = is("fill"), hf;
        at = num(2);
        n = (unsigned)num(fill ? 3 : 2);
        r.h.ah = fill ? 0x3C : 0x3D;
        r.x.dx = (unsigned)w[1];
        if (dos()) return;
        hf = r.x.ax;
        for (;;) {
            unsigned got;
            if (fill && at < n) n = (unsigned)at;
            if (!n) break;
            if (fill) pattern(buf, n, all, (int)num(4));
            r.h.ah = fill ? 0x40 : 0x3F;
            r.x.bx = hf;
            r.x.cx = n;
            r.x.dx = (unsigned)buf;
            intdos(&r, &r);
            if (r.x.cflag) { printf(" error %x at %lx", r.x.ax, all); break; }
            if (!(got = r.x.ax)) break;
            all += got;
            at -= got;
            if (!fill) for (i = 0; i < got; i++) sum = (sum << 1 | sum >> 31) + (unsigned char)buf[i];
        }
        printf(" %lx bytes, sum %08lx, ", all, sum);
        r.h.ah = 0x3E;
        r.x.bx = hf;
        dos();
    } else if (!strncmp(w[0], "fcb", 3)) fcbs();
    else if (is("cds")) tables(0);
    else if (is("sft")) tables(1);
    else if (is("net")) net();
    else if (is("pcall") || is("ptrans") || is("pinfo") || is("pstate") || is("pset") || is("peek") || is("pwait")) pipes();
    else if (is("rapc")) remote();
    else if (w[0][0] == 'm' && !is("mode") && strcmp(w[0], "md")) mail();
    else if (is("svcs") || is("svc") || is("setup") || is("setmode") || is("prn")) others();
    else if (is("sda")) {
        unsigned char far *p;
        r.x.ax = 0x5D06;
        segread(&s);
        intdosx(&r, &r, &s);
        p = MK_FP(s.ds, r.x.si + (unsigned)num(1));
        for (i = 0; i < num(2); i++) printf("%s%02x", i % 16 ? " " : "\n    ", p[i]);
    } else if (is("sleep")) {
        unsigned long far *clock = MK_FP(0x40, 0x6C), from = *clock;
        while (*clock - from < num(1) && *clock >= from) ;
    } else if (is("mode")) {
        static unsigned char keys[] = { 0x1D, 0x38, 0, 0, 0xB8, 0x9D };
        unsigned long far *clock = MK_FP(0x40, 0x6C), from;
        int k, i;
        keys[2] = (unsigned char)num(2);
        keys[3] = keys[2] | 0x80;
        r.x.ax = (unsigned)num(1);
        int86(0x10, &r, &r);
        for (k = 0; k < 6; k++) {
            for (i = 0; i < 30000 && inp(0x64) & 2; i++) ;
            outp(0x64, 0xD2);
            for (i = 0; i < 30000 && inp(0x64) & 2; i++) ;
            outp(0x60, keys[k]);
            for (from = *clock; *clock - from < 3; ) ;
        }
        for (k = 0; k < 2; k++) {
            for (from = *clock; *clock - from < 20; ) int86(0x28, &r, &r);
            printf(" mode %x, shift %x;", *(unsigned char far *)MK_FP(0x40, 0x49), *(unsigned char far *)MK_FP(0x40, 0x17) & 15);
            if (!k) { r.x.ax = 3; int86(0x10, &r, &r); }
        }
    } else printf("?");
}

/** @brief No questions about errors: the call fails. */
static int far fail(unsigned a, unsigned b, unsigned far *c)
{
    (void)a; (void)b; (void)c;
    return _HARDERR_FAIL;
}

/* ---- NetBIOS ---- */

#define ROOM 0x900
static struct ncb {
    unsigned char command, result, session, number;
    char far *buffer;
    unsigned length;
    char to[16], name[16];
    unsigned char receive, send;
    void far *post;
    unsigned char adapter, done;
    char reserved[14];
} ncbs[8];
static char ncb_data[8][ROOM];

static void ncb_name(char *to, const char *from)
{
    int i;
    memset(to, 0, 16);
    if (*from == '-') return;
    for (i = 0; i < 15; i++) to[i] = *from ? *from++ : ' ';
}

static void ncb_result(struct ncb *n)
{
    unsigned char c = n->command & 0x7F;
    printf("%02x %02x", n->result, n->done);
    if (n->done == 0xFF || n->result && n->result != 6) return;
    if (c == 0x15 || c == 0x16 || c == 0x21 || c == 0x23 || c == 0x48) { printf(" len %x", n->length); bytes(ncb_data[n - ncbs] + (n->command == 0xC8 || n->command == 0x48 ? ROOM / 2 : 0), n->length); }
    if (c == 0x11 || c == 0x21 || c == 0x23) printf(" from %.15Fs", (char far *)n->to);
}

static void netbios(void)
{
    static unsigned long ticks;
    int k = (int)num(1);
    struct ncb *n = ncbs + k;
    unsigned long far *clock = MK_FP(0x40, 0x6C);
    if (is("nwait")) {
        for (ticks = *clock; n->done == 0xFF && *clock - ticks < num(2); ) int86(0x28, &r, &r);
        ncb_result(n);
        return;
    }
    if (is("nstat")) {
        struct { char head[58]; unsigned count; struct { char name[16]; unsigned char number, flags; } one[20]; } *t = (void *)ncb_data[k];
        int i;
        printf("version %02x %02x %02x %02x, names", t->head[6] & 255, t->head[7] & 255, t->head[8] & 255, t->head[9] & 255);
        for (i = 0; i < t->count && i < 20; i++) printf(" %.15s<%02x> %02x", t->one[i].name, t->one[i].name[15], t->one[i].flags & 0x87);
        return;
    }
    memset(n, 0, sizeof *n);
    memset(ncb_data[k], 0, ROOM);
    n->buffer = ncb_data[k];
    if (is("ncancel")) {
        n->command = 0x35;
        n->buffer = (char far *)&ncbs[num(2)];
    } else {
        n->command = (unsigned char)num(2);
        n->session = w[3][0] == '=' ? ncbs[w[3][1] - '0'].session : (unsigned char)num(3);
        n->number = w[4][0] == '=' ? ncbs[w[4][1] - '0'].number : (unsigned char)num(4);
        n->length = (unsigned)num(5);
        if ((n->command & 0x7F) != 0x15 && (n->command & 0x7F) != 0x16) pattern(ncb_data[k], n->length, 0, n->command & 0x7F);
        if (w[6][0] == '+') {
            *(unsigned *)n->to = (unsigned)strtoul(w[6] + 1, NULL, 16);
            *(char far **)(n->to + 2) = ncb_data[k] + ROOM / 2;
            if ((n->command & 0x7F) != 0x48) pattern(ncb_data[k] + ROOM / 2, *(unsigned *)n->to, n->length, n->command & 0x7F);
        } else ncb_name(n->to, w[6]);
        ncb_name(n->name, w[7]);
        n->adapter = (unsigned char)(nw > 8 ? num(8) : 0);
    }
    r.x.ax = 0x100;
    r.x.bx = (unsigned)n;
    segread(&s);
    s.es = s.ds;
    int86x(0x5C, &r, &r, &s);
    if (n->command & 0x80 && n->done == 0xFF) printf("waits"); else ncb_result(n);
}

int main(int argc, char **argv)
{
    static char copy[256];
    FILE *f;
    char *p;
    _harderr(fail);
    if (argc < 2 || !(f = fopen(argv[1], "r"))) return 1;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!*line || *line == '#') continue;
        printf("%s: ", line);
        strcpy(copy, line);
        for (nw = 0, p = strtok(copy, " "); p && nw < 12; p = strtok(NULL, " ")) w[nw++] = p;
        one();
        printf("\n");
        fflush(stdout);
        r.h.ah = 0x68;                  /* (what is written stays, whatever comes next) */
        r.x.bx = 1;
        intdos(&r, &r);
    }
    return 0;
}
