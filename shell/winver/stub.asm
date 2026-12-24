; stub.asm - WINVER.EXE started from DOS: the version, exit code 1, as
; Windows 3.1's (ARCHITECTURE.md 15.21). nasm -f bin, an MZ program itself.
        bits 16
        cpu 8086
        org 0
hdr:    db 'MZ'
        dw (end - hdr) % 512, (end - hdr + 511) / 512, 0, 4
        dw 10h, 0FFFFh, 0, 200h, 0, start - 64, 0, 40h, 0
        times 64 - ($ - hdr) db 0
start:  push cs
        pop ds
        mov dx, text - 64
        mov ah, 9
        int 21h
        mov ax, 4C01h
        int 21h
text:   db 'w16, Windows Version 3.10', 13, 10, '$'
end:
