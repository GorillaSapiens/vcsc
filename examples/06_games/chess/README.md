```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

# Chess

<!-- This file is covered under CC0-1.0. See examples/LICENSE.txt. -->

Build `vcs_chess.3e.bin` with `make`; run with `make play` (Stella, classic **3E**, **16K ROM**).
No experimental build flags are needed.
Build scratch files use the caller's `TMPDIR`, or the platform's default temporary
directory, and are cleaned up on success or failure. No user-specific path is required.

## Controls and rules

- Left joystick moves the idle cursor one square at a time, wrapping top/bottom
  and left/right edges in either viewpoint. Fire selects,
  places, or cancels on the source. Once selected, joystick presses
  navigate a piece-specific graph of possible destinations, not intervening
   board squares. Knights first step to an adjacent cardinal square, then a
   perpendicular press jumps to the corresponding L-shaped landing square;
   pawn Left/Right
  chooses diagonal captures. Rook perpendicular presses jump to the first square
  on the requested ray. Bishops leave the origin through an adjacent cardinal
  square, then a perpendicular press joins a diagonal (for example, Up then
  Right). The intermediate square is illegal: the cursor is red and Fire rejects
  the move. On a diagonal, either outward cardinal component advances along the
  ray, and either inward component retreats. Queen cardinal rays can branch onto
  diagonals; once diagonal, inward/outward components likewise follow that ray.
  No piece requires diagonal joystick input; combined inputs use cardinal priority
  Up, Down, Left, Right.
  A fresh direction press moves immediately. Holding it waits 20 video frames
  (about a third of a second) before repeating, then allows at most one step per
  eight frames. Redraw completion never shortens this delay; release stops repeat.
  Fire on an opponent's piece or a piece with no legal moves gives a rejection
  buzz without selecting it. Holding Fire does not repeat the sound.
  A newly detected check gives a longer low buzz (31 frames, about half a second).
  Unavailable directions (including off-board destinations) give a brief buzz
   without moving the selected piece. Knight cardinal intermediate squares are
   illegal placements: Fire rejects them, and the opposite direction cancels
   back to the source. An off-board knight or bishop target stays put and buzzes,
   without choosing a different
  ray. On-board illegal moves are not skipped:
  the cursor turns red. Every reachable destination retains a route back to the
  origin for cancellation.
  Before pickup, the cursor alternates between an X and the piece in its normal
  player color. The X is green for a selectable piece and red otherwise.
  Blocked pieces (including pieces pinned with no king-safe move) cannot be
  selected. After pickup, the original square alternates between a whole green
  piece and an X in that piece's highlight blue (dark for Black, light for White)
  while the destination cursor is still on the origin. Once it leaves, the origin
  is a solid highlight-colored X; returning restores the alternation.
  There are no alternating green/blue louvre stripes. The destination cursor
  carries the selected glyph: green for legal destinations, red for illegal ones,
  without flashing. An empty idle cursor normally uses an amber X; at the last
  move's source it uses that mover's highlight blue (dark for Black, light for
   White), independent of the viewpoint. Leaving that source also restores the
    destination piece's normal color. Returning to that empty origin uses the
    red cursor ink because there is no selectable piece, and does not reapply
    the destination highlight.
- Game Reset always restores the standard White-first opening. Selection,
  accents and move history clear; viewpoint and skill level are preserved.
  Holding RESET counts as one press.
- Game Select cycles skill **0 → 1 → … → 6 → 0**, once per press, and briefly
  updates the persistent **L/digit** glyph in the lower-left corner. Only that
  glyph is patched: no board overlay, PLEASE WAIT screen or full-board redraw
  is needed. The default is **Level 1**. Changing
  skill cancels selection/thinking without changing the board or turn; a move
  already being committed finishes first.
- COLOR puts White at the bottom; B&W puts Black at the bottom. The bottom
  color is player-owned; the computer plays the other color. White moves first,
  so the computer opens when B&W selects Black. Coordinates reverse and move
  marks stay. Changing sides cancels a pending selection/computer search without
  changing whose turn it is.
- Successful moves alternate turns. Cancellation and rejected moves do not.
  Level 0 tries random source/destination candidates and immediately accepts the
  first fully legal move, without evaluating it. After 1,024 draws without a
  legal result, it falls back to complete legal-move enumeration/reservoir
  sampling, so immobile and very constrained positions still terminate correctly.
  Levels 1–6 use iterative-deepening alpha-beta search with nominal 60 Hz
  search budgets of **15 s, 30 s, 45 s, 2 min 45 s, 3 min 15 s, and 12 min**.
  The clock advances once per video frame, not once per search quantum. On
  expiry, the last completed iteration supplies the move; a partial deeper
  result never replaces it. Before the first completed iteration, the fallback
  is the first fully validated legal move. If none has yet been found, legality
  scanning must finish rather than inventing a move or declaring a false mate.
  Proven mates and completion of the six-ply storage limit may finish early.
   After a human move, all move redraws (including castling/en-passant squares)
   finish, then the board remains visible for 30 frames (about half a second)
   before thinking begins. This pause does not consume the search budget.
   Commit, redraw and human-response caching follow the search budget.
  Material values remain pawn 100, knight 300, bishop 310, rook 500, queen 900.
  Development/center bonuses favor minor pieces; pawns gain advancement bonuses.
  Knights and bishops receive a 24-centipawn bonus for leaving their original
  home squares. This is a position bonus, not a reward accumulated on every
  move: developing another minor piece is preferred to shuffling the first.
  Castled king placement receives the same bonus. Rooks and queens receive no
  activity bonus, so moving them early is not rewarded merely for activity.
   A 16-centipawn root penalty discourages immediately undoing that color's last
   committed computer move. It is not a ban: material and mate take precedence,
   and proven mate distances stay exact. Human moves do not overwrite this history;
   reset clears it. Level zero remains random.
   Bounded quiescence searches captures, en passant and promotions for two extra
   plies, including the first iteration so a capture includes its recapture. Checked nodes search
  all evasions rather than standing pat; extension horizons and the absolute
  six-ply limit still bound the search.
  This replaces the old explicit pin/skewer rating with actual exchange search.
  Mate takes priority over ordinary scores; stalemate scores zero. Equal scores
   retain deterministic source order, starting at a home knight (g8 for Black,
   b1 for White); destinations remain in board order. This also keeps the legal
   timeout fallback away from an arbitrary a-rook shuffle. Direct pawn, knight,
   king and sliding-piece candidates avoid scanning impossible destinations.
   King-safety scans probe outward from the king, stopping each ray at its first
   occupant. A known adjacent check needs only king moves or captures of that
   checker; en-passant possibilities retain the full validated scan.
   The computer always promotes to a Queen. Thinking remains
  sliced across stable frames and can be canceled by Reset, Select or viewpoint
  changes. This remains a small engine, not a strong chess opponent.
- Thinking replaces the board with a solid background, choosing a
  random LFSR color on entry and every 60 frames (about once per second).
  Playfield, players, missiles and ball are disabled. Two timer-budgeted search
  quanta reclaim the visible interval while keeping stable 262-line native
  frames and responsive console switches. The board and its normal colors
  return after thinking. Before human control resumes, the turn-entry scan
  caches whether each piece has any legal move, including king safety while
  in check. Idle cursor movement reads that cache rather than searching again,
  so even an immobile queen responds promptly on first entry and revisits.
  Selected destinations still undergo the normal full king-safety validation.
  Moves, viewpoint changes and difficulty changes invalidate the cache. The
  standard opening is certified at build time: startup and Reset load its 64
  source colors and safe-king status directly, so White's first turn needs no
  thinking scan. Black still needs fresh responses after the computer's opening
  move. Custom starting boards and manual fixtures retain runtime validation.
  Computer move search, commit and human-response caching share one continuous
  thinking screen, with no intermediate board frame or restart of its color clock.
  The computer's placement sound waits until response caching finishes; if the
  human king is in check, the queued check buzz takes its place. Thinking does
  not consume any of the queued sound's duration.
- Check, checkmate, and stalemate use distinct king artwork. Only the top three
  marker louvres are red; the lower six retain that king's normal player color.
  Ending check restores the ordinary king artwork, even if the king did not move.
  Neither terminal result accepts more moves;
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
- Repetition and fifty-move draws are not implemented yet.

The selected source has steady alternating blue/green rows. Movement blips, rising
selection/falling placement sweeps, rejection buzzes, and neutral cancellation
clicks use TIA channel 0. Every successful move, including a computer move,
relocates the cursor to that piece's former square; no source stipple remains.
The destination-piece accent lasts until the next successful move.
The final move's blue origin cross and destination accent remain visible after
mate or stalemate, including after a viewpoint change; no interactive cursor
or selection is enabled in the terminal state.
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
 renderer writes one color to all nine rows, except for king status glyphs whose
 top three marker rows are red. Selection blinks whole glyphs, not row colors.
White/Black pieces normally use `$0E` /
`$00`; last-move accents use `$8E` / `$80`. Rank/file labels use PF `$D4`.
An idle empty-square X uses `$22`; illegal/legal carried-piece colors are
Tanks red `$46` / green `$C6`. Cursor color overrides only its own square.
Empty glyphs use the opening progress bar's blue (`$88`) as their invisible
ink color; this does not change either checkerboard background color.
The lower-left level indicator uses the supplied nine-row L/digit artwork in
that same blue, remaining upright in both viewpoints.

The raster leaves margin for delayed playfield writes (Stella's `pesco` TIA
profile) without late piece-color transitions. Rank numbers sit four pixels
farther left to allow earlier sprite reuse; their shapes and all board/piece
positions are unchanged. Scanlines remain 76 cycles and frames 262 lines.
The margin's color handoff is at cycle 28 and bitmap replacement at cycle 31,
allowing the level digit's fourth pixel without changing any RESP phase.

The supplied `splash.png` is preserved. A monotonic 16-cell progress bar tracks
bounded initialization work, with the accepted LOADING caption underneath.
View changes rebuild glyphs/colors behind the PLEASE WAIT screen without
recopying the executable templates.

## Source and build

- `chess.c26`: board, artwork/coordinate tables, splash, and view handling.
- `ui.c26`: input, sound, selection and successful-move commit.
- `rules.c26`: bounded legality scan and virtual special-move board overlays.
- `kings.c26`: supplied status glyphs, split marker/body ink, and the independent
  turn-entry physical check probe.
- `computer.c26`: sliced legal-move/status search, mate/stalemate classification,
  turn handoff and source-cursor relocation. Both human and computer turns are checked.
- `search.c26`: random legal moves, sliced alpha-beta minimax, speculative special
  moves, explicit depth stack, and search boards separate from gameplay.
- `time.c26`: per-level frame budgets, iteration retention and deadline handoff.
- `generate.c26`: timer-bounded piece geometry before full legality validation.
- `evaluate.c26`: material/development rating and bounded capture/evasion search.
- `levels.c26`: Select debounce, search cancellation and persistent blue level artwork.
- `navigation/*.dot`: editable, fixed-position destination/control graphs.
- `make_navigation.pl` / `navigation_tables.c26`: checked packed graph tables.
- `navigation.c26`: bounded graph lookup, knight/bishop cardinal staging, screen-space projection and
   off-board no-ops, using settled renderer scratch rather than new RIOT bytes.
- `renderer.c26`: initialization, atomic square patching, flips, and raster.
- `make_kernel.pl`: generates one independent 76-cycle row template and the
  single-bank rank address tables. Startup expands the row into RAM.
- `make_opening.pl` / `opening*.c26`: certify the standard opening's 20 legal
  moves and generate a compact source-cache loader, disabled for custom boards.
- `build.pl`: generates the kernel/loading data and compiles/links once. The kernel
  return uses the named `JMP ir_next` instruction, and opening writes call
  `ui_opening_write` symbolically. The linker resolves these fixed-window
  references without address patching or bank-call trampolines. Scratch aliases
  share one startup zero record, not bytes. The checked-in generated fragments
  also support the normal direct-compiler example smoke test.
  In-place builds keep temporary generated fragments outside the source tree,
  so building a ROM does not change reviewed assembly or its allowlist hashes.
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
RIOT and hardware-stack usage are checked by the linker: 104 bytes of objects
and 22 bytes of stack, leaving two of the 128 bytes free. Computer candidate
state reuses controller/render-build scratch.

### Cartridge RAM: ten 1 KiB banks

`ram_layout.c26` is the canonical definition of mapper registers, RAM windows,
work-field addresses and ten `noinit swapram` arrays. The linker allocates
physical banks; fixed-ROM code derives mapper selections from symbol relocations,
not assigned bank numbers. Its assembler equates emit no bytes. Write-port
aliases and context fields derive from the read-port bases;
the kernel generator reads the same window bases for its encoded pointer bytes.
`vcs_chess_ram_symbols.pl` checks that symbolic and independently expanded literal
builds produce exactly the same ROM.

Each complete rendering rank fits exactly one 1 KiB bank. The shared row is
114 bytes, using SAX and equal-phase double-write sprite strobes. Startup omits
the first NOP, replaces two BIT pads with PHA, and replaces the final BIT with
JMP: `9 * 114 - 1 - 2 + 1 = 1024`. Fixed ROM removes the two pushed bytes in
the trailing blank. This stays within the existing two-byte assembly stack
allowance. No raster bank transition or instruction fetch from the RAM write
window is needed. All nine louvre rows, artwork and colors are retained.

`kernel.c26` contains real assembler mnemonics, including the explicitly named
unofficial NMOS `SAX` instruction (`A & X` stored to PF0). The builder enables
these mnemonics with `-Wa,--illegals`; direct compiler invocations need the same
flag. The `INC` instructions deliberately read open bus and strobe RESP1 twice.
Their hardware mirror is declared explicitly because the ordinary C `RESP1`
binding is write-only. Addressing suffixes preserve instruction widths and cycles.

| RAM bank(s) | Rendering bytes per bank | Search/cache bytes per bank |
| --- | ---: | ---: |
| Nine rank arrays (currently banks 0–8) | 1024 | 0 |
| Work array (currently bank 9) | 0 | 472 reserved |

The seven search nodes use 64-byte slots in the work array. Each stores 46
live bytes. Five bytes after the existing suspended human context hold the
remaining frame budget, retained move and completed depth. The deadline flag
borrows the drained redraw queue during search; commit/cancellation reclaims it.
Four unused root-slot bytes at offsets 46–49 retain each color's last committed
computer move. They do not overlap the 46-byte suspended frame or human cache,
and require no additional RIOT or cartridge RAM allocation.
Accessors reuse two adjacent startup-scratch bytes as a pointer,
without allocating extra RIOT bytes. At search entry, the gameplay board is
copied once to slot zero. Children
are copied into their own slots before speculative moves; fixed-ROM accessors
read/write those slots directly. The RIOT gameplay board is never modified by search, including
between checkpoints. Only the shared castling/en-passant history aliases are
restored before returning to frame/input handling. The chosen move is committed
later through the normal gameplay path.
Child copying and move-making use separate slices. Banked rules units require
34 timer ticks remaining; move-making requires 56, covering the longer castle
path without running it into the video deadline.
At human turn entry, the work bank holds suspended mobility candidate/rules
buffers at offsets 448–466 and 64 availability colors at offsets 384–447.
The colors reuse the deepest search slot and remain disjoint from raster
code. CPU tests enforce the ten-bank limit, allocation boundaries, and
search/cache isolation from rendering code.
The scan stops after the first legal destination for each owned source, or
proves that none exists. It fills the entire cache during the thinking screen
before input resumes. Live source, cursor and validation phase are restored
between slices; a 32-tick rules floor reserves the context-save/raster handoff.
Search may reuse that slot on the next turn; every new human turn refills the cache,
except the certified opening, whose generated loader supplies the same entries.

For an out-of-tree build from the repository root:

```sh
perl examples/06_games/chess/build.pl "$HOME/chess-build"
stella -bs 3E -dev.tv.jitter 0 "$HOME/chess-build/vcs_chess.3e.bin"
```

`VCSC` and `VCS_DIR` select a different compiler and VCS library directory.
The build has no dependency on `test/` or `experiments/`.

## Verification

From the repository root:

```sh
perl test/vcs_chess_ui.pl . NEW_TEST_DIRECTORY
perl test/vcs_chess_computer.pl . NEW_COMPUTER_TEST_DIRECTORY
perl test/vcs_chess_navigation.pl . NEW_NAVIGATION_TEST_DIRECTORY
perl test/vcs_chess_random.pl . NEW_RANDOM_TEST_DIRECTORY
perl test/vcs_chess_glyph_colors.pl . NEW_DIAGNOSTIC_DIRECTORY
```

See [the chess test notes](../../../test/chess/README.md) for migrated coverage
and [the glyph diagnostic](../../../test/chess/GLYPH_COLORS.md).
