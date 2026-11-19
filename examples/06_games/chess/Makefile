# This file is covered under CC0-1.0. See examples/LICENSE.txt.
ROOT ?= ../../..
VCSC ?= $(ROOT)/driver/vcsc
VCS_DIR ?= $(ROOT)/libraries/vcs
PERL ?= perl

all: chess.bin

kernel.c26: make_kernel.pl
	$(PERL) make_kernel.pl $@

splash.c26: splash.png make_splash.pl
	$(PERL) make_splash.pl splash.png $@

chess.bin: chess.c26 kernel.c26 splash.c26 $(VCS_DIR)/3E/mapper.c26 $(VCS_DIR)/frame_ntsc.c26 $(VCS_DIR)/color_ntsc.c26
	$(VCSC) -I $(VCS_DIR) -Map chess.map chess.c26 -o $@
	@test `wc -c < $@` -eq 8192

play: all
	echo WARNING: ignoring user specific settings
	stella -dev.tv.jitter 0 -basedir "$(CURDIR)" -userdir "$(CURDIR)" -bs 3E "$(CURDIR)/chess.bin"

clean:
	rm -f chess.bin chess.map chess.sym chess.lst chess.cfg chess.hex

.PHONY: all play clean
