; vxr.asm - VXR.386, a probe VxD of w16's own (test only): what a
; device's real-mode initialisation is given by the loader. Its 16-bit
; initialisation object (the LE's entry) writes AX, BX, ECX, EDX, ESI, DS
; and the environment's first bytes to COM1, one line starting "VXR ",
; asks the profile service what SERVER asks ([NETWORK] EnableSharing),
; and a boolean, decimal and hexadecimal key present and absent, and
; writes each answer, and answers 0 (load it) with EDX as it came. Under Windows for
; Workgroups 3.11's WIN386 and w16's, to compare what each passes (the
; loader specification, 4.3). Its protected-mode part does nothing: every
; control message succeeds. No device ID, the last init order.

        bits 32
        cpu 386

segment _TEXT public align=16 class=CODE use32 flat
global VXR_DDB
VXR_DDB:
        dd 0
        dw 030Ah
        dw 0                    ; Undefined_Device_ID
        db 1, 0
        dw 0
        db 'VXR     '
        dd 0FFFFFFFFh           ; the last
        dd vxr_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0
vxr_ctl:
        clc
        ret

segment _RCODE public align=16 class=RCODE use16
        bits 16
global vxr_rminit
vxr_rminit:
        pushad
        push ds
        push es
        mov bp, sp
        push cs
        pop ds
        mov si, msg
        call puts
        mov eax, [bp+4+28]      ; EAX
        call hex8
        mov si, m_bx
        call puts
        mov eax, [bp+4+16]      ; EBX
        call hex8
        mov si, m_cx
        call puts
        mov eax, [bp+4+24]      ; ECX
        call hex8
        mov si, m_dx
        call puts
        mov eax, [bp+4+20]      ; EDX
        call hex8
        mov si, m_si
        call puts
        mov eax, [bp+4+4]       ; ESI
        call hex8
        mov si, m_ds
        call puts
        movzx eax, word [bp+2]  ; DS
        call hex8
        mov si, m_env
        call puts
        ; the environment's first 48 characters (ESI's segment)
        mov ax, [bp+4+4]
        mov es, ax
        xor di, di
        mov cx, 48
.env:   mov al, [es:di]
        or al, al
        jnz .ch
        mov al, '|'
.ch:    cmp al, ' '
        jb .skip
        cmp al, 7Eh
        ja .skip
        call putc
.skip:  inc di
        loop .env
        mov si, crlf
        call puts
        ; the profile service (ECX as given), asked as Windows for
        ; Workgroups 3.11's SERVER asks it: AX=3 (boolean), DS:SI the
        ; section, DS:DI the key, ECX FFFFFFFFh; EAX, ECX, EDX and the
        ; flags it answers
        mov ecx, [bp+4+24]
        mov [svc], ecx
        mov si, s_net
        mov di, k_share
        mov ax, 3
        mov ecx, 0FFFFFFFFh
        call ask
        mov si, s_net
        mov di, k_none
        mov ax, 3
        mov ecx, 12345678h
        call ask
        xor si, si
        mov di, k_heap
        mov ax, 4
        mov ecx, 77h
        call ask
        xor si, si
        mov di, k_none
        mov ax, 4
        mov ecx, 77h
        call ask
        xor si, si
        mov di, k_com3
        mov ax, 5
        mov ecx, 77h
        call ask
        pop es
        pop ds
        popad
        xor ax, ax              ; load it (EDX as it came)
        ret

; one query: AX the function, DS:SI the section (0: 386Enh), DS:DI the
; key, ECX the default; "VXR profile fn key -> eax ecx edx fl"
ask:    push di
        push ax
        movzx eax, ax
        xor ebx, ebx
        xor edx, edx
        call far [svc]
        pushfd
        push edx
        push ecx
        push eax
        mov si, m_pb
        call puts
        mov bx, sp
        mov ax, [ss:bx+16]      ; the function
        movzx eax, ax
        call hex8
        mov al, ' '
        call putc
        mov si, [ss:bx+18]      ; the key
        call puts
        mov si, m_ax
        call puts
        pop eax
        call hex8
        mov si, m_cx
        call puts
        pop eax
        call hex8
        mov si, m_dx
        call puts
        pop eax
        call hex8
        mov si, m_fl
        call puts
        pop eax
        call hex8
        mov si, crlf
        call puts
        pop ax
        pop di
        ret

; AL to COM1
putc:   push dx
        push cx
        push ax
        mov dx, 3FDh
        mov cx, 0FFFFh
.w:     in al, dx
        test al, 20h
        jnz .go
        loop .w
.go:    pop ax
        mov dx, 3F8h
        out dx, al
        pop cx
        pop dx
        ret
; DS:SI, NUL ended
puts:   lodsb
        or al, al
        jz .e
        call putc
        jmp puts
.e:     ret
; EAX in hex
hex8:   push cx
        mov cx, 8
.h:     rol eax, 4
        push ax
        and al, 0Fh
        add al, '0'
        cmp al, '9'
        jbe .d
        add al, 7
.d:     call putc
        pop ax
        loop .h
        pop cx
        ret

msg:    db 'VXR eax ', 0
m_bx:   db ' ebx ', 0
m_cx:   db ' ecx ', 0
m_dx:   db ' edx ', 0
m_si:   db ' esi ', 0
m_ds:   db ' ds ', 0
m_env:  db ' env ', 0
crlf:   db 13, 10, 0
m_pb:   db 'VXR profile ', 0
m_ax:   db ' -> eax ', 0
m_fl:   db ' fl ', 0
s_net:  db 'NETWORK', 0
k_share: db 'ENABLESHARING', 0
k_none: db 'W16NOSUCHKEY', 0
k_heap: db 'NETHEAPSIZE', 0
k_com3: db 'COM3BASE', 0
svc:    dd 0
