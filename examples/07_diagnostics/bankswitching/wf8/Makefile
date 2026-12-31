# This file is covered under CC0-1.0. See examples/LICENSE.txt.
ROOT ?= ../../../..
VCSC ?= $(ROOT)/driver/vcsc
VCS_DIR ?= $(ROOT)/libraries/vcs
STELLA ?= stella
TARGET := wf8_diagnostic.bin

all: $(TARGET)

$(TARGET): wf8_diagnostic.c26 ../splash.c26 ../unbanked/status_font.c26 $(VCS_DIR)/fonts/default_ascii.c26 \
	$(VCSC) $(ROOT)/compiler/vcsc-cc1 $(ROOT)/assembler/vcsc-as $(ROOT)/linker/vcsc-ld \
	$(ROOT)/libraries/runtime/libvcsc.l26 $(wildcard $(VCS_DIR)/*.c26 $(VCS_DIR)/WF8/*.c26 $(VCS_DIR)/WF8/*.s26)
	$(VCSC) -I $(VCS_DIR) -Map $(@:.bin=.map) $< -o $@

play: $(TARGET)
	echo WARNING: ignoring user specific settings
	$(STELLA) -dev.settings 1 -dev.stats 1 -dev.tv.jitter 0 -basedir "$(CURDIR)" -userdir "$(CURDIR)" -bs WF8 "$(abspath $(TARGET))"

clean:
	rm -f $(TARGET) $(foreach ext,map hex sym lst cfg,$(TARGET:.bin=.$(ext)))

.PHONY: all play clean
