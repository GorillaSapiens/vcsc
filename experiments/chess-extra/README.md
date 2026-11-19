```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

# Three-copy chess margin experiment

Branch: **`chess-extra`**, based on the working `chess` snapshot `d79cf60c`.
The production files in `examples/06_games/chess/` remain unchanged.
The only shared test change exposes the existing 6507/3E machine for reuse;
the production rendering expectations are not relaxed.

## Run

From the repository root, choose a **new** output directory:

```sh
SHORT=1 CHECK=1 perl experiments/chess-extra/render.pl . /tmp/opencode/chess-extra-demo
stella -bs 3E -dev.tv.jitter 0 /tmp/opencode/chess-extra-demo/chess.bin
```

This displays the standard starting position, **H through A down the left**,
and **1 through 8 along the bottom**. Omit `SHORT=1` for the original 24-line
squares with left labels only. No gameplay or frame flicker is introduced.
The prototype deliberately disables the static X cursor: its green-color
shortcut belongs to the original kernel's specific color slot.

## Measured result

Both players use **NUSIZ=6**, three normal-width copies spaced 32 pixels
apart. A direct 12/60 reset probe produces P0 at 12/44/76 and P1 at
60/92/124. Copy reuse and a previous-line reset extend that to **nine slots**:

| Slot | Left label | File 1 | File 2 | File 3 | File 4 | File 5 | File 6 | File 7 | File 8 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Player | P0 | P1 | P0 | P1 | P0 | P1 | P0 | P1 | P0 |
| Parity | even | odd | even | odd | even | odd | even | odd | even |
| Origin x | 12 | 28 | 44 | 60 | 78 | 92 | 110 | 124 | 142 |

The last three odd-file positions are **two pixels right of ideal center**.
Their complete eight-pixel artwork still fits inside their 16-pixel files.
This is a measured experimental compromise, not an exact-centering claim.
Letters use a four-pixel-wide font and are independently dark green ($c3,
displayed as $c2). Footer numbers use the same green, not the piece palette.
All eight pieces retain independent red/blue colors, including mixed sides
on the same scanline. There are no HMOVE strobes during board drawing.

RESP write-completion cycles:

| Line | RESP0 | RESP1 |
| --- | --- | --- |
| five-slot P0 line | 47 | 73 |
| four-slot P1 line | 25 | 41 |

Cycle 25 is the coarse x=12 reset, cycle 41 the x=60 reset. The cycle-47
reuse supplies the final P0 copies. The cycle-73 reset supplies P1's x=28
wrapped copy on the next line. Moving the reuse one cycle earlier suppresses
a whole sprite; moving it later pushes the rightmost artwork outside the board.

The label's GRP0 value remains live until cycle 31. Changing graphics at
cycle 28 contaminates its blank right-hand columns with the next piece.
The side-color write at cycle 28 is safe for the four-column font; a fifth
column would change to the piece's color. All eight piece columns remain intact.

Normal P0 rows spend their six entry cycles restoring green. The final P1
row of each bank restores green at cycle 67 for the next bank, and completes
its handoff at cycle 77. A matching cycle-one entry and specially timed first
P0 row keep the physical scanline budget unchanged. Footer initialization
loads green into X; both red/blue registers remain available throughout the
actual board. The extra footer opcode patch has a larger startup timer guard.

### 57-position comparison

The requested x=57 reset is cycle 40, one CPU cycle earlier than x=60.
The direct three-copy probe gives 57/89/121, as expected. However, with the
previous-line wrapped copy and copy reuse enabled, it gives only
**28/89/121**: the second board sprite disappears entirely. The working
render therefore retains cycle 41/x=60. Both results are retained in the
bounded probe, rather than accepting a missing sprite as a successful shift.

### Three copies on the left, two on the right

The next probe preserves the left trio at **12/44/76**, changes NUSIZ0
from 6 (three medium-spaced copies) to 2 (two medium-spaced copies), and
resets P0 at cycle 57, nominally x=108. NUSIZ0 is restored to 6 at cycle 15
of the intervening P1 line. No HMOVE is involved.

Measured P0 output is **12/44/76/140**: the new primary at **108 is absent**.
Changing NUSIZ at cycle 52 or 54, changing it after RESP at cycle 62, or
briefly selecting single-copy mode before RESP all give that same result.
Nearby resets at cycle 55 or 58 give only 134 or 143 on the right,
respectively. The unchanged-three-copy control also lacks x=108.

Thus selecting two-copy mode does not cure the missing new primary. This
attempt is retained as a reproducible negative result, **not integrated**
into the working board. The existing green-coordinate demo is unchanged.
Solid, edge-only (`81`), and alternating (`aa`) patterns check complete
eight-bit copies, stable consecutive frames, and native 262-line timing.
`probe_cpu.cpp` independently checks every NUSIZ/RESP strobe and restore
over seven frames, and compiles with `-Werror`.

## Short squares and footer

The short variant uses **16×20** squares: a 128×160 board at x=24, a
20-scanline footer, and 12 blank scanlines. Piece footprints remain full 8×8
artwork on two-line louvres, with two blank scanlines above and below.
There is no three-line layout change. The overall frame remains **262 lines**.

Each half-rank program is 576 bytes, still too large to pack two in 1K.
The footer uses two more RAM banks: **18K cartridge RAM**, 8K ROM, and
91 RIOT bytes including stack allowance. The normal-height variant uses
16 RAM banks and a 691-byte half-rank program. The existing bitmap splash
remains active during initialization; short-mode progress covers all 18 banks.

## Verification

```sh
perl test/vcs_chess_extra.pl . /tmp/opencode/chess-extra-tests
perl experiments/chess-extra/probe.pl . /tmp/opencode/chess-extra-position-probes
```

The probe compares original two-copy 45/75 positioning, direct three-copy
12/60 and 12/57 positioning, and copy-reuse timings. `positions.txt` records every
visible row; captures are bounded and consecutive frames must be identical.

The render checks compare every output pixel against independent geometry,
the piece and label artwork, and a separately specified starting position or
mixed-color fixture. CPU checks use a separate instruction/bus oracle for
bank order, scanline phases, glyph/color/RESP/playfield strobes, and no visible
cartridge-RAM mutation. They compile with `-Werror`. Native raw-stream checks
cover every complete startup frame and the transition to the board, not just
settled screenshots. Raw captures and Xvfb processes are cleaned up.

`MIXED=1` and `MIXED=2` cover all 16 four-piece side-color combinations on
both parities. Optional `PATTERN=81` or `PATTERN=aa` replaces piece artwork
with edge-only or alternating-bit diagnostics. No Stella changes or Python
are used; physical-hardware behavior is not certified.
