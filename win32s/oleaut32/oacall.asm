; oacall.asm - w16's OLEAUT32 (ARCHITECTURE.md 12.23a): a call to a Win32
; object's method with an argument list made at run time (invoke.c's
; native ITypeInfo::Invoke).
;   u32 __cdecl oa_call(void *fn, const u32 *args, u32 n, u32 *edx_out,
;                       double *st0_out)
; pushes args[n-1] .. args[0] (args[0], the object, last), calls fn
; (__stdcall: it removes them; ESP is put back anyway), and gives EAX,
; EDX into *edx_out and, with st0_out, ST0 there (a float result).
; Built with nasm -f obj.

        bits 32
        cpu 386

segment _TEXT public align=16 class=CODE use32 flat
segment _TEXT

global _oa_call
_oa_call:
        push ebp
        mov ebp, esp
        push esi
        push edi
        push ebx
        mov ecx, [ebp + 16]             ; n
        mov esi, [ebp + 12]             ; args
        jecxz .call
        lea esi, [esi + ecx * 4 - 4]
.push:  push dword [esi]
        sub esi, 4
        dec ecx
        jnz .push
.call:  call [ebp + 8]
        mov ecx, [ebp + 20]
        test ecx, ecx
        jz .no_edx
        mov [ecx], edx
.no_edx:
        mov ecx, [ebp + 24]
        test ecx, ecx
        jz .no_st
        fstp qword [ecx]
.no_st: lea esp, [ebp - 12]
        pop ebx
        pop edi
        pop esi
        pop ebp
        ret
