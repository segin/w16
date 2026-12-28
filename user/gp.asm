; gp.asm - w16 USER.EXE: the code that touches a caller's memory, and
; USER's "__GP" table (ARCHITECTURE.md 9.4 and 10, probe US27).
;
; Windows 3.1's USER lets a bad pointer fault and recovers: KERNEL's fault
; handler looks the faulting CS:IP up in the table the module exports as
; "__GP" (resident, USER.484; Schulman, Undocumented Windows ch. 5, _GP
; and HasGPHandler) and resumes at the entry's recovery offset. An entry
; is { code selector, low offset, high offset, recovery offset }, the
; range from low up to (not including) high; a 0 selector ends the table.
; The recovery code is entered with every register as at the fault, SP 4
; lower: [SP] the faulting IP, [SP+2] the error code (TK40;
; kernel/fault.c, gp_handler).
;
; w16's USER does the same, with the primitives below: every load of a
; caller's selector and every access through it is inside a range, whose
; recovery code makes the primitive return how far it got. The C code
; calls them for caller-supplied pointers and returns what Windows 3.1's
; function returns for a bad one (US27). The table is made from the
; GPRANGE markers in this file when it is assembled, never from
; Microsoft's.
        bits 16
        cpu 286

segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS  use16
group DGROUP _NULL _DATA CONST CONST2 _BSS

; the table, in its own code segment so that its entries stay together
segment UGPTAB_TEXT public align=2 class=CODE use16
global __GP
__GP:

segment UGP_TEXT public align=16 class=CODE use16

; @brief Adds an entry to the table.
; @param 1 the range's low label, 2 its high label, 3 its recovery label; all
;        in UGP_TEXT
%macro GPRANGE 3
segment UGPTAB_TEXT
        dw seg %1, %1, %2, %3
segment UGP_TEXT
%endmacro

; What the fault handler pushes: the faulting IP and the error code.
FAULT_FRAME equ 4

; NULL_SEL: memory through a null selector faults on the access (the
; selector itself loads), so the primitives take a null selector for a
; fault at the first byte without trying: the emulators the tests run in
; (DOSBox, DOSBox-X) do not fault there but use linear address 0, the
; real-mode interrupt table (US27: GetKeyboardState(NULL) wrote 256
; bytes over it).
;
; The bytes are counted with CX, which a repeated instruction keeps current:
; at a fault it is the bytes not done, at the end 0. They go one at a time,
; not as words: a word across a segment's end would fault before its first
; byte, and the count would be one short.

; @brief BOOL __cdecl __far gp_sel(const void __far *p): whether p's selector
;        loads.
;
; Windows 3.1's functions given a pointer whose selector doesn't (a freed or
; not-present one, as US27's F and P cases) fault on its first use and return
; without doing anything (US27); w16's check it first.
; @param p the pointer; a null selector loads
; @return AX 0 if loading it (into ES) faults, else 1
global _gp_sel
_gp_sel:
        push bp
        mov bp, sp
        push es
        xor ax, ax
.lo:    mov es, [bp + 8]
        inc ax
.hi:    pop es
        pop bp
        retf
.rec:   add sp, FAULT_FRAME             ; AX is still 0
        jmp .hi
        GPRANGE .lo, .hi, .rec

; @brief WORD __cdecl __far gp_copy(void __far *d, const void __far *s,
;        WORD n): copies bytes forward.
; @param d [bp+6] where to, s [bp+10] where from (either may be a caller's)
; @param n [bp+14] how many
; @return AX how many were copied before a fault; n: all of them
global _gp_copy
_gp_copy:
        push bp
        mov bp, sp
        push ds
        push si
        push di
        push es
        mov cx, [bp + 14]
        xor ax, ax
        cmp [bp + 8], ax                ; a null selector: nothing (NULL_SEL)
        je .out
        cmp [bp + 12], ax
        je .out
        cld
.lo:    lds si, [bp + 10]
        les di, [bp + 6]
        rep movsb
.hi:    mov ax, [bp + 14]
        sub ax, cx
.out:   pop es
        pop di
        pop si
        pop ds
        pop bp
        retf
.rec:   add sp, FAULT_FRAME
        jmp .hi
        GPRANGE .lo, .hi, .rec

; @brief WORD __cdecl __far gp_fill(void __far *d, BYTE v, WORD n): stores a
;        byte forward.
; @param d [bp+6] where to
; @param v [bp+10] the byte
; @param n [bp+12] how many times
; @return AX how many were stored before a fault; n: all of them
global _gp_fill
_gp_fill:
        push bp
        mov bp, sp
        push di
        push es
        mov cx, [bp + 12]
        xor ax, ax
        cmp [bp + 8], ax                ; a null selector: nothing (NULL_SEL)
        je .out
        mov al, [bp + 10]
        cld
.lo:    les di, [bp + 6]
        rep stosb
.hi:    mov ax, [bp + 12]
        sub ax, cx
.out:   pop es
        pop di
        pop bp
        retf
.rec:   add sp, FAULT_FRAME
        jmp .hi
        GPRANGE .lo, .hi, .rec

; @brief DWORD __cdecl __far gp_strlen(LPCSTR s, WORD max): a string's length.
;
; Each byte is read with MOVSB into a byte on the stack: DOSBox-X checks a
; segment's limit for MOVS but not for SCAS (US27: a name 4 bytes before its
; segment's end read on).
; @param s   [bp+6] the string
; @param max [bp+10] how many bytes to read at most
; @return AX the length (max: no NUL in the first max bytes), DX 0; at a
;         fault AX the bytes read before it, DX 1
global _gp_strlen
_gp_strlen:
        push bp
        mov bp, sp
        push ds
        push si
        push di
        push es
        push ax                         ; [bp-10]: the byte read
        mov cx, [bp + 10]
        xor ax, ax                      ; AH stays 0
        xor dx, dx
        jcxz .out
        cmp [bp + 8], ax                ; a null selector: a fault at once
        je .null                        ; (NULL_SEL)
        cld
        push ss
        pop es
        lea di, [bp - 10]
.lo:    lds si, [bp + 6]
.next:  movsb
        dec di
        cmp [es:di], ah
        loopne .next                    ; (leaves the flags as CMP set them)
.hi:    jne .count
        inc cx                          ; the NUL was counted
.count: mov ax, [bp + 10]
        sub ax, cx
.out:   pop cx                          ; the byte read
        pop es
        pop di
        pop si
        pop ds
        pop bp
        retf
.null:  inc dx
        jmp .out
.rec:   add sp, FAULT_FRAME
        inc dx
        jmp .count
        GPRANGE .lo, .hi, .rec

segment UGPTAB_TEXT
        dw 0, 0, 0, 0                   ; the end of the table
