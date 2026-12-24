; vcdddb.asm - w16's VCD module (the virtual COM port device): DDB,
; service table, entry points and dynamic links (ARCHITECTURE.md 12.34).
; DDB as Windows 3.1's VCD's: "VCD", device 000Eh, 3.10, init order
; 30000000h, a PM API procedure; 3.1's 4 services and Windows for
; Workgroups 3.11's 5 more (refused unless that is what WIN386 runs).

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VCD_DDB
extern _vcd_link
VCD_DDB:
        dd 0
        dw 030Ah
        dw 000Eh
        db 3, 10
        dw 0
        db 'VCD     '
        dd 30000000h
        dd vcd_ctl
        dd 0                    ; V86 API: none
        dd vcd_api              ; PM API
        dd 0, 0
        dd _vcd_link            ; DDB_Reference_Data: the link with the VMM (w16vxd.h)
        dd svc_table
        dd 9

        ENTRY vcd_ctl, _vcd_control
        ENTRY vcd_api, _vcd_api_proc
        ENTRY vcd_io, _vcd_io_proc
        ENTRY vcd_hw, _vcd_hw_proc
        ENTRY vcd_virt, _vcd_virt_proc
        ENTRY vcd_eoi, _vcd_eoi_proc
        ENTRY vcd_mask, _vcd_mask_proc
        ENTRY vcd_iret, _vcd_iret_proc
        ENTRY vcd_hurry_tmo, _vcd_hurry_over
        ENTRY vcd_int14, _vcd_int14_proc
        ENTRY vcd_used_near, _vcd_used_proc
        SERVICES _vcd_service, 9

; what the API's function 4 gives the serial driver: called far (32 bits)
; from its bimodal interrupt handler, with whatever DS and ES; every
; register comes back as it was
global vcd_used
vcd_used:
        push ds
        push es
        push ss
        pop ds
        push ss
        pop es
        call vcd_used_near
        pop es
        pop ds
        retf

; VMM
        VXDCALL _vmm_get_version, 1, 0
        VXDCALL _vmm_get_sys_vm, 1, 3
        VXDCALL _vmm_get_time, 1, 3Fh
        VXDCALL _vmm_map_flat, 1, 1Ch
        VXDCALL _vmm_adjust_prio, 1, 1Eh
        VXDCALL _vmm_set_global_time_out, 1, 3Ch
        VXDCALL _vmm_cancel_time_out, 1, 3Eh
        VXDCALL _vmm_adjust_time, 1, 37h
        VXDCALL _vmm_hook_v86_int, 1, 41h
        VXDCALL _vmm_simulate_io, 1, 94h
        VXDCALL _vmm_install_io, 1, 96h
        VXDCALL _vmm_enable_global, 1, 97h
        VXDCALL _vmm_enable_local, 1, 98h
        VXDCALL _vmm_disable_global, 1, 99h
        VXDCALL _vmm_disable_local, 1, 9Ah
        VXDCALL _vmm_profile_dec, 1, 0ABh
        VXDCALL _vmm_profile_fix, 1, 0ADh
        VXDCALL _vmm_profile_hex, 1, 0AFh
        VXDCALL _vmm_profile_bool, 1, 0B1h
        VXDCALLC _vmm_heap_alloc, 1, 4Fh, 2
        VXDCALLC _vmm_alloc_cb_area, 1, 0A7h, 2
; VPICD
        VXDCALL _vpicd_virtualize, 3, 1
        VXDCALL _vpicd_set_req, 3, 2
        VXDCALL _vpicd_clear_req, 3, 3
        VXDCALL _vpicd_phys_eoi, 3, 4
        VXDCALL _vpicd_status, 3, 5
        VXDCALL _vpicd_default, 3, 11h
; SHELL
        VXDCALL _shell_contention, 17h, 1
        VXDCALL _shell_sysmodal, 17h, 3
        VXDCALL _shell_message, 17h, 4
