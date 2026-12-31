; adliba.asm - w16's ADLIB.DRV: the library's start and end, interrupts
; off and back.
        bits 16
        cpu 286

segment AL_TEXT public align=16 class=CODE use16
segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS use16
group DGROUP _NULL _DATA CONST CONST2 _BSS

extern LOCALINIT                        ; KERNEL.4

segment _NULL
        times 16 db 0                   ; the instance data KERNEL keeps here

segment _DATA
global _instance
_instance       dw 0

segment AL_TEXT

; DI = the instance, CX = the local heap's size
global libentry
libentry:
        push ds
        mov ax, DGROUP
        mov ds, ax
        mov [_instance wrt DGROUP], di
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
WEP:    mov ax, 1
        retf 2

; WORD __cdecl __far ints_off(void): the flags as they were
global _ints_off
_ints_off:
        pushf
        pop ax
        cli
        retf

; void __cdecl __far ints_back(WORD flags): on, if they were (STI: in 386
; Enhanced mode POPF does not change the interrupt flag)
global _ints_back
_ints_back:
        push bp
        mov bp, sp
        test byte [bp + 7], 2
        jz .n
        sti
.n:     pop bp
        retf
