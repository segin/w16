/* ldr.c - w16's WIN386.EXE, the real-mode part: the 386 Enhanced mode
 * loader (ARCHITECTURE.md 12).
 *
 * What it does, in the order Windows 3.1's WIN386 was observed to
 * (ARCHITECTURE.md 12.2): checks the machine, finds SYSTEM.INI, issues the
 * INT 2Fh 1605h start-up broadcast, takes the extended memory from XMS,
 * loads the VMM (the "WIN386" module of its own W3 table, an LE file) into
 * it with its fixups applied, loads the VxDs SYSTEM.INI names the same
 * way after it, builds the page tables and enters the VMM in protected
 * mode. The VMM comes back here in V86 mode as the System VM,
 * where this code EXECs KRNL386.EXE; when that ends, the exit breakpoint
 * returns to real mode, the 1606h broadcast is issued and WIN386 exits
 * with KERNEL's exit code.
 *
 * Messages are Windows 3.1's, byte for byte, where they were observed;
 * the others are marked UNVERIFIED.
 *
 * Sources: XMS 2.0 and 3.0; IBM's LX format description (LE layout); Windows 3.1
 * DDK, INT 2Fh 1605h/1606h; black-box observation (tests/vxobs.sh).
 */
#include <conio.h>
#include <dos.h>
#include <fcntl.h>
#include <io.h>
#include <malloc.h>
#include <string.h>
#include <stdlib.h>
#include "w386.h"

/* ldrasm.asm */
extern int __cdecl cpu_is_386(void);
extern unsigned __cdecl cpu_msw(void);
struct xregs { unsigned ax, bx, dx, si; };
extern void __cdecl xms_call(struct xregs *r);
struct xregs32 { unsigned long eax, ebx, ecx, edx; };
extern void __cdecl xms_call32(struct xregs32 *r);
extern int __cdecl pm_go(struct w386_info *info);
extern int __cdecl pm_exit(int code);
extern unsigned __cdecl bp_table_off(void);
extern unsigned __cdecl vm_stub_off(void);
extern unsigned __cdecl vm_close_off(void);
extern unsigned __cdecl rm_tramp_off(void);
extern void __far *xms_entry;
#pragma aux xms_entry "_*"

static struct w386_info info;
static char refstk[W386_REFSTK_SIZE + 16]; /* V86 stack for interrupts reflected from PM */
static unsigned char pmbp[456];      /* PMBP_COUNT (win386/vmm/vmm.h) */
static char xbuf[16384 + 16];       /* DOS calls from PM copy through this */     /* PM breakpoints: HLT (F4h), privileged at ring 3 */
static char ownpath[128], sysdir[128], inipath[128], krnlpath[128], cfgdir[128];
static unsigned xms_handle;
static unsigned xms_more[16];       /* blocks that continue it (main) */
static unsigned xms_nmore;
/* where each block is, as offsets from the first block's start (the
 * physical address XMS gave for it, which need not be page aligned: XMS
 * promises 1 KB): the window starts at the first page boundary in it
 * (info.xms_phys), xms_skew bytes in */
static unsigned long xms_blk_off[17], xms_blk_len[17];
static unsigned long xms_skew;
static unsigned char pic_mask1, pic_mask2;   /* DOS's PIC masks (pm_go) */
static unsigned v86cb_off, v86cb_seg;   /* Enable/Disable V86 mode callback (1605h) */
static char fatalmsg[W386_FATAL_SIZE];  /* the VMM's message when it ends Windows for an error */

/* ---- output ---- */
/**
 * @brief Before the loader's first message: text mode 3 (7 if that did
 *        not take: a monochrome adapter), WIN.COM's start-up screen
 *        cleared, as Windows 3.1's WIN386 does on its first console
 *        output (its WDCTRL's message came on a cleared screen; QEMU,
 *        tests/fastdisk.sh).
 */
static int text_mode_done;
void text_mode_once(void)
{
    union REGS r;
    if (text_mode_done) return;
    text_mode_done = 1;
    r.x.ax = 0x0003;
    int86(0x10, &r, &r);
    r.h.ah = 0x0F;
    int86(0x10, &r, &r);
    if ((r.h.al & 0x7F) != 3) {
        r.x.ax = 0x0007;
        int86(0x10, &r, &r);
    }
}

static void out(const char *s)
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

static void fail(const char *s)
{
    out(s);
    exit(0xFF);
}

/* ---- files ---- */
static int exists(const char *path)
{
    int h = open(path, O_RDONLY | O_BINARY);
    if (h < 0) return 0;
    close(h);
    return 1;
}

static int readat(int h, unsigned long off, void __far *buf, unsigned len)
{
    unsigned got;

    if (lseek(h, off, SEEK_SET) != (long)off) return 0;
    if (_dos_read(h, buf, len, &got) || got != len) return 0;
    return 1;
}

/* ---- XMS ---- */
/* Copy len bytes from src to window offset dst: through the block (the
 * first, or one of xms_more) that holds each part of it */
static int xms_move_to(unsigned long dst, void __far *src, unsigned long len)
{
    static struct {
        unsigned long len;
        unsigned sh;
        unsigned long so;
        unsigned dh;
        unsigned long doff;
    } mv;
    struct xregs r;
    unsigned long off = dst + xms_skew, n;
    unsigned char __far *s = src;
    unsigned b;

    len = (len + 1) & ~1UL;
    while (len) {
        for (b = 0; b <= xms_nmore; b++)
            if (off >= xms_blk_off[b] && off - xms_blk_off[b] < xms_blk_len[b]) break;
        if (b > xms_nmore) return 0;
        n = xms_blk_off[b] + xms_blk_len[b] - off;
        if (n > len) n = len;
        mv.len = (n + 1) & ~1UL;
        mv.sh = 0;
        mv.so = ((unsigned long)FP_SEG(s) << 16) | FP_OFF(s);
        mv.dh = b ? xms_more[b - 1] : xms_handle;
        mv.doff = off - xms_blk_off[b];
        r.ax = 0x0B00;
        r.si = (unsigned)&mv;
        xms_call(&r);
        if (r.ax != 1) return 0;
        if (n >= len) break;
        len -= n;
        off += n;
        s = (unsigned char __far *)MK_FP(FP_SEG(s), FP_OFF(s) + (unsigned)n);
    }
    return 1;
}

/* unlock and free every block taken */
static void xms_free_all(void)
{
    struct xregs x;
    while (xms_nmore) {
        unsigned h = xms_more[--xms_nmore];
        x.ax = 0x0D00; x.dx = h; xms_call(&x);
        x.ax = 0x0A00; x.dx = h; xms_call(&x);
    }
    x.ax = 0x0D00; x.dx = xms_handle; xms_call(&x);
    x.ax = 0x0A00; x.dx = xms_handle; xms_call(&x);
}

/* ---- SYSTEM.INI ---- */
static char __far *ini;
static unsigned inilen;

static int load_ini(const char *path)
{
    int h = open(path, O_RDONLY | O_BINARY);
    long len;

    if (h < 0) return 0;
    len = lseek(h, 0, SEEK_END);
    if (len < 0) { close(h); return 0; }
    if (len > 60000L) len = 60000L;     /* DOS-sized buffer; UNVERIFIED limit */
    inilen = (unsigned)len;
    ini = _fmalloc(inilen + 1);
    if (!ini || !readat(h, 0, ini, inilen)) { close(h); return 0; }
    ini[inilen] = 0;
    close(h);
    return 1;
}

/* Is [w16] key= in SYSTEM.INI, with a value that starts with 0? (w16's
 * stock-behaviour switches: docs/w16-settings.md) */
static int ini_w16_zero(const char *key)
{
    char __far *q = ini;
    unsigned n = strlen(key);
    int inw16 = 0, zero = 0;

    while (q && *q) {
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '[')
            inw16 = !_fmemicmp(q, "[w16]", 5);
        else if (inw16 && !_fmemicmp(q, key, n)) {
            q += n;
            while (*q == ' ' || *q == '\t') q++;
            if (*q == '=') {
                q++;
                while (*q == ' ' || *q == '\t') q++;
                zero = *q == '0';
            }
        }
        while (*q && *q != '\n') q++;
        if (*q) q++;
    }
    return zero;
}

/* Is [w16] key= in SYSTEM.INI, with a value that starts with 1? (w16's
 * stock-behaviour switches: docs/w16-settings.md) */
static int ini_w16_one(const char *key)
{
    char __far *q = ini;
    unsigned n = strlen(key);
    int inw16 = 0, zero = 0;

    while (q && *q) {
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '[')
            inw16 = !_fmemicmp(q, "[w16]", 5);
        else if (inw16 && !_fmemicmp(q, key, n)) {
            q += n;
            while (*q == ' ' || *q == '\t') q++;
            if (*q == '=') {
                q++;
                while (*q == ' ' || *q == '\t') q++;
                zero = *q == '1';
            }
        }
        while (*q && *q != '\n') q++;
        if (*q) q++;
    }
    return zero;
}

/* The value of [386Enh] key= in SYSTEM.INI (the last one), or NULL; the
 * text runs to the end of its line */
static char __far *ini_386(const char *key)
{
    char __far *q = ini, __far *v = NULL;
    unsigned n = strlen(key);
    int in386 = 0;

    while (q && *q) {
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '[')
            in386 = !_fmemicmp(q, "[386Enh]", 8);
        else if (in386 && !_fmemicmp(q, key, n)) {
            char __far *e = q + n;
            while (*e == ' ' || *e == '\t') e++;
            if (*e == '=') {
                e++;
                while (*e == ' ' || *e == '\t') e++;
                v = e;
            }
        }
        while (*q && *q != '\n') q++;
        if (*q) q++;
    }
    return v;
}

/* (for swap.c) */
char __far *ini_386_value(const char *key)
{
    return ini_386(key);
}

void swap_setup(struct w386_info *in, const char *windir);     /* swap.c */
void swap_cleanup(void);

/* a decimal number at *pq (advanced past it); def if none, or outside
 * lo..hi (the range Control Panel's 386 Enhanced applet takes: 1-10000) */
static unsigned ini_num(char __far **pq, unsigned def, unsigned lo, unsigned hi)
{
    char __far *q = *pq;
    unsigned long v = 0;
    int any = 0;
    if (!q) return def;
    while (*q == ' ' || *q == '\t') q++;
    while (*q >= '0' && *q <= '9') {
        v = v * 10 + (*q++ - '0');
        if (v > 65535UL) v = 65535UL;
        any = 1;
    }
    *pq = q;
    return any && v >= lo && v <= hi ? (unsigned)v : def;
}

