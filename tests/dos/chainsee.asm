; chainsee.asm - CHAINSEE.SYS: hooks INT 21h, 2Fh, 2Ah, 17h and 08h when
; CONFIG.SYS loads it, before the driver under test, and counts what comes
; down to them: what that driver passed on (tests/dos/ifsprobe.c).
; INT 2Fh AX=F600h gives ES:BX, the table: a running number, then for each
; vector (21 2F 2A 17 08) how often, the running number and AX of the last.
; With /D it is a kernel debugger too: INT 68h AH=43h answers F386h, and
; each INT 68h is kept behind the table: how many, then of the first eight
; AX BX CX DX SI DI ES and ten bytes at ES:DI.
        cpu 8086
        bits 16
        org 0
        dd -1
        dw 8000h, strat, intr
        db 'CHAINSE$'
req     dd 0
seq     dw 0
tab     times 5*3 dw 0
calls68 dw 0
rec68   times 8*24 db 0
strat:  mov [cs:req], bx
        mov [cs:req + 2], es
        retf

%macro hook 2                   ; vector, index
h%1:    cmp word [cs:off%1], 0
        inc word [cs:tab + %2*6]
        push ax
        mov ax, [cs:seq]
        inc ax
        mov [cs:seq], ax
        mov [cs:tab + %2*6 + 2], ax
        pop ax
        mov [cs:tab + %2*6 + 4], ax
%if %1 = 2Fh
        cmp ax, 0F600h
        jne .on
        push cs
        pop es
        mov bx, seq
        iret
.on:
%endif
        db 0EAh
off%1   dd 0
%endmacro
        hook 21h, 0
        hook 2Fh, 1
        hook 2Ah, 2
        hook 17h, 3
        hook 08h, 4

h68h:   push bp
        push si
        push di
        push ds
        push es
        push cx
        push cs
        pop ds
        mov bp, [calls68]
        inc word [calls68]
        cmp bp, 8
        jae .full
        push ax
        mov ax, 24
        push dx
        mul bp
        pop dx
        mov bp, ax
        pop ax
        add bp, rec68
        mov [ds:bp], ax
        mov [ds:bp + 2], bx
        mov [ds:bp + 4], cx
        mov [ds:bp + 6], dx
        mov [ds:bp + 8], si
        mov [ds:bp + 10], di
        mov [ds:bp + 12], es
        push es
        pop ds
        push cs
        pop es
        mov si, di
        lea di, [bp + 14]
        mov cx, 5
        cld
        rep movsw
.full:  pop cx
        pop es
        pop ds
        pop di
        pop si
        pop bp
        cmp ah, 43h
        jne .done
        mov ax, 0F386h
.done:  iret

intr:   push ax
        push bx
        push ds
        push es
        lds bx, [cs:req]
        mov word [bx + 3], 0100h
        cmp byte [bx + 2], 0
        jne .done
        mov word [bx + 14], init
        mov [bx + 16], cs
        push si
        lds si, [bx + 18]               ; the CONFIG.SYS line
.line:  lodsb
        cmp al, 13
        je .plain
        cmp al, 10
        je .plain
        cmp al, 0
        je .plain
        cmp al, '/'
        jne .line
        lodsb
        and al, 0DFh
        cmp al, 'D'
        jne .line
        xor ax, ax
        mov es, ax
        cli
        mov word [es:68h*4], h68h
        mov [es:68h*4 + 2], cs
        sti
.plain: pop si
        push cs
        pop ds
        xor ax, ax
        mov es, ax
        cli
%macro take 1
        mov ax, [es:%1*4]
        mov [off%1], ax
        mov ax, [es:%1*4 + 2]
        mov [off%1 + 2], ax
        mov word [es:%1*4], h%1
        mov [es:%1*4 + 2], cs
%endmacro
        take 21h
        take 2Fh
        take 2Ah
        take 17h
        take 08h
        sti
.done:  pop es
        pop ds
        pop bx
        pop ax
        retf
init:
