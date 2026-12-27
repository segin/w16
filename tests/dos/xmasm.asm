; xmasm.asm - XMPROBE.EXE's assembly half (tests/dos/xmprobe.c): calls to
; the XMS driver and interrupts with every register given in 32 bits, and
; the timer handler of its copying test, which can switch A20 off (port 92h).
        cpu 386
        bits 16
        segment _TEXT class=CODE align=16 use16 public
        global doxms_, doint_, tick_
        extern _r, _rds, _entry, _ticks, _spoil, _oldtick

%macro load 0
        pushad
        push ds
        push es
        mov eax, [_r]
        mov ebx, [_r + 4]
        mov ecx, [_r + 8]
        mov edx, [_r + 12]
        mov esi, [_r + 16]
        mov edi, [_r + 20]
        mov ebp, [_r + 24]
%endmacro
%macro store 0
        push ds
        push word DGROUP
        pop ds
        pop word [_r + 28]              ; DS as it came back
        mov [_r + 30], es
        pushf
        pop word [_r + 32]
        cld
        mov [_r], eax
        mov [_r + 4], ebx
        mov [_r + 8], ecx
        mov [_r + 12], edx
        mov [_r + 16], esi
        mov [_r + 20], edi
        mov [_r + 24], ebp
        pop es
        pop ds
        popad
        ret
%endmacro

doxms_: mov eax, [_entry]
        mov [cs:.e], eax
        load
        push word [_rds]
        pop ds
        call far [cs:.e]
        store
.e:     dd 0

; the interrupt number in AX
doint_: mov [cs:.n], al
        jmp short $ + 2
        load
        push word [_rds]
        pop ds
        db 0CDh
.n:     db 0
        store

tick_:  push ax
        push ds
        push word DGROUP
        pop ds
        inc word [_ticks]
        cmp word [_spoil], 0
        je .chain
        in al, 92h
        and al, 0FCh
        out 92h, al
.chain: mov al, 20h
        out 20h, al
        pop ds
        pop ax
        iret

        segment _DATA class=DATA
        group DGROUP _DATA
