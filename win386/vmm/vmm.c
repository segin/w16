/* vmm.c - w16's Virtual Machine Manager: start-up, memory, the trap
 * dispatcher, the V86 monitor and leaving Windows (ARCHITECTURE.md 12.3).
 *
 * Stage 1 (what is here): one virtual machine, the System VM, running the
 * loader and the program it EXECs (KRNL386) in V86 mode with IOPL 3, and a
 * DPMI 0.9 host for that program (dpmi.c), whose protected-mode code runs
 * with IOPL 0 (pm_cli_sti). No VxDs are loaded yet; the
 * plan for them is in ARCHITECTURE.md 12.4.
 *
 * Sources: Intel 80386 Programmer's Reference Manual; 8259A data sheet
 * (initialisation words); Windows 3.1 DDK, INT 2Fh 1600h-1689h.
 */
#include "vmm.h"

struct w386_info *info;
struct vm sysvm;
u32 bp_lin;
u32 pmbp_lin;

/* ---- descriptor tables ---- */
u8 gdt[GDT_ENTRIES * 8];
/* The IDT in a page of its own (idt_space: two pages, the IDT at the
 * first page boundary in it): the LDT's and the GDT's pages are made
 * user-accessible for Win32s (make_user, vxd.c link_ldt_user), and a
 * ring-3 write that strayed into a page the IDT shared with them put a
 * TSS descriptor in gate 0Dh (DOSBox-X: "Illegal descriptor type 11 for
 * int D"; 7-Zip's installer under Win32s, KERNEL's error box pushing at a
 * 32-bit stack's ESP) */
static u8 idt_space[2 * 4096];
#define idt ((u8 *)(((u32)idt_space + 4095) & ~4095u))
#define IDT_SIZE (256 * 8)
#define LDT_MAX 8192                    /* the architecture's limit: 64 KB of descriptors */
static u8 ldt_store[LDT_MAX * 8];
u8 *ldt = ldt_store;
u8 *ldt_sys = ldt_store;            /* the System VM's (dpmi.c: a DOS VM's client has its own) */
u32 ldt_limit = LDT_MAX * 8 - 1;

#pragma pack(1)
static struct {
    u32 link, esp0, ss0, esp1, ss1, esp2, ss2, cr3, eip, eflags;
    u32 eax, ecx, edx, ebx, esp, ebp, esi, edi;
    u32 es, cs, ss, ds, fs, gs, ldtr;
    u16 trap, iobase;
    u8 iomap[8192 + 1];                 /* every port allowed; FFh ends it */
} tss;
static struct { u16 limit; u32 base; } gdtr, idtr;
#pragma pack()

/* trap port (1) or let it through (0): its bit in the I/O bitmap */
void io_trap_bit(u32 port, int on)
{
    if (port > 0xFFFF) return;
    if (on) tss.iomap[port >> 3] |= (u8)(1 << (port & 7));
    else tss.iomap[port >> 3] &= (u8)~(1 << (port & 7));
}

/* is port trapped (its bit set: an IN, OUT, INS or OUTS to it from V86
 * mode or ring 3 raises #GP) */
int io_trap_bit_on(u32 port)
{
    return port <= 0xFFFF && (tss.iomap[port >> 3] & (1 << (port & 7)));
}

/** @brief A free GDT descriptor made a 16-bit segment.
 *  @param access the descriptor's access byte
 *  @return its selector (RPL 0), 0 when the table is full */
u32 gdt_alloc(u32 base, u32 limit, u32 access)
{
    u32 i;
    for (i = GDT_FIRST_FREE; i < GDT_ENTRIES; i++)
        if (!gdt[i * 8 + 5]) {
            set_desc(gdt + i * 8, base, limit, access, 0);
            return i * 8;
        }
    return 0;
}

/** @brief gdt_alloc's selector free again. */
void gdt_free(u32 sel)
{
    sel &= 0xFFF8;
    if (sel >= GDT_FIRST_FREE * 8 && sel < sizeof(gdt)) memset(gdt + sel, 0, 8);
}

/* a selector's descriptor, NULL for a null selector or an index past its
 * table */
static u8 *sel_desc(u32 sel)
{
    sel &= 0xFFFF;
    if (!(sel & ~3u)) return NULL;
    if (sel & 4) return sel < ldt_limit + 1 ? ldt + (sel & ~7u) : NULL;
    return (sel >> 3) < GDT_ENTRIES ? gdt + (sel & ~7u) : NULL;
}

/* Could the processor return to ring 3 with sel in CS (an IRETD from ring
 * 0 with RPL 3): present code, DPL 3 or conforming. The VMM builds frames
 * from selectors a client gave it (DPMI 0203h, 0205h, 0303h, INT 21h 25h,
 * the frames its handlers return through), and resuming with a ring-0
 * one would run the client's code at ring 0 */
int pm_code_sel_ok(u32 sel)
{
    u8 *d = sel_desc(sel);
    if (!d || (sel & 3) != 3) return 0;
    if (!(d[5] & 0x80) || (d[5] & 0x18) != 0x18) return 0;
    return (d[5] & 4) || ((d[5] >> 5) & 3) == 3;
}

/* the same for SS at ring 3: present writable data of DPL 3 */
int pm_stack_sel_ok(u32 sel)
{
    u8 *d = sel_desc(sel);
    if (!d || (sel & 3) != 3) return 0;
    return (d[5] & 0x9A) == 0x92 && ((d[5] >> 5) & 3) == 3;
}

static void tss_set_esp0(u32 v)
{
    tss.esp0 = v;
}

void set_desc(u8 *d, u32 base, u32 limit, u32 access, u32 flags)
{
    if (limit > 0xFFFFF) {
        limit >>= 12;
        flags |= 0x8;                   /* granularity: 4 KB */
    }
    d[0] = (u8)limit;
    d[1] = (u8)(limit >> 8);
    d[2] = (u8)base;
    d[3] = (u8)(base >> 8);
    d[4] = (u8)(base >> 16);
    d[5] = (u8)access;
    d[6] = (u8)(((limit >> 16) & 0x0F) | (flags << 4));
    d[7] = (u8)(base >> 24);
}

u32 desc_base(const u8 *d)
{
    return d[2] | (d[3] << 8) | (d[4] << 16) | ((u32)d[7] << 24);
}

u32 desc_limit(const u8 *d)
{
    u32 l = d[0] | (d[1] << 8) | ((d[6] & 0x0F) << 16);
    if (d[6] & 0x80) l = (l << 12) | 0xFFF;
    return l;
}

static void set_gate(int vec, u32 handler, int dpl)
{
    u8 *g = idt + vec * 8;
    g[0] = (u8)handler;
    g[1] = (u8)(handler >> 8);
    g[2] = (u8)SEL_CODE;
    g[3] = 0;
    g[4] = 0;
    g[5] = (u8)(0x8E | (dpl << 5));     /* present, 32-bit interrupt gate */
    g[6] = (u8)(handler >> 16);
    g[7] = (u8)(handler >> 24);
}

/* ---- small library ---- */
/* dwords, then the bytes left (REP STOSD, REP STOSB): every trap clears a
 * struct svcregs or two, byte by byte before (ARCHITECTURE.md 12.14) */
static void fill_fast(void *d, u32 v, u32 n);
#pragma aux fill_fast = \
    "mov edx, ecx" "shr ecx, 2" "rep stosd" "mov ecx, edx" "and ecx, 3" "rep stosb" \
    parm [edi] [eax] [ecx] modify exact [ecx edx edi];

void memset(void *d, int c, u32 n)
{
    fill_fast(d, (u8)c * 0x01010101u, n);
}

/* dwords, then the bytes left (REP MOVSD, REP MOVSB) */
void copy_fast(void *d, const void *s, u32 n);
#pragma aux copy_fast = \
    "mov eax, ecx" "shr ecx, 2" "rep movsd" "mov ecx, eax" "and ecx, 3" "rep movsb" \
    parm [edi] [esi] [ecx] modify exact [eax ecx esi edi];

/* forward, byte by byte where the destination overlaps the source from
 * above (an XMS move inside a block: Windows 3.1's result is the bytes
 * copied one at a time, MEMLOAD's overlap-up), else a dword at a time
 * (XMS and EMS moves, the instance data at each VM switch) */
void memcpy(void *d, const void *s, u32 n)
{
    u8 *p = d;
    const u8 *q = s;
    if (p > q && p < q + n) {
        while (n--) *p++ = *q++;
        return;
    }
    copy_fast(d, s, n);
}

int memcmp(const void *a, const void *b, u32 n)
{
    const u8 *p = a, *q = b;
    for (; n--; p++, q++)
        if (*p != *q) return *p < *q ? -1 : 1;
    return 0;
}

/* ---- trace on a serial port (COM1; DOSBox-X: serial1=file file:...;
 * [w16] vmmtraceport): not while a VM has that port (VCD's link) ---- */
int (*vmm_com_in_use)(u32 base);
static void pic_init(u32 b1, u32 b2);
static char *tbuf;                     /* fatal(): its message goes here */
static u32 tbuf_len;

static void tchar(int c)
{
    int i;
    if (tbuf) {
        if (tbuf_len < W386_FATAL_SIZE - 1) tbuf[tbuf_len++] = (char)c;
        tbuf[tbuf_len] = 0;
        return;
    }
    if (!info || !info->log_port) return;
    if (vmm_com_in_use && vmm_com_in_use(info->log_port)) return;
    for (i = 0; i < 100000 && !(inb(info->log_port + 5) & 0x20); i++)
        ;
    outb(info->log_port, c);
}

static void tnum(u32 v, int base, int width, int pad)
{
    char buf[12];
    int n = 0;
    do {
        buf[n++] = "0123456789ABCDEF"[v % base];
        v /= base;
    } while (v);
    while (n < width--) tchar(pad);
    while (n) tchar(buf[--n]);
}

static void vtrace(const char *fmt, u32 *ap)
{
    for (; *fmt; fmt++) {
        int width = 0, pad = ' ';
        if (*fmt != '%') {
            if (*fmt == '\n') tchar('\r');
            tchar(*fmt);
            continue;
        }
        fmt++;
        if (!*fmt) break;
        if (*fmt == '0') pad = '0';
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + *fmt++ - '0';
        switch (*fmt) {
        case 'x': tnum(*ap++, 16, width, pad); break;
        case 'd': tnum(*ap++, 10, width, pad); break;
        case 'c': tchar(*ap++); break;
        case 's': { const char *s = (const char *)*ap++; while (*s) tchar(*s++); } break;
        default:  tchar(*fmt); break;
        }
    }
}

void trace(const char *fmt, ...)
{
    vtrace(fmt, (u32 *)&fmt + 1);
}

/* Windows ends with a message, as Windows 3.1's WIN386 does for an
 * invalid dynamic link (ARCHITECTURE.md 12.2): the loader prints it
 * (ldr.c, fatal_exit) and is back in DOS, wherever Windows was. */
static int vm_started;
static int dying;                       /* Windows is ending for an error */
void vm_inst_first(void);
static u32 *pdir(void);
static void flush_tlb(void);

/** @brief To the loader, now: DOS's memory as it was when Windows started. */
static void leave_now(void)
{
    if (vm_started) {                   /* (perhaps in another VM's memory) */
        pdir()[0] = sysvm.ptab_phys | 7;
        flush_tlb();
        vm_inst_first();
    }
    vm_global_v86_free();
    outb(0x43, 0x36);                   /* the timer as the BIOS has it */
    outb(0x40, 0);
    outb(0x40, 0);
    pic_init(info->pic1_base, info->pic2_base);
    fpu_exit();
    to_realmode(info->rm_tramp);
}

/** @brief Windows ends for an error. A second one while the devices are told
 *         of the end: they are not asked any more. */
static void die(const char *before, const char *fmt, u32 *ap)
{
    struct vm *v;
    if (!info->fatal_lin) for (;;) hlt();
    if (dying) leave_now();
    dying = 1;
    tbuf = (char *)info->fatal_lin;
    tbuf_len = 0;
    vtrace(before, 0);
    vtrace(fmt, ap);
    vtrace("\n", 0);
    tbuf = 0;
    info->exit_code = W386_FATAL;
    info->ret_ss = 0;
    if (vm_started) {
        /* in the middle of a call of DOS's, in any VM? */
        if (info->sda_lin && *(u8 *)(info->sda_lin + 1)) info->fatal_busy = 1;
        for (v = vm_list; v; v = v->next)
            if (v->indos > 0) info->fatal_busy = 1;
        vxd_exit(&cur_vm->r);
    }
    leave_now();
}

/** @brief The timer while the devices are told of the end: one that waits for
 *         ever is not waited for (ten seconds of the CMOS clock). */
static void dying_tick(void)
{
    static u32 last = ~0u, n;
    u32 s;
    outb(0x70, 0);
    s = inb(0x71);
    if (s != last) { last = s; if (++n > 10) leave_now(); }
}

void fatal(const char *fmt, ...)
{
    trace("VMM: fatal: ");
    vtrace(fmt, (u32 *)&fmt + 1);
    die("", fmt, (u32 *)&fmt + 1);
}

int vmm_running(void)                   /* the System VM has run */
{
    return vm_started;
}

void panic(const char *fmt, ...)
{
    trace("VMM panic: ");
    vtrace(fmt, (u32 *)&fmt + 1);
    trace("\n");
    die("w16 has stopped because of an internal error:\n", fmt, (u32 *)&fmt + 1);
}

/* ---- memory: the window (all of the XMS block) ---- */
/* Window offset w is at linear W386_VMM_LIN + w, physical xms_phys + w. */
static u32 next_page;                   /* window offset of the next never-used page */
static u32 free_list;                   /* freed pages (linked through their first word) */
static u32 nfree_pages;

u32 phys_to_lin(u32 phys)
{
    if (phys < 0x110000) return phys;   /* identity mapped */
    return W386_VMM_LIN + (phys - info->xms_phys);
}

u32 page_alloc(void)
{
    u32 phys;
    if (free_list) {
        phys = free_list;
        free_list = *(u32 *)phys_to_lin(phys);
    } else if (next_page + 4096 <= info->xms_size) {
        phys = info->xms_phys + next_page;
        next_page += 4096;
    } else
        return 0;
    nfree_pages--;
    memset((void *)phys_to_lin(phys), 0, 4096);
    return phys;
}

/* n physically contiguous pages, zeroed, from the window's never-used end:
 * the first a multiple of align pages (0 or 1: any), all of them below
 * max_phys (0: anywhere); the pages skipped for the alignment go to the
 * free list. The first page's physical address, or 0 */
u32 page_alloc_run(u32 n, u32 align, u32 max_phys)
{
    u32 first, skip;
    if (!n) return 0;
    first = info->xms_phys + next_page;
    skip = align > 1 ? ((align * 4096 - first % (align * 4096)) % (align * 4096)) : 0;
    if (n + skip / 4096 > (info->xms_size - next_page) / 4096) return 0;
    if (max_phys && first + skip + n * 4096 > max_phys) return 0;
    while (skip) {
        u32 pg = info->xms_phys + next_page;
        next_page += 4096;
        page_free(pg);
        nfree_pages--;                  /* (counted free already) */
        skip -= 4096;
    }
    first = info->xms_phys + next_page;
    next_page += n * 4096;
    nfree_pages -= n;
    memset((void *)phys_to_lin(first), 0, n * 4096);
    return first;
}

/* n contiguous pages whose first one's physical address is phase modulo
 * 64 KB (the never-used pages before it go to the free list) */
u32 page_alloc_run_phase(u32 n, u32 phase)
{
    u32 i;
    for (i = 0; i < 16 && ((info->xms_phys + next_page) & 0xFFFF) != (phase & 0xF000); i++) {
        u32 p = page_alloc_run(1, 0, 0);
        if (!p) return 0;
        page_free(p);
    }
    return page_alloc_run(n, 0, 0);
}

void page_free(u32 phys)
{
    *(u32 *)phys_to_lin(phys) = free_list;
    free_list = phys;
    nfree_pages++;
}

u32 pages_free(void)
{
    return nfree_pages;
}

static u32 *pdir(void)
{
    return (u32 *)W386_VMM_LIN;         /* window offset 0 */
}

static void flush_tlb(void)
{
    set_cr3(get_cr3());
}

void vmm_flush_tlb(void)
{
    flush_tlb();
}

/* Map one page without flushing the TLB; flags: 1 present, 2 writable, 4 user.
 * Returns 0 on failure, 1 if old PTE was not present, 2 if old PTE was present. */
int map_page_noflush(u32 lin, u32 phys, u32 flags)
{
    u32 *pd = pdir(), *pt, idx, old;
    u32 pde = pd[lin >> 22];
    if (!(pde & 1)) {
        u32 p = page_alloc();
        if (!p) return 0;
        pde = p | (lin < W386_VMM_LIN ? 7 : 3);
        pd[lin >> 22] = pde;
    }
    pt = (u32 *)phys_to_lin(pde & ~0xFFFu);
    idx = (lin >> 12) & 0x3FF;
    old = pt[idx];
    pt[idx] = phys ? ((phys & ~0xFFFu) | flags) : 0;
    return (old & 1) ? 2 : 1;
}

/* Map one page; flags: 1 present, 2 writable, 4 user.
 * Non-present -> present needs no TLB flush on x86. */
int map_page(u32 lin, u32 phys, u32 flags)
{
    int r = map_page_noflush(lin, phys, flags);
    if (r == 2) flush_tlb();
    return r != 0;
}

/* Let ring 3 reach VMM memory (the LDT, for the vendor API's alias). */
void make_user(u32 lin, u32 size)
{
    u32 a, *pd = pdir(), *pt;
    for (a = lin & ~0xFFFu; a < lin + size; a += 4096) {
        if (!(pd[a >> 22] & 1)) continue;
        pd[a >> 22] |= 4;
        pt = (u32 *)phys_to_lin(pd[a >> 22] & ~0xFFFu);
        pt[(a >> 12) & 0x3FF] |= 4;
    }
    flush_tlb();
}

/* Let ring 3 read VMM memory but not write it (the GDT, for Win32s, which
 * reads descriptors through its flat selector): pages that also hold
 * keep..keep+keep_size-1 (the LDT, written through KRNL386's alias), and
 * pages ring 3 could reach already (another make_user's), are left as they
 * are. Ring 0 still writes them (CR0.WP is clear). */
void make_user_ro(u32 lin, u32 size, u32 keep, u32 keep_size)
{
    u32 a, *pd = pdir(), *pt, *e;
    for (a = lin & ~0xFFFu; a < lin + size; a += 4096) {
        if (!(pd[a >> 22] & 1)) continue;
        pd[a >> 22] |= 4;
        pt = (u32 *)phys_to_lin(pd[a >> 22] & ~0xFFFu);
        e = &pt[(a >> 12) & 0x3FF];
        if ((*e & 4) || (a + 4096 > keep && a < keep + keep_size)) {
            *e |= 4;
            continue;
        }
        *e = (*e | 4) & ~2u;
    }
    flush_tlb();
}

/* Could ring 3 reach every byte of lin .. lin+len-1 (present, user, and
 * writable when write)? The VMM's own accesses to a client's memory go
 * through this first, so that a bad pointer fails the call instead of
 * faulting in ring 0 (where Windows 3.1 itself ends: probe VX11 runs P
 * and S; the WIN386 audit's triage file, docs/notes/
 * win386-audit-triage.md, in git history). */
int lin_user_ok(u32 lin, u32 len, int write)
{
    u32 a, end, pde, pte, need = write ? 7 : 5;
    if (!len) return 1;
    end = lin + len - 1;
    if (end < lin) return 0;                    /* wraps */
    for (a = lin & ~0xFFFu; ; a += 4096) {
        pde = pdir()[a >> 22];
        if ((pde & need) != need) return 0;
        pte = ((u32 *)phys_to_lin(pde & ~0xFFFu))[(a >> 12) & 0x3FF];
        if (!(pte & 1) && pager_present(a))     /* in the paging file: back now */
            pte = ((u32 *)phys_to_lin(pde & ~0xFFFu))[(a >> 12) & 0x3FF];
        if ((pte & need) != need) return 0;
        if (a >= (end & ~0xFFFu)) break;
    }
    return 1;
}

/* lin_user_ok for an access the VMM makes in the client's place (the
 * frames it pushes on a client's stack, string I/O): a hooked V86 page
 * that is not mapped yet is mapped first (Hook_V86_Page: the VMM's own
 * access would have faulted there and been retried) */
int lin_user_touch(u32 lin, u32 len, int write)
{
    u32 a, end;
    if (lin_user_ok(lin, len, write)) return 1;
    if (!len || (end = lin + len - 1) < lin || end >= 0x110000) return 0;
    for (a = lin & ~0xFFFu; a <= end; a += 4096)
        if (!lin_user_ok(a, 1, write)) memsvc_page_fault(a, write ? 2 : 0, NULL);
    return lin_user_ok(lin, len, write);
}

/* lin_to_phys, ~0 when the page is not present (physical page 0 is) */
u32 lin_to_phys_x(u32 lin)
{
    u32 pde = pdir()[lin >> 22], pte;
    if (!(pde & 1)) return ~0u;
    pte = ((u32 *)phys_to_lin(pde & ~0xFFFu))[(lin >> 12) & 0x3FF];
    if (!(pte & 1)) return ~0u;
    return (pte & ~0xFFFu) | (lin & 0xFFF);
}

u32 lin_to_phys(u32 lin)
{
    u32 pde = pdir()[lin >> 22], pte;
    if (!(pde & 1)) return 0;
    pte = ((u32 *)phys_to_lin(pde & ~0xFFFu))[(lin >> 12) & 0x3FF];
    if (!(pte & 1)) return 0;
    return (pte & ~0xFFFu) | (lin & 0xFFF);
}

/* kmalloc: power-of-two size classes from 16 bytes to a page; larger
 * blocks are whole pages in the window (contiguous, never freed back to
 * the class lists). The block size sits in a 16-byte header. */
static u32 *klists[9];                  /* 16 .. 4096 */
static u32 kbump, kbump_end;

/* A block of whole pages when the window's never-used end has too few
 * left: pages from anywhere (the free list) at linear space of its own
 * after the window (vxd.c's vmm_lin_reserve), each mapped there. Before,
 * once every page had been used once (the clients' memory paged to the
 * limit and given back), no block of more than a page could be had again
 * though most of the memory was free: no DOS VM could start, no device
 * could _HeapAllocate more than 4 KB (an outside audit, H1). A freed
 * block's pages go back to the free list and its linear range is kept for
 * the next block of its size */
u32 vmm_lin_reserve(u32 n);             /* vxd.c */
struct kvfree { struct kvfree *next; u32 lin, n; };
static struct kvfree *kvfrees;

static int kv_block(u32 lin)
{
    return lin >= W386_VMM_LIN + info->xms_size;
}

static void kv_unmap(u32 lin, u32 n)
{
    u32 i, p;
    struct kvfree *f;
    for (i = 0; i < n; i++) {
        p = lin_to_phys_x(lin + i * 4096);
        if (p == ~0u) continue;
        map_page(lin + i * 4096, 0, 0);
        page_free(p & ~0xFFFu);
    }
    f = kmalloc(sizeof(*f));
    if (!f) return;                     /* (the range is lost, not the pages) */
    f->lin = lin;
    f->n = n;
    f->next = kvfrees;
    kvfrees = f;
}

static u32 *kv_alloc(u32 n)
{
    struct kvfree **pp, *f;
    u32 lin = 0, i, p;
    if (n > nfree_pages) return NULL;
    for (pp = &kvfrees; (f = *pp) != NULL; pp = &f->next)
        if (f->n == n) {
            lin = f->lin;
            *pp = f->next;
            kfree(f);
            break;
        }
    if (!lin && (lin = vmm_lin_reserve(n)) == 0) return NULL;
    for (i = 0; i < n; i++) {
        p = page_alloc();               /* (zeroed) */
        if (!p || !map_page(lin + i * 4096, p, 3)) {
            if (p) page_free(p);
            kv_unmap(lin, n);           /* (what was mapped goes back) */
            return NULL;
        }
    }
    return (u32 *)lin;
}

void *kmalloc(u32 size)
{
    u32 need = size + 16, cls = 0, sz = 16, *b;
    if (size > info->xms_size) return NULL;     /* (and no wrap below) */
    if (need > 4096) {
        u32 n = (need + 4095) / 4096, first;
        /* contiguous pages from the never-used end; all or none; else
         * pages from anywhere (kv_alloc) */
        if (n > (info->xms_size - next_page) / 4096) {
            if ((b = kv_alloc(n)) == NULL) return NULL;
            b[0] = n * 4096;
            return b + 4;
        }
        first = info->xms_phys + next_page;
        next_page += n * 4096;
        nfree_pages -= n;
        b = (u32 *)phys_to_lin(first);
        memset(b, 0, n * 4096);
        b[0] = n * 4096;
        return b + 4;
    }
    while (sz < need) { sz <<= 1; cls++; }
    if (klists[cls]) {
        b = klists[cls];
        klists[cls] = (u32 *)b[1];
    } else {
        if (kbump + sz > kbump_end) {
            u32 p = page_alloc();
            if (!p) return NULL;
            kbump = phys_to_lin(p);
            kbump_end = kbump + 4096;
        }
        b = (u32 *)kbump;
        kbump += sz;
    }
    memset(b, 0, sz);
    b[0] = sz;
    return b + 4;
}

void kfree(void *p)
{
    u32 *b, sz, cls = 0, s = 16;
    if (!p) return;
    b = (u32 *)p - 4;
    sz = b[0];
    if (sz > 4096) {
        /* whole pages: each back to the free list */
        u32 i, phys = info->xms_phys + ((u32)b - W386_VMM_LIN);
        if (kv_block((u32)b)) { kv_unmap((u32)b, sz / 4096); return; }
        for (i = 0; i < sz / 4096; i++) page_free(phys + i * 4096);
        return;
    }
    while (s < sz) { s <<= 1; cls++; }
    b[1] = (u32)klists[cls];
    klists[cls] = b;
}

/* ---- V86 helpers ---- */
u32 v86_lin(u32 seg, u32 off)
{
    return ((seg & 0xFFFF) << 4) + (off & 0xFFFF);
}

void v86_push16(struct cregs *r, u16 v)
{
    u16 sp = (u16)(r->esp - 2);
    *(u16 *)v86_lin(r->ss, sp) = v;
    SETW(r->esp, sp);
}

u16 v86_pop16(struct cregs *r)
{
    u16 sp = (u16)r->esp;
    u16 v = *(u16 *)v86_lin(r->ss, sp);
    SETW(r->esp, sp + 2);
    return v;
}

/* An interrupt in V86 mode, as the processor does it in real mode. */
void v86_reflect(struct cregs *r, int vec)
{
    u16 *ivt = (u16 *)0;
    v86_push16(r, (u16)r->eflags);
    v86_push16(r, (u16)r->cs);
    v86_push16(r, (u16)r->eip);
    r->eflags &= ~(EFL_IF | EFL_TF);
    r->eip = ivt[vec * 2];
    r->cs = ivt[vec * 2 + 1];
}

/* ---- nested V86 execution ----
 * exec_v86 runs V86 code for the VMM (for an interrupt reflected from
 * protected mode, a DPMI 0300h call, a DOS call made for the client) and
 * returns when it reaches the REFRET breakpoint: the ring-0 stack in use
 * moves below this frame while the V86 code runs, so traps during it
 * (interrupts, nested calls) work as usual. Depth is limited only by the
 * ring-0 stack. */
static struct cregs *hw_r;              /* the VM's state VPICD delivers into (trap()) */

/* [w16] vmmtrace=1: where the current VM was interrupted, every 5 s
 * (vm_tick), to see a VM that loops without trapping */
void vmm_sample(void)
{
    static u32 n;
    if (info->trace != 1 || ++n % 91 || !hw_r) return;
    trace("\nVMM: VM %d at %x:%x%s fl %x ss:sp %x:%x ax %x\n", cur_vm->id, hw_r->cs, hw_r->eip,
          (hw_r->eflags & EFL_VM) ? " (V86)" : "", hw_r->eflags, hw_r->ss, hw_r->esp, hw_r->eax);
}

struct execctx {
    u32 jb[6];
    struct cregs *saved_hw_r;           /* trap() states end with longjmp: put back */
    struct execctx *prev;
    u32 saved_esp0;
    u16 saved_refsp;
    struct cregs res;
    struct cregs *v;
    struct vm *vm;                      /* the VM the call runs in */
    u16 sp0;                            /* its frame's SP on the reflection stack (0: elsewhere) */
};
static struct execctx *cur_exec;

/* is SS:SP on the VM's reflection stack: its segment, and within its
 * size below its top? The segment is the WIN386 loader's data segment,
 * which other V86 code runs on too (ARCHITECTURE.md 12.14: a hardware
 * interrupt reflected to V86 code that ran there at SP 05xxh, far below
 * the reflection stack, took the stack's SP down to it, and the next
 * reflection inside ended Windows with "the V86 reflection stack
 * overflows": QuickTime's movie in w16's tree, with sound, stopped at 2-10
 * s in most runs) */
static int on_refstk(u32 ss, u32 sp)
{
    u32 size = cur_vm == &sysvm ? W386_REFSTK_SIZE : DOSVM_REFSTK_SIZE;
    sp &= 0xFFFF;
    return (u16)ss == cur_vm->refstk_seg && sp <= cur_vm->refstk_top && sp + size >= cur_vm->refstk_top;
}
#define REFSTK_GAP 256                  /* trap(): below a call that left the reflection stack */
int exec_trace;
int vm_trace;                           /* [w16] vmmtrace=2: the DOS VMs' trace */

void exec_v86(struct cregs *v)
{
    /* after k_longjmp only memory (c, through EBP/ESP) is trustworthy:
     * scratch registers holding v or anything else are gone */
    volatile struct execctx c;
    /* protected-mode code the VMM runs to its return (a handler on the
     * host stack): never with a ring-0 or non-code CS (dpmi.c checks the
     * client's selectors before; this is the last line) */
    if (!(v->eflags & EFL_VM) && (!pm_code_sel_ok(v->cs) || !pm_stack_sel_ok(v->ss)))
        panic("running PM code at %x:%x ss %x: not a ring-3 code and stack segment", v->cs, v->eip, v->ss);
    c.v = v;
    c.prev = cur_exec;
    c.saved_esp0 = kesp0;
    c.saved_refsp = cur_vm->refsp;
    c.saved_hw_r = hw_r;
    if (!k_setjmp((u32 *)c.jb)) {
        cur_exec = (struct execctx *)&c;
        c.vm = cur_vm;
        c.sp0 = on_refstk(v->ss, v->esp) ? (u16)v->esp : 0;
        if (c.sp0 && c.sp0 < cur_vm->refsp)
            cur_vm->refsp = c.sp0;
        kesp0 = ((u32)&c - 512) & ~15u;
        tss_set_esp0(kesp0);
        cur_vm->r = *v;
        if (exec_trace) trace("<%x %x:%x", v->eax & 0xFFFF, v->cs, v->eip);
        resume(&cur_vm->r);
    }
    if (exec_trace) trace(">%x", c.res.eax & 0xFFFF);
    cur_exec = c.prev;
    hw_r = c.saved_hw_r;
    kesp0 = c.saved_esp0;
    tss_set_esp0(kesp0);
    cur_vm->refsp = c.saved_refsp;
    memcpy(c.v, (void *)&c.res, sizeof(struct cregs));
}

