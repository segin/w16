; start.asm - w16's WIN32S.EXE (module W32SXXXX; ARCHITECTURE.md 12.21):
; the task W32SYS.DLL starts with LoadModule for each Win32 program.
;
; Observed with Microsoft's Win32s 1.30c on Windows 3.1 (QEMU + gdb,
; tools/gdbtrace.py, registers only): the task's first instruction in
; WIN32S16.DLL is its ordinal 2, entered with the registers KERNEL starts
; a task with (BX the stack size 1400h, CX the local heap's C000h, DI the
; instance, ES the PDB) and no return address on the stack: WIN32S.EXE
; jumps there. WIN32S16 does the task's start-up itself (InitTask,
; KERNEL.91, is called from its code) and never returns.

        bits 16
        cpu 286

segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS  use16
group DGROUP _NULL _DATA _BSS

segment _NULL
        times 16 db 0                   ; KERNEL's instance data

extern WIN32S16_2                       ; WIN32S16.2: the task's entry

segment _TEXT public align=16 class=CODE use16

global start
start:
        jmp far WIN32S16_2
