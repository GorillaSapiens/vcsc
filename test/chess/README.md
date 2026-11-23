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

## Retained coverage

- `test/vcs_chess_louvre_colors.pl` exercises the production RAM kernel with
  nine different row colors inside every square, including file d. Test-only
  filled bars expose every louvre row. An independent native pixel oracle checks
  the hue of each row, both viewpoints and flip rebuilds, plus 262-line timing.
  Run `perl test/vcs_chess_louvre_colors.pl . "$HOME/chess-louvre-tests"` with a
  fresh output directory. Each case contains a standalone preview `chess.bin`.
  File d now uses a patched immediate LDY plus NOP (four cycles, three bytes),
  rather than a four-cycle absolute read shared within each half-square.
- Artwork source audit: one visual bitmap row per line and a single `bank0 bank5`
  declaration for piece/cursor artwork. Every UI/native build also checks that
  the ROM contains identical physical `ui_art` and `ui_art_base` copies in both
  reader banks.

- Production turns/computer: White-first starts in both viewpoints, three full
  human/computer turns per side against an independent first-legal-move oracle,
  cancellation, rejection, ownership, source-cursor relocation, automatic promotion,
  en passant, no-legal-move positions, busy input, viewpoint/reset interruption
  and the manual promotion sandbox. No assertion uses the computer's own move
  generator as its expected result.
  Human castles on both sides and en passant in both directions must drain
  extra-square redraws after handing off the turn, receive a computer reply,
  and retain responsive input. CPU checks inspect actual rook/victim raster
  bytes; four native cases capture human castles and the computer's reply.
  Both human and computer terminal positions are compared with an independent
  attack oracle: mate versus stalemate, both colors, a real mating input move,
  rotated/upright king raster bytes and status colors, stable terminal frames,
  ignored move input, view changes and RESET. Eight native terminal cases check
  the exact sideways red king or upright amber king. All fifteen production
  native cases verify the thinking background and restored beige. The CPU gate
  exercises 256 thinking steps: F8, FA, F0, F2, F4, F6, 16 frames per color,
  with multiple 96-frame wraps and F8 restoration outside thinking mode. FC/FE
  are excluded. Terminal audio checks every note, envelope and gap of the mate
  fanfare and stalemate wah-wah, exactly 128 frames once, then silence; flips do
  not restart the score. Source-square raster checks ensure no old stipple or
  parked cursor remains after relocation.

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
  move metadata, and the kingless RESET position.
  All six piece types in both colors are checked through hover, selection,
  both flash phases, carried-cursor movement and cancellation: owned hover and
  carried glyphs are solid; the selected source has steady alternating green/blue
  louvre rows, verified across both flash phases and after viewpoint changes.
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
