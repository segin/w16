; smartst.asm - SMARTST.COM, a test program: what SMARTDRV says of drives C:
; to E: (INT 2Fh AX=4A10h, BX=3), on standard output (tests/smb/ifscmp.sh,
; vfatsmart).
        cpu 386
        bits 16
        org 100h
        mov ax, 4A10h
        xor bx, bx
        mov cx, 0EBABh
        int 2Fh
        cmp ax, 0BABEh
        mov dx, m_none
        jne .end
        mov bp, 2
.next:  push bp
        mov dx, bp
        add dl, 'A'
        mov ah, 2
        int 21h
        mov ax, 4A10h
        mov bx, 3
        xor dx, dx
        int 2Fh
        mov cx, 2
.d:     rol dl, 4
        push dx
        and dl, 15
        add dl, '0'
        cmp dl, '9'
        jbe .p
        add dl, 7
.p:     mov ah, 2
        int 21h
        pop dx
        loop .d
        mov dl, ' '
        mov ah, 2
        int 21h
        pop bp
        inc bp
        cmp bp, 5
        jb .next
        mov dx, m_line
.end:   mov ah, 9
        int 21h
        mov ax, 4C00h
        int 21h
m_none: db 'no SMARTDRV'
m_line: db 13, 10, '$'
