; m33.asm - M33.COM: what a DOS mouse driver answers (INT 33h), in C:\M33.LOG,
; to compare two of them with the same mouse (tests/mousecom.sh, which moves
; it from outside at each "step"). Black-box probe, ARCHITECTURE.md 12.46.

        bits 16
        cpu 286
        org 100h

%macro SAY 1
        call say
        db %1, 0
%endmacro
; M33 'name', AX: the call, then the registers
%macro M33 2
        mov ax, %2
        int 33h
        call regs
        db %1, 0
%endmacro

start:  cld
        mov dx, fname
        xor cx, cx
        mov ah, 3Ch
        int 21h
        mov [fh], ax
        call zero
        M33 'reset', 0
        M33 'state', 3
        M33 'language', 23h
        call zero
        M33 'size', 15h
        M33 'sensitivity', 1Bh
        M33 'page', 1Eh
        M33 'mickeys', 0Bh
        M33 'max', 26h
        M33 'range', 31h
        M33 'active', 32h
        M33 'masks', 27h
        M33 'shape', 2Ah
        ; ranges and places
        mov cx, 100
        mov dx, 50
        M33 'put 100,50', 4
        M33 'state', 3
        mov cx, 5000
        mov dx, 5000
        M33 'put far', 4
        M33 'state', 3
        mov cx, -5
        mov dx, -5
        M33 'put below', 4
        M33 'state', 3
        mov cx, 400
        mov dx, 200
        M33 'range x 400-200', 7
        M33 'state', 3
        mov cx, 40
        mov dx, 80
        M33 'range y 40-80', 8
        M33 'state', 3
        M33 'range', 31h
        call zero
        mov bx, 1
        M33 'pressed right', 5
        mov bx, 7
        M33 'pressed 7', 5
        mov cx, 1Fh
        mov dx, h1
        push cs
        pop es
        M33 'swap handler', 14h
        mov cx, 3
        mov dx, h2
        M33 'swap again', 14h
        mov ax, es
        mov bx, cs
        cmp ax, bx
        jne .ns
        SAY 'the first handler back'
.ns:    mov cx, 25h
        mov dx, h1
        M33 'alternate Shift', 18h
        mov cx, 20h
        M33 'alternate Shift?', 19h
        mov cx, 40h
        M33 'alternate Ctrl?', 19h
        mov cx, 5
        M33 'alternate none', 18h
        ; the text cursor on the screen
        mov ax, 3
        int 10h
        call zero
        M33 'after mode 3', 3
        mov ax, 0
        int 33h
        M33 'hidden', 2Ah
        mov cx, 80
        mov dx, 80
        mov ax, 4
        int 33h
        mov ax, 0B800h
        mov es, ax
        mov word [es:(10*80+10)*2], 1741h
        M33 'show', 1
        mov ax, 0B800h
        mov es, ax
        mov ax, [es:(10*80+10)*2]
        call one
        db 'cell under it', 0
        M33 'hide', 2
        mov ax, 0B800h
        mov es, ax
        mov ax, [es:(10*80+10)*2]
        call one
        db 'cell after', 0
        M33 'hide twice', 2
        M33 'show once', 1
        mov ax, 0B800h
        mov es, ax
        mov ax, [es:(10*80+10)*2]
        call one
        db 'still hidden', 0
        M33 'show', 1
        mov ax, 0B800h
        mov es, ax
        mov ax, [es:(10*80+10)*2]
        call one
        db 'shown', 0
        ; saved and restored
        push cs
        pop es
        mov dx, buf
        M33 'save', 16h
        mov cx, 300
        mov dx, 120
        M33 'put 300,120', 4
        push cs
        pop es
        mov dx, buf
        M33 'restore', 17h
        M33 'state', 3
        ; the modes: range and grid
        mov si, modes
.mode:  lodsb
        cmp al, 0FFh
        je .md
        push si
        mov ah, 0
        push ax
        int 10h
        pop ax
        call one
        db 'mode', 0
        xor ax, ax
        int 33h
        M33 'state', 3
        M33 'max', 26h
        mov cx, 123
        mov dx, 45
        mov ax, 4
        int 33h
        M33 'put 123,45', 3
        M33 'show', 1
        call sum
        call one
        db 'screen with it', 0
        M33 'hide', 2
        call sum
        call one
        db 'screen without', 0
        pop si
        jmp .mode
.md:    mov ax, 3
        int 10h
        xor ax, ax
        int 33h
        ; moved from outside: the handler's calls and the counters
        push cs
        pop es
        mov cx, 7Fh
        mov dx, hlog
        mov ax, 0Ch
        int 33h
        mov ax, 1
        int 33h
        mov word [step], 0
.steps: mov ax, [step]
        call one
        db 'step', 0
        mov dx, sname                   ; tells the outside: STEPn
        call mark
        mov cx, 40                      ; about two seconds
        call ticks
        M33 'state', 3
        M33 'mickeys', 0Bh
        xor bx, bx
        M33 'left pressed', 5
        xor bx, bx
        M33 'left released', 6
        mov bx, 1
        M33 'right pressed', 5
        mov ax, [calls]
        call one
        db 'handler events', 0
        mov ax, [lastbx]
        call one
        db 'handler buttons', 0
        mov ax, [lastcx]
        call one
        db 'handler x', 0
        mov ax, [lastdx]
        call one
        db 'handler y', 0
        mov word [calls], 0
        inc word [step]
        cmp word [step], 8
        jb .steps
        xor ax, ax
        int 33h
        SAY 'end'
        mov ah, 3Eh
        mov bx, [fh]
        int 21h
        mov ax, 4C00h
        int 21h

h1:     retf
h2:     retf
hlog:   push ds
        push cs
        pop ds
        or [calls], ax
        mov [lastbx], bx
        mov [lastcx], cx
        mov [lastdx], dx
        pop ds
        retf

zero:   xor bx, bx
        xor cx, cx
        xor dx, dx
        xor si, si
        xor di, di
        ret

; mark: 'S' and the step on COM1, for tests/mousecom.sh
mark:   push ax
        push dx
        mov dx, 3F8h
        mov al, 'S'
        out dx, al
        mov al, [step]
        add al, '0'
        out dx, al
        pop dx
        pop ax
        ret

ticks:  push es
        push ax
        mov ax, 40h
        mov es, ax
        sti
.l:     mov ax, [es:6Ch]
.s:     cmp ax, [es:6Ch]
        je .s
        loop .l
        pop ax
        pop es
        ret

; sum: AX = a checksum of the screen (all planes read as plane 0 is)
sum:    push ds
        push bx
        push cx
        push si
        mov bx, 0A000h
        mov ax, 40h
        mov ds, ax
        mov al, [49h]
        cmp al, 7
        ja .a
        mov bx, 0B800h
.a:     mov ds, bx
        xor si, si
        xor ax, ax
        mov cx, 4000h
.l:     add ax, [si]
        rol ax, 1
        add si, 2
        loop .l
        pop si
        pop cx
        pop bx
        pop ds
        ret

; regs: "name: ax bx cx dx"; every register kept
regs:   mov [r_ax], ax
        mov [r_bx], bx
        mov [r_cx], cx
        mov [r_dx], dx
        pop word [ret_]
        pusha
        push es
        mov si, [ret_]
        call name
        mov [ret_], si
        mov si, r_ax
        mov cx, 4
.r:     mov al, ' '
        stosb
        lodsw
        call hex
        loop .r
        call eol
        pop es
        popa
        push word [ret_]
        ret
one:    pop word [ret_]
        pusha
        push es
        mov dx, ax
        mov si, [ret_]
        call name
        mov [ret_], si
        mov al, ' '
        stosb
        mov ax, dx
        call hex
        call eol
        pop es
        popa
        push word [ret_]
        ret
say:    pop word [ret_]
        pusha
        push es
        mov si, [ret_]
        call name
        mov [ret_], si
        call eol
        pop es
        popa
        push word [ret_]
        ret
name:   push cs
        pop es
        mov di, line
.n:     lodsb
        or al, al
        jz .v
        stosb
        jmp .n
.v:     mov al, ':'
        stosb
        ret
eol:    mov ax, 0A0Dh
        stosw
        mov dx, line
        mov cx, di
        sub cx, dx
        mov bx, [fh]
        mov ah, 40h
        int 21h
        ret
hex:    push cx
        mov cx, 4
.l:     rol ax, 4
        push ax
        and al, 0Fh
        add al, '0'
        cmp al, '9'
        jbe .p
        add al, 7
.p:     stosb
        pop ax
        loop .l
        pop cx
        ret

fname   db 'C:\M33.LOG', 0
sname   db 0
modes   db 1, 4, 6, 0Dh, 0Eh, 10h, 11h, 12h, 13h, 0FFh
fh      dw 0
ret_    dw 0
step    dw 0
calls   dw 0
lastbx  dw 0
lastcx  dw 0
lastdx  dw 0
r_ax    dw 0
r_bx    dw 0
r_cx    dw 0
r_dx    dw 0
line    times 80 db 0
buf:
