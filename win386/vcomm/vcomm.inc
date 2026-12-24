; vcomm.inc - macros of VCOMM.386, SERIAL.386 and LPT.386 (win386/vcomm)

%include "vxdrt.inc"

; REGCALL name, device, service: as vxdrt.inc's VXDCALL, a dynamic link with
; the block's registers, but the caller's interrupt flag stays as it was
; (these drivers wait for the chip with interrupts on)
%macro REGCALL 3
global %1
%1:     push ebx
        push esi
        push edi
        push ebp
        pushfd
        mov ebp, [esp + 24]
        push ebp
        mov eax, [ebp+28]
        mov ebx, [ebp+16]
        mov ecx, [ebp+24]
        mov edx, [ebp+20]
        mov esi, [ebp+4]
        mov edi, [ebp+0]
        mov ebp, [ebp+8]
        int 20h
        dd ((%2) << 16) | (%3)
        xchg ebp, [esp]
        mov [ebp+28], eax
        mov [ebp+16], ebx
        mov [ebp+24], ecx
        mov [ebp+20], edx
        mov [ebp+4], esi
        mov [ebp+0], edi
        pop dword [ebp+8]
        pushfd
        pop dword [ebp+32]
        cld
        popfd
        pop ebp
        pop edi
        pop esi
        pop ebx
        ret
%endmacro

; NOTIFIER name: vu32 name(proc, port, ref, event, detail) in C: a client's
; notification procedure called with its four arguments, every register but
; EAX kept whatever it does with them
%macro NOTIFIER 1
global %1
%1:     push ebp
        mov ebp, esp
        pushad
        push dword [ebp+24]
        push dword [ebp+20]
        push dword [ebp+16]
        push dword [ebp+12]
        call [ebp+8]
        add esp, 16
        cld
        popad
        pop ebp
        ret
%endmacro
