# ---- W16NET.DRV: w16's network driver, for File Manager and the others (drivers/network; ARCHITECTURE.md 24a),
# included by the Makefile; installed in SYSTEM. SYSTEM.INI [boot] network.drv=w16net.drv turns it on
NWD_CFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -zp1 -nt=NET_TEXT -i=$(WATCOM)/h -i=$(WATCOM)/h/win -idrivers/network
NWD_OBJS   := $(B)/network/entry.o $(B)/network/w16net.o
dos: $(DOS)/W16NET.DRV
$(B)/network/w16net.o: drivers/network/w16net.c drivers/network/w16net.h
	@mkdir -p $(@D)
	$(WCC) $(NWD_CFLAGS) -fo=$@ $<
$(B)/network/entry.o: drivers/network/entry.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/network/w16netver.bin: tools/mkver.py
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 1.0.0.0 --type 3 --subtype 6 \
	    "CompanyName=w16 project" "FileDescription=Network driver" FileVersion=1.0 InternalName=w16net.drv \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=w16net.drv ProductName=w16 ProductVersion=3.10
$(B)/network/w16net.res: drivers/network/w16net.rc drivers/network/w16net.h $(B)/network/w16netver.bin
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=drivers/network -i=$(B)/network -fo=$@ $<
$(DOS)/W16NET.DRV: $(NWD_OBJS) $(B)/network/w16net.res drivers/network/w16net.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @drivers/network/w16net.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/network/w16net.map option resource=$(B)/network/w16net.res file { $(NWD_OBJS) }
	python3 tools/nemark.py $@ 3.10
install-tree: $(W16SYS)/W16NET.DRV
$(W16SYS)/W16NET.DRV: $(DOS)/W16NET.DRV
	@mkdir -p $(@D)
	cp $< $@
