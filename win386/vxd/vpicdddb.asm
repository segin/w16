; vpicdddb.asm - w16's VPICD module: its DDB, service table and entry
; points (ARCHITECTURE.md 12.8). DDB fields as Windows 3.1's VPICD's
; (docs/win386-vxds.md, read with readexe): "VPICD", device 0003h, 3.10,
; init order 0C000000h, 21 services, V86 and PM API procedures.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VPICD_DDB
extern _vpicd_link
VPICD_DDB:
        dd 0                    ; DDB_Next
        dw 030Ah                ; DDB_SDK_Version
        dw 0003h                ; DDB_Req_Device_Number
        db 3, 10                ; version 3.10
        dw 0                    ; DDB_Flags
        db 'VPICD   '
        dd 0C000000h            ; DDB_Init_Order
        dd vpicd_ctl            ; DDB_Control_Proc
        dd vpicd_api            ; DDB_V86_API_Proc (UNVERIFIED: w16's VMM has no V86 entries yet)
        dd vpicd_api            ; DDB_PM_API_Proc
        dd 0, 0                 ; DDB_V86_API_CSIP, DDB_PM_API_CSIP
        dd _vpicd_link          ; DDB_Reference_Data: the link with the VMM (w16vxd.h)
        dd svc_table            ; DDB_Service_Table_Ptr
        dd 21                   ; DDB_Service_Table_Size

        ENTRY vpicd_ctl, _vpicd_control
        ENTRY vpicd_api, _vpicd_api
        ENTRY vpicd_io_entry, _vpicd_io
        ENTRY vpicd_tmo, _vpicd_time_out

; the end of the VPICD_Call_When_Hw_Int chain: the last callback's jump
; to its Next_Callback comes here, and this returns to VPICD
global _vpicd_hw_end
_vpicd_hw_end:
        ret

; ---- bimodal interrupt handlers (vpicd.c): 16-bit code called in ring 0
        ENTRY vpicd_bih, _vpicd_bih_hw
        ENTRY vpicd_bih_event, _vpicd_bih_callback

; void bih_init(vu32 sel16): the selector of bih_seg16 (a 16-bit code
; segment with this code as its base) into the far pointers
global _bih_init, _bih_call, bih_seg16, _bih_seg16_size
_bih_init:
        mov eax, [esp+4]
        mov [to16 + 4], ax
        mov ax, cs
        mov [to32 + 4], ax
        mov [back + 4], ax
        ret

; void bih_call(struct bih_call *c): the handler called with c's
; registers: far, with a 16-bit return address, so from the 16-bit segment
_bih_call:
        push ebx
        push esi
        push edi
        push ebp
        push es
        mov ebp, [esp+24]
        push ebp
        mov eax, [ebp+24]
        mov [target], eax
        mov es, [ebp+20]
        mov eax, [ebp+0]
        mov ebx, [ebp+4]
        mov ecx, [ebp+8]
        mov edx, ebx
        mov esi, [ebp+12]
        mov edi, [ebp+16]
        jmp far [to16]
from16: pushfd                          ; back, from the handler's RETF
        cli
        cld
        push ss
        pop ds
        pop eax
        pop ebp
        mov [ebp+28], eax
        pop es
        pop ebp
        pop edi
        pop esi
        pop ebx
        ret

; the handler's calls of the supervisor-mode API (offset 0 of the 16-bit
; segment, called far), here in the flat segment
extern _vpicd_super_api
api32:  pushfd
        cli
        pushad
        push ds
        push es
        push ss
        pop ds
        push ss
        pop es
        cld
        push esp
        call _vpicd_super_api
        add esp, 4
        pop es
        pop ds
        popad
        popfd
        o16 retf

        align 4
to16:   dd go16 - bih_seg16
        dw 0
        align 4
_bih_seg16_size dd bih_seg16_end - bih_seg16

        align 16
        bits 16
bih_seg16:
        jmp dword far [cs:to32 - bih_seg16]
go16:   call far [cs:target - bih_seg16]
        jmp dword far [cs:back - bih_seg16]
        align 4
to32:   dd api32
        dw 0
        align 4
back:   dd from16
        dw 0
        align 4
target: dd 0
bih_seg16_end:
        bits 32

        VXDCALL _vmm_install_mult_io, 1, 95h
        VXDCALL _vmm_simulate_io, 1, 94h
        VXDCALL _vmm_set_global_time_out, 1, 3Ch
        VXDCALL _vmm_cancel_time_out, 1, 3Eh
        VXDCALL _vmm_get_next_vm, 1, 3Bh
        VXDCALL _vmm_schedule_vm_event, 1, 0Fh
        VXDCALL _vmm_map_flat, 1, 1Ch
        VXDCALLC _vmm_alloc_cb_area, 1, 0A7h, 2
        VXDCALLC _vmm_heap_alloc, 1, 4Fh, 2
        VXDCALLC _vmm_heap_free, 1, 51h, 2
        VXDCALLC _vmm_selector_map_flat, 1, 6Eh, 3

; the PIC ports for Install_Mult_IO_Handlers (the DDK's VxD_IO table: a
; word count, then a word port and a dword procedure each)
global _vpicd_io_table
_vpicd_io_table:
        dw 4
        dw 20h
        dd vpicd_io_entry
        dw 21h
        dd vpicd_io_entry
        dw 0A0h
        dd vpicd_io_entry
        dw 0A1h
        dd vpicd_io_entry
        SERVICES _vpicd_service, 21
