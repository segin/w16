; ndishlp.asm - NDISHLP.SYS, the device NDISHLP$ (ARCHITECTURE.md 15.32): one protocol of NDIS 2.0.1
; that binds to the cards before anybody needs them, and lends itself to who
; comes later: DOS's NetBEUI in Microsoft's NET.EXE, or Windows for Workgroups' NDIS2SUP.386.
; Until then it refuses every frame.
;
;   DEVICE=[path]NDISHLP.SYS [/V]      or transport=ndishlp.sys for NET START
;
; Written from a description. Everything is in one segment: the others get offsets in it.
; Build: nasm -f bin -o NDISHLP.SYS ndishlp.asm
        cpu 8086
        bits 16
        org 0

CARDS   equ 8

hdr:    dd -1
attr    dw 0C000h               ; a character device with IOCTL
        dw strategy, interrupt
        db 'NDISHLP$'
asked   dd 0

; ---- the far entry: C's calls, the function's number first ----
entry:  push bp
        mov bp, sp
        mov ax, [bp+6]
        cmp ax, 6
        je .six
        cmp ax, 7
        je .seven
        cmp ax, 8
        je .eight
        cmp ax, 9
        je .nine
        mov ax, 1                       ; there is none
        xor dx, dx
.end:   pop bp
        clc
        retf
.six:   mov ax, block                   ; the settings and the cards, the upcalls, who stops the transport
        mov dx, upcalls
        mov bx, stopper
        jmp short .end
.seven: mov ax, [bp+12]                 ; an address nobody reads; but it is taken from now on
        mov bx, [bp+10]
        pushf
        cli
        mov [cs:block+30h], bx
        mov [cs:block+32h], ax
        mov byte [cs:block+2Fh], 1
        popf
        jmp short .end
.eight: mov bx, cb08
        cmp word [bp+8], 08h
        je .hook
        mov bx, cb1c
        cmp word [bp+8], 1Ch
        je .hook
        mov bx, cb5c
        cmp word [bp+8], 5Ch
        je .hook
        mov al, 0
        jmp short .end
.hook:  mov dx, [bp+10]
        mov ax, [bp+12]
        pushf
        cli
        mov [cs:bx], dx
        mov [cs:bx+2], ax
        mov byte [cs:block+2Fh], 1
        popf
        jmp short .end
.nine:  mov ax, [bp+8]
        push si
        push di
        push ds
        push cs
        pop ds
        push word [hooked]
        or ax, ax
        jz .off
        cmp word [hooked], 0
        jne .same
        mov [hooked], ax
        mov si, vec08
        call on
        mov si, vec1c
        call on
        mov si, vec5c
        call on
        jmp short .same
.off:   cmp word [hooked], 0
        je .same
        mov word [hooked], 0
        mov byte [block+2Fh], 0
        mov si, vec08
        call off
        mov si, vec1c
        call off
        mov si, vec5c
        call off
.same:  pop ax
        pop ds
        pop di
        pop si
        jmp entry.end

; an interrupt of ours: its number, our handler, the one before, its first five bytes, is it in the chain?
        struc vec
.number resb 1
.in     resb 1
.ours   resw 1
.before resd 1
.kept   resb 5
        endstruc
; SI: a vec. The handler goes into the chain, or, if somebody came after it, its beginning comes back
on:     cmp byte [si+vec.in], 0
        jne .there
        mov ah, 35h
        mov al, [si+vec.number]
        int 21h
        mov [si+vec.before], bx
        mov [si+vec.before+2], es
        mov ah, 25h
        mov dx, [si+vec.ours]
        mov byte [si+vec.in], 1
        int 21h
        ret
.there: push si
        push cs
        pop es
        mov di, [si+vec.ours]
        add si, vec.kept
        mov cx, 5
        cld
        pushf
        cli
        rep movsb
        popf
        pop si
        ret
off:    mov ah, 35h
        mov al, [si+vec.number]
        int 21h
        mov ax, es
        mov cx, cs
        cmp ax, cx
        jne .later
        cmp bx, [si+vec.ours]
        jne .later
        push ds
        mov ah, 25h
        mov al, [si+vec.number]
        lds dx, [si+vec.before]
        int 21h
        pop ds
        mov byte [si+vec.in], 0
        ret
.later: push cs                         ; it stays, and jumps on at once
        pop es
        push si
        push si
        mov di, si
        add di, vec.kept
        mov si, [si+vec.ours]
        mov cx, 5
        cld
        rep movsb
        pop si
        mov di, [si+vec.ours]
        pushf
        cli
        mov al, 0EAh
        stosb
        mov ax, [si+vec.before]
        stosw
        mov ax, [si+vec.before+2]
        stosw
        popf
        pop si
        ret

int08:  pushf
        call far [cs:vec08+vec.before]
        call far [cs:cb08]
        iret
int1c:  call far [cs:cb1c]
        jmp far [cs:vec1c+vec.before]
int5c:  call far [cs:cb5c]
        jmp far [cs:vec5c+vec.before]
nobody: retf
justiret: iret

; ---- the card's calls: straight to whoever has taken our place ----
c_request:  jmp far [cs:upcalls]
c_transmit: jmp far [cs:upcalls+4]
c_look:     jmp far [cs:upcalls+8]
c_done:     jmp far [cs:upcalls+12]
c_chain:    jmp far [cs:upcalls+16]
c_status:   jmp far [cs:upcalls+20]
; and when nobody has
d_request:  and word [cs:state], ~4
            xor ax, ax
            retf 12
d_transmit: xor ax, ax
            retf 10
d_look:     mov ax, 5                   ; (not for us: for another, perhaps)
            retf 16
d_done:     xor ax, ax
            retf 4
d_status:   push bp                     ; our segment, what it is, two, one, the card
            mov bp, sp
            mov ax, [bp+8]
            cmp al, 3                   ; a reset begins, has ended
            jne .no3
            or word [cs:state], 1
.no3:       cmp al, 5
            jne .no5
            or word [cs:state], 2
.no5:       pop bp
            xor ax, ax
            retf 12

; ---- the system's requests (Pascal): our segment, what, a word, two far addresses ----
system: push bp
        mov bp, sp
        cmp word [bp+8], 1
        je .bind
        mov ax, 8
        jmp .ret
.bind:  push ds
        push es
        push si
        push di
        push cs
        pop ds
        les bx, [bp+12]                 ; the card's table
        mov ax, es
        or ax, bx
        jnz .card
        jmp .done                       ; (none: only told that this is all)
.card:  push cs                         ; its Bind: our table, where its is to go, 0, 2, its segment
        mov ax, comtab
        push ax
        push cs
        mov ax, target
        push ax
        xor ax, ax
        push ax
        mov al, 2
        push ax
        push word [es:bx+22h]
        call far [es:bx+24h]
        cld
        push cs
        pop ds
        or ax, ax
        jz .bound
        jmp .out
.bound: mov al, [ncards]                ; its functions are kept, as many as there is room for
        cmp al, [block+2Eh]
        jae .done
        inc byte [ncards]
        mov ah, 28
        mul ah
        add ax, block + 34h
        mov di, ax
        mov cx, 14
        push di
        push cs
        pop es
        lds bx, [target]
        lds si, [bx+30h]
        rep movsw
        push cs
        pop ds
        pop di
        mov ax, [bp+10]
        mov [block+21h], ax             ; (0 until the last one: as Microsoft's)
        ; it is put to work
        les bx, [target]
        les si, [es:bx+2Ch]             ; its state
        mov ax, [es:si+6]
        les bx, [target]
        les si, [es:bx+28h]             ; what it can do
        mov dx, [es:si+64]
        mov si, ax
        test dh, 4
        jz .open
        and al, 7
        cmp al, 7
        je .open
        and word [state], ~3
        mov ax, 6                       ; reset it
        xor cx, cx
        call ask
        jnz .done
        mov cl, 3
        call wait_for
.open:  test dh, 8
        jz .filter
        test si, 10h
        jnz .filter
        mov ax, 4
        xor cx, cx
        call ask
        jnz .done
.filter: mov ax, 7                      ; what is for us and what is for all
        mov cx, 3
        call ask
.done:  xor ax, ax
.out:   pop di
        pop si
        pop es
        pop ds
.ret:   pop bp
        retf 14

; a request to the card whose functions are at DI: AX what, CX a word. ZF: it is done
ask:    push dx
        push cx
        or word [state], 4
        push ax
        les bx, [target]
        mov dx, [es:bx+22h]
        pop bx
        push word [block+1Fh]
        mov ax, 1
        push ax
        push cx
        xor ax, ax
        push ax
        push ax
        push bx
        push dx
        call far [di+4]
        cld
        push cs
        pop ds
        cmp ax, 2                       ; it will be
        jne .now
        call wait_gone
        xor ax, ax
.now:   pop cx
        pop dx
        or ax, ax
        ret
; CL: until these bits of the state are there; wait_gone: until bit 2 is not; five seconds at most
wait_gone: mov cx, 400h
wait_for:
        push es
        push ax
        push dx
        mov ax, 40h
        mov es, ax
        mov dx, [es:6Ch]
        sti
.on:    mov ax, [es:6Ch]
        sub ax, dx
        cmp ax, 91
        ja .end
        mov ax, [state]
        or cl, cl
        jz .gone
        and al, cl
        cmp al, cl
        jne .on
        jmp short .end
.gone:  test al, 4
        jnz .on
.end:   pop dx
        pop ax
        pop es
        ret

; ---- the device ----
strategy: mov [cs:asked], bx
        mov [cs:asked+2], es
        retf
interrupt:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        push ds
        push es
        push cs
        pop ds
        cld
        les bx, [asked]
        mov al, [es:bx+2]
        cmp al, 0
        je .init
        cmp al, 3
        je .ioctl
        cmp al, 4
        jne .no
.reply: cmp word [es:bx+18], 8
        jne .no
        les di, [es:bx+14]
        mov si, answer
        mov cx, 3
        rep movsw
        mov ax, cs
        stosw
        mov ax, 100h
        jmp short .end
.ioctl: cmp word [es:bx+18], 8
        jne .no
        les di, [es:bx+14]
        cmp word [es:di], 0E96Fh
        jne .no
        cmp word [es:di+2], 3733h
        jne .no
        les bx, [asked]
        jmp short .reply
.no:    mov ax, 8101h
.end:   les bx, [asked]
        mov [es:bx+3], ax
        pop es
        pop ds
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        retf
.init:  call init
        jmp short .end

; ---- what is known of us ----
answer  dw 3733h, 0EF6Fh, entry
state   equ stopper + 6
target  dd 0
ncards  db 0
        align 2, db 0
upcalls dw d_request
u1      dw 0, d_transmit
u2      dw 0, d_look
u3      dw 0, d_done
u4      dw 0, d_look
u5      dw 0, d_status
u6      dw 0
stopper dd 0                            ; who stops the DOS transport; are the interrupts ours; the state:
hooked  dw 0
        dw 0                            ; 1 a reset has begun, 2 has ended, 4 a request is on its way
cb08    dw nobody
c1      dw 0
cb1c    dw nobody
c2      dw 0
cb5c    dw nobody
c3      dw 0
vec08   db 08h, 0
        dw int08, 0, 0
        times 5 db 0
vec1c   db 1Ch, 0
        dw int1c, 0, 0
        times 5 db 0
vec5c   db 5Ch, 0
        dw int5c, 0, 0
        times 5 db 0

comtab  dw 64
        db 2, 0
        dw 0
        db 1, 0
        dd 2                            ; it binds at its lower side
name    db 'NETBEUI', 0, 0, 0, 0, 0, 0, 0, 0, 0
        db 5, 1, 1, 1
        dw -1                           ; 20h: its number
s1      dw 0
        dw system
s2      dw 0
        dd 0, 0, 0
        dw lower
s3      dw 0
        dd 0, 0
lower   dw comtab
s4      dw 0
        dd 6
        dw c_request
s5      dw 0, c_transmit
s6      dw 0, c_look
s7      dw 0, c_done
s8      dw 0, c_chain
s9      dw 0, c_status
s10     dw 0

; NetBEUI's settings, for who takes our place; the cards
        align 16, db 0
block   db 1, 12, 6, 0, 17              ; PIGGYBACKACKS NCBS SESSIONS NAMECACHE NAMES
        dd 50                           ; 05 PACKETS
        db 1, 2                         ; 09 LOOPPACKETS DATAGRAMPACKETS
        dd 30000, 500, 200, 1000, 500   ; 0B TI T1 T2 ADAPTRATE NETBIOSTIMEOUT
        dw -1, 0                        ; 1F our number; bound
        dw 2048                         ; 23 STACKSIZE
        db 2, 5, 1, 1, 1, 20, 5, 2, 1   ; 25 NETBIOSRETRIES DLCRETRIES WINDOWERRORS MAXIN MAXOUT PIPELINE MAXTRANSMITS MINTRANSMITS LANABASE
        db 0, 0                         ; 2E how many cards; taken
        dd 0
        times block + 34h - $ db 0
cards   times CARDS * 28 + 2 + CARDS * 16 db 0  ; then the list of their names (it moves up to the last card)

; ======== only for loading ========
; Q: a request to PROTMAN$
q       dw 0, 0, 0, 0, 0, 0, 0
list    dw 0
        times CARDS * 16 db 0
own_section dd 0                        ; the one with DRIVERNAME=NDISHLP$, and with NETBEUI$
beui_section dd 0
file    dw 0
verbose db 0
always  db 0
nbound  db 0
protman db 'PROTMAN$', 0
k_driver db 'DRIVERNAME', 0
k_bind  db 'BINDINGS', 0
k_always db 'ALWAYS_LOAD', 0
v_own   db 'NDISHLP$', 0
v_beui  db 'NETBEUI$', 0
%macro key 5                            ; name, where, bytes, least, most
        db %1, 0
        db %2, %3
        dd %4, %5
%endmacro
ALL     equ 0FFFFFFFFh
keys:   key 'PIGGYBACKACKS', 0, 1, 0, 1
        key 'NCBS', 1, 1, 1, 255
        key 'SESSIONS', 2, 1, 1, 254
        key 'NAMECACHE', 3, 1, 0, 255
        key 'NAMES', 4, 1, 1, 254
        key 'PACKETS', 5, 4, 1, ALL
        key 'LOOPPACKETS', 9, 1, 0, 255
        key 'DATAGRAMPACKETS', 10, 1, 2, 255
        key 'TI', 11, 4, 0, ALL
        key 'T1', 15, 4, 1, ALL
        key 'T2', 19, 4, 1, ALL
        key 'ADAPTRATE', 23, 4, 0, ALL
        key 'NETBIOSTIMEOUT', 27, 4, 0, ALL
        key 'STACKSIZE', 23h, 2, 512, 4096
        key 'NETBIOSRETRIES', 25h, 1, 1, 255
        key 'DLCRETRIES', 26h, 1, 1, 255
        key 'WINDOWERRORS', 27h, 1, 0, 255
        key 'MAXIN', 28h, 1, 1, 127
        key 'MAXOUT', 29h, 1, 1, 127
        key 'PIPELINE', 2Ah, 1, 1, 255
        key 'MAXTRANSMITS', 2Bh, 1, 1, 255
        key 'MINTRANSMITS', 2Ch, 1, 0, 255
        key 'LANABASE', 2Dh, 1, 0, 255
        db 0
m_hello db 'w16 helper for NDIS 2 protocols', 13, 10, '$'
m_pre   db 'NDISHLP: $'
m_dos   db 'it needs MS-DOS 3.30 or later.', 13, 10, '$'
m_open  db 'there is no Protocol Manager.', 13, 10, '$'
m_info  db 'the Protocol Manager does not give PROTOCOL.INI.', 13, 10, '$'
m_none  db 'PROTOCOL.INI has no section with DRIVERNAME=NDISHLP$.', 13, 10, '$'
m_bind  db 'its section in PROTOCOL.INI has no BINDINGS=, too many, or something that is no name.', 13, 10, '$'
m_reg   db 'the Protocol Manager does not take it.', 13, 10, '$'
m_key   db 'this setting of PROTOCOL.INI is wrong and is not used: $'
m_nl    db 13, 10, '$'

; returns the driver's status in AX; the end of what stays into the request
init:   mov ax, cs                      ; our addresses get their segment
        mov si, .segs
.seg:   lodsw
        or ax, ax
        jz .segd
        mov bx, ax
        mov [bx], cs
        jmp short .seg
.segs   dw u1, u2, u3, u4, u5, u6, c1, c2, c3, s1, s2, s3, s4, s5, s6, s7, s8, s9, s10, 0
.segd:  les bx, [asked]                 ; the options
        les di, [es:bx+18]
.opt:   mov al, [es:di]
        cmp al, 13
        je .opts
        cmp al, 10
        je .opts
        or al, al
        jz .opts
        inc di
        cmp al, '/'
        jne .opt
        mov al, [es:di]
        and al, 0DFh
        cmp al, 'V'
        jne .opt
        mov byte [verbose], 1
        jmp short .opt
.opts:  cmp byte [verbose], 0
        je .quiet
        mov dx, m_hello
        call print
.quiet: mov ah, 30h
        int 21h
        xchg al, ah
        mov dx, m_dos
        cmp ax, 031Eh
        jb .bad
        mov ax, 3D00h
        mov dx, protman
        int 21h
        mov dx, m_open
        jc .bad
        mov [file], ax
        mov ax, 1
        call pm
        mov dx, m_info
        jnz .close
        call sections
        mov dx, m_none
        mov ax, [own_section]
        or ax, [own_section+2]
        jz .close
        les di, [own_section]
        call bindings
        mov dx, m_bind
        jc .close
        ; NetBEUI's section gives the name and the settings; without one, or without cards in it, ours
        mov ax, [beui_section]
        or ax, [beui_section+2]
        jz .ours
        les di, [beui_section]
        call settings
        cmp byte [nbound], 0
        jne .named
        cmp byte [always], 0
        jne .stay
.ours:  les di, [own_section]
        mov [beui_section], di
        mov [beui_section+2], es
        call settings
.named: les di, [beui_section]
        push ds
        push es
        pop ds
        push cs
        pop es
        lea si, [di+8]
        mov di, name
        mov cx, 8
        rep movsw
        pop ds
        call place
        mov word [q+4], comtab
        mov [q+6], cs
        mov ax, block + 34h
        mov cl, [block+2Eh]
        mov ch, 28
        xchg ax, cx
        mul ah
        add ax, cx
        mov [q+8], ax
        mov [q+10], cs
        mov ax, 2
        call pm
        mov dx, m_reg
        jnz .close
        mov ax, [comtab+20h]
        mov [block+1Fh], ax
        ; an interrupt nobody has gets an IRET: they are chained to later
.stay:  xor ax, ax
        mov es, ax
        mov si, .empty
.vec:   lodsw
        or ax, ax
        jz .closed
        mov bx, ax
        mov ax, [es:bx]
        or ax, [es:bx+2]
        jnz .vec
        mov word [es:bx], justiret
        mov [es:bx+2], cs
        jmp short .vec
.empty  dw 08h * 4, 1Ch * 4, 5Ch * 4, 0
.closed: mov bx, [file]
        mov ah, 3Eh
        int 21h
        mov al, 44                      ; the cards' functions and names, and the list's length
        mul byte [block+2Eh]
        add ax, cards + 2 + 15
        and ax, 0FFF0h
        les bx, [asked]
        mov [es:bx+14], ax
        mov [es:bx+16], cs
        mov ax, 100h
        ret
.close: push dx
        mov bx, [file]
        mov ah, 3Eh
        int 21h
        pop dx
.bad:   push dx
        mov dx, m_pre
        call print
        pop dx
        call print
        and word [attr], 7FFFh          ; (no device: nobody finds it)
        les bx, [asked]
        mov word [es:bx+14], 0
        mov [es:bx+16], cs
        mov byte [es:bx+13], 0
        mov ax, 8100h
        ret

print:  push ax
        mov ah, 9
        int 21h
        pop ax
        ret

; AX: a request to PROTMAN$. ZF: it is done
pm:     mov [q], ax
        mov ax, 4402h
        mov bx, [file]
        mov cx, 14
        mov dx, q
        int 21h
        jc .no
        cmp word [q+2], 0
        ret
.no:    or al, 1
        ret

; ES:DI a name of up to 16 bytes, DS:SI ours: ZF: the same (capitals or not). Keeps DI
same:   push di
        push si
        push ax
.on:    lodsb
        mov ah, [es:di]
        inc di
        cmp ah, 'a'
        jb .up
        cmp ah, 'z'
        ja .up
        sub ah, 32
.up:    cmp al, ah
        jne .end
        or al, al
        jnz .on
.end:   pop ax
        pop si
        pop di
        ret

; the two sections, by their DRIVERNAME=
sections:
        les di, [q+4]
.one:   mov ax, es
        or ax, di
        jz .end
        push es
        push di
        add di, 24
.key:   mov si, k_driver
        add di, 8
        call same
        lea di, [di-8]
        jne .next
        cmp word [es:di+24], 1
        jb .next
        cmp word [es:di+26], 1
        jne .next
        push di
        add di, 30
        mov si, v_own
        call same
        jne .beui
        mov bx, own_section
        jmp short .found
.beui:  mov si, v_beui
        call same
        mov bx, beui_section
        jne .none
.found: pop di
        pop di
        pop es
        mov ax, [bx]
        or ax, [bx+2]
        jnz .skip                       ; (the first one counts)
        mov [bx], di
        mov [bx+2], es
        jmp short .skip
.none:  pop di
.next:  les di, [es:di]
        mov ax, es
        or ax, di
        jnz .key
        pop di
        pop es
.skip:  les di, [es:di]
        jmp short .one
.end:   ret

; ES:DI our section: its BINDINGS= into the list. Carry: there are none, or wrong ones
bindings:
        add di, 24
.key:   push di
        add di, 8
        mov si, k_bind
        call same
        pop di
        je .here
        les di, [es:di]
        mov ax, es
        or ax, di
        jnz .key
        stc
        ret
.here:  mov cx, [es:di+24]
        cmp cx, CARDS
        ja .bad
        jcxz .bad
        mov [list], cx
        add di, 26
        mov bx, list + 2
.one:   cmp word [es:di], 1
        jne .bad
        mov dx, [es:di+2]
        push cx
        push di
        push bx
        mov cx, 15
.byte:  mov al, [es:di+4]
        inc di
        or al, al
        jz .ended
        mov [bx], al
        inc bx
        loop .byte
.ended: pop bx
        pop di
        pop cx
        add bx, 16
        add di, dx
        add di, 4
        loop .one
        clc
        ret
.bad:   stc
        ret

; ES:DI a section: its settings
settings:
        add di, 24
.key:   push es
        push di
        add di, 8
        mov si, k_bind
        call same
        jne .not
        mov al, [list]                  ; (which cards, our own section says)
        mov [nbound], al
        mov [block+2Eh], al
        jmp .next
.not:   mov si, k_always
        call same
        jne .num
        mov byte [always], 1
        jmp .next
.num:   mov si, keys
.try:   cmp byte [si], 0
        jne .more
        jmp .next
.more:  call same
        je .it
.past:  lodsb
        or al, al
        jnz .past
        add si, 10
        jmp short .try
.it:    lodsb
        or al, al
        jnz .it
        cmp word [es:di+16], 1          ; one number, not too small, not too large
        jne .wrong
        cmp word [es:di+18], 0
        jne .wrong
        mov ax, [es:di+22]
        mov dx, [es:di+24]
        cmp dx, [si+4]
        jb .wrong
        ja .low
        cmp ax, [si+2]
        jb .wrong
.low:   cmp dx, [si+8]
        ja .wrong
        jb .good
        cmp ax, [si+6]
        ja .wrong
.good:  mov bl, [si]
        mov bh, 0
        add bx, block
        mov [bx], al
        cmp byte [si+1], 2
        jb .next1
        mov [bx+1], ah
        je .next1
        mov [bx+2], dx
.next1: jmp .next
.wrong: mov dx, m_pre
        call print
        mov dx, m_key
        call print
        push di
.say:   mov dl, [es:di]
        inc di
        or dl, dl
        jz .said
        mov ah, 2
        int 21h
        jmp short .say
.said:  pop di
        mov dx, m_nl
        call print
.next:  pop di
        pop es
        les di, [es:di]
        mov ax, es
        or ax, di
        jz .end
        jmp .key
.end:   ret

; the list behind the cards there will be
place:  mov al, 28
        mul byte [block+2Eh]
        add ax, block + 34h
        mov di, ax
        push cs
        pop es
        mov si, list
        mov cx, (2 + CARDS * 16) / 2
        rep movsw
        ret
