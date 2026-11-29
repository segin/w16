; tk85d.asm - the DLLs of probe TK85 (tests/apps/tk85.c), one source:
;   TK85D.DLL  D_GP (far pascal, no arguments) loads DS with FFFFh: a
;              general protection fault in a DLL a program calls
;   TK85L.DLL  (-DLIBFAULT) the same fault in its initialisation (LibMain)
;   TK85W.DLL  (-DWEPFAULT) the same fault in its WEP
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
