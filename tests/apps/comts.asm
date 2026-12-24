; comts.asm - COMTW's bimodal interrupt handler (tests/apps/comt.c, the
; command j): what VPICD's PM API calls it with, and what its supervisor-
; mode API does, written to port E9h (QEMU's debugging console) straight
; from the handler, which runs in ring 0. w16's own, test only.
;   WORD __cdecl __far bis_install(WORD irq, WORD port, void __far *vpicd)
;   WORD __cdecl __far bis_remove(void __far *vpicd)
; Both return VPICD's flags (bit 0: carry). SRC: the DDK's Virtual Device
; Adaptation Guide (Bimodal_Int_Struc, VPICD_Install_Handler).

        bits 16
        cpu 386

segment _DATA public align=2 class=DATA use16
group DGROUP _DATA
bis:
.irq    dw 0
.vmid   dw 0
.next   dd 0
.res    dd 0, 0, 0, 0
.flags  dd 0
.mode   dw 0
.entry  dw bih
.ctrl   dw bihctl, 0
.uapi   dw uapi, 0
.sapi   dd 0
.ucs    dw 0
.uds    dw 0
.scs    dw 0
.sds    dw 0
.count  dw 0
bisport dw 0
bisn    dw 0

segment _TEXT public align=16 class=CODE use16
global _bis_install, _bis_remove, _bis_fn
_bis_fn dw 0

_bis_install:
        push bp
        mov bp, sp
        push di
        push es
        push ds
        pop es
        mov ax, [bp+6]
        mov [bis.irq wrt DGROUP], ax
        mov ax, [bp+8]
        mov [bisport wrt DGROUP], ax
        mov [bis.uapi+2 wrt DGROUP], cs
        mov [bis.ucs wrt DGROUP], cs
        mov [bis.uds wrt DGROUP], ds
        mov di, bis wrt DGROUP
        mov ax, 1
        call far [bp+10]
        jmp done
_bis_remove:
        push bp
        mov bp, sp
        push di
        push es
        push ds
        pop es
        mov di, bis wrt DGROUP
        mov ax, 2
        call far [bp+6]
done:   pushf
        pop ax
        pop es
        pop di
        pop bp
        retf

; one character AL, a word AX in hex, to E9h
outc:   push dx
        mov dx, 0E9h
        out dx, al
        pop dx
        ret
outw_:  push cx
        push ax
        mov cx, 4
.n:     rol ax, 4
        push ax
        and al, 15
        add al, '0'
        cmp al, '9'
        jbe .d
        add al, 7
.d:     call outc
        pop ax
        loop .n
        mov al, ' '
        call outc
        pop ax
        pop cx
        ret
tag:    push ax
        mov al, 'V'
        call outc
        mov al, 'X'
        call outc
        mov al, 'U'
        call outc
        mov al, ' '
        call outc
        mov al, 'b'
        call outc
        pop ax
        call outc
        mov al, ' '
        jmp outc
nl:     mov al, 10
        jmp outc

; the registers as they came: eax ebx ecx edx esi edi, ds es ss cs, the
; flags, four dwords of the stack
outd:   push eax
        shr eax, 16
        call outw_
        pop eax
        jmp outw_
%macro REGS 0
        pushad
        pushfd
        push ds
        push es
        mov ebp, esp
        ; [ebp] es, +2 ds, +4 eflags, +8 edi esi ebp esp ebx edx ecx eax, +40 the caller's
        mov eax, [ss:ebp+36]
        call outd
        mov eax, [ss:ebp+24]
        call outd
        mov eax, [ss:ebp+32]
        call outd
        mov eax, [ss:ebp+28]
        call outd
        mov eax, [ss:ebp+12]
        call outd
        mov eax, [ss:ebp+8]
        call outd
        mov ax, [ss:ebp+2]
        call outw_
        mov ax, [ss:ebp]
        call outw_
        mov ax, ss
        call outw_
        mov ax, cs
        call outw_
        mov ax, [ss:ebp+4]
        and ax, 0E01h
        call outw_
        mov eax, [ss:ebp+40]
        call outd
        mov eax, [ss:ebp+44]
        call outd
        mov eax, [ss:ebp+48]
        call outd
        mov eax, [ss:ebp+52]
        call outd
        call nl
        pop es
        pop ds
        popfd
        popad
%endmacro

uapi:   retf

; WORD __cdecl __far bis_watch(WORD __far *w): the supervisor-mode address
; of the wrapper below, for VXA to put in another handler's structure in
; place of VPICD's API (w: its selector, its offset, the segment and
; offset of the word pair that must hold VPICD's own address)
global _bis_watch
_bis_watch:
        push bp
        mov bp, sp
        push es
        push bx
        les bx, [bp+6]
        mov ax, [bis.scs wrt DGROUP]
        mov [es:bx], ax
        mov word [es:bx+2], sapiw
        mov [es:bx+4], cs
        mov word [es:bx+6], sapi_o
        pop bx
        pop es
        pop bp
        retf

; a bimodal handler's call of its supervisor-mode API: the registers
; before, and after with the carry
sapi_o  dd 0
sapiw:  cmp ax, 0
        je .on                          ; (every interrupt's EOI: not logged)
        push ax
        mov al, 's'
        call tag
        pop ax
        REGS
        call far [cs:sapi_o]
        push ax
        mov al, 'r'
        call tag
        pop ax
        REGS
        retf
.on:    jmp far [cs:sapi_o]

bihctl: push ax
        mov al, 'c'
        call tag
        pop ax
        REGS
        clc
        retf

; function 6's procedure, in user mode
bihcb:  push ax
        mov al, 'u'
        call tag
        pop ax
        push bp
        mov bp, sp
        call outw_                      ; ax, bx, cx, dx, si, di, ds, es, cs, the flags' IF, the return
        mov ax, bx
        call outw_
        mov ax, cx
        call outw_
        mov ax, dx
        call outw_
        mov ax, si
        call outw_
        mov ax, di
        call outw_
        mov ax, ds
        call outw_
        mov ax, es
        call outw_
        mov ax, cs
        call outw_
        pushf
        pop ax
        and ax, 200h
        call outw_
        mov ax, [bp+2]
        call outw_
        mov ax, [bp+4]
        call outw_
        call nl
        pop bp
        retf

; the interrupt: the registers logged the first six times; the cause read,
; the bytes taken; then EOI through the API of the mode it runs in
bih:    push ds
        push es
        pop ds
        inc word [di + bisn - bis]
        cmp word [di + bisn - bis], 6
        pop ds
        ja .quiet
        push ax
        mov al, 'h'
        call tag
        pop ax
        REGS
.quiet:
        pushad
.more:  mov dx, [es:di + bisport - bis]
        add dx, 2
        in al, dx
        test al, 1
        jnz .none
        add dx, 3
        in al, dx
        test al, 1
        jz .more
        sub dx, 5
        in al, dx
        jmp .more
.none:
        cmp word [es:di + bisn - bis], 2
        jne .eoi
        ; the API's functions once, in the order of fns: AX in, carry in;
        ; AX and carry out
        mov si, .fns
.fn:    mov cx, [cs:si]
        add si, 2
        cmp cx, -1
        je .cbs
        mov al, 'a'
        call tag
        mov ax, cx
        call outw_
        pushad
        push es
        mov bx, [es:di+1Ch]
        mov ax, cx
        shr ah, 1                       ; the carry in: bit 8
        mov ah, 0
        call far [es:di+bx+24h]
        pushf
        call outw_
        pop ax
        and ax, 1
        call outw_
        pop es
        popad
        call nl
        jmp .fn
.fns:   dw 3, 103h, 4, 104h, 5, 105h, 1, 3, 103h, 2, 3, 103h, -1
        jmp .eoi
.cbs:
        ; function 6 twice: BX the VM, CX:DX a user-mode procedure
        cmp word [es:di + bisn - bis], 2
        jne .eoi
        call .cb
        call .cb
        jmp .eoi
.cb:    push es
        push di
        mov cx, [es:di+2Ch]
        mov dx, bihcb
        mov bx, [es:di+1Ch]
        mov bx, [es:di+2]
        mov ax, 6
        call far [es:di+28h]
        pop di
        pop es
        mov al, 'q'
        call tag
        jmp nl
.eoi:   mov bx, [es:di+1Ch]
        xor ax, ax
        call far [es:di+bx+24h]
        popad
        clc
        retf
