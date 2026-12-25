; vipd.asm - VIP.386's DDB, entry points, dynamic links and checksum (w16's
; own; ARCHITECTURE.md 12.33). DDB as the specification of Microsoft
; TCP/IP-32 3.11b's has it: "VIP", device 0489h, 3.00, SDK 3.11, init order
; 54008000h (after VTDI, before VTCP), 7 services, a V86 API (PING's).

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VIP_DDB, _VIP_DDB
VIP_DDB:
_VIP_DDB:
        dd 0
        dw 030Bh
        dw 0489h
        db 3, 0
        dw 0
        db 'VIP     '
        dd 54008000h
        dd ip_ctl
        dd ip_v86, 0, 0, 0, 0
        dd services
        dd 7
; services 1 to 6 have the C calling convention
extern _svc_getinfo, _svc_register, _svc_arpdriver, _svc_setaddr, _svc_echo, _svc_dhcp
services:
        dd version, _svc_getinfo, _svc_register, _svc_arpdriver, _svc_setaddr, _svc_echo, _svc_dhcp

        ENTRY ip_ctl, _vip_control
        ENTRY ip_v86, _vip_api
        ENTRY msg_done, _said
global _p_said
_p_said: dd msg_done
version:
        mov ax, 100h
        clc
        ret

        VXDCALL _vmm_time, 1, 3Fh
        VXDCALL _vmm_create_sem, 1, 25h
        VXDCALL _vmm_destroy_sem, 1, 26h
        VXDCALL _vmm_wait_sem, 1, 27h
        VXDCALL _vmm_signal_sem, 1, 28h
        VXDCALL _vmm_cur_vm, 1, 1
        VXDCALL _vmm_sys_vm, 1, 3
        VXDCALL _vmm_map_flat, 1, 1Ch
        VXDCALLC _vmm_sel_flat, 1, 6Eh, 3
        VXDCALL _vmm_profile_string, 1, 0B3h
        VXDCALL _shell_message, 17h, 3
        VXDCALL _real_version, 484h, 0
        VXDCALLC _real_getheap, 484h, 0Dh, 1
        VXDCALLC _real_retheap, 484h, 0Eh, 1
        VXDCALLC _real_fillspare, 484h, 11h, 0
        VXDCALLC _heap_vmm, 1, 4Fh, 2
        VXDCALL _vtdi_version, 488h, 0
        VXDCALLC _td_start, 488h, 1, 4
        VXDCALLC _td_schedule, 488h, 3, 2
        VXDCALLC _td_block, 488h, 5, 1
        VXDCALLC _td_signal, 488h, 6, 2
; NDIS 3.0
        VXDCALLC _nd_alloc_pool, 28h, 16h, 4
        VXDCALLC _nd_alloc_packet, 28h, 18h, 3
        VXDCALLC _nd_reinit, 28h, 19h, 1
        VXDCALLC _nd_chain, 28h, 24h, 2
        VXDCALLC _nd_register, 28h, 29h, 4
        VXDCALLC _nd_open, 28h, 2Bh, 11
        VXDCALLC _nd_close, 28h, 2Ch, 2
        VXDCALLC _nd_send, 28h, 2Dh, 3
        VXDCALLC _nd_transfer, 28h, 2Eh, 7
        VXDCALLC _nd_request, 28h, 30h, 3
; cksum(p, n, sum): n bytes more, 32 bits with the carries added
global _cksum, _cksum_end, _copy, _zero
_cksum: push esi
        mov esi, [esp + 8]
        mov ecx, [esp + 12]
        mov eax, [esp + 16]
        push ecx
        shr ecx, 2
        jz .rest
        clc
.d:     adc eax, [esi]
        lea esi, [esi + 4]
        dec ecx                         ; (keeps the carry)
        jnz .d
        adc eax, 0
.rest:  pop ecx
        test cl, 2
        jz .byte
        movzx edx, word [esi]
        add esi, 2
        add eax, edx
        adc eax, 0
.byte:  test cl, 1
        jz .out
        movzx edx, byte [esi]
        add eax, edx
        adc eax, 0
.out:   pop esi
        ret
_cksum_end:
        mov eax, [esp + 4]
        mov edx, eax
        shr edx, 16
        and eax, 0FFFFh
        add eax, edx
        mov edx, eax
        shr edx, 16
        add eax, edx
        and eax, 0FFFFh
        ret

_copy:  push esi
        push edi
        mov edi, [esp + 12]
        mov esi, [esp + 16]
        mov ecx, [esp + 20]
        cld
        mov edx, ecx
        shr ecx, 2
        rep movsd
        mov ecx, edx
        and ecx, 3
        rep movsb
        pop edi
        pop esi
        ret
_zero:  push edi
        mov edi, [esp + 8]
        mov ecx, [esp + 12]
        xor eax, eax
        cld
        mov edx, ecx
        shr ecx, 2
        rep stosd
        mov ecx, edx
        and ecx, 3
        rep stosb
        pop edi
        ret
