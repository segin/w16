; win.asm - WIN.COM for w16: start Windows.
;
; w16's WIN.COM, a drop-in replacement for Windows 3.1's (ARCHITECTURE.md
; 9.5 has what it is built from: black-box observation of Windows 3.1's
; WIN.COM with the WC1-WC9 probes, tests/wincom.sh). It began as LOSE.COM,
; the Suite16 loader (lose.asm, Copyright (c) 2024 Suite16 Contributors,
; Kirn Gill II; MIT License, win/LICENSE.lose); w16's changes are in
; the public domain (CC0 1.0, LICENSE).
; From LOSE.COM: the DOS version check, the memory shrink, saving the
; INT 23h/2Fh vectors, the /R /S /2 /3 /? switches blanked in the command
; tail for KERNEL, the INT 2Fh check for a running Windows, the paths of
; SYSTEM\DOSX.EXE, WSWAP.EXE, WIN386.EXE.
;
; What it does (the order Windows 3.1's WIN.COM was seen to use):
;   1. DOS 3.10 or later; Windows not already running (INT 2Fh 160Ah,
;      1600h, 4680h).
;   2. The switches at the start of the tail: /3, /S or /2, /R, /? (also
;      with "-"); each is blanked in the tail, which goes on to KERNEL.
;   3. The processor, XMS (and extended memory without it), the mode:
;      /S, /3, or by itself 386 enhanced mode on a 386 with 1024 KB of XMS
;      memory free and WIN386.EXE present, else standard mode.
;   4. Standard mode: SYSTEM\DOSX.EXE and WSWAP.EXE; enhanced: WIN386.EXE;
;      searched in WIN.COM's directory, its SYSTEM, the current directory,
;      the PATH, the PATH's SYSTEMs.
;   5. Its INT 2Fh handler: 160Ah (Windows version and mode), 4B20h (the
;      ExitWindowsExec buffer), in standard mode 4A05h (the block WSWAP
;      reads: DOSX's path and command tail, swap directories, the processor)
;      and 4B05h (the DOS 5 task switcher's instance data).
;   6. The start-up logo if nothing but switches was given: a 16-colour
;      BI_RLE4 bitmap appended to WIN.COM (w16's own, assets/boot), shown
;      centred in VGA mode 12h. (Windows 3.1's WIN.COM is WIN.CNF + a
;      .LGO program + a .RLE bitmap; w16's has no .LGO: it draws the
;      bitmap itself, and finds one appended after an .LGO too.)
;   7. The environment for Windows: its own with "windir=<WIN.COM's
;      directory>" put in place at its end (a lowercase name, which SET
;      cannot make); in standard mode PROMPT= and WINPMT= trade names.
;      DOS's file table grown to 30 entries while Windows runs.
;   8. Runs WIN386.EXE, or WSWAP.EXE (which runs DOSX.EXE, which runs
;      KRNL386/KRNL286.EXE), and again while Windows exits with 42h
;      (restart) or 44h (run the ExitWindowsExec program, then restart).
;   9. Exits with Windows' exit code; enhanced mode: restores the video
;      mode it found (unless Windows ended with an error code).
;
; The program is in three parts: the resident part (data, the INT 2Fh
; handler, the run loop) stays in memory while Windows runs; the
; standard-mode part after it (the switcher block and its INT 2Fh
; functions) only in standard mode; the start-up part after that, and the
; logo, are given back to DOS before Windows starts.

        bits 16
        cpu 8086
        org 100h

start:
        jmp near init
        db 'XW'                         ; at CS:103h: WIN.COM's signature (with
                                        ; "YW" at PSP:FEh, written before each
                                        ; EXEC) for the programs it starts

; ========================================================================
; resident part
; ========================================================================

; ---- the switcher block (INT 2Fh AX=4A05h SI=5), as WSWAP reads it ----
; Offsets observed in Windows 3.1's (WC4, WC3); meanings as far as known.
SB_ONE      equ 000h        ; 01h
SB_CPU      equ 001h        ; processor: 02h 80286, 04h 80386 or later
SB_2        equ 002h        ; 00h 3Bh 00h (UNVERIFIED: meaning unknown)
SB_TAIL     equ 005h        ; DOSX's command tail: length, text, 0Dh
SB_SWAP1    equ 0D7h        ; swap directory (SwapDisk=, TEMP, a root)
SB_SWAP2    equ 11Bh        ; second directory (TEMP; UNVERIFIED details)
SB_DONE     equ 16Fh        ; set to 1 by WSWAP when it ends
SB_RC       equ 171h        ; Windows' exit code, written by WSWAP
SB_ROWS     equ 177h        ; 19h: 25 (UNVERIFIED: screen rows?)
SB_K1       equ 178h        ; 02h 70h 00h 30h (UNVERIFIED)
SB_COUNT    equ 17Ch        ; counted down by SI=2, read by SI=4
SB_17D      equ 17Dh        ; 1 when WSWAP ended to run a DOS program
SB_MINDS    equ 15Fh        ; MinUserDiskSpace: two words (3.1: minspace)
SB_17E      equ 17Eh        ; 0Fh; less 2 at each SI=3 (UNVERIFIED meaning)
SB_K2       equ 17Dh        ; 00h 0Fh FFh FFh (UNVERIFIED)
SB_DOSX     equ 189h        ; DOSX.EXE's full path, ASCIIZ
SB_TASKS    equ 1F0h        ; 15 records of 32h bytes (the switcher's
SB_TASKLEN  equ 32h         ;   tasks?): byte 12h = 80h, word 19h = FFFFh,
SB_NTASKS   equ 15          ;   name at 1Bh; the last one is DOSX's
TK_FLAG     equ 12h
TK_HANDLE   equ 19h
TK_NAME     equ 1Bh
SB_TAIL2    equ 4DEh        ; 22h bytes seen after them (UNVERIFIED)
B_RECS      equ 1D9h        ; the same records seen from their start
REC_SIZE    equ 32h         ;   (ARCHITECTURE.md 9.8, 9.9): 16 of them,
REC_FLAGS   equ 28h         ;   number 15 Windows itself
REC_KIND    equ 29h
REC_NEXT    equ 2Ah
REC_SESS    equ 2Bh         ; +2Bh, +2Ch the session, +2Dh swapped out
REC_WIN     equ 15
SB_SID      equ 173h        ; the session to run next (word; 0 a new one)
SB_WINSID   equ 16Dh        ; Windows' session (100Fh) while swapped out
SB_SWAPID   equ 4F2h        ; WSWAP's swap file number, while it runs
SB_SIZE     equ 500h        ; (Windows 3.1's startup info follows)

PATHMAX     equ 128         ; DOS path names (and command tails) are at
                            ; most 128 bytes: a DOS limit

old2f:      dd 0            ; INT 2Fh before ours
f_int23orig: dd 0           ; INT 23h at start (LOSE.COM saved it too)
mode:       db 0            ; 2 standard, 3 386 enhanced
cpu_type:   db 0            ; 0 8086, 2 80286, 3 80386 or later
vid_mode:   db 3            ; video mode at start
vid_cursor: dw 0607h        ; cursor shape at start (0040:0060h)
vid_rows:   db 18h          ; the BIOS's rows - 1 at start (0040:0084h)
vid_equip:  db 0            ; the equipment byte at start (0040:0010h)
; DOS's system file table grown to 30 entries (as Windows 3.1's WIN.COM:
; WC1's count, tests/wincom.sh files20): a block of sft_paras paragraphs
; linked after the last one (sft_tail) while WIN runs
sft_paras:  dw 0
sft_count:  dw 0
sft_seg:    dw 0
sft_tail:   dd 0
sft_old:    dd 0
exit_code:  db 0
save_ss:    dw 0
save_sp:    dw 0
env_seg:    dw 0            ; Windows' environment: DOS's, windir= put
                            ; in place, or one built in our block
env_src:    dw 0            ; the one we were given
pblock:     dw 0            ; EXEC parameter block: environment,
pb_tail:    dw 80h, 0       ;   command tail,
pb_fcb1:    dw 5Ch, 0       ;   our own FCBs (as Windows 3.1's WIN.COM)
pb_fcb2:    dw 6Ch, 0
wswap_tail: db 2, ' ', 8, 0Dh   ; WSWAP's tail, as Windows 3.1 gives it
                                ; (UNVERIFIED: what the 08h means)
prog_path:  times PATHMAX db 0  ; WIN386.EXE or WSWAP.EXE
; ExitWindowsExec's buffer (INT 2Fh AX=4B20h returns DX:CX = it). As
; Windows 3.1's USER fills it (TK77, tests/apps/tk77.c, which dumps it on
; 3.1 with Microsoft's WIN.COM): the program as given (a path or a bare
; name), NUL-terminated, the rest of the first 80h bytes zero; at 80h the
; parameters as a DOS command tail (a length byte, the text without a
; leading blank, CR). WIN.COM runs it with that tail.
exec_buf:   times 2*PATHMAX db 0
exec_pb:    dw 0, exec_buf + 80h, 0, 5Ch, 0, 6Ch, 0


; ---- the INT 2Fh handler ----
int2f:
        cmp ax, 160Ah                   ; Windows version and mode
        jne .n1
        xor ax, ax
        mov bx, 030Ah
        mov cl, [cs:mode]
        xor ch, ch
        iret
.n1:    cmp ax, 4B20h                   ; ExitWindowsExec's buffer
        jne .n2
        xor ax, ax
        mov dx, cs
        mov cx, exec_buf
        iret
.n2:    cmp byte [cs:mode], 2           ; the rest: standard mode only
        jne .chain
        cmp ax, 4A05h
        je sw_api
        cmp ax, 4B05h
        je sw_identify
.chain: jmp far [cs:old2f]


; ---- run Windows (and again while it asks to be restarted) ----
; Entered from init (by a jump: init's code is given back here) with
; DS = ES = CS. Keeps the resident part (in 386 enhanced mode only up to
; enh_end: Windows 3.1's WIN.COM keeps 57h paragraphs there, EFh in
; standard mode), grows DOS's file table, runs Windows.
launch:
        mov bx, enh_end
        cmp byte [mode], 2
        jne .k
        mov bx, std_end
.k:     cmp word [env_seg], 0           ; windir= in DOS's environment
        jne .sz
        call build_env                  ; else one of ours after the rest
        mov bx, di
.sz:    add bx, 15
        mov cl, 4
        shr bx, cl
        mov ah, 4Ah                     ; keep the resident part
        int 21h
        call sft_grow
run_loop:
        mov ax, [env_seg]
        mov [pblock], ax
        mov [pb_tail + 2], cs
        mov [pb_fcb1 + 2], cs
        mov [pb_fcb2 + 2], cs
        mov word [pb_tail], 80h
        cmp byte [mode], 2
        jne .exec
        ; standard mode: WSWAP gets " \x08", in our PSP as well (as with
        ; Windows 3.1's WIN.COM); its real tail is in the block
        mov si, wswap_tail
        mov di, 80h
        mov cx, 4
        rep movsb                       ; (the block is left as WSWAP left
                                        ; it, as Windows 3.1's WIN.COM does)
.exec:  mov word [0FEh], 'YW'            ; (the signature's other half: launch)
        mov dx, prog_path
        mov bx, pblock
        call exec
        jnc .ran
        ; EXEC failed (WC1's execfail scenarios: an .EXE DOS cannot load):
        ; Windows 3.1's WIN.COM writes "<WSWAP's path>: Missing/unable to
        ; load." in standard mode, the same without a name in 386 enhanced
        ; mode, and exits with FFh, the screen left as it is (the logo's
        ; mode 12h too)
        mov si, prog_path
        cmp byte [mode], 2
        je .nf
        xor si, si
.nf:    call unable
        mov al, 0FFh
        jmp run_exit
.ran:   mov ah, 4Dh
        int 21h                         ; AL = the program's exit code
        cmp byte [mode], 2
        jne .enh
        jmp run_std
.enh:   ; enhanced: restore the video mode found at the start, but only
        ; when Windows ended normally or restarts (after an error Windows
        ; 3.1's WIN.COM leaves the screen as it is; WC1 exit codes)
        test al, al
        jz .vid
        cmp al, 42h
        je .vid
        cmp al, 44h
        jne run_code
.vid:   call vid_mode_set
run_code:
        cmp al, 42h                     ; EW_RESTARTWINDOWS
        je .again
        cmp al, 44h                     ; ExitWindowsExec
        jne run_exit
        call exec_program
.again:                                 ; (the video mode: set above)
        cmp byte [mode], 2
        jne .t
        call std_reset
.t:     mov byte [80h], 0               ; restarted Windows gets no tail
        mov byte [81h], 0Dh
        jmp run_loop
run_exit:
        push ax
        cmp byte [mode], 2
        jne .unh
        call std_exit
.unh:   call sft_drop
        push ds
        lds dx, [old2f]                 ; unhook INT 2Fh
        mov ax, 252Fh
        int 21h
        pop ds
        pop ax
        mov ah, 4Ch
        int 21h

; DOS's system file table to 30 entries (sft_paras, from init): a block
; of sft_count zeroed entries linked after the last (its next FFFFh), as
; Windows 3.1's WIN.COM does on DOS before 10 (WC1, files20); taken out
; again when WIN ends (sft_drop). Without the memory: as it was.
sft_grow:
        mov bx, [sft_paras]
        test bx, bx
        jz .r
        mov ah, 48h
        int 21h
        jc .r
        mov [sft_seg], ax
        mov es, ax
        xor di, di
        mov cl, 3
        shl bx, cl                      ; words
        mov cx, bx
        xor ax, ax
        rep stosw
        mov word [es:0], 0FFFFh         ; the last: no next
        mov ax, [sft_count]
        mov [es:4], ax
        mov ax, es
        les di, [sft_tail]
        mov bx, [es:di]
        mov [sft_old], bx
        mov bx, [es:di + 2]
        mov [sft_old + 2], bx
        mov word [es:di], 0
        mov [es:di + 2], ax
        push cs
        pop es
.r:     ret

sft_drop:
        cmp word [sft_seg], 0
        je .r
        les di, [sft_tail]
        mov ax, [sft_old]
        mov [es:di], ax
        mov ax, [sft_old + 2]
        mov [es:di + 2], ax
        push cs
        pop es
.r:     ret

; the video mode, the equipment byte and a 43/50-line font found at the
; start (Windows 3.1's WIN.COM after its logo: 50 lines again, the 8x8
; font, tests/wincom.sh rows50); keeps AX
vid_mode_set:
        push ax
        push bx
        push es
        mov ax, 40h
        mov es, ax
        mov al, [vid_equip]
        mov [es:10h], al
        pop es
        mov bl, [vid_mode]
        cmp bl, 3                       ; (text modes 2 and 3 only)
        ja .m
        cmp bl, 2
        jb .m
        cmp byte [vid_rows], 2Ah        ; 43 lines: 350 scan lines first
        jne .m
        mov ax, 1201h
        mov bl, 30h
        int 10h
.m:     mov al, [vid_mode]
        xor ah, ah
        int 10h
        mov al, [vid_mode]
        cmp al, 3
        ja .r
        cmp al, 2
        jb .r
        cmp byte [vid_rows], 2Ah
        je .f
        cmp byte [vid_rows], 31h        ; 50 lines
        jne .r
.f:     mov ax, 1112h                   ; the 8x8 font
        xor bl, bl
        int 10h
.r:     pop bx
        pop ax
        ret

; vid_mode_set and the cursor shape found at the start; keeps AX
vid_restore:
        call vid_mode_set
        push ax
        push cx
        mov cx, [vid_cursor]
        mov ax, 0100h
        int 10h
        pop cx
        pop ax
        ret

; EXEC DS:DX with the parameter block at ES:BX (CS); keeps SS:SP
exec:
        mov [save_ss], ss
        mov [save_sp], sp
        mov ax, 4B00h
        int 21h
        cli
        mov ss, [cs:save_ss]
        mov sp, [cs:save_sp]
        sti
        cld
        push cs
        pop ds
        push cs
        pop es
        ret

; run the program ExitWindowsExec left in exec_buf (its tail at 80h, as
; USER writes it: length, text, CR; at most 126 characters taken). The
; buffer is left as USER wrote it (Windows 3.1's WIN.COM: TK77, boot test
; exitexec; NULL parameters are 00 00 0Dh): the CR put after the tail for
; DOS, and a cut length, are taken back after the run
exec_program:
        cmp byte [exec_buf], 0
        je .r
        mov byte [exec_buf + 7Fh], 0    ; (the path ends in its 80h bytes)
        mov bl, [exec_buf + 80h]
        push bx
        cmp bl, 126
        jbe .l
        mov bl, 126
        mov [exec_buf + 80h], bl
.l:     xor bh, bh
        push bx
        mov al, 0Dh
        xchg al, [exec_buf + 81h + bx]
        push ax
        mov ax, [env_seg]
        mov [exec_pb], ax
        mov [exec_pb + 4], cs
        mov [exec_pb + 8], cs
        mov [exec_pb + 12], cs
        mov dx, exec_buf
        mov bx, exec_pb
        call exec
        pop ax
        pop bx
        mov [exec_buf + 81h + bx], al
        pop bx
        mov [exec_buf + 80h], bl
.r:     ret

; write the ASCIIZ string at DS:SI to standard output
print:
        push ax
        push bx
        push cx
        push dx
        mov dx, si
        xor cx, cx
.l:     lodsb
        test al, al
        jz .w
        inc cx
        jmp .l
.w:     mov bx, 1
        mov ah, 40h
        int 21h
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; "<DS:SI>: Missing/unable to load." (SI = 0: no name), as Windows 3.1's
; WIN.COM says it when EXEC fails
unable: test si, si
        jz .u
        call print
.u:     mov si, m_unable
        jmp print

m_unable:   db ': Missing/unable to load.', 0Ah, 0Dh, 0


        align 2
        times 256 db 0                  ; (WIN.COM's own calls only: while
stack_top:                              ; Windows runs it is idle)
enh_end:                                ; (386 enhanced mode keeps this much)

; ---- the standard-mode part: resident in standard mode only ----

; Windows (WSWAP) or a DOS program (DSWAP) has ended: what next
run_std: ; standard mode. WSWAP ends for good when Windows does (its INT
        ; 2Fh 4A05h SI=2 has freed record 15: 17Ch FFh), or to run a DOS
        ; program; DSWAP ends when the program does or is switched away
        ; from. Windows 3.1's WIN.COM then runs the session of record 17Eh
        ; with its number at 173h (the record's bytes 2Bh, 2Ch; 0 for a new
        ; program) as long as Windows is swapped out (16Dh, which WSWAP
        ; sets when it swaps Windows out and clears when Windows ends; a
        ; KERNEL ending with an error never swapped): WSWAP for Windows'
        ; (0Fh), DSWAP for a DOS program's,
        ; after setting the video mode (INT 10h AX=0003h before each, not
        ; before the first WSWAP; SW1, tests/dos/sw1.asm; ARCHITECTURE.md
        ; 9.9). A WSWAP that never marked the block (16Fh, a stand-in that
        ; does not talk to us) ends WIN with FFh, as 3.1's
        cmp byte [block + SB_DONE], 0
        je .noapp
        cmp word [block + SB_WINSID], 0 ; Windows not swapped out: it has
        je .noapp                       ; ended (WSWAP clears 16Dh then)
        cmp byte [block + SB_COUNT], 0FFh
        je .noapp
        mov bl, [block + SB_17E]
        call sw_rec
        cmp byte [bx + REC_KIND], 80h   ; (a free record: nothing to run)
        je .noapp
        mov ax, [bx + REC_SESS]
        mov [block + SB_SID], ax
        call vid_restore
        cmp al, REC_WIN
        jne .dos
        jmp run_loop                    ; Windows: WSWAP
.dos:   cmp byte [dswap_path], 0
        je .direct
        ; DSWAP.EXE (found in the system directory as WSWAP is, at the
        ; start: dswap_path), with WSWAP's tail " \x08"
        mov dx, dswap_path
        mov bx, pblock
        call exec
        jnc run_std
        ; DSWAP could not be started: Windows 3.1's WIN.COM writes
        ; "<DSWAP's path>: Missing/unable to load." and goes back to
        ; Windows, the program ended (its icon gone; an unloadable DSWAP.EXE
        ; in tests/worun.sh); w16 ran it again and again before (an outside
        ; audit, docs/notes/win-audit-triage.md H2, in git history)
        mov si, dswap_path
        call unable
        jmp .ended
.direct:
        ; without DSWAP.EXE: the program at 189h itself (no banner, no
        ; switching), then its record freed as DSWAP's SI=2 does
        mov ax, [env_seg]
        mov [exec_pb], ax
        mov word [exec_pb + 2], block + SB_TAIL
        mov [exec_pb + 4], cs
        mov [exec_pb + 8], cs
        mov [exec_pb + 12], cs
        mov dx, block + SB_DOSX
        mov bx, exec_pb
        call exec
        mov word [exec_pb + 2], exec_buf + 80h
.ended: call sw_free
        or byte [block + SB_K1], 08h
        jmp run_std
.noapp: ; WSWAP leaves Windows' exit code in the block; if it did not end
        ; the way it should, Windows 3.1's WIN.COM exits with FFh
        mov al, [block + SB_RC]
        cmp byte [block + SB_DONE], 0
        jne .sck
        cmp byte [block + SB_COUNT], 0
        jne .sck
        mov al, 0FFh
.sck:   test al, al                     ; (the screen: see .std)
        jz .svid
        cmp al, 42h
        je .svid
        cmp al, 44h
        jne .c
.svid:  call vid_restore
.c:     jmp run_code

; a restart: Windows' record and the block as at the start
std_reset:
        ; Windows' record (15) and the switching state as at the start: a
        ; WSWAP started again for a restart then begins afresh rather than
        ; resuming (it looks at record 15's session, 4F2h). UNVERIFIED what
        ; 3.1's WIN.COM does here: its block after a restart was not dumped
        mov si, sb_k1
        mov di, block + SB_K1
        mov cx, 9
        rep movsb
        mov si, sb_tail2
        mov di, block + SB_TAIL2
        mov cx, 22h
        rep movsb
        mov word [block + SB_SID], 0
        mov byte [block + SB_DONE], 0
        mov byte [block + SB_TAIL], 0
        mov byte [block + SB_TAIL + 1], 0Dh
        ret

; WIN ends in standard mode
std_exit:
        ; MS-DOS 5 task switcher clients: the switcher is going (3.1's
        ; WIN.COM in standard mode: INT 2Fh 4B01h, then each client's
        ; function with AX=7, BX=1, ES:DI=0:0; SW1)
        xor bx, bx
        mov es, bx
        xor cx, cx
        xor dx, dx
        mov ax, 4B01h
        int 2Fh
.cl:    mov ax, es
        or ax, bx
        jz .cld
        push word [es:bx + 2]
        push word [es:bx]
        push word [es:bx + 6]
        push word [es:bx + 4]
        mov bp, sp
        xor di, di
        mov es, di
        mov bx, 1
        mov ax, 7
        call far [bp]
        add sp, 4
        pop bx
        pop es
        jmp .cl
.cld:   push cs
        pop ds
        push cs
        pop es
        jmp smart_restore

; SMARTDrive 3's cache back to its size (init's smart_shrink took
; smart_delta from it: IOCTL write 0Ch, as Windows 3.1's WIN.COM in
; standard mode per the clean-room specification; UNVERIFIED, no
; SMARTDrive 3 in DOSBox-X)
smart_restore:
        cmp word [smart_delta], 0
        je smart_r
        mov byte [smart_buf], 0Ch
smart_write:                            ; smart_buf's function, smart_delta
        mov ax, [smart_delta]
        mov [smart_buf + 1], ax
        mov dx, n_smartaar
        mov ax, 3D00h
        int 21h
        jc smart_r
        mov bx, ax
        mov dx, smart_buf
        mov cx, 3
        mov ax, 4403h
        int 21h
        mov ah, 3Eh
        int 21h
smart_r:
        ret
n_smartaar: db 'SMARTAAR', 0
smart_delta: dw 0
smart_buf:  db 0, 0, 0

; INT 2Fh AX=4A05h: the switcher's interface, function in SI (observed on
; Windows 3.1 with WC3, WC5/WC6 and SW1, tests/dos/sw1.asm; ARCHITECTURE.md
; 9.5, 9.9). Records: 16 of 32h bytes from block+1D9h, record 15 is
; Windows itself; +2Ah the next in switching order (a ring through 15),
; +2Bh/+2Ch the session (swap file number), 17Eh the current record.
sw_api:
        cmp si, 5
        jne .s2
        mov ax, block                   ; DX:AX -> the block
        mov di, ax
        mov dx, cs
        mov si, 0Ah
        iret
.s2:    cmp si, 2
        jne .s3
        ; the session at 17Eh has ended (DSWAP when its program ends,
        ; WSWAP when Windows does): its record freed and unlinked, 17Eh its
        ; next, 17Ch one less (FFh when Windows' was the last). DX:AX ->
        ; a zeroed buffer of CX paragraphs (10h; 3.1: memory of its own,
        ; UNVERIFIED what for), DI -> the block
        push ax
        push bx
        call sw_free
        pop bx
        pop ax
        mov dx, cs
        mov ax, sw_buf
        mov si, sw_x
        mov di, block
        iret
.s3:    cmp si, 3
        jne .s4
        ; WSWAP about to run a DOS program: 17Eh := its record's next (the
        ; program WINOLDAP put first); AX = 17Ch:17Eh (3.1: 020Dh)
        push bx
        mov bl, [cs:block + SB_17E]
        call sw_rec
        mov al, [cs:bx + REC_NEXT]
        mov [cs:block + SB_17E], al
        mov ah, [cs:block + SB_COUNT]
        pop bx
        mov si, sw_stub                 ; (3.1: 0B8Fh, UNVERIFIED)
        mov di, block                   ; DI -> the block (3.1, SW1)
        iret
.s4:    cmp si, 4
        jne .s6
        ; the word at 17Ch (the sessions besides Windows', 17Dh)
        mov ax, [cs:block + SB_COUNT]
        mov di, block                   ; DI -> the block (as SI=5's AX)
        mov si, 8
        iret
.s6:    cmp si, 6
        je .s67
        cmp si, 7
        jne .other
.s67:   ; ES:AX (and DX:SI) -> the name of the record BX steps after 17Eh
        ; in the ring (DSWAP's Alt+Tab title); SI=7 makes it the current
        ; one and moves it to the ring's front, after record 15 (3.1: SW1),
        ; and returns DX:AX = DX:SI without ES (3.1: WC6, tests/wincom.sh
        ; ring)
        push bx
        push cx
        mov cx, bx
        mov bl, [cs:block + SB_17E]
.walk:  jcxz .found
        push bx
        call sw_rec
        mov al, [cs:bx + REC_NEXT]
        pop bx
        mov bl, al
        dec cx
        jmp .walk
.found: cmp si, 7
        jne .name
        mov [cs:block + SB_17E], bl
        push bx                         ; (sw_rotate changes BX)
        call sw_rotate
        pop bx
        jmp .n7
.name:  push cs
        pop es
.n7:    call sw_rec                     ; BX -> the record (its name first)
        mov ax, bx
        mov si, bx
        pop cx
        pop bx
        mov dx, cs
        mov di, block                   ; DI -> the block (3.1, SW1)
        iret
.other: shl si, 1                       ; no such function: AX unchanged
        iret

; BL = a record's number -> BX = its offset in our segment
sw_rec: push ax
        mov al, bl
        and al, 0Fh
        mov ah, REC_SIZE
        mul ah
        add ax, block + B_RECS
        mov bx, ax
        pop ax
        ret

; free record 17Eh: unlinked from the ring, 17Eh its next, 17Ch less one
sw_free:
        push cx
        push si
        mov bl, [cs:block + SB_17E]
        mov cl, bl                      ; CL = the record
        call sw_rec
        mov si, bx
        mov ch, [cs:si + REC_NEXT]      ; CH = its next
        ; the one before it in the ring
        mov bl, REC_WIN
        mov ah, 17
.prev:  push bx
        call sw_rec
        mov al, [cs:bx + REC_NEXT]
        cmp al, cl
        je .gotp
        pop bx
        mov bl, al
        dec ah
        jnz .prev
        jmp .nop
.gotp:  cmp cl, ch                      ; (alone in the ring: 15 at the end)
        je .self
        mov [cs:bx + REC_NEXT], ch
        pop bx
        mov [cs:block + SB_17E], ch
        jmp .fr
.self:  pop bx
.nop:
.fr:    mov byte [cs:si + REC_FLAGS], 0
        mov byte [cs:si + REC_KIND], 80h
        cmp cl, REC_WIN                 ; (3.1's leaves the freed record's
        je .nx                          ; next pointing to its next's
        mov bl, ch                      ; next: SW1)
        call sw_rec
        mov al, [cs:bx + REC_NEXT]
        mov [cs:si + REC_NEXT], al
.nx:    mov byte [cs:si + REC_SESS], 0
        mov byte [cs:si + REC_SESS + 1], 0
        mov byte [cs:si + REC_SESS + 2], 0
        dec byte [cs:block + SB_COUNT]
        pop si
        pop cx
        ret

; SI=7: record 17Eh first in the ring (after record 15), the ring rotated,
; the others keeping their cyclic order (fits every SI=7 seen on 3.1, and
; Microsoft's DSWAP on w16's WIN.COM needs it: tests/swap.sh -w two;
; WINOLDAP's resume orders differently: winoldap.c to_front)
sw_rotate:
        push ax
        push cx
        push dx
        push si
        mov cl, [cs:block + SB_17E]
        cmp cl, REC_WIN
        je .r
        mov bl, REC_WIN
        call sw_rec
        mov si, bx                      ; SI -> record 15
        cmp [cs:si + REC_NEXT], cl
        je .r
        mov ch, REC_WIN                 ; CH: the one before 17Eh
        mov dh, REC_WIN                 ; DH: the last before 15
        mov dl, [cs:si + REC_NEXT]
        mov ah, 17
.w:     cmp dl, REC_WIN
        je .done
        mov bl, dl
        call sw_rec
        mov al, [cs:bx + REC_NEXT]
        cmp al, cl
        jne .n
        mov ch, dl
.n:     mov dh, dl
        mov dl, al
        dec ah
        jnz .w
        jmp .r
.done:  cmp ch, REC_WIN                 ; (not in the ring)
        je .r
        mov al, [cs:si + REC_NEXT]
        mov bl, dh
        call sw_rec
        mov [cs:bx + REC_NEXT], al      ; the last -> the old first
        mov bl, ch
        call sw_rec
        mov byte [cs:bx + REC_NEXT], REC_WIN
        mov [cs:si + REC_NEXT], cl
.r:     pop si
        pop dx
        pop cx
        pop ax
        ret

sw_stub:
        retf

; INT 2Fh AX=4B05h: identify instance data. Pass it down the chain first,
; then put ours in front of what came back.
sw_identify:
        pushf
        call far [cs:old2f]
        mov [cs:sw_next], bx
        mov [cs:sw_next + 2], es
        push cs
        pop es
        mov bx, swstart
        xor ax, ax
        iret

; Build the environment for Windows at env_area: ours, then
; "windir=<dir>". Returns DI = its end (offset in our segment). The strings
; that do not fit in our memory block (and our segment) with windir= after
; them are left out (an outside audit, docs/notes/win-audit-triage.md M4, in git history:
; nothing bounded the copy).
build_env:
        mov ax, env_area                ; (a paragraph boundary)
        mov cl, 4
        shr ax, cl
        mov bx, cs
        add ax, bx
        mov [env_seg], ax
        mov dx, [2]                     ; DX = the end of our memory block
        sub dx, bx                      ; in our segment, less windir=,
        cmp dx, 0FFFh                   ; the directory, its NUL and the
        jbe .lim                        ; environment's
        mov dx, 0FFFh
.lim:   shl dx, cl
        sub dx, 7 + PATHMAX + 1
        mov di, env_area
        mov ax, [2Ch]
        mov [env_src], ax
        test ax, ax
        jz .none
        push ds
        mov ds, ax
        xor si, si
.c:     cmp byte [si], 0                ; copy each string
        je .end
        mov bx, di
.s:     cmp di, dx
        jae .full
        lodsb
        stosb
        test al, al
        jnz .s
        jmp .c
.full:  mov di, bx                      ; (this one and the rest left out)
.end:   pop ds
.none:  mov si, s_windir
.w:     lodsb
        stosb
        test al, al
        jnz .w
        xor al, al                      ; the end of the environment
        stosb
        ret


; the block's constants (also for a restart: resident)
sb_tail2:   db 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0FFh, 0FFh, 0FFh, 0FFh, 0, 0
            db 0, 46h, 68h, 0Fh, 0, 0, 0, 0, 0, 0FFh, 0FFh, '0310', 1, 0, 0
sb_k1:      db 02h, 70h, 00h, 30h, 00h, 00h, 0Fh, 0FFh, 0FFh
s_windir:   db 'windir='
windir:     times PATHMAX db 0  ; WIN.COM's directory, no trailing "\"
dswap_path: times PATHMAX db 0  ; DSWAP.EXE (standard mode's DOS programs)

; MS-DOS 5 task switcher: our startup info (INT 2Fh AX=4B05h) and its one
; instance data item, the last system file table block's link to the
; next (4 bytes), as Windows 3.1's WIN.COM declares (WC4, WC8).
swstart:    dw 3            ; version
sw_next:    dd 0            ; the chain we were given
            dd 0, 0         ; virtual device file, reference data
            dw sw_inst, 0   ; instance data list
sw_inst:    dd 0            ; -> the last SFT block's link
            dw 4
            dd 0            ; end of list
; INT 2Fh AX=4A05h SI=6/7 return a pointer to the last task record's
; name (Windows 3.1: block + 4C7h, "dosx.exe")
sw_x        equ block + SB_TASKS + (SB_NTASKS - 1) * SB_TASKLEN + TK_NAME

        align 2
block:      times SB_SIZE db 0
; INT 2Fh AX=4A05h SI=2's buffer: CX paragraphs (10h, from WSWAP and
; DSWAP), zeros (WC3 on Windows 3.1: the 64 bytes at the DX:AX it returns
; were 0 for both callers, DX 010Fh in two runs where WIN.COM was at
; 0192h and 0194h: memory of its own, not its code)
SW_BUFP     equ 10h
sw_buf:     times SW_BUFP * 16 db 0

std_end:                                ; (standard mode keeps this much)
        align 16
env_area:                               ; an environment built here goes
                                        ; over the start-up code

; ========================================================================
; start-up part (given back to DOS before Windows runs)
; ========================================================================

init:
        cld                             ; (Windows 3.1's WIN.COM hangs when
        mov sp, stack_top               ; started with DF set: WCE -d)
        call check_dos_version
        call check_conv_mem
        call get_original_vectors
        mov ah, 0Fh
        int 10h
        mov [vid_mode], al
        push es
        mov ax, 40h
        mov es, ax
        mov ax, [es:60h]                ; the BIOS's cursor shape
        mov [vid_cursor], ax
        mov al, [es:84h]                ; rows - 1 (43/50 lines: their
        mov [vid_rows], al              ; font back at the end)
        mov al, [es:10h]
        mov [vid_equip], al
        pop es
        call parse_flags
        call check_win_version          ; exits if Windows is running
        call check_cpu
        call get_windir
        ; started as WIN3*.COM: 386 enhanced mode, whatever the switches
        ; say; WIN2*.COM: standard mode (the name's 4th character)
        cmp byte [name_mode], '3'
        jne .n2
        mov byte [want_386], 1
        mov byte [want_std], 0
.n2:    cmp byte [name_mode], '2'
        jne .nn
        mov byte [want_std], 1
        mov byte [want_386], 0
.nn:    cmp byte [want_help], 0
        jne show_help
        cmp byte [want_real], 0
        jne real_mode
        ; /3 needs a 386 (asked for 386 enhanced mode on a 286 or 8086,
        ; Windows 3.1 says this even on an 8086)
        cmp byte [want_std], 0
        jne .not3
        cmp byte [want_386], 0
        je .not3
        cmp byte [cpu_type], 3
        jae .not3
        mov si, m_no386
        jmp fail
.not3:  cmp byte [cpu_type], 0
        jne .cpuok
        mov si, m_cannot
        jmp fail
.cpuok: call check_xms                  ; exits without XMS
        call choose_mode
        cmp byte [mode], 3
        je .enh
        ; standard mode: DOSX.EXE, then WSWAP.EXE
        mov si, n_dosx                  ; (the block's field holds 80 bytes,
        mov di, block + SB_DOSX         ; a DOS path's: a longer one is
        mov cx, B_RECS - SB_DOSX        ; not taken)
        call find_file_n
        jnc .dosx
        mov si, m_nodosx
        jmp fail
.dosx:  call logo                        ; (Windows 3.1's WIN.COM shows the
        mov si, n_wswap                 ; logo before it looks for WSWAP:
        mov di, prog_path               ; without WSWAP the screen is
        call find_file                  ; cleared by the mode set back)
        jnc .wswap
        call logo_off
        mov si, m_notfound
        jmp fail
.wswap: mov si, n_dswap               ; DSWAP for DOS programs (.std)
        mov di, dswap_path
        call find_file
        jnc .dswap
        mov byte [dswap_path], 0
.dswap: call fill_block              ; (reads SYSTEM.INI)
        call heap_check
        call mcb_claim
        call smart_shrink
        jmp .hook
.enh:   mov si, n_win386
        mov di, prog_path
        call find_file
        jnc .enhok
        mov si, m_nowin386
        jmp fail
.enhok: call logo
.hook:  call sft_prep
        call env_inplace
        cmp byte [mode], 2
        jne .hk
        call prompt_swap
.hk:    mov ax, 352Fh
        int 21h
        mov [old2f], bx
        mov [old2f + 2], es
        push cs
        pop es
        mov dx, int2f
        mov ax, 252Fh
        int 21h
        jmp launch

; the logo, if nothing but switches was given; then /N back in the tail
; for USER, which takes it out (user/net.c)
logo:
        call tail_blank
        jnz .n
        call show_logo
.n:     mov si, [nonet_at]
        test si, si
        jz .r
        mov word [si], '/N'
.r:     ret

; back to the video mode we found (Windows 3.1's WIN.COM sets it when
; WSWAP is missing whether or not the logo was shown: the screen clears)
logo_off:
        jmp vid_mode_set

; print DS:SI, exit with FFh
fail:
        call print
        mov al, 0FFh
        mov ah, 4Ch
        int 21h

; ---- DOS 3.10 or later (LOSE.COM checked for 3.x) ----
check_dos_version:
        mov ax, 3000h
        int 21h
        cmp al, 3
        ja .ok
        jb .old
        cmp ah, 10
        jae .ok
.old:   test al, al                     ; DOS 1.x: no AH=40h or 4Ch
        jnz .dos2
        mov dx, m_dosver_d
        mov ah, 9
        int 21h
        int 20h
.dos2:  mov si, m_dosver
        jmp fail
.ok:    ret

; ---- 272,000 bytes (4268h paragraphs) of conventional memory from
; WIN.COM's segment to the top of its block (PSP:2) ----
check_conv_mem:
        mov ax, [2]
        mov bx, cs
        sub ax, bx
        cmp ax, 4268h
        jae .ok
        mov si, m_lowmem
        jmp fail
.ok:    ret

; LOSE.COM saved the INT 23h vector it would hook; w16 keeps it (Windows
; 3.1's WIN.COM leaves INT 23h alone)
get_original_vectors:
        mov ax, 3523h
        int 21h
        mov [f_int23orig], bx
        mov [f_int23orig + 2], es
        push cs
        pop es
        ret

; ---- is Windows running? (INT 2Fh 160Ah; then 1600h and 4680h) ----
check_win_version:
        mov byte [win_running], 1       ; (/?: the help without its last
        mov ax, 160Ah                   ; line, exit code 5: 3.1, helprun*)
        xor bx, bx
        xor cx, cx
        int 2Fh
        test ax, ax
        jnz .no160a
        cmp byte [want_help], 0
        jne .help
        mov si, m_run_std
        cmp cx, 2
        je already_running
        mov si, m_run_enh
        cmp cx, 3
        je already_running
        jmp .generic
.no160a:
        mov ax, 1600h
        int 2Fh
        test al, 7Fh                    ; 00h and 80h: no enhanced mode
        jz .no1600
        mov ax, 1683h                   ; the current VM: 1 with MSDPMI
        xor bx, bx
        int 2Fh
        cmp byte [want_help], 0
        jne .help
        cmp bx, 1
        jne .generic
        mov si, m_msdpmi                ; (no "Type Exit..." lines after it)
        call print
        mov ax, 4C00h
        int 21h
.no1600:
        mov ax, 4680h
        int 2Fh
        test ax, ax
        jz .t4b02
        mov byte [win_running], 0
        ret
.t4b02: ; 4680h answered: Windows 3.0, or MS-DOS 5's task switcher (its
        ; 4B02h answers AX=0 too: DOSSHELL, not Windows; WIN goes on)
        push es
        xor bx, bx
        mov di, bx
        mov es, bx
        mov ax, 4B02h
        int 2Fh
        pop es
        test ax, ax
        jnz .gen
        mov byte [win_running], 0
.help:  ret
.gen:   cmp byte [want_help], 0
        jne .help
.generic:
        mov si, m_run
already_running:
        call print
        mov si, m_run_tail
        call print
        mov ax, 4C00h
        int 21h

; ---- the switches (LOSE.COM's parse_flags) ----
; Only the switches at the start of the tail are WIN.COM's: it stops at
; the first word that is not one of /3 /S /2 /R /? (with "/" or "-").
; Each one is blanked (both characters) and the tail goes on to KERNEL
; (/B, /D:... and anything else are left for KERNEL or WIN386).
parse_flags:
        mov si, 81h
        xor cx, cx
        mov cl, [80h]
        mov bx, si
        add bx, cx                      ; BX = the end of the tail
.skip:  cmp si, bx
        jae .end
        mov al, [si]
        cmp al, ' '
        je .next
        cmp al, 9
        je .next
.sw:    cmp al, '/'
        je .flag
        cmp al, '-'
        jne .end                        ; a word that is not a switch
.flag:  lea di, [si + 1]
        cmp di, bx                      ; nothing after the "/"
        jae .end
        mov al, [si + 1]
        cmp al, '3'
        jne .t2
        mov byte [want_386], 1
        jmp .blank
.t2:    cmp al, '2'
        je .tstd
        and al, 0DFh                    ; upper case
        cmp al, 'S'
        jne .tr
.tstd:  mov byte [want_std], 1
        jmp .blank
.tr:    cmp al, 'R'
        jne .tn
        mov byte [want_real], 1
        jmp .blank
.tn:    cmp al, 'N'                     ; /N: no network. It is USER's: blank
        jne .tl                         ; here (the logo is shown), put back
        mov [nonet_at], si              ; for it by `logo`
        jmp .blank
.tl:    cmp al, 'L'                     ; /L, /E: Windows 3.0's, taken and
        je .blank                       ; ignored (blanked)
        cmp al, 'E'
        jne .th
        jmp .blank
.th:    cmp byte [si + 1], '?'
        jne .end                        ; not ours: stop here
        mov byte [want_help], 1
.blank: mov word [si], 2020h            ; replace the switch with blanks
        add si, 2
        cmp si, bx                      ; another switch right after it
        jae .end
        mov al, [si]
        cmp al, '/'
        je .flag
        cmp al, '-'
        je .flag
        jmp .skip
.next:  inc si
        jmp .skip
.end:   ret

; ZF set if the tail is blank (after the switches were blanked)
tail_blank:
        mov si, 81h
        xor cx, cx
        mov cl, [80h]
        jcxz .yes
.l:     lodsb
        cmp al, ' '
        je .n
        cmp al, 9
        je .n
        ret                             ; ZF clear
.n:     loop .l
.yes:   xor ax, ax
        ret

; ---- the processor: 8086, 80286 or 80386+ (FLAGS bits 12-15) ----
check_cpu:
        pushf
        xor ax, ax
        push ax
        popf
        pushf
        pop ax
        and ax, 0F000h
        cmp ax, 0F000h                  ; 8086/8088: bits 12-15 stay set
        je .c86
        mov ax, 0F000h
        push ax
        popf
        pushf
        pop ax
        and ax, 0F000h                  ; 80286 (real mode): stay clear
        jz .c286
        mov byte [cpu_type], 3
        jmp .r
.c286:  mov byte [cpu_type], 2
        jmp .r
.c86:   mov byte [cpu_type], 0
.r:     popf
        ret

; ---- XMS (HIMEM.SYS) and how much of it is free ----
check_xms:
        mov ax, 4300h
        int 2Fh
        cmp al, 80h
        je .xms
        mov ah, 88h                     ; extended memory without XMS?
        int 15h
        jc .none
        test ax, ax
        jz .none
        mov si, m_himem
        jmp fail
.none:  mov si, m_cannot
        jmp fail
.xms:   mov ax, 4310h
        int 2Fh
        mov [xms_entry], bx
        mov [xms_entry + 2], es
        push cs
        pop es
        ; its version: XMS 2.0 or later, and with 2.x the driver's
        ; revision 2.28 or later; AX 0 counts as no XMS driver
        xor ah, ah
        call far [xms_entry]
        test ax, ax
        jz .noxms
        cmp ah, 2
        jb .bad
        ja .vok
        cmp bx, 0228h
        jae .vok
.bad:   mov si, m_badhimem
        jmp fail
.noxms: mov ah, 88h
        int 15h
        jc .none
        test ax, ax
        jz .none
        mov si, m_himem
        jmp fail
.vok:   jmp xms_measure

; XMS memory free, in KB, as Windows 3.1's WIN.COM counts it: the HMA's
; 64 KB if it can be had (taken and given back), and XMS's total free
; (3.1 with DOS out of the HMA: 1020 KB free plus the HMA is 386 enhanced
; mode, tests/wincom.sh hma1020)
xms_measure:
        xor si, si
        mov ah, 01h                     ; request the HMA
        mov dx, 0FFFFh
        call far [xms_entry]
        cmp ax, 1
        jne .nh
        mov ah, 02h                     ; and give it back
        call far [xms_entry]
        mov si, 64
.nh:    mov ah, 08h                     ; query free extended memory
        xor bl, bl
        call far [xms_entry]
        add si, dx                      ; DX = total free, in KB
        jnc .s
        mov si, 0FFFFh
.s:     mov [xms_free], si
        ret

; at least 1024 KB of XMS memory for 386 enhanced mode? ZF/CF as CMP of
; xms_free with 1024. Short of it, as Windows 3.1's WIN.COM (per the
; clean-room specification): INT 2Fh 1605h (Windows starting: TSRs such as
; SMARTDrive 4 give memory up), counted again, 1606h (not after all); then
; SMARTDrive 3's cache in XMS memory counted as free
xms_enough:
        cmp word [xms_free], 1024
        jae .r
        push ds
        push es
        xor bx, bx
        mov cx, bx
        mov dx, bx
        mov si, bx
        mov es, bx
        mov ds, bx
        mov di, 030Ah
        mov ax, 1605h
        int 2Fh
        pop es
        pop ds
        call xms_measure
        mov ax, 1606h
        xor dx, dx
        int 2Fh
        cmp word [xms_free], 1024
        jae .r
        call smart_info
        jc .no
        cmp byte [smart_buf40 + 3], 1   ; the cache in XMS memory
        jne .no
        mov ax, [smart_buf40 + 22h]
        sub ax, [smart_buf40 + 26h]
        jbe .no
        mov cl, 4
        shl ax, cl                      ; (in 16 KB units)
        add [xms_free], ax
        jnc .no
        mov word [xms_free], 0FFFFh
.no:    cmp word [xms_free], 1024
.r:     ret

; SMARTDrive 3's state: SMARTAAR's 40 bytes (IOCTL read) into smart_buf40;
; CF if there is none
smart_info:
        mov dx, n_smartaar
        mov ax, 3D00h
        int 21h
        jc .r
        mov bx, ax
        mov ax, 4400h                   ; a device that takes IOCTL?
        int 21h
        jc .c
        and dx, 4080h
        cmp dx, 4080h
        jne .cf
        mov dx, smart_buf40
        mov cx, 40
        mov ax, 4402h
        int 21h
        jc .c
        cmp ax, 40
        jb .cf
        mov ah, 3Eh
        int 21h
        clc
        ret
.cf:    stc
.c:     pushf
        mov ah, 3Eh
        int 21h
        popf
.r:     ret

; ---- the mode: /S, /3, or by itself ----
; By itself (observed with WC8: 1020 KB free gives standard mode, 1024 KB
; 386 enhanced): 386 enhanced mode on a 386 or later with 1024 KB of XMS
; memory free and WIN386.EXE to be found; otherwise standard mode.
choose_mode:
        mov byte [mode], 2
        cmp byte [want_std], 0
        jne .r
        mov byte [mode], 3
        cmp byte [want_386], 0
        jne .r
        call default_mode
        test al, al                     ; (neither: standard, which then
        jnz .m                          ; finds no DOSX.EXE)
        mov al, 2
.m:     mov [mode], al
.r:     ret

; AL = 3 or 2: the mode WIN chooses without switches
default_mode:
        cmp byte [cpu_type], 3
        jb .std
        call xms_enough
        jb .std
        mov si, n_win386
        mov di, prog_path
        call find_file
        mov al, 2
        jc .std
        mov al, 3
.r:     ret
        ; standard mode, unless DOSX.EXE is missing: then 386 enhanced
        ; mode after all (on a 386, WIN386.EXE there), less than 1024 KB
        ; of XMS memory free or not
.std:   mov si, n_dosx
        mov di, swap_dir                ; (a scratch buffer here)
        call find_file
        mov al, 2
        jnc .r
        mov al, 0                       ; (neither: 0)
        cmp byte [cpu_type], 3
        jb .r
        mov si, n_win386
        mov di, prog_path
        call find_file
        mov al, 0
        jc .r
        mov al, 3
        ret

; ---- /? (and the mode WIN would choose here) ----
show_help:
        mov si, m_help
        call print
        cmp byte [win_running], 0       ; Windows running (3.1: helprun*)
        jne .cannot
        cmp byte [cpu_type], 0          ; Windows cannot run here at all:
        je .cannot                      ; no last line, exit code 5
        mov ax, 4300h
        int 2Fh
        cmp al, 80h
        jne .cannot
        call check_xms
        call default_mode
        test al, al                     ; neither mode's program (3.1:
        jz .cannot                      ; helpnone, helpnodosx)
        push ax
        mov si, m_help_cfg
        call print
        pop ax
        push ax
        mov si, m_help_enh
        cmp al, 3
        je .p
        mov si, m_help_std
.p:     call print
        pop ax                          ; exit code: the mode, 2 or 3
        mov ah, 4Ch
        int 21h
.cannot:
        mov ax, 4C05h
        int 21h

real_mode:
        mov si, m_real
        jmp fail

; ---- WIN.COM's directory, from the program path after our environment
; (DOS 3+); the current directory if there is none ----
get_windir:
        mov di, windir
        mov ax, [2Ch]
        test ax, ax
        jz .cwd
        push ds
        mov ds, ax
        xor si, si
.f:     cmp word [si], 0
        je .g
        inc si
        jmp .f
.g:     add si, 4                       ; the zeros, the string count
        xor bx, bx                      ; BX = after the last "\"
.c:     lodsb
        cmp di, windir + PATHMAX - 1
        jae .cut
        stosb
        cmp al, '\'
        jne .nb
        mov bx, di
.nb:    test al, al
        jnz .c
.cut:   pop ds
        test bx, bx
        jz .cwd
        mov al, [bx + 3]                ; the program name's 4th character
        mov [name_mode], al
        mov di, bx
        dec di                          ; drop the last "\" and the name
        cmp di, windir + 2              ; ("C:\" keeps its "\")
        ja .z
        inc di
.z:     mov byte [di], 0
        ret
.cwd:   mov di, windir
        call get_cwd
        ret

; DI = buffer: "D:\DIR" (no trailing "\") of the current directory
get_cwd:
        mov ah, 19h
        int 21h
        add al, 'A'
        stosb
        mov al, ':'
        stosb
        mov al, '\'
        stosb
        mov si, di
        xor dl, dl
        mov ah, 47h
        int 21h
        ret

; ---- find a program: DS:SI = file name (lower case, as Windows 3.1's),
; DI = where to put the full path. Searched (as Windows 3.1's WIN.COM,
; observed with DOSBox-X's file log): WIN.COM's directory, its SYSTEM,
; the current directory (UNVERIFIED: seen only where both were the same),
; each PATH directory, each PATH directory's SYSTEM. CF set if not found.
find_file:
        mov cx, PATHMAX
find_file_n:                            ; (CX = the buffer's size)
        mov [ff_lim], cx
        mov [ff_name], si
        mov [ff_out], di
        mov si, windir                  ; <windir>\name
        xor bx, bx
        call try_dir
        jnc .r
        mov si, windir                  ; <windir>\system\name
        mov bx, n_system
        call try_dir
        jnc .r
        mov di, ff_cwd                  ; <cwd>\name
        call get_cwd
        mov si, ff_cwd
        xor bx, bx
        call try_dir
        jnc .r
        xor bx, bx                      ; <each PATH dir>\name
        call try_path
        jnc .r
        mov bx, n_system                ; <each PATH dir>\system\name
        call try_path
.r:     ret

; each PATH entry (BX = subdirectory or 0)
try_path:
        mov [ff_sub], bx
        call find_path_var              ; ES:SI -> the value, CF if none
        jc .none
.entry: cmp byte [es:si], 0
        je .none
        mov di, ff_dir                  ; copy one entry
.cp:    mov al, [es:si]
        test al, al
        jz .got
        inc si
        cmp al, ';'
        je .got
        cmp di, ff_dir + PATHMAX - 1
        jae .cp
        mov [di], al
        inc di
        jmp .cp
.got:   mov byte [di], 0
        push es
        push si
        push cs
        pop es
        mov si, ff_dir
        mov bx, [ff_sub]
        call try_dir
        pop si
        pop es
        jnc .found
        cmp byte [es:si - 1], 0
        jne .entry
.none:  push cs
        pop es
        stc
        ret
.found: push cs
        pop es
        ret

; ES:SI -> the value of PATH= in our environment; CF set if there is none
find_path_var:
        mov ax, [2Ch]
        test ax, ax
        jz .no
        mov es, ax
        xor si, si
.v:     cmp byte [es:si], 0
        je .no
        cmp word [es:si], 'PA'
        jne .skip
        cmp word [es:si + 2], 'TH'
        jne .skip
        cmp byte [es:si + 4], '='
        jne .skip
        add si, 5
        clc
        ret
.skip:  inc si
        cmp byte [es:si - 1], 0
        jne .skip
        jmp .v
.no:    push cs
        pop es
        stc
        ret

; DS:SI = directory, BX = subdirectory ("system\") or 0: build
; dir\[sub]name at [ff_out] and see whether it opens. CF set if not.
try_dir:
        mov di, [ff_out]
        mov dx, di
        add dx, [ff_lim]                ; (the end of the buffer)
        dec dx
.d:     lodsb
        test al, al
        jz .de
        cmp di, dx
        jae .long
        stosb
        jmp .d
.de:    cmp di, [ff_out]
        je .sep
        cmp byte [di - 1], '\'
        je .sub
.sep:   mov al, '\'
        stosb
.sub:   test bx, bx
        jz .name
        mov si, bx
        call .cat
.name:  mov si, [ff_name]
        call .cat
        cmp di, dx
        jae .long
        mov byte [di], 0
        mov dx, [ff_out]
        mov ax, 3D00h                   ; does it open?
        int 21h
        jc .r
        mov bx, ax
        mov ah, 3Eh
        int 21h
        clc
.r:     ret
.long:  stc
        ret
.cat:   lodsb
        test al, al
        jz .ce
        cmp di, dx
        jae .ce
        stosb
        jmp .cat
.ce:    ret

; ---- the switcher block for WSWAP (standard mode) ----
fill_block:
        mov byte [block + SB_ONE], 1
        mov al, 2                       ; WF_CPU286 / WF_CPU386
        cmp byte [cpu_type], 3
        jb .c
        mov al, 4
.c:     mov [block + SB_CPU], al
        mov byte [block + SB_2 + 1], 3Bh
        ; DOSX's tail: "krnl286" and WIN's (blanked) tail
        mov di, block + SB_TAIL + 1
        mov si, n_krnl286
.k:     lodsb
        test al, al
        jz .ke
        stosb
        jmp .k
.ke:    mov al, ' '
        stosb
        mov si, 81h
        xor cx, cx
        mov cl, [80h]
        mov ax, PATHMAX - 10            ; a DOS limit: 127-byte tails
        cmp cx, ax
        jbe .tl
        mov cx, ax
.tl:    rep movsb
        mov ax, di
        sub ax, block + SB_TAIL + 1
        mov [block + SB_TAIL], al
        mov byte [di], 0Dh
        ; 25 (screen rows? Windows 3.1's WIN.COM writes 19h even when the
        ; screen is in a 30-row mode), and the other constants seen there
        mov byte [block + SB_ROWS], 19h
        mov si, sb_k1
        mov di, block + SB_K1
        mov cx, 9
        rep movsb
        ; the task records; the last one named after DOSX.EXE (lower case,
        ; as found)
        mov di, block + SB_TASKS
        mov cx, SB_NTASKS
.tk:    mov byte [di + TK_FLAG], 80h
        mov word [di + TK_HANDLE], 0FFFFh
        add di, SB_TASKLEN
        loop .tk
        mov si, n_dosx
        mov di, sw_x
.tn:    lodsb
        stosb
        test al, al
        jnz .tn
        mov si, sb_tail2
        mov di, block + SB_TAIL2
        mov cx, 22h
        rep movsb
        call swap_dirs
        call sft_link
        mov [swstart + 16], cs          ; (the instance list's segment)
        ret

; the last system file table block's link (DOS's list of lists + 4)
sft_link:
        push es
        mov ah, 52h
        int 21h
        les bx, [es:bx + 4]
.l:     cmp word [es:bx], 0FFFFh
        je .last
        les bx, [es:bx]
        jmp .l
.last:  mov [sw_inst], bx
        mov [sw_inst + 2], es
        pop es
        ret

; ---- standard mode: the heaps of SYSTEM.INI (read by fill_block) ----
; [NonWindowsApp] GlobalHeapSize, plus [standard] NetHeapSize and 4 when
; a NetBIOS answers, at most 64 KB: Windows 3.1's WIN.COM otherwise says
; so on a screen set back to its mode (tests/wincom.sh gheapbig) and exits
; with FFh. UNVERIFIED: the heap 3.1 then allocates and gives out (INT 2Fh
; 4B06h per the specification): not made
heap_check:
        call netbios_check
        mov ax, [ini_gheap]
        cmp byte [netbios], 0
        je .n
        mov bx, [ini_netheap]
        test bx, bx
        jz .n
        add bx, 4
        jc .big
        add ax, bx
        jc .big
.n:     cmp ax, 64
        jbe .r
.big:   call logo_off
        mov si, m_heap
        jmp fail
.r:     ret

; a NetBIOS: INT 5Ch set, and an invalid NCB (command 7Fh) answered 03h
netbios_check:
        mov byte [netbios], 0
        mov ax, 355Ch
        int 21h
        mov ax, es
        or ax, bx
        push cs
        pop es
        jz .r
        mov di, ncb
        mov cx, 32
        xor ax, ax
        rep stosw
        mov byte [ncb], 7Fh
        mov bx, ncb
        int 5Ch
        push cs
        pop es
        cmp al, 03h
        jne .r
        mov byte [netbios], 1
.r:     ret

; ---- standard mode: the free memory blocks below WIN.COM made its own
; (as Windows 3.1's WIN.COM on DOS before 10, per the specification; DOS
; frees them when WIN ends) ----
mcb_claim:
        call dos_before10
        jnc .r
        push es
        mov ah, 52h
        int 21h
        mov ax, [es:bx - 2]             ; the first memory block
        mov dx, cs
        dec dx                          ; (ours)
.l:     cmp ax, dx
        jae .d
        mov es, ax
        cmp word [es:1], 0
        jne .n
        mov [es:1], cs
.n:     cmp byte [es:0], 'Z'
        je .d
        add ax, [es:3]
        inc ax
        jmp .l
.d:     pop es
.r:     ret

; CF set on DOS before 10 (not OS/2's DOS box)
dos_before10:
        mov ax, 3000h
        int 21h
        cmp al, 10
        ret

; ---- standard mode: SMARTDrive 3's cache made smaller while Windows
; runs (its XMS part, or with EMS under a VCPI server), given back at the
; end (smart_restore). Per the specification; UNVERIFIED ----
smart_shrink:
        call smart_info
        jc .r
        test byte [smart_buf40 + 3], 1
        jnz .y
        mov ax, 3567h                   ; EMS under VCPI?
        int 21h
        mov ax, es
        or ax, bx
        push cs
        pop es
        jz .r
        mov ax, 0DE00h
        int 67h
        test ah, ah
        jnz .r
.y:     mov ax, [smart_buf40 + 22h]
        sub ax, [smart_buf40 + 26h]
        jbe .r
        mov [smart_delta], ax
        mov byte [smart_buf], 0Bh
        call smart_write
.r:     ret

; ---- DOS's system file table: entries short of 30, and the block they
; need (sft_grow links it after the shrink; DOS before 10). Entry size:
; 35h on DOS 3.0x-3.3x but 3.00 (38h), else 3Bh ----
sft_prep:
        call dos_before10
        jnc .r
        mov cx, 3Bh
        cmp al, 3
        jne .z
        mov cl, 35h
        test ah, ah
        jnz .z
        mov cl, 38h
.z:     push es
        push cx
        mov ah, 52h
        int 21h
        les bx, [es:bx + 4]
        xor dx, dx                      ; DX = entries
.l:     add dx, [es:bx + 4]
        cmp word [es:bx], 0FFFFh
        je .t
        les bx, [es:bx]
        jmp .l
.t:     mov [sft_tail], bx
        mov [sft_tail + 2], es
        pop cx
        pop es
        cmp dx, 30
        jae .r
        mov ax, 30
        sub ax, dx
        mov [sft_count], ax
        mul cx
        add ax, 6 + 15
        mov cl, 4
        shr ax, cl
        mov [sft_paras], ax
.r:     ret

; ---- windir= in DOS's environment itself (as Windows 3.1's WIN.COM,
; per the specification): over the end of the strings, the string count
; and the program's path, which it always fits in; the programs get that
; environment. Else (no environment, no path after it) launch builds one
; (build_env). After the logo: own_size reads the path ----
env_inplace:
        mov ax, [2Ch]
        test ax, ax
        jz .no
        mov es, ax
        xor di, di
.str:   cmp byte [es:di], 0             ; the empty string: the end
        je .p
.ch:    inc di
        cmp byte [es:di - 1], 0
        jne .ch
        jmp .str
.p:     cmp word [es:di + 1], 1         ; then the program's path
        jne .no
        lea bx, [di + 3]
.al:    cmp byte [es:bx], 0
        je .ae
        inc bx
        jmp .al
.ae:    mov si, windir                  ; CX = what windir= takes
        mov cx, 7 + 2
.wl:    lodsb
        test al, al
        jz .we
        inc cx
        jmp .wl
.we:    mov ax, bx                      ; the room: DI to BX, inclusive
        sub ax, di
        inc ax
        cmp cx, ax
        ja .no
        mov si, s_windir                ; ("windir=", then windir)
.cp:    lodsb
        stosb
        test al, al
        jnz .cp
        stosb                           ; the environment's end
        mov ax, es
        mov [env_seg], ax
        mov [env_src], ax
.no:    push cs
        pop es
        ret

; ---- standard mode: PROMPT= and WINPMT= swap names when both are there
; (their first five letters; Windows 3.1's WIN.COM, tests/wincom.sh
; winpmt: so WINPMT is the prompt in Windows' DOS sessions) ----
prompt_swap:
        mov ax, [env_seg]
        test ax, ax
        jz .r
        mov es, ax
        mov si, n_prompt
        call env_find
        jc .r
        mov dx, di
        mov si, n_winpmt
        call env_find
        jc .r
        mov si, dx
        mov cx, 5
.x:     mov al, [es:si]
        xchg al, [es:di]
        mov [es:si], al
        inc si
        inc di
        loop .x
.r:     push cs
        pop es
        ret

; ES = an environment, DS:SI = "NAME=": ES:DI -> the string, CF if none
env_find:
        xor di, di
.s:     cmp byte [es:di], 0
        je .no
        push si
        push di
.c:     lodsb
        test al, al
        jz .hit
        cmp al, [es:di]
        jne .miss
        inc di
        jmp .c
.hit:   pop di
        pop si
        clc
        ret
.miss:  pop di
        pop si
.n:     inc di
        cmp byte [es:di - 1], 0
        jne .n
        jmp .s
.no:    stc
        ret

; The swap directories: SYSTEM.INI [NonWindowsApp] SwapDisk= if it is a
; directory, else the TEMP variable's if it is one, else the root of the
; first local drive; each with a "\" at the end. The second: that drive's
; current directory (ARCHITECTURE 9.5).
;
; The drive: the first from A: that INT 21h 4409h (IOCTL: remote?) accepts
; and 4408h (removable?) does not call removable. Windows 3.1's WIN.COM
; asks 4408h/4409h there and no INT 13h (DOSBox-X's log); in DOSBox,
; where 4409h fails for A: and B:, it chose C:, in DOSBox-X, where 4409h
; answers for A: (no disk; 4408h fails), A:. It used to be INT 13h 08h's
; first hard disk, A: without one, which in DOSBox (no BIOS hard disk)
; gave A: where 3.1 gave C:, and the DOS prompt (WINOLDAP) could not swap.
; UNVERIFIED: the remote and removable tests (neither emulator has one).
swap_dirs:
        push cs
        pop es
        mov bl, 1
.dr:    mov ax, 4409h
        int 21h
        jc .drn
        test dh, 10h                    ; DX bit 12: remote
        jnz .drn
        mov ax, 4408h
        int 21h
        jc .dry                         ; no answer: not removable
        test ax, ax
        jz .drn                         ; 0: removable
.dry:   mov al, bl
        add al, 'A' - 1
        jmp .hd
.drn:   inc bl
        cmp bl, 26
        jbe .dr
        mov al, 'C'
.hd:    mov di, root_dir
        stosb
        mov ax, '\' * 256 + ':'
        stosw
        xor al, al
        stosb
        ; SwapDisk=, then TEMP: each is made current to see that it is a
        ; directory. As with Windows 3.1's WIN.COM, a TEMP on another drive
        ; stays that drive's current directory, SwapDisk='s does not
        ; (tests/wincom.sh otherdrive, otherdrive2, otherdrive3)
        mov di, swap_dir
        mov byte [di], 0
        call read_swapdisk
        mov byte [swap_ok], 0
        mov si, swap_dir
        cmp byte [si], 0
        je .temp
        call is_dir_drv
        jc .temp
        mov byte [swap_ok], 1
.temp:  mov byte [temp_dir], 0
        mov si, n_temp
        call find_env_var
        jc .notemp
        mov di, temp_dir
        call copy_dir_es
        mov si, temp_dir
        call is_dir
        jnc .notemp
        mov byte [temp_dir], 0
.notemp:
        mov si, swap_dir
        cmp byte [swap_ok], 0
        jne .s1
        mov si, temp_dir
        cmp byte [si], 0
        jne .s1
        mov si, root_dir
.s1:    mov di, block + SB_SWAP1
        call copy_slash
        ; the second, when that drive is the current one: its current
        ; directory. Windows 3.1's in DOSBox: C:\WINDOWS\ started from
        ; C:\WINDOWS, C:\TMP\ from C:\TMP, C:\A\ from C:\A, whatever TEMP
        ; is; C:\ when started from Z:. Otherwise (DOSBox-X: the drive is
        ; A:, the current one C:) TEMP's directory (not a root) with the
        ; drive's letter on it and a second "\" when SwapDisk= did not give
        ; the first (C:\TMP: A:\TMP\\, seen with WC4), else the root.
        ; UNVERIFIED: the rule behind both (3.1's buffer after a failed
        ; INT 21h 47h for A: in DOSBox-X?)
        mov ah, 19h
        int 21h
        add al, 'A'
        cmp al, [root_dir]
        jne .nocwd
        mov si, cwd_buf + 3
        xor dl, dl
        mov ah, 47h
        int 21h
        jc .nocwd
        mov ax, [root_dir]
        mov [cwd_buf], ax
        mov byte [cwd_buf + 2], '\'
        mov si, cwd_buf
        mov di, block + SB_SWAP2
        jmp .s2
.nocwd: mov di, block + SB_SWAP2
        mov si, temp_dir
        cmp byte [si], 0
        je .s2root
        cmp byte [si + 3], 0            ; "C:\" alone: the root
        je .s2root
        cmp byte [swap_ok], 0
        jne .s2
        call copy_slash
        mov al, [root_dir]
        mov [block + SB_SWAP2], al
        mov word [di], '\'
        ret
.s2root:
        mov si, root_dir
.s2:    call copy_slash
        ret

; copy DS:SI to DI with a "\" at the end (unless there is one), ASCIIZ;
; at most 64 bytes (the size of the block's fields: DOS paths are 64)
copy_slash:
        mov cx, 63
.l:     lodsb
        test al, al
        jz .e
        stosb
        loop .l
.e:     cmp byte [di - 1], '\'
        je .z
        mov al, '\'
        stosb
.z:     mov byte [di], 0
        ret

; CF clear if DS:SI names a directory (it can be made current: as
; Windows 3.1's WIN.COM tests it, with INT 21h 47h/3Bh). Only the current
; drive's directory is put back: TEMP on another drive stays its current
; one, as with Windows 3.1's (tests/wincom.sh otherdrive; an outside
; audit's L3, docs/notes/win-audit-triage.md, in git history)
is_dir:
        push si
        mov di, isdir_save              ; the current directory, to go back
        mov al, '\'
        stosb
        mov si, di
        xor dl, dl
        mov ah, 47h
        int 21h
        pop si
        push si
        mov dx, si
        mov ah, 3Bh
        int 21h
        pushf
        mov dx, isdir_save
        mov ah, 3Bh
        int 21h
        popf
        pop si
        ret

; is_dir, but the current directory of DS:SI's own drive is put back
is_dir_drv:
        push si
        mov ah, 19h
        int 21h                         ; DL = the drive (1 = A:)
        mov dl, al
        inc dl
        cmp byte [si + 1], ':'
        jne .d
        mov dl, [si]
        and dl, 0DFh
        sub dl, 'A' - 1
.d:     mov di, isdir_save              ; "D:\" and its current directory
        mov al, dl
        add al, 'A' - 1
        mov [di], al
        mov word [di + 1], '\' * 256 + ':'
        lea si, [di + 3]
        mov ah, 47h
        int 21h
        pop si
        push si
        jc .r                           ; (no such drive)
        mov dx, si
        mov ah, 3Bh
        int 21h
        pushf
        mov dx, isdir_save
        mov ah, 3Bh
        int 21h
        popf
.r:     pop si
        ret

; ES:SI = a variable's value: copy to DS:DI (at most PATHMAX - 1 bytes)
copy_dir_es:
        mov cx, PATHMAX - 1
.l:     mov al, [es:si]
        test al, al
        jz .e
        mov [di], al
        inc si
        inc di
        loop .l
.e:     mov byte [di], 0
        push cs
        pop es
        ret

; ES:SI -> the value of the variable named at DS:SI ("NAME="); CF if none
find_env_var:
        mov dx, si
        mov ax, [2Ch]
        test ax, ax
        jz .no
        mov es, ax
        xor di, di
.v:     cmp byte [es:di], 0
        je .no
        mov si, dx
        mov bx, di
.c:     lodsb
        test al, al
        jz .hit
        cmp al, [es:bx]
        jne .skip
        inc bx
        jmp .c
.hit:   mov si, bx
        clc
        ret
.skip:  inc di
        cmp byte [es:di - 1], 0
        jne .skip
        jmp .v
.no:    push cs
        pop es
        stc
        ret

; SYSTEM.INI (found as the programs are): [NonWindowsApp] SwapDisk= into
; swap_dir, GlobalHeapSize= (KB) into ini_gheap, MinUserDiskSpace= (one
; or two numbers, KB) into the block at 15Fh and 161h (3.1: tests/wincom.sh
; minspace); [standard] NetHeapSize= into ini_netheap. Read a line at a
; time, so the file may be any size.
read_swapdisk:
        mov si, n_sysini
        mov di, ini_path
        call find_file
        jc .r
        mov dx, ini_path
        mov ax, 3D00h
        int 21h
        jc .r
        mov [ini_h], ax
        mov word [ini_n], 0
        mov word [ini_p], 0
        mov byte [ini_sec], 0
.line:  call ini_getline                ; DS:SI = the line, CF at the end
        jc .close
        call skip_blanks
        cmp byte [si], '['
        jne .key
        inc si
        mov byte [ini_sec], 0
        mov bl, 1
        mov di, n_nonwin
        call match_ci
        je .sec
        mov bl, 2
        mov di, n_standard
        call match_ci
        jne .line
.sec:   cmp byte [si], ']'
        jne .line
        mov [ini_sec], bl
        jmp .line
.key:   cmp byte [ini_sec], 2
        je .std
        cmp byte [ini_sec], 1
        jne .line
        mov di, n_gheap
        call ini_key
        jne .k2
        call read_dec
        mov [ini_gheap], ax
        jmp .line
.k2:    mov di, n_minds
        call ini_key
        jne .k3
        call read_dec
        mov [block + SB_MINDS], ax
        call skip_blanks
        call read_dec
        mov [block + SB_MINDS + 2], ax
        jmp .line
.std:   mov di, n_netheap
        call ini_key
        jne .line
        call read_dec
        mov [ini_netheap], ax
        jmp .line
.k3:    mov di, n_swapdisk
        call ini_key
        jne .line
        mov di, swap_dir
        mov cx, PATHMAX - 1
.cp:    lodsb
        cmp al, ' '
        jbe .cpe
        cmp al, ';'
        je .cpe
        stosb
        loop .cp
.cpe:   mov byte [di], 0
        ; drop a trailing "\" (but not from "C:\")
        cmp di, swap_dir + 3
        jbe .line
        cmp byte [di - 1], '\'
        jne .line
        mov byte [di - 1], 0
        jmp .line
.close: mov bx, [ini_h]
        mov ah, 3Eh
        int 21h
.r:     ret

; the line at DS:SI is "KEY =" for the word at DI (any case)? ZF set if
; so, SI then after "=" and blanks
ini_key:
        push si
        call match_ci
        jne .no
        call skip_blanks
        cmp byte [si], '='
        jne .no
        inc si
        call skip_blanks
        pop ax                          ; (drop the saved SI)
        xor ax, ax
        ret
.no:    pop si
        or al, 1
        ret

; a decimal number at DS:SI (0 if none; at most FFFFh) -> AX, SI after it
read_dec:
        xor ax, ax
.l:     mov bl, [si]
        sub bl, '0'
        cmp bl, 9
        ja .r
        inc si
        mov cx, 10
        mul cx
        jc .big
        xor bh, bh
        add ax, bx
        jnc .l
.big:   mov ax, 0FFFFh
.s:     mov bl, [si]                    ; (the rest of the digits)
        sub bl, '0'
        cmp bl, 9
        ja .r
        inc si
        jmp .s
.r:     ret

; the next line of the INI file into ini_line (longer lines are cut: they
; cannot hold a SwapDisk= path anyway); CF at the end of the file
ini_getline:
        mov di, ini_line
        xor dx, dx                      ; DX = bytes in the line
.c:     mov bx, [ini_p]
        cmp bx, [ini_n]
        jb .have
        push di
        push dx
        mov bx, [ini_h]
        mov dx, ini_buf
        mov cx, INIBUF
        mov ah, 3Fh
        int 21h
        pop dx
        pop di
        jc .eof
        test ax, ax
        jz .eof
        mov [ini_n], ax
        mov word [ini_p], 0
        xor bx, bx
.have:  mov al, [ini_buf + bx]
        inc word [ini_p]
        cmp al, 0Ah
        je .eol
        cmp al, 0Dh
        je .c
        cmp al, 1Ah
        je .eof
        cmp dx, INILINE - 1
        jae .c
        mov [di], al
        inc di
        inc dx
        jmp .c
.eol:   mov byte [di], 0
        mov si, ini_line
        clc
        ret
.eof:   mov byte [di], 0
        mov si, ini_line
        test dx, dx
        jnz .last
        stc
        ret
.last:  mov word [ini_n], 0             ; give the last line, then the end
        mov word [ini_p], 0
        clc
        ret

skip_blanks:
.l:     cmp byte [si], ' '
        je .n
        cmp byte [si], 9
        jne .r
.n:     inc si
        jmp .l
.r:     ret

; does DS:SI start with the ASCIIZ word at DI (any case)? ZF set if so,
; SI then after it
match_ci:
        push si
.l:     mov al, [di]
        test al, al
        jz .yes
        mov ah, [si]
        cmp ah, 'a'
        jb .u
        cmp ah, 'z'
        ja .u
        sub ah, 20h
.u:     cmp al, 'a'
        jb .u2
        cmp al, 'z'
        ja .u2
        sub al, 20h
.u2:    cmp al, ah
        jne .no
        inc si
        inc di
        jmp .l
.yes:   pop ax                          ; (drop the saved SI)
        xor ax, ax                      ; ZF set
        ret
.no:    pop si
        or al, 1                        ; ZF clear
        ret

; ---- the start-up logo ----
; A BI_RLE4 bitmap (4 bits a pixel, at most 640 x 480) appended to this
; program: the first "BM" after the program whose file size reaches
; exactly to the end of the file (so a .LGO between, as in Windows 3.1's
; WIN.COM, is skipped, never run). Shown centred in VGA mode 12h with its
; own palette.
show_logo:
        call own_size                   ; AX = our file's size
        jc .r
        mov [file_end], ax
        mov si, program_end
.find:  mov ax, [file_end]
        sub ax, si
        jb .r
        cmp ax, 118                     ; header, info, 16 colours
        jb .r
        cmp word [si], 'BM'
        jne .nx
        cmp [si + 2], ax                ; bfSize = what is left
        jne .nx
        cmp word [si + 4], 0
        je .found
.nx:    inc si
        jmp .find
.found:
        ; validate: BITMAPINFOHEADER, 4 bits, BI_RLE4, fits the screen
        cmp word [si + 14], 40
        jne .r
        cmp word [si + 28], 4
        jne .r
        cmp word [si + 30], 2
        jne .r
        mov ax, [si + 18]               ; width
        test ax, ax
        jz .r
        cmp ax, 640
        ja .r
        cmp word [si + 20], 0
        jne .r
        mov [lg_w], ax
        mov ax, [si + 22]               ; height (bottom-up only)
        test ax, ax
        jz .r
        cmp ax, 480
        ja .r
        cmp word [si + 24], 0
        jne .r
        mov [lg_h], ax
        mov [lg_bmp], si
        ; the BIOS's row count (0040:0084h, rows - 1) is put back after the
        ; mode set: Windows 3.1's WIN.COM leaves the one from before the
        ; logo (observed, a stand-in for WSWAP dumping the BIOS data area:
        ; 18h from 80x25, 31h from 50 lines; the rest as mode 12h sets it).
        ; Windows' display driver reads it when it starts and restores that
        ; text mode when it ends: with mode 12h's 1Dh it gave the 8x8 font
        ; (50 lines) after Windows instead of 80x25
        push es
        mov ax, 40h
        mov es, ax
        mov al, [es:84h]
        mov [bios_rows], al
        mov ax, 0012h                   ; VGA 640 x 480, 16 colours
        int 10h
        mov al, [bios_rows]
        mov [es:84h], al
        pop es
        mov ah, 0Fh                     ; a VGA only: mode 12h, the DAC and
        int 10h                         ; the sequencer are VGA's (Windows
        cmp al, 12h                     ; 3.1's WIN.COM sets the mode on an
        jne .r                          ; EGA, CGA or Hercules card too, the
                                        ; screen staying in text: DOSBox-X,
                                        ; tests/wincom.sh ega, cga, hercules)
        ; palette registers 0-15 -> DAC 0-15, then the bitmap's colours
        push cs
        pop es
        mov dx, pal_regs
        mov ax, 1002h
        int 10h
        mov si, [lg_bmp]
        add si, 14 + 40
        mov di, dac
        mov cx, 16
.pal:   mov al, [si + 2]                ; RGBQUAD: blue, green, red, 0
        shr al, 1
        shr al, 1
        stosb
        mov al, [si + 1]
        shr al, 1
        shr al, 1
        stosb
        mov al, [si]
        shr al, 1
        shr al, 1
        stosb
        add si, 4
        loop .pal
        mov ax, 1012h
        xor bx, bx
        mov cx, 16
        mov dx, dac
        int 10h
        ; placement
        mov ax, 640
        sub ax, [lg_w]
        shr ax, 1
        mov [lg_x0], ax
        mov ax, 480
        sub ax, [lg_h]
        shr ax, 1
        add ax, [lg_h]
        dec ax
        mov [lg_y], ax                  ; screen row of the bottom line
        mov ax, [lg_x0]                 ; the bytes of a plane's row the
        mov cl, 3                       ; logo covers: from lg_xb, lg_nb
        shr ax, cl
        mov [lg_xb], ax
        mov bx, [lg_x0]
        add bx, [lg_w]
        add bx, 7
        shr bx, cl
        sub bx, ax
        mov [lg_nb], bx
        call rle4_draw
.r:     ret

; AX = the size of our own file (the program path after our environment);
; CF set if it cannot be read
own_size:
        mov ax, [2Ch]
        test ax, ax
        jz .no
        push ds
        mov ds, ax
        xor si, si
.f:     cmp word [si], 0
        je .g
        inc si
        jmp .f
.g:     lea dx, [si + 4]
        mov ax, 3D00h
        int 21h
        pop ds
        jc .no
        mov bx, ax
        mov ax, 4202h
        xor cx, cx
        xor dx, dx
        int 21h
        pushf
        push ax
        push dx
        mov ah, 3Eh
        int 21h
        pop dx
        pop ax
        popf
        jc .no
        test dx, dx                     ; a .COM file is less than 64 KB
        jnz .no
        add ax, 100h                    ; as an offset in memory
        jc .no
        clc
        ret
.no:    stc
        ret

; decode the BI_RLE4 bits into a line at a time and draw each line.
; The line holds a byte a pixel (line + lg_x0 + x); DI points at pixel x,
; BP is the room left in the bitmap's width (lg_w - x, at least -8000h):
; pixels at x >= lg_w are dropped. Runs are written a word (two pixels) at
; a time; line_out turns the line into the four planes in one pass and
; copies only the bytes the logo covers. (It took about 11 s at DOSBox's
; cycles=1500, an 8-10 MHz 80286, a call and a bit test a pixel; less than
; a second now: tests/wclogo.sh, docs/notes/win-audit-triage.md P1, in git history. The
; screen is the same, byte for byte.)
rle4_draw:
        mov si, [lg_bmp]
        add si, [si + 10]               ; bfOffBits
        jc .done
        call line_clear
        mov word [lg_rows], 0
        call .bol
.next:  mov ax, [lg_rows]
        cmp ax, [lg_h]
        jae .done
        cmp si, [file_end]
        jae .done
        lodsb
        test al, al
        jz .esc
        ; encoded run: AL pixels, colours alternating from the next byte
        mov cl, al
        xor ch, ch
        lodsb
        mov ah, al
        and ah, 0Fh                     ; AH = the second colour
        shr al, 1
        shr al, 1
        shr al, 1
        shr al, 1                       ; AL = the first
        call .room                      ; CX = the pixels that fit
        shr cx, 1
        rep stosw
        jnc .rd
        stosb
.rd:    mov di, bx
        jmp .next
.esc:   lodsb
        cmp al, 0                       ; end of line
        je .eol
        cmp al, 1                       ; end of bitmap
        je .eob
        cmp al, 2                       ; delta: right, up
        je .delta
        ; absolute: AL pixels follow, in (AL + 1) / 2 bytes, padded to a
        ; whole word
        mov cl, al
        xor ch, ch
        mov ax, cx
        inc ax
        shr ax, 1
        inc ax
        and al, 0FEh
        add ax, si
        jc .done
        push ax                         ; where the next code is
        call .room
        shr cx, 1
        pushf                           ; (an odd pixel last)
        jcxz .ao
.ap:    lodsb
        mov ah, al
        and ah, 0Fh
        shr al, 1
        shr al, 1
        shr al, 1
        shr al, 1
        stosw
        loop .ap
.ao:    popf
        jnc .ad
        lodsb
        shr al, 1
        shr al, 1
        shr al, 1
        shr al, 1
        stosb
.ad:    mov di, bx
        pop si
        jmp .next
.eol:   call line_out
        call .bol
        jmp .next
.delta: lodsb
        xor ah, ah
        add di, ax
        sub bp, ax
        jno .dy
        mov bp, 8000h
.dy:    lodsb
        mov cl, al
        xor ch, ch
        jcxz .dn
.dl:    mov ax, [lg_rows]               ; (no further than the bitmap's top)
        cmp ax, [lg_h]
        jae .done
        call line_out
        loop .dl
.dn:    jmp .next
.eob:   call line_out
.done:  ret
; the start of a line: DI -> its pixel 0, BP = lg_w
.bol:   mov di, line
        add di, [lg_x0]
        mov bp, [lg_w]
        ret
; CX = a run's pixels: BX = DI after all of them, BP less them, CX = those
; that fit (0 if none)
.room:  mov bx, di
        add bx, cx
        sub bp, cx
        jno .r1
        mov bp, 8000h
.r1:    test bp, bp
        jns .r2
        add cx, bp
        jg .r2
        xor cx, cx
.r2:    ret

; clear the line's pixels the logo covers (lg_xb, lg_nb). (line_out calls
; it with ES on the screen: until 2026-11 it cleared 640 bytes of video
; memory at A000:line instead of the line, a black band across the logo)
line_clear:
        push es
        push cs
        pop es
        push di
        push cx
        push ax
        call line_at
        mov di, ax
        mov cx, [lg_nb]
        shl cx, 1
        shl cx, 1                       ; 8 bytes a plane byte: 4 words
        xor ax, ax
        rep stosw
        pop ax
        pop cx
        pop di
        pop es
        ret

; AX = the line's first pixel the logo's bytes cover
line_at:
        mov ax, [lg_xb]
        shl ax, 1
        shl ax, 1
        shl ax, 1
        add ax, line
        ret

; draw the line at screen row lg_y (planar: the four planes' bytes from
; lg_xb, lg_nb of them), go up, clear the line
line_out:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        push es
        ; the planes: each pixel's four bits into BL, BH, DL, DH (8 pixels:
        ; a byte of each plane, the first pixel in bit 7)
        call line_at
        mov si, ax
        mov di, planes
        mov cx, [lg_nb]
.cv:
%rep 8
        lodsb
        shr al, 1
        rcl bl, 1
        shr al, 1
        rcl bh, 1
        shr al, 1
        rcl dl, 1
        shr al, 1
        rcl dh, 1
%endrep
        mov [di], bl
        mov [di + 80], bh
        mov [di + 160], dl
        mov [di + 240], dh
        inc di
        dec cx
        jz .cvd
        jmp .cv
.cvd:
        ; to the screen, a plane at a time (the sequencer's map mask)
        mov ax, [lg_y]
        mov cx, 80
        mul cx
        add ax, [lg_xb]
        mov bx, ax                      ; A000:BX = the row's first byte
        mov ax, 0A000h
        mov es, ax
        mov dx, 3C4h
        mov ax, 0102h                   ; map mask: plane 0
        mov si, planes
.plane: out dx, ax
        push si
        mov di, bx
        mov cx, [lg_nb]
        shr cx, 1
        rep movsw
        adc cx, cx
        rep movsb
        pop si
        add si, 80
        shl ah, 1
        cmp ah, 10h
        jb .plane
        mov ax, 0F02h                   ; all planes again
        out dx, ax
        dec word [lg_y]
        inc word [lg_rows]
        call line_clear
        pop es
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; ---- start-up data ----
want_386:   db 0
want_std:   db 0
want_real:  db 0
nonet_at:   dw 0                        ; where /N was in the tail
want_help:  db 0
win_running: db 0                       ; Windows (or MSDPMI) found running
netbios:    db 0
ini_gheap:  dw 0                        ; [NonWindowsApp] GlobalHeapSize
ini_netheap: dw 0                       ; [standard] NetHeapSize
ncb:        times 64 db 0               ; NetBIOS: the invalid NCB
smart_buf40: times 40 db 0              ; SMARTDrive 3's IOCTL read
name_mode:  db 0                        ; the program name's 4th character
xms_entry:  dd 0
xms_free:   dw 0
ff_name:    dw 0
ff_out:     dw 0
ff_sub:     dw 0
ff_lim:     dw PATHMAX
ff_dir:     times PATHMAX db 0
ff_cwd:     times PATHMAX db 0
ini_path:   times PATHMAX db 0
root_dir:   times 4 db 0
temp_dir:   times PATHMAX db 0
swap_dir:   times PATHMAX db 0
swap_ok:    db 0
isdir_save: times 68 db 0
cwd_buf:    times 68 db 0
INIBUF      equ 512
INILINE     equ 256
ini_h:      dw 0
ini_n:      dw 0
ini_p:      dw 0
ini_sec:    db 0
ini_buf:    times INIBUF db 0
ini_line:   times INILINE db 0
file_end:   dw 0
lg_bmp:     dw 0
bios_rows:  db 0
lg_w:       dw 0
lg_h:       dw 0
lg_x0:      dw 0
lg_y:       dw 0
lg_rows:    dw 0
lg_xb:      dw 0                        ; the first byte of a plane's row
lg_nb:      dw 0                        ;   the logo covers, how many
pal_regs:   db 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0
dac:        times 48 db 0
line:       times 640 db 0
planes:     times 4 * 80 db 0           ; a row of each plane

n_win386:   db 'win386.exe', 0
n_dosx:     db 'dosx.exe', 0
n_wswap:    db 'wswap.exe', 0
n_dswap:    db 'dswap.exe', 0
n_system:   db 'system\', 0
n_sysini:   db 'system.ini', 0
n_krnl286:  db 'krnl286', 0
n_temp:     db 'TEMP=', 0
n_nonwin:   db 'NonWindowsApp', 0
n_swapdisk: db 'SwapDisk', 0
n_gheap:    db 'GlobalHeapSize', 0
n_minds:    db 'MinUserDiskSpace', 0
n_standard: db 'standard', 0
n_netheap:  db 'NetHeapSize', 0
n_prompt:   db 'PROMPT=', 0
n_winpmt:   db 'WINPMT=', 0

; ---- messages: as Windows 3.1's WIN.COM writes them (WC2, redirected
; output), line ends and all, except that the product is called w16
; (ARCHITECTURE.md 3, branding; tests/wincom.sh maps it back) ----
m_notfound: db 'Executable Not Found', 0Dh, 0Ah, 0
m_dosver:   db 'Must have MS-DOS version 3.10 or greater', 0Ah, 0Dh, 0
m_dosver_d: db 'Must have MS-DOS version 3.10 or greater', 0Ah, 0Dh, '$'
m_cannot:   db 'Your computer cannot run w16 in either standard or 386', 0Ah, 0Dh
            db 'enhanced mode.', 0Ah, 0Dh, 0
m_no386:    db 'Cannot run in 386 enhanced mode;', 0Ah, 0Dh
            db 'enter WIN to run in standard mode.', 0Ah, 0Dh, 0
m_himem:    db 'Missing HIMEM.SYS;', 0Ah, 0Dh
            db 'Make sure that the file is in your w16 directory and that its', 0Ah, 0Dh
            db 'location is correctly specified in your CONFIG.SYS file.', 0Ah, 0Dh, 0
; (the next three: only their first words are known from 3.1's;
; UNVERIFIED the rest and the line ends)
m_badhimem: db 'Invalid HIMEM.SYS;', 0Ah, 0Dh
            db 'Make sure that the file is in your w16 directory and that its', 0Ah, 0Dh
            db 'location is correctly specified in your CONFIG.SYS file.', 0Ah, 0Dh, 0
m_heap:     db 'NetHeapSize value too large.', 0Dh, 0Ah
            db 'Reduce the size below 64K.', 0Dh, 0Ah, 0
m_lowmem:   db 'Insufficient conventional memory to run w16.', 0Dh, 0Ah, 0
m_msdpmi:   db 'The MS-DOS Protected Mode Interface (MSDPMI) is running on this computer.', 0Dh, 0Ah, 0
m_nodosx:   db 'Cannot find DOSX.EXE needed to run in standard mode;', 0Ah, 0Dh
            db 'check to ensure the path is correct or reinstall w16.', 0Ah, 0Dh, 0
m_nowin386: db 'Cannot find WIN386.EXE needed to run in 386 enhanced mode;', 0Ah, 0Dh
            db 'check to ensure the path is correct or reinstall w16.', 0Ah, 0Dh, 0
m_real:     db 0Dh, 0Ah
            db 'This version of w16 does not run in real mode.', 0Dh, 0Ah
            db 0Dh, 0Ah
            db 'To run w16 in standard mode, type win /s.', 0Dh, 0Ah
            db 'To run w16 in 386 enhanced mode, type win /3.', 0Dh, 0Ah, 0
m_run_std:  db 'You are already running Standard mode w16.', 0Dh, 0Ah, 0
m_run_enh:  db 'You are already running Enhanced mode w16.', 0Dh, 0Ah
            db 0FEh, ' Press ALT+ENTER to switch this DOS prompt between a window', 0Dh, 0Ah
            db '  and a full screen.', 0Dh, 0Ah, 0
m_run:      db 'You are already running w16.', 0Dh, 0Ah, 0
m_run_tail: db 0FEh, ' Type Exit and press Enter to quit this DOS prompt and', 0Dh, 0Ah
            db '  return to w16.', 0Dh, 0Ah
            db 0FEh, ' Press ALT+TAB to switch to w16 or another application', 0Dh, 0Ah, 0
m_help:     db 0Dh, 0Ah
            db 'Starts w16.', 0Dh, 0Ah
            db 0Dh, 0Ah
            db 'WIN [/3] [/S] [/N] [/B] [/D:[F][S][V][X]]', 0Dh, 0Ah
            db 0Dh, 0Ah
            db '/3    Starts w16 in 386 enhanced mode.', 0Dh, 0Ah
            db '/S    Starts w16 in standard mode.', 0Dh, 0Ah
            db '/N    Starts w16 without its network driver.', 0Dh, 0Ah
            db '/B    Creates a file, BOOTLOG.TXT, that records system messages generated', 0Dh, 0Ah
            db '      during system startup (boot).', 0Dh, 0Ah
            db '/D    Used for troubleshooting when w16 does not start correctly.', 0Dh, 0Ah
            db '  :F  Turns off 32-bit disk access.', 0Dh, 0Ah
            db '      Equivalent to SYSTEM.INI file setting: 32BitDiskAccess=FALSE.', 0Dh, 0Ah
            db '  :S  Specifies that w16 should not use ROM address space between', 0Dh, 0Ah
            db '      F000:0000 and 1 MB for a break point.', 0Dh, 0Ah
            db '      Equivalent to SYSTEM.INI file setting: SystemROMBreakPoint=FALSE.', 0Dh, 0Ah
            db '  :V  Specifies that the ROM routine will handle interrupts from the hard', 0Dh, 0Ah
            db '      disk controller.', 0Dh, 0Ah
            db '      Equivalent to SYSTEM.INI file setting: VirtualHDIRQ=FALSE.', 0Dh, 0Ah
            db '  :X  Excludes all of the adapter area from the range of memory that w16', 0Dh, 0Ah
            db '      scans to find unused space.', 0Dh, 0Ah
            db '      Equivalent to SYSTEM.INI file setting: EMMExclude=A000-FFFF.', 0Dh, 0Ah
            db 0Dh, 0Ah, 0
m_help_cfg: db 'In this configuration, WIN without any switches will launch ', 0
m_help_enh: db 'enhanced mode.', 0Dh, 0Ah, 0
m_help_std: db 'standard mode.', 0Dh, 0Ah, 0

program_end:                            ; a logo bitmap may follow
