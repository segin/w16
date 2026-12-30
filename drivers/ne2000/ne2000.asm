; ne2000.asm - NE2000.DOS: the device MS2000$, the card's interrupt, and the entries of a card's
; driver of NDIS 2.0.1 (ARCHITECTURE.md 15.33). An .EXE that begins with a driver's header, as PROTMAN.DOS.
        cpu 286
        segment _TEXT class=CODE align=16 use16
        extern init_, system_, general_, transmit_, transfer_, indications_, work_, finish_, isr_ours_
        extern _edata, _end
        global number_, call_far_, disable_, restore_, say_, in_words_, out_words_
        global d_system_, d_request_, d_transmit_, d_transfer_, d_release_, d_on_, d_off_, irq_
        segment _BSS class=BSS align=2 use16
        segment _DATA class=DATA align=2 use16
        global _slave
saved:  dw 0, 0                         ; (not in _BSS: that is cleared on this stack)
own:    times 1024 db 0
top:
_slave: db 0, 0                         ; the card is at the second interrupt controller
        group DGROUP _DATA _BSS
        segment _TEXT

..start:
header: dd -1
        dw 0C000h
        dw strategy, routine
name:   db 'MS2000$ '
asked:  dd 0
strategy:
        mov [cs:asked], bx
        mov [cs:asked+2], es
        retf
routine:
        pusha
        push ds
        push es
        mov ax, DGROUP
        mov ds, ax
        cld
        les bx, [cs:asked]
        mov al, [es:bx+2]
        or al, al
        jz .init
        mov ax, 8103h
.end:   les bx, [cs:asked]
        mov [es:bx+3], ax
        pop es
        pop ds
        popa
        retf
.init:  mov [saved], sp
        mov [saved+2], ss
        push es
        mov ax, ds
        cli
        mov ss, ax
        mov sp, top
        sti
        mov es, ax
        mov di, _edata wrt DGROUP
        mov cx, _end wrt DGROUP
        sub cx, di
        xor ax, ax
        rep stosb
        les bx, [cs:asked]
        mov ax, bx
        mov dx, es
        call init_                      ; 0: it does not stay
        cli
        mov ss, [saved+2]
        mov sp, [saved]
        sti
        les bx, [cs:asked]
        or ax, ax
        jz .fail
        mov cx, ds                      ; (an offset in the driver's first segment: loaders look at that alone)
        mov dx, cs
        sub cx, dx
        shl cx, 4
        add cx, _end wrt DGROUP
        mov [es:bx+14], cx
        mov [es:bx+16], cs
        mov ax, 100h
        jmp .end
.fail:  mov byte [es:bx+13], 0
        mov word [es:bx+14], 0
        mov [es:bx+16], cs
        push cs
        pop es
        mov di, name
        mov cx, 4
        mov ax, '  '
        rep stosw
        mov ax, 810Ch
        jmp .end

; the card's interrupt: it is masked at the card, the controller is told, and the frames are shown on a stack
; of our own; "that was all" is said on the one that was interrupted, with interrupts on
irq_:   pusha
        push ds
        push es
        mov ax, DGROUP
        mov ds, ax
        mov es, ax
        cld
        call isr_ours_
        push ax
        mov al, 20h
        cmp byte [_slave], 0
        je .one
        out 0A0h, al
.one:   out 20h, al
        pop ax
        or ax, ax
        jz .end
        mov [saved], sp                 ; (the card stays masked till the end: nobody comes here twice)
        mov [saved+2], ss
        mov ax, ds
        mov ss, ax
        mov sp, top
        sti
        call work_
        cli
        mov ss, [saved+2]
        mov sp, [saved]
        sti
        call finish_
        cli
.end:   pop es
        pop ds
        popa
        iret

; void in_words(u16 port, void far *to, u16 words); out_words(port, const void far *from, words)
in_words_:                              ; AX the port, CX:BX the place, DX how many
        push di
        push es
        mov es, cx
        mov di, bx
        mov cx, dx
        mov dx, ax
        cld
        rep insw
        pop es
        pop di
        ret
out_words_:
        push si
        push ds
        mov ds, cx
        mov si, bx
        mov cx, dx
        mov dx, ax
        cld
        rep outsw
        pop ds
        pop si
        ret

; u16 call_far(void far *entry, const u16 far *words, int n): a Pascal call; the words in the order they are pushed
call_far_:
        push bp
        mov bp, sp
        push si
        push di
        push es
        push ds
        push dx
        push ax
        mov si, bx
        mov ds, cx
        mov cx, [bp+4]
        cld
        lea bx, [bp-12]
        jcxz .call
.push:  lodsw
        push ax
        loop .push
.call:  call far [ss:bx]
        cld
        lea sp, [bp-8]
        pop ds
        pop es
        pop di
        pop si
        pop bp
        ret 2
number_: mov [cs:name+6], al             ; (the second card's device is MS20002$)
        mov byte [cs:name+7], '$'
        ret
disable_: pushf
        pop ax
        cli
        ret
restore_: push ax
        popf
        ret
say_:   push bx
        push si
        mov si, ax
.one:   lodsb
        or al, al
        jz .end
        push dx
        mov dl, al
        mov ah, 2
        int 21h
        pop dx
        jmp short .one
.end:   pop si
        pop bx
        ret

; ---- what the protocols call: Pascal, the last thing pushed is our data segment
%macro entry 3-4 0                      ; label, function, bytes of arguments, a number for it
%1:     push bp
        mov bp, sp
        push ds
        push es
        push bx
        push cx
        push dx
        push si
        push di
        mov ax, DGROUP
        mov ds, ax
        cld
        lea ax, [bp+6]
        mov dx, ss
        mov bx, %4
        call %2
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop es
        pop ds
        pop bp
        retf %3
%endmacro
        entry d_system_, system_, 14
        entry d_request_, general_, 14
        entry d_transmit_, transmit_, 10
        entry d_transfer_, transfer_, 12
        entry d_on_, indications_, 2, 1
        entry d_off_, indications_, 2, 0
d_release_: mov ax, 8
        retf 4
