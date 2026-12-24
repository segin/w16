; ifshlp.asm - IFSHLP.SYS, the real-mode helper of an installable file
; system (Windows for Workgroups' redirector, IFSMGR.386): a character
; device, IFS$HLP$, that DOS loads from CONFIG.SYS. It stays at the bottom
; of the interrupt chains, passing everything on, until somebody attaches a
; handler to it through its far entry; from then on the network's calls go
; to that handler. ARCHITECTURE.md 12.30 has the interface.
;
;   DEVICE=[path]IFSHLP.SYS [/V] [/I]
;     /V (or Alt held down)  says so on the screen;  /I  INT 3 first
;
; The interface was written from a description and checked by asking the
; reference driver from outside (tests/dos/ifsprobe.c, tests/ifshlp.sh).
;
; How a handler is entered: a far jump, interrupts off, the registers as the
; caller's but BX, a number for what happened; on the stack BX's own value,
; then an IRET frame. "pop bx / iret" goes back: to the caller itself, or
; into this driver where it has something left to do.
;     BX = AH of INT 21h                   76h + AL of INT 2Fh AH=11h (its
;          functions 80h to 8Fh: 26h + AL)
;          C7h Windows starts or ends      C9h DOS idle
;          CAh, CBh a deadline came        CCh a printer's area is full
;          CDh INT 2Fh AH=02h, BFh         CEh Windows ended (function 5)
;          D2h INT 2Fh AH=05h
;
; Which calls it gets, the redirector says with a byte of flags for each
; number from 0 to 255 (flags, 52h): its drives, its open files, its printers.
;
; Build: nasm -f bin -o IFSHLP.SYS ifshlp.asm

        cpu 8086
        bits 16
        org 0

LOCKED      equ 1               ; status: function 6
ATTACHED    equ 2               ; function 1
SECOND      equ 4               ; function 9
NEVER       equ 7FFFh           ; a deadline's high word: none

; ---- the header, and the data others know the places of ----
hdr:    dd -1
        dw 0D000h               ; character, IOCTL, open/close
        dw strategy, interrupt
        db 'IFS$HLP$'
handler dw detached, 0          ; 12h: who is attached
saved   dw 0, 0                 ; 16h: who was, before function 5
status  dw 0                    ; 1Ah
detached:                       ; 1Ch: nobody: back
        pop bx
        iret
        align 4, nop
nuldev  dw 0, 0                 ; 20h: the NUL device's header
shared:                         ; 24h: what function 0 points at
crit    dw 0, 0                 ; DOS's critical error flag (InDOS after it)
thissft dw 59Eh                 ; 28h: in DOS's segment: THISSFT, THISCDS after it
saveat  dw 33Ch, 56Bh           ; its critical errors' room (the ways out that
                                ; may be offered at +0Fh); the attribute
        dw 9
lol     dw 0, 0                 ; 30h: the List of Lists
drive   db 0                    ; 34h: the current drive at function 1
control db 0                    ; 35h: bit 0: leave the timer alone
        db 8
waiting db 0                    ; 37h: tell the handler when DOS is idle
seconds dd 0                    ; 38h: since 1980
millis  dd 0                    ; 3Ch: 55 a tick
due0    dw -1, NEVER            ; 40h: in millis: called at each tick from then
due1    dw -1, NEVER            ; 44h: called once
helper  dw criterr, 0           ; 48h: for a critical error
areas   dw work0, work1, work2  ; 4Ch: the printers'
; 52h: flags, by a number that is a drive (1 = A:), DOS's number of an open
; file, a printer's digit ('1') or a function
F_DRIVE equ 1                   ; the redirector's drive
F_DOS5F equ 2                   ; INT 21h AH=5Fh, by AL: DOS's own
F_FILE  equ 4                   ; the redirector's open file
F_LPT   equ 10h                 ; its printer
F_2A    equ 20h                 ; INT 2Ah, by AH: looked at
F_WIN   equ 40h                 ; INT 2Fh AH=16h, by AL: looked at
F_REDIR equ 80h                 ; INT 2Fh AH=11h, by AL: looked at
flags:  db 0A0h, 0A0h, 82h, 82h, 0A2h, 0C0h, 0C2h, 82h, 0C2h, 0C0h
        times 26h db 80h
        times 47h db 0
        db 82h
        times 8 db 0
        db 0C2h, 80h, 80h, 80h, 0A0h
        times 0Bh db 80h
        times 153h - ($ - $$) db 0
busy    db 0                    ; 153h: how deep in the redirector (it counts)
printed dw 0                    ; 154h: characters taken for its printers
; a printer's characters on their way: how many (FFh: nothing begun), for how
; many there is room, they
work0   db 0FFh, 1
        times 14 db 0
work1   db 0FFh, 1
        times 14 db 0
work2   db 0FFh, 1
        times 14 db 0
        times 1D7h - ($ - $$) db 0
        dw -1, -1
        db 0, 10h, 0, 0, 0, 0
        db 'LPT?   '            ; 1E1h
ended   dw ' ', 0               ; 1E8h: how a program was ended, its parent
; the address the redirector marks its drives and open files with, in
; MS-DOS 4's structures (CDS+52h, SFT+37h)
mark    dw markblk, 0           ; 1ECh

reqptr  dw 0, 0
dosbp   dw 0                    ; DOS's registers during INT 2Fh AX=111Eh
dosds   dw 0
doses   dw 0
part    dw 0                    ; of a second, in ms
pmode   db 0                    ; the printers' redirection mode (INT 2Fh AX=1125h)
handed  db 0                    ; function 5 was called: tell at Windows' end
        align 2, db 0
markblk times 16 db 0

; ---- the device ----
strategy:
        mov [cs:reqptr], bx
        mov [cs:reqptr + 2], es
        retf

interrupt:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        push ds
        push es
        push cs
        pop ds
        les bx, [reqptr]
        mov ax, 8101h
        mov cl, [es:bx + 2]
        cmp cl, 0
        je .init
        cmp cl, 3
        je .ioctl
        cmp cl, 4
        jne .done
        cmp word [es:bx + 12h], 8
        jne .done
.give:  push es
        les di, [es:bx + 0Eh]
        mov word [es:di], 3734h
        mov word [es:di + 2], 0EF70h
        mov word [es:di + 4], api
        mov [es:di + 6], cs
        pop es
        mov ax, 100h
.done:  mov [es:bx + 3], ax
        pop es
        pop ds
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        retf
.ioctl: cmp word [es:bx + 12h], 8
        jne .done
        push es
        les di, [es:bx + 0Eh]
        cmp word [es:di], 0E970h
        jne .no
        cmp word [es:di + 2], 3734h
.no:    pop es
        jne .done
        jmp .give
.init:  jmp init

; ---- the far entry: DWORD FAR CDECL api(WORD function, ...) ----
api:    push bp
        mov bp, sp
        push si
        push di
        push ds
        push cs
        pop ds
        mov si, [bp + 6]
        cmp si, 12
        ja .bad
        add si, si
        call [functions + si]
.out:   pop ds
        pop di
        pop si
        pop bp
        retf
.bad:   call failed
        jmp .out

functions:
        dw f_shared, f_attach, f_detach, f_lpton, f_lptoff, f_handover
        dw f_lock, f_unlock, f_status, f_second, f_callback, f_unsecond, f_info

failed: mov ax, 1
        xor dx, dx
        ret
okay:   xor ax, ax
        cwd
        ret

f_shared:
        mov ax, shared
        mov dx, cs
        ret

f_status:
        mov ax, [status]
        xor dx, dx
        ret

; (both answer 1, whatever the flag was: seen of the reference)
f_lock: or byte [status], LOCKED
        jmp failed
f_unlock:
        and byte [status], ~LOCKED
        jmp failed

; 1: attach a handler (a far address)
f_attach:
        test byte [status], ATTACHED
        jnz failed
        push bx
        push es
        mov ah, 19h
        int 21h
        inc ax
        mov [drive], al
        xor ax, ax
        mov es, ax
        cli
        mov ax, [bp + 8]
        mov [handler], ax
        mov ax, [bp + 10]
        mov [handler + 2], ax
        or byte [status], ATTACHED
        mov ax, -1
        mov [due0], ax
        mov [due1], ax
        mov ax, NEVER
        mov [due0 + 2], ax
        mov [due1 + 2], ax
        mov byte [waiting], 0
        mov bx, first
        mov cx, nfirst
        call hook
        or word [es:410h], 0C000h       ; the BIOS: parallel ports are there
        sti
        pop es
        pop bx
        jmp okay

; 2: detach
f_detach:
        test byte [status], ATTACHED
        jz failed
        push bx
        push es
        xor ax, ax
        mov es, ax
        cli
        and byte [status], ~ATTACHED
        mov word [handler], detached
        mov [handler + 2], cs
        mov bx, first
        mov cx, nfirst
        call unhook
        sti
        pop es
        pop bx
        jmp okay

; 5: Windows takes over: the handler is told when it ends, and detached
f_handover:
        test byte [status], ATTACHED
        jz .no
        cli
        mov ax, [handler]
        mov [saved], ax
        mov ax, [handler + 2]
        mov [saved + 2], ax
        mov byte [handed], 1
        sti
        jmp f_detach
.no:    jmp failed

; 3, 4: a parallel port the machine has not: a made-up address in the BIOS's
; table, so that DOS takes it for one
f_lpton:
        mov cx, 0
        mov dx, 2
        jmp lptset
f_lptoff:
        mov cx, 2
        mov dx, 0
lptset: push bx
        push es
        mov bx, [bp + 8]
        cmp bx, 2
        ja .done
        add bx, bx
        mov ax, 40h
        mov es, ax
        cmp [es:bx + 8], cx
        jne .done
        mov [es:bx + 8], dx
.done:  pop es
        pop bx
        jmp okay

; 9, 11: the second table
f_second:
        test byte [status], SECOND
        jnz .no
        push bx
        push es
        xor ax, ax
        mov es, ax
        cli
        or byte [status], SECOND
        mov bx, second
        mov cx, nsecond
        call hook
        sti
        pop es
        pop bx
        jmp okay
.no:    jmp failed
f_unsecond:
        test byte [status], SECOND
        jz f_second.no
        push bx
        push es
        push cs
        pop es
        cli
        and byte [status], ~SECOND
        mov di, slots
        mov cx, nsecond
.clear: mov word [di], nothing
        mov [di + 2], cs
        add di, 4
        loop .clear
        xor ax, ax
        mov es, ax
        mov bx, second
        mov cx, nsecond
        call unhook
        sti
        pop es
        pop bx
        jmp okay

; 10: a callback for one of its vectors; ES:BX = where the vector went before
f_callback:
        mov al, [bp + 8]
        mov bx, second
        mov di, slots
        mov cx, nsecond
.find:  cmp al, [bx + 6]
        je .found
        add bx, 8
        add di, 4
        loop .find
        jmp failed
.found: cli
        mov ax, [bp + 10]
        mov [di], ax
        mov ax, [bp + 12]
        mov [di + 2], ax
        sti
        mov si, [bx + 2]
        les bx, [si]
        jmp okay

; 12: ES:BX = a word, then INT 17h's vector as it was at the start
f_info: push cs
        pop es
        mov bx, info
        jmp okay
info    dw info
old17at0 dw 0, 0

; ---- hooking: 8 bytes a vector: our handler, where its old one is kept,
; whether it is in the chain, the number ----
%macro vector 1
        dw h%1, ..@old%1, 0, %1
%endmacro
first:  vector 2Ah
        vector 08h
        vector 17h
nfirst  equ ($ - first) / 8
always: vector 21h
        vector 2Fh
nalways equ ($ - always) / 8
second:
%macro secvec 1
        dw s%1, ..@sold%1, 0, %1
%endmacro
%macro everysecond 1
        %1 2Ah
        %1 28h
        %1 08h
        %1 09h
        %1 0Ah
        %1 0Bh
        %1 0Ch
        %1 0Dh
        %1 0Eh
        %1 0Fh
        %1 70h
        %1 72h
        %1 73h
        %1 74h
        %1 76h
        %1 77h
%endmacro
        everysecond secvec
nsecond equ ($ - second) / 8

; hook: BX a table, CX entries, ES 0, interrupts off. One left in the chain
; (unhook) is not put in twice.
hook:   push si
        push di
        push dx
.one:   cmp word [bx + 4], 0
        jne .next
        mov di, [bx + 6]
        add di, di
        add di, di
        mov si, [bx + 2]
        mov ax, [es:di]
        mov dx, [es:di + 2]
        mov [si], ax
        mov [si + 2], dx
        mov ax, [bx]
        mov [es:di], ax
        mov [es:di + 2], cs
        mov word [bx + 4], 1
.next:  add bx, 8
        loop .one
        pop dx
        pop di
        pop si
        ret

; unhook: the same table. A vector somebody has taken since stays: the
; handler passes on by itself when nobody is attached.
unhook: push si
        push di
        push dx
.one:   cmp word [bx + 4], 0
        je .next
        mov di, [bx + 6]
        add di, di
        add di, di
        mov ax, [es:di]
        cmp ax, [bx]
        jne .next
        mov ax, cs
        cmp ax, [es:di + 2]
        jne .next
        mov si, [bx + 2]
        mov ax, [si]
        mov dx, [si + 2]
        mov [es:di], ax
        mov [es:di + 2], dx
        mov word [bx + 4], 0
.next:  add bx, 8
        loop .one
        pop dx
        pop di
        pop si
        ret

; the second table's handlers: the callback, then on
%macro secstub 1
s%1:    call far [cs:slots + SLOT * 4]
        db 0EAh
..@sold%1  dd 0
%assign SLOT SLOT + 1
%endmacro
%assign SLOT 0
        everysecond secstub
nothing:
        retf
slots   times nsecond dd 0

; ---- to the handler ----
; TELL number: with an IRET frame back to the next line
%macro tell 1
        pushf
        push cs
        call %%go
        jmp short %%back
%%go:   push bx
        mov bx, %1
        jmp far [cs:handler]
%%back:
%endmacro

; ---- INT 21h: calls on the redirector's drives and open files, and the
; network functions DOS has none of its own for ----
K_DRIVE equ 1                   ; a drive in DL
K_FILE  equ 2                   ; a handle in BX
K_44    equ 3
K_5E    equ 4
K_5F    equ 5
kinds:  times 1Ch db 0
        db K_DRIVE                      ; 1Ch
        times 36h - 1Dh db 0
        db K_DRIVE                      ; 36h
        times 3Eh - 37h db 0
        db K_FILE, K_FILE, K_FILE, 0, K_FILE, 0, K_44, 0, 0, K_DRIVE    ; 3Eh..47h
        times 57h - 48h db 0
        db K_FILE                       ; 57h
        times 5Ch - 58h db 0
        db K_FILE, 0, K_5E, K_5F        ; 5Ch..5Fh
        times 68h - 60h db 0
        db K_FILE                       ; 68h

h21h:   test byte [cs:status], ATTACHED
        jz .pass
        cmp ah, 68h
        ja .pass
        push bx
        mov bl, ah
        xor bh, bh
        mov bl, [cs:kinds + bx]
        cmp bl, 0
        je .no
        cmp bl, K_DRIVE
        je .drive
        cmp bl, K_FILE
        je .file
        cmp bl, K_5E
        je .5e
        cmp bl, K_5F
        je .5f
        cmp al, 3               ; 44h: by its function
        jbe .file
        cmp al, 6
        jb .no
        cmp al, 7
        jbe .file
        cmp al, 0Ah
        je .file
        ja .no
        pop bx                  ; 4408h, 4409h: a drive in BL
        push bx
        jmp short .drv
.drive: mov bl, dl
.drv:   xor bh, bh
        cmp bl, 0
        jne .known
        push ds                 ; the current one
        lds bx, [cs:crit]
        mov bl, [bx + 16h]
        pop ds
        xor bh, bh
        inc bx
.known: test byte [cs:flags + bx], F_DRIVE
.if:    jz .no
.take:  mov bl, ah
        xor bh, bh
        jmp far [cs:handler]    ; (BX pushed above)
.file:  pop bx
        push bx
        push ds
        push si
        lds si, [cs:crit]
        mov ds, [si + 10h]      ; the program's PSP: its handles
        cmp [32h], bx
        jb .none
        lds si, [34h]
        mov bl, [si + bx]
        xor bh, bh
        test byte [cs:flags + bx], F_FILE
        pop si
        pop ds
        jmp .if
.none:  pop si
        pop ds
        jmp short .no
.5e:    cmp al, 2               ; 0, 1: the machine's name, DOS's
        jb .no
        cmp al, 5
        jbe .take
        jmp short .no
.5f:    mov bl, al              ; (the list and connections: DOS asks for them
        xor bh, bh              ; itself, INT 2Fh AX=111Eh)
        test byte [cs:flags + bx], F_DOS5F
        jz .take
.no:    pop bx
.pass:  db 0EAh
..@old21h  dd 0

; ---- INT 2Fh ----
h2Fh:   cmp ax, 1606h
        je .winend
.known: test byte [cs:status], ATTACHED
        jz .pass
        cmp ah, 11h
        je .redir
        cmp ah, 16h
        je .win
        cmp ah, 5
        je .errors
        cmp ah, 0B8h
        je .net
        cmp ah, 2
        je .print
        cmp ah, 0BFh
        je .print2
.pass:  db 0EAh
..@old2Fh  dd 0

.there: mov al, 0FFh
        iret

; Windows ended: whoever handed over to it is told
.winend:
        cmp byte [cs:handed], 0
        je .known
        pushf
        push cs
        call .tellsaved
        jmp .known
.tellsaved:
        push bx
        mov bx, 0CEh
        jmp far [cs:saved]

; AH=02h: what a program asks of the network's printer (DX), once there is
; something of it; 1 has nothing to do. BX of AH=BFh, 2 and 3: from 1
.print: cmp al, 0
        je .there
        cmp al, 4
        ja .pass
        push bx
        jmp short .printer
.print2:
        cmp al, 2
        jb .pass
        cmp al, 3
        ja .pass
        push bx
        cmp bx, 1
        jb .notours
        cmp bx, 3
        ja .notours
        mov dx, bx
        dec dx
.printer:
        cmp dx, 3
        jae .notours
        mov bx, dx
        add bx, bx
        mov bx, [cs:areas + bx]
        cmp byte [cs:bx], 0FFh
        je .notours
        mov bx, 0CDh
        cmp ax, 201h
        je .printed
        jmp far [cs:handler]
.printed:
        pop bx
        iret
.notours:
        pop bx
        jmp .pass

; 1605h: the others first; 1606h, 1608h, 1609h: this first; 1680h: idle
.win:   push bx
        mov bl, al
        xor bh, bh
        test byte [cs:flags + bx], F_WIN
        pop bx
        jz .pass
        cmp al, 80h
        je .idle
        cmp al, 5
        je .winstart
.wintell:
        tell 0C7h
        jmp .pass
.winstart:
        pushf
        call far [cs:..@old2Fh]
        push bx
        mov bx, 0C7h
        jmp far [cs:handler]

.idle:  cmp byte [cs:waiting], 0
        je .pass2
        jmp tellidle
.pass2: jmp .pass

; AH=B8h: the network's installation check, its version
.net:   cmp al, 0
        je .net0
        cmp al, 9
        jne .pass
        mov ax, 1401h
        iret
.net0:  mov ax, 0B801h
        mov bx, 8
        iret

; AH=05h: texts of critical errors: with carry, somebody else's
.errors:
        cmp al, 0
        je .there
        push ax
        tell 0D2h
        jc .others
        add sp, 2
        jmp giveback
.others:
        pop ax
        push bp
        mov bp, sp
        or byte [bp + 6], 1     ; (carry on the way back)
        pop bp
        jmp .pass

; AH=11h: DOS's redirector calls
.redir: push bx
        mov bl, al
        xor bh, bh
        test byte [cs:flags + bx], F_REDIR
        jz .notours
        cmp al, 80h
        jae .control
        cmp al, 2Fh
        ja .notours
        mov bl, [cs:redirkind + bx]
        add bx, bx
        jmp [cs:.rkinds + bx]
.rkinds dw .notours, .rcheck, .name, .openfile, .next, .closeall, .function
        dw .lptname, .printmode, .seek
.rcheck:
        pop bx
        jmp .there

; a name: the one DOS works on begins with a drive of the redirector's, or it
; has none (DOS's THISCDS is FFFF)
.name:  push ds
        mov ds, [cs:crit + 2]
        mov bx, [cs:thissft]
        cmp word [bx + 4], -1
        je .named
        mov bx, [bx + 14h]
        cmp byte [bx + 1], ':'
        jne .notnamed
        mov bl, [bx]
        or bl, 20h
        sub bl, 'a' - 1
        jbe .notnamed
        cmp bl, 26
        ja .notnamed
        xor bh, bh
        test byte [cs:flags + bx], F_DRIVE
        jnz .named
.notnamed:
        pop ds
        jmp .notours
.named: pop ds
.tonum: mov bl, al
        xor bh, bh
        add bx, 76h
        push bp                 ; AX: the word DOS pushed before its INT, an
        mov bp, sp              ; argument of some of these
        mov ax, [bp + 10]
        pop bp
        jmp far [cs:handler]    ; (BX pushed above)

; the next of a search: the drive is in the transfer area
.next:  push ds
        lds bx, [cs:crit]
        lds bx, [bx + 0Ch]
        mov bl, [bx]
        pop ds
        cmp bl, 0FFh
        je .tonum
        mov bh, bl
        and bh, 0E0h
        cmp bh, 80h
        jne .notours
        and bx, 1Fh
        test byte [cs:flags + bx], F_DRIVE
        jnz .tonum
        jmp .notours

; an open file, ES:DI: the redirector's? ZF: no
.ours:  cmp word [es:di + 7], 1
        jne .foreign
        cmp word [es:di + 9], 1
        jne .foreign
        mov bx, [es:di + 1Dh]
        cmp bl, 0FFh
        je .own
        cmp bh, 0
        jne .foreign
        test byte [cs:flags + bx], F_FILE
        ret
.foreign:
        cmp al, al
        ret
.own:   or bl, bl
        ret
; closing, reading, writing: DX:AX the position, there and back; the number
; of the file in BX's place on the stack
.openfile:
        call .ours
        jz .notours
        pop bx
        mov bl, al
        xor bh, bh
        add bx, 76h
        mov ax, [es:di + 15h]
        mov dx, [es:di + 17h]
        pushf
        push cs
        call .filego
        mov [es:di + 15h], ax
        mov [es:di + 17h], dx
        jmp giveback
.filego:
        push word [es:di + 1Dh]
        jmp far [cs:handler]
.seek:  call .ours
        jz .notours
        pop bx
        push word [es:di + 1Dh]
        mov bx, 97h
        jmp far [cs:handler]

; 80h to 8Fh, the redirector's own functions (logging on and the like)
.control:
        cmp al, 8Fh
        ja .notours
        and bx, 0Fh
        cmp byte [cs:iscontrol + bx], 0
        je .notours
        add bx, 0A6h
        jmp far [cs:handler]

; 1Dh, close all of a process: the handler, then the others
.closeall:
        pop bx
        tell 93h
        jmp .pass

; 25h, DOS's 5D07h to 5D09h (on the stack), the printers' redirection mode
.printmode:
        pop bx
        push bp
        mov bp, sp
        cmp byte [bp + 8], 8
        pop bp
        ja .passon
        je .setmode
        mov dl, [cs:pmode]
        xor dh, dh
        clc
        jmp giveback
.setmode:
        mov [cs:pmode], dl
.passon:
        jmp .pass

; 23h, a name (DS:SI) made whole (ES:DI): one that is a printer of the
; redirector's becomes its digit. PRN is LPT1; a directory before it and an
; extension after it do not count
.lptname:
        pop bx
        push ax
        push bx
        push si
        push bp
        mov bp, si
        cmp byte [si], 0
        je .lno
        cmp byte [si + 1], ':'
        jne .lend
        inc bp                  ; where the name itself starts
        inc bp
.lend:  lodsb
        cmp al, 0
        jne .lend
        dec si
        mov bx, si              ; the end; an extension of three at most
        push cx
        mov cx, 4
.ldot:  cmp bx, bp
        jbe .lwhole
        dec bx
        cmp byte [bx], '.'
        je .lcut
        loop .ldot
.lwhole:
        mov bx, si
.lcut:  pop cx
        sub bx, 3               ; BX: the last three characters
        jc .lno
        cmp bx, bp
        jb .lno
        mov ax, [bx]
        and ax, 0DFDFh
        cmp ax, 'PR'
        jne .llpt
        mov al, [bx + 2]
        and al, 0DFh
        cmp al, 'N'
        jne .lno
        mov al, '1'
        jmp short .ldigit
.llpt:  cmp ax, 'PT'
        jne .lno
        cmp bx, bp
        je .lno
        dec bx
        mov al, [bx]
        and al, 0DFh
        cmp al, 'L'
        jne .lno
        mov al, [bx + 3]
        cmp al, '1'
        jb .lno
        cmp al, '3'
        ja .lno
.ldigit:
        cmp bx, bp              ; at the start, or after a directory
        je .lfound
        cmp byte [bx - 1], '\'
        je .lfound
        cmp byte [bx - 1], '/'
        jne .lno
.lfound:
        mov bl, al
        xor bh, bh
        test byte [cs:flags + bx], F_LPT
        jz .lno
        mov [es:di], bx
        pop bp
        pop si
        pop bx
        pop ax
        clc
        jmp giveback
.lno:   pop bp
        pop si
        pop bx
        pop ax
        jmp .pass

; 1Eh, DOS's 5Fh functions: their AX lies above the frame, and the caller's
; own registers in DOS's stack get the answer
.function:
        pop bx
        push bp
        mov bp, sp
        mov ax, [bp + 8]
        pop bp
        mov [cs:dosbp], bp      ; DOS goes on with its own BP, DS and ES
        mov [cs:dosds], ds      ; (FreeDOS needs them); not on the stack, where
        mov [cs:doses], es      ; the handler finds DOS's frame above its own
        tell 94h
        mov bp, [cs:dosbp]
        mov ds, [cs:dosds]
        mov es, [cs:doses]
        jc giveback
        push ax
        push bx
        push cx
        push dx
        push si
        push ds
        push dx
        push cx
        push bx
        push ax
        mov ax, 1218h
        int 2Fh                 ; DS:SI = AX BX CX DX SI DI BP DS ES
        pop word [si]           ; (MS-DOS puts AX there itself, FreeDOS not)
        pop word [si + 2]
        pop word [si + 4]
        pop word [si + 6]
        pop ds
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        clc
; back to the caller with the carry flag as it is now
giveback:
        push bp
        mov bp, sp
        jc .set
        and byte [bp + 6], 0FEh
        jmp short .go
.set:   or byte [bp + 6], 1
.go:    pop bp
        iret

; DOS is idle (INT 2Ah AH=84h, INT 2Fh AX=1680h) and the redirector waits
; for that, once
tellidle:
        mov byte [cs:waiting], 0
        push bx
        mov bx, 0C9h
        jmp far [cs:handler]

; what each function of AH=11h goes by (h2Fh.rkinds): 0 not looked at, 1 the
; check, 2 a name, 3 an open file, 4 a search, 5 to 9 its own
redirkind:
        db 1, 2, 2, 2, 2, 2, 3, 0,  3, 3, 0, 0, 0, 2, 2, 2
        db 2, 2, 2, 2, 2, 2, 2, 2,  2, 2, 4, 2, 4, 5, 6, 0
        db 0, 9, 0, 7, 0, 8, 0, 0,  0, 0, 0, 0, 0, 0, 2, 0
; of 80h to 8Fh, those that are
iscontrol db 1, 1, 1, 0, 1, 0, 1, 0,  0, 0, 0, 1, 1, 1, 1, 1

; ---- INT 2Ah: the network's old interface ----
h2Ah:   test byte [cs:status], ATTACHED
        jz .pass
        push bx
        mov bl, ah
        xor bh, bh
        test byte [cs:flags + bx], F_2A
        pop bx
        jz .pass
        cmp ah, 0
        je .check
        cmp ah, 84h
        je .idle
.netbios:                       ; a NetBIOS request, its answer in AL
        int 5Ch
        mov ah, 0FEh
        iret
.check: inc ah
        iret
.idle:  cmp byte [cs:waiting], 0        ; (not from within the redirector)
        je .pass
        cmp byte [cs:busy], 0
        jne .pass
        jmp tellidle
.pass:  db 0EAh
..@old2Ah  dd 0

; ---- INT 17h: a printer of the redirector's: characters gathered, 14 at a
; time to the handler; the first by itself, in AL, as the area is FFh, 1 then --
S_READY equ 90h                 ; the state answered: not busy, selected
S_BUSY  equ 10h
h17h:   test byte [cs:status], ATTACHED
        jz .pass
        cmp ah, 2
        ja .pass
        cmp dx, 3
        jae .pass
        push bx
        mov bx, dx
        test byte [cs:flags + '1' + bx], F_LPT
        jz .no
        add bx, bx
        mov bx, [cs:areas + bx]
        cmp byte [cs:bx + 1], 0
        jne .room
        cmp byte [cs:busy], 0
        jne .full
        push ax
        tell 0CCh               ; (BX, the area, on the stack)
        pop ax
        cmp byte [cs:bx + 1], 0
        je .full
.room:  cmp ah, 0
        je .char
        mov ah, S_READY
        pop bx
        iret
.char:  push si
        inc word [cs:printed]
        mov ah, [cs:bx]
        cmp ah, 0FFh
        je .begin
        push ax
        mov al, ah
        xor ah, ah
        mov si, ax
        pop ax
        mov [cs:bx + si + 2], al
.begin: inc byte [cs:bx]
        dec byte [cs:bx + 1]
        pop si
        mov ah, S_BUSY
        jnz .out
        cmp byte [cs:busy], 0
        jne .out
        mov bx, 0CCh
        jmp far [cs:handler]
.full:  mov ah, S_BUSY
.out:   pop bx
        iret
.no:    pop bx
.pass:  db 0EAh
..@old17h  dd 0

; ---- INT 08h: the clock and the deadlines ----
h08h:   test byte [cs:status], ATTACHED
        jz .pass
        test byte [cs:control], 1
        jz .tick
.pass:  db 0EAh
..@old08h  dd 0
.tick:  pushf
        call far [cs:..@old08h]
        push ax
        push ds
        push cs
        pop ds
        add word [millis], 55
        adc word [millis + 2], 0
        mov ax, [seconds]
        or ax, [seconds + 2]
        jz .set
        add word [part], 55
        cmp word [part], 1000
        jb .clock
        sub word [part], 1000
        add word [seconds], 1
        adc word [seconds + 2], 0
        jmp .clock
.set:   call settime
.clock: mov ax, [millis + 2]
        cmp ax, [due0 + 2]
        jb .one
        ja .call0
        mov ax, [millis]
        cmp ax, [due0]
        jb .one
.call0: cmp byte [busy], 2
        jae .one
        tell 0CAh
.one:   mov ax, [cs:millis + 2]
        cmp ax, [cs:due1 + 2]
        jb .done
        ja .call1
        mov ax, [cs:millis]
        cmp ax, [cs:due1]
        jb .done
.call1: cmp byte [cs:busy], 0           ; (kept until then)
        jne .done
        add word [cs:due1 + 2], 7000h   ; once
        tell 0CBh
.done:  pop ds
        pop ax
        iret

; ---- the helper at 48h: a critical error, for the handler ----
; Entered by a jump with AX, DI, BP:SI as INT 24h wants them (AH what may be
; offered, DI the error), CX the number the handler was called with, DX the
; error for the caller; on the stack the caller's AX BX CX DX SI DI BP DS ES,
; then an IRET frame. Try again: to the handler, as the first time; give up:
; back to the caller with AX = DX; end the program: noted, and ended.
criterr:
        push ax                 ; (DOS's own stack?)
        mov ax, ss
        cmp ax, [cs:crit + 2]
        pop ax
        jne .program
        mov bx, [cs:saveat]
        mov [ss:bx + 0Fh], ah
        push cx
        push dx
        push ds
        push es
        push ss
        pop ds
        push ax                 ; (DOS takes INT 24h's AX from here)
        mov ax, 1206h
        int 2Fh
        pop bx
        pop es
        pop ds
        pop dx
        pop cx
        jmp short .answer
.program:                       ; (nothing between the caller's registers and
        lds bx, [cs:crit]       ; INT 24h's frame: its handler may look at them)
        inc byte [bx]
        int 24h
        lds bx, [cs:crit]
        dec byte [bx]
        cmp al, 1
        je .again
        cmp al, 2
        je .end
        mov word [bx + 4], 53h  ; the extended error: fail on INT 24h (on its
        jmp short .fail         ; own stack DOS sets it)
.answer:
        cmp al, 1
        je .again
        cmp al, 2
        je .end
.fail:  pop ax
        pop bx
        pop cx
        mov ax, dx
        pop dx
        pop si
        pop di
        pop bp
        pop ds
        pop es
        iret
.again: mov bp, sp
        mov bx, cx
        mov es, [bp + 16]
        mov ax, [bp + 2]        ; BX, where the handler looks for it
        mov [bp + 16], ax
        pop ax
        pop cx
        pop cx
        pop dx
        pop si
        pop di
        pop bp
        pop ds
        jmp far [cs:handler]
.end:   mov dh, 2
        mov [cs:ended], dx
        mov ah, 62h
        int 21h
        mov ds, bx
        mov ax, [16h]
        mov [cs:ended + 2], ax
        mov al, dl
        mov ah, 4Ch
        int 21h

; the seconds since 1980 from DOS, when it can be asked. DS = CS
settime:
        push bx
        push cx
        push dx
        push si
        push es
        les bx, [crit]
        cmp word [es:bx], 0     ; the critical error flag, InDOS
        jne .out
        mov ah, 2Ah
        int 21h                 ; CX year, DH month, DL day
        sub cx, 1980
        push cx
        mov ax, 365
        push dx
        mul cx
        pop dx                  ; (to 2099 a word holds the days)
        add cx, 3
        shr cx, 1
        shr cx, 1
        add ax, cx              ; leap years before this one
        mov bl, dh
        xor bh, bh
        add bx, bx
        add ax, [before - 2 + bx]
        xor dh, dh
        dec dx
        add ax, dx
        pop cx
        test cl, 3
        jnz .days
        cmp bl, 3 * 2
        jb .days
        inc ax
.days:  mov si, ax
        mov ah, 2Ch
        int 21h                 ; CH hour, CL minute, DH second
        mov al, ch
        mov ah, 60
        mul ah
        xor ch, ch
        add ax, cx              ; minutes of the day
        push dx
        mov cx, 60
        mul cx
        pop cx
        mov cl, ch
        xor ch, ch
        add ax, cx
        adc dx, 0
        mov bx, ax
        mov cx, dx              ; CX:BX seconds of the day
        mov ax, si
        mov dx, 43200           ; days * 86400
        mul dx
        add ax, ax
        adc dx, dx
        add ax, bx
        adc dx, cx
        mov [seconds], ax
        mov [seconds + 2], dx
.out:   pop es
        pop si
        pop dx
        pop cx
        pop bx
        ret
before  dw 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334

none:   iret                    ; for a vector that was 0:0

; ---- loading: given back afterwards ----
resident:
init:   mov ah, 30h
        push bx
        int 21h
        pop bx
        xchg al, ah
        mov si, ax              ; the version, major high
        mov dl, 0
        push es
        push ds
        mov ax, 40h
        mov ds, ax
        test byte [17h], 8      ; Alt
        pop ds
        jz .line
        mov dl, 1
.line:  les di, [es:bx + 12h]
.scan:  mov al, [es:di]
        inc di
        cmp al, 13
        je .read
        cmp al, 10
        je .read
        cmp al, 0
        je .read
        cmp al, '/'
        jne .scan
        mov al, [es:di]
        and al, 0DFh
        cmp al, 'V'
        jne .i
        mov dl, 1
.i:     cmp al, 'I'
        jne .scan
        int3
        jmp .scan
.read:  pop es
        cmp dl, 0
        je .version
        mov dx, m_banner
        call say
.version:
        cmp si, 031Eh
        jae .able
        mov dx, m_dos
        call say
        mov word [es:bx + 0Eh], 0
        mov [es:bx + 10h], cs
        mov ax, 8105h
        jmp interrupt.done
.able:  cmp si, 0400h
        jae .four
        mov word [thissft], 536h
        mov word [thissft + 2], 2E8h
        mov word [thissft + 4], 506h
        mov word [mark], 0      ; (no such fields)
.four:  mov word [es:bx + 0Eh], resident
        mov [es:bx + 10h], cs
        push es
        push bx
        mov [handler + 2], cs
        mov [helper + 2], cs
        cmp word [mark], 0
        je .nomark
        mov [mark + 2], cs
.nomark:
        mov ah, 34h
        int 21h
        dec bx
        mov [crit], bx
        mov [crit + 2], es
        mov ah, 52h
        int 21h
        mov [lol], bx
        mov [lol + 2], es
        add bx, 22h
        mov [nuldev], bx
        mov [nuldev + 2], es
        push cs
        pop es
        mov di, slots
        mov cx, nsecond
.slot:  mov word [di], nothing
        mov [di + 2], cs
        add di, 4
        loop .slot
        xor ax, ax
        mov es, ax
        mov ax, [es:17h * 4]
        mov [old17at0], ax
        mov ax, [es:17h * 4 + 2]
        mov [old17at0 + 2], ax
        ; no vector used here may be 0:0
        mov si, first
        mov cx, nfirst + nalways + nsecond
.zero:  mov di, [si + 6]
        add di, di
        add di, di
        mov ax, [es:di]
        or ax, [es:di + 2]
        jnz .set
        mov word [es:di], none
        mov [es:di + 2], cs
.set:   ; (what function 10 gives before function 9)
        mov bx, [si + 2]
        mov ax, [es:di]
        mov [bx], ax
        mov ax, [es:di + 2]
        mov [bx + 2], ax
        add si, 8
        loop .zero
        cli
        mov bx, always
        mov cx, nalways
        call hook
        sti
        ; a kernel debugger (WDEB386) is told where this module is
        mov ax, [es:68h * 4]
        or ax, [es:68h * 4 + 2]
        jz .nodebug
        mov ax, 4300h
        int 68h                 ; one there?
        cmp ax, 0F386h
        jne .nodebug
        push cs
        pop es
        mov ax, 5010h           ; a real-mode segment: BX its number in the
        xor bx, bx              ; module, CX where it is, ES:DI the name
        mov cx, cs
        xor dx, dx
        mov di, m_debug
        int 68h
.nodebug:
        pop bx
        pop es
        mov ax, 100h
        jmp interrupt.done

say:    push ax
        push cs
        pop ds
        mov ah, 9
        int 21h
        pop ax
        ret

m_debug db 'workgrp', 0
m_banner db 'w16 IFS helper (IFSHLP.SYS)', 13, 10, '$'
m_dos   db 'IFSHLP: MS-DOS 3.30 or later is needed', 13, 10, '$'
