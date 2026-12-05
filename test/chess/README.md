```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

# Chess verification

`test/vcs_chess_ui.pl` builds the production `examples/06_games/chess/` example.
`build_ui.pl` adds test controls/board fixtures and enables manual rules-analysis
mode, so historical cases can exercise either side without a computer reply.
`test/vcs_chess_computer.pl` separately builds the unmodified production ROM,
checks both starting viewpoints with real CPU input, and captures exact native
pixels/timing including the computer's White opening. No experimental renderer or timing-probe code is
needed. All captures are bounded and use installed Stella, not a modified emulator.

Scripted move, special-move and promotion fixtures prepare their controls after
drawing, immediately before the ordinary input worker. They reuse the now-dead
`requested_view` byte (resampled next frame), avoiding input-helper growth in
the production ROM's tightly packed bank 3. Joystick bits retain their normal
high-nibble encoding; active-low Fire uses bit 0 of the cache. Special-move
fixtures leave joystick reads on the physical port. The saturating script clock,
input events and turn gating are unchanged. Scripted native captures omit
the audio worker (sound remains covered by the unmodified-ROM CPU gate), freeing
space for their single bank-0 input helper without moving turn/raster code. The synthetic
viewpoint-switch fixture places its expanded switch sampler in bank 6's reclaimed
audio space, leaving the opening cache's fixed-ROM budget untouched. These are
fixture-only changes, not changes to the playable ROM.
Accent, special-move and promotion fixtures replace initial board data and
controller constants rather than inlining setup loops into the startup bank.
Initially selected fixtures explicitly queue their source redraw, just as a
real pickup does; origins away from the destination cursor no longer animate.
RESET fixtures keep SELECT released and reuse the RESET-held bit sampled by
`poll_reset` when checking the level-input guard, avoiding redundant bank calls.
`script_cpu.cpp` independently checks all 65,536 clock/turn combinations for the
move/special-move modes and all 65,536 values of the promotion clock, including
saturation, exact button/direction values, and preservation
of the board, history and suspended scratch. The normal production-ROM CPU gates
continue to exercise the real hardware input paths.
The complete UI suite has a 40-minute overall budget for its fixture
builds and exhaustive checks; per-capture time/byte limits remain unchanged.

## Retained coverage

- Terminal redraws retain the final move's origin cross and both mover-specific
  blue shades. Real human moves create mate and bishop stalemate; independent
  cartridge-RAM checks cover both viewpoints and rebuilding the opposite view.
  Native `TEST_END_ORIGIN` fixtures independently check exact final-origin and
  destination pixels for mate and stalemate while retaining 262-line timing.

- A root-only 16-centipawn preference discourages immediately undoing the last
  committed computer move. Independent CPU tests cover both color histories,
  reset, ordinary moves, signed penalties, deeper-ply exclusion and exact mate
  scores. The full-board Level 2 e4/Nf6, Qf3 fixture must complete a rated pass
  without unnecessarily undeveloping the pawn-defended knight. Capture analysis
  includes a recapture even on the first iteration; the independent recursive
  oracle applies the root history preference separately from positional scoring.

- A human commit holds the fully redrawn board for fifteen frames before search
  entry. The timed CPU witness checks ordinary/queued/special redraw gating and
  an exact saturating countdown separate from the search clock. Production input
  tests observe actual search-entry frame numbers and forbid a thinking screen
  while the pause is active; both viewpoints retain native video checks.

- The production gameplay witness defends a full-board Scholar's Mate threat
  after e4/e5, Qf3/Nc6, Bc4, plus its color-swapped rotation. Level 1 must finish
  a rated iteration within its real 900-frame search budget and leave no mating
  reply. This tests an actual threat fixture, not an exact reconstruction of a
  reported game. Both viewing orientations use the same independent rules oracle.
  Timed CPU coverage exhaustively checks geometric generation, compares outward
  attack probes at edge/center king squares with friendly/enemy blockers, and
  separately preserves legal occupancy-filter candidates across colors, slot
  parity, promotions, en passant and capture-only quiescence.

- Ordinary empty glyphs retain progress-bar blue `$88` in every louvre, while
  black pieces remain black and cursor/history/status colors keep their normal
  overrides. The CPU oracle checks the actual opening bar's COLUPF value as well
  as empty-square operands; a blank bitmap still contributes no visible pixels.

- `test/vcs_chess_tia.pl` runs the exact native pixel/timing oracle under Stella's
  `pesco` delayed-playfield profile: both viewpoints, independent louvre colors
  in both viewpoints, and d2–d3 followed by Nb8–c6. The reply catches a late
  h-file color transition from empty d2's black ink to h2's white pawn. The
  rescheduled kernel writes odd-line PF0 at cycle 65 and h's color at 68;
  all RESP phases, 76-cycle lines and inline RAM-bank switches are retained.
  Rank digits move four pixels left (x10–12 rather than x14–16), allowing
  their color to be reused before the bitmap without changing their shapes
  or any board/piece coordinates. The oracle expects that exact layout, with
  no pixel exemptions or relaxed tolerances. `TEST_TIA_TYPE` selects a profile
  for `build_ui.pl` / `check_ui.pl`; the default is explicitly `standard`.
  Emulator profiles do not replace physical-console verification.

- Source cursors use the last mover's blue highlight in both viewpoints, while
   ordinary empty cursors use the same red as invalid destinations. The CPU pixel/color oracle covers returning
  to the source, leaving it again, and the no-history sentinel at square 63;
  native move/special-move captures check both blue shades too.

- `test/vcs_chess_random.pl` checks the production level-zero sampler over its
  full 65,535-state LFSR period and every source/destination pair's equal mapping
  multiplicity. Hundreds of seeded searches cover early legal exits, bounded
  exhaustive fallback, pinned-piece rejection, castling/en-passant/promotion,
  mate/stalemate, exact board/history preservation and bounded VBLANK slices.

- `test/vcs_chess_temp_paths.pl` uses a compiler probe to require caller-selected
  `TMPDIR` paths (including spaces) and cleanup after successful and failed builds.
  This covers the standalone builder used by both `make` and the chess tests,
  including in-place builds in a copied source tree: generated includes must stay
  in caller-owned temporary storage and no copied source may change, on success
  or failure. The builder compiles once; symbolic fixed-window relocations need
  no address-fixup pass. The generic example smoke gate compiles chess directly
  and applies its usual size, signature, round-trip and visible-boundary checks.

- The shared CPU bus oracle rejects production RAM selections outside banks 0–9
  and writes outside the packed rendering/search/cache allocation map.
  `ram_layout.hpp` independently computes the nine single-bank rank addresses,
  with a compile-time assertion that work storage never overlaps rendering code.
  The gameplay oracle additionally forbids search/cache writes into rendering
  code and validates every speculative tree edge against independent chess rules.
  `test/vcs_chess_ram_symbols.pl` independently expands the canonical assembler
  equates and requires byte-identical symbolic/literal production builds. It
  checks all ten linker allocations, the relocated bank table and its hard
  page-containment contract, and the RIOT/stack budget. The native gates also
  exercise SAX, double-write sprite strobes and the two PHA padding instructions.
  The final JMP stays inside the RAM window; an RTS at $13FF would fetch the
  cartridge write port during its dummy read and corrupt the next frame.
  `test/vcs_chess_kernel_mnemonics.pl` compares the entire 16 KiB ROM against
  an independently frozen pre-cleanup byte stream. Example instructions must
  remain named mnemonics, with explicit `-Wa,--illegals` opt-in for SAX; raw
  instruction bytes exist only in that test oracle. Runtime opcode patch data
  in the renderer uses named constants rather than unexplained decimal values.

- `test/vcs_chess_navigation.pl` checks graph-table regeneration and compares
  393,216 production-ROM transitions against a host parser of the approved DOT
  files: every piece, origin, cursor, cardinal/diagonal input and viewpoint,
   including knight/bishop cardinal intermediate squares and off-board no-ops.
   Another 512 idle steps verify axis wrapping. Independent
   coordinate checks require queen diagonals to step inward/outward along the
   same ray, including d1/g4 → f3 on either Down or Left. Navigation preserves the
   logical board/selection and stay within 1,100 CPU cycles. The focused
    `ui_cpu.cpp --bishop-only` integration witness exercises real joystick/Fire
    input in both views: knight/bishop cardinal staging, illegal intermediate-drop
    rejection, both L-shaped knight entry paths, perpendicular entry onto a bishop
    diagonal, ray travel, boundary buzz and cancellation.
   `--selection-only` checks both blink phases for every piece and viewpoint:
   idle X/normal-player piece, occupied-origin blue X/whole green piece,
   solid blue origin X while the destination is elsewhere, steady
   legal/illegal carried glyphs, unchanged neighboring squares and cancellation.
   A post-move witness verifies initial blue origin ink, departure retiring the
   destination accent, and unselectable red cursor ink on returning to the empty origin.
   Input witnesses find
  paths through those graphs rather than assuming square-by-square dragging;
  on-graph illegal destinations still exercise red cursors and rejected Fire.

- `test/vcs_chess_louvre_colors.pl` exercises the production RAM kernel with
  nine different row colors inside every square, including file d. Test-only
  filled bars expose every louvre row. They are prepared before the fixed-bank
  RAM-port writer, avoiding extra per-row glyph logic in that crowded bank;
  the diagnostic color store uses compact register-only guards. An independent
  native pixel oracle checks
  the hue of each row, both viewpoints and flip rebuilds, plus 262-line timing.
  Run `perl test/vcs_chess_louvre_colors.pl . "$HOME/chess-louvre-tests"` with a
  fresh output directory. Each case contains a standalone preview `vcs_chess.3e.bin`.
  File d now uses a patched immediate LDY plus NOP (four cycles, three bytes),
  rather than a four-cycle absolute read shared within each half-square.
- Artwork source audit: one visual bitmap row per line and a single `bank0 bank5`
  declaration for piece/cursor artwork. Every UI/native build also checks that
  the ROM contains identical physical `ui_art` copies in both
  reader banks.

- Production turns/computer:
  The runner divides this coverage into production, human-move and terminal
  groups (`vcs_chess_computer.pl`, `vcs_chess_computer_human.test`, and
  `vcs_chess_computer_terminal.test`). They use separate temporary directories
  and may run concurrently, rather than sharing one serial 20-minute deadline.
  No cases are dropped. Running `vcs_chess_computer.pl REPO OUT` without a group
  still executes everything. Stage start/completion timings go to stderr so a
  timeout's retained diagnostics identify the active build/check. Each group
  reuses its host oracle/checker executables across native fixtures, but every
  fixture still runs its independent CPU, pixel and frame-timing checks.

  White-first starts in both viewpoints, three full
  human/computer turns per side against an independent recursive minimax oracle,
  cancellation, rejection, ownership, source-cursor relocation, automatic promotion,
  en passant, no-legal-move positions, busy input, viewpoint/reset interruption
  and opening-only Reset with retained difficulty. No assertion uses the computer's own move
  generator as its expected result.
  The host oracle makes complete board copies and independently computes material,
  development, pawn progress and capture/evasion quiescence, rather than following
  ROM state transitions. Completed depth selects the reference search; depth zero
  denotes the independently enumerated first-legal deadline fallback. Tactical
  cases win an undefended queen, reject a queen-for-pawn recapture trap, and
  find mate in one, all for both colors. Every thinking-frame boundary checks
  unchanged root board and restored history; cached child boards, castling rights and
  en-passant history are compared with independent move application. Castling,
  en passant and promotion are exercised inside speculative search too.
  Reset and view changes also interrupt a suspended child king-safety scan.
  The bus oracle rejects every CPU write to gameplay's 32 RIOT bytes while
  searching, not merely changes visible at frame boundaries. Search children
  must match an exact parent copy before make, then an independently applied
  legal move afterward. Direct evaluator fixtures put their position only in
  search RAM and leave a different gameplay position intact.
  `mobility_cpu.cpp` forces a checked human position in both viewpoints: cursor
  all cached source colors must match the independent rules oracle, then cursor
  movement must respond within two frames after turn-entry precomputation,
  Fire must select the king, a destination that leaves it in check must remain
  illegal, and invalidating the cache must trigger a bounded rebuild. All
  intervening board/thinking frames remain stable and gameplay RAM stays unchanged.
  `ui_cpu.cpp --hover-cache-only` also revisits an immobile queen three times in
  both checked viewpoints, requires bounded highlight updates and verifies that
  hover makes zero calls to the legal-move validator.
  `ui_cpu.cpp --joystick-only` sweeps 200 short presses across all four directions,
  both viewpoints and five redraw phases on the normal cached-input path. Every
  press must move exactly one square; held input must retain the 20-frame initial
  and eight-frame repeat minimums, and releasing it must stop further movement.
  Native opening captures require a single uninterrupted thinking span across
  the computer move and human-response cache, with the same 60-frame color clock.
  `native_search_cpu.cpp` certifies a scripted fixture's completed search depth
  and independently checks its chosen move. Native expected pixels still come
  from the host rules/search oracle, now at that completed depth rather than
  assuming that every difficulty means a fixed ply count.
  It also verifies the supplied check glyph's red marker/player-colored body
  and removal of the marker when check ends without moving the king. Terminal
  fixtures check the supplied mate/stalemate glyphs and split ink in both views.
  Levels 3–6 enter a deeper suspended child scan; Select cancels those live scans,
  wraps 6 to 0, preserves the position and debounces a held switch. Sparse
  positions exercise time-budgeted Level 3/4 searches; Level 0 moves are independently
  checked for legality on both sides. Direct sliced-evaluator witnesses compare
  material/development/check scores with independent geometry for either
  color. Select cycles every level and updates its permanent corner; terminal
  selections preserve the defeated king and one-shot result tune.
  `vcs_chess_timed_search.pl` additionally checks every tick of all six budgets,
  clock gating and saturation, exhaustive geometry for both colors and ply
  parities, completed-iteration equivalence, an interrupted speculative subtree,
  pre-first-iteration fallback and entry-level rejection of a poisoned pawn.
  Development evaluation witnesses compare home-piece development, repeated
  knight moves, second-knight development, early queen activity and castled
  king placement against the independent host scorer. A full-board Scholar's
  Mate threat is also checked in the production frame loop: unlike sparse
  puzzles, it requires a completed rated pass within Level 1's time budget.
  `level_cpu.cpp` independently cycles all seven levels in both viewpoints,
  checking one corner write per change, the supplied nine-row artwork, `$88`
  ink, unchanged board/file-label/kernel bytes, stable CPU frame periods, and
  no wait-screen refresh. A view change interrupts a prepared corner glyph;
  the resulting footer RAM must match a fresh full-board rebuild byte for byte.
  Native level fixtures check all seven corner glyphs in both viewpoints.
  A production Reset/select/carry/flip witness checks that cancelling selection
  on a viewpoint change preserves the entire logical board and source artwork.
  Human castles on both sides and en passant in both directions must drain
  extra-square redraws after handing off the turn, receive a computer reply,
  and retain responsive input. CPU checks inspect actual rook/victim raster
  bytes; four native cases capture human castles and the computer's reply.
  Both human and computer terminal positions are compared with an independent
  attack oracle: mate versus stalemate, both colors, a real mating input move,
  rotated/upright king raster bytes and status colors, stable terminal frames,
  ignored move input, view changes and RESET. Eight native terminal cases check
  the exact sideways red king or upright amber king. All fifteen production
   native cases verify solid thinking screens and restored beige. The CPU
   gate checks every graphics enable/delay register is cleared, the exact LFSR
   color and 60-frame cadence, and unchanged normal-board raster timing.
   Native raw frames check full-width uniform color, slow updates, restored
   green squares/artwork and exactly 262 lines through both transitions. The
   instruction-granularity CPU timer model expects 266 raw lines for the solid
   path and 264 for the board; native timing remains authoritative at 262 for
   both, with no relaxed transition checks. Terminal audio checks every note,
   envelope and gap of the mate
  fanfare and stalemate wah-wah, exactly 128 frames once, then silence; flips do
  not restart the score. Source-square raster checks ensure no old stipple or
  parked cursor remains after relocation.
  Native search captures use explicit 2,000/20,000/40,000-frame targets, bounded
  to 180 seconds and 2 GiB per capture via the RawStream adapter's validated
  timeout/byte-limit overrides; other tests retain the 60-second/512-MiB defaults.
  Only the final three PNGs are decoded, while all frame periods are checked.

- Independent 6507/3E bus model (`machine.hpp`) and real-input CPU oracle
  (`ui_cpu.cpp`), including page-crossing RAM-port corruption guards.
- All live glyph/color operands, neighboring-square colors, both flash phases,
  every same-rank source/destination file pair, both colors and both viewpoints.
- Exact audio sweeps/click/buzz, buffered controls, clamping, moves and captures.
  Opening regressions compare all 64 compiled source colors and all 20 legal
  opening moves with the independent rules oracle, and require no thinking,
  mobility exchanges or status scans for White startup and Reset. Black startup
  must still scan the computer's resulting position. Native captures require
  zero White opening spans, one Black opening span, and one White move/reply span.
  `vcs_chess_opening.pl` checks generated-file freshness and rejects use of the
  opening certificate for custom boards or manual fixtures.
  The audio-only CPU gate holds search, commit, handoff and response-cache phases
  longer than a complete cue, requiring silence and an unchanged sound counter.
  Only after readiness may the full 24-frame placement sweep or 31-frame check
  buzz play, with its original pitches. Production gameplay also rejects audible
  volume writes during thinking; terminal tunes retain their separate coverage.
- Independent host rules model (`rules_oracle.hpp`), comparing 40,960 candidate
  moves against ROM execution, read-only validation, and bounded work slices.
- Special-move real-input cases: both castles/colors, moved-and-returned kings
  and rooks, captured-rook rights, both en passant directions/colors, actual
  double-step opportunities, expiry, rejection/cancellation, flips, and all
  extra-square redraws.
- Native UI cases cover both initial views, ordinary move, flip round trip,
  simultaneous accents in both views, and eight special-move fixtures. Each
  checks 86,400 exact board/label pixels across three captured images. RESET
   fixtures check the standard opening and repeated Reset in both viewpoints.
   Fourteen additional corner captures check exact Level 0–6 glyphs, per-louvre
   blue ink and screen-space readability in both viewpoints, without freezing
   or extending any production timer.
  Eight promotion fixtures verify exact green Queen/Rook/Bishop/Knight previews
  in both viewpoints. CPU input checks cover forward and both capture directions,
  all committed choices, wraparound, held Up, source cancellation, flips, prior
   move metadata, and isolated promotion test positions.
  All six piece types in both colors are checked through hover, selection,
   both flash phases, carried-cursor movement and cancellation: idle hover
   alternates an X with the normal player-colored piece; the selected source
   alternates a blue X with a whole green piece while the cursor is on it, then
   stays a solid blue X while the cursor is away. Carried glyphs remain solid,
   with no alternating-row stripes on the source.
  Four native hover cases distinguish movable knights from blocked bishops in
  both views. CPU checks compare hover availability against a full independent
  legal-move search and cover every opening back-rank piece/pawn, blocked Fire
  selection and pinned knights with no king-safe destination.
- Every startup frame's PNG-derived splash artwork, hand-written LOADING
  caption, and exact monotonic 16-cell bar. Source-to-strip regeneration is
  checked too. Native timestamps require 262 lines through startup/handoff,
  moves and flips; CPU bus-model periods are independently calibrated.
- The separate 81-glyph/color diagnostic retains distinct glyphs/colors,
  high/low-edge bitmap patterns, margin/footer positioning, background invariance,
  steady captures and native frame timing. See [GLYPH_COLORS.md](GLYPH_COLORS.md).

The old 8K renderer, shared-register UI, alternative HMOVE schedules and RESP
copy-count sweeps have been retired. Their useful pixel/color/position/startup
and timing invariants are checked against the accepted renderer instead of
keeping obsolete implementations alive. The sweep winners themselves are
historical measurements, not requirements of the current kernel.
