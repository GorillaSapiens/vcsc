# This file is covered under CC0-1.0. See examples/LICENSE.txt.

ROOT ?= ../../../..
VCSC ?= $(ROOT)/driver/vcsc
VCS_DIR ?= $(ROOT)/libraries/vcs
STELLA ?= stella
PERL ?= perl
FONT_SUBSET_DIR ?= .
FONT_SUBSET_TOOL := $(VCS_DIR)/fonts/make_font_subset.pl
FONT_SUBSET_FLAGS := --license examples/LICENSE.txt
TARGETS := 2k_diagnostic.bin 4k_diagnostic.bin
PLAY_TARGETS ?= $(TARGETS)
DISPLAY_DEPS := unbanked_diagnostic.c26 status_font.c26 cart_type_font.c26 ../splash.c26 \
	$(VCS_DIR)/frame_ntsc.c26 $(VCS_DIR)/six_glyph_big_wide_component.c26 \
	$(VCS_DIR)/six_glyph_component.c26

all: $(TARGETS)

2k_diagnostic.bin: $(VCS_DIR)/2K/mapper.c26
4k_diagnostic.bin: $(VCS_DIR)/4K/mapper.c26
$(TARGETS): %.bin: %.c26 $(DISPLAY_DEPS)
	$(VCSC) -I $(VCS_DIR) -Map $(@:.bin=.map) $< -o $@

fonts:
	$(PERL) $(FONT_SUBSET_TOOL) $(FONT_SUBSET_FLAGS) $(VCS_DIR)/fonts/big_ascii.c26 $(FONT_SUBSET_DIR)/status_font.c26 status_glyphs ' pasFAIL'
	$(PERL) $(FONT_SUBSET_TOOL) $(FONT_SUBSET_FLAGS) $(VCS_DIR)/fonts/default_ascii.c26 $(FONT_SUBSET_DIR)/cart_type_font.c26 cart_type_glyphs ' 24K'

play: $(PLAY_TARGETS)
	set -e; for bin in $(PLAY_TARGETS); do \
		size=$${bin%k_diagnostic.bin}; \
		echo WARNING: ignoring user specific settings; \
		$(STELLA) -dev.settings 1 -dev.stats 1 -dev.tv.jitter 0 -basedir "$(CURDIR)" -userdir "$(CURDIR)" -bs "$${size}K" "$(CURDIR)/$$bin"; \
	done

play-2k play-4k: play-%:
	$(MAKE) play PLAY_TARGETS=$*_diagnostic.bin

clean:
	rm -f $(foreach target,$(basename $(TARGETS)),$(addprefix $(target).,bin cfg hex lst map sym))

.PHONY: all clean fonts play play-2k play-4k
