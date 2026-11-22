```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

# Chess

<!-- This file is covered under CC0-1.0. See examples/LICENSE.txt. -->

Build with `make`; run with `make play` (Stella, classic **3E**, **16K ROM**).
No experimental build flags are needed.

## Controls and rules

- Left joystick moves the cursor; Fire selects, places, or cancels on the source.
  Hovering over an owned piece with at least one legal move shows its solid green
  glyph. Blocked pieces (including pieces pinned with no king-safe move) retain
  the flashing red X and cannot be selected. Selection makes
  the source alternate between green and its blue move-accent color. The cursor
  carries the selected glyph: green for legal destinations, red for illegal ones,
  without flashing. An empty idle cursor retains its amber X.
- Game Reset alternates between the standard opening and an otherwise empty
  board with White on e7 and Black on e2, plus opposing knights on d8 and d1
  for capture-promotion testing. Holding RESET counts as one press.
  Selection, accents and move history clear; the viewpoint is preserved.
- COLOR puts White at the bottom; B&W puts Black at the bottom. The bottom
  color is player-owned. Coordinates reverse; logical selection and move marks stay.
- Ordinary moves, blocked paths, captures, and king safety are enforced.
- Castle by moving the king two squares. King/rook history, empty paths, and
  attacks on the original, transit, and final king squares are checked.
- En passant is available immediately after an opposing pawn's double step.
  Another successful move expires it; cancellation, rejection, and flips do not.
  Removing the captured pawn is included in the king-safety calculation.
- A legal pawn destination on the far rank previews a green Queen, including
  captures. Further Up presses cycle Queen → Rook → Bishop → Knight → Queen;
  Fire commits the choice. Returning to the source shows the pawn; Fire there
  cancels. Holding Up does not advance through multiple choices.
- Alternating turns and computer AI are not implemented yet.

The selected source flashes intentionally between blue and green. Movement blips, rising
selection/falling placement sweeps, rejection buzzes, and neutral cancellation
clicks use TIA channel 0. A successful move leaves an alternating source stipple
and a destination-piece accent until the next successful move.

## Display

The reflected playfield draws beige BK `$F8` / dark-green PF `$D4` squares,
with a light lower-right square. Board cells are 16 pixels × 20 scanlines:
one blank padding line, nine two-line glyph louvres, and one trailing
checkerboard-transition line. Every frame contains the complete board; the
native frame period is 262 scanlines, including startup, moves and view changes.

Each square has its own color operand. White/Black pieces normally use `$0E` /
`$00`; last-move accents use `$8E` / `$80`. Rank/file labels use PF `$D4`.
An idle empty-square X uses `$22`; illegal/legal carried-piece colors are
Tanks red `$46` / green `$C6`. Cursor color overrides only its own square.

The supplied `splash.png` is preserved. A monotonic 16-cell progress bar tracks
bounded initialization work, with the accepted LOADING caption underneath.
View changes rebuild glyphs/colors behind the PLEASE WAIT screen without
recopying the executable templates.

## Source and build

- `chess.c26`: board, artwork/coordinate tables, splash, and view handling.
- `ui.c26`: input, sound, selection and successful-move commit.
- `rules.c26`: bounded legality scan and virtual special-move board overlays.
- `renderer.c26`: initialization, atomic square patching, flips, and raster.
- `make_kernel.pl`: generates the independent 76-cycle scanline templates.
- `build.pl`: generates the kernel/loading data and links twice to resolve the
  template's fixed-ROM return bytes, asserting that the address remains stable.
- `make_splash.pl` / `make_wait.pl`: accepted splash and wait-screen data.

Move commits run in VBLANK; extra rook/capture-square redraws drain before
another move is accepted. Castling rights use the saved joystick's unused low
nibble. En passant history shares a byte with pending special-square redraws.
RIOT usage is 127/128 bytes, including 22 hardware-stack bytes.

For an out-of-tree build from the repository root:

```sh
perl examples/06_games/chess/build.pl "$HOME/chess-build"
stella -bs 3E -dev.tv.jitter 0 "$HOME/chess-build/chess.bin"
```

`VCSC` and `VCS_DIR` select a different compiler and VCS library directory.
The build has no dependency on `test/` or `experiments/`.

## Verification

From the repository root:

```sh
perl test/vcs_chess_ui.pl . NEW_TEST_DIRECTORY
perl test/vcs_chess_glyph_colors.pl . NEW_DIAGNOSTIC_DIRECTORY
```

See [the chess test notes](../../../test/chess/README.md) for migrated coverage
and [the glyph diagnostic](../../../test/chess/GLYPH_COLORS.md).
