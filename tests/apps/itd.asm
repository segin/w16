; itd.asm - ITD.DLL, a test DLL (tests/apps/llp.c loads it): what InitTask
; (KERNEL.91) answers a DLL's initialisation that calls it, as the start-up
; of some DLLs does (Photoshop 4.0.1's PSUT16.DLL, whose start-up is a
; program's too: under Windows 3.1 it goes on, under w16 it ended its task).
; Its entry point calls InitTask with the registers KERNEL gave it
; unchanged, records them before and every register after, the flags and
; how far SP and BP moved, puts its stack back and returns 1.
;   void FAR PASCAL ITDGET(WORD FAR *out): 13 words in, 11 out, then the
;   24 stack words at the entry's SS:SP ([ITD] inittask=0 in WIN.INI: no
;   InitTask call, the stack only)
;   in:  ax bx cx dx si di es ds ss sp bp cs ip(the caller's return)
;   out: ax bx cx dx si di es ds flags sp-delta bp-delta

        bits 16
        cpu 286

extern INITTASK
extern GETPROFILEINT
extern GETPROP
extern ENUMPROPS

segment _DATA public align=2 class=DATA use16
r_in  times 13 dw 0
r_out times 11 dw 0
r_stk times 24 dw 0             ; the 24 words at SS:SP at entry
s_sec db 'ITD', 0
s_log db 'C:\ITD.LOG', 0
s_pre db 'C:\ITDPRE.LOG', 0
s_key db 'inittask', 0
cb16  dd 0                      ; the Universal Thunk's 16-bit callback (ITDINIT)
nent  dw 0                      ; LibEntry's runs in this DGROUP (ITDUT's DX high: 1 a fresh load)
ninit dw 0                      ; ITDINIT's calls in this DGROUP (ITDXL reports it)
xfld  dd 0                      ; ITDXL's translated field (a 16:16 pointer)
xlst  dd 0, 0                   ; ITDXL's translation list: xfld's address, NULL
s_prp db 'W32UTP', 0            ; ITDPROP's property name
pcnt  dw 0                      ; ITDPROP: the properties EnumProps gave
pstr  dw 0                      ;   those named by a string
sv_sp dw 0
sv_ss dw 0
sv_bp dw 0
segment _BSS public align=2 class=BSS use16
group DGROUP _DATA _BSS

segment _TEXT public align=16 class=CODE use16
global libentry, ITDGET, ITDUT, ITDINIT, ITDGP, ITDXL, ITDPROP

libentry:
        push ds                         ; (DS = DGROUP at a DLL's entry)
        pop ds
        inc word [nent]
        mov [r_in+0], ax
        mov [r_in+2], bx
        mov [r_in+4], cx
        mov [r_in+6], dx
        mov [r_in+8], si
        mov [r_in+10], di
        mov [r_in+12], es
        mov [r_in+14], ds
        mov [r_in+16], ss
        mov [r_in+18], sp
        mov [r_in+20], bp
        push bp
        mov bp, sp
        push ax
        mov ax, [bp+2]                  ; the return address KERNEL pushed
        mov [r_in+24], ax
        mov ax, [bp+4]
        mov [r_in+22], ax
        pop ax
        pop bp
        mov [sv_sp], sp
        mov [sv_ss], ss
        mov [sv_bp], bp
        ; the stack KERNEL called the entry on, as it is
        push si
        push di
        push es
        push cx
        push ds
        pop es
        push ds
        mov di, r_stk
        mov si, [sv_sp]
        mov ax, ss
        mov ds, ax
        mov cx, 24
        cld
        rep movsw
        pop ds
        pop cx
        pop es
        pop di
        pop si
        ; [ITD] inittask=0 (WIN.INI): InitTask not called (under Windows
        ; 3.1 it ended the task: the stack is all that comes back then)
        push ax
        push bx
        push cx
        push dx
        push es
        push ds
        push s_sec
        push ds
        push s_key
        push 1
        call far GETPROFILEINT
        or ax, ax
        pop es
        pop dx
        pop cx
        pop bx
        pop ax
        jz .skip
        mov sp, [sv_sp]
        ; (a marker file first, C:\ITDPRE.LOG: whether the code before
        ; the call ran and DOS calls work here)
        mov ah, 3Ch
        xor cx, cx
        mov dx, s_pre
        int 21h
        jc .nopre
        mov bx, ax
        mov ah, 3Eh
        int 21h
.nopre:
        ; every register as the entry got it (as Photoshop 4.0.1's
        ; PSUT16.DLL calls it: AX 1, SI 0, DI its instance, ES 0), BP 0
        ; and a 0 word pushed (a program's start-up)
        mov ax, [r_in+0]
        mov bx, [r_in+2]
        mov cx, [r_in+4]
        mov dx, [r_in+6]
        mov si, [r_in+8]
        mov di, [r_in+10]
        mov es, [r_in+12]
        xor bp, bp
        push bp
        call far INITTASK
        push ds
        push ax
        mov ax, DGROUP
        mov ds, ax
        pop ax
        mov [r_out+0], ax
        mov [r_out+2], bx
        mov [r_out+4], cx
        mov [r_out+6], dx
        mov [r_out+8], si
        mov [r_out+10], di
        mov [r_out+12], es
        pop ax                          ; (DS as InitTask returned it)
        mov [r_out+14], ax
        pushf
        pop word [r_out+16]
        mov ax, sp
        sub ax, [sv_sp]
        mov [r_out+18], ax
        mov ax, bp
        sub ax, [sv_bp]
        mov [r_out+20], ax
        ; the record to C:\ITD.LOG at once (r_in, r_out: 48 bytes), so it
        ; is kept if the load fails after this (under Windows 3.1 inside a
        ; Win32s process it does)
        mov ss, [sv_ss]
        mov sp, [sv_sp]
        mov ah, 3Ch
        xor cx, cx
        mov dx, s_log
        int 21h
        jc .nolog
        mov bx, ax
        mov ah, 40h
        mov cx, 48
        mov dx, r_in
        int 21h
        mov ah, 3Eh
        int 21h
.nolog:
.back: mov ss, [sv_ss]
        mov sp, [sv_sp]
        mov bp, [sv_bp]
        mov ax, 1
        retf
.skip:  mov ax, DGROUP
        mov ds, ax
        jmp .back

; void FAR PASCAL ITDGET(WORD FAR *out)
ITDGET:
        push bp
        mov bp, sp
        push ds
        push si
        push di
        push es
        mov ax, DGROUP
        mov ds, ax
        les di, [bp+6]
        mov si, r_in
        mov cx, 48
        cld
        rep movsw
        pop es
        pop di
        pop si
        pop ds
        pop bp
        retf 4

; DWORD FAR PASCAL ITDUT(LPVOID lpBuf, DWORD dwUser): a Universal Thunk's
; UTProc (tests/win32s/w32ut.c registers ITD.DLL with it): the 48 words
; into lpBuf (16:16, as the thunk made it), dwUser + 1 back in DX:AX; with
; ITDINIT's callback, plus its answer to (lpBuf, dwUser * 2, NULL); plus
; LibEntry's runs in this DGROUP times 1000000h (1: the DLL loaded afresh)
ITDUT:
        push bp
        mov bp, sp
        push ds
        push si
        push di
        push es
        mov ax, DGROUP
        mov ds, ax
        les di, [bp+10]                 ; lpBuf (the first argument: deepest)
        mov si, r_in
        mov cx, 48
        cld
        rep movsw
        mov ax, [bp+6]                  ; dwUser
        mov dx, [bp+8]
        add ax, 1
        adc dx, 0
        ; with a callback (ITDINIT): it called with lpBuf, dwUser * 2 and
        ; no translation list; its answer added
        mov cx, [cb16]
        or cx, [cb16+2]
        jz .nocb
        push word [bp+12]               ; lpBuf
        push word [bp+10]
        mov ax, [bp+6]
        mov dx, [bp+8]
        shl ax, 1
        rcl dx, 1
        push dx                         ; dwUser * 2
        push ax
        push word 0                     ; lpTranslationList NULL
        push word 0
        call far [cb16]
        add ax, [bp+6]
        adc dx, [bp+8]
        add ax, 1
        adc dx, 0
.nocb:
        mov cx, [nent]                  ; LibEntry's runs in the high byte
        add dh, cl
        pop es
        pop di
        pop si
        pop ds
        pop bp
        retf 8

; DWORD FAR PASCAL ITDGP(LPVOID lpBuf, DWORD dwUser): a Universal Thunk's
; UTProc that faults (a read through a null selector): W32UT's [W32UT] gp=1,
; the task killed by its fault box, then other Win32 programs started
ITDGP:
        push bp
        mov bp, sp
        xor ax, ax
        mov es, ax
        mov ax, [es:0]                  ; GP fault
        pop bp
        retf 8

; DWORD FAR PASCAL ITDINIT(UT16CBPROC lpfnUT16CallBack, LPVOID lpBuf): a
; Universal Thunk's UTInit: the callback kept (ITDUT calls it), 1 back
ITDINIT:
        push bp
        mov bp, sp
        push ds
        mov ax, DGROUP
        mov ds, ax
        mov ax, [bp+10]
        mov [cb16], ax
        mov ax, [bp+12]
        mov [cb16+2], ax
        inc word [ninit]
        mov ax, 1
        xor dx, dx
        pop ds
        pop bp
        retf 8

; DWORD FAR PASCAL ITDXL(LPVOID lpBuf, DWORD dwUser): a Universal Thunk's
; UTProc reporting what it was given (tests/win32s/w32ut.c): lpBuf's
; offset and selector into its words 0 and 1, ITDINIT's calls in this
; DGROUP into word 2; with ITDINIT's callback, it called with lpBuf, dwUser
; and a translation list naming a field that holds lpBuf (16:16), the
; field after the call into words 3 and 4, the callback's answer back
; (0 without one)
ITDXL:
        push bp
        mov bp, sp
        push ds
        push es
        push bx
        mov ax, DGROUP
        mov ds, ax
        les bx, [bp+10]                 ; lpBuf
        mov [es:bx], bx
        mov [es:bx+2], es
        mov ax, [ninit]
        mov [es:bx+4], ax
        xor ax, ax
        xor dx, dx
        mov cx, [cb16]
        or cx, [cb16+2]
        jz .done
        mov [xfld], bx
        mov [xfld+2], es
        mov word [xlst], xfld
        mov [xlst+2], ds
        push es                         ; lpBuf
        push bx
        push word [bp+8]                ; dwUser
        push word [bp+6]
        push ds                         ; lpTranslationList
        push word xlst
        call far [cb16]
        les bx, [bp+10]
        mov cx, [xfld]
        mov [es:bx+6], cx
        mov cx, [xfld+2]
        mov [es:bx+8], cx
.done:
        pop bx
        pop es
        pop ds
        pop bp
        retf 8

; DWORD FAR PASCAL ITDPROP(LPVOID lpBuf, DWORD dwUser): a Universal
; Thunk's UTProc (tests/win32s/w32ut.c, [W32UT] prop=1): the window
; dwUser's low word names, seen by 16-bit USER: GetProp(hwnd, "W32UTP")
; into lpBuf's word 0, the properties EnumProps gives into word 1, those
; of them named by a string into word 2; 0 back
ITDPROP:
        push bp
        mov bp, sp
        push ds
        push es
        push bx
        mov ax, DGROUP
        mov ds, ax
        mov word [pcnt], 0
        mov word [pstr], 0
        push word [bp+6]                ; hwnd
        push ds
        push word s_prp
        call far GETPROP
        les bx, [bp+10]
        mov [es:bx], ax
        push word [bp+6]
        push cs
        push word .cb
        call far ENUMPROPS
        les bx, [bp+10]
        mov ax, [pcnt]
        mov [es:bx+2], ax
        mov ax, [pstr]
        mov [es:bx+4], ax
        xor ax, ax
        xor dx, dx
        pop bx
        pop es
        pop ds
        pop bp
        retf 8
; BOOL FAR PASCAL (HWND, LPCSTR, HANDLE): each property counted
.cb:
        push bp
        mov bp, sp
        push ds
        mov ax, DGROUP
        mov ds, ax
        inc word [pcnt]
        cmp word [bp+10], 0             ; the name's selector: 0 for an atom
        je .atom
        inc word [pstr]
.atom:
        mov ax, 1
        pop ds
        pop bp
        retf 8
