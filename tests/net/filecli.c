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
 *   cds X, sft H            what is in DOS's tables
 *   sleep TICKS
 */
#include <dos.h>
#include <i86.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static union REGS r;
static struct SREGS s;
static char line[256], *w[8], buf[0x4100], text[2][160];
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

static void one(void)
{
    int f = (int)num(1) & 15, i;
    unsigned long at, all = 0, sum = 0;
    unsigned n;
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
    else if (is("sleep")) {
        unsigned long far *clock = MK_FP(0x40, 0x6C), from = *clock;
        while (*clock - from < num(1) && *clock >= from) ;
    } else printf("?");
}

/** @brief No questions about errors: the call fails. */
static int far fail(unsigned a, unsigned b, unsigned far *c)
{
    (void)a; (void)b; (void)c;
    return _HARDERR_FAIL;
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
        for (nw = 0, p = strtok(copy, " "); p && nw < 8; p = strtok(NULL, " ")) w[nw++] = p;
        one();
        printf("\n");
        fflush(stdout);
    }
    return 0;
}
