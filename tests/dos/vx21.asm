; vx21.asm - VX21.COM: SSE and x87 state in a DOS box (ARCHITECTURE.md
; 12.26; tests/sseprobe.sh with TK99, tests/apps/tk99.c). It loads its own
; pattern into XMM7 and its own number into x87 ST0 (after FNINIT, which
; would also empty another VM's x87 stack were the state shared), gives
; its time slice away 400 times (INT 2Fh AX=1680h: the System VM runs
; TK99, which holds other values in the same registers), then reads both
; back and writes C:\VX21.TXT:
;   VX21 sse=S xmm7=ok|bad x87=ok|bad
; (S: CPUID's SSE bit; without SSE only x87 is checked, "xmm7=none").
; An FNOP comes before each use of XMM7: it takes exception 7, which the
; VMM's lazy switch needs (fpu.c); Intel's processors raise it for SSE
; instructions too, DOSBox-X only for x87 ones (not SSE's, not WAIT), so
; its first MOVUPS would write the other VM's XMM7 before that VM's state
; was saved.

        cpu katmai
        bits 16
        org 100h

start:  mov byte [sse], '0'
        ; CPUID there? (EFLAGS.ID)
        pushfd
        pop eax
        mov ecx, eax
        xor eax, 200000h
        push eax
        popfd
        pushfd
        pop eax
        push ecx
        popfd
        cmp eax, ecx
        je .nocpuid
        mov eax, 1
        cpuid
        bt edx, 25
        jnc .nocpuid
        mov byte [sse], '1'
.nocpuid:
        cmp byte [sse], '1'
        jne .x87
        fnop                            ; (the state switched first: see above)
        movups xmm7, [pat]
.x87:   fninit
        fild word [num]
        mov cx, 400
.l:     push cx
        mov ax, 1680h
        int 2Fh
        pop cx
        loop .l
        cmp byte [sse], '1'
        jne .nox
        fnop                            ; (exception 7 first: DOSBox-X raises none for SSE's own)
        movups [got], xmm7
        mov si, pat
        mov di, got
        mov cx, 16
        repe cmpsb
        je .xok
        mov word [xres], 'ba'
        mov byte [xres + 2], 'd'
        jmp .xd
.xok:   mov word [xres], 'ok'
        mov byte [xres + 2], ' '
        jmp .xd
.nox:   mov word [xres], 'no'
        mov word [xres + 2], 'ne'
.xd:    fistp word [back]
        mov ax, [back]
        cmp ax, [num]
        je .fok
        mov word [fres], 'ba'
        mov byte [fres + 2], 'd'
        jmp .w
.fok:   mov word [fres], 'ok'
        mov byte [fres + 2], ' '
.w:     mov ah, 3Ch
        xor cx, cx
        mov dx, fname
        int 21h
        jc .x
        mov bx, ax
        mov ah, 40h
        mov cx, line_end - line
        mov dx, line
        int 21h
        mov ah, 3Eh
        int 21h
.x:     mov ax, 4C00h
        int 21h

fname   db 'C:\VX21.TXT', 0
num     dw 5678
back    dw 0
        align 16
pat     db 'VX21 own pattern'
got     times 16 db 0
line    db 'VX21 sse='
sse     db '0'
        db ' xmm7='
xres    db 'xxxx'
        db ' x87='
fres    db 'xxx'
        db 13, 10
line_end:
