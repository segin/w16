; pf.asm - a program's very first instructions, before it has a message
; queue (boot-test case earlyfault; GitHub issue 13). MODE:
;   1  PF1.EXE: a stack fault (an access through SS past its limit)
;      before InitTask
;   2  PF2.EXE: a general protection fault (ES loaded with a bad selector)
;      after InitTask, before InitApp
;      (both: 3.1 ends the program without a box and goes on)
;   3  PF3.EXE: what VBRUN200 does for its programs: DGROUP made 2000h
;      bytes larger with GlobalReAlloc and SP moved into the new part at
;      once. A push there is a stack fault when SS still has the old
;      limit. Then a write of 7 words and back
;   4  PF4.EXE: InitTask called with SP 100h lower than at the entry and BX
;      (the stack size) 400h smaller: the log gets
;      seven words: SP at the entry, SP and BX at the call, then CX and
;      the instance words 0Ah, 0Ch, 0Eh after it
; Each makes C:\PFn.LOG first ("start"); PF3 adds "ok". Only a processor
; that checks segment limits shows 1 and 3 (KVM; QEMU's TCG and DOSBox do
; not).
        bits 16
        cpu 286

extern INITTASK                 ; KERNEL.91
extern GLOBALHANDLE             ; KERNEL.21
extern GLOBALREALLOC            ; KERNEL.16

segment _DATA public align=16 class=DATA use16
        times 16 db 0           ; the instance data
s_log   db 'C:\PF', '0' + MODE, '.LOG', 0
s_start db 'start', 13, 10
s_ok    db 'ok', 13, 10
fh      dw 0
oldsp   dw 0
w       times 7 dw 0
group DGROUP _DATA

segment _TEXT public align=16 class=CODE use16
global start
start:
        push es
        push bx
        push cx
        mov ah, 3Ch
        xor cx, cx
        mov dx, s_log
        int 21h
        mov [fh], ax
        mov bx, ax
        mov cx, 7
        mov dx, s_start
        call put
%if MODE = 1
        mov ax, [ss:0FFFEh]
%elif MODE = 3
        push ds
        call far GLOBALHANDLE           ; AX = DGROUP's handle
        mov dx, ds
        lsl cx, dx                      ; its last byte
        mov si, cx
        add cx, 2001h
        push ax
        push word 0
        push cx
        push word 40h                   ; GMEM_ZEROINIT
        call far GLOBALREALLOC
        or ax, ax
        jz .end
        mov [oldsp], sp
        lea sp, [si + 1F00h]            ; (the segment's old end + 1F00h)
        push ax
        push ax
        pusha
        popa
        pop ax
        pop ax
        mov sp, [oldsp]
        mov bx, [fh]
        mov cx, 4
        mov dx, s_ok
        call put
.end:
%endif
        pop cx
        pop bx
        pop es
%if MODE = 4
        mov [w], sp
        sub sp, 100h
        sub bx, 400h
        mov [w + 2], sp
        mov [w + 4], bx
%endif
        call far INITTASK
%if MODE = 4
        mov [w + 6], cx
        mov ax, [0Ah]
        mov [w + 8], ax
        mov ax, [0Ch]
        mov [w + 10], ax
        mov ax, [0Eh]
        mov [w + 12], ax
        mov bx, [fh]
        mov cx, 14
        mov dx, w
        call put
%endif
%if MODE = 2
        mov ax, 5555h
        mov es, ax
%endif
        mov ax, 4C00h
        int 21h

; CX bytes at DS:DX to the log BX, made sure of on the disk
put:    mov ah, 40h
        int 21h
        mov ah, 68h
        int 21h
        ret
