; vx19.asm - VX19.COM: what the EMS, XMS and VDS drivers of a DOS box do
; with arguments a program should not pass (an outside audit of w16's
; WIN386, docs/notes/win386-audit-b-triage.md): region lengths past 1 MB,
; offsets past a page, overlapping moves, buffers that run past the first
; megabyte, offsets that wrap. Run in a box under Windows 3.1's WIN386 and
; w16's (tests/v86mmrun.sh with V86MM_PROG=VX19, V86MM_TAIL the group).
; One line per call, to the screen and VX19.LOG (appended), each written
; before the call ("try ...") and after it, so that a run that ends the
; box or Windows shows where. The command tail's first letter picks the
; group:
;   S  the calls 3.1 survives: EMS 57h's checks (length 0, a type that is
;      not 0 or 1, an offset past 16 KB, a handle and a page that are not
;      there, a region past the handle's end, past 1 MB), overlapping moves
;      and exchanges (the bytes moved shown), 50h by segment not on a page,
;      47h/51h/48h (a map restored after its pages went), XMS 0Bh from past
;      the HMA's end, VDS 8105h with a table too small, 8109h past the
;      buffer
;   A  EMS 57h, conventional to conventional, 2 MB long
;   B  EMS 57h, conventional to expanded, 80000000h bytes
;   C  VDS 8109h, the buffer offset FFFF0000h and 64 KB (the end wraps)
;   D  VDS 810Ah into FFFF:FFF0, 4 KB (past 110000h)
;   E  EMS 5400h into FFFF:FFF8 (10 bytes per handle, past 110000h)
;   F  EMS 4Dh into FFFF:FFFC
;   H  XMS 0Bh from a 1 KB block, offset 16, FFFFFFF0h bytes, to another
;   T  timing: EMS 57h moves of 256 KB, 16 times (BIOS ticks)
; Black box (ARCHITECTURE.md 3): the published LIM EMS 4.0, XMS 2.0 and
; Virtual DMA Services specifications' functions and status codes.
        bits 16
        cpu 386
        org 100h

start:  mov dx, logname
        mov ax, 3D02h
        int 21h
        jnc .open
        mov dx, logname
        xor cx, cx
        mov ah, 3Ch
        int 21h
        jc .nolog
.open:  mov [logh], ax
        mov bx, ax
        xor cx, cx
        xor dx, dx
        mov ax, 4202h
        int 21h
.nolog: mov si, 81h
.sk:    lodsb
        cmp al, ' '
        je .sk
        cmp al, 13
        jne .g
        mov al, 'S'
.g:     and al, 0DFh
        mov [grp], al
        mov si, m_start
        call puts
        call putc
        call crlf
        call setup
        mov al, [grp]
        mov si, groups
.find:  cmp byte [si], 0
        je .done
        cmp al, [si]
        je .run
        add si, 3
        jmp .find
.run:   call [si + 1]
.done:  call cleanup
        mov si, m_end
        call puts
        mov bx, [logh]
        cmp bx, -1
        je .x
        mov ah, 3Eh
        int 21h
.x:     mov ax, 4C00h
        int 21h

groups: db 'S'
        dw g_safe
        db 'A'
        dw g_a
        db 'B'
        dw g_b
        db 'C'
        dw g_c
        db 'D'
        dw g_d
        db 'E'
        dw g_e
        db 'F'
        dw g_f
        db 'H'
        dw g_h
        db 'T'
        dw g_t
        db 0

; ---------------------------------------------------------------- set up
; EMS: a 4-page handle and a 1-page one; XMS: two 1 KB blocks
setup:  mov ax, 3567h
        int 21h
        mov di, 0Ah
        mov si, emmname
        mov cx, 8
        repe cmpsb
        push cs
        pop es
        jne .noems
        mov byte [ems], 1
        mov ah, 41h
        int 67h
        mov [frame], bx
        mov ah, 43h
        mov bx, 4
        int 67h
        mov [h4], dx
        mov ah, 43h
        mov bx, 1
        int 67h
        mov [h1], dx
.noems: mov ax, 4300h
        int 2Fh
        cmp al, 80h
        jne .noxms
        mov ax, 4310h
        int 2Fh
        mov [xent], bx
        mov [xent + 2], es
        push cs
        pop es
        mov byte [xms], 1
        mov ah, 09h
        mov dx, 1
        call far [xent]
        mov [x1], dx
        mov ah, 09h
        mov dx, 1
        call far [xent]
        mov [x2], dx
.noxms: mov si, m_have
        call puts
        mov al, [ems]
        add al, '0'
        call putc
        mov al, [xms]
        add al, '0'
        call putc
        call crlf
        ret

cleanup:
        cmp byte [ems], 0
        je .x
        mov ah, 45h
        mov dx, [h4]
        int 67h
        mov ah, 45h
        mov dx, [h1]
        int 67h
        cmp byte [xms], 0
        je .x
        mov ah, 0Ah
        mov dx, [x1]
        call far [xent]
        mov ah, 0Ah
        mov dx, [x2]
        call far [xent]
.x:     ret

; ---------------------------------------------------------------- EMS 57h
; the move structure: mv_len, then source and destination (type, handle,
; offset, segment or page)
; set: EAX length; BL/BH types; CX/DX handles; SI/DI offsets; [t_sseg],
; [t_dseg] segments or pages
mvset:  mov [mv_len], eax
        mov [mv_st], bl
        mov [mv_dt], bh
        mov [mv_sh], cx
        mov [mv_dh], dx
        mov [mv_so], si
        mov [mv_do], di
        mov ax, [t_sseg]
        mov [mv_ss], ax
        mov ax, [t_dseg]
        mov [mv_ds], ax
        ret
; 57h AL=[t_al] with the structure; SI the tag: "tag ah=XX"
mvdo:   push si
        call try
        mov si, mv_len
        mov ah, 57h
        mov al, [t_al]
        int 67h
        pop si
        call puts
        mov si, m_ah
        call puts
        mov al, ah
        call hex2
        call crlf
        ret
try:    push si
        push si
        mov si, m_try
        call puts
        pop si
        call puts
        call crlf
        pop si
        ret

; a page of the 4-page handle mapped at frame page 0 (BX the page)
map0:   mov ax, 4400h
        mov dx, [h4]
        int 67h
        ret
; the 8 bytes at ES:DI to the log after " =" (ES:DI kept)
bytes8: push si
        push cx
        push di
        mov si, m_eq
        call puts
        mov cx, 8
.l:     mov al, [es:di]
        call hex2
        inc di
        loop .l
        pop di
        pop cx
        pop si
        ret
; 01 02 03 ... 10 at ES:DI
pattern:
        push di
        push cx
        mov al, 1
        mov cx, 16
.l:     stosb
        inc al
        loop .l
        pop cx
        pop di
        ret

g_safe: cmp byte [ems], 0
        je near .xms
        ; length 0
        mov byte [t_al], 0
        mov word [t_sseg], ds
        mov word [t_dseg], ds
        xor eax, eax
        xor bx, bx
        xor cx, cx
        xor dx, dx
        mov si, buf
        mov di, buf + 16
        call mvset
        mov si, m_len0
        call mvdo
        ; a source type of 2
        mov eax, 16
        mov bx, 0002h
        call mvset
        mov si, m_type2
        call mvdo
        ; an expanded offset of 4000h
        mov word [t_sseg], 0
        mov eax, 16
        mov bx, 0001h
        mov cx, [h4]
        mov si, 4000h
        mov di, buf
        call mvset
        mov si, m_off4k
        call mvdo
        ; handle 7Fh (not there)
        mov eax, 16
        mov bx, 0001h
        mov cx, 7Fh
        xor si, si
        mov di, buf
        call mvset
        mov si, m_badh
        call mvdo
        ; page 4 of the 4-page handle
        mov word [t_sseg], 4
        mov eax, 16
        mov bx, 0001h
        mov cx, [h4]
        xor si, si
        mov di, buf
        call mvset
        mov si, m_page4
        call mvdo
        ; the 1-page handle's last 16 bytes and 16 past them
        mov word [t_sseg], 0
        mov eax, 32
        mov bx, 0001h
        mov cx, [h1]
        mov si, 3FF0h
        mov di, buf
        call mvset
        mov si, m_pastend
        call mvdo
        ; 32 bytes from FFFF:0000 (past 1 MB)
        mov word [t_sseg], 0FFFFh
        mov word [t_dseg], ds
        mov eax, 32
        xor bx, bx
        xor cx, cx
        xor dx, dx
        xor si, si
        mov di, buf
        call mvset
        mov si, m_wrap
        call mvdo
        ; the same to the 4-page handle's page 0, and from FFFF:FFF0 (its
        ; end past 110000h)
        mov word [t_dseg], 0
        mov eax, 32
        mov bx, 0100h
        xor cx, cx
        mov dx, [h4]
        xor si, si
        xor di, di
        call mvset
        mov si, m_wrape
        call mvdo
        mov eax, 32
        mov bx, 0100h
        mov si, 0FFF0h
        xor di, di
        call mvset
        mov si, m_wrape2
        call mvdo
        ; and to conventional memory at FFFF:FFF0 from the handle
        mov word [t_sseg], 0
        mov word [t_dseg], 0FFFFh
        mov eax, 32
        mov bx, 0001h
        mov cx, [h4]
        xor dx, dx
        xor si, si
        mov di, 0FFF0h
        call mvset
        mov si, m_wrape3
        call mvdo
        ; overlapping, conventional: buf -> buf+2, 8 bytes
        mov di, buf
        call pattern
        mov word [t_sseg], ds
        mov word [t_dseg], ds
        mov eax, 8
        xor bx, bx
        mov si, buf
        mov di, buf + 2
        call mvset
        mov si, m_ovc
        call mvdo
        mov di, buf
        call try_bytes
        ; overlapping, the other way: buf+2 -> buf
        mov di, buf
        call pattern
        mov eax, 8
        xor bx, bx
        mov si, buf + 2
        mov di, buf
        call mvset
        mov si, m_ovcd
        call mvdo
        mov di, buf
        call try_bytes
        ; overlapping, expanded: page 0 offset 0 -> offset 2 of the same
        ; handle, 8 bytes; then the page read through the frame
        xor bx, bx
        call map0
        push es
        mov es, [frame]
        xor di, di
        call pattern
        pop es
        mov byte [t_al], 0
        mov word [t_sseg], 0
        mov word [t_dseg], 0
        mov eax, 8
        mov bx, 0101h
        mov cx, [h4]
        mov dx, [h4]
        xor si, si
        mov di, 2
        call mvset
        mov si, m_ove
        call mvdo
        push es
        mov es, [frame]
        xor di, di
        call try_bytes
        pop es
        ; an overlapping exchange, expanded
        push es
        mov es, [frame]
        xor di, di
        call pattern
        pop es
        mov byte [t_al], 1
        mov si, m_ovx
        call mvdo
        push es
        mov es, [frame]
        xor di, di
        call try_bytes
        pop es
        ; overlapping downwards, expanded: offset 2 -> offset 0
        push es
        mov es, [frame]
        xor di, di
        call pattern
        pop es
        mov byte [t_al], 0
        mov eax, 8
        mov bx, 0101h
        mov cx, [h4]
        mov dx, [h4]
        mov si, 2
        xor di, di
        call mvset
        mov si, m_oved
        call mvdo
        push es
        mov es, [frame]
        xor di, di
        call try_bytes
        pop es
        ; overlapping across pages, expanded: the handle's page 0 offset
        ; 10h to page 0 offset 12h, 4000h bytes (both run into page 1)
        mov eax, 4000h
        mov si, 10h
        mov di, 12h
        call mvset
        mov si, m_ovep
        call mvdo
        ; an overlapping exchange, conventional
        mov di, buf
        call pattern
        mov word [t_sseg], ds
        mov word [t_dseg], ds
        mov eax, 8
        xor bx, bx
        mov si, buf
        mov di, buf + 4
        call mvset
        mov si, m_ovxc
        call mvdo
        mov di, buf
        call try_bytes
        ; expanded to conventional and back where they meet: the frame's
        ; page 0 (the handle's page 0 is mapped there) to the handle's page 0
        mov byte [t_al], 0
        mov ax, [frame]
        mov [t_sseg], ax
        mov word [t_dseg], 0
        mov eax, 16
        mov bx, 0100h
        xor cx, cx
        mov dx, [h4]
        xor si, si
        xor di, di
        call mvset
        mov si, m_ovce
        call mvdo
        ; 50h by segment: frame + 100h (not a page's start)
        mov si, m_50mis
        call try
        mov word [pairs], 0
        mov ax, [frame]
        add ax, 100h
        mov [pairs + 2], ax
        mov si, pairs
        mov cx, 1
        mov dx, [h4]
        mov ax, 5001h
        int 67h
        mov si, m_50mis
        call puts
        mov si, m_ah
        call puts
        mov al, ah
        call hex2
        call crlf
        ; 47h with page 3 mapped at frame page 3, 51h to 1 page, 48h:
        ; what frame page 3 shows then
        mov ax, 4403h
        mov bx, 3
        mov dx, [h4]
        int 67h
        push es
        mov es, [frame]
        mov byte [es:0C000h], 5Ah
        pop es
        mov si, m_save
        call try
        mov ah, 47h
        mov dx, [h4]
        int 67h
        mov si, m_save
        call ahline
        mov si, m_shrink
        call try
        mov ah, 51h
        mov bx, 1
        mov dx, [h4]
        int 67h
        mov si, m_shrink
        call ahline
        mov si, m_rest
        call try
        mov ah, 48h
        mov dx, [h4]
        int 67h
        mov si, m_rest
        call puts
        mov si, m_ah
        call puts
        mov al, ah
        call hex2
        mov si, m_mark
        call puts
        push es
        mov es, [frame]
        mov al, '0'
        cmp byte [es:0C000h], 5Ah
        jne .nm
        mov al, '1'
.nm:    pop es
        call putc
        call crlf
        mov ah, 51h                     ; back to 4 pages
        mov bx, 4
        mov dx, [h4]
        int 67h
.xms:   cmp byte [xms], 0
        je near .vds
        ; XMS 0Bh from FFFF:FFF0 (past 110000h), 256 bytes, to block 1
        mov dword [xm_len], 256
        mov word [xm_sh], 0
        mov dword [xm_so], 0FFFFFFF0h
        mov ax, [x1]
        mov [xm_dh], ax
        mov dword [xm_do], 0
        mov si, m_xhi
        call xmove
        ; XMS 0Bh, length 0
        mov dword [xm_len], 0
        mov si, m_xlen0
        call xmove
.vds:   ; VDS: 8105h with one entry for two pages' table entries (bit 6)
        mov si, m_v05p
        call try
        mov dword [edds], 2000h
        mov ax, ds
        movzx eax, ax
        shl eax, 4
        add eax, buf2
        add eax, 0FFFh
        and eax, 0FFFFF000h
        mov [edds + 4], eax
        mov word [edds + 8], 0
        mov word [edds + 0Ch], 1
        mov word [edds + 0Eh], 0
        call sentfill
        mov di, edds
        mov dx, 40h
        mov ax, 8105h
        int 4Bh
        mov si, m_v05p
        call vtag
        call vdsline
        ; 8105h with no entries, regions
        mov si, m_v05z
        call try
        mov dword [edds], 1000h
        mov word [edds + 0Ch], 0
        mov word [edds + 0Eh], 0
        call sentfill
        mov di, edds
        xor dx, dx
        mov ax, 8105h
        int 4Bh
        mov si, m_v05z
        call vtag
        call vdsline
        ; 8105h, one region entry for a region from 9F000h to A0FFFh
        mov si, m_v05v
        call try
        mov dword [edds], 2000h
        mov dword [edds + 4], 9F000h
        mov word [edds + 0Ch], 1
        mov word [edds + 0Eh], 0
        call sentfill
        mov di, edds
        xor dx, dx
        mov ax, 8105h
        int 4Bh
        mov si, m_v05v
        call vtag
        call vdsline
        ; the same with room for 4
        mov si, m_v05w
        call try
        mov dword [edds], 2000h
        mov word [edds + 0Ch], 4
        mov word [edds + 0Eh], 0
        call sentfill
        mov di, edds
        xor dx, dx
        mov ax, 8105h
        int 4Bh
        mov si, m_v05w
        call vtag
        call vdsline
        ; 8107h a 1 KB buffer, then 8109h at offset 00010000h, 16 bytes
        ; (past it), then 8108h
        call vbuf
        jc .nob
        mov si, m_v09
        call try
        mov dword [dds], 16
        mov bx, 1
        xor cx, cx
        mov di, dds
        xor dx, dx
        mov ax, 8109h
        int 4Bh
        mov si, m_v09
        call vtag
        call vdsline2
        call vfree
.nob:   ret

; an XMS move with xm_*; SI the tag
xmove:  push si
        call try
        mov si, xm_len
        mov ah, 0Bh
        mov bl, 0
        call far [xent]
        pop si
        call puts
        mov si, m_ax
        call puts
        call hex4
        mov si, m_bl
        call puts
        mov al, bl
        call hex2
        call crlf
        ret

; the tag at SI, flags and registers kept
vtag:   pushf
        call puts
        popf
        ret

; "tag ah=XX" with AH
ahline: call puts
        mov si, m_ah
        call puts
        mov al, ah
        call hex2
        call crlf
        ret
; "  bytes =..." at ES:DI
try_bytes:
        mov si, m_bytes
        call puts
        call bytes8
        call crlf
        ret

; after a VDS call: CF, AL, the EDDS's size and used, DX, BX
; and ZF, and which of the table's first 8 dwords were written (w) or
; left as sentfill made them (u)
vdsline:
        pushf
        pop word [vfl]
        mov [vax], ax
        mov [vbx], bx
        mov [vdx], dx
        mov si, m_cf
        call puts
        mov al, [vfl]
        and al, 1
        add al, '0'
        call putc
        mov si, m_zf
        call puts
        mov al, [vfl]
        shr al, 6
        and al, 1
        add al, '0'
        call putc
        mov si, m_al
        call puts
        mov al, [vax]
        call hex2
        mov si, m_size
        call puts
        mov eax, [edds]
        call hex8
        mov si, m_used
        call puts
        mov ax, [edds + 0Eh]
        call hex4
        mov si, m_dx
        call puts
        mov ax, [vdx]
        call hex4
        mov si, m_bx
        call puts
        mov ax, [vbx]
        call hex4
        mov si, m_tab
        call puts
        mov bx, edds + 10h
        mov cx, 8
.t:     mov al, 'u'
        cmp dword [bx], 0EEEEEEEEh
        je .u
        mov al, 'w'
.u:     call putc
        add bx, 4
        loop .t
        call crlf
        ret
sentfill:
        push di
        push cx
        push ax
        mov di, edds + 10h
        mov cx, 32
        mov al, 0EEh
        rep stosb
        pop ax
        pop cx
        pop di
        ret
; CF and AL only
vdsline2:
        pushf
        push ax
        mov si, m_cf
        call puts
        pop ax
        popf
        push ax
        mov al, '0'
        jnc .c
        mov al, '1'
.c:     call putc
        mov si, m_al
        call puts
        pop ax
        call hex2
        call crlf
        ret

; 8107h: a 1 KB buffer for dds (the region: buf2); CF if none
vbuf:   mov si, m_v07
        call try
        mov dword [dds], 400h
        mov ax, ds
        movzx eax, ax
        shl eax, 4
        add eax, buf2
        mov [dds + 4], eax
        mov word [dds + 8], 0
        mov word [dds + 0Ah], 0
        mov di, dds
        xor dx, dx
        mov ax, 8107h
        int 4Bh
        pushf
        mov si, m_v07
        call vtag
        call vdsline2
        popf
        ret
vfree:  mov di, dds
        xor dx, dx
        mov ax, 8108h
        int 4Bh
        ret

; ---------------------------------------------------------------- the rest
g_a:    cmp byte [ems], 0
        je .x
        mov byte [t_al], 0
        mov word [t_sseg], 1000h
        mov word [t_dseg], 2000h
        mov eax, 200000h
        xor bx, bx
        xor cx, cx
        xor dx, dx
        xor si, si
        xor di, di
        call mvset
        mov si, m_a
        call mvdo
.x:     ret

g_b:    cmp byte [ems], 0
        je .x
        mov byte [t_al], 0
        mov word [t_sseg], 1000h
        mov word [t_dseg], 0
        mov eax, 80000000h
        mov bx, 0100h
        xor cx, cx
        mov dx, [h4]
        xor si, si
        xor di, di
        call mvset
        mov si, m_b
        call mvdo
.x:     ret

g_c:    call vbuf
        jc .x
        mov si, m_c
        call try
        mov dword [dds], 10000h
        mov bx, 0FFFFh
        xor cx, cx
        mov di, dds
        xor dx, dx
        mov ax, 8109h
        int 4Bh
        mov si, m_c
        call vtag
        call vdsline2
        call vfree
.x:     ret

g_d:    call vbuf
        jc .x
        mov si, m_d
        call try
        mov dword [dds], 1000h
        mov dword [dds + 4], 0FFF0h
        mov word [dds + 8], 0FFFFh
        xor bx, bx
        xor cx, cx
        mov di, dds
        xor dx, dx
        mov ax, 810Ah
        int 4Bh
        mov si, m_d
        call vtag
        call vdsline2
        mov dword [dds], 400h           ; (8108h: the size it was given)
        call vfree
.x:     ret

g_e:    cmp byte [ems], 0
        je .x
        mov si, m_e
        call try
        push es
        mov ax, 0FFFFh
        mov es, ax
        mov di, 0FFF8h
        mov ax, 5400h
        int 67h
        pop es
        mov si, m_e
        call ahline
.x:     ret

g_f:    cmp byte [ems], 0
        je .x
        mov si, m_f
        call try
        push es
        mov ax, 0FFFFh
        mov es, ax
        mov di, 0FFFCh
        mov ah, 4Dh
        int 67h
        pop es
        mov si, m_f
        call ahline
.x:     ret

g_h:    cmp byte [xms], 0
        je .x
        mov dword [xm_len], 0FFFFFFF0h
        mov ax, [x1]
        mov [xm_sh], ax
        mov dword [xm_so], 16
        mov ax, [x2]
        mov [xm_dh], ax
        mov dword [xm_do], 16
        mov si, m_h
        call xmove
.x:     ret

; 16 moves of 256 KB from conventional memory (2000:0000) to 16 pages of
; a handle of their own: the ticks they took
g_t:    cmp byte [ems], 0
        je .x
        mov ah, 43h
        mov bx, 16
        int 67h
        test ah, ah
        jnz .x
        mov [ht], dx
        mov byte [t_al], 0
        mov word [t_sseg], 2000h
        mov word [t_dseg], 0
        mov eax, 40000h
        mov bx, 0100h
        xor cx, cx
        mov dx, [ht]
        xor si, si
        xor di, di
        call mvset
        push es
        xor ax, ax
        mov es, ax
        mov ebx, [es:46Ch]
        pop es
        mov [t0], ebx
        mov cx, 16
.l:     push cx
        mov si, mv_len
        mov ax, 5700h
        int 67h
        pop cx
        loop .l
        mov [t_al], ah
        push es
        xor ax, ax
        mov es, ax
        mov ebx, [es:46Ch]
        pop es
        sub ebx, [t0]
        push ebx
        mov si, m_t
        call puts
        mov si, m_ah
        call puts
        mov al, [t_al]
        call hex2
        mov si, m_ticks
        call puts
        pop eax
        call hex8
        call crlf
        mov ah, 45h
        mov dx, [ht]
        int 67h
.x:     ret

; ---------------------------------------------------------------- output
puts:   push ax
        push bx
        push cx
        push dx
        mov dx, si
        xor cx, cx
.l:     cmp byte [si], 0
        je .w
        inc si
        inc cx
        jmp .l
.w:     jcxz .r
        push cx
        push dx
        mov bx, 1
        mov ah, 40h
        int 21h
        pop dx
        pop cx
        mov bx, [logh]
        cmp bx, -1
        je .r
        mov ah, 40h
        int 21h
        mov ah, 68h                     ; committed now: a run that ends shows how far it got
        int 21h
.r:     pop dx
        pop cx
        pop bx
        pop ax
        ret

putc:   push si
        mov [cbuf], al
        mov si, cbuf
        call puts
        pop si
        ret

hex2:   push si
        push ax
        mov si, hbuf
        mov ah, al
        shr al, 4
        call .d
        mov al, ah
        and al, 15
        call .d
        mov byte [si], 0
        mov si, hbuf
        call puts
        pop ax
        pop si
        ret
.d:     add al, '0'
        cmp al, '9'
        jbe .s
        add al, 7
.s:     mov [si], al
        inc si
        ret

hex4:   push ax
        mov al, ah
        call hex2
        pop ax
        call hex2
        ret

hex8:   push eax
        shr eax, 16
        call hex4
        pop eax
        call hex4
        ret

crlf:   push si
        mov si, m_crlf
        call puts
        pop si
        ret

logname db 'VX19.LOG', 0
logh    dw -1
grp     db 0
ems     db 0
xms     db 0
frame   dw 0
h4      dw 0
h1      dw 0
ht      dw 0
x1      dw 0
x2      dw 0
xent    dd 0
t0      dd 0
t_al    db 0
t_sseg  dw 0
t_dseg  dw 0
hbuf    db 0, 0, 0
cbuf    db 0, 0
emmname db 'EMMXXXX0'
mv_len  dd 0
mv_st   db 0
mv_sh   dw 0
mv_so   dw 0
mv_ss   dw 0
mv_dt   db 0
mv_dh   dw 0
mv_do   dw 0
mv_ds   dw 0
xm_len  dd 0
xm_sh   dw 0
xm_so   dd 0
xm_dh   dw 0
xm_do   dd 0
pairs   dw 0, 0
dds     times 16 db 0
edds    times 16 + 8 * 8 db 0
m_start db 'VX19 start ', 0
m_end   db 'VX19 end', 13, 10, 0
m_have  db 'have ems/xms ', 0
m_try   db 'try ', 0
m_crlf  db 13, 10, 0
m_ah    db ' ah=', 0
m_ax    db ' ax=', 0
m_al    db ' al=', 0
m_bl    db ' bl=', 0
m_bx    db ' bx=', 0
m_dx    db ' dx=', 0
m_cf    db ' cf=', 0
m_eq    db ' =', 0
m_size  db ' size=', 0
m_used  db ' used=', 0
m_mark  db ' marker=', 0
m_ticks db ' ticks=', 0
m_bytes db 'bytes', 0
m_len0  db 'e57 len0', 0
m_type2 db 'e57 type2', 0
m_off4k db 'e57 off4000', 0
m_badh  db 'e57 badhandle', 0
m_page4 db 'e57 page4', 0
m_pastend db 'e57 pastend', 0
m_wrap  db 'e57 past1mb', 0
m_wrape db 'e57 past1mb-to-ems', 0
m_wrape2 db 'e57 ffff:fff0-to-ems', 0
m_wrape3 db 'e57 ems-to-ffff:fff0', 0
m_oved  db 'e57 overlap-ems-down', 0
m_ovep  db 'e57 overlap-ems-4000', 0
m_ovc   db 'e57 overlap-conv-up', 0
m_ovcd  db 'e57 overlap-conv-down', 0
m_ove   db 'e57 overlap-ems-up', 0
m_ovx   db 'e57 xchg-overlap-ems', 0
m_ovxc  db 'e57 xchg-overlap-conv', 0
m_ovce  db 'e57 frame-to-its-page', 0
m_50mis db 'e50 seg-not-page', 0
m_save  db 'e47 save', 0
m_shrink db 'e51 to1', 0
m_rest  db 'e48 restore', 0
m_xhi   db 'x0b from-ffff:fff0', 0
m_xlen0 db 'x0b len0', 0
m_v05p  db 'v05 pte-avail1', 0
m_v05z  db 'v05 avail0', 0
m_v05v  db 'v05 9f000-a0fff-avail1', 0
m_v05w  db 'v05 9f000-a0fff-avail4', 0
m_zf    db ' zf=', 0
m_tab   db ' tab=', 0
vfl     dw 0
vax     dw 0
vbx     dw 0
vdx     dw 0
m_v07   db 'v07 1k', 0
m_v09   db 'v09 off10000', 0
m_a     db 'e57 2mb', 0
m_b     db 'e57 80000000', 0
m_c     db 'v09 offffff0000-64k', 0
m_d     db 'v0a to-ffff:fff0', 0
m_e     db 'e5400 at-ffff:fff8', 0
m_f     db 'e4d at-ffff:fffc', 0
m_h     db 'x0b off16-fffffff0', 0
m_t     db 'e57 16x256k', 0
buf     times 32 db 0
buf2    times 8192 + 4096 db 0
