; start.asm - start-up code for w16's WIN32S.EXE (module W32SXXXX,
; ARCHITECTURE.md 12.20-12.21). No C runtime.
;
; Standard Windows 3.1 task start-up: record the raw task-entry registers,
; call InitTask (KERNEL.91), WaitEvent(0) (KERNEL.30) and InitApp (USER.5),
; pass the task handles (including the PDB selector) to W32sMain, and end
; through INT 21h AH=4Ch.
;
; PDB:5Ch-6Bh (the 16-byte lpCmdShow block W32SYS.DLL passes to LoadModule,
; with W32SKRNL's selector at PDB:62h) is left untouched here: InitTask
; reads 5Ch/5Eh without overwriting 60h-6Bh.
;
; UNVERIFIED: docs/notes/w32s-replacement-handover.md notes that
; WIN32S16.DLL itself imports KERNEL.91 (InitTask) at run time. It is not
; yet observed whether Microsoft's WIN32S.EXE calls InitTask, WaitEvent
; and InitApp itself before calling into WIN32S16.DLL, or whether
; WIN32S.EXE hands control to WIN32S16.DLL before InitTask (with the raw
; task-entry registers). Raw entry registers are saved first below so the
; pre-InitTask handoff point is clear once observed via [w16] trace= /
; tracefrom=W32SXXXX (or a logging stand-in WIN32S.EXE) on Windows 3.1
; with Win32s 1.30c.
;
; UNVERIFIED: whether WIN32S.EXE calls SetMessageQueue (and with what
; size), or whether WIN32S16.DLL does so. Settled by tracing USER.* calls
; from W32SXXXX and WIN32S16 on Windows 3.1 with Win32s 1.30c.

        bits 16
        cpu 286

; DGROUP starts with 16 bytes reserved for KERNEL's instance data.
segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS  use16
group DGROUP _NULL _DATA CONST CONST2 _BSS

segment _TEXT public align=16 class=CODE use16

extern INITTASK                 ; KERNEL.91
extern WAITEVENT                ; KERNEL.30
extern INITAPP                  ; USER.5
extern W32SMAIN                 ; int FAR PASCAL W32sMain(...)

segment _NULL
        times 16 db 0

segment _DATA
; Raw registers handed to the task by KERNEL before InitTask:
; {ax, bx, cx, dx, si, di, bp, sp, ds, es, ss}
global _w32s_entry_regs
_w32s_entry_regs times 11 dw 0

segment _BSS
hpdb    resw 1
hinst   resw 1
hprev   resw 1
cmdoff  resw 1
cmdseg  resw 1
cmdshow resw 1

segment _TEXT
global start
start:
        ; Preserve raw entry registers without altering any register or
        ; touching PDB:5Ch-6Bh.
        mov [_w32s_entry_regs +  0 wrt DGROUP], ax
        mov [_w32s_entry_regs +  2 wrt DGROUP], bx
        mov [_w32s_entry_regs +  4 wrt DGROUP], cx
        mov [_w32s_entry_regs +  6 wrt DGROUP], dx
        mov [_w32s_entry_regs +  8 wrt DGROUP], si
        mov [_w32s_entry_regs + 10 wrt DGROUP], di
        mov [_w32s_entry_regs + 12 wrt DGROUP], bp
        mov [_w32s_entry_regs + 14 wrt DGROUP], sp
        mov [_w32s_entry_regs + 16 wrt DGROUP], ds
        mov [_w32s_entry_regs + 18 wrt DGROUP], es
        mov [_w32s_entry_regs + 20 wrt DGROUP], ss

        ; UNVERIFIED: if runtime tracing shows WIN32S16.DLL calls
        ; InitTask itself for this task, the handoff into WIN32S16.DLL
        ; belongs here (before InitTask) instead of inside W32sMain.

        call far INITTASK
        or ax, ax
        jz .fail
        mov [hpdb wrt DGROUP], ax
        mov [hinst wrt DGROUP], di
        mov [hprev wrt DGROUP], si
        mov [cmdoff wrt DGROUP], bx
        mov [cmdseg wrt DGROUP], es
        mov [cmdshow wrt DGROUP], dx

        xor ax, ax
        push ax
        call far WAITEVENT

        push word [hinst wrt DGROUP]
        call far INITAPP
        or ax, ax
        jz .fail

        push word [hinst wrt DGROUP]
        push word [hprev wrt DGROUP]
        push word [hpdb wrt DGROUP]
        push word [cmdseg wrt DGROUP]
        push word [cmdoff wrt DGROUP]
        push word [cmdshow wrt DGROUP]
        call far W32SMAIN

        ; UNVERIFIED: whether WIN32S.EXE exits with the Win32 process's
        ; exit code (low byte), 0, or whether WIN32S16.DLL terminates
        ; the task directly through INT 21h AH=4Ch.
        mov ah, 4Ch
        int 21h
.fail:
        mov ax, 4CFFh
        int 21h
