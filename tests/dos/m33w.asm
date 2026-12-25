; m33w.asm - M33W.COM: what a DOS program hears of the mouse in a windowed
; box, in C:\M33W.LOG: at each step it announces on COM1 (tests/mousecom.sh
; moves the mouse then) the state, the counts and its handler's calls.
; Black-box probe, ARCHITECTURE.md 12.47.

        bits 16
        cpu 286
        org 100h

start:  cld
        mov dx, fname
        xor cx, cx
        mov ah, 3Ch
        int 21h
        mov [fh], ax
        xor ax, ax
        int 33h
        call line
        db 'reset', 0
        push cs
        pop es
        mov cx, 7Fh
        mov dx, hlog
        mov ax, 0Ch
        int 33h
        mov ax, 1                       ; (its cursor must not be seen)
        int 33h
        mov ax, 160Ah
        int 2Fh
        ; until the mouse has come near: the box is up
        mov cx, 40
        call ticks
.s:     mov al, [step]
        cmp al, 7                       ; the last: mode 12h
        jne .n
        mov ax, 12h
        int 10h
        mov cx, 20
        call ticks
        push cs
        pop es
        mov cx, 7Fh
        mov dx, hlog
        mov ax, 0Ch
        int 33h
.n:     mov ax, 0Bh
        int 33h
        mov word [calls], 0
        mov word [mask], 0
        mov dx, 3F8h
        mov al, 'S'
        out dx, al
        mov al, [step]
        add al, '0'
        out dx, al
        mov cx, 45
        call ticks
        mov al, [step]
        mov ah, 0
        call line
        db '-- step', 0
        mov ax, 3
        int 33h
        call line
        db 'state', 0
        mov ax, 0Bh
        int 33h
        call line
        db 'mickeys', 0
        xor bx, bx
        mov ax, 5
        int 33h
        call line
        db 'left down', 0
        xor bx, bx
        mov ax, 6
        int 33h
        call line
        db 'left up', 0
        mov bx, 1
        mov ax, 5
        int 33h
        call line
        db 'right down', 0
        mov bx, 1
        mov ax, 6
        int 33h
        call line
        db 'right up', 0
        mov ax, [mask]
        mov bx, [hbx]
        mov cx, [hcx]
        mov dx, [hdx]
        call line
        db 'handler', 0
        inc byte [step]
        cmp byte [step], 8
        jb near .s
        mov ax, 3
        int 10h
        xor ax, ax
        int 33h
        call line
        db 'end', 0
        mov ah, 3Eh
        mov bx, [fh]
        int 21h
        mov ax, 4C00h
        int 21h

hlog:   push ds
        push cs
        pop ds
        inc word [calls]
        or [mask], ax
        mov [hbx], bx
        mov [hcx], cx
        mov [hdx], dx
        pop ds
        retf

ticks:  push es
        push ax
        mov ax, 40h
        mov es, ax
        sti
.l:     mov ax, [es:6Ch]
.s:     push ax
        mov ax, 1680h                   ; (Windows may have the time)
        int 2Fh
        pop ax
        cmp ax, [es:6Ch]
        je .s
        loop .l
        pop ax
        pop es
        ret

; line: "name: ax bx cx dx"
line:   pop word [ret_]
        pusha
        push es
        mov [r], ax
        mov [r+2], bx
        mov [r+4], cx
        mov [r+6], dx
        push cs
        pop es
        mov si, [ret_]
        mov di, buf
.n:     lodsb
        or al, al
        jz .v
        stosb
        jmp .n
.v:     mov [ret_], si
        mov al, ':'
        stosb
        mov si, r
        mov cx, 4
.r:     mov al, ' '
        stosb
        lodsw
        push cx
        mov cx, 4
.h:     rol ax, 4
        push ax
        and al, 0Fh
        add al, '0'
        cmp al, '9'
        jbe .p
        add al, 7
.p:     stosb
        pop ax
        loop .h
        pop cx
        loop .r
        mov ax, 0A0Dh
        stosw
        mov dx, buf
        mov cx, di
        sub cx, dx
        mov bx, [fh]
        mov ah, 40h
        int 21h
        pop es
        popa
        push word [ret_]
        ret

fname   db 'C:\M33W.LOG', 0
step    db 0
fh      dw 0
ret_    dw 0
calls   dw 0
mask    dw 0
hbx     dw 0
hcx     dw 0
hdx     dw 0
r       times 4 dw 0
buf     times 64 db 0
