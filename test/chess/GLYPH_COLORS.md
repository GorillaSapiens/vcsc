```text
 __   __ ___  ___   ___
 \ \ / // __|/ __| / __|
  \ V /| (__ \__ \| (__
   \_/  \___||___/ \___|
```

# 81-glyph/color diagnostic

```sh
CHECK=1 perl test/chess/glyph_colors.pl . "$HOME/chess-81-glyph-colors"
stella -bs 3E -dev.tv.jitter 0 "$HOME/chess-81-glyph-colors/vcs_chess.3e.bin"
```

Use a new output directory. This is a separate, static **12K 3E** diagnostic;
it does not modify the interactive game. A short black startup copies the nine
kernels into cartridge RAM.

The display contains **81 distinct glyph bitmaps and 81 distinct visible
colors**, all present in the same steady image:

- 64 board spots: uppercase, lowercase, six chess pieces, and large symbols.
- Eight left-margin spots: numbers 8 through 1.
- Nine footer spots: eight board-width positions and the left-margin corner.

`glyphs.json` records each bitmap, position, and NTSC color. Bitmap rows are
eight-pixel visual strings such as `"0b.XXXXXX."` (`X` = ink, `.` = blank),
listed top to bottom. `legend.txt` lists
the characters/colors in display order (left margin, then eight board files).
The NTSC palette ignores color bit 0; all selected codes are even. Hue 1,
which duplicates grayscale colors, is omitted. Colors are globally unique,
not merely unique within a rank, and none matches BK `$F8` or PF `$D4`, either
as a TIA code or as captured RGB.

The beige/green checkerboard retains the existing 16-pixel square width,
20-scanline square height, phase, board boundaries, and light lower-right
square. Foreground glyphs use eight two-line louvres with two blank setup
lines above and two blank lines below each rank. This centers the glyphs two
scanlines higher than the initial diagnostic without moving the checkerboard.
Text is six-by-eight on the board; the narrower margin
uses four-by-six text. The margin RESP is positioned to finish its glyph before
the next player's color write. These are diagnostic foreground schedules, not
the interactive UI's nine-row foreground schedule.

## Independent checks

With `CHECK=1`:

- `glyph_colors_cpu.cpp` executes the ROM in the independent 6507/3E bus model.
  It checks rank order, all **15,552** TIA glyph-color writes over 24 boards,
  16 active scanlines per rank, and unchanged 20-line cell spacing. Its calibrated
  frame-period expectation is 264×76 bus-model cycles; this is not substituted
  for native scanline evidence.
- `check_glyph_colors.pl` captures installed Stella at frames 700–702. It checks
  **28,800 exact pixels**, every glyph's full bitmap and assigned color, all
  non-glyph checkerboard pixels, and identical consecutive images. Raw-stream
  timestamps independently require **262-line native frames** through startup
  and steady display. Successful raw captures are removed; PNGs are retained.

`preview-4x.png` is a nearest-neighbor enlargement of the **actual captured
frame**, not a mockup or expected-image rendering.

Regression entry: `test/vcs_chess_glyph_colors.pl`.
