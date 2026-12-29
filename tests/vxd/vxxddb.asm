; vxxddb.asm - VXX.386, the probe VxD that asks Windows for Workgroups'
; file system manager (IFSMGR, 0484h) for its services (w16's own, test
; only; tests/vxd/vxx.c). No device ID, no services, no API; init order
; after all network drivers.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VXX_DDB
VXX_DDB:
        dd 0
        dw 030Ah
        dw 0
        db 1, 0
        dw 0
        db 'VXX     '
        dd 0E0000000h
        dd vxx_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY vxx_ctl, _vxx_control
        ENTRY vxx_int21, _vxx_v86_21
        ENTRY vxx_int24, _vxx_v86_24
global _p_int21, _p_int24
_p_int21: dd vxx_int21
_p_int24: dd vxx_int24

; the handlers given to services 2Ah and 2Bh: _vxx_handler, arg which
extern _vxx_handler
%macro HANDLER 2
global _%1
_%1:    dd %1_
%1_:    push dword %2
        push dword _vxx_handler
        jmp vxd_svc_common
%endmacro
        HANDLER p_early, 0
        HANDLER p_early2, 1
        HANDLER p_path, 2
; service 26h's hook: _vxx_net(request, client, provider) answers 1 for what
; is not ours, which goes on to the one before
extern _vxx_net
global _p_net, _old_net
_p_net:  dd net26
_old_net: dd 0
net26:  push dword [esp + 12]
        push dword [esp + 12]
        push dword [esp + 12]
        call _vxx_net
        add esp, 12
        or eax, eax
        jz .r
        jmp [_old_net]
.r:     ret
global _old_early, _old_path
_old_early: dd 0
_old_path: dd 0

        VXDCALL _vmm_get_sys_vm, 1, 03h
        VXDCALL _vmm_get_cur_vm, 1, 01h
        VXDCALL _vmm_hook_service, 1, 90h
        VXDCALL _vmm_hook_v86_int, 1, 41h
        VXDCALL _vmm_map_flat, 1, 1Ch
        VXDCALL _vmm_time, 1, 3Fh
        VXDCALL _vmm_profile_dec, 1, 0ABh

; vxx_call(struct vregs *r, vu32 service, vu32 *args): service of IFSMGR
; with r's registers and six arguments on the stack; r gets the registers back
global _vxx_call
_vxx_call:
        push ebx
        push esi
        push edi
        push ebp
        mov ebp, [esp + 20]
        mov edx, [esp + 28]
        push dword [saved]              ; (one call may be made inside another)
%assign i 5
%rep 6
        push dword [edx + 4 * i]
%assign i i-1
%endrep
        mov [saved], ebp
        mov eax, [esp + 28 + 24]
        mov eax, [services + eax * 4]
        mov [target], eax
        mov eax, [ebp + 28]
        mov ebx, [ebp + 16]
        mov ecx, [ebp + 24]
        mov edx, [ebp + 20]
        mov esi, [ebp + 4]
        mov edi, [ebp + 0]
        clc
        jmp [target]
back:   push ebp
        mov ebp, [saved]
        mov [ebp + 28], eax
        mov [ebp + 16], ebx
        mov [ebp + 24], ecx
        mov [ebp + 20], edx
        mov [ebp + 4], esi
        mov [ebp + 0], edi
        pushfd
        pop dword [ebp + 32]
        cld
        pop ebp
        lea esp, [esp + 24]
        pop dword [saved]
        pop ebp
        pop edi
        pop esi
        pop ebx
        ret
saved:  dd 0
target: dd 0
services:
%assign i 0
%rep 3Dh
        dd s_ %+ i
%assign i i+1
%endrep
%assign i 0
%rep 3Dh
s_ %+ i:
        int 20h
        dd 0484h << 16 | i
        jmp back
%assign i i+1
%endrep
