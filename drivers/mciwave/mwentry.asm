; mwentry.asm - w16's MCIWAVE.DRV: the library's entry point and WEP.
;
; libentry: KERNEL's call when the library loads (DI = the instance, CX
; = the local heap's size): the instance kept for the C code, the local
; heap made; WEP: nothing to undo.
;
; Public domain (CC0 1.0, LICENSE).

        bits 16
        cpu 286

segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS  use16
group DGROUP _NULL _DATA CONST CONST2 _BSS

extern LOCALINIT                        ; KERNEL.4
extern _mw_hinst

segment _NULL
        times 16 db 0

segment MW_TEXT public align=16 class=CODE use16

global libentry
libentry:
        push ds
        mov ax, DGROUP
        mov ds, ax
        mov [_mw_hinst], di
        jcxz .noheap
        push ds
        push word 0
        push cx
        call far LOCALINIT
.noheap:
        mov ax, 1
        pop ds
        retf

global WEP
WEP:
        mov ax, 1
        retf 2
