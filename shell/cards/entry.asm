; entry.asm - CARDS.DLL's entry point and WEP (shell/cards/cards.c)
;
; KERNEL calls a library's entry point once, when it is loaded, with
; DS = its data segment, DI = its instance handle, CX = the local heap
; size from the NE header (as w16's VER, shell/ver/entry.asm).

        bits 16
        cpu 286

segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS  use16
group DGROUP _NULL _DATA CONST CONST2 _BSS

segment _NULL
        times 16 db 0                   ; the instance data KERNEL keeps here

extern LOCALINIT                        ; KERNEL.4
extern cards_setinst_                   ; cards.c (Watcom register call)

segment ENTRY_TEXT public align=16 class=CODE use16

global cards_libentry
cards_libentry:
        push ds
        push si
        push di
        push es
        push cx
        mov ax, di
        call far cards_setinst_
        pop cx
        jcxz .noheap
        push ds
        push word 0
        push cx
        call far LOCALINIT
.noheap:
        mov ax, 1
        pop es
        pop di
        pop si
        pop ds
        retf

; WEP (resident): returns 1, popping no parameters (as Windows for
; Workgroups 3.11's CARDS.DLL)
global WEP
WEP:
        mov ax, 1
        retf
