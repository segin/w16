w16 @VERSION@ - QEMU disk image
=========================

@NAME@.img is a 256 MB hard disk image (520 cylinders, 16 heads,
63 sectors; one FAT16 partition) that boots straight into w16:

  C:\COMMAND.COM, IO.SYS, MSDOS.SYS  MS-DOS 4.00, built from Microsoft's
                                     MIT-licensed source (MSDOS.TXT)
  C:\HIMEMX.EXE                      HimemX 3.38, the XMS driver, by
                                     Till Gerken, Tom Ehlert, Michael
                                     Devore and Japheth (HIMEMX.TXT: its
                                     licence and where its source is)
  C:\W16                             w16 @VERSION@ (public domain, CC0 1.0;
                                     LICENSE.TXT); FILES.TXT there lists
                                     every file
  C:\CONFIG.SYS, C:\AUTOEXEC.BAT     load HimemX, w16's IFSHLP.SYS and
                                     RAMDRIVE.SYS (D:, 2 MB) and start WIN

Run it with QEMU and KVM:

  qemu-system-i386 -accel kvm -cpu host -m 512 -machine pc \
      -drive file=@NAME@.img,format=raw,if=ide,index=0 \
      -vga std -rtc base=localtime

Without KVM, use -accel tcg -cpu qemu32 (slower). For sound, add
  -device sb16,iobase=0x220,irq=7,dma=1,dma16=5
(w16's Sound Blaster 16 driver is set up already).

No Microsoft Windows files are included.
