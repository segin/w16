; entry.asm - STORAGE.DLL's entry point, its memory copies, and DOS's locks
; (ARCHITECTURE.md 16.15). KERNEL calls it once with DI = the instance, CX = the
; local heap's size from the NE header (none here).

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

extern _stg_init                        ; int __cdecl far stg_init(WORD hinst)
extern DOS3CALL

segment ENTRY_TEXT public align=16 class=CODE use16

global stg_libentry
stg_libentry:
        push ds
        push si
        push di
        push es
        push di
        call far _stg_init
        add sp, 2
        pop es
        pop di
        pop si
        pop ds
        retf

; WORD dos_lock(WORD unlock, WORD h, DWORD at, DWORD n): INT 21h AH=5Ch
global _dos_lock
_dos_lock:
        push bp
        mov bp, sp
        push si
        push di
        mov ax, [bp+6]
        mov ah, 5Ch
        mov bx, [bp+8]
        mov dx, [bp+10]
        mov cx, [bp+12]
        mov di, [bp+14]
        mov si, [bp+16]
        call far DOS3CALL
        jc .e
        xor ax, ax
.e:     pop di
        pop si
        pop bp
        retf

; WORD dos_commit(WORD h): what DOS keeps of the file, to the disk
global _dos_commit
_dos_commit:
        push bp
        mov bp, sp
        mov ah, 68h
        mov bx, [bp+6]
        call far DOS3CALL
        jc .e
        xor ax, ax
.e:     pop bp
        retf

; void dos_now(WORD far *date, WORD far *time), as a file's
global _dos_now
_dos_now:
        push bp
        mov bp, sp
        push si
        mov ah, 2Ah
        call far DOS3CALL
        push dx                         ; month, day
        sub cx, 1980
        shl cx, 9
        mov al, dh
        xor ah, ah
        shl ax, 5
        or cx, ax
        xor dh, dh
        or cx, dx
        les bx, [bp+6]
        mov [es:bx], cx
        pop dx
        mov ah, 2Ch
        call far DOS3CALL
        mov al, ch                      ; hours
        xor ah, ah
        shl ax, 11
        mov bx, ax
        mov al, cl                      ; minutes
        xor ah, ah
        shl ax, 5
        or bx, ax
        mov al, dh                      ; seconds
        shr al, 1
        xor ah, ah
        or ax, bx
        les bx, [bp+10]
        mov [es:bx], ax
        pop si
        pop bp
        retf

; WORD dos_settime(WORD h, WORD date, WORD time)
global _dos_settime
_dos_settime:
        push bp
        mov bp, sp
        mov ax, 5701h
        mov bx, [bp+6]
        mov dx, [bp+8]
        mov cx, [bp+10]
        call far DOS3CALL
        jc .e
        xor ax, ax
.e:     pop bp
        retf

; WORD dos_isdevice(WORD h)
global _dos_isdevice
_dos_isdevice:
        push bp
        mov bp, sp
        mov ax, 4400h
        mov bx, [bp+6]
        call far DOS3CALL
        mov ax, 0
        jc .e
        mov ax, dx
        and ax, 80h
.e:     pop bp
        retf

; void fcopy(void far *to, const void far *from, unsigned n)
global _fcopy
_fcopy:
        push bp
        mov bp, sp
        push ds
        push si
        push di
        les di, [bp+6]
        lds si, [bp+10]
        mov cx, [bp+14]
        cld
        shr cx, 1
        rep movsw
        adc cx, cx
        rep movsb
        pop di
        pop si
        pop ds
        pop bp
        retf

; void fzero(void far *to, unsigned n)
global _fzero
_fzero:
        push bp
        mov bp, sp
        push di
        les di, [bp+6]
        mov cx, [bp+10]
        xor ax, ax
        cld
        shr cx, 1
        rep stosw
        adc cx, cx
        rep stosb
        pop di
        pop bp
        retf
