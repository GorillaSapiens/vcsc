# Chess verification

`test/vcs_chess_ui.pl` builds the production `examples/06_games/chess/` example.
`build_ui.pl` adds only test controls/board fixtures; the normal case uses the
unmodified production build. No experimental renderer or timing-probe code is
needed. All captures are bounded and use installed Stella, not a modified emulator.

## Retained coverage

- Independent 6507/3E bus model (`machine.hpp`) and real-input CPU oracle
  (`ui_cpu.cpp`), including page-crossing RAM-port corruption guards.
- All live glyph/color operands, neighboring-square colors, both flash phases,
  every same-rank source/destination file pair, both colors and both viewpoints.
- Exact audio sweeps/click/buzz, buffered controls, clamping, moves and captures.
- Independent host rules model (`rules_oracle.hpp`), comparing 35,776 candidate
  moves against ROM execution, read-only validation, and bounded work slices.
- Special-move real-input cases: both castles/colors, moved-and-returned kings
  and rooks, captured-rook rights, both en passant directions/colors, actual
  double-step opportunities, expiry, rejection/cancellation, flips, and all
  extra-square redraws.
- Fourteen native cases: both initial views, ordinary move, flip round trip,
  simultaneous accents in both views, and eight special-move fixtures. Each
  checks 86,400 exact board/label pixels across three captured images.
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
