; entry.asm - GDI.EXE's entry point and small helpers (ARCHITECTURE.md 11).
;
; The routines called from C are __far __cdecl: the return address is at [bp+2]
; of the frame they make, the first argument at [bp+6].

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
extern LOCALALLOC, LOCALREALLOC, LOCALFREE, LOCALSIZE
extern __AHINCR                         ; KERNEL.114 (constant)

segment _DATA
; What to add to a selector for the next 64K of a huge block.
global _gdi_ahincr
_gdi_ahincr dw __AHINCR
extern _gdi_init                        ; int __cdecl far gdi_init(WORD hinst)
extern _gdi_unimpl                      ; void __cdecl far gdi_unimpl(WORD ord)

segment ENTRY_TEXT public align=16 class=CODE use16

; ---- the library's start and end ----

; @brief The entry point: makes GDI's local heap and runs gdi_init.
;
; KERNEL calls it once, when the library is loaded, with DS = its data segment
; (Pietrek ch. 3, LibMain; as w16's KERNEL does for its own test DLLs,
; tests/apps/dllstart.asm).
; @param DI the instance handle
; @param CX the local heap's size from the NE header, 0 for none
; @return AX 0 if the load fails: no local heap, or gdi_init's answer
global gdi_libentry
gdi_libentry:
        push ds
        push si
        push di
        push es
        jcxz .noheap
        push ds                         ; LocalInit(DS, 0, CX)
        push word 0
        push cx
        call far LOCALINIT
        or ax, ax
        jz .done
.noheap:
        push di
        call far _gdi_init
        add sp, 2
.done:
        pop es
        pop di
        pop si
        pop ds
        retf

; __GP (resident, ordinal 46): the table of code ranges whose faults the module
; handles itself (Pietrek; KERNEL's parameter validation). Empty: w16's GDI
; validates its parameters instead. UNVERIFIED: the table layout (a terminating
; zero word suffices for an empty one).
global GDI_GP
GDI_GP: dw 0, 0, 0, 0

; @brief WEP (GDI's resident name table has it, ordinal 59): nothing to do.
; @return AX 1
global WEP
WEP:
        mov ax, 1
        retf 2

; ---- the log ----

; @brief void __cdecl far gdi_append(const char far *path, const char far *buf,
;        WORD len): adds to a file, made if it is not there; it is opened and
;        closed each time (the log of w16's GDI; DOS handles belong to the task
;        that opens them).
; @param path [bp+6], buf [bp+10], len [bp+14]
global _gdi_append
_gdi_append:
        push bp
        mov bp, sp
        push ds
        lds dx, [bp + 6]
        mov ax, 3D01h                   ; open for writing
        int 21h
        jnc .opened
        mov ah, 3Ch                     ; make it
        xor cx, cx
        int 21h
        jc .done
.opened:
        mov bx, ax
        mov ax, 4202h                   ; to its end
        xor cx, cx
        xor dx, dx
        int 21h
        mov cx, [bp + 14]
        lds dx, [bp + 10]
        mov ah, 40h                     ; write
        int 21h
        mov ah, 3Eh                     ; close
        int 21h
.done:  pop ds
        pop bp
        retf

; ---- exports w16 does not have ----

; @brief Where their stubs (gdi/stubs.asm, tools/mkgdiexp.py) come: records the
;        ordinal. Near, every register kept but the flags.
; @param [bp+4] the ordinal, popped
global gdi_unimpl_entry
gdi_unimpl_entry:
        push bp
        mov bp, sp
        push ds
        pusha
        mov ax, DGROUP
        mov ds, ax
        push word [bp + 4]
        call far _gdi_unimpl
        add sp, 2
        popa
        pop ds
        pop bp
        retn 2

; ---- a heap in another segment ----
; KERNEL's Local* functions work on the caller's DS (3.1 SDK): DS is the heap's
; segment for the call (GDI's own heaps, heap.c), and GDI's own again afterwards.

; @brief A __far __cdecl routine that calls a KERNEL function on the heap in
;        segment sel, its first argument [bp+6].
; @param 1 its name, 2 the function, 3... the frame offsets of the words to push
%macro HEAP_CALL 3-*
global %1
%1:
        push bp
        mov bp, sp
        push ds
        mov ds, [bp + 6]
  %define %%func %2
  %rotate 2
  %rep %0 - 2
        push word [bp + %1]
    %rotate 1
  %endrep
        call far %%func
        pop ds
        pop bp
        retf
%endmacro

; @brief WORD lh_alloc(WORD sel, WORD flags, WORD size): LocalAlloc.
        HEAP_CALL _lh_alloc, LOCALALLOC, 8, 10
; @brief WORD lh_realloc(WORD sel, WORD h, WORD size, WORD flags): LocalReAlloc.
        HEAP_CALL _lh_realloc, LOCALREALLOC, 8, 10, 12
; @brief WORD lh_free(WORD sel, WORD h): LocalFree.
        HEAP_CALL _lh_free, LOCALFREE, 8
; @brief WORD lh_size(WORD sel, WORD h): LocalSize.
        HEAP_CALL _lh_size, LOCALSIZE, 8

; @brief DWORD __cdecl __far call_program(FARPROC f, WORD n, const WORD __far *w): a program's callback, Pascal, with n
;        words pushed in their order. DS and AX are the program's data segment, its SS: a callback that is neither
;        exported nor made with MakeProcInstance takes them for its own ("mov ax,ds ... mov ds,ax"), and 3.1 gives
;        them whatever DS its caller had (GD22; GitHub issue 2: GDI's DS had the program write into GDI).
global _call_program
_call_program:
        push bp
        mov bp, sp
        push si
        push di
        push ds
        push es
        mov cx, [bp + 10]
        lds si, [bp + 12]
        jcxz .go
.push:  lodsw
        push ax
        loop .push
        ; (ES as well, as 3.1)
.go:    mov ax, ss
        mov ds, ax
        mov es, ax
        call far [bp + 6]
        cld
        lea sp, [bp - 8]
        pop es
        pop ds
        pop di
        pop si
        pop bp
        retf
