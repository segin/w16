; holder.asm - HOLDER.COM, a test program: makes C:\HOLD.DAT ("r" in its tail:
; opens C:\COMMAND.COM for reading instead), writes to it, and stays resident
; with the file open, as a program started before Windows may.
        cpu 8086
        bits 16
        org 100h
        cmp byte [82h], 'r'
        je .read
        mov ah, 3Ch
        xor cx, cx
        mov dx, name
        int 21h
        jc .end
        mov bx, ax
        mov ah, 40h
        mov cx, 100
        mov dx, 100h
        int 21h
        jmp .stay
.read:  mov ax, 3D00h
        mov dx, shell
        int 21h
.stay:  mov dx, 60h
        mov ax, 3100h
        int 21h
.end:   mov ax, 4C01h
        int 21h
name:   db 'C:\HOLD.DAT', 0
shell:  db 'C:\COMMAND.COM', 0
