# This file is covered under CC0-1.0. See examples/LICENSE.txt.
ROOT ?= ../../../..
VCSC ?= $(ROOT)/driver/vcsc
VCS_DIR ?= $(ROOT)/libraries/vcs
VCSC_BUILD_DEPS := $(VCSC) $(ROOT)/compiler/vcsc-cc1 $(ROOT)/assembler/vcsc-as \
	$(ROOT)/linker/vcsc-ld $(ROOT)/libraries/runtime/libvcsc.l26 \
	$(wildcard $(VCS_DIR)/*.c26) $(wildcard $(VCS_DIR)/3E+/*.c26 $(VCS_DIR)/3E+/*.s26)
SOURCE := 3eplus_diagnostic.c26
TARGET := 3eplus_diagnostic.bin
all: $(TARGET)
$(TARGET): ../splash.c26
$(TARGET): $(SOURCE) $(VCSC_BUILD_DEPS) status_font.c26 cart_type_font.c26
	$(VCSC) -I $(VCS_DIR) -Map 3eplus_diagnostic.map $(SOURCE) -o $@

clean:
	rm -f 3eplus_diagnostic.bin 3eplus_diagnostic.map 3eplus_diagnostic.hex 3eplus_diagnostic.sym 3eplus_diagnostic.lst 3eplus_diagnostic.cfg
play: $(TARGET)
	echo WARNING: ignoring user specific settings
	stella -dev.settings 1 -dev.stats 1 -dev.tv.jitter 0 -basedir "$(CURDIR)" -userdir "$(CURDIR)" -bs 3E+ "$(CURDIR)/$(TARGET)"
.PHONY: all clean play