/* SYSTEM.INI [386Enh] WinTimeslice, MinTimeslice and WinExclusive for the
 * scheduler (vm.c); the defaults are Windows 3.1's (Control Panel shows
 * 100, 50, 20 and off when the keys are absent) */
static void read_sched(struct w386_info *in)
{
    char __far *q = ini_386("WinTimeslice");
    in->win_fg = ini_num(&q, 100, 1, 10000);
    if (q) {
        while (*q == ' ' || *q == '\t') q++;
        if (*q == ',') { q++; in->win_bg = ini_num(&q, 50, 1, 10000); }
        else in->win_bg = 50;
    } else
        in->win_bg = 50;
    q = ini_386("MinTimeslice");
    in->min_slice = ini_num(&q, 20, 1, 10000);
    q = ini_386("WinExclusive");
    in->win_exclusive = q && (*q == '1' || *q == 'y' || *q == 'Y' || *q == 't' || *q == 'T' ||
                              ((*q == 'o' || *q == 'O') && (q[1] == 'n' || q[1] == 'N')));
}

/* SYSTEM.INI [386Enh] EMMPageFrame=, EMMSize=, NoEMMDriver= for the DOS
 * VMs' EMS (V86MMGR, ARCHITECTURE.md 12.13). Windows 3.1 in DOSBox gave
 * its boxes EMS with the frame where the expanded memory manager loaded
 * before it had its own (E000h, DOSBox's), none when there was no such
 * manager and no EMMPageFrame (it found no free 64 KB of upper memory
 * there), and none with NoEMMDriver=on. w16: EMMPageFrame's segment if
 * given (hex), else the loaded manager's (INT 67h AH=41h, when the name
 * EMMXXXX0 is at its vector's segment:000Ah), else none */
static int ini_on(char __far *q)
{
    return q && (*q == '1' || *q == 'y' || *q == 'Y' || *q == 't' || *q == 'T' ||
                 ((*q == 'o' || *q == 'O') && (q[1] == 'n' || q[1] == 'N')));
}

static void ems_setup(struct w386_info *in)
{
    char __far *q;
    unsigned char __far *v;
    union REGS r;
    struct SREGS sr;
    unsigned long f = 0;
    in->ems_frame = 0;
    q = ini_386("EMMSize");
    in->ems_size = q ? ini_num(&q, 0, 0, 65535) : 0;
    if (ini_on(ini_386("NoEMMDriver"))) return;
    if ((q = ini_386("EMMPageFrame")) != NULL) {
        while ((*q >= '0' && *q <= '9') || ((*q | 0x20) >= 'a' && (*q | 0x20) <= 'f'))
            f = f * 16 + (*q <= '9' ? *q - '0' : (*q | 0x20) - 'a' + 10), q++;
        if (f >= 0xA000 && f <= 0xF000 && !(f & 0x3FF)) in->ems_frame = (unsigned)f;
        return;
    }
    r.x.ax = 0x3567;
    segread(&sr);
    intdosx(&r, &r, &sr);
    v = (unsigned char __far *)MK_FP(sr.es, 0x0A);
    if (sr.es && !_fmemcmp(v, "EMMXXXX0", 8)) {
        r.h.ah = 0x41;
        int86(0x67, &r, &r);
        if (!r.h.ah && r.x.bx >= 0xA000 && !(r.x.bx & 0x3FF)) in->ems_frame = r.x.bx;
    }
}

/* SYSTEM.INI [386Enh] DMABufferSize= (KB) and DMABufferIn1MB= for VDMAD's
 * buffer (ARCHITECTURE.md 12.8 VDMAD). In conventional memory the buffer
 * is taken here, before Windows: a DOS block of twice the size, of which
 * VDMAD uses the part that crosses no 64 KB boundary */
#define DMA_BUF_DEFAULT 16              /* KB */
static void dma_setup(struct w386_info *in)
{
    char __far *q = ini_386("DMABufferSize");
    union REGS r;
    unsigned seg, kb;
    in->dma_buf_kb = kb = q ? ini_num(&q, DMA_BUF_DEFAULT, 1, 64) : DMA_BUF_DEFAULT;
    in->dma_buf_seg = 0;
    if (!ini_on(ini_386("DMABufferIn1MB"))) return;
    r.h.ah = 0x48;
    r.x.bx = kb * 128;                  /* twice the KB, in paragraphs */
    intdos(&r, &r);
    if (r.x.cflag) return;              /* VDMAD then takes it above 1 MB */
    seg = r.x.ax;
    if (((unsigned long)seg << 4 & 0xFFFFUL) + kb * 1024UL > 0x10000UL)
        seg = (seg + 0x0FFF) & 0xF000;  /* the next 64 KB boundary */
    in->dma_buf_seg = seg;
}

/* ---- upper memory ----
 * Windows 3.1's WIN386 takes every free upper memory block for itself
 * before Windows starts: in a DOS box under it (MCBCHK, tests/mcbrun.sh,
 * DOSBox-X's own DOS) the free UMB was owned by WIN386's PSP and a
 * high-first allocation got conventional memory. The pages above A0000h
 * are the same in every VM, so a block one box took there would be every
 * other box's too. Here: the UMBs linked, strategy high only (40h), the
 * largest block taken until none is left, the strategy and link put
 * back; DOS frees them when this program ends. A DOS without UMBs (or
 * without 5802h/5803h, as MS-DOS 4.00) is left alone. UNVERIFIED what
 * 3.1 does with them. */
static void take_umbs(void)
{
    union REGS r;
    unsigned strat, link, n, sz;
    r.x.ax = 0x5800;
    intdos(&r, &r);
    if (r.x.cflag) return;
    strat = r.x.ax;
    r.x.ax = 0x5802;
    intdos(&r, &r);
    if (r.x.cflag) return;
    link = r.h.al & 1;
    r.x.ax = 0x5803; r.x.bx = 1;
    intdos(&r, &r);
    if (r.x.cflag) return;
    r.x.ax = 0x5801; r.x.bx = 0x40;
    intdos(&r, &r);
    if (!r.x.cflag) {
        for (n = 0; n < 64; n++) {
            r.h.ah = 0x48; r.x.bx = 0xFFFF;
            intdos(&r, &r);
            if (!r.x.cflag || !r.x.bx) break;
            sz = r.x.bx;
            r.h.ah = 0x48; r.x.bx = sz;
            intdos(&r, &r);
            if (r.x.cflag) break;
            if (r.x.ax < 0xA000) {      /* not upper memory after all */
                struct SREGS sr;
                segread(&sr);
                sr.es = r.x.ax;
                r.h.ah = 0x49;
                intdosx(&r, &r, &sr);
                break;
            }
        }
    }
    r.x.ax = 0x5801; r.x.bx = strat;
    intdos(&r, &r);
    r.x.ax = 0x5803; r.x.bx = link;
    intdos(&r, &r);
}

/* ---- the VMM image ---- */
#define PAGE 4096UL

struct le_obj { unsigned long vsize, base, flags, pmidx, pmcnt, res; };

static unsigned char __far *page;   /* one page being prepared */

static unsigned long ld32(const unsigned char __far *p)
{
    return p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

static unsigned ld16(const unsigned char __far *p)
{
    return p[0] | (p[1] << 8);
}

/* Patch a 32-bit value at offset at (may be partly outside this page). */
static void patch32(long at, unsigned long v)
{
    int i;
    for (i = 0; i < 4; i++, v >>= 8)
        if (at + i >= 0 && at + i < (long)PAGE) page[at + i] = (unsigned char)v;
}

/* The image: the VMM first, then each VxD loaded, page aligned, from
 * window offset info.img_off on; img_next is where the next one goes. */
static unsigned long img_next;

/* Load the LE module whose header is at file offset leoff in file h (size:
 * the header, loader and fixup sections; data-page offsets are from the
 * start of the file, as in a .386 file and in w16's and Windows 3.1's W3
 * tables) at img_next with its fixups applied. *entry gets the linear
 * address of the LE entry point (the VMM's), *ddb that of entry 1 (a VxD's
 * DDB: its only export). Returns 0 on error. */
/* a VxD's real-mode initialisation object (the WIN386 loader
   specification, 4.3: an executable 16-bit object of at most 4000h
   bytes), copied as the file has it while load_le reads the module: its
   bytes, and where its code starts */
static unsigned char __far *rm_buf;
static int rm_have;
static unsigned rm_ip;

static void ldr_log(const char *s, unsigned long a, unsigned long b);
#define ldr_log2 ldr_log

/* the line of load_le's check that refused the last module (shown under
   "Cannot find a device file" with [w16] vmmtrace=1) */
static unsigned le_fail;

static int load_le(int h, unsigned long leoff, unsigned long lesize,
                   unsigned long *entry, unsigned long *ddb)
{
    unsigned long nobj, objoff[8], datapages, npages;
    unsigned long pagesize, lastpage, fpt, frt, objtab, objmap, total, et;
    unsigned char __far *ldr;
    struct le_obj __far *obj;
    unsigned long o, k;

    if (lesize > 65000UL || lesize < 0xB0) { le_fail = __LINE__; return 0; }
    ldr = _fmalloc((unsigned)lesize + 16);
    if (!ldr) { le_fail = __LINE__; return 0; }
    if (!readat(h, leoff, ldr, (unsigned)lesize)) { le_fail = __LINE__; goto bad; }
    if (ldr[0] != 'L' || ldr[1] != 'E') { le_fail = __LINE__; goto bad; }
    npages = ld32(ldr + 0x14);
    pagesize = ld32(ldr + 0x28);
    lastpage = ld32(ldr + 0x2C);
    objtab = ld32(ldr + 0x40);
    nobj = ld32(ldr + 0x44);
    objmap = ld32(ldr + 0x48);
    et = ld32(ldr + 0x5C);
    fpt = ld32(ldr + 0x68);
    frt = ld32(ldr + 0x6C);
    datapages = ld32(ldr + 0x80);
    if (pagesize != PAGE || !nobj || nobj > 8) { le_fail = __LINE__; goto bad; }
    /* the tables inside what was read (a damaged file is refused) */
    if (objtab > lesize || nobj * sizeof(struct le_obj) > lesize - objtab
        || objmap > lesize || fpt > lesize || frt > lesize || et > lesize
        || (npages + 1) * 4 > lesize - fpt) { le_fail = __LINE__; goto bad; }
    obj = (struct le_obj __far *)(ldr + objtab);
    rm_have = 0;
    {
        int ro = -1;
        unsigned long eo = ld32(ldr + 0x18);
        /* (the module's entry names it: a VxD's entry is its real-mode
           initialisation's; else the last such object) */
        if (eo >= 1 && eo <= nobj && (obj[eo - 1].flags & 0x0004) && !(obj[eo - 1].flags & 0x2000)
            && obj[eo - 1].vsize && obj[eo - 1].vsize <= 0x4000)
            ro = (int)eo - 1;
        else
            for (o = 0; o < nobj; o++)
                if ((obj[o].flags & 0x0004) && !(obj[o].flags & 0x2000) && obj[o].vsize && obj[o].vsize <= 0x4000)
                    ro = (int)o;
        ldr_log2("LDR: entry object, offset", eo, ld32(ldr + 0x1C));
        if (ro >= 0) ldr_log2("LDR: init object, flags/size", (unsigned long)ro + 1, (obj[ro].flags << 16) | obj[ro].vsize);
        if (ro >= 0) {
            if (!rm_buf) rm_buf = _fmalloc(0x4000);
            if (rm_buf) {
                _fmemset(rm_buf, 0, 0x4000);
                rm_have = ro + 1;
                rm_ip = ld32(ldr + 0x18) == (unsigned long)ro + 1 ? (unsigned)ld32(ldr + 0x1C) : 0;
            }
        }
    }
    /* place the objects one after another, page aligned */
    total = 0;
    for (o = 0; o < nobj; o++) {
        objoff[o] = img_next + total;
        total += (obj[o].vsize + PAGE - 1) & ~(PAGE - 1);
    }
    if (img_next + total + 64 * PAGE > info.xms_size) { le_fail = __LINE__; goto bad; }
    if (entry && ld32(ldr + 0x18) >= 1 && ld32(ldr + 0x18) <= nobj)
        *entry = W386_VMM_LIN + objoff[ld32(ldr + 0x18) - 1] + ld32(ldr + 0x1C);
    if (ddb) {
        /* entry 1: the first bundle (count, type 3 = 32-bit, object, then
         * flags and a 32-bit offset per entry); type 0 bundles skip */
        unsigned long e = et, ord = 1;
        *ddb = 0;
        while (e + 2 <= lesize && ldr[e]) {
            unsigned cnt = ldr[e], typ = ldr[e + 1];
            if (typ == 0) { ord += cnt; e += 2; continue; }
            if (typ != 3 || ord != 1 || e + 4 + 5 > lesize) break;
            o = ld16(ldr + e + 2);
            if (o >= 1 && o <= nobj) *ddb = W386_VMM_LIN + objoff[o - 1] + ld32(ldr + e + 5);
            break;
        }
        if (!*ddb) { le_fail = __LINE__; goto bad; }
    }
    for (o = 0; o < nobj; o++) {
        for (k = 0; k * PAGE < obj[o].vsize; k++) {
            unsigned long pg = 0, start, end, j, lp = 0;
            _fmemset(page, 0, (unsigned)PAGE);
            if (k < obj[o].pmcnt) {
                unsigned char __far *pm;
                /* (an object with pages names its first map entry, 1 on;
                 * a last page of 0 bytes is a whole one: an outside
                 * audit's L1) */
                if (!obj[o].pmidx) { le_fail = __LINE__; goto bad; }
                lp = obj[o].pmidx - 1 + k;
                pm = ldr + objmap + lp * 4;
                if (lp * 4 + 4 > lesize - objmap) { le_fail = __LINE__; goto bad; }
                pg = ((unsigned long)pm[0] << 16) | ((unsigned long)pm[1] << 8) | pm[2];
                if (pg > npages) { le_fail = __LINE__; goto bad; }
                if (pg && pm[3] == 0) {
                    unsigned len = (unsigned)(pg == npages && lastpage && lastpage < PAGE ? lastpage : PAGE);
                    if (!readat(h, datapages + (pg - 1) * PAGE, page, len)) { le_fail = __LINE__; goto bad; }
                    if (rm_have == (int)o + 1 && k * PAGE < 0x4000)
                        /* (the real-mode initialisation's bytes, as the file has them) */
                        _fmemcpy(rm_buf + (unsigned)(k * PAGE), page,
                                 (unsigned)(0x4000 - k * PAGE < len ? 0x4000 - k * PAGE : len));
                }
            }
            if (pg) {
                /* fixups of this page: the fixup page table has an entry
                 * per page of the module (its file pages), so a page's
                 * are found by its page number (the map entry's), not by
                 * its place in the object page map. The two agree until a
                 * zero-filled page (a map entry with no file page) comes
                 * before it: Windows for Workgroups 3.11's VREDIR.386, its
                 * data object's BSS page. Until 2026-12-16 the place was
                 * used, and VREDIR's start-up code got the next page's
                 * fixups: its BSS was zeroed at its unrelocated address,
                 * 10000h, over DOS's memory (the block after the current
                 * directories, DOS's stacks: "Internal stack overflow") */
                unsigned long fi = pg - 1;
                if (fi + 1 > npages) { le_fail = __LINE__; goto bad; }
                start = ld32(ldr + fpt + fi * 4);
                end = ld32(ldr + fpt + (fi + 1) * 4);
                j = frt + start;
                if (start > end || end > lesize - frt) { le_fail = __LINE__; goto bad; }
                while (j < frt + end) {
                    /* a record: source type, flags, the source offset
                     * (with a source list: a count, the offsets after the
                     * target), the target object and offset */
                    unsigned char src = ldr[j], flg = ldr[j + 1];
                    unsigned long tobj, toff, tgt, cnt, c;
                    long so;
                    /* (j < lesize: a record's fixed part, 11 bytes at
                     * most, stays inside the 16 bytes read past it) */
                    if ((flg & 3) != 0) { le_fail = __LINE__; goto bad; }                     /* imports: none in a VxD */
                    if (src & 0x20) { cnt = ldr[j + 2]; j += 3; } else { cnt = 1; j += 2; }
                    so = (src & 0x20) ? 0 : (int)ld16(ldr + j);
                    if (!(src & 0x20)) j += 2;
                    if (flg & 0x40) { tobj = ld16(ldr + j); j += 2; } else tobj = ldr[j++];
                    if (flg & 0x10) { toff = ld32(ldr + j); j += 4; } else { toff = ld16(ldr + j); j += 2; }
                    if (!tobj || tobj > nobj) { le_fail = __LINE__; goto bad; }
                    tgt = W386_VMM_LIN + objoff[tobj - 1] + toff;
                    if ((src & 0x20) && j + cnt * 2 > lesize) { le_fail = __LINE__; goto bad; }
                    for (c = 0; c < cnt; c++) {
                        if (src & 0x20) { so = (int)ld16(ldr + j); j += 2; }
                        switch (src & 0x0F) {
                        case 0x07:  patch32(so, tgt); break;
                        case 0x08:  patch32(so, tgt - (W386_VMM_LIN + objoff[o] + k * PAGE + so + 4)); break;
                        case 0x05:
                            /* a 16-bit offset: in a real-mode
                               initialisation (run at its segment's 0),
                               the target's offset in its own object, in
                               the copy that runs (rm_buf) and the image.
                               A probe VxD's (VXR.386, linked by wlink)
                               has them; Windows for Workgroups 3.11's
                               loader runs it, w16's refused the file
                               ("Cannot find a device file") until
                               2026-12-16 */
                            if (tobj - 1 != o || so < 0 || so > (long)PAGE - 2) { le_fail = __LINE__; goto bad; }
                            page[(unsigned)so] = (unsigned char)toff;
                            page[(unsigned)so + 1] = (unsigned char)(toff >> 8);
                            if (rm_have == (int)o + 1 && k * PAGE + so + 2 <= 0x4000) {
                                rm_buf[(unsigned)(k * PAGE + so)] = (unsigned char)toff;
                                rm_buf[(unsigned)(k * PAGE + so) + 1] = (unsigned char)(toff >> 8);
                            }
                            break;
                        default:    { le_fail = __LINE__; goto bad; }
                        }
                    }
                }
            }
            if (!xms_move_to(objoff[o] + k * PAGE, page, PAGE)) { le_fail = __LINE__; goto bad; }
        }
    }
    img_next += total;
    _ffree(ldr);
    return 1;
bad:
    _ffree(ldr);
    return 0;
}

/* the W3 table of our own file: the module named name (8 bytes, blank
 * padded); its LE header's offset and size, 0 if it is not there */
static unsigned long w3_find(int h, const char *name, unsigned long *size)
{
    unsigned char hdr[16], ent[16];
    unsigned long w3;
    int i, n;

    if (!readat(h, 0x3C, hdr, 4)) return 0;
    w3 = ld32(hdr);
    if (!readat(h, w3, hdr, 16) || hdr[0] != 'W' || hdr[1] != '3') return 0;
    n = ld16(hdr + 4);
    for (i = 0; i < n; i++) {
        if (!readat(h, w3 + 16 + i * 16UL, ent, 16)) return 0;
        if (!_fmemicmp(ent, name, 8)) {
            *size = ld32(ent + 12);
            return ld32(ent + 8);
        }
    }
    return 0;
}

/* Load the VMM module ("WIN386") of our own W3 table into the window at
 * info.img_off. Returns 0 on error. */
static int load_vmm(void)
{
    int h, ok;
    unsigned long off, size;

    h = open(ownpath, O_RDONLY | O_BINARY);
    if (h < 0) return 0;
    img_next = info.img_off;
    off = w3_find(h, "WIN386  ", &size);
    ok = off && load_le(h, off, size, &info.entry_lin, NULL);
    close(h);
    return ok;
}

/* ---- the VxDs (SYSTEM.INI [386Enh]) ----
 * Windows 3.1 loads the devices that [386Enh] names: device= lines and
 * the keys that name a device (mouse=*vmd, display=*vddvga,
 * keyboard=*vkd, network=*dosnet,*vnetbios, ebios=*ebios: the default
 * SYSTEM.INI's). "*name" is a module of WIN386.EXE's W3 table, anything
 * else a file in WIN386's directory (observed: C:\WINDOWS\SYSTEM\
 * vtdapi.386, the name as written). A name not found gives the observed
 * message and "Press a key to continue", and Windows goes on without it
 * (ARCHITECTURE.md 12.2). w16's own devices are part of its VMM module
 * for now: the built-in names Windows 3.1 has are accepted as provided.
 * UNVERIFIED: which other keys Windows 3.1 reads devices from, and what
 * it does with a name given twice (w16 loads it once). */
static const char *const builtin[] = {
    "vnetbios", "dosnet", "ebios", "vddvga", "vtd",
    "v86mmgr", "pageswap", "dosmgr",
    "wshell", "blockdev", "pagefile", "vfd", "parity", "biosxlat",
    "vmcpd", "combuff", "cdpscsi", "int13", "wdctrl", "qemmfix",
    /* (Windows for Workgroups 3.11's own: its SYSTEM.INI names them) */
    "vpd", "vwc", "netbeui", 0
};
/* the [386Enh] keys devices are named in: Windows 3.1's loader reads
   DEVICE, DISPLAY, MOUSE, KEYBOARD, NETWORK, EBIOS, FASTDISK, TRANSPORT,
   NETCARD and SECONDNET; Windows for Workgroups 3.11's Network Setup puts
   NDIS and Windows Sockets in NETMISC too */
static const char *const devkeys[] = {
    "device", "mouse", "display", "keyboard", "network", "ebios", "fastdisk", "transport", "netcard",
    "secondnet", "netmisc", 0
};
#define MAXNAME 80
static char done_names[2048];       /* the names handled, each NUL ended */
static unsigned done_len;
static unsigned long __far *vxd_ddb;     /* the DDBs' linear addresses, in load order */
static unsigned long __far *vxd_base;    /* each one's image start (linear), for the VMM's messages */
static unsigned vxd_cap;
static unsigned long __far *vxd_ref;     /* each one's reference data (its real-mode initialisation's EDX) */

/* ---- the profile service a real-mode initialisation calls (the WIN386
 * loader specification, 4.3: AX 0 Get_Profile_String, 1
 * Get_Next_Profile_String, 2 eight bytes for the handoff, 3 boolean, 4
 * decimal, 5 hexadecimal), over SYSTEM.INI's text: a section (DS:SI; 0
 * [386Enh]) and a key (DS:DI); a string comes back in ES:DX, NUL ended.
 * A number comes back in ECX, the default going in there too: kept, with
 * carry, when the key is absent; EAX (the function) is left as it was.
 * Observed under Windows for Workgroups 3.11's loader (VXR.386, a probe
 * VxD's real-mode initialisation, 2026-12-16): boolean "no" ECX 0,
 * decimal 20 ECX 14h, hexadecimal 03E8 ECX 3E8h, carry clear; an absent
 * key ECX the default and carry set. Until then w16 answered in EAX and
 * left ECX: Windows for Workgroups' SERVER, whose default is ECX
 * FFFFFFFFh, read [Network] EnableSharing=no as yes, asked to be loaded
 * and then refused DOS 4.00 with a message, where Windows leaves it out
 * without one ---- */
struct rmframe {                    /* ldrasm.asm's rm_svc: the caller's registers */
    unsigned short es, ds;
    unsigned long edi, esi, ebp, esp, ebx, edx, ecx, eax;
};
static unsigned rm_seg;             /* (vmmtrace=4: the stepped initialisation's segment) */
static unsigned rm_steps;           /* (vmmtrace=4: the steps written, 3000 from the call and from each profile call) */
static char rm_val[256];            /* the last string given */
static char __far *rm_after;        /* where it was found: the next one is looked for after it */
static char rm_sec[40];

static int rm_ieq(const char __far *a, const char __far *b, unsigned n)
{
    while (n--) {
        char x = *a++, y = *b++;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
    }
    return 1;
}

/* a key's value in a section from q on (the line after it in *next) */
static char __far *rm_find(const char *sec, const char __far *key, char __far *q, char __far **next)
{
    unsigned sn = strlen(sec), kn = _fstrlen(key);
    int in = 0;
    /* (from a place inside the section: in it) */
    if (q != ini) in = 1;
    while (q && *q) {
        char __far *l = q, __far *e;
        while (*l == ' ' || *l == '\t') l++;
        for (e = q; *e && *e != '\r' && *e != '\n'; e++)
            ;
        if (*l == '[')
            in = rm_ieq(l + 1, sec, sn) && l[1 + sn] == ']';
        else if (in && rm_ieq(l, key, kn)) {
            char __far *v = l + kn;
            while (*v == ' ' || *v == '\t') v++;
            if (*v == '=') {
                v++;
                while (*v == ' ' || *v == '\t') v++;
                *next = e;
                return v;
            }
        }
        q = e;
        while (*q == '\r' || *q == '\n') q++;
    }
    return 0;
}

static int rm_value(const char *sec, const char __far *key, char __far *from)
{
    char __far *nx, __far *v = rm_find(sec, key, from, &nx);
    unsigned i = 0;
    if (!v) return 0;
    while (v[i] && v[i] != '\r' && v[i] != '\n' && i < sizeof rm_val - 1) { rm_val[i] = v[i]; i++; }
    while (i && (rm_val[i - 1] == ' ' || rm_val[i - 1] == '\t')) i--;
    rm_val[i] = 0;
    rm_after = nx;
    return 1;
}

static void ldr_log(const char *s, unsigned long a, unsigned long b);

int __cdecl rm_service(struct rmframe *f)
{
    char __far *key = (char __far *)MK_FP(f->ds, (unsigned)f->edi);
    unsigned fn = (unsigned)f->eax & 0xFFFF, i = 0;
    ldr_log("LDR: profile service ax, ds:di", f->eax, ((unsigned long)f->ds << 16) | (unsigned)f->edi);
    rm_steps = 0;
    if (fn == 0 || fn >= 3) {
        const char __far *s = (unsigned)f->esi ? (const char __far *)MK_FP(f->ds, (unsigned)f->esi) : "386Enh";
        while (s[i] && i < sizeof rm_sec - 1) { rm_sec[i] = s[i]; i++; }
        rm_sec[i] = 0;
    }
    {
        /* (the trace: the section and the key asked) */
        char t[80];
        unsigned k = 0, j;
        const char *h = "LDR: profile [";
        while (*h) t[k++] = *h++;
        for (j = 0; rm_sec[j] && k < 40; j++) t[k++] = rm_sec[j];
        t[k++] = ']';
        t[k++] = ' ';
        for (j = 0; key[j] && k < 76; j++) t[k++] = key[j];
        t[k] = 0;
        ldr_log(t, f->eax, f->ebx);
    }
    switch (fn) {
    case 0:
    case 1:
        if (!rm_value(rm_sec, key, fn == 0 ? ini : rm_after)) return 1;
        f->es = FP_SEG((char __far *)rm_val);
        f->edx = (f->edx & 0xFFFF0000UL) | FP_OFF((char __far *)rm_val);
        return 0;
    case 2:
        return 0;                   /* (the handoff's eight bytes: UNVERIFIED what reads them) */
    case 3: case 4: case 5: {
        unsigned long n = 0;
        int neg = 0, any = 0;
        char *v = rm_val;
        if (!rm_value(rm_sec, key, ini)) return 1;  /* (ECX the default, kept) */
        if (fn == 3) {
            char c = rm_val[0] | 0x20;
            if (c == 'y' || c == 't' || c == '1' || (c == 'o' && (rm_val[1] | 0x20) == 'n')) f->ecx = 0xFFFFFFFFUL;
            else if (c == 'n' || c == 'f' || c == '0' || (c == 'o' && (rm_val[1] | 0x20) == 'f')) f->ecx = 0;
            else return 1;
            ldr_log("LDR: profile boolean", f->ecx, 0);
            return 0;
        }
        if (*v == '-') { neg = 1; v++; }
        for (; *v; v++) {
            int d = *v >= '0' && *v <= '9' ? *v - '0'
                  : fn == 5 && (*v | 0x20) >= 'a' && (*v | 0x20) <= 'f' ? (*v | 0x20) - 'a' + 10 : -1;
            if (d < 0) break;
            n = n * (fn == 5 ? 16 : 10) + d;
            any = 1;
        }
        if (!any) return 1;
        f->ecx = neg ? (unsigned long)-(long)n : n;
        return 0;
    }
    }
    return 1;
}

/* a line to COM1 while the loader works, with [w16] vmmtrace (the VMM's
   trace goes there after it): polled, 3F8h as the VMM's */
static void ldr_log(const char *s, unsigned long a, unsigned long b)
{
    static int on = -1;
    char t[120];
    unsigned i = 0, k;
    unsigned long v[2];
    if (on < 0) {
        char __far *q;
        on = 0;
        for (q = ini; q && *q; q++)
            if ((*q == 'v' || *q == 'V') && !_fmemicmp(q, "vmmtrace=", 9) && q[9] >= '1' && q[9] <= '4') on = 1;
    }
    if (!on) return;
    while (*s && i < 80) t[i++] = *s++;
    v[0] = a; v[1] = b;
    for (k = 0; k < 2; k++) {
        int d;
        t[i++] = ' ';
        for (d = 28; d >= 0; d -= 4) t[i++] = "0123456789ABCDEF"[(v[k] >> d) & 15];
    }
    t[i++] = '\r'; t[i++] = '\n';
    for (k = 0; k < i; k++) {
        unsigned n = 0;
        while (!(inp(0x3FD) & 0x20) && ++n < 60000u)
            ;
        outp(0x3F8, t[k]);
    }
}

/* the single-step trace of a real-mode initialisation ([w16] vmmtrace=4):
   each instruction's CS:IP and registers to COM1, at most 3000 */
struct rmstep { unsigned short es, ds; unsigned long edi, esi, ebp, esp, ebx, edx, ecx, eax;
                unsigned short bp, ip, cs, flags; };
void __cdecl rm_step(struct rmstep *f)
{
    if (f->cs != rm_seg) return;        /* (the initialisation's own steps only) */
    if (rm_steps >= 3000) return;
    rm_steps++;
    ldr_log("S cs:ip ax", ((unsigned long)f->cs << 16) | f->ip, f->eax);
    ldr_log("  ebx edx", f->ebx, f->edx);
    ldr_log("  ecx flags", f->ecx, f->flags);
    if (((unsigned)f->eax >> 8) == 0x3D || ((unsigned)f->eax >> 8) == 0x6C) {
        /* (a DOS open about to be made: the name it asks for, DS:DX) */
        char t[48];
        const char __far *n = (const char __far *)MK_FP(f->ds, (unsigned)f->edx);
        unsigned k = 0;
        t[k++] = 'N'; t[k++] = ' ';
        while (k < sizeof t - 1 && n[k - 2] >= ' ' && n[k - 2] < 127) { t[k] = n[k - 2]; k++; }
        t[k] = 0;
        ldr_log(t, 0, 0);
    }
}
void __cdecl rm_step_isr(void);
void __cdecl rmc_tf_set(int on);

struct rmcall { unsigned long eax, ebx, ecx, edx, esi; unsigned short seg, ip, ds_out; };
int __cdecl rm_init_call(struct rmcall *c);
unsigned long __cdecl rm_svc_ptr(void);

/* the loaded module's real-mode initialisation, if it has one: its answer
 * (0 load it, 1 not this device, 2 not Windows) and its reference data */
static unsigned run_rm_init(unsigned long *ref)
{
    static unsigned seg;
    struct rmcall c;
    *ref = 0;
    if (!rm_have) return 0;
    if (!seg && _dos_allocmem(0x401, &seg)) { seg = 0; return 0; }   /* (16 KB and the stub) */
    _fmemcpy(MK_FP(seg, 0), rm_buf, 0x4000);
    *(unsigned char __far *)MK_FP(seg, 0x4000) = 0xCB;     /* RETF: its RET comes back to the loader */
    c.eax = info.win_ver;               /* (3.11's NDIS.386 refuses 3.10) */
    c.ebx = 0;                          /* (no duplicate, nothing from 1605h) */
    c.ecx = rm_svc_ptr();
    c.edx = 0;
    c.esi = *(unsigned __far *)MK_FP(_psp, 0x2C);
    c.seg = seg;
    c.ip = rm_ip;
    ldr_log("LDR: real-mode init at seg:ip", ((unsigned long)seg << 16) | rm_ip, c.ecx);
    if (ini_w16_one("vmmtrace")) {
        /* (tracing: text mode, so what an initialisation prints is seen) */
        static int textmode;
        union REGS r;
        if (!textmode) { r.x.ax = 0x0003; int86(0x10, &r, &r); textmode = 1; }
    }
    {
        /* (vmmtrace=4: stepped, INT 1 ours for the call) */
        int step = 0;
        char __far *q;
        void (__interrupt __far *old1)() = 0;
        for (q = ini; q && *q; q++)
            if ((*q == 'v' || *q == 'V') && !_fmemicmp(q, "vmmtrace=4", 10)) step = 1;
        if (step) {
            rm_steps = 0;               /* (each initialisation its own 3000) */
            rm_seg = seg;
            old1 = _dos_getvect(1);
            _dos_setvect(1, (void (__interrupt __far *)())rm_step_isr);
            rmc_tf_set(1);
        }
        rm_init_call(&c);
        if (step) { rmc_tf_set(0); _dos_setvect(1, old1); }
    }
    ldr_log("LDR: real-mode init done: eax edx", c.eax, c.edx);
    *ref = c.edx;
    return (unsigned)c.eax & 0x7FFF;
}

static void wait_key(void)
{
    union REGS r;
    r.h.ah = 0x00;
    int86(0x16, &r, &r);
}

static void device_missing(const char *name)
{
    out("Cannot find a device file that may be needed to run w16 in\r\n"
        "386 enhanced mode.\r\n\r\nYou need to run the Setup program again.\r\n");
    out(name);
    if (le_fail && ini_w16_one("vmmtrace")) {
        /* (w16's own: which of the loader's checks refused it) */
        char t[8];
        unsigned v = le_fail, k = sizeof t - 1;
        t[k] = 0;
        do { t[--k] = (char)('0' + v % 10); v /= 10; } while (v && k);
        out("\r\n(w16: refused at ldr.c line ");
        out(t + k);
        out(")");
    }
    le_fail = 0;
    out("\r\nPress a key to continue\r\n");
    wait_key();
}

static int name_done(const char *name)
{
    unsigned i = 0, n = strlen(name) + 1;
    while (i < done_len) {
        if (!stricmp(done_names + i, name)) return 1;
        i += strlen(done_names + i) + 1;
    }
    if (done_len + n <= sizeof(done_names)) {
        strcpy(done_names + done_len, name);
        done_len += n;
    }
    return 0;
}

/* a device= name that loads w16's own W32S device: W32S.386 by itself or
 * at the end of a path, unless [w16] W32SReplace=0 */
static int w32s_name(const char *name)
{
    unsigned n = strlen(name);
    return n >= 8 && !stricmp(name + n - 8, "W32S.386")
        && (n == 8 || name[n - 9] == '\\' || name[n - 9] == '/' || name[n - 9] == ':')
        && !ini_w16_zero("W32SReplace");
}
static int w32s_seen;               /* load_devices(1): a W32S line found */

/* Win32s installed beside this WIN386 (W32SYS.DLL in its directory, as
 * Win32s Setup and w16's install tree put it), unless [w16]
 * W32SReplace=0: w16's own W32S device is then loaded without a device=
 * line for it, so that SYSTEM.INI names nothing Microsoft's WIN386 would
 * look for as a file (the install tree under Microsoft's WIN386, the
 * boot test's reference side). A w16 extension. */
static int w32s_installed(void)
{
    char path[160];
    int h;
    if (strlen(sysdir) + 11 >= sizeof(path) || ini_w16_zero("W32SReplace")) return 0;
    strcpy(path, sysdir);
    strcat(path, "W32SYS.DLL");
    h = open(path, O_RDONLY | O_BINARY);
    if (h < 0) return 0;
    close(h);
    return 1;
}

/* Windows for Workgroups 3.11? (its [386Enh] loads ifsmgr.386, 3.1's has
 * no such device): its WIN386 is version 3.11, and its NDIS.386 refuses
 * a 3.10 one in its real-mode initialisation */
static unsigned long win_version(void)
{
    char __far *q;
    for (q = ini; q && *q; q++)
        if ((*q == 'i' || *q == 'I') && !_fmemicmp(q, "ifsmgr.386", 10))
            return 0x030B;
    return 0x030A;
}

unsigned wdctrl_rm_init(unsigned long win_ver, unsigned long *ref);     /* wdprobe.c */

static void load_device(const char *name)
{
    char path[160];
    unsigned long off = 0, size = 0, ddb, base = W386_VMM_LIN + img_next, ref = 0;
    unsigned char hdr[4];
    int h, i, ok = 0;

    {
        /* Win32s's device: a device= line naming W32S.386 (Win32s
         * Setup writes the full path, C:\WINDOWS\SYSTEM\WIN32S\W32S.386)
         * loads w16's own W32S module from WIN386.EXE's W3 table instead
         * of Microsoft's file, which needs the internals of Microsoft's
         * VMM (ARCHITECTURE.md 12.18, 12.20). [w16] W32SReplace=0 loads
         * the file as written. Named before the check for a device
         * already loaded: with Win32s installed WIN386 loads it without
         * a line (load_devices), and any number of lines load it once. */
        if (*name && w32s_name(name)) name = "*W32S";
    }
    if (!*name || name_done(name)) return;
    if (name[0] == '*') {
        char mod[9];
        for (i = 0; i < 8; i++) mod[i] = ' ';
        mod[8] = 0;
        for (i = 0; i < 8 && name[1 + i]; i++) mod[i] = name[1 + i];
        h = open(ownpath, O_RDONLY | O_BINARY);
        if (h >= 0) {
            if (stricmp(name + 1, "win386") && (off = w3_find(h, mod, &size)) != 0)
                ok = load_le(h, off, size, NULL, &ddb);
            close(h);
        }
        if (!off) {
            for (i = 0; builtin[i]; i++)
                if (!stricmp(builtin[i], name + 1)) return;     /* w16's VMM provides it */
            device_missing(name);
            return;
        }
    } else {
        /* a name with a drive or starting at a root is a path as written
           (Visual C++ 1.52's Setup writes device=C:\MSVC\BIN\dosxnt.386);
           any other is in WIN386's directory */
        int full = name[0] && name[1] == ':' || name[0] == '\\' || name[0] == '/';
        if ((full ? 0 : strlen(sysdir)) + strlen(name) >= sizeof(path)) { device_missing(name); return; }
        path[0] = 0;
        if (!full) strcpy(path, sysdir);
        strcat(path, name);
        h = open(path, O_RDONLY | O_BINARY);
        if (h < 0) { device_missing(name); return; }
        /* an LE file: MZ stub, e_lfanew -> LE; its sections up to the data pages */
        if (readat(h, 0x3C, hdr, 4)) {
            off = ld32(hdr);
            if (readat(h, off + 0x80, hdr, 4) && ld32(hdr) > off)
                ok = load_le(h, off, ld32(hdr) - off, NULL, &ddb);
        }
        close(h);
    }
    if (!ok) {
        /* UNVERIFIED: what Windows 3.1 says for a file that is not a VxD */
        device_missing(name);
        return;
    }
    if (rm_have) {
        char t[60];
        unsigned k = 0;
        const char *m = "LDR: device ";
        while (*m) t[k++] = *m++;
        for (m = name; *m && k < sizeof t - 1; m++) t[k++] = *m;
        t[k] = 0;
        ldr_log(t, 0, 0);
    }
    {
        /* its real-mode initialisation (the loader specification, 4.3):
           1 leaves the device out, 2 ends Windows (8000h: without a
           message; UNVERIFIED the messages Windows gives) */
        unsigned r;
        if (!rm_have && !stricmp(name, "*wdctrl")) {
            /* w16's WDCTRL: its real-mode checks are the loader's
               (wdprobe.c), its answer its reference data */
            r = wdctrl_rm_init(info.win_ver, &ref) & 0x7FFF;
        } else
            r = run_rm_init(&ref);
        if (r == 1) return;
        if (r == 2) fail("A device's initialisation stopped w16 in 386 enhanced mode.\r\n");
    }
    if (info.vxd_count == vxd_cap) {
        unsigned long __far *nl = _frealloc(vxd_ddb, (vxd_cap ? vxd_cap * 2 : 16) * 4UL);
        unsigned long __far *nb;
        if (!nl) { device_missing(name); return; }      /* UNVERIFIED */
        vxd_ddb = nl;
        nb = _frealloc(vxd_base, (vxd_cap ? vxd_cap * 2 : 16) * 4UL);
        if (!nb) { device_missing(name); return; }
        vxd_base = nb;
        nb = _frealloc(vxd_ref, (vxd_cap ? vxd_cap * 2 : 16) * 4UL);
        if (!nb) { device_missing(name); return; }
        vxd_ref = nb;
        vxd_cap = vxd_cap ? vxd_cap * 2 : 16;
    }
    vxd_base[(unsigned)info.vxd_count] = base;
    vxd_ref[(unsigned)info.vxd_count] = ref;
    vxd_ddb[(unsigned)info.vxd_count++] = ddb;
}

/* every device the [386Enh] keys name, in the file's order; with scan,
 * nothing is loaded: w32s_seen says whether w16's W32S device will be */
static void load_devices(int scan)
{
    char __far *q = ini;
    char key[16], val[MAXNAME + 1];
    int in386 = 0, i, n;

    while (q && *q) {
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '[') {
            in386 = !_fmemicmp(q, "[386Enh]", 8);
        } else if (in386) {
            n = 0;
            while (*q && *q != '=' && *q != '\r' && *q != '\n' && n < (int)sizeof(key) - 1)
                key[n++] = *q++;
            while (n && (key[n - 1] == ' ' || key[n - 1] == '\t')) n--;
            key[n] = 0;
            if (*q == '=') {
                for (i = 0; devkeys[i]; i++)
                    if (!stricmp(key, devkeys[i])) break;
                q++;
                if (devkeys[i]) {
                    /* a comma-separated list of names */
                    for (;;) {
                        while (*q == ' ' || *q == '\t') q++;
                        n = 0;
                        while (*q && *q != ',' && *q != '\r' && *q != '\n' && *q != ';' && n < MAXNAME)
                            val[n++] = *q++;
                        while (n && (val[n - 1] == ' ' || val[n - 1] == '\t')) n--;
                        val[n] = 0;
                        if (!scan) load_device(val);
                        else if (w32s_name(val)) w32s_seen = 1;
                        if (*q != ',') break;
                        q++;
                    }
                }
            }
        }
        while (*q && *q != '\n') q++;
        if (*q) q++;
    }
    /* (Win32s installed without a device= line for it: above) */
    if (scan && !w32s_seen && w32s_installed()) w32s_seen = 1;
    if (!scan && w32s_seen) load_device("*W32S");
}

/* the DDB list into the image after the modules, for the VMM, then the
 * images' starts (the VMM names the device a call came from by them) */
static int put_vxd_list(void)
{
    if (!info.vxd_count) return 1;
    info.vxd_list = img_next;
    /* (the DDBs, the images' starts, the reference data) */
    if (img_next + info.vxd_count * 12 + 64 * PAGE > info.xms_size) return 0;
    if (!xms_move_to(img_next, vxd_ddb, info.vxd_count * 4)) return 0;
    if (!xms_move_to(img_next + info.vxd_count * 4, vxd_base, info.vxd_count * 4)) return 0;
    if (!xms_move_to(img_next + info.vxd_count * 8, vxd_ref, info.vxd_count * 4)) return 0;
    img_next += (info.vxd_count * 12 + PAGE - 1) & ~(PAGE - 1);
    return 1;
}


/* Page directory (window offset 0), the identity table for the first 4 MB
 * (only the first megabyte and the HMA are present), and the tables that
 * map the window at W386_VMM_LIN. */
static int build_page_tables(void)
{
    unsigned long __far *pt = (unsigned long __far *)page;
    unsigned long i, t;

    _fmemset(page, 0, (unsigned)PAGE);
    pt[0] = (info.xms_phys + PAGE) | 7;                 /* user, writable, present */
    for (t = 0; t < info.pt_count; t++)
        pt[(W386_VMM_LIN >> 22) + t] = (info.xms_phys + (2 + t) * PAGE) | 3;
    if (!xms_move_to(0, page, PAGE)) return 0;
    _fmemset(page, 0, (unsigned)PAGE);
    for (i = 0; i < 0x110; i++)
        pt[i] = (i * PAGE) | 7;
    if (!xms_move_to(PAGE, page, PAGE)) return 0;
    for (t = 0; t < info.pt_count; t++) {
        for (i = 0; i < 1024; i++) {
            unsigned long off = (t * 1024 + i) * PAGE;
            pt[(unsigned)i] = off < info.xms_size ? ((info.xms_phys + off) | 3) : 0;
        }
        if (!xms_move_to((2 + t) * PAGE, page, PAGE)) return 0;
    }
    return 1;
}

/* EXEC KRNL386.EXE with our own command tail, FCBs and environment. */
static int run_kernel(void)
{
    static struct {
        unsigned env;
        void __far *tail, __far *fcb1, __far *fcb2;
    } pb;
    union REGS r;
    struct SREGS sr;

    pb.env = 0;
    pb.tail = MK_FP(_psp, 0x80);
    pb.fcb1 = MK_FP(_psp, 0x5C);
    pb.fcb2 = MK_FP(_psp, 0x6C);
    segread(&sr);
    sr.es = sr.ds;
    r.x.ax = 0x4B00;
    r.x.dx = (unsigned)krnlpath;
    r.x.bx = (unsigned)&pb;
    intdosx(&r, &r, &sr);
    if (r.x.cflag) {
        out("Cannot find or load required file KRNL386.EXE. The file was not found.\r\n");
        return 0xFF;
    }
    r.h.ah = 0x4D;
    intdos(&r, &r);
    return r.h.al;
}

static void broadcast_1606(void)
{
    union REGS r;
    r.x.ax = 0x1606;
    r.x.dx = 0;
    int86(0x2F, &r, &r);
}

/**
 * @brief BLOCKDEV's real-mode initialisation: what it learns of DOS
 *        before protected mode, handed to its Sys_Critical_Init in EDX.
 *
 * Bit 0: SMARTDrive 3 or later double-buffers ("SMARTAAR", a character
 * device: IOCTL read of 2Ch bytes, the version at 0Eh, double-buffering
 * at 09h). Bit 1: DOS has INT 2Fh AH=13h (its disk handler exchange):
 * called with a handler of our own (STC, RETF 2) for both vectors, DOS
 * answers with its own, which go straight back.
 * @return the flags
 */
