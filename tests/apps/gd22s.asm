; gd22s.asm - GD22's callbacks: plain far functions, neither exported nor through MakeProcInstance, that note the
; registers they are called with (the program's data are SS's), and a way to call a function with a DS of our choice
        cpu 286
        bits 16
segment _DATA public align=2 class=DATA use16
global _cb_n, _cb_ds, _cb_es, _cb_ax
_cb_n:  dw 0
_cb_ds: dw 0
_cb_es: dw 0
_cb_ax: dw 0
group DGROUP _DATA
segment GD22_TEXT public align=16 class=CODE use16
%macro callback 2                       ; name, bytes of arguments
global _%1
_%1:    mov [ss:_cb_ax wrt DGROUP], ax
        mov [ss:_cb_ds wrt DGROUP], ds
        mov [ss:_cb_es wrt DGROUP], es
        inc word [ss:_cb_n wrt DGROUP]
        mov ax, 1
        xor dx, dx
        retf %2
%endmacro
        callback cb4, 4
        callback cb6, 6
        callback cb8, 8
        callback cb10, 10
        callback cb14, 14
        callback cb16, 16
; WORD __cdecl __far call_with(WORD ds, FARPROC f, WORD n, const WORD FAR *words): f, Pascal, the words in the order
; they are pushed
global _call_with
_call_with:
        push bp
        mov bp, sp
        push si
        push di
        push ds
        mov cx, [bp + 12]
        lds si, [bp + 14]
        jcxz .go
.push:  lodsw
        push ax
        loop .push
.go:    mov ds, [bp + 6]
        call far [bp + 8]
        lea sp, [bp - 6]
        pop ds
        pop di
        pop si
        pop bp
        retf
