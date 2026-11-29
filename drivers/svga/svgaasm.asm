; svgaasm.asm - SVGA.DRV's calls to the DPMI host and the video BIOS that
; C cannot make (drivers/svga/svga.h).
;
; The VBE functions that take a buffer (00h, 01h: ES:DI) go to the BIOS
; through DPMI 0300h (simulate a real-mode interrupt) with a buffer from
; GlobalDosAlloc: neither Windows 3.1's DOSX nor its WIN386 translate
; those pointers (drivers/svga/README.md). DPMI 0.9 functions only, the
; same in Standard mode (DOSX, also on an 80286) and in 386 Enhanced mode.
; 286 instructions only: this driver runs on a 286 in Standard mode.

        bits 16
        cpu 286

segment SVGA_TEXT public align=16 class=CODE use16

; int __cdecl far rm_int(BYTE no, RMREGS far *r): 1 done, 0 failed
global _rm_int
_rm_int:
        push bp
        mov bp, sp
        push si
        push di
        push es
        mov bl, [bp + 6]
        xor bh, bh
        xor cx, cx
        les di, [bp + 8]
        mov ax, 0300h
        int 31h
        mov ax, 0
        jc .f
        inc ax
.f:     pop es
        pop di
        pop si
        pop bp
        retf

; WORD __cdecl far int10r(WORD ax, WORD bx, WORD cx, WORD dx): AX after
global _int10r
_int10r:
        push bp
        mov bp, sp
        push si
        push di
        push ds
        push es
        mov ax, [bp + 6]
        mov bx, [bp + 8]
        mov cx, [bp + 10]
        mov dx, [bp + 12]
        push bp
        int 10h
        pop bp
        pop es
        pop ds
        pop di
        pop si
        pop bp
        retf

; WORD __cdecl far dpmi_seg2sel(WORD seg): a selector for a real-mode
; segment (DPMI 0002h), 0 if refused
global _dpmi_seg2sel
_dpmi_seg2sel:
        push bp
        mov bp, sp
        mov bx, [bp + 6]
        mov ax, 0002h
        int 31h
        jnc .ok
        xor ax, ax
.ok:    pop bp
        retf

; DWORD __cdecl far dpmi_map(DWORD phys, DWORD size): the linear address
; of physical memory (DPMI 0800h), 0 if refused
global _dpmi_map
_dpmi_map:
        push bp
        mov bp, sp
        push si
        push di
        mov cx, [bp + 6]
        mov bx, [bp + 8]
        mov di, [bp + 10]
        mov si, [bp + 12]
        mov ax, 0800h
        int 31h
        jc .f
        mov ax, cx
        mov dx, bx
        jmp .d
.f:     xor ax, ax
        xor dx, dx
.d:     pop di
        pop si
        pop bp
        retf

; WORD __cdecl far dpmi_alloc(WORD n): n descriptors (DPMI 0000h), the
; first one's selector, 0 if refused
global _dpmi_alloc
_dpmi_alloc:
        push bp
        mov bp, sp
        mov cx, [bp + 6]
        xor ax, ax
        int 31h
        jnc .ok
        xor ax, ax
.ok:    pop bp
        retf

; int __cdecl far dpmi_base(WORD sel, DWORD base) (DPMI 0007h),
; dpmi_limit(WORD sel, DWORD limit) (0008h): 1 done
global _dpmi_base, _dpmi_limit
_dpmi_base:
        mov ax, 0007h
        jmp short dsel
_dpmi_limit:
        mov ax, 0008h
dsel:   push bp
        mov bp, sp
        mov bx, [bp + 6]
        mov dx, [bp + 8]
        mov cx, [bp + 10]
        int 31h
        mov ax, 0
        jc .f
        inc ax
.f:     pop bp
        retf

; void __cdecl far pk_to32(const void far *in, void far *out, WORD n): n
; pixels of 3 bytes to 4 (a 0 byte after each: a 32-bit screen's)
global _pk_to32
_pk_to32:
        push bp
        mov bp, sp
        push si
        push di
        push ds
        push es
        lds si, [bp + 6]
        les di, [bp + 10]
        mov cx, [bp + 14]
        cld
        jcxz .e
.l:     movsw
        movsb
        mov byte [es:di], 0
        inc di
        loop .l
.e:     pop es
        pop ds
        pop di
        pop si
        pop bp
        retf

; void __cdecl far pk_from32(const void far *in, void far *out, WORD n): n
; pixels of 4 bytes to 3 (the fourth dropped)
global _pk_from32
_pk_from32:
        push bp
        mov bp, sp
        push si
        push di
        push ds
        push es
        lds si, [bp + 6]
        les di, [bp + 10]
        mov cx, [bp + 14]
        cld
        jcxz .e
.l:     movsw
        movsb
        inc si
        loop .l
.e:     pop es
        pop ds
        pop di
        pop si
        pop bp
        retf
