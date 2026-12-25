# ---- RECORDER.EXE and RECORDER.DLL, the macro recorder (shell/recorder;
# ARCHITECTURE.md 15.26), included by the Makefile ----
RECD_CFLAGS := -q -bt=windows -ml -zu -2 -s -zl -ox -wx -we -zp1 -nt=REC_TEXT \
            -i=$(WATCOM)/h -i=$(WATCOM)/h/win -ishell/recorder
RECD_OBJ := $(patsubst %,$(B)/shell/recorder/%.o,entry i4 recdll)
REC_OBJ  := $(B)/shell/start.o $(patsubst %,$(B)/shell/recorder/%.o,main keys file dlg)
shell: $(DOS)/RECORDER.EXE $(DOS)/RECORDER.DLL
$(B)/shell/recorder/%.o: shell/recorder/%.asm
	@mkdir -p $(@D)
	$(NASM) $(NFLAGS) -o $@ $<
$(B)/shell/recorder/recdll.o: shell/recorder/recdll.c shell/recorder/rec.h
	@mkdir -p $(@D)
	$(WCC) $(RECD_CFLAGS) -fo=$@ $<
$(DOS)/RECORDER.DLL: $(RECD_OBJ) shell/recorder/recdll.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/recorder/recdll.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/recorder/recdll.map file { $(RECD_OBJ) }
	python3 tools/nemark.py $@ 3.10
$(B)/shell/recorder/recorder.ico: tools/recordericon.py tools/mkicons.py
	@mkdir -p $(@D)
	python3 tools/recordericon.py $@
$(B)/shell/recorder/%.o: shell/recorder/%.c shell/recorder/recorder.h shell/recorder/rec.h
	@mkdir -p $(@D)
	$(WCC) $(SCFLAGS) -fo=$@ $<
$(B)/shell/recorder/recorder.res: shell/recorder/recorder.rc shell/recorder/recorder.h $(B)/shell/recorder/recorder.ico
	$(WRC) -q -r -bt=windows -i=$(WATCOM)/h/win -i=shell/recorder -i=$(B)/shell/recorder -fo=$@ $<
$(DOS)/RECORDER.EXE: $(REC_OBJ) $(B)/shell/recorder/recorder.res shell/recorder/recorder.lnk tools/nemark.py
	@mkdir -p $(@D)
	$(WLINK) @shell/recorder/recorder.lnk name $@ libpath $(WATCOM)/lib286/win \
	    option map=$(B)/shell/recorder/recorder.map \
	    option resource=$(B)/shell/recorder/recorder.res file { $(REC_OBJ) }
	python3 tools/nemark.py $@ 3.10

# the install tree
install-tree: $(W16)/RECORDER.EXE $(W16)/RECORDER.DLL
$(W16)/RECORDER.EXE: $(DOS)/RECORDER.EXE
	@mkdir -p $(@D)
	cp $< $@
$(W16)/RECORDER.DLL: $(DOS)/RECORDER.DLL
	@mkdir -p $(@D)
	cp $< $@
