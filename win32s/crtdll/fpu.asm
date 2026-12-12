; fpu.asm - w16's CRTDLL (ARCHITECTURE.md 12.23a): what needs the x87 or
; the stack as it is: the maths functions' cores (cdecl, a double result
; in ST0 as Microsoft's are), the _CI forms (the compiler's intrinsics:
; their arguments already on the FPU stack, ST0 then ST1), _ftol (ST0 to
; EDX:EAX, truncated), the control and status words, and _setjmp and
; longjmp (EBP, EBX, EDI, ESI, ESP and the return address, Microsoft's
; jmp_buf's first six DWORDs).
; Built with nasm -f obj.

        bits 32
        cpu 686

segment _TEXT public align=16 class=CODE use32 flat
segment _TEXT

; ---- one argument: [esp+4] a double ----

%macro ONE 2
global %1
%1:
        fld qword [esp + 4]
        %2
        ret
%endmacro

; sqrt(x)
ONE _crt_fsqrt, fsqrt
; fabs(x)
ONE _crt_fabs, fabs
; sin, cos, tan: fsin/fcos/fptan reduce |x| < 2^63
ONE _crt_fsin, fsin
ONE _crt_fcos, fcos
global _crt_ftan
_crt_ftan:
        fld qword [esp + 4]
        fptan
        fstp st0                        ; (fptan pushes a 1)
        ret

; atan2(y, x): [esp+4] y, [esp+12] x
global _crt_fatan2
_crt_fatan2:
        fld qword [esp + 4]
        fld qword [esp + 12]
        fpatan                          ; atan(st1 / st0)
        ret

; ln(x) = ln2 * log2(x); log10(x) = log10(2) * log2(x)
global _crt_fln
_crt_fln:
        fldln2
        fld qword [esp + 4]
        fyl2x
        ret
global _crt_flog10
_crt_flog10:
        fldlg2
        fld qword [esp + 4]
        fyl2x
        ret

; 2^x for any x (the integer part by fscale, the fraction by f2xm1)
two_x:                                  ; st0 = x -> st0 = 2^x
        fld st0
        frndint                         ; (round to nearest)
        fsub st1, st0                   ; st1 = frac (|frac| <= 0.5)
        fxch st1
        f2xm1
        fld1
        faddp st1, st0                  ; 2^frac
        fscale                          ; * 2^int
        fstp st1
        ret

; exp(x) = 2^(x * log2 e)
global _crt_fexp
_crt_fexp:
        fld qword [esp + 4]
        fldl2e
        fmulp st1, st0
        call two_x
        ret

; y * log2(x), then 2^ that: pow for x > 0
global _crt_fpowpos
_crt_fpowpos:
        fld qword [esp + 12]            ; y
        fld qword [esp + 4]             ; x
        fyl2x
        call two_x
        ret

; fmod(x, y): fprem until done (the sign of x)
global _crt_ffmod
_crt_ffmod:
        fld qword [esp + 12]            ; y
        fld qword [esp + 4]             ; x
.again: fprem
        fnstsw ax
        sahf
        jp .again
        fstp st1
        ret

; floor, ceil: round with the control word's rounding set down or up
round_with:                             ; ax: the rounding bits (0400h down, 0800h up, 0C00h chop)
        sub esp, 4
        fnstcw [esp]
        mov cx, [esp]
        and cx, 0F3FFh
        or cx, ax
        mov [esp + 2], cx
        fldcw [esp + 2]
        fld qword [esp + 8]
        frndint
        fldcw [esp]
        add esp, 4
        ret
global _crt_ffloor
_crt_ffloor:
        mov ax, 0400h
        jmp round_with
global _crt_fceil
_crt_fceil:
        mov ax, 0800h
        jmp round_with
global _crt_ftrunc
_crt_ftrunc:
        mov ax, 0C00h
        jmp round_with

; x * 2^n: [esp+4] x, [esp+12] n (an int)
global _crt_fscale
_crt_fscale:
        fild dword [esp + 12]
        fld qword [esp + 4]
        fscale
        fstp st1
        ret

; the exponent and mantissa: [esp+4] x; st0 = the mantissa (1 <= |m| < 2),
; [esp+12] (an int *) the exponent (fxtract)
global _crt_fxtract
_crt_fxtract:
        fld qword [esp + 4]
        fxtract                         ; st0 = significand, st1 = exponent
        mov eax, [esp + 12]
        fxch st1
        fistp dword [eax]
        ret

; ---- the _CI forms: arguments on the FPU stack, the result in ST0 ----

global __CIsqrt
__CIsqrt:
        fsqrt
        ret
global __CIsin
__CIsin:
        fsin
        ret
global __CIcos
__CIcos:
        fcos
        ret
global __CItan
__CItan:
        fptan
        fstp st0
        ret
global __CIatan
__CIatan:
        fld1
        fpatan
        ret
global __CIatan2
__CIatan2:                              ; st1 = y, st0 = x
        fpatan
        ret
global __CIlog
__CIlog:
        fldln2
        fxch st1
        fyl2x
        ret
global __CIlog10
__CIlog10:
        fldlg2
        fxch st1
        fyl2x
        ret
global __CIexp
__CIexp:
        fldl2e
        fmulp st1, st0
        call two_x
        ret
global __CIfmod
__CIfmod:                               ; st1 = x, st0 = y
        fxch st1
.again: fprem
        fnstsw ax
        sahf
        jp .again
        fstp st1
        ret

; the rest of the _CI forms through the C functions: the argument stored
; and passed on the stack
%macro CIC 1
extern _%1
global __CI%1
__CI%1:
        sub esp, 8
        fstp qword [esp]
        call _%1
        add esp, 8
        ret
%endmacro
CIC asin
CIC acos
CIC sinh
CIC cosh
CIC tanh

extern _pow
global __CIpow
__CIpow:                                ; st1 = x, st0 = y
        sub esp, 16
        fstp qword [esp + 8]
        fstp qword [esp]
        call _pow
        add esp, 16
        ret

; ---- _ftol: ST0 to EDX:EAX, truncated, popped ----
global __ftol
__ftol:
        sub esp, 12
        fnstcw [esp]
        mov ax, [esp]
        or ah, 0Ch                      ; chop
        mov [esp + 2], ax
        fldcw [esp + 2]
        fistp qword [esp + 4]
        fldcw [esp]
        mov eax, [esp + 4]
        mov edx, [esp + 8]
        add esp, 12
        ret

; ---- the control and status words ----

global _crt_getcw
_crt_getcw:
        push eax
        fnstcw [esp]
        pop eax
        and eax, 0FFFFh
        ret
global _crt_setcw
_crt_setcw:
        fldcw [esp + 4]
        ret
global _crt_getsw
_crt_getsw:
        fnstsw ax
        and eax, 0FFFFh
        ret
global _crt_clearsw
_crt_clearsw:
        fnstsw ax
        fnclex
        and eax, 0FFFFh
        ret
global _crt_finit
_crt_finit:
        fninit
        ret

; a 64-bit integer [esp+4] (lo, hi) times 10^[esp+12] (an int), in the
; FPU's 64-bit precision, as a double (strtod's conversion)
global _crt_fild_pow10
_crt_fild_pow10:
        push ebp
        mov ebp, esp
        sub esp, 16                     ; [esp] the control word, [esp+2] ours, [esp+8] the result
        fnstcw [esp]
        mov ax, [esp]
        and ax, 0F0FFh
        or ax, 0300h                    ; 64-bit precision, round to nearest
        mov [esp + 2], ax
        fldcw [esp + 2]
        fild qword [ebp + 8]
        mov ecx, [ebp + 16]
        or ecx, ecx
        jz .done
        ; 10^|n| = 2^(|n| log2 10), then * or /
        mov eax, ecx
        cdq
        xor eax, edx
        sub eax, edx                    ; |n| (ECX keeps n's sign)
        push eax
        fild dword [esp]
        add esp, 4
        fldl2t
        fmulp st1, st0
        call two_x
        or ecx, ecx
        js .div
        fmulp st1, st0
        jmp .done
.div:   fdivp st1, st0
.done:  fstp qword [esp + 8]            ; (to double, rounding once)
        fld qword [esp + 8]
        fldcw [esp]
        mov esp, ebp
        pop ebp
        ret

; ---- _setjmp and longjmp ----
; jmp_buf: [0] EBP, [4] EBX, [8] EDI, [12] ESI, [16] ESP, [20] the return
; address, [24] the SEH registration (FS:0)
global __setjmp
__setjmp:
        mov edx, [esp + 4]
        mov [edx], ebp
        mov [edx + 4], ebx
        mov [edx + 8], edi
        mov [edx + 12], esi
        lea eax, [esp + 4]
        mov [edx + 16], eax
        mov eax, [esp]
        mov [edx + 20], eax
        mov eax, [fs:0]
        mov [edx + 24], eax
        xor eax, eax
        ret

extern _crt_unwind_to
global _longjmp
_longjmp:
        mov edx, [esp + 4]
        ; the SEH frames above the setjmp's unwound first
        push edx
        push dword [edx + 24]
        call _crt_unwind_to
        add esp, 4
        pop edx
        mov eax, [esp + 8]
        or eax, eax
        jnz .v
        inc eax
.v:     mov ebp, [edx]
        mov ebx, [edx + 4]
        mov edi, [edx + 8]
        mov esi, [edx + 12]
        mov esp, [edx + 16]
        jmp dword [edx + 20]

; ---- structured exception handling's pieces (except.c) ----

; crt_call_ebp(fn, ebp): fn called with EBP the frame's (a filter, a
; __finally block); its EAX back
global _crt_call_ebp
_crt_call_ebp:
        push ebp
        push ebx
        push esi
        push edi
        mov eax, [esp + 20]
        mov ebp, [esp + 24]
        call eax
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; crt_jump_ebp(fn, ebp): into an __except block (it puts ESP back from
; its frame itself), never back
global _crt_jump_ebp
_crt_jump_ebp:
        mov eax, [esp + 4]
        mov ebp, [esp + 8]
        jmp eax

; _global_unwind2(frame): the frames above it unwound (RtlUnwind to it)
extern _RtlUnwind@16
global __global_unwind2
__global_unwind2:
        push ebp
        push ebx
        push esi
        push edi
        push 0
        push 0
        push .back
        push dword [esp + 32]
        call _RtlUnwind@16
.back:  pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; crt_unwind_to(frame): as _global_unwind2, unless it is already the head
global _crt_unwind_to
_crt_unwind_to:
        mov eax, [esp + 4]
        cmp eax, [fs:0]
        je .done
        push ebp
        push ebx
        push esi
        push edi
        push 0
        push 0
        push .done2
        push eax
        call _RtlUnwind@16
.done2: pop edi
        pop esi
        pop ebx
        pop ebp
.done:  ret
