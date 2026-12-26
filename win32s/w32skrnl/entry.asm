; entry.asm - 32-bit assembly glue for w16's W32SKRNL.DLL (win32s/w32skrnl/).
;
; Provides:
;   - _w32s_dll_entry       PE DLL entry point (DllMain, stdcall, ret 12)
;   - _w32s_exc_entry       Win32 fault entry registered with W32S.386 fn 01h
;   - _w32s_resume_context  Restores x86 CONTEXT and resumes execution
;   - _w32s_vxd_call_asm    Calls W32S.386 PM API through WIN32S16's thunk
;   - _w32s_fs_get / set    FS-relative TIB access (SEH chain at FS:[0])
;   - _w32s_get_cs/ds/es/fs/gs/ss
;   - _w32s_seh_call        Invokes an SEH handler preserving callee-saved regs
;   - _w32s_debug_break     INT 3
;   - _w32s_call_dllmain    Invokes a PE DLL's DllMain (stdcall, 3 args)
;   - _w32s_call_exe_entry  Invokes a PE EXE's entry point
;   - _w32s_interlocked_*   Atomic 32-bit operations
;
; Built with: nasm -f obj (32-bit flat OMF for OpenWatcom wlink PE DLL).

        bits 32
        cpu 386

segment _TEXT public align=16 class=CODE use32 flat
segment _DATA public align=16 class=DATA use32 flat
group DGROUP _DATA

segment _DATA

segment _TEXT

extern _w32s_dll_main
extern _w32s_fault_buf
extern _w32s_exc_dispatch

global _w32s_dll_entry
global _w32s_exc_entry
global _w32s_resume_context
global _w32s_vxd_call_asm
global _w32s_fs_get, _w32s_fs_set
global _w32s_get_cs, _w32s_get_ds, _w32s_get_es
global _w32s_get_fs, _w32s_get_gs, _w32s_get_ss
global _w32s_seh_call
global _w32s_debug_break
global _w32s_call_dllmain, _w32s_call_exe_entry
global _w32s_run_on_stack, _w32s_exit_jump
global _w32s_interlocked_inc, _w32s_interlocked_dec, _w32s_interlocked_xchg

; BOOL __stdcall w32s_dll_entry(HINSTANCE hinst, DWORD reason, LPVOID reserved)
_w32s_dll_entry:
        push ebp
        mov ebp, esp
        cld
        push dword [ebp+16]
        push dword [ebp+12]
        push dword [ebp+8]
        call _w32s_dll_main
        add esp, 12
        pop ebp
        ret 12

; Exception entry point registered in EDX of W32S.386 function 01h.
; Observed (ARCHITECTURE.md 12.20, win386/vxd/w32s.c to_win32s):
;   W32S.386 writes 120 bytes (30 dwords: vec, 0x6C-byte Client_Reg_Struc,
;   CR2, DR6) at w32s_fault_buf (registered in EBX of 01h) and redirects
;   EIP here with every other register as at the fault.
; We reload DS/ES from SS (flat data), copy the 120-byte fault buffer onto
; the current stack so nested faults cannot clobber it, and call C.
_w32s_exc_entry:
        cld
        mov ax, ss
        mov ds, ax
        mov es, ax
        sub esp, 120
        mov esi, _w32s_fault_buf
        mov edi, esp
        mov ecx, 30
        rep movsd
        push esp
        call _w32s_exc_dispatch
        add esp, 124
.hang:  jmp .hang

; void __cdecl w32s_resume_context(const struct w32_context *ctx)
; Restores GPRs, EFLAGS, ESP and EIP from *ctx and resumes execution.
; Never returns.
; CONTEXT offsets (w32skrnl.h):
;   0x9C Edi, 0xA0 Esi, 0xA4 Ebx, 0xA8 Edx, 0xAC Ecx, 0xB0 Eax,
;   0xB4 Ebp, 0xB8 Eip, 0xC0 EFlags, 0xC4 Esp
_w32s_resume_context:
        mov esi, [esp+4]                ; esi = ctx
        mov edi, [esi+0C4h]             ; target ESP
        sub edi, 16                     ; frame on target stack: edi, esi, eflags, eip
        mov eax, [esi+0B8h]             ; Eip
        mov [edi+12], eax
        mov eax, [esi+0C0h]             ; EFlags
        mov [edi+8], eax
        mov eax, [esi+0A0h]             ; Esi
        mov [edi+4], eax
        mov eax, [esi+09Ch]             ; Edi
        mov [edi+0], eax
        mov ebx, [esi+0A4h]             ; Ebx
        mov edx, [esi+0A8h]             ; Edx
        mov ecx, [esi+0ACh]             ; Ecx
        mov eax, [esi+0B0h]             ; Eax
        mov ebp, [esi+0B4h]             ; Ebp
        mov esp, edi
        pop edi
        pop esi
        popfd
        ret

; void __cdecl w32s_vxd_call_asm(u32 off, u32 sel, struct w32s_vxd_regs *r)
; Calls the VxD PM API bridge supplied by WIN32S16.DLL:
;   - if sel == 0: 32-bit flat __cdecl callback off(r)
;   - if sel != 0: 32-to-16 far call to sel:off with EAX..EDI loaded from *r,
;                  capturing returned EAX..EDI and EFLAGS back into *r.
; (UNVERIFIED: the exact 32-to-16 thunk protocol between W32SKRNL and WIN32S16.)
_w32s_vxd_call_asm:
        push ebp
        mov ebp, esp
        sub esp, 8                      ; [ebp-8]: fword far pointer (dd off, dw sel)
        push ebx
        push esi
        push edi
        push ds
        push es
        push fs
        push gs
        mov eax, [ebp+12]               ; sel
        test eax, eax
        jz .near32
        mov ecx, [ebp+8]                ; off
        mov [ebp-8], ecx
        mov [ebp-4], ax
        mov edi, [ebp+16]               ; r
        push ebp                        ; protect frame pointer across far call
        push edi                        ; save r across far call
        mov eax, [edi+0]
        mov ebx, [edi+4]
        mov ecx, [edi+8]
        mov edx, [edi+12]
        mov esi, [edi+16]
        mov edi, [edi+20]
        call far [ebp-8]
        pushfd
        push eax
        mov ax, ss
        mov ds, ax
        mov es, ax
        pop eax
        xchg edi, [esp+4]               ; edi = r, [esp+4] = returned edi
        mov [edi+0], eax
        mov [edi+4], ebx
        mov [edi+8], ecx
        mov [edi+12], edx
        mov [edi+16], esi
        pop dword [edi+24]              ; r->eflags
        pop dword [edi+20]              ; r->edi
        pop ebp
        jmp .done
.near32:
        ; WIN32S16's thunk32_vxd (w16's contract): a near call in the flat
        ; code with the device's registers in the registers, which come
        ; back changed (it saves and restores the frame with PUSHAD)
        mov edi, [ebp+16]               ; r
        push ebp
        push edi
        mov eax, [edi+0]
        mov ebx, [edi+4]
        mov ecx, [edi+8]
        mov edx, [edi+12]
        mov esi, [edi+16]
        mov edi, [edi+20]
        call dword [ebp+8]
        pushfd
        push edi
        mov edi, [esp+8]                ; r
        mov [edi+0], eax
        mov [edi+4], ebx
        mov [edi+8], ecx
        mov [edi+12], edx
        mov [edi+16], esi
        pop dword [edi+20]              ; r->edi
        pop dword [edi+24]              ; r->eflags
        pop edi
        pop ebp
.done:
        cld
        pop gs
        pop fs
        pop es
        pop ds
        pop edi
        pop esi
        pop ebx
        mov esp, ebp
        pop ebp
        ret

; u32 __cdecl w32s_fs_get(u32 off)
_w32s_fs_get:
        mov eax, [esp+4]
        mov eax, [fs:eax]
        ret

; void __cdecl w32s_fs_set(u32 off, u32 val)
_w32s_fs_set:
        mov eax, [esp+4]
        mov edx, [esp+8]
        mov [fs:eax], edx
        ret

_w32s_get_cs:
        xor eax, eax
        mov ax, cs
        ret

_w32s_get_ds:
        xor eax, eax
        mov ax, ds
        ret

_w32s_get_es:
        xor eax, eax
        mov ax, es
        ret

_w32s_get_fs:
        xor eax, eax
        mov ax, fs
        ret

_w32s_get_gs:
        xor eax, eax
        mov ax, gs
        ret

_w32s_get_ss:
        xor eax, eax
        mov ax, ss
        ret

; u32 __cdecl w32s_seh_call(fn, er, frame, ctx, dc)
; Invokes a __cdecl SEH handler, shielding W32SKRNL's callee-saved registers.
_w32s_seh_call:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        push dword [ebp+24]             ; dc
        push dword [ebp+20]             ; ctx
        push dword [ebp+16]             ; frame
        push dword [ebp+12]             ; er
        call dword [ebp+8]              ; fn
        add esp, 16
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

_w32s_debug_break:
        int 3
        ret

; u32 __cdecl w32s_call_dllmain(u32 entry, u32 hinst, u32 reason, u32 reserved)
_w32s_call_dllmain:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        push dword [ebp+20]             ; reserved
        push dword [ebp+16]             ; reason
        push dword [ebp+12]             ; hinst
        call dword [ebp+8]              ; DllMain (stdcall)
        lea esp, [ebp-12]               ; safe even if entry had wrong stack cleanup
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; u32 __cdecl w32s_call_exe_entry(u32 entry)
_w32s_call_exe_entry:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        call dword [ebp+8]
        lea esp, [ebp-12]
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; u32 __cdecl w32s_run_on_stack(u32 entry, u32 stack_top, u16 fs, u32 *frame)
; The program's entry on its own stack, FS its TIB's selector (0: kept).
; Its return value comes back; so does ExitProcess's code, through
; w32s_exit_jump, which is given what is put at *frame here. (Kept on the
; program's stack too, for the entry's own return: with one variable for
; all, two programs left through each other's frame.)
_w32s_run_on_stack:
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        push fs
        mov eax, [ebp + 20]
        mov [eax], esp
        mov eax, [ebp + 8]
        mov edx, [ebp + 12]
        mov ecx, [ebp + 16]
        and ecx, 0FFFFh
        jz .nofs
        mov fs, cx
.nofs:  mov [edx - 4], esp
        lea esp, [edx - 4]
        call eax
        mov esp, [esp]
.back:  pop fs
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret

; u32 __stdcall TlsAlloc(void): tls_alloc (file.c) with the caller's address
extern _tls_alloc@4
global _TlsAlloc@0
_TlsAlloc@0:
        push dword [esp]
        call _tls_alloc@4
        ret

; void __cdecl w32s_exit_jump(u32 code, u32 frame): back to
; w32s_run_on_stack's caller with EAX = code
_w32s_exit_jump:
        mov eax, [esp + 4]
        mov esp, [esp + 8]
        jmp _w32s_run_on_stack.back

; s32 __cdecl w32s_interlocked_inc(volatile s32 *p)
_w32s_interlocked_inc:
        mov edx, [esp+4]
        mov eax, [edx]
        inc eax
        mov [edx], eax
        ret

; s32 __cdecl w32s_interlocked_dec(volatile s32 *p)
_w32s_interlocked_dec:
        mov edx, [esp+4]
        mov eax, [edx]
        dec eax
        mov [edx], eax
        ret

; s32 __cdecl w32s_interlocked_xchg(volatile s32 *p, s32 v)
_w32s_interlocked_xchg:
        mov edx, [esp+4]
        mov eax, [esp+8]
        xchg [edx], eax
        ret

%ifdef W32SKRNL_APITRACE
; ---- the API trace (W32SKRNL_APITRACE builds): each import of the program
; goes through a stub "push index; jmp _w32s_api_trace_common", which logs
; the call (w32s_api_log), puts _w32s_api_ret in the caller's return
; address's place (the caller's kept on a shadow stack) and goes on to the
; function; _w32s_api_ret logs the result (w32s_api_logret) and returns to
; the caller ----
global _w32s_api_trace_common, _w32s_api_ret
extern _w32s_api_enter, _w32s_api_leave
extern _w32s_api_targets

segment _DATA
api_jmp     dd 0

segment _TEXT
; the caller's return address kept by w32s_api_enter in its process's own
; shadow stack (one for all mixed two programs' calls up: a task switch
; inside GetMessage returned one program into the other's code)
_w32s_api_trace_common:
        pushfd
        pushad
        mov eax, [esp + 36]             ; the index
        mov edx, [esp + 40]             ; the caller's return address
        push edx
        push eax
        call _w32s_api_enter
        add esp, 8
        mov dword [esp + 40], _w32s_api_ret
        mov eax, [esp + 36]
        shl eax, 2
        add eax, [_w32s_api_targets]
        mov eax, [eax]
        mov [api_jmp], eax
        popad
        popfd
        lea esp, [esp + 4]              ; the index off
        jmp [api_jmp]

_w32s_api_ret:
        push eax                        ; (the place for the caller's address)
        pushfd
        pushad
        push eax
        call _w32s_api_leave            ; the caller's address back
        add esp, 4
        mov [esp + 36], eax
        popad
        popfd
        ret
%endif
