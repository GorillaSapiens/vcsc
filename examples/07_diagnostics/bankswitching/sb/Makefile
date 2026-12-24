# This file is covered under CC0-1.0. See examples/LICENSE.txt.
ROOT ?= ../../../..
VCSC ?= $(ROOT)/driver/vcsc
VCS_DIR ?= $(ROOT)/libraries/vcs
PERL ?= perl
STELLA ?= stella
STELLA_SPEED ?= 1000
BUILD_DIR ?= .
SOURCE ?= sb_diagnostic.c26

GEN_DIR := $(BUILD_DIR)/.sb-build
MATRIX_TOOL := ../bef/make_matrix.pl
TARGETS := $(addprefix $(BUILD_DIR)/,sb128_diagnostic.bin sb256_diagnostic.bin)
FONT_SUBSET_TOOL := $(VCS_DIR)/fonts/make_font_subset.pl
FONT_SUBSET_FLAGS := --license examples/LICENSE.txt --bank bank0
FONT_SUBSET_DIR ?= .
VCSC_BUILD_DEPS := $(VCSC) $(ROOT)/compiler/vcsc-cc1 $(ROOT)/assembler/vcsc-as \
	$(ROOT)/linker/vcsc-ld $(ROOT)/libraries/runtime/libvcsc.l26 \
	$(wildcard $(VCS_DIR)/*.c26 $(VCS_DIR)/SB/*.c26)

all: $(TARGETS)

# Separate row objects keep the full ordered matrix cheap to link.
ROW_STARTS_32 := 0 16
ROW_STARTS_64 := 0 16 32 48
matrix_rows = $(addprefix $(GEN_DIR)/$(1)/rows_,$(addsuffix .c26,$(ROW_STARTS_$(2))))
define diagnostic
$(GEN_DIR)/$(1)/matrix.inc: $(MATRIX_TOOL) Makefile
	mkdir -p $$(@D)
	$(PERL) $$< $(2) main > $$@.tmp
	mv $$@.tmp $$@

$(GEN_DIR)/$(1)/rows_%.c26: $(MATRIX_TOOL) Makefile
	mkdir -p $$(@D)
	$(PERL) $$< $(2) $$* SB > $$@.tmp
	mv $$@.tmp $$@

$(BUILD_DIR)/sb$(1)_diagnostic.bin: $(SOURCE) ../splash.c26 status_font.c26 cart_type_font.c26 Makefile $(VCSC_BUILD_DEPS) $(GEN_DIR)/$(1)/matrix.inc $(call matrix_rows,$(1),$(2))
	$(VCSC) -I . -I $(VCS_DIR) -I $(GEN_DIR)/$(1) -DVCSC_SB_BANKS=$(2) $(VCSC_FLAGS) \
		-Map $$(@:.bin=.map) $(SOURCE) $(call matrix_rows,$(1),$(2)) -o $$@
endef

$(eval $(call diagnostic,128,32))
$(eval $(call diagnostic,256,64))

fonts:
	$(PERL) $(FONT_SUBSET_TOOL) $(FONT_SUBSET_FLAGS) $(VCS_DIR)/fonts/big_ascii.c26 $(FONT_SUBSET_DIR)/status_font.c26 status_glyphs ' pasFAIL'
	$(PERL) $(FONT_SUBSET_TOOL) $(FONT_SUBSET_FLAGS) $(VCS_DIR)/fonts/default_ascii.c26 $(FONT_SUBSET_DIR)/cart_type_font.c26 cart_type_glyphs ' SB'

play: $(TARGETS)
	set -e; for bin in $(abspath $(TARGETS)); do \
		echo WARNING: ignoring user specific settings; \
		$(STELLA) -dev.settings 1 -dev.stats 1 -dev.tv.jitter 0 -basedir "$(CURDIR)" -speed $(STELLA_SPEED) -userdir "$(CURDIR)" "$$bin"; \
	done

clean:
	rm -f $(TARGETS) $(foreach ext,map hex sym lst cfg,$(TARGETS:.bin=.$(ext)))
	rm -f $(foreach size,128 256,$(GEN_DIR)/$(size)/matrix.inc $(GEN_DIR)/$(size)/rows_*.c26 $(GEN_DIR)/$(size)/*.tmp)

.PHONY: all clean fonts play
