w16 @VERSION@ - QEMU disk image
=========================

@SNAPSHOT@This is the state of w16's development on one day, not a release:
@SNAPSHOT@parts of it are new and little tested.
@SNAPSHOT@
@NAME@.img is a 256 MB hard disk image (520 cylinders, 16 heads,
63 sectors; one FAT16 partition) that boots straight into w16:

  C:\COMMAND.COM, IO.SYS, MSDOS.SYS  MS-DOS 4.00, built from Microsoft's
                                     MIT-licensed source (MSDOS.TXT)
  C:\W16                             w16 @VERSION@ (public domain, CC0 1.0;
                                     LICENSE.TXT); FILES.TXT there lists
                                     every file
  C:\CONFIG.SYS, C:\AUTOEXEC.BAT     load w16's HIMEM.SYS, IFSHLP.SYS and
                                     RAMDRIVE.SYS (D:, 2 MB) and start WIN

Run it with QEMU and KVM:

  qemu-system-i386 -accel kvm -cpu host -m 512 -machine pc \
      -drive file=@NAME@.img,format=raw,if=ide,index=0 \
      -vga std -rtc base=localtime \
      -netdev user,id=n0 -device ne2k_isa,netdev=n0,iobase=0x300,irq=3

Without KVM, use -accel tcg -cpu qemu32 (slower). For sound, add
  -device sb16,iobase=0x220,irq=7,dma=1,dma16=5
(w16's Sound Blaster 16 driver is set up already).

The last line of the command is the network card. TCP/IP is set up for an
NE2000 at I/O 300h, interrupt 3, and gets its address by DHCP. It works in
386 Enhanced mode only. Open Command Prompt and try
  IPCONFIG
  PING 10.0.2.2
TRACERT, NETSTAT, ROUTE, ARP, NBTSTAT, FTP.EXE and TELNET.EXE are there
too, and WINSOCK.DLL for Windows Sockets programs. File Manager connects
network drives (Disk, Network Connections). TCP/IP is newer than the rest of
w16, and has been tested mostly in QEMU. Other cards: NETWORK.TXT in the
.zip without the disk.

No Microsoft Windows files are included.
