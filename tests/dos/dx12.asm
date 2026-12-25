; dx12.asm - DX12.COM: NetBIOS, its heap (INT 31h 0100h-0102h) and the
; Virtual DMA Services from protected mode (ARCHITECTURE.md 9.6): run in the
; KERNEL slot as the other DX probes, with NBSTUB.COM (tests/dos/nbstub.asm)
; as the NetBIOS and VDS provider in real mode, or without:
;   tests/dosxtest.sh [-p build/dos/NBSTUB.COM] [-i standard:NetHeapSize=N]
;       -a NN DX12
;
; By the tail's hex number:
;   01  INT 5Ch commands 00h-7Eh, buffers in extended memory: for each what
;       real mode saw of the buffers and what came back
;   02  commands with bit 7: completion with and without a post routine
;   03  INT 31h 0100h, 0101h, 0102h
;   04  INT 4Bh 8100h-810Dh
;   05  the heap used up by INT 5Ch; large buffers
;   06  INT 2Ah 01h and 04h
;   07  cancel (35h) of a pending command
;   08  a command left pending when the program ends (NBSTUB run again
;       afterwards tells whether it still is: dosxtest.sh -e)
;
; Black-box observation (ARCHITECTURE.md section 3). "OBS ~" lines are
; informational, not compared.

        bits 16
        cpu 286                 ; (386 for one LSL)
        org 100h

%define LOGNAME 'C:\DX12.LOG'
%include "dxlib.inc"

; NBSTUB's record, at 110h of its segment
SH      equ 110h
SH_N5C  equ SH
SH_AX   equ SH + 2
SH_ES   equ SH + 4
SH_BX   equ SH + 6
SH_NCB  equ SH + 8
SH_B1   equ SH + 48h
SH_B2   equ SH + 50h
SH_PM1  equ SH + 58h
SH_PM2  equ SH + 5Ah
SH_LEN  equ SH + 5Ch
SH_RET  equ SH + 5Eh
SH_N2A  equ SH + 60h
SH_2AX  equ SH + 62h
SH_N4B  equ SH + 68h
SH_4B   equ SH + 6Ah
SH_DDS  equ SH + 78h
SH_POSTS equ SH + 88h
SH_HOLD equ SH + 8Ah
SH_PEND equ SH + 8Ch
SH_IMM  equ SH + 0BCh
SH_N07  equ SH + 0BEh
SH_07   equ SH + 0C0h
SH_T1   equ SH + 0CCh
SH_T2   equ SH + 0DCh

start:  mov ax, cs
        mov ds, ax
        mov es, ax
        mov di, bss0
        mov cx, stack_top - 400h
        sub cx, di
        xor ax, ax
        cld
        rep stosb
        mov ax, cs
        cli
        mov ss, ax
        mov sp, stack_top
        sti
        cld
        mov [psp], ax
        mov bx, 1000h
        mov ah, 4Ah
        int 21h
        call logcreate
        NOTE 'DX12 probe'
        call tailhex
        mov [fn], ax
        OBS 'fn', ax
        xor ax, ax
        mov es, ax
        mov ax, [es:61h*4+2]
        mov [stubseg], ax
        push ds
        pop es
        mov ax, 1687h
        int 2Fh
        mov [pment], di
        mov [pment+2], es
        push ds
        pop es
        xor ax, ax
        call far [pment]
        jnc pm
        NOTE 'DX12 switch failed'
        call flush
        mov ax, 4C01h
        int 21h

pm:     push ds
        pop es
        mov [datasel], ds
        mov bx, [stubseg]
        mov ax, 0002h
        int 31h
        mov [stub], ax
        mov bx, 100h            ; the NCBs: 4 KB of extended memory
        mov ah, 48h
        int 21h
        mov [ncbs], ax
        mov bx, 0FFFh           ; and the buffers
        mov ah, 48h
        int 21h
        mov [b1], ax
        mov bx, 0FFFh
        mov ah, 48h
        int 21h
        mov [b2], ax
        OBS '~ncbs', [ncbs]
        OBS '~b1', [b1]
        OBS '~b2', [b2]
        mov es, [stub]
        cmp word [stubseg], 0
        je .nost
        mov ax, [b1]
        mov [es:SH_PM1], ax
        mov ax, [b2]
        mov [es:SH_PM2], ax
.nost:  push ds
        pop es
        mov bx, [fn]
        dec bx
        cmp bx, 8
        jae done
        shl bx, 1
        jmp [tests+bx]
tests:  dw t01, t02, t03, t04, t05, t06, t07, t08
done:   mov ds, [cs:datasel]
        NOTE 'DX12 end'
        call flush
        mov ax, 4C00h
        int 21h

; mkncb: an NCB at [ncbs]:DI: command AL, buffer [b1]:0 of CX bytes; both
; buffers filled with 'a' and 'b'; ES = [ncbs], BX = DI
mkncb:  push ds
        pop es
        mov es, [ncbs]
        push ax
        push cx
        push di
        xor ax, ax
        mov cx, 32
        cld
        rep stosw
        pop di
        pop cx
        pop ax
        mov bx, di
        mov [es:bx], al
        mov ax, [b1]
        mov [es:bx+6], ax
        mov word [es:bx+4], 0
        mov [es:bx+8], cx
        push es
        push di
        push cx
        mov es, [b1]
        xor di, di
        mov al, 'a'
        mov cx, 1000h
        rep stosb
        mov es, [b2]
        xor di, di
        mov al, 'b'
        mov cx, 1000h
        rep stosb
        pop cx
        pop di
        pop es
        ret

; got: AX = how many of the first 1000h bytes of selector AX are 'W'
got:    push es
        push di
        push cx
        mov es, ax
        xor di, di
        xor ax, ax
        mov cx, 1000h
.l:     cmp byte [es:di], 'W'
        jne .n
        inc ax
.n:     inc di
        loop .l
        pop cx
        pop di
        pop es
        ret

; dump: CX bytes at ES:SI as hex, in groups, with a line's end
dump:   push ax
.l:     mov al, [es:si]
        call puthex2
        inc si
        loop .l
        call crlf
        pop ax
        ret

%macro PUTS 1
        call puts_i
        db %1, 0
%endmacro
puts_i: push bp
        mov bp, sp
        push si
        mov si, [bp+2]
        call cputs
        mov [bp+2], si
        pop si
        pop bp
        ret

; --- 01: every command
t01:    mov es, [stub]
        OBS 'calls_1607_14', [es:SH_N07]
        PUTS 'OBS ~regs_1607='
        mov si, SH_07
        mov cx, 12
        call dump
        PUTS 'OBS ~dssi='
        mov si, SH_T1
        mov cx, 16
        call dump
        PUTS 'OBS ~esdi='
        mov si, SH_T2
        mov cx, 16
        call dump
        mov word [cmd], 0
.l:     mov al, [cmd]
        mov cx, 40h
        xor di, di
        call mkncb
        ; the chain's second buffer: length 20h in the call name's place
        mov al, [cmd]
        cmp al, 17h
        je .ch
        cmp al, 72h
        jne .nch
.ch:    mov word [es:bx+0Ah], 20h
        mov word [es:bx+0Ch], 0
        mov ax, [b2]
        mov [es:bx+0Eh], ax
.nch:   push es
        mov es, [stub]
        mov word [es:SH_LEN], 30h
        mov ax, [es:SH_N5C]
        mov [n0], ax
        pop es
        mov ax, 1234h
        int 5Ch
        mov ds, [cs:datasel]
        mov [vax], ax
        PUTS 'OBS cmd'
        mov al, [cmd]
        call puthex2
        PUTS ' al:'
        mov al, [vax]
        call puthex2
        mov es, [stub]
        PUTS ' calls:'
        mov ax, [es:SH_N5C]
        sub ax, [n0]
        call puthex2
        PUTS ' in:'
        mov al, [es:SH_B1]
        call putc
        mov al, [es:SH_B1+7]
        call putc
        PUTS ' in2:'
        mov al, [es:SH_B2]
        call putc
        PUTS ' post:'
        mov ax, [es:SH_NCB+2Eh]
        or ax, [es:SH_NCB+2Ch]
        jz .p0
        mov ax, 1
.p0:    call puthex2
        PUTS ' out:'
        mov ax, [b1]
        call got
        call puthex
        PUTS ' out2:'
        mov ax, [b2]
        call got
        call puthex
        PUTS ' ncb:'
        mov es, [ncbs]
        mov ax, [es:0]
        call puthex
        mov ax, [es:2]
        call puthex
        PUTS ' len:'
        mov ax, [es:8]
        call puthex
        PUTS ' buf:'
        mov al, 'n'
        mov cx, [b1]
        cmp [es:6], cx
        jne .b
        cmp word [es:4], 0
        jne .b
        mov al, 'y'
.b:     call putc
        PUTS ' cplt:'
        mov al, [es:31h]
        call puthex2
        call crlf
        inc word [cmd]
        cmp word [cmd], 7Fh
        jb .l
        jmp done

; --- 02: no wait
t02:    mov word [posts], 0
        mov al, 95h             ; receive, no post routine
        mov cx, 40h
        xor di, di
        call mkncb
        int 5Ch
        mov ds, [cs:datasel]
        call aline
        call waitc
        call aline
        ; with one
        mov al, 95h
        mov cx, 40h
        mov di, 80h
        call mkncb
        mov word [es:bx+2Ch], post
        mov ax, cs
        mov [es:bx+2Eh], ax
        mov si, 1111h
        mov di, 2222h
        int 5Ch
        mov ds, [cs:datasel]
        call aline
        mov bx, 80h
        call waitc
        call aline
        OBS 'posts', [posts]
        OBSB 'post_al', [p_ax]
        OBS 'post_bx', [p_bx]
        mov ax, [p_es]
        sub ax, [ncbs]
        OBS 'post_es_less_ncbs', ax
        OBS 'post_flags_if', [p_fl]
        OBS 'post_got', [p_got]
        OBSB 'post_cplt', [p_cp]
        OBS '~post_ss', [p_ss]
        OBS '~post_sp', [p_sp]
        OBS '~post_ds', [p_ds]
        ; a post routine with bit 7 clear is not called
        mov al, 15h
        mov cx, 40h
        mov di, 100h
        call mkncb
        mov word [es:bx+2Ch], post
        mov ax, cs
        mov [es:bx+2Eh], ax
        int 5Ch
        mov ds, [cs:datasel]
        call aline
        OBS 'posts_after_wait', [posts]
        ; an error to the no-wait command's completion
        mov es, [stub]
        mov word [es:SH_RET], 0Bh
        mov al, 95h
        mov cx, 40h
        mov di, 180h
        call mkncb
        mov word [es:bx+2Ch], post
        mov ax, cs
        mov [es:bx+2Eh], ax
        int 5Ch
        mov ds, [cs:datasel]
        mov bx, 180h
        call waitc
        call aline
        OBSB 'post_al_error', [p_ax]
        mov es, [stub]
        mov word [es:SH_RET], 0
        ; one that fails at once: is its copy freed, the post routine called?
        mov word [posts], 0
        mov bx, 0FFFFh
        mov ax, 0100h
        int 31h
        OBS 'heap_before', bx
        mov es, [stub]
        mov word [es:SH_IMM], 22h
        mov al, 95h
        mov cx, 40h
        mov di, 1C0h
        call mkncb
        mov word [es:bx+2Ch], post
        mov ax, cs
        mov [es:bx+2Eh], ax
        int 5Ch
        mov ds, [cs:datasel]
        call aline
        mov es, [stub]
        mov word [es:SH_IMM], 0
        mov bx, 0FFFFh
        mov ax, 0100h
        int 31h
        OBS 'heap_after', bx
        OBS 'posts_failed', [posts]
        ; three at once
        mov word [posts], 0
        mov word [cmd], 0
.t:     mov ax, [cmd]
        mov di, 40h
        mul di
        mov di, ax
        add di, 200h
        mov al, 95h
        mov cx, 40h
        call mkncb
        mov word [es:bx+2Ch], post
        mov ax, cs
        mov [es:bx+2Eh], ax
        int 5Ch
        mov ds, [cs:datasel]
        inc word [cmd]
        cmp word [cmd], 3
        jb .t
        mov bx, 200h
        call waitc
        mov bx, 240h
        call waitc
        mov bx, 280h
        call waitc
        OBS 'posts_three', [posts]
        call flush
        jmp done

; aline: the NCB at [ncbs]:BX after a call, AX as it returned
aline:  mov [vax], ax
        mov [vbx], bx
        mov es, [ncbs]
        PUTS 'OBS ncb al:'
        mov al, [vax]
        call puthex2
        PUTS ' cmd,ret:'
        mov ax, [es:bx]
        call puthex
        PUTS ' cplt:'
        mov al, [es:bx+31h]
        call puthex2
        PUTS ' len:'
        mov ax, [es:bx+8]
        call puthex
        PUTS ' got:'
        mov ax, [b1]
        call got
        call puthex
        PUTS ' post:'
        mov ax, [es:bx+2Ch]
        cmp ax, post
        mov al, 'p'
        je .p
        mov al, '-'
.p:     call putc
        PUTS ' rmpost:'
        push es
        mov es, [stub]
        mov ax, [es:SH_NCB+2Eh]
        pop es
        or ax, ax
        jz .z
        mov al, 1
.z:     call puthex2
        PUTS ' lsn:'
        mov al, [es:bx+2]
        call puthex2
        call crlf
        mov bx, [vbx]
        ret

; waitc: until the NCB at [ncbs]:BX is done, two seconds at most
waitc:  push es
        mov cx, 40
.t:     push cx
        push bx
        mov bx, 0040h
        mov ax, 0002h
        int 31h
        pop bx
        mov es, ax
        mov ax, [es:6Ch]
.w:     push es
        mov es, [ncbs]
        cmp byte [es:bx+31h], 0FFh
        pop es
        jne .ok
        cmp ax, [es:6Ch]
        je .w
        pop cx
        loop .t
        NOTE 'never completed'
        pop es
        ret

.ok:    pop cx
        pop es
        xor ax, ax
        ret

; post: the client's post routine
post:   push ds
        mov ds, [cs:datasel]
        pop word [p_ds]
        push word [p_ds]
        inc word [posts]
        mov [p_ax], ax
        mov [p_bx], bx
        mov [p_es], es
        mov [p_ss], ss
        mov [p_sp], sp
        push ax
        pushf
        pop ax
        and ax, 200h
        mov [p_fl], ax
        mov al, [es:bx+31h]
        mov [p_cp], al
        mov ax, [b1]
        call got
        mov [p_got], ax
        pop ax
        pop ds
        iret

; --- 03: DOS memory
t03:    mov bx, 0FFFFh
        mov ax, 0100h
        int 31h
        REGS '~a_ffff'
        OBS 'a_ffff', bx
        cmp bx, 1800h
        jb .nbig
        mov bx, 1800h
        mov ax, 0100h
        int 31h
        REGS '~a_1800'
        jc .nbig
        mov [sel], dx
        call sline
        add word [sel], 8
        call sline
        mov dx, [sel]
        mov ax, 0101h
        int 31h
        REGS '~f_second'
        mov dx, [sel]
        sub dx, 8
        mov ax, 0101h
        int 31h
        REGS '~f_first'
.nbig:
        mov bx, 1
        mov ax, 0100h
        int 31h
        REGS '~a_1'
        jc .none
        mov [sel], dx
        mov [seg0], ax
        call sline
        mov bx, 10h
        mov ax, 0100h
        int 31h
        REGS '~a_10'
        mov [sel2], dx
        push ax
        sub ax, [seg0]
        OBS 'a_10_segs_on', ax
        pop ax
        mov [sel], dx
        call sline
        mov bx, 0FFFFh
        mov ax, 0100h
        int 31h
        REGS '~a_ffff_again'
        OBS 'a_ffff_again', bx
        push bx
        mov ax, 0100h           ; all of the largest
        int 31h
        jc .nl
        NOTE 'the largest: got it'
        mov [sel], dx
        call sline
        mov dx, [sel]
        mov ax, 0101h
        int 31h
        jnc .nl
        NOTE 'the largest: free failed'
.nl:    pop bx
        mov dx, [sel2]
        mov bx, 8
        mov ax, 0102h
        int 31h
        REGS '~r_8'
        mov dx, [sel2]
        mov ax, 0101h
        int 31h
        REGS '~f_10'
        lar ax, [sel2]
        jz .v
        NOTE 'its selector is gone'
.v:     mov bx, 0FFFFh
        mov ax, 0100h
        int 31h
        REGS '~a_ffff_freed'
        OBS 'a_ffff_freed', bx
        mov bx, 0
        mov ax, 0100h
        int 31h
        REGS '~a_0'
        call flush
        mov dx, [datasel]
        mov ax, 0101h
        int 31h
        REGS '~f_bad'
        call flush
        jmp done
.none:  mov dx, [datasel]
        mov ax, 0101h
        int 31h
        REGS '~f_none'
        mov bx, 1
        mov ax, 0102h
        int 31h
        REGS '~r_none'
        jmp done
; sline: selector [sel]: its limit, rights and whether its base is AX * 16
sline:  push ax
        cpu 386
        push eax
        push edx
        xor eax, eax
        movzx edx, word [sel]
        lsl eax, edx
        mov edx, eax
        shr edx, 16
        OBSD 'limit', dx, ax
        pop edx
        pop eax
        cpu 286
        lar ax, [sel]
        OBS 'rights', ax
        mov bx, [sel]
        mov ax, 0006h
        int 31h
        pop ax
        push ax
        push bx
        mov bx, ax
        shl ax, 4
        shr bx, 12
        sub dx, ax
        sbb cx, bx
        pop bx
        OBS 'base_lo_less_seg', dx
        OBS 'base_hi_less_seg', cx
        push es
        mov es, [sel]
        mov byte [es:0], 1
        pop es
        pop ax
        ret

; --- 04: VDS: the table's calls, the DDS before and after
t04:    push ds
        pop es
        mov bx, [b1]
        mov ax, 0006h
        int 31h
        mov [lin], dx
        mov [lin+2], cx
        OBSD '~b1_linear', [lin+2], [lin]
        mov si, vds
.l:     cmp word [si], 0
        je done
        push si
        mov ax, [si]
        mov [vax], ax
        test word [si+12], 1    ; keep the last DDS
        jnz .kd
        push si
        mov di, dds
        xor ax, ax
        mov cx, 40h
        rep stosw
        pop si
        mov ax, [si+4]
        mov [dds], ax
        mov ax, [si+6]
        mov [dds+2], ax
        mov ax, [si+8]
        mov [dds+4], ax
        mov ax, [b1]
        mov [dds+8], ax
        mov ax, [si+10]
        mov [dds+0Ch], ax
        mov word [dds+0Ah], 0FFFFh
        test word [si+12], 6
        jz .kd
        ; the offset of 1000h bytes before the next 64 KB boundary that is
        ; (4) or is not (2) a 128 KB one too
        mov dx, [lin+2]
.bd:    inc dx
        mov ax, dx
        and ax, 1
        inc ax
        shl ax, 1               ; odd: 4, even: 2
        xor ax, 6
        test ax, [si+12]
        jz .bd
        xor ax, ax
        sub ax, 1000h
        sbb dx, 0
        sub ax, [lin]
        sbb dx, [lin+2]
        mov [dds+4], ax
        mov [dds+6], dx
.kd:    mov dx, [si+2]
        PUTS 'vds '
        mov ax, [si]
        call puthex
        PUTS ' dx '
        mov ax, dx
        call puthex
        PUTS ' size '
        mov ax, [si+6]
        call puthex
        mov ax, [si+4]
        call puthex
        PUTS ' off '
        mov ax, [si+8]
        call puthex
        call crlf
        call flush
        push es
        xor ax, ax
        cmp word [stubseg], 0
        je .n1
        mov es, [stub]
        mov ax, [es:SH_N4B]
.n1:    pop es
        mov [n0], ax
        mov ax, [vax]
        mov dx, [si+2]
        mov bx, 3               ; (a DMA channel)
        xor cx, cx
        mov si, 5151h
        mov di, dds
        stc
        int 4Bh
        mov ds, [cs:datasel]
        mov [vax], ax
        push ds
        pop es
        REGS '~v'
        pushf
        pop cx
        and cx, 1
        OBS 'v_cf', cx
        OBS 'v_ax', [vax]
        cmp word [vax], 8105h   ; (as page table entries: the offset in the
        jne .bx                 ; first page, which is where the buffer lies)
        test dl, 40h
        jz .bx
        or cx, cx
        jnz .bx
        mov ax, [lin]
        add ax, [dds+4]
        and ax, 0FFFh
        sub bx, ax
.bx:    OBS 'v_bx', bx
        OBS 'v_dx', dx
        call rest
        pop si
        add si, 14
        jmp .l
; rest: the DDS, its physical address less the buffer's linear one, and what
; real mode saw
rest:   push si
        PUTS 'OBS dds_size='
        mov si, dds
        mov cx, 4
        call dump
        PUTS 'OBS ~dds_offset='
        mov si, dds + 4
        mov cx, 4
        call dump
        PUTS 'OBS dds_0A='
        mov si, dds + 0Ah
        mov cx, 2
        call dump
        PUTS 'OBS ~dds_more='
        mov si, dds + 8
        mov cx, 40
        call dump
        mov ax, [dds+0Ch]
        mov dx, [dds+0Eh]
        sub ax, [lin]
        sbb dx, [lin+2]
        OBSD '~phys_less_b1', dx, ax
        cmp word [stubseg], 0
        je .d
        push es
        mov es, [stub]
        mov ax, [es:SH_N4B]
        sub ax, [n0]
        OBS 'real_calls', ax
        or ax, ax
        jz .n
        PUTS 'OBS ~real='
        mov si, SH_4B
        mov cx, 14
        call dump
        PUTS 'OBS ~real_dds='
        mov si, SH_DDS
        mov cx, 16
        call dump
.n:     pop es
.d:     pop si
        ret

