# This file is covered under CC0-1.0. See examples/LICENSE.txt.
ROOT ?= ../../../..
VCSC ?= $(ROOT)/driver/vcsc
VCS_DIR ?= $(ROOT)/libraries/vcs
VCSC_BUILD_DEPS := $(VCSC) $(ROOT)/compiler/vcsc-cc1 $(ROOT)/assembler/vcsc-as \
	$(ROOT)/linker/vcsc-ld $(ROOT)/libraries/runtime/libvcsc.l26 \
	$(wildcard $(VCS_DIR)/*.c26) $(wildcard $(VCS_DIR)/EF/*.c26 $(VCS_DIR)/EF/*.s26)
SOURCE := ef_diagnostic.c26
TARGET := ef_diagnostic.bin
all: $(TARGET)
$(TARGET): ../splash.c26
$(TARGET): $(SOURCE) ../bef_display.c26 ../bef_probe_16.c26 ../bef_status_font.c26 $(VCSC_BUILD_DEPS)
	$(VCSC) -I $(VCS_DIR) -Map $(@:.bin=.map) $(SOURCE) -o $@
clean:
	rm -f $(TARGET) ef_diagnostic.map ef_diagnostic.hex ef_diagnostic.sym ef_diagnostic.lst ef_diagnostic.cfg
play: $(TARGET)
	echo WARNING: ignoring user specific settings
	stella -dev.tv.jitter 0 -basedir "$(CURDIR)" -userdir "$(CURDIR)" -bs EF "$(CURDIR)/$(TARGET)"
.PHONY: all clean play
