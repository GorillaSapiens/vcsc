# Independent-color playable integration prototype

```sh
STYLE=1 UI=1 INDEPENDENT=1 CHECK=1 perl experiments/chess-extra/render.pl . NEW_OUTPUT_DIRECTORY
stella -bs 3E -dev.tv.jitter 0 NEW_OUTPUT_DIRECTORY/chess.bin
```

This is an **opt-in 16K 3E playable build**, not a change to the default UI or
the 81-glyph diagnostic. The accepted controller, normal-move rules, king-safety
validator, input buffering, sounds, and splash/LOADING/PLEASE WAIT artwork are
reused. Existing special-move limitations remain unchanged.

## Implemented

- All nine rows of the accepted chess artwork, without shortening any piece.
- Independent square color operands, replacing shared-register accent
  arbitration. Both last-move decorations coexist with the cursor and retain
  red/blue through moves, selection/cancellation, rejection, and viewpoint flips.
  A visible cursor takes priority only on **its own square**; the persistent
  last-move tint returns when that cursor disappears or leaves.
- The larger alternating source stipple, flashing X/selected source, lowercase
  file coordinates, and both logical viewpoints.
- Unchanged beige/green checkerboard pixels and 16×20 square geometry.
- The diagnostic's horizontal placement compensation for files a–h.
- Monotonic opening-splash progress based on completed startup work, not the
  rank index (which moves backward while initializing each bank pair).
- Fast flips patch live data, not templates. The CPU oracle enforces the
  existing 24-frame limit and preservation of logical cursor, selection, board,
  and last-move metadata.

## Foreground layout requiring visual review

The full nine-row artwork needs 18 scanlines, rather than the diagnostic's 16.
The current integration uses **one blank padding line, nine louvres, then one
checkerboard-transition line**. Its first even/odd glyph rows occur at
cell-relative scanlines 1/2. This is not the eight-row diagnostic's
two-lines-above/two-lines-below arrangement, nor the old renderer's
parity-staggered artwork placement. Board glyph boxes remain
x=28+16×file, but vertical placement still needs visual acceptance before this
becomes the default renderer.

### Setup-line experiments

`SETUP_PROBE=1` replaces the zero-graphics RESP/COLUP louvre with a blank
trailing line that performs **no RESP/COLUP writes**. It leaves one setup line
above the nine glyph louvres and one blank line below. Native pixels confirm
an exact one-scanline upward shift without changing horizontal placement or
the checkerboard. This proves the extra positioning line was unnecessary.

`SETUP_PROBE=2` starts every rank directly with glyphs. Two blank lines follow
the nine louvres; the last one prepares the next rank. Its instruction-end
schedule is:

| Cycle | Action |
|---|---|
| 5 | Clear left PF0 |
| 31 | Select next rank's first RAM bank |
| 60 | Write next PF2, after its reflected pixels have passed |
| 66 | Restore the current rank's right PF0 edge |
| 69 | Write next PF1, after its changing reflected pixels have passed |
| 73 | Write next edge-ball enable |
| 76 | Enter the next rank's first glyph scanline |

Initial checker setup happens late in the existing pre-board entry line.
Neither blank line performs RESP/COLUP positioning. The zero-leading-line
experiment passes the independent CPU/input/rules oracle and the same six
native pixel/timing cases, including both views and simultaneous accents.
All 7,680 captured pixels outside the board were also compared with the
original prototype and remained identical.

`SETUP_PROBE=3` is now the **default independent-renderer layout**, selected
after visual feedback on the zero-leading-line experiment. It moves the
padding line above the glyphs and keeps the transition below. The transition
also clears the previous glyphs early, replacing six padding cycles with
GRP0/GRP1 stores. Its late playfield-write timings remain unchanged. Glyphs
move down exactly one scanline from probe 2; horizontal placement, colors,
checkerboard, and 20-line rank height are unchanged. Neither line restores
the redundant RESP/COLUP positioning sequence.

These experiments **move transition work; they do not eliminate it**. They
still use 18 glyph scanlines plus two blank scanlines in each 20-line rank.
They do not establish that ten fully drawable louvres fit the current schedule,
or that one transition scanline is a hardware minimum. Explicit probe 0 retains
the original two-leading-line layout; probe 2 retains the zero-leading-line
experiment. These options affect only the opt-in independent renderer.

```sh
STYLE=1 UI=1 INDEPENDENT=1 CHECK=1 SETUP_PROBE=2 perl experiments/chess-extra/render.pl . NEW_OUTPUT_DIRECTORY
SETUP_PROBE=2 perl test/vcs_chess_independent_ui.pl . NEW_TEST_DIRECTORY
```

Margin digits retain the accepted three-pixel-wide shapes, moved into the
sprite's low nibble so they cannot leak into PF0. Their ink lies at x=14–16
(center 15), half a pixel left of the implied label-cell center 15.5. This is
not the diagnostic's wider four-pixel label font.

## Bank layout and live updates

Nine louvres exceed one 1K cartridge-RAM bank. Each rank therefore uses two:
four rows in the first bank, then an inline bank switch into the middle row at
offset 469 in the second bank, followed by a jump to its remaining four rows
at offset zero. This preserves the raster's 76-cycle scanlines without adding
a bank-switch scanline. The two high-numbered RAM banks are first-half banks;
inline switches only select low-numbered banks so their values cannot leak
onto PF0.

Eight square colors are immediate operands; file d reads its own color byte
at RAM offset 1000, independently mirrored in both banks. All nine glyph/color
requests are separate; there is no rank-wide accent winner. The live patcher
updates a square atomically during blanking (measured maximum: 1,016 cycles).
RIOT usage is 125/128 bytes, including 27 hardware-stack bytes.

Opening progress counts the bounded copy, setup, glyph-build, and store steps.
There are 855 steps across the nine rank/footer pairs; every 54 steps advances
one bar cell, and completion fills the final cell. The counter reuses idle
`ui_pending`/`ui_repeat` bytes during startup, then resets both before enabling
input. This preserves the splash artwork, caption, bar geometry, and RAM budget.
The PLEASE WAIT flip bar continues using its own rank-based progress mapping.

All indexed RAM-port writes use fully calculated addresses with Y=0.
Page-crossing indexed stores would perform a wrong-page dummy read that writes
open-bus data into 3E RAM. Native testing exposed this; the CPU oracle now
explicitly rejects such stores rather than relying on its instruction-level
bus model to emulate dummy reads.

## Validation

`CHECK=1` on an ordinary build runs both the independent CPU oracle and native
Stella pixel/timing checks. The focused regression is:

```sh
perl test/vcs_chess_independent_ui.pl . NEW_TEST_DIRECTORY
```

It covers normal/B&W startup, a scripted legal move, a viewpoint round trip,
and simultaneous source/destination/cursor accents on one rank in both views.
Each native case checks **86,400 exact pixels** across three captured frames,
with complete nine-row artwork and checkerboard expectations. Only the two
explicit flash images are accepted. Raw timestamps require stable **262-line
frames**, including startup, handoff, moves, and the flip fixture.
Every startup frame's raw pixels are also checked: each additional mirrored
eight-line bar cell adds exactly 64 blue pixels, no cell may retreat or be
skipped, and all 16 cells must be visible before the board appears. The CPU
oracle independently checks the actual PF1/PF2 writes on all eight bar lines.

The CPU oracle drives real input for moves, cancellation, rejection, flashing,
and viewpoint changes. Collision fixtures cover every distinct source/destination
file pair, both colors, and both views, while checking all neighboring square
colors. It also runs the independent 9,280-candidate rules oracle and checks
the preserved audio sweeps/click/buzz. Its calibrated board-period expectation
is 264×76 bus-model cycles; native captures supply the actual scanline evidence.

Captures and `preview-4x.png` are real emulator output. Successful raw captures
are deleted. No full repository regression has been claimed for this prototype.
