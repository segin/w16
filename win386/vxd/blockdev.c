/**
 * @file blockdev.c
 * @brief w16's BLOCKDEV, the block device virtual device (device 0010h,
 *        3.10, init order 40000000h, 7 services), a module of WIN386.EXE's
 *        W3 table (ARCHITECTURE.md 12.25).
 *
 * BLOCKDEV is the meeting point of FastDisk drivers (virtual devices that
 * drive a disk controller themselves and register a Block Device
 * Descriptor, BDD) and their clients (PageFile, the INT 13h translation
 * device INT13, disk caches): a client finds a BDD (Find_Int13_Drive,
 * Get_Device_List) and sends it chains of command blocks (Send_Command);
 * the FastDisk reports each one done (Command_Complete) and BLOCKDEV calls
 * the block's completion procedure. A FastDisk that asks for serial
 * commands (BDF_Serial_Cmd) gets them one at a time from BLOCKDEV's queue,
 * high-priority blocks first, each priority's blocks in elevator order
 * (the lowest starting sector at or above the last one sent, else from
 * sector 0 again).
 *
 * Around the disk: an INT 13h FastDisk takes its drive over from the
 * BIOS. BLOCKDEV hooks the BIOS's INT 13h below DOS (INT 2Fh AH=13h, both
 * of DOS's disk handlers made a V86 callback of its own) once such a
 * drive is registered and Device_Init has come (or a VM's first INT 13h);
 * the callback gives each call to INT13 (Int13_Translate_VM_Int), which
 * answers it or lets it go on to the BIOS's handler. Each V86 INT 13h runs
 * with the timer's trapping off to its return (Call_When_VM_Returns), the
 * VM kept on the processor by the VMM (vm_int13; 3.1's BLOCKDEV takes the
 * critical section instead, which w16's VMM cannot from this trap). IRQ 14 is virtualized for a FastDisk with an
 * interrupt procedure; with [386Enh] VirtualHDIRQ (default on for a PC/AT
 * model byte FCh without Micro Channel) an interrupt no FastDisk claims
 * is ended at once and the BIOS's "disk interrupt came" flag (40:8Eh) set
 * instead, and INT 15h AH=90h/91h (device busy / interrupt complete) are
 * answered without the BIOS's waiting loop. [386Enh] HardDiskDMABuffer
 * (KB; default 64 on a Micro Channel or BIOS-DMA machine without
 * SMARTDrive's double-buffering) reserves VDMAD buffer space.
 *
 * The real-mode initialisation (the loader's bd_rm_probe) gives
 * Sys_Critical_Init in EDX: bit 0 SMARTDrive 3+ double-buffers, bit 1 DOS
 * has INT 2Fh AH=13h.
 *
 * Observed under Windows 3.1's WIN386 (VXK.386, tests/vxd/vxk.asm;
 * tests/vxkprobe.sh): Get_Version EAX 030Ah, ECX 0; the list starts empty
 * without a FastDisk; Register_Device puts the BDD at the head (BDD_Next
 * the old head) and zeroes 30h bytes from 34h, the rest untouched, without
 * looking for it in the list; an INT 13h drive the BIOS lacks (85h) is
 * refused; it takes BDDs at Sys_Critical_Init, Device_Init and
 * Init_Complete (w16 refuses one from Sys_VM_Init on: the service is init
 * code). Synchronous_Command goes to BDD_Sync_Cmd_Proc with the caller's
 * registers; Send_Command to a non-serial BDD calls BDD_Command_Proc at
 * once with the chain as it is; cancels and completions inside
 * Send_Command; returns with interrupts on.
 * The rest (the queue's order and partitions, the cancel statuses, the
 * private layout of BDD_Reserved_BlockDev, the INT 13h, IRQ 14 and INT 15h
 * handling, the profile settings, the real-mode probes) follows a
 * clean-room behavioural specification of Windows 3.1's BLOCKDEV. Its
 * VPICD call after virtualizing IRQ 14 is service 12h, which the DDK
 * names VPICD_Auto_Mask_At_Inst_Swap (Set_Auto_Masking is 0Ah).
 * Sources: the Windows 3.1 DDK's Virtual Device Adaptation Guide (FastDisk
 * Device, the BlockDev services, BlockDev_Device_Descriptor,
 * BlockDev_Command_Block, the INT13 services, the VMM and VPICD services
 * used); the BIOS data area (40:75h, 40:8Eh), INT 15h AH=90h/91h/C0h.
 */
#include "w16vxd.h"

/** @name The services BLOCKDEV calls (blockdevddb.asm) */
/** @{ */
void __cdecl vxd_call_proc(vu32 proc, struct vregs *r);
void __cdecl vmm_hook_v86_int(struct vregs *r);
void __cdecl vmm_get_machine_info(struct vregs *r);
void __cdecl vmm_get_profile_decimal_int(struct vregs *r);
void __cdecl vmm_get_profile_boolean(struct vregs *r);
void __cdecl vmm_get_debug_options(struct vregs *r);
void __cdecl vmm_allocate_v86_call_back(struct vregs *r);
void __cdecl vmm_fatal_memory_error(struct vregs *r);
void __cdecl vmm_begin_reentrant(struct vregs *r);
void __cdecl vmm_end_reentrant(struct vregs *r);
void __cdecl vmm_call_when_vm_returns(struct vregs *r);
void __cdecl vmm_save_client_state(struct vregs *r);
void __cdecl vmm_restore_client_state(struct vregs *r);
void __cdecl vmm_begin_nest_v86_exec(struct vregs *r);
void __cdecl vmm_exec_int(struct vregs *r);
void __cdecl vmm_end_nest_exec(struct vregs *r);
void __cdecl vmm_get_cur_vm(struct vregs *r);
void __cdecl vmm_call_global_event(struct vregs *r);
void __cdecl vmm_get_crit_status_no_block(struct vregs *r);
void __cdecl vmm_wake_up_vm(struct vregs *r);
void __cdecl vmm_enable_vm_ints(struct vregs *r);
vu32 __cdecl vmm_alloc_global_v86(vu32 size, vu32 flags);     /* _Allocate_Global_V86_Data_Area */
void __cdecl vpicd_virtualize_irq(struct vregs *r);
void __cdecl vpicd_set_int_request(struct vregs *r);
void __cdecl vpicd_clear_int_request(struct vregs *r);
void __cdecl vpicd_phys_eoi(struct vregs *r);
void __cdecl vpicd_svc12(struct vregs *r);
void __cdecl vdmad_reserve_buffer_space(struct vregs *r);
void __cdecl vtd_disable_trapping(struct vregs *r);
void __cdecl vtd_enable_trapping(struct vregs *r);
void __cdecl int13_svc0(struct vregs *r);   /* Int13_Get_Version */
void __cdecl int13_svc1(struct vregs *r);   /* Int13_Device_Registered */
void __cdecl int13_svc2(struct vregs *r);   /* Int13_Translate_VM_Int */
void __cdecl int13_svc3(struct vregs *r);   /* Int13_Hooking_BIOS_Int */
void __cdecl int13_svc4(struct vregs *r);   /* Int13_Unhooking_BIOS_Int */
/** @} */

/** @name BLOCKDEV's own entry points (blockdevddb.asm) */
/** @{ */
extern char bd_v86_int13[], bd_v86_int15[], bd_i13_return[], bd_i13_callback[];
extern char bd_hw_int[], bd_eoi[], bd_post_hdirq[];
#pragma aux bd_v86_int13 "*"
#pragma aux bd_v86_int15 "*"
#pragma aux bd_i13_return "*"
#pragma aux bd_i13_callback "*"
#pragma aux bd_hw_int "*"
#pragma aux bd_eoi "*"
#pragma aux bd_post_hdirq "*"
/** @} */

#pragma pack(1)
/** The DDK's BlockDev_Device_Descriptor, with BLOCKDEV's private part. */
struct bdd {
    vu32 next;
    vu8 maj, min, type, int13;
    vu32 flags;
    vu32 name;
    vu32 max_sector_lo, max_sector_hi;
    vu32 sector_size, heads, cylinders, spt;
    vu32 sync_proc, cmd_proc, hw_int_proc;
    /* BDD_Reserved_BlockDev, 30h bytes */
    vu32 queue_head;                    /* 34h the pending blocks */
    vu32 queue_tail;                    /* 38h (when queue_head) */
    vu32 res3c[2];                      /* 3Ch */
    vu32 current;                       /* 44h the block the FastDisk has */
    vu32 last_lo, last_hi;              /* 48h the last block's sector */
    vu32 res50[5];                      /* 50h */
};
/** The DDK's BlockDev_Command_Block. */
struct bcb {
    vu32 next;
    vu16 command, status;
    vu32 flags, cplt_proc;
    vu32 sector_lo, sector_hi;
    vu32 count, buffer;
    vu32 r_client, r_blockdev, r_fastdisk;
};
#pragma pack()

#define BDF_INT13       0x01
#define BDF_SERIAL      0x10
#define BDCF_HIGH       0x01
#define BDC_CANCEL      3
#define BDS_SUCCESS     0x00
#define BDS_CANCELED    0x11
#define BDS_IN_PROGRESS 0x12
#define BDS_INVALID_PTR 0x13
#define BD_SC_ERR_INVALID_CMD 1         /* UNVERIFIED value */
#define PRIV_SIZE       0x30
#define POWER_EVENT     0x1A
#define PWR_SUSPENDREQUEST 1

/** @name int13_flags */
/** @{ */
#define NEED_HOOK       0x01            /**< an INT 13h FastDisk wants the BIOS hooked */
#define HOOKED          0x02            /**< the BIOS's INT 13h is hooked (INT 2Fh AH=13h) */
#define EXITING         0x04            /**< System_Exit has come */
#define READY           0x08            /**< hooking may be done */
#define PRE_INIT        0x10            /**< Device_Init has not come */
/** @} */

static vu32 device_list;
static vu32 irq14_handle;
static vu32 orig_int15_vec;
static vu8 virtual_hd_irq;
static vu32 v86_int13_cb;
static vu32 orig_int13_dsdx, orig_int13_esbx;
static volatile vu32 int13_flags = PRE_INIT;
static vu32 rm_init_flags;
static vu8 irq14_virtualized;
static vu32 init_done;                  /* past the init messages: Register refused */

static void cli(void);
static void sti(void);
#pragma aux cli = "cli" modify exact [];
#pragma aux sti = "sti" modify exact [];

/**
 * @brief Zeroes memory.
 * @param p where
 * @param n how many bytes
 */
static void vclear(void *p, vu32 n)
{
    vu8 *b = (vu8 *)p;
    while (n--) *b++ = 0;
}

/** @brief A fresh register set (all 0). */
#define REGS(r) vclear(&(r), sizeof (r))

/**
 * @brief 64-bit "a >= b" on two halves.
 */
static int ge64(vu32 alo, vu32 ahi, vu32 blo, vu32 bhi)
{
    return ahi > bhi || (ahi == bhi && alo >= blo);
}

/**
 * @brief 64-bit "a - b < best" (a >= b), best updated when so.
 */
static int less_delta(vu32 alo, vu32 ahi, vu32 blo, vu32 bhi, vu32 *dlo, vu32 *dhi)
{
    vu32 lo = alo - blo, hi = ahi - bhi - (alo < blo);
    if (hi < *dhi || (hi == *dhi && lo < *dlo)) {
        *dlo = lo;
        *dhi = hi;
        return 1;
    }
    return 0;
}

/**
 * @brief Calls a procedure with EDI the BDD and ESI the block, interrupts
 *        off.
 * @param proc the procedure
 * @param b    the BDD
 * @param k    the block
 */
static void call_bd(vu32 proc, struct bdd *b, struct bcb *k)
{
    struct vregs r;
    REGS(r);
    r.edi = (vu32)b;
    r.esi = (vu32)k;
    vxd_call_proc(proc, &r);
}

/* ---- the queue ---- */

/**
 * @brief Unlinks a block from a serial BDD's queue.
 * @param b    the BDD
 * @param k    the block
 * @param prev the block before it, or 0 when it is the head
 */
static void unlink(struct bdd *b, struct bcb *k, struct bcb *prev)
{
    if (!prev)
        b->queue_head = k->next;
    else
        prev->next = k->next;
    if (b->queue_tail == (vu32)k && b->queue_head)
        b->queue_tail = (vu32)prev;
}

/**
 * @brief Sends a serial BDD its next block, if it has none in progress
 *        (Dispatch_Next_Cmd): in the leading priority partition (the
 *        high-priority blocks, prepended, come first), the lowest sector at
 *        or above the last one sent; none: from sector 0 again.
 *        Called with interrupts off; returns with them on.
 * @param b the BDD
 */
static void dispatch_next(struct bdd *b)
{
    struct bcb *cur, *prev, *best, *bprev;
    vu32 dlo, dhi;
    int pass;
    if (b->current || !b->queue_head) {
        sti();
        return;
    }
    best = bprev = 0;
    for (pass = 0; pass < 2 && !best; pass++) {
        if (pass)
            b->last_lo = b->last_hi = 0;
        dlo = dhi = 0xFFFFFFFFu;
        for (prev = 0, cur = (struct bcb *)b->queue_head; cur; prev = cur, cur = (struct bcb *)cur->next) {
            struct bcb *nx = (struct bcb *)cur->next;
            if (ge64(cur->sector_lo, cur->sector_hi, b->last_lo, b->last_hi) &&
                less_delta(cur->sector_lo, cur->sector_hi, b->last_lo, b->last_hi, &dlo, &dhi)) {
                best = cur;
                bprev = prev;
            }
            if (!nx || ((cur->flags ^ nx->flags) & BDCF_HIGH))
                break;
        }
    }
    if (!best) {
        sti();
        return;
    }
    unlink(b, best, bprev);
    b->current = (vu32)best;
    b->last_lo = best->sector_lo;
    b->last_hi = best->sector_hi;
    call_bd(b->cmd_proc, b, best);
    sti();
}

/**
 * @brief A block done (BlockDev_Command_Complete): its completion
 *        procedure (EDI the BDD, ESI the block, interrupts off), then for a
 *        serial BDD's block in progress the next one.
 * @param b the BDD
 * @param k the block
 */
static void command_complete(struct bdd *b, struct bcb *k)
{
    struct vregs r;
    vu32 old;
    REGS(r);
    vmm_begin_reentrant(&r);
    old = r.ecx;
    REGS(r);
    r.ecx = old + 1;
    vmm_end_reentrant(&r);
    cli();
    if (k->cplt_proc)
        call_bd(k->cplt_proc, b, k);
    if ((vu32)k == b->current && (b->flags & BDF_SERIAL)) {
        cli();
        b->current = 0;
        dispatch_next(b);
    }
    REGS(r);
    r.ecx = old;
    vmm_end_reentrant(&r);
    sti();
}

/**
 * @brief A cancel block (BDC_Cancel, BD_CB_Buffer_Ptr the block to cancel).
 * @param b   the BDD
 * @param cmd the cancel block
 */
static void cancel(struct bdd *b, struct bcb *cmd)
{
    struct bcb *t = (struct bcb *)cmd->buffer, *cur, *prev;
    if ((vu32)t == b->current) {
        cmd->status = BDS_IN_PROGRESS;
        command_complete(b, cmd);
        return;
    }
    for (prev = 0, cur = (struct bcb *)b->queue_head; cur; prev = cur, cur = (struct bcb *)cur->next)
        if (cur == t) {
            unlink(b, t, prev);
            t->status = BDS_CANCELED;
            command_complete(b, t);
            cmd->status = BDS_SUCCESS;
            command_complete(b, cmd);
            return;
        }
    cmd->status = BDS_INVALID_PTR;
    command_complete(b, cmd);
}

/**
 * @brief BlockDev_Send_Command: EDI the BDD, ESI a chain of blocks.
 * @param r the registers
 */
static void send(struct vregs *r)
{
    struct bdd *b = (struct bdd *)r->edi;
    struct bcb *k = (struct bcb *)r->esi, *nx;
    cli();
    if (!b) {
        sti();
        return;
    }
    if (!(b->flags & BDF_SERIAL)) {
        /* the chain as it is, the caller's registers */
        struct vregs c = *r;
        c.eflags &= ~VF_IF;
        vxd_call_proc(b->cmd_proc, &c);
        sti();
        return;
    }
    while (k) {
        nx = (struct bcb *)k->next;
        if (k->command == BDC_CANCEL)
            cancel(b, k);
        else if (!b->queue_head) {
            b->queue_head = b->queue_tail = (vu32)k;
            k->next = 0;
        } else if (k->flags & BDCF_HIGH) {
            k->next = b->queue_head;
            b->queue_head = (vu32)k;
        } else {
            ((struct bcb *)b->queue_tail)->next = (vu32)k;
            b->queue_tail = (vu32)k;
            k->next = 0;
        }
        sti();
        k = nx;
        cli();
    }
    dispatch_next(b);
}

/* ---- INT 13h: the BIOS hooked below DOS ---- */

/**
 * @brief DOS's INT 2Fh AH=13h in the current VM, nested: DS:DX and ES:BX
 *        in, the ones DOS had back.
 * @param dsdx the handler DOS is to call (in), its old one (out)
 * @param esbx the BIOS handler DOS is to keep (in), its old one (out)
 */
static void dos_int13_swap(vu32 *dsdx, vu32 *esbx)
{
    static struct client_regs saved;
    struct client_regs *c;
    struct vregs r;
    REGS(r);
    r.edi = (vu32)&saved;
    vmm_save_client_state(&r);
    REGS(r);
    vmm_get_cur_vm(&r);
    c = (struct client_regs *)CB_CLIENT(r.ebx);
    REGS(r);
    vmm_begin_nest_v86_exec(&r);
    c->eax = (c->eax & 0xFFFF00FFu) | 0x1300;
    c->ds = (vu16)(*dsdx >> 16);
    c->edx = (c->edx & 0xFFFF0000u) | (*dsdx & 0xFFFF);
    c->es = (vu16)(*esbx >> 16);
    c->ebx = (c->ebx & 0xFFFF0000u) | (*esbx & 0xFFFF);
    REGS(r);
    r.eax = 0x2F;
    vmm_exec_int(&r);
    *dsdx = ((vu32)c->ds << 16) | (c->edx & 0xFFFF);
    *esbx = ((vu32)c->es << 16) | (c->ebx & 0xFFFF);
    REGS(r);
    vmm_end_nest_exec(&r);
    REGS(r);
    r.esi = (vu32)&saved;
    vmm_restore_client_state(&r);
}

/**
 * @brief Hooks the BIOS's INT 13h under DOS, when it may be done
 *        (Hook_BIOS_Int13); else asks for it to be done when it may.
 */
static void hook_bios_int13(void)
{
    struct vregs r;
    vu32 dsdx, esbx;
    int13_flags |= NEED_HOOK;
    if (!(int13_flags & READY))
        return;
    cli();
    int13_flags &= ~NEED_HOOK;
    if (int13_flags & HOOKED) {
        sti();
        return;
    }
    int13_flags |= HOOKED;
    sti();
    dsdx = esbx = v86_int13_cb;
    dos_int13_swap(&dsdx, &esbx);
    orig_int13_dsdx = dsdx;
    orig_int13_esbx = esbx;
    /* DOS's own disk handler in front of the BIOS (its segments differ):
       DOS keeps calling it, the callback stands for the BIOS */
    if ((dsdx >> 16) != (esbx >> 16)) {
        dsdx = orig_int13_dsdx;
        esbx = v86_int13_cb;
        dos_int13_swap(&dsdx, &esbx);
    }
    REGS(r);
    r.eax = orig_int13_dsdx;
    r.ecx = orig_int13_esbx;
    int13_svc3(&r);
}

/**
 * @brief Gives DOS its disk handlers back (Unhook_BIOS_Int13).
 */
static void unhook_bios_int13(void)
{
    struct vregs r;
    vu32 dsdx, esbx;
    cli();
    if (!(int13_flags & HOOKED)) {
        sti();
        return;
    }
    int13_flags &= ~HOOKED;
    sti();
    REGS(r);
    int13_svc4(&r);
    dsdx = orig_int13_dsdx;
    esbx = orig_int13_esbx;
    dos_int13_swap(&dsdx, &esbx);
    int13_flags |= NEED_HOOK;
}

/**
 * @brief A VM's INT 13h (Hook_V86_Int_Chain): the BIOS hooked if a
 *        FastDisk waits for it, the critical section entered and the
 *        timer's trapping off until the call returns; then on (carry).
 * @param r the registers (EBX the VM, EBP its client registers)
 */
void __cdecl blockdev_v86_int13(struct vregs *r)
{
    struct vregs s;
    vu32 vm = r->ebx;
    if (int13_flags & NEED_HOOK) {
        int13_flags |= READY;
        hook_bios_int13();
    }
    /* (3.1's BLOCKDEV enters the critical section here, Block_Svc_Ints |
       Block_Enable_Ints, to the call's return; w16's VMM keeps a VM that
       is in an INT 13h from being switched out itself, vm_int13, and a
       claim of the critical section from inside this trap may switch VMs
       at once, which w16 must not do: DOS boxes stopped, the boot tests
       sse and qemubox) */
    REGS(s);
    s.ebx = vm;
    vtd_disable_trapping(&s);
    REGS(s);
    s.esi = (vu32)bd_i13_return;
    vmm_call_when_vm_returns(&s);
    r->eflags |= VF_CF;
}

/**
 * @brief The V86 INT 13h has returned (Call_When_VM_Returns): unhooked
 *        again if it came before Device_Init or after System_Exit, the
 *        timer trapped again (the critical section: vm_int13's, w16's
 *        VMM).
 * @param r the registers (EBX the VM)
 */
void __cdecl blockdev_i13_return(struct vregs *r)
{
    struct vregs s;
    if (int13_flags & (EXITING | PRE_INIT))
        unhook_bios_int13();
    REGS(s);
    s.ebx = r->ebx;
    vtd_enable_trapping(&s);
}

/**
 * @brief DOS called "the BIOS's" INT 13h, the V86 callback: INT13 answers
 *        it (and returns to DOS), or it goes on at the BIOS's handler.
 * @param r the registers (EBX the VM, EBP its client registers)
 */
