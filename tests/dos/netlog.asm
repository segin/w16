; netlog.asm - NETLOG.COM, a resident test program: writes to COM1 what
; programs ask of the network: INT 21h AH=5Fh, and INT 2Fh AH=11h from
; AL=80h, the registers and the first 32 bytes at DS:SI, ES:DI and DS:DX,
; before and after.
        cpu 386
        org 100h
        jmp start
old21:  dd 0
old2f:  dd 0
which:  dd 0

put:    push dx                         ; AL to COM1
        push ax
        mov dx, 3FDh
.wait:  in al, dx
        test al, 20h
        jz .wait
        pop ax
        mov dx, 3F8h
        out dx, al
        pop dx
        ret
nib:    and al, 15
        add al, '0'
        cmp al, '9'
        jbe put
        add al, 39
        jmp put
byte2:  push ax
        shr al, 4
        call nib
        pop ax
        jmp nib
word4:  push ax                         ; AX, and a blank
        mov al, ah
        call byte2
        pop ax
        call byte2
        mov al, ' '
        jmp put
; the frame: [bp+] 0 di, 2 si, 4 bp, 6 sp, 8 bx, 10 dx, 12 cx, 14 ax, 16 ds, 18 es, 20 flags
bytes:  mov cx, 32                      ; FS:BX
.next:  mov al, [fs:bx]
        call byte2
        inc bx
        loop .next
        mov al, 10
        jmp put
show:   mov al, [cs:mark]
        call put
        mov al, ' '
        call put
        mov ax, [bp+14]
        call word4
        mov ax, [bp+8]
        call word4
        mov ax, [bp+12]
        call word4
        mov ax, [bp+10]
        call word4
        mov ax, [bp+2]
        call word4
        mov ax, [bp]
        call word4
        mov ax, [bp+4]
        call word4
        mov ax, [bp+16]
        call word4
        mov ax, [bp+18]
        call word4
        mov ax, [bp+20]
        call word4
        mov al, 10
        call put
        mov fs, [bp+16]
        mov bx, [bp+2]
        call bytes
        mov fs, [bp+18]
        mov bx, [bp]
        call bytes
        mov fs, [bp+16]
        mov bx, [bp+10]
        jmp bytes
mark:   db 0

%macro log 1
        mov byte [cs:mark], %1
        pushf
        push es
        push ds
        pusha
        push fs
        mov bp, sp
        add bp, 2
        call show
        pop fs
        popa
        pop ds
        pop es
        popf
%endmacro

new21:  cmp ah, 5Fh
        je .mine
        jmp far [cs:old21]
.mine:  log '<'
        push word [cs:old21]
        pop word [cs:which]
        push word [cs:old21+2]
        pop word [cs:which+2]
        jmp both
new2f:  cmp ah, 11h
        jne .not
        cmp al, 80h
        jae .mine
.not:   jmp far [cs:old2f]
.mine:  log '['
        push word [cs:old2f]
        pop word [cs:which]
        push word [cs:old2f+2]
        pop word [cs:which+2]
both:   sti
        pushf                           ; (the old one's IRET takes these)
        call far [cs:which]
        log '>'
        retf 2
last:
start:  mov ax, 3521h
        int 21h
        mov [old21], bx
        mov [old21+2], es
        mov ax, 352Fh
        int 21h
        mov [old2f], bx
        mov [old2f+2], es
        mov dx, new21
        mov ax, 2521h
        int 21h
        mov dx, new2f
        mov ax, 252Fh
        int 21h
        mov dx, last+15
        shr dx, 4
        mov ax, 3100h
        int 21h
