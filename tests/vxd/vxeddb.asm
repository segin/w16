; vxeddb.asm - VXE.386, the DOS version probe VxD (w16's own, test only;
; tests/vxd/vxe.c has what it does): its DDB, control procedure, and the
; dynamic link to Exec_VxD_Int. No device ID, the last init order, no
; services, no API.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VXE_DDB
VXE_DDB:
        dd 0
        dw 030Ah
        dw 0                    ; Undefined_Device_ID
        db 1, 0
        dw 0
        db 'VXE     '
        dd 0FFFFFFFFh           ; the last
        dd vxe_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY vxe_ctl, _vxe_control

; void vxe_int21(struct vregs *r): Exec_VxD_Int (VMM 8Fh) of INT 21h with
; r's EAX..EDI; r gets them back with the flags
global _vxe_int21
_vxe_int21:
        push ebx
        push esi
        push edi
        push ebp
        mov ebp, [esp+20]
        push ebp
        mov eax, [ebp+28]
        mov ebx, [ebp+16]
        mov ecx, [ebp+24]
        mov edx, [ebp+20]
        mov esi, [ebp+4]
        mov edi, [ebp+0]
        push dword 21h
        int 20h
        dd 0001008Fh
        xchg ebp, [esp]
        mov [ebp+28], eax
        mov [ebp+16], ebx
        mov [ebp+24], ecx
        mov [ebp+20], edx
        mov [ebp+4], esi
        mov [ebp+0], edi
        pushfd
        pop dword [ebp+32]
        pop dword [ebp+8]
        cld
        pop ebp
        pop edi
        pop esi
        pop ebx
        ret

