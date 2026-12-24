# This file is covered under CC0-1.0. See examples/LICENSE.txt.
ROOT ?= ../../..
VCSC ?= $(ROOT)/driver/vcsc
VCS_DIR ?= $(ROOT)/libraries/vcs
PERL ?= perl

all: vcs_chess.3e.bin

splash.c26: splash.png make_splash.pl
	$(PERL) make_splash.pl splash.png $@

navigation_tables.c26: make_navigation.pl $(wildcard navigation/*.dot)
	$(PERL) make_navigation.pl $@

opening.c26: make_opening.pl chess.c26
	$(PERL) make_opening.pl chess.c26 $@

opening_config.c26: opening.c26
	$(PERL) make_opening.pl chess.c26 opening.c26

vcs_chess.3e.bin: chess.c26 ram_layout.c26 ui.c26 rules.c26 renderer.c26 computer.c26 search.c26 time.c26 generate.c26 evaluate.c26 levels.c26 mobility.c26 kings.c26 navigation.c26 navigation_tables.c26 opening.c26 opening_config.c26 make_kernel.pl make_wait.pl build.pl splash.c26 $(VCS_DIR)/3E/mapper.c26 $(VCS_DIR)/frame_ntsc.c26 $(VCS_DIR)/color_ntsc.c26 $(VCS_DIR)/fonts/big_ascii.c26
	VCSC="$(VCSC)" VCS_DIR="$(VCS_DIR)" $(PERL) build.pl .

play: all
	echo WARNING: ignoring user specific settings
	stella -dev.settings 1 -dev.stats 1 -dev.tv.jitter 0 -basedir "$(CURDIR)" -userdir "$(CURDIR)" -bs 3E "$(CURDIR)/vcs_chess.3e.bin"

clean:
	rm -f vcs_chess.3e.bin vcs_chess.3e.sym vcs_chess.3e.lst vcs_chess.3e.cfg chess.bin chess.map chess-source.c26 chess-source.sym chess-source.lst chess-source.cfg chess.sym chess.lst chess.cfg chess.hex

.PHONY: all play clean
