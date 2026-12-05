; callr.asm - w16 Windows Help: calling a RegisterRoutine function (a DLL's
; FAR PASCAL export) with however many parameter words its format string
; says (macro.c).
;
;   DWORD __cdecl callr(FARPROC fn, const WORD FAR *w, WORD n)
;
; pushes w[0] .. w[n-1] in that order (the Pascal convention: the first
; parameter first), calls fn and returns its DX:AX. The stack is put back
; from BP afterwards, so a function that takes other than n words (a
; format string that does not match it) does not unbalance it.

        bits 16
        cpu 8086

segment CALLR_TEXT public align=16 class=CODE use16

global _callr
_callr:
        push bp
        mov bp, sp
        push si
        push di
        push ds                         ; [bp-6]
        mov cx, [bp+14]                 ; n
        lds si, [bp+10]                 ; w
        jcxz .call
.next:  lodsw
        push ax
        loop .next
.call:  mov ds, [bp-6]                  ; the caller's DS for the call
        call far [bp+6]                 ; fn
        lea sp, [bp-6]
        pop ds
        pop di
        pop si
        pop bp
        retf
