; vtcpd.asm - VTCP.386's DDB, entry points, dynamic links and checksum (w16's
; own; ARCHITECTURE.md 12.33). DDB as the specification of Microsoft
; TCP/IP-32 3.11b's has it: "VTCP", device 048Ah, 3.00, SDK 3.11, init order
; 5400A000h (after VTDI and VIP, before VDHCP and VNBT), one service, a V86 API.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VTCP_DDB, _VTCP_DDB
VTCP_DDB:
_VTCP_DDB:
        dd 0
        dw 030Bh
        dw 048Ah
        db 3, 0
        dw 0
        db 'VTCP    '
        dd 5400A000h
        dd tcp_ctl
        dd tcp_v86, 0, 0, 0, 0
        dd services
        dd 1
services:
        dd version

        ENTRY tcp_ctl, _tcp_control
        ENTRY tcp_v86, _tcp_api
version:
        mov ax, 100h
        clc
        ret

        VXDCALL _vmm_time, 1, 3Fh
        VXDCALL _vtd_real_time, 5, 7
        VXDCALL _vmm_cur_vm, 1, 1
        VXDCALL _vmm_map_flat, 1, 1Ch
        VXDCALLC _vmm_sel_flat, 1, 6Eh, 3
        VXDCALL _vmm_profile_int, 1, 0ABh
        VXDCALL _vmm_profile_bool, 1, 0B1h
        VXDCALL _real_version, 484h, 0
        VXDCALLC _real_getheap, 484h, 0Dh, 1
        VXDCALLC _real_retheap, 484h, 0Eh, 1
        VXDCALLC _real_fillspare, 484h, 11h, 0
        VXDCALLC _heap_vmm, 1, 4Fh, 2
        VXDCALL _vtdi_version, 488h, 0
        VXDCALLC _td_start, 488h, 1, 4
        VXDCALLC _td_schedule, 488h, 3, 2
        VXDCALLC _td_register, 488h, 7, 2
        VXDCALL _vip_version, 489h, 0
        VXDCALLC _ip_getinfo, 489h, 1, 2
        VXDCALLC _ip_register, 489h, 2, 5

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
