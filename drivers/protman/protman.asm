; protman.asm - PROTMAN.DOS: the device PROTMAN$, its far entry, and the entries of the
; vectors through which several protocols share a card (NDIS 2.0.1; ARCHITECTURE.md 15.31).
; An .EXE that begins with a driver's header: CONFIG.SYS and NET.EXE load it as one.
        cpu 8086
        segment _TEXT class=CODE align=16 use16
        extern init_, request_, general_, indications_, vec_system_
        extern request_confirm_, transmit_confirm_, lookahead_, received_, chain_, status_
        global call_far_, entry_, disable_, restore_, say_
        global up_request_, up_transmit_, up_look_, up_done_, up_chain_, up_status_
        extern _edata, _end
        segment _BSS class=BSS align=2 use16
        segment _DATA class=DATA align=2 use16
saved:  dw 0, 0                         ; (not in _BSS: that is cleared on this stack)
own:    times 1024 db 0
top:
        global _forward, _entries
; for each vector: the card's data segment, TransmitChain, TransferData, ReceiveRelease
_forward: times 4 * 7 dw 0
        group DGROUP _DATA _BSS
        segment _TEXT

..start:
header: dd -1
        dw 0C000h
        dw strategy, routine
name:   db 'PROTMAN$'
asked:  dd 0
strategy:
        mov [cs:asked], bx
        mov [cs:asked+2], es
        retf

%macro in_own 0                         ; everything saved, our data, our stack unless we are on it
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        push ds
        push es
        mov ax, DGROUP
        mov ds, ax
        cld
        mov bp, sp
        mov dx, ss
        cmp dx, ax
        je %%on
        mov [saved], sp
        mov [saved+2], ss
        cli
        mov ss, ax
        mov sp, top
        sti
%%on:   push dx
        push bp
%endmacro
%macro out_own 0
        pop bp
        pop dx
        cli
        mov ss, dx
        mov sp, bp
        sti
        pop es
        pop ds
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
%endmacro

routine:
        in_own
        les bx, [cs:asked]
        mov al, [es:bx+2]
        cmp al, 0
        je .init
        cmp al, 3                       ; IOCTL, read (the length does not matter: NE2000.DOS says 129)
        jne .no
        les bx, [es:bx+14]
        mov ax, bx
        mov dx, es
        xor bx, bx
        call request_
        mov ax, 100h
        jmp short .end
.no:    mov ax, 8103h
.end:   les bx, [cs:asked]
        mov [es:bx+3], ax
        out_own
        retf
.init:  push es
        push ds
        pop es
        mov di, _edata wrt DGROUP
        mov cx, _end wrt DGROUP
        sub cx, di
        xor ax, ax
        rep stosb
        pop es
        mov ax, bx
        mov dx, es
        call init_                      ; the end in our data, 0: it does not stay
        les bx, [cs:asked]
        or ax, ax
        jz .fail
        mov cx, ds                      ; (as an offset in the driver's own segment: some loaders look at that alone)
        mov dx, cs
        sub cx, dx
        shl cx, 1
        shl cx, 1
        shl cx, 1
        shl cx, 1
        add ax, cx
        mov [es:bx+14], ax
        mov [es:bx+16], cs
        mov ax, 100h
        jmp short .end
.fail:  mov byte [es:bx+13], 0
        mov word [es:bx+14], 0
        mov [es:bx+16], cs
        push es
        push cs
        pop es
        mov di, name                    ; (nobody finds it)
        mov cx, 8
        mov al, ' '
        rep stosb
        pop es
        mov ax, 810Ch
        jmp short .end

; Pascal: a request block's far address, our data segment
entry_: in_own
        push ds
        mov ds, dx                      ; (above BP: 9 registers, the return address, the segment)
        mov ax, [ds:bp+18+4+2]
        mov dx, [ds:bp+18+4+4]
        pop ds
        mov bx, 1
        call request_
        out_own
        push bp                         ; (its status is the result, too)
        mov bp, sp
        push es
        push bx
        les bx, [bp+8]
        mov ax, [es:bx+2]
        cmp ax, 20h                     ; ("all is bound already": Microsoft's leaves the request's number)
        jne .ax
        mov ax, [es:bx]
.ax:
        pop bx
        pop es
        pop bp
        retf 6

; u16 call_far(void far *entry, const u16 far *words, int n): a Pascal call; the words in the order they are pushed
call_far_:
        push bp
        mov bp, sp
        push si
        push di
        push es
        push ds
        push dx                         ; the entry
        push ax
        mov si, bx
        mov ds, cx
        mov di, [bp+4]                  ; how many
        mov cx, di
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

disable_: pushf                         ; returns the flags
        pop ax
        cli
        ret
restore_: push ax
        popf
        ret
say_:   push bx                         ; AX: a text of ours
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

; ---- what the card's driver calls (the last thing pushed: our data segment)
%macro upcall 3                         ; label, function, bytes of arguments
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
        upcall up_request_, request_confirm_, 12
        upcall up_transmit_, transmit_confirm_, 10
        upcall up_look_, lookahead_, 16
        upcall up_done_, received_, 4
        upcall up_chain_, chain_, 16
        upcall up_status_, status_, 12

; ---- what a protocol calls, one set for each vector
%macro lower 4                          ; label, vector, function, bytes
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
        mov bx, %2
        call %3
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop es
        pop ds
        pop bp
        retf %4
%endmacro
%macro through 3                        ; label, vector, which: straight to the card, with its segment
%1:     mov ax, DGROUP
        mov es, ax
        mov bx, sp
        mov ax, [es:_forward + %2 * 14]
        mov [ss:bx+4], ax
        jmp far [es:_forward + %2 * 14 + 2 + %3 * 4]
%endmacro
%macro vector 1
        lower sys%1, %1, vec_system_, 14
        lower gen%1, %1, general_, 14
        through tx%1, %1, 0
        through move%1, %1, 1
        through release%1, %1, 2
        lower on%1, %1 + 100h, indications_, 2
        lower off%1, %1, indications_, 2
%endmacro
        vector 0
        vector 1
        vector 2
        vector 3
        segment _DATA
%macro entries 1
        dw sys%1, _TEXT, gen%1, _TEXT, tx%1, _TEXT, move%1, _TEXT, release%1, _TEXT, on%1, _TEXT, off%1, _TEXT
%endmacro
_entries:
        entries 0
        entries 1
        entries 2
        entries 3
