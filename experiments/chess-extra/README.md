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

### Independent-color playable integration

Use `STYLE=1 UI=1 INDEPENDENT=1 CHECK=1` for the opt-in renderer transition.
See [INDEPENDENT_UI.md](INDEPENDENT_UI.md) for implemented behavior, validation,
and the foreground layout differences still requiring visual review. The
default UI and static 81-glyph diagnostic remain available unchanged.

### 81-glyph/color visual diagnostic

See [GLYPH_COLORS.md](GLYPH_COLORS.md) for the isolated ROM displaying 81
different glyphs in 81 different colors, its color legend, captured preview,
and independent CPU/native pixel checks. It preserves the checkerboard and
does not modify the interactive game.

### Interactive legal-move UI prototype

```sh
STYLE=1 UI=1 CHECK=1 perl experiments/chess-extra/render.pl . "$HOME/chess-ui-fast-flip"
stella -bs 3E -dev.tv.jitter 0 "$HOME/chess-ui-fast-flip/chess.bin"
```

Use **left joystick** (Stella's arrow keys) to move the cursor; **Fire**
(normally Space) selects a player piece, then moves it to the cursor's
destination. Fire again on the selected square cancels. Held directions
repeat; held Fire does not repeat. Edges clamp without wrapping.

The **player always owns the bottom color**: White in COLOR, Black in B&W.
The top color is reserved for the computer. Input stays screen-relative
in either orientation; switching views preserves board contents, logical
cursor, and selection. A destination occupied by another player piece is
rejected. Capturing a top-side piece is supported.

Normal moves enforce piece geometry, blocked paths, pawn advances/captures,
and king safety, including pins and escaping check. Castling and en passant
are also supported in both UI renderers. Castle by moving the king two squares;
the rook follows automatically. Castling requires retained king/rook rights,
an empty path, and a king that is not in, passing through, or entering check.
En passant is available only immediately after the opposing pawn's double step;
any other successful move expires it. Cancellation, rejection and view changes
do not expire it. Removing the captured pawn is included in king-safety checks.
There is no turn enforcement, promotion, or computer AI yet. Pawn moves onto
the promotion rank are still rejected.
The computer's pieces do not move by themselves.

The cursor is the accepted **Tanks-red X ($46)** unless carrying a piece to
a legal destination, when it is **green ($C6)**. Illegal drops are rejected;
Fire on the source still cancels. Over a piece it alternates
between the X and the original piece; an unselected empty square keeps a
steady X. A selected source flashes piece/empty until placement or cancellation.
While carrying a selection, the cursor flashes too (X/empty on an empty
destination, X/piece on an occupied destination). There are **no dotted or
crown-row selection marks**. The nominal half-period is 32 frames, about half
a second. All changes happen in blanking, not alternate-frame raster flicker.
The playfield-initialization slots in columns 0/2/4 stay intact.
Coordinate labels remain red.
A successful move leaves a 25%-density stipple across the source glyph area,
with alternating `X...X...` /
`..X...X.` rows rather than a filled corner block.
Only a subsequent successful move replaces this marker; selection, cancellation,
rejection, and viewpoint changes preserve its logical square.
The move-color preview tracks the destination as well: red ($46) for a White
move, blue ($86) for a Black move, applied to the last-moved piece and source
stipple. Previous accents are removed on the next successful move. Independent
reload slots (screen columns 1/3) retain their accents beside cursor feedback.
**Remaining preview limitation:** shared-register slots still prioritize one
accent per rank, so cursor feedback or a same-rank move can suppress another
accent there. This is not yet a complete multi-accent palette implementation.
The live palette patcher reschedules X/Y register use for each cursor file
without changing adjacent pieces' independent black/white colors.

Audio uses TIA channel 0: a three-frame movement blip, a 24-frame rising
selection sweep, and a 24-frame falling placement sweep, followed by silence.
Illegal drops produce a 12-frame low, wavering buzz; cancelling by dropping
on the source produces a quieter six-frame level-pitched click. Neither
changes the last-move marker. Edge clamping and automatic flashing are silent.
Input edges are buffered during
flash patches so brief joystick/Fire taps are not discarded.

Only dirty squares are repatched: two rows are prepared per blank interval,
and both half-rank graphics/color operands are committed together during
VBLANK. There is no wait screen for cursor movement or moves. A source and
destination update sequentially over about sixteen frames; no piece is ever
half-drawn. Intentional slow UI flashing is separate from the steady board
and unchanged frame cadence. Orientation changes
use the dedicated `ui_flip.c26` path: **13 wait-screen frames (about 0.22
seconds)** in both directions in the native round-trip fixtures, versus the
previous 230–246 frames. This is much faster, not an instantaneous flip.
Only live glyphs, piece palette scheduling, and reversed coordinate glyphs
are patched. Kernel templates, playfield masks, edge setup, bank links, and
return targets remain untouched. The temporary PLEASE WAIT screen still
hides intermediate writes; work runs in bounded blank intervals.
The noninteractive 8K renderer below retains its older refresh path.

`UI=1` is an isolated **16K 3E** build (eight ROM banks), with **128 RIOT bytes**
including at most 27 stack bytes. Switch-only fixtures reuse the idle audio byte for
their frame counter. The accepted 8K `STYLE=1` renderer and production
example remain unchanged when UI is omitted. `ui.c26` contains the controller
and bounded patcher; `make_ui_palette.pl` generates the atomic palette updates.
`make_ui.pl` derives addresses/artwork from the actual
styled kernel rather than maintaining another renderer.

`test/vcs_chess_ui.pl` checks both initial views, native round trips, and a
test-only scripted selection/move with seven exact intermediate raw-stream
images, including both selected/carrying flash phases.
`ui_cpu.cpp` drives actual emulated SWCHA/INPT4 and COLOR/B&W inputs and
checks ownership, repeat/cancel, moves, captures, clamping, all live RAM
glyphs, register execution/color allocation across all eight files, and
board-frame periods independently. It also checks both flash phases across
all eight files in both views and the actual TIA audio writes, sweep direction,
duration, and return to silence. Native Stella
checks retain exact 262-line timing throughout startup, moves, and flips.
The flip oracle also rejects calls to the template copier or startup patcher,
checks unchanged board/selection state and invariant kernel operands, and
bounds completion to 24 frames. Native tests enforce that same latency bound
while checking every transition image for partial boards or bad coordinates.
`ui_rules_oracle.hpp` independently compares 35,776 candidate moves against
the actual bank-6 rules ROM, checks read-only board evaluation, and bounds each
blank-interval work slice. Rules reuse the glyph/color scratch buffers before
rendering begins. Castling rights occupy the unused joystick low nibble; one
extra byte retains en passant history and queues the extra special-move redraws.
Move commits run in VBLANK so the extra board writes do not overrun overscan.

For a reproducible **test-only** move sequence, add `TEST_UI=1 CHECK=1` to
the build. The checker finds the exact movement, selection, destination,
and completed-move images in the bounded raw stream rather than assuming
startup finishes at a fixed frame. Do not use that ROM as the interactive build.

### Styled board with plain coordinate margins

```sh
STYLE=1 CHECK=1 perl experiments/chess-extra/render.pl . /tmp/opencode/chess-styled
stella -bs 3E -dev.tv.jitter 0 /tmp/opencode/chess-styled/chess.bin
```

The console **COLOR/B&W switch controls the viewpoint**, not the palette:
COLOR places White at the bottom (ranks 8–1, files a–h); B&W places Black
at the bottom (ranks 1–8, files h–a). Pieces and coordinate glyphs stay upright.
The switch is read from SWCHB bit 3 at startup and during frame blanking.
The logical board and cursor square are unchanged; only screen-square lookup
is reversed. For an initial B&W preview, add Stella's `-tv bw` option.

**Current flip latency:** changing the switch shows **PLEASE / WAIT** and a
blue progress bar for roughly **4.4 seconds** while its glyph/color operands
are rebuilt. The indicator consumes rendering time, so this is slower than
the earlier approximately 2.8-second black-only rebuild. This is not an instant
flip. Template copies are skipped, and rebuilding uses bounded black-interval
work as well as blanking intervals. No half-updated board is shown. Switch
changes during rebuilding are picked up when the current rebuild completes.
Steady rendering and both transitions retain native 262-line frames.

The two white lines use unmodified 8×16 `big_ascii` glyphs in 16-pixel slots:
`PLEASE` spans 88 pixels and `WAIT` spans 56, both centered. Six NUSIZ=6
copies have origins 36,52,68,84,100,116. Glyph rows occupy y=73–104; the
blue progress bar occupies y=111–118. `make_wait.pl` extracts only these six
32-byte strips, not the entire font. The 0–18 completed-bank count maps to
0–16 bar steps; it never reports completion early. Player positioning is
done once per flip and retained while the patcher runs. Black work intervals
start on WSYNC and retain phase-specific timer reserves. The splash PNG and
its small startup `LOADING` caption are not edited by this feature.

This latest separate experiment has a plain background under the Tanks-red 8–1
rank labels and red lowercase a–h file footer, black/white pieces ($00/$0E), and a red X at
square 27. Four-column letters have two blank bits on either side; three-column
numbers are centered within half a pixel. The supplied piece artwork remains
intact. Ranks use 20 scanlines so the numeric footer fits below the board.

Green dark squares retain $D4 (the NTSC approximation of `#4b7337`). The
checker phase is reversed so the **lower-right square is light**. The light
squares and margins now use the accepted darker $F8, a warm ochre/beige
reference shade (`#B4963B`), instead of the previous bright neutral $0C. The Atari palette
does not offer a low-saturation beige matching the original `#EBE1C3`.
Coordinates and X use Tanks' exact red $46. Emulator palette and display
calibration affect displayed RGB.

Hardware sprite origins are unchanged: **27,45,60,75,91,109,124,139**. While
patching graphics operands into executable RAM, bitmap rows shift right for
files 1/4/5/8, left for files 2/6, and stay unchanged for files 3/7. Both
pieces and footer letters therefore align to ideal eight-bit slot origins
**28,44,60,76,92,108,124,140**. Rank numbers shift left from hardware origin 13 to
ideal origin **12**. Source artwork stays centered in eight bits; its blank
edge bits allow these shifts without loss. The X uses a six-pixel-wide,
nine-row silhouette so it can shift safely too. Eight-bit-wide edge-test
fixtures remain in the older renderer; styled fixtures use $42/$2A to fit
the six-bit width. All shifts happen during initialization, not drawing.

There is no drawing-time HMOVE, hence no black HMOVE bar
against the pale background. The RESP schedule remains unchanged. NUSIZ0
switches at even cycle 59 / odd cycle 41; label graphics preload at 74.
Y palette reloads at even cycles 37, 46 and 76 preserve independent piece
colors while keeping the red cursor on logical square 27 in either view.

The plain margin uses PF0=0 on the left and PF1=$3C/$03. An eight-pixel ball
at x=136 supplies the missing reflected PF1 edge on alternate ranks, while
PF0 is restored before x=144. PF2 keeps its original $3C/$C3 checker pattern.
The ball is positioned and fine-adjusted during blanking, not while drawing.
The nine-cycle RAM bridge also clears PF0 before the next half-rank. A special
eleven-cycle bridge restores selector bit 4 when entering RAM bank 17, after
the visible edge-mask store; both bridges keep the same line and RESP timing.

This version uses eighteen executable 1K RAM banks, 571-byte half-rank programs,
8K ROM and 100 RIOT bytes (76 objects + 24 stack bytes)
including stack allowance. The first dark rank occupies RAM banks 16/17;
remaining half-ranks occupy 0–15, avoiding bank-selector bit 4 leaking into
visible PF0 edge masks. Initialization retains the splash and reserves larger
timer budgets for compound patches. Independent CPU and full-pixel checks
cover all board/footer banks, exact palettes, the plain margin, complete
artwork, edge patterns, consecutive frames and native 262-line timing.
`FLIPPED=1 CHECK=1` checks the initial B&W viewpoint using the same ROM.
`TEST_FLIP=1 CHECK=1` builds a test-only switch sequence with captures through
frame 2003, verifies both complete board images on every transition frame,
rejects partial boards or incorrect wait-screen pixels, checks monotonic
progress, and bounds each rebuild to 360 frames. `view_transitions.txt`
records measured wait-screen frame counts. Frame 1100 is also captured as a
wait-screen preview in the transition fixtures.
The independent CPU oracle also toggles the emulated hardware switch in both
directions, without the test-only switch override in the normal ROM.
Production board rendering and the earlier board experiments below remain unchanged.

The shared splash adds a quiet white 30×5 `LOADING` caption below its progress
bar, centered within the same 48-pixel sprite area. N is five pixels wide and
A is four pixels wide for readability. It uses five appended rows in the existing sprite strips,
leaves the supplied PNG unchanged, and preserves native 262-line frames.

### Inherited-label checkerboard renderer

```sh
INHERITED=1 CHECK=1 perl experiments/chess-extra/render.pl . /tmp/opencode/chess-inherited
stella -bs 3E -dev.tv.jitter 0 /tmp/opencode/chess-inherited/chess.bin
```

This separate renderer integrates the supplied six-column chess artwork and independent
Tanks red/blue colors into the accepted nine-position allocation. H–A labels
are independently green, at x=12 on odd lines. Board origins remain
**27,45,60,75,91,109,124,139**. The label is exact and every board origin
is within one pixel of its ideal. Both players draw on both lines.

`pieces.txt` preserves the supplied dot/X artwork verbatim. Each six-pixel
row is centered inside its existing eight-pixel sprite slot (one zero bit
on either side). Bishop, king, knight, queen and rook retain all nine rows.
The eight-row pawn gets one additional blank row at the top, keeping bases
aligned. Nine-row glyphs use a nine-byte stride; nothing is cropped to fit
the old eight-row artwork layout. The even/odd scanline maps center each
nine-row slot vertically to within half a scanline of the square center.
Green labels retain their own eight-row bounds and are not read past the font.
The pixel oracle independently checks the six supplied bitmaps against fixed
expected bytes, as well as checking their final on-screen pixels.

The reflected checkerboard alternates ranks with black ($00) and gray ($08).
The **label strip is a ninth checker column**, from x=8 through 23, alongside
the eight board columns from x=24 through 151. This avoids masking that strip
with extra drawing-time writes. Outside x=8..151 the background stays black.
Use `STRIPES=1` to reproduce the previous static $30/$3C/$3C reference.

**Scope:** this version uses 24-line squares and left labels only: omit
`SHORT`. The earlier short-board
checkerboard/green-number demo and production renderer remain unchanged;
this is not a replacement for either. The X cursor remains disabled here.

The kernel preloads the next line's label graphics at cycle 73 on the even
line. On the odd line it prepares P1 early, colors the label green at cycle
16, restores the next P0 piece color at cycle 28, and changes GRP0 at cycle
31. The four-column label font fits before that color change. NUSIZ0 changes
to 6 at even cycle 65 and back to 4 at odd cycle 39. HMOVE is at odd cycle 3
with HMP0=$10/HMP1=$00; its left-eight-pixel black bar is checked explicitly.
The RESP schedule is the original production schedule, unchanged.

PF0/PF1/PF2 are set once per rank using its first three blank graphics slots:
cycle 11 writes PF0 ($00/$C0), cycle 19 writes PF1 ($3C/$C3), and cycle 35
writes PF2 ($3C/$C3). Each write precedes that register's first visible pixel.
No piece or label bitmap is sacrificed: these slots belong to the rank's
blank top margin. All remaining lines reuse the playfield without writes.
The startup patcher reserves a larger timer budget for these double patches.

ROM remains 8K, with sixteen 1K executable RAM banks, 661-byte half-rank
programs and 92 RIOT bytes including the stack allowance (90 in stripe mode).
The bitmap splash
and incremental initialization are retained. Independent CPU checks compile
with `-Werror` and verify palette selection, all relevant strobes, bank
handoffs and drawing cycles. Full-pixel tests include starting artwork,
mixed-side artwork, edge-only and alternating bit patterns; consecutive frames
and native startup/transition/board timing remain checked. `MIXED=1` and `2`
exercise all sixteen independent four-piece color combinations per line.

### Earlier three-copy demo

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

### Batched static-playfield sweep

#### Original-schedule label experiment

```sh
BASELINE=1 perl experiments/chess-extra/sweep.pl . /tmp/opencode/chess-baseline-label
stella -bs 3E -dev.tv.jitter 0 /tmp/opencode/chess-baseline-label/sweep.bin
```

This mode returns to the original eight-column RESP schedule, with **both
players visible on both lines**. Only the first line's late RESP0 is swept
through cycles 65–72. Bands 1–8 select NUSIZ0=6 at cycle 60 of the first
line, restoring NUSIZ0=4 at cycle 31 of the second. Bands 9–16 retain mode 4
as controls. NUSIZ1 remains 4 throughout. There is no HMOVE.

**Band 4 succeeds at adding a ninth position without moving any board slot:**

| Line | P0 origins | P1 origins |
|---|---|---|
| First | 27, 91 | 60, 124 |
| Second | **13**, 45, 109 | 75, 139 |

Band 3 also preserves the board positions, with its extra copy at 10.
Band 4 uses the original late RESP0 cycle 68 unchanged. Its added medium
copy wraps to 13, alongside the original far copy at 45. Later resets at
69–72 lose that original board copy; they are not accepted as successes.

The reflected playfield remains $30/$3C/$3C. Solid, edge-only, and alternating
eight-bit patterns check every measured pair, unchanged board origins,
stable consecutive frames, and native 262-line periods. The independent
`baseline_probe_cpu.cpp` checks all RESP/NUSIZ/graphics strobes, blank
settling pairs, bank transitions, and the exact 192-line drawing budget over
seven boards; it builds with `-Werror`. Its reused instruction-granular RIOT
timer is used for frame stability, not absolute frame length, which comes
from Stella's stream.

This is still a **positioning probe**, not a chess-artwork/color kernel.
P0 is red and P1 blue; the extra copy is not yet a separately green glyph.
The production renderer and the previous green-coordinate demo are unchanged.

#### Targeted early-HMOVE comparison

```sh
EARLY_HMOVE=1 perl experiments/chess-extra/sweep.pl . /tmp/opencode/chess-early-hmove
stella -bs 3E -dev.tv.jitter 0 /tmp/opencode/chess-early-hmove/sweep.bin
```

All bands use the successful cycle-68 baseline. The first eight are controls;
the last eight write HMOVE at cycle 3 of the second line, with HMP0=$10
(one pixel left), HMP1=$00, and all other motion registers zero. Motion
registers are loaded before drawing, not changed while HMOVE is active.

Measured combined origins are **12,27,45,60,75,91,109,124,139**. Relative to
ideal **12,28,44,60,76,92,108,124,140**, errors are
**0,-1,+1,0,-1,-1,+1,0,-1**. Only the label changes, from 13 to 12;
column 2 remains at 45 despite the motion. The later RESP0 at cycle 36
interacts with its pending start, so translating the earlier counter state
does not translate every visible output equally.

All nine copies retain their eight-bit artwork in solid, edge-only, and
alternating tests. Exact measured positions, all strobe schedules, stable
frames and native 262-line timing are checked. The pixel oracle also checks
the **eight-pixel black HMOVE bar** at the left on second lines in the motion
bands; this is an intentional measured side effect, not an unchanged
playfield claim. No sprite overlaps that bar. This comparison is not yet
integrated into either chess artwork renderer.

```sh
perl experiments/chess-extra/sweep.pl . /tmp/opencode/chess-extra-sweep
stella -bs 3E -dev.tv.jitter 0 /tmp/opencode/chess-extra-sweep/sweep.bin
```

This isolated ROM runs sixteen timing variants, top to bottom, in sixteen
cartridge-RAM banks. Each 12-line band has two blank settling pairs followed
by four measured pairs. Red is P0; blue is P1. The fixed reflected playfield
is **PF0=$30, PF1=$3C, PF2=$3C**, gray ($08) on black ($00), with no rank
alternation. `manifest.json` describes each band and `results.tsv` lists
measured sprite origins and missing/clipped-copy scores.
PF0's active nibble is reversed from the first sweep, as requested.

Use `FOCUS=1` for a 4×4 earlier-handoff sweep: initial P0 reset cycles
22/23/24/25, each with right reset cycles 45/46/47/48. Bands 1–4 have
initial cycle 22; bands 5–8 use 23; bands 9–12 use 24; bands 13–16 use 25.
The last two bands reproduce the old fourth/fifth groups. Initial P0 phase
changes intentionally move the left group too; no result is treated as
centered merely because all five copies appear. Solid, edge-only, and
alternating patterns agree. For example band 10 produces P0 at
9/41/75/107/139, closer on the right but shifted left on the first two.
The old cycle-47 result still has the lowest total position error in this set.

Bands 0–5 sweep RESP0 cycles 44–49 without changing NUSIZ. Band 6 resets
at cycle 57 without changing NUSIZ. Bands 7–11 switch to mode 2 at cycles
50–54 before resetting at 57. Bands 12–14 reset at 55/56/58 with a mode-2
switch at 52. Band 15 briefly uses single-copy mode before restoring mode 2.

The current best complete result remains band 3, cycle 47:
P0 **12/44/78/110/142**, P1 **28/60/92/124**. There is no ideal result in
this bounded set. Solid, `PATTERN=81`, and `PATTERN=aa` runs agree, with
identical consecutive captures and six checked 262-line frames per run.
These are Stella pixel/frame checks; the new banked sweep does not yet have
its own independent CPU oracle. It is not integrated into the board renderer.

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
