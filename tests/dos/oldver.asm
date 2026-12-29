; oldver.asm - OLDVER.COM, a test program: from now on DOS says that it is an
; older one (INT 21h AH=30h: the version of its command tail, "3.30"; 3.30
; without), to see what looks at it. Nothing else changes: DOS's tables stay
; the real version's.
;   INSTALL=C:\OLDVER.COM 3.30      or from the prompt

        cpu 8086
        bits 16
        org 100h

        jmp start

old21:  dd 0
ver:    db 3, 30                        ; AL, AH

new21:  cmp ah, 30h
        je .v
        cmp ax, 3306h                   ; (the true version: DOS 5 on)
        je .t
        jmp far [cs:old21]
.t:     mov al, 0FFh
        iret
.v:     pushf
        call far [cs:old21]
        mov ax, [cs:ver]
        iret
resident:

; @brief A number of the tail's. @return AL it, SI behind it, CF: none
number: xor ax, ax
        mov cl, 1
.n:     mov bl, [si]
        sub bl, '0'
        cmp bl, 9
        ja .e
        mov ch, 10
        mul ch
        add al, bl
        inc si
        mov cl, 0
        jmp .n
.e:     shr cl, 1
        ret

start:  mov si, 81h
.b:     cmp byte [si], ' '
        jne .g
        inc si
        jmp .b
.g:     call number
        jc .on
        mov [ver], al
        mov byte [ver + 1], 0
        cmp byte [si], '.'
        jne .on
        inc si
        call number
        mov [ver + 1], al
.on:    mov ax, 3521h
        int 21h
        mov [old21], bx
        mov [old21 + 2], es
        mov ax, 2521h
        mov dx, new21
        int 21h
        mov dx, resident
        int 27h
