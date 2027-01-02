/* vxd.c - w16 VMM: the virtual devices (ARCHITECTURE.md 12.7). The VxDs
 * the loader placed after the VMM (SYSTEM.INI [386Enh]), their control
 * messages in init order, and the VxD dynamic links (INT 20h) to the
 * services of the VMM and of the devices.
 *
 * Sources: the Windows 3.1 DDK's Virtual Device Adaptation Guide
 * (.tools/docs/vdag31: Declare_Virtual_Device, the control messages,
 * VMMcall/VxDcall, Get_VMM_Version and the VM handle services,
 * Client_Reg_Struc, the control block); the message numbers, their order,
 * their registers and the services' results observed under Windows 3.1
 * with VXP.386 (tests/vxd/vxp.asm, tests/vxpprobe.sh):
 *   Sys_Critical_Init 0, Device_Init 1, Init_Complete 2, Sys_VM_Init 3
 *   (EBX the System VM's handle, ESI the command tail: a length byte and
 *   WIN386's tail), then Begin_PM_App 15h when KRNL386 enters protected
 *   mode (EDX 0 for a 16-bit client, EDI an application control block),
 *   End_PM_App 16h when it ends (EDI the same), Sys_VM_Terminate 4,
 *   System_Exit 5, Sys_Critical_Exit 6 at exit;
 *   Get_VMM_Version AX=030Ah ECX=0; Get_Cur_VM_Handle and
 *   Get_Sys_VM_Handle the same handle; the control block starts with the
 *   status (0), the high linear address, the client register pointer and
 *   the VM ID (1).
 */
#include "vmm.h"

#pragma pack(1)
struct ddb {
    u32 next;
    u16 sdk_version, device_id;
    u8 major, minor;
    u16 flags;
    char name[8];
    u32 init_order, control, v86_api, pm_api, v86_csip, pm_csip, ref_data;
    u32 svc_table, svc_count;
};

#pragma pack()

extern struct ddb VMM_DDB;
#pragma aux VMM_DDB "*"           /* ddb.asm: no C decoration */
u32 __cdecl vxd_control(u32 proc, u32 msg, u32 ebx, u32 esi, u32 edx, u32 edi, u32 ebp);
extern u8 svc_common[];


#define VMM_SERVICES        242     /* Windows 3.1's VMM (docs/win386-vxds.md) */

static struct ddb **devs;           /* in init order */
static struct ddb *find_dev(u32 id);
static u32 ndevs;
#define sys_cb (sysvm.cb)
#define sys_client (sysvm.client)
static u8 *sys_acb;                 /* the application control block (Begin_PM_App) */
static int sys_vm_init_sent;        /* Set_PM_Int_Vector: the defaults' time is over */
static u32 *vmm_slots;              /* the VMM's service table: stub addresses */
void svc_ret8(void);                    /* vmmasm.asm: Queue_Debug_String's RET 8 */
void svc_8f(void);                      /* vmmasm.asm: Exec_VxD_Int's stub (RET 4) */
static void svc_unknown(u32 dev, u32 svc, struct svcregs *s);

/* the VMM's service names, by number (the DDK's Virtual Device
 * Adaptation Guide; the numbers as Ralf Brown's Interrupt List release 61
 * gives them, docs/win386-services.md), for the messages below; "" for
 * the debugging services E1h-E7h, whose numbers are UNVERIFIED */
static const char *const vmm_names[VMM_SERVICES] = {
    "Get_VMM_Version", "Get_Cur_VM_Handle", "Test_Cur_VM_Handle",
    "Get_Sys_VM_Handle", "Test_Sys_VM_Handle", "Validate_VM_Handle",
    "Get_VMM_Reenter_Count", "Begin_Reentrant_Execution",
    "End_Reentrant_Execution", "Install_V86_Break_Point",
    "Remove_V86_Break_Point", "Allocate_V86_Call_Back",
    "Allocate_PM_Call_Back", "Call_When_VM_Returns", "Schedule_Global_Event",
    "Schedule_VM_Event", "Call_Global_Event", "Call_VM_Event",
    "Cancel_Global_Event", "Cancel_VM_Event", "Call_Priority_VM_Event",
    "Cancel_Priority_VM_Event", "Get_NMI_Handler_Addr",
    "Set_NMI_Handler_Addr", "Hook_NMI_Event", "Call_When_VM_Ints_Enabled",
    "Enable_VM_Ints", "Disable_VM_Ints", "Map_Flat", "Map_Lin_To_VM_Addr",
    "Adjust_Exec_Priority", "Begin_Critical_Section", "End_Critical_Section",
    "End_Crit_And_Suspend", "Claim_Critical_Section",
    "Release_Critical_Section", "Call_When_Not_Critical", "Create_Semaphore",
    "Destroy_Semaphore", "Wait_Semaphore", "Signal_Semaphore",
    "Get_Crit_Section_Status", "Call_When_Task_Switched", "Suspend_VM",
    "Resume_VM", "No_Fail_Resume_VM", "Nuke_VM", "Crash_Cur_VM",
    "Get_Execution_Focus", "Set_Execution_Focus", "Get_Time_Slice_Priority",
    "Set_Time_Slice_Priority", "Get_Time_Slice_Granularity",
    "Set_Time_Slice_Granularity", "Get_Time_Slice_Info",
    "Adjust_Execution_Time", "Release_Time_Slice", "Wake_Up_VM",
    "Call_When_Idle", "Get_Next_VM_Handle", "Set_Global_Time_Out",
    "Set_VM_Time_Out", "Cancel_Time_Out", "Get_System_Time",
    "Get_VM_Exec_Time", "Hook_V86_Int_Chain", "Get_V86_Int_Vector",
    "Set_V86_Int_Vector", "Get_PM_Int_Vector", "Set_PM_Int_Vector",
    "Simulate_Int", "Simulate_Iret", "Simulate_Far_Call", "Simulate_Far_Jmp",
    "Simulate_Far_Ret", "Simulate_Far_Ret_N", "Build_Int_Stack_Frame",
    "Simulate_Push", "Simulate_Pop", "_HeapAllocate", "_HeapReAllocate",
    "_HeapFree", "_HeapGetSize", "_PageAllocate", "_PageReAllocate",
    "_PageFree", "_PageLock", "_PageUnLock", "_PageGetSizeAddr",
    "_PageGetAllocInfo", "_GetFreePageCount", "_GetSysPageCount",
    "_GetVMPgCount", "_MapIntoV86", "_PhysIntoV86", "_TestGlobalV86Mem",
    "_ModifyPageBits", "_CopyPageTable", "_LinMapIntoV86", "_LinPageLock",
    "_LinPageUnLock", "_SetResetV86Pageable", "_GetV86PageableArray",
    "_PageCheckLinRange", "_PageOutDirtyPages", "_PageDiscardPages",
    "_GetNulPageHandle", "_GetFirstV86Page", "_MapPhysToLinear",
    "_GetAppFlatDSAlias", "_SelectorMapFlat", "_GetDemandPageInfo",
    "_GetSetPageOutCount", "Hook_V86_Page", "_Assign_Device_V86_Pages",
    "_DeAssign_Device_V86_Pages", "_Get_Device_V86_Pages_Array",
    "_SetNULPageAddr", "_Allocate_GDT_Selector", "_Free_GDT_Selector",
    "_Allocate_LDT_Selector", "_Free_LDT_Selector", "_BuildDescriptorDWORDs",
    "_GetDescriptor", "_SetDescriptor", "_MMGR_Toggle_HMA",
    "Get_Fault_Hook_Addrs", "Hook_V86_Fault", "Hook_PM_Fault",
    "Hook_VMM_Fault", "Begin_Nest_V86_Exec", "Begin_Nest_Exec", "Exec_Int",
    "Resume_Exec", "End_Nest_Exec", "Allocate_PM_App_CB_Area",
    "Get_Cur_PM_App_CB", "Set_V86_Exec_Mode", "Set_PM_Exec_Mode",
    "Begin_Use_Locked_PM_Stack", "End_Use_Locked_PM_Stack",
    "Save_Client_State", "Restore_Client_State", "Exec_VxD_Int",
    "Hook_Device_Service", "Hook_Device_V86_API", "Hook_Device_PM_API",
    "System_Control", "Simulate_IO", "Install_Mult_IO_Handlers",
    "Install_IO_Handler", "Enable_Global_Trapping", "Enable_Local_Trapping",
    "Disable_Global_Trapping", "Disable_Local_Trapping", "List_Create",
    "List_Destroy", "List_Allocate", "List_Attach", "List_Attach_Tail",
    "List_Insert", "List_Remove", "List_Deallocate", "List_Get_First",
    "List_Get_Next", "List_Remove_First", "_AddInstanceItem",
    "_Allocate_Device_CB_Area", "_Allocate_Global_V86_Data_Area",
    "_Allocate_Temp_V86_Data_Area", "_Free_Temp_V86_Data_Area",
    "Get_Profile_Decimal_Int", "Convert_Decimal_String",
    "Get_Profile_Fixed_Point", "Convert_Fixed_Point_String",
    "Get_Profile_Hex_Int", "Convert_Hex_String", "Get_Profile_Boolean",
    "Convert_Boolean_String", "Get_Profile_String", "Get_Next_Profile_String",
    "Get_Environment_String", "Get_Exec_Path", "Get_Config_Directory",
    "OpenFile", "Get_PSP_Segment", "GetDOSVectors", "Get_Machine_Info",
    "GetSet_HMA_Info", "Set_System_Exit_Code", "Fatal_Error_Handler",
    "Fatal_Memory_Error", "Update_System_Clock", "Test_Debug_Installed",
    "Out_Debug_String", "Out_Debug_Chr", "In_Debug_Chr",
    "Debug_Convert_Hex_Binary", "Debug_Convert_Hex_Decimal",
    "Debug_Test_Valid_Handle", "Validate_Client_Ptr", "Test_Reenter",
    "Queue_Debug_String", "Log_Proc_Call", "Debug_Test_Cur_VM",
    "Get_PM_Int_Type", "Set_PM_Int_Type", "Get_Last_Updated_System_Time",
    "Get_Last_Updated_VM_Exec_Time", "Test_DBCS_Lead_Byte",
    "_AddFreePhysPage", "_PageResetHandlePAddr", "_SetLastV86Page",
    "_GetLastV86Page", "_MapFreePhysReg", "_UnmapFreePhysReg",
    "_XchgFreePhysReg", "_SetFreePhysRegCalBk", "Get_Next_Arena",
    "Get_Name_Of_Ugly_TSR", "Get_Debug_Options", "Set_Physical_HMA_Alias",
    "_GetGlblRng0V86IntBase", "_Add_Global_V86_Data_Area",
    "GetSetDetailedVMError", "", "", "", "", "", "", "", "Locate_Byte_In_ROM",
    "Hook_Invalid_Page_Fault", "Unhook_Invalid_Page_Fault",
    "Set_Delete_On_Exit_File", "Close_VM", "Enable_Touch_1st_Meg",
    "Disable_Touch_1st_Meg", "Install_Exception_Handler",
    "Remove_Exception_Handler", "Get_Crit_Status_No_Block",
};

const char *vmm_svc_name(u32 svc)
{
    return svc < VMM_SERVICES && *vmm_names[svc] ? vmm_names[svc] : "?";
}

/* the device whose image holds a ring-0 address (the loader's list of the
 * images' starts, in load order: ARCHITECTURE.md 12.7); the VMM's own
 * below the first. For the messages about a caller */
static void dev_name(char *out, const struct ddb *d)
{
    int i;
    for (i = 0; i < 8 && d->name[i] && d->name[i] != ' '; i++) out[i] = d->name[i];
    out[i] = 0;
}

const char *vxd_owner(u32 addr)
{
    static char nm[9];
    u32 *list = (u32 *)(W386_VMM_LIN + info->vxd_list), *base = list + info->vxd_count, i, best = ~0u;
    for (i = 0; i < info->vxd_count; i++)
        if (base[i] <= addr && (best == ~0u || base[i] >= base[best])) best = i;
    if (best == ~0u) return "VMM";
    dev_name(nm, (const struct ddb *)list[best]);
    return nm;
}

u32 vm_handle(void)
{
    return VMH(cur_vm);
}

/* a stub per service: PUSH id; JMP svc_common */
static u32 *make_slots(u32 dev, u32 n)
{
    u32 *slots = kmalloc(n * 4), i;
    u8 *code = kmalloc(n * 10);
    if (!slots || !code) panic("no memory for a service table");
    for (i = 0; i < n; i++) {
        u8 *c = code + i * 10;
        c[0] = 0x68;
        *(u32 *)(c + 1) = (dev << 16) | i;
        c[5] = 0xE9;
        *(u32 *)(c + 6) = (u32)svc_common - (u32)(c + 10);
        slots[i] = (u32)c;
    }
    return slots;
}

/* CB_VM_Status's VMStat_PM_Exec: the mode of the client registers that
 * devices get. It was kept from the state saved at the last task switch,
 * which can be of the other mode: an API procedure that asks it how to read
 * the caller's pointers (WSOCK.386, Map_Flat's users) took selectors for
 * segments now and then */
void vxd_exec_mode(void)
{
    if (cur_vm->pm && !(cur_vm->client->eflags & EFL_VM)) cur_vm->cb->status |= 0x20;
    else cur_vm->cb->status &= ~0x20u;
}

static void client_fill(struct client_regs *c, struct cregs *r)
{
    if (!r) return;
    c->edi = r->edi; c->esi = r->esi; c->ebp = r->ebp; c->ebx = r->ebx;
    c->edx = r->edx; c->ecx = r->ecx; c->eax = r->eax;
    c->eip = r->eip; c->cs = (u16)r->cs; c->eflags = r->eflags; c->esp = r->esp;
    c->ss = (u16)r->ss; c->es = (u16)r->es; c->ds = (u16)r->ds;
    c->fs = (u16)r->fs; c->gs = (u16)r->gs;
    if (c == cur_vm->client) vxd_exec_mode();
}

/* a control message about VM v to every device, in init order (EBX v's
 * handle, EBP its client registers); nonzero if one refused (carry) */
u32 vxd_send(u32 msg, struct vm *v, u32 edx, u32 esi, u32 edi)
{
    u32 i, cf = 0;
    for (i = 0; i < ndevs; i++) {
        if (!devs[i] || !devs[i]->control) continue;
        if (vxd_control(devs[i]->control, msg, VMH(v), esi, edx, edi, (u32)v->client)) cf = 1;
    }
    if (msg == SET_DEVICE_FOCUS && (edx == 0 || edx == 0x000A)) vdd_focus(v);
    return cf;
}

/* the same in the reverse of the init order (UNVERIFIED which messages
 * Windows 3.1 sends so) */
void vxd_send_rev(u32 msg, struct vm *v, u32 edx, u32 esi, u32 edi)
{
    u32 i;
    for (i = ndevs; i-- > 0; ) {
        if (!devs[i] || !devs[i]->control) continue;
        vxd_control(devs[i]->control, msg, VMH(v), esi, edx, edi, (u32)v->client);
    }
}

static u32 crit_init_done;               /* every device's Sys_Critical_Init done (vxd_link) */

/* send msg to every device, in init order (rev: the reverse); a device
 * that fails an init message (carry) is dropped */
#define NBUILTIN 6
static u32 step_init;                   /* [w16] vmmtrace=4: step outside devices' Device_Init */
u32 vxd_step_on;                        /* (vmmasm.asm: TF set for the control call) */
static u32 step_lo, step_hi, step_n;

static char *prof_find(const char *sec, const char *key, char *from);
static int lc(int c);
static int prof_word_(const char *v, const char *w);

/* vmmtrace=4's device: [w16] stepdev=NAME (its DDB name, without case),
   W32S when none is given */
static int step_dev_is(const char *name)
{
    const char *w = prof_find("w16", "stepdev", NULL);
    u32 k;
    if (!w || !*w) w = "W32S";
    for (k = 0; k < 8 && w[k] && w[k] != ' ' && w[k] != '\t' && w[k] != ';'; k++)
        if (lc(w[k]) != lc(name[k])) return 0;
    return k == 8 || name[k] == ' ';
}

/* a loaded device's reference data: its real-mode initialisation's EDX
   (the loader's list: DDBs, images' starts, reference data), which its
   Sys_Critical_Init gets in EDX (the DDK) */
static u32 ref_of(struct ddb *d)
{
    u32 *list = (u32 *)(W386_VMM_LIN + info->vxd_list), i;
    if (!info->vxd_list) return 0;
    for (i = 0; i < info->vxd_count; i++)
        if (list[i] == (u32)d) return list[2 * info->vxd_count + i];
    return 0;
}

static void broadcast(u32 msg, u32 esi, u32 edx, u32 edi, int rev)
{
    u32 i, j, fail;
    for (j = 0; j < ndevs; j++) {
        i = rev ? ndevs - 1 - j : j;
        if (!devs[i] || !devs[i]->control) continue;
        if (step_init && msg == DEVICE_INIT && step_dev_is(devs[i]->name)) {   /* (Win32s's by default: 12.18) */
            /* (the device's own code: around its control procedure) */
            step_lo = devs[i]->control > 0x10000 ? devs[i]->control - 0x10000 : 0;
            step_hi = devs[i]->control + 0x10000;
            step_n = 0;
            trace("VMM: stepping %c%c%c%c's Device_Init at %x\n", devs[i]->name[0], devs[i]->name[1],
                  devs[i]->name[2], devs[i]->name[3], devs[i]->control);
            vxd_step_on = 1;
        }
        if (info->trace && msg <= INIT_COMPLETE)
            /* (with vmmtrace: which device each start-up message is with,
               so a device that never returns is named) */
            trace("VMM: message %x to %c%c%c%c%c%c%c%c\n", msg, devs[i]->name[0], devs[i]->name[1],
                  devs[i]->name[2], devs[i]->name[3], devs[i]->name[4], devs[i]->name[5], devs[i]->name[6],
                  devs[i]->name[7]);
        /* the reference data (the real-mode initialisation's EDX) in
           EDX at each of the three start-up messages, and in the DDB
           (+2Ch) from the first on (the VMM's initialisation
           specification, 2.2-2.3; w16's own devices keep a link of their
           own there and have none). WfW 3.11's VSHARE.386 finds DOS's
           data segment so at its Device_Init: given none, it walked a
           chain of SFTs that was not DOS's and never ended. BLOCKDEV's
           Sys_Critical_Init gets its real-mode initialisation's flags
           (the loader's bd_rm_probe) */
        if (msg == SYS_CRITICAL_INIT && ref_of(devs[i]))
            devs[i]->ref_data = ref_of(devs[i]);
        /* (interrupts on but for the first message and the last: VXF) */
        sti_target = devs[i]->control;
        fail = vxd_control(msg == SYS_CRITICAL_INIT || msg == SYS_CRITICAL_EXIT || vxd_step_on ? devs[i]->control : (u32)vmm_sti_call, msg, (u32)sys_cb, esi,
                           msg == SYS_CRITICAL_INIT && devs[i]->device_id == 0x10 ? info->bd_rm_flags
                           : msg <= INIT_COMPLETE ? ref_of(devs[i]) : edx,
                           edi, (u32)sys_client);
        if (info->trace && msg == SYS_CRITICAL_INIT && ref_of(devs[i]))
            trace("VMM: %c%c%c%c%c%c%c%c's reference data %x\n", devs[i]->name[0], devs[i]->name[1],
                  devs[i]->name[2], devs[i]->name[3], devs[i]->name[4], devs[i]->name[5], devs[i]->name[6],
                  devs[i]->name[7], ref_of(devs[i]));
        vxd_step_on = 0;
        if (fail && msg <= INIT_COMPLETE) {
            trace("VMM: device %c%c%c%c%c%c%c%c failed message %x: not loaded\n",
                  devs[i]->name[0], devs[i]->name[1], devs[i]->name[2], devs[i]->name[3],
                  devs[i]->name[4], devs[i]->name[5], devs[i]->name[6], devs[i]->name[7], msg);
            devs[i] = 0;
        }
    }
}

/* w16's own VTD (device 0005h, init order 14000000h, 8 services: docs/
 * win386-vxds.md). Its services as Windows 3.1's answered VXP:
 * VTD_Get_Version AX=030Ah, the fastest period 1 ms in EBX, the slowest
 * 54 ms (36h) in ECX; VTD_Get_Interrupt_Period 54 ms. */

static void vtd_init(void);
/* w16's VDD (vdd.c, in this module): its DDB for other devices' dynamic
 * links (Windows 3.1's: "VDD", 000Ah, 2.00, init order 28000000h, 14
 * services); its control messages come from vxd_send (vdd_focus) */
/* w16's V86MMGR (v86mmgr.c): Windows 3.1's "V86MMGR", 0006h, 1.00, init
 * order A0000000h, 21 services */
static struct ddb v86mm_ddb = {
    0, 0x030A, 0x0006, 1, 0, 0, { 'V', '8', '6', 'M', 'M', 'G', 'R', ' ' },
    0xA0000000, 0, 0, 0, 0, 0, 0, 0, 21
};
static struct ddb vdd_ddb = {
    0, 0x030A, 0x000A, 2, 0, 0, { 'V', 'D', 'D', ' ', ' ', ' ', ' ', ' ' },
    0x28000000, 0, 0, 0, 0, 0, 0, 0, 14
};
/* w16's SHELL (shell.c) for other devices' links: Windows 3.1's "SHELL",
 * 0017h, init order B0000000h, 6 services (its API is vxdapi.c's) */
static struct ddb shell_ddb = {
    0, 0x030A, 0x0017, 3, 0, 0, { 'S', 'H', 'E', 'L', 'L', ' ', ' ', ' ' },
    0xB0000000, 0, 0, 0, 0, 0, 0, 0, 6
};
/* PageSwap (pager.c): Windows 3.1's "PageSwap", 0007h, 2.10, init order
 * 1C000000h, 7 services (the DDK documents the first three) */
static struct ddb pageswap_ddb = {
    0, 0x030A, 0x0007, 2, 10, 0, { 'P', 'a', 'g', 'e', 'S', 'w', 'a', 'p' },
    0x1C000000, 0, 0, 0, 0, 0, 0, 0, 7
};
/* DOSMGR for other devices' links: Windows 3.1's "DOSMGR", 0015h, init
 * order 58000000h; its work is vm.c's. Here: Get_Version and
 * DOSMGR_Get_DOS_Crit_Status (VNETBIOS asks it); the others fail as those
 * of a device that is not there do */
static struct ddb dosmgr_ddb = {
    0, 0x030A, 0x0015, 3, 10, 0, { 'D', 'O', 'S', 'M', 'G', 'R', ' ', ' ' },
    0x58000000, 0, 0, 0, 0, 0, 0, 0, 12
};
/** @brief DOSMGR's services. */
static void dosmgr_service(u32 svc, struct svcregs *s)
{
    switch (svc) {
    case 0x00:
        s->eax = 0x030A;
        return;
    case 0x08:                          /* DOSMGR_Get_DOS_Crit_Status: ZF clear while DOS is busy */
        if (cur_vm->crit || cur_vm->indos || cur_vm->ndos) s->eflags &= ~EFL_ZF;
        else s->eflags |= EFL_ZF;
        return;
    }
    trace("VMM: DOSMGR service %x is not implemented (called by %s at %x)\n", svc,
          vxd_owner(*(u32 *)(s + 1)), *(u32 *)(s + 1));
    s->eax = 0;
    s->eflags |= EFL_CF;
}
static struct ddb vtd_ddb = {
    0, 0x030A, 0x0005, 3, 10, 0, { 'V', 'T', 'D', ' ', ' ', ' ', ' ', ' ' },
    0x14000000, 0, 0, 0, 0, 0, 0, 0, 8
};
#define VTD_FASTEST 1
#define VTD_SLOWEST 0x36
static u32 vtd_min_period = VTD_SLOWEST;   /* the shortest one asked for */
static u32 vtd_requests[16], vtd_nreq;

/* VTD takes IRQ 0 through VPICD (VPICD_Virtualize_IRQ, then
 * VPICD_Physically_Unmask: the ticks keep coming whatever the VM masks),
 * ends each tick on the hardware at once (VPICD_Phys_EOI) and passes it
 * to the VMs whose own timer has run out (VPICD_Set_Int_Request); a VM's
 * EOI clears its request (VID_EOI_Proc).
 *
 * The 8254's channel 0 is virtual (ARCHITECTURE.md 12.14): ports 40h and
 * 43h are trapped (as Windows 3.1's VTD has them: VSD's probe could not
 * install a handler there, 12.8), each VM programs a timer of its own
 * (struct vtimer: the BIOS's 65536 counts, mode 3, until it writes one),
 * and the real channel 0 runs at the shortest period anyone needs: a
 * VM's timer or a device's VTD_Begin_Min_Int_Period. Each real interrupt
 * adds its counts to every VM's timer and to the system time, and a VM
 * gets a tick when its own period is over (one request at most: a VM
 * that has not taken the last loses the next, UNVERIFIED what Windows
 * 3.1 does). A read of port 40h gives the VM its own counter. Channels 1
 * and 2 (43h's control words for them, the speaker's 42h) go to the
 * hardware. Before, the ports were the hardware's: w16's TIMER.DRV set
 * the real timer to 1 ms, the VMM counted every interrupt as 54.9 ms
 * (time-outs, VPICD's IRET time-outs, the scheduler's slices all 55
 * times too fast), and a device's VTD_Begin_Min_Int_Period changed
 * nothing: Windows 3.1's VTDAPI.386, whose events are VMM time-outs, then
 * called them at most every 55 ms. */
extern u8 vtd_hw_entry[], vtd_eoi_entry[];
static struct vid vtd_vid;
static u32 vtd_irq;                     /* VPICD's handle */
#define PIT_HZ      1193182u            /* the 8254's input clock */
static u32 phys_count = 65536;          /* the real channel 0's period (counts) */
static u32 phys_ms = VTD_SLOWEST;       /* that in ms for VTD_Get_Interrupt_Period */
static u32 phys_skip;                   /* the next interrupt belongs to the old period */
static u32 tot_lo, tot_hi;              /* counts since the start (VTD_Get_Real_Time) */
static u32 sched_acc;                   /* counts toward the scheduler's next 54.9 ms */

static u32 svc_slot(u32 dev, u32 svc)
{
    struct ddb *d = find_dev(dev);
    if (!d || !d->svc_table || svc >= d->svc_count) return 0;
    return *(u32 *)(d->svc_table + svc * 4);
}

static u32 phys_elapsed(void);
/**
 * @brief The timer's 1.19 MHz clocks since Windows started.
 * @param hi the count's high dword
 * @return its low dword
 */
u32 vtd_clocks(u32 *hi)
{
    u32 e = phys_elapsed(), lo = tot_lo + e;
    *hi = tot_hi + (lo < e);
    return lo;
}

/* Release_Time_Slice called through the VMM's service table, so that a
 * device that hooked it (Hook_Device_Service) sees the call */
void vxd_release_time_slice(void)
{
    struct svcregs s;
    memset(&s, 0, sizeof(s));
    s.ebx = VMH(cur_vm);
    vmm_call_proc(vmm_slots[0x38], &s);
}

/* a device's service from the VMM's C code; 0 if it is not there */
int vxd_service_call(u32 dev, u32 svc, struct svcregs *s)
{
    u32 slot = svc_slot(dev, svc);
    if (!slot) return 0;
    vmm_call_proc(slot, s);
    return 1;
}

static struct ddb *vpicd_dev;

static void vpicd_call(u32 svc, u32 eax, u32 ebx)
{
    struct svcregs s;
    u32 slot;
    if (!vpicd_dev) vpicd_dev = find_dev(3);
    if (!vpicd_dev || !vpicd_dev->svc_table || svc >= vpicd_dev->svc_count) return;
    slot = *(u32 *)(vpicd_dev->svc_table + svc * 4);
    memset(&s, 0, sizeof(s));
    s.eax = eax;
    s.ebx = ebx;
    vmm_call_proc(slot, &s);
}

/* ---- the VMM's time-outs (Set_Global_Time_Out, Cancel_Time_Out; the
 * DDK's descriptions), looked at on every real timer interrupt (every
 * millisecond while someone has asked for VTD_Begin_Min_Int_Period 1);
 * the callback gets EBX the current VM, ECX the milliseconds since it was
 * due, EDX its reference data, EBP the client registers ---- */
struct tmo { struct tmo *next; u32 magic, due, proc, ref, tick; };
static u32 tmo_ticks;                       /* real timer interrupts so far */
#define TMO_MAGIC 0x4F4D4954u               /* "TIMO" */
static struct tmo *tmos;
static u32 sys_ms, sys_frac;                /* time since start: ms, and counts x 1000 */
u32 hb_tmo_set, hb_tmo_run, hb_ev_q, hb_ev_run, hb_nest;

static void tmo_tick(void)
{
    struct tmo **pp, *t;
    struct svcregs s;
    /* EBP the client registers: the state the tick interrupted (the
     * trap's, when it came from the VM), the VM's own put back after.
     * Before, they were whatever the VM's block last held (another trap's,
     * a device call's): a callback's Begin_Nest_Exec took a stale mode
     * and DS from there (an outside audit, H10). What a callback changes
     * there does not reach the interrupted state (as before) */
    struct cregs *tr = vmm_trap_state(NULL);
    struct client_regs *c = cur_vm->client, outer;
    vmm_trap_state(tr);
    tmo_ticks++;
    vm_events_late(sys_ms);
    if (!tmos) return;
    outer = *c;
    for (pp = &tmos; (t = *pp) != NULL; ) {
        /* one set during this tick (by a callback here: a 0 ms time-out
         * set again each time ran for ever) waits for the next */
        if ((s32)(sys_ms - t->due) < 0 || t->tick == tmo_ticks) { pp = &t->next; continue; }
        *pp = t->next;                      /* done: unlinked before it runs */
        t->magic = 0;
        hb_tmo_run++;
        memset(&s, 0, sizeof(s));
        s.ebx = VMH(cur_vm);
        s.ecx = sys_ms - t->due;
        s.edx = t->ref;
        s.ebp = (u32)c;
        if (tr) client_fill(c, tr);
        {   /* (no interrupt any more: its EOI was sent, and what the
               callback calls at once is called at once) */
            int in = in_hwint;
            in_hwint = 0;
            vmm_call_proc(t->proc, &s);
            in_hwint = in;
        }
        kfree(t);
        pp = &tmos;                         /* the callback may have changed the list */
    }
    *c = outer;
    vxd_exec_mode();
}

/* the real channel 0: counts gone in its period (interrupts off) */
static u32 phys_elapsed(void)
{
    u32 c;
    if (phys_skip) return 0;                /* restarted; its old interrupt still waits */
    outb(0x43, 0x00);                       /* latch counter 0 */
    c = inb(0x40);
    c |= inb(0x40) << 8;
    if (!c) c = 65536;
    return c > phys_count ? 0 : phys_count - c;
}

/* IRQ 0 requested on the 8259 and not yet taken (its IRR; VPICD leaves
 * port 20h reading the IRR) */
static int irq0_waiting(void)
{
    outb(0x20, 0x0A);
    return inb(0x20) & 1;
}

static u32 vt_count(struct vm *v) { return v->vt.count ? v->vt.count : 65536; }

/* n counts have passed: the system time, the scheduler's ticks, every
 * VM's timer (a VM whose period is over gets its tick) */
static void vtd_counts(u32 n)
{
    struct vm *v;
    u32 q;
    if (!n) return;
    tot_lo += n;
    if (tot_lo < n) tot_hi++;
    sys_frac += n * 1000;
    q = sys_frac / PIT_HZ;
    sys_ms += q;
    sys_frac -= q * PIT_HZ;
    sched_acc += n;
    vm_tick_wakes(1);                   /* an idle VM's release penalty holds */
    for (v = vm_list; v; v = v->next) {
        u32 c = vt_count(v);
        if (v->ended) continue;
        v->vt.acc += n;
        if (v->vt.acc >= c) {
            v->vt.acc %= c;
            vpicd_call(0x02, vtd_irq, VMH(v));      /* VPICD_Set_Int_Request */
        }
    }
    vm_tick_wakes(0);
}

/* the period the real channel 0 should have: the shortest VM timer or
 * device minimum, at most the BIOS's 65536 counts, at least VTD's
 * fastest, 1 ms */
static u32 phys_wanted(void)
{
    struct vm *v;
    u32 c = 65536, m;
    for (v = vm_list; v; v = v->next)
        if (!v->ended && vt_count(v) < c) c = vt_count(v);
    if (vtd_min_period < VTD_SLOWEST) {
        m = vtd_min_period * PIT_HZ / 1000;
        if (m < c) c = m;
    }
    m = VTD_FASTEST * PIT_HZ / 1000;
    return c < m ? m : c;
}

/* the real channel 0 to count c from now (mode 2) */
static void phys_program(u32 c)
{
    phys_count = c;
    phys_ms = c >= 65536 ? VTD_SLOWEST : (c * 1000 + PIT_HZ / 2) / PIT_HZ;
    if (!phys_ms) phys_ms = 1;
    outb(0x43, 0x34);
    outb(0x40, c & 0xFF);
    outb(0x40, (c >> 8) & 0xFF);
    /* an interrupt of the old period already waiting is not counted again */
    phys_skip = irq0_waiting();
}

/* the same, what passed of the old period counted first */
static void phys_set(u32 c)
{
    vtd_counts(phys_elapsed());
    phys_program(c);
}

static void phys_update(void)
{
    u32 c = phys_wanted();
    if (c != phys_count) phys_set(c);
}

/* a VM's virtual counter now (8254: mode 3 counts down by two, twice a
 * period; the others once) */
static u32 vt_value(struct vm *v)
{
    u32 c = vt_count(v), e = (v->vt.acc + phys_elapsed()) % c, r;
    if (!v->vt.count || (v->vt.mode & 3) == 3) {
        r = c - ((2 * e) % c);
        r &= ~1u;
        if (!r) r = c & ~1u;
    } else
        r = c - e;
    return r & 0xFFFF;
}

/* a VM's IN or OUT on port 40h or 43h (io.c), a byte (wider accesses
 * come here byte by byte) */
u32 vtd_io(u32 port, u32 out, u32 data)
{
    struct vtimer *t = &cur_vm->vt;
    u32 b = data & 0xFF, rw = t->count ? t->rw : 3, c;
    if (port == 0x43) {
        if (!out) return data;          /* write-only (the 8254) */
        if ((b >> 6) == 3 && (b & 2)) {
            /* read-back with channel 0 among those it names (8254): its
             * count and/or status latched here, the VM's own channel, as
             * a counter latch is; the real channel 0's latch is VTD's
             * (phys_elapsed), which a latch made by the VM's command
             * would have thrown off by one read (an outside audit, M11).
             * Channels 1 and 2 still go to the hardware. The status: the
             * access and mode as programmed (OUT and null count 0:
             * UNVERIFIED what Windows 3.1 gives) */
            if (!(b & 0x10) && !t->status_latched) {
                t->status = (u8)(((t->count ? t->rw : 3) << 4) | ((t->count ? t->mode : 3) << 1));
                t->status_latched = 1;
            }
            if (!(b & 0x20) && !t->latched) {
                t->latch = (u16)vt_value(cur_vm);
                t->latched = rw == 3 ? 2 : 1;
            }
            if (b & 0x0C) outb(0x43, b & ~2u);
            return data;
        }
        if ((b >> 6) != 0) {            /* channels 1 and 2, read-back: the hardware */
            outb(0x43, b);
            return data;
        }
        if (!(b & 0x30)) {              /* counter latch */
            if (!t->latched) {
                t->latch = (u16)vt_value(cur_vm);
                t->latched = rw == 3 ? 2 : 1;
            }
            return data;
        }
        if (!t->count) t->count = 65536;
        t->rw = (u8)((b >> 4) & 3);
        t->mode = (u8)((b >> 1) & 7);
        t->wstate = t->rstate = 0;
        t->latched = 0;
        t->status_latched = 0;
        return data;
    }
    if (out) {
        if (rw == 3 && !t->wstate) {
            t->wlow = (u8)b;
            t->wstate = 1;
            return data;
        }
        c = rw == 1 ? b : rw == 2 ? b << 8 : (t->wlow | (b << 8));
        t->wstate = 0;
        /* the count restarts: what passed so far counted with the old
         * one, the real timer started again with the new shortest */
        vtd_counts(phys_elapsed());
        if (!t->count) { t->rw = 3; t->mode = 3; }
        t->count = c ? c : 65536;
        t->acc = 0;
        phys_program(phys_wanted());
        return data;
    }
    if (t->status_latched) {            /* (read-back: the status first) */
        t->status_latched = 0;
        return (data & ~0xFFu) | t->status;
    }
    if (t->latched) {
        u32 v = t->latch;
        t->latched--;
        if (rw == 2 || (rw == 3 && !t->latched)) return (data & ~0xFFu) | (v >> 8);
        return (data & ~0xFFu) | (v & 0xFF);
    }
    c = vt_value(cur_vm);
    if (rw == 1) return (data & ~0xFFu) | (c & 0xFF);
    if (rw == 2) return (data & ~0xFFu) | (c >> 8);
    t->rstate ^= 1;
    return (data & ~0xFFu) | (t->rstate ? (c & 0xFF) : (c >> 8));
}

