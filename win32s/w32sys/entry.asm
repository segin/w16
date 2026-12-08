; entry.asm - W32SYS.DLL's entry point, WEP, and W32S.386 detection
; (ARCHITECTURE.md 9.8, 12.20, 12.24, 20.2).
;
; KERNEL calls a library's entry point once on load with DS = DGROUP,
; DI = hInstance, CX = local heap size from the NE header (as in
; shell/ver/entry.asm and ole/olesvr/entry.asm).

        bits 16
        cpu 286

segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS  use16
group DGROUP _NULL _DATA CONST CONST2 _BSS

segment _NULL
        times 16 db 0                   ; KERNEL's per-DGROUP instance data

extern LOCALINIT                        ; KERNEL.4
extern __AHINCR                         ; KERNEL.114 (constant)
extern _w32sys_init                     ; int  __cdecl __far w32sys_init(WORD hinst)
extern _w32sys_shutdown                 ; void __cdecl __far w32sys_shutdown(void)

segment _DATA
global _w32sys_ahincr
_w32sys_ahincr  dw __AHINCR             ; selector step of huge blocks

segment ENTRY_TEXT public align=16 class=CODE use16

global w32sys_libentry
w32sys_libentry:
        push ds
        push si
        push di
        push es
        jcxz .noheap
        push ds
        push word 0
        push cx
        call far LOCALINIT
        or ax, ax
        jz .done
.noheap:
        push di
        call far _w32sys_init
        add sp, 2
.done:
        pop es
        pop di
        pop si
        pop ds
        retf

; WEP (resident, in fixed ENTRY_TEXT).
; UNVERIFIED: WEP's ordinal number in Microsoft's W32SYS.DLL (KERNEL looks
; WEP up by resident name rather than ordinal; ordinal 1 leaves observed
; ordinals 2, 3, 6 and 7 in place).
global WEP
WEP:
        push ds
        push es
        push si
        push di
        mov ax, DGROUP
        mov ds, ax
        call far _w32sys_shutdown
        pop di
        pop si
        pop es
        pop ds
        mov ax, 1
        retf 2

; DWORD __cdecl __far w32sys_find_vxd(void)
; Queries the W32S.386 PM API entry via INT 2Fh AX=1684h BX=002Dh
; (ARCHITECTURE.md 12.20). Returns ES:DI in DX:AX (0 if not loaded).
global _w32sys_find_vxd
_w32sys_find_vxd:
        push es
        push di
        push bx
        xor ax, ax
        mov es, ax
        xor di, di
        mov ax, 1684h
        mov bx, 002Dh
        int 2Fh
        mov dx, es
        mov ax, di
        pop bx
        pop di
        pop es
        retf