/* the reflection stack's lowest safe SP (W386_REFSTK_SIZE bytes below its top) */
static void refstk_check(void)
{
    if (cur_vm->refsp < cur_vm->refstk_top - (cur_vm == &sysvm ? W386_REFSTK_SIZE : DOSVM_REFSTK_SIZE) + 256)
        panic("the V86 reflection stack overflows (VM %d, sp %x, top %x, %d nested calls)",
              cur_vm->id, cur_vm->refsp, cur_vm->refstk_top, exec_depth());
}

/* A software interrupt the System VM's protected-mode program has made
 * in V86 mode (one reflected from protected mode, DPMI 0300h): the
 * devices' Hook_V86_Int_Chain procedures first. The DDK: the hook is
 * called "whenever the specified interrupt occurs, a virtual device calls
 * the Simulate_Int service, or the system simulates a hardware
 * interrupt". Windows 3.1 (VXT.386 under tests/kidlerun.sh, ARCHITECTURE.md
 * 12.15): KERNEL's protected-mode INT 28h reached VXT's V86 hook, every
 * one. A procedure that services it (carry clear): no V86 call. */
void v86_int_sim(struct cregs *v, int vec)
{
    u32 fl = v->eflags;
    v->eflags = (fl & 0x0FD5) | EFL_VM | EFL_IOPL | 2;
    if (vxd_v86_int_hooks(v, vec)) {
        v->eflags &= ~(EFL_VM | EFL_IOPL);
        return;
    }
    v->eflags = fl;
    v86_int(v, vec);
}

/* INT vec in V86 mode with registers *v (SS:SP 0: the reflection stack) */
void v86_int(struct cregs *v, int vec)
{
    u16 *ivt = (u16 *)0;
    if (!v->ss && !(v->esp & 0xFFFF)) {
        refstk_check();
        v->ss = cur_vm->refstk_seg;
        v->esp = cur_vm->refsp;
    }
    /* as the processor's INT: the caller's flags in the frame, the
     * handler entered with IF and TF clear (Windows 3.1, VX11 "ifl": a
     * real-mode handler reached through 0300h or from protected mode
     * sees IF 0 whatever the caller's IF, and 0300h hands back the
     * structure's flags as the handler's IRET restored them) */
    v->eflags = (v->eflags & 0x0FD5) | EFL_VM | EFL_IOPL | 2;
    v86_push16(v, (u16)(v->eflags & ~EFL_IOPL));
    v86_push16(v, (u16)info->ldr_cs);
    v86_push16(v, (u16)(info->bp_off + W386_BP_REFRET));
    v->eflags &= ~(EFL_IF | EFL_TF);
    v->eip = ivt[vec * 2];
    v->cs = ivt[vec * 2 + 1];
    if (vec == 0x21 && vm_dos_call(v->eax)) {
        struct vm *m = cur_vm;          /* the same VM when it returns */
        /* (no longer idle: with the mark KERNEL's idle call had left, the
         * System VM was switched out in the middle of opening a file when a
         * key went to a DOS box waiting in DOS for it, and the box went on
         * with the stack pointer DOS had for the file: it ran into data
         * with interrupts off, and the whole machine stood still) */
        m->idle = 0;
        m->indos++;
        exec_v86(v);
        if (m->indos > 0) m->indos--;
        return;
    }
    if (vec == 0x13) {                  /* the BIOS's disk: the VM keeps the processor (vm.c) */
        struct vm *m = cur_vm;
        if (!m->in13++) m->i13_ss = 0;  /* (no frame of vm_int13's to watch) */
        exec_v86(v);
        if (m->in13 > 0) m->in13--;
        return;
    }
    exec_v86(v);
}

/* a far call (iret: 1 to an IRET-ending routine, 2 as an interrupt, with
 * interrupts off) to v->cs:v->eip */
void v86_farcall(struct cregs *v, int iret)
{
    if (!v->ss && !(v->esp & 0xFFFF)) {
        refstk_check();
        v->ss = cur_vm->refstk_seg;
        v->esp = cur_vm->refsp;
    }
    v->eflags = (v->eflags & 0x0FD5) | EFL_VM | EFL_IOPL | EFL_IF | 2;
    if (iret) v86_push16(v, (u16)v->eflags);
    v86_push16(v, (u16)info->ldr_cs);
    v86_push16(v, (u16)(info->bp_off + W386_BP_REFRET));
    if (iret == 2) v->eflags &= ~(EFL_IF | EFL_TF);
    exec_v86(v);
}

/**
 * @brief A V86 far call with words on the stack (a device's
 *        Simulate_Push words, the first pushed first), the words read
 *        back after it returns (the callee may have changed them).
 * @param v the registers (SS:SP 0: the reflection stack)
 * @param args the words, in the order pushed
 * @param n how many
 * @param back their values after the call, in the same order
 */
void v86_farcall_args(struct cregs *v, const u16 *args, int n, u16 *back)
{
    u32 ss, sp;
    int i;
    if (!v->ss && !(v->esp & 0xFFFF)) {
        refstk_check();
        v->ss = cur_vm->refstk_seg;
        v->esp = cur_vm->refsp;
    }
    for (i = 0; i < n; i++)
        v86_push16(v, args[i]);
    ss = v->ss & 0xFFFF;
    sp = v->esp & 0xFFFF;
    v86_farcall(v, 0);
    for (i = 0; i < n; i++)
        back[i] = *(u16 *)((ss << 4) + ((sp + 2 * (n - 1 - i)) & 0xFFFF));
}

/* DOS ended a program inside calls the VMM had made for it (a DPMI
 * client's DOS call reflected from protected mode, ended by Ctrl+C):
 * those calls never return; their contexts above mark are dropped and
 * the VM's ring-0 stack, reflection stack and delivery state are what
 * they were outside them (dpmi.c, a client's terminate address) */
static struct cregs *hw_r_unwound;
static int hw_r_unwind;
void *exec_mark(void)
{
    return cur_exec;
}

void exec_unwind(void *mark)
{
    while (cur_exec && cur_exec != mark && cur_exec->vm == cur_vm) {
        struct execctx *c = cur_exec;
        cur_exec = c->prev;
        hw_r_unwound = c->saved_hw_r;
        hw_r_unwind = 1;
        kesp0 = c->saved_esp0;
        cur_vm->refsp = c->saved_refsp;
    }
    tss_set_esp0(kesp0);
}

int exec_depth(void)
{
    int n = 0;
    struct execctx *c;
    for (c = cur_exec; c; c = c->prev) n++;
    return n;
}

void exec_return(struct cregs *r)
{
    if (!cur_exec) panic("return breakpoint outside a nested call at %x:%x", r->cs, r->eip);
    cur_exec->res = *r;
    k_longjmp(cur_exec->jb, 1);
}

/* The transfer buffer for DOS calls from protected mode: the System VM's
 * is the loader's 16 KB; a DOS VM's is its own (another VM may run while
 * DOS has the buffer), the 2 KB of its VM stub's block that are free once
 * its program runs: after the start-up message, below the reflection
 * stack. Only while DOS still has that block as the stub's (its MCB's
 * owner the stub's PSP): DOS can free it (the user's report, 2026-11-26:
 * after Ctrl+Break in a box, CL.EXE's environment and program were in
 * the stub's old block, and DOSBox-X stopped with "Corrupt MCB chain" at
 * CL's MCB, zeroed, inside this buffer); then the loader's buffer */
static int dosvm_xbuf_ok(void)
{
    static int told;
    u8 *mcb = (u8 *)(((u32)cur_vm->refstk_seg - 1) << 4);
    if (*(u16 *)(mcb + 1) == cur_vm->refstk_seg) return 1;
    if (!told++) trace("VMM: VM %d: DOS freed the VM stub's block (owner %x): the loader's transfer buffer\n",
                       cur_vm->id, *(u16 *)(mcb + 1));
    return 0;
}
u32 xbuf_seg(void)
{
    return cur_vm == &sysvm || !dosvm_xbuf_ok() ? info->xbuf_seg : cur_vm->refstk_seg + (DOSVM_MSG >> 4);
}
u32 xbuf_lin(void) { return xbuf_seg() << 4; }
u32 xbuf_size(void)
{
    return cur_vm == &sysvm || !dosvm_xbuf_ok() ? info->xbuf_size : DOSVM_REFSTK_TOP - DOSVM_REFSTK_SIZE - DOSVM_MSG;
}

/* ---- INT 2Fh in V86 mode: the Windows functions (DDK INT 2Fh 16xxh) ---- */
static int int2f_v86(struct cregs *r)
{
    if ((AX(r) >> 8) == 0x17 && cur_vm != &sysvm) return shell_clipboard(r);    /* the clipboard */
    switch (AX(r)) {
    case 0x1600:                        /* Enhanced mode installed: 3.10 */
        SETW(r->eax, 0x0A03);
        return 1;
    case 0x1680:                        /* release time slice: AL=0 */
        vm_release();
        SETLO(r->eax, 0);
        return 1;
    case 0x1689:                        /* kernel idle (observed: AL=0): the */
        SETLO(r->eax, 0);               /* System VM releases its time slice */
        if (cur_vm == &sysvm) vm_kernel_idle();
        return 1;
    case 0x1681:                        /* begin/end critical section (the DDK) */
    case 0x1682:
        vm_crit(AX(r) == 0x1681);
        return 1;
    case 0x1683:                        /* the current VM's ID (the System VM: 1) */
        SETW(r->ebx, cur_vm->id);
        SETLO(r->eax, 0);
        return 1;
    case 0x1684: {                      /* V86 API entry (vxdapi.c) */
        u32 idx = vxdapi_v86_get(BX(r));
        SETW(r->edi, idx ? info->bp_off + idx : 0);
        r->es = idx ? info->ldr_cs : 0;
        return 1;
    }
    case 0x1687:                        /* DPMI: observed values (ARCHITECTURE.md 12.2) */
        /* in every VM (ARCHITECTURE.md 12.16): a DOS VM's as Windows 3.1's
         * in a box (DPMIPRB), 27h paragraphs of host data asked (w16's host
         * does not use them, but DOS memory after them is then where 3.1
         * puts it); the System VM's KRNL386 is asked for none, as before */
        SETW(r->eax, 0);
        SETW(r->ebx, 1);                /* 32-bit clients supported */
        SETLO(r->ecx, dpmi_cpu_type()); /* 3 a 386, 4 a 486 or later */
        SETW(r->edx, 0x005A);           /* 0.90 */
        SETW(r->esi, cur_vm == &sysvm ? 0 : 0x0027);
        r->es = info->ldr_cs;
        SETW(r->edi, info->bp_off + W386_BP_DPMI);
        return 1;
    }
    return 0;
}

/* ---- leaving Windows ---- */
static void pic_init(u32 b1, u32 b2)
{
    u32 m1 = inb(0x21), m2 = inb(0xA1);
    outb(0x20, 0x11); outb(0xA0, 0x11);     /* ICW1: edge, cascade, ICW4 */
    outb(0x21, b1);   outb(0xA1, b2);       /* ICW2: vector bases */
    outb(0x21, 4);    outb(0xA1, 2);        /* ICW3: slave on IRQ 2 */
    outb(0x21, 1);    outb(0xA1, 1);        /* ICW4: 8086 mode */
    outb(0x21, m1);   outb(0xA1, m2);
}

static void exit_windows(struct cregs *r)
{
    trace("VMM: exit, code %x\n", AX(r) & 0xFF);
    /* where the loader goes on, before the devices' exits: an interrupt
     * VPICD simulates meanwhile pushes its frames on r's stack for a
     * handler that never runs. Taken after them, the loader came back to
     * real mode on those frames, popped them for its registers and return
     * address, and ran off to an invalid opcode (INT 6 for ever, about
     * every other exit of one build, none of the next) */
    info->exit_code = AX(r);
    info->ret_ss = (u16)r->ss;
    info->ret_sp = (u16)r->esp;
    vxd_exit(r);
    /* the timer's channel 0 as the BIOS keeps it (VTD ran it in mode 2,
     * at whatever period the VMs needed) */
    outb(0x43, 0x36);
    outb(0x40, 0);
    outb(0x40, 0);
    if (!vpicd) pic_init(info->pic1_base, info->pic2_base);    /* else VPICD did, at Sys_Critical_Exit */
    fpu_exit();
    to_realmode(info->rm_tramp);
}

/* ---- hardware interrupts: w16's VPICD module owns them (vxd.c finds
 * it, w16vxd.h); the VMM hands each one over and simulates into the VM
 * what VPICD asks for, where the VM was interrupted ---- */
#define IRQ_BASE VPICD_BASE1
struct vpicd_link *vpicd;

/* io.c: no interrupt is simulated while a device's I/O handler runs (the
 * VM's state is in the handler's client registers then); the trap's end
 * (VPICD's resume) delivers what it set */
struct cregs *vmm_hold_delivery(struct cregs *r)
{
    struct cregs *o = hw_r;
    hw_r = r;
    return o;
}

/* Build_Int_Stack_Frame (vxd.c) for a device called during a trap (a
 * time-out, a hot key): the VM takes an interrupt to sel:off (an interrupt
 * frame on its stack, TF cleared). The Reboot device's only use: KERNEL's
 * Ctrl+Alt+Del procedure, which tells from where the VM was interrupted
 * whether the current task responds. Observed under w16 (CS:IP only):
 * run where the VM was idle (KERNEL's idle loop, its HLT), the procedure
 * set the sanity byte every time; run elsewhere (another place in KERNEL,
 * an application, a driver's interrupt handler) it often did not, and
 * REBOOT showed "busy or unstable" in about half the plain-DOSBox runs.
 * So the frame waits for the VM's next idle HLT in protected mode
 * (vmm_idle_hlt); a second call for the same routine while it waits (the
 * VM has not idled: a task that does not respond) makes it at once, where
 * the VM is, if that is protected mode outside a hardware interrupt's
 * handler, else at the next such trap. UNVERIFIED how Windows 3.1 times
 * it. */
static u32 bint_sel, bint_off, bint_now;    /* a frame not yet made */

static void build_int_now(struct cregs *r)
{
    trace("VMM: Build_Int_Stack_Frame at %x:%x fl %x ss:sp %x:%x ds %x\n", r->cs, r->eip, r->eflags, r->ss, r->esp, r->ds);
    dpmi_build_int(r, bint_sel, bint_off);
    bint_sel = 0;
}

static int bint_ok(struct cregs *r)
{
    return bint_sel && cur_vm == &sysvm && sysvm.pm && !(r->eflags & EFL_VM) && !dpmi_in_handler();
}

int vmm_build_int(u32 sel, u32 off)
{
    struct cregs *r = hw_r;
    if (!r || cur_vm != &sysvm || !sysvm.pm) return 0;
    bint_now = bint_sel == sel && bint_off == off;
    bint_sel = sel;
    bint_off = off;
    if (bint_now && bint_ok(r)) build_int_now(r);
    return 1;
}

/* at the end of each trap: a frame due now */
static void vmm_build_int_pending(struct cregs *r)
{
    if (bint_now && bint_ok(r)) build_int_now(r);
}

/* the VM's HLT in protected mode (idle): a waiting frame is made here */
static void vmm_idle_hlt(struct cregs *r)
{
    if (bint_ok(r)) build_int_now(r);
}

int vmm_can_deliver(void)
{
    return hw_r && (hw_r->eflags & EFL_IF);
}

/* iret: VPICD wants to know when the handler returns. In protected mode,
 * and for a protected-mode handler of an interrupt in V86 mode, the
 * handler runs to its return before this returns; a V86 handler gets a
 * second frame above the interrupt's own, whose IRET reaches the IRQIRET
 * breakpoint (v86_breakpoint), which then does the first frame's IRET.
 * The VM keeps the processor until then (vm_hw_begin, vm.c) */
int vmm_deliver(u32 vec, int iret)
{
    struct cregs *r = hw_r;
    if (vm_trace && cur_vm != &sysvm) trace("(I%x%s)", vec, r && (r->eflags & EFL_IF) ? "" : "-");
    if (!r || !(r->eflags & EFL_IF)) return 0;
    if (r->eflags & EFL_VM) {
        int d = vm_hw_begin();
        if (dpmi_v86_hook(r, vec, 1)) {
            vm_hw_end(d);
            if (iret) vpicd->iret();
        } else {
            vm_hw_end(d);
            v86_reflect(r, vec);
            /* every V86 handler's IRET reaches IRQIRET: the interrupt's
             * end (vm_hw_v86), and VPICD's VID_IRET_Proc when it asked */
            vm_hw_v86(iret);
            v86_push16(r, (u16)r->eflags);
            v86_push16(r, (u16)info->ldr_cs);
            v86_push16(r, (u16)(info->bp_off + W386_BP_IRQIRET));
        }
    } else {
        int d = vm_hw_begin();
        dpmi_int(r, vec, 1);
        vm_hw_end(d);
        if (iret) vpicd->iret();
    }
    return 1;
}

/* ---- switching VMs (vm.c decides when). Each VM has a ring-0 stack of
 * its own: a VM's traps, the nested V86 calls the VMM makes in it and the
 * devices' procedures run there, so a VM can be left at the end of any
 * trap, however deep, and taken up again later where it was. The first
 * megabyte is the VM's own page table (linear 0-4 MB), and its instance
 * data (vm.c) is copied in. ---- */
void vm_inst_out(struct vm *v);
void vm_inst_in(struct vm *v);
void io_vm_switch(struct vm *v);

void vmm_switch(struct vm *n)
{
    struct vm *o = cur_vm;
    o->kesp0 = kesp0;
    o->hw_r = hw_r;
    o->exec = cur_exec;
    if (vm_trace) trace("{%d>%d}", o->id, n->id);
    if (k_setjmp(o->kjb)) return;       /* back in o: its globals are in place */
    vm_inst_out(o);
    cur_vm = n;
    fpu_switch(n);
    pdir()[0] = n->ptab_phys | 7;
    flush_tlb();
    dpmi_vm_in(n);
    vm_inst_in(n);
    io_vm_switch(n);
    kesp0 = n->kesp0;
    tss_set_esp0(kesp0);
    hw_r = n->hw_r;
    cur_exec = n->exec;
    if (n->started) k_longjmp(n->kjb, 1);
    n->started = 1;
    resume(&n->r);                      /* a new VM's first instruction */
}

/* the trap's state for VPICD while vm.c delivers what came for a VM
 * that was switched out */
struct cregs *vmm_trap_state(struct cregs *r)
{
    struct cregs *o = hw_r;
    hw_r = r;
    return o;
}

u32 vmm_pdir_entry_get(u32 i)
{
    return pdir()[i];
}

u32 vmm_pdir_entry(u32 i, u32 v)        /* set a page directory entry; the old one */
{
    u32 o = pdir()[i];
    pdir()[i] = v;
    flush_tlb();
    return o;
}

/* ---- the trap dispatcher ---- */


/* traps since the last heartbeat, by kind (the heartbeat lists them):
 * 0-255 software interrupts by vector (V86 "v", PM "p" below), and */
#define TK_CLISTI   512                 /* PM CLI/STI (IOPL 0) */
#define TK_HLT      513                 /* HLT outside the breakpoints */
#define TK_PMBP     514                 /* PM breakpoints (HLT at SEL_PMBP) */
#define TK_IO       515                 /* trapped ports */
#define TK_V86BP    516                 /* V86 breakpoints (ARPL) */
#define TK_EXC      517                 /* other exceptions */
#define TK_N        518
static u32 tk_count[TK_N];

static void v86_int_on(struct cregs *r, int vec);

static void software_int(struct cregs *r, int vec)
{
    tk_count[(vec & 0xFF) + ((r->eflags & EFL_VM) ? 0 : 256)]++;
    if (vm_trace && cur_vm != &sysvm) trace("[%d:%x/%x b%x %x:%x]", cur_vm->id, vec, r->eax & 0xFFFF, r->ebx & 0xFFFF, r->cs, r->eip);
    if ((r->eflags & EFL_VM) && vxd_v86_int_hooks(r, vec)) return;  /* a device serviced it */
    if (r->eflags & EFL_VM) {
        u32 sp0 = r->esp;
        v86_int_on(r, vec);
        if (cur_vm->ncwvr_new) vxd_cwvr_arm(r, sp0);
    } else
        dpmi_int(r, vec, 0);
}

/* a V86 software interrupt no device serviced: on to w16's own handling
 * or the VM's handler */
static void v86_int_on(struct cregs *r, int vec)
{
    {
        if (vec == 0x10 && cur_vm != &sysvm && vdd_int10(r)) return;  /* a windowed VM's (vdd.c) */
        if (vec == 0x2F && int2f_v86(r)) return;
        if (vec == 0x2F && v86mm_int2f(r)) return;     /* a DOS VM's XMS driver */
        if (vec == 0x67 && cur_vm != &sysvm && v86mm_ems(r)) return;   /* its EMS */
        if (vec == 0x2A) vm_int2a(r);   /* DOS's critical sections: noted, then on to DOS's handler */
        if (vec == 0x28 && cur_vm->ndos) cur_vm->dos_waits = 1;   /* DOS idles (vm.c) */
        if (vec == 0x16) vm_dos_cwd();  /* (DOSBox's shell reads keys so: vm.c) */
        if (vec == 0x21) { vm_int21(r); return; }
        if (vec == 0x13) { vm_int13(r); return; }
        if (vec == 0x15 && v86mm_int15(r)) return;     /* AH=87h: the block move */
        /* INT 1Ch, 23h, 24h go to a protected-mode handler (DPMI 0.9) */
        if ((vec == 0x1C || vec == 0x23 || vec == 0x24) && dpmi_v86_hook(r, vec, 0)) return;
        /* INT 24h (critical error) in the System VM that no protected-mode
         * handler took: failed here (AL 3; 0, ignore, when DOS does not
         * allow failing but does ignoring: AH bits 3 and 5), as DOSX does
         * in Standard mode. Before, it went on to COMMAND.COM's handler,
         * whose "Abort, Retry, Fail?" was written by the BIOS over the
         * Windows screen and waited for a key the BIOS never got: the
         * system hung (the user's report, 2026-12-17: QuickTime's Open
         * dialog reading an empty CD-ROM drive's label). A DOS VM keeps
         * COMMAND.COM's prompt. UNVERIFIED: Windows 3.1's KERNEL shows its
         * own system-modal box unless the task's error mode fails it */
        if (vec == 0x24 && cur_vm == &sysvm) {
            u32 ah = (r->eax >> 8) & 0xFF;
            SETLO(r->eax, (ah & 0x08) || !(ah & 0x20) ? 3 : 0);
            return;
        }
        v86_reflect(r, vec);
    }
}

static void v86_breakpoint(struct cregs *r, u32 idx)
{
    switch (idx) {
    case W386_BP_EXIT:   exit_windows(r); break;
    case W386_BP_DPMI:   dpmi_switch(r); break;
    case W386_BP_PS2CB:  dpmi_ps2cb(r); break;
    case W386_BP_VMEXIT: vm_exited(r); break;
    case W386_BP_VMSTART: vm_start(r); break;
    case W386_BP_INT21RET: vm_int21_ret(r); break;
    case W386_BP_INT13RET: vm_int13_ret(r); break;
    case W386_BP_CWVR: vxd_cwvr_ret(r); break;
    case W386_BP_DPMIRM: dpmi_rm_entry(r); break;
    case W386_BP_NOEMS:                 /* INT 67h without EMS: back, unchanged */
        r->eip = v86_pop16(r);
        r->cs = v86_pop16(r);
        r->eflags = (r->eflags & ~0xFFFFu) | v86_pop16(r) | EFL_IOPL;
        break;
    case W386_BP_XMS: {                 /* a DOS VM's XMS call (far call) */
        u32 ip = v86_pop16(r), cs = v86_pop16(r);
        r->eip = ip;
        r->cs = cs;
        v86mm_xms(r);
        break;
    }
    case W386_BP_IRQIRET:               /* the interrupted code's own frame */
        r->eip = v86_pop16(r);
        r->cs = v86_pop16(r);
        r->eflags = (r->eflags & 0xFFFF0000u) | v86_pop16(r) | EFL_IOPL;
        if (vm_hw_v86_end()) vpicd->iret();
        break;
    case W386_BP_REFRET:
        exec_return(r);
        if (0) {
            u16 *sp = (u16 *)v86_lin(r->ss, r->esp);
            panic("REFRET outside a nested call: %x:%x ss:sp %x:%x [%x %x %x %x] ax %x refsp %x",
                  r->cs, r->eip, r->ss, r->esp, sp[0], sp[1], sp[2], sp[3], r->eax, cur_vm->refsp);
        }
        cur_exec->res = *r;
        k_longjmp(cur_exec->jb, 1);
        break;
    default:
        if (idx >= W386_BP_V86CB && idx < W386_BP_V86CB + W386_NV86CB) {
            vxd_v86_callback(r, idx - W386_BP_V86CB);
            break;
        }
        if (idx >= W386_BP_V86API && idx < W386_BP_V86API + W386_NV86API) {
            u32 ip = v86_pop16(r), cs = v86_pop16(r);   /* the far call's return */
            r->eip = ip;
            r->cs = cs;
            vxdapi_v86_call(r, idx);
            break;
        }
        panic("unknown V86 breakpoint %d at %x:%x", idx, r->cs, r->eip);
    }
}

/* CLI and STI from protected mode, where the client runs with IOPL 0 as
 * under Windows 3.1 (VX6, ARCHITECTURE.md 12.3): they raise #GP and the
 * VMM sets the client's IF, which is the VM's interrupt flag: PUSHF shows
 * it, POPF and IRET cannot change it (the processor ignores IF there at
 * CPL > IOPL), hardware interrupts reach the VM only while it is set
 * (vmm_deliver), and a request VPICD holds is delivered at the next STI.
 * V86 code keeps IOPL 3 (VX6: Windows 3.1's V86 flags are 3287h, and a
 * V86 CLI clears the real IF). Prefixes before the opcode are skipped. */
static int pm_cli_sti(struct cregs *r, u8 *op)
{
    u32 n = 0;
    while (n < 14 && (op[n] == 0x66 || op[n] == 0x67 || op[n] == 0x26 || op[n] == 0x2E
                      || op[n] == 0x36 || op[n] == 0x3E || op[n] == 0x64 || op[n] == 0x65
                      || op[n] == 0xF2 || op[n] == 0xF3))
        n++;
    if (op[n] == 0xFA) r->eflags &= ~EFL_IF;
    else if (op[n] == 0xFB) r->eflags |= EFL_IF;
    else return 0;
    r->eip = seg_32(r->cs) ? r->eip + n + 1 : ((r->eip & 0xFFFF0000u) | (u16)(r->eip + n + 1));
    return 1;
}

/* The instruction at CS:EIP, or NULL when its first 15 bytes (the most
 * an instruction has) are not all readable by the client: CS's own
 * D bit gives the offset's size (a 16-bit client can run 32-bit code
 * segments: Win32s, Watcom's extender for Windows) */
static u8 *code_ptr(struct cregs *r)
{
    u32 lin;
    if (r->eflags & EFL_VM) return (u8 *)v86_lin(r->cs, r->eip);
    lin = sel_base(r->cs) + (seg_32(r->cs) ? r->eip : (r->eip & 0xFFFF));
    return lin_user_ok(lin, 15, 0) ? (u8 *)lin : NULL;
}

/* vmmasm.asm's #GP fast path: may an STI that enables the client's
 * interrupts go on without the trap's work (nothing for VPICD to deliver
 * to the VM, no Build_Int_Stack_Frame frame waiting)? */
int __cdecl sti_ok(void)
{
    return vpicd && vpicd->pending && !vpicd->pending() && !bint_sel;
}

/* A heartbeat in the trace every 20 s of system time: where the
 * System VM is, how deep the nested calls go and how many of each
 * hardware interrupt came, so that a hang shows where it is. */
static u32 irq_count[16], hb_ticks, hb_n;

static void heartbeat(struct cregs *r)
{
    int i;
    hb_ticks = vmm_last_time();
    trace("VMM: heartbeat %d in VM %d at %s %x:%x fl %x, depth %d, PM last %x:%x, irqs",
          ++hb_n, cur_vm->id, (r->eflags & EFL_VM) ? "V86" : "PM", r->cs, r->eip, r->eflags,
          exec_depth(), sysvm.last_cs, sysvm.last_ip);
    for (i = 0; i < 16; i++) if (irq_count[i]) trace(" %d:%d", i, irq_count[i]);
    trace(", PIC masks %x %x, trapped I/O %d", inb(0x21), inb(0xA1), io_traps);
    io_busiest();
    {   /* the timing work: the real timer's period, time-outs (set, run,
         * waiting), device events (queued, run, waiting), nested far
         * calls, whether a handler runs on the host stack */
        u32 nt, pc = vtd_heartbeat(&nt);
        trace(", timer %d, tmo %d/%d/%d, events %d/%d/%d, nest %d, handler %d", pc,
              hb_tmo_set, hb_tmo_run, nt, hb_ev_q, hb_ev_run, vm_events_waiting(), hb_nest,
              dpmi_in_handler());
        hb_tmo_set = hb_tmo_run = hb_ev_q = hb_ev_run = hb_nest = 0;
    }
    if (vpicd && vpicd->state) {
        /* the System VM's virtual PIC: mask, in service, requests
         * (devices', VPICD's), physically in service, IRETs waited for */
        u32 o[6];
        vpicd->state(VMH(&sysvm), o);
        trace(", vpic %x/%x/%x/%x phys %x irets %d", o[0], o[1], o[2], o[3], o[4], o[5]);
    }
    trace(", traps");
    for (i = 0; i < TK_N; i++)
        if (tk_count[i]) {
            if (i < 512) trace(" %c%x:%d", i < 256 ? 'v' : 'p', i & 0xFF, tk_count[i]);
            else trace(" %s:%d", i == TK_CLISTI ? "clisti" : i == TK_HLT ? "hlt" : i == TK_PMBP ? "pmbp"
                       : i == TK_IO ? "io" : i == TK_V86BP ? "v86bp" : "exc", tk_count[i]);
            tk_count[i] = 0;
        }
    if (r->eflags & EFL_VM) {
        /* registers and stack words only: never code bytes (ARCHITECTURE.md 3) */
        u16 *sp = (u16 *)v86_lin(r->ss, r->esp);
        trace(", ss:sp %x:%x", r->ss, r->esp & 0xFFFF);
        for (i = 0; i < 8; i++) trace(" %04x", sp[i]);
        trace(", ax %x bx %x cx %x dx %x ds %x es %x", r->eax, r->ebx, r->ecx, r->edx, r->ds, r->es);
    }
    {   /* each VM: idle, suspended (count), ended, closing, DOS calls, critical, priority boost, at;
         * a DOS VM's virtual PIC (mask, in service, requests) and flags */
        struct vm *v;
        trace(", VMs");
        for (v = vm_list; v; v = v->next) {
            trace(" %d:i%d s%d/%d e%d c%d d%d/%d/%d p%d %x:%x", v->id, v->idle, v->suspended, v->susp_count,
                  v->ended, v->closing, v->ndos, v->indos, v->crit, v->exec_prio, v->r.cs, v->r.eip);
            if (v != &sysvm && !v->ended && vpicd && vpicd->state) {
                u32 o[6];
                vpicd->state(VMH(v), o);
                trace(" vpic %x/%x/%x/%x fl %x", o[0], o[1], o[2], o[3], v->r.eflags);
            }
        }
    }
    trace("\n");
}

