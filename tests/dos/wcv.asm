; wcv.asm - WCV.COM: how long WIN.COM's start-up logo takes, and what it
; drew (tests/wclogo.sh).
;   WCV T    appends "T <ticks>" to C:\WCV.TXT: the BIOS tick count
;            (0040:006Ch, 18.2 a second), run right before WIN.
;   WCV      (any other tail; as WSWAP.EXE or WIN386.EXE, the program
;            WIN.COM starts after the logo) appends "S <ticks> <mode>"
;            (the video mode) and writes C:\WCV.BIN: the attribute
;            controller's 16 palette registers and overscan (INT 10h
;            1009h, 17 bytes), DAC registers 0-15 (1017h, 48 bytes), then
;            planes 0-3 of A000:0000-95FFh (mode 12h's 640 x 480, 38400
;            bytes each, read through the graphics controller's read map
;            select). Exits 0.
; For WIN.COM's audit: the logo drawn before and after a faster decoder
; must be the same, byte for byte.
; Public domain (CC0 1.0, LICENSE).

        bits 16
        cpu 8086
        org 100h

start:
        cld
        mov sp, stack_top
        mov bx, (end_of_image - start + 100h + 15) / 16
        mov ah, 4Ah
        int 21h
        push ds
        mov ax, 40h                     ; the ticks first
        mov ds, ax
        mov ax, [6Ch]
        mov dx, [6Eh]
        pop ds
        mov [ticks], ax
        mov [ticks + 2], dx
        mov si, 81h
.sk:    lodsb
        cmp al, ' '
        je .sk
        and al, 0DFh
        mov byte [line], 'T'
        cmp al, 'T'
        je .txt
        mov byte [line], 'S'
        mov ah, 0Fh
        int 10h
        mov [vmode], al
        ; the dump
        mov dx, n_bin
        xor cx, cx
        mov ah, 3Ch
        int 21h
        jc .txt
        mov [h], ax
        mov ax, 1009h
        mov dx, buf
        int 10h
        mov ax, 1017h
        xor bx, bx
        mov cx, 16
        mov dx, buf + 17
        int 10h
        mov bx, [h]
        mov dx, buf
        mov cx, 17 + 48
        mov ah, 40h
        int 21h
        xor cx, cx                      ; CL = the plane
.pl:    push cx
        mov dx, 3CEh                    ; read map select
        mov al, 4
        out dx, al
        inc dx
        mov al, cl
        out dx, al
        mov bx, [h]
        mov cx, 38400
        xor dx, dx
        push ds
        mov ax, 0A000h
        mov ds, ax
        mov ah, 40h
        int 21h
        pop ds
        pop cx
        inc cl
        cmp cl, 4
        jb .pl
        mov dx, 3CEh
        mov al, 4
        out dx, al
        inc dx
        xor al, al
        out dx, al
        mov bx, [h]
        mov ah, 3Eh
        int 21h
.txt:   ; "T|S <ticks> <mode>" CR LF to C:\WCV.TXT
        mov di, line + 1
        mov al, ' '
        stosb
        mov ax, [ticks + 2]
        call hex4
        mov ax, [ticks]
        call hex4
        mov al, ' '
        stosb
        mov al, [vmode]
        call hex2
        mov ax, 0A0Dh
        stosw
        mov dx, n_txt
        mov ax, 3D01h
        int 21h
        jnc .op
        mov dx, n_txt
        xor cx, cx
        mov ah, 3Ch
        int 21h
        jc .x
.op:    mov bx, ax
        mov ax, 4202h
        xor cx, cx
        xor dx, dx
        int 21h
        mov dx, line
        mov cx, di
        sub cx, dx
        mov ah, 40h
        int 21h
        mov ah, 3Eh
        int 21h
.x:     mov ax, 4C00h
        int 21h

hex4:   push ax
        mov al, ah
        call hex2
        pop ax
hex2:   push ax
        mov cl, 4
        shr al, cl
        call .d
        pop ax
        and al, 0Fh
.d:     add al, '0'
        cmp al, '9'
        jbe .s
        add al, 7
.s:     stosb
        ret

n_txt:  db 'C:\WCV.TXT', 0
n_bin:  db 'C:\WCV.BIN', 0
ticks:  dd 0
vmode:  db 0FFh
h:      dw 0
line:   times 32 db 0
buf:    times 80 db 0
        align 2
        times 256 db 0
stack_top:
end_of_image:
