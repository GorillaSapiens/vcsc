# This file is covered under CC0-1.0. See examples/LICENSE.txt.
ROOT ?= ../../../..
VCSC ?= $(ROOT)/driver/vcsc
VCS_DIR ?= $(ROOT)/libraries/vcs
VCSC_BUILD_DEPS := $(VCSC) $(ROOT)/compiler/vcsc-cc1 $(ROOT)/assembler/vcsc-as \
	$(ROOT)/linker/vcsc-ld $(ROOT)/libraries/runtime/libvcsc.l26 \
	$(wildcard $(VCS_DIR)/*.c26) $(wildcard $(VCS_DIR)/BFSC/*.c26 $(VCS_DIR)/BFSC/*.s26)
SOURCE := bfsc_diagnostic.c26
TARGET := bfsc_diagnostic.bin
all: $(TARGET)
$(TARGET): ../splash.c26
$(TARGET): $(SOURCE) ../bef_display.c26 ../bef_probe_64.c26 ../bef_status_font.c26 $(VCSC_BUILD_DEPS)
	$(VCSC) -I $(VCS_DIR) -Map $(@:.bin=.map) $(SOURCE) -o $@
clean:
	rm -f $(TARGET) bfsc_diagnostic.map bfsc_diagnostic.hex bfsc_diagnostic.sym bfsc_diagnostic.lst bfsc_diagnostic.cfg
play: $(TARGET)
	echo WARNING: ignoring user specific settings
	stella -dev.tv.jitter 0 -basedir "$(CURDIR)" -userdir "$(CURDIR)" -bs BFSC "$(CURDIR)/$(TARGET)"
.PHONY: all clean play