int in_hwint, r0_depth;

void __cdecl trap(struct tframe *f)
{
    /* the client's state is worked on in this frame's own copy: handlers
     * may run nested V86 code (exec_v86), whose traps use sysvm.r */
    struct cregs local;
    struct cregs *r = &local, *saved_hw_r;
    u32 vec = f->vec;
    u8 *op;

    /* the coprocessor's state of another VM still loaded (fpu.c): the
     * instruction goes on with this VM's */
    if (vec == 7 && fpu_nm()) return;

    if (!(f->eflags & EFL_VM) && !(f->cs & 3)) {
        if (vec >= IRQ_BASE && vec < IRQ_BASE + 16) {
            /* an outside VxD's own code with interrupts on (its STI: the
             * VMM's and w16's devices' code never runs so, their entries
             * clear IF): the interrupt is VPICD's now, as under Windows
             * 3.1, whose VMM takes hardware interrupts whenever IF is set
             * (the DDK). Before, it was dropped without an EOI, and the
             * 8259 kept that IRQ and every lower one from then on */
            if (vpicd) {
                irq_count[vec - IRQ_BASE]++;
                if (dying && vec == IRQ_BASE) dying_tick();
                r0_depth++; in_hwint++;
                vpicd->hw_int(vec - IRQ_BASE);
                r0_depth--; in_hwint--;
            }
            return;
        }
        if (vec == 0x20) { vxd_link(f); return; }               /* a VxD's dynamic link */
        /* the VMM or a device touching a client's page that is in the
         * paging file (or not used yet): pager.c brings it in */
        if (vec == 14 && pager_fault(get_cr2())) return;
        /* a device's block page not there yet, a hooked V86 page
         * (Hook_V86_Page; through a VM's high linear address too) */
        if (vec == 14 && memsvc_page_fault(get_cr2(), f->err, NULL)) return;
        if ((vec == 14 || vec == 1) && vxd_watch_fault(vec, &f->eflags, f->eip)) return;
        if (vec == 1 && vxd_step(f)) return;
        if (vec < 32 && vxd_vmm_fault(f, vec)) return;  /* Hook_VMM_Fault */
        panic("exception %x err %x at %x:%x cr2 %x eax %x esi %x edi %x ecx %x ebx %x edx %x ebp %x",
              vec, f->err, f->cs, f->eip, get_cr2(), f->eax, f->esi, f->edi, f->ecx, f->ebx, f->edx, f->ebp);
    }
    /* (CLI and STI from a protected-mode client, the commonest trap of
     * all, never come here when they can be done at once: vmmasm.asm's
     * gp_fast does them for every LDT code segment, CLI always, STI when
     * interrupts were on or sti_ok. The C copy of that test here found
     * nothing gp_fast had not, and cost every other #GP from ring 3 (the
     * host's breakpoints, trapped I/O) a descriptor and page-table walk:
     * gone, an outside audit's P1) */
    dpmi_stack_forget();                /* (the stack page dpmi.c checked) */
    r->edi = f->edi; r->esi = f->esi; r->ebp = f->ebp; r->ebx = f->ebx;
    r->edx = f->edx; r->ecx = f->ecx; r->eax = f->eax;
    r->eip = f->eip; r->eflags = f->eflags; r->esp = f->esp;
    r->cs = f->cs & 0xFFFF; r->ss = f->ss & 0xFFFF;
    if (f->eflags & EFL_VM) {
        r->ds = f->v86ds & 0xFFFF; r->es = f->v86es & 0xFFFF;
        r->fs = f->v86fs & 0xFFFF; r->gs = f->v86gs & 0xFFFF;
    } else {
        r->ds = f->ds & 0xFFFF; r->es = f->es & 0xFFFF;
        r->fs = f->fs & 0xFFFF; r->gs = f->gs & 0xFFFF;
    }

    if (!(r->eflags & EFL_VM) && r->cs != SEL_PMBP) {
        cur_vm->last_cs = r->cs;
        cur_vm->last_ip = r->eip;
        cur_vm->last_ds = r->ds;
    }
    /* also at the breakpoints: a handler that chains with PUSHF, CALL FAR
     * has its own words below the frame */
    if (!(r->eflags & EFL_VM)) dpmi_note_pm(r);
    /* V86 code running on the reflection stack (a reflected interrupt, a
     * DOS or BIOS call made for the client): an interrupt that is then
     * reflected again must build its frame below where that code is, not
     * at the stack's start for this nesting level (the same as the host
     * stack, dpmi.c). Before, the new frame overwrote the interrupted
     * code's stack now and then: V86 code resumed at a garbage CS:IP, an
     * invalid opcode reflected to the BIOS for ever (seen in about 1 in 7
     * boots under load, while fonts loaded). */
    if ((r->eflags & EFL_VM) && on_refstk(r->ss, r->esp) && (u16)r->esp < cur_vm->refsp)
        cur_vm->refsp = (u16)r->esp;
    else if ((r->eflags & EFL_VM) && (u16)r->ss == cur_vm->refstk_seg && cur_vm == &sysvm
             && (u16)r->esp + W386_REFSTK_SIZE < cur_vm->refstk_top) {
        /* (below the reflection stack: above it is the loader's own) */
        static int told;                /* (once: who that code is) */
        if (!told++)
            trace("VMM: V86 code at %x:%x on the loader's segment at sp %x, vector %x, %d nested\n",
                  r->cs, r->eip, r->esp, vec, exec_depth());
    }
    /* the same when the code has left the reflection stack: MS-DOS 4.00
     * saves its caller's registers on the caller's stack, switches to its
     * own and enables interrupts. A hardware interrupt taken there whose
     * protected-mode handler reflects an interrupt of its own (the display
     * driver's INT 2Fh 4003h/4004h) built that frame at the nested call's
     * start, over DOS's saved registers: the call came back with garbage
     * in them and KRNL386 faulted after closing BOOTLOG.TXT. A gap below
     * the call's frame keeps what the code pushed before switching. */
    else if ((r->eflags & EFL_VM) && cur_exec && cur_exec->vm == cur_vm && cur_exec->sp0
             && (u16)(cur_exec->sp0 - REFSTK_GAP) < cur_vm->refsp)
        cur_vm->refsp = (u16)(cur_exec->sp0 - REFSTK_GAP);
    /* the state VPICD simulates interrupts into, for the whole trap: a
     * device called during it (an I/O handler, a hot key) may set a
     * request, which must go to this state (taken now if it has
     * interrupts on, else at its STI), never to an outer one */
    saved_hw_r = hw_r;
    hw_r = r;
    if (vec >= IRQ_BASE && vec < IRQ_BASE + 16) {
        u32 irq = vec - IRQ_BASE;
        irq_count[irq]++;
        if (vm_trace && irq == 1) trace("(K%d)", cur_vm->id);
        /* (by the system time: the real timer may run faster than the
         * BIOS's 18.2 Hz, VTD) */
        if (irq == 0 && vmm_last_time() - hb_ticks >= 20000) heartbeat(r);
        in_hwint++;
        vpicd->hw_int(irq);
        in_hwint--;
    } else if (vec == 13 && !f->err && !(r->eflags & EFL_VM) && r->cs == SEL_PMBP && r->eip < info->pmbp_count) {
        /* the host's breakpoint segment holds HLT bytes only: no need
         * to read the instruction (P1) */
        tk_count[TK_PMBP]++;
        dpmi_pmbp(r, r->eip);
    } else if (vec == 13 && !(r->eflags & EFL_VM) && (op = code_ptr(r)) == NULL) {
        vxd_pm_fault(r, 13, f->err);    /* code the VMM cannot read: the client's fault */
    } else if (vec == 13) {
        if (f->err & 2) {
            /* INT n through a DPL 0 gate: CD n, CC (INT 3) or CE (INTO) */
            if (r->eflags & EFL_VM) op = code_ptr(r);  /* (protected mode: above) */
            if ((r->eflags & (EFL_VM | EFL_IF)) == (EFL_VM | EFL_IF) && vpicd && vpicd->pending
                && vpicd->pending()) {
                /* a hardware interrupt the VM would take is waiting:
                 * the processor takes it before the INT, which runs
                 * after its handler's IRET (VPICD delivers it as this
                 * trap ends). V86 code enables interrupts with STI and
                 * IRET untrapped (IOPL 3), so a request made while its
                 * interrupts were off waits for a trap with them on, and
                 * an INT's own frame has them off: a DOS VM polling
                 * INT 16h that VMPOLL idles ran only from the INT 16h
                 * handler's start to its next INT 16h, and its keys and
                 * ticks never came in (the user's report, 2026-12-06:
                 * QEMU's BIOS, a DOS box's keyboard dead after a key or
                 * two) */
            } else {
                r->eip += (op[0] == 0xCD) ? 2 : 1;
                software_int(r, f->err >> 3);
            }
        } else {
            if (r->eflags & EFL_VM) op = code_ptr(r);
            if (op[0] == 0xF4) {
                if (!(r->eflags & EFL_VM) && r->cs == SEL_PMBP) {
                    tk_count[TK_PMBP]++;
                    dpmi_pmbp(r, r->eip);
                } else {
                    tk_count[TK_HLT]++;
                    r->eip++;           /* HLT: carry on (idle) */
                    if (!(r->eflags & EFL_VM)) vmm_idle_hlt(r);
                    /* another VM may run meanwhile. Windows 3.1 does not
                     * give up a VM's slice at a HLT in V86 mode: DOSBox-X's
                     * shell, which halts between its keyboard polls, got
                     * its full share there (VX13, ARCHITECTURE.md 12.12);
                     * w16 does, but with [w16] V86HltYield=0 */
                    if ((!(r->eflags & EFL_VM) || !info->hlt_stock)
                        && !((r->eflags & EFL_IF) && vpicd && vpicd->pending && vpicd->pending()))
                        vm_idle();      /* (not with an interrupt it takes now: it ends the HLT) */
                }
            } else if (!f->err && io_trap(r, op))
                tk_count[TK_IO]++;      /* a trapped port */
            else if ((r->eflags & EFL_VM) && vxd_v86_fault(r, 13, f->err))
                ;                       /* a device's handler (Hook_V86_Fault) */
            else if ((r->eflags & EFL_VM) && cur_vm != &sysvm)
                vm_crashed(r);          /* a DOS VM's: that VM ends (vm.c) */
            else if (r->eflags & EFL_VM) {
                /* (the registers and the stack's words, data only: where
                 * the call came from) */
                u16 *sp = (u16 *)v86_lin(r->ss, r->esp & 0xFFFF);
                panic("V86 #GP at %x:%x err %x eax %x ebx %x ecx %x edx %x ss:sp %x:%x "
                      "stack %x %x %x %x %x %x %x %x %x %x %x %x",
                      r->cs, r->eip, f->err, r->eax, r->ebx, r->ecx, r->edx, r->ss, r->esp,
                      sp[0], sp[1], sp[2], sp[3], sp[4], sp[5], sp[6], sp[7], sp[8], sp[9], sp[10], sp[11]);
            }
            else if (!f->err && pm_cli_sti(r, op))
                tk_count[TK_CLISTI]++;
            else
                { tk_count[TK_EXC]++; vxd_pm_fault(r, 13, f->err); }
        }
    } else if (vec == 6 && (r->eflags & EFL_VM)) {
        u32 lin = v86_lin(r->cs, r->eip);
        op = (u8 *)lin;
        if (op[0] == 0x63 && lin >= bp_lin && lin < bp_lin + info->bp_count) {
            tk_count[TK_V86BP]++;
            v86_breakpoint(r, lin - bp_lin);
        }
        else if (!vxd_v86_fault(r, 6, 0))
            v86_reflect(r, 6);
    } else if (vec < 32) {
        if (r->eflags & EFL_VM) {
            if (vec == 14 && vdd_page_fault(r, get_cr2(), f->err))
                ;                       /* a windowed VM's plane memory (vdd.c) */
            else if (vec == 14 && memsvc_page_fault(get_cr2(), f->err, NULL))
                ;                       /* a hooked page (Hook_V86_Page) */
            else if (vxd_v86_fault(r, vec, f->err))
                ;                       /* a device's handler (Hook_V86_Fault) */
            else if (vec == 14 && cur_vm != &sysvm) vm_crashed(r);
            else if (vec == 14) panic("V86 page fault at %x:%x cr2 %x", r->cs, r->eip, get_cr2());
            else if (vec == 19)
                v86_reflect(r, fpu_xm_v86_vector());    /* #XM: not the BIOS's INT 13h (fpu.c) */
            else
            v86_reflect(r, vec);
        } else if (vec == 14 && pager_fault(get_cr2()))
            ;                           /* a page from the paging file (pager.c) */
        else if (vec == 14 && memsvc_page_fault(get_cr2(), f->err, NULL))
            ;                           /* a hooked V86 page a client touched */
        else
            { tk_count[TK_EXC]++; vxd_pm_fault(r, vec, f->err); }
    } else
        software_int(r, vec);           /* through a DPL 3 gate */
    /* (each only when it is not the one the processor came from with,
     * which it had loaded itself: most traps go back where they came
     * from, and a call per trap was a tenth of a trapped IN's time, VX16) */
    if (!(r->eflags & EFL_VM)
        && (((r->cs != (f->cs & 0xFFFF) || (f->eflags & EFL_VM)) && !pm_code_sel_ok(r->cs))
            || ((r->ss != (f->ss & 0xFFFF) || (f->eflags & EFL_VM)) && !pm_stack_sel_ok(r->ss)))) {
        /* catch a bad state before the processor does (dpmi.c turns the
         * ones a client can make into its own faults first) */
        u8 *d = sel_desc(r->cs);
        panic("resuming PM at %x:%x ss %x with a bad CS or SS (access %x) after vector %x err %x from %x:%x",
              r->cs, r->eip, r->ss, d ? d[5] : 0, vec, f->err, f->cs, f->eip);
    }
    vmm_build_int_pending(r);
    if (vpicd) vpicd->resume();         /* virtual interrupts VPICD has pending */
    hw_r = hw_r_unwind ? hw_r_unwound : saved_hw_r;    /* (exec_unwind) */
    hw_r_unwind = 0;
    vm_end_trap(&local);
    cur_vm->r = local;
    resume(&cur_vm->r);
}

