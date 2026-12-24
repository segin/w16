; entry.asm - WINSOCK.DLL's entry point, WEP and register-level calls
; (ARCHITECTURE.md 12.36). KERNEL calls the entry point once, at the load,
; with DS = the data segment, DI = the instance, CX = the local heap's size.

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
extern NETBIOSCALL                      ; KERNEL.103

segment ENTRY_TEXT public align=16 class=CODE use16
extern _winsock_end                     ; void far winsock_end(void)

global winsock_libentry
winsock_libentry:
        push ds
        push si
        push di
        push es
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

; WEP: what is left open is closed
global WEP
WEP:    push ds
        mov ax, DGROUP
        lar bx, ax                      ; (the data segment may be gone)
        jnz .gone
        test bh, 80h
        jz .gone
        push si
        push di
        mov ds, ax
        call far _winsock_end
        pop di
        pop si
.gone:  pop ds
        mov ax, 1
        retf 2

; DWORD far vxd_entry(WORD id): a virtual device's entry point, 0 none
global _vxd_entry
_vxd_entry:
        push bp
        mov bp, sp
        push si
        push di
        push es
        xor di, di
        mov es, di
        mov bx, [bp+6]
        mov ax, 1684h
        int 2Fh
        mov ax, di
        mov dx, es
        pop es
        pop di
        pop si
        pop bp
        retf

; WORD far vxd_call(DWORD entry, WORD ax, WORD cx, void far *esbx, WORD di)
global _vxd_call
_vxd_call:
        push bp
        mov bp, sp
        push si
        push di
        push ds
        push es
        mov ax, [bp+10]
        mov cx, [bp+12]
        les bx, [bp+14]
        mov di, [bp+18]
        xor si, si
        cmp cx, 74h                     ; (VNBT's: DX:AX a second buffer, none)
        jne .c
        or ax, ax
        jnz .c
        xor dx, dx
.c:     push bp
        call far [bp+6]
        pop bp
        pop es
        pop ds
        pop di
        pop si
        pop bp
        retf

; void far netbios(void far *ncb): INT 5Ch, waited for
global _netbios
_netbios:
        push bp
        mov bp, sp
        push si
        push di
        push ds
        push es
        les bx, [bp+6]
        call far NETBIOSCALL
        pop es
        pop ds
        pop di
        pop si
        pop bp
        retf
