; uentry.asm - w16 USER.EXE: the entry point, the register-level interfaces
; and the compiler's 32-bit helpers (ARCHITECTURE.md 10).
;
; - libentry: KERNEL's call when the library is loaded.
; - call_wndproc, call_hookproc, call_enumproc: calls into programs, with the
;   registers Windows 3.1 gives them.
; - keybd_event_entry, mouse_event_entry: the drivers' calls into USER, at
;   interrupt time.
; - lh_*, at_*: KERNEL's Local* and atom functions on a heap in another
;   segment.
; - __U4D, __I4D, __U4M, __I4M: no C run-time is linked.
;
; The routines called from C are __far __cdecl: the return address is at
; [bp+2] of the frame they make, the first argument at [bp+6]; BX, CX, DX and
; ES need not be kept, except by the 32-bit helpers.
        bits 16
        cpu 286

segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS  use16
group DGROUP _NULL _DATA CONST CONST2 _BSS

segment _NULL
        times 16 db 0           ; instance data (Windows' convention)

segment UENTRY_TEXT public align=16 class=CODE use16

extern LOCALINIT                ; KERNEL.4
extern LOCALALLOC, LOCALREALLOC, LOCALFREE, LOCALSIZE, LOCALLOCK, LOCALUNLOCK
extern INITATOMTABLE, ADDATOM, FINDATOM, DELETEATOM, GETATOMNAME
extern _user_init               ; int __cdecl user_init(WORD hinst) (C, far)
extern KBD_EVENT                ; void far pascal kbd_event(ax, bx, si, di)
extern MOUSE_EVENT_C            ; void far pascal mouse_event_c(ax, bx, cx, dx, si, di)

; ---- the library's entry point ----

; @brief The entry point: makes USER's local heap and runs user_init.
;
; KERNEL calls it with DS = its data segment and ES:SI = the command line (TK5,
; ARCHITECTURE.md 9.2).
; @param DI hInstance
; @param CX the local heap's size, 0 for none
; @return AX user_init's: 0 if the library cannot be used
global libentry
libentry:
        push ds
        push si
        push di
        push es
        jcxz .noheap
        push ds                         ; LocalInit(DS, 0, CX)
        push word 0
        push cx
        call far LOCALINIT
.noheap:
        pop es
        pop di
        push di
        push di                         ; hInstance
        call far _user_init
        add sp, 2
        pop di
        pop si
        pop ds
        retf

; ---- calls into programs ----

; @brief Starts a routine that calls a program's procedure: a frame, SI, DI and
;        DS kept.
%macro CALLBACK 1
global %1
%1:
        push bp
        mov bp, sp
        push si
        push di
        push ds
%endmacro

; @brief DS = ES = SS: the calling task's data segment.
; @param 1 a register that is lost: SS on return
%macro TASK_DATA 1
        mov %1, ss
        mov ds, %1
        mov es, %1
%endmacro

; @brief Calls the procedure, the routine's first argument, and returns.
%macro CALLBACK_END 0
        call far [bp + 6]
        pop ds
        pop di
        pop si
        pop bp
        retf
%endmacro

; @brief LONG __cdecl __far call_wndproc(WNDPROC f, WORD ax, HWND, UINT, WPARAM,
;        LPARAM): calls a window procedure as Windows does (TK71,
;        tests/apps/tk71.c; Pietrek, Windows Internals, ch. 7: DispatchMessage
;        and SendMessage).
;
; AX is the window's hInstance as its data segment's selector, and DS = ES = CX =
; SS, so that an exported procedure without a MakeProcInstance thunk, one with no
; prologue at all (w16's WINOLDAP, compiled -zWs), or one not exported properly
; finds its data segment. USER's own class procedures are __loadds. AX is odd,
; hInstance | 1: w16 gave the even handle, and StarOffice's StarView took a wrong
; value for a selector in its message 046Eh.
; @param f      [bp+6] the procedure
; @param ax     [bp+10] hInstance; 0 (a timer procedure): SS
; @param hwnd   [bp+12] and the message, wParam [bp+16], lParam [bp+18]
; @return DX:AX the procedure's
CALLBACK _call_wndproc
        push word [bp + 12]             ; hwnd
        push word [bp + 14]             ; msg
        push word [bp + 16]             ; wParam
        push word [bp + 20]             ; lParam high
        push word [bp + 18]             ; lParam low
        TASK_DATA cx
        mov ax, [bp + 10]
        or ax, ax
        jnz .ax
        mov ax, cx
.ax:    or ax, 1
        mov dx, cx
        CALLBACK_END

; @brief LONG __cdecl __far call_hookproc(HOOKPROC f, int code, WPARAM, LPARAM):
;        calls a hook procedure as Windows 3.1 does: AX = DS = ES = SS.
;
; TK71, "H" lines: every hook type, set with the hInstance or the hModule. So one
; that was set without a MakeProcInstance thunk, or one that takes DS as it comes,
; has the calling task's data segment. Visual C++ 1.52's MFC programs (OLE2VIEW)
; set their WH_CBT hook so, and faulted reading their own data through USER's DS.
; @param f    [bp+6] the procedure
; @param code [bp+10], wParam [bp+12], lParam [bp+14]
; @return DX:AX the procedure's
CALLBACK _call_hookproc
        push word [bp + 10]             ; code
        push word [bp + 12]             ; wParam
        push word [bp + 16]             ; lParam high
        push word [bp + 14]             ; lParam low
        TASK_DATA ax
        CALLBACK_END

; @brief int __cdecl __far call_enumproc(WNDENUMPROC f, HWND, LPARAM): calls a
;        listing's procedure (EnumWindows, EnumChildWindows, EnumTaskWindows),
;        with the caller's data segment as a hook procedure is.
; @param f    [bp+6] the procedure
; @param hwnd [bp+10], lParam [bp+12]
; @return AX the procedure's
CALLBACK _call_enumproc
        push word [bp + 10]             ; hwnd
        push word [bp + 14]             ; lParam high
        push word [bp + 12]             ; lParam low
        TASK_DATA ax
        CALLBACK_END

; @brief int __cdecl __far call_grayproc(FARPROC f, HDC, LPARAM, int): GrayString's output function, with the caller's
;        data segment as a hook procedure is (GD22).
; @param f   [bp+6] the procedure
; @param hdc [bp+10], data [bp+12], count [bp+16]
; @return AX the procedure's
CALLBACK _call_grayproc
        push word [bp + 10]             ; hdc
        push word [bp + 14]             ; data high
        push word [bp + 12]             ; data low
        push word [bp + 16]             ; count
        TASK_DATA ax
        CALLBACK_END

; ---- the drivers' events ----

; @brief An event procedure USER gives a driver (KEYBOARD.Enable, MOUSE.Enable):
;        passes its arguments, which come in registers (Windows 3.1 DDK, keyboard
;        and mouse driver interfaces), to a pascal function.
;
; Called at interrupt time; every register and the flags are kept. The direction
; flag is cleared: the C code's string moves go up, and an IRQ may come with it set
; (USER audit, L1).
; @param 1 its C name, 2 its export's, 3 the function, 4... the registers, in the
;        order of its parameters
%macro EVENT_ENTRY 4-*
global %1, %2
%1:
%2:
        pushf
        cld
        pusha
        push ds
        push es
  %define %%handler %3
  %rotate 3
  %rep %0 - 3
        push %1
    %rotate 1
  %endrep
        call far %%handler
        pop es
        pop ds
        popa
        popf
        retf
%endmacro

        EVENT_ENTRY _keybd_event_entry, KEYBD_EVENT, KBD_EVENT, ax, bx, si, di
        EVENT_ENTRY _mouse_event_entry, MOUSE_EVENT, MOUSE_EVENT_C, ax, bx, cx, dx, si, di

; ---- a heap in another segment ----
; KERNEL's Local* and atom functions work on the caller's DS (3.1 SDK): DS is the
; heap's segment for the call, and USER's own again afterwards. The menu heaps
; (menu.c), the heaps of uheap.c, the global atom table's. Never at interrupt
; time.

; @brief A __far __cdecl routine that calls a KERNEL function on the heap in
;        segment sel, its first argument [bp+6].
; @param 1 its name, 2 the function, 3... the frame offsets of the words to push
%macro HEAP_CALL 3-*
global %1
%1:
        push bp
        mov bp, sp
        push ds
        mov ds, [bp + 6]
  %define %%func %2
  %rotate 2
  %rep %0 - 2
        push word [bp + %1]
    %rotate 1
  %endrep
        call far %%func
        pop ds
        pop bp
        retf
%endmacro

; @brief WORD lh_alloc(WORD sel, UINT flags, UINT size): LocalAlloc.
        HEAP_CALL _lh_alloc, LOCALALLOC, 8, 10
; @brief WORD lh_realloc(WORD sel, WORD h, UINT size, UINT flags): LocalReAlloc.
        HEAP_CALL _lh_realloc, LOCALREALLOC, 8, 10, 12
; @brief WORD lh_free(WORD sel, WORD h): LocalFree.
        HEAP_CALL _lh_free, LOCALFREE, 8
; @brief UINT lh_size(WORD sel, WORD h): LocalSize.
        HEAP_CALL _lh_size, LOCALSIZE, 8
; @brief BOOL at_init(WORD sel, int n): InitAtomTable.
        HEAP_CALL _at_init, INITATOMTABLE, 8
; @brief ATOM at_add(WORD sel, LPCSTR s): AddAtom.
        HEAP_CALL _at_add, ADDATOM, 10, 8
; @brief ATOM at_find(WORD sel, LPCSTR s): FindAtom.
        HEAP_CALL _at_find, FINDATOM, 10, 8
; @brief ATOM at_delete(WORD sel, ATOM a): DeleteAtom.
        HEAP_CALL _at_delete, DELETEATOM, 8
; @brief UINT at_name(WORD sel, ATOM a, LPSTR buf, int n): GetAtomName.
        HEAP_CALL _at_name, GETATOMNAME, 8, 12, 10, 14

; @brief WORD __cdecl __far lh_deref(WORD sel, WORD h): where local block h in
;        segment sel is now (locked and unlocked again: valid until the heap
;        changes).
; @return AX its offset, 0 for a bad handle
global _lh_deref
_lh_deref:
        push bp
        mov bp, sp
        push ds
        mov ds, [bp + 6]
        push word [bp + 8]
        call far LOCALLOCK
        push ax
        push word [bp + 8]
        call far LOCALUNLOCK
        pop ax
        pop ds
        pop bp
        retf

; @brief WORD __cdecl __far seg_limit(WORD sel): a segment's limit (LSL).
; @return AX the limit; 0 if the selector is not one this privilege level may read
global _seg_limit
_seg_limit:
        push bp
        mov bp, sp
        lsl ax, [bp + 6]
        jz .ok
        xor ax, ax
.ok:    pop bp
        retf

; ---- the compiler's 32-bit helpers ----
; Every register that is not a result is kept.

; @brief Unsigned 32-bit divide.
;
; By a 16-bit divisor: two DIVs, the high word first. By a larger one: the
; quotient has 16 bits at most, so the dividend's high word starts as the
; remainder, and 16 steps of shift and subtract do the rest.
; @param DX:AX the dividend, CX:BX the divisor
; @return DX:AX the quotient, CX:BX the remainder; by 0: FFFFFFFFh and the
;         dividend, no fault
global __U4D
__U4D:
        jcxz .short
        push si
        push di
        push bp
        xor si, si                      ; SI:DI: the remainder
        mov di, dx
        mov bp, 16
.step:  shl ax, 1                       ; the next bit into the remainder; the
        rcl di, 1                       ; quotient's lands in AX bit 0
        rcl si, 1
        jc .sub                         ; past 32 bits: surely >= the divisor
        cmp si, cx
        jb .next
        ja .sub
        cmp di, bx
        jb .next
.sub:   sub di, bx
        sbb si, cx
        inc ax
.next:  dec bp
        jnz .step
        xor dx, dx
        mov cx, si
        mov bx, di
        pop bp
        pop di
        pop si
        retf
.short: or bx, bx
        jz .zero
        push ax
        mov ax, dx
        xor dx, dx
        div bx                          ; the high word
        mov cx, ax
        pop ax
        div bx                          ; its remainder and the low word
        mov bx, dx
        mov dx, cx
        xor cx, cx
        retf
.zero:  mov cx, dx
        mov bx, ax
        mov ax, 0FFFFh
        mov dx, ax
        retf

; @brief 32-bit multiply, the low 32 bits (the same signed and unsigned). Also at
;        interrupt time.
; @param DX:AX, CX:BX the factors
; @return DX:AX the product
global __U4M, __I4M
__U4M:
__I4M:
        push si
        push cx
        mov si, ax                      ; SI = a's low word
        mov ax, dx
        mul bx                          ; a high * b low
        xchg ax, cx
        mul si                          ; b high * a low
        add cx, ax
        mov ax, si
        mul bx                          ; a low * b low
        add dx, cx
        pop cx
        pop si
        retf

; @brief Negates a 32-bit number. @param 1 its high word, 2 its low word
%macro NEG32 2
        neg %1
        neg %2
        sbb %1, 0
%endmacro

; @brief Signed 32-bit divide, through __U4D.
; @param DX:AX the dividend, CX:BX the divisor
; @return DX:AX the quotient, CX:BX the remainder, with the dividend's sign
global __I4D
__I4D:
        push si
        xor si, si                      ; bit 0: the quotient is negative, bit 1:
        test dx, dx                     ; the remainder
        jns .divisor
        NEG32 dx, ax
        mov si, 3
.divisor:
        test cx, cx
        jns .divide
        NEG32 cx, bx
        xor si, 1
.divide:
        push cs
        call __U4D
        test si, 1
        jz .rest
        NEG32 dx, ax
.rest:  test si, 2
        jz .done
        NEG32 cx, bx
.done:  pop si
        retf
