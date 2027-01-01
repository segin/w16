; entry.asm - COMPOBJ.DLL's entry point, and what C cannot do: a local heap in
; another segment, and the DOS clock (ARCHITECTURE.md 16.14).
;
; KERNEL calls a library's entry point once, when it is loaded, with DS = its
; data segment, DI = its instance handle, CX = the local heap size from the NE
; header (as w16's OLESVR, ole/olesvr/entry.asm).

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

extern LOCALINIT, LOCALALLOC, LOCALREALLOC, LOCALFREE, LOCALSIZE
extern _co_init                         ; int __cdecl far co_init(WORD hinst)

segment ENTRY_TEXT public align=16 class=CODE use16

global co_libentry
co_libentry:
        push ds
        push si
        push di
        push es
        jcxz .noheap
        push ds
        push word 0
        push cx
        call far LOCALINIT
        or ax, ax                       ; no local heap: the load fails
        jz .done
.noheap:
        push di
        call far _co_init
        add sp, 2
.done:
        pop es
        pop di
        pop si
        pop ds
        retf

; WORD seg_init(WORD seg, WORD from, WORD to)
global _seg_init
_seg_init:
        push bp
        mov bp, sp
        push word [bp+6]
        push word [bp+8]
        push word [bp+10]
        call far LOCALINIT
        pop bp
        retf

; The rest: a local heap function with DS = the heap's segment.
%macro inseg 0
        push bp
        mov bp, sp
        push ds
        mov ds, [bp+6]
%endmacro
%macro outseg 0
        pop ds
        pop bp
        retf
%endmacro

; WORD seg_alloc(WORD seg, WORD cb): a fixed block
global _seg_alloc
_seg_alloc:
        inseg
        push word 0
        push word [bp+8]
        call far LOCALALLOC
        outseg

; WORD seg_realloc(WORD seg, WORD h, WORD cb): it may move
global _seg_realloc
_seg_realloc:
        inseg
        push word [bp+8]
        push word [bp+10]
        push word 2                     ; LMEM_MOVEABLE
        call far LOCALREALLOC
        outseg

; WORD seg_free(WORD seg, WORD h)
global _seg_free
_seg_free:
        inseg
        push word [bp+8]
        call far LOCALFREE
        outseg

; WORD seg_size(WORD seg, WORD h)
global _seg_size
_seg_size:
        inseg
        push word [bp+8]
        call far LOCALSIZE
        outseg

; void mem_copy(void far *to, const void far *from, WORD n)
global _mem_copy
_mem_copy:
        push bp
        mov bp, sp
        push ds
        push si
        push di
        les di, [bp+6]
        lds si, [bp+10]
        mov cx, [bp+14]
        cld
        rep movsb
        pop di
        pop si
        pop ds
        pop bp
        retf

; void mem_zero(void far *to, WORD n)
global _mem_zero
_mem_zero:
        push bp
        mov bp, sp
        push di
        les di, [bp+6]
        mov cx, [bp+10]
        xor ax, ax
        cld
        rep stosb
        pop di
        pop bp
        retf

; void dos_now(WORD far *w): the year, month:day, hour:minute, second:hundredth
; (the date once more when midnight passed between)
global _dos_now
_dos_now:
        push bp
        mov bp, sp
        push di
.again: mov ah, 2Ah
        int 21h
        les di, [bp+6]
        mov [es:di], cx
        mov [es:di+2], dx
        mov ah, 2Ch
        int 21h
        mov [es:di+4], cx
        mov [es:di+6], dx
        push dx
        mov ah, 2Ah
        int 21h
        cmp dx, [es:di+2]
        pop dx
        jne .again
        pop di
        pop bp
        retf

; HRES call_method(void far *method, void far *this, const void far *args, WORD cb):
; an interface's method, its arguments cb bytes from args (desc.c)
global _call_method
_call_method:
        push bp
        mov bp, sp
        push si
        push di
        push ds
        mov cx, [bp+18]
        sub sp, cx
        mov di, sp
        push ss
        pop es
        lds si, [bp+14]
        cld
        rep movsb
        mov ds, [bp-6]
        push word [bp+12]
        push word [bp+10]
        call far [bp+6]
        lea sp, [bp-6]
        pop ds
        pop di
        pop si
        pop bp
        retf
