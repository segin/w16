; vbelfb.asm - VBELFB.COM: a real-mode TSR that makes the VESA BIOS's
; modes with a linear frame buffer look like modes with the linear frame
; buffer only (VBE 2.0): after the BIOS's own 4F01h (return VBE mode
; information), a mode whose ModeAttributes have bit 7 (a linear frame
; buffer) and a PhysBasePtr gets bit 6 (no VGA-compatible windowed
; access) and no window A or B (attributes and segments 0). The modes
; themselves are untouched: 4F02h with bit 14 still sets them with the
; frame buffer. Run it before WIN (a batch file, or dropin.sh -c with a
; line before WIN): what a card without banked windows shows SVGA.DRV and
; the Display applet (boot-test case svgacpl, parts lfb and lfbstd).
; Field offsets: the VBE 2.0 ModeInfoBlock (ModeAttributes 0, WinAAttributes
; 2, WinBAttributes 3, WinASegment 8, WinBSegment 10, PhysBasePtr 40).
        bits 16
        cpu 8086
        org 100h

start:  jmp init

old10   dd 0

int10:  cmp ax, 4F01h
        je .info
        jmp far [cs:old10]
.info:  pushf
        call far [cs:old10]
        cmp ax, 004Fh
        jne .done
        test byte [es:di], 80h          ; a linear frame buffer
        jz .done
        cmp word [es:di + 40], 0
        jne .lfb
        cmp word [es:di + 42], 0
        je .done
.lfb:   or byte [es:di], 40h            ; the frame buffer only
        mov word [es:di + 2], 0         ; no window A or B
        mov word [es:di + 8], 0
        mov word [es:di + 10], 0
.done:  iret

init:   mov ax, 3510h
        int 21h
        mov [old10], bx
        mov [old10 + 2], es
        mov dx, int10
        mov ax, 2510h
        int 21h
        mov dx, msg
        mov ah, 9
        int 21h
        mov dx, (init - start + 100h + 15) / 16
        mov ax, 3100h
        int 21h

msg     db 'VBELFB: VBE modes with a linear frame buffer show it alone', 13, 10, '$'
