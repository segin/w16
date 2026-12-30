/* w386.h - the start-up block w16's WIN386 loader hands to its VMM.
 *
 * Shared by the real-mode loader (16-bit, win386/ldr) and the VMM (32-bit,
 * win386/vmm). This is w16's own interface between its two halves, not a
 * Windows structure: nothing outside WIN386.EXE sees it. Layout is packed,
 * fields sized explicitly so both compilers agree.
 */
#ifndef W386_H
#define W386_H

#if defined(__386__)
typedef unsigned char  w_u8;
typedef unsigned short w_u16;
typedef unsigned int   w_u32;
#else
typedef unsigned char  w_u8;
typedef unsigned short w_u16;
typedef unsigned long  w_u32;
#endif

#define W386_MAGIC      0x36383357UL    /* "W386" */
#define W386_VMM_LIN    0x80000000UL    /* linear base of the VMM window */
#define W386_WINDOW_MAX 0x40000000UL    /* its largest size: the VMs' high
                                           linear windows start at C0000000h */
#define W386_DEVAREA    0x04000000UL    /* linear space kept after the window
                                           for device memory (_MapPhysToLinear,
                                           the VMM's page blocks): the window
                                           is at most W386_WINDOW_MAX less this */
#define W386_WINDOW_W32S 0x20000000UL   /* the window's largest size when w16's
                                           W32S device is loaded: Win32s's arena
                                           starts 16 directory entries past the
                                           window and must hold B0000000h (its
                                           system DLLs) below C0000000h
                                           (ARCHITECTURE.md 12.20) */

/* Breakpoints: ARPL (63h) bytes in the loader's code segment. In V86 mode
 * ARPL is an invalid opcode, so executing one traps to the VMM, which tells
 * them apart by linear address. Index of each: */
#define W386_BP_EXIT    0       /* the loader: leave Windows (AX = exit code) */
#define W386_BP_DPMI    1       /* the DPMI mode-switch entry (INT 2Fh 1687h) */
#define W386_BP_REFRET  2       /* end of a reflected interrupt/call from PM */
#define W386_BP_PS2CB   3       /* the PS/2 pointing device handler (INT 15h C207h) of a PM client */
#define W386_BP_IRQIRET 4       /* the IRET of a simulated hardware interrupt (VPICD's VID_IRET_Proc) */
#define W386_BP_VMEXIT  5       /* a DOS VM's program has ended (the VM stub, AX = code, CF = EXEC failed) */
#define W386_BP_VMSTART 6       /* a new DOS VM's first instruction (its VM_Init) */
#define W386_BP_INT21RET 7      /* the return of a V86 INT 21h (the VM leaves DOS: vm.c) */
#define W386_BP_FIRSTFREE 8     /* real-mode callbacks and V86 API entries */
#define W386_BP_V86API  8       /* 8..: the VxDs' V86 API entries (INT 2Fh 1684h in V86 mode) */
#define W386_NV86API    16
#define W386_BP_XMS     24      /* the DOS VMs' XMS driver entry (INT 2Fh 4310h: v86mmgr.c) */
#define W386_BP_NOEMS   25      /* a DOS VM's INT 67h when it has no EMS: an IRET (v86mmgr.c) */
#define W386_BP_INT13RET 27     /* the return of a V86 INT 13h (the critical section ends: vm.c) */
#define W386_BP_CWVR    28      /* a V86 interrupt's return a device asked to hear of (Call_When_VM_Returns) */
#define W386_BP_V86CB   32      /* 32..63: V86 callbacks (Allocate_V86_Call_Back) */
#define W386_NV86CB     32
/* the DPMI host's real-mode entries besides the mode switch, one byte for
 * all: which is reached tells the segment, info->ldr_cs - 1 - n (dpmi.c) */
#define W386_BP_DPMIRM  26
#define W386_DPMIRM_RAW  0      /* 0306h: real to protected mode */
#define W386_DPMIRM_SAVE 1      /* 0305h: save/restore state (a far return) */
#define W386_DPMIRM_TERM 2      /* a DOS VM's client's PSP terminate address (dpmi.c) */
#define W386_DPMIRM_CB   3      /* 3..: the real-mode callbacks (0303h) */

/* exit_code when the VMM ended Windows for an error, at any time, with its
 * message (CR LF lines) in the fatal_lin buffer; ret_ss is 0 then, and the
 * loader goes on in fatal_exit, on a stack of its own */
#define W386_FATAL      0xFFFF
#define W386_FATAL_SIZE 512
#define W386_REFSTK_SIZE 8192   /* the V86 stack for interrupts reflected from PM */

#pragma pack(1)
struct w386_info {
    w_u32 magic;
    w_u32 xms_phys;     /* physical address of the locked XMS block */
    w_u32 xms_size;     /* its size in bytes */
    w_u32 pt_count;     /* page tables mapping the window (4 MB each) */
    w_u32 img_off;      /* the VMM image's offset in the window */
    w_u32 img_size;     /* bytes, page aligned */
    w_u32 entry_lin;    /* linear address of the VMM entry */
    w_u32 info_lin;     /* linear address of this block */
    w_u16 ldr_cs;       /* the loader's code segment (real mode) */
    w_u16 ldr_ds;       /* its data segment */
    w_u16 v86_ip, v86_cs, v86_sp, v86_ss;   /* where the System VM starts */
    w_u16 v86_ds, v86_es;
    w_u32 v86_flags;
    w_u16 bp_off;       /* breakpoint table: ldr_cs:bp_off, bp_count bytes */
    w_u16 bp_count;
    w_u16 rm_tramp;     /* offset in ldr_cs of the return-to-real-mode code */
    w_u16 refstk_seg;   /* the V86 stack for interrupts reflected from PM */
    w_u16 refstk_top;
    w_u16 psp;          /* the loader's PSP */
    w_u16 exit_code;    /* set by the VMM when Windows ends */
    w_u16 ret_ss, ret_sp;  /* V86 stack at the exit breakpoint */
    w_u32 conv_free;    /* free conventional memory when the VMM started */
    w_u8  pic1_base, pic2_base;     /* real-mode PIC bases (08h, 70h) */
    w_u32 log_port;     /* serial port for the VMM's trace (0: none) */
    w_u32 mem_kb;       /* extended memory reported by XMS (KB) */
    w_u16 pmbp_off;     /* PM breakpoints: HLT bytes at ldr_ds:pmbp_off */
    w_u16 pmbp_count;
    w_u32 sda_lin;      /* DOS swappable data area (current PSP at +10h) */
    w_u16 xbuf_seg;     /* transfer buffer for DOS calls from PM (real mode) */
    w_u16 xbuf_size;    /* bytes */
    w_u32 trace;        /* SYSTEM.INI [w16] vmmtrace=1: detailed VMM trace */
    w_u32 vxd_count;    /* VxDs loaded after the VMM (SYSTEM.INI [386Enh]) */
    w_u32 vxd_list;     /* window offset of their DDBs' linear addresses, then their images' starts, then
                           their reference data (each one's real-mode initialisation's EDX) */
    w_u32 tail_lin;     /* WIN386's command tail (PSP:80h), linear */
    w_u32 fatal_lin;    /* a W386_FATAL_SIZE buffer of the loader's: the VMM's fatal message */
    w_u16 vmstub_off;   /* ldr_cs:vmstub_off: a new DOS VM's first code (EXECs its program) */
    w_u16 sda_size;     /* bytes of DOS's swappable data area (INT 21h 5D06h) */
    w_u16 free_mcb;     /* the first free memory arena after the loader's block (its MCB) */
    w_u16 mem_top;      /* the segment above conventional memory (BIOS 40:13h) */
    /* SYSTEM.INI [386Enh] scheduling (Control Panel's 386 Enhanced):
       WinTimeslice=fg,bg (100,50), MinTimeslice in ms (20), WinExclusive
       (0) */
    w_u16 win_fg, win_bg;
    w_u16 min_slice;
    w_u16 win_exclusive;
    w_u16 vmclose_off;  /* ldr_cs:vmclose_off: ends a DOS VM's program (INT 21h 4CFFh) */
    w_u16 hlt_stock;    /* SYSTEM.INI [w16] V86HltYield=0: a V86 HLT keeps the slice (stock 3.1) */
    /* V86MMGR (v86mmgr.c): the DOS VMs' EMS page frame (a segment; 0: no
       EMS in the VMs), [386Enh] EMMSize in KB (0: none given), and the
       HMA's owner when Windows started (1: in use) */
    w_u16 ems_frame;
    w_u16 hma_used;
    w_u16 dos_high;     /* A20 on when Windows started (XMS 07h): the VMs' A20 stays on */
    w_u32 ems_size;
    /* VDMAD (win386/vxd/vdmad.c): SYSTEM.INI [386Enh] DMABufferSize in
       KB, and with DMABufferIn1MB the buffer the loader took in
       conventional memory (a segment, 0: none; dma_buf_kb of it) */
    w_u16 dma_buf_kb;
    w_u16 dma_buf_seg;
    /* SYSTEM.INI's text (the loader's copy, in its own memory: shared by
       every VM) for the VMM's profile services during initialisation */
    w_u32 ini_lin;
    w_u32 ini_len;
    /* the paging file (win386/ldr/swap.c, win386/vmm/pager.c): its DOS
       handle in the loader's PSP (FFFFh: none), its size in pages (0:
       none), PageSwap's pager type (1 none, 2 MS-DOS), the size it is
       made with in pages; [386Enh] PageOverCommit (1-20, default 4) */
    w_u16 swap_handle;
    w_u16 swap_type;
    w_u32 swap_pages;
    w_u32 swap_initial;
    w_u16 overcommit;
    /* DOS's current directory structure (INT 21h 52h: the list of lists'
       pointer at +16h, LASTDRIVE at +21h), instance data: each VM has
       current directories of its own (vm.c) */
    w_u32 cds_lin;
    w_u32 cds_size;
    w_u32 cds_live;     /* DOS answers INT 21h 47h from it (else: vm.c vm_dos_cwd) */
    /* the BIOS's configuration table (INT 15h AH=C0h; linear, 0: none),
       for Get_Machine_Info */
    w_u32 rom_cfg_lin;
    /* BLOCKDEV's real-mode initialisation (bd_rm_probe, ldr.c): bit 0
       SMARTDrive 3 or later double-buffers, bit 1 DOS has INT 2Fh AH=13h;
       its Sys_Critical_Init gets it in EDX */
    w_u32 bd_rm_flags;
    /* DOS's OEM number (INT 21h AH=30h: BH), Get_Machine_Info's BH, and in
       the high word DOS's version, the major one above: its AX */
    w_u32 dos_oem;
    /* for the VMM's start-up information services (the VMM services
       spec, B5h-BAh): WIN386.EXE's directory and SYSTEM.INI's, each with
       its trailing backslash (linear, NUL ended); the loader's
       environment segment (PSP:2Ch); INT 21h's and 2Fh's vectors as
       Windows found them (seg:off) */
    w_u32 exec_dir_lin;
    w_u32 cfg_dir_lin;
    w_u16 env_seg;
    w_u16 pad_env;
    w_u32 dos_int21;
    w_u32 dos_int2f;
    /* the Windows version WIN386 is (030Ah; 030Bh for Windows for
       Workgroups 3.11, whose SYSTEM.INI loads ifsmgr.386): what the
       real-mode initialisations get in AX and Get_VMM_Version answers */
    w_u32 win_ver;
    /* what DOS's resident programs answered INT 2Fh 1605h with in ES:BX (the
       DDK's Win386_Startup_Info_Struc chain; seg:off, 0: none): their
       instance data (vm.c) */
    w_u32 startup_info;
    /* where the chain of DOS's system file tables ends (the last one's
       next pointer; linear, 0 unknown): instance data */
    w_u32 sft_end_lin;
    w_u8  fatal_busy;   /* with W386_FATAL: MS-DOS was busy, it must not be called again */
};
#pragma pack()

#endif
