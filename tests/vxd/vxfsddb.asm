; vxfsddb.asm - VXFS.386, the probe VxD that is a second local file system
; (w16's own, test only; tests/vxd/vxfs.c). No device ID, no services, no API;
; init order after the file system manager.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VXFS_DDB
VXFS_DDB:
        dd 0
        dw 030Ah
        dw 0
        db 1, 0
        dw 0
        db 'VXFS    '
        dd 0E0000000h
        dd vxfs_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY vxfs_ctl, _vxfs_control
        VXDCALL _vmm_profile_dec, 1, 0ABh

; ifs_register_local(procedure, version, first): IFSMGR's service 1 (C convention)
global _ifs_register_local
_ifs_register_local:
        push ebx
        push esi
        push edi
        push dword [esp + 24]
        push dword [esp + 24]
        push dword [esp + 24]
        int 20h
        dd 0484h << 16 | 1
        add esp, 12
        pop edi
        pop esi
        pop ebx
        ret
