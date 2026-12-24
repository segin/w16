; vxuddb.asm - VXU.386, the probe VxD that asks VTDI.386 (TCP/IP-32's timers,
; events and transport list; w16's own probe, test only; tests/vxd/vxu.c):
; its DDB and dynamic links. No device ID, late in the init order.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VXU_DDB
VXU_DDB:
        dd 0
        dw 030Ah
        dw 0                    ; Undefined_Device_ID
        db 1, 0
        dw 0
        db 'VXU     '
        dd 0F0000000h
        dd vxu_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY vxu_ctl, _vxu_control
        ENTRY raw_, _vxu_raw
global _p_raw
_p_raw: dd raw_
        VXDCALL _vmm_time, 1, 3Fh
        VXDCALL _vmm_cur_vm, 1, 1
        VXDCALL _vmm_sys_vm, 1, 3
        VXDCALL _vmm_time_out, 1, 3Ch
        VXDCALL _td_version, 488h, 0
        VXDCALLC _td_start, 488h, 1, 4
        VXDCALLC _td_stop, 488h, 2, 1
        VXDCALLC _td_schedule, 488h, 3, 2
        VXDCALLC _td_cancel, 488h, 4, 1
        VXDCALLC _td_block, 488h, 5, 1
        VXDCALLC _td_signal, 488h, 6, 2
        VXDCALLC _td_register, 488h, 7, 2
        VXDCALLC _td_block1, 488h, 9, 1

; vu32 td_lookup(name, vu32 *entry): service 8, EDX to *entry
global _td_lookup
_td_lookup:
        push ebx
        push esi
        push edi
        push ebp
        push dword [esp + 20]
        int 20h
        dd 04880008h
        add esp, 4
        mov ecx, [esp + 24]
        mov [ecx], edx
        pop ebp
        pop edi
        pop esi
        pop ebx
        ret
