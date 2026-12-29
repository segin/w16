; badhlp.asm - BADHLP.SYS, a test driver: a device called IFS$HLP$ that is not
; the helper of the file system manager: it takes every call and answers
; nothing (tests/smb/nohelper.sh).
        cpu 8086
        org 0
        dd -1
        dw 0C000h                       ; character, IOCTL
        dw strat, intr
        db 'IFS$HLP$'
req:    dd 0
strat:  mov [cs:req], bx
        mov [cs:req + 2], es
        retf
intr:   push bx
        push es
        les bx, [cs:req]
        cmp byte [es:bx + 2], 0
        jne .done
        mov word [es:bx + 14], end
        mov [es:bx + 16], cs
.done:  mov word [es:bx + 3], 100h
        pop es
        pop bx
        retf
end:
