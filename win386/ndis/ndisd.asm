; ndisd.asm - NDIS.386's DDB, service table, entry points and dynamic links
; (w16's own; ARCHITECTURE.md 12.40). DDB as the specification of WfW 3.11's
; has it: "NDIS", device 0028h, 3.00, SDK 3.11, init order 54002000h (before
; the cards' drivers and the protocols), 81 services, one API for V86 and
; protected mode.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global NDIS_DDB, _NDIS_DDB
NDIS_DDB:
_NDIS_DDB:
        dd 0
        dw 030Bh
        dw 0028h
        db 3, 0
        dw 0
        db 'NDIS    '
        dd 54002000h
        dd ndis_ctl
        dd ndis_api, ndis_api, 0, 0, 0
        dd services
        dd 81

; services 1 to 50h have the C calling convention
services:
        dd version
%macro SVC 1-*
%rep %0
extern _Ndis%1
        dd _Ndis%1
%rotate 1
%endrep
%endmacro
        SVC AllocateSpinLock, FreeSpinLock, AcquireSpinLock, ReleaseSpinLock
        SVC OpenConfiguration, ReadConfiguration, CloseConfiguration, ReadEisaSlotInformation
        SVC ReadMcaPosInformation, AllocateMemory, FreeMemory, SetTimer
        SVC CancelTimer, StallExecution, InitializeInterrupt, RemoveInterrupt
        SVC SynchronizeWithInterrupt, OpenFile, MapFile, UnmapFile
        SVC CloseFile, AllocatePacketPool, FreePacketPool, AllocatePacket
        SVC ReinitializePacket, FreePacket, QueryPacket, AllocateBufferPool
        SVC FreeBufferPool, AllocateBuffer, CopyBuffer, FreeBuffer
        SVC QueryBuffer, GetBufferPhysicalAddress, ChainBufferAtFront, ChainBufferAtBack
        SVC UnchainBufferAtFront, UnchainBufferAtBack, GetNextBuffer, CopyFromPacketToPacket
        SVC RegisterProtocol, DeregisterProtocol, OpenAdapter, CloseAdapter
        SVC Send, TransferData, Reset, Request
        SVC InitializeWrapper, TerminateWrapper, RegisterMac, DeregisterMac
        SVC RegisterAdapter, DeregisterAdapter, CompleteOpenAdapter, CompleteCloseAdapter
        SVC CompleteSend, CompleteTransferData, CompleteReset, CompleteRequest
        SVC IndicateReceive, IndicateReceiveComplete, IndicateStatus, IndicateStatusComplete
        SVC CompleteQueryStatistics, EqualString, RegisterAdapterShutdownHandler, ReadNetworkAddress
        SVC WriteErrorLogEntry, MapIoSpace, DeregisterAdapterShutdownHandler, AllocateSharedMemory
        SVC FreeSharedMemory, AllocateDmaChannel, SetupDmaTransfer, CompleteDmaTransfer
        SVC ReadDmaCounter, FreeDmaChannel, UnmapIoSpace, QueryGlobalStatistics

version:                                ; (Microsoft's ORs it into EAX)
        mov eax, 300h
        clc
        ret

        ENTRY ndis_ctl, _ndis_control
        ENTRY ndis_api, _ndis_call
        ENTRY ndis_irq, _ndis_interrupt         ; from VPICD: EAX the interrupt's handle

; the deferred part of an interrupt, a timer: EDX whose; the driver's
; procedure runs with interrupts on
extern _ndis_deferred, _ndis_timed
%macro EVENT 2
%1:     pushad
        pushfd
        cld
        sti
        push edx
        call %2
        add esp, 4
        popfd
        popad
        ret
%endmacro
        EVENT ndis_dpc, _ndis_deferred
        EVENT ndis_tmr, _ndis_timed
global _p_ndis_irq, _p_ndis_dpc, _p_ndis_tmr
_p_ndis_irq: dd ndis_irq
_p_ndis_dpc: dd ndis_dpc
_p_ndis_tmr: dd ndis_tmr

; page_run(n, max physical page, *physical): n pages in one piece, fixed and
; zeroed: their address, 0: none
global _page_run
_page_run:
        push ebx
        push esi
        push edi
        push ebp
        mov ecx, [esp + 20]
        mov eax, [esp + 24]
        mov edx, [esp + 28]
        push dword 0Fh                  ; zeroed, aligned, in one piece, fixed
        push edx
        push eax
        push dword 0
        push dword 0
        push dword 0
        push dword 1                    ; the system's
        push ecx
        int 20h
        dd 10053h                       ; _PageAllocate
        add esp, 32
        or eax, eax
        jz .out
        mov eax, edx
.out:   pop ebp
        pop edi
        pop esi
        pop ebx
        ret

        VXDCALL _vmm_cur_vm, 1, 1
        VXDCALL _vmm_schedule_global, 1, 0Eh
        VXDCALL _vmm_map_flat, 1, 1Ch
        VXDCALL _vmm_begin_crit, 1, 1Fh
        VXDCALL _vmm_end_crit, 1, 20h
        VXDCALL _vmm_create_sem, 1, 25h
        VXDCALL _vmm_destroy_sem, 1, 26h
        VXDCALL _vmm_wait_sem, 1, 27h
        VXDCALL _vmm_signal_sem, 1, 28h
        VXDCALL _vmm_time_slice, 1, 38h
        VXDCALL _vmm_time_out, 1, 3Ch
        VXDCALL _vmm_cancel_time_out, 1, 3Eh
        VXDCALL _vmm_time, 1, 3Fh
        VXDCALLC _vmm_heap_alloc, 1, 4Fh, 2
        VXDCALLC _vmm_heap_free, 1, 51h, 2
        VXDCALLC _vmm_page_free, 1, 55h, 2
        VXDCALLC _vmm_page_table, 1, 61h, 4
        VXDCALLC _vmm_phys_linear, 1, 6Ch, 3
        VXDCALL _vmm_nest_v86, 1, 82h
        VXDCALL _vmm_exec_int, 1, 84h
        VXDCALL _vmm_nest_end, 1, 86h
        VXDCALL _vmm_save_client, 1, 8Dh
        VXDCALL _vmm_restore_client, 1, 8Eh
        VXDCALLC _vmm_temp_v86, 1, 0A9h, 2
        VXDCALLC _vmm_temp_v86_free, 1, 0AAh, 0
        VXDCALL _vmm_profile_string, 1, 0B3h
        VXDCALL _vmm_config_dir, 1, 0B7h
        VXDCALL _vmm_machine_info, 1, 0BBh
        VXDCALL _vpicd_virtualize, 3, 1
        VXDCALL _vpicd_eoi, 3, 4
        VXDCALL _vpicd_mask, 3, 8
        VXDCALL _vpicd_unmask, 3, 9
        VXDCALL _vpicd_default, 3, 11h
