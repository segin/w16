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

        ENTRY ne_ctl, _ne_control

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

; NDIS (device 28h)
        VXDCALL _ndis_version, 28h, 0
        VXDCALLC _nd_open_config, 28h, 5, 3
        VXDCALLC _nd_read_config, 28h, 6, 5
        VXDCALLC _nd_close_config, 28h, 7, 1
        VXDCALLC _nd_alloc, 28h, 0Ah, 4
        VXDCALLC _nd_free, 28h, 0Bh, 3
        VXDCALLC _nd_set_timer, 28h, 0Ch, 2
        VXDCALLC _nd_cancel_timer, 28h, 0Dh, 2
        VXDCALLC _nd_stall, 28h, 0Eh, 1
        VXDCALLC _nd_interrupt, 28h, 0Fh, 10
        VXDCALLC _nd_no_interrupt, 28h, 10h, 1
        VXDCALLC _nd_wrapper, 28h, 31h, 4
        VXDCALLC _nd_register_mac, 28h, 33h, 6
        VXDCALLC _nd_register_adapter, 28h, 35h, 6
        VXDCALLC _nd_deregister_adapter, 28h, 36h, 1
        VXDCALLC _nd_sent, 28h, 39h, 3
        VXDCALLC _nd_receive, 28h, 3Dh, 8
        VXDCALLC _nd_received, 28h, 3Eh, 1
        VXDCALLC _nd_status, 28h, 3Fh, 4
        VXDCALLC _nd_status_done, 28h, 40h, 1
        VXDCALLC _nd_network_address, 28h, 44h, 4
        VXDCALLC _nd_log, 28h, 45h, 4
