; ldrasm.asm - the WIN386 loader's machine-level helpers (16-bit, real mode
; and V86 mode): processor checks, XMS calls, the switch to the VMM, the
; breakpoints and the way back to real mode.
;
; Linked with the loader's C code (Open Watcom, small model, __cdecl).
; Sources: Intel 80386 Programmer's Reference Manual (protected-mode entry
; with paging, the return to real mode, V86 mode), XMS 2.0 and 3.0
; specifications.

        bits 16
        cpu 386

%include "w386.inc"

group DGROUP _DATA

segment _TEXT public class=CODE use16

global _cpu_is_386, _cpu_msw, _xms_call, _xms_call32, _pm_go, _pm_exit, _bp_table, _rm_tramp

; int cpu_is_386(void): 1 on an 80386 or later. FLAGS bits 12-15 are always
; set on an 8086/8088 and always clear in real mode on an 80286.
_cpu_is_386:
        pushf
        pushf
        pop ax
        and ax, 0FFFh
        push ax
        popf
        pushf
        pop ax
        and ax, 0F000h
        cmp ax, 0F000h
        je .no                          ; 8086
        pushf
        pop ax
        or ax, 7000h
        push ax
        popf
        pushf
        pop ax
        test ax, 7000h
        jz .no                          ; 80286
        popf
        mov ax, 1
        ret
.no:    popf
        xor ax, ax
        ret

; unsigned bp_table_off(void), rm_tramp_off(void): offsets in this segment
global _bp_table_off, _rm_tramp_off
extern _fatal_exit
_bp_table_off:
        mov ax, _bp_table
        ret
_rm_tramp_off:
        mov ax, _rm_tramp
        ret

; unsigned cpu_msw(void): the machine status word (bit 0: protected or V86)
_cpu_msw:
        smsw ax
        ret

; void xms_call(struct xregs *r): AX, BX, DX, SI from *r (DS:SI addresses a
; move block), the call through _xms_entry, AX, BX, DX back into *r.
_xms_call:
        push bp
        mov bp, sp
        push si
        push di
        push bx
        mov di, [bp+4]
        mov ax, [di]
        mov bx, [di+2]
        mov dx, [di+4]
        mov si, [di+6]
        call far [_xms_entry]
        mov di, [bp+4]
        mov [di], ax
        mov [di+2], bx
        mov [di+4], dx
        pop bx
        pop di
        pop si
        pop bp
        ret

; void xms_call32(struct xregs32 *r): EAX, EBX, ECX, EDX from *r, the call
; through _xms_entry, the four back into *r. For XMS 3.0's functions that
; count in 32 bits (88h, 89h, 8Eh: XMS 3.0 specification).
_xms_call32:
        push bp
        mov bp, sp
        push esi
        push edi
        push ebx
        mov di, [bp+4]
        mov eax, [di]
        mov ebx, [di+4]
        mov ecx, [di+8]
        mov edx, [di+12]
        call far [_xms_entry]
        mov di, [bp+4]
        mov [di], eax
        mov [di+4], ebx
        mov [di+8], ecx
        mov [di+12], edx
        pop ebx
        pop edi
        pop esi
        pop bp
        ret

; int pm_go(struct w386_info *info): enter the VMM. Returns 0 - in V86
; mode, as the System VM: the VMM starts the System VM right here.
_pm_go:
        push bp
        mov bp, sp
        push si
        push di
        push ds
        push es
        mov bx, [bp+4]
        mov [cur_info], bx
        mov [bx+I_V86_SS], ss
        mov [bx+I_V86_SP], sp
        mov [bx+I_V86_CS], cs
        mov word [bx+I_V86_IP], .back
        mov [bx+I_V86_DS], ds
        mov [bx+I_V86_ES], es
        pushfd
        pop eax
        mov [bx+I_V86_FLAGS], eax
        cli
        xor eax, eax
        mov ax, ds
        shl eax, 4
        add eax, tgdt
        mov [tgdtr+2], eax
        lgdt [tgdtr]
        mov eax, [bx+I_ENTRY_LIN]
        mov [jmpvec], eax
        mov word [jmpvec+4], 08h
        mov esi, [bx+I_INFO_LIN]
        mov eax, [bx+I_XMS_PHYS]        ; the page directory is the first page
        mov cr3, eax
        mov eax, cr0
        or eax, 80000001h
        mov cr0, eax
        jmp dword far [jmpvec]
.back:  pop es
        pop ds
        pop di
        pop si
        pop bp
        xor ax, ax
        ret

; int pm_exit(int code): leave Windows. Called in V86 mode; the exit
; breakpoint makes the VMM switch back to real mode, which comes back
; through rm_tramp/rm_real below and returns the exit code.
_pm_exit:
        push bp
        mov bp, sp
        push si
        push di
        push ds
        push es
        mov ax, [bp+4]
        jmp _bp_table + BP_EXIT

; unsigned vm_stub_off(void): the offset of vm_stub in this segment
global _vm_stub_off
_vm_stub_off:
        mov ax, vm_stub
        ret

; unsigned vm_close_off(void): the offset of vm_close, where the VMM sends
; a DOS VM it closes (SHELL, Ctrl+Alt+Del's Enter): its program ends with
; INT 21h 4CFFh, as under Windows 3.1 (VXSH.386: AX=4CFFh in the VM); the
; VMM sends it here again while a parent program is left
global _vm_close_off
_vm_close_off:
        mov ax, vm_close
        ret
vm_close:
        mov ax, 4CFFh
        int 21h
        mov ax, 0FFh                    ; still here (a DOS whose shell does not
        clc                             ; end with 4Ch: DOSBox's own): the VM
        jmp _bp_table + BP_VMEXIT       ; ends all the same (Windows 3.1's did)

; A DOS VM's first code (V86 mode; ARCHITECTURE.md 12.10). The VMM starts
; a new VM here with DS = SS = P, the first paragraph of the VM's free
; memory (P - 1 its free arena's MCB), SP inside P's first 8 KB, and the
; parameters at P:100h: the program's path (ASCIIZ, 100h), the command
; tail (180h), the drive (200h, 0 = A:) and directory (201h, ASCIIZ, empty:
; none), DOS's EXEC parameter block (280h), two FCBs (300h, 310h), the
; length of a message for standard output (3FEh) and the message (400h).
; It takes those 8 KB from DOS (the first fit: P itself), makes them a PSP
; of their own, the current one (the program's parent: its saved stack
; and handles are this VM's, never the loader's, which the System VM
; uses), then does what Windows 3.1's DOS VM did before it ran the program
; (VXS.386's INT 21h hook, the WIN386 handover note): flush the keyboard
; (0C06h), set the drive and directory, write the message (the MS-DOS
; Prompt's box), parse the tail into the FCBs (2901h, twice), EXEC the
; program, and report its exit code at the VMEXIT breakpoint (carry set:
; the EXEC failed, AX DOS's error). Sources: MS-DOS 4.00 INT 21h 48h, 55h,
; 50h, 0Ch, 0Eh, 3Bh, 40h, 29h, 4B00h, 4Dh.
VS_BLOCK        equ 200h                ; paragraphs: PSP, parameters, stacks
; DOS saves the caller's SS:SP in the current PSP (2Eh) at every INT 21h
; call but 50h, 51h, 62h and 64h (DOSBox's built-in DOS as MS-DOS), and
; the current PSP is still the loader's, which this VM shares with the
; System VM: its saved stack, where DOS returns to when Windows' KERNEL
; ends, would be this VM's (the user's report, 2026-11-21: after a DOS
; box, Exit Windows printed KERNEL's "back to DOS" and hung in plain
; DOSBox). So it is kept and put back once this VM has its own PSP.
vm_stub:
        mov ah, 51h                     ; the current PSP (the loader's)
        int 21h
        mov es, bx
        push bx
        push word [es:2Eh]
        push word [es:30h]
        mov ah, 48h
        mov bx, VS_BLOCK
        int 21h
        jc .fail0
        mov dx, ds                      ; a PSP at P:0 (a copy of the current
        mov si, dx                      ; one: handles, environment)
        add si, VS_BLOCK
        mov ah, 55h
        int 21h
        mov ax, ds                      ; the block is its own
        dec ax
        mov es, ax
        mov ax, ds
        mov [es:1], ax
        mov bx, ds
        mov ah, 50h
        int 21h
        pop ax                          ; the loader's saved stack back
        pop dx
        pop bx
        mov es, bx
        mov [es:2Eh], dx
        mov [es:30h], ax
        mov ax, 0C06h                   ; the keyboard's buffer flushed
        mov dl, 0FFh
        int 21h
        mov dl, [200h]
        mov ah, 0Eh
        int 21h
        cmp byte [201h], 0
        je .nodir
        mov dx, 201h
        mov ah, 3Bh
        int 21h
.nodir: mov cx, [3FEh]
        jcxz .nomsg
        mov dx, 400h
        mov bx, 1
        mov ah, 40h
        int 21h
.nomsg: push ds
        pop es
        mov si, 181h                    ; the tail's text into the FCBs
        mov di, 300h
        mov ax, 2901h
        int 21h
        mov di, 310h
        mov ax, 2901h
        int 21h
        mov dx, 100h
        mov bx, 280h
        mov ax, 4B00h
        int 21h
        jc .fail
        mov ax, ss
        mov ds, ax
        mov ah, 4Dh
        int 21h
        xor ah, ah
        clc
        jmp _bp_table + BP_VMEXIT
.fail:  stc
        jmp _bp_table + BP_VMEXIT
.fail0: mov cx, ax                      ; DOS's error code, kept for the VMM
        pop ax
        pop dx
        pop bx
        mov es, bx
        mov [es:2Eh], dx
        mov [es:30h], ax
        mov ax, cx
        jmp .fail

; The breakpoints (W386_BP_*): ARPL opcodes, invalid in V86 mode.
_bp_table:
        times BP_COUNT db 63h
        nop

; The VMM jumps here in 16-bit protected mode (a code descriptor based at
; this segment), paging on (this is identity mapped), interrupts off, data
; segment registers loaded with a 64 KB 16-bit descriptor.
_rm_tramp:
        mov eax, cr0
        and eax, 7FFFFFFFh              ; paging off
        mov cr0, eax
        xor eax, eax
        mov cr3, eax
        mov eax, cr0
        and al, 0FEh                    ; protection off
        mov cr0, eax
        jmp (seg rm_real):rm_real
rm_real:
        mov ax, DGROUP
        mov ds, ax
        mov es, ax
        lidt [rm_idtr]
        ; the registers' high halves too, ESP's above all, as DOS programs
        ; have them: an instruction that goes by ESP (the next WIN's own
        ; loader did, rmc_ below) faults in real mode when it is above
        ; FFFFh, and DOS's handler of INT 0Ch goes back to it for ever
        xor ebx, ebx
        xor ecx, ecx
        xor edx, edx
        xor esi, esi
        xor edi, edi
        xor ebp, ebp
        xor eax, eax
        mov bx, [cur_info]
        cmp word [bx+I_RET_SS], 0       ; ended for an error: no frame to go back to
        jne .frame
        mov ax, DGROUP
        mov ss, ax
        mov esp, fatal_stack + FATAL_STACK
        xor eax, eax
        xor ebx, ebx
        cld
        call _fatal_exit                ; (does not return)
.frame: mov ss, [bx+I_RET_SS]
        movzx esp, word [bx+I_RET_SP]
        mov ax, [bx+I_EXIT_CODE]
        pop es
        pop ds
        pop di
        pop si
        pop bp
        sti
        ret

FATAL_STACK     equ 2048
segment _DATA public class=DATA use16
global _xms_entry
fatal_stack     times FATAL_STACK db 0
_xms_entry      dd 0
cur_info        dw 0
                align 8
tgdt            dq 0
                dw 0FFFFh, 0, 9A00h, 00CFh      ; 08h: code, flat, 32-bit
                dw 0FFFFh, 0, 9200h, 00CFh      ; 10h: data, flat
tgdtr           dw 3 * 8 - 1
                dd 0
rm_idtr         dw 3FFh
                dd 0
jmpvec          dd 0
                dw 0

; ---- a VxD's real-mode initialisation (the WIN386 loader specification,
; 4.3): called far with CS = DS = ES = its segment, AX 030Ah, SI the
; environment's segment, EDX the reference data, ECX a far pointer to the
; loader's profile service, BX flags; it returns AX (0 load, 1 not this
; device, 2 not Windows; 8000h: no message), EDX the reference data, DS:SI
; an instance data list and DS:BX a list of pages to exclude.

segment _TEXT
global _rm_init_call, _rm_svc_ptr
extern _rm_service

; int rm_init_call(struct rmcall *c): c = { eax, ebx, ecx, edx, esi (dwords);
; seg, ip, ds_out (words) }, the registers in, the results back in place
_rm_init_call:
        push bp
        mov bp, sp
        pushad
        push ds
        push es
        mov bx, [bp+4]
        mov [cs:rmc_ptr], bx
        mov [cs:rmc_ds], ds
        mov ax, [bx+22]
        mov [cs:rmc_target], ax
        mov ax, [bx+20]
        mov [cs:rmc_target+2], ax
        mov eax, [bx+0]
        mov ecx, [bx+8]
        mov edx, [bx+12]
        mov esi, [bx+16]
        mov ebx, [bx+4]
        push word [cs:rmc_target+2]
        pop es
        push word [cs:rmc_target+2]
        pop ds
        cmp byte [cs:rmc_tf], 0
        je .call
        pushf
        movzx esp, sp                   ; (whatever ran before may have left more there)
        or word [esp], 0100h            ; TF: step it
        popf
.call:
        ; (a real-mode initialisation is a near procedure, as the DDK's:
        ; it returns with RET to the RETF its segment holds at 4000h,
        ; which comes back here)
        push cs
        push word .back
        push word 4000h
        jmp far [cs:rmc_target]
.back:
        pushf
        movzx esp, sp
        and word [esp], 0FEFFh
        popf
        mov [cs:rmc_res_ds], ds
        mov [cs:rmc_ebx], ebx
        mov ds, [cs:rmc_ds]
        mov bx, [cs:rmc_ptr]
        mov [bx+0], eax
        mov eax, [cs:rmc_ebx]
        mov [bx+4], eax
        mov [bx+12], edx
        mov [bx+16], esi
        mov ax, [cs:rmc_res_ds]
        mov [bx+24], ax
        pop es
        pop ds
        popad
        pop bp
        ret

; unsigned long rm_svc_ptr(void): the profile service's far address (DX:AX)
_rm_svc_ptr:
        mov dx, cs
        mov ax, rm_svc
        ret

; the profile service a real-mode initialisation calls (far, AX the
; function): the registers saved as a frame for rm_service (ldr.c), which
; changes them in place and answers the carry flag
rm_svc:
        pushad
        push ds
        push es
        mov bp, sp
        mov ds, [cs:rmc_ds]             ; (the loader's DGROUP; SS is the loader's stack)
        push bp
        call _rm_service
        add sp, 2
        mov [cs:rmc_cf], ax
        pop es
        pop ds
        popad
        ; the flags as Windows for Workgroups 3.11's loader leaves them
        ; (VXR.386): found ZF 0, SF 0, PF 1, CF 0; absent ZF 1, PF 1, CF 1
        push ax
        test byte [cs:rmc_cf], 1
        jnz .absent
        mov ax, 3
        or ax, ax                       ; ZF 0, SF 0, PF 1, CF 0
        pop ax
        retf
.absent:
        xor ax, ax                      ; ZF 1, SF 0, PF 1
        stc
        pop ax
        retf

; the single-step handler (INT 1) for a traced real-mode initialisation:
; the stepped code's registers handed to rm_step (ldr.c) as a frame
global _rm_step_isr
_rm_step_isr:
        push bp
        mov bp, sp
        pushad
        push ds
        push es
        mov ds, [cs:rmc_ds]
        mov ax, sp                      ; the frame: ES, DS, the PUSHAD block, BP, IP, CS, FLAGS
        push ax
        call _rm_step
        add sp, 2
        pop es
        pop ds
        popad
        pop bp
        iret
extern _rm_step

rmc_ptr         dw 0
rmc_ds          dw 0
rmc_target      dd 0
rmc_res_ds      dw 0
rmc_ebx         dd 0
rmc_cf          dw 0
global _rmc_tf_set
rmc_tf          db 0
; void rmc_tf_set(int on)
_rmc_tf_set:
        push bp
        mov bp, sp
        mov al, [bp+4]
        mov [cs:rmc_tf], al
        pop bp
        ret

; int far13(struct r13 *r, unsigned off, unsigned seg): an INT 13h call
; straight to a handler (pushf, call far seg:off; WDCTRL's real-mode
; checks call the BIOS's own, below DOS's), struct r13 { ax, bx, cx, dx,
; es } in and out; returns the flags (the carry in bit 0)
global _far13
_far13:
        push bp
        mov bp, sp
        push si
        push di
        push es
        mov si, [bp+4]
        push word [bp+8]                ; [bp-8]: seg
        push word [bp+6]                ; [bp-10]: off
        mov ax, [si+8]
        mov es, ax
        mov ax, [si]
        mov bx, [si+2]
        mov cx, [si+4]
        mov dx, [si+6]
        push si
        pushf
        call far [bp-10]
        pop si
        pushf
        mov [si], ax
        mov [si+2], bx
        mov [si+4], cx
        mov [si+6], dx
        mov ax, es
        mov [si+8], ax
        pop ax
        add sp, 4
        pop es
        pop di
        pop si
        pop bp
        ret