; function, DX, size low, size high, offset, 0Ch's word, flags: 1 the last
; DDS, 2/4 the offset 1000h before a 64/128 KB boundary
vds:    dw 8102h, 0, 0, 0, 0, 0, 0
        dw 8102h, 1, 0, 0, 0, 0, 0
        dw 8103h, 0, 1000h, 0, 10h, 0, 0
        dw 8104h, 0, 1000h, 0, 10h, 0, 1
        dw 8103h, 10h, 8000h, 0, 0F000h, 0, 0
        dw 8104h, 0, 1000h, 0, 10h, 0, 1
        dw 8103h, 20h, 8000h, 0, 0F000h, 0, 0
        dw 8103h, 30h, 8000h, 0, 0, 0, 0
        dw 8103h, 2, 100h, 0, 0, 0, 0
        dw 8103h, 4, 100h, 0, 0, 0, 0
        dw 8103h, 0, 0, 0, 0, 0, 0
        dw 8103h, 1, 100h, 0, 0, 0, 0
        dw 8104h, 0, 100h, 0, 0, 0, 0
        dw 8105h, 0, 4000h, 0, 10h, 8, 0
        dw 8106h, 0, 0, 0, 0, 0, 1
        dw 8105h, 40h, 4000h, 0, 10h, 8, 0
        dw 8105h, 0, 4000h, 0, 10h, 0, 0
        dw 8105h, 40h, 4000h, 0, 10h, 1, 0
        dw 8105h, 0C0h, 4000h, 0, 10h, 8, 0
        dw 8106h, 0, 0, 0, 0, 0, 1
        dw 8107h, 0, 100h, 0, 0, 0, 0
        dw 8109h, 0, 0, 0, 0, 0, 1
        dw 810Ah, 0, 0, 0, 0, 0, 1
        dw 8108h, 0, 0, 0, 0, 0, 1
        dw 8107h, 2, 100h, 0, 0, 0, 0
        dw 8107h, 0, 0, 2, 0, 0, 0
        dw 8108h, 0, 0, 0, 0, 0, 0
        dw 8109h, 0, 10h, 0, 0, 0, 0
        dw 810Ah, 0, 10h, 0, 0, 0, 0
        dw 810Bh, 0, 0, 0, 0, 0, 0
        dw 810Ch, 0, 0, 0, 0, 0, 0
        dw 810Ch, 0, 0, 0, 0, 0, 0
        dw 8103h, 0, 2000h, 0, 0, 0, 2
        dw 8103h, 10h, 2000h, 0, 0, 0, 2
        dw 8103h, 20h, 2000h, 0, 0, 0, 2
        dw 8103h, 30h, 2000h, 0, 0, 0, 2
        dw 8103h, 0, 2000h, 0, 0, 0, 4
        dw 8103h, 10h, 2000h, 0, 0, 0, 4
        dw 8103h, 20h, 2000h, 0, 0, 0, 4
        dw 8103h, 30h, 2000h, 0, 0, 0, 4
        dw 8103h, 12h, 2000h, 0, 0, 0, 2
        dw 8103h, 16h, 2000h, 0, 0, 0, 2
        dw 8103h, 8, 100h, 0, 0, 0, 0
        dw 8103h, 40h, 100h, 0, 0, 0, 0
        dw 8103h, 80h, 100h, 0, 0, 0, 0
        dw 8103h, 100h, 100h, 0, 0, 0, 0
        dw 8104h, 1, 100h, 0, 0, 0, 0
        dw 8104h, 2, 100h, 0, 0, 0, 0
        dw 8104h, 4, 100h, 0, 0, 0, 0
        dw 8104h, 40h, 100h, 0, 0, 0, 0
        dw 8105h, 2, 100h, 0, 0, 8, 0
        dw 8105h, 10h, 100h, 0, 0, 8, 0
        dw 8105h, 80h, 100h, 0, 0, 8, 0
        dw 8105h, 100h, 100h, 0, 0, 8, 0
        dw 8105h, 1, 100h, 0, 0, 8, 0
        dw 8106h, 1, 100h, 0, 0, 8, 0
        dw 8106h, 40h, 100h, 0, 0, 8, 0
        dw 8106h, 80h, 100h, 0, 0, 8, 0
        dw 8106h, 2, 100h, 0, 0, 8, 0
        dw 8107h, 1, 100h, 0, 0, 0, 0
        dw 8107h, 4, 100h, 0, 0, 0, 0
        dw 8108h, 1, 100h, 0, 0, 0, 0
        dw 8108h, 2, 100h, 0, 0, 0, 0
        dw 8109h, 1, 100h, 0, 0, 0, 0
        dw 810Ah, 1, 100h, 0, 0, 0, 0
        dw 810Bh, 1, 100h, 0, 0, 0, 0
        dw 810Ch, 1, 100h, 0, 0, 0, 0
        dw 8105h, 0, 0, 0, 0, 8, 0
        dw 8105h, 40h, 0, 0, 0, 8, 0
        dw 8100h, 0, 0, 0, 0, 0, 0
        dw 8101h, 0, 0, 0, 0, 0, 0
        dw 810Dh, 0, 0, 0, 0, 0, 0
        dw 81FFh, 0, 0, 0, 0, 0, 0
        dw 0

; --- 05: sizes
t05:    mov word [cmd], 0
.l:     mov bx, [cmd]
        shl bx, 1
        mov cx, [sizes+bx]
        or cx, cx
        jz .e
        mov [n0], cx
        mov al, 15h
        xor di, di
        call mkncb
        int 5Ch
        mov ds, [cs:datasel]
        OBS 'size', [n0]
        xor bx, bx
        call aline
        inc word [cmd]
        jmp .l
.e:     ; no wait, nothing completing, until it is refused
        mov es, [stub]
        mov word [es:SH_HOLD], 1
        mov word [cmd], 0
.h:     mov ax, [cmd]
        shl ax, 6
        mov di, ax
        mov al, 95h
        mov cx, 700h
        call mkncb
        int 5Ch
        mov ds, [cs:datasel]
        call aline
        inc word [cmd]
        cmp word [cmd], 7
        jb .h
        mov bx, 0FFFFh
        mov ax, 0100h
        int 31h
        REGS '~left'
        OBS 'left', bx
        mov es, [stub]
        mov word [es:SH_HOLD], 0
        xor bx, bx
        call waitc
        mov word [cmd], 0
.w:     mov ax, [cmd]
        shl ax, 6
        mov bx, ax
        call waitc
        inc word [cmd]
        cmp word [cmd], 7
        jb .w
        mov bx, 0FFFFh
        mov ax, 0100h
        int 31h
        REGS '~after'
        OBS 'after', bx
        jmp done
sizes:  dw 1, 0Fh, 10h, 100h, 700h, 1000h, 1F00h, 1F70h, 1FA0h, 2000h, 4000h, 8000h, 0

; --- 06: INT 2Ah
t06:    mov word [cmd], 0
.l:     mov bx, [cmd]
        shl bx, 1
        mov ax, [n2a+bx]
        cmp ax, 0FFFFh
        je done
        mov [vax], ax
        mov al, 15h
        mov cx, 40h
        xor di, di
        call mkncb
        mov ax, [vax]
        stc
        int 2Ah
        mov ds, [cs:datasel]
        REGS '~int2a'
        OBS 'ax', ax
        xor bx, bx
        call aline
        mov es, [stub]
        OBS 'real_2a', [es:SH_N2A]
        OBS 'real_2a_ax', [es:SH_2AX]
        OBS 'real_5c', [es:SH_N5C]
        inc word [cmd]
        jmp .l
n2a:    dw 0100h, 0101h, 0400h, 0401h, 0402h, 0000h, 0500h, 0FFFFh

; --- 07: cancel
t07:    mov word [posts], 0
        mov es, [stub]
        mov word [es:SH_HOLD], 1
        mov al, 95h
        mov cx, 40h
        mov di, 80h
        call mkncb
        mov word [es:bx+2Ch], post
        mov ax, cs
        mov [es:bx+2Eh], ax
        int 5Ch
        mov ds, [cs:datasel]
        call aline
        call flush
        mov al, 35h
        xor cx, cx
        xor di, di
        call mkncb
        mov word [es:bx+4], 80h
        mov ax, es
        mov [es:bx+6], ax
        int 5Ch
        mov ds, [cs:datasel]
        call aline
        mov es, [stub]
        mov ax, [es:SH_NCB+4]
        mov dx, [es:SH_NCB+6]
        sub ax, [es:SH_PEND]
        sub dx, [es:SH_PEND+2]
        OBSD '~cancel_less_pending', dx, ax
        OBSD '~cancel_buf', [es:SH_NCB+6], [es:SH_NCB+4]
        OBSD '~pending', [es:SH_PEND+2], [es:SH_PEND]
        mov es, [ncbs]
        mov ax, [es:4]
        OBS 'cancel_buf_after', ax
        OBS 'posts_in_cancel', [posts]
        OBSB 'post_al', [p_ax]
        OBS 'post_bx', [p_bx]
        call flush
        ; cancel of an NCB that is not pending
        mov al, 35h
        xor cx, cx
        xor di, di
        call mkncb
        mov word [es:bx+4], 0C0h
        mov ax, es
        mov [es:bx+6], ax
        int 5Ch
        mov ds, [cs:datasel]
        call aline
        mov es, [stub]
        OBSD '~cancel2_buf', [es:SH_NCB+6], [es:SH_NCB+4]
        OBS 'real_5c', [es:SH_N5C]
        mov word [es:SH_HOLD], 0
        mov bx, 80h
        call waitc
        call aline
        OBS 'posts', [posts]
        jmp done

; --- 08: left pending
t08:    mov es, [stub]
        mov word [es:SH_HOLD], 1
        mov al, 95h
        mov cx, 40h
        mov di, 80h
        call mkncb
        mov word [es:bx+2Ch], post
        mov ax, cs
        mov [es:bx+2Eh], ax
        int 5Ch
        mov ds, [cs:datasel]
        call aline
        jmp done

%include "dxlib.inc"

section .bss
bss0:
psp     resw 1
fn      resw 1
datasel resw 1
stubseg resw 1
stub    resw 1
ncbs    resw 1
b1      resw 1
b2      resw 1
cmd     resw 1
n0      resw 1
vax     resw 1
vbx     resw 1
sel     resw 1
sel2    resw 1
seg0    resw 1
lin     resd 1
pment   resd 1
posts   resw 1
p_ax    resw 1
p_bx    resw 1
p_es    resw 1
p_ds    resw 1
p_ss    resw 1
p_sp    resw 1
p_fl    resw 1
p_got   resw 1
p_cp    resw 1
dds     resb 100h
logbuf  resb LOGSIZE
        resb 1024
stack_top:
