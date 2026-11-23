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
  the source show steady alternating green and blue move-accent louvre rows,
  rather than flashing between those colors. The cursor
  carries the selected glyph: green for legal destinations, red for illegal ones,
  without flashing. An empty idle cursor retains its amber X.
- Game Reset alternates between the standard opening and an otherwise empty
  board with White on e7 and Black on e2, plus opposing knights on d8 and d1
  for capture-promotion testing. Holding RESET counts as one press.
  Selection, accents and move history clear; the viewpoint is preserved.
  This promotion fixture remains manual: no turns or computer moves interfere
  with interface testing. Reset again restores the normal White-first game.
- COLOR puts White at the bottom; B&W puts Black at the bottom. The bottom
  color is player-owned; the computer plays the other color. White moves first,
  so the computer opens when B&W selects Black. Coordinates reverse and move
  marks stay. Changing sides cancels a pending selection/computer search without
  changing whose turn it is.
- Successful moves alternate turns. Cancellation and rejected moves do not.
  The computer chooses the first fully legal move in board order, thinking
  across frames; it automatically promotes to a Queen. It is a functional
  opponent, not yet a strategically strong one. Input is ignored while it thinks.
- The beige background cycles `$F8 → $FA → $F0 → $F2 → $F4 → $F6`
  (16 frames per color) while the rules engine is working
  (computer thinking or checking whether the next player has a legal move).
  It returns to the normal beige when work finishes.
- Checkmate turns the defeated king **90 degrees sideways and red**. Stalemate
  leaves that side's king upright and amber. Neither result accepts more moves;
  Game Reset remains available, and changing viewpoints preserves the result.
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
- Text announcements, repetition/fifty-move draws, and strategic search are not
  implemented yet.

The selected source flashes intentionally between blue and green. Movement blips, rising
selection/falling placement sweeps, rejection buzzes, and neutral cancellation
clicks use TIA channel 0. Every successful move, including a computer move,
relocates the cursor to that piece's former square; no source stipple remains.
The destination-piece accent lasts until the next successful move.
Checkmate plays a rising eight-note fanfare; stalemate plays two falling
wah-wah phrases. Each result tune plays once for about two seconds, then goes
silent. Reset stops the tune; changing viewpoints does not restart it.

## Display

The reflected playfield draws beige BK `$F8` / dark-green PF `$D4` squares,
with a light lower-right square. Board cells are 16 pixels × 20 scanlines:
one blank padding line, nine two-line glyph louvres, and one trailing
checkerboard-transition line. Every frame contains the complete board; the
native frame period is 262 scanlines, including startup, moves and view changes.

Each of the nine louvre rows in every square has its own immediate color
operand in the RAM kernel, including file d. This supports multicolored pieces
or animated color bands without changing visible scanline timing. The current
renderer writes the same piece/status color to all nine rows except for the
selected source's alternating green/blue stripes.
White/Black pieces normally use `$0E` /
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
- `computer.c26`: sliced legal-move/status search, mate/stalemate classification,
  turn handoff and source-cursor relocation. Both human and computer turns are checked.
- `renderer.c26`: initialization, atomic square patching, flips, and raster.
- `make_kernel.pl`: generates the independent 76-cycle scanline templates.
- `build.pl`: generates the kernel/loading data and links twice to resolve the
  template's fixed-ROM return bytes, asserting that the address remains stable.
- `make_splash.pl` / `make_wait.pl`: accepted splash and wait-screen data.

### Editing artwork

Bitmap rows use `0b.X....X.` notation: `X` is ink, `.` is transparent, and
rows run top to bottom, one per line. Glyph headers identify each piece,
coordinate, and cursor. Colors are separate from artwork.

Edit `ui_art` in `chess.c26` once. Its `bank0 bank5` declaration asks the compiler
to replicate identical local copies for view rebuilding and live patches; each
bank's references resolve locally. The X is glyph 7. The sideways king is `ui_fallen_king`
in `renderer.c26`. These rows are drawn as two-line louvres.

Edit splash artwork in `splash.png` and its caption in `make_splash.pl`;
`make` regenerates the readable `splash.c26` strips. `make_wait.pl` likewise
keeps generated wait-screen rows in visual binary notation.

Move commits run in VBLANK; extra rook/capture-square redraws drain before
another move is accepted. Castling rights use the saved joystick's unused low
nibble. En passant history shares a byte with pending special-square redraws.
RIOT usage is 123/128 bytes, including 22 hardware-stack bytes. Computer
candidate state reuses controller scratch; rendering RAM is unchanged.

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
perl test/vcs_chess_computer.pl . NEW_COMPUTER_TEST_DIRECTORY
perl test/vcs_chess_glyph_colors.pl . NEW_DIAGNOSTIC_DIRECTORY
```

See [the chess test notes](../../../test/chess/README.md) for migrated coverage
and [the glyph diagnostic](../../../test/chess/GLYPH_COLORS.md).
