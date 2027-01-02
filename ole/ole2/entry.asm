; entry.asm - OLE2.DLL's entry point and the identifiers it exports (ordinals
; 120-161; ARCHITECTURE.md 16.16). KERNEL calls it once with DI = the instance,
; CX = the local heap's size from the NE header.

        bits 16
        cpu 286

segment _NULL  public align=16 class=BEGDATA use16
segment _DATA  public align=2  class=DATA use16
segment CONST  public align=2  class=DATA use16
segment CONST2 public align=2  class=DATA use16
segment _BSS   public align=2  class=BSS  use16
group DGROUP _NULL _DATA CONST CONST2 _BSS

segment _NULL
        times 16 db 0                   ; the instance data KERNEL keeps here

extern LOCALINIT
extern DOS3CALL
extern _o2_init                         ; int __cdecl far o2_init(WORD hinst)

segment ENTRY_TEXT public align=16 class=CODE use16

; @brief OLE2.DLL's entry point: makes the local heap and has o2_init set the
; library up.
; @param DI the instance
; @param CX the local heap's size
; @param DS the data segment
; @return AX: 0 when the library cannot be loaded
global o2_libentry
o2_libentry:
        push ds
        push si
        push di
        push es
        jcxz .noheap
        push ds
        push word 0
        push cx
        call far LOCALINIT
        or ax, ax                       ; no local heap: the load fails
        jz .done
.noheap:
        push di
        call far _o2_init
        add sp, 2
.done:
        pop es
        pop di
        pop si
        pop ds
        retf

; @brief WORD dos_dir(WORD drive, void far *buf): a drive's current directory
; (AH=47h).
; @param drive the drive, 1 for A:
; @param buf receives the path without drive and first backslash, 64 bytes
; @return 0 or DOS's error
global _dos_dir
_dos_dir:
        push bp
        mov bp, sp
        push ds
        push si
        mov dl, [bp+6]
        lds si, [bp+8]
        mov ah, 47h
        call far DOS3CALL
        jc .e
        xor ax, ax
.e:     pop si
        pop ds
        pop bp
        retf

; @brief WORD dos_drive(void): the current drive (AH=19h).
; @return the drive, 0 for A:
global _dos_drive
_dos_drive:
        mov ah, 19h
        call far DOS3CALL
        xor ah, ah
        retf

; @brief WORD dos_filetime(WORD h, WORD far *date, WORD far *time): when an open
; file was changed last (AX=5700h).
; @param h the file
; @param date receives the date
; @param time receives the time
; @return 0 or DOS's error
global _dos_filetime
_dos_filetime:
        push bp
        mov bp, sp
        mov ax, 5700h
        mov bx, [bp+6]
        call far DOS3CALL
        jc .e
        les bx, [bp+8]
        mov [es:bx], dx
        les bx, [bp+12]
        mov [es:bx], cx
        xor ax, ax
.e:     pop bp
        retf

; the interfaces' identifiers, {xxxxxxxx-0000-0000-C000-000000000046}
segment GUID_TEXT public align=16 class=CODE use16
%macro id 2
global _IID_%1
_IID_%1:
        dd %2
        dw 0, 0
        db 0C0h, 0, 0, 0, 0, 0, 0, 46h
%endmacro
        id IENUMUNKNOWN, 100h
        id IENUMSTRING, 101h
        id IENUMMONIKER, 102h
        id IENUMFORMATETC, 103h
        id IENUMOLEVERB, 104h
        id IENUMSTATDATA, 105h
        id IENUMGENERIC, 106h
        id IENUMHOLDER, 107h
        id IENUMCALLBACK, 108h
        id IPERSISTSTREAM, 109h
        id IPERSISTSTORAGE, 10Ah
        id IPERSISTFILE, 10Bh
        id IPERSIST, 10Ch
        id IVIEWOBJECT, 10Dh
        id IDATAOBJECT, 10Eh
        id IADVISESINK, 10Fh
        id IDATAADVISEHOLDER, 110h
        id IOLEADVISEHOLDER, 111h
        id IOLEOBJECT, 112h
        id IOLEINPLACEOBJECT, 113h
        id IOLEWINDOW, 114h
        id IOLEINPLACEUIWINDOW, 115h
        id IOLEINPLACEFRAME, 116h
        id IOLEINPLACEACTIVEOBJECT, 117h
        id IOLECLIENTSITE, 118h
        id IOLEINPLACESITE, 119h
        id IPARSEDISPLAYNAME, 11Ah
        id IOLECONTAINER, 11Bh
        id IOLEITEMCONTAINER, 11Ch
        id IOLELINK, 11Dh
        id IOLECACHE, 11Eh
        id IOLEMANAGER, 11Fh
        id IOLEPRESOBJ, 120h
        id IDROPSOURCE, 121h
        id IDROPTARGET, 122h
        id IDEBUG, 123h
        id IDEBUGSTREAM, 124h
        id IADVISESINK2, 125h
        id IRUNNABLEOBJECT, 126h
        id IVIEWOBJECT2, 127h
        id IOLECACHE2, 128h
        id IOLECACHECONTROL, 129h
