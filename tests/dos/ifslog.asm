; ifslog.asm - IFSLOG.SYS, loaded right after an IFSHLP.SYS: a device of the
; same name, found first, that hands each request on to it but gives its own
; far entry: each call goes to COM1 (function, three words, what came back
; in DX:AX and ES:BX) and on to the driver's; the first INT 2Fh, 21h, 2Ah, 5Ch after a
; handler was attached too (AX BX CX DX, and what came back), but for DOS's
; own (AH=12h) (tests/smb/dosnet.sh, DOSNET_LOG=1).
        cpu 8086
        bits 16
        org 0
hdr:    dd -1
        dw 0D000h, strat, intr
        db 'IFS$HLP$'
req     dd 0
below   dd 0                    ; the driver's far entry
retadr  dd 0
fn      dw 0
sax     dw 0
sbx     dw 0
sdx     dw 0
ses     dw 0
left    dw 0                    ; INT 2Fh still to be told

strat:  mov [cs:req], bx
        mov [cs:req + 2], es
        retf
intr:   push ax
        push bx
        push cx
        push si
        push di
        push ds
        push es
        les bx, [cs:req]
        cmp byte [es:bx + 2], 0
        je .init
        lds si, [cs:hdr]        ; the driver below
        push cs
        mov ax, .strated
        push ax
        push ds
        push word [si + 6]
        retf
.strated:
        lds si, [cs:hdr]
        push cs
        mov ax, .intred
        push ax
        push ds
        push word [si + 8]
        retf
.intred:
        les bx, [cs:req]
        test byte [es:bx + 4], 80h
        jnz .done
        cmp byte [es:bx + 2], 3
        je .data
        cmp byte [es:bx + 2], 4
        jne .done
.data:  les di, [es:bx + 14]
        mov ax, [es:di + 4]
        mov [cs:below], ax
        mov ax, [es:di + 6]
        mov [cs:below + 2], ax
        mov word [es:di + 4], api
        mov [es:di + 6], cs
        jmp .done
.init:  mov word [es:bx + 14], init
        mov [es:bx + 16], cs
        mov word [es:bx + 3], 100h
.done:  pop es
        pop ds
        pop di
        pop si
        pop cx
        pop bx
        pop ax
        retf

; the caller cleans up its arguments: they stay where they are, and the
; driver's return address is changed to here
api:    mov [cs:sax], ax
        pop word [cs:retadr]
        pop word [cs:retadr + 2]
        push bp
        mov bp, sp
        mov ax, [bp + 2]
        mov [cs:fn], ax
        push ax
        mov al, 'F'
        call char
        mov ax, [bp + 2]
        call hex
        mov ax, [bp + 4]
        call hex
        mov ax, [bp + 6]
        call hex
        mov ax, [bp + 8]
        call hex
        pop ax
        pop bp
        mov ax, [cs:sax]
        cmp word [cs:fn], 2
        jne .on
        mov word [cs:left], 0
.on:    push cs
        push word [cs:backadr]
        jmp far [cs:below]

%macro trace 2                  ; number, letter
int%1:  cmp word [cs:left], 0
        je .pass
%if %1 = 2Fh
        cmp ah, 12h
        je .pass
%endif
        dec word [cs:left]
        push ax
        mov al, %2
        call char
        pop ax
        call four
        push bp                 ; (with the caller's flags)
        mov bp, sp
        push word [bp + 6]
        popf
        pop bp
        pushf
        call far [cs:old%1]
        pushf
        push ax
        mov al, '='
        jnc .fine
        mov al, '!'
.fine:  call char
        pop ax
        call four
        push ax
        mov al, 13
        call char
        mov al, 10
        call char
        pop ax
        popf
        retf 2
.pass:  jmp far [cs:old%1]
old%1  dd 0
%endmacro
%macro take 1
        mov ax, [es:%1 * 4]
        mov [cs:old%1], ax
        mov ax, [es:%1 * 4 + 2]
        mov [cs:old%1 + 2], ax
        mov word [es:%1 * 4], int%1
        mov [es:%1 * 4 + 2], cs
%endmacro
hook:   cmp word [cs:old2Fh + 2], 0
        jne .no
        push ax
        push es
        xor ax, ax
        mov es, ax
        pushf
        cli
        take 2Fh
        take 21h
        take 2Ah
        take 5Ch
        popf
        mov word [cs:left], 300
        pop es
        pop ax
.no:    ret
        trace 2Fh, 'M'
        trace 21h, 'D'
        trace 2Ah, 'A'
        trace 5Ch, 'N'
four:   call hex
        push ax
        mov ax, bx
        call hex
        mov ax, cx
        call hex
        mov ax, dx
        call hex
        pop ax
        ret

; the registers before and after: AX BX CX DX SI DI DS ES, the caller's address
help    dd 0
helped: pushf
        push ax
        mov al, 'H'
        call char
        pop ax
        call eight
        push bp
        mov bp, sp
        push ax
        mov ax, [bp + 6]
        call hex
        mov ax, [bp + 4]
        call hex
        mov ax, [bp + 8]
        call hex
        mov ax, [bp + 10]
        call hex
        pop ax
        pop bp
        popf
        call far [cs:help]
        pushf
        push ax
        mov al, '='
        jnc .fine
        mov al, '!'
.fine:  call char
        pop ax
        call eight
        push ax
        mov al, 13
        call char
        mov al, 10
        call char
        pop ax
        popf
        retf
eight:  call four
        push ax
        mov ax, si
        call hex
        mov ax, di
        call hex
        mov ax, ds
        call hex
        mov ax, es
        call hex
        pop ax
        ret

backadr dw back
back:   cmp word [cs:fn], 1
        jne .no1
        call hook               
.no1:   cmp word [cs:fn], 0
        jne .no0
        push es                 ; the address at the shared block's +24h
        push bx
        push ax
        mov es, dx
        mov bx, ax
        cmp word [cs:help + 2], 0
        jne .had
        mov ax, [es:bx + 24h]
        mov [cs:help], ax
        mov ax, [es:bx + 26h]
        mov [cs:help + 2], ax
        mov word [es:bx + 24h], helped
        mov [es:bx + 26h], cs
.had:   pop ax
        pop bx
        pop es
.no0:   push word [cs:retadr + 2]
        push word [cs:retadr]
        pushf
        push ax
        push ax
        mov al, '='
        call char
        mov ax, dx
        call hex
        pop ax
        call hex
        mov ax, es
        call hex
        mov ax, bx
        call hex
        mov al, 13
        call char
        mov al, 10
        call char
        pop ax
        popf
        retf

hex:    push cx                 ; AX, and a blank
        push ax
        mov cx, 4
.dig:   push cx
        mov cl, 4
        rol ax, cl
        pop cx
        push ax
        and al, 15
        add al, '0'
        cmp al, '9'
        jbe .ok
        add al, 7
.ok:    call char
        pop ax
        loop .dig
        mov al, ' '
        call char
        pop ax
        pop cx
        ret
char:   push dx
        push ax
        mov dx, 3FDh
.wait:  in al, dx
        test al, 20h
        jz .wait
        pop ax
        mov dx, 3F8h
        out dx, al
        pop dx
        ret
init:
