; tk88s.asm - TK88's helpers (tests/apps/tk88.c): INT 31h with registers,
; and what the processor itself answers.
;   void __cdecl __far k88_int31(WORD __far *regs)
;       regs: ax bx cx dx flags (flags: out only)
;   void __cdecl __far k88_cpu(WORD __far *out)
;       out[0]: 1 when EFLAGS.AC (bit 18) can be changed (a 486 or later)
;       out[1]: 1 when EFLAGS.ID (bit 21) can be changed (CPUID is there)
;       out[2]: CPUID 1's family (EAX bits 8-11; 0 without CPUID)
;       out[3]: CPUID 1's extended family (EAX bits 20-27)

        bits 16
        cpu 586

segment _TEXT public align=16 class=CODE use16
global _k88_int31, _k88_cpu

_k88_int31:
        push bp
        mov bp, sp
        push si
        push di
        les bx, [bp+6]
        mov ax, [es:bx]
        mov cx, [es:bx+4]
        mov dx, [es:bx+6]
        mov bx, [es:bx+2]
        int 31h
        pushf
        push bx
        les bx, [bp+6]
        mov [es:bx], ax
        pop word [es:bx+2]
        mov [es:bx+4], cx
        mov [es:bx+6], dx
        pop word [es:bx+8]
        pop di
        pop si
        pop bp
        retf

; flips EFLAGS bit EDX; ZF clear when it changed
flip:   pushfd
        pop eax
        mov ecx, eax
        xor eax, edx
        push eax
        popfd
        pushfd
        pop eax
        push ecx
        popfd
        xor eax, ecx
        test eax, edx
        ret

_k88_cpu:
        push bp
        mov bp, sp
        push si
        push di
        pushfd
        les di, [bp+6]
        xor ax, ax
        mov [es:di], ax
        mov [es:di+2], ax
        mov [es:di+4], ax
        mov [es:di+6], ax
        mov edx, 40000h                 ; AC
        call flip
        jz .done
        mov word [es:di], 1
        mov edx, 200000h                ; ID
        call flip
        jz .done
        mov word [es:di+2], 1
        push di
        push ebx
        mov eax, 1
        cpuid
        pop ebx
        pop di
        mov edx, eax
        shr eax, 8
        and ax, 0Fh
        mov [es:di+4], ax
        shr edx, 20
        and dx, 0FFh
        mov [es:di+6], dx
.done:  popfd
        pop di
        pop si
        pop bp
        retf
