/**
 * @file wdctrl.c
 * @brief w16's WDCTRL, the 32-bit disk access FastDisk for the first two
 *        hard disks on a WD1003-compatible (AT, IDE) controller (device 0,
 *        3.10, init order A8000000h, no services), a module of WIN386.EXE's
 *        W3 table (ARCHITECTURE.md 12.25).
 *
 * With [386Enh] 32BitDiskAccess=on and device=*wdctrl (beside *int13 and
 * *blockdev) the loader's real-mode checks (win386/ldr/wdprobe.c) say
 * which disks this controller has as a WD1003 would; their answer comes
 * here at Sys_Critical_Init in EDX (bit 0 80h, bit 1 81h; bits 2-3 their
 * alternate status port). For each, a Block Device Descriptor from its
 * fixed disk parameter table (INT 41h's, 46h's: cylinders, heads,
 * sectors, write precompensation / 4, the control byte) is registered
 * with BLOCKDEV as an INT 13h drive with serial commands ("WDCTRL0",
 * "WDCTRL1"; BLOCKDEV gives the drive to INT13, which turns VMs' INT 13h
 * calls for it into commands here). The controller's ports (1F0h-1F7h,
 * 3F6h) are trapped: a VM touching them gets FFh and the writes are lost,
 * the first time with a warning. [386Enh] WDCtrlTimeOut (ms, default
 * 20000; 0 none) is a watchdog: a command running longer is reported
 * ("Disk Time-Out Error").
 *
 * Commands: reads and writes (others BDS_Invalid_Command), plain or
 * scatter/gather ({sectors, address} pairs to a 0 count), in pieces of
 * 127 sectors at most, by CHS from the BDD's geometry, programmed I/O, an
 * interrupt (IRQ 14, through BLOCKDEV) per sector; both disks share the
 * controller: a command for one while the other's runs waits (one slot;
 * one arriving while a completion is being reported runs first if it is
 * high priority and the waiting one is not). An error retries the whole
 * command up to three times, then BDS_Media_Error; success is
 * BDS_Success_With_Retries after a retry, BDS_Success_With_ECC if the
 * controller corrected (status bit 2), else BDS_Success. The controller
 * still busy after 500 ms (or no DRQ for a write): BDS_Device_Error. The
 * synchronous command procedure answers 0 with 030Ah, anything else 1
 * with carry.
 *
 * Observed under Windows 3.1 on QEMU's PC (tests/fastdisk.sh, TK103
 * through DOS's INT 13h with WDCtrlDrive0=on): reads, multi-sector reads
 * and a write of the same bytes give the disk's sectors, as the BIOS's;
 * a sector past the disk an error (INT13's 0Ah). The rest follows a
 * clean-room behavioural specification of Windows 3.1's WDCTRL.
 * UNVERIFIED: the messages' wording (w16's own; 3.1's are SHELL system
 * modal messages, which w16's SHELL logs and answers OK), the conflict
 * message.
 * Sources: the WD1003 / AT task file (ports, commands 20h and 30h, the
 * status bits), IBM's fixed disk parameter table, the Windows 3.1 DDK's
 * Virtual Device Adaptation Guide (FastDisk Device, the BlockDev
 * structures and services, Install_IO_Handler, Set_Global_Time_Out,
 * VPICD_Phys_EOI, SHELL_SYSMODAL_Message).
 */
#include "w16vxd.h"

/** @name The services WDCTRL calls (wdctrlddb.asm) */
/** @{ */
void __cdecl vmm_set_global_time_out(struct vregs *r);
void __cdecl vmm_simulate_io(struct vregs *r);
void __cdecl vmm_install_io_handler(struct vregs *r);
void __cdecl vmm_get_profile_decimal_int(struct vregs *r);
void __cdecl vmm_fatal_error_handler(struct vregs *r);
void __cdecl vmm_get_last_updated_system_time(struct vregs *r);
void __cdecl vpicd_phys_eoi(struct vregs *r);
void __cdecl blockdev_register_device(struct vregs *r);
void __cdecl blockdev_command_complete(struct vregs *r);
void __cdecl shell_sysmodal_message(struct vregs *r);
/** @} */
extern char wd_sync[], wd_cmd[], wd_hw_int[], wd_io[], wd_watchdog[];
#pragma aux wd_sync "*"
#pragma aux wd_cmd "*"
#pragma aux wd_hw_int "*"
#pragma aux wd_io "*"
#pragma aux wd_watchdog "*"

#pragma pack(1)
/** the DDK's BlockDev_Device_Descriptor, and WDCTRL's own after it */
struct bdd {
    vu32 next;
    vu8 maj, min, type, int13;
    vu32 flags;
    vu32 name;
    vu32 max_sector_lo, max_sector_hi;
    vu32 sector_size, heads, cylinders, spt;
    vu32 sync_proc, cmd_proc, hw_int_proc;
    vu8 reserved[48];
    vu16 base_port, status_port;
    vu8 precomp, ctrl;
};
/** the DDK's BlockDev_Command_Block */
struct bcb {
    vu32 next;
    vu16 command, status;
    vu32 flags, cplt_proc;
    vu32 sector_lo, sector_hi;
    vu32 count, buffer;
    vu32 r_client, r_blockdev, r_fastdisk;
};
#pragma pack()

#define BDT_FIXED_DISK 5
#define BDF_INT13_DRIVE 0x01
#define BDF_WRITEABLE   0x02
#define BDF_SERIAL_CMD  0x10
#define BDCF_HIGH_PRIORITY  0x01
#define BDCF_SCATTER_GATHER 0x02
#define BDC_READ  0
#define BDC_WRITE 1
#define BDS_SUCCESS 0x00
#define BDS_SUCCESS_WITH_RETRIES 0x01
#define BDS_SUCCESS_WITH_ECC 0x02
#define BDS_MEDIA_ERROR 0x14
#define BDS_DEVICE_ERROR 0x15
#define BDS_INVALID_COMMAND 0x16
#define BUSY ((struct bcb *)0xFFFFFFFFu)  /* a completion being reported, one waiting */

static struct bdd bdd[2];
static struct bcb *active, *pending;
static struct bdd *active_bdd, *pending_bdd;
static vu32 start_time, timeout_ms;
static vu8 *buf;                        /* where the next sector goes or comes from */
static vu32 total;                      /* sectors left in the command */
static int sg;                          /* scatter/gather */
static vu32 sg_left;                    /* sectors left in this pair */
static vu32 *sg_pair;
static vu32 lba;                        /* the next piece's first sector */
static vu32 chunk_left;                 /* sectors left in this piece */
static vu32 status_or;
static vu32 retries;
static vu8 io_warned;

static vu32 inb(vu32 port);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
static void outb(vu32 port, vu32 v);
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];
static void insw_(vu32 port, void *p, vu32 n);
#pragma aux insw_ = "rep insw" parm [edx] [edi] [ecx] modify exact [edi ecx];
static void outsw_(vu32 port, const void *p, vu32 n);
#pragma aux outsw_ = "rep outsw" parm [edx] [esi] [ecx] modify exact [esi ecx];

static void vclear(void *p, vu32 n)
{
    vu8 *b = (vu8 *)p;
    while (n--) *b++ = 0;
}

static vu32 now(void)
{
    struct vregs r;
    vclear(&r, sizeof r);
    vmm_get_last_updated_system_time(&r);
    return r.eax;
}

/** @brief A system modal message (SHELL), caption c. */
static void message(const char *text, const char *c)
{
    struct vregs r;
    vclear(&r, sizeof r);
    r.eax = 0xC0001030u;
    r.ecx = (vu32)text;
    r.edi = (vu32)c;
    shell_sysmodal_message(&r);
}

/** @brief The next sector's place: past this one, or the next pair's. */
static void advance(void)
{
    buf += 512;
    total--;
    chunk_left--;
    if (sg && --sg_left == 0 && total) {
        sg_pair += 2;
        sg_left = sg_pair[0];
        buf = (vu8 *)sg_pair[1];
    }
}

/**
 * @brief Waits for the controller's status port: BSY clear (and with
 *        drq, DRQ set), 500 ms at most.
 * @return nonzero when ready
 */
static int wait_ready(struct bdd *b, int drq)
{
    vu32 n, s;
    for (n = 0; n < 2000000u; n++) {
        s = inb(b->status_port);
        if (!(s & 0x80) && (!drq || (s & 0x08))) return 1;
    }
    return 0;
}

static void finish(struct bdd *b, vu32 status);
static void command(struct bdd *b, struct bcb *c);

/** @brief Issues the next piece (127 sectors at most) of the command. */
static void start_chunk(struct bdd *b)
{
    vu32 n, sec, t, head, cyl;
    start_time = now();
    if (!wait_ready(b, 0)) { finish(b, BDS_DEVICE_ERROR); return; }
    n = total < 127 ? total : 127;
    chunk_left = n;
    sec = lba % b->spt + 1;
    t = lba / b->spt;
    head = t % b->heads;
    cyl = t / b->heads;
    lba += n;
    outb(b->base_port + 0x206, b->ctrl);
    outb(b->base_port + 1, b->precomp);
    outb(b->base_port + 2, n);
    outb(b->base_port + 3, sec);
    outb(b->base_port + 4, cyl & 0xFF);
    outb(b->base_port + 5, cyl >> 8);
    outb(b->base_port + 6, 0xA0 | (b == &bdd[1] ? 0x10 : 0) | head);
    outb(b->base_port + 7, active->command == BDC_READ ? 0x20 : 0x30);
    if (active->command == BDC_WRITE) {
        if (!wait_ready(b, 1)) { finish(b, BDS_DEVICE_ERROR); return; }
        outsw_(b->base_port, buf, 256);
        advance();
    }
}

/**
 * @brief A command done: reported to BLOCKDEV (the controller marked
 *        busy meanwhile if the other disk's waits), then the waiting one
 *        started.
 */
static void finish(struct bdd *b, vu32 status)
{
    struct bcb *c = active;
    struct vregs r;
    start_time = 0;
    retries = 0;
    active = pending ? BUSY : 0;
    c->status = (vu16)status;
    vclear(&r, sizeof r);
    r.edi = (vu32)b;
    r.esi = (vu32)c;
    blockdev_command_complete(&r);
    if (active == BUSY) {
        c = pending;
        b = pending_bdd;
        pending = 0;
        active = 0;
        command(b, c);
    }
}

/** @brief BDD_Command_Proc: a command for disk b. */
static void command(struct bdd *b, struct bcb *c)
{
    struct bcb *t;
    struct bdd *tb;
    struct vregs r;
    if (c->command > BDC_WRITE) {
        c->status = BDS_INVALID_COMMAND;
        vclear(&r, sizeof r);
        r.edi = (vu32)b;
        r.esi = (vu32)c;
        blockdev_command_complete(&r);
        return;
    }
    if (active == BUSY) {
        /* one came while a completion is reported: it or the waiting one */
        if (!((c->flags & BDCF_HIGH_PRIORITY) && !(pending->flags & BDCF_HIGH_PRIORITY))) {
            t = pending; tb = pending_bdd;
            pending = c; pending_bdd = b;
            c = t; b = tb;
        }
    } else if (active) {
        pending = c;
        pending_bdd = b;
        return;
    }
    active = c;
    active_bdd = b;
    status_or = 0;
    lba = c->sector_lo;
    if (c->flags & BDCF_SCATTER_GATHER) {
        vu32 *p;
        sg = 1;
        sg_pair = (vu32 *)c->buffer;
        sg_left = sg_pair[0];
        buf = (vu8 *)sg_pair[1];
        for (total = 0, p = sg_pair; p[0]; p += 2) total += p[0];
    } else {
        sg = 0;
        buf = (vu8 *)c->buffer;
        total = c->count;
    }
    if (!total) { finish(b, BDS_SUCCESS); return; }
    start_chunk(b);
}

void __cdecl wdctrl_command(struct vregs *r)
{
    command((struct bdd *)r->edi, (struct bcb *)r->esi);
}

/** @brief BDD_Sync_Cmd_Proc: AX 0 gives 030Ah, anything else 1 (carry). */
void __cdecl wdctrl_sync(struct vregs *r)
{
    if ((r->eax & 0xFFFF) == 0) {
        r->eax = (r->eax & 0xFFFF0000u) | 0x030A;
        r->eflags &= ~VF_CF;
    } else {
        r->eax = (r->eax & 0xFFFF0000u) | 1;
        r->eflags |= VF_CF;
    }
}

/**
 * @brief BDD_Hw_Int_Proc (IRQ 14, EAX its handle, EDI the BDD): carry
 *        clear when it was this disk's.
 */
void __cdecl wdctrl_hw_int(struct vregs *r)
{
    struct bdd *b = (struct bdd *)r->edi;
    struct vregs e;
    struct bcb *c;
    vu32 st;
    if (b != active_bdd || !active || active == BUSY || (inb(b->status_port) & 0x80)) {
        r->eflags |= VF_CF;
        return;
    }
    r->eflags &= ~VF_CF;
    st = inb(b->base_port + 7);
    vclear(&e, sizeof e);
    e.eax = r->eax;
    vpicd_phys_eoi(&e);
    c = active;
    if (st & 0x01) {
        if (c->command == BDC_READ && (st & 0x08))
            insw_(b->base_port, buf, 256);     /* (drained, not kept) */
        if (++retries <= 3) {
            active = 0;
            command(b, c);
        } else
            finish(b, BDS_MEDIA_ERROR);
        return;
    }
    status_or |= st;
    if (c->command == BDC_READ) {
        insw_(b->base_port, buf, 256);
        advance();
        if (chunk_left) return;
        if (total) { start_chunk(b); return; }
    } else {
        if (chunk_left) {
            outsw_(b->base_port, buf, 256);
            advance();
            return;
        }
        if (total) { start_chunk(b); return; }
    }
    finish(b, retries ? BDS_SUCCESS_WITH_RETRIES : (status_or & 0x04) ? BDS_SUCCESS_WITH_ECC : BDS_SUCCESS);
}

/**
 * @brief The controller's ports in a VM (EAX the data, ECX the type, EDX
 *        the port): words and strings as bytes (Simulate_IO); a byte read
 *        gives FFh, a write is lost; the first time a warning.
 */
void __cdecl wdctrl_io(struct vregs *r)
{
    if (r->ecx > 4) {
        vmm_simulate_io(r);
        return;
    }
    if (!io_warned) {
        io_warned = 0xFF;
        message("A program tried to use the hard disk directly, which w16's 32-bit disk"
                " access does not allow. Its access was ignored; the program may not work"
                " correctly.", 0);              /* UNVERIFIED wording */
    }
    r->eax = (r->eax & 0xFFFFFF00u) | 0xFF;
}

static void arm(void)
{
    struct vregs r;
    vclear(&r, sizeof r);
    r.eax = timeout_ms;
    r.esi = (vu32)wd_watchdog;
    vmm_set_global_time_out(&r);
}

/** @brief The watchdog: a command running past WDCtrlTimeOut reported. */
void __cdecl wdctrl_watchdog(struct vregs *r)
{
    (void)r;
    if (start_time && now() - start_time > timeout_ms)
        message("The hard disk did not answer in time. w16's 32-bit disk access (WDCTRL)"
                " is waiting for it.", "Disk Time-Out Error");     /* UNVERIFIED text */
    arm();
}

/** @brief Fills and registers the BDD for disk i (its parameter table at
 *  IVT entry tab), alternate status port if alt. */
static void add_drive(vu32 i, vu32 tab, int alt)
{
    static const char *const names[2] = { "WDCTRL0", "WDCTRL1" };
    struct bdd *b = &bdd[i];
    vu32 v = *(volatile vu32 *)tab;
    vu8 *f = (vu8 *)(((v >> 16) << 4) + (v & 0xFFFF));
    vu32 wp = f[5] | (f[6] << 8);
    struct vregs r;
    vclear(b, sizeof *b);
    b->maj = 3;
    b->min = 10;
    b->type = BDT_FIXED_DISK;
    b->int13 = (vu8)(0x80 + i);
    b->flags = BDF_INT13_DRIVE | BDF_WRITEABLE | BDF_SERIAL_CMD;
    b->name = (vu32)names[i];
    b->sector_size = 512;
    b->cylinders = f[0] | (f[1] << 8);
    b->heads = f[2];
    b->spt = f[0x0E];
    b->max_sector_lo = b->cylinders * b->heads * b->spt - 1;
    b->sync_proc = (vu32)wd_sync;
    b->cmd_proc = (vu32)wd_cmd;
    b->hw_int_proc = (vu32)wd_hw_int;
    b->base_port = 0x1F0;
    b->status_port = alt ? 0x3F6 : 0x1F7;
    b->precomp = (vu8)(wp == 0xFFFF ? 0 : wp >> 2);
    b->ctrl = f[8];
    vclear(&r, sizeof r);
    r.edi = (vu32)b;
    blockdev_register_device(&r);
    if (r.eflags & VF_CF) {
        vclear(&r, sizeof r);
        r.esi = (vu32)"w16's 32-bit disk driver (WDCTRL) conflicts with another device"
                      " driving the hard disk.";            /* UNVERIFIED wording */
        vmm_fatal_error_handler(&r);
    }
}

/** @brief Sys_Critical_Init (EDX the real-mode checks' answer). */
static void critical_init(vu32 flags)
{
    static const vu32 ports[9] = { 0x1F0, 0x1F1, 0x1F2, 0x1F3, 0x1F4, 0x1F5, 0x1F6, 0x1F7, 0x3F6 };
    struct vregs r;
    vu32 i;
    if (!(flags & 3)) return;
    if (flags & 1) add_drive(0, 0x104, (flags & 4) != 0);
    if (flags & 2) add_drive(1, 0x118, (flags & 8) != 0);
    for (i = 0; i < 9; i++) {
        vclear(&r, sizeof r);
        r.esi = (vu32)wd_io;
        r.edx = ports[i];
        vmm_install_io_handler(&r);
        if (r.eflags & VF_CF) {
            vclear(&r, sizeof r);
            r.esi = (vu32)"w16's 32-bit disk driver (WDCTRL) conflicts with another device"
                          " using the hard disk controller's ports.";     /* UNVERIFIED */
            vmm_fatal_error_handler(&r);
        }
    }
    vclear(&r, sizeof r);
    r.eax = 20000;
    r.edi = (vu32)"WDCtrlTimeOut";
    vmm_get_profile_decimal_int(&r);
    timeout_ms = r.eax;
    if (timeout_ms) arm();
}

void __cdecl wdctrl_control(struct vregs *r)
{
    if (r->eax == SYS_CRITICAL_INIT) critical_init(r->edx);
    r->eflags &= ~VF_CF;
}
