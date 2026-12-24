# This file is covered under CC0-1.0. See examples/LICENSE.txt.
ROOT ?= ../../../..
VCSC ?= $(ROOT)/driver/vcsc
VCSC_AS ?= $(ROOT)/assembler/vcsc-as
VCS_DIR ?= $(ROOT)/libraries/vcs
PERL ?= perl
STELLA ?= stella
STELLA_SPEED ?= 1000
BUILD_DIR ?= .

GEN_DIR := $(BUILD_DIR)/.bef-build
VARIANTS := bf bfsc df dfsc ef efsc
TARGETS := $(addprefix $(BUILD_DIR)/,$(addsuffix _diagnostic.bin,$(VARIANTS)))
VCSC_BUILD_DEPS := $(VCSC) $(ROOT)/compiler/vcsc-cc1 $(ROOT)/assembler/vcsc-as \
	$(ROOT)/linker/vcsc-ld $(ROOT)/libraries/runtime/libvcsc.l26 \
	$(wildcard $(VCS_DIR)/*.c26)
SOURCES := bef_diagnostic.c26 display.c26 matrix.c26 status_font.c26 cart_type_font.c26 Makefile
ROW_STARTS_16 := 0
ROW_STARTS_32 := 0 16
ROW_STARTS_64 := 0 16 32 48
matrix_rows = $(addprefix $(GEN_DIR)/$(1)/bef_rows_,$(addsuffix .c26,$(ROW_STARTS_$(2))))

all: $(TARGETS)

$(TARGETS): ../splash.c26

# One private generated-source directory per ROM, so parallel builds cannot
# read another variant's guard, row bodies or mapper declarations.
# Arguments: output stem, mapper, bank count, ordinary ROM allocation size.
# Ordinary ROM ends at physical offset $D00, before the replicated guard.
define diagnostic
$(GEN_DIR)/$(1)/bef_rows.c26: make_matrix.pl Makefile
	mkdir -p $$(@D)
	$(PERL) $$< $(3) main > $$@.tmp
	mv $$@.tmp $$@

$(GEN_DIR)/$(1)/bef_rows_%.c26: make_matrix.pl Makefile
	mkdir -p $$(@D)
	$(PERL) $$< $(3) $$* $(2) > $$@.tmp
	mv $$@.tmp $$@

$(GEN_DIR)/$(1)/bef_guard.c26: make_guard.pl guard_kernel.s26 ../splash.c26 status_font.c26 cart_type_font.c26 $(VCSC_AS) Makefile
	mkdir -p $$(@D)
	$(PERL) $$< $(3) $(2) $(VCSC_AS) > $$@.tmp
	mv $$@.tmp $$@

$(BUILD_DIR)/$(1)_diagnostic.bin: $(SOURCES) $(VCSC_BUILD_DEPS) \
	$(wildcard $(VCS_DIR)/$(2)/*.c26 $(VCS_DIR)/$(2)/*.s26) \
	$(if $(filter %SC,$(2)),$(VCS_DIR)/4KSC/ram.c26) \
	$(GEN_DIR)/$(1)/bef_rows.c26 $(GEN_DIR)/$(1)/bef_guard.c26 \
	$(call matrix_rows,$(1),$(3))
	$(VCSC) -I $(GEN_DIR)/$(1) -I $(VCS_DIR) -DMAPPER_BANKS=$(3) \
		$(if $(filter %SC,$(2)),-DSUPERCHIP_TEST) -Xcompiler '-DVCSC_BEF_ROM_SIZE=$$$$size:$(4)' \
		$(VCSC_FLAGS) -Map $$(@:.bin=.map) bef_diagnostic.c26 $(call matrix_rows,$(1),$(3)) -o $$@
endef

$(eval $(call diagnostic,bf,BF,64,0x0d00))
$(eval $(call diagnostic,bfsc,BFSC,64,0x0c00))
$(eval $(call diagnostic,df,DF,32,0x0d00))
$(eval $(call diagnostic,dfsc,DFSC,32,0x0c00))
$(eval $(call diagnostic,ef,EF,16,0x0d00))
$(eval $(call diagnostic,efsc,EFSC,16,0x0c00))

clean:
	rm -f $(TARGETS) $(foreach ext,map hex sym lst cfg,$(TARGETS:.bin=.$(ext)))
	rm -f $(foreach variant,$(VARIANTS),$(GEN_DIR)/$(variant)/bef_*.c26 $(GEN_DIR)/$(variant)/bef_*.c26.tmp)

play: $(TARGETS)
	set -e; for bin in $(abspath $(TARGETS)); do \
		stem=$${bin##*/}; mapper=$$(echo "$${stem%_diagnostic.bin}" | tr a-z A-Z); \
		echo WARNING: ignoring user specific settings; \
		$(STELLA) -dev.settings 1 -dev.stats 1 -dev.tv.jitter 0 -basedir "$(CURDIR)" -speed $(STELLA_SPEED) -userdir "$(CURDIR)" -bs "$$mapper" "$$bin"; \
	done

.PHONY: all clean play