void __cdecl blockdev_i13_callback(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    struct vregs t = *r;
    t.eflags |= VF_CF;
    int13_svc2(&t);
    if (!(t.eflags & VF_CF))
        return;
    c->cs = (vu16)(orig_int13_esbx >> 16);
    c->eip = orig_int13_esbx & 0xFFFF;
}

/* ---- IRQ 14 and INT 15h ---- */

/**
 * @brief Virtualizes IRQ 14 once (Virtualize_IRQ14).
 * @return 1 when done (or done before)
 */
static int virtualize_irq14(void)
{
    static struct vid d;
    struct vregs r;
    if (irq14_virtualized)
        return 1;
    vclear(&d, sizeof d);
    d.irq = 0x0E;
    d.hw_int_proc = (vu32)bd_hw_int;
    d.eoi_proc = (vu32)bd_eoi;
    d.iret_time_out = 500;
    REGS(r);
    r.edi = (vu32)&d;
    r.eflags = VF_CF;
    vpicd_virtualize_irq(&r);
    if (r.eflags & VF_CF)
        return 0;
    irq14_handle = r.eax;
    irq14_virtualized = 0xFF;
    return 1;
}

/**
 * @brief IRQ 14 came (VID_Hw_Int_Proc: EAX the IRQ's handle): the first
 *        FastDisk that claims it (carry clear) has it; else it is ended
 *        and noted in the BIOS's data (VirtualHDIRQ), or goes to the VM.
 * @param r the registers
 */
void __cdecl blockdev_hw_int(struct vregs *r)
{
    struct bdd *b;
    struct vregs s;
    vu32 n = 0;
    for (b = (struct bdd *)device_list; b && n < 4096; b = (struct bdd *)b->next, n++)
        if (b->hw_int_proc) {
            s = *r;
            s.edi = (vu32)b;
            s.eflags |= VF_CF;
            vxd_call_proc(b->hw_int_proc, &s);
            if (!(s.eflags & VF_CF))
                return;
        }
    if (virtual_hd_irq) {
        REGS(s);
        s.eax = r->eax;
        vpicd_phys_eoi(&s);
        REGS(s);
        s.esi = (vu32)bd_post_hdirq;
        vmm_call_global_event(&s);
        return;
    }
    REGS(s);
    vmm_get_crit_status_no_block(&s);
    s.eax = r->eax;
    vpicd_set_int_request(&s);
}

/**
 * @brief The BIOS's disk interrupt flag set; the VM woken if idle
 *        (Post_HDIRQ_Event).
 * @param r unused
 */
void __cdecl blockdev_post_hdirq(struct vregs *r)
{
    struct vregs s;
    (void)r;
    *(volatile vu8 *)0x48E = 0xFF;
    REGS(s);
    vmm_get_crit_status_no_block(&s);
    if (s.ebx && (*(volatile vu8 *)(s.ebx + 1) & 0x80))
        vmm_wake_up_vm(&s);
}

/**
 * @brief The VM ended IRQ 14 (VID_EOI_Proc): its request cleared, the
 *        controller's ended.
 * @param r the registers (EAX the handle, EBX the VM)
 */
void __cdecl blockdev_eoi(struct vregs *r)
{
    struct vregs s = *r;
    vpicd_clear_int_request(&s);
    s = *r;
    vpicd_phys_eoi(&s);
}

/**
 * @brief A VM's INT 15h with VirtualHDIRQ: AH=90h (device busy) and 91h
 *        (interrupt complete) answered, the rest on (carry).
 * @param r the registers (EBP the client registers)
 */
void __cdecl blockdev_v86_int15(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    struct vregs s;
    vu32 ah = (c->eax >> 8) & 0xFF;
    if (ah == 0x90) {
        c->eflags &= ~VF_CF;
        REGS(s);
        s.ebx = r->ebx;
        s.ebp = r->ebp;
        vmm_enable_vm_ints(&s);
        c->eax &= 0xFFFF00FFu;
        r->eflags &= ~VF_CF;
        return;
    }
    if (ah == 0x91) {
        c->eax &= 0xFFFF00FFu;
        r->eflags &= ~VF_CF;
        return;
    }
    r->eflags |= VF_CF;
}

/** INT 15h in real mode (the IVT, any VM): AH=90h: AH 0, CLC, STI,
 *  RETF 2; AH=91h: AH 0, IRET; else on to the old vector (at 17h). */
static const vu8 int15_stub[27] = {
    0x80, 0xFC, 0x90,                   /* 00 cmp ah, 90h */
    0x74, 0x0A,                         /* 03 je 0Fh */
    0x80, 0xFC, 0x91,                   /* 05 cmp ah, 91h */
    0x74, 0x02,                         /* 08 je 0Ch */
    0xEB, 0x0A,                         /* 0A jmp 16h */
    0x32, 0xE4, 0xCF,                   /* 0C xor ah, ah; iret */
    0x32, 0xE4, 0xF8, 0xFB, 0xCA, 0x02, 0x00,   /* 0F xor ah, ah; clc; sti; retf 2 */
    0xEA, 0, 0, 0, 0                    /* 16 jmp far (the old vector) */
};

/* ---- registration ---- */

/**
 * @brief Unlinks a BDD from the list (a registration that failed).
 * @param b the BDD
 */
static void list_remove(struct bdd *b)
{
    vu32 *at = &device_list;
    vu32 n = 0;
    while (*at && n++ < 4096) {
        if (*at == (vu32)b) {
            *at = b->next;
            return;
        }
        at = &((struct bdd *)*at)->next;
    }
}

/**
 * @brief BlockDev_Register_Device: EDI the BDD.
 * @param b the BDD
 * @return 1 when registered
 */
static int register_device(struct bdd *b)
{
    struct vregs r;
    if (!b || init_done)
        return 0;
    b->next = device_list;
    device_list = (vu32)b;
    vclear(&b->queue_head, PRIV_SIZE);
    if (b->hw_int_proc) {
        if (!virtualize_irq14()) {
            list_remove(b);
            return 0;
        }
        REGS(r);
        r.eax = irq14_handle;
        vpicd_svc12(&r);
    }
    if (b->flags & BDF_INT13) {
        REGS(r);
        int13_svc0(&r);
        if (!r.eax) {
            list_remove(b);
            return 0;
        }
        REGS(r);
        r.edi = (vu32)b;
        r.eflags = VF_CF;
        int13_svc1(&r);
        if (r.eflags & VF_CF) {
            list_remove(b);
            return 0;
        }
        hook_bios_int13();
    }
    return 1;
}

/**
 * @brief BlockDev_Find_Int13_Drive: the first INT 13h FastDisk of a drive.
 * @param d the drive
 * @return its BDD, or 0
 */
static struct bdd *find_int13(vu32 d)
{
    struct bdd *b;
    vu32 n = 0;
    for (b = (struct bdd *)device_list; b && n < 4096; b = (struct bdd *)b->next, n++)
        if ((b->flags & BDF_INT13) && b->int13 == d)
            return b;
    return 0;
}

/**
 * @brief The services (the DDB's service table).
 * @param r the registers; r->arg the service
 */
void __cdecl blockdev_service(struct vregs *r)
{
    struct bdd *b;
    switch (r->arg) {
    case 0x00:                          /* BlockDev_Get_Version */
        r->eax = 0x030A;
        r->ecx = 0;
        r->eflags &= ~VF_CF;
        return;
    case 0x01:                          /* BlockDev_Register_Device: EDI */
        if (register_device((struct bdd *)r->edi)) r->eflags &= ~VF_CF;
        else r->eflags |= VF_CF;
        return;
    case 0x02:                          /* BlockDev_Find_Int13_Drive: AL */
        b = find_int13(r->eax & 0xFF);
        r->edi = (vu32)b;
        if (b) r->eflags &= ~VF_CF; else r->eflags |= VF_CF;
        return;
    case 0x03:                          /* BlockDev_Get_Device_List */
        r->edi = device_list;
        r->eflags &= ~VF_CF;
        return;
    case 0x04:                          /* BlockDev_Send_Command: EDI, ESI */
        send(r);
        r->eflags |= VF_IF;
        return;
    case 0x05:                          /* BlockDev_Command_Complete: EDI, ESI */
        if (r->edi && r->esi)
            command_complete((struct bdd *)r->edi, (struct bcb *)r->esi);
        r->eflags |= VF_IF;
        return;
    case 0x06:                          /* BlockDev_Synchronous_Command: AX, EDI */
        b = (struct bdd *)r->edi;
        if (!b || !b->sync_proc) {
            r->eax = (r->eax & 0xFFFF0000u) | BD_SC_ERR_INVALID_CMD;
            r->eflags |= VF_CF;
            return;
        }
        vxd_call_proc(b->sync_proc, r);
        return;
    }
    r->eflags |= VF_CF;
}

/* ---- the control messages ---- */

/**
 * @brief Sys_Critical_Init: HardDiskDMABuffer, VirtualHDIRQ, the V86
 *        INT 13h hook, the V86 callback for DOS's disk handler.
 * @param edx the real-mode initialisation's flags
 */
static void sys_critical_init(vu32 edx)
{
    struct vregs r;
    vu32 model, mflags, cfg, kb, enable;
    rm_init_flags = edx;
    REGS(r);
    vmm_get_machine_info(&r);
    model = r.ebx & 0xFF;
    mflags = r.ebx;
    cfg = r.ecx;
    /* HardDiskDMABuffer: 64 KB on a Micro Channel or BIOS-DMA (channel 3)
       machine without SMARTDrive's double-buffering */
    kb = 0;
    if (!(rm_init_flags & 1) && cfg && (*(volatile vu8 *)(cfg + 5) & 0x82))
        kb = 64;
    REGS(r);
    r.eax = kb;
    r.esi = 0;
    r.edi = (vu32)"HardDiskDMABuffer";
    vmm_get_profile_decimal_int(&r);
    kb = r.eax;
    if (kb) {
        REGS(r);
        r.eax = (kb + 3) >> 2;
        r.ecx = 0;
        vdmad_reserve_buffer_space(&r);
    }
    /* VirtualHDIRQ: on for a PC/AT model byte without Micro Channel */
    enable = (model == 0xFC && !(mflags & 0x40000)) ? 0xFFFFFFFFu : 0;
    REGS(r);
    r.eax = enable;
    r.esi = 0;
    r.edi = (vu32)"VirtualHDIRQ";
    vmm_get_profile_boolean(&r);
    enable = r.eax;
    if (enable) {
        REGS(r);
        r.eax = 'v';
        vmm_get_debug_options(&r);
        if (!(r.eflags & VF_ZF) && virtualize_irq14()) {
            vu32 addr;
            virtual_hd_irq = (vu8)(enable ? (enable & 0xFF ? enable & 0xFF : 1) : 0);
            REGS(r);
            r.eax = 0x15;
            r.esi = (vu32)bd_v86_int15;
            vmm_hook_v86_int(&r);
            addr = vmm_alloc_global_v86(sizeof int15_stub, 0);
            if (addr) {
                vu32 i, seg = addr >> 4, off = addr & 0xF;
                volatile vu32 *ivt15 = (volatile vu32 *)0x54;
                cli();
                orig_int15_vec = *ivt15;
                for (i = 0; i < sizeof int15_stub; i++)
                    ((vu8 *)addr)[i] = int15_stub[i];
                *(vu32 *)(addr + 0x17) = orig_int15_vec;
                *ivt15 = (seg << 16) | off;
                sti();
            }
        }
    }
    REGS(r);
    r.eax = 0x13;
    r.esi = (vu32)bd_v86_int13;
    vmm_hook_v86_int(&r);
    if (rm_init_flags & 2) {
        REGS(r);
        int13_svc0(&r);
        if (r.eax) {
            REGS(r);
            r.esi = (vu32)bd_i13_callback;
            vmm_allocate_v86_call_back(&r);
            v86_int13_cb = r.eax;
            if (r.eflags & VF_CF) {
                REGS(r);
                vmm_fatal_memory_error(&r);
            }
        }
    }
}

/**
 * @brief The control procedure (the DDB's).
 * @param r the registers: EAX the message
 */
void __cdecl blockdev_control(struct vregs *r)
{
    struct bdd *b;
    vu32 n;
    r->eflags &= ~VF_CF;
    switch (r->eax) {
    case SYS_CRITICAL_INIT:
        sys_critical_init(r->edx);
        return;
    case DEVICE_INIT:
        int13_flags = (int13_flags & ~PRE_INIT) | READY;
        if (int13_flags & NEED_HOOK)
            hook_bios_int13();
        return;
    case SYS_VM_INIT:
        /* (after every device's Init_Complete: VXK's at 41000000h still
           registered on 3.1) */
        init_done = 1;
        return;
    case SYSTEM_EXIT:
        int13_flags |= EXITING;
        unhook_bios_int13();
        return;
    case SYS_CRITICAL_EXIT:
        if (virtual_hd_irq && orig_int15_vec)
            *(volatile vu32 *)0x54 = orig_int15_vec;
        return;
    case POWER_EVENT:
        /* a suspend while a serial FastDisk has a block in progress: no */
        if (r->esi == PWR_SUSPENDREQUEST)
            for (b = (struct bdd *)device_list, n = 0; b && n < 4096; b = (struct bdd *)b->next, n++)
                if ((b->flags & BDF_SERIAL) && b->current) {
                    *(vu32 *)r->edi |= 0xFFFFFFFFu;
                    break;
                }
        return;
    }
}
