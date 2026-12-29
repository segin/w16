; evvm.asm - EVVM.COM, a test program: asks VXX.386 (tests/vxd/vxx.c) for events
; in its own virtual machine and gives them two seconds to come.
        cpu 8086
        org 100h
        mov ax, 0FE02h
        int 21h
        mov ah, 0
        int 1Ah
        mov bx, dx
.wait:  mov ah, 0
        int 1Ah
        sub dx, bx
        cmp dx, 36
        jb .wait
        mov ax, 4C00h
        int 21h
