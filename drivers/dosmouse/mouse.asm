; mouse.asm - MOUSE.COM, w16's own mouse driver for DOS programs (public
; domain, CC0 1.0, LICENSE): INT 33h for a PS/2 mouse or a serial one
; (Microsoft's two-button protocol, with Logitech's third button) on COM1 or
; COM2. ARCHITECTURE.md 12.46.
;
; From the published interface alone: the Microsoft Mouse Programmer's
; Reference's functions and register arguments, the IBM PS/2 BIOS's INT 15h
; C2xxh, the Windows 3.1 DDK's INT 2Fh 1605h and 1606h. What the Reference
; leaves open was observed with tests/dos/m33.asm (tests/mousecom.sh).
;
;   MOUSE          resident: a PS/2 mouse, else a serial one
;   MOUSE /1 /2    a serial mouse on that COM port
;   MOUSE OFF      out of memory again
;
; The PS/2 mouse's bytes are read from the 8042 at IRQ 12, not taken from the
; BIOS's packet handler: that has one handler for the whole machine, and
; Windows' MOUSE.DRV has its own there while Windows runs. The interrupt
; vector is each DOS box's own, so in a full-screen box this driver gets the
; bytes. Its data are instance data (start-up, 1605h): every box has a
; pointer of its own.

        bits 16
        cpu 286                         ; (PUSHA; an 8086 is told so)
        org 100h

VERSION equ 0800h                       ; what 0024h says: 8.00

; registers of the caller on the stack
R_AX    equ 0
R_BX    equ 2
R_CX    equ 4
R_DX    equ 6
R_SI    equ 8
R_DI    equ 10
R_BP    equ 12
R_DS    equ 14
R_ES    equ 16

; what a program's handler asks for (000Ch) and is told
EV_MOVE equ 01h
EV_LDN  equ 02h
EV_LUP  equ 04h
EV_RDN  equ 08h
EV_RUP  equ 10h
EV_MDN  equ 20h
EV_MUP  equ 40h

start:  jmp near install

; ---------------------------------------------------------------------------
; the data: all of it instance data
                align 2
inst_start:
old_33          dd 0
old_10          dd 0
old_2f          dd 0
old_irq         dd 0
hw_type         db 0                    ; 4 PS/2, 2 serial
irq_no          db 12
hw_vec          db 74h
disabled        db 0                    ; 001Fh
com_port        dw 0

pk              db 0, 0, 0, 0           ; the packet as it comes
pk_n            db 0
pk_tick         db 0
buttons         db 0                    ; bit 0 left, 1 right, 2 middle
busy            db 0                    ; the cursor is being worked on
late            db 0                    ; it moved meanwhile
windowed        db 0                    ; the box is in a window: no cursor of ours
in_user         db 0                    ; a program's handler runs
again           db 0                    ; something happened meanwhile
drawn           db 0                    ; the cursor is on the screen
mode            db 0                    ; the video mode its range is for
kind            db 0                    ; K_*
events          dw 0                    ; for the handler
usr_ss          dw 0
usr_sp          dw 0
handler         dd 0                    ; 000Ch
handler_ax      dw 0
restx           dw 0                    ; quarters of a mickey left (faster)
resty           dw 0

; from here to st_end: what 0016h saves and 0017h restores
st_start:
hidden          dw 1                    ; how often hidden (0: shown)
posx            dw 320                  ; in the virtual screen
posy            dw 100
fracx           dw 0                    ; what a mickey left over
fracy           dw 0
minx            dw 0
maxx            dw 639
miny            dw 0
maxy            dw 199
scrx            dw 639                  ; the mode's own range (0026h)
scry            dw 199
micx            dw 0                    ; 000Bh
micy            dw 0
micx2           dw 0                    ; the handler's
micy2           dw 0
ratx            dw 8                    ; mickeys for 8 pixels
raty            dw 16
thresh          dw 64                   ; mickeys a second for double speed
sensx           dw 50
sensy           dw 50
senst           dw 50
page_no         dw 0
u_mask          dw 0
u_off           dw 0
u_seg           dw 0
alt_m           times 3 dw 0            ; 0018h: conditions and shift keys
alt_o           times 3 dw 0
alt_s           times 3 dw 0
presses         times 3 dw 0            ; 0005h, 0006h: count, x, y
pressx          times 3 dw 0
pressy          times 3 dw 0
releases        times 3 dw 0
relx            times 3 dw 0
rely            times 3 dw 0
excl            db 0, 0                 ; 0010h: a region is set
exc_x0          dw 0
exc_y0          dw 0
exc_x1          dw 0
exc_y1          dw 0
tc_type         dw 0                    ; 000Ah: 0 software, 1 hardware
tc_and          dw 0FFFFh
tc_xor          dw 7700h
hotx            dw 0
hoty            dw 0
gc_and          times 16 dw 0
gc_xor          times 16 dw 0
st_end:
ST_SIZE         equ st_end - st_start

; the cursor on the screen: where, and what was under it
at_off          dw 0
at_seg          dw 0
at_cell         dw 0                    ; text: as drawn
at_x            dw 0                    ; graphics: its left byte, its top line
at_y            dw 0
at_n            db 0                    ; bytes a line
at_kind         db 0
at_page         dw 0
r_and           times 16 db 0
r_xor           times 16 db 0
under           times 256 db 0
gr_sv           times 9 db 0            ; graphics controller registers
sq_sv           db 0
                align 2
                times 192 dw 0
ustack:                                 ; the program's handler runs on it
inst_end:

K_TEXT  equ 0
K_CGA2  equ 1                           ; 2 bits a pixel, 320 wide
K_CGA1  equ 2                           ; 1 bit, 640 wide
K_PLANE equ 3                           ; 16 colours or 2, planes
K_256   equ 4                           ; mode 13h
K_NONE  equ 5                           ; no cursor in it

; the standard arrow (as the Reference describes the default: an arrow, its
; hot spot the tip; the shape is w16's own)
arrow_and       dw 3FFFh, 1FFFh, 0FFFh, 07FFh, 03FFh, 01FFh, 00FFh, 007Fh
                dw 003Fh, 001Fh, 01FFh, 10FFh, 30FFh, 787Fh, 787Fh, 0FCFFh
arrow_xor       dw 0000h, 4000h, 6000h, 7000h, 7800h, 7C00h, 7E00h, 7F00h
                dw 7F80h, 7C00h, 6C00h, 4600h, 0600h, 0300h, 0300h, 0000h

; for Windows (INT 2Fh 1605h): Win386_Startup_Info_Struc and its instance data
sis             db 3, 0
sis_next        dd 0
                dd 0, 0
sis_inst        dw instlist, 0
instlist        dw inst_start, 0, inst_end - inst_start
                dd 0

ver_words       dw VERSION              ; 006Dh
                db 'w16 mouse driver, public domain', 0

; ---------------------------------------------------------------------------
; INT 33h
sign            db 'w16MOUSE'
int33:  jmp short .go
        nop
.go:    push es
        push ds
        push bp
        push di
        push si
        push dx
        push cx
        push bx
        push ax
        mov bp, sp
        push cs
        pop ds
        cld
        sti
        mov bx, ax
        cmp ax, 4Dh
        je .h4d
        cmp ax, 6Dh
        je .h6d
        cmp ax, 32h
        ja .out
        shl bx, 1
        call [tab33+bx]
.out:   pop ax
        pop bx
        pop cx
        pop dx
        pop si
        pop di
        pop bp
        pop ds
        pop es
        iret
.h4d:   mov word [bp+R_DI], ver_words + 2
        mov [bp+R_ES], cs
        jmp .out
.h6d:   mov word [bp+R_DI], ver_words
        mov [bp+R_ES], cs
        jmp .out

tab33   dw f00, f01, f02, f03, f04, f05, f06, f07, f08, f09, f0a, f0b, f0c
        dw nop33, nop33, f0f, f10, nop33, nop33, f13, f14, f15, f16, f17
        dw f18, f19, f1a, f1b, nop33, f1d, f1e, f1f, f20, f21, nop33, f23
        dw f24, f25, f26, f27, nop33, nop33, f2a, nop33, nop33, nop33, nop33
        dw nop33, nop33, f31, f32
nop33:  ret

; 0000h: reset and status. 0021h: the same without the hardware
f00:
f21:    call reset
        mov word [bp+R_AX], 0FFFFh
        mov word [bp+R_BX], 2
        ret

; reset: everything as at the start, for the video mode of now
reset:  call lock_cur
        call erase
        mov word [hidden], 1
        mov byte [excl], 0
        call new_mode
        call full
        xor ax, ax
        mov [u_mask], ax
        mov [u_off], ax
        mov [u_seg], ax
        push ds
        pop es
        mov di, alt_m
        mov cx, 9 + 18                  ; the alternate handlers and counts
        rep stosw
        mov [micx], ax
        mov [micy], ax
        mov [micx2], ax
        mov [micy2], ax
        mov [events], ax
        mov [page_no], ax
        mov [tc_type], ax
        mov [hotx], ax
        mov [hoty], ax
        mov word [tc_and], 0FFFFh
        mov word [tc_xor], 7700h
        mov word [ratx], 8
        mov word [raty], 16
        mov word [thresh], 64
        mov si, arrow_and
        mov di, gc_and
        mov cx, 32
        rep movsw
        jmp unlock_cur

; new_mode: the screen's size and the kind of cursor of the video mode
new_mode:
        push es
        mov ax, 40h
        mov es, ax
        mov al, [es:49h]
        and al, 7Fh
        mov [mode], al
        mov bx, 639                     ; text modes: 8 a row
        mov cl, K_TEXT
        mov dl, 25
        cmp al, 7
        ja .gr
        cmp al, 4
        jb .rows
        cmp al, 7
        je .rows
        mov dx, 199
        mov cl, K_CGA2
        cmp al, 6
        jne .set
        mov cl, K_CGA1
        jmp .set
.rows:  mov dl, [es:84h]                ; (rows less one: EGA and later)
        inc dl
        cmp dl, 25
        jae .r1
        mov dl, 25
.r1:    mov al, 8
        mul dl
        mov dx, ax
        dec dx
        jmp .set
.gr:    mov dx, 199
        mov cl, K_256
        cmp al, 13h
        je .set
        mov cl, K_PLANE
        cmp al, 0Dh
        jb .none
        cmp al, 0Eh
        jbe .set
        mov dx, 349
        cmp al, 10h
        jbe .set
        mov dx, 479
        cmp al, 12h
        jbe .set
.none:  mov cl, K_NONE
.set:   mov [kind], cl
        mov [scrx], bx
        mov [scry], dx
        pop es
        ret

; full: the whole screen the range, the pointer in the middle
full:   mov bx, [scrx]
        mov dx, [scry]
        mov [maxx], bx
        mov [maxy], dx
        xor ax, ax
        mov [minx], ax
        mov [miny], ax
        mov [fracx], ax
        mov [fracy], ax
        mov [restx], ax
        mov [resty], ax
        inc bx
        shr bx, 1
        mov [posx], bx
        inc dx
        shr dx, 1
        mov [posy], dx
        ret

; 0001h, 0002h: show, hide (counted)
f01:    call lock_cur
        mov byte [excl], 0
        cmp word [hidden], 0
        je .d
        dec word [hidden]
        jnz .d
        call draw
.d:     jmp unlock_cur
f02:    call lock_cur
        call hide1
        jmp unlock_cur
hide1:  call erase
        inc word [hidden]
        ret

; 0003h: the buttons and the place
f03:    pushf
        cli
        mov al, [buttons]
        xor ah, ah
        mov [bp+R_BX], ax
        call where
        popf
        mov [bp+R_CX], cx
        mov [bp+R_DX], dx
        ret

; where: CX, DX = the place as programs get it: a text cell's corner, in 320
; pixel modes an even column
where:  mov cx, [posx]
        mov dx, [posy]
grid:   cmp byte [kind], K_TEXT
        jne .g
        and dx, 0FFF8h
        and cx, 0FFF8h
        cmp byte [mode], 1
        ja .r
        and cx, 0FFF0h
.r:     ret
.g:     cmp byte [mode], 13h
        je .e
        cmp byte [mode], 0Dh
        je .e
        cmp byte [kind], K_CGA2
        jne .r
.e:     and cl, 0FEh
        ret

; 0004h: put it there
f04:    call lock_cur
        pushf
        cli
        mov cx, [bp+R_CX]
        mov dx, [bp+R_DX]
        call clip
        mov [posx], cx
        mov [posy], dx
        mov word [fracx], 0
        mov word [fracy], 0
        popf
        call redraw
        jmp unlock_cur

; clip: CX, DX into the range
clip:   cmp cx, [minx]
        jge .a
        mov cx, [minx]
.a:     cmp cx, [maxx]
        jle .b
        mov cx, [maxx]
.b:     cmp dx, [miny]
        jge .c
        mov dx, [miny]
.c:     cmp dx, [maxy]
        jle .d
        mov dx, [maxy]
.d:     ret

; 0005h, 0006h: button BX pressed, let go: AX the buttons, BX how often since
; asked, CX and DX where last
f05:    mov si, presses
        jmp pr
f06:    mov si, releases
pr:     mov bx, [bp+R_BX]
        cmp bx, 2
        jbe .ok
        xor bx, bx
.ok:    shl bx, 1
        pushf
        cli
        mov al, [buttons]
        xor ah, ah
        mov [bp+R_AX], ax
        xor ax, ax
        xchg ax, [si+bx]
        mov [bp+R_BX], ax
        mov cx, [si+bx+6]
        mov dx, [si+bx+12]
        popf
        call grid
        mov [bp+R_CX], cx
        mov [bp+R_DX], dx
        ret

; 0007h, 0008h: the range across and down
f07:    mov di, minx
        jmp rng
f08:    mov di, miny
rng:    call lock_cur
        mov ax, [bp+R_CX]
        mov bx, [bp+R_DX]
        cmp ax, bx
        jle .o
        xchg ax, bx
.o:     pushf
        cli
        mov [di], ax
        mov [di+2], bx
        mov cx, [posx]
        mov dx, [posy]
        call clip
        mov [posx], cx
        mov [posy], dx
        popf
        call redraw
        jmp unlock_cur

; 0009h: the graphics cursor: BX, CX the hot spot, ES:DX the two masks
f09:    call lock_cur
        call erase
        mov ax, [bp+R_BX]
        mov [hotx], ax
        mov ax, [bp+R_CX]
        mov [hoty], ax
        mov si, [bp+R_DX]
        push ds
        pop es
        push ds
        mov ds, [bp+R_ES]
        mov di, gc_and
        mov cx, 32
        rep movsw
        pop ds
        call draw
        jmp unlock_cur

; 000Ah: the text cursor: BX 0 the masks CX, DX; 1 the hardware's lines CX-DX
f0a:    call lock_cur
        call erase
        mov ax, [bp+R_BX]
        and ax, 1
        mov [tc_type], ax
        mov cx, [bp+R_CX]
        mov dx, [bp+R_DX]
        mov [tc_and], cx
        mov [tc_xor], dx
        or ax, ax
        jz .s
        mov ch, cl
        mov cl, dl
        mov ah, 1
        call bios10
.s:     call draw
        jmp unlock_cur

bios10: pushf
        call far [cs:old_10]
        ret

; 000Bh: mickeys since asked
f0b:    pushf
        cli
        xor ax, ax
        xchg ax, [micx]
        mov [bp+R_CX], ax
        xor ax, ax
        xchg ax, [micy]
        popf
        mov [bp+R_DX], ax
        ret

; 000Ch: the program's handler: CX what for, ES:DX. 0014h: the one before back
f0c:    pushf
        cli
        mov ax, [bp+R_CX]
        mov [u_mask], ax
        mov ax, [bp+R_DX]
        mov [u_off], ax
        mov ax, [bp+R_ES]
        mov [u_seg], ax
        popf
        ret
f14:    pushf
        cli
        mov ax, [bp+R_CX]
        xchg ax, [u_mask]
        mov [bp+R_CX], ax
        mov ax, [bp+R_DX]
        xchg ax, [u_off]
        mov [bp+R_DX], ax
        mov ax, [bp+R_ES]
        xchg ax, [u_seg]
        mov [bp+R_ES], ax
        popf
        ret

; 000Fh: mickeys for 8 pixels
f0f:    mov ax, [bp+R_CX]
        mov dx, [bp+R_DX]
        or ax, ax
        jz .n
        mov [ratx], ax
.n:     or dx, dx
        jz .m
        mov [raty], dx
.m:     ret

; 0010h: hidden while it is in CX, DX - SI, DI, until shown again
f10:    call lock_cur
        mov ax, [bp+R_CX]
        mov [exc_x0], ax
        mov ax, [bp+R_DX]
        mov [exc_y0], ax
        mov ax, [bp+R_SI]
        mov [exc_x1], ax
        mov ax, [bp+R_DI]
        mov [exc_y1], ax
        mov byte [excl], 1
        call exclude
        jmp unlock_cur

; exclude: hides it if it has come into the region
exclude:
        cmp byte [excl], 0
        je .n
        mov ax, [posx]
        cmp ax, [exc_x0]
        jl .n
        cmp ax, [exc_x1]
        jg .n
        mov ax, [posy]
        cmp ax, [exc_y0]
        jl .n
        cmp ax, [exc_y1]
        jg .n
        mov byte [excl], 0
        call hide1
.n:     ret

; 0013h: the double speed's threshold, 0 the usual
f13:    mov ax, [bp+R_DX]
        or ax, ax
        jnz .s
        mov ax, 64
.s:     mov [thresh], ax
        ret

; 0015h-0017h: the state's size, saved to ES:DX, restored from it
f15:    mov word [bp+R_BX], ST_SIZE
        ret
f16:    call lock_cur
        mov es, [bp+R_ES]
        mov di, [bp+R_DX]
        mov si, st_start
        mov cx, ST_SIZE
        pushf
        cli
        rep movsb
        popf
        jmp unlock_cur
f17:    call lock_cur
        call erase
        push ds
        pop es
        mov si, [bp+R_DX]
        mov di, st_start
        mov cx, ST_SIZE
        pushf
        cli
        push ds
        mov ds, [bp+R_ES]
        rep movsb
        pop ds
        popf
        call draw
        jmp unlock_cur

; 0018h: a handler for events with shift keys held: CX bits 0-4 the events, 5
; Shift, 6 Ctrl, 7 Alt; one of three, by its keys. 0019h: the one with CX's keys
f18:    mov cx, [bp+R_CX]
        test cl, 0E0h
        jz .bad
        call alt_find
        jc .new
        test cl, 1Fh                    ; no events: taken away
        jnz .set
        mov word [alt_m+bx], 0
        ret
.new:   xor bx, bx
.f:     cmp word [alt_m+bx], 0
        je .set
        add bx, 2
        cmp bx, 6
        jb .f
.bad:   mov word [bp+R_AX], 0FFFFh
        ret
.set:   pushf
        cli
        xor ch, ch
        mov [alt_m+bx], cx
        mov ax, [bp+R_DX]
        mov [alt_o+bx], ax
        mov ax, [bp+R_ES]
        mov [alt_s+bx], ax
        popf
        ret
f19:    mov cx, [bp+R_CX]
        call alt_find
        jc .no
        mov ax, [alt_m+bx]
        mov [bp+R_CX], ax
        mov ax, [alt_o+bx]
        mov [bp+R_DX], ax
        mov ax, [alt_s+bx]
        mov [bp+R_BX], ax
        ret
        ; (none: AX FFFFh)
.no:    mov word [bp+R_AX], 0FFFFh
        xor ax, ax
        mov [bp+R_CX], ax
        mov [bp+R_BX], ax
        mov [bp+R_DX], ax
        ret
; alt_find: BX = the alternate handler with CL's shift keys; CF none
alt_find:
        xor bx, bx
.l:     mov ax, [alt_m+bx]
        or ax, ax
        jz .n
        xor al, cl
        test al, 0E0h
        jz .y
.n:     add bx, 2
        cmp bx, 6
        jb .l
        stc
        ret
.y:     clc
        ret

; 001Ah, 001Bh: the sensitivity, 1-100 (50: a mickey is a mickey)
f1a:    mov ax, [bp+R_BX]
        call .c
        mov [sensx], ax
        mov ax, [bp+R_CX]
        call .c
        mov [sensy], ax
        mov ax, [bp+R_DX]
        call .c
        mov [senst], ax
        ret
.c:     cmp ax, 100
        jbe .r
        mov ax, 100
.r:     ret
f1b:    mov ax, [sensx]
        mov [bp+R_BX], ax
        mov ax, [sensy]
        mov [bp+R_CX], ax
        mov ax, [senst]
        mov [bp+R_DX], ax
        ret

; 001Dh, 001Eh: the display page of the cursor
f1d:    call lock_cur
        call erase
        mov ax, [bp+R_BX]
        mov [page_no], ax
        call draw
        jmp unlock_cur
f1e:    mov ax, [page_no]
        mov [bp+R_BX], ax
        ret

; 001Fh, 0020h: off (ES:BX = INT 33h's vector before the driver) and on
f1f:    call lock_cur
        call erase
        mov word [hidden], 1
        mov byte [disabled], 1
        mov ax, [old_33]
        mov [bp+R_BX], ax
        mov ax, [old_33+2]
        mov [bp+R_ES], ax
        call hw_off
        jmp unlock_cur
f20:    mov byte [disabled], 0
        mov word [bp+R_AX], 0FFFFh
        jmp hw_on

; 0023h: the language (0 English); 0024h: the version, the mouse, its IRQ
f23:    mov word [bp+R_BX], 0
        ret
f24:    mov word [bp+R_BX], VERSION
        mov ch, [hw_type]
        mov cl, 0
        cmp ch, 4
        je .p
        mov cl, [irq_no]
.p:     mov [bp+R_CX], cx
        ret
; 0025h: about the driver: AX bit 15 set: a .COM file; bits 12-13 the cursor
f25:    mov ax, 0
        cmp byte [kind], K_TEXT
        jne .g
        mov ax, [tc_type]
        shl ax, 12
        jmp .s
.g:     mov ax, 2000h
.s:     or ax, 0100h                    ; one display kind built in
        mov [bp+R_AX], ax
        xor ax, ax
        mov [bp+R_BX], ax
        mov [bp+R_CX], ax
        mov [bp+R_DX], ax
        ret
; 0026h: the screen's own range; 0027h: the masks and the mickeys
f26:    mov al, [disabled]
        xor ah, ah
        mov [bp+R_BX], ax
        mov ax, [scrx]
        mov [bp+R_CX], ax
        mov ax, [scry]
        mov [bp+R_DX], ax
        ret
f27:    mov ax, [tc_and]
        mov [bp+R_AX], ax
        mov ax, [tc_xor]
        mov [bp+R_BX], ax
        jmp f0b
; 002Ah: how hidden, the hot spot, the mouse
f2a:    mov ax, [hidden]
        neg al
        xor ah, ah
        mov [bp+R_AX], ax
        mov ax, [hotx]
        mov [bp+R_BX], ax
        mov ax, [hoty]
        mov [bp+R_CX], ax
        mov al, [hw_type]
        xor ah, ah
        mov [bp+R_DX], ax
        ret
; 0031h: the range of now
f31:    mov ax, [minx]
        mov [bp+R_AX], ax
        mov ax, [miny]
        mov [bp+R_BX], ax
        mov ax, [maxx]
        mov [bp+R_CX], ax
        mov ax, [maxy]
        mov [bp+R_DX], ax
        ret
; 0032h: which of 0025h-0034h there are, bit 15 the first
f32:    mov word [bp+R_AX], 1110010000001100b
        xor ax, ax
        mov [bp+R_BX], ax
        mov [bp+R_CX], ax
        mov [bp+R_DX], ax
        ret

; ---------------------------------------------------------------------------
; the cursor. lock_cur and unlock_cur around everything that touches it: the
; interrupt leaves it alone meanwhile, and unlock_cur makes up for that
lock_cur:
        inc byte [busy]
        ret
unlock_cur:
.a:     cmp byte [busy], 1
        jne .d
        cmp byte [late], 0
        je .d
        mov byte [late], 0
        call redraw
        jmp .a
.d:     dec byte [busy]
        ret

redraw: call erase
        call exclude
        jmp draw

; erase: what was under it back
erase:  cmp byte [drawn], 0
        je .r
        mov byte [drawn], 0
        pusha
        push es
        cmp byte [at_kind], K_TEXT
        jne .g
        les di, [at_off]
        mov ax, [at_cell]
        cmp [es:di], ax                 ; (written over since: left)
        jne .x
        mov ax, [under]
        mov [es:di], ax
        jmp .x
.g:     mov al, 1
        call gfx
.x:     pop es
        popa
.r:     ret

; draw: if it is shown
draw:   cmp word [hidden], 0
        jne .r
        cmp byte [windowed], 0
        jne .r
        cmp byte [disabled], 0
        jne .r
        cmp byte [drawn], 0
        jne .r
        pusha
        push es
        mov al, [kind]
        mov [at_kind], al
        cmp al, K_NONE
        je .x
        cmp al, K_TEXT
        jne .g
        call text
        jmp .x
.g:     xor al, al
        call gfx
        mov byte [drawn], 1
.x:     pop es
        popa
.r:     ret

; text: the cell's character and colours through the masks, or the hardware's
; cursor put there
text:   mov ax, 40h
        mov es, ax
        mov bx, [es:4Ah]                ; columns
        mov ax, [posy]
        shr ax, 3
        mul bx
        mov cx, [posx]
        shr cx, 3
        cmp bx, 40
        ja .w
        shr cx, 1
.w:     add ax, cx
        shl ax, 1
        mov cx, ax
        mov ax, [page_no]               ; the page's start
        mul word [es:4Ch]
        add ax, cx
        mov di, ax
        cmp word [tc_type], 0
        jne .hw
        mov ax, 0B800h
        cmp byte [mode], 7
        jne .c
        mov ax, 0B000h
.c:     mov es, ax
        mov [at_off], di
        mov [at_seg], es
        mov ax, [es:di]
        mov [under], ax
        and ax, [tc_and]
        xor ax, [tc_xor]
        mov [es:di], ax
        mov [at_cell], ax
        mov byte [drawn], 1
        ret
.hw:    shr di, 1
        mov dx, [es:63h]                ; the CRT controller
        mov bx, di
        mov al, 0Eh
        mov ah, bh
        out dx, ax
        mov al, 0Fh
        mov ah, bl
        out dx, ax
        ret

; gfx: the graphics cursor drawn (AL 0: what is under it kept) or taken back
; (AL 1). A line of it is at_n bytes in each plane
gfx:    push bp
        mov bp, sp
        push ax                         ; [bp-2] AL
        push word 0                     ; [bp-4] the line
        push word under                 ; [bp-6] where in it
        push word 0                     ; [bp-8] bytes a line of the screen
        push word 0                     ; [bp-10] pixels to the right in the first byte
        or al, al
        jnz .placed
        mov ax, [posy]
        sub ax, [hoty]
        mov [at_y], ax
        mov ax, [page_no]
        mov [at_page], ax
.placed:
        mov ax, [posx]
        mov cl, [at_kind]
        cmp cl, K_CGA2
        je .half
        cmp cl, K_256
        je .half
        cmp byte [mode], 0Dh
        jne .full
.half:  sar ax, 1
.full:  sub ax, [hotx]
        cmp byte [bp-2], 0
        jne .regs
        ; its left byte, the bits right of it, how many bytes
        mov bx, ax
        cmp cl, K_256
        jne .p2
        mov byte [at_n], 16
        jmp .pl
.p2:    cmp cl, K_CGA2
        jne .p1
        and bx, 3
        mov byte [at_n], 5
        sar ax, 2
        jmp .ps
.p1:    and bx, 7
        mov byte [at_n], 3
        sar ax, 3
.ps:    mov [bp-10], bx
.pl:    mov [at_x], ax
.regs:  cmp byte [at_kind], K_PLANE
        jne .line
        call planes_on
.line:  ; ES:DI = the line's first byte
        mov bx, [at_y]
        add bx, [bp-4]
        js near .next
        cmp bx, [scry]
        ja near .next
        mov al, [at_kind]
        cmp al, K_256
        je .a256
        cmp al, K_PLANE
        je .apl
        mov ax, 0B800h                  ; CGA: odd lines 2000h up
        mov es, ax
        mov ax, bx
        shr ax, 1
        mov cx, 80
        mov [bp-8], cx
        mul cx
        test bl, 1
        jz .ad
        add ax, 2000h
        jmp .ad
.apl:   mov ax, 0A000h
        mov es, ax
        mov cx, 80
        cmp byte [mode], 0Dh
        jne .a80
        mov cx, 40
.a80:   mov [bp-8], cx
        mov ax, bx
        mul cx
        push ax
        push ds
        mov ax, 40h
        mov ds, ax
        mov ax, [4Ch]
        pop ds
        mul word [at_page]
        mov dx, ax
        pop ax
        add ax, dx
        jmp .ad
.a256:  mov ax, 0A000h
        mov es, ax
        mov cx, 320
        mov [bp-8], cx
        mov ax, bx
        mul cx
.ad:    mov di, ax
        add di, [at_x]
        cmp byte [bp-2], 0
        jne .planes
        call rowmask
.planes:
        mov ch, 1                       ; planes, each
        cmp byte [at_kind], K_PLANE
        jne .pn
        mov ch, 4
        cmp byte [mode], 11h
        jne .pn
        mov ch, 1
.pn:    mov cl, 0
.plane: cmp byte [at_kind], K_PLANE
        jne .bytes
        push cx
        mov dx, 3CEh                    ; read plane CL, write it alone
        mov al, 4
        mov ah, cl
        out dx, ax
        mov dx, 3C4h
        mov ax, 0102h
        shl ah, cl
        out dx, ax
        pop cx
.bytes: xor bx, bx
.byte:  mov ax, [at_x]                  ; on the screen?
        add ax, bx
        js .skip
        cmp ax, [bp-8]
        jae .skip
        mov si, [bp-6]
        cmp byte [bp-2], 0
        jne .back
        mov al, [es:di+bx]
        mov [si], al
        and al, [r_and+bx]
        xor al, [r_xor+bx]
        mov [es:di+bx], al
        jmp .skip
.back:  mov al, [si]
        mov [es:di+bx], al
.skip:  inc word [bp-6]
        inc bx
        cmp bl, [at_n]
        jb .byte
        inc cl
        cmp cl, ch
        jb .plane
.next:  inc word [bp-4]
        cmp word [bp-4], 16
        jb near .line
        cmp byte [at_kind], K_PLANE
        jne .done
        call planes_off
.done:  mov sp, bp
        pop bp
        ret

; rowmask (from gfx: BP its frame): the two masks of the line, moved to the
; right bit, into r_and and r_xor
rowmask:
        pusha
        mov si, [bp-4]
        shl si, 1
        mov dx, [gc_and+si]
        not dx                          ; (1: the cursor's)
        mov bx, [gc_xor+si]
        cmp byte [at_kind], K_256
        je .p8
        cmp byte [at_kind], K_CGA2
        je .p2
        mov cl, [bp-10]                 ; 1 bit a pixel: three bytes
        xor al, al
        mov ah, dl
        shr ax, cl                      ; the low byte's part
        mov [r_and+2], al
        shr dx, cl
        mov [r_and+1], dl
        mov [r_and], dh
        xor al, al
        mov ah, bl
        shr ax, cl
        mov [r_xor+2], al
        shr bx, cl
        mov [r_xor+1], bl
        mov [r_xor], bh
        mov cx, 3
        jmp .inv
.p2:    ; 2 bits a pixel: a bit twice, 4 bytes, then to the right
        mov ax, dx
        mov di, r_and
        call .dbl
        mov ax, bx
        mov di, r_xor
        call .dbl
        mov cx, 5
        jmp .inv
.p8:    xor di, di
.b8:    shl dx, 1
        sbb al, al
        mov [r_and+di], al
        shl bx, 1
        sbb al, al
        and al, 0Fh                     ; (white)
        mov [r_xor+di], al
        inc di
        cmp di, 16
        jb .b8
        mov cx, 16
.inv:   mov di, r_and
.i:     not byte [di]
        inc di
        loop .i
        popa
        ret
.dbl:   mov cx, 16                      ; AX -> DI: 5 bytes
        xor si, si                      ; SI:DX = the 32 bits
        xor dx, dx
.d1:    shl dx, 1
        rcl si, 1
        shl dx, 1
        rcl si, 1
        shl ax, 1
        jnc .d0
        or dl, 3
.d0:    loop .d1
        xor ax, ax
        mov cx, [bp-10]
        shl cx, 1
        jcxz .d3
.d2:    shr si, 1
        rcr dx, 1
        rcr al, 1
        loop .d2
.d3:    mov [di+4], al
        mov [di+3], dl
        mov [di+2], dh
        mov ax, si
        mov [di+1], al
        mov [di], ah
        ret

; planes_on, planes_off: the graphics controller made ready for plain bytes
; (write mode 0, every bit) and put back as the program had it
planes_on:
        pusha
        mov dx, 3CEh
        xor bx, bx
.s:     mov al, bl
        out dx, al
        inc dx
        in al, dx
        dec dx
        mov [gr_sv+bx], al
        inc bx
        cmp bl, 9
        jb .s
        mov dx, 3C4h
        mov al, 2
        out dx, al
        inc dx
        in al, dx
        mov [sq_sv], al
        mov dx, 3CEh
        mov ax, 0001h                   ; no set/reset
        out dx, ax
        mov ax, 0003h
        out dx, ax
        mov al, 5
        mov ah, [gr_sv+5]
        and ah, 0F4h                    ; write mode 0, read mode 0
        out dx, ax
        mov ax, 0FF08h
        out dx, ax
        popa
        ret
planes_off:
        pusha
        mov dx, 3CEh
        xor bx, bx
.s:     mov al, bl
        mov ah, [gr_sv+bx]
        out dx, ax
        inc bx
        cmp bl, 9
        jb .s
        mov dx, 3C4h
        mov al, 2
        mov ah, [sq_sv]
        out dx, ax
        popa
        ret

; ---------------------------------------------------------------------------
; the mouse's interrupt: a byte. PS/2: from the 8042, if it is the mouse's;
; else the interrupt was someone else's
irq_ps2:
        push ax
        in al, 64h
        and al, 21h
        cmp al, 21h
        je .ours
        pop ax
        jmp far [cs:old_irq]
.ours:  in al, 60h
        pusha
        push ds
        push es
        push cs
        pop ds
        cld
        call tick_sync
        mov bl, [pk_n]
        xor bh, bh
        or bl, bl
        jnz .put
        test al, 08h                    ; a packet's first byte has this
        jz .eoi
.put:   mov [pk+bx], al
        inc bl
        mov [pk_n], bl
        cmp bl, 3
        jb .eoi
        mov byte [pk_n], 0
        mov al, 20h                     ; the next byte may come
        out 0A0h, al
        out 20h, al
        mov dl, [pk]
        mov al, [pk+1]
        xor ah, ah
        test dl, 10h
        jz .x
        dec ah
.x:     test dl, 40h                    ; too far to count
        jz .x1
        xor ax, ax
.x1:    mov bx, ax
        mov al, [pk+2]
        xor ah, ah
        test dl, 20h
        jz .y
        dec ah
.y:     test dl, 80h
        jz .y1
        xor ax, ax
.y1:    neg ax                          ; (up is positive there)
        jmp moved
.eoi:   mov al, 20h
        out 0A0h, al
        out 20h, al
irq_out:
        pop es
        pop ds
        popa
        pop ax
        iret

; tick_sync: a packet broken off is forgotten when a byte comes much later
tick_sync:
        push ax
        push es
        mov ax, 40h
        mov es, ax
        mov al, [es:6Ch]
        mov ah, al
        sub al, [pk_tick]
        mov [pk_tick], ah
        cmp al, 2
        pop es
        pop ax
        jbe .r
        mov byte [pk_n], 0
.r:     ret

; a serial mouse: 1LRYYXXX's three bytes of seven bits, bit 6 the first's; a
; fourth with 20h is Logitech's middle button
irq_ser:
        push ax
        pusha
        push ds
        push es
        push cs
        pop ds
        cld
        mov dx, [com_port]
        add dx, 5
        in al, dx
        test al, 1
        mov dx, [com_port]
        in al, dx
        mov ah, al
        mov al, 20h
        out 20h, al
        jz .none
        mov al, ah
        test al, 40h
        jz .more
        mov [pk], al
        mov byte [pk_n], 1
.none:  jmp irq_out
.more:  mov bl, [pk_n]
        xor bh, bh
        cmp bl, 1
        je .b
        cmp bl, 2
        je .b
        cmp bl, 3
        jne .none
        mov byte [pk_n], 0              ; the fourth: the middle button
        mov [pk+3], al
        xor bx, bx
        xor ax, ax
        jmp moved
.b:     mov [pk+bx], al
        inc byte [pk_n]
        cmp bl, 2
        jne .none
        mov dl, [pk]
        mov al, dl
        shl al, 6
        mov bl, [pk+1]
        and bl, 3Fh
        or al, bl
        cbw
        mov bx, ax
        mov al, dl
        shl al, 4
        and al, 0C0h
        mov dh, [pk+2]
        and dh, 3Fh
        or al, dh
        cbw
        ; falls into moved

; moved: BX, AX = mickeys right and down, the packet in pk; interrupts off, the
; interrupt ended at the controller
moved:  cmp byte [disabled], 0
        jne near irq_out
        mov dx, ax
        xor si, si                      ; SI = what happened
        mov ax, bx
        or ax, dx
        jz .btn
        mov ax, bx
        mov di, [sensx]
        call sense
        mov bx, ax
        mov ax, dx
        mov di, [sensy]
        call sense
        mov dx, ax
        call faster
        add [micx], bx
        add [micy], dx
        add [micx2], bx
        add [micy2], dx
        push dx
        mov ax, bx
        mov bx, [ratx]
        mov di, fracx
        call steps
        mov cx, [posx]
        add cx, ax
        pop ax
        push cx
        mov bx, [raty]
        mov di, fracy
        call steps
        mov dx, [posy]
        add dx, ax
        pop cx
        call clip
        or si, EV_MOVE                  ; (at the edge too)
        mov [posx], cx
        mov [posy], dx
.btn:   mov al, [pk]                    ; the buttons from the packet
        cmp byte [hw_type], 4
        jne .ser
        and al, 7
        mov cl, al
        jmp .have
.ser:   mov cl, [buttons]
        cmp byte [pk_n], 3              ; three bytes: left and right
        jne .fourth
        and cl, 4
        test al, 20h
        jz .s1
        or cl, 1
.s1:    test al, 10h
        jz .have
        or cl, 2
        jmp .have
.fourth:
        and cl, 3
        test byte [pk+3], 20h
        jz .have
        or cl, 4
.have:  mov ch, [buttons]
        mov [buttons], cl
        xor ch, cl                      ; the ones that changed
        xor bx, bx
        mov ax, EV_LDN
.b:     test ch, 1
        jz .nb
        mov di, presses
        test cl, 1
        jnz .dn
        shl ax, 1
        mov di, releases
        or si, ax
        shr ax, 1
        jmp .cnt
.dn:    or si, ax
.cnt:   inc word [di+bx]
        mov dx, [posx]
        mov [di+bx+6], dx
        mov dx, [posy]
        mov [di+bx+12], dx
.nb:    shr cx, 1                       ; (CH's bit goes into CL's bit 7: masked)
        and cl, 7Fh
        shl ax, 2
        add bx, 2
        cmp bx, 6
        jb .b
        or si, si
        jz near irq_out
        or [events], si
        ; the cursor, unless it is being worked on
        test si, EV_MOVE
        jz .user
        cmp byte [busy], 0
        je .cur
        mov byte [late], 1
        jmp .user
.cur:   inc byte [busy]
        sti
        call redraw
        cli
        call unlock_cur
.user:  call tell
        jmp irq_out

; sense: AX mickeys at the sensitivity DI: 50 as they are
sense:  cmp di, 50
        je .r
        push dx
        imul di
        push bx
        mov bx, 50
        idiv bx
        pop bx
        pop dx
.r:     ret

; faster: BX, DX further the quicker the mouse moves: the larger of the two, M,
; gives the factor in quarters: up to 8 mickeys a packet 4 (as they are), up to
; 11 5, up to 17 M/4 + 3, up to 21 8, above M/4 + 4, at most 16 (what Mouse
; 8.20 was seen to do with single packets, tests/mousecom.sh). 0013h's
; threshold moves where it begins: 64 is 8 a packet
faster: push ax
        push cx
        mov ax, bx
        or ax, ax
        jns .a
        neg ax
.a:     mov cx, dx
        or cx, cx
        jns .b
        neg cx
.b:     cmp ax, cx
        jae .c
        mov ax, cx
.c:     mov cx, ax
        shl cx, 3
        cmp cx, [thresh]
        jbe .r
        mov cx, 5
        cmp ax, 12
        jb .q
        cmp ax, 18
        jb .m3
        mov cx, 8
        cmp ax, 22
        jb .q
        shr ax, 2
        add ax, 4
        mov cx, ax
        cmp cx, 16
        jbe .q
        mov cx, 16
        jmp .q
.m3:    shr ax, 2
        add ax, 3
        mov cx, ax
.q:     mov ax, bx
        mov bx, restx
        call .mul
        push ax
        mov ax, dx
        mov bx, resty
        call .mul
        mov dx, ax
        pop bx
.r:     pop cx
        pop ax
        ret
.mul:   push dx                         ; AX = (AX * CX + [BX]) / 4, the rest kept
        imul cx
        add ax, [bx]
        mov dx, ax
        and dx, 3
        mov [bx], dx
        sar ax, 2
        pop dx
        ret

; steps: AX mickeys -> pixels at BX mickeys for 8, the rest kept in [DI]
steps:  push dx
        push cx
        shl ax, 3
        add ax, [di]
        cwd
        idiv bx
        mov [di], dx
        pop cx
        pop dx
        ret

; tell: the program's handler, for what it asked: AX what happened, BX the
; buttons, CX and DX where, SI and DI the mickeys, DS the driver's. It runs on
; the driver's stack with interrupts on; what happens meanwhile is told after
tell:   cmp byte [in_user], 0
        je .go
        mov byte [again], 1
        ret
.go:    mov byte [again], 0
        xor ax, ax
        xchg ax, [events]
        push ax
        call pick                       ; [handler], AX = its events
        mov [handler_ax], ax
        pop cx
        or ax, ax
        jz .n
        mov byte [in_user], 1
        mov [usr_ss], ss
        mov [usr_sp], sp
        mov ax, cs
        mov ss, ax
        mov sp, ustack
        mov bl, [buttons]
        xor bh, bh
        call where
        mov si, [micx2]
        mov di, [micy2]
        mov ax, [handler_ax]
        sti
        call far [handler]
        cli
        cld
        push cs
        pop ds
        mov ss, [usr_ss]
        mov sp, [usr_sp]
        mov byte [in_user], 0
        cmp byte [again], 0
        jne .go
.n:     ret

; pick: AX = the events: the handler they are for: an alternate one whose
; shift keys are held, else 000Ch's. AX = its events, 0 none
pick:   push es
        mov dx, ax
        mov ax, 40h
        mov es, ax
        mov cl, [es:17h]                ; 3 Shift, 4 Ctrl, 8 Alt
        pop es
        xor ch, ch
        test cl, 3
        jz .c
        or ch, 20h
.c:     test cl, 4
        jz .a
        or ch, 40h
.a:     test cl, 8
        jz .k
        or ch, 80h
.k:     or ch, ch
        jz .plain
        xor bx, bx
.l:     mov ax, [alt_m+bx]
        mov cl, al
        and cl, 0E0h
        cmp cl, ch
        jne .n
        and al, 1Fh
        and al, dl
        jz .n
        xor ah, ah
        mov cx, [alt_o+bx]
        mov [handler], cx
        mov cx, [alt_s+bx]
        mov [handler+2], cx
        ret
.n:     add bx, 2
        cmp bx, 6
        jb .l
.plain: mov ax, dx
        and ax, [u_mask]
        jz .r
        mov cx, [u_off]
        mov [handler], cx
        mov cx, [u_seg]
        mov [handler+2], cx
        or cx, [u_off]
        jnz .r
        xor ax, ax
.r:     ret

; ---------------------------------------------------------------------------
; INT 10h: a new video mode: the cursor is gone (place and range stay)
int10:  or ah, ah
        je .mode
        jmp far [cs:old_10]
.mode:  push ds
        push cs
        pop ds
        inc byte [busy]
        call erase
        pop ds
        pushf
        call far [cs:old_10]
        push ds
        push es
        pusha
        push cs
        pop ds
        mov byte [drawn], 0
        mov word [hidden], 1
        call new_mode
        mov byte [late], 0
        dec byte [busy]
        popa
        pop es
        pop ds
        iret

; INT 2Fh: Windows starts (1605h: the instance data into its list) and has
; ended (1606h: MOUSE.DRV has turned the mouse off)
int2f:  cmp ax, 1607h
        jne .o
        cmp bx, 000Ch                   ; (VMD's)
        je .vmd
.o:     cmp ax, 1605h
        je .start
        cmp ax, 1606h
        je .end
        jmp far [cs:old_2f]
; VMD as Windows starts: CX 0: does the driver see to its instance data itself?
; CX not 0: yes; CX 1: where is it told what the mouse does in a window: AX 0,
; DS:SI
.vmd:   cmp cx, 1
        je .where
        ja .chain
        inc cx
        iret
.where: push cs
        pop ds
        mov si, vmd_call
        xor ax, ax
        iret
.chain: jmp far [cs:old_2f]
.start: pushf
        call far [cs:old_2f]
        or cx, cx                       ; (someone does not want Windows)
        jnz .r
        mov [cs:sis_next], bx
        mov [cs:sis_next+2], es
        push cs
        pop es
        mov bx, sis
.r:     iret
.end:   pushf
        call far [cs:old_2f]
        test dl, 1                      ; (standard mode's end too)
        pusha
        push ds
        push es
        push cs
        pop ds
        mov byte [pk_n], 0
        cmp byte [disabled], 0
        jne .e
        call hw_on
.e:     pop es
        pop ds
        popa
        iret

; vmd_call: VMD calls it in a DOS box. AX 1: the mouse over the box's window:
; BX, CX the place, DX the buttons, SI what happened (EV_*); ends with RETF.
; AX 2: the box has gone into a window, or to the background: the screen shows
; Windows' pointer, not ours; AX 3: it is full screen; both end with IRET
vmd_call:
        cmp ax, 1
        je .event
        push ds
        push es
        pusha
        push cs
        pop ds
        cld
        cmp ax, 2
        je .away
        cmp ax, 3
        jne .i
        cmp byte [windowed], 0
        je .i
        mov byte [windowed], 0
        call lock_cur
        call draw
        call unlock_cur
        jmp .i
.away:  call lock_cur
        call erase
        mov byte [windowed], 1
        call unlock_cur
.i:     popa
        pop es
        pop ds
        iret
.event: pushf
        push ds
        push es
        pusha
        push cs
        pop ds
        cld
        cli
        cmp byte [disabled], 0
        jne near .e
        cmp byte [windowed], 0
        jne .w
        call lock_cur
        call erase
        mov byte [windowed], 1
        call unlock_cur
.w:     ; the mickeys that would have moved it there
        mov ax, bx
        sub ax, [posx]
        imul word [ratx]                ; (DX: the buttons are in the frame)
        sar ax, 3
        add [micx], ax
        add [micx2], ax
        mov ax, cx
        sub ax, [posy]
        imul word [raty]
        sar ax, 3
        add [micy], ax
        add [micy2], ax
        xchg cx, bx                     ; CX, DX = the place, in the program's
        mov dx, bx                      ; range (Mouse 8.20: also outside it)
        call clip
        mov [posx], cx
        mov [posy], dx
        xor ax, ax
        mov [fracx], ax
        mov [fracy], ax
        mov [restx], ax
        mov [resty], ax
        mov bp, sp                      ; (PUSHA: DX at +10)
        mov cl, [bp+10]
        and cl, 7
        mov ch, [buttons]
        mov [buttons], cl
        xor ch, cl                      ; changed without being told: told now
        and si, 7Fh
        or si, EV_MOVE
        xor bx, bx
        mov ax, EV_LDN
.b:     test ch, 1
        jz .c
        test cl, 1
        jz .u
        or si, ax
        jmp .c
.u:     shl ax, 1
        or si, ax
        shr ax, 1
.c:     mov di, presses
        test si, ax
        jz .c1
        call .count
.c1:    shl ax, 1
        mov di, releases
        test si, ax
        jz .c2
        call .count
.c2:    shl ax, 1
        shr cl, 1
        shr ch, 1
        add bx, 2
        cmp bx, 6
        jb .b
        or [events], si
        call tell
.e:     popa
        pop es
        pop ds
        popf
        retf
.count: inc word [di+bx]
        mov dx, [posx]
        mov [di+bx+6], dx
        mov dx, [posy]
        mov [di+bx+12], dx
        ret

; ---------------------------------------------------------------------------
; hw_on, hw_off: the mouse on (set up) and off. In a DOS box the mouse is
; Windows' and stays as it is. CF: hw_on found none
hw_on:  call in_windows
        jz .ok
        cmp byte [hw_type], 4
        jne ser_on
        mov ax, 0C205h                  ; packets of three bytes
        mov bh, 3
        int 15h
        jc .r
        mov ax, 0C201h                  ; reset
        int 15h
        jc .r
        cmp bh, 0
        stc
        jne .r
        mov ax, 0C203h                  ; 8 counts a millimetre
        mov bh, 3
        int 15h
        mov ax, 0C202h                  ; 100 a second
        mov bh, 5
        int 15h
        mov ax, 0C206h                  ; 1:1
        mov bh, 0
        int 15h
        push cs
        pop es
        mov bx, bios_h                  ; (a BIOS may want one before it
        mov ax, 0C207h                  ; turns the mouse on)
        int 15h
        mov byte [pk_n], 0
        mov ax, 0C200h
        mov bh, 1
        int 15h
        jc .r
.ok:    clc
.r:     ret
bios_h: retf

hw_off: call in_windows
        jz .r
        cmp byte [hw_type], 4
        jne ser_off
        mov ax, 0C200h
        mov bh, 0
        int 15h
.r:     ret

; in_windows: ZF set in a DOS box (386 Enhanced mode)
in_windows:
        mov ax, 1600h
        int 2Fh
        and al, 7Fh                     ; 0, 80h: no; 1, FFh: Windows/386 2.x
        jz .no
        xor al, al
        ret
.no:    or al, 1
        ret

ser_on: mov dx, [com_port]
        add dx, 3                       ; 1200 baud, 7 bits
        mov al, 80h
        out dx, al
        sub dx, 3
        mov al, 96
        out dx, al
        inc dx
        xor al, al
        out dx, al
        add dx, 2
        mov al, 2
        out dx, al
        inc dx                          ; no power: it starts anew
        mov al, 0
        out dx, al
        mov cx, 4
        call wait_ticks
        mov dx, [com_port]
        in al, dx
        add dx, 4
        mov al, 0Bh                     ; DTR, RTS, the interrupt let through
        out dx, al
        ; it says 'M'
        push es
        mov ax, 40h
        mov es, ax
        mov bx, [es:6Ch]
.w:     mov dx, [com_port]
        add dx, 5
        in al, dx
        test al, 1
        jz .n
        sub dx, 5
        in al, dx
        and al, 7Fh
        cmp al, 'M'
        je .yes
.n:     mov ax, [es:6Ch]
        sub ax, bx
        cmp ax, 9
        jb .w
        pop es
        stc
        ret
.yes:   pop es
        mov dx, [com_port]
        inc dx
        mov al, 1                       ; an interrupt a byte
        out dx, al
        mov byte [pk_n], 0
        mov cl, [irq_no]
        mov ah, 1
        shl ah, cl
        not ah
        pushf
        cli
        in al, 21h
        and al, ah
        out 21h, al
        popf
        clc
        ret
ser_off:
        mov dx, [com_port]
        inc dx
        xor al, al
        out dx, al
        ret

wait_ticks:                             ; CX of 55 ms
        push es
        mov ax, 40h
        mov es, ax
        sti
.l:     mov ax, [es:6Ch]
.s:     cmp ax, [es:6Ch]
        je .s
        loop .l
        pop es
        ret

resident_end:

; ---------------------------------------------------------------------------
; the command line, and staying resident
install:
        mov ax, cs
        mov ds, ax
        mov es, ax
        cld
        push sp                         ; an 8086 pushes SP less two
        pop ax
        cmp ax, sp
        mov dx, m_286
        jne near say_fail
        mov si, 81h
.arg:   lodsb
        cmp al, 0Dh
        je .go
        cmp al, ' '
        jbe .arg
        cmp al, '/'
        je .sw
        cmp al, '-'
        je .sw
        or al, 20h
        cmp al, 'o'
        jne .use
        lodsw
        or ax, 2020h
        cmp ax, 'ff'
        je near unload
.use:   mov dx, m_use
        jmp say_fail
.sw:    lodsb
        cmp al, '1'
        je .c1
        cmp al, '2'
        jne .use
.c1:    sub al, '0'
        mov [want], al
        jmp .arg
.go:    call find
        mov dx, m_twice
        jnc near say_fail
        cmp byte [want], 0
        jne .ser
        ; PS/2: the equipment list says so, or the BIOS answers
        mov byte [hw_type], 4
        call in_windows
        jnz .try
        int 11h
        test al, 4
        jnz .ps2
        jmp .ser
.try:   call hw_on
        jnc .ps2
.ser:   mov byte [hw_type], 2
        mov bl, [want]
        or bl, bl
        jz .one
        call .com
        jnc .found
        jmp .no
.one:   mov bl, 1
        call .com
        jnc .found
        mov bl, 2
        call .com
        jnc .found
.no:    mov dx, m_none
        jmp say_fail
.com:   push es                         ; COM BL: is a mouse there?
        mov ax, 40h
        mov es, ax
        xor bh, bh
        shl bx, 1
        mov ax, [es:bx-2]
        pop es
        mov [com_port], ax
        or ax, ax
        stc
        jz .cr
        mov ax, 040Ch
        cmp bl, 2
        je .ci
        mov ax, 030Bh
.ci:    mov [irq_no], ah
        mov [hw_vec], al
        call in_windows                 ; (Windows' port there)
        stc
        jz .cr
        call ser_on
.cr:    ret
.found: mov dx, m_ser
        mov word [new_irq], irq_ser
        jmp .hook
.ps2:   mov dx, m_ps2
        mov word [new_irq], irq_ps2
.hook:  mov [msg], dx
        mov [sis_inst+2], cs
        mov [instlist+2], cs
        call hw_off                     ; (nothing before it is all there)
        mov al, 33h
        mov dx, int33
        mov di, old_33
        call hook
        mov al, 10h
        mov dx, int10
        mov di, old_10
        call hook
        mov al, 2Fh
        mov dx, int2f
        mov di, old_2f
        call hook
        mov al, [hw_vec]
        mov dx, [new_irq]
        mov di, old_irq
        call hook
        call reset
        call hw_on
        mov ah, 9
        mov dx, [msg]
        int 21h
        mov es, [2Ch]                   ; the environment is not needed
        mov ah, 49h
        int 21h
        mov word [2Ch], 0
        mov dx, (resident_end - start + 100h + 15) / 16
        mov ax, 3100h
        int 21h

hook:   push ax
        mov ah, 35h
        int 21h
        mov [di], bx
        mov [di+2], es
        push ds
        pop es
        pop ax
        mov ah, 25h
        int 21h
        ret

; find: ES = the segment of the driver already there; CF none
find:   mov ax, 3533h
        int 21h
        mov ax, es
        or ax, ax
        jz .no
        cmp bx, int33
        jne .no
        mov si, sign
        mov di, si
        mov cx, 8
        repe cmpsb
        je .yes
.no:    push cs
        pop es
        stc
        ret
.yes:   clc
        ret

; MOUSE OFF
unload: call find
        mov dx, m_not
        jc say_fail
        ; everything still its own?
        mov [seg_there], es
        push ds
        xor ax, ax
        mov ds, ax
        mov cx, es
        mov al, [es:hw_vec]
        xor ah, ah
        shl ax, 2
        mov si, ax
        cmp [si+2], cx
        jne .no
        cmp [33h*4+2], cx
        jne .no
        cmp [10h*4+2], cx
        jne .no
        cmp [2Fh*4+2], cx
        jne .no
        pop ds
        mov ax, 1Fh                     ; the mouse off
        int 33h
        mov es, [seg_there]
        push ds
        xor ax, ax
        mov ds, ax
        cli
        mov ax, [es:old_33]
        mov [33h*4], ax
        mov ax, [es:old_33+2]
        mov [33h*4+2], ax
        mov ax, [es:old_10]
        mov [10h*4], ax
        mov ax, [es:old_10+2]
        mov [10h*4+2], ax
        mov ax, [es:old_2f]
        mov [2Fh*4], ax
        mov ax, [es:old_2f+2]
        mov [2Fh*4+2], ax
        mov ax, [es:old_irq]
        mov [si], ax
        mov ax, [es:old_irq+2]
        mov [si+2], ax
        sti
        pop ds
        mov ah, 49h
        int 21h
        mov dx, m_off
        mov ah, 9
        int 21h
        mov ax, 4C00h
        int 21h
.no:    pop ds
        mov dx, m_held
say_fail:
        push cs
        pop ds
        mov ah, 9
        int 21h
        mov ax, 4C01h
        int 21h

want            db 0
seg_there       dw 0
new_irq         dw 0
msg             dw 0
m_ps2           db 'w16 mouse driver: a PS/2 mouse.', 13, 10, '$'
m_ser           db 'w16 mouse driver: a serial mouse.', 13, 10, '$'
m_none          db 'w16 mouse driver: no mouse found.', 13, 10, '$'
m_twice         db 'w16 mouse driver: in memory already.', 13, 10, '$'
m_not           db 'w16 mouse driver: not in memory.', 13, 10, '$'
m_off           db 'w16 mouse driver: removed.', 13, 10, '$'
m_held          db 'w16 mouse driver: another program was loaded after it; remove that first.', 13, 10, '$'
m_286           db 'w16 mouse driver: it needs an 80286 or later processor.', 13, 10, '$'
m_use           db 'The mouse for DOS programs.', 13, 10, 13, 10
                db '  MOUSE        a PS/2 mouse, or a serial one', 13, 10
                db '  MOUSE /1     a serial mouse on COM1 (/2: COM2)', 13, 10
                db '  MOUSE OFF    out of memory again', 13, 10, '$'
