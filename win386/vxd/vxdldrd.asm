; vxdldrd.asm - VXDLDR.386's DDB, services and dynamic links (w16's own;
; ARCHITECTURE.md 12.53; vxdldr.c has the rest). The DDB is Windows for
; Workgroups 3.11's: "VXDLDR", device 0027h, 3.00, SDK 3.10, init order
; 16000000h (before IOS), 6 services, one procedure for the V86 and the
; protected-mode API.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VXDLDR_DDB
VXDLDR_DDB:
        dd 0
        dw 030Ah
        dw 0027h
        db 3, 0
        dw 0
        db 'VXDLDR  '
        dd 16000000h
        dd vdl_ctl
        dd vdl_api
        dd vdl_api
        dd 0, 0, 0
        dd svc_table
        dd 6

        ENTRY vdl_ctl, _vxdldr_control
        ENTRY vdl_api, _vxdldr_api
        SERVICES _vxdldr_service, 6

        VXDCALL _vmm_map_flat, 1, 1Ch
        VXDCALLC __HeapAllocate, 1, 4Fh, 2
        VXDCALLC __HeapFree, 1, 51h, 2
        VXDCALL _dosmgr_indos_ptr, 15h, 4
        VXDCALL _dosmgr_crit_status, 15h, 8

; void dos_call(struct vregs *r): INT 21h with r's registers, addresses flat
; (Exec_VxD_Int, which takes the number off the stack)
global _dos_call
_dos_call:
        push ebx
        push esi
        push edi
        push ebp
        mov ebp, [esp + 20]
        mov eax, [ebp + 28]
        mov ebx, [ebp + 16]
        mov ecx, [ebp + 24]
        mov edx, [ebp + 20]
        push ebp
        push dword 21h
        int 20h
        dd 1008Fh
        pop ebp
        mov [ebp + 28], eax
        mov [ebp + 16], ebx
        mov [ebp + 24], ecx
        mov [ebp + 20], edx
        pushfd
        pop dword [ebp + 32]
        cld
        pop ebp
        pop edi
        pop esi
        pop ebx
        ret
