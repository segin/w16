; tk105s.asm - TK105's call to Win32s's device (TK105, tests/apps/tk105.c)
        bits 16
        cpu 386
group DGROUP _DATA
segment _DATA public align=2 class=DATA use16
entry   dd 0
regs    dw 0
segment _TEXT public align=1 class=CODE use16

; int __cdecl __far dev_call(DWORD *regs): INT 2Fh 1684h BX=002Dh's entry
; called with EAX EBX ECX EDX ESI EDI from regs[0..5] (near, DS); they come
; back there, the flags in regs[6]. 0 if the device has no PM API
global _dev_call
_dev_call:
        push bp
        mov bp, sp
        push si
        push di
        push es
        mov ax, 1684h
        mov bx, 002Dh
        xor di, di
        mov es, di
        int 2Fh
        mov ax, es
        or ax, di
        jz .none
        mov [entry wrt DGROUP], di
        mov [entry + 2 wrt DGROUP], es
        mov bx, [bp + 6]
        mov [regs wrt DGROUP], bx
        mov eax, [bx]
        mov ecx, [bx + 8]
        mov edx, [bx + 12]
        mov esi, [bx + 16]
        mov edi, [bx + 20]
        mov ebx, [bx + 4]
        push bp
        push ds
        clc
        call far [entry wrt DGROUP]
        pop ds
        pop bp
        pushfd
        push ebx
        mov bx, [regs wrt DGROUP]
        mov [bx], eax
        pop dword [bx + 4]
        mov [bx + 8], ecx
        mov [bx + 12], edx
        mov [bx + 16], esi
        mov [bx + 20], edi
        pop dword [bx + 24]
        mov ax, 1
        jmp .r
.none:  xor ax, ax
.r:     pop es
        pop di
        pop si
        pop bp
        retf
