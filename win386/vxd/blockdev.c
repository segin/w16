/* blockdev.c - w16's BLOCKDEV, the block device virtual device (device
 * 0010h), a module of WIN386.EXE's W3 table (ARCHITECTURE.md 12.25).
 *
 * BLOCKDEV is the meeting point of FastDisk drivers (virtual devices that
 * drive a disk controller themselves and register a Block Device
 * Descriptor, BDD) and their clients (PageFile, the INT 13h translation
 * device INT13, disk caches): a client finds a BDD (Find_Int13_Drive,
 * Get_Device_List) and sends it chains of command blocks (Send_Command);
 * the FastDisk reports each one done (Command_Complete) and BLOCKDEV calls
 * the block's completion procedure. A FastDisk that asks for serial
 * commands (BDF_Serial_Cmd) gets them one at a time from BLOCKDEV's queue.
 * Windows 3.1's own FastDisk (WDCTRL) and INT13 are part of Microsoft's
 * WIN386; w16 has no FastDisk of its own, so its BLOCKDEV serves
 * third-party ones (and w16's INT13, win386/vxd/int13.c). The critical
 * section 3.1's BLOCKDEV takes around every INT 13h to the BIOS is the
 * VMM's own in w16 (vm_int13, vm.c).
 *
 * Observed under Windows 3.1's WIN386 (VXK.386, tests/vxd/vxk.asm, its
 * own BDDs and command blocks; tests/vxkprobe.sh):
 *   - Get_Version: EAX 030Ah, ECX 0, carry clear.
 *   - The list starts empty (no FastDisk: 32BitDiskAccess off, DOSBox's
 *     disks); Find_Int13_Drive of any drive: carry, EDI 0.
 *   - Register_Device puts the BDD at the head of the list (BDD_Next the
 *     old head) and zeroes 30h bytes from BDD_Reserved_BlockDev (34h),
 *     the rest of the BDD untouched; it does not look for the BDD in the
 *     list (registered twice, the list became a loop). An INT 13h drive
 *     (BDF_Int13_Drive) that the BIOS does not have (85h): carry, not
 *     registered. It takes BDDs at Sys_Critical_Init, Device_Init and
 *     Init_Complete; at Sys_VM_Init Windows 3.1 did not come up (the
 *     service is init code there). w16 refuses one from Sys_VM_Init on
 *     (carry).
 *   - Synchronous_Command calls BDD_Sync_Cmd_Proc with the caller's
 *     registers (AX the command, EDI the BDD) and returns its registers
 *     and carry. A BDD without one: Windows 3.1 did not come up; w16
 *     returns carry, AX BD_SC_Err_Invalid_Cmd.
 *   - Send_Command to a BDD without BDF_Serial_Cmd calls BDD_Command_Proc
 *     at once with the caller's registers (EDI the BDD, ESI the chain as
 *     it is, interrupts off); it returns with interrupts on.
 *   - To a serial BDD: the whole chain is queued (BD_CB_Next becomes the
 *     queue's link: high-priority blocks (BDCF_High_Priority) after the
 *     queued high-priority ones, ahead of the rest; the rest in order at
 *     the end; a block taken out of the queue keeps its BD_CB_Next), then,
 *     if the FastDisk has nothing in progress, the next block goes to
 *     BDD_Command_Proc (EDI the BDD, ESI the block, interrupts off), still
 *     inside Send_Command. The next block: the first high-priority one,
 *     else the one with the lowest starting sector at or above the last
 *     one sent, else the lowest of all (an elevator: sectors 1, 2, 5000h
 *     queued after 3 went 5000h, then 1). A sector past BDD_Max_Sector
 *     is sent all the same (5000h with 1000h).
 *   - A cancel (BDC_Cancel, BD_CB_Buffer_Ptr the block) of a queued block:
 *     the block leaves the queue, gets status BDS_Canceled (11h) and its
 *     completion procedure is called, then the cancel block's with status
 *     0, both inside Send_Command; neither reaches the FastDisk.
 *   - Command_Complete calls the block's BD_CB_Cmd_Cplt_Proc (EDI the BDD,
 *     ESI the block, interrupts off), then for a serial BDD sends the next
 *     queued block before it returns; it returns with interrupts on, ESI
 *     and EDI kept. BD_CB_Cmd_Status is the FastDisk's (BLOCKDEV leaves it
 *     until a cancel); BD_CB_Reserved_BlockDev is not written.
 *   - No INT 2Fh AX=1607h BX=0010h callout without a FastDisk.
 * UNVERIFIED (not seen): a cancel of the block in progress or of one not
 * queued (the DDK: BDS_Cmd_In_Progress, BDS_Invalid_Cmd_Ptr); several
 * high-priority blocks' order (FIFO here).
 * Sources: the Windows 3.1 DDK's Virtual Device Adaptation Guide (FastDisk
 * Device, the BlockDev services, BlockDev_Device_Descriptor,
 * BlockDev_Command_Block, Int13_Device_Registered); the BIOS data area's
 * hard disk count (40:75h) and equipment word (40:10h).
 */
#include "w16vxd.h"

void __cdecl vxd_call_proc(vu32 proc, struct vregs *r);
void __cdecl vmm_hook_v86_int(struct vregs *r);
void __cdecl int13_svc0(struct vregs *r);   /* blockdevddb.asm: INT13's services */
void __cdecl int13_svc1(struct vregs *r);
void __cdecl int13_svc2(struct vregs *r);
extern char blockdev_i13[];
#pragma aux blockdev_i13 "*"

/* the DDK's BlockDev_Device_Descriptor */
#pragma pack(1)
struct bdd {
    vu32 next;
    vu8 maj, min, type, int13;
    vu32 flags;
    vu32 name;
    vu32 max_sector_lo, max_sector_hi;
    vu32 sector_size, heads, cylinders, spt;
    vu32 sync_proc, cmd_proc, hw_int_proc;
    /* BDD_Reserved_BlockDev, 30h bytes: w16's use */
    vu32 queue;                         /* serial: the queued blocks */
    vu32 busy;                          /* serial: the block the FastDisk has */
    vu32 last_lo, last_hi;              /* serial: the last block's sector */
    vu32 res[8];
};
/* the DDK's BlockDev_Command_Block */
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

static vu32 head;                       /* the list (Get_Device_List) */
static vu32 init_done;                  /* past every device's Init_Complete */
static vu32 int13_here;                 /* w16's INT13 (or any) answered its version */

static void cli(void);
static void sti(void);
#pragma aux cli = "cli" modify exact [];
#pragma aux sti = "sti" modify exact [];
static vu32 get_flags(void);
static void set_flags(vu32 f);
#pragma aux get_flags = "pushfd" "pop eax" value [eax] modify exact [eax];
#pragma aux set_flags = "push eax" "popfd" parm [eax] modify exact [];

static void vclear(void *p, vu32 n)
{
    vu8 *b = (vu8 *)p;
    while (n--) *b++ = 0;
}

/* the BIOS has INT 13h drive d: a hard disk below 40:75h's count, a
 * diskette within the equipment word's count */
static int drive_installed(vu32 d)
{
    if (d & 0x80) return (d & 0x7F) < *(volatile vu8 *)0x475;
    {
        vu16 eq = *(volatile vu16 *)0x410;
        return (eq & 1) && d <= ((eq >> 6) & 3);
    }
}

static struct bdd *find_int13(vu32 d)
{
    struct bdd *b;
    vu32 n = 0;
    for (b = (struct bdd *)head; b && n < 4096; b = (struct bdd *)b->next, n++)
        if ((b->flags & BDF_INT13) && b->int13 == d) return b;
    return 0;
}

/* call a procedure with EDI the BDD, ESI the block, interrupts off; the
 * other registers as r has them */
static void call_with(vu32 proc, struct vregs *r, struct bdd *b, struct bcb *k)
{
    r->edi = (vu32)b;
    r->esi = (vu32)k;
    r->eflags &= ~VF_IF;
    vxd_call_proc(proc, r);
}

static void complete(struct bdd *b, struct bcb *k, vu32 status)
{
    struct vregs r;
    vclear(&r, sizeof r);
    k->status = (vu16)status;
    if (k->cplt_proc) call_with(k->cplt_proc, &r, b, k);
}

/* a serial BDD's queue: k in, high-priority blocks after the queued
 * high-priority ones */
static void enqueue(struct bdd *b, struct bcb *k)
{
    vu32 *at = &b->queue;
    if (k->flags & BDCF_HIGH) {
        while (*at && (((struct bcb *)*at)->flags & BDCF_HIGH)) at = &((struct bcb *)*at)->next;
    } else {
        while (*at) at = &((struct bcb *)*at)->next;
    }
    k->next = *at;
    *at = (vu32)k;
}

/* k out of the queue (its own BD_CB_Next kept); 0 if not there */
static int dequeue(struct bdd *b, struct bcb *k)
{
    vu32 *at = &b->queue;
    while (*at) {
        if (*at == (vu32)k) { *at = k->next; return 1; }
        at = &((struct bcb *)*at)->next;
    }
    return 0;
}

static int sec_ge(struct bcb *k, vu32 lo, vu32 hi)
{
    return k->sector_hi > hi || (k->sector_hi == hi && k->sector_lo >= lo);
}

static int sec_lt(struct bcb *a, struct bcb *c)
{
    return a->sector_hi < c->sector_hi || (a->sector_hi == c->sector_hi && a->sector_lo < c->sector_lo);
}

/* the next block for the FastDisk: the first high-priority one, else
 * the elevator's */
static struct bcb *pick(struct bdd *b)
{
    struct bcb *k = (struct bcb *)b->queue, *up = 0, *low = 0;
    if (!k) return 0;
    if (k->flags & BDCF_HIGH) return k;
    for (; k; k = (struct bcb *)k->next) {
        if (sec_ge(k, b->last_lo, b->last_hi)) { if (!up || sec_lt(k, up)) up = k; }
        if (!low || sec_lt(k, low)) low = k;
    }
    return up ? up : low;
}

/* a serial BDD with nothing in progress gets its next block */
static void dispatch(struct bdd *b)
{
    struct bcb *k;
    struct vregs r;
    if (b->busy || !(k = pick(b))) return;
    dequeue(b, k);
    b->busy = (vu32)k;
    b->last_lo = k->sector_lo;
    b->last_hi = k->sector_hi;
    vclear(&r, sizeof r);
    call_with(b->cmd_proc, &r, b, k);
}

static void cancel(struct bdd *b, struct bcb *k)
{
    struct bcb *t = (struct bcb *)k->buffer;
    if (t && dequeue(b, t)) {
        complete(b, t, BDS_CANCELED);
        complete(b, k, BDS_SUCCESS);
    } else
        complete(b, k, (t && b->busy == (vu32)t) ? BDS_IN_PROGRESS : BDS_INVALID_PTR);
}

static void send(struct vregs *r)
{
    struct bdd *b = (struct bdd *)r->edi;
    struct bcb *k = (struct bcb *)r->esi, *nx;
    vu32 f = get_flags();
    cli();
    if (!b) goto out;
    if (!(b->flags & BDF_SERIAL)) {
        /* the chain as it is, the caller's registers */
        struct vregs c = *r;
        c.eflags &= ~VF_IF;
        vxd_call_proc(b->cmd_proc, &c);
        goto out;
    }
    for (; k; k = nx) {
        nx = (struct bcb *)k->next;
        if (k->command == BDC_CANCEL) cancel(b, k);
        else enqueue(b, k);
    }
    dispatch(b);
out:
    set_flags(f);
    sti();
}

static void command_complete(struct vregs *r)
{
    struct bdd *b = (struct bdd *)r->edi;
    struct bcb *k = (struct bcb *)r->esi;
    struct vregs c;
    cli();
    if (b && k) {
        vclear(&c, sizeof c);
        c.eax = r->eax; c.ebx = r->ebx; c.ecx = r->ecx; c.edx = r->edx;
        if (k->cplt_proc) call_with(k->cplt_proc, &c, b, k);
        r->eax = c.eax; r->ebx = c.ebx; r->ecx = c.ecx; r->edx = c.edx;
        if ((b->flags & BDF_SERIAL) && b->busy == (vu32)k) {
            b->busy = 0;
            dispatch(b);
        }
    }
    sti();
}

static int register_device(struct bdd *b)
{
    if (!b || init_done) return 0;
    if (b->flags & BDF_INT13) {
        if (!drive_installed(b->int13)) return 0;
        if (find_int13(b->int13)) return 0;     /* (the DDK: registered already) */
    }
    vclear(&b->queue, PRIV_SIZE);
    b->next = head;
    head = (vu32)b;
    if ((b->flags & BDF_INT13) && int13_here) {
        struct vregs r;
        vclear(&r, sizeof r);
        r.edi = (vu32)b;
        int13_svc1(&r);                 /* Int13_Device_Registered */
    }
    return 1;
}

/* V86 INT 13h (Hook_V86_Int_Chain): a drive with an INT 13h FastDisk goes
 * to INT13 (Int13_Translate_VM_Int; carry back: passed on), any other on
 * to the BIOS (carry) */
void __cdecl blockdev_int13(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    struct vregs t;
    r->eflags |= VF_CF;
    if (!int13_here || !head || !find_int13(c->edx & 0xFF)) return;
    t = *r;
    t.eflags |= VF_CF;
    int13_svc2(&t);                     /* Int13_Translate_VM_Int */
    if (!(t.eflags & VF_CF)) r->eflags &= ~VF_CF;
}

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
        r->edi = head;
        r->eflags &= ~VF_CF;
        return;
    case 0x04:                          /* BlockDev_Send_Command: EDI, ESI */
        send(r);
        r->eflags |= VF_IF;
        return;
    case 0x05:                          /* BlockDev_Command_Complete: EDI, ESI */
        command_complete(r);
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

void __cdecl blockdev_control(struct vregs *r)
{
    struct vregs s;
    r->eflags &= ~VF_CF;
    switch (r->eax) {
    case DEVICE_INIT:
        /* INT13 there? Its version answered (a link to a device not
         * loaded goes on with the registers as they were: the carry set
         * here stays) */
        vclear(&s, sizeof s);
        s.eflags = VF_CF;
        int13_svc0(&s);
        int13_here = !(s.eflags & VF_CF) && s.eax;
        if (int13_here) {
            struct bdd *b;
            vu32 n = 0;
            /* the INT 13h FastDisks registered before INT13 could hear */
            for (b = (struct bdd *)head; b && n < 4096; b = (struct bdd *)b->next, n++)
                if (b->flags & BDF_INT13) {
                    vclear(&s, sizeof s);
                    s.edi = (vu32)b;
                    int13_svc1(&s);
                }
        }
        vclear(&s, sizeof s);
        s.eax = 0x13;
        s.esi = (vu32)blockdev_i13;
        vmm_hook_v86_int(&s);
        return;
    case SYS_VM_INIT:
        /* (after every device's Init_Complete: VXK's at 41000000h still
           registered on 3.1) */
        init_done = 1;
        return;
    }
}