static unsigned long bd_rm_probe(void)
{
    static unsigned char dummy[4] = { 0xF9, 0xCA, 0x02, 0x00 };    /* stc; retf 2 */
    static unsigned char buf[0x2C];
    union REGS r;
    struct SREGS sr;
    unsigned long flags = 0;
    unsigned h;
    segread(&sr);
    r.x.ax = 0x3D00;
    r.x.dx = (unsigned)"SMARTAAR";
    intdosx(&r, &r, &sr);
    if (!r.x.cflag) {
        h = r.x.ax;
        r.x.ax = 0x4400;
        r.x.bx = h;
        intdos(&r, &r);
        if (!r.x.cflag && (r.x.dx & 0x80)) {
            r.x.ax = 0x4402;
            r.x.bx = h;
            r.x.cx = sizeof buf;
            r.x.dx = (unsigned)buf;
            segread(&sr);
            intdosx(&r, &r, &sr);
            if (!r.x.cflag && buf[0x0E] >= 3 && buf[0x09])
                flags |= 1;
        }
        r.h.ah = 0x3E;
        r.x.bx = h;
        intdos(&r, &r);
    }
    segread(&sr);
    r.h.ah = 0x13;
    r.x.dx = r.x.bx = (unsigned)dummy;
    sr.es = sr.ds;
    int86x(0x2F, &r, &r, &sr);
    if (sr.ds != FP_SEG((void far *)dummy) || r.x.dx != (unsigned)dummy) {
        /* DOS's: its two handlers back as they were */
        r.h.ah = 0x13;
        int86x(0x2F, &r, &r, &sr);
        flags |= 2;
    }
    return flags;
}

static unsigned char __far dos_vectors[1024];   /* DOS's interrupt vectors before Windows */
static unsigned dos_mcb_seg;                    /* the first free arena after the loader's blocks */
static unsigned char dos_mcb[16];

/** @brief Prints without DOS. */
static void bios_out(const char *s)
{
    union REGS r;
    for (; *s; s++) {
        r.h.ah = 0x0E;
        r.h.al = *s;
        r.x.bx = 7;
        int86(0x10, &r, &r);
    }
}

/**
 * @brief The VMM ended Windows for an error (its message in fatalmsg):
 *        called from rm_tramp in real mode, interrupts off, on a stack of
 *        its own, at whatever point Windows was. DOS gets back what
 *        Windows had changed, the message is shown, and WIN386 ends; if
 *        DOS was in the middle of a call, going on could damage the
 *        disk: the computer stops with the message.
 */
void __cdecl fatal_exit(void)
{
    struct xregs x;
    union REGS r;
    int n;
    _fmemcpy(MK_FP(0, 0), dos_vectors, sizeof dos_vectors);
    _fmemcpy(MK_FP(dos_mcb_seg, 0), dos_mcb, sizeof dos_mcb);   /* KRNL386's memory is free again */
    outp(0x21, pic_mask1);
    outp(0xA1, pic_mask2);
    for (n = 0; n < 64 && (inp(0x64) & 1); n++) inp(0x60);      /* keys nobody took */
    *(unsigned __far *)MK_FP(0x40, 0x17) &= 0x00F0;             /* no Shift, Ctrl or Alt held */
    *(unsigned __far *)MK_FP(0x40, 0x1C) = *(unsigned __far *)MK_FP(0x40, 0x1A);
    outp(0x20, 0x20);
    outp(0xA0, 0x20);
    _enable();
    text_mode_done = 0;
    text_mode_once();
    if (info.fatal_busy) {
        bios_out(fatalmsg);
        bios_out("\r\nMS-DOS was busy and cannot go on. Start the computer again.\r\n");
        for (;;) ;
    }
    x.ax = 0x0400; xms_call(&x);        /* global A20 off */
    xms_free_all();
    swap_cleanup();
    out(fatalmsg);
    broadcast_1606();
    r.x.ax = 0x4CFF;                    /* UNVERIFIED exit code */
    intdos(&r, &r);
    for (;;) ;
}

