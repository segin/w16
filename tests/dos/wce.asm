; wce.asm - WCE.COM: run a program with an empty environment, or with the
; direction flag set.
;   WCE [-e] [-d] PROGRAM [ARGS]
;        EXECs PROGRAM (a full path) with the command tail " ARGS", then
;        exits with the program's exit code (FFh if the EXEC failed).
;        -e: with an environment block of no strings (00 00; DOS adds the
;        string count and the program's path after it), else WCE's own;
;        -d: with the direction flag set when it calls EXEC.
; For WIN.COM's audit (how WIN.COM reads its own path and builds windir=
; from an environment without strings, and whether it clears DF;
; tests/wincom.sh emptyenv, dfstart).
; Black-box probe for w16's WIN.COM (ARCHITECTURE.md 9.5).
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
        mov si, 81h                     ; the options, the program's name
        mov di, prog
.sk:    lodsb
        cmp al, ' '
        je .sk
        cmp al, 9
        je .sk
        cmp al, '-'
        jne .nm
        lodsb
        and al, 0DFh
        cmp al, 'E'
        jne .o2
        mov byte [empty], 1
.o2:    cmp al, 'D'
        jne .sk
        mov byte [setdf], 1
        jmp .sk
.nm:    cmp al, 0Dh
        je .ne
        cmp al, ' '
        je .ne
        cmp al, 9
        je .ne
        stosb
        lodsb
        jmp .nm
.ne:    mov byte [di], 0
        dec si                          ; the rest is the tail
        mov di, tail + 1
        xor cx, cx
.tl:    lodsb
        cmp al, 0Dh
        je .te
        stosb
        inc cx
        cmp cx, 126
        jb .tl
.te:    mov byte [di], 0Dh
        mov [tail], cl
        mov ax, envblk                  ; (paragraph-aligned)
        mov cl, 4
        shr ax, cl
        mov bx, cs
        add ax, bx
        cmp byte [empty], 0
        jne .env
        xor ax, ax                      ; (0: a copy of ours)
.env:   mov [pb], ax
        mov [pb + 4], cs
        mov [pb + 8], cs
        mov [pb + 12], cs
        mov [save_sp], sp
        mov dx, prog
        mov bx, pb
        mov ax, 4B00h
        cmp byte [setdf], 0
        je .ex
        std
.ex:    int 21h
        cld
        cli
        mov bx, cs
        mov ss, bx
        mov sp, [cs:save_sp]
        sti
        push cs
        pop ds
        push cs
        pop es
        mov al, 0FFh
        jc .x
        mov ah, 4Dh
        int 21h
.x:     mov ah, 4Ch
        int 21h

pb:         dw 0, tail, 0, 5Ch, 0, 6Ch, 0
save_sp:    dw 0
empty:      db 0
setdf:      db 0
prog:       times 128 db 0
tail:       times 128 db 0
        align 16
envblk:     dw 0                        ; no strings
            times 14 db 0
        align 2
        times 256 db 0
stack_top:
end_of_image:
