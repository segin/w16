; vxfddb.asm - VXF.386's DDB, entry points and dynamic links (tests/vxd/vxf.c)

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VXF_DDB
VXF_DDB:
        dd 0
        dw 030Ah
        dw 7FF5h
        db 1, 0
        dw 0
        db 'VXF     '
        dd 80000000h
        dd f_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY f_ctl, _f_control
        ENTRY f_event, _f_event                 ; an event: EDX its letter
        ENTRY f_later, _f_later                 ; a time-out
global _p_event, _p_later
_p_event: dd f_event
_p_later: dd f_later

        VXDCALL _v_cur_vm, 1, 1
        VXDCALL _v_reenter, 1, 6
        VXDCALL _v_sched_global, 1, 0Eh
        VXDCALL _v_sched_vm, 1, 0Fh
        VXDCALL _v_call_global, 1, 10h
        VXDCALL _v_call_vm, 1, 11h
        VXDCALL _v_call_prio, 1, 14h
        VXDCALL _v_cancel_prio, 1, 15h
        VXDCALL _v_ints_on, 1, 1Ah
        VXDCALL _v_ints_off, 1, 1Bh
        VXDCALL _v_begin_crit, 1, 1Fh
        VXDCALL _v_end_crit, 1, 20h
        VXDCALL _v_time_out, 1, 3Ch
        VXDCALL _v_nest, 1, 83h
        VXDCALL _v_resume, 1, 85h
        VXDCALL _v_nest_end, 1, 86h
        VXDCALL _v_save, 1, 8Dh
        VXDCALL _v_restore, 1, 8Eh
        VXDCALL _v_machine, 1, 0BBh
        VXDCALL _v_crit_no_block, 1, 0F1h
