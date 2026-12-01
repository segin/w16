; pk1.asm - PK1.COM: what a DOS program in a windowed box gets when the
; box's Edit > Paste runs (tests/woaobs.sh, ARCHITECTURE.md 12.11): every
; key INT 16h AH=00h gives it and every INT 9 (IRQ 1) that reaches the
; VM, with the BIOS tick, so that a log tells keyboard stuffing (INT 9s
; with scan codes) from keys given through INT 16h alone, and the speed.
;
;   PK1 [n] [h]  n (decimal, default 0): INT 16h AH=00h after n BIOS ticks
;             of AH=01h polling each time (a program that polls), else at
;             once; h: INT 9 left alone (not hooked: a VKD may paste
;             differently into a program that hooks it), the K lines' n9
;             then the BIOS buffer's tail (40:1Ch) before the call, which
;             moves only for keys that came through INT 9
;
; Each key is echoed through the BIOS (teletype; CR also gets an LF).
; Esc ends it and writes C:\PK1.LOG, one line per record:
;   K tick ax n9     INT 16h AH=00h's AX, n9 = INT 9s seen so far
;   I tick sc        an INT 9: port 60h's byte
; (hex). At most MAXREC records are kept.
        bits 16
        cpu 8086
        org 100h

MAXREC  equ 1500

start:
        mov si, 81h
        xor ax, ax
.d:     mov bl, [si]
        cmp bl, '0'
        jb .dd
        cmp bl, '9'
        ja .dd
        sub bl, '0'
        mov cx, 10
        mul cx
        xor bh, bh
        add ax, bx
        inc si
        jmp .d
.dd:    cmp bl, ' '
        jne .h
        inc si
        jmp .d
.h:     cmp bl, 'h'
        jne .ok
        mov byte [nohook], 1
        inc si
        jmp .d
.ok:    mov [poll], ax
        cmp byte [nohook], 0
        jne .hooked
        mov ax, 3509h
        int 21h
        mov [old9], bx
        mov [old9 + 2], es
        push cs
        pop es
        cld
        mov dx, int9
        mov ax, 2509h
        int 21h
.hooked:
        mov dx, hello
        mov ah, 9
        int 21h

keys:   mov cx, [poll]
        jcxz .get
        call tick
        mov [t0], ax
.w:     mov ah, 1
        int 16h
        jz .w
        call tick
        sub ax, [t0]
        cmp ax, [poll]
        jb .w
.get:   mov dx, [n9]
        cmp byte [nohook], 0
        je .g2
        push ds
        xor ax, ax
        mov ds, ax
        mov dx, [41Ch]
        pop ds
.g2:    xor ah, ah
        int 16h
        push ax
        mov bx, ax
        mov al, 'K'
        call rec
        pop ax
        cmp al, 1Bh
        je done
        mov ah, 0Eh
        xor bh, bh
        push ax
        int 10h
        pop ax
        cmp al, 0Dh
        jne keys
        mov ax, 0E0Ah
        int 10h
        jmp keys

done:   cmp byte [nohook], 0
        jne .unh
        push ds
        lds dx, [old9]
        mov ax, 2509h
        int 21h
        pop ds
.unh:   mov ah, 3Ch
        xor cx, cx
        mov dx, logname
        int 21h
        jc .x
        mov bx, ax
        mov cx, [outp]
        sub cx, out
        mov dx, out
        mov ah, 40h
        int 21h
        mov ah, 3Eh
        int 21h
.x:     mov ax, 4C00h
        int 21h

; AL kind, BX value, DX second value (K only): a line into the log
rec:    cmp word [nrec], MAXREC
        jae .q
        inc word [nrec]
        push di
        mov di, [outp]
        stosb
        push ax
        mov al, ' '
        stosb
        call tick
        call hex4
        mov al, ' '
        stosb
        mov ax, bx
        call hex4
        pop ax
        cmp al, 'K'
        jne .e
        mov al, ' '
        stosb
        mov ax, dx
        call hex4
.e:     mov ax, 0A0Dh
        stosw
        mov [outp], di
        pop di
.q:     ret

; AX -> 4 hex digits at ES:DI (ES = DS here)
hex4:   push cx
        mov cx, 4
.l:     push cx
        mov cl, 4
        rol ax, cl
        pop cx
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

tick:   push ds
        xor ax, ax
        mov ds, ax
        mov ax, [46Ch]
        pop ds
        ret

int9:   push ax
        push bx
        push dx
        push di
        push ds
        push es
        push cs
        pop ds
        push cs
        pop es
        cld
        inc word [n9]
        in al, 60h
        xor ah, ah
        mov bx, ax
        mov al, 'I'
        call rec
        pop es
        pop ds
        pop di
        pop dx
        pop bx
        pop ax
        jmp far [cs:old9]

hello   db 'PK1: type or paste; Esc ends', 0Dh, 0Ah, '$'
logname db 'C:\PK1.LOG', 0
poll    dw 0
nohook  db 0
t0      dw 0
n9      dw 0
nrec    dw 0
old9    dd 0
outp    dw out
out:
