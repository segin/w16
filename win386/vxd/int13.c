/* int13.c - w16's INT13, the INT 13h translation device (device 0020h),
 * a module of WIN386.EXE's W3 table (ARCHITECTURE.md 12.25).
 *
 * A FastDisk (a virtual device that drives a disk controller itself and
 * registers with BLOCKDEV, win386/vxd/blockdev.c) that is an INT 13h drive
 * (BDF_Int13_Drive) takes that drive over from the BIOS: a VM's INT 13h
 * for it must become FastDisk commands, or the BIOS and the FastDisk
 * would both drive the controller. INT13 does that translation. BLOCKDEV
 * tells it of each such drive (Int13_Device_Registered) and hands it the
 * INT 13h calls for them (Int13_Translate_VM_Int); everything else goes on
 * to the BIOS as before. Without an INT 13h FastDisk INT13 does nothing.
 *
 * Translated: AH=02h read, 03h write, 04h verify (CHS in CX and DH, the
 * count in AL, the buffer at ES:BX), as one BLOCKDEV command each, its
 * sector LBA = (cylinder * heads + head) * sectors per track + sector - 1
 * from the BDD's geometry; the VM waits (interrupts on: a FastDisk
 * completes from its interrupt) and gets AH 0, AL the count and carry
 * clear, or on an error AH the BIOS's code for it (sector not found 04h,
 * a media error 10h, the controller 20h, a bad command 01h), AL 0 and
 * carry. Every other function, and a call for a drive without a FastDisk,
 * goes to the BIOS (the ROM's own answer to a reset or a geometry query is
 * the disk's).
 *
 * Observed under Windows 3.1's WIN386 (VXK.386 with device=*int13):
 * Int13_Get_Version gives EAX 030Ah, carry clear; BLOCKDEV calls none of
 * INT13's other services from Device_Init on without an INT 13h FastDisk.
 * BLOCKDEV hooks the BIOS below DOS (INT 2Fh AH=13h; Int13_Hooking_BIOS_Int
 * gets DOS's old handler in EAX and the ROM's in ECX) and calls
 * Int13_Translate_VM_Int from its V86 callback, DOS's far call to "the
 * BIOS": carry clear, the call was answered and the VM is back in DOS;
 * carry set, it goes on to the BIOS (the DDK gives the service no result:
 * the carry is w16's convention with its BLOCKDEV). A drive the BIOS does
 * not have is refused at Int13_Device_Registered (VXK under 3.1: 85h). UNVERIFIED: how 3.1's INT13 waits, and its error codes.
 * Sources: the Windows 3.1 DDK's Virtual Device Adaptation Guide (FastDisk
 * Device, Int13_Device_Registered, Int13_Translate_VM_Int,
 * Int13_Hooking_BIOS_Int, Int13_Unhooking_BIOS_Int, the BlockDev
 * structures); IBM's published INT 13h interface.
 */
#include "w16vxd.h"

void __cdecl blockdev_send(struct vregs *r);   /* int13ddb.asm: BlockDev_Send_Command */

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

#define BDC_READ    0                   /* UNVERIFIED values: blockdev.inc's */
#define BDC_WRITE   1
#define BDC_VERIFY  2
#define BDS_FIRST_ERROR 0x10

static struct bdd *drive[256];
static vu32 rom_int13;                  /* Int13_Hooking_BIOS_Int's ECX */
static struct bcb cmd;
static volatile vu32 done;
extern char int13_cplt[];
#pragma aux int13_cplt "*"

static void sti_hlt(void);
#pragma aux sti_hlt = "sti" "hlt" modify exact [];
static void cli(void);
#pragma aux cli = "cli" modify exact [];

static void vclear(void *p, vu32 n)
{
    vu8 *b = (vu8 *)p;
    while (n--) *b++ = 0;
}

/* the command's completion (BD_CB_Cmd_Cplt_Proc, interrupt time) */
void __cdecl int13_complete(struct vregs *r)
{
    (void)r;
    done = 1;
}

static vu32 bios_error(vu32 status)
{
    switch (status) {
    case 0x10: return 0x04;             /* BDS_Invalid_Sector_Number: not found */
    case 0x14: return 0x10;             /* BDS_Media_Error: bad CRC/ECC */
    case 0x16: return 0x01;             /* BDS_Invalid_Command */
    default:   return 0x20;             /* the controller */
    }
}

/**
 * @brief The BIOS has INT 13h drive d: a hard disk below 40:75h's count,
 *        a diskette within the equipment word's count.
 * @param d the drive
 * @return nonzero when installed
 */
static int drive_installed(vu32 d)
{
    if (d & 0x80) return (d & 0x7F) < *(volatile vu8 *)0x475;
    {
        vu16 eq = *(volatile vu16 *)0x410;
        return (eq & 1) && d <= ((eq >> 6) & 3);
    }
}

/**
 * @brief Returns from DOS's far call to "the BIOS's" INT 13h (pushf, call
 *        far: IP, CS, flags on the VM's stack), the answer's flags kept.
 * @param vm the VM
 * @param c  its client registers
 */
static void far_ret2(vu32 vm, struct client_regs *c)
{
    vu32 base = ((vu32 *)vm)[1];        /* CB_High_Linear */
    vu16 *sp = (vu16 *)(base + (c->ss & 0xFFFF) * 16 + (c->esp & 0xFFFF));
    c->eip = sp[0];
    c->cs = sp[1];
    c->esp = (c->esp & 0xFFFF0000u) | ((c->esp + 6) & 0xFFFF);
}

/* VM INT 13h for a drive with a FastDisk: carry clear when answered */
static int translate(vu32 vm, struct client_regs *c)
{
    vu32 ah = (c->eax >> 8) & 0xFF, n = c->eax & 0xFF, d = c->edx & 0xFF;
    vu32 cyl, head, sec, lba, lin, base;
    struct bdd *b = drive[d];
    struct vregs r;
    if (!b || (ah != 0x02 && ah != 0x03 && ah != 0x04)) return 0;
    cyl = ((c->ecx >> 8) & 0xFF) | ((c->ecx & 0xC0) << 2);
    head = (c->edx >> 8) & 0xFF;
    sec = c->ecx & 0x3F;
    if (!n || !sec || !b->heads || !b->spt || head >= b->heads || sec > b->spt) {
        c->eax = (c->eax & 0xFFFF0000u) | (n == 0 ? 0x0100 : 0x0400);
        c->eflags |= VF_CF;
        return 1;
    }
    lba = (cyl * b->heads + head) * b->spt + sec - 1;
    /* the buffer through the VM's high linear address (its memory where
     * any VM runs) */
    base = ((vu32 *)vm)[1];             /* CB_High_Linear */
    lin = base + (c->es & 0xFFFF) * 16 + (c->ebx & 0xFFFF);
    vclear(&cmd, sizeof cmd);
    cmd.command = (vu16)(ah == 0x02 ? BDC_READ : ah == 0x03 ? BDC_WRITE : BDC_VERIFY);
    cmd.status = 0xFFFF;
    cmd.cplt_proc = (vu32)int13_cplt;
    cmd.sector_lo = lba;
    cmd.count = n;
    cmd.buffer = lin;
    done = 0;
    vclear(&r, sizeof r);
    r.edi = (vu32)b;
    r.esi = (vu32)&cmd;
    blockdev_send(&r);
    while (!done) sti_hlt();
    cli();
    if (cmd.status < BDS_FIRST_ERROR) {
        c->eax = (c->eax & 0xFFFF0000u) | n;
        c->eflags &= ~VF_CF;
    } else {
        c->eax = (c->eax & 0xFFFF0000u) | (bios_error(cmd.status) << 8);
        c->eflags |= VF_CF;
    }
    return 1;
}

void __cdecl int13_service(struct vregs *r)
{
    struct bdd *b;
    switch (r->arg) {
    case 0x00:                          /* Int13_Get_Version: EAX 030Ah */
        r->eax = 0x030A;
        r->eflags &= ~VF_CF;
        return;
    case 0x01:                          /* Int13_Device_Registered: EDI the BDD */
        b = (struct bdd *)r->edi;
        if (!b || drive[b->int13] || !drive_installed(b->int13)) { r->eflags |= VF_CF; return; }
        drive[b->int13] = b;
        r->eflags &= ~VF_CF;
        return;
    case 0x02:                          /* Int13_Translate_VM_Int: EBX, EBP */
        /* (BLOCKDEV's V86 callback, DOS's call to the BIOS: answered, the
           VM goes back to DOS) */
        if (translate(r->ebx, (struct client_regs *)r->ebp)) {
            far_ret2(r->ebx, (struct client_regs *)r->ebp);
            r->eflags &= ~VF_CF;
        } else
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

void __cdecl int13_control(struct vregs *r)
{
    r->eflags &= ~VF_CF;
}
