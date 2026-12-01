; tk86s.asm - helpers for TK86 (tests/apps/tk86.c):
;   cdr_entry   TK86's FileCdr callback, void FAR PASCAL (WORD code, LPSTR
;               path): loads TK86's DS and hands both to cdr_c (tk86.c)
;   set_dta     void __cdecl set_dta(WORD sel): INT 21h AH=1Ah, sel:0
;   get_drive   WORD __cdecl get_drive(void): INT 21h AH=19h
;   cur_ds      WORD __cdecl cur_ds(void): DS

        bits 16
        cpu 286

segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS  use16
group DGROUP _NULL _DATA CONST CONST2 _BSS

segment _TEXT public align=16 class=CODE use16

extern _cdr_c                   ; void __cdecl __far cdr_c(WORD, char __far *)
global CDR_ENTRY
CDR_ENTRY:
        push bp
        mov bp, sp
        push ds
        push es
        pusha
        mov ax, DGROUP
        mov ds, ax
        push word [bp + 8]              ; the path
        push word [bp + 6]
        push word [bp + 10]             ; the code
        call far _cdr_c
        add sp, 6
        popa
        pop es
        pop ds
        pop bp
        retf 6

global _set_dta
_set_dta:
        push bp
        mov bp, sp
        push ds
        mov ds, [bp + 6]
        xor dx, dx
        mov ah, 1Ah
        int 21h
        pop ds
        pop bp
        retf

global _get_drive
_get_drive:
        mov ah, 19h
        int 21h
        xor ah, ah
        retf

global _cur_ds
_cur_ds:
        mov ax, ds
        retf
