; entry.asm - PSCRIPT.DRV's library entry and WEP.
;
; KERNEL calls a library's entry point once, when it is loaded, with
; DS = its data segment and DI = its instance handle (Pietrek ch. 3).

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

extern __AHINCR                         ; KERNEL.114

segment _DATA
global _ahincr, _hInst
_ahincr   dw __AHINCR
_hInst    dw 0

extern _ps_init                         ; int __cdecl far ps_init(void)

segment ENTRY_TEXT public align=16 class=CODE use16

global ps_libentry
ps_libentry:
        push ds
        push si
        push di
        push es
        mov [_hInst wrt DGROUP], di
        call far _ps_init
        pop es
        pop di
        pop si
        pop ds
        retf

; WEP(nExitType): nothing to free
global WEP
WEP:
        mov ax, 1
        retf 2