int main(int argc, char **argv)
{
    union REGS r;
    struct SREGS sr;
    struct xregs x;
    char *p;
    int code, use3;
    unsigned long kb, phys, wmax;

    (void)argc;
    if (!cpu_is_386()) {
        /* UNVERIFIED: Windows 3.1's WIN386 hung in DOSBox-X on an 80286 */
        fail("Cannot run w16 in 386 enhanced mode on this processor.\r\n");
    }
    if (cpu_msw() & 1) {
        /* UNVERIFIED wording; GEMMIS/the 1605h V86 callback is handled below,
         * a V86 monitor without it is not */
    }
    /* DOS 3 to 9 (OS/2's DOS boxes report 10 and up), not in a 386
     * enhanced mode Windows already (INT 2Fh 1600h: AL 0 or 80h without
     * one), not loaded high (allocation strategy bit 7), as the loader
     * specification has Windows 3.1's WIN386 check (UNVERIFIED wording:
     * w16's for its) */
    r.x.ax = 0x3000;
    intdos(&r, &r);
    if (r.h.al < 3 || r.h.al >= 10)
        fail("Cannot run w16 in 386 enhanced mode with this version of MS-DOS.\r\n");
    r.x.ax = 0x1600;
    int86(0x2F, &r, &r);
    if (r.h.al != 0 && r.h.al != 0x80)
        fail("w16 is already running in 386 enhanced mode.\r\n");
    r.x.ax = 0x5800;
    intdos(&r, &r);
    if (!r.x.cflag && (r.h.al & 0x80))
        fail("You should not attempt to load w16 high.\r\n");
    /* where we are: SYSTEM.INI and KRNL386.EXE are found from here (a
     * DOS path is shorter than the buffers less the names added) */
    if (strlen(argv[0]) >= sizeof(ownpath) - 16)
        fail("Cannot find or load required file WIN386.EXE.\r\n");      /* UNVERIFIED */
    strcpy(ownpath, argv[0]);
    strcpy(sysdir, ownpath);
    p = strrchr(sysdir, '\\');
    if (p) p[1] = 0; else sysdir[0] = 0;
    strcpy(inipath, sysdir);
    strcat(inipath, "SYSTEM.INI");
    if (!load_ini(inipath)) {
        /* the parent directory */
        strcpy(inipath, sysdir);
        p = inipath + strlen(inipath);
        if (p > inipath) p[-1] = 0;
        p = strrchr(inipath, '\\');
        if (p) p[1] = 0; else inipath[0] = 0;
        strcat(inipath, "SYSTEM.INI");
        if (!load_ini(inipath))
            fail("Cannot find the system initialization file needed to run w16.\r\n\r\n"
                 "You need to run the Setup program again.\r\n");
    }
    /* XMS */
    r.x.ax = 0x4300;
    int86(0x2F, &r, &r);
    if (r.h.al != 0x80)
        fail("Cannot run w16 in 386 enhanced mode with the currently installed\r\n"
             "extended memory driver.\r\n");
    r.x.ax = 0x4310;
    int86x(0x2F, &r, &r, &sr);
    xms_entry = MK_FP(sr.es, r.x.bx);
    strcpy(krnlpath, sysdir);
    strcat(krnlpath, "KRNL386.EXE");
    if (!exists(krnlpath))
        fail("Cannot find or load required file KRNL386.EXE. The file was not found.\r\n");

    /* INT 2Fh 1605h: ES:BX = DS:SI = 0, CX = 0, DX = 0 (Enhanced), DI = 030Ah */
    {
        union REGS b;
        struct SREGS bs;
        segread(&bs);
        b.x.ax = 0x1605;
        b.x.bx = 0; bs.es = 0;
        b.x.si = 0; bs.ds = 0;
        b.x.cx = 0;
        b.x.dx = 0;
        b.x.di = 0x030A;
        int86x(0x2F, &b, &b, &bs);
        if (b.x.cx) {
            broadcast_1606();
            exit(0xFF);         /* UNVERIFIED exit code */
        }
        v86cb_off = b.x.si;
        v86cb_seg = bs.ds;
        if (v86cb_seg | v86cb_off) {
            /* A V86 monitor (an EMM) offered its Enable/Disable callback.
             * Not supported yet (DOSBox-X's EMM does not run in V86 mode,
             * so it could not be tested). UNVERIFIED wording. */
            broadcast_1606();
            fail("Cannot run w16 in 386 enhanced mode with the currently installed\r\n"
                 "memory manager.\r\n");
        }
        /* ES:BX: the Win386_Startup_Info_Struc chain: its instance data
         * (vm.c). Not used yet: the VxDs it may name (ARCHITECTURE.md 12) */
        info.startup_info = (unsigned long)bs.es << 16 | b.x.bx;
    }

    /* all the extended memory: the largest free block. XMS 08h and 09h
     * count KB in 16 bits (65535 KB at most); with an XMS 3.0 driver w16
     * asks with 88h and 89h (32-bit counts) instead, unless SYSTEM.INI
     * says [w16] LargeMemory=0 (stock 3.1: ARCHITECTURE.md 12.3). At most
     * W386_WINDOW_MAX of it less W386_DEVAREA: the VMM's window ends below
     * the VMs' high linear windows, and the device memory _MapPhysToLinear
     * maps and the VMM's page blocks go after it. With w16's W32S device
     * (a device= line for W32S.386) at most W386_WINDOW_W32S: Win32s's
     * arena starts 16 directory entries past the window and must reach
     * B0000000h, where its system DLLs go, below C0000000h; with all of a
     * large memory (1 GB of a 2 GB machine) it started at C4000000h, every
     * reservation failed, and every Win32 program said Win32s was not
     * installed (ARCHITECTURE.md 12.20). */
    info.win_ver = win_version();
    load_devices(1);
    wmax = (w32s_seen ? W386_WINDOW_W32S : W386_WINDOW_MAX - W386_DEVAREA) / 1024;
    /* the HMA: in use by someone when Windows starts? (Windows 3.1's DOS
     * boxes then found it in use: XMS 01h gave 91h; ARCHITECTURE.md 12.13) */
    x.ax = 0x0100; x.bx = 0; x.dx = 0xFFFF;
    xms_call(&x);
    if (x.ax == 1) { x.ax = 0x0200; xms_call(&x); info.hma_used = 0; }
    else info.hma_used = (x.bx & 0xFF) == 0x91;
    ems_setup(&info);
    /* A20 on when Windows starts (XMS 07h): Windows 3.1's boxes then said
     * it was on at every query (DOSBox-X); off, they followed their own
     * calls (plain DOSBox) */
    x.ax = 0x0700; x.bx = 0;
    xms_call(&x);
    info.dos_high = x.ax == 1;
    xms_handle = 0;
    x.ax = 0x0000;
    xms_call(&x);
    use3 = x.ax >= 0x0300 && !ini_w16_zero("LargeMemory");
    if (use3) {
        struct xregs32 y;
        y.eax = 0x8800UL; y.ebx = 0; y.ecx = 0; y.edx = 0;
        xms_call32(&y);
        kb = y.eax;
        if (!(y.ebx & 0xFF) && kb >= 1024) {
            info.mem_kb = y.edx;
            if (kb > wmax) kb = wmax;
            y.eax = 0x8900UL; y.edx = kb;
            xms_call32(&y);
            if ((y.eax & 0xFFFF) == 1) xms_handle = (unsigned)y.edx;
        }
    }
    if (!xms_handle) {
        x.ax = 0x0800; x.bx = 0;
        xms_call(&x);
        kb = x.ax;
        info.mem_kb = x.dx;
        if (kb < 1024) {
            broadcast_1606();
            /* UNVERIFIED: Windows 3.1's own message for too little memory */
            fail("Not enough extended memory to run w16 in 386 enhanced mode.\r\n");
        }
        x.ax = 0x0900; x.dx = (unsigned)kb;
        xms_call(&x);
        if (x.ax != 1) { broadcast_1606(); fail("Not enough extended memory to run w16 in 386 enhanced mode.\r\n"); }
        xms_handle = x.dx;
    }
    x.ax = 0x0C00; x.dx = xms_handle;
    xms_call(&x);
    if (x.ax != 1) { broadcast_1606(); fail("Not enough extended memory to run w16 in 386 enhanced mode.\r\n"); }
    phys = ((unsigned long)x.dx << 16) | x.bx;
    xms_blk_off[0] = 0;
    xms_blk_len[0] = kb * 1024UL;
    /* more blocks while XMS gives them (08h/09h stop at 64 MB a block;
     * Windows 3.1's WIN386 used all of 128 MB: ARCHITECTURE.md 12.3).
     * The window is one physical run, so only a block that starts where
     * the last one ends (or in the same page) is kept. */
    while (xms_nmore < sizeof(xms_more) / sizeof(xms_more[0]) && kb < wmax) {
        unsigned long k2 = 0, p2;
        unsigned h = 0;
        if (use3) {
            struct xregs32 y;
            y.eax = 0x8800UL; y.ebx = 0; y.ecx = 0; y.edx = 0;
            xms_call32(&y);
            if (!(y.ebx & 0xFF) && y.eax >= 64) {
                k2 = y.eax;
                if (k2 > wmax - kb) k2 = wmax - kb;
                y.eax = 0x8900UL; y.edx = k2;
                xms_call32(&y);
                if ((y.eax & 0xFFFF) == 1) h = (unsigned)y.edx;
            }
        }
        if (!h) {
            x.ax = 0x0800; x.bx = 0;
            xms_call(&x);
            k2 = x.ax;
            if (k2 > wmax - kb) k2 = wmax - kb;
            if (k2 < 64) break;
            x.ax = 0x0900; x.dx = (unsigned)k2;
            xms_call(&x);
            if (x.ax != 1) break;
            h = x.dx;
        }
        x.ax = 0x0C00; x.dx = h;
        xms_call(&x);
        p2 = ((unsigned long)x.dx << 16) | x.bx;
        /* (a driver may give whole pages: 65535 KB from 08h/09h ends
         * 1 KB before the next block, which no one else can have) */
        if (x.ax != 1 || p2 < phys + kb * 1024UL || p2 - (phys + kb * 1024UL) >= PAGE) {
            if (x.ax == 1) { x.ax = 0x0D00; x.dx = h; xms_call(&x); }
            x.ax = 0x0A00; x.dx = h; xms_call(&x);
            break;
        }
        xms_more[xms_nmore++] = h;
        xms_blk_off[xms_nmore] = p2 - phys;
        xms_blk_len[xms_nmore] = k2 * 1024UL;
        kb = (p2 - phys) / 1024 + k2;
    }
    if (kb > wmax) kb = wmax;
    x.ax = 0x0300;                      /* global A20 on */
    xms_call(&x);
    if (x.ax != 1) {
        /* paging with A20 off would fold the window onto low memory */
        xms_free_all();
        broadcast_1606();
        fail("Cannot run w16 in 386 enhanced mode with the currently installed\r\n"
             "extended memory driver.\r\n");                          /* UNVERIFIED */
    }

    info.magic = W386_MAGIC;
    info.xms_phys = (phys + PAGE - 1) & ~(PAGE - 1);
    info.xms_size = (kb * 1024UL - (info.xms_phys - phys)) & ~(PAGE - 1);
    xms_skew = info.xms_phys - phys;
    info.pt_count = (info.xms_size + 0x3FFFFFUL) >> 22;
    info.img_off = (2 + info.pt_count) * PAGE;
    if (!page) page = _fmalloc((unsigned)PAGE);
    if (page && load_vmm()) {
        load_devices(0);
        if (!put_vxd_list()) info.vxd_count = 0;
        info.img_size = img_next - info.img_off;
    }
    if (!info.img_size || !build_page_tables()) {
        xms_free_all();
        broadcast_1606();
        fail("Cannot find or load required file WIN386.EXE.\r\n");      /* UNVERIFIED */
    }
    segread(&sr);
    info.info_lin = ((unsigned long)sr.ds << 4) + (unsigned)&info;
    info.ldr_cs = sr.cs;
    info.ldr_ds = sr.ds;
    info.bp_off = bp_table_off();
    info.bp_count = 64;
    info.rm_tramp = rm_tramp_off();
    info.refstk_seg = sr.ds;
    info.refstk_top = (unsigned)(refstk + sizeof(refstk) - 16);
    info.psp = _psp;
    info.tail_lin = ((unsigned long)_psp << 4) + 0x80;
    segread(&sr);
    info.fatal_lin = ((unsigned long)sr.ds << 4) + (unsigned)fatalmsg;
    memset(pmbp, 0xF4, sizeof(pmbp));
    info.pmbp_off = (unsigned)pmbp;
    info.pmbp_count = sizeof(pmbp);
    r.x.ax = 0x5D06;                    /* the swappable data area: current PSP */
    intdosx(&r, &r, &sr);
    info.sda_lin = r.x.cflag ? 0 : ((unsigned long)sr.ds << 4) + r.x.si;
    /* its size (MS-DOS 4.00: CX the part swapped while in DOS, DX the
     * part always swapped; a DOS VM gets a copy of its own) */
    info.sda_size = r.x.cflag ? 0 : (r.x.cx > r.x.dx ? r.x.cx : r.x.dx);
    {   /* the current directory structure: LASTDRIVE entries of 58h bytes
         * (MS-DOS 4.00 and later; 3.x: 51h) at the list of lists' +16h */
        unsigned char far *lol;
        unsigned major;
        r.x.ax = 0x3000;                /* (AL 0: BH the OEM number) */
        intdos(&r, &r);
        major = r.h.al;
        info.dos_oem = r.h.bh | (unsigned long)(major << 8 | r.h.ah) << 16;
        {
            /* the start-up information services' (Get_Exec_Path,
               Get_Config_Directory, Get_Environment_String,
               Get_DOS_Vectors) */
            char *q;
            void (__interrupt __far *v)();
            strcpy(cfgdir, inipath);
            q = strrchr(cfgdir, '\\');
            if (q) q[1] = 0; else cfgdir[0] = 0;
            info.exec_dir_lin = ((unsigned long)FP_SEG((char __far *)sysdir) << 4) + FP_OFF((char __far *)sysdir);
            info.cfg_dir_lin = ((unsigned long)FP_SEG((char __far *)cfgdir) << 4) + FP_OFF((char __far *)cfgdir);
            info.env_seg = *(unsigned __far *)MK_FP(_psp, 0x2C);
            v = _dos_getvect(0x21);
            info.dos_int21 = ((unsigned long)FP_SEG(v) << 16) | FP_OFF(v);
            v = _dos_getvect(0x2F);
            info.dos_int2f = ((unsigned long)FP_SEG(v) << 16) | FP_OFF(v);
        }
        r.h.ah = 0x52;
        sr.es = 0;
        intdosx(&r, &r, &sr);
        lol = (unsigned char far *)MK_FP(sr.es, r.x.bx);
        if (sr.es) {
            /* the system file tables' chain (the list's +4: a next pointer,
             * offset FFFFh at the end, a count, the entries): its end, where
             * KERNEL hooks in a table of its own (vm.c) */
            unsigned long far *t = (unsigned long far *)(lol + 4);
            unsigned n = 0;
            while ((unsigned)*t != 0xFFFF && ++n < 100) t = (unsigned long far *)*t;
            if ((unsigned)*t == 0xFFFF) info.sft_end_lin = ((unsigned long)FP_SEG(t) << 4) + FP_OFF(t);
        }
        if (sr.es && *(unsigned long far *)(lol + 0x16)) {
            unsigned long p = *(unsigned long far *)(lol + 0x16);
            info.cds_lin = ((p >> 16) << 4) + (p & 0xFFFF);
            info.cds_size = (unsigned long)lol[0x21] * (major >= 4 ? 0x58 : 0x51);
            {   /* does DOS keep the current directory there? Its entry
                 * for the current drive says "W16Q" for a moment: DOS's
                 * INT 21h 47h answers from it if so (MS-DOS); DOSBox's
                 * own DOS keeps it elsewhere (the VMM then keeps each VM's
                 * itself: vm.c vm_dos_cwd) */
                unsigned d, sz = major >= 4 ? 0x58 : 0x51, i;
                unsigned char save[0x58], buf[68];
                unsigned char far *e;
                r.h.ah = 0x19;
                intdos(&r, &r);
                d = r.h.al;
                if (d < lol[0x21]) {
                    e = (unsigned char far *)MK_FP((unsigned)(p >> 16), (unsigned)p + d * sz);
                    for (i = 0; i < sz; i++) save[i] = e[i];
                    e[3] = 'W'; e[4] = '1'; e[5] = '6'; e[6] = 'Q'; e[7] = 0;
                    r.h.ah = 0x47;
                    r.h.dl = 0;
                    r.x.si = (unsigned)buf;
                    segread(&sr);
                    intdosx(&r, &r, &sr);
                    info.cds_live = !r.x.cflag && buf[0] == 'W' && buf[1] == '1' && buf[2] == '6'
                        && buf[3] == 'Q' && buf[4] == 0;
                    for (i = 0; i < sz; i++) e[i] = save[i];
                }
            }
        }
    }
    {   /* the BIOS's configuration table (INT 15h AH=C0h: ES:BX, carry
         * and AH nonzero when there is none) */
        r.h.ah = 0xC0;
        sr.es = 0;
        r.x.bx = 0;
        r.x.cflag = 0;
        int86x(0x15, &r, &r, &sr);
        if (!r.x.cflag && !r.h.ah && sr.es)
            info.rom_cfg_lin = ((unsigned long)sr.es << 4) + r.x.bx;
    }
    info.bd_rm_flags = bd_rm_probe();
    /* a DOS VM's memory starts after this program's block (its MCB is the
     * paragraph before the PSP; the size at MCB+3), up to the BIOS's
     * memory size (40:13h, KB) */
    take_umbs();
    info.free_mcb = _psp + *(unsigned __far *)MK_FP(_psp - 1, 3);
    info.mem_top = *(unsigned __far *)MK_FP(0x40, 0x13) * 64;
    info.vmstub_off = vm_stub_off();
    info.vmclose_off = vm_close_off();
    segread(&sr);
    /* the transfer buffer: paragraph aligned, in our data segment */
    info.xbuf_seg = sr.ds + (((unsigned)xbuf + 15) >> 4);
    info.xbuf_size = sizeof(xbuf) - 16;
    info.pic1_base = 0x08;
    info.pic2_base = 0x70;
    info.log_port = 0x3F8;              /* the VMM's trace goes to COM1 */
    {   /* [w16] vmmtrace=1 (w16's own key) turns on the detailed trace;
         * vmmtrace=2 the DOS VMs' trace (their interrupts, VM switches,
         * the VDD's API); 3 and 4 the device watch and step (vxd.c) */
        char __far *q;
        for (q = ini; q && *q; q++)
            if ((*q == 'v' || *q == 'V') && !_fmemicmp(q, "vmmtrace=", 9) && q[9] >= '1' && q[9] <= '4')
                info.trace = q[9] - '0';
    }
    {   /* [w16] vmmtraceport=HEX: the trace's serial port (0: no trace) */
        char __far *q;
        for (q = ini; q && *q; q++)
            if ((*q == 'v' || *q == 'V') && !_fmemicmp(q, "vmmtraceport=", 13)) {
                unsigned v = 0;
                for (q += 13; ; q++) {
                    int c = *q | 0x20;
                    if (c >= '0' && c <= '9') v = v * 16 + c - '0';
                    else if (c >= 'a' && c <= 'f') v = v * 16 + c - 'a' + 10;
                    else break;
                }
                info.log_port = v;
                break;
            }
    }
    read_sched(&info);
    dma_setup(&info);
    {   /* the paging file, in the Windows directory (SYSTEM's parent) by
         * default */
        static char windir[128];
        strcpy(windir, sysdir);
        p = windir + strlen(windir);
        if (p > windir) p[-1] = 0;
        p = strrchr(windir, '\\');
        if (p) p[1] = 0; else windir[0] = 0;
        swap_setup(&info, windir);
    }
    /* [w16] V86HltYield=0: a HLT in V86 mode keeps the VM's time slice,
     * as Windows 3.1's WIN386 (ARCHITECTURE.md 12.12) */
    info.hlt_stock = ini_w16_zero("V86HltYield");
    r.h.ah = 0x48; r.x.bx = 0xFFFF;
    intdos(&r, &r);
    info.conv_free = r.x.bx;
    _ffree(page);
    /* SYSTEM.INI stays: the VMM's profile services read it (VxDs ask for
     * their settings while they initialise) */
    info.ini_lin = ((unsigned long)FP_SEG(ini) << 4) + FP_OFF(ini);
    info.ini_len = inilen;

    /* the interrupt controllers' masks as DOS had them, put back when
     * Windows ends: after a fault report had ended Windows (KERNEL's exit
     * with the drivers still enabled) IRQ 7, which the sound driver
     * unmasks, stayed unmasked in DOS (DOSST before and after; after
     * ExitWindows the masks were DOS's) */
    pic_mask1 = (unsigned char)inp(0x21);
    pic_mask2 = (unsigned char)inp(0xA1);
    /* (what fatal_exit puts back) */
    _fmemcpy(dos_vectors, MK_FP(0, 0), sizeof dos_vectors);
    for (dos_mcb_seg = _psp - 1; *(char __far *)MK_FP(dos_mcb_seg, 0) == 'M' && *(unsigned __far *)MK_FP(dos_mcb_seg, 1); )
        dos_mcb_seg += *(unsigned __far *)MK_FP(dos_mcb_seg, 3) + 1;
    _fmemcpy(dos_mcb, MK_FP(dos_mcb_seg, 0), sizeof dos_mcb);
    pm_go(&info);
    /* ---- from here on: V86 mode, the System VM ---- */
    code = run_kernel();
    code = pm_exit(code);
    /* ---- real mode again ---- */
    outp(0x21, pic_mask1);
    outp(0xA1, pic_mask2);
    swap_cleanup();
    x.ax = 0x0400; xms_call(&x);        /* global A20 off */
    xms_free_all();
    broadcast_1606();
    return code;
}