/* ---- start-up ---- */
void __cdecl vmm_main(struct w386_info *inf)
{
    int i;

    info = inf;
    if (info->log_port) {
        outb(info->log_port + 3, 0x80);
        outb(info->log_port + 0, 1);    /* 115200 */
        outb(info->log_port + 1, 0);
        outb(info->log_port + 3, 0x03);
        outb(info->log_port + 1, 0);
        outb(info->log_port + 4, 0x03);  /* DTR, RTS: DOSBox's nullmodem sends then */
    }
    { extern int dpmi_verbose; dpmi_verbose = exec_trace = info->trace == 1; }
    vm_trace = info->trace == 2;
    trace("w16 VMM: %d KB at %x, image %x+%x\n", info->xms_size >> 10, info->xms_phys,
          info->img_off, info->img_size);
    next_page = info->img_off + info->img_size;
    nfree_pages = (info->xms_size - next_page) / 4096;
    bp_lin = v86_lin(info->ldr_cs, info->bp_off);
    pmbp_lin = v86_lin(info->ldr_ds, info->pmbp_off);

    /* GDT */
    memset(gdt, 0, sizeof(gdt));
    set_desc(gdt + SEL_CODE, 0, 0xFFFFFFFF, 0x9A, 0x4);
    set_desc(gdt + SEL_DATA, 0, 0xFFFFFFFF, 0x92, 0x4);
    set_desc(gdt + SEL_TSS, (u32)&tss, sizeof(tss) - 1, 0x89, 0);
    set_desc(gdt + SEL_RMCODE, (u32)info->ldr_cs << 4, 0xFFFF, 0x9A, 0);
    set_desc(gdt + SEL_RMDATA, 0, 0xFFFF, 0x92, 0);
    set_desc(gdt + SEL_LDT, (u32)ldt, ldt_limit, 0x82, 0);
    set_desc(gdt + (SEL_PMBP & ~7), pmbp_lin, info->pmbp_count - 1, 0xFA, 0);
    /* selector 40h: programs take it for the BIOS data area, segment 40h
     * (KERNEL's __0040H is another selector; Windows 3.1's WIN386 gives
     * 40h itself base 400h, limit 2FFh). It was a flat ring-3 selector
     * here, base 0: Visual C++ 1.52's CodeView (CVW.EXE) writes the BIOS's
     * screen rows at 40:84h when it takes the display, and so wrote over
     * the real-mode INT 21h vector; the next DOS call ran garbage */
    set_desc(gdt + (SEL_BIOSDATA & ~7), 0x400, 0x2FF, 0xF2, 0);
    set_desc(gdt + (SEL_FLAT7B & ~7), 0, 0xFFFFFFFF, 0xF2, 0x4);   /* SHELL's (Windows 3.1: 7Bh) */
    gdtr.limit = sizeof(gdt) - 1;
    gdtr.base = (u32)gdt;
    lgdt(&gdtr);
    /* IDT: DPL 0 for the exceptions and the hardware interrupts (an INT n
     * there from V86 mode or ring 3 then raises #GP and is told apart),
     * DPL 3 for the rest */
    for (i = 0; i < 256; i++)
        set_gate(i, trap_stubs[i], (i < 32 || (i >= IRQ_BASE && i < IRQ_BASE + 16)) ? 0 : 3);
    idtr.limit = IDT_SIZE - 1;
    idtr.base = (u32)idt;
    lidt(&idtr);
    /* TSS: the ring-0 stack, every I/O port allowed */
    memset(&tss, 0, sizeof(tss));
    tss.esp0 = (u32)kstack_top;
    kesp0 = tss.esp0;
    tss.ss0 = SEL_DATA;
    tss.iobase = (u16)((u8 *)tss.iomap - (u8 *)&tss);
    tss.iomap[8192] = 0xFF;
    ltr(SEL_TSS);
    memset(ldt, 0, LDT_MAX * 8);
    lldt(SEL_LDT);
    /* the 8259s are VPICD's (it moves them to 50h/58h at Sys_Critical_Init) */
    vm_sys_init();
    fpu_init();
    dpmi_init();
    pager_init();
    vxd_init();
    vm_snapshot();

    /* the System VM: the loader, back from pm_go, in V86 mode */
    memset(&sysvm.r, 0, sizeof(sysvm.r));
    sysvm.r.cs = info->v86_cs;
    sysvm.r.eip = info->v86_ip;
    sysvm.r.ss = info->v86_ss;
    sysvm.r.esp = info->v86_sp;
    sysvm.r.ds = info->v86_ds;
    sysvm.r.es = info->v86_es;
    sysvm.r.eflags = (info->v86_flags & 0xFFFF & ~EFL_NT) | EFL_VM | EFL_IOPL | EFL_IF | 2;
    trace("VMM: System VM at %x:%x\n", sysvm.r.cs, sysvm.r.eip);
    vm_started = 1;
    resume(&sysvm.r);
}
