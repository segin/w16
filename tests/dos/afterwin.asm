; afterwin.asm - AFTERWIN.COM, a test program: starts C:\WINDOWS\WIN.COM /3 and,
; when Windows has ended, says to COM1 and on the screen how DOS finds its disk:
; the errors and results of opening, reading and searching on it, sector 0 by
; the BIOS (INT 13h) and by DOS (INT 25h), then ends. (For what a file system
; driver in Windows left behind: ARCHITECTURE.md 12.52.)

        cpu 386
        bits 16
        org 100h
        mov sp, stack_end
        mov bx, (stack_end - $$ + 100h + 15) / 16
        mov ah, 4Ah
        int 21h
        mov [pb + 4], cs
        mov [pb + 8], cs
        mov [pb + 12], cs
        mov dx, win
        mov bx, pb
        mov ax, 4B00h
        int 21h
        mov ax, cs
        mov ds, ax
        mov es, ax
        cli
        mov ss, ax
        mov sp, stack_end
        sti
        mov si, m_back
        call text
        mov dx, comspec                 ; open
        mov ax, 3D00h
        int 21h
        call result
        jc .noopen
        mov bx, ax
        mov cx, 512
        mov dx, buf
        mov ah, 3Fh
        int 21h
        call result
        call dump
        mov ah, 3Eh
        int 21h
.noopen:
        mov ah, 59h                     ; the extended error
        xor bx, bx
        push ds
        push es
        int 21h
        pop es
        pop ds
        call hex
        mov si, m_13
        call text
        mov ax, 0201h                   ; the partition table
        mov bx, buf
        mov cx, 1
        mov dx, 80h
        int 13h
        call result
        call dump
        mov si, m_25
        call text
        mov word [pkt], 0
        mov word [pkt + 2], 0
        mov word [pkt + 4], 1
        mov word [pkt + 6], buf
        mov [pkt + 8], ds
        mov al, 2
        mov bx, pkt
        mov cx, -1
        int 25h
        pop dx
        call result
        call dump
        mov si, m_end
        call text
        cmp byte [82h], 'w'             ; AFTERWIN w: waits for ever, to be looked at
        je $
        mov ax, 4C00h
        int 21h

result: pushf
        push ax
        mov si, m_ok
        jnc .t
        mov si, m_cf
.t:     call text
        pop ax
        call hex
        popf
        ret
dump:   pusha
        mov si, buf
        mov cx, 16
.n:     lodsw
        push cx
        call hex
        pop cx
        loop .n
        popa
        ret
hex:    pusha
        mov cx, 4
        mov bx, ax
.d:     rol bx, 4
        mov al, bl
        and al, 15
        add al, '0'
        cmp al, '9'
        jbe .p
        add al, 7
.p:     call char
        loop .d
        mov al, ' '
        call char
        popa
        ret
text:   lodsb
        or al, al
        jz .r
        call char
        jmp text
.r:     ret
char:   pusha
        mov ah, al
        mov dx, 3FDh
        mov cx, 0FFFFh
.w:     in al, dx
        test al, 20h
        loopz .w
        mov al, ah
        mov dx, 3F8h
        out dx, al
        mov ah, 0Eh
        mov bx, 7
        int 10h
        popa
        ret

win:     db 'C:\WINDOWS\WIN.COM', 0
comspec: db 'C:\COMMAND.COM', 0
tail:    db 3, ' /3', 13
pb:      dw 0, tail, 0, 5Ch, 0, 6Ch, 0
m_back:  db 13, 10, 'AFTERWIN file ', 0
m_ok:    db 'ok ', 0
m_cf:    db 'error ', 0
m_13:    db 13, 10, 'AFTERWIN int 13h ', 0
m_25:    db 13, 10, 'AFTERWIN int 25h ', 0
m_end:   db 13, 10, 'AFTERWIN end', 13, 10, 0
        align 4
pkt:    times 5 dw 0
buf:    times 512 db 0
        times 512 db 0
stack_end:
