; vtdi.asm - VTDI.386, the bottom of TCP/IP-32 for Windows for Workgroups
; (w16's own; ARCHITECTURE.md 12.33): timers, events and waiting for the
; protocol drivers above it, and the list of transports by name.
; DDB as the specification of Microsoft's 3.11b has it: "VTDI", device 0488h,
; 3.00, SDK 3.11, init order 54006000h (before VIP), 10 services, no API.
;
; Services 1 to 9 have the C calling convention. The caller's structures:
;   an event   +04h procedure, +08h argument, +0Ch the VMM's event (0: none)
;   a timer    an event, +14h the VMM's time-out (0: none)
;   a block    +00h the result, +04h not 0: signalled
; which the callers clear, and an event's procedure they write, themselves.

        bits 32
        cpu 386

%macro VXDLINK 2
        int 20h
        dd ((%1) << 16) | (%2)
%endmacro
VMM     equ 1
Test_Cur_VM_Handle      equ 02h
Get_Sys_VM_Handle       equ 03h
Call_Priority_VM_Event  equ 14h
Cancel_Priority_VM_Event equ 15h
Release_Time_Slice      equ 38h
Set_Global_Time_Out     equ 3Ch
Cancel_Time_Out         equ 3Eh
Begin_Nest_V86_Exec     equ 83h
Resume_Exec             equ 85h
End_Nest_Exec           equ 86h
Get_Crit_Section_Status equ 0F1h

CB_CLIENT  equ 8                        ; VM control block: its registers
CLIENT_FL  equ 2Ch                      ; there: EFLAGS
E_PROC  equ 4
E_ARG   equ 8
E_EVENT equ 0Ch
T_TIME  equ 14h
MAXNAMES equ 32

segment _TEXT public align=16 class=CODE use32 flat
global VTDI_DDB, _VTDI_DDB
VTDI_DDB:
_VTDI_DDB:
        dd 0
        dw 030Bh
        dw 0488h
        db 3, 0
        dw 0
        db 'VTDI    '
        dd 54006000h
        dd control
        dd 0, 0, 0, 0, 0
        dd services
        dd 10

services:
        dd get_version, start_timer, stop_timer, schedule, cancel
        dd block, signal, register, lookup, block

sysvm:  dd 0
nnames: dd 0
names:  times MAXNAMES * 2 dd 0         ; name, dispatch table

; the messages: at Device_Init the file system manager must be there
; (carry, and with it the driver's failure, when it is not)
control:
        cmp eax, 1                      ; Device_Init
        je .init
        clc
        ret
.init:  push ebx
        VXDLINK VMM, Get_Sys_VM_Handle
        mov [sysvm], ebx
        pop ebx
        VXDLINK 484h, 0                 ; IFSMgr_Get_Version
        ret

; 0: the version
get_version:
        mov ax, 100h
        clc
        ret

; 1: start_timer(timer, ms, procedure, argument): EAX the VMM's time-out. One
; that runs already goes on by itself, as in Microsoft's: callers stop it
start_timer:
        push esi
        mov edx, [esp + 8]
        mov eax, [esp + 16]
        mov [edx + E_PROC], eax
        mov eax, [esp + 20]
        mov [edx + E_ARG], eax
        mov eax, [esp + 12]
        mov esi, expired
        VXDLINK VMM, Set_Global_Time_Out
        mov edx, [esp + 8]
        mov [edx + T_TIME], esi
        mov eax, esi
        pop esi
        cld
        ret

; 2: stop_timer(timer): EAX not 0 if it ran, or its call was waiting
stop_timer:
        push esi
        mov edx, [esp + 8]
        xor esi, esi
        xchg esi, [edx + T_TIME]
        push esi
        VXDLINK VMM, Cancel_Time_Out
        mov edx, [esp + 12]
        xor esi, esi
        xchg esi, [edx + E_EVENT]
        push esi
        VXDLINK VMM, Cancel_Priority_VM_Event
        pop eax
        pop edx
        pop esi
        cld
        or eax, edx
        ret

; 3: schedule(event, argument): the event's procedure is called in the system
; VM, never at once. EAX the VMM's event; one waiting already stays as it is
; (EAX the caller's event)
schedule:
        mov edx, [esp + 4]
        mov eax, edx
        cmp dword [edx + E_EVENT], 0
        jne .there
        push ebx
        push esi
        mov eax, [esp + 16]
        mov [edx + E_ARG], eax
        xor eax, eax                    ; no boost
        mov ebx, [sysvm]
        mov ecx, 9                      ; PEF_Wait_For_STI, PEF_Always_Sched
        mov esi, gate
        VXDLINK VMM, Call_Priority_VM_Event
        mov edx, [esp + 12]
        mov [edx + E_EVENT], esi
        mov eax, esi
        pop esi
        pop ebx
.there: ret

; 4: cancel(event): EAX not 0 if it was waiting
cancel: push esi
        mov edx, [esp + 8]
        xor esi, esi
        xchg esi, [edx + E_EVENT]
        push esi
        VXDLINK VMM, Cancel_Priority_VM_Event
        pop eax
        pop esi
        cld
        ret

; 5 and 9: block(block): the current VM runs on until the block is signalled;
; EAX the result
block:  VXDLINK VMM, Begin_Nest_V86_Exec
.wait:  mov edx, [esp + 4]
        cmp dword [edx + 4], 0
        jne .done
        VXDLINK VMM, Resume_Exec
        VXDLINK VMM, Release_Time_Slice
        jmp .wait
.done:  VXDLINK VMM, End_Nest_Exec
        mov edx, [esp + 4]
        mov eax, [edx]
        cld
        ret

; 6: signal(block, result)
signal: mov eax, [esp + 4]
        mov edx, [esp + 8]
        mov [eax], edx
        mov [eax + 4], eax
        ret

; 7: register(name, table): EAX its entry (name, table), 0 if the name is
; taken or the list full. Name and table stay the caller's
register:
        push dword [esp + 4]
        call lookup
        pop ecx
        test edx, edx                   ; (its entry: a table may be 0)
        jz .new
.no:    xor eax, eax
        ret
.new:   mov ecx, [nnames]
        cmp ecx, MAXNAMES
        jae .no
        inc dword [nnames]
        lea eax, [names + ecx * 8]
        mov edx, [esp + 4]
        mov [eax], edx
        mov edx, [esp + 8]
        mov [eax + 4], edx
        ret

; 8: lookup(name): EAX its table, EDX its entry; both 0 if there is none
lookup: push ebx
        push esi
        push edi
        cld
        mov ebx, [nnames]
        mov edx, names
.next:  test ebx, ebx
        jz .none
        mov esi, [esp + 16]
        mov edi, [edx]
.char:  lodsb
        scasb
        jne .other
        test al, al
        jnz .char
        mov eax, [edx + 4]
        jmp short .out
.other: add edx, 8
        dec ebx
        jmp .next
.none:  xor eax, eax
        xor edx, edx
.out:   pop edi
        pop esi
        pop ebx
        ret

; the VMM's calls, EDX the timer or event, EBX a VM. The procedure is called
; at once, but not while the current VM is above the critical section and
; another has it (a hardware interrupt being simulated), nor while the VM that
; has it, else the current one, has interrupts off: then as an event of that
; VM's, when it lets interrupts in again. The structure is not touched any
; more once its procedure is called: it may be gone
expired:
        mov dword [edx + T_TIME], 0
gate:   mov dword [edx + E_EVENT], 0
        VXDLINK VMM, Get_Crit_Section_Status    ; EBX who has it, or the current
        jnc .mine
        VXDLINK VMM, Test_Cur_VM_Handle
        jne .later
.mine:  mov ecx, [ebx + CB_CLIENT]
        test byte [ecx + CLIENT_FL + 1], 2      ; IF
        jz .later
        push dword [edx + E_ARG]
        push edx
        cld
        call [edx + E_PROC]
        add esp, 8
        ret
.later: xor eax, eax
        mov ecx, 1                      ; PEF_Wait_For_STI
        mov esi, gate
        push edx
        VXDLINK VMM, Call_Priority_VM_Event
        pop edx
        test esi, esi                   ; (0: called already)
        jz .out
        mov [edx + E_EVENT], esi
.out:   ret
