/**
 * @file rdprobe.c
 * @brief RDPROBE.EXE: what a RAM disk driver loaded in CONFIG.SYS did
 *        (tests/dossys.sh, boot case ramdrive): the screen as it left it,
 *        then for each block device with one unit and the Open/Close
 *        attribute its header, its boot sector, FAT and root directory,
 *        the answers to requests put to it directly, and data written and
 *        read back. All to RDPROBE.LOG; nothing in it depends on where
 *        the driver was loaded, so that two drivers' logs compare.
 *        (OpenWatcom 16-bit DOS, small model)
 */
#include <dos.h>
#include <i86.h>
#include <stdio.h>
#include <string.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;

#pragma pack(push, 1)
/** @brief A device driver request, with the fields the commands used here have. */
struct req {
    u8 len, unit, cmd;
    u16 status;
    u8 res[8];
    u8 media;           /* +0Dh */
    u8 far *buf;        /* +0Eh */
    u16 count, start;   /* +12h, +14h */
    u8 more[16];
};
#pragma pack(pop)

static FILE *lg;
static u8 far *drv;             /* the driver's header */
static struct req rq;
static u8 buf[17000], sec[1024];
static u16 bps, total;

/** @brief Call the driver's strategy and interrupt entries with rq.
 *  @param off  the entry's offset in the driver's segment
 *  @param seg  that segment
 *  @param r    the request */
static void entry(u16 off, u16 seg, struct req far *r)
{
    u16 ro = FP_OFF(r), rs = FP_SEG(r), eo = off, es_ = seg;
    _asm {
        push si
        push di
        push ds
        push es_
        push eo
        mov si, sp
        mov es, rs
        mov bx, ro
        call dword ptr ss:[si]
        add sp, 4
        pop ds
        pop di
        pop si
    }
}

/** @brief Put one request to the driver.
 *  @param cmd    the command
 *  @param count  sectors
 *  @param start  the first one
 *  @param p      the buffer
 *  @return the status word */
static u16 ask(u8 cmd, u16 count, u16 start, void far *p)
{
    u16 seg = FP_SEG(drv);
    memset(&rq, 0, sizeof(rq));
    rq.len = 22; rq.cmd = cmd; rq.media = 0xF8;
    rq.buf = p; rq.count = count; rq.start = start;
    entry(*(u16 far *)(drv + 6), seg, &rq);
    entry(*(u16 far *)(drv + 8), seg, &rq);
    /* (the low byte is an error's number, and nothing without one) */
    return rq.status & 0x8000 ? rq.status : rq.status & 0xFF00;
}

/** @brief A buffer's check sum. @param p it @param n bytes @return the sum */
static u16 sum(const u8 *p, u16 n)
{
    u16 s = 0;
    while (n--) s = ((s << 1) | (s >> 15)) ^ *p++;
    return s;
}

/** @brief Log bytes as hex, runs of equal lines left out.
 *  @param what a name @param p the bytes @param n how many */
static void dump(const char *what, const u8 *p, u16 n)
{
    u16 i, j;
    fprintf(lg, "%s:\n", what);
    for (i = 0; i < n; i += 16) {
        if (i && !memcmp(p + i, p + i - 16, 16)) continue;
        fprintf(lg, " %04x", i);
        for (j = 0; j < 16; j++) fprintf(lg, " %02x", p[i + j]);
        fprintf(lg, "\n");
    }
}

/** @brief The text screen, trailing blanks and empty lines left out. */
static void screen(void)
{
    u8 far *v = MK_FP(0xB800, 0);
    int y, x, n, seen = 0;
    for (y = 0; y < 25; y++) {
        for (n = 80; n && v[(y * 80 + n - 1) * 2] == ' '; n--) ;
        if (!n) continue;
        if (!seen) { seen = v[y * 160] == 'B' && v[y * 160 + 4] == 'o' && v[y * 160 + 8] == 'i'; continue; }  /* "Booting" */
        fprintf(lg, "scr |");
        for (x = 0; x < n; x++) fputc(v[(y * 80 + x) * 2] < 32 ? '?' : v[(y * 80 + x) * 2], lg);
        fprintf(lg, "\n");
    }
}

/** @brief Write a pattern over sectors, read it back, log the answers.
 *  @param start the first sector @param n how many */
static void rw(u16 start, u16 n)
{
    u16 i, st, len = n * bps, s0;
    if (len > 16384 || (n && len / n != bps)) len = 16384;
    for (i = 0; i < len; i++) buf[i] = (u8)(i * 7 + (i >> 8) + start);
    s0 = sum(buf, len);
    st = ask(8, n, start, buf);
    fprintf(lg, "write %u+%u: %04x count %u", start, n, st, rq.count);
    memset(buf, 0x55, sizeof(buf));
    st = ask(4, n, start, buf);
    fprintf(lg, "; read %04x count %u %s, past it %02x\n", st, rq.count,
            sum(buf, len) == s0 ? "same" : "other data", buf[len]);
}

/** @brief One driver: everything. @param d its drive number, 0 = A: */
static void one(int d)
{
    static const u8 cmds[] = { 1, 2, 3, 5, 6, 7, 10, 11, 12, 13, 14, 15, 16, 19, 23, 24, 25, 80 };
    u16 i, root, fatsz, st, bs;
    union REGS r; struct SREGS s;
    fprintf(lg, "drive %c: attributes %04x units %u\n", 'A' + d, *(u16 far *)(drv + 4), drv[10]);
    for (i = 0; i < sizeof(cmds); i++) {
        st = ask(cmds[i], 0, 0, buf);
        fprintf(lg, "cmd %u: %04x", cmds[i], st);
        if (cmds[i] == 1) fprintf(lg, " change %02x", ((u8 *)&rq)[14]);
        if (cmds[i] == 2) {
            u8 far *b = *(u8 far * far *)&rq.count;
            fprintf(lg, " bpb");
            for (st = 0; st < 19; st++) fprintf(lg, " %02x", b[st]);
        }
        fprintf(lg, "\n");
    }
    bps = 1024;
    st = ask(4, 1, 0, sec);
    fprintf(lg, "read boot: %04x\n", st);
    bps = *(u16 *)(sec + 11); total = *(u16 *)(sec + 19); fatsz = *(u16 *)(sec + 22); root = *(u16 *)(sec + 17);
    memset(sec + bps, 0, 1024 - (bps > 1024 ? 1024 : bps));
    dump("boot", sec, 32);
    for (i = 0; i < fatsz; i++) {
        ask(4, 1, 1 + i, sec);
        if (!i) dump("fat", sec, 32);
        else if ((st = sum(sec, bps)) != 0) fprintf(lg, "fat %u: %04x\n", i, st);
    }
    bs = 1 + fatsz;
    for (i = 0; i < (root * 32 + bps - 1) / bps; i++) {
        ask(4, 1, bs + i, sec);
        if (!i) dump("root", sec, 64);
        else if ((st = sum(sec, bps)) != 0) fprintf(lg, "root %u: %04x\n", i, st);
    }
    bs += i;
    rw(bs, 1); rw(bs, 3); rw(bs + 1, 16); rw(total - 1, 1); rw(total - 2, 2); rw(total / 2, 16);
    fprintf(lg, "past the end: %04x", ask(4, 2, total - 1, buf)); fprintf(lg, " count %u", rq.count);
    fprintf(lg, ", %04x", ask(4, 1, total, buf)); fprintf(lg, " count %u", rq.count);
    fprintf(lg, ", %04x", ask(8, 1, total, buf)); fprintf(lg, " count %u", rq.count);
    fprintf(lg, ", none %04x", ask(4, 0, 0, buf)); fprintf(lg, " count %u\n", rq.count);
    /* the interrupt vectors it took */
    for (i = 0; i < 256; i++)
        if (*(u16 far *)MK_FP(0, i * 4 + 2) == FP_SEG(drv)) fprintf(lg, "takes int %02x\n", i);
    r.h.ah = 0x36; r.h.dl = d + 1; int86(0x21, &r, &r);
    fprintf(lg, "free: %u per cluster, %u free, %u bytes, %u in all\n", r.x.ax, r.x.bx, r.x.cx, r.x.dx);
    r.x.ax = 0x4408; r.h.bl = d + 1; intdos(&r, &r);
    fprintf(lg, "removable: ax %u carry %u\n", r.x.ax, r.x.cflag);
    { static struct find_t f; char n[] = "X:\\*.*"; n[0] = 'A' + d;
      if (!_dos_findfirst(n, _A_VOLID, &f)) fprintf(lg, "label %s %04x %04x\n", f.name, f.wr_date, f.wr_time); }
    { FILE *f; char n[] = "X:\\T.BIN"; n[0] = 'A' + d;
      if ((f = fopen(n, "wb")) == 0) fprintf(lg, "no file\n");
      else { for (i = 0; i < 9000; i++) fputc(i * 3, f); fclose(f);
          f = fopen(n, "rb"); for (i = 0; i < 9000 && fgetc(f) == (u8)(i * 3); i++) ; fclose(f);
          fprintf(lg, "file: %u of 9000 the same\n", i); } }
    (void)s;
}

/** @brief The program. @return 0 */
int main(void)
{
    union REGS r; struct SREGS s;
    int d;
    u16 xs, xo, big = 0, tot = 0;
    lg = fopen("C:\\RDPROBE.LOG", "w");
    screen();
    r.x.ax = 0x4300; int86(0x2F, &r, &r);
    if (r.h.al == 0x80) {
        u32 x;
        r.x.ax = 0x4310; int86x(0x2F, &r, &r, &s);
        xs = s.es; xo = r.x.bx; x = ((u32)xs << 16) | xo;
        _asm { mov ah, 8
               call dword ptr x
               mov big, ax
               mov tot, dx }
        fprintf(lg, "xms free %u, largest %u\n", tot, big);
        /* 01h with AL=40h, which the driver is said to look at */
        for (d = 0; d < 3; d++) {
            u16 want = d == 0 ? 1 : d == 1 ? 0x7000 : 0xFFFF, ra, rb;
            _asm { mov ax, 0140h
                   mov dx, want
                   xor bx, bx
                   call dword ptr x
                   mov ra, ax
                   mov rb, bx }
            fprintf(lg, "xms 0140 dx %04x: ax %04x bl %02x\n", want, ra, rb & 255);
            if (ra == 1) { _asm { mov ah, 2
                                  call dword ptr x } }
        }
    }
    if (*(u16 far *)MK_FP(0, 0x67 * 4 + 2) && !_fmemcmp(MK_FP(*(u16 far *)MK_FP(0, 0x67 * 4 + 2), 10), "EMMXXXX0", 8)) {
        r.h.ah = 0x42; int86(0x67, &r, &r);
        fprintf(lg, "ems free %u of %u\n", r.x.bx, r.x.dx);
        r.h.ah = 0x4B; int86(0x67, &r, &r);
        fprintf(lg, "ems handles %u\n", r.x.bx);
    }
    r.h.ah = 0x48; r.x.bx = 0xFFFF; int86(0x21, &r, &r);
    fprintf(lg, "#dos memory %u paragraphs\n", r.x.bx);
    for (d = 3; d < 26; d++) {
        segread(&s);
        r.h.ah = 0x32; r.h.dl = d + 1; int86x(0x21, &r, &r, &s);
        if (r.h.al == 0xFF) continue;
        drv = *(u8 far * far *)MK_FP(s.ds, r.x.bx + 0x13);
        one(d);
    }
    fclose(lg);
    return 0;
}
