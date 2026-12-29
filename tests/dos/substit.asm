; substit.asm - SUBSTIT.COM, a test program: makes S: the directory C:\WINDOWS,
; as SUBST does, in DOS's table of drives (MS-DOS 4.00 and 5; tests/smb/ifscmp.sh,
; vfatsubst). "j" in its tail: marks it as JOIN does instead.
        cpu 8086
        org 100h
        cld
        mov ah, 52h
        int 21h
        les bx, [es:bx + 16h]           ; the table of drives, 58h bytes each
        push es
        pop ds
        lea si, [bx + 2 * 58h]          ; C:
        lea di, [bx + 18 * 58h]         ; S:
        push di
        mov cx, 58h
        rep movsb
        pop di
        push cs
        pop ds
        mov si, dir
        push di
        mov cx, dirend - dir
        rep movsb
        pop di
        mov ax, 5000h                   ; in use, a SUBST
        cmp byte [82h], 'j'
        jne .f
        mov ax, 6000h
.f:     mov [es:di + 43h], ax
        mov word [es:di + 49h], 0FFFFh  ; the directory's cluster: to be looked for
        mov word [es:di + 4Fh], dirend - dir - 1        ; its root
        mov ax, 4C00h
        int 21h
dir:    db 'C:\WINDOWS', 0
dirend:
