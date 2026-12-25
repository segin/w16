; stubs.inc - entry tables and the ring-3 code a client can call or
; chain to.

; IDT 00h-1Fh (ring 0)
excstub_tab:
%rep 32
        call exc_entry
%endrep

; real-mode interrupt hooks (real mode)
rmhook_tab:
%rep NHOOK
        call rmhook_common
%endrep

; the real-mode interrupts the client can take over in protected mode
; (DPMI 0.9: the hardware interrupts, 1Ch, 23h, 24h), one rmhook_tab
; entry, rmorig and rmhooked slot each
hook_vecs       db 08h, 09h, 0Ah, 0Bh, 0Ch, 0Dh, 0Eh, 0Fh, 1Ch, 23h, 24h
                db 70h, 71h, 72h, 73h, 74h, 75h, 76h, 77h
%if $ - hook_vecs != NHOOK
%error "hook_vecs and NHOOK disagree"
%endif

; hook_slot: BX = vector -> SI = its slot, CF if it is not one of them
hook_slot:
        push ax
        xor si, si
.l:     cmp si, NHOOK
        jae .f
        mov al, [cs:hook_vecs+si]
        cmp al, bl
        je .ok
        inc si
        jmp .l
.ok:    pop ax
        clc
        ret
.f:     pop ax
        stc
        ret

; ---------------------------------------------------------------------------
; ring 3 (CS = G_HC3)

; the default protected-mode interrupt handlers: reflect to real mode
refstub_tab:
%rep 256
        call ref_common
%endrep
ref_common:
        cli
        push OP_REFLECT
        call (G_GATE | 3):0
        iret

; the default exception handlers
excstub3_tab:
%rep 32
        call excdef_common
%endrep
excdef_common:
        cli
        push OP_EXCDEF
        call (G_GATE | 3):0
        retf

int21_stub:
        cli
        push 0
        push OP_INT21
        call (G_GATE | 3):0
        iret

int10_stub:
        cli
        push 0
        push OP_INT10
        call (G_GATE | 3):0
        iret

int15_stub:
        cli
        push 0
        push OP_INT15
        call (G_GATE | 3):0
        iret

int13_stub:
        cli
        push 0
        push OP_INT13
        call (G_GATE | 3):0
        iret

int33_stub:
        cli
        push 0
        push OP_INT33
        call (G_GATE | 3):0
        iret

; INT 25h/26h return with RETF and leave the flags on the stack
int25_stub:
        cli
        push 25h
        push OP_INT2526
        call (G_GATE | 3):0
        jmp abs_ret
int26_stub:
        cli
        push 26h
        push OP_INT2526
        call (G_GATE | 3):0
abs_ret:
        push bp
        mov bp, sp
        push word [bp+6]
        popf
        pop bp
        retf

; INT 4Bh with AH = 81h: the Virtual DMA Services, DOSX's own (op_vds)
int4b_stub:
        cmp ah, 81h
        jne .chain
        cli
        push 0
        push OP_VDS
        call (G_GATE | 3):0
        iret
.chain: jmp refstub_tab + 4Bh * 3

; INT 5Ch and INT 2Ah 01h, 04h: NetBIOS (only when there is one: nb_init)
int5c_stub:
        cli
        push 5Ch
        push OP_NETBIOS
        call (G_GATE | 3):0
        iret
int2a_stub:
        cmp ah, 1
        je .n
        cmp ah, 4
        je .n
        jmp refstub_tab + 2Ah * 3
.n:     cli
        push 2Ah
        push OP_NETBIOS
        call (G_GATE | 3):0
        iret

int31_stub:
        cli
        push 0
        push OP_INT31
        call (G_GATE | 3):0
        iret

iret_stub:
        iret

; INT 28h in protected mode (DOS idle: KERNEL's idle loop makes one each
; pass): one in ten goes to real mode (op_int28). Windows 3.1 (VX17 and
; MS5, tests/kidlerun.sh, ARCHITECTURE.md 12.15): Microsoft's DOSX let
; exactly a tenth of KERNEL's protected-mode INT 28h reach real mode,
; under its KRNL286, its KRNL386 and w16's alike
int28_stub:
        cli
        push 0
        push OP_INT28
        call (G_GATE | 3):0
        iret

; where ring-3 code DOSX called (exception handlers, callbacks, interrupt
; handlers for real-mode interrupts) comes back to
ret3_stub:
        cli                     ; ring 0 runs with interrupts disabled
        call (G_GATER | 3):0

; INT 2Fh in protected mode: 1686h answers 0 (in protected mode), 168Ah
; with DS:SI = "MS-DOS" gives the vendor entry in ES:DI and AX = 0
; (TK18, DX1); all other 16xxh end here with their registers as they are, as
; under Microsoft's DOSX (1600h: AL = 0, no enhanced mode; 1689h, KERNEL's
; idle call: MS5, ARCHITECTURE.md 12.15), and so do 4003h and 4004h;
; everything else goes to real mode
int2f_stub:
        cmp ax, 1686h
        jne .k
        xor ax, ax
        iret
.k:     cmp ax, 4003h
        je .end
        cmp ax, 4004h
        je .end
        cmp ah, 16h
        jne .chain
        cmp ax, 168Ah
        jne .end
        push es
        push di
        push si
        push cx
        cld
        push cs
        pop es
        mov di, s_msdos
        mov cx, 7
        repe cmpsb
        pop cx
        pop si
        pop di
        pop es
        jne .end
        xor ax, ax
        push cs
        pop es
        mov di, vendor_entry
.end:   iret
.chain: jmp refstub_tab + 2Fh * 3

; the vendor entry: AX = 0100h gives the LDT's alias selector (TK18:
; 009Bh, CF clear), AX = 0 the version, 0100h; other functions fail.
vendor_entry:
        or ax, ax
        jnz .n
        mov ax, 0100h
        clc
        retf
.n:
        cmp ax, 0100h
        jne .f
        mov ax, G_LDTA | 3
        clc
        retf
.f:     stc
        retf

s_msdos db 'MS-DOS', 0
