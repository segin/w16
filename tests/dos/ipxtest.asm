; ipxtest.asm - IPX for tests (tests/net/diag.sh, DIAG_IPX=1): resident, straight on an NE2000 at 320h, without its
; interrupt: frames are looked for at each clock tick and at each call. Novell's published interface: INT 2Fh AX=7A00h
; gives the entry; BX there: 0 open, 1 close, 2 local target, 3 send, 4 listen, 6 cancel, 8 the time, 9 own address,
; 0Ah nothing to do now. Frames are Novell's own on 802.3; the network is number 0.
        cpu 286
        org 100h
P       equ 320h                        ; (NET DIAG loads the driver for the one at 300h itself)
RX0     equ 4Ch
RXEND   equ 80h
LISTENS equ 8
%macro o 2
        mov dx, P + %1
        mov al, %2
        out dx, al
%endmacro
        jmp start

old2f:  dd 0
old08:  dd 0
mac:    times 6 db 0
next:   db RX0 + 1
busy:   db 0
any:    db 0
waits:  times LISTENS dd 0              ; blocks that listen
upto:   dw 0                            ; how far the frame is given out
left:   dw 0

new2f:  cmp ax, 7A00h
        jne .old
        mov al, 0FFh
        push cs
        pop es
        mov di, entry
        iret
.old:   jmp far [cs:old2f]

new08:  pushf
        call far [cs:old08]
        call poll
        iret

entry:  push ds
        push cs
        pop ds
        cld
        cmp bx, 3
        je .send
        cmp bx, 4
        je .listen
        call poll
        cmp bx, 2
        je .target
        cmp bx, 6
        je .cancel
        cmp bx, 8
        je .time
        cmp bx, 9
        je .own
        cmp bx, 1
        ja .ok
        je .close
        or dx, dx                       ; opened: 0 is any that is free
        jnz .ok
        inc byte [any]
        mov dh, 40h
        mov dl, [any]
        xchg dl, dh
        jmp short .ok
.close: call forget                     ; (all that listens at DX)
.ok:    mov al, 0
.end:   pop ds
        retf
.target:                                ; ES:SI 12 bytes, ES:DI the next station's
        push si
        push di
        add si, 4
        mov cx, 3
.t:     mov ax, [es:si]
        mov [es:di], ax
        add si, 2
        add di, 2
        loop .t
        pop di
        pop si
        mov cx, 1
        jmp short .ok
.time:  push es
        mov ax, 40h
        mov es, ax
        mov ax, [es:6Ch]
        pop es
        jmp short .end
.own:   mov word [es:si], 0
        mov word [es:si+2], 0
        mov ax, [mac]
        mov [es:si+4], ax
        mov ax, [mac+2]
        mov [es:si+6], ax
        mov ax, [mac+4]
        mov [es:si+8], ax
        jmp short .ok
.cancel:
        mov di, waits
        mov cx, LISTENS
.c:     cmp [di], si
        jne .cn
        mov ax, es
        cmp [di+2], ax
        jne .cn
        mov word [di], 0
        mov word [di+2], 0
        mov byte [es:si+9], 0FCh
        mov byte [es:si+8], 0
        jmp short .ok
.cn:    add di, 4
        loop .c
        mov al, 0FFh
        jmp short .end
.listen:
        mov di, waits
        mov cx, LISTENS
        pushf
        cli
.l:     mov ax, [di]
        or ax, [di+2]
        jz .put
        add di, 4
        loop .l
        popf
        mov al, 0FFh
        jmp .end
.put:   mov byte [es:si+8], 0FEh
        mov [di], si
        mov [di+2], es
        popf
        call poll
        jmp .ok
.send:  call send
        call poll
        jmp .ok

forget: mov di, waits
        mov cx, LISTENS
.one:   push es
        les bx, [di]
        mov ax, es
        or ax, bx
        jz .no
        cmp [es:bx+10], dx
        jne .no
        mov byte [es:bx+9], 0FCh
        mov byte [es:bx+8], 0
        mov word [di], 0
        mov word [di+2], 0
.no:    pop es
        add di, 4
        loop .one
        ret

; the card's memory: AX from where, CX how much (made even), ES:DI or DS:SI ours
dma:    push ax                         ; BL the command
        mov dx, P + 7
        mov al, 40h
        out dx, al
        inc cx
        and cl, 0FEh
        mov dx, P + 10
        mov al, cl
        out dx, al
        inc dx
        mov al, ch
        out dx, al
        pop ax
        mov dx, P + 8
        out dx, al
        inc dx
        mov al, ah
        out dx, al
        mov dx, P
        mov al, bl
        out dx, al
        mov dx, P + 16
        shr cx, 1
        ret
over:   push cx
        mov cx, 1000
        mov dx, P + 7
.w:     in al, dx
        test al, 40h
        loopz .w
        mov al, 40h
        out dx, al
        pop cx
        ret

; ES:SI a block: its pieces go out as one frame
send:   pusha
        push es
.busy:  pushf
        cli
        mov al, 1
        xchg al, [busy]
        popf
        or al, al
        jnz .busy
        mov byte [es:si+8], 0FFh
        push si
        mov di, frame
        mov ax, [es:si+28]              ; to the next station
        mov [di], ax
        mov ax, [es:si+30]
        mov [di+2], ax
        mov ax, [es:si+32]
        mov [di+4], ax
        mov ax, [mac]
        mov [di+6], ax
        mov ax, [mac+2]
        mov [di+8], ax
        mov ax, [mac+4]
        mov [di+10], ax
        add di, 14
        mov dx, [es:si+34]
        lea bx, [si+36]
.piece: mov cx, [es:bx+4]
        push ds
        push es
        lds si, [es:bx]
        push cs
        pop es
        rep movsb
        pop es
        pop ds
        add bx, 6
        dec dx
        jnz .piece
        pop si
        mov cx, di
        sub cx, frame + 14
        mov ah, cl
        mov al, ch
        mov [frame+12], ax              ; 802.3's length, and IPX's
        mov [frame+14+2], ax
        mov word [frame+14], 0FFFFh
        mov byte [frame+14+4], 0
        mov word [frame+14+18], 0
        mov word [frame+14+20], 0
        mov ax, [mac]
        mov [frame+14+22], ax
        mov ax, [mac+2]
        mov [frame+14+24], ax
        mov ax, [mac+4]
        mov [frame+14+26], ax
        mov ax, [es:si+10]
        mov [frame+14+28], ax
        add cx, 14
        cmp cx, 60
        jae .long
        mov cx, 60
.long:  push si
        push cx
        mov si, frame
        mov ax, 4000h
        mov bl, 12h
        call dma
        rep outsw
        call over
        pop cx
        o 4, 40h
        o 5, cl
        o 6, ch
        o 0, 26h
        mov cx, 0FFFFh
        mov dx, P
.out:   in al, dx
        test al, 4
        loopnz .out
        pop si
        mov byte [busy], 0
        call done
        pop es
        popa
        ret

; ES:SI a block is done; its routine is called
done:   mov byte [es:si+9], 0
        mov byte [es:si+8], 0
        mov ax, [es:si+4]
        or ax, [es:si+6]
        jz .none
        pusha
        push ds
        push es
        mov al, 0FFh
        call far [es:si+4]
        pop es
        pop ds
        popa
.none:  ret

; frames that have come go to who listens
poll:   pusha
        push ds
        push es
        push cs
        pop ds
        pushf
        cli
        mov al, 1
        xchg al, [busy]
        popf
        or al, al
        jz .more
        jmp .out
.more:  o 0, 62h
        mov dx, P + 7
        in al, dx
        mov ah, al
        o 0, 22h
        cmp ah, [next]
        jne .one
        mov byte [busy], 0
        jmp .out
.one:   push cs
        pop es
        mov ah, [next]
        mov al, 0
        push ax
        mov di, head
        mov cx, 4
        mov bl, 0Ah
        call dma
        rep insw
        call over
        pop ax
        mov cx, [head+2]
        cmp cx, 1530
        ja .skip
        mov di, head
        mov bl, 0Ah
        call dma                        ; (the card goes on at the ring's beginning by itself)
        rep insw
        call over
.skip:  mov al, [head+1]
        mov [next], al
        dec al
        cmp al, RX0
        jae .bnry
        mov al, RXEND - 1
.bnry:  mov dx, P + 3
        out dx, al
        cmp word [head+4+14], 0FFFFh
        jne .more
        mov di, waits
        mov cx, LISTENS
.find:  les si, [di]
        mov ax, es
        or ax, si
        jz .no
        mov ax, [es:si+10]
        cmp ax, [head+4+14+16]
        je .his
.no:    add di, 4
        loop .find
        jmp .more                       ; nobody
.his:   mov word [di], 0
        mov word [di+2], 0
        mov ax, [head+4+6]
        mov [es:si+28], ax
        mov ax, [head+4+8]
        mov [es:si+30], ax
        mov ax, [head+4+10]
        mov [es:si+32], ax
        mov ax, [head+4+14+2]
        xchg al, ah
        mov [left], ax
        mov word [upto], head + 4 + 14
        mov dx, [es:si+34]
        lea bx, [si+36]
.piece: mov cx, [es:bx+4]
        cmp cx, [left]
        jbe .fits
        mov cx, [left]
.fits:  sub [left], cx
        push si
        push es
        les di, [es:bx]
        mov si, [upto]
        rep movsb
        mov [upto], si
        pop es
        pop si
        add bx, 6
        dec dx
        jnz .piece
        mov byte [busy], 0
        call done
        mov al, 1                       ; (another one?)
        xchg al, [busy]
        or al, al
        jnz .out
        jmp .more
.out:   pop es
        pop ds
        popa
        ret

head:   times 1536 db 0
frame:  times 1536 db 0

start:  mov dx, P + 31
        in al, dx
        out dx, al
        mov cx, 0
        loop $
        o 0, 21h
        o 14, 49h
        o 10, 0
        o 11, 0
        o 12, 20h
        o 13, 2
        o 15, 0
        o 7, 0FFh
        o 0, 22h
        mov di, head                    ; its address, each byte twice
        mov cx, 32
        mov ax, 0
        mov bl, 0Ah
        cld
        call dma
        rep insw
        call over
        mov si, head
        mov di, mac
        mov cx, 6
.mac:   lodsw
        stosb
        loop .mac
        o 0, 21h
        o 1, RX0
        o 2, RXEND
        o 3, RX0
        o 0, 61h
        mov si, mac
        mov dx, P + 1
        mov cx, 6
.par:   lodsb
        out dx, al
        inc dx
        loop .par
        o 7, RX0 + 1
        o 0, 22h
        o 7, 0FFh
        o 13, 0
        o 12, 4                         ; what is for it, and for all
        mov ax, 352Fh
        int 21h
        mov [old2f], bx
        mov [old2f+2], es
        mov dx, new2f
        mov ax, 252Fh
        int 21h
        mov ax, 3508h
        int 21h
        mov [old08], bx
        mov [old08+2], es
        mov dx, new08
        mov ax, 2508h
        int 21h
        mov dx, start
        int 27h
