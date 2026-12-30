; rdra.asm - NETRDR.EXE: the interrupts the resident part has taken. Each
; saves the caller's registers on the caller's stack (struct regs, rdr.h) and
; goes on with a stack of its own; a C function does the work and says
; whether the call was for it (AX not 0), else the old handler gets it.
        cpu 8086
        segment _TEXT class=CODE align=1 use16
        extern serve_2f_, serve_21_, serve_17_, tick_
        extern windows_does_
        global call_2f12_
        segment STACK_ class=BSS align=16 use16
own:    resb 2048
top:
        segment _BSS class=BSS align=2 use16
saved:  resw 2                          ; the caller's SS:SP
saved8: resw 2
mine:   resw 1
own8:   resb 1024
top8:
        segment _DATA class=DATA align=2 use16
        global _busy
_busy:  db 0, 0
        group DGROUP _DATA _BSS STACK_

        segment _TEXT
%macro enter_own 2                      ; the C function, the old handler's address
        push es
        push ds
        push ax
        push cx
        push dx
        push bx
        push bp
        push si
        push di
        cld
        mov ax, 8005h                   ; (Windows: one virtual machine at a time)
        int 2Ah
        mov ax, DGROUP
        mov ds, ax
        cmp byte [_busy], 0             ; (one at a time: DOS itself, and what it calls)
        jne %%old
        inc byte [_busy]
        mov [saved], sp
        mov [saved+2], ss
        mov ax, sp
        mov dx, ss
        mov bx, DGROUP
        cli
        mov ss, bx
        mov sp, top
        sti
        mov es, bx
        call %1                         ; DX:AX: the registers
        cli
        mov ss, [saved+2]
        mov sp, [saved]
        sti
        dec byte [_busy]
        push ax
        mov ax, 8105h
        int 2Ah
        pop ax
        or ax, ax
        jz %%not
        pop di
        pop si
        pop bp
        pop bx
        pop dx
        pop cx
        pop ax
        pop ds
        pop es
        iret
%%old:  mov ax, 8105h
        int 2Ah
%%not:
        pop di
        pop si
        pop bp
        pop bx
        pop dx
        pop cx
        pop ax
        pop ds
        pop es
        jmp far [cs:%2]
%endmacro
new2f_: cmp ah, 11h
        je .mine
        cmp ax, 1605h                   ; Windows starts, or has ended
        je .win
        cmp ax, 1606h
        je .win
.next:  jmp far [cs:chain2f]
.win:   push es
        push ds
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        cld
        and ax, 2                       ; 0, 2
        mov dx, DGROUP
        mov ds, dx
        mov es, dx
        call windows_does_
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        pop ds
        pop es
        jmp short .next
.mine:  enter_own serve_2f_, chain2f
new21_: cmp ah, 5Fh
        je .mine
%ifdef FULL
        cmp ah, 5Eh
        je .mine
%endif
        jmp far [cs:chain21]
.mine:  enter_own serve_21_, chain21
%ifdef FULL
%define PORTS 9
%else
%define PORTS 3
%endif
new17_: cmp dx, PORTS
        jb .mine
        jmp far [cs:chain17]
.mine:  enter_own serve_17_, chain17
; the timer: the old one first, then what is due, when nobody is in here or in DOS
new08_: pushf
        call far [cs:chain08]
        push ds
        push ax
        mov ax, DGROUP
        mov ds, ax
        cmp byte [_busy], 0
        jne .no
        inc byte [_busy]
        push es
        push cx
        push dx
        push bx
        push bp
        push si
        push di
        cld
        mov [saved8], sp
        mov [saved8+2], ss
        mov ss, ax
        mov sp, top8
        sti
        mov es, ax
        call tick_
        cli
        mov ss, [saved8+2]
        mov sp, [saved8]
        dec byte [_busy]
        pop di
        pop si
        pop bp
        pop bx
        pop dx
        pop cx
        pop es
.no:    pop ax
        pop ds
        iret
chain2f: dd 0
chain21: dd 0
chain17: dd 0
chain08: dd 0

; u32 call_2f12(int function, void far *sft): DOS's own functions (INT 2Fh AH=12h) with
; ES:DI, on the caller's stack: they count on DOS's own being there
; AX, CX:BX (Watcom's registers: AX, then CX:BX for the far address); DX:AX what comes back
call_2f12_:
        push bp
        push di
        push si
        push es
        push ds
        mov es, cx
        mov di, bx
        mov ah, 12h
        mov [mine], sp
        cli
        mov ss, [saved+2]
        mov sp, [saved]
        sti
        int 2Fh
        mov bx, DGROUP
        mov ds, bx
        cli
        mov ss, bx
        mov sp, [mine]
        sti
        pop ds
        pop es
        pop si
        pop di
        pop bp
        cld
        ret

        global hook_, unhook_
%macro take 3                           ; INT, the old one's place, the new one
        mov ax, 3500h + %1
        int 21h
        mov [cs:%2], bx
        mov [cs:%2+2], es
        mov dx, %3
        mov ax, 2500h + %1
        int 21h
%endmacro
; void hook(void)
hook_:  push ds
        push es
        push bx
        push dx
        push cs
        pop ds
        take 2Fh, chain2f, new2f_
        take 21h, chain21, new21_
        take 17h, chain17, new17_
        take 08h, chain08, new08_
        pop dx
        pop bx
        pop es
        pop ds
        ret
%macro ours 2                           ; is it still ours?
        mov ax, 3500h + %1
        int 21h
        cmp bx, %2
        jne .other
        mov ax, es
        cmp ax, cx
        jne .other
%endmacro
%macro back 2
        lds dx, [cs:%2]
        mov ax, 2500h + %1
        int 21h
%endmacro
; int unhook(void): 0 when somebody else has one of them now, and nothing is changed
unhook_: push ds
        push es
        push bx
        push cx
        push dx
        mov cx, cs
        ours 2Fh, new2f_
        ours 21h, new21_
        ours 17h, new17_
        ours 08h, new08_
        back 2Fh, chain2f
        back 21h, chain21
        back 17h, chain17
        back 08h, chain08
        mov ax, 1
        jmp short .out
.other: xor ax, ax
.out:   pop dx
        pop cx
        pop bx
        pop es
        pop ds
        ret

%ifdef FULL
; a datagram has come: NetBIOS calls this at interrupt time, ES:BX the command block
        global mail_post_
        extern mail_arrived_
        segment _BSS
saved5: resw 2
own5:   resb 512
top5:
        segment _TEXT
mail_post_:
        push ds
        push ax
        push cx
        push dx
        push bx
        push bp
        push si
        push di
        push es
        cld
        mov ax, DGROUP
        mov ds, ax
        mov [saved5], sp
        mov [saved5+2], ss
        mov ss, ax
        mov sp, top5
        mov es, ax
        mov ax, bx
        call mail_arrived_
        cli
        mov ss, [saved5+2]
        mov sp, [saved5]
        pop es
        pop di
        pop si
        pop bp
        pop bx
        pop dx
        pop cx
        pop ax
        pop ds
        iret
%endif
