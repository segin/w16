; wsockd.asm - WSOCK.386's DDB, entry points and dynamic links (w16's own;
; ARCHITECTURE.md 12.37). DDB as the specification of Microsoft TCP/IP-32
; 3.11b's has it: "WSOCK", device 003Eh, 1.00, SDK 3.11, init order 54006001h
; (behind VTDI), 5 services, one API for V86 and protected mode.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global WSOCK_DDB, _WSOCK_DDB
WSOCK_DDB:
_WSOCK_DDB:
        dd 0
        dw 030Bh
        dw 003Eh
        db 1, 0
        dw 0
        db 'WSOCK   '
        dd 54006001h
        dd ws_ctl
        dd ws_api, ws_api, 0, 0, 0
        dd services
        dd 5
extern _svc_signal, _svc_signal_all
services:
        dd version, ws_register, ws_deregister, _svc_signal, _svc_signal_all

        ENTRY ws_ctl, _wsock_control
        ENTRY ws_api, _wsock_api
        ENTRY ws_register, _svc_register        ; registers: EAX, EBX, ECX
        ENTRY ws_deregister, _svc_deregister    ; EAX
        ENTRY ev_post, _post                    ; an event in a VM
        ENTRY ev_again, _post                   ; a time-out: once more
global _p_post, _p_again
_p_post: dd ev_post
_p_again: dd ev_again
version:
        mov eax, 100h
        clc
        ret

        VXDCALL _vmm_cur_vm, 1, 1
        VXDCALL _vmm_event, 1, 14h
        VXDCALL _vmm_timeout, 1, 3Dh
        VXDCALL _vmm_far_call, 1, 48h
        VXDCALL _vmm_push, 1, 4Dh
        VXDCALLC _vmm_sel_flat, 1, 6Eh, 3
        VXDCALL _vmm_nest, 1, 83h
        VXDCALL _vmm_resume, 1, 85h
        VXDCALL _vmm_nest_end, 1, 86h
        VXDCALL _vmm_save_client, 1, 8Dh
        VXDCALL _vmm_restore_client, 1, 8Eh
        VXDCALL _real_version, 484h, 0
        VXDCALLC _real_getheap, 484h, 0Dh, 1
        VXDCALLC _real_retheap, 484h, 0Eh, 1
        VXDCALLC _real_fillspare, 484h, 11h, 0
        VXDCALLC _heap_vmm, 1, 4Fh, 2
