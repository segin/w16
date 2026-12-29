; ownblk.asm - OWNBLK.COM (DOS 4 and on): a driver of its own for drive C:,
; as a disk compressor has one (tests/smb/ifscmp.sh, vfatown). Resident; DOS's
; parameter block of the drive names it then, and it hands every request on to
; the driver that was there. Started again it says whether at least 55 sectors
; (tests/scripts/smbcli/vfatown.txt's file) were written through it since.
        cpu 386
        org 100h
DPB_DRIVER equ 13h                      ; (DOS 4 and on)
        jmp start
        align 16
header: dd -1                           ; the driver, at a paragraph
        dw 0
        dw strategy, interrupt
        db 1, 'W16BLK '
wrote:  dd 0                            ; sectors
request: dd 0
old_strategy: dd 0
old_interrupt: dd 0

strategy:
        mov [cs:request], bx
        mov [cs:request + 2], es
        retf
; (on a stack of its own: the one MS-DOS 5.00 calls with has no room for more
; than its own driver needs, with Windows running)
interrupt:
        mov [cs:old_stack], sp
        mov [cs:old_stack + 2], ss
        push cs
        pop ss
        mov sp, stack_end
        push eax
        push bx
        push es
        les bx, [cs:request]
        cmp byte [es:bx + 2], 8         ; write, write and verify
        je .write
        cmp byte [es:bx + 2], 9
        jne .on
.write: movzx eax, word [es:bx + 12h]
        add [cs:wrote], eax
.on:    call far [cs:old_strategy]
        pop es
        pop bx
        pop eax
        call far [cs:old_interrupt]
        lss sp, [cs:old_stack]
        retf
old_stack: dd 0
        times 1024 db 0
stack_end:
resident_end:

start:  mov ah, 32h                     ; the drive's parameter block
        mov dl, 3
        int 21h
        push ds
        pop es                          ; ES:BX
        push cs
        pop ds
        cmp al, 0
        jne failed
        mov di, [es:bx + DPB_DRIVER]
        mov fs, [es:bx + DPB_DRIVER + 2]
        cmp dword [fs:di + 0Bh], 'W16B'
        je again
        mov ax, [fs:di + 4]             ; its attributes, too
        mov [header + 4], ax
        mov ax, [fs:di + 6]
        mov [old_strategy], ax
        mov [old_strategy + 2], fs
        mov ax, [fs:di + 8]
        mov [old_interrupt], ax
        mov [old_interrupt + 2], fs
        cli
        mov word [es:bx + DPB_DRIVER], header
        mov [es:bx + DPB_DRIVER + 2], cs
        sti
        mov dx, (resident_end - $$ + 100h + 15) >> 4
        mov ax, 3100h
        int 21h
again:  mov dx, yes
        cmp dword [fs:di + wrote - header], 55
        jae say
        mov dx, no
say:    mov ah, 9
        int 21h
        mov ax, 4C00h
        int 21h
failed: mov dx, none
        jmp say
yes:    db 'C: written through its own driver', 13, 10, '$'
no:     db 'C: not written through its own driver', 13, 10, '$'
none:   db 'C: no parameter block', 13, 10, '$'
