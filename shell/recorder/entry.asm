; entry.asm - RECORDER.DLL's entry point and WEP (ARCHITECTURE.md 15.26)
;
; KERNEL calls a library's entry point once, when it is loaded, with
; DS = its data segment, DI = its instance handle, CX = the local heap
; size from the NE header (as w16's DDEML, shell/ddeml/entry.asm).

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

segment _DATA
global _hinst
_hinst dw 0

segment ENTRY_TEXT public align=16 class=CODE use16

global rec_libentry
rec_libentry:
        push ds
        push si
        push di
        push es
        mov [_hinst wrt DGROUP], di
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

; WEP (ordinal 17, resident)
global WEP
WEP:
        mov ax, 1
        retf 2

