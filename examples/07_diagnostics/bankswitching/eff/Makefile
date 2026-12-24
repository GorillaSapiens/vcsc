# This file is covered under CC0-1.0. See examples/LICENSE.txt.
ROOT ?= ../../../..
VCSC ?= $(ROOT)/driver/vcsc
VCS_DIR ?= $(ROOT)/libraries/vcs
PERL ?= perl
STELLA ?= stella
BUILD_DIR ?= .
SOURCE ?= eff_diagnostic.c26
TARGET := $(BUILD_DIR)/eff_diagnostic.bin
FONT_SUBSET_TOOL := $(VCS_DIR)/fonts/make_font_subset.pl
FONT_SUBSET_FLAGS := --license examples/LICENSE.txt --bank bank0
FONT_SUBSET_DIR ?= .
VCSC_BUILD_DEPS := $(VCSC) $(ROOT)/compiler/vcsc-cc1 $(ROOT)/assembler/vcsc-as \
	$(ROOT)/linker/vcsc-ld $(ROOT)/libraries/runtime/libvcsc.l26 \
	$(wildcard $(VCS_DIR)/*.c26 $(VCS_DIR)/EF/*.c26 $(VCS_DIR)/EFF/*.c26)

all: $(TARGET)

$(TARGET): $(SOURCE) status_font.c26 cart_type_font.c26 ../splash.c26 Makefile $(VCSC_BUILD_DEPS)
	mkdir -p $(@D)
	$(VCSC) -I . -I $(VCS_DIR) -Map $(@:.bin=.map) $(SOURCE) -o $@

fonts:
	$(PERL) $(FONT_SUBSET_TOOL) $(FONT_SUBSET_FLAGS) $(VCS_DIR)/fonts/big_ascii.c26 $(FONT_SUBSET_DIR)/status_font.c26 status_glyphs ' pasFAILwit/-\|'
	$(PERL) $(FONT_SUBSET_TOOL) $(FONT_SUBSET_FLAGS) $(VCS_DIR)/fonts/default_ascii.c26 $(FONT_SUBSET_DIR)/cart_type_font.c26 cart_type_glyphs ' EF'

play: $(TARGET)
	echo WARNING: this diagnostic overwrites all 2048 bytes of the EFF EEPROM
	echo WARNING: ignoring user specific settings
	$(STELLA) -dev.settings 1 -dev.stats 1 -dev.tv.jitter 0 -basedir "$(CURDIR)" -userdir "$(CURDIR)" "$(abspath $(TARGET))"

clean:
	rm -f $(TARGET) $(foreach ext,map hex sym lst cfg,$(TARGET:.bin=.$(ext)))

.PHONY: all fonts play clean
