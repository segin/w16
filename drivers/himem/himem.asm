; himem.asm - HIMEM.SYS: extended memory for DOS, w16's own XMS 3.0 driver
; (Extended Memory Specification 3.0, Lotus, Intel, Microsoft, AST, 1991).
; ARCHITECTURE.md 12.51.
;
;   DEVICE=[path]HIMEM.SYS [/HMAMIN=0-63] [/NUMHANDLES=1-128] [/INT15=64-65535]
;          [/A20CONTROL:ON|OFF] [/MACHINE:name] [/VERBOSE]
;     name: 1 or AT (keyboard controller), 2 or PS2, 17 or FAST (port 92h),
;     BIOS (INT 15h AX=2400h, 2401h)
;
; An 80286 or better; what counts in 32 bits (functions 88h, 89h, 8Eh, 8Fh)
; a 386. All state is in the handle table and a few words; a function runs
; with interrupts off but for the copying, which lets them in every 2 KB.
; What it answers was compared with Windows 3.1's driver from outside
; (tests/dos/xmprobe.c, tests/himem.sh).
;
; Build: nasm -f bin -o HIMEM.SYS himem.asm

        bits 16
        cpu 286                         ; (386 instructions only where [is386] says so)
        org 0

CHUNK   equ 2048                        ; bytes copied with interrupts off
CHUNK15 equ 4000h                       ; the same by INT 15h AH=87h (the BIOS's choice)
MAXH    equ 128
ENTRY   equ 10

; an entry of the handle table: +0 state, +1 locks, +2 where, +6 how much (KB)
S_FREE  equ 1
S_USED  equ 2
S_NONE  equ 4                           ; the entry is not in use

        dd -1
        dw 8000h
        dw strategy, interrupt
        db 'XMSXXXX0'

reqptr  dw 0, 0

strategy:
        mov [cs:reqptr], bx
        mov [cs:reqptr + 2], es
        retf

interrupt:
        push es
        push bx
        les bx, [cs:reqptr]
        cmp byte [es:bx + 2], 0
        jne .other
.init:  jmp near do_init                ; (no longer once it has run)
.other: mov word [es:bx + 3], 8103h
        pop bx
        pop es
        retf
initjmp equ interrupt.init

; ---- state ----
        align 2
nhand   dw 32                           ; blocks given out at most
nent    dw 65                           ; the table's entries: room for the free ones between
a20cnt  dw 0                            ; who wants A20 on, the global wish included
hmamin  dw 0                            ; bytes
i15kb   dw 0
a20set  dw a20_at                       ; how A20 is switched: AL 1 on, 0 off
global_ db 0
always  db 0                            ; A20 is on and stays on
hma     db 0                            ; 1: there is one, 2: and it is taken
is386   db 0
machine db 1                            ; for INT 2Fh AX=4308h
        align 4
old2f   dd 0
old15   dd 0
desc    db 1, ENTRY                     ; INT 2Fh AX=4309h
desc_n  dw 65
        dw table
desc_s  dw 0
        align 8
gdt     dq 0
        dw 0FFFFh, 0, 9200h, 00CFh      ; 08h: all of memory
        dw 0FFFFh, 0, 9200h, 0          ; 10h: as real mode has it
gdtr    dw 23
        dd 0                            ; (where the table is)

; ---- INT 2Fh, INT 15h ----
int2f:  cmp ah, 43h
        jne .old
        cmp al, 0
        je .here
        cmp al, 10h
        je .entry
        cmp al, 9
        je .table
        cmp al, 8
        je .a20
.old:   jmp far [cs:old2f]
.here:  mov al, 80h
        iret
.entry: mov bx, xms
        push cs
        pop es
        iret
.table: mov al, 43h
        mov bx, desc
        push cs
        pop es
        iret
.a20:   mov al, 43h
        mov bl, [cs:machine]
        mov bh, 0
        iret

int15:  cmp ah, 88h
        je .size
        cmp ah, 87h
        je .move
        cmp ax, 0E801h
        je .map
        cmp ax, 0E820h
        je .map
.old:   jmp far [cs:old15]
.size:  mov ax, [cs:i15kb]
.ok:    push bp
        mov bp, sp
        and byte [bp + 6], 0FEh
        pop bp
        iret
.map:   mov ah, 86h                     ; (the memory is not for the taking any more)
        push bp
        mov bp, sp
        or byte [bp + 6], 1
        pop bp
        iret
.move:  pushf                           ; the BIOS may leave A20 off
        call far [cs:old15]
        push bp
        mov bp, sp
        push ax
        lahf
        mov [bp + 6], ah                ; its flags
        cmp word [cs:a20cnt], 0
        je .m1
        push ds
        push cs
        pop ds
        call a20_test
        jnz .m2
        mov al, 1
        call [a20set]
.m2:    pop ds
.m1:    pop ax
        pop bp
        iret

; ---- the functions ----
; the caller's registers as they lie on the stack
R_BX    equ 8
R_DX    equ 10
R_CX    equ 12
R_AX    equ 14
R_DS    equ 18
R_FL    equ 20

xms:    jmp short .go                   ; five bytes others may put a far jump over
        nop
        nop
        nop
.go:    pushf
        push ds
        push es
        pusha
        cld
        cli
        mov bp, sp
        push cs
        pop ds
        push cs
        pop es
        mov bl, ah
        xor bh, bh
        cmp bl, 12h
        jbe .low
        cmp byte [is386], 0
        je .none
        sub bl, 88h - 13h               ; 88h, 89h: 13h, 14h
        cmp bl, 13h
        jb .none
        cmp bl, 14h
        jbe .low
        sub bl, 4                       ; 8Eh, 8Fh: 15h, 16h
        cmp bl, 15h
        jb .none
        cmp bl, 16h
        ja .none
.low:   shl bx, 1
        call [functions + bx]           ; carry: BL what is wrong; else AX is set by it or 1
        jc .bad
.out:   popa
        pop es
        pop ds
        popf
        retf
.none:  mov bl, 80h
.bad:   mov [bp + R_BX], bl
        mov word [bp + R_AX], 0
        jmp .out

functions:
        dw f_version, f_hma, f_hmafree, f_globalon, f_globaloff, f_localon, f_localoff, f_a20
        dw f_query, f_alloc, f_free, f_move, f_lock, f_unlock, f_info, f_resize
        dw f_umb, f_umb, f_umb
        dw f_query3, f_alloc3, f_info3, f_resize3

one:    mov byte [bp + R_BX], 0
one_:   mov word [bp + R_AX], 1
        clc
        ret

f_version:
        mov word [bp + R_AX], 0300h
        mov word [bp + R_BX], 0310h
        xor ax, ax
        cmp [hma], al
        je .no
        inc ax
.no:    mov [bp + R_DX], ax
        clc
        ret

f_umb:  mov bl, 80h
        stc
        ret

f_hma:  mov bl, 90h
        cmp word [i15kb], 0             ; (its memory is INT 15h's then)
        jne .no
        cmp byte [hma], 1
        jb .bad
        inc bx                          ; 91h: it is in use
        cmp byte [hma], 1
        ja .no
        inc bx                          ; 92h: too little is wanted
        mov ax, [bp + R_DX]
        cmp ax, [hmamin]
        jb .bad
        mov byte [hma], 2
        jmp one
.no:    stc
.bad:   ret

f_hmafree:
        mov bl, 90h
        cmp byte [hma], 1
        jb .bad
        mov bl, 93h
        cmp byte [hma], 2
        jb .bad
        mov byte [hma], 1
        jmp one
.bad:   ret

; ---- A20 ----

; is A20 on? ZF: no. Word FFFF:0090 is 0000:0080 when it is off. All registers kept.
a20_test:
        pushf
        cli
        push ds
        push es
        push ax
        push bx
        xor ax, ax
        mov ds, ax
        dec ax
        mov es, ax
        mov ax, [80h]
        cmp ax, [es:90h]
        jne .on
        not word [es:90h]               ; the same by chance?
        mov bx, [80h]
        not word [es:90h]
        cmp ax, bx
        jne .off                        ; (it changed with the other)
.on:    pop bx
        pop ax
        pop es
        pop ds
        popf
        push ax
        mov al, 1
        test al, al
        pop ax
        ret
.off:   pop bx
        pop ax
        pop es
        pop ds
        popf
        push ax
        xor al, al
        pop ax
        ret

; A20 as AL says, and seen to be so; carry: it will not
a20_put:
        push ax
        push cx
        mov cx, 3
.again: push cx
        push ax
        call [a20set]
        pop ax
        mov cx, 1000
.wait:  call a20_test
        jz .isoff
        test al, al
        jnz .good
        jmp .next
.isoff: test al, al
        jz .good
.next:  in al, 61h                      ; (a moment; AL again below)
        push bp
        mov bp, sp
        mov al, [bp + 6]
        pop bp
        loop .wait
        pop cx
        loop .again
        stc
        jmp .out
.good:  pop cx
        clc
.out:   pop cx
        pop ax
        ret

; the ways: AL 1 on, 0 off; AX, CX may change
a20_at: mov ah, al
        call kbc
        mov al, 0D1h                    ; write the output port
        out 64h, al
        call kbc
        mov al, 0DDh
        cmp ah, 0
        je .o
        mov al, 0DFh
.o:     out 60h, al
        call kbc
        mov al, 0FFh                    ; (nothing: it is done with the port then)
        out 64h, al
kbc:    xor cx, cx
.w:     jmp short $ + 2
        in al, 64h
        test al, 2
        loopnz .w
        ret
a20_92: mov ah, al
        in al, 92h
        and al, 0FEh                    ; (bit 0 starts the machine again)
        cmp ah, 0
        je .off
        or al, 2
        jmp .o
.off:   and al, 0FDh
.o:     out 92h, al
        ret
a20_bios:
        mov ah, 24h
        pushf
        call far [old15]
        ret

on:     call a20_test                   ; one more wants it (and somebody else
        jnz .inc                        ; may have switched it off)
        mov al, 1
        call a20_put
        mov bl, 82h
        jc .ret
.inc:   inc word [a20cnt]
        clc
.ret:   ret

off:    cmp word [a20cnt], 0            ; one less; others may still want it on, and
        je .none                        ; that is no error (as with 3.1's driver)
        dec word [a20cnt]
        jnz .fine
        cmp byte [always], 0
        jne .fine
        mov al, 0
        call a20_put
        mov bl, 82h
        ret
.none:  mov bl, 82h
        stc
        ret
.fine:  clc
        ret

f_globalon:
        cmp byte [global_], 0
        jne one
        call on
        jc .ret
        mov byte [global_], 1
        jmp one
.ret:   ret
f_globaloff:
        cmp byte [global_], 0
        je one
        mov byte [global_], 0
f_localoff:
        call off
        jc .ret
        jmp one
.ret:   ret
f_localon:
        call on
        jc f_localoff.ret
        jmp one
f_a20:  call a20_test
        mov ax, 0
        jz .off
        inc ax
.off:   mov [bp + R_AX], ax
        mov byte [bp + R_BX], 0
        clc
        ret

; ---- blocks ----

; an entry not in use, in SI; carry: none
slot:   push cx
        mov si, table
        mov cx, [nent]
.l:     cmp byte [si], S_NONE
        je .got
        add si, ENTRY
        loop .l
        stc
.got:   pop cx
        ret

; DX a handle: DI its entry; carry, BL A2h: it is none
valid:  mov di, dx
        mov ax, dx
        mov bl, 0A2h
        sub ax, table
        jb .bad
        push dx
        xor dx, dx
        push cx
        mov cx, ENTRY
        div cx
        pop cx
        test dx, dx
        pop dx
        jnz .bad
        cmp ax, [nent]
        jae .bad
        cmp byte [di], S_USED
        jne .bad
        clc
        ret
.bad:   stc
        ret

; DX:CX kilobytes: DI the handle; carry, BL: none
take:   push cx
        call unused
        pop cx
        mov bl, 0A1h
        jz .none
        mov ax, cx
        or ax, dx
        jnz .some
        call slot                       ; a block of no size
        mov bl, 0A1h
        jc .ret
        mov di, si
        mov word [di + 2], 1024 + 64
        mov word [di + 4], 0
        mov word [di + 6], 0
        mov word [di + 8], 0
        jmp .mine
.some:  mov di, table
        mov si, [nent]
.l:     cmp byte [di], S_FREE
        jne .n
        cmp [di + 8], dx
        ja .fits
        jb .n
        cmp [di + 6], cx
        jae .fits
.n:     add di, ENTRY
        dec si
        jnz .l
        mov bl, 0A0h
.none:  stc
.ret:   ret
.fits:  cmp [di + 6], cx
        jne .split
        cmp [di + 8], dx
        je .mine
.split: call slot                       ; what is left over is a block again
        mov bl, 0A1h
        jc .ret
        mov ax, [di + 2]
        mov bx, [di + 4]
        add ax, cx
        adc bx, dx
        mov [si + 2], ax
        mov [si + 4], bx
        mov ax, [di + 6]
        mov bx, [di + 8]
        sub ax, cx
        sbb bx, dx
        mov [si + 6], ax
        mov [si + 8], bx
        mov word [si], S_FREE
        mov [di + 6], cx
        mov [di + 8], dx
.mine:  mov word [di], S_USED
        clc
        ret

; DI's end, in BX:AX
endof:  mov ax, [di + 2]
        mov bx, [di + 4]
        add ax, [di + 6]
        adc bx, [di + 8]
        ret

; the free block that begins at BX:AX, in SI; carry: there is none
freeat: push cx
        mov si, table
        mov cx, [nent]
.l:     cmp byte [si], S_FREE
        jne .n
        cmp [si + 2], ax
        jne .n
        cmp [si + 4], bx
        je .got
.n:     add si, ENTRY
        loop .l
        stc
.got:   pop cx
        ret

; free blocks side by side made one
join:   mov di, table
        mov cx, [nent]
.l:     cmp byte [di], S_FREE
        jne .n
.more:  call endof
        call freeat
        jc .n
        mov ax, [si + 6]
        add [di + 6], ax
        mov ax, [si + 8]
        adc [di + 8], ax
        mov word [si], S_NONE
        jmp .more
.n:     add di, ENTRY
        loop .l
        ret

; the largest free block in BX:AX, all of them in DX:CX
free_:  xor ax, ax
        xor bx, bx
        xor cx, cx
        xor dx, dx
        mov si, table
        mov di, [nent]
.l:     cmp byte [si], S_FREE
        jne .n
        add cx, [si + 6]
        adc dx, [si + 8]
        cmp bx, [si + 8]
        ja .n
        jb .max
        cmp ax, [si + 6]
        jae .n
.max:   mov ax, [si + 6]
        mov bx, [si + 8]
.n:     add si, ENTRY
        dec di
        jnz .l
        ret

f_query:
        call free_
        test bx, bx
        jz .a
        mov ax, 0FFFFh
.a:     test dx, dx
        jz .b
        mov cx, 0FFFFh
.b:     mov [bp + R_AX], ax
        mov [bp + R_DX], cx
        call .code
        clc
        ret
.code:  test ax, ax                     ; BL
        mov al, 0
        jnz .c
        mov al, 0A0h
.c:     mov [bp + R_BX], al
        ret

        cpu 386
f_query3:                               ; EAX, EDX; ECX the last byte there is
        call free_
        mov [bp + R_AX], ax
        mov [bp + R_DX], cx
        push ax
        or ax, bx
        call f_query.code
        pop ax
        shl edx, 16                     ; (POPA brings back the low halves only)
        movzx eax, bx
        shl eax, 16
        mov ecx, [lastbyte]
        mov [bp + R_CX], cx
        clc
        ret

        cpu 286
f_alloc:
        mov cx, [bp + R_DX]
        xor dx, dx
.go:    call take
        jc .bad
        mov [bp + R_DX], di
        jmp one
.bad:   mov word [bp + R_DX], 0
        stc
        ret
        cpu 386
f_alloc3:
        call high_dx
        mov cx, [bp + R_DX]
        jmp f_alloc.go
high_dx:                                ; EDX's high half in DX, EDX's otherwise kept
        push edx
        pop dx
        pop dx
        ret

        cpu 286
f_free: mov dx, [bp + R_DX]
        call valid
        jc .ret
        cmp byte [di + 1], 0
        mov bl, 0ABh
        jne .bad
        call release
        jmp one
.bad:   stc
.ret:   ret

; DI's memory is free
release:
        mov ax, [di + 6]
        or ax, [di + 8]
        mov word [di], S_NONE
        jz .ret
        mov word [di], S_FREE
        call join
.ret:   ret

f_lock: mov dx, [bp + R_DX]
        call valid
        jc .ret
        cmp byte [di + 1], 0FFh
        mov bl, 0ACh
        je .bad
        inc byte [di + 1]
        call where
        mov [bp + R_BX], ax
        mov [bp + R_DX], dx
        jmp one_
.bad:   stc
.ret:   mov word [bp + R_DX], 0
        ret

; DI's address, in DX:AX
where:  mov ax, [di + 2]
        mov dx, [di + 4]
kb:     mov dh, dl                      ; DX:AX times 1024
        mov dl, ah
        mov ah, al
        xor al, al
        shl ax, 1
        rcl dx, 1
        shl ax, 1
        rcl dx, 1
        ret

f_unlock:
        mov dx, [bp + R_DX]
        call valid
        jc .ret
        cmp byte [di + 1], 0
        mov bl, 0AAh
        je .bad
        dec byte [di + 1]
        jmp one
.bad:   stc
.ret:   ret

; how many more blocks can be given out, in CX
unused: push si
        push ax
        mov si, table
        mov ax, [nent]
        mov cx, [nhand]
.l:     cmp byte [si], S_USED
        jne .n
        dec cx
.n:     add si, ENTRY
        dec ax
        jnz .l
        test cx, cx
        pop ax
        pop si
        ret

f_info: mov dx, [bp + R_DX]
        call valid
        jc .ret
        call unused
        cmp cx, 0FFh
        jbe .c
        mov cl, 0FFh
.c:     mov ch, [di + 1]
        mov [bp + R_BX], cx
        mov ax, [di + 6]
        cmp word [di + 8], 0
        je .d
        mov ax, 0FFFFh
.d:     mov [bp + R_DX], ax
        jmp one_
.ret:   ret

        cpu 386
f_info3:
        mov dx, [bp + R_DX]
        call valid
        jc f_info.ret
        call unused
        mov [bp + R_CX], cx
        mov al, [di + 1]
        mov [bp + R_BX + 1], al
        mov ax, [di + 6]
        mov [bp + R_DX], ax
        mov dx, [di + 8]
        shl edx, 16
        jmp one

        cpu 286
f_resize:
        mov cx, [bp + R_BX]
        xor ax, ax
        jmp resize
        cpu 386
f_resize3:
        mov cx, [bp + R_BX]
        push ebx
        pop ax
        pop ax
        cpu 286
; the handle in the caller's DX, to be AX:CX kilobytes
resize: push ax
        mov dx, [bp + R_DX]
        call valid
        pop dx                          ; DX:CX from here
        jc .ret
        cmp byte [di + 1], 0
        mov bl, 0ABh
        jne .bad
        cmp dx, [di + 8]
        ja .grow
        jb .less
        cmp cx, [di + 6]
        ja .grow
        je .done
.less:  call endof                      ; the tail: to the free block behind it,
        call freeat
        jnc .tail
        call slot                       ; or one of its own
        mov bl, 0A1h
        jc .ret
        call endof
        mov [si + 2], ax
        mov [si + 4], bx
        mov word [si + 6], 0
        mov word [si + 8], 0
        mov word [si], S_FREE
.tail:  mov ax, [di + 6]
        mov bx, [di + 8]
        sub ax, cx
        sbb bx, dx
        sub [si + 2], ax
        sbb [si + 4], bx
        add [si + 6], ax
        adc [si + 8], bx
.size:  mov [di + 6], cx
        mov [di + 8], dx
.done:  jmp one
.bad:   stc
.ret:   ret
.grow:  call endof
        call freeat
        jc .move
        mov ax, cx                      ; how much more
        mov bx, dx
        sub ax, [di + 6]
        sbb bx, [di + 8]
        cmp [si + 8], bx
        ja .there
        jb .move
        cmp [si + 6], ax
        jb .move
.there: add [si + 2], ax
        adc [si + 4], bx
        sub [si + 6], ax
        sbb [si + 8], bx
        mov ax, [si + 6]
        or ax, [si + 8]
        jnz .size
        mov word [si], S_NONE
        jmp .size
.move:  push di                         ; elsewhere, with what is in it
        inc word [nhand]                ; (one block more for the moment)
        call take
        dec word [nhand]                ; (carry stays)
        pop si
        jc .ret
        push si
        push di
        sub sp, 12                      ; from, to, how much
        call where
        mov bx, sp
        mov [ss:bx + 4], ax
        mov [ss:bx + 6], dx
        mov di, si
        call where
        mov [ss:bx], ax
        mov [ss:bx + 2], dx
        mov ax, [si + 6]
        mov dx, [si + 8]
        call kb
        mov [ss:bx + 8], ax
        mov [ss:bx + 10], dx
        call copy_
        lea sp, [bx + 12]
        pop di
        pop si
        mov bl, al
        jc .undo
        mov cx, 4                       ; the handle stays: the entries' memory changes places
.x:     inc si
        inc si
        inc di
        inc di
        mov ax, [si]
        xchg ax, [di]
        mov [si], ax
        loop .x
        sub di, 8
        call release
        jmp one
.undo:  push bx
        call release
        pop bx
        stc
        ret

; ---- moving ----

; the caller's structure at DS:SI: how much, a handle and a place in it, twice
f_move: mov si, [bp + 2]
        mov ds, [bp + R_DS]
        sub sp, 12
        mov bx, sp
        mov ax, [si]
        mov dx, [si + 2]
        mov [ss:bx + 8], ax
        mov [ss:bx + 10], dx
        test al, 1
        jnz .odd
        or ax, dx
        jz .done                        ; (nothing: whatever the handles are)
        push word [si + 14]             ; to
        push word [si + 12]
        push word [si + 10]
        mov dx, [si + 4]                ; from
        mov ax, [si + 6]
        mov cx, [si + 8]
        push cs
        pop ds
        mov si, 0
        call .place
        mov cl, 0A3h
        jc .bad
        pop dx
        pop ax
        pop cx
        mov si, 4
        call .place
        mov cl, 0A5h
        jc .bad
        call copy_
        jc .out
.done:  push cs
        pop ds
        lea sp, [bx + 12]
        jmp one
.odd:   push cs
        pop ds
        mov cx, 0A7h
        mov al, 0
.bad:   cmp al, 0FFh                    ; AL 0: the handle, 1: the place,
        jne .which
        mov al, 0                       ; FFh: more than there is from there on
        mov cl, 0A7h
.which: add al, cl
.out:   lea sp, [bx + 12]
        mov bl, al
        stc
        ret
; DX a handle, CX:AX the place: the address to SS:[BX+SI]; carry, AL: wrong
.place: test dx, dx
        jnz .block
        mov dx, cx                      ; segment and offset
        shr dx, 12
        shl cx, 4
        add ax, cx
        adc dx, 0
        jmp .store
.block: push ax
        push bx
        call valid
        pop bx
        pop ax
        jc .nohandle
        push si
        mov si, ax
        mov ax, [di + 6]
        mov dx, [di + 8]
        call kb                         ; the block's bytes,
        sub ax, si                      ; those from the place on
        sbb dx, cx
        jb .beyond
        cmp [ss:bx + 10], dx
        ja .long
        jb .inside
        cmp [ss:bx + 8], ax
        ja .long
.inside:
        call where
        add ax, si
        adc dx, cx
        pop si
.store: mov [ss:bx + si], ax
        mov [ss:bx + si + 2], dx
        clc
        ret
.long:  pop si
        mov al, 0FFh
        stc
        ret
.beyond:
        pop si
        mov al, 1
        stc
        ret
.nohandle:
        mov al, 0
        stc
        ret

; copies: SS:[BX] from, SS:[BX+4] to, SS:[BX+8] how much (even); BX kept;
; carry, AL: it could not. The caller's interrupt flag is at [BP + R_FL].
; A20 is afterwards as it was. In virtual 8086 mode the BIOS call does it all
; and A20 is not touched: a memory manager (EMM386) has a jump of its own at
; our entry, keeps A20 by its page tables, and takes no notice of the ports.
copy_:  smsw ax
        test al, 1
        jnz copy15
        call a20_test
        jnz .go
        mov al, 1
        call a20_put
        mov al, 82h
        jc .ret
        call .go
        pushf
        push ax
        mov al, 0
        call a20_put
        pop ax
        popf
.ret:   ret
.go:    cmp byte [is386], 0
        je copy15
        jmp copy386

; let interrupts in, if the caller has them on; A20 is on afterwards
breathe:
        test byte [bp + R_FL + 1], 2
        jz .ret
        sti
        nop
        nop
        cli
        call a20_test
        jnz .ret
        push ax
        push cx
        mov al, 1
        call a20_put
        pop cx
        pop ax
.ret:   ret

; on a 386 in real mode: into protected mode for a moment, segments that
; reach all of memory, a piece copied, and back
        cpu 386
copy386:
        pushad
        push ds
        push es
        mov esi, [ss:bx]
        mov edi, [ss:bx + 4]
        mov ecx, [ss:bx + 8]
        mov edx, edi                    ; backwards when the end would be overwritten first
        sub edx, esi
        jbe .fwd
        cmp edx, ecx
        jae .fwd
        add esi, ecx
        add edi, ecx
.back:  mov ebx, CHUNK
        cmp ecx, ebx
        jae .b1
        mov ebx, ecx
.b1:    sub ecx, ebx
        push ecx
        call .in
        mov ecx, ebx
        shr ecx, 2
        std
        sub esi, 4
        sub edi, 4
        a32 rep movsd
        add esi, 4
        add edi, 4
        cld
        test bl, 2
        jz .b2
        sub esi, 2
        sub edi, 2
        a32 movsw
        sub esi, 2
        sub edi, 2
.b2:    call .away
        pop ecx
        jecxz .end
        call breathe
        jmp .back
.fwd:   mov ebx, CHUNK
        cmp ecx, ebx
        jae .f1
        mov ebx, ecx
.f1:    sub ecx, ebx
        push ecx
        call .in
        mov ecx, ebx
        shr ecx, 2
        a32 rep movsd
        test bl, 2
        jz .f2
        a32 movsw
.f2:    call .away
        pop ecx
        jecxz .end
        call breathe
        jmp .fwd
.end:   pop es
        pop ds
        popad
        clc
        ret
.in:    o32 lgdt [gdtr]
        mov eax, cr0
        or al, 1
        mov cr0, eax
        jmp short $ + 2
        mov dx, 8
        mov ds, dx
        mov es, dx
        ret
.away:  mov dx, 10h                     ; limits of 64 KB again
        mov ds, dx
        mov es, dx
        mov eax, cr0
        and al, 0FEh
        mov cr0, eax
        jmp short $ + 2
        mov dx, cs
        mov ds, dx
        mov es, dx
        ret

        cpu 286
; by the BIOS: INT 15h AH=87h, a piece at a time
copy15: push di
        push si
        push es
        push bx
        mov si, bx
        push ss
        pop es
        ; DI: the most at once; from the end when need be
        mov di, CHUNK15
        mov ax, [ss:si + 4]
        mov dx, [ss:si + 6]
        sub ax, [ss:si]
        sbb dx, [ss:si + 2]
        mov cx, 0                       ; CX 1: backwards
        jc .set
        mov bx, ax
        or bx, dx
        jz .set
        cmp dx, [ss:si + 10]
        ja .set
        jb .bk
        cmp ax, [ss:si + 8]
        jae .set
.bk:    inc cx
        test dx, dx
        jnz .set
        cmp ax, di
        jae .set
        mov di, ax                      ; (no piece may overlap itself)
        and di, 0FFFEh
        jnz .set
        mov di, 2
.set:   push cx
        sub sp, 48                      ; the BIOS's descriptors
.l:     mov bx, sp
        mov ax, [ss:si + 8]             ; how much now
        cmp word [ss:si + 10], 0
        jne .full
        cmp ax, di
        jbe .last
.full:  mov ax, di
.last:  sub [ss:si + 8], ax
        sbb word [ss:si + 10], 0
        push ax
        push di
        mov di, bx                      ; all 0
        push ax
        xor ax, ax
        mov cx, 24
        rep stosw
        pop ax
        mov word [ss:bx + 10h], 0FFFFh
        mov word [ss:bx + 18h], 0FFFFh
        mov byte [ss:bx + 15h], 93h
        mov byte [ss:bx + 1Dh], 93h
        xor di, di
        call .addr
        mov di, 4
        call .addr
        pop di
        pop cx                          ; bytes
        push cx
        push si
        shr cx, 1
        mov si, bx
        test byte [bp + R_FL + 1], 2
        jz .ni
        sti
.ni:    mov ah, 87h
        int 15h                         ; (a memory manager may have its own by now)
        cli
        pop si
        pop cx
        mov bx, sp
        jc .fail
        cmp byte [ss:bx + 48], 0
        jne .nadd
        add [ss:si], cx                 ; onwards
        adc word [ss:si + 2], 0
        add [ss:si + 4], cx
        adc word [ss:si + 6], 0
.nadd:  call .a20
        mov ax, [ss:si + 8]
        or ax, [ss:si + 10]
        jnz .l
        clc
        jmp .out
.fail:  call .a20
        stc
.out:   mov bx, sp
        lea sp, [bx + 50]
        pop bx
        pop es
        pop si
        pop di
        mov al, 0A9h                    ; (a parity error is what it can be)
        ret
.a20:   pushf
        push ax
        smsw ax
        test al, 1
        pop ax
        jnz .on
        call a20_test
        jnz .on
        mov al, 1
        call a20_put
.on:    popf
        ret
; the address of the piece of SS:[SI+DI], its size AX, into its descriptor
.addr:  push ax
        mov cx, [ss:bx + 48]            ; backwards?
        push di
        add di, si
        mov dx, [ss:di + 2]
        mov ax, [ss:di]
        pop di
        jcxz .fw
        add ax, [ss:si + 8]             ; the piece is the last of what is left
        adc dx, [ss:si + 10]
.fw:    push di
        shl di, 1
        add di, bx
        mov [ss:di + 12h], ax
        mov [ss:di + 14h], dl
        mov [ss:di + 17h], dh
        pop di
        pop ax
        ret

        align 4
lastbyte dd 0
table:                                  ; (as many entries as asked for stay)

; ======== only while DOS starts ========
        times (2 * MAXH + 1) * ENTRY db 0

do_init:
        push ds
        push si
        push di
        push bp
        push dx
        push cx
        push ax
        pushf
        cld
        push cs
        pop ds
        ; an 80286 at least
        pushf
        pop ax
        and ax, 0FFFh
        push ax
        popf
        pushf
        pop ax
        and ax, 0F000h
        cmp ax, 0F000h
        mov dx, m_cpu
        je fail
        mov ax, 7000h
        push ax
        popf
        pushf
        pop ax
        push word 0
        popf
        sti
        test ax, 7000h
        jz .is286
        inc byte [is386]
.is286: mov ax, 4300h
        int 2Fh
        cmp al, 80h
        mov dx, m_there
        je fail
        les bx, [reqptr]
        les si, [es:bx + 12h]
        call options
        call find
        cmp word [found], 0
        mov dx, m_none
        je fail
        call vectors_old
        call a20_choose
        mov dx, m_a20
        jc fail
        ; it stays
        mov byte [initjmp], 0EBh        ; the commands: only "unknown" now
        mov byte [initjmp + 1], interrupt.other - initjmp - 2
        mov [desc_s], cs
        mov ax, [nent]
        mov [desc_n], ax
        mov ax, cs
        mov dx, 16
        mul dx
        add ax, gdt
        adc dx, 0
        mov [gdtr + 2], ax
        mov [gdtr + 4], dx
        mov dx, int2f
        mov ax, 252Fh
        int 21h
        mov dx, int15
        mov ax, 2515h
        int 21h
        call tell
        les bx, [reqptr]
        mov ax, [nent]
        mov cx, ENTRY
        mul cx
        add ax, table
        mov [es:bx + 0Eh], ax
        mov [es:bx + 10h], cs
        mov word [es:bx + 3], 0100h
        jmp back
fail:   push cs                         ; DX why: DOS forgets the driver
        pop ds
        push dx
        mov dx, m_head
        mov ah, 9
        int 21h
        pop dx
        mov ah, 9
        int 21h
        les bx, [reqptr]
        mov word [cs:4], 0
        mov byte [es:bx + 0Dh], 0
        mov word [es:bx + 0Eh], 0
        mov [es:bx + 10h], cs
        mov word [es:bx + 3], 0100h
back:   popf
        pop ax
        pop cx
        pop dx
        pop bp
        pop di
        pop si
        pop ds
        pop bx
        pop es
        retf

vectors_old:
        push es
        mov ax, 352Fh
        int 21h
        mov [old2f], bx
        mov [old2f + 2], es
        mov ax, 3515h
        int 21h
        mov [old15], bx
        mov [old15 + 2], es
        pop es
        ret

; ---- the line in CONFIG.SYS, at ES:SI ----
options:
.name:  mov al, [es:si]                 ; past the driver's name
        cmp al, 9
        je .skip
        cmp al, ' '
        jb .ret
        cmp al, '/'
        je .opt
        inc si
        jmp .name
.opt:   mov di, words
.word:  mov bx, [di]                    ; one of the words?
        test bx, bx
        jz .skip
        push si
.c:     mov al, [bx]
        test al, al
        jz .match
        mov ah, [es:si]
        cmp ah, 'a'
        jb .u
        cmp ah, 'z'
        ja .u
        sub ah, 20h
.u:     cmp ah, al
        jne .differs
        inc si
        inc bx
        jmp .c
.differs:
        pop si
        add di, 4
        jmp .word
.match: pop ax
        call [di + 2]
        jmp .name
.skip:  inc si
        jmp .name
.ret:   ret

; a number at ES:SI, in AX; carry: none
number: xor ax, ax
        xor bx, bx                      ; digits
.l:     mov cl, [es:si]
        sub cl, '0'
        jb .end
        cmp cl, 9
        ja .end
        mov ch, 0
        inc si
        inc bx
        mov dx, 10
        mul dx
        jo .big
        add ax, cx
        jnc .l
.big:   mov ax, 0FFFFh
        jmp .l
.end:   cmp bx, 1
        ret
o_hmamin:
        call number
        jc .ret
        cmp ax, 63
        ja .ret
        mov cl, 10
        shl ax, cl
        mov [hmamin], ax
.ret:   ret
o_handles:
        call number
        jc .ret
        cmp ax, 1
        jb .ret
        cmp ax, MAXH
        ja .ret
        mov [nhand], ax
        shl ax, 1
        inc ax
        mov [nent], ax
.ret:   ret
o_int15:
        call number
        jc .ret
        cmp ax, 64
        jb .ret
        mov [i15kb], ax
.ret:   ret
o_verbose:
        mov byte [verbose], 1
        ret
o_a20off:
        mov byte [keepon], 1
        ret
o_at:   mov word [forced], a20_at
        mov byte [machine], 1
        ret
o_ps2:  mov word [forced], a20_92
        mov byte [machine], 2
        ret
o_fast: mov word [forced], a20_92
        mov byte [machine], 17
        ret
o_bios: mov word [forced], a20_bios
        mov byte [machine], 17
        ret
words:  dw w_hmamin, o_hmamin, w_handles, o_handles, w_int15, o_int15, w_verbose, o_verbose
        dw w_v, o_verbose, w_a20off, o_a20off
        dw w_m17, o_fast, w_mfast, o_fast, w_m1, o_at, w_mat, o_at, w_m2, o_ps2, w_mps2, o_ps2, w_mbios, o_bios
        dw 0
w_hmamin  db '/HMAMIN=', 0
w_handles db '/NUMHANDLES=', 0
w_int15   db '/INT15=', 0
w_verbose db '/VERBOSE', 0
w_v       db '/V', 0
w_a20off  db '/A20CONTROL:OFF', 0
w_m17     db '/MACHINE:17', 0
w_mfast   db '/MACHINE:FAST', 0
w_m1      db '/MACHINE:1', 0
w_mat     db '/MACHINE:AT', 0
w_m2      db '/MACHINE:2', 0
w_mps2    db '/MACHINE:PS2', 0
w_mbios   db '/MACHINE:BIOS', 0

; ---- what memory there is ----
find:   push es
        push cs
        pop es
        mov di, table
        mov cx, 2 * MAXH + 1
.clr:   mov word [di], S_NONE
        add di, ENTRY
        loop .clr
        mov word [next], table
        cmp byte [is386], 0
        je .old
        cpu 386
        ; the BIOS's map
        xor ebx, ebx
.map:   mov di, area
        mov eax, 0E820h
        mov edx, 534D4150h
        mov ecx, 20
        push ds
        push es
        int 15h
        pop es
        pop ds
        cld
        jc .mapend
        cmp eax, 534D4150h
        jne .mapend
        cmp dword [area + 16], 1        ; memory
        jne .mapnext
        cmp dword [area + 4], 0         ; below 4 GB
        jne .mapnext
        mov eax, [area]                 ; EAX to EDX, in KB
        mov edx, eax
        add edx, [area + 8]
        mov ecx, [area + 12]
        adc ecx, 0
        jz .small
        mov edx, 0FFFFFC00h
.small: add eax, 1023
        jc .mapnext
        shr eax, 10
        shr edx, 10
        cmp eax, 1024
        jae .above
        mov eax, 1024
.above: sub edx, eax
        jbe .mapnext
        mov [r_base], eax
        mov [r_size], edx
        push ebx
        call region
        pop ebx
.mapnext:
        test ebx, ebx
        jnz .map
.mapend:
        cmp word [found], 0
        jne .ret
        mov ax, 0E801h                  ; up to 16 MB, and what is above
        xor bx, bx
        xor cx, cx
        xor dx, dx
        int 15h
        push cs
        pop ds
        jc .old
        mov si, ax
        or si, cx
        jz .old
        test ax, ax
        jnz .e1
        mov ax, cx
        mov bx, dx
.e1:    mov word [r_base], 1024
        mov word [r_base + 2], 0
        mov [r_size], ax
        mov word [r_size + 2], 0
        movzx ebx, bx
        shl ebx, 6
        jz .e2
        cmp ax, 3C00h
        jne .e3
        add [r_size], ebx               ; one piece
.e2:    call region
        jmp .ret
.e3:    push ebx
        call region
        pop ebx
        mov dword [r_base], 16384
        mov [r_size], ebx
        call region
        jmp .ret
        cpu 286
.old:   mov ah, 88h
        int 15h
        push cs
        pop ds
        jc .ret
        test ax, ax
        jz .ret
        mov word [r_base], 1024
        mov word [r_base + 2], 0
        mov [r_size], ax
        mov word [r_size + 2], 0
        call region
.ret:   pop es
        ret

; r_size KB at r_base: a free block; of the one at 1 MB the high memory area,
; or what INT 15h's callers get, comes off
region: mov ax, [r_base]                ; the last byte there is
        mov dx, [r_base + 2]
        add ax, [r_size]
        adc dx, [r_size + 2]
        call kb
        sub ax, 1
        sbb dx, 0
        cmp dx, [lastbyte + 2]
        jb .n
        mov [lastbyte], ax
        mov [lastbyte + 2], dx
.n:     cmp word [r_base + 2], 0
        jne .add
        cmp word [r_base], 1024
        jne .add
        cmp word [r_size + 2], 0
        jne .big
        cmp word [r_size], 64
        jb .ret
.big:   mov byte [hma], 1
        mov word [found], 1
        mov ax, 64
        cmp ax, [i15kb]
        jae .off
        mov ax, [i15kb]
.off:   cmp word [r_size + 2], 0
        jne .cut
        cmp ax, [r_size]
        jb .cut
        mov ax, [r_size]
        cmp ax, [i15kb]
        jae .cut
        mov [i15kb], ax                 ; (no more than there is)
.cut:   add [r_base], ax
        adc word [r_base + 2], 0
        sub [r_size], ax
        sbb word [r_size + 2], 0
.add:   mov ax, [r_size]
        or ax, [r_size + 2]
        jz .ret
        mov di, [next]
        mov ax, [nent]
        mov cx, ENTRY
        mul cx
        add ax, table
        cmp di, ax
        jae .ret
        mov word [found], 1
        mov word [di], S_FREE
        mov ax, [r_base]
        mov [di + 2], ax
        mov ax, [r_base + 2]
        mov [di + 4], ax
        mov ax, [r_size]
        mov [di + 6], ax
        add [total], ax
        mov ax, [r_size + 2]
        mov [di + 8], ax
        adc [total + 2], ax
        add word [next], ENTRY
.ret:   ret

; ---- how A20 is switched here; carry: no way works ----
a20_choose:
        call a20_test
        jz .off
        cmp byte [keepon], 0
        jne .stays
.off:   mov ax, [forced]
        test ax, ax
        jz .try
        mov [a20set], ax
        call a20_works
        jnc .good
        jmp .cannot
.try:   mov si, ways
        ; port 92h first where the BIOS says it has it (or a PS/2's channel)
        mov ax, 2403h
        xor bx, bx
        int 15h
        push cs
        pop ds
        jc .next
        test ah, ah
        jnz .next
        test bl, 2
        jz .next
        mov word [a20set], a20_92
        mov byte [machine], 17
        call a20_works
        jnc .good
.next:  mov ax, [si]
        test ax, ax
        jz .cannot
        mov [a20set], ax
        mov al, [si + 2]
        mov [machine], al
        add si, 3
        call a20_works
        jc .next
.good:  clc
        ret
.cannot:
        call a20_test                   ; it cannot be off: as good
        jnz .stays
        stc
        ret
.stays: mov byte [always], 1
        clc
        ret
ways:   dw a20_at
        db 1
        dw a20_bios
        db 17
        dw a20_92
        db 17
        dw 0
a20_works:
        push si
        mov al, 1
        call a20_put
        jc .no
        mov al, 0
        call a20_put
.no:    pop si
        ret

; ---- a line of what there is now ----
tell:   mov dx, m_head
        call .say
        mov ax, [total]
        mov dx, [total + 2]
        call .num
        mov dx, m_kb
        call .say
        cmp byte [verbose], 0
        je .ret
        mov dx, m_hma
        cmp byte [hma], 0
        je .h
        call .say
.h:     mov ax, [nhand]
        xor dx, dx
        call .num
        mov dx, m_handles
        call .say
        mov dx, m_stays
        cmp byte [always], 0
        jne .a
        mov dx, m_by92
        cmp word [a20set], a20_92
        je .a
        mov dx, m_bybios
        cmp word [a20set], a20_bios
        je .a
        mov dx, m_by8042
.a:     call .say
        mov dx, m_i15
        cmp word [i15kb], 0
        je .ret
        call .say
        mov ax, [i15kb]
        xor dx, dx
        call .num
        mov dx, m_kb2
.say:   mov ah, 9
        int 21h
.ret:   ret
.num:   mov si, digits + 10             ; DX:AX in decimal
        mov cx, 10
.d:     push ax
        mov ax, dx
        xor dx, dx
        div cx
        mov bx, ax
        pop ax
        div cx
        add dl, '0'
        dec si
        mov [si], dl
        mov dx, bx
        mov bx, ax
        or bx, dx
        jnz .d
        mov dx, si
        jmp .say

m_head  db 'w16 HIMEM.SYS 3.10: $'
m_kb    db ' KB of extended memory', 13, 10, '$'
m_kb2   db ' KB left to INT 15h', 13, 10, '$'
m_hma   db '  The high memory area is there.', 13, 10, '$'
m_handles db ' handles', 13, 10, '$'
m_by92  db '  A20 is switched by port 92h.', 13, 10, '$'
m_by8042 db '  A20 is switched by the keyboard controller.', 13, 10, '$'
m_bybios db '  A20 is switched by the BIOS.', 13, 10, '$'
m_stays db '  A20 stays on.', 13, 10, '$'
m_i15   db '  $'
m_cpu   db 'not loaded: it needs an 80286 or better.', 13, 10, '$'
m_there db 'not loaded: there is an XMS driver already.', 13, 10, '$'
m_none  db 'not loaded: there is no extended memory.', 13, 10, '$'
m_a20   db 'not loaded: address line A20 cannot be switched (try /MACHINE).', 13, 10, '$'
verbose db 0
keepon  db 0
forced  dw 0
found   dw 0
next    dw 0
        align 4
total   dd 0
r_base  dd 0
r_size  dd 0
digits  times 10 db 0
        db '$'
area    times 24 db 0
