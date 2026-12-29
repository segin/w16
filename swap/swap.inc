; swap.inc - what w16's WSWAP.EXE and DSWAP.EXE share: WIN.COM's switcher
; block, the swap files, copying to and from extended memory, the MCB
; chain. Black-box facts from Windows 3.1 (ARCHITECTURE.md 9.9; the SW1
; probe, tests/dos/sw1.asm). Public domain (CC0 1.0, LICENSE).

; ---- WIN.COM's switcher block (INT 2Fh AX=4A05h SI=5), offsets ----
B_CPU       equ 001h        ; 02h 80286, 04h 80386 or later
B_TAIL      equ 005h        ; the program's command tail (length, text, CR)
B_GRABBER   equ 087h        ; the 286 grabber's path
B_SWAP1     equ 0D7h        ; the swap directory, with a trailing "\"
B_SWAP2     equ 11Bh        ; the second directory
B_MIN1      equ 15Fh        ; KB to leave free there (MinUserDiskSpace=),
B_MIN2      equ 161h        ; and in the second directory
B_WINSID    equ 16Dh        ; Windows' swap file number while it is out
B_RUNS      equ 16Fh        ; 1 once WSWAP ran, one more for each program
B_RC        equ 171h        ; Windows' exit code
B_FAIL      equ 172h        ; 08h: WSWAP could not switch
B_SID       equ 173h        ; the session WIN.COM runs next (word, 0: new)
B_FLAGS     equ 178h        ; 08h: a session ended (WSWAP, DSWAP)
B_COUNT     equ 17Ch        ; sessions besides Windows' own (FFh: none)
B_CUR       equ 17Eh        ; the record of the session to run
B_DOSMEM    equ 183h        ; paragraphs a DOS session gets
B_LINEAR    equ 185h        ; WINOLDAP's buffer for Windows' low memory
B_PROGRAM   equ 189h        ; the program's path (DOSX's at the start)
B_RECS      equ 1D9h        ; sixteen task records
REC_SIZE    equ 32h
R_NAME      equ 00h         ; the title
R_PREFIX    equ 25h         ; its shortcut key: E0h or 0, the scan code
R_SCAN      equ 26h         ; (0: none), 02h Shift, 04h Ctrl, 08h Alt
R_SHIFT     equ 27h
R_FLAGS     equ 28h         ; 08h: show the MS-DOS Prompt's banner
R_KIND      equ 29h         ; 80h free, 00h DOS program, 28h Windows
                            ; application, 68h Windows itself
R_NEXT      equ 2Ah         ; the next record in switching order
R_SESS      equ 2Bh         ; its session (swap file number, low byte)
R_SESSHI    equ 2Ch         ; 10h (swap file number, high byte)
R_SWAPPED   equ 2Dh         ; the swap directory its file is in, 1 or 2 (0: none)
R_HWND      equ 30h
REC_WIN     equ 15          ; record 15 is Windows itself
SESS_WIN    equ 0Fh         ; Windows' session
SESS_HI     equ 10h

; INT 2Fh AX=4A05h functions (WIN.COM's switcher interface)
SW_END      equ 2           ; the session at 17Eh has ended: free its record
SW_COUNT    equ 4           ; AX = word at 17Ch
SW_NEXT     equ 3           ; 17Eh := its record's next (a program to run)
SW_BLOCK    equ 5           ; DX:AX -> the block
SW_PEEK     equ 6           ; ES:AX -> the name of the record BX away
SW_TAKE     equ 7           ; make that record the current one

PATHMAX     equ 128

; ---- the MS-DOS 5 task switcher's notifications (INT 2Fh AX=4B01h's
; clients; AX), told with the session's number in BX ----
NT_QUERY    equ 1           ; may the session be suspended?
NT_SUSPEND  equ 2           ; it is about to be (interrupts disabled)
NT_ACTIVATE equ 3           ; it is about to run (interrupts disabled)
NT_ACTIVE   equ 4           ; it runs
NT_CREATE   equ 5           ; a new session
NT_DESTROY  equ 6           ; it has ended

; ---- the interrupt controllers' mask registers ----
PIC1_MASK   equ 21h
PIC2_MASK   equ 0A1h

; ---- instance data (MS-DOS 5 task switcher, INT 2Fh AX=4B05h): items
; that each session keeps its own copy of. Windows 3.1's WSWAP asks at its
; start, its DSWAP at the start of each DOS session, and a DOS session's
; values stay its own across switches (SW2, tests/scripts/swap/client.txt).
; INST_DATA in T: the items (up to NINST, INSTBUF bytes together), their
; contents at the start (inst0) and the session's at a switch (instx).
; INST_CODE: inst_scan finds them (DS = CS; a structure with no list,
; 0000:0000, has none; too many bytes: none kept); inst_save copies their
; contents to DS:SI, inst_load back from DS:SI.
NINST       equ 16
INSTBUF     equ 512
%macro INST_DATA 0
n_inst:     dw 0
inst_ptr:   times NINST dd 0
inst_len:   times NINST dw 0
inst0:      times INSTBUF db 0
instx:      times INSTBUF db 0
%endmacro
%macro INST_CODE 0

; @brief Finds the items: INT 2Fh AX=4B05h's chain of startup info
; structures, each with a list of address and length (none: 0000:0000).
; More than INSTBUF bytes together: none is kept.
; @param DS = CS
; @return n_inst, inst_ptr, inst_len; all but ES changed
inst_scan:
        push es
        xor bx, bx
        mov es, bx
        mov cx, cs
        mov dx, sw_entry
        mov ax, 4B05h
        int 2Fh
.si:    mov ax, es                      ; each startup info structure
        or ax, bx
        jz .sid
        push es
        push bx
        les si, [es:bx + 0Eh]           ; its instance data records
        mov ax, es
        or ax, si
        jz .srd
.sr:    mov ax, [es:si]
        or ax, [es:si + 2]
        jz .srd
        mov di, [n_inst]
        cmp di, NINST
        jae .srd
        shl di, 2
        mov ax, [es:si]
        mov [inst_ptr + di], ax
        mov ax, [es:si + 2]
        mov [inst_ptr + di + 2], ax
        shr di, 1
        mov ax, [es:si + 4]
        mov [inst_len + di], ax
        inc word [n_inst]
        add si, 6
        jmp .sr
.srd:   pop bx
        pop es
        les bx, [es:bx + 2]             ; the next one
        jmp .si
.sid:   xor ax, ax                      ; (all must fit our buffers)
        xor bx, bx
.sz:    cmp bx, [n_inst]
        jae .szd
        push bx
        shl bx, 1
        add ax, [inst_len + bx]
        pop bx
        jc .szbig                       ; (64 KB or more)
        inc bx
        jmp .sz
.szd:   cmp ax, INSTBUF
        jbe .szok
.szbig: mov word [n_inst], 0
.szok:  pop es
        ret

; @brief Copies the items' contents to a buffer.
; @param DS:SI the buffer (inst0, instx); DS = CS
; @return all but DS, ES changed
inst_save:
        push es
        xor bx, bx
.l:     cmp bx, [n_inst]
        jae .d
        push bx
        shl bx, 2
        push ds
        lds di, [inst_ptr + bx]
        shr bx, 1
        mov cx, [cs:inst_len + bx]
        xchg si, di                     ; DS:SI the item, ES:DI ours
        push cs
        pop es
        rep movsb
        xchg si, di
        pop ds
        pop bx
        inc bx
        jmp .l
.d:     pop es
        ret

; @brief Copies them back, each with interrupts disabled.
; @param DS:SI the buffer; DS = CS
; @return all but DS, ES changed; interrupts enabled
inst_load:
        push es
        xor bx, bx
.l:     cmp bx, [n_inst]
        jae .d
        push bx
        shl bx, 2
        les di, [inst_ptr + bx]
        shr bx, 1
        mov cx, [inst_len + bx]
        cli
        rep movsb
        sti
        pop bx
        inc bx
        jmp .l
.d:     pop es
        ret
%endmacro

; INT 21h AH=36h's answer (AX sectors a cluster, BX free clusters, CX bytes
; a sector) -> DX:AX the free bytes, FFFFFFFFh when more (a 64 KB cluster
; does not fit a word). Keeps BX; CX lost.
%macro FREE_BYTES 0
        mul cx                          ; DX:AX = bytes a cluster
        push dx
        mul bx                          ; its low word * clusters
        pop cx
        push ax
        push dx
        xchg ax, cx                     ; its high word * clusters, << 16
        mul bx
        pop cx
        test dx, dx
        jnz %%sat
        add cx, ax
        jc %%sat
        pop ax
        mov dx, cx
        jmp %%done
%%sat:  pop ax
        mov ax, 0FFFFh
        mov dx, ax
%%done:
%endmacro

; ---- what both have in T. They declare for it: r_name (in R), blk,
; chain, n_sess, n_cx, sw_version, hook_tab, exec_path, exec_tail, exec_pb,
; fcb1, fcb2, save_ss, save_sp, arena_end, arena_type ----
%macro SWITCHER_CODE 0
; @brief The switcher's entry point, for clients to call.
; @param AX the function: 0 the version; the rest is not supported
; @return 0: ES:BX -> sw_version, CF clear; else CF set
sw_entry:
        test ax, ax
        jnz .ns
        push cs
        pop es
        mov bx, sw_version
        clc
        retf
.ns:    stc
        retf

; @brief Calls WIN.COM's switcher interface, INT 2Fh AX=4A05h.
; @param SI SW_*, BX, CX as it needs
; @return AX, for SW_BLOCK DX:AX, SI, DI, ES as the function says
sw_call:
        mov ax, 4A05h
        int 2Fh
        ret

; @brief The switcher block.
; @return ES:DI -> it; the rest unchanged
get_blk:
        les di, [cs:blk]
        ret

; @brief Tells every MS-DOS 5 task switcher client something. Windows
; 3.1's: NT_CREATE, NT_ACTIVATE and NT_ACTIVE when a session starts, the
; last two when it comes back, NT_QUERY and NT_SUSPEND at a switch (SW1).
; The chain is asked for afresh each time (INT 2Fh AX=4B01h).
; @param AX NT_*; [n_sess] the session, [n_cx] what clients get in CX
; @return AX not 0 if a client refused; DS = CS
notify: push bx
        push cx
        push dx
        push si
        push di
        push es
        push bp
        push ax
        mov ax, 4B01h
        mov cx, cs
        mov dx, sw_entry
        xor bx, bx
        mov es, bx
        int 2Fh
        mov [cs:chain], bx
        mov [cs:chain + 2], es
        pop ax
        xor si, si
.l:     les bx, [cs:chain]
        mov dx, es
        or dx, bx
        jz .done
        mov dx, [es:bx]
        mov [cs:chain], dx
        mov dx, [es:bx + 2]
        mov [cs:chain + 2], dx
        push ax
        push si
        push word [es:bx + 6]
        push word [es:bx + 4]
        mov bp, sp
        push cs
        pop es
        mov di, sw_entry
        mov bx, [cs:n_sess]
        mov cx, [cs:n_cx]
        cmp ax, NT_SUSPEND
        je .cli
        cmp ax, NT_ACTIVATE
        jne .call
.cli:   cli
.call:  call far [bp]
        sti
        cld                             ; (a client may leave DF set)
        add sp, 4
        mov dx, ax
        pop si
        pop ax
        or si, dx
        jmp .l
.done:  mov ax, si
        pop bp
        pop es
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        push cs
        pop ds
        ret

; @brief Writes a byte as two hexadecimal digits.
; @param AL the byte, ES:DI where
; @return DI after them; AX changed
hex2:   push ax
        shr al, 4
        call .d
        pop ax
        and al, 0Fh
.d:     add al, '0'
        cmp al, '9'
        jbe .s
        add al, 'A' - '9' - 1
.s:     stosb
        ret

; @brief Begins a file's name in r_name with a directory.
; @param ES:SI the directory, with its "\"; DS = CS
; @return ES:DI -> where the name goes on, ES = CS; AX, SI changed
dir_name:
        push ds
        push es
        pop ds
        push cs
        pop es
        mov di, r_name
.c:     lodsb
        test al, al
        jz .e
        stosb
        jmp .c
.e:     pop ds
        ret

; @brief Makes a session's swap file's name in r_name: the swap directory
; [swap_dir] says, "~WOA", the session's number in hexadecimal, ".TMP".
; @param AX the session; DS = CS
; @return ES = CS; AX, BX, SI, DI changed
put_name:
        mov bx, ax
        call get_blk
        lea si, [di + B_SWAP1]
        cmp byte [swap_dir], 2
        jne .d
        lea si, [di + B_SWAP2]
.d:     call dir_name
        mov si, s_swap
        movsw
        movsw
        mov al, bh
        call hex2
        mov al, bl
        call hex2
        mov si, s_tmp
        movsw
        movsw
        movsb
        ret
swap_dir:   db 1                ; 1 the first swap directory, 2 the second
s_swap: db '~WOA'
s_tmp:  db '.TMP', 0

; @brief Looks for room for a swap file: 1 KB more than it needs, and what
; MinUserDiskSpace= leaves to the user, in the first swap directory, else in
; the second.
; @param DX:AX the file's bytes; DS = CS
; @return CF clear when there is room, [swap_dir] where; AX, BX, CX, DX, SI,
; DI, ES changed
swap_room:
        mov [.want], ax
        mov [.want + 2], dx
        mov byte [swap_dir], 1
        call get_blk
        lea si, [di + B_SWAP1]
        mov bx, [es:di + B_MIN1]
        call .try
        jnc .r
        mov byte [swap_dir], 2
        call get_blk
        lea si, [di + B_SWAP2]
        mov bx, [es:di + B_MIN2]
        call .try
        jnc .r
        mov byte [swap_dir], 1
        stc
.r:     ret
.try:   inc bx
        mov ax, 1024
        mul bx
        add ax, [.want]
        adc dx, [.want + 2]
        push dx
        push ax
        mov dl, [es:si]
        and dl, 0DFh
        sub dl, 'A' - 1
        mov ah, 36h
        int 21h
        cmp ax, 0FFFFh
        je .none
        FREE_BYTES                      ; DX:AX free
        pop bx
        pop cx                          ; CX:BX wanted
        sub ax, bx
        sbb dx, cx                      ; CF: less
        ret
.none:  pop ax
        pop ax
        stc
        ret
.want:  dd 0

; @brief Hooks the interrupts of hook_tab: for each its number, our handler
; and where the one before is kept; a 0 ends it.
; @param DS = CS, DF clear
; @return ES = CS; AX, BX, DX, SI, DI changed
hooks_on:
        mov si, hook_tab
.l:     lodsb
        test al, al
        jz .r
        push ax
        mov ah, 35h
        int 21h
        mov di, [si + 2]
        mov [di], bx
        mov [di + 2], es
        pop ax
        mov dx, [si]
        mov ah, 25h
        int 21h
        add si, 4
        jmp .l
.r:     push cs
        pop es
        ret

; @brief Runs a program as a child, on our stack, and waits for its end.
; @param exec_path, exec_tail, fcb1, fcb2 (get_program)
; @return CF set if it could not be started; DS = ES = CS, DF clear; the
; rest changed
run_program:
        mov ax, [2Ch]                   ; (our environment)
        mov [exec_pb], ax
        mov [exec_pb + 4], cs
        mov [exec_pb + 8], cs
        mov [exec_pb + 12], cs
        push cs
        pop es
        mov dx, exec_path
        mov bx, exec_pb
        mov [save_ss], ss
        mov [save_sp], sp
        mov ax, 4B00h
        int 21h
        cli
        mov ss, [cs:save_ss]
        mov sp, [cs:save_sp]
        sti
        push cs
        pop ds
        push cs
        pop es
        cld
        ret
%endmacro

; ---- what both do once, at the start: after t_end, so that it is given
; back before the program runs ----
%macro START_CODE 0
; @brief Finds the memory arena's end: our block's, or further when there
; are MCBs after it below the top of memory (INT 12h; UMBs lie beyond).
; @return arena_end, arena_type (its last MCB's); AX, BX, CX, DL, ES changed
arena_find:
        int 12h
        mov cl, 6
        shl ax, cl
        mov bx, ax                      ; top of conventional memory
        mov ax, cs
        dec ax
.w:     mov es, ax
        mov dl, [es:0]
        mov cx, ax
        add cx, [es:3]
        inc cx                          ; the end of this block
        cmp dl, 'Z'
        je .last
        cmp cx, bx
        jae .last
        mov ax, cx
        jmp .w
.last:  mov [arena_end], cx
        mov [arena_type], dl
        ret

; @brief Copies the program's path and tail out of the block (WINOLDAP
; writes other programs' there later) and makes its FCBs.
; @param DS = CS, DF clear
; @return exec_path, exec_tail, fcb1, fcb2; ES = CS; AX, CX, SI, DI changed
get_program:
        push ds
        lds si, [blk]
        push si
        add si, B_PROGRAM
        push cs
        pop es
        mov di, exec_path
        mov cx, PATHMAX - 1
        rep movsb
        pop si
        add si, B_TAIL
        mov di, exec_tail
        mov cx, PATHMAX
        rep movsb
        pop ds
        mov byte [exec_tail + PATHMAX - 1], 0Dh
        mov si, exec_tail + 1
        mov di, fcb1
        mov ax, 2901h
        int 21h
        mov di, fcb2
        mov ax, 2901h
        int 21h
        ret
%endmacro

; @brief Keeps the interrupt vector table in a buffer of 1024 bytes (%1).
; Interrupts disabled, DS = CS, DF clear; CX, SI, DI changed.
%macro IVT_KEEP 1
        push ds
        push es
        push cs
        pop es
        xor si, si
        mov ds, si
        mov di, %1
        mov cx, 512
        rep movsw
        pop es
        pop ds
%endmacro
; @brief Puts it back.
%macro IVT_PUT 1
        push es
        xor di, di
        mov es, di
        mov si, %1
        mov cx, 512
        rep movsw
        pop es
%endmacro
; @brief Keeps the PICs' masks in a word (%1), puts them back. AX changed.
%macro PIC_KEEP 1
        in al, PIC2_MASK
        mov ah, al
        in al, PIC1_MASK
        mov [%1], ax
%endmacro
%macro PIC_PUT 1
        mov ax, [%1]
        out PIC1_MASK, al
        mov al, ah
        out PIC2_MASK, al
%endmacro
