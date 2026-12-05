; hrd.asm - HRD.COM: a DPMI client in a DOS box (386 Enhanced mode) that
; hands the host what a valid program never does: selectors ring 3 cannot
; run code or keep a stack with, string I/O with addresses the processor
; faults on (docs/notes/win386-audit-a-triage.md, in git history; tests/dpmirun.sh kind
; h). One step per run, so that a run the host ends shows which:
;   HRD N    log HR<N>.LOG in the current directory
;   1  V86 mode: INSB from port 21h (trapped: the PIC) with an
;      address-size prefix and EDI 7FF00000h (past the 64 KB segment)
;   2  protected mode: INSB from port 80h (not trapped) with ES 0: the
;      processor's #GP (null ES); the interrupt vector FFh's last byte
;      (linear 3FFh, where DI points) before and after
;   3  0205h INT 60h with CX 0008h (no LDT selector: the GDT's ring-0
;      code), then INT 60h: the #GP handler's count
;   4  0205h INT 08h (IRQ 0) with CX 0008h, then 4 BIOS ticks with
;      interrupts on, the vector put back
;   5  0007h: a stack selector's base 7FF00000h; INT 61h (a handler of
;      this program's) with SS that selector: the stack fault handler's
;      count
; Each line is "STEP N key=value ...", then "STEP N done": the run went on.
; Sources: the DPMI 0.9 specification, the Intel 386 manual. Black box:
; the published interfaces only.
        bits 16
        cpu 386
        org 100h

start:  mov sp, stacktop
        mov si, 81h
.sk:    lodsb
        cmp al, ' '
        je .sk
        mov [step], al
        mov [logname + 2], al
        mov dx, logname
        xor cx, cx
        mov ah, 3Ch
        int 21h
        jc quit
        mov [logh], ax
        mov bx, 1000h           ; the rest of memory for DOS
        mov ah, 4Ah
        int 21h
        cmp byte [step], '1'
        jne .pm
        ; 1: V86 mode, a 32-bit INSB to a trapped port
        mov si, m_s1
        call rlog
        xor ax, ax
        mov es, ax
        mov edi, 7FF00000h
        mov dx, 21h
        cld
        a32 insb
        mov [v_edi], edi
        mov si, m_edi
        call rlog
        mov eax, [v_edi]
        call rhex
        mov si, m_done
        call rlog
        jmp quit
.pm:    mov ax, 1687h
        int 2Fh
        test ax, ax
        jnz quit
        mov [entry], di
        mov [entry + 2], es
        mov bx, si
        xor ax, ax
        test bx, bx
        jz .nod
        mov ah, 48h
        int 21h
        jc quit
.nod:   mov es, ax
        xor ax, ax              ; 16-bit
        call far [entry]
        jc quit
        mov [dsel], ds
        mov [gss], ss
        mov [gsp], sp
        ; the exception handlers: 0Dh and 0Ch
        mov ax, 0203h
        mov bl, 0Dh
        mov cx, cs
        mov dx, exc_h
        int 31h
        mov ax, 0203h
        mov bl, 0Ch
        mov cx, cs
        mov dx, exc_ss
        int 31h
        mov al, [step]
        cmp al, '2'
        je s2
        cmp al, '3'
        je s3
        cmp al, '4'
        je s4
        cmp al, '5'
        je s5
        jmp pend

; 2: INSB with a null ES to a port nobody traps
s2:     mov si, m_s2
        call plog
        mov ax, 0002h
        xor bx, bx
        int 31h                 ; segment 0
        mov [zsel], ax
        mov es, ax
        mov al, [es:3FFh]
        mov [v_b0], al
        mov word [resume], .after
        xor ax, ax
        mov es, ax
        mov di, 3FFh
        mov dx, 80h
        cld
        insb
.after: mov es, [zsel]
        mov al, [es:3FFh]
        mov [v_b1], al
        mov si, m_gp
        call plog
        movzx eax, word [gpcnt]
        call phex
        mov si, m_ivt
        call plog
        mov al, [v_b0]
        cmp al, [v_b1]
        mov si, m_same
        je .s
        mov si, m_chg
.s:     call plog
        jmp pend

; 3: a software interrupt's vector with the ring-0 code selector
s3:     mov si, m_s3
        call plog
        mov ax, 0204h
        mov bl, 60h
        int 31h
        mov [ovs], cx
        mov [ovo], dx
        mov ax, 0205h
        mov bl, 60h
        mov cx, 0008h
        mov dx, 1000h
        int 31h
        mov word [resume], .after
        int 60h
.after: mov ax, 0205h
        mov bl, 60h
        mov cx, [ovs]
        mov dx, [ovo]
        int 31h
        mov si, m_gp
        call plog
        movzx eax, word [gpcnt]
        call phex
        jmp pend

; 4: IRQ 0's vector with the ring-0 code selector, 4 ticks
s4:     mov si, m_s4
        call plog
        mov ax, 0002h
        mov bx, 40h
        int 31h
        mov fs, ax
        mov ax, 0204h
        mov bl, 08h
        int 31h
        mov [ovs], cx
        mov [ovo], dx
        mov ax, 0205h
        mov bl, 08h
        mov cx, 0008h
        mov dx, 1000h
        int 31h
        sti
        mov bx, [fs:6Ch]
        mov ecx, 40000000h
.w:     mov ax, [fs:6Ch]
        sub ax, bx
        cmp ax, 4
        jae .d
        dec ecx
        jnz .w
.d:     mov [v_ticks], ax
        mov ax, 0205h
        mov bl, 08h
        mov cx, [ovs]
        mov dx, [ovo]
        int 31h
        mov si, m_ticks
        call plog
        movzx eax, word [v_ticks]
        call phex
        jmp pend

; 5: a stack in the VMM's half of the address space
s5:     mov si, m_s5
        call plog
        mov ax, 0204h
        mov bl, 61h
        int 31h
        mov [ovs], cx
        mov [ovo], dx
        mov ax, 0205h
        mov bl, 61h
        mov cx, cs
        mov dx, int61_h
        int 31h
        xor ax, ax
        mov cx, 1
        int 31h
        mov [bsel], ax
        mov bx, ax
        mov ax, 0007h
        mov cx, 7FF0h
        xor dx, dx
        int 31h
        mov ax, 0008h
        mov bx, [bsel]
        xor cx, cx
        mov dx, 0FFFFh
        int 31h
        mov word [resume], .after
        cli
        mov ss, [bsel]
        mov sp, 0FF0h
        int 61h
.after: mov ss, [gss]
        mov sp, [gsp]
        sti
        mov ax, 0205h
        mov bl, 61h
        mov cx, [ovs]
        mov dx, [ovo]
        int 31h
        mov si, m_gp
        call plog
        movzx eax, word [gpcnt]
        call phex
        mov si, m_ssf
        call plog
        movzx eax, word [sscnt]
        call phex
        mov si, m_i61
        call plog
        movzx eax, word [i61cnt]
        call phex
        jmp pend

pend:   mov si, m_done
        call plog
        mov ax, 4C00h
        int 21h

int61_h: push ds
        mov ds, [cs:dsel]
        inc word [i61cnt]
        pop ds
        iret

; the exception handler (DPMI 0.9's 16-bit frame: return CS:IP, the error
; code, IP, CS, FLAGS, SP, SS): counted, then on at [resume] with this
; program's own stack
exc_ss: push bp
        mov bp, sp
        push ds
        mov ds, [cs:dsel]
        inc word [sscnt]
        jmp exc_c
exc_h:  push bp
        mov bp, sp
        push ds
        mov ds, [cs:dsel]
        inc word [gpcnt]
exc_c:  push ax
        mov ax, [bp + 6]        ; the error code
        mov [v_err], ax
        mov ax, [resume]
        mov [bp + 8], ax        ; IP
        mov ax, cs
        mov [bp + 10], ax       ; CS
        mov ax, [gsp]
        mov [bp + 14], ax       ; SP
        mov ax, [gss]
        mov [bp + 16], ax       ; SS
        pop ax
        pop ds
        pop bp
        retf

; logging: SI a string (0-terminated); EAX as 8 hex digits
plog:
rlog:   push ax
        push bx
        push cx
        push dx
        mov dx, si
.l:     lodsb
        test al, al
        jnz .l
        mov cx, si
        sub cx, dx
        dec cx
        mov bx, [logh]
        mov ah, 40h
        int 21h
        pop dx
        pop cx
        pop bx
        pop ax
        ret
phex:
rhex:   push eax
        mov di, hexbuf
        mov cx, 8
.h:     rol eax, 4
        mov bx, ax
        and bx, 15
        mov bl, [hexd + bx]
        mov [di], bl
        inc di
        loop .h
        mov word [di], 0A0Dh
        mov byte [di + 2], 0
        mov si, hexbuf
        call plog
        pop eax
        ret

quit:
        mov ax, 4C01h
        int 21h

logname db 'HRx.LOG', 0
hexd    db '0123456789ABCDEF'
m_s1    db 'STEP 1 V86 a32 INSB port 21h EDI 7FF00000h', 13, 10, 0
m_s2    db 'STEP 2 INSB port 80h ES 0', 13, 10, 0
m_s3    db 'STEP 3 INT 60h vector 0008h:1000h', 13, 10, 0
m_s4    db 'STEP 4 IRQ 0 vector 0008h:1000h', 13, 10, 0
m_s5    db 'STEP 5 SS base 7FF00000h, INT 61h', 13, 10, 0
m_edi   db 'edi=', 0
m_gp    db 'faults=', 0
m_ssf   db 'stackfaults=', 0
m_i61   db 'int61=', 0
m_ivt   db 'ivt3FF=', 0
m_same  db 'same', 13, 10, 0
m_chg   db 'changed', 13, 10, 0
m_ticks db 'ticks=', 0
m_done  db 'done', 13, 10, 0

section .bss
step    resb 1
        resb 1
logh    resw 1
entry   resd 1
dsel    resw 1
gss     resw 1
gsp     resw 1
zsel    resw 1
bsel    resw 1
ovs     resw 1
ovo     resw 1
resume  resw 1
gpcnt   resw 1
sscnt   resw 1
i61cnt  resw 1
v_err   resw 1
v_ticks resw 1
v_b0    resb 1
v_b1    resb 1
v_edi   resd 1
hexbuf  resb 16
        resb 2048
stacktop:
