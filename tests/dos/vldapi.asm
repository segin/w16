; vldapi.asm - VLDAPI.COM, a test program: the API VXDLDR.386 has for DOS
; programs (INT 2Fh AX=1684h, BX=0027h; tests/vxdldr.sh). Each call with its
; carry, AX and DX on standard output.
        cpu 386
        bits 16
        org 100h
        mov ax, 1684h
        mov bx, 27h
        xor di, di
        mov es, di
        int 2Fh
        mov [entry], di
        mov [entry + 2], es
        push ds
        pop es
        mov ax, [entry]
        or ax, [entry + 2]
        mov dx, m_none
        jz .end
        mov si, calls
.next:  mov dx, [si]                    ; its name, AX, BX, DX
        or dx, dx
        mov dx, m_done
        jz .end
        mov dx, [si]
        mov ah, 9
        int 21h
        mov ax, [si + 2]
        mov bx, [si + 4]
        mov dx, [si + 6]
        push si
        stc
        call far [entry]
        pop si
        push dx
        push ax
        mov dx, m_ok
        jnc .t
        mov dx, m_carry
.t:     mov ah, 9
        int 21h
        pop ax
        call hex
        pop ax
        cmp word [si + 2], 0            ; (else DX is a place in here)
        jne .l
        call hex
.l:     mov dx, m_line
        mov ah, 9
        int 21h
        add si, 8
        jmp .next
.end:   mov ah, 9
        int 21h
        mov ax, 4C00h
        int 21h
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
        mov dl, ' '
        mov ah, 2
        int 21h
        ret
entry:  dd 0
calls:  dw m_ver, 0, 0, 0
        dw m_3, 3, 0, 0
        dw m_ffff, 0FFFFh, 0, 0
        dw m_not, 1, 0, f_not
        dw m_refuse, 1, 0, f_refuse
        dw m_load, 1, 0, f_new
        dw m_load, 1, 0, f_new
        dw m_name, 2, 0, n_wrong
        dw m_name, 2, 0, n_right
        dw m_rel, 1, 0, f_rel
        dw m_id, 2, 7FE3h, 0
        dw m_id, 2, 7FE3h, 0
        dw 0
m_ver:  db 'version $'
m_3:    db 'function 3 $'
m_ffff: db 'function FFFF $'
m_not:  db 'load, not there $'
m_refuse: db 'load, refuses $'
m_load: db 'load $'
m_rel:  db 'load, relative $'
m_name: db 'unload by name $'
m_id:   db 'unload by number $'
f_not:  db 'C:\D32\NOTHERE.D32', 0
f_refuse: db 'C:\D32\REFUSE.D32', 0
f_new:  db 'C:\D32\NEW.D32', 0
f_rel:  db '\D32\OTHER.D32', 0
n_wrong: db 'NOSUCH', 0
n_right: db 'TNew', 0
m_ok:   db 'ok $'
m_carry: db 'carry $'
m_none: db 'no API', 13, 10, '$'
m_done: db 'api done', 13, 10, '$'
m_line: db 13, 10, '$'
