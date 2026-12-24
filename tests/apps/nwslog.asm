; nwslog.asm - WFWSETLG.DLL: stands between a network setup DLL and WfW's
; WFWSETUP.DLL (tests/apps/nwslog.c): each function a DLL may import by its
; ordinal, recorded and made with WFWSETUP's own. How many bytes it takes is
; seen by where the stack is afterwards.
        bits 16
        cpu 286

segment _TEXT public align=16 class=CODE use16
segment _DATA public align=2 class=DATA use16
segment CONST public align=2 class=DATA use16
segment CONST2 public align=2 class=DATA use16
segment _BSS public align=2 class=BSS use16
segment _NULL public align=16 class=BEGDATA use16
group DGROUP _NULL _DATA CONST CONST2 _BSS
extern _nl_enter, _nl_leave

segment _TEXT
%macro FN 1
global NWS%1
NWS%1:  push word 0
        push word %1
        jmp near shared
%endmacro
%assign n 100
%rep 80
%assign n n+1
        FN n
%endrep
%assign n 199
%rep 30
%assign n n+1
        FN n
%endrep
%assign n 499
%rep 20
%assign n n+1
        FN n
%endrep

; bp+0 bp, +2 ordinal, +4 0, +6 the caller, +10 its arguments
shared: push bp
        mov bp, sp
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        push ds
        push es
        mov ax, DGROUP
        mov ds, ax
        push ss
        lea ax, [bp+6]
        push ax
        push word [bp+2]
        call far _nl_enter              ; (cdecl: ordinal, far frame) DX:AX the function
        add sp, 6
        mov [bp+2], ax
        mov [bp+4], dx
        mov word [bp+6], back
        mov [bp+8], cs
        pop es
        pop ds
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        pop bp
        retf                            ; to WFWSETUP's function, which returns to back
back:   sub sp, 4
        push bp
        mov bp, sp
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        push ds
        push es
        push ss                         ; where the stack is
        lea bx, [bp+6]
        push bx
        push dx
        push ax
        mov ax, DGROUP
        mov ds, ax
        call far _nl_leave              ; (cdecl: result, far stack) DX:AX the caller
        add sp, 8
        mov [bp+2], ax
        mov [bp+4], dx
        pop es
        pop ds
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        pop bp
        retf
