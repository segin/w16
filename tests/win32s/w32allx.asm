; w32allx.asm - W32ALL.EXE's assembler part (tests/win32s/w32all.c): a call
; of a stdcall function with given arguments under an exception
; frame of its own on FS:[0] (as w32mx.asm's run_guarded), and a byte out
; to QEMU's debug console (port E9h).
        bits 32
        cpu 386

; (as w32mx.asm's: 32-bit flat segments of the compiler's names; a plain
; "segment _TEXT" is a 16-bit segment of its own in NASM's OMF output,
; and every call through call_args ended the probe)
segment _TEXT public align=16 class=CODE use32 flat
segment _DATA public align=16 class=DATA use32 flat

segment _DATA
global _x_esp, _x_ebp, _x_resume
_x_esp:         dd 0
_x_ebp:         dd 0
_x_resume:      dd 0

segment _TEXT
extern _handler

; DWORD __cdecl call_args(void *f, DWORD nbytes, DWORD *args): f with the
; nbytes / 4 arguments args holds; an exception the handler takes resumes
; at .done
global _call_args
_call_args:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        push dword _handler
        push dword [fs:0]
        mov [fs:0], esp
        mov [_x_esp], esp
        mov [_x_ebp], ebp
        mov dword [_x_resume], .done
        mov ecx, [ebp+12]
        shr ecx, 2
        jz .call
        mov esi, [ebp+16]
.push:  push dword [esi+ecx*4-4]        ; (the last first)
        loop .push
.call:  call [ebp+8]
.done:  mov esp, [_x_esp]
        mov ebp, [_x_ebp]
        pop dword [fs:0]
        add esp, 4
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

;  DWORD __cdecl call_plain(void *f, DWORD nbytes, DWORD *args): the same
; without the exception frame ([w32all] seh=0)
global _call_plain
_call_plain:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        mov ecx, [ebp+12]
        shr ecx, 2
        jz .call
        mov esi, [ebp+16]
.push:  push dword [esi+ecx*4-4]
        loop .push
.call:  call [ebp+8]
        lea esp, [ebp-12]
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; void __cdecl con_out(int c)
global _con_out
_con_out:
        mov al, [esp+4]
        out 0E9h, al
        ret
