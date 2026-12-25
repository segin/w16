; cl1.asm - CL1.COM: Windows' clipboard from a DOS box (INT 2Fh 17xxh, the
; interface the Windows 3.x SDK describes for DOS programs), every function
; in turn, the registers that come back in C:\CL1.LOG. Black-box probe for
; WINOA386 and SHELL (ARCHITECTURE.md 12.11; tests/woaobs.sh).

        bits 16
        cpu 286
        org 100h

%macro CALL2F 2                         ; name, AX; the other registers set before
        mov ax, %2
        int 2Fh
        call regs
        db %1, 0
%endmacro

start:  cld
        mov dx, fname
        xor cx, cx
        mov ah, 3Ch
        int 21h
        mov [fh], ax
        mov dx, 5555h
        CALL2F 'version', 1700h
        mov dx, 7
        CALL2F 'size, not open', 1704h
        CALL2F 'open', 1701h
        CALL2F 'open again', 1701h
        CALL2F 'empty', 1702h
        mov dx, 7                       ; CF_OEMTEXT
        CALL2F 'size, empty', 1704h
        mov dx, 7
        mov bx, text
        xor si, si
        mov cx, text_len
        CALL2F 'set', 1703h
        mov dx, 7
        CALL2F 'size', 1704h
        mov dx, 1
        CALL2F 'size of CF_TEXT', 1704h
        mov dx, 7
        mov bx, buf
        CALL2F 'get', 1705h
        mov si, buf
        call cmpbuf
        mov dx, 3333h
        CALL2F 'close', 1708h
        CALL2F 'close again', 1708h
        mov dx, 7
        mov bx, buf
        CALL2F 'get, closed', 1705h
        xor si, si
        mov cx, 1000h
        CALL2F 'compact', 1709h
        mov dx, 8                       ; HORZRES
        CALL2F 'caps 8', 170Ah
        mov dx, 10
        CALL2F 'caps 10', 170Ah
        CALL2F 'function 6', 1706h
        CALL2F 'function 0B', 170Bh
        ; a bitmap of 16 x 2, 1 bit a pixel, there and back
        CALL2F 'open 3', 1701h
        CALL2F 'empty 3', 1702h
        mov dx, 2
        mov bx, bitmap
        xor si, si
        mov cx, bitmap_len
        CALL2F 'set bitmap', 1703h
        mov dx, 2
        CALL2F 'size bitmap', 1704h
        CALL2F 'close 3', 1708h
        mov ah, 3Eh
        mov bx, [fh]
        int 21h
        mov dx, done
        mov ah, 9
        int 21h
        mov ax, 4C2Ah
        int 21h

cmpbuf: push si
        mov di, text
        mov cx, text_len
        repe cmpsb
        mov dx, same
        je .s
        mov dx, differ
.s:     pop si
        mov cx, 16
        mov bx, [fh]
        mov ah, 40h
        int 21h
        ret

; regs: a line "name: ax bx cx dx" with the registers at the call
regs:   mov [r_ax], ax
        mov [r_bx], bx
        mov [r_cx], cx
        mov [r_dx], dx
        pop si
        mov di, line
.n:     lodsb
        or al, al
        jz .v
        stosb
        jmp .n
.v:     push si
        mov al, ':'
        stosb
        mov si, r_ax
        mov cx, 4
.r:     mov al, ' '
        stosb
        lodsw
        call hex
        loop .r
        mov ax, 0A0Dh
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

fname   db 'C:\CL1.LOG', 0
done    db 'CL1 done', 13, 10, '$'
same    db 'data the same ', 13, 10
differ  db 'data DIFFERENT', 13, 10
text    db 'From a DOS box', 13, 10, 'second line', 0
text_len equ $ - text
bitmap  dw 0, 16, 2, 2                  ; BITMAP: type, width, height, bytes a line
        db 1, 1                         ; planes, bits
        dd 0
        db 0AAh, 55h, 0F0h, 0Fh
bitmap_len equ $ - bitmap
fh      dw 0
r_ax    dw 0
r_bx    dw 0
r_cx    dw 0
r_dx    dw 0
line    times 80 db 0
buf:
