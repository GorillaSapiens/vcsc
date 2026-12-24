```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

<!-- This file is covered under CC0-1.0. See libraries/LICENSE.txt. -->

# Parameterized multisprite renderer

`multisprite.c26` is the modern composable derivative of the retained
upstream BASIC multisprite raster. It draws one independent P0 plus five
logical sprites multiplexed through P1 and a profile-sized asymmetric playfield. The
required `lines` instantiation parameter selects one of the three maintained,
cycle-proven visible profiles:

```vcsc
instantiate "renderers/multisprite/multisprite.c26" as game (lines:=228)
instantiate "renderers/multisprite/multisprite.c26" as game (lines:=192)
instantiate "renderers/multisprite/multisprite.c26" as game (lines:=181)
```

`lines` is compile-time only. Unsupported values are rejected at compile time.
The renderer retains the stable/common NMOS `LAX` used by the retained beam
path, so cartridges using it must be assembled with `-Wa,--illegals`.

## Profiles

| `lines` | Logical core height | Typical composition | Module RAM |
| ---: | ---: | --- | ---: |
| 228 | 113 | native PAL/SECAM full visible field | 72 bytes |
| 192 | 95 | native NTSC full visible field | 72 bytes |
| 181 | 89 | one independent 11-line score above or below | 72 bytes |

The legacy logical Y counter is not a physical scanline count. After restoring
the retained two-scanline cadence, the native 228 profile enters the retained
core at logical Y=113, the measured 192 profile at Y=95, and the 181 profile
at Y=89. When it follows or precedes a score component,
its draw path spends two owned lines in the retained divide-by-15 P0
repositioner before entering the hot multiplexing loop, so P0 remains legal over
the complete X=0..159 range. Adjacent visible components use
`vcs_ntsc_component_handoff()`.

All three profiles preserve the retained five-P1 multiplexing algorithm and
beam-critical scheduling. The 228 profile retains eight playfield rows while
the 192/181 profiles retain six. All profiles keep the same P0 trailing clear,
TXS/PHP enable pipeline, and beam-critical reposition schedule. Graphics-pointer adjustment is fully 16-bit for both P0
and P1, so pointer arithmetic itself is correct across page boundaries. The
actual `(ptr),Y` glyph loads are still cycle-sensitive to a 6502 page crossing,
so the public graphics layout below deliberately prevents those crossings.

## Interface

Applications provide one page-aligned graphics block plus the playfield rows.
For the 181- and 192-line profiles the block looks like this:

```vcsc
align(256) const uint8_t game_graphics[145] := {
   // bytes 0..95 are reserved padding
   // bytes 96..104: P0, including its leading clear sentinel
   // bytes 105..112: logical P1
   // bytes 113..120: logical P2
   // bytes 121..128: logical P3
   // bytes 129..136: logical P4
   // bytes 137..144: logical P5
};
const uint8_t game_pf1[game_PLAYFIELD_ROWS_VALUE] := { ... };
const uint8_t game_pf2[game_PLAYFIELD_ROWS_VALUE] := { ... };
```

For an instance named `game`, the required offsets are available as
`game_PLAYER0_GRAPHICS_OFFSET` through `game_PLAYER5_GRAPHICS_OFFSET`.
The 228-line profile needs **16 more leading zero bytes**: P0 starts at 112,
P1 at 121, P5 at 153, and the whole block is 161 bytes. These sizes are also
available as `game_GRAPHICS_BYTES` and `game_GRAPHICS_DATA_OFFSET`.
`game_PLAYER0_GLYPH(...)` and `game_SPRITE_GLYPH(...)` store human top-to-bottom
rows in the bottom-to-top order consumed by the retained raster.

The **alignment and offsets are part of the timing contract**, not cosmetic
padding. The retained raster performs cycle-critical `(ptr),Y` graphics loads.
With a 256-byte-aligned block, the profile's prefix keeps the adjusted pointer
base in the same ROM page as the glyph even at the top of the legal Y range.
In the 228-line profile P0 can be at Y=113, so VBLANK can subtract 112 from the
glyph address. If P0 still started at offset 96 that subtraction would borrow
across the page, making a visible load take an extra CPU cycle.

Public aliases expose X/Y/height for P0 and the five logical P1 sprites, P0/P1
NUSIZ and colors, plus the retained M0/M1/Ball coordinates. Public X coordinates
are conventional Atari screen positions over the complete 0..159 range: X=0
starts at the left edge and X=159 reaches the rightmost position. `vblank()`
precomputes one packed HMP1/coarse-count byte for each logical P1 sprite. The
beam-critical reposition path decodes that byte with a bounded countdown instead
of the old variable subtract-by-15 loop, so the right edge cannot run past the
scanline. The score/P0 handoff used to enter the first/topmost 181 reposition three CPU
cycles earlier than the ordinary post-WSYNC phase. The renderer now spends those
three cycles once at raster entry, so every 181 P1 rank consumes the same packed
horizontal controls. This avoids the old wrapped X+9 lookup, whose alias into the
ordinary right-edge bucket made top-ranked X=143..151 jump or wrap. Public P1
coordinates are never biased or restored, so vertical sort/flicker transitions
cannot leak an internal coordinate mutation into application state.

All three profiles preserve the retained renderer's **frame-persistent
flicker-sort order**. When two or more logical P1 sprites occupy overlapping
vertical bands, the sorter omits the conflicting sprite for the current frame
and rotates it behind the other sprite(s) for the next frame. The conflicting
sprites therefore flicker/round-robin instead of lower-numbered sprites losing
permanently. The packed horizontal-control workspace cannot itself retain that
order because it is overwritten before `draw()`, so all profiles retain the exact
five-value permutation nibble-packed in three bytes between frames. Six-frame
regressions require the overlap winner to alternate in 192 and in both 181 score
compositions.

The current RAM contract is **72 bytes per renderer instance**: 67 bytes of retained
state, two public P0 color/NUSIZ bytes, and three bytes of packed persistent sort
state. The five fixed P1 graphics addresses are no longer copied into ten RIOT-RAM
pointer bytes; their fixed low offsets live in ROM and the common page high byte is
loaded directly at the same beam-cycle cost. One former P0-bottom guard byte is folded
into the unused high bit of the existing scanline mask. VBLANK's two one-shot wrapper
subroutines are inlined, reducing declared hidden hardware-stack depth from four bytes
to two.

The maintained legal Y ranges are exposed as `PLAYER0_MAX_Y` and
`PLAYER1_MAX_Y`: 113/110 for `lines:=228`, 95/92 for `lines:=192`, and 89/86
for `lines:=181`. Y increases
upward. The P1 maxima are the highest public coordinates that still reach the
first gameplay line in the calibrated raster. Y=0 is the completely clipped
bottom position; `vblank()` guards the retained P0 predecrement so that zero
cannot underflow to 255 and turn stale P0 pixels into a full-height stripe. The
five multiplexed sprites may move vertically independently within the P1 range;
their initial spacing is not a fixed timing schedule.

The maintained minimal profiles deliberately keep M0, M1, and Ball outside the
active gameplay field. Making those three objects active changes the retained
multiplexing timing and is not part of this component contract.

Beam timing is deliberately structural. The retained three-cycle mask reads,
short K1 branches, branch-page constraints, and the local cycle-balanced
reposition decision must not be simplified as ordinary code. Every conditional
branch executed by `draw()` has a hard page-timing annotation. The maintained
raster requires the three-cycle taken-branch case for all of them, so they are
`.same`; no draw-path branch requires the four-cycle `.cross` case. The VBLANK
divide-by-15 positioning loop is likewise `.same` because one extra taken cycle
would change horizontal placement. Non-beam-critical setup/sort/overscan branches
remain unannotated and therefore use the normal `.flex` default. The regression
sweeps every legal independent X/Y position and rejects any frame-length drift.

The scheduler owns VSYNC, VBLANK, RIOT timers, and visible-component order.
`init()`, `vblank()`, `draw()`, and `overscan()` are the component lifecycle.
`vblank()` precomputes packed P1 positioning controls and the 181 P0 handoff
coordinate. Public sprite coordinates remain application state throughout the
component lifecycle.

## Maintained examples

- `examples/05_video_standards/multisprite/{pal,secam}/` instantiate the native `lines:=228` profile.
- `examples/04_renderers/multisprite/no_score/` — full-height interactive
  P0 + five-P1 demonstration.
- `examples/04_renderers/multisprite/score_above/` — 11-line score
  above 181-line gameplay.
- `examples/04_renderers/multisprite/score_below/` — the same score
  below gameplay.

Select cycles P0 and the five logical P1 sprites; the left joystick moves the
selected sprite horizontally and vertically within the profile's legal range;
Reset restores the scene. Joystick Up increments Y and Down decrements Y, matching
the renderer's upward-positive public coordinate system. The MOS6502/TIA timing
regression exhaustively checks 1,521 independent X/Y positions for the 192 profile
and 1,485 for each 181 score composition, with every case frame-stable. Physical
placement is certified separately by the required normal-e2e Stella pixel regression;
`make stella-multisprite-test` is its focused rerun: it locks all five P1 rank phases at left/middle/
right-edge coordinates, natural X=159 clipping/wrap, the P1 top edge, the 181
first-rank X=143..151 right-edge discontinuity (with X=148 locked explicitly),
181 P0 sort-invariant X placement, and the P0 Y=0 no-stripe case. The exact `123456`
score raster remains locked above and below gameplay. The simulator regression forces P1/P2 into the same vertical band for six
consecutive frames in every profile and requires the visible winner to alternate
every frame, locking the persistent flicker-sort behavior that the original port
accidentally lost.
