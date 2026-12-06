.NOTPARALLEL:

TEST_JOBS ?= 8
TEST_TIMINGS ?= test-times.tsv
TEST_SLOWEST ?= 20
STELLA ?= $(if $(VCSC_STELLA),$(VCSC_STELLA),stella)
XVFB ?= $(if $(VCSC_XVFB),$(VCSC_XVFB),Xvfb)

# Chess conversion iteration gate, not full native certification. Keep every
# C26 simulator case; select generic component checks by family plus explicit
# chess CPU/metadata oracles. This opt-in conversion gate is separate from `test`.
ITERATION_COMPONENTS := $(sort $(wildcard assembler_*.pl linker_*.pl scratch_*.pl example_assembly_*.pl) \
 software_stack_inventory.pl runtime_workspace_split.pl runner_simulator_selection_smoke.pl \
 c26_indentation.pl \
 vcs_chess_asm_migration.pl vcs_chess_ram_symbols.pl \
 vcs_chess_startup_guard.pl vcs_chess_cached_hover.pl \
 vcs_chess_opening.pl vcs_chess_random.pl vcs_chess_timed_search.pl)

iteration:
	./test.pl --jobs $(TEST_JOBS) --timings "$(TEST_TIMINGS)" --compile-only
	./test.pl --jobs $(TEST_JOBS) --timings "$(TEST_TIMINGS)" --timings-append --simulator-only
	./test.pl --jobs $(TEST_JOBS) --timings "$(TEST_TIMINGS)" --timings-append --e2e-only $(ITERATION_COMPONENTS)

unit:
	./test.pl --jobs $(TEST_JOBS) --timings "$(TEST_TIMINGS)" --compile-only --exclude-chess

component: unit

e2e: stella-deps
	VCSC_STELLA="$(STELLA)" VCSC_XVFB="$(XVFB)" ./test.pl --jobs $(TEST_JOBS) --timings "$(TEST_TIMINGS)" --e2e-only --exclude-chess

test: stella-deps
	rm -f "$(TEST_TIMINGS)"
	VCSC_STELLA="$(STELLA)" VCSC_XVFB="$(XVFB)" ./test.pl --jobs $(TEST_JOBS) --timings "$(TEST_TIMINGS)" --compile-only --exclude-chess
	VCSC_STELLA="$(STELLA)" VCSC_XVFB="$(XVFB)" ./test.pl --jobs $(TEST_JOBS) --timings "$(TEST_TIMINGS)" --timings-append --e2e-only --exclude-chess

chess_test: stella-deps
	VCSC_STELLA="$(STELLA)" VCSC_XVFB="$(XVFB)" ./test.pl --jobs $(TEST_JOBS) --timings "$(TEST_TIMINGS)" --chess-only

stella-deps: rawstream2png
	@command -v "$(STELLA)" >/dev/null 2>&1 || { echo "required Stella executable not found: $(STELLA)" >&2; exit 1; }
	@command -v "$(XVFB)" >/dev/null 2>&1 || { echo "required Xvfb executable not found: $(XVFB)" >&2; exit 1; }

rawstream2png:
	$(MAKE) -C rawstream2png

slow-tests:
	@test -s "$(TEST_TIMINGS)" || { echo "missing timing report: $(TEST_TIMINGS)" >&2; exit 1; }
	@printf 'seconds\tstatus\tphase\ttest\n'
	@tail -n +2 "$(TEST_TIMINGS)" | sort -nr | head -n $(TEST_SLOWEST)

.PHONY: all unit component e2e test chess_test iteration stella-deps slow-tests rawstream2png
