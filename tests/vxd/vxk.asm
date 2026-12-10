; vxk.asm - VXK.386, a probe VxD (w16's own, test only): what the block
; device virtual device BLOCKDEV (0010h) answers (ARCHITECTURE.md 12.25).
; Loaded with "device=vxk.386" in SYSTEM.INI [386Enh] under Windows 3.1's
; WIN386 or w16's, init order 41000000h (just after BLOCKDEV's
; 40000000h), it writes lines starting "VXK " to COM1 (DOSBox-X
; serial1=file):
;   - at Sys_Critical_Init: BlockDev_Get_Version; the device list
;     (BlockDev_Get_Device_List, each descriptor's fields); Find_Int13_Drive
;     for drives 80h, 81h, 00h and 85h; then three block devices of its own
;     registered (BlockDev_Register_Device): A (serial commands), C (not
;     serial), B (an INT 13h drive 85h, which no BIOS has), and the list
;     and A's descriptor after each (its bytes past the fixed
;     fields filled with EEh before: what BLOCKDEV keeps there);
;     Synchronous_Command 1 and 7 to A (its procedure answers EAX
;     11112222h, EDX 33334444h, carry clear); Send_Command of a chain of two command
;     blocks to A and to C, each Command_Complete'd by the probe in turn
;     (its command procedure only logs): which block reaches the command
;     procedure when, with which registers, what is in the blocks (their
;     reserved dwords filled with EEh before), and when each completion
;     procedure is called;
;   - at Device_Init and Init_Complete: a further device's
;     Register_Device (carry: whether it is still taken; at Sys_VM_Init
;     Windows 3.1 did not come up: its service is init code);
;   - at Device_Init, with INT13 (0020h) loaded: Int13_Get_Version, and
;     every call of INT13's services 1-4 from then on (Hook_Device_Service:
;     BLOCKDEV's calls, registers in);
;   - every V86 INT 2Fh AX=1607h with BX=0010h (Hook_V86_Int_Chain at
;     Sys_Critical_Init): the device callouts BLOCKDEV's FastDisk API
;     names (Hw_Detect_Start/End, Int13_Chain_Check), CX and DX.
; Sources: the Windows 3.1 DDK's Virtual Device Adaptation Guide (FastDisk
; Device, the BlockDev services and structures, Hook_V86_Int_Chain), the
; DDB layout as win386/vmm/ddb.asm. Black box: only the probe's own
; descriptors and blocks and what BLOCKDEV hands its procedures.

        bits 32

COM1    equ 3F8h

; the DDK's BlockDev_Device_Descriptor
BDD_NEXT        equ 00h
BDD_MAJ         equ 04h
BDD_MIN         equ 05h
BDD_TYPE        equ 06h
BDD_I13         equ 07h
BDD_FLAGS       equ 08h
BDD_NAME        equ 0Ch
BDD_MAXSEC      equ 10h
BDD_SECSIZE     equ 18h
BDD_HEADS       equ 1Ch
BDD_CYLS        equ 20h
BDD_SPT         equ 24h
BDD_SYNC        equ 28h
BDD_CMD         equ 2Ch
BDD_HWINT       equ 30h
BDD_RES         equ 34h
BDD_SIZE        equ 80h             ; the probe's: the reserved part generous

; the DDK's BlockDev_Command_Block
BCB_NEXT        equ 00h
BCB_CMD         equ 04h
BCB_STATUS      equ 06h
BCB_FLAGS       equ 08h
BCB_CPLT        equ 0Ch
BCB_SECTOR      equ 10h
BCB_COUNT       equ 18h
BCB_BUF         equ 1Ch
BCB_RCLIENT     equ 20h
BCB_RBD         equ 24h
BCB_RFD         equ 28h
BCB_SIZE        equ 2Ch

; (UNVERIFIED values: blockdev.inc as recalled; the log shows which are
; taken)
BDF_INT13       equ 01h
BDCF_HIGH       equ 01h
BDC_CANCEL      equ 03h
BDF_WRITE       equ 02h
BDF_SERIAL      equ 10h
BDT_OTHER       equ 07h

%define BD(n) ((0010h << 16) | (n))

; MSG text: write a line's start
%macro MSG 1
        push eax
        push esi
        mov esi, %1
        call puts
        pop esi
        pop eax
%endmacro

segment _TEXT public align=16 class=CODE use32 flat
global VXK_DDB
VXK_DDB:
        dd 0                    ; DDB_Next
        dw 030Ah                ; DDB_SDK_Version
        dw 0                    ; DDB_Req_Device_Number: Undefined_Device_ID
        db 1, 0                 ; DDB_Dev_Major_Version, Minor
        dw 0                    ; DDB_Flags
        db 'VXK     '           ; DDB_Name
        dd 41000000h            ; DDB_Init_Order: right after BLOCKDEV
        dd vxk_control          ; DDB_Control_Proc
        dd 0, 0, 0, 0, 0        ; APIs, their CS:IPs, reference data
        dd 0                    ; DDB_Service_Table_Ptr
        dd 0                    ; DDB_Service_Table_Size

vxk_control:
        pushad
        cmp eax, 0              ; Sys_Critical_Init
        jne .n0
        call crit_init
        jmp .x
.n0:    cmp eax, 1              ; Device_Init
        jne .n1
        call int13_probe
        mov esi, msg_reg_di
        mov edi, bdd_d1
        call reg_late
        jmp .x
.n1:    cmp eax, 2              ; Init_Complete
        jne .n2
        mov esi, msg_reg_ic
        mov edi, bdd_d2
        call reg_late
        jmp .x
.n2:
.x:     popad
        clc
        ret

;  INT13 (0020h), when loaded (device=*int13): Int13_Get_Version, and
; BLOCKDEV's calls of INT13's services 1-4 from then on (Hook_Device_Service)
%define I13(n) ((0020h << 16) | (n))
int13_probe:
        MSG msg_i13v
        xor eax, eax
        stc
        int 20h
        dd I13(0)               ; Int13_Get_Version
        call regs_line
%assign k 1
%rep 4
        mov eax, I13(k)
        mov esi, i13hook %+ k
        int 20h
        dd 00010090h            ; Hook_Device_Service
        mov [i13prev %+ k], esi
        MSG msg_i13h
        call regs_line
%assign k k+1
%endrep
        ret

%assign k 1
%rep 4
i13hook %+ k:
        pushfd
        MSG msg_i13c %+ k
        popfd
        call regs_line
%if k == 2
        ; Translate_VM_Int: the VM's INT 13h (client AX, BX, CX, DX, ES,
        ; flags) before and after INT13's answer
        call i13_client
        call [i13prev %+ k]
        pushfd
        MSG msg_i13after
        popfd
        call i13_client
        ret
%else
        jmp [i13prev %+ k]
%endif
%assign k k+1
%endrep

; the client's INT 13h registers (EBP: Client_Reg_Struc)
i13_client:
        pushfd
        pushad
        MSG msg_i13cl
        mov eax, [ebp + 1Ch]
        call puthex
        MSG msg_ebx
        mov eax, [ebp + 10h]
        call puthex
        MSG msg_ecx
        mov eax, [ebp + 18h]
        call puthex
        MSG msg_edx
        mov eax, [ebp + 14h]
        call puthex
        MSG msg_es
        movzx eax, word [ebp + 38h]
        call puthex
        MSG msg_cf
        mov eax, [ebp + 2Ch]
        call puthex
        call crlf
        popad
        popfd
        ret

;  ---- built with FASTDISK (VXKD.386): an INT 13h FastDisk for drive 81h
; (16 heads, 63 sectors a track, 4 cylinders: tests/inputrun.sh's
; INPUTRUN_HDD2, tests/int13probe.sh), serial commands: a read gives byte j of sector s as
; (s * 7 + j) & 0FFh, but for the sectors written before (four kept),
; which read back as written; a verify moves nothing; a command whose
; first sector is even completes inside the command procedure, an odd
; one 10 ms later (Set_Global_Time_Out). Each command is logged.
%ifdef FASTDISK
D80_CYLS        equ 4
d80_register:
        mov edi, bdd_80
        mov esi, name_80
        mov eax, BDF_WRITE | BDF_SERIAL | BDF_INT13
        call bdd_fill
        mov byte [bdd_80 + BDD_TYPE], 5
        mov byte [bdd_80 + BDD_I13], 81h
        mov dword [bdd_80 + BDD_MAXSEC], D80_CYLS * 16 * 63 - 1
        mov dword [bdd_80 + BDD_HEADS], 16
        mov dword [bdd_80 + BDD_CYLS], D80_CYLS
        mov dword [bdd_80 + BDD_SPT], 63
        mov dword [bdd_80 + BDD_CMD], d80_cmd
        MSG msg_reg80
        mov edi, bdd_80
        int 20h
        dd BD(1)
        call regs_line
        ret

; EDI the BDD, ESI the block
d80_cmd:
        pushad
        MSG msg_d80
        movzx eax, word [esi + BCB_CMD]
        call puthex
        MSG msg_sec
        mov eax, [esi + BCB_SECTOR]
        call puthex
        MSG msg_cnt
        mov eax, [esi + BCB_COUNT]
        call puthex
        MSG msg_fl
        mov eax, [esi + BCB_FLAGS]
        call puthex
        call crlf
        movzx eax, word [esi + BCB_CMD]
        cmp eax, 0
        je .read
        cmp eax, 1
        je .write
        jmp .done
.read:  mov ebx, [esi + BCB_SECTOR]
        mov ecx, [esi + BCB_COUNT]
        mov edi, [esi + BCB_BUF]
.rs:    jecxz .done
        push ecx
        call d80_slot                   ; EBX the sector -> EDX its slot or 0
        test edx, edx
        jz .pat
        push esi
        mov esi, edx
        mov ecx, 512
        rep movsb
        pop esi
        jmp .rn
.pat:   xor edx, edx
.pb:    mov eax, ebx
        imul eax, 7
        add eax, edx
        stosb
        inc edx
        cmp edx, 512
        jb .pb
.rn:    pop ecx
        inc ebx
        dec ecx
        jmp .rs
.write: mov ebx, [esi + BCB_SECTOR]
        mov ecx, [esi + BCB_COUNT]
        push esi
        mov esi, [esi + BCB_BUF]
.ws:    jecxz .wd
        push ecx
        call d80_slot_new               ; EBX -> EDI a slot for it (or 0)
        mov ecx, 512
        test edi, edi
        jz .wskip
        rep movsb
        jmp .wn
.wskip: add esi, 512
.wn:    pop ecx
        inc ebx
        dec ecx
        jmp .ws
.wd:    pop esi
.done:  mov word [esi + BCB_STATUS], 0
        test byte [esi + BCB_SECTOR], 1
        jnz .late
        mov edi, bdd_80
        int 20h
        dd BD(5)                        ; BlockDev_Command_Complete
        popad
        ret
.late:  mov eax, 10
        mov edx, esi
        mov esi, d80_late
        int 20h
        dd 0001003Ch                    ; Set_Global_Time_Out
        popad
        ret

; the time-out: EDX the block
d80_late:
        pushad
        MSG msg_late
        mov eax, edx
        call puthex
        call crlf
        mov esi, edx
        mov edi, bdd_80
        int 20h
        dd BD(5)
        popad
        ret

; EBX a sector: EDX its written data, 0 if none
d80_slot:
        xor edx, edx
        push ecx
        xor ecx, ecx
.l:     cmp ecx, 4
        jae .e
        cmp dword [d80_used + ecx * 4], 0
        je .n
        cmp [d80_sec + ecx * 4], ebx
        jne .n
        mov edx, ecx
        shl edx, 9
        add edx, d80_data
        jmp .e
.n:     inc ecx
        jmp .l
.e:     pop ecx
        ret

; EBX a sector: EDI a slot for its data (its own, else a free one), 0 if
; all four are taken
d80_slot_new:
        push edx
        call d80_slot
        mov edi, edx
        pop edx
        test edi, edi
        jnz .r
        push ecx
        xor ecx, ecx
.l:     cmp ecx, 4
        jae .full
        cmp dword [d80_used + ecx * 4], 0
        je .take
        inc ecx
        jmp .l
.take:  mov dword [d80_used + ecx * 4], 1
        mov [d80_sec + ecx * 4], ebx
        mov edi, ecx
        shl edi, 9
        add edi, d80_data
        pop ecx
        ret
.full:  xor edi, edi
        pop ecx
.r:     ret
%endif

; ESI: the line's start, EDI: a fresh descriptor (filled as A, not serial)
reg_late:
        call puts
        mov esi, name_d
        mov eax, 0
        call bdd_fill
        int 20h
        dd BD(1)                ; BlockDev_Register_Device
        call regs_line
        ret

crit_init:
        ; INT 2Fh in V86 mode: the callouts
        mov eax, 2Fh
        mov esi, hook2f
        int 20h
        dd 00010041h            ; Hook_V86_Int_Chain
        MSG msg_hook
        call regs_line

        MSG msg_ver
        xor eax, eax
        xor ecx, ecx
        int 20h
        dd BD(0)                ; BlockDev_Get_Version
        call regs_line

        call list_dump

        mov ebx, 80h
        call find
        mov ebx, 81h
        call find
        mov ebx, 00h
        call find
        mov ebx, 85h
        call find

        ; A: serial commands
        mov edi, bdd_a
        mov esi, name_a
        mov eax, BDF_WRITE | BDF_SERIAL
        call bdd_fill
        MSG msg_reg_a
        mov edi, bdd_a
        int 20h
        dd BD(1)
        call regs_line
        mov edi, bdd_a
        call bdd_dump
        call list_dump

        ; C: not serial
        mov edi, bdd_c
        mov esi, name_c
        mov eax, BDF_WRITE
        call bdd_fill
        MSG msg_reg_c
        mov edi, bdd_c
        int 20h
        dd BD(1)
        call regs_line
        call list_dump

        ; B: INT 13h drive 85h
        mov edi, bdd_b
        mov esi, name_b
        mov eax, BDF_WRITE | BDF_INT13
        call bdd_fill
        mov byte [bdd_b + BDD_I13], 85h
        mov byte [bdd_b + BDD_TYPE], 5      ; BDT_Fixed_Disk (UNVERIFIED value)
        MSG msg_reg_b
        mov edi, bdd_b
        int 20h
        dd BD(1)
        call regs_line
        mov ebx, 85h
        call find

        ; synchronous commands
        MSG msg_sync1
        mov eax, 1
        mov edi, bdd_a
        mov ebx, 0B0B0B0B0h
        mov ecx, 0C0C0C0C0h
        mov edx, 0D0D0D0D0h
        mov esi, 05050505h
        int 20h
        dd BD(6)                ; BlockDev_Synchronous_Command
        call regs_line
        MSG msg_sync7
        mov eax, 7
        mov edi, bdd_a
        int 20h
        dd BD(6)
        call regs_line
        ; commands
        call serial_round
        call plain_round
%ifdef FASTDISK
        call d80_register
%endif
        MSG msg_done
        call crlf
        ret

; A (serial): four blocks chained (1, 2 low priority; 3 high priority;
; 4 past the last sector), then a cancel of 2; whatever reaches the
; command procedure is completed in turn (at most 8)
serial_round:
        mov edi, bcb1
        call bcb_fill
        mov edi, bcb2
        call bcb_fill
        mov edi, bcb3
        call bcb_fill
        mov edi, bcb4
        call bcb_fill
        mov edi, bcbx
        call bcb_fill
        mov dword [bcb1 + BCB_NEXT], bcb2
        mov dword [bcb2 + BCB_NEXT], bcb3
        mov dword [bcb3 + BCB_NEXT], bcb4
        mov dword [bcb2 + BCB_SECTOR], 2
        mov dword [bcb3 + BCB_SECTOR], 3
        mov dword [bcb3 + BCB_FLAGS], BDCF_HIGH
        mov dword [bcb4 + BCB_SECTOR], 5000h
        mov dword [bcb1 + BCB_CPLT], cplt1
        mov dword [bcb2 + BCB_CPLT], cplt2
        mov dword [bcb3 + BCB_CPLT], cplt3
        mov dword [bcb4 + BCB_CPLT], cplt4
        mov dword [bcbx + BCB_CPLT], cpltx
        mov word [bcbx + BCB_CMD], BDC_CANCEL
        mov dword [bcbx + BCB_BUF], bcb2
        mov dword [bcbx + BCB_COUNT], 0
        mov dword [pending], 0
        MSG msg_send
        mov eax, bdd_a
        call puthex
        call crlf
        mov edi, bdd_a
        mov esi, bcb1
        mov eax, 0A0A0A0Ah
        int 20h
        dd BD(4)                ; BlockDev_Send_Command
        MSG msg_sent
        call regs_line
        MSG msg_cancel
        call crlf
        mov edi, bdd_a
        mov esi, bcbx
        int 20h
        dd BD(4)
        MSG msg_sent
        call regs_line
        mov ecx, 8
.l:     mov esi, [pending]
        test esi, esi
        jz .e
        mov dword [pending], 0
        MSG msg_cpl
        mov eax, esi
        call puthex
        call crlf
        mov word [esi + BCB_STATUS], 0
        mov edi, bdd_a
        push ecx
        int 20h
        dd BD(5)                ; BlockDev_Command_Complete
        MSG msg_cpld
        call regs_line
        pop ecx
        loop .l
.e:     mov edi, bcb1
        call bcb_dump
        mov edi, bcb2
        call bcb_dump
        mov edi, bcb3
        call bcb_dump
        mov edi, bcb4
        call bcb_dump
        mov edi, bcbx
        call bcb_dump
        ret

; C (not serial): two blocks chained, sent, then completed one by one
plain_round:
        mov edi, bcb1
        call bcb_fill
        mov edi, bcb2
        call bcb_fill
        mov dword [bcb1 + BCB_NEXT], bcb2
        mov dword [bcb2 + BCB_SECTOR], 2
        mov dword [bcb1 + BCB_CPLT], cplt1
        mov dword [bcb2 + BCB_CPLT], cplt2
        mov dword [pending], 0
        MSG msg_send
        mov eax, bdd_c
        call puthex
        call crlf
        mov edi, bdd_c
        mov esi, bcb1
        mov eax, 0A0A0A0Ah
        int 20h
        dd BD(4)
        MSG msg_sent
        call regs_line
        MSG msg_cpl
        mov eax, bcb1
        call puthex
        call crlf
        mov edi, bdd_c
        mov esi, bcb1
        mov word [bcb1 + BCB_STATUS], 0
        int 20h
        dd BD(5)
        MSG msg_cpld
        call regs_line
        MSG msg_cpl
        mov eax, bcb2
        call puthex
        call crlf
        mov edi, bdd_c
        mov esi, bcb2
        mov word [bcb2 + BCB_STATUS], 0
        int 20h
        dd BD(5)
        MSG msg_cpld
        call regs_line
        mov edi, bcb1
        call bcb_dump
        mov edi, bcb2
        call bcb_dump
        ret

; EBX: the drive
find:   MSG msg_find
        mov eax, ebx
        call puthex
        mov al, ':'
        call putc
        mov eax, ebx
        mov edi, 0EEEEEEEEh
        int 20h
        dd BD(2)                ; BlockDev_Find_Int13_Drive
        call regs_line
        ret

list_dump:
        MSG msg_list
        mov edi, 0EEEEEEEEh
        mov ecx, 0CCCCCCCCh
        int 20h
        dd BD(3)                ; BlockDev_Get_Device_List
        call regs_line
        mov ecx, 16
.l:     test edi, edi
        jz .e
        call bdd_dump
        mov edi, [edi + BDD_NEXT]
        loop .l
.e:     ret

; EDI: a descriptor, ESI: its name, EAX: its flags; the procedures the
; probe's (C without a synchronous one); the rest EEh
bdd_fill:
        push ecx
        push edi
        push eax
        mov ecx, BDD_SIZE
        mov al, 0EEh
        rep stosb
        pop eax
        pop edi
        pop ecx
        mov dword [edi + BDD_NEXT], 0
        mov byte [edi + BDD_MAJ], 3
        mov byte [edi + BDD_MIN], 0Ah
        mov byte [edi + BDD_TYPE], BDT_OTHER
        mov byte [edi + BDD_I13], 0
        mov [edi + BDD_FLAGS], eax
        mov [edi + BDD_NAME], esi
        mov dword [edi + BDD_MAXSEC], 1000h
        mov dword [edi + BDD_MAXSEC + 4], 0
        mov dword [edi + BDD_SECSIZE], 200h
        mov dword [edi + BDD_HEADS], 2
        mov dword [edi + BDD_CYLS], 40h
        mov dword [edi + BDD_SPT], 20h
        mov dword [edi + BDD_SYNC], syncproc
        cmp edi, bdd_c
        jne .s
        mov dword [edi + BDD_SYNC], 0
.s:     mov dword [edi + BDD_CMD], cmdproc
        mov dword [edi + BDD_HWINT], 0
        ret

; EDI: a command block: read 1 sector at 1, reserved dwords EEh
bcb_fill:
        push ecx
        push edi
        mov ecx, BCB_SIZE
        mov al, 0EEh
        rep stosb
        pop edi
        pop ecx
        mov dword [edi + BCB_NEXT], 0
        mov word [edi + BCB_CMD], 0         ; BDC_Read (UNVERIFIED value)
        mov word [edi + BCB_STATUS], 0FFFFh
        mov dword [edi + BCB_FLAGS], 0
        mov dword [edi + BCB_SECTOR], 1
        mov dword [edi + BCB_SECTOR + 4], 0
        mov dword [edi + BCB_COUNT], 1
        mov dword [edi + BCB_BUF], buf
        ret

; the probe's devices' procedures
syncproc:
        MSG msg_syncp
        call regs_line
        mov eax, 11112222h
        mov edx, 33334444h
        clc
        ret

cmdproc:
        pushfd
        pushad
        MSG msg_cmdp
        mov eax, [esp + 28]
        mov ebx, [esp + 16]
        mov ecx, [esp + 24]
        mov edx, [esp + 20]
        mov esi, [esp + 4]
        mov edi, [esp]
        push dword [esp + 32]
        popfd
        call regs_line
        mov edi, [esp + 4]              ; ESI: the block
        mov [pending], edi
        cmp edi, 400000h
        jb .x
        call bcb_dump
.x:     popad
        popfd
        ret

cplt1:  MSG msg_c1
        jmp cplt
cplt2:  MSG msg_c2
        jmp cplt
cplt3:  MSG msg_c3
        jmp cplt
cplt4:  MSG msg_c4
        jmp cplt
cpltx:  MSG msg_cx
cplt:   call regs_line
        push edi
        mov edi, esi
        cmp edi, 400000h
        jb .x
        call bcb_dump
.x:     pop edi
        ret

; V86 INT 2Fh: AX=1607h BX=0010h logged, passed on
hook2f: cmp word [ebp + 1Ch], 1607h
        jne .x
        cmp word [ebp + 10h], 0010h
        jne .x
        pushad
        MSG msg_2f
        mov eax, [ebp + 18h]            ; Client_ECX
        call puthex
        MSG msg_dx
        mov eax, [ebp + 14h]            ; Client_EDX
        call puthex
        call crlf
        popad
.x:     stc
        ret

; the registers as they are, the carry, a line's end (all kept)
regs_line:
        pushfd
        pushad
        MSG msg_eax
        mov eax, [esp + 28]
        call puthex
        MSG msg_ebx
        mov eax, [esp + 16]
        call puthex
        MSG msg_ecx
        mov eax, [esp + 24]
        call puthex
        MSG msg_edx
        mov eax, [esp + 20]
        call puthex
        MSG msg_esi
        mov eax, [esp + 4]
        call puthex
        MSG msg_edi
        mov eax, [esp]
        call puthex
        MSG msg_cf
        mov eax, [esp + 32]
        and eax, 1
        call puthex
        MSG msg_if
        mov eax, [esp + 32]
        shr eax, 9
        and eax, 1
        call puthex
        call crlf
        popad
        popfd
        ret

; EDI: a descriptor: its fields (the name as text) and the dwords past
; them
bdd_dump:
        pushad
        MSG msg_bdd
        mov eax, edi
        call puthex
        mov esi, edi
        mov ecx, BDD_RES / 4
.f:     mov al, ' '
        call putc
        lodsd
        call puthex
        loop .f
        MSG msg_name
        mov esi, [edi + BDD_NAME]
        cmp esi, 400000h
        jb .nn
        mov ecx, 24
.c:     lodsb
        test al, al
        jz .nn
        call putc
        loop .c
.nn:    call crlf
        ; the reserved part, as far as the probe's own (others: 16 dwords)
        MSG msg_res
        lea esi, [edi + BDD_RES]
        mov ecx, (BDD_SIZE - BDD_RES) / 4
.r:     mov al, ' '
        call putc
        lodsd
        call puthex
        loop .r
        call crlf
        popad
        ret

; EDI: a command block
bcb_dump:
        pushad
        MSG msg_bcb
        mov eax, edi
        call puthex
        mov esi, edi
        mov ecx, BCB_SIZE / 4
.f:     mov al, ' '
        call putc
        lodsd
        call puthex
        loop .f
        call crlf
        popad
        ret

putc:   push edx
        push eax
        mov dx, COM1 + 5
.w:     in al, dx
        test al, 20h
        jz .w
        pop eax
        mov dx, COM1
        out dx, al
        pop edx
        ret

puts:   lodsb
        test al, al
        jz .e
        call putc
        jmp puts
.e:     ret

crlf:   push eax
        mov al, 13
        call putc
        mov al, 10
        call putc
        pop eax
        ret

puthex: push ecx
        push eax
        mov ecx, 8
.d:     rol eax, 4
        push eax
        and eax, 15
        mov al, [hexd + eax]
        call putc
        pop eax
        loop .d
        pop eax
        pop ecx
        ret

hexd     db '0123456789ABCDEF'
msg_eax  db ' eax=', 0
msg_ebx  db ' ebx=', 0
msg_ecx  db ' ecx=', 0
msg_edx  db ' edx=', 0
msg_esi  db ' esi=', 0
msg_edi  db ' edi=', 0
msg_cf   db ' cf=', 0
msg_if   db ' if=', 0
msg_dx   db ' dx=', 0
msg_hook db 'VXK Hook_V86_Int_Chain(2Fh)', 0
msg_ver  db 'VXK Get_Version', 0
msg_list db 'VXK Get_Device_List', 0
msg_find db 'VXK Find_Int13_Drive ', 0
msg_reg_a  db 'VXK Register A', 0
msg_reg_c  db 'VXK Register C', 0
msg_reg_b  db 'VXK Register B', 0
msg_reg_di db 'VXK Register at Device_Init', 0
msg_reg_ic db 'VXK Register at Init_Complete', 0
msg_sync1 db 'VXK Synchronous_Command 1 to A', 0
msg_sync7 db 'VXK Synchronous_Command 7 to A', 0
msg_syncp db 'VXK  syncproc', 0
msg_cmdp db 'VXK  cmdproc', 0
msg_c1   db 'VXK  cplt1', 0
msg_c2   db 'VXK  cplt2', 0
msg_c3   db 'VXK  cplt3', 0
msg_c4   db 'VXK  cplt4', 0
msg_cx   db 'VXK  cpltx', 0
msg_cancel db 'VXK Send_Command cancel of 2', 0
msg_cpl  db 'VXK Command_Complete ', 0
msg_send db 'VXK Send_Command to ', 0
msg_sent db 'VXK  sent', 0
msg_cpld db 'VXK  completed', 0
msg_2f   db 'VXK INT 2Fh 1607h 0010h cx=', 0
msg_bdd  db 'VXK  bdd ', 0
msg_name db ' "', 0
msg_res  db 'VXK  res', 0
msg_bcb  db 'VXK  bcb ', 0
msg_done db 'VXK done', 0
msg_reg80 db 'VXK Register D80 (INT 13h drive 81h)', 0
msg_d80  db 'VXK  d80 cmd=', 0
msg_sec  db ' sector=', 0
msg_cnt  db ' count=', 0
msg_fl   db ' flags=', 0
msg_late db 'VXK  d80 late complete ', 0
name_80  db 'VXK D80', 0
msg_i13v db 'VXK Int13_Get_Version', 0
msg_i13h db 'VXK Hook_Device_Service(INT13)', 0
msg_i13c1 db 'VXK INT13 Device_Registered', 0
msg_i13c2 db 'VXK INT13 Translate_VM_Int', 0
msg_i13c3 db 'VXK INT13 Hooking_BIOS_Int', 0
msg_i13c4 db 'VXK INT13 Unhooking_BIOS_Int', 0
msg_i13after db 'VXK  after', 0
msg_i13cl db ' client ax=', 0
msg_es   db ' es=', 0
name_a   db 'VXK A', 0
name_b   db 'VXK B', 0
name_c   db 'VXK C', 0
name_d   db 'VXK D', 0

        align 4
pending  dd 0
i13prev1 dd 0
i13prev2 dd 0
i13prev3 dd 0
i13prev4 dd 0
bdd_a    times BDD_SIZE db 0
bdd_b    times BDD_SIZE db 0
bdd_c    times BDD_SIZE db 0
bdd_d1   times BDD_SIZE db 0
bdd_d2   times BDD_SIZE db 0
bcb1     times BCB_SIZE db 0
bcb2     times BCB_SIZE db 0
bcb3     times BCB_SIZE db 0
bcb4     times BCB_SIZE db 0
bcbx     times BCB_SIZE db 0
buf      times 200h db 0
bdd_80   times BDD_SIZE db 0
d80_used times 4 dd 0
d80_sec  times 4 dd 0
d80_data times 4 * 512 db 0
