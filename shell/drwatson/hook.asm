; hook.asm - w16 Dr. Watson: what TOOLHELP calls.
;
; InterruptRegister's callback runs on the failing program's stack, every
; register as the program had it (SDK, InterruptRegister):
;   [SP] the way back into TOOLHELP, AX, the number, a handle, IP CS flags
; It notes the registers, changes to a stack in our own data segment (so
; that SS = DS, as C wants it) and calls fault_seen. That says 0: passed on
; (RETF, everything as it was), or 1: the program goes on with the
; registers as they are then (IRET). NotifyRegister's gets a parameter
; error the same way.
        bits 16
        cpu 286                         ; (386 instructions behind is386 only)

segment _TEXT  public align=16 class=CODE use16
segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS use16
group DGROUP _NULL _DATA CONST CONST2 _BSS

extern _fault_seen                      ; int __cdecl __far fault_seen(void)
extern _parameter_seen                  ; void __cdecl __far parameter_seen(void)
global _r, _is386, _busy, _private_sp, _trap_number
global _par_code, _par_address, _par_value, _par_ss, _par_bp
global FAULT_CALLBACK, NOTIFY_CALLBACK, _rights, _limit

segment _DATA
_r:                                     ; struct regs (drwatson.h)
r_ax    dd 0
r_bx    dd 0
r_cx    dd 0
r_dx    dd 0
r_si    dd 0
r_di    dd 0
r_bp    dd 0
r_sp    dd 0
r_fl    dd 0
r_ip    dw 0
r_cs    dw 0
r_ss    dw 0
r_ds    dw 0
r_es    dw 0
r_fs    dw 0
r_gs    dw 0
_is386       dw 0
_busy        dw 0                       ; a report is being made: others pass
_private_sp  dw 0
_trap_number dw 0
_par_code    dw 0
_par_address dd 0
_par_value   dd 0
_par_ss      dw 0
_par_bp      dw 0
n_sp         dw 0

segment _TEXT

FAULT_CALLBACK:
        push bp
        mov bp, sp                      ; [bp+2] TOOLHELP, 6 AX, 8 number, 12 IP CS flags
        push ax
        push ds
        mov ax, DGROUP
        mov ds, ax
        cmp word [_busy wrt DGROUP], 0
        jne .pass
        mov ax, ss
        cmp ax, DGROUP                  ; our own failure
        je .pass
        mov ax, [bp+8]
        cmp ax, 13
        je .mine
        cmp ax, 6
        je .mine
        or ax, ax
        jz .mine
.pass:  pop ds
        pop ax
        pop bp
        retf

.mine:  mov [_trap_number wrt DGROUP], ax
        cmp word [_is386 wrt DGROUP], 0
        je .low
        cpu 386
        mov [r_ax wrt DGROUP], eax      ; (their high words)
        mov [r_bx wrt DGROUP], ebx
        mov [r_cx wrt DGROUP], ecx
        mov [r_dx wrt DGROUP], edx
        mov [r_si wrt DGROUP], esi
        mov [r_di wrt DGROUP], edi
        mov [r_bp wrt DGROUP], ebp
        mov [r_sp wrt DGROUP], esp
        pushfd
        pop dword [r_fl wrt DGROUP]
        mov [r_fs wrt DGROUP], fs
        mov [r_gs wrt DGROUP], gs
        cpu 286
.low:   mov [r_bx wrt DGROUP], bx
        mov [r_cx wrt DGROUP], cx
        mov [r_dx wrt DGROUP], dx
        mov [r_si wrt DGROUP], si
        mov [r_di wrt DGROUP], di
        mov [r_es wrt DGROUP], es
        mov [r_ss wrt DGROUP], ss
        mov ax, [bp+6]
        mov [r_ax wrt DGROUP], ax
        mov ax, [bp]
        mov [r_bp wrt DGROUP], ax
        mov ax, [bp-4]
        mov [r_ds wrt DGROUP], ax
        mov ax, [bp+12]
        mov [r_ip wrt DGROUP], ax
        mov ax, [bp+14]
        mov [r_cs wrt DGROUP], ax
        mov ax, [bp+16]
        mov [r_fl wrt DGROUP], ax
        lea ax, [bp+18]                 ; as it was before all this
        mov [r_sp wrt DGROUP], ax
        mov [n_sp wrt DGROUP], sp
        inc word [_busy wrt DGROUP]
        mov ax, ds
        mov es, ax
        mov ss, ax
        mov sp, [_private_sp wrt DGROUP]
        cld
        sti
        call far _fault_seen
        cli
        mov word [_busy wrt DGROUP], 0
        mov ss, [r_ss wrt DGROUP]
        or ax, ax
        jnz .goes_on

        mov sp, [n_sp wrt DGROUP]       ; passed on
        call registers
        mov es, [r_es wrt DGROUP]
        pop ds
        pop ax
        pop bp
        retf

.goes_on:
        mov sp, [r_sp wrt DGROUP]
        push word [r_fl wrt DGROUP]
        push word [r_cs wrt DGROUP]
        push word [r_ip wrt DGROUP]
        call registers
        cmp word [_is386 wrt DGROUP], 0
        je .seg
        cpu 386
        mov fs, [r_fs wrt DGROUP]
        mov gs, [r_gs wrt DGROUP]
        cpu 286
.seg:   mov es, [r_es wrt DGROUP]
        mov bp, [r_bp wrt DGROUP]
        push word [r_ds wrt DGROUP]
        mov ax, [r_ax wrt DGROUP]
        pop ds
        iret

registers:                              ; all but AX, BP (only their high words), segments
        cmp word [_is386 wrt DGROUP], 0
        je .low
        cpu 386
        mov eax, [r_ax wrt DGROUP]
        mov ebx, [r_bx wrt DGROUP]
        mov ecx, [r_cx wrt DGROUP]
        mov edx, [r_dx wrt DGROUP]
        mov esi, [r_si wrt DGROUP]
        mov edi, [r_di wrt DGROUP]
        mov ebp, [r_bp wrt DGROUP]
        ret
        cpu 286
.low:   mov bx, [r_bx wrt DGROUP]
        mov cx, [r_cx wrt DGROUP]
        mov dx, [r_dx wrt DGROUP]
        mov si, [r_si wrt DGROUP]
        mov di, [r_di wrt DGROUP]
        ret

; BOOL FAR PASCAL notify_callback(WORD id, DWORD data)
NOTIFY_CALLBACK:
        push bp
        mov bp, sp                      ; [bp+6] data, [bp+10] id
        push ds
        push es
        push si
        push di
        push bx
        push cx
        push dx
        mov ax, DGROUP
        mov ds, ax
        cmp word [bp+10], 13            ; NFY_LOGPARAMERROR
        jne .done
        cmp word [_busy wrt DGROUP], 0
        jne .done
        mov ax, ss
        cmp ax, DGROUP
        je .done
        les bx, [bp+6]                  ; its size, then the code, address, parameter
        mov ax, [es:bx+4]
        mov [_par_code wrt DGROUP], ax
        mov ax, [es:bx+6]
        mov [_par_address wrt DGROUP], ax
        mov ax, [es:bx+8]
        mov [_par_address+2 wrt DGROUP], ax
        mov ax, [es:bx+10]
        mov [_par_value wrt DGROUP], ax
        mov ax, [es:bx+12]
        mov [_par_value+2 wrt DGROUP], ax
        mov [_par_ss wrt DGROUP], ss
        mov [_par_bp wrt DGROUP], bp
        mov [n_sp wrt DGROUP], sp
        inc word [_busy wrt DGROUP]
        mov ax, ds
        mov es, ax
        mov ss, ax
        mov sp, [_private_sp wrt DGROUP]
        cld
        call far _parameter_seen
        mov ss, [_par_ss wrt DGROUP]
        mov sp, [n_sp wrt DGROUP]
        mov word [_busy wrt DGROUP], 0
.done:  pop dx
        pop cx
        pop bx
        pop di
        pop si
        pop es
        pop ds
        pop bp
        xor ax, ax                      ; for the others, too
        retf 6

; WORD __cdecl __far rights(WORD sel): 0, or 100h + the access byte (4000h: 32 bits)
_rights:
        push bp
        mov bp, sp
        xor ax, ax
        lar dx, [bp+6]
        jnz .none
        mov al, dh
        inc ah
        cmp word [_is386 wrt DGROUP], 0
        je .none
        cpu 386
        lar edx, [bp+6]
        test edx, 400000h
        jz .none
        or ah, 40h
        cpu 286
.none:  pop bp
        retf

; DWORD __cdecl __far limit(WORD sel)
_limit: push bp
        mov bp, sp
        xor ax, ax
        cwd
        cmp word [_is386 wrt DGROUP], 0
        je .small
        cpu 386
        push ecx
        xor ecx, ecx
        lsl ecx, [bp+6]
        mov ax, cx
        shr ecx, 16
        mov dx, cx
        pop ecx
        pop bp
        retf
        cpu 286
.small: lsl ax, [bp+6]
        pop bp
        retf
