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
;     BX = AH of INT 21h (5Eh, 5Fh)        76h + AL of INT 2Fh AH=11h (its
;          functions 80h to 8Fh: 26h + AL)
;          C7h Windows starts or ends      CAh, CBh a deadline came
;          CEh Windows ended (function 5)  D2h INT 2Fh AH=05h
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
        dw 33Ch, 56Bh           ; the process, the attribute asked for
        dw 9
lol     dw 0, 0                 ; 30h: the List of Lists
drive   db 0                    ; 34h: the current drive at function 1
control db 0                    ; 35h: bit 0: leave the timer alone
        db 8
        db 0
seconds dd 0                    ; 38h: since 1980
millis  dd 0                    ; 3Ch: 55 a tick
due0    dw -1, NEVER            ; 40h: in millis: called at each tick from then
due1    dw -1, NEVER            ; 44h: called once
helper  dw nothing, 0           ; 48h: an address in this driver
        dw work0, work1, work2  ; 4Ch
; 52h: of each function of INT 2Fh AH=11h, by AL, what the redirector does
; with it (its own flags: 80h = it has it)
        db 0A0h, 0A0h, 82h, 82h, 0A2h, 0C0h, 0C2h, 82h, 0C2h, 0C0h
        times 26h db 80h
        times 47h db 0
        db 82h
        times 8 db 0
        db 0C2h, 80h, 80h, 80h, 0A0h
        times 0Bh db 80h
        times 156h - ($ - $$) db 0
; three work areas of the redirector's
work0   db 0FFh, 1
        times 14 db 0
work1   db 0FFh, 1
        times 14 db 0
work2   db 0FFh, 1
        times 14 db 0
        times 1D7h - ($ - $$) db 0
        dw -1, -1
        db 0, 10h, 0, 0, 0, 0
        db 'LPT?    '           ; 1E1h
        times 1ECh - ($ - $$) db 0
; the address the redirector marks its drives and open files with, in
; MS-DOS 4's structures (CDS+52h, SFT+37h)
mark    dw markblk, 0           ; 1ECh

reqptr  dw 0, 0
part    dw 0                    ; of a second, in ms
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
        mov byte [control + 2], 0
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

; ---- INT 21h: the network functions DOS has none of its own for ----
h21h:   test byte [cs:status], ATTACHED
        jz .pass
        cmp ah, 5Eh
        je .5e
        cmp ah, 5Fh
        jne .pass
        cmp al, 2               ; the list and connections: DOS asks for
        jb .take                ; them itself, INT 2Fh AX=111Eh
        cmp al, 5
        je .take
        cmp al, 8
        jbe .pass
.take:  push bx
        mov bl, ah
        xor bh, bh
        jmp far [cs:handler]
.5e:    cmp al, 2               ; 0, 1: the machine's name, DOS's
        jae .take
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
        cmp ax, 200h
        je .there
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

; 1605h: the others first; 1606h, 1608h, 1609h: this first
.win:   cmp al, 5
        je .winstart
        cmp al, 6
        je .wintell
        cmp al, 8
        je .wintell
        cmp al, 9
        jne .pass
.wintell:
        tell 0C7h
        jmp .pass
.winstart:
        pushf
        call far [cs:..@old2Fh]
        push bx
        mov bx, 0C7h
        jmp far [cs:handler]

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
.redir: cmp al, 0
        je .there
        cmp al, 1Dh
        je .closeall
        cmp al, 1Eh
        je .function
        cmp al, 25h
        je .printmode
        cmp al, 80h
        jae .control
        cmp al, 2Eh
        ja .pass
        ; the rest: only names without a drive (DOS's THISCDS is FFFF)
        push bx
        mov bl, al
        xor bh, bh
        cmp byte [cs:isname + bx], 0
        je .notours
        push ds
        mov ds, [cs:crit + 2]
        mov bx, [cs:thissft]
        cmp word [bx + 4], -1
        pop ds
        jne .notours
        mov bl, al
        xor bh, bh
        add bx, 76h
        push bp                 ; (AX: the word DOS pushed before its INT,
        mov bp, sp              ; an argument of some of these)
        mov ax, [bp + 10]
        pop bp
        jmp far [cs:handler]    ; (BX pushed above)
.notours:
        pop bx
        jmp .pass

; 80h to 8Fh, the redirector's own functions (logging on and the like)
.control:
        cmp al, 8Fh
        ja .pass
        push bx
        mov bl, al
        and bx, 0Fh
        cmp byte [cs:iscontrol + bx], 0
        je .notours
        add bx, 0A6h
        jmp far [cs:handler]

; 1Dh, close all of a process: the handler, then the others
.closeall:
        tell 93h
        jmp .pass

; 25h, DOS's 5D07h to 5D09h, the printer's redirection mode: the first,
; asking for it, is well with nothing changed
.printmode:
        push bp
        mov bp, sp
        cmp word [bp + 8], 5D07h
        pop bp
        jne .passon
        clc
        jmp giveback
.passon:
        jmp .pass

; 1Eh, DOS's 5Fh functions: their AX lies above the frame, and the caller's
; own registers in DOS's stack get the answer
.function:
        push bp
        mov bp, sp
        mov ax, [bp + 8]
        pop bp
        tell 94h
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
        mov ax, 1218h
        int 2Fh                 ; DS:SI = AX BX CX DX SI DI BP DS ES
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

; the functions of AH=11h that name a file or directory
isname  db 0, 1, 1, 1, 1, 1, 0, 0,  0, 0, 0, 0, 0, 1, 1, 1
        db 1, 1, 1, 1, 1, 1, 1, 1,  1, 1, 0, 1, 0, 0, 0, 0
        db 0, 0, 0, 0, 0, 0, 0, 0,  0, 0, 0, 0, 0, 0, 1
; of 80h to 8Fh, those that are
iscontrol db 1, 1, 1, 0, 1, 0, 1, 0,  0, 0, 0, 1, 1, 1, 1, 1

; ---- INT 2Ah: the network's old interface ----
h2Ah:   test byte [cs:status], ATTACHED
        jz .pass
        cmp ah, 0
        je .check
        cmp ah, 1
        je .netbios
        cmp ah, 4
        jne .pass
.netbios:                       ; a NetBIOS request, its answer in AL
        int 5Ch
        mov ah, 0FEh
        iret
.check: inc ah
        iret
.pass:  db 0EAh
..@old2Ah  dd 0

; ---- INT 17h: the chain only ----
h17h:   db 0EAh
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
.call0: tell 0CAh
.one:   mov ax, [cs:millis + 2]
        cmp ax, [cs:due1 + 2]
        jb .done
        ja .call1
        mov ax, [cs:millis]
        cmp ax, [cs:due1]
        jb .done
.call1: add word [cs:due1 + 2], 7000h   ; once
        tell 0CBh
.done:  pop ds
        pop ax
        iret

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

m_banner db 'w16 IFS helper (IFSHLP.SYS)', 13, 10, '$'
m_dos   db 'IFSHLP: MS-DOS 3.30 or later is needed', 13, 10, '$'
