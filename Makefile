# SPDX-FileCopyrightText: 2026 The Bootloader
# SPDX-License-Identifier: Apache-2.0
# CAI-201 clock firmware. Run tools/setup.sh first. Targets: all test flash diag diag-flash rtc-test rtc-test-flash monitor drift drift-predict t0 size clean
MCU  ?= stc8g
UI   ?= traditional
PORT ?= /dev/ttyUSB0
SDCC ?= toolchain/sdcc/bin/sdcc

ifeq ($(MCU),stc8g)
DEF := MCU_STC8G
CODE := 17408
XRAM := 1024
else ifeq ($(MCU),stc15w)
DEF := MCU_STC15W
CODE := 13312
XRAM := 256
else
$(error MCU must be stc8g or stc15w)
endif

# VOICE=1 adds spoken prompts (docs/AUDIO.md). Off: not intelligible enough on the buzzer.
VOICE ?= 0
ifeq ($(VOICE),1)
ifneq ($(MCU)-$(UI),stc8g-traditional)
$(error VOICE=1 needs MCU=stc8g and UI=traditional)
endif
endif

# The speaker of VOICE=1: male or female
SPEAKER ?= male

B    := build/$(MCU)-$(UI)$(if $(filter 1,$(VOICE)),-voice-$(SPEAKER))
SRCS := main app hal tm1650 ds1302 music settings keys clock draw fields ui_$(UI)
# Settings from web/clock.html (docs/LIGHT.md). There is no room for both this and the voice.
ifneq ($(VOICE),1)
SRCS += light remote
DEF  += -DLIGHT
# Daylight saving time (docs/DST.md)
SRCS += dst
DEF  += -DDST
# Status report on the serial port (docs/SERIAL.md). Only the STC8G has room for it.
ifeq ($(MCU),stc8g)
SRCS += report
DEF  += -DREPORT
# Temperature compensation of the clock crystal (docs/LIGHT.md): room only here too
DEF  += -DTCOMP
endif
endif
ifeq ($(VOICE),1)
SRCS += voice celp
DEF  += -DVOICE -Isrc/speech/$(SPEAKER)
endif
RELS := $(SRCS:%=$(B)/%.rel)
HEX  := $(B)/cai201.hex
CFLAGS := -mmcs51 --model-small --std-c11 --opt-code-size --disable-warning 110 -D$(DEF)
LFLAGS := --code-size $(CODE) --xram-size $(XRAM) --iram-size 256

all: $(HEX)

$(B):
	mkdir -p $@

$(B)/%.rel: src/%.c $(wildcard src/*.h src/speech/*/*.h) Makefile | $(B)
	$(SDCC) $(CFLAGS) -c $< -o $@

$(HEX): $(RELS)
	$(SDCC) $(CFLAGS) $(LFLAGS) $^ -o $(B)/cai201.ihx
	mv $(B)/cai201.ihx $@
	@grep -E "ROM/EPROM|EXTERNAL RAM|Stack starts" $(B)/cai201.mem

# Bring-up diagnostic: beeps, lights each digit in red, green and blue, reports over serial
DIAG := $(B)/diag.hex
$(DIAG): $(B)/diag.rel $(B)/ds1302.rel
	$(SDCC) $(CFLAGS) $(LFLAGS) $^ -o $(B)/diag.ihx
	mv $(B)/diag.ihx $@

diag: $(DIAG)

# RTC test: does the clock chip (perhaps not a genuine DS1302) do what the sub-second timing relies on?
# make rtc-test-flash, then make monitor. docs/RTCTEST.md
RTCTEST := $(B)/rtctest.hex
$(B)/ds1302_raw.rel: src/ds1302.c src/ds1302.h src/board.h Makefile | $(B)
	$(SDCC) $(CFLAGS) -DRTC_RAW -DDST -c $< -o $@
$(RTCTEST): $(B)/rtctest.rel $(B)/ds1302_raw.rel
	$(SDCC) $(CFLAGS) $(LFLAGS) $^ -o $(B)/rtctest.ihx
	mv $(B)/rtctest.ihx $@

rtc-test: $(RTCTEST)

rtc-test-flash: $(RTCTEST)
	tools/flash.sh $(MCU) $(PORT) $(RTCTEST)

diag-flash: $(DIAG)
	tools/flash.sh $(MCU) $(PORT) $(DIAG)

monitor:
	toolchain/venv/bin/python -m serial.tools.miniterm --raw $(PORT) 9600

# How fast or slow the clock runs, more precise the longer it runs (docs/SERIAL.md).
# make drift [HOURS=24] [LOG=drift.csv] [PC_ERROR=0.010]   PC_ERROR: how far this computer's time may be off, in s
PCERR = $(if $(PC_ERROR),--pc-error $(PC_ERROR))
drift:
	@toolchain/venv/bin/python tools/drift.py $(PORT) $(if $(HOURS),--hours $(HOURS)) $(if $(LOG),--log $(LOG)) $(PCERR)

# How precise make drift will be after how long. Needs no clock.
drift-predict:
	@toolchain/venv/bin/python tools/drift.py --predict $(PCERR)

# The crystal's curve (T0, drift there, and with three logs its steepness): make t0 LOGS="warm.csv cool.csv mid.csv"
t0:
	@toolchain/venv/bin/python tools/drift.py --compare $(LOGS) $(PCERR)

size: $(HEX)
	@cat $(B)/cai201.mem

build/sim: test/sim.c test/light_vectors.h
	mkdir -p build
	$(CC) -O3 -Wall -Wextra -o $@ $< -lm

# Every combination of chip, user interface and display, and the spoken prompts, in parallel
test: build/sim
	@python3 test/drift_test.py
	@python3 -B test/t0_page_test.py
	@python3 -B test/clock_page_test.py
	@python3 -B test/dst_test.py
	@for m in stc8g stc15w; do for u in classic traditional; do \
	  $(MAKE) --no-print-directory MCU=$$m UI=$$u VOICE=0 all || exit 1; done; done
	@$(MAKE) --no-print-directory MCU=stc8g UI=traditional VOICE=1 SPEAKER=male all
	@$(MAKE) --no-print-directory MCU=stc8g rtc-test
	@rm -f build/test-*.log build/rtc-*.log; \
	for c in good noreset gated; do \
	  SIM_RTC=$$c build/sim stc8g build/stc8g-traditional/rtctest.hex 150 tm1650 > build/rtc-$$c.log 2>&1 & done; \
	for m in stc8g stc15w; do for u in classic traditional; do \
	  for d in rgb tm1650; do \
	    (build/sim $$m build/$$m-$$u/cai201.hex 0 $$d $$u; echo "exit $$?") > build/test-$$m-$$u-$$d.log & \
	  done; done; done; \
	(build/sim stc8g build/stc8g-traditional-voice-male/cai201.hex 0 tm1650 traditional voice; \
	  echo "exit $$?") > build/test-voice.log & \
	(SIM_RTC=noreset build/sim stc8g build/stc8g-traditional/cai201.hex 0 tm1650 traditional; \
	  echo "exit $$?") > build/test-offbrand-stc8g.log & \
	(SIM_RTC=noreset build/sim stc15w build/stc15w-traditional/cai201.hex 0 rgb traditional; \
	  echo "exit $$?") > build/test-offbrand-stc15w.log & \
	wait; cat build/test-*.log; \
	[ "$$(cat build/test-*.log | grep -c '^exit 0$$')" = 11 ] || { echo "TESTS FAILED"; exit 1; }
	@grep -q "RESULT: the chip behaves" build/rtc-good.log && ! grep -q DIFFERENT build/rtc-good.log && \
	  grep -q "restarts, like a genuine DS1302" build/rtc-good.log && \
	  grep -q "RESULT: the chip behaves" build/rtc-noreset.log && ! grep -q DIFFERENT build/rtc-noreset.log && \
	  grep -q "does not restart, unlike a genuine DS1302" build/rtc-noreset.log && \
	  grep -q "Halt up to 1 s: a restart begins a new second, the first one 1000" build/rtc-noreset.log && \
	  grep -q "RESULT: the chip DIFFERS" build/rtc-gated.log && grep -q "Halt: the restart keeps the old beat" build/rtc-gated.log && \
	  [ "$$(cat build/rtc-good.log build/rtc-noreset.log build/rtc-gated.log | grep -Ec "moved [+-][0-9]\.[0-9] ms in all")" = 3 ] && \
	  echo "RTC test firmware: right verdicts for a genuine DS1302, one like the user's, one that only pauses" || \
	  { echo "RTC TEST FIRMWARE FAILED: build/rtc-*.log"; exit 1; }

flash: $(HEX)
	tools/flash.sh $(MCU) $(PORT) $(HEX)

clean:
	rm -rf build

.PHONY: all diag diag-flash rtc-test rtc-test-flash monitor drift drift-predict t0 size test flash clean
