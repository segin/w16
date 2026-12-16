; llps.asm - LLP's helper (tests/apps/llp.c): InitTask called a second time
; with registers as a DLL's initialisation has them (AX 1, CX 0, DI the
; instance, SI 0, ES 0, DS the caller's), every register it returns, the
; flags, and how far SP and BP moved, recorded; the caller's frame put
; back (InitTask returns with the stack moved a word).
;   void __cdecl __far llp_inittask(WORD __far *out)
; out: ax bx cx dx si di es ds flags sp-delta bp-delta (11 words)

        bits 16
        cpu 286

extern INITTASK

; (the variables in DGROUP, reached through SS: a program's SS is its
; DGROUP, and InitTask leaves SS alone; the code segment is not writable)
segment _DATA public align=2 class=DATA use16
saved_sp dw 0
saved_ss dw 0
saved_bp dw 0
saved_ds dw 0
r_ax dw 0
r_bx dw 0
r_cx dw 0
r_dx dw 0
r_si dw 0
r_di dw 0
r_es dw 0
r_ds dw 0
r_fl dw 0
r_sp dw 0
r_bp dw 0
group DGROUP _DATA

segment _TEXT public align=16 class=CODE use16
global _llp_inittask

_llp_inittask:
        push bp
        mov bp, sp
        push ds
        push si
        push di
        mov [ss:saved_sp], sp
        mov [ss:saved_ss], ss
        mov [ss:saved_bp], bp
        mov [ss:saved_ds], ds
        mov ax, ds
        mov di, ax
        mov ax, 1
        xor cx, cx
        xor si, si
        push 0
        pop es
        call far INITTASK
        ; every register as it came back
        mov [ss:r_ax], ax
        mov [ss:r_bx], bx
        mov [ss:r_cx], cx
        mov [ss:r_dx], dx
        mov [ss:r_si], si
        mov [ss:r_di], di
        mov [ss:r_es], es
        mov [ss:r_ds], ds
        pushf
        pop word [ss:r_fl]
        mov ax, sp
        sub ax, [ss:saved_sp]
        mov [ss:r_sp], ax
        mov ax, bp
        sub ax, [ss:saved_bp]
        mov [ss:r_bp], ax
        ; the caller's frame back
        mov ss, [ss:saved_ss]
        mov sp, [ss:saved_sp]
        mov bp, [ss:saved_bp]
        mov ds, [ss:saved_ds]
        les bx, [bp+6]
        mov ax, [ss:r_ax]
        mov [es:bx+0], ax
        mov ax, [ss:r_bx]
        mov [es:bx+2], ax
        mov ax, [ss:r_cx]
        mov [es:bx+4], ax
        mov ax, [ss:r_dx]
        mov [es:bx+6], ax
        mov ax, [ss:r_si]
        mov [es:bx+8], ax
        mov ax, [ss:r_di]
        mov [es:bx+10], ax
        mov ax, [ss:r_es]
        mov [es:bx+12], ax
        mov ax, [ss:r_ds]
        mov [es:bx+14], ax
        mov ax, [ss:r_fl]
        mov [es:bx+16], ax
        mov ax, [ss:r_sp]
        mov [es:bx+18], ax
        mov ax, [ss:r_bp]
        mov [es:bx+20], ax
        pop di
        pop si
        pop ds
        pop bp
        retf

