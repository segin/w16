; dswap.asm - DSWAP.EXE for w16: the DOS side of the Standard-mode task
; switcher (ARCHITECTURE.md 9.9).
;
; WIN.COM runs it after WSWAP has swapped Windows out for a DOS program,
; with WSWAP's tail " \x08". The program is in WIN.COM's switcher block
; (path at 189h, tail at 05h, its task record at 17Eh); block 173h says
; whether it is a new one (0) or one swapped out before (its swap file
; number, 10xxh). A new program: DSWAP sets the text screen up (INT 10h
; AX=1202h BL=30h, mode 3, cursor 0607h), shows the MS-DOS Prompt's banner
; when the record asks for it (flag 08h: COMMAND.COM without parameters)
; and runs the program as its child. Alt+Tab, Alt+Esc and Ctrl+Esc while it
; runs switch away: DSWAP saves the program's memory, screen and DOS state
; in ~WOA10xx.TMP in the swap directory and ends; WIN.COM then runs WSWAP
; (Windows) or DSWAP again (another DOS program). When the program ends,
; DSWAP tells WIN.COM (INT 2Fh 4A05h SI=2: its record is freed) and ends.
;
; Observed on Windows 3.1 with the SW1 probe (tests/dos/sw1.asm), black
; box: the order of the INT 2Fh 4A05h calls and the block bytes DSWAP
; writes, the MS-DOS 5 task switcher notifications (create, activate,
; session active, query suspend, suspend, destroy; session 10xxh), the
; text screen it sets, the banner's bytes, Alt+Tab's title screen (INT 10h
; calls: the screen in 70h, a blue bar on row 1 from column 2 to 77, the
; title centred in 1Fh), the swap file (name, hidden and read-only, deleted
; when read back). Microsoft's DSWAP.EXE was never disassembled. What is
; saved and how is w16's own: Windows 3.1's DSWAP loads the 286 grabber
; (block 87h) for the screen; w16's saves the screen itself (text modes,
; CGA, EGA/VGA planar modes and mode 13h; UNVERIFIED: fonts and register
; states other than the DAC and the attribute palette) and does not need
; a grabber.
;
; Layout as WSWAP's: R, the loader, after the PSP; T, the rest, saved with
; the program (R reads it back at a resume and jumps into it); the start-up
; code, given back before the program runs.
;
; Public domain (CC0 1.0, LICENSE).

        bits 16
        cpu 286
        org 100h

%include "swap.inc"

start:  jmp t_init

; ========================================================================
; R: the loader
; ========================================================================

r_name:     times PATHMAX db 0  ; the swap file
r_hdr:                          ; its header
rh_magic:   db 'w16D'
rh_mcb:     times 16 db 0       ; our MCB before the switch
rh_psp2e:   dd 0                ; our PSP's 2Eh (DOS's saved SS:SP)
rh_tseg:    dw 0                ; T's segment
rh_vlen:    dw 0                ; the screen memory: bytes a plane,
rh_vplanes: dw 0                ;   planes
HDR_LEN     equ $ - r_hdr
r_chunk:    dw 0, 0             ; a chunk: segment, paragraphs
r_fh:       dw 0
            align 2
            times 256 db 0
r_stack_top:

; @brief Reads whole paragraphs from a file, 32 KB at a time.
; @param BX the file, CX the paragraphs, AX the segment to read to; DS = CS
; @return CF set on failure; AX the segment after them; CX, DX changed
r_readp:
        push ds
.l:     jcxz .ok
        mov dx, cx
        cmp dx, 800h                    ; 32 KB at a time
        jbe .n
        mov dx, 800h
.n:     push cx
        push dx
        mov cl, 4
        shl dx, cl
        mov cx, dx
        mov ds, ax
        xor dx, dx
        push ax
        mov ah, 3Fh
        int 21h
        mov dx, ax
        pop ax
        jc .err
        cmp dx, cx
        jne .err
        pop dx
        pop cx
        add ax, dx
        sub cx, dx
        jmp .l
.err:   pop dx
        pop cx
        pop ds
        stc
        ret
.ok:    pop ds
        clc
        ret

; @brief Reads the program back over T and goes on in it (t_resume); T's
; start-up code jumps here. Ends with a message if that cannot be. The file
; is read-only: its attributes go first, as Windows 3.1's DSWAP does.
; @param [r_name] the swap file; SS:SP in R, DS = CS
; @return never
r_resume:
        mov dx, r_name                  ; (read-only: its attributes off
        mov ax, 4301h                   ; first, as Windows 3.1's DSWAP)
        xor cx, cx
        int 21h
        mov dx, r_name
        mov ax, 3D02h
        int 21h
        jc r_fatal
        mov [r_fh], ax
        mov bx, ax
        mov dx, r_hdr
        mov cx, HDR_LEN
        mov ah, 3Fh
        int 21h
        jc r_fatal
        cmp ax, HDR_LEN
        jne r_fatal
        cmp word [rh_magic], 'w1'
        jne r_fatal
        cmp word [rh_magic + 2], '6D'
        jne r_fatal
        mov ax, cs
        add ax, T_PARA
        cmp ax, [rh_tseg]
        jne r_fatal
        ; past the screen (T reads it once it is back)
        mov ax, [rh_vlen]
        mul word [rh_vplanes]
        add ax, HDR_LEN + VB_LEN
        adc dx, 0
        mov cx, dx
        mov dx, ax
        mov bx, [r_fh]
        mov ax, 4200h
        int 21h
        jc r_fatal
.c:     mov bx, [r_fh]
        mov dx, r_chunk
        mov cx, 4
        mov ah, 3Fh
        int 21h
        jc r_fatal
        cmp ax, 4
        jne r_fatal
        mov ax, [r_chunk]
        test ax, ax
        jz .done
        mov cx, [r_chunk + 2]
        call r_readp
        jc r_fatal
        jmp .c
.done:  mov ax, cs
        dec ax
        mov es, ax
        xor di, di
        mov si, rh_mcb
        mov cx, 8
        cld
        rep movsw
        mov ax, [rh_psp2e]
        mov [2Eh], ax
        mov ax, [rh_psp2e + 2]
        mov [30h], ax
        mov ax, [r_fh]
        mov [t_fh], ax                  ; (T is back: the file's handle
        jmp t_resume                    ; for the rest)

; @brief Ends: the program cannot be read back.
; @param DS = CS
; @return never
r_fatal:
        mov dx, m_fatal
        mov ah, 09h
        int 21h
        mov ax, 4CFFh
        int 21h
m_fatal: db 'Fatal exit! The program cannot be swapped back', 0Dh, 0Ah, '$'

; ========================================================================
; T
; ========================================================================
            align 16
T_START:
T_PARA      equ (T_START - $$ + 100h) / 16

blk:        dd 0
psp:        dw 0
rec:        db 0                ; our task record
arena_end:  dw 0
arena_type: db 0
t_fh:       dw 0
start_drv:  db 0                ; the drive and directory at the start
start_dirb: db '\'
start_dir:  times 68 db 0
ioctl0:     times 5 dw 0        ; device information of handles 0-4
brk0:       db 0
pending:    db 0                ; 1 Alt+Tab, 2 Alt+Esc, 3 Ctrl+Esc, 4 a
                                ; shortcut key; 80h more: with Shift
key_e0:     db 0                ; the last scan code was a prefix, E0h
rflags:     db 0                ; the program's record: 01h no switching
rkeys:      db 0                ; its own: 01h Alt+Tab, 02h Alt+Esc, 04h
                                ; Ctrl+Esc
hot_rec:    db 0                ; the shortcut key's record
; shortcut keys, in the ring's order: prefix, scan code, shift state (as
; 0040:0017 has it, either Shift 03h), record
n_hot:      dw 0
hot:        times 16 * 4 db 0
in_switch:  db 0
in_bios:    db 0
in28:       db 0
sda:        dd 0                ; DOS's swappable data area
sda_len:    dw 0                ; (bytes to keep while in DOS)
indos:      dd 0
old08:      dd 0
old15:      dd 0
old16:      dd 0
old28:      dd 0
old10:      dd 0
old13:      dd 0
hook_tab:   db 08h
            dw int08, old08
            db 10h
            dw int10, old10
            db 13h
            dw int13, old13
            db 15h
            dw int15, old15
            db 16h
            dw int16, old16
            db 28h
            dw int28, old28
            db 0
; the program's state at a switch
p_ss:       dw 0
p_sp:       dw 0
p_psp:      dw 0
p_dta:      dd 0
p_strat:    dw 0
p_umb:      dw 0
p_brk:      db 0
p_drv:      db 0
p_dirb:     db '\'
p_dir:      times 68 db 0
p_ioctl:    times 5 dw 0
p_pic:      dw 0
p_sda:      db 0                ; 1: the SDA was kept
p_i24:      dd 0                ; INT 24h before ours (i24_on)
pic0:       dw 0
SDAMAX      equ 8192            ; (sda_len 0 when DOS's is larger)
sdabuf      equ t_end           ; sda_len bytes, after the image
; EXEC
exec_path:  times PATHMAX db 0
exec_tail:  times PATHMAX db 0
fcb1:       times 37 db 0
fcb2:       times 37 db 0
exec_pb:    dw 0, exec_tail, 0, fcb1, 0, fcb2, 0
save_ss:    dw 0
save_sp:    dw 0
n_sess:     dw 0
n_cx:       dw 0
chain:      dd 0
sw_version: dw 3, 0Ah
            db 'w16', 0
            align 2
ivt0:       times 1024 db 0     ; at the start (WIN.COM's)
ivtp:       times 1024 db 0     ; the program's at a switch
; instance data (INT 2Fh 4B05h; instx: the session's at a switch)
            INST_DATA
; the screen
VB_LEN      equ 30 + 7 + 768 + 17 + 2
vbuf:
vb_bda1:    times 30 db 0       ; 0040:0049-0066
vb_bda2:    times 7 db 0        ; 0040:0084-008A
vb_dac:     times 768 db 0
vb_pal:     times 17 db 0
vb_pad:     dw 0

; ---- INT 15h AH=4Fh: the hot keys ----

; @brief INT 15h AH=4Fh (each scan code): takes the hot keys.
; Exactly these shift keys (3.1; tests/swap.sh hotwin, hotdos). A key the
; PIF reserves for the program is the program's; with "Prevent Program
; Switch" the others are taken all the same, and do nothing.
; @return CF clear: the key is ours, [pending] says which; else as the
; next handler answers
int15:  cmp ah, 4Fh
        jne .c
        cmp byte [cs:in_switch], 0
        jne .c
        push ds
        push bx
        push cx
        push si
        push cs
        pop ds
        mov bl, [key_e0]
        mov byte [key_e0], 0
        cmp al, 0E0h
        jne .n0
        mov [key_e0], al
        jmp .no
.n0:    test al, 80h                    ; (let go)
        jnz .no
        push ds
        mov cx, 40h
        mov ds, cx
        mov bh, [17h]                   ; the shift state
        pop ds
        and bh, 0Fh
        test bh, 03h
        jz .n1
        or bh, 03h
.n1:    cmp al, 0Fh                     ; Tab
        jne .n2
        mov cx, 0101h                   ; CH its bit, CL what is pending
        jmp .alt
.n2:    cmp al, 01h                     ; Esc
        jne .app
        mov cx, 0202h
        cmp bh, 04h                     ; Ctrl
        jne .alt
        mov cx, 0403h
        jmp .is
.alt:   cmp bh, 08h                     ; Alt
        je .is
        cmp bh, 0Bh                     ; Alt and Shift
        jne .app
        or cl, 80h
.is:    test [rkeys], ch
        jz .take
.app:   mov si, hot                     ; a window's or another program's?
        mov cx, [n_hot]
        jcxz .no
.l:     cmp [si + 1], al
        jne .nx
        cmp [si + 2], bh
        jne .nx
        cmp [si], bl
        jne .nx
        mov bl, [si + 3]
        mov cl, 4
        test byte [rflags], 01h
        jnz .eat
        mov [hot_rec], bl
        jmp .take
.nx:    add si, 4
        loop .l
.no:    pop si
        pop cx
        pop bx
        pop ds
.c:     jmp far [cs:old15]
.take:  test byte [rflags], 01h
        jnz .eat
        mov [pending], cl
.eat:   pop si
        pop cx
        pop bx
        pop ds
        clc                             ; the key is ours
        retf 2

; @brief Reads the program's flags and the shortcut keys of all others from
; the block: at the start and when the program is back, as Windows' windows
; change.
; @return rflags, rkeys, n_hot, hot; all but ES changed
hot_load:
        push es
        call rec_ptr
        mov al, [es:di + bx + B_RECS + R_FLAGS]
        mov [rflags], al
        mov al, [es:di + bx + B_RECS + R_KIND]
        mov [rkeys], al
        mov word [n_hot], 0
        mov si, hot
        mov cx, 16
.l:     mov al, [es:di + bx + B_RECS + R_NEXT]
        and al, 0Fh
        cmp al, [rec]
        je .d
        mov dl, al
        mov ah, REC_SIZE
        mul ah
        mov bx, ax
        mov al, [es:di + bx + B_RECS + R_SCAN]
        test al, al
        jz .n
        mov [si + 1], al
        mov al, [es:di + bx + B_RECS + R_PREFIX]
        mov [si], al
        mov al, [es:di + bx + B_RECS + R_SHIFT]
        test al, 03h
        jz .s
        or al, 03h
.s:     mov [si + 2], al
        mov [si + 3], dl
        add si, 4
        inc word [n_hot]
.n:     loop .l
.d:     pop es
        ret

; ---- where a switch can happen ----

; @brief INT 16h: a program asking for a key, a place to switch. A blocking
; read (AH=00h, 10h) waits here, polling (01h, 11h) and halting between, so
; that a hot key can switch while the program waits (the hot keys
; themselves give it no key; plain DOSBox's shell reads with AH=00h).
int16:  cmp ah, 00h
        je .wait
        cmp ah, 10h
        je .wait
        cmp byte [cs:pending], 0
        je .c
        cmp ah, 01h
        je .t
        cmp ah, 11h
        jne .c
.t:     call try_switch
        jmp .c
.wait:  push ax
.w1:    cmp byte [cs:pending], 0
        je .w2
        call try_switch
.w2:    pop ax
        push ax
        inc ah                          ; 01h, 11h: is there one? (inside
        inc byte [cs:in_bios]           ; the BIOS: no switch from the
        pushf                           ; timer)
        call far [cs:old16]
        pushf
        dec byte [cs:in_bios]
        popf
        jnz .key
        sti
        hlt
        jmp .w1
.key:   pop ax
.c:     inc byte [cs:in_bios]
        pushf
        call far [cs:old16]
        jmp bios_ret

; @brief INT 28h: DOS waiting for console input, a place to switch.
int28:  cmp byte [cs:pending], 0
        je .c
        mov byte [cs:in28], 1
        call try_switch
        mov byte [cs:in28], 0
.c:     jmp far [cs:old28]

; @brief INT 08h: a program that never asks for a key switches at the timer.
int08:  pushf
        call far [cs:old08]
        cmp byte [cs:pending], 0
        je .r
        cmp byte [cs:in_bios], 0
        jne .r
        call try_switch
.r:     iret

; @brief INT 10h: marks the BIOS as busy (no switch from the timer then).
int10:  inc byte [cs:in_bios]
        pushf
        call far [cs:old10]
        jmp bios_ret

; @brief INT 13h: as INT 10h.
int13:  inc byte [cs:in_bios]
        pushf
        call far [cs:old13]

; @brief Returns from a BIOS call's hook with the BIOS's result flags, but
; the caller's IF and TF (a "retf 2" would leave interrupts disabled); the
; BIOS is not busy any more.
; @param the flags the BIOS returned, the interrupt's frame on the stack
bios_ret:
        pushf
        dec byte [cs:in_bios]
        push bp
        mov bp, sp                      ; [bp+2] result, [bp+4] IP, [bp+6]
        push ax                         ; CS, [bp+8] the caller's flags
        mov ax, [bp + 2]
        and ax, 0FCFFh
        and word [bp + 8], 0300h
        or [bp + 8], ax
        pop ax
        pop bp
        popf
        iret

; @brief Switches if DOS allows it now: not inside DOS, or inside it but
; waiting for console input (INT 28h) when its swappable data area can be
; kept; never in a critical error (INT 24h).
; @return all registers and flags as they were, after the switch and the
; way back if there was one
try_switch:
        pushf
        cli                             ; (in_switch tested and set at once:
        cmp byte [cs:in_switch], 0      ; the timer may call it too)
        jne .r
        push ds
        push bx
        lds bx, [cs:indos]
        cmp byte [bx - 1], 0            ; DOS's critical error flag (the
        jne .no                         ; byte before InDOS, DOS 3.1+)
        mov bl, [bx]
        cmp bl, 0
        je .go
        cmp byte [cs:in28], 0
        je .no
        cmp bl, 1
        jne .no
        cmp word [cs:sda_len], 0        ; (0: the SDA cannot be kept)
        jne .go
.no:    pop bx
        pop ds
.r:     popf
        ret
.go:    pop bx
        pop ds
        mov byte [cs:in_switch], 1
        push ds
        push es
        pusha
        mov [cs:p_ss], ss
        mov [cs:p_sp], sp
        push cs
        pop ss
        mov sp, sw_stack_top
        sti
        push cs
        pop ds
        push cs
        pop es
        cld
        call switch_out                 ; returns when no switch was made
sw_back:                                ; (and here after a resume)
        cli
        mov ss, [cs:p_ss]
        mov sp, [cs:p_sp]
        sti
        popa
        pop es
        pop ds
        mov byte [cs:pending], 0
        mov byte [cs:in_switch], 0
        popf
        ret

%ifdef DEBUG
; dbg: append "TAG AX BX CX DX" to C:\DSWAP.DBG (debug builds: -dDEBUG)
%macro DBG 1
        push word %1
        call dbg
%endmacro
; @brief Logs a debugging point.
; @param a word on the stack, the point's number
; @return all registers and flags as they were
dbg:    push bp
        mov bp, sp
        pushf
        pusha
        push ds
        push es
        push cs
        pop ds
        push cs
        pop es
        mov di, dbg_line
        mov ax, [bp + 4]
        call dbg_hex
        mov al, ' '
        stosb
        mov ax, [bp - 4]                ; AX (pusha: AX first)
        call dbg_hex
        mov al, ' '
        stosb
        mov ax, [bp - 10]               ; BX
        call dbg_hex
        mov al, ' '
        stosb
        mov ax, [bp - 6]                ; CX
        call dbg_hex
        mov al, ' '
        stosb
        mov ax, [bp - 8]                ; DX
        call dbg_hex
        mov ax, 0A0Dh
        stosw
        mov dx, dbg_name
        mov ax, 3D01h
        int 21h
        jnc .o
        mov dx, dbg_name
        xor cx, cx
        mov ah, 3Ch
        int 21h
        jc .x
.o:     mov bx, ax
        xor cx, cx
        xor dx, dx
        mov ax, 4202h
        int 21h
        mov dx, dbg_line
        mov cx, di
        sub cx, dbg_line
        mov ah, 40h
        int 21h
        mov ah, 3Eh
        int 21h
.x:     pop es
        pop ds
        popa
        popf
        pop bp
        ret 2
; @brief Writes AX as four hexadecimal digits at ES:DI.
; @return DI after them; AX changed
dbg_hex:
        push cx
        mov cx, 4
.l:     rol ax, 4
        push ax
        and al, 0Fh
        add al, '0'
        cmp al, '9'
        jbe .s
        add al, 7
.s:     stosb
        pop ax
        loop .l
        pop cx
        ret
dbg_name: db 'C:\DSWAP.DBG', 0
dbg_line: times 40 db 0
%else
%macro DBG 1
%endmacro
%endif

; ---- the switcher's entry point for MS-DOS 5 clients ----

; @brief Sets the text screen up for a DOS program, as Windows 3.1's grabber
; (InitScreen: INT 10h AX=1202h BL=30h, AX=0003h, AX=0100h CX=0607h).
; @return AX, BL, CX changed
init_screen:
        mov ax, 1202h
        mov bl, 30h
        int 10h
        mov ax, 0003h
        int 10h
        mov ax, 0100h
        mov cx, 0607h
        int 10h
        ret

; ---- the program's DOS state ----

; @brief Keeps the program's DOS state (Ctrl+Break checking, allocation
; strategy, DTA, PSP, drive and directory, handles 0-4) and makes it ours,
; at the start's drive and directory (Windows 3.1's DSWAP).
; @param DS = ES = CS
; @return AX, BX, DX, SI, DI changed
save_dos:
        mov ax, 3300h
        int 21h
        mov [p_brk], dl
        mov ax, 3301h
        xor dl, dl
        int 21h
        mov ax, 5800h
        int 21h
        mov [p_strat], ax
        mov ax, 5802h
        int 21h
        mov [p_umb], ax
        push es
        mov ah, 2Fh
        int 21h
        mov [p_dta], bx
        mov [p_dta + 2], es
        pop es
        mov ah, 51h
        int 21h
        mov [p_psp], bx
        mov ah, 19h
        int 21h
        mov [p_drv], al
        mov si, p_dir
        xor dl, dl
        mov ah, 47h
        int 21h
        mov di, p_ioctl
        call ioctl_save
        ; our PSP current
        mov bx, [psp]
        mov ah, 50h
        int 21h
        ; the start's drive and directory (Windows 3.1's DSWAP)
        mov dl, [start_drv]
        mov ah, 0Eh
        int 21h
        mov dx, start_dirb
        mov ah, 3Bh
        int 21h
        ret

; @brief Gives the program its DOS state back.
; @param DS = CS
; @return AX, BX, DX, SI changed
restore_dos:
        mov dl, [p_drv]
        mov ah, 0Eh
        int 21h
        mov dx, p_dirb
        mov ah, 3Bh
        int 21h
        mov bx, [p_psp]
        mov ah, 50h
        int 21h
        mov bx, [p_strat]
        mov ax, 5801h
        int 21h
        mov bx, [p_umb]
        xor bh, bh
        mov ax, 5803h
        int 21h
        push ds
        lds dx, [p_dta]
        mov ah, 1Ah
        int 21h
        pop ds
        mov si, p_ioctl
        call ioctl_load
        mov dl, [p_brk]
        mov ax, 3301h
        int 21h
        ret

; @brief Keeps the device information of handles 0-4.
; @param DS:DI five words for it
; @return AX, BX, DX, DI changed
ioctl_save:
        xor bx, bx
.l:     mov ax, 4400h
        int 21h
        jnc .s
        xor dx, dx
.s:     mov [di], dx
        add di, 2
        inc bx
        cmp bx, 5
        jb .l
        ret

; @brief Sets it again, of character devices only, as DOS allows.
; @param DS:SI the five words
; @return AX, BX, DX, SI changed
ioctl_load:
        xor bx, bx
.l:     mov dx, [si]
        add si, 2
        test dl, 80h
        jz .n
        xor dh, dh
        mov ax, 4401h
        int 21h
.n:     inc bx
        cmp bx, 5
        jb .l
        ret

; ---- the vectors: the program's kept, the start's back; and back ----

; @brief Keeps the program's vectors and PIC masks, puts the start's back.
; @param DS = CS
; @return ES = CS; AX, CX, SI, DI changed; interrupts enabled
ivt_out:
        push cs
        pop es
        cli
        IVT_KEEP ivtp
        IVT_PUT ivt0
        PIC_KEEP p_pic
        PIC_PUT pic0
        sti
        ret

; @brief Puts the program's vectors and PIC masks back.
; @param DS = CS
; @return AX, CX, SI, DI changed; interrupts enabled
ivt_in: cli
        IVT_PUT ivtp
        PIC_PUT p_pic
        sti
        ret

; ---- the switch ----

; @brief Swaps the program out and ends, for WIN.COM to run what the hot key
; asked for; the way back is t_resume.
;
; The swap file: the header, the screen (vbuf, then the screen memory),
; then the chunks of memory (T and the rest of our block, then each block
; after it: in use whole, free only its header), ended by a chunk of
; segment 0. The screen is written first, from the screen itself, before
; the text screen replaces it; the chunks last, when T's state is final.
; @param [pending] the hot key; SS:SP sw_stack_top, DS = ES = CS, DF clear
; @return only without a switch: refused, no room, an error, or the program
; itself chosen
switch_out:
        mov word [n_cx], 0FFh
        mov ax, NT_QUERY                       ; MS-DOS 5 clients may refuse
        call notify
        test ax, ax
        jnz .r
        mov ax, NT_SUSPEND
        call notify
        test ax, ax
        jnz .r
        ; DOS: the SDA when inside DOS (INT 28h; try_switch does not come
        ; here then unless it can be kept)
        mov byte [p_sda], 0
        push ds
        lds si, [indos]
        cmp byte [si], 0
        pop ds
        je .nsda
        mov cx, [sda_len]
        push ds
        push cs
        pop es
        lds si, [sda]
        mov di, sdabuf
        rep movsb
        pop ds
        mov byte [p_sda], 1
        push es                         ; (DOS not busy any more for ours)
        les di, [indos]
        mov byte [es:di], 0
        pop es
.nsda:  call save_dos
        call i24_on
        call vsave_regs
        ; room for it all? (UNVERIFIED what Windows 3.1's DSWAP does
        ; without: w16's beeps and the program stays. A clean-room account
        ; of 3.1's says it shows a "task switcher support" screen naming
        ; the full drive and resumes the program; with SwapDisk= a drive
        ; of 5 KB free, 3.1 still switched away from an MS-DOS Prompt, so
        ; its swap went elsewhere and that screen was not seen)
        call file_size                  ; DX:AX
        call disk_room
        jc .full
        call swap_name
        mov dx, r_name
        xor cx, cx
        mov ah, 3Ch
        int 21h
        jc .full
        mov [t_fh], ax
        call vmem_area
        mov [rh_vlen], cx               ; (bytes a plane)
        mov [rh_vplanes], dx
        mov ax, cs
        add ax, T_PARA
        mov [rh_tseg], ax
        mov bx, [t_fh]
        mov dx, r_hdr
        mov cx, HDR_LEN
        mov ah, 40h
        int 21h
        jc .ferr
        cmp ax, cx                      ; (all of it: CF when short)
        jc .ferr
        mov dx, vbuf
        mov cx, VB_LEN
        mov ah, 40h
        int 21h
        jc .ferr
        cmp ax, cx
        jc .ferr
        call vmem_write
        jc .ferr
        ; the text screen; where to
        call init_screen
        mov si, SW_COUNT
        call sw_call
        DBG 1
        mov al, [pending]
        mov ah, al
        and al, 7Fh
        cmp al, 1
        je .alttab
        cmp al, 3
        je .ctrlesc
        cmp al, 4
        je .hot
.altesc:
        test ah, 80h
        jnz .prev
        mov si, SW_NEXT                 ; Alt+Esc: 17Eh := the next record
        call sw_call
        jmp .go
.prev:  call rec_ptr                    ; Alt+Shift+Esc: 17Eh := the one
        mov bx, B_RECS                  ; before ours, the ring as it is
        xor al, al                      ; (3.1; ours first: Windows itself,
.pl:    cmp byte [es:di + bx + R_KIND], 80h     ; as it was left)
        je .pn
        mov ah, [es:di + bx + R_NEXT]
        cmp ah, [rec]
        je .pf
.pn:    add bx, REC_SIZE
        inc al
        cmp al, REC_WIN
        jbe .pl
        jmp .back
.pf:    mov [es:di + B_CUR], al
        jmp .go
.hot:   call hot_go
        jmp .go
.ctrlesc:
        call ctrl_esc
        jmp .go
.alttab:
        call alt_tab
        jnc .go
        mov ah, [at_shift]              ; Esc: as Alt+Esc
        jmp .altesc
.go:    call get_blk
        mov al, [es:di + B_CUR]
        mov ah, [rec]
        DBG 2
        cmp al, [rec]
        je .back
        ; away: the memory into the file, then the block, and end
        call i24_off                    ; (the program's own INT 24h kept)
        call ivt_out
        call i24_on
        mov si, instx                   ; instance data: the session's
        call inst_save                  ; kept, the start's back
        mov si, inst0
        call inst_load
        mov dl, [brk0]
        mov ax, 3301h
        int 21h
        ; (from here T's state is what comes back)
        push ds
        mov ax, [psp]
        dec ax
        mov ds, ax
        xor si, si
        mov di, rh_mcb
        push cs
        pop es
        mov cx, 8
        rep movsw
        pop ds
        mov ax, [2Eh]
        mov [rh_psp2e], ax
        mov ax, [30h]
        mov [rh_psp2e + 2], ax
        mov bx, [t_fh]
        xor cx, cx
        xor dx, dx
        mov ax, 4200h
        int 21h
        jc .undo
        mov dx, r_hdr
        mov cx, HDR_LEN
        mov ah, 40h
        int 21h
        jc .undo
        cmp ax, cx
        jc .undo
        xor cx, cx
        xor dx, dx
        mov ax, 4202h
        int 21h
        jc .undo
        mov byte [cw_write], 1
        call chunks_walk
        jc .undo
        mov word [r_chunk], 0
        mov word [r_chunk + 2], 0
        mov bx, [t_fh]
        mov dx, r_chunk
        mov cx, 4
        mov ah, 40h
        int 21h
        jc .undo
        cmp ax, cx
        jc .undo
        mov ah, 3Eh
        int 21h
        mov dx, r_name
        mov ax, 4301h
        mov cx, 3                       ; hidden, read-only (as 3.1's)
        int 21h
        ; the block: our record swapped out, our session the one to run
        call rec_ptr
        mov byte [es:di + bx + B_RECS + R_SWAPPED], 1
        mov si, SW_COUNT
        call sw_call
        call get_blk
        mov al, [rec]
        mov ah, SESS_HI
        mov [es:di + B_SID], ax
        push es
        mov ax, [psp]
        dec ax
        mov es, ax
        mov al, [arena_type]
        mov [es:0], al
        mov ax, [arena_end]
        sub ax, [psp]
        mov [es:3], ax
        pop es
        mov ax, 4C00h
        int 21h
.undo:  ; (the memory could not be written: no switch after all; the
        ; program's vectors back, then as for Esc in Alt+Tab)
        call i24_off
        call ivt_in
        call i24_on
        mov si, instx
        call inst_load
        jmp .back
.ferr:  mov bx, [t_fh]
        mov ah, 3Eh
        int 21h
        mov dx, r_name
        mov ah, 41h
        int 21h
.full:  mov ax, 0E07h                   ; (a beep)
        int 10h
        jmp .dos
.back:  ; back to the program without a switch: the screen from the file
        call get_blk
        mov al, [rec]
        mov [es:di + B_CUR], al
        mov bx, [t_fh]
        mov dx, HDR_LEN + VB_LEN
        xor cx, cx
        mov ax, 4200h
        int 21h
        call vrestore_regs
        mov bx, [t_fh]
        call vmem_read
        mov bx, [t_fh]
        mov ah, 3Eh
        int 21h
        mov dx, r_name
        mov ah, 41h
        int 21h
.dos:   call i24_off
        call restore_dos
        call sda_back
        mov word [n_cx], 1
        mov ax, NT_ACTIVATE
        call notify
        mov ax, NT_ACTIVE
        call notify
.r:     ret

; @brief Our task record.
; @return ES:DI -> the block, BX the record's offset from its first one
; (B_RECS); AX changed
rec_ptr:
        call get_blk
        mov al, [rec]
        mov ah, REC_SIZE
        mul ah
        mov bx, ax
        ret

; @brief Hooks INT 24h while DSWAP does its own file I/O for a switch: the
; call fails (AL=3, DOS 3.1+), so a disk error ends in DSWAP's error path,
; not in the program's handler or COMMAND.COM's "Abort, Retry, Fail" (whose
; Abort would end DSWAP with its hooks in place).
; @param DS = CS
; @return AX changed; interrupts enabled
i24_on: push es
        xor ax, ax
        mov es, ax
        cli
        mov ax, [es:24h * 4]
        mov [p_i24], ax
        mov ax, [es:24h * 4 + 2]
        mov [p_i24 + 2], ax
        mov word [es:24h * 4], int24
        mov [es:24h * 4 + 2], cs
        sti
        pop es
        ret

; @brief Gives the program its INT 24h back.
; @param DS = CS
; @return AX changed; interrupts enabled
i24_off:
        push es
        xor ax, ax
        mov es, ax
        cli
        mov ax, [p_i24]
        mov [es:24h * 4], ax
        mov ax, [p_i24 + 2]
        mov [es:24h * 4 + 2], ax
        sti
        pop es
        ret

; @brief INT 24h: fail the call.
; @return AL = 3
int24:  mov al, 3
        iret

        SWITCHER_CODE

; instance data: inst_scan, inst_save, inst_load (swap.inc)
        INST_CODE

; @brief Puts DOS's swappable data area back if the switch was inside DOS.
; @param DS = CS, DF clear
; @return CX, SI, DI changed
sda_back:
        cmp byte [p_sda], 0
        je .r
        push es
        mov cx, [sda_len]
        les di, [sda]
        mov si, sdabuf
        rep movsb
        pop es
.r:     ret

; @brief Ctrl+Esc: to Windows, whose WINOLDAP then shows the Task List (block
; 178h bit 08h). Windows 3.1's DSWAP with one DOS program: SI=5, 178h bit
; 08h, SI=7 BX=1 (the Windows application after it in the ring); w16 takes
; the first record in the ring that is Windows' (session 0Fh; UNVERIFIED
; with several DOS programs).
; @return block 17Eh: that record
ctrl_esc:
        mov si, SW_BLOCK
        call sw_call

; @brief The same without asking for the block first.
to_windows:
        call get_blk
        or byte [es:di + B_FLAGS], 08h
        mov bx, 1
.l:     push bx
        mov si, SW_PEEK
        call sw_call                    ; ES:AX -> a record's name
        mov si, ax
        pop bx
        cmp byte [es:si + R_SESS], SESS_WIN
        je .t
        inc bx
        cmp bx, 16
        jbe .l
        mov bx, 1
.t:     mov si, SW_TAKE
        call sw_call
        ret

; @brief Goes on to the next record in the ring that has a title (Windows
; itself has none).
; @param [at_n] the steps from ours, [at_all] the records
; @return [at_n]
at_next:
        mov cx, 17
.l:     mov ax, [at_n]
        inc ax
        cmp ax, [at_all]
        jb .s
        xor ax, ax
.s:     mov [at_n], ax
        call at_is
        loopne .l
        ret

; @brief Goes back to the one before.
; @return [at_n], [at_all]
at_prev:
        call at_count
        mov cx, 17
.l:     mov ax, [at_n]
        dec ax
        jns .s
        mov ax, [at_all]
        dec ax
.s:     mov [at_n], ax
        call at_is
        loopne .l
        ret

; @brief Whether the record at_n steps away can be shown.
; @return ZF set if so; ES:SI -> its title; CX unchanged
at_is:  push cx                         ; ZF: it can be shown
        mov bx, [at_n]
        mov si, SW_PEEK
        call sw_call                    ; ES:AX -> the title
        mov si, ax
        pop cx
        test byte [es:si + R_KIND], 40h
        ret

; @brief Counts the records in the ring, ours included.
; @return [at_all]
at_count:                               ; how many there are, all together
        mov si, SW_COUNT
        call sw_call
        xor ah, ah
        inc ax
        mov [at_all], ax
        ret

; @brief Makes the record shown the current one (ours is it already).
; @param [at_n]
; @return block 17Eh
at_take:
        mov si, SW_BLOCK
        call sw_call
        mov bx, [at_n]
        test bx, bx                     ; (ours: 17Eh is it already)
        jz .r
        mov si, SW_TAKE
        call sw_call
.r:     ret

; @brief A shortcut key: makes its record the current one. A DOS program's
; title is shown for a moment, as 3.1's does.
; @param [hot_rec] the record
; @return block 17Eh; unchanged if the record is not in the ring
hot_go: call at_count
        mov word [at_n], 0
.l:     inc word [at_n]
        mov ax, [at_n]
        cmp ax, [at_all]
        jae .none
        mov bx, ax
        mov si, SW_PEEK
        call sw_call
        push ax
        call get_blk
        mov al, REC_SIZE
        mul byte [hot_rec]
        add ax, di
        add ax, B_RECS
        mov dx, ax
        pop ax
        cmp ax, dx
        jne .l
        mov si, ax
        mov es, [blk + 2]
        test byte [es:si + R_KIND], 20h ; (a window: straight to it)
        jnz at_take
        call at_draw
        jmp at_take
.none:  ret

; @brief Alt+Tab: the title of the next task in the ring on a screen of its
; own, Tab for the one after, Shift+Tab for the one before, until Alt is
; let go or Esc pressed. IRQ 1 is ours meanwhile. Alt let go already (a
; quick Alt+Tab): the next one, not shown.
; @param [pending] bit 80h: with Shift
; @return CF clear: block 17Eh the chosen one; CF set: Esc, the next task
; at once, as Alt+Esc ([at_shift] as Shift is)
alt_tab:
        call at_count
        mov word [at_n], 0
        mov al, [pending]
        and al, 80h
        mov [at_shift], al
        jnz .p0
        call at_next
        jmp .p1
.p0:    call at_prev
.p1:    mov byte [at_key], 0
        cli
        push es
        xor ax, ax
        mov es, ax
        mov ax, [es:9 * 4]
        mov [at_old9], ax
        mov ax, [es:9 * 4 + 2]
        mov [at_old9 + 2], ax
        mov word [es:9 * 4], at_int9
        mov [es:9 * 4 + 2], cs
        mov ax, 40h                     ; Alt let go already (a quick
        mov es, ax                      ; Alt+Tab): the next one
        test byte [es:17h], 08h
        pop es
        sti
        jz .take
.show:  mov bx, [at_n]
        mov si, SW_PEEK
        call sw_call                    ; ES:AX -> the title
        call at_draw
.wait:  sti
        hlt
        cli
        mov al, [at_key]
        mov byte [at_key], 0
        sti
        mov ah, 80h
        cmp al, 2Ah                     ; Shift, left and right
        je .sh
        cmp al, 36h
        je .sh
        xor ah, ah
        cmp al, 0AAh
        je .sh
        cmp al, 0B6h
        je .sh
        cmp al, 0Fh                     ; Tab
        jne .w1
        cmp byte [at_shift], 0
        jne .back
        call at_next
        jmp .show
.back:  call at_prev
        jmp .show
.sh:    mov [at_shift], ah
        jmp .wait
.w1:    cmp al, 0B8h                    ; Alt let go
        je .take
        cmp al, 01h                     ; Esc
        jne .wait
        test byte [rkeys], 02h
        jnz .wait
        call at_unhook
        stc
        ret
.take:  call at_unhook
        call at_take
        DBG 3
        clc
        ret

; @brief Gives IRQ 1 back; the BIOS never saw Alt let go, so its Shift and Alt
; flags are put up here.
; @return AX changed; interrupts enabled
at_unhook:
        cli
        push es
        xor ax, ax
        mov es, ax
        mov ax, [at_old9]
        mov [es:9 * 4], ax
        mov ax, [at_old9 + 2]
        mov [es:9 * 4 + 2], ax
        ; (the BIOS never saw Alt let go)
        mov ax, 40h
        mov es, ax
        and byte [es:17h], 0F4h         ; Shift, Alt, left Alt, right Alt (101
        and byte [es:18h], 0FDh         ; keys) up
        and byte [es:96h], 0F7h
        pop es
        sti
        ret

; @brief INT 09h during Alt+Tab: the scan code to [at_key], prefixes left out.
at_int9:
        push ax
        in al, 60h
        cmp al, 0E0h
        je .e
        mov [cs:at_key], al
.e:     mov al, 20h
        out 20h, al
        pop ax
        iret
at_n:       dw 0
at_all:     dw 0
at_shift:   db 0                ; 80h: Shift is down
at_key:     db 0
at_old9:    dd 0

; @brief Draws the title screen (Windows 3.1's DSWAP: the screen in 70h, row 1
; a blue bar from column 2 to 77 with the title in 1Fh in its middle).
; @param ES:AX the title, cut at 76 characters
; @return all but DS, ES changed
at_draw:
        push es
        push ax
        mov ah, 02h
        xor bh, bh
        xor dx, dx
        int 10h
        mov ax, 0920h
        mov bx, 0070h
        mov cx, 2000
        int 10h
        pop si
        pop es
        xor cx, cx                      ; its length (at most 76)
.len:   cmp byte [es:si], 0
        je .lend
        inc si
        inc cx
        cmp cx, 76
        jb .len
.lend:  sub si, cx
        mov bp, cx
        mov ax, 76
        sub ax, cx
        inc ax
        shr ax, 1                       ; the bar left of it
        push ax
        mov ah, 02h
        xor bh, bh
        mov dx, 0102h
        int 10h
        pop cx
        push cx
        mov ax, 0920h
        mov bx, 0010h
        int 10h
        pop cx
        add cl, 2
        mov dl, cl
        mov dh, 1
        mov cx, bp
        jcxz .right
.ch:    push cx
        mov ah, 02h
        xor bh, bh
        int 10h
        mov al, [es:si]
        inc si
        mov ah, 09h
        mov bx, 001Fh
        mov cx, 1
        int 10h
        inc dl
        pop cx
        loop .ch
.right: mov ah, 02h
        xor bh, bh
        int 10h
        mov cx, 78
        sub cl, dl
        mov ax, 0920h
        mov bx, 0010h
        int 10h
        mov ah, 02h
        xor bh, bh
        mov dx, 1900h                   ; the cursor off the screen
        int 10h
        ret

; ---- the screen ----

; @brief Keeps the BIOS's video fields, the DAC and the attribute palette in
; vbuf.
; @param DS = CS
; @return AX, BX, CX, DX, SI, DI changed
vsave_regs:
        push es
        push cs
        pop es
        call .go
        pop es
        ret
.go:    push ds
        push es
        mov ax, 40h
        mov ds, ax
        push cs
        pop es
        mov si, 49h
        mov di, vb_bda1
        mov cx, 30
        rep movsb
        mov si, 84h
        mov cx, 7
        rep movsb
        pop es
        pop ds
        mov ax, 1017h
        xor bx, bx
        mov cx, 256
        mov dx, vb_dac
        int 10h
        mov ax, 1009h
        mov dx, vb_pal
        int 10h
        ret

; @brief The screen memory of the mode in vbuf.
; @return AX its segment, CX the bytes (of a plane), DX the planes: 4 for
; the planar modes, 0 when nothing is kept
vmem_area:
        mov al, [vb_bda1]
        and al, 7Fh
        mov dx, 1
        cmp al, 3
        jbe .text
        cmp al, 7
        je .mono
        cmp al, 6
        jbe .cga
        cmp al, 13h
        je .v256
        mov dx, 4
        mov cx, 8000
        cmp al, 0Dh
        je .pl
        mov cx, 16000
        cmp al, 0Eh
        je .pl
        mov cx, 28000
        cmp al, 10h
        je .pl
        mov cx, 38400
        cmp al, 12h
        je .pl
        xor dx, dx
        xor cx, cx
        ret
.text:  mov ax, 0B800h
        mov cx, 8000h
        ret
.mono:  mov ax, 0B000h
        mov cx, 8000h
        ret
.cga:   mov ax, 0B800h
        mov cx, 4000h
        ret
.v256:  mov ax, 0A000h
        mov cx, 64000
        ret
.pl:    mov ax, 0A000h
        ret

; @brief Writes the screen memory to the swap file. The graphics controller's
; mode and read map select are the program's again at the end, also after
; an error.
; @param BX the file; DS = CS
; @return CF set on failure
vmem_write:
        call vmem_area
        cmp dx, 1
        jb .ok
        ja .planar
        push ds
        mov ds, ax
        xor dx, dx
        mov ah, 40h
        int 21h
        pop ds
        jc .r0
        cmp ax, cx                      ; (all of it: CF when short)
.r0:    ret
.ok:    clc
        ret
.planar:
        mov dx, 3CEh                    ; the graphics controller's mode
        mov al, 5                       ; and read map select as the
        out dx, al                      ; program had them (back at the
        inc dx                          ; end, also after an error)
        in al, dx
        mov [vw_gc], al
        dec dx
        mov al, 4
        out dx, al
        inc dx
        in al, dx
        mov [vw_gc + 1], al
        dec dx
        mov ax, 0005h                   ; read mode 0
        out dx, ax
        xor di, di
.p:     mov dx, 3CEh                    ; read map select
        mov ax, di
        mov ah, al
        mov al, 4
        out dx, ax
        push ds
        mov ax, 0A000h
        mov ds, ax
        xor dx, dx
        mov ah, 40h
        int 21h
        pop ds
        jc .r
        cmp ax, cx
        jc .r
        inc di
        cmp di, 4
        jb .p
        clc
.r:     pushf
        mov dx, 3CEh
        mov al, 5
        mov ah, [vw_gc]
        out dx, ax
        mov al, 4
        mov ah, [vw_gc + 1]
        out dx, ax
        popf
        ret
vw_gc:  db 0, 0                         ; GC mode, read map select

; @brief Sets the mode, palette and BIOS fields from vbuf.
; @param DS = CS
; @return AX, BX, CX, DX, SI, DI changed
vrestore_regs:
        push es
        push cs
        pop es
        call .go
        pop es
        ret
.go:    mov al, [vb_bda1]
        and al, 7Fh
        cmp al, 3
        ja .nt
        mov ax, 1202h                   ; 400 lines for the text modes
        mov bl, 30h
        int 10h
.nt:    mov al, [vb_bda1]
        and al, 7Fh
        xor ah, ah
        int 10h
        mov al, [vb_bda1]
        and al, 7Fh
        cmp al, 3
        ja .nf
        mov al, [vb_bda2 + 1]           ; 0040:0085, the character height
        cmp al, 8
        jne .n14
        mov ax, 1112h
        xor bl, bl
        int 10h
        jmp .nf
.n14:   cmp al, 14
        jne .nf
        mov ax, 1111h
        xor bl, bl
        int 10h
.nf:    mov ax, 1012h
        xor bx, bx
        mov cx, 256
        mov dx, vb_dac
        int 10h
        mov ax, 1002h
        mov dx, vb_pal
        int 10h
        push es
        mov ax, 40h
        mov es, ax
        mov si, vb_bda1
        mov di, 49h
        mov cx, 30
        rep movsb
        mov si, vb_bda2
        mov di, 84h
        mov cx, 7
        rep movsb
        pop es
        mov al, [vb_bda1 + 62h - 49h]   ; the page
        mov ah, 05h
        int 10h
        mov cx, [vb_bda1 + 60h - 49h]   ; the cursor's shape
        mov ah, 01h
        int 10h
        mov bl, [vb_bda1 + 62h - 49h]   ; its place
        xor bh, bh
        shl bx, 1
        mov dx, [vb_bda1 + 50h - 49h + bx]
        mov bh, [vb_bda1 + 62h - 49h]
        mov ah, 02h
        int 10h
        ret

; @brief Reads the screen memory from the swap file, the mode set. Every plane
; is writable again at the end, also after an error.
; @param BX the file; DS = CS
; @return CF set on failure
vmem_read:
        call vmem_area
        cmp dx, 1
        jb .ok
        ja .planar
        push ds
        mov ds, ax
        xor dx, dx
        mov ah, 3Fh
        int 21h
        pop ds
        ret
.ok:    clc
        ret
.planar:
        push cx
        mov dx, 3CEh                    ; write mode 0, no set/reset, no
        mov ax, 0005h                   ; rotation, every bit
        out dx, ax
        mov ax, 0001h
        out dx, ax
        mov ax, 0003h
        out dx, ax
        mov ax, 0FF08h
        out dx, ax
        pop cx
        mov si, vr_planes
.p:     mov dx, 3C4h                    ; map mask: one plane
        mov al, 2
        mov ah, [si]
        out dx, ax
        push ds
        mov ax, 0A000h
        mov ds, ax
        xor dx, dx
        mov ah, 3Fh
        int 21h
        pop ds
        jc .r
        inc si
        cmp si, vr_planes + 4
        jb .p
        clc
.r:     pushf                           ; (every plane writable again, also
        mov dx, 3C4h                    ; after an error)
        mov ax, 0F02h
        out dx, ax
        popf
        ret
vr_planes: db 1, 2, 4, 8

; ---- the swap file ----

; @brief Makes the swap file's name in r_name: the swap directory, "~WOA", 10h
; and our record in hexadecimal, ".TMP".
; @param DS = CS
; @return ES = CS; AX, SI, DI changed
swap_name:
        mov al, [rec]
        mov ah, SESS_HI
        jmp put_name

; @brief Counts the swap file's bytes.
; @return DX:AX
file_size:
        mov byte [cw_write], 0
        mov word [cw_total], HDR_LEN + VB_LEN + 4
        mov word [cw_total + 2], 0
        call vmem_area
        test dx, dx
        jz .nv
.pl:    add [cw_total], cx
        adc word [cw_total + 2], 0
        dec dx
        jnz .pl
.nv:    call chunks_walk
        mov ax, [cw_total]
        mov dx, [cw_total + 2]
        ret
cw_write:   db 0
cw_total:   dd 0

; @brief Whether the swap drive (block D7h) has room.
; @param DX:AX the bytes wanted
; @return CF clear if so
disk_room:
        push dx
        push ax
        call get_blk
        mov dl, [es:di + B_SWAP1]
        and dl, 0DFh
        sub dl, 'A' - 1
        mov ah, 36h
        int 21h
        cmp ax, 0FFFFh
        je .no2
        FREE_BYTES                      ; DX:AX free
        pop bx
        pop cx                          ; CX:BX wanted
        cmp dx, cx
        ja .yes
        jb .no
        cmp ax, bx
        jae .yes
.no:    stc
        ret
.no2:   pop ax
        pop ax
        stc
        ret
.yes:   clc
        ret

; @brief Goes through the chunks: T to our block's end, then every block of the
; arena after it (of a free one the header only).
; @param [cw_write] 1: write them to t_fh, 0: count them into cw_total
; @return CF set when one could not be written
chunks_walk:
        mov ax, cs
        add ax, T_PARA
        push es
        mov bx, [psp]
        dec bx
        mov es, bx
        mov cx, [es:3]
        add cx, [psp]                   ; our block's end
        pop es
        mov dx, cx
        sub cx, ax
        call chunk
        jc .r
        mov ax, dx
.l:     cmp ax, [arena_end]
        jae .ok
        push es
        mov es, ax
        mov bl, [es:0]
        mov cx, [es:3]
        mov dx, [es:1]
        pop es
        push bx
        push cx
        inc cx                          ; the header and the block
        test dx, dx
        jnz .used
        mov cx, 1                       ; free: the header only
.used:  call chunk
        pop cx
        pop bx
        jc .r
        add ax, cx
        inc ax
        cmp bl, 'Z'
        jne .l
.ok:    clc
.r:     ret

; @brief One chunk: its segment and paragraphs, then its contents.
; @param AX the segment, CX the paragraphs; [cw_write] as chunks_walk's
; @return CF set on failure; AX, DX unchanged
chunk:  push ax
        push dx
        mov [r_chunk], ax
        mov [r_chunk + 2], cx
        cmp byte [cw_write], 0
        jne .w
        mov ax, 16
        mul cx
        add ax, 4
        adc dx, 0
        add [cw_total], ax
        adc [cw_total + 2], dx
        clc
        jmp .r
.w:     mov bx, [t_fh]
        push cx
        mov dx, r_chunk
        mov cx, 4
        mov ah, 40h
        int 21h
        jc .e0
        cmp ax, cx                      ; (short: CF)
.e0:    pop cx
        jc .r
        mov ax, [r_chunk]
.l:     jcxz .ok
        mov dx, cx
        cmp dx, 800h
        jbe .n
        mov dx, 800h
.n:     push cx
        push dx
        push ax
        mov cl, 4
        shl dx, cl
        mov cx, dx
        push ds
        mov ds, ax
        xor dx, dx
        mov ah, 40h
        int 21h
        pop ds
        jc .e1
        cmp ax, cx                      ; (short: CF)
.e1:    pop ax
        pop dx
        pop cx
        jc .r
        add ax, dx
        sub cx, dx
        jmp .l
.ok:    clc
.r:     pop dx
        pop ax
        ret

; ---- back from DOS: R has read the program back (DS = CS) ----

; @brief Back from another session: R has read the program back. The screen,
; the vectors, the instance data and the DOS state as they were, then on
; where the switch was made.
; @param DS = CS, [t_fh] the swap file, open
; @return never, but to try_switch's caller
t_resume:
        cli
        push cs
        pop ss
        mov sp, sw_stack_top
        sti
        push cs
        pop ds
        push cs
        pop es
        cld
        mov al, [rec]
        DBG 6
        ; the screen, from after the header
        mov bx, [t_fh]
        mov dx, HDR_LEN
        xor cx, cx
        mov ax, 4200h
        int 21h
        mov dx, vbuf
        mov cx, VB_LEN
        mov ah, 3Fh
        int 21h
        call vrestore_regs
        mov bx, [t_fh]
        call vmem_read
        mov bx, [t_fh]
        mov ah, 3Eh
        int 21h
        mov dx, r_name
        mov ax, 4301h
        xor cx, cx
        int 21h
        mov dx, r_name
        mov ah, 41h
        int 21h
        ; the program's vectors, instance data and DOS state
        call ivt_in
        mov si, instx
        call inst_load
        call hot_load
        call restore_dos
        call sda_back
        mov ax, 0C00h
        int 21h
        mov word [n_cx], 1
        mov ax, NT_ACTIVATE
        call notify
        mov ax, NT_ACTIVE
        call notify
        jmp sw_back

            align 2
            times 1024 db 0
t_stack_top:
            times 1024 db 0
sw_stack_top:

; ---- the program runs ----

; @brief Runs the program and, when it has ended, gives its session up.
; What lies after t_end goes first, but for room for the SDA: this must be
; before it.
; @param DS = CS, exec_path and the rest set
; @return never
run:    mov bx, t_end + 15
        add bx, [sda_len]
        shr bx, 4
        mov es, [psp]
        mov ah, 4Ah
        int 21h
        call hooks_on
        call run_program
        DBG 4
        ; the program has ended (Windows 3.1's DSWAP: destroy session,
        ; the text screen, the start's directory and handles, SI=5, SI=2
        ; - WIN.COM frees the record -, SI=5, 178h bit 08h, SI=4)
        mov word [n_cx], 0
        mov ax, NT_DESTROY
        call notify
        ; our hooks off
        cli
        IVT_PUT ivt0
        PIC_PUT pic0
        sti
        mov si, inst0                   ; (and the instance data)
        call inst_load
        mov dl, [brk0]
        mov ax, 3301h
        int 21h
        call init_screen
        mov dl, [start_drv]
        mov ah, 0Eh
        int 21h
        mov dx, start_dirb
        mov ah, 3Bh
        int 21h
        mov si, ioctl0
        call ioctl_load
        mov bx, [psp]
        mov ah, 50h
        int 21h
        mov si, SW_BLOCK
        call sw_call
        mov si, SW_END                  ; (BX=0, CX=10h, DX the block's
        xor bx, bx                      ; segment, as Windows 3.1's)
        mov cx, 10h
        call sw_call
        mov si, SW_BLOCK
        call sw_call
        call get_blk
        mov al, [es:di + B_CUR]
        mov ah, [rec]
        DBG 5
        ; the session after ours not Windows' (another DOS program next in
        ; the ring): back to Windows all the same, as Ctrl+Esc does (3.1's
        ; DSWAP: SI=2, SI=5, 178h bit 08h, SI=7 BX=1 when the ring went on
        ; to a DOS program; SW1 with w16's WINOLDAP, whose ring order made
        ; it show)
        push di
        mov bl, [es:di + B_CUR]
        mov al, REC_SIZE
        mul bl
        add di, ax
        cmp byte [es:di + B_RECS + R_SESS], SESS_WIN
        pop di
        je .win
        call to_windows
        call get_blk
.win:   or byte [es:di + B_FLAGS], 08h
        mov si, SW_COUNT
        call sw_call
        call get_blk                    ; our session's number at 173h (a
        mov al, [rec]                   ; WIN.COM finding 0 there ends
        mov ah, SESS_HI                 ; with FFh)
        mov [es:di + B_SID], ax
        mov ax, 4C00h
        int 21h

t_end:                          ; what is kept ends here (and sdabuf begins)

; ========================================================================
; The start-up code: gone while the program runs
; ========================================================================

; @brief The program's start: with a session in the block (173h) back to the
; program swapped out before (r_resume), else a new one (fresh).
t_init: cld
        mov sp, t_stack_top
        mov [psp], cs
        mov si, SW_BLOCK
        call sw_call
        cmp ax, 4A05h
        jne .blk
        mov dx, m_noswitch
        mov ah, 09h
        int 21h
        mov ax, 4CFFh
        int 21h
.blk:   mov [blk], ax
        mov [blk + 2], dx
        call get_blk
        mov al, [es:di + B_CUR]
        mov [rec], al
        mov ah, SESS_HI
        mov [n_sess], ax
        ; a program swapped out before: back it comes
        cmp word [es:di + B_SID], 0
        je fresh
        mov al, [es:di + B_SID]
        mov [rec], al
        mov ah, SESS_HI
        mov [n_sess], ax
        call swap_name
        cli
        mov sp, r_stack_top
        sti
        jmp r_resume

; @brief Runs a new program as a child, and at its end gives the session up.
fresh:
        call arena_find
        ; DOS's swappable data area and InDOS flag
        push ds
        mov ax, 5D06h
        int 21h
        mov ax, ds
        pop ds
        jc .nsda
        mov [sda], si
        mov [sda + 2], ax
        cmp cx, SDAMAX                  ; (kept after the image, its room
        ja .nsda                        ; added to ours below)
        mov [sda_len], cx
.nsda:  push es
        mov ah, 34h
        int 21h
        mov [indos], bx
        mov [indos + 2], es
        pop es
        call get_program
        ; the start's vectors and PICs
        cli
        IVT_KEEP ivt0
        PIC_KEEP pic0
        sti
        ; instance data: the session's own from here (Windows 3.1's DSWAP
        ; asks at a session's start too)
        call inst_scan
        push cs
        pop es
        mov si, inst0
        call inst_save
        ; the text screen; the MS-DOS Prompt's banner (record flag 08h)
        call init_screen
        call rec_ptr
        test byte [es:di + bx + B_RECS + R_FLAGS], 08h
        jz .nb
        mov dx, m_banner
        mov ah, 09h
        int 21h
.nb:    ; the drive, directory and handles to come back to
        mov ah, 19h
        int 21h
        mov [start_drv], al
        mov si, start_dir
        xor dl, dl
        mov ah, 47h
        int 21h
        mov di, ioctl0
        call ioctl_save
        mov ax, 0C00h
        int 21h
        mov ax, 3300h
        int 21h
        mov [brk0], dl
        ; MS-DOS 5 clients: the session is created and active
        mov word [n_cx], 1
        mov ax, NT_CREATE
        call notify
        mov ax, NT_ACTIVATE
        call notify
        mov ax, NT_ACTIVE
        call notify
        ; the record: a session now (Windows 3.1's DSWAP: block 16Fh one
        ; more, the record's flag 08h off, its session = its number, 10h)
        call rec_ptr
        inc byte [es:di + B_RUNS]
        and byte [es:di + bx + B_RECS + R_FLAGS], 0F7h
        mov al, [rec]
        mov [es:di + bx + B_RECS + R_SESS], al
        mov byte [es:di + bx + B_RECS + R_SESSHI], SESS_HI
        call hot_load
        jmp run

        START_CODE

; run from the command line, not by WIN.COM: what it is (Windows 3.1's
; says so in two lines too, observed: run from the DOS prompt)
m_noswitch: db 'w16 Task Swapper.', 0Dh, 0Ah, 0Dh, 0Ah
            db 'This program is used internally by w16 and should not be run', 0Dh, 0Ah
            db 'from the command line.', 0Dh, 0Ah, '$'
; the MS-DOS Prompt's banner, as Windows 3.1's DSWAP writes it (to
; standard output), "w16" where it says "Windows"
m_banner:
        db 0Dh, 0Ah
        db '       ', 0C9h
        times 64 db 0CDh
        db 0BBh, 0Dh, 0Ah
        db '       ', 0BAh, '  ', 0FEh, ' Type EXIT and press ENTER to quit this DOS prompt and       ', 0BAh, 0Dh, 0Ah
        db '       ', 0BAh, '    return to w16.                                              ', 0BAh, 0Dh, 0Ah
        db '       ', 0BAh, '  ', 0FEh, ' Press ALT+TAB to switch to w16 or another application.      ', 0BAh, 0Dh, 0Ah
        db '       ', 0C8h
        times 64 db 0CDh
        db 0BCh, 0Dh, 0Ah, '$'
