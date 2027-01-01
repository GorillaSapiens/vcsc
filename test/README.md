```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

# Test harness notes

`test/test.pl` is the single test runner for this tree.

`mapper_hygiene.pl` discovers mapper families from `libraries/vcs/*/mapper*.c26`.
It checks signature declarations and Markdown catalogs, requires a documented
public diagnostic for each family, and builds those diagnostics in an isolated
directory. It verifies the linked signature and checks the actual mapper name
reported by `vcsc-disas --ignore-signature` (not just whether disassembly exits
successfully).

The full e2e suite runs this audit. Known detection gaps are reported and pinned
to their exact observed result in `fixtures/mapper_detection_gaps.tsv`; new
failures and stale entries fail the test. To require every mapper to detect
correctly, run `perl test/mapper_hygiene.pl --strict`. Run only the parser and
catalog mutation checks with `perl test/mapper_hygiene.pl --self-test`.

The complete public mapper-signature catalog is `2K\0\0`, `4K\0\0`, `4KSC`,
`F8\0\0`, `F8SC`, `F6\0\0`, `F6SC`, `F4\0\0`, `F4SC`, `BF\0\0`, `BFSC`, `DF\0\0`, `DFSC`, `EF\0\0`, `EFSC`, `EFF\0`, `FA\0\0`, `FA2\0`,
`CV\0\0`, `OMNI`, `JANE`, `0840`, `UA\0\0`, `UASW`, `0FA0`, `E0\0\0`, `E7\0\0`,
`FE\0\0`, `WD\0\0`, `DPC\0`, `3F\0\0`, `3E\0\0`, `3E+\0`, `3EX\0`, `F0\0\0`,
`FC\0\0`, `SB\0\0`, `WF8\0`, and `X07\0`; short names are ASCII-NUL padded unless the mapper
uses a four-character detection tag.

`vcs_wf8.pl` checks the write-data selector, reset from either bank, nested
bank calls, signature-blind inference, and the public diagnostic in Stella.

`vcs_e7.pl` checks all lower ROM banks, both split RAM windows, nested caller
restoration, signed and signature-blind round trips, and Stella PASS/FAIL.

`vcs_x07.pl` builds `examples/07_diagnostics/bankswitching/x07/x07_diagnostic.bin`
through the public Makefile in an isolated directory. It runs all 256 ordered
C calls from every physical startup bank, checks the two named TIA mirror
probes, and tests both below-window selector decoders. The Stella certification
also checks autodetected and forced-start PASS frames and an isolated matrix
failure that retains the `X07` label.

`vcs_sb.pl` builds both public SB diagnostics, checks every ordered C call
and all physical startup banks in the simulator, and isolates mirrored read
and write selectors in an untagged fixture at each size. Diagnostic and
untagged ROMs must identify as SB and reassemble byte for byte with or without
signature inference. Stella certification checks both autodetected PASS
rasters and a failure that retains the `SB` label.

The EFF cases in `vcs_bankswitching_diagnostic.pl --stella` run the public
EEPROM diagnostic with private NVRAM. They check the blue WAIT raster and
all four spinner glyphs, including captures during writes and reads. They
also check all 2,048 persisted LFSR bytes independently of the ROM's readback,
and require a last-byte mismatch in an isolated fixture to display FAIL
with the `EFF` label.

`vcsc_disassembler_large_4k.pl` builds the eight public BF/BFSC, DF/DFSC,
EF/EFSC, EFF and X07 diagnostic ROMs. It checks the mapper, reset bank, and
byte-exact reassembly both normally and with `--ignore-signature`. It also
checks both X07 selectors behind a deliberately wrong mapper tag, the untagged
`--mapper x07` override, and both possible outcomes of an EFF SDA read.

`vcs_unbanked_signatures.pl` builds the public 2K/4K profiles and checks their
actual tail bytes, reserved ROM bounds, RESET vector and IRQ/BRK vector. The
unbanked-image check in `linker_banked_image_model.pl` also retains its historical
whole-image oracle outside the deliberately added four-byte signature.

Selected-frame visual regressions now use upstream Stella `-rawstream` and the
standalone C++ converter in [rawstream2png/](rawstream2png/README.md). That document
describes dependencies, exact decimal frame selection, the shared capture helper,
failure reproduction and the complete migrated-caller inventory. PNGs retain
native dimensions; existing doubled-X assertions use an explicit lossless test
view. No patched screenshot implementation is required. Failed generic tests
retain their diagnostic temporary directories; successful runs remove them.

It runs three kinds of files:

- `.c26` source tests ... compiler-only checks by default, or full end-to-end `vcsc-cc1 -> vcsc-as -> vcsc-ld -> vcsc-sim` when the header requests link/sim behavior
- metadata-bearing `.pl` tests ... self-contained Perl drivers discovered and run directly by `test.pl`
- `.test` files ... generic non-Perl command wrappers and runner-harness fixtures driven entirely by header comments

## Extracted-byte comparisons and loop backedges

`u8_table_extracted_byte_codegen_test.c26` pins a direct table comparison against
the extracted high byte of ordinary storage and a DEC/BNE loop backedge.
`u8_table_extracted_byte_hardware_codegen_test.c26` retains both hardware reads.
`e2e_table_extracted_byte_copy_verify.c26` checks the bounded-copy state machine
for every rank/high-byte pair, including yields, completion, counter/scratch
preservation and byte wrap, plus extraction positions and fallback side effects.
`e2e_do_incdec_backedge_verify.c26` exhausts all initial byte counters for
prefix/postfix increment/decrement, and checks break/continue behavior.

## Indexed byte-table comparisons

`u8_indexed_table_compare_codegen_test.c26` requires a direct indexed const-table
load followed by a memory-byte comparison, without pointer or expression scratch.
`e2e_u8_indexed_table_compare_verify.c26` checks every rank/sample byte pair
across all six comparison operators, plus wide-index and postfix-index fallbacks.
Direct arrays use the existing index-register lowering, preserving live X-loop
counters; pointer/ref-backed arrays and hardware RHS operands keep generic paths.

## Fixed-bank C26 calls

`vcs_fixed_window_relocations.pl` exercises ordinary C26 calls to neutral and
caller-mapping-restoring fixed-bank helpers across 3F, 3E and 3EX. It checks
that descriptor payloads are removed, while a mapping-changing helper retains
its bridge, and executes the resulting calls/returns in the simulator. Reverse
visibility, copied symbolic references and branch-range failures remain gated.
No compiler bypass of the linker's mapping-preservation proof is needed.

## Memory-masked OR guards

`u8_masked_or_guard_codegen_test.c26` pins direct true branching on a byte
comparison masked by an ordinary memory byte at the left of `||`.
`e2e_u8_masked_or_guard_verify.c26` checks all 65,536 dirty/selected pairs,
all EP values with drained state, short-circuit RHS calls and postfix mask
side effects. Existing scalar and constant-mask OR lowering remains unchanged.

## Shared conditional returns

`shared_rts_codegen_test.c26` pins an early byte-comparison return sharing the
final RTS. `e2e_shared_rts_verify.c26` checks all 65,536 threshold/sample pairs,
including untouched rejection state and accepted continuation effects.
`peephole_unit.pl` covers branch reach boundaries, bank descriptor widths,
opaque assembly/DRA barriers, unknown directives, referenced return labels
and reset tails. The rewrite never changes call or bank-bridge behavior.

## Adjacent shift/XOR masked stores

`u8_shift_xor_masked_store_codegen_test.c26` pins reuse of the final accumulator
byte after a conditional shift/XOR store, including a write-only hardware
destination. `u8_shift_xor_masked_store_barrier_codegen_test.c26` requires a
reload across an intervening register assignment;
`u8_shift_xor_masked_store_hardware_codegen_test.c26` retains hardware-source
rereads. `e2e_u8_shift_xor_masked_store_verify.c26` exhausts all 256 inputs,
checking the updated state, masked output, a commuted mask with destination
aliasing, and side-effecting postfix reads. Existing
`u8_shift_xor_carry_codegen_test.c26` and
`u8_shift_xor_zero_replacement_codegen_test.c26` retain their independent gates.

## Host C string-search const correctness

After `make tools`, run from `test/`:

```sh
perl test.pl --jobs 8 --e2e-only host_string_const.pl
```

This syntax-checks every host C translation unit, including generated lexer and
parser code, with C23-style const-preserving `strchr`, `strrchr`, `strstr`,
`strpbrk`, and `memchr` signatures. A test-only header makes this effective on older
compilers and C libraries too. It is inserted into temporary source copies after
each source's feature macros, before its first include; it does not force GNU
features or preempt the source's POSIX selection. It checks complete expressions, including
assignment to previously declared pointers, rather than matching declarations
with regular expressions. Ten negative controls reject const discards at both
initialization and assignment; five positive controls retain writable results
for mutable buffers. Set `CC=x86_64-w64-mingw32-gcc` to check Windows branches.

## Editable examples versus golden fixtures

`vcs_driving.pl` and `vcs_keypad.pl` check controller behaviour and overscan entry
during HBLANK after 192 complete visible lines. `vcs_driving_stella.pl` now checks
native frames 200–201 for eleven public examples: driving, keypad, all five
standalone score displays, representative E0/F8 mapper diagnostics, and both
PAL/SECAM asymmetric displays. It checks contiguous fields, complete first/last
visible rows and uniform blank margins, without pinning RGB, glyphs or positions.
PAL blanking uses the recorded palette's dark-grey entry rather than RGB000000.

### Deterministic heart-score composition sequences

`test/fixtures/heart_score/composition_sequence.c26` displays the six reviewed
heart/gameplay states in order: neutral, health up, health down, markers down,
markers up, and P0 at X159. Each lasts 16 emulated frames; the 96-frame sequence
repeats. There are no joystick reads. Build either visible order from the root:

```sh
work=$(mktemp -d "${TMPDIR:-/tmp}/vcsc-heart-sequence.XXXXXX")
driver/vcsc -I libraries/vcs -DHEART_COMPOSITION_BELOW=0 \
    test/fixtures/heart_score/composition_sequence.c26 -o "$work/heart-above-sequence.bin"
driver/vcsc -I libraries/vcs -DHEART_COMPOSITION_BELOW=1 \
    test/fixtures/heart_score/composition_sequence.c26 -o "$work/heart-below-sequence.bin"
```

`vcs_heart_score_stella.pl` captures exact recorded frames
200,216,232,248,264,280 and 296,312,328,344,360,376, comparing both cycles against
the twelve composition digests. It also checks standalone hearts, marker
prefixes, and low-count rasters. The private scene freezes the reviewed artwork
rather than making editable public examples serve as golden images. Consecutive
RawStream records verify 262-line frames in the private compositions and all
three public ROMs, including a complete automatic heart sweep.

`vcs_heart_score_controls.pl` independently executes the real public interactive
ROMs with frame-indexed CPU bus inputs: individual P0/P1/Ball motion, all limits,
SELECT debounce, one-shot right-stick actions, health/marker saturation, direction
roll suppression and RESET. It learns the editable initial pose, then checks
relative effects; it does not compare public art or RGB. The same driver verifies
600 frames of each preset ROM against an independent state/phase model, rejects
any joystick/console reads by that fixture, and checks its fixed 262-line
period and safe visible boundary. Both public and private ROMs
must restore players at the independent cycle `17+5*(1+(X+2)/15)` and keep the
19912-cycle period. Only RESET
may interrupt a frame. A negative control reinstates the historical ten-cycle
delay and must fail the phase guard.

`vcs_heart_handoff_positions.pl` independently checks native pixels at 24 X
coordinates (all 15 fine-motion residues and both endpoints) for both players,
score-above, score-below and the retained no-score 192-line renderer. Solid-color
sprite masks must occupy exactly eight columns, wrapping modulo160, at the
retained hardware origin X-1; their height must remain16 rows. It uses arithmetic
and the pinned palette, not recorded goldens, to derive the expected masks.
`source_tree_hygiene.pl` also audits examples, fixtures and libraries for work
between a caller's WSYNC and `vcs_ntsc_component_handoff()`.

The heart score-above caller and its private sequence fixture previously restored
COLUPF/CTRLPF after the separating WSYNC. Those ten cycles shifted P1 right and,
at large X, added a visible line. Restoring registers before WSYNC fixes both.
The earlier attribution to a worst-case controller/overscan path was incorrect.

This replaces the heart composition test's unreliable startup-held input—not
Stella itself. Its 500 ms host-time clearing behaviour is unchanged, but these
composition pixel checks no longer depend on it. No alternate digests, retries,
or weakened raster assertions are used.

Eight-worker focused verification passed **8/8**, including heart raster/control
coverage and all RawStream parser/capture/identity contracts. At that time all54
original raster digests were unchanged, including the misplaced-P1 goldens.
The pre-handoff-fix full eight-worker suite passed
**1332/1332**, with zero failures and unchanged deadlines/assertions. This
superseded the earlier partial results but did not detect this positioning bug.
The handoff correction then passed a fresh full eight-worker suite:
**1333/1333**, zero failures, including native positions, phase/period assertions,
the historical-delay negative control and all eight example-build shards.

### Native score/gameplay handoff position matrix

The six `vcs_score_handoff_positions_*.test` shards use the private
`fixtures/score_handoff_positions.c26` fixture and shared Perl runner. They check
native Stella pixels, not golden hashes or the renderer's own position tables:

| Gameplay renderer | Score layouts, each above and below |
| --- | --- |
| player-color, official and unofficial | centered, left, right, wide, two-plus-two, three-plus-three |
| all-five, official and unofficial | the same six layouts |
| all-five per-row player colors | centered, left, right, wide, two-plus-two |
| all-five color sections | maintained centered-score profile |

That is60 positive composed ROMs, six no-score baselines, and30 deliberately late
caller ROMs. Each runs24 selected positions for both P0 and P1: all fine-motion
residues, X108/119/132/133/140/151/152 and X159, including X0 wrapping. Every sprite
must be a solid8-by16 native-pixel rectangle at `(X-1) mod160`; the expected masks
and pinned palette colors are derived independently. Score ink has a third color;
missiles are kept below the visible field, since height zero still draws a row.
No joystick injection, retries, accepted alternate masks or reference images are
used. Every score/layout negative control inserts10 cycles before gameplay and
must be rejected by the spatial oracle at P1 X108. Unique paths and the shared
60-second/512MiB RawStream capture bounds and cleanup remain unchanged.

The additional per-row-color/three-plus-three probe cannot fit stock128-byte RAM
and is not claimed as certified; sections coverage is its maintained centered
profile, not a claim that every other score fits its branch-page/ROM constraints.

The expanded oracle exposed X0 clamping in the181-line per-row-color and sections
player setup. Their earliest RESP occurred in horizontal blank and drew X0 at
physical X2 instead of the retained wrapped X159. Those two helpers now establish
X0 from the rightmost coarse bucket with fine motion `$a0`, preserving the setup
line and all X1..159 cases. This adds10 ROM bytes, no RAM; exact per-row-color
fixture/example ROM accounting was updated without changing the4K/128-byte limits.
Expanded eight-worker focused verification passed **8/8**, including all six native
matrix shards and source/history checks. The first full run passed1323/1339:
14 sections edge-oracle failures exposed nine additional copied X0 helpers in the
public preview and private fixtures; two workloads timed out. Those copies now
use the same certified fix, without changing the sections pixel oracle. Source
hygiene rejects the old path in any copy. Eight-worker follow-up passed16/17:
all14 pixel failures and the repeated-sections build passed; only
`vcs_layers_all_five.pl` hit its unchanged240-second aggregate workload limit.
Its retained directory had228 completed PNGs and no incomplete RawStream capture;
it reached later score-above cases rather than hanging at capture startup.
The post-copy-fix full suite passed1338/1339: all pixel tests, all six matrix
shards and both earlier timed-out workloads passed. Its sole failure was the
example assembly allowlist, which still pinned1992 statements before the seven
new X0 helper statements. The reviewed count1999 and exact digest are now pinned;
the focused allowlist check passes. No further full run was started. This is a
1338/1339 full result plus a passing allowlist follow-up, not a clean1339/1339 run.

### Example scanline-edge audit

`vcs_standard_renderer_banked_controls.pl` runs the interactive public banked
standard-renderer diagnostic as4K/F8/F6/F4/F8SC with frame-indexed bus inputs. Its
independent model checks all five coordinates and limits, SELECT debounce, six
BCD digit weights, carry/borrow/wrap, score hue, press/hold/roll behavior, opposing
directions, unused fire and RESET. It checks bank restoration and blanked selector
access, real RIOT stack mirrors and fixed20140-cycle ordinary periods (excluding
only the scripted RESET transition). Whole-script visible traces match4K; an
X119-clamp mutant must fail at expected120. Actual public released-input native
FRAM200/201 F8/F8SC rasters also match4K using the bounded RawStream adapter.
Existing static mapper/bridge/raster assertions remain unchanged and explicitly
build with `BANKED_STATIC_TEST`; they do not stand in for public control coverage.
Focused eight-worker verification passed6/6, including the public controller,
legacy mapper and native raster tests, source hygiene, assembly allowlist and
history format. Fresh full eight-worker verification passed **1348/1348**, zero
failures (`/tmp/opencode/banked-interactive-full-suite.log`).

`vcs_layers_score_above_full_x_mode0..7.test` independently checks cooperating
score-above at every X0..159 for all five objects in each copy/stretch mode.
Each shard selects exactly FRAM200..359 (160 consecutive frames), compares full
gameplay and score/setup RGB against the arithmetic model, and checks420 CPU
frames against independent X/prepared-control/RESP/deadline formulas. Distinct
horizontal offsets and nonoverlapping vertical intervals keep all five objects
observable. Static zero,119,120,159 and mixed vectors cover common/worst-case
positioning paths. Mode0 also restores the historical positioning body and
requires its rejection by the independent phase/deadline oracle. The fixed setup
still uses eight blanked lines and172 gameplay lines; only five packed RAM bytes
are added. Existing60-second capture bounds and300-second shard budgets remain.
The public controller model now requires X159 saturation in score-above too.
Expanded eight-worker focused verification passed16/16, including all eight new
shards and the existing layers, presentation, interactive, intro, event, hygiene,
assembly-allowlist and history checks. Fresh full eight-worker verification passed
**1347/1347**, zero failures (`/tmp/opencode/layers-full-x-full-suite.log`). No
capture deadlines, workload budgets or RAM limits were raised.

`vcs_layers_interactive.pl` covers all three cooperating-layer interactive entry
points. An independent CPU/input model checks SELECT and direction debouncing, every
object's independent X/Y movement through both section seams, saturation at each
layout's limits, position-driven animation pointers, four-digit score selection,
selection wraparound, decimal-weight edits, BCD carry/borrow, ignored fire, and RESET.
The timed pass retains the 262-line CPU contract and safe-boundary guard;
a separate RESET pass permits the intentional interrupted frame. Native public
ROM captures at frames 200–201 check idle stability and the three visible
compositions without pinning art/RGB. Installed Makefile builds must reproduce
the source ROMs and clean both variants. These tests do not use Stella's
host-time startup-held inputs. The existing automatic-preview oracle is retained.

Interactive-layer final eight-worker verification: **1327/1331 passed**, including
the new interactive checks, automatic previews, integration audits and all eight
example-build shards. Remaining failures were the global-static colour-section
compile matrix, repeated-section build and layers-all-five workload timeouts,
plus the known upstream heart-score held-input mismatch. Existing deadlines and
pixel assertions were retained; this result is not a clean full-suite pass.

The eight editable-example build shards now also run
`vcs_frame_timing.cpp --report-visible-boundaries --require-safe-visible-boundaries`
on every supported mapper profile (109 of the 122 ordinary entry points in the
current inventory). The guard rejects VBLANK asserted after cycle 22 when colour
output remains enabled. An already-black trailing gap is safe; this distinction
keeps the field diagnostic's intentional black tail and internal score blanking
valid. This minimal timing core is not a full TIA raster simulator: real native
PNG checks independently cover the affected caller families. The three generated
maximum-size diagnostics have the same guard in their dedicated long-run timing
tests. Existing raw-period, CPU-state and pixel-reference checks are retained.

For an inventory that maps public sources to their built ROMs and mapper profiles:

```sh
work=$(mktemp -d "${TMPDIR:-/tmp}/vcsc-example-audit.XXXXXX")
perl test/vcs_examples_build.pl "$PWD" "$work/roms" \
    --manifest "$work/example-audit.tsv" --shard 1/8
```

`--report-visible-boundaries` is an inspection mode: it prints start/end phases,
colour-write timing and raw periods **instead of** ordinary period/audio
assertions. `--require-safe-visible-boundaries` alone adds the edge guard to the
ordinary assertions; it does not disable them.

The 2026-11-13 audit rebuilt/round-tripped all 119 ordinary entry points and examined
native captures from 118 supported examples at frames 198–200. The remaining OMNI
example was source-reviewed and its identical late-tail call corrected, but is
not emulator-certified: installed Stella reports `F4* (32K)` even with `-bs OMNI`,
and the supplied upstream CartCreator has no OMNI implementation. Apparent images
from that fallback are not a valid OMNI pass. Stella ownership remains external.

The fix is public-caller-specific: plain final scanline waits replace the late
calibrated tail in keypad, standalone scores and mapper diagnostics; PAL/SECAM
banked asymmetric draws omit a handoff intended for a cycle-zero return, because
they actually return at cycle 9. Coloured ends now blank at cycles 19/20 or 14,
respectively. All 106 measured default raw frame periods stayed unchanged. Shared
scheduler contracts and private golden PNGs remain unchanged. Pre-existing whole-
line layout differences were not normalized as part of this partial-line fix.

Boundary-fix eight-worker verification: **1329/1330 passed**. All example, boundary and
mapper gates passed within their existing deadlines. The sole failure was the
previously reproduced heart-score held-input digest mismatch; upstream Stella's
host-time input expiry remains unresolved. This is not a clean full-suite pass.

Everything under `examples/` is user-facing and deliberately editable. The
suite smoke-builds all examples through eight `vcs_examples_build_*of8.test`
shards backed by `vcs_examples_build.pl`; the round-robin split lets the outer
`test.pl --jobs N` pool compile different examples concurrently without a nested
worker pool. All eight shard descriptors use the same 600-second ceiling because
inserting or removing one sorted example rotates every later round-robin assignment;
a heavy mapper/diagnostic group must not inherit a shorter timeout merely by moving
to another shard number. Every ROM produced by those shards is also passed through
`vcsc-disas -> vcsc-as` and must reconstruct byte-for-byte, so the editable
example suite doubles as a continuously maintained disassembler corpus. Exact
ROM, map, timing, raster, palette, music, score, and motion
assertions use private cartridges under `test/fixtures/vcs_examples/`. Do not
point a golden harness back at an example; `source_tree_hygiene.pl` rejects that
coupling.

## Item-31 single-callsite analysis coverage

`inline_analysis_unit.pl` compiles the standalone optimizer-analysis module with
a tiny C harness and locks call-occurrence counting independently of the rest of
the compiler. In particular, two calls from one caller count as two call sites,
while separate callees called once each remain independent candidates. It also
checks defined/internal/source-inline baseline flags, late registration, reset,
and retention of the exact unique caller and source call-expression identity.
`inline_analysis_codegen_test.c26` exercises the same bookkeeping through the
real compiler with the debug-only `-X inlineplan` trace, covering zero, one, and
multiple ordinary direct calls plus the exported-function veto.

`inline_ref_specialization.pl` covers subsection 1's compile-side single-callsite
`ref` specialization: regular/const/writeonly refs, ordinary and zero-page
actuals, split read/write aliases, fixed members and constant array indexes,
runtime-index fallback, and the conservative inline-assembly escape veto.
`inline_ref_specialization_e2e.pl` links and simulates representative accepted
and fallback cases, proves specialized ref activation slots disappear from the
map, and verifies zero-page and split-address direct opcodes in the final image.
`inline_value_specialization.pl` covers subsection 2's readonly by-value
specialization: explicit and inferred readonly formals, literal binding, direct
caller-storage binding, compound constant-bound `if`/ternary/loop pruning,
post-pruning effective-callsite fixed points, and the conservative
write/address/alias/type-conversion fallbacks.
`inline_value_specialization_e2e.pl` links and simulates accepted and rejected
cases and proves a safe one-byte formal disappears from activation RAM while the
matched address-escaped fallback keeps its by-value copy.

`optimizer_inline_ir.pl` covers subsection 3's ordinary-function control-flow
expansion mechanism under the debug-only `-X inlineir` forcing switch. It checks
that standalone procedures/JSRs disappear, nested one-call chains expand, locals
and multi-return labels remain distinct, and inline-assembly candidates stay
separate. `optimizer_inline_ir_e2e.pl` links and simulates normal and forced forms,
including copied mutable parameters, early returns, an ordinary call nested in an
inlined body, sibling activation overlay, peak activation RAM, and reduced hardware
call-stack depth. `optimizer_inline_legality.pl` covers subsection 4's
caller-aware placement gate: hard function `page` containment, named code/result
regions, direct and source-inline-transitive `.same`/`.cross` policy, a `.flex`
non-veto, and page-contained data that remains independently placed.
`optimizer_inline_legality_e2e.pl` links and simulates the forced form, verifies
final same/cross branch policy, and carries a hard-page fixture that would exceed
256 bytes if its retained target were expanded. `align_function_error_test.c26`
locks the language-level function-alignment rejection.

`inline_profit_metrics_unit.pl` covers subsection 5's final-link metric parser and
decision rule independently of the driver: summed cartridge ROM, activation/object
RAM, hardware-stack reserve, ROM win/loss, equal-ROM stack win, and rejection of
an unexpected activation-overlay regression. `optimizer_inline_profit_e2e.pl` runs
the real driver/linker trial loop. It proves a natural `main -> middle(4) -> leaf(x)`
chain propagates its readonly constant binding, accepts both profitable inlines for
an exact eight-byte final-ROM win with unchanged object RAM and lower hardware
stack, while a legal multi-return candidate is measured larger and retained. The
profitability loop is explicitly enabled with `-finline-profit`; ordinary builds
keep the automatic parameter-specialization gains without paying for speculative
final links. `optimizer_inline_identity.pl` covers subsection 6's
identity vetoes: exported/source-inline definitions, merged declaration contracts,
inline-assembly bodies, exact callable-symbol escapes, and ABI-family assembly escapes
such as `function$parameter`. `optimizer_inline_reachability_e2e.pl` covers safe dead
internal-function removal, post-specialization constant-branch reachability, exported
and contract roots, assembly roots, runtime-global-initializer roots, and verifies that
the driver's validation pass does not let dead pruning hide assembler diagnostics.

## Peephole optimizer coverage

`peephole_unit.pl` feeds generated-assembly fragments directly to the optimizer,
requires disabled mode to preserve the candidate patterns, and requires every
canonical rewrite kind to fire in at least one positive regression.
`peephole_source_toggle.pl` compiles a private ordinary `.c26` fixture twice:
`-fno-peephole` must expose every pattern the current compiler emits, while the
default pass must remove those patterns and report their rewrite names. It includes
the timing-scoped conditional-branch/`JMP` inversion added for pure generated
procedures and checks that the driver and direct compiler produce identical disabled
output. `peephole_unit.pl` separately proves that the same inversion is refused when
inline assembly makes procedure timing opaque.
`peephole_inline_asm_codegen.pl` places optimization-shaped instruction
sequences inside source `asm` statements and requires the exact sequence to
survive unchanged with the pass both enabled and disabled.

## Direct Register Access coverage

The `dra_*.c26` compile tests lock the complete accepted pseudo-object surface
and its rejection matrix. They require exact LDA/LDX/LDY and STA/STX/STY
lowering for `$A`/`$X`/`$Y`, native TAX/TAY/TXA/TYA and TSX/TXS transfers,
direct `$C`/`$Z`/`$N`/`$V` control-flow branches, direct C/I/D/V flag writes,
compound short-circuit flag conditions, point-in-time flag/register semantics,
and optimizer/register-lifetime barriers around explicit machine state.
Simulator companions verify the instruction side effects rather than only the
assembly spelling.

Negative coverage rejects unsupported general-expression uses, hidden-clobber
register transfers, memory or condition use of `$S`, readable `$I`/`$D`,
non-native flag writes, runtime flag values, `$_`, and `$P`. Lone `_` is also an
intentional compile error: accumulator-store tests use `$A`, while explicit
result-discard tests use `(void)`. `dra_stack_probe_codegen_test.c26` and the
bankswitch diagnostic coverage additionally lock `$X := $S` / `$S := $X` as the
native replacement for isolated TSX/TXS probe/restore assembly.

## Stella test environment

Stella and Xvfb are required for normal E2E testing.  Every maintained Stella
certification uses `test/stella_test_lib.pl`, which gives Stella a private
`-basedir`, redirects `HOME` and all XDG config/data/state/cache roots into that
private tree, installs the checked-in `test/fixtures/stella/stella.pal`, selects
`-palette user`, and explicitly neutralizes palette adjustments, PAL color-loss,
TV filtering/phosphor blending, and TIA interpolation.  The 792-byte palette file
contains the canonical NTSC, PAL, and SECAM tables from `compiler/builtin_rgb.c`;
`stella_palette_contract.pl` locks each standard's slice and the combined file.
Reviewed raster references therefore compare exact RGB on all three standards and
must not depend on the host Stella version's built-in palette or saved settings.
The source-tree hygiene contract rejects any maintained Stella test that bypasses
this helper.

## Common usage

### Chess conversion iteration gate

From the repository root, run `make iteration TEST_JOBS=4`. This runs every
compile-phase check, every C26 simulator e2e case, assembler/linker/scratch
component checks, assembly inventory/format checks, and selected chess CPU,
startup, cached-hover, search-budget and symbolic RAM/stack checks. The generic
component selection is maintained in `test/Makefile` as `ITERATION_COMPONENTS`.
The runner's `--simulator-only` option selects all runnable C26 e2e cases through
normal discovery, excluding helper translation units and include-only sources.
Timing reports use the existing `TEST_TIMINGS` option; choose a fresh durable
path when retaining evidence. Run under `test/supervise.pl` for status/log capture.

For each conversion, additionally compare assembly and C26 using the same
compiler: complete ROM bytes, containing routine size, all routine layouts and
stack metrics. A compiler change also needs an old/new assembly ROM comparison.
These comparisons are conversion-specific evidence, not performed by this target.

This is **not full certification**. It excludes the long native chess UI/video,
navigation and computer-game matrices and unrelated platform/renderer matrices.
It also does not run the full source-tree hygiene scan (including the known,
user-deferred recheck-133 CC0-notice failure). No existing checks or assertions
are weakened or removed from `make test`. Keep prior native evidence explicitly
scoped to its tested checkpoint; byte identity does not turn an iteration run
into a fresh native pass. Run affected native checks immediately if ROM bytes
change, and full certification periodically/after batches, especially for general
compiler changes. Do not run concurrent certification suites or change timeouts.

Run the whole suite from `test/`:

```sh
./test.pl
```

Run independent test cases in parallel with `--jobs N`:

```sh
./test.pl --jobs 8
```

For long runs, supervise the runner in a separate child process:

```sh
perl supervise.pl --log /path/to/new-suite.log --status /path/to/new-suite.json -- perl test.pl --jobs 4
```

The supervisor refuses to overwrite existing evidence. It streams the child's
combined output to the log, publishes an atomic JSON heartbeat every ten seconds,
and records elapsed time, PIDs, Linux process-start/boot identities when available,
last reported progress, exit code and terminating signal. It prints a liveness
notice approximately once a minute even when ordered test output is quiet.
Exit status is 0 for a complete passing run, 1 for a complete failing run, and 2
for an incomplete run. A pass requires both exit zero and a consistent final
summary/progress count; a missing summary is never a pass. It imposes no suite
timeout, changes no test timeout, and does not retry or resume tests automatically.

Start long certification runs from a terminal or job manager independent of an
AI tool session. The installed OpenCode build used during chess migration has
a 60-minute location-inactivity eviction; background shell activity does not
keep an abandoned worktree's location alive. Eviction can terminate the
supervisor and its runner even though neither has a suite-wide timeout. A
terminal opened outside OpenCode (optionally inside an externally started
tmux session) avoids that ownership. Do not assume `nohup`, shell background
mode, or the supervisor alone protects against tool-owned process cleanup.
Keep the source tree unchanged, run one full suite at a time, and use fresh
log/status paths. Check both the final log summary and JSON status afterward.

No parent can report its own SIGKILL, host reboot, or simultaneous process-tree
termination. In those cases the JSON record remains `starting` or `running` with
a stale heartbeat; check its recorded boot/process identity before interpreting
it as live. Partial results do not establish an uninterrupted full-suite pass.
`runner_supervisor_smoke.pl` checks pass/fail, inconsistent/missing summaries,
abnormal exits, fatal signals, and heartbeat/partial-progress persistence.

The top-level Makefile exposes the same setting as `TEST_JOBS`:

```sh
make test
```

Parallelism is at the whole-test-case level. Each E2E/generic case keeps its
own temporary directory, and results are buffered so progress and failure
reporting remain in the same deterministic source order as a serial run. Large
batch-style E2Es should be split into independently schedulable `.test` shards
rather than starting their own nested worker pools; the example smoke build and
score-composition raster matrix follow that pattern. `TEST_JOBS` defaults to 8,
so normal `make test` runs eight cases in parallel. Use
`make test TEST_JOBS=1` when a serial run is useful for debugging.

Stella tests normally run in parallel. Snapshot polling uses a shared 60-second
deadline instead of the old 1.6-to-20-second budgets, returning immediately once
the requested snapshots exist. This does not delay successful tests, retry a
capture, change the requested frame, or relax its pixel checks. Existing special
`# serial` cases remain exclusive; there is no blanket emulator isolation.
Example-build shards and the large 3EX diagnostic have 600-second outer budgets;
the all-five unofficial comparison has 180 seconds instead of the default 45.
Runner timeouts still terminate the test process group, including ordinary
compiler/emulator descendants, so timed-out builds cannot keep starving later
tests. `runner_process_group_smoke.pl` verifies that cleanup with a TERM-ignoring
child; `stella_snapshot_wait.pl` covers the shared snapshot deadline.

The Makefiles also write a separate tab-separated timing report. From the
repository root, plain `make test` writes `test-times.tsv`; each row records the
elapsed wall-clock seconds measured inside the worker, pass/fail status, phase,
and test name:

```text
seconds status  phase   test
0.018427        pass    compile example_test.c26
7.392115        pass    e2e     vcs_paddleball.pl
```

(The actual file uses tabs, not spaces.) Timing rows are flushed as each
source-order result is reported, so an interrupted or timed-out suite still
leaves useful partial measurements behind. Set `TEST_TIMINGS=/path/to/file.tsv`
to choose another filename; `TEST_TIMINGS=0` disables timing output. Direct
runner invocations can use `--timings FILE` (or `--timings 0` to disable it);
`--timings-append` appends rows without repeating the header and is used by the
Makefile to combine its compile and E2E phases into one report.

From the repository root, show the 20 slowest recorded cases with:

```sh
make slow-tests
```

Set `TEST_SLOWEST=N` to change the count. This reports the existing timing file;
it does not rerun the suite.

Run only compile-side checks:

```sh
./test.pl --compile-only
```

Run only end-to-end and generic runtime tests:

```sh
./test.pl --e2e-only
```

Run one test, a few tests, or a whole subdirectory:

```sh
./test.pl inline_function_codegen_test.c26
./test.pl default_parameter_direct_cycle_error_test.c26 e2e_call_argument_order_verify.c26
./test.pl .
```

The runner does not stop at the first failure. It prints per-test progress and summarizes all failures at the end.
Tests without an explicit `timeout:` header use a 45-second per-case timeout; long-running cases can override it in their header.

## Header-driven behavior

The harness reads leading comment lines from each test file.

### `.c26` tests

Most `.c26` tests use the first header line to describe the compile command, for example:

```vcsc
// vcsc-cc1 -I .
```

Useful expectations include:

- `expectasm:` / `expectasmordered:` / `forbidasm:` ... search the emitted assembly
- `forbidcountasm: PATTERN|MAX` ... require a literal assembly fragment to occur at most `MAX` times
- `expecterr:` / `forbiderr:` ... search compiler stderr
- `expectfail` ... compilation should fail
- `expectexit:` ... run the full e2e pipeline and require a simulator exit code
- `archive:` / `archivegroup:` / `object:` ... extra link inputs for e2e cases
- `linkcfg:` / `simcfg:` / `simargs:` ... linker and simulator extras
- `phase: compile|e2e|any` ... force how the runner classifies the test

A plain `.c26` file with only compile-side expectations is treated as a compile-only test. A `.c26` file with link/sim expectations is treated as an e2e test.

E2E tests without a `linkcfg:` directive use `test/generic_6502.cfg`, an
explicit test-only layout matching the retained generic simulator fixtures.
Production `vcsc-ld` has no implicit layout, and production `vcsc` defaults to
the bundled VCS 4K script instead.


### `.pl` tests

A runnable Perl test keeps its harness metadata in the leading comment block
after the shebang. The driver is therefore both the test implementation and its
manifest; no same-named `.test` forwarding file is needed:

```perl
#!/usr/bin/perl
# runner: perl @FILE@ @REPO@ @TMP@
# phase: e2e
# expectstdout: linker reports occupied and free RAM bytes
# expectexit: 0

use strict;
use warnings;
```

Only `.pl` files with a recognized runner header are discovered as tests. Other
Perl files remain ordinary support scripts. `source_tree_hygiene.pl` rejects a
`.test` file whose only purpose is to invoke a same-named `.pl` driver.

### `.test` files

`.test` remains appropriate for a generic non-Perl command or for a test of the
runner itself:

```text
# runner: vcsc-as --illegals --hex=@TMP@/rich.hex @TEST_ROOT@/assembler_rich_opcode_smoke.s26
# expectstdout: wrote
# expectexit: 0
```

Useful placeholders in `runner:` and related directives:

- `@REPO@` ... repository root
- `@TEST_ROOT@` ... `test/` directory
- `@FILE@` ... current test file
- `@FILEDIR@` ... directory containing the current test file
- `@TMP@` ... per-test temporary work directory
- `@RUNTIME@` ... default `libraries/runtime/libvcsc.l26`
- `@RUNTIME_INC@` ... default `libraries/runtime/` include directory
- `@GENERIC_LINK_CFG@` ... explicit test-only generic 6502 linker layout

Useful generic expectations include:

- `expectstdout:` / `expectstdoutordered:` / `forbidstdout:`
- `expectstderr:` / `expectstderrordered:` / `forbidstderr:`
- `expectstdoutexact:` / `expectstderrexact:`
- `expectfile:` / `forbidfile:`
- `expectexit:`

## Assembler fixture sources

`assembler/tests/` contains assembler source fixtures that exercise `vcsc-as`
directly rather than passing through `vcsc-cc1`. They are part of the normal
harness through `test/assembler_fixture_suite.pl`. Some fixtures are
intentionally invalid and verify assembler diagnostics.

## Selected regression coverage

`function_mem_region_codegen_test.c26` and
`function_mem_region_placement.pl` cover named `mem` modifiers on functions.
They lock `CODE.bank1.__vcsc_function$NAME` private layouts, exact longest-rule
linker placement, page containment, source/linker region metadata agreement,
ordinary `CODE` restoration, and the Superchip-safe `$D100+$0E00` allocatable
interval. Companion rejection tests cover conflicting declaration/definition
regions, inline placement, and explicit nonzero-bank placement of `main`.
`function_code_result_regions_codegen_test.c26` and
`function_code_result_region_placement.pl` cover the generalized function-region
contract: arbitrary names, order-independent `$ro` code plus `$rw` result
modifiers, ordinary and split result storage, separate CODE/return map entries,
and independent metadata. Companion tests reject duplicate regions, multiple
writable results, and writable storage on `void`. The
`e2e_function_*_region_abi_mismatch_fail` pairs prove that separate-object
code-region and result-region disagreements diagnose different ABI roles.

`function_multiple_code_regions_codegen_test.c26`,
`object_multiple_ro_regions_codegen_test.c26`, and their rejection companions
cover the item-21 source contract: order-insensitive function body sets, one
shared writable result region, immutable object sets, duplicate names,
non-read-only regions, mutable duplication, redeclaration mismatch, and function
pointers remaining unsupported. `replicated_rom_placement.pl` verifies F8SC
bank-local function and object binding, mixed pinned/automatic callers,
independent copy offsets and bytes, a complete `bank0 bank1 cartram` function,
one shared return object, map physical-cost accounting, and the absence of
unnecessary trampolines. `replicated_rom_missing_copy.pl` covers deterministic
object missing-copy errors, function fallback from a bank without a body, and
three-copy F6 placement. `replicated_rom_separate_objects.pl` and the
`e2e_*_replica_region_abi_mismatch_fail` pairs cover separate compilation,
order-insensitive matching, and independent function/object replica-set ABI
mismatches.

`return_local_coalesce_codegen_test.c26` covers straight-line and branched
coalescing for one- through four-byte binary and packed-BCD values, plus safe
by-value use. `return_local_coalesce_split_codegen_test.c26` locks split-address
read/write lowering and absence of a separate local symbol. The fallback test
covers different returned locals, non-variable expressions, explicit `$$`,
address and `ref` escape, type/const mismatch, default-versus-zero-page storage,
and distinct explicit regions with identical numeric addresses.
`return_local_coalescing.pl` verifies caller-visible binary and BCD results,
branched execution, ordinary zero-page and absolute named storage, split-address
runtime aliases, exact one-allocation activation sizes, preserved
`function$__return` symbols, and `RETURN COALESCING` map records.

`readonly_mem_object_codegen_test.c26` locks source-level `$ro` object emission
as `RODATA.region.__vcsc_object$NAME`; companion tests reject mutable definitions
and runtime-only initializers in read-only named regions.

`linker_banked_image_model.pl` covers the first full-window banked-image
foundation. It uses an F8 test cfg with more than sixteen MEMORY and SEGMENTS
entries, verifies dynamic cfg storage, strict unknown-property rejection,
selector-hotspot and generated-vector-corridor reservation in every bank, exact
8K output, VCSC BANK1 as physical/file chunk 0 and VCSC BANK0 as chunk 1,
F8 `$1FF8` selecting the first chunk and `$1FF9` selecting the BANK0/home chunk,
replicated bridge/vector bytes, map file offsets, and byte-for-byte preservation
of a stock `4K/mapper.cfg` fixture.

`cartridge_bank_metadata_codegen_test.c26` locks the exact versioned
compiler metadata for output-wide cartridge properties, direct and selector-
controlled banks, and separate `bank`/`mem` namespaces with the same identifier.
The companion rejection tests cover incomplete bank declarations and unmatched
generated-range offset/size pairs. `linker_c26_cartridge_topology.pl` packages a
two-chunk direct image in explicit file order, checks fill and an ordinary
absolute cross-chunk call with no trampoline section, retains F8 selector and
trampoline behavior through the transitional cfg match, merges identical
separate declarations, and rejects conflicting declarations, duplicate file
indices, and missing selector startup.

`linker_c26_mem_authority.pl` links a direct two-chunk cartridge with an empty
cfg and proves that complete C26 `mem` declarations create allocator regions and
ordinary segment routes. Deliberately mismatched bank and mem names verify
ownership comes from unique link-range containment. Its F8SC half uses a cfg with
only legacy mapper mechanics, classifies bank ROM as switched and Superchip
aliases as shared, checks direct `$F000/$F080` accesses plus the real cross-bank
trampoline, and requires byte-identical output from the current full cfg. It also
covers cross-object declaration conflicts with both C26 locations and ambiguous
multi-owner containment. The four former `e2e_mem_region_cfg_*_mismatch` cases
now prove stale or missing cfg allocator entries are ignored in favor of C26.

`vcs_c26_cartridge_profiles.pl` certifies the installed 2K, 4K, F8, F6, F4,
F8SC, F6SC, and F4SC C26 profile files as self-contained linker topology. It
verifies physical size and file ordering—including the 2048-byte
`$F800-$FFFF` profile—ordinary versus SC mapped spans, selector and startup
metadata, shared Superchip ownership, and exact profile-driven output. It also
proves that the driver's implicit 4K
profile equals an explicit build, that an explicitly supplied installed profile
resolves sibling includes from its own directory, and that the generic direct
two-chunk profile uses ordinary absolute cross-chunk calls, deterministic fill,
and no selector or trampoline output.

`linker_physical_bank_planes.pl` proves physical bank identity is independent of
the 16-bit linker address. Two 2K banks deliberately own different bytes at the
same `$1000` address through explicit `mem ... $bank:NAME` ownership, and flat
BIN output retains both byte sequences in their separate file chunks. The test
also rejects ambiguous ownership when `$bank` is omitted and rejects Intel HEX
when distinct physical planes overlap in logical address.

`vcs_interactive_sprite_orientation.pl` keeps every maintained interactive
example aligned to the standard player-color sprite contract. It checks the
shared and direct source definitions for the required bottom-to-top geometry
convention, verifies that per-row player colors follow the same visual rows, and
ensures every discovered interactive cartridge uses one of those normalized
definitions. The reviewed player-color Stella snapshot independently locks the
visible orientation. The animated sprite gallery retains its own independent
frame-table convention.

`linker_banked_reset_bridges.pl` builds structural F8, F6, and F4 cartridges,
then models NMI, RESET, and IRQ/BRK vector fetch and bridge execution from every
possible initially selected bank. For the F8/F6/F4 profiles it locks the resulting eighteen-byte bridge
(three-byte mapper-owned `entry.s26` plus `JMP handler` per slot),
identical BANK0-mirror vector words,
exact 8K/16K/32K image sizes, handler/`main` residency in VCSC BANK0, the
complete logical-bank/file-index/hotspot relationship for all three mappers,
F4's NMI-vector/selector overlap, and diagnostics for missing or
selector-overlapping bridge corridors.

`linker_banked_relocation_validation.pl` covers bank-aware relocation validation
and generated call bridges. It proves that same-bank code/data and shared RAM
references remain legal; that o26 retains distinct direct `JSR`, direct `JMP`,
and relaxed conditional-branch intent; that ordinary direct JMP is a hard
same-bank constraint; and that the linker rejects explicitly pinned cross-bank
JMPs, cross-bank relative/long branches, ROM loads, address constants, pointer
words, low/high-byte relocations, and indirect-`JMP` vectors. It also checks
source-bank mirror patching, JSR-entry deduplication, exact byte-identical
fifteen-byte legacy JSR entries, inline targets, map accounting, corridor
exhaustion, register-preserving nested BANK0 -> BANK1 -> BANK0 calls, LIFO bank
restoration, and balanced hardware-stack returns.

`linker_banked_jsr_callstack.pl` compiles a BANK0 -> BANK1 -> BANK0 source-level
call chain and locks the ordinary depth, weighted hardware-return depth, extra
bridge slots, two-byte-per-active-cross-bank-edge RAM reservation, generated
symbols, and source/destination bridge reporting.

`vcs_f8_profile.pl` certifies the installed `F8/mapper.c26` profile without a
VCS linker cfg. It compiles the private F8 source diagnostic, locks
BANK1-first/BANK0-last file order, `$1FF8/$1FF9` selector identities, hard and
automatic placement, call-only cross-bank bridges, descriptor-aware replicated corridors,
vectors, map output, and exact 8192-byte output. A small opcode model
starts from each possible initially selected file chunk and proves the reset
bridge reaches BANK0 and nested calls restore banks and hardware-stack returns
correctly. Installed-tree integration is covered separately by the installation
manifest regression plus `make installcheck` representative staged smokes.

`vcs_f6_f4_profiles.pl` certifies the installed `F6/mapper.c26` and
`F4/mapper.c26` profiles through the same C26-topology implementation. It
places a nested call-chain function in every logical bank, starts execution from
every possible initially selected physical chunk, exercises every selector on
the outward and return paths, locks BANK3..BANK0 and BANK7..BANK0 file order,
reserved hotspot bytes, byte-identical trampoline/vector corridors, F4's NMI
vector/hotspot overlap, balanced stack restoration, map identities, and exact
16384/32768-byte output. Retained cfg profiles are used only for differential
and compatibility checks. The installation manifest regression proves those
public profiles are shipped; the source-tree mapper tests remain the exhaustive
behavioral authority.

`vcs_jane.pl` certifies the public `JANE/mapper.c26` profile and its explicit
`fileindex` simulator mapping. It locks selectors `$1FF0/$1FF1/$1FF8/$1FF9`,
physical startup bank 1, the earlier `$FEE0` vector-bridge corridor required to
avoid JANE's `$FFF0/$FFF1` hotspots, reset recovery from every initially
selected physical bank, nested four-bank calls/returns, final-bank `JANE`
signature placement, Stella-compatible detector bytes, disassembler inference,
and byte-exact round trip.

`vcs_ua.pl` certifies both public UA Limited variants. It locks the masked
`(A & $1260)` alias decoder, ordinary UA `$0220->$0`/`$0240->$1` association,
UASW's reversed association, `$20/$40` descriptor payloads and baked source
descriptors, bank-0 power-on behavior, read-only generated selector bridges,
reset recovery from either bank, and explicit `$02A0/$02C0`
read/write alias switching while preserving the underlying low-memory write. It
also verifies `UA\0\0`/`UASW` signatures, disassembler inference, and byte-exact
round trips.

`linker_banked_auto_placement.pl` covers deterministic roadmap-item-7 placement.
It links the same fixture twice, pins runtime and `main` to BANK0, spills an
unpinned function by capacity, keeps a call-connected function home, collapses a
forbidden ROM-data edge into a hard component, and rejects contradictory pins.
It also compiles a VCSC named `$ro` object, proves the object becomes a pinned
`RODATA.bank1` layout, proves its unpinned reader follows it to BANK1, and checks
that the resulting BANK0 `main` call creates exactly one JSR bridge. Map output
must identify components, pinned/automatic members, concrete regions, byte cost,
and incident cut weight.

`linker_banked_placement_modes.pl` covers roadmap item 29. It proves omitted
mode exactly matches explicit `optimized`, locks the stable `simple` comparison
mode, rejects invalid modes, and checks the detailed explanation trace. One
capacity fixture proves optimized component ordering reduces two JSR bridges to
one and weighted hardware-return depth from 6 to 5. A second fixture forces a
deterministic local move which reduces four JSR bridges to one without changing
explicit pins or increasing weighted depth. A third fixture proves a lower
byte-weight candidate is rejected when it would raise weighted depth from 5 to
7, and requires the explanation to name that reason. Repeated optimized links
must produce byte-identical binaries and maps.

`fp_removed.pl` independently locks that the linker still reserves exactly two
bytes per weighted hardware-return slot (never the obsolete four-byte frame-
pointer-era allowance) and never lets weighted depth fall below ordinary call
depth.

`unicode_identifier_mangle.pl` is a focused stage test for UTF-8 identifiers. It verifies lexer-level malformed UTF-8 rejection, readable `?uXXXX?` symbol escaping in generated assembly, assembler/linker acceptance, and simulator execution.

`visual_binary_literal_codegen_test.c26` and
`e2e_visual_binary_literal_verify.c26` cover `.`/`X` binary-picture notation,
mixed visual/conventional digits, underscores, wider values, preprocessor use,
and runtime values. Companion rejection tests cover bad digits, malformed
underscores, and width overflow after normalization.

`bcd_power_of_ten_codegen_test.c26` and
`e2e_bcd_power_of_ten_verify.c26` cover inline packed-BCD `*`, `/`, `%`, `*=`,
`/=`, and `%=` lowering for constant powers of ten across `bcd8_t` through
`bcd32_t`. They lock odd-nibble shifts and masks, even whole-byte moves,
constant-expression divisors, reversed multiplication, width overflow/truncation,
and the absence of general multiply/divide helpers or decimal-mode entry.


`vcs_scalar_operator_cartesian.pl` is the systematic scalar operator matrix. It
runs every scalar value/mutation operator that is uniformly meaningful for a
stock scalar variable across `int8_t`/`uint8_t` through `int32_t`/`uint32_t`
and `bcd8_t` through `bcd32_t`, in both ordinary RAM and split `cartram`.
The legal side is runtime checked (896 type/storage/operator cells), including
assignment-expression values, same-type casts, `sizeof`, unary operators,
arithmetic, bitwise/shift where legal, comparisons, logical operators, all
compound assignments, prefix/postfix increment/decrement, conditional, and
comma. The BCD rejection side adds 144 compile-fail cells for unary minus and
complement, bitwise/shift operations and compounds, and unsupported variable
`*`/`/`/`%` forms and compounds. Its generic simulator topology uses the real
Superchip aliases (`$F080` reads, `$F000` writes), and map checks prove every
`cartram` operand is split while every RAM operand is ordinary memory. Pointer,
member/index, call, and other operators whose domain is not a scalar value are
covered by their dedicated pointer/aggregate tests rather than being forced into
this Cartesian product.

The former discard-store/result regressions now certify the two explicit forms
that replaced lone `_`. Direct hardware-strobe stores use `$A`: tests require
`WSYNC := $A` to lower to a bare `STA`, require
`WSYNC := RESP1 := RESP0 := $A` to emit three ordered stores with no load,
scratch, Y, or stack traffic, and verify the incoming accumulator reaches every
target. Explicit result discard uses `(void) expression` and must preserve calls
and other side effects. Dedicated rejection coverage requires lone `_` to fail
with a diagnostic pointing to those two replacements, while longer identifiers
containing underscores remain ordinary names.

`vcs_example_discard_strobes.pl` audits editable examples for TIA registers whose
write data is ignored. C26 assignments to WSYNC/RSYNC, RESP0/RESP1, RESM0/RESM1,
RESBL, HMOVE, HMCLR, and CXCLR must terminate in `$A` so the source expresses an
accumulator strobe without materializing a meaningless value.

`assign_expr_value_codegen_test.c26`,
`assign_expr_condition_codegen_test.c26`, and
`vcs_write_only_chained_assignment_codegen_test.c26` verify that a valued
simple assignment forwards the converted right-hand value instead of reading
the destination back. The VCS case covers two- and three-target write-only TIA
chains plus a split read/write `ref`, and forbids reads from every inner
register. It also requires direct byte chains to contain neither compiler
scratch nor Y traffic. `assignment_chain_shared_scratch_codegen_test.c26`
requires a wider three-target chain to use one shared value slot and direct
symbol stores rather than nested scratch objects or pointer setup.
`e2e_assign_expr_verify.c26` also checks that narrowing happens once at the
inner target and that the narrowed value is what the outer target sees.

`integer_trivial_codegen_test.c26` and
`e2e_integer_trivial_optimizations_verify.c26` cover zero/one identities,
annihilators, positive oversized divisors, compound assignments, signed and
unsigned boundaries, and preservation of operand evaluation. The matching BCD
coverage in `bcd_good_stuff_codegen_test.c26`,
`bcd_good_stuff_static_codegen_test.c26`, and
`e2e_bcd_good_stuff_verify.c26` covers `% 2`, `% 5`, two-term decimal
shift/add/subtract multipliers, fused digit extraction/repositioning, truncation,
wraparound, compound forms, and function-call evaluation counts. Companion
rejection tests retain unsupported general constants such as multiplication by
`3`, division by `20`, and remainder by `25`.

`assembler_component_constraints.pl` exercises generic assembly-component
metadata: startup or named-region placement, final power-of-two alignment,
object-private routes, hidden hardware-stack bytes, map reporting, and assembly
or link rejection of malformed/conflicting records.

`vcs_standard_renderer_contract.pl` enforces the source contract for
the first minimal unbanked 4K NTSC standard-renderer module. It checks the
80-byte mandatory state span, required ROM playfield, documented
frame/clobber/page contract, weak end-of-frame overscan hook and exported call
edge, object-owned region/alignment/private-route metadata, the four-byte
`.callstackextra` reserve, map symbols, conflict diagnostics, and clean mutable-
playfield RAM exhaustion. It also proves byte identity between the new generic
4K component-owned build, the deprecated compatibility cfg, and a reconstructed
pre-item-27 cfg with metadata stripped from the renderer object.

`vcs_standard_renderer_source.pl` enforces the maintained standard renderer
source and assembly contracts directly. It checks all five deliberate macro
ports and the
selected DASM transformations, requires the legal `AND`/`LSR`,
`TXA`/`ADC`/`TAX`, and `BIT` replacements, assembles the resulting renderer
without unofficial-opcode mode, verifies its segment map and score table, and
assembles a smoke source that invokes every retained macro.

`vcs_standard_renderer_legal_bytes.pl` builds the complete static profile
without `--illegals`, decodes all seven linked executable segments against the
151 official NMOS 6502 opcodes, and skips only the profile's two explicitly
located lookup-table ranges. A second build injects raw `op4B #$F0`; assembly
and linking still succeed, but the linked-byte gate must reject the unofficial
instruction byte.

`vcs_standard_renderer_legal_schedule.pl` executes the complete static-renderer
cartridge and locks the legal packed-mask schedule across 46 steady-state
scanlines, including the alternate ball phase at each playfield-row transition.
It also checks the five exact final-row bytes precomputed during VBLANK, covering
all former `DCP` families even when the static scene exits before the P0/M0 half.

`vcs_six_glyph_wide.pl` builds the separate widely spaced score profile, locks
its X=36,52,68,84,100,116 origin contract, exact cycle 0/8/31/36/42/48 GRP
schedule, packed-BCD row bytes, 262-line frame, 18-byte mutable-color component-owned RAM
layout, public 2K example accounting, and reviewed pinned-palette Stella RGB oracle. The
required normal-e2e `vcs_six_glyph_wide_stella.pl` regenerates the emulator snapshot and
compares decoded RGB pixels with that checked-in oracle. It also hashes the
centered component so the wide profile cannot silently alter its predecessor.

`vcs_score_glyph_rows.pl` enforces the family-wide `glyph_rows` API: every score component has its historical height as the default, publishes `glyph_rows+3` visible scanlines, rejects unsupported heights, and compiles a nondefault five-row instance. The score-font-based components additionally prove that nondefault fonts use a tightly packed `glyph_rows` byte stride; two-plus-two keeps its native support-table stride while selecting the rendered row count.

`vcs_six_glyph_component.pl` builds independent centered-score instances with
distinct values in both draw orders, a widely spaced score-only pair at raw
scanlines 70 and 180, and centered fixed/mutable-color scores immediately after
the hostile poison component. It locks the merged component's compact default,
optional mutable color byte, and `compact_font:=0` six-pointer compatibility mode.
The exact raster harness decodes all six GRP pipeline bytes on every row into 48
logical pixels, locks positioning and boundary cycles, requires the cycle-equivalent
REFP0/REFP1 reset, and retains exact 262-line frames.

`vcs_score_composition_raster.pl` is the shared implementation behind four
family-level `vcs_score_composition_raster_*.test` shards. Together they lock the
complete public composition matrix: four 181-line gameplay families, four
production score layouts plus the poison diagnostic, and both legal orders.
Across the shards they generate static and moving-game fixtures for all 40
pairings, build 80 cartridges, and run the score and gameplay physical-pixel
models on each one. They also build all 32 real public production cartridges and
lock the player-color and all-five diagonal playfield bytes and write cycles, so
final-link page placement cannot reintroduce scanline tearing. The shared
phase harness initializes SWCHA and SWCHB to released inputs; holding Reset in an
oracle would make frame-relative line numbering depend on startup/BSS clearing
cost rather than the visible scheduler. The public matrix reserves the full
object-reported hidden hardware stack; its scratch-free
console Reset path keeps the worst cartridge at 119 object bytes plus eight
hardware-stack bytes, leaving one RIOT RAM byte free.
The score oracle locks centered,
left-, right-, two-plus-two, and poison positioning/ownership schedules at raw
line 40 or 221; the gameplay oracles lock every object pixel and exact 262-line
frames. A separate score-only cartridge places centered, left, right, and
two-plus-two instances at raw lines 50, 80, 110, and 140 to prove mixed arbitrary
vertical placement. The mixed-instance score-only check runs in the first
family shard so it is still covered exactly once.

`vcs_three_plus_three_score.pl` builds the fixed left/right three-plus-three
score component with hostile incoming P0/P1 state and independently colored
packed-BCD fields. Its 6502 oracle locks the simultaneous `098 -> 099 -> 100`
and `998 -> 999 -> 000` carry transitions, exact row-by-row TIA write cycles,
one HMOVE, and the scheduler calibration of 264 raw harness intervals to a
262-line Stella frame. A reviewed pinned-palette Stella RGB reference locks the visible
`123`/`456` raster at glyph origins X=20,36,52 and X=100,116,132. The default
regression decodes that reference and verifies all six glyphs pixel-for-pixel
against the decimal font, so a mixed-copy P1 latch artifact cannot be blessed
by a screenshot hash alone. `make stella-three-plus-three-score-test
STELLA=/path/to/stella` independently rebuilds the fixture, snapshots it in
headless Stella, and requires the live raster to match the reviewed reference.
The test also builds the public 2K `08_dual_score` example and locks its
1545-byte ROM / 45-byte total-RAM accounting; top-level `installcheck`
independently compiles that example through the staged installed toolchain.

`vcs_two_plus_two_score.pl` builds two independent left/right two-plus-two
score instances with distinct packed-BCD values, colors, and X positions. The
top pair remains fixed at raw line 40; the bottom pair enters at raw line 221
and moves only through its own instance position variables. An independent
6502/TIA oracle checks the calibrated RESP/HMP/HMOVE transactions, spaced 3x8
glyph bytes doubled into exact 12-pixel digits with a two-pixel gap, per-player colors, final-copy
latching and cleanup, deliberately hostile reflection/VDEL/graphics and
missile/Ball motion input, all four motion endpoints, and exact 262-line frames.

`vcs_public_score_controls.pl` inventories all 16 public left/right six-digit
examples and all eight public two-plus-two examples. It runs representative
left- and right-justified cartridges through the edge-triggered
right-joystick control oracle, including immediate action, held-input suppression,
neutral re-arming, direction-roll suppression, and hue changes, and drives right fire in a
two-plus-two cartridge to prove visible field selection, independent motion and
packed-BCD changes for both fields, and the right field's full X=144 endpoint.

The left/right score components also lock compact page-contained-font storage:
left keeps five full pointers plus one byte offset (one byte saved), while right
keeps four full pointers plus two byte offsets (two bytes saved). Both expose
`compact_font:=0` for the fingerprint's deliberate full-pointer redirection to
`logo_font`; ordinary score instances use the compact default.


`vcs_font_contracts.pl` audits all eight printable-ASCII font families. It
requires 95 distinct glyph bitmaps per family, exact digit and A-F agreement
with the corresponding decimal and hexadecimal source modules, preservation of
each family's blank row/column cell contract, the compact three-line CC0
headers, the complete tree-wide `libraries/LICENSE.txt`, and byte-identical logo glyph
pixels.

`vcs_six_glyph_wide_stella.pl` is the independent pinned-palette Stella guard for the
standalone wide-score visible tail. It compares raw RGB pixels against the
reviewed reference image, specifically catching an overscan VBLANK assertion
that moves into the last visible scanline. The six-glyph phase harnesses retain
the historical cycle-3 component-entry contract; optimizer-induced phase shifts
must be fixed in the timing helper rather than blessed by changing the oracle.

The wide component defaults to a row-counter-free compact layout: digit 2 is one
biased page-contained-font byte offset plus five full pointers. Its deliberately
page-crossing absolute-indexed digit-2 fetch remains five cycles, so the exact
88x8 write schedule is unchanged while two RIOT-RAM bytes are recovered. Instantiating
with `compact_font:=0` restores the historical six full pointers plus row byte for
callers that redirect every glyph to arbitrary ROM addresses; the raster oracle checks
both layouts.


`vcs_fingerprint.pl` builds the private fingerprint cartridge, verifies the
CRC and unstable-ARR probe contract, checks the Big-hex and logo font tables in
ROM, and locks three six-glyph entries: right-justified at raw scanline 40,
centered at 131, and left-justified at 221. Both edge components use fixed
packed BCD `012345` with their pointers redirected to the six VCSC-logo slices.
The harness locks the separate RESP/HMOVE phases and late GRP-write windows while
the complete cartridge retains its 262-line frame period.

`vcs_multicolor_examples.pl` builds the seven maintained public player-color
interactive cartridges across the scoreless, score-above, score-below, wide, and
unofficial profiles. Its 6502 harness presents idle/pressed console inputs and
checks one-unit P0/P1/Ball motion, held-SELECT suppression, complete X/Y endpoint
clamps, immediate one-shot right-joystick presses, held-input suppression,
neutral re-arming, direction-roll suppression, selected-digit score-color cycling,
decimal `10^n` score changes, exact normal frame periods, and reset-vector state
restoration. The 192-line initial scene retains its separate exact
sprite/raster check.

`vcs_player_color_181.pl` and `vcs_player_color_192.pl` require every gameplay
GRP0 and GRP1 handoff, including zero GRP1 transfers, to occur during horizontal
blanking. The 192-line test also pins the official direct-countdown implementation:
no `game_object_masks` storage or unofficial opcodes, 23 total renderer RAM bytes,
exact 152-cycle visible pairs, top-clipped Ball output, and a four-pair Ball crossing
the first 16-line row boundary. Its `full-direct` display timing profile allows the
accepted row-transition left-playfield phases 9/16 while retaining 40/47 on the
right and checking all 160 visible pixels independently. The 181-line player-color
composition oracle retains steady diagonal-playfield writes at 18/25/48/55, pins
nonterminal row endings at 18/25/45/48, the first following P1 half at
17/24/48/55, and the terminal row ending at 18/25/48/55. The reflected
row-ending writes are deliberately kept out of the left-half display window;
the earlier 38/41 schedule produced visible playfield corruption in Stella even
though the byte-only reconstruction was self-consistent. Its object oracle also
pins the corrected Ball row-boundary transfer through its motion trace and rejects
both failure modes in the Ball
positioning sequence: an immediate `HMCLR`
that interrupts the first HMOVE, and a later HMOVE reached while `HMBL` is still
nonzero. The required normal-e2e `vcs_player_color_192_stella.pl` remains the independent pinned-palette Stella pixel oracle;
`make stella-player-color-192-test` reruns it in isolation.
Because the Stella oracle is now part of the normal suite,
`vcs_interactive_sprite_orientation.pl` also decodes the reviewed Stella PNG's
P0/P1 rectangles and requires them to match the animation frames selected by the
public example's literal initial X/Y. This makes an intentional sprite-art or
selector change fail the normal suite until the Stella reference is regenerated
and reviewed. `vcs_player_extreme_right.pl` builds both heights with alternating $AA/$55
checkerboard players at X=159; that pattern exposes the one-bit row swap that solid
glyphs hide at the extreme right edge.

`vcs_player_color_192_animation.pl` builds the public animated-sprite gallery,
checks 29 attributed four-frame source sets plus the source's sole three-frame
set driven by an independent packed modulo-3 counter, pins the exact original
960-byte one-bit occupancy, requires source sprite 16 to remain blank while
rejecting any runtime selection of it, verifies the local CC BY-NC-SA 4.0
license and attribution, and checks four aligned 256-byte graphics pages plus
final zero padding. It also pins the 480-byte packed source-row color conversion:
each source row retains its dominant nontransparent PICO-8 palette index with
deterministic tie breaks and maps through a sixteen-entry nearest-NTSC-TIA
palette. Its emulator oracle drives all 15 complete 125-frame traversals plus
Select and pause controls. The oracle locks X=16 entry, one-pixel-per-frame
motion through X=140, wrap through every pair, exact player pixels, exact
converted source-row colors, graphics-pointer selection across all four hard
pages, mutable eight-byte RAM color tables, and 262-line frame periods.

`vcs_all_five_170.pl`, `vcs_all_five_181.pl`, and `vcs_all_five_192.pl`
build three compile-time profiles of the single official
`renderers/all_five/all_five.c26` component. They lock the required `lines`
instantiation parameter, 23-byte public interface, 67-byte 170/181 and 71-byte
192 total RAM contracts, official-opcode policy, solid P0/P1 colors, all-five
enable activity, exact 170/181/192 visible-line contracts, and every playfield
pixel across ten, eleven, or twelve 16-line rows. The all-five timing profile also locks the steady PF1/PF2/PF2/PF1 writes
to cycles 17/24/45/52 on both alternating scanline halves and bounds every
row-transition write, so a two-cycle P1/P0 reflected-half mismatch cannot hide
behind the byte-level raster model. They also reject every late P0/P1 transfer
and every effective M0/M1 enable-state change after horizontal blanking,
covering the same extreme-right row-tearing failure for all five objects.
Dedicated Y=8,height=3 edge cartridges additionally require exactly eight Ball
scanlines across the first packed-row boundary, catching stale VDELBL transfer
at the extra transition `GRP1`. The 170-line regression also proves that reserving the remaining 22 visible
lines yields a stable 262-line frame, matching the intended score-above plus
score-below composition. The
192-line regression additionally runs a 360-frame asynchronous fixture through
the independent endpoint oracle: all five VBLANK RESP/HMxx/HMOVE transactions
must match the requested X coordinates, every object must reach X=0 and X=159,
and the clipped player, four-clock missile, and four-clock Ball spans must be
correct at both edges. They also require the C26 component to carry its
four-byte hidden helper-JSR allowance as `.callstackextra` object metadata
rather than inheriting it from a renderer cfg.

`vcs_all_five_interactive_examples.pl` exercises the public 192-, 181-, and
170-line interactive cartridges through one behavior harness; the 170-line case
requires scores on both sides of gameplay while preserving the same five-object
selection/movement and score-edit controls.

`vcs_all_five_composition.pl` builds static and asynchronous score-above and
score-below cartridges around the 181-line profile. It requires explicit
component handoff, stable 262-line frames, complete five-object activity, clean
score regions, full-range object motion, restored application Y state, no
immediate `HMCLR` after the non-player HMOVE, and zero M0/M1/Ball fine-motion
values at every later HMOVE. Its endpoint slice now verifies the observed
RESP/HMxx/HMOVE positioning transactions for P0, P1, M0, M1, and Ball in all
360 motion frames, then checks the clipped 160-pixel spans at both horizontal
endpoints for the fixture's player glyphs, four-clock missiles, and four-clock
Ball. The same harness now models GRP0/GRP1 delayed transfers, delayed Ball
latching, immediate missile enables, NUSIZ/CTRLPF widths, and physical
color-clock write timing. It compares all five object layers at every visible
pixel on the setup line and all 181 gameplay lines in both score orders.

`vcs_all_five_181_unofficial.pl` keeps the detailed 181-line score/motion
comparison for the parameterized unofficial twin. It requires identical RAM
addresses, one reviewed zero-page unofficial NOP in the instantiated profile,
no AXS sites, the same physical modulo-76 playfield profile, pairwise
visible-trace identity for all five static and motion compositions, direct
per-pixel object-raster checks for both static score orders, and equal linked
ROM use.

`vcs_all_five_unofficial_profiles.pl` exercises the unified unofficial source at
`lines:=192`, `181`, and `170`. Every profile must have the same linked ROM use
and object-mask RAM contract as its official twin, exactly one reviewed `$04`
NOP in generated assembly, identical visible TIA traces, and stable 262-line
frames.

`vcs_standard_motion.pl` builds a private copy of the object-motion cartridge
under `test/fixtures/vcs_examples/` and runs it for 320 frames in the 6502
harness. The motion update runs only through a
strong `vcs_standard_overscan_hook`; the test proves that it overrides the weak
fallback, that the assembly edge extends stack/activation planning, and that the
fixed frame period is unchanged. It locks every object's persistent Y
coordinate, the differently phased and paced P0/P1/M0/M1/BL X sequences, both
X=0 and X=159 endpoints for every object, and seven complete object rasters at
exact frame-relative scanlines. This catches corrupt
packed masks, state lost through horizontal-position scratch reuse, and any
whole-frame vertical displacement that instruction-level cycle tests miss.

`vcs_standard_playercolors.pl` builds the separate no-missile P0+P1+BL
profile and private static/motion fixtures. It checks maintained source assembly,
official-opcode assembly, page and stack contracts, the exact standard frame
period, absence of missile enables, eight distinct logical-row colors for each
player, exact P0/P1/BL raster rows, and 320 frames of full-range P0/P1/BL
RESP/HMxx motion.

`vcs_standard_pairwise.pl` jumps directly into the linked standard renderer's
actual horizontal-position routine and exhausts all `5 choose 2` object pairs
at every `160 * 160` coordinate combination: 256,000 cases. The remaining
three objects stay at distinct sentinel coordinates. Every case requires one
correct RESP strobe and HMxx write per object, the correct divide-by-15
remainder, unchanged public X state, and no cross-object positioning damage.
This provides exhaustive pairwise coverage without spending 256,000 complete
television frames.

`assembler_illegal_alias_catalog.pl` checks that the retained `ASR` and `SBX`
aliases remain active while the broader historical catalog remains commented
out. It covers every DOP/TOP encoding, the unstable `$AB` spellings, both
incompatible XAS dialects, memory-addressed AXS/SAX aliases, and their required
conflict and silicon-warning comments.

`assembler_opcode_override.pl` locks down opcode-config replacement semantics.
It proves that a repeated mnemonic/addressing-mode key is silently last-definition-
wins both within one file and across repeated `--opcode-cfg` options, verifies
that reversing config order reverses the winner, confirms that exact `opXX`
spellings still reach both bytes, and rejects attempts to assign a byte to an
incompatible addressing mode.

`linker_banked_archive_reporting.pl` proves that lazy `.l26` selection remains
bank-aware.  It selects only the imported BANK1 member, leaves an unused member
out of the image and reports, resolves the selected member at its logical
`$Dxxx` address in map/symbol/list outputs, and reports the generated BANK0 to
BANK1 call bridge with the archive-member origin intact.

`vcs_bankswitching_diagnostic.pl` builds one F8, one F6, and one F4 image
from `examples/07_diagnostics/bankswitching/f864/bankswitching_diagnostic.c26`. The diagnostic composes
a 19-line Big-wide result word with an 11-line centered cart-type line. The test
locks both 12-byte six-pointer workspaces and the page-contained checked-in
generated 128-byte Big and 64-byte default ASCII subset tables. Each image executes its complete ordered
source-bank to destination-bank call matrix internally. Cross-bank calls must
use the fixed 72-byte descriptor-ABI inline-target
block (`JSR __bankcall` plus `.word target` and one destination-descriptor byte),
with zero per-target JSR entries. The normal `make test` path builds each image from C26 topology and runs it in compatibility-cfg-driven `vcsc-sim` from every
physical/file startup bank and checks RIOT-RAM signatures, exact matrix counts,
the nested cross-bank call, hardware-stack balance, and call-result preservation. Superchip runs prefill
the shared RAM with `$A7`, validate mixed BSS/DATA startup through the write
window, execute and poison the region, perform one CPU reset while preserving
RAM, and require a second complete PASS before dumping memory. 
`vcs_bef_bankcall.pl` exercises the same ABI on the six BF/DF/EF profiles.
It verifies every ordered C-call edge in the map, checks reset into `main`
from each physical bank, and runs every pair with the real display ROM.
It also checks that the shared `bef/Makefile` builds all six by default and
that `make play` invokes Stella sequentially with the matching mapper and ROM.
The Stella section of `vcs_bankswitching_diagnostic.pl` also grades autodetected
PASS on all six profiles, an isolated EFSC matrix failure, and the self-contained
reset-guard FAIL under representative wrong mappers. Both BEF failure paths
must show the ROM's mapper label (e.g. `EFSC` when forced to run as `EF`). The
separate F8SC `poisoned.bin` is the only diagnostic that uses the `poison` label.
`vcs_bankswitching_inline_call_pages.pl` pins F8 cross-bank call sites at
`$D0FC` and `$D0FD`. These force, respectively, an inline target word split
across a page and a JSR whose final byte is `$xxFF`. Both cases execute from
every physical startup bank, require the fixed generic block only, verify the
exact continuation executes, and prove A:X survives the generic return path.
The fixtures therefore lock full 16-bit carry handling for both inline-word
fetch and saved-return-PC `+3` arithmetic.

The normal e2e runner includes the authoritative Stella mode. For a focused rerun use:

```sh
make stella-bank-test STELLA=/path/to/stella
```

It runs the same three ordinary and three Superchip matrix images in Stella,
grades the stable green lowercase **pass** frame versus the dark-red uppercase
**FAIL** failure frame, and independently requires the exact `F8`/`F6`/`F4` or
`F8SC`/`F6SC`/`F4SC` line beneath it. The poisoned image must show `??????`.
The grader checks exact Big/default glyph geometry and white-pixel masks rather
than merely color/area,
forces every physical startup bank, and also runs one randomized developer-mode
startup trial per physical bank. For each SC run the key helper waits for the
first result, sends Stella's F2 console-reset key, waits for the second result,
and snapshots that post-reset frame. The poisoned FAIL reference is now F8SC and
uses the same reset path, avoiding another public diagnostic cartridge. The
headless runner requires Xvfb and `xkbcomp`; its snapshot-key and PNG-grading
helpers are Perl and require no Python installation or Python modules.  Failed
runs leave `.stella-bank-test/` intact for inspection.

`vcs_bankswitching_example_make.pl` copies the public diagnostic example into a
temporary directory and runs its default Makefile target. It requires exactly
seven binaries and their map files—F8, F6, F4, F8SC, F6SC, F4SC, and the
poisoned FAIL reference—rejects hidden empty-stem sidecars, and catches broken
shell command substitutions which would otherwise print misleading
`/bin/sh: ...: not found` messages while still producing cartridges.

`vcs_diagnostic_cartridge.pl` builds the public 32K F4SC field diagnostic and
locks its controller, console-switch, TIA-object, collision, color, and dual-audio
contracts. Its frame harness injects real SWCHB values only at synchronized VSYNC
boundaries, proving held-SELECT debounce, the complete controller-mode cycle,
RESET+SELECT television-standard cycling, and exact NTSC/PAL/SECAM frame timing.
It also stresses moving driving-controller Gray-code phases and checks that the
TIA panel retains unambiguous P0/M0, P1/M1, and Ball/playfield collision geometry.
The reset probe also certifies that the pre-clear 7800 latch is a split-address
`noinit cartram` object: the shim writes its linked Superchip write alias before
tail-entering `__vcsc_startup_full`; normal ZERO-table startup clears neighboring
ordinary BSS while emitting no ZERO record for the preserved latch. The linked
image must contain the strong diagnostic `__reset` plus the weak stock reset/body
provider, proving the shim no longer owns diagnostic-specific RAM-clearing loops.

`vcs_diagnostic_cartridge_stella.pl` is the required normal-e2e independent pinned-palette Stella
raster certification. For a focused rerun of the complete 12-screen matrix use:

```sh
make stella-diagnostic-test STELLA=/path/to/stella
```

The matrix covers NTSC/PAL/SECAM x joystick/paddle/keypad/driving and compares
1x RGB snapshots against reviewed references. The diagnostic's first lit row is
also compared with its reviewed reference, avoiding a brittle absolute row number
that changes when the maintained font's top-row pixels change. For focused runs,
`VCSC_STELLA_CASES` may name a comma-separated subset such as
`pal_keypad,secam_driving`; the normal test remains all 12 cases. Stella and Xvfb
are required test dependencies.

Diagnostic ROM builds have a separate 180-second subprocess budget because the
F4SC compiler/linker work can exceed 45 seconds under parallel-suite load.
`VCSC_DIAGNOSTIC_BUILD_TIMEOUT` overrides that budget in positive integer seconds;
digest helpers retain their 45-second limit and the overall test retains its
1200-second limit. A timed-out command's process group is terminated, and partial
stdout/stderr is reported. No build is retried and no raster check is relaxed.
`vcs_diagnostic_subprocess_timeout.pl` tests status/output capture, distinct
budgets, timeout diagnostics, and cleanup of a compiler-like grandchild.

The combined-colour **row-aligned preview** lives at
`examples/04_renderers/all_five_colors_sections/no_score/`.
`vcs_all_five_colors_sections_example.pl` builds its frozen private counterpart and verifies
all-five controls/Select/clamps/Reset, frame timing under randomized runtime
state, equal-colour timing, and all four independently pinned eight-row sprite
frames. `vcs_all_five_colors_sections_example_stella.pl` compares its gameplay
pixels with an independent four-palette composite of ordinary player-colour
renderers. Its eight default band heights are 16,16,16,16,32,32,32,32, with two
alternating visual playfield patterns. The `preview`, `preview_edges`,
`preview_late_edges`, and `preview_uniform` probe descriptors
exercise the frozen preview renderer through the moving exact-RGB, glyph,
straddling, refill and isolated-edge oracles. The `preview_rows*` cases certify
changed heights, empty slots, and the last row boundary at 176. The geometry test
checks all eight palette feeds independently, one-section layouts, page containment
and invalid-height rejection. These tests certify 16-line increments only, not
general two-line geometry or score composition. The editable public
example remains smoke-built by the ordinary example shards, like other examples.

Private `vcs_all_five_colors_sections_score_*packed*` probes certify seam 14 in
both score orders and seam 18 in both orders, including isolated edge sweeps.
They retain one drawing bank and stock RAM. Score-pointer preparation runs in
bank1 using a RAM-held bank0 font address; golden renders retain the original
score preparation and ordinary gameplay kernel. The late-M1 mutation must fail
the RGB oracle. The `score_*dynamic` cases cycle eight score values from 0 to
999999 and compare with the original score preparation. Score-below's private
coupled composition calls a bank0 score function before the final gameplay
WSYNC; that function performs the sync and starts overscan before returning.
The post-WSYNC call mutation must fail RGB comparison. These probes do not
certify interactive score controls, arbitrary section placement, or a drop-in
public gameplay component's standalone handoff contract.

The private `fine_spread` experiment checks the requested
`2,4,8,16,32,48,64,18` heights with central moving objects, uniform playfield
bytes, a wrong packed-palette-feed mutation, and early isolated seams 6/14.
Packed-seam edge sweeps at 30/62/110/174 and alternate-layout sweeps at 18/22 now
pass too. Packed tails use prefetched bank0 routes and immediate palettes;
the dead pair6 BL shift supplies the dispatch cycles. Changing-control gates
vary graphics pointers, heights and NUSIZ at seams30/174. The early-P1-colour
mutation must fail full RGB without changing line cycles. The experiment is
still NOT installed: phases4/8/10/12 remain open. The four `fine_eight*` gates
add eight independent slot palettes, both central geometries and packed/tail
edge sweeps, comparing against eight separately rendered ordinary ROMs.
See `developer-notes/layers.txt` for mechanism and scope.

The private `fine_rts*` gates add offsets4/8 using a 24-byte return vector in
stock RIOT RAM, reclaiming the eight no-longer-needed PF-cache lanes. Both
eight-palette geometries, early/later isolated edges, uniform PF, changing
controls and wrong-route rejection are checked. This main-bound proof is not
an installed component; offsets10/12 and general handoffs remain unfinished.
`vcs_riot_ram_mirror.pl` independently verifies zero-page/stack/high RAM aliases
and PHA/PLA in the timing CPU model. Raw mapper bus addresses remain unchanged.

`fine_rts_late` moves next-BL/M1 refills to unused palette slots4/8, proving
offsets10/12 with eight independent palettes. Nine gates cover central RGB,
edge10/12/26/28, controls, uniform PF, wrong routes and conflict rejection.
This schedule explicitly rejects palette boundaries4/8; it is NOT the missing
general geometry implementation. The separate early-phase schedule is retained.

`fine_rts_mixed` selects early/late schedules independently for A/B row parity.
Both orientations pass. Adaptive mode relocates each displaced BL/M1 refill to
an unused pair1..4 across the entire parity; fixed donor2/4 conflicts no longer
force rejection. Layout anchors come from a strict private byte model, with
actual assembler `.same`/`.cross` contracts unchanged. Seven adaptive gates
cover formerly rejected geometry, both relocated donors, edges, boundary
palettes, runtime controls and reverse parity. Exhausted donor slots still fail.
`fine_rts_dense` handles all seven seams2..14 in the FIRST row simultaneously,
using the already-primed next mask cache. It adds one normal-row code body, not
sprite tables or RAM. Seven edge sweeps, controls, uniform PF and palette
mutation are checked; later-row layouts are explicitly refused. These remain
private proofs, not a general geometry implementation or public component ABI.

`fine_rts_boundary` composes mixed fine phases with row-boundary palettes.
Ten gates cover both handoff orders, final boundary176, mixed central/edges,
runtime controls, uniform PF, wrong feed and all row-aligned slot palettes.
The frozen preview handoff is rescheduled for RTS mask lanes, preserving right
PF and active/zero P1 colour phases. Parities without phase14 seams share packed
tails through exact-cycle/byte dead-colour slots. Adaptive refill placement also
composes with these handoffs; this is not the extracted public component.
Its helper transforms the ordinary renderer only inside the test harness; it
is not a user-facing generator or certification of arbitrary two-line heights.

`fine_rts_dense_later` proves all seven even seams inside one later A/B-parity
row (A34..46/162..174 and B18..30/146..158 are certified). Two mask bytes primed
during blanking
replace that row's live refills; a specialised boundary copies them back into
the ordinary successor cache at the original player/right-PF phases. On A,
BL's left PF1/PF2 commits are one cycle earlier inside HBLANK. B's existing
six-cycle BL shift funds the copy with no PF change. Exact RGB checks both.
Dead PF-cache primes are removed, and ordinary palette writes use equal-cycle
PHA/PLA pads at already-consumed return-vector positions. Dense palette reads
fold to equal-size/cycle immediates. Independent blocks are packed with explicit
anchors from the strict byte model; final `.same`/`.cross` remain mandatory.
Twenty-eight gates cover every seam, both parity orientations, later positions,
runtime controls, uniform PF, wrong successor mask and geometry refusal.
The controls proof uses126/128 RAM, including the existing nine stack bytes,
and one drawing bank. Terminal row11 also works, using the original real-S
restore/WSYNC path without successor bytes or boundary; controls use124/128 RAM.
Twelve terminal gates cover central178..190, every edge, runtime controls,
uniform PF, wrong palette and the old non-crossing edge pose. Terminal central
motion includes Y above95 so the player's lower edge can cross seam190.
All fine-phase edge sweeps place objects across the seam and independently
require pixels on both sides for each isolated object (except inherited P0
priming at seam2). Full-RGB equality alone cannot certify two blank regions.
Mixed-row general geometry remains unproved.

`vcs_all_five_player_color_192_last_pair.pl` independently runs preparation up
to a CPU stop point and requires row11's packed mask byte to contain both
missiles (`$0c`) for Y95. The old endpoint95 produces `$00`; its mutation must
fail. Endpoint96 correctly encodes visible pair95, allowing actual missile
pixels through lines190/191 instead of clipping the last two gameplay lines.

The shared `stella_png_sequence.pl` decoder skips byte reconstruction for
unfiltered rows and expands indexed/RGB rows in bulk, preserving exact RGB.
`stella_png_decoder.pl` checks all five supported colour types against original
source samples for every PNG filter and mixed-filter rows, plus filter rejection.
This reduces host-side raster overhead without reducing captured frame counts.

Combined score previews have frozen regression sources in
`fixtures/all_five_colors_sections_score/`; editable score-above/below leaves are
separately smoke-built by `vcs_examples_build.pl`.
`vcs_all_five_colors_sections_score_examples.pl` checks
all-five movement/Select/Reset and edge-triggered BCD editing, runtime heights,
NUSIZ, arbitrary coordinates, upright four-frame ROM artwork, page containment,
stock RAM and geometry rejection. The two `score_example_*_raster` gates check
moving RGB/glyphs and nonempty straddles against ordinary gameplay and ordinary
score pointer preparation. `score_live` checks the complete frozen interactive
driver with eight independent palettes against ordinary gameplay rasters;
`score_live_tail_rejected` detects the score-below terminal's six-cycle error.
Default score geometry is `2,2,2,2,2,2,2,162`; the bounded extension is described below.
The current score-below example uses a normal gameplay return followed by an
independent score handoff, not the older callback. Its frozen `independent.c26`
driver has four additional gates: controls/random timing, eight-palette live
RGB, moving/glyph/straddle RGB, and omitted-handoff rejection. Older coupled
fixtures and their late-tail mutation remain checked as historical regressions.

The score preview now permits even prefix geometry: nonnegative heights total176,
first nonempty, eighth at least162 (all boundaries within lines2–14). Frozen
`prefix_component.c26` owns eight new gates: mixed/empty, sparse early/late and
eight-palette moving RGB, controls/random timing, live RGB and wrong-palette
rejection. The controls gate also rejects odd/negative/empty-first/wrong-total/
later-boundary configurations and requires full-ROM equality with the original
fixed geometry for the unchanged default. This is not arbitrary later-row geometry.

The newer `later_component.c26`/`later.c26` fixtures certify a second-row seam18
as well as earlier prefix seams. Nine `score_later_*` gates cover both moving
score orders, sparse18, packed14+18, isolated edges with nonempty crossings,
controls/random timing, live eight-palette RGB, wrong row2-M1 staging and a
three-cycle jump-handoff error. The renderer preserves its independent181-line
return; ROM order differs from execution order in the below application.
Geometry checks explicitly reject16, a hidden intermediate16, and positions
beyond18. Prefix-only geometry still compiles to the old renderer ROM.

The `boundary_component.c26`/`boundary.c26` fixtures extend that score schedule
to seam16 without new RAM or drawing banks. Ten `score_boundary_*` gates cover
both moving score orders, sparse16, adjacent14/16/18, isolated edge crossings at
16 and18, controls/random timing, and eight-palette live RGB. Independent
mutations reject a wrong M1 mask at the boundary and a stale seam16 palette.
Boundary geometry permits every even seam2..18, but explicitly rejects later
positions. Original prefix geometry still produces the earlier renderer ROM;
the older later-row fixtures retain their separate bounded rejection contract.

The private `row1_loop_component.c26` proof extends score geometry through22.
Eleven `score_row1_loop_*` gates cover both score orders, a final20 layout,
isolated nonempty edge crossings20/22, changing pointers/heights/NUSIZ, uniform
row1, execution outside `main`, and rejected stale palettes/return vectors/
beyond22 geometry. It reuses six dead RESP cache bytes as a three-return RTS
vector, initialized with actual link-relocated local-label addresses after
positioning. No main-relative offset ABI, extra renderer RAM, cartridge RAM or
mirrored artwork is required. The control fixture swaps the two existing glyph
tables instead of adding another pair; its independent golden remains ordinary
renderer/score code. Measured controls proof:bank0 3705/3840,bank1 1050/3840,
RAM117/128 including eleven stack bytes. These private fixtures remain frozen.

The integrated `row1_interactive.c26`/`row1_interactive_component.c26` fixtures
carry the same three-pair schedule into full four-frame,BCD-editable drivers.
Six `score_row1_*` gates cover both orders at final20/22,controls/random timing,
live eight-palette RGB,and rejected stale20 palette/wrong refill/delayed handoff.
The frame loop is bank1;bank0 owns composition and saves S inside that banked
call. One packed palette table and low-byte selection within a contained artwork
page fit RAM128/128 (112 objects+16 stack),bank0 3684/3691 and bank1 1405 bytes.
These fixtures certify even2..22;the newer extension follows below.
The control harness now mirrors RIOT RAM through the hardware-stack window,
matching the timing harness and hardware; RTS vectors written through zero page
must not read separate stack storage. Ordinary golden rendering remains separate.

The `row1_24.c26`/`row1_24_component.c26` fixtures extend that schedule to24.
Seventeen gates cover both moving orders,full controls/random timing,nonempty
edges at24 and the changed Ball-fetch boundaries32/160,uniform row1,and dynamic
BCD values against ordinary score preparation. Complete live-driver RGB uses
independent ordinary gameplay AND score pointer preparation. Mutations reject
stale24 palettes,wrong deferred PF0,wrong boundary Ball masks,missing font-cache
restoration,delayed handoff and wrong RTS returns. The next-row PF0 refill moves
from pair4 to pair5; Ball is read/shifted directly in the A-row boundary's HBLANK.
An eight-byte vector uses cache14..21,real S is22,and the application recovers
those two bytes by keeping the font base in a phase-dead score-pointer byte.
Default full drivers remain RAM128/128,one drawing bank3706/3840 both orders.
Earlier geometry retains its original smaller renderer and prefix ROM equivalence.
The assembly allowlist also hashes inline statement aliases containing assembly.

The frozen `row1_26` driver/component adds a fifth palette pair without another
visible refill slot. Its row0 PF0 reads are cycle-equivalent ROM/immediate TIA
mirror writes,so VBLANK can prime cache7 directly with row2 PF0. Grouped repeated
return bytes fit the old setup window;ten bytes use cache14..23 and actual S uses
dead mask lookahead44. The application reclaims one byte by caching animation
base in dead score offset1,consumed before score preparation and restored after
both draws. Both full drivers still use one drawing bank and stock128-byte RAM.
Moving,nonempty26/32/160,controls,uniform and dynamic-score oracles remain exact.
Full live RGB has separate ordinary score/gameplay preparation;negative gates
reject wrong row2 prime,row0 fold,palette,animation/font cache,handoff and return.


`superchip_allocation.pl` starts every F8SC/F6SC/F4SC allocation run from a
hostile `$A7` split-memory fill and requires the map's `STARTUP INITIALIZATION`
section to list each DATA copy and BSS clear with exact read/write aliases. It
also mutates the legacy cfg read alias, write alias, size, and bank tag and
requires every stale variant to produce the same bytes as the authoritative C26
`mem cartram` declaration. Its stable overflow fixture still fills all 128
bytes and requires the linker to name the first object that does not fit.

`superchip_direct_access.pl` is the focused compiler-level direct-access contract.
It builds only 4KSC because the SC RAM device semantics are identical in the FxSC
profiles. One ordinary `cartram uint8_t[128]` program sweeps every physical byte
through compiler-generated runtime indexing after hostile-fill startup, including
first/middle/last sentinels and adjacent-byte checks. A second program covers
scalar and array accesses, constant/runtime indexes, `dst[i] := src[i]`,
read-modify-write, initialized DATA, and zero BSS. Its final linked listing must
resolve loads/pointer bases into `$F080-$F0FF` and stores into `$F000-$F07F`; the
simulator independently verifies the resulting values through both aliases.

`split_memory_static_local_codegen_test.c26` and
`superchip_static_locals.pl` cover function-scope `static cartram` storage.
They require persistent `BSS.cartram`/`DATA.cartram` layouts rather than an
activation overlay, startup-only zero/constant/runtime initialization through
the write alias, persistence across repeated calls, packed-bitfield updates,
exact physical occupancy, and execution from every physical startup bank under
F8SC, F6SC, and F4SC.

The `noinit_*` compile tests and `vcs_startup_selection.pl` cover
startup-preserved file-scope storage and three-way startup selection. They require
the lexer/parser keyword,
private BSS marker emission, rejection outside uninitialized mutable file-scope
definitions, simple startup for ordinary RIOT BSS, DATA startup for initialized
DATA/runtime initializers when blanket RIOT clearing is safe, full table-driven
startup when RIOT `noinit` storage or split/non-RIOT BSS is present, the same
compact `$44-$6C` mirror clear of the `$04-$2C` non-beam TIA registers in all three stock startup bodies, and omission of
both ordinary and split-address `noinit` objects from ZERO
records. `vcs_startup_tia_stella.pl` independently enables Stella developer TIA
randomization and requires representative simple, DATA, and full/noinit carts
whose main loops never initialize graphics/audio to match an explicitly-cleared
control raster. The split Superchip case also requires the preserved object to
retain its `$F080` read and `$F000` write aliases while neighboring BSS is cleared.

`split_memory_generic_regions.pl` proves that split-address storage is driven by
authoritative ordinary `mem` metadata rather than by the spelling `cartram` or by
the Superchip window layout. It uses unrelated regions named `banana`, `pair`,
and `orange`, with sizes of 7, 9, and 5 bytes, unaligned and widely separated
windows, and a `pair` region whose read window is above its write window. The
test checks compiler metadata, linker placement and exact occupancy, globals,
automatic locals, function-scope statics, runtime initialization, arrays,
compound operations, packed bitfields, alias-direction enforcement in the
simulator, mirrored final contents, and per-region overflow diagnostics.

`absolute_binding_memory_region_overlap.pl` proves that non-owning absolute
bindings cannot silently occupy allocator-managed storage. It checks ordinary
and split regions, read-only and write-only projections, complete array ranges,
block-scope metadata, reversed/noncontiguous windows, and the directional rule
that compares reads only with managed read windows and writes only with managed
write windows. `external_binding_holes.cfg` keeps legacy helper-buffer tests
honest by placing their deliberate external addresses outside all managed
`MEMORY` entries.

The `writeonly_*` compile tests and `e2e_writeonly_pointer_verify.c26` cover the
one-address write-side pointer qualifier. They prove pure stores, indexing,
pointer copying/comparison/arithmetic, ordinary-to-writeonly conversion, and the
unchanged two-byte representation. Focused failures reject loads, compound and
increment operations, packed-bitfield writes which require a preserving read,
`const writeonly`, non-pointer use, restricted-to-ordinary and const/writeonly
cross-conversions, and same-translation-unit signature mismatches. Separate
pointer and aggregate ABI mismatch fixtures prove the qualifier is retained in
linker-visible fingerprints; a dedicated global-expression test prevents a
file-scope writeonly value from being misclassified as an ordinary pointer.

`e2e_directional_address_projection_verify.c26` and the `directional_*`
compile tests cover unary `&<` and `&>`. The execution fixture uses unrelated
`banana`, `pair`, and `orange` regions with same-direction, reversed, and
noncontiguous read/write windows. It checks exact pointer values for global and
runtime projections, arrays, members, absolute split/read-only/write-only
bindings, same-address objects, one-time subscript evaluation, and compositional
`&<*p`/`&>*p`. Focused failures enforce adjacent operator spelling, reject a
missing selected address, bitfields, capability recovery to ordinary pointers,
reads through writeonly pointers, and writes through const pointers.

`e2e_directional_ref_verify.c26`,
`e2e_directional_ref_separate_verify.c26`, and the `directional_ref_*` compile
tests cover the one-address directional reference contracts. They verify that
`ref const T` selects a readable alias, `ref writeonly T` selects a writable
alias, and ordinary `ref T` accepts only one identical read/write address. The
fixtures cover ordinary and const objects, whole arrays, elements, structures,
members, generic reversed and noncontiguous split regions, one-sided and split
absolute bindings, direct and inline calls, legal read/write-to-restricted
forwarding, and every forbidden capability conversion or operation. Member and
bitfield failures lock subobject propagation and hidden-read rejection; plain
address failures prevent a restricted ref from recovering a read/write pointer.
`e2e_abi_const_ref_mismatch_fail.c26` locks separate-object ABI disagreement,
while `directional_ref_cross_bank.pl` proves exact address selection and the
ordinary F8 cross-bank JSR trampoline. `const_object_assignment_error_test.c26`
locks the underlying const-object write prohibition used by read-only refs.

`call_selective_staging.pl` proves direct calls do not reserve a whole argument
list in caller scratch. Call-free lists use one reusable slot sized for the
largest argument; when a later argument calls a function, only earlier values
which must survive that call remain staged. It also checks that callee parameter
writes occur at the earliest safe point without changing left-to-right argument
evaluation.

`superchip_parameters.pl` exercises split-address value parameters under F8SC,
F6SC, and F4SC from every physical startup bank. It covers ordinary and BCD
values from one through four bytes, selective left-to-right caller staging with
nested calls, callee mutation, inline parameters, cross-bank calls, exact
activation occupancy, both aliases, and deterministic overflow. The mapper-independent
`split_memory_value_parameters.pl` separately compiles callers and callees using
`banana`, `pair`, and `orange`, verifies reversed and noncontiguous alias layouts,
and requires ABI mismatch diagnostics when parameter regions disagree.

`superchip_function_returns.pl` exercises split-address function return objects
under F8SC, F6SC, and F4SC from every physical startup bank. It covers one-
through four-byte ordinary and packed-BCD results, explicit `$$` reads and
writes, compound updates, bare returns, same-bank and cross-bank calls, exact
physical overlay accounting, both aliases, and deterministic overflow. The
mapper-independent `split_memory_function_returns.pl` separately compiles
callers and definitions using `banana`, `pair`, and `orange`, including reversed
and noncontiguous windows plus a split-address pointer return, and requires
result-region ABI mismatch diagnostics.
The compile-only split-return tests additionally lock absolute import/export,
write-alias lowering, generalized writable-result `void` rejection, and
same-translation-unit declaration conflicts.

`linker_startup_main_generic.pl` uses arbitrary logical bank names PEAR/BANANA
and MEMORY names `pear_code`/`orange_code`. It makes ordinary CODE default to the
non-startup bank, proves unqualified `main` is nevertheless pinned to the unique
`startup=yes` bank, and verifies an explicit non-startup qualifier is rejected
using only configured names.

`source_tree_hygiene.pl` rejects stranded test/support files, assembler
fixtures absent from the fixture suite, byte-identical duplicate test assets,
displaced core README files, and broken relative Markdown links.

`vcsc_branding.pl` also enforces the developer-record quarantine:
`developer-notes/context.txt`, `developer-notes/bankswitching.txt`, `developer-notes/instruction.txt`, and their
explanatory README occupy that internal role, while the obsolete predecessor
directory, deletion ledgers, top-level notes, and software-stack snapshot must
remain absent. The same test also requires exactly one `bankswitching.txt` in
the repository, at `developer-notes/bankswitching.txt`. `source_tree_hygiene.pl` locks the
bankswitching plan's descending logical-bank convention, lowest-address-first
file order, mapper-specific reset-entry/vector bridges, call-only cross-bank
trampolines with weighted call-stack accounting, `main`-in-BANK0
constrained automatic placement, `$x100` Superchip ROM boundary, and the
required automatic Superchip-variable allocation roadmap item.

The hygiene test also locks the completed F8/F6/F4 simulator and Stella
certification, including the public diagnostic suite, forced and randomized
startup-bank modes, known RAM signatures, exact 262-line result frames, white
PASS/FAIL glyphs, and the poisoned FAIL reference. It keeps the future
requirement that the same Stella framework certify Superchip read/write aliases
and persistence when the SC profiles land.

`assembler_relocatable_zp_relaxation.pl` assembles and links an ordinary
non-banked object containing ROM, true ZEROPAGE, and ordinary BSS symbols. It
requires bare `lda glyph,x` and `lda glyph+1` references to retain three-byte
absolute-family encodings after final placement, verifies that a `BSS` segment
address-size contract enables safe two-byte relaxation, verifies that a more
specific `absolute` contract overrides the family contract, and keeps both a
true ZEROPAGE label and an absolute byte constant in their legal two-byte forms.

`vcs_default_storage_addrsize_codegen_test.c26` requires the Atari VCS memory
model to emit zero-page contracts for ordinary DATA and BSS. Its generic 6502
counterpart requires no such contracts when the default writable region starts
at `$0200`, preventing target-independent zero-page assumptions.

`runtime_workspace_split.pl` verifies that the runtime include imports no
storage unconditionally, that only the five eight-byte-baseline workspace
members remain, and that multiplication, division, and remainder do not select
additional RIOT RAM.

`fixed_scalar_runtime.pl` verifies that the inherited arbitrary-width copy,
fill, extension, comparison, bitwise, shift, multiplication, division, and
remainder members are gone; that the fixed-width shift/multiply/divide members
are present; that scalar lowering is inline where appropriate; and that objects
wider than four bytes retain a separate aggregate zeroing path.

- `driver_version_format.pl` verifies that `vcsc -V` aligns tool-name colons and prints the resolved executable path for each tool.
- `driver_temp_cleanup.pl` forces a post-compilation linker failure and verifies that the driver removes its private `vcsc.*` directory and intermediates on the failing exit path.

`linker_ram_usage.pl` links a fixture with a known activation overlay and
three-deep call graph. It requires terminal and map-file RAM accounting to
report unique object bytes, the separately identified hardware-stack reserve,
combined used bytes, and physical free bytes exactly.


`vcs_example_vsync_contract.pl` inventories every public example that directly
owns VSYNC instead of using a frame helper, pins the reviewed low-level
exceptions (including the fixed-bank E0 diagnostic), and executes the basic
assembly example through the common timing harness.
The frame timing and NTSC/50 Hz scheduler harnesses measure both VSYNC edges and
reject any pulse other than exactly 228 CPU cycles.


`vcs_frame_ntsc_scheduler.pl` requires **262 scanlines** between VSYNC
assertions for the normal and deadline-boundary cases. The RIOT starts
decrementing one CPU cycle after the timer write; `vcs_riot_timer.pl` tests
that edge, the zero window, and underflow. The common timing harness reports
the measured periods without an emulator-specific offset. `--raw-lines N`
asserts an exact scanline count; only tests for documented overruns opt in to
a bounded `N-M` range.


`vcs_frame_50hz_scheduler.pl` independently locks the shared PAL/SECAM scheduler
to 312 scanlines with a 228-line visible field. The calibrated RIOT loads are
TIM64T 52/41. It exercises production, exact-boundary, and
both overrun paths for both public front ends. `vcs_frame_50hz_stella.pl` is the required normal-e2e independent pinned-palette Stella smoke test;
run `make stella-50hz-test
STELLA=/path/to/stella`. It forces PAL and SECAM formats and requires a stable
320x274 50 Hz snapshot viewport.

`builtin_pal_rgb_palette_codegen_test.c26` locks every entry in the Stella PAL
reference palette. Duplicate PAL gray entries deliberately resolve to the lower
TIA byte under the shared deterministic tie rule.
`builtin_secam_rgb_palette_codegen_test.c26` locks all eight distinct SECAM
colors and their canonical `$00..$0e` even bytes;
`e2e_builtin_pal_secam_rgb_verify.c26` verifies both matchers in the simulator.

`vcs_animated_gallery_ram_accounting.pl` is the authoritative animated-gallery
RAM/ROM report. It regenerates
`test/fixtures/vcs_animated_gallery_ram_accounting/golden.json`, accounts for
every physical RIOT address `$80-$FF`, proves that current `main` activation is
**zero bytes**, records the four-byte stock startup workspace (`_vcsc_ptr0` and
`_vcsc_ptr1` only), proves both sequential `next_pair()` expansions allocate zero
expression scratch, and checks the linker's source-call edges, deepest path, and
explicit `.callstackextra` contribution. Schema 16 preserves the completed historical
optimization sequence through the official-opcode direct-countdown `player_color_192`
renderer and adds the post-closeout startup/main cleanup. The former 48-byte
`game_object_masks` schedule is absent; renderer private RAM remains 10 bytes and total
renderer RAM remains 23. The gallery is now **3377/4090 ROM bytes** and **51/128 RAM
bytes**, with **77 RAM bytes free**: 47 object bytes plus a four-byte hardware-stack
reserve. The earlier schema-15 3296-ROM / 56-RAM / 72-free result remains represented
as a historical checkpoint rather than being rewritten. The larger reset walker trades
81 ROM bytes for four fewer permanent startup bytes, while fixed VSYNC removes the last
one-byte `main` activation. The general P0/P1/Ball renderer remains retained; the
optional two-sprite-only 192/181 profiles remain closed as unnecessary by measurement.
Relative to the item-8 mask-renderer checkpoint, the direct-countdown renderer
plus the delayed-Ball and playfield-transition corrections saves 253 ROM bytes and 46 RAM bytes without removing Ball or increasing stack depth. Its
measured VBLANK marker span falls from 920 to 468 CPU cycles. Every visible two-
line pair remains 152 cycles; steady and nonterminal row-ending playfield phases
are 10/17/40/47, while the first P1 transition half uses 9/16/40/47 and the
terminal line uses 10/17/43/50. The default player-color-192 tests now exercise both public examples' playfields:
`01_interactive` verifies all 192 scanlines of its asymmetric diagonal pattern, and
`02_animated_sprites` independently verifies its full/checker/blank/checker/full
pattern against the same Stella-proven PF byte/order/phase contract. Both profiles
reject the previously accepted 15/22/51/54 boundary schedule that corrupted one
visible scanline per 16-line row. The normal e2e suite runs `vcs_player_color_192_stella.pl`; the focused
`make stella-player-color-192-test STELLA=/path/to/stella` target snapshots that
exact public example in pinned-palette Stella and compares its RGB raster to a reviewed
reference PNG. The report also records the corrected delayed-Ball carry staging
across the extra row-boundary `GRP1`, plus the
accepted Ball first-row mask-boundary fix, full baseline-to-current checkpoint
history, and the unchanged 232-byte high-level `install_frames()` span. The stack
report remains explicit at source=4, hidden=0, total=4 and `.callstackextra 0`.
The separate animation emulator remains the behavioral/frame oracle.

The normal e2e suite runs this Stella cross-check; the focused
`make stella-all-five-player-color-192-test STELLA=/path/to/stella` target cross-checks the combined all-five plus per-row-player-color profile
against both maintained 192-line golden renderers. It verifies patterned player
colors and asymmetric playfield pixels against `player_color_192`, constant-color
object pixels against `all_five_192`, and delayed-Ball/P1 overlap at cache-row
boundaries.

`phase_overlay.pl` is the generic positive/negative lifetime proof. Explicit
`__phaseworkspace$V1$...` contracts mark a smaller overscan-only object and a
larger VBLANK+draw workspace; the smaller object is deliberately declared first
and must still share the larger slot. A marked draw+overscan object, a `main`-
lifetime object, storage used by an ordinary non-template function merely named
`unrelated_draw`, and an overscan-only file-scope object with phase-use metadata
but **no** workspace-eligibility contract must remain separate. The fixture
exercises both high-level and inline-assembly object references and verifies
runtime contents in `vcsc-sim`.

`vcs_big_ascii_font.pl` validates the separate `fonts/big_ascii.c26` 8x16 table:
95 distinct printable-ASCII glyphs, sixteen-row reversal including descenders,
one contiguous 1520-byte `align(256)` object, no impossible `page` containment,
no 16-byte glyph crossing a hardware page, and byte-for-byte agreement between
the source rows and final ROM. `vcs_ascii_font_alignment.pl` performs the linked
256-byte alignment and no-crossing proof for all eight conventional 760-byte
8x8 ASCII font families.

`compiler_address_mode_policy.pl` audits the compiler implementation and rejects
forced ordinary 6502 addressing-mode suffixes in compiler-generated mnemonic
emitters. `compiler_address_mode_codegen_test.c26` is the source-level companion:
ordinary VCSC RAM accesses must be emitted unsuffixed while explicit handwritten
`asm lda.a` / `sta.a` requests remain unchanged. Split-memory execution tests
independently prove that `.segmentaddrsize ..., absolute` still prevents incorrect
zero-page relaxation.

`direct_u8_state_update_codegen_test.c26` locks exact direct assembly for ordinary
unsigned-byte constant updates, unit increment/decrement, copy-plus/minus-
constant assignment, logical-not assignment, truth/mask tests, and constant
comparisons. It forbids generic expression-scratch symbols and Y setup.
`e2e_direct_u8_state_update_verify.c26` executes the corresponding wraparound,
mask, comparison, truth, and logical-not behavior in `vcsc-sim`.

`compact_u8_table_loop_codegen_test.c26` pins the compiler path needed by the
animated gallery's high-level frame installer: conditional ROM-page selection, direct
array-to-pointer assignment, pointer-plus-byte-offset arithmetic, indexed const-table
loads, nibble masks/shifts, a register-backed two-at-a-time byte loop, and indexed
byte-array stores. It forbids expression scratch and a materialized loop-local object.
`page_pointer_compaction_codegen_test.c26` adds the hard-`page` contract: selection
installs only the page high byte and a proven bounded low-byte offset emits without
base-low materialization or impossible carry handling. `page_pointer_offset_reuse_codegen_test.c26`
pins the cross-loop proof that doubled bitmap offsets reuse the already-computed
packed-color pointer low byte with `ASL` and do not reload/recompute the source offsets.
The independent animated-gallery emulator exercises the same operations with the full
source assets.

`register_counted_loop_fallback_codegen_test.c26` is the safety counterpart: a
counted loop whose body performs a general indirect pointer store must materialize
its loop local instead of reserving X, preventing the compact path from silently
claiming a register the body can clobber. `register_counted_loop_zero_iteration_codegen_test.c26`
requires potentially empty X-backed loops to retain their entry `CPX`/`BCS` test, while
`register_counted_loop_downward_codegen_test.c26` pins nonzero downward truth/`> 0`/
`!= 0` loops to X-backed `DEX`/`BNE` lowering, including direct `WSYNC := $A` hardware
strobe stores with no materialized counter or compiler scratch. The execution test
`e2e_register_counted_loop_verify.c26` covers ascending loops, a nonempty downward
countdown, and the zero-initialized downward fallback, catching both register-lifetime
mistakes and accidental loss of zero-iteration semantics.

`direct_u8_ref_array_fallback_codegen_test.c26` prevents a ref-array formal from
being mistaken for directly allocated array storage. Its source declarator retains
array shape, but the runtime object is pointer-backed, so stores must use the normal
indirect lvalue path.

`example_assembly_allowlist.pl` audits every `.c26` under `examples/`. The compact TSV
fixture pins the normalized assembly statements for each source by count and SHA-256
and classifies each use as beam-critical or a direct hardware idiom. The item-14
cleanup reduced the allowlist from 21 sources to nine and the regression now requires
**zero** `compiler-limitation` entries. Any added or changed example assembly therefore
requires an explicit policy review rather than silently becoming ordinary application
logic.

`scratch_lifetime_overlay.pl` executes a generic 6502 fixture covering sequential
expressions, mutually exclusive branches, a loop, three repeated inline
expansions, and a nested inline expression. It requires all sequential inline
uses to share activation-owner lifetime groups, requires the nested expression
to retain deeper disjoint slots, and validates the result in `vcsc-sim`.

`vcs_poison_debug_score.pl` builds the installed adversarial score-profile
component, checks zero instance RAM, all intended hostile TIA writes, exactly
11 WSYNC stores, the red-background sentinel, prohibited frame/timer ownership,
and stable 262-line standalone scheduling.

`vcs_renderer_authoring_howto.pl` keeps the maintained renderer-authoring
procedure executable as documentation policy. It requires the HOWTO to retain
profile isolation, lifecycle and visible-handoff contracts, public/private state,
scheduler ownership, TIA/clobber and delayed-latch rules, hidden-stack accounting,
RAM/ROM and linker/page constraints, maintained source contracts, cycle/flag timing
rules, layered Stella regressions, public examples, and staged installation.

`vcs_visible_component_handoff.pl` locks the machine-readable draw-entry,
return, whole/partial-line, terminal-WSYNC, HMOVE-count, and successor-on-return-
line fields for all twelve maintained visible components. It cross-checks each
published HMOVE count against the actual draw body, requires the final WSYNC,
rejects scheduler/audio ownership, verifies the three-cycle bridge, requires every
production six-glyph component to clear hostile reflection in its preserved
eight-cycle setup slot, and requires the complete TIA ownership/exit-state table
in the installed conversion report.


`vcs_poison_player_color_handoff.pl` composes the poison debug score above
and below the 181-line player-color component and leaves the 192-line scoreless
component under hostile state from the previous overscan. It requires stable
262-line scheduling and the existing P0/P1/Ball register/color raster in all
three cases. The player-color 181/192 harnesses now add a full physical-scanline
object model: delayed P0/Ball transfers, immediate P1, forbidden missiles,
NUSIZ/CTRLPF widths, setup lines, every gameplay line, and terminal paths are
compared pixel by pixel. Official and unofficial 181-line score compositions
run the same model directly.

## Stella linker sidecars

`linker_stella_sidecars.pl` verifies that every successful link normally emits
same-stem `.map`, `.sym`, `.lst`, and DiStella `.cfg` files. It checks final ROM
and RAM symbols, DASM-compatible list rows, generated CODE/DATA ranges, custom
output names, per-sidecar disable switches, high-level driver passthrough, and
protection against overwriting a same-stem linker script. ROM-specific Stella
`.script` files remain user-owned and are intentionally not generated.

`linker_human_listing.pl` locks the human `.lst` contract. It verifies maintained
S26 source text is paired with final bytes and generated assembler, verifies C26
source filename/line/statement provenance survives compile/assemble/link, marks
compiler-generated code honestly, and checks a real F8SC `cartram` store/load
shows distinct final Superchip write/read aliases separated by `$80`.

## Mapper and banked-renderer certification

`vcs_fe.pl` certifies the FE/SCABS profile as a delayed stack-bus mapper rather
than a hotspot mapper. It builds and executes the public 8K diagnostic, requires
a direct top-level JSR into the `$D000` bank and an RTS return to `$F000`, checks
that the visible build stays on the stack-safe simple startup path, and rejects
nested cross-bank JSRs. A raw poisoned fixture changes the bank-1 copy of the
JSR target-high fetch byte, so it fails if `$01FE` switches immediately instead
of one bus cycle later. The same test requires high-confidence FE disassembly and
byte-exact round trip; the normal runner also forces Stella `-bs FE`;
`make stella-bank-test STELLA=/path/to/stella` reruns that certification and and grades the public green `pass` / `FE` frame.

`vcs_dpc.pl` certifies DPC as F8 program ROM plus two non-CPU-addressable
image regions rather than as a size-only mapper guess. It requires the exact
10,495-byte image, 2K display-data and 255-byte Poly8 `$data_only` placement,
rejects ordinary CPU references into those regions, executes the public
diagnostic in `vcsc-sim`, checks the full display checksum/wrap and 255-state RNG
cycle, and requires high-confidence byte-exact disassembly/reassembly. The normal runner uses
`--stella` and forces Stella `-bs DPC` and
grades the public green `PASS` / `DPC` frame.

`vcs_bankswitching_diagnostic.pl` also certifies the explicit-binding
F8SC/F6SC/F4SC profiles. It checks every allocatable bank region begins at
`$x100` with size `$0E00`, verifies the C26 profiles keep the RAM-port prefix out of ROM,
verifies exact images, map-reported startup records, hostile initial RAM, both
aliases, bank-switch persistence, poison-before-result, and reinitialization on
a reset which preserves RAM externally. The normal runner independently runs
the same SC lifecycle from every forced and randomized physical startup bank.
`VCSC_STELLA_FILTER` limits focused Stella reruns. The installation manifest
regression proves the Superchip profiles and examples are shipped; the source
E2E/Stella tests remain the exhaustive lifecycle authority, while
`make installcheck` runs representative staged 4K and F8 integration smokes.

`vcs_4ksc.pl` certifies the direct 4K Superchip profile, full 128-byte split-address RAM lifecycle, hostile-fill reset behavior, PASS/FAIL diagnostic, disassembler recognition, and exact round trip.

`vcs_standard_renderer_banked.pl` composes the maintained standard all-five
renderer with 4K, F8, F6, F4, and F8SC C26 profiles.  It locks bank-local hard
page objects, component-owned startup placement, one VBLANK-only bank1 hook,
per-bank ROM and replicated bridge costs, 37-cycle cross-bank calls, RIOT and
Superchip usage, 12 hardware-stack bytes, 20140-cycle frame length, exact raster
identity, mapper restoration, and the consolidated one-cartridge public example.

## Multisprite renderer certification

`vcs_multisprite_profiles.pl` locks the modern item-28 derivative. It requires
one `renderers/multisprite/multisprite.c26` source with compile-time
`lines:=192` and `lines:=181`, rejects unsupported heights, and preserves the
retained LAX/TXS/PHP path with a four-byte hidden-stack declaration. The public
192 interactive cartridge and both 181 score orders are built and measured; a
MOS6502/TIA oracle pins exact 262-line frames, all eight P0 rows, all 40 rows of
the five multiplexed P1 glyphs, colors, reposition phases, six playfield rows,
HMOVE schedule, score placement, and exhaustive legal X/Y frame timing. The
examples must provide a 145-byte `align(256)` graphics block at `$xx00`; glyphs
begin at offset 96 so every cycle-critical indexed fetch remains page-cross free.
Every profile additionally forces logical P1/P2 into the same vertical band for
six consecutive frames and requires the displayed winner to alternate every
frame, catching accidental loss of the faithful persistent flicker-sort order.
The test also pins the 86-byte renderer RAM contract for both profiles, the packed
full-range P1 positioner, 181 late-HMOVE P0 neutralization, and current ROM/RAM
accounting.

`vcs_multisprite_stella.pl` independently grades actual pinned-palette Stella pixels rather
than inferring X from RESP/HMP write cycles and is part of normal e2e. Run
`make stella-multisprite-test STELLA=/path/to/stella` for a focused rerun. It locks all five multiplexed rank
phases at representative edge/interior X coordinates, natural X=159 wrap/clipping,
the P1 top edge, 181 P0 sort invariance, and the P0 Y=0 broad-stripe regression.


## Additional compiler coverage

`fixed_large_offset_codegen_test.c26` locks the fixed-address audit past the old
8-bit-offset boundary: an automatic byte at offset 299 must use direct
`symbol + 299` addressing rather than materializing a pointer or consuming Y.

## PAL/SECAM 50 Hz coverage

`vcs_frame_50hz_scheduler.pl` locks the shared PAL/SECAM scheduler deadlines,
phase boundaries, 312-line VSYNC periods, and diagnostics.
`vcs_frame_50hz_interactive.pl` builds the complete PAL/SECAM native-228
renderer matrix (`all_five`, `player_color`, `all_five_unofficial`, and
`multisprite`) with inactive RIOT controls and proves that renderer output begins
on the first visible scanline, remains active through the 228th, and enters
overscan at the calibrated boundary; this avoids the false-reset behavior produced by
zero-initialized console-switch inputs. `vcs_all_five_228.pl` locks the
`lines:=228` renderer profile, 60-byte/15-packed-row geometry, full `0..113`
object-Y range, first/last-field edge behavior, and the absence of synthetic
visible borders. `vcs_video_standard_228_matrix.pl` locks one native PAL and one native SECAM
example for every line-parameterized renderer that advertises a 228 profile.
`vcs_video_standard_portability.pl` locks the scheduler-neutral component
classification in `libraries/vcs/VIDEO_STANDARDS.md`. PAL/SECAM RGB compile
and E2E tests lock the reference palettes, while the sound compile tests lock
the 50 Hz cadence/control aliases. `vcs_frame_50hz_stella.pl` is required normal-e2e
coverage and independently certifies the forced PAL/SECAM Stella viewport.
`vcs_video_standard_examples_stella.pl` is the required normal-e2e Stella companion for the
complete PAL/SECAM native-228 renderer matrix and verifies every forced-format
viewport; the all-five pair additionally retains the independent PF phase oracle.
