; iwstub.asm - the entries of the logging IWLIB.DLL (iwlib.c): each hands its
; number and its stack to IWLOG and gives back what that says, with as many
; bytes of arguments taken off as C:\IWLIB.INI has for it (not known at first:
; probe US59 found them by where the stack was at the next call).
        bits 16
        cpu 286
        extern IWLOG, _iw_pop
        segment IWSTUB_TEXT class=CODE align=2
%macro entry 2
        global %1
%1:     push word %2
        jmp near called
%endmacro
        entry FINITSCRSAVE, 0
        entry TERMSCRSAVE, 1
        entry SCRBLANK, 2
        entry SCRSETIGNORE, 3
        entry SCRLOADSERVER, 4
        entry SCRSETSERVER, 5
        entry SCRINVOKEDLG, 6
called: push ds
        push bp
        mov bp, sp
        mov ax, seg _iw_pop
        mov ds, ax
        push word [bp + 4]              ; the number
        push ss
        lea ax, [bp + 6]                ; its caller's address, then the arguments
        push ax
        call far IWLOG                  ; DWORD FAR PASCAL IwLog(int, WORD FAR *)
        mov cx, [_iw_pop]
        pop bp
        pop ds
        add sp, 2
        pop bx
        pop es
        add sp, cx
        push es
        push bx
        retf
