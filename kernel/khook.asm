; khook.asm - register-level glue for kernel/toolhelp.c:
;   _ptrace_call      call a notification hook (ToolHelpHook/RegisterPtrace)
;                     with the registers it takes
;   task_start_hook   called by task_tramp (kentry.asm) on a new task's
;                     first switch: the task-start notification
;   no-op exports that keep every register

        bits 16
        cpu 286

segment _TEXT  public align=16 class=CODE use16
segment _DATA  public align=16 class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS  use16
group DGROUP _DATA CONST CONST2 _BSS

extern _th_task_start           ; void __cdecl __far th_task_start(u16 ip, u16 cs)

segment BOOT_TEXT public align=16 class=CODE use16

; u16 __cdecl ptrace_call(u32 proc, u16 ax, u16 bx, u16 cx, u16 dx,
;                         u16 si, u16 di, u16 es)
; DS stays KERNEL's (observed on 3.1: every notification came with DS =
; KERNEL's data segment). Returns AX.
global _ptrace_call
_ptrace_call:
        push bp
        mov bp, sp
        push si
        push di
        push ds
        push es
        push word [bp + 8]
        push word [bp + 6]
        mov ax, [bp + 10]
        mov bx, [bp + 12]
        mov cx, [bp + 14]
        mov dx, [bp + 16]
        mov si, [bp + 18]
        mov di, [bp + 20]
        mov es, [bp + 22]
        push bp
        mov bp, sp
        call far [bp + 2]
        pop bp
        lea sp, [bp - 8]
        pop es
        pop ds
        pop di
        pop si
        pop bp
        retf

; Far-called by task_tramp with the new task's start-up registers and its
; entry point next on the stack. Keeps every register.
global task_start_hook
task_start_hook:
        pusha
        push ds
        push es
        mov bp, sp
        mov ax, DGROUP
        mov ds, ax
        push word [bp + 26]     ; the entry point's CS
        push word [bp + 24]     ; and IP
        call far _th_task_start
        add sp, 4
        pop es
        pop ds
        popa
        retf

; ---------------------------------------------------------------------------
; Exports that do nothing on Windows 3.1 and keep every register, the
; carry flag included (observed, tests/apps/tk50.c: AX and DX come back
; as they went in). Schulman: EnableDOS, DisableDOS and EnableKernel do
; nothing in 3.1; A20Proc takes one word, ReplaceInst three.
global VALIDATECODESEGMENTS, VALIDATEFREESPACES, ENABLEDOS, DISABLEDOS
global ENABLEKERNEL, DISABLEKERNEL, A20PROC, REPLACEINST, K329
global _DEBUGOUTPUT, FLUSHCACHEDFILEHANDLE
VALIDATECODESEGMENTS:           ; KERNEL.100 (the debugging KERNEL's)
VALIDATEFREESPACES:             ; KERNEL.200 (the same)
ENABLEDOS:                      ; KERNEL.41
DISABLEDOS:                     ; KERNEL.42
ENABLEKERNEL:                   ; KERNEL.124
; DisableKernel (KERNEL.125): Schulman: in 3.1 it restores the interrupt
; vectors KERNEL took, at the end of Windows. UNVERIFIED (not called by
; the probe, it would end DOS access); w16 does that in ExitKernel.
DISABLEKERNEL:
; _DebugOutput (KERNEL.328): the debugging KERNEL's formatted output;
; observed to leave its arguments to the caller (C convention).
_DEBUGOUTPUT:
        retf
A20PROC:                        ; KERNEL.165
        retf 2

; KbdRst (KERNEL.123): Schulman: KEYBOARD.DRV's INT 9 handler calls it;
; in 3.x it does nothing. DoSignal (KERNEL.139): Schulman: KEYBOARD's
; Ctrl-Break, for the focus task's signal procedure (w16: nothing yet).
; Observed (tests/apps/tk50.c, KRNL286): both keep every register, AX
; and DX included. (They were C functions returning with AX = KERNEL's
; data selector, inside the keyboard interrupt.)
global KBDRST, DOSIGNAL
KBDRST:
DOSIGNAL:
        retf

; NetBIOSCall (KERNEL.103): INT 5Ch with the caller's ES:BX (an NCB).
; Observed (tests/apps/tk50.c, KRNL286 in DOSBox, which has no NetBIOS):
; every register kept, the NCB untouched. With one, in 386 Enhanced mode,
; Windows for Workgroups 3.11's carries the command out (WS2.EXE's NetBIOS
; lines, tests/scripts/wire): VNETBIOS has the interrupt. Before, w16's
; only returned, and the caller's command never ended.
global NETBIOSCALL
NETBIOSCALL:
        int 5Ch
        retf

; EMSCopy (KERNEL.160): Schulman: a holdover from 2.x EMS support that
; does nothing in 3.x, 14 bytes of arguments. UNVERIFIED: with seven
; zero words it ended the probe on 3.1 (tests/apps/tk50.c).
global EMSCOPY
EMSCOPY:
        retf 14

; CVWBreak (KERNEL.205): the keyboard interrupt handler jumps to it on
; Ctrl+Alt+SysReq once EnableKBSysReq asks for it (Schulman: "void FAR
; _interrupt"); it returns as an interrupt procedure. Called as a far
; procedure on 3.1 it ended the probe (tests/apps/tk50.c). UNVERIFIED
; beyond that: w16 has no debugger to break into, so it only returns.
global CVWBREAK
CVWBREAK:
        iret

; LogError (KERNEL.324), LogParamError (325): kmisc.c, with AX and DX
; kept as on 3.1 (observed, tests/apps/tk50.c)
extern LOGERROR_, LOGPARAMERROR_
global LOGERROR, LOGPARAMERROR
LOGERROR:
        push ax
        push dx
        push bp
        mov bp, sp
        push word [bp + 14]             ; err
        push word [bp + 12]             ; info
        push word [bp + 10]
        call far LOGERROR_
        pop bp
        pop dx
        pop ax
        retf 6
LOGPARAMERROR:
        push ax
        push dx
        push bp
        mov bp, sp
        push word [bp + 18]             ; err
        push word [bp + 16]             ; proc
        push word [bp + 14]
        push word [bp + 12]             ; param
        push word [bp + 10]
        call far LOGPARAMERROR_
        pop bp
        pop dx
        pop ax
        retf 10
; K329 (KERNEL.329), Schulman's DebugFillBuffer(lpBuf, n): the retail
; KERNEL leaves the buffer as it is (observed).
K329:
REPLACEINST:                    ; KERNEL.201
        retf 6
; FlushCachedFileHandle (KERNEL.319): Schulman: closes KERNEL's cached
; DOS handle of the module's file. w16 keeps no such cache. Observed: AX
; and DX unchanged, the carry clear.
FLUSHCACHEDFILEHANDLE:
        clc
        retf 2

; ---------------------------------------------------------------------------
; CallProcInstance (KERNEL.53): Schulman: ES:BX points to an hInstance
; followed by a far procedure (in Windows 3.0, a window's); the stack
; holds a window procedure's arguments. Observed on 3.1 (TK50): the
; procedure is entered with AX = the hInstance (as from a
; MakeProcInstance thunk), BX and ES as given, the arguments left for it
; to pop; its DX:AX comes back.
global CALLPROCINSTANCE
CALLPROCINSTANCE:
        push word [es:bx + 4]           ; the procedure's selector
        push word [es:bx + 2]           ; and offset
        mov ax, [es:bx]                 ; the hInstance
        retf                            ; to the procedure

; InitLib (KERNEL.116): Schulman: LocalInit for the caller's DS and ES =
; KERNEL's data segment. Observed (TK50, with DS a zeroed block): AX = 0,
; the block untouched, ES = KERNEL's data, DS kept. UNVERIFIED: a DS whose
; instance data asks for a heap (w16 makes none).
global INITLIB
INITLIB:
        mov ax, DGROUP
        mov es, ax
        xor ax, ax
        retf

; SwitchStackTo (KERNEL.108, SDK): SwitchStackTo(wSeg, wSP, wTop) moves
; the caller onto a stack in wSeg. Observed on 3.1 (TK50): wSeg's words
; 02h/04h get the caller's SS:SP (its arguments popped) less 2, where the
; caller's BP goes (SwitchStackBack returns with SP 2 above it), 0Ah wTop,
; 0Ch and 0Eh wSP; the caller's frame below BP (BP - SP bytes) is copied
; to just below wSP; it returns with SS = wSeg, BP = wSP, SP = wSP less
; the frame, BX = wSP, CX = 0, DS kept.
; The state is kept on the stacks, not in KERNEL's data: an interrupt
; handler that switched stacks while a task was in here overwrote it
; (the second KERNEL audit, H3). DX is kept.
segment BOOT_TEXT
global SWITCHSTACKTO, SWITCHSTACKBACK
SWITCHSTACKTO:
        push bp
        mov bp, sp      ; [bp] BP, [bp+2] IP, [bp+4] CS, [bp+6] wTop,
                        ; [bp+8] wSP, [bp+10] wSeg
        push ds
        push es
        push si
        push di
        mov es, [bp+10]
        lea ax, [bp+10]                 ; the caller's SP (its arguments
        mov [es:2], ax                  ; popped) less 2
        mov [es:4], ss
        mov ax, [bp+6]
        mov [es:0Ah], ax
        mov ax, [bp+8]
        mov [es:0Ch], ax
        mov [es:0Eh], ax
        mov ax, [bp]
        mov [bp+10], ax                 ; the caller's BP there, for
                                        ; SwitchStackBack
        lea si, [bp+12]                 ; the caller's SP
        mov cx, ax
        sub cx, si                      ; the frame below BP
        jae .frame
        xor cx, cx
.frame: mov di, [bp+8]
        sub di, cx
        push ss
        pop ds
        cld
        rep movsb                       ; the frame to just below wSP
        lea ax, [bp+12]
        sub si, ax                      ; its length
        mov di, [bp+8]
        sub di, si
        sub di, 12                      ; below it the registers and the
        push word [bp-8]                ; return address, popped there
        pop word [es:di]
        push word [bp-6]
        pop word [es:di+2]
        push word [bp-4]
        pop word [es:di+4]
        push word [bp-2]
        pop word [es:di+6]
        push word [bp+2]
        pop word [es:di+8]
        push word [bp+4]
        pop word [es:di+10]
        mov bx, [bp+8]
        mov bp, bx
        ; (no cli/sti: a move to SS holds interrupts off for the next
        ; instruction, and the caller's interrupt flag stays as it was;
        ; sti enabled them for a caller that had them off: KERNEL audit,
        ; H15)
        mov ax, es
        mov ss, ax
        mov sp, di
        pop di
        pop si
        pop es
        pop ds
        retf

; SwitchStackBack (KERNEL.109, SDK): back to the stack SwitchStackTo
; left. Observed (TK50): AX and DX kept, BX = the old SS, CX = the
; stored SP (the stack segment's words 04h and 02h), SS back, SP = that +
; 2: the BP saved there is popped. UNVERIFIED: whether 3.1 copies any of
; the frame back (w16 does not). The return address, DS and DI go below
; the stored SP on the old stack (free there) and are popped from it.
SWITCHSTACKBACK:
        push bp
        mov bp, sp                      ; [bp+2] IP, [bp+4] CS
        push ds
        push di
        mov di, [ss:2]
        mov ds, [ss:4]
        push word [bp+4]
        pop word [di-2]
        push word [bp+2]
        pop word [di-4]
        push word [bp-2]
        pop word [di-6]
        push word [bp-4]
        pop word [di-8]
        mov bp, [di]                    ; the caller's BP
        mov cx, di
        mov bx, ds
        lea di, [di-8]
        mov ss, bx                      ; (as in SwitchStackTo)
        mov sp, di
        pop di
        pop ds
        retf 2                          ; (its BP's word)

; DefineHandleTable (KERNEL.94, SDK): a private handle table in the
; caller's DGROUP, for real mode. Observed (TK50, wOffset 0): AX = the
; caller's DS (nonzero: success), DX = 0. Nothing to do in protected mode.
global DEFINEHANDLETABLE
DEFINEHANDLETABLE:
        mov ax, ds
        xor dx, dx
        retf 2

; IsROMModule (KERNEL.323) and IsROMFile (KERNEL.326): FALSE outside ROM
; Windows (Schulman). Schulman gives each one HANDLE argument, but
; observed on Windows 3.1 (tests/apps/tk31.c, KRNL286 and KRNL386) both
; remove 6 bytes of arguments (a call with one word ended TK50 and TK31
; there: the 4 bytes more came off the caller's frame), return AX = 0
; with the carry clear, and keep BX, CX, DX, SI, DI, BP and ES.
; Microsoft's VER.DLL calls IsROMModule through GetProcAddress as it
; reads a file's resources: w16's RETF 2 left 4 bytes on VER's stack, and
; its epilogue then popped one of them, the file name's offset, into its
; caller's SI (ARCHITECTURE.md 20.6).
global ISROMMODULE
ISROMMODULE:
global ISROMFILE
ISROMFILE:
        xor ax, ax
        retf 6

; LocalNotify (KERNEL.14): local.c's LNotify with the caller's DS
extern LNOTIFY
global LOCALNOTIFY
LOCALNOTIFY:
        push bp
        mov bp, sp
        push ds
        push ds
        push word [bp + 8]
        push word [bp + 6]
        call far LNOTIFY
        pop ds
        pop bp
        retf 4

; KERNEL's own LocalNotify procedure, as heaps get it (Pietrek:
; LocalNotifyDefault): BOOL FAR PASCAL (wMsg, hMem, wArg) called with DS =
; the heap's segment; local.c's LNDEFAULT does the work with that DS
extern LNDEFAULT
global NOTIFY_DEFAULT_ENTRY
NOTIFY_DEFAULT_ENTRY:
        push bp
        mov bp, sp
        push ds
        push ds
        push word [bp + 10]
        push word [bp + 8]
        push word [bp + 6]
        call far LNDEFAULT
        pop ds
        pop bp
        retf 6

; u16 __cdecl lnotify_call(u16 ds, u32 proc, u16 msg, u16 h, u16 arg, u16
; info): call a heap's LocalNotify procedure, Pascal, with DS = the heap's
; segment, DI = its information block and CX = DX = arg, as 3.1's (TK106):
; OLE 2's COMPOBJ reads the block through DI (it read through a selector
; left there, and 7-Zip's installer ended in a page fault)
global _lnotify_call
_lnotify_call:
        push bp
        mov bp, sp
        push ds
        push si
        push di
        push word [bp + 12]
        push word [bp + 14]
        push word [bp + 16]
        mov ax, [bp + 12]
        mov si, [bp + 14]
        mov cx, [bp + 16]
        mov dx, cx
        mov di, [bp + 18]
        mov ds, [bp + 6]
        call far [ss:bp + 8]
        pop di
        pop si
        pop ds
        pop bp
        retf

; DebugDefineSegment (KERNEL.314): Schulman: tells a system debugger
; (INT 41h) about a segment; six words. UNVERIFIED: the call TK50 tried
; ended the probe on 3.1; w16 has no system debugger to tell.
global DEBUGDEFINESEGMENT
DEBUGDEFINESEGMENT:
        retf 12

; ---------------------------------------------------------------------------
; Exports in C that keep more registers than a KAPI function does, because
; Windows 3.1 keeps them (tests/apps/tk50.c, "kept" in tk50ref.h): the
; wrapper keeps BX, CX, ES and the flags, and DX unless the result is a
; DWORD. KEEPREGS exported-name, c-function, argument bytes, keep-DX
%macro KEEPREGS 4
extern %2
global %1
%1:
        push bp
        mov bp, sp
        pushf
        push bx
        push cx
        push dx
        push es
%assign i %3 / 2
%rep %3 / 2
        push word [bp + 4 + 2 * i]
%assign i i - 1
%endrep
        call far %2
        pop es
%if %4
        pop dx
%else
        add sp, 2
%endif
        pop cx
        pop bx
        popf
        pop bp
        retf %3
%endmacro

KEEPREGS SETPRIORITY,      KSETPRIORITY,      4, 1  ; KERNEL.32
KEEPREGS DIAGQUERY,        KDIAGQUERY,        0, 1  ; KERNEL.339
KEEPREGS SWAPRECORDING,    KSWAPRECORDING,    2, 1  ; KERNEL.204
KEEPREGS OPENPATHNAME,     KOPENPATHNAME,     6, 1  ; KERNEL.75
KEEPREGS ISSHAREDSELECTOR, KISSHAREDSELECTOR, 2, 1  ; KERNEL.345
KEEPREGS GETCODEHANDLE,    KGETCODEHANDLE,    4, 0  ; KERNEL.93
