# ---- COMMCTRL.DLL: the 16-bit common controls (shell/commctrl;
# ARCHITECTURE.md 15.7a), included by the Makefile; installed as
# SYSTEM\COMMCTRL.DLL. File Manager's toolbar and status bar.
CMC_CFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -zp1 \
            -i=$(WATCOM)/h -i=$(WATCOM)/h/win -ishell/commctrl
CMC_SRC    := entry lib status toolbar custom header updown track draglist
CMC_OBJS   := $(CMC_SRC:%=$(B)/commctrl/%.o)

.PHONY: commctrl
commctrl: $(DOS)/COMMCTRL.DLL
dos: $(DOS)/COMMCTRL.DLL
$(B)/commctrl/%.o: shell/commctrl/%.c shell/commctrl/cc.h
	@mkdir -p $(@D)
	$(WCC) $(CMC_CFLAGS) -fo=$@ $<
$(B)/commctrl/%.o: shell/commctrl/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/commctrl/ccver.bin: tools/mkver.py
	@mkdir -p $(@D)
	python3 tools/mkver.py $@ --file 3.11.0.300 --type 2 \
	    "CompanyName=w16 project" "FileDescription=Common controls library" \
	    FileVersion=3.11 InternalName=COMMCTRL \
	    "LegalCopyright=Public domain (CC0 1.0), see the w16 repository" \
	    OriginalFilename=COMMCTRL.DLL ProductName=w16 ProductVersion=3.11
$(B)/commctrl/commctrl.res: shell/commctrl/commctrl.rc shell/commctrl/cc.h $(B)/commctrl/ccver.bin $(B)/shell/winfile/winfile.ico
	@mkdir -p $(@D)
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/commctrl -i=$(B)/shell/winfile -i=$(B)/commctrl -fo=$@ $<
$(DOS)/COMMCTRL.DLL: $(CMC_OBJS) $(B)/commctrl/commctrl.res shell/commctrl/commctrl.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/commctrl/commctrl.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/commctrl/commctrl.map \
	    option resource=$(B)/commctrl/commctrl.res file { $(CMC_OBJS) }
	python3 tools/nemark.py $@ 3.10

# the install tree: SYSTEM\COMMCTRL.DLL
install-tree: $(W16SYS)/COMMCTRL.DLL
$(W16SYS)/COMMCTRL.DLL: $(DOS)/COMMCTRL.DLL
	@mkdir -p $(@D)
	cp $< $@
