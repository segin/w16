/**
 * @file xmprobe.c
 * @brief XMPROBE.EXE: an XMS driver asked for everything it does
 *        (tests/himem.sh, boot case himem): the interrupts, every
 *        function with good and bad requests, the handle table, copying
 *        in all directions, and copying under a fast timer whose handler
 *        switches A20 off. All to XMPROBE.LOG; handles are printed as
 *        their number in the handle table, so that two drivers' logs
 *        compare. (OpenWatcom 16-bit DOS, small model; needs a 386)
 */
#include <conio.h>
#include <dos.h>
#include <i86.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;

#pragma pack(push, 1)
/** @brief The registers for a call and as they came back (xmasm.asm). */
struct regs { u32 eax, ebx, ecx, edx, esi, edi, ebp; u16 ds, es, fl; } r;
/** @brief What function 0Bh is told. */
struct mv { u32 len; u16 from; u32 foff; u16 to; u32 toff; } m;
#pragma pack(pop)
u16 rds, ticks, spoil;
void far *entry;
void (interrupt far *oldtick)();
extern void doxms(void);
extern void doint(int n);
extern void interrupt far tick();

static FILE *lg;
static u8 far *table;           /* the handle table, 0 without one */
static u16 nhand;
static u8 far *big;             /* 48 KB of conventional memory */
static u16 hs[200];

static u16 seen[8], nseen;      /* handles met */
/** @brief A handle as the how manieth of those met (H1...), anything else as it is. */
static const char *num(u16 h)
{
    static char t[8];
    u16 i;
    for (i = 0; i < nseen; i++) if (seen[i] == h && h) { sprintf(t, "H%u", i + 1); return t; }
    sprintf(t, "%04X", h);
    return t;
}
/** @brief Meet a handle. */
static void meet(u16 h)
{
    u16 i;
    for (i = 0; i < nseen && seen[i] != h; i++) ;
    if (i == nseen && nseen < 8 && h) seen[nseen++] = h;
}

/** @brief One call: AH fn, DX and BX as given; the rest marked, to see what changes. */
static u8 fn_;
static u16 call(u8 fn, u16 dx, u16 bx)
{
    fn_ = fn;
    r.eax = 0xA1A20000UL | (u16)(fn << 8);
    r.ebx = 0xB1B20000UL | bx;
    r.ecx = 0xC1C2C3C4UL;
    r.edx = 0xD1D20000UL | dx;
    r.esi = 0x51525354UL; r.edi = 0x61626364UL; r.ebp = 0x71727374UL;
    rds = FP_SEG(&m);
    doxms();
    return (u16)r.eax;
}

/** @brief The answer: AX, BX, DX, and what else changed. */
static void show(const char *what)
{
    fprintf(lg, "%-28s ax=%04X", what, (u16)r.eax);
    if (fn_ == 0x0C && (u16)r.eax || fn_ == 0x0E && (u16)r.eax) fprintf(lg, " bx=%04X", (u16)r.ebx);
    else if (fn_ != 0x8E || !(u16)r.eax) fprintf(lg, " bl=%02X", (u8)r.ebx);
    else fprintf(lg, " bh=%02X", (u8)(r.ebx >> 8));
    fprintf(lg, " dx=%s", num((u16)r.edx));
    if (r.eax >> 16 != 0xA1A2) fprintf(lg, " eaxh=%04X", (u16)(r.eax >> 16));
    if (r.ebx >> 16 != 0xB1B2) fprintf(lg, " ebxh=%04X", (u16)(r.ebx >> 16));
    if (r.edx >> 16 != 0xD1D2) fprintf(lg, " edxh=%04X", (u16)(r.edx >> 16));
    if (r.esi != 0x51525354UL || r.edi != 0x61626364UL || r.ebp != 0x71727374UL) fprintf(lg, " SI/DI/BP CHANGED");
    if (r.ds != rds) fprintf(lg, " DS CHANGED");
    if (!(r.fl & 0x200)) fprintf(lg, " INTERRUPTS OFF");
    if (r.fl & 0x400) fprintf(lg, " DIRECTION");
    if (r.ecx != 0xC1C2C3C4UL) fprintf(lg, " #ecx=%08lX", r.ecx);
    fprintf(lg, "\n");
}

/** @brief Call and show. */
static u16 ask(const char *what, u8 fn, u16 dx, u16 bx)
{
    u16 a = call(fn, dx, bx);
    show(what);
    return a;
}

/** @brief Allocate; the handle, shown by its number. */
static u16 get(const char *what, u16 kb)
{
    u16 h;
    call(9, kb, 0);
    h = (u16)r.edx;
    if ((u16)r.eax) meet(h);
    show(what);
    return (u16)r.eax ? h : 0;
}

/** @brief The handle table's entries that are free or used. */
static void dump(const char *what)
{
    u16 i, none = 0;
    fprintf(lg, "-- %s\n", what);
    if (!table) return;
    for (i = 0; i < nhand; i++) {
        u8 far *e = table + i * 10;
        if (e[0] != 1 && e[0] != 2) { none++; continue; }
        fprintf(lg, "#  %2u: %u locks %u at %lu size %lu\n", i + 1, e[0], e[1], *(u32 far *)(e + 2), *(u32 far *)(e + 6));
    }
    fprintf(lg, "#  not in use: %u\n", none);
}

/** @brief Move, and the answer. */
static u16 move(u32 len, u16 from, u32 foff, u16 to, u32 toff)
{
    m.len = len; m.from = from; m.foff = foff; m.to = to; m.toff = toff;
    r.eax = 0x0B00; r.ebx = 0xB1B20000UL; r.ecx = 0xC1C2C3C4UL; r.edx = 0xD1D20000UL;
    r.esi = 0x51520000UL | FP_OFF(&m); r.edi = 0x61626364UL; r.ebp = 0x71727374UL;
    rds = FP_SEG(&m);
    doxms();
    return (u16)r.eax;
}
static void moves(const char *what, u32 len, u16 from, u32 foff, u16 to, u32 toff)
{
    move(len, from, foff, to, toff);
    fprintf(lg, "%-28s ax=%04X bl=%02X dx=%04X%s\n", what, (u16)r.eax, (u8)r.ebx, (u16)r.edx,
            r.ecx != 0xC1C2C3C4UL || (r.esi >> 16) != 0x5152 || r.edi != 0x61626364UL || r.ebp != 0x71727374UL || !(r.fl & 0x200) ? " CHANGED" : "");
}

/** @brief A pattern that no two places have in common for long. */
static u8 pat(u32 at) { return (u8)(at * 7 + (at >> 8) * 13 + (at >> 16) * 29); }

/** @brief Fill len bytes at off of block h with the pattern of off + key. */
static void fill(u16 h, u32 off, u32 len, u32 key)
{
    while (len) {
        u16 n = len > 0xC000U ? 0xC000U : (u16)len, i;
        for (i = 0; i < n; i++) big[i] = pat(off + key + i);
        move(n, 0, (u32)big, h, off);
        off += n; len -= n;
    }
}
/** @brief How many of len bytes at off are not the pattern of off + key. */
static u32 wrong(u16 h, u32 off, u32 len, u32 key)
{
    u32 bad = 0;
    while (len) {
        u16 n = len > 0xC000U ? 0xC000U : (u16)len, i;
        for (i = 0; i < n; i++) big[i] = 0xEE;
        move(n, h, off, 0, (u32)big);
        for (i = 0; i < n; i++) if (big[i] != pat(off + key + i)) bad++;
        off += n; len -= n;
    }
    return bad;
}

