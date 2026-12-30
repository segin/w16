; nbfa.asm - NETBEUI.EXE: how NetBIOS (INT 5Ch), the timer, PROTMAN and the
; card's driver (NDIS 2.0.1, Pascal calls) get into the C part. All real work is done by
; one at a time (work(), nbf.c), on a stack of its own: whoever comes while it is
; at work leaves a note, and it goes round once more.
        cpu 8086
        segment _TEXT class=CODE align=2 use16
        extern _bound, _timer_1c
        extern work_, come_in_, chain_in_, sent_, asked_, bind_, submit_
        global call_far_, hook_, disable_, enable_
        global new5c_, up_system_, up_confirm_, up_sent_, up_look_, up_done_, up_chain_, up_status_, go_
        segment _BSS class=BSS align=2 use16
saved:  resw 2
own:    resb 1536
top:
        segment _DATA class=DATA align=2 use16
        global _posts, _nposts, _again, _tick_due
_again: db 0, 0                         ; there is more to do
busy:   db 0
posting: db 0
_tick_due: db 0, 0
_nposts: dw 0
_posts: times 32 dd 0                   ; command blocks whose routines are to be called
        group DGROUP _DATA _BSS
        segment _TEXT

old5c:  dd 0
old08:  dd 0
old2f:  dd 0

disable_: cli
        ret
enable_: sti
        ret

; void go(void): work is done, if nobody is at it; then the routines of the commands that are
; done are called. DS: ours. Changes AX only
go_:    pushf
        cli
        mov byte [_again], 1
        cmp byte [busy], 0
        jne .out
        mov byte [busy], 1
        push es
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        mov [saved], sp
        mov [saved+2], ss
        mov ax, ds
        mov ss, ax
        mov sp, top
        mov es, ax
        cld
.round: mov byte [_again], 0
        sti
        call work_
        cli
        cmp byte [_again], 0
        jne .round
        mov ss, [saved+2]
        mov sp, [saved]
        mov byte [busy], 0
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop es
        cmp byte [posting], 0
        jne .out
        mov byte [posting], 1
.post:  cmp word [_nposts], 0           ; first in, first out
        je .none
        push es
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        push ds
        les bx, [_posts]
        dec word [_nposts]
        push es
        push ds
        pop es
        mov si, _posts + 4
        mov di, _posts
        mov cx, 62
        cld
        rep movsw
        pop es
        mov al, [es:bx+1]
        mov ah, 0
        pushf                           ; (it ends with IRET)
        call far [es:bx+44]
        cli
        pop ds
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop es
        jmp short .post
.none:  mov byte [posting], 0
        cmp byte [_again], 0            ; (one of them has asked for something)
        je .out
        cmp byte [busy], 0
        jne .out
        popf
        jmp go_
.out:   popf
        ret

; INT 5Ch: ES:BX a command block
new5c_: push ds
        push bp
        push cx
        push dx
        push si
        push di
        mov ax, DGROUP
        mov ds, ax
        push es
        push bx
        cld
        mov al, [busy]
        mov ah, 0
        mov dx, es                      ; (submit's: DX:AX the block, BX is somebody at work)
        xchg ax, bx
        call submit_far
        pop bx
        pop es
        cmp al, 0FFh                    ; not for one of our adapters
        je .old
        call go_
        test byte [es:bx], 80h
        jnz .now
        sti
.wait:  cmp byte [es:bx+49], 0FFh       ; it is waited for
        je .wait
        mov al, [es:bx+1]
        jmp short .end
.now:   mov al, 0
        cmp byte [es:bx+49], 0FFh
        je .end
        mov al, [es:bx+1]
.end:   mov ah, 0
        pop di
        pop si
        pop dx
        pop cx
        pop bp
        pop ds
        iret
.old:   pop di
        pop si
        pop dx
        pop cx
        pop bp
        pop ds
        push ax
        mov ax, [cs:old5c]
        or ax, [cs:old5c+2]
        pop ax
        jnz .far
        mov byte [es:bx+1], 23h
        mov byte [es:bx+49], 23h
        mov al, 23h
        iret
.far:   jmp far [cs:old5c]
; the C function has to run with SS our data: on the work stack when free, else a refusal by itself
submit_far:                             ; DX:AX the block, BX busy
        jmp submit_

new08:  pushf
        call far [cs:old08]
        push ds
        push ax
        mov ax, DGROUP
        mov ds, ax
        inc byte [_tick_due]
        call go_
        pop ax
        pop ds
        iret

new2f:  cmp ax, 0F001h
        jne .no
        cmp bx, 5731h                   ; NETBEUI.EXE itself asks: loaded, even if not bound
        jne .there
        mov bx, 3136h
.there: push ds
        push ax
        mov ax, DGROUP
        mov ds, ax
        cmp byte [_bound wrt DGROUP], 0
        pop ax
        pop ds
        je .not
        mov al, 0
.not:   iret
.no:    jmp far [cs:old2f]

; ---- what the card's driver and PROTMAN call: the last thing pushed is our data segment
%macro upcall 3                         ; label, C function, bytes of arguments; the function gets BP
%1:     push bp
        mov bp, sp
        push ds
        push es
        push bx
        push cx
        push dx
        push si
        push di
        mov ds, [bp+6]
        push ds
        pop es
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
        upcall up_system_, bind_, 14
        upcall up_confirm_, asked_, 12
        upcall up_sent_, sent_, 10
        upcall up_look_, come_in_, 16
        upcall up_chain_, chain_in_, 16
up_status_: xor ax, ax                  ; (nothing is done with these)
        retf 12
up_done_: push bp                       ; what has come may be looked at now
        mov bp, sp
        push ds
        mov ds, [bp+6]
        call go_
        pop ds
        pop bp
        xor ax, ax
        retf 4

; u16 call_far(void far *entry in our data, const u16 *words, int n): a Pascal call. AX, DX, BX
call_far_:
        push bp
        mov bp, sp
        push si
        push di
        push es
        push cx
        push ds
        mov di, ax
        mov si, dx
        mov cx, bx
        jcxz .call
.push:  lodsw
        push ax
        loop .push
.call:  call far [di]
        cld
        lea sp, [bp-10]
        pop ds
        pop cx
        pop es
        pop di
        pop si
        pop bp
        ret

%macro take 3
        mov ax, 3500h + %1
        int 21h
        mov [cs:%2], bx
        mov [cs:%2+2], es
        mov dx, %3
        mov ax, 2500h + %1
        int 21h
%endmacro
hook_:  push ds
        push es
        push bx
        push dx
        push cs
        pop ds
        take 2Fh, old2f, new2f
        take 5Ch, old5c, new5c_
        mov ax, DGROUP
        mov es, ax
        cmp byte [es:_timer_1c wrt DGROUP], 0
        jne .user
        take 08h, old08, new08
        jmp short .hooked
.user:  take 1Ch, old08, new08          ; TIMER_1C=1: the one meant for programs
.hooked:
        pop dx
        pop bx
        pop es
        pop ds
        ret
