/**
 * @file tk103.c
 * @brief TK103: what INT 13h answers for the first hard disk (80h) in a
 *        VM, through DPMI's simulate-real-mode-interrupt (0300h): the
 *        BIOS's own answers, or, with a FastDisk (WDCTRL) and INT13 in
 *        SYSTEM.INI, INT13's translation of them (tests/fastdisk.sh).
 *
 * Reads, verifies and a write of a sector's own bytes back, geometry
 * (08h), disk type (15h), the status of the last call (01h), the calls
 * INT13 answers without the disk (00h, 0Ch, 10h, 11h) and ones it refuses
 * (12h, 1Bh). Nothing written changes the disk. The tail "n" leaves the
 * write out. Run as the shell.
 */
#include <windows.h>
#include <string.h>

#define TK_REF "tk103ref.h"
#include "tklog.h"

typedef struct {
    DWORD edi, esi, ebp, res, ebx, edx, ecx, eax;
    WORD flags, es, ds, fs, gs, ip, cs, sp, ss;
} RMREGS;

static WORD sim13(RMREGS FAR *r);
#pragma aux sim13 = "mov ax, 0300h" "mov bx, 0013h" "xor cx, cx" "int 31h" \
    "sbb ax, ax" parm [es di] value [ax] modify [bx cx];

static RMREGS rr;
static WORD bufseg, bufsel;

/**
 * @brief One INT 13h call; AX, the carry and (when asked) CX and DX
 *        logged under the name.
 * @param n  the name
 * @param ax AX
 * @param cx CX
 * @param dx DX
 * @param more nonzero: CX and DX logged too
 */
static void call13(const char *n, WORD ax, WORD cx, WORD dx, int more)
{
    char t[48];
    _fmemset(&rr, 0, sizeof rr);
    rr.eax = ax;
    rr.ecx = cx;
    rr.edx = dx;
    rr.es = bufseg;
    rr.ebx = 0;
    if (sim13(&rr)) {
        wsprintf(t, "%s DPMI failed", (LPSTR)n);
        out(t);
        out("\r\n");
        return;
    }
    wsprintf(t, "%s AX", (LPSTR)n);
    obs(t, (WORD)rr.eax);
    wsprintf(t, "%s CF", (LPSTR)n);
    obs(t, rr.flags & 1);
    if (more) {
        wsprintf(t, "%s CX", (LPSTR)n);
        obs(t, (WORD)rr.ecx);
        wsprintf(t, "%s DX", (LPSTR)n);
        obs(t, (WORD)rr.edx);
    }
}

/** @brief A sum of the buffer's first n sectors' words. */
static WORD sum(WORD n)
{
    WORD FAR *p = (WORD FAR *)MAKELP(bufsel, 0);
    WORD s = 0, i;
    for (i = 0; i < n * 256; i++)
        s += p[i] ^ i;
    return s;
}

int __cdecl tmain(void)
{
    LPSTR tail = (LPSTR)MAKELP(init_regs[6], init_regs[1]);
    DWORD d = GlobalDosAlloc(4096);
    WORD cyls, heads, spt, c, s, w1, w2;
    out("TK103 start\r\n");
    if (!d) {
        out("TK103: no DOS memory\r\n");
        return 1;
    }
    bufseg = HIWORD(d);
    bufsel = LOWORD(d);
    call13("08 geometry", 0x0800, 0, 0x0080, 1);
    spt = (WORD)rr.ecx & 0x3F;
    heads = (((WORD)rr.edx >> 8) & 0xFF) + 1;
    cyls = ((((WORD)rr.ecx & 0xC0) << 2) | (((WORD)rr.ecx >> 8) & 0xFF)) + 1;
    call13("15 type", 0x1500, 0, 0x0080, 1);
    call13("01 status (fresh)", 0x0100, 0, 0x0080, 0);
    /* the boot sector, then three sectors from it */
    call13("02 read 1", 0x0201, 0x0001, 0x0080, 0);
    obs("02 read 1 sum", sum(1));
    call13("02 read 3", 0x0203, 0x0001, 0x0080, 0);
    obs("02 read 3 sum", sum(3));
    call13("02 read 3 head 1", 0x0203, 0x0001, 0x0180, 0);
    obs_env("02 read 3 head 1 sum", sum(3));   /* (the FAT: a run's own) */
    call13("01 status (after read)", 0x0100, 0, 0x0080, 0);
    call13("04 verify 2", 0x0402, 0x0001, 0x0080, 0);
    /* a sector past the track */
    call13("02 read sector spt+1", 0x0201, (WORD)(spt + 1) & 0x3F, 0x0080, 0);
    call13("01 status (after bad read)", 0x0100, 0, 0x0080, 0);
    call13("01 status (again)", 0x0100, 0, 0x0080, 0);
    call13("00 reset", 0x0000, 0, 0x0080, 0);
    call13("0C seek", 0x0C00, 0x0001, 0x0080, 0);
    call13("10 ready", 0x1000, 0, 0x0080, 0);
    call13("11 recalibrate", 0x1100, 0, 0x0080, 0);
    call13("12 diagnostic", 0x1200, 0, 0x0080, 0);
    call13("01 status (after 12)", 0x0100, 0, 0x0080, 0);
    call13("1B beyond", 0x1B00, 0, 0x0080, 0);
    call13("01 status (after 1B)", 0x0100, 0, 0x0080, 0);
    call13("08 second disk", 0x0800, 0, 0x0081, 1);
    obs_env("geometry cyls", cyls);
    obs_env("geometry heads", heads);
    obs_env("geometry spt", spt);
    /* the last cylinder the BIOS reports: two sectors read, written back
       as they were, read again */
    if (tail[0] != 'n' && tail[1] != 'n' && spt >= 2) {
        c = cyls - 1;
        s = 1;
        call13("02 read last cyl", 0x0202, (WORD)(((c & 0xFF) << 8) | ((c >> 2) & 0xC0) | s),
               0x0080, 0);
        w1 = sum(2);
        call13("03 write it back", 0x0302, (WORD)(((c & 0xFF) << 8) | ((c >> 2) & 0xC0) | s),
               0x0080, 0);
        _fmemset(MAKELP(bufsel, 0), 0xA5, 1024);
        call13("02 read it again", 0x0202, (WORD)(((c & 0xFF) << 8) | ((c >> 2) & 0xC0) | s),
               0x0080, 0);
        w2 = sum(2);
        obs("write kept the bytes", w1 == w2);
    }
    GlobalDosFree(bufsel);
    out("TK103 done\r\n");
    return 0;
}
