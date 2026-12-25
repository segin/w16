; netbios.inc - NetBIOS (INT 5Ch, INT 2Ah 01h and 04h) from protected mode
; and the heap in DOS memory it goes through, which also serves INT 31h
; 0100h and 0101h, as in Microsoft's DOSX (DX12 with NBSTUB,
; ARCHITECTURE.md 9.6).
;
; The heap is there only when a NetBIOS answers in real mode and [standard]
; NetHeapSize= (KB, 8 without the key) is not 0. Without it INT 31h 0100h
; always fails and the two interrupts are reflected as any other.
;
; A block of the heap is a paragraph's header (NH_*) and its data. For a
; NetBIOS command the data is NB_DATA bytes of notes, among them the
; client's NCB's address, with a copy of the NCB for real mode at NB_NCB,
; then the buffer and, for a chain send, the second one. A command that
; does not wait keeps its block until the network driver calls nb_entry,
; the real-mode post routine every such copy gets.

; block header
NH_SIZE equ 0           ; paragraphs of data
NH_TYPE equ 2           ; 0 free, else
NH_DOS  equ 1           ; INT 31h 0100h: NH_SEL its first selector, NH_N how
NH_NCB  equ 2           ; many; a NetBIOS command
NH_SEL  equ 4
NH_N    equ 6

; a command's data
NB_CNCB equ 0           ; the client's NCB, offset and selector
NB_CB1  equ 4           ; its buffer
NB_LEN1 equ 8
NB_CB2  equ 0Ah         ; the chain send's second one
NB_LEN2 equ 0Eh
NB_POST equ 10h         ; its post routine
NB_CODE equ 14h         ; nb_tab's code
NB_ST   equ 16h         ; what is going on:
NB_PEND equ 0           ; real mode has it
NB_SUBM equ 1           ; INT 5Ch has not returned yet
NB_DONE equ 2           ; and the post routine was called meanwhile
NB_NCB  equ 20h         ; the NCB
NB_BUFP equ 6           ; the paragraph of the buffer

; the NCB (IBM NetBIOS, 64 bytes)
N_CMD   equ 0
N_RET   equ 1
N_BUF   equ 4
N_LEN   equ 8
N_LEN2  equ 0Ah         ; chain send: in the call name's place
N_BUF2  equ 0Ch
N_POST  equ 2Ch
N_CPLT  equ 31h
N_SIZE  equ 40h

; nb_tab's codes, as a network driver gives them (INT 2Fh 1607h, below)
NC_ANY  equ 0           ; not known: a buffer both ways
NC_NONE equ 4
NC_IN   equ 8           ; to the driver
NC_OUT  equ 0Ch         ; from it
NC_BOTH equ 10h
NC_CHN  equ 14h         ; two to the driver
NC_CAN  equ 18h         ; the buffer is the NCB to cancel

; ---------------------------------------------------------------------------
; nb_init (real mode, before KERNEL is started): is there a NetBIOS (INT 5Ch
; with command 7Fh, which none has: return code 3)? Then the heap, and the
; driver's own table of commands if it has one: INT 2Fh 1607h with BX =
; 0014h, CX = 0 and ES:DI = 0 gives the 128 codes' address in ES:DI. ES = DS
; after.
nb_init:
        push es
        cmp word [net_kb], 0
        je .r
        xor ax, ax
        mov es, ax
        mov ax, [es:5Ch*4]
        or ax, [es:5Ch*4+2]
        jz .r
        push ds
        pop es
        mov di, tbuf
        mov bx, di
        mov cx, N_SIZE / 2
        xor ax, ax
        rep stosw
        mov byte [bx], 7Fh
        mov ax, 7Fh
        push ds
        int 5Ch
        pop ds
        cld
        cmp al, 3
        jne .r
        ; the heap: NetHeapSize= KB less Microsoft's own 4 paragraphs, so
        ; that 0100h can give as much
        mov ax, [net_kb]
        cmp ax, 400h
        jae .r
        shl ax, 6
        sub ax, 3
        mov bx, ax
        push bx
        mov ah, 48h
        int 21h
        pop bx
        jc .r
        mov es, ax
        dec bx
        mov [es:NH_SIZE], bx
        mov word [es:NH_TYPE], 0
        mov [nh_seg], ax
        add ax, bx
        inc ax
        mov [nh_end], ax
        xor di, di
        mov es, di
        xor cx, cx
        mov bx, 0014h
        mov ax, 1607h
        push ds
        int 2Fh
        pop ds
        cld
        mov ax, es
        or ax, di
        jz .r
        push ds
        push es
        pop ds
        pop es
        mov si, di
        mov di, nb_tab
        mov cx, 64
        rep movsw
        push es
        pop ds
.r:     pop es
        push ds
        pop es
        ret

; nb_done (real mode, KERNEL has ended): the commands still under way are
; cancelled (35h), or the driver would write into memory DOS has given to
; someone else; what it calls meanwhile ends in nb_entry.
nb_done:
        push es
        mov ax, [nh_seg]
        or ax, ax
        jz .r
.l:     cmp ax, [nh_end]
        jae .r
        mov es, ax
        cmp word [es:NH_TYPE], NH_NCB
        jne .n
        cmp byte [es:10h+NB_NCB+N_CPLT], 0FFh
        jne .n
        push ax
        inc ax
        push ds
        pop es
        mov di, tbuf
        mov bx, di
        push ax
        mov cx, N_SIZE / 2
        xor ax, ax
        rep stosw
        pop ax
        mov byte [bx+N_CMD], 35h
        mov word [bx+N_BUF], NB_NCB
        mov [bx+N_BUF+2], ax
        mov ax, 35h
        push ds
        int 5Ch
        pop ds
        cld
        pop ax
        mov es, ax
.n:     add ax, [es:NH_SIZE]
        inc ax
        jmp .l
.r:     pop es
        ret

; nb_entry: the real-mode post routine: ES:BX = the copy of the NCB, AL =
; its return code, interrupts off; ends with IRET (rmx_resume)
nb_entry:
        pushf
        cli
        cmp byte [cs:client_active], 0
        je .gone
        mov [cs:x_ax], ax
        pop word [cs:x_fl]
        mov word [cs:x_idx], 0
        mov byte [cs:x_kind], 3
        jmp rmx_common
.gone:  popf
        iret

; ---------------------------------------------------------------------------
; the heap (ring 0). nh_map: ES = the paragraph AX (G_SCR1)
nh_map: push di
        mov di, G_SCR1
        call gdt_base_seg
        mov es, di
        pop di
        ret

; nh_alloc: CX paragraphs for DL (NH_*) -> AX = the data's segment, ES = the
; header; CF: none, AX = the largest there is. The first that is large enough;
; free neighbours are put together on the way.
nh_alloc:
        push bx
        push si
        push di
        xor si, si              ; the largest
        mov ax, [nh_seg]
        or ax, ax
        jz .no
.l:     cmp ax, [nh_end]
        jae .no
        call nh_map
        mov bx, [es:NH_SIZE]
        cmp word [es:NH_TYPE], 0
        jne .n
.j:     mov di, ax              ; the next one free too?
        add di, bx
        inc di
        cmp di, [nh_end]
        jae .j1
        xchg ax, di
        call nh_map
        xchg ax, di
        cmp word [es:NH_TYPE], 0
        jne .j0
        add bx, [es:NH_SIZE]
        inc bx
        call nh_map
        mov [es:NH_SIZE], bx
        jmp .j
.j0:    call nh_map
.j1:    cmp bx, si
        jbe .f
        mov si, bx
.f:     jcxz .n                 ; (0 paragraphs: refused, as Microsoft's)
        cmp bx, cx
        jae .got
.n:     add ax, bx
        inc ax
        jmp .l
.got:   sub bx, cx              ; what is left over: a block of its own if
        jz .all                 ; there is more than its header
        dec bx
        jz .all
        mov [es:NH_SIZE], cx
        push ax
        add ax, cx
        inc ax
        call nh_map
        mov [es:NH_SIZE], bx
        mov word [es:NH_TYPE], 0
        pop ax
        call nh_map
.all:   xor dh, dh
        mov [es:NH_TYPE], dx
        inc ax
        clc
        jmp .r
.no:    mov ax, si
        stc
.r:     pop di
        pop si
        pop bx
        ret

; nh_free: AX = a block's data
nh_free:
        push es
        dec ax
        call nh_map
        mov word [es:NH_TYPE], 0
        inc ax
        pop es
        ret

; nh_find: AX = a data segment, DL = its type: CF if there is no such
; block; else ES = its header
nh_find:
        push bx
        push dx
        push ax
        xor dh, dh
        dec ax
        mov bx, ax
        mov ax, [nh_seg]
        or ax, ax
        jz .no
.l:     cmp ax, [nh_end]
        jae .no
        call nh_map
        cmp ax, bx
        je .is
        add ax, [es:NH_SIZE]
        inc ax
        jmp .l
.is:    cmp [es:NH_TYPE], dx
        jne .no
        clc
        jmp .r
.no:    stc
.r:     pop ax
        pop dx
        pop bx
        ret

; INT 31h 0100h: BX paragraphs -> AX = their segment, DX = a selector (for
; more than 64 KB the first of several, 64 KB each); else AX = 8, BX = the
; largest there are
d_dosalloc:
        mov cx, [bp+F_BX]
        mov dl, NH_DOS
        call nh_alloc
        jc .no
        mov si, ax              ; SI = the segment, ES = the header
        mov ax, cx
        add ax, 0FFFh
        shr ax, 12
        xchg ax, cx             ; CX = selectors, AX = paragraphs
        push ax
        call ldt_alloc
        pop di
        jc .nosel
        mov [es:NH_SEL], ax
        mov [es:NH_N], cx
        mov [bp+F_AX], si
        mov [bp+F_DX], ax
        mov bx, ax
        mov ax, di              ; SI:DI = bytes, DX:AX = their address
        shr ax, 12
        shl di, 4
        xchg ax, si
        mov dx, ax
        shl ax, 4
        shr dx, 12
        call tiles_set
        clc
        ret
.nosel: mov ax, si
        call nh_free
        xor ax, ax
.no:    mov [bp+F_BX], ax
        mov word [bp+F_AX], 8
        stc
        ret

; INT 31h 0101h: DX = 0100h's selector
d_dosfree:
        mov bx, [bp+F_DX]
        test bl, 4
        jz .no
        call desc_base
        jc .no
        test al, 0Fh
        jnz .no
        test dx, 0FFF0h
        jnz .no
        shr ax, 4
        shl dl, 4
        or ah, dl
        mov dl, NH_DOS
        call nh_find
        jc .no
        cmp [es:NH_SEL], bx
        jne .no
        mov cx, [es:NH_N]
        call nh_free
        mov ax, cx              ; the last selector first (as 0502h)
        dec ax
        shl ax, 3
        add bx, ax
.l:     push cx
        push bx
        call ldt_free
        pop bx
        pop cx
        sub bx, 8
        loop .l
        clc
        ret
.no:    stc
        ret

; ---------------------------------------------------------------------------
; op_netbios: INT 5Ch, and INT 2Ah with AH = 1 or 4 (K_ARG the vector): ES:BX
; = the client's NCB. Real mode gets a copy with its buffers in the heap.
; After a command that waited the copy and what the driver put into the
; buffer go back to the client; one that does not wait gives back the NCB as
; it stands, and the rest when it completes (nb_post). No room: return code
; 35h, as Microsoft's DOSX.
op_netbios:
        BIOS_BEGIN
        call ring3sp
        mov ax, [es:si+K_ARG]
        push ss
        pop es
        mov [bios_vec], al
        ; the NCB, readable and writable
        mov cx, N_SIZE
        call tb_alloc
        jc near .bad
        mov ax, [bp+F_ES]
        mov si, [bp+F_BX]
        mov dl, 1
        call uchk
        jc near .bad
        call cpin
        jc near .bad
        ; its buffers' sizes
        mov bl, [di+N_CMD]
        and bx, 7Fh
        mov bl, [nb_tab+bx]
        and bl, 0FCh            ; BX = the code
        xor ax, ax
        xor dx, dx              ; AX, DX = paragraphs
        cmp bl, NC_NONE
        je .sz
        cmp bl, NC_CAN
        je .sz
        cmp bl, 28h             ; (28h and above: no buffer either)
        jae .sz
        mov ax, [di+N_LEN]
        call .paras
        cmp bl, NC_CHN
        jne .sz
        push ax
        mov ax, [di+N_LEN2]
        call .paras
        mov dx, ax
        pop ax
.sz:    mov cx, ax
        add cx, dx
        add cx, NB_BUFP
        push ax
        push dx
        mov dl, NH_NCB
        call nh_alloc
        pop dx
        pop cx                  ; CX, DX = the buffers' paragraphs
        jc near .full
        mov si, ax              ; SI = the block
        call nh_map
        ; the notes
        mov [es:NB_CODE], bx
        mov word [es:NB_ST], NB_SUBM
        mov ax, [bp+F_BX]
        mov [es:NB_CNCB], ax
        mov ax, [bp+F_ES]
        mov [es:NB_CNCB+2], ax
        mov ax, [di+N_BUF]
        mov [es:NB_CB1], ax
        mov ax, [di+N_BUF+2]
        mov [es:NB_CB1+2], ax
        mov ax, [di+N_BUF2]
        mov [es:NB_CB2], ax
        mov ax, [di+N_BUF2+2]
        mov [es:NB_CB2+2], ax
        mov ax, [di+N_POST]
        mov [es:NB_POST], ax
        mov ax, [di+N_POST+2]
        mov [es:NB_POST+2], ax
        xor ax, ax
        mov [es:NB_LEN1], ax
        mov [es:NB_LEN2], ax
        cmp bl, NC_CAN
        je .can
        mov ax, cx
        or ax, dx
        jz .nb
        mov ax, [di+N_LEN]
        mov [es:NB_LEN1], ax
        mov word [di+N_BUF], 0
        lea ax, [si+NB_BUFP]
        mov [di+N_BUF+2], ax
        add cx, ax              ; the second buffer's segment
        or dx, dx
        jz .nb
        mov ax, [di+N_LEN2]
        mov [es:NB_LEN2], ax
        mov word [di+N_BUF2], 0
        mov [di+N_BUF2+2], cx
        jmp .nb
.can:   ; the copy of the NCB to cancel, if it is one of ours
        call nb_ofclient
        jc .nb
        mov word [di+N_BUF], NB_NCB
        mov [di+N_BUF+2], ax
.nb:    test byte [di+N_CMD], 80h
        jz .wait
        mov word [di+N_POST], nb_entry
        mov ax, [imgseg]
        mov [di+N_POST+2], ax
.wait:  ; the NCB into the block, the buffers after it (one the driver is
        ; to fill too: what it does not write stays the client's)
        mov ax, si
        call nh_map
        push si
        mov si, di
        mov di, NB_NCB
        mov cx, N_SIZE / 2
        rep movsw
        pop si
        mov cx, [es:NB_LEN1]
        jcxz .in2
        mov ax, [es:NB_CB1+2]
        mov di, [es:NB_CB1]
        mov dx, [es:NB_NCB+N_BUF+2]
        call nb_in
        mov ax, si
        call nh_map
.in2:   mov cx, [es:NB_LEN2]
        jcxz .go
        mov ax, [es:NB_CB2+2]
        mov di, [es:NB_CB2]
        mov dx, [es:NB_NCB+N_BUF2+2]
        call nb_in
.go:    ; the call. The structure is above the transfer buffer's saved top
        mov bx, sp
        add bx, 2
        mov [bx+R_ES], si
        mov word [bx+R_EBX], NB_NCB
        push si
        push ss
        pop es
        call bios_int
        pop si
        mov ax, [bp+F_BX]
        mov [bx+R_EBX], ax
        mov ax, si
        call nh_map
        test byte [es:NB_NCB+N_CMD], 80h
        jz .back
        cmp word [es:NB_ST], NB_DONE
        je .free                ; (its post routine has given it back)
        ; it is under way, or done and its post routine is still to come;
        ; or it was refused at once: then none comes
        cmp byte [es:NB_NCB+N_CPLT], 0FFh
        je .pend
        cmp byte [bx+R_EAX], 0
        jne .back
.pend:  mov word [es:NB_ST], NB_PEND
        mov ax, si
        call nb_ncbback
        jmp .done
.back:  mov ax, si
        call nb_back
.free:  mov ax, si
        call nh_free
        jmp .done
.full:  ; no room
        mov bx, sp
        add bx, 2
        mov es, [bp+F_ES]
        mov di, [bp+F_BX]
        mov al, 35h
        mov [es:di+N_RET], al
        mov [es:di+N_CPLT], al
        mov [bx+R_EAX], al
        jmp .done
.bad:   ; an NCB that cannot be read or written: "illegal command"
        mov bx, sp
        add bx, 2
        mov byte [bx+R_EAX], 3
.done:  push ss
        pop es
        BIOS_END

.paras: ; AX bytes -> paragraphs
        add ax, 0Fh
        rcr ax, 1
        shr ax, 3
        ret

; nb_ofclient: DI = an NCB in the host's memory whose buffer is a client's
; NCB: AX = the block of the command under way that has it; CF if none has
nb_ofclient:
        push cx
        push dx
        mov cx, [di+N_BUF]
        mov dx, [di+N_BUF+2]
        mov ax, [nh_seg]
.l:     cmp ax, [nh_end]
        jae .no
        call nh_map
        cmp word [es:NH_TYPE], NH_NCB
        jne .n
        cmp [es:10h+NB_CNCB], cx
        jne .n
        cmp [es:10h+NB_CNCB+2], dx
        jne .n
        cmp word [es:10h+NB_ST], NB_PEND
        je .is
.n:     add ax, [es:NH_SIZE]
        inc ax
        jmp .l
.is:    inc ax
        clc
        jmp .r
.no:    stc
.r:     pop dx
        pop cx
        ret

; nb_in: CX bytes from the client's AX:DI to the real-mode segment DX (as
; many as the client's segment has)
nb_in:  push ds
        push es
        push si
        verr ax
        jnz .r
        mov si, di
        call clamp
        jc .r
        push ax
        mov ax, dx
        call nh_map
        pop ax
        xor di, di
        mov ds, ax
        rep movsb
.r:     pop si
        pop es
        pop ds
        ret

; nb_out: CX bytes from the real-mode segment DX to the client's AX:DI
nb_out: push ds
        push es
        push si
        verw ax
        jnz .r
        mov si, di
        call clamp
        jc .r
        push ax
        mov ax, dx
        call nh_map
        pop ax
        push es
        pop ds
        mov es, ax
        xor si, si
        rep movsb
.r:     pop si
        pop es
        pop ds
        ret

; nb_ncbback: block AX's NCB to the client, with the client's own pointers.
; Registers kept (ES too).
nb_ncbback:
        pusha
        push es
        call nh_map
        sub sp, N_SIZE
        mov bx, sp
        push ds
        push es
        push es
        pop ds
        push ss
        pop es
        mov si, NB_NCB
        mov di, bx
        mov cx, N_SIZE / 2
        rep movsw
        pop es
        pop ds
        mov ax, [es:NB_CB1]
        mov [bx+N_BUF], ax
        mov ax, [es:NB_CB1+2]
        mov [bx+N_BUF+2], ax
        cmp word [es:NB_CODE], NC_CHN
        jne .p
        mov ax, [es:NB_CB2]
        mov [bx+N_BUF2], ax
        mov ax, [es:NB_CB2+2]
        mov [bx+N_BUF2+2], ax
.p:     mov ax, [es:NB_POST]
        mov [bx+N_POST], ax
        mov ax, [es:NB_POST+2]
        mov [bx+N_POST+2], ax
        mov di, [es:NB_CNCB]
        mov ax, [es:NB_CNCB+2]
        mov si, bx
        mov cx, N_SIZE
        call cpout
        add sp, N_SIZE
        pop es
        popa
        ret

; nb_back: block AX's buffer, if the driver may have filled it, and NCB to
; the client. As many bytes as the NCB says now, at most what there was room
; for. Registers kept.
nb_back:
        pusha
        push es
        mov si, ax
        call nh_map
        mov bx, [es:NB_CODE]
        cmp bl, NC_IN
        je .n
        cmp bl, NC_CHN
        je .n
        cmp bl, 1Ch             ; (in again)
        je .n
        mov cx, [es:NB_LEN1]    ; (0 for those without a buffer)
        cmp cx, [es:NB_NCB+N_LEN]
        jbe .c
        mov cx, [es:NB_NCB+N_LEN]
.c:     jcxz .n
        lea dx, [si+NB_BUFP]
        mov di, [es:NB_CB1]
        mov ax, [es:NB_CB1+2]
        call nb_out
.n:     mov ax, si
        call nb_ncbback
        pop es
        popa
        ret

; nb_post (from r0_rmx): the driver called nb_entry, BP = the real-mode
; registers: the results to the client. CF if there is nothing to call; else
; SI = the context (r0_call3) with the client's post routine in CS:IP and its
; NCB in ES:BX
nb_post:
        mov ax, [bp+R_EBX]      ; ES:BX, however the driver splits it
        sub ax, NB_NCB
        mov cx, ax
        and cx, 0Fh
        jnz .no
        sar ax, 4
        add ax, [bp+R_ES]
        mov dl, NH_NCB
        call nh_find
        jc .no
        call nh_map
        call nb_back
        mov cx, [es:NB_CNCB]
        mov [si+C_BX], cx
        mov cx, [es:NB_CNCB+2]
        mov [si+C_ES], cx
        mov cx, [es:NB_POST]
        mov [si+C_IP], cx
        mov cx, [es:NB_POST+2]
        mov [si+C_CS], cx
        cmp word [es:NB_ST], NB_SUBM
        mov word [es:NB_ST], NB_DONE
        je .c                   ; (op_netbios frees it)
        call nh_free
.c:     or cx, cx
        jz .no
        clc
        ret
.no:    stc
        ret

; ---------------------------------------------------------------------------
; op_vds: INT 4Bh with AH = 81h, the Virtual DMA Services (IBM/Microsoft,
; version 1.0), which Microsoft's DOSX answers itself, whether or not there is
; a provider in real mode (DX12 04). DOSX's extended memory is where its linear
; addresses say, and above a VCPI server where the page tables say, so locking
; a region means giving its physical address; there is no buffer (8107h: error
; 4; 8108h-810Ah: 0Ah). ES:DI = the DMA descriptor: size, offset, selector,
; buffer id, physical address (or, 8105h, how many regions or pages there is
; room for, how many there are, and those). Errors: CF and AL.
VD_FLAGS equ 7Eh                ; the bits DX may have
VD_64K  equ 10h                 ; not across a 64 KB boundary
VD_128K equ 20h                 ; not across a 128 KB boundary
VD_PAGE equ 40h                 ; 8105h: page table entries
op_vds:
        mov al, [bp+F_AX]
        mov ah, 0Fh             ; no such function
        cmp al, 2
        jb .err
        cmp al, 0Ch
        ja .err
        mov ah, 10h             ; reserved flags
        test word [bp+F_DX], ~VD_FLAGS
        jnz .err
        cmp al, 2
        je .ver
        cmp al, 3
        je .lock
        cmp al, 5
        je near vds_list
        mov ah, 04h             ; no buffer
        cmp al, 7
        je .err
        jb .ok
        mov ah, 0Ah             ; not a buffer's id
        cmp al, 0Ah
        jbe .err
.ok:    jmp clr_cf
.err:   mov [bp+F_AX], ah
        jmp set_cf
.ver:   mov word [bp+F_AX], 0100h
        mov word [bp+F_BX], 0002h
        mov word [bp+F_CX], 0001h
        mov word [bp+F_DX], 0008h
        mov word [bp+F_SI], 0   ; the buffer's size
        mov word [bp+F_DI], 0
        jmp .ok
.lock:  mov cx, 10h
        call vds_dds
        jc .err
        call vds_run
        mov ah, 01h             ; not in one piece
        mov cx, [vd_run]
        mov dx, [vd_run+2]
        cmp cx, [vd_len]
        jne .short
        cmp dx, [vd_len+2]
        jne .short
        ; the bytes to the boundary it may not cross: SI:CX
        test byte [bp+F_DX], VD_64K | VD_128K
        jz .fits
        mov cx, [vd_phys]
        mov si, [vd_phys+2]
        and si, 1
        test byte [bp+F_DX], VD_128K
        jnz .b
        xor si, si
.b:     not cx
        not si
        and si, 1
        test byte [bp+F_DX], VD_128K
        jnz .b1
        xor si, si
.b1:    add cx, 1
        adc si, 0
        mov dx, si
        mov ah, 02h             ; across one
        cmp dx, [vd_len+2]
        jb .short
        ja .fits
        cmp cx, [vd_len]
        jb .short
.fits:  mov cx, [vd_phys]
        mov [es:di+0Ch], cx
        mov cx, [vd_phys+2]
        mov [es:di+0Eh], cx
        mov word [es:di+0Ah], 0 ; no buffer
        jmp .ok
.short: mov [es:di], cx         ; how much would do
        mov [es:di+2], dx
        jmp .err

; vds_dds: the client's descriptor (ES:DI after), CX bytes of it that must be
; writable: [vd_lin], [vd_len]. CF and AH = 7 if it or its region is not there
vds_dds:
        mov ax, [bp+F_ES]
        mov si, [bp+F_DI]
        mov dl, 1
        call uchk
        jc .no
        mov es, ax
        mov di, si
        mov ax, [es:di]
        mov [vd_len], ax
        mov ax, [es:di+2]
        mov [vd_len+2], ax
        mov ax, [es:di+8]
        call sel_base
        jc .no
        add ax, [es:di+4]
        adc dx, [es:di+6]
        mov [vd_lin], ax
        mov [vd_lin+2], dx
        clc
        ret
.no:    mov ah, 07h             ; not a region
        stc
        ret

; vds_run: [vd_phys] = where [vd_lin] is, [vd_run] = how many of the [vd_len]
; bytes from there on are in one piece
vds_run:
        push ax
        mov ax, [vd_lin]
        mov [vd_phys], ax
        mov ax, [vd_lin+2]
        mov [vd_phys+2], ax
        mov ax, [vd_len]
        mov [vd_run], ax
        mov ax, [vd_len+2]
        mov [vd_run+2], ax
        cmp byte [vcpi], 0
        je .d
        cpu 386
        push ebx
        push ecx
        push edx
        push eax
        mov ebx, [vd_lin]
        call vp_phys_of
        jc .f                   ; (not mapped: nothing of it)
        mov [vd_phys], eax
        mov ecx, 1000h          ; to the page's end
        mov edx, ebx
        and edx, 0FFFh
        sub ecx, edx
.l:     cmp ecx, [vd_len]
        jae .all
        mov edx, eax            ; the next page behind it?
        lea ebx, [ecx+0]
        add ebx, [vd_lin]
        call vp_phys_of
        jc .part
        mov edx, [vd_phys]
        add edx, ecx
        cmp eax, edx
        jne .part
        add ecx, 1000h
        jmp .l
.f:     xor ecx, ecx
.part:  mov [vd_run], ecx
.all:   pop eax
        pop edx
        pop ecx
        pop ebx
        cpu 286
.d:     pop ax
        ret

; vds_list: 8105h: the region's pieces, or with VD_PAGE its pages as page
; table entries and BX = the offset in the first. Counted first, then written
; if there is room; if not, error 9 and the size there is room for.
vds_list:
        mov cx, 10h
        call vds_dds
        jc near .err
        mov ax, [vd_lin]        ; (from the page's start)
        and ax, 0FFFh
        mov [vd_off], ax
        test byte [bp+F_DX], VD_PAGE
        jz .cnt
        xor ax, [vd_lin]
        mov [vd_lin], ax
        mov ax, [vd_off]
        add [vd_len], ax
        adc word [vd_len+2], 0
.cnt:   mov ax, [vd_lin]        ; kept for the second pass
        mov [vd_lin0], ax
        mov ax, [vd_lin+2]
        mov [vd_lin0+2], ax
        mov ax, [vd_len]
        mov [vd_len0], ax
        mov ax, [vd_len+2]
        mov [vd_len0+2], ax
        xor ax, ax
        mov [vd_fit], ax
        mov [vd_fit+2], ax
        xor cx, cx              ; CX = pieces
.c:     call .piece
        jc near .nomap
        cmp cx, [es:di+0Ch]
        jae .c1
        mov ax, [vd_run]
        add [vd_fit], ax
        mov ax, [vd_run+2]
        adc [vd_fit+2], ax
.c1:    inc cx
        call .next
        jnz .c
        mov [es:di+0Eh], cx
        mov ax, cx
        mov ah, 09h
        cmp cx, [es:di+0Ch]
        jbe .room
        ; too many
        test byte [bp+F_DX], VD_PAGE
        jz .ss
        push ax                 ; (whole pages: 4 KB each)
        mov ax, [es:di+0Ch]
        mov dx, 1000h
        mul dx
        mov [vd_fit], ax
        mov [vd_fit+2], dx
        pop ax
.ss:    mov dx, [vd_fit]
        mov [es:di], dx
        mov dx, [vd_fit+2]
        mov [es:di+2], dx
.err:   mov [bp+F_AX], ah
        jmp set_cf
.nomap: mov ah, 07h
        jmp .err
.room:  ; the table itself must be there
        mov ax, cx
        shl ax, 2
        test byte [bp+F_DX], VD_PAGE
        jnz .t
        shl ax, 1
.t:     add ax, 10h
        mov cx, ax
        mov ax, es
        mov si, di
        mov dl, 1
        call uchk
        mov ah, 07h
        jc .err
        mov ax, [vd_lin0]
        mov [vd_lin], ax
        mov ax, [vd_lin0+2]
        mov [vd_lin+2], ax
        mov ax, [vd_len0]
        mov [vd_len], ax
        mov ax, [vd_len0+2]
        mov [vd_len+2], ax
        add di, 10h
.w:     call .piece
        mov ax, [vd_phys]
        test byte [bp+F_DX], VD_PAGE
        jz .w1
        or al, 1
.w1:    stosw
        mov ax, [vd_phys+2]
        stosw
        test byte [bp+F_DX], VD_PAGE
        jnz .w2
        mov ax, [vd_run]
        stosw
        mov ax, [vd_run+2]
        stosw
.w2:    call .next
        jnz .w
        test byte [bp+F_DX], VD_PAGE
        jz .ok
        mov ax, [vd_off]
        mov [bp+F_BX], ax
.ok:    jmp clr_cf

; .piece: [vd_phys], [vd_run]: the next piece, a page at most with VD_PAGE; CF
; if its memory is not there
.piece: call vds_run
        test byte [bp+F_DX], VD_PAGE
        jz .p1
        cmp word [vd_run+2], 0
        jne .pg
        cmp word [vd_run], 1000h
        jbe .p1
.pg:    mov word [vd_run], 1000h
        mov word [vd_run+2], 0
.p1:    mov ax, [vd_run]        ; nothing although there should be?
        or ax, [vd_run+2]
        jnz .p2
        mov ax, [vd_len]
        or ax, [vd_len+2]
        jz .p2
        stc
        ret
.p2:    clc
        ret
; .next: past the piece; ZF: that was all
.next:  mov ax, [vd_run]
        add [vd_lin], ax
        push ax
        mov ax, [vd_run+2]
        adc [vd_lin+2], ax
        pop ax
        sub [vd_len], ax
        mov ax, [vd_run+2]
        sbb [vd_len+2], ax
        mov ax, [vd_len]
        or ax, [vd_len+2]
        ret
