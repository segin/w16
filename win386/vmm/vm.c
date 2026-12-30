/* vm.c - w16 VMM: the virtual machines (ARCHITECTURE.md 12.10). The
 * System VM (sysvm: the loader, then KRNL386 and Windows) and the DOS VMs
 * the SHELL device creates for the MS-DOS Prompt and other DOS programs:
 * their memory, instance data, creation and destruction, and the
 * scheduler that gives them time.
 *
 * Memory. Linear 0-4 MB is each VM's own page table (vmm.c switches the
 * page directory's first entry): below the first page of the free memory
 * Windows found (DOS, its drivers and TSRs, the WIN386 loader) every VM
 * sees the same physical pages; from there to the top of conventional
 * memory a DOS VM has pages of its own (the System VM keeps the real
 * ones); video memory, the ROMs and the HMA are shared. Each VM's first
 * megabyte is also mapped at a high linear address of its own (its
 * control block's CB_High_Linear: the page table again, at C0000000h + ID
 * x 4 MB), where devices and the System VM's grabber reach a VM that is
 * not running. Instance data (the DDK's word for data DOS and the BIOS
 * keep once but each VM needs a copy of): the interrupt vectors and the
 * BIOS data area (0-4FFh), DOS's swappable data area (INT 21h 5D06h:
 * current PSP, DTA, InDOS...) and the bytes between the free memory's MCB
 * and the first private page, and after the last one; they are copied
 * out and in at each switch. A new VM starts with them as they were when
 * Windows started (vm_snapshot).
 *
 * A DOS VM starts at the loader's VM stub (ldrasm.asm), which takes 4 KB
 * of the VM's free memory as a PSP of its own, EXECs the program SHELL
 * named (vm_set_program writes its path, command tail and directory
 * there) and reports its end at the VMEXIT breakpoint (vm_exited).
 *
 * The scheduler. A VM runs until its time slice is over (timer ticks: its
 * priority / 50, the foreground priority for the VM with the execution
 * focus, scaled by SYSTEM.INI [386Enh] MinTimeslice / 20 ms, at least one
 * tick; the System VM's priorities are WinTimeslice's; UNVERIFIED how
 * Windows 3.1 turns WinTimeSlice, MinTimeslice and the PIF's priorities
 * into time: w16's defaults keep the slices it had), it idles (HLT, INT 2Fh 1680h,
 * Release_Time_Slice) or another VM gets an interrupt while it idles. A
 * VM inside one of DOS's critical sections (INT 2Ah 80h/81h, which DOS
 * makes around its shared tables) is not taken off then. Every tick wakes
 * every VM. Switches happen at the end of a trap (vmm.c vmm_switch).
 *
 * Sources: the Windows 3.1 DDK's Virtual Device Adaptation Guide (.tools/
 * docs/vdag31: the VM control block's fields, Create_VM ... Destroy_VM,
 * the scheduler and VM services, instance data, _DOSMGR_Exec_VM); MS-DOS
 * 4.00 (INT 21h 5D06h, the MCB layout, INT 2Ah 80h/81h/82h); Intel 80386
 * Programmer's Reference Manual (paging). Observed under Windows 3.1 with
 * VXS.386 (tests/vxd/vxs.asm, tests/vxsrun.sh): the WIN386 handover note.
 */
#include "vmm.h"

struct vm *cur_vm = &sysvm;
struct vm *vm_list = &sysvm;
struct vm *vm_focus = &sysvm;
static struct vm *vm_pool;              /* destroyed VMs, kept with their memory */
static u32 cb_next = VM_CB_RESERVED;    /* _Allocate_Device_CB_Area */

#define HIGH_LIN(id)    (0xC0000000u + (id) * 0x400000u)
#define HIGH_PDE(id)    (0x300 + (id))
#define KSTACK_SIZE     16384
#define MAX_VM_ID       255             /* the high linear windows: C0000000h-FFFFFFFFh */

struct vmev { struct vmev *next; struct vm *vm; void (*fn)(struct vm *, void *); void *arg; };
static struct vmev *events;             /* VM events (vm_event) */
/* a device's event (event_service, below): what is to be called, and how */
struct devev { u32 proc, ref, cancelled, global, flags, due; s32 boost; };
static void devev_run(struct vm *v, void *arg);
static void crit_gone(struct vm *v);
static void i13_frame_check(struct cregs *r);
static struct vm *boost;                /* a VM with events: next to run */
int resched;
static struct vm *cwd_owner;            /* the VM DOS's current directory is (vm_dos_cwd) */

void vmm_switch(struct vm *n);
u32 vmm_pdir_entry(u32 i, u32 v);
struct cregs *vmm_trap_state(struct cregs *r);
void page_free(u32 phys);

/* ---- instance data ---- */
struct irange { u32 lin, len; };
static struct irange *irng;
static u32 n_irng, max_irng, inst_size;
static u8 *inst_snap;                   /* as at Windows' start */
static u32 priv_start, priv_end;        /* the private pages (linear, 4 KB aligned) */
/* what follows the free arena in the private pages, as at Windows' start:
 * the MCB that links the upper memory blocks (9FFFh where DOS has UMBs) */
static u8 *tail_snap;
static u32 tail_lin, tail_size;

static void add_range(u32 lin, u32 len)
{
    if (!len) return;
    if (n_irng == max_irng) {
        u32 n = max_irng ? max_irng * 2 : 16;
        struct irange *t = kmalloc(n * sizeof(*t));
        if (!t) return;
        if (irng) { memcpy(t, irng, n_irng * sizeof(*t)); kfree(irng); }
        irng = t;
        max_irng = n;
    }
    irng[n_irng].lin = lin;
    irng[n_irng].len = len;
    n_irng++;
    inst_size += len;
}

static void inst_copy(u8 *buf, int out)
{
    u32 i, o = 0;
    for (i = 0; i < n_irng; i++) {
        if (out) memcpy(buf + o, (void *)irng[i].lin, irng[i].len);
        else memcpy((void *)irng[i].lin, buf + o, irng[i].len);
        o += irng[i].len;
    }
}

void vm_inst_out(struct vm *v) { if (v->inst) inst_copy(v->inst, 1); }
void vm_inst_in(struct vm *v) { if (v->inst) inst_copy(v->inst, 0); }
/** @brief DOS's data as they were when Windows started (vmm.c: it ends for an error). */
void vm_inst_first(void) { if (inst_snap) inst_copy(inst_snap, 0); }

/* where the VMM reaches v's address lin (below 1 MB + 64 KB) now */
u32 vm_lin(struct vm *v, u32 lin)
{
    u32 i, o = 0;
    if (v == cur_vm) return lin;
    for (i = 0; i < n_irng; i++) {
        if (lin >= irng[i].lin && lin < irng[i].lin + irng[i].len)
            return (u32)v->inst + o + (lin - irng[i].lin);
        o += irng[i].len;
    }
    return HIGH_LIN(v->id) + lin;
}

static void vm_poke(struct vm *v, u32 lin, const void *src, u32 n)
{
    const u8 *s = src;
    while (n--) *(u8 *)vm_lin(v, lin++) = *s++;
}

/* ---- the System VM ---- */
void vm_sys_init(void)
{
    sysvm.id = 1;
    sysvm.cb = kmalloc(VM_CB_SIZE);
    sysvm.client = kmalloc(sizeof(struct client_regs));
    if (!sysvm.cb || !sysvm.client) panic("no memory for the System VM");
    sysvm.ptab_phys = vmm_pdir_entry(0, 0) & ~0xFFFu;
    vmm_pdir_entry(0, sysvm.ptab_phys | 7);
    vmm_pdir_entry(HIGH_PDE(1), sysvm.ptab_phys | 7);
    sysvm.cb->status = 0;
    sysvm.cb->high_linear = HIGH_LIN(1);
    sysvm.cb->client_pointer = (u32)sysvm.client;
    sysvm.cb->vmid = 1;
    sysvm.cb->vm = &sysvm;
    sysvm.started = 1;
    sysvm.refstk_seg = info->refstk_seg;
    sysvm.refstk_top = info->refstk_top;
    sysvm.refsp = info->refstk_top;
    /* SYSTEM.INI [386Enh] WinTimeSlice's default (UNVERIFIED that w16
     * should read it; the DDK's priorities are 1-10000) */
    /* SYSTEM.INI [386Enh] WinTimeslice (the loader reads it; 100,50 when
     * absent, as Windows 3.1's Control Panel shows) */
    sysvm.prio_fg = info->win_fg ? info->win_fg : 100;
    sysvm.prio_bg = info->win_bg ? info->win_bg : 50;
    sysvm.slice = 2;
}

/* the first free arena from the free MCB the loader found (vm_snapshot
 * takes it: the DOS VMs' private memory starts after it); 0 if none */
static u32 free_arena(void)
{
    u32 mcb = (u32)info->free_mcb << 4, top = (u32)info->mem_top << 4;
    while (mcb && mcb < top && *(u8 *)mcb == 'M' && *(u16 *)(mcb + 1))
        mcb += ((u32)*(u16 *)(mcb + 3) + 1) << 4;
    if (!mcb || mcb >= top || (*(u8 *)mcb != 'M' && *(u8 *)mcb != 'Z') || *(u16 *)(mcb + 1)) return 0;
    return mcb;
}

static u32 gv86_mcb;                    /* the first global V86 block's MCB, 0: none */
static u8 gv86_type;                    /* its arena's type ('M' or 'Z') and size before */
static u16 gv86_size;

/**
 * @brief Windows ends: the global V86 data area's DOS blocks (owner 8,
 *        "SC") become the free arena they were cut from, as DOS had it
 *        before (Windows 3.1 keeps that data inside WIN386's own memory,
 *        which goes with it; win386exit's treex: nothing left behind).
 */
void vm_global_v86_free(void)
{
    u8 *m = (u8 *)gv86_mcb;
    if (!m) return;
    m[0] = gv86_type;
    *(u16 *)(m + 1) = 0;
    *(u16 *)(m + 3) = gv86_size;
    memset(m + 5, 0, 11);
    gv86_mcb = 0;
}

/* _GetFirstV86Page, _GetLastV86Page (memsvc.c): the first page of a VM's
 * own memory (during the devices' initialisation: where it will start),
 * the last page of conventional memory */
u32 vm_first_v86_page(void)
{
    u32 mcb;
    if (priv_start) return priv_start >> 12;
    mcb = free_arena();
    return mcb ? (mcb + 0x10 + 0xFFF) >> 12 : 0;
}

u32 vm_last_v86_page(void)
{
    return (((u32)info->mem_top << 4) >> 12) - 1;
}

/* The global V86 data area (the DDK's _Allocate_Global_V86_Data_Area,
 * during the devices' initialisation): n bytes at a multiple of align
 * from the start of the free arena, which becomes a DOS memory block of
 * the system's (owner 8, "SC") before a smaller free arena; the DOS VMs'
 * own memory then starts later (the first V86 page moves, as the DDK
 * says it may). Inquire: the most bytes that do not move the first V86
 * page. The linear address (every VM sees it: below the first V86
 * page), or 0 */
u32 vm_global_v86_alloc(u32 n, u32 align, int inquire)
{
    u32 mcb = free_arena(), data, a, paras, left, first;
    if (priv_start || !mcb || !align) return 0;
    data = mcb + 0x10;
    a = (data + align - 1) / align * align;
    first = (data + 0xFFF) & ~0xFFFu;
    if (inquire) return first >= a + 0x20 ? first - a - 0x20 : 0;
    if (!n) return 0;
    paras = (a + n - data + 15) >> 4;
    left = *(u16 *)(mcb + 3);
    if (left < paras + 1 + 0x200) return 0;     /* (DOS VMs need their memory) */
    if (!gv86_mcb) {
        gv86_mcb = mcb;
        gv86_type = *(u8 *)mcb;
        gv86_size = (u16)left;
    }
    {
        u8 *m = (u8 *)mcb, *f = (u8 *)(data + (paras << 4));
        f[0] = m[0];
        *(u16 *)(f + 1) = 0;
        *(u16 *)(f + 3) = (u16)(left - paras - 1);
        memset(f + 5, 0, 11);
        m[0] = 'M';
        *(u16 *)(m + 1) = 8;
        *(u16 *)(m + 3) = (u16)paras;
        memset(m + 5, 0, 11);
        m[8] = 'S'; m[9] = 'C';
    }
    return a;
}

/* the temporary V86 data area (_Allocate_Temp_V86_Data_Area): the free
 * arena's start, n bytes, zeroed; it stays the free arena's */
u32 vm_temp_v86_area(u32 n)
{
    u32 mcb = free_arena();
    if (priv_start || !mcb || ((u32)*(u16 *)(mcb + 3) << 4) < n) return 0;
    memset((void *)(mcb + 0x10), 0, n);
    return mcb + 0x10;
}

/* an instance data range before vm_snapshot (GVDAInstance); 0 after */
int vm_add_instance(u32 lin, u32 len)
{
    u32 n = n_irng;
    if (inst_snap) return 0;
    add_range(lin, len);
    return !len || n_irng > n;
}

int vm_instance_range(u32 lin, u32 len)
{
    u32 i;
    for (i = 0; i < n_irng; i++)
        if (lin < irng[i].lin + irng[i].len && irng[i].lin < lin + len) return 1;
    return 0;
}

/** @brief The instance data DOS's resident programs asked for as Windows
 *         started (the DDK, INT 2Fh 1605h: ES:BX a chain of
 *         Win386_Startup_Info_Struc: +02h the next, +0Eh a list of 6-byte
 *         items, a far pointer and a size, ended by a pointer of 0): a mouse
 *         driver's pointer, a command line editor's lines. */
static void startup_instances(void)
{
    u32 p = info->startup_info, n, k, top = (u32)info->mem_top << 4;
    for (n = 0; p && n < 64; n++) {
        const u8 *s = (const u8 *)(((p >> 16) << 4) + (p & 0xFFFF));
        u32 l = *(const u32 *)(s + 0x0E);
        if (s[0] < 3) break;                    /* (the structure's version) */
        for (k = 0; l && k < 64; k++) {
            const u8 *it = (const u8 *)(((l >> 16) << 4) + (l & 0xFFFF)) + k * 6;
            u32 a = *(const u32 *)it, len = *(const u16 *)(it + 4), lin = ((a >> 16) << 4) + (a & 0xFFFF);
            if (!a) break;
            /* (what lies in the VMs' own memory is each one's anyway) */
            if (len && lin + len <= top && lin + len <= ((u32)info->free_mcb << 4)) {
                trace("VMM: instance data of a resident program: %x, %d bytes\n", lin, len);
                add_range(lin, len);
            }
        }
        p = *(const u32 *)(s + 2);
    }
}

/* the instance data new VMs start with: Windows' start (after the
 * devices' initialisation, before KRNL386 runs) */
void vm_snapshot(void)
{
    u32 mcb = (u32)info->free_mcb << 4, top = (u32)info->mem_top << 4;
    /* the first free arena from there: the loader's own allocations (its
     * far heap) can follow its program block (MS-DOS 4.00 MCB: 'M' or 'Z',
     * the owner PSP at +1, 0 when free, the size in paragraphs at +3) */
    while (mcb && mcb < top && *(u8 *)mcb == 'M' && *(u16 *)(mcb + 1))
        mcb += ((u32)*(u16 *)(mcb + 3) + 1) << 4;
    if (mcb >= top || (*(u8 *)mcb != 'M' && *(u8 *)mcb != 'Z') || *(u16 *)(mcb + 1)) mcb = 0;
    info->free_mcb = (u16)(mcb >> 4);
    add_range(0, 0x500);
    startup_instances();
    if (info->sda_lin && info->sda_size) add_range(info->sda_lin, info->sda_size);
    /* the current directories (DOS's CDS): Windows' tasks change them
     * (KERNEL's INT 21h 3Bh as it switches tasks), and a box shared them:
     * Visual C++'s compiler pass in a box opened hello.c in C:\WINDOWS,
     * not in its PIF's directory */
    if (info->cds_lin && info->cds_size && info->cds_size <= 26 * 0x58
        && info->cds_lin + info->cds_size <= ((u32)info->free_mcb << 4))
        add_range(info->cds_lin, info->cds_size);
    /* the end of DOS's chain of system file tables: Windows 3.1's KRNL386
     * hooks one of its own there, in the System VM's private memory. A box
     * whose program ended went on along the chain into its own memory:
     * MS-DOS 4.00's $ABORT (INT 21h 4Ch), which looks at every file entry
     * there is, did not come back (COMT.EXE in a box, tests/vcdprobe.sh;
     * DOSBox's own DOS does not look) */
    if (info->sft_end_lin) add_range(info->sft_end_lin, 4);
    if (info->free_mcb && top > mcb + 0x2000) {
        /* the MCB's paragraph is instance data even when the arena
         * starts on a page (a page of its own then started there, zeros:
         * every new VM lost its free MCB) */
        priv_start = (mcb + 0x10 + 0xFFF) & ~0xFFFu;
        priv_end = top & ~0xFFFu;
        add_range(mcb, priv_start - mcb);
        if (top > priv_end) add_range(priv_end, top - priv_end);
        /* a new VM's private pages start as zeros, but the free arena
         * need not reach the top of memory: where DOS has UMBs the arena
         * ends a paragraph short, at the MCB that links them (owner 8,
         * "SC", reaching past A000h). Without it DOS (DOSBox-X's and
         * DOSBox's own) ran into zeros there, merged them into the arena
         * and stopped with "Corrupt MCB chain" at the first resize or UMB
         * link; under Windows 3.1 a box sees it as before Windows
         * (tests/mcbrun.sh) */
        tail_lin = mcb + 0x10 + ((u32)*(u16 *)(mcb + 3) << 4);
        if (tail_lin >= priv_start && tail_lin < priv_end) {
            tail_size = priv_end - tail_lin;
            tail_snap = kmalloc(tail_size);
            if (tail_snap) memcpy(tail_snap, (void *)tail_lin, tail_size);
            else tail_size = 0;
        }
    }
    inst_snap = kmalloc(inst_size);
    sysvm.inst = kmalloc(inst_size);
    if (!inst_snap || !sysvm.inst) panic("no memory for the instance data");
    inst_copy(inst_snap, 1);
    trace("VMM: instance data %d bytes in %d ranges, DOS VM memory %x-%x (MCB %x, %d bytes after its arena)\n",
          inst_size, n_irng, priv_start, priv_end, info->free_mcb, tail_size);
    trace("VMM: DOS's current directories at %x, %d bytes, %s\n", info->cds_lin, info->cds_size,
          info->cds_live ? "DOS's own (instance data)" : "not DOS's (each VM's kept by the VMM)");
}

/* ---- the VM list ---- */
struct vm *vm_of(u32 h)
{
    struct vm *v;
    for (v = vm_list; v; v = v->next)
        if (VMH(v) == h) return v;
    return NULL;
}

static u32 new_id(void)
{
    u32 id;
    struct vm *v;
    for (id = 2; id <= MAX_VM_ID; id++) {
        for (v = vm_list; v && v->id != id; v = v->next)
            ;
        if (!v) return id;
    }
    return 0;
}

/* a DOS VM, set up but not started (no control message yet) */
struct vm *vm_create(void)
{
    struct vm *v, **pp;
    u32 id = new_id(), *pt, *spt, a, p, *own = NULL;
    u8 *cb, *inst, *kst;
    struct client_regs *cl;

