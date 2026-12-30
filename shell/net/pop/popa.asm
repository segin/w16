; popa.asm - NETPOP.EXE: the interrupts of the resident part. The key is seen
; by INT 09h; the window comes up at the timer or at INT 28h, when neither DOS nor
; the BIOS's screen and disk functions are busy.
        cpu 8086
        segment POPA_TEXT class=CODE align=2 use16
        extern pop_up_
        global hook_, unhook_
        segment _DATA class=DATA align=2 use16
        global _hot_scan, _pending, _indos, _my_number, _my_psp
_hot_scan: db 31h, 0                    ; N
_pending: db 0, 0
_indos: dd 0                            ; DOS's "in use"; the byte before it: a critical error
_my_number: db 0, 0
_my_psp: dw 0
inside: db 0                            ; in the BIOS's INT 10h or 13h
up:     db 0                            ; the window is there
        segment _BSS class=BSS align=2 use16
saved:  resw 2
own:    resb 4096
top:
        group DGROUP _DATA _BSS
        segment POPA_TEXT
old08:  dd 0
old09:  dd 0
old10:  dd 0
old13:  dd 0
old28:  dd 0
old2f:  dd 0

new09:  push ax
        push ds
        mov ax, DGROUP
        mov ds, ax
        cmp byte [up], 0                ; (in the window it is a key like others)
        jne .no
        in al, 60h
        cmp al, [_hot_scan]
        jne .no
        push es
        mov ax, 40h
        mov es, ax
        mov al, [es:17h]
        pop es
        and al, 0Fh
        cmp al, 0Ch                     ; Ctrl and Alt, no Shift
        jne .no
        mov byte [_pending], 1
        in al, 61h                      ; the key is taken: the keyboard is told, and the interrupt ended
        mov ah, al
        or al, 80h
        out 61h, al
        mov al, ah
        out 61h, al
        mov al, 20h
        out 20h, al
        pop ds
        pop ax
        iret
.no:    pop ds
        pop ax
        jmp far [cs:old09]

%macro counted 2                        ; a function of the BIOS that must not be interrupted by us
%1:     push ds
        push ax
        mov ax, DGROUP
        mov ds, ax
        inc byte [inside]
        pop ax
        pop ds
        pushf
        call far [cs:%2]
        push ds
        push ax
        mov ax, DGROUP
        mov ds, ax
        pushf
        dec byte [inside]
        popf
        pop ax
        pop ds
        retf 2
%endmacro
        counted new10, old10
        counted new13, old13

; is it time? BL how far into DOS is allowed (INT 28h: 1)
new28:  pushf
        call far [cs:old28]
        push ds
        push ax
        push bx
        mov bl, 1
        jmp short look
new08:  pushf
        call far [cs:old08]
        push ds
        push ax
        push bx
        mov bl, 0
look:   mov ax, DGROUP
        mov ds, ax
        cmp byte [_pending], 0
        je .out
        cmp byte [up], 0
        jne .out
        cmp byte [inside], 0
        jne .out
        push es
        push di
        les di, [_indos]
        mov al, [es:di]
        mov ah, [es:di-1]
        pop di
        pop es
        or ah, ah
        jnz .out
        cmp al, bl
        ja .out
        mov byte [up], 1
        mov byte [_pending], 0
        push es
        push cx
        push dx
        push bp
        push si
        push di
        cld
        mov [saved], sp
        mov [saved+2], ss
        mov ax, ds
        cli
        mov ss, ax
        mov sp, top
        sti
        mov es, ax
        call far pop_up_
        cli
        mov ax, DGROUP                  ; (C in the large model leaves any DS)
        mov ds, ax
        mov ss, [saved+2]
        mov sp, [saved]
        sti
        pop di
        pop si
        pop bp
        pop dx
        pop cx
        pop es
        mov byte [up], 0
.out:   pop bx
        pop ax
        pop ds
        iret

; INT 2Fh with our number: AL 0 are you there, 10h end (CX 5716h: BX the segment to be freed, 0: not possible)
new2f:  push ds
        push ax
        mov ax, DGROUP
        mov ds, ax
        pop ax
        cmp ah, [_my_number]
        jne .no
        or al, al
        jz .here
        cmp al, 10h
        jne .no
        mov bx, 0
        call unhook_near
        jc .back
        mov bx, [_my_psp]
.back:  pop ds
        iret
.here:  mov al, 0FFh
        mov cx, 73EEh
        mov dx, 7A47h
        pop ds
        iret
.no:    pop ds
        jmp far [cs:old2f]

%macro take 3
        mov ax, 3500h + %1
        int 21h
        mov [cs:%2], bx
        mov [cs:%2+2], es
        mov dx, %3
        mov ax, 2500h + %1
        int 21h
%endmacro
hook_:  push ds
        push es
        push bx
        push dx
        push cs
        pop ds
        take 10h, old10, new10
        take 13h, old13, new13
        take 2Fh, old2f, new2f
        take 28h, old28, new28
        take 09h, old09, new09
        take 08h, old08, new08
        pop dx
        pop bx
        pop es
        pop ds
        retf
%macro ours 2
        mov ax, 3500h + %1
        int 21h
        cmp bx, %2
        jne .other
        mov ax, es
        cmp ax, cx
        jne .other
%endmacro
%macro back 2
        lds dx, [cs:%2]
        mov ax, 2500h + %1
        int 21h
%endmacro
unhook_near:                            ; carry: another program has one of them
        push ds
        push es
        push bx
        push cx
        push dx
        push ax
        mov cx, cs
        ours 08h, new08
        ours 09h, new09
        ours 10h, new10
        ours 13h, new13
        ours 28h, new28
        ours 2Fh, new2f
        back 08h, old08
        back 09h, old09
        back 10h, old10
        back 13h, old13
        back 28h, old28
        back 2Fh, old2f
        clc
        jmp short .out
.other: stc
.out:   pop ax
        pop dx
        pop cx
        pop bx
        pop es
        pop ds
        ret
unhook_: call unhook_near
        retf
