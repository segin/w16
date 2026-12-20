/**
 * @file int13.c
 * @brief w16's INT13, the INT 13h translation device (device 0020h, 3.10,
 *        init order 42000000h, 5 services), a module of WIN386.EXE's W3
 *        table (ARCHITECTURE.md 12.25).
 *
 * A FastDisk (a virtual device that drives a disk controller itself and
 * registers with BLOCKDEV, win386/vxd/blockdev.c; w16's WDCTRL) that is an
 * INT 13h drive takes that drive over from the BIOS: a VM's INT 13h for it
 * must become FastDisk commands, or the BIOS and the FastDisk would both
 * drive the controller. BLOCKDEV tells INT13 of each such drive
 * (Int13_Device_Registered: 80h or 81h only, once each) and hands it the
 * INT 13h calls DOS makes to "the BIOS" (Int13_Translate_VM_Int); INT13
 * answers those for its drives, as from an IRET, and lets the rest go on
 * to the BIOS (carry set). A reset of a hard disk (AH=00h, DL 80h up) goes
 * to the BIOS as a reset of the diskettes (DL 0): the hard disk's
 * controller is the FastDisk's.
 *
 * Answered for a FastDisk's drive: 02h read, 03h write, 04h verify (the
 * CHS as a sector number by the BDD's geometry, one high-priority command,
 * the VM waiting; a single sector, or pages that would not lock, a sector
 * at a time through a buffer of INT13's own; a verify the FastDisk does
 * not know is a success); 08h the geometry (cylinders less 2, DL 1, or 2
 * with an 81h); 15h a hard disk of (cylinders - 1) * heads * sectors; 01h
 * the last call's status (then 0); 00h, 0Ch, 0Dh, 10h, 11h, 14h, 19h
 * success at once; every other function, and anything past 1Ah, 01h
 * with carry. A read's AL is 50h after (the WD1003's status an AT's BIOS
 * leaves there), 0 after an error; a status ECC corrected is the BIOS's
 * error 11h, a sector not found 04h, any other error 0Ah. At
 * Init_Complete, with a drive, a Dell machine is told "WIN3" on ports
 * 5Bh-58h.
 *
 * Observed under Windows 3.1 on QEMU's PC (tests/fastdisk.sh: TK103
 * through DOS's INT 13h, WDCTRL forced on with [386Enh] WDCtrlDrive0):
 * reads give AL 50h, writes and verifies AL as it was; 08h cylinders less
 * 2 (the BIOS's less 1); 15h CX:DX (cylinders - 1) * heads * sectors; a
 * sector 0 0Ah with AL 0; 12h and 1Bh 01h with carry; 0Ch, 10h, 11h 0. And
 * under 3.1's WIN386 with VXK.386: Int13_Get_Version gives EAX 030Ah,
 * carry clear; BLOCKDEV calls none of the other services from Device_Init
 * on without an INT 13h FastDisk; Int13_Hooking_BIOS_Int gets DOS's old
 * handler in EAX and the ROM's in ECX; a drive 85h is refused. The rest
 * follows a clean-room behavioural specification of 3.1's INT13; w16
 * waits for the command with the processor halted (3.1: a semaphore, and
 * [386Enh] OverlappedIO / INDOSPolling choose whether others run), and
 * answers a count of 0 with success (UNVERIFIED).
 * Sources: the Windows 3.1 DDK's Virtual Device Adaptation Guide (FastDisk
 * Device, the INT13 services, the BlockDev structures); IBM's published
 * INT 13h interface.
 */
#include "w16vxd.h"

/* the services INT13 calls (int13ddb.asm) */
void __cdecl blockdev_send(struct vregs *r);   /* BlockDev_Send_Command */
vu32 __cdecl vmm_lin_page_lock(vu32 page, vu32 n, vu32 flags);     /* _LinPageLock */
vu32 __cdecl vmm_lin_page_unlock(vu32 page, vu32 n, vu32 flags);   /* _LinPageUnlock */

#pragma pack(1)
struct bdd {
    vu32 next;
    vu8 maj, min, type, int13;
    vu32 flags;
    vu32 name;
    vu32 max_sector_lo, max_sector_hi;
    vu32 sector_size, heads, cylinders, spt;
    vu32 sync_proc, cmd_proc, hw_int_proc;
};
struct bcb {
    vu32 next;
    vu16 command, status;
    vu32 flags, cplt_proc;
    vu32 sector_lo, sector_hi;
    vu32 count, buffer;
    vu32 r_client, r_blockdev, r_fastdisk;
};
#pragma pack()

#define BDC_READ    0
#define BDC_WRITE   1
#define BDC_VERIFY  2
#define BDCF_HIGH_PRIORITY  0x01
#define BDS_SUCCESS_WITH_ECC 0x02
#define BDS_FIRST_ERROR 0x10
#define BDS_INVALID_SECTOR 0x10
#define BDS_INVALID_COMMAND 0x16

/** the drives, by rol8(drive, 1): 00h, 80h, 01h, 81h */
static struct bdd *drive[4];
/** each one's last status (AH=01h) */
static vu8 last_status[4];
static vu8 bounce[512];
static vu32 rom_int13;                  /* Int13_Hooking_BIOS_Int's ECX */
static struct bcb cmd;
static volatile vu32 done;
extern char int13_cplt[];
#pragma aux int13_cplt "*"

static void sti_hlt(void);
#pragma aux sti_hlt = "sti" "hlt" modify exact [];
static void cli(void);
#pragma aux cli = "cli" modify exact [];
static void outb(vu32 port, vu32 v);
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

static void vclear(void *p, vu32 n)
{
    vu8 *b = (vu8 *)p;
    while (n--) *b++ = 0;
}

static void vcopy(void *d, const void *s, vu32 n)
{
    vu8 *a = (vu8 *)d;
    const vu8 *b = (const vu8 *)s;
    while (n--) *a++ = *b++;
}

/* the command's completion (BD_CB_Cmd_Cplt_Proc, interrupt time) */
void __cdecl int13_complete(struct vregs *r)
{
    (void)r;
    done = 1;
}

/** @brief A drive's slot: rol8(drive, 1) (00h 0, 80h 1, 01h 2, 81h 3). */
static vu32 slot_of(vu32 d)
{
    return ((d << 1) | (d >> 7)) & 3;
}

/**
 * @brief Returns from DOS's far call to "the BIOS's" INT 13h (pushf, call
 *        far: IP, CS, flags on the VM's stack) as an IRET would
 *        (Simulate_Iret), the answer's carry set after.
 * @param vm the VM
 * @param c  its client registers
 */
static void sim_iret(vu32 vm, struct client_regs *c)
{
    vu32 base = ((vu32 *)vm)[1];        /* CB_High_Linear */
    vu16 *sp = (vu16 *)(base + (c->ss & 0xFFFF) * 16 + (c->esp & 0xFFFF));
    c->eip = sp[0];
    c->cs = sp[1];
    c->eflags = (c->eflags & 0xFFFF3000u) | (sp[2] & 0xCFFFu);
    c->esp = (c->esp & 0xFFFF0000u) | ((c->esp + 6) & 0xFFFF);
}

static void ok(struct client_regs *c, vu32 slot)
{
    c->eax &= 0xFFFF00FFu;
    c->eflags &= ~VF_CF;
    last_status[slot] = 0;
}

static void err(struct client_regs *c, vu32 slot, vu32 code)
{
    c->eax = (c->eax & 0xFFFF00FFu) | (code << 8);
    c->eflags |= VF_CF;
    last_status[slot] = (vu8)code;
}

/** @brief Sends the command block to the drive and waits for it. */
static void send(struct bdd *b)
{
    struct vregs r;
    cmd.next = 0;
    cmd.status = 0xFFFF;
    done = 0;
    vclear(&r, sizeof r);
    r.edi = (vu32)b;
    r.esi = (vu32)&cmd;
    blockdev_send(&r);
    while (!done) sti_hlt();
    cli();
}

