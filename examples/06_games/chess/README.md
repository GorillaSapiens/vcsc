```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

<!-- This file is covered under CC0-1.0. See examples/LICENSE.txt. -->
# Chess rendering study

Build with `make`; run with `make play` (Stella, classic **3E**, 8K ROM).
There are no controls, chess rules, or search engine yet.

The reflected playfield draws a **128×192** checkerboard at x=24: eight files
and eight ranks of **16 pixels × 24 scanlines**. The taller squares account
for NTSC's wide pixels. BK is black ($00), light squares are
medium gray ($08). Pieces use Tanks' red and blue RGB definitions, mapped to
NTSC $46 and $88. Each piece has a full eight-bit, eight-row bitmap, with
four blank scanlines above and below its sixteen-line louvred footprint.
The knight has a projecting horse muzzle and bent neck; the bishop uses a
pointed, diagonally split mitre to distinguish their silhouettes.
Every eight-pixel footprint is within one pixel of centered: side margins
are four pixels, or three/five pixels. The player/file assignment is
**P0e, P0o, P1e, P1o, P0e, P0o, P1e, P1o**; e/o denote scanline parity.
Every frame contains the entire display.

The board shows the standard starting position: red stands in for Black at
the top, blue for White at the bottom. Queens occupy the fourth file and
kings the fifth. The eight-row X glyph is an independent static cursor
overlay at row four, column four, colored dark green ($c3, displayed as $c2);
it is not stored as a piece in the board.
Cursor controls and selection behavior are not implemented.

Each square independently selects red or blue using board bit 3. Both
players change color between their two pieces on the same scanline; there
is no rank-color restriction. The default starting position does not exercise
mixed-side ranks, so verification also builds two exhaustive color fixtures.

## Kernel

`make_kernel.pl` generates the checked-in `kernel.c26` bytecode and operand
tables. These are official 6502 instructions, not an alternate assembler.
Startup copies one straight-line 12-scanline half-rank into each of sixteen 1K
3E cartridge-RAM banks, patching graphics, checkerboard patterns, per-square
color opcodes, and bank handoffs. X holds Tanks red ($46), Y holds blue ($88).
Each of the four color writes on every scanline is independently STX or STY:
both take three cycles, regardless of the square's side. The fixed cursor
instead uses an equally timed STA: at its color slot A already contains the
rank's $c3 checker mask, which also selects green. Both side-color registers
remain unchanged; this shortcut is specific to cursor square 27. Startup remains
on a synchronized splash while the RAM programs are prepared.

### Startup splash

The pause is initialization work, not an intentional delay. The supplied
`splash.png` appears immediately as an unscaled **48×96** white bitmap at
**x=56**, with a blue progress bar underneath. `make_splash.pl` converts the
monochrome PNG into six page-safe 101-byte strips in `splash.c26`: 96 artwork
rows plus five caption rows. A quiet white **30×5 LOADING** caption is centered
at **x=65, y=180**, below the bar at y=169–176. Its N is five pixels wide with
a proper diagonal, A is four pixels wide, and the other characters are three pixels wide. The caption
shares the existing 48-pixel player arrangement and leaves `splash.png` intact.
P0 and P1 both use **NUSIZ=3** (three close copies) and VDEL, interleaving
their copies into six adjacent eight-pixel columns, like a six-digit score.
All 96 rows appear in every frame; no louvres or frame flicker are used.
One ordinary early HMOVE in VBLANK positions the two players; the bitmap
kernel itself uses no motion strobes. This does not change the RESP-only
board kernel.

Each completed half-rank advances the bar; the board replaces the splash
automatically once initialization finishes. There is no extra hold time.
The taller bitmap leaves less time per frame for background initialization
than the earlier text-only splash.

Initialization runs in bounded steps during VBLANK, overscan, and the black
gaps between splash elements. A fixed-ROM template copy handles 64 bytes per
bank selection instead of switching ROM/RAM and calling C for every byte.
The timer leaves 1792 cycles for copies and 1536 for patches, including bank
bridges and return overhead. Both splash and board retain 262-line frames,
including the transition. Board squares are packed two per byte (32 RIOT
bytes), with the low nibble holding the even file.

### Board kernel

Both players use two copies 64 pixels apart (NUSIZ=4). Timed RESP strobes
reuse copies during drawing and pre-position the next scanline's wrapped
copies. There is **no HMOVE, VDEL, bitmap shifting, or clipping**. Measured
origins, from the leftmost file to the rightmost, are:

```text
file:       1   2   3   4   5   6   7   8
player:    P0  P0  P1  P1  P0  P0  P1  P1
parity:     e   o   e   o   e   o   e   o
x:         27  45  60  75  91 109 124 139
```

RESP writes finish at the following CPU cycles (each line is 76 cycles):

| Line | RESP0 | RESP1 |
| --- | --- | --- |
| even | 30, 68 | 41 |
| odd | 36, 62 | 24, 46, 73 |

The early odd-line RESP1 at cycle 24 must precede its first-copy decode;
moving it to cycle 25 suppresses that piece. The cycle-36 and cycle-46
resets correspond to coarse pixel positions 45 and 75.

The board is eight pixels right of screen center. This puts the reflection
axis through a square rather than between squares, allowing PF2 to stay
constant throughout each rank. Its first unused blank glyph store sets PF2
once. Timed PF0/PF1 outer-edge masks remove
the unwanted reflected edge on alternate ranks. Avoiding a tight center-seam
rewrite leaves time for full-width player positioning, graphics, and color
changes. Each line is 76 CPU
cycles, with no data-dependent branches. Each twelve-line half-rank ends
with a jump to a six-cycle fixed-ROM bank bridge, without dropping a glyph row
or inserting a gap. That bridge replaces the next bank's six-cycle entry
padding. PF0 ignores its low nibble, so the final edge-mask load also carries
the next bank selector; 3E ignores the mask's high bits. The VBLANK timer
reserves the positioning and board-entry alignment
lines so the 192-line board retains a 262-line frame.

Only initialization writes cartridge RAM. The board is fixed until reset;
there is no frame-alternating sprite display or flicker workaround.
Sixteen RAM banks consume 16K of cartridge RAM; the cartridge's physical ROM
contains four 2K banks. RIOT usage is 92 bytes including stack allowance,
leaving 37 bytes free.

## Verification

From the repository root:

```sh
perl test/vcs_chess_stella.pl . /tmp/opencode/chess-check
```

The independent 6507/3E bus oracle checks all bank bridges, 192-line drawing
time, playfield/RESP timing, all 768 per-piece color writes, eight PF2 updates,
absence of HMOVE during board drawing, and absence of cartridge-RAM writes
during board drawing. It also checks all 96 bitmap rows per splash frame,
the 76-cycle row period, and all seven timed graphics-latch writes per row.
Bounded Stella captures check every pixel of the unmodified starting-position
ROM and two source-derived mixed-color ROMs. Those fixtures cover all 16
red/blue combinations across the four pieces on each scanline, on both
parities, with no cursor overriding the fixture colors. Each ROM must produce
three byte-identical consecutive frames and native 262-line frame timing.
Pixel comparisons use the explicit origins above, not a fuzzy tolerance;
every artwork column is checked, including both edges and the X cursor.
Every complete startup frame is also checked pixel-for-pixel against the
source PNG decoded independently of the sprite-strip converter, with monotonic
progress and a bounded handoff to the board.
Native timing checks cover the entire startup and transition, not just the
settled board.
The instruction-level CPU scheduler checks frame stability separately; it
is not used as evidence of native frame length. No hardware certification
is claimed.
