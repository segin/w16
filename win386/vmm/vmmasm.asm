; vmmasm.asm - w16 VMM: entry, interrupt stubs, resuming a VM, the way out
; to real mode, and processor instructions C cannot express.
; Sources: Intel 80386 Programmer's Reference Manual (interrupt and trap
; frames from ring 3 and from V86 mode, IRETD to V86 mode, leaving
; protected mode with paging on).

        bits 32
        cpu 386

SEL_DATA    equ 10h
SEL_RMCODE  equ 20h
SEL_RMDATA  equ 28h

; struct cregs offsets (vmm.h)
R_EDI   equ 0
R_ESI   equ 4
R_EBP   equ 8
R_EBX   equ 12
R_EDX   equ 16
R_ECX   equ 20
R_EAX   equ 24
R_EIP   equ 28
R_EFL   equ 32
R_ESP   equ 36
R_CS    equ 40
R_SS    equ 44
R_DS    equ 48
R_ES    equ 52
R_FS    equ 56
R_GS    equ 60

segment _TEXT public align=16 class=CODE use32 flat

global _vmm_entry, _resume, _outb, _inb, _outw, _inw, _lgdt, _lidt, _lldt, _ltr
global _k_setjmp, _k_longjmp
global _to_realmode, _get_cr0, _get_cr2, _get_cr3, _set_cr3, _hlt
global _cpuid_ok, _cpuid1_edx, _get_cr4, _set_cr4, _set_cr0, _clts
global _fpu_sse_save, _fpu_sse_load, _fpu_fnsave, _fpu_frstor, _fpu_fninit, _fpu_ldmxcsr
extern _vmm_main, _trap

; The loader jumps here: 32-bit protected mode, paging on, CS = 08h of its
; temporary GDT (flat), interrupts off, ESI = linear address of w386_info.
_vmm_entry:
        mov ax, SEL_DATA
        mov ds, ax
        mov es, ax
        mov fs, ax
        mov gs, ax
        mov ss, ax
        mov esp, _kstack_top
        push dword 2                    ; flags clean: NT (IRETD) and IF off
        popfd
        cld
        push esi
        call _vmm_main
.hang:  hlt
        jmp .hang

; interrupt and exception stubs: an error code (0 where the processor
; pushes none), the vector, then the common path
%macro STUB 1
stub_%1:
%if %1 == 13
        jmp gp_fast
%else
%if (%1 == 8) || (%1 >= 10 && %1 <= 14) || (%1 == 17)
%else
        push dword 0
%endif
        push dword %1
        jmp trap_common
%endif
%endmacro
%assign i 0
%rep 256
        STUB i
%assign i i+1
%endrep

; #GP: a protected-mode client's CLI, or STI with interrupts on already
; (it runs at IOPL 0: ARCHITECTURE.md 12.3), done here without the trap's
; C path: the commonest trap of all while Windows passes messages (VX13:
; some 30,000 a second). Only an LDT code segment and the plain one-byte
; instruction; the processor has just fetched it, so its page is there.
; Everything else (STI that enables interrupts: VPICD may have one to
; deliver) goes on to trap() as before. The client's DS is still loaded:
; memory through SS (the flat ring-0 stack segment).
extern _ldt, _sti_ok
gp_fast:
        cmp dword [ss:esp], 0           ; the error code
        jne .slow
        test dword [ss:esp + 12], 20000h        ; EFLAGS.VM
        jnz .slow
        test byte [ss:esp + 8], 4       ; CS in the LDT
        jz .slow
        push eax
        push ebx
        push ecx
        movzx eax, word [ss:esp + 20]   ; CS
        and eax, 0FFF8h
        add eax, [ss:_ldt]
        mov ebx, [ss:eax + 2]           ; the base: bits 0-23
        and ebx, 0FFFFFFh
        movzx ecx, byte [ss:eax + 7]    ; bits 24-31
        shl ecx, 24
        or ebx, ecx
        mov ecx, [ss:esp + 16]          ; EIP
        test byte [ss:eax + 6], 40h     ; a 32-bit segment?
        jnz .big
        movzx ecx, cx
.big:   mov al, [ss:ebx + ecx]
        cmp al, 0FAh
        je .cli
        cmp al, 0FBh
        jne .slow3
        test dword [ss:esp + 24], 200h  ; STI with IF set already: nothing to do
        jnz .next
        push edx                        ; STI that enables: here too when
        push ds                         ; nothing waits for the VM (sti_ok)
        push es
        mov ax, SEL_DATA
        mov ds, ax
        mov es, ax
        cld                             ; (the client's DF is in its flags)
        call _sti_ok
        pop es
        pop ds
        pop edx
        test eax, eax
        jz .slow3
        or dword [ss:esp + 24], 200h
        jmp .next
.cli:   and dword [ss:esp + 24], ~200h
.next:  movzx eax, word [ss:esp + 20]   ; EIP + 1 (16 bits in a 16-bit segment)
        and eax, 0FFF8h
        add eax, [ss:_ldt]
        test byte [ss:eax + 6], 40h
        jnz .inc32
        inc word [ss:esp + 16]
        jmp .done
.inc32: inc dword [ss:esp + 16]
.done:  pop ecx
        pop ebx
        pop eax
        add esp, 4                      ; the error code
        iretd
.slow3: pop ecx
        pop ebx
        pop eax
.slow:  push dword 13
        jmp trap_common

trap_common:
        pushad
        push ds
        push es
        push fs
        push gs
        mov ax, SEL_DATA
        mov ds, ax
        mov es, ax
        cld
        push esp
        call _trap
        add esp, 4
        mov eax, [esp]                  ; GS and FS: a selector freed
        call fixsel                     ; while in them becomes 0 (WIN386
        mov [esp], eax                  ; does the same: TK61 "deadfs",
        mov eax, [esp+4]                ; tests/apps/tk61.c); popad
        call fixsel                     ; restores EAX and EDX
        mov [esp+4], eax
        pop gs
        pop fs
        pop es
        pop ds
        popad
        add esp, 8
        iretd

; fixsel: EAX = a selector for FS or GS -> EAX, or 0 if the processor
; would not load it (not present, a system descriptor, execute-only code,
; DPL below 3 for RPL 3). EDX changed.
fixsel:
        test ax, 0FFFCh
        jz .ok
        lar edx, eax
        jnz .no
        test dh, 80h
        jz .no
        test dh, 10h
        jz .no
        test dh, 08h
        jz .ok
        test dh, 02h
        jnz .ok
.no:    xor eax, eax
.ok:    ret

; void resume(struct cregs *r): run the client - V86 mode or ring 3 - from
; the top of the ring-0 stack. Does not return.
_resume:
        mov esi, [esp+4]
        mov esp, [_kesp0]
        test dword [esi+R_EFL], 20000h
        jz .pm
        push dword [esi+R_GS]
        push dword [esi+R_FS]
        push dword [esi+R_DS]
        push dword [esi+R_ES]
        push dword [esi+R_SS]
        push dword [esi+R_ESP]
        push dword [esi+R_EFL]
        push dword [esi+R_CS]
        push dword [esi+R_EIP]
        push dword 0
        push dword 0
        push dword 0
        push dword 0
        jmp .load
.pm:    push dword [esi+R_SS]
        push dword [esi+R_ESP]
        push dword [esi+R_EFL]
        push dword [esi+R_CS]
        push dword [esi+R_EIP]
        ; DS and ES as FS and GS: a selector freed or rewritten while the
        ; client had it loaded (a DPMI free, KRNL386 writing its LDT) is
        ; zeroed here, as the processor would on a return to ring 3, not
        ; left to fault in ring 0
        mov eax, [esi+R_DS]
        call fixsel
        push eax
        mov eax, [esi+R_ES]
        call fixsel
        push eax
        mov eax, [esi+R_FS]
        call fixsel
        push eax
        mov eax, [esi+R_GS]
        call fixsel
        push eax
.load:  mov edi, [esi+R_EDI]
        mov ebp, [esi+R_EBP]
        mov ebx, [esi+R_EBX]
        mov edx, [esi+R_EDX]
        mov ecx, [esi+R_ECX]
        mov eax, [esi+R_EAX]
        mov esi, [esi+R_ESI]
        pop gs
        pop fs
        pop es
        pop ds
        iretd

; void to_realmode(u32 tramp_off): jump to the loader's return code (16-bit
; protected mode, SEL_RMCODE is based at its segment) with every data
; segment register holding a real-mode-like 64 KB descriptor.
_to_realmode:
        cli
        mov eax, [esp+4]
        mov [rmvec], eax
        mov word [rmvec+4], SEL_RMCODE
        mov ax, SEL_RMDATA
        mov ds, ax
        mov es, ax
        mov fs, ax
        mov gs, ax
        mov ss, ax
        jmp far [cs:rmvec]

; int k_setjmp(u32 jb[6]) / void k_longjmp(u32 jb[6], int v): nested V86
; execution (exec_v86) waits for the client with these
_k_setjmp:
        mov eax, [esp+4]
        mov [eax], ebx
        mov [eax+4], esi
        mov [eax+8], edi
        mov [eax+12], ebp
        lea ecx, [esp+4]
        mov [eax+16], ecx
        mov ecx, [esp]
        mov [eax+20], ecx
        xor eax, eax
        ret
_k_longjmp:
        mov edx, [esp+4]
        mov eax, [esp+8]
        mov ebx, [edx]
        mov esi, [edx+4]
        mov edi, [edx+8]
        mov ebp, [edx+12]
        mov esp, [edx+16]
        jmp [edx+20]

_outb:  mov edx, [esp+4]
        mov eax, [esp+8]
        out dx, al
        ret
_inb:   mov edx, [esp+4]
        xor eax, eax
        in al, dx
        ret
_outw:  mov edx, [esp+4]
        mov eax, [esp+8]
        out dx, ax
        ret
_inw:   mov edx, [esp+4]
        xor eax, eax
        in ax, dx
        ret
_lgdt:  mov eax, [esp+4]
        lgdt [eax]
        ret
_lidt:  mov eax, [esp+4]
        lidt [eax]
        ret
_lldt:  mov eax, [esp+4]
        lldt ax
        ret
_ltr:   mov eax, [esp+4]
        ltr ax
        ret
_get_cr0:
        mov eax, cr0
        ret
_get_cr2:
        mov eax, cr2
        ret
_get_cr3:
        mov eax, cr3
        ret
_set_cr3:
        mov eax, [esp+4]
        mov cr3, eax
        ret
; ---- the coprocessor and SSE (fpu.c) ----
        cpu katmai                      ; (CPUID, FXSAVE, LDMXCSR: called only when CPUID has them)
; 1 if CPUID is there (EFLAGS.ID, bit 21, can be changed)
_cpuid_ok:
        pushfd
        pop eax
        mov ecx, eax
        xor eax, 200000h
        push eax
        popfd
        pushfd
        pop eax
        push ecx
        popfd
        xor eax, ecx
        shr eax, 21
        and eax, 1
        ret
; CPUID function 1's EDX (the feature flags); 0 if function 1 is not there
_cpuid1_edx:
        push ebx
        xor eax, eax
        cpuid
        test eax, eax
        jz .none
        mov eax, 1
        cpuid
        mov eax, edx
        pop ebx
        ret
.none:  xor eax, eax
        pop ebx
        ret
_get_cr4:
        mov eax, cr4
        ret
_set_cr4:
        mov eax, [esp+4]
        mov cr4, eax
        ret
_set_cr0:
        mov eax, [esp+4]
        mov cr0, eax
        ret
_clts:  clts
        ret
; SSE's own state at p: MXCSR, then XMM0-7 from p+16 (unaligned moves)
_fpu_sse_save:
        mov eax, [esp+4]
        stmxcsr [eax]
        movups [eax+16], xmm0
        movups [eax+32], xmm1
        movups [eax+48], xmm2
        movups [eax+64], xmm3
        movups [eax+80], xmm4
        movups [eax+96], xmm5
        movups [eax+112], xmm6
        movups [eax+128], xmm7
        ret
_fpu_sse_load:
        mov eax, [esp+4]
        ldmxcsr [eax]
        movups xmm0, [eax+16]
        movups xmm1, [eax+32]
        movups xmm2, [eax+48]
        movups xmm3, [eax+64]
        movups xmm4, [eax+80]
        movups xmm5, [eax+96]
        movups xmm6, [eax+112]
        movups xmm7, [eax+128]
        ret
_fpu_fnsave:
        mov eax, [esp+4]
        fnsave [eax]
        fwait
        ret
_fpu_frstor:
        mov eax, [esp+4]
        frstor [eax]
        ret
_fpu_fninit:
        fninit
        ret
_fpu_ldmxcsr:
        ldmxcsr [esp+4]
        ret
        cpu 386
_hlt:   sti
        hlt
        cli
        ret

rmvec   dd 0
        dw 0

; VxD services (vxd.c): each service's stub pushes its ID (device << 16 |
; service) and jumps here; svc_dispatch gets the registers (PUSHAD order,
; then the flags, then the ID) and changes them; they come back as the
; service's results, flags included.
global _svc_common
extern _svc_dispatch
_svc_common:
        pushfd
        cli                             ; the VMM's C code never with interrupts on
        pushad
        cld
        push esp
        call _svc_dispatch
        add esp, 4
        popad
        popfd
        lea esp, [esp+4]                ; the ID (LEA: the flags stay)
        ret

; Exec_VxD_Int (VMM service 8Fh): dispatched as every service, then its
; stack argument (the interrupt's number) popped (vxd.c)
global _svc_8f
_svc_8f:
        push dword 0x0001008F
        pushfd
        cli
        pushad
        cld
        push esp
        call _svc_dispatch
        add esp, 4
        popad
        popfd
        lea esp, [esp+4]
        ret 4

; Queue_Debug_String (VMM service CAh) in a retail VMM: nothing, its two
; stack arguments popped (vxd.c)
global _svc_ret8
_svc_ret8:
        ret 8

; u32 vmm_call_proc(proc, struct svcregs *r): call proc (a service or a
; VxD's procedure) with r's registers; r gets them back with the flags
global _vmm_call_proc
_vmm_call_proc:
        push ebx
        push esi
        push edi
        push ebp
        mov ebp, [esp+24]
        push ebp
        push dword [esp+24]             ; proc
        mov eax, [ebp+28]
        mov ebx, [ebp+16]
        mov ecx, [ebp+24]
        mov edx, [ebp+20]
        mov esi, [ebp+4]
        mov edi, [ebp+0]
        push dword [ebp+32]
        and dword [esp], ~600h          ; the VMM's own IF (0) and DF (0)
        popfd
        mov ebp, [ebp+8]
        call [esp]
        lea esp, [esp+4]
        xchg ebp, [esp]
        mov [ebp+28], eax
        mov [ebp+16], ebx
        mov [ebp+24], ecx
        mov [ebp+20], edx
        mov [ebp+4], esi
        mov [ebp+0], edi
        pop dword [ebp+8]
        pushfd
        pop dword [ebp+32]
        cld                             ; whatever the callee left
        cli                             ; (an outside VxD may have done STI)
        pop ebp
        pop edi
        pop esi
        pop ebx
        ret

; VTD's VID_Hw_Int_Proc (vxd.c vtd_hw): the registers as a struct svcregs
global _vtd_hw_entry
extern _vtd_hw
_vtd_hw_entry:
        push dword 0                    ; the ID word
        pushfd
        pushad
        cld
        push esp
        call _vtd_hw
        add esp, 4
        popad
        popfd
        lea esp, [esp+4]
        ret

; VTD's VID_EOI_Proc (vxd.c vtd_eoi), the same way
global _vtd_eoi_entry
extern _vtd_eoi
_vtd_eoi_entry:
        push dword 0
        pushfd
        pushad
        cld
        push esp
        call _vtd_eoi
        add esp, 4
        popad
        popfd
        lea esp, [esp+4]
        ret

; SHELL's hot-key callback (VKD_Define_Hot_Key) into C, as above
global _shell_hk_entry
extern _shell_hot_key
_shell_hk_entry:
        push dword 0
        pushfd
        pushad
        cld
        push esp
        call _shell_hot_key
        add esp, 4
        popad
        popfd
        lea esp, [esp+4]
        ret

; VKD_Start_Paste's callback (SHELL function 0Fh): shell_paste_done
global _shell_paste_entry
extern _shell_paste_done
_shell_paste_entry:
        push dword 0
        pushfd
        pushad
        cld
        push esp
        call _shell_paste_done
        add esp, 4
        popad
        popfd
        lea esp, [esp+4]
        ret

; u32 vxd_control(proc, msg, ebx, esi, edx, edi, ebp): call a VxD's
; control procedure with EAX = msg and those registers; returns its carry
global _vxd_control
extern _vxd_step_on
_vxd_control:
        push ebp
        push ebx
        push esi
        push edi
        mov eax, [esp+20+4]
        mov ebx, [esp+20+8]
        mov esi, [esp+20+12]
        mov edx, [esp+20+16]
        mov edi, [esp+20+20]
        mov ebp, [esp+20+24]
        push dword [esp+20]             ; the procedure
        pop ecx
        cmp dword [_vxd_step_on], 0     ; [w16] vmmtrace=4: stepped (vxd.c)
        je .go
        pushfd
        or dword [esp], 100h
        popfd
.go:    call ecx
        ; back in the VMM: TF, IF and DF clear (a device's procedure may
        ; have enabled interrupts or set the direction; the VMM's C runs
        ; with both clear, as _vmm_call_proc leaves it); CF kept
        pushfd
        and dword [esp], ~700h
        popfd
        mov eax, 0
        setc al
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; a device's procedure called with interrupts on, as Windows 3.1 calls
; events and most control messages (VXF, ARCHITECTURE.md 12.43): this
; given as the procedure, the real one in _sti_target; what comes back is
; the caller's (vmm_call_proc, vxd_control)
global _vmm_sti_call, _sti_target
_vmm_sti_call:
        push dword [_sti_target]
        sti
        ret

segment _DATA public align=4 class=DATA use32 flat
_sti_target: dd 0
global _trap_stubs
_trap_stubs:
%assign i 0
%rep 256
        dd stub_ %+ i
%assign i i+1
%endrep

global _kesp0
_kesp0  dd _kstack_top                  ; the ring-0 stack top in use (= TSS.ESP0)

segment _BSS public align=16 class=BSS use32 flat
global _kstack_top
        resb 65536
_kstack_top:

group DGROUP _DATA _BSS
