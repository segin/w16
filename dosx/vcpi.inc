; vcpi.inc - running above a V86-mode memory manager (EMM386.EXE) through
; VCPI (Virtual Control Program Interface 1.0: INT 67h AX=DE00h presence,
; DE01h the protected-mode interface, DE0Ah the 8259s' vectors, DE0Ch the
; mode switches).
;
; Windows 3.1's DOSX does the same (DX1 and Windows under its EMM386.EXE
; NOEMS in QEMU, tests/dosxqemu.sh: the MSW has PE set before DOSX, CR0.PG
; set in Windows, the IDT at linear 80004000h, so its extended memory is
; mapped at 80000000h). w16's keeps linear and physical addresses the same
; as long as the server leaves their entries of the first page table free
; (DMA then works as without EMM386); else it maps the extended memory at
; 80000000h too.
;
; The page tables lie at the start of the lowest XMS block (vp_phys): the
; directory, the first table (the server's entries, DE01h, and ours), a
; table for each 4 MB up to the end of the last XMS block, then VP_SPARE
; tables for INT 31h 0800h (memory of adapters above that).

VP_SPARE        equ 4
G_VSRV          equ 0E8h                ; the server's three descriptors
VP_OFFS         equ 8000h               ; high word of the other mapping

        cpu 386

; vcpi_find (real mode, the processor in V86 mode): CF if there is no VCPI
; server or it has moved the interrupt controllers' vectors
vcpi_find:
        cmp byte [is386], 0
        je .no
        push es
        xor ax, ax
        mov es, ax
        mov eax, [es:67h*4]
        pop es
        or eax, eax
        jz .no
        mov ax, 0DE00h
        int 67h
        or ah, ah
        jnz .no
        mov ax, 0DE0Ah
        int 67h
        or ah, ah
        jnz .no
        cmp bx, 08h
        jne .no
        cmp cx, 70h
        jne .no
        mov byte [vcpi], 1
        clc
        ret
.no:    stc
        ret

; vp_need (real mode): ECX = bytes the page tables take at the start of the
; lowest block, their alignment included; [vp_n] = tables up to the end of
; the highest block. EAX, EBX changed.
vp_need:
        movzx ebx, byte [xb_n]
        mov eax, [xb_end+ebx*4-4]
        dec eax
        shr eax, 22
        inc eax
        mov [vp_n], ax
        mov ecx, eax
        add ecx, 2 + VP_SPARE + 1
        shl ecx, 12
        ret

; vp_build (real mode): the page tables; the blocks' addresses (xb_lin,
; xb_end) become linear ones and [emb_lin] = what follows the tables. CF
; on failure.
vp_build:
        pushad
        push es
        push ds
        pop es
        cld
        ; a 4 KB page in the transfer buffer (8 KB), aligned
        mov eax, [imglin]
        add eax, tbuf
        neg eax
        and eax, 0FFFh
        add ax, tbuf
        mov [vp_pg], ax
        mov eax, [xb_lin]
        add eax, 0FFFh
        and eax, 0FFFFF000h
        mov [vp_phys], eax
        ; the server's part of the first page table, its descriptors, its
        ; entry point
        call .zero
        mov di, [vp_pg]
        mov si, vp_desc
        mov ax, 0DE01h
        int 67h
        cld
        or ah, ah
        jnz .fail
        mov [vp_far], ebx
        mov ax, di
        sub ax, [vp_pg]
        shr ax, 2
        movzx eax, ax           ; the first entry it leaves to us
        mov ecx, eax
        shl ecx, 12
        mov dword [vp_add], 0
%ifndef VP_HIGH                         ; (VP_HIGH: a test build, always)
        cmp ecx, [xb_lin]
        jbe .same
%endif
        mov word [vp_add+2], VP_OFFS
        jmp .first
.same:  mov ebx, eax            ; the rest of the first 4 MB: itself
        shl ebx, 12
        or bl, 7
.f:     cmp ax, 1024
        jae .first
        mov [es:di], ebx
        add ebx, 1000h
        add di, 4
        inc ax
        jmp .f
.first: mov eax, 1
        call .put
        jc .fail
        ; a table for each further 4 MB
        xor dx, dx
        cmp dword [vp_add], 0
        jne .t
        inc dx
.t:     cmp dx, [vp_n]
        jae .dir
        movzx ebx, dx
        shl ebx, 22
        or bl, 7
        mov di, [vp_pg]
        mov cx, 1024
.te:    mov [di], ebx
        add ebx, 1000h
        add di, 4
        loop .te
        movzx eax, dx
        add eax, 2
        call .put
        jc .fail
        inc dx
        jmp .t
.dir:   call .zero
        mov di, [vp_pg]
        mov eax, [vp_phys]
        add eax, 1007h
        mov [di], eax
        xor dx, dx
        cmp dword [vp_add], 0
        jne .d
        inc dx
.d:     cmp dx, [vp_n]
        jae .ddone
        movzx eax, dx
        mov ebx, eax
        add eax, 2
        shl eax, 12
        add eax, [vp_phys]
        or al, 7
        cmp dword [vp_add], 0
        je .di
        add bx, VP_OFFS >> 6    ; (4 MB each)
        cmp bx, 1024
        jae .fail
.di:    shl bx, 2
        add bx, di
        mov [bx], eax
        inc dx
        jmp .d
.ddone: xor eax, eax
        call .put
        jc .fail
        ; what the switch gets: CR3, GDTR and IDTR, LDTR, TR, CS:EIP
        mov eax, [vp_phys]
        mov [vsw], eax
        mov eax, [imglin]
        lea ebx, [eax+gdtr]
        mov [vsw+4], ebx
        lea ebx, [eax+idtr]
        mov [vsw+8], ebx
        mov word [vsw+12], G_LDT
        mov word [vsw+14], G_TSS
        mov dword [vsw+16], to_pm_v.pm
        mov word [vsw+20], G_HC0
        ; the memory's linear addresses from here on
        movzx cx, byte [xb_n]
        xor bx, bx
        mov eax, [vp_add]
.a:     add [xb_lin+bx], eax
        add [xb_end+bx], eax
        add bx, 4
        loop .a
        movzx ecx, word [vp_n]
        add ecx, 2 + VP_SPARE
        shl ecx, 12
        add ecx, [vp_phys]
        add ecx, eax
        mov [emb_lin], ecx
        mov byte [vp_used], 0
        pop es
        popad
        clc
        ret
.fail:  pop es
        popad
        stc
        ret
.zero:  mov di, [vp_pg]
        xor eax, eax
        mov cx, 1024
        rep stosd
        ret
; .put: the page buffer to page EAX of the tables (XMS 0Bh). CF on failure
.put:   push dx
        shl eax, 12
        add eax, [vp_phys]
        sub eax, [xb_lin]
        mov [vp_mv+12], eax
        mov ax, [xb_h]
        mov [vp_mv+10], ax
        mov dword [vp_mv], 1000h
        mov word [vp_mv+4], 0
        mov ax, [vp_pg]
        mov [vp_mv+6], ax
        mov [vp_mv+8], cs
        mov si, vp_mv
        mov ah, 0Bh
        call far [xms]
        cld
        pop dx
        cmp ax, 1
        je .ok
        stc
        ret
.ok:    clc
        ret

; to_pm_v: to_pm's way in: the server switches the processor (DE0Ch) and
; loads the tables, LDTR and TR. Everything kept but AX, as to_pm.
to_pm_v:
        mov [v_eax], eax
        mov [v_esi], esi
        mov [v_sp], sp
        and byte [gdt + G_TSS + 5], 0FDh        ; not busy
        mov esi, [imglin]
        add esi, vsw
        mov ax, 0DE0Ch
        int 67h
.pm:    mov ax, G_HD0
        mov ss, ax
        movzx esp, word [ss:v_sp]
        mov ds, ax
        mov es, ax
        xor ax, ax
        mov fs, ax
        mov gs, ax
        push word 3002h
        popf
        mov esi, [v_esi]
        mov eax, [v_eax]
        ret

; to_rm_v: to_rm's way out: a far call of the server's 32-bit entry point
; with the V86 registers on the stack (which lies in the first MB) and DS
; over all memory
to_rm_v:
        mov [v_eax], eax
        mov [v_ebx], ebx
        mov [v_sp], sp
        movzx esp, sp
        movzx ebx, sp
        movzx eax, word [rm_gsv]
        push eax
        movzx eax, word [rm_fsv]
        push eax
        movzx eax, word [imgseg]
        push eax                ; DS
        push eax                ; ES
        push eax                ; SS
        push ebx                ; ESP
        push dword 3002h        ; EFLAGS (the server's to set)
        push eax                ; CS
        push dword .rm
        mov ax, G_FLAT
        mov ds, ax
        mov ax, 0DE0Ch
        call dword far [ss:vp_far]
.rm:    mov eax, [cs:v_eax]
        mov ebx, [cs:v_ebx]
        ret

; vp_phys_of (ring 0): EBX = a linear address -> EAX = the physical one; CF if
; nothing is mapped there
vp_phys_of:
        push es
        push esi
        mov ax, G_FLAT
        mov es, ax
        mov esi, ebx
        shr esi, 22
        shl esi, 2
        add esi, [vp_phys]
        add esi, [vp_add]
        mov eax, [es:esi]
        test al, 1
        jz .no
        and eax, 0FFFFF000h
        add eax, [vp_add]
        mov esi, ebx
        shr esi, 10
        and esi, 0FFCh
        add esi, eax
        mov eax, [es:esi]
        test al, 1
        jz .no
        and eax, 0FFFFF000h
        mov esi, ebx
        and esi, 0FFFh
        or eax, esi
        clc
        jmp .r
.no:    stc
.r:     pop esi
        pop es
        ret

; vp_physmap (ring 0): INT 31h 0800h with paging: the memory at BX:CX, SI:DI
; bytes, mapped at its own address, from the spare tables. CF if there is
; none left or the addresses mean something else already.
vp_physmap:
        pushad
        push es
        mov ax, G_FLAT
        mov es, ax
        mov ax, [bp+F_BX]
        shl eax, 16
        mov ax, [bp+F_CX]
        mov ecx, eax            ; the first page
        and ecx, 0FFFFF000h
        mov bx, [bp+F_SI]
        shl ebx, 16
        mov bx, [bp+F_DI]
        or ebx, ebx
        jz .ok
        add eax, ebx
        jc .top
        dec eax
        jmp .last
.top:   or eax, -1              ; to the end of the address space
.last:  and eax, 0FFFFF000h
        mov edx, eax            ; the last page
        cmp edx, ecx
        jb .bad
        mov edi, [vp_phys]
        add edi, [vp_add]       ; the directory, linear
.p:     mov eax, ecx
        shr eax, 22
        lea esi, [edi+eax*4]
        test byte [es:esi], 1
        jnz .have
        ; a spare table, all of its 4 MB
        movzx eax, byte [vp_used]
        cmp al, VP_SPARE
        jae .bad
        inc byte [vp_used]
        movzx ebx, word [vp_n]
        lea eax, [eax+ebx+2]
        shl eax, 12
        push esi
        push ecx
        lea esi, [edi+eax]
        mov ebx, ecx
        and ebx, 0FFC00000h
        or ebx, 7
        mov cx, 1024
.fl:    mov [es:esi], ebx
        add ebx, 1000h
        add esi, 4
        loop .fl
        pop ecx
        pop esi
        add eax, [vp_phys]
        or al, 7
        mov [es:esi], eax
        jmp .n
.have:  ; the entry must map the page to itself
        mov esi, [es:esi]
        and esi, 0FFFFF000h
        add esi, [vp_add]
        mov eax, ecx
        shr eax, 10
        and eax, 0FFCh
        add esi, eax
        mov eax, [es:esi]
        test al, 1
        jnz .chk
        mov eax, ecx
        or al, 7
        mov [es:esi], eax
        jmp .n
.chk:   and eax, 0FFFFF000h
        cmp eax, ecx
        jne .bad
.n:     cmp ecx, edx
        je .ok
        add ecx, 1000h
        jmp .p
.ok:    mov eax, cr3
        mov cr3, eax
        pop es
        popad
        clc
        ret
.bad:   pop es
        popad
        stc
        ret

        cpu 286
