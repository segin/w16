/**
 * @file nhprobe.c
 * @brief NHPROBE.EXE: what the driver behind NDISHLP$ does (tests/ndishlp.sh): its IOCTL, its functions, the settings it
 * shows, binding to pretended cards, frames, and the interrupts it takes. Offsets are not printed, only what is there.
 *   a  two cards      r  a card that refuses (after its Bind)
 */
#include <dos.h>
#include <fcntl.h>
#include <i86.h>
#include <stdio.h>
#include <string.h>

#include "../../drivers/protman/ndis2.h"

#define UP u16 __far __pascal __loadds

static struct common card[2];
static struct card_entries above[2];
static struct { u16 size; char kind[16]; u16 naddr; u8 a[32]; u32 functional; void far *multicast; u32 speed, flags; u16 most; u8 rest[32]; } facts;
static struct { u16 size; u32 date; u32 state; u8 rest[60]; } state;
static struct protocol_entries far *up;
static struct common far *theirs;
static u16 up_ds, refuse, c1c, c5c, top1c, looks;
static int f, fp;
static char far *hold;

/* (called on anybody's stack: only notes) */
static struct { const char *form; u16 a, b, c, d; } notes[64];
static int nnotes;
static void note(const char *form, u16 a, u16 b, u16 c, u16 d)
{
    if (nnotes == 64) return;
    notes[nnotes].form = form; notes[nnotes].a = a; notes[nnotes].b = b; notes[nnotes].c = c; notes[nnotes++].d = d;
}
static void flush(void)
{
    int i;
    for (i = 0; i < nnotes; i++) printf(notes[i].form, notes[i].a, notes[i].b, notes[i].c, notes[i].d);
    nnotes = 0;
}

UP card_system(void far *one, void far *two, u16 word, u16 what, u16 ds)
{
    (void)ds;
    note("  card: system %u, %u\n", what, word, 0, 0);
    if (what != BIND) return BAD_FUNCTION;
    if (refuse) return NOT_SUPPORTED;
    theirs = one;
    up = theirs->below;
    up_ds = theirs->ds;
    *(void far * far *)two = note == 0 ? 0 : &card[looks++ & 1];
    return DONE;
}
UP card_request(u16 id, u16 handle, u16 word, void far *p, u16 what, u16 ds) { (void)p; (void)ds; note("  card: request %u of %u, handle %u, word %x\n", what, id, handle, word); return DONE; }
UP card_other(u16 a, u16 b, void far *p, u16 ds) { (void)a; (void)b; (void)p; (void)ds; return DONE; }

UP my_look(u16 card_id, u16 size, u16 here, u8 far *d, u8 far *flag, u16 ds) { (void)d; (void)flag; note("  ours: a frame, card %u, %u of %u, %s", card_id, here, size, (u16)(ds == up_ds ? "their segment\n" : "another segment\n")); return DONE; }

static void __interrupt __far on_top(void) { top1c++; _chain_intr((void (__interrupt __far *)())hold); }
static void __far __loadds call_1c(void) { c1c++; }
static void __far __loadds call_5c(void) { c5c++; }

static u16 ioctl(int file, void *p, u16 n, u16 *got)
{
    static union REGS r;
    static struct SREGS s;
    r.x.ax = 0x4402;
    r.x.bx = file;
    r.x.cx = n;
    r.x.dx = (u16)p;
    segread(&s);
    intdosx(&r, &r, &s);
    *got = r.x.ax;
    return r.x.cflag;
}

static struct protman q;
static void far *pm_entry;
static u16 pm_ds;
static u16 pm(u16 what, void far *one, void far *two)
{
    static u16 n;
    q.what = what; q.status = 0x5555; q.one = one; q.two = two; q.word = 0;
    if (what == 3) ((UP (*)(struct protman far *, u16))pm_entry)(&q, pm_ds);
    else ioctl(fp, &q, 14, &n);
    return q.status;
}

static u16 far *reply_at;
static void far *entry;
static u16 rdx, rbx;
/* C's calls: the function first */
static u32 call(u16 fn, u16 a, u16 b, u16 c)
{
    typedef u32 (__cdecl __far *it)(u16, u16, u16, u16);
    static u16 b_;
    u32 r = ((it)entry)(fn, a, b, c);
    __asm mov b_, bx
    rbx = b_;
    return r;
}

static u8 far *block, far *ups;
static u16 far *stop;

static void show(const char *when)
{
    int i;
    u8 far *l;
    flush();
    printf("%s: PIGGYBACKACKS %u NCBS %u SESSIONS %u NAMECACHE %u NAMES %u PACKETS %lu LOOPPACKETS %u DATAGRAMPACKETS %u TI %lu T1 %lu T2 %lu ADAPTRATE %lu NETBIOSTIMEOUT %lu\n",
        when, block[0], block[1], block[2], block[3], block[4], *(u32 far *)(block + 5), block[9], block[10], *(u32 far *)(block + 11),
        *(u32 far *)(block + 15), *(u32 far *)(block + 19), *(u32 far *)(block + 23), *(u32 far *)(block + 27));
    printf(" STACKSIZE %u NETBIOSRETRIES %u DLCRETRIES %u WINDOWERRORS %u MAXIN %u MAXOUT %u PIPELINE %u MAXTRANSMITS %u MINTRANSMITS %u LANABASE %u\n",
        *(u16 far *)(block + 0x23), block[0x25], block[0x26], block[0x27], block[0x28], block[0x29], block[0x2A], block[0x2B], block[0x2C], block[0x2D]);
    printf(" number %u, bound %u, cards %u, taken %u, stop %04x:%04x, hooked %u\n", *(u16 far *)(block + 0x1F), *(u16 far *)(block + 0x21), block[0x2E], block[0x2F], stop[1], stop[0], stop[2]);
    for (i = 0; i < block[0x2E]; i++) {
        l = block + 0x34 + i * 28;
        if (*(u16 far *)(block + 0x21)) printf(" card %d: %s, its functions %s\n", i, *(struct common far * far *)l == &card[i] ? "ours" : "another", *(void far * far *)(l + 4) == (void far *)card_request ? "ours" : "others");
    }
    l = block + 0x34 + block[0x2E] * 28;
    printf(" list:");
    for (i = 0; i < *(u16 far *)l; i++) printf(" %.16Fs", l + 2 + i * 16);
    printf("\n");
}

static void module(struct common *c, const char *name, int i)
{
    memset(c, 0, sizeof *c);
    c->size = sizeof *c;
    c->level[0] = 2;
    c->version[0] = 1;
    c->what = 1;
    strcpy(c->name, name);
    c->upper = c->upper_kind = 1;
    c->ds = FP_SEG(c);
    c->system = card_system;
    c->facts = (u8 far *)&facts;
    c->status = (u8 far *)&state;
    c->above = &above[i];
    above[i].common = c;
    above[i].request = card_request;
    above[i].transmit = above[i].transfer = above[i].release = above[i].on = above[i].off = card_other;
}

static u16 frame(int whole)
{
    static u8 d[64], flag;
    flag = 0xFF;
    return ((UP (*)(u16, u16, u16, void far *, u8 far *, u16))(whole ? up->chain : up->lookahead))(1, 64, 60, d, &flag, up_ds);
}

int main(int argc, char **argv)
{
    static u8 buf[8];
    static u8 kept[24];
    static union REGS r;
    static struct SREGS s;
    static u32 v;
    static u16 n;
    u16 e, i;
    char what = argc > 1 ? argv[1][0] : 'a';
    setvbuf(stdout, 0, _IONBF, 0);
    if (_dos_open("PROTMAN$", O_RDONLY, &fp)) { printf("no PROTMAN$\n"); return 1; }
    printf("NETBEUI taken: %x, MS$NDISHLP: %x\n", pm(10, 0, "NETBEUI"), pm(10, 0, "MS$NDISHLP"));
    if (_dos_open("NDISHLP$", O_RDONLY, &f)) { printf("no NDISHLP$\n"); return 1; }
    memcpy(buf, "\x6F\xE9\x33\x37", 4);
    e = ioctl(f, buf, 7, &n);
    printf("7 bytes: carry %u\n", e);
    memset(buf, 0, 8);
    e = ioctl(f, buf, 8, &n);
    printf("no magic: carry %u\n", e);
    r.x.ax = 0x4401; r.x.bx = f; r.x.dx = 0xE0;
    intdos(&r, &r);
    segread(&s);
    r.h.ah = 0x3F; r.x.bx = f; r.x.cx = 8; r.x.dx = (u16)buf;
    intdosx(&r, &r, &s);
    printf("read: carry %u, %u, %02x%02x%02x%02x\n", r.x.cflag, r.x.ax, buf[0], buf[1], buf[2], buf[3]);
    memcpy(buf, "\x6F\xE9\x33\x37", 4);
    e = ioctl(f, buf, 8, &n);
    printf("magic: carry %u, %u, %02x%02x%02x%02x\n", e, n, buf[0], buf[1], buf[2], buf[3]);
    entry = *(void far * far *)(buf + 4);
    v = call(0, 0, 0, 0); printf("functions 0: %08lx", v);
    v = call(5, 0, 0, 0); printf(" 5: %08lx", v);
    v = call(10, 0, 0, 0); printf(" 10: %08lx\n", v);
    v = call(6, 0, 0, 0);
    block = MK_FP(FP_SEG(entry), (u16)v);
    ups = MK_FP(FP_SEG(entry), (u16)(v >> 16));
    stop = MK_FP(FP_SEG(entry), rbx);
    show("loaded");
    facts.size = sizeof facts;
    state.size = sizeof state;
    facts.flags = 0x800;
    module(&card[0], "TMAC1", 0);
    module(&card[1], "TMAC2", 1);
    printf("register: %x", pm(2, &card[0], 0));
    printf(" %x\n", pm(2, &card[1], 0));
    pm(4, 0, 0);
    pm_entry = q.one;
    pm_ds = q.word;
    refuse = what == 'r';
    e = pm(3, 0, 0);
    flush();
    printf("bind: %x\n", e);
    show("bound");
    if (what == 'r') return 0;
    printf("its table: size %u, functions %lx, levels %u %u %u %u, name %.16Fs, segment %s, upcalls for %lx\n", theirs->size, theirs->what, theirs->upper, theirs->upper_kind,
        theirs->lower, theirs->lower_kind, (char far *)theirs->name, theirs->ds == FP_SEG(entry) ? "its own" : "another", up->what);
    e = frame(0); printf("a frame: %x", e);
    e = frame(1); printf(", whole: %x\n", e);
    _fmemcpy(kept, ups, 24);
    _disable();
    *(void far * far *)(ups + 8) = my_look;
    _enable();
    e = frame(0);
    flush();
    printf("a frame for us: %x\n", e);
    _disable();
    _fmemcpy(ups, kept, 24);
    _enable();
    e = frame(0); printf("a frame again: %x\n", e);
    v = call(7, 0x1111, 0x2222, 0x3333);
    printf("7: %x, taken %u, %04x %04x\n", (u16)v, block[0x2F], *(u16 far *)(block + 0x30), *(u16 far *)(block + 0x32));
    v = call(9, 0, 0, 0); printf("9 off: %x, taken %u\n", (u16)v, block[0x2F]);
    v = call(8, 0x1C, FP_OFF((void far *)call_1c), FP_SEG((void far *)call_1c)); printf("8 for 1Ch: %s, taken %u\n", (u16)v == FP_SEG((void far *)call_1c) ? "our segment" : "?", block[0x2F]);
    v = call(8, 0x5C, FP_OFF((void far *)call_5c), FP_SEG((void far *)call_5c)); printf("8 for 5Ch: %s\n", (u16)v == FP_SEG((void far *)call_5c) ? "our segment" : "?");
    v = call(8, 0x21, 1, 2); printf("8 for 21h: %x\n", (u16)v & 0xFF);
    v = call(9, 1, 0, 0); printf("9 on: %x", (u16)v);
    v = call(9, 1, 0, 0); printf(", again: %x, hooked %u\n", (u16)v, stop[2]);
    _disable(); c1c = c5c = 0; int86(0x1C, &r, &r); int86(0x1C, &r, &r); int86(0x5C, &r, &r); i = c1c; _enable();
    printf("called: 1Ch %u, 5Ch %u\n", i, c5c);
    hold = (char far *)_dos_getvect(0x1C);
    _dos_setvect(0x1C, on_top);
    v = call(9, 0, 0, 0); printf("9 off, one is on top: %x, taken %u, on top %s\n", (u16)v, block[0x2F], _dos_getvect(0x1C) == on_top ? "still" : "gone");
    _disable(); c1c = c5c = top1c = 0; int86(0x1C, &r, &r); i = c1c; n = top1c; _enable();
    printf("called: on top %u, 1Ch %u\n", n, i);
    v = call(9, 1, 0, 0); printf("9 on: %x\n", (u16)v);
    _disable(); c1c = c5c = top1c = 0; int86(0x1C, &r, &r); int86(0x5C, &r, &r); i = c1c; n = top1c; _enable();
    printf("called: on top %u, 1Ch %u, 5Ch %u\n", n, i, c5c);
    v = call(9, 0, 0, 0);
    _dos_setvect(0x1C, (void (__interrupt __far *)())hold);
    flush();
    printf("done\n");
    return 0;
}
