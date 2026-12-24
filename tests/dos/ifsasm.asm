; ifsasm.asm - IFSPROBE.EXE's assembly half (tests/dos/ifsprobe.c): calls
; to IFS$HLP$'s far entry, interrupts with every register given, and the
; handler the probe attaches. The handler keeps the registers and the
; stack it was entered with, then by its mode:
;   0  leaves: back to where the interrupt was issued, the stack as there
;   1  a far return, with the flags and AX the probe gave
;   2  jumps to the address in _h_next, everything as it came
;   3  takes BX back from the stack and IRETs, with the AX and flags given
;   5  the same, AX and the flags as they came
;   4  the same as 3, CX DX SI DI changed
;   6  the first time as 2, then as 3
;   7  the first time as 2 with _h_push (16 words, the top one first) on the
;      stack too, then leaves; with _h_npush 9, the registers themselves in
;      BX's place, and carry in the interrupt's flags
; _h_area not 0: the printer's area there (a far address) is emptied
; and puts the running number of CHAINSEE.SYS (_g_seq) in _h_seq
        cpu 386
        bits 16
        segment _TEXT class=CODE align=16 use16 public

        global _doint_, doint_, api_, handler_
        extern _g_in, _g_out, _g_hit, _h_mode, _h_ax, _h_fl, _h_next, _h_rec, _g_api, _g_seq, _h_seq, _h_ext, _h_sda, _h_push, _h_npush, _h_area

; the registers' order in _g_in/_g_out: ax bx cx dx si di bp ds es flags
%macro store 1                  ; the registers to %1 in DGROUP
        push ds
        push ax
        mov ax, DGROUP
        mov ds, ax
        pop word [%1]
        pop word [%1 + 14]
        mov [%1 + 2], bx
        mov [%1 + 4], cx
        mov [%1 + 6], dx
        mov [%1 + 8], si
        mov [%1 + 10], di
        mov [%1 + 12], bp
        mov [%1 + 16], es
%endmacro

; void doint(int vector): the interrupt (or, vector 100h, a far call of
; _g_api) with _g_in's registers, the answer in _g_out
_doint_:
doint_:
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        push ds
        push es
        mov [cs:vec], al
        jmp short $+2
        mov [cs:sss], ss
        mov [cs:ssp], sp
        mov bx, [_g_in + 2]
        mov cx, [_g_in + 4]
        mov dx, [_g_in + 6]
        mov si, [_g_in + 8]
        mov di, [_g_in + 10]
        mov bp, [_g_in + 12]
        mov es, [_g_in + 16]
        mov ax, [_g_in]
        mov ds, [_g_in + 14]
        clc
        db 0CDh
vec:    db 21h
        global _int_back
_int_back:
        pushf
        pop word [cs:sfl]
back:   store _g_out
        push word [cs:sfl]
        pop word [_g_out + 18]
        cli
        mov ss, [cs:sss]
        mov sp, [cs:ssp]
        sti
        cld
        pop es
        pop ds
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; where a program's end comes back to (its PSP:0Ah): as an interrupt does
        global ended_
ended_: xor ax, ax
        push ax
        popf
        jmp _int_back

; void api(int words): a far call of _g_api, _g_in[0..] pushed as C's
; arguments (the first last); AX BX CX DX ES in _g_out
api_:   push bx
        push cx
        push dx
        push si
        push di
        push bp
        push ds
        push es
        mov bp, sp
        mov si, ax
.p:     or si, si
        jz .go
        dec si
        mov bx, si
        add bx, bx
        push word [_g_in + bx]
        jmp .p
.go:    call far [_g_api]
        mov sp, bp
        store _g_out
        pop es
        pop ds
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; the attached handler: _h_rec gets ax..es, flags, sp, ss, 24 stack words
handler_:
        pushf
        pop word [cs:hfl]
        mov [cs:hax], ax
        store _h_rec
        push word [cs:hfl]
        pop word [_h_rec + 18]
        mov [_h_rec + 20], sp
        mov [_h_rec + 22], ss
        inc word [_g_hit]
        mov si, sp
        mov di, _h_rec + 24
        push ds
        pop es
        mov cx, 24
.c:     mov ax, [ss:si]
        mov [di], ax
        add si, 2
        add di, 2
        loop .c
        les di, [_g_seq]
        mov ax, [es:di]
        inc ax
        mov [es:di], ax
        mov [_h_seq], ax
        cmp word [_h_mode], 0
        je .leave
        cmp word [_h_mode], 7
        jne .regs
        cmp word [_g_hit], 1
        je .regs
        cmp word [_h_rec + 2], 0D2h     ; (DOS asking for the error's text:
        jne .leave                      ; it has it itself)
        mov cx, [_h_rec + 4]
        mov si, [_h_rec + 8]
        mov di, [_h_rec + 10]
        mov es, [_h_rec + 16]
        mov ax, [_h_rec]
        mov ds, [_h_rec + 14]
        mov bx, sp
        or byte [ss:bx + 6], 1
        pop bx
        iret
.regs:
        cmp word [_h_area + 2], 0
        je .noarea
        les di, [_h_area]
        mov word [es:di], 0E00h
.noarea:
        mov ax, [_h_next]
        mov [cs:nxt], ax
        mov ax, [_h_next + 2]
        mov [cs:nxt + 2], ax
        mov ax, [_h_fl]
        mov [cs:hfl2], ax
        mov ax, [_h_ax]
        mov [cs:hax2], ax
        cmp word [_h_ext], 0    ; DOS's extended error set too
        je .noext
        les di, [_h_sda]
        mov ax, [_h_ext]
        mov byte [es:di + 3], 4
        mov [es:di + 4], ax
        mov word [es:di + 6], 0D04h
.noext: cmp word [_h_mode], 7
        jne .six
        mov cx, [_h_npush]
        jcxz .jump
        cmp cx, 9
        jne .words
        pop ax
        mov bx, sp
        or byte [ss:bx + 4], 1
        or byte [cs:hax + 1], 38h       ; (ignore, retry, fail may be answered)
        mov si, 16
.reg:   push word [_h_rec + si]
        sub si, 2
        jnc .reg
        mov bx, [_h_rec + 2]
        jmp .jump
.words: mov si, cx
        add si, si
.push:  push word [_h_push - 2 + si]
        sub si, 2
        loop .push
        jmp .jump
.six:   cmp word [_h_mode], 6
        jne .five
        cmp word [_g_hit], 1
        je .jump
.five:  cmp word [_h_mode], 5
        jne .mode
        mov ax, [_h_rec]
        mov [cs:hax2], ax
        mov bx, sp
        mov ax, [ss:bx + 6]
        mov [cs:hfl2], ax
.mode:  cmp word [_h_mode], 3
        jae .iret
.jump:  cmp word [_h_mode], 1
        mov cx, [_h_rec + 4]
        mov si, [_h_rec + 8]
        mov di, [_h_rec + 10]
        mov es, [_h_rec + 16]
        mov ds, [_h_rec + 14]
        jne .next
        mov ax, [cs:hax2]
        push word [cs:hfl2]
        popf
        retf
.iret:  mov cx, [_h_rec + 4]
        mov si, [_h_rec + 8]
        mov di, [_h_rec + 10]
        mov es, [_h_rec + 16]
        cmp word [_h_mode], 4
        mov ds, [_h_rec + 14]
        jne .same
        mov cx, 0C222h
        mov dx, 0D333h
        mov si, 0E444h
        mov di, 0F555h
.same:  pop bx
        jne .same2
        mov bx, 0B111h
.same2:
        push bp
        mov bp, sp
        mov ax, [cs:hfl2]
        mov [bp + 6], ax
        pop bp
        mov ax, [cs:hax2]
        iret
.next:  push word [cs:hfl]
        mov ax, [cs:hax]
        popf
        jmp far [cs:nxt]
.leave: mov ax, [_h_rec]
        mov word [cs:sfl], 0
        jmp back

vecw    dw 0
sss     dw 0
ssp     dw 0
sfl     dw 0
hfl     dw 0
hax     dw 0
hfl2    dw 0
hax2    dw 0
nxt     dd 0

        segment _DATA class=DATA public
        group DGROUP _DATA
