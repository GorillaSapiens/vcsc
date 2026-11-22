```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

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
- Independent host rules model (`rules_oracle.hpp`), comparing 40,960 candidate
  moves against ROM execution, read-only validation, and bounded work slices.
- Special-move real-input cases: both castles/colors, moved-and-returned kings
  and rooks, captured-rook rights, both en passant directions/colors, actual
  double-step opportunities, expiry, rejection/cancellation, flips, and all
  extra-square redraws.
- Thirty native cases: both initial views, ordinary move, flip round trip,
  simultaneous accents in both views, and eight special-move fixtures. Each
  checks 86,400 exact board/label pixels across three captured images. RESET
  fixtures check the promotion setup (two pawns and opposing capture targets)
  and a reset round trip in both viewpoints.
  Eight promotion fixtures verify exact green Queen/Rook/Bishop/Knight previews
  in both viewpoints. CPU input checks cover forward and both capture directions,
  all committed choices, wraparound, held Up, source cancellation, flips, prior
  source stipple, and the kingless RESET position.
  All six piece types in both colors are checked through hover, selection,
  both flash phases, carried-cursor movement and cancellation: owned hover and
  carried glyphs are solid; the selected source alternates blue/green.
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