    if (!id || !priv_start) return NULL;
    if (vm_pool) {
        v = vm_pool;
        vm_pool = v->free_next;
        cb = (u8 *)v->cb; cl = v->client; inst = v->inst; kst = (u8 *)v->kstack_top - KSTACK_SIZE;
    } else {
        v = kmalloc(sizeof(*v));
        cb = kmalloc(VM_CB_SIZE);
        cl = kmalloc(sizeof(*cl));
        inst = kmalloc(inst_size);
        kst = kmalloc(KSTACK_SIZE);
        if (!v || !cb || !cl || !inst || !kst) {
            kfree(v); kfree(cb); kfree(cl); kfree(inst); kfree(kst);
            return NULL;
        }
    }
    memset(v, 0, sizeof(*v));
    memset(cb, 0, VM_CB_SIZE);
    memset(cl, 0, sizeof(*cl));
    v->cb = (struct vm_cb *)cb;
    v->client = cl;
    v->inst = inst;
    v->kstack_top = ((u32)kst + KSTACK_SIZE) & ~15u;
    v->kesp0 = v->kstack_top;
    v->id = id;
    /* the page table: the System VM's, with pages of its own for the
     * private range; short of memory, the VM is not made (its blocks
     * kept for the next, as a destroyed VM's) */
    p = page_alloc();
    pt = p ? (u32 *)phys_to_lin(p) : NULL;
    if (pt) {
        u32 run;
        spt = (u32 *)phys_to_lin(sysvm.ptab_phys);
        memcpy(pt, spt, 4096);
        /* physically contiguous when it can be, as Windows 3.1 gives a
         * DOS VM its memory (VDS, INT 4Bh 8103h in a box: three pages
         * locked without a buffer at consecutive physical addresses):
         * DMA to a box's buffer then needs no copy (VDMAD). Placed as
         * Windows 3.1 placed the first box's (VDS 8103h in it, tests/
         * vdmadprobe.sh: linear 20000h at physical 31D000h): D000h past a
         * 64 KB boundary for a 64 KB-aligned linear address, so that where
         * a box's buffer crosses a DMA page does not change with whatever
         * the VMM allocated before (it had, with the VMM's image size) */
        run = page_alloc_run_phase((priv_end - priv_start) >> 12, priv_start + 0xD000);
        own = kmalloc(((priv_end - priv_start) >> 12) * 4 + 4);
        for (a = priv_start; own && a < priv_end; a += 4096) {
            u32 pg = run ? run + (a - priv_start) : page_alloc();
            if (!pg) break;
            pt[a >> 12] = pg | 7;
            own[(a - priv_start) >> 12] = pg;
        }
        if (!own) {
            /* (the run back too: before, it was lost, some 600 KB each
             * time: an outside audit, M10) */
            if (run) for (a = priv_start; a < priv_end; a += 4096) page_free(run + (a - priv_start));
            a = priv_start;
        }
    }
    if (!pt || a < priv_end) {
        if (pt) {
            u32 b;
            for (b = priv_start; b < a; b += 4096) page_free(pt[b >> 12] & ~0xFFFu);
            page_free(p);
        }
        kfree(own);
        v->id = 0;
        v->cb = (struct vm_cb *)cb; v->client = cl; v->inst = inst;
        v->free_next = vm_pool;
        vm_pool = v;
        return NULL;
    }
    {
        static u32 gens;
        v->gen = ++gens;
    }
    v->ptab_phys = p;
    v->own = own;
    /* every V86 page assigned in its own array (memsvc.c, as 3.1's) */
    memset(v->assigned, 0xFF, 0x110 / 8);
    vmm_pdir_entry(HIGH_PDE(id), p | 7);
    v->cb->high_linear = HIGH_LIN(id);
    v->cb->client_pointer = (u32)cl;
    v->cb->vmid = id;
    v->cb->vm = v;
    memcpy(inst, inst_snap, inst_size);
    if (tail_size) memcpy((void *)(HIGH_LIN(id) + tail_lin), tail_snap, tail_size);
    v->prio_fg = 100;
    v->prio_bg = 50;
    v->exclusive = v->background = 0;
    /* the VM stub's registers: DS = SS = the first paragraph after the
     * free memory's MCB, where the stub's 4 KB will be */
    v->refstk_seg = info->free_mcb + 1;
    v->refstk_top = DOSVM_REFSTK_TOP;
    v->refsp = DOSVM_REFSTK_TOP;
    v->r.cs = info->ldr_cs;
    v->r.eip = info->bp_off + W386_BP_VMSTART;
    v->suspended = 1;                   /* until SHELL gives it the focus (Resume_VM) */
    v->r.ds = v->r.es = v->r.ss = v->refstk_seg;
    v->r.esp = DOSVM_STACK_TOP;
    v->r.eflags = EFL_VM | EFL_IOPL | EFL_IF | 2;
    for (pp = &vm_list; *pp; pp = &(*pp)->next)
        ;
    *pp = v;
    trace("VMM: VM %d created, handle %x\n", id, VMH(v));
    return v;
}

/* the program the VM stub EXECs: path (ASCIIZ), tail (a length byte, the
 * text, CR), the start-up directory ("C:\WINDOWS", or empty) */
int vm_set_program(struct vm *v, const char *path, const u8 *tail, const char *dir)
{
    u32 base = ((u32)v->refstk_seg << 4) + DOSVM_PARAMS, n;
    u8 b[0x220];
    memset(b, 0, sizeof(b));
    for (n = 0; path[n] && n < 0x7F; n++) b[n] = path[n];
    n = tail ? tail[0] : 0;
    if (n > 0x7E) n = 0x7E;
    b[0x80] = (u8)n;
    if (tail) memcpy(b + 0x81, tail + 1, n);
    b[0x81 + n] = 0x0D;
    /* the drive (0 = A:) and the directory */
    if (dir && dir[0] && dir[1] == ':') {
        b[0x100] = (u8)((dir[0] | 0x20) - 'a');
        for (n = 0; dir[n] && n < 0x7F; n++) b[0x101 + n] = dir[n];
    } else {
        b[0x100] = 2;                   /* C: (UNVERIFIED default) */
    }
    /* the EXEC parameter block: environment 0 (the parent's), the tail,
     * the two FCBs (blank) */
    *(u16 *)(b + 0x180) = 0;
    *(u16 *)(b + 0x182) = DOSVM_PARAMS + 0x80;
    *(u16 *)(b + 0x184) = v->refstk_seg;
    *(u16 *)(b + 0x186) = DOSVM_PARAMS + 0x200;
    *(u16 *)(b + 0x188) = v->refstk_seg;
    *(u16 *)(b + 0x18A) = DOSVM_PARAMS + 0x210;
    *(u16 *)(b + 0x18C) = v->refstk_seg;
    memset(b + 0x201, ' ', 11);
    memset(b + 0x211, ' ', 11);
    vm_poke(v, base, b, sizeof(b));
    vm_set_message(v, "", 0);
    return 1;
}

/* The conventional memory a DOS VM's program gets: the PIF's KB Desired
 * (SHELL function 3's block +1Ah). Windows 3.1 (tests/pifread.sh, WC1.COM's
 * PSP:2 under Microsoft's WIN386): the top of memory is the VM's free
 * memory's start plus that many KB (64 KB: 1C00h, 100 KB: 2500h, from
 * 0C00h), at most 640 KB's top; FFFFh (-1) all of it; 0 gave 4 KB. Here
 * the free arena after the stub's 8 KB is cut there: an MCB of the
 * system's (owner 8) at the limit holds the rest, so the arena's chain
 * stays as DOS made it. UNVERIFIED: 1-3 KB, and what KB Required does
 * (a VM that cannot get it: 3.1's message). */
int vm_set_memory(struct vm *v, u32 kb)
{
    u32 mcb = (u32)info->free_mcb << 4, start, end, lim, size;
    u8 m[16];
    if (kb == 0xFFFF || !info->free_mcb) return 0;
    if (kb < 4) kb = 4;
    if (*(u8 *)vm_lin(v, mcb) != 'M' && *(u8 *)vm_lin(v, mcb) != 'Z') return 0;
    size = *(u16 *)vm_lin(v, mcb + 3);
    start = (u32)info->free_mcb + 1;
    end = start + size;                 /* the paragraph after the free arena */
    /* the stub's block (its MCB is the free one's), then the program's:
     * the program sees as much as under 3.1 (tests/pifread.sh -W edmema:
     * top - PSP FB4h for 64 KB, as 3.1's 1C00h - 0C4Ch; the stub's
     * block ends a paragraph before DOSVM_BLOCK) */
    lim = start + DOSVM_BLOCK - 1 + kb * 64;
    if (lim + 1 >= end) return 0;
    memset(m, 0, sizeof(m));
    m[0] = *(u8 *)vm_lin(v, mcb);       /* the new MCB ends the chain if the old did */
    *(u16 *)(m + 1) = 8;
    *(u16 *)(m + 3) = (u16)(end - lim - 1);
    memcpy(m + 8, "SC", 2);
    vm_poke(v, lim << 4, m, 16);
    m[0] = 'M';
    vm_poke(v, mcb, m, 1);
    size = lim - start;
    vm_poke(v, mcb + 3, &size, 2);
    return 1;
}

/* a message the VM stub writes to standard output before the program */
void vm_set_message(struct vm *v, const char *msg, u32 n)
{
    u32 seg = (u32)v->refstk_seg << 4;
    u16 len;
    if (n > DOSVM_MSG_MAX) n = DOSVM_MSG_MAX;
    len = (u16)n;
    vm_poke(v, seg + DOSVM_MSG, msg, n);
    vm_poke(v, seg + DOSVM_MSGLEN, &len, 2);
}

void vm_destroy(struct vm *v)
{
    struct vm **pp;
    u32 a;
    if (v == &sysvm || v == cur_vm) return;
    for (pp = &vm_list; *pp && *pp != v; pp = &(*pp)->next)
        ;
    if (!*pp) return;
    *pp = v->next;
    dpmi_vm_destroy(v);                 /* (its host stack is in its page table) */
    /* its own pages: a page a device mapped over one of them since
     * (_MapIntoV86) is the device's, and stays */
    for (a = priv_start; a < priv_end; a += 4096)
        page_free(v->own[(a - priv_start) >> 12]);
    kfree(v->own);
    v->own = NULL;
    vmm_pdir_entry(HIGH_PDE(v->id), 0);
    page_free(v->ptab_phys);
    io_vm_gone(v);
    v86mm_vm_destroy(v);
    {   /* its events */
        struct vmev **ep, *e;
        for (ep = &events; (e = *ep) != NULL; )
            if (e->vm == v && e->fn == devev_run && ((struct devev *)e->arg)->global) {
                e->vm = &sysvm;         /* (not this VM's: whichever runs) */
                ep = &e->next;
            } else if (e->vm == v) {
                *ep = e->next;
                if (e->fn == devev_run) kfree(e->arg);  /* (a device's event: M9) */
                kfree(e);
            } else ep = &e->next;
        if (boost == v) boost = NULL;
    }
    crit_gone(v);
    fpu_vm_gone(v);
    vxd_nest_drop(v);
    if (vm_focus == v) vm_focus = &sysvm;
    if (cwd_owner == v) cwd_owner = NULL;
    trace("VMM: VM %d destroyed\n", v->id);
    v->id = 0;
    v->cb->vm = NULL;
    v->free_next = vm_pool;
    vm_pool = v;
}

/* ---- the scheduler ---- */

static int runnable(struct vm *v)
{
    return !v->suspended && !v->susp_count && !v->ended;
}

/* V86 INT 21h calls whose return frame is gone without the call having
 * returned through it: a program ended inside DOS, Ctrl+C at COMMAND.COM's
 * prompt (its handler starts the prompt again on a fresh stack). They no
 * longer count: the VM kept the processor for good otherwise (the
 * scheduler leaves a VM in DOS running). The frame is gone when the VM's
 * stack, the same segment, is above it */
static void dos_frames_check(struct cregs *r)
{
    struct vm *v = cur_vm;
    /* (in 32 bits: SP FFFAh and above wrapped to 0-5, and every SP was
     * above it: an outside audit, L5) */
    while (v->ndos && (r->eflags & EFL_VM) && (u16)r->ss == v->dos_ss[v->ndos - 1]
           && (u32)(u16)r->esp >= (u32)v->dos_sp[v->ndos - 1] + 6)
        v->ndos--;
}

static u32 slice_of(struct vm *v)
{
    u32 p = v == vm_focus ? v->prio_fg : v->prio_bg;
    u32 ms = info->min_slice ? info->min_slice : 20;
    /* priority / 50 ticks at MinTimeslice 20 ms, in proportion to it */
    p = p * ms / (50 * 20);
    return p ? p : 1;
}

/* Time-slice scheduling (the DDK's Time-Slice Scheduler Services; what
 * Windows 3.1 does observed with VXT.386, tests/vxd/vxt.asm, and VX13,
 * tests/vmpollrun.sh: ARCHITECTURE.md 12.12). A VM is scheduled when it
 * can run and has the execution focus or runs in the background (the
 * PIF's Background; the System VM always): Windows 3.1's
 * Get_Time_Slice_Info counted the System VM and Background DOS VMs, and
 * a DOS VM without Background got no time while Windows had the focus */
