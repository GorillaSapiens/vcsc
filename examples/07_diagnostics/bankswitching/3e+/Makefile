# This file is covered under CC0-1.0. See examples/LICENSE.txt.
ROOT ?= ../../../..
VCSC ?= $(ROOT)/driver/vcsc
VCS_DIR ?= $(ROOT)/libraries/vcs
PERL ?= perl
FONT_SUBSET_DIR ?= .
FONT_SUBSET_TOOL := $(VCS_DIR)/fonts/make_font_subset.pl
FONT_SUBSET_FLAGS := --license examples/LICENSE.txt
VCSC_BUILD_DEPS := $(VCSC) $(ROOT)/compiler/vcsc-cc1 $(ROOT)/assembler/vcsc-as \
	$(ROOT)/linker/vcsc-ld $(ROOT)/libraries/runtime/libvcsc.l26 \
	$(wildcard $(VCS_DIR)/*.c26) $(wildcard $(VCS_DIR)/3E+/*.c26 $(VCS_DIR)/3E+/*.s26)
SOURCE := 3eplus_diagnostic.c26
TARGET := 3eplus_diagnostic.bin
all: $(TARGET)
$(TARGET): ../splash.c26 status_font.c26 cart_type_font.c26
$(TARGET): $(SOURCE) $(VCSC_BUILD_DEPS)
	$(VCSC) -I $(VCS_DIR) -Map 3eplus_diagnostic.map $(SOURCE) -o $@

fonts:
	$(PERL) $(FONT_SUBSET_TOOL) $(FONT_SUBSET_FLAGS) --bank bank8 $(VCS_DIR)/fonts/big_ascii.c26 $(FONT_SUBSET_DIR)/status_font.c26 status_glyphs ' pasFAIL'
	$(PERL) $(FONT_SUBSET_TOOL) $(FONT_SUBSET_FLAGS) --bank bank5 $(VCS_DIR)/fonts/default_ascii.c26 $(FONT_SUBSET_DIR)/cart_type_font.c26 cart_type_glyphs ' 3E+'

clean:
	rm -f 3eplus_diagnostic.bin 3eplus_diagnostic.map 3eplus_diagnostic.hex 3eplus_diagnostic.sym 3eplus_diagnostic.lst 3eplus_diagnostic.cfg
play: $(TARGET)
	echo WARNING: ignoring user specific settings
	stella -dev.settings 1 -dev.stats 1 -dev.tv.jitter 0 -basedir "$(CURDIR)" -userdir "$(CURDIR)" -bs 3E+ "$(CURDIR)/$(TARGET)"
.PHONY: all clean play fonts