/** @brief Is A20 on, seen from here? */
static int line20(void)
{
    u8 far *lo = MK_FP(0, 0x4F0), far *hi = MK_FP(0xFFFF, 0x500);
    u8 a = *lo, b = *hi;
    int on;
    *lo = 0x55; *hi = 0xAA; on = *lo == 0x55;
    *hi = b; *lo = a;
    return on;
}
static void a20(const char *what, u8 fn)
{
    call(fn, 0, 0);
    fprintf(lg, "%-28s ax=%04X bl=%02X", what, (u16)r.eax, (u8)r.ebx);
    fprintf(lg, " line %d", line20());
    call(7, 0, 0);
    fprintf(lg, " query ax=%04X bl=%02X\n", (u16)r.eax, (u8)r.ebx);
}

/** @brief An interrupt with AX and BX; AX, BX, CX, DX and carry after it. */
static void ivec(const char *what, int n, u16 ax, u16 bx)
{
    memset(&r, 0, sizeof r);
    r.eax = ax; r.ebx = bx; r.es = 0;
    doint(n);
    fprintf(lg, "%-28s ax=%04X", what, (u16)r.eax);
    if (n == 0x15) fprintf(lg, " carry %u", r.fl & 1);
    fprintf(lg, "\n");
}

int main(int argc, char **argv)
{
    u16 h, h2, h3, i, n, k;
    u32 v;
    unsigned seg;
    const char *sect = argc > 1 ? argv[1] : "all";
    if (_dos_allocmem(0x0C00, &seg)) return 1;
    big = MK_FP(seg, 0);
    lg = fopen("C:\\XMPROBE.LOG", "w");
    if (!lg) return 1;
    ivec("2F/4300", 0x2F, 0x4300, 0);
    if ((u8)r.eax != 0x80) { fprintf(lg, "no XMS driver\n"); goto out; }
    ivec("2F/4310", 0x2F, 0x4310, 0);
    entry = MK_FP(r.es, (u16)r.ebx);
    fprintf(lg, "entry %02X %02X %02X %02X %02X\n", ((u8 far *)entry)[0], ((u8 far *)entry)[1], ((u8 far *)entry)[2], ((u8 far *)entry)[3], ((u8 far *)entry)[4]);
    ivec("#2F/4309", 0x2F, 0x4309, 0);
    if ((u8)r.eax == 0x43) {
        u8 far *d = MK_FP(r.es, (u16)r.ebx);
        nhand = *(u16 far *)(d + 2);
        table = *(u8 far * far *)(d + 4);
        fprintf(lg, "#  %u, entries of %u bytes, %u of them, in the driver's segment: %d\n", d[0], d[1], nhand, FP_SEG(table) == FP_SEG(entry));
    }
    ivec("2F/4308", 0x2F, 0x4308, 0);
    fprintf(lg, "#  bl=%02X\n", (u8)r.ebx);
    ivec("#15/88", 0x15, 0x8800, 0);
    ivec("#15/E801", 0x15, 0xE801, 0);
    { union REGS q; int86(0x12, &q, &q); fprintf(lg, "conventional: %u\n", q.x.ax); }
    call(0, 0, 0);
    fprintf(lg, "version %04X hma %04X; #revision %04X\n", (u16)r.eax, (u16)r.edx, (u16)r.ebx);
    dump("at the start");
    ask("query", 8, 0, 0);
    ask("query 88", 0x88, 0, 0);
    ivec("15/88 once used", 0x15, 0x8800, 0);
    if (!strcmp(sect, "stress") || !strcmp(sect, "timer")) goto stress;

    ask("hma 0", 1, 0, 0); ask("hma off", 2, 0, 0);
    ask("hma FFFF", 1, 0xFFFF, 0);
    ask("hma again", 1, 0xFFFF, 0);
    ask("hma off", 2, 0, 0); ask("hma off again", 2, 0, 0);
    ask("hma 16K", 1, 0x4000, 0); ask("hma off", 2, 0, 0);

    a20("a20", 7); a20("global on", 3); a20("global on", 3); a20("local on", 5); a20("local on", 5);
    a20("global off", 4); a20("local off", 6); a20("local off", 6); a20("local off", 6); a20("global off", 4);
    a20("local on", 5); a20("global off", 4); a20("local off", 6);
    a20("local on", 5); a20("global on", 3); a20("local off", 6); a20("global off", 4);

    h = get("alloc 100", 100);
    h2 = get("alloc 0", 0);
    h3 = get("alloc 64", 64);
    dump("three");
    ask("info", 0x0E, h, 0); ask("info 0", 0x0E, h2, 0);
    ask("#lock 0", 0x0C, h2, 0); ask("unlock 0", 0x0D, h2, 0);
    ask("lock", 0x0C, h, 0); ask("info locked", 0x0E, h, 0);
    ask("free locked", 0x0A, h, 0); ask("resize locked", 0x0F, h, 50); ask("resize locked same", 0x0F, h, 100);
    ask("unlock", 0x0D, h, 0); ask("unlock again", 0x0D, h, 0);
    for (i = 0; i < 255; i++) call(0x0C, h, 0);
    ask("lock 256th", 0x0C, h, 0); ask("info", 0x0E, h, 0);
    for (i = 0; i < 255; i++) call(0x0D, h, 0);
    ask("unlock", 0x0D, h, 0);
    ask("info bad", 0x0E, 1, 0); ask("info bad", 0x0E, 0, 0); ask("info bad", 0x0E, 0xFFFF, 0);
    ask("lock bad", 0x0C, h + 1, 0); ask("unlock bad", 0x0D, 7, 0); ask("free bad", 0x0A, 7, 0); ask("resize bad", 0x0F, 7, 5);
    ask("#free unused", 0x0A, h3 + 10 * 20, 0);

    fill(h, 0, 100 * 1024UL, 0);
    fprintf(lg, "wrong %lu\n", wrong(h, 0, 100 * 1024UL, 0));
    fill(h3, 0, 65536UL, 5);
    fprintf(lg, "wrong %lu %lu\n", wrong(h, 0, 100 * 1024UL, 0), wrong(h3, 0, 65536UL, 5));
    ask("#grow", 0x0F, h, 300); dump("grown");
    fprintf(lg, "wrong %lu %lu\n", wrong(h, 0, 100 * 1024UL, 0), wrong(h3, 0, 65536UL, 5));
    ask("shrink", 0x0F, h, 40); dump("shrunk");
    fprintf(lg, "wrong %lu\n", wrong(h, 0, 40 * 1024UL, 0));
    ask("grow in place", 0x0F, h, 100); dump("grown in place");
    fprintf(lg, "wrong %lu\n", wrong(h, 0, 40 * 1024UL, 0));
    ask("resize to 0", 0x0F, h3, 0); ask("#info", 0x0E, h3, 0); dump("one of 0");
    ask("#resize from 0", 0x0F, h3, 80); dump("and 80");
    ask("resize too much", 0x0F, h3, 0xFFFF); 

    fill(h, 0, 100 * 1024UL, 0);
    moves("move 0 bytes", 0, h, 0, h3, 0); moves("odd", 3, h, 0, h3, 0); moves("odd, bad handle", 3, 7, 0, h3, 0);
    moves("0, bad handle", 0, 7, 0, h3, 0); moves("0, bad place", 0, h, 200000UL, h3, 0);
    moves("bad from", 2, 7, 0, h3, 0); moves("bad to", 2, h, 0, 7, 0); moves("both bad", 2, 7, 0, 7, 0);
    moves("from beyond", 2, h, 102400UL, h3, 0); moves("from too long", 4, h, 102398UL, h3, 0);
    moves("to beyond", 2, h, 0, h3, 81920UL); moves("to too long", 4, h, 0, h3, 81918UL);
    moves("far beyond", 2, h, 0xFFFFFFFEUL, h3, 0); moves("huge", 0xFFFFFFFEUL, h, 0, h3, 0);
    moves("to the last", 2, h, 102398UL, h3, 81918UL);
    moves("all of one", 81920UL, h, 0, h3, 0);
    fprintf(lg, "wrong %lu\n", wrong(h3, 0, 81920UL, 0));
    moves("odd places", 1000, h, 1, h3, 3);
    fprintf(lg, "wrong %lu %lu %lu\n", wrong(h3, 0, 2, 0), wrong(h3, 3, 1000, (u32)-2), wrong(h3, 1004, 80916UL, 0));
    for (i = 0; i < 2; i++) for (k = 0; k < 5; k++) {   /* onto itself */
        static const u16 by[5] = { 2, 100, 2050, 16384, 30000 };
        u32 a = i ? by[k] : 0, b = i ? 0 : by[k];
        fill(h, 0, 100 * 1024UL, 0);
        moves(i ? "down onto itself" : "up onto itself", 60000UL, h, a, h, b);
        fprintf(lg, "%s  by %u wrong %lu\n", i ? "" : "#", by[k], wrong(h, b, 60000UL, a - b));
    }
    /* conventional memory to itself, and to the high memory area */
    for (i = 0; i < 1000; i++) big[i] = pat(i);
    moves("conventional", 1000, 0, (u32)big, 0, (u32)(big + 2000));
    for (i = n = 0; i < 1000; i++) if (big[2000 + i] != pat(i)) n++;
    fprintf(lg, "wrong %u, a20 %d\n", n, line20());
    /* the line stays as it was over a move */
    call(5, 0, 0); move(1000, 0, (u32)big, h, 0); fprintf(lg, "a20 on: %d", line20()); call(6, 0, 0); move(1000, 0, (u32)big, h, 0); fprintf(lg, " off: %d\n", line20());

    ask("free", 0x0A, h, 0); dump("one freed");
    ask("free twice", 0x0A, h, 0);
    ask("free", 0x0A, h2, 0); ask("free", 0x0A, h3, 0); dump("all freed");
    /* holes, first fit, joining */
    nseen = 0;
    for (i = 0; i < 5; i++) hs[i] = get("alloc", 20 + i * 10);
    ask("free 2nd", 0x0A, hs[1], 0); ask("free 4th", 0x0A, hs[3], 0); dump("two holes");
    hs[1] = get("alloc 25", 25); hs[3] = get("alloc 45", 45); dump("filled");
    ask("#query", 8, 0, 0);
    for (i = 0; i < 5; i++) call(0x0A, hs[(i * 2) % 5], 0);
    dump("all freed");
    /* every handle */
    nseen = 0;
    for (n = 0; n < 200; n++) { call(9, 1, 0); if (!(u16)r.eax) break; hs[n] = (u16)r.edx; }
    fprintf(lg, "#got %u\n", n); show("then");
    ask("#info", 0x0E, hs[0], 0);
    ask("alloc 0", 9, 0, 0); ask("#query", 8, 0, 0); ask("#shrink the last", 0x0F, hs[n - 1], 0);
    ask("#free 1st", 0x0A, hs[0], 0); ask("#free 2nd", 0x0A, hs[1], 0);
    ask("#info", 0x0E, hs[3], 0);
    for (i = 2; i < n; i++) call(0x0A, hs[i], 0);
    dump("all freed");
    /* all of the memory */
    call(8, 0, 0); n = (u16)r.eax;
    h = get("alloc all", n); ask("query", 8, 0, 0); ask("query 88", 0x88, 0, 0); h2 = get("alloc 1", 1); h2 = get("alloc 0", 0); ask("alloc FFFF", 9, 0xFFFF, 0);
    v = (u32)n * 1024 - 2;
    big[0] = 0x5A; big[1] = 0xA5; moves("its last word", 2, 0, (u32)big, h, v);
    big[0] = big[1] = 0; moves("and back", 2, h, v, 0, (u32)big); fprintf(lg, "%02X%02X\n", big[0], big[1]);
    ask("free", 0x0A, h, 0); if (h2) ask("free", 0x0A, h2, 0);
    ask("umb", 0x10, 0x10, 0); ask("umb", 0x11, 0xD000, 0); ask("umb", 0x12, 0xD000, 1);
    ask("fn 13", 0x13, 1, 2); ask("fn 40", 0x40, 1, 2); ask("#fn 87", 0x87, 1, 2); ask("#fn 8A", 0x8A, 1, 2); ask("#fn 8D", 0x8D, 1, 2); ask("fn 90", 0x90, 1, 2); ask("fn FF", 0xFF, 1, 2);
    /* in 32 bits */
    r.eax = 0x8900; r.edx = 70; r.ebx = 0xB1B20000UL; doxms(); h = (u16)r.edx; meet(h); fprintf(lg, "89 70: ax=%04X bl=%02X %s\n", (u16)r.eax, (u8)r.ebx, num(h));
    if ((u16)r.eax) {
        ask("info 8E", 0x8E, h, 0);
        r.eax = 0x8F00; r.ebx = 90; r.edx = h; doxms(); fprintf(lg, "8F 90: ax=%04X bl=%02X\n", (u16)r.eax, (u8)r.ebx);
        ask("info 8E", 0x8E, h, 0);
        r.eax = 0x8F00; r.ebx = 0x7FFFFFFFUL; r.edx = h; doxms(); fprintf(lg, "8F huge: ax=%04X bl=%02X\n", (u16)r.eax, (u8)r.ebx);
        ask("info 8E bad", 0x8E, 7, 0);
        ask("free", 0x0A, h, 0);
        r.eax = 0x8900; r.edx = 0x7FFFFFFFUL; r.ebx = 0; doxms(); fprintf(lg, "89 huge: ax=%04X bl=%02X\n", (u16)r.eax, (u8)r.ebx);
        call(0x88, 0, 0); v = r.eax;
        if (v > 65535UL) {
            r.eax = 0x8900; r.edx = v; doxms(); h = (u16)r.edx; fprintf(lg, "89 all: ax=%04X\n", (u16)r.eax);
            ask("info", 0x0E, h, 0); ask("info 8E", 0x8E, h, 0); ask("lock", 0x0C, h, 0); ask("unlock", 0x0D, h, 0);
            big[0] = 0x5A; big[1] = 0xA5; moves("its last word", 2, 0, (u32)big, h, v * 1024 - 2);
            big[0] = big[1] = 0; moves("and back", 2, h, v * 1024 - 2, 0, (u32)big); fprintf(lg, "%02X%02X\n", big[0], big[1]);
            moves("beyond", 2, h, v * 1024, 0, (u32)big);
            ask("free", 0x0A, h, 0);
        }
    }
    dump("at the end");
    goto out;

stress: /* 200 copies of 512 KB with the timer 20 times as fast as usual, the
           second half with A20 switched off at every tick ("timer": not that;
           EMM386 does not outlive it, with 3.1's driver either) */
    h = get("alloc 1024", 1024);
    fill(h, 0, 0x80000UL, 0);
    oldtick = _dos_getvect(8);
    _dos_setvect(8, tick);
    outp(0x43, 0x36); outp(0x40, 0xE9); outp(0x40, 0x0C);
    for (i = 0, n = 0; i < 200; i++) {
        spoil = i >= 100 && sect[0] == 's';
        if (!(i & 1)) k = move(0x80000UL, h, 0, h, 0x80000UL); else k = move(0x80000UL, h, 0x80000UL, h, 0);
        if (k != 1) n++;
    }
    spoil = 0;
    outp(0x43, 0x36); outp(0x40, 0); outp(0x40, 0);
    _dos_setvect(8, oldtick);
    fprintf(lg, "200 copies: %u failed; #ticks %u; ticks came: %d\n", n, ticks, ticks > 20);
    fprintf(lg, "wrong %lu %lu\n", wrong(h, 0, 0x80000UL, 0), wrong(h, 0x80000UL, 0x80000UL, (u32)-0x80000L));
    ask("free", 0x0A, h, 0);
out:
    fclose(lg);
    return 0;
}