static int scheduled(struct vm *v)
{
    if (!runnable(v)) return 0;
    return v == vm_focus || v == &sysvm || v->background || v->closing || v->ended;
}

/* CB_VM_Status (the DDK's names; the values as Windows 3.1's control
 * blocks showed them to VXT.386: the System VM 7062h, F062h while it
 * idles, a Background DOS VM 4002h; Suspended and Not_Executeable
 * UNVERIFIED) */
#define VMSTAT_EXCLUSIVE    0x0001
#define VMSTAT_BACKGROUND   0x0002
#define VMSTAT_SUSPENDED    0x0008
#define VMSTAT_NOT_EXEC     0x0010
#define VMSTAT_PM_EXEC      0x0020
#define VMSTAT_PM_APP       0x0040
#define VMSTAT_HIGH_PRI_BACK 0x0200
#define VMSTAT_TS_SCHED     0x4000
#define VMSTAT_IDLE         0x8000
#define VMSTAT_SETTABLE     (VMSTAT_EXCLUSIVE | VMSTAT_BACKGROUND | VMSTAT_HIGH_PRI_BACK)

static void status_of(struct vm *v)
{
    u32 st = v->cb->status & ~(VMSTAT_EXCLUSIVE | VMSTAT_BACKGROUND | VMSTAT_SUSPENDED
                               | VMSTAT_NOT_EXEC | VMSTAT_PM_EXEC | VMSTAT_PM_APP
                               | VMSTAT_TS_SCHED | VMSTAT_IDLE);
    if (v->exclusive) st |= VMSTAT_EXCLUSIVE;
    if (v->background || v == &sysvm) st |= VMSTAT_BACKGROUND;
    if (v->suspended || v->susp_count) st |= VMSTAT_SUSPENDED;
    if (v->ended) st |= VMSTAT_NOT_EXEC;
    if (v->pm) {
        st |= VMSTAT_PM_APP;
        /* (v->r is what it was at the last switch; vxd_exec_mode) */
        if (!((v == cur_vm ? v->client->eflags : v->r.eflags) & EFL_VM)) st |= VMSTAT_PM_EXEC;
    }
    if (scheduled(v)) st |= VMSTAT_TS_SCHED;
    if (v->idle) st |= VMSTAT_IDLE;
    v->cb->status = st;
}

static void status_all(void)
{
    struct vm *v;
    for (v = vm_list; v; v = v->next) status_of(v);
}

/* ---- callbacks: Call_When_Task_Switched, Call_When_Idle,
 * Call_When_Not_Critical ---- */
struct vmcb { struct vmcb *next; u32 proc, ref; };
static struct vmcb *ts_cbs, *idle_cbs, *notcrit_cbs;

static void add_cb(struct vmcb **list, u32 proc, u32 ref, int at_end)
{
    struct vmcb *c = kmalloc(sizeof(*c)), **pp = list;
    if (!c) return;
    c->proc = proc;
    c->ref = ref;
    c->next = NULL;
    if (at_end) while (*pp) pp = &(*pp)->next;
    else c->next = *pp;
    *pp = c;
}

/* the System VM idles: when every other scheduled VM idles too, the idle
 * callbacks in the order installed until one clears carry (the DDK) */
static void system_idle(void)
{
    struct vm *v;
    struct vmcb *c;
    struct svcregs s;
    for (v = vm_list; v; v = v->next)
        if (v != &sysvm && scheduled(v) && !v->idle) return;
    for (c = idle_cbs; c; c = c->next) {
        memset(&s, 0, sizeof(s));
        s.ebx = VMH(&sysvm);
        s.ebp = (u32)sysvm.client;
        s.eflags = EFL_CF;
        vmm_call_proc(c->proc, &s);
        if (!(s.eflags & EFL_CF)) break;
    }
}

/* the current VM has nothing to do: HLT (an interrupt ends it: the next
 * timer tick at the latest), KERNEL's idle call (INT 2Fh 1689h) */
void vm_idle(void)
{
    struct vm *v = cur_vm;
    v->idle = 1;
    v->idle_until = vmm_system_time();
    resched = 1;
    if (v == &sysvm) system_idle();
}

/* KERNEL's idle call, INT 2Fh 1689h, from the System VM (each pass of
 * its idle loop, after an INT 28h). Windows 3.1 (VXT.386 under
 * tests/kidlerun.sh, ARCHITECTURE.md 12.15): with another VM that wants
 * to run, Release_Time_Slice through the service table (a device that
 * hooked it saw one for each 1689h), and the System VM ran again at its
 * next interrupt (18 times a second beside a busy DOS box, 1 per cent of
 * the time); with none, the Call_When_Idle callbacks, one round for each
 * 1689h, and back to KERNEL at once */
void vm_kernel_idle(void)
{
    struct vm *v;
    for (v = vm_list; v; v = v->next)
        if (v != &sysvm && scheduled(v) && !v->idle) {
            vxd_release_time_slice();
            return;
        }
    vm_idle();
}

/* the current VM releases its time slice (INT 2Fh 1680h,
 * Release_Time_Slice, VMPOLL's detection): it gets no more time until an
 * interrupt of its own or Wake_Up_VM wakes it. Windows 3.1 (VXT.386): a
 * Background DOS VM released so ran again only every ~7 s (IDLE_WAKE),
 * the timer's ticks did not wake it. The VM with the focus, the System VM
 * and a high-priority background VM: the next tick wakes them (the DDK:
 * the VM with the focus loses nothing; UNVERIFIED: its "-500 ms" for a
 * background VM, which 3.1's ~7 s does not show) */
void vm_release(void)
{
    struct vm *v = cur_vm;
    vm_idle();
    if (v != vm_focus && v != &sysvm && !(v->cb->status & VMSTAT_HIGH_PRI_BACK))
        v->idle_until += IDLE_WAKE;
}

/* an interrupt or event for v: it may run again. The VM running now keeps
 * the rest of its time slice unless it idles: a timer tick wakes every VM,
 * and switching at once took a busy DOS VM off inside its timer
 * interrupt's handler every tick; back, it always had the next tick's
 * interrupt pending, which kept its keyboard's (IRQ 1, lower priority)
 * waiting: in plain DOSBox, whose BIOS waits for a key in a loop without
 * HLT, keys typed in a full-screen MS-DOS Prompt came seconds late or not
 * at all. The timer's own requests (vm_tick_wakes) wake an idle VM only
 * once its release penalty is over */
static int tick_waking;

void vm_wake(struct vm *v)
{
    if (tick_waking && v->idle && (s32)(vmm_system_time() - v->idle_until) < 0) return;
    v->idle = 0;
    if (v != cur_vm && runnable(v) && (cur_vm->idle || !cur_vm->slice || !runnable(cur_vm)))
        resched = 1;
}

void vm_tick_wakes(int on)
{
    tick_waking = on;
}

void vm_tick(void)
{
    struct vm *v;
    u32 now = vmm_system_time();
    for (v = vm_list; v; v = v->next) {
        if (v->idle && (s32)(now - v->idle_until) >= 0) v->idle = 0;
        /* Close_VM's time-out: a VM still running is ended by force */
        if (v->closing && v->nuke_at && !v->ended && (s32)(now - v->nuke_at) >= 0) {
            v->nuke_at = 0;
            shell_vm_nuked(v);
            resched = 1;
        }
    }
    vdd_tick();
    vmm_sample();
    status_all();
    if (cur_vm->slice) cur_vm->slice--;
    if (!cur_vm->slice && vm_list->next) resched = 1;
}

void vm_set_focus(struct vm *v)
{
    vm_focus = v;
    resched = 1;
}

/* the next VM to run: a boosted VM (Adjust_Exec_Priority: the highest
 * execution priority above the current VM's, the DDK); else, after the
 * current one in the list, the first scheduled VM that is not idle; else
 * the current one if it can run; else the System VM */
static struct vm *pick(void)
{
    struct vm *v = cur_vm, *b = NULL;
    if (boost) {
        v = boost;
        boost = NULL;
        if (runnable(v) || v == &sysvm) return v;
        v = cur_vm;
    }
    for (v = vm_list; v; v = v->next)
        if (v != cur_vm && runnable(v) && v->exec_prio > cur_vm->exec_prio
            && (!b || v->exec_prio > b->exec_prio)) b = v;
    if (b) return b;
    if (cur_vm->exec_prio > 0 && runnable(cur_vm) && !cur_vm->idle) return cur_vm;
    v = cur_vm;
    /* SYSTEM.INI [386Enh] WinExclusive: while Windows has the focus no
     * other VM runs (Control Panel's "Exclusive in Foreground") */
    if (info->win_exclusive && vm_focus == &sysvm && runnable(&sysvm)) return &sysvm;
    /* a DOS VM whose PIF says Exclusive, full screen with the focus: the
     * others wait (UNVERIFIED in a window, where w16 does not apply it) */
    if (vm_focus != &sysvm && vm_focus->exclusive && runnable(vm_focus)) return vm_focus;
    do {
        v = v->next ? v->next : vm_list;
        if (scheduled(v) && !v->idle) return v;
    } while (v != cur_vm);
    if (runnable(cur_vm)) return cur_vm;
    for (v = vm_list; v; v = v->next)
        if (scheduled(v)) return v;
    return &sysvm;
}

/* ---- ending a DOS VM ---- */

/* A fault in a DOS VM's V86 code (a #GP): that VM ends, Windows goes on.
 * Windows 3.1 (VX12 G, VXSH.386): Suspend_VM, VM_Suspend, VM_Not_
 * Executeable with EDX 1, the devices' focus and the execution focus to
 * the System VM, SHELL's event 41Bh with wParam 4 to WINOA386, which
 * shows "This application has violated system integrity due to an invalid
 * general protection fault and will be terminated." and destroys the VM
 * (SHELL 4) */
void vm_crashed(struct cregs *r)
{
    struct vm *v = cur_vm;
    trace("VMM: VM %d: a fault at %x:%x: the VM ends\n", v->id, r->cs, r->eip);
    v->ended = 1;
    shell_vm_crashed(v);
    resched = 1;
}

/* Closing a DOS VM (Ctrl+Alt+Del's Enter): its programs end with INT 21h
 * 4CFFh, each in turn, until the VM stub's (Windows 3.1: AX=4CFFh in the
 * VM after Close_VM_Notify, VXSH.386); the stub then ends the VM as usual
 * (vm_exited) */
void vm_close(struct vm *v)
{
    v->closing = 1;
    v->idle = 0;
    if (v->suspended && !v->ended) { v->suspended = 0; vm_wake(v); }
}

/* at the end of each trap in a closing VM in V86 mode: a program other
 * than the VM stub's own is sent to the loader's vm_close */
static void close_step(struct cregs *r)
{
    struct vm *v = cur_vm;
    u16 psp;
    if (v->ended) return;
    if (!(r->eflags & EFL_VM)) {
        /* a DPMI client in protected mode, not inside a call to V86 code:
         * its INT 21h 4CFFh from there (dpmi.c), then on in V86 mode */
        if (v->pm && !exec_depth()) dpmi_close(r);
        return;
    }
    if (info->sda_lin) psp = *(u16 *)(info->sda_lin + 0x10);
    else {                                  /* (a DOS without 5D06h: INT 21h 51h, in the VM) */
        struct cregs t;
        memset(&t, 0, sizeof(t));
        t.eax = 0x5100;
        v86_int(&t, 0x21);
        psp = (u16)t.ebx;
    }
    if (psp == v->refstk_seg) return;               /* the stub's: it ends the VM */
    if ((u16)r->cs == info->ldr_cs && (u16)r->eip >= info->vmclose_off
        && (u16)r->eip < info->vmclose_off + 16) return;
    /* (inside DOS too, as Windows 3.1, whose AX=4CFFh came while
     * COMMAND.COM waited for a line: DOS's terminate drops the call it
     * was in) */
    if (psp == v->closing_psp) return;      /* sent there already: DOS has it now */
    trace("VMM: VM %d: program %x ended (closing)\n", v->id, psp);
    v->closing_psp = psp;
    r->cs = info->ldr_cs;
    r->eip = info->vmclose_off;
    r->eflags |= EFL_IF;
    v->ndos = 0;
    v->crit = 0;
}

/* ---- VM events: a device's procedure run in a given VM (the DDK's
 * Schedule_VM_Event, Call_Priority_VM_Event): at the end of one of its
 * traps, where it can run code in the VM (nested execution). In the
 * System VM only when its program has a protected mode, interrupts
 * on and no hardware interrupt's handler runs (in V86 mode too: the
 * callback runs on the host stack as an interrupt's handler would; where a callback into
 * Windows is safe; UNVERIFIED Windows 3.1's exact conditions) ---- */
void vm_event(struct vm *v, void (*fn)(struct vm *, void *), void *arg)
{
    struct vmev *e = kmalloc(sizeof(*e)), **pp;
    if (!e) return;
    e->vm = v;
    e->fn = fn;
    e->arg = arg;
    e->next = NULL;
    for (pp = &events; *pp; pp = &(*pp)->next)
        ;
    *pp = e;
    v->idle = 0;
    hb_ev_q++;
    if (v != cur_vm) { boost = v; resched = 1; }
}

/* the same, before all others (the devices' events: the newest first) */
static void vm_event_first(struct vm *v, void (*fn)(struct vm *, void *), void *arg)
{
    struct vmev **pp, *e, *old = events;
    vm_event(v, fn, arg);
    if (!old || events != old) return;  /* (it is the only one, or there was no memory) */
    for (pp = &events; (*pp)->next; pp = &(*pp)->next)
        ;
    e = *pp;
    if (e->arg != arg) return;
    *pp = NULL;
    e->next = events;
    events = e;
}

u32 vm_events_waiting(void)
{
    struct vmev *e;
    u32 n = 0;
    for (e = events; e; e = e->next) n++;
    return n;
}

int dpmi_in_handler(void);

/* ---- the devices' events (the DDK: Schedule_Global_Event 0Eh,
 * Schedule_VM_Event 0Fh, Call_Global_Event 10h, Call_VM_Event 11h,
 * Cancel_Global_Event 12h, Cancel_VM_Event 13h, Call_Priority_VM_Event
 * 14h, Cancel_Priority_VM_Event 15h): the procedure is called in the VM
 * (a global event: the current one) when it can take it, EBX the VM, EDX
 * the reference data, EBP its client registers; ESI back the handle.
 * Windows 3.1's VTDAPI.386 uses Call_Priority_VM_Event (MMSYSTEM's timer
 * events in 386 Enhanced mode: MCISEQ under w16's WIN386 stopped on it).
 * As Windows 3.1 has them (VXF, tests/vxfprobe.sh, ARCHITECTURE.md 12.43):
 * the Call_ ones run at once when they can (nobody is inside the VMM, the
 * VM is the current one, what the flags ask for holds; ESI is 0 then); of
 * those that wait the newest is first, global ones before a VM's; a VM's
 * wait neither for its interrupts nor for protected mode, unless they say
 * so; all have the processor's interrupts on. Call_Priority_VM_Event's
 * flags (ECX): 1 waits until the VM has interrupts on, 2 until nobody has
 * the critical section, 4 keeps the boost (EAX), 8 never at once, 10h only
 * EDI ms (then called with carry). (Before, all were queued and the flags
 * passed over: w16's VTDI, which asks for a VM's event again as long as its
 * interrupts are off, went round for good when a DOS box began.)
 * From an interrupt all wait for the trap's end here ---- */
#define CRIT_BOOST 0x100000             /* (the critical section, below) */
static int crit_held(void);
/* a device's procedure for an event; late: its time is over (carry); ints:
 * interrupts on */
static void devev_call(struct devev *d, struct vm *v, int late, int ints)
{
    struct svcregs s;
    memset(&s, 0, sizeof(s));
    s.ebx = VMH(v);
    s.edx = d->ref;
    s.ebp = (u32)v->client;
    if (late) s.eflags = EFL_CF;
    sti_target = d->proc;
    vmm_call_proc(ints ? (u32)vmm_sti_call : d->proc, &s);
}

static void devev_unboost(struct devev *d, struct vm *v)
{
    if (d->boost) { v->exec_prio -= d->boost; d->boost = 0; resched = 1; }
}

static void devev_run(struct vm *v, void *arg)
{
    struct devev *d = arg;
    struct cregs *r = vmm_trap_state(NULL);
    vmm_trap_state(r);
    if (!d->cancelled && r) {
        /* (the block's own state put back: the VM can be inside a device's
           call that waits, Resume_Exec, and goes on with it after that. It
           kept the waiting code's CS:IP, and the DOS program that had made
           the call was resumed there: IPCONFIG /renew in a box ended w16
           with "return breakpoint outside a nested call") */
        struct client_regs outer = *v->client;
        vxd_client(r, v->client);
        /* (no interrupt is simulated into r meanwhile: the procedure has
           interrupts on, and what it leaves in the client's registers goes
           over r then. The VM's timer interrupt, begun there and thrown
           away, stayed in service for good, and no key came any more) */
        vmm_trap_state(NULL);
        devev_call(d, v, 0, 1);
        vmm_trap_state(r);
        vxd_client_back(r, v->client);
        *v->client = outer;
        vxd_exec_mode();
    }
    if (d->flags & 4) d->boost = 0;
    devev_unboost(d, v);
    kfree(d);
}
/* may a priority event with these flags be called now? */
static int prio_ok(struct vm *v, u32 f, u32 eflags)
{
    if ((f & 1) && (!(eflags & EFL_IF) || v->ev_if0)) return 0;
    return !((f & 2) && (crit_held() || v->exec_prio >= CRIT_BOOST));
}

static int event_service(u32 svc, struct svcregs *s)
{
    struct devev *d;
    struct vm *v;
    switch (svc) {
    case 0x0E: case 0x10:               /* Schedule/Call_Global_Event: ESI, EDX */
    case 0x0F: case 0x11: case 0x14:    /* Schedule/Call_(Priority_)VM_Event: EBX too */
        v = (svc == 0x0E || svc == 0x10) ? cur_vm : vm_of(s->ebx);
        if (!v || !s->esi) { s->esi = 0; return 1; }
        if ((svc == 0x10 || svc == 0x11 || svc == 0x14) && v == cur_vm && !in_hwint && !r0_depth
            && !(svc == 0x14 && ((s->ecx & 8) || !prio_ok(v, s->ecx, v->client->eflags)))) {
            struct devev now;
            now.proc = s->esi;
            now.ref = s->edx;
            devev_call(&now, v, 0, (s->eflags & EFL_IF) != 0);
            s->esi = 0;
            return 1;
        }
        if ((d = kmalloc(sizeof(*d))) == NULL) { s->esi = 0; return 1; }
        d->proc = s->esi;
        d->ref = s->edx;
        d->cancelled = 0;
        d->global = svc == 0x0E || svc == 0x10;
        d->flags = svc == 0x14 ? s->ecx : 0;
        d->boost = svc == 0x14 ? (s32)s->eax : 0;
        v->exec_prio += d->boost;
        d->due = vmm_last_time() + s->edi;
        vm_event_first(v, devev_run, d);
        s->esi = (u32)d;
        return 1;
    case 0x12: case 0x13: case 0x15: {  /* Cancel_*: ESI the handle (0: nothing) */
        /* only an event still waiting (the DDK: never one whose callback
         * has run; before, such a handle's memory, freed then, was written
         * to), and ESI kept (the DDK: Uses Flags; an outside audit, M9) */
        struct vmev *e;
        for (e = events; e; e = e->next)
            if (e->fn == devev_run && e->arg == (void *)s->esi) {
                ((struct devev *)e->arg)->cancelled = 1;
                devev_unboost(e->arg, e->vm);
                break;
            }
        return 1;
    }
    }
    return 0;
}

static int events_ok(struct cregs *r)
{
    if (cur_vm != &sysvm) return 1;
    return sysvm.pm && (r->eflags & EFL_IF) && !dpmi_in_handler();
}

/* the next event that can run in the current VM, unlinked; NULL: none.
 * devs: only the devices' */
static struct vmev *next_event(struct cregs *r, int devs)
{
    struct vmev **pp, **vmev = NULL, *e;
    for (pp = &events; (e = *pp) != NULL; pp = &e->next) {
        struct devev *d = e->fn == devev_run ? e->arg : NULL;
        if (d && (d->global || d->cancelled)) { vmev = pp; break; }    /* (whatever VM is the current one) */
        if (vmev || e->vm != cur_vm) continue;
        if (d ? prio_ok(cur_vm, d->flags, r->eflags) : !devs && events_ok(r)) vmev = pp;
    }
    if (!vmev) return NULL;
    e = *vmev;
    *vmev = e->next;
    return e;
}

static void run_some_events(struct cregs *r, int devs)
{
    struct vmev *e;
    struct cregs *o;
    while ((e = next_event(r, devs)) != NULL) {
        o = vmm_trap_state(r);
        hb_ev_run++;
        e->fn(e->fn == devev_run && ((struct devev *)e->arg)->global ? cur_vm : e->vm, e->arg);
        vmm_trap_state(o);
        kfree(e);
    }
}

static void run_events(struct cregs *r)
{
    run_some_events(r, 0);
}

/* a device waits (Resume_Exec with nothing to call), or has left the
 * critical section: the devices' events that can run now, in the state its
 * client registers have */
void vm_resume_events(void)
{
    struct cregs r, *o;
    struct vmev *e;
    if (!events) return;
    memset(&r, 0, sizeof(r));
    o = vmm_trap_state(NULL);           /* (no interrupt simulated meanwhile) */
    for (;;) {
        struct devev *d;
        r.eflags = cur_vm->client->eflags;
        if ((e = next_event(&r, 1)) == NULL) break;
        d = e->arg;
        hb_ev_run++;
        if (!d->cancelled) devev_call(d, cur_vm, 0, 1);
        if (d->flags & 4) d->boost = 0;
        devev_unboost(d, e->vm);
        kfree(d);
        kfree(e);
    }
    vmm_trap_state(o);
}

/* priority events whose time (flag 10h, EDI ms) is over: called with carry */
void vm_events_late(u32 now)
{
    struct vmev **pp, *e;
    for (pp = &events; (e = *pp) != NULL; ) {
        struct devev *d = e->fn == devev_run ? e->arg : NULL;
        if (!d || !(d->flags & 0x10) || (s32)(now - d->due) < 0) { pp = &e->next; continue; }
        *pp = e->next;
        if (!d->cancelled) devev_call(d, e->vm, 1, 0);
        devev_unboost(d, e->vm);
        kfree(d);
        kfree(e);
        pp = &events;
    }
}

/* the switch's bookkeeping: execution times, the Call_When_Task_Switched
 * callbacks (EAX the old VM, EBX the new, the DDK) */
static void task_switch(struct vm *o, struct vm *n)
{
    struct vmcb *c;
    struct svcregs s;
    u32 now = vmm_system_time();
    o->exec_ms += now - o->run_since;
    n->run_since = now;
    status_of(o);
    status_of(n);
    for (c = ts_cbs; c; c = c->next) {
        memset(&s, 0, sizeof(s));
        s.eax = VMH(o);
        s.ebx = VMH(n);
        vmm_call_proc(c->proc, &s);
    }
}

static int hw_hold(struct vm *v);

void vm_end_trap(struct cregs *r)
{
    struct vm *n;
    struct cregs *o;
    int waits = cur_vm->dos_waits;      /* (this trap's alone: below) */
    cur_vm->dos_waits = 0;
    if (events) run_events(r);
    if (cur_vm->closing) close_step(r);
    if (!resched) return;
    if (cur_vm->ndos) dos_frames_check(r);
    /* (a VM in a DOS call that waits for a key: at DOS's INT 28h, its
     * idle interrupt, made as it polls, where DOS lets others in, the VM
     * can be switched out as if not in DOS. It kept the processor as long
     * as VMPOLL did not find it idle, and on a busy host, where the VM's
     * processor runs in slices, VMPOLL never did: the gaps between its
     * keyboard polls were the host's. A box waiting at its prompt then had
     * the processor for good, Windows stopped, the mouse's interrupt never
     * ended and the keyboard's bytes behind it never came: the user's
     * report, 2026-12-06, QEMU on a loaded desktop, a second Command
     * Prompt. At that trap alone: a flag kept until the call returned let
     * the VM go anywhere in DOS after it, and DOS's EXIT path then ended
     * WIN386 with "return breakpoint outside a nested call") */
    if (cur_vm->in13) i13_frame_check(r);
    /* (in a hardware interrupt's handler also when the VM is marked idle:
     * a tick simulated into the idle System VM left the mark, a key pressed
     * in that handler's first instructions switched to the DOS box, whose
     * own handler ran over the same stacks of DOS's (STACKS=), and the
     * System VM's tick never ended: IRQ 0 in service there for good, the
     * mouse's interrupt behind it, and the keyboard behind the mouse's
     * byte. A box died after a few keys typed: the user's report,
     * 2026-12-24, QEMU) */
    if (hw_hold(cur_vm) && runnable(cur_vm)) return;
    /* (nor in the BIOS's disk call, which may halt as it waits) */
    if (cur_vm->in13 > 0 && runnable(cur_vm)) return;
    if ((cur_vm->crit > 0 || cur_vm->indos > 0
         || (cur_vm->ndos > 0 && !waits))
        && runnable(cur_vm) && !cur_vm->idle) return;
    resched = 0;
    n = pick();
    if (n == cur_vm) {
        if (!cur_vm->slice) cur_vm->slice = slice_of(cur_vm);
        return;
    }
    n->slice = slice_of(n);
    cur_vm->r = *r;
    task_switch(cur_vm, n);
    vmm_switch(n);
    /* back in this VM: what VPICD has for it now, and its events */
    o = vmm_trap_state(r);
    if (vpicd) vpicd->resume();
    vmm_trap_state(o);
    if (events) run_events(r);
}

/* a new VM's first instruction is the VMSTART breakpoint: its
 * VM_Critical_Init and VM_Init (the DDK: sent in the new VM, before it
 * runs; Windows 3.1 sent them after VM_Resume), then the VM stub */
void vm_start(struct cregs *r)
{
    struct cregs *o;
    trace("VMM: VM %d starts\n", cur_vm->id);
    o = vmm_trap_state(r);
    vxd_send(VM_CRITICAL_INIT, cur_vm, 0, 0, 0);
    vxd_send(VM_INIT, cur_vm, 0, 0, 0);
    shell_vm_init(cur_vm);
    vdd_vm_init(cur_vm);
    vmm_trap_state(o);
    r->cs = info->ldr_cs;
    r->eip = info->vmstub_off;
}

/* INT 2Ah from V86 code: DOS's critical sections (MS-DOS: AH=80h begin,
 * 81h end, 82h end them all) */
void vm_int2a(struct cregs *r)
{
    switch ((r->eax >> 8) & 0xFF) {
    case 0x80: cur_vm->crit++; break;
    case 0x81: if (cur_vm->crit) cur_vm->crit--; break;
    case 0x82: cur_vm->crit = 0; break;
    }
}

/* A VM inside a DOS call keeps the processor until the call returns or
 * the VM idles (DOS waiting for a key calls INT 28h, the BIOS halts): no
 * other VM enters DOS halfway through its call. MS-DOS keeps the state of
 * a call in its swappable data area (instance data here) and marks what
 * must not be interrupted with INT 2Ah 80h/81h; DOSBox's built-in DOS
 * keeps it in the emulator (its transfer buffer for INT 21h 40h, its
 * console's state), and a DOS VM's write to the screen came out with the
 * bytes of a file Windows read meanwhile (rows of garbage at the top of
 * the MS-DOS Prompt, about 1 run in 3). Windows 3.1 on the same DOS did not
 * show it (UNVERIFIED how it avoids it: its time slices are longer; the
 * DDK's critical section, Begin_Critical_Section, is the same idea). The
 * calls that do not return are left out: EXEC (4Bh: the child runs inside
 * it), terminate (00h, 31h, 4Ch) */
int vm_dos_call(u32 ax)
{
    u32 ah = (ax >> 8) & 0xFF;
    return ah != 0x00 && ah != 0x31 && ah != 0x4B && ah != 0x4C;
}

/* Each VM's current drive and directory. DOS keeps them in its current
 * directory structure, which is instance data (vm_snapshot); but DOSBox's
 * own DOS keeps them in the emulator, where every VM shares them, and the
 * System VM's KERNEL changes them as it switches tasks (and loads font
 * files): a box's program then found its files gone (the user's report,
 * 2026-11-26: Visual C++'s CL HELLO.C in C:\ in a box, "Cannot open source
 * file: 'hello.c'"; Windows 3.1's boxes share them too on DOSBox, CWDPRB,
 * but its System VM did not change them during the compile). So before a
 * VM's INT 21h, when another VM made the last one, the VMM asks DOS for
 * the drive and directory (that VM's, however it set them: DOSBox's shell
 * changes them without INT 21h) and gives DOS the calling VM's back; the
 * same before a V86 INT 16h, which DOSBox's shell makes before it runs a
 * command typed (its DIR and CD make no INT 21h). Only on a DOS that does
 * not answer from its CDS (the loader tests it: info->cds_live), not
 * inside a call the VMM makes or a DOS critical section. */

void vm_dos_cwd(void)
{
    struct vm *v = cur_vm;
    struct cregs t;
    /* the last 128 bytes of the loader's transfer buffer: a DOS VM's own
     * holds the VM stub's start-up message until it is written, and the
     * stub's first INT 21h comes here (the MS-DOS Prompt's box showed the
     * directory's name over its banner); no other VM's DOS call comes
     * meanwhile (a VM's DOS calls, these too, are not left midway) */
    u32 seg = info->xbuf_seg + ((info->xbuf_size - 128) >> 4), i;
    char *b = (char *)(seg << 4);
    /* (a DOS that answers from its CDS: instance data does it, and the
     * query below would see the calling VM's own) */
    if (info->cds_live || cwd_owner == v) return;
    /* (another VM waiting inside DOS, a box's prompt reading the keyboard,
     * is no reason to wait: DOSBox's DOS does these four at once) */
    if (v->indos || v->crit) return;
    /* not before a DOS VM's stub has a PSP of its own: until then the
     * current one is the loader's, which the System VM shares, and DOS
     * saves the caller's stack there at each call (the stub keeps that
     * once, after its first call: with these calls before it, Exit
     * Windows after a box hung, boot-test win386plain) */
    if (v != &sysvm && info->sda_lin && *(u16 *)(info->sda_lin + 0x10) < v->refstk_seg) return;
    if (cwd_owner) {
        memset(&t, 0, sizeof(t));
        t.eax = 0x1900;
        v86_int(&t, 0x21);
        cwd_owner->cwd[0] = (char)('A' + (t.eax & 0xFF));
        cwd_owner->cwd[1] = ':';
        cwd_owner->cwd[2] = '\\';
        memset(&t, 0, sizeof(t));
        t.eax = 0x4700;
        t.ds = seg;
        v86_int(&t, 0x21);
        if (t.eflags & EFL_CF) cwd_owner->cwd[3] = 0;
        else {
            for (i = 0; i < 63 && b[i]; i++) cwd_owner->cwd[3 + i] = b[i];
            cwd_owner->cwd[3 + i] = 0;
        }
    }
    if (vm_trace) trace("{cwd %d '%s' > %d '%s'}", cwd_owner ? cwd_owner->id : 0, cwd_owner ? cwd_owner->cwd : "",
                        v->id, v->cwd);
    cwd_owner = v;
    if (!v->cwd[0]) return;             /* (not known yet: as DOS has it) */
    memset(&t, 0, sizeof(t));
    t.eax = 0x0E00;
    t.edx = (u8)(v->cwd[0] - 'A');
    v86_int(&t, 0x21);
    for (i = 0; i < 67 && v->cwd[2 + i]; i++) b[i] = v->cwd[2 + i];
    b[i] = 0;
    memset(&t, 0, sizeof(t));
    t.eax = 0x3B00;
    t.ds = seg;
    v86_int(&t, 0x21);
}

/* INT 21h from V86 code: on to DOS with a second frame above the
 * caller's, whose IRET reaches the INT21RET breakpoint */
void vm_int21(struct cregs *r)
{
    u16 fl = (u16)r->eflags;
    vm_dos_cwd();
    if (!vm_dos_call(r->eax)) { v86_reflect(r, 0x21); return; }
    v86_reflect(r, 0x21);
    v86_push16(r, fl);
    v86_push16(r, (u16)info->ldr_cs);
    v86_push16(r, (u16)(info->bp_off + W386_BP_INT21RET));
    dos_frames_check(r);
    cur_vm->idle = 0;                   /* (as in v86_int) */
    if (cur_vm->ndos < 8) {
        cur_vm->dos_ss[cur_vm->ndos] = (u16)r->ss;
        cur_vm->dos_sp[cur_vm->ndos] = (u16)r->esp;
        cur_vm->ndos++;
    }
}

/* DOS has returned: the flags it returned, the caller's CS:IP */
void vm_int21_ret(struct cregs *r)
{
    r->eip = v86_pop16(r);
    r->cs = v86_pop16(r);
    v86_pop16(r);
    if (cur_vm->ndos > 0) cur_vm->ndos--;
}

/* the VM stub's VMEXIT breakpoint: the VM's program has ended (AX its
 * exit code, carry: the EXEC failed with DOS's error AX). The VM runs no
 * more; SHELL ends it as Windows 3.1's does (shell.c) */
void vm_exited(struct cregs *r)
{
    cur_vm->exit_code = AX(r) | ((r->eflags & EFL_CF) ? 0x10000u : 0);
    cur_vm->ended = 1;
    trace("VMM: VM %d's program ended, code %x%s\n", cur_vm->id, AX(r),
          (r->eflags & EFL_CF) ? " (EXEC failed)" : "");
    shell_vm_ended(cur_vm);
    resched = 1;
}

/* ---- the critical section (Begin_Critical_Section and the rest, the
 * DDK): one owner, a claim count; the owner gets a priority boost while
 * it holds it (CRIT_BOOST, w16's value: above any device boost w16's
 * devices give), and another VM that claims it waits for the owner ---- */
static struct vm *crit_owner;
static u32 crit_count;

static int crit_held(void)
{
    return crit_owner != NULL;
}

static void crit_claim(u32 n)
{
    /* the owner runs until it releases (the claiming VM is taken up
     * here again when it is switched to) */
    while (crit_owner && crit_owner != cur_vm && runnable(crit_owner)) {
        struct vm *o = crit_owner;
        task_switch(cur_vm, o);
        vmm_switch(o);
    }
    if (!crit_owner || !runnable(crit_owner)) {
        if (crit_owner && crit_owner != cur_vm) crit_owner->exec_prio -= CRIT_BOOST;
        if (crit_owner != cur_vm) cur_vm->exec_prio += CRIT_BOOST;
        crit_owner = cur_vm;
        crit_count = 0;
    }
    crit_count += n;
}

static void crit_free(void);

static void crit_release(u32 n)
{
    if (crit_owner != cur_vm || !n) return;
    if (n < crit_count) { crit_count -= n; return; }
    cur_vm->exec_prio -= CRIT_BOOST;
    crit_free();
}

/* a VM that is destroyed holding the critical section gives it up: its
 * control block is used again for the next VM, which would have held it
 * without ever claiming it, and every claim waited on that VM for good
 * (an outside audit, H7) */
static void crit_gone(struct vm *v)
{
    if (crit_owner == v) crit_free();
}

/* no owner now; the most recent Call_When_Not_Critical callback runs */
static void crit_free(void)
{
    struct vmcb *c;
    struct svcregs s;
    crit_count = 0;
    crit_owner = NULL;
    resched = 1;
    /* the most recent Call_When_Not_Critical callback, removed as called */
    if ((c = notcrit_cbs) != NULL) {
        notcrit_cbs = c->next;
        memset(&s, 0, sizeof(s));
        s.ebx = VMH(cur_vm);
        s.edx = c->ref;
        s.ebp = (u32)cur_vm->client;
        vmm_call_proc(c->proc, &s);
        kfree(c);
    }
}

/* The BIOS's disk calls, INT 13h from V86 code: the VM keeps the
 * processor until the call returns, as inside a DOS call.
 * A DOS VM's EXEC is no DOS call the scheduler holds on to (the child
 * runs inside it), and a box's DOS reads COMMAND.COM inside its EXEC:
 * the box was switched out halfway through a BIOS read and Windows read
 * the same disk meanwhile; on QEMU (its PC's IDE disk, a loaded host) the
 * read came back wrong ("General failure reading drive C"), or the box
 * ran the garbage it had read with interrupts off, and everything stopped
 * with its icon half drawn (the user's report, 2026-12-06: Program
 * Manager's Command Prompt, now and then). Windows 3.1's BLOCKDEV enters
 * the critical section for each INT 13h to the BIOS (the DDK, FastDisk);
 * here the VM is only not switched out, which also keeps every other
 * VM's disk call apart from it: the System VM's come inside DOS calls,
 * which it keeps the processor for already. (A claim of the critical
 * section waits by switching VMs at once, which a pager's or a device's
 * DOS call, nested in a trap, must not do: a run ended "return
 * breakpoint outside a nested call".) The call returns through the
 * INT13RET breakpoint; one whose frame is gone no longer counts
 * (i13_frame_check) */
void vm_int13(struct cregs *r)
{
    u16 fl = (u16)r->eflags;
    v86_reflect(r, 0x13);
    v86_push16(r, fl);
    v86_push16(r, (u16)info->ldr_cs);
    v86_push16(r, (u16)(info->bp_off + W386_BP_INT13RET));
    if (!cur_vm->in13++) {
        cur_vm->i13_ss = (u16)r->ss;
        cur_vm->i13_sp = (u16)r->esp;
    }
}

/* the BIOS has returned: its flags kept, the caller's CS:IP */
void vm_int13_ret(struct cregs *r)
{
    r->eip = v86_pop16(r);
    r->cs = v86_pop16(r);
    v86_pop16(r);
    if (cur_vm->in13 > 0) cur_vm->in13--;
}

/* A hardware interrupt simulated into a VM: the VM keeps the processor
 * until its handler is done (IRET), as with Windows 3.1, whose VPICD
 * gives a VM Time_Critical_Boost while it simulates one (the DDK,
 * Adjust_Exec_Priority; Get_Crit_Status_No_Block: "such as during a
 * hardware interrupt simulation"). The handlers of every VM run through
 * code in memory all VMs share: MS-DOS's STACKS= switches each hardware
 * interrupt to a stack of its pool, in DOS's memory, and back by its own
 * record of where it is in the pool. Before, a VM switched out halfway
 * through one handler while the other ran through its own came back to
 * the other VM's stack: Enter on Program Manager's Command Prompt (its
 * release came in the new box's first instructions) ended WIN386 with
 * "return breakpoint outside a nested call" and everything stopped with
 * the box's icon empty (the user's report, 2026-12-06, QEMU). A handler
 * that has not returned after HW_HOLD_MS (one that waits for a key, or
 * never returns) no longer holds the others up (UNVERIFIED: how long
 * Windows 3.1 keeps the boost then) */
#define HW_HOLD_MS 500

int vm_hw_begin(void)
{
    cur_vm->idle = 0;                   /* (it has something to do) */
    if (!cur_vm->hw_depth++) cur_vm->hw_since = vmm_system_time();
    return cur_vm->hw_depth - 1;
}

/* a handler run to its return (protected mode): the depth before it
 * (also when DOS ended a program inside and the calls were dropped) */
void vm_hw_end(int was)
{
    cur_vm->hw_depth = was;
}

/* a V86 handler: it ends at the IRQIRET breakpoint (vm_hw_v86_end);
 * iret: VPICD wants to hear of it (a bit per level) */
void vm_hw_v86(int iret)
{
    u32 bit = 1u << (cur_vm->hw_depth & 31);
    if (iret) cur_vm->hw_iret |= bit;
    else cur_vm->hw_iret &= ~bit;
    (void)vm_hw_begin();
}

int vm_hw_v86_end(void)
{
    if (cur_vm->hw_depth <= 0) return 1;    /* (not counted: VPICD's own) */
    cur_vm->hw_depth--;
    return (cur_vm->hw_iret >> (cur_vm->hw_depth & 31)) & 1;
}

static int hw_hold(struct vm *v)
{
    return v->hw_depth > 0 && vmm_system_time() - v->hw_since < HW_HOLD_MS;
}

/* the outermost INT 13h's frame gone without its return (the VM's
 * stack, the same segment, above it): it no longer counts */
static void i13_frame_check(struct cregs *r)
{
    struct vm *v = cur_vm;
    if ((r->eflags & EFL_VM) && (u16)r->ss == v->i13_ss && (u32)(u16)r->esp >= (u32)v->i13_sp + 6)
        v->in13 = 0;
}

/* INT 2Fh AX=1681h/1682h from a VM: Begin/End Critical Section (the DDK:
 * no other VM runs until it ends it, but for hardware interrupts) */
void vm_crit(int begin)
{
    if (begin) crit_claim(1);
    else crit_release(1);
}

/* Get_Time_Slice_Priority's share: the VM's priority (the foreground one
 * with the focus) of the sum of the scheduled VMs' (Windows 3.1, VXT.386:
 * the System VM with the focus 50, each of two Background DOS VMs 25, at
 * 100/50 each) */
static u32 cpu_percent(struct vm *v)
{
    struct vm *w;
    u32 sum = 0;
    if (!scheduled(v)) return 0;
    if (vm_focus->exclusive && vm_focus != &sysvm) return v == vm_focus ? 100 : 0;
    for (w = vm_list; w; w = w->next)
        if (scheduled(w)) sum += w == vm_focus ? w->prio_fg : w->prio_bg;
    return sum ? (v == vm_focus ? v->prio_fg : v->prio_bg) * 100 / sum : 0;
}

/* ---- the VMM's VM services (the DDK's descriptions) ---- */
int vm_service(u32 svc, struct svcregs *s)
{
    struct vm *v;
    if (event_service(svc, s)) return 1;
    switch (svc) {
    case 0x0001:                        /* Get_Cur_VM_Handle */
        s->ebx = VMH(cur_vm);
        return 1;
    case 0x0002:                        /* Test_Cur_VM_Handle: ZF */
        if (s->ebx == VMH(cur_vm)) s->eflags |= EFL_ZF; else s->eflags &= ~EFL_ZF;
        return 1;
    case 0x0003:                        /* Get_Sys_VM_Handle */
        s->ebx = VMH(&sysvm);
        return 1;
    case 0x0004:                        /* Test_Sys_VM_Handle */
        if (s->ebx == VMH(&sysvm)) s->eflags |= EFL_ZF; else s->eflags &= ~EFL_ZF;
        return 1;
    case 0x0005:                        /* Validate_VM_Handle: carry if not */
        if (!vm_of(s->ebx)) s->eflags |= EFL_CF;
        return 1;
    case 0x002F:                        /* Crash_Cur_VM: the current VM ends (SHELL's
                                         * "violated system integrity"); the
                                         * System VM's end is Windows' */
        if (cur_vm == &sysvm) panic("Crash_Cur_VM in the System VM (called from %x)", *(u32 *)(s + 1));
        trace("VMM: VM %d: Crash_Cur_VM (called from %x)\n", cur_vm->id, *(u32 *)(s + 1));
        cur_vm->ended = 1;
        shell_vm_crashed(cur_vm);
        resched = 1;
        return 1;
    case 0x002B:                        /* Suspend_VM */
        /* the DDK: a count; VM_Suspend to the devices when the VM was
         * not suspended already; not the System VM (SHELL's own
         * suspending of full-screen VMs is separate: shell.c) */
        if ((v = vm_of(s->ebx)) == NULL || v == &sysvm) { s->eflags |= EFL_CF; return 1; }
        if (!v->susp_count++ && !v->suspended) vxd_send(VM_SUSPEND, v, 0, 0, 0);
        if (v == cur_vm) resched = 1;
        return 1;
    case 0x002C:                        /* Resume_VM */
    case 0x002D:                        /* No_Fail_Resume_VM */
        /* the count down; at 0 VM_Resume, which a device may refuse
         * (Resume_VM then fails, the count 1) */
        if ((v = vm_of(s->ebx)) == NULL || !v->susp_count) { s->eflags |= EFL_CF; return 1; }
        if (--v->susp_count) return 1;
        if (!v->suspended && vxd_send(VM_RESUME, v, 0, 0, 0) && svc == 0x002C) {
            v->susp_count = 1;
            s->eflags |= EFL_CF;
            return 1;
        }
        vm_wake(v);
        return 1;
    case 0x002E:                        /* Nuke_VM: EBX */
        /* the DDK: ends a VM that has not ended; the System VM's would
         * end Windows (not done here: traced, UNVERIFIED how) */
        if ((v = vm_of(s->ebx)) == NULL) return 1;
        if (v == &sysvm) { trace("VMM: Nuke_VM of the System VM (from %x): ignored\n", *(u32 *)(s + 1)); return 1; }
        shell_vm_nuked(v);
        resched = 1;
        return 1;
    case 0x00EC:                        /* Close_VM: EAX the time-out (ms), EBX, ECX flags */
        /* the DDK: Close_VM_Notify to the devices, the VM ends; after
         * EAX ms it is ended by force (Nuke_VM). UNVERIFIED: the System
         * VM's, and CVF_Continue_Exec (the caller always goes on here) */
        if ((v = vm_of(s->ebx)) == NULL || v == &sysvm) return 1;
        if (v->ended || v->closing) return 1;
        v->nuke_at = s->eax ? vmm_system_time() + s->eax : 0;
        if (!v->nuke_at && s->eax) v->nuke_at = 1;
        shell_vm_closing(v);
        return 1;
    case 0x0030:                        /* Get_Execution_Focus */
        s->ebx = VMH(vm_focus);
        return 1;
    case 0x0031:                        /* Set_Execution_Focus */
        if ((v = vm_of(s->ebx)) == NULL) { s->eflags |= EFL_CF; return 1; }
        vm_set_focus(v);
        return 1;
    case 0x0038:                        /* Release_Time_Slice */
        vm_release();
        return 1;
    case 0x0039:                        /* Wake_Up_VM */
        if ((v = vm_of(s->ebx)) != NULL) vm_wake(v);
        return 1;
    case 0x001E:                        /* Adjust_Exec_Priority: EAX the boost, EBX the VM */
        if ((v = vm_of(s->ebx)) == NULL) return 1;
        v->exec_prio += (s32)s->eax;
        if (((s32)s->eax < 0 && v == cur_vm) || ((s32)s->eax > 0 && v != cur_vm && v->exec_prio > cur_vm->exec_prio))
            resched = 1;
        return 1;
    case 0x001F:                        /* Begin_Critical_Section: ECX flags */
        crit_claim(1);
        return 1;
    case 0x0022:                        /* Claim_Critical_Section: EAX claims, ECX flags */
        if (s->eax) crit_claim(s->eax);
        return 1;
    case 0x0020:                        /* End_Critical_Section */
        crit_release(1);
        if (!crit_owner) vm_resume_events();
        return 1;
    case 0x0023:                        /* Release_Critical_Section: ECX claims */
        if (s->ecx) crit_release(s->ecx);
        return 1;
    case 0x0021:                        /* End_Crit_And_Suspend: carry if it could not suspend */
        crit_release(crit_owner == cur_vm ? crit_count : 0);
        if (cur_vm == &sysvm) { s->eflags |= EFL_CF; return 1; }
        if (!cur_vm->susp_count++ && !cur_vm->suspended) vxd_send(VM_SUSPEND, cur_vm, 0, 0, 0);
        resched = 1;
        return 1;
    case 0x0024:                        /* Call_When_Not_Critical: ESI, EDX ref */
        add_cb(&notcrit_cbs, s->esi, s->edx, 0);
        return 1;
    case 0x0029:                        /* Get_Crit_Section_Status */
    case 0x00F1:                        /* Get_Crit_Status_No_Block */
        s->ecx = crit_owner ? crit_count : 0;
        s->ebx = VMH(crit_owner ? crit_owner : cur_vm);
        if (cur_vm->exec_prio >= CRIT_BOOST) s->eflags |= EFL_CF;
        return 1;
    case 0x002A:                        /* Call_When_Task_Switched: ESI */
        add_cb(&ts_cbs, s->esi, 0, 1);
        return 1;
    case 0x0032:                        /* Get_Time_Slice_Priority: EBX the VM */
        if ((v = vm_of(s->ebx)) == NULL) { s->eflags |= EFL_CF; return 1; }
        status_all();
        s->eax = v->cb->status & VMSTAT_SETTABLE;
        s->ecx = v->prio_fg & 0xFFFF;
        s->edx = v->prio_bg & 0xFFFF;
        s->esi = cpu_percent(v);
        return 1;
    case 0x0033:                        /* Set_Time_Slice_Priority: EAX flags, EBX, ECX, EDX */
        if ((v = vm_of(s->ebx)) == NULL || !s->ecx || !s->edx || s->ecx > 10000 || s->edx > 10000) {
            s->eflags |= EFL_CF;
            return 1;
        }
        v->prio_fg = s->ecx;
        v->prio_bg = s->edx;
        v->exclusive = (s->eax & VMSTAT_EXCLUSIVE) != 0;
        if (v != &sysvm) v->background = (s->eax & VMSTAT_BACKGROUND) != 0;
        v->cb->status = (v->cb->status & ~VMSTAT_HIGH_PRI_BACK) | (s->eax & VMSTAT_HIGH_PRI_BACK);
        status_of(v);
        resched = 1;
        return 1;
    case 0x0034:                        /* Get_Time_Slice_Granularity: EAX ms */
        s->eax = info->min_slice ? info->min_slice : 20;
        return 1;
    case 0x0035:                        /* Set_Time_Slice_Granularity: EAX ms */
        if (s->eax) info->min_slice = (u16)(s->eax > 10000 ? 10000 : s->eax);
        return 1;
    case 0x0036: {                      /* Get_Time_Slice_Info: EAX scheduled, EBX current, ECX idle */
        u32 n = 0, i = 0;
        for (v = vm_list; v; v = v->next)
            if (scheduled(v)) { n++; if (v->idle) i++; }
        s->eax = n;
        s->ebx = VMH(cur_vm);
        s->ecx = i;
        return 1;
    }
    case 0x0037:                        /* Adjust_Execution_Time: EAX ms (signed), EBX */
        /* (a slice of ticks here: the milliseconds in whole ticks, at
         * least the tick it is in) */
        if ((v = vm_of(s->ebx)) == NULL || !scheduled(v)) return 1;
        /* (gathered: a tick more for every 55 ms asked for; before, each
         * call gave one, and VCD's 2 ms per interrupt a whole one) */
        if ((s32)s->eax > 0) {
            v->more_ms += s->eax;
            v->slice += v->more_ms / 55;
            v->more_ms %= 55;
        }
        else if (v->slice > (u32)(-(s32)s->eax) / 55 + 1) v->slice -= (u32)(-(s32)s->eax) / 55;
        else v->slice = 1;
        return 1;
    case 0x003A:                        /* Call_When_Idle: ESI */
        add_cb(&idle_cbs, s->esi, 0, 1);
        return 1;
    case 0x003F:                        /* Get_System_Time */
        s->eax = vmm_system_time();
        return 1;
    case 0x0040:                        /* Get_VM_Exec_Time: the current VM's */
        s->eax = cur_vm->exec_ms + (vmm_system_time() - cur_vm->run_since);
        return 1;
    case 0x00CF:                        /* Get_Last_Updated_System_Time */
        s->eax = vmm_last_time();
        return 1;
    case 0x003B:                        /* Get_Next_VM_Handle: the list is circular */
        v = vm_of(s->ebx);
        v = v && v->next ? v->next : vm_list;
        s->ebx = VMH(v);
        return 1;
    case 0x005C: {                      /* _GetVMPgCount(VM, flags): C, EAX all, EDX outside the first MB */
        /* the DDK: the pages allocated to the VM, and those not mapped in
         * its first MB (0, 0 for a bad handle). A DOS VM: its private
         * pages of the first MB, its XMS, EMS and HMA (v86mmgr.c). The
         * System VM: the extended memory in use less the DOS VMs', and
         * the first MB, which it has as it is (UNVERIFIED what Windows
         * 3.1 counts there) */
        u32 *args = (u32 *)(s + 1) + 1, own, out, used;
        struct vm *w;
        v = vm_of(args[0]);
        s->eax = s->edx = 0;
        if (!v) return 1;
        if (v != &sysvm) {
            out = v86mm_pages(v);
            s->eax = (priv_end - priv_start) / 4096 + out;
            s->edx = out;
            return 1;
        }
        used = info->xms_size / 4096 > pages_free() ? info->xms_size / 4096 - pages_free() : 0;
        for (w = vm_list; w; w = w->next)
            if (w != &sysvm) {
                own = (priv_end - priv_start) / 4096 + v86mm_pages(w);
                used = used > own ? used - own : 0;
            }
        s->eax = 256 + used;
        s->edx = used;
        return 1;
    }
    case 0x00A7: {                      /* _Allocate_Device_CB_Area(size, flags): C, EAX the offset */
        u32 *args = (u32 *)(s + 1) + 1, n = (args[0] + 3) & ~3u;
        if (args[0] > VM_CB_SIZE || n > VM_CB_SIZE - cb_next) {
            trace("VMM: _Allocate_Device_CB_Area %x bytes: %x of %x used\n", args[0], cb_next, VM_CB_SIZE);
            s->eax = 0;
            return 1;
        }
        s->eax = cb_next;
        cb_next += n;
        return 1;
    }
    }
    return 0;
}
