; blockdevddb.asm - w16's BLOCKDEV module (the block device device): DDB,
; service table, entry points and dynamic links (ARCHITECTURE.md 12.25).
; DDB as Windows 3.1's BLOCKDEV's (docs/win386-services.md): "BLOCKDEV",
; device 0010h, 3.10, init order 40000000h, 7 services, no API procedures.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global BLOCKDEV_DDB
BLOCKDEV_DDB:
        dd 0
        dw 030Ah
        dw 0010h
        db 3, 10
        dw 0
        db 'BLOCKDEV'
        dd 40000000h
        dd blockdev_ctl
        dd 0, 0, 0, 0, 0
        dd svc_table
        dd 7

        ENTRY blockdev_ctl, _blockdev_control
        ENTRY bd_v86_int13, _blockdev_v86_int13
        ENTRY bd_v86_int15, _blockdev_v86_int15
        ENTRY bd_i13_return, _blockdev_i13_return
        ENTRY bd_i13_callback, _blockdev_i13_callback
        ENTRY bd_hw_int, _blockdev_hw_int
        ENTRY bd_eoi, _blockdev_eoi
        ENTRY bd_post_hdirq, _blockdev_post_hdirq
        SERVICES _blockdev_service, 7

        VXDCALL _vmm_get_cur_vm, 1, 01h
        VXDCALL _vmm_begin_reentrant, 1, 07h
        VXDCALL _vmm_end_reentrant, 1, 08h
        VXDCALL _vmm_allocate_v86_call_back, 1, 0Bh
        VXDCALL _vmm_call_when_vm_returns, 1, 0Dh
        VXDCALL _vmm_call_global_event, 1, 10h
        VXDCALL _vmm_enable_vm_ints, 1, 1Ah
        VXDCALL _vmm_wake_up_vm, 1, 39h
        VXDCALL _vmm_hook_v86_int, 1, 41h
        VXDCALL _vmm_begin_nest_v86_exec, 1, 82h
        VXDCALL _vmm_exec_int, 1, 84h
        VXDCALL _vmm_end_nest_exec, 1, 86h
        VXDCALL _vmm_save_client_state, 1, 8Dh
        VXDCALL _vmm_restore_client_state, 1, 8Eh
        VXDCALLC _vmm_alloc_global_v86, 1, 0A8h, 2
        VXDCALL _vmm_get_profile_decimal_int, 1, 0ABh
        VXDCALL _vmm_get_profile_boolean, 1, 0B1h
        VXDCALL _vmm_get_machine_info, 1, 0BBh
        VXDCALL _vmm_fatal_memory_error, 1, 0BFh
        VXDCALL _vmm_get_debug_options, 1, 0DCh
        VXDCALL _vmm_get_crit_status_no_block, 1, 0F1h
        VXDCALL _vpicd_virtualize_irq, 3, 01h
        VXDCALL _vpicd_set_int_request, 3, 02h
        VXDCALL _vpicd_clear_int_request, 3, 03h
        VXDCALL _vpicd_phys_eoi, 3, 04h
        VXDCALL _vpicd_svc12, 3, 12h
        VXDCALL _vdmad_reserve_buffer_space, 4, 0Dh
        VXDCALL _vtd_disable_trapping, 5, 05h
        VXDCALL _vtd_enable_trapping, 5, 06h
        VXDCALL _int13_svc0, 20h, 00h       ; Int13_Get_Version
        VXDCALL _int13_svc1, 20h, 01h       ; Int13_Device_Registered
        VXDCALL _int13_svc2, 20h, 02h       ; Int13_Translate_VM_Int
        VXDCALL _int13_svc3, 20h, 03h       ; Int13_Hooking_BIOS_Int
        VXDCALL _int13_svc4, 20h, 04h       ; Int13_Unhooking_BIOS_Int
