; dx11.asm - DX11.COM: what SYSTEM.INI's [standard] settings change in the
; DOS extender (ARCHITECTURE.md 9.6): run in the KERNEL slot as the other
; DX probes (tests/dosxtest.sh -i standard:KEY=VALUE -a XX DX11).
;
; Every run: the paragraphs DOSX keeps, its own PSP's MCB size (where the
; settings' buffers and stacks would show), then by the tail's hex number:
;   01  1000 INT 28h from protected mode: how many reach a real-mode
;       handler hooked before the switch, and at which call the first came;
;       and 1000 times INT 28h through 0300h
;   02  INT 60h from protected mode, reflected by DOSX's default handler:
;       the real-mode stack it gets; the real-mode handler calls a 0303h
;       callback, whose procedure makes INT 60h again, 4 deep: the stacks
;   03  the same 20h (32) deep, or as far as DOSX goes
;   04  how long 200 reflected INT 60h take, in timer ticks (the mode
;       switches: FasterModeSwitch= on an 80286)
;   05  the same nesting 6 deep: Microsoft's twelve stacks
;   06  INT 67h AX=DE00h in real mode before the switch, INT 31h 0800h of
;       1 MB at E0000000h (its linear address, and that it can be read),
;       and a 0501h block written and read back (with paging under VCPI)
;
; Black-box observation (ARCHITECTURE.md section 3). "OBS ~" lines are
; informational, not compared.

        bits 16
        cpu 286                 ; (it runs on an 80286 too)
        org 100h

%define LOGNAME 'C:\DX11.LOG'
%include "dxlib.inc"

start:  mov ax, cs
        mov ds, ax
        mov es, ax
        cli
        mov ss, ax
        mov sp, stack_top
        sti
        cld
        mov [psp], ax
        mov word [deep], 0
        mov bx, 1000h
        mov ah, 4Ah
        int 21h
        call logcreate
        NOTE 'DX11 probe'
        call tailhex
        mov [fn], ax
        OBS 'fn', ax
        mov ax, [psp]
        mov es, ax
        mov ax, [es:16h]
        dec ax
        mov es, ax
        mov ax, [es:3]
        OBS '~dosx_block_paras', ax
        OBS '~psp', [psp]
        push ds
        pop es
        mov dx, rm28
        mov ax, 2528h
        int 21h
        mov dx, rm60
        mov ax, 2560h
        int 21h
        call flush
        xor ax, ax
        mov es, ax
        mov ax, 0FFFFh
        cmp word [es:67h*4+2], 0
        je .nov
        mov ax, 0DE00h
        int 67h
.nov:   mov [vde00], ax
        push ds
        pop es
        mov ax, 1687h
        int 2Fh
        mov [pment], di
        mov [pment+2], es
        push ds
        pop es
        or si, si
        jz .nohd
        mov bx, si
        mov ah, 48h
        int 21h
        mov es, ax
.nohd:  xor ax, ax
        call far [pment]
        jnc pm
        NOTE 'DX11 switch failed'
        call flush
        mov ax, 4C01h
        int 21h

pm:     push ds
        pop es
        mov [datasel], ds
        mov ax, [fn]
        cmp ax, 1
        je t01
        cmp ax, 2
        je t02
        cmp ax, 3
        je t03
        cmp ax, 4
        je t04
        cmp ax, 5
        je t05
        cmp ax, 6
        je t06
done:   NOTE 'DX11 end'
        call flush
        mov ax, 4C00h
        int 21h

; the real-mode INT 28h handler: counted, the first noted
rm28:   inc word [cs:n28]
        cmp word [cs:n28], 1
        jne .x
        push ax
        mov ax, [cs:i28]
        mov [cs:first28], ax
        pop ax
.x:     iret

; 01: INT 28h from protected mode
t01:    mov word [n28], 0       ; (KERNEL's start may have made some)
        mov word [i28], 0
        mov word [first28], 0
.l:     inc word [i28]
        int 28h
        cmp word [i28], 1000
        jb .l
        OBS 'int28_real', [n28]
        OBS 'int28_first', [first28]
        mov word [n28], 0
        mov word [i28], 0
.s:     inc word [i28]
        push ds
        pop es
        mov di, rmregs
        mov cx, 19h
        xor ax, ax
        rep stosw
        mov di, rmregs
        mov bx, 0028h
        xor cx, cx
        mov ax, 0300h
        int 31h
        cmp word [i28], 1000
        jb .s
        OBS 'int28_0300', [n28]
        jmp done

t04:    mov word [maxd], 0      ; (rm60 then only counts)
        mov word [deep], 0
        push ds
        mov bx, 0040h           ; the BIOS's segment: a selector for it
        mov ax, 0002h
        int 31h
        mov es, ax
        mov bx, [es:6Ch]
.w:     cmp bx, [es:6Ch]
        je .w
        mov bx, [es:6Ch]
        mov cx, 200
.i:     mov word [cs:deep], 0
        push cx
        push bx
        int 60h
        pop bx
        pop cx
        loop .i
        mov ax, [es:6Ch]
        pop ds
        sub ax, bx
        push ds
        pop es
        OBS '~ticks_200', ax
        jmp done

t05:    mov word [maxd], 6
        jmp nest
t03:    mov word [maxd], 20h
        jmp nest
t02:    mov word [maxd], 4
nest:   mov di, cbregs
        push ds
        mov ax, cs
        mov ds, ax
        mov si, cbproc
        mov ax, 0303h
        int 31h
        pop ds
        jnc .ok
        NOTE '0303h failed'
        jmp done
.ok:    mov [cbaddr], dx
        mov [cbaddr+2], cx
        NOTE 'nesting next'
        call flush
        int 60h
        mov ds, [cs:datasel]
        push ds
        pop es
        OBS 'depth_reached', [deep]
        xor si, si
        xor di, di
.p:     cmp di, [deep]
        jae .e
        OBS '~stack_ss', [recs+si]
        OBS '~stack_sp', [recs+si+2]
        cmp di, 0
        je .n
        mov ax, [recs+si-2]     ; the last SP less this one
        sub ax, [recs+si+2]
        OBS '~stack_step', ax
.n:     add si, 4
        inc di
        jmp .p
.e:     jmp done

; 06: memory under paging
t06:    OBS '~vcpi_de00', [vde00]
        mov bx, 0E000h
        xor cx, cx
        mov si, 0010h
        xor di, di
        mov ax, 0800h
        int 31h
        REGS '~phys_0800'
        jc .np
        mov [plin], cx
        mov [plin+2], bx
        xor ax, ax
        mov cx, 1
        int 31h
        mov [sel], ax
        mov bx, ax
        mov dx, [plin]
        mov cx, [plin+2]
        mov ax, 0007h
        int 31h
        mov bx, [sel]
        xor cx, cx
        mov dx, 0FFFFh
        mov ax, 0008h
        int 31h
        push es
        mov es, [sel]
        mov ax, [es:0]
        pop es
        NOTE 'phys read'
.np:    mov bx, 0010h           ; 1 MB
        xor cx, cx
        mov ax, 0501h
        int 31h
        REGS '~blk_0501'
        jc .nb
        mov [plin], cx
        mov [plin+2], bx
        xor ax, ax
        mov cx, 1
        int 31h
        mov [sel], ax
        mov word [i28], 0       ; the 64 KB part
        mov word [n28], 0       ; bad ones
.b:     mov bx, [sel]
        mov dx, [plin]
        mov cx, [plin+2]
        add cx, [i28]
        mov ax, 0007h
        int 31h
        mov bx, [sel]
        xor cx, cx
        mov dx, 0FFFFh
        mov ax, 0008h
        int 31h
        push es
        mov es, [sel]
        mov ax, [i28]
        add ax, 5A00h
        mov [es:1234h], ax
        pop es
        inc word [i28]
        cmp word [i28], 10h
        jb .b
        mov word [i28], 0
.r:     mov bx, [sel]
        mov dx, [plin]
        mov cx, [plin+2]
        add cx, [i28]
        mov ax, 0007h
        int 31h
        push es
        mov es, [sel]
        mov ax, [i28]
        add ax, 5A00h
        cmp ax, [es:1234h]
        pop es
        je .ok
        inc word [n28]
.ok:    inc word [i28]
        cmp word [i28], 10h
        jb .r
        OBS 'blk_bad', [n28]
.nb:    jmp done

; real mode: note the stack, then call the callback until deep enough
rm60:   cmp word [cs:maxd], 0
        jne .n
        iret
.n:     push bx
        push ax
        mov bx, [cs:deep]
        shl bx, 2
        mov [cs:recs+bx], ss
        mov ax, sp
        add ax, 4
        mov [cs:recs+bx+2], ax
        inc word [cs:deep]
        mov ax, [cs:deep]
        cmp ax, [cs:maxd]
        jae .x
        call far [cs:cbaddr]
.x:     pop ax
        pop bx
        iret

; the callback's procedure: its return address off the real-mode stack
; into the structure, then the next INT 60h from protected mode
cbproc: cld
        lodsw
        mov [es:di+2Ah], ax
        lodsw
        mov [es:di+2Ch], ax
        add word [es:di+2Eh], 4
        push es
        pusha
        ; the structure is used again by the inner call: keep it
        sub sp, 32h
        mov bx, sp
        push ds
        mov cx, 19h
.sv:    mov ax, [es:di]
        mov [ss:bx], ax
        add di, 2
        add bx, 2
        loop .sv
        mov ds, [cs:datasel]
        int 60h
        pop ds
        mov bx, sp
        sub di, 32h
        mov cx, 19h
.rs:    mov ax, [ss:bx]
        mov [es:di], ax
        add di, 2
        add bx, 2
        loop .rs
        add sp, 32h
        popa
        pop es
        iret

%include "dxlib.inc"

section .bss
psp     resw 1
fn      resw 1
datasel resw 1
n28     resw 1
i28     resw 1
first28 resw 1
deep    resw 1
maxd    resw 1
vde00   resw 1
sel     resw 1
plin    resd 1
pment   resd 1
cbaddr  resd 1
recs    resd 40h
rmregs  resb 32h
cbregs  resb 32h
logbuf  resb LOGSIZE
        resb 1024
stack_top:
