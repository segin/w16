; dwts.asm - the failures of DWT.EXE (tests/apps/dwt.c), one far procedure
; each: void __cdecl NAME(WORD sel), sel 32 bytes. What the registers are
; behind the failure (Dr. Watson's Ignore) is noted.
        bits 16
        cpu 286

segment _TEXT  public align=16 class=CODE use16
segment _DATA  public align=2  class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS use16
group DGROUP _DATA CONST CONST2 _BSS

segment _DATA
global _o_ax, _o_cx, _o_si, _o_di, _o_es, _o_sp1, _o_sp2
_o_ax   dw 0
_o_cx   dw 0
_o_si   dw 0
_o_di   dw 0
_o_es   dw 0
_o_sp1  dw 0
_o_sp2  dw 0

segment _TEXT
%macro BEGIN 1
global _%1
_%1:
        push bp
        mov bp, sp
        push si
        push di
        push es
        mov ax, [bp+6]
        mov [_o_sp1 wrt DGROUP], sp
%endmacro
after:
        cld
        mov [_o_ax wrt DGROUP], ax
        mov [_o_cx wrt DGROUP], cx
        mov [_o_si wrt DGROUP], si
        mov [_o_di wrt DGROUP], di
        mov [_o_es wrt DGROUP], es
        mov [_o_sp2 wrt DGROUP], sp
        mov sp, [_o_sp1 wrt DGROUP]
        pop es
        pop di
        pop si
        pop bp
        retf

        BEGIN null_read
        xor ax, ax
        mov es, ax
        mov ax, 1111h
        mov bx, 2222h
        mov cx, 3
        mov dx, 4444h
        mov si, 5555h
        mov di, 6666h
        mov ax, [es:10h]
        jmp after

        BEGIN null_write
        xor ax, ax
        mov es, ax
        mov ax, 1111h
        mov bx, 2222h
        mov cx, 3
        mov dx, 4444h
        mov si, 5555h
        mov di, 6666h
        mov [es:10h], ax
        jmp after

        BEGIN over_read
        mov es, ax
        mov ax, 1111h
        mov bx, 2222h
        mov cx, 3
        mov dx, 4444h
        mov si, 5555h
        mov di, 6666h
        mov ax, [es:1000h]
        jmp after

        BEGIN over_rmw
        mov es, ax
        mov ax, 1111h
        mov bx, 2222h
        mov cx, 3
        mov dx, 4444h
        mov si, 5555h
        mov di, 6666h
        inc word [es:bx+si+4]
        jmp after

        BEGIN code_write
        mov ax, 1111h
        mov bx, 2222h
        mov cx, 3
        mov dx, 4444h
        mov si, 5555h
        mov di, 6666h
        mov [cs:0], ax
        jmp after

        BEGIN bad_selector
        mov ax, 0FFFCh
        mov bx, 2222h
        mov cx, 3
        mov dx, 4444h
        mov si, 5555h
        mov di, 6666h
        mov es, ax
        jmp after

        BEGIN bad_opcode
        mov ax, 1111h
        mov bx, 2222h
        mov cx, 3
        mov dx, 4444h
        mov si, 5555h
        mov di, 6666h
        db 0FFh, 0FFh
        jmp after

        BEGIN divide
        mov si, 5555h
        mov di, 6666h
        mov bx, 2222h
        mov ax, 1111h
        xor cx, cx
        xor dx, dx
        div cx
        jmp after

        BEGIN rep_move
        xor ax, ax
        mov es, ax
        mov bx, 2222h
        mov cx, 3
        mov dx, 4444h
        mov si, 5555h
        mov di, 6666h
        cld
        rep movsw
        jmp after

        BEGIN rep_store_down
        xor ax, ax
        mov es, ax
        mov bx, 2222h
        mov cx, 3
        mov dx, 4444h
        mov si, 5555h
        mov di, 6666h
        std
        rep stosb
        cld
        jmp after

        BEGIN pop_selector
        mov ax, 0FFFCh
        mov bx, 2222h
        mov cx, 3
        mov dx, 4444h
        mov si, 5555h
        mov di, 6666h
        push ax
        pop es
        jmp after

        BEGIN push_memory
        xor ax, ax
        mov es, ax
        mov bx, 2222h
        mov cx, 3
        mov dx, 4444h
        mov si, 5555h
        mov di, 6666h
        push word [es:20h]
        pop ax
        xor ax, ax
        jmp after