/**
 * @brief A read, write or verify's status as the BIOS's (AH) and the
 *        answer: ECC-corrected 11h (an error, as an AT's BIOS has it),
 *        another success 0 (a read's AL 50h, the WD1003's status an AT's
 *        BIOS leaves), sector not found 04h, any other error 0Ah.
 */
static void result(struct client_regs *c, vu32 slot)
{
    vu32 st = cmd.status, al;
    if (st == BDS_SUCCESS_WITH_ECC) al = 0x11;
    else if (st < BDS_FIRST_ERROR) al = 0;
    else if (st == BDS_INVALID_SECTOR) al = 0x04;
    else al = 0x0A;
    if (!al) {
        if (cmd.command == BDC_READ) c->eax = (c->eax & 0xFFFFFF00u) | 0x50;
        ok(c, slot);
    } else {
        if (cmd.command == BDC_READ) c->eax &= 0xFFFFFF00u;
        err(c, slot, al);
    }
}

/**
 * @brief AH=02h, 03h, 04h: the CHS in CX and DH as a sector number by the
 *        BDD's geometry ((cylinder * heads + head) * sectors + sector -
 *        1), AL sectors at ES:BX: in one command with the pages locked,
 *        or (one sector, or pages that would not lock) a sector at a time
 *        through a buffer of INT13's own.
 */
static void transfer(vu32 vm, struct client_regs *c, struct bdd *b, vu32 slot, vu32 command)
{
    vu32 cyl = ((c->ecx >> 8) & 0xFF) | ((c->ecx & 0xC0) << 2);
    vu32 head = (c->edx >> 8) & 0xFF, sec = c->ecx & 0x3F;
    vu32 lin, first, pages, left, p;
    vclear(&cmd, sizeof cmd);
    cmd.command = (vu16)command;
    cmd.flags = BDCF_HIGH_PRIORITY;
    cmd.cplt_proc = (vu32)int13_cplt;
    cmd.sector_lo = (cyl * b->heads + head) * b->spt + sec - 1;
    cmd.count = c->eax & 0xFF;
    lin = ((vu32 *)vm)[1] + (c->es & 0xFFFF) * 16 + (c->ebx & 0xFFFF);
    cmd.buffer = lin;
    if (command == BDC_VERIFY) {
        send(b);
        if (cmd.status == BDS_INVALID_COMMAND) { ok(c, slot); return; }
        result(c, slot);
        return;
    }
    if (!cmd.count) {
        /* (UNVERIFIED: 3.1's sends none and answers from a status it
           never set; w16 answers success) */
        cmd.status = 0;
        result(c, slot);
        return;
    }
    if (cmd.count != 1) {
        first = lin >> 12;
        pages = (((cmd.count << 9) - 1 + (lin & 0xFFF)) >> 12) + 1;
        if (vmm_lin_page_lock(first, pages, 0)) {
            send(b);
            vmm_lin_page_unlock(first, pages, 0);
            result(c, slot);
            return;
        }
    }
    left = cmd.count;
    p = lin;
    cmd.count = 1;
    cmd.buffer = (vu32)bounce;
    while (left--) {
        if (command == BDC_WRITE) { vcopy(bounce, (void *)p, 512); p += 512; }
        send(b);
        if (cmd.status >= BDS_FIRST_ERROR) break;
        if (command == BDC_READ) { vcopy((void *)p, bounce, 512); p += 512; }
        cmd.sector_lo++;
    }
    result(c, slot);
}

/**
 * @brief Int13_Translate_VM_Int: a VM's INT 13h, DOS's call to "the BIOS".
 * @return nonzero when answered (the VM back as from an IRET), 0 when it
 *         goes on to the BIOS (a drive without a FastDisk; a reset of a
 *         hard disk, made a reset of the diskettes, DL 0)
 */
static int translate(vu32 vm, struct client_regs *c)
{
    vu32 ah = (c->eax >> 8) & 0xFF, d = c->edx & 0xFF, slot, cyl, n;
    struct bdd *b;
    if (ah == 0 && d >= 0x80) {
        /* the BIOS resets the diskette controller only: the hard disk's
           is the FastDisk's */
        c->edx &= 0xFFFFFF00u;
        d = 0;
    }
    if (d & 0x7E) return 0;
    slot = slot_of(d);
    b = drive[slot];
    if (!b) return 0;
    sim_iret(vm, c);
    if (ah > 0x1A) { err(c, slot, 0x01); return 1; }
    switch (ah) {
    case 0x00: case 0x0C: case 0x0D: case 0x10: case 0x11: case 0x14: case 0x19:
        ok(c, slot);
        break;
    case 0x01:
        c->eax = (c->eax & 0xFFFF0000u) | last_status[slot];
        ok(c, slot);
        break;
    case 0x02:
        transfer(vm, c, b, slot, BDC_READ);
        break;
    case 0x03:
        transfer(vm, c, b, slot, BDC_WRITE);
        break;
    case 0x04:
        transfer(vm, c, b, slot, BDC_VERIFY);
        break;
    case 0x08:
        cyl = b->cylinders - 2;
        c->edx = (c->edx & 0xFFFF0000u) | ((b->heads - 1) & 0xFF) << 8 | (drive[slot ^ 2] ? 2 : 1);
        c->ecx = (c->ecx & 0xFFFF0000u) | (cyl & 0xFF) << 8 | ((cyl >> 2) & 0xC0) | (b->spt & 0xFF);
        ok(c, slot);
        break;
    case 0x15:
        /* (last_status untouched) */
        n = (b->cylinders - 1) * b->heads * b->spt;
        c->eax = (c->eax & 0xFFFF0000u) | 0x0300;
        c->edx = (c->edx & 0xFFFF0000u) | (n & 0xFFFF);
        c->ecx = (c->ecx & 0xFFFF0000u) | (n >> 16);
        c->eflags &= ~VF_CF;
        break;
    default:
        err(c, slot, 0x01);
        break;
    }
    return 1;
}

void __cdecl int13_service(struct vregs *r)
{
    struct bdd *b;
    vu32 s;
    switch (r->arg) {
    case 0x00:                          /* Int13_Get_Version: EAX 030Ah */
        r->eax = 0x030A;
        r->eflags &= ~VF_CF;
        return;
    case 0x01:                          /* Int13_Device_Registered: EDI the BDD */
        b = (struct bdd *)r->edi;
        if (!b || (b->int13 != 0x80 && b->int13 != 0x81) || drive[s = slot_of(b->int13)]) {
            r->eflags |= VF_CF;
            return;
        }
        drive[s] = b;
        r->eflags &= ~VF_CF;
        return;
    case 0x02:                          /* Int13_Translate_VM_Int: EBX, EBP */
        if (translate(r->ebx, (struct client_regs *)r->ebp))
            r->eflags &= ~VF_CF;
        else
            r->eflags |= VF_CF;
        return;
    case 0x03:                          /* Int13_Hooking_BIOS_Int: EAX, ECX */
        rom_int13 = r->ecx;
        return;
    case 0x04:                          /* Int13_Unhooking_BIOS_Int */
        return;
    }
    r->eflags |= VF_CF;
}

/**
 * @brief The control procedure: at Init_Complete, with a drive taken
 *        over, a Dell machine ("Dell" at F000:003Eh) whose BIOS data has
 *        40:B4h bit 5 clear is told "WIN3" on ports 5Bh down to 58h.
 */
void __cdecl int13_control(struct vregs *r)
{
    if (r->eax == INIT_COMPLETE && (drive[0] || drive[1] || drive[2] || drive[3])
        && *(volatile vu32 *)0xF003E == 0x6C6C6544u && !(*(volatile vu8 *)0x4B4 & 0x20)) {
        outb(0x5B, 'W');
        outb(0x5A, 'I');
        outb(0x59, 'N');
        outb(0x58, '3');
    }
    r->eflags &= ~VF_CF;
}
