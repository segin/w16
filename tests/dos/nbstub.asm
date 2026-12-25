; nbstub.asm - NBSTUB.COM: a resident program that plays a NetBIOS (INT 5Ch,
; INT 2Ah) and a Virtual DMA Services provider (INT 4Bh) in real mode, for
; DX12 (tests/dos/dx12.asm): it notes what arrives, answers every command
; with success and fills the buffers it is given with 'W', so the probe sees
; what a DOS extender translates. There is no network behind it.
;
; Cancel (35h) ends a pending command with return code 0Bh, its post routine
; called before the cancel returns; run once more, NBSTUB only says how many
; are pending.
;
; Commands with bit 7 (no wait) stay pending and complete two timer ticks
; later, the post routine called as a NetBIOS does (AL = the return code,
; ES:BX = the NCB, interrupts off, ends with IRET).
;
; "sh" below is at offset 110h of the segment vector 61h points to (INT 5Ch's
; is WSWAP's by the time DOSX runs); dx12.asm has the same offsets (SH_*).

        bits 16
        cpu 286
        org 100h

start:  jmp near install
        times 110h - ($ - start + 100h) db 0
sh:
s_n5c   dw 0                    ; 00 INT 5Ch calls (7Fh not counted)
s_ax    dw 0                    ; 02 the last one's AX
s_es    dw 0                    ; 04 and ES:BX
s_bx    dw 0                    ; 06
s_ncb   times 64 db 0           ; 08 its NCB as it came
s_b1    times 8 db 0            ; 48 the first bytes of its buffer
s_b2    times 8 db 0            ; 50 and of its second one (17h, 72h)
s_pm1   dw 0                    ; 58 the probe's selectors: a buffer with
s_pm2   dw 0                    ; 5A one of them came untranslated
s_len   dw 0FFFFh               ; 5C the length to give back, FFFFh: as it is
s_ret   dw 0                    ; 5E the return code to give
s_n2a   dw 0                    ; 60 INT 2Ah calls, the last one's AX, ES, BX
s_2ax   dw 0                    ; 62
s_2es   dw 0                    ; 64
s_2bx   dw 0                    ; 66
s_n4b   dw 0                    ; 68 INT 4Bh calls, the last one's AX, BX, CX,
s_4b    times 7 dw 0            ; 6A DX, SI, DI, ES
s_dds   times 16 db 0           ; 78 16 bytes at its ES:DI
s_posts dw 0                    ; 88 post routines called
s_hold  dw 0                    ; 8A not 0: nothing completes
s_pend  times 8 dd 0            ; 8C the pending NCBs
s_left  times 8 dw 0            ; AC their ticks
s_imm   dw 0                    ; BC not 0: what no-wait commands fail with at once
s_n07   dw 0                    ; BE INT 2Fh 1607h BX=0014h calls, the last
s_07    times 6 dw 0            ; C0 one's CX, DX, DS, SI, ES, DI
s_t1    times 16 db 0           ; CC 16 bytes at its DS:SI
s_t2    times 16 db 0           ; DC and at its ES:DI

old08   dd 0
old2a   dd 0
old2f   dd 0

int5c:  sti
        push ax
        mov al, [es:bx]
        and al, 7Fh
        cmp al, 7Fh
        pop ax
        jne .go
        mov al, 3
        mov [es:bx+1], al
        mov [es:bx+31h], al
        iret
.go:    push bp
        push ds
        push cx
        push dx
        push si
        push di
        push cs
        pop ds
        cld
        inc word [s_n5c]
        mov [s_ax], ax
        mov [s_es], es
        mov [s_bx], bx
        push es
        push ds
        mov si, bx
        mov di, s_ncb
        mov ax, es
        mov ds, ax
        push cs
        pop es
        mov cx, 32
        rep movsw
        pop ds
        pop es
        call see
        test byte [es:bx], 80h
        jnz .wait
        call finish
        cmp byte [es:bx], 35h
        jne .nc
        call cancel
.nc:
        mov al, [s_ret]
        jmp .r
.wait:  mov ax, [s_imm]
        or ax, ax
        jz .w1
        mov [es:bx+1], al
        mov [es:bx+31h], al
        jmp .r
.w1:    mov byte [es:bx+1], 0FFh
        mov byte [es:bx+31h], 0FFh
        xor si, si
.f:     cmp word [s_pend+si+2], 0
        je .fr
        add si, 4
        cmp si, 32
        jb .f
        mov al, 9               ; no room
        mov [es:bx+1], al
        mov [es:bx+31h], al
        jmp .r
.fr:    cli
        mov [s_pend+si], bx
        mov [s_pend+si+2], es
        shr si, 1
        mov word [s_left+si], 2
        mov al, 0
.r:     pop di
        pop si
        pop dx
        pop cx
        pop ds
        pop bp
        iret                    ; (AH as it came)

; cancel: the pending NCB that ES:BX's buffer is, if there is one
cancel: push es
        push bx
        les bx, [es:bx+4]
        mov ax, es
        xor si, si
.f:     cmp [s_pend+si+2], ax
        jne .n
        cmp [s_pend+si], bx
        je .is
.n:     add si, 4
        cmp si, 32
        jb .f
        jmp .r
.is:    or ax, ax
        jz .r
        mov word [s_pend+si+2], 0
        mov al, 0Bh
        mov [es:bx+1], al
        mov [es:bx+31h], al
        cmp word [es:bx+2Eh], 0
        je .r
        inc word [s_posts]
        mov ah, 0
        pushf
        cli
        call far [es:bx+2Ch]
        push cs
        pop ds
        cld
.r:     pop bx
        pop es
        ret

; see: the first bytes of the NCB's buffers (ES:BX), if they are real ones
see:    push es
        push cs
        pop es
        mov di, s_b1
        mov cx, 8
        xor ax, ax
        rep stosw
        pop es
        push es
        mov cx, 4
        mov di, s_b1
        lds si, [es:bx+4]
        call .cp
        mov ax, [s_ncb]
        and al, 7Fh
        cmp al, 17h
        je .two
        cmp al, 72h
        jne .d
.two:   mov cx, 4
        mov di, s_b2
        lds si, [es:bx+0Ch]
        call .cp
.d:     pop es
        push cs
        pop ds
        ret
.cp:    push es
        push cs
        pop es
        mov ax, ds
        call real
        jnc .y
        mov ax, 3F3Fh           ; '????'
        rep stosw
        jmp .z
.y:     rep movsw
.z:     pop es
        push cs
        pop ds
        ret

; real: CF if AX is not a segment to use
real:   or ax, ax
        jz .n
        cmp ax, [cs:s_pm1]
        je .n
        cmp ax, [cs:s_pm2]
        je .n
        clc
        ret
.n:     stc
        ret

; finish: ES:BX done: the buffers filled, the length and codes set
finish: push es
        push bx
        mov al, [es:bx]
        and al, 7Fh
        push ax
        mov cx, [es:bx+8]
        push es
        les di, [es:bx+4]
        call .fill
        pop es
        pop ax
        cmp al, 17h
        je .two
        cmp al, 72h
        jne .one
.two:   mov cx, [es:bx+0Ah]
        les di, [es:bx+0Ch]
        call .fill
.one:   pop bx
        pop es
        mov ax, [s_len]
        cmp ax, 0FFFFh
        je .nl
        mov [es:bx+8], ax
.nl:    mov byte [es:bx+2], 5Ah ; a session number
        mov al, [s_ret]
        mov [es:bx+1], al
        mov [es:bx+31h], al
        ret
.fill:  mov ax, es
        call real
        jc .n
        mov al, 'W'
        cld
        rep stosb
.n:     ret

int08:  pushf
        call far [cs:old08]
        push ds
        push es
        pusha
        push cs
        pop ds
        cmp word [s_hold], 0
        jne .d
        xor si, si
.l:     cmp word [s_pend+si+2], 0
        je .n
        mov di, si
        shr di, 1
        dec word [s_left+di]
        jnz .n
        les bx, [s_pend+si]
        mov word [s_pend+si+2], 0
        push si
        call finish
        pop si
        cmp word [es:bx+2Eh], 0
        je .n
        inc word [s_posts]
        push si
        push ds
        mov al, [s_ret]
        mov ah, 0
        pushf
        cli
        call far [es:bx+2Ch]
        pop ds
        pop si
.n:     add si, 4
        cmp si, 32
        jb .l
.d:     popa
        pop es
        pop ds
        iret

int2a:  cmp ah, 1
        je .m
        cmp ah, 4
        je .m
        jmp far [cs:old2a]
.m:     inc word [cs:s_n2a]
        mov [cs:s_2ax], ax
        mov [cs:s_2es], es
        mov [cs:s_2bx], bx
        pushf
        push cs
        call int5c
        or al, al
        mov ah, 0
        jz .k
        mov ah, 1
.k:     iret

int2f:  cmp ax, 1607h
        jne .c
        cmp bx, 14h
        je .m
.c:     jmp far [cs:old2f]
.m:     push cx
        push si
        push di
        push ds
        push es
        inc word [cs:s_n07]
        mov [cs:s_07], cx
        mov [cs:s_07+2], dx
        mov [cs:s_07+4], ds
        mov [cs:s_07+6], si
        mov [cs:s_07+8], es
        mov [cs:s_07+10], di
        cld
        push es
        push di
        push cs
        pop es
        mov di, s_t1
        mov cx, 8
        rep movsw
        pop si
        pop ds
        mov di, s_t2
        mov cx, 8
        rep movsw
        pop es
        pop ds
        pop di
        pop si
        pop cx
        jmp .c

int4b:  cmp ah, 81h
        je .m
        iret
.m:     push ds
        push cs
        pop ds
        inc word [s_n4b]
        mov [s_4b], ax
        mov [s_4b+2], bx
        mov [s_4b+4], cx
        mov [s_4b+6], dx
        mov [s_4b+8], si
        mov [s_4b+10], di
        mov [s_4b+12], es
        push es
        push ds
        push si
        push di
        push cx
        push es
        pop ds
        mov si, di
        push cs
        pop es
        mov di, s_dds
        mov cx, 8
        cld
        rep movsw
        pop cx
        pop di
        pop si
        pop ds
        pop es
        pop ds
        push bp
        mov bp, sp
        or byte [bp+6], 1       ; not supported
        pop bp
        mov al, 0Fh
        iret
resident_end:

install:
        push cs
        pop ds
        xor ax, ax
        mov es, ax
        cmp word [es:5Ch*4], int5c      ; here already?
        jne .new
        mov es, [es:5Ch*4+2]
        mov cx, 8
        mov di, s_pend + 2
        xor dl, dl
.p:     cmp word [es:di], 0
        je .p0
        inc dx
.p0:    add di, 4
        loop .p
        add dl, '0'
        mov [msg_n], dl
        mov dx, msg
        mov ah, 9
        int 21h
        mov ax, 4C00h
        int 21h
.new:   xor ax, ax
        cli
        mov ax, [es:8*4]
        mov [old08], ax
        mov ax, [es:8*4+2]
        mov [old08+2], ax
        mov ax, [es:2Ah*4]
        mov [old2a], ax
        mov ax, [es:2Ah*4+2]
        mov [old2a+2], ax
        mov ax, [es:2Fh*4]
        mov [old2f], ax
        mov ax, [es:2Fh*4+2]
        mov [old2f+2], ax
        mov word [es:2Fh*4], int2f
        mov [es:2Fh*4+2], cs
        mov word [es:8*4], int08
        mov [es:8*4+2], cs
        mov word [es:2Ah*4], int2a
        mov [es:2Ah*4+2], cs
        mov word [es:5Ch*4], int5c
        mov [es:5Ch*4+2], cs
        mov word [es:61h*4], sh
        mov [es:61h*4+2], cs
        mov word [es:4Bh*4], int4b
        mov [es:4Bh*4+2], cs
        or byte [es:47Bh], 20h  ; the BIOS's "VDS is here"
        sti
        mov dx, resident_end
        int 27h

msg     db 'NBSTUB: '
msg_n   db '0 pending', 13, 10, '$'
