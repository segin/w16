; ramdrive.asm - RAMDRIVE.SYS: a disk in memory. A block device driver for
; CONFIG.SYS, one drive on one FAT12 volume, in conventional memory, in
; extended memory (an XMS driver) or in expanded memory (LIM EMS 3.2).
; ARCHITECTURE.md 12.31.
;
;   DEVICE=[path]RAMDRIVE.SYS [KB [sector size [root entries]]] [/E | /A]
;     KB 4 to 32767 (64); sector size 128, 256, 512 or 1024 (512);
;     root entries 2 to 1024 (64); /E extended, /A expanded memory
;
; What it answers and how it lays the volume out were checked against the
; reference driver from outside (tests/dos/rdprobe.c, tests/ramdrive.sh).
;
; Build: nasm -f bin -o RAMDRIVE.SYS ramdrive.asm

        cpu 8086
        bits 16
        org 0

DONE    equ 0100h
BUSY    equ 0200h
FAILED  equ 8100h

        dd -1
attrib  dw 0800h                ; open/close/removable media
        dw strategy, interrupt
        db 1, 0, 0, 0, 0, 0, 0, 0
maxcmd  db 15

; ---- the boot sector: its first bytes ----
boot:   jmp short bootend
        nop
        db 'RDV 1.20'
bpb:
bps     dw 512                  ; bytes in a sector
spc     db 1                    ; sectors in a cluster
        dw 1                    ; the boot sector
        db 1                    ; one FAT
entries dw 64                   ; in the root directory
total   dw 0                    ; sectors
        db 0F8h
fatsize dw 1                    ; sectors
        dw 1, 1, 0              ; a track, heads, hidden
        db 8
bootend: jmp short bootend
bootlen equ $ - boot
bpbptr  dw bpb, 0

reqptr  dw 0, 0
engine  dw conv                 ; the memory's: conv, xms or ems

commands:
        dw bad                  ; (INIT: patched to init while loading)
        dw c_media, c_bpb, bad, c_read, fine, fine, fine
        dw c_write, c_write, fine, fine, fine, fine, fine, c_removable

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
        push bp
        push ds
        push es
        push cs
        pop ds
        cld
        les bx, [reqptr]
        mov al, [es:bx + 2]
        cmp al, 0
        je .init
        cmp al, [maxcmd]
        ja .bad
        cbw
        mov si, ax
        add si, si
        call [commands + si]
        jmp short .end
.bad:   call bad
.end:   push cs
        pop ds
        les bx, [reqptr]
        mov [es:bx + 3], ax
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
.init:  jmp init

; The commands: ES:BX the request, DS = CS; AX = the status.
bad:    mov ax, FAILED + 3
        ret
fine:   mov ax, DONE
        ret
c_removable:                    ; no
        mov ax, DONE + BUSY
        ret
c_media:                        ; not changed
        mov byte [es:bx + 0Eh], 1
        jmp fine
c_bpb:  mov word [es:bx + 12h], bpb
        mov [es:bx + 14h], cs
        jmp fine
c_read: mov bp, 0
        jmp short transfer
c_write:
        mov bp, 1

; read (BP 0) or write (1) [req+12h] sectors from [req+14h] at [req+0Eh]
transfer:
        mov cx, [es:bx + 12h]
        mov ax, [es:bx + 14h]
        les di, [es:bx + 0Eh]
        call sectors
        jc .bad
        jmp fine
.bad:   les bx, [reqptr]
        mov word [es:bx + 12h], 0
        mov ah, FAILED >> 8
        ret

; CX sectors from AX, ES:DI the memory. CF and AL = an error's number
sectors:
        cmp ax, [total]
        jae .none
        mov dx, [total]
        sub dx, ax
        cmp cx, dx
        ja .none
        jcxz .okay
        mov si, ax
        mov ax, [bps]
        mul cx
        or dx, dx               ; 64 KB is the most
        jz .fits
        xor ax, ax
.fits:  shr ax, 1
        jnz .words
        mov ah, 80h
.words: mov cx, ax
        mov ax, si
        mul word [bps]
        jmp [engine]            ; CX words, from byte DX:AX of the disk
.okay:  clc
        ret
.none:  mov al, 8               ; sector not found
        stc
        ret

; ---- conventional memory: from segment base ----
base    dw 0
conv:   shr dx, 1               ; DX:AX is a multiple of 16, below 1 MB
        rcr ax, 1
        shr dx, 1
        rcr ax, 1
        shr dx, 1
        rcr ax, 1
        shr dx, 1
        rcr ax, 1
        add ax, [base]
        xor si, si
        or bp, bp
        jnz .write
        mov ds, ax
        rep movsw
        clc
        ret
.write: push es
        pop ds
        mov si, di
        mov es, ax
        xor di, di
        rep movsw
        clc
        ret
        align 16, db 0
convend:

; ---- extended memory ----
xmscall dw 0, 0
move:                           ; the XMS driver's
.len    dd 0
.srch   dw 0
.src    dw 0, 0
.dsth   dw 0
.dst    dw 0, 0
xhandle dw 0
xms:    mov bx, cx
        xor cx, cx
        add bx, bx
        adc cx, cx
        mov [move.len], bx
        mov [move.len + 2], cx
        mov bx, move.srch
        mov si, move.dsth
        or bp, bp
        jz .set
        xchg bx, si
.set:   mov cx, [xhandle]
        mov [bx], cx
        mov [bx + 2], ax
        mov [bx + 4], dx
        mov word [si], 0
        mov [si + 2], di
        mov [si + 4], es
        mov si, move
        mov ah, 0Bh
        call far [xmscall]
        cmp ax, 1
        je .done                ; (equal: no carry)
        mov al, 0Ch             ; general failure
        stc
.done:  ret
        align 16, db 0
xmsend:

; ---- expanded memory: 16 KB pages, through the frame's first ----
frame   dw 0
ehandle dw 0
ems:    push ax
        push dx
        mov dx, [cs:ehandle]
        mov ah, 47h             ; keep the frame's mapping
        int 67h
        pop dx
        pop bx
        or ah, ah
        jnz .bad
        ; BX = the offset in a page, DX = the page
        mov ax, bx
        and bx, 3FFFh
        add ax, ax
        adc dx, dx
        add ax, ax
        adc dx, dx
.page:  mov si, dx              ; SI = the page
        push bx
        mov bx, si
        mov dx, [cs:ehandle]
        mov ax, 4400h
        int 67h
        pop bx
        or ah, ah
        jnz .unmap
        mov ax, 4000h           ; the words left in it
        sub ax, bx
        shr ax, 1
        cmp ax, cx
        jbe .part
        mov ax, cx
.part:  sub cx, ax
        push cx
        push si
        mov cx, ax
        mov ax, [cs:frame]
        or bp, bp
        jnz .write
        mov ds, ax
        mov si, bx
        rep movsw
        jmp short .next
.write: push es
        push es
        pop ds
        mov es, ax
        mov si, di
        mov di, bx
        rep movsw
        mov di, si
        pop es
.next:  pop dx
        pop cx
        inc dx
        xor bx, bx
        jcxz .end
        jmp .page
.unmap: mov dx, [cs:ehandle]
        mov ah, 48h
        int 67h
.bad:   mov al, 0Ch
        stc
        ret
.end:   mov dx, [cs:ehandle]
        mov ah, 48h
        int 67h
        clc
        ret

; a warm start (INT 19h): the pages given back, as the memory manager stays
int19:  push ax
        push dx
        mov dx, [cs:ehandle]
        mov ah, 45h
        int 67h
        pop dx
        pop ax
        db 0EAh
old19   dd 0
        align 16, db 0
emsend:

; ---- loading: given back afterwards ----
kb      dw 64
mode    db 0                    ; 0, 'E' or 'A'
resend  dw convend              ; where the driver ends
diskpar dw 0                    ; paragraphs of the disk after that
rootsec dw 0
adjust  db 0
xfree   dw 0

init:   push cs
        pop ds
        mov word [bpbptr + 2], cs
        push es
        push bx
        mov ah, 30h
        int 21h
        pop bx
        pop es
        cmp al, 7
        jae .dos
        cmp al, 2
        jb .dos
        ja .three
        mov word [attrib], 0
        mov byte [maxcmd], 11
        mov byte [m_letter], '$'
        jmp short .banner
.three: mov al, [es:bx + 16h]
        add [m_drive], al
.banner:
        mov dx, m_banner
        call say
        cmp byte [m_letter], '$'
        jne .parse
        mov dx, m_end
        call say
.parse: les bx, [reqptr]
        call parse
        jc .invalid
        call layout
        cmp byte [adjust], 0
        je .memory
        mov dx, m_adjust
        call say
