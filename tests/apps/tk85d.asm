; tk85d.asm - the DLLs of probe TK85 (tests/apps/tk85.c), one source:
;   TK85D.DLL  D_GP (far pascal, no arguments) loads DS with FFFFh: a
;              general protection fault in a DLL a program calls
;   TK85L.DLL  (-DLIBFAULT) the same fault in its initialisation (LibMain)
;   TK85W.DLL  (-DWEPFAULT) the same fault in its WEP
;   TK85O.DLL, TK85Q.DLL  (-DWEPLOG="'O'") the WEP adds "O WEP w" to
;              C:\TK85.LOG, w its argument
;   TK85P.DLL  (and -DWEPSTACK) also what the words at SS:0Ah and SS:0Eh
;              say of its stack (tk85.c)
        bits 16
        cpu 286

segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS  use16
group DGROUP _NULL _DATA _BSS

segment _NULL
        times 16 db 0
segment _DATA
        dw 0
%ifdef WEPLOG
logname db "C:\TK85.LOG", 0
logline db WEPLOG, " WEP "
arg     db "0", 13, 10
%ifdef WEPSTACK
        db WEPLOG, " S "
digit   db "0", 13, 10
%endif
loglen  equ $ - logline
%endif

segment _TEXT public align=16 class=CODE use16
global libentry, WEP, D_GP

libentry:
%ifdef LIBFAULT
        call gp
%endif
        mov ax, 1
        retf

WEP:
%ifdef WEPFAULT
        call gp
%endif
%ifdef WEPLOG
        push bp
        mov bp, sp
        push ds
        xor cl, cl
        mov ax, [ss:0Ah]
        cmp sp, ax
        jbe .n1
        or cl, 1
.n1:    test ax, ax
        jz .n2
        or cl, 2
.n2:    cmp sp, [ss:0Eh]
        ja .n4
        or cl, 4
.n4:    mov ax, DGROUP
        mov ds, ax
        mov al, [bp + 6]                ; (the argument)
        add [arg], al
%ifdef WEPSTACK
        add [digit], cl
%endif
        mov dx, logname
        mov ax, 3D01h
        int 21h
        jc .n5
        mov bx, ax
        mov ax, 4202h                   ; to its end
        xor cx, cx
        xor dx, dx
        int 21h
        mov ah, 40h
        mov cx, loglen
        mov dx, logline
        int 21h
        mov ah, 3Eh
        int 21h
.n5:    pop ds
        pop bp
%endif
        mov ax, 1
        retf 2

D_GP:
        call gp
        retf

gp:     push ds
        push ax
        mov ax, 0FFFFh
        mov ds, ax
        pop ax
        pop ds
        ret
