; data.inc - initialised data.

patch_tab       dw to_rm.seg, cb_c0.seg, 0

msg_nomem       db 13, 10, '  Insufficient extended memory to run w16 in standard mode.'
                db 13, 10, 13, 10, '  Increase the amount of available extended memory.'
                db 13, 10, '$'
; (3.1's when XMS is missing, DOSX.EXE run directly; there it says Windows)
msg_noxms       db 13, 10, '  Cannot start w16 in standard mode.', 13, 10
                db '  Make sure you have installed HIMEM.SYS and that you have enough', 13, 10
                db '  extended memory for it.', 13, 10, '$'
; UNVERIFIED: 3.1's second lines for these two
msg_cpu         db 13, 10, '  Cannot start w16 in standard mode.', 13, 10
                db '  It needs an 80286 or later processor.', 13, 10, '$'
msg_v86         db 13, 10, '  Cannot start w16 in standard mode.', 13, 10
                db '  The memory manager that is running does not let programs use', 13, 10
                db '  protected mode (VCPI).', 13, 10, '$'
; (3.1's first line; its second says to run Windows Setup again)
msg_nokrnl      db 13, 10, '  Cannot find files needed to run w16 in standard mode.', 13, 10
                db 13, 10, '  KRNL386.EXE or KRNL286.EXE must be in the directory of DOSX.EXE, or', 13, 10
                db '  try starting w16 in 386 enhanced mode by typing win /3.', 13, 10, '$'
msg_noconv      db 13, 10, '  Insufficient conventional memory to run w16 in standard mode.', 13, 10
                db 13, 10, '  Free some conventional memory before starting w16.', 13, 10, '$'
msg_clientfault db 13, 10, '  Standard Mode: Fault outside of MS-DOS Extender.', 13, 10, 0
msg_hostfault   db 13, 10, '  Standard Mode: Fault in MS-DOS Extender.', 13, 10, 0
msg_dpmiret     db 'Standard Mode: Invalid DPMI return from ', 0  ; (DX9 24)
; the register line (1 = the next value in fx_vals as 4 hex digits)
fx_names        db 'EC=', 1, ' CS=', 1, ' IP=', 1, ' AX=', 1, ' BX=', 1, ' CX=', 1
                db ' DX=', 1, 13, 10, 'SI=', 1, ' DI=', 1, ' BP=', 1, ' DS=', 1
                db ' ES=', 1, ' SS=', 1, ' SP=', 1, 13, 10, 0
s_krnl386       db 'KRNL386.EXE', 0
s_krnl286       db 'KRNL286.EXE', 0
s_sysini        db 'SYSTEM.INI', 0
s_w16sec        db '[w16]', 0
s_largemem      db 'largememory', 0
s_stdsec        db '[standard]', 0
s_int28         db 'int28filter', 0
s_stacks        db 'stacks', 0
s_stksize       db 'stacksize', 0
s_netheap       db 'netheapsize', 0
; [standard]'s keys and where their numbers go
ini_std         dw s_int28, int28f, s_stksize, set_size, s_stacks, set_stacks
                dw s_netheap, net_kb, 0

optab           dw op_reflect, op_int31, op_int21, op_excdef, op_int10, op_int15
                dw op_int13, op_int2526, op_int33, op_int28
                dw op_netbios, op_vds
OP_COUNT        equ ($ - optab) / 2

; variables
imgseg          dw 0
idle28_left     dw 1    ; op_int28: INT 28h calls until the next goes to real mode
psp_seg         dw 0
imglin          dd 0
cpu_type        db 0
is386           db 0
xms_ok          db 0
xms_stock       db 0            ; [w16] LargeMemory=0: XMS 08h/09h only
ini_sec         db 0            ; ini_read: 1 in [w16], 2 in [standard]
                align 2
int28f          dw 0FFFEh       ; Int28Filter=; none given: int28_default
set_stacks      dw 12           ; Stacks=, StackSize=
set_size        dw STKSZ
hs_end          dw 0            ; the host stacks' sizes (stack_sizes)
h3_size         dw 0
rm_deep         dw 0
; NetBIOS (netbios.inc)
net_kb          dw 8            ; NetHeapSize=
nh_seg          dw 0            ; the heap, 0: there is none
nh_end          dw 0
; what each command does with its buffer (NC_*). Microsoft's DOSX has the
; same for all but 71h and 72h, the sends without an acknowledgement: it
; takes the first for unknown and passes the second's two buffers on
; untranslated (DX12 01), so that the driver sends DOS memory
nb_tab:
                db 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0   ; 00h
                db 4, 4, 4, 0, 8, 12, 12, 20, 0, 0, 0, 0, 0, 0, 0, 0   ; 10h
                db 8, 12, 8, 12, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0   ; 20h
                db 4, 4, 4, 12, 12, 24, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0   ; 30h
                db 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0   ; 40h
                db 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0   ; 50h
                db 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0   ; 60h
                db 4, 8, 20, 8, 4, 4, 4, 8, 12, 8, 12, 12, 12, 8, 0, 0   ; 70h
; the Virtual DMA Services' region
                align 2
vd_lin          dd 0
vd_len          dd 0
vd_phys         dd 0
vd_run          dd 0
vd_lin0         dd 0
vd_len0         dd 0
vd_fit          dd 0
vd_off          dw 0
; VCPI (vcpi.inc)
vcpi            db 0
vp_used         db 0            ; spare page tables taken (0800h)
vp_n            dw 0
vp_pg           dw 0
vp_phys         dd 0
vp_add          dd 0
vp_far          dd 0            ; the server's entry point
                dw G_VSRV
vp_desc         times 24 db 0
vp_mv           times 16 db 0
vsw             times 22 db 0
v_eax           dd 0
v_ebx           dd 0
v_esi           dd 0
v_sp            dw 0
ini_h           dw 0
ini_name        dw 0
exit_code       db 0
client_active   db 0
x_kind          db 0
a_move          db 0
wp_used         db 0
xms             dd 0
xms3            db 0            ; XMS 3.0's 88h/89h are used
xb_n            db 0            ; XMS blocks taken (xms_init)
xb_hcur         dw 0
xb_kb           dd 0
xms_kb          dd 0                    ; all blocks together
                align 2
xb_h            times XB_MAX dw 0       ; their handles, in address order
xb_lin          times XB_MAX dd 0       ; their linear addresses
xb_end          times XB_MAX dd 0       ; and ends
emb_lin         dd 0
emb_end         dd 0
ldt_lin         dd 0
idt_lin         dd 0
h3_lin          dd 0
pool_lin        dd 0
pool_last       dd 0
old2f           dd 0
old24           dd 0
kname           dw 0
exec_sp         dw 0
c_psp           dw 0
c_env           dw 0
c_ax            dw 0
c_bx            dw 0
c_cx            dw 0
c_dx            dw 0
c_si            dw 0
c_di            dw 0
c_bp            dw 0
c_ds            dw 0
c_ip            dw 0
c_cs            dw 0
c_ss            dw 0
c_sp            dw 0
c_fl            dw 0
c_dssel         dw 0
c_sssel         dw 0
c_envsel        dw 0
c_pspsel        dw 0
c_cssel         dw 0
dta_off         dw 0
dta_sel         dw 0
gdtr            dw 0, 0, 0
idtr            dw 0, 0, 0
rmidtr          dw 0, 0, 0
hs_top          dw 0
h3_top          dw 0
tb_top          dw 0
rmc_cur         dw 0
r286_sp         dw 0
x_ax            dw 0
x_fl            dw 0
x_idx           dw 0
x_i             dw 0
x_cs            dw 0
x_ss            dw 0
x_sp            dw 0
rm_fsv          dw 0                    ; real mode's FS and GS (to_rm)
rm_gsv          dw 0
cb_off          dw 0
cb_seg          dw 0
cb_max          dw 0
cb_cap          dw 0
cb_depth        dw 0
cb_lin          dd 0
cb_newcap       dw 0
cb_newlin       dd 0
ldt_head        dw 0
la_lo           dw 0                    ; ldt_alloc's ruled-out candidates
la_hi           dw 0
seg_next        dw 0
a_hdr           dd 0
a_new           dd 0
a_dst           dd 0
lc_src          dd 0
lc_dst          dd 0
lc_n            dw 0
exit_ax         dw 0
pending_msg     dw 0
did1605         db 0
exc_sp          dw 0
exc_ctx         dw 0                    ; the context of the exception being handled
exc_rfr         dd 0                    ; where its handler's RETF found the frame
exc_rip         dw 0                    ; and that RETF's address
exc_rcs         dw 0
rmx_depth       dw 0                    ; real-mode callbacks/hooks active
fx_vals:
fx_ec           dw 0
fx_cs           dw 0
fx_ip           dw 0
fx_ax           dw 0
fx_bx           dw 0
fx_cx           dw 0
fx_dx           dw 0
fx_si           dw 0
fx_di           dw 0
fx_bp           dw 0
fx_ds           dw 0
fx_es           dw 0
fx_ss           dw 0
fx_sp           dw 0
m48_hdr         dd 0
m48_sel         dw 0
st_ret          dw 0
clamp_l         dw 0
; the INT 21h and BIOS handlers' state between their real-mode calls,
; saved and restored around each call (st_save, st_restore)
                align 2
st_start:
fcb_tb          dw 0
p29_src         dw 0
rw_buf          dw 0
rw_size         dw 0
rw_done         dw 0
rw_n            dw 0
rw_lin          dd 0
io_n            dw 0
io_buf          dw 0
p5f_si          dw 0
p5f_di          dw 0
p4b_blk         times 14 db 0
bios_vec        db 0
                db 0
abs_pkt         dw 0
abs_sel         dw 0
abs_off         dw 0
abs_n           dw 0
abs_sec         dd 0
abs_ss          dw 0
abs_tb          dw 0
abs_k           dw 0
abs_big         dw 0
c13_spt         dw 0
c13_sec         dw 0
c13_cyl         dw 0
c13_head        db 0
c13_hmax        db 0
st_end:
