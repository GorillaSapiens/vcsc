# This file is covered under CC0-1.0. See examples/LICENSE.txt.
ROOT ?= ../../../..
VCSC ?= $(ROOT)/driver/vcsc
VCS_DIR ?= $(ROOT)/libraries/vcs
PERL ?= perl
STELLA ?= stella
STELLA_SPEED ?= 1000
BUILD_DIR ?= .
GEN_DIR := $(BUILD_DIR)/.bef-build
VCSC_BUILD_DEPS := $(VCSC) $(ROOT)/compiler/vcsc-cc1 $(ROOT)/assembler/vcsc-as \
	$(ROOT)/linker/vcsc-ld $(ROOT)/libraries/runtime/libvcsc.l26 \
	$(wildcard $(VCS_DIR)/*.c26 $(VCS_DIR)/$(MAPPER)/*.c26 $(VCS_DIR)/$(MAPPER)/*.s26)
SOURCE := $(shell echo $(MAPPER) | tr A-Z a-z)_diagnostic.c26
TARGET := $(BUILD_DIR)/$(SOURCE:.c26=.bin)
ROWS_16 := $(GEN_DIR)/bef_rows_0.c26
ROWS_32 := $(ROWS_16) $(GEN_DIR)/bef_rows_16.c26
ROWS_64 := $(ROWS_32) $(GEN_DIR)/bef_rows_32.c26 $(GEN_DIR)/bef_rows_48.c26
ROWS := $(ROWS_$(BANKS))
ROM_SIZE := $(if $(filter %SC,$(MAPPER)),0x0d00,0x0e00)

all: $(TARGET)

$(GEN_DIR)/bef_rows.c26: ../make_bef_matrix.pl Makefile ../bef.mk
	mkdir -p $(@D)
	$(PERL) $< $(BANKS) main > $@.tmp
	mv $@.tmp $@

$(GEN_DIR)/bef_rows_%.c26: ../make_bef_matrix.pl Makefile ../bef.mk
	mkdir -p $(@D)
	$(PERL) $< $(BANKS) $* $(MAPPER) > $@.tmp
	mv $@.tmp $@

$(GEN_DIR)/bef_guard.c26: ../make_bef_guard.pl Makefile ../bef.mk
	mkdir -p $(@D)
	$(PERL) $< $(BANKS) $(MAPPER) > $@.tmp
	mv $@.tmp $@

$(TARGET): $(SOURCE) $(GEN_DIR)/bef_rows.c26 $(GEN_DIR)/bef_guard.c26 $(ROWS) ../bef_matrix.c26 ../bef_display.c26 ../splash.c26 \
	../bef_status_font.c26 ../bef_cart_font.c26 ../poison_font.c26 ../bef.mk $(VCSC_BUILD_DEPS)
	$(VCSC) -I $(GEN_DIR) -I $(VCS_DIR) -Xcompiler '-DVCSC_BEF_ROM_SIZE=$$size:$(ROM_SIZE)' $(VCSC_FLAGS) -Map $(@:.bin=.map) $(SOURCE) $(ROWS) -o $@

clean:
	rm -f $(TARGET) $(addprefix $(BUILD_DIR)/,$(SOURCE:.c26=.map) $(SOURCE:.c26=.hex) $(SOURCE:.c26=.sym) $(SOURCE:.c26=.lst) $(SOURCE:.c26=.cfg))
	rm -f $(GEN_DIR)/bef_rows.c26 $(GEN_DIR)/bef_guard.c26 $(ROWS) $(GEN_DIR)/bef_*.c26.tmp

play: $(TARGET)
	echo WARNING: ignoring user specific settings
	$(STELLA) -dev.tv.jitter 0 -basedir "$(CURDIR)" -speed $(STELLA_SPEED) -userdir "$(CURDIR)" -bs $(MAPPER) "$(abspath $(TARGET))"

.PHONY: all clean play
