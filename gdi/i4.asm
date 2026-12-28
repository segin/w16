; i4.asm - the 32-bit arithmetic helpers OpenWatcom calls in 16-bit code (GDI is
; linked without the C library), 286 code.
;
; Their register interface (OpenWatcom C library): multiply DX:AX by CX:BX giving
; DX:AX; divide DX:AX by CX:BX giving the quotient in DX:AX and the remainder in
; CX:BX. Every other register is kept.

        bits 16
        cpu 286

segment I4_TEXT public align=16 class=CODE use16

; @brief 32-bit multiply, the low 32 bits (the same signed and unsigned).
; @param DX:AX, CX:BX the factors
; @return DX:AX the product
global __U4M, __I4M
__U4M:
__I4M:
        push si
        push cx
        mov si, ax                      ; SI = a's low word
        mov ax, dx
        mul bx                          ; a high * b low
        xchg ax, cx
        mul si                          ; b high * a low
        add cx, ax
        mov ax, si
        mul bx                          ; a low * b low
        add dx, cx
        pop cx
        pop si
        retf

; @brief Unsigned 32-bit divide.
;
; By a 16-bit divisor: two DIVs, the high word first. By a larger one: the
; quotient has 16 bits at most, so the dividend's high word starts as the
; remainder, and 16 steps of shift and subtract do the rest (it has 31 bits at
; most before the last shift, which so loses none).
; @param DX:AX the dividend, CX:BX the divisor; 0: the processor's divide fault
; @return DX:AX the quotient, CX:BX the remainder
global __U4D
__U4D:
        jcxz .short
        push si
        push di
        push bp
        xor si, si                      ; SI:DI: the remainder
        mov di, dx
        mov bp, 16
.step:  shl ax, 1                       ; the next bit into the remainder; the
        rcl di, 1                       ; quotient's lands in AX bit 0
        rcl si, 1
        cmp si, cx
        jb .next
        ja .sub
        cmp di, bx
        jb .next
.sub:   sub di, bx
        sbb si, cx
        inc ax
.next:  dec bp
        jnz .step
        xor dx, dx
        mov cx, si
        mov bx, di
        pop bp
        pop di
        pop si
        retf
.short: push ax
        mov ax, dx
        xor dx, dx
        div bx                          ; the high word
        mov cx, ax
        pop ax
        div bx                          ; its remainder and the low word
        mov bx, dx
        mov dx, cx
        xor cx, cx
        retf

; @brief Negates a 32-bit number. @param 1 its high word, 2 its low word
%macro NEG32 2
        neg %1
        neg %2
        sbb %1, 0
%endmacro

; @brief Signed 32-bit divide, through __U4D.
; @param DX:AX the dividend, CX:BX the divisor
; @return DX:AX the quotient, negative if the signs differ, CX:BX the remainder,
;         with the dividend's sign
global __I4D
__I4D:
        push si
        xor si, si                      ; bit 0: the quotient is negative, bit 1:
        test dx, dx                     ; the remainder
        jns .divisor
        NEG32 dx, ax
        mov si, 3
.divisor:
        test cx, cx
        jns .divide
        NEG32 cx, bx
        xor si, 1
.divide:
        push cs
        call __U4D
        test si, 1
        jz .rest
        NEG32 dx, ax
.rest:  test si, 2
        jz .done
        NEG32 cx, bx
.done:  pop si
        retf
