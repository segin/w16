; entry.asm - w16's WIN32S16.DLL: library entry, WEP, W32S.386 PM API
; calls, DPMI descriptor helpers, 32-bit flat memory access, and the
; 16-bit <-> 32-bit transition stubs (ARCHITECTURE.md 12.20, 12.23).
;
; Everything in ENTRY_TEXT is FIXED PRELOAD so its linear base (used by the
; 32-bit flat CS selector to reach the USE32 transition stubs) never moves.
; The USE32 block inside ENTRY_TEXT contains no link-time relocations; at
; startup w32s16_init writes the runtime selectors and offsets into
; thunk32_info through a temporary CS-to-DS alias.

        bits 16
        cpu 386

segment ENTRY_TEXT public align=16 class=CODE use16
segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS  use16
group DGROUP _NULL _DATA CONST CONST2 _BSS

segment _NULL
        times 16 db 0                   ; KERNEL's per-DGROUP instance data

extern LOCALINIT                        ; KERNEL.4
extern K_GETEXEPTR                      ; KERNEL.133 (imported in win32s16.lnk)

extern _w32s16_init                     ; int   __cdecl __far w32s16_init(WORD hinst)
extern _w32s16_shutdown                 ; void  __cdecl __far w32s16_shutdown(void)
extern _w32s_stk16_enter                ; WORD  __cdecl __far w32s_stk16_enter(DWORD esp32, WORD FAR *sp_out)
extern _w32s_stk16_leave                ; void  __cdecl __far w32s_stk16_leave(WORD sel)
extern _w32s_vxd_dispatch               ; void  __cdecl __far w32s_vxd_dispatch(W32S_REGS FAR *frame)
extern _w32s_api16_dispatch             ; void  __cdecl __far w32s_api16_dispatch(W32S_REGS FAR *frame)
extern _w32s_cb16_dispatch              ; DWORD __cdecl __far w32s_cb16_dispatch(void FAR *node, WORD FAR *args, WORD FAR *nbytes)

segment _DATA
global _w32s_ahincr, _w32s_flat_cs, _w32s_flat_ds, _w32s_vxd_entry
global _w32s_tramp32_ptr, _w32s_thunk32_ret_ptr

_w32s_ahincr            dw 8            ; huge-block selector step (updated at init)
_w32s_flat_cs           dw 0            ; 32-bit flat CS (C0FAh, base FFFF0000h)
_w32s_flat_ds           dw 0            ; 32-bit flat DS (C0F2h, base FFFF0000h)
_w32s_vxd_entry         dd 0            ; W32S.386 PM API far pointer (INT 2Fh 1684h)
_w32s_tramp32_ptr:
                        dd 0            ; Win32 offset of tramp32_call
                        dw 0            ; flat_cs
_w32s_thunk32_ret_ptr:
                        dd 0            ; Win32 offset of thunk32_ret
                        dw 0            ; flat_cs

segment _BSS
; Scratch 16-bit stack used ONLY during the brief non-reentrant
; w32s_stk16_enter / w32s_stk16_leave calls (never held across any
; Windows API call or 32-bit callback).
boot_stk16              resb 1024
boot_stk16_top:

segment ENTRY_TEXT

; ---------------------------------------------------------------------------
; DLL entry point. KERNEL calls it once on load with DS = DGROUP,
; DI = hInstance, CX = local heap size from NE header.
global w32s16_libentry
w32s16_libentry:
        push ds
        push si
        push di
        push es
        jcxz .noheap
        push ds
        push word 0
        push cx
        call far LOCALINIT
        or ax, ax
        jz .done
.noheap:
        push di
        call far _w32s16_init
        add sp, 2
.done:
        pop es
        pop di
        pop si
        pop ds
        retf

; WEP (ordinal 1, resident)
global WEP
WEP:
        push ds
        push es
        push si
        push di
        mov ax, DGROUP
        mov ds, ax
        call far _w32s16_shutdown
        pop di
        pop si
        pop es
        pop ds
        mov ax, 1
        retf 2

; ---------------------------------------------------------------------------
; Ordinal 2: WIN32S.EXE's task starts here (its start.asm jumps here with
; the registers KERNEL starts a task with; ARCHITECTURE.md 12.21). The
; task's own InitTask, then w32s16_task (ops16.c), which never returns.
extern K_INITTASK
extern _w32s16_task
global WIN32S16_TASK
WIN32S16_TASK:
        xor bp, bp
        call far K_INITTASK
        or ax, ax
        jz .fail
        push dx                         ; nCmdShow
        push es                         ; the command line, ES:BX
        push bx
        push es                         ; the PDB
        push di                         ; the instance
        call far _w32s16_task
.fail:  mov ax, 4CFFh
        int 21h

; ---------------------------------------------------------------------------
; int w32s_int21(W32S_DOSREGS FAR *r): INT 21h with AX BX CX DX SI DI DS ES
; from *r (words at 0, 2, ... 14), the results stored back, the flags at
; 16; returns the carry (1: an error, AX its code)
global _w32s_int21
_w32s_int21:
        push bp
        mov bp, sp
        push si
        push di
        push ds
        push es
        lds bx, [bp + 6]                ; the structure
        push ds
        push bx
        mov ax, [bx + 12]               ; its DS
        push ax
        mov ax, [bx + 14]               ; ES
        mov es, ax
        mov ax, [bx + 0]
        mov cx, [bx + 4]
        mov dx, [bx + 6]
        mov si, [bx + 8]
        mov di, [bx + 10]
        mov bx, [bx + 2]
        pop ds
        int 21h
        pushf
        push ds
        push bx
        mov bp, sp
        lds bx, [bp + 6]                ; (the structure, saved above)
        mov [bx + 0], ax
        pop ax
        mov [bx + 2], ax                ; BX
        mov [bx + 4], cx
        mov [bx + 6], dx
        mov [bx + 8], si
        mov [bx + 10], di
        pop ax
        mov [bx + 12], ax               ; DS
        mov ax, es
        mov [bx + 14], ax
        pop ax
        mov [bx + 16], ax               ; flags
        add sp, 4
        and ax, 1
        pop es
        pop ds
        pop di
        pop si
        pop bp
        retf

; ---------------------------------------------------------------------------
; Segment-register readers
global _w32s_cur_cs, _w32s_cur_ds, _w32s_cur_ss
_w32s_cur_cs:
        mov ax, cs
        retf
_w32s_cur_ds:
        mov ax, ds
        retf
_w32s_cur_ss:
        mov ax, ss
        retf

; ---------------------------------------------------------------------------
; DWORD w32s_find_vxd(void): INT 2Fh AX=1684h BX=002Dh (W32S.386 PM API).
; Returns ES:DI in DX:AX (0 if not loaded).
global _w32s_find_vxd
_w32s_find_vxd:
        push es
        push di
        push bx
        xor ax, ax
        mov es, ax
        xor di, di
        mov ax, 1684h
        mov bx, 002Dh                   ; W32S device ID (ARCHITECTURE.md 12.20)
        int 2Fh
        mov dx, es
        mov ax, di
        pop bx
        pop di
        pop es
        retf

; ---------------------------------------------------------------------------
; int w32s_timer(DWORD FAR *out): the timer device's 1.19 MHz clocks since
; Windows started (VTD's API, INT 2Fh 1684h BX=5, function 0100h) in out[0]
; and out[1] (high). 1, or 0 without it
global _w32s_timer
_w32s_timer:
        push bp
        mov bp, sp
        sub sp, 4
        push es
        push di
        push bx
        xor di, di
        mov es, di
        mov ax, 1684h
        mov bx, 5
        int 2Fh
        mov [bp - 4], di
        mov [bp - 2], es
        mov ax, es
        or ax, di
        jz .ret
        mov ax, 0100h
        call far [bp - 4]
        mov cx, 0
        jc .no
        les bx, [bp + 6]
        mov [es:bx], eax
        mov [es:bx + 4], edx
        inc cx
.no:    mov ax, cx
.ret:   pop bx
        pop di
        pop es
        mov sp, bp
        pop bp
        retf

; ---------------------------------------------------------------------------
; int w32s_call_vxd(W32S_REGS FAR *r): call the W32S.386 PM API with all
; 32-bit general registers from *r and store the returned registers and
; EFLAGS back into *r. Returns 1 if carry clear, 0 if carry set or no VxD.
global _w32s_call_vxd
_w32s_call_vxd:
        push bp
        mov bp, sp
        push ds
        push es
        push ebx
        push esi
        push edi
        mov ax, DGROUP
        mov ds, ax
        cmp word [_w32s_vxd_entry + 2 wrt DGROUP], 0
        jne .have
        xor ax, ax
        jmp .ret
.have:
        les bx, [bp + 6]                ; ES:BX -> W32S_REGS
        push es
        push bx
        mov edi, [es:bx + 0]
        mov esi, [es:bx + 4]
        mov edx, [es:bx + 20]
        mov ecx, [es:bx + 24]
        mov eax, [es:bx + 28]
        mov ebx, [es:bx + 16]
        clc
        call far [_w32s_vxd_entry wrt DGROUP]
        pushfd
        push ebx
        push es
        push bp
        mov bp, sp
        ; [bp+0]=saved_bp, [bp+2]=es, [bp+4]=ebx, [bp+8]=eflags, [bp+12]=r
        les bx, [bp + 12]
        mov [es:bx + 0], edi
        mov [es:bx + 4], esi
        mov [es:bx + 20], edx
        mov [es:bx + 24], ecx
        mov [es:bx + 28], eax
        mov eax, [bp + 4]
        mov [es:bx + 16], eax
        mov eax, [bp + 8]
        mov [es:bx + 32], eax
        and ax, 1
        xor ax, 1                       ; 1 if CF clear, 0 if CF set
        pop bp
        add sp, 14                      ; drop es(2)+ebx(4)+eflags(4)+r(4)
.ret:
        pop edi
        pop esi
        pop ebx
        pop es
        pop ds
        pop bp
        retf

; ---------------------------------------------------------------------------
; WORD w32s_get_tdb_name_asm(WORD hInst, char FAR *out9):
; Observed (TK43, ARCHITECTURE.md 12.20): GetExePtr(hInst) leaves the task's
; TDB selector in ES, and WIN32S16 reads the 8-byte module name at ES:00F2h.
; Returns GetExePtr's hModule (AX) and writes NUL-terminated name to out9.
global _w32s_get_tdb_name_asm
_w32s_get_tdb_name_asm:
        push bp
        mov bp, sp
        push ds
        push es
        push si
        push di
        push bx
        push word [bp + 6]              ; hInst
        call far K_GETEXEPTR            ; AX = hModule, ES = TDB (or 0)
        mov dx, es                      ; DX = TDB candidate
        les di, [bp + 8]                ; ES:DI -> out9
        mov byte [es:di], 0
        or dx, dx
        jz .done
        verr dx
        jnz .done
        movzx ecx, dx
        lsl ecx, ecx
        jnz .done
        cmp ecx, 00FBh                  ; must cover TDB_NAME (F2h..F9h) & 'TD' (FAh)
        jb .done
        mov ds, dx
        cmp word [00FAh], 4454h         ; "TD" signature (kernel/task.c)
        jne .done
        mov si, 00F2h                   ; TDB_NAME (8 bytes)
        mov cx, 8
        cld
        rep movsb
        mov byte [es:di], 0
.done:
        pop bx
        pop di
        pop si
        pop es
        pop ds
        pop bp
        retf

; ---------------------------------------------------------------------------
; DPMI 000Ch / 000Bh descriptor helpers (16-bit DPMI client: ES:DI -> 8 bytes)
global _w32s_dpmi_set_desc, _w32s_dpmi_get_desc
_w32s_dpmi_set_desc:
        push bp
        mov bp, sp
        push es
        push di
        push bx
        mov bx, [bp + 6]
        les di, [bp + 8]
        movzx edi, di
        mov ax, 000Ch
        int 31h
        sbb ax, ax
        inc ax
        pop bx
        pop di
        pop es
        pop bp
        retf

_w32s_dpmi_get_desc:
        push bp
        mov bp, sp
        push es
        push di
        push bx
        mov bx, [bp + 6]
        les di, [bp + 8]
        movzx edi, di
        mov ax, 000Bh
        int 31h
        sbb ax, ax
        inc ax
        pop bx
        pop di
        pop es
        pop bp
        retf

; DWORD w32s_lsl32(WORD sel): 32-bit LSL, 0 if invalid.
global _w32s_lsl32
_w32s_lsl32:
        push bp
        mov bp, sp
        movzx eax, word [bp + 6]
        lsl eax, eax
        jz .ok
        xor eax, eax
.ok:    mov edx, eax
        shr edx, 16
        pop bp
        retf

; ---------------------------------------------------------------------------
; Flat Win32 memory copy helpers (through the 32-bit flat data selector)
; void w32s_flat_read(WORD flat_ds, DWORD w32_addr, void FAR *dst, WORD len)
global _w32s_flat_read, _w32s_flat_write
_w32s_flat_read:
        push bp
        mov bp, sp
        push ds
        push es
        push esi
        push edi
        push ecx
        movzx ecx, word [bp + 16]       ; len
        jcxz .done
        mov esi, [bp + 8]               ; w32_addr
        les di, [bp + 12]               ; dst
        movzx edi, di
        mov ds, [bp + 6]                ; flat_ds
        cld
        a32 rep movsb
.done:
        pop ecx
        pop edi
        pop esi
        pop es
        pop ds
        pop bp
        retf

; void w32s_flat_write(WORD flat_ds, DWORD w32_addr, const void FAR *src, WORD len)
_w32s_flat_write:
        push bp
        mov bp, sp
        push ds
        push es
        push esi
        push edi
        push ecx
        movzx ecx, word [bp + 16]       ; len
        jcxz .done
        mov edi, [bp + 8]               ; w32_addr
        lds si, [bp + 12]               ; src
        movzx esi, si
        mov es, [bp + 6]                ; flat_ds
        cld
        a32 rep movsb
.done:
        pop ecx
        pop edi
        pop esi
        pop es
        pop ds
        pop bp
        retf

; ---------------------------------------------------------------------------
; DWORD w32s_invoke16_asm(DWORD target16, const WORD FAR *args,
;                         WORD nwords, WORD flags, WORD FAR *out_es)
; Pushes args[0..nwords-1] onto the current 16-bit stack, executes a far call
; to target16, captures DX:AX and ES, and puts SP back as it was before the
; arguments whatever the convention (flags & 1, cdecl, no longer matters
; here: a Pascal callee that pops the wrong count is survived too).
global _w32s_invoke16_asm
_w32s_invoke16_asm:
        push bp
        mov bp, sp
        push ds
        push es
        push si
        push di
        push bx
        mov di, sp                      ; save SP before pushing args
        mov cx, [bp + 14]               ; nwords
        jcxz .call
        les bx, [bp + 10]               ; ES:BX -> args[]
        xor si, si
.push_loop:
        push word [es:bx + si]
        add si, 2
        loop .push_loop
.call:
        call far [bp + 6]               ; call target16 (Pascal callee pops args)
        mov cx, es                      ; capture ES (e.g. GetExePtr's TDB)
        mov sp, di                      ; the arguments gone: C (the caller
                                        ; pops them) and a Pascal callee
                                        ; that popped too few or too many
                                        ; (Win32s 1.30c lives through a
                                        ; UTInit of the wrong size:
                                        ; tests/win32s/w32ut.c)
        cmp word [bp + 20], 0           ; out_es selector != 0?
        je .no_es
        les bx, [bp + 18]
        mov [es:bx], cx
.no_es:
        pop bx
        pop di
        pop si
        pop es
        pop ds
        pop bp
        retf

; ---------------------------------------------------------------------------
; DWORD w32s_call32_asm(DWORD target32, DWORD esp32,
;                       const DWORD FAR *args, WORD nargs, WORD teb_fs)
; Reentrant 16-bit -> 32-bit call transition. Saves 16-bit SS:SP and return
; target in a 20-byte frame on the 32-bit stack, copies nargs dwords below it,
; switches SS:ESP to flat_ds and jumps to tramp32_call in USE32 mode.
global _w32s_call32_asm
_w32s_call32_asm:
        push bp
        mov bp, sp
        push ds
        push es
        push fs
        push gs
        push ebx
        push esi
        push edi
        mov ax, DGROUP
        mov ds, ax
        mov si, [_w32s_flat_ds wrt DGROUP]
        or si, si
        jz call32_ret16.fail
        cmp word [_w32s_flat_cs wrt DGROUP], 0
        jz call32_ret16.fail

        ; Reserve 20-byte save frame at [esp32 - 20] through ES = flat_ds
        mov es, si
        mov edi, [bp + 10]              ; esp32
        sub edi, 20                     ; EDI = save_frame_esp32
        xor eax, eax
        mov ax, ss
        mov [es:edi + 0], eax           ; saved 16-bit SS
        mov ax, sp
        mov [es:edi + 4], eax           ; saved 16-bit SP
        mov ax, ds
        mov [es:edi + 8], eax           ; saved DGROUP
        mov ax, call32_ret16
        mov [es:edi + 12], eax          ; return 16-bit IP (16-bit OMF fixup)
        mov ax, cs
        mov [es:edi + 16], eax          ; return 16-bit CS
        mov ebx, edi                    ; EBX = save_frame_esp32 (will become EBP)

        ; Copy nargs dwords right below the save frame
        movzx ecx, word [bp + 18]       ; nargs
        shl ecx, 2                      ; nbytes = nargs * 4
        sub edi, ecx                    ; EDI = new_esp32
        mov edx, edi                    ; EDX = new_esp32
        or ecx, ecx
        jz .noargs
        push ds
        lds si, [bp + 14]               ; args
        movzx esi, si
        cld
        a32 rep movsb
        pop ds
.noargs:
        mov eax, [bp + 6]               ; target32
        mov cx, [bp + 20]               ; teb_fs (0: keep current FS)
        mov si, [_w32s_flat_ds wrt DGROUP]
        mov ebp, ebx                    ; EBP = save_frame_esp32
        mov ss, si                      ; atomic stack switch to 32-bit stack
        mov esp, edx
        or cx, cx
        jz .nofs
        mov fs, cx
.nofs:
        jmp dword far [_w32s_tramp32_ptr wrt DGROUP]

call32_ret16:
        ; Entered from tramp32_call via USE32 RETF:
        ; CS = ENTRY_TEXT (USE16), DS = DGROUP, SS = flat_ds,
        ; EBP = save_frame_esp32, EAX = 32-bit return value.
        mov bx, [ebp + 0]               ; saved 16-bit SS (SS:EBP)
        movzx ecx, word [ebp + 4]       ; saved 16-bit SP
        mov ss, bx                      ; atomic stack switch back to 16-bit
        mov esp, ecx
        mov edx, eax
        shr edx, 16                     ; DX:AX = 32-bit return value
        jmp .done
.fail:
        xor ax, ax
        xor dx, dx
.done:
        pop edi
        pop esi
        pop ebx
        pop gs
        pop fs
        pop es
        pop ds
        pop bp
        retf

; ---------------------------------------------------------------------------
; USE32 transition stubs in ENTRY_TEXT (reached via flat_cs at linear + 10000h).
; ZERO link-time relocations inside this bits-32 section!
        align 4
thunk32_info:
        dd 0                            ; +00: cs16 (ENTRY_TEXT)
        dd 0                            ; +04: dgroup16 (DGROUP)
        dd 0                            ; +08: offset of thunk16_vxd
        dd 0                            ; +12: offset of thunk16_api
        dd 0                            ; +16: flat_cs
        dd 0                            ; +20: flat_ds

        bits 32
        align 4
tramp32_call:
        mov cx, ss
        mov ds, cx
        mov es, cx
        call eax                        ; call 32-bit target (stdcall or cdecl)
        mov esp, ebp                    ; unwind cdecl args if any
        mov cx, [ebp + 8]               ; saved DGROUP
        mov ds, cx
        push dword [ebp + 16]           ; ret16_cs
        push dword [ebp + 12]           ; ret16_ip
        retf

        align 4
; 32-bit -> W32S.386 PM API thunk (preserves/returns all 32-bit regs + EFLAGS)
thunk32_vxd:
        push fs                         ; (the program's TIB: 16-bit code may
                                        ; leave FS 0; thunk32_ret takes it back)
        pushfd
        pushad
        call .pic
.pic:   pop ebp
        sub ebp, (.pic - thunk32_info)
        mov edx, esp                    ; Win32 ESP -> W32S_REGS frame
        mov eax, [cs:ebp + 4]           ; dgroup16
        mov ds, ax
        push dword [cs:ebp + 0]         ; cs16
        push dword [cs:ebp + 8]         ; thunk16_vxd
        retf

        align 4
; 32-bit -> 16-bit Windows API thunk (EDX = Win32 ptr to W32S_CALL16)
thunk32_api16:
        push fs
        pushfd
        pushad
        call .pic
.pic:   pop ebp
        sub ebp, (.pic - thunk32_info)
        mov edx, esp                    ; Win32 ESP -> W32S_REGS frame
        mov eax, [cs:ebp + 4]           ; dgroup16
        mov ds, ax
        push dword [cs:ebp + 0]         ; cs16
        push dword [cs:ebp + 12]        ; thunk16_api
        retf

        align 4
; __stdcall wrapper: DWORD __stdcall thunk32_api16_std(W32S_CALL16 *req)
thunk32_api16_std:
        mov edx, [esp + 4]
        call thunk32_api16
        ret 4

        align 4
; Common return point back to 32-bit caller after thunk16_vxd / thunk16_api
thunk32_ret:
        mov ax, ss
        mov ds, ax
        mov es, ax
        popad
        popfd
        pop fs
        ret

        bits 16

; ---------------------------------------------------------------------------
; 16-bit half of thunk32_vxd and thunk32_api16.
; Entered via USE32 RETF with CS = ENTRY_TEXT, DS = DGROUP, SS = flat_ds,
; EDX = Win32 ESP pointing to the caller's W32S_REGS (PUSHAD + PUSHFD) frame.
; Switches onto a 16-bit alias of the Win32 stack (ARCHITECTURE.md 12.20) so
; nested 32 -> 16 -> 32 calls share one continuous stack.
thunk16_vxd:
        xor cx, cx                      ; 0 = VxD PM API dispatch
        jmp thunk16_common

thunk16_api:
        mov cx, 1                       ; 1 = 16-bit Windows API dispatch

thunk16_common:
        ; Switch briefly to boot_stk16 to acquire/reuse the 16-bit stack alias
        cld
        mov ax, DGROUP
        mov ds, ax
        mov ss, ax
        mov sp, boot_stk16_top wrt DGROUP
        push cx                         ; save dispatch kind
        push edx                        ; save win32_esp
        sub sp, 2                       ; local WORD out_sp
        mov bp, sp
        push ss
        push bp                         ; &out_sp
        push edx                        ; win32_esp
        call far _w32s_stk16_enter
        add sp, 8
        pop bx                          ; BX = out_sp
        pop edx                         ; EDX = win32_esp
        pop cx                          ; CX = dispatch kind
        or ax, ax
        jz .no_alias

        ; Switch atomically onto the 16-bit alias of the Win32 stack.
        ; boot_stk16 is now free for any nested 32->16 call!
        mov ss, ax
        mov sp, bx
        push edx                        ; save win32_esp on alias stack
        push ax                         ; save alias selector on alias stack
        push ss                         ; FAR ptr to W32S_REGS at SS:BX
        push bx
        or cx, cx
        jnz .do_api
        call far _w32s_vxd_dispatch
        jmp .after
.do_api:
        call far _w32s_api16_dispatch
.after:
        add sp, 4
        pop ax                          ; alias selector
        pop edx                         ; win32_esp

        ; Switch briefly back to boot_stk16 to release the alias reference
        cld
        mov bx, DGROUP
        mov ds, bx
        mov ss, bx
        mov sp, boot_stk16_top wrt DGROUP
        push edx
        push ax
        call far _w32s_stk16_leave
        add sp, 2
        pop edx
        jmp .ret32

.no_alias:
        ; Out of selectors/memory: return EAX=0, CF=1 in the caller's frame
        mov es, [_w32s_flat_ds wrt DGROUP]
        mov dword [es:edx + 28], 0
        or  dword [es:edx + 32], 1

.ret32:
        mov ax, [_w32s_flat_ds wrt DGROUP]
        mov ss, ax                      ; atomic switch back to 32-bit stack
        mov esp, edx
        jmp dword far [_w32s_thunk32_ret_ptr wrt DGROUP]

; ---------------------------------------------------------------------------
; void w32s_get_stub_offs(WORD FAR *offs8):
; Returns ENTRY_TEXT offsets of the transition symbols so C can fill
; thunk32_info and the 16:32 far jump targets at startup.
global _w32s_get_stub_offs
_w32s_get_stub_offs:
        push bp
        mov bp, sp
        push es
        push bx
        les bx, [bp + 6]
        mov word [es:bx + 0],  thunk32_info
        mov word [es:bx + 2],  tramp32_call
        mov word [es:bx + 4],  thunk32_vxd
        mov word [es:bx + 6],  thunk32_api16
        mov word [es:bx + 8],  thunk32_api16_std
        mov word [es:bx + 10], thunk32_ret
        mov word [es:bx + 12], thunk16_vxd
        mov word [es:bx + 14], thunk16_api
        pop bx
        pop es
        pop bp
        retf

; ---------------------------------------------------------------------------
; Common entry for dynamically generated 16-bit -> 32-bit callback stubs
; (WndProc, DlgProc, EnumProc, etc.; thunk.c).
; Each generated stub executes:
;   push word node_seg
;   push word node_off
;   jmp far ENTRY_TEXT:_w32s_cb16_common
; Stack on entry:
;   [sp+0] node_off, [sp+2] node_seg, [sp+4] ret_ip, [sp+6] ret_cs,
;   [sp+8..] caller's 16-bit Pascal arguments.
global _w32s_cb16_common
_w32s_cb16_common:
        push bp
        mov bp, sp
        ; [bp+0]=saved_bp, [bp+2]=node_off, [bp+4]=node_seg,
        ; [bp+6]=ret_ip, [bp+8]=ret_cs, [bp+10]=first arg word
        push ds
        push es
        push bx
        push cx
        push si
        push di
        sub sp, 2                       ; [bp-14] = nbytes_to_pop
        cld
        mov ax, DGROUP
        mov ds, ax
        lea ax, [bp - 14]
        push ss
        push ax                         ; &nbytes_to_pop
        lea ax, [bp + 10]
        push ss
        push ax                         ; &args[0]
        push word [bp + 4]              ; node_seg
        push word [bp + 2]              ; node_off
        call far _w32s_cb16_dispatch
        add sp, 12
        ; DX:AX = return value; [bp-14] = Pascal arg bytes to remove
        mov si, [bp - 14]
        add si, 4                       ; also remove node_off + node_seg
        ; Copy ret_cs, ret_ip, saved_bp up by SI bytes (high-to-low safe)
        mov cx, [bp + 8]
        mov [bp + si + 4], cx
        mov cx, [bp + 6]
        mov [bp + si + 2], cx
        mov cx, [bp + 0]
        mov [bp + si + 0], cx
        lea bp, [bp + si]               ; BP = new SP (above current SP)
        add sp, 2                       ; drop nbytes slot
        pop di
        pop si
        pop cx
        pop bx
        pop es
        pop ds
        mov sp, bp                      ; jump SP to relocated saved_bp
        pop bp
        retf