.memory:
        mov al, [mode]
        cmp al, 'E'
        je .extended
        cmp al, 'A'
        je .expanded
        call getconv
        jmp short .got
.extended:
        call getxms
        jmp short .got
.expanded:
        call getems
.got:   jc .fail                ; DX = the message
        call sizes
        ; the end of the driver
        les bx, [reqptr]
        mov ax, [resend]
        mov cl, 4
        shr ax, cl
        mov cx, cs
        add ax, cx
        add ax, [diskpar]
        mov byte [es:bx + 0Dh], 1
        mov word [es:bx + 0Eh], 0
        mov [es:bx + 10h], ax
        mov word [es:bx + 12h], bpbptr
        mov [es:bx + 14h], cs
        jmp format
.dos:   mov dx, m_dos
        jmp short .fail
.invalid:
        mov dx, m_invalid
.fail:  push cs
        pop ds
        call say
        les bx, [reqptr]
        mov byte [es:bx + 0Dh], 0
        mov word [es:bx + 0Eh], 0
        mov [es:bx + 10h], cs
        mov ax, DONE
        jmp interrupt.end

say:    mov ah, 9
        int 21h
        ret

; The command line: CF for one that is wrong.
parse:  les di, [es:bx + 12h]
.lead:  mov al, [es:di]
        inc di
        cmp al, ' '
        je .lead
        cmp al, 9
        je .lead
.name:  call isend
        je .fine                ; (to its end)
        cmp al, '/'
        je .slash
        cmp al, ' '
        je .next
        cmp al, 9
        je .next
        cmp al, ','
        je .next
        mov al, [es:di]
        inc di
        jmp .name
.fine:  clc
        ret
.next:  mov al, [es:di]
        inc di
        call isend
        je .fine
        cmp al, ' '
        je .next
        cmp al, 9
        je .next
        cmp al, ','
        je .next
        cmp al, '/'
        je .slash
        ; a number
        xor dx, dx
.digit: sub al, '0'
        cmp al, 9
        ja .wrong
        xor ah, ah
        mov cx, ax
        mov ax, dx
        mov dx, 10
        mul dx
        or dx, dx
        jnz .wrong
        add ax, cx
        jc .wrong
        mov dx, ax
        mov al, [es:di]
        inc di
        call issep
        jne .digit
        dec di                  ; (looked at again)
        mov bl, [numbers]
        inc byte [numbers]
        cmp bl, 1
        jb .size
        je .sector
        cmp bl, 2
        jne .wrong
        cmp dx, 2
        jb .wrong
        cmp dx, 1024
        ja .wrong
        mov [entries], dx
        jmp .next
.size:  cmp dx, 4
        jb .wrong
        cmp dx, 32767
        ja .wrong
        mov [kb], dx
        jmp .next
.sector:
        mov al, 6
        mov cx, 128
.which: cmp dx, cx
        je .known
        add cx, cx
        inc ax
        cmp al, 9
        jbe .which
.wrong: stc
        ret
.known: mov [bps], dx
        mov [bootend - 1], al
        jmp .next
.slash: cmp byte [mode], 0      ; one of them
        jne .wrong
        mov al, [es:di]
        inc di
        and al, 0DFh
        cmp al, 'E'
        je .switch
        cmp al, 'A'
        jne .wrong
.switch:
        mov [mode], al
        mov al, [es:di]
        call issep
        je .next
        jmp .wrong
numbers db 0

; ZF: AL ends the line; ends a word
isend:  cmp al, 13
        je .yes
        cmp al, 10
        je .yes
        cmp al, 0
.yes:   ret
issep:  call isend
        je .yes
        cmp al, ' '
        je .yes
        cmp al, 9
        je .yes
        cmp al, ','
        je .yes
        cmp al, '/'
.yes:   ret

; The volume for kb: the sector size it can have, the sectors, root
; directory, clusters and FAT.
layout: cmp word [bps], 128
        jne .q
        cmp word [kb], 2000h
        jb .set
        mov byte [adjust], 1
        shl word [bps], 1
        inc byte [bootend - 1]
.q:     cmp word [bps], 256
        jne .set
        cmp word [kb], 4000h
        jb .set
        mov byte [adjust], 1
        shl word [bps], 1
        inc byte [bootend - 1]
.set:   mov ax, 1024
        xor dx, dx
        div word [bps]
        mul word [kb]
        mov [total], ax
.root:  mov ax, [bps]           ; whole sectors of the directory
        mov cl, 5
        shr ax, cl
        mov bx, ax              ; the entries in one
        mov ax, [entries]
        add ax, bx
        dec ax
        xor dx, dx
        div bx
        mov [rootsec], ax
        mul bx
        mov [entries], ax
        mov byte [spc], 1
.try:   mov word [fatsize], 1
.fat:   mov ax, [total]
        sub ax, 1
        sub ax, [rootsec]
        jbe .small
        sub ax, [fatsize]
        jbe .small
        xor dx, dx
        mov cl, [spc]
        xor ch, ch
        div cx                  ; AX clusters
        mov si, ax
        add ax, 2               ; a FAT of 12-bit entries
        mov cx, ax
        add ax, ax
        jc .more                ; (far too many)
        add ax, cx
        jc .more
        inc ax
        shr ax, 1
        mov cx, ax
        mov ax, [fatsize]
        mul word [bps]
        or dx, dx
        jnz .enough
        cmp ax, cx
        jae .enough
        inc word [fatsize]
        jmp .fat
.enough:
        cmp si, 4072
        jbe .done
.more:  shl byte [spc], 1
        jmp .try
.done:  ret
.small: cmp word [entries], 16  ; no room: a directory of 16
        jbe .done
        mov word [entries], 16
        jmp .root

; The memory. CF: none, DX the message
getconv:
        mov ax, [kb]
        mov cl, 6
        shl ax, cl
        cmp word [kb], 1024
        jae .no
        mov [diskpar], ax
        mov bx, convend
        mov cl, 4
        shr bx, cl
        mov cx, cs
        add bx, cx
        mov [base], bx
        add bx, ax
        jc .no
        add bx, 1000h           ; 64 KB must be left
        jc .no
        int 12h
        mov cl, 6
        shl ax, cl
        cmp bx, ax
        ja .no
        clc
        ret
.no:    mov dx, m_memory
        stc
        ret

getxms: mov ax, 3500h + 2Fh     ; (0:0 before DOS 3)
        int 21h
        mov ax, es
        or ax, bx
        jz .none
        mov ax, 4300h
        int 2Fh
        cmp al, 80h
        jne .none
        mov ax, 4310h
        int 2Fh
        mov [xmscall], bx
        mov [xmscall + 2], es
        mov ah, 8
        xor bl, bl
        call far [xmscall]
        or ax, ax
        jz .error
        call clamp
        jc .few
        mov dx, [kb]
        mov ah, 9
        call far [xmscall]
        or ax, ax
        jz .error
        mov [xhandle], dx
        mov word [engine], xms
        mov word [resend], xmsend
        clc
        ret
.none:  mov dx, m_noxms
        stc
        ret
.error: mov dx, m_xms
        stc
        ret
.few:   mov dx, m_memory
        stc
        ret

; no more than the AX KB there are: laid out anew
clamp:  cmp ax, 4
        jb .no
        cmp [kb], ax
        jbe .done
        mov [kb], ax
        call layout
.done:  clc
        ret
.no:    stc
        ret

getems: mov ax, 3500h + 67h
        int 21h
        mov ax, es
        or ax, ax
        jz .none
        mov di, 10
        mov si, m_emm
        mov cx, 4
        repe cmpsw
        jne .none
        mov ah, 40h
        int 67h
        or ah, ah
        jnz .error
        mov ah, 46h             ; 3.2 or later
        int 67h
        or ah, ah
        jnz .error
        cmp al, 32h
        jb .none
        mov ah, 41h
        int 67h
        or ah, ah
        jnz .error
        mov [frame], bx
        mov ah, 42h
        int 67h
        or ah, ah
        jnz .error
        mov ax, [kb]            ; whole pages
        add ax, 15
        mov cl, 4
        shr ax, cl
        cmp ax, bx
        jbe .pages
        mov ax, bx
        or ax, ax
        jz .error
.pages: push ax
        shl ax, cl
        cmp ax, 32767           ; (as many KB as there are sectors for)
        jbe .kb
        mov ax, 32767
.kb:    mov [kb], ax
        call layout
        pop bx
        mov ah, 43h
        int 67h
        or ah, ah
        jnz .error
        mov [ehandle], dx
        mov word [engine], ems
        mov word [resend], emsend
        xor ax, ax
        mov es, ax
        cli
        mov ax, [es:19h * 4]
        mov [old19], ax
        mov ax, [es:19h * 4 + 2]
        mov [old19 + 2], ax
        mov word [es:19h * 4], int19
        mov [es:19h * 4 + 2], cs
        sti
        clc
        ret
.none:  mov dx, m_noems
        stc
        ret
.error: mov dx, m_ems
        stc
        ret

; What it became
sizes:  mov dx, m_size
        mov ax, [kb]
        call .line
        mov dx, m_sector
        mov ax, [bps]
        call .line
        mov dx, m_unit
        mov al, [spc]
        xor ah, ah
        call .line
        mov dx, m_dir
        mov ax, [entries]
        call .line
        mov dx, m_end
        jmp say
.line:  push ax
        call say
        pop ax
        mov di, digits + 5
        mov bx, 10
.digit: xor dx, dx
        div bx
        add dl, '0'
        dec di
        mov [di], dl
        or ax, ax
        jnz .digit
        mov dx, di
        jmp say
digits  db '00000$'

; The empty volume. The disk may lie where this code is (conventional
; memory): the driver goes on in a copy past the disk's first sectors, or
; past itself.
format: mov ax, [rootsec]
        add ax, [fatsize]
        inc ax
        mul word [bps]
        mov cl, 4
        shr ax, cl
        mov dh, dl              ; (below 1 MB)
        mov cl, 4
        shl dh, cl
        add ah, dh
        add ax, [base]
        mov bx, cs
        add bx, (theend + 15 - $$) >> 4
        cmp ax, bx
        jae .where
        mov ax, bx
.where: mov es, ax
        xor si, si
        xor di, di
        mov cx, theend
        rep movsb
        push cs                 ; (what comes after this may be gone then)
        mov bx, interrupt.end
        push bx
        push ax
        mov bx, .copy
        push bx
        retf
.copy:  push cs
        pop ds
        push cs
        pop es
        call .clear
        mov si, boot
        mov di, theend
        mov cx, bootlen
        rep movsb
        xor ax, ax
        call .write             ; AX: the next sector
        call .clear
        mov word [theend], 0FFF8h
        mov byte [theend + 2], 0FFh
        mov cx, [fatsize]
        call .some
        mov si, m_label
        mov di, theend
        mov cx, 32
        rep movsb
        mov cx, [rootsec]
        call .some
        mov ax, DONE
        retf
; CX sectors from AX on, all but the first of them empty
.some:  push cx
        call .write
        call .clear
        pop cx
        loop .some
        ret
.clear: push ax
        mov di, theend
        mov cx, 512
        xor ax, ax
        rep stosw
        pop ax
        ret
; the buffer to sector AX; AX the next
.write: push ax
        push cs
        pop es
        mov di, theend
        mov cx, 1
        mov bp, 1
        call sectors
        push cs
        pop ds
        push cs
        pop es
        pop ax
        inc ax
        ret

m_label db 'MS-RAMDRIVE', 8
        times 10 db 0
        dw 0, 18F5h
        times 6 db 0
m_emm   db 'EMMXXXX0'
m_banner db 13, 10, 'w16 RAMDrive version 3.07 virtual disk'
m_letter db ' '
m_drive db 'A:', 13, 10, '$'
m_size  db '    Disk size: $'
m_sector db 'k', 13, 10, '    Sector size: $'
m_unit  db ' bytes', 13, 10, '    Allocation unit: $'
m_dir   db ' sectors', 13, 10, '    Directory entries: $'
m_end   db 13, 10, '$'
m_dos   db 'RAMDrive: Incorrect DOS version', 13, 10, '$'
m_invalid db 'RAMDrive: Invalid parameter', 13, 10, '$'
m_adjust db 'RAMDrive: Incompatible parameters: sector size adjusted', 13, 10, '$'
m_memory db 'RAMDrive: Insufficient memory', 13, 10, '$'
m_noxms db 'RAMDrive: Extended Memory Manager not present', 13, 10, '$'
m_xms   db 'RAMDrive: Error in extended memory allocation', 13, 10, '$'
m_noems db 'RAMDrive: Expanded Memory Manager not present', 13, 10, '$'
m_ems   db 'RAMDrive: Error in expanded memory allocation', 13, 10, '$'
        align 2, db 0
theend:                         ; a sector's buffer in the copy
