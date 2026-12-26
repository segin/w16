; entry.asm - W32SYS.DLL's entry point, WEP, and W32S.386 detection
; (ARCHITECTURE.md 9.8, 12.20, 12.24, 20.2).
;
; KERNEL calls a library's entry point once on load with DS = DGROUP,
; DI = hInstance, CX = local heap size from the NE header (as in
; shell/ver/entry.asm and ole/olesvr/entry.asm).

        bits 16
        cpu 286

segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS  use16
group DGROUP _NULL _DATA CONST CONST2 _BSS

segment _NULL
        times 16 db 0                   ; KERNEL's per-DGROUP instance data

extern LOCALINIT                        ; KERNEL.4
extern __AHINCR                         ; KERNEL.114 (constant)
extern GETWINFLAGS                      ; KERNEL.132
extern _w32sys_init                     ; int  __cdecl __far w32sys_init(WORD hinst)
extern _w32sys_shutdown                 ; void __cdecl __far w32sys_shutdown(void)
extern _execpe_c                        ; exec.c: UINT __cdecl __far execpe_c(...)

segment _DATA
global _w32sys_ahincr
_w32sys_ahincr  dw __AHINCR             ; selector step of huge blocks

segment ENTRY_TEXT public align=16 class=CODE use16

global w32sys_libentry
w32sys_libentry:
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
        call far _w32sys_init
        add sp, 2
.done:
        pop es
        pop di
        pop si
        pop ds
        retf

; WEP (resident, in fixed ENTRY_TEXT).
; UNVERIFIED: WEP's ordinal number in Microsoft's W32SYS.DLL (KERNEL looks
; WEP up by resident name rather than ordinal; ordinal 1 leaves observed
; ordinals 2, 3, 6 and 7 in place).
global WEP
WEP:
        push ds
        push es
        push si
        push di
        mov ax, DGROUP
        mov ds, ax
        call far _w32sys_shutdown
        pop di
        pop si
        pop es
        pop ds
        mov ax, 1
        retf 2

; DWORD __cdecl __far w32sys_find_vxd(void)
; Queries the W32S.386 PM API entry via INT 2Fh AX=1684h BX=002Dh
; (ARCHITECTURE.md 12.20). Returns ES:DI in DX:AX (0 if not loaded).
global _w32sys_find_vxd
_w32sys_find_vxd:
        push es
        push di
        push bx
        xor ax, ax
        mov es, ax
        xor di, di
        mov ax, 1684h
        mov bx, 002Dh
        int 2Fh
        mov dx, es
        mov ax, di
        pop bx
        pop di
        pop es
        retf

; UINT FAR PASCAL ExecPE(LPCSTR lpName, const void FAR *lpCmdTail, WORD nCmdShow)
; (ordinal 3). Its frame as Microsoft's W32SYS.DLL's was seen from the
; task it starts (exec.c): BP, the caller's DS at BP-2, the 1Ch-byte
; structure whose far pointer goes to WIN32S.EXE right below it (BP-1Eh),
; ExecPE's arguments above the return address; exec.c does the rest.
global EXECPE
EXECPE:
        push bp
        mov bp, sp
        push ds
        mov ax, DGROUP
        mov ds, ax
        sub sp, 1Ch                     ; the structure, at BP-1Eh
        push word [bp + 6]              ; nCmdShow
        push word [bp + 0Ah]            ; lpCmdTail
        push word [bp + 8]
        push word [bp + 0Eh]            ; lpName
        push word [bp + 0Ch]
        push cs                         ; ExecPE + 23h (the structure's
        push word EXECPE + 23h          ; code pointer, as Microsoft's)
        push bp                         ; ExecPE's frame
        push ss                         ; the structure
        lea ax, [bp - 1Eh]
        push ax
        call far _execpe_c
        add sp, 14h
        lea sp, [bp - 2]
        pop ds
        pop bp
        retf 0Ah

; Ordinal 9, which Win32s's WIN32S16.DLL imports and calls as its task
; starts (with a flat selector it has just made through DPMI) and later:
; observed with Microsoft's W32SYS.DLL on Windows 3.1 (probe TK97,
; tests/apps/tk97.c, calling it directly): one word argument (RETF 2),
; returned in AX; every other register and the selector's descriptor (base,
; limit, access rights) as they were, for fresh, data, flat 32-bit and
; code selectors alike. Without it the import lands on another entry and
; WIN32S16 faults there.
; UNVERIFIED: its name, and any other effect (none was seen).
global W32SYSORD9
W32SYSORD9:
        push bp
        mov bp, sp
        mov ax, [bp + 6]
        pop bp
        retf 2

; Ordinal 8, which WIN32S16.DLL imports too (not called while a Win32
; program ran): seven word arguments (RETF 0Eh); called from a Win16 task
; (TK97) it returns AX=2 for every argument tried (zeroes, selectors, far
; pointers to buffers, which it left as they were), SI and DI kept.
; UNVERIFIED: its name, what it does for Win32s's own tasks, and BX, CX
; and DX after it (they differ from call to call).
global W32SYSORD8
W32SYSORD8:
        mov ax, 2
        retf 0Eh

; The named exports Microsoft's W32SYS.DLL has beside those above (its NE
; name tables), observed with it on Windows 3.1 and Win32s 1.30c (probe
; TK97, [TK97] ptr=1: a far pointer to a buffer of CCh bytes, then one to
; a PE file's path, as the last argument, the others 0).

; int FAR PASCAL GetWin32sInfo(LPWIN32SINFO) (ordinal 12, resident; the
; Win32s Programmer's Reference's: bMajor, bMinor, wBuildNumber, fDebug):
; 1, 30, 172 (1.30c, as W32SKRNL's GetVersion), 0; 0 back (no error).
; Where Win32s cannot run: EXP1's 1, 2 or 3, nothing filled in.
global GETWIN32SINFO
GETWIN32SINFO:
        push bp
        mov bp, sp
        push es
        push bx
        push cx
        push dx
        push cs
        call vxd_state
        or ax, ax
        jnz .no
        les bx, [bp + 6]
        mov word [es:bx], 1E01h         ; bMajor 1, bMinor 30
        mov word [es:bx + 2], 172       ; wBuildNumber
        mov word [es:bx + 4], 0         ; fDebug
.no:    pop dx
        pop cx
        pop bx
        pop es
        pop bp
        retf 4

; GetW32sysVersion (ordinal 5): no arguments, 0100h back.
global GETW32SYSVERSION
GETW32SYSVERSION:
        mov ax, 0100h
        retf

; GetPEExeInfo (ordinal 4): twelve bytes of arguments; 0 back for the
; cases tried (a buffer and a PE file's path as the last argument, the
; others 0), the buffers left as they were.
; UNVERIFIED: its arguments and what it answers otherwise.
global GETPEEXEINFO
GETPEEXEINFO:
        xor ax, ax
        retf 0Ch

; W32SError (ordinal 10, which Win32s's WIN32S16 imports by name): ten
; bytes of arguments, 0 back in the cases tried.
; UNVERIFIED: its arguments and what it does otherwise.
global W32SERROR
W32SERROR:
        xor ax, ax
        retf 0Ah

; vxd_state (far): can Win32s run here? AX 0 and DX:BX W32S.386's entry
; point; else DX:BX 0 and AX 1 (the device is not loaded), 2 (no paging)
; or 3 (Standard mode). CX changes.
vxd_state:
        call far GETWINFLAGS
        mov cx, 3
        test ax, 0020h                  ; WF_ENHANCED
        jz .no
        dec cx
        test ax, 0800h                  ; WF_PAGING
        jz .no
        push cs
        call _w32sys_find_vxd
        mov bx, ax
        mov cx, 1
        or ax, dx
        jz .no
        xor ax, ax
        retf
.no:    mov ax, cx
        xor bx, bx
        xor dx, dx
        retf

; EXP1 (ordinal 11): a far pointer to where W32S.386's entry point goes
; (INT 2Fh 1684h's; Win32s 1.30c wrote 003B037Eh in the probe's run);
; vxd_state's AX back. Microsoft's COMPOBJ.DLL (OLE 2) asks for it in 16-bit
; programs too, once GetWin32sInfo has said that Win32s is there, and
; calls the device's 1Dh through it for the memory its heaps start with.
; Until 2026-12-25 w16 wrote nothing: COMPOBJ called 0000:0000, a General
; Protection Fault for each heap (Photoshop 4.0.1, StarOffice 3.1).
global EXP1
EXP1:
        push bp
        mov bp, sp
        push es
        push bx
        push cx
        push dx
        push di
        push cs
        call vxd_state
        les di, [bp + 6]
        mov [es:di], bx
        mov [es:di + 2], dx
        pop di
        pop dx
        pop cx
        pop bx
        pop es
        pop bp
        retf 4
