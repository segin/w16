; lptsim.asm - LPTSIM.COM, a printer whose state can be set, for Print
; Manager's tests (tests/printmancmp.sh PE*, ARCHITECTURE.md 15.18). Run
; before Windows: LPT1's base in the BIOS data area, which COMM.DRV takes,
; becomes 3FEh, so that its status port is 3FFh, COM1's scratch register: it
; reads as it was written. Its data and control ports (3FEh, 400h) take
; anything. PRJ.EXE /L writes another state (tests/apps/prj.c).
;
; nasm -f bin
        cpu     8086
        org     100h

        mov     ax, 40h
        mov     es, ax
        mov     word [es:8], 3FEh
        mov     dx, 3FFh
        mov     al, 0DFh                ; not busy, selected, paper, no error
        out     dx, al
        mov     ax, 4C00h
        int     21h
