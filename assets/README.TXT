w16 - a directory with w16's programs
=============================================

This directory is laid out like a Windows 3.1 directory (the one that
holds WIN.COM) and contains only what w16 builds (public domain under CC0
1.0, see the w16 repository's LICENSE):

Start w16 with  WIN . On a 386 or later with enough memory that is 386
Enhanced mode, else Standard mode, as with Windows 3.1; WIN /S and WIN /3
choose. Neither mode needs anything of Microsoft's.

  README.TXT              this text ("Read Me" in Main)
  FILES.TXT               every file here, and what it is
  WIN.COM                 the loader
  PROGMAN.EXE             Program Manager
  WINVER.EXE              shows w16's version and the mode it runs in
                          ("w16 Version" in Main)
                          (from DOS: prints the version)
  NOTEPAD.EXE             Notepad
  CLOCK.EXE               Clock
  CALC.EXE                Calculator
  CALENDAR.EXE            Calendar: appointments, with an alarm
  CHARMAP.EXE             Character Map: copies characters that are not
                          on the keyboard into documents
  CLIPBRD.EXE             the Clipboard Viewer: shows what was cut or
                          copied, saves it and opens it again (.CLP)
  PBRUSH.EXE, PBRUSH.DLL  Paintbrush, and its bitmap library; puts
                          pictures into OLE documents
  SOUNDREC.EXE            Sound Recorder: plays, records, edits and
                          saves sounds (.WAV), and puts sound objects
                          into OLE documents
  RECORDER.EXE, .DLL      Recorder: records what you do with keys and
                          mouse and plays it again (.REC)
  CARDFILE.EXE            Cardfile (its help is CARDFILE.HLP)
  WRITE.EXE               Write (its help is WRITE.HLP)
  CONTROL.EXE             Control Panel
  WINFILE.EXE             File Manager (its help is WINFILE.HLP)
  PRINTMAN.EXE            Print Manager: prints in the background, and
                          shows, holds, reorders and deletes the jobs
                          that wait (its help, w16's own, is
                          PRINTMAN.HLP)
  TERMINAL.EXE            Terminal: other computers, over a serial port
                          or a modem (its help is TERMINAL.HLP)
  KLONDIKE.EXE            Klondike, a patience game of w16's own
  CARDS.DLL               its cards, for other card games too
  REVERSI.EXE             Reversi, against the computer or for two
  WINMINE.EXE             Minesweeper (its help is WINMINE.HLP)
  SSSTARS.SCR             the Starfield Simulation screen saver: choose
                          it in Control Panel's Desktop (Screen Saver,
                          Name), where Setup... sets its warp speed,
                          the number of stars and a password
  SSFLYWIN.SCR            more of them: Flying Windows,
  SSMARQUE.SCR            Marquee (a line of text of your own),
  SSMYST.SCR              Mystify,
  SCRNSAVE.SCR            and Blank Screen
  REGEDIT.EXE             the Registration Info Editor: file types and
                          the registration database (REGEDIT /V shows
                          all of it; its help is REGEDIT.HLP and
                          REGEDITV.HLP); [w16] RegeditNewStyle=1 in
                          SYSTEM.INI gives it a Windows 95-like Registry
                          Editor view (View > New Style switches)
  PIFEDIT.EXE             the PIF Editor: program information files
                          (.PIF) for DOS programs, their Standard and
                          386 Enhanced mode settings (its help is
                          PIFEDIT.HLP)
  CMD.PIF                 "Command Prompt": COMMAND.COM in a window in
                          386 Enhanced mode (File > Run CMD.PIF)
  _DEFAULT.PIF            the settings of DOS programs that have no
                          .PIF of their own
  EXPAND.EXE              expands files compressed with COMPRESS (the
                          *.??_ files on setup disks); a DOS program:
                          EXPAND -r A:\*.??_ C:\NEW
  RAMDRIVE.SYS            a disk in memory, a DOS driver. In
                          CONFIG.SYS, after the XMS driver:
                          DEVICE=C:\W16\RAMDRIVE.SYS 2048 /E
                          (2048 KB of extended memory; /A expanded
                          memory; neither: below 640 KB)
  IFSHLP.SYS              a DOS driver that the 32-bit network of
                          Windows for Workgroups 3.11 needs; w16 has no
                          network of its own. In CONFIG.SYS:
                          DEVICE=C:\W16\IFSHLP.SYS
  WINSETUP.EXE            w16 Setup (in Main): another display, keyboard
                          or mouse, a driver from a disk with an
                          OEMSETUP.INF. WINSETUP /P makes Program
                          Manager's groups anew
  WINHELP.EXE             Help: shows Windows 3.x .HLP files, and the
                          topics programs ask for (their Help menus and
                          F1). The help files themselves are not part of
                          w16, but for Print Manager's: copy them from
                          your own Windows 3.1, or use those that come
                          with your programs
  TASKMAN.EXE             the Task List (Ctrl+Esc, or a double-click
                          on the desktop): switch to, close, cascade or
                          tile the programs' windows, arrange icons
  VMTASK.EXE              the VM Task Manager (w16's own; Windows 3.1
                          has nothing like it; in Main): in 386
                          Enhanced mode, how the processor's time is
                          shared between w16 and each DOS program's
                          virtual machine, and between the programs
                          within w16, with w16's idle time and a
                          history graph (Options: the update interval,
                          Always on Top, the IDs), each one's memory.
                          Task (and a right click on a row): Switch To,
                          End Task, End VM (as a DOS window's Settings,
                          Terminate), Details, Virtual Devices...,
                          Drivers.... It needs SYSTEM\VMTASK.386
                          for the virtual machines; without it, and in
                          Standard mode, it shows the programs alone
  MORICONS.DLL            more icons for Program Manager's Change Icon
                          (File > Properties, Change Icon..., File Name
                          MORICONS.DLL): 106 pictures for DOS programs
                          (compilers, spreadsheets, databases, word
                          processors, communications), in the order
                          Windows 3.1's has them
  SYSTEM\KRNL286.EXE      KERNEL for an 80286
  SYSTEM\KRNL386.EXE      KERNEL for a 386 or later (Standard and 386
                          Enhanced mode)
  SYSTEM\USER.EXE         USER (windows, menus, dialogs, messages)
  SYSTEM\GDI.EXE          GDI (graphics)
  SYSTEM\SYSEDIT.EXE      the System Configuration Editor: SYSTEM.INI,
                          WIN.INI, CONFIG.SYS and AUTOEXEC.BAT in a
                          window each ("System Editor" in Main)
  SYSTEM\WINOLDAP.MOD     runs DOS programs under w16
  SYSTEM\WSWAP.EXE        the task switcher's w16 side: WIN.COM starts
                          it, it starts DOSX.EXE, and it swaps w16
                          out of memory for a DOS program and back
  SYSTEM\DSWAP.EXE        the task switcher's DOS side: runs a DOS
                          program full screen (Alt+Tab, Alt+Esc and
                          Ctrl+Esc switch away from it)
  SYSTEM\VGA.DRV          the display driver (VGA, 640x480, 16 colours)
  SYSTEM\SVGA.DRV         a Super VGA display driver for any card with a
                          VESA BIOS: 640x480 up to 1920x1080 with 16,
                          256, 32,768, 65,536 or 16.7 million colours.
                          Not used unless chosen: Control Panel's
                          Display applet or w16 Setup (see below)
  SYSTEM\VGACOLOR.2GR     the display grabber for DOS programs in
                          Standard mode: saves and restores a DOS
                          program's screen when it is switched away
                          from and back to, and copies its text to the
                          clipboard (PrintScreen)
  SYSTEM\VGA.3GR          the display grabber for 386 Enhanced mode
  SYSTEM\WINOA386.MOD    runs DOS programs in 386 Enhanced mode, each
                          in a virtual machine of its own, full screen
                          or in a window (Alt+Enter between them)
  SYSTEM\DOSX.EXE         the Standard-mode DOS extender
  SYSTEM\WIN386.EXE       386 Enhanced mode (WIN /3): the virtual machine
                          manager and its built-in virtual devices; it
                          runs Windows and DOS programs in virtual
                          machines (DOS programs full screen or in a
                          window, Alt+Enter between them)
  SYSTEM\WIN87EM.DLL      floating-point emulation
  SYSTEM\SHELL.DLL        the shell library (drag and drop, ShellExecute,
                          the registration database REG.DAT, icons,
                          About boxes)
  SYSTEM\OLECLI.DLL       the OLE client library: objects (pictures,
                          sounds, packages) embedded in or linked to
                          documents, as Cardfile and Write keep them;
                          editing one needs its program (the server),
                          e.g. Paintbrush
  SYSTEM\OLESVR.DLL       the OLE server library, which programs such
                          as Paintbrush use to serve those objects
  SYSTEM\DDEML.DLL        the DDE Management Library: conversations,
                          transactions and advise loops between
                          programs through dynamic data exchange, for
                          programs that use DDEML instead of DDE
                          messages
  SYSTEM\LZEXPAND.DLL     the file expansion library: lets programs and
                          installers read and copy files compressed
                          with COMPRESS (the *.??_ files on setup
                          disks)
  SYSTEM\VER.DLL          the version library: reads the version
                          information of programs and libraries, and
                          lets installers copy a file only when it is
                          not older than the one already there
  SYSTEM\TOOLHELP.DLL     the tool helper library, which debuggers and
                          system utilities use: lists of modules,
                          tasks, classes and memory blocks, stack
                          traces, notifications and fault handling
  SYSTEM\COMMDLG.DLL      the common dialogs (Open, Save As, Print,
                          Print Setup, Font, Color, Find, Replace)
  SYSTEM\COMMCTRL.DLL     the 16-bit common controls (toolbar and
                          status bar)
  SYSTEM\MOUSE.DRV        the mouse driver, for a PS/2 mouse (with a
                          serial, bus or InPort mouse, use your own
                          Windows 3.1 MOUSE.DRV instead)
  SYSTEM\COMM.DRV         the serial (COM1-COM4) and parallel
                          (LPT1-LPT3) port driver
  SYSTEM\KEYBOARD.DRV     the keyboard driver (US layout, code page
                          437; for another layout or code page use
                          your own Windows 3.1 KEYBOARD.DRV and its
                          KBD*.DLL instead)
  SYSTEM\SYSTEM.DRV       the system driver: timers, the millisecond
                          count, coprocessor state, drive types
                          (for a standard PC/AT; on a machine that
                          needs another system driver, such as
                          HPSYSTEM.DRV, use that instead)
  SYSTEM\MMSOUND.DRV      the sound driver: MessageBeep's beep (the
                          sound WIN.INI [sounds] names for it, through
                          MMSYSTEM.DLL, when a wave driver is installed;
                          else the PC speaker) and the old SOUND
                          functions (voice queues of notes) on the PC
                          speaker
  SYSTEM\TIMER.DRV        the multimedia timer driver: the
                          millisecond timer and timer events behind the
                          time* functions of MMSYSTEM.DLL (timeGetTime,
                          timeSetEvent ...), which programs that play
                          sound, music or video use
  SYSTEM\MMSYSTEM.DLL     the multimedia system library: its timer
                          services, multimedia file I/O (mmio*), the
                          installable-driver and task services, the
                          wave, MIDI and auxiliary sound devices through
                          your sound card's Windows 3.1 drivers,
                          sndPlaySound, and the Media Control Interface
                          (MCI) over your MCI drivers (Sound Recorder,
                          Media Player, Control Panel's Sound and MIDI
                          Mapper, and QuickTime for Windows' MCI driver
                          work)
  SYSTEM\MMTASK.TSK       the multimedia library's helper task
  SYSTEM\MCIWAVE.DRV      the MCI driver for wave files (.WAV): plays,
                          records, edits and saves them through the
                          sound card's wave driver (Media Player, and
                          programs that play sounds through MCI);
                          Control Panel's Drivers sets how many seconds
                          it buffers
  SYSTEM\MCISEQ.DRV       the MCI driver for MIDI files (.MID, .RMI):
                          plays them through the MIDI Mapper or a MIDI
                          device
  SYSTEM\VSBD.386         the Sound Blaster between w16 and DOS
                          programs in 386 Enhanced mode
  SYSTEM\VMTASK.386       the VM Task Manager's device: counts each
                          virtual machine's time and w16's idle time
                          for VMTASK.EXE, and changes nothing else
                          ([386Enh] device=vmtask.386; it also works
                          under Windows 3.1's own WIN386)
  SYSTEM\ADLIB.DRV        MIDI on the FM chip of an AdLib or a Sound
                          Blaster (port 388h): nine voices, General
                          MIDI's instruments and percussion
  SYSTEM\SB16.DRV         a Sound Blaster 16 driver: wave output and
                          input (8 and 16 bits, mono and stereo, 5000
                          to 44100 Hz), MIDI out and in through the
                          card's MPU-401 port, and the mixer's volumes
                          (master, wave, MIDI, CD, line) as auxiliary
                          devices; in 386 Enhanced mode it needs
                          VSBD.386. Enabled in SYSTEM.INI [drivers]
                          (see below)
  SYSTEM\PSCRIPT.DRV      printer driver: PostScript printers
  SYSTEM\ESCP.DRV         printer driver: Epson ESC/P, 9 and 24 pins
  SYSTEM\TTY.DRV          printer driver: Generic / Text Only (text
                          alone, no pictures)
  SYSTEM\CONTROL.INF      the list of these printers, for Control
                          Panel's Printers
  SYSTEM\SETUP.INF        the displays, keyboards and mice w16 Setup
                          offers, and Program Manager's groups
  SYSTEM\W32SYS.DLL, WIN32S16.DLL
                          the 16-bit side of w16's own Win32s, which
                          runs 32-bit programs (see below)
  SYSTEM\WIN32S\          its 32-bit side:
    WIN32S.EXE              the task each 32-bit program runs in
    W32SKRNL.DLL            the Win32s kernel
    USER32.DLL, GDI32.DLL, ADVAPI32.DLL, SHELL32.DLL
                            windows, graphics, registry, shell
    COMDLG32.DLL, COMCTL32.DLL, RICHED32.DLL
                            common dialogs, common controls, rich text
    OLE32.DLL, OLEAUT32.DLL, OLEDLG.DLL
                            OLE 2, over the 16-bit OLE 2 libraries that
                            come with programs (w16 has none)
    OLECLI32.DLL, OLESVR32.DLL
                            OLE 1
    WINMM.DLL, WINSPOOL.DRV multimedia, printing
    CRTDLL.DLL              the C run-time library
    LZ32.DLL, VERSION.DLL   compressed files, version information
    WSOCK32.DLL             network sockets, over your TCP/IP's 16-bit
                            WINSOCK.DLL
    MPR.DLL, NETAPI32.DLL   network functions
  SYSTEM\DISPCPL.CPL      Control Panel's Display applet (w16's own;
                          Windows 3.1 had none): chooses VGA or a Super
                          VGA mode, tests it, and restarts w16 in it
  SYSTEM\DRIVERS.CPL      Control Panel's Drivers applet: lists, sets up,
                          removes and adds installable drivers, the
                          added ones from a disk with an OEMSETUP.INF
  SYSTEM\MAIN.CPL         Control Panel's applets: Color, Fonts, Ports,
                          Mouse, Desktop, Keyboard, Printers,
                          International, Date/Time and, with a network
                          driver, Network
  SYSTEM\SND.CPL          Control Panel's Sound applet: the sounds of
                          system events (WIN.INI [sounds])
  SYSTEM\CPWIN386.CPL     Control Panel's 386 Enhanced applet (only in
                          that mode): device contention, scheduling,
                          virtual memory
  SYSTEM\W16CPL.CPL       Control Panel's w16 applet (w16's own): shows
                          and changes the [w16] settings (see below)
  SYSTEM\VGASYS.FON       System font
  SYSTEM\VGAFIX.FON       Fixedsys font
  SYSTEM\VGAOEM.FON       Terminal font
  SYSTEM\SSERIFE.FON      MS Sans Serif font
  SYSTEM\COURE.FON        Courier font
  SYSTEM\SERIFE.FON       MS Serif font
  SYSTEM\SMALLE.FON       Small Fonts (and MS Serif 6 and 7 point)
  SYSTEM\SYMBOLE.FON      Symbol font
  SYSTEM\ROMAN.FON, SCRIPT.FON, MODERN.FON
                          Roman, Script and Modern, drawn as lines at any
                          size
  SYSTEM\W16SAN*.TTF, W16SER*.TTF, W16MON*.TTF and their .FOT files
                          w16 Sans, Serif and Mono, w16's own TrueType
                          fonts (each regular, bold, italic and bold
                          italic; see below)
  SYSTEM\LIBSANS*.TTF, LIBSERF*.TTF, LIBMONO*.TTF and their .FOT files
                          the Liberation Sans, Serif and Mono TrueType
                          fonts (regular, bold B, italic I, bold
                          italic Z), under the SIL Open Font License
                          (see below)
  SYSTEM\OFL.TXT          that licence
  SYSTEM\DOSAPP.FON       Terminal sizes for DOS windows
  SYSTEM\EGA80WOA.FON, EGA40WOA.FON, CGA80WOA.FON, CGA40WOA.FON
                          the grabber's fonts for DOS windows
  SYSTEM.INI, WIN.INI     w16's default settings (only w16's drivers,
                          fonts and programs)
  CONTROL.INI             Control Panel's colour schemes (w16 Default
                          is built in; Evergreen, Ocean, Plum, Brick,
                          Midnight and High Contrast are w16's own)
  PROGMAN.INI             Program Manager's settings and its groups:
  MAIN.GRP                  Main (Command Prompt, Read Me, Control
                            Panel, File Manager, Registry Editor, PIF
                            Editor, VM Task Manager, Clipboard Viewer,
                            Print Manager, w16 Setup, System
                            Editor, w16 Version)
  ACCESSOR.GRP              Accessories (Write, Paintbrush, Terminal,
                            Notepad,
                            Cardfile, Calendar, Calculator, Clock,
                            Character Map, Sound Recorder)
  GAMES.GRP                 Games (Klondike, Reversi, Minesweeper)
  STARTUP.GRP               StartUp (empty)

Main differs from Windows 3.1's on purpose: its prompt is called
"Command Prompt" (3.1: "MS-DOS Prompt"), and it has the Registry Editor
(REGEDIT.EXE), the System Editor (SYSEDIT.EXE) and w16 Version
(WINVER.EXE), which 3.1 puts in no group, and the VM Task Manager
(VMTASK.EXE), which 3.1 does not have. For 3.1's Main, select those
items and press Del, and rename the prompt with File > Properties;
Program Manager keeps the change in MAIN.GRP.

This directory is meant to be C:\W16: PROGMAN.INI names the group files
as C:\W16\MAIN.GRP and so on. Installed elsewhere, change the [Groups]
lines of PROGMAN.INI to match.

REG.DAT (the registration database) may be copied too; without one,
w16's SHELL.DLL makes an empty one and fills it from WIN.INI's
[embedding] section, as Windows 3.1 does.

This directory boots on its own (Standard mode, WIN /S): no file of
Microsoft's is needed to reach Program Manager and run the programs
above and DOS programs. w16 is not complete yet, though: programs that
need what w16 does not have yet want these from your own Windows 3.1
installation, copied into the same places (Windows directory or its
SYSTEM subdirectory, as there) without overwriting the files above:

  Windows directory:      any applications you want
  SYSTEM:                 other sound and MCI drivers (*.DRV named in
                          SYSTEM.INI [drivers] and [mci], such as
                          MCICDA.DRV for audio CDs),
                          if you want them, other printer drivers, and
                          Microsoft's TrueType fonts (*.FOT, *.TTF, with
                          their WIN.INI [fonts] lines). The plotter
                          fonts (ROMAN.FON, SCRIPT.FON, MODERN.FON) are
                          of no use yet: w16's GDI does not draw them

Do not copy your KRNL386.EXE or KRNL286.EXE over w16's: on a 386 or
later DOSX starts KRNL386.EXE when it is there and KRNL286.EXE only when
it is not, and WIN386.EXE (386 Enhanced mode) always KRNL386.EXE.

Notepad uses your NOTEPAD.HLP (Windows directory) for Help; the only help
file w16 ships is Print Manager's.

Printing: no printer is set up at first. Control Panel's Printers installs
one: w16 has drivers for PostScript printers, for Epson ESC/P printers and
for plain text; another printer needs its own Windows 3.1 driver.

Arial, Times New Roman and Courier New are w16 Sans, Serif and Mono
here: WIN.INI's [FontSubstitutes] names them so, as Windows 3.1's names
Helv for MS Sans Serif, and w16's fonts have the same metrics, so
programs that ask for Arial (Write's new documents) lay out text as with
it. The Liberation fonts, also installed, are copyright Red Hat, Inc.
and Google, unmodified, under the SIL Open Font License 1.1, whose text
is SYSTEM\OFL.TXT; the Reserved Font Name "Liberation" means a changed
copy must not be called that.

Write's help is your WRITE.HLP (Windows directory).

32-bit programs (PE files) made for Win32s run on w16's own Win32s
(SYSTEM\W32SYS.DLL, SYSTEM\WIN32S16.DLL and SYSTEM\WIN32S), in 386 Enhanced
mode only, as with Microsoft's. Without those files Program Manager says
that Win32s is not installed instead of starting them.

The display: w16 starts in VGA (SYSTEM.INI [boot] display.drv=vga.drv).
Control Panel's Display applet lists the Super VGA modes your card's
VESA BIOS offers; its Test button shows the chosen one for five seconds,
and OK writes these lines and restarts w16:

  [boot]
  display.drv=svga.drv
  [svga]
  Width=800
  Height=600
  BitsPerPixel=8

(BitsPerPixel 4, 8, 15, 16 or 24; LinearFrameBuffer=0 in [svga] keeps
the card's 64K window in 386 Enhanced mode too.) A mode the card does
not have starts w16 at 640x480 with 16 colours instead. Every resolution
uses the small (VGA) fonts; large fonts are not there yet. To go back by
hand, put display.drv=vga.drv in [boot].

SB16.DRV is enabled by these lines in SYSTEM.INI's [drivers] section, for
a Sound Blaster 16 (or a compatible card, or an emulator's); to use
another card's driver instead, change them (or number another driver's
keys "wave1", "midi1", "aux1" to keep both):

  wave=sb16.drv
  midi=sb16.drv
  midi1=adlib.drv
  aux=sb16.drv

and, when the card is not at its usual place, a section of its own
(port and mpuport in hexadecimal; the values shown are the defaults):

  [sb16.drv]
  port=220
  int=5
  dma=1
  hdma=5
  mpuport=330

ADLIB.DRV finds its chip by itself. MIDI files are played on the first of
the two that is there; to prefer the FM chip, exchange midi and midi1.
Its own section, if needed: [adlib.drv] port=388 (hexadecimal) and
channels=auto (or all, base: 13 to 16, extended: 1 to 10).

A key that is missing comes from the BLASTER environment setting
(A220 I5 D1 H5 P330), else from the card's own mixer (IRQ and DMA),
else from the defaults above (Control Panel's Drivers applet, Setup,
shows and changes them). Without a card the driver offers no devices
and w16 starts as usual. In 386 Enhanced mode the card is shared
with DOS programs by SYSTEM\VSBD.386 ([386Enh] device=vsbd.386, in the
SYSTEM.INI shipped): w16 has it while a program plays, a DOS program
has it while its box is open, and a DOS program that wants it while
w16 plays is told it is in use; without VSBD.386 the driver offers
no devices there. The MIDI Mapper needs a setup that
sends to "Sound Blaster 16 MIDI" before programs that use it (Media
Player's MIDI Sequencer) play through the card.

w16's own settings are in the [w16] section of SYSTEM.INI. Each of its
additions to Windows 3.1 (the scroll-bar shortcut menu, the version
stamp on the desktop, Notepad's Ctrl+O/Ctrl+S keys and so on) can be
switched back to Windows 3.1's behaviour there; the repository's
docs/w16-settings.md lists every key, and Control Panel's w16 applet
shows and changes them.

Memory: on a 386 or later w16 uses all the extended memory the XMS
driver gives: in Standard mode all of it, in w16's 386 Enhanced mode up
to 1 GB. With an XMS 3.0 driver it takes it in blocks of any size, so
programs see one large free block (DPMI, GetFreeSpace); Windows 3.1
takes blocks of at most 64 MB, and [w16] LargeMemory=0 in SYSTEM.INI
does the same. Each block a program allocates is still at most 16 MB,
as in Windows 3.1. On an 80286 w16 can use 16 MB at most.

HIMEM.SYS (w16's own, in this directory, or another XMS driver) must be
loaded in CONFIG.SYS: DEVICE=C:\W16\HIMEM.SYS, before other drivers. Its
switches: /HMAMIN=n (KB a program must ask for to get the high memory
area), /NUMHANDLES=n (1-128 blocks, 32), /INT15=n (KB left to programs
that use INT 15h), /MACHINE:AT, PS2 or BIOS (how address line A20 is
switched, when it cannot find out), /A20CONTROL:OFF (A20 left on when it
is on already), /VERBOSE. 386 Enhanced mode
(WIN /3, or WIN on a 386 with enough memory) uses w16's WIN386.EXE; the
devices it loads are named in SYSTEM.INI's [386Enh] section, and its
DOS programs run through SYSTEM\WINOA386.MOD. A window of a DOS program
uses the fonts EGA80WOA.FON, EGA40WOA.FON, CGA80WOA.FON and CGA40WOA.FON
(w16's own, in SYSTEM), else the OEM font.
