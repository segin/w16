; stub.asm - the DOS program at the start of VSERVER.386 (w16's own;
; ARCHITECTURE.md 12.28). The server runs it in a virtual machine of its
; own, which DOS knows as a program: its PSP holds the files that clients
; have open, its memory is the buffer for DOS calls. It makes room for
; many file handles, has critical errors fail, and calls the server's V86
; API (INT 2Fh AX=1684h BX=0032h) with DS:DX and ECX the buffer; the
; server works inside that call until Windows ends. Started by anything
; else it says what it is.

        bits 16
        cpu 386
XSIZE   equ 4400h                       ; srv.h's

segment CODE align=16 class=CODE
..start:
        push cs
        pop ds
        mov ax, 1684h                   ; the server there, and this its machine?
        mov bx, 32h
        xor di, di
        mov es, di
        int 2Fh
        mov ax, es
        or ax, di
        jz .alone
        mov [api], di
        mov [api + 2], es
        mov ax, 2524h                   ; critical errors: fail the call
        mov dx, int24
        int 21h
        mov ax, 2523h                   ; no Ctrl+Break
        mov dx, int23
        int 21h
        mov ax, 3300h
        mov al, 1
        xor dl, dl
        int 21h
        mov ah, 62h                     ; this program's memory cut to its size
        int 21h
        mov es, bx
        mov ax, ds
        add ax, (last - $$ + XSIZE + 1000h + 15) / 16
        sub ax, bx
        mov bx, ax
        mov ah, 4Ah
        int 21h
        mov ax, cs                      ; the stack at the end of that
        add ax, (last - $$ + XSIZE + 15) / 16
        cli
        mov ss, ax
        mov sp, 1000h
        sti
        mov ah, 67h                     ; 200 handles (DOS 3.3 and later)
        mov bx, 200
        int 21h
        mov dx, buffer
        mov ecx, XSIZE
        call far [api]
        mov ax, 4C00h
        int 21h
.alone: mov dx, text
        mov ah, 9
        int 21h
        mov ax, 4C01h
        int 21h

int24:  mov al, 3
int23:  iret

api     dw 0, 0
text    db 'This is the file server of Windows for Workgroups (w16). It is started', 13, 10
        db 'by Windows, with a device= or network= line in SYSTEM.INI.', 13, 10, '$'
        align 16
last:
buffer  equ last

segment STACK stack class=STACK align=16
        resb 200h
