; ne2000d.asm - NE2000.386's DDB, entry point and links to NDIS (w16's own;
; ARCHITECTURE.md 12.41): init order 54004000h, behind NDIS, before the
; protocols. No services, no API, no device number.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global NE2000_DDB, _NE2000_DDB
NE2000_DDB:
_NE2000_DDB:
        dd 0
        dw 030Bh
        dw 0
        db 3, 0
        dw 0
        db 'NE2000  '
        dd 54004000h
        dd ne_ctl
        dd 0, 0, 0, 0, 0
        dd 0
        dd 0

        ENTRY ne_ctl, _card_control

; insw(port, to, words), outsw(port, from, words)
global _ins_w, _outs_w
_ins_w: push edi
        mov edx, [esp + 8]
        mov edi, [esp + 12]
        mov ecx, [esp + 16]
        cld
        rep insw
        pop edi
        ret
_outs_w:
        push esi
        mov edx, [esp + 8]
        mov esi, [esp + 12]
        mov ecx, [esp + 16]
        cld
        rep outsw
        pop esi
        ret

%include "cardlink.inc"
