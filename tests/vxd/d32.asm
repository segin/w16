; d32.asm - T.D32, a driver for VXDLDR.386 to load (w16's own, test only;
; tests/vxd/vxld.c, tests/vxdldr.sh): the whole linear executable laid out by
; hand, so that each version has one thing different:
;   -dREFUSE    says no at the start     -dSTATIC  not one to be loaded (flag)
;   -dDDK=n     another DDK's version    -dWRAP    a resource of a 16-bit file
;   -dSOURCE=n  another kind of fixup    -dNAME='X' another module, -dID=n device
;   -dPAGED     the DDB in an object that may be paged
;   -dPAGETYPE=n the third page's     -dDDBNAME='X' the name in its DDB
; Objects: 1 code (DDB, report), 2 to start with, 3 data that stays, 4 for real
; mode, 5 data that may be paged, two pages, the second one zeros. The DDB's
; reference data is the report:
;   +0 starts, +4 ends, +8 EDI was the DDB, +0Ch set to 1: say no at the end,
;   +10h object 3, +14h object 5, +18h what object 2 wrote
        bits 32
        cpu 386
        org 0
%ifndef DDK
%define DDK 030Ah
%endif
%ifndef SOURCE
%define SOURCE 7
%endif
%ifndef NAME
%define NAME 'TDRV'
%endif
%ifndef ID
%define ID 7FE0h
%endif
%ifndef DDBNAME
%define DDBNAME 'TDrvName'
%endif
%ifndef PAGETYPE
%define PAGETYPE 3
%endif
%ifdef STATIC
%define MODFLAGS 28000h
%else
%define MODFLAGS 38000h
%endif
%ifdef PAGED
%define FLAGS1 2005h
%else
%define FLAGS1 2045h
%endif

mz:     db 'MZ'
        times 3Ch - ($ - mz) db 0
        dd new - mz
%ifdef WRAP
new:    db 'NE', 5, 0
        times 24h - ($ - new) db 0
        dw res - new                    ; resources
        dw resend - new                 ; resident names after them
        times 40h - ($ - new) db 0
res:    dw 4                            ; units of 16
        dw 8001h, 1                     ; another type first
        dd 0
        dw 0, 0, 0, 8001h, 0, 0
        dw 8014h, 2
        dd 0
        dw 1, 1, 0, 8002h, 0, 0         ; not number 1
        dw (le - mz) >> 4, 100h, 0, 8001h, 0, 0
        dw 0
resend: db 0
        align 16, db 0
%define BASE le
%else
%define BASE mz
new:
%endif
le:     db 'LE', 0, 0
        dd 0
        dw 2, 4
        dd 0, MODFLAGS, 4               ; 4 pages in the file
        dd 0, 0, 0, 0
        dd 1000h, pend4 - page4         ; page size, the last one's bytes
        dd fixend - fixpages, 0
        dd fixpages - objects, 0
        dd objects - le, 5, pagemap - le, 0
        dd 0, 0, names - le, entries - le
        dd 0, 0
        dd fixpages - le, fixups - le
        dd fixend - le, 0, fixend - le, 0
        dd page1 - BASE, 0
        times 0C0h - ($ - le) db 0
        dw ID, DDK
objects:
        dd oend1 - page1, 0, FLAGS1, 1, 1, 0
        dd oend2 - page2, 0, 2015h, 2, 1, 0
        dd 20h, 0, 2223h, 3, 1, 0       ; (more than the file has: zeros)
        dd 10h, 0, 0005h, 3, 1, 0
        dd 1800h, 0, 2023h, 4, 2, 0
pagemap:
        db 0, 0, 1, 0,  0, 0, 2, 0,  0, 0, 3, 0,  0, 0, 4, 0,  0, 0, 0, PAGETYPE
names:  db nameend - $ - 1, NAME
nameend: dw 0
        db 0
entries:
        db 1, 3
        dw 1
        db 3
        dd ddb - page1
        db 0
fixpages:
        dd fix1 - fixups, fix2 - fixups, fix3 - fixups, fix4 - fixups, fixend1 - fixups
fixups:
%macro FIX 4                            ; kind, where, object, offset
        db %1, 10h
        dw %2
        db %3
        dd %4
%endmacro
fix1:   FIX SOURCE, r_control - page1, 1, control - page1
        db 27h, 10h, 3                  ; three places, one target
        db 1
        dd report - page1
        dw r_ref - page1, r_rep1 - page1, r_rep2 - page1
        FIX 8, r_call - page1, 2, 0
        FIX 7, r_ddb - page1, 1, ddb - page1
        FIX 7, r_stay - page1, 3, 0
        db 7, 0                         ; a 16-bit target
        dw r_paged - page1
        db 5
        dw 0
fix2:   db 7, 50h                       ; a 16-bit object number
        dw r_rep3 - page2
        dw 1
        dd report - page1 + 18h
fix3:
fix4:   FIX 7, 0FF0h, 5, 1234h          ; (over the page's end Microsoft's spoils it: the next page's zeros)
fixend1:
fixend:
        align 512, db 0

page1:
ddb:    dd 0
        dw 030Ah, ID
        db 1, 2
        dw 0
        db DDBNAME
        dd 80000000h
r_control: dd 0
        dd 0, 0, 0, 0
r_ref:  dd 0
        dd 0, 0
report: dd 0, 0, 0, 0
r_stay: dd 0
r_paged: dd 0
        dd 0
control:
        cmp eax, 1Bh
        je c_init
        cmp eax, 1Ch
        je c_exit
        clc
        ret
c_init:  db 0BBh                         ; mov ebx, report
r_rep1: dd 0
        inc dword [ebx]
        db 81h, 0FFh                    ; cmp edi, ddb
r_ddb:  dd 0
        sete al
        mov [ebx + 8], al
        db 0E8h                         ; call object 2
r_call: dd 0
%ifdef REFUSE
        stc
%else
        clc
%endif
        ret
c_exit:  db 0BBh
r_rep2: dd 0
        inc dword [ebx + 4]
        cmp dword [ebx + 0Ch], 1        ; carry: 0
        cmc                             ; carry: 1 (or more)
        ret
oend1:  times 1000h - ($ - page1) db 0
page2:  db 0C7h, 05h                    ; mov dword [report + 18h], ...
r_rep3: dd 0
        dd 12345678h
        ret
oend2:  times 1000h - ($ - page2) db 0
page3:  db 'stays here', 0
        times 10h - ($ - page3) db 0EEh
        times 1000h - ($ - page3) db 0
page4:  
%assign i 0
%rep 1000h
        db (i * 7) & 255
%assign i i+1
%endrep
pend4:
