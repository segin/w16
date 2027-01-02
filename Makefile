# w16 build. Requires OpenWatcom v2 (WATCOM, default /opt/watcom), nasm,
# and a host C compiler. `make test` additionally needs DOSBox, DOSBox-X (the
# floating-point tests) and HDPMI16 (tools/fetch-hdpmi.sh).

WATCOM  ?= /opt/watcom
export WATCOM
export PATH := $(WATCOM)/binl64:$(PATH)

B       := build
DOS     := $(B)/dos
# every version resource's text, as this file has it (its rule is beside
# w16ver.h's): what carries such a text is remade when one changes
VERTEXT := $(B)/vertext.txt

HOSTCC  ?= cc
NASM    ?= nasm
WCC     := wcc
WLINK   := wlink

INC     := -Iinclude -Ikernel
# KERNEL: large model, SS != DS, 286, no stack checks, no default libraries
KCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -nt=_TEXT $(INC) -I$(B)/kernel
# bootstrap: small model, 8086, real mode
BCFLAGS := -q -bt=dos -ms -0 -s -zl -ox -wx -we $(INC)
# test applications: large model Windows programs, no C runtime
TCFLAGS := -q -bt=windows -ml -2 -s -zl -ox -wx -we \
           -i=$(WATCOM)/h -i=$(WATCOM)/h/win
# shell programs: medium model, 286, smart callbacks (DS from SS)
SCFLAGS := -q -bt=windows -mm -2 -s -zl -ox -wx -we -zWs \
           -i=$(WATCOM)/h -i=$(WATCOM)/h/win
NFLAGS  := -f obj -Ikernel/inc/
WRC     := wrc

KOBJS   := $(B)/kernel/kentry.o $(B)/kernel/kmain.o $(B)/kernel/util.o \
           $(B)/kernel/dpmi.o $(B)/kernel/global.o $(B)/kernel/module.o \
           $(B)/kernel/thunk.o $(B)/kernel/task.o $(B)/kernel/local.o \
           $(B)/kernel/kstr.o $(B)/kernel/loader.o $(B)/kernel/procinst.o \
           $(B)/kernel/mdb.o $(B)/kernel/resource.o $(B)/kernel/atom.o $(B)/kernel/file.o \
           $(B)/kernel/profile.o $(B)/kernel/dosx.o $(B)/kernel/winboot.o $(B)/kernel/selector.o $(B)/kernel/kmisc.o $(B)/kernel/fault.o \
           $(B)/kernel/toolhelp.o $(B)/kernel/khook.o $(B)/kernel/kmisc2.o \
           $(B)/kernel/vxlog.o
BOBJS   := $(B)/boot/boot0.o $(B)/boot/boot.o
W87OBJS := $(B)/win87em/win87em.o $(B)/win87em/emu.o
TESTS   := TK1 TK2 TK3 TK4 TK5 TK6 TK6N TK7 TK8 TK8T1 TK8T2 TK8T3 TK8T4 TK8T5 TK9 TK10 \
           TK11 TK12 TK13 TK14 TK15 TK16 TK17 TK17A TK19 TK54 TK58 TK60 TK61 TK62 TK64 TK65 TK66 TK76 TK86 TK93 \
           TK67P1 TK67P2 TK67P3 TK67P4 TK67P5 TK67P6 TK67P7 TK67P8 TK67P9 TK67P10 TK67P11 TK67P12 TK67P13
# probes for the Windows boot (tests/dropin.sh); not in make test
# DX probes (tests/dosxtest.sh): DOS extender probes in the KERNEL slot
DXPROBES := DX1 DX2 DX4 DX5 DX8 DX9 DX11 DX12
DROPIN   := TK20 TK21 TK22 TK23 TK24 TK25 TK26 TK27 TK28 TK29 TK30 TK31 TK32 TK33 TK34 TK35 TK36 TK37 TK38 TK39 TK40 TK41 TK42 TK43 TK44 TK45 TK46 TK47 TK48 TK49 TK50 TK51 TK51C TK52 TK53 TK55 TK55X TK56 TK57 TK59 TK63 TK68 TK68W TK73 TK74 TK69 TK69A TK70 TK71 TK75 TK78 TK77 TK79 TK80 TK81 TK82 TK83 TK84 TK85 TK87 TK95 TK96 TK97 TK98 TK99 TK102 TK103 TK104 TK105 TK106 TK107 MBH
# TK65's import DLLs (TK65IMP below)
TK65I   := TK65I1.DLL TK65I2.DLL TK65I3.DLL TK65I4.DLL TK65I5.DLL TK65I6.DLL TK65I7.DLL TK65I8.DLL TK65I9.DLL
# DLLs and files TK5 uses
TESTDLLS := TKDLL.DLL TKDLB.DLL TKID.TPL TKBAD.DLL TKNODEP.DLL TKNOD.DLL \
            TKUSEX.DLL TKEXEM.EXE TK15A.EXE TK16A.EXE TK16B.EXE TK16C.EXE TK16S.EXE TK16I.EXE TK61A.EXE \
            TK62A.EXE TKENT.DLL TKENT2.DLL TKBADNE.DLL TKBIGDG.DLL TKDG.DLL TKWA.DLL TKWB.DLL \
            TK64A.EXE TK64M.EXE TK64O.EXE TK64P.EXE TK65D.DLL $(TK65I) TK86A.EXE \
            TK66L.EXE TK66S.EXE TK66R.EXE TK66F.EXE TK66I.EXE TK66N.EXE TK66E.EXE TKBADNM.DLL \
            TK67H.EXE TK69L.DLL \
            TKEA.DLL TKEB.DLL TKEC.DLL TKED.DLL TKEE.DLL
# tools that run inside a (reference) Windows: tests/refrun.sh
WINTOOLS := SNAP SNAP2 TW2 TEXP3 TEXP2 TDDE TICONS THELP PMPERF CA1 CAPERF
SHELL_PM := $(B)/shell/start.o $(B)/shell/progman/main.o \
            $(B)/shell/progman/group.o $(B)/shell/progman/dialogs.o \
            $(B)/shell/progman/util.o $(B)/shell/progman/hotkey.o \
            $(B)/shell/progman/compat2.o $(B)/shell/progman/mdi2.o \
            $(B)/shell/progman/dde.o $(B)/shell/progman/iconx.o \
            $(B)/shell/progman/browse.o $(B)/shell/progman/help.o
ICONS    := $(foreach n,00 01 02 03 04 05 06 07 08 09 10 11 12 13 14 15 16 17 18 19 \
                         20 21 22 23 24 25 26 27 28 29 30 31 32 33 34 35 36 37 38 39 \
                         40 41 42 43 44 45,$(B)/shell/res/stock$(n).ico)

.SECONDARY:

.PHONY: all host dos shell shell2 test clean install-tree
all: host dos shell

# ---- MS-DOS 4.00 for the test machines (QEMU, 86Box, Windows/386 2.11):
# Microsoft's MIT-licensed source, vendored in msdos/ (msdos/README.w16),
# built by its own 1988 tools in DOSBox (tools/msdos-build.sh) into
# build/msdos/src. Without DOSBox it is skipped with a note.
MSDOS_OUT := $(B)/msdos/src/BIOS/IO.SYS
MSDOS_SRC := $(shell find msdos -type f)
.PHONY: msdos
all: msdos
msdos: $(MSDOS_OUT)
$(MSDOS_OUT): $(MSDOS_SRC) tools/msdos-build.sh
	@if command -v dosbox >/dev/null; then sh tools/msdos-build.sh; \
	else echo "msdos: DOSBox is not installed, so MS-DOS 4.00 (msdos/) is not built"; fi

host: $(B)/host/nedump
dos: $(DOS)/KRNL286.EXE $(DOS)/KRNL386.EXE $(DOS)/WIN87EM.DLL $(TESTS:%=$(DOS)/%.EXE) $(TESTDLLS:%=$(DOS)/%) \
     $(WINTOOLS:%=$(DOS)/%.EXE) \
     $(DOS)/KEYFEED.COM $(DOS)/POWEROFF.COM $(DOS)/WINENV.COM $(B)/hdd/MBR.BIN \
     $(DOS)/TK18.COM $(DROPIN:%=$(DOS)/%.EXE) $(DOS)/PENWIN.DLL $(DOS)/MS1.COM \
     $(DOS)/DOSX.EXE $(DOS)/DOSXT.EXE $(DXPROBES:%=$(DOS)/%.COM) $(DOS)/XM1.COM $(DOS)/NBSTUB.COM $(DOS)/DX6.EXE $(DOS)/DX7.EXE $(DOS)/DX10.EXE $(DOS)/DXD.COM

# ---- host tools ----
$(B)/host/nedump: tools/nedump.c include/w16/ne.h include/w16/types.h
	@mkdir -p $(@D)
	$(HOSTCC) -std=c99 -Wall -Wextra -O2 -Iinclude -o $@ $<

# ---- bootstrap (MZ stub) ----
$(B)/boot/%.o: kernel/boot/%.asm kernel/inc/intcall.inc
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/boot/%.o: kernel/boot/%.c kernel/*.h include/w16/*.h
	@mkdir -p $(@D)
	$(WCC) $(BCFLAGS) -fo=$@ $<
$(B)/boot/boot.exe: $(BOBJS)
	$(WLINK) option quiet format dos name $@ option map=$(B)/boot/boot.map \
	    file { $(BOBJS) }

# ---- KERNEL ----
$(B)/kernel/%.o: kernel/%.asm kernel/inc/intcall.inc
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/kernel/kapi.h: tools/kapiprag.py kernel/*.c kernel/*.h
	@mkdir -p $(@D)
	python3 tools/kapiprag.py $@ kernel/*.c kernel/*.h
$(B)/kernel/%.o: kernel/%.c kernel/*.h include/w16/*.h $(B)/kernel/kapi.h
	@mkdir -p $(@D)
	$(WCC) $(KCFLAGS) -fo=$@ $<
# KERNEL's code outgrew one segment: the Windows boot, the exports for
# Microsoft's modules and the profiles go in a second code segment,
# BOOT_TEXT (and file.c, when _TEXT had less room left than the
# padded KRNL386 of win386pad needs)
KBOOT_C := winboot dosx kmisc selector fault toolhelp kmisc2 profile file
$(KBOOT_C:%=$(B)/kernel/%.o): $(B)/kernel/%.o: kernel/%.c kernel/*.h include/w16/*.h $(B)/kernel/kapi.h
	@mkdir -p $(@D)
	$(WCC) $(KCFLAGS) -nt=BOOT_TEXT -fo=$@ $<
# the global heap (global.c) in a code segment of its own, HEAP_TEXT, as
# KRNL386's (below): _TEXT had outgrown 64K, and KERNEL then has 3.1's
# four segments (code, two more code segments, DGROUP: TK62 "kseg")
$(B)/kernel/global.o: kernel/global.c kernel/*.h include/w16/*.h $(B)/kernel/kapi.h
	@mkdir -p $(@D)
	$(WCC) $(KCFLAGS) -nt=HEAP_TEXT -fo=$@ $<
$(DOS)/KRNL286.EXE: $(KOBJS) $(B)/boot/boot.exe kernel/kernel.lnk
	@mkdir -p $(@D)
	$(WLINK) @kernel/kernel.lnk name $@ option stub=$(B)/boot/boot.exe \
	    option map=$(B)/kernel/krnl286.map file { $(KOBJS) }

# ---- KRNL386.EXE: the same kernel/ sources built with -DKRNL386 (the
# differences Windows 3.1's KRNL386 shows, each observed: see
# docs/notes/krnl386-handover.md), its objects in build/kernel386: 386
# code (wcc -3), with FS and GS pegged (-zfp -zgp): left to the compiler,
# it kept selectors in FS (util.c's string loops), and a 386 DOS
# extender, saving and reloading FS around an interrupt, faulted on one
# freed meanwhile (GP in DOSX with the selector as the error code). The
# assembly helpers KRNL386 needs are kernel/k386.asm ----
K386C := -3 -zfp -zgp -dKRNL386
K386OBJS := $(KOBJS:$(B)/kernel/%=$(B)/kernel386/%) $(B)/kernel386/k386.o $(B)/kernel386/k386c.o $(B)/kernel386/global386.o
$(B)/kernel386/%.o: kernel/%.asm kernel/inc/intcall.inc
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -DKRNL386 -o $@ $<
$(B)/kernel386/%.o: kernel/%.c kernel/*.h include/w16/*.h $(B)/kernel/kapi.h
	@mkdir -p $(@D)
	$(WCC) $(KCFLAGS) $(K386C) -fo=$@ $<
$(KBOOT_C:%=$(B)/kernel386/%.o) $(B)/kernel386/k386c.o: $(B)/kernel386/%.o: kernel/%.c kernel/*.h include/w16/*.h $(B)/kernel/kapi.h
	@mkdir -p $(@D)
	$(WCC) $(KCFLAGS) $(K386C) -nt=BOOT_TEXT -fo=$@ $<
# KRNL386's global heap (global386.c) in a code segment of its own
$(B)/kernel386/global386.o: kernel/global386.c kernel/*.h include/w16/*.h $(B)/kernel/kapi.h
	@mkdir -p $(@D)
	$(WCC) $(KCFLAGS) $(K386C) -nt=HEAP_TEXT -fo=$@ $<
$(DOS)/KRNL386.EXE: $(K386OBJS) $(B)/boot/boot.exe kernel/kernel.lnk
	@mkdir -p $(@D)
	$(WLINK) @kernel/kernel.lnk name $@ option stub=$(B)/boot/boot.exe \
	    option map=$(B)/kernel386/krnl386.map file { $(K386OBJS) }

# KRNL386 with its code shifted: build/kpad/N/KRNL386.EXE is KRNL386.EXE
# with N bytes of padding (kernel/kpad.asm) linked after thunk.o, so
# everything after it in _TEXT moves by N bytes; the boot test's
# win386pad runs a case on such KERNELs (bugs that depend on where code
# lands). Never installed; KPADS are the sizes win386pad uses.
KPADS := 8 96
dos: $(KPADS:%=$(B)/kpad/%/KRNL386.EXE)
$(B)/kpad/%/kpad.o: kernel/kpad.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -DKPAD=$* -o $@ $<
$(B)/kpad/%/KRNL386.EXE: $(K386OBJS) $(B)/kpad/%/kpad.o $(B)/boot/boot.exe kernel/kernel.lnk
	@mkdir -p $(@D)
	$(WLINK) @kernel/kernel.lnk name $@ option stub=$(B)/boot/boot.exe \
	    option map=$(@D)/krnl386.map \
	    file { $(patsubst $(B)/kernel386/thunk.o,$(B)/kernel386/thunk.o $(B)/kpad/$*/kpad.o,$(K386OBJS)) }

# ---- WIN87EM.DLL: floating-point support (win87em/) ----
$(B)/win87em/%.o: win87em/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/win87em/%.o: win87em/%.c win87em/emu.h
	@mkdir -p $(@D)
	$(WCC) $(KCFLAGS) -fo=$@ $<
$(DOS)/WIN87EM.DLL: $(W87OBJS) win87em/win87em.lnk
	@mkdir -p $(@D)
	$(WLINK) @win87em/win87em.lnk name $@ option map=$(B)/win87em/win87em.map \
	    file { $(W87OBJS) }

# ---- test applications: TKn.EXE = tests/apps/start.asm + tests/apps/tkn.c ----
$(B)/tests/start.o: tests/apps/start.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/tests/%.o: tests/apps/%.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
$(DOS)/TK%.EXE: $(B)/tests/start.o $(B)/tests/tk%.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk$*.map file { $(B)/tests/start.o $(B)/tests/tk$*.o }

$(B)/tests/tk3.o: tests/apps/tk3ref.h tests/apps/tk3ref286.h tests/apps/tklog.h
$(B)/tests/tk53.o: tests/apps/tk53ref.h tests/apps/tk53ref286.h tests/apps/tklog.h
$(B)/tests/tk54.o: tests/apps/tk54ref.h tests/apps/tk54ref286.h tests/apps/tklog.h
$(B)/tests/tk4.o: tests/apps/tk4ref.h tests/apps/tklog.h
$(B)/tests/tk5.o: tests/apps/tk5ref.h tests/apps/tklog.h
$(B)/tests/tk11.o: tests/apps/tk11ref.h tests/apps/tklog.h
$(B)/tests/tk13.o: tests/apps/tk13ref.h tests/apps/tk13ref286.h tests/apps/tklog.h
$(B)/tests/tk14.o: tests/apps/tk14ref.h tests/apps/tklog.h

# TK11.EXE: the in-memory module table probe (uses TK5's DLLs)
$(DOS)/TK11.EXE: $(B)/tests/start.o $(B)/tests/tk11.o $(B)/tests/prolog.o \
                tests/apps/app.lnk tests/apps/tk11.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk11.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk11.map \
	    file { $(B)/tests/start.o $(B)/tests/tk11.o $(B)/tests/prolog.o }
$(B)/tests/tk6.o: tests/apps/tk6ref.h tests/apps/tklog.h

# TK15.EXE: the task probe; it starts TK15A.EXE (tk15a.c, own start-up
# code tk15s.asm), which imports TKDLL.DLL and TKDLB.DLL
$(B)/tests/tk15.o: tests/apps/tk15ref.h tests/apps/tk15ref286.h tests/apps/tklog.h tests/apps/tk15.h
$(B)/tests/tk15a.o: tests/apps/tk15.h
$(DOS)/TK15.EXE: $(B)/tests/start.o $(B)/tests/tk15.o \
                tests/apps/app.lnk tests/apps/tk15.lnk tests/apps/tk15k.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk15.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk15.map file { $(B)/tests/start.o $(B)/tests/tk15.o }
$(DOS)/TK15A.EXE: $(B)/tests/tk15s.o $(B)/tests/tk15a.o \
                 tests/apps/app.lnk tests/apps/tk15a.lnk tests/apps/tk15k.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk15a.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk15a.map file { $(B)/tests/tk15s.o $(B)/tests/tk15a.o }

# TK22.EXE: the Windows boot probe (imports DiagOutput, KERNEL.340)
$(B)/tests/tk22.o: tests/apps/tk22ref.h tests/apps/tklog.h
$(DOS)/TK22.EXE: $(B)/tests/start.o $(B)/tests/tk22.o tests/apps/app.lnk tests/apps/tk22.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk22.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk22.map file { $(B)/tests/start.o $(B)/tests/tk22.o }

# TK20.EXE: the first window (imports InitApp, USER.5)
$(B)/tests/tk20.o: tests/apps/tk20ref.h tests/apps/tklog.h
$(DOS)/TK20.EXE: $(B)/tests/start.o $(B)/tests/tk20.o tests/apps/app.lnk tests/apps/tk20.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk20.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk20.map file { $(B)/tests/start.o $(B)/tests/tk20.o }

# TK21.EXE: the system timer (imports SYSTEM.2, 3, 6)
$(B)/tests/tk21.o: tests/apps/tk21ref.h tests/apps/tklog.h
$(DOS)/TK21.EXE: $(B)/tests/start.o $(B)/tests/tk21.o tests/apps/app.lnk tests/apps/tk21.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk21.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk21.map file { $(B)/tests/start.o $(B)/tests/tk21.o }

# TK101.EXE: a metafile played into a metafile DC, record by record
# (tests/apps/tk101.c)
$(DOS)/TK101.EXE: $(B)/tests/start.o $(B)/tests/tk101.o tests/apps/app.lnk tests/apps/tk101.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk101.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk101.map file { $(B)/tests/start.o $(B)/tests/tk101.o }
# TK100.EXE: WINSOCK's asynchronous lookup answered to a 16-bit window
# (WfW 3.11 with TCP/IP-32: tests/apps/tk100.c)
$(DOS)/TK100.EXE: $(B)/tests/start.o $(B)/tests/tk100.o tests/apps/app.lnk tests/apps/tk100.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk100.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk100.map file { $(B)/tests/start.o $(B)/tests/tk100.o }
# TK23.EXE: which set-up step stops the system timer
$(B)/tests/tk23.o: tests/apps/tk23ref.h tests/apps/tklog.h
$(DOS)/TK23.EXE: $(B)/tests/start.o $(B)/tests/tk23.o tests/apps/app.lnk tests/apps/tk23.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk23.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk23.map file { $(B)/tests/start.o $(B)/tests/tk23.o }

# TK24.EXE: GetTaskQueueDS/ES at register level (tk24s.asm)
$(B)/tests/tk24.o: tests/apps/tk24ref.h tests/apps/tklog.h
$(DOS)/TK24.EXE: $(B)/tests/start.o $(B)/tests/tk24.o $(B)/tests/tk24s.o tests/apps/app.lnk tests/apps/tk24.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk24.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk24.map file { $(B)/tests/start.o $(B)/tests/tk24.o $(B)/tests/tk24s.o }

# TK25.EXE: GetCodeInfo
$(B)/tests/tk25.o: tests/apps/tk25ref.h tests/apps/tklog.h
$(DOS)/TK25.EXE: $(B)/tests/start.o $(B)/tests/tk25.o tests/apps/app.lnk tests/apps/tk25.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk25.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk25.map file { $(B)/tests/start.o $(B)/tests/tk25.o }

# TK26.EXE: icons from a program's own resources (tk26.rc, stock icons)
$(B)/tests/tk26.o: tests/apps/tk26ref.h tests/apps/tklog.h
$(B)/tests/tk26.res: tests/apps/tk26.rc $(B)/shell/res/stock00.ico $(B)/shell/res/stock01.ico
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=$(B)/shell/res -fo=$@ $<
$(DOS)/TK26.EXE: $(B)/tests/start.o $(B)/tests/tk26.o $(B)/tests/tk26.res tests/apps/app.lnk tests/apps/tk26.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk26.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk26.map option resource=$(B)/tests/tk26.res \
	    file { $(B)/tests/start.o $(B)/tests/tk26.o }

# TK27.EXE: the cursor block LoadCursor gives
$(B)/tests/tk27.o: tests/apps/tk27ref.h tests/apps/tklog.h
$(DOS)/TK27.EXE: $(B)/tests/start.o $(B)/tests/tk27.o tests/apps/app.lnk tests/apps/tk27.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk27.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk27.map file { $(B)/tests/start.o $(B)/tests/tk27.o }

# TK28.EXE: cursors from a program's resources (tk28.rc; the cursor
# file is made by tests/apps/tk28cur.py)
$(B)/tests/tk28.cur: tests/apps/tk28cur.py
	@mkdir -p $(@D)
	python3 $< $@
$(B)/tests/tk28.o: tests/apps/tk28ref.h tests/apps/tklog.h
$(B)/tests/tk28.res: tests/apps/tk28.rc $(B)/tests/tk28.cur
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=$(B)/tests -fo=$@ $<
$(DOS)/TK28.EXE: $(B)/tests/start.o $(B)/tests/tk28.o $(B)/tests/tk28.res tests/apps/app.lnk tests/apps/tk28.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk28.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk28.map option resource=$(B)/tests/tk28.res \
	    file { $(B)/tests/start.o $(B)/tests/tk28.o }

# TK29.EXE: module usage counts under Windows
$(B)/tests/tk29.o: tests/apps/tk29ref.h tests/apps/tklog.h
$(DOS)/TK29.EXE: $(B)/tests/start.o $(B)/tests/tk29.o tests/apps/app.lnk tests/apps/tk29.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk29.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk29.map file { $(B)/tests/start.o $(B)/tests/tk29.o }

# TK30.EXE: resource handlers of DLLs
$(B)/tests/tk30.o: tests/apps/tk30ref.h tests/apps/tklog.h
$(DOS)/TK30.EXE: $(B)/tests/start.o $(B)/tests/tk30.o tests/apps/app.lnk tests/apps/tk30.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk30.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk30.map file { $(B)/tests/start.o $(B)/tests/tk30.o }

# TK31.EXE: which registers KERNEL's exports keep (tk31s.asm)
$(B)/tests/tk31.o: tests/apps/tk31ref.h tests/apps/tklog.h
$(DOS)/TK31.EXE: $(B)/tests/start.o $(B)/tests/tk31.o $(B)/tests/tk31s.o tests/apps/app.lnk tests/apps/tk31.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk31.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk31.map file { $(B)/tests/start.o $(B)/tests/tk31.o $(B)/tests/tk31s.o }

# TK32.EXE: the task-exit signal (tk32s.asm)
$(B)/tests/tk32.o: tests/apps/tk32ref.h tests/apps/tklog.h
$(DOS)/TK32.EXE: $(B)/tests/start.o $(B)/tests/tk32.o $(B)/tests/tk32s.o tests/apps/app.lnk tests/apps/tk32.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk32.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk32.map file { $(B)/tests/start.o $(B)/tests/tk32.o $(B)/tests/tk32s.o }

# TK33.EXE: stands in for WINOLDAP.MOD (how KERNEL starts DOS programs)
$(B)/tests/tk33.o: tests/apps/tk33ref.h tests/apps/tklog.h
$(DOS)/TK33.EXE: $(B)/tests/start.o $(B)/tests/tk33.o tests/apps/app.lnk tests/apps/tk33.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk33.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk33.map file { $(B)/tests/start.o $(B)/tests/tk33.o }

# TK73.EXE: what installers' start-up code asks of KERNEL (tk73s.asm)
$(B)/tests/tk73.o: tests/apps/tk73ref.h tests/apps/tklog.h
$(DOS)/TK73.EXE: $(B)/tests/start.o $(B)/tests/tk73.o $(B)/tests/tk73s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk73.map file { $(B)/tests/start.o $(B)/tests/tk73.o $(B)/tests/tk73s.o }

# TK74.EXE: FindResource through a name table (resource type 15; tk74.rc,
# the table made by tk74nt.py)
$(B)/tests/tk74.o: tests/apps/tk74ref.h tests/apps/tklog.h
$(B)/tests/tk74nt.bin: tests/apps/tk74nt.py
	@mkdir -p $(@D)
	python3 -I $< $@
$(B)/tests/tk74.res: tests/apps/tk74.rc $(B)/tests/tk74nt.bin
	@mkdir -p $(@D)
	cd $(B)/tests && $(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=tk74.res $(CURDIR)/tests/apps/tk74.rc
$(DOS)/TK74.EXE: $(B)/tests/start.o $(B)/tests/tk74.o $(B)/tests/tk74.res tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk74.map option resource=$(B)/tests/tk74.res \
	    file { $(B)/tests/start.o $(B)/tests/tk74.o }

# TK68W.EXE: stands in for WINOLDAP.MOD for TK68 (long command lines)
$(DOS)/TK68W.EXE: $(B)/tests/start.o $(B)/tests/tk68w.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk68w.map file { $(B)/tests/start.o $(B)/tests/tk68w.o }

# TK69A.EXE: TK69's program, importing TKID (the DLL search of a program
# in its own directory); TK69L.DLL: tkid.c as a DLL importing TKID
$(DOS)/TK69A.EXE: $(B)/tests/start.o $(B)/tests/tk69a.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win import ID_GET TKID.1 \
	    option map=$(B)/tests/tk69a.map file { $(B)/tests/start.o $(B)/tests/tk69a.o }
$(DOS)/TK69L.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/tknodep.o \
                  tests/apps/dll.lnk tests/apps/tkid.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tkid.lnk option modname=TK69L import NOFUNC TKID.1 \
	    name $@ libpath $(WATCOM)/lib286/win option map=$(B)/tests/tk69l.map \
	    file { $(B)/tests/dllstart.o $(B)/tests/dll/tknodep.o }

# TK70.EXE: Microsoft's OLE 2 libraries starting up (they are not w16's:
# the boot-test case staroff copies an installed set in)
$(DOS)/TK70.EXE: $(B)/tests/start.o $(B)/tests/tk70.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    import COBUILDVERSION COMPOBJ.1 import COINITIALIZE COMPOBJ.2 \
	    import COUNINITIALIZE COMPOBJ.3 import COGETMALLOC COMPOBJ.4 \
	    import OLEBUILDVERSION OLE2.1 import OLEINITIALIZE OLE2.2 \
	    import OLEUNINITIALIZE OLE2.3 import STGCREATEDOCFILE STORAGE.1 import INITAPP USER.5 \
	    option map=$(B)/tests/tk70.map file { $(B)/tests/start.o $(B)/tests/tk70.o }

# TK71.EXE: the registers USER calls a window procedure with (tk71s.asm)
$(DOS)/TK71.EXE: $(B)/tests/start.o $(B)/tests/tk71.o $(B)/tests/tk71s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win import INITAPP USER.5 \
	    option map=$(B)/tests/tk71.map file { $(B)/tests/start.o $(B)/tests/tk71.o $(B)/tests/tk71s.o }

# TK77.EXE: ExitWindowsExec, three rounds (tests/apps/tk77.c); TK77D.COM
# (tests/dos/tk77d.asm), the DOS program it has run, logs its tail
$(DOS)/TK77.EXE: $(B)/tests/start.o $(B)/tests/tk77.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win import INITAPP USER.5 \
	    import EXITWINDOWSEXEC USER.246 \
	    option map=$(B)/tests/tk77.map file { $(B)/tests/start.o $(B)/tests/tk77.o }
$(DOS)/TK77D.COM: tests/dos/tk77d.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
dos: $(DOS)/TK77D.COM
# TK55X.EXE: Windows ended by the shell through ExitKernel, the drivers
# never disabled (tests/dosstrun.sh; boot-test case win386exit)
$(DOS)/TK55X.EXE: $(B)/tests/start.o $(B)/tests/tk55x.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk55x.map file { $(B)/tests/start.o $(B)/tests/tk55x.o }

# TK75.EXE: what WM_MDICREATE does with the child's style (MDIS_ALLCHILDSTYLES)
$(DOS)/TK75.EXE: $(B)/tests/start.o $(B)/tests/tk75.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win import INITAPP USER.5 \
	    option map=$(B)/tests/tk75.map file { $(B)/tests/start.o $(B)/tests/tk75.o }

# TK82.EXE: a program that ends with INT 21h 4Ch, its windows still there
# (tests/apps/tk82.c; boot-test case appexit)
$(DOS)/TK82.EXE: $(B)/tests/start.o $(B)/tests/tk82.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win import INITAPP USER.5 \
	    option map=$(B)/tests/tk82.map file { $(B)/tests/start.o $(B)/tests/tk82.o }
# TK82A.EXE: the same program as a module of its own, for the cases (one
# instance each: an EXE's __loadds procedures have its first instance's DS)
$(DOS)/TK82A.EXE: $(B)/tests/start.o $(B)/tests/tk82.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win import INITAPP USER.5 \
	    option map=$(B)/tests/tk82a.map file { $(B)/tests/start.o $(B)/tests/tk82.o }
dos: $(DOS)/TK82A.EXE

# TK80.EXE: a PE file's start with W32SYS.DLL there (tests/apps/tk80.c);
# TK80D.DLL (module W32SYS) logs what its third entry is given
$(DOS)/TK80D.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/tk80d.o tests/apps/dll.lnk tests/apps/tk80d.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk80d.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk80d.map file { $(B)/tests/dllstart.o $(B)/tests/dll/tk80d.o }
dos: $(DOS)/TK80D.DLL
# TK85.EXE: a program's fault, the Application Error box and what follows
# (tests/apps/tk85.c, the faults and TOOLHELP callback tk85s.asm); TK85A.EXE
# the same program as the cases' module; TK85D/L/W.DLL (tk85d.asm) fault
# when called, in their initialisation, in their WEP
$(DOS)/TK85.EXE: $(B)/tests/start.o $(B)/tests/tk85.o $(B)/tests/tk85s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win import INITAPP USER.5 \
	    option map=$(B)/tests/tk85.map file { $(B)/tests/start.o $(B)/tests/tk85.o $(B)/tests/tk85s.o }
$(DOS)/TK85A.EXE: $(B)/tests/start.o $(B)/tests/tk85.o $(B)/tests/tk85s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win import INITAPP USER.5 \
	    option map=$(B)/tests/tk85a.map file { $(B)/tests/start.o $(B)/tests/tk85.o $(B)/tests/tk85s.o }
$(B)/tests/tk85d.o: tests/apps/tk85d.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/tests/tk85l.o: tests/apps/tk85d.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -DLIBFAULT -o $@ $<
$(B)/tests/tk85w.o: tests/apps/tk85d.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -DWEPFAULT -o $@ $<
$(B)/tests/tk85o.o: tests/apps/tk85d.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -DWEPLOG="'O'" -o $@ $<
$(B)/tests/tk85q.o: tests/apps/tk85d.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -DWEPLOG="'Q'" -o $@ $<
$(B)/tests/tk85p.o: tests/apps/tk85d.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -DWEPLOG="'P'" -DWEPSTACK -o $@ $<
$(DOS)/TK85D.DLL: $(B)/tests/tk85d.o tests/apps/tk85d.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk85d.lnk name $@ libpath $(WATCOM)/lib286/win option modname=TK85D \
	    option map=$(B)/tests/tk85d.map file { $< }
$(DOS)/TK85L.DLL: $(B)/tests/tk85l.o tests/apps/tk85d.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk85d.lnk name $@ libpath $(WATCOM)/lib286/win option modname=TK85L \
	    option map=$(B)/tests/tk85l.map file { $< }
$(DOS)/TK85W.DLL: $(B)/tests/tk85w.o tests/apps/tk85d.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk85d.lnk name $@ libpath $(WATCOM)/lib286/win option modname=TK85W \
	    option map=$(B)/tests/tk85w.map file { $< }
$(DOS)/TK85O.DLL: $(B)/tests/tk85o.o tests/apps/tk85d.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk85d.lnk name $@ libpath $(WATCOM)/lib286/win option modname=TK85O \
	    option map=$(B)/tests/tk85o.map file { $< }
$(DOS)/TK85Q.DLL: $(B)/tests/tk85q.o tests/apps/tk85d.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk85d.lnk name $@ libpath $(WATCOM)/lib286/win option modname=TK85Q \
	    option map=$(B)/tests/tk85q.map file { $< }
$(DOS)/TK85P.DLL: $(B)/tests/tk85p.o tests/apps/tk85d.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk85d.lnk name $@ libpath $(WATCOM)/lib286/win option modname=TK85P \
	    option map=$(B)/tests/tk85p.map file { $< }
$(DOS)/TK85B.EXE: $(B)/tests/start.o $(B)/tests/tk85.o $(B)/tests/tk85s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win import INITAPP USER.5 \
	    import D_GP TK85P.2 reference D_GP \
	    option map=$(B)/tests/tk85b.map file { $(B)/tests/start.o $(B)/tests/tk85.o $(B)/tests/tk85s.o }
dos: $(DOS)/TK85A.EXE $(DOS)/TK85D.DLL $(DOS)/TK85L.DLL $(DOS)/TK85W.DLL $(DOS)/TK85O.DLL \
    $(DOS)/TK85P.DLL $(DOS)/TK85Q.DLL $(DOS)/TK85B.EXE
# TK84.EXE: the stack KERNEL's string functions use below their caller's
# (tests/apps/tk84.c, the meter tk84s.asm)
$(B)/tests/tk84.o: tests/apps/tk84ref.h tests/apps/tklog.h
$(DOS)/TK84.EXE: $(B)/tests/start.o $(B)/tests/tk84.o $(B)/tests/tk84s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk84.map file { $(B)/tests/start.o $(B)/tests/tk84.o $(B)/tests/tk84s.o }
# TK81.EXE: KERNEL's default resource handler given a block with data
$(B)/tests/tk81.o: tests/apps/tk81ref.h tests/apps/tklog.h
$(B)/tests/tk81.res: tests/apps/tk81.rc
	@mkdir -p $(@D)
	cd $(B)/tests && $(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=tk81.res $(CURDIR)/tests/apps/tk81.rc
$(DOS)/TK81.EXE: $(B)/tests/start.o $(B)/tests/tk81.o $(B)/tests/tk81.res tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk81.map option resource=$(B)/tests/tk81.res \
	    file { $(B)/tests/start.o $(B)/tests/tk81.o }

# TK83.EXE: a module table made by a program (Win32s's 16-bit modules)
$(B)/tests/tk83.o: tests/apps/tk83ref.h tests/apps/tklog.h
$(DOS)/TK83.EXE: $(B)/tests/start.o $(B)/tests/tk83.o tests/apps/app.lnk tests/apps/tk83.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk83.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk83.map file { $(B)/tests/start.o $(B)/tests/tk83.o }

# US40.EXE: LoadBitmap of 1-bit DIBs with a colour table not black and
# white (CARDS.DLL's red cards); its bitmaps made by us40bmp.py
$(B)/tests/us40.o: tests/apps/us40ref.h tests/apps/tklog.h
$(B)/tests/us40.res: tests/apps/us40.rc tests/apps/us40bmp.py
	@mkdir -p $(@D)
	python3 tests/apps/us40bmp.py $(B)/tests
	cd $(B)/tests && $(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=us40.res $(CURDIR)/tests/apps/us40.rc
$(DOS)/US40.EXE: $(B)/tests/start.o $(B)/tests/us40.o $(B)/tests/us40.res tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us40.map option resource=$(B)/tests/us40.res \
	    file { $(B)/tests/start.o $(B)/tests/us40.o }
dos: $(DOS)/US40.EXE
# US41.EXE: what DefWindowProc's WM_NCACTIVATE repaints (Freecell's menu bar)
$(B)/tests/us41.o: tests/apps/us41ref.h tests/apps/tklog.h
$(DOS)/US41.EXE: $(B)/tests/start.o $(B)/tests/us41.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us41.map file { $(B)/tests/start.o $(B)/tests/us41.o }
dos: $(DOS)/US41.EXE
# US48.EXE: what 7-Zip's Win32 programs through Win32s showed wrong (menus, edits)
$(B)/tests/us48.o: tests/apps/us48ref.h tests/apps/tklog.h
$(DOS)/US48.EXE: $(B)/tests/start.o $(B)/tests/us48.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us48.map file { $(B)/tests/start.o $(B)/tests/us48.o }
dos: $(DOS)/US48.EXE
# US49: a program spinning on PeekMessage while other tasks (Program
# Manager's Run dialog, a window with a timer) must go on (tests/apps/us49.c)
$(B)/tests/us49.o: tests/apps/us49ref.h tests/apps/tklog.h
$(DOS)/US49.EXE: $(B)/tests/start.o $(B)/tests/us49.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us49.map file { $(B)/tests/start.o $(B)/tests/us49.o }
dos: $(DOS)/US49.EXE
$(B)/tests/us49b.o: tests/apps/us49.c tests/apps/us49ref.h tests/apps/tklog.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -DUS49_OTHER -fo=$@ tests/apps/us49.c
$(DOS)/US49B.EXE: $(B)/tests/start.o $(B)/tests/us49b.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us49b.map file { $(B)/tests/start.o $(B)/tests/us49b.o }
dos: $(DOS)/US49B.EXE

# TK79.EXE: faults with a stack the fault report must not trust
$(DOS)/TK79.EXE: $(B)/tests/start.o $(B)/tests/tk79.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk79.map file { $(B)/tests/start.o $(B)/tests/tk79.o }

# TK78.EXE: a self-loading program (NE flag 0800h) whose loader logs what
# KERNEL gives it; tk78s.asm and tk78l.c make segment 1, the loader
# segment, which needs no data segment (-zc -zu -zdf)
$(B)/tests/tk78l.o: tests/apps/tk78l.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zc -zu -zdf -fo=$@ $<
$(B)/tests/tk78.o: tests/apps/tk78.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zc -fo=$@ $<
$(DOS)/TK78.EXE: $(B)/tests/tk78s.o $(B)/tests/tk78l.o $(B)/tests/start.o $(B)/tests/tk78.o \
                tests/apps/app.lnk tests/apps/tk78.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk78.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk78.map \
	    file { $(B)/tests/tk78s.o $(B)/tests/tk78l.o $(B)/tests/start.o $(B)/tests/tk78.o }
	python3 tools/nemark.py $@ 3.10 +0800

# TK57.EXE: KERNEL in 386 Enhanced mode: WinFlags, the Reboot API (tk57s.asm)
$(B)/tests/tk57.o: tests/apps/tk57ref.h tests/apps/tklog.h
$(DOS)/TK57.EXE: $(B)/tests/start.o $(B)/tests/tk57.o $(B)/tests/tk57s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk57.map file { $(B)/tests/start.o $(B)/tests/tk57.o $(B)/tests/tk57s.o }

# TK88.EXE: the processor and the coprocessor as Windows reports them
# (GetWinFlags, DPMI 0400h and 0E00h; tk88s.asm, tests/cpuflags.sh)
dos: $(DOS)/TK88.EXE
$(B)/tests/tk88.o: tests/apps/tk88ref.h tests/apps/tklog.h
$(DOS)/TK88.EXE: $(B)/tests/start.o $(B)/tests/tk88.o $(B)/tests/tk88s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk88.map file { $(B)/tests/start.o $(B)/tests/tk88.o $(B)/tests/tk88s.o }

# TK34.EXE: WinOldApCall, KERNEL.151 (tk34s.asm)
$(B)/tests/tk34.o: tests/apps/tk34ref.h tests/apps/tklog.h
$(DOS)/TK34.EXE: $(B)/tests/start.o $(B)/tests/tk34.o $(B)/tests/tk34s.o tests/apps/app.lnk tests/apps/tk34.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk34.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk34.map file { $(B)/tests/start.o $(B)/tests/tk34.o $(B)/tests/tk34s.o }

# TK35.EXE: a task's directory and windir (logs to C:\TK35.LOG)
$(DOS)/TK35.EXE: $(B)/tests/start.o $(B)/tests/tk35.o tests/apps/app.lnk tests/apps/tk35.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk35.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk35.map file { $(B)/tests/start.o $(B)/tests/tk35.o }

# LLP.EXE: LoadLibrary of a DLL from a 16-bit program (tests/apps/llp.c)
$(DOS)/LLP.EXE: $(B)/tests/start.o $(B)/tests/llp.o $(B)/tests/llps.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/llp.map file { $(B)/tests/start.o $(B)/tests/llp.o $(B)/tests/llps.o }
# ITD.DLL: InitTask from a DLL's initialisation (tests/apps/itd.asm, LLP)
$(DOS)/ITD.DLL: $(B)/tests/itd.o tests/apps/itd.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/itd.lnk libpath $(WATCOM)/lib286/win file $(B)/tests/itd.o
# TK105.EXE: Win32s's device called directly (tests/apps/tk105.c)
$(DOS)/TK105.EXE: $(B)/tests/start.o $(B)/tests/tk105.o $(B)/tests/tk105s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk105.map file { $(B)/tests/start.o $(B)/tests/tk105.o $(B)/tests/tk105s.o }
# TK106.EXE: LocalNotify's registers (tests/apps/tk106.c; tk50s.asm records them)
$(DOS)/TK106.EXE: $(B)/tests/start.o $(B)/tests/tk106.o $(B)/tests/tk50s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk106.map file { $(B)/tests/start.o $(B)/tests/tk106.o $(B)/tests/tk50s.o }
# MBH.EXE: a system-modal MessageBox with MB_ICONHAND (tests/apps/mbh.c)
$(DOS)/MBH.EXE: $(B)/tests/start.o $(B)/tests/mbh.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/mbh.map file { $(B)/tests/start.o $(B)/tests/mbh.o }
# TK2.EXE: an import KERNEL does not have (KERNEL.27, tk2.lnk)
$(DOS)/TK2.EXE: $(B)/tests/start.o $(B)/tests/tk2.o tests/apps/app.lnk tests/apps/tk2.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk2.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk2.map file { $(B)/tests/start.o $(B)/tests/tk2.o }

# TK50.EXE: the KERNEL exports w16 lacked, at register level (tk50s.asm)
$(B)/tests/tk50.o: tests/apps/tk50ref.h tests/apps/tk50ref286.h tests/apps/tklog.h
$(DOS)/TK50.EXE: $(B)/tests/start.o $(B)/tests/tk50.o $(B)/tests/tk50s.o tests/apps/app.lnk tests/apps/tk50.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk50.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk50.map file { $(B)/tests/start.o $(B)/tests/tk50.o $(B)/tests/tk50s.o }

# TK51.EXE: THHOOK, ToolHelpHook and TOOLHELP.DLL (tk51s.asm, tk50s.asm);
# TK51C.EXE, the program it starts, only ends
$(B)/tests/tk51.o: tests/apps/tk51ref.h tests/apps/tklog.h
$(DOS)/TK51.EXE: $(B)/tests/start.o $(B)/tests/tk51.o $(B)/tests/tk51s.o $(B)/tests/tk50s.o \
                tests/apps/app.lnk tests/apps/tk51.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk51.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk51.map \
	    file { $(B)/tests/start.o $(B)/tests/tk51.o $(B)/tests/tk51s.o $(B)/tests/tk50s.o }
$(DOS)/TK51C.EXE: $(B)/tests/start.o $(B)/tests/tk51c.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk51c.map file { $(B)/tests/start.o $(B)/tests/tk51c.o }

# TK36.EXE: the volume label through the DOS extender
$(B)/tests/tk36.o: tests/apps/tk36ref.h tests/apps/tklog.h
$(DOS)/TK36.EXE: $(B)/tests/start.o $(B)/tests/tk36.o tests/apps/app.lnk tests/apps/tk36.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk36.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk36.map file { $(B)/tests/start.o $(B)/tests/tk36.o }

# TK37.EXE: who sets a module's icon and cursor handlers
$(B)/tests/tk37.o: tests/apps/tk37ref.h tests/apps/tklog.h
$(DOS)/TK37.EXE: $(B)/tests/start.o $(B)/tests/tk37.o tests/apps/app.lnk tests/apps/tk37.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk37.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk37.map file { $(B)/tests/start.o $(B)/tests/tk37.o }

# TK38.EXE: __GP tables, HasGPHandler, SetSigHandler
$(B)/tests/tk38.o: tests/apps/tk38ref.h tests/apps/tklog.h
$(DOS)/TK38.EXE: $(B)/tests/start.o $(B)/tests/tk38.o tests/apps/app.lnk tests/apps/tk38.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk38.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk38.map file { $(B)/tests/start.o $(B)/tests/tk38.o }

# TK39.EXE: calls given a bad pointer (__GP recovery)
$(B)/tests/tk39.o: tests/apps/tk39ref.h tests/apps/tklog.h
$(DOS)/TK39.EXE: $(B)/tests/start.o $(B)/tests/tk39.o tests/apps/app.lnk tests/apps/tk39.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk39.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk39.map file { $(B)/tests/start.o $(B)/tests/tk39.o }

# TK40.EXE and its PENWIN.DLL: the state a __GP recovery routine gets
$(B)/tests/tk40.o: tests/apps/tk40ref.h tests/apps/tklog.h
$(DOS)/TK40.EXE: $(B)/tests/start.o $(B)/tests/tk40.o tests/apps/app.lnk tests/apps/tk40.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk40.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk40.map file { $(B)/tests/start.o $(B)/tests/tk40.o }
$(B)/tests/tk40d.o: tests/apps/tk40d.asm
	@mkdir -p $(@D)
	nasm -f obj -o $@ $<
$(DOS)/PENWIN.DLL: $(B)/tests/tk40d.o tests/apps/tk40d.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk40d.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk40d.map file { $(B)/tests/tk40d.o }

# TK41.EXE: what K327 (HandleParamError) does (tk41s.asm)
$(B)/tests/tk41.o: tests/apps/tk41ref.h tests/apps/tklog.h
$(DOS)/TK41.EXE: $(B)/tests/start.o $(B)/tests/tk41.o $(B)/tests/tk41s.o tests/apps/app.lnk tests/apps/tk41.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk41.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk41.map file { $(B)/tests/start.o $(B)/tests/tk41.o $(B)/tests/tk41s.o }

# TK42.EXE: per-task interrupt vectors
$(B)/tests/tk42.o: tests/apps/tk42ref.h tests/apps/tklog.h
$(DOS)/TK42.EXE: $(B)/tests/start.o $(B)/tests/tk42.o tests/apps/app.lnk tests/apps/tk42.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk42.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk42.map file { $(B)/tests/start.o $(B)/tests/tk42.o }

# TK43.EXE: BX, CX, ES after the global-heap calls (tk31s.asm)
$(B)/tests/tk43.o: tests/apps/tk43ref.h tests/apps/tklog.h
$(DOS)/TK43.EXE: $(B)/tests/start.o $(B)/tests/tk43.o $(B)/tests/tk31s.o tests/apps/app.lnk tests/apps/tk43.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk43.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk43.map file { $(B)/tests/start.o $(B)/tests/tk43.o $(B)/tests/tk31s.o }

# TK44.EXE: where keyboard interrupts go after the boot (tk44s.asm)
$(B)/tests/tk44.o: tests/apps/tk44ref.h tests/apps/tklog.h
$(DOS)/TK44.EXE: $(B)/tests/start.o $(B)/tests/tk44.o $(B)/tests/tk44s.o tests/apps/app.lnk tests/apps/tk44.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk44.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk44.map file { $(B)/tests/start.o $(B)/tests/tk44.o $(B)/tests/tk44s.o }

# TK45.EXE: the PICs while Windows is idle
$(B)/tests/tk45.o: tests/apps/tk45ref.h tests/apps/tklog.h
$(DOS)/TK45.EXE: $(B)/tests/start.o $(B)/tests/tk45.o tests/apps/app.lnk tests/apps/tk45.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk45.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk45.map file { $(B)/tests/start.o $(B)/tests/tk45.o }

# TK46.EXE: INT 15h C207h with a protected-mode handler (tk46s.asm)
$(B)/tests/tk46.o: tests/apps/tk46ref.h tests/apps/tklog.h
$(DOS)/TK46.EXE: $(B)/tests/start.o $(B)/tests/tk46.o $(B)/tests/tk46s.o tests/apps/app.lnk tests/apps/tk46.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk46.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk46.map file { $(B)/tests/start.o $(B)/tests/tk46.o $(B)/tests/tk46s.o }

# TK47.EXE: INT 15h C207h with a code selector below 1 MB (tk47s.asm)
$(B)/tests/tk47.o: tests/apps/tk47ref.h tests/apps/tklog.h
$(DOS)/TK47.EXE: $(B)/tests/start.o $(B)/tests/tk47.o $(B)/tests/tk47s.o tests/apps/app.lnk tests/apps/tk47.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk47.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk47.map file { $(B)/tests/start.o $(B)/tests/tk47.o $(B)/tests/tk47s.o }

# TK48.EXE: INT 15h C2xxh and INT 33h from protected mode
$(B)/tests/tk48.o: tests/apps/tk48ref.h tests/apps/tklog.h
$(DOS)/TK48.EXE: $(B)/tests/start.o $(B)/tests/tk48.o tests/apps/app.lnk tests/apps/tk48.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk48.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk48.map file { $(B)/tests/start.o $(B)/tests/tk48.o }

# TK49.EXE: writes out MS1.COM's log (tests/dos/ms1.asm)
$(B)/tests/tk49.o: tests/apps/tk49ref.h tests/apps/tklog.h
$(DOS)/TK49.EXE: $(B)/tests/start.o $(B)/tests/tk49.o tests/apps/app.lnk tests/apps/tk49.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk49.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk49.map file { $(B)/tests/start.o $(B)/tests/tk49.o }
# VIDMODE.COM: exit code = the BIOS video mode (boot-test lastexit)
$(DOS)/VIDMODE.COM: tests/dos/vidmode.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
dos: $(DOS)/VIDMODE.COM
# TXTDUMP.COM: the text screen to C:\SCREEN.TXT (boot-test faultrep)
$(DOS)/TXTDUMP.COM: tests/dos/txtdump.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
dos: $(DOS)/TXTDUMP.COM
# CLOCKSET.COM: DOS's date and time set to a fixed moment (tests/dropin.sh,
# before WIN: screens never show the host's clock)
$(DOS)/CLOCKSET.COM: tests/dos/clockset.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
dos: $(DOS)/CLOCKSET.COM
# MS1.COM: a real-mode TSR recording the PS/2 pointing-device calls (TK49 reads it)
$(DOS)/MS1.COM: tests/dos/ms1.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<

# TK16.EXE: task probe, part 2; its helpers TK16A (plain), TK16B (imports
# TKBAD.DLL), TK16C (a second data segment) and TK16S (a 1K stack and a
# 20h-byte heap) are all tk16a.c
$(B)/tests/tk16.o: tests/apps/tk16ref.h tests/apps/tk16ref286.h tests/apps/tklog.h tests/apps/tk15.h tests/apps/tk16.h
$(DOS)/TK16.EXE: $(B)/tests/start.o $(B)/tests/tk16.o \
                tests/apps/app.lnk tests/apps/tk16.lnk tests/apps/tk15k.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk16.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk16.map file { $(B)/tests/start.o $(B)/tests/tk16.o }
$(B)/tests/tk16%.o: tests/apps/tk16a.c tests/apps/tk15.h tests/apps/tk16.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) $(if $(filter B,$*),-dTK16_BAD) $(if $(filter C,$*),-dTK16_FAR) \
	    -fo=$@ $<
$(DOS)/TK16%.EXE: $(B)/tests/tk15s.o $(B)/tests/tk16%.o \
                  tests/apps/app.lnk tests/apps/tk16.lnk tests/apps/tk15k.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk16.lnk $(if $(filter B,$*),import ID_GET TKBAD) \
	    $(if $(filter S,$*),option stack=1k option heapsize=32) \
	    name $@ libpath $(WATCOM)/lib286/win option map=$(B)/tests/tk16$*.map \
	    file { $(B)/tests/tk15s.o $(B)/tests/tk16$*.o }

# TK16I.EXE: TK16A with its data segment stored iterated
$(DOS)/TK16I.EXE: $(DOS)/TK16A.EXE tools/mkiterated.py
	python3 tools/mkiterated.py $< $@ ABABABABABABABAB

# TK17.EXE: the selector probe, with descriptor helpers in tk17s.asm
# (TK17A: its huge-block part, the same source with TK17A defined)
$(B)/tests/tk17.o: tests/apps/tk17ref.h tests/apps/tk17ref286.h tests/apps/tklog.h
$(B)/tests/tk17A.o: tests/apps/tk17.c tests/apps/tk17aref.h tests/apps/tk17aref286.h tests/apps/tklog.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -dTK17A -fo=$@ $<
$(DOS)/TK17.EXE $(DOS)/TK17A.EXE: $(DOS)/TK17%.EXE: $(B)/tests/start.o $(B)/tests/tk17%.o \
                $(B)/tests/tk17s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk17$*.map \
	    file { $(B)/tests/start.o $(B)/tests/tk17$*.o $(B)/tests/tk17s.o }

# TK19.EXE: the global heap probe (KERNEL imports by ordinal: tk19k.lnk)
$(B)/tests/tk19.o: tests/apps/tk19ref.h tests/apps/tklog.h
$(DOS)/TK19.EXE: $(B)/tests/start.o $(B)/tests/tk19.o $(B)/tests/tk19n.o \
                tests/apps/app.lnk tests/apps/tk19.lnk tests/apps/tk19k.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk19.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk19.map \
	    file { $(B)/tests/start.o $(B)/tests/tk19.o $(B)/tests/tk19n.o }

# TK60.EXE: finding loaded modules by name (module TKSIXTY: tk60.lnk)
$(B)/tests/tk60.o: tests/apps/tk60ref.h tests/apps/tklog.h
$(DOS)/TK60.EXE: $(B)/tests/start.o $(B)/tests/tk60.o tests/apps/app.lnk tests/apps/tk60.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk60.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk60.map file { $(B)/tests/start.o $(B)/tests/tk60.o }
# TK61.EXE: freed selectors (descriptor helpers tk17s.asm, tk61s.asm);
# TK61A.EXE, the task it starts, ends with its blocks in FS and GS
$(B)/tests/tk61.o: tests/apps/tk61ref.h tests/apps/tk61ref286.h tests/apps/tklog.h tests/apps/tk61.h
$(B)/tests/tk61a.o: tests/apps/tk61.h
$(DOS)/TK61.EXE: $(B)/tests/start.o $(B)/tests/tk61.o $(B)/tests/tk17s.o $(B)/tests/tk61s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk61.map \
	    file { $(B)/tests/start.o $(B)/tests/tk61.o $(B)/tests/tk17s.o $(B)/tests/tk61s.o }
$(DOS)/TK61A.EXE: $(B)/tests/start.o $(B)/tests/tk61a.o $(B)/tests/tk17s.o $(B)/tests/tk61s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk61a.map \
	    file { $(B)/tests/start.o $(B)/tests/tk61a.o $(B)/tests/tk17s.o $(B)/tests/tk61s.o }
# TK62.EXE: the KERNEL audit's regressions and observations; TK62A.EXE,
# the task it starts; TKENT.DLL and TKENT2.DLL, entry tables of 13300 and
# 12000 entries (tools/mkne.py)
$(B)/tests/tk62.o: tests/apps/tk62ref.h tests/apps/tk62ref286.h tests/apps/tklog.h tests/apps/tk62.h
$(B)/tests/tk62a.o: tests/apps/tk62.h
$(DOS)/TK62.EXE: $(B)/tests/start.o $(B)/tests/tk62.o $(B)/tests/tk17s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk62.map \
	    file { $(B)/tests/start.o $(B)/tests/tk62.o $(B)/tests/tk17s.o }
$(DOS)/TK62A.EXE: $(B)/tests/start.o $(B)/tests/tk62a.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk62a.map file { $(B)/tests/start.o $(B)/tests/tk62a.o }
$(DOS)/TKENT.DLL: tools/mkne.py
	@mkdir -p $(@D)
	python3 tools/mkne.py $@ --module TKENT --entries 13300
$(DOS)/TKENT2.DLL: tools/mkne.py
	@mkdir -p $(@D)
	python3 tools/mkne.py $@ --module TKENT2 --entries 12000
# TKBADNE.DLL: an entry table length that runs the tables past 64K (H9)
$(DOS)/TKBADNE.DLL: tools/mkne.py
	@mkdir -p $(@D)
	python3 tools/mkne.py $@ --module TKBADNE --entry-len 0xFFF0
# TKBIGDG.DLL: a DGROUP with FFF8h bytes of file data (H7); TKDG.DLL: 100h
$(DOS)/TKBIGDG.DLL: tools/mkne.py
	@mkdir -p $(@D)
	python3 tools/mkne.py $@ --module TKBIGDG --dgroup 0xFFF8
# TKWA.DLL imports TKWB.DLL: TK62 "wep" (the order of their WEPs)
$(DOS)/TKWA.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/tkwa.o tests/apps/dll.lnk tests/apps/tkwa.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tkwa.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tkwa.map file { $(B)/tests/dllstart.o $(B)/tests/dll/tkwa.o }
$(DOS)/TKWB.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/tkwb.o tests/apps/dll.lnk tests/apps/tkwb.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tkwb.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tkwb.map file { $(B)/tests/dllstart.o $(B)/tests/dll/tkwb.o }
$(DOS)/TKDG.DLL: tools/mkne.py
	@mkdir -p $(@D)
	python3 tools/mkne.py $@ --module TKDG --dgroup 0x100
# TK86.EXE: the second KERNEL audit's regressions and observations
# (tests/apps/tk86.c); TK86A.EXE, the task it starts
$(B)/tests/tk86.o: tests/apps/tk86ref.h tests/apps/tk86ref286.h tests/apps/tklog.h tests/apps/tk86.h
$(B)/tests/tk86a.o: tests/apps/tk86.h
$(DOS)/TK86.EXE: $(B)/tests/start.o $(B)/tests/tk86.o $(B)/tests/tk86s.o tests/apps/app.lnk tests/apps/tk86.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk86.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk86.map \
	    file { $(B)/tests/start.o $(B)/tests/tk86.o $(B)/tests/tk86s.o }
$(DOS)/TK86A.EXE: $(B)/tests/start.o $(B)/tests/tk86a.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk86a.map file { $(B)/tests/start.o $(B)/tests/tk86a.o }

# TK93.EXE: KERNEL behaviour observed on 3.1 before w16 changed (tests/apps/tk93.c)
$(B)/tests/tk93.o: tests/apps/tk93ref.h tests/apps/tk93ref286.h tests/apps/tklog.h
$(DOS)/TK93.EXE: $(B)/tests/start.o $(B)/tests/tk93.o tests/apps/app.lnk tests/apps/tk93.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk93.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk93.map file { $(B)/tests/start.o $(B)/tests/tk93.o }

# TK94.EXE: KERNEL's functions given a bad pointer (tests/apps/tk94.c; US27's
# fault hooks, us27s.asm; run with tests/us27run.sh, US27_PROBE=TK94)
$(B)/tests/tk94.o: tests/apps/tk94ref.h tests/apps/tklog.h
$(DOS)/TK94.EXE: $(B)/tests/start.o $(B)/tests/tk94.o $(B)/tests/us27s.o tests/apps/app.lnk \
                 tests/apps/tk94.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk94.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk94.map file { $(B)/tests/start.o $(B)/tests/tk94.o $(B)/tests/us27s.o }
dos: $(DOS)/TK94.EXE

# TK64.EXE: KERNEL's FileCdr (tests/apps/tk64.c); TK64A.EXE, the task it
# starts. Its callback runs on other tasks' stacks: SS != DS (-zu).
$(B)/tests/tk64.o: tests/apps/tk64.c tests/apps/tk64ref.h tests/apps/tklog.h tests/apps/tk64.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
$(B)/tests/tk64a.o: tests/apps/tk64.h
$(DOS)/TK64.EXE: $(B)/tests/start.o $(B)/tests/tk64.o $(B)/tests/tk64s.o tests/apps/app.lnk tests/apps/tk64.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk64.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk64.map \
	    file { $(B)/tests/start.o $(B)/tests/tk64.o $(B)/tests/tk64s.o }
# TK64M, TK64O, TK64P: the same program, one case each (its file name)
$(DOS)/TK64M.EXE $(DOS)/TK64O.EXE $(DOS)/TK64P.EXE: $(DOS)/TK64.EXE
	cp $< $@
$(DOS)/TK64A.EXE: $(B)/tests/start.o $(B)/tests/tk64a.o tests/apps/app.lnk tests/apps/tk64.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk64.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk64a.map file { $(B)/tests/start.o $(B)/tests/tk64a.o }
# TK66.EXE: the KERNEL audit, third round (tests/apps/tk66.c), with its
# resource (tk66.rc); TK66L, S, R, F, I, N and E: the same program, one
# case each (its file name)
$(B)/tests/tk66.o: tests/apps/tk66ref.h tests/apps/tk66ref286.h tests/apps/tklog.h
$(B)/tests/tk66.res: tests/apps/tk66.rc
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=$@ $<
$(DOS)/TK66.EXE: $(B)/tests/start.o $(B)/tests/tk66.o $(B)/tests/tk17s.o $(B)/tests/tk66.res tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk66.map option resource=$(B)/tests/tk66.res \
	    file { $(B)/tests/start.o $(B)/tests/tk66.o $(B)/tests/tk17s.o }
$(DOS)/TK66L.EXE $(DOS)/TK66S.EXE $(DOS)/TK66R.EXE $(DOS)/TK66F.EXE $(DOS)/TK66I.EXE $(DOS)/TK66N.EXE $(DOS)/TK66E.EXE: $(DOS)/TK66.EXE
	cp $< $@
# TKEA-TKEE.DLL: 8000, 10000, 10800, 11000 and 11500 entries (TK66E)
TKE_N := A:8000 B:10000 C:10800 D:11000 E:11500
$(foreach e,$(TKE_N),$(eval $$(DOS)/TKE$(word 1,$(subst :, ,$(e))).DLL: tools/mkne.py ; @mkdir -p $$(@D) && python3 tools/mkne.py $$@ --module TKE$(word 1,$(subst :, ,$(e))) --entries $(word 2,$(subst :, ,$(e)))))
# TKBADNM.DLL: a named resource type whose name lies past the module
# table (medium 16)
$(DOS)/TKBADNM.DLL: tools/mkne.py
	@mkdir -p $(@D) $(B)/tests
	printf 'x' > $(B)/tests/tkbadnm.bin
	python3 tools/mkne.py $@ --module TKBADNM --type-name-off 0xFFF0 NAMEDT:1:$(B)/tests/tkbadnm.bin

# TK65.EXE: GetProcAddress and imports by name (tests/apps/tk65.c);
# TK65D.DLL, exports in every case; TK65I1-9.DLL, each importing one of
# them by the name at the same place in TK65IMP (and in tk65.c's imp[])
TK65IMP := MixedRes MIXEDRES upperres MixedNr mixednr uppernr UPPERRES lowerres \#4
$(B)/tests/tk65.o: tests/apps/tk65ref.h tests/apps/tklog.h
$(DOS)/TK65.EXE: $(B)/tests/start.o $(B)/tests/tk65.o tests/apps/app.lnk tests/apps/tk65.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk65.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk65.map file { $(B)/tests/start.o $(B)/tests/tk65.o }
$(DOS)/TK65D.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/tk65d.o tests/apps/dll.lnk tests/apps/tk65d.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk65d.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk65d.map file { $(B)/tests/dllstart.o $(B)/tests/dll/tk65d.o }
$(TK65I:%=$(DOS)/%): $(DOS)/TK65I%.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/tk65i.o tests/apps/dll.lnk tests/apps/tk65i.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk65i.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option modname=TK65I$* \
	    import TKIMP TK65D.\'$(word $*,$(TK65IMP))\' \
	    option map=$(B)/tests/tk65i$*.map file { $(B)/tests/dllstart.o $(B)/tests/dll/tk65i.o }
# TK76.EXE: KERNEL's own exports by name (tests/apps/tk76.c); tk76.lnk
# imports KERNEL's SETERRORMODE by name
$(B)/tests/tk76.o: tests/apps/tk76ref.h tests/apps/tklog.h
$(DOS)/TK76.EXE: $(B)/tests/start.o $(B)/tests/tk76.o tests/apps/app.lnk tests/apps/tk76.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk76.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk76.map file { $(B)/tests/start.o $(B)/tests/tk76.o }
# TK58.EXE: the KRNL386 global heap probe (KERNEL imports by ordinal: tk58k.lnk)
$(B)/tests/tk58.o: tests/apps/tk58ref.h tests/apps/tklog.h
$(DOS)/TK58.EXE: $(B)/tests/start.o $(B)/tests/tk58.o tests/apps/app.lnk tests/apps/tk58k.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk58k.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk58.map file { $(B)/tests/start.o $(B)/tests/tk58.o }

# TK12.EXE: the resource probe, with the resources of tk12.rc
$(B)/tests/tk12.o: tests/apps/tk12ref.h tests/apps/tk12ref286.h tests/apps/tklog.h
$(B)/tests/tk12.res: tests/apps/tk12.rc
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=$@ $<
$(DOS)/TK12.EXE: $(B)/tests/start.o $(B)/tests/tk12.o $(B)/tests/tk12.res \
                tests/apps/app.lnk tests/apps/tk12.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk12.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk12.map option resource=$(B)/tests/tk12.res \
	    file { $(B)/tests/start.o $(B)/tests/tk12.o }

# TK6.EXE: the floating-point probe; tk6.c is built with emulator fixups
# (-fpi), so its floating-point code carries NE OS fixups
$(B)/tests/tk6.o: tests/apps/tk6.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fpi -fo=$@ $<
$(B)/tests/tk7.o: tests/apps/tk7.c tests/apps/tk7ref.h tests/apps/tklog.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fpi -fo=$@ $<
$(DOS)/TK7.EXE: $(B)/tests/start.o $(B)/tests/tk7.o $(B)/tests/tk6fp.o $(B)/tests/fixrqq.o \
                tests/apps/app.lnk tests/apps/tk7.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk7.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk7.map \
	    file { $(B)/tests/start.o $(B)/tests/tk7.o $(B)/tests/tk6fp.o $(B)/tests/fixrqq.o }
$(B)/tests/tk8.o: tests/apps/tk8.c tests/apps/tk8ref.h tests/apps/tklog.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fpi -fo=$@ $<
$(DOS)/TK8.EXE: $(B)/tests/start.o $(B)/tests/tk8.o $(B)/tests/tk6fp.o $(B)/tests/fixrqq.o \
                tests/apps/app.lnk tests/apps/tk8.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk8.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk8.map \
	    file { $(B)/tests/start.o $(B)/tests/tk8.o $(B)/tests/tk6fp.o $(B)/tests/fixrqq.o }
$(B)/tests/tk9.o: tests/apps/tk9.c tests/apps/tk9ref.h tests/apps/tklog.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fpi -fo=$@ $<
$(DOS)/TK9.EXE: $(B)/tests/start.o $(B)/tests/tk9.o $(B)/tests/tk6fp.o $(B)/tests/fixrqq.o \
                tests/apps/app.lnk tests/apps/tk9.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk9.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk9.map \
	    file { $(B)/tests/start.o $(B)/tests/tk9.o $(B)/tests/tk6fp.o $(B)/tests/fixrqq.o }
# TK10.EXE: OS fixups as a chain and without the additive flag, made by
# rewriting the linked file (tools/nechain.py)
$(DOS)/TK10.EXE: $(B)/tests/start.o $(B)/tests/tk10.o $(B)/tests/tk10fp.o $(B)/tests/fixrqq.o \
                 tests/apps/app.lnk tests/apps/tk10.lnk tools/nechain.py
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk10.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk10.map \
	    file { $(B)/tests/start.o $(B)/tests/tk10.o $(B)/tests/tk10fp.o $(B)/tests/fixrqq.o }
	python3 tools/nechain.py $@
$(B)/tests/tk10.o: tests/apps/tk10ref.h tests/apps/tklog.h
# TK8T1-5: one transcendental instruction each (tests/apps/tk8.c, TK8_T)
$(B)/tests/tk8t%.o: tests/apps/tk8.c tests/apps/tk8tref.h tests/apps/tklog.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fpi -dTK8_T=$* -fo=$@ $<
$(DOS)/TK8T%.EXE: $(B)/tests/start.o $(B)/tests/tk8t%.o $(B)/tests/tk6fp.o $(B)/tests/fixrqq.o \
                  tests/apps/app.lnk tests/apps/tk8.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk8.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk8t$*.map \
	    file { $(B)/tests/start.o $(B)/tests/tk8t$*.o $(B)/tests/tk6fp.o $(B)/tests/fixrqq.o }
# TK67P1-13: the WIN87EM audit probe, in parts (tests/apps/tk67.c, TK67_P);
# TK67H.EXE, the task TK67P4, 10 and 11 start
$(B)/tests/tk67p%.o: tests/apps/tk67.c tests/apps/tk67.h tests/apps/tk67ref.h tests/apps/tklog.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fpi -dTK67_P=$* -fo=$@ $<
$(DOS)/TK67P%.EXE: $(B)/tests/start.o $(B)/tests/tk67p%.o $(B)/tests/tk6fp.o $(B)/tests/tk67s.o \
                   $(B)/tests/fixrqq.o tests/apps/app.lnk tests/apps/tk67.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk67.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk67p$*.map \
	    file { $(B)/tests/start.o $(B)/tests/tk67p$*.o $(B)/tests/tk6fp.o $(B)/tests/tk67s.o $(B)/tests/fixrqq.o }
$(B)/tests/tk67h.o: tests/apps/tk67h.c tests/apps/tk67.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fpi -fo=$@ $<
$(DOS)/TK67H.EXE: $(B)/tests/start.o $(B)/tests/tk67h.o $(B)/tests/tk6fp.o $(B)/tests/fixrqq.o \
                  tests/apps/app.lnk tests/apps/tk67h.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk67h.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk67h.map \
	    file { $(B)/tests/start.o $(B)/tests/tk67h.o $(B)/tests/tk6fp.o $(B)/tests/fixrqq.o }
$(B)/tests/tk6n.o: tests/apps/tk6n.c tests/apps/tk6nref.h tests/apps/tklog.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fpi -fo=$@ $<
$(DOS)/TK6N.EXE: $(B)/tests/start.o $(B)/tests/tk6n.o $(B)/tests/fixrqq.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk6n.map \
	    file { $(B)/tests/start.o $(B)/tests/tk6n.o $(B)/tests/fixrqq.o }
$(DOS)/TK6.EXE: $(B)/tests/start.o $(B)/tests/tk6.o $(B)/tests/tk6fp.o $(B)/tests/fixrqq.o \
                tests/apps/app.lnk tests/apps/tk6.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk6.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk6.map \
	    file { $(B)/tests/start.o $(B)/tests/tk6.o $(B)/tests/tk6fp.o $(B)/tests/fixrqq.o }

# TK5.EXE: the DLL loading probe, with its DLLs (tests/apps/tk5.c)
$(B)/tests/%.o: tests/apps/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(DOS)/TK5.EXE: $(B)/tests/start.o $(B)/tests/tk5.o $(B)/tests/prolog.o \
                tests/apps/app.lnk tests/apps/tk5.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tk5.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tk5.map \
	    file { $(B)/tests/start.o $(B)/tests/tk5.o $(B)/tests/prolog.o }
# DLL code runs on its callers' stacks: SS != DS
$(B)/tests/dll/%.o: tests/apps/%.c tests/apps/tkdll.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
$(B)/tests/dll/tkbad.o: tests/apps/tkid.c tests/apps/tkdll.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -dTK_BAD -fo=$@ $<
$(B)/tests/dll/tknodep.o: tests/apps/tkid.c tests/apps/tkdll.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -dTK_NODEP -fo=$@ $<
$(DOS)/TKDLL.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/tkdll.o $(B)/tests/prolog.o \
                  tests/apps/dll.lnk tests/apps/tkdll.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tkdll.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tkdll.map \
	    file { $(B)/tests/dllstart.o $(B)/tests/dll/tkdll.o $(B)/tests/prolog.o }
$(DOS)/TKDLB.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/tkdlb.o \
                  tests/apps/dll.lnk tests/apps/tkdlb.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tkdlb.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tkdlb.map file { $(B)/tests/dllstart.o $(B)/tests/dll/tkdlb.o }
$(DOS)/TKID.TPL: $(B)/tests/dllstart.o $(B)/tests/dll/tkid.o \
                 tests/apps/dll.lnk tests/apps/tkid.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tkid.lnk option modname=TKID name $@ \
	    libpath $(WATCOM)/lib286/win option map=$(B)/tests/tkid.map \
	    file { $(B)/tests/dllstart.o $(B)/tests/dll/tkid.o }
$(DOS)/TKBAD.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/tkbad.o \
                  tests/apps/dll.lnk tests/apps/tkid.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tkid.lnk option modname=TKBAD name $@ \
	    libpath $(WATCOM)/lib286/win option map=$(B)/tests/tkbad.map \
	    file { $(B)/tests/dllstart.o $(B)/tests/dll/tkbad.o }
$(DOS)/TKNODEP.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/tknodep.o \
                    tests/apps/dll.lnk tests/apps/tkid.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tkid.lnk option modname=TKNODEP import NOFUNC TKNONE \
	    name $@ libpath $(WATCOM)/lib286/win option map=$(B)/tests/tknodep.map \
	    file { $(B)/tests/dllstart.o $(B)/tests/dll/tknodep.o }
$(DOS)/TKUSEX.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/tknodep.o \
                   tests/apps/dll.lnk tests/apps/tkid.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tkid.lnk option modname=TKUSEX import NOFUNC TKEXEM \
	    name $@ libpath $(WATCOM)/lib286/win option map=$(B)/tests/tkusex.map \
	    file { $(B)/tests/dllstart.o $(B)/tests/dll/tknodep.o }
$(DOS)/TKEXEM.EXE: $(B)/tests/dllstart.o $(B)/tests/dll/tkid.o \
                   tests/apps/dll.lnk tests/apps/tkid.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/tkid.lnk option modname=TKEXEM name $@ \
	    libpath $(WATCOM)/lib286/win option map=$(B)/tests/tkexem.map \
	    file { $(B)/tests/dllstart.o $(B)/tests/dll/tkid.o }
$(DOS)/TKNOD.DLL: $(B)/tests/tknod.o
	@mkdir -p $(@D)
	$(WLINK) format windows dll option quiet option modname=TKNOD \
	    option start=nodentry export NOD_GET.1 name $@ \
	    option map=$(B)/tests/tknod.map file { $(B)/tests/tknod.o }

# TEXP3/TEXP2: export-table probes for Windows 3.x and 2.x
$(B)/tests/texp2.o: tests/apps/texp.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -dTEXP_WIN2 -fo=$@ $<
$(DOS)/TEXP3.EXE: $(B)/tests/start.o $(B)/tests/texp.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/texp3.map file { $(B)/tests/start.o $(B)/tests/texp.o }
$(DOS)/TEXP2.EXE: $(B)/tests/start.o $(B)/tests/texp2.o tests/apps/app.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/texp2.map file { $(B)/tests/start.o $(B)/tests/texp2.o }
	python3 tools/nemark.py $@ 2.0

# TICONS.EXE: shows the icons a file offers (ExtractIcon)
$(DOS)/TICONS.EXE: $(B)/tests/start.o $(B)/tests/ticons.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/ticons.map file { $(B)/tests/start.o $(B)/tests/ticons.o } \
	    library shell.lib

# THELP.EXE: a stand-in WINHELP.EXE that logs WinHelp requests
$(DOS)/THELP.EXE: $(B)/tests/start.o $(B)/tests/thelp.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/thelp.map file { $(B)/tests/start.o $(B)/tests/thelp.o }

# PMPERF.EXE: times Program Manager's group repaints (tests/apps/pmperf.c)
$(DOS)/PMPERF.EXE: $(B)/tests/start.o $(B)/tests/pmperf.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/pmperf.map file { $(B)/tests/start.o $(B)/tests/pmperf.o }

# CAPERF.EXE: times Calculator's repaints and large exponents (tests/apps/caperf.c)
$(DOS)/CAPERF.EXE: $(B)/tests/start.o $(B)/tests/caperf.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/caperf.map file { $(B)/tests/start.o $(B)/tests/caperf.o }

# TDDE.EXE: Program Manager DDE probe
$(DOS)/TDDE.EXE: $(B)/tests/start.o $(B)/tests/tdde.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tdde.map file { $(B)/tests/start.o $(B)/tests/tdde.o }

# SMBSHARE.EXE: shares for the file server's tests (tests/apps/smbshare.c,
# tests/smb/smbrun.sh)
$(DOS)/SMBSHARE.EXE: $(B)/tests/start.o $(B)/tests/smbshare.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/smbshare.map file { $(B)/tests/start.o $(B)/tests/smbshare.o }

# CSP.EXE: a DDE client by a script, for the ClipBook Server
# (tests/apps/csp.c, tests/clipsrv.sh)
$(DOS)/CSP.EXE: $(B)/shell/start.o $(B)/tests/csp.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ option stack=8k option heapsize=2k libpath $(WATCOM)/lib286/win \
	    libpath $(WATCOM)/lib286 option map=$(B)/tests/csp.map file { $(B)/shell/start.o $(B)/tests/csp.o }
# WS1.EXE: Windows Sockets' name tables by a script (tests/apps/ws1.c, tests/wsdb.sh)
$(B)/tests/ws1.o: tests/apps/ws1.c
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(DOS)/WS1.EXE: $(B)/shell/start.o $(B)/tests/ws1.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/ws1.map file { $(B)/shell/start.o $(B)/tests/ws1.o }
# DSPEED.EXE: how long display drivers take (tests/apps/dspeed.c, tests/dspeed.sh)
$(B)/tests/dspeed.o: tests/apps/dspeed.c
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(DOS)/DSPEED.EXE: $(B)/shell/start.o $(B)/tests/dspeed.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/dspeed.map file { $(B)/shell/start.o $(B)/tests/dspeed.o }
# SMBCLI.EXE: a client's calls by a script, for the redirector's tests
# (tests/apps/smbcli.c, tests/smb/clirun.sh)
$(B)/tests/smbcli.o: tests/apps/smbcli.c
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(DOS)/SMBCLI.EXE: $(B)/shell/start.o $(B)/tests/smbcli.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/smbcli.map file { $(B)/shell/start.o $(B)/tests/smbcli.o }

# CCP.EXE: the 16-bit COMMCTRL.DLL's toolbar and status bar, driven by a
# SNAP script (tests/apps/ccp.c; ARCHITECTURE.md, COMMCTRL)
$(B)/tests/ccp.o: tests/apps/ccp.c
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
dos: $(DOS)/CCP.EXE
$(DOS)/CCP.EXE: $(B)/shell/start.o $(B)/tests/ccp.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/ccp.map file { $(B)/shell/start.o $(B)/tests/ccp.o }

# CCQ.EXE: the 16-bit COMMCTRL.DLL's other controls, driven by a
# SNAP script (tests/apps/ccq.c; ARCHITECTURE.md, COMMCTRL)
$(B)/tests/ccq.o: tests/apps/ccq.c
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
dos: $(DOS)/CCQ.EXE
$(DOS)/CCQ.EXE: $(B)/shell/start.o $(B)/tests/ccq.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/ccq.map file { $(B)/shell/start.o $(B)/tests/ccq.o }

# LANCLI.EXE: a WfW client at work on a server's shares (tests/apps/lancli.c,
# tests/smb/lan.py)
$(DOS)/LANCLI.EXE: $(B)/tests/start.o $(B)/tests/lancli.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/lancli.map file { $(B)/tests/start.o $(B)/tests/lancli.o }

# PRT.EXE: prints two pages through a printer driver (tests/apps/prt.c)
dos: $(DOS)/PRT.EXE
$(B)/tests/prt.o: tests/apps/prt.c
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(DOS)/PRT.EXE: $(B)/shell/start.o $(B)/tests/prt.o $(B)/gdi/i4.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/prt.map file { $(B)/shell/start.o $(B)/tests/prt.o $(B)/gdi/i4.o }
# CPCALL.EXE: calls MAIN.CPL as Print Manager does (tests/apps/cpcall.c)
dos: $(DOS)/CPCALL.EXE
$(B)/tests/cpcall.o: tests/apps/cpcall.c
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(DOS)/CPCALL.EXE: $(B)/shell/start.o $(B)/tests/cpcall.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/cpcall.map file { $(B)/shell/start.o $(B)/tests/cpcall.o }
# PRJ.EXE: print jobs through the spooler's functions; PMX.EXE: stands in
# for PRINTMAN.EXE and records what GDI tells it (tests/printmancmp.sh)
$(B)/tests/prj.o $(B)/tests/pmx.o: $(B)/tests/%.o: tests/apps/%.c
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
dos: $(DOS)/PRJ.EXE $(DOS)/PMX.EXE
$(DOS)/PRJ.EXE: $(B)/shell/start.o $(B)/tests/prj.o tests/apps/prj.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/prj.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/prj.map file { $(B)/shell/start.o $(B)/tests/prj.o }
	python3 tools/nemark.py $@ 3.10
$(DOS)/PMX.EXE: $(B)/shell/start.o $(B)/tests/pmx.o tests/apps/pmx.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/pmx.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/pmx.map file { $(B)/shell/start.o $(B)/tests/pmx.o }
	python3 tools/nemark.py $@ 3.10

# SNAP2.EXE: SNAP for Windows 2.x (marked 2.0)
$(B)/tests/snap2.o: tests/apps/snap.c tests/apps/snap.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -dSNAP_WIN2 -fo=$@ $<
$(B)/tests/snap2.res: tests/apps/snap.rc tests/apps/snap.h $(B)/tests/snap.ico
	$(WRC) -q -r -bt=windows -dSNAP_WIN2 -i=$(WATCOM)/h/win -i=tests/apps -i=$(B)/tests \
	    -fo=$@ $<
$(DOS)/SNAP2.EXE: $(B)/tests/start.o $(B)/tests/snap2.o $(B)/tests/snap2.res tests/apps/app.lnk \
                  tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/snap2.map option resource=$(B)/tests/snap2.res \
	    file { $(B)/tests/start.o $(B)/tests/snap2.o }
	python3 tools/nemark.py $@ 2.0

# TW2.EXE: the Windows 2.x probe, marked as a Windows 2.0 program
$(B)/tests/tw2.o: tests/apps/tw2api.h
$(DOS)/TW2.EXE: $(B)/tests/start.o $(B)/tests/tw2.o tests/apps/app.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tw2.map file { $(B)/tests/start.o $(B)/tests/tw2.o }
	python3 tools/nemark.py $@ 2.0

# FMX.DLL (module FMX0): the File Manager extension probe (tests/apps/fmx.c,
# tests/wfext.sh); copies FMX1.DLL ... are renamed by tools/nerename.py
dos: $(DOS)/FMX.DLL
$(DOS)/FMX.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/fmx.o tests/apps/dll.lnk tests/apps/fmx.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/fmx.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/fmx.map file { $(B)/tests/dllstart.o $(B)/tests/dll/fmx.o }
# FNET.DRV: a network driver that only logs what it is asked, for File
# Manager's network commands (tests/apps/fnet.c, tests/wfobs.sh "; fnet:")
dos: $(DOS)/FNET.DRV
$(DOS)/FNET.DRV: $(B)/tests/dllstart.o $(B)/tests/dll/fnet.o tests/apps/dll.lnk tests/apps/fnet.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/fnet.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/fnet.map file { $(B)/tests/dllstart.o $(B)/tests/dll/fnet.o }
# XHELL.DLL: logs a program's SHELL registration calls (tests/apps/xhell.c,
# probe RE15; the program's SHELL imports renamed by tools/nerename.py)
dos: $(DOS)/XHELL.DLL
$(DOS)/XHELL.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/xhell.o tests/apps/dll.lnk tests/apps/xhell.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/xhell.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/xhell.map file { $(B)/tests/dllstart.o $(B)/tests/dll/xhell.o }
# WS2.EXE: Windows Sockets by a script (tests/apps/ws2.c, tests/tcp/wsrun.sh)
$(B)/tests/ws2.o: tests/apps/ws2.c
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(DOS)/WS2.EXE: $(B)/shell/start.o $(B)/tests/ws2.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/ws2.map file { $(B)/shell/start.o $(B)/tests/ws2.o }
# ERRS.EXE: a DOS program's stdout, exit code and stderr told apart (tests/apps/errs.c)
$(DOS)/ERRS.EXE: tests/apps/errs.c
	@mkdir -p $(@D) $(B)/tests
	$(WCC) -q -zq -bt=dos -ms -s -os -wx -i=$(WATCOM)/h -fo=$(B)/tests/errs.o $<
	$(WLINK) option quiet format dos name $@ option map=$(B)/tests/errs.map option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file { $(B)/tests/errs.o }
# IWLIB.DLL: logs what SCRNSAVE.SCR asks of IdleWild's library
# (tests/apps/iwlib.c, iwstub.asm; tests/ssscenarios.sh)
$(B)/tests/dll/iwstub.o: tests/apps/iwstub.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
# (IWFISH.IW, IWBEES.IW: the same as IdleWild modules, by their descriptions)
dos: $(DOS)/IWLIB.DLL $(DOS)/IWFISH.IW $(DOS)/IWBEES.IW
$(B)/tests/iwfish.lnk $(B)/tests/iwbees.lnk: tests/apps/iwlib.lnk Makefile
	@mkdir -p $(@D)
	(cat $<; echo "option description '$(if $(findstring fish,$@),SCRNSAVE : Aquarium,IDLEWILD : Bees)'") > $@
$(DOS)/IWFISH.IW $(DOS)/IWBEES.IW: $(DOS)/IW%.IW: $(DOS)/IWLIB.DLL $(B)/tests/iwfish.lnk $(B)/tests/iwbees.lnk
	$(WLINK) @$(B)/tests/$(if $(findstring FISH,$@),iwfish,iwbees).lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/$(@F).map file { $(B)/tests/dllstart.o $(B)/tests/dll/iwlib.o $(B)/tests/dll/iwstub.o }
$(DOS)/IWLIB.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/iwlib.o $(B)/tests/dll/iwstub.o tests/apps/dll.lnk tests/apps/iwlib.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/iwlib.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/iwlib.map file { $(B)/tests/dllstart.o $(B)/tests/dll/iwlib.o $(B)/tests/dll/iwstub.o }
# SNAP.EXE: its icon (tools/snapicon.py) and the interactive window
$(B)/tests/snap.ico: tools/snapicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 -B tools/snapicon.py $@
$(B)/tests/snap.o: tests/apps/snap.h
$(B)/tests/snap.res: tests/apps/snap.rc tests/apps/snap.h $(B)/tests/snap.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=tests/apps -i=$(B)/tests -fo=$@ $<
$(DOS)/SNAP.EXE: $(B)/tests/start.o $(B)/tests/snap.o $(B)/tests/snap.res tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/snap.map option resource=$(B)/tests/snap.res \
	    file { $(B)/tests/start.o $(B)/tests/snap.o }

# CA1.EXE: drives Calculator and records its display (tests/calcscenarios.sh)
$(DOS)/CA1.EXE: $(B)/tests/start.o $(B)/tests/ca1.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/ca1.map file { $(B)/tests/start.o $(B)/tests/ca1.o }

# ---- DOS test tools ----
$(DOS)/KEYFEED.COM: tools/dos/keyfeed.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<

# WINENV.COM: test tool, runs KERNEL with windir= set as WIN.COM would
$(DOS)/WINENV.COM: tests/dos/winenv.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<

# DOSX.EXE: w16's Standard-mode DOS extender (dosx/, ARCHITECTURE.md 9.6)
$(DOS)/DOSX.EXE: dosx/dosx.asm $(wildcard dosx/*.inc)
	@mkdir -p $(@D)
	$(NASM) -f bin -I . -o $@ $<

# DOSXT.EXE: the same with the trace buffer (dosx/trace.inc)
$(DOS)/DOSXT.EXE: dosx/dosx.asm $(wildcard dosx/*.inc)
	@mkdir -p $(@D)
	$(NASM) -f bin -dTRACE -I . -o $@ $<

# DOSXND.EXE: without the drop of a PS/2 packet before the client takes
# INT 74h (a test build: tests/mousestress.sh -D nd)
$(DOS)/DOSXND.EXE: dosx/dosx.asm $(wildcard dosx/*.inc)
	@mkdir -p $(@D)
	$(NASM) -f bin -dNOPS2DROP -I . -o $@ $<
dos: $(DOS)/DOSXND.EXE

# DX6.EXE: a Windows program dumping the GDT/IDT (run as the shell)
$(DOS)/DX6.EXE: $(B)/tests/start.o $(B)/tests/dx6.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/dx6.map file { $(B)/tests/start.o $(B)/tests/dx6.o }

# DX10.EXE: INT 21h AH=00h from a Windows program (the DOSX audit, run as
# the shell: boot-test case dosxaudit)
$(B)/tests/dx10.o: tests/apps/dx10ref.h tests/apps/tklog.h
$(DOS)/DX10.EXE: $(B)/tests/start.o $(B)/tests/dx10.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/dx10.map file { $(B)/tests/start.o $(B)/tests/dx10.o }

# DX7.EXE + DXD.COM: a DOS program started from Standard mode (tests/dosapp.sh)
$(DOS)/DX7.EXE: $(B)/tests/start.o $(B)/tests/dx7.o tests/apps/app.lnk tests/apps/dx7.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/dx7.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/dx7.map file { $(B)/tests/start.o $(B)/tests/dx7.o }
$(DOS)/DXD.COM: tests/dos/dxd.asm tests/dos/dxlib.inc
	@mkdir -p $(@D)
	$(NASM) -f bin -I tests/dos/ -o $@ $<

# DXn.COM: DOS extender probes, run in the KERNEL slot (tests/dosxtest.sh)
# (DXPROBES is set at the top, before the dos target expands it)
$(DOS)/DX%.COM: tests/dos/dx%.asm tests/dos/dxlib.inc
	@mkdir -p $(@D)
	$(NASM) -f bin -I tests/dos/ -o $@ $<

# NBSTUB.COM: plays a NetBIOS and a VDS provider for DX12 (tests/dos/dx12.asm)
$(DOS)/NBSTUB.COM: tests/dos/nbstub.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<

# XM1.COM: what the XMS driver reports (08h, 88h, 89h; boot-test bigmem notes)
$(DOS)/XM1.COM: tests/dos/xm1.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<

# TK18.COM: the DOSX -> KRNL286 contract probe (runs as SYSTEM\KRNL286.EXE)
$(DOS)/TK18.COM: tests/dos/tk18.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<

# ---- WIN.COM (win/win.asm; ARCHITECTURE.md 9.5) ----
# WIN.CNF is the program alone; WIN.COM is WIN.CNF with w16's start-up logo
# (a BI_RLE4 bitmap, assets/boot) appended, as Windows 3.1 Setup builds its
# WIN.COM from WIN.CNF and a logo (copy /b).
$(DOS)/WIN.CNF: win/win.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/WIN.COM: $(DOS)/WIN.CNF assets/boot/W16LOGOR.BMP
	cat $^ > $@
dos: $(DOS)/WIN.COM

# WC1-WC8.COM: the WIN.COM probes (tests/wincom.sh; ARCHITECTURE.md 9.5);
# WC3E.COM: WC3 writing its record after every call; WCB.COM: the BIOS
# data area to C:\BDA.LOG (boot test winprompt);
# WC9.EXE: ExitWindowsExec as the shell; WCE.COM: a program run with an
# empty environment, WCV.COM: the logo's time and screen (tests/wclogo.sh)
WCPROBES := $(DOS)/WC1.COM $(DOS)/WC2.COM $(DOS)/WC3.COM $(DOS)/WC3B.COM \
            $(DOS)/WC4.COM $(DOS)/WC5.COM $(DOS)/WC6.COM $(DOS)/WC7.COM \
            $(DOS)/WC8.COM $(DOS)/WC9.EXE $(DOS)/WCB.COM $(DOS)/WC3E.COM \
            $(DOS)/WCE.COM $(DOS)/WCV.COM
wcprobes: $(WCPROBES)
dos: $(WCPROBES)
$(DOS)/WC%.COM: tests/dos/wc%.asm tests/dos/wclib.inc
	@mkdir -p $(@D)
	$(NASM) -f bin -Itests/dos/ -o $@ $<
$(DOS)/WCB.COM: tests/dos/wcb.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/WCE.COM: tests/dos/wce.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/WCV.COM: tests/dos/wcv.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/WC3E.COM: tests/dos/wc3.asm tests/dos/wclib.inc
	@mkdir -p $(@D)
	$(NASM) -f bin -Itests/dos/ -DEACH -o $@ $<
$(DOS)/WC3B.COM: tests/dos/wc3.asm tests/dos/wclib.inc
	@mkdir -p $(@D)
	$(NASM) -f bin -Itests/dos/ -DDXAXOFF=0x160 -o $@ $<
$(B)/tests/wc9.o: tests/apps/wc9ref.h tests/apps/tklog.h
$(DOS)/WC9.EXE: $(B)/tests/start.o $(B)/tests/wc9.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/wc9.map file { $(B)/tests/start.o $(B)/tests/wc9.o }

# FN1.EXE: the font metrics probe; FN3.EXE: its companion for the rest of
# the VGA set and the DOS-box fonts; FN2.EXE: a window showing every
# character of each font (tests/fonts.sh; ARCHITECTURE.md 6.9); FN4.EXE:
# the TrueType probe (tests/ttfonts.sh; ARCHITECTURE.md 6.9.3)
FNPROBES := $(DOS)/FN1.EXE $(DOS)/FN2.EXE $(DOS)/FN3.EXE $(DOS)/FN4.EXE $(DOS)/FN12.EXE
fnprobes: $(FNPROBES)
dos: $(FNPROBES)
$(DOS)/FN%.EXE: $(B)/tests/start.o $(B)/tests/fn%.o tests/apps/app.lnk tests/apps/fn.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/fn.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/fn$*.map file { $(B)/tests/start.o $(B)/tests/fn$*.o }

# ---- win386: w16's WIN386.EXE (386 Enhanced mode; ARCHITECTURE.md 12) ----
# The real-mode loader (16-bit C and nasm, an MZ program) followed by a W3
# table of LE modules: for now the VMM ("WIN386", 32-bit C and nasm, linked
# by wlink as a VxD). tools/mkw3.py puts them together.
W386     := $(B)/win386
W386INC  := win386/include
# make W16_DEBUG=1: a debug VMM, which reports a kernel debugger installed
# (Test_Debug_Installed) and sends Out_Debug_String/Out_Debug_Chr to its
# trace (vxd.c). Switching it rebuilds nothing by itself: make clean (or
# remove build/win386/*.o) first.
W16_DEBUG ?= 0
W386DBG  := $(if $(filter 1,$(W16_DEBUG)),-dW16_DEBUG)
W386LDR  := $(W386)/ldr.o $(W386)/swap.o $(W386)/wdprobe.o $(W386)/ldrasm.o
W386VMM  := $(W386)/vmmasm.o $(W386)/ddb.o $(W386)/vmm.o $(W386)/fpu.o $(W386)/dpmi.o $(W386)/dosx.o $(W386)/vxdapi.o $(W386)/vxd.o $(W386)/io.o \
            $(W386)/vm.o $(W386)/shell.o $(W386)/vdd.o $(W386)/v86mmgr.o $(W386)/pager.o $(W386)/memsvc.o
W386HDRS := $(W386INC)/w386.h $(W386INC)/w386.inc win386/vmm/vmm.h $(W386INC)/w16vxd.h
.PHONY: win386
win386: $(W386)/WIN386.EXE
$(W386)/ldr.o: win386/ldr/ldr.c $(W386HDRS)
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -3 -s -os -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(W386)/swap.o: win386/ldr/swap.c $(W386HDRS)
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -3 -s -os -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(W386)/wdprobe.o: win386/ldr/wdprobe.c $(W386HDRS)
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -3 -s -os -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(W386)/ldrasm.o: win386/ldr/ldrasm.asm $(W386HDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(W386)/%.o: win386/vmm/%.c $(W386HDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox $(W386DBG) -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(W386)/%.o: win386/vmm/%.asm $(W386HDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(W386)/WIN386L.EXE: $(W386LDR)
	$(WLINK) option quiet format dos name $@ option map=$(W386)/ldr.map option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file { $(W386LDR) }
$(W386)/VMM.386: $(W386VMM) win386/vmm/vmm.lnk
	$(WLINK) @win386/vmm/vmm.lnk name $@ option map=$(W386)/vmm.map file { $(W386VMM) }
# w16's own VxD modules (win386/vxd: C and nasm, ARCHITECTURE.md 12.8),
# each an LE VxD and a module of WIN386.EXE's W3 table under Windows 3.1's
# module name
W386VXDHDRS := $(W386INC)/w16vxd.h $(W386INC)/vxdrt.inc
$(W386)/vxd/%.o: win386/vxd/%.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(W386)/vxd/%.o: win386/vxd/%.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
W386VPICD := $(W386)/vxd/vpicdddb.o $(W386)/vxd/vpicd.o $(W386)/vxd/vxdrt.o
$(W386)/VPICD.386: $(W386VPICD) win386/vxd/vpicd.lnk
	$(WLINK) @win386/vxd/vpicd.lnk name $@ option map=$(W386)/vpicd.map file { $(W386VPICD) }
W386VMD := $(W386)/vxd/vmdddb.o $(W386)/vxd/vmd.o $(W386)/vxd/vxdrt.o
$(W386)/VMD.386: $(W386VMD) win386/vxd/vmd.lnk
	$(WLINK) @win386/vxd/vmd.lnk name $@ option map=$(W386)/vmd.map file { $(W386VMD) }
W386VKD := $(W386)/vxd/vkdddb.o $(W386)/vxd/vkd.o $(W386)/vxd/vxdrt.o
$(W386)/VKD.386: $(W386VKD) win386/vxd/vkd.lnk
	$(WLINK) @win386/vxd/vkd.lnk name $@ option map=$(W386)/vkd.map file { $(W386VKD) }
W386REBOOT := $(W386)/vxd/rebootdd.o $(W386)/vxd/reboot.o $(W386)/vxd/vxdrt.o
$(W386)/REBOOT.386: $(W386REBOOT) win386/vxd/reboot.lnk
	$(WLINK) @win386/vxd/reboot.lnk name $@ option map=$(W386)/reboot.map file { $(W386REBOOT) }
W386VMPOLL := $(W386)/vxd/vmpollddb.o $(W386)/vxd/vmpoll.o $(W386)/vxd/vxdrt.o
$(W386)/VMPOLL.386: $(W386VMPOLL) win386/vxd/vmpoll.lnk
	$(WLINK) @win386/vxd/vmpoll.lnk name $@ option map=$(W386)/vmpoll.map file { $(W386VMPOLL) }
# W32S: w16's Win32s device, used for device=...W32S.386 (ARCHITECTURE.md 12.19)
W386W32S := $(W386)/vxd/w32sddb.o $(W386)/vxd/w32s.o $(W386)/vxd/vxdrt.o
$(W386)/W32S.386: $(W386W32S) win386/vxd/w32s.lnk
	$(WLINK) @win386/vxd/w32s.lnk name $@ option map=$(W386)/w32s.map file { $(W386W32S) }
# BLOCKDEV and INT13: w16's block device and INT 13h translation devices
# (ARCHITECTURE.md 12.25)
W386BLOCKDEV := $(W386)/vxd/blockdevddb.o $(W386)/vxd/blockdev.o $(W386)/vxd/vxdrt.o
$(W386)/BLOCKDEV.386: $(W386BLOCKDEV) win386/vxd/blockdev.lnk
	$(WLINK) @win386/vxd/blockdev.lnk name $@ option map=$(W386)/blockdev.map file { $(W386BLOCKDEV) }
W386INT13 := $(W386)/vxd/int13ddb.o $(W386)/vxd/int13.o $(W386)/vxd/vxdrt.o
$(W386)/INT13.386: $(W386INT13) win386/vxd/int13.lnk
	$(WLINK) @win386/vxd/int13.lnk name $@ option map=$(W386)/int13.map file { $(W386INT13) }
# WDCTRL: w16's 32-bit disk access for WD1003 / IDE controllers (its
# real-mode checks: win386/ldr/wdprobe.c)
W386WDCTRL := $(W386)/vxd/wdctrlddb.o $(W386)/vxd/wdctrl.o $(W386)/vxd/vxdrt.o
$(W386)/WDCTRL.386: $(W386WDCTRL) win386/vxd/wdctrl.lnk
	$(WLINK) @win386/vxd/wdctrl.lnk name $@ option map=$(W386)/wdctrl.map file { $(W386WDCTRL) }
# VNETBIOS: w16's virtual NetBIOS device (Windows for Workgroups' *vnetbios;
# ARCHITECTURE.md 12.8)
W386VNETBIOS := $(W386)/vxd/vnetbiosd.o $(W386)/vxd/vnetbios.o $(W386)/vxd/vxdrt.o
$(W386)/VNETBIOS.386: $(W386VNETBIOS) win386/vxd/vnetbios.lnk
	$(WLINK) @win386/vxd/vnetbios.lnk name $@ option map=$(W386)/vnetbios.map file { $(W386VNETBIOS) }
	python3 tools/leautodata.py $@
# VNETSUP.386: what WfW's network drivers share, w16's own (ARCHITECTURE.md 12.50)
W386VNETSUP := $(W386)/vxd/vnetsupd.o $(W386)/vxd/vnetsup.o $(W386)/vxd/vxdrt.o
$(W386)/VNETSUP.386: $(W386VNETSUP) win386/vxd/vnetsup.lnk
	$(WLINK) @win386/vxd/vnetsup.lnk name $@ option map=$(W386)/vnetsup.map file { $(W386VNETSUP) }
	python3 tools/leautodata.py $@
win386: $(W386)/VNETSUP.386
# VXDLDR.386: loads drivers while Windows runs, w16's own (ARCHITECTURE.md 12.53)
W386VXDLDR := $(W386)/vxd/vxdldrd.o $(W386)/vxd/vxdldr.o $(W386)/vxd/vxdrt.o
$(W386)/VXDLDR.386: $(W386VXDLDR) win386/vxd/vxdldr.lnk
	$(WLINK) @win386/vxd/vxdldr.lnk name $@ option map=$(W386)/vxdldr.map file { $(W386VXDLDR) }
	python3 tools/leautodata.py $@
win386: $(W386)/VXDLDR.386
# VCD: w16's virtual COM port device (ARCHITECTURE.md 12.34)
W386VCD := $(W386)/vxd/vcdddb.o $(W386)/vxd/vcd.o $(W386)/vxd/vxdrt.o
$(W386)/VCD.386: $(W386VCD) win386/vxd/vcd.lnk
	$(WLINK) @win386/vxd/vcd.lnk name $@ option map=$(W386)/vcd.map file { $(W386VCD) }
W386VSD := $(W386)/vxd/vsdddb.o $(W386)/vxd/vsd.o $(W386)/vxd/vxdrt.o
$(W386)/VSD.386: $(W386VSD) win386/vxd/vsd.lnk
	$(WLINK) @win386/vxd/vsd.lnk name $@ option map=$(W386)/vsd.map file { $(W386VSD) }
W386VDMAD := $(W386)/vxd/vdmadddb.o $(W386)/vxd/vdmad.o $(W386)/vxd/vxdrt.o
$(W386)/VDMAD.386: $(W386VDMAD) win386/vxd/vdmad.lnk
	$(WLINK) @win386/vxd/vdmad.lnk name $@ option map=$(W386)/vdmad.map file { $(W386VDMAD) }
# VSERVER.386: Windows for Workgroups' file server, w16's own
# (win386/vserver; ARCHITECTURE.md 12.28): an LE VxD whose DOS part (the LE
# file's stub) is the program its virtual machine runs
W386VSERVER := $(patsubst %,$(W386)/vserver/%.o,srvd main smb share rap spool audit browser nwlink) $(W386)/vxd/vxdrt.o
$(W386)/vserver/%.o: win386/vserver/%.c win386/vserver/srv.h $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -wx -i=$(WATCOM)/h -i=$(W386INC) -i=win386/vserver -fo=$@ $<
$(W386)/vserver/srvd.o: win386/vserver/srvd.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(W386)/vserver/stub.exe: win386/vserver/stub.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $(W386)/vserver/stub.o $<
	$(WLINK) format dos option quiet option nodefaultlibs name $@ file $(W386)/vserver/stub.o
$(W386)/VSERVER.386: $(W386VSERVER) $(W386)/vserver/stub.exe win386/vserver/vserver.lnk
	$(WLINK) @win386/vserver/vserver.lnk name $@ option map=$(W386)/vserver.map \
	    option stub=$(W386)/vserver/stub.exe file { $(W386VSERVER) }
	python3 tools/leautodata.py $@
win386: $(W386)/VSERVER.386
# VREDIR.386: Windows for Workgroups' redirector, w16's own
# (win386/vredir; ARCHITECTURE.md 12.29)
W386VREDIR := $(patsubst %,$(W386)/vredir/%.o,vrd main nb nw smb trans file cache lock net mail message list) $(W386)/vxd/vxdrt.o
$(W386)/vredir/%.o: win386/vredir/%.c win386/vredir/vr.h $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -wx -i=$(WATCOM)/h -i=$(W386INC) -i=win386/vredir -fo=$@ $<
$(W386)/vredir/vrd.o: win386/vredir/vrd.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(W386)/VREDIR.386: $(W386VREDIR) win386/vredir/vredir.lnk
	$(WLINK) @win386/vredir/vredir.lnk name $@ option map=$(W386)/vredir.map file { $(W386VREDIR) }
	python3 tools/leautodata.py $@
win386: $(W386)/VREDIR.386
# IFSMGR.386: Windows for Workgroups' file system manager, w16's own
# (win386/ifsmgr; ARCHITECTURE.md 12.52)
W386IFSMGR := $(patsubst %,$(W386)/ifsmgr/%.o,ifsd main serv mail net local name dos file redir print) $(W386)/vxd/vxdrt.o
$(W386)/ifsmgr/%.o: win386/ifsmgr/%.c win386/ifsmgr/ifs.h $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -wx -i=$(WATCOM)/h -i=$(W386INC) -i=win386/ifsmgr -fo=$@ $<
$(W386)/ifsmgr/ifsd.o: win386/ifsmgr/ifsd.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(W386)/IFSMGR.386: $(W386IFSMGR) win386/ifsmgr/ifsmgr.lnk
	$(WLINK) @win386/ifsmgr/ifsmgr.lnk name $@ option map=$(W386)/ifsmgr.map file { $(W386IFSMGR) }
	python3 tools/leautodata.py $@
win386: $(W386)/IFSMGR.386
# TCP/IP-32's drivers, w16's own (win386/tcpip; ARCHITECTURE.md 12.33)
$(W386)/tcpip/%.o: win386/tcpip/%.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(W386)/VTDI.386: $(W386)/tcpip/vtdi.o win386/tcpip/vtdi.lnk
	$(WLINK) @win386/tcpip/vtdi.lnk name $@ option map=$(W386)/vtdi.map file { $(W386)/tcpip/vtdi.o }
	python3 tools/leautodata.py $@
win386: $(W386)/VTDI.386
$(W386)/tcpip/heap.o: win386/tcpip/heap.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -wx -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
W386VTCP := $(patsubst %,$(W386)/tcpip/vtcp/%.o,vtcpd main tdi udp tcp) $(W386)/tcpip/heap.o $(W386)/vxd/vxdrt.o
$(W386)/tcpip/vtcp/%.o: win386/tcpip/vtcp/%.c win386/tcpip/vtcp/tcp.h $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -wx -i=$(WATCOM)/h -i=$(W386INC) -i=win386/tcpip/vtcp -fo=$@ $<
$(W386)/VTCP.386: $(W386VTCP) win386/tcpip/vtcp/vtcp.lnk
	$(WLINK) @win386/tcpip/vtcp/vtcp.lnk name $@ option map=$(W386)/vtcp.map file { $(W386VTCP) }
	python3 tools/leautodata.py $@
win386: $(W386)/VTCP.386
W386WSOCK := $(patsubst %,$(W386)/tcpip/wsock/%.o,wsockd wsock) $(W386)/tcpip/heap.o $(W386)/vxd/vxdrt.o
$(W386)/tcpip/wsock/%.o: win386/tcpip/wsock/%.c win386/tcpip/wsock/ws.h $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -wx -i=$(WATCOM)/h -i=$(W386INC) -i=win386/tcpip/wsock -fo=$@ $<
$(W386)/WSOCK.386: $(W386WSOCK) win386/tcpip/wsock/wsock.lnk
	$(WLINK) @win386/tcpip/wsock/wsock.lnk name $@ option map=$(W386)/wsock.map file { $(W386WSOCK) }
	python3 tools/leautodata.py $@
win386: $(W386)/WSOCK.386
W386WSTCP := $(patsubst %,$(W386)/tcpip/wstcp/%.o,wstcpd wstcp) $(W386)/tcpip/heap.o $(W386)/vxd/vxdrt.o
$(W386)/tcpip/wstcp/%.o: win386/tcpip/wstcp/%.c win386/tcpip/wsock/ws.h $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -wx -i=$(WATCOM)/h -i=$(W386INC) -i=win386/tcpip/wsock -fo=$@ $<
$(W386)/WSTCP.386: $(W386WSTCP) win386/tcpip/wstcp/wstcp.lnk
	$(WLINK) @win386/tcpip/wstcp/wstcp.lnk name $@ option map=$(W386)/wstcp.map file { $(W386WSTCP) }
	python3 tools/leautodata.py $@
win386: $(W386)/WSTCP.386
W386VNBT := $(patsubst %,$(W386)/tcpip/vnbt/%.o,vnbtd main ncb name files sess dgram) $(W386)/tcpip/heap.o $(W386)/vxd/vxdrt.o
$(W386)/tcpip/vnbt/%.o: win386/tcpip/vnbt/%.c win386/tcpip/vnbt/nbt.h $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -wx -i=$(WATCOM)/h -i=$(W386INC) -i=win386/tcpip/vnbt -fo=$@ $<
$(W386)/VNBT.386: $(W386VNBT) win386/tcpip/vnbt/vnbt.lnk
	$(WLINK) @win386/tcpip/vnbt/vnbt.lnk name $@ option map=$(W386)/vnbt.map file { $(W386VNBT) }
	python3 tools/leautodata.py $@
win386: $(W386)/VNBT.386
# TCP/IP-32's programs for DOS boxes, w16's own (ARCHITECTURE.md 12.38)
$(W386)/tcpip/tools/%.o: win386/tcpip/tools/%.c win386/tcpip/tools/stack.h
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -3 -s -os -wx -zp1 -i=$(WATCOM)/h -fo=$@ $<
# their common library, linked into each: the drivers, names, echoes
$(W386)/tcpip/TCPDOS.LIB: $(patsubst %,$(W386)/tcpip/tools/%.o,stack tool resolve echo tables)
	rm -f $@
	wlib -q -n -b $@ $(patsubst %,+%,$^)
TCPTOOLS := IPCONFIG PING TRACERT NETSTAT ROUTE ARP NBTSTAT
$(patsubst %,$(DOS)/%.EXE,$(TCPTOOLS)): $(DOS)/%.EXE: $(W386)/tcpip/TCPDOS.LIB
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option map=$(W386)/$*.map option stack=6144 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 library $(W386)/tcpip/TCPDOS.LIB file { $(filter %.o,$^) }
$(DOS)/IPCONFIG.EXE: $(W386)/tcpip/tools/ipconfig.o
$(DOS)/PING.EXE: $(W386)/tcpip/tools/ping.o
$(DOS)/TRACERT.EXE: $(W386)/tcpip/tools/tracert.o
$(DOS)/NETSTAT.EXE: $(W386)/tcpip/tools/netstat.o
$(DOS)/ROUTE.EXE: $(W386)/tcpip/tools/route.o
$(DOS)/ARP.EXE: $(W386)/tcpip/tools/arp.o
$(DOS)/NBTSTAT.EXE: $(W386)/tcpip/tools/nbtstat.o
.PHONY: tcptools
tcptools: $(patsubst %,$(DOS)/%.EXE,$(TCPTOOLS))
W386VIP := $(patsubst %,$(W386)/tcpip/vip/%.o,vipd main link ip icmp query) $(W386)/tcpip/heap.o $(W386)/vxd/vxdrt.o
$(W386)/tcpip/vip/%.o: win386/tcpip/vip/%.c win386/tcpip/vip/ip.h $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -wx -i=$(WATCOM)/h -i=$(W386INC) -i=win386/tcpip/vip -fo=$@ $<
$(W386)/VIP.386: $(W386VIP) win386/tcpip/vip/vip.lnk
	$(WLINK) @win386/tcpip/vip/vip.lnk name $@ option map=$(W386)/vip.map file { $(W386VIP) }
	python3 tools/leautodata.py $@
win386: $(W386)/VIP.386
# network cards and protocols brought together (win386/ndis; ARCHITECTURE.md 12.40)
W386NDIS := $(patsubst %,$(W386)/ndis/%.o,ndisd core config hw) $(W386)/vxd/vxdrt.o
$(W386)/ndis/%.o: win386/ndis/%.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -Iwin386/ndis/ -o $@ $<
$(W386)/ndis/%.o: win386/ndis/%.c win386/ndis/ndis.h $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -wx -i=$(WATCOM)/h -i=$(W386INC) -i=win386/ndis -fo=$@ $<
$(W386)/NDIS.386: $(W386NDIS) win386/ndis/ndis.lnk
	$(WLINK) @win386/ndis/ndis.lnk name $@ option map=$(W386)/ndis.map file { $(W386NDIS) }
	python3 tools/leautodata.py $@
win386: $(W386)/NDIS.386
# network cards' drivers: card.c talks to NDIS, a file to each chip
# (ARCHITECTURE.md 12.41 NE2000, 12.49 RTL8139)
$(W386)/ndis/ne2000d.o $(W386)/ndis/rtl8139d.o: win386/ndis/cardlink.inc
$(W386)/ndis/card.o $(W386)/ndis/pci.o $(W386)/ndis/ne2000.o $(W386)/ndis/rtl8139.o: win386/ndis/card.h
# CARD_VXD(name, NAME, parts besides its own)
define CARD_VXD
$(W386)/$(2).386: $(W386)/ndis/$(1)d.o $(W386)/ndis/$(1).o $(patsubst %,$(W386)/ndis/%.o,$(3)) $(W386)/vxd/vxdrt.o win386/ndis/$(1).lnk
	$$(WLINK) @win386/ndis/$(1).lnk name $$@ option map=$(W386)/$(1).map file { $$(filter %.o,$$^) }
	python3 tools/leautodata.py $$@
win386: $(W386)/$(2).386
endef
$(eval $(call CARD_VXD,ne2000,NE2000,card))
$(eval $(call CARD_VXD,rtl8139,RTL8139,card pci))
W386VDHCP := $(patsubst %,$(W386)/tcpip/vdhcp/%.o,vdhcpd main dhcp) $(W386)/tcpip/heap.o $(W386)/vxd/vxdrt.o
$(W386)/tcpip/vdhcp/%.o: win386/tcpip/vdhcp/%.c win386/tcpip/vdhcp/dhcp.h $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -wx -i=$(WATCOM)/h -i=$(W386INC) -i=win386/tcpip/vdhcp -fo=$@ $<
$(W386)/VDHCP.386: $(W386VDHCP) win386/tcpip/vdhcp/vdhcp.lnk
	$(WLINK) @win386/tcpip/vdhcp/vdhcp.lnk name $@ option map=$(W386)/vdhcp.map file { $(W386VDHCP) }
	python3 tools/leautodata.py $@
win386: $(W386)/VDHCP.386
# VCOMM.386, SERIAL.386, LPT.386: Windows for Workgroups 3.11's 32-bit
# communications, w16's own (win386/vcomm; ARCHITECTURE.md 12.35)
$(W386)/vcomm/%.o: win386/vcomm/%.c win386/vcomm/vcomm.h $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -wx -i=$(WATCOM)/h -i=$(W386INC) -i=win386/vcomm -fo=$@ $<
$(W386)/vcomm/%d.o: win386/vcomm/%d.asm win386/vcomm/vcomm.inc $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -Iwin386/vcomm/ -o $@ $<
define VCOMM_VXD
$(W386)/$(2).386: $(W386)/vcomm/$(1)d.o $(W386)/vcomm/$(1).o $(W386)/vxd/vxdrt.o win386/vcomm/$(1).lnk
	$$(WLINK) @win386/vcomm/$(1).lnk name $$@ option map=$(W386)/$(1).map file { $(W386)/vcomm/$(1)d.o $(W386)/vcomm/$(1).o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $$@
win386: $(W386)/$(2).386
endef
$(eval $(call VCOMM_VXD,vcomm,VCOMM))
$(eval $(call VCOMM_VXD,serial,SERIAL))
$(eval $(call VCOMM_VXD,lpt,LPT))
# VSBD.386: w16's Sound Blaster virtual device (win386/vxd/vsbd.c), an
# external VxD beside SB16.DRV (SYSTEM.INI [386Enh] device=vsbd.386)
W386VSBD := $(W386)/vxd/vsbdddb.o $(W386)/vxd/vsbd.o $(W386)/vxd/vxdrt.o
$(DOS)/VSBD.386: $(W386VSBD) win386/vxd/vsbd.lnk
	@mkdir -p $(@D)
	$(WLINK) @win386/vxd/vsbd.lnk name $@ option map=$(W386)/vsbd.map file { $(W386VSBD) }
	python3 tools/leautodata.py $@
# VMTASK.386: the VM Task Manager's device (win386/vxd/vmtask.c), an
# external VxD of w16's own (SYSTEM.INI [386Enh] device=vmtask.386;
# ARCHITECTURE.md 15.12)
W386VMTASK := $(W386)/vxd/vmtaskdd.o $(W386)/vxd/vmtask.o $(W386)/vxd/vxdrt.o
$(DOS)/VMTASK.386: $(W386VMTASK) win386/vxd/vmtask.lnk tools/leautodata.py
	@mkdir -p $(@D)
	$(WLINK) @win386/vxd/vmtask.lnk name $@ option map=$(W386)/vmtask.map file { $(W386VMTASK) }
	python3 tools/leautodata.py $@
dos: $(DOS)/VMTASK.386
W386MODS := VPICD=$(W386)/VPICD.386 VMD=$(W386)/VMD.386 VKD=$(W386)/VKD.386 REBOOT=$(W386)/REBOOT.386 VSD=$(W386)/VSD.386 VMPOLL=$(W386)/VMPOLL.386 VDMAD=$(W386)/VDMAD.386 W32S=$(W386)/W32S.386 BLOCKDEV=$(W386)/BLOCKDEV.386 INT13=$(W386)/INT13.386 WDCTRL=$(W386)/WDCTRL.386 VNETBIOS=$(W386)/VNETBIOS.386 VCD=$(W386)/VCD.386
$(W386)/WIN386.EXE: $(W386)/WIN386L.EXE $(W386)/VMM.386 $(W386)/VPICD.386 $(W386)/VMD.386 $(W386)/VKD.386 $(W386)/REBOOT.386 $(W386)/VSD.386 $(W386)/VMPOLL.386 $(W386)/VDMAD.386 $(W386)/W32S.386 $(W386)/BLOCKDEV.386 $(W386)/INT13.386 $(W386)/WDCTRL.386 $(W386)/VNETBIOS.386 $(W386)/VCD.386 tools/mkw3.py
	python3 tools/mkw3.py $@ $(W386)/WIN386L.EXE WIN386=$(W386)/VMM.386 $(W386MODS)

# VX1-VX2.COM: the WIN386 probes (tests/vxobs.sh; ARCHITECTURE.md 12)
VXPROBES := $(DOS)/VX1.COM $(DOS)/VX2.COM $(DOS)/VX3.EXE $(DOS)/VX4.COM $(DOS)/VX5.EXE $(DOS)/VX6.COM $(DOS)/VX7.COM $(DOS)/VX8.EXE $(DOS)/VX11.EXE $(DOS)/VX12.COM $(DOS)/VX13.EXE $(DOS)/VX16.EXE $(DOS)/VX17.EXE $(DOS)/VX18.EXE $(DOS)/VX14.COM $(DOS)/VX15.COM $(DOS)/VX19.COM $(DOS)/VX21.COM $(DOS)/MEMLOAD.EXE $(DOS)/MCBCHK.EXE $(DOS)/DOSST.EXE $(DOS)/DPMIPRB.COM $(DOS)/CWDPRB.COM $(DOS)/HRD.COM $(DOS)/VXT.386 $(DOS)/VXI.386 $(DOS)/VXP.386 $(DOS)/VXK.386 $(DOS)/VXF.386 $(DOS)/VXQ.386 $(DOS)/VXS.386 $(DOS)/VXC.386 $(DOS)/VXV.386 $(DOS)/SPK.COM $(DOS)/VXM.386 $(DOS)/VXMR.386 $(DOS)/VXW.386 $(DOS)/VXY.386 $(DOS)/VXE.386 $(DOS)/VXDI.386 $(DOS)/VXMK.386 $(DOS)/VXR.386 $(DOS)/VXB.386 $(DOS)/SBD.COM $(DOS)/VXH.386 $(DOS)/VXN.386 $(DOS)/VXZ.386 $(DOS)/VXX.386 $(DOS)/VXFS.386 $(DOS)/VXLD.386 $(DOS)/VXL.386 $(DOS)/NBP.EXE $(DOS)/NBD.EXE $(DOS)/VXU.386 $(DOS)/VXG.386 $(DOS)/VXJ.386 $(DOS)/PGT.COM
vxprobes: $(VXPROBES)
dos: $(VXPROBES)
$(B)/tests/vx3.o: tests/apps/vx3ref.h tests/apps/tklog.h
$(DOS)/VX3.EXE: $(B)/tests/start.o $(B)/tests/vx3.o $(B)/tests/vx3s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vx3.map file { $(B)/tests/start.o $(B)/tests/vx3.o $(B)/tests/vx3s.o }
$(B)/tests/vx5.o: tests/apps/vx3ref.h tests/apps/tklog.h
$(DOS)/VX5.EXE: $(B)/tests/start.o $(B)/tests/vx5.o $(B)/tests/vx3s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vx5.map file { $(B)/tests/start.o $(B)/tests/vx5.o $(B)/tests/vx3s.o }
$(B)/tests/vx8.o: tests/apps/vx3ref.h tests/apps/tklog.h
$(DOS)/VX8.EXE: $(B)/tests/start.o $(B)/tests/vx8.o $(B)/tests/vx3s.o $(B)/tests/vx8s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vx8.map file { $(B)/tests/start.o $(B)/tests/vx8.o $(B)/tests/vx3s.o $(B)/tests/vx8s.o }
# VX11.EXE: the WIN386 audit's DPMI probe (tests/apps/vx11.c)
$(B)/tests/vx11.o: tests/apps/vx3ref.h tests/apps/tklog.h
$(DOS)/VX11.EXE: $(B)/tests/start.o $(B)/tests/vx11.o $(B)/tests/vx11s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vx11.map file { $(B)/tests/start.o $(B)/tests/vx11.o $(B)/tests/vx11s.o }
# VX18.EXE: virtual memory and the paging file (tests/apps/vx18.c; tests/vmprobe.sh)
$(B)/tests/vx18.o: tests/apps/vx3ref.h tests/apps/tklog.h
$(DOS)/VX18.EXE: $(B)/tests/start.o $(B)/tests/vx18.o $(B)/tests/vx3s.o $(B)/tests/vx11s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vx18.map file { $(B)/tests/start.o $(B)/tests/vx18.o $(B)/tests/vx3s.o $(B)/tests/vx11s.o }
# VX13.EXE: Windows' share beside DOS boxes (tests/apps/vx13.c; VX14.COM
# runs in the boxes; tests/vmpollrun.sh)
$(DOS)/VX13.EXE: $(B)/tests/start.o $(B)/tests/vx13.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vx13.map file { $(B)/tests/start.o $(B)/tests/vx13.o }
# VX16.EXE: where the time goes in 386 Enhanced mode (tests/apps/vx16.c;
# tests/vx16run.sh)
$(DOS)/VX16.EXE: $(B)/tests/start.o $(B)/tests/vx16.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vx16.map file { $(B)/tests/start.o $(B)/tests/vx16.o }
# VX17.EXE: KERNEL's idle loop seen from a program (tests/apps/vx17.c,
# vx17s.asm; tests/kidlerun.sh)
$(DOS)/VX17.EXE: $(B)/tests/start.o $(B)/tests/vx17.o $(B)/tests/vx17s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vx17.map file { $(B)/tests/start.o $(B)/tests/vx17.o $(B)/tests/vx17s.o }
# VMT1.EXE: VMTASK.386's API from a program (tests/apps/vmt1.c;
# tests/vmtaskrun.sh)
$(DOS)/VMT1.EXE: $(B)/tests/start.o $(B)/tests/vmt1.o $(B)/tests/vx3s.o $(B)/shell/write/i4.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk library toolhelp.lib name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vmt1.map file { $(B)/tests/start.o $(B)/tests/vmt1.o $(B)/tests/vx3s.o $(B)/shell/write/i4.o }
vxprobes: $(DOS)/VMT1.EXE
# VMTSOAK.EXE: the VM Task Manager left running while programs and DOS
# boxes come and go (tests/apps/vmtsoak.c; tests/vmtasksoak.sh)
$(DOS)/VMTSOAK.EXE: $(B)/tests/start.o $(B)/tests/vmtsoak.o $(B)/tests/vx3s.o $(B)/shell/write/i4.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk library toolhelp.lib name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vmtsoak.map file { $(B)/tests/start.o $(B)/tests/vmtsoak.o $(B)/tests/vx3s.o $(B)/shell/write/i4.o }
vxprobes: $(DOS)/VMTSOAK.EXE
dos: $(DOS)/VMTSOAK.EXE
# VMTH.EXE: a program that will not close (tests/apps/vmth.c; End Task)
$(DOS)/VMTH.EXE: $(B)/tests/start.o $(B)/tests/vmth.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vmth.map file { $(B)/tests/start.o $(B)/tests/vmth.o }
vxprobes: $(DOS)/VMTH.EXE
dos: $(DOS)/VMTH.EXE
dos: $(DOS)/VMT1.EXE
# VXF.386: the events probe VxD (tests/vxd/vxf.c; ARCHITECTURE.md 12.43)
$(DOS)/VXF.386: tests/vxd/vxf.c tests/vxd/vxfddb.asm tests/vxd/vxf.lnk $(W386)/vxd/vxdrt.o $(W386VXDHDRS)
	@mkdir -p $(B)/tests $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $(B)/tests/vxfddb.o tests/vxd/vxfddb.asm
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -wx -i=$(W386INC) -fo=$(B)/tests/vxf.o tests/vxd/vxf.c
	$(WLINK) @tests/vxd/vxf.lnk name $@ file { $(B)/tests/vxfddb.o $(B)/tests/vxf.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# VXK.386: the BLOCKDEV probe VxD (tests/vxd/vxk.asm)
$(DOS)/VXK.386: tests/vxd/vxk.asm tests/vxd/vxk.lnk
	@mkdir -p $(@D) $(B)/tests
	$(NASM) -f obj -o $(B)/tests/vxk.o tests/vxd/vxk.asm
	$(WLINK) @tests/vxd/vxk.lnk name $@ file $(B)/tests/vxk.o
	$(NASM) -f obj -DFASTDISK -o $(B)/tests/vxkd.o tests/vxd/vxk.asm
	$(WLINK) @tests/vxd/vxk.lnk name $(DOS)/VXKD.386 file $(B)/tests/vxkd.o
# VXP.386: the probe VxD (tests/vxd/vxp.asm)
$(DOS)/VXP.386: tests/vxd/vxp.asm tests/vxd/vxp.lnk
	@mkdir -p $(@D) $(B)/tests
	$(NASM) -f obj -o $(B)/tests/vxp.o tests/vxd/vxp.asm
	$(WLINK) @tests/vxd/vxp.lnk name $@ file $(B)/tests/vxp.o
$(DOS)/VXI.386: tests/vxd/vxp.asm tests/vxd/vxp.lnk
	@mkdir -p $(@D) $(B)/tests
	$(NASM) -f obj -DIOPROBE -o $(B)/tests/vxi.o tests/vxd/vxp.asm
	$(WLINK) @tests/vxd/vxp.lnk name $@ file $(B)/tests/vxi.o
$(DOS)/VXV.386: tests/vxd/vxp.asm tests/vxd/vxp.lnk
	@mkdir -p $(@D) $(B)/tests
	$(NASM) -f obj -DVSDPROBE -o $(B)/tests/vxv.o tests/vxd/vxp.asm
	$(WLINK) @tests/vxd/vxp.lnk name $@ file $(B)/tests/vxv.o
$(DOS)/VXQ.386: tests/vxd/vxp.asm tests/vxd/vxp.lnk
	@mkdir -p $(@D) $(B)/tests
	$(NASM) -f obj -DBADLINK -o $(B)/tests/vxq.o tests/vxd/vxp.asm
	$(WLINK) @tests/vxd/vxp.lnk name $@ file $(B)/tests/vxq.o
# VXM.386, VXMR.386: the Virtual DMA Device's probe VxD (tests/vxd/vxm.c,
# on w16's VxD runtime; VXMR reserves buffer space)
$(B)/tests/vxm.o: tests/vxd/vxm.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxmr.o: tests/vxd/vxm.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -dRESERVE -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxmddb.o: tests/vxd/vxmddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXM.386: $(B)/tests/vxmddb.o $(B)/tests/vxm.o $(W386)/vxd/vxdrt.o tests/vxd/vxm.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxm.lnk name $@ file { $(B)/tests/vxmddb.o $(B)/tests/vxm.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
$(DOS)/VXMR.386: $(B)/tests/vxmddb.o $(B)/tests/vxmr.o $(W386)/vxd/vxdrt.o tests/vxd/vxm.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxm.lnk name $@ file { $(B)/tests/vxmddb.o $(B)/tests/vxmr.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# VXW.386: the page directory's probe VxD (tests/vxd/vxw.c)
$(B)/tests/vxw.o: tests/vxd/vxw.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxwddb.o: tests/vxd/vxwddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXW.386: $(B)/tests/vxwddb.o $(B)/tests/vxw.o $(W386)/vxd/vxdrt.o tests/vxd/vxw.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxw.lnk name $@ file { $(B)/tests/vxwddb.o $(B)/tests/vxw.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# VXR.386: the real-mode initialisation probe VxD (tests/vxd/vxr.asm)
$(B)/tests/vxr.o: tests/vxd/vxr.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
$(DOS)/VXR.386: $(B)/tests/vxr.o tests/vxd/vxr.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxr.lnk name $@ file $(B)/tests/vxr.o
# VXE.386: the DOS version probe VxD (tests/vxd/vxe.c)
$(B)/tests/vxe.o: tests/vxd/vxe.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxeddb.o: tests/vxd/vxeddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXE.386: $(B)/tests/vxeddb.o $(B)/tests/vxe.o $(W386)/vxd/vxdrt.o tests/vxd/vxe.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxe.lnk name $@ file { $(B)/tests/vxeddb.o $(B)/tests/vxe.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# VXDI.386: the probe VxD that fails (tests/vxd/vxdi.c, tests/diecmp.sh)
$(B)/tests/vxdi.o: tests/vxd/vxdi.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxdiddb.o: tests/vxd/vxdiddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXDI.386: $(B)/tests/vxdiddb.o $(B)/tests/vxdi.o $(W386)/vxd/vxdrt.o tests/vxd/vxdi.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxdi.lnk name $@ file { $(B)/tests/vxdiddb.o $(B)/tests/vxdi.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# VXMK.386: a MIDI keyboard for SB16.DRV's test (tests/vxd/vxmk.c, tests/sbvxdprobe.sh sbkeys)
$(B)/tests/vxmk.o: tests/vxd/vxmk.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxmkddb.o: tests/vxd/vxmkddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXMK.386: $(B)/tests/vxmkddb.o $(B)/tests/vxmk.o $(W386)/vxd/vxdrt.o tests/vxd/vxmk.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxmk.lnk name $@ file { $(B)/tests/vxmkddb.o $(B)/tests/vxmk.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# VXY.386: the probe VxD that steps the next device's Device_Init (tests/vxd/vxy.c)
$(B)/tests/vxy.o: tests/vxd/vxy.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxyddb.o: tests/vxd/vxyddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXY.386: $(B)/tests/vxyddb.o $(B)/tests/vxy.o $(W386)/vxd/vxdrt.o tests/vxd/vxy.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxy.lnk name $@ file { $(B)/tests/vxyddb.o $(B)/tests/vxy.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# VXZ.386: the network settings' probe VxD (tests/vxd/vxz.c, tests/smb/nsupcmp.sh)
$(B)/tests/vxz.o: tests/vxd/vxz.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxzddb.o: tests/vxd/vxzddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXZ.386: $(B)/tests/vxzddb.o $(B)/tests/vxz.o $(W386)/vxd/vxdrt.o tests/vxd/vxz.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxz.lnk name $@ file { $(B)/tests/vxzddb.o $(B)/tests/vxz.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# VXX.386: the file system manager's probe VxD (tests/vxd/vxx.c, tests/smb/ifscmp.sh)
$(B)/tests/vxx.o: tests/vxd/vxx.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxxddb.o: tests/vxd/vxxddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXX.386: $(B)/tests/vxxddb.o $(B)/tests/vxx.o $(W386)/vxd/vxdrt.o tests/vxd/vxx.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxx.lnk name $@ file { $(B)/tests/vxxddb.o $(B)/tests/vxx.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# VXFS.386: a second local file system, a probe VxD (tests/vxd/vxfs.c, tests/smb/ifscmp.sh)
$(B)/tests/vxfs.o: tests/vxd/vxfs.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxfsddb.o: tests/vxd/vxfsddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXFS.386: $(B)/tests/vxfsddb.o $(B)/tests/vxfs.o $(W386)/vxd/vxdrt.o tests/vxd/vxfs.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxfs.lnk name $@ file { $(B)/tests/vxfsddb.o $(B)/tests/vxfs.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# VXLD.386: VXDLDR.386's probe VxD (tests/vxd/vxld.c, tests/vxdldr.sh), and drivers to load (d32.asm)
$(B)/tests/vxld.o: tests/vxd/vxld.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxldddb.o: tests/vxd/vxldddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXLD.386: $(B)/tests/vxldddb.o $(B)/tests/vxld.o $(W386)/vxd/vxdrt.o tests/vxd/vxld.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxld.lnk name $@ file { $(B)/tests/vxldddb.o $(B)/tests/vxld.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
D32 := $(DOS)/d32
D32FILES := T REFUSE STATIC DDK400 DDK2FF DDK300 SOURCE5 PAGED PAGE1 WRAP OTHER NOID NEW CUTTEST
d32_REFUSE := -dREFUSE "-dNAME='REFUSE'"
d32_STATIC := -dSTATIC
d32_DDK400 := -dDDK=400h
d32_DDK2FF := -dDDK=2FFh
d32_DDK300 := -dDDK=300h "-dNAME='D300'"
d32_SOURCE5 := -dSOURCE=5 "-dNAME='SRC5'"
d32_PAGED := -dPAGED "-dNAME='PAGED'"
d32_PAGE1 := -dPAGETYPE=1 "-dNAME='PAGE1'"
d32_WRAP := -dWRAP -dID=7FE1h "-dNAME='WRAPPED'" "-dDDBNAME='TWrapped'"
d32_OTHER := -dID=7FE3h "-dNAME='OTHER'" "-dDDBNAME='TOthName'"
d32_NOID := -dID=0 "-dNAME='NOID'" "-dDDBNAME='TNoIdent'"
d32_NEW := -dID=7FE2h "-dNAME='NEW'" "-dDDBNAME='TNewName'"
d32_CUTTEST := "-dNAME='CUTTEST'"
$(D32FILES:%=$(D32)/%.D32): $(D32)/%.D32: tests/vxd/d32.asm Makefile
	@mkdir -p $(@D)
	$(NASM) -f bin $(d32_$*) -o $@ $<
$(D32)/.made: $(D32FILES:%=$(D32)/%.D32)
	head -c 40 $(D32)/T.D32 > $(D32)/SHORT.D32
	head -c 9000 $(D32)/CUTTEST.D32 > $(D32)/CUT.D32
	printf 'This is a text and not a driver, but it is long enough to have a header.\r\n' > $(D32)/TEXT.D32
	touch $@
# VXN.386: the file server's probe VxD (tests/vxd/vxn.c, tests/smb/admrun.sh)
$(B)/tests/vxn.o: tests/vxd/vxn.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxnddb.o: tests/vxd/vxnddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXN.386: $(B)/tests/vxnddb.o $(B)/tests/vxn.o $(W386)/vxd/vxdrt.o tests/vxd/vxn.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxn.lnk name $@ file { $(B)/tests/vxnddb.o $(B)/tests/vxn.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# VXL.386, NBP.EXE, NBD.EXE: the virtual NetBIOS device's probe VxD (a
# provider) and programs (Windows and DOS; tests/nbprobe.sh)
$(B)/tests/vxl.o: tests/vxd/vxl.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxlddb.o: tests/vxd/vxlddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXL.386: $(B)/tests/vxlddb.o $(B)/tests/vxl.o $(W386)/vxd/vxdrt.o tests/vxd/vxl.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxl.lnk name $@ file { $(B)/tests/vxlddb.o $(B)/tests/vxl.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
$(DOS)/NBP.EXE: $(B)/shell/start.o $(B)/tests/nbp.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/nbp.map file { $(B)/shell/start.o $(B)/tests/nbp.o }
$(B)/tests/nbd.o: tests/apps/nbp.c
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -s -ox -dFORDOS -i=$(WATCOM)/h -fo=$@ $<
$(DOS)/NBD.EXE: $(B)/tests/nbd.o
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file $(B)/tests/nbd.o
# VXG.386: what is said to TCP/IP-32's transport (tests/vxd/vxg.c)
$(B)/tests/vxg.o: tests/vxd/vxg.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxgddb.o: tests/vxd/vxgddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXG.386: $(B)/tests/vxgddb.o $(B)/tests/vxg.o $(W386)/vxd/vxdrt.o tests/vxd/vxg.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxg.lnk name $@ file { $(B)/tests/vxgddb.o $(B)/tests/vxg.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# VXJ.386: what is said to NDIS 3.0 (tests/vxd/vxj.c)
$(B)/tests/vxj.o: tests/vxd/vxj.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxjddb.o: tests/vxd/vxjddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXJ.386: $(B)/tests/vxjddb.o $(B)/tests/vxj.o $(W386)/vxd/vxdrt.o tests/vxd/vxj.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxj.lnk name $@ file { $(B)/tests/vxjddb.o $(B)/tests/vxj.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# VXU.386: TCP/IP-32's VTDI asked (tests/vxd/vxu.c, tests/smb/vtdicmp.sh)
$(B)/tests/vxu.o: tests/vxd/vxu.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxuddb.o: tests/vxd/vxuddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXU.386: $(B)/tests/vxuddb.o $(B)/tests/vxu.o $(W386)/vxd/vxdrt.o tests/vxd/vxu.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxu.lnk name $@ file { $(B)/tests/vxuddb.o $(B)/tests/vxu.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# VXH.386: the memory services' probe VxD (tests/vxd/vxh.c, tests/memsvc.sh)
$(B)/tests/vxh.o: tests/vxd/vxh.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxhddb.o: tests/vxd/vxhddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXH.386: $(B)/tests/vxhddb.o $(B)/tests/vxh.o $(W386)/vxd/vxdrt.o tests/vxd/vxh.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxh.lnk name $@ file { $(B)/tests/vxhddb.o $(B)/tests/vxh.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# PGT.COM: the DOS side of VXH.386 (tests/dos/pgt.asm)
$(DOS)/PGT.COM: tests/dos/pgt.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
# VXB.386: the Sound Blaster VxD's probe (tests/vxd/vxm.c built with SBPROBE)
$(B)/tests/vxb.o: tests/vxd/vxm.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -dSBPROBE -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxbddb.o: tests/vxd/vxmddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -DSBPROBE -I$(W386INC)/ -o $@ $<
$(DOS)/VXB.386: $(B)/tests/vxbddb.o $(B)/tests/vxb.o $(W386)/vxd/vxdrt.o tests/vxd/vxm.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxm.lnk name $@ file { $(B)/tests/vxbddb.o $(B)/tests/vxb.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
# SBD.COM: Sound Blaster DMA playback in a DOS box (tests/dos/sbd.asm,
# tests/vdmadprobe.sh)
$(DOS)/SBD.COM: tests/dos/sbd.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
# MEMLOAD.EXE: XMS and EMS workloads for DOS boxes (tests/dos/memload.c,
# OpenWatcom 16-bit DOS, large model; tests/memloadrun.sh)
$(B)/tests/memload.o: tests/dos/memload.c
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ml -3 -s -ox -i=$(WATCOM)/h -fo=$@ $<
$(B)/tests/memlasm.o: tests/dos/memlasm.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
$(DOS)/MEMLOAD.EXE: $(B)/tests/memload.o $(B)/tests/memlasm.o
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option map=$(B)/tests/memload.map option stack=8192 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file { $(B)/tests/memload.o $(B)/tests/memlasm.o }
# MCBCHK.EXE: the DOS memory arena in a DOS box: UMB link, strategies,
# the chain walked (tests/dos/mcbchk.c, OpenWatcom 16-bit DOS; tests/mcbrun.sh)
$(B)/tests/mcbchk.o: tests/dos/mcbchk.c
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -s -ox -i=$(WATCOM)/h -fo=$@ $<
$(DOS)/MCBCHK.EXE: $(B)/tests/mcbchk.o
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file $(B)/tests/mcbchk.o
# VXA.386, COMT.EXE, COMTW.EXE (and VXO.386, VCOMM's: tests/vxd/vxo.c): the
# COM port device's probes: the VxD, and
# a program of a port script for a DOS box and for Windows
# (tests/vxd/vxa.c, tests/apps/comt.c; tests/vcdprobe.sh)
$(B)/tests/vxa.o: tests/vxd/vxa.c $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -fo=$@ $<
$(B)/tests/vxaddb.o: tests/vxd/vxaddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXA.386: $(B)/tests/vxaddb.o $(B)/tests/vxa.o $(W386)/vxd/vxdrt.o tests/vxd/vxa.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxa.lnk name $@ file { $(B)/tests/vxaddb.o $(B)/tests/vxa.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
$(B)/tests/vxo.o: tests/vxd/vxo.c win386/vcomm/vcomm.h $(W386VXDHDRS)
	@mkdir -p $(@D)
	wcc386 -q -zq -bt=nt -mf -zl -s -ecc -3s -ox -i=$(WATCOM)/h -i=$(W386INC) -i=win386/vcomm -fo=$@ $<
$(B)/tests/vxoddb.o: tests/vxd/vxoddb.asm $(W386VXDHDRS)
	@mkdir -p $(@D)
	$(NASM) -f obj -I$(W386INC)/ -o $@ $<
$(DOS)/VXO.386: $(B)/tests/vxoddb.o $(B)/tests/vxo.o $(W386)/vxd/vxdrt.o tests/vxd/vxo.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/vxd/vxo.lnk name $@ file { $(B)/tests/vxoddb.o $(B)/tests/vxo.o $(W386)/vxd/vxdrt.o }
	python3 tools/leautodata.py $@
$(B)/tests/comt.o: tests/apps/comt.c
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ml -2 -s -ox -zu -i=$(WATCOM)/h -fo=$@ $<
$(DOS)/COMT.EXE: $(B)/tests/comt.o $(B)/tests/vx3s.o
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file { $(B)/tests/comt.o $(B)/tests/vx3s.o }
$(B)/tests/comtw.o: tests/apps/comt.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -dWINPROBE -fo=$@ $<
$(B)/tests/comts.o: tests/apps/comts.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
$(DOS)/COMTW.EXE: $(B)/tests/start.o $(B)/tests/comtw.o $(B)/tests/vx3s.o $(B)/tests/comts.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/comtw.map file { $(B)/tests/start.o $(B)/tests/comtw.o $(B)/tests/vx3s.o $(B)/tests/comts.o }
dos: $(DOS)/VXA.386 $(DOS)/VXO.386 $(DOS)/COMT.EXE $(DOS)/COMTW.EXE
# MOUSE.COM: the mouse for DOS programs (INT 33h; ARCHITECTURE.md 12.46), and
# M33.COM, its probe (tests/mousecom.sh)
$(DOS)/MOUSE.COM: drivers/dosmouse/mouse.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/M33.COM: tests/dos/m33.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/M33W.COM: tests/dos/m33w.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
dos: $(DOS)/MOUSE.COM $(DOS)/M33.COM $(DOS)/M33W.COM
# RAMDRIVE.SYS: a disk in memory, for CONFIG.SYS
$(DOS)/RAMDRIVE.SYS: drivers/ramdrive/ramdrive.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
dos: $(DOS)/RAMDRIVE.SYS
# HIMEM.SYS: extended memory, for CONFIG.SYS; XMPROBE.EXE: an XMS driver
# asked for everything it does (tests/dos/xmprobe.c; tests/himem.sh)
$(DOS)/HIMEM.SYS: drivers/himem/himem.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(B)/tests/xmprobe.o: tests/dos/xmprobe.c
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -s -os -i=$(WATCOM)/h -fo=$@ $<
$(B)/tests/xmasm.o: tests/dos/xmasm.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
$(DOS)/XMPROBE.EXE: $(B)/tests/xmprobe.o $(B)/tests/xmasm.o
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file { $(B)/tests/xmprobe.o $(B)/tests/xmasm.o }
dos: $(DOS)/HIMEM.SYS $(DOS)/XMPROBE.EXE
# PROTMAN.DOS: the Protocol Manager of NDIS 2.0.1 (drivers/protman/)
PROTMAN_O := $(patsubst %,$(B)/drivers/protman/%.o,protman main ini vector text)
$(B)/drivers/protman/%.o: drivers/protman/%.c drivers/protman/protman.h drivers/protman/ndis2.h
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -0 -s -os -zp1 -zu -zl -wx -i=$(WATCOM)/h -fo=$@ $<
$(B)/drivers/protman/%.o: drivers/protman/%.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
$(DOS)/PROTMAN.DOS: $(PROTMAN_O)
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option map=$(B)/protman.map disable 1014 option dosseg option nodefaultlibs file { $(PROTMAN_O) }
dos: $(DOS)/PROTMAN.DOS
# NE2000.DOS: a card driver of NDIS 2.0.1 (drivers/ne2000/)
NE2000_O := $(B)/drivers/ne2000/ne2000a.o $(B)/drivers/ne2000/ne2000.o $(B)/drivers/protman/text.o
$(B)/drivers/ne2000/ne2000a.o: drivers/ne2000/ne2000.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
$(B)/drivers/ne2000/ne2000.o: drivers/ne2000/ne2000.c drivers/protman/ndis2.h
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -2 -s -os -zp1 -zu -zl -wx -i=$(WATCOM)/h -fo=$@ $<
$(DOS)/NE2000.DOS: $(NE2000_O)
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option map=$(B)/ne2000dos.map disable 1014 option dosseg option nodefaultlibs file { $(NE2000_O) }
dos: $(DOS)/NE2000.DOS
# NDISHLP.SYS: a protocol of NDIS 2 that lends itself to others
$(DOS)/NDISHLP.SYS: drivers/ndishlp/ndishlp.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
dos: $(DOS)/NDISHLP.SYS
# IFSHLP.SYS: the real-mode helper of Windows for Workgroups' redirector
$(DOS)/IFSHLP.SYS: drivers/ifshlp/ifshlp.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
dos: $(DOS)/IFSHLP.SYS
# RDPROBE.EXE: a RAM disk driver asked directly and through DOS
# (tests/dos/rdprobe.c; tests/ramdrive.sh, boot-test case ramdrive)
$(B)/tests/rdprobe.o: tests/dos/rdprobe.c
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -s -ox -i=$(WATCOM)/h -fo=$@ $<
$(DOS)/RDPROBE.EXE: $(B)/tests/rdprobe.o
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file $(B)/tests/rdprobe.o
dos: $(DOS)/RDPROBE.EXE
# NETDOS.EXE: DOS programs' ways with files (tests/dos/netdos.c), for the
# file system manager's tests (tests/smb/ifscmp.sh)
$(B)/tests/netdos.o: tests/dos/netdos.c
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -s -ox -i=$(WATCOM)/h -fo=$@ $<
$(DOS)/NETDOS.EXE: $(B)/tests/netdos.o
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file $(B)/tests/netdos.o
dos: $(DOS)/NETDOS.EXE
# PMPROBE.EXE: what PROTMAN.DOS does (tests/dos/pmprobe.c, tests/protman.sh)
$(DOS)/PMPROBE.EXE: tests/dos/pmprobe.c drivers/protman/ndis2.h
	@mkdir -p $(@D) $(B)/tests
	$(WCC) -q -zq -bt=dos -ms -s -zu -os -zp1 -i=$(WATCOM)/h -fo=$(B)/tests/pmprobe.o $<
	$(WLINK) option quiet format dos name $@ option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file { $(B)/tests/pmprobe.o }
# NHPROBE.EXE: what NDISHLP.SYS does (tests/dos/nhprobe.c, tests/ndishlp.sh)
$(DOS)/NHPROBE.EXE: tests/dos/nhprobe.c drivers/protman/ndis2.h
	@mkdir -p $(@D) $(B)/tests
	$(WCC) -q -zq -bt=dos -ms -s -zu -os -zp1 -i=$(WATCOM)/h -fo=$(B)/tests/nhprobe.o $<
	$(WLINK) option quiet format dos name $@ option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file { $(B)/tests/nhprobe.o }
# IFSPROBE.EXE: what IFSHLP.SYS does, asked through IFS$$HLP$$
# (tests/dos/ifsprobe.c, ifsasm.asm; tests/ifshlp.sh, boot-test case ifshlp)
$(B)/tests/ifsprobe.o: tests/dos/ifsprobe.c
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -s -os -i=$(WATCOM)/h -fo=$@ $<
$(B)/tests/ifsasm.o: tests/dos/ifsasm.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
$(DOS)/IFSPROBE.EXE: $(B)/tests/ifsprobe.o $(B)/tests/ifsasm.o
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option map=$(B)/tests/ifsprobe.map option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file { $(B)/tests/ifsprobe.o $(B)/tests/ifsasm.o }
$(DOS)/CHAINSEE.SYS: tests/dos/chainsee.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/IFSLOG.SYS: tests/dos/ifslog.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
dos: $(DOS)/IFSPROBE.EXE $(DOS)/CHAINSEE.SYS $(DOS)/IFSLOG.SYS
# ERR2OUT.EXE: a DOS program run with standard error on standard output
# (tests/dos/err2out.c; tests/expandrun.sh)
$(B)/tests/err2out.o: tests/dos/err2out.c
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -s -ox -i=$(WATCOM)/h -fo=$@ $<
$(DOS)/ERR2OUT.EXE: $(B)/tests/err2out.o
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file $(B)/tests/err2out.o
# DPMIPRB.COM: a raw DPMI client, 16- and 32-bit, for DOS boxes
# (tests/dos/dpmiprb.asm and dpmibody.inc; tests/dpmirun.sh)
$(DOS)/DPMIPRB.COM: tests/dos/dpmiprb.asm tests/dos/dpmibody.inc
	@mkdir -p $(@D)
	$(NASM) -f bin -I tests/dos/ -o $@ $<
# NETRUN.EXE: what command lines print and end with (tests/net/netrun.c, tests/net/netcmp.sh)
$(B)/tests/netrun.o: tests/net/netrun.c
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -s -ox -i=$(WATCOM)/h -fo=$@ $<
$(DOS)/NETRUN.EXE: $(B)/tests/netrun.o
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file $(B)/tests/netrun.o
dos: $(DOS)/NETRUN.EXE
# NETPOP.EXE (shell/net/pop/): the network's window for DOS
$(B)/shell/net/pop/%.o: shell/net/pop/%.c shell/net/net.h shell/net/lan.h
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ml -0 -s -os -wx -i=$(WATCOM)/h -fo=$@ $<
$(B)/shell/net/pop/lan.o: shell/net/lan.c shell/net/net.h shell/net/lan.h
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ml -0 -s -os -wx -dPOPUP -i=$(WATCOM)/h -fo=$@ $<
$(B)/shell/net/pop/%.o: shell/net/pop/%.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
POP_O := $(patsubst %,$(B)/shell/net/pop/%.o,popa pop lan)
$(DOS)/NETPOP.EXE: $(POP_O)
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=2048 option map=$(B)/netpop.map \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file { $(POP_O) }
dos: $(DOS)/NETPOP.EXE
# NETBEUI.EXE (shell/net/nbf/): NetBIOS over 802.2, a protocol of NDIS 2
NBF_O := $(patsubst %,$(B)/shell/net/nbf/%.o,nbfa main mac nbf)
$(B)/shell/net/nbf/%.o: shell/net/nbf/%.c shell/net/nbf/nbf.h
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -0 -s -os -zp1 -zu -wx -i=$(WATCOM)/h -fo=$@ $<
$(B)/shell/net/nbf/%.o: shell/net/nbf/%.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
$(DOS)/NETBEUI.EXE: $(NBF_O)
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=1024 option map=$(B)/netbeui.map \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file { $(NBF_O) }
dos: $(DOS)/NETBEUI.EXE
# FILECLI.EXE: calls on files by a script (tests/net/filecli.c)
$(DOS)/FILECLI.EXE: tests/net/filecli.c
	@mkdir -p $(@D) $(B)/tests
	$(WCC) -q -zq -bt=dos -ms -s -os -i=$(WATCOM)/h -fo=$(B)/tests/filecli.o $<
	$(WLINK) option quiet format dos name $@ option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file $(B)/tests/filecli.o
dos: $(DOS)/FILECLI.EXE
# NET.EXE (shell/net/): the network's command for DOS (tests/net/netcmp.sh)
$(B)/shell/net/%.o: shell/net/%.c shell/net/net.h shell/net/lan.h shell/net/pwl.h shell/net/load.h
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ml -0 -s -os -wx -i=$(WATCOM)/h -fo=$@ $<
NET_O := $(patsubst %,$(B)/shell/net/%.o,net nettext cmds logon start load loada lan pwl diag)
$(B)/shell/net/%.o: shell/net/%.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
$(DOS)/NET.EXE: $(NET_O)
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=6144 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file { $(NET_O) }
dos: $(DOS)/NET.EXE
# NETRDR.EXE (shell/net/rdr/): the network redirector for DOS (tests/net/netsrv.sh)
RDR_O := $(patsubst %,$(B)/shell/net/rdr/%.o,rdra main dos smb nb ipx)
$(B)/shell/net/rdr/%.o: shell/net/rdr/%.c shell/net/rdr/rdr.h
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -0 -s -os -zp1 -wx -i=$(WATCOM)/h -fo=$@ $<
$(B)/shell/net/rdr/%.o: shell/net/rdr/%.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
$(DOS)/NETRDR.EXE: $(RDR_O)
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=1024 option map=$(B)/netrdr.map \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file { $(RDR_O) }
dos: $(DOS)/NETRDR.EXE
# NETFULL.EXE: the same with more in it
FULL_O := $(patsubst %,$(B)/shell/net/full/%.o,rdra main dos smb nb ipx full des pipe mail)
$(B)/shell/net/full/%.o: shell/net/rdr/%.c shell/net/rdr/rdr.h
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -0 -s -os -zp1 -wx -dFULL -i=$(WATCOM)/h -fo=$@ $<
$(B)/shell/net/full/%.o: shell/net/rdr/%.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -dFULL -o $@ $<
$(DOS)/NETFULL.EXE: $(FULL_O)
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=1024 option map=$(B)/netfull.map \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file { $(FULL_O) }
dos: $(DOS)/NETFULL.EXE
# DOSST.EXE: the interrupt vectors, memory arena, PIC masks, BIOS data
# and XMS state DOS is left with (tests/dos/dosst.c; tests/dosstrun.sh)
$(B)/tests/dosst.o: tests/dos/dosst.c
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -s -ox -i=$(WATCOM)/h -fo=$@ $<
$(DOS)/DOSST.EXE: $(B)/tests/dosst.o
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file $(B)/tests/dosst.o
# HRD.COM: a DPMI client handing the host bad selectors and string I/O
# addresses (tests/dos/hrd.asm; tests/dpmirun.sh h)
$(DOS)/HRD.COM: tests/dos/hrd.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
# CWDPRB.COM: a box's current directory while others change theirs
# (tests/dos/cwdprb.asm; tests/dpmirun.sh d)
$(DOS)/CWDPRB.COM: tests/dos/cwdprb.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
# VXT.386: the scheduling probe VxD (tests/vxd/vxt.asm)
$(DOS)/VXT.386: tests/vxd/vxt.asm tests/vxd/vxt.lnk
	@mkdir -p $(@D) $(B)/tests
	$(NASM) -f obj -o $(B)/tests/vxt.o tests/vxd/vxt.asm
	$(WLINK) @tests/vxd/vxt.lnk name $@ file $(B)/tests/vxt.o
# VXS.386: the DOS-box probe VxD (tests/vxd/vxs.asm)
$(DOS)/VXS.386: tests/vxd/vxs.asm tests/vxd/vxs.lnk
	@mkdir -p $(@D) $(B)/tests
	$(NASM) -f obj -o $(B)/tests/vxs.o tests/vxd/vxs.asm
	$(NASM) -f obj -DSVCHOOK -o $(B)/tests/vxsh.o tests/vxd/vxs.asm
	$(WLINK) @tests/vxd/vxs.lnk name $(DOS)/VXSH.386 file $(B)/tests/vxsh.o
	$(NASM) -f obj -DSVCHOOK -DPASTE -o $(B)/tests/vxsp.o tests/vxd/vxs.asm
	$(WLINK) @tests/vxd/vxs.lnk name $(DOS)/VXSP.386 file $(B)/tests/vxsp.o
	$(NASM) -f obj -DALLVM -o $(B)/tests/vxss.o tests/vxd/vxs.asm
	$(WLINK) @tests/vxd/vxs.lnk name $(DOS)/VXSS.386 file $(B)/tests/vxss.o
	$(WLINK) @tests/vxd/vxs.lnk name $@ file $(B)/tests/vxs.o
# VXC.386: the protected-mode interrupt probe VxD (tests/vxd/vxc.asm)
$(DOS)/VXC.386: tests/vxd/vxc.asm tests/vxd/vxc.lnk
	@mkdir -p $(@D) $(B)/tests
	$(NASM) -f obj -DUNKNOWN -o $(B)/tests/vxcu.o tests/vxd/vxc.asm
	$(WLINK) @tests/vxd/vxc.lnk name $(DOS)/VXCU.386 file $(B)/tests/vxcu.o
	$(NASM) -f obj -DDOSVM -o $(B)/tests/vxcd.o tests/vxd/vxc.asm
	$(WLINK) @tests/vxd/vxc.lnk name $(DOS)/VXCD.386 file $(B)/tests/vxcd.o
	$(NASM) -f obj -o $(B)/tests/vxc.o tests/vxd/vxc.asm
	$(WLINK) @tests/vxd/vxc.lnk name $@ file $(B)/tests/vxc.o
# SPK.COM: the Virtual Sound Device's DOS-side probe (tests/vsdprobe.sh)
$(DOS)/SPK.COM: tests/dos/spk.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/VX%.COM: tests/dos/vx%.asm tests/dos/dxlib.inc
	@mkdir -p $(@D)
	$(NASM) -f bin -Itests/dos/ -o $@ $<

$(DOS)/POWEROFF.COM: tools/dos/poweroff.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(B)/hdd/MBR.BIN: tools/dos/mbr.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<

# ---- fonts: w16's own raster fonts (fonts/*.txt; ARCHITECTURE.md 6.9) ----
# tools/fontc.py compiles each glyph source into a .FNT and packages them as
# a .FON (a resource-only NE DLL). Module names, descriptions (their
# "FONTRES aspect,logpixelsx,logpixelsy : " prefix), resource IDs and
# version numbers follow Windows 3.1's files; the free text is our own.
FNT     := $(B)/fonts
FONTC   := python3 tools/fontc.py
FONTINFO = --info CompanyName=w16 --info FileVersion=3.10 --info ProductVersion=3.10 \
           --info _version=3.10.0.103 \
           --info "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
           --info ProductName=w16
FONS    := $(FNT)/VGASYS.FON $(FNT)/VGAFIX.FON $(FNT)/VGAOEM.FON $(FNT)/SSERIFE.FON
SSERIFE_SRC := $(foreach p,8 10 12 14 18 24,fonts/sserife$(p).txt)
.PHONY: fonts
fonts: $(FONS)
all: fonts
$(FNT)/VGASYS.FON: fonts/vgasys.txt tools/fontc.py $(VERTEXT)
	@mkdir -p $(@D)
	$(FONTC) fon $@ --module FONTS --desc "FONTRES 100,96,96 : System (w16)" --file-size 7280 $(FONTINFO) \
	    --info "FileDescription=System font (VGA res)" --info InternalName=FONTS \
	    --info OriginalFilename=VGASYS.FON 31=$<
$(FNT)/VGAFIX.FON: fonts/vgafix.txt tools/fontc.py $(VERTEXT)
	@mkdir -p $(@D)
	$(FONTC) fon $@ --module FIXFONTS --desc "FONTRES 100,96,96 : Fixedsys (w16)" --file-size 5360 $(FONTINFO) \
	    --info "FileDescription=Fixedsys font (VGA res)" --info InternalName=FIXFONTS \
	    --info OriginalFilename=VGAFIX.FON 31=$<
$(FNT)/VGAOEM.FON: fonts/vgaoem.txt tools/fontc.py $(VERTEXT)
	@mkdir -p $(@D)
	$(FONTC) fon $@ --module OEMFONTS --desc "FONTRES 100,96,96 : Terminal (US) (w16)" --file-size 5168 $(FONTINFO) \
	    --info "FileDescription=Terminal font, code page 437 (VGA res)" --info InternalName=OEMFONTS \
	    --info OriginalFilename=VGAOEM.FON 30=$<
# the description after the colon is the [fonts] key Control Panel writes
# to WIN.INI, so it is Windows 3.1's
$(FNT)/SSERIFE.FON: $(SSERIFE_SRC) tools/fontc.py $(VERTEXT)
	@mkdir -p $(@D)
	$(FONTC) fon $@ --module SSERIFE \
	    --desc "FONTRES 100,96,96 : MS Sans Serif 8,10,12,14,18,24 (VGA res)" --file-size 64544 $(FONTINFO) \
	    --info "FileDescription=MS Sans Serif font (VGA res)" --info InternalName=SSERIFE \
	    --info OriginalFilename=SSERIFE.FON \
	    84=fonts/sserife8.txt 85=fonts/sserife10.txt 86=fonts/sserife12.txt \
	    87=fonts/sserife14.txt 88=fonts/sserife18.txt 89=fonts/sserife24.txt

# The rest of the VGA set (ARCHITECTURE.md 6.9.2): sources drawn by
# tools/fontgen.py (fonts/skeleton.txt, fonts/tiny.txt) and committed.
# Module names, resource IDs and resource sizes (SizeofResource) are what
# probe FN3 observes on 3.1: SMALLE.FON aligns its resources to 512 bytes,
# two DOSAPP.FON fonts are padded to 3.1's resource lengths. [fonts] keys
# are the descriptions of the WIN.INI ones.
FONS2   := $(FNT)/COURE.FON $(FNT)/SERIFE.FON $(FNT)/SMALLE.FON $(FNT)/SYMBOLE.FON \
           $(FNT)/DOSAPP.FON $(FNT)/EGA80WOA.FON $(FNT)/EGA40WOA.FON \
           $(FNT)/CGA80WOA.FON $(FNT)/CGA40WOA.FON
FONS    += $(FONS2)
fonts: $(FONS2)
comma := ,
# fon-rule FILE, description, file description, extra options, ID=SOURCE...
define fon-rule
$(FNT)/$(1).FON: $(foreach s,$(5),$(word 2,$(subst =, ,$(s)))) tools/fontc.py $(VERTEXT)
	@mkdir -p $$(@D)
	$$(FONTC) fon $$@ --module $(1) --desc "FONTRES 100,96,96 : $(2)" $$(FONTINFO) \
	    --info "FileDescription=$(3)" --info InternalName=$(1) \
	    --info OriginalFilename=$(1).FON $(4) $(5)
endef
# the vector fonts, drawn by tools/vecgen.py from fonts/skeleton.txt: files of
# the sizes of Windows 3.1's, which Control Panel shows
VFONS   := $(FNT)/ROMAN.FON $(FNT)/SCRIPT.FON $(FNT)/MODERN.FON
FONS    += $(VFONS)
fonts: $(VFONS)
define vfon-rule
$(FNT)/$(1).FON: fonts/$(3).txt tools/fontc.py $(VERTEXT)
	@mkdir -p $$(@D)
	$$(FONTC) fon $$@ --module $(1) --desc "FONTRES CONTINUOUSSCALING : $(2) (Plotter)" $$(FONTINFO) \
	    --info "FileDescription=$(2) font (vector)" --info InternalName=$(1) \
	    --info OriginalFilename=$(1).FON --file-size $(4) 1=fonts/$(3).txt
endef
$(eval $(call vfon-rule,ROMAN,Roman,roman,13312))
$(eval $(call vfon-rule,SCRIPT,Script,script,12288))
$(eval $(call vfon-rule,MODERN,Modern,modern,8704))
$(eval $(call fon-rule,COURE,Courier 10$(comma)12$(comma)15 (VGA res),Courier font (VGA res),--file-size 23408,\
    90=fonts/coure10.txt 91=fonts/coure12.txt 92=fonts/coure15.txt))
$(eval $(call fon-rule,SERIFE,MS Serif 8$(comma)10$(comma)12$(comma)14$(comma)18$(comma)24 (VGA res),MS Serif font (VGA res),--file-size 57936,\
    78=fonts/serife8.txt 79=fonts/serife10.txt 80=fonts/serife12.txt \
    81=fonts/serife14.txt 82=fonts/serife18.txt 83=fonts/serife24.txt))
$(eval $(call fon-rule,SMALLE,Small Fonts (VGA res),Small Fonts (VGA res),--shift 9 --file-size 26112,\
    1=fonts/smalle2.txt 2=fonts/smalle3.txt 3=fonts/smalle4.txt 4=fonts/smalle5.txt \
    5=fonts/smalle6.txt 6=fonts/smalle7.txt 7=fonts/serife6.txt 8=fonts/serife7.txt))
$(eval $(call fon-rule,SYMBOLE,Symbol 8$(comma)10$(comma)12$(comma)14$(comma)18$(comma)24 (VGA res),Symbol font (VGA res),--file-size 56336,\
    1=fonts/symbole8.txt 2=fonts/symbole10.txt 3=fonts/symbole12.txt \
    4=fonts/symbole14.txt 5=fonts/symbole18.txt 6=fonts/symbole24.txt))
$(eval $(call fon-rule,DOSAPP,Terminal for DOS windows (w16),DOS window fonts (VGA res),--pad 1=3072 --pad 6=9728 --file-size 36656,\
    1=fonts/dosapp4x6.txt 2=fonts/dosapp5x12.txt 3=fonts/dosapp6x8.txt \
    4=fonts/dosapp7x12.txt 5=fonts/dosapp10x18.txt 6=fonts/dosapp12x16.txt))
$(eval $(call fon-rule,EGA80WOA,Terminal 80 columns (w16),DOS window font 8x12,--file-size 5312,131=fonts/ega80woa.txt))
$(eval $(call fon-rule,EGA40WOA,Terminal 40 columns (w16),DOS window font 16x12,--file-size 8368,130=fonts/ega40woa.txt))
$(eval $(call fon-rule,CGA80WOA,Terminal 80 columns (w16),DOS window font 8x8,--file-size 4304,101=fonts/cga80woa.txt))
$(eval $(call fon-rule,CGA40WOA,Terminal 40 columns (w16),DOS window font 16x8,--file-size 6336,100=fonts/cga40woa.txt))

# ---- shell: PROGMAN.EXE, in two builds from one source tree ----
#   $(DOS)/PROGMAN.EXE    Windows 3.x build (marked 3.0, uses MDI etc.)
#   $(WIN2)/PROGMAN.EXE   Windows 2.x build (W16_WIN2: 8086 code, fixed
#                         segments, no 3.x-only calls; marked 2.0)
WIN2    := $(B)/win2
SHELL_PM2 := $(patsubst $(B)/shell/%,$(B)/shell2/%,$(SHELL_PM))
shell: $(DOS)/PROGMAN.EXE
shell2: $(WIN2)/PROGMAN.EXE

$(B)/shell/start.o: shell/start.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/shell/progman/%.o: shell/progman/%.c shell/progman/progman.h shell/progman/compat2.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(ICONS) &: tools/mkicons.py tools/stockicons.py
	python3 tools/mkicons.py $(B)/shell/res
$(B)/shell/progman/progman.res: shell/progman/progman.rc shell/progman/progman.h $(ICONS)
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/progman -i=$(B)/shell/res \
	    -fo=$@ $<
$(DOS)/PROGMAN.EXE: $(SHELL_PM) $(B)/shell/progman/progman.res shell/progman/progman.lnk
	@mkdir -p $(@D)
	$(WLINK) @shell/progman/progman.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/progman/progman.map \
	    option resource=$(B)/shell/progman/progman.res file { $(SHELL_PM) }

$(B)/shell2/start.o: $(B)/shell/start.o
	@mkdir -p $(@D)
	cp $< $@
$(B)/shell2/progman/%.o: shell/progman/%.c shell/progman/progman.h shell/progman/compat2.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -0 -dW16_WIN2 -fo=$@ $<
$(B)/shell2/progman/progman.res: shell/progman/progman.rc shell/progman/progman.h $(ICONS)
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -dW16_WIN2 -i=$(WATCOM)/h/win -i=shell/progman \
	    -i=$(B)/shell/res -fo=$@ $<
$(WIN2)/PROGMAN.EXE: $(SHELL_PM2) $(B)/shell2/progman/progman.res shell/progman/progman2.lnk \
                     tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/progman/progman2.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell2/progman/progman.map \
	    option resource=$(B)/shell2/progman/progman.res file { $(SHELL_PM2) }
	python3 tools/nemark.py $@ 2.0

# ---- shell: CARDFILE.EXE (shell/cardfile; ARCHITECTURE.md 15), Windows 3.1
# only ----
CF_NAMES := main cards cardwnd crd dialogs filedlg edit print ole help util
SHELL_CF := $(B)/shell/start.o $(CF_NAMES:%=$(B)/shell/cardfile/%.o)
CF_HDRS  := shell/cardfile/cardfile.h
shell: $(DOS)/CARDFILE.EXE
$(B)/shell/cardfile/%.o: shell/cardfile/%.c $(CF_HDRS)
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/res/cardfile.ico: tools/mkcardicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mkcardicon.py $@
$(B)/shell/cardfile/cardfile.res: shell/cardfile/cardfile.rc $(CF_HDRS) $(B)/shell/res/cardfile.ico
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/cardfile -i=$(B)/shell/res -fo=$@ $<
$(DOS)/CARDFILE.EXE: $(SHELL_CF) $(B)/shell/cardfile/cardfile.res shell/cardfile/cardfile.lnk \
                     tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/cardfile/cardfile.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/cardfile/cardfile.map \
	    option resource=$(B)/shell/cardfile/cardfile.res file { $(SHELL_CF) }
	python3 tools/nemark.py $@ 3.10

# ---- shell: CALENDAR.EXE (shell/calendar; ARCHITECTURE.md 15): Windows 3.1's
# Calendar as its behavioural specification describes it ----
CAL_NAMES := main cal intl day month dlgs print
SHELL_CAL := $(B)/shell/start.o $(CAL_NAMES:%=$(B)/shell/calendar/%.o)
CAL_HDRS  := shell/calendar/calendar.h
shell: $(DOS)/CALENDAR.EXE
$(B)/shell/calendar/%.o: shell/calendar/%.c $(CAL_HDRS)
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/res/calendar.ico $(B)/shell/res/calbell.bmp: tools/mkcalendaricon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mkcalendaricon.py $(B)/shell/res/calendar.ico $(B)/shell/res/calbell.bmp
$(B)/shell/calendar/calendar.res: shell/calendar/calendar.rc $(CAL_HDRS) $(B)/shell/res/calendar.ico \
                                  $(B)/shell/res/calbell.bmp
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/calendar -i=$(B)/shell/res -fo=$@ $<
$(DOS)/CALENDAR.EXE: $(SHELL_CAL) $(B)/shell/calendar/calendar.res shell/calendar/calendar.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/calendar/calendar.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/calendar/calendar.map \
	    option resource=$(B)/shell/calendar/calendar.res file { $(SHELL_CAL) }
	python3 tools/nemark.py $@ 3.10

# ---- shell: CALC.EXE (shell/calc; ARCHITECTURE.md 15.3): x87 code with
# emulator fixups (-fpi, WIN87EM) ----
CALC_SRC := main draw engine fmt paste fpu stat clip help
CALC_OBJ := $(B)/shell/start.o $(CALC_SRC:%=$(B)/shell/calc/%.o) $(B)/shell/calc/fixrqq.o
CALC_HDR := shell/calc/calc.h shell/calc/ui.h
shell: $(DOS)/CALC.EXE
$(B)/shell/calc/%.o: shell/calc/%.c $(CALC_HDR)
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fpi -fo=$@ $<
$(B)/shell/calc/fixrqq.o: tests/apps/fixrqq.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/shell/res/calc.ico: tools/mkcalcicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mkcalcicon.py $@
$(B)/shell/calc/calcver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.103 --type 1 \
	    "CompanyName=the w16 contributors" "FileDescription=w16 Calculator" \
	    FileVersion=3.10 InternalName=Calc \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=CALC.EXE ProductName=w16 ProductVersion=3.10
$(B)/shell/calc/calc.res: shell/calc/calc.rc shell/calc/calc.h $(B)/shell/res/calc.ico \
    $(B)/shell/calc/calcver.bin
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/calc -i=$(B)/shell/res -i=$(B)/shell/calc -fo=$@ $<
$(DOS)/CALC.EXE: $(CALC_OBJ) $(B)/shell/calc/calc.res shell/calc/calc.lnk
	@mkdir -p $(@D)
	$(WLINK) @shell/calc/calc.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/calc/calc.map \
	    option resource=$(B)/shell/calc/calc.res file { $(CALC_OBJ) }
# the engine on the host (tools/calchost; tests/calcscenarios.sh)
$(B)/host/calchost: tools/calchost/calchost.c tools/calchost/fpu_host.c shell/calc/engine.c \
                    shell/calc/fmt.c shell/calc/paste.c shell/calc/calc.h shell/calc/accel.h
	@mkdir -p $(@D)
	$(HOSTCC) -O0 -mfpmath=387 -o $@ tools/calchost/calchost.c tools/calchost/fpu_host.c \
	    shell/calc/engine.c shell/calc/fmt.c shell/calc/paste.c

# ---- shell: CLOCK.EXE (shell/clock), Windows 3.1 only ----
CLOCK_OBJ := start main face digital intl fontdlg util
SHELL_CK  := $(B)/shell/start.o $(patsubst %,$(B)/shell/clock/%.o,$(filter-out start,$(CLOCK_OBJ)))
CLOCK_H   := shell/clock/clock.h
shell: $(DOS)/CLOCK.EXE
$(B)/shell/clock/clock.ico: tools/clockicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/clockicon.py $@
$(B)/shell/clock/circle.h: tools/clocktable.py
	@mkdir -p $(@D)
	python3 tools/clocktable.py $@
$(B)/shell/clock/face.o: $(B)/shell/clock/circle.h
$(B)/shell/clock/%.o: shell/clock/%.c $(CLOCK_H)
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -i=$(B)/shell/clock -fo=$@ $<
$(B)/shell/clock/clock.res: shell/clock/clock.rc $(CLOCK_H) $(B)/shell/clock/clock.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/clock -i=$(B)/shell/clock -fo=$@ $<
$(DOS)/CLOCK.EXE: $(SHELL_CK) $(B)/shell/clock/clock.res shell/clock/clock.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/clock/clock.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/clock/clock.map \
	    option resource=$(B)/shell/clock/clock.res file { $(SHELL_CK) }
	python3 tools/nemark.py $@ 3.10

# ---- shell: PRINTMAN.EXE (shell/printman; ARCHITECTURE.md 15.18): Print
# Manager ----
PRINTMAN_OBJ := $(B)/shell/start.o $(B)/shell/printman/main.o $(B)/shell/printman/queue.o \
                $(B)/shell/printman/port.o $(B)/shell/printman/net.o $(B)/gdi/i4.o
shell: $(DOS)/PRINTMAN.EXE
$(B)/shell/printman/printman.ico: tools/printmanicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/printmanicon.py $@
$(B)/shell/printman/%.o: shell/printman/%.c shell/printman/printman.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/printman/printman.res: shell/printman/printman.rc shell/printman/printman.h $(B)/shell/printman/printman.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/printman -i=$(B)/shell/printman -fo=$@ $<
$(DOS)/PRINTMAN.EXE: $(PRINTMAN_OBJ) $(B)/shell/printman/printman.res shell/printman/printman.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/printman/printman.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/printman/printman.map \
	    option resource=$(B)/shell/printman/printman.res file { $(PRINTMAN_OBJ) }
	python3 tools/nemark.py $@ 3.10

# its help file, from a plain text (tools/mkhelp.py, OpenWatcom's whc)
shell: $(DOS)/PRINTMAN.HLP
$(DOS)/PRINTMAN.HLP: shell/printman/help.txt tools/mkhelp.py
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkhelp.py $< $@

# ---- shell: KLONDIKE.EXE (shell/klondike; ARCHITECTURE.md 15.15): w16's
# own patience game, drawn with CARDS.DLL ----
KLONDIKE_OBJ := $(B)/shell/start.o $(B)/shell/klondike/main.o $(B)/shell/klondike/game.o $(B)/gdi/i4.o
shell: $(DOS)/KLONDIKE.EXE
$(B)/shell/klondike/klondike.ico: tools/klondikeicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/klondikeicon.py $@
$(B)/shell/klondike/%.o: shell/klondike/%.c shell/klondike/klondike.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/klondike/klondike.res: shell/klondike/klondike.rc shell/klondike/klondike.h $(B)/shell/klondike/klondike.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/klondike -i=$(B)/shell/klondike -fo=$@ $<
$(DOS)/KLONDIKE.EXE: $(KLONDIKE_OBJ) $(B)/shell/klondike/klondike.res shell/klondike/klondike.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/klondike/klondike.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/klondike/klondike.map \
	    option resource=$(B)/shell/klondike/klondike.res file { $(KLONDIKE_OBJ) }
	python3 tools/nemark.py $@ 3.10

# ---- shell: WINVER.EXE (shell/winver; ARCHITECTURE.md 15.21) ----
shell: $(DOS)/WINVER.EXE
$(B)/shell/winver/%.ico: tools/smallicons.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/smallicons.py $* $@
$(B)/shell/winver/winverver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.103 --type 1 \
	    "CompanyName=the w16 contributors" "FileDescription=w16 Version" \
	    FileVersion=3.10 InternalName=WINVER \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=WINVER.EXE ProductName=w16 ProductVersion=3.10
$(B)/shell/winver/winver.o: shell/winver/winver.c shell/winver/winver.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/winver/winver.res: shell/winver/winver.rc shell/winver/winver.h $(B)/shell/winver/winver.ico $(B)/shell/winver/winverver.bin
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/winver -i=$(B)/shell/winver -fo=$@ $<
$(B)/shell/winver/stub.exe: shell/winver/stub.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/WINVER.EXE: $(B)/shell/start.o $(B)/shell/winver/winver.o $(B)/shell/winver/winver.res shell/winver/winver.lnk $(B)/shell/winver/stub.exe tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/winver/winver.lnk name $@ option stub=$(B)/shell/winver/stub.exe libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/winver/winver.map \
	    option resource=$(B)/shell/winver/winver.res file { $(B)/shell/start.o $(B)/shell/winver/winver.o }
	python3 tools/nemark.py $@ 3.10

# ---- shell: SYSEDIT.EXE (shell/sysedit; ARCHITECTURE.md 15.22) ----
shell: $(DOS)/SYSEDIT.EXE
$(B)/shell/sysedit/%.ico: tools/smallicons.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/smallicons.py $* $@
$(B)/shell/sysedit/syseditver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.103 --type 1 \
	    "CompanyName=the w16 contributors" "FileDescription=w16 System Configuration Editor" \
	    FileVersion=3.10 InternalName=SYSEDIT \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=SYSEDIT.EXE ProductName=w16 ProductVersion=3.10
$(B)/shell/sysedit/sysedit.o: shell/sysedit/sysedit.c shell/sysedit/sysedit.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/sysedit/sysedit.res: shell/sysedit/sysedit.rc shell/sysedit/sysedit.h $(B)/shell/sysedit/sysedit.ico $(B)/shell/sysedit/sheet.ico $(B)/shell/sysedit/syseditver.bin
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/sysedit -i=$(B)/shell/sysedit -fo=$@ $<
$(DOS)/SYSEDIT.EXE: $(B)/shell/start.o $(B)/shell/sysedit/sysedit.o $(B)/shell/sysedit/sysedit.res shell/sysedit/sysedit.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/sysedit/sysedit.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/sysedit/sysedit.map \
	    option resource=$(B)/shell/sysedit/sysedit.res file { $(B)/shell/start.o $(B)/shell/sysedit/sysedit.o }
	python3 tools/nemark.py $@ 3.10

# ---- shell: TELNET.EXE (shell/telnet; ARCHITECTURE.md 15.23) ----
# (not in the install tree: a program of TCP/IP's)
TELNET_OBJ := $(B)/shell/start.o $(B)/shell/telnet/telnet.o $(B)/shell/telnet/term.o
winsock: $(DOS)/TELNET.EXE
$(B)/shell/telnet/%.ico: tools/smallicons.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/smallicons.py $* $@
$(B)/shell/telnet/telnetver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.11.0.160 --type 1 \
	    "CompanyName=the w16 contributors" "FileDescription=w16 Telnet" \
	    FileVersion=3.10 InternalName=TELNET \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=TELNET.EXE ProductName=w16 ProductVersion=3.10
$(B)/shell/telnet/%.o: shell/telnet/%.c shell/telnet/telnet.h shell/telnet/term.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/telnet/telnet.res: shell/telnet/telnet.rc shell/telnet/telnet.h $(B)/shell/telnet/telnet.ico $(B)/shell/telnet/telnetver.bin
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/telnet -i=$(B)/shell/telnet -fo=$@ $<
$(DOS)/TELNET.EXE: $(TELNET_OBJ) $(B)/shell/telnet/telnet.res shell/telnet/telnet.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/telnet/telnet.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/telnet/telnet.map \
	    option resource=$(B)/shell/telnet/telnet.res file { $(TELNET_OBJ) }
	python3 tools/nemark.py $@ 3.10

# ---- shell: FTP.EXE (shell/ftp; ARCHITECTURE.md 15.24) ----
# (not in the install tree: a program of TCP/IP's)
FTP_OBJ := $(B)/shell/start.o $(B)/shell/ftp/ftp.o $(B)/shell/ftp/con.o
winsock: $(DOS)/FTP.EXE
$(B)/shell/ftp/%.ico: tools/smallicons.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/smallicons.py $* $@
$(B)/shell/ftp/ftpver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.11.0.160 --type 1 \
	    "CompanyName=the w16 contributors" "FileDescription=w16 FTP" \
	    FileVersion=3.10 InternalName=FTP \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=FTP.EXE ProductName=w16 ProductVersion=3.10
$(B)/shell/ftp/%.o: shell/ftp/%.c shell/ftp/con.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/ftp/ftp.res: shell/ftp/ftp.rc shell/ftp/con.h $(B)/shell/ftp/ftp.ico $(B)/shell/ftp/ftpver.bin
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/ftp -i=$(B)/shell/ftp -fo=$@ $<
$(DOS)/FTP.EXE: $(FTP_OBJ) $(B)/shell/ftp/ftp.res shell/ftp/ftp.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/ftp/ftp.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/ftp/ftp.map \
	    option resource=$(B)/shell/ftp/ftp.res file { $(FTP_OBJ) }
	python3 tools/nemark.py $@ 3.10

# ---- shell: TCP32UI.DLL (shell/tcp32ui; ARCHITECTURE.md 15.25): TCP/IP's
# settings in WfW's Network Setup. Large model, SS != DS ----
T32_OBJ := $(B)/shell/cpl/libentry.o $(B)/shell/tcp32ui/tcp32ui.o $(B)/shell/tcp32ui/ipedit.o
winsock: $(DOS)/TCP32UI.DLL
$(B)/shell/tcp32ui/%.o: shell/tcp32ui/%.c shell/tcp32ui/tcp32ui.h
	@mkdir -p $(@D)
	$(WCC) -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -i=$(WATCOM)/h -i=$(WATCOM)/h/win -fo=$@ $<
$(B)/shell/tcp32ui/tcp32uiver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.11.0.160 --type 2 \
	    "CompanyName=the w16 contributors" "FileDescription=TCP/IP's settings for Network Setup" \
	    FileVersion=3.11 InternalName=TCP32UI \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=TCP32UI.DLL ProductName=w16 ProductVersion=3.11
$(B)/shell/tcp32ui/tcp32ui.res: shell/tcp32ui/tcp32ui.rc shell/tcp32ui/tcp32ui.h $(B)/shell/tcp32ui/tcp32uiver.bin
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/tcp32ui -i=$(B)/shell/tcp32ui -fo=$@ $<
$(DOS)/TCP32UI.DLL: $(T32_OBJ) $(B)/shell/tcp32ui/tcp32ui.res shell/tcp32ui/tcp32ui.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/tcp32ui/tcp32ui.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/tcp32ui/tcp32ui.map \
	    option resource=$(B)/shell/tcp32ui/tcp32ui.res file { $(T32_OBJ) }
	python3 tools/nemark.py $@ 3.10

# ---- shell: REVERSI.EXE (shell/reversi; ARCHITECTURE.md 15.17), the
# traditional game with w16's own board and computer player ----
REVERSI_OBJ := $(B)/shell/start.o $(B)/shell/reversi/main.o $(B)/shell/reversi/game.o
shell: $(DOS)/REVERSI.EXE
$(B)/shell/reversi/reversi.ico: tools/reversiicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/reversiicon.py $@
$(B)/shell/reversi/%.o: shell/reversi/%.c shell/reversi/reversi.h shell/reversi/game.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/reversi/reversi.res: shell/reversi/reversi.rc shell/reversi/reversi.h $(B)/shell/reversi/reversi.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/reversi -i=$(B)/shell/reversi -fo=$@ $<
$(DOS)/REVERSI.EXE: $(REVERSI_OBJ) $(B)/shell/reversi/reversi.res shell/reversi/reversi.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/reversi/reversi.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/reversi/reversi.map \
	    option resource=$(B)/shell/reversi/reversi.res file { $(REVERSI_OBJ) }
	python3 tools/nemark.py $@ 3.10
# its rules and computer player on the host
reversitest: tests/reversitest.c shell/reversi/game.c shell/reversi/game.h
	@mkdir -p $(B)/tests
	cc -O2 -Wall -o $(B)/tests/reversitest tests/reversitest.c shell/reversi/game.c
	$(B)/tests/reversitest

# ---- shell: WINMINE.EXE (shell/winmine; ARCHITECTURE.md 15.37),
# Minesweeper: Windows 3.1's window, w16's own pictures and help ----
WINMINE_OBJ := $(B)/shell/start.o $(B)/shell/winmine/main.o $(B)/shell/winmine/game.o
shell: $(DOS)/WINMINE.EXE $(DOS)/WINMINE.HLP
$(B)/shell/winmine/winmine.ico: tools/mineart.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mineart.py $(@D)
$(B)/shell/winmine/%.o: shell/winmine/%.c shell/winmine/winmine.h shell/winmine/game.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/winmine/winmine.res: shell/winmine/winmine.rc shell/winmine/winmine.h $(B)/shell/winmine/winmine.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/winmine -i=$(B)/shell/winmine -fo=$@ $<
$(DOS)/WINMINE.EXE: $(WINMINE_OBJ) $(B)/shell/winmine/winmine.res shell/winmine/winmine.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/winmine/winmine.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/winmine/winmine.map \
	    option resource=$(B)/shell/winmine/winmine.res file { $(WINMINE_OBJ) }
	python3 tools/nemark.py $@ 3.10
$(DOS)/WINMINE.HLP: shell/winmine/help.txt tools/mkhelp.py
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkhelp.py $< $@
# its rules on the host
minetest: tests/minetest.c shell/winmine/game.c shell/winmine/game.h
	@mkdir -p $(B)/tests
	$(HOSTCC) -O2 -Wall -Wno-parentheses -o $(B)/tests/minetest tests/minetest.c shell/winmine/game.c
	$(B)/tests/minetest

# ---- shell: TERMINAL.EXE (shell/terminal; ARCHITECTURE.md 15.38) ----
TERMINAL_C := main view comm xfer dlgs print emul proto trm
TERMINAL_OBJ := $(B)/shell/start.o $(TERMINAL_C:%=$(B)/shell/terminal/%.o) $(B)/gdi/i4.o
shell: $(DOS)/TERMINAL.EXE $(DOS)/TERMINAL.HLP
$(B)/shell/terminal/terminal.ico: tools/terminalicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/terminalicon.py $@
$(B)/shell/terminal/%.o: shell/terminal/%.c $(wildcard shell/terminal/*.h)
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/terminal/terminal.res: shell/terminal/terminal.rc shell/terminal/terminal.h $(B)/shell/terminal/terminal.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/terminal -i=$(B)/shell/terminal -fo=$@ $<
$(DOS)/TERMINAL.EXE: $(TERMINAL_OBJ) $(B)/shell/terminal/terminal.res shell/terminal/terminal.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/terminal/terminal.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/terminal/terminal.map \
	    option resource=$(B)/shell/terminal/terminal.res file { $(TERMINAL_OBJ) }
	python3 tools/nemark.py $@ 3.10
$(DOS)/TERMINAL.HLP: shell/terminal/help.txt tools/mkhelp.py
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkhelp.py $< $@
# Terminal's parts without Windows, on the host (tests/termtest.c): the
# screen, the transfers recorded from Windows 3.1's and our two ends
TERMTEST := $(HOSTCC) -O2 -Wall -Wno-parentheses -DTERM_HOST
proto_end = -Dpx=$(1)_px $(foreach f,begin step cancel send read write,-Dpx_$(f)=$(1)_$(f))
$(B)/tests/termtest: tests/termtest.c $(wildcard shell/terminal/emul.[ch] shell/terminal/proto.[ch] shell/terminal/trm.[ch])
	@mkdir -p $(@D)
	$(TERMTEST) $(call proto_end,a) -c -o $(B)/tests/proto_a.o shell/terminal/proto.c
	$(TERMTEST) $(call proto_end,b) -c -o $(B)/tests/proto_b.o shell/terminal/proto.c
	$(TERMTEST) -o $@ tests/termtest.c shell/terminal/emul.c shell/terminal/trm.c $(B)/tests/proto_a.o $(B)/tests/proto_b.o
termtest: termtest-emul termtest-xfer termtest-noise termtest-loop termtest-trm
termtest-emul termtest-xfer: termtest-%: $(B)/tests/termtest
	$< $* tests/scripts/terminal/$*.txt
termtest-noise termtest-loop termtest-trm: termtest-%: $(B)/tests/termtest
	$< $*

# ---- shell: CHARMAP.EXE (shell/charmap; ARCHITECTURE.md 15.16), the
# Character Map: Windows 3.1's window and behaviour, w16's own icon, the
# TrueType mark from COMMDLG's art ----
CHARMAP_OBJ := $(B)/shell/start.o $(B)/shell/charmap/charmap.o $(B)/shell/charmap/grid.o
shell: $(DOS)/CHARMAP.EXE
$(B)/shell/charmap/charmap.ico: tools/charmapicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/charmapicon.py $@
$(B)/shell/charmap/%.o: shell/charmap/%.c shell/charmap/charmap.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/charmap/charmap.res: shell/charmap/charmap.rc shell/charmap/charmap.h $(B)/shell/charmap/charmap.ico $(B)/commdlg/art/drives.bmp
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/charmap -i=$(B)/shell/charmap -i=$(B)/commdlg/art -fo=$@ $<
$(DOS)/CHARMAP.EXE: $(CHARMAP_OBJ) $(B)/shell/charmap/charmap.res shell/charmap/charmap.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/charmap/charmap.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/charmap/charmap.map \
	    option resource=$(B)/shell/charmap/charmap.res file { $(CHARMAP_OBJ) }
	python3 tools/nemark.py $@ 3.10

# ---- shell: CLIPBRD.EXE, the Clipboard Viewer (shell/clipbrd) ----
CLIPBRD_SRC := main render clp clpdata
CLIPBRD_OBJ := $(B)/shell/start.o $(CLIPBRD_SRC:%=$(B)/shell/clipbrd/%.o)
shell: $(DOS)/CLIPBRD.EXE
$(B)/shell/clipbrd/clipbrd.ico: tools/mkclipicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mkclipicon.py $@
$(B)/shell/clipbrd/clipbrdver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.103 --type 1 \
	    "CompanyName=the w16 contributors" "FileDescription=w16 Clipboard Viewer" \
	    FileVersion=3.10 InternalName=Clipbrd \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=CLIPBRD.EXE ProductName=w16 ProductVersion=3.10
$(B)/shell/clipbrd/%.o: shell/clipbrd/%.c shell/clipbrd/clipbrd.h shell/clipbrd/clpdata.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/clipbrd/clipbrd.res: shell/clipbrd/clipbrd.rc shell/clipbrd/clipbrd.h \
    $(B)/shell/clipbrd/clipbrd.ico $(B)/shell/clipbrd/clipbrdver.bin
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/clipbrd -i=$(B)/shell/clipbrd -fo=$@ $<
$(DOS)/CLIPBRD.EXE: $(CLIPBRD_OBJ) $(B)/shell/clipbrd/clipbrd.res shell/clipbrd/clipbrd.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/clipbrd/clipbrd.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/clipbrd/clipbrd.map \
	    option resource=$(B)/shell/clipbrd/clipbrd.res file { $(CLIPBRD_OBJ) }
	python3 tools/nemark.py $@ 3.10

# ---- shell: CLIPSRV.EXE, the ClipBook Server of Windows for Workgroups
# (shell/clipsrv; ARCHITECTURE.md 15.19) ----
CLIPSRV_OBJ := $(B)/shell/start.o $(B)/shell/clipsrv/clipsrv.o $(B)/shell/clipbrd/clpdata.o
shell: $(DOS)/CLIPSRV.EXE
$(B)/shell/clipsrv/clipsrv.o: shell/clipsrv/clipsrv.c shell/clipbrd/clpdata.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -i=shell/clipbrd -fo=$@ $<
$(DOS)/CLIPSRV.EXE: $(CLIPSRV_OBJ) shell/clipsrv/clipsrv.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/clipsrv/clipsrv.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/clipsrv/clipsrv.map file { $(CLIPSRV_OBJ) }
	python3 tools/nemark.py $@ 3.10

# ---- shell: WINSETUP.EXE, w16's Setup (shell/winsetup; ARCHITECTURE.md
# 15.20) ----
WINSETUP_SRC := main inf copy settings progdde dosini
WINSETUP_OBJ := $(B)/shell/start.o $(WINSETUP_SRC:%=$(B)/shell/winsetup/%.o)
shell: $(DOS)/WINSETUP.EXE
$(B)/shell/winsetup/winsetup.ico: tools/setupicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/setupicon.py $@
$(B)/shell/winsetup/%.o: shell/winsetup/%.c shell/winsetup/winsetup.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/winsetup/winsetup.res: shell/winsetup/winsetup.rc shell/winsetup/winsetup.h $(B)/shell/winsetup/winsetup.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/winsetup -i=$(B)/shell/winsetup -fo=$@ $<
$(DOS)/WINSETUP.EXE: $(WINSETUP_OBJ) $(B)/shell/winsetup/winsetup.res shell/winsetup/winsetup.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/winsetup/winsetup.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/winsetup/winsetup.map \
	    option resource=$(B)/shell/winsetup/winsetup.res file { $(WINSETUP_OBJ) }
	python3 tools/nemark.py $@ 3.10

# ---- shell: screen savers (shell/scrnsave; ARCHITECTURE.md 15.8): the
# library (scrnsave.c, pwenc.c, scrnsave.dlg) linked into each saver ----
SCRNSAVE_O := $(B)/shell/start.o $(B)/shell/write/i4.o $(B)/shell/scrnsave/scrnsave.o $(B)/shell/scrnsave/pwenc.o
SCRNSAVE_H := shell/scrnsave/scrnsave.h
SAVERS     := SSSTARS SSFLYWIN SSMARQUE SSMYST SCRNSAVE
shell: $(SAVERS:%=$(DOS)/%.SCR)
$(B)/shell/scrnsave/%.o: shell/scrnsave/%.c $(SCRNSAVE_H) $(wildcard shell/scrnsave/ss*.h)
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/scrnsave/ssstars.ico: tools/starsicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/starsicon.py $@
$(B)/shell/scrnsave/%.res: shell/scrnsave/%.rc shell/scrnsave/scrnsave.dlg $(SCRNSAVE_H) \
                           shell/scrnsave/%.h $(B)/shell/scrnsave/%.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/scrnsave -i=$(B)/shell/scrnsave -fo=$@ $<
$(B)/shell/scrnsave/ssflywin.ico $(B)/shell/scrnsave/ssmarque.ico $(B)/shell/scrnsave/ssmyst.ico: \
        $(B)/shell/scrnsave/ss%.ico: tools/savericons.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/savericons.py $* $@
# (the colour lists: Marquee and Mystify)
$(DOS)/SSMARQUE.SCR $(DOS)/SSMYST.SCR: SAVER_X := $(B)/shell/scrnsave/sscolor.o
$(DOS)/SSMARQUE.SCR $(DOS)/SSMYST.SCR: $(B)/shell/scrnsave/sscolor.o
define saver
$(DOS)/$(1).SCR: $(SCRNSAVE_O) $(B)/shell/scrnsave/$(2).o $(B)/shell/scrnsave/$(2).res \
                 shell/scrnsave/$(2).lnk tools/nemark.py
	@mkdir -p $$(@D)
	$(WLINK) @shell/scrnsave/$(2).lnk name $$@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/scrnsave/$(2).map \
	    option resource=$(B)/shell/scrnsave/$(2).res \
	    file { $(SCRNSAVE_O) $(B)/shell/scrnsave/$(2).o $$(SAVER_X) }
	python3 tools/nemark.py $$@ 3.10
endef
$(eval $(call saver,SSSTARS,ssstars))
$(eval $(call saver,SSFLYWIN,ssflywin))
$(eval $(call saver,SSMARQUE,ssmarque))
$(eval $(call saver,SSMYST,ssmyst))
# SCRNSAVE.SCR, Blank Screen: not on the library
$(B)/shell/scrnsave/blank.o: shell/scrnsave/blank.h
$(B)/shell/scrnsave/blank.res: shell/scrnsave/blank.rc shell/scrnsave/blank.h
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/scrnsave -fo=$@ $<
$(DOS)/SCRNSAVE.SCR: $(B)/shell/start.o $(B)/shell/scrnsave/blank.o $(B)/shell/scrnsave/blank.res \
                     shell/scrnsave/blank.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/scrnsave/blank.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/scrnsave/blank.map option resource=$(B)/shell/scrnsave/blank.res \
	    file { $(B)/shell/start.o $(B)/shell/scrnsave/blank.o }
	python3 tools/nemark.py $@ 3.10

# the password encoding on the host against 3.1's observed passwords
# (tests/scripts/ss/pwtest.py, make test)
$(B)/host/pwtest: tests/scripts/ss/pwtest.c shell/scrnsave/pwenc.c
	@mkdir -p $(@D)
	$(HOSTCC) -O1 -o $@ tests/scripts/ss/pwtest.c shell/scrnsave/pwenc.c

# ---- shell: TASKMAN.EXE, the Task List (shell/taskman; ARCHITECTURE.md 15.5) ----
SHELL_TM := $(B)/shell/start.o $(B)/shell/taskman/taskman.o
shell: $(DOS)/TASKMAN.EXE
$(B)/shell/taskman/taskman.o: shell/taskman/taskman.c shell/taskman/taskman.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/taskman/taskman.res: shell/taskman/taskman.rc shell/taskman/taskman.h
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/taskman -fo=$@ $<
$(DOS)/TASKMAN.EXE: $(SHELL_TM) $(B)/shell/taskman/taskman.res shell/taskman/taskman.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/taskman/taskman.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/taskman/taskman.map \
	    option resource=$(B)/shell/taskman/taskman.res file { $(SHELL_TM) }
	python3 tools/nemark.py $@ 3.10

# ---- shell: WRITE.EXE (shell/write/; ARCHITECTURE.md 15.6), Windows 3.1
# only ----
WR_C     := main doc wrifile view cmds pict ole print hdrftr util ruler
SHELL_WR := $(B)/shell/start.o $(B)/shell/write/i4.o $(WR_C:%=$(B)/shell/write/%.o)
shell: $(DOS)/WRITE.EXE
$(B)/shell/write/%.o: shell/write/%.c shell/write/write.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/write/i4.o: shell/write/i4.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/shell/write/write.ico: tools/mkwriteicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mkwriteicon.py $@
$(B)/shell/write/rbuttons.bmp: tools/mkwriteruler.py
	@mkdir -p $(@D)
	python3 tools/mkwriteruler.py buttons $@
$(B)/shell/write/rmarks.bmp: tools/mkwriteruler.py
	@mkdir -p $(@D)
	python3 tools/mkwriteruler.py marks $@
$(B)/shell/write/write.res: shell/write/write.rc shell/write/write.h $(B)/shell/write/write.ico \
    $(B)/shell/write/rbuttons.bmp $(B)/shell/write/rmarks.bmp
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/write -i=$(B)/shell/write -fo=$@ $<
$(DOS)/WRITE.EXE: $(SHELL_WR) $(B)/shell/write/write.res shell/write/write.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/write/write.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/write/write.map \
	    option resource=$(B)/shell/write/write.res file { $(SHELL_WR) }
	python3 tools/nemark.py $@ 3.10

# ---- shell: WINFILE.EXE (shell/winfile/; ARCHITECTURE.md 15.7), Windows
# 3.1 only ----
WF_C     := main ini treewin drives tree dir dialogs fileops assoc search dnd disk ext bitmap util \
            bars net netbox lfn version undel
SHELL_WF := $(B)/shell/start.o $(B)/shell/winfile/dosfn.o $(WF_C:%=$(B)/shell/winfile/%.o)
shell: $(DOS)/WINFILE.EXE
$(B)/shell/winfile/%.o: shell/winfile/%.c shell/winfile/winfile.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/winfile/dosfn.o: shell/winfile/dosfn.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/shell/winfile/winfile.ico: tools/mkwfileicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mkwfileicon.py $(@D)
$(B)/shell/winfile/wfstrip.bmp: tools/mkwfbmp.py
	@mkdir -p $(@D)
	python3 tools/mkwfbmp.py $@
$(B)/shell/winfile/wftools.bmp: tools/mkwftool.py
	@mkdir -p $(@D)
	python3 tools/mkwftool.py $@
$(B)/shell/winfile/winfile.res: shell/winfile/winfile.rc shell/winfile/winfile.h \
    $(B)/shell/winfile/winfile.ico $(B)/shell/winfile/wfstrip.bmp $(B)/shell/winfile/wftools.bmp tools/mkwfileicon.py
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/winfile -i=$(B)/shell/winfile -fo=$@ $<
$(DOS)/WINFILE.EXE: $(SHELL_WF) $(B)/shell/winfile/winfile.res shell/winfile/winfile.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/winfile/winfile.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/winfile/winfile.map \
	    option resource=$(B)/shell/winfile/winfile.res file { $(SHELL_WF) }
	python3 tools/nemark.py $@ 3.10
# ---- shell: REGEDIT.EXE, the Registration Info Editor (shell/regedit/;
# ARCHITECTURE.md 15.8), Windows 3.1 only ----
RE_C     := main basic advanced reg regfile newstyle
SHELL_RE := $(B)/shell/start.o $(RE_C:%=$(B)/shell/regedit/%.o)
shell: $(DOS)/REGEDIT.EXE
$(B)/shell/regedit/%.o: shell/regedit/%.c shell/regedit/regedit.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/regedit/regedit.ico: tools/mkregicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mkregicon.py $@
$(B)/shell/regedit/regedit.res: shell/regedit/regedit.rc shell/regedit/regedit.h $(B)/shell/regedit/regedit.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/regedit -i=$(B)/shell/regedit -fo=$@ $<
$(DOS)/REGEDIT.EXE: $(SHELL_RE) $(B)/shell/regedit/regedit.res shell/regedit/regedit.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/regedit/regedit.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/regedit/regedit.map \
	    option resource=$(B)/shell/regedit/regedit.res file { $(SHELL_RE) }
	python3 tools/nemark.py $@ 3.10
# ---- shell: PIFEDIT.EXE, the PIF Editor (shell/pifedit/; ARCHITECTURE.md
# 15.11) ----
PE_C     := main dlg pif hotkey
SHELL_PE := $(B)/shell/start.o $(PE_C:%=$(B)/shell/pifedit/%.o)
shell: $(DOS)/PIFEDIT.EXE
$(B)/shell/pifedit/%.o: shell/pifedit/%.c shell/pifedit/pifedit.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/pifedit/pifedit.ico: tools/mkpificon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mkpificon.py $@
$(B)/shell/pifedit/pifedit.res: shell/pifedit/pifedit.rc shell/pifedit/pifedit.h $(B)/shell/pifedit/pifedit.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/pifedit -i=$(B)/shell/pifedit -fo=$@ $<
$(DOS)/PIFEDIT.EXE: $(SHELL_PE) $(B)/shell/pifedit/pifedit.res shell/pifedit/pifedit.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/pifedit/pifedit.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/pifedit/pifedit.map \
	    option resource=$(B)/shell/pifedit/pifedit.res file { $(SHELL_PE) }
	python3 tools/nemark.py $@ 3.10
# ---- shell: VMTASK.EXE, the VM Task Manager (shell/vmtask/; a w16
# extension, ARCHITECTURE.md 15.12; its device is VMTASK.386) ----
SHELL_VT := $(B)/shell/start.o $(B)/shell/vmtask/vmtask.o $(B)/shell/vmtask/vmtaskhk.o
shell: $(DOS)/VMTASK.EXE
$(B)/shell/vmtask/vmtask.o: shell/vmtask/vmtask.c shell/vmtask/vmtask.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/vmtask/vmtaskhk.o: shell/vmtask/vmtaskhk.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/shell/vmtask/vmtask.ico: tools/mkvmticon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mkvmticon.py $@
$(B)/shell/vmtask/vmtask.res: shell/vmtask/vmtask.rc shell/vmtask/vmtask.h $(B)/shell/vmtask/vmtask.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/vmtask -i=$(B)/shell/vmtask -fo=$@ $<
$(DOS)/VMTASK.EXE: $(SHELL_VT) $(B)/shell/vmtask/vmtask.res shell/vmtask/vmtask.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/vmtask/vmtask.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/vmtask/vmtask.map \
	    option resource=$(B)/shell/vmtask/vmtask.res file { $(SHELL_VT) }
	python3 tools/nemark.py $@ 3.10
# ---- shell: WINHELP.EXE, Windows Help (shell/winhelp/; ARCHITECTURE.md
# 15.10) ----
WH_C     := main view api search macro pict marks hfs hlpio hlp para
SHELL_WH := $(B)/shell/start.o $(B)/shell/write/i4.o $(WH_C:%=$(B)/shell/winhelp/%.o)
SHELL_WH += $(B)/shell/winhelp/callr.o
shell: $(DOS)/WINHELP.EXE
$(B)/shell/winhelp/%.o: shell/winhelp/%.c shell/winhelp/winhelp.h shell/winhelp/hlp.h shell/winhelp/para.h shell/winhelp/hfs.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/winhelp/callr.o: shell/winhelp/callr.asm
	mkdir -p $(@D) && $(NASM) $(NFLAGS) -o $@ shell/winhelp/callr.asm
$(B)/shell/winhelp/winhelp.ico: tools/mkhelpart.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mkhelpart.py $(@D)
$(B)/shell/winhelp/hand.cur $(B)/shell/winhelp/logo.bmp $(B)/shell/winhelp/annot.bmp: $(B)/shell/winhelp/winhelp.ico
$(B)/shell/winhelp/winhelp.res: shell/winhelp/winhelp.rc shell/winhelp/winhelp.h $(B)/shell/winhelp/winhelp.ico \
    $(B)/shell/winhelp/hand.cur $(B)/shell/winhelp/logo.bmp $(B)/shell/winhelp/annot.bmp
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/winhelp -i=$(B)/shell/winhelp -fo=$@ $<
$(DOS)/WINHELP.EXE: $(SHELL_WH) $(B)/shell/winhelp/winhelp.res shell/winhelp/winhelp.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/winhelp/winhelp.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/winhelp/winhelp.map \
	    option resource=$(B)/shell/winhelp/winhelp.res file { $(SHELL_WH) }
	python3 tools/nemark.py $@ 3.10
# hlpdump: the .HLP reader on the build host (tests/winhelp/hlpdump.c);
# make test's tests/winhelp/hlpcheck.sh runs it and hfstest, made with it
$(B)/hlpdump: tests/winhelp/hlpdump.c shell/winhelp/hlp.c shell/winhelp/para.c shell/winhelp/hlp.h shell/winhelp/para.h | $(B)/hfstest
	@mkdir -p $(@D)
	$(HOSTCC) -O1 -Wall -DHLP_HOST -Ishell/winhelp -o $@ tests/winhelp/hlpdump.c shell/winhelp/hlp.c shell/winhelp/para.c
# hfstest: the bookmark and annotation file writer on the build host
# (tests/winhelp/hfstest.c)
$(B)/hfstest: tests/winhelp/hfstest.c shell/winhelp/hfs.c shell/winhelp/hlp.c shell/winhelp/hfs.h shell/winhelp/hlp.h
	@mkdir -p $(@D)
	$(HOSTCC) -O1 -Wall -DHLP_HOST -Ishell/winhelp -o $@ tests/winhelp/hfstest.c shell/winhelp/hfs.c shell/winhelp/hlp.c
# WRMET.EXE: probe WR9, the font metrics Write's layout depends on
dos: $(DOS)/WRMET.EXE
$(DOS)/WRMET.EXE: $(B)/tests/start.o $(B)/tests/wrmet.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/wrmet.map file { $(B)/tests/start.o $(B)/tests/wrmet.o }


# TTVIEW.EXE: a TrueType viewer for Windows 2.x and later that rasterises
# with gdi/ttf/ttfx.c itself (tests/apps/ttview.c; tests/ttview.sh): 80286
# code, no floating point (tests/ttf/cpu286.sh checks the objects), fixed
# segments, marked 2.0 and, in the NE other-flags byte, 02h: a 2.x program
# that runs in protected mode (SDK vol. 4, the NE header; without it 3.1
# would not start it as the shell)
TTV_O := $(B)/ttview/ttview.o $(B)/ttview/ttvpage.o $(B)/ttview/ttfx.o $(B)/ttview/ttfhint.o \
         $(B)/ttview/ttfbc.o
dos: $(DOS)/TTVIEW.EXE
$(B)/ttview/%.o: tests/apps/%.c tests/apps/ttvpage.h gdi/ttf/ttfx.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/ttview/ttfx.o: gdi/ttf/ttfx.c gdi/ttf/ttfx.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/ttview/ttfhint.o: gdi/ttf/ttfhint.c gdi/ttf/ttfx.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/ttview/ttfbc.o: gdi/ttf/ttfbc.c gdi/ttf/ttfbc.h gdi/ttf/ttfx.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/ttview/ttview.res: tests/apps/ttview.rc
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=$@ $<
$(DOS)/TTVIEW.EXE: $(B)/shell/start.o $(B)/shell/write/i4.o $(TTV_O) $(B)/ttview/ttview.res \
                   tests/apps/ttview.lnk tools/nemark.py tests/ttf/cpu286.sh
	@mkdir -p $(@D)
	tests/ttf/cpu286.sh $(TTV_O) $(B)/shell/start.o $(B)/shell/write/i4.o
	$(WLINK) @tests/apps/ttview.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/ttview/ttview.map option resource=$(B)/ttview/ttview.res \
	    file { $(B)/shell/start.o $(B)/shell/write/i4.o $(TTV_O) }
	python3 tools/nemark.py $@ 2.0 0202 02
# ... and the same page drawn on the host, to compare with (tests/ttview.sh)
$(B)/host/ttvhost: tests/ttf/ttvhost.c tests/apps/ttvpage.c tests/apps/ttvpage.h gdi/ttf/ttfx.c gdi/ttf/ttfx.h \
                  gdi/ttf/ttfhint.c gdi/ttf/ttfbc.c gdi/ttf/ttfbc.h
	@mkdir -p $(@D)
	$(HOSTCC) -O2 -o $@ tests/ttf/ttvhost.c tests/apps/ttvpage.c gdi/ttf/ttfx.c gdi/ttf/ttfhint.c gdi/ttf/ttfbc.c

# the fixed-point TrueType code (gdi/ttf/ttfx.c) against the floating-point
# stb_truetype it was adapted from, on the host (tests/ttf/ttfxtest.c)
$(B)/host/ttfxtest: tests/ttf/ttfxtest.c tests/ttf/ref.c tests/ttf/ref.h gdi/ttf/ttfx.c gdi/ttf/ttfx.h \
                    gdi/ttf/ttfhint.c gdi/ttf/ttfbc.c gdi/ttf/ttfbc.h gdi/ttf/stb_truetype.h
	@mkdir -p $(@D)
	$(HOSTCC) -O2 -o $@ tests/ttf/ttfxtest.c tests/ttf/ref.c gdi/ttf/ttfx.c gdi/ttf/ttfhint.c gdi/ttf/ttfbc.c -lm

# a glyph or a line printed as text, with the font's instructions, the
# autohinter or neither (tests/ttf/ttbcshow.c; -DBC_TRACE traces them)
$(B)/host/ttbcshow: tests/ttf/ttbcshow.c gdi/ttf/ttfx.c gdi/ttf/ttfx.h gdi/ttf/ttfhint.c gdi/ttf/ttfbc.c \
                    gdi/ttf/ttfbc.h
	@mkdir -p $(@D)
	$(HOSTCC) -O2 -o $@ tests/ttf/ttbcshow.c gdi/ttf/ttfx.c gdi/ttf/ttfhint.c gdi/ttf/ttfbc.c

# the bytecode interpreter (gdi/ttf/ttfbc.c), instruction by instruction
$(B)/host/ttfbctest: tests/ttf/ttfbctest.c gdi/ttf/ttfx.c gdi/ttf/ttfx.h gdi/ttf/ttfhint.c gdi/ttf/ttfbc.c \
                     gdi/ttf/ttfbc.h
	@mkdir -p $(@D)
	$(HOSTCC) -O2 -o $@ tests/ttf/ttfbctest.c gdi/ttf/ttfx.c gdi/ttf/ttfhint.c gdi/ttf/ttfbc.c

# 386 instructions in what Standard mode runs on an 80286 (tools/cpucheck.py,
# allowed ranges in tools/cpucheck.allow): KRNL286, DOSX, WIN.COM, the task
# switchers and everything Standard mode loads; and the NASM sources of all
# of them ("cpu 286" before their code). KRNL386, WIN386 and its VxDs,
# VGA.3GR and WINOA386 run on a 386 only. WIN.COM (WIN.CNF, win/win.asm)
# must run on an 8086 too (-8: no 80186 or 80286 instruction either).
CPU286 := KRNL286.EXE DOSX.EXE WIN.CNF WSWAP.EXE DSWAP.EXE USER.EXE GDI.EXE SYSTEM.DRV \
          KEYBOARD.DRV MOUSE.DRV VGA.DRV COMM.DRV TIMER.DRV MMSOUND.DRV SB16.DRV ADLIB.DRV \
          VGACOLOR.2GR WIN87EM.DLL COMMDLG.DLL COMMCTRL.DLL SHELL.DLL DDEML.DLL LZEXPAND.DLL VER.DLL \
          TOOLHELP.DLL MMSYSTEM.DLL MMTASK.TSK OLECLI.DLL OLESVR.DLL MAIN.CPL CPWIN386.CPL \
          WINOLDAP.MOD PROGMAN.EXE NOTEPAD.EXE CALC.EXE CLOCK.EXE CLIPBRD.EXE CARDFILE.EXE CONTROL.EXE \
          PIFEDIT.EXE REGEDIT.EXE TASKMAN.EXE VMTASK.EXE WINFILE.EXE WINHELP.EXE WRITE.EXE \
          SSSTARS.SCR MCIWAVE.DRV MCISEQ.DRV MPLAYER.EXE PACKAGER.EXE TK6.EXE TK8.EXE TK9.EXE
CPU286ASM = $(filter-out kernel/k386.asm kernel/kpad.asm drivers/grabber/vga3gr/%, \
            $(shell find kernel dosx win win87em user gdi drivers shell ole swap winoldap -name '*.asm'))
.PHONY: cpucheck
cpucheck: $(CPU286:%=$(DOS)/%)
	python3 tools/cpucheck.py -m $(B) -8 WIN.CNF -8 win.asm $^ $(CPU286ASM)

# (sdl12-compat 1.2.78 crashes DOSBox: the older library, tests/xvfb.sh)
ifneq ($(wildcard .tools/sdl12/lib),)
test: export LD_LIBRARY_PATH := $(CURDIR)/.tools/sdl12/lib$(if $(LD_LIBRARY_PATH),:$(LD_LIBRARY_PATH))
endif
test: dos fonts grpcheck cpucheck minetest termtest cfbtest $(B)/host/pwtest $(B)/hlpdump $(B)/host/ttfxtest $(B)/host/ttfbctest $(B)/host/ttvhost
	python3 tests/scripts/ss/pwtest.py $(B)/host/pwtest
	$(B)/host/ttfxtest tests/fixtures/fonts/LiberationSans-Regular.ttf
	$(B)/host/ttfbctest
	tests/termtest.sh
	$(B)/host/ttvhost -2 tests/fixtures/fonts/LiberationSans-Regular.ttf $(B)/host/libspec.pg > /dev/null
	python3 tests/ttf/ttvspec.py tests/fixtures/fonts/LiberationSans-Regular.ttf $(B)/host/libspec.pg \
	    tests/fixtures/fonts/LiberationSans-win31.scr 85
	WATCOM=$(WATCOM) tests/winhelp/hlpcheck.sh $(B)/hlpdump $(B)/hfstest
	python3 tools/castcheck.py $$(find user gdi kernel shell win386 win87em winoldap drivers -name '*.c')
	python3 tools/cases.py --check
	WATCOM=$(WATCOM) python3 tools/irqcheck.py $(DOS)/USER.EXE $(B)/user/user.map $(USER_OBJ) $(B)/user/stubs.o
	python3 tools/irqcheck.py --fixed $(DOS)/SYSTEM.DRV $(DOS)/KEYBOARD.DRV $(DOS)/MOUSE.DRV $(DOS)/COMM.DRV $(DOS)/VGA.DRV $(DOS)/MMSOUND.DRV \
	    $(DOS)/SB16.DRV
	RUNTESTS_DPMI="hdpmi dosx" RUNTESTS_KERNEL="$${RUNTESTS_KERNEL:-KRNL286 KRNL386}" tests/run-tests.sh

# boot real Windows 3.1 on w16's parts and compare each screen with the
# reference (tests/boottest.sh); run after every merge: make test does not
# boot Windows
boot-test: dos install-tree win386
	tests/boottest.sh
.PHONY: boot-test

# what the build makes, by name: build/ also holds what no build brings back
# (recorded reference results, test results, disk images, releases). A new
# directory under build/ that a rule here fills is added to the list.
CLEAN := boot cards comm commctrl commdlg ddeml dos drv fonts gdi grab3 hdd \
         host kernel kernel386 keyboard kpad lzexpand mciseq mciwave mmsystem \
         mouse ole olesvr pbrush prn pscript sb16 shell shell2 shelldll sound \
         svga system tests timer toolhelp ttfonts ttview user ver vga w16 win2 \
         win32s win32s16 win386 win87em winoa386 winoldap winsock \
         hfstest hlpdump w16ver.h vertext.txt
clean:
	rm -rf $(addprefix $(B)/,$(CLEAN))

# ---- GD1, GD2: logging stand-ins for GDI's interfaces (tests/gdi; probes,
# not in make test; ARCHITECTURE.md 11). GD1.DRV is a DISPLAY driver that
# records every call and forwards it to VGA.DRV renamed VGAREAL
# (tests/gdi/gdtrace.sh makes that copy in a scratch install).
gdprobes: $(DOS)/GD1.DRV
$(B)/gdi/gd1stubs.asm $(B)/gdi/gd1.lnk &: tests/gdi/display.spec tools/mkgdlog.py
	@mkdir -p $(@D)
	python3 tools/mkgdlog.py tests/gdi/display.spec VGAREAL $(B)/gdi/gd1stubs.asm \
	    $(B)/gdi/gd1.lnk DISPLAY 'DISPLAY : 100, 96, 96 : VGA Color Display'
$(B)/gdi/gd1stubs.o: $(B)/gdi/gd1stubs.asm tests/gdi/gdlog.inc
	$(NASM) $(NFLAGS) -Itests/gdi/ -o $@ $<
# CURREC.DRV: a DISPLAY stand-in that only counts the calls and records
# the cursor ones with their time and caller (tests/gdi/currec.asm,
# tests/currec.sh; mouse trails, drivers/vga/README.md)
vgaprobes: $(DOS)/CURREC.DRV
dos: $(DOS)/CURREC.DRV
# CR1.EXE: the cursor calls CURREC.DRV recorded, under real motion
# (tests/apps/cr1.c, tests/currec.sh)
$(DOS)/CR1.EXE: $(B)/tests/start.o $(B)/tests/cr1.o tests/apps/app.lnk tests/apps/md1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/md1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/cr1.map file { $(B)/tests/start.o $(B)/tests/cr1.o }
dos: $(DOS)/CR1.EXE
$(B)/gdi/crstubs.asm $(B)/gdi/currec.lnk &: tests/gdi/currec.spec tools/mkgdlog.py
	@mkdir -p $(@D)
	python3 tools/mkgdlog.py tests/gdi/currec.spec VGAREAL $(B)/gdi/crstubs.asm \
	    $(B)/gdi/currec.lnk DISPLAY 'DISPLAY : 100, 96, 96 : VGA Color Display'
	printf 'import __0040H KERNEL.193\nexport CURREC_INFO.900\nexport CURREC_RESET.901\n' >> $(B)/gdi/currec.lnk
$(B)/gdi/crstubs.o: $(B)/gdi/crstubs.asm tests/gdi/gdlog.inc
	$(NASM) $(NFLAGS) -Itests/gdi/ -o $@ $<
$(B)/gdi/currec.o: tests/gdi/currec.asm tests/gdi/gdlog.inc
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -Itests/gdi/ -o $@ $<
$(DOS)/CURREC.DRV: $(B)/gdi/currec.o $(B)/gdi/crstubs.o $(B)/gdi/currec.lnk
	@mkdir -p $(@D)
	$(WLINK) @$(B)/gdi/currec.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/gdi/currec.map file { $(B)/gdi/currec.o $(B)/gdi/crstubs.o }
$(B)/gdi/gdlog.o: tests/gdi/gdlog.asm tests/gdi/gdlog.inc
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -Itests/gdi/ -o $@ $<
$(B)/gdi/gd1log.o: tests/gdi/gdlog.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -dGD_DISPLAY -dGDL_TAG='"D"' -fo=$@ $<
$(DOS)/GD1.DRV: $(B)/gdi/gdlog.o $(B)/gdi/gd1stubs.o $(B)/gdi/gd1log.o $(B)/gdi/gd1.lnk
	@mkdir -p $(@D)
	$(WLINK) @$(B)/gdi/gd1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/gdi/gd1.map \
	    file { $(B)/gdi/gdlog.o $(B)/gdi/gd1stubs.o $(B)/gdi/gd1log.o }
# VGREC.DRV: GD1 that records values only (no dump of what lies behind a
# pointer the driver owns: PDEVICE, physical objects) and the bytes each
# call popped, also of the undocumented entries (drivers/vga/README.md;
# tests/vgaprobe.sh puts it in front of the display driver under test)
vgaprobes: $(DOS)/VGREC.DRV
$(B)/gdi/vgreclog.o: tests/gdi/gdlog.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -dGD_DISPLAY -dGD_VALUES -dGD_POPS -dGDL_TAG='"D"' -fo=$@ $<
$(DOS)/VGREC.DRV: $(B)/gdi/gdlog.o $(B)/gdi/gd1stubs.o $(B)/gdi/vgreclog.o $(B)/gdi/gd1.lnk
	@mkdir -p $(@D)
	$(WLINK) @$(B)/gdi/gd1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/gdi/vgrec.map \
	    file { $(B)/gdi/gdlog.o $(B)/gdi/gd1stubs.o $(B)/gdi/vgreclog.o }
# VG1.EXE: the display driver's values as programs see them (tests/apps/vg1.c;
# tests/vgaprobe.sh -p, Windows 3.1's VGA.DRV against w16's)
$(B)/tests/vg1.o: tests/apps/vg1ref.h tests/apps/tklog.h
$(DOS)/VG1.EXE: $(B)/tests/start.o $(B)/tests/vg1.o $(B)/tests/md1s.o tests/apps/app.lnk tests/apps/md1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/md1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vg1.map file { $(B)/tests/start.o $(B)/tests/vg1.o $(B)/tests/md1s.o }
vgaprobes: $(DOS)/VG1.EXE
# VG3.EXE: GetNearestColor for all 2^24 colours (tests/apps/vg3.c)
$(DOS)/VG3.EXE: $(B)/tests/start.o $(B)/tests/vg3.o tests/apps/app.lnk tests/apps/md1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/md1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vg3.map file { $(B)/tests/start.o $(B)/tests/vg3.o }
vgaprobes: $(DOS)/VG3.EXE
# VG4.EXE: solid-brush patterns for all colours of a range of reds (tests/apps/vg4.c)
$(DOS)/VG4.EXE: $(B)/tests/start.o $(B)/tests/vg4.o tests/apps/app.lnk tests/apps/md1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/md1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vg4.map file { $(B)/tests/start.o $(B)/tests/vg4.o }
vgaprobes: $(DOS)/VG4.EXE
# VG5.EXE: lines of every pen style (tests/apps/vg5.c)
$(B)/tests/vg5.o: tests/apps/vg1ref.h tests/apps/tklog.h
$(DOS)/VG5.EXE: $(B)/tests/start.o $(B)/tests/vg5.o tests/apps/app.lnk tests/apps/md1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/md1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vg5.map file { $(B)/tests/start.o $(B)/tests/vg5.o }
vgaprobes: $(DOS)/VG5.EXE
# VG6.EXE: text with every attribute (tests/apps/vg6.c)
$(B)/tests/vg6.o: tests/apps/vg1ref.h tests/apps/tklog.h
$(DOS)/VG6.EXE: $(B)/tests/start.o $(B)/tests/vg6.o tests/apps/app.lnk tests/apps/md1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/md1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vg6.map file { $(B)/tests/start.o $(B)/tests/vg6.o }
vgaprobes: $(DOS)/VG6.EXE
# VG7.EXE: raster operations, conversions, DIBs, hatches (tests/apps/vg7.c)
$(B)/tests/vg7.o: tests/apps/vg1ref.h tests/apps/tklog.h
$(DOS)/VG7.EXE: $(B)/tests/start.o $(B)/tests/vg7.o tests/apps/app.lnk tests/apps/md1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/md1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vg7.map file { $(B)/tests/start.o $(B)/tests/vg7.o }
vgaprobes: $(DOS)/VG7.EXE
# VG8.EXE: EnumObj, escapes, flood fills (tests/apps/vg8.c)
$(B)/tests/vg8.o: tests/apps/vg1ref.h tests/apps/tklog.h
$(DOS)/VG8.EXE: $(B)/tests/start.o $(B)/tests/vg8.o tests/apps/app.lnk tests/apps/md1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/md1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vg8.map file { $(B)/tests/start.o $(B)/tests/vg8.o }
vgaprobes: $(DOS)/VG8.EXE
dos: $(DOS)/VG8.EXE
# VG9.EXE: mouse trails, the MOUSETRAILS escape and the trail on the screen
# (tests/apps/vg9.c, tests/vgatrails.sh)
$(DOS)/VG9.EXE: $(B)/tests/start.o $(B)/tests/vg9.o tests/apps/app.lnk tests/apps/md1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/md1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vg9.map file { $(B)/tests/start.o $(B)/tests/vg9.o }
vgaprobes: $(DOS)/VG9.EXE
dos: $(DOS)/VG9.EXE
dos: $(DOS)/VG7.EXE
# the VGA probes are built with the rest (the boot test runs them)
dos: $(DOS)/VGREC.DRV $(DOS)/VG1.EXE $(DOS)/VG3.EXE $(DOS)/VG4.EXE $(DOS)/VG5.EXE $(DOS)/VG6.EXE
# GD2.EXE: a GDI that records every call and forwards it to GDI.EXE renamed
# GDJ (tests/gdiboot.sh -L); its parameter table comes from Wine's
# X11-licensed gdi.spec (wine-20020228, ARCHITECTURE.md 3), kept as
# tests/gdi/gdi.spec
gdprobes: $(DOS)/GD2.EXE
$(B)/gdi/gd2stubs.asm $(B)/gdi/gd2.lnk &: tests/gdi/gdi.spec tools/mkgdlog.py
	@mkdir -p $(@D)
	python3 tools/mkgdlog.py --wine --only docs/exports/GDI.txt tests/gdi/gdi.spec GDJ $(B)/gdi/gd2stubs.asm \
	    $(B)/gdi/gd2.lnk GDI 'GDI (w16 GD2: logging stand-in)'
$(B)/gdi/gd2stubs.o: $(B)/gdi/gd2stubs.asm tests/gdi/gdlog.inc
	$(NASM) $(NFLAGS) -Itests/gdi/ -o $@ $<
$(B)/gdi/gd2log.o: tests/gdi/gdlog.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -dGD_GDI -dGDL_TAG='"G"' -fo=$@ $<
$(DOS)/GD2.EXE: $(B)/gdi/gdlog.o $(B)/gdi/gd2stubs.o $(B)/gdi/gd2log.o $(B)/gdi/gd2.lnk
	@mkdir -p $(@D)
	$(WLINK) @$(B)/gdi/gd2.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/gdi/gd2.map \
	    file { $(B)/gdi/gdlog.o $(B)/gdi/gd2stubs.o $(B)/gdi/gd2log.o }

# ---- GDI.EXE: w16's GDI (gdi/; ARCHITECTURE.md 11) ----
# large model, SS != DS, byte-packed structures (the DDK's), 286
GCFLAGS := -q -bt=windows -ml -zu -zp1 -2 -s -zl -ox -wx -we -wcd=201 -Igdi
# (the order matters: the functions Adobe Type Manager hooks, in object, dc,
# print, font and text, must lie in two code segments: tools/neframe.py)
GOBJS   := $(B)/gdi/entry.o $(B)/gdi/atm.o $(B)/gdi/i4.o $(B)/gdi/stubs.o $(B)/gdi/util.o $(B)/gdi/heap.o \
           $(B)/gdi/object.o $(B)/gdi/driver.o $(B)/gdi/dc.o $(B)/gdi/print.o $(B)/gdi/font.o $(B)/gdi/text.o \
           $(B)/gdi/rgn.o $(B)/gdi/bitmap.o $(B)/gdi/spool.o $(B)/gdi/brute.o $(B)/gdi/blt.o $(B)/gdi/misc.o \
           $(B)/gdi/pal.o $(B)/gdi/draw.o $(B)/gdi/meta.o $(B)/gdi/ttfont.o $(B)/gdi/ttfx.o $(B)/gdi/ttfhint.o \
           $(B)/gdi/ttfbc.o $(B)/gdi/vector.o
gdi: $(DOS)/GDI.EXE
$(B)/gdi/ttfx.o: gdi/ttf/ttfx.c gdi/ttf/ttfx.h
	@mkdir -p $(@D)
	$(WCC) $(GCFLAGS) -fo=$@ $<
$(B)/gdi/ttfhint.o: gdi/ttf/ttfhint.c gdi/ttf/ttfx.h
	@mkdir -p $(@D)
	$(WCC) $(GCFLAGS) -fo=$@ $<
$(B)/gdi/ttfbc.o: gdi/ttf/ttfbc.c gdi/ttf/ttfbc.h gdi/ttf/ttfx.h
	@mkdir -p $(@D)
	$(WCC) $(GCFLAGS) -fo=$@ $<
$(B)/gdi/ttfont.o: gdi/ttf/ttfx.h
dos: $(DOS)/GDI.EXE
$(B)/gdi/exports.lnk $(B)/gdi/stubs.asm &: tools/mkgdiexp.py tools/mkgdlog.py \
        docs/exports/GDI.txt tests/gdi/gdi.spec $(wildcard gdi/*.c)
	@mkdir -p $(@D)
	python3 tools/mkgdiexp.py $(B)/gdi/exports.lnk $(B)/gdi/stubs.asm
$(B)/gdi/stubs.o: $(B)/gdi/stubs.asm
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/gdi/%.o: gdi/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/gdi/%.o: gdi/%.c gdi/gdi.h
	@mkdir -p $(@D)
	$(WCC) $(GCFLAGS) -fo=$@ $<
$(DOS)/GDI.EXE: $(GOBJS) gdi/gdi.lnk $(B)/gdi/exports.lnk tools/nemark.py tools/neframe.py
	@mkdir -p $(@D)
	$(WLINK) @gdi/gdi.lnk @$(B)/gdi/exports.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/gdi/gdi.map file { $(GOBJS) }
	python3 tools/nemark.py $@ 3.10
	python3 tools/neframe.py $@
# GD3.EXE: the drawing probe (tests/apps/gd3.c), as the shell
gdprobes: $(DOS)/GD3.EXE
$(DOS)/GD3.EXE: $(B)/tests/start.o $(B)/tests/gd3.o tests/apps/app.lnk tests/apps/gd3.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/gd3.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd3.map file { $(B)/tests/start.o $(B)/tests/gd3.o }
# GD4.EXE: GDI's heaps, object costs and limits (tests/apps/gd4.c; tests/gdiheap.sh)
gdprobes: $(DOS)/GD4.EXE
dos: $(DOS)/GD4.EXE
$(B)/tests/gd4.o: tests/apps/gd4ref.h tests/apps/tklog.h
$(DOS)/GD4.EXE: $(B)/tests/start.o $(B)/tests/gd4.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd4.map file { $(B)/tests/start.o $(B)/tests/gd4.o }
# GD5.EXE: the GDI audit's probe (tests/apps/gd5.c; tests/gdiaudit.sh,
# the boot-test case gdiaudit)
gdprobes: $(DOS)/GD5.EXE
dos: $(DOS)/GD5.EXE
$(B)/tests/gd5.o: tests/apps/gd5ref.h tests/apps/tklog.h
$(DOS)/GD5.EXE: $(B)/tests/start.o $(B)/tests/gd5.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd5.map file { $(B)/tests/start.o $(B)/tests/gd5.o }
# GD7.EXE: DIBs on the VGA, every format and way (tests/apps/gd7.c;
# tests/gdiheap.sh, the boot-test case gdidib)
gdprobes: $(DOS)/GD7.EXE
dos: $(DOS)/GD7.EXE
$(B)/tests/gd7.o: tests/apps/gd7ref.h tests/apps/tklog.h
$(DOS)/GD7.EXE: $(B)/tests/start.o $(B)/tests/gd7.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd7.map file { $(B)/tests/start.o $(B)/tests/gd7.o }
# GD8.EXE: the GDI audit's last open items (tests/apps/gd8.c; the boot-test
# case gdiaudit; under GD1/GD2 with tests/gdiboot.sh -l -L)
gdprobes: $(DOS)/GD8.EXE
dos: $(DOS)/GD8.EXE
$(B)/tests/gd8.o: tests/apps/gd8ref.h tests/apps/tklog.h
$(DOS)/GD8.EXE: $(B)/tests/start.o $(B)/tests/gd8.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd8.map file { $(B)/tests/start.o $(B)/tests/gd8.o }
# GD9.EXE: metafiles (tests/apps/gd9.c; tests/gdiheap.sh -p, the boot-test
# case gdimeta)
gdprobes: $(DOS)/GD9.EXE
dos: $(DOS)/GD9.EXE
$(B)/tests/gd9.o: tests/apps/gd9ref.h tests/apps/tklog.h
$(DOS)/GD9.EXE: $(B)/tests/start.o $(B)/tests/gd9.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd9.map file { $(B)/tests/start.o $(B)/tests/gd9.o }
# PR1.EXE: printing through a printer driver (tests/apps/pr1.c; with
# Microsoft's PSCRIPT.DRV beside it, tests/gdiheap.sh -p)
gdprobes: $(DOS)/PR1.EXE
dos: $(DOS)/PR1.EXE
$(B)/tests/pr1.o: tests/apps/tklog.h tests/apps/pr1ref.h
$(DOS)/PR1.EXE: $(B)/tests/start.o $(B)/tests/pr1.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/pr1.map file { $(B)/tests/start.o $(B)/tests/pr1.o }
# GD10.EXE: raster font simulations, italic, underline, strike-out,
# emboldening and integer scaling (tests/apps/gd10.c; the boot-test case gdifont)
gdprobes: $(DOS)/GD10.EXE
dos: $(DOS)/GD10.EXE
$(B)/tests/gd10.o: tests/apps/gd10ref.h tests/apps/tklog.h
$(DOS)/GD10.EXE: $(B)/tests/start.o $(B)/tests/gd10.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd10.map file { $(B)/tests/start.o $(B)/tests/gd10.o }
# GD11.EXE: the font mapper and raster font integer scaling
# (tests/apps/gd11.c, tests/gdi/gd11ref.txt; the boot-test case gdifont)
gdprobes: $(DOS)/GD11.EXE
dos: $(DOS)/GD11.EXE
$(DOS)/GD11.EXE: $(B)/tests/start.o $(B)/tests/gd11.o tests/apps/app.lnk tests/apps/fn.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/fn.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd11.map file { $(B)/tests/start.o $(B)/tests/gd11.o }
# GD15.EXE: colour conversions in BitBlt and pattern brushes (tests/apps/gd15.c;
# tests/gdiheap.sh -p, the boot-test case gdiconv)
gdprobes: $(DOS)/GD15.EXE
dos: $(DOS)/GD15.EXE
$(B)/tests/gd15.o: tests/apps/gd15ref.h tests/apps/tklog.h
$(DOS)/GD15.EXE: $(B)/tests/start.o $(B)/tests/gd15.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd15.map file { $(B)/tests/start.o $(B)/tests/gd15.o }
# SV1.EXE: the display's depth, colours, DIBs and palette as programs see
# them (tests/apps/sv1.c; tests/svga.sh, the boot-test cases svga*)
dos: $(DOS)/SV1.EXE
$(B)/tests/sv1.o: tests/apps/tklog.h tests/apps/sv1ref.h
$(DOS)/SV1.EXE: $(B)/tests/start.o $(B)/tests/sv1.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/sv1.map file { $(B)/tests/start.o $(B)/tests/sv1.o } \
	    library shell.lib import DUMPICON USER.459
# GD13.EXE: the TrueType probe (tests/apps/gd13.c; tests/gd13.sh)
gdprobes: $(DOS)/GD13.EXE
dos: $(DOS)/GD13.EXE
$(DOS)/GD13.EXE: $(B)/tests/start.o $(B)/tests/gd13.o $(B)/gdi/i4.o tests/apps/app.lnk tests/apps/fn.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/fn.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd13.map file { $(B)/tests/start.o $(B)/tests/gd13.o $(B)/gdi/i4.o }
# GD14.EXE: font enumeration's edges (tests/apps/gd14.c, tests/gdi/gd14ref.txt;
# the boot-test case gdifont)
gdprobes: $(DOS)/GD14.EXE
dos: $(DOS)/GD14.EXE
$(DOS)/GD14.EXE: $(B)/tests/start.o $(B)/tests/gd14.o $(B)/gdi/i4.o tests/apps/app.lnk tests/apps/fn.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/fn.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd14.map file { $(B)/tests/start.o $(B)/tests/gd14.o $(B)/gdi/i4.o }
# GD16.EXE: [FontSubstitutes] names of TrueType fonts (Arial as Liberation
# Sans: tests/apps/gd16.c, tests/gd16.sh; the boot-test case gdisubst)
gdprobes: $(DOS)/GD16.EXE
dos: $(DOS)/GD16.EXE
$(DOS)/GD16.EXE: $(B)/tests/start.o $(B)/tests/gd16.o $(B)/gdi/i4.o tests/apps/app.lnk tests/apps/fn.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/fn.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd16.map file { $(B)/tests/start.o $(B)/tests/gd16.o $(B)/gdi/i4.o }
# GD17.EXE: the screen read back round after round, BitBlt to a memory
# bitmap and GetDIBits (tests/apps/gd17.c; the boot-test case gdiread)
gdprobes: $(DOS)/GD17.EXE
dos: $(DOS)/GD17.EXE
$(DOS)/GD17.EXE: $(B)/tests/start.o $(B)/tests/gd17.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd17.map file { $(B)/tests/start.o $(B)/tests/gd17.o }
# GD18.EXE: GDI's objects, DCs, regions, bitmaps, DIBs, palettes and
# drawing at their edges (tests/apps/gd18.c; the boot-test case gdispec);
# GD18A.EXE the same marked as made for 3.1
gdprobes: $(DOS)/GD18.EXE $(DOS)/GD18A.EXE
dos: $(DOS)/GD18.EXE $(DOS)/GD18A.EXE
$(B)/tests/gd18.o: tests/apps/gdspec.h
$(DOS)/GD18.EXE: $(B)/tests/start.o $(B)/tests/gd18.o $(B)/gdi/i4.o tests/apps/app.lnk tests/apps/fn.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/fn.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd18.map file { $(B)/tests/start.o $(B)/tests/gd18.o $(B)/gdi/i4.o }
$(DOS)/GD18A.EXE: $(DOS)/GD18.EXE tools/nemark.py
	cp $< $@
	python3 tools/nemark.py $@ 3.10
# GD19.EXE: fonts beyond the mapper: names, outline metrics, glyph outlines,
# turned text (tests/apps/gd19.c; the boot-test case gdispec)
gdprobes: $(DOS)/GD19.EXE
dos: $(DOS)/GD19.EXE
$(B)/tests/gd19.o: tests/apps/gdspec.h
$(DOS)/GD19.EXE: $(B)/tests/start.o $(B)/tests/gd19.o $(B)/gdi/i4.o tests/apps/app.lnk tests/apps/fn.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/fn.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd19.map file { $(B)/tests/start.o $(B)/tests/gd19.o $(B)/gdi/i4.o }
# MSGL.EXE, MSGD.DLL: a program's messages about menus, keys and activation, written down (tests/apps/msgl.c, msgd.c)
dos: $(DOS)/MSGL.EXE $(DOS)/MSGD.DLL
$(DOS)/MSGD.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/msgd.o tests/apps/dll.lnk tests/apps/msgd.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/msgd.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/msgd.map file { $(B)/tests/dllstart.o $(B)/tests/dll/msgd.o }
$(DOS)/MSGL.EXE: $(B)/tests/start.o $(B)/tests/msgl.o tests/apps/app.lnk tests/apps/msgl.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/msgl.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/msgl.map file { $(B)/tests/start.o $(B)/tests/msgl.o }
# US64.EXE: whose menu SC_KEYMENU opens; who is active after a DestroyWindow (tests/apps/us64.c)
dos: $(DOS)/US64.EXE
$(DOS)/US64.EXE: $(B)/tests/start.o $(B)/tests/us64.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us64.map file { $(B)/tests/start.o $(B)/tests/us64.o }
# US65.EXE: whose handle GetParent gives (tests/apps/us65.c; GitHub issue 6)
dos: $(DOS)/US65.EXE
$(DOS)/US65.EXE: $(B)/tests/start.o $(B)/tests/us65.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us65.map file { $(B)/tests/start.o $(B)/tests/us65.o }
# US66.EXE: what DlgDirList leaves of the text (tests/apps/us66.c; GitHub issue 7)
dos: $(DOS)/US66.EXE
$(DOS)/US66.EXE: $(B)/tests/start.o $(B)/tests/us66.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us66.map file { $(B)/tests/start.o $(B)/tests/us66.o }
# US67.EXE: list boxes and combo boxes with the mouse (tests/apps/us67.c; GitHub issues 11 and 12)
dos: $(DOS)/US67.EXE
$(DOS)/US67.EXE: $(B)/shell/start.o $(B)/tests/us67.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us67.map file { $(B)/shell/start.o $(B)/tests/us67.o }
# FN13.EXE: a TrueType font's weight and PANOSE (tests/apps/fn13.c; GitHub issues 15 and 16)
dos: $(DOS)/FN13.EXE
$(DOS)/FN13.EXE: $(B)/shell/start.o $(B)/tests/fn13.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/fn13.map file { $(B)/shell/start.o $(B)/tests/fn13.o }
# SBF.EXE: sound after the first program's end (tests/apps/sbf.c; GitHub issue 9)
dos: $(DOS)/SBF.EXE
$(DOS)/SBF.EXE: $(B)/shell/start.o $(B)/tests/sbf.o $(B)/gdi/i4.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win library mmsystem.lib \
	    option map=$(B)/tests/sbf.map file { $(B)/shell/start.o $(B)/tests/sbf.o $(B)/gdi/i4.o }
# PKT.EXE: Object Packager driven from outside (tests/apps/pkt.c)
dos: $(DOS)/PKT.EXE
$(DOS)/PKT.EXE: $(B)/tests/start.o $(B)/tests/pkt.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/pkt.map file { $(B)/tests/start.o $(B)/tests/pkt.o }
# PF1.EXE to PF4.EXE: a program's very first instructions (tests/apps/pf.asm; GitHub issue 13)
PFS := $(foreach n,1 2 3 4,$(DOS)/PF$(n).EXE)
dos: $(PFS)
$(PFS): $(DOS)/PF%.EXE: tests/apps/pf.asm tests/apps/app.lnk
	@mkdir -p $(@D) $(B)/tests
	nasm -f obj -DMODE=$* -o $(B)/tests/pf$*.o $<
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/pf$*.map file { $(B)/tests/pf$*.o }
# GD22.EXE: whose DS a callback gets that is not exported (tests/apps/gd22.c, gd22s.asm; GitHub issue 2)
dos: $(DOS)/GD22.EXE
$(B)/tests/gd22s.o: tests/apps/gd22s.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(DOS)/GD22.EXE: $(B)/tests/start.o $(B)/tests/gd22.o $(B)/tests/gd22s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd22.map file { $(B)/tests/start.o $(B)/tests/gd22.o $(B)/tests/gd22s.o }
# GD21.EXE: vector fonts: sizes, the mapper, glyphs, styles, angles, the text
# calls (tests/apps/gd21.c; the boot-test case gdivector)
gdprobes: $(DOS)/GD21.EXE
dos: $(DOS)/GD21.EXE
$(B)/tests/gd21.o: tests/apps/gdspec.h
$(DOS)/GD21.EXE: $(B)/tests/start.o $(B)/tests/gd21.o $(B)/gdi/i4.o tests/apps/app.lnk tests/apps/fn.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/fn.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd21.map file { $(B)/tests/start.o $(B)/tests/gd21.o $(B)/gdi/i4.o }
# GD20.EXE: printing on GDP.DRV, a driver that writes down what GDI asks of
# it (tests/apps/gd20.c, tests/drv/gdp.c; the boot-test case gdispec)
gdprobes: $(DOS)/GD20.EXE $(DOS)/GDP.DRV
dos: $(DOS)/GD20.EXE $(DOS)/GDP.DRV
$(B)/tests/gd20.o: tests/apps/gdspec.h
$(DOS)/GD20.EXE: $(B)/tests/start.o $(B)/tests/gd20.o $(B)/gdi/i4.o tests/apps/app.lnk tests/apps/fn.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/fn.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd20.map file { $(B)/tests/start.o $(B)/tests/gd20.o $(B)/gdi/i4.o }
$(B)/drv/tests/gdp.o: tests/drv/gdp.c drivers/ddk.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
$(DOS)/GDP.DRV: $(B)/tests/dllstart.o $(B)/drv/tests/gdp.o tests/apps/dll.lnk tests/drv/gdp.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @tests/drv/gdp.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/drv/tests/gdp.map file { $(B)/tests/dllstart.o $(B)/drv/tests/gdp.o }
	python3 tools/nemark.py $@ 3.10
# GD12.EXE: integer-scaled fonts drawn for GD1's log (tests/apps/gd12.c;
# tests/gdiboot.sh -l with it as the shell)
gdprobes: $(DOS)/GD12.EXE
$(DOS)/GD12.EXE: $(B)/tests/start.o $(B)/tests/gd12.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd12.map file { $(B)/tests/start.o $(B)/tests/gd12.o }
# GD6.EXE: GDI's 32-bit arithmetic helpers (gdi/i4.asm linked in place of
# the library's; tests/apps/gd6.c); make test
dos: $(DOS)/GD6.EXE
$(B)/tests/gd6.o: tests/apps/gd6ref.h tests/apps/tklog.h
$(DOS)/GD6.EXE: $(B)/tests/start.o $(B)/tests/gd6.o $(B)/gdi/i4.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/gd6.map file { $(B)/tests/start.o $(B)/tests/gd6.o $(B)/gdi/i4.o }
# ---- WINOLDAP.MOD (Standard-mode DOS application support; ARCHITECTURE.md 9.7) ----
# WO probes: WO2.EXE, a protected-mode interrupt spy (tests/worun.sh)
WOPROBES := $(DOS)/WO1.MOD $(DOS)/WO2.EXE $(DOS)/WO3.COM
woprobes: $(WOPROBES)
$(B)/tests/wo2s.o: tests/apps/wo2s.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(DOS)/WO2.EXE: $(B)/tests/start.o $(B)/tests/wo2.o $(B)/tests/wo2s.o tests/apps/app.lnk tests/apps/wo2.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/wo2.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/wo2.map file { $(B)/tests/start.o $(B)/tests/wo2.o $(B)/tests/wo2s.o }
$(B)/tests/wo1s.o: tests/apps/wo1s.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(DOS)/WO1.MOD: $(B)/tests/start.o $(B)/tests/wo1.o $(B)/tests/wo1s.o tests/apps/app.lnk tests/apps/wo1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/wo1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/wo1.map file { $(B)/tests/start.o $(B)/tests/wo1.o $(B)/tests/wo1s.o }
$(DOS)/WO%.COM: tests/dos/wo%.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -Itests/dos/ -o $@ $<

# ---- WINOLDAP.MOD: w16's Standard-mode DOS application support ----
WOA_OBJS := $(B)/shell/start.o $(B)/winoldap/winoldap.o $(B)/winoldap/pifread.o $(B)/winoldap/woasm.o
dos: $(DOS)/WINOLDAP.MOD
$(B)/winoldap/%.o: winoldap/%.c winoldap/winoldap.h winoldap/pifread.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/winoldap/woasm.o: winoldap/woasm.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/winoldap/winoldap.res: winoldap/winoldap.rc winoldap/winoldap.h $(ICONS)
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=winoldap -i=$(B)/shell/res -fo=$@ $<
$(DOS)/WINOLDAP.MOD: $(WOA_OBJS) $(B)/winoldap/winoldap.res winoldap/winoldap.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @winoldap/winoldap.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/winoldap/winoldap.map \
	    option resource=$(B)/winoldap/winoldap.res file { $(WOA_OBJS) }
	python3 tools/nemark.py $@ 3.10

# ---- WINOA386.MOD: w16's 386 Enhanced-mode DOS application support
# (winoa386/, ARCHITECTURE.md 12.11): module WINOLDAP, imports GRABBER;
# the PIF reader is WINOLDAP's (winoldap/pifread.c) ----
WOA3_OBJS := $(B)/shell/start.o $(B)/winoa386/winoa386.o $(B)/winoldap/pifread.o $(B)/winoa386/woa386s.o
dos: $(DOS)/WINOA386.MOD
$(B)/winoa386/winoa386.o: winoa386/winoa386.c winoa386/winoa386.h winoldap/pifread.h drivers/grabber/vga3gr/grab.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/winoa386/woa386s.o: winoa386/woa386s.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/winoa386/winoa386.res: winoa386/winoa386.rc winoa386/winoa386.h $(ICONS)
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=winoa386 -i=$(B)/shell/res -fo=$@ $<
$(DOS)/WINOA386.MOD: $(WOA3_OBJS) $(B)/winoa386/winoa386.res winoa386/winoa386.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @winoa386/winoa386.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/winoa386/winoa386.map \
	    option resource=$(B)/winoa386/winoa386.res file { $(WOA3_OBJS) }
	python3 tools/nemark.py $@ 3.10

# ---- WSWAP.EXE and DSWAP.EXE: the Standard-mode task switcher (swap/,
# ARCHITECTURE.md 9.9). .COM-format programs (DOS loads any file without an
# MZ header as one) under the names WIN.COM looks for; DSWAPD.EXE logs to
# C:\DSWAP.DBG (a debugging build). SW1.COM: the probe they were observed
# with (tests/dos/sw1.asm, tests/dos/sw1dump.py); SW2.COM: an MS-DOS 5
# task switcher client for tests/swap.sh (tests/dos/sw2.asm) ----
dos: $(DOS)/WSWAP.EXE $(DOS)/DSWAP.EXE
$(DOS)/WSWAP.EXE: swap/wswap.asm swap/swap.inc
	@mkdir -p $(@D)
	$(NASM) -f bin -Iswap/ -o $@ $<
$(DOS)/DSWAP.EXE: swap/dswap.asm swap/swap.inc
	@mkdir -p $(@D)
	$(NASM) -f bin -Iswap/ -o $@ $<
$(DOS)/DSWAPD.EXE: swap/dswap.asm swap/swap.inc
	@mkdir -p $(@D)
	$(NASM) -f bin -Iswap/ -dDEBUG -o $@ $<
SWPROBES := $(DOS)/SW1.COM $(DOS)/SW2.COM $(DOS)/DSWAPD.EXE
swprobes: $(SWPROBES)
dos: $(SWPROBES)
$(DOS)/SW1.COM: tests/dos/sw1.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/HOLDER.COM: tests/dos/holder.asm
	@mkdir -p $(@D)
	nasm -f bin -o $@ $<
$(DOS)/SMARTST.COM: tests/dos/smartst.asm
	@mkdir -p $(@D)
	nasm -f bin -o $@ $<
$(DOS)/EVVM.COM: tests/dos/evvm.asm
	@mkdir -p $(@D)
	nasm -f bin -o $@ $<
$(DOS)/SUBSTIT.COM: tests/dos/substit.asm
	@mkdir -p $(@D)
	nasm -f bin -o $@ $<
$(DOS)/OWNBLK.COM: tests/dos/ownblk.asm
	@mkdir -p $(@D)
	nasm -f bin -o $@ $<
$(DOS)/BADHLP.SYS: tests/dos/badhlp.asm
	@mkdir -p $(@D)
	nasm -f bin -o $@ $<
$(DOS)/VLDAPI.COM: tests/dos/vldapi.asm
	@mkdir -p $(@D)
	nasm -f bin -o $@ $<
$(DOS)/RAWDISK.COM: tests/dos/rawdisk.asm
	@mkdir -p $(@D)
	nasm -f bin -o $@ $<
$(DOS)/SW2.COM: tests/dos/sw2.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<

# ---- VGACOLOR.2GR: w16's Standard-mode display grabber (drivers/grabber/,
# ARCHITECTURE.md 9.11): a binary image (nasm -f bin) ----
dos: $(DOS)/VGACOLOR.2GR
$(DOS)/VGACOLOR.2GR: drivers/grabber/vgacolor.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<

# ---- VGA.3GR: w16's 386 Enhanced-mode display grabber (drivers/grabber/
# vga3gr/, ARCHITECTURE.md 12.9): an NE DLL, module GRABBER ----
G3CFLAGS := -q -bt=windows -ml -zu -zp1 -3 -s -zl -ox -wx -we -Idrivers/grabber/vga3gr \
            -i=$(WATCOM)/h -i=$(WATCOM)/h/win
G3OBJS := $(B)/grab3/entry.o $(B)/grab3/vga3gr.o
$(B)/grab3/entry.o: drivers/grabber/vga3gr/entry.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/grab3/vga3gr.o: drivers/grabber/vga3gr/vga3gr.c drivers/grabber/vga3gr/grab.h
	@mkdir -p $(@D)
	$(WCC) $(G3CFLAGS) -fo=$@ $<
$(DOS)/VGA.3GR: $(G3OBJS) drivers/grabber/vga3gr/vga3gr.lnk
	@mkdir -p $(@D)
	$(WLINK) @drivers/grabber/vga3gr/vga3gr.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/grab3/vga3gr.map file { $(G3OBJS) }
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/VGA.3GR

# ---- the display grabbers' probes (ARCHITECTURE.md 9.11, tests/grabber.sh):
# GR1.2GR, a recording stand-in grabber (the test appends the real one);
# GV1.COM, a DOS program drawing a fixed screen in a given video mode;
# CB1.EXE, a clipboard viewer that records every clipboard change ----
GRPROBES := $(DOS)/GR1.2GR $(DOS)/GV1.COM $(DOS)/CB1.EXE $(DOS)/GRT.COM
grprobes: $(GRPROBES)
dos: $(GRPROBES)
$(DOS)/GR1.2GR: tests/dos/gr1.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/GRT.COM: tests/dos/grt.asm tests/dos/gvdraw.inc
	@mkdir -p $(@D)
	$(NASM) -f bin -Itests/dos/ -o $@ $<
$(DOS)/GV1.COM: tests/dos/gv1.asm tests/dos/gvdraw.inc
	@mkdir -p $(@D)
	$(NASM) -f bin -Itests/dos/ -o $@ $<
# GR3.3GR: a recording 386 grabber in front of GRABTGT, a renamed copy of the
# grabber under test (tests/apps/gr3.asm; tests/grabber3.sh)
grprobes: $(DOS)/GR3.3GR $(DOS)/GT3.COM
dos: $(DOS)/GR3.3GR $(DOS)/GT3.COM
$(DOS)/GT3.COM: tests/dos/gt3.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/GR3.3GR: $(B)/tests/gr3.o tests/apps/gr3.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/gr3.lnk name $@ option map=$(B)/tests/gr3.map file { $(B)/tests/gr3.o }
	python3 tools/nemark.py $@ 3.10
$(DOS)/CB1.EXE: $(B)/tests/start.o $(B)/tests/cb1.o tests/apps/app.lnk tests/apps/cb1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/cb1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/cb1.map file { $(B)/tests/start.o $(B)/tests/cb1.o }
# WM.COM, text screens of known sizes (tests/woaobs.sh; the boot-test case
# win386woamenu makes it)
$(DOS)/WM.COM: tests/dos/wm.asm
	@mkdir -p $(@D) && $(NASM) -f bin -o $@ tests/dos/wm.asm
# PK1.COM, what a DOS program gets from the windowed box's Paste
# (tests/woaobs.sh; the boot-test case win386woamenu makes it)
$(DOS)/PK1.COM: tests/dos/pk1.asm
	@mkdir -p $(@D) && $(NASM) -f bin -o $@ tests/dos/pk1.asm
# CL1.COM: Windows' clipboard from a DOS box (tests/woaobs.sh, tests/dos/cl1.asm)
$(DOS)/CL1.COM: tests/dos/cl1.asm
	@mkdir -p $(@D) && $(NASM) -f bin -o $@ $<

# ---- install-tree: build/w16, a Windows 3.1-style directory with w16's
# programs only, each where Windows 3.1 keeps it (the reference install:
# WIN.COM and PROGMAN.EXE in the Windows directory, the rest in SYSTEM).
# assets/README.TXT says what to copy in from one's own Windows to boot it.
# tests/w16tree.sh boots it. build/dos stays as it is.
W16     := $(B)/w16
W16SYS  := $(W16)/SYSTEM
W16TREE := $(W16)/WIN.COM $(W16)/PROGMAN.EXE $(W16)/CLOCK.EXE $(W16)/README.TXT \
           $(W16SYS)/KRNL286.EXE $(W16SYS)/KRNL386.EXE $(W16SYS)/DOSX.EXE $(W16SYS)/WIN87EM.DLL $(W16SYS)/SHELL.DLL \
           $(W16SYS)/USER.EXE $(W16SYS)/GDI.EXE $(W16SYS)/WINOLDAP.MOD \
           $(FONS:$(FNT)/%=$(W16SYS)/%)
install-tree: $(W16TREE)
# the task switcher (swap/)
install-tree: $(W16SYS)/WSWAP.EXE $(W16SYS)/DSWAP.EXE
$(W16SYS)/WSWAP.EXE $(W16SYS)/DSWAP.EXE: $(W16SYS)/%: $(DOS)/%
	@mkdir -p $(@D)
	cp $< $@
# the Task List (ARCHITECTURE.md 15.5), in the Windows directory as on 3.1
install-tree: $(W16)/TASKMAN.EXE
$(W16)/TASKMAN.EXE: $(DOS)/TASKMAN.EXE
	@mkdir -p $(@D)
	cp $< $@
install-tree: $(W16)/WINVER.EXE
W16TREE += $(W16)/WINVER.EXE
$(W16)/WINVER.EXE: $(DOS)/WINVER.EXE
	@mkdir -p $(@D)
	cp $< $@
install-tree: $(W16SYS)/SYSEDIT.EXE
W16TREE += $(W16SYS)/SYSEDIT.EXE
$(W16SYS)/SYSEDIT.EXE: $(DOS)/SYSEDIT.EXE
	@mkdir -p $(@D)
	cp $< $@
# Calculator (ARCHITECTURE.md 15.3)
install-tree: $(W16)/CLIPBRD.EXE
$(W16)/CLIPBRD.EXE: $(DOS)/CLIPBRD.EXE
	@mkdir -p $(@D)
	cp $< $@
install-tree: $(W16)/CHARMAP.EXE
$(W16)/CHARMAP.EXE: $(DOS)/CHARMAP.EXE
	@mkdir -p $(@D)
	cp $< $@
install-tree: $(W16)/REVERSI.EXE
$(W16)/REVERSI.EXE: $(DOS)/REVERSI.EXE
	@mkdir -p $(@D)
	cp $< $@
install-tree: $(W16)/TERMINAL.EXE $(W16)/TERMINAL.HLP
$(W16)/TERMINAL.%: $(DOS)/TERMINAL.%
	@mkdir -p $(@D)
	cp $< $@
install-tree: $(W16)/WINMINE.EXE $(W16)/WINMINE.HLP
$(W16)/WINMINE.%: $(DOS)/WINMINE.%
	@mkdir -p $(@D)
	cp $< $@
install-tree: $(W16)/PRINTMAN.EXE $(W16)/PRINTMAN.HLP
$(W16)/PRINTMAN.HLP: $(DOS)/PRINTMAN.HLP
	@mkdir -p $(@D)
	cp $< $@
$(W16)/PRINTMAN.EXE: $(DOS)/PRINTMAN.EXE
	@mkdir -p $(@D)
	cp $< $@
install-tree: $(W16)/KLONDIKE.EXE
$(W16)/KLONDIKE.EXE: $(DOS)/KLONDIKE.EXE
	@mkdir -p $(@D)
	cp $< $@
install-tree: $(W16)/CALC.EXE
$(W16)/CALC.EXE: $(DOS)/CALC.EXE
	@mkdir -p $(@D)
	cp $< $@
# Calendar, in the Windows directory as on 3.1
install-tree: $(W16)/CALENDAR.EXE
$(W16)/CALENDAR.EXE: $(DOS)/CALENDAR.EXE
	@mkdir -p $(@D)
	cp $< $@
# Cardfile (ARCHITECTURE.md 15), in the Windows directory as on 3.1
install-tree: $(W16)/CARDFILE.EXE
$(W16)/CARDFILE.EXE: $(DOS)/CARDFILE.EXE
	@mkdir -p $(@D)
	cp $< $@
# the OLE client library Cardfile imports (ole/olecli/; ARCHITECTURE.md 16)
install-tree: $(W16SYS)/OLECLI.DLL
$(W16SYS)/OLECLI.DLL: $(DOS)/OLECLI.DLL
	@mkdir -p $(@D)
	cp $< $@
# the OLE server library servers such as Paintbrush import (ole/olesvr/)
install-tree: $(W16SYS)/OLESVR.DLL
$(W16SYS)/OLESVR.DLL: $(DOS)/OLESVR.DLL
	@mkdir -p $(@D)
	cp $< $@
all: install-tree
$(W16)/WIN.COM $(W16)/PROGMAN.EXE $(W16)/CLOCK.EXE: $(W16)/%: $(DOS)/%
	@mkdir -p $(@D)
	cp $< $@
# MORICONS.DLL: Program Manager's extra icons for DOS programs, a
# resource-only library of 106 icons in 3.1's order, drawn anew
# (tools/moricons.py), in the Windows directory as on 3.1
$(DOS)/MORICONS.DLL: tools/moricons.py tools/mkicons.py tools/stockicons.py tools/mkne.py
	@mkdir -p $(@D)
	python3 tools/moricons.py $@
dos: $(DOS)/MORICONS.DLL
install-tree: $(W16)/MORICONS.DLL
$(W16)/MORICONS.DLL: $(DOS)/MORICONS.DLL
	@mkdir -p $(@D)
	cp $< $@
# EXPAND.EXE (shell/expand/): the file expander, a DOS program, in the
# Windows directory as on 3.1 (tests/expandrun.sh); its banner names
# w16's version (build/w16ver.h)
$(B)/shell/expand.o: shell/expand/expand.c $(B)/w16ver.h
	@mkdir -p $(@D)
	$(WCC) -q -zq -bt=dos -ms -s -ox -wx -i=$(WATCOM)/h -i=$(B) -fo=$@ $<
$(DOS)/EXPAND.EXE: $(B)/shell/expand.o
	@mkdir -p $(@D)
	$(WLINK) option quiet format dos name $@ option stack=4096 \
	    libpath $(WATCOM)/lib286/dos libpath $(WATCOM)/lib286 file $(B)/shell/expand.o
dos: $(DOS)/EXPAND.EXE
# w16's Setup and its SETUP.INF, which has the default groups
W16TREE += $(W16)/WINSETUP.EXE
install-tree: $(W16)/WINSETUP.EXE $(W16SYS)/SETUP.INF
$(W16)/WINSETUP.EXE: $(DOS)/WINSETUP.EXE
	@mkdir -p $(@D)
	cp $< $@
$(W16SYS)/SETUP.INF: assets/setup/SETUP.INF tools/mksetupinf.py $(wildcard assets/progman/*.txt)
	@mkdir -p $(@D)
	python3 tools/mksetupinf.py $< $(GRPS:%=assets/progman/%.txt) > $@
# MOUSE.COM, in the Windows directory as on 3.1
W16TREE += $(W16)/MOUSE.COM
install-tree: $(W16)/MOUSE.COM
$(W16)/MOUSE.COM: $(DOS)/MOUSE.COM
	@mkdir -p $(@D)
	cp $< $@
# HIMEM.SYS, in the Windows directory as on 3.1
W16TREE += $(W16)/HIMEM.SYS
install-tree: $(W16)/HIMEM.SYS
$(W16)/HIMEM.SYS: $(DOS)/HIMEM.SYS
	@mkdir -p $(@D)
	cp $< $@
# RAMDRIVE.SYS, in the Windows directory as on 3.1
W16TREE += $(W16)/RAMDRIVE.SYS
install-tree: $(W16)/RAMDRIVE.SYS
$(W16)/RAMDRIVE.SYS: $(DOS)/RAMDRIVE.SYS
	@mkdir -p $(@D)
	cp $< $@
# the network for DOS (15.27 to 15.30)
NETPROGS := NET.EXE NETRDR.EXE NETFULL.EXE NETBEUI.EXE NETPOP.EXE PROTMAN.DOS NDISHLP.SYS NE2000.DOS
W16TREE += $(NETPROGS:%=$(W16)/%)
install-tree: $(NETPROGS:%=$(W16)/%)
$(NETPROGS:%=$(W16)/%): $(W16)/%: $(DOS)/%
	@mkdir -p $(@D)
	cp $< $@
# IFSHLP.SYS, there too as on Windows for Workgroups
W16TREE += $(W16)/IFSHLP.SYS
install-tree: $(W16)/IFSHLP.SYS
$(W16)/IFSHLP.SYS: $(DOS)/IFSHLP.SYS
	@mkdir -p $(@D)
	cp $< $@
W16TREE += $(W16)/EXPAND.EXE
install-tree: $(W16)/EXPAND.EXE
$(W16)/EXPAND.EXE: $(DOS)/EXPAND.EXE
	@mkdir -p $(@D)
	cp $< $@
# File Manager (shell/winfile/): WINDOWS\WINFILE.EXE, as in 3.1
W16TREE += $(W16)/WINFILE.EXE
install-tree: $(W16)/WINFILE.EXE
$(W16)/WINFILE.EXE: $(DOS)/WINFILE.EXE
	@mkdir -p $(@D)
	cp $< $@
# the screen savers (shell/scrnsave/): WINDOWS\*.SCR, as in 3.1 (Control
# Panel's Desktop lists the Windows directory's)
W16TREE += $(SAVERS:%=$(W16)/%.SCR)
install-tree: $(SAVERS:%=$(W16)/%.SCR)
$(SAVERS:%=$(W16)/%.SCR): $(W16)/%: $(DOS)/%
	@mkdir -p $(@D)
	cp $< $@
# the Registration Info Editor (shell/regedit/): WINDOWS\REGEDIT.EXE, as in 3.1
W16TREE += $(W16)/REGEDIT.EXE
install-tree: $(W16)/REGEDIT.EXE
$(W16)/REGEDIT.EXE: $(DOS)/REGEDIT.EXE
	@mkdir -p $(@D)
	cp $< $@
# the PIF Editor (shell/pifedit/): WINDOWS\PIFEDIT.EXE, as in 3.1
W16TREE += $(W16)/PIFEDIT.EXE
install-tree: $(W16)/PIFEDIT.EXE
$(W16)/PIFEDIT.EXE: $(DOS)/PIFEDIT.EXE
	@mkdir -p $(@D)
	cp $< $@
# the VM Task Manager (shell/vmtask/): WINDOWS\VMTASK.EXE, a w16 extension
W16TREE += $(W16)/VMTASK.EXE
install-tree: $(W16)/VMTASK.EXE
$(W16)/VMTASK.EXE: $(DOS)/VMTASK.EXE
	@mkdir -p $(@D)
	cp $< $@
# Windows Help (shell/winhelp/): WINDOWS\WINHELP.EXE, as in 3.1 (USER's
# WinHelp starts it from the Windows directory)
W16TREE += $(W16)/WINHELP.EXE
install-tree: $(W16)/WINHELP.EXE
$(W16)/WINHELP.EXE: $(DOS)/WINHELP.EXE
	@mkdir -p $(@D)
	cp $< $@
# Write (shell/write/): WINDOWS\WRITE.EXE, as in 3.1
W16TREE += $(W16)/WRITE.EXE
install-tree: $(W16)/WRITE.EXE
$(W16)/WRITE.EXE: $(DOS)/WRITE.EXE
	@mkdir -p $(@D)
	cp $< $@
# FILES.TXT, the tree of everything installed: made last, from the tree
# itself; a file assets/files.def does not name stops the build
install-tree:
	@python3 tools/mktree.py assets/files.def $(W16) $(W16)/FILES.TXT
# ---- dist: what is given to others, in build/dist, named by version
# and commit: the install tree zipped, and a bootable 256 MB hard disk for
# QEMU: TD-DOS, w16 with its HIMEM.SYS in C:\W16 as just installed (tools/mkdist.sh)
dist: install-tree $(B)/hdd/MBR.BIN
	tools/mkdist.sh $(B)/dist
.PHONY: dist snapshot
# snapshot: the same from the last commit, built apart, called a development
# snapshot with its date and no version, and with TCP/IP
snapshot:
	tools/mksnapshot.sh $(B)/dist
$(W16)/README.TXT: assets/README.TXT
	@mkdir -p $(@D)
	sed 's/$$/\r/' $< > $@
# w16's own Win32s (ARCHITECTURE.md 12.19-12.24): W32SYS.DLL and WIN32S16.DLL
# in SYSTEM, WIN32S.EXE and the Win32 DLLs in SYSTEM\WIN32S, as Win32s Setup
# lays them out; WIN386 loads its own W32S device when W32SYS.DLL is beside
# it (win386/ldr/ldr.c). No file of Microsoft's.
W16_WIN32S_SYS := W32SYS.DLL WIN32S16.DLL
W16_WIN32S_DIR := WIN32S.EXE W32SKRNL.DLL USER32.DLL GDI32.DLL SHELL32.DLL ADVAPI32.DLL \
                  COMDLG32.DLL LZ32.DLL VERSION.DLL WINMM.DLL OLECLI32.DLL OLESVR32.DLL \
                  OLE32.DLL OLEAUT32.DLL COMCTL32.DLL WINSPOOL.DRV NETAPI32.DLL CRTDLL.DLL \
                  OLEDLG.DLL RICHED32.DLL WSOCK32.DLL MPR.DLL
install-tree: $(W16_WIN32S_SYS:%=$(W16SYS)/%) $(W16_WIN32S_DIR:%=$(W16SYS)/WIN32S/%)
$(W16_WIN32S_SYS:%=$(W16SYS)/%): $(W16SYS)/%: $(DOS)/%
	@mkdir -p $(@D)
	cp $< $@
$(W16_WIN32S_DIR:%=$(W16SYS)/WIN32S/%): $(W16SYS)/WIN32S/%: $(DOS)/%
	@mkdir -p $(@D)
	cp $< $@
# the default SYSTEM.INI, WIN.INI and CONTROL.INI (assets/; w16's own, laid out
# as 3.1's; CONTROL.INI: Control Panel's colour schemes, w16's own)
install-tree: $(W16)/SYSTEM.INI $(W16)/WIN.INI $(W16)/CONTROL.INI
$(W16)/SYSTEM.INI $(W16)/WIN.INI $(W16)/CONTROL.INI: $(W16)/%: assets/%
	@mkdir -p $(@D)
	sed 's/$$/\r/' $< > $@
# CMD.PIF (assets/): a "Command Prompt" PIF that starts COMMAND.COM in a
# window in 386 Enhanced mode; the user's own, made with w16's PIF Editor
W16TREE += $(W16)/CMD.PIF
install-tree: $(W16)/CMD.PIF
$(W16)/CMD.PIF: assets/CMD.PIF
	@mkdir -p $(@D)
	cp $< $@
# _DEFAULT.PIF (assets/): the PIF Windows uses for a DOS program that has
# none of its own, with 3.1's _DEFAULT.PIF settings (program _DEFAULT.BAT,
# no title, directory or parameters, full screen, close window on exit,
# 640/128 KB, priorities 100/50, EMS and XMS 1024/0, detect idle time,
# video and the base section's 16Fh/170h flags 0, checksum byte 0); w16's
# own, made with tools/mkpif.py from CMD.PIF (title= program=_DEFAULT.BAT
# dir= params= windowed=0, then those fields set) and laid out as 3.1's
# Setup lays its PIFs, the 286 section before the 386 one (with the 386
# section first, boot-test case win386tree's Microsoft-WIN386 side kept
# COMMAND.COM's box open after EXIT three times running; that side also
# loses the typed EXIT now and then with this layout, so the order is
# UNVERIFIED as the cause)
W16TREE += $(W16)/_DEFAULT.PIF
install-tree: $(W16)/_DEFAULT.PIF
$(W16)/_DEFAULT.PIF: assets/_DEFAULT.PIF
	@mkdir -p $(@D)
	cp $< $@
# Program Manager's default groups (assets/progman: PROGMAN.INI and the
# .GRP files, which tools/mkgrp.py makes from the *.txt definitions and the
# icons of w16's own programs; `make groups` makes them again, and make
# test checks that they are up to date)
GRPS := MAIN ACCESSOR GAMES STARTUP
install-tree: $(W16)/PROGMAN.INI $(GRPS:%=$(W16)/%.GRP)
$(W16)/PROGMAN.INI: assets/progman/PROGMAN.INI
	@mkdir -p $(@D)
	sed 's/$$/\r/' $< > $@
$(GRPS:%=$(W16)/%.GRP): $(W16)/%: assets/progman/%
	@mkdir -p $(@D)
	cp $< $@
GRP_ICONS := $(DOS)/PROGMAN.EXE $(DOS)/CONTROL.EXE $(DOS)/NOTEPAD.EXE $(DOS)/CARDFILE.EXE $(DOS)/CALC.EXE $(DOS)/CLOCK.EXE \
             $(DOS)/WRITE.EXE $(DOS)/WINFILE.EXE $(DOS)/REGEDIT.EXE $(DOS)/PIFEDIT.EXE $(DOS)/VMTASK.EXE \
             $(DOS)/CLIPBRD.EXE $(DOS)/KLONDIKE.EXE $(DOS)/REVERSI.EXE $(DOS)/WINMINE.EXE $(DOS)/CHARMAP.EXE \
             $(DOS)/PRINTMAN.EXE $(DOS)/PBRUSH.EXE $(DOS)/SOUNDREC.EXE $(DOS)/CALENDAR.EXE $(DOS)/RECORDER.EXE $(DOS)/MPLAYER.EXE $(DOS)/PACKAGER.EXE $(DOS)/TERMINAL.EXE
groups: $(GRP_ICONS)
	for g in $(GRPS); do python3 tools/mkgrp.py -d $(DOS) assets/progman/$$g.txt assets/progman/$$g.GRP || exit 1; done
grpcheck: $(GRP_ICONS)
	@mkdir -p $(B)/grpcheck
	@for g in $(GRPS); do python3 tools/mkgrp.py -d $(DOS) assets/progman/$$g.txt $(B)/grpcheck/$$g.GRP || exit 1; \
	    cmp -s $(B)/grpcheck/$$g.GRP assets/progman/$$g.GRP || \
	    { echo "assets/progman/$$g.GRP is out of date (definition or icons changed): make groups"; exit 1; }; done
	@echo "grpcheck: assets/progman/*.GRP match their definitions and w16's icons"
	python3 tests/grpref.py
.PHONY: groups grpcheck
$(W16SYS)/KRNL286.EXE $(W16SYS)/KRNL386.EXE $(W16SYS)/DOSX.EXE $(W16SYS)/WIN87EM.DLL $(W16SYS)/SHELL.DLL \
$(W16SYS)/USER.EXE $(W16SYS)/GDI.EXE $(W16SYS)/WINOLDAP.MOD: $(W16SYS)/%: $(DOS)/%
	@mkdir -p $(@D)
	cp $< $@
$(FONS:$(FNT)/%=$(W16SYS)/%): $(W16SYS)/%: $(FNT)/%
	@mkdir -p $(@D)
	cp $< $@
# The Liberation fonts (assets/fonts/liberation/, SIL Open Font License,
# unmodified; metric-compatible with Arial, Times New Roman and Courier
# New, which WIN.INI [FontSubstitutes] maps to them; ARCHITECTURE.md
# 11.12): installed as 3.1's Setup installs TrueType, each .TTF with its
# .FOT in SYSTEM (tools/mkfot.py, as 3.1's CreateScalableFontResource
# writes it, the bare file name) and a WIN.INI [fonts] line. 8.3 names:
# LIBSANS, LIBSERF, LIBMONO and B (bold), I (italic), Z (bold italic).
LIBFONTS := LIBSANS:Sans-Regular LIBSANSB:Sans-Bold LIBSANSI:Sans-Italic LIBSANSZ:Sans-BoldItalic \
            LIBSERF:Serif-Regular LIBSERFB:Serif-Bold LIBSERFI:Serif-Italic LIBSERFZ:Serif-BoldItalic \
            LIBMONO:Mono-Regular LIBMONOB:Mono-Bold LIBMONOI:Mono-Italic LIBMONOZ:Mono-BoldItalic
LIBTTF := $(foreach f,$(LIBFONTS),$(W16SYS)/$(firstword $(subst :, ,$(f))).TTF)
install-tree: $(LIBTTF) $(LIBTTF:.TTF=.FOT) $(W16SYS)/OFL.TXT
# the fonts' licence, with them (the OFL asks for it)
$(W16SYS)/OFL.TXT: assets/fonts/liberation/OFL.TXT
	@mkdir -p $(@D)
	sed 's/$$/\r/' $< > $@
define libfont-rule
$(W16SYS)/$(1).TTF: assets/fonts/liberation/Liberation$(2).ttf
	@mkdir -p $$(@D)
	cp $$< $$@
$(W16SYS)/$(1).FOT: $(W16SYS)/$(1).TTF tools/mkfot.py
	python3 tools/mkfot.py --path $(1).TTF $$< $$@
endef
$(foreach f,$(LIBFONTS),$(eval $(call libfont-rule,$(firstword $(subst :, ,$(f))),$(lastword $(subst :, ,$(f))))))
# w16's TrueType fonts (fonts/tt; ARCHITECTURE.md 6.9.3): w16 Sans, Serif
# and Mono, CC0, metric-compatible with Arial, Times New Roman and Courier
# New, built by tools/ttgen.py from the designs and FN4's 3.1 metrics
# (tests/fonts/fn4ref.txt), their .FOT files by tools/mkfot.py; installed
# in SYSTEM with WIN.INI [fonts] entries (assets/WIN.INI), as Windows 3.1's
# Setup installs its TrueType fonts
TTF     := $(B)/ttfonts
TTFACES := W16SANS W16SANBD W16SANIT W16SANBI W16SERIF W16SERBD W16SERIT W16SERBI \
           W16MONO W16MONBD W16MONIT W16MONBI
TTFILES := $(foreach f,$(TTFACES),$(TTF)/$(f).TTF $(TTF)/$(f).FOT)
ttfonts: $(TTF)/.stamp
$(TTF)/.stamp: fonts/tt/design.py fonts/tt/screen.txt tests/fonts/fn4ref.txt tools/ttgen.py \
               tools/ttgeom.py tools/w16ttf.py tools/tthint.py tools/mkfot.py
	@mkdir -p $(TTF)
	python3 tools/ttgen.py --out $(TTF)
	python3 tools/mkfot.py $(TTF)
	touch $@
$(TTFILES): $(TTF)/.stamp
install-tree: $(TTFILES:$(TTF)/%=$(W16SYS)/%)
$(TTFILES:$(TTF)/%=$(W16SYS)/%): $(W16SYS)/%: $(TTF)/%
	@mkdir -p $(@D)
	cp $< $@
# the display grabber (drivers/grabber/)
install-tree: $(W16SYS)/VGACOLOR.2GR
$(W16SYS)/VGACOLOR.2GR: $(DOS)/VGACOLOR.2GR
	@mkdir -p $(@D)
	cp $< $@
install-tree: $(W16SYS)/VGA.3GR
$(W16SYS)/VGA.3GR: $(DOS)/VGA.3GR
	@mkdir -p $(@D)
	cp $< $@
# 386 Enhanced mode (win386/; ARCHITECTURE.md 12): WIN /3. Its built-in
# devices load from SYSTEM.INI's [386Enh] *names (assets/SYSTEM.INI);
# DOS programs there run through WINOA386.MOD (winoa386/)
install-tree: $(W16SYS)/WIN386.EXE $(W16SYS)/WINOA386.MOD
$(W16SYS)/WIN386.EXE: $(W386)/WIN386.EXE
	@mkdir -p $(@D)
	cp $< $@
$(W16SYS)/WINOA386.MOD: $(DOS)/WINOA386.MOD
	@mkdir -p $(@D)
	cp $< $@

# ---- USER (user/; ARCHITECTURE.md 10) and its probes ----
# US1: USTRACE.DLL, the call recorder behind the forwarding modules that
# tools/mkinterpose.py generates (tests/ustrace.sh)
UCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we \
           -i=$(WATCOM)/h -i=$(WATCOM)/h/win
$(B)/user/%.o: tests/user/%.c
	@mkdir -p $(@D)
	$(WCC) $(UCFLAGS) -fo=$@ $<
$(B)/user/%.o: tests/user/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(DOS)/USTRACE.DLL: $(B)/user/usentry.o $(B)/user/ustrace.o tests/user/ustrace.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/user/ustrace.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/user/ustrace.map file { $(B)/user/usentry.o $(B)/user/ustrace.o }
dos: $(DOS)/USTRACE.DLL
# w16's USER.EXE: user/*.c and user/uentry.asm; every ordinal the C code
# does not define gets a stub (tools/mkuserexp.py makes the export list and
# the stubs from user/ordinals.txt and the objects' public names)
USER_C   := $(wildcard user/*.c)
# uentry.o first: its _NULL (class BEGDATA) must start DGROUP, the 16 bytes
# of instance data KERNEL keeps there (the atom table pointer at 8, ...)
USER_OBJ := $(B)/user/uentry.o $(USER_C:user/%.c=$(B)/user/u_%.o) $(B)/user/gp.o
# -zc: string literals and const data in the code segments, not DGROUP,
# whose room is windows' and classes' (ARCHITECTURE.md 10.3, US15)
UUCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -zc -ox -wx -we \
            -i=$(WATCOM)/h -i=$(WATCOM)/h/win
$(B)/user/u_%.o: user/%.c user/user.h
	@mkdir -p $(@D)
	$(WCC) $(UUCFLAGS) -fo=$@ $<
# build/w16ver.h: w16's version (the file VERSION, its one source) and the
# build: the source tree's commit, `git rev-parse --short=7 HEAD`, or
# W16_BUILD from the environment (tools/remote-test.sh passes it: a
# worktree's copy on the build host is no git checkout), else "unknown".
# Rewritten only when it changes, so a build of the same commit is the
# same. USER's desktop stamp shows both (user/deskver.c). A development
# snapshot (tools/mksnapshot.sh) has "snapshot DATE" in VERSION: no "v".
W16_VERSION := $(shell cat VERSION)
W16_BUILD   ?= $(shell git rev-parse --short=7 HEAD 2>/dev/null || echo unknown)
$(B)/w16ver.h: VERSION FORCE
	@mkdir -p $(@D)
	@printf '#define W16_VERSION "%s"\n#define W16_VNAME "%s"\n#define W16_BUILD "%s"\n' '$(W16_VERSION)' '$(if $(filter snapshot,$(W16_VERSION)),,v)$(W16_VERSION)' '$(W16_BUILD)' > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; fi
# build/vertext.txt: the mkver.py and fontc.py commands of this file with
# their company, copyright and version texts; rewritten only when one changes
$(VERTEXT): FORCE
	@mkdir -p $(@D)
	@awk '/tools\/mkver\.py \$$@|\(FONTC\) fon |^FONTINFO/ { p = 1 } p { print; if (!/\\$$/) p = 0 }' \
	    $(firstword $(MAKEFILE_LIST)) > $@.tmp
	@if cmp -s $@.tmp $@; then rm -f $@.tmp; else mv $@.tmp $@; fi
.PHONY: FORCE
FORCE:
$(B)/user/u_deskver.o: $(B)/w16ver.h
$(B)/user/u_deskver.o: UUCFLAGS += -i=$(B)
# KERNEL's crash log names the version in its header (kernel/fault.c)
$(B)/kernel/fault.o $(B)/kernel386/fault.o: $(B)/w16ver.h
$(B)/kernel/fault.o $(B)/kernel386/fault.o: KCFLAGS += -i=$(B)
$(B)/user/uentry.o: user/uentry.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
# gp.asm: what touches a caller's memory, and the "__GP" table (USER.484)
$(B)/user/gp.o: user/gp.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/user/stubs.asm $(B)/user/exports.lnk &: $(USER_OBJ) user/ordinals.txt tools/mkuserexp.py
	python3 tools/mkuserexp.py user/ordinals.txt $(B)/user/exports.lnk $(B)/user/stubs.asm $(USER_OBJ)
$(B)/user/stubs.o: $(B)/user/stubs.asm
	$(NASM) $(NFLAGS) -o $@ $<
# tools/nemovsel.py: no entry-table entries for the __loadds selector
# fixups wlink links through movable entries (the entry table holds
# Windows 3.1's USER exports only)
$(DOS)/USER.EXE: $(USER_OBJ) $(B)/user/stubs.o $(B)/user/exports.lnk user/user.lnk tools/nemovsel.py
	@mkdir -p $(@D)
	$(WLINK) @user/user.lnk @$(B)/user/exports.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/user/user.map file { $(USER_OBJ) $(B)/user/stubs.o }
	python3 tools/nemovsel.py $@
user: $(DOS)/USER.EXE
dos: $(DOS)/USER.EXE
.PHONY: user

# US2: USER's values and pure functions (tests/apps/us2.c), run as the shell
$(B)/tests/us2.o: tests/apps/us2ref.h tests/apps/tklog.h
$(DOS)/US2.EXE: $(B)/tests/start.o $(B)/tests/us2.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us2.map file { $(B)/tests/start.o $(B)/tests/us2.o }
dos: $(DOS)/US2.EXE
# US3: DrawText's layout (tests/apps/us3.c)
$(B)/tests/us3.o: tests/apps/us3ref.h tests/apps/tklog.h
$(DOS)/US3.EXE: $(B)/tests/start.o $(B)/tests/us3.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us3.map file { $(B)/tests/start.o $(B)/tests/us3.o }
dos: $(DOS)/US3.EXE
# US14: menus in USER's menu heaps; GetFreeSystemResources (tests/apps/us14.c)
$(B)/tests/us14.o: tests/apps/us14ref.h tests/apps/tklog.h
$(DOS)/US14.EXE: $(B)/tests/start.o $(B)/tests/us14.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us14.map file { $(B)/tests/start.o $(B)/tests/us14.o }
dos: $(DOS)/US14.EXE
# US15: what USER's objects cost in its heaps, and how many fit (tests/apps/us15.c)
$(B)/tests/us15.o: tests/apps/us15ref.h tests/apps/us15ref286.h tests/apps/tklog.h
$(DOS)/US15.EXE: $(B)/tests/start.o $(B)/tests/us15.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us15.map file { $(B)/tests/start.o $(B)/tests/us15.o }
dos: $(DOS)/US15.EXE
# US17: the scroll-bar menu, w16's extension (tests/apps/us17.c)
$(B)/tests/us17.o: tests/apps/us17ref.h tests/apps/tklog.h
$(DOS)/US17.EXE: $(B)/tests/start.o $(B)/tests/us17.o $(B)/tests/mevent.o tests/apps/app.lnk tests/apps/us17.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us17.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us17.map file { $(B)/tests/start.o $(B)/tests/us17.o $(B)/tests/mevent.o }
dos: $(DOS)/US17.EXE
# US18: a maximised MDI child's controls in the frame's menu bar (tests/apps/us18.c)
$(B)/tests/us18.o: tests/apps/us18ref.h tests/apps/tklog.h
$(DOS)/US18.EXE: $(B)/tests/start.o $(B)/tests/us18.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us18.map file { $(B)/tests/start.o $(B)/tests/us18.o }
dos: $(DOS)/US18.EXE
# US19: dragging a scroll bar's thumb with real input (tests/apps/us19.c)
$(B)/tests/us19.o: tests/apps/us19ref.h tests/apps/tklog.h
$(DOS)/US19.EXE: $(B)/tests/start.o $(B)/tests/us19.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us19.map file { $(B)/tests/start.o $(B)/tests/us19.o }
dos: $(DOS)/US19.EXE
# US18A.EXE: US18 marked for Windows 3.10 (BS_USERBUTTON becomes a push button there)
$(DOS)/US18A.EXE: $(DOS)/US18.EXE
	cp $< $@
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/US18A.EXE
# US20: an edit control's text, EM_GETHANDLE and EM_SETHANDLE (tests/apps/us20.c)
$(B)/tests/us20.o: tests/apps/us20ref.h tests/apps/tklog.h
$(DOS)/US20.EXE: $(B)/tests/start.o $(B)/tests/us20.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us20.map file { $(B)/tests/start.o $(B)/tests/us20.o }
dos: $(DOS)/US20.EXE
# US21: Microsoft's Notepad's data segment around its edit control's text (tests/apps/us21.c)
$(B)/tests/us21.o: tests/apps/us20ref.h tests/apps/tklog.h
$(DOS)/US21.EXE: $(B)/tests/start.o $(B)/tests/us21.o tests/apps/app.lnk tests/apps/us21.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us21.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us21.map file { $(B)/tests/start.o $(B)/tests/us21.o }
dos: $(DOS)/US21.EXE
# US23: the system menu in the menu heaps; USER's heaps shrinking
# (tests/apps/us23.c), with its helper task US23A (us23a.c)
$(B)/tests/us23.o: tests/apps/us23ref.h tests/apps/us23ref286.h tests/apps/tklog.h
$(DOS)/US23.EXE: $(B)/tests/start.o $(B)/tests/us23.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us23.map file { $(B)/tests/start.o $(B)/tests/us23.o }
dos: $(DOS)/US23.EXE
$(DOS)/US23A.EXE: $(B)/tests/start.o $(B)/tests/us23a.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us23a.map file { $(B)/tests/start.o $(B)/tests/us23a.o }
dos: $(DOS)/US23A.EXE
# US22: what follows ReleaseCapture (tests/apps/us22.c)
$(B)/tests/us22.o: tests/apps/us20ref.h tests/apps/tklog.h
$(DOS)/US22.EXE: $(B)/tests/start.o $(B)/tests/us22.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us22.map file { $(B)/tests/start.o $(B)/tests/us22.o }
dos: $(DOS)/US22.EXE
# TM1, TM2: the Task List's start and what it lists and does (tests/apps/
# tm1.c, tm2.c; ARCHITECTURE.md 15.5)
$(B)/tests/tm3.o: tests/apps/tm3ref.h tests/apps/tklog.h
$(DOS)/TM3.EXE: $(B)/tests/start.o $(B)/tests/tm3.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tm3.map file { $(B)/tests/start.o $(B)/tests/tm3.o }
dos: $(DOS)/TM3.EXE
$(B)/tests/tm4.o: tests/apps/tm3ref.h tests/apps/tklog.h
$(DOS)/TM4.EXE: $(B)/tests/start.o $(B)/tests/tm4.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tm4.map file { $(B)/tests/start.o $(B)/tests/tm4.o }
dos: $(DOS)/TM4.EXE
$(DOS)/TM1.EXE $(DOS)/TM2.EXE: $(DOS)/TM%.EXE: $(B)/shell/start.o $(B)/tests/tm%.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/tm$*.map file { $(B)/shell/start.o $(B)/tests/tm$*.o }
dos: $(DOS)/TM1.EXE $(DOS)/TM2.EXE
# US25: mouse moves made while a program is busy (tests/apps/us25.c)
$(B)/tests/us25.o: tests/apps/us25ref.h tests/apps/tklog.h
$(DOS)/US25.EXE: $(B)/tests/start.o $(B)/tests/us25.o $(B)/tests/mevent.o tests/apps/app.lnk tests/apps/us25.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us25.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us25.map file { $(B)/tests/start.o $(B)/tests/us25.o $(B)/tests/mevent.o }
dos: $(DOS)/US25.EXE
# US26: the caption's buttons and the scroll bars' arrows held down (tests/apps/us26.c)
$(B)/tests/us26.o: tests/apps/us26ref.h tests/apps/tklog.h
$(DOS)/US26.EXE: $(B)/tests/start.o $(B)/tests/us26.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us26.map file { $(B)/tests/start.o $(B)/tests/us26.o }
dos: $(DOS)/US26.EXE
# US51: a cascading submenu tracked with real mouse input (tests/apps/us51.c)
$(B)/tests/us51.o: tests/apps/us51ref.h tests/apps/tklog.h
$(DOS)/US51.EXE: $(B)/tests/start.o $(B)/tests/us51.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us51.map file { $(B)/tests/start.o $(B)/tests/us51.o }
dos: $(DOS)/US51.EXE
# US52: a window's owned popups while it is minimised and restored (tests/apps/us52.c)
$(B)/tests/us52.o: tests/apps/us52ref.h tests/apps/tklog.h
$(DOS)/US52.EXE: $(B)/tests/start.o $(B)/tests/us52.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us52.map file { $(B)/tests/start.o $(B)/tests/us52.o }
dos: $(DOS)/US52.EXE
# US53: popup menu widths with submenu items (tests/apps/us53.c)
$(B)/tests/us53.o: tests/apps/us53ref.h tests/apps/tklog.h
$(DOS)/US53.EXE: $(B)/tests/start.o $(B)/tests/us53.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us53.map file { $(B)/tests/start.o $(B)/tests/us53.o }
dos: $(DOS)/US53.EXE
# US55: dialog templates cut short (tests/apps/us55.c; w16 only)
$(B)/tests/us55.o: tests/apps/us55ref.h tests/apps/tklog.h
$(DOS)/US55.EXE: $(B)/tests/start.o $(B)/tests/us55.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us55.map file { $(B)/tests/start.o $(B)/tests/us55.o }
dos: $(DOS)/US55.EXE
# US56: UpdateWindow of a child while its parent waits (tests/apps/us56.c)
$(B)/tests/us56.o: tests/apps/us56ref.h tests/apps/tklog.h
$(DOS)/US56.EXE: $(B)/tests/start.o $(B)/tests/us56.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us56.map file { $(B)/tests/start.o $(B)/tests/us56.o }
dos: $(DOS)/US56.EXE
# US54: USER's answers for the specifications' claims (tests/apps/us54.c)
$(B)/tests/us54.o: tests/apps/us54ref.h tests/apps/tklog.h
$(DOS)/US54.EXE: $(B)/tests/start.o $(B)/tests/us54.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us54.map file { $(B)/tests/start.o $(B)/tests/us54.o }
dos: $(DOS)/US54.EXE
# US61: windows and messages, the specification's claims (tests/apps/us61.c)
$(B)/tests/us61.o: tests/apps/us61ref.h tests/apps/tklog.h
$(DOS)/US61.EXE: $(B)/tests/start.o $(B)/tests/us61.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us61.map file { $(B)/tests/start.o $(B)/tests/us61.o }
$(DOS)/US61N.EXE: $(DOS)/US61.EXE tools/nemark.py
	cp $< $@
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/US61.EXE $(DOS)/US61N.EXE
# US27: USER's functions given a bad pointer, USER's "__GP" (tests/apps/us27.c,
# us27s.asm: the TOOLHELP fault callback; us27.rc)
$(B)/tests/us27.o: tests/apps/us27ref.h tests/apps/tklog.h
$(B)/tests/us27.res: tests/apps/us27.rc
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=$@ $<
$(DOS)/US27.EXE: $(B)/tests/start.o $(B)/tests/us27.o $(B)/tests/us27s.o $(B)/tests/us27.res \
                 tests/apps/app.lnk tests/apps/us27.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us27.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us27.map option resource=$(B)/tests/us27.res \
	    file { $(B)/tests/start.o $(B)/tests/us27.o $(B)/tests/us27s.o }
dos: $(DOS)/US27.EXE
# US28: where WM_MDICREATE puts CW_USEDEFAULT children as they come and go
# (tests/apps/us28.c)
$(B)/tests/us28.o: tests/apps/us28ref.h tests/apps/tklog.h
$(DOS)/US28.EXE: $(B)/tests/start.o $(B)/tests/us28.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us28.map file { $(B)/tests/start.o $(B)/tests/us28.o }
dos: $(DOS)/US28.EXE
# US31: a window dragged by its caption while timers, posted messages and
# a WH_GETMESSAGE hook that keeps posting (QuickTime's) go on (tests/apps/us31.c)
$(B)/tests/us31.o: tests/apps/us31ref.h tests/apps/tklog.h
$(DOS)/US31.EXE: $(B)/tests/start.o $(B)/tests/us31.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us31.map file { $(B)/tests/start.o $(B)/tests/us31.o }
dos: $(DOS)/US31.EXE
$(B)/tests/us31b.o: tests/apps/us31.c tests/apps/us31ref.h tests/apps/tklog.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -DUS31_OTHER -fo=$@ tests/apps/us31.c
$(DOS)/US31B.EXE: $(B)/tests/start.o $(B)/tests/us31b.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us31b.map file { $(B)/tests/start.o $(B)/tests/us31b.o }
dos: $(DOS)/US31B.EXE
# US29: the USER audit's probe (tests/apps/us29.c; docs/notes/user-audit-triage.md, in git history),
# its helper task US29A (us29a.c) and DLL US29D (us29d.c)
$(B)/tests/us29.o: tests/apps/us29ref.h tests/apps/tklog.h
$(DOS)/US29.EXE: $(B)/tests/start.o $(B)/tests/us29.o $(B)/tests/us29s.o $(B)/tests/mevent.o tests/apps/app.lnk tests/apps/us29.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us29.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us29.map file { $(B)/tests/start.o $(B)/tests/us29.o $(B)/tests/us29s.o $(B)/tests/mevent.o }
$(DOS)/US29A.EXE: $(B)/tests/start.o $(B)/tests/us29a.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us29a.map file { $(B)/tests/start.o $(B)/tests/us29a.o }
$(DOS)/US29D.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/us29d.o tests/apps/dll.lnk tests/apps/us29d.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us29d.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us29d.map file { $(B)/tests/dllstart.o $(B)/tests/dll/us29d.o }
dos: $(DOS)/US29.EXE $(DOS)/US29A.EXE $(DOS)/US29D.DLL
# US30: where 3.1 calls the hooks (tests/apps/us30.c; USER audit, item 8)
$(B)/tests/us30.o: tests/apps/us30ref.h tests/apps/tklog.h
$(B)/tests/us30.res: tests/apps/us30.rc
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=$@ $<
$(DOS)/US30.EXE: $(B)/tests/start.o $(B)/tests/us30.o $(B)/tests/us29s.o $(B)/tests/mevent.o \
                 $(B)/tests/us30.res tests/apps/app.lnk tests/apps/us30.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us30.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us30.map option resource=$(B)/tests/us30.res \
	    file { $(B)/tests/start.o $(B)/tests/us30.o $(B)/tests/us29s.o $(B)/tests/mevent.o }
dos: $(DOS)/US30.EXE
# US32: a list box's height and where it draws a partly shown item
# (tests/apps/us32.c; QuickTime's Control Panel)
$(B)/tests/us32.o: tests/apps/us32ref.h tests/apps/tklog.h
$(B)/tests/us32.res: tests/apps/us32.rc
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=$@ $<
$(DOS)/US32.EXE: $(B)/tests/start.o $(B)/tests/us32.o $(B)/tests/us29s.o $(B)/tests/mevent.o \
                 $(B)/tests/us32.res tests/apps/app.lnk tests/apps/us32.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us32.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us32.map option resource=$(B)/tests/us32.res \
	    file { $(B)/tests/start.o $(B)/tests/us32.o $(B)/tests/us29s.o $(B)/tests/mevent.o }
dos: $(DOS)/US32.EXE
# US33: how a list box draws (owner-drawn), GetDC(NULL), LB_SETTABSTOPS,
# child dialogs' frames (tests/apps/us33.c)
$(B)/tests/us33.o: tests/apps/us32ref.h tests/apps/tklog.h
$(B)/tests/us33.res: tests/apps/us33.rc
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=$@ $<
$(DOS)/US33.EXE: $(B)/tests/start.o $(B)/tests/us33.o $(B)/tests/us29s.o $(B)/tests/mevent.o \
                 $(B)/tests/us33.res tests/apps/app.lnk tests/apps/us33.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us33.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us33.map option resource=$(B)/tests/us33.res \
	    file { $(B)/tests/start.o $(B)/tests/us33.o $(B)/tests/us29s.o $(B)/tests/mevent.o }
dos: $(DOS)/US33.EXE
# US34: a combo box's layout in every style and font (tests/apps/us34.c;
# Control Panel's Desktop dialog)
$(B)/tests/us34.o: tests/apps/us34ref.h tests/apps/tklog.h
$(B)/tests/us34.res: tests/apps/us34.rc
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=$@ $<
$(DOS)/US34.EXE: $(B)/tests/start.o $(B)/tests/us34.o $(B)/tests/us29s.o $(B)/tests/mevent.o \
                 $(B)/tests/us34.res tests/apps/app.lnk tests/apps/us34.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us34.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us34.map option resource=$(B)/tests/us34.res \
	    file { $(B)/tests/start.o $(B)/tests/us34.o $(B)/tests/us29s.o $(B)/tests/mevent.o }
dos: $(DOS)/US34.EXE
# US35: a multi-line edit control's word wrap and undo (tests/apps/us35.c)
$(B)/tests/us35.o: tests/apps/us35ref.h tests/apps/tklog.h
$(DOS)/US35.EXE: $(B)/tests/start.o $(B)/tests/us35.o $(B)/tests/us29s.o $(B)/tests/mevent.o \
                 tests/apps/app.lnk tests/apps/us35.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us35.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us35.map \
	    file { $(B)/tests/start.o $(B)/tests/us35.o $(B)/tests/us29s.o $(B)/tests/mevent.o }
dos: $(DOS)/US35.EXE
# US37: the focus after CreateDialog of a dialog shown without activation;
# DM_GETDEFID (tests/apps/us37.c)
$(B)/tests/us37.o: tests/apps/us37ref.h tests/apps/tklog.h
$(DOS)/US37.EXE: $(B)/tests/start.o $(B)/tests/us37.o $(B)/tests/us29s.o tests/apps/app.lnk tests/apps/us37.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us37.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us37.map file { $(B)/tests/start.o $(B)/tests/us37.o $(B)/tests/us29s.o }
dos: $(DOS)/US37.EXE
# US38: popup-menu accelerators after '\t' and 08h (tests/apps/us38.c;
# Microsoft Visual C++ 1.52's IDE)
$(B)/tests/us38.o: tests/apps/us38ref.h tests/apps/tklog.h
$(B)/tests/us38.res: tests/apps/us38.rc
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=$@ $<
$(DOS)/US38.EXE: $(B)/tests/start.o $(B)/tests/us38.o $(B)/tests/us29s.o \
                 $(B)/tests/us38.res tests/apps/app.lnk tests/apps/us38.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us38.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us38.map option resource=$(B)/tests/us38.res \
	    file { $(B)/tests/start.o $(B)/tests/us38.o $(B)/tests/us29s.o }
dos: $(DOS)/US38.EXE
# US36: text past 32767 characters; counts and positions of 32768 or more (tests/apps/us36.c)
$(B)/tests/us36.o: tests/apps/us36ref.h tests/apps/tklog.h
$(DOS)/US36.EXE: $(B)/tests/start.o $(B)/tests/us36.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us36.map file { $(B)/tests/start.o $(B)/tests/us36.o }
dos: $(DOS)/US36.EXE
# US39: SetFocus on disabled and minimised windows; another task's MessageBox (tests/apps/us39.c)
$(B)/tests/us39.o: tests/apps/us39ref.h tests/apps/tklog.h
$(DOS)/US39.EXE: $(B)/tests/start.o $(B)/tests/us39.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us39.map file { $(B)/tests/start.o $(B)/tests/us39.o }
dos: $(DOS)/US39.EXE
# US50: USER and GDI with zero arguments, as Win32s passes them (tests/apps/us50.c)
$(B)/tests/us50.o: tests/apps/us50ref.h tests/apps/tklog.h
$(DOS)/US50.EXE: $(B)/tests/start.o $(B)/tests/us50.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us50.map file { $(B)/tests/start.o $(B)/tests/us50.o }
dos: $(DOS)/US50.EXE
# US42: the case of LB_DIR's names (tests/apps/us42.c)
$(B)/tests/us42.o: tests/apps/us42ref.h tests/apps/tklog.h
$(DOS)/US42.EXE: $(B)/tests/start.o $(B)/tests/us42.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us42.map file { $(B)/tests/start.o $(B)/tests/us42.o }
dos: $(DOS)/US42.EXE
# US44: DestroyWindow's WM_DESTROY and WM_NCDESTROY through a tree, WM_MDIDESTROY
# (tests/apps/us44.c; Acrobat Reader 2.0's close)
$(B)/tests/us44.o: tests/apps/us44ref.h tests/apps/tklog.h
$(DOS)/US44.EXE: $(B)/tests/start.o $(B)/tests/us44.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us44.map file { $(B)/tests/start.o $(B)/tests/us44.o }
dos: $(DOS)/US44.EXE
# US45: WM_NCCALCSIZE's wParam and parameters, the position messages' order (tests/apps/us45.c)
$(B)/tests/us45.o: tests/apps/us45ref.h tests/apps/tklog.h
$(DOS)/US45.EXE: $(B)/tests/start.o $(B)/tests/us45.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us45.map file { $(B)/tests/start.o $(B)/tests/us45.o }
dos: $(DOS)/US45.EXE
# US46: every message of WM_MDIDESTROY, the frame's bar and caption after it
# (tests/apps/us46.c)
$(B)/tests/us46.o: tests/apps/us46ref.h tests/apps/tklog.h
$(DOS)/US46.EXE: $(B)/tests/start.o $(B)/tests/us46.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us46.map file { $(B)/tests/start.o $(B)/tests/us46.o }
dos: $(DOS)/US46.EXE
# US47: the painting messages within SetWindowPos and the calls made of it,
# what they leave for WM_PAINT (tests/apps/us47.c)
$(B)/tests/us47.o: tests/apps/us47ref.h tests/apps/tklog.h
$(DOS)/US47.EXE: $(B)/tests/start.o $(B)/tests/us47.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us47.map file { $(B)/tests/start.o $(B)/tests/us47.o }
dos: $(DOS)/US47.EXE
# US43: Alt+Tab, Alt+Esc and the switch box under real keys (tests/apps/us43.c)
$(B)/tests/us43/us43-1.ico: tests/apps/us43icons.py tools/mkicons.py
	python3 tests/apps/us43icons.py $(@D)
$(B)/tests/us43/us43.res: tests/apps/us43.rc $(B)/tests/us43/us43-1.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=$(B)/tests/us43 -fo=$@ $<
$(DOS)/US43.EXE: $(B)/tests/start.o $(B)/tests/us43.o $(B)/tests/us43/us43.res tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us43.map option resource=$(B)/tests/us43/us43.res \
	    file { $(B)/tests/start.o $(B)/tests/us43.o }
# its other instances' modules, US4B to US4E (US43B.EXE ... US43E.EXE): each
# task a module of its own, with its own data for __loadds callbacks
$(DOS)/US43%.EXE: $(DOS)/US43.EXE tools/nerename.py
	cp $< $@
	python3 tools/nerename.py $@ --module US4$*
dos: $(DOS)/US43.EXE $(DOS)/US43B.EXE $(DOS)/US43C.EXE $(DOS)/US43D.EXE $(DOS)/US43E.EXE
# US32S: a window spy for US32's question (tests/apps/us32s.c)
$(B)/tests/us32s.o: tests/apps/us32ref.h tests/apps/tklog.h
$(DOS)/US32S.EXE: $(B)/tests/start.o $(B)/tests/us32s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us32s.map file { $(B)/tests/start.o $(B)/tests/us32s.o }
dos: $(DOS)/US32S.EXE
# US24: a window created with WS_MINIMIZE, as WINOLDAP's icon (tests/apps/us24.c)
$(B)/tests/us24.o: tests/apps/us20ref.h tests/apps/tklog.h
$(DOS)/US24.EXE: $(B)/tests/start.o $(B)/tests/us24.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us24.map file { $(B)/tests/start.o $(B)/tests/us24.o }
dos: $(DOS)/US24.EXE
# US16: what RegisterClass returns, for a 3.00 and a 3.10 program (tests/apps/us16.c)
$(B)/tests/us16.o: tests/apps/us16ref.h tests/apps/tklog.h
$(DOS)/US16.EXE: $(B)/tests/start.o $(B)/tests/us16.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us16.map file { $(B)/tests/start.o $(B)/tests/us16.o }
$(DOS)/US16A.EXE: $(DOS)/US16.EXE
	cp $< $@
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/US16.EXE $(DOS)/US16A.EXE
# US13: the caret's blink (tests/apps/us13.c)
$(B)/tests/us13.o: tests/apps/us13ref.h tests/apps/tklog.h
$(DOS)/US13.EXE: $(B)/tests/start.o $(B)/tests/us13.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us13.map file { $(B)/tests/start.o $(B)/tests/us13.o }
dos: $(DOS)/US13.EXE
# US12: GetFocus inside WM_KILLFOCUS and WM_SETFOCUS (tests/apps/us12.c)
$(B)/tests/us12.o: tests/apps/us12ref.h tests/apps/tklog.h
$(DOS)/US12.EXE: $(B)/tests/start.o $(B)/tests/us12.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us12.map file { $(B)/tests/start.o $(B)/tests/us12.o }
dos: $(DOS)/US12.EXE
# US57: USER's network functions, OpenFile with network names (tests/apps/us57.c)
$(B)/tests/us57.o: tests/apps/us57ref.h tests/apps/tklog.h
$(DOS)/US57.EXE: $(B)/tests/start.o $(B)/tests/us57.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us57.map file { $(B)/tests/start.o $(B)/tests/us57.o }
dos: $(DOS)/US57.EXE
# US58: a menu bar's bitmaps by number (tests/apps/us58.c)
$(DOS)/US58.EXE: $(B)/tests/start.o $(B)/tests/us58.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us58.map file { $(B)/tests/start.o $(B)/tests/us58.o }
dos: $(DOS)/US58.EXE
# US63: what USER's string functions leave in the registers (tests/apps/us63.c)
$(DOS)/US63.EXE: $(B)/tests/start.o $(B)/tests/us63.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us63.map file { $(B)/tests/start.o $(B)/tests/us63.o }
dos: $(DOS)/US63.EXE

# US59: disabled labels of several lines (tests/apps/us59.c)
$(DOS)/US59.EXE: $(B)/tests/start.o $(B)/tests/us59.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us59.map file { $(B)/tests/start.o $(B)/tests/us59.o }
dos: $(DOS)/US59.EXE
# US60: window hot keys (tests/apps/us60.c), and its other task's module
$(DOS)/US60.EXE: $(B)/tests/start.o $(B)/tests/us60.o $(B)/tests/us29s.o tests/apps/app.lnk tests/apps/us37.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us37.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us60.map file { $(B)/tests/start.o $(B)/tests/us60.o $(B)/tests/us29s.o }
$(DOS)/US60B.EXE: $(DOS)/US60.EXE tools/nerename.py
	cp $< $@
	python3 tools/nerename.py $@ --module US6B
dos: $(DOS)/US60.EXE $(DOS)/US60B.EXE
# US62: when a TrackPopupMenu menu goes away for the mouse (tests/apps/us62.c)
$(B)/tests/us62.o: tests/apps/us62.c
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(DOS)/US62.EXE: $(B)/shell/start.o $(B)/tests/us62.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us62.map file { $(B)/shell/start.o $(B)/tests/us62.o }
dos: $(DOS)/US62.EXE
# SWHK: windows with shortcut keys beside DOS programs (tests/swap.sh, hotwin)
$(DOS)/SWHK.EXE: $(B)/tests/start.o $(B)/tests/swhk.o tests/apps/app.lnk tests/apps/swhk.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/swhk.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/swhk.map file { $(B)/tests/start.o $(B)/tests/swhk.o }
dos: $(DOS)/SWHK.EXE
# CWD: the directory a run= program starts in (tests/apps/cwd.c)
$(DOS)/CWD.EXE: $(B)/tests/start.o $(B)/tests/cwd.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/cwd.map file { $(B)/tests/start.o $(B)/tests/cwd.o }
dos: $(DOS)/CWD.EXE
# US11: argument sizes of USER's undocumented exports; GetNextQueueWindow
$(B)/tests/us11.o: tests/apps/us11ref.h tests/apps/tklog.h
$(DOS)/US11.EXE: $(B)/tests/start.o $(B)/tests/us11.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us11.map file { $(B)/tests/start.o $(B)/tests/us11.o }
dos: $(DOS)/US11.EXE
# US10: DisableOEMLayer and EnableOEMLayer (tests/apps/us10.c)
$(B)/tests/us10.o: tests/apps/us10ref.h tests/apps/tklog.h
$(DOS)/US10.EXE: $(B)/tests/start.o $(B)/tests/us10.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us10.map file { $(B)/tests/start.o $(B)/tests/us10.o } \
	    import EnableOEMLayer USER.3 import DisableOEMLayer USER.4
dos: $(DOS)/US10.EXE
# US9: DragObject and DragDetect (tests/apps/us9.c)
$(B)/tests/us9.o: tests/apps/us9ref.h tests/apps/tklog.h tests/apps/shprobe.h
$(DOS)/US9.EXE: $(B)/tests/start.o $(B)/tests/us9.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us9.map file { $(B)/tests/start.o $(B)/tests/us9.o } \
	    library shell.lib import DragObject USER.464 import DragDetect USER.465
dos: $(DOS)/US9.EXE
# US8: USER's WNet functions without a network (tests/apps/us8.c)
$(B)/tests/us8.o: tests/apps/us8ref.h tests/apps/tklog.h
$(DOS)/US8.EXE: $(B)/tests/start.o $(B)/tests/us8.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us8.map file { $(B)/tests/start.o $(B)/tests/us8.o }
dos: $(DOS)/US8.EXE
# US7: WinHelp and WINHELP.EXE (tests/apps/us7.c)
$(B)/tests/us7.o: tests/apps/us7ref.h tests/apps/tklog.h
$(DOS)/US7.EXE: $(B)/tests/start.o $(B)/tests/us7.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us7.map file { $(B)/tests/start.o $(B)/tests/us7.o }
dos: $(DOS)/US7.EXE
# US6: EM_GETTHUMB (tests/apps/us6.c)
$(B)/tests/us6.o: tests/apps/us6ref.h tests/apps/tklog.h
$(B)/tests/mevent.o: tests/apps/mevent.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(DOS)/US6.EXE: $(B)/tests/start.o $(B)/tests/us6.o $(B)/tests/mevent.o tests/apps/app.lnk tests/apps/us6.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/us6.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us6.map file { $(B)/tests/start.o $(B)/tests/us6.o $(B)/tests/mevent.o }
dos: $(DOS)/US6.EXE
# US4: a gallery of USER's drawing, saved as BMPs (tests/apps/us4.c, us4.rc;
# tests/userscreens.sh)
$(B)/tests/us4.res: tests/apps/us4.rc
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=$@ $<
$(DOS)/US4.EXE: $(B)/tests/start.o $(B)/tests/us4.o $(B)/tests/us4.res tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us4.map option resource=$(B)/tests/us4.res \
	    file { $(B)/tests/start.o $(B)/tests/us4.o }
dos: $(DOS)/US4.EXE
# US5: where menu-bar items go (tests/apps/us5.c, us5.rc)
$(B)/tests/us5.res: tests/apps/us5.rc
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=$@ $<
$(DOS)/US5.EXE: $(B)/tests/start.o $(B)/tests/us5.o $(B)/tests/us5.res tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/us5.map option resource=$(B)/tests/us5.res \
	    file { $(B)/tests/start.o $(B)/tests/us5.o }
dos: $(DOS)/US5.EXE

# ---- Control Panel: CONTROL.EXE (shell/control) and the applet DLLs
# (shell/cpl); ARCHITECTURE.md 14. CP1.CPL is the applet probe
# (tests/apps/cp1.c, tests/cpobs.sh).
# applets: large model, SS != DS (a DLL), 286
CPCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we \
            -i=$(WATCOM)/h -i=$(WATCOM)/h/win -ishell/cpl
dos: $(DOS)/CP1.CPL
$(B)/shell/cpl/libentry.o: shell/cpl/libentry.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/tests/cp1/cp1.o: tests/apps/cp1.c shell/cpl/cpl.h
	@mkdir -p $(@D)
	$(WCC) $(CPCFLAGS) -fo=$@ $<
$(B)/tests/cp1/cp1-1.ico: tests/apps/cp1icons.py tools/mkicons.py
	python3 tests/apps/cp1icons.py $(@D)
$(B)/tests/cp1/cp1.res: tests/apps/cp1.rc $(B)/tests/cp1/cp1-1.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=$(B)/tests/cp1 -fo=$@ $<
$(DOS)/CP1.CPL: $(B)/shell/cpl/libentry.o $(B)/tests/cp1/cp1.o $(B)/tests/cp1/cp1.res tests/apps/cp1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/cp1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/cp1/cp1.map option resource=$(B)/tests/cp1/cp1.res \
	    file { $(B)/shell/cpl/libentry.o $(B)/tests/cp1/cp1.o }
# CONTROL.EXE: medium model like the other shell programs (shell/start.asm)
CPICONS := $(patsubst %,$(B)/shell/cpl/res/%.ico,control color fonts ports mouse \
             desktop keyboard printers intl datetime network drivers sound enh386 display w16)
dos: $(DOS)/CONTROL.EXE
$(CPICONS) &: tools/cplicons.py tools/mkicons.py
	python3 tools/cplicons.py $(B)/shell/cpl/res
$(B)/shell/control/%.o: shell/control/%.c shell/control/control.h shell/cpl/cpl.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/control/control.res: shell/control/control.rc shell/control/control.h $(CPICONS)
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/control -i=$(B)/shell/cpl/res \
	    -fo=$@ $<
$(DOS)/CONTROL.EXE: $(B)/shell/start.o $(B)/shell/control/control.o \
                    $(B)/shell/control/control.res shell/control/control.lnk
	@mkdir -p $(@D)
	$(WLINK) @shell/control/control.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/control/control.map \
	    option resource=$(B)/shell/control/control.res \
	    file { $(B)/shell/start.o $(B)/shell/control/control.o }
# MAIN.CPL (shell/cpl/main): the applets of the original's MAIN.CPL
MAINCPL_O := $(B)/shell/cpl/libentry.o $(B)/shell/cpl/main/main.o \
             $(B)/shell/cpl/main/keyboard.o $(B)/shell/cpl/main/mouse.o \
             $(B)/shell/cpl/main/color.o $(B)/shell/cpl/main/desktop.o \
             $(B)/shell/cpl/main/fonts.o $(B)/shell/cpl/main/ports.o \
             $(B)/shell/cpl/main/intl.o $(B)/shell/cpl/main/datetime.o \
             $(B)/shell/cpl/main/printers.o $(B)/shell/cpl/main/prnadd.o $(B)/shell/cpl/main/prnnet.o \
             $(B)/shell/cpl/cplinf.o $(B)/shell/cpl/arrow.o $(B)/shell/cpl/cplutil.o $(B)/gdi/i4.o
dos: $(DOS)/MAIN.CPL
$(B)/shell/cpl/%.o: shell/cpl/%.c shell/cpl/arrow.h shell/cpl/cplutil.h shell/cpl/cplinf.h
	@mkdir -p $(@D)
	$(WCC) $(CPCFLAGS) -fo=$@ $<
$(B)/shell/cpl/main/%.o: shell/cpl/main/%.c shell/cpl/main/maincpl.h shell/cpl/cpl.h \
                         shell/cpl/arrow.h shell/cpl/cplutil.h shell/cpl/cplinf.h
	@mkdir -p $(@D)
	$(WCC) $(CPCFLAGS) -fo=$@ $<
$(B)/shell/cpl/main/main.res: shell/cpl/main/main.rc shell/cpl/main/maincpl.h $(CPICONS)
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/cpl/main -i=shell/cpl \
	    -i=$(B)/shell/cpl/res -fo=$@ $<
$(DOS)/MAIN.CPL: $(MAINCPL_O) $(B)/shell/cpl/main/main.res shell/cpl/main/main.lnk
	@mkdir -p $(@D)
	$(WLINK) @shell/cpl/main/main.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/cpl/main/main.map \
	    option resource=$(B)/shell/cpl/main/main.res file { $(MAINCPL_O) }
# CPWIN386.CPL (shell/cpl/win386): the 386 Enhanced applet, a file of its
# own as on 3.1 (only offered in 386 Enhanced mode)
CPWIN386_O := $(B)/shell/cpl/libentry.o $(B)/shell/cpl/win386/cpwin386.o \
              $(B)/shell/cpl/arrow.o $(B)/shell/cpl/cplutil.o $(B)/gdi/i4.o
dos: $(DOS)/CPWIN386.CPL
$(B)/shell/cpl/win386/%.o: shell/cpl/win386/%.c shell/cpl/win386/cpwin386.h shell/cpl/cpl.h \
                           shell/cpl/arrow.h shell/cpl/cplutil.h
	@mkdir -p $(@D)
	$(WCC) $(CPCFLAGS) -fo=$@ $<
$(B)/shell/cpl/win386/cpwin386.res: shell/cpl/win386/cpwin386.rc shell/cpl/win386/cpwin386.h $(CPICONS)
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/cpl/win386 -i=shell/cpl \
	    -i=$(B)/shell/cpl/res -fo=$@ $<
$(DOS)/CPWIN386.CPL: $(CPWIN386_O) $(B)/shell/cpl/win386/cpwin386.res shell/cpl/win386/cpwin386.lnk
	@mkdir -p $(@D)
	$(WLINK) @shell/cpl/win386/cpwin386.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/cpl/win386/cpwin386.map \
	    option resource=$(B)/shell/cpl/win386/cpwin386.res file { $(CPWIN386_O) }

# DRIVERS.CPL (shell/cpl/drivers): the Drivers applet, installable drivers
# (ARCHITECTURE.md 14.10)
DRIVERSCPL_O := $(B)/shell/cpl/libentry.o $(B)/shell/cpl/drivers/drivers.o \
                $(B)/shell/cpl/drivers/add.o $(B)/shell/cpl/drivers/inf.o \
                $(B)/shell/cpl/cplinf.o $(B)/shell/cpl/cplutil.o $(B)/gdi/i4.o
dos: $(DOS)/DRIVERS.CPL
$(B)/shell/cpl/drivers/%.o: shell/cpl/drivers/%.c shell/cpl/drivers/drivers.h shell/cpl/cpl.h \
                            shell/cpl/cplutil.h shell/cpl/cplinf.h
	@mkdir -p $(@D)
	$(WCC) $(CPCFLAGS) -fo=$@ $<
$(B)/shell/cpl/drivers/drivers.res: shell/cpl/drivers/drivers.rc shell/cpl/drivers/drivers.h $(CPICONS)
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/cpl/drivers -i=shell/cpl \
	    -i=$(B)/shell/cpl/res -fo=$@ $<
$(DOS)/DRIVERS.CPL: $(DRIVERSCPL_O) $(B)/shell/cpl/drivers/drivers.res shell/cpl/drivers/drivers.lnk
	@mkdir -p $(@D)
	$(WLINK) @shell/cpl/drivers/drivers.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/cpl/drivers/drivers.map \
	    option resource=$(B)/shell/cpl/drivers/drivers.res file { $(DRIVERSCPL_O) }

# SND.CPL (shell/cpl/sound): the Sound applet (ARCHITECTURE.md 14.12)
SNDCPL_O := $(B)/shell/cpl/libentry.o $(B)/shell/cpl/sound/sound.o \
            $(B)/shell/cpl/cplutil.o $(B)/gdi/i4.o
dos: $(DOS)/SND.CPL
$(B)/shell/cpl/sound/%.o: shell/cpl/sound/%.c shell/cpl/sound/sound.h shell/cpl/cpl.h \
                          shell/cpl/cplutil.h
	@mkdir -p $(@D)
	$(WCC) $(CPCFLAGS) -fo=$@ $<
$(B)/shell/cpl/sound/sound.res: shell/cpl/sound/sound.rc shell/cpl/sound/sound.h $(CPICONS)
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/cpl/sound -i=shell/cpl \
	    -i=$(B)/shell/cpl/res -fo=$@ $<
$(DOS)/SND.CPL: $(SNDCPL_O) $(B)/shell/cpl/sound/sound.res shell/cpl/sound/sound.lnk
	@mkdir -p $(@D)
	$(WLINK) @shell/cpl/sound/sound.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/cpl/sound/sound.map \
	    option resource=$(B)/shell/cpl/sound/sound.res file { $(SNDCPL_O) }

# DISPCPL.CPL (shell/cpl/display): w16's Display applet (a w16 extension:
# the display driver, VGA.DRV or SVGA.DRV in a VBE mode; ARCHITECTURE.md 14.8)
DISPCPL_O := $(B)/shell/cpl/libentry.o $(B)/shell/cpl/display/display.o $(B)/svga/svgaasm.o $(B)/gdi/i4.o
dos: $(DOS)/DISPCPL.CPL
$(B)/shell/cpl/display/%.o: shell/cpl/display/%.c shell/cpl/display/display.h shell/cpl/cpl.h
	@mkdir -p $(@D)
	$(WCC) $(CPCFLAGS) -fo=$@ $<
$(B)/shell/cpl/display/display.res: shell/cpl/display/display.rc shell/cpl/display/display.h $(CPICONS)
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/cpl/display -i=shell/cpl \
	    -i=$(B)/shell/cpl/res -fo=$@ $<
$(DOS)/DISPCPL.CPL: $(DISPCPL_O) $(B)/shell/cpl/display/display.res shell/cpl/display/display.lnk
	@mkdir -p $(@D)
	$(WLINK) @shell/cpl/display/display.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/cpl/display/display.map \
	    option resource=$(B)/shell/cpl/display/display.res file { $(DISPCPL_O) }

# W16CPL.CPL (shell/cpl/w16): the w16 applet (a w16 extension: SYSTEM.INI
# [w16] from Control Panel; ARCHITECTURE.md 14.9, docs/w16-settings.md)
W16CPL_O := $(B)/shell/cpl/libentry.o $(B)/shell/cpl/w16/w16cpl.o $(B)/shell/cpl/cplutil.o $(B)/gdi/i4.o
dos: $(DOS)/W16CPL.CPL
$(B)/shell/cpl/w16/%.o: shell/cpl/w16/%.c shell/cpl/w16/w16cpl.h shell/cpl/cpl.h shell/cpl/cplutil.h
	@mkdir -p $(@D)
	$(WCC) $(CPCFLAGS) -fo=$@ $<
$(B)/shell/cpl/w16/w16cpl.res: shell/cpl/w16/w16cpl.rc shell/cpl/w16/w16cpl.h $(CPICONS)
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/cpl/w16 -i=shell/cpl \
	    -i=$(B)/shell/cpl/res -fo=$@ $<
$(DOS)/W16CPL.CPL: $(W16CPL_O) $(B)/shell/cpl/w16/w16cpl.res shell/cpl/w16/w16cpl.lnk
	@mkdir -p $(@D)
	$(WLINK) @shell/cpl/w16/w16cpl.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/cpl/w16/w16cpl.map \
	    option resource=$(B)/shell/cpl/w16/w16cpl.res file { $(W16CPL_O) }

# ---- OLE (ARCHITECTURE.md 16): OLECLI.DLL (ole/olecli/) and its probes ----
# OC1.EXE: scripted OLE client probe; OCSPY.DLL: its log and DDE spy
# (tests/olescenarios.sh, tests/ole/*.txt)
OCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we \
           -i=$(WATCOM)/h -i=$(WATCOM)/h/win
$(B)/ole/i4.o: ole/olecli/i4.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/ole/%.o: tests/ole/%.c
	@mkdir -p $(@D)
	$(WCC) $(OCFLAGS) -fo=$@ $<
$(B)/ole/dllstart.o: tests/apps/dllstart.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/ole/ocfault.o: tests/ole/ocfault.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(DOS)/OCSPY.DLL: $(B)/ole/dllstart.o $(B)/ole/ocspy.o $(B)/ole/ocfault.o $(B)/ole/i4.o tests/ole/ocspy.lnk tests/apps/dll.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/ole/ocspy.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/ole/ocspy.map file { $(B)/ole/dllstart.o $(B)/ole/ocspy.o $(B)/ole/ocfault.o $(B)/ole/i4.o } \
	    library toolhelp.lib
$(DOS)/OC1.EXE: $(B)/tests/start.o $(B)/ole/oc1.o $(B)/ole/i4.o $(DOS)/OCSPY.DLL tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/ole/oc1.map option stack=40k file { $(B)/tests/start.o $(B)/ole/oc1.o $(B)/ole/i4.o } \
	    library olecli.lib library shell.lib import SPYLOG OCSPY.1 import SPYSTART OCSPY.2 \
	    import SPYSTOP OCSPY.3 import SPYWINNAME OCSPY.4 import SPYTIMES OCSPY.8
$(DOS)/OCSRV.EXE: $(B)/tests/start.o $(B)/ole/ocsrv.o $(DOS)/OCSPY.DLL tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/ole/ocsrv.map file { $(B)/tests/start.o $(B)/ole/ocsrv.o } \
	    import SPYLOG OCSPY.1
# OLECLI.DLL: large model, its own DS in every entry (__loadds), no C library
OLCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -dSTRICT -Iole/olecli \
            -i=$(WATCOM)/h -i=$(WATCOM)/h/win
OLOBJS  := $(B)/ole/olentry.o $(B)/ole/olecli.o $(B)/ole/le.o $(B)/ole/dde.o \
           $(B)/ole/stream.o $(B)/ole/pres.o $(B)/ole/clip.o $(B)/ole/reg.o \
           $(B)/ole/defs.o $(B)/ole/i4.o
$(B)/ole/olentry.o: ole/olecli/entry.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/ole/%.o: ole/olecli/%.c ole/olecli/olecli.h
	@mkdir -p $(@D)
	$(WCC) $(OLCFLAGS) -fo=$@ $<
$(B)/ole/olecliver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 1.10.0.0 --product 3.10.0.103 --type 2 \
	    "CompanyName=w16 project" \
	    "FileDescription=Object Linking and Embedding Client Library" \
	    FileVersion=1.10.000 InternalName=OLECLI \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=OLECLI.DLL ProductName=w16 ProductVersion=3.10
$(B)/ole/olecli.res: ole/olecli/olecli.rc $(B)/ole/olecliver.bin
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=$(B)/ole -fo=$@ $<
$(B)/ole/exports.lnk: tools/mkoleexp.py docs/exportdb/exports.csv $(wildcard ole/olecli/*.c) ole/olecli/entry.asm
	@mkdir -p $(@D)
	python3 tools/mkoleexp.py $@
$(DOS)/OLECLI.DLL: $(OLOBJS) $(B)/ole/olecli.res ole/olecli/olecli.lnk $(B)/ole/exports.lnk \
                   tools/nestripnames.py tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @ole/olecli/olecli.lnk @$(B)/ole/exports.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/ole/olecli.map option resource=$(B)/ole/olecli.res file { $(OLOBJS) }
	python3 tools/nestripnames.py $@ OLECLI_
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/OLECLI.DLL
oleprobes: $(DOS)/OC1.EXE $(DOS)/OCSPY.DLL $(DOS)/OCSRV.EXE
dos: oleprobes
.PHONY: oleprobes

# ---- SHELL.DLL probes (tests/apps/shN.c; ARCHITECTURE.md 13): run as the
# shell on Windows 3.1 and with w16's SHELL.DLL (tests/shellprobe.sh)
SHPROBES := SH1 SH2 SH3 SH4 SH5 SH6 SH7 SH8 SH9 SH10 SH11 SH12 SH13 SH14 SH15 SH16
$(B)/tests/sh%.o: tests/apps/sh%.c tests/apps/sh%ref.h tests/apps/shprobe.h tests/apps/tklog.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
$(DOS)/SH%.EXE: $(B)/tests/start.o $(B)/tests/sh%.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/sh$*.map file { $(B)/tests/start.o $(B)/tests/sh$*.o } \
	    library shell.lib
shprobes: $(SHPROBES:%=$(DOS)/%.EXE)
dos: shprobes
.PHONY: shprobes

# ---- SHELL.DLL: w16's shell library (shell/shelldll/; ARCHITECTURE.md 13).
# Windows 3.x only: Windows 2.x has no SHELL.DLL. Large model, SS != DS.
SHCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -nt=SHELL_TEXT \
            -i=$(WATCOM)/h -i=$(WATCOM)/h/win
SHDLL_C  := util reg drag env hook icon exec about misc
SHDLL_O  := $(B)/shelldll/entry.o $(B)/shelldll/i4.o $(SHDLL_C:%=$(B)/shelldll/%.o)
$(B)/shelldll/%.o: shell/shelldll/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/shelldll/%.o: shell/shelldll/%.c shell/shelldll/shell.h
	@mkdir -p $(@D)
	$(WCC) $(SHCFLAGS) -i=$(B) -fo=$@ $<
$(B)/shelldll/about.o: $(B)/w16ver.h
$(B)/shelldll/shlogo.bmp: tools/mkaboutlogo.py tools/mklogo.py
	@mkdir -p $(@D)
	python3 -B tools/mkaboutlogo.py $@
# the version resource (3.1's numbers, w16's texts; setups compare it
# before they replace a library)
$(B)/shelldll/shellver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.103 --type 2 \
	    "CompanyName=w16 project" "FileDescription=Shell library" \
	    FileVersion=3.10 InternalName=SHELL \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=SHELL.DLL ProductName=w16 ProductVersion=3.10
$(B)/shelldll/shell.res: shell/shelldll/shell.rc shell/shelldll/shell.h $(B)/shelldll/shlogo.bmp \
                         $(B)/shelldll/shellver.bin
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/shelldll -i=$(B)/shelldll \
	    -fo=$@ $<
$(DOS)/SHELL.DLL: $(SHDLL_O) $(B)/shelldll/shell.res shell/shelldll/shell.lnk tools/nenoname.py
	@mkdir -p $(@D)
	$(WLINK) @shell/shelldll/shell.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shelldll/shell.map \
	    option resource=$(B)/shelldll/shell.res file { $(SHDLL_O) }
	python3 tools/nenoname.py $@ 104-128
	python3 tools/nemark.py $@ 3.10
shelldll: $(DOS)/SHELL.DLL
dos: $(DOS)/SHELL.DLL
.PHONY: shelldll
# ---- shell: NOTEPAD.EXE (Windows 3.1; shell/notepad, ARCHITECTURE.md 15.1) ----
NP_SRC  := main file find print help util
SHELL_NP  := $(B)/shell/start.o $(NP_SRC:%=$(B)/shell/notepad/%.o) $(B)/gdi/i4.o
shell: $(DOS)/NOTEPAD.EXE
$(B)/shell/res/notepad.ico: tools/npicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 -B tools/npicon.py $@
$(B)/shell/notepad/%.o: shell/notepad/%.c shell/notepad/notepad.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/notepad/notepad.res: shell/notepad/notepad.rc shell/notepad/notepad.h $(B)/shell/res/notepad.ico
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/notepad -i=$(B)/shell/res -fo=$@ $<
$(DOS)/NOTEPAD.EXE: $(SHELL_NP) $(B)/shell/notepad/notepad.res shell/notepad/notepad.lnk
	@mkdir -p $(@D)
	$(WLINK) @shell/notepad/notepad.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/notepad/notepad.map \
	    option resource=$(B)/shell/notepad/notepad.res file { $(SHELL_NP) }
install-tree: $(W16)/NOTEPAD.EXE
$(W16)/NOTEPAD.EXE: $(DOS)/NOTEPAD.EXE
	@mkdir -p $(@D)
	cp $< $@

# ---- the w16 VGA display driver's graphics (drivers/vga; no driver code
# yet): the OBM_ bitmaps, OIC_ icons and OCR_ cursors as .BMP/.ICO/.CUR
# under build/vga, drawn as text in drivers/vga/art (tools/vgaart.py)
VGAART_SRC := $(wildcard drivers/vga/art/*.txt)
vgaart: $(B)/vga/.stamp
$(B)/vga/.stamp: $(VGAART_SRC) tools/vgaart.py
	@mkdir -p $(@D)
	python3 -B tools/vgaart.py build drivers/vga/art $(B)/vga
	@touch $@
.PHONY: vgaart

# ---- MOUSE.DRV: w16's PS/2 mouse driver (drivers/mouse; README.md there)
$(B)/mouse/mouse.o: drivers/mouse/mouse.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(DOS)/MOUSE.DRV: $(B)/mouse/mouse.o drivers/mouse/mouse.lnk
	@mkdir -p $(@D)
	$(WLINK) @drivers/mouse/mouse.lnk name $@ option map=$(B)/mouse/mouse.map \
	    file { $(B)/mouse/mouse.o }
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/MOUSE.DRV
# MD1.EXE: the mouse driver's interface observed (tests/apps/md1.c; run by
# tests/mouseprobe.sh with Windows 3.1's MOUSE.DRV and with w16's)
$(B)/tests/md1.o: tests/apps/md1ref.h tests/apps/tklog.h
$(DOS)/MD1.EXE: $(B)/tests/start.o $(B)/tests/md1.o $(B)/tests/md1s.o tests/apps/app.lnk tests/apps/md1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/md1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/md1.map file { $(B)/tests/start.o $(B)/tests/md1.o $(B)/tests/md1s.o }
# MS2.COM: MS1 with INT 33h as well (tests/dos/ms2.asm; TK49 reads its log)
$(DOS)/MS2.COM: tests/dos/ms2.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
dos: $(DOS)/MD1.EXE $(DOS)/MS2.COM
# the install tree gets it too (build/w16/SYSTEM, assets/README.TXT)
install-tree: $(W16SYS)/MOUSE.DRV
$(W16SYS)/MOUSE.DRV: $(DOS)/MOUSE.DRV
	@mkdir -p $(@D)
	cp $< $@

# ---- MD2: MOUSE.DRV's open questions observed (drivers/mouse/README.md;
# findings and logs in tests/apps/md2logs/{a,b,c}/)
# A: GetSetMouseData. MD2A.EXE (tests/apps/md2a.c, md2ax.c); MS3A.DRV, a
# recording MOUSE in front of MOUSX, a renamed copy of the real driver
# (tests/apps/ms3a.asm); MS4A.COM, an APM BIOS that records its callers
# (tests/dos/ms4a.asm); tests/md2aprobe.sh
$(B)/tests/md2a.o: tests/apps/md2ax.c tests/apps/md1ref.h tests/apps/tklog.h
$(DOS)/MD2A.EXE: $(B)/tests/start.o $(B)/tests/md2a.o $(B)/tests/md2as.o $(B)/tests/md1s.o tests/apps/app.lnk tests/apps/md2a.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/md2a.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/md2a.map file { $(B)/tests/start.o $(B)/tests/md2a.o $(B)/tests/md2as.o $(B)/tests/md1s.o }
$(DOS)/MS3A.DRV: $(B)/tests/ms3a.o tests/apps/ms3a.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/ms3a.lnk name $@ option map=$(B)/tests/ms3a.map file { $(B)/tests/ms3a.o }
	python3 tools/nemark.py $@ 3.10
# B: PowerEventProc. MD2B.EXE (tests/apps/md2b.c); MS3B.COM, MS2 with INT
# 15h AH=53h (tests/dos/ms3b.asm); MS4B.COM, an APM BIOS with scheduled
# power events (tests/dos/ms4b.asm); MOUSEPT.DRV and MOUSEPF.DRV, test
# builds of w16's driver (-DPWRTRACE, -DPWRFAIL); tests/md2bprobe.sh
$(B)/tests/md2b.o: tests/apps/md1ref.h tests/apps/tklog.h
$(DOS)/MD2B.EXE: $(B)/tests/start.o $(B)/tests/md2b.o $(B)/tests/md1s.o tests/apps/app.lnk tests/apps/md2b.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/md2b.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/md2b.map file { $(B)/tests/start.o $(B)/tests/md2b.o $(B)/tests/md1s.o }
$(B)/mouse/mousept.o: drivers/mouse/mouse.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -DPWRTRACE -o $@ $<
$(B)/mouse/mousepf.o: drivers/mouse/mouse.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -DPWRTRACE -DPWRFAIL -o $@ $<
$(DOS)/MOUSEPT.DRV: $(B)/mouse/mousept.o drivers/mouse/mouse.lnk
	@mkdir -p $(@D)
	$(WLINK) @drivers/mouse/mouse.lnk name $@ option map=$(B)/mouse/mousept.map file { $< }
	python3 tools/nemark.py $@ 3.10
$(B)/mouse/mouselh.o: drivers/mouse/mouse.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -DLATEHOOK -o $@ $<
# MOUSELH.DRV: w16's driver enabling the device before it takes INT 74h,
# as Windows 3.1's does (a test build: tests/mousestress.sh -M lh)
$(DOS)/MOUSELH.DRV: $(B)/mouse/mouselh.o drivers/mouse/mouse.lnk
	@mkdir -p $(@D)
	$(WLINK) @drivers/mouse/mouse.lnk name $@ option map=$(B)/mouse/mouselh.map file { $< }
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/MOUSELH.DRV
$(DOS)/MOUSEPF.DRV: $(B)/mouse/mousepf.o drivers/mouse/mouse.lnk
	@mkdir -p $(@D)
	$(WLINK) @drivers/mouse/mouse.lnk name $@ option map=$(B)/mouse/mousepf.map file { $< }
	python3 tools/nemark.py $@ 3.10
# C: the packet after Enable. MD2C.EXE (tests/apps/md2c.c, md2cs.asm);
# MS3C.COM, packets of MD2C's choosing (tests/dos/ms3c.asm);
# tests/md2cprobe.sh, tests/md2cview.py
$(B)/tests/md2c.o: tests/apps/md1ref.h tests/apps/tklog.h
$(DOS)/MD2C.EXE: $(B)/tests/start.o $(B)/tests/md2c.o $(B)/tests/md2cs.o tests/apps/app.lnk tests/apps/md2c.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/md2c.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/md2c.map file { $(B)/tests/start.o $(B)/tests/md2c.o $(B)/tests/md2cs.o }
$(DOS)/MS3B.COM: tests/dos/ms3b.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/MS3C.COM: tests/dos/ms3c.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/MS4A.COM: tests/dos/ms4a.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
$(DOS)/MS4B.COM: tests/dos/ms4b.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
dos: $(DOS)/MD2A.EXE $(DOS)/MS3A.DRV $(DOS)/MS4A.COM $(DOS)/MD2B.EXE $(DOS)/MS3B.COM \
     $(DOS)/MS4B.COM $(DOS)/MOUSEPT.DRV $(DOS)/MOUSEPF.DRV $(DOS)/MD2C.EXE $(DOS)/MS3C.COM

# ---- COMM.DRV: w16's serial and parallel communications driver
# (drivers/comm; README.md there)
$(B)/comm/comm.o: drivers/comm/comm.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(DOS)/COMM.DRV: $(B)/comm/comm.o drivers/comm/comm.lnk
	@mkdir -p $(@D)
	$(WLINK) @drivers/comm/comm.lnk name $@ option map=$(B)/comm/comm.map \
	    file { $(B)/comm/comm.o }
	python3 tools/nenoname.py $@ 101
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/COMM.DRV
install-tree: $(W16SYS)/COMM.DRV
$(W16SYS)/COMM.DRV: $(DOS)/COMM.DRV
	@mkdir -p $(@D)
	cp $< $@
# CM1.EXE: the communications driver observed (tests/apps/cm1.c, md1s.asm's
# call thunk; run by tests/commprobe.sh with Windows 3.1's COMM.DRV and
# with w16's, tests/commhost.py at the far end of COM1)
$(B)/tests/cm1.o: tests/apps/cm1ref.h tests/apps/tklog.h
$(DOS)/CM1.EXE: $(B)/tests/start.o $(B)/tests/cm1.o $(B)/tests/md1s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/cm1.map file { $(B)/tests/start.o $(B)/tests/cm1.o $(B)/tests/md1s.o }
dos: $(DOS)/CM1.EXE
# ---- SYSTEM.DRV: w16's system driver (drivers/system; README.md there)
$(B)/system/system.o: drivers/system/system.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(DOS)/SYSTEM.DRV: $(B)/system/system.o drivers/system/system.lnk
	@mkdir -p $(@D)
	$(WLINK) @drivers/system/system.lnk name $@ option map=$(B)/system/system.map \
	    file { $(B)/system/system.o }
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/SYSTEM.DRV
install-tree: $(W16SYS)/SYSTEM.DRV
$(W16SYS)/SYSTEM.DRV: $(DOS)/SYSTEM.DRV
	@mkdir -p $(@D)
	cp $< $@
# ---- SYSTEM.DRV probes (drivers/system; README.md there): SY1.EXE calls
# every export (tests/apps/sy1.c; run by tests/sysprobe.sh with Windows
# 3.1's SYSTEM.DRV and with w16's); SYREC.DRV, a recording SYSTEM in front
# of SYSTGT, a renamed copy of the driver under test (tests/apps/syrec.asm)
$(B)/tests/sy1.o: tests/apps/sy1ref.h tests/apps/tklog.h
$(DOS)/SY1.EXE: $(B)/tests/start.o $(B)/tests/sy1.o $(B)/tests/sy1s.o $(B)/tests/kb1s.o tests/apps/app.lnk tests/apps/sy1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/sy1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/sy1.map file { $(B)/tests/start.o $(B)/tests/sy1.o $(B)/tests/sy1s.o $(B)/tests/kb1s.o }
$(DOS)/SYREC.DRV: $(B)/tests/syrec.o tests/apps/syrec.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/syrec.lnk name $@ option map=$(B)/tests/syrec.map file { $(B)/tests/syrec.o }
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/SY1.EXE $(DOS)/SYREC.DRV
# ---- MMSOUND.DRV: w16's sound driver, module SOUND (drivers/sound;
# README.md there), with its note table from tools/sndtables.py
$(B)/sound/sndtab.inc: tools/sndtables.py
	@mkdir -p $(@D)
	python3 tools/sndtables.py $@
$(B)/sound/sound.o: drivers/sound/sound.asm $(B)/sound/sndtab.inc
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -I$(B)/sound/ -o $@ $<
$(DOS)/MMSOUND.DRV: $(B)/sound/sound.o drivers/sound/sound.lnk
	@mkdir -p $(@D)
	$(WLINK) @drivers/sound/sound.lnk name $@ option map=$(B)/sound/sound.map \
	    file { $(B)/sound/sound.o }
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/MMSOUND.DRV
install-tree: $(W16SYS)/MMSOUND.DRV
$(W16SYS)/MMSOUND.DRV: $(DOS)/MMSOUND.DRV
	@mkdir -p $(@D)
	cp $< $@
# ---- TIMER.DRV: w16's multimedia timer driver, module TIMER (drivers/timer;
# README.md there; ARCHITECTURE.md 21)
$(B)/timer/timer.o: drivers/timer/timer.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/timer/timerver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.103 --type 3 --subtype 8 \
	    "CompanyName=w16 project" \
	    "FileDescription=Multimedia timer driver" \
	    FileVersion=3.10 InternalName=timer.drv \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=timer.drv ProductName=w16 ProductVersion=3.10
$(B)/timer/timer.res: drivers/timer/timer.rc $(B)/timer/timerver.bin
	@mkdir -p $(@D)
	cd $(B)/timer && $(WRC) -q -r -bt=windows -fo=timer.res $(CURDIR)/drivers/timer/timer.rc
$(DOS)/TIMER.DRV: $(B)/timer/timer.o $(B)/timer/timer.res drivers/timer/timer.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @drivers/timer/timer.lnk name $@ option map=$(B)/timer/timer.map \
	    option resource=$(B)/timer/timer.res file { $(B)/timer/timer.o }
	python3 tools/nemark.py $@ 3.10 8309 08
dos: $(DOS)/TIMER.DRV
install-tree: $(W16SYS)/TIMER.DRV
$(W16SYS)/TIMER.DRV: $(DOS)/TIMER.DRV
	@mkdir -p $(@D)
	cp $< $@
# ---- ADLIB.DRV: w16's driver for an AdLib's FM chip, module ADLIB
# (drivers/adlib; ARCHITECTURE.md 24.8). Model and segments as SB16.DRV's
ALCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -nt=AL_TEXT -i=$(WATCOM)/h -i=$(WATCOM)/h/win
ALOBJS := $(B)/adlib/adliba.o $(B)/adlib/adlib.o $(B)/adlib/fm.o $(B)/adlib/patches.o $(B)/gdi/i4.o
$(B)/adlib/%.o: drivers/adlib/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/adlib/%.o: drivers/adlib/%.c drivers/adlib/fm.h
	@mkdir -p $(@D)
	$(WCC) $(ALCFLAGS) -fo=$@ $<
$(B)/adlib/adlibver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 1.0.0.0 --type 3 --subtype 9 \
	    "CompanyName=w16 project" "FileDescription=AdLib FM synthesizer driver" \
	    FileVersion=1.0 InternalName=adlib.drv \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=adlib.drv ProductName=w16 ProductVersion=3.10
$(B)/adlib/adlib.res: drivers/adlib/adlib.rc $(B)/adlib/adlibver.bin
	cd $(B)/adlib && $(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=adlib.res $(CURDIR)/drivers/adlib/adlib.rc
$(DOS)/ADLIB.DRV: $(ALOBJS) $(B)/adlib/adlib.res drivers/adlib/adlib.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @drivers/adlib/adlib.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/adlib/adlib.map option resource=$(B)/adlib/adlib.res file { $(ALOBJS) }
	python3 tools/nemark.py $@ 3.10 8309 08
dos: $(DOS)/ADLIB.DRV
install-tree: $(W16SYS)/ADLIB.DRV
# ---- SB16.DRV: w16's Sound Blaster 16 driver, module SB16 (drivers/sb16;
# README.md there; ARCHITECTURE.md 24). Large model, SS != DS (it runs on
# its callers' stacks and at interrupt time); not in the default
# SYSTEM.INI (assets/README.TXT says how to enable it) ----
SB16CFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -nt=SB_TEXT -i=$(WATCOM)/h -i=$(WATCOM)/h/win
SB16OBJS := $(B)/sb16/sb16a.o $(B)/sb16/sb16.o $(B)/sb16/wave.o $(B)/sb16/midi.o $(B)/sb16/aux.o \
            $(B)/gdi/i4.o
$(B)/sb16/%.o: drivers/sb16/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/sb16/%.o: drivers/sb16/%.c drivers/sb16/sb16.h
	@mkdir -p $(@D)
	$(WCC) $(SB16CFLAGS) -fo=$@ $<
$(B)/sb16/sb16ver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 1.0.0.0 --type 3 --subtype 9 \
	    "CompanyName=w16 project" \
	    "FileDescription=Sound Blaster 16 driver" \
	    FileVersion=1.0 InternalName=sb16.drv \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=sb16.drv ProductName=w16 ProductVersion=3.10
$(B)/sb16/sb16.res: drivers/sb16/sb16.rc $(B)/sb16/sb16ver.bin
	@mkdir -p $(@D)
	cd $(B)/sb16 && $(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=sb16.res $(CURDIR)/drivers/sb16/sb16.rc
$(DOS)/SB16.DRV: $(SB16OBJS) $(B)/sb16/sb16.res drivers/sb16/sb16.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @drivers/sb16/sb16.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/sb16/sb16.map option resource=$(B)/sb16/sb16.res file { $(SB16OBJS) }
	python3 tools/nemark.py $@ 3.10 8309 08
dos: $(DOS)/SB16.DRV
install-tree: $(W16SYS)/SB16.DRV
# ---- MCIWAVE.DRV: w16's MCI driver for waveform audio, module MCIWAVE
# (drivers/mciwave; README.md there): large model, SS != DS (it runs on
# its callers' stacks and on its device tasks'); its command table from
# tools/mkmcitab.py's waveaudio one ----
MWCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -nt=MW_TEXT -i=$(WATCOM)/h -i=$(WATCOM)/h/win
MWOBJS := $(B)/mciwave/mwentry.o $(B)/mciwave/mciwave.o $(B)/ole/i4.o
$(B)/mciwave/%.o: drivers/mciwave/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/mciwave/%.o: drivers/mciwave/%.c drivers/mciwave/mciwave.h
	@mkdir -p $(@D)
	$(WCC) $(MWCFLAGS) -fo=$@ $<
$(B)/mciwave/mwtab.rc: tools/mkmcitab.py
	@mkdir -p $(@D)
	python3 tools/mkmcitab.py $@ WAVEAUDIO=MCIWAVE
$(B)/mciwave/mwver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 1.0.0.0 --type 3 --subtype 0 \
	    "CompanyName=w16 project" \
	    "FileDescription=MCI waveform audio driver" \
	    FileVersion=1.0 InternalName=mciwave.drv \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=mciwave.drv ProductName=w16 ProductVersion=3.10
$(B)/mciwave/mciwave.res: drivers/mciwave/mciwave.rc $(B)/mciwave/mwtab.rc $(B)/mciwave/mwver.bin
	@mkdir -p $(@D)
	cd $(B)/mciwave && $(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=mciwave.res $(CURDIR)/drivers/mciwave/mciwave.rc
$(DOS)/MCIWAVE.DRV: $(MWOBJS) $(B)/mciwave/mciwave.res drivers/mciwave/mciwave.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @drivers/mciwave/mciwave.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/mciwave/mciwave.map option resource=$(B)/mciwave/mciwave.res file { $(MWOBJS) }
	python3 tools/nemark.py $@ 3.10 8309 08
dos: $(DOS)/MCIWAVE.DRV
install-tree: $(W16SYS)/MCIWAVE.DRV
# ---- MCISEQ.DRV: w16's MCI driver for MIDI files, module MCISEQ
# (drivers/mciseq; README.md there): large model, SS != DS; the timer
# callback (mstimer.c) in a fixed segment of its own ----
MSOBJS := $(B)/mciseq/msentry.o $(B)/mciseq/mciseq.o $(B)/mciseq/mstimer.o $(B)/ole/i4.o
$(B)/mciseq/%.o: drivers/mciseq/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/mciseq/mciseq.o: drivers/mciseq/mciseq.c drivers/mciseq/mciseq.h
	@mkdir -p $(@D)
	$(WCC) $(subst MW_TEXT,MS_TEXT,$(MWCFLAGS)) -fo=$@ $<
$(B)/mciseq/mstimer.o: drivers/mciseq/mstimer.c drivers/mciseq/mciseq.h
	@mkdir -p $(@D)
	$(WCC) $(subst MW_TEXT,MS_FIX,$(MWCFLAGS)) -fo=$@ $<
$(B)/mciseq/msver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 1.0.0.0 --type 3 --subtype 0 \
	    "CompanyName=w16 project" \
	    "FileDescription=MCI MIDI sequencer driver" \
	    FileVersion=1.0 InternalName=mciseq.drv \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=mciseq.drv ProductName=w16 ProductVersion=3.10
$(B)/mciseq/mciseq.res: drivers/mciseq/mciseq.rc $(B)/mciseq/msver.bin
	@mkdir -p $(@D)
	cd $(B)/mciseq && $(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -fo=mciseq.res $(CURDIR)/drivers/mciseq/mciseq.rc
$(DOS)/MCISEQ.DRV: $(MSOBJS) $(B)/mciseq/mciseq.res drivers/mciseq/mciseq.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @drivers/mciseq/mciseq.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/mciseq/mciseq.map option resource=$(B)/mciseq/mciseq.res file { $(MSOBJS) }
	python3 tools/nemark.py $@ 3.10 8309 08
dos: $(DOS)/MCISEQ.DRV
install-tree: $(W16SYS)/MCISEQ.DRV
# VMTASK.386, the VM Task Manager's device (win386/vxd/vmtask.c;
# ARCHITECTURE.md 15.12): SYSTEM\VMTASK.386, named by the tree's SYSTEM.INI
install-tree: $(W16SYS)/VMTASK.386
$(W16SYS)/VMTASK.386: $(DOS)/VMTASK.386
	@mkdir -p $(@D)
	cp $< $@
# (VSBD.386, win386/vxd/vsbd.c: the card in 386 Enhanced mode)
dos: $(DOS)/VSBD.386
install-tree: $(W16SYS)/VSBD.386
$(W16SYS)/VSBD.386: $(DOS)/VSBD.386
	@mkdir -p $(@D)
	cp $< $@
$(W16SYS)/SB16.DRV $(W16SYS)/ADLIB.DRV $(W16SYS)/MCIWAVE.DRV $(W16SYS)/MCISEQ.DRV: $(W16SYS)/%: $(DOS)/%
	@mkdir -p $(@D)
	cp $< $@
# SBP.EXE, its playing probe (tests/sb16/sbp.c; tests/sb16/sbaudio.sh)
dos: $(DOS)/SBP.EXE
$(B)/sb16/tests/sbp.o: tests/sb16/sbp.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
SBPOBJS := $(B)/tests/start.o $(B)/sb16/tests/sbp.o $(B)/gdi/i4.o
$(DOS)/SBP.EXE: $(SBPOBJS) tests/apps/app.lnk tests/sb16/sbp.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/sb16/sbp.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/sb16/tests/sbp.map file { $(SBPOBJS) }
# ---- SN1.EXE: the sound driver observed (tests/apps/sn1.c; run by
# tests/soundprobe.sh with Windows 3.1's MMSOUND.DRV and with w16's)
$(B)/tests/sn1.o: tests/apps/sn1ref.h tests/apps/tklog.h
$(DOS)/SN1.EXE: $(B)/tests/start.o $(B)/tests/sn1.o $(B)/tests/sn1s.o $(B)/tests/kb1s.o tests/apps/app.lnk tests/apps/sn1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/sn1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/sn1.map file { $(B)/tests/start.o $(B)/tests/sn1.o $(B)/tests/sn1s.o $(B)/tests/kb1s.o }
dos: $(DOS)/SN1.EXE
# SNDREC.DRV: a recording SOUND in front of SOUNT, a renamed copy of the
# driver under test (tests/apps/sndrec.asm; tests/soundprobe.sh)
$(DOS)/SNDREC.DRV: $(B)/tests/sndrec.o tests/apps/sndrec.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/sndrec.lnk name $@ option map=$(B)/tests/sndrec.map file { $(B)/tests/sndrec.o }
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/SNDREC.DRV
# KRNLOG.DLL: a recording KERNEL for the sound driver under test, whose
# imports of KERNEL are renamed to KRNLOG (tests/apps/krnlog.c;
# tests/soundprobe.sh beep)
$(DOS)/KRNLOG.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/krnlog.o $(B)/tests/krnlogs.o \
                   tests/apps/dll.lnk tests/apps/krnlog.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/krnlog.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/krnlog.map file { $(B)/tests/dllstart.o $(B)/tests/dll/krnlog.o $(B)/tests/krnlogs.o }
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/KRNLOG.DLL
# WFWSETLG.DLL, NWSWRAP.DLL: what WfW's Network Setup and TCP/IP's setup DLL
# say to each other (tests/apps/nwslog.c, nwswrap.c; tests/nwslog.sh)
$(B)/tests/nwslog_s.o: tests/apps/nwslog.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(DOS)/WFWSETLG.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/nwslog.o $(B)/tests/nwslog_s.o tests/apps/nwslog.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/nwslog.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/nwslog.map file { $(B)/tests/dllstart.o $(B)/tests/dll/nwslog.o $(B)/tests/nwslog_s.o }
	python3 tools/nemark.py $@ 3.10
$(DOS)/NWSWRAP.DLL: $(B)/tests/dllstart.o $(B)/tests/dll/nwswrap.o tests/apps/nwswrap.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/nwswrap.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/nwswrap.map file { $(B)/tests/dllstart.o $(B)/tests/dll/nwswrap.o }
	python3 tools/nemark.py $@ 3.10
# COMMREC.DRV: a recording stand-in for COMM.DRV, in front of the real one
# renamed MCOM (tests/apps/commrec.c; tests/commusr.sh)
$(DOS)/COMMREC.DRV: $(B)/tests/dllstart.o $(B)/tests/dll/commrec.o \
                    tests/apps/dll.lnk tests/apps/commrec.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/commrec.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/commrec.map file { $(B)/tests/dllstart.o $(B)/tests/dll/commrec.o }
dos: $(DOS)/COMMREC.DRV
# CM2.EXE: USER's comm functions observed (tests/apps/cm2.c; tests/commusr.sh)
$(B)/tests/cm2.o: tests/apps/cm2ref.h tests/apps/tklog.h
$(DOS)/CM2.EXE: $(B)/tests/start.o $(B)/tests/cm2.o $(B)/tests/md1s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/cm2.map file { $(B)/tests/start.o $(B)/tests/cm2.o $(B)/tests/md1s.o }
dos: $(DOS)/CM2.EXE
# ---- KEYBOARD.DRV: w16's keyboard driver (drivers/keyboard; README.md there)
# KB1.EXE: every export called over all its inputs (tests/apps/kb1.c; run by
# tests/kbprobe.sh with Windows 3.1's KEYBOARD.DRV and with w16's)
$(B)/tests/kb1.o: tests/apps/kb1ref.h tests/apps/tklog.h
$(DOS)/KB1.EXE: $(B)/tests/start.o $(B)/tests/kb1.o $(B)/tests/md1s.o $(B)/tests/kb1s.o tests/apps/app.lnk tests/apps/kb1.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/kb1.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/kb1.map file { $(B)/tests/start.o $(B)/tests/kb1.o $(B)/tests/md1s.o $(B)/tests/kb1s.o }
dos: $(DOS)/KB1.EXE
# KBREC.DRV: a recording KEYBOARD in front of KBTARGET, a renamed copy of the
# driver under test (tests/apps/kbrec.asm; tests/kbprobe.sh)
$(DOS)/KBREC.DRV: $(B)/tests/kbrec.o tests/apps/kbrec.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/kbrec.lnk name $@ option map=$(B)/tests/kbrec.map file { $(B)/tests/kbrec.o }
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/KBREC.DRV
# KB2.EXE: keyboard messages and KBREC's and KB4's records under real
# input (tests/apps/kb2.c); KB4.COM: a real-mode TSR recording INT 9, INT
# 16h, INT 15h AH=4Fh (tests/dos/kb4.asm)
$(B)/tests/kb2.o: tests/apps/kb1ref.h tests/apps/tklog.h
$(DOS)/KB2.EXE: $(B)/tests/start.o $(B)/tests/kb2.o $(B)/tests/kb2s.o tests/apps/app.lnk tests/apps/kb2.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/kb2.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/kb2.map file { $(B)/tests/start.o $(B)/tests/kb2.o $(B)/tests/kb2s.o }
$(DOS)/KB4.COM: tests/dos/kb4.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
dos: $(DOS)/KB2.EXE $(DOS)/KB4.COM
# the driver: NASM, with the ANSI/OEM tables made by tools/kbtables.py
$(B)/keyboard/kbtables.inc: tools/kbtables.py
	@mkdir -p $(@D)
	python3 tools/kbtables.py $@
$(B)/keyboard/keyboard.o: drivers/keyboard/keyboard.asm $(B)/keyboard/kbtables.inc
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -I$(B)/keyboard/ -o $@ $<
$(DOS)/KEYBOARD.DRV: $(B)/keyboard/keyboard.o drivers/keyboard/keyboard.lnk
	@mkdir -p $(@D)
	$(WLINK) @drivers/keyboard/keyboard.lnk name $@ option map=$(B)/keyboard/keyboard.map \
	    file { $(B)/keyboard/keyboard.o }
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/KEYBOARD.DRV
# the install tree gets it too (build/w16/SYSTEM)
install-tree: $(W16SYS)/KEYBOARD.DRV
$(W16SYS)/KEYBOARD.DRV: $(DOS)/KEYBOARD.DRV
	@mkdir -p $(@D)
	cp $< $@

# COMMDLG.DLL and its probe (shell/commdlg/commdlg.mk)
include shell/commdlg/commdlg.mk
# COMMCTRL.DLL (shell/commctrl/commctrl.mk)
include shell/commctrl/commctrl.mk
include drivers/network/network.mk
# RECORDER.EXE and RECORDER.DLL (shell/recorder/recorder.mk)
include shell/recorder/recorder.mk
# MS5.COM: counts the idle calls (INT 28h, INT 2Fh 1689h) and INT 74h that
# reach real mode (tests/dos/ms5.asm; TK49 reads it)
$(DOS)/MS5.COM: tests/dos/ms5.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
dos: $(DOS)/MS5.COM
# VBELFB.COM: the VBE modes with a linear frame buffer shown as having it
# alone, no banked windows (tests/dos/vbelfb.asm; boot-test case svgacpl)
$(DOS)/VBELFB.COM: tests/dos/vbelfb.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
dos: $(DOS)/VBELFB.COM

# ---- VGA.DRV: w16's VGA display driver (drivers/vga; README.md there):
# C (large model, SS != DS, exports __loadds) and entry.asm, every segment
# fixed; resources from tools/vgares.py (w16's art from make vgaart, the
# configuration and stock-font data). build/vga/link.lnk names the objects
# so tests/vgaprobe.sh -m can relink them with other resources.
VCFLAGS := -q -bt=windows -ml -zu -zp1 -2 -s -zl -ox -wx -we -Idrivers/vga -Idrivers
VOBJS   := $(B)/vga/entry.o $(B)/vga/vga.o $(B)/vga/surf.o $(B)/vga/rop.o $(B)/vga/color.o \
           $(B)/vga/blt.o $(B)/vga/output.o $(B)/vga/text.o $(B)/vga/dib.o $(B)/vga/cursor.o \
           $(B)/vga/shadow.o $(B)/gdi/i4.o
$(B)/vga/entry.o: drivers/vga/entry.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/vga/%.o: drivers/vga/%.c drivers/vga/vga.h drivers/ddk.h
	@mkdir -p $(@D)
	$(WCC) $(VCFLAGS) -fo=$@ $<
$(B)/vga/vga.res: $(B)/vga/.stamp tools/vgares.py tools/fontc.py
	python3 -B tools/vgares.py $(B)/vga $@
$(B)/vga/link.lnk: drivers/vga/vga.lnk Makefile
	@mkdir -p $(@D)
	{ echo '@drivers/vga/vga.lnk'; echo 'file { $(VOBJS) }'; } > $@
$(DOS)/VGA.DRV: $(VOBJS) $(B)/vga/link.lnk $(B)/vga/vga.res tools/nenoname.py tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @$(B)/vga/link.lnk name $@ option map=$(B)/vga/vga.map \
	    option resource=$(B)/vga/vga.res
	python3 tools/nenoname.py $@ 501-502
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/VGA.DRV
install-tree: $(W16SYS)/VGA.DRV
$(W16SYS)/VGA.DRV: $(DOS)/VGA.DRV
	@mkdir -p $(@D)
	cp $< $@

# ---- TTY.DRV (Generic / Text Only) and ESCP.DRV (Epson ESC/P): drivers/tty,
# drivers/escp and what they share, drivers/prn (prn.h there) ----
PRNFLAGS := -q -bt=windows -ml -zu -zp1 -2 -s -zl -ox -wx -we -Idrivers/prn -Idrivers
PRNOBJS  := $(B)/prn/entry.o $(B)/prn/prn.o $(B)/prn/setup.o $(B)/gdi/i4.o
$(B)/prn/entry.o: drivers/prn/entry.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/prn/%.o: drivers/prn/%.c drivers/prn/prn.h drivers/ddk.h
	@mkdir -p $(@D)
	$(WCC) $(PRNFLAGS) -fo=$@ $<
$(B)/prn/tty.o: drivers/tty/tty.c drivers/prn/prn.h drivers/ddk.h
	@mkdir -p $(@D)
	$(WCC) $(PRNFLAGS) -fo=$@ $<
$(B)/prn/escp.o: drivers/escp/escp.c drivers/prn/prn.h drivers/ddk.h
	@mkdir -p $(@D)
	$(WCC) $(PRNFLAGS) -fo=$@ $<
$(DOS)/TTY.DRV: $(PRNOBJS) $(B)/prn/tty.o drivers/tty/tty.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @drivers/tty/tty.lnk name $@ option map=$(B)/prn/tty.map \
	    libpath $(WATCOM)/lib286/win file { $(PRNOBJS) $(B)/prn/tty.o }
	python3 tools/nemark.py $@ 3.10
$(DOS)/ESCP.DRV: $(PRNOBJS) $(B)/prn/escp.o drivers/escp/escp.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @drivers/escp/escp.lnk name $@ option map=$(B)/prn/escp.map \
	    libpath $(WATCOM)/lib286/win file { $(PRNOBJS) $(B)/prn/escp.o }
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/TTY.DRV $(DOS)/ESCP.DRV
install-tree: $(W16SYS)/TTY.DRV $(W16SYS)/ESCP.DRV $(W16SYS)/CONTROL.INF
$(W16SYS)/TTY.DRV: $(DOS)/TTY.DRV
	@mkdir -p $(@D)
	cp $< $@
$(W16SYS)/ESCP.DRV: $(DOS)/ESCP.DRV
	@mkdir -p $(@D)
	cp $< $@
$(W16SYS)/CONTROL.INF: assets/CONTROL.INF
	@mkdir -p $(@D)
	sed 's/$$/\r/' $< > $@

# ---- PSCRIPT.DRV: w16's PostScript printer driver (drivers/pscript; ps.h
# there): C (large model, SS != DS, exports __loadds) and entry.asm.
PSCFLAGS := -q -bt=windows -ml -zu -zp1 -2 -s -zl -ox -wx -we -Idrivers/pscript -Idrivers
PSOBJS  := $(B)/pscript/entry.o $(B)/pscript/ps.o $(B)/pscript/out.o $(B)/pscript/draw.o \
           $(B)/pscript/text.o $(B)/pscript/devmode.o $(B)/gdi/i4.o
$(B)/pscript/entry.o: drivers/pscript/entry.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/pscript/%.o: drivers/pscript/%.c drivers/pscript/ps.h drivers/ddk.h
	@mkdir -p $(@D)
	$(WCC) $(PSCFLAGS) -fo=$@ $<
$(DOS)/PSCRIPT.DRV: $(PSOBJS) drivers/pscript/pscript.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @drivers/pscript/pscript.lnk name $@ option map=$(B)/pscript/pscript.map \
	    libpath $(WATCOM)/lib286/win file { $(PSOBJS) }
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/PSCRIPT.DRV
install-tree: $(W16SYS)/PSCRIPT.DRV
$(W16SYS)/PSCRIPT.DRV: $(DOS)/PSCRIPT.DRV
	@mkdir -p $(@D)
	cp $< $@

# ---- SVGA.DRV: w16's Super VGA display driver (drivers/svga; README.md
# there): VGA.DRV's sources built again with SVGA defined, the VBE code and
# the packed-pixel modes; VGA.DRV's resources. In the install tree, not
# named by its SYSTEM.INI (the Display applet chooses it).
SVCFLAGS := $(VCFLAGS) -dSVGA -Idrivers/svga
SVOBJS  := $(B)/vga/entry.o $(patsubst %,$(B)/svga/v%.o,vga surf rop color blt output text dib cursor shadow) \
           $(patsubst %,$(B)/svga/%.o,vbe pkscr pkblt pkobj pkdib pkcur svgaasm) $(B)/gdi/i4.o
SVHDRS  := drivers/vga/vga.h drivers/svga/svga.h
$(B)/svga/v%.o: drivers/vga/%.c $(SVHDRS)
	@mkdir -p $(@D)
	$(WCC) $(SVCFLAGS) -fo=$@ $<
$(B)/svga/%.o: drivers/svga/%.c $(SVHDRS)
	@mkdir -p $(@D)
	$(WCC) $(SVCFLAGS) -fo=$@ $<
$(B)/svga/svgaasm.o: drivers/svga/svgaasm.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/svga/link.lnk: drivers/svga/svga.lnk Makefile
	@mkdir -p $(@D)
	{ echo '@drivers/svga/svga.lnk'; echo 'file { $(SVOBJS) }'; } > $@
$(DOS)/SVGA.DRV: $(SVOBJS) $(B)/svga/link.lnk $(B)/vga/vga.res tools/nenoname.py tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @$(B)/svga/link.lnk name $@ option map=$(B)/svga/svga.map \
	    option resource=$(B)/vga/vga.res
	python3 tools/nenoname.py $@ 501-502
	python3 tools/nemark.py $@ 3.10
dos: $(DOS)/SVGA.DRV
install-tree: $(W16SYS)/SVGA.DRV
$(W16SYS)/SVGA.DRV: $(DOS)/SVGA.DRV
	@mkdir -p $(@D)
	cp $< $@

# MD3.EXE: the mouse stress probe (tests/apps/md3.c, tests/mousestress.sh)
$(B)/tests/md3.o: tests/apps/md1ref.h tests/apps/tklog.h
$(DOS)/MD3.EXE: $(B)/tests/start.o $(B)/tests/md3.o tests/apps/app.lnk tests/apps/md3.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/md3.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/md3.map file { $(B)/tests/start.o $(B)/tests/md3.o }
dos: $(DOS)/MD3.EXE

# VX9.COM (tests/dos/vx9.asm, the generic VX%.COM rule) and VX9A.EXE: a
# task's exit as DOS sees it in 386 Enhanced mode (tests/vx9run.sh)
$(B)/tests/vx9a.o: tests/apps/vx3ref.h tests/apps/tklog.h
$(DOS)/VX9A.EXE: $(B)/tests/start.o $(B)/tests/vx9a.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vx9a.map file { $(B)/tests/start.o $(B)/tests/vx9a.o }
vxprobes: $(DOS)/VX9.COM $(DOS)/VX9A.EXE $(DOS)/TK51C.EXE
# VX10.EXE: the DOS box API spy (tests/apps/vx10.c, tests/vx10run.sh)
$(B)/tests/vx10.o: tests/apps/vx3ref.h tests/apps/tklog.h
$(DOS)/VX10.EXE: $(B)/tests/start.o $(B)/tests/vx10.o $(B)/tests/vx10s.o tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/vx10.map file { $(B)/tests/start.o $(B)/tests/vx10.o $(B)/tests/vx10s.o }
vxprobes: $(DOS)/VX10.EXE

# Control Panel in the install tree: CONTROL.EXE in the Windows directory,
# MAIN.CPL in SYSTEM, as on 3.1
install-tree: $(W16)/CONTROL.EXE $(W16SYS)/MAIN.CPL $(W16SYS)/CPWIN386.CPL $(W16SYS)/DISPCPL.CPL \
              $(W16SYS)/W16CPL.CPL $(W16SYS)/DRIVERS.CPL $(W16SYS)/SND.CPL
$(W16)/CONTROL.EXE: $(DOS)/CONTROL.EXE
	@mkdir -p $(@D)
	cp $< $@
$(W16SYS)/MAIN.CPL: $(DOS)/MAIN.CPL
	@mkdir -p $(@D)
	cp $< $@
$(W16SYS)/DRIVERS.CPL: $(DOS)/DRIVERS.CPL
	@mkdir -p $(@D)
	cp $< $@
$(W16SYS)/SND.CPL: $(DOS)/SND.CPL
	@mkdir -p $(@D)
	cp $< $@
$(W16SYS)/DISPCPL.CPL: $(DOS)/DISPCPL.CPL
	@mkdir -p $(@D)
	cp $< $@
$(W16SYS)/CPWIN386.CPL: $(DOS)/CPWIN386.CPL
	@mkdir -p $(@D)
	cp $< $@
$(W16SYS)/W16CPL.CPL: $(DOS)/W16CPL.CPL
	@mkdir -p $(@D)
	cp $< $@

# ---- OLESVR (ole/olesvr/; ARCHITECTURE.md 16) and its probes ----
# OS1 (a logging OLE server), OS2 (driver: OLE and raw DDE client) and
# the fake WINSOCK.DLL of the W32WS probes (tests/win32s/wsfake.c)
$(B)/tests/wsfake.o: tests/win32s/wsfake.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
$(B)/tests/WINSOCK.DLL: $(B)/tests/dllstart.o $(B)/tests/wsfake.o tests/apps/dll.lnk tests/win32s/wsfake.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/win32s/wsfake.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/tests/wsfake.map file { $(B)/tests/dllstart.o $(B)/tests/wsfake.o }
# OSSPY.DLL (system-wide DDE spy, shared log C:\OS.LOG); tests/olesvrscen.sh
OSPROBES := $(DOS)/OSSPY.DLL $(DOS)/OS1.EXE $(DOS)/OS2.EXE
osprobes: $(OSPROBES)
dos: $(OSPROBES)
.PHONY: osprobes
$(B)/olesvr/tests/osspy.o: tests/olesvr/osspy.c tests/olesvr/osspy.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
$(B)/olesvr/tests/%.o: tests/olesvr/%.c tests/olesvr/osspy.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
$(DOS)/OSSPY.DLL: $(B)/tests/dllstart.o $(B)/olesvr/tests/osspy.o tests/apps/dll.lnk tests/olesvr/osspy.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/olesvr/osspy.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/olesvr/tests/osspy.map \
	    file { $(B)/tests/dllstart.o $(B)/olesvr/tests/osspy.o }
$(DOS)/OS1.EXE $(DOS)/OS2.EXE: $(DOS)/OS%.EXE: $(B)/tests/start.o $(B)/olesvr/tests/os%.o \
                tests/apps/app.lnk tests/olesvr/os.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/olesvr/os.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/olesvr/tests/os$*.map file { $(B)/tests/start.o $(B)/olesvr/tests/os$*.o }
# ---- DDEML.DLL (shell/ddeml/; ARCHITECTURE.md, DDEML): large model, SS !=
# DS (it runs on its callers' stacks), every entry loads its DS ----
DMLCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -nt=DDEML_TEXT -i=$(WATCOM)/h -i=$(WATCOM)/h/win
DMLOBJS   := $(B)/ddeml/entry.o $(B)/ddeml/inst.o $(B)/ddeml/hsz.o $(B)/ddeml/data.o \
             $(B)/ddeml/conv.o $(B)/ddeml/mon.o
ddeml: $(DOS)/DDEML.DLL
dos: $(DOS)/DDEML.DLL
.PHONY: ddeml
$(B)/ddeml/%.o: shell/ddeml/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/ddeml/%.o: shell/ddeml/%.c shell/ddeml/ddeml.h
	@mkdir -p $(@D)
	$(WCC) $(DMLCFLAGS) -fo=$@ $<
$(B)/ddeml/ddemlver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.103 --type 2 \
	    "CompanyName=w16 project" "FileDescription=DDE Management Library" \
	    FileVersion=3.10 InternalName=DDEML \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=DDEML.DLL ProductName=w16 ProductVersion=3.10
$(B)/ddeml/ddeml.res: shell/ddeml/ddeml.rc $(B)/ddeml/ddemlver.bin
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=$(B)/ddeml -fo=$@ $<
$(DOS)/DDEML.DLL: $(DMLOBJS) $(B)/ddeml/ddeml.res shell/ddeml/ddeml.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/ddeml/ddeml.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/ddeml/ddeml.map option resource=$(B)/ddeml/ddeml.res file { $(DMLOBJS) }
	python3 tools/nemark.py $@ 3.00
install-tree: $(W16SYS)/DDEML.DLL
$(W16SYS)/DDEML.DLL: $(DOS)/DDEML.DLL
	@mkdir -p $(@D)
	cp $< $@
# ---- DDEML probes (tests/ddeml/; ARCHITECTURE.md, DDEML) ----
# DM.EXE: DDEML client/server/monitor and raw-DDE peer, logging through
# OSSPY.DLL (tests/olesvr); tests/ddeml/dmrun.sh, tests/ddemlscen.sh
dmprobes: $(DOS)/DM.EXE $(DOS)/OSSPY.DLL
dos: $(DOS)/DM.EXE
.PHONY: dmprobes
$(B)/ddeml/tests/dm.o: tests/ddeml/dm.c tests/olesvr/osspy.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
$(DOS)/DM.EXE: $(B)/tests/start.o $(B)/ddeml/tests/dm.o tests/apps/app.lnk tests/ddeml/dm.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/ddeml/dm.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/ddeml/tests/dm.map file { $(B)/tests/start.o $(B)/ddeml/tests/dm.o }
# ---- LZEXPAND.DLL (shell/lzexpand/; ARCHITECTURE.md, LZEXPAND): large
# model, SS != DS (it runs on its callers' stacks), every entry loads its DS
LZXCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -nt=LZEXPAND_TEXT -i=$(WATCOM)/h -i=$(WATCOM)/h/win
LZXOBJS   := $(B)/lzexpand/entry.o $(B)/lzexpand/lzexp.o
lzexpand: $(DOS)/LZEXPAND.DLL
dos: $(DOS)/LZEXPAND.DLL
.PHONY: lzexpand
$(B)/lzexpand/%.o: shell/lzexpand/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/lzexpand/%.o: shell/lzexpand/%.c shell/lzexpand/lzexpand.h
	@mkdir -p $(@D)
	$(WCC) $(LZXCFLAGS) -fo=$@ $<
$(B)/lzexpand/lzver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.103 --type 2 \
	    "CompanyName=w16 project" "FileDescription=File expansion library" \
	    FileVersion=3.10 InternalName=LZEXPAND \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=LZEXPAND.DLL ProductName=w16 ProductVersion=3.10
$(B)/lzexpand/lzexpand.res: shell/lzexpand/lzexpand.rc $(B)/lzexpand/lzver.bin
	@mkdir -p $(@D)
	cd $(B)/lzexpand && $(WRC) -q -r -bt=windows -fo=lzexpand.res $(CURDIR)/shell/lzexpand/lzexpand.rc
$(DOS)/LZEXPAND.DLL: $(LZXOBJS) $(B)/lzexpand/lzexpand.res shell/lzexpand/lzexpand.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/lzexpand/lzexpand.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/lzexpand/lzexpand.map option resource=$(B)/lzexpand/lzexpand.res file { $(LZXOBJS) }
	python3 tools/nemark.py $@ 3.00 8301 08
install-tree: $(W16SYS)/LZEXPAND.DLL
$(W16SYS)/LZEXPAND.DLL: $(DOS)/LZEXPAND.DLL
	@mkdir -p $(@D)
	cp $< $@
# ---- PBRUSH.DLL (shell/pbrush/vbm.c): Paintbrush's virtual bitmap
# manager, large model, SS != DS, every entry loads its DS (as VER.DLL)
PBVCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -nt=PBV_TEXT -i=$(WATCOM)/h -i=$(WATCOM)/h/win
PBVOBJS   := $(B)/pbrush/vbment.o $(B)/pbrush/vbm.o $(B)/pbrush/i4.o
dos: $(DOS)/PBRUSH.DLL
$(B)/pbrush/vbment.o: shell/pbrush/vbment.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/pbrush/i4.o: ole/olecli/i4.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/pbrush/vbm.o: shell/pbrush/vbm.c
	@mkdir -p $(@D)
	$(WCC) $(PBVCFLAGS) -fo=$@ $<
$(DOS)/PBRUSH.DLL: $(PBVOBJS) shell/pbrush/pbrushv.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/pbrush/pbrushv.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/pbrush/pbrushv.map file { $(PBVOBJS) }
	python3 tools/nemark.py $@ 3.00
# ---- shell: SOUNDREC.EXE (shell/soundrec), w16's Sound Recorder: in the
# Windows directory as on 3.1 ----
SR_NAMES := main ctrls wave file edit server
SHELL_SR := $(B)/shell/start.o $(B)/ole/i4.o $(SR_NAMES:%=$(B)/shell/soundrec/%.o)
shell: $(DOS)/SOUNDREC.EXE
dos: $(DOS)/SOUNDREC.EXE
$(B)/shell/soundrec/%.o: shell/soundrec/%.c shell/soundrec/soundrec.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/res/soundrec.ico: tools/mksricon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mksricon.py $@
$(B)/shell/soundrec/srver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.0 --type 1 \
	    "CompanyName=w16 project" "FileDescription=Sound Recorder" \
	    FileVersion=3.10 InternalName=SOUNDREC \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=SOUNDREC.EXE ProductName=w16 ProductVersion=3.10
$(B)/shell/soundrec/soundrec.res: shell/soundrec/soundrec.rc shell/soundrec/soundrec.h \
                                  $(B)/shell/res/soundrec.ico $(B)/shell/soundrec/srver.bin
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/soundrec -i=$(B)/shell/res \
	    -i=$(B)/shell/soundrec -fo=$@ $<
$(DOS)/SOUNDREC.EXE: $(SHELL_SR) $(B)/shell/soundrec/soundrec.res shell/soundrec/soundrec.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/soundrec/soundrec.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/soundrec/soundrec.map \
	    option resource=$(B)/shell/soundrec/soundrec.res file { $(SHELL_SR) }
	python3 tools/nemark.py $@ 3.10
install-tree: $(W16)/SOUNDREC.EXE
$(W16)/SOUNDREC.EXE: $(DOS)/SOUNDREC.EXE
	@mkdir -p $(@D)
	cp $< $@
# ---- shell: DRWATSON.EXE (shell/drwatson), w16's Dr. Watson ----
SHELL_DW := $(B)/shell/start.o $(B)/ole/i4.o $(patsubst %,$(B)/shell/drwatson/%.o,main report fault disasm hook)
shell: $(DOS)/DRWATSON.EXE
dos: $(DOS)/DRWATSON.EXE
$(B)/shell/drwatson/%.o: shell/drwatson/%.c shell/drwatson/drwatson.h shell/drwatson/disasm.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/drwatson/hook.o: shell/drwatson/hook.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
$(B)/shell/res/drwatson.ico: tools/mkdwicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mkdwicon.py $@
$(B)/shell/drwatson/dwver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.0 --type 1 \
	    "CompanyName=w16 project" "FileDescription=Fault reports" \
	    FileVersion=3.10 InternalName=DRWATSON \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=DRWATSON.EXE ProductName=w16 ProductVersion=3.10
$(B)/shell/drwatson/drwatson.res: shell/drwatson/drwatson.rc shell/drwatson/drwatson.h \
                                  $(B)/shell/res/drwatson.ico $(B)/shell/drwatson/dwver.bin
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/drwatson -i=$(B)/shell/res \
	    -i=$(B)/shell/drwatson -fo=$@ $<
$(DOS)/DRWATSON.EXE: $(SHELL_DW) $(B)/shell/drwatson/drwatson.res shell/drwatson/drwatson.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/drwatson/drwatson.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/drwatson/drwatson.map \
	    option resource=$(B)/shell/drwatson/drwatson.res file { $(SHELL_DW) }
	python3 tools/nemark.py $@ 3.10
install-tree: $(W16)/DRWATSON.EXE
$(W16)/DRWATSON.EXE: $(DOS)/DRWATSON.EXE
	@mkdir -p $(@D)
	cp $< $@
# its disassembler, on the host, against what Windows 3.1's printed
$(B)/host/dwdis: tests/host/dwdis.c shell/drwatson/disasm.c shell/drwatson/disasm.h
	@mkdir -p $(@D)
	$(HOSTCC) -O1 -Wall -DDW_HOST -o $@ tests/host/dwdis.c shell/drwatson/disasm.c
dwdis-check: $(B)/host/dwdis
	$(B)/host/dwdis tests/scripts/dwdis.tsv
test: dwdis-check
.PHONY: dwdis-check
# DWT.EXE and DWTF.EXE (the same program, the module that fails):
# failures for Dr. Watson (tests/apps/dwt.c; tests/drwatson.sh)
DWTOBJS := $(B)/shell/start.o $(B)/ole/i4.o $(B)/tests/dwt.o $(B)/tests/dwts.o
dos: $(DOS)/DWT.EXE $(DOS)/DWTF.EXE
$(DOS)/DWT.EXE $(DOS)/DWTF.EXE: $(DOS)/%.EXE: $(DWTOBJS) tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option modname=$* option map=$(B)/tests/$*.map file { $(DWTOBJS) }
# MCIWND.EXE: the windows MCI drivers leave behind (tests/apps/mciwnd.c)
dos: $(DOS)/MCIWND.EXE
MCIWNDOBJS := $(B)/shell/start.o $(B)/ole/i4.o $(B)/tests/mciwnd.o
$(DOS)/MCIWND.EXE: $(MCIWNDOBJS) tests/apps/app.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/apps/app.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option modname=MCIWND library mmsystem.lib \
	    option map=$(B)/tests/mciwnd.map file { $(MCIWNDOBJS) }
# ---- shell: PACKAGER.EXE (shell/packager), w16's Object Packager ----
SHELL_PK := $(B)/shell/start.o $(B)/ole/i4.o \
            $(patsubst %,$(B)/shell/packager/%.o,main package thing object run pane dialogs server)
shell: $(DOS)/PACKAGER.EXE
dos: $(DOS)/PACKAGER.EXE
$(B)/shell/packager/%.o: shell/packager/%.c shell/packager/packager.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/res/packager.ico: tools/mkpkicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mkpkicon.py $@ $(@D)/pkdoc.ico $(@D)/pksplit.cur
$(B)/shell/packager/pkver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.0 --type 1 \
	    "CompanyName=w16 project" "FileDescription=Object Packager" \
	    FileVersion=3.10 InternalName=PACKAGER \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=PACKAGER.EXE ProductName=w16 ProductVersion=3.10
$(B)/shell/packager/packager.res: shell/packager/packager.rc shell/packager/packager.h \
                                  $(B)/shell/res/packager.ico $(B)/shell/packager/pkver.bin
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/packager -i=$(B)/shell/res \
	    -i=$(B)/shell/packager -fo=$@ $<
$(DOS)/PACKAGER.EXE: $(SHELL_PK) $(B)/shell/packager/packager.res shell/packager/packager.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/packager/packager.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/packager/packager.map \
	    option resource=$(B)/shell/packager/packager.res file { $(SHELL_PK) }
	python3 tools/nemark.py $@ 3.10
install-tree: $(W16)/PACKAGER.EXE
$(W16)/PACKAGER.EXE: $(DOS)/PACKAGER.EXE
	@mkdir -p $(@D)
	cp $< $@
# ---- shell: MPLAYER.EXE (shell/mplayer), w16's Media Player ----
SHELL_MP := $(B)/shell/start.o $(B)/ole/i4.o $(patsubst %,$(B)/shell/mplayer/%.o,main device play ctrls scale)
shell: $(DOS)/MPLAYER.EXE
dos: $(DOS)/MPLAYER.EXE
$(B)/shell/mplayer/%.o: shell/mplayer/%.c shell/mplayer/mplayer.h shell/mplayer/scale.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/res/mplayer.ico: tools/mkmpicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mkmpicon.py $@
$(B)/shell/mplayer/mpver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.0 --type 1 \
	    "CompanyName=w16 project" "FileDescription=Media Player" \
	    FileVersion=3.10 InternalName=MPLAYER \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=MPLAYER.EXE ProductName=w16 ProductVersion=3.10
$(B)/shell/mplayer/mplayer.res: shell/mplayer/mplayer.rc shell/mplayer/mplayer.h \
                                $(B)/shell/res/mplayer.ico $(B)/shell/mplayer/mpver.bin
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/mplayer -i=$(B)/shell/res \
	    -i=$(B)/shell/mplayer -fo=$@ $<
$(DOS)/MPLAYER.EXE: $(SHELL_MP) $(B)/shell/mplayer/mplayer.res shell/mplayer/mplayer.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/mplayer/mplayer.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/mplayer/mplayer.map \
	    option resource=$(B)/shell/mplayer/mplayer.res file { $(SHELL_MP) }
	python3 tools/nemark.py $@ 3.10
install-tree: $(W16)/MPLAYER.EXE
$(W16)/MPLAYER.EXE: $(DOS)/MPLAYER.EXE
	@mkdir -p $(@D)
	cp $< $@
# its scale, on the host
$(B)/host/mpscale: tests/host/mpscale.c shell/mplayer/scale.c shell/mplayer/scale.h
	@mkdir -p $(@D)
	$(HOSTCC) -O1 -Wall -DMP_HOST -o $@ tests/host/mpscale.c shell/mplayer/scale.c
test: $(B)/host/mpscale mpscale-check
mpscale-check: $(B)/host/mpscale
	$(B)/host/mpscale
.PHONY: mpscale-check
# ---- shell: PBRUSH.EXE (shell/pbrush; ARCHITECTURE.md 15), w16's Paintbrush
PB_NAMES := main tools canvas file cutout text view dialogs print ole
SHELL_PB := $(B)/shell/start.o $(B)/shell/write/i4.o $(PB_NAMES:%=$(B)/shell/pbrush/%.o)
PB_HDRS  := shell/pbrush/pbrush.h
shell: $(DOS)/PBRUSH.EXE
dos: $(DOS)/PBRUSH.EXE
$(B)/shell/pbrush/%.o: shell/pbrush/%.c $(PB_HDRS)
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/res/pbrush.ico: tools/mkpbicon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/mkpbicon.py $@
$(B)/shell/res/pbtools.bmp: tools/mkpbtools.py
	@mkdir -p $(@D)
	python3 tools/mkpbtools.py $@
$(B)/shell/pbrush/pbrush.res: shell/pbrush/pbrush.rc $(PB_HDRS) $(B)/shell/res/pbrush.ico $(B)/shell/res/pbtools.bmp
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/pbrush -i=$(B)/shell/res -fo=$@ $<
$(DOS)/PBRUSH.EXE: $(SHELL_PB) $(B)/shell/pbrush/pbrush.res shell/pbrush/pbrush.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/pbrush/pbrush.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/pbrush/pbrush.map \
	    option resource=$(B)/shell/pbrush/pbrush.res file { $(SHELL_PB) }
	python3 tools/nemark.py $@ 3.10
install-tree: $(W16)/PBRUSH.EXE
$(W16)/PBRUSH.EXE: $(DOS)/PBRUSH.EXE
	@mkdir -p $(@D)
	cp $< $@
install-tree: $(W16)/PBRUSH.DLL
$(W16)/PBRUSH.DLL: $(DOS)/PBRUSH.DLL
	@mkdir -p $(@D)
	cp $< $@

# ---- VER.DLL (shell/ver/; ARCHITECTURE.md, VER): large model, SS != DS
# (it runs on its callers' stacks), every entry loads its DS
VERCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -nt=VER_TEXT -i=$(WATCOM)/h -i=$(WATCOM)/h/win
VEROBJS   := $(B)/ver/entry.o $(B)/ver/ver.o
ver: $(DOS)/VER.DLL
dos: $(DOS)/VER.DLL
.PHONY: ver
$(B)/ver/%.o: shell/ver/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/ver/%.o: shell/ver/%.c shell/ver/ver.h
	@mkdir -p $(@D)
	$(WCC) $(VERCFLAGS) -fo=$@ $<
$(B)/ver/verver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.103 --type 2 \
	    "CompanyName=w16 project" \
	    "FileDescription=Version checking and file installation library" \
	    FileVersion=3.10 InternalName=VER \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=VER.DLL ProductName=w16 ProductVersion=3.10
$(B)/ver/ver.res: shell/ver/ver.rc $(B)/ver/verver.bin
	@mkdir -p $(@D)
	cd $(B)/ver && $(WRC) -q -r -bt=windows -fo=ver.res $(CURDIR)/shell/ver/ver.rc
$(DOS)/VER.DLL: $(VEROBJS) $(B)/ver/ver.res shell/ver/ver.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/ver/ver.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/ver/ver.map option resource=$(B)/ver/ver.res file { $(VEROBJS) }
	python3 tools/nemark.py $@ 3.00 8301 08
install-tree: $(W16SYS)/VER.DLL
$(W16SYS)/VER.DLL: $(DOS)/VER.DLL
	@mkdir -p $(@D)
	cp $< $@
# ---- WINSOCK.DLL and WSASRV.EXE: Windows Sockets over WSOCK.386
# (shell/winsock, shell/wsasrv; ARCHITECTURE.md 12.36). Large model, SS !=
# DS. Not in the install tree yet ----
WSK16CFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -nt=WS_TEXT -i=$(WATCOM)/h -i=$(WATCOM)/h/win
WSK16OBJS   := $(B)/winsock/entry.o $(B)/winsock/sock.o $(B)/winsock/names.o $(B)/winsock/i4.o
winsock: $(DOS)/WINSOCK.DLL $(DOS)/WSASRV.EXE
dos: winsock
.PHONY: winsock
$(B)/winsock/i4.o: ole/olecli/i4.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/winsock/%.o: shell/winsock/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/winsock/%.o: shell/winsock/%.c shell/winsock/ws.h
	@mkdir -p $(@D)
	$(WCC) $(WSK16CFLAGS) -fo=$@ $<
$(B)/winsock/winsockver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.11.0.160 --type 2 \
	    "CompanyName=the w16 contributors" "FileDescription=Windows Sockets 1.1" \
	    FileVersion=3.11 InternalName=WINSOCK \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=WINSOCK.DLL ProductName=w16 ProductVersion=3.11
$(B)/winsock/winsock.res: shell/winsock/winsock.rc $(B)/winsock/winsockver.bin
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=$(B)/winsock -fo=$@ $<
$(DOS)/WINSOCK.DLL: $(WSK16OBJS) $(B)/winsock/winsock.res shell/winsock/winsock.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/winsock/winsock.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/winsock/winsock.map option resource=$(B)/winsock/winsock.res file { $(WSK16OBJS) }
	python3 tools/nemark.py $@ 3.10
$(B)/shell/wsasrv/wsasrv.o: shell/wsasrv/wsasrv.c shell/winsock/ws.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/wsasrv/wsasrvver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.11.0.160 --type 1 \
	    "CompanyName=the w16 contributors" "FileDescription=Windows Sockets request server" \
	    FileVersion=3.11 InternalName=WSASRV \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=WSASRV.EXE ProductName=w16 ProductVersion=3.11
$(B)/shell/wsasrv/wsasrv.res: shell/wsasrv/wsasrv.rc $(B)/shell/wsasrv/wsasrvver.bin
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=$(B)/shell/wsasrv -fo=$@ $<
$(DOS)/WSASRV.EXE: $(B)/shell/start.o $(B)/shell/wsasrv/wsasrv.o $(B)/shell/wsasrv/wsasrv.res shell/wsasrv/wsasrv.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/wsasrv/wsasrv.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/wsasrv/wsasrv.map \
	    option resource=$(B)/shell/wsasrv/wsasrv.res file { $(B)/shell/start.o $(B)/shell/wsasrv/wsasrv.o }
	python3 tools/nemark.py $@ 3.10
# ---- CARDS.DLL (shell/cards/; ARCHITECTURE.md 25): the playing-card
# library of Windows for Workgroups 3.11's interface with w16's own deck
# (tools/mkcards.py writes the bitmaps, their .rc lines and the animation
# table); large model, SS != DS, every entry loads its DS
CARDSCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -nt=CARDS_TEXT -i=$(WATCOM)/h -i=$(WATCOM)/h/win
CARDSOBJS   := $(B)/cards/entry.o $(B)/cards/cards.o
cards: $(DOS)/CARDS.DLL
dos: $(DOS)/CARDS.DLL
.PHONY: cards
$(B)/cards/art/cards.rc2 $(B)/cards/art/cardsani.h: tools/mkcards.py
	@mkdir -p $(@D)
	python3 tools/mkcards.py $(B)/cards/art
$(B)/cards/entry.o: shell/cards/entry.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/cards/cards.o: shell/cards/cards.c $(B)/cards/art/cardsani.h
	@mkdir -p $(@D)
	$(WCC) $(CARDSCFLAGS) -i=$(B)/cards/art -fo=$@ $<
$(B)/cards/cards.res: shell/cards/cards.rc $(B)/cards/art/cards.rc2
	cd $(B)/cards/art && $(WRC) -q -r -bt=windows -fo=../cards.res $(CURDIR)/shell/cards/cards.rc
$(DOS)/CARDS.DLL: $(CARDSOBJS) $(B)/cards/cards.res shell/cards/cards.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/cards/cards.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/cards/cards.map option resource=$(B)/cards/cards.res file { $(CARDSOBJS) }
	python3 tools/nemark.py $@ 3.00 8301 08
install-tree: $(W16)/CARDS.DLL
$(W16)/CARDS.DLL: $(DOS)/CARDS.DLL
	@mkdir -p $(@D)
	cp $< $@
# ---- TOOLHELP.DLL (shell/toolhelp/; ARCHITECTURE.md 22): large model,
# SS != DS (it runs on its callers' stacks), every entry loads its DS
THCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -nt=TH_TEXT -i=$(WATCOM)/h -i=$(WATCOM)/h/win
THOBJS   := $(B)/toolhelp/entry.o $(B)/toolhelp/toolhelp.o $(B)/toolhelp/global.o $(B)/gdi/i4.o
toolhelp: $(DOS)/TOOLHELP.DLL
dos: $(DOS)/TOOLHELP.DLL
.PHONY: toolhelp
$(B)/toolhelp/%.o: shell/toolhelp/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/toolhelp/%.o: shell/toolhelp/%.c shell/toolhelp/th.h
	@mkdir -p $(@D)
	$(WCC) $(THCFLAGS) -fo=$@ $<
$(B)/toolhelp/thver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.103 --type 2 \
	    "CompanyName=w16 project" \
	    "FileDescription=Windows Debug/Tool helper library" \
	    FileVersion=3.10 InternalName=TOOLHELP \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=TOOLHELP.DLL ProductName=w16 ProductVersion=3.10
$(B)/toolhelp/toolhelp.res: shell/toolhelp/toolhelp.rc $(B)/toolhelp/thver.bin
	@mkdir -p $(@D)
	cd $(B)/toolhelp && $(WRC) -q -r -bt=windows -fo=toolhelp.res $(CURDIR)/shell/toolhelp/toolhelp.rc
$(DOS)/TOOLHELP.DLL: $(THOBJS) $(B)/toolhelp/toolhelp.res shell/toolhelp/toolhelp.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/toolhelp/toolhelp.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/toolhelp/toolhelp.map option resource=$(B)/toolhelp/toolhelp.res file { $(THOBJS) }
	python3 tools/nemark.py $@ 3.00 8309 08
install-tree: $(W16SYS)/TOOLHELP.DLL
$(W16SYS)/TOOLHELP.DLL: $(DOS)/TOOLHELP.DLL
	@mkdir -p $(@D)
	cp $< $@
# ---- MMSYSTEM.DLL and MMTASK.TSK (shell/mmsystem/; ARCHITECTURE.md 23):
# large model, SS != DS (it runs on its callers' stacks and at interrupt
# time), every entry loads its DS ----
MMCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -nt=MM_TEXT -i=$(WATCOM)/h -i=$(WATCOM)/h/win
MMOBJS   := $(B)/mmsystem/mmfix.o $(B)/mmsystem/core.o $(B)/mmsystem/mmio.o $(B)/mmsystem/dev.o \
            $(B)/mmsystem/snd.o $(B)/mmsystem/mci.o $(B)/mmsystem/joy.o $(B)/mmsystem/stubs.o $(B)/gdi/i4.o
mmsystem: $(DOS)/MMSYSTEM.DLL $(DOS)/MMTASK.TSK
dos: $(DOS)/MMSYSTEM.DLL $(DOS)/MMTASK.TSK
.PHONY: mmsystem
$(B)/mmsystem/%.o: shell/mmsystem/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/mmsystem/%.o: shell/mmsystem/%.c shell/mmsystem/mmsys.h
	@mkdir -p $(@D)
	$(WCC) $(MMCFLAGS) -fo=$@ $<
$(B)/mmsystem/mmver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.10.0.103 --type 2 \
	    "CompanyName=w16 project" \
	    "FileDescription=Multimedia system library" \
	    FileVersion=3.1 InternalName=mmsystem.dll \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=mmsystem.dll ProductName=w16 ProductVersion=3.1
$(B)/mmsystem/mcitab.rc: tools/mkmcitab.py
	@mkdir -p $(@D)
	python3 tools/mkmcitab.py $@
$(B)/mmsystem/mmsystem.res: shell/mmsystem/mmsystem.rc $(B)/mmsystem/mmver.bin $(B)/mmsystem/mcitab.rc
	@mkdir -p $(@D)
	cd $(B)/mmsystem && $(WRC) -q -r -bt=windows -i=. -fo=mmsystem.res $(CURDIR)/shell/mmsystem/mmsystem.rc
$(DOS)/MMSYSTEM.DLL: $(MMOBJS) $(B)/mmsystem/mmsystem.res shell/mmsystem/mmsystem.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/mmsystem/mmsystem.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/mmsystem/mmsystem.map option resource=$(B)/mmsystem/mmsystem.res file { $(MMOBJS) }
	python3 tools/nemark.py $@ 3.10 8309 08
$(DOS)/MMTASK.TSK: $(B)/mmsystem/mmtask.o shell/mmsystem/mmtask.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/mmsystem/mmtask.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/mmsystem/mmtask.map file { $(B)/mmsystem/mmtask.o }
	python3 tools/nemark.py $@ 3.10 030A 08
install-tree: $(W16SYS)/MMSYSTEM.DLL $(W16SYS)/MMTASK.TSK
$(W16SYS)/MMSYSTEM.DLL: $(DOS)/MMSYSTEM.DLL
	@mkdir -p $(@D)
	cp $< $@
$(W16SYS)/MMTASK.TSK: $(DOS)/MMTASK.TSK
	@mkdir -p $(@D)
	cp $< $@
# ---- LZP.EXE, the LZEXPAND probe (tests/lzexpand/; ARCHITECTURE.md,
# LZEXPAND): tests/lzexpand/lzrun.sh, tests/lzexpand/lzscen.sh ----
lzprobes: $(DOS)/LZP.EXE
dos: $(DOS)/LZP.EXE
.PHONY: lzprobes
$(B)/lzexpand/tests/lzp.o: tests/lzexpand/lzp.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
$(DOS)/LZP.EXE: $(B)/tests/start.o $(B)/lzexpand/tests/lzp.o tests/apps/app.lnk tests/lzexpand/lzp.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/lzexpand/lzp.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/lzexpand/tests/lzp.map file { $(B)/tests/start.o $(B)/lzexpand/tests/lzp.o }
# ---- VRP.EXE, the VER.DLL probe (tests/ver/; ARCHITECTURE.md, VER):
# tests/ver/vrun.sh, tests/ver/vscen.sh ----
verprobes: $(DOS)/VRP.EXE
dos: $(DOS)/VRP.EXE
.PHONY: verprobes
$(B)/ver/tests/vrp.o: tests/ver/vrp.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
$(DOS)/VRP.EXE: $(B)/tests/start.o $(B)/ver/tests/vrp.o tests/apps/app.lnk tests/ver/vrp.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/ver/vrp.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/ver/tests/vrp.map file { $(B)/tests/start.o $(B)/ver/tests/vrp.o }
# ---- CDP.EXE, the CARDS.DLL probe (tests/cards/; ARCHITECTURE.md,
# CARDS): tests/cards/crun.sh, compared by tests/cards/ccmp.sh ----
cardsprobes: $(DOS)/CDP.EXE
dos: $(DOS)/CDP.EXE
.PHONY: cardsprobes
$(B)/cards/tests/cdp.o: tests/cards/cdp.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
$(DOS)/CDP.EXE: $(B)/tests/start.o $(B)/cards/tests/cdp.o tests/apps/app.lnk tests/cards/cdp.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/cards/cdp.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/cards/tests/cdp.map file { $(B)/tests/start.o $(B)/cards/tests/cdp.o }
# ---- THP.EXE, THC.EXE and THD.DLL: the TOOLHELP.DLL probe, its child and
# its library (tests/toolhelp/; ARCHITECTURE.md 22): tests/toolhelp/thrun.sh
thprobes: $(DOS)/THP.EXE $(DOS)/THC.EXE $(DOS)/THD.DLL
dos: $(DOS)/THP.EXE $(DOS)/THC.EXE $(DOS)/THD.DLL
.PHONY: thprobes
$(B)/toolhelp/tests/%.o: tests/toolhelp/%.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
$(B)/toolhelp/tests/%.o: tests/toolhelp/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/toolhelp/tests/thp.res: tests/toolhelp/thp.rc
	@mkdir -p $(@D)
	cd $(B)/toolhelp/tests && $(WRC) -q -r -bt=windows -fo=thp.res $(CURDIR)/tests/toolhelp/thp.rc
THPOBJS := $(B)/toolhelp/tests/thstart.o $(B)/toolhelp/tests/thp.o $(B)/toolhelp/tests/thps.o
$(DOS)/THP.EXE: $(THPOBJS) $(B)/toolhelp/tests/thp.res tests/apps/app.lnk tests/toolhelp/thp.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/toolhelp/thp.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/toolhelp/tests/thp.map option resource=$(B)/toolhelp/tests/thp.res \
	    file { $(THPOBJS) }
THCOBJS := $(B)/toolhelp/tests/thstart.o $(B)/toolhelp/tests/thc.o $(B)/toolhelp/tests/thps.o \
           $(B)/toolhelp/tests/thcs.o
$(DOS)/THC.EXE: $(THCOBJS) tests/apps/app.lnk tests/toolhelp/thc.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/toolhelp/thc.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/toolhelp/tests/thc.map file { $(THCOBJS) }
$(DOS)/THD.DLL: $(B)/tests/dllstart.o $(B)/toolhelp/tests/thd.o tests/apps/dll.lnk tests/toolhelp/thd.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/toolhelp/thd.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/toolhelp/tests/thd.map file { $(B)/tests/dllstart.o $(B)/toolhelp/tests/thd.o }
# ---- DRP.EXE and DRT.DLL, the installable-driver probe and its driver
# (tests/drv/; ARCHITECTURE.md 10.7): tests/drv/drun.sh ----
drvprobes: $(DOS)/DRP.EXE $(DOS)/DRT.DLL
dos: $(DOS)/DRP.EXE $(DOS)/DRT.DLL
.PHONY: drvprobes
$(B)/drv/tests/drp.o: tests/drv/drp.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
$(B)/drv/tests/drt.o: tests/drv/drt.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
$(DOS)/DRP.EXE: $(B)/tests/start.o $(B)/drv/tests/drp.o tests/apps/app.lnk tests/drv/drp.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/drv/drp.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/drv/tests/drp.map file { $(B)/tests/start.o $(B)/drv/tests/drp.o }
$(DOS)/DRT.DLL: $(B)/tests/dllstart.o $(B)/drv/tests/drt.o tests/apps/dll.lnk tests/drv/drt.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/drv/drt.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/drv/tests/drt.map file { $(B)/tests/dllstart.o $(B)/drv/tests/drt.o }
# PCTA.DRV, PCTB.DRV: printer drivers for the Printers applet's tests (tests/drv/pct.c)
dos: $(DOS)/PCTA.DRV $(DOS)/PCTB.DRV
$(B)/drv/tests/pct.o: tests/drv/pct.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
$(DOS)/PCTA.DRV: $(B)/tests/dllstart.o $(B)/drv/tests/pct.o tests/apps/dll.lnk tests/drv/pcta.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/drv/pcta.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/drv/tests/pcta.map file { $(B)/tests/dllstart.o $(B)/drv/tests/pct.o }
$(DOS)/PCTB.DRV: $(B)/tests/dllstart.o $(B)/drv/tests/pct.o tests/apps/dll.lnk tests/drv/pctb.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/drv/pctb.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/drv/tests/pctb.map file { $(B)/tests/dllstart.o $(B)/drv/tests/pct.o }
# LPTSIM.COM: a printer on LPT1 for its tests (tests/apps/lptsim.asm)
dos: $(DOS)/LPTSIM.COM
$(DOS)/LPTSIM.COM: tests/apps/lptsim.asm
	@mkdir -p $(@D)
	$(NASM) -f bin -o $@ $<
# NETT.DRV: a network driver for Print Manager's tests (tests/drv/nett.c)
dos: $(DOS)/NETT.DRV
$(B)/drv/tests/nett.o: tests/drv/nett.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
$(DOS)/NETT.DRV: $(B)/tests/dllstart.o $(B)/drv/tests/nett.o tests/apps/dll.lnk tests/drv/nett.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/drv/nett.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/drv/tests/nett.map file { $(B)/tests/dllstart.o $(B)/drv/tests/nett.o }
# DCTA.DRV, DCTB.DRV, DCTC.DRV: drivers for the Drivers applet's tests (tests/drv/dct.c)
dos: $(DOS)/DCTA.DRV $(DOS)/DCTB.DRV $(DOS)/DCTC.DRV
$(B)/drv/tests/dct.o: tests/drv/dct.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
$(DOS)/DCTA.DRV: $(B)/tests/dllstart.o $(B)/drv/tests/dct.o tests/apps/dll.lnk tests/drv/dcta.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/drv/dcta.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/drv/tests/dcta.map file { $(B)/tests/dllstart.o $(B)/drv/tests/dct.o }
$(DOS)/DCTB.DRV: $(B)/tests/dllstart.o $(B)/drv/tests/dct.o tests/apps/dll.lnk tests/drv/dctb.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/drv/dctb.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/drv/tests/dctb.map file { $(B)/tests/dllstart.o $(B)/drv/tests/dct.o }
$(DOS)/DCTC.DRV: $(B)/tests/dllstart.o $(B)/drv/tests/dct.o tests/apps/dll.lnk tests/drv/dctc.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/drv/dctc.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/drv/tests/dctc.map file { $(B)/tests/dllstart.o $(B)/drv/tests/dct.o }
# ---- MMP.EXE and MMC.DLL, the MMSYSTEM probe and its library
# (tests/mmsystem/; ARCHITECTURE.md 23): tests/mmsystem/mrun.sh ----
mmprobes: $(DOS)/MMP.EXE $(DOS)/MMC.DLL
dos: mmprobes
.PHONY: mmprobes
$(B)/mmsystem/tests/%.o: tests/mmsystem/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/mmsystem/tests/mmp.o: tests/mmsystem/mmp.c tests/mmsystem/mmc.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
$(B)/mmsystem/tests/mmc.o: tests/mmsystem/mmc.c tests/mmsystem/mmc.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
$(B)/mmsystem/tests/mmio.o: tests/mmsystem/mmio.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
$(B)/mmsystem/tests/mmdev.o: tests/mmsystem/mmdev.c tests/mmsystem/mmc.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
$(B)/mmsystem/tests/mmci.o: tests/mmsystem/mmci.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
MMPOBJS := $(B)/tests/start.o $(B)/mmsystem/tests/mmp.o $(B)/mmsystem/tests/mmio.o $(B)/mmsystem/tests/mmdev.o \
           $(B)/mmsystem/tests/mmci.o $(B)/gdi/i4.o
$(DOS)/MMP.EXE: $(MMPOBJS) tests/apps/app.lnk tests/mmsystem/mmp.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/mmsystem/mmp.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/mmsystem/tests/mmp.map file { $(MMPOBJS) }
MMCOBJS := $(B)/tests/dllstart.o $(B)/mmsystem/tests/mmc.o $(B)/mmsystem/tests/mmcs.o
$(DOS)/MMC.DLL: $(MMCOBJS) tests/apps/dll.lnk tests/mmsystem/mmc.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/mmsystem/mmc.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/mmsystem/tests/mmc.map file { $(MMCOBJS) }
# MMSYSLOG.DLL and the logging pass-through device drivers MDS*.DRV
# (tests/mmsystem/mdl.c, mds.c): the variants differ in module name and
# exports only (W wave with MIDI, F Creative's FM, M MIDI out, A aux, C MCI,
# X all: SB16.DRV)
MDSVARS := MDSW1 MDSW2 MDSW3 MDSW4 MDSF1 MDSM1 MDSM2 MDSM3 MDSA1 MDSC1 MDSC2 MDSC3 MDSC4 \
           MDSX1 MDSX2 MDSX3
mmprobes: $(DOS)/MMSYSLOG.DLL $(patsubst %,$(DOS)/%.DRV,$(MDSVARS))
$(B)/mmsystem/tests/mdl.o: tests/mmsystem/mdl.c tests/mmsystem/mdl.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
$(B)/mmsystem/tests/mds.o: tests/mmsystem/mds.c tests/mmsystem/mdl.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
MDLOBJS := $(B)/tests/dllstart.o $(B)/mmsystem/tests/mdl.o $(B)/mmsystem/tests/mdlent.o
$(DOS)/MMSYSLOG.DLL: $(MDLOBJS) tests/apps/dll.lnk tests/mmsystem/mdl.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/mmsystem/mdl.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/mmsystem/tests/mdl.map file { $(MDLOBJS) }
MDSOBJS := $(B)/tests/dllstart.o $(B)/mmsystem/tests/mds.o $(B)/mmsystem/tests/mdsent.o
$(DOS)/MDS%.DRV: $(MDSOBJS) tests/apps/dll.lnk tests/mmsystem/mds.lnk tests/mmsystem/mdsw.lnk \
	    tests/mmsystem/mdsf.lnk tests/mmsystem/mdsm.lnk tests/mmsystem/mdsa.lnk tests/mmsystem/mdsc.lnk \
	    tests/mmsystem/mdsx.lnk
	@mkdir -p $(@D)
	v=$$(echo $* | cut -c1 | tr A-Z a-z); \
	$(WLINK) @tests/mmsystem/mds$$v.lnk option modname=MDS$* name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/mmsystem/tests/mds$*.map file { $(MDSOBJS) }
# JOYT.DRV, the device probe's test joystick driver (tests/mmsystem/joyt.c)
mmprobes: $(DOS)/JOYT.DRV
$(B)/mmsystem/tests/joyt.o: tests/mmsystem/joyt.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
JOYTOBJS := $(B)/tests/dllstart.o $(B)/mmsystem/tests/joyt.o
$(DOS)/JOYT.DRV: $(JOYTOBJS) tests/apps/dll.lnk tests/mmsystem/joyt.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/mmsystem/joyt.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/mmsystem/tests/joyt.map file { $(JOYTOBJS) }
# MCT.DRV, the MCI probe's test MCI driver (tests/mmsystem/mct.c), with
# its command table (mct.rc)
mmprobes: $(DOS)/MCT.DRV
$(B)/mmsystem/tests/mct.o: tests/mmsystem/mct.c tests/mmsystem/mdl.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
$(B)/mmsystem/tests/mct.res: tests/mmsystem/mct.rc
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -fo=$@ $<
MCTOBJS := $(B)/tests/dllstart.o $(B)/mmsystem/tests/mct.o $(B)/mmsystem/tests/mdsent.o
$(DOS)/MCT.DRV: $(MCTOBJS) $(B)/mmsystem/tests/mct.res tests/apps/dll.lnk tests/mmsystem/mds.lnk \
	    tests/mmsystem/mct.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/mmsystem/mct.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/mmsystem/tests/mct.map option resource=$(B)/mmsystem/tests/mct.res \
	    file { $(MCTOBJS) }
# MPT.DRV, the Media Player test's pretended device (tests/mmsystem/mpt.c)
mmprobes: $(DOS)/MPT.DRV
$(B)/mmsystem/tests/mpt.o: tests/mmsystem/mpt.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
MPTOBJS := $(B)/tests/dllstart.o $(B)/mmsystem/tests/mpt.o $(B)/ole/i4.o
$(DOS)/MPT.DRV: $(MPTOBJS) tests/apps/dll.lnk tests/mmsystem/mpt.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/mmsystem/mpt.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/mmsystem/tests/mpt.map file { $(MPTOBJS) }
# ---- the timer probe (tests/timer/; ARCHITECTURE.md 21): TPR.EXE, its
# callback DLL TPC.DLL and the logging pass-through driver TMS.DRV;
# tests/timer/trun.sh, tests/timer/tscen.sh ----
timerprobes: $(DOS)/TPR.EXE $(DOS)/TPC.DLL $(DOS)/TMS.DRV
dos: timerprobes
.PHONY: timerprobes
$(B)/timer/tests/%.o: tests/timer/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/timer/tests/tpr.o: tests/timer/tpr.c tests/timer/tpc.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
$(B)/timer/tests/%.o: tests/timer/%.c tests/timer/tpc.h
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -zu -fo=$@ $<
$(DOS)/TPR.EXE: $(B)/tests/start.o $(B)/timer/tests/tpr.o $(B)/timer/tests/tprs.o tests/apps/app.lnk tests/timer/tpr.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/timer/tpr.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/timer/tests/tpr.map file { $(B)/tests/start.o $(B)/timer/tests/tpr.o $(B)/timer/tests/tprs.o }
$(DOS)/TPC.DLL: $(B)/tests/dllstart.o $(B)/timer/tests/tpc.o $(B)/timer/tests/tpcs.o tests/apps/dll.lnk tests/timer/tpc.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/timer/tpc.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/timer/tests/tpc.map file { $(B)/tests/dllstart.o $(B)/timer/tests/tpc.o $(B)/timer/tests/tpcs.o }
$(DOS)/TMS.DRV: $(B)/tests/dllstart.o $(B)/timer/tests/tms.o $(B)/timer/tests/tmsent.o tests/apps/dll.lnk tests/timer/tms.lnk
	@mkdir -p $(@D)
	$(WLINK) @tests/timer/tms.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/timer/tests/tms.map file { $(B)/tests/dllstart.o $(B)/timer/tests/tms.o $(B)/timer/tests/tmsent.o }
# OLESVR.DLL: w16's OLE 1.0 server library (ole/olesvr/); large model,
# SS != DS (it runs on its callers' stacks)
OSVCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -nt=OLESVR_TEXT -i=$(WATCOM)/h -i=$(WATCOM)/h/win
OSVOBJS   := $(B)/olesvr/entry.o $(B)/olesvr/util.o $(B)/olesvr/svr.o $(B)/olesvr/doc.o
olesvr: $(DOS)/OLESVR.DLL
dos: $(DOS)/OLESVR.DLL
.PHONY: olesvr
$(B)/olesvr/%.o: ole/olesvr/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/olesvr/%.o: ole/olesvr/%.c ole/olesvr/olesvr.h
	@mkdir -p $(@D)
	$(WCC) $(OSVCFLAGS) -fo=$@ $<
# the version resource (3.1's numbers, 1.10.0.0 as its OLECLI's, w16's
# texts; setups compare it before they replace a library)
$(B)/olesvr/olesvrver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 1.10.0.0 --product 3.10.0.103 --type 2 \
	    "CompanyName=w16 project" \
	    "FileDescription=Object Linking and Embedding Server Library" \
	    FileVersion=1.10.000 InternalName=OLESVR \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=OLESVR.DLL ProductName=w16 ProductVersion=3.10
$(B)/olesvr/olesvr.res: ole/olesvr/olesvr.rc $(B)/olesvr/olesvrver.bin
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=$(B)/olesvr -fo=$@ $<
$(DOS)/OLESVR.DLL: $(OSVOBJS) $(B)/olesvr/olesvr.res ole/olesvr/olesvr.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @ole/olesvr/olesvr.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/olesvr/olesvr.map option resource=$(B)/olesvr/olesvr.res \
	    file { $(OSVOBJS) }
	python3 tools/nemark.py $@ 3.10

# STORAGE.DLL: w16's compound file library (ole/storage/); large model, 286
STGOBJS   := $(addprefix $(B)/storage/, entry.o cfb.o trans.o file.o docfile.o node.o storage.o stream.o marshal.o)
storage: $(DOS)/STORAGE.DLL
dos: $(DOS)/STORAGE.DLL
.PHONY: storage
$(B)/storage/%.o: ole/storage/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/storage/%.o: ole/storage/%.c ole/storage/stg.h ole/storage/cfb.h ole/ifs.h
	@mkdir -p $(@D)
	$(WCC) $(subst OLESVR_TEXT,STORAGE_TEXT,$(OSVCFLAGS)) -ecc -fo=$@ $<
$(DOS)/STORAGE.DLL: $(STGOBJS) $(B)/gdi/i4.o ole/storage/storage.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @ole/storage/storage.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/storage/storage.map file { $(STGOBJS) $(B)/gdi/i4.o }
	python3 tools/nemark.py $@ 3.10

# OLE2.DLL: w16's OLE 2 library, as far as it is (ole/ole2/); large model, 286
O2OBJS    := $(addprefix $(B)/ole2/, entry.o main.o mem.o help.o moniker.o rot.o bind.o data.o clip.o drag.o)
ole2: $(DOS)/OLE2.DLL
dos: $(DOS)/OLE2.DLL
.PHONY: ole2
$(B)/ole2/%.o: ole/ole2/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/ole2/%.o: ole/ole2/%.c ole/ole2/o2.h ole/ifs.h
	@mkdir -p $(@D)
	$(WCC) $(subst OLESVR_TEXT,OLE2_TEXT,$(OSVCFLAGS)) -ecc -fo=$@ $<
$(B)/ole2/move.cur: tools/mkdragcur.py
	@mkdir -p $(@D)
	python3 tools/mkdragcur.py $(@D)
$(B)/ole2/ole2.res: ole/ole2/ole2.rc $(B)/ole2/move.cur
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=$(B)/ole2 -fo=$@ $<
$(DOS)/OLE2.DLL: $(O2OBJS) $(B)/gdi/i4.o $(B)/ole2/ole2.res ole/ole2/ole2.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @ole/ole2/ole2.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/ole2/ole2.map option resource=$(B)/ole2/ole2.res file { $(O2OBJS) $(B)/gdi/i4.o }
	python3 tools/nemark.py $@ 3.10

# The parts of w16's STORAGE.DLL without Windows (ole/storage/; ARCHITECTURE.md
# 16.15), tested on the host: random changes, commits cut off, damaged files
$(B)/tests/cfbtest: tests/cfbtest.c ole/storage/cfb.c ole/storage/trans.c ole/storage/cfb.h
	@mkdir -p $(@D)
	$(HOSTCC) -DCFB_HOST -O2 -Wall -Wno-format-truncation -o $@ tests/cfbtest.c ole/storage/cfb.c ole/storage/trans.c
cfbtest: $(B)/tests/cfbtest
	@mkdir -p $(B)/tests/cfb
	@for i in 1 2 3 4 5 6 7 8; do $< random $$i 1500 $(B)/tests/cfb/r$$i.stg && $< crash $$i || exit 1; done
	@python3 tests/cfbcheck.py -l $(B)/tests/cfb/r*.stg
	@for i in 1 2 3; do $< damage $(B)/tests/cfb/r$$i.stg $$i 1000 || exit 1; done
.PHONY: cfbtest
# COMPOBJ.DLL: w16's component object model library (ole/compobj/); large model,
# SS != DS. Not installed: not tried with real programs yet
COMOBJS   := $(addprefix $(B)/compobj/, entry.o malloc.o coll.o guid.o task.o reg.o class.o remote.o lrpc.o desc.o)
compobj: $(DOS)/COMPOBJ.DLL
dos: $(DOS)/COMPOBJ.DLL
.PHONY: compobj
$(B)/compobj/%.o: ole/compobj/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/compobj/%.o: ole/compobj/%.c ole/compobj/co.h
	@mkdir -p $(@D)
	$(WCC) $(subst OLESVR_TEXT,COMPOBJ_TEXT,$(OSVCFLAGS)) -fo=$@ $<
$(DOS)/COMPOBJ.DLL: $(COMOBJS) $(B)/gdi/i4.o ole/compobj/compobj.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @ole/compobj/compobj.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/compobj/compobj.map file { $(COMOBJS) $(B)/gdi/i4.o }
	python3 tools/nemark.py $@ 3.10

# w16's own Win32s parts, first clean-room versions (ARCHITECTURE.md
# 12.21-12.24): built with the rest, not yet installed or tested
win32s: $(DOS)/WIN32S.EXE $(DOS)/W32SKRNL.DLL $(DOS)/WIN32S16.DLL $(DOS)/W32SYS.DLL
dos: win32s
.PHONY: win32s

# WIN32S.EXE: w16's Win32s 16-bit task host (win32s/win32sexe/, module
# W32SXXXX; ARCHITECTURE.md 12.20-12.21); large model, no C runtime
W32SEXE_OBJS := $(B)/win32s/win32sexe/start.o
win32sexe: $(DOS)/WIN32S.EXE
.PHONY: win32sexe
$(B)/win32s/win32sexe/%.o: win32s/win32sexe/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/win32s/win32sexe/%.o: win32s/win32sexe/%.c
	@mkdir -p $(@D)
	$(WCC) $(TCFLAGS) -fo=$@ $<
$(B)/win32s/win32sexe/win32s.res: win32s/win32sexe/win32s.rc $(B)/shell/res/stock00.ico
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=$(B)/shell/res -fo=$@ $<
$(DOS)/WIN32S.EXE: $(W32SEXE_OBJS) $(B)/win32s/win32sexe/win32s.res \
                   win32s/win32sexe/win32s.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @win32s/win32sexe/win32s.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/win32s/win32sexe/win32s.map \
	    option resource=$(B)/win32s/win32sexe/win32s.res \
	    file { $(W32SEXE_OBJS) }
	python3 tools/nemark.py $@ 3.10

# Win32s's export ordinals (tools/exports32.py), which the generated export
# lines give each function (tools/mkthunk32.py, tools/mkcrtexp.py)
EXPORTS32 := $(wildcard docs/exports32/*.txt)
# W32SKRNL.DLL: w16's Win32s 32-bit kernel DLL (win32s/w32skrnl/;
# ARCHITECTURE.md 12.22). 32-bit flat PE DLL, no CRT, preferred Win32
# base B00A0000h (= linear B0090000h, W32S.386 function 1Dh).
W32KCC     := wcc386
W32KCFLAGS := -q -bt=nt -mf -zl -s -ecc -3s -ox -wx -we -Iwin32s/w32skrnl -I$(B)/win32s/w32skrnl $(W32SKRNL_DEFS)
W32KOBJS   := $(B)/win32s/w32skrnl/entry.o $(B)/win32s/w32skrnl/vxd.o \
              $(B)/win32s/w32skrnl/vm.o $(B)/win32s/w32skrnl/heap.o \
              $(B)/win32s/w32skrnl/exc.o $(B)/win32s/w32skrnl/loader.o \
              $(B)/win32s/w32skrnl/file.o $(B)/win32s/w32skrnl/win16.o \
              $(B)/win32s/w32skrnl/kernel2.o $(B)/win32s/w32skrnl/gen.o \
              $(B)/win32s/w32skrnl/thunk32.o $(B)/win32s/w32skrnl/ut.o
w32skrnl: $(DOS)/W32SKRNL.DLL
$(B)/win32s/w32skrnl/gen.c $(B)/win32s/w32skrnl/gen.lnk &: win32s/w32skrnl/kernel32.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< KERNEL32 $(B)/win32s/w32skrnl/gen.c $(B)/win32s/w32skrnl/gen.lnk
$(B)/win32s/w32skrnl/gen.o: $(B)/win32s/w32skrnl/gen.c win32s/common/thunk32.h
	$(W32KCC) -q -bt=nt -mf -zl -s -ecc -3s -ox -wx -we -iwin32s/common -fo=$@ $<
$(B)/win32s/w32skrnl/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(W32KCC) -q -bt=nt -mf -zl -s -ecc -3s -ox -wx -we -iwin32s/common -dT32_IN_KERNEL $(W32SKRNL_DEFS) -fo=$@ $<
.PHONY: w32skrnl
$(B)/win32s/w32skrnl/%.o: win32s/w32skrnl/%.asm
	@mkdir -p $(@D)
	$(NASM) -f obj $(W32SKRNL_DEFS) -o $@ $<
$(B)/win32s/w32skrnl/nlsdata.h: tools/nls/w32nl.txt tools/mknls.py
	@mkdir -p $(@D)
	python3 tools/mknls.py tools/nls/w32nl.txt $@
$(B)/win32s/w32skrnl/nlssort.h: tools/nls/w32ns.txt tools/mksort.py
	@mkdir -p $(@D)
	python3 tools/mksort.py tools/nls/w32ns.txt $@
$(B)/win32s/w32skrnl/kernel2.o: $(B)/win32s/w32skrnl/nlsdata.h $(B)/win32s/w32skrnl/nlssort.h
$(B)/win32s/w32skrnl/%.o: win32s/w32skrnl/%.c win32s/w32skrnl/w32skrnl.h
	@mkdir -p $(@D)
	$(W32KCC) $(W32KCFLAGS) -fo=$@ $<
$(DOS)/W32SKRNL.DLL: $(W32KOBJS) win32s/w32skrnl/w32skrnl.lnk $(B)/win32s/w32skrnl/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/w32skrnl/w32skrnl.lnk @$(B)/win32s/w32skrnl/gen.lnk name $@ \
	    option map=$(B)/win32s/w32skrnl/w32skrnl.map \
	    file { $(W32KOBJS) }
# USER32.DLL: w16's USER32 for its own Win32s (win32s/user32/;
# ARCHITECTURE.md 12.23a), 32-bit flat PE DLL, no CRT, thunking to USER
# the thunk DLLs' shared part (win32s/common/thunk32.c) and their generated
# thunks (tools/mkthunk32.py from the .spec)
THUNK32CC = $(W32KCC) -q -bt=nt -mf -zl -s -ecc -3s -ox -wx -we -iwin32s/common
U32OBJS := $(B)/win32s/user32/gen.o $(B)/win32s/user32/user32.o $(B)/win32s/user32/msg.o \
           $(B)/win32s/user32/res.o $(B)/win32s/user32/misc.o $(B)/win32s/user32/dde.o \
           $(B)/win32s/user32/thunk32.o
user32: $(DOS)/USER32.DLL
.PHONY: user32
$(B)/win32s/user32/gen.c $(B)/win32s/user32/gen.lnk &: win32s/user32/user32.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< USER32 $(B)/win32s/user32/gen.c $(B)/win32s/user32/gen.lnk
$(B)/win32s/user32/gen.o: $(B)/win32s/user32/gen.c win32s/common/thunk32.h
	$(THUNK32CC) $(USER32_DEFS) -fo=$@ $<
$(B)/win32s/user32/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) $(USER32_DEFS) -fo=$@ $<
$(B)/win32s/user32/%.o: win32s/user32/%.c win32s/user32/user32i.h win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) $(USER32_DEFS) -fo=$@ $<
$(DOS)/USER32.DLL: $(U32OBJS) win32s/user32/user32.lnk $(B)/win32s/user32/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/user32/user32.lnk @$(B)/win32s/user32/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/user32/user32.map file { $(U32OBJS) }
# GDI32.DLL: w16's GDI32 for its own Win32s (win32s/gdi32/; ARCHITECTURE.md 12.23a)
G32OBJS := $(B)/win32s/gdi32/gen.o $(B)/win32s/gdi32/gdi32.o $(B)/win32s/gdi32/thunk32.o
gdi32: $(DOS)/GDI32.DLL
.PHONY: gdi32
$(B)/win32s/gdi32/gen.c $(B)/win32s/gdi32/gen.lnk &: win32s/gdi32/gdi32.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< GDI32 $(B)/win32s/gdi32/gen.c $(B)/win32s/gdi32/gen.lnk
$(B)/win32s/gdi32/gen.o: $(B)/win32s/gdi32/gen.c win32s/common/thunk32.h
	$(THUNK32CC) $(GDI32_DEFS) -fo=$@ $<
$(B)/win32s/gdi32/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) $(GDI32_DEFS) -fo=$@ $<
$(B)/win32s/gdi32/%.o: win32s/gdi32/%.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) $(GDI32_DEFS) -fo=$@ $<
$(DOS)/GDI32.DLL: $(G32OBJS) win32s/gdi32/gdi32.lnk $(B)/win32s/gdi32/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/gdi32/gdi32.lnk @$(B)/win32s/gdi32/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/gdi32/gdi32.map file { $(G32OBJS) }
# SHELL32.DLL: w16's SHELL32 for its own Win32s (win32s/shell32/; ARCHITECTURE.md 12.23a)
SHEOBJS := $(B)/win32s/shell32/gen.o $(B)/win32s/shell32/thunk32.o $(B)/win32s/shell32/dllentry.o
shell32: $(DOS)/SHELL32.DLL
.PHONY: shell32
$(B)/win32s/shell32/gen.c $(B)/win32s/shell32/gen.lnk &: win32s/shell32/shell32.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< SHELL32 $(B)/win32s/shell32/gen.c $(B)/win32s/shell32/gen.lnk
$(B)/win32s/shell32/gen.o: $(B)/win32s/shell32/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/shell32/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/shell32/%.o: win32s/common/%.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(DOS)/SHELL32.DLL: $(SHEOBJS) win32s/shell32/shell32.lnk $(B)/win32s/shell32/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/shell32/shell32.lnk @$(B)/win32s/shell32/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/shell32/shell32.map file { $(SHEOBJS) }
# ADVAPI32.DLL: w16's ADVAPI32 for its own Win32s (win32s/advapi32/; ARCHITECTURE.md 12.23a)
ADVOBJS := $(B)/win32s/advapi32/gen.o $(B)/win32s/advapi32/thunk32.o $(B)/win32s/advapi32/advapi32.o
advapi32: $(DOS)/ADVAPI32.DLL
.PHONY: advapi32
$(B)/win32s/advapi32/gen.c $(B)/win32s/advapi32/gen.lnk &: win32s/advapi32/advapi32.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< ADVAPI32 $(B)/win32s/advapi32/gen.c $(B)/win32s/advapi32/gen.lnk
$(B)/win32s/advapi32/gen.o: $(B)/win32s/advapi32/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/advapi32/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/advapi32/%.o: win32s/advapi32/%.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(DOS)/ADVAPI32.DLL: $(ADVOBJS) win32s/advapi32/advapi32.lnk $(B)/win32s/advapi32/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/advapi32/advapi32.lnk @$(B)/win32s/advapi32/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/advapi32/advapi32.map file { $(ADVOBJS) }
# LZ32.DLL: w16's LZ32 for its own Win32s (win32s/lz32/; ARCHITECTURE.md 12.23a)
LZOBJS := $(B)/win32s/lz32/gen.o $(B)/win32s/lz32/thunk32.o $(B)/win32s/lz32/lz32.o
lz32: $(DOS)/LZ32.DLL
.PHONY: lz32
$(B)/win32s/lz32/gen.c $(B)/win32s/lz32/gen.lnk &: win32s/lz32/lz32.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< LZ32 $(B)/win32s/lz32/gen.c $(B)/win32s/lz32/gen.lnk
$(B)/win32s/lz32/gen.o: $(B)/win32s/lz32/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/lz32/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/lz32/%.o: win32s/lz32/%.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -iwin32s/user32 -fo=$@ $<
$(DOS)/LZ32.DLL: $(LZOBJS) win32s/lz32/lz32.lnk $(B)/win32s/lz32/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/lz32/lz32.lnk @$(B)/win32s/lz32/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/lz32/lz32.map file { $(LZOBJS) }
# VERSION.DLL: w16's VERSION for its own Win32s (win32s/version/; ARCHITECTURE.md 12.23a)
VERSOBJS := $(B)/win32s/version/gen.o $(B)/win32s/version/thunk32.o $(B)/win32s/version/version.o
version: $(DOS)/VERSION.DLL
.PHONY: version
$(B)/win32s/version/gen.c $(B)/win32s/version/gen.lnk &: win32s/version/version.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< VERSION $(B)/win32s/version/gen.c $(B)/win32s/version/gen.lnk
$(B)/win32s/version/gen.o: $(B)/win32s/version/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/version/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/version/%.o: win32s/version/%.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -iwin32s/user32 -fo=$@ $<
$(DOS)/VERSION.DLL: $(VERSOBJS) win32s/version/version.lnk $(B)/win32s/version/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/version/version.lnk @$(B)/win32s/version/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/version/version.map file { $(VERSOBJS) }
# COMDLG32.DLL: w16's COMDLG32 for its own Win32s (win32s/comdlg32/; ARCHITECTURE.md 12.23a)
COMDOBJS := $(B)/win32s/comdlg32/gen.o $(B)/win32s/comdlg32/thunk32.o $(B)/win32s/comdlg32/comdlg32.o
comdlg32: $(DOS)/COMDLG32.DLL
.PHONY: comdlg32
$(B)/win32s/comdlg32/gen.c $(B)/win32s/comdlg32/gen.lnk &: win32s/comdlg32/comdlg32.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< COMDLG32 $(B)/win32s/comdlg32/gen.c $(B)/win32s/comdlg32/gen.lnk
$(B)/win32s/comdlg32/gen.o: $(B)/win32s/comdlg32/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/comdlg32/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/comdlg32/%.o: win32s/comdlg32/%.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -iwin32s/user32 -fo=$@ $<
$(DOS)/COMDLG32.DLL: $(COMDOBJS) win32s/comdlg32/comdlg32.lnk $(B)/win32s/comdlg32/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/comdlg32/comdlg32.lnk @$(B)/win32s/comdlg32/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/comdlg32/comdlg32.map file { $(COMDOBJS) }
# OLECLI32.DLL: w16's OLECLI32 for its own Win32s (win32s/olecli32/; ARCHITECTURE.md 12.23a)
OCLIOBJS := $(B)/win32s/olecli32/gen.o $(B)/win32s/olecli32/thunk32.o $(B)/win32s/olecli32/olecli32.o
olecli32: $(DOS)/OLECLI32.DLL
.PHONY: olecli32
$(B)/win32s/olecli32/gen.c $(B)/win32s/olecli32/gen.lnk &: win32s/olecli32/olecli32.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< OLECLI32 $(B)/win32s/olecli32/gen.c $(B)/win32s/olecli32/gen.lnk
$(B)/win32s/olecli32/gen.o: $(B)/win32s/olecli32/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/olecli32/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/olecli32/%.o: win32s/olecli32/%.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(DOS)/OLECLI32.DLL: $(OCLIOBJS) win32s/olecli32/olecli32.lnk $(B)/win32s/olecli32/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/olecli32/olecli32.lnk @$(B)/win32s/olecli32/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/olecli32/olecli32.map file { $(OCLIOBJS) }
# OLE32.DLL: w16's OLE32 for its own Win32s (win32s/ole32/; ARCHITECTURE.md 12.23a)
OLE32OBJS := $(B)/win32s/ole32/gen.o $(B)/win32s/ole32/thunk32.o $(B)/win32s/ole32/ole32.o \
             $(B)/win32s/ole32/proxy.o $(B)/win32s/ole32/struct.o $(B)/win32s/ole32/gen_if.o \
             $(B)/win32s/ole32/gen_fn.o $(B)/win32s/ole32/draw.o
ole32: $(DOS)/OLE32.DLL
.PHONY: ole32
$(B)/win32s/ole32/gen.c $(B)/win32s/ole32/gen.lnk &: win32s/ole32/ole32.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< OLE32 $(B)/win32s/ole32/gen.c $(B)/win32s/ole32/gen.lnk
$(B)/win32s/ole32/gen.o: $(B)/win32s/ole32/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/ole32/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/ole32/%.o: win32s/ole32/%.c win32s/ole32/ole32i.h win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/ole32/gen_if.c $(B)/win32s/ole32/gen_fn.c &: win32s/ole32/ifaces.spec win32s/ole32/funcs.spec tools/mkole32.py
	@mkdir -p $(@D)
	python3 tools/mkole32.py win32s/ole32/ifaces.spec win32s/ole32/funcs.spec $(B)/win32s/ole32/gen_if.c $(B)/win32s/ole32/gen_fn.c
$(B)/win32s/ole32/gen_if.o: $(B)/win32s/ole32/gen_if.c win32s/ole32/ole32i.h win32s/common/thunk32.h
	$(THUNK32CC) -iwin32s/ole32 -fo=$@ $<
$(B)/win32s/ole32/gen_fn.o: $(B)/win32s/ole32/gen_fn.c win32s/ole32/ole32i.h win32s/common/thunk32.h
	$(THUNK32CC) -iwin32s/ole32 -fo=$@ $<
$(DOS)/OLE32.DLL: $(OLE32OBJS) win32s/ole32/ole32.lnk $(B)/win32s/ole32/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/ole32/ole32.lnk @$(B)/win32s/ole32/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/ole32/ole32.map file { $(OLE32OBJS) }
# OLEAUT32.DLL: w16's OLEAUT32 for its own Win32s (win32s/oleaut32/; ARCHITECTURE.md 12.23a)
OLEAUTOBJS := $(B)/win32s/oleaut32/gen.o $(B)/win32s/oleaut32/thunk32.o $(B)/win32s/oleaut32/oleaut32.o \
             $(B)/win32s/oleaut32/native.o $(B)/win32s/oleaut32/conv.o $(B)/win32s/oleaut32/typeinfo.o \
             $(B)/win32s/oleaut32/invoke.o $(B)/win32s/oleaut32/oacall.o $(B)/win32s/oleaut32/gen_if.o \
             $(B)/win32s/oleaut32/gen_fn.o
oleaut32: $(DOS)/OLEAUT32.DLL
.PHONY: oleaut32
$(B)/win32s/oleaut32/gen.c $(B)/win32s/oleaut32/gen.lnk &: win32s/oleaut32/oleaut32.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< OLEAUT32 $(B)/win32s/oleaut32/gen.c $(B)/win32s/oleaut32/gen.lnk
$(B)/win32s/oleaut32/gen.o: $(B)/win32s/oleaut32/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/oleaut32/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/oleaut32/%.o: win32s/oleaut32/%.c win32s/ole32/ole32i.h win32s/oleaut32/oleauti.h win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/oleaut32/gen_if.c $(B)/win32s/oleaut32/gen_fn.c &: win32s/oleaut32/ifaces.spec win32s/oleaut32/funcs.spec tools/mkole32.py
	@mkdir -p $(@D)
	python3 tools/mkole32.py win32s/oleaut32/ifaces.spec win32s/oleaut32/funcs.spec $(B)/win32s/oleaut32/gen_if.c $(B)/win32s/oleaut32/gen_fn.c aut_ifaces
$(B)/win32s/oleaut32/gen_if.o: $(B)/win32s/oleaut32/gen_if.c win32s/ole32/ole32i.h win32s/oleaut32/oleauti.h win32s/common/thunk32.h
	$(THUNK32CC) -iwin32s/ole32 -iwin32s/oleaut32 -fo=$@ $<
$(B)/win32s/oleaut32/gen_fn.o: $(B)/win32s/oleaut32/gen_fn.c win32s/ole32/ole32i.h win32s/oleaut32/oleauti.h win32s/common/thunk32.h
	$(THUNK32CC) -iwin32s/ole32 -iwin32s/oleaut32 -fo=$@ $<
$(B)/win32s/oleaut32/oacall.o: win32s/oleaut32/oacall.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
$(DOS)/OLEAUT32.DLL: $(OLEAUTOBJS) $(DOS)/OLE32.DLL win32s/oleaut32/oleaut32.lnk $(B)/win32s/oleaut32/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/oleaut32/oleaut32.lnk @$(B)/win32s/oleaut32/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/oleaut32/oleaut32.map file { $(OLEAUTOBJS) }
# WINSPOOL.DRV: w16's WINSPOOL for its own Win32s, its functions failing as Win32s's
# do (win32s/winspool/; ARCHITECTURE.md 12.23a)
WINSOBJS := $(B)/win32s/winspool/gen.o $(B)/win32s/winspool/winspool.o
winspool: $(DOS)/WINSPOOL.DRV
.PHONY: winspool
$(B)/win32s/winspool/gen.c $(B)/win32s/winspool/gen.lnk &: win32s/winspool/winspool.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< WINSPOOL $(B)/win32s/winspool/gen.c $(B)/win32s/winspool/gen.lnk
$(B)/win32s/winspool/gen.o: $(B)/win32s/winspool/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -iwin32s/common -fo=$@ $<
$(B)/win32s/winspool/%.o: win32s/winspool/%.c
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(DOS)/WINSPOOL.DRV: $(WINSOBJS) win32s/winspool/winspool.lnk $(B)/win32s/winspool/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/winspool/winspool.lnk @$(B)/win32s/winspool/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/winspool/winspool.map file { $(WINSOBJS) }
# NETAPI32.DLL: w16's NETAPI32 for its own Win32s, its functions failing as Win32s's
# do (win32s/netapi32/; ARCHITECTURE.md 12.23a)
NETAOBJS := $(B)/win32s/netapi32/gen.o $(B)/win32s/netapi32/netapi32.o
netapi32: $(DOS)/NETAPI32.DLL
.PHONY: netapi32
$(B)/win32s/netapi32/gen.c $(B)/win32s/netapi32/gen.lnk &: win32s/netapi32/netapi32.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< NETAPI32 $(B)/win32s/netapi32/gen.c $(B)/win32s/netapi32/gen.lnk
$(B)/win32s/netapi32/gen.o: $(B)/win32s/netapi32/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -iwin32s/common -fo=$@ $<
$(B)/win32s/netapi32/%.o: win32s/netapi32/%.c
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(DOS)/NETAPI32.DLL: $(NETAOBJS) win32s/netapi32/netapi32.lnk $(B)/win32s/netapi32/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/netapi32/netapi32.lnk @$(B)/win32s/netapi32/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/netapi32/netapi32.map file { $(NETAOBJS) }
# MPR.DLL: w16's MPR for its own Win32s, its functions failing as Win32s's
# do (win32s/mpr/; ARCHITECTURE.md 12.23a)
MPROBJS := $(B)/win32s/mpr/gen.o $(B)/win32s/mpr/mpr.o
mpr: $(DOS)/MPR.DLL
.PHONY: mpr
$(B)/win32s/mpr/gen.c $(B)/win32s/mpr/gen.lnk &: win32s/mpr/mpr.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< MPR $(B)/win32s/mpr/gen.c $(B)/win32s/mpr/gen.lnk
$(B)/win32s/mpr/gen.o: $(B)/win32s/mpr/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -iwin32s/common -fo=$@ $<
$(B)/win32s/mpr/%.o: win32s/mpr/%.c
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(DOS)/MPR.DLL: $(MPROBJS) win32s/mpr/mpr.lnk $(B)/win32s/mpr/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/mpr/mpr.lnk @$(B)/win32s/mpr/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/mpr/mpr.map file { $(MPROBJS) }
# CRTDLL.DLL: w16's C run-time DLL for its own Win32s, native code over
# KERNEL32 (win32s/crtdll/; ARCHITECTURE.md 12.23a)
CRTCC = $(W32KCC) -q -bt=nt -mf -zl -s -ecc -3s -fpi87 -zro -obmlr -wx -we
CRTOBJS := $(B)/win32s/crtdll/startup.o $(B)/win32s/crtdll/ctype.o $(B)/win32s/crtdll/string.o \
           $(B)/win32s/crtdll/io.o $(B)/win32s/crtdll/stdio.o $(B)/win32s/crtdll/printf.o \
           $(B)/win32s/crtdll/scanf.o $(B)/win32s/crtdll/conv.o $(B)/win32s/crtdll/math.o \
           $(B)/win32s/crtdll/time.o $(B)/win32s/crtdll/misc.o $(B)/win32s/crtdll/mbcs.o \
           $(B)/win32s/crtdll/process.o $(B)/win32s/crtdll/except.o $(B)/win32s/crtdll/fpu.o
crtdll: $(DOS)/CRTDLL.DLL
.PHONY: crtdll
$(B)/win32s/crtdll/gen.lnk: win32s/crtdll/crtdll.exports tools/mkcrtexp.py $(EXPORTS32)
	@mkdir -p $(@D)
	python3 tools/mkcrtexp.py $< $@
$(B)/win32s/crtdll/%.o: win32s/crtdll/%.c win32s/crtdll/crt.h
	@mkdir -p $(@D)
	$(CRTCC) -fo=$@ $<
$(B)/win32s/crtdll/fpu.o: win32s/crtdll/fpu.asm
	@mkdir -p $(@D)
	$(NASM) -f obj -o $@ $<
$(DOS)/CRTDLL.DLL: $(CRTOBJS) win32s/crtdll/crtdll.lnk $(B)/win32s/crtdll/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/crtdll/crtdll.lnk @$(B)/win32s/crtdll/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/crtdll/crtdll.map file { $(CRTOBJS) }
# OLEDLG.DLL: w16's OLE UI dialogs for its own Win32s, native code over OLE32
# (win32s/oledlg/; ARCHITECTURE.md 12.23a)
ODOBJS := $(B)/win32s/oledlg/gen.o $(B)/win32s/oledlg/oledlg.o $(B)/win32s/oledlg/icon.o \
          $(B)/win32s/oledlg/insobj.o $(B)/win32s/oledlg/chicon.o $(B)/win32s/oledlg/convert.o \
          $(B)/win32s/oledlg/busy.o $(B)/win32s/oledlg/verbs.o $(B)/win32s/oledlg/pastespl.o \
          $(B)/win32s/oledlg/links.o $(B)/win32s/oledlg/chsrc.o $(B)/win32s/oledlg/objprop.o
oledlg: $(DOS)/OLEDLG.DLL
.PHONY: oledlg
$(B)/win32s/oledlg/gen.c $(B)/win32s/oledlg/gen.lnk &: win32s/oledlg/oledlg.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< OLEDLG $(B)/win32s/oledlg/gen.c $(B)/win32s/oledlg/gen.lnk
$(B)/win32s/oledlg/gen.o: $(B)/win32s/oledlg/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/oledlg/%.o: win32s/oledlg/%.c win32s/oledlg/odi.h
	@mkdir -p $(@D)
	$(THUNK32CC) -ei -i=$(WATCOM)/h -i=$(WATCOM)/h/nt -fo=$@ $<
$(DOS)/OLEDLG.DLL: $(ODOBJS) win32s/oledlg/oledlg.lnk $(B)/win32s/oledlg/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/oledlg/oledlg.lnk @$(B)/win32s/oledlg/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/oledlg/oledlg.map file { $(ODOBJS) }
# COMCTL32.DLL: w16's COMCTL32 for its own Win32s (win32s/comctl32/; ARCHITECTURE.md 12.23a)
CCOBJS := $(B)/win32s/comctl32/gen.o $(B)/win32s/comctl32/thunk32.o $(B)/win32s/comctl32/cc.o $(B)/win32s/comctl32/progress.o \
           $(B)/win32s/comctl32/status.o $(B)/win32s/comctl32/trackbar.o \
           $(B)/win32s/comctl32/updown.o $(B)/win32s/comctl32/hotkey.o \
           $(B)/win32s/comctl32/header.o $(B)/win32s/comctl32/tab.o $(B)/win32s/comctl32/imagelist.o \
           $(B)/win32s/comctl32/toolbar.o $(B)/win32s/comctl32/listview.o \
           $(B)/win32s/comctl32/treeview.o $(B)/win32s/comctl32/misc.o \
           $(B)/win32s/comctl32/propsheet.o \
           $(B)/win32s/comctl32/tooltips.o \
           $(B)/win32s/comctl32/animate.o
comctl32: $(DOS)/COMCTL32.DLL
.PHONY: comctl32
$(B)/win32s/comctl32/gen.c $(B)/win32s/comctl32/gen.lnk &: win32s/comctl32/comctl32.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< COMCTL32 $(B)/win32s/comctl32/gen.c $(B)/win32s/comctl32/gen.lnk
$(B)/win32s/comctl32/gen.o: $(B)/win32s/comctl32/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/comctl32/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/comctl32/%.o: win32s/comctl32/%.c win32s/comctl32/cci.h
	@mkdir -p $(@D)
	$(THUNK32CC) -ei -i=$(WATCOM)/h -i=$(WATCOM)/h/nt -fo=$@ $<
$(B)/win32s/comctl32/comctl32.res: win32s/comctl32/comctl32.rc tools/mkccbmp.py
	@mkdir -p $(@D)
	python3 tools/mkccbmp.py $(B)/win32s/comctl32
	cd $(B)/win32s/comctl32 && $(WRC) -q -bt=nt -r -fo=comctl32.res $(CURDIR)/win32s/comctl32/comctl32.rc
$(DOS)/COMCTL32.DLL: $(CCOBJS) win32s/comctl32/comctl32.lnk $(B)/win32s/comctl32/gen.lnk $(B)/win32s/comctl32/comctl32.res
	@mkdir -p $(@D)
	$(WLINK) @win32s/comctl32/comctl32.lnk @$(B)/win32s/comctl32/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/comctl32/comctl32.map \
	    option resource=$(B)/win32s/comctl32/comctl32.res file { $(CCOBJS) }
# WSOCK32.DLL: Windows Sockets for w16's own Win32s, over the 16-bit WINSOCK.DLL (win32s/wsock32/)
WSOBJS := $(B)/win32s/wsock32/wsock32.o $(B)/win32s/wsock32/thunk32.o
wsock32: $(DOS)/WSOCK32.DLL
.PHONY: wsock32
$(B)/win32s/wsock32/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/wsock32/wsock32.o: win32s/wsock32/wsock32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(DOS)/WSOCK32.DLL: $(WSOBJS) win32s/wsock32/wsock32.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/wsock32/wsock32.lnk name $@ libpath $(WATCOM)/lib386/nt \
	    option map=$(B)/win32s/wsock32/wsock32.map file { $(WSOBJS) }
# RICHED32.DLL: w16's RICHEDIT class (RichEdit 1.0) for its own Win32s (win32s/riched32/)
REOBJS := $(B)/win32s/riched32/re.o $(B)/win32s/riched32/doc.o $(B)/win32s/riched32/layout.o \
          $(B)/win32s/riched32/rtf.o $(B)/win32s/riched32/ole.o
riched32: $(DOS)/RICHED32.DLL
.PHONY: riched32
$(B)/win32s/riched32/%.o: win32s/riched32/%.c win32s/riched32/re.h
	@mkdir -p $(@D)
	$(THUNK32CC) -ei -i=$(WATCOM)/h -i=$(WATCOM)/h/nt -fo=$@ $<
$(DOS)/RICHED32.DLL: $(REOBJS) win32s/riched32/riched32.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/riched32/riched32.lnk name $@ libpath $(WATCOM)/lib386/nt \
	    option map=$(B)/win32s/riched32/riched32.map file { $(REOBJS) }
# OLESVR32.DLL: w16's OLESVR32 for its own Win32s (win32s/olesvr32/; ARCHITECTURE.md 12.23a)
OSVROBJS := $(B)/win32s/olesvr32/gen.o $(B)/win32s/olesvr32/thunk32.o $(B)/win32s/olesvr32/olesvr32.o
olesvr32: $(DOS)/OLESVR32.DLL
.PHONY: olesvr32
$(B)/win32s/olesvr32/gen.c $(B)/win32s/olesvr32/gen.lnk &: win32s/olesvr32/olesvr32.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< OLESVR32 $(B)/win32s/olesvr32/gen.c $(B)/win32s/olesvr32/gen.lnk
$(B)/win32s/olesvr32/gen.o: $(B)/win32s/olesvr32/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/olesvr32/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/olesvr32/%.o: win32s/olesvr32/%.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(DOS)/OLESVR32.DLL: $(OSVROBJS) win32s/olesvr32/olesvr32.lnk $(B)/win32s/olesvr32/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/olesvr32/olesvr32.lnk @$(B)/win32s/olesvr32/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/olesvr32/olesvr32.map file { $(OSVROBJS) }
# WINMM.DLL: w16's WINMM for its own Win32s (win32s/winmm/; ARCHITECTURE.md 12.23a)
WINMOBJS := $(B)/win32s/winmm/gen.o $(B)/win32s/winmm/thunk32.o $(B)/win32s/winmm/winmm.o
winmm: $(DOS)/WINMM.DLL
.PHONY: winmm
$(B)/win32s/winmm/gen.c $(B)/win32s/winmm/gen.lnk &: win32s/winmm/winmm.spec tools/mkthunk32.py $(EXPORTS32)
	@mkdir -p $(@D)
	WATCOM=$(WATCOM) python3 tools/mkthunk32.py $< WINMM $(B)/win32s/winmm/gen.c $(B)/win32s/winmm/gen.lnk
$(B)/win32s/winmm/gen.o: $(B)/win32s/winmm/gen.c win32s/common/thunk32.h
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/winmm/thunk32.o: win32s/common/thunk32.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -fo=$@ $<
$(B)/win32s/winmm/%.o: win32s/winmm/%.c win32s/common/thunk32.h
	@mkdir -p $(@D)
	$(THUNK32CC) -iwin32s/user32 -fo=$@ $<
$(DOS)/WINMM.DLL: $(WINMOBJS) win32s/winmm/winmm.lnk $(B)/win32s/winmm/gen.lnk
	@mkdir -p $(@D)
	$(WLINK) @win32s/winmm/winmm.lnk @$(B)/win32s/winmm/gen.lnk name $@ \
	    libpath $(WATCOM)/lib386/nt option map=$(B)/win32s/winmm/winmm.map file { $(WINMOBJS) }
# WIN32S16.DLL: w16's Win32s 16-bit support library (win32s/win32s16/;
# ARCHITECTURE.md 12.23); large model, 386, SS != DS, FS/GS preserved
W32S16CFLAGS := -q -bt=windows -ml -zu -3 -zfp -zgp -s -zl -ox -wx -we \
                -nt=W32S16_TEXT $(W32S16_DEFS) -i=$(WATCOM)/h -i=$(WATCOM)/h/win
W32S16OBJS   := $(B)/win32s16/entry.o $(B)/win32s16/main.o \
                $(B)/win32s16/vxd.o $(B)/win32s16/modtab.o $(B)/win32s16/thunk.o \
                $(B)/win32s16/ops16.o
win32s16: $(DOS)/WIN32S16.DLL
.PHONY: win32s16
$(B)/win32s16/%.o: win32s/win32s16/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/win32s16/%.o: win32s/win32s16/%.c win32s/win32s16/win32s16.h
	@mkdir -p $(@D)
	$(WCC) $(W32S16CFLAGS) -fo=$@ $<
$(B)/win32s16/w32s16ver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 1.30.0.0 --product 3.10.0.103 --type 2 \
	    "CompanyName=w16 project" \
	    "FileDescription=w16 Win32s 16-bit Support Library" \
	    FileVersion=1.30 InternalName=WIN32S16 \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=WIN32S16.DLL ProductName=w16 ProductVersion=3.10
$(B)/win32s16/win32s16.res: win32s/win32s16/win32s16.rc $(B)/win32s16/w32s16ver.bin
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=$(B)/win32s16 -fo=$@ $<
$(DOS)/WIN32S16.DLL: $(W32S16OBJS) $(B)/win32s16/win32s16.res win32s/win32s16/win32s16.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @win32s/win32s16/win32s16.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/win32s16/win32s16.map option resource=$(B)/win32s16/win32s16.res \
	    file { $(W32S16OBJS) }
	python3 tools/nemark.py $@ 3.10

# W32SYS.DLL: w16's Win32s 16-bit loader and PE-resource library
# (win32s/w32sys/; ARCHITECTURE.md 12.24); large model, 286, SS != DS,
# no C runtime
W32SYSCFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we \
                -nt=W32SYS_TEXT -i=$(WATCOM)/h -i=$(WATCOM)/h/win
W32SYSOBJS   := $(B)/win32s/w32sys/entry.o $(B)/win32s/w32sys/pe.o \
                $(B)/win32s/w32sys/verconv.o $(B)/win32s/w32sys/exec.o
w32sys: $(DOS)/W32SYS.DLL
.PHONY: w32sys
$(B)/win32s/w32sys/%.o: win32s/w32sys/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/win32s/w32sys/%.o: win32s/w32sys/%.c win32s/w32sys/w32sys.h
	@mkdir -p $(@D)
	$(WCC) $(W32SYSCFLAGS) -fo=$@ $<
$(B)/win32s/w32sys/w32sysver.bin: tools/mkver.py $(VERTEXT)
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 1.30.172.0 --product 3.10.0.103 --type 2 \
	    "CompanyName=w16 project" \
	    "FileDescription=w16 Win32s 16-bit Loader Library" \
	    FileVersion=1.30 InternalName=W32SYS \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=W32SYS.DLL ProductName=w16 ProductVersion=3.10
$(B)/win32s/w32sys/w32sys.res: win32s/w32sys/w32sys.rc $(B)/win32s/w32sys/w32sysver.bin
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=$(B)/win32s/w32sys -fo=$@ $<
$(DOS)/W32SYS.DLL: $(W32SYSOBJS) $(B)/win32s/w32sys/w32sys.res win32s/w32sys/w32sys.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @win32s/w32sys/w32sys.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/win32s/w32sys/w32sys.map option resource=$(B)/win32s/w32sys/w32sys.res \
	    file { $(W32SYSOBJS) }
	python3 tools/nemark.py $@ 3.10
