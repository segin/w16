; rawdisk.asm - RAWDISK.COM, a test program: what a disk tool gets that goes
; past the file system: drive C:'s last sector read and written back unchanged
; by DOS (INT 25h, 26h), a sector of the gap before the first partition by the
; BIOS (INT 13h), the boot sector by INT 21h AX=440Dh. Each with its carry and
; AX on standard output.
        cpu 386
        bits 16
        org 100h
        mov ax, 440Dh                   ; the drive's parameters: how many sectors
        mov bx, 3
        mov cx, 0860h
        mov dx, parms
        mov byte [parms], 1
        int 21h
        mov si, m_p
        call say
        mov si, parms                   ; (the kind, the BPB)
        mov bp, 16
.w:     lodsw
        call hex
        dec bp
        jnz .w
        mov dword [pkt], 64000
        mov word [pkt + 4], 1
        mov word [pkt + 6], buf
        mov [pkt + 8], ds
        mov al, 2
        mov cx, -1
        mov bx, pkt
        int 25h
        pop dx
        mov si, m_25
        call say
        mov al, 2
        mov cx, -1
        mov bx, pkt
        int 26h
        pop dx
        mov si, m_26
        call say
        mov ax, 0201h
        mov bx, buf
        mov cx, 5
        mov dx, 80h
        int 13h
        mov si, m_13r
        call say
        mov ax, 0301h
        mov bx, buf
        mov cx, 5
        mov dx, 80h
        int 13h
        mov si, m_13w
        call say
        mov ax, 440Dh                   ; track 0's first sector read
        mov bx, 3
        mov cx, 0861h
        mov dx, rw
        mov [rw + 11], ds
        int 21h
        mov si, m_ioc
        call say
        mov ax, 4C00h
        int 21h
say:    pushf
        push ax
        mov dx, si
        mov ah, 9
        int 21h
        pop ax
        popf
        mov dx, m_ok
        jnc .t
        mov dx, m_cf
.t:     push ax
        mov ah, 9
        int 21h
        pop ax
        call hex
        ret
hex:    mov cx, 4
.d:     rol ax, 4
        push ax
        and al, 15
        add al, '0'
        cmp al, '9'
        jbe .p
        add al, 7
.p:     mov dl, al
        mov ah, 2
        int 21h
        pop ax
        loop .d
        mov dx, m_nl
        mov ah, 9
        int 21h
        ret
m_p:    db 'parameters $'
m_25:   db 'int 25h $'
m_26:   db 'int 26h $'
m_13r:  db 'int 13h read $'
m_13w:  db 'int 13h write $'
m_ioc:  db 'track read $'
m_ok:   db 'ok $'
m_cf:   db 'error $'
m_nl:   db 13, 10, '$'
rw:     db 0
        dw 0, 0, 0, 1, buf, 0
pkt:    times 5 dw 0
parms:  times 64 db 0
buf:    times 1024 db 0
