# This file is covered under CC0-1.0. See examples/LICENSE.txt.
ROOT ?= ../../..
VCSC ?= $(ROOT)/driver/vcsc
VCS_DIR ?= $(ROOT)/libraries/vcs
PERL ?= perl

all: chess.bin

splash.c26: splash.png make_splash.pl
	$(PERL) make_splash.pl splash.png $@

navigation_tables.c26: make_navigation.pl $(wildcard navigation/*.dot)
	$(PERL) make_navigation.pl $@

chess.bin: chess.c26 ui.c26 rules.c26 renderer.c26 computer.c26 search.c26 evaluate.c26 levels.c26 navigation.c26 navigation_tables.c26 make_kernel.pl make_wait.pl build.pl splash.c26 $(VCS_DIR)/3E/mapper.c26 $(VCS_DIR)/frame_ntsc.c26 $(VCS_DIR)/color_ntsc.c26 $(VCS_DIR)/fonts/big_ascii.c26
	VCSC="$(VCSC)" VCS_DIR="$(VCS_DIR)" $(PERL) build.pl .

play: all
	echo WARNING: ignoring user specific settings
	stella -dev.tv.jitter 0 -basedir "$(CURDIR)" -userdir "$(CURDIR)" -bs 3E "$(CURDIR)/chess.bin"

clean:
	rm -f chess.bin chess.map chess-source.c26 chess-source.sym chess-source.lst chess-source.cfg chess.sym chess.lst chess.cfg chess.hex

.PHONY: all play clean
