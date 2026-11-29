; tk85s.asm - the faults of probe TK85 (tests/apps/tk85.c) and its
; TOOLHELP interrupt callback.
;
; Each fault is a single instruction between register saves, so that a
; program that goes on past it (3.1's Ignore skips the faulting
; instruction) finds its registers and stack as before:
;   void __cdecl __far flt_gp(void)       DS loaded with FFFFh (past the
;                                         LDT's end: a general protection
;                                         fault, error code FFFCh)
;   void __cdecl __far flt_ud(void)       FF FF, an invalid opcode
;   void __cdecl __far flt_de(void)       DIV by zero
;   void __cdecl __far flt_ss(WORD sel)   SS loaded with sel (not present:
;                                         a stack fault)
;   void __cdecl __far flt_np(WORD sel)   ES loaded with sel (not present)
;   void __cdecl __far flt_rd(WORD sel)   a word read from sel:0 (a page
;                                         fault when its pages are gone)
;   void __cdecl __far flt_i3(void)       INT 3
;
; int_cb: the InterruptRegister callback (TOOLHELP's frame: [SP] its
; return address, then AX, the number, a handle, the fault's IP, CS,
; flags). It notes the number, IP and CS (ic_n of them, at most 8) and
; passes the fault on (RETF).
        bits 16
        cpu 286

segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS  use16
group DGROUP _NULL _DATA CONST CONST2 _BSS

segment _DATA
global _ic_n, _ic_rec
_ic_n   dw 0                    ; callbacks seen
_ic_rec times 24 dw 0           ; number, IP, CS each

segment _TEXT public align=16 class=CODE use16
global _flt_gp, _flt_ud, _flt_de, _flt_ss, _flt_np, _flt_rd, _flt_i3, _int_cb

_flt_gp:
        push ds
        push ax
        mov ax, 0FFFFh
        mov ds, ax
        pop ax
        pop ds
        retf

_flt_ud:
        db 0FFh, 0FFh
        retf

_flt_de:
        push ax
        push cx
        push dx
        xor ax, ax
        xor dx, dx
        xor cx, cx
        div cx
        pop dx
        pop cx
        pop ax
        retf

_flt_ss:
        push bp
        mov bp, sp
        push ax
        push dx
        mov ax, [bp + 6]
        mov dx, ss
        mov ss, ax
        mov ss, dx
        pop dx
        pop ax
        pop bp
        retf

_flt_np:
        push bp
        mov bp, sp
        push es
        mov es, [bp + 6]
        pop es
        pop bp
        retf

_flt_rd:
        push bp
        mov bp, sp
        push es
        push ax
        mov es, [bp + 6]
        mov ax, [es:0]
        pop ax
        pop es
        pop bp
        retf

_flt_i3:
        int 3
        retf

_int_cb:
        push bp
        mov bp, sp                      ; [bp+2] return, [bp+6] AX, [bp+8]
        push ds                         ; number, [bp+10] handle, [bp+12]
        push ax                         ; IP, [bp+14] CS, [bp+16] flags
        push bx
        mov ax, seg _ic_n
        mov ds, ax
        mov bx, [_ic_n]
        cmp bx, 8
        jae .full
        imul bx, bx, 6
        mov ax, [bp + 8]
        mov [_ic_rec + bx], ax
        mov ax, [bp + 12]
        mov [_ic_rec + bx + 2], ax
        mov ax, [bp + 14]
        mov [_ic_rec + bx + 4], ax
.full:  inc word [_ic_n]
        pop bx
        pop ax
        pop ds
        pop bp
        retf

; DWORD __cdecl __far mem_alloc(WORD far *h): DPMI 0501h, 4 KB; returns
; its linear address (0: refused), h[0] = DI, h[1] = SI (the handle)
global _mem_alloc, _mem_free
_mem_alloc:
        push bp
        mov bp, sp
        push si
        push di
        push es
        mov ax, 0501h
        xor bx, bx
        mov cx, 1000h
        int 31h
        jc .no
        mov dx, bx                      ; the linear address BX:CX
        mov ax, cx
        les bx, [bp + 6]
        mov [es:bx], di
        mov [es:bx + 2], si
        jmp .out
.no:    xor ax, ax
        xor dx, dx
.out:   pop es
        pop di
        pop si
        pop bp
        retf

; void __cdecl __far mem_free(WORD si, WORD di): DPMI 0502h
_mem_free:
        push bp
        mov bp, sp
        push si
        push di
        mov si, [bp + 6]
        mov di, [bp + 8]
        mov ax, 0502h
        int 31h
        pop di
        pop si
        pop bp
        retf

; void __cdecl __far set_int0(void): INT 0 to int0_h (INT 21h AH=25h),
; which steps over the faulting DIV CX (2 bytes) and counts
global _set_int0
_set_int0:
        push ds
        mov ax, cs
        mov ds, ax
        mov dx, int0_h
        mov ax, 2500h
        int 21h
        pop ds
        retf
int0_h:
        push bp
        mov bp, sp
        add word [bp + 2], 2
        pop bp
        iret
