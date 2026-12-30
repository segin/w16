; loada.asm - NET.EXE: what a C function cannot do when device drivers are
; loaded after DOS has started (load.c)
        cpu 8086
        segment LOADA_TEXT class=CODE align=2 use16
        global jump_high_, call_driver_, call_protman_

; void jump_high(unsigned psp, unsigned ss, unsigned sp, unsigned cs, unsigned ip): the program is started
; once more, from where it was loaded: as DOS starts one. AX, DX, BX, CX, and one on the stack
jump_high_:
        mov bp, sp
        mov di, [bp+4]                  ; ip
        cli
        mov ss, dx
        mov sp, bx
        sti
        mov ds, ax
        mov es, ax
        push cx
        push di
        xor ax, ax
        xor bx, bx
        retf

; void call_driver(void far *request, unsigned segment, unsigned strategy, unsigned interrupt): its two
; routines, one after the other, as DOS calls them. DX:AX, BX, CX, and one on the stack
call_driver_:
        push bp
        mov bp, sp
        push si
        push di
        push es
        push ds
        mov si, [bp+6]                  ; the interrupt routine
        mov es, dx
        mov di, ax
        push bx
        push si
        push di
        push es
        ; strategy: far call to BX:CX with ES:BX the request
        push cs
        mov ax, .one
        push ax
        push bx
        push cx
        mov bx, di
        retf
.one:   pop es
        pop di
        pop si
        pop bx
        push cs
        mov ax, .two
        push ax
        push bx
        push si
        mov bx, di
        retf
.two:   cld
        sti
        pop ds
        pop es
        pop di
        pop si
        pop bp
        retf 2

; unsigned call_protman(void far *request, unsigned seg, unsigned off, unsigned its_ds): PROTMAN's
; entry, as NDIS 2.0.1 has it: the request block's address and its data segment pushed
call_protman_:
        push bp
        mov bp, sp
        push si
        push di
        push es
        push ds
        push dx
        push ax
        push word [bp+6]
        mov ax, cs
        push ax
        mov ax, .back
        push ax
        push bx
        push cx
        retf
.back:  cld
        sti
        lea sp, [bp-8]                  ; (whoever has cleaned up)
        pop ds
        pop es
        pop di
        pop si
        pop bp
        retf 2