static void vtd_init(void)
{
    struct svcregs s;
    memset(&s, 0, sizeof(s));
    vtd_vid.irq = 0;
    vtd_vid.hw_int_proc = (u32)vtd_hw_entry;
    vtd_vid.eoi_proc = (u32)vtd_eoi_entry;
    vtd_vid.iret_time_out = 500;
    s.edi = (u32)&vtd_vid;
    vmm_call_proc(svc_slot(3, 0x01), &s);     /* VPICD_Virtualize_IRQ */
    if (s.eflags & EFL_CF) panic("VTD: VPICD would not give IRQ 0");
    vtd_irq = s.eax;
    /* the real channel 0 in mode 2 (a count read back is linear), the
     * BIOS's period; the VMs' channel 0 trapped from now on */
    outb(0x43, 0x34);
    outb(0x40, 0);
    outb(0x40, 0);
    phys_count = 65536;
    io_trap_bit(0x40, 1);
    io_trap_bit(0x43, 1);
    vpicd_call(0x09, vtd_irq, 0);             /* VPICD_Physically_Unmask */
}

/* for the heartbeat: the time-outs waiting, the real period */
u32 vtd_heartbeat(u32 *n)
{
    struct tmo *t;
    *n = 0;
    for (t = tmos; t; t = t->next) (*n)++;
    return phys_count;
}

/* Get_Last_Updated_System_Time: as of the last tick */
static u32 clock_ms;                    /* the clock: the last tick's time, or a later
                                         * time Get_System_Time gave */
u32 vmm_last_time(void)
{
    return (s32)(clock_ms - sys_ms) > 0 ? clock_ms : sys_ms;
}

/* Get_System_Time (the DDK: to the millisecond, and it "must call the
 * timer device to update the clock"): the last tick's time plus what the
 * real channel 0 has counted since, never less than a time given before;
 * the clock time-outs are set from goes on to it */
u32 vmm_system_time(void)
{
    /* (periods channel 0 went round with no tick taken: a device's
       Device_Init polling the time with interrupts off, WfW 3.11's
       NDIS.386 waiting for its card, saw the time stop within a tick) */
    static u32 last_e, last_sys, missed;
    u32 e = phys_elapsed(), t;
    if (sys_ms != last_sys)
        missed = 0;
    else if (e < last_e)
        missed++;
    last_e = e;
    last_sys = sys_ms;
    t = sys_ms + (sys_frac + (missed * phys_count + e) * 1000) / PIT_HZ;
    if ((s32)(t - clock_ms) < 0) t = clock_ms;
    clock_ms = t;
    return t;
}

static int tmo_service(u32 svc, struct svcregs *s)
{
    struct tmo *t, **pp;
    switch (svc) {
    case 0x3C:                              /* Set_Global_Time_Out: EAX ms, EDX ref, ESI proc -> ESI */
        t = kmalloc(sizeof(*t));
        if (!t) { s->esi = 0; return 1; }
        t->magic = TMO_MAGIC;
        t->tick = tmo_ticks;
        hb_tmo_set++;
        /* from the clock: the last tick, or the time Get_System_Time
         * gave since (not now: VTDAPI.386's 10 ms periodic event, set
         * again a little after each tick, came a tick late, every 20 ms;
         * VX16 tev 200 in 4 s, Windows 3.1 399). Not before what
         * Get_System_Time said: VTDAPI sets an MMSYSTEM event's time-out
         * from it; one that came a millisecond before the event's time
         * (from the last tick, when Get_System_Time had moved past it)
         * found the event not due, set no other, and Windows 3.1's
         * TIMER.DRV's events stopped for good: QuickTime's movie with
         * sound stopped at "play" (sbaudio.sh qtw16e, ARCHITECTURE.md
         * 12.14) */
        t->due = vmm_last_time() + s->eax;
        t->proc = s->esi;
        t->ref = s->edx;
        t->next = tmos;
        tmos = t;
        s->esi = (u32)t;
        return 1;
    case 0x3E:                              /* Cancel_Time_Out: ESI the handle (0: nothing) */
        for (pp = &tmos; (t = *pp) != NULL; pp = &t->next)
            if ((u32)t == s->esi) {
                *pp = t->next;
                t->magic = 0;
                kfree(t);
                break;
            }
        return 1;
    }
    return 0;
}

/* VID_Hw_Int_Proc for IRQ 0 (vmmasm.asm calls it with the registers) */
void __cdecl vtd_hw(struct svcregs *r)
{
    u32 n = 4;
    vpicd_call(0x04, vtd_irq, 0);             /* VPICD_Phys_EOI */
    if (phys_skip) phys_skip = 0;           /* the old period's: counted already */
    else vtd_counts(phys_count);
    tmo_tick();
    /* the scheduler's slices and the VDD's look at the screens: every
     * 54.9 ms, as the BIOS tick (a few at most at once) */
    while (sched_acc >= 65536 && n--) {
        sched_acc -= 65536;
        vm_tick();
    }
    if (sched_acc >= 65536) sched_acc %= 65536;
    phys_update();                          /* a VM that ended had the shortest */
    r->eflags &= ~EFL_CF;
}

/* VID_EOI_Proc for IRQ 0: the VM has ended the tick */
void __cdecl vtd_eoi(struct svcregs *r)
{
    vpicd_call(0x03, vtd_irq, r->ebx);        /* VPICD_Clear_Int_Request: EBX the VM */
    r->eflags &= ~EFL_CF;
}

static void vtd_service(u32 svc, struct svcregs *s)
{
    u32 i;
    switch (svc) {
    case 0x0000:                        /* VTD_Get_Version */
        s->eax = 0x030A;
        s->ebx = VTD_FASTEST;
        s->ecx = VTD_SLOWEST;
        return;
    case 0x0001:                        /* VTD_Update_System_Clock: kept at each tick */
    case 0x0005:                        /* VTD_Disable_Trapping, VTD_Enable_Trapping: */
    case 0x0006:                        /* UNVERIFIED what they change; nothing here */
        return;
    case 0x0007:                        /* VTD_Get_Real_Time: EDX:EAX in the timer's */
        s->eax = vtd_clocks(&s->edx);   /* 1.19 MHz clocks (the DDK: 0.8 us) since the start */
        return;
    case 0x0002:                        /* VTD_Get_Interrupt_Period */
        s->eax = phys_ms;
        return;
    case 0x0003:                        /* VTD_Begin_Min_Int_Period: the real */
        /* timer at least that fast from now (the VMs' ticks keep their rate) */
        if (s->eax < VTD_FASTEST || s->eax > VTD_SLOWEST || vtd_nreq == 16) { s->eflags |= EFL_CF; return; }
        vtd_requests[vtd_nreq++] = s->eax;
        if (s->eax < vtd_min_period) vtd_min_period = s->eax;
        phys_update();
        return;
    case 0x0004:                        /* VTD_End_Min_Int_Period */
        for (i = 0; i < vtd_nreq && vtd_requests[i] != s->eax; i++)
            ;
        if (i == vtd_nreq) { s->eflags |= EFL_CF; return; }
        vtd_requests[i] = vtd_requests[--vtd_nreq];
        vtd_min_period = VTD_SLOWEST;
        for (i = 0; i < vtd_nreq; i++)
            if (vtd_requests[i] < vtd_min_period) vtd_min_period = vtd_requests[i];
        phys_update();
        return;
    }
    svc_unknown(5, svc, s);
}

/* VPICD's view of the VMs (w16vxd.h) */
static vu32 link_cur_vm(void)
{
    return VMH(cur_vm);
}

static void link_wake(vu32 h)
{
    struct vm *v = vm_of(h);
    if (v) vm_wake(v);
}

/* the devices: the VMM's own DDB and the loader's list, by init order
 * (equal orders: as loaded; UNVERIFIED tie-break), then the init messages */
/* VDMAD's link: a ring-0 linear address's physical one (~0: not
 * present), and physically contiguous pages for its buffer */
static u32 link_lin_to_phys(u32 lin)
{
    return lin_to_phys_x(lin);
}
static u32 link_alloc_run(u32 n, u32 align, u32 max_phys, u32 *phys)
{
    u32 p = page_alloc_run(n, align, max_phys);
    if (!p) return 0;
    *phys = p;
    return phys_to_lin(p);
}

/* W32S's link: a page directory entry set, the TLB flushed, a line to
 * the trace. A page table a device sets so is the device's: its entries
 * keep the device's own meanings in bits 9-11 (W32S: reserved, committed,
 * execute), which are not the pager's (pageable, in the file, in transit),
 * and the pager leaves it alone (vmm_pde_device). Before, the pager took
 * Win32s's committed pages in the clients' range (a Win32 program's image
 * at 400000h, its heaps and stacks) for pageable DPMI memory: it wrote
 * them to the paging file and gave their physical pages to others, and a
 * Win32 thread's stack showed what USER later put in that page ("Mi&nimize"
 * from a system menu: 7-Zip's File Manager jumped to 7A696D69h and ended,
 * boot-test case w32s7zip, as the memory's layout and use came) */
static u8 dev_pde[1024];

static void link_pdir_set(u32 i, u32 v)
{
    if (i < 1024) dev_pde[i] = (v & 1) != 0;
    vmm_pdir_entry(i, v);
}

int vmm_pde_device(u32 i)
{
    return i < 1024 && dev_pde[i];
}
static void link_flush(void)
{
    set_cr3(get_cr3());
}
static void link_log(const char *s)
{
    trace("%s", s);
}
/** @brief A procedure of the current VM's protected-mode program called to
 *         its return, on the host stack (VPICD's bimodal handlers' function
 *         6; only from an event, where that is safe). */
static void link_user_call(vu32 sel, vu32 off, vu32 ds, vu32 es, vu32 edi)
{
    struct cregs in;
    if (!cur_vm->pm) return;
    memset(&in, 0, sizeof(in));
    in.ds = ds;
    in.es = es;
    in.edi = edi;
    dpmi_pm_farcall_regs(&in, sel, off, NULL, 0, NULL);
}

static int link_user_ok(vu32 lin, vu32 len, int write)
{
    return lin_user_ok(lin, len, write);
}
static void link_ldt_user(void)
{
    make_user((u32)ldt, ldt_limit + 1);
    /* the GDT read-only: Win32s reads its descriptors (12.20), nothing in
     * ring 3 writes them, and its page holds the VMM's own data */
    make_user_ro((u32)gdt, GDT_ENTRIES * 8, (u32)ldt, ldt_limit + 1);
}

static u32 watch_on;                    /* [w16] vmmtrace=3: map_phys's watch (below) */

/* [w16] vmmtrace=4: each instruction of W32S.386's Device_Init
 * (in its own code: the VMM's are not shown) is traced with the
 * registers before it runs: a debugging aid that follows what a device
 * does with what it is given (black box: addresses and registers, never
 * its code bytes) */
int vxd_step(struct tframe *f)
{
    static u32 last;                    /* (a REP instruction once) */
    if (!vxd_step_on) return 0;
    if (f->eip >= step_lo && f->eip < step_hi && step_n < 8000 && f->eip != last) {
        step_n++;
        last = f->eip;
        trace("STEP %x a %x b %x c %x d %x si %x di %x bp %x f %x\n", f->eip, f->eax, f->ebx,
              f->ecx, f->edx, f->esi, f->edi, f->ebp, f->eflags & 0xFFF);
    }
    return 1;                           /* (TF stays as it is: vmmasm.asm clears it) */
}

void vxd_init(void)
{
    u32 n = 1 + NBUILTIN + info->vxd_count, i, j;
    u32 *list = (u32 *)(W386_VMM_LIN + info->vxd_list);

    if (info->trace == 3) { watch_on = 1; info->trace = 1; }
    if (info->trace == 4) { step_init = 1; info->trace = 1; }

    devs = kmalloc(n * sizeof(*devs));
    sys_acb = kmalloc(256);
    if (!devs || !sys_acb) panic("no memory for the devices");
    /* the System VM's control block: vm.c (vm_sys_init) */
    vmm_slots = make_slots(1, VMM_SERVICES);
    /* Queue_Debug_String pops its two arguments itself (RET 8): its own
       stub, not the common one */
    vmm_slots[0xCA] = (u32)svc_ret8;
    /* Exec_VxD_Int pops its interrupt number (the DDK: push it, call) */
    vmm_slots[0x8F] = (u32)svc_8f;
    /* the VMM's DDB names its service table as any device's does (as
     * Windows 3.1's: 242 services); it was left empty (an outside
     * audit's L7) */
    VMM_DDB.svc_table = (u32)vmm_slots;
    VMM_DDB.svc_count = VMM_SERVICES;
    devs[ndevs++] = &VMM_DDB;
    /* w16's own devices (C, in this module), each with its service table */
    vtd_ddb.svc_table = (u32)make_slots(5, vtd_ddb.svc_count);
    devs[ndevs++] = &vtd_ddb;
    vdd_ddb.svc_table = (u32)make_slots(0x0A, vdd_ddb.svc_count);
    devs[ndevs++] = &vdd_ddb;
    v86mm_ddb.svc_table = (u32)make_slots(0x06, v86mm_ddb.svc_count);
    devs[ndevs++] = &v86mm_ddb;
    shell_ddb.svc_table = (u32)make_slots(0x17, shell_ddb.svc_count);
    devs[ndevs++] = &shell_ddb;
    pageswap_ddb.svc_table = (u32)make_slots(0x07, pageswap_ddb.svc_count);
    devs[ndevs++] = &pageswap_ddb;
    dosmgr_ddb.svc_table = (u32)make_slots(0x15, dosmgr_ddb.svc_count);
    devs[ndevs++] = &dosmgr_ddb;
    for (i = 0; i < info->vxd_count; i++) {
        struct ddb *d = (struct ddb *)list[i];
        devs[ndevs++] = d;
        trace("VMM: device %c%c%c%c%c%c%c%c, ID %x, init order %x\n",
              d->name[0], d->name[1], d->name[2], d->name[3], d->name[4], d->name[5],
              d->name[6], d->name[7], d->device_id, d->init_order);
    }
    for (i = 1; i < ndevs; i++) {       /* stable: by init order */
        struct ddb *d = devs[i];
        for (j = i; j > 0 && devs[j - 1]->init_order > d->init_order; j--)
            devs[j] = devs[j - 1];
        devs[j] = d;
    }
    /* DDB_Next: each device's DDB names the one after it in init order,
     * the last's is 0. Windows 3.1: VXB.386 (tests/vxd/vxm.c, SBPROBE),
     * loaded just before VSBD.386 with the same init order, found VSBD's
     * DDB as its DDB_Next; from VXB, with VSBD's after it, the chain had
     * 4 devices to its end (VXP.386 had found its DDB_Next set) */
    for (i = 0; i < ndevs; i++) devs[i]->next = i + 1 < ndevs ? (u32)devs[i + 1] : 0;
    /* VPICD (w16's module) owns the interrupts: without it nothing runs.
     * Windows 3.1 without *vpicd stops with this message (ARCHITECTURE.md
     * 12.2: device 0003h, service 0001h, VPICD_Virtualize_IRQ) */
    for (i = 0; i < ndevs; i++)
        if (devs[i]->device_id == 3 && devs[i]->ref_data
            && ((struct vpicd_link *)devs[i]->ref_data)->magic == VPICD_LINK_MAGIC)
            vpicd = (struct vpicd_link *)devs[i]->ref_data;
    if (!vpicd)
        fatal("Invalid VxD dynamic link call to device number 0003, service 0001.\n"
              "Your w16 configuration is invalid. Run the w16 Setup program\n"
              "again to correct this problem.\n");
    for (i = 0; i < ndevs; i++)                     /* VDMAD's link (w16vxd.h) */
        if (devs[i]->device_id == 4 && devs[i]->ref_data
            && ((struct vdmad_link *)devs[i]->ref_data)->magic == VDMAD_LINK_MAGIC) {
            struct vdmad_link *l = (struct vdmad_link *)devs[i]->ref_data;
            l->lin_to_phys = link_lin_to_phys;
            l->alloc_run = link_alloc_run;
            l->buf_kb = info->dma_buf_kb;
            l->buf_conv = (u32)info->dma_buf_seg << 4;
        }
    for (i = 0; i < ndevs; i++)                     /* W32S's link (w16vxd.h) */
        if (devs[i]->device_id == 0x2D && devs[i]->ref_data
            && ((struct w32s_link *)devs[i]->ref_data)->magic == W32S_LINK_MAGIC) {
            struct w32s_link *l = (struct w32s_link *)devs[i]->ref_data;
            l->pdir_get = vmm_pdir_entry_get;
            l->pdir_set = link_pdir_set;
            l->page_alloc = page_alloc;
            l->page_free = page_free;
            l->phys_lin = phys_to_lin;
            l->flush = link_flush;
            l->xbuf_lin = xbuf_lin;
            l->xbuf_seg = xbuf_seg;
            l->xbuf_size = xbuf_size;
            l->log = link_log;
            /* past the window and the physical memory _MapPhysToLinear
             * maps after it (vxd.c physmap_next): 16 entries on, as
             * Windows 3.1's W32S.386 leaves after the system arena (12.18) */
            l->window_end_pde = (W386_VMM_LIN + ((info->xms_size + 0x3FFFFFu) & ~0x3FFFFFu)) >> 22;
            l->trace = info->trace;
            l->ldt_user = link_ldt_user;
            l->user_ok = link_user_ok;
        }
    for (i = 0; i < ndevs; i++)                     /* REBOOT's link (w16vxd.h) */
        if (devs[i]->device_id == 9 && devs[i]->ref_data) reboot_link_of(devs[i]->ref_data);
    for (i = 0; i < ndevs; i++)                     /* VCD's link (w16vxd.h) */
        if (devs[i]->device_id == 0x0E && devs[i]->ref_data
            && ((struct vcd_link *)devs[i]->ref_data)->magic == VCD_LINK_MAGIC)
            vmm_com_in_use = ((struct vcd_link *)devs[i]->ref_data)->in_use;
    vpicd->gdt_alloc = gdt_alloc;
    vpicd->gdt_free = gdt_free;
    vpicd->user_call = link_user_call;
    vpicd->deliver = vmm_deliver;
    vpicd->cur_vm = link_cur_vm;
    vpicd->wake = link_wake;
    vpicd->can_deliver = vmm_can_deliver;
    vpicd->log = link_log;
    vpicd->trace = info->trace;
    vpicd->sys_vm = (u32)sys_cb;
    vpicd->rm_base1 = info->pic1_base;
    vpicd->rm_base2 = info->pic2_base;
    broadcast(SYS_CRITICAL_INIT, info->tail_lin, 0, 0, 0);
    crit_init_done = 1;
    vtd_init();
    sys_client->eflags |= EFL_VM | EFL_IF;      /* (V86, interrupts on: VXF) */
    broadcast(DEVICE_INIT, info->tail_lin, 0, 0, 0);
    broadcast(INIT_COMPLETE, info->tail_lin, 0, 0, 0);
    broadcast(SYS_VM_INIT, info->tail_lin, 0, 0, 0);
    sys_vm_init_sent = 1;
    shell_init();
}

/* a VM's client entered protected mode (dpmi_switch) / ended
 * (terminate_client): KRNL386 in the System VM, a DOS extender in a DOS
 * VM (the DDK: EBX the VM, EDX bit 0 a 32-bit application, EDI its
 * application control block) */
void vxd_pm_app(int begin, struct cregs *r)
{
    struct vm *v = cur_vm;
    u8 *acb = sys_acb;
    if (v != &sysvm) {
        if (!v->dp.acb) v->dp.acb = kmalloc(256);
        acb = v->dp.acb;
        if (!acb) return;
        client_fill(v->client, r);
        if (begin) vxd_send(BEGIN_PM_APP, v, v->client32 ? 1 : 0, 0, (u32)acb);
        else vxd_send_rev(END_PM_APP, v, 0, 0, (u32)acb);
        return;
    }
    client_fill(sys_client, r);
    if (begin)
        broadcast(BEGIN_PM_APP, 0, sysvm.client32 ? 1 : 0, (u32)sys_acb, 0);
    else
        broadcast(END_PM_APP, 0, 0, (u32)sys_acb, 0);
}

/* Windows ends (exit_windows). UNVERIFIED: the order Windows 3.1 sends
 * these to several devices in (w16: the reverse of the init order). */
void vxd_exit(struct cregs *r)
{
    client_fill(sys_client, r);
    broadcast(SYS_VM_TERMINATE, 0, 0, 0, 1);
    broadcast(SYSTEM_EXIT, 0, 0, 0, 1);
    broadcast(SYS_CRITICAL_EXIT, 0, 0, 0, 1);
    vm_global_v86_free();
}

/* a client register structure of its own for a device's I/O handler
 * (io.c), filled from r and put back after: the handler can make the VM
 * take an interrupt (VPICD_Set_Int_Request) whose handler traps again,
 * so a shared structure (sys_client) would be overwritten under it */
static void client_store(struct cregs *r, struct client_regs *c);
void vxd_client(struct cregs *r, struct client_regs *c)
{
    client_fill(c, r);
}

void vxd_client_back(struct cregs *r, struct client_regs *c)
{
    client_store(r, c);
}

static void client_store(struct cregs *r, struct client_regs *c)
{
    r->edi = c->edi; r->esi = c->esi; r->ebp = c->ebp; r->ebx = c->ebx;
    r->edx = c->edx; r->ecx = c->ecx; r->eax = c->eax;
    r->eip = c->eip; r->cs = c->cs; r->eflags = c->eflags; r->esp = c->esp;
    r->ss = c->ss; r->es = c->es; r->ds = c->ds; r->fs = c->fs; r->gs = c->gs;
}

/* a loaded device's V86 API procedure, or 0 */
u32 vxd_v86_api(u32 id)
{
    u32 i;
    for (i = 0; i < ndevs; i++)
        if (devs[i] && devs[i] != &VMM_DDB && devs[i]->device_id == id && devs[i]->v86_api)
            return devs[i]->v86_api;
    return 0;
}

/* a loaded device's protected-mode API procedure for INT 2Fh 1684h, or 0 */
u32 vxd_pm_api(u32 id)
{
    u32 i;
    for (i = 0; i < ndevs; i++)
        if (devs[i] && devs[i] != &VMM_DDB && devs[i]->device_id == id && devs[i]->pm_api)
            return devs[i]->pm_api;
    return 0;
}

/* call a device's API procedure (the DDK: EBX the VM's handle, EBP its
 * client registers, which the procedure reads and changes) for the
 * client in r */
void vxd_call_api(u32 proc, struct cregs *r)
{
    struct client_regs *c = cur_vm->client, outer = *c;
    struct vm *v = cur_vm;
    /* the VM's client registers (CB_Client_Pointer) are this call's while
     * it runs, and an outer call's again after it (an API called from an
     * interrupt's handler while another API's procedure waited) */
    client_fill(c, r);
    vxd_control(proc, r->eax, VMH(cur_vm), r->esi, r->edx, r->edi, (u32)c);
    client_store(r, c);
    *v->client = outer;
    vxd_exec_mode();
}

/* ---- dynamic links ---- */
static struct ddb *find_dev(u32 id)
{
    u32 i;
    for (i = 0; i < ndevs; i++)
        if (devs[i] && devs[i]->device_id == id) return devs[i];
    return NULL;
}

/* INT 20h in ring-0 code, then a dword: service number (bit 15: a jump)
 * and device ID. The six bytes become CALL/JMP DWORD PTR [slot], the
 * slot being the device's service table entry, and run again. */
void vxd_link(struct tframe *f)
{
    u8 *p = (u8 *)f->eip;
    u32 id = *(u32 *)p, dev = id >> 16, svc = id & 0x7FFF, slot = 0;
    struct ddb *d;

    if (dev == 1 && svc < VMM_SERVICES)
        slot = (u32)&vmm_slots[svc];
    else if (dev != 1 && (d = find_dev(dev)) != NULL && svc < d->svc_count && d->svc_table
             && *(u32 *)(d->svc_table + svc * 4))
        slot = d->svc_table + svc * 4;
    if (!slot && dev != 1) {
        /* a device that is not loaded (or a service it does not have):
         * VXQ.386 under Windows 3.1, linking to VPD (000Fh, not in 3.1) or
         * to 7FFFh from Sys_Critical_Init, went on as if the call had
         * returned, no message; VXK.386's Int13_Get_Version without INT13
         * got EAX 0 and carry. The same here; the link is not made (each
         * call comes here). Traced with [w16] vmmtrace=1 only: a device
         * that asks every time (BLOCKDEV, Int13_Get_Version) would fill
         * the trace, and broke VXK's log lines on the same port */
        /* Get_Version (service 0) of a device that is not loaded answers
         * EAX 0 and carry; any other service of one is an error: Windows
         * ends before Sys_Critical_Init is done (3.1, once it is done,
         * asks in a system-modal box whether to go on, which then answers
         * as service 0 does: w16 goes on so, traced) */
        if (svc != 0 && !crit_init_done)
            fatal("Invalid VxD dynamic link call to device number %04x, service %04x.\n"
                  "Your w16 configuration is invalid. Run the w16 Setup program\n"
                  "again to correct this problem.\n", dev, svc);
        if (info->trace == 1 || svc != 0)
            trace("VMM: dynamic link to device %x service %x from %x: not there%s\n",
                  dev, svc, f->eip - 2, svc ? ", answered as Get_Version" : "");
        f->eax = 0;
        f->eflags |= EFL_CF;
        f->eip += 4;
        return;
    }
    if (!slot)
        /* Windows 3.1's message for a link it refuses (ARCHITECTURE.md
         * 12.2: the VMM's own link to VPICD when *vpicd is not loaded),
         * "w16" for "Windows" (ARCHITECTURE.md 3). UNVERIFIED that 3.1
         * refuses a VMM service number past its 242 this way */
        fatal("Invalid VxD dynamic link call to device number %04x, service %04x.\n"
              "Your w16 configuration is invalid. Run the w16 Setup program\n"
              "again to correct this problem.\n", dev, svc);
    if (info->trace == 1)               /* [w16] vmmtrace=1: each link as it is made */
        trace("VMM: link %s %x -> %x:%x%s%s\n", vxd_owner(f->eip - 2), f->eip - 2, dev, svc,
              dev == 1 ? " " : "", dev == 1 ? vmm_svc_name(svc) : "");
    p[-2] = 0xFF;
    p[-1] = (id & 0x8000) ? 0x25 : 0x15;
    *(u32 *)p = slot;
    f->eip -= 2;
}

#define ZF_SET(s, c) ((s)->eflags = (c) ? ((s)->eflags | EFL_ZF) : ((s)->eflags & ~EFL_ZF))

/* ---- the VMM's lists (List_Create ... List_Remove_First; the DDK's
 * descriptions). A node is the caller's NodeSize bytes after a hidden
 * link word. Freed nodes go to the list's own free pool. ---- */
struct vlist { u32 magic, node_size; u32 *head, *tail, *pool; };
#define LIST_MAGIC 0x5453494Cu          /* "LIST" */
#define NODE(n) ((u32 *)(n) - 1)        /* the link word before a node */

static struct vlist *list_of(u32 h)
{
    struct vlist *l = (struct vlist *)h;
    if (!l || l->magic != LIST_MAGIC) panic("bad list handle %x", h);
    return l;
}

static void list_unlink(struct vlist *l, u32 node)
{
    u32 *p = NULL, *q;
    for (q = l->head; q && q != NODE(node); p = q, q = (u32 *)*q)
        ;
    if (!q) return;
    if (p) *p = *q; else l->head = (u32 *)*q;
    if (l->tail == q) l->tail = p;
}

static int list_service(u32 svc, struct svcregs *s)
{
    struct vlist *l;
    u32 *n;
    switch (svc) {
    case 0x9B:                          /* List_Create: EAX flags, ECX node size -> ESI */
        l = kmalloc(sizeof(*l));
        if (!l) { s->eflags |= EFL_CF; return 1; }
        l->magic = LIST_MAGIC;
        l->node_size = s->ecx;
        s->esi = s->eax = (u32)l;
        return 1;
    case 0x9C:                          /* List_Destroy */
        l = list_of(s->esi);
        while ((n = l->head) != NULL) { l->head = (u32 *)*n; kfree(n); }
        while ((n = l->pool) != NULL) { l->pool = (u32 *)*n; kfree(n); }
        l->magic = 0;
        kfree(l);
        return 1;
    case 0x9D:                          /* List_Allocate -> EAX */
        l = list_of(s->esi);
        if ((n = l->pool) != NULL) l->pool = (u32 *)*n;
        else n = l->node_size < 0x10000000u ? kmalloc(l->node_size + 4) : NULL;
        if (!n) { s->eflags |= EFL_CF; return 1; }
        *n = 0;
        s->eax = (u32)(n + 1);
        return 1;
    case 0x9E:                          /* List_Attach: at the head */
        l = list_of(s->esi);
        n = NODE(s->eax);
        *n = (u32)l->head;
        l->head = n;
        if (!l->tail) l->tail = n;
        return 1;
    case 0x9F:                          /* List_Attach_Tail */
        l = list_of(s->esi);
        n = NODE(s->eax);
        *n = 0;
        if (l->tail) *l->tail = (u32)n; else l->head = n;
        l->tail = n;
        return 1;
    case 0xA0:                          /* List_Insert: EAX after ECX (0: head) */
        l = list_of(s->esi);
        n = NODE(s->eax);
        if (!s->ecx) { *n = (u32)l->head; l->head = n; if (!l->tail) l->tail = n; return 1; }
        *n = *NODE(s->ecx);
        *NODE(s->ecx) = (u32)n;
        if (l->tail == NODE(s->ecx)) l->tail = n;
        return 1;
    case 0xA1:                          /* List_Remove */
        l = list_of(s->esi);
        list_unlink(l, s->eax);
        return 1;
    case 0xA2:                          /* List_Deallocate: back to the pool */
        l = list_of(s->esi);
        n = NODE(s->eax);
        *n = (u32)l->pool;
        l->pool = n;
        return 1;
    case 0xA3:                          /* List_Get_First -> EAX, ZF if empty */
        l = list_of(s->esi);
        s->eax = l->head ? (u32)(l->head + 1) : 0;
        ZF_SET(s, !s->eax);
        return 1;
    case 0xA4:                          /* List_Get_Next */
        if (!s->eax) { ZF_SET(s, 1); return 1; }        /* no node: none after it */
        n = (u32 *)*NODE(s->eax);
        s->eax = n ? (u32)(n + 1) : 0;
        ZF_SET(s, !s->eax);
        return 1;
    case 0xA5:                          /* List_Remove_First */
        l = list_of(s->esi);
        n = l->head;
        if (n) { l->head = (u32 *)*n; if (l->tail == n) l->tail = NULL; }
        s->eax = n ? (u32)(n + 1) : 0;
        ZF_SET(s, !s->eax);
        return 1;
    }
    return 0;
}

/* ---- nested execution (the DDK's Begin_Nest_V86_Exec, Begin_Nest_Exec,
 * Exec_Int, Resume_Exec, End_Nest_Exec, Save/Restore_Client_State): a
 * device runs code in the System VM with the client registers (EBP's
 * Client_Reg_Struc, w16's sys_client) and gets them back. w16 runs it
 * synchronously in V86 mode on the VMM's reflection stack (the client's
 * segment registers taken as V86 segments); a far call in a
 * Begin_Nest_Exec block of a VM with a protected-mode program runs in
 * protected mode, on the host stack. UNVERIFIED: Exec_Int in such a block
 * (w16 runs it in V86 mode) ---- */
/* One block (Begin_Nest_Exec .. End_Nest_Exec) per entry, the innermost
 * on top, per VM: a time-out's callback can begin a block of its own
 * while an outer one's far call runs (VTDAPI.386's timer callbacks, the
 * tick coming during the call). Before, the blocks shared one set of
 * globals: the inner one's Simulate_Push words went after the outer one's
 * and both were pushed for the inner call, and its End_Nest_Exec ended the
 * outer block's protected mode (an outside audit, H9) */
struct nestf {
    struct nestf *prev;
    int pm, nargs, call;                /* call: 2 for an interrupt (Build_Int_Stack_Frame) */
    int npop;                           /* words a V86 call left for Simulate_Pop */
    u32 sel, off;
    u16 args[16];
    /* a V86 block of a VM that was in protected mode: the client's own
     * segments, stack and CS:IP, for End_Nest_Exec */
    int was_pm;
    u16 cs, ss, ds, es, fs, gs;
    u32 eip, esp;
};

/** @brief Build_Int_Stack_Frame inside a nested block (VNETBIOS calls
 *         NetBIOS and POST routines so): Resume_Exec runs the routine, to
 *         its IRET. @return 0: no block (the VM's own frame, then) */
static int nest_build_int(u32 sel, u32 off)
{
    struct nestf *f = cur_vm->nestblk;
    if (!f) return 0;
    f->sel = sel;
    f->off = off;
    f->call = 2;
    return 1;
}

/* a VM is destroyed: blocks it left open */
void vxd_nest_drop(struct vm *v)
{
    while (v->nestblk) {
        struct nestf *f = v->nestblk;
        v->nestblk = f->prev;
        kfree(f);
    }
}

static int nest_service(u32 svc, struct svcregs *s)
{
    struct cregs v;
    struct client_regs *c = cur_vm->client;
    struct nestf *f = cur_vm->nestblk;
    switch (svc) {
    case 0x82:                          /* Begin_Nest_V86_Exec */
    case 0x83:                          /* Begin_Nest_Exec: protected mode */
        /* (no memory for the block: Simulate_Push and the rest act on
         * the client's stack as outside one) */
        if ((f = kmalloc(sizeof(*f))) == NULL) return 1;
        /* protected mode when the VM runs a protected-mode program,
         * whatever mode it was interrupted in (the DDK) */
        f->pm = svc == 0x83 ? cur_vm->pm : 0;
        f->nargs = f->call = f->npop = f->was_pm = 0;
        f->prev = cur_vm->nestblk;
        cur_vm->nestblk = f;
        if (svc == 0x82 && cur_vm->pm && !(c->eflags & EFL_VM)) {
            /* the VM is in V86 mode in the block (the DDK), its client
             * registers with it: a device that sets ES:BX for a real-mode
             * call means a segment. Before, only Exec_Int knew better, and
             * a far call in the block was made in protected mode */
            int ds = sel_to_seg(c->ds), es = sel_to_seg(c->es);
            f->was_pm = 1;
            f->cs = c->cs; f->ss = c->ss; f->ds = c->ds; f->es = c->es; f->fs = c->fs; f->gs = c->gs;
            f->eip = c->eip; f->esp = c->esp;
            c->ds = (u16)(ds < 0 ? xbuf_seg() : ds);
            c->es = (u16)(es < 0 ? xbuf_seg() : es);
            c->fs = c->gs = 0;
            c->ss = cur_vm->refstk_seg; c->esp = cur_vm->refsp;
            c->cs = (u16)info->ldr_cs; c->eip = info->bp_off + W386_BP_REFRET;
            c->eflags |= EFL_VM;
            vxd_exec_mode();
        }
        return 1;
    case 0x84: {                        /* Exec_Int: EAX the vector */
        /* a VM in protected mode: its DS and ES are selectors, which V86
         * code gets as the segments they map in conventional memory (else
         * the transfer buffer's), and keeps when the call leaves them */
        int pm = !(c->eflags & EFL_VM) && cur_vm->pm;
        int ds = pm ? sel_to_seg(c->ds) : (int)c->ds, es = pm ? sel_to_seg(c->es) : (int)c->es;
        if ((s->eax & 0xFF) == 0x21) vm_dos_cwd();     /* the VM's own directory (vm.c) */
        if (ds < 0) ds = xbuf_seg();
        if (es < 0) es = xbuf_seg();
        memset(&v, 0, sizeof(v));
        v.eax = c->eax; v.ebx = c->ebx; v.ecx = c->ecx; v.edx = c->edx;
        v.esi = c->esi; v.edi = c->edi; v.ebp = c->ebp;
        v.ds = ds; v.es = es;
        v.eflags = c->eflags;
        v86_int(&v, s->eax & 0xFF);
        c->eax = v.eax; c->ebx = v.ebx; c->ecx = v.ecx; c->edx = v.edx;
        c->esi = v.esi; c->edi = v.edi; c->ebp = v.ebp;
        if (!pm || (int)(v.ds & 0xFFFF) != ds) c->ds = (u16)(pm ? seg_to_sel(v.ds & 0xFFFF, 0xF2) : v.ds);
        if (!pm || (int)(v.es & 0xFFFF) != es) c->es = (u16)(pm ? seg_to_sel(v.es & 0xFFFF, 0xF2) : v.es);
        c->eflags = (c->eflags & ~0x8D5u) | (v.eflags & 0x8D5u);
        return 1;
    }
    case 0xB8: {                        /* OpenFile: EDX the name, EDI a buffer for its full path */
        /* (the VMM services specification: a DOS open during
           initialisation, the name as given, then in SYSTEM.INI's
           directory, WIN386's, and the PATH; EAX the handle or carry.
           WfW 3.11's NDIS.386 passes the name in EDX and the path's
           buffer in EDI, as its trace shows) */
        const char *name = (const char *)s->edx;
        const char *dirs[3];
        char path[160];
        const char *pe = 0;
        u32 k, d, xl = xbuf_lin(), xs = xbuf_seg();
        int has_dir = 0;
        for (k = 0; name[k]; k++)
            if (name[k] == '\\' || name[k] == ':') has_dir = 1;
        dirs[0] = (const char *)info->cfg_dir_lin;
        dirs[1] = (const char *)info->exec_dir_lin;
        dirs[2] = 0;
        if (info->env_seg) {
            const char *e = (const char *)((u32)info->env_seg << 4);
            while (*e) {
                if (!memcmp(e, "PATH=", 5)) { pe = e + 5; break; }
                while (*e) e++;
                e++;
            }
        }
        for (d = 0;; d++) {
            u32 n = 0;
            if (d == 0) {
                if (!has_dir) continue;
            } else if (d <= 2) {
                if (has_dir || !dirs[d - 1]) continue;
                for (k = 0; dirs[d - 1][k] && n < sizeof(path) - 20; k++) path[n++] = dirs[d - 1][k];
            } else {
                if (has_dir || !pe || !*pe) break;
                while (*pe && *pe != ';' && n < sizeof(path) - 20) path[n++] = *pe++;
                if (*pe == ';') pe++;
                if (n && path[n - 1] != '\\') path[n++] = '\\';
            }
            for (k = 0; name[k] && n < sizeof(path) - 1; k++) path[n++] = name[k];
            path[n] = 0;
            memcpy((void *)xl, path, n + 1);
            memset(&v, 0, sizeof(v));
            v.eax = 0x3D00;
            v.edx = 0;
            v.ds = v.es = xs;
            v.eflags = 0x202;
            v86_int(&v, 0x21);
            if (!(v.eflags & EFL_CF)) {
                if (s->edi) memcpy((void *)s->edi, path, n + 1);
                s->eax = v.eax & 0xFFFF;
                return 1;
            }
            if (d == 0) break;
        }
        s->eflags |= EFL_CF;
        return 1;
    }
    case 0x8F: {                        /* Exec_VxD_Int: the interrupt on the stack, the registers its */
        /* (the VMM services specification: an interrupt for a device,
           with the registers as the interrupt takes them and pointers
           flat in the device's space; WfW 3.11's NDIS.386 reads
           PROTOCOL.INI with INT 21h this way. DOS's file calls: names
           and buffers above 1 MB through the transfer buffer) */
        u32 vec = ((u32 *)(s + 1))[1] & 0xFF, ah = (s->eax >> 8) & 0xFF;
        u32 xl = xbuf_lin(), xs = xbuf_seg(), xn = xbuf_size();
        memset(&v, 0, sizeof(v));
        v.eax = s->eax; v.ebx = s->ebx; v.ecx = s->ecx; v.edx = s->edx;
        v.esi = s->esi; v.edi = s->edi; v.ebp = s->ebp;
        v.ds = v.es = xs;
        v.eflags = 0x202;
        if (vec == 0x21 && (ah == 0x3C || ah == 0x3D || ah == 0x41 || ah == 0x43 || ah == 0x4E || ah == 0x5B
                            || ah == 0x6C)) {
            const char *n = (const char *)(ah == 0x6C ? s->esi : s->edx);
            u32 k = 0;
            while (k < xn - 1 && n[k]) { ((char *)xl)[k] = n[k]; k++; }
            ((char *)xl)[k] = 0;
            if (ah == 0x6C) v.esi = 0; else v.edx = 0;
        } else if (vec == 0x21 && ah == 0x44 && (s->eax & 0xFF) >= 2 && (s->eax & 0xFF) <= 5) {
            /* IOCTL reads and writes (a device driver's data: IFSMgr asks
               IFSHLP.SYS this way): DS:DX the buffer, CX its size */
            u32 n2 = (s->ecx & 0xFFFF) > xn ? xn : s->ecx & 0xFFFF, al = s->eax & 0xFF;
            if (al == 3 || al == 5) memcpy((void *)xl, (void *)s->edx, n2);
            v.ecx = n2;
            v.edx = 0;
            v86_int(&v, 0x21);
            if (!(v.eflags & EFL_CF) && (al == 2 || al == 4))
                memcpy((void *)s->edx, (void *)xl, (v.eax & 0xFFFF) < n2 ? v.eax & 0xFFFF : n2);
            s->eax = v.eax;
            s->eflags = (s->eflags & ~0x8D5u) | (v.eflags & 0x8D5u);
            return 1;
        } else if (vec == 0x21 && (ah == 0x3F || ah == 0x40)) {
            /* a read or write in pieces of the transfer buffer */
            u32 want = s->ecx & 0xFFFF, done = 0;
            char *buf = (char *)s->edx;
            while (done < want) {
                u32 n2 = want - done > xn ? xn : want - done;
                if (ah == 0x40) memcpy((void *)xl, buf + done, n2);
                memset(&v, 0, sizeof(v));
                v.eax = s->eax; v.ebx = s->ebx; v.ecx = n2; v.edx = 0;
                v.ds = v.es = xs;
                v.eflags = 0x202;
                v86_int(&v, 0x21);
                if (v.eflags & EFL_CF) break;
                if (ah == 0x3F) memcpy(buf + done, (void *)xl, v.eax & 0xFFFF);
                done += v.eax & 0xFFFF;
                if ((v.eax & 0xFFFF) < n2) break;
            }
            s->eax = (v.eflags & EFL_CF) ? v.eax : done;
            s->eflags = (s->eflags & ~0x8D5u) | (v.eflags & 0x8D5u);
            return 1;
        }
        if (vec == 0x21) vm_dos_cwd();
        v86_int(&v, vec);
        s->eax = v.eax; s->ebx = v.ebx; s->ecx = v.ecx; s->edx = v.edx;
        s->esi = v.esi; s->edi = v.edi;
        s->eflags = (s->eflags & ~0x8D5u) | (v.eflags & 0x8D5u);
        return 1;
    }
    case 0x4E:                          /* Simulate_Pop: a word a V86 call left */
        if (!f || f->npop <= 0) return 0;   /* else the client's stack: sim_service */
        s->eax = f->args[--f->npop];
        return 1;
    case 0x4D:                          /* Simulate_Push: EAX (a word: 16-bit clients) */
        if (!f) return 0;               /* outside a nested block: sim_service */
        if (f->nargs < (int)(sizeof(f->args) / sizeof(f->args[0])))
            f->args[f->nargs++] = (u16)s->eax;
        return 1;
    case 0x48:                          /* Simulate_Far_Call: CX:EDX */
        if (!f) return 0;
        f->sel = s->ecx & 0xFFFF;
        f->off = s->edx;
        f->call = 1;
        return 1;
    case 0x85:                          /* Resume_Exec: a far call simulated in
                                         * protected mode runs now, to its return
                                         * (VTDAPI.386's timer callbacks: Begin_Nest_Exec,
                                         * Simulate_Push, Simulate_Far_Call, Resume_Exec,
                                         * End_Nest_Exec) */
        /* also when the VM was in V86 mode (a DOS or BIOS call, an
         * interrupt reflected there): Begin_Nest_Exec's call is in
         * protected mode all the same, with the DS it last had there.
         * Before, it was dropped ("not done"): under Windows 3.1's
         * TIMER.DRV and VTDAPI.386 an MMSYSTEM timer event lost so, when
         * the tick came during a DOS call, stopped QuickTime's movie with
         * sound at "play" for good (sbaudio.sh qtw16e, ARCHITECTURE.md
         * 12.14) */
        if (!f) return 1;
        if (f->call && (f->pm || !(c->eflags & EFL_VM)) && cur_vm->pm) {
            struct cregs in, out;
            int v86 = (c->eflags & EFL_VM) != 0, nargs = f->nargs, intr = f->call == 2;
            u32 sel = f->sel, off = f->off;
            u16 args[sizeof(f->args) / sizeof(f->args[0]) + 1];
            /* the call taken from the block before it runs (interrupts
             * are on in it) */
            memcpy(args, f->args, sizeof(f->args));
            f->call = 0;
            f->nargs = 0;
            memset(&in, 0, sizeof(in));
            in.eax = c->eax; in.ebx = c->ebx; in.ecx = c->ecx; in.edx = c->edx;
            in.esi = c->esi; in.edi = c->edi; in.ebp = c->ebp;
            in.ds = v86 ? cur_vm->last_ds : c->ds;
            /* (a selector that a device put there for the call is meant:
             * a POST routine's ES:BX) */
            in.es = v86 && !(intr && sel_present(c->es)) ? cur_vm->last_ds : c->es;
            if (intr) {
                /* an interrupt: the flags under the return address, IF off */
                args[nargs++] = (u16)(c->eflags & ~EFL_IOPL | EFL_IF);
                in.eflags = 2;
            }
            hb_nest++;
            dpmi_pm_farcall_regs(&in, sel, off, args, nargs, &out);
            c->eax = out.eax; c->ebx = out.ebx; c->ecx = out.ecx; c->edx = out.edx;
            c->esi = out.esi; c->edi = out.edi;
        } else if (f->call) {
            /* a far call in V86 mode (Begin_Nest_V86_Exec, or a VM with
               no protected-mode program): the words pushed on the
               reflection stack, the client's registers, its segments
               when it is in V86 mode. WfW 3.11's IFSMgr calls IFSHLP.SYS
               so in its Device_Init (three words, popped after), and
               took the call not made for an IFSHLP of another version */
            struct cregs in;
            int v86 = (c->eflags & EFL_VM) != 0, n = f->nargs, intr = f->call == 2;
            u16 args[sizeof(f->args) / sizeof(f->args[0])];
            memcpy(args, f->args, sizeof(f->args));
            f->call = 0;
            f->nargs = 0;
            memset(&in, 0, sizeof(in));
            in.eax = c->eax; in.ebx = c->ebx; in.ecx = c->ecx; in.edx = c->edx;
            in.esi = c->esi; in.edi = c->edi; in.ebp = c->ebp;
            in.ds = v86 ? c->ds : xbuf_seg();
            in.es = v86 ? c->es : xbuf_seg();
            in.fs = v86 ? c->fs : 0;
            in.gs = v86 ? c->gs : 0;
            in.cs = f->sel;
            in.eip = f->off & 0xFFFF;
            in.eflags = c->eflags;
            hb_nest++;
            if (intr) v86_farcall(&in, 2);
            else {
                v86_farcall_args(&in, args, n, f->args);
                f->npop = n;
            }
            c->eax = in.eax; c->ebx = in.ebx; c->ecx = in.ecx; c->edx = in.edx;
            c->esi = in.esi; c->edi = in.edi; c->ebp = in.ebp;
            if (v86) { c->ds = (u16)in.ds; c->es = (u16)in.es; }
            c->eflags = (c->eflags & ~0x8D5u) | (in.eflags & 0x8D5u);
            return 1;
        }
        else {
            /* nothing to call: the VM's pending events run (the DDK's
               Resume_Exec processes them). The VM runs an IRET with
               interrupts on, and whatever the PIC holds comes in then:
               WfW 3.11's NWLINK.386 waits in its Device_Init so
               (Begin_Nest_Exec, Enable_VM_Ints, Resume_Exec,
               Release_Time_Slice) for its card's answer, and with the
               VMM's interrupts off it waited for good */
            struct cregs in;
            int off = cur_vm->ev_if0;
            vm_resume_events();
            f = cur_vm->nestblk;
            memset(&in, 0, sizeof(in));
            in.cs = info->ldr_cs;
            in.eip = info->bp_off + W386_BP_NOEMS;
            in.ds = in.es = xbuf_seg();
            /* (the IRET runs with interrupts on whatever the VM's are: an
               event that waits for the VM's must not take them for these) */
            cur_vm->ev_if0 = !(cur_vm->client->eflags & EFL_IF);
            v86_farcall(&in, 1);
            cur_vm->ev_if0 = off;
            if (!f) return 1;
        }
        f->call = 0;
        f->nargs = 0;
        return 1;
    case 0x86:                          /* End_Nest_Exec */
        if (f) {
            if (f->was_pm) {
                c->cs = f->cs; c->ss = f->ss; c->ds = f->ds; c->es = f->es; c->fs = f->fs; c->gs = f->gs;
                c->eip = f->eip; c->esp = f->esp;
                c->eflags &= ~EFL_VM;
                vxd_exec_mode();
            }
            cur_vm->nestblk = f->prev;
            kfree(f);
        }
        return 1;
    case 0x8D:                          /* Save_Client_State: EDI a buffer */
        memcpy((void *)s->edi, c, sizeof(*c));
        return 1;
    case 0x8E:                          /* Restore_Client_State: ESI a buffer */
        memcpy(c, (void *)s->esi, sizeof(*c));
        vxd_exec_mode();
        return 1;
    }
    return 0;
}

/* ---- protected-mode interrupt vectors and callbacks (the DDK's
 * Get_PM_Int_Vector, Set_PM_Int_Vector, Allocate_PM_Call_Back). The
 * vectors are the System VM's table, the one DPMI 0204h/0205h read and
 * write (only the System VM runs protected-mode code here); its defaults
 * are the host's breakpoints, which reflect to V86 mode or serve INT
 * 21h/2Fh/31h (dpmi.c). A callback is a breakpoint of its own in the
 * host's ring-3 segment: reached by a far call, a jump or as an interrupt
 * vector, it calls the device with EBX the VM, EDX the reference data and
 * EBP the client registers, CS:IP still the callback's address: the device
 * moves the client on (Simulate_Iret, Simulate_Far_Ret, Simulate_Far_Jmp
 * to the vector it took over). Visual C++ 1.52's DOSXNT.386 and CVW1.386
 * hook INT 31h, 10h and 2Fh so at Sys_Critical_Init. ---- */
#define NPMCB ((PMBP_CB_END - PMBP_CB) / 2)
static struct { u32 proc, ref; } pmcbs[NPMCB];
static u32 npmcb;

void vxd_pm_callback(struct cregs *r, u32 n)
{
    struct client_regs *c = cur_vm->client, outer = *c;
    struct svcregs s;
    if (n >= npmcb) panic("PM callback %x was not allocated (at %x:%x)", n, r->cs, r->eip);
    client_fill(c, r);
    memset(&s, 0, sizeof(s));
    s.ebx = VMH(cur_vm);
    s.edx = pmcbs[n].ref;
    s.ebp = (u32)c;
    if (info->trace == 1)
        trace("VMM: PM callback %x (%s) AX=%x BX=%x CX=%x DX=%x DS=%x ES=%x", n, vxd_owner(pmcbs[n].proc),
              c->eax, c->ebx, c->ecx, c->edx, c->ds, c->es);
    vmm_call_proc(pmcbs[n].proc, &s);
    if (info->trace == 1)
        trace(" -> %x:%x AX=%x BX=%x CX=%x DX=%x fl %x\n", c->cs, c->eip, c->eax, c->ebx, c->ecx, c->edx, c->eflags);
    client_store(r, c);
    *c = outer;
    vxd_exec_mode();
}

/* ---- V86 callbacks and returns (the DDK's Allocate_V86_Call_Back,
 * Call_When_VM_Returns), the reentrancy count (Get_VMM_Reenter_Count,
 * Begin/End_Reentrant_Execution), Enable_VM_Ints, Get_Machine_Info,
 * Fatal_Memory_Error, Get_Debug_Options.
 *
 * A V86 callback is one of the loader's V86 breakpoints (W386_BP_V86CB
 * on): reached by a far call, a jump or as an interrupt vector, it calls
 * the device with EBX the VM, EDX the reference data and EBP the client
 * registers, CS:IP still the callback's address; the device moves the
 * client on (Simulate_Iret, Simulate_Far_Ret, a new CS:IP).
 *
 * Call_When_VM_Returns, from a V86 interrupt's hook: when the interrupt
 * goes on to the VM's handler, a frame of the VMM's goes on the stack
 * above the caller's, so that the handler returns to the CWVR breakpoint;
 * there the device's procedure is called (EBX the VM, EDX the reference,
 * EBP the client registers, the handler's flags), then the VM goes on at
 * the caller's address with the handler's flags, as after an IRET. One
 * asked for an interrupt w16 answers itself is called at once. The
 * DDK's time-out (EAX) is not kept (UNVERIFIED: no device seen to use
 * one). ---- */
static struct { u32 proc, ref; } v86cbs[W386_NV86CB];
static u32 nv86cb;
static u32 reenter_count;               /* (interrupts that came in ring 0: r0_depth) */

static void call_client_proc(u32 proc, u32 ref, struct cregs *r)
{
    struct client_regs *c = cur_vm->client, outer = *c;
    struct svcregs sv;
    client_fill(c, r);
    memset(&sv, 0, sizeof(sv));
    sv.ebx = VMH(cur_vm);
    sv.edx = ref;
    sv.ebp = (u32)c;
    vmm_call_proc(proc, &sv);
    client_store(r, c);
    *c = outer;
    vxd_exec_mode();
}

void vxd_v86_callback(struct cregs *r, u32 n)
{
    if (n >= nv86cb) panic("V86 callback %x was not allocated (at %x:%x)", n, r->cs, r->eip);
    if (info->trace == 1) trace("VMM: V86 callback %x (%s) at %x:%x\n", n, vxd_owner(v86cbs[n].proc), r->cs, r->eip);
    call_client_proc(v86cbs[n].proc, v86cbs[n].ref, r);
}

/* after a V86 interrupt went on: if it was reflected to the VM's handler
 * (the stack has its frame), each procedure asked for gets a CWVR frame
 * above it; else (w16 answered it) they are called now */
void vxd_cwvr_arm(struct cregs *r, u32 sp_before)
{
    int i, n = cur_vm->ncwvr_new;
    u16 fl = (u16)r->eflags;
    cur_vm->ncwvr_new = 0;
    if ((u16)(sp_before - r->esp) >= 6 && (u16)(sp_before - r->esp) <= 12) {
        /* the caller's flags, as in the interrupt's own frame: the handler's
         * IRET takes them from the VMM's. Before, they were the handler's,
         * with interrupts off, and the VM went on so: a DOS box whose INT
         * 5Ch VNETBIOS had handed through stood still for good (NBD.EXE) */
        fl = *(u16 *)v86_lin(r->ss, (u16)(r->esp + 4));
        for (i = 0; i < n && cur_vm->ncwvr < 16; i++) {
            cur_vm->cwvr_proc[cur_vm->ncwvr] = cur_vm->cwvr_new_proc[i];
            cur_vm->cwvr_ref[cur_vm->ncwvr++] = cur_vm->cwvr_new_ref[i];
            v86_push16(r, fl);
            v86_push16(r, (u16)info->ldr_cs);
            v86_push16(r, (u16)(info->bp_off + W386_BP_CWVR));
        }
        return;
    }
    for (i = 0; i < n; i++)
        call_client_proc(cur_vm->cwvr_new_proc[i], cur_vm->cwvr_new_ref[i], r);
}

/* the handler has returned to a CWVR frame: the procedure, then on to the
 * frame below (the caller's, or another CWVR's), the handler's flags kept */
void vxd_cwvr_ret(struct cregs *r)
{
    if (cur_vm->ncwvr > 0) {
        cur_vm->ncwvr--;
        call_client_proc(cur_vm->cwvr_proc[cur_vm->ncwvr], cur_vm->cwvr_ref[cur_vm->ncwvr], r);
    }
    r->eip = v86_pop16(r);
    r->cs = v86_pop16(r);
    v86_pop16(r);
}

static u32 cpu_has_ac(void);
#pragma aux cpu_has_ac = \
    "pushfd" "pushfd" "pop eax" "mov ecx, eax" "xor eax, 40000h" "push eax" "popfd" \
    "pushfd" "pop eax" "popfd" "xor eax, ecx" "and eax, 40000h" \
    value [eax] modify [eax ecx];

static int lc(int c);

static int reent_service(u32 svc, struct svcregs *s)
{
    switch (svc) {
    case 0x06:                          /* Get_VMM_Reenter_Count -> ECX */
        s->ecx = reenter_count + (u32)r0_depth;
        ZF_SET(s, !s->ecx);
        return 1;
    case 0x07:                          /* Begin_Reentrant_Execution -> ECX the old count */
        s->ecx = reenter_count;
        reenter_count = 0;
        return 1;
    case 0x08:                          /* End_Reentrant_Execution: ECX */
        reenter_count = s->ecx;
        return 1;
    case 0x0B:                          /* Allocate_V86_Call_Back: EDX ref, ESI proc -> EAX seg:off */
        if (nv86cb >= W386_NV86CB || !s->esi) {
            trace("VMM: Allocate_V86_Call_Back: no more callbacks\n");
            s->eflags |= EFL_CF;
            return 1;
        }
        v86cbs[nv86cb].proc = s->esi;
        v86cbs[nv86cb].ref = s->edx;
        s->eax = (info->ldr_cs << 16) | (u16)(info->bp_off + W386_BP_V86CB + nv86cb++);
        return 1;
    case 0x0D:                          /* Call_When_VM_Returns: EAX time-out, EDX ref, ESI proc */
        if (cur_vm->ncwvr_new >= 4) { s->eflags |= EFL_CF; return 1; }
        cur_vm->cwvr_new_proc[cur_vm->ncwvr_new] = s->esi;
        cur_vm->cwvr_new_ref[cur_vm->ncwvr_new++] = s->edx;
        return 1;
    case 0x1A:                          /* Enable_VM_Ints: the client's IF */
        cur_vm->client->eflags |= EFL_IF;
        return 1;
    case 0x1B:                          /* Disable_VM_Ints: the client's IF off */
        cur_vm->client->eflags &= ~EFL_IF;
        return 1;
    /* semaphores (the VMM scheduler specification, 3): a count of tokens;
       a Wait without one services the VM's interrupts and events (an IRET
       in V86 mode with interrupts on, as Resume_Exec with nothing to
       call) until a Signal gives one, instead of switching to another VM.
       WfW 3.11's VRedir and NETBEUI.386 create theirs at start-up and wait
       for their network's completions, which come at interrupt and event
       time. UNVERIFIED: a wait for a signal from another VM (it would not
       come while this VM waits) */
    case 0x25: {                        /* Create_Semaphore: ECX the count -> EAX */
        s32 *sem = kmalloc(sizeof(s32));
        if (!sem) {
            s->eflags |= EFL_CF;
            return 1;
        }
        *sem = (s32)s->ecx;
        s->eax = (u32)sem;
        s->eflags &= ~EFL_CF;
        return 1;
    }
    case 0x26:                          /* Destroy_Semaphore: EAX */
        if (s->eax)
            kfree((void *)s->eax);
        return 1;
    case 0x27: {                        /* Wait_Semaphore: EAX, ECX flags */
        s32 *sem = (s32 *)s->eax;
        if (!sem)
            return 1;
        while (*sem <= 0) {
            struct cregs in;
            memset(&in, 0, sizeof(in));
            in.cs = info->ldr_cs;
            in.eip = info->bp_off + W386_BP_NOEMS;
            in.ds = in.es = xbuf_seg();
            v86_farcall(&in, 1);
        }
        (*sem)--;
        return 1;
    }
    case 0x28:                          /* Signal_Semaphore: EAX */
        if (s->eax)
            (*(s32 *)s->eax)++;
        return 1;
    case 0xAC: {                        /* Convert_Decimal_String: EDX the text -> EAX, EDX past it */
        const char *p = (const char *)s->edx;
        u32 n = 0;
        int neg = 0;
        if (*p == '-' || *p == '+') neg = *p++ == '-';
        for (; *p >= '0' && *p <= '9'; p++)
            n = n * 10 + (*p - '0');
        s->eax = neg ? (u32)-(s32)n : n;
        s->edx = (u32)p;
        return 1;
    }
    case 0xB0: {                        /* Convert_Hex_String: EDX the text -> EAX, EDX past it */
        /* (the VMM services specification: base 16, EDX after the last
           digit) */
        const char *p = (const char *)s->edx;
        u32 n = 0;
        for (;; p++) {
            int c = lc(*p), d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) break;
            n = n * 16 + d;
        }
        s->eax = n;
        s->edx = (u32)p;
        return 1;
    }
    case 0xB2: {                        /* Convert_Boolean_String: EDX the text -> EAX 0 or -1, carry if neither */
        const char *p = (const char *)s->edx;
        if (prof_word_(p, "yes") || prof_word_(p, "y") || prof_word_(p, "on") || prof_word_(p, "true")
            || prof_word_(p, "1")) s->eax = ~0u;
        else if (prof_word_(p, "no") || prof_word_(p, "n") || prof_word_(p, "off") || prof_word_(p, "false")
                 || prof_word_(p, "0")) s->eax = 0;
        else s->eflags |= EFL_CF;
        return 1;
    }
    case 0xBE:                          /* Fatal_Error_Handler: ESI the message (NUL ended) */
        fatal("%s\n", s->esi ? (const char *)s->esi : "Fatal error");
        return 1;
    case 0xBB: {                        /* Get_Machine_Info */
        /* EAX: DOS's version, the major one in AH (VXF on 3.1; WfW's NDIS
           reads it so); EBX: BL the BIOS's model byte (F000:FFFEh),
           BH DOS's OEM number, the high word GMIF_80486 (1), GMIF_PCXT (2:
           model FEh, FFh, FBh), GMIF_MCA (4: the configuration table's
           feature byte 1, bit 1), GMIF_EISA (8: "EISA" at F000:FFD9h);
           ECX: the BIOS's configuration table (INT 15h C0h, linear) or 0;
           EDX: the equipment word (a clean-room specification of 3.1's
           VMM) */
        u8 *t = (u8 *)info->rom_cfg_lin;
        u32 f = 0, model = *(u8 *)0xFFFFE;
        if (t && (t[5] & 0x02)) f |= 4;
        if (model == 0xFE || model == 0xFF || model == 0xFB) f |= 2;
        if (!memcmp((void *)0xFFFD9, "EISA", 4)) f |= 8;
        if (cpu_has_ac()) f |= 1;
        s->eax = info->dos_oem >> 16;
        s->ebx = (f << 16) | ((info->dos_oem & 0xFF) << 8) | model;
        s->ecx = info->rom_cfg_lin;
        s->edx = *(u16 *)0x410;
        return 1;
    }
    case 0xB5: {                        /* Get_Environment_String: ESI the name -> EDX the value */
        /* (the VMM services spec: the DOS environment WIN386 started
           with, CF when the name is not there; names compared without
           case, as DOS keeps them upper case) */
        const char *e = info->env_seg ? (const char *)((u32)info->env_seg << 4) : 0;
        const char *n = (const char *)s->esi;
        while (e && *e) {
            u32 k = 0;
            while (n[k] && e[k] && e[k] != '=' && lc(n[k]) == lc(e[k])) k++;
            if (!n[k] && e[k] == '=') { s->edx = (u32)(e + k + 1); return 1; }
            while (*e) e++;
            e++;
        }
        s->eflags |= EFL_CF;
        return 1;
    }
    case 0xB6:                          /* Get_Exec_Path: EDX WIN386.EXE's directory, ECX its length */
    case 0xB7: {                        /* Get_Config_Directory: EDX SYSTEM.INI's directory, ECX */
        /* (the VMM services spec; each with its trailing backslash) */
        const char *d = (const char *)(svc == 0xB6 ? info->exec_dir_lin : info->cfg_dir_lin);
        u32 k = 0;
        if (!d) { s->eflags |= EFL_CF; return 1; }
        while (d[k]) k++;
        s->edx = (u32)d;
        s->ecx = k;
        return 1;
    }
    case 0xB9:                          /* Get_PSP_Segment: EAX the loader's PSP */
        s->eax = info->psp;
        return 1;
    case 0xBA:                          /* Get_DOS_Vectors: EAX INT 21h's, EBX INT 2Fh's, as Windows found them */
        s->eax = info->dos_int21;
        s->ebx = info->dos_int2f;
        return 1;
    case 0xBF:                          /* Fatal_Memory_Error */
        fatal("There is not enough memory to run w16 in 386 enhanced mode.\n");
        return 1;
    case 0xDC:                          /* Get_Debug_Options: AL the letter -> ZF set if given */
        ZF_SET(s, 0);                   /* (w16's WIN386 takes no /D: switches) */
        return 1;
    }
    return 0;
}

/* ---- the debugging services and the stubbed 3.1 additions, as a retail
 * WIN386 has them (a clean-room specification of 3.1's VMM): with no
 * kernel debugger, Test_Debug_Installed answers ZF set (a debug VMM,
 * W16_DEBUG, answers that one is installed); the rest of the
 * debugging services (C2h-CCh, E1h-E7h, EDh-EEh) do nothing
 * (Queue_Debug_String, CAh, pops its 8 bytes: svc_ret8); D1h carry;
 * _MapFreePhysReg and _UnmapFreePhysReg EAX 0, _XchgFreePhysReg
 * EAX FFFFFFFFh; _SetFreePhysRegCalBk nothing. ---- */
static int debug_service(u32 svc, struct svcregs *s)
{
#ifdef W16_DEBUG
    /* a debug VMM (make W16_DEBUG=1): a debugger is installed, its output
       the VMM's trace; it has no input (In_Debug_Chr: no abort asked,
       Is_Debug_Chr: nothing waiting) */
    switch (svc) {
    case 0xC1:                          /* Test_Debug_Installed: one */
        ZF_SET(s, 0);
        return 1;
    case 0xC2:                          /* Out_Debug_String: ESI */
        if (s->esi)
            trace("%s", (const char *)s->esi);
        return 1;
    case 0xC3:                          /* Out_Debug_Chr: AL */
        trace("%c", (int)(s->eax & 0xFF));
        return 1;
    case 0xC4:                          /* In_Debug_Chr */
        s->eax &= ~0xFFu;
        ZF_SET(s, 0);
        return 1;
    case 0xE1:                          /* Is_Debug_Chr */
        ZF_SET(s, 1);
        return 1;
    }
#endif
    if (svc == 0xC1) {                  /* Test_Debug_Installed: none */
        ZF_SET(s, 1);
        return 1;
    }
    if ((svc >= 0xC2 && svc <= 0xCC) || (svc >= 0xE1 && svc <= 0xE7) || svc == 0xED || svc == 0xEE ||
        svc == 0xD9)
        return 1;
    switch (svc) {
    case 0xDE:                          /* _GetGlblRng0V86IntBase */
        /* where ring 0 reaches the current VM's V86 memory: linear 0 in
           w16 (the VM's own page table maps the first 4 MB) */
        s->eax = 0;
        return 1;
    case 0xDB:                          /* Get_Name_Of_Ugly_TSR: none known */
        ZF_SET(s, 1);
        return 1;
    case 0xE0: {                        /* GetSetDetailedVMError: EBX VM (0: the system), EAX, EDX */
        /* EAX 0 asks; 80000000h sets only the code's high bit; anything
           else sets the code and EDX the extra word. Back: EAX the code,
           EDX the extra word (SHELL's crash messages) */
        static u32 sys_code, sys_info;
        struct vm *v = s->ebx ? vm_of(s->ebx) : 0;
        u32 *code = v ? &v->err_code : &sys_code, *inf = v ? &v->err_info : &sys_info;
        if (s->ebx && !v) {
            s->eflags |= EFL_CF;
            return 1;
        }
        if (s->eax == 0x80000000u)
            *code |= 0x80000000u;
        else if (s->eax) {
            *code = s->eax;
            *inf = s->edx;
        }
        s->eax = *code;
        s->edx = *inf;
        return 1;
    }
    case 0xD1:                          /* (reserved) */
        s->eflags |= EFL_CF;
        return 1;
    case 0xD6:                          /* _MapFreePhysReg */
    case 0xD7:                          /* _UnmapFreePhysReg */
        s->eax = 0;
        return 1;
    case 0xD8:                          /* _XchgFreePhysReg */
        s->eax = 0xFFFFFFFFu;
        return 1;
    }
    return 0;
}

static int vec_hooked31(u32 v)
{
    return v == 0x10 || v == 0x13 || v == 0x15 || v == 0x1C || v == 0x21 || v == 0x25
        || v == 0x26 || v == 0x2F || v == 0x31 || v == 0x33 || v == 0x41;
}

static int pmint_service(u32 svc, struct svcregs *s)
{
    u32 v = s->eax & 0xFF;
    switch (svc) {
    case 0x0C:                          /* Allocate_PM_Call_Back: EDX ref, ESI proc -> EAX sel:off */
        if (npmcb >= NPMCB || !s->esi) {
            trace("VMM: Allocate_PM_Call_Back: no more callbacks\n");
            s->eflags |= EFL_CF;
            return 1;
        }
        pmcbs[npmcb].proc = s->esi;
        pmcbs[npmcb].ref = s->edx;
        /* 2 bytes apart, as Windows 3.1's (VXC.386: two in a row) */
        s->eax = ((u32)SEL_PMBP << 16) | (PMBP_CB + 2 * npmcb++);
        return 1;
    case 0x42:                          /* Get_V86_Int_Vector: EAX -> CX:EDX (the VM's IVT) */
        s->ecx = *(u16 *)(v * 4 + 2);
        s->edx = *(u16 *)(v * 4);
        return 1;
    case 0x43:                          /* Set_V86_Int_Vector: EAX, CX:EDX */
        /* (the current VM's IVT; during initialisation the System VM's,
           which DOS VMs start from: WfW 3.11's IFSMgr hooks INT 13h so in
           its Init_Complete) */
        *(u16 *)(v * 4) = (u16)s->edx;
        *(u16 *)(v * 4 + 2) = (u16)s->ecx;
        return 1;
    case 0x44:                          /* Get_PM_Int_Vector: EAX -> CX:EDX, ZF the default */
        /* ZF clear for a vector a device has hooked. Windows 3.1's own
         * devices have hooked 10h, 13h, 15h, 1Ch, 21h, 25h, 26h, 2Fh, 31h,
         * 33h and 41h before any other device starts (VXC.386: ZF set for
         * 08h, 09h, 16h, 23h, 24h, 28h, 4Bh, 5Ch, 60h, 67h, 70h, 74h, FEh);
         * w16's host serves those in its default handlers (dpmi.c), so
         * they are reported as hooked the same */
        s->ecx = cur_vm->pmvec_sel[v] & 0xFFFF;
        s->edx = cur_vm->pmvec_off[v];
        ZF_SET(s, dpmi_pmvec_default(v) && !vec_hooked31(v));
        return 1;
    case 0x45:                          /* Set_PM_Int_Vector: EAX, CX:EDX */
        /* before Sys_VM_Init the DDK makes it every VM's default (a DOS
         * VM's client starts with that table: dpmi.c); later the current
         * VM's alone */
        cur_vm->pmvec_sel[v] = s->ecx & 0xFFFF;
        cur_vm->pmvec_off[v] = s->edx;
        if (!sys_vm_init_sent) {
            pmdef_sel[v] = s->ecx & 0xFFFF;
            pmdef_off[v] = s->edx;
        }
        if (info->trace == 1) trace("VMM: PM vector %x -> %x:%x\n", v, s->ecx & 0xFFFF, s->edx);
        return 1;
    }
    return 0;
}

/* ---- Simulate_Int, Simulate_Iret, Simulate_Far_Call/Jmp/Ret/Ret_N,
 * Simulate_Push, Simulate_Pop (the DDK): on the current VM's client
 * registers, in V86 or protected mode as the VM is. (Simulate_Push and
 * Simulate_Far_Call inside a nested execution block: nest_service.) In
 * protected mode the words are the client's size; an interrupt keeps the
 * client's IF, as w16's software interrupts do there (dpmi.c), and takes
 * the vector from the protected-mode table ---- */
static int sim_service(u32 svc, struct svcregs *s)
{
    struct client_regs *c = cur_vm->client;
    struct cregs r;
    int v86 = (c->eflags & EFL_VM) != 0;
    u32 a, b;

    if (svc < 0x46 || svc > 0x4E || svc == 0x4C) return 0;
    memset(&r, 0, sizeof(r));
    client_store(&r, c);
#define SPUSH(x) (v86 ? v86_push16(&r, (u16)(x)) : dpmi_client_push(&r, (x)))
#define SPOP()   (v86 ? (u32)v86_pop16(&r) : dpmi_client_pop(&r))
    switch (svc) {
    case 0x46:                          /* Simulate_Int: EAX */
        a = s->eax & 0xFF;
        if (v86) {
            client_fill(c, &r);
            if (vxd_v86_int_hooks(&r, a)) { client_fill(c, &r); return 1; }
            SPUSH(r.eflags);
            SPUSH(r.cs);
            SPUSH(r.eip);
            r.eflags &= ~(EFL_IF | EFL_TF);
            b = *(u32 *)vm_lin(cur_vm, a * 4);
            r.cs = b >> 16;
            r.eip = b & 0xFFFF;
        } else {
            SPUSH(r.eflags & ~EFL_IOPL);
            SPUSH(r.cs);
            SPUSH(r.eip);
            r.eflags &= ~EFL_TF;
            r.cs = cur_vm->pmvec_sel[a];
            r.eip = cur_vm->pmvec_off[a];
        }
        break;
    case 0x47:                          /* Simulate_Iret */
        r.eip = SPOP();
        r.cs = SPOP();
        a = SPOP() & 0xFFFF & ~EFL_IOPL;
        r.eflags = (r.eflags & (0xFFFF0000u | EFL_IOPL)) | a;
        if (!v86) r.eflags &= ~EFL_IOPL;
        break;
    case 0x48:                          /* Simulate_Far_Call: CX:EDX */
        SPUSH(r.cs);
        SPUSH(r.eip);
        /* fall through */
    case 0x49:                          /* Simulate_Far_Jmp: CX:EDX */
        r.cs = s->ecx & 0xFFFF;
        r.eip = v86 ? (s->edx & 0xFFFF) : s->edx;
        break;
    case 0x4A:                          /* Simulate_Far_Ret */
    case 0x4B:                          /* Simulate_Far_Ret_N: EAX bytes more */
        r.eip = SPOP();
        r.cs = SPOP();
        a = svc == 0x4B ? s->eax : 0;
        if (v86 || !(cur_vm->client32 || seg_32(r.ss))) SETW(r.esp, r.esp + a);
        else r.esp += a;
        break;
    case 0x4D:                          /* Simulate_Push: EAX */
        SPUSH(s->eax);
        break;
    case 0x4E:                          /* Simulate_Pop -> EAX */
        s->eax = SPOP();
        break;
    default:
        return 0;
    }
#undef SPUSH
#undef SPOP
    client_fill(c, &r);
    return 1;
}

/* ---- _MapPhysToLinear here (the device-memory area after the window,
 * which memsvc.c's blocks share: vmm_lin_reserve); the rest of the
 * memory services are memsvc.c's ---- */
/* physical memory outside the window (device memory) mapped for
 * _MapPhysToLinear, after the window's last page, each range once */
static u32 physmap_next;
static struct { u32 phys, n, lin; } physmaps[16];
static u32 nphysmaps;

/* [w16] vmmtrace=3: a device's first _MapPhysToLinear of the VMM's own
 * memory gets an alias of the whole window (every page of it, not
 * present, at the same offsets as in the window); each read or write of
 * it there faults, is traced (the physical address, the dword there, the
 * device's EIP) and is let through for one instruction (the trap flag).
 * A device that finds more of the VMM's memory from the address it got
 * (another page by its physical address) shows that too. A debugging aid
 * for the VMM's memory a device looks at (black box: what it reads, not
 * its code) */
static u32 watch_lin, watch_size, watch_armed, *watch_pte;

int vxd_watch_fault(u32 vec, u32 *eflags, u32 eip)
{
    u32 a = get_cr2();
    if (!watch_lin) return 0;
    if (vec == 14 && !watch_armed && a >= watch_lin && a - watch_lin < watch_size) {
        u32 pg = a & ~0xFFFu, phys = info->xms_phys + (pg - watch_lin);
        watch_pte = (u32 *)phys_to_lin(vmm_pdir_entry_get(pg >> 22) & ~0xFFFu) + ((pg >> 12) & 0x3FF);
        trace("VMM: watch: %s at %x: phys %x = %x\n", vxd_owner(eip), eip,
              phys + (a & 0xFFF), *(u32 *)phys_to_lin(phys + (a & 0xFFC)));
        *watch_pte = phys | 3;
        *eflags |= EFL_TF;
        watch_armed = 1;
        return 1;
    }
    if (vec == 1 && watch_armed) {
        *watch_pte = (*watch_pte & ~1u) | 2;   /* not present again */
        vmm_flush_tlb();
        *eflags &= ~EFL_TF;
        watch_armed = 0;
        return 1;
    }
    return 0;
}

/* n pages of linear space in the device-memory area, for memsvc.c's
 * blocks (their page tables made as their pages come); 0 if none left */
u32 vmm_lin_reserve(u32 n)
{
    u32 lin;
    if (!physmap_next) physmap_next = W386_VMM_LIN + ((info->xms_size + 0x3FFFFFu) & ~0x3FFFFFu);
    lin = physmap_next;
    /* up to the VMs' high linear windows, less the top that map_phys's
     * watch takes ([w16] vmmtrace=3) as large as the window: always taken
     * off before, which with a window of 512 MB or more left no space at
     * all here */
    if (!n || n > 0x40000 || lin + n * 4096 < lin
        || lin + n * 4096 > W386_VMM_LIN + W386_WINDOW_MAX - (watch_on ? (info->xms_size + 0x3FFFFFu) & ~0x3FFFFFu : 0))
        return 0;
    physmap_next += n * 4096;
    return lin;
}

static u32 map_phys(u32 phys, u32 bytes)
{
    u32 first = phys & ~0xFFFu, n = ((phys & 0xFFF) + bytes + 0xFFF) >> 12, i, lin;
    if (bytes && phys + bytes - 1 < phys) return 0xFFFFFFFFu;   /* past 4 GB (3.1: -1, VXH) */
    /* (a range of nearly 4 GB: its page count wrapped to 0, an outside
     * audit's L8; more than the linear space can hold anyway) */
    if (bytes > 0xFFFFF000u - (phys & 0xFFF)) return 0xFFFFFFFFu;
    if (!bytes) n = 1;
    if (watch_on && !watch_lin && first >= info->xms_phys
        && phys + bytes <= info->xms_phys + info->xms_size) {
        if (!physmap_next) physmap_next = W386_VMM_LIN + ((info->xms_size + 0x3FFFFFu) & ~0x3FFFFFu);
        watch_lin = W386_VMM_LIN + W386_WINDOW_MAX - ((info->xms_size + 0x3FFFFFu) & ~0x3FFFFFu);   /* (the top: away from the rest) */
        watch_size = info->xms_size & ~0xFFFu;
        for (i = 0; i < watch_size; i += 4096) {
            map_page_noflush(watch_lin + i, info->xms_phys + i, 3);
            map_page_noflush(watch_lin + i, info->xms_phys + i, 2);  /* (the entry, not present) */
        }
        vmm_flush_tlb();
    }
    if (watch_lin && first >= info->xms_phys && phys + bytes <= info->xms_phys + info->xms_size)
        return watch_lin + (phys - info->xms_phys);
    if (first >= info->xms_phys && phys + bytes <= info->xms_phys + info->xms_size)
        return phys_to_lin(phys);
    for (i = 0; i < nphysmaps; i++)
        if (first >= physmaps[i].phys && first + n * 4096 <= physmaps[i].phys + physmaps[i].n * 4096)
            return physmaps[i].lin + (phys - physmaps[i].phys);
    if (!physmap_next) physmap_next = W386_VMM_LIN + ((info->xms_size + 0x3FFFFFu) & ~0x3FFFFFu);
    if (nphysmaps == sizeof(physmaps) / sizeof(physmaps[0])
        || physmap_next + n * 4096 > W386_VMM_LIN + W386_WINDOW_MAX || physmap_next + n * 4096 < physmap_next)
        return 0xFFFFFFFFu;
    lin = physmap_next;
    for (i = 0; i < n; i++)
        if (!map_page(lin + i * 4096, first + i * 4096, 3)) return 0xFFFFFFFFu;
    physmaps[nphysmaps].phys = first;
    physmaps[nphysmaps].n = n;
    physmaps[nphysmaps++].lin = lin;
    physmap_next += n * 4096;
    return lin + (phys & 0xFFF);
}

/* the heap (the DDK's _HeapAllocate, _HeapReAllocate, _HeapFree,
 * _HeapGetSize): the VMM's own blocks (kmalloc, always zeroed), the size
 * asked kept in the block's header (its third dword). Visual C++ 1.52's
 * VMB.386 allocates so once Windows runs; w16 stopped there before */
#define HeapZeroReInit 0x00000002u      /* (HeapZeroInit 1: kmalloc zeroes anyway) */
#define HeapNoCopy     0x00000004u
static u32 heap_alloc(u32 n)
{
    u32 *p;
    if (!n || n > 0x01000000u || (p = kmalloc(n)) == NULL) return 0;
    p[-2] = n;
    return (u32)p;
}

static int heap_service(u32 svc, struct svcregs *s)
{
    u32 *arg = (u32 *)(s + 1) + 1;
    switch (svc) {
    case 0x4F:                          /* _HeapAllocate(nbytes, flags) */
        s->eax = heap_alloc(arg[0]);
        return 1;
    case 0x50: {                        /* _HeapReAllocate(hAddress, nbytes, flags) */
        u32 old = arg[0], n = arg[1], nu, os;
        if (!old) { s->eax = 0; return 1; }
        os = ((u32 *)old)[-2];
        nu = heap_alloc(n);
        if (nu && !(arg[2] & HeapNoCopy)) memcpy((void *)nu, (void *)old, os < n ? os : n);
        if (nu && (arg[2] & HeapZeroReInit)) memset((void *)nu, 0, n);
        if (nu) kfree((void *)old);
        s->eax = nu;
        return 1;
    }
    case 0x51:                          /* _HeapFree(hAddress, flags) */
        if (arg[0]) kfree((void *)arg[0]);
        s->eax = arg[0] != 0;
        return 1;
    case 0x52:                          /* _HeapGetSize(hAddress, flags) */
        s->eax = arg[0] ? ((u32 *)arg[0])[-2] : 0;
        return 1;
    }
    return 0;
}

static int page_service(u32 svc, struct svcregs *s)
{
    u32 *arg = (u32 *)(s + 1) + 1;      /* after the return address */
    if (heap_service(svc, s)) return 1;
    if (memsvc_service(svc, s)) return 1;
    if (svc == 0x6C) {                  /* _MapPhysToLinear(PhysAddr, nBytes, flags) */
        s->eax = map_phys(arg[0], arg[1]);
        if (info->trace == 1)
            trace("VMM: _MapPhysToLinear(%x, %x, %x) by %s: %x\n", arg[0], arg[1], arg[2],
                  vxd_owner(*(u32 *)(s + 1)), s->eax);
        return 1;
    }
    return 0;
}

/* ---- Hook_V86_Int_Chain (the DDK): procedures called for a software
 * interrupt in V86 mode, the last installed first, with EAX the vector,
 * EBX the VM, EBP its client registers; carry clear: serviced, no
 * reflection. (Simulated hardware interrupts do not go through them here:
 * UNVERIFIED that any device w16 runs needs it) ---- */
struct v86hook { struct v86hook *next; u32 vec, proc; };
static struct v86hook *v86hooks;

int vxd_v86_int_hooks(struct cregs *r, int vec)
{
    struct v86hook *h;
    struct client_regs *c, outer;
    struct cregs *held;
    struct svcregs s;
    int done = 0;
    for (h = v86hooks; h && h->vec != (u32)vec; h = h->next)
        ;
    if (!h) return 0;
    c = cur_vm->client;
    outer = *c;
    client_fill(c, r);
    /* The VM's registers are in the client's until the procedures are done:
     * an interrupt simulated into *r meanwhile would be lost when they are
     * stored, and stay in service for ever. (IFSMGR's INT 2Ah hook, which
     * DOS calls all the time while it waits for a key: a timer tick went,
     * and after it the DOS box got no key and hardly any time.) The trap's
     * end delivers it. */
    held = vmm_hold_delivery(NULL);
    for (; h && !done; h = h->next) {
        if (h->vec != (u32)vec) continue;
        memset(&s, 0, sizeof(s));
        s.eax = vec;
        s.ebx = VMH(cur_vm);
        s.ebp = (u32)c;
        vmm_call_proc(h->proc, &s);
        done = !(s.eflags & EFL_CF);
    }
    vmm_hold_delivery(held);
    client_store(r, c);
    *c = outer;
    vxd_exec_mode();
    return done;
}

static int v86hook_service(u32 svc, struct svcregs *s)
{
    struct v86hook *h;
    if (svc != 0x41) return 0;                  /* Hook_V86_Int_Chain: EAX, ESI */
    if (s->eax > 0xFF || !s->esi || (h = kmalloc(sizeof(*h))) == NULL) { s->eflags |= EFL_CF; return 1; }
    h->vec = s->eax;
    h->proc = s->esi;
    h->next = v86hooks;
    v86hooks = h;
    return 1;
}

/* ---- Hook_PM_Fault (80h), Hook_V86_Fault (7Fh), Hook_VMM_Fault (81h),
 * the DDK's: EAX the fault (not 2, at most 4Fh, else carry), ESI the
 * handler; ESI back the previous one. A handler is called with interrupts
 * off, EBX the current VM, EBP its client registers; it handles the fault
 * and returns, or chains to the previous one with every register kept.
 * The DDK has the VMM's own handlers come first; w16's (the CLI/STI and
 * breakpoint traps, I/O trapping, the pager) are done before any hook, and
 * what none of them takes goes down the chain. The first handler hooked
 * for a fault is handed, as its "previous" one, an entry of the VMM's that
 * does what w16 does without hooks (DPMI: the client's exception handler,
 * or the end of the program), so that a device that chains gets that.
 * W32S.386 (Win32s 1.30c) hooks protected-mode faults at
 * Sys_Critical_Init. UNVERIFIED: whether Windows 3.1 hands a device
 * hooking at Sys_Critical_Init a previous handler (the DDK says its
 * handlers are installed later). V86 faults go the same way (vxd_v86_fault:
 * after the breakpoints, INT n, HLT and I/O trapping; its chain's end
 * reflects the fault or ends the VM as before), and the VMM's own faults
 * (vxd_vmm_fault: after the pager and the hooked pages, before w16 stops
 * with "exception ...") ---- */
#define NFAULTS 0x60                    /* 3.1 took 50h too (VXH), past the DDK's 4Fh */
#define FAULT_DEV 0x7F16                /* w16's own: the default handlers' slots (PM) */
#define FAULT_DEV_V86 0x7F17            /* (V86) */
#define FAULT_DEV_VMM 0x7F18            /* (the VMM's own faults) */
static u32 pm_fault_hook[NFAULTS], v86_fault_hook[NFAULTS], vmm_fault_hook[NFAULTS];
static u32 *fault_default;              /* FAULT_DEV's slots: the default per fault */
static u32 *fault_default_v86, *fault_default_vmm;
static int fault_reached_default;       /* a V86 or VMM chain ended at w16's own handling */
static u32 fault_err;                   /* the error code of the fault going down the chain */

static int fault_service(u32 svc, struct svcregs *s)
{
    u32 *t;
    switch (svc) {
    case 0x7F: t = v86_fault_hook; break;
    case 0x80: t = pm_fault_hook; break;
    case 0x81: t = vmm_fault_hook; break;
    default: return 0;
    }
    if (s->eax == 2 || s->eax >= NFAULTS || !s->esi) { s->eflags |= EFL_CF; return 1; }
    if (!fault_default) {
        fault_default = make_slots(FAULT_DEV, NFAULTS);
        fault_default_v86 = make_slots(FAULT_DEV_V86, NFAULTS);
        fault_default_vmm = make_slots(FAULT_DEV_VMM, NFAULTS);
    }
    if (info->trace == 1)
        trace("VMM: %s fault %x hooked by %s: %x\n", svc == 0x7F ? "V86" : svc == 0x80 ? "PM" : "VMM",
              s->eax, vxd_owner(s->esi), s->esi);
    {
        u32 prev = t[s->eax];
        /* the first one hooked gets w16's own handling as its previous
         * (3.1 handed a device hooking V86 fault 06h at Device_Init a
         * previous handler, VXH) */
        if (!prev) prev = svc == 0x80 ? fault_default[s->eax]
                        : svc == 0x7F ? fault_default_v86[s->eax] : fault_default_vmm[s->eax];
        t[s->eax] = s->esi;
        s->esi = prev;
    }
    s->eflags &= ~EFL_CF;
    return 1;
}

/* a protected-mode client's fault that the VMM itself did not take: the
 * devices' handlers, else (and at the chain's end) the DPMI host's */
void vxd_pm_fault(struct cregs *r, int vec, u32 err)
{
    struct client_regs *c, outer;
    struct svcregs s;
    u32 saved_err = fault_err;
    if (vec >= NFAULTS || !pm_fault_hook[vec]) { dpmi_exception(r, vec, err); return; }
    c = cur_vm->client;
    outer = *c;
    client_fill(c, r);
    memset(&s, 0, sizeof(s));
    s.ebx = VMH(cur_vm);
    s.ebp = (u32)c;
    fault_err = err;
    vmm_call_proc(pm_fault_hook[vec], &s);
    fault_err = saved_err;
    client_store(r, c);
    *c = outer;
    vxd_exec_mode();
}

/* the default handler's entry, called by a device's handler that chains:
 * the fault as w16 takes it without hooks, on the client registers at EBP */
static void fault_default_call(u32 vec, struct svcregs *s)
{
    struct client_regs *c = (struct client_regs *)s->ebp;
    struct cregs t;
    memset(&t, 0, sizeof(t));
    client_store(&t, c);
    dpmi_exception(&t, vec, fault_err);
    client_fill(c, &t);
}

/* a V86 fault w16's own handling did not take (an invalid opcode that is
 * no breakpoint, a #GP or page fault that would end the VM, ...): the
 * devices' handlers (Hook_V86_Fault), EBX the VM, EBP its client
 * registers. 1 if one of them took it (r has what it left); 0 if the
 * chain ended at w16's own handling (fault_reached_default) or there is
 * none: the caller does what it did without hooks */
int vxd_v86_fault(struct cregs *r, int vec, u32 err)
{
    struct client_regs *c, outer;
    struct svcregs s;
    u32 saved_err = fault_err;
    int saved = fault_reached_default, took;
    if (vec >= NFAULTS || !v86_fault_hook[vec]) return 0;
    c = cur_vm->client;
    outer = *c;
    client_fill(c, r);
    memset(&s, 0, sizeof(s));
    s.ebx = VMH(cur_vm);
    s.ebp = (u32)c;
    fault_err = err;
    fault_reached_default = 0;
    vmm_call_proc(v86_fault_hook[vec], &s);
    took = !fault_reached_default;
    fault_reached_default = saved;
    fault_err = saved_err;
    if (took) client_store(r, c);
    *c = outer;
    vxd_exec_mode();
    return took;
}

/* a fault in the VMM's or a device's own code that w16 did not take (a
 * page fault not the pager's or a hooked page's): the devices' handlers
 * (Hook_VMM_Fault), EBX the current VM, EBP the trap frame (w16's, not
 * 3.1's re-entrant frame: UNVERIFIED that a device reads it). 1 if one
 * took it: the instruction runs again */
int vxd_vmm_fault(void *frame, int vec)
{
    struct svcregs s;
    int saved = fault_reached_default, took;
    if (vec >= NFAULTS || !vmm_fault_hook[vec]) return 0;
    memset(&s, 0, sizeof(s));
    s.ebx = VMH(cur_vm);
    s.ebp = (u32)frame;
    fault_reached_default = 0;
    vmm_call_proc(vmm_fault_hook[vec], &s);
    took = !fault_reached_default;
    fault_reached_default = saved;
    return took;
}

/* ---- the profile services (SYSTEM.INI): Get_Profile_String (B3h),
 * Get_Next_Profile_String (B4h), Get_Profile_Decimal_Int (ABh),
 * Get_Profile_Hex_Int (AFh), Get_Profile_Boolean (B1h), from the DDK's
 * descriptions. The loader's copy of the file is copied once, each line
 * ended with a NUL, so that a value is a string the caller can keep; the
 * section NULL is [386Enh]; keys and sections ignore case; the first
 * entry of the key counts (Get_Next_Profile_String: the next) ---- */
static char *prof;
static u32 prof_len;

static int lc(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int prof_eq(const char *a, const char *b, u32 n)
{
    while (n--) if (lc(*a++) != lc(*b++)) return 0;
    return 1;
}
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }

static void prof_init(void)
{
    u32 i;
    if (prof || !info->ini_lin || !info->ini_len) return;
    prof = kmalloc(info->ini_len + 2);
    if (!prof) return;
    memcpy(prof, (void *)info->ini_lin, info->ini_len);
    prof_len = info->ini_len;
    prof[prof_len] = prof[prof_len + 1] = 0;
    for (i = 0; i < prof_len; i++) if (prof[i] == '\r' || prof[i] == '\n' || prof[i] == 0x1A) prof[i] = 0;
}

/* the value of the first entry key in section sec after position from
 * (0: the start), or NULL */
static char *prof_find(const char *sec, const char *key, char *from)
{
    u32 i = 0, kn = slen(key), sn = sec ? slen(sec) : 6;
    int in = 0;
    prof_init();
    if (!prof) return NULL;
    if (!sec) sec = "386Enh";
    while (i < prof_len) {
        char *l = prof + i, *p = l;
        u32 n = slen(l);
        i += n + 1;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '[') {
            in = prof_eq(p + 1, sec, sn) && p[1 + sn] == ']';
            continue;
        }
        if (!in || !prof_eq(p, key, kn)) continue;
        p += kn;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '=') continue;
        p++;
        while (*p == ' ' || *p == '\t') p++;
        if (from && p <= from) continue;
        return p;
    }
    return NULL;
}

/* Get_Next_Profile_String: the next entry key after the one whose value
 * is at from, in from's own section (the DDK: the entry that follows the
 * one given; before, always looked for in [386Enh], an outside audit's
 * M12), or NULL */
static char *prof_next(const char *key, char *from)
{
    u32 i = 0, kn = slen(key);
    int seen = 0;
    prof_init();
    if (!prof || from < prof || from >= prof + prof_len) return NULL;
    while (i < prof_len) {
        char *l = prof + i, *p = l;
        u32 n = slen(l);
        i += n + 1;
        if (from >= l && from <= l + n) { seen = 1; continue; }
        if (!seen) continue;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '[') return NULL;
        if (!prof_eq(p, key, kn)) continue;
        p += kn;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '=') continue;
        p++;
        while (*p == ' ' || *p == '\t') p++;
        return p;
    }
    return NULL;
}

/* a whole word of a value: w, then its end, a blank or a comment */
static int prof_word(const char *v, const char *w);
static int prof_word_(const char *v, const char *w) { return prof_word(v, w); }
static int prof_word(const char *v, const char *w)
{
    u32 n = slen(w);
    return prof_eq(v, w, n) && (!v[n] || v[n] == ' ' || v[n] == '\t' || v[n] == ';');
}

static int prof_service(u32 svc, struct svcregs *s)
{
    int neg = 0;
    char *v;
    u32 n = 0;
    int any = 0, ok = 1;
    switch (svc) {
    case 0xB3:                          /* Get_Profile_String: EDX default, ESI, EDI */
        v = prof_find((const char *)s->esi, (const char *)s->edi, NULL);
        if (v) s->edx = (u32)v; else s->eflags |= EFL_CF;
        return 1;
    case 0xB4:                          /* Get_Next_Profile_String: EDX the last, EDI */
        v = prof_next((const char *)s->edi, (char *)s->edx);
        if (v) s->edx = (u32)v; else s->eflags |= EFL_CF;
        return 1;
    case 0xAD: {                        /* Get_Profile_Fixed_Point: EAX default, ECX decimals */
        /* the DDK: digits, a point, digits, a sign before them; EAX the
         * number times 10 ** ECX, more decimals than that dropped */
        u32 places = s->ecx;
        int point = 0;
        v = prof_find((const char *)s->esi, (const char *)s->edi, NULL);
        s->eflags &= ~EFL_ZF;
        if (!v) { s->eflags |= EFL_CF; return 1; }
        if (!*v) { s->eflags |= EFL_ZF; return 1; }
        if (*v == '+' || *v == '-') neg = *v++ == '-';
        for (; ; v++) {
            if (*v == '.' && !point) { point = 1; continue; }
            if (*v < '0' || *v > '9') break;
            any = 1;
            if (point && !places) continue;
            n = n * 10 + *v - '0';
            if (point) places--;
        }
        if (*v && *v != ' ' && *v != '\t' && *v != ';') ok = 0;
        while (places--) n *= 10;
        if (any && ok) s->eax = neg ? (u32)-(s32)n : n; else s->eflags |= EFL_CF;
        return 1;
    }
    case 0xAB:                          /* Get_Profile_Decimal_Int: EAX default */
    case 0xAF:                          /* Get_Profile_Hex_Int */
    case 0xB1:                          /* Get_Profile_Boolean */
        v = prof_find((const char *)s->esi, (const char *)s->edi, NULL);
        s->eflags &= ~EFL_ZF;
        if (!v) { s->eflags |= EFL_CF; return 1; }
        if (!*v) { s->eflags |= EFL_ZF; return 1; }   /* there, no value */
        if (svc == 0xB1) {
            /* the DDK's strings, whole (before, "on" took "only" and Y
             * and N were not taken: M12) */
            if (prof_word(v, "yes") || prof_word(v, "y") || prof_word(v, "on") || prof_word(v, "true")
                || prof_word(v, "1")) s->eax = ~0u;
            else if (prof_word(v, "no") || prof_word(v, "n") || prof_word(v, "off") || prof_word(v, "false")
                     || prof_word(v, "0")) s->eax = 0;
            else s->eflags |= EFL_CF;
            return 1;
        }
        /* a decimal number may have a sign (the DDK) */
        if (svc == 0xAB && (*v == '+' || *v == '-')) neg = *v++ == '-';
        for (; *v; v++) {
            int d = *v >= '0' && *v <= '9' ? *v - '0'
                  : svc == 0xAF && lc(*v) >= 'a' && lc(*v) <= 'f' ? lc(*v) - 'a' + 10 : -1;
            if (d < 0) { if (*v != ' ' && *v != '\t' && *v != ';' && !(svc == 0xAF && lc(*v) == 'h')) ok = 0; break; }
            n = n * (svc == 0xAF ? 16 : 10) + d;
            any = 1;
        }
        if (any && ok) s->eax = neg ? (u32)-(s32)n : n; else s->eflags |= EFL_CF;
        return 1;
    }
    return 0;
}

/* ---- the VMM's services ---- */
void __cdecl svc_dispatch(struct svcregs *s)
{
    u32 dev = s->id >> 16, svc = s->id & 0xFFFF;

    /* Log_Proc_Call: the debugging VMM's call log (the DDK: BeginProc
     * calls it in a device built with DEBUG; CVW1.386 at each of its
     * procedures); a retail VMM keeps no log: every register and flag as
     * it was */
    if (dev == 1 && svc == 0xCB) return;
    s->eflags &= ~EFL_CF;
    if (dev == 1 && vm_service(svc, s)) return;
    if (dev == 1) switch (svc) {
    case 0x0000:                        /* Get_VMM_Version: 3.10 (3.11 for WfW 3.11), debug revision 0 */
        s->eax = (s->eax & 0xFFFF0000u) | (info->win_ver ? info->win_ver : 0x030A);
        s->ecx = 0;
        return;
    case 0x001C: {                      /* Map_Flat: AH, AL offsets in Client_Reg_Struc (AL FFh: offset 0) */
        u8 *c = (u8 *)cur_vm->client;
        u32 seg = *(u16 *)(c + ((s->eax >> 8) & 0xFF));
        u32 off = (s->eax & 0xFF) == 0xFF ? 0 : *(u32 *)(c + (s->eax & 0xFF));
        if (cur_vm->client->eflags & EFL_VM) s->eax = ((seg & 0xFFFF) << 4) + (off & 0xFFFF);
        else if (!sel_present(seg)) s->eax = 0xFFFFFFFFu;  /* the DDK: -1 for an invalid selector */
        else s->eax = sel_base(seg) + (cur_vm->client32 ? off : (off & 0xFFFF));
        return;
    }
    case 0x0093: {                      /* System_Control: EAX the message, EBX the VM */
        struct vm *v = vm_of(s->ebx);
        if (!v) v = cur_vm;
        if (vxd_send(s->eax, v, s->edx, s->esi, s->edi)) s->eflags |= EFL_CF;
        return;
    }
    case 0x0090: {                      /* Hook_Device_Service: EAX the service, ESI the hook */
        /* the DDK: the hook replaces the service in its table, ESI back
         * the procedure it replaced (the hook chains to it); carry for a
         * service that is not there. The calls already linked go through
         * the table's slot, so they reach the hook too */
        u32 hdev = s->eax >> 16, hsvc = s->eax & 0xFFFF, *slot = NULL, old;
        struct ddb *d;
        if (hdev == 1 && hsvc < VMM_SERVICES) slot = &vmm_slots[hsvc];
        else if (hdev != 1 && (d = find_dev(hdev)) != NULL && hsvc < d->svc_count && d->svc_table)
            slot = (u32 *)(d->svc_table + hsvc * 4);
        if (!slot || !*slot || !s->esi) { s->eflags |= EFL_CF; return; }
        old = *slot;
        *slot = s->esi;
        s->esi = old;
        return;
    }
    case 0x0091:                        /* Hook_Device_V86_API: EAX the device, ESI the hook */
    case 0x0092: {                      /* Hook_Device_PM_API */
        /* the device's API procedure swapped for ESI, ESI back the old
           one (the hook chains to it); carry for device 0 or one not
           loaded (a clean-room specification of 3.1's VMM). Calls reach
           the hook: the API's dispatch reads the DDB each time */
        struct ddb *d = s->eax ? find_dev(s->eax & 0xFFFF) : NULL;
        u32 *slot, old;
        if (!d) { s->eflags |= EFL_CF; return; }
        slot = svc == 0x0091 ? &d->v86_api : &d->pm_api;
        old = *slot;
        *slot = s->esi;
        s->esi = old;
        return;
    }
    case 0x004C:                        /* Build_Int_Stack_Frame: CX:EDX the routine */
        if (nest_build_int(s->ecx & 0xFFFF, s->edx)) return;
        if (!vmm_build_int(s->ecx & 0xFFFF, s->edx)) s->eflags |= EFL_CF;
        trace("VMM: Build_Int_Stack_Frame %x:%x%s\n", s->ecx & 0xFFFF, s->edx, (s->eflags & EFL_CF) ? " (not in PM)" : "");
        return;
    }
    if (dev == 1 && list_service(svc, s)) return;
    if (dev == 1 && prof_service(svc, s)) return;
    if (dev == 1 && io_service(svc, s)) return;
    if (dev == 1 && tmo_service(svc, s)) return;
    if (dev == 1 && nest_service(svc, s)) return;
    if (dev == 1 && sim_service(svc, s)) return;
    if (dev == 1 && pmint_service(svc, s)) return;
    if (dev == 1 && reent_service(svc, s)) return;
    if (dev == 1 && debug_service(svc, s)) return;
    if (dev == 1 && page_service(svc, s)) return;
    if ((dev == 1 || dev == 7) && pager_service(dev, svc, s)) return;
    if (dev == 1 && v86hook_service(svc, s)) return;
    if (dev == 1 && fault_service(svc, s)) return;
    if (dev == FAULT_DEV && svc < NFAULTS) { fault_default_call(svc, s); return; }
    if ((dev == FAULT_DEV_V86 || dev == FAULT_DEV_VMM) && svc < NFAULTS) { fault_reached_default = 1; return; }
    if (dev == 5) { vtd_service(svc, s); return; }
    if (dev == 0x06) { v86mm_service(svc, s); return; }
    if (dev == 0x15) { dosmgr_service(svc, s); return; }
    if (dev == 0x17) {
        if (!shell_service(svc, s)) {
            trace("VMM: SHELL service %x is not implemented (called by %s at %x)\n", svc,
                  vxd_owner(*(u32 *)(s + 1)), *(u32 *)(s + 1));
            s->eflags |= EFL_CF;
        }
        return;
    }
    if (dev == 0x0A) {
        /* (the rest of the VDD's services: carry, traced, UNVERIFIED) */
        if (!vdd_service(svc, s)) {
            trace("VMM: VDD service %x is not implemented (called by %s at %x)\n", svc,
                  vxd_owner(*(u32 *)(s + 1)), *(u32 *)(s + 1));
            s->eflags |= EFL_CF;
        }
        return;
    }
    svc_unknown(dev, svc, s);
}

/* a service w16 does not have (yet): never a silent stop. The trace names
 * it, its number and the device that called it. During the init messages
 * (the System VM has not run) Windows ends with a message on the screen,
 * back in DOS, as for an invalid dynamic link (12.2); once Windows runs,
 * the call fails with carry, the DDK's failure for most services, and
 * Windows goes on. With [w16] vmmtrace=1 it fails so during
 * initialisation too, to see every service a device needs in one run. */
static void svc_unknown(u32 dev, u32 svc, struct svcregs *s)
{
    u32 at = *(u32 *)(s + 1);
    const char *who = vxd_owner(at);
    u32 *arg = (u32 *)(s + 1) + 1;      /* a C-convention service's arguments */
    trace("VMM: %s called %s service %x%s%s%s at %x (EAX=%x EBX=%x ECX=%x EDX=%x ESI=%x EDI=%x;"
          " stack %x %x %x %x): not in w16\n",
          who, dev == 1 ? "VMM" : "device", dev == 1 ? svc : (dev << 16 | svc),
          dev == 1 ? " (" : "", dev == 1 ? vmm_svc_name(svc) : "", dev == 1 ? ")" : "",
          at, s->eax, s->ebx, s->ecx, s->edx, s->esi, s->edi, arg[0], arg[1], arg[2], arg[3]);
    if (!vmm_running() && info->trace != 1) {
        if (dev == 1)
            fatal("The virtual device %s called the VMM service %04x (%s),\n"
                  "which w16's 386 enhanced mode does not provide yet.\n"
                  "Remove the device from SYSTEM.INI [386Enh] to run w16.\n",
                  who, svc, vmm_svc_name(svc));
        fatal("The virtual device %s called service %04x of device %04x,\n"
              "which w16's 386 enhanced mode does not provide yet.\n"
              "Remove the device from SYSTEM.INI [386Enh] to run w16.\n",
              who, svc, dev);
    }
    s->eflags |= EFL_CF;
    /* the C-convention services (the names with a leading '_') fail with
     * EAX 0, not carry: a caller must not take what EAX held for a result */
    if (dev == 1 && *vmm_svc_name(svc) == '_') s->eax = 0;
}
